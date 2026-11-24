#include "research.h"
#include "systematic.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <math.h>
#include <ctype.h>

const char *research_names[RESEARCH_STRATEGIES] = {"glb",           "csp",      "parametric", "mutation",
                                                   "recombination", "conflict", "diversity"};
uint64_t research_hash(const void *data, size_t n) {
    const unsigned char *p = data;
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}
void research_hex(uint64_t h, char out[17]) { snprintf(out, 17, "%016llx", (unsigned long long)h); }
static struct json_object *get(struct json_object *o, const char *key) {
    struct json_object *v = NULL;
    json_object_object_get_ex(o, key, &v);
    return v;
}
static int64_t num(struct json_object *o, const char *key) { return json_object_get_int64(get(o, key)); }
static const char *str(struct json_object *o, const char *key) {
    const char *v = json_object_get_string(get(o, key));
    return v ? v : "";
}
static struct json_object *bits(const uint64_t *v, int n) {
    struct json_object *a = json_object_new_array();
    for (int i = 0; i < n; i++)
        if (v[i / 64] & (UINT64_C(1) << (i % 64)))
            json_object_array_add(a, json_object_new_int(i));
    return a;
}
bool research_validate(const Puzzle *p, const Structure *s, const char *seq, int *layer) {
    *layer = 0;
    if (!seq || strnlen(seq, GL_MAX + 1) != (size_t)p->n)
        return false;
    for (int i = 0; i < p->n; i++) {
        int b = gl_base(seq[i]);
        if (b < 0 || !(p->domains[i] & (1 << b)) || (p->locks[i] == 'x' && seq[i] != p->initial[i]))
            return false;
    }
    *layer = 1;
    if (!constraints_complete(p, s, seq))
        return false;
    for (int i = 0; i < p->n; i++)
        if (s->partner[i] > i && p->pair_domains[i]) {
            bool allowed = false;
            for (int k = 0; k < 6; k++)
                if ((p->pair_domains[i] & (1 << k)) && seq[i] == gl_pairs[k][0] &&
                    seq[s->partner[i]] == gl_pairs[k][1])
                    allowed = true;
            if (!allowed)
                return false;
        }
    *layer = 2;
    Construction c = {0};
    memcpy(c.seq, seq, (size_t)p->n + 1);
    for (int i = 1; i < s->count; i++)
        if (!component_connections(s, p, &c, i, NULL))
            return false;
    *layer = 3;
    return true;
}
static bool predicted_partners(const char *ss, int n, int partner[GL_MAX]) {
    if (strnlen(ss, GL_MAX + 1) != (size_t)n)
        return false;
    int stack[GL_MAX], top = 0;
    for (int i = 0; i < n; i++) {
        partner[i] = -1;
        if (ss[i] == '(')
            stack[top++] = i;
        else if (ss[i] == ')') {
            if (!top)
                return false;
            int j = stack[--top];
            partner[i] = j;
            partner[j] = i;
        } else if (ss[i] != '.')
            return false;
    }
    return !top;
}
bool research_diagnose(const Structure *s, ResearchCandidate *c, const Fold *f) {
    if (!f->ok || strlen(f->structure) != (size_t)s->n || !isfinite(f->energy))
        return false;
    int predicted[GL_MAX];
    if (!predicted_partners(f->structure, s->n, predicted))
        return false;
    for (int i = 0; i < s->n; i++)
        if (predicted[i] > i && !gl_pair(c->seq[i], c->seq[predicted[i]])) {
            return false;
        }
    strcpy(c->predicted, f->structure);
    c->energy = f->energy;
    c->tp = c->fp = c->fn = c->complete_stems = c->partial_stems = c->absent_stems = c->components = 0;
    memset(c->correct, 0, sizeof(c->correct));
    memset(c->component_ok, 0, sizeof(c->component_ok));
    memset(c->stem_correct, 0, sizeof(c->stem_correct));
    for (int i = 0; i < s->n; i++) {
        if (s->partner[i] > i) {
            if (s->partner[i] == predicted[i]) {
                c->tp++;
                c->correct[i / 64] |= UINT64_C(1) << (i % 64);
            } else
                c->fn++;
        }
        if (predicted[i] > i && predicted[i] != s->partner[i])
            c->fp++;
    }
    c->f1 = 2 * c->tp + c->fp + c->fn ? 2.0 * c->tp / (2 * c->tp + c->fp + c->fn) : 1;
    for (int id = 1; id < s->count; id++) {
        const Component *n = &s->nodes[id];
        bool ok = true;
        for (int k = 0; k < n->count; k++)
            if (s->partner[n->positions[k]] != predicted[n->positions[k]])
                ok = false;
        /* Interface success also requires the neighbours' actual closing pairs. */
        for (int k = 0; k < n->interface_count; k++)
            if (predicted[n->interfaces[k].left] != n->interfaces[k].right)
                ok = false;
        if (ok) {
            c->components++;
            c->component_ok[id / 64] |= UINT64_C(1) << (id % 64);
        }
        if (n->type == STEM) {
            int correct = 0;
            for (int k = 0; k < n->pair_count; k++)
                if (predicted[n->pairs[k].left] == n->pairs[k].right)
                    correct++;
            c->stem_correct[id] = (uint16_t)correct;
            if (correct == n->pair_count)
                c->complete_stems++;
            else if (correct)
                c->partial_stems++;
            else
                c->absent_stems++;
        }
    }
    return true;
}
int research_pair_distance(const ResearchCandidate *a, const ResearchCandidate *b, int n) {
    int pa[GL_MAX], pb[GL_MAX], stack[GL_MAX], top = 0;
    for (int i = 0; i < n; i++) {
        pa[i] = pb[i] = -1;
        if (a->predicted[i] == '(')
            stack[top++] = i;
        else if (a->predicted[i] == ')') {
            if (!top)
                return 0;
            int j = stack[--top];
            pa[i] = j;
            pa[j] = i;
        }
    }
    top = 0;
    for (int i = 0; i < n; i++) {
        if (b->predicted[i] == '(')
            stack[top++] = i;
        else if (b->predicted[i] == ')') {
            if (!top)
                return 0;
            int j = stack[--top];
            pb[i] = j;
            pb[j] = i;
        }
    }
    int d = 0;
    for (int i = 0; i < n; i++) {
        if (pa[i] > i && pa[i] != pb[i])
            d++;
        if (pb[i] > i && pb[i] != pa[i])
            d++;
    }
    return d;
}
void research_measure(const Puzzle *p, const Structure *s, ResearchCandidate *c) {
    Construction built = {0};
    strcpy(built.seq, c->seq);
    compatibility_measure(&built, s);
    c->risk_stems = built.risk_stems;
    c->risk_pairs = built.risk_pairs;
    c->mutations = 0;
    for (int i = 0; i < p->n; i++)
        c->mutations += c->seq[i] != p->initial[i];
}
struct json_object *research_candidate_json(const Research *r, const ResearchCandidate *c) {
    const Structure *s = r->s;
    struct json_object *o = json_object_new_object(), *layers = json_object_new_object();
    char hash[17];
    research_hex(c->hash, hash);
    gl_json_i(o, "id", (int64_t)c->id);
    gl_json_s(o, "sequence", c->seq);
    gl_json_i(o, "engines", c->engines);
    gl_json_i(o, "systematic_evaluations", (int64_t)c->systematic_evaluations);
    gl_json_i(o, "reverse_group_size", c->reverse_group_size);
    struct json_object *reverse_group = json_object_new_array();
    for (int i = 0; i < c->reverse_group_size && i < 5; i++)
        json_object_array_add(reverse_group, json_object_new_int(c->reverse_group[i]));
    json_object_object_add(o, "reverse_group_components", reverse_group);
    gl_json_i(o, "target_energy_known", c->target_energy_known);
    gl_json_s(o, "target_energy_context", c->target_energy_context);
    if (c->target_energy_known) {
        gl_json_d(o, "target_energy_kcal_mol", c->target_energy);
        gl_json_d(o, "competitor_rnaeval_kcal_mol", c->competitor_energy);
        gl_json_d(o, "target_minus_competitor_kcal_mol", c->energy_gap);
    }
    gl_json_s(o, "sequence_hash_fnv1a64", hash);
    gl_json_s(o, "evaluation_context", r->context_hash);
    gl_json_s(o, "strategy", research_names[c->strategy]);
    gl_json_s(o, "evaluation_strategy", research_names[c->evaluation_strategy]);
    gl_json_i(o, "parent", (int64_t)c->parent);
    gl_json_i(o, "donor", (int64_t)c->donor);
    gl_json_i(o, "generation", (int64_t)c->generation);
    gl_json_i(o, "operation", (int64_t)c->operation);
    gl_json_i(o, "discoveries", (int64_t)c->discoveries);
    gl_json_i(o, "origins_mask", c->origins_mask);
    gl_json_i(o, "risk_stems", c->risk_stems);
    gl_json_i(o, "risk_pairs", c->risk_pairs);
    gl_json_i(o, "mutations", c->mutations);
    gl_json_i(o, "uses", (int64_t)c->uses);
    gl_json_i(o, "evaluation_attempts", c->attempts);
    gl_json_s(o, "state",
              c->status == 1   ? "EVALUATED"
              : c->status == 2 ? "FAILED"
              : c->status == 3 ? "IN_FLIGHT"
                               : "PENDING");
    gl_json_s(layers, "A", "PASS");
    gl_json_s(layers, "B", "PASS");
    gl_json_s(layers, "C", "PASS");
    gl_json_s(layers, "D", c->status == 1 ? "PASS" : c->status == 2 ? "FAILED" : "UNKNOWN");
    gl_json_s(layers, "E",
              c->status == 1 ? (c->fp == 0 && c->fn == 0 ? "PASS" : "MISMATCH") : "UNKNOWN");
    bool unknown = json_object_array_length(r->p->unsupported) > 0;
    for (int k = 0; k < r->p->constraint_count; k++)
        unknown |= r->p->constraints[k].kind == CT_UNKNOWN;
    gl_json_s(layers, "F_supported_mandatory_rules", "PASS");
    gl_json_s(layers, "F_unsupported_requirements", unknown ? "UNSUPPORTED" : "NONE");
    gl_json_s(layers, "G_eterna", "PENDING_NOT_AUTHORIZED_OR_CONNECTED");
    json_object_object_add(o, "validation", layers);
    json_object_object_add(o, "constraints", constraints_json(r->p, s, c->seq,
                                                                  c->status == 1 ? c->predicted : NULL));
    struct json_object *quotas = json_object_new_object(), *bases = json_object_new_object(),
                       *pairs = json_object_new_object();
    int base_counts[4] = {0}, pair_counts[PAIR_KINDS];
    for (int i = 0; i < s->n; i++)
        base_counts[gl_base(c->seq[i])]++;
    target_pair_counts(s, c->seq, pair_counts);
    for (int k = 0; k < 4; k++) {
        struct json_object *v = json_object_new_object();
        gl_json_i(v, "min", r->p->min[k]);
        gl_json_i(v, "max", r->p->max[k]);
        gl_json_i(v, "observed", base_counts[k]);
        char name[2] = {gl_bases[k], 0};
        json_object_object_add(bases, name, v);
    }
    for (int k = 0; k < PAIR_KINDS; k++) {
        struct json_object *v = json_object_new_object();
        gl_json_i(v, "min", r->p->pair_min[k]);
        gl_json_i(v, "max", r->p->pair_max[k]);
        gl_json_i(v, "observed", pair_counts[k]);
        json_object_object_add(pairs, gl_pair_names[k], v);
    }
    json_object_object_add(quotas, "bases", bases);
    json_object_object_add(quotas, "target_pairs", pairs);
    gl_json_i(quotas, "mutations", c->mutations);
    gl_json_i(quotas, "mutation_min", r->p->mut_min);
    gl_json_i(quotas, "mutation_max", r->p->mut_max);
    json_object_object_add(o, "quotas", quotas);
    json_object_object_add(o, "unsupported_features", json_object_get(r->p->unsupported));
    struct json_object *mut = json_object_new_array();
    const char *parent =
        c->parent && c->parent <= (uint64_t)r->count ? r->candidates[c->parent - 1].seq : r->p->initial;
    for (int i = 0; i < s->n; i++)
        if (parent[i] != c->seq[i]) {
            struct json_object *change = json_object_new_array();
            json_object_array_add(change, json_object_new_int(i));
            char from[2] = {parent[i], 0}, to[2] = {c->seq[i], 0};
            json_object_array_add(change, json_object_new_string(from));
            json_object_array_add(change, json_object_new_string(to));
            json_object_array_add(mut, change);
        }
    json_object_object_add(o, "mutations_from_parent", mut);
    struct json_object *results = json_object_new_array();
    for (int i = 0; i < c->attempts; i++) {
        struct json_object *a = json_object_new_object();
        gl_json_i(a, "attempt", i + 1);
        gl_json_s(a, "status",
                  c->attempt_results[i] == 1   ? "FOLDED"
                  : c->attempt_results[i] == 2 ? "ENGINE_FAILED"
                  : c->attempt_results[i] == 3 ? "INTERRUPTED_RESULT_UNKNOWN"
                                               : "IN_FLIGHT");
        json_object_array_add(results, a);
    }
    json_object_object_add(o, "previous_results", results);
    if (c->status == 1) {
        gl_json_s(o, "predicted_structure", c->predicted);
        gl_json_i(o, "tp", c->tp);
        gl_json_i(o, "fp", c->fp);
        gl_json_i(o, "fn", c->fn);
        gl_json_d(o, "f1", c->f1);
        gl_json_d(o, "energy_kcal_mol", c->energy);
        gl_json_i(o, "complete_stems", c->complete_stems);
        gl_json_i(o, "partial_stems", c->partial_stems);
        gl_json_i(o, "absent_stems", c->absent_stems);
        gl_json_i(o, "correct_components", c->components);
        gl_json_i(o, "source_conflicts_removed", c->removed);
        json_object_object_add(o, "correct_target_pair_left_endpoints", bits(c->correct, s->n));
        json_object_object_add(o, "correct_component_ids", bits(c->component_ok, s->count));
        struct json_object *stems = json_object_new_array(), *bad = json_object_new_array();
        int ps[GL_MAX];
        if (predicted_partners(c->predicted, s->n, ps)) {
            for (int i = 0; i < s->n; i++)
                if (ps[i] > i && ps[i] != s->partner[i]) {
                    struct json_object *pair = json_object_new_array();
                    json_object_array_add(pair, json_object_new_int(i));
                    json_object_array_add(pair, json_object_new_int(ps[i]));
                    json_object_array_add(bad, pair);
                }
        }
        for (int id = 1; id < s->count; id++)
            if (s->nodes[id].type == STEM) {
                struct json_object *v = json_object_new_object();
                gl_json_i(v, "component", id);
                gl_json_i(v, "correct_pairs", c->stem_correct[id]);
                gl_json_i(v, "target_pairs", s->nodes[id].pair_count);
                gl_json_s(v, "status",
                          c->stem_correct[id] == s->nodes[id].pair_count ? "COMPLETE"
                          : c->stem_correct[id]                          ? "PARTIAL"
                                                                         : "ABSENT");
                json_object_array_add(stems, v);
            }
        json_object_object_add(o, "stems", stems);
        json_object_object_add(o, "incorrect_predicted_pairs", bad);
    }
    return o;
}

