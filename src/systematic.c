#include "systematic.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/resource.h>
#define RADIX 1000000000u
static SearchCount one(void) {
    SearchCount n = {{1}};
    return n;
}
static void add(SearchCount *a, const SearchCount *b) {
    uint64_t carry = 0;
    for (int i = 0; i < SEARCH_LIMBS; i++) {
        uint64_t x = (uint64_t)a->limb[i] + b->limb[i] + carry;
        a->limb[i] = (uint32_t)(x % RADIX);
        carry = x / RADIX;
    }
    if (carry)
        gl_die("systematic count overflow");
}
static void increment(SearchCount *a) {
    SearchCount b = one();
    add(a, &b);
}
static void multiply(SearchCount *a, unsigned b) {
    uint64_t carry = 0;
    for (int i = 0; i < SEARCH_LIMBS; i++) {
        uint64_t x = (uint64_t)a->limb[i] * b + carry;
        a->limb[i] = (uint32_t)(x % RADIX);
        carry = x / RADIX;
    }
    if (carry)
        gl_die("systematic count overflow");
}
bool search_count_equal(const SearchCount *a, const SearchCount *b) { return !memcmp(a, b, sizeof(*a)); }
void search_count_string(const SearchCount *n, char out[SEARCH_LIMBS * 9 + 1]) {
    int k = SEARCH_LIMBS - 1;
    while (k && !n->limb[k])
        k--;
    char *p = out;
    p += sprintf(p, "%u", n->limb[k]);
    while (k--)
        p += sprintf(p, "%09u", n->limb[k]);
}
static bool parse_count(SearchCount *n, const char *s) {
    memset(n, 0, sizeof(*n));
    if (!s || !*s || strlen(s) > SEARCH_LIMBS * 9 || (s[0] == '0' && s[1]))
        return false;
    for (; *s; s++) {
        if (!isdigit((unsigned char)*s))
            return false;
        multiply(n, 10);
        SearchCount v = {{(uint32_t)(*s - '0')}};
        add(n, &v);
    }
    return true;
}
static unsigned initial_mask(const Puzzle *p, const Structure *s, int left, int right) {
    uint8_t a = p->domains[left];
    if (p->locks[left] == 'x')
        a &= (uint8_t)(1 << gl_base(p->initial[left]));
    if (right < 0)
        return a;
    (void)s;
    uint8_t b = p->domains[right];
    if (p->locks[right] == 'x')
        b &= (uint8_t)(1 << gl_base(p->initial[right]));
    unsigned mask = 0;
    for (int k = 0; k < 6; k++)
        if (((p->pair_domains[left] ? p->pair_domains[left] : 63) & (1 << k)) &&
            (a & (1 << gl_base(gl_pairs[k][0]))) && (b & (1 << gl_base(gl_pairs[k][1]))))
            mask |= 1u << k;
    return mask;
}
bool systematic_init(Systematic *b, const Puzzle *p, const Structure *s) {
    b->vars = 0;
    b->depth = 0;
    b->pending = b->exhausted = b->solution = false;
    b->best_known = false;
    memset(b->seq, 0, sizeof(b->seq));
    memset(b->frames, 0, sizeof(b->frames));
    b->total = one();
    b->closed = (SearchCount){{0}};
    b->pruned_mass = b->leaves = b->nodes = b->pruned_nodes = b->closed;
    for (int i = 0; i < s->n; i++)
        if (s->partner[i] < 0 || s->partner[i] > i) {
            int v = b->vars++;
            b->left[v] = i;
            b->right[v] = s->partner[i];
            b->allowed[v] = (uint8_t)initial_mask(p, s, i, b->right[v]);
            multiply(&b->total, (unsigned)gl_pop(b->allowed[v]));
        }
    return true;
}
static SearchCount volume(const Systematic *b) {
    SearchCount n = one();
    for (int v = 0; v < b->vars; v++)
        if (!b->seq[b->left[v]])
            multiply(&n, (unsigned)gl_pop(b->allowed[v]));
    return n;
}
static void backtrack(Systematic *b) {
    if (!b->depth) {
        b->exhausted = true;
        b->frames[0].initialized = false;
        memset(b->seq, 0, sizeof(b->seq));
        return;
    }
    b->frames[b->depth].initialized = false;
    b->depth--;
    int v = b->frames[b->depth].var;
    b->seq[b->left[v]] = 0;
    if (b->right[v] >= 0)
        b->seq[b->right[v]] = 0;
}
static int preferred(const Systematic *b, int v, const ResearchCandidate *hint) {
    if (!hint)
        return -1;
    int a = b->left[v], z = b->right[v];
    if (z < 0)
        return gl_base(hint->seq[a]);
    for (int k = 0; k < 6; k++)
        if (hint->seq[a] == gl_pairs[k][0] && hint->seq[z] == gl_pairs[k][1])
            return k;
    return -1;
}
int systematic_next(Systematic *b, const Puzzle *p, const Structure *s, const ResearchCandidate *hint) {
    if (b->pending)
        return 1;
    while (!b->exhausted && !research_stopped) {
        SearchFrame *f = &b->frames[b->depth];
        if (!f->initialized) {
            if (b->run_nodes >= b->node_budget)
                return 0;
            b->run_nodes++;
            increment(&b->nodes);
            Construction partial = {0};
            memcpy(partial.seq, b->seq, sizeof(b->seq));
            Domains d;
            if (!constraints_necessary(p, s, &partial, &d, NULL)) {
                GL_TRACE("systematic","prune",
                    gl_json_i(trace_record,"depth",b->depth);
                    gl_json_s(trace_record,"reason","necessary_constraints"));
                SearchCount n = volume(b);
                add(&b->closed, &n);
                add(&b->pruned_mass, &n);
                increment(&b->pruned_nodes);
                backtrack(b);
                continue;
            }
            int selected = -1, size = 7, priority = -1;
            for (int v = 0; v < b->vars; v++)
                if (!b->seq[b->left[v]]) {
                    int a = b->left[v], n = gl_pop(b->right[v] < 0 ? d.d[a] : d.pairs[a]), score = 0;
                    if (hint && hint->status == 1)
                        score = b->right[v] < 0
                                    ? (hint->predicted[a] != '.')
                                    : 2 * !(hint->correct[a / 64] & (UINT64_C(1) << (a % 64)));
                    if (n < size || (n == size && score > priority)) {
                        size = n;
                        selected = v;
                        priority = score;
                    }
                }
            f->initialized = true;
            f->var = selected;
            f->next = f->count = 0;
            if (selected < 0) {
                /* At singleton domains the propagation checks all quotas and
                 * mutations exactly. Full oriented pairs/domains were assigned
                 * explicitly. No interface/risk/energy heuristic can prune. */
                b->pending = true;
                return 1;
            }
            int first = preferred(b, selected, hint);
            if (first >= 0 && (b->allowed[selected] & (1 << first)))
                f->order[f->count++] = (uint8_t)first;
            for (int k = 0; k < (b->right[selected] < 0 ? 4 : 6); k++)
                if ((b->allowed[selected] & (1 << k)) && k != first)
                    f->order[f->count++] = (uint8_t)k;
        }
        if (f->next == f->count) {
            backtrack(b);
            continue;
        }
        int v = f->var, z = f->order[f->next++], a = b->left[v], c = b->right[v];
        b->seq[a] = c < 0 ? gl_bases[z] : gl_pairs[z][0];
        if (c >= 0)
            b->seq[c] = gl_pairs[z][1];
        GL_TRACE("systematic","branch",
            gl_json_i(trace_record,"depth",b->depth);
            gl_json_i(trace_record,"left_0based",a);
            gl_json_i(trace_record,"right_0based",c);
            gl_json_s(trace_record,"value",c<0?(char[]){gl_bases[z],0}:gl_pairs[z]));
        b->depth++;
        b->frames[b->depth].initialized = false;
    }
    return b->exhausted ? -1 : 0;
}
void systematic_commit(Systematic *b, bool exact) {
    if (!b->pending)
        gl_die("systematic commit without a leaf");
    increment(&b->leaves);
    increment(&b->closed);
    b->solution |= exact;
    b->pending = false;
    backtrack(b);
}
bool systematic_invariant(const Systematic *b) {
    SearchCount accounted = b->pruned_mass;
    add(&accounted, &b->leaves);
    if (!search_count_equal(&accounted, &b->closed))
        return false;
    if (b->depth < 0 || b->depth > b->vars || b->vars > GL_MAX)
        return false;
    if (b->exhausted)
        return !b->pending && b->depth == 0 && !memcmp(b->seq, (char[GL_MAX + 1]){0}, sizeof(b->seq)) &&
               search_count_equal(&b->closed, &b->total);
    bool assigned[GL_MAX] = {0};
    char expected[GL_MAX + 1] = {0};
    SearchCount open = {{0}};
    for (int depth = 0; depth <= b->depth; depth++) {
        const SearchFrame *f = &b->frames[depth];
        if (depth < b->depth || f->initialized) {
            if (!f->initialized)
                return false;
            if (f->var < 0) {
                if (depth != b->vars || !b->pending || depth != b->depth)
                    return false;
                SearchCount unit = one();
                add(&open, &unit);
                continue;
            }
            if (f->var >= b->vars || assigned[f->var] || f->count != gl_pop(b->allowed[f->var]) ||
                f->next < 0 || f->next > f->count)
                return false;
            unsigned mask = 0;
            for (int k = 0; k < f->count; k++) {
                if (f->order[k] >= 6 || (mask & (1u << f->order[k])))
                    return false;
                mask |= 1u << f->order[k];
            }
            if (mask != b->allowed[f->var])
                return false;
            SearchCount child = one();
            for (int v = 0; v < b->vars; v++)
                if (!assigned[v] && v != f->var)
                    multiply(&child, (unsigned)gl_pop(b->allowed[v]));
            multiply(&child, (unsigned)(f->count - f->next));
            add(&open, &child);
            if (depth < b->depth) {
                if (!f->next)
                    return false;
                int z = f->order[f->next - 1], v = f->var;
                expected[b->left[v]] = b->right[v] < 0 ? gl_bases[z] : gl_pairs[z][0];
                if (b->right[v] >= 0)
                    expected[b->right[v]] = gl_pairs[z][1];
                assigned[v] = true;
            }
        } else {
            SearchCount child = one();
            for (int v = 0; v < b->vars; v++)
                if (!assigned[v])
                    multiply(&child, (unsigned)gl_pop(b->allowed[v]));
            add(&open, &child);
        }
    }
    if (memcmp(expected, b->seq, sizeof(expected)))
        return false;
    add(&open, &b->closed);
    return search_count_equal(&open, &b->total);
}
static struct json_object *get(struct json_object *o, const char *k) {
    struct json_object *v = NULL;
    json_object_object_get_ex(o, k, &v);
    return v;
}
static const char *str(struct json_object *o, const char *k) {
    const char *s = json_object_get_string(get(o, k));
    return s ? s : "";
}
struct json_object *systematic_json(const Research *r) {
    const Systematic *b = r->systematic;
    if (!b)
        return NULL;
    struct json_object *o = json_object_new_object(), *frames = json_object_new_array();
    gl_json_i(o, "version", 1);
    gl_json_i(o, "depth", b->depth);
    char visible[GL_MAX + 1];
    for (int i = 0; i < r->s->n; i++)
        visible[i] = b->seq[i] ? b->seq[i] : '?';
    visible[r->s->n] = 0;
    gl_json_s(o, "prefix", visible);
    /* Prefix contains zero gaps; store all positions explicitly. */
    struct json_object *seq = json_object_new_array();
    for (int i = 0; i < r->s->n; i++)
        json_object_array_add(seq, json_object_new_int((unsigned char)b->seq[i]));
    json_object_object_add(o, "partial_sequence", seq);
    gl_json_i(o, "pending", b->pending);
    gl_json_i(o, "exhausted", b->exhausted);
    gl_json_i(o, "solution", b->solution);
    gl_json_i(o, "ticks", (int64_t)b->ticks);
    gl_json_i(o, "accelerators_paused", b->accelerators_paused);
#define COUNT(x)                                                                                        \
    do {                                                                                                \
        char v[SEARCH_LIMBS * 9 + 1];                                                                   \
        search_count_string(&b->x, v);                                                                  \
        gl_json_s(o, #x, v);                                                                            \
    } while (0)
    COUNT(total);
    COUNT(closed);
    COUNT(pruned_mass);
    COUNT(leaves);
    COUNT(nodes);
    COUNT(pruned_nodes);
#undef COUNT
    for (int i = 0; i <= b->depth; i++) {
        const SearchFrame *f = &b->frames[i];
        struct json_object *v = json_object_new_object(), *order = json_object_new_array();
        gl_json_i(v, "initialized", f->initialized);
        gl_json_i(v, "var", f->var);
        gl_json_i(v, "next", f->next);
        for (int k = 0; k < f->count; k++)
            json_object_array_add(order, json_object_new_int(f->order[k]));
        json_object_object_add(v, "order", order);
        json_object_array_add(frames, v);
    }
    json_object_object_add(o, "stack", frames);
    bool supported = json_object_array_length(r->p->unsupported) == 0;
    for (int i = 0; i < r->p->constraint_count; i++)
        supported &= r->p->constraints[i].kind != CT_UNKNOWN;
    gl_json_i(o, "all_requirements_supported", supported);
    gl_json_i(o, "supported_domain_coverage_complete",
              b->exhausted && search_count_equal(&b->closed, &b->total));
    gl_json_i(o, "coverage_complete",
              supported && b->exhausted && search_count_equal(&b->closed, &b->total));
    gl_json_s(o, "coverage_unit",
              "assignments in the canonical-pair/domain product; closed = certified infeasible "
              "cylinders + oracle-verified leaves");
    gl_json_s(o, "pruning",
              "necessary domain/target-pair/count flow relaxations and mutation intervals only");
    gl_json_i(o, "folds", (int64_t)b->folds);
    gl_json_d(o, "fold_cpu_ms", b->fold_cpu_ms);
    gl_json_i(o, "peak_rss_sampled_bytes", (int64_t)b->peak_rss_bytes);
    gl_json_i(o, "cache_hits", (int64_t)b->cache_hits);
    gl_json_i(o, "physical_failures", (int64_t)b->failures);
    gl_json_i(o, "evidence_writes", (int64_t)b->evidence_writes);
    gl_json_i(o, "target_energy_calls", (int64_t)b->energy_calls);
    if (b->best_known)
        json_object_object_add(o, "best", research_candidate_json(r, &b->best));
    return o;
}
bool systematic_load(Research *r, struct json_object *o, char *error, size_t cap) {
    Systematic *b = r->systematic;
    if (!o)
        return true;
    if (!b) {
        snprintf(error, cap, "state contains a systematic cursor; resume with --systematic");
        return false;
    }
    if (json_object_get_int(get(o, "version")) != 1)
        goto invalid;
    SearchCount total = b->total;
#define LOAD_COUNT(x)                                                                                   \
    if (!parse_count(&b->x, str(o, #x)))                                                                \
    goto invalid
    LOAD_COUNT(total);
    LOAD_COUNT(closed);
    LOAD_COUNT(pruned_mass);
    LOAD_COUNT(leaves);
    LOAD_COUNT(nodes);
    LOAD_COUNT(pruned_nodes);
#undef LOAD_COUNT
    if (!search_count_equal(&total, &b->total))
        goto invalid;
    b->depth = json_object_get_int(get(o, "depth"));
    SearchCount accounted = b->pruned_mass;
    add(&accounted, &b->leaves);
    if (!search_count_equal(&accounted, &b->closed))
        goto invalid;
    if (b->depth < 0 || b->depth > b->vars)
        goto invalid;
    b->pending = json_object_get_boolean(get(o, "pending"));
    b->exhausted = json_object_get_boolean(get(o, "exhausted"));
    b->solution = json_object_get_boolean(get(o, "solution"));
    b->ticks = (uint64_t)json_object_get_int64(get(o, "ticks"));
    b->accelerators_paused = json_object_get_boolean(get(o, "accelerators_paused"));
    struct json_object *seq = get(o, "partial_sequence"), *stack = get(o, "stack");
    if (!json_object_is_type(seq, json_type_array) || json_object_array_length(seq) != (size_t)r->s->n ||
        !json_object_is_type(stack, json_type_array) ||
        json_object_array_length(stack) != (size_t)b->depth + 1)
        goto invalid;
    memset(b->seq, 0, sizeof(b->seq));
    for (int i = 0; i < r->s->n; i++) {
        int ch = json_object_get_int(json_object_array_get_idx(seq, i));
        if (ch && gl_base((char)ch) < 0)
            goto invalid;
        b->seq[i] = (char)ch;
    }
    for (int i = 0; i <= b->depth; i++) {
        struct json_object *v = json_object_array_get_idx(stack, i), *order = get(v, "order");
        if (!json_object_is_type(order, json_type_array) || json_object_array_length(order) > 6)
            goto invalid;
        SearchFrame *f = &b->frames[i];
        f->initialized = json_object_get_boolean(get(v, "initialized"));
        f->var = json_object_get_int(get(v, "var"));
        f->next = json_object_get_int(get(v, "next"));
        f->count = (int)json_object_array_length(order);
        for (int k = 0; k < f->count; k++)
            f->order[k] = (uint8_t)json_object_get_int(json_object_array_get_idx(order, k));
    }
    if (!systematic_invariant(b))
        goto invalid;
#define NUM(x, k) b->x = (uint64_t)json_object_get_int64(get(o, k))
    NUM(folds, "folds");
    b->fold_cpu_ms = json_object_get_double(get(o, "fold_cpu_ms"));
    b->peak_rss_bytes = (uint64_t)json_object_get_int64(get(o, "peak_rss_sampled_bytes"));
    NUM(cache_hits, "cache_hits");
    NUM(failures, "physical_failures");
    NUM(evidence_writes, "evidence_writes");
    NUM(energy_calls, "target_energy_calls");
#undef NUM
    struct json_object *best = get(o, "best");
    if (best) {
        const char *seqs = str(best, "sequence"), *ss = str(best, "predicted_structure");
        if (strlen(seqs) != (size_t)r->s->n || strlen(ss) != (size_t)r->s->n)
            goto invalid;
        b->best = (ResearchCandidate){
            .strategy = RS_CSP, .evaluation_strategy = RS_CSP, .engines = 2, .status = 1};
        strcpy(b->best.seq, seqs);
        b->best.hash = research_hash(seqs, strlen(seqs));
        Construction c = {0};
        strcpy(c.seq, seqs);
        Domains d;
        if (!constraints_necessary(r->p, r->s, &c, &d, NULL))
            goto invalid;
        Fold f = {.ok = true, .energy = json_object_get_double(get(best, "energy_kcal_mol"))};
        strcpy(f.structure, ss);
        if (!research_diagnose(r->s, &b->best, &f))
            goto invalid;
        research_measure(r->p, r->s, &b->best);
        b->best_known = true;
    }
    if (b->pending) {
        Construction c = {0};
        memcpy(c.seq, b->seq, sizeof(b->seq));
        Domains d;
        if (!constraints_necessary(r->p, r->s, &c, &d, NULL))
            goto invalid;
    }
    if (b->solution && (!b->best_known || b->best.fp || b->best.fn))
        goto invalid;
    return true;
invalid:
    snprintf(error, cap, "invalid systematic partition/cursor/counters; no coverage claim");
    return false;
}
const ResearchCandidate *research_best(const Research *r) {
    const ResearchCandidate *c = r->best < 0 ? NULL : &r->candidates[r->best];
    if (r->systematic && r->systematic->best_known) {
        const ResearchCandidate *b = &r->systematic->best;
        if (!c || b->f1 > c->f1 || (b->f1 == c->f1 && b->fp < c->fp))
            c = b;
    }
    return c;
}
const char *research_solver_status(const Research *r, bool feasible) {
    bool unsupported = json_object_array_length(r->p->unsupported) > 0;
    for (int i = 0; i < r->p->constraint_count; i++)
        unsupported |= r->p->constraints[i].kind == CT_UNKNOWN;
    if (unsupported)
        return "UNSUPPORTED";
    const ResearchCandidate *c = research_best(r);
    if (c && !c->fp && !c->fn)
        return "SOLVED_LOCAL";
    if (!feasible) {
        Construction empty = {0};
        Domains d;
        if (!constraints_necessary(r->p, r->s, &empty, &d, NULL))
            return "UNSAT_LOCAL";
    }
    if (r->systematic && r->systematic->exhausted && systematic_invariant(r->systematic))
        return "UNSAT_LOCAL";
    return "INCOMPLETE";
}
