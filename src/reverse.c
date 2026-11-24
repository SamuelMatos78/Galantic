#include "systematic.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <limits.h>
#include <unistd.h>

/* Engine C starts with a complete admissible sequence. Changes of unpaired
 * positions are attempted before coordinated target-pair/helix replacements.
 * Observed competing pairs are proposal constraints only, never B's pruning. */
#define REVERSE_GROUP_CAP 48
#define REVERSE_GROUP_MAX 5
typedef struct {
    int ids[REVERSE_GROUP_MAX], size, observed_conflicts, score;
} ReverseGroup;
typedef struct {
    const int *missing;
    const int *affinity, *observed;
    int m, best_count;
    ReverseGroup *best;
} GroupEnumeration;
typedef struct {
    int id, minimum, ties, lost[GL_NODES];
} StemInterference;
static bool group_before(const ReverseGroup *a, const ReverseGroup *b) {
    if (a->size != b->size)
        return a->size > b->size; /* expose coordinated hypotheses within small C budgets */
    if (a->observed_conflicts != b->observed_conflicts)
        return a->observed_conflicts > b->observed_conflicts;
    if (a->score != b->score)
        return a->score > b->score;
    for (int k = 0; k < a->size; k++)
        if (a->ids[k] != b->ids[k])
            return a->ids[k] < b->ids[k];
    return false;
}
static void keep_group(ReverseGroup best[REVERSE_GROUP_CAP], int *count, const ReverseGroup *group) {
    int at = 0;
    while (at < *count && !group_before(group, &best[at]))
        at++;
    if (at >= REVERSE_GROUP_CAP)
        return;
    int end = *count < REVERSE_GROUP_CAP ? (*count)++ : REVERSE_GROUP_CAP - 1;
    for (int k = end; k > at; k--)
        best[k] = best[k - 1];
    best[at] = *group;
}
static void enumerate_groups(GroupEnumeration *ctx, int chosen[REVERSE_GROUP_MAX], int size,
                             int depth, int first) {
    if (depth == size) {
        ReverseGroup group = {.size = size};
        for (int k = 0; k < size; k++)
            group.ids[k] = ctx->missing[chosen[k]];
        for (int a = 0; a < size; a++)
            for (int b = a + 1; b < size; b++) {
                int x = chosen[a] * ctx->m + chosen[b];
                group.observed_conflicts += ctx->observed[x];
                group.score += ctx->affinity[x];
            }
        keep_group(ctx->best, &ctx->best_count, &group);
        return;
    }
    for (int k = first; k <= ctx->m - (size - depth); k++) {
        chosen[depth] = k;
        enumerate_groups(ctx, chosen, size, depth + 1, k + 1);
    }
}
static int group_max_size(int missing) {
    if (missing <= 8)
        return missing < REVERSE_GROUP_MAX ? missing : REVERSE_GROUP_MAX;
    return missing <= 12 ? 3 : 2;
}
static int combinations_bounded(int n, int k, int limit) {
    if (k > n || k < 0)
        return 0;
    if (k > n - k)
        k = n - k;
    uint64_t value = 1;
    for (int i = 1; i <= k; i++) {
        value = value * (uint64_t)(n - k + i) / (uint64_t)i;
        if (value >= (uint64_t)limit)
            return limit;
    }
    return (int)value;
}
int reverse_group_count(const Research *r, const ResearchCandidate *source) {
    int m = 0;
    for (int id = 1; id < r->s->count; id++)
        if (r->s->nodes[id].type == STEM && source->stem_correct[id] < r->s->nodes[id].pair_count)
            m++;
    if (m < 2)
        return 0;
    int groups = 0, max_size = group_max_size(m);
    for (int size = 2; size <= max_size; size++) {
        int count = combinations_bounded(m, size, REVERSE_GROUP_CAP);
        groups = count >= REVERSE_GROUP_CAP - groups ? REVERSE_GROUP_CAP : groups + count;
    }
    return groups;
}
static int pair_affinity(const Research *r, const ResearchCandidate *source,
                         const StemInterference *a, const StemInterference *b, bool observe_joint) {
    const Component *na = &r->s->nodes[a->id], *nb = &r->s->nodes[b->id];
    int shared = 0, joint = 0, joint_lost = 0;
    for (int id = 1; id < r->s->count; id++)
        if (r->s->nodes[id].type == STEM && source->stem_correct[id] == r->s->nodes[id].pair_count)
            shared += a->lost[id] < b->lost[id] ? a->lost[id] : b->lost[id];
    for (int i = 0; observe_joint && i < r->count; i++) {
        const ResearchCandidate *c = &r->candidates[i];
        if (c->status != 1 || c->stem_correct[a->id] != na->pair_count ||
            c->stem_correct[b->id] != nb->pair_count)
            continue;
        joint++;
        for (int id = 1; id < r->s->count; id++)
            if (r->s->nodes[id].type == STEM && source->stem_correct[id] == r->s->nodes[id].pair_count &&
                c->stem_correct[id] < r->s->nodes[id].pair_count)
                joint_lost++;
    }
    /* Shared losses identify a structural interaction worth repairing jointly.
     * Joint recoveries with preserved stems break ties; this is only C's order. */
    return shared * 100 + joint * 10 - joint_lost;
}
static bool predicted_partner_map(const char *structure, int n, int partner[GL_MAX]) {
    int stack[GL_MAX], depth = 0;
    if (!structure || strlen(structure) != (size_t)n)
        return false;
    for (int i = 0; i < n; i++) {
        partner[i] = -1;
        if (structure[i] == '(')
            stack[depth++] = i;
        else if (structure[i] == ')') {
            if (!depth)
                return false;
            int j = stack[--depth];
            partner[i] = j;
            partner[j] = i;
        } else if (structure[i] != '.')
            return false;
    }
    return depth == 0;
}
static int nearest_stem_specialist(const Research *r, const ResearchCandidate *source, int stem_id) {
    const Component *stem = &r->s->nodes[stem_id];
    int best = -1, best_edits = INT_MAX;
    for (int i = 0; i < r->count; i++) {
        const ResearchCandidate *c = &r->candidates[i];
        if (c->status != 1 || c->stem_correct[stem_id] != stem->pair_count)
            continue;
        int edits = 0;
        for (int k = 0; k < r->s->n; k++)
            edits += source->seq[k] != c->seq[k];
        if (edits < best_edits ||
            (edits == best_edits && best >= 0 && c->complete_stems > r->candidates[best].complete_stems) ||
            (edits == best_edits && best >= 0 && c->complete_stems == r->candidates[best].complete_stems &&
             c->f1 > r->candidates[best].f1) ||
            (edits == best_edits && best >= 0 && c->complete_stems == r->candidates[best].complete_stems &&
             c->f1 == r->candidates[best].f1 && c->id < r->candidates[best].id)) {
            best = i;
            best_edits = edits;
        }
    }
    return best;
}
static int energy_pair_candidate(Research *r, const ResearchCandidate *source,
                                 const Structure *predicted, uint64_t operation,
                                 Construction *out, int cap) {
    Pair pairs[GL_MAX / 2];
    int scores[GL_MAX / 2], count = 0;
    for (int i = 0; i < r->s->n; i++) {
        int j = r->s->partner[i];
        if (j <= i)
            continue;
        int owner = r->s->owner[i];
        int score = source->stem_correct[owner] == r->s->nodes[owner].pair_count ? 1 : 0;
        if ((predicted->partner[i] >= 0 && predicted->partner[i] != j) ||
            (predicted->partner[j] >= 0 && predicted->partner[j] != i))
            score += 4;
        pairs[count] = (Pair){i, j};
        scores[count++] = score;
    }
    if (!count)
        return 0;
    /* Visit pairs displaced by observed MFE contacts first, then already-correct
     * target stems. This tunes target stability without changing unrelated bases. */
    for (int i = 1; i < count; i++) {
        Pair pair = pairs[i];
        int score = scores[i], j = i;
        while (j > 0 && (scores[j - 1] < score ||
                         (scores[j - 1] == score && pairs[j - 1].left > pair.left))) {
            pairs[j] = pairs[j - 1];
            scores[j] = scores[j - 1];
            j--;
        }
        pairs[j] = pair;
        scores[j] = score;
    }
    Pair selected = pairs[operation % (uint64_t)count];
    int old_type = -1;
    for (int z = 0; z < 6; z++)
        if (source->seq[selected.left] == gl_pairs[z][0] &&
            source->seq[selected.right] == gl_pairs[z][1]) {
            old_type = z;
            break;
        }
    if (old_type < 0)
        return 0;
    Construction seed = {0};
    strcpy(seed.seq, source->seq);
    char preferred[GL_MAX + 1];
    strcpy(preferred, source->seq);
    int desired_type = (old_type + 1 + (int)(operation / (uint64_t)count % 5)) % 6;
    preferred[selected.left] = gl_pairs[desired_type][0];
    preferred[selected.right] = gl_pairs[desired_type][1];
    bool active[GL_MAX] = {0};
    active[selected.left] = active[selected.right] = true;
    int made = research_repair(r->p, r->s, &seed, preferred, active, (Pair){-1, -1},
                               r->seed ^ source->hash ^ operation, r->node_budget, out, cap,
                               &r->csp_nodes, &r->csp_pruned);
    return made;
}
int reverse_group_select(const Research *r, const ResearchCandidate *source, uint64_t operation,
                         int ids[REVERSE_GROUP_MAX]) {
    int missing[GL_NODES], m = 0;
    for (int id = 1; id < r->s->count; id++)
        if (r->s->nodes[id].type == STEM && source->stem_correct[id] < r->s->nodes[id].pair_count)
            missing[m++] = id;
    if (!m)
        return 0;
    StemInterference *profile = gl_alloc((size_t)m * sizeof(*profile));
    int *edits = gl_alloc((size_t)(r->count ? r->count : 1) * sizeof(*edits));
    for (int i = 0; i < r->count; i++) {
        edits[i] = INT_MAX;
        if (r->candidates[i].status == 1) {
            edits[i] = 0;
            for (int k = 0; k < r->s->n; k++)
                edits[i] += source->seq[k] != r->candidates[i].seq[k];
        }
    }
    for (int x = 0; x < m; x++) {
        profile[x].id = missing[x];
        profile[x].minimum = INT_MAX;
        for (int i = 0; i < r->count; i++) {
            const ResearchCandidate *c = &r->candidates[i];
            if (c->status != 1 || c->stem_correct[missing[x]] != r->s->nodes[missing[x]].pair_count)
                continue;
            if (edits[i] < profile[x].minimum)
                profile[x].minimum = edits[i];
        }
        if (profile[x].minimum == INT_MAX)
            continue;
        for (int i = 0; i < r->count; i++) {
            const ResearchCandidate *c = &r->candidates[i];
            if (c->status != 1 || c->stem_correct[missing[x]] != r->s->nodes[missing[x]].pair_count)
                continue;
            if (edits[i] != profile[x].minimum)
                continue;
            if (profile[x].ties >= 128)
                break;
            profile[x].ties++;
            for (int id = 1; id < r->s->count; id++)
                if (r->s->nodes[id].type == STEM &&
                    source->stem_correct[id] == r->s->nodes[id].pair_count &&
                    c->stem_correct[id] < r->s->nodes[id].pair_count)
                    profile[x].lost[id]++;
        }
    }
    ReverseGroup best[REVERSE_GROUP_CAP];
    int groups = 0;
    int *affinity = gl_alloc((size_t)m * (size_t)m * sizeof(*affinity));
    int *observed = gl_alloc((size_t)m * (size_t)m * sizeof(*observed));
    memset(affinity, 0, (size_t)m * (size_t)m * sizeof(*affinity));
    memset(observed, 0, (size_t)m * (size_t)m * sizeof(*observed));
    int predicted_partner[GL_MAX];
    bool observed_structure = predicted_partner_map(source->predicted, r->s->n, predicted_partner);
    if (observed_structure)
        for (int i = 0; i < r->s->n; i++) {
            int j = predicted_partner[i];
            if (j <= i || r->s->partner[i] == j)
                continue;
            int left_owner = r->s->owner[i], right_owner = r->s->owner[j];
            if (left_owner == right_owner || r->s->nodes[left_owner].type != STEM ||
                r->s->nodes[right_owner].type != STEM)
                continue;
            for (int a = 0; a < m; a++)
                if (profile[a].id == left_owner)
                    for (int b = 0; b < m; b++)
                        if (profile[b].id == right_owner) {
                            observed[a * m + b]++;
                            observed[b * m + a]++;
                        }
        }
    for (int a = 0; a < m; a++)
        for (int b = a + 1; b < m; b++) {
            int value = pair_affinity(r, source, &profile[a], &profile[b], m <= 16);
            affinity[a * m + b] = affinity[b * m + a] = value;
        }
    /* Larger groups are bounded to at most five stems and only used when the
     * missing set is small. Each proposal is repaired and physically checked. */
    GroupEnumeration enumeration = {.missing = missing, .affinity = affinity,
                                    .observed = observed, .m = m, .best = best};
    int chosen_indices[REVERSE_GROUP_MAX], max_size = group_max_size(m);
    for (int size = 2; size <= max_size; size++)
        enumerate_groups(&enumeration, chosen_indices, size, 0, 0);
    groups = enumeration.best_count;
    int singles = m < 16 ? m : 16;
    int total = groups + singles;
    if (operation >= (uint64_t)total) {
        free(affinity);
        free(observed);
        free(profile);
        free(edits);
        return 0;
    }
    if (operation < (uint64_t)groups) {
        memcpy(ids, best[operation].ids, sizeof(best[operation].ids));
        int size = best[operation].size;
        free(affinity);
        free(observed);
        free(profile);
        free(edits);
        return size;
    }
    int pick = (int)(operation - (uint64_t)groups), chosen = 0;
    /* Singles with observed lower edit cost and fewer collateral losses run first. */
    for (int rank = 0; rank <= pick; rank++) {
        int next = -1;
        for (int x = 0; x < m; x++) {
            if (profile[x].id < 0)
                continue;
            if (next < 0 || profile[x].minimum < profile[next].minimum ||
                (profile[x].minimum == profile[next].minimum && profile[x].id < profile[next].id))
                next = x;
        }
        if (next < 0)
            break;
        chosen = next;
        profile[next].id = -1;
    }
    ids[0] = missing[chosen];
    for (int i = 1; i < REVERSE_GROUP_MAX; i++)
        ids[i] = 0;
    free(affinity);
    free(observed);
    free(profile);
    free(edits);
    return 1;
}
int reverse_candidates(Research *r, const ResearchCandidate *source, uint64_t operation,
                       Construction *out, int cap) {
    Structure predicted;
    char error[128];
    if (!structure_parse(&predicted, source->predicted, error, sizeof(error)))
        return 0;
    int group_ids[REVERSE_GROUP_MAX] = {0};
    int group_slots = reverse_group_count(r, source);
    int group_size = 0;
    if (r->systematic && source->target_energy_known && operation % 4 == 3) {
        int made = energy_pair_candidate(r, source, &predicted, operation / 4, out, cap);
        structure_free(&predicted);
        return made;
    }
    if (group_slots && operation % 4 != 3) {
        uint64_t group_operation = ((operation / 4) * 3 + (operation % 4)) % (uint64_t)group_slots;
        group_size = reverse_group_select(r, source, group_operation, group_ids);
    } else
        operation /= 4;
    if (group_size) {
        Construction seed = {0};
        strcpy(seed.seq, source->seq);
        bool active[GL_MAX] = {0};
        bool selected_stem[GL_NODES] = {0};
        for (int g = 0; g < group_size; g++) {
            const Component *stem = &r->s->nodes[group_ids[g]];
            selected_stem[group_ids[g]] = true;
            int specialist = nearest_stem_specialist(r, source, group_ids[g]);
            const ResearchCandidate *donor = specialist >= 0 ? &r->candidates[specialist] : NULL;
            for (int k = 0; k < stem->count; k++) {
                int pos = stem->positions[k];
                active[pos] = true;
                if (donor)
                    seed.seq[pos] = donor->seq[pos];
            }
        }
        /* Keep the source's loop bases while assembling stem pieces. Include the
         * other end of any observed conflict touching a selected stem. A correct
         * neighboring stem changes only when physics shows
         * that its bases participate in the conflict. */
        for (int i = 0; i < r->s->n; i++)
            if (active[i] && predicted.partner[i] >= 0 && predicted.partner[i] != r->s->partner[i])
                active[predicted.partner[i]] = true;
        Pair forbidden = {-1, -1};
        for (int i = 0; i < r->s->n; i++) {
            int j = predicted.partner[i];
            if (j <= i || r->s->partner[i] == j)
                continue;
            int a = r->s->owner[i], b = r->s->owner[j];
            if (a != b && selected_stem[a] && selected_stem[b]) {
                forbidden = (Pair){i, j};
                break;
            }
        }
        structure_free(&predicted);
        int count = research_repair(r->p, r->s, &seed, seed.seq, active, forbidden,
                                    r->seed ^ operation ^ source->hash, r->node_budget, out, cap,
                                    &r->csp_nodes, &r->csp_pruned);
        for (int k = 0; k < count; k++) {
            out[k].reverse_group_size = (uint8_t)group_size;
            for (int g = 0; g < group_size; g++)
                out[k].reverse_group[g] = (uint16_t)group_ids[g];
        }
        return count;
    }
    int unpaired[GL_MAX], count = 0;
    Pair conflicts[GL_MAX];
    int edges = 0;
    for (int i = 0; i < r->s->n; i++) {
        if (r->s->partner[i] < 0 && predicted.partner[i] >= 0 && gl_pop(r->p->domains[i]) > 1)
            unpaired[count++] = i;
        if (predicted.partner[i] > i && predicted.partner[i] != r->s->partner[i])
            conflicts[edges++] = (Pair){i, predicted.partner[i]};
    }
    Construction seed = {0};
    strcpy(seed.seq, source->seq);
    bool active[GL_MAX] = {0};
    Pair forbidden = {-1, -1};
    if (count && operation < (uint64_t)count * 4) {
        int pos = unpaired[(operation / 4) % (uint64_t)count];
        active[pos] = true;
        forbidden = (Pair){pos, predicted.partner[pos]};
        if (operation % 4 == 3) {
            int owner = r->s->owner[pos];
            for (int k = 0; k < r->s->nodes[owner].count; k++) {
                int q = r->s->nodes[owner].positions[k];
                if (r->s->partner[q] < 0)
                    active[q] = true;
            }
        }
    } else if (edges) {
        forbidden = conflicts[operation % (uint64_t)edges];
        active[forbidden.left] = active[forbidden.right] = true;
    } else {
        for (int i = 0; i < r->s->n; i++)
            if (r->s->partner[i] > i && predicted.partner[i] != r->s->partner[i]) {
                active[i] = active[r->s->partner[i]] = true;
                break;
            }
    }
    structure_free(&predicted);
    return research_repair(r->p, r->s, &seed, source->seq, active, forbidden, r->seed ^ operation,
                           r->node_budget, out, cap, &r->csp_nodes, &r->csp_pruned);
}
void reverse_configure(Research *r) {
    const char *bin = getenv("RNAEVAL_BIN");
    if (!bin || !*bin)
        bin = "RNAeval";
    char resolved[4096] = {0};
    if (strchr(bin, '/'))
        snprintf(resolved, sizeof(resolved), "%s", bin);
    else {
        char *paths = strdup(getenv("PATH") ? getenv("PATH") : ""), *save = NULL;
        for (char *d = strtok_r(paths, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
            snprintf(resolved, sizeof(resolved), "%s/%s", d, bin);
            if (!access(resolved, X_OK))
                break;
            resolved[0] = 0;
        }
        free(paths);
    }
    uint64_t hash = UINT64_C(14695981039346656037);
    FILE *f = fopen(resolved, "rb");
    if (f) {
        int ch;
        while ((ch = fgetc(f)) != EOF) {
            hash ^= (unsigned char)ch;
            hash *= UINT64_C(1099511628211);
        }
        fclose(f);
    }
    research_hex(hash, r->systematic->energy_context);
    for (int i = 0; i < r->count; i++)
        if (strcmp(r->candidates[i].target_energy_context, r->systematic->energy_context))
            r->candidates[i].target_energy_known = false;
}
void reverse_energy(Research *r, ResearchCandidate *c) {
    Systematic *b = r->systematic;
    if (!b || b->run_target_evals >= b->target_evals)
        return;
    /* Both structures are evaluated by the SAME RNAeval process/configuration;
     * agreement with MFE guards a mismatched physical installation. */
    Fold target = thermodynamics_fold(c->seq, true, r->p->target, r->timeout);
    b->run_target_evals++;
    b->energy_calls++;
    if (b->run_target_evals >= b->target_evals || !target.ok || !isfinite(target.energy))
        return;
    Fold competitor = thermodynamics_fold(c->seq, true, c->predicted, r->timeout);
    b->run_target_evals++;
    b->energy_calls++;
    if (!competitor.ok || !isfinite(competitor.energy) || !isfinite(target.energy - competitor.energy) ||
        fabs(competitor.energy - c->energy) > 0.05)
        return;
    c->target_energy_known = true;
    strcpy(c->target_energy_context, b->energy_context);
    c->target_energy = target.energy;
    c->competitor_energy = competitor.energy;
    c->energy_gap = target.energy - competitor.energy;
}
