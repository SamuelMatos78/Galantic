#ifndef GALANTIC_RESEARCH_H
#define GALANTIC_RESEARCH_H
#include "galantic.h"
#include <signal.h>
#define RESEARCH_STRATEGIES 7
#define RESEARCH_BITS ((GL_MAX + 63) / 64)
#define RESEARCH_NODE_BITS ((GL_NODES + 63) / 64)
typedef enum {
    RS_GLB,
    RS_CSP,
    RS_PARAMETRIC,
    RS_MUTATE,
    RS_RECOMBINE,
    RS_CONFLICT,
    RS_DIVERSITY
} ResearchStrategy;
extern const char *research_names[RESEARCH_STRATEGIES];
typedef struct {
    uint64_t id, hash, parent, donor, generation, operation;
    char seq[GL_MAX + 1], predicted[GL_MAX + 1];
    uint8_t attempt_results[2];
    int strategy, evaluation_strategy, attempts, status, tp, fp, fn, complete_stems, partial_stems,
        absent_stems, components, removed;
    int risk_stems, risk_pairs, mutations;
    uint8_t origins_mask;
    uint64_t discoveries;
    double f1, energy;
    unsigned engines;
    uint64_t systematic_evaluations;
    uint16_t reverse_group[5];
    uint8_t reverse_group_size;
    char target_energy_context[17];
    bool target_energy_known;
    double target_energy, competitor_energy, energy_gap;
    uint64_t correct[RESEARCH_BITS], component_ok[RESEARCH_NODE_BITS];
    uint16_t stem_correct[GL_NODES];
    uint64_t uses;
    int last_error; /* 0 pending, 1 evaluated, 2 failed, 3 in flight */
    uint64_t used_operations[RESEARCH_STRATEGIES];
} ResearchCandidate;
typedef struct {
    uint64_t source, donor, operation, generation;
    int strategy;
} ResearchJob;
typedef struct {
    uint64_t jobs, proposed, accepted, folds, failures, progress, cursor, empty_jobs;
    uint64_t duplicate_proposals, invalid_proposals, capacity_rejections;
    uint64_t peak_rss_bytes;
    uint8_t telemetry_version;
    double reward, cpu_ms, fold_cpu_ms;
} ResearchArm;
typedef struct {
    uint64_t generation, folds, best, candidate;
    double f1;
    int stems, components;
    int strategy;
    bool improvement;
} ResearchHistory;
typedef struct {
    const Puzzle *p;
    const Structure *s;
    Library *library;
    ResearchCandidate *candidates;
    int count, capacity;
    ResearchJob *jobs;
    int job_count, job_capacity;
    ResearchHistory *history;
    int history_count, history_capacity;
    ResearchArm arms[RESEARCH_STRATEGIES];
    uint64_t seed, rng, generation, since_generation, empty_rounds, folds, successful, duplicates,
        invalid, stagnation, switches, checkpoints;
    uint64_t csp_nodes, csp_pruned, recombinations, reused_contributions;
    int best, enabled, selection, packet, frontier, credit;
    bool resource_full;
    uint64_t memory_limit, state_limit, node_budget;
    double deadline, timeout;
    char *context;
    char context_hash[17];
    const char *state_path;
    int lock_fd;
    double started;
    struct Systematic *systematic;
} Research;
uint64_t research_hash(const void *data, size_t n);
bool research_candidate_better(const ResearchCandidate *a, const ResearchCandidate *b);
bool research_pending_before(const ResearchCandidate *a, const ResearchCandidate *b);
int research_conflict_source(const Research *r, uint64_t cursor);
int research_recombination_source(const Research *r, uint64_t cursor);
int research_recombination_component(const Research *r, uint64_t source, uint64_t operation);
int research_batch_cap(const Research *r, int strategy, uint64_t source);
void research_measure(const Puzzle *p, const Structure *s, ResearchCandidate *c);
bool research_result(Research *r, int index, const Fold *fold, bool systematic, bool cached);
void research_hex(uint64_t hash, char out[17]);
bool research_validate(const Puzzle *p, const Structure *s, const char *seq, int *layer);
bool research_diagnose(const Structure *s, ResearchCandidate *c, const Fold *fold);
int research_pair_distance(const ResearchCandidate *a, const ResearchCandidate *b, int n);
struct json_object *research_candidate_json(const Research *r, const ResearchCandidate *c);
bool research_checkpoint(Research *r, char *error, size_t cap);
bool research_load(Research *r, char *error, size_t cap);
char *research_context(const Puzzle *p, const Library *l, const char *tag);
int research_admit(Research *r, const char *seq, int strategy, uint64_t parent, uint64_t donor);
int research_generate(Research *r, int strategy, uint64_t source, uint64_t donor, uint64_t operation,
                      Construction *out, int cap);
int research_repair(const Puzzle *p, const Structure *s, const Construction *seed, const char *preferred,
                    const bool mutable[GL_MAX], Pair forbidden, uint64_t salt, uint64_t budget,
                    Construction *out, int cap, uint64_t *nodes, uint64_t *pruned);
struct json_object *research_populations_json(const Research *r);
int research_main(int argc, char **argv);
extern volatile sig_atomic_t research_stopped;
#endif
