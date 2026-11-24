#include "galantic.h"
#include <string.h>

/* Canonical partners in gl_bases order (A, U, G, C). */
static const int partner_base[4][2] = {{1, -1}, {0, 2}, {1, 3}, {2, -1}};

static int compatible_count(const int counts[4], int base) {
    int second = partner_base[base][1];
    return counts[partner_base[base][0]] + (second < 0 ? 0 : counts[second]);
}

static bool unwanted_stack_candidate(const Construction *c, const Structure *s, int i, int j) {
    return j >= i + 6 && j < s->n &&
           gl_pair(c->seq[i], c->seq[j]) && gl_pair(c->seq[i + 1], c->seq[j - 1]);
}

/* Suffix histograms preserve the original contact and stack counts.
 * Each step adds the far endpoint that has just reached the minimum span. */
void compatibility_measure(Construction *c,const Structure *s) {
    c->risk_pairs = c->risk_stems = c->risk_nonadjacent = c->mutations = 0;
    memset(c->counts, 0, sizeof(c->counts));
    target_pair_counts(s, c->seq, c->pair_counts);
    int bases[GL_MAX], counts[4] = {0}, stacks[4][4] = {{0}};
    int owners[GL_NODES][4], children[GL_NODES][4];
    memset(owners, 0, (size_t)s->count * sizeof(*owners));
    memset(children, 0, (size_t)s->count * sizeof(*children));
    for (int i = 0; i < s->n; i++)
        bases[i] = gl_base(c->seq[i]);

    for (int i = s->n - 1; i >= 0; i--) {
        int j = i + 4;
        if (j < s->n && bases[j] >= 0) {
            int owner = s->owner[j], parent = s->nodes[owner].parent;
            counts[bases[j]]++;
            owners[owner][bases[j]]++;
            if (parent >= 0)
                children[parent][bases[j]]++;
        }
        j = i + 6;
        if (j < s->n && bases[j] >= 0 && bases[j - 1] >= 0)
            stacks[bases[j]][bases[j - 1]]++;

        int base = bases[i];
        if (base < 0)
            continue;
        c->counts[base]++;
        int owner = s->owner[i], parent = s->nodes[owner].parent;
        int contacts = compatible_count(counts, base);
        int nearby = compatible_count(owners[owner], base) + compatible_count(children[owner], base);
        if (parent >= 0)
            nearby += compatible_count(owners[parent], base);
        int target = s->partner[i];
        if (target >= i + 4 && gl_pair(c->seq[i], c->seq[target])) {
            contacts--;
            int other = s->owner[target];
            if (owner == other || parent == other || s->nodes[other].parent == owner)
                nearby--;
        }
        c->risk_pairs += contacts;
        c->risk_nonadjacent += contacts - nearby;

        if (i + 6 >= s->n || bases[i + 1] < 0)
            continue;
        for (int k = 0; k < 2; k++) {
            int match = partner_base[base][k];
            if (match >= 0)
                c->risk_stems += compatible_count(stacks[match], bases[i + 1]);
        }
        int inner_target = s->partner[i + 1] + 1;
        c->risk_stems -= unwanted_stack_candidate(c, s, i, target);
        if (inner_target != target)
            c->risk_stems -= unwanted_stack_candidate(c, s, i, inner_target);
    }
}
