#ifndef GALANTIC_H
#define GALANTIC_H
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <json-c/json.h>

#define GL_MAX 2048
#define GL_NODES (2*GL_MAX+2)
#define GL_CONSTRAINTS 128
#define GL_GRAPH_EDGES (2*GL_MAX)
typedef enum { ROOT, UNPAIRED_REGION, STEM, HAIRPIN, BULGE,
               INTERNAL_LOOP, MULTILOOP, EXTERNAL_REGION, GL_TYPES } ComponentType;
extern const char *gl_types[GL_TYPES];
extern const char gl_bases[5];
extern const char *gl_pairs[6];
typedef enum { PAIR_AU, PAIR_GU, PAIR_GC, PAIR_KINDS } PairKind;
extern const char *gl_pair_names[PAIR_KINDS];
typedef struct { int left, right; } Pair;
#ifndef GL_DISABLE_TRACE
void gl_trace_init(void);
bool gl_trace_enabled(void);
void gl_trace_write(const char *stage, const char *event, struct json_object *record);
#define GL_TRACE(stage, event, ...) do { \
    if (gl_trace_enabled()) { \
        struct json_object *trace_record = json_object_new_object(); \
        __VA_ARGS__; \
        gl_trace_write(stage, event, trace_record); \
    } \
} while (0)
#else
#define gl_trace_init() ((void)0)
#define GL_TRACE(...) ((void)0)
#endif
/* Positions owned by nodes are disjoint. Interfaces may refer to positions owned
 * by a neighbour: parent closing pair and child outer pairs, in 5'->3' order. */
typedef struct {
    int id, parent, first_child, next_sibling, lo, hi;
    ComponentType type;
    int positions[GL_MAX], count;
    Pair pairs[GL_MAX/2]; int pair_count;
    Pair interfaces[GL_MAX/2+1]; int interface_count;
} Component;
/* Logical pair seams; continuation follows each strand away from the seam.
 * High-degree junctions expose lossless groups of <=4, never geometric sides. */
#define GL_PORTS 4
typedef enum { PORT_STEM_OUTER, PORT_STEM_INNER, PORT_LOOP_CLOSING, PORT_LOOP_BRANCH } PortRole;
typedef struct {
    Pair pair; int component, neighbour, continuation[2];
    PortRole role; uint8_t domains[2], pair_mask;
} ConnectionPort;
typedef struct {
    int n, count, partner[GL_MAX], owner[GL_MAX], postorder[GL_NODES];
    Component *nodes;
} Structure;
/* Eterna serializes SHAPE,<state> as exact target-pair-map validation. The
 * solver supports only state zero against its single parsed target. */
typedef enum { CT_MIN, CT_MAX, CT_MUT_MIN, CT_MUT_MAX, CT_PAIR_MIN, CT_PAIR_MAX,
               CT_CONSECUTIVE, CT_SHAPE, CT_UNKNOWN } ConstraintKind;
