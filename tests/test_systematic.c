#include "systematic.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static uint32_t rng = 12039;
static unsigned random_value(unsigned n) {
    rng = 1664525u * rng + 1013904223u;
    return n ? rng % n : 0;
}
static void puzzle(Puzzle *p, const char *ss) {
    memset(p, 0, sizeof(*p));
    strcpy(p->target, ss);
    p->n = (int)strlen(ss);
    p->mut_max = p->n;
    memset(p->initial, 'A', (size_t)p->n);
    memset(p->locks, 'o', (size_t)p->n);
    memset(p->domains, 15, (size_t)p->n);
    for (int b = 0; b < 4; b++)
        p->max[b] = p->n;
    for (int k = 0; k < 3; k++)
        p->pair_max[k] = p->n / 2;
    p->unsupported = json_object_new_array();
}
/* Independent finite oracle. It does not call Galantic's propagator, final
 * constraint predicate or pair-kind helper. */
static bool admissible(const Puzzle *p, const Structure *s, const char *seq) {
    int counts[4] = {0}, pairs[3] = {0}, mutations = 0;
    const char bases[] = "AUGC";
    const char *options[] = {"GC", "CG", "AU", "UA", "GU", "UG"};
    for (int i = 0; i < p->n; i++) {
        const char *found = strchr(bases, seq[i]);
        if (!found)
            return false;
        int b = (int)(found - bases);
        if (!(p->domains[i] & (1 << b)) || (p->locks[i] == 'x' && p->initial[i] != seq[i]))
            return false;
        counts[b]++;
        mutations += p->initial[i] != seq[i];
        if (s->partner[i] > i) {
            int z = 0;
            while (z < 6 && (seq[i] != options[z][0] || seq[s->partner[i]] != options[z][1]))
                z++;
            if (z == 6 || (p->pair_domains[i] && !(p->pair_domains[i] & (1 << z))))
                return false;
            pairs[z < 2 ? 2 : z < 4 ? 0 : 1]++;
        }
    }
    for (int b = 0; b < 4; b++)
        if (counts[b] < p->min[b] || counts[b] > p->max[b])
            return false;
    if (p->pair_constraints)
        for (int k = 0; k < 3; k++)
            if (pairs[k] < p->pair_min[k] || pairs[k] > p->pair_max[k])
                return false;
    return mutations >= p->mut_min && mutations <= p->mut_max;
}
static unsigned sequence_index(const char *seq, int n) {
    unsigned index = 0;
    for (int i = 0; i < n; i++) {
        const char bases[] = "AUGC";
        const char *p = strchr(bases, seq[i]);
        assert(p);
        index = index * 4 + (unsigned)(p - bases);
    }
    return index;
}
static void compare(Puzzle *p, const char *ss, unsigned serial) {
    Structure s;
    char error[256];
    assert(structure_parse(&s, ss, error, sizeof(error)));
    unsigned size = 1u << (2 * p->n);
    bool *expected = gl_alloc(size), *seen = gl_alloc(size);
    unsigned expected_count = 0;
    for (unsigned i = 0; i < size; i++) {
        char seq[GL_MAX + 1] = {0};
        unsigned value = i;
        for (int j = p->n - 1; j >= 0; j--) {
            seq[j] = "AUGC"[value % 4];
            value /= 4;
        }
        expected[i] = admissible(p, &s, seq);
        expected_count += expected[i];
    }
    Systematic *b = gl_alloc(sizeof(*b));
    b->node_budget = 3;
    b->share = 4;
    systematic_init(b, p, &s);
    Research r = {.p = p, .s = &s, .systematic = b};
    ResearchCandidate hint = {0};
    unsigned count = 0, rounds = 0;
    for (;;) {
        assert(systematic_invariant(b));
        for (int i = 0; i < p->n; i++)
            hint.seq[i] = "AUGC"[random_value(4)];
        int next = systematic_next(b, p, &s, &hint);
        assert(systematic_invariant(b));
        if (next < 0)
            break;
        if (next) {
            assert(admissible(p, &s, b->seq));
            unsigned index = sequence_index(b->seq, p->n);
            assert(expected[index] && !seen[index]);
            seen[index] = true;
            count++;
            systematic_commit(b, false);
        }
        if (!next || (rounds++ % 5 == 0)) {
            /* Simulate a fresh process with an arbitrarily different node budget and
             * hints. Saved sibling orders, not new heuristic rankings, control replay. */
            struct json_object *o = systematic_json(&r);
            Systematic *fresh = gl_alloc(sizeof(*fresh));
            fresh->node_budget = 1 + serial % 7;
            fresh->share = 4;
            systematic_init(fresh, p, &s);
            Research rr = {.p = p, .s = &s, .systematic = fresh};
            assert(systematic_load(&rr, o, error, sizeof(error)));
            json_object_put(o);
            free(b);
            b = fresh;
            r.systematic = b;
        }
    }
    assert(count == expected_count && !memcmp(expected, seen, size));
    char leaves[SEARCH_LIMBS * 9 + 1];
    search_count_string(&b->leaves, leaves);
    assert(strtoul(leaves, NULL, 10) == count);
    assert(b->exhausted && search_count_equal(&b->closed, &b->total));
    free(b);
    free(expected);
    free(seen);
    structure_free(&s);
}
int main(void) {
    const char *targets[] = {"....", "(...)", "((..))", "(..)..", "......"};
    for (unsigned trial = 0; trial < 350; trial++) {
        const char *ss = targets[trial % 5];
        Puzzle p;
        puzzle(&p, ss);
        Structure s;
        char error[128];
        assert(structure_parse(&s, ss, error, sizeof(error)));
        for (int i = 0; i < p.n; i++) {
            p.initial[i] = "AUGC"[random_value(4)];
            if (trial % 4)
                p.domains[i] = (uint8_t)(1 + random_value(15));
            if (trial % 7 == 0 && random_value(4) == 0)
                p.locks[i] = 'x';
            if (s.partner[i] > i && trial % 3 == 0)
                p.pair_domains[i] = (uint8_t)(1 + random_value(63));
        }
        if (trial % 3)
            for (int k = 0; k < 4; k++) {
                p.min[k] = (int)random_value(3);
                p.max[k] = (int)random_value((unsigned)p.n + 1);
            }
        p.pair_constraints = trial % 2;
        for (int k = 0; k < 3; k++) {
            p.pair_min[k] = (int)random_value(2);
            p.pair_max[k] = (int)random_value((unsigned)p.n / 2 + 1);
        }
        if (trial % 5) {
            p.mut_min = (int)random_value((unsigned)p.n + 1);
            p.mut_max = (int)random_value((unsigned)p.n + 1);
        }
        structure_free(&s);
        compare(&p, ss, trial);
        json_object_put(p.unsupported);
    }
    char ss[GL_MAX + 1];
    /* Keep the independent 4^512 decimal oracle stable even when the core's
     * maximum supported structure length is increased beyond 512. */
    memset(ss, '.', 512);
    ss[512] = 0;
    Puzzle p;
    puzzle(&p, ss);
    Structure s;
    char error[128];
    assert(structure_parse(&s, ss, error, sizeof(error)));
    Systematic *b = gl_alloc(sizeof(*b));
    b->node_budget = 10;
    systematic_init(b, &p, &s);
    char total[SEARCH_LIMBS * 9 + 1];
    search_count_string(&b->total, total);
    assert(!strcmp(total,
                   "17976931348623159077293051907890247336179769789423065727343008115773267580550096"
                   "31327084773224075360211201138798713933576587897688144166224928474306394741243777"
                   "67893424865485276302219601246094119453082952085005768838150682342462881473913110"
                   "540827237163350510684586298239947245938479716304835356329624224137216"));
    assert(strlen(total) > 300 && systematic_invariant(b));
    p.min[2] = p.max[2] = p.n;
    assert(systematic_next(b, &p, &s, NULL) == 0 && b->depth > 0 && systematic_invariant(b));
    /* Budget exhaustion is a prefix with remaining open mass, never exhaustion. */
    assert(!b->exhausted && !search_count_equal(&b->closed, &b->total));
    b->run_nodes = 0;
    b->node_budget = 10000;
    assert(systematic_next(b, &p, &s, NULL) == 1);
    for (int i = 0; i < p.n; i++)
        assert(b->seq[i] == 'G');
    systematic_commit(b, true);
    assert(systematic_next(b, &p, &s, NULL) == -1 && systematic_invariant(b));
    char leaves[SEARCH_LIMBS * 9 + 1];
    search_count_string(&b->leaves, leaves);
    assert(!strcmp(leaves, "1"));
    free(b);
    structure_free(&s);
    json_object_put(p.unsupported);
    puts("PASS: 350 independent 4^N oracles vs complete CSP (domains, locks, oriented pairs, quotas, "
         "mutation), no missing/duplicate leaves, arbitrary one-node resumes and changing hints, "
         "disjoint coverage accounting, exact 4^512 counts");
}