/* Context is compared byte-for-byte; FNV hashes are labels/checksums, never the
 * sole identity check. Constraints and engine executable fingerprint matter. */
char *research_context(const Puzzle *p, const Library *l, const char *tag) {
    struct json_object *o = json_object_new_object();
    gl_json_s(o, "semantics", "research-mfe-v1;37C;dangles=2;installed-defaults");
    gl_json_s(o, "target", p->target);
    gl_json_s(o, "folder_requested", p->folder);
    gl_json_s(o, "puzzle_type", p->puzzle_type);
    gl_json_s(o, "objective_type", p->objective_type);
    gl_json_s(o, "initial", p->initial);
    gl_json_s(o, "locks", p->locks);
    gl_json_s(o, "tag", tag);
    gl_json_s(o, "rnafold_version", thermodynamics_version());
    const char *bin = getenv("RNAFOLD_BIN");
    if (!bin || !*bin)
        bin = "RNAfold";
    gl_json_s(o, "rnafold_bin", bin);
    char resolved[4096] = {0};
    if (strchr(bin, '/'))
        snprintf(resolved, sizeof(resolved), "%s", bin);
    else {
        char *path = strdup(getenv("PATH") ? getenv("PATH") : "");
        char *save = NULL;
        for (char *d = strtok_r(path, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
            snprintf(resolved, sizeof(resolved), "%s/%s", d, bin);
            if (!access(resolved, X_OK))
                break;
            resolved[0] = 0;
        }
        free(path);
    }
    uint64_t h = UINT64_C(14695981039346656037);
    FILE *f = fopen(resolved, "rb");
    if (f) {
        int ch;
        while ((ch = fgetc(f)) != EOF) {
            h ^= (unsigned char)ch;
            h *= UINT64_C(1099511628211);
        }
        fclose(f);
    }
    char hash[17];
    research_hex(h, hash);
    gl_json_s(o, "engine_executable_fnv1a64", hash);
    (void)l; /* GLB affects generation, not the identity of an MFE calculation. */
    const char *envs[] = {"VRNA_DATAPATH", "RNAFOLD_PARAMS"};
    for (int i = 0; i < 2; i++)
        gl_json_s(o, envs[i], getenv(envs[i]) ? getenv(envs[i]) : "");
    struct json_object *d = json_object_new_array(), *pd = json_object_new_array(),
                       *limits = json_object_new_array();
    for (int i = 0; i < p->n; i++) {
        json_object_array_add(d, json_object_new_int(p->domains[i]));
        json_object_array_add(pd, json_object_new_int(p->pair_domains[i]));
    }
    for (int b = 0; b < 4; b++) {
        json_object_array_add(limits, json_object_new_int(p->min[b]));
        json_object_array_add(limits, json_object_new_int(p->max[b]));
    }
    for (int b = 0; b < 3; b++) {
        json_object_array_add(limits, json_object_new_int(p->pair_min[b]));
        json_object_array_add(limits, json_object_new_int(p->pair_max[b]));
    }
    json_object_array_add(limits, json_object_new_int(p->mut_min));
    json_object_array_add(limits, json_object_new_int(p->mut_max));
    json_object_object_add(o, "domains", d);
    json_object_object_add(o, "pair_domains", pd);
    json_object_object_add(o, "limits", limits);
    json_object_object_add(o, "requirements",
                           constraints_json(p, NULL, NULL, NULL)); /* No fold result in context. */
    json_object_object_add(o, "unsupported", json_object_get(p->unsupported));
    char *result = strdup(json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN));
    json_object_put(o);
    return result;
}