typedef struct { char name[80]; ConstraintKind kind; int base, pair_type, limit; } Constraint;
typedef struct {
    char id[80], folder[80], target[GL_MAX+1], initial[GL_MAX+1], locks[GL_MAX+1];
    char puzzle_type[80], objective_type[80];
    uint8_t domains[GL_MAX]; int n, min[4], max[4], mut_min, mut_max;
    int consecutive_limit[4];
    int shift_limit; char shift_locks[GL_MAX+1];
    bool soft_constraints, rscript_ui_only;
    /* Six oriented options per left target endpoint; zero means unrestricted
     * at puzzle input, never a successful propagated pair domain. */
    uint8_t pair_domains[GL_MAX];
    bool pair_constraints; int pair_min[PAIR_KINDS], pair_max[PAIR_KINDS];
    Constraint constraints[GL_CONSTRAINTS]; int constraint_count;
    struct json_object *unsupported;
} Puzzle;
typedef struct {
    uint64_t interface_checks, interface_rejections, equivalent_instantiations_reused;
    uint64_t domain_bits_removed, determined, alternatives, residual_tests,
             residual_rejections, variants, combinations, rejected, duplicates,
             truncated, queries, reused, coverage_gaps, cache_hits, cache_misses;
    uint64_t template_states, template_covered_states, parametric_calls, parametric_candidates;
    uint64_t parametric_equivalent_skipped, parametric_novel_candidates;
    uint64_t fallback_calls, fallback_successes, fallback_candidates;
    uint64_t local_csp_nodes, local_csp_pruned, local_budget_exhaustions;
    uint64_t energy_calls, energy_cache_hits, energy_budget_exhaustions, mutation_flow_tests;
    uint64_t pair_flow_tests, pair_residual_rejections, pair_options_removed;
    uint64_t physical_move_attempts, physical_moves, physical_move_rejections;
    uint64_t physical_csp_nodes, physical_csp_solutions, physical_csp_pruned;
    uint64_t graph_edges_built, graph_conflicts_detected, graph_conflicts_eliminated;
    uint64_t graph_conflicts_recurring, graph_hypotheses_reverted;
    double access_ms, assembly_ms, fold_ms, energy_ms, assembly_nonphysical_ms, repair_ms;
} Stats;
typedef struct { uint8_t d[GL_MAX], pairs[GL_MAX]; } Domains;
typedef struct {
    char seq[GL_MAX+1]; int counts[4], mutations, risk_pairs, risk_stems, risk_nonadjacent;
    double conflict_influence_cost;
    int pair_counts[PAIR_KINDS];
    uint8_t counts_relevant, pair_counts_relevant;
    bool energy_known; double energy; int energy_context;
    int repair_depth, repair_component; uint32_t repair_template;
    bool physical_source_valid; char physical_source_structure[GL_MAX+1];
    uint16_t reverse_group[5]; uint8_t reverse_group_size;
    uint16_t template_for_node[GL_NODES];
    /* 0: persisted rule, 1: template-free CSP, 2+: runtime family. */
    uint8_t local_family_for_node[GL_NODES];
} Construction;
typedef struct { Construction *v; int count, limit; } Frontier;
/* On disk records are explicitly encoded, never fwrite(struct). */
typedef struct {
    uint8_t type, policy, seed, order, domain, pair_mask, interface_model;
    uint16_t min_len, max_len;
    uint32_t id;
} Template;
typedef struct {
    int fd; const uint8_t *map; size_t size; uint32_t count, start[GL_TYPES], counts[GL_TYPES];
    Template *cache; uint32_t cache_count, cache_limit;
    uint64_t budget;
    /* Runtime options; never serialized into GLB v1. */
    int local_mode, local_candidates; uint64_t local_nodes;
    bool disable_instantiation_cache;
} Library;
typedef struct {
    char structure[GL_MAX+1]; double energy; bool ok;
    bool malformed_output;
} Fold;
#ifndef GL_DISABLE_TRACE
void gl_trace_mutations(struct json_object *record, const char *before, const char *after, int n);
void gl_trace_fold(const char *stage, const char *sequence, const Puzzle *p, const Structure *s,
                   const Fold *fold);
#else
#define gl_trace_fold(...) ((void)0)
#endif
#define GL_TOP_PAIRS 64
typedef struct { int left,right; double probability; } PairProbability;
typedef struct {
    bool ok; Fold mfe; double ensemble_energy, mfe_frequency, diversity;
    double target_probability_sum, target_probability_mean, target_probability_min;
    double target_probability_ge_half, non_target_probability_sum, max_non_target_probability;
    int target_pair_count, max_non_target_left, max_non_target_right;
    PairProbability non_target_pairs[GL_TOP_PAIRS]; int non_target_pair_count;
} Ensemble;
typedef enum { CONFLICT_LEGACY, CONFLICT_EXCLUSION, CONFLICT_INFLUENCE } ConflictMode;
enum { GRAPH_REQUIRED_PAIR=1, GRAPH_MFE_CONFLICT=2, GRAPH_ENSEMBLE_INFLUENCE=4 };
typedef struct { uint8_t domain; int16_t target_partner, structural_component, component; } GraphVertex;
typedef struct { uint16_t left,right; uint8_t sources; bool active,reversible; double confidence; } GraphEdge;
typedef struct {
    int n,edge_count,required_count,conflict_count,ensemble_count,overlap_count,component_count;
    GraphVertex vertices[GL_MAX]; GraphEdge edges[GL_GRAPH_EDGES];
} ConflictGraph;
_Noreturn void gl_die(const char *s);
void *gl_alloc(size_t n);
double gl_now(void);
int gl_base(char c);
int gl_pop(uint8_t d);
bool gl_pair(char a, char b);
int gl_pair_kind(char a,char b);
uint64_t gl_size(const char *s);
void gl_json_s(struct json_object *o,const char *k,const char *v);
void gl_json_i(struct json_object *o,const char *k,int64_t v);
void gl_json_d(struct json_object *o,const char *k,double v);
void gl_output(struct json_object *o,const char *path);
bool structure_parse(Structure *s,const char *ss,char *error,size_t cap);
bool structure_partner_map(const char *ss,int n,int partner[GL_MAX]);
void structure_free(Structure *s);
struct json_object *structure_json(const Structure *s,const Construction *c);
bool puzzle_load(Puzzle *p,const char *path,char *error,size_t cap);
bool constraints_propagate(const Puzzle *p,const Structure *s,Domains *d,Stats *st);
bool counts_feasible(const Puzzle *p,const Domains *d,Stats *st);
bool construction_domains(const Puzzle *p,const Structure *s,const Construction *c,Domains *d,Stats *st);
/* Necessary-only propagation for the complete explorer: no energy/risk or
 * mutation min-cost optimization; target-pair and count flows are relaxations. */
