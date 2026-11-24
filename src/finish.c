#include "research.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    int left, right, option;
    double score, target_energy;
} FinishMove;

static void apply(char *seq, FinishMove move) {
    if (move.right < 0)
        seq[move.left] = gl_bases[move.option];
    else {
        seq[move.left] = gl_pairs[move.option][0];
        seq[move.right] = gl_pairs[move.option][1];
    }
}

static int ranked(const void *a, const void *b) {
    const FinishMove *x = a, *y = b;
    if (x->score != y->score)
        return x->score < y->score ? -1 : 1;
    if (x->target_energy != y->target_energy)
        return x->target_energy < y->target_energy ? -1 : 1;
    if (x->left != y->left)
        return x->left - y->left;
    return x->option - y->option;
}

static bool already_folded(const Construction *visited, int count, const char *seq) {
    for (int i = 0; i < count; i++)
        if (!strcmp(visited[i].seq, seq))
            return true;
    return false;
}

int finishing_candidates(const Puzzle *p, const Structure *target, const Construction *source,
                         const Fold *fold, const Construction *visited, int visits,
                         Construction *out, int cap, int *energy_calls, int energy_budget,
                         double timeout) {
    int remaining = energy_budget - *energy_calls;
    if (remaining < 2 || cap < 1 || !fold->ok)
        return 0;
    Structure rival;
    char error[128];
    if (!structure_parse(&rival, fold->structure, error, sizeof(error)))
        return 0;

    /* First consider disagreement endpoints, then adjacent loop/stack bases.
     * Target pairs always change as a unit, even across a long span. */
    uint8_t priority[GL_MAX] = {0};
    for (int pos = 0; pos < p->n; pos++)
        if (target->partner[pos] != rival.partner[pos]) {
            priority[pos] = 2;
            if (pos > 0 && !priority[pos - 1])
                priority[pos - 1] = 1;
            if (pos + 1 < p->n && !priority[pos + 1])
                priority[pos + 1] = 1;
        }
    FinishMove *moves = gl_alloc((size_t)(remaining / 2) * sizeof(*moves));
    int count = 0;
    for (int tier = 2; tier > 0; tier--)
        for (int i = 0; i < p->n && *energy_calls <= energy_budget - 2; i++) {
            int j = target->partner[i];
            if (j >= 0 && j < i)
                continue;
            int importance = j < 0 || priority[i] >= priority[j] ? priority[i] : priority[j];
            if (importance != tier)
                continue;
            for (int z = 0; z < (j < 0 ? 4 : 6) && *energy_calls <= energy_budget - 2; z++) {
                char seq[GL_MAX + 1];
                strcpy(seq, source->seq);
                FinishMove move = {.left = i, .right = j, .option = z};
                apply(seq, move);
                if (!strcmp(seq, source->seq) || already_folded(visited, visits, seq))
                    continue;
                int layer;
                if (!research_validate(p, target, seq, &layer)) {
                    GL_TRACE("finishing","discard",
                        gl_json_s(trace_record,"reason","constraints_or_interfaces");
                        gl_trace_mutations(trace_record,source->seq,seq,p->n);
                        json_object_object_add(trace_record,"constraints",constraints_json(p,target,seq,NULL)));
                    continue;
                }
                /* An invalidated rival gives no comparable energy gap. Leave
                 * contact-breaking edits to the structural repair strategy. */
                if ((rival.partner[i] >= 0 && !gl_pair(seq[i], seq[rival.partner[i]])) ||
                    (j >= 0 && rival.partner[j] >= 0 && !gl_pair(seq[j], seq[rival.partner[j]])))
                    continue;
                Fold et = thermodynamics_fold(seq, true, p->target, timeout);
                (*energy_calls)++;
                if (!et.ok)
                    goto done;
                Fold er = thermodynamics_fold(seq, true, fold->structure, timeout);
                (*energy_calls)++;
                if (!er.ok)
                    goto done;
                move.score = et.energy - er.energy;
                move.target_energy = et.energy;
                moves[count++] = move;
                GL_TRACE("finishing","energy_rank",
                    gl_json_d(trace_record,"target_minus_fixed_rival_kcal_mol",move.score);
                    gl_trace_mutations(trace_record,source->seq,seq,p->n));
            }
        }
done:
    qsort(moves, (size_t)count, sizeof(*moves), ranked);
    if (count > cap)
        count = cap;
    for (int i = 0; i < count; i++) {
        Construction *variant = &out[i];
        *variant = *source;
        apply(variant->seq, moves[i]);
        compatibility_measure(variant, target);
        for (int k = 0; k < p->n; k++)
            variant->mutations += variant->seq[k] != p->initial[k];
        int component = target->owner[moves[i].left];
        variant->template_for_node[component] = 0;
        variant->local_family_for_node[component] = 0;
        variant->energy_known = false;
        variant->repair_depth = source->repair_depth + 1;
        variant->repair_component = component;
        variant->repair_template = 0;
    }
    free(moves);
    structure_free(&rival);
    return count;
}