static struct json_object *payload(const Research *r) {
    struct json_object *o = json_object_new_object(), *cs = json_object_new_array(),
                       *arms = json_object_new_array(), *jobs = json_object_new_array(),
                       *history = json_object_new_array();
    gl_json_s(o, "context", r->context);
    gl_json_s(o, "context_hash", r->context_hash);
#define SAVE(x) gl_json_i(o, #x, (int64_t)r->x)
    SAVE(seed);
    SAVE(rng);
    SAVE(generation);
    SAVE(since_generation);
    SAVE(empty_rounds);
    SAVE(folds);
    SAVE(successful);
    SAVE(duplicates);
    SAVE(invalid);
    SAVE(stagnation);
    SAVE(switches);
    SAVE(checkpoints);
    SAVE(csp_nodes);
    SAVE(csp_pruned);
    SAVE(recombinations);
    SAVE(reused_contributions);
#undef SAVE
    gl_json_i(o, "best", r->best);
    gl_json_i(o, "node_budget", (int64_t)r->node_budget);
    gl_json_i(o, "frontier", r->frontier);
    gl_json_i(o, "enabled_mask", r->enabled);
    gl_json_i(o, "selection", r->selection);
    gl_json_s(o, "credit_policy", r->credit ? "transitions" : "contributions");
    gl_json_i(o, "packet", r->packet);
    char libhash[17];
    research_hex(research_hash(r->library->map, r->library->size), libhash);
    gl_json_s(o, "generation_library_hash", libhash);
    for (int i = 0; i < r->count; i++)
        json_object_array_add(cs, research_candidate_json(r, &r->candidates[i]));
    for (int i = 0; i < RESEARCH_STRATEGIES; i++) {
        const ResearchArm *a = &r->arms[i];
        struct json_object *v = json_object_new_object();
        gl_json_s(v, "name", research_names[i]);
#define ARM(x) gl_json_i(v, #x, (int64_t)a->x)
        ARM(jobs);
        ARM(proposed);
        ARM(accepted);
        ARM(folds);
        ARM(failures);
        ARM(progress);
        ARM(cursor);
        ARM(empty_jobs);
        ARM(duplicate_proposals);
        ARM(invalid_proposals);
        ARM(capacity_rejections);
        ARM(peak_rss_bytes);
        gl_json_i(v, "telemetry_version", a->telemetry_version);
#undef ARM
        gl_json_d(v, "reward", a->reward);
        gl_json_d(v, "cpu_ms", a->cpu_ms);
        gl_json_d(v, "fold_cpu_ms", a->fold_cpu_ms);
        json_object_array_add(arms, v);
    }
    for (int i = 0; i < r->job_count; i++) {
        const ResearchJob *j = &r->jobs[i];
        struct json_object *v = json_object_new_array();
        json_object_array_add(v, json_object_new_int(j->strategy));
        json_object_array_add(v, json_object_new_int64((int64_t)j->source));
        json_object_array_add(v, json_object_new_int64((int64_t)j->donor));
        json_object_array_add(v, json_object_new_int64((int64_t)j->operation));
        json_object_array_add(v, json_object_new_int64((int64_t)j->generation));
        json_object_array_add(jobs, v);
    }
    for (int i = 0; i < r->history_count; i++) {
        const ResearchHistory *h = &r->history[i];
        struct json_object *v = json_object_new_object();
        gl_json_i(v, "generation", (int64_t)h->generation);
        gl_json_i(v, "rnafold_calls", (int64_t)h->folds);
        gl_json_i(v, "best_id", (int64_t)h->best);
        gl_json_i(v, "evaluated_candidate", (int64_t)h->candidate);
        gl_json_d(v, "best_f1", h->f1);
        gl_json_i(v, "complete_stems", h->stems);
        gl_json_i(v, "correct_components", h->components);
        gl_json_i(v, "strategy", h->strategy);
        gl_json_i(v, "improvement", h->improvement);
        json_object_array_add(history, v);
    }
    json_object_object_add(o, "populations", research_populations_json(r));
    if (r->systematic)
        json_object_object_add(o, "systematic", systematic_json(r));
    json_object_object_add(o, "candidates", cs);
    json_object_object_add(o, "arms", arms);
    json_object_object_add(o, "jobs", jobs);
    json_object_object_add(o, "history", history);
    return o;
}
bool research_checkpoint(Research *r, char *error, size_t cap) {
    r->checkpoints++;
    struct json_object *p = payload(r), *o = json_object_new_object();
    const char *raw = json_object_to_json_string_ext(p, JSON_C_TO_STRING_PLAIN);
    char checksum[17];
    research_hex(research_hash(raw, strlen(raw)), checksum);
    gl_json_s(o, "format", r->systematic ? "GALANTIC_RESEARCH_2" : "GALANTIC_RESEARCH_1");
    gl_json_s(o, "checksum_fnv1a64", checksum);
    json_object_object_add(o, "payload", p);
    const char *bytes = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    size_t n = strlen(bytes);
    if (n > r->state_limit) {
        snprintf(error, cap, "checkpoint exceeds state limit; prior checkpoint preserved");
        json_object_put(o);
        return false;
    }
    char *temp = gl_alloc(strlen(r->state_path) + 16);
    snprintf(temp, strlen(r->state_path) + 16, "%s.tmp.XXXXXX", r->state_path);
    int fd = mkstemp(temp);
    bool ok = false;
    if (fd < 0)
        goto done;
    size_t used = 0;
    while (used < n) {
        ssize_t w = write(fd, bytes + used, n - used);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            goto close_file;
        used += (size_t)w;
    }
    if (fsync(fd))
        goto close_file;
    if (close(fd)) {
        fd = -1;
        goto done;
    }
    fd = -1;
    if (rename(temp, r->state_path))
        goto done;
    char *dir = strdup(r->state_path), *slash = strrchr(dir, '/');
    if (slash) {
        if (slash == dir)
            slash[1] = 0;
        else
            *slash = 0;
    } else
        strcpy(dir, ".");
    int dfd = open(dir, O_RDONLY);
    free(dir);
    if (dfd < 0)
        goto done;
    int synced = fsync(dfd);
    close(dfd);
    if (synced)
        goto done;
    ok = true;
    goto done;
close_file:
    close(fd);
done:
    if (!ok) {
        unlink(temp);
        snprintf(error, cap, "atomic checkpoint failed: %s", strerror(errno));
    }
    free(temp);
    json_object_put(o);
    return ok;
}