bool constraints_necessary(const Puzzle *p,const Structure *s,const Construction *c,Domains *d,Stats *st);
bool constraints_complete(const Puzzle *p,const Structure *s,const char *seq);
void target_pair_counts(const Structure *s,const char *seq,int counts[PAIR_KINDS]);
struct json_object *constraints_json(const Puzzle *p,const Structure *s,const char *seq,
                                     const char *predicted_structure);

#define GL_HEADER 128u
#define GL_RECORD 16u
bool library_open(Library *l,const char *path,uint64_t cache_bytes,char *error,size_t cap);
void library_close(Library *l);
bool library_record(const Library *l,uint32_t index,Template *t);
int library_query(Library *l,ComponentType type,int length,Template *out,int cap,Stats *st);
bool template_valid(const Template *t);
bool library_write(const char *path,const Template *v,uint32_t count,uint64_t budget,char *error,size_t cap);
struct json_object *library_json(const Library *l);
bool template_instantiate(const Template *t,const Component *node,const Puzzle *p,
                          const Structure *s,const Construction *in,Construction *out,Stats *st);
int component_ports(const Structure *s,const Puzzle *p,const Construction *c,int id,
                    int group,ConnectionPort out[GL_PORTS]);
bool ports_compatible(const Structure *s,const ConnectionPort *a,const ConnectionPort *b);
bool component_connections(const Structure *s,const Puzzle *p,const Construction *c,int id,Stats *st);
bool templates_equivalent_in_domains(const Template *a,const Template *b,const Component *n,const Puzzle *p);
bool templates_equivalent(const Template *a,const Template *b,const Component *n);
/* Raw ordered proposals: caller replays each through its existing frontier. */
int component_local_candidates(const Library *l,const Component *node,const Puzzle *p,
                               const Structure *s,const Construction *in,bool fallback,
                               Construction *out,int cap,Stats *st);
void compatibility_measure(Construction *c,const Structure *s);
void frontier_add(Frontier *f,const Construction *c,Stats *st);
bool assemble(const Puzzle *p,const Structure *s,Library *l,int limit,Frontier *result,Stats *st,
              struct json_object *trace);
Fold thermodynamics_fold(const char *seq,bool eval,const char *target,double timeout);
int finishing_candidates(const Puzzle *p, const Structure *target, const Construction *source,
                         const Fold *fold, const Construction *visited, int visits,
                         Construction *out, int cap, int *energy_calls, int energy_budget,
                         double timeout);
Ensemble thermodynamics_ensemble(const char *seq,const Structure *s,double timeout);
const char *thermodynamics_version(void);
bool thermodynamics_configure(int budget,double timeout);
void thermodynamics_component(Construction *c,const Component *node,const Structure *s,Stats *st);
struct json_object *thermodynamics_decomposition(const char *seq,const char *target,const Structure *s,double timeout);
bool repair_candidates(const Puzzle *p,const Structure *s,Library *l,const Construction *current,
                       const Fold *fold,int limit,Frontier *out,Stats *st,struct json_object *trace);
bool repair_physical_candidates(const Puzzle *p,const Structure *s,const Construction *current,
                                const Fold *fold,const Ensemble *ensemble,ConflictMode mode,int limit,Frontier *out,Stats *st,
                                struct json_object *trace);
bool conflict_graph_build(const Puzzle *p,const Structure *s,const Structure *predicted,
                          const Ensemble *ensemble,ConflictMode mode,ConflictGraph *graph);
#endif
