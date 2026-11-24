#include "research.h"
#include "systematic.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const Puzzle *p;
    const Structure *s;
    Construction trial, *out;
    const char *preferred;
    int left[GL_MAX], right[GL_MAX], count, vars, goal;
    uint64_t salt, nodes, budget, pruned;
    Pair forbidden;
} RepairCsp;
static uint64_t mix(uint64_t x) {
    x ^= x >> 30;
    x *= UINT64_C(0xbf58476d1ce4e5b9);
    x ^= x >> 27;
    x *= UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}
static void repair_visit(RepairCsp *c) {
    if (research_stopped || c->count >= c->goal || c->nodes >= c->budget)
        return;
    c->nodes++;
    Domains d;
    if (!construction_domains(c->p, c->s, &c->trial, &d, NULL)) {
        c->pruned++;
        return;
    }
    if (c->forbidden.left >= 0 && c->trial.seq[c->forbidden.left] && c->trial.seq[c->forbidden.right] &&
        gl_pair(c->trial.seq[c->forbidden.left], c->trial.seq[c->forbidden.right])) {
        c->pruned++;
        return;
    }
    int selected = -1, size = 7;
    for (int v = 0; v < c->vars; v++)
        if (!c->trial.seq[c->left[v]]) {
            int n = gl_pop(c->right[v] < 0 ? d.d[c->left[v]] : d.pairs[c->left[v]]);
            if (n < size) {
                size = n;
                selected = v;
            }
        }
    if (selected < 0) {
        for (int i = 0; i < c->count; i++)
            if (!strcmp(c->out[i].seq, c->trial.seq))
                return;
        int layer;
        if (!research_validate(c->p, c->s, c->trial.seq, &layer)) {
            c->pruned++;
            return;
        }
        compatibility_measure(&c->trial, c->s);
        c->out[c->count++] = c->trial;
        return;
    }
    int a = c->left[selected], b = c->right[selected], n = b < 0 ? 4 : 6;
    uint8_t allowed = b < 0 ? d.d[a] : d.pairs[a];
    int preferred = -1;
    if (c->preferred) {
        if (b < 0)
            preferred = gl_base(c->preferred[a]);
        else
            for (int z = 0; z < 6; z++)
                if (c->preferred[a] == gl_pairs[z][0] && c->preferred[b] == gl_pairs[z][1])
                    preferred = z;
    }
    int order[6], count = 0;
    if (preferred >= 0)
        order[count++] = preferred;
    int offset = (int)(mix(c->salt + (uint64_t)a) % n);
    for (int k = 0; k < n; k++) {
        int z = (k + offset) % n;
        if (z != preferred)
            order[count++] = z;
    }
    for (int k = 0; k < count && c->count < c->goal && c->nodes < c->budget; k++) {
        int z = order[k];
        if (!(allowed & (1 << z)))
            continue;
        c->trial.seq[a] = b < 0 ? gl_bases[z] : gl_pairs[z][0];
        if (b >= 0)
            c->trial.seq[b] = gl_pairs[z][1];
        repair_visit(c);
        c->trial.seq[a] = 0;
        if (b >= 0)
            c->trial.seq[b] = 0;
    }
}
int research_repair(const Puzzle *p, const Structure *s, const Construction *seed, const char *preferred,
                    const bool mutable[GL_MAX], Pair forbidden, uint64_t salt, uint64_t budget,
                    Construction *out, int cap, uint64_t *nodes, uint64_t *pruned) {
    RepairCsp c = {.p = p,
                   .s = s,
                   .trial = *seed,
                   .out = out,
                   .preferred = preferred,
                   .salt = salt,
                   .budget = budget,
                   .forbidden = forbidden};
    bool active[GL_MAX];
    memcpy(active, mutable, sizeof(active));
    for (int i = 0; i < s->n; i++)
        if (active[i] && s->partner[i] >= 0)
            active[s->partner[i]] = true;
    for (int i = 0; i < s->n; i++)
        if (active[i]) {
            c.trial.seq[i] = 0;
            if (s->partner[i] > i) {
                c.left[c.vars] = i;
                c.right[c.vars++] = s->partner[i];
            } else if (s->partner[i] < 0) {
                c.left[c.vars] = i;
                c.right[c.vars++] = -1;
            }
        }
    c.trial.energy_known = false;
    for (int round = 0; round < cap && c.nodes < budget && !research_stopped; round++) {
        c.goal = c.count + 1;
        c.salt = mix(salt + (uint64_t)round);
        repair_visit(&c);
    }
    *nodes += c.nodes;
    *pruned += c.pruned;
    return c.count;
}
static bool correct(const ResearchCandidate *c, int left) {
    return !!(c->correct[left / 64] & (UINT64_C(1) << (left % 64)));
}
static void mark_node(const Structure *s, int id, bool *active) {
    if (id < 1)
        return;
    const Component *n = &s->nodes[id];
    for (int k = 0; k < n->count; k++)
        active[n->positions[k]] = true;
}
static void mark_seams(const Structure *s, int id, bool *active) {
    if (id < 1)
        return;
    const Component *n = &s->nodes[id];
    for (int k = 0; k < n->interface_count; k++) {
        active[n->interfaces[k].left] = active[n->interfaces[k].right] = true;
    }
}
static int diagnose_node(const Research *r, const ResearchCandidate *c, uint64_t op) {
    int ids[GL_NODES], count = 0;
    for (int id = 1; id < r->s->count; id++) {
        const Component *n = &r->s->nodes[id];
        if (!n->count)
            continue;
        bool bad = false;
        for (int k = 0; k < n->count; k++) {
            int pos = n->positions[k], left = r->s->partner[pos] < pos ? r->s->partner[pos] : pos;
            if (left >= 0 && !correct(c, left))
                bad = true;
            if (r->s->partner[pos] < 0 && c->predicted[pos] != '.')
                bad = true;
        }
        if (bad)
            ids[count++] = id;
    }
    if (!count)
        for (int id = 1; id < r->s->count; id++)
            if (r->s->nodes[id].count)
                ids[count++] = id;
    return count ? ids[op % (uint64_t)count] : 1;
}
int research_recombination_component(const Research *r, uint64_t source, uint64_t operation) {
    if (!r || !r->s || !source || source > (uint64_t)r->count ||
        r->candidates[source - 1].status != 1)
        return -1;
    const ResearchCandidate *c = &r->candidates[source - 1];
    int ids[GL_NODES], count = 0;
    for (int id = 1; id < r->s->count; id++)
        if (r->s->nodes[id].type == STEM &&
            c->stem_correct[id] < r->s->nodes[id].pair_count)
            ids[count++] = id;
    if (!count)
        for (int id = 1; id < r->s->count; id++)
            if (r->s->nodes[id].type == STEM)
                ids[count++] = id;
    return count ? ids[operation % (uint64_t)count] : -1;
}
static void quota_neighbour(const Research *r, const ResearchCandidate *c, int own, bool *active) {
    /* A quota exchange may need a second helix. Preserve correct target pairs
     * unless the explicit structural operation selected them. */
    int best = -1;
    for (int id = 1; id < r->s->count; id++)
        if (id != own && r->s->nodes[id].type == STEM &&
            c->stem_correct[id] < r->s->nodes[id].pair_count) {
            best = id;
            break;
        }
    if (best >= 0) {
        Pair q = r->s->nodes[best].pairs[0];
        active[q.left] = active[q.right] = true;
    }
}
static int transplant(Research *r, const ResearchCandidate *base, const ResearchCandidate *donor, int id,
                      Construction *out, int cap, uint64_t op) {
    Construction seed = {0};
    strcpy(seed.seq, base->seq);
    const Component *n = &r->s->nodes[id];
    for (int k = 0; k < n->count; k++)
        seed.seq[n->positions[k]] = donor->seq[n->positions[k]];
    bool active[GL_MAX] = {0};
    mark_seams(r->s, id, active);
    quota_neighbour(r, base, id, active);
    /* Distant observed competitors must be reconsidered in the recipient. */
    Structure predicted;
    char error[128];
    if (structure_parse(&predicted, base->predicted, error, sizeof(error))) {
        for (int i = 0; i < r->s->n; i++)
            if (predicted.partner[i] > i && predicted.partner[i] != r->s->partner[i] &&
                (r->s->owner[i] == id || r->s->owner[predicted.partner[i]] == id)) {
                active[i] = active[predicted.partner[i]] = true;
            }
        structure_free(&predicted);
    }
    uint64_t budget = r->node_budget / 2;
    if (!budget)
        budget = 1;
    int count = research_repair(r->p, r->s, &seed, seed.seq, active, (Pair){-1, -1}, r->seed ^ op,
                                budget, out, cap, &r->csp_nodes, &r->csp_pruned);
    if (!count) {
        mark_node(r->s, id, active);
        count = research_repair(r->p, r->s, &seed, seed.seq, active, (Pair){-1, -1},
                                r->seed ^ op ^ donor->hash, r->node_budget - budget, out, cap,
                                &r->csp_nodes, &r->csp_pruned);
    }
    if (count) {
        r->recombinations += (uint64_t)count;
        r->reused_contributions++;
    }
    return count;
}
int research_generate(Research *r, int strategy, uint64_t source, uint64_t donor, uint64_t operation,
                      Construction *out, int cap) {
    ResearchCandidate *base = source ? &r->candidates[source - 1] : NULL;
    if (!source) {
        if (strategy == RS_GLB || strategy == RS_PARAMETRIC) {
            int mode = r->library->local_mode;
            r->library->local_mode = strategy == RS_GLB ? 0 : 2;
            Frontier f = {.limit = r->frontier};
            Stats st = {0};
            struct json_object *trace = json_object_new_array();
            assemble(r->p, r->s, r->library, r->frontier, &f, &st, trace);
            r->library->local_mode = mode;
            /* Bootstrap stores the whole bounded frontier; never silently
             * discard all but its first sequence. */
            int count = f.count < cap ? f.count : cap;
            for (int i = 0; i < count; i++)
                out[i] = f.v[i];
            free(f.v);
            json_object_put(trace);
            return count;
        }
        if (strategy == RS_CSP) {
            Construction seed = {0};
            bool active[GL_MAX];
            for (int i = 0; i < GL_MAX; i++)
                active[i] = i < r->s->n;
            return research_repair(r->p, r->s, &seed, NULL, active, (Pair){-1, -1}, r->seed ^ operation,
                                   r->node_budget, out, cap, &r->csp_nodes, &r->csp_pruned);
        }
        return 0;
    }
    int id = strategy == RS_RECOMBINE
                 ? research_recombination_component(r, source, operation)
                 : diagnose_node(r, base, operation);
    const Component *n = &r->s->nodes[id];
    Construction seed = {0};
    strcpy(seed.seq, base->seq);
    if (strategy == RS_RECOMBINE) {
        if (!donor || donor == source)
            return 0;
        ResearchCandidate *d = &r->candidates[donor - 1];
        if (id < 1 || id >= r->s->count || !r->s->nodes[id].pair_count)
            return 0;
        const Component *node = &r->s->nodes[id];
        int gain = 0;
        for (int j = 0; j < node->pair_count; j++) {
            int left = node->pairs[j].left;
            gain += correct(d, left) && !correct(base, left);
        }
        if ((d->component_ok[id / 64] & (UINT64_C(1) << (id % 64))) &&
            !(base->component_ok[id / 64] & (UINT64_C(1) << (id % 64))))
            gain++;
        if (!gain)
            return 0;
        return transplant(r, base, d, id, out, cap, operation);
    }
    if (strategy == RS_GLB || strategy == RS_PARAMETRIC) {
        for (int k = 0; k < n->count; k++)
            seed.seq[n->positions[k]] = 0;
        Stats st = {0};
        if (strategy == RS_PARAMETRIC)
            return component_local_candidates(r->library, n, r->p, r->s, &seed, false, out, cap, &st);
        Template templates[64];
        int count = library_query(r->library, n->type, n->count, templates, 64, &st), made = 0;
        for (int k = 0; k < count && made < cap; k++) {
            int t = (int)((operation / (uint64_t)(r->s->count - 1) + (uint64_t)k) % count);
            if (template_instantiate(&templates[t], n, r->p, r->s, &seed, &out[made], &st))
                made++;
        }
        return made;
    }
    if(strategy==RS_CONFLICT && r->systematic){int n=reverse_candidates(r,base,operation,out,cap);if(n)return n;}
    if (strategy == RS_CONFLICT) {
        Fold fold = {.ok = true, .energy = base->energy};
        strcpy(fold.structure, base->predicted);
        Frontier f = {.limit = 32};
        Stats st = {0};
        struct json_object *trace = json_object_new_array();
        repair_physical_candidates(r->p, r->s, &seed, &fold, NULL,
                                   operation % 2 ? CONFLICT_INFLUENCE : CONFLICT_EXCLUSION, 32, &f, &st,
                                   trace);
        int count = 0;
        int start = (int)((operation / 2) % 32);
        for (int i = 0; i < f.count && count < cap; i++)
            out[count++] = f.v[(start + i) % f.count];
        free(f.v);
        json_object_put(trace);
        return count;
    }
    bool active[GL_MAX] = {0};
    char preferred[GL_MAX + 1];
    strcpy(preferred, seed.seq);
    Pair forbidden = {-1, -1};
    if (strategy == RS_CSP || strategy == RS_DIVERSITY) {
        mark_node(r->s, id, active);
        mark_seams(r->s, id, active);
        quota_neighbour(r, base, id, active);
        if (r->stagnation >= 16 || strategy == RS_DIVERSITY) {
            int second = diagnose_node(r, base, operation + 1);
            mark_node(r->s, second, active);
            mark_seams(r->s, second, active);
        }
        for (int i = 0; i < r->s->n; i++)
            if (active[i])
                preferred[i] = 0;
        return research_repair(r->p, r->s, &seed, NULL, active, forbidden,
                               r->seed ^ base->hash ^ operation, r->node_budget, out, cap, &r->csp_nodes,
                               &r->csp_pruned);
    }
    /* Coordinated pair, stem-window, loop/junction, and distant-conflict moves.
     * Their windows grow on stagnation; correct regions outside stay fixed. */
    int kind = (int)(operation % 4);
    uint64_t variant = operation / 4;
    if (kind == 0 || (kind == 1 && n->type == STEM)) {
        int left = -1, right = -1;
        if (n->type == STEM) {
            int start = (int)(variant % (uint64_t)n->pair_count);
            int length = kind == 0 ? 1 : r->stagnation >= 16 ? n->pair_count : (n->pair_count + 1) / 2;
            for (int k = 0; k < length; k++) {
                Pair q = n->pairs[(start + k) % n->pair_count];
                active[q.left] = active[q.right] = true;
                int z = (int)((variant + k + 1) % 6);
                preferred[q.left] = gl_pairs[z][0];
                preferred[q.right] = gl_pairs[z][1];
            }
        } else {
            for (int i = 0; i < r->s->n; i++)
                if (r->s->partner[i] > i && !correct(base, i)) {
                    left = i;
                    right = r->s->partner[i];
                    break;
                }
            if (left >= 0) {
                active[left] = active[right] = true;
                int z = (int)(variant % 6);
                preferred[left] = gl_pairs[z][0];
                preferred[right] = gl_pairs[z][1];
            } else
                mark_node(r->s, id, active);
        }
    } else if (kind == 2) {
        mark_node(r->s, id, active);
        mark_seams(r->s, id, active);
        for (int k = 0; k < n->count; k++) {
            int pos = n->positions[k];
            if (r->s->partner[pos] < 0)
                preferred[pos] = gl_bases[(gl_base(base->seq[pos]) + 1 + (int)(variant % 3)) % 4];
        }
    } else {
        Structure predicted;
        char error[128];
        if (structure_parse(&predicted, base->predicted, error, sizeof(error))) {
            Pair edges[GL_MAX];
            int count = 0;
            for (int i = 0; i < r->s->n; i++)
                if (predicted.partner[i] > i && predicted.partner[i] != r->s->partner[i])
                    edges[count++] = (Pair){i, predicted.partner[i]};
            if (count) {
                forbidden = edges[variant % (uint64_t)count];
                active[forbidden.left] = active[forbidden.right] = true;
            }
            structure_free(&predicted);
        }
        if (forbidden.left < 0)
            mark_node(r->s, id, active);
    }
    quota_neighbour(r, base, id, active);
    return research_repair(r->p, r->s, &seed, preferred, active, forbidden, r->seed ^ operation,
                           r->node_budget, out, cap, &r->csp_nodes, &r->csp_pruned);
}
