#include "research.h"
#include "systematic.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <math.h>
#include <errno.h>
#include <limits.h>

volatile sig_atomic_t research_stopped;
static void stop_research(int sig) { research_stopped = sig; }
bool research_candidate_better(const ResearchCandidate *a, const ResearchCandidate *b) {
    if (a->f1 != b->f1)
        return a->f1 > b->f1;
    if (a->complete_stems != b->complete_stems)
        return a->complete_stems > b->complete_stems;
    if (a->components != b->components)
        return a->components > b->components;
    if (a->tp != b->tp)
        return a->tp > b->tp;
    if (a->fp != b->fp)
        return a->fp < b->fp;
    bool a_energy_known = a->target_energy_known && a->target_energy_context[0];
    bool b_energy_known = b->target_energy_known && b->target_energy_context[0];
    if (a_energy_known != b_energy_known)
        return a_energy_known;
    if (a_energy_known && b_energy_known &&
        !strcmp(a->target_energy_context, b->target_energy_context) &&
        a->energy_gap != b->energy_gap)
        return a->energy_gap < b->energy_gap;
    if (a->energy != b->energy)
        return a->energy < b->energy;
    return a->id < b->id;
}
static int champion(const Research *r, uint64_t rank) {
    int top[8], count = 0;
    for (int i = 0; i < r->count; i++)
        if (r->candidates[i].status == 1) {
            int at = count;
            while (at > 0 && research_candidate_better(&r->candidates[i], &r->candidates[top[at - 1]]))
                at--;
            if (at < 8) {
                int end = count < 8 ? count++ : 7;
                for (int j = end; j > at; j--)
                    top[j] = top[j - 1];
                top[at] = i;
            }
        }
    return count ? top[rank % (uint64_t)count] : -1;
}
static int complement(const Research *r, int a, int b) {
    int n = 0;
    for (int i = 0; i < RESEARCH_BITS; i++)
        n += __builtin_popcountll(r->candidates[b].correct[i] & ~r->candidates[a].correct[i]);
    for (int i = 0; i < RESEARCH_NODE_BITS; i++)
        n += __builtin_popcountll(r->candidates[b].component_ok[i] & ~r->candidates[a].component_ok[i]);
    return n;
}
static int specialist(const Research *r, int node) {
    int best = -1;
    for (int i = 0; i < r->count; i++)
        if (r->candidates[i].status == 1) {
            const ResearchCandidate *c = &r->candidates[i];
            int gain = r->s->nodes[node].type == STEM
                           ? c->stem_correct[node]
                           : !!(c->component_ok[node / 64] & (UINT64_C(1) << (node % 64)));
            int old =
                best < 0 ? -1
                : r->s->nodes[node].type == STEM
                    ? r->candidates[best].stem_correct[node]
                    : !!(r->candidates[best].component_ok[node / 64] & (UINT64_C(1) << (node % 64)));
            if (gain > old || (gain == old && best >= 0 && c->uses < r->candidates[best].uses))
                best = i;
        }
    return best;
}
static int diverse(const Research *r, uint64_t cursor) {
    if (r->best < 0)
        return -1;
    int chosen = -1;
    double best = -1;
    for (int i = 0; i < r->count; i++)
        if (r->candidates[i].status == 1) {
            double score = research_pair_distance(&r->candidates[i], &r->candidates[r->best], r->s->n) +
                           2 * complement(r, r->best, i);
            score /= 1.0 + (double)(r->candidates[i].uses / 4);
            score += ((r->candidates[i].id + cursor) % 7) * 0.001;
            if (score > best) {
                best = score;
                chosen = i;
            }
        }
    return chosen;
}
struct json_object *research_populations_json(const Research *r) {
    struct json_object *o = json_object_new_object(), *global = json_object_new_array(),
                       *local = json_object_new_array(), *ds = json_object_new_array(),
                       *conflicts = json_object_new_array(), *pending = json_object_new_object();
    int selected[8], count = 0;
    for (int k = 0; k < 8; k++) {
        int id = champion(r, (uint64_t)k);
        if (id < 0)
            break;
        bool seen = false;
        for (int j = 0; j < count; j++)
            seen |= selected[j] == id;
        if (seen)
            break;
        selected[count++] = id;
        json_object_array_add(global, json_object_new_int64((int64_t)r->candidates[id].id));
    }
    for (int id = 1; id < r->s->count; id++) {
        int index = specialist(r, id);
        if (index < 0)
            continue;
        struct json_object *v = json_object_new_object();
        gl_json_i(v, "component", id);
        gl_json_i(v, "candidate", (int64_t)r->candidates[index].id);
        gl_json_i(v, "correct_target_pairs", r->candidates[index].stem_correct[id]);
        json_object_array_add(local, v);
    }
    int diverse_ids[8], nd = 0;
    for (int k = 0; k < 8; k++) {
        int best = -1, score = -1;
        for (int i = 0; i < r->count; i++)
            if (r->candidates[i].status == 1) {
                bool seen = false;
                int d = INT_MAX;
                for (int j = 0; j < nd; j++) {
                    seen |= diverse_ids[j] == i;
                    int x = research_pair_distance(&r->candidates[i], &r->candidates[diverse_ids[j]],
                                                   r->s->n);
                    if (x < d)
                        d = x;
                }
                if (!nd)
                    d = r->best == i ? r->s->n : 0;
                if (!seen && d > score) {
                    score = d;
                    best = i;
                }
            }
        if (best < 0 || (nd && score == 0))
            break;
        diverse_ids[nd++] = best;
        json_object_array_add(ds, json_object_new_int64((int64_t)r->candidates[best].id));
    }
    for (int i = 0; i < r->count; i++)
        if (r->candidates[i].status == 1 && r->candidates[i].removed > 0)
            json_object_array_add(conflicts, json_object_new_int64((int64_t)r->candidates[i].id));
    int quota = r->frontier / RESEARCH_STRATEGIES;
    if (quota < 1)
        quota = 1;
    for (int k = 0; k < RESEARCH_STRATEGIES; k++) {
        struct json_object *v = json_object_new_array();
        for (int i = 0; i < r->count && json_object_array_length(v) < (size_t)quota; i++)
            if (!r->candidates[i].status && r->candidates[i].strategy == k)
                json_object_array_add(v, json_object_new_int64((int64_t)r->candidates[i].id));
        json_object_object_add(pending, research_names[k], v);
    }
    json_object_object_add(o, "global_champions", global);
    json_object_object_add(o, "component_specialists", local);
    json_object_object_add(o, "structurally_diverse", ds);
    json_object_object_add(o, "conflict_resolvers", conflicts);
    json_object_object_add(o, "pending_reserved_by_strategy", pending);
    return o;
}
static bool job_seen(const Research *r, int strategy, uint64_t source, uint64_t donor, uint64_t op) {
    for (int i = 0; i < r->job_count; i++) {
        const ResearchJob *j = &r->jobs[i];
        if (j->strategy == strategy && j->source == source && j->donor == donor && j->operation == op)
            return true;
    }
    return false;
}
static int choose_arm(const Research *r) {
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        if ((r->enabled & (1 << k)) && !r->arms[k].jobs)
            return k;
    if (r->generation % 8 == 0) {
        for (int z = 0; z < RESEARCH_STRATEGIES; z++) {
            int k = (int)((r->generation / 8 + (uint64_t)z) % RESEARCH_STRATEGIES);
            if (r->enabled & (1 << k))
                return k;
        }
    }
    double score = -1;
    int best = -1;
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        if (r->enabled & (1 << k)) {
            const ResearchArm *a = &r->arms[k];
            double x = (a->reward + 1) / (a->folds + 1.0) + 1.0 / (a->jobs + 1.0);
            x /= 1.0 + a->empty_jobs / (a->jobs + 1.0);
            if (x > score) {
                score = x;
                best = k;
            }
        }
    return best;
}
int research_conflict_source(const Research *r, uint64_t cursor) {
    if (r->best < 0)
        return -1;
    if (!r->systematic || !(cursor & 1))
        return r->best;
    const ResearchCandidate *champion = &r->candidates[r->best];
    int energy_best = -1;
    for (int i = 0; i < r->count; i++) {
        const ResearchCandidate *c = &r->candidates[i];
        if (c->status != 1 || !c->target_energy_known ||
            strcmp(c->target_energy_context, r->systematic->energy_context))
            continue;
        if (energy_best < 0 || c->energy_gap < r->candidates[energy_best].energy_gap ||
            (c->energy_gap == r->candidates[energy_best].energy_gap &&
             research_candidate_better(c, &r->candidates[energy_best])))
            energy_best = i;
    }
    if (energy_best < 0)
        return r->best;
    const ResearchCandidate *energy_candidate = &r->candidates[energy_best];
    if (!champion->target_energy_known ||
        strcmp(champion->target_energy_context, r->systematic->energy_context) ||
        energy_candidate->energy_gap + 0.05 < champion->energy_gap)
        return energy_best;
    return r->best;
}
int research_recombination_source(const Research *r, uint64_t cursor) {
    if (!r)
        return -1;
    int quality_source = champion(r, cursor % 4);
    if (!r->selection || !r->systematic || cursor % 4 != 3)
        return quality_source;
    int energy_source = research_conflict_source(r, cursor);
    return energy_source >= 0 ? energy_source : quality_source;
}
static int source_for(Research *r, int strategy, uint64_t cursor) {
    if (r->best < 0)
        return -1;
    if (!r->selection)
        return champion(r, cursor % 4);
    if (strategy == RS_RECOMBINE)
        return research_recombination_source(r, cursor);
    if (strategy == RS_DIVERSITY || strategy == RS_CSP)
        return diverse(r, cursor);
    if (strategy == RS_MUTATE || strategy == RS_PARAMETRIC) {
        int node = 1 + (int)(cursor % (uint64_t)(r->s->count - 1));
        return specialist(r, node);
    }
    if (strategy == RS_CONFLICT) {
        /* Preserve the champion search and alternate it with a lower-gap
         * measured candidate when the energy improvement is material. */
        if (r->systematic && r->best >= 0)
            return research_conflict_source(r, cursor);
        int best = -1;
        double score = -1;
        for (int i = 0; i < r->count; i++)
            if (r->candidates[i].status == 1) {
                double x = (r->candidates[i].removed + 1.0) / (r->candidates[i].uses + 1.0) +
                           r->candidates[i].f1;
                if (r->systematic && r->candidates[i].target_energy_known)
                    x -= 0.01 * r->candidates[i].energy_gap;
                if (x > score) {
                    score = x;
                    best = i;
                }
            }
        return best;
    }
    return champion(r, cursor % 4);
}
static bool candidate_pair_correct(const ResearchCandidate *c, int left) {
    return !!(c->correct[left / 64] & (UINT64_C(1) << (left % 64)));
}
int research_batch_cap(const Research *r, int strategy, uint64_t source) {
    if (!r)
        return 0;
    if (!source && (strategy == RS_GLB || strategy == RS_PARAMETRIC))
        return r->frontier;
    /* Recombination repairs from one selected stem and one donor. Returning
     * several nearby CSP completions made most later completions exact repeats
     * of already evaluated sequences; schedule those repair neighborhoods as
     * separate jobs so the archive can reject repeats before physical folding. */
    if (strategy == RS_RECOMBINE)
        return 1;
    return r->packet;
}
static int donor_for(const Research *r, int source, int component, uint64_t cursor) {
    if (source < 0)
        return -1;
    int best = -1;
    double score = -1;
    for (int i = 0; i < r->count; i++)
        if (i != source && r->candidates[i].status == 1) {
            int gain = 0;
            if (component > 0 && component < r->s->count) {
                const Component *node = &r->s->nodes[component];
                for (int j = 0; j < node->pair_count; j++) {
                    int left = node->pairs[j].left;
                    gain += candidate_pair_correct(&r->candidates[i], left) &&
                            !candidate_pair_correct(&r->candidates[source], left);
                }
                gain += !!(r->candidates[i].component_ok[component / 64] &
                           (UINT64_C(1) << (component % 64))) &&
                        !(r->candidates[source].component_ok[component / 64] &
                          (UINT64_C(1) << (component % 64)));
            } else
                gain = complement(r, source, i);
            if (!gain)
                continue;
            double x =
                gain + 0.01 * research_pair_distance(&r->candidates[source], &r->candidates[i], r->s->n);
            x /= 1.0 + (double)(r->candidates[i].uses / 8);
            x += ((r->candidates[i].id + cursor) % 7) * 0.0001;
            if (x > score) {
                score = x;
                best = i;
            }
        }
    return best;
}
static bool generate(Research *r, int strategy) {
    ResearchArm *a = &r->arms[strategy];
    bool first = !a->jobs;
    uint64_t cursor = a->cursor++;
    a->jobs++;
    r->generation++;
    int source = source_for(r, strategy, cursor), donor = -1;
    if (strategy == RS_RECOMBINE)
        donor = donor_for(r, source,
                          source >= 0 ? research_recombination_component(
                                            r, r->candidates[source].id, cursor)
                                      : -1,
                          cursor);
    uint64_t sid = source < 0 ? 0 : r->candidates[source].id,
             did = donor < 0 ? 0 : r->candidates[donor].id;
    if (first && (strategy == RS_GLB || strategy == RS_CSP || strategy == RS_PARAMETRIC))
        sid = 0;
    uint64_t max = (uint64_t)r->s->count * (strategy == RS_GLB          ? 48
                                            : strategy == RS_MUTATE     ? 24
                                            : strategy == RS_PARAMETRIC ? 1
                                                                        : 8);
    if (strategy == RS_CONFLICT)
        max = r->systematic ? 64 : 16;
    if (!sid && strategy != RS_CSP)
        max = 1;
    uint64_t operation = cursor % max;
    if (strategy == RS_CONFLICT && sid) {
        /* Conflict ordering is source-specific. A global arm cursor can be far
         * past the highest-priority joint repair when a new champion appears;
         * resume this source's deterministic operation order from its own
         * persisted job history instead. */
        uint64_t source_jobs = 0;
        for (int i = 0; i < r->job_count; i++)
            source_jobs += r->jobs[i].strategy == strategy && r->jobs[i].source == sid;
        operation = source_jobs % max;
    }
    int attempts = 0;
    while (job_seen(r, strategy, sid, did, operation) && (uint64_t)attempts++ < max)
        operation = (operation + 1) % max;
    if ((uint64_t)attempts >= max || (strategy == RS_RECOMBINE && !did)) {
        GL_TRACE("scheduler","skip",
            gl_json_s(trace_record,"strategy",research_names[strategy]);
            gl_json_i(trace_record,"source",(int64_t)sid);
            gl_json_s(trace_record,"reason",strategy==RS_RECOMBINE&&!did?"no_donor":"used_operations"));
        a->empty_jobs++;
        return false;
    }
    if (r->job_count >= r->job_capacity) {
        r->resource_full = true;
        return false;
    }
    r->jobs[r->job_count++] = (ResearchJob){.source = sid,
                                            .donor = did,
                                            .operation = operation,
                                            .generation = r->generation,
                                            .strategy = strategy};
    if (sid)
        r->candidates[sid - 1].uses++;
    if (did)
        r->candidates[did - 1].uses++;
    int cap = research_batch_cap(r, strategy, sid);
    Construction *out = gl_alloc((size_t)cap * sizeof(*out));
    double started = gl_now();
    int made = research_generate(r, strategy, sid, did, operation, out, cap), accepted = 0;
    for (int i = 0; i < made; i++) {
        int index = research_admit(r, out[i].seq, strategy, sid, did);
        if (index >= 0) {
            r->candidates[index].operation = operation;
            r->candidates[index].reverse_group_size = out[i].reverse_group_size;
            memcpy(r->candidates[index].reverse_group, out[i].reverse_group,
                   sizeof(r->candidates[index].reverse_group));
            accepted++;
        } else if (out[i].reverse_group_size) {
            /* A repeated sequence is still useful provenance for the joint
             * repair history even though it must not be evaluated twice. */
            for (int j = 0; j < r->count; j++)
                if (!strcmp(r->candidates[j].seq, out[i].seq)) {
                    r->candidates[j].reverse_group_size = out[i].reverse_group_size;
                    memcpy(r->candidates[j].reverse_group, out[i].reverse_group,
                           sizeof(r->candidates[j].reverse_group));
                    break;
                }
        }
    }
    a->cpu_ms += gl_now() - started;
    GL_TRACE("scheduler","job",
        gl_json_s(trace_record,"strategy",research_names[strategy]);
        gl_json_i(trace_record,"source",(int64_t)sid);
        gl_json_i(trace_record,"donor",(int64_t)did);
        gl_json_i(trace_record,"operation",(int64_t)operation);
        gl_json_i(trace_record,"generated",made);
        gl_json_i(trace_record,"accepted",accepted);
        gl_json_d(trace_record,"duration_ms",gl_now()-started));
    if (!accepted)
        a->empty_jobs++;
    free(out);
    return accepted > 0;
}
static bool eligible(const ResearchCandidate *c, int strategy) {
    if (c->status || c->attempts >= 2)
        return false;
    /* One sequence may be proposed by several motors. Any enabled proposing
     * motor may evaluate it once; physical deduplication remains sequence-wide. */
    int mask = c->origins_mask | (1 << c->strategy);
    return !!(mask & (1 << strategy));
}
bool research_pending_before(const ResearchCandidate *a, const ResearchCandidate *b) {
    if (!a)
        return false;
    if (!b)
        return true;
    /* Imported and initial candidates have generation zero. Evaluate them in
     * admission order before generated proposals can crowd them out; their
     * static construction-risk estimate is not evidence about physical F1. */
    if (a->generation != b->generation)
        return a->generation < b->generation;
    if (!a->generation && a->id != b->id)
        return a->id < b->id;
    if (a->risk_stems != b->risk_stems)
        return a->risk_stems < b->risk_stems;
    if (a->risk_pairs != b->risk_pairs)
        return a->risk_pairs < b->risk_pairs;
    if (a->mutations != b->mutations)
        return a->mutations < b->mutations;
    return a->id < b->id;
}
static int pending(Research *r) {
    int chosen_arm = -1;
    double score = -1;
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        if (r->enabled & (1 << k)) {
            bool exists = false;
            for (int i = 0; i < r->count; i++)
                if (eligible(&r->candidates[i], k)) {
                    exists = true;
                    break;
                }
            if (!exists)
                continue;
            double x = r->folds % 8 == 0 || !r->arms[k].folds
                           ? 1e6 / (1 + r->arms[k].folds)
                           : (r->arms[k].reward + 1) / (r->arms[k].folds + 1.0);
            if (x > score) {
                score = x;
                chosen_arm = k;
            }
        }
    int best = -1;
    for (int i = 0; i < r->count; i++) {
        ResearchCandidate *c = &r->candidates[i];
        if (chosen_arm < 0 || !eligible(c, chosen_arm))
            continue;
        if (best < 0) {
            best = i;
            continue;
        }
        ResearchCandidate *b = &r->candidates[best];
        if (research_pending_before(c, b))
            best = i;
    }
    if (best >= 0)
        r->candidates[best].evaluation_strategy = chosen_arm;
    return best;
}
static int removed_conflicts(const Research *r, const ResearchCandidate *c) {
    if (!c->parent)
        return 0;
    const ResearchCandidate *p = &r->candidates[c->parent - 1];
    if (p->status != 1)
        return 0;
    Structure a, b;
    char e[128];
    if (!structure_parse(&a, p->predicted, e, sizeof(e)))
        return 0;
    if (!structure_parse(&b, c->predicted, e, sizeof(e))) {
        structure_free(&a);
        return 0;
    }
    int n = 0;
    for (int i = 0; i < r->s->n; i++)
        if (a.partner[i] > i && a.partner[i] != r->s->partner[i] && b.partner[i] != a.partner[i])
            n++;
    structure_free(&a);
    structure_free(&b);
    return n;
}
bool research_result(Research *r, int index, const Fold *result, bool from_b, bool cached) {
    ResearchCandidate *c = &r->candidates[index];
    ResearchArm *a = &r->arms[c->evaluation_strategy];
    Fold f = *result;
    if (!research_diagnose(r->s, c, &f)) {
        GL_TRACE("research","fold_failed",
            gl_json_i(trace_record,"candidate",(int64_t)c->id);
            gl_json_i(trace_record,"attempt",c->attempts));
        if (c->attempts)
            c->attempt_results[c->attempts - 1] = 2;
        a->failures++;
        c->status = c->attempts < 2 ? 0 : 2;
        return false;
    }
    if (c->attempts)
        c->attempt_results[c->attempts - 1] = 1;
    c->status = 1;
    if (!cached)
        r->successful++;
    if (!cached)
        reverse_energy(r, c);
    gl_trace_fold(from_b?"systematic":"research",c->seq,r->p,r->s,&f);
    GL_TRACE("research","evaluation",
        gl_json_i(trace_record,"candidate",(int64_t)c->id);
        gl_json_i(trace_record,"cached",cached);
        gl_json_i(trace_record,"systematic",from_b);
        gl_json_d(trace_record,"f1",c->f1);
        if(c->target_energy_known)
            gl_json_d(trace_record,"target_minus_mfe_kcal_mol",c->energy_gap));
    c->removed = removed_conflicts(r, c);
    bool improvement = r->best < 0 || research_candidate_better(c, &r->candidates[r->best]);
    double previous = r->best < 0 ? 0 : r->candidates[r->best].f1;
    uint64_t union_pairs[RESEARCH_BITS] = {0}, union_components[RESEARCH_NODE_BITS] = {0};
    for (int i = 0; i < r->count; i++)
        if (i != index && r->candidates[i].status == 1) {
            for (int k = 0; k < RESEARCH_BITS; k++)
                union_pairs[k] |= r->candidates[i].correct[k];
            for (int k = 0; k < RESEARCH_NODE_BITS; k++)
                union_components[k] |= r->candidates[i].component_ok[k];
        }
    int novel = 0;
    for (int k = 0; k < RESEARCH_BITS; k++)
        novel += __builtin_popcountll(c->correct[k] & ~union_pairs[k]);
    for (int k = 0; k < RESEARCH_NODE_BITS; k++)
        novel += __builtin_popcountll(c->component_ok[k] & ~union_components[k]);
    if (!from_b)
        a->reward += novel + ((r->credit || novel > 0) ? 0.05 * c->removed : 0);
    if (improvement) {
        r->best = index;
        r->stagnation = 0;
        if (!from_b)
            a->progress++;
        if (!from_b)
            a->reward += 10 * (c->f1 - previous);
    } else
        r->stagnation++;
    if (r->stagnation && r->stagnation % 16 == 0)
        r->switches++;
    if (r->history_count < r->history_capacity) {
        ResearchCandidate *best = &r->candidates[r->best];
        r->history[r->history_count++] = (ResearchHistory){.generation = r->generation,
                                                           .folds = r->folds,
                                                           .best = best->id,
                                                           .candidate = c->id,
                                                           .f1 = best->f1,
                                                           .stems = best->complete_stems,
                                                           .components = best->components,
                                                           .strategy = c->evaluation_strategy,
                                                           .improvement = improvement};
    } else if (!r->systematic)
        r->resource_full = true;
    return true;
}
static void evaluate(Research *r, int index) {
    double started = gl_now();
    Fold f = thermodynamics_fold(r->candidates[index].seq, false, NULL, r->timeout);
    ResearchArm *arm = &r->arms[r->candidates[index].evaluation_strategy];
    arm->fold_cpu_ms += gl_now() - started;
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
    uint64_t rss = (uint64_t)usage.ru_maxrss * 1024u;
    if (rss > arm->peak_rss_bytes)
        arm->peak_rss_bytes = rss;
    research_result(r, index, &f, false, false);
}
/* All A/C limits are local to the accelerator. They cannot stop B's cursor. */
static const char *cooperate(Research *r, bool feasible, int budget, int steps, char *error,
                             size_t cap) {
    Systematic *b = r->systematic;
    b->fold_budget = (uint64_t)budget;
    uint64_t generation_start = r->generation, work = 0;

    while (feasible) {
        const ResearchCandidate *best = research_best(r);
        if (best && !best->fp && !best->fn && !b->enumerate_all)
            return "local exact result";
        if (b->exhausted)
            return "systematic space exhausted";
        if (research_stopped)
            return "signal checkpoint";
        if (r->deadline && gl_now() >= r->deadline)
            return "cooperative time budget";
        struct rusage usage;
        getrusage(RUSAGE_SELF, &usage);
        if ((uint64_t)usage.ru_maxrss * 1024u > r->memory_limit * 9u / 10u)
            return "memory budget";
        if (work++ >= (uint64_t)steps)
            return "execution step budget";
        bool archive_full = r->resource_full || r->count >= r->capacity ||
                            r->job_count >= r->job_capacity || r->history_count >= r->history_capacity;
        bool use_b = b->only || archive_full || b->accelerators_paused || b->ticks % b->share == 0;
        if (use_b) {
            int result = systematic_step(r, error, cap);
            if (result <= 0)
                return error;
            if (result == 2)
                return "systematic space exhausted";
            b->ticks++;
            continue;
        }
        int index = pending(r);
        if ((r->since_generation >= (uint64_t)r->packet || index < 0) &&
            r->generation - generation_start < (uint64_t)steps) {
            int arm = choose_arm(r);
            if (arm < 0) {
                b->accelerators_paused = true;
                continue;
            }
            bool accepted = generate(r, arm);
            r->since_generation = 0;
            if (accepted)
                r->empty_rounds = 0;
            else
                r->empty_rounds++;
            index = pending(r);
            if (r->empty_rounds >= RESEARCH_STRATEGIES * 64)
                b->accelerators_paused = true;
        }
        if (index < 0) {
            r->since_generation = (uint64_t)r->packet;
            b->ticks++;
            continue;
        }
        ResearchCandidate cached = {0};
        int hit = evidence_lookup(r, r->candidates[index].seq, &cached, error, cap);
        if (hit < 0)
            return error;
        if (hit) {
            Fold f = {.ok = true, .energy = cached.energy};
            strcpy(f.structure, cached.predicted);
            b->cache_hits++;
            r->candidates[index].engines |= cached.engines;
            research_result(r, index, &f, false, true);
            r->since_generation++;
            b->ticks++;
            continue;
        }
        if (b->run_folds >= b->fold_budget)
            return "RNAfold budget; accelerator candidate pending";
        uint64_t reserve = 8192u + (uint64_t)r->s->n * 160u + (uint64_t)r->s->count * 200u +
                           (uint64_t)r->p->constraint_count * 320u;
        if (b->disk_budget - b->disk_written < reserve)
            return "evidence byte budget";
        ResearchCandidate *c = &r->candidates[index];
        c->status = 3;
        c->attempts++;
        r->folds++;
        b->run_folds++;
        r->arms[c->evaluation_strategy].folds++;
        if (!research_checkpoint(r, error, cap))
            return error;
        evaluate(r, index);
        r->since_generation++;
        b->ticks++;
        if (c->status == 1 && !evidence_store(r, c, error, cap))
            return error;
        if (!research_checkpoint(r, error, cap))
            return error;
    }
    return "necessary constraint contradiction";
}
static int parse_strategies(const char *value) {
    char *copy = strdup(value), *save = NULL;
    int mask = 0;
    for (char *s = strtok_r(copy, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        bool found = false;
        for (int k = 0; k < RESEARCH_STRATEGIES; k++)
            if (!strcmp(s, research_names[k])) {
                mask |= 1 << k;
                found = true;
            }
        if (!found)
            gl_die("unknown research strategy");
    }
    free(copy);
    if (!mask)
        gl_die("empty research strategy mask");
    return mask;
}
static void import_seed(Research *r, const char *seq) {
    int index = research_admit(r, seq, RS_GLB, 0, 0);
    if (index < 0)
        for (int i = 0; i < r->count; i++)
            if (!strcmp(r->candidates[i].seq, seq)) {
                index = i;
                break;
            }
    if (index >= 0)
        r->candidates[index].origins_mask |= (uint8_t)r->enabled;
}
static void shell_quote(char **at, const char *s) {
    *(*at)++ = '\'';
    for (; *s; s++) {
        if (*s == '\'') {
            memcpy(*at, "'\\''", 4);
            *at += 4;
        } else
            *(*at)++ = *s;
    }
    *(*at)++ = '\'';
    **at = 0;
}
static struct json_object *resume_argv(const char *exe, const char *puzzle, const char *library,
                                       const Research *r, int budget, int steps, const char *tag) {
    struct json_object *a = json_object_new_array();
    const char *fixed[] = {exe,          puzzle, "--research", "--library", library, "--research-state",
                           r->state_path};
    for (int i = 0; i < 7; i++)
        json_object_array_add(a, json_object_new_string(fixed[i]));
#define ARG(k, v)                                                                                       \
    do {                                                                                                \
        char number[64];                                                                                \
        snprintf(number, sizeof(number), "%llu", (unsigned long long)(v));                              \
        json_object_array_add(a, json_object_new_string(k));                                            \
        json_object_array_add(a, json_object_new_string(number));                                       \
    } while (0)
    ARG("--max-folds", budget);
    ARG("--research-max-steps", steps);
    ARG("--research-seed", r->seed);
    ARG("--research-memory", r->memory_limit);
    ARG("--research-max-state", r->state_limit);
    ARG("--research-max-candidates", r->capacity);
    ARG("--research-nodes", r->node_budget);
    ARG("--candidate-limit", r->frontier);
    ARG("--research-packet", r->packet);
    if (r->systematic) {
        json_object_array_add(a, json_object_new_string("--systematic"));
        if (r->systematic->only)
            json_object_array_add(a, json_object_new_string("--systematic-only"));
        if (r->systematic->enumerate_all)
            json_object_array_add(a, json_object_new_string("--systematic-enumerate"));
        ARG("--systematic-nodes", r->systematic->node_budget);
        ARG("--systematic-share", r->systematic->share);
        ARG("--systematic-disk-budget", r->systematic->disk_budget);
        ARG("--target-evals", r->systematic->target_evals);
        ARG("--fold-timeout", r->systematic->unlimited_timeout ? 0 : (uint64_t)r->timeout);
    }
#undef ARG
    json_object_array_add(a, json_object_new_string("--research-rnafold"));
    json_object_array_add(
        a, json_object_new_string(getenv("RNAFOLD_BIN") ? getenv("RNAFOLD_BIN") : "RNAfold"));
    char strategies[256] = {0};
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        if (r->enabled & (1 << k)) {
            if (*strategies)
                strcat(strategies, ",");
            strcat(strategies, research_names[k]);
        }
    json_object_array_add(a, json_object_new_string("--research-strategies"));
    json_object_array_add(a, json_object_new_string(strategies));
    json_object_array_add(a, json_object_new_string("--research-selection"));
    json_object_array_add(a, json_object_new_string(r->selection ? "niches" : "quality"));
    json_object_array_add(a, json_object_new_string("--research-credit"));
    json_object_array_add(a, json_object_new_string(r->credit ? "transitions" : "contributions"));
    json_object_array_add(a, json_object_new_string("--research-context"));
    json_object_array_add(a, json_object_new_string(tag));
    return a;
}
int research_main(int argc, char **argv) {
    const char *library = NULL, *state = "research-state.json", *output = NULL,
               *tag = "installed-defaults", *import = NULL;
    bool complete = false, only = false, enumerate = false;
    uint64_t complete_nodes = 10000, share = 4, disk_budget = 64u * 1024u * 1024u;
    int target_evals = 0;
    int credit = 0;
    int budget = 64, physical_budget = 0, steps = 10000, max_candidates = 4096, enabled = 127,
        selection = 1, packet = 4, frontier = 32;
    uint64_t seed = 1, memory = 128u * 1024u * 1024u, file = 128u * 1024u * 1024u, nodes = 50000;
    double seconds = 0, timeout = 10;
    for (int i = 2; i < argc; i++) {
        const char *key = argv[i];
        if (!strcmp(key, "--systematic")) {
            complete = true;
            continue;
        }
        if (!strcmp(key, "--systematic-only")) {
            complete = true;
            only = true;
            continue;
        }
        if (!strcmp(key, "--systematic-enumerate")) {
            complete = true;
            enumerate = true;
            continue;
        }
        if (!strcmp(key, "--research"))
            continue;
        if (!strcmp(key, "--no-fold")) {
            budget = 0;
            continue;
        }
        if (i + 1 == argc)
            gl_die("option requires a value");
        const char *value = argv[++i];
        if (!strcmp(key, "--library"))
            library = value;
        else if (!strcmp(key, "--research-state"))
            state = value;
        else if (!strcmp(key, "--out"))
            output = value;
        else if (!strcmp(key, "--research-context"))
            tag = value;
        else if (!strcmp(key, "--research-import"))
            import = value;
        else if (!strcmp(key, "--research-rnafold")) {
            if (setenv("RNAFOLD_BIN", value, 1))
                gl_die("cannot configure RNAfold");
        } else if (!strcmp(key, "--research-strategies"))
            enabled = parse_strategies(value);
        else if (!strcmp(key, "--research-credit")) {
            if (strcmp(value, "contributions") && strcmp(value, "transitions"))
                gl_die("research-credit: contributions|transitions");
            credit = !strcmp(value, "transitions");
        } else if (!strcmp(key, "--research-selection")) {
            if (strcmp(value, "niches") && strcmp(value, "quality"))
                gl_die("research-selection: niches|quality");
            selection = !strcmp(value, "niches");
        } else {
            uint64_t v = gl_size(value);
            if (!strcmp(key, "--systematic-nodes")) {
                if (v < 1)
                    gl_die("systematic-nodes must be positive");
                complete_nodes = v;
            } else if (!strcmp(key, "--systematic-share")) {
                if (v < 1 || v > 1000000)
                    gl_die("systematic-share: 1..1000000");
                share = v;
            } else if (!strcmp(key, "--systematic-disk-budget")) {
                disk_budget = v;
            } else if (!strcmp(key, "--target-evals")) {
                if (v > 10000)
                    gl_die("target-evals: 0..10000");
                target_evals = (int)v;
            } else if (!strcmp(key, "--max-folds")) {
                if (v > 10000)
                    gl_die("max-folds: 0..10000");
                budget = (int)v;
            } else if (!strcmp(key, "--physical-folds")) {
                if (v > 10000)
                    gl_die("research total folds <=10000");
                physical_budget = (int)v;
            } else if (!strcmp(key, "--research-max-steps")) {
                if (v < 1 || v > 1000000)
                    gl_die("research-max-steps: 1..1000000");
                steps = (int)v;
            } else if (!strcmp(key, "--research-max-candidates")) {
                if (v < 4 || v > 100000)
                    gl_die("research-max-candidates: 4..100000");
                max_candidates = (int)v;
            } else if (!strcmp(key, "--candidate-limit")) {
                if (v < 1 || v > 128)
                    gl_die("research candidate-limit: 1..128");
                frontier = (int)v;
            } else if (!strcmp(key, "--research-packet")) {
                if (v < 1 || v > 32)
                    gl_die("research-packet: 1..32");
                packet = (int)v;
            } else if (!strcmp(key, "--research-seed")) {
                if (v > INT64_MAX)
                    gl_die("research-seed exceeds signed JSON range");
                seed = v;
            } else if (!strcmp(key, "--research-nodes")) {
                if (v < 1 || v > 1000000)
                    gl_die("research-nodes: 1..1000000");
                nodes = v;
            } else if (!strcmp(key, "--research-memory")) {
                if (v < 8u * 1024u * 1024u || v > INT64_MAX)
                    gl_die("research-memory >=8MiB");
                memory = v;
            } else if (!strcmp(key, "--research-max-state")) {
                if (v < 1024u * 1024u || v > INT32_MAX)
                    gl_die("research-max-state >=1MiB");
                file = v;
            } else if (!strcmp(key, "--research-seconds")) {
                seconds = (double)v;
            } else if (!strcmp(key, "--fold-timeout")) {
                if (v > INT64_MAX)
                    gl_die("fold-timeout exceeds numeric range");
                timeout = (double)v;
            } else if (!strcmp(key, "--max-evals")) {
                if (v)
                    gl_die("research uses MFE-only physical accounting; max-evals must be zero");
            } else
                gl_die("unknown research option");
        }
    }
    if (physical_budget > 10000 - budget)
        gl_die("research total folds <=10000");
    budget += physical_budget;
    if (!complete && (timeout < 1 || timeout > 300))
        gl_die("legacy fold-timeout: 1..300");
    bool unlimited = complete && timeout == 0;
    if (unlimited)
        timeout = 1e300;
    if (!library)
        gl_die("--library is required");
    research_stopped = 0;
    struct sigaction action = {0}, old_int, old_term, old_cpu, old_file;
    action.sa_handler = stop_research;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, &old_int);
    sigaction(SIGTERM, &action, &old_term);
    sigaction(SIGXCPU, &action, &old_cpu);
    sigaction(SIGXFSZ, &action, &old_file);
    double started = gl_now();
    Puzzle p;
    Structure s;
    Library l;
    char error[512];
    if (!puzzle_load(&p, argv[1], error, sizeof(error)))
        gl_die(error);
    if (!structure_parse(&s, p.target, error, sizeof(error)))
        gl_die(error);
    if (!library_open(&l, library, 0, error, sizeof(error)))
        gl_die(error);
    l.local_nodes = nodes < 4096 ? nodes : 4096;
    Research r = {.p = &p,
                  .s = &s,
                  .library = &l,
                  .seed = seed,
                  .rng = seed,
                  .best = -1,
                  .enabled = enabled,
                  .selection = selection,
                  .credit = credit,
                  .packet = packet,
                  .frontier = frontier,
                  .since_generation = (uint64_t)packet,
                  .memory_limit = memory,
                  .state_limit = file,
                  .node_budget = nodes,
                  .timeout = timeout,
                  .state_path = state,
                  .lock_fd = -1,
                  .started = started,
                  .deadline = seconds ? started + seconds * 1000 : 0};
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        r.arms[k].telemetry_version = 1;
    uint64_t bound =
        4096u + (uint64_t)s.n * 128u + (uint64_t)s.count * 160u + (uint64_t)p.constraint_count * 256u;
    uint64_t capacity = (file - 65536u) / (bound * 2u),
             mc = memory / (4u * sizeof(ResearchCandidate) + 3u * bound);
    if (capacity > mc)
        capacity = mc;
    if (capacity > (uint64_t)max_candidates)
        capacity = (uint64_t)max_candidates;
    if (capacity < 4)
        gl_die("research resource limits cannot hold four candidates and checkpoint reserve");
    r.capacity = (int)capacity;
    r.job_capacity = (int)(file / 1024u > 200000 ? 200000 : file / 1024u);
    r.history_capacity = r.capacity * 2 + 16;
    r.candidates = gl_alloc((size_t)r.capacity * sizeof(*r.candidates));
    r.jobs = gl_alloc((size_t)r.job_capacity * sizeof(*r.jobs));
    r.history = gl_alloc((size_t)r.history_capacity * sizeof(*r.history));
    char *lock = gl_alloc(strlen(state) + 6);
    snprintf(lock, strlen(state) + 6, "%s.lock", state);
    r.lock_fd = open(lock, O_RDWR | O_CREAT, 0600);
    free(lock);
    if (r.lock_fd < 0 || flock(r.lock_fd, LOCK_EX | LOCK_NB))
        gl_die("research state is locked or lock file cannot be opened");
    Domains d;
    Construction empty = {0};
    memcpy(d.d, p.domains, (size_t)p.n);
    bool feasible = complete ? constraints_necessary(&p, &s, &empty, &d, NULL)
                             : constraints_propagate(&p, &s, &d, NULL);
    GL_TRACE("constraints","initial_propagation",
        gl_json_i(trace_record,"feasible",feasible);
        gl_json_i(trace_record,"systematic",complete));
    if (feasible && !complete) {
        memcpy(p.domains, d.d, (size_t)p.n);
        memcpy(p.pair_domains, d.pairs, (size_t)p.n);
    }
    thermodynamics_configure(0, timeout);
    r.context = research_context(&p, &l, tag);
    research_hex(research_hash(r.context, strlen(r.context)), r.context_hash);
    if (complete) {
        r.systematic = gl_alloc(sizeof(Systematic));
        r.systematic->node_budget = complete_nodes;
        r.systematic->share = share;
        r.systematic->disk_budget = disk_budget;
        r.systematic->only = only;
        r.systematic->unlimited_timeout = unlimited;
        r.systematic->enumerate_all = enumerate;
        r.systematic->target_evals = target_evals;
        systematic_init(r.systematic, &p, &s);
    }
    if (!research_load(&r, error, sizeof(error)))
        gl_die(error);
    if (complete && !feasible && !r.systematic->exhausted)
        systematic_next(r.systematic, &p, &s, NULL);
    if (complete)
        reverse_configure(&r);
    if (complete && !evidence_open(&r, error, sizeof(error)))
        gl_die(error);
    ResearchArm arm_before[RESEARCH_STRATEGIES];
    memcpy(arm_before, r.arms, sizeof(arm_before));
    int candidates_before = r.count;
    uint64_t before_folds = r.folds, before_generation = r.generation;
    const ResearchCandidate *previous_best = research_best(&r);
    double best_before = previous_best ? previous_best->f1 : 0;
    if (import) {
        struct json_object *o = json_object_from_file(import), *a = NULL, *value = NULL;
        if (!o)
            gl_die("cannot parse research import");
        json_object_object_get_ex(o, "validation_history", &a);
        for (size_t i = 0; json_object_is_type(a, json_type_array) && i < json_object_array_length(a);
             i++) {
            struct json_object *v = json_object_array_get_idx(a, i);
            if (json_object_object_get_ex(v, "sequence", &value) && value)
                    import_seed(&r, json_object_get_string(value));
        }
        struct json_object *payload = NULL;
        json_object_object_get_ex(o, "payload", &payload);
        if (payload && json_object_object_get_ex(payload, "candidates", &a))
            for (size_t i = 0;
                 json_object_is_type(a, json_type_array) && i < json_object_array_length(a); i++) {
                struct json_object *v = json_object_array_get_idx(a, i);
                if (json_object_object_get_ex(v, "sequence", &value) && value)
                    import_seed(&r, json_object_get_string(value));
            }
        if (json_object_object_get_ex(o, "candidate", &value) && value &&
            json_object_is_type(value, json_type_string))
            import_seed(&r, json_object_get_string(value));
        struct json_object *best = NULL;
        if (json_object_object_get_ex(o, "best", &best) &&
            json_object_object_get_ex(best, "sequence", &value) && value)
            import_seed(&r, json_object_get_string(value));
        json_object_put(o);
    }
    if (!r.count && feasible)
        research_admit(&r, p.initial, RS_GLB, 0, 0);
    const char *status = feasible ? "BUDGET_EXHAUSTED" : "INFEASIBLE_PROVEN_BY_PROPAGATION";
    if (complete)
        status = cooperate(&r, feasible, budget, steps, error, sizeof(error));
    while (feasible && !complete) {
        if (r.best >= 0 && !r.candidates[r.best].fp && !r.candidates[r.best].fn) {
            status = "LOCAL_EXACT_PENDING_EXTERNAL_OR_UNSUPPORTED";
            break;
        }
        if (research_stopped) {
            status = "INTERRUPTED_CHECKPOINTED";
            break;
        }
        if (r.resource_full || r.count >= r.capacity || r.job_count >= r.job_capacity ||
            r.history_count >= r.history_capacity) {
            status = "STATE_CAPACITY_CHECKPOINTED";
            break;
        }
        struct rusage usage;
        getrusage(RUSAGE_SELF, &usage);
        if ((uint64_t)usage.ru_maxrss * 1024u > memory * 9u / 10u) {
            status = "MEMORY_LIMIT_CHECKPOINTED";
            break;
        }
        if (r.deadline && gl_now() >= r.deadline) {
            status = "TIME_LIMIT_CHECKPOINTED";
            break;
        }
        if (r.generation - before_generation >= (uint64_t)steps) {
            status = "STEP_LIMIT_CHECKPOINTED";
            break;
        }
        int index = pending(&r);
        if (r.since_generation >= (uint64_t)packet || index < 0) {
            int arm = choose_arm(&r);
            if (arm < 0) {
                status = "NO_STRATEGY_ENABLED";
                break;
            }
            bool accepted = generate(&r, arm);
            if (accepted)
                r.empty_rounds = 0;
            else
                r.empty_rounds++;
            r.since_generation = 0;
            index = pending(&r);
        }
        if (r.folds - before_folds >= (uint64_t)budget)
            break;
        if (index < 0) {
            r.since_generation = (uint64_t)packet;
            if (r.empty_rounds >= RESEARCH_STRATEGIES * 64) {
                status = "BOUNDED_STRATEGIES_EXHAUSTED";
                break;
            }
            continue;
        }
        ResearchCandidate *c = &r.candidates[index];
        c->status = 3;
        c->attempts++;
        r.folds++;
        r.arms[c->evaluation_strategy].folds++;
        if (!research_checkpoint(&r, error, sizeof(error)))
            gl_die(error);
        evaluate(&r, index);
        r.since_generation++;
        if (r.folds % 8 == 0 || (r.best == index && r.candidates[index].status == 1))
            if (!research_checkpoint(&r, error, sizeof(error)))
                gl_die(error);
    }
    if (!research_checkpoint(&r, error, sizeof(error)))
        gl_die(error);
    struct json_object *report = json_object_new_object(), *arms = json_object_new_array(),
                       *hist = json_object_new_array();
    gl_json_s(report, "format", "galantic-research-report-v1");
    gl_json_s(report, "status", complete ? research_solver_status(&r, feasible) : status);
    gl_json_s(report, "solver_status", research_solver_status(&r, feasible));
    gl_json_s(report, "stop_reason", status);
    if (complete) {
        json_object_object_add(report, "systematic", systematic_json(&r));
        gl_json_i(report, "systematic_nodes_run", (int64_t)r.systematic->run_nodes);
        gl_json_i(report, "evidence_bytes_run", (int64_t)r.systematic->disk_written);
        gl_json_s(report, "evidence_directory", r.systematic->evidence_dir);
        gl_json_s(report, "guarantee_scope",
                  "finite supported canonical-target local model, deterministic successful RNAfold "
                  "oracle; unsupported mandatory rules prevent a full guarantee");
    }

    gl_json_s(report, "state_path", state);
    gl_json_s(report, "evaluation_context", r.context_hash);
    gl_json_i(report, "seed", (int64_t)r.seed);
    gl_json_s(report, "engine", thermodynamics_version());
    gl_json_i(report, "enabled_strategy_mask", r.enabled);
    gl_json_s(report, "selection_policy", r.selection ? "niches" : "quality");
    gl_json_s(report, "credit_policy", r.credit ? "transitions" : "contributions");
    gl_json_d(report, "best_f1_before_run", best_before);
    const ResearchCandidate *reported_best = research_best(&r);
    gl_json_d(report, "best_f1_after_run", reported_best ? reported_best->f1 : 0);
    gl_json_i(report, "checkpoint_count", (int64_t)r.checkpoints);
    uint64_t target_union[RESEARCH_BITS] = {0}, component_union[RESEARCH_NODE_BITS] = {0};
    bool *participants = gl_alloc((size_t)r.capacity);
    int structures = 0, contributors = 0, lower_contributors = 0, union_stems = 0;
    for (int i = 0; i < r.count; i++) {
        ResearchCandidate *c = &r.candidates[i];
        if (c->parent)
            participants[c->parent - 1] = true;
        if (c->donor)
            participants[c->donor - 1] = true;
        if (c->status != 1)
            continue;
        bool seen = false;
        for (int j = 0; j < i; j++)
            if (r.candidates[j].status == 1 && !strcmp(c->predicted, r.candidates[j].predicted)) {
                seen = true;
                break;
            }
        structures += !seen;
        for (int k = 0; k < RESEARCH_BITS; k++)
            target_union[k] |= c->correct[k];
        for (int k = 0; k < RESEARCH_NODE_BITS; k++)
            component_union[k] |= c->component_ok[k];
    }
    for (int i = 0; i < r.count; i++)
        if (participants[i]) {
            contributors++;
            if (r.best >= 0 && r.candidates[i].f1 < r.candidates[r.best].f1)
                lower_contributors++;
        }
    for (int id = 1; id < s.count; id++)
        if (s.nodes[id].type == STEM) {
            bool complete = false;
            for (int i = 0; i < r.count; i++)
                if (r.candidates[i].status == 1 &&
                    r.candidates[i].stem_correct[id] == s.nodes[id].pair_count)
                    complete = true;
            union_stems += complete;
        }
    int union_pairs = 0, union_components = 0;
    for (int k = 0; k < RESEARCH_BITS; k++)
        union_pairs += __builtin_popcountll(target_union[k]);
    for (int k = 0; k < RESEARCH_NODE_BITS; k++)
        union_components += __builtin_popcountll(component_union[k]);
    gl_json_i(report, "unique_predicted_structures", structures);
    gl_json_i(report, "contributing_candidates", contributors);
    gl_json_i(report, "lower_f1_contributors", lower_contributors);
    gl_json_i(report, "union_correct_target_pairs", union_pairs);
    gl_json_i(report, "union_correct_components", union_components);
    gl_json_i(report, "union_complete_stems", union_stems);
    free(participants);
    gl_json_i(report, "candidate_count", r.count);
    gl_json_i(report, "candidate_capacity", r.capacity);
    gl_json_i(report, "rnafold_calls_run",
              complete ? (int64_t)r.systematic->run_folds : (int64_t)(r.folds - before_folds));
    gl_json_i(report, "rnafold_calls_total", (int64_t)r.folds);
    gl_json_i(report, "successful_evaluations", (int64_t)r.successful);
    gl_json_i(report, "generations_run", (int64_t)(r.generation - before_generation));
    gl_json_i(report, "generations_total", (int64_t)r.generation);
    gl_json_i(report, "duplicates_reused", (int64_t)r.duplicates);
    gl_json_i(report, "invalid_rejected_before_fold", (int64_t)r.invalid);
    gl_json_i(report, "stagnation", (int64_t)r.stagnation);
    gl_json_i(report, "strategy_switches", (int64_t)r.switches);
    gl_json_i(report, "csp_nodes", (int64_t)r.csp_nodes);
    gl_json_i(report, "csp_pruned", (int64_t)r.csp_pruned);
    gl_json_i(report, "recombinations", (int64_t)r.recombinations);
    gl_json_i(report, "reused_contributions", (int64_t)r.reused_contributions);
    gl_json_i(report, "all_objectives_verified", 0);
    gl_json_s(report, "external_acceptance", "UNKNOWN_NOT_REQUESTED");
    gl_json_s(report, "memory_policy",
              "bounded archive/job/history allocations and RSS admission guard; serialization reserve; "
              "not an OS hard memory limit");
    json_object_object_add(report, "populations", research_populations_json(&r));
    json_object_object_add(report, "unsupported_features", json_object_get(p.unsupported));
    const ResearchCandidate *selected = research_best(&r);
    bool exact = selected && !selected->fp && !selected->fn,
         unknown = json_object_array_length(p.unsupported) > 0;
    for (int i = 0; i < p.constraint_count; i++)
        unknown |= p.constraints[i].kind == CT_UNKNOWN;
    gl_json_i(report, "supported_local_objectives_satisfied", exact);
    gl_json_i(report, "unsupported_requirements_pending", unknown);
    if (selected)
        json_object_object_add(report, "best", research_candidate_json(&r, selected));
    int engine_structures[RESEARCH_STRATEGIES] = {0};
    int engine_exact[RESEARCH_STRATEGIES] = {0};
    int engine_best[RESEARCH_STRATEGIES];
    int engine_pair_coverage[RESEARCH_STRATEGIES] = {0};
    int engine_stem_coverage[RESEARCH_STRATEGIES] = {0};
    uint64_t engine_pairs[RESEARCH_STRATEGIES][RESEARCH_BITS] = {{0}};
    bool engine_stems[RESEARCH_STRATEGIES][GL_NODES] = {{0}};
    int engine_run_structures[RESEARCH_STRATEGIES] = {0};
    int engine_run_exact[RESEARCH_STRATEGIES] = {0};
    int engine_run_best[RESEARCH_STRATEGIES];
    int engine_run_pair_coverage[RESEARCH_STRATEGIES] = {0};
    int engine_run_stem_coverage[RESEARCH_STRATEGIES] = {0};
    uint64_t engine_run_pairs[RESEARCH_STRATEGIES][RESEARCH_BITS] = {{0}};
    bool engine_run_stems[RESEARCH_STRATEGIES][GL_NODES] = {{0}};
    for (int k = 0; k < RESEARCH_STRATEGIES; k++)
        engine_best[k] = engine_run_best[k] = -1;
    for (int i = 0; i < r.count; i++) {
        const ResearchCandidate *c = &r.candidates[i];
        int arm = c->evaluation_strategy;
        if (c->status != 1 || arm < 0 || arm >= RESEARCH_STRATEGIES)
            continue;
        bool seen_structure = false;
        for (int j = 0; j < i; j++)
            if (r.candidates[j].status == 1 && r.candidates[j].evaluation_strategy == arm &&
                !strcmp(r.candidates[j].predicted, c->predicted)) {
                seen_structure = true;
                break;
            }
        engine_structures[arm] += !seen_structure;
        engine_exact[arm] += !c->fp && !c->fn;
        if (engine_best[arm] < 0 || research_candidate_better(c, &r.candidates[engine_best[arm]]))
            engine_best[arm] = i;
        for (int k = 0; k < RESEARCH_BITS; k++)
            engine_pairs[arm][k] |= c->correct[k];
        for (int id = 1; id < s.count; id++)
            if (s.nodes[id].type == STEM && c->stem_correct[id] == s.nodes[id].pair_count)
                engine_stems[arm][id] = true;
        if (i >= candidates_before) {
            bool run_seen_structure = false;
            for (int j = candidates_before; j < i; j++)
                if (r.candidates[j].status == 1 && r.candidates[j].evaluation_strategy == arm &&
                    !strcmp(r.candidates[j].predicted, c->predicted)) {
                    run_seen_structure = true;
                    break;
                }
            engine_run_structures[arm] += !run_seen_structure;
            engine_run_exact[arm] += !c->fp && !c->fn;
            if (engine_run_best[arm] < 0 || research_candidate_better(c, &r.candidates[engine_run_best[arm]]))
                engine_run_best[arm] = i;
            for (int k = 0; k < RESEARCH_BITS; k++)
                engine_run_pairs[arm][k] |= c->correct[k];
            for (int id = 1; id < s.count; id++)
                if (s.nodes[id].type == STEM && c->stem_correct[id] == s.nodes[id].pair_count)
                    engine_run_stems[arm][id] = true;
        }
    }
    for (int arm = 0; arm < RESEARCH_STRATEGIES; arm++) {
        for (int k = 0; k < RESEARCH_BITS; k++)
            engine_pair_coverage[arm] += __builtin_popcountll(engine_pairs[arm][k]);
        for (int id = 1; id < s.count; id++)
            engine_stem_coverage[arm] += engine_stems[arm][id];
        for (int k = 0; k < RESEARCH_BITS; k++)
            engine_run_pair_coverage[arm] += __builtin_popcountll(engine_run_pairs[arm][k]);
        for (int id = 1; id < s.count; id++)
            engine_run_stem_coverage[arm] += engine_run_stems[arm][id];
    }
    int target_pair_total = 0;
    for (int i = 0; i < s.n; i++)
        target_pair_total += s.partner[i] > i;
    for (int k = 0; k < RESEARCH_STRATEGIES; k++) {
        ResearchArm *a = &r.arms[k];
        struct json_object *v = json_object_new_object();
        gl_json_s(v, "strategy", research_names[k]);
        gl_json_i(v, "enabled", !!(enabled & (1 << k)));
        gl_json_i(v, "jobs", (int64_t)a->jobs);
        gl_json_i(v, "proposed", (int64_t)a->proposed);
        gl_json_i(v, "accepted", (int64_t)a->accepted);
        gl_json_i(v, "folds", (int64_t)a->folds);
        gl_json_i(v, "physical_rnafold_candidates", (int64_t)a->folds);
        gl_json_i(v, "physical_rnafold_candidates_run",
                  (int64_t)(a->folds - arm_before[k].folds));
        gl_json_i(v, "unique_sequences_accepted", (int64_t)a->accepted);
        gl_json_i(v, "unique_sequences_accepted_run",
                  (int64_t)(a->accepted - arm_before[k].accepted));
        gl_json_i(v, "duplicate_proposals_exact", (int64_t)a->duplicate_proposals);
        gl_json_i(v, "duplicate_proposals_exact_run",
                  (int64_t)(a->duplicate_proposals - arm_before[k].duplicate_proposals));
        gl_json_i(v, "invalid_proposals_run",
                  (int64_t)(a->invalid_proposals - arm_before[k].invalid_proposals));
        gl_json_i(v, "capacity_rejections_run",
                  (int64_t)(a->capacity_rejections - arm_before[k].capacity_rejections));
        gl_json_i(v, "local_constraints_satisfied_unique_sequences_run",
                  (int64_t)(a->accepted - arm_before[k].accepted));
        gl_json_i(v, "invalid_proposals", (int64_t)a->invalid_proposals);
        gl_json_i(v, "capacity_rejections", (int64_t)a->capacity_rejections);
        gl_json_i(v, "proposal_accounting_exact", a->telemetry_version != 0);
        gl_json_d(v, "unique_generation_rate",
                  a->proposed ? (double)a->accepted / (double)a->proposed : 0.0);
        uint64_t run_proposed = a->proposed - arm_before[k].proposed;
        uint64_t run_accepted = a->accepted - arm_before[k].accepted;
        uint64_t run_duplicates = a->duplicate_proposals - arm_before[k].duplicate_proposals;
        gl_json_d(v, "unique_generation_rate_run",
                  run_proposed ? (double)run_accepted / (double)run_proposed : 0.0);
        gl_json_d(v, "duplicate_rate_exact_run",
                  run_proposed ? (double)run_duplicates / (double)run_proposed : 0.0);
        gl_json_d(v, "duplicate_rate_exact",
                  a->telemetry_version && a->proposed
                      ? (double)a->duplicate_proposals / (double)a->proposed
                      : 0.0);
        gl_json_d(v, "duplicate_rate_estimate",
                  a->proposed && a->proposed > a->accepted
                      ? (double)(a->proposed - a->accepted) / (double)a->proposed
                      : 0.0);
        gl_json_i(v, "distinct_mfe_structures", engine_structures[k]);
        gl_json_i(v, "distinct_mfe_structures_run", engine_run_structures[k]);
        gl_json_i(v, "exact_target_results", engine_exact[k]);
        gl_json_i(v, "exact_target_results_run", engine_run_exact[k]);
        gl_json_i(v, "best_tp", engine_best[k] >= 0 ? r.candidates[engine_best[k]].tp : 0);
        gl_json_i(v, "best_fp", engine_best[k] >= 0 ? r.candidates[engine_best[k]].fp : 0);
        gl_json_i(v, "best_fn", engine_best[k] >= 0 ? r.candidates[engine_best[k]].fn : 0);
        gl_json_d(v, "best_f1", engine_best[k] >= 0 ? r.candidates[engine_best[k]].f1 : 0.0);
        gl_json_i(v, "target_pairs_covered", engine_pair_coverage[k]);
        gl_json_i(v, "target_pairs_covered_run", engine_run_pair_coverage[k]);
        gl_json_i(v, "target_pairs_total", target_pair_total);
        gl_json_d(v, "target_pair_coverage_fraction",
                  target_pair_total ? (double)engine_pair_coverage[k] / (double)target_pair_total : 0.0);
        gl_json_i(v, "complete_target_stems_seen", engine_stem_coverage[k]);
        gl_json_i(v, "complete_target_stems_seen_run", engine_run_stem_coverage[k]);
        gl_json_d(v, "fold_cpu_ms", a->fold_cpu_ms);
        gl_json_d(v, "fold_cpu_ms_run", a->fold_cpu_ms - arm_before[k].fold_cpu_ms);
        gl_json_i(v, "peak_rss_sampled_bytes", (int64_t)a->peak_rss_bytes);
        gl_json_d(v, "generation_cpu_ms_per_unique_sequence",
                  a->accepted ? a->cpu_ms / (double)a->accepted : 0.0);
        gl_json_i(v, "proposals_run", (int64_t)(a->proposed - arm_before[k].proposed));
        gl_json_d(v, "generation_cpu_ms_run", a->cpu_ms - arm_before[k].cpu_ms);
        gl_json_d(v, "generation_cpu_ms_per_unique_sequence_run",
                  a->accepted > arm_before[k].accepted
                      ? (a->cpu_ms - arm_before[k].cpu_ms) /
                            (double)(a->accepted - arm_before[k].accepted)
                      : 0.0);
        gl_json_i(v, "f1_improvement_events_run",
                  (int64_t)(a->progress - arm_before[k].progress));
        gl_json_d(v, "best_f1_run", engine_run_best[k] >= 0
                                         ? r.candidates[engine_run_best[k]].f1
                                         : 0.0);
        gl_json_d(v, "generation_cpu_ms_per_physical_fold",
                  a->folds ? a->cpu_ms / (double)a->folds : 0.0);
        gl_json_d(v, "fold_cpu_ms_per_physical_candidate",
                  a->folds ? a->fold_cpu_ms / (double)a->folds : 0.0);
        gl_json_d(v, "fold_cpu_ms_per_physical_candidate_run",
                  a->folds > arm_before[k].folds
                      ? (a->fold_cpu_ms - arm_before[k].fold_cpu_ms) /
                            (double)(a->folds - arm_before[k].folds)
                      : 0.0);
        gl_json_i(v, "progress_events", (int64_t)a->progress);
        gl_json_d(v, "observed_reward", a->reward);
        gl_json_d(v, "generation_ms", a->cpu_ms);
        json_object_array_add(arms, v);
    }
    struct json_object *motors = json_object_new_array();
    for (int motor = 0; motor < 2; motor++) {
        int first = motor == 0 ? RS_GLB : RS_MUTATE;
        int last = motor == 0 ? RS_PARAMETRIC : RS_DIVERSITY;
        const char *name = motor == 0 ? "A" : "C";
        struct json_object *v = json_object_new_object();
        uint64_t proposed = 0, accepted = 0, duplicates = 0, invalid_proposals = 0,
                 capacity_rejections = 0, folds = 0, progress = 0, peak_rss = 0;
        uint64_t proposed_run = 0, accepted_run = 0, duplicates_run = 0, folds_run = 0,
                 progress_run = 0;
        double generation_cpu = 0, fold_cpu = 0, generation_cpu_run = 0, fold_cpu_run = 0;
        bool accounting_exact = true;
        int best_index = -1, run_best_index = -1, distinct_structures = 0,
            run_distinct_structures = 0, exact_results = 0, run_exact_results = 0;
        uint64_t pair_union[RESEARCH_BITS] = {0};
        uint64_t run_pair_union[RESEARCH_BITS] = {0};
        bool stem_union[GL_NODES] = {0};
        bool run_stem_union[GL_NODES] = {0};
        for (int arm = first; arm <= last; arm++) {
            const ResearchArm *a = &r.arms[arm];
            proposed += a->proposed;
            accepted += a->accepted;
            duplicates += a->duplicate_proposals;
            invalid_proposals += a->invalid_proposals;
            capacity_rejections += a->capacity_rejections;
            folds += a->folds;
            progress += a->progress;
            generation_cpu += a->cpu_ms;
            fold_cpu += a->fold_cpu_ms;
            proposed_run += a->proposed - arm_before[arm].proposed;
            accepted_run += a->accepted - arm_before[arm].accepted;
            duplicates_run += a->duplicate_proposals - arm_before[arm].duplicate_proposals;
            folds_run += a->folds - arm_before[arm].folds;
            progress_run += a->progress - arm_before[arm].progress;
            generation_cpu_run += a->cpu_ms - arm_before[arm].cpu_ms;
            fold_cpu_run += a->fold_cpu_ms - arm_before[arm].fold_cpu_ms;
            accounting_exact &= a->telemetry_version != 0;
            if (a->peak_rss_bytes > peak_rss)
                peak_rss = a->peak_rss_bytes;
        }
        for (int i = 0; i < r.count; i++) {
            const ResearchCandidate *c = &r.candidates[i];
            int arm = c->evaluation_strategy;
            if (c->status != 1 || arm < first || arm > last)
                continue;
            bool seen_structure = false;
            for (int j = 0; j < i; j++)
                if (r.candidates[j].status == 1 && r.candidates[j].evaluation_strategy >= first &&
                    r.candidates[j].evaluation_strategy <= last &&
                    !strcmp(r.candidates[j].predicted, c->predicted)) {
                    seen_structure = true;
                    break;
                }
            distinct_structures += !seen_structure;
            exact_results += !c->fp && !c->fn;
            if (best_index < 0 || research_candidate_better(c, &r.candidates[best_index]))
                best_index = i;
            for (int k = 0; k < RESEARCH_BITS; k++)
                pair_union[k] |= c->correct[k];
            for (int id = 1; id < s.count; id++)
                if (s.nodes[id].type == STEM && c->stem_correct[id] == s.nodes[id].pair_count)
                    stem_union[id] = true;
            if (i >= candidates_before) {
                bool seen_run_structure = false;
                for (int j = candidates_before; j < i; j++)
                    if (r.candidates[j].status == 1 && r.candidates[j].evaluation_strategy >= first &&
                        r.candidates[j].evaluation_strategy <= last &&
                        !strcmp(r.candidates[j].predicted, c->predicted)) {
                        seen_run_structure = true;
                        break;
                    }
                run_distinct_structures += !seen_run_structure;
                run_exact_results += !c->fp && !c->fn;
                if (run_best_index < 0 || research_candidate_better(c, &r.candidates[run_best_index]))
                    run_best_index = i;
                for (int k = 0; k < RESEARCH_BITS; k++)
                    run_pair_union[k] |= c->correct[k];
                for (int id = 1; id < s.count; id++)
                    if (s.nodes[id].type == STEM && c->stem_correct[id] == s.nodes[id].pair_count)
                        run_stem_union[id] = true;
            }
        }
        int pairs_covered = 0, stems_covered = 0, pairs_covered_run = 0, stems_covered_run = 0;
        for (int k = 0; k < RESEARCH_BITS; k++)
            pairs_covered += __builtin_popcountll(pair_union[k]);
        for (int k = 0; k < RESEARCH_BITS; k++)
            pairs_covered_run += __builtin_popcountll(run_pair_union[k]);
        for (int id = 1; id < s.count; id++)
            stems_covered += stem_union[id];
        for (int id = 1; id < s.count; id++)
            stems_covered_run += run_stem_union[id];
        gl_json_s(v, "motor", name);
        gl_json_i(v, "proposals", (int64_t)proposed);
        gl_json_i(v, "unique_sequences", (int64_t)accepted);
        gl_json_i(v, "duplicate_proposals_exact", (int64_t)duplicates);
        gl_json_i(v, "invalid_proposals", (int64_t)invalid_proposals);
        gl_json_i(v, "capacity_rejections", (int64_t)capacity_rejections);
        gl_json_i(v, "proposal_accounting_exact", accounting_exact);
        gl_json_d(v, "unique_generation_rate", proposed ? (double)accepted / (double)proposed : 0.0);
        gl_json_i(v, "proposals_run", (int64_t)proposed_run);
        gl_json_i(v, "unique_sequences_run", (int64_t)accepted_run);
        gl_json_i(v, "duplicate_proposals_exact_run", (int64_t)duplicates_run);
        gl_json_d(v, "unique_generation_rate_run",
                  proposed_run ? (double)accepted_run / (double)proposed_run : 0.0);
        gl_json_d(v, "duplicate_rate_exact_run",
                  proposed_run ? (double)duplicates_run / (double)proposed_run : 0.0);
        gl_json_d(v, "duplicate_rate_estimate",
                  proposed > accepted ? (double)(proposed - accepted) / (double)proposed : 0.0);
        gl_json_i(v, "physical_rnafold_candidates", (int64_t)folds);
        gl_json_i(v, "physical_rnafold_candidates_run", (int64_t)folds_run);
        gl_json_i(v, "distinct_mfe_structures", distinct_structures);
        gl_json_i(v, "distinct_mfe_structures_run", run_distinct_structures);
        gl_json_i(v, "exact_target_results", exact_results);
        gl_json_i(v, "exact_target_results_run", run_exact_results);
        gl_json_i(v, "target_pairs_covered", pairs_covered);
        gl_json_i(v, "target_pairs_covered_run", pairs_covered_run);
        gl_json_i(v, "target_pairs_total", target_pair_total);
        gl_json_d(v, "target_pair_coverage_fraction",
                  target_pair_total ? (double)pairs_covered / (double)target_pair_total : 0.0);
        gl_json_i(v, "complete_target_stems_seen", stems_covered);
        gl_json_i(v, "complete_target_stems_seen_run", stems_covered_run);
        gl_json_i(v, "f1_improvement_events", (int64_t)progress);
        gl_json_i(v, "f1_improvement_events_run", (int64_t)progress_run);
        gl_json_d(v, "best_f1", best_index >= 0 ? r.candidates[best_index].f1 : 0.0);
        gl_json_d(v, "best_f1_run",
                  run_best_index >= 0 ? r.candidates[run_best_index].f1 : 0.0);
        gl_json_i(v, "best_tp", best_index >= 0 ? r.candidates[best_index].tp : 0);
        gl_json_i(v, "best_fp", best_index >= 0 ? r.candidates[best_index].fp : 0);
        gl_json_i(v, "best_fn", best_index >= 0 ? r.candidates[best_index].fn : 0);
        gl_json_d(v, "generation_cpu_ms", generation_cpu);
        gl_json_d(v, "fold_cpu_ms", fold_cpu);
        gl_json_d(v, "generation_cpu_ms_run", generation_cpu_run);
        gl_json_d(v, "fold_cpu_ms_run", fold_cpu_run);
        gl_json_d(v, "generation_cpu_ms_per_unique_sequence",
                  accepted ? generation_cpu / (double)accepted : 0.0);
        gl_json_d(v, "fold_cpu_ms_per_physical_candidate", folds ? fold_cpu / (double)folds : 0.0);
        gl_json_i(v, "peak_rss_sampled_bytes", (int64_t)peak_rss);
        json_object_array_add(motors, v);
    }
    struct json_object *b_motor = json_object_new_object();
    int b_structures = 0, b_exact = 0, b_best = -1, b_pairs = 0, b_stems = 0;
    uint64_t b_pair_union[RESEARCH_BITS] = {0};
    bool b_stem_union[GL_NODES] = {0};
    for (int i = 0; i < r.count; i++) {
        const ResearchCandidate *c = &r.candidates[i];
        if (c->status != 1 || !(c->engines & 2u))
            continue;
        bool seen_structure = false;
        for (int j = 0; j < i; j++)
            if (r.candidates[j].status == 1 && (r.candidates[j].engines & 2u) &&
                !strcmp(r.candidates[j].predicted, c->predicted)) {
                seen_structure = true;
                break;
            }
        b_structures += !seen_structure;
        b_exact += !c->fp && !c->fn;
        if (b_best < 0 || research_candidate_better(c, &r.candidates[b_best]))
            b_best = i;
        for (int k = 0; k < RESEARCH_BITS; k++)
            b_pair_union[k] |= c->correct[k];
        for (int id = 1; id < s.count; id++)
            if (s.nodes[id].type == STEM && c->stem_correct[id] == s.nodes[id].pair_count)
                b_stem_union[id] = true;
    }
    for (int k = 0; k < RESEARCH_BITS; k++)
        b_pairs += __builtin_popcountll(b_pair_union[k]);
    for (int id = 1; id < s.count; id++)
        b_stems += b_stem_union[id];
    gl_json_s(b_motor, "motor", "B");
    if (r.systematic) {
        char leaves[SEARCH_LIMBS * 9 + 1];
        search_count_string(&r.systematic->leaves, leaves);
        gl_json_s(b_motor, "proposals", leaves);
        gl_json_s(b_motor, "unique_sequences", leaves);
        gl_json_i(b_motor, "physical_rnafold_candidates", (int64_t)r.systematic->folds);
        gl_json_i(b_motor, "physical_rnafold_candidates_run",
                  (int64_t)r.systematic->run_systematic_folds);
        gl_json_i(b_motor, "all_motors_rnafold_candidates_run", (int64_t)r.systematic->run_folds);
        gl_json_i(b_motor, "cached_physical_results_reused", (int64_t)r.systematic->cache_hits);
        gl_json_i(b_motor, "nodes_closed_or_pruned", (int64_t)r.systematic->run_nodes);
        gl_json_i(b_motor, "distinct_mfe_structures", b_structures);
        gl_json_i(b_motor, "exact_target_results", b_exact);
        gl_json_i(b_motor, "target_pairs_covered", b_pairs);
        gl_json_i(b_motor, "target_pairs_total", target_pair_total);
        gl_json_d(b_motor, "target_pair_coverage_fraction",
                  target_pair_total ? (double)b_pairs / (double)target_pair_total : 0.0);
        gl_json_i(b_motor, "complete_target_stems_seen", b_stems);
        gl_json_d(b_motor, "fold_cpu_ms", r.systematic->fold_cpu_ms);
        gl_json_d(b_motor, "fold_cpu_ms_per_physical_candidate",
                  r.systematic->folds ? r.systematic->fold_cpu_ms / (double)r.systematic->folds : 0.0);
        gl_json_i(b_motor, "peak_rss_sampled_bytes", (int64_t)r.systematic->peak_rss_bytes);
        gl_json_d(b_motor, "best_f1", b_best >= 0 ? r.candidates[b_best].f1 : 0.0);
        gl_json_i(b_motor, "best_tp", b_best >= 0 ? r.candidates[b_best].tp : 0);
        gl_json_i(b_motor, "best_fp", b_best >= 0 ? r.candidates[b_best].fp : 0);
        gl_json_i(b_motor, "best_fn", b_best >= 0 ? r.candidates[b_best].fn : 0);
    } else {
        gl_json_s(b_motor, "proposals", "0");
        gl_json_s(b_motor, "unique_sequences", "0");
        gl_json_i(b_motor, "physical_rnafold_candidates", 0);
        gl_json_i(b_motor, "distinct_mfe_structures", 0);
        gl_json_i(b_motor, "target_pairs_covered", 0);
        gl_json_i(b_motor, "target_pairs_total", target_pair_total);
        gl_json_i(b_motor, "complete_target_stems_seen", 0);
        gl_json_d(b_motor, "fold_cpu_ms", 0.0);
        gl_json_i(b_motor, "peak_rss_sampled_bytes", 0);
    }
    json_object_array_add(motors, b_motor);
    json_object_object_add(report, "motors", motors);
    for (int i = 0; i < r.history_count; i++) {
        ResearchHistory *h = &r.history[i];
        struct json_object *v = json_object_new_object();
        gl_json_i(v, "generation", (int64_t)h->generation);
        gl_json_i(v, "folds", (int64_t)h->folds);
        gl_json_i(v, "evaluated_candidate", (int64_t)h->candidate);
        gl_json_d(v, "best_f1", h->f1);
        gl_json_i(v, "complete_stems", h->stems);
        gl_json_i(v, "correct_components", h->components);
        gl_json_i(v, "strategy", h->strategy);
        gl_json_i(v, "improvement", h->improvement);
        json_object_array_add(hist, v);
    }
    json_object_object_add(report, "strategies", arms);
    json_object_object_add(report, "history", hist);
    char exe[4096], cwd[4096];
    ssize_t exelen = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (exelen < 0)
        snprintf(exe, sizeof(exe), "%s", argv[0]);
    else
        exe[exelen] = 0;
    if (!getcwd(cwd, sizeof(cwd)))
        strcpy(cwd, ".");
    struct json_object *args = resume_argv(exe, argv[1], library, &r, budget, steps, tag);
    size_t command_size = strlen(cwd) * 4 + 32;
    for (size_t i = 0; i < json_object_array_length(args); i++)
        command_size += 4 * strlen(json_object_get_string(json_object_array_get_idx(args, i))) + 4;
    char *command = gl_alloc(command_size), *at = command;
    memcpy(at, "cd ", 3);
    at += 3;
    shell_quote(&at, cwd);
    memcpy(at, " && ", 4);
    at += 4;
    for (size_t i = 0; i < json_object_array_length(args); i++) {
        shell_quote(&at, json_object_get_string(json_object_array_get_idx(args, i)));
        *at++ = ' ';
        *at = 0;
    }
    gl_json_s(report, "resume_command", command);
    free(command);
    json_object_object_add(report, "resume_argv", args);
    gl_json_s(report, "working_directory", cwd);
    struct stat saved;
    gl_json_i(report, "checkpoint_bytes", !stat(state, &saved) ? saved.st_size : 0);
    struct rusage peak;
    getrusage(RUSAGE_SELF, &peak);
    gl_json_i(report, "peak_rss_bytes", (int64_t)peak.ru_maxrss * 1024);
    gl_json_d(report, "total_ms", gl_now() - started);
    gl_output(report, output);
    json_object_put(report);
    if (r.systematic) {
        free(r.systematic->evidence_dir);
        free(r.systematic);
    }
    free(r.context);
    free(r.candidates);
    free(r.jobs);
    free(r.history);
    flock(r.lock_fd, LOCK_UN);
    close(r.lock_fd);
    library_close(&l);
    structure_free(&s);
    json_object_put(p.unsupported);
    sigaction(SIGINT, &old_int, NULL);
    sigaction(SIGTERM, &old_term, NULL);
    sigaction(SIGXCPU, &old_cpu, NULL);
    sigaction(SIGXFSZ, &old_file, NULL);
    return exact && !unknown ? 0 : 1;
}