/* A v1 archive has no coverage cursor. Its physical results can be reused
 * under new propagation if all non-domain context fields match and every
 * sequence passes the current constraints. B still starts with zero coverage. */
static bool drop_single_objective_type_marker(struct json_object *context) {
    if (!context)
        return false;
    struct json_object *unsupported = get(context, "unsupported");
    if (!json_object_is_type(unsupported, json_type_array))
        return false;
    bool has_type_marker = false;
    for (size_t i = 0; i < json_object_array_length(unsupported); i++) {
        struct json_object *entry = json_object_array_get_idx(unsupported, i);
        has_type_marker |= json_object_is_type(entry, json_type_string) &&
                           !strcmp(json_object_get_string(entry), "type");
    }
    if (!has_type_marker)
        return true;
    const char *objective_type = str(context, "objective_type");
    if (!objective_type || strcmp(objective_type, "single"))
        return false;
    for (size_t i = json_object_array_length(unsupported); i > 0; i--) {
        struct json_object *entry = json_object_array_get_idx(unsupported, i - 1);
        if (json_object_is_type(entry, json_type_string) &&
            !strcmp(json_object_get_string(entry), "type"))
            json_object_array_del_idx(unsupported, i - 1, 1);
    }
    return true;
}
/* SHAPE,0 was previously emitted as UNSUPPORTED. Eterna serializes this rule
 * as a check that the folded pair map matches target state zero; the target
 * itself is already an exact field in the research context. Removing only
 * this derived marker allows physical results/checkpoints to resume safely. */
