#ifndef GALANTIC_SYSTEMATIC_H
#define GALANTIC_SYSTEMATIC_H
#include "research.h"
/* 1,260 decimal digits cover 4^2048 (about 1,234 digits). */
#define SEARCH_LIMBS 140
typedef struct {
    uint32_t limb[SEARCH_LIMBS];
} SearchCount;
typedef struct {
    int var, next, count;
    uint8_t order[6];
    bool initialized;
} SearchFrame;
typedef struct Systematic {
    int vars, left[GL_MAX], right[GL_MAX], depth;
    uint8_t allowed[GL_MAX];
    SearchFrame frames[GL_MAX + 1];
    char seq[GL_MAX + 1];
    bool pending, exhausted, solution, enumerate_all, only, unlimited_timeout, accelerators_paused;
    SearchCount total, closed, pruned_mass, leaves, nodes, pruned_nodes;
    uint64_t node_budget, run_nodes, share, ticks, disk_budget, disk_written, fold_budget, run_folds;
    uint64_t folds, cache_hits, failures, evidence_writes, energy_calls, peak_rss_bytes;
    uint64_t run_systematic_folds;
    double fold_cpu_ms;
    int target_evals, run_target_evals;
    bool best_known;
    ResearchCandidate best;
    char *evidence_dir;
    char energy_context[17];
} Systematic;
void search_count_string(const SearchCount *n, char out[SEARCH_LIMBS * 9 + 1]);
bool search_count_equal(const SearchCount *a, const SearchCount *b);
bool systematic_init(Systematic *b, const Puzzle *p, const Structure *s);
/* 1=one admissible leaf, 0=budget/signal, -1=exhausted. Cursor does not move
 * past a leaf until its deterministic physical result is durably known. */
int systematic_next(Systematic *b, const Puzzle *p, const Structure *s, const ResearchCandidate *hint);
void systematic_commit(Systematic *b, bool exact);
bool systematic_invariant(const Systematic *b);
struct json_object *systematic_json(const Research *r);
bool systematic_load(Research *r, struct json_object *o, char *error, size_t cap);
/* Cache is sequence-addressed, scoped to a full physical/model context. */
bool evidence_open(Research *r, char *error, size_t cap);
int evidence_lookup(const Research *r, const char *seq, ResearchCandidate *result, char *error,
                    size_t cap);
bool evidence_store(Research *r, const ResearchCandidate *c, char *error, size_t cap);
int systematic_step(Research *r, char *error, size_t cap);
const ResearchCandidate *research_best(const Research *r);
const char *research_solver_status(const Research *r, bool feasible);
int reverse_candidates(Research *r, const ResearchCandidate *source, uint64_t operation,
                       Construction *out, int cap);
int reverse_group_select(const Research *r, const ResearchCandidate *source, uint64_t operation,
                         int ids[5]);
int reverse_group_count(const Research *r, const ResearchCandidate *source);
void reverse_configure(Research *r);
void reverse_energy(Research *r, ResearchCandidate *c);
#endif