static bool drop_supported_shape_zero_requirement(struct json_object *context) {
    struct json_object *requirements = get(context, "requirements");
    if (!requirements)
        return true;
    if (!json_object_is_type(requirements, json_type_array))
        return false;
    for (size_t i = json_object_array_length(requirements); i > 0; i--) {
        struct json_object *entry = json_object_array_get_idx(requirements, i - 1);
        if (!json_object_is_type(entry, json_type_object))
            continue;
        const char *name = str(entry, "name");
        struct json_object *limit = get(entry, "limit"), *state = get(entry, "target_state"),
                           *scope = get(entry, "scope"), *status = get(entry, "status");
        bool known_fields = true;
        json_object_object_foreach(entry, key, value) {
            (void)value;
            if (strcmp(key, "name") && strcmp(key, "limit") && strcmp(key, "target_state") &&
                strcmp(key, "scope") && strcmp(key, "status"))
                known_fields = false;
        }
        bool known_state = !state || (json_object_is_type(state, json_type_int) &&
                                      json_object_get_int(state) == 0);
        bool known_scope = !scope ||
                           (json_object_is_type(scope, json_type_string) &&
                            !strcmp(json_object_get_string(scope), "FULL_TARGET_BASE_PAIR_MAP"));
        bool known_status = status && json_object_is_type(status, json_type_string) &&
                            (!strcmp(json_object_get_string(status), "UNSUPPORTED") ||
                             !strcmp(json_object_get_string(status), "PENDING_PHYSICAL"));
        if (known_fields && known_state && known_scope && known_status && name &&
            !strcmp(name, "SHAPE") && limit && json_object_is_type(limit, json_type_int) &&
            json_object_get_int(limit) == 0)
            json_object_array_del_idx(requirements, i - 1, 1);
    }
    return true;
}
static bool normalize_supported_rule_markers(struct json_object *context) {
    return drop_single_objective_type_marker(context) &&
           drop_supported_shape_zero_requirement(context);
}
static bool migrated_known_rule_markers(const Research *r, struct json_object *payload) {
    struct json_object *old = json_tokener_parse(str(payload, "context")),
                       *current = json_tokener_parse(r->context);
    if (!old || !current) {
        if (old)
            json_object_put(old);
        if (current)
            json_object_put(current);
        return false;
    }
    bool equivalent = normalize_supported_rule_markers(old) &&
                      normalize_supported_rule_markers(current) &&
                      !strcmp(json_object_to_json_string_ext(old, JSON_C_TO_STRING_PLAIN),
                              json_object_to_json_string_ext(current, JSON_C_TO_STRING_PLAIN));
    json_object_put(old);
    json_object_put(current);
    return equivalent;
}
static bool migrated_context(const Research *r, struct json_object *payload) {
    if (!r->systematic || get(payload, "systematic"))
        return false;
    struct json_object *a = json_tokener_parse(str(payload, "context")),
                       *b = json_tokener_parse(r->context);
    if (!a || !b) {
        if (a)
            json_object_put(a);
        if (b)
            json_object_put(b);
        return false;
    }
    bool objective_metadata_compatible = normalize_supported_rule_markers(a) &&
                                         normalize_supported_rule_markers(b);
    json_object_object_del(a, "domains");
    json_object_object_del(a, "pair_domains");
    json_object_object_del(b, "domains");
    json_object_object_del(b, "pair_domains");
    bool equal = objective_metadata_compatible &&
                 !strcmp(json_object_to_json_string_ext(a, JSON_C_TO_STRING_PLAIN),
                         json_object_to_json_string_ext(b, JSON_C_TO_STRING_PLAIN));
    json_object_put(a);
    json_object_put(b);
    return equal;
}
bool research_load(Research *r, char *error, size_t cap) {
    struct stat st;
    if (stat(r->state_path, &st)) {
        if (errno == ENOENT)
            return true;
        snprintf(error, cap, "cannot read state");
        return false;
    }
    if (st.st_size < 1 || st.st_size > INT32_MAX || (uint64_t)st.st_size > r->state_limit) {
        snprintf(error, cap, "state exceeds configured limit");
        return false;
    }
    char *input = gl_alloc((size_t)st.st_size + 1);
    FILE *file = fopen(r->state_path, "rb");
    if (!file) {
        free(input);
        snprintf(error, cap, "cannot open state");
        return false;
    }
    size_t read_bytes = fread(input, 1, (size_t)st.st_size, file);
    fclose(file);
    struct json_tokener *tok = json_tokener_new();
    json_tokener_set_flags(tok, JSON_TOKENER_STRICT);
    struct json_object *o =
        read_bytes == (size_t)st.st_size ? json_tokener_parse_ex(tok, input, (int)read_bytes) : NULL;
    size_t end = json_tokener_get_parse_end(tok);
    while (end < read_bytes && isspace((unsigned char)input[end]))
        end++;
    if (json_tokener_get_error(tok) != json_tokener_success || end != read_bytes) {
        if (o)
            json_object_put(o);
        o = NULL;
    }
    json_tokener_free(tok);
    free(input);
    struct json_object *p = o ? get(o, "payload") : NULL;
    bool ok = false;
    if (!o ||
        (strcmp(str(o, "format"), "GALANTIC_RESEARCH_1") &&
         strcmp(str(o, "format"), "GALANTIC_RESEARCH_2")) ||
        !p)
        goto invalid;
    const char *raw = json_object_to_json_string_ext(p, JSON_C_TO_STRING_PLAIN);
    char checksum[17];
    research_hex(research_hash(raw, strlen(raw)), checksum);
    if (strcmp(checksum, str(o, "checksum_fnv1a64")) ||
        (strcmp(r->context, str(p, "context")) && !migrated_known_rule_markers(r, p) &&
         !migrated_context(r, p)))
        goto invalid;
    if (num(p, "seed") != (int64_t)r->seed || num(p, "node_budget") != (int64_t)r->node_budget ||
        num(p, "frontier") != r->frontier || num(p, "packet") != r->packet)
        goto invalid;
    char libhash[17];
    research_hex(research_hash(r->library->map, r->library->size), libhash);
    if (strcmp(libhash, str(p, "generation_library_hash")))
        goto invalid;
    struct json_object *cs = get(p, "candidates"), *jobs = get(p, "jobs"), *history = get(p, "history"),
                       *arms = get(p, "arms");
    if (!json_object_is_type(cs, json_type_array) || !json_object_is_type(jobs, json_type_array) ||
        !json_object_is_type(history, json_type_array) || !json_object_is_type(arms, json_type_array) ||
        json_object_array_length(cs) > (size_t)r->capacity ||
        json_object_array_length(jobs) > (size_t)r->job_capacity ||
        json_object_array_length(history) > (size_t)r->history_capacity ||
        json_object_array_length(arms) != RESEARCH_STRATEGIES)
        goto invalid;
#define LOAD(x) r->x = (uint64_t)num(p, #x)
    LOAD(rng);
    LOAD(generation);
    LOAD(since_generation);
    LOAD(empty_rounds);
    LOAD(folds);
    LOAD(successful);
    LOAD(duplicates);
    LOAD(invalid);
    LOAD(stagnation);
    LOAD(switches);
    LOAD(checkpoints);
    LOAD(csp_nodes);
    LOAD(csp_pruned);
    LOAD(recombinations);
    LOAD(reused_contributions);
#undef LOAD
    r->best = (int)num(p, "best");
    r->count = (int)json_object_array_length(cs);
    for (int i = 0; i < r->count; i++) {
        struct json_object *v = json_object_array_get_idx(cs, i);
        ResearchCandidate *c = &r->candidates[i];
        const char *seq = str(v, "sequence");
        int layer;
        if (!research_validate(r->p, r->s, seq, &layer) || num(v, "id") != i + 1)
            goto invalid;
        c->id = (uint64_t)i + 1;
        strcpy(c->seq, seq);
        c->hash = research_hash(seq, strlen(seq));
        char hash[17];
        research_hex(c->hash, hash);
        if (strcmp(hash, str(v, "sequence_hash_fnv1a64")))
            goto invalid;
        for (int j = 0; j < i; j++)
            if (!strcmp(seq, r->candidates[j].seq))
                goto invalid;
        c->engines = (unsigned)num(v, "engines");
        c->systematic_evaluations = (uint64_t)num(v, "systematic_evaluations");
        struct json_object *group = get(v, "reverse_group_components");
        c->reverse_group_size = (uint8_t)num(v, "reverse_group_size");
        if (c->reverse_group_size > 5 ||
            (group && (!json_object_is_type(group, json_type_array) ||
                       json_object_array_length(group) != c->reverse_group_size)))
            goto invalid;
        for (int k = 0; k < c->reverse_group_size; k++) {
            int id = json_object_get_int(json_object_array_get_idx(group, k));
            if (id <= 0 || id >= r->s->count || r->s->nodes[id].type != STEM)
                goto invalid;
            for (int j = 0; j < k; j++)
                if (c->reverse_group[j] == id)
                    goto invalid;
            c->reverse_group[k] = (uint16_t)id;
        }
        c->target_energy_known = json_object_get_boolean(get(v, "target_energy_known"));
        snprintf(c->target_energy_context, sizeof(c->target_energy_context), "%s",
                 str(v, "target_energy_context"));
        c->target_energy = json_object_get_double(get(v, "target_energy_kcal_mol"));
        c->competitor_energy = json_object_get_double(get(v, "competitor_rnaeval_kcal_mol"));
        c->energy_gap = json_object_get_double(get(v, "target_minus_competitor_kcal_mol"));
        c->strategy = -1;
        for (int k = 0; k < RESEARCH_STRATEGIES; k++)
            if (!strcmp(str(v, "strategy"), research_names[k]))
                c->strategy = k;
        c->evaluation_strategy = c->strategy;
        for (int k = 0; k < RESEARCH_STRATEGIES; k++)
            if (!strcmp(str(v, "evaluation_strategy"), research_names[k]))
                c->evaluation_strategy = k;
        if (c->strategy < 0)
            goto invalid;
        if (!c->engines)
            c->engines = c->strategy <= RS_PARAMETRIC ? 1u : 4u;
        c->parent = (uint64_t)num(v, "parent");
        c->donor = (uint64_t)num(v, "donor");
        c->generation = (uint64_t)num(v, "generation");
        c->operation = (uint64_t)num(v, "operation");
        c->uses = (uint64_t)num(v, "uses");
        c->discoveries = (uint64_t)num(v, "discoveries");
        c->origins_mask = (uint8_t)num(v, "origins_mask");
        c->risk_stems = (int)num(v, "risk_stems");
        c->risk_pairs = (int)num(v, "risk_pairs");
        c->mutations = (int)num(v, "mutations");
        c->attempts = (int)num(v, "evaluation_attempts");
        if (c->parent >= (uint64_t)i + 1 || c->donor >= (uint64_t)i + 1 || c->attempts < 0 ||
            c->attempts > 2)
            goto invalid;
        const char *state = str(v, "state");
        c->status = !strcmp(state, "EVALUATED")   ? 1
                    : !strcmp(state, "FAILED")    ? 2
                    : !strcmp(state, "IN_FLIGHT") ? 3
                    : !strcmp(state, "PENDING")   ? 0
                                                  : -1;
        if (c->status < 0)
            goto invalid;
        if (c->status == 1) {
            const char *ss = str(v, "predicted_structure");
            if (strlen(ss) != (size_t)r->s->n)
                goto invalid;
            Fold f = {.ok = true, .energy = json_object_get_double(get(v, "energy_kcal_mol"))};
            strcpy(f.structure, ss);
            if (!research_diagnose(r->s, c, &f) || c->tp != num(v, "tp") || c->fp != num(v, "fp") ||
                c->fn != num(v, "fn") || fabs(c->f1 - json_object_get_double(get(v, "f1"))) > 1e-12)
                goto invalid;
            c->removed = (int)num(v, "source_conflicts_removed");
        }
        struct json_object *results = get(v, "previous_results");
        if (!json_object_is_type(results, json_type_array) ||
            json_object_array_length(results) != (size_t)c->attempts)
            goto invalid;
        for (int z = 0; z < c->attempts; z++) {
            const char *state_result = str(json_object_array_get_idx(results, z), "status");
            c->attempt_results[z] = !strcmp(state_result, "FOLDED")                       ? 1
                                    : !strcmp(state_result, "ENGINE_FAILED")              ? 2
                                    : !strcmp(state_result, "INTERRUPTED_RESULT_UNKNOWN") ? 3
                                                                                          : 0;
        }
        if (c->status == 3) {
            if (!c->attempts)
                goto invalid;
            c->attempt_results[c->attempts - 1] = 3;
            c->status = c->attempts < 2 ? 0 : 2;
        } /* bounded uncertainty retry */
    }
    for (int i = 0; i < RESEARCH_STRATEGIES; i++) {
        struct json_object *v = json_object_array_get_idx(arms, i);
        ResearchArm *a = &r->arms[i];
        if (strcmp(str(v, "name"), research_names[i]))
            goto invalid;
#define LARM(x) a->x = (uint64_t)num(v, #x)
        LARM(jobs);
        LARM(proposed);
        LARM(accepted);
        LARM(folds);
        LARM(failures);
        LARM(progress);
        LARM(cursor);
        LARM(empty_jobs);
        if (get(v, "duplicate_proposals")) {
            LARM(duplicate_proposals);
            LARM(invalid_proposals);
            LARM(capacity_rejections);
            LARM(peak_rss_bytes);
            a->telemetry_version = (uint8_t)num(v, "telemetry_version");
            a->fold_cpu_ms = json_object_get_double(get(v, "fold_cpu_ms"));
        } else {
            a->telemetry_version = 0;
        }
#undef LARM
        a->reward = json_object_get_double(get(v, "reward"));
        a->cpu_ms = json_object_get_double(get(v, "cpu_ms"));
    }
    r->job_count = (int)json_object_array_length(jobs);
    for (int i = 0; i < r->job_count; i++) {
        struct json_object *v = json_object_array_get_idx(jobs, i);
        if (!json_object_is_type(v, json_type_array) || json_object_array_length(v) != 5)
            goto invalid;
        r->jobs[i] = (ResearchJob){
            .strategy = json_object_get_int(json_object_array_get_idx(v, 0)),
            .source = (uint64_t)json_object_get_int64(json_object_array_get_idx(v, 1)),
            .donor = (uint64_t)json_object_get_int64(json_object_array_get_idx(v, 2)),
            .operation = (uint64_t)json_object_get_int64(json_object_array_get_idx(v, 3)),
            .generation = (uint64_t)json_object_get_int64(json_object_array_get_idx(v, 4))};
        if (r->jobs[i].strategy < 0 || r->jobs[i].strategy >= RESEARCH_STRATEGIES ||
            r->jobs[i].source > (uint64_t)r->count || r->jobs[i].donor > (uint64_t)r->count)
            goto invalid;
    }
    r->history_count = (int)json_object_array_length(history);
    for (int i = 0; i < r->history_count; i++) {
        struct json_object *v = json_object_array_get_idx(history, i);
        r->history[i] = (ResearchHistory){.generation = (uint64_t)num(v, "generation"),
                                          .folds = (uint64_t)num(v, "rnafold_calls"),
                                          .best = (uint64_t)num(v, "best_id"),
                                          .candidate = (uint64_t)num(v, "evaluated_candidate"),
                                          .f1 = json_object_get_double(get(v, "best_f1")),
                                          .stems = (int)num(v, "complete_stems"),
                                          .components = (int)num(v, "correct_components"),
                                          .strategy = (int)num(v, "strategy"),
                                          .improvement = num(v, "improvement") != 0};
    }
    if (r->best >= r->count || r->best < -1 || (r->best >= 0 && r->candidates[r->best].status != 1))
        goto invalid;
    if (!systematic_load(r, get(p, "systematic"), error, cap))
        goto done;
    ok = true;
    goto done;
invalid:
    snprintf(error, cap,
             "invalid/corrupt state, changed evaluation context or incompatible generation settings; "
             "original file preserved");
done:
    if (o)
        json_object_put(o);
    return ok;
}
int research_admit(Research *r, const char *seq, int strategy, uint64_t parent, uint64_t donor) {
    ResearchArm *arm = &r->arms[strategy];
    arm->proposed++;
    int layer;
    if (!research_validate(r->p, r->s, seq, &layer)) {
        GL_TRACE("research","discard",
            gl_json_s(trace_record,"strategy",research_names[strategy]);
            gl_json_s(trace_record,"reason",layer==0?"length_base_or_lock":
                      layer==1?"constraint_or_oriented_pair":"component_interfaces");
            if(seq) gl_json_s(trace_record,"sequence",seq);
            json_object_object_add(trace_record,"constraints",constraints_json(r->p,r->s,seq,NULL)));
        r->invalid++;
        arm->invalid_proposals++;
        return -1;
    }
    uint64_t hash = research_hash(seq, strlen(seq));
    for (int i = 0; i < r->count; i++)
        if (r->candidates[i].hash == hash && !strcmp(r->candidates[i].seq, seq)) {
            GL_TRACE("research","discard",
                gl_json_s(trace_record,"strategy",research_names[strategy]);
                gl_json_s(trace_record,"reason","duplicate");
                gl_json_i(trace_record,"existing_id",(int64_t)r->candidates[i].id));
            r->duplicates++;
            arm->duplicate_proposals++;
            r->candidates[i].origins_mask |= (uint8_t)(1 << strategy);
            r->candidates[i].engines |= strategy <= RS_PARAMETRIC ? 1u : 4u;
            r->candidates[i].discoveries++;
            return -1;
        }
    if (r->count >= r->capacity) {
        GL_TRACE("research","discard",gl_json_s(trace_record,"reason","candidate_capacity"));
        r->resource_full = true;
        arm->capacity_rejections++;
        return -1;
    }
    int i = r->count++;
    ResearchCandidate *c = &r->candidates[i];
    *c = (ResearchCandidate){.id = (uint64_t)i + 1,
                             .hash = hash,
                             .parent = parent,
                             .donor = donor,
                             .generation = r->generation,
                             .strategy = strategy,
                             .evaluation_strategy = strategy};
    strcpy(c->seq, seq);
    c->origins_mask = (uint8_t)(1 << strategy);
    c->engines = strategy <= RS_PARAMETRIC ? 1u : 4u;
    c->discoveries = 1;
    Construction built = {0};
    strcpy(built.seq, seq);
    compatibility_measure(&built, r->s);
    c->risk_stems = built.risk_stems;
    c->risk_pairs = built.risk_pairs;
    for (int k = 0; k < r->p->n; k++)
        c->mutations += seq[k] != r->p->initial[k];
    arm->accepted++;
    GL_TRACE("research","admit",
        gl_json_i(trace_record,"candidate",(int64_t)c->id);
        gl_json_i(trace_record,"parent",(int64_t)parent);
        gl_json_i(trace_record,"donor",(int64_t)donor);
        gl_json_s(trace_record,"strategy",research_names[strategy]);
        const char *before=parent?r->candidates[parent-1].seq:r->p->initial;
        gl_trace_mutations(trace_record,before,seq,r->p->n));
    return i;
}
