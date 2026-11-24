#include "galantic.h"
#include "research.h"
#ifdef GL_USE_VRNA_SEARCH
#include "vienna_search.h"
#include <ctype.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

static int risk_order(const void *a,const void *b) {
    const Construction *x=a,*y=b;
    if(x->risk_stems!=y->risk_stems) return x->risk_stems-y->risk_stems;
    if(x->risk_pairs!=y->risk_pairs) return x->risk_pairs-y->risk_pairs;
    if(x->mutations!=y->mutations) return x->mutations-y->mutations;
    if(x->energy_known!=y->energy_known) return x->energy_known?-1:1;
    if(x->energy_known) {
        if(x->energy_context!=y->energy_context) return x->energy_context-y->energy_context;
        if(x->energy!=y->energy) return x->energy<y->energy?-1:1;
    }
    return memcmp(x->seq,y->seq,GL_MAX+1);
}
static int conflict_move_order(const void *a,const void *b) {
    const Construction *x=a,*y=b;
    if(x->conflict_influence_cost!=y->conflict_influence_cost)
        return x->conflict_influence_cost<y->conflict_influence_cost?-1:1;
    return risk_order(a,b);
}
static int conflict(const Structure *s,const Fold *f,int *tp,int *missing,int *extra) {
    *tp=*missing=*extra=0;
    if(!f->ok) return GL_MAX+1;
    int partner[GL_MAX];
    if(!structure_partner_map(f->structure,s->n,partner)) return GL_MAX+1;
    int positions=0;
    for(int i=0;i<s->n;i++) {
        positions+=s->partner[i]!=partner[i];
        if(s->partner[i]>i) { if(s->partner[i]==partner[i]) (*tp)++; else (*missing)++; }
        if(partner[i]>i && s->partner[i]!=partner[i]) (*extra)++;
    }
    return positions;
}
static void record_conflicts(const Structure *target,const Fold *fold,uint8_t seen[GL_MAX][GL_MAX],
                             Stats *stats,int *observed,int *recurring) {
    *observed=*recurring=0; if(!fold->ok) return;
    Structure predicted; char error[128]; if(!structure_parse(&predicted,fold->structure,error,sizeof(error))) return;
    for(int i=0;i<target->n;i++) if(predicted.partner[i]>i && target->partner[i]!=predicted.partner[i]) {
        int j=predicted.partner[i]; (*observed)++; stats->graph_conflicts_detected++;
        if(seen[i][j]) { (*recurring)++; stats->graph_conflicts_recurring++; }
        else seen[i][j]=1;
    }
    structure_free(&predicted);
}
static int source_conflicts_eliminated(const Structure *target,const char *source,const Fold *fold) {
    if(!source || !*source || !fold->ok) return 0;
    Structure before,after; char error[128];
    if(!structure_parse(&before,source,error,sizeof(error))) return 0;
    if(!structure_parse(&after,fold->structure,error,sizeof(error))) { structure_free(&before); return 0; }
    int n=0;
    for(int i=0;i<target->n;i++) if(before.partner[i]>i && target->partner[i]!=before.partner[i] &&
                                      after.partner[i]!=before.partner[i]) n++;
    structure_free(&before); structure_free(&after); return n;
}
typedef struct {
    Construction c; Fold f; int distance,tp,missing,extra;
    bool ensemble_known; double target_probability_sum,non_target_probability_max;
    Ensemble ensemble;
} PhysicalCandidate;
static bool physical_better(const PhysicalCandidate *a,const PhysicalCandidate *b) {
    if(a->distance!=b->distance) return a->distance<b->distance;
    if(a->tp!=b->tp) return a->tp>b->tp;
    if(a->extra!=b->extra) return a->extra<b->extra;
    if(a->ensemble_known && b->ensemble_known) {
        if(a->target_probability_sum!=b->target_probability_sum) return a->target_probability_sum>b->target_probability_sum;
        if(a->non_target_probability_max!=b->non_target_probability_max) return a->non_target_probability_max<b->non_target_probability_max;
    }
    if(a->c.risk_pairs!=b->c.risk_pairs) return a->c.risk_pairs<b->c.risk_pairs;
    if(a->c.mutations!=b->c.mutations) return a->c.mutations<b->c.mutations;
    return memcmp(a->c.seq,b->c.seq,GL_MAX+1)<0;
}
static int physical_candidate_order(const void *a,const void *b) {
    const PhysicalCandidate *x=a,*y=b;
    if(physical_better(x,y)) return -1;
    if(physical_better(y,x)) return 1;
    return 0;
}
static void physical_beam_add(PhysicalCandidate *beam,int *count,int cap,const PhysicalCandidate *item) {
    for(int i=0;i<*count;i++) if(!memcmp(beam[i].c.seq,item->c.seq,GL_MAX+1)) return;
    int same_structure=0,worst_same=-1;
    for(int i=0;i<*count;i++) if(!strcmp(beam[i].f.structure,item->f.structure)) {
        same_structure++; if(worst_same<0 || physical_better(&beam[worst_same],&beam[i])) worst_same=i;
    }
    if(same_structure>=2) {
        if(worst_same<0 || !physical_better(item,&beam[worst_same])) return;
        for(int i=worst_same;i+1<*count;i++) beam[i]=beam[i+1];
        (*count)--;
    }
    int at=*count;
    while(at>0 && physical_better(item,&beam[at-1])) at--;
    if(at>=cap) return;
    int end=*count<cap?(*count)++:cap-1;
    for(int i=end;i>at;i--) beam[i]=beam[i-1];
    beam[at]=*item;
}
static bool sequence_seen(const Construction *visited,int count,const char *seq) {
    for(int i=0;i<count;i++) if(!memcmp(visited[i].seq,seq,GL_MAX+1)) return true;
    return false;
}
static struct json_object *ensemble_json(const Ensemble *e,const Fold *mfe) {
    struct json_object *o=json_object_new_object(); gl_json_s(o,"status",e->ok?"AVAILABLE":"UNAVAILABLE_OR_PARSE_FAILED");
    if(e->ok) {
        gl_json_d(o,"ensemble_free_energy_kcal_mol",e->ensemble_energy);
        gl_json_d(o,"mfe_frequency",e->mfe_frequency); gl_json_d(o,"ensemble_diversity",e->diversity);
        gl_json_d(o,"target_pair_probability_sum",e->target_probability_sum);
        gl_json_d(o,"target_pair_probability_mean",e->target_probability_mean);
        gl_json_d(o,"target_pair_probability_min",e->target_probability_min);
        gl_json_i(o,"target_pairs_probability_ge_0_5",(int64_t)e->target_probability_ge_half);
        gl_json_d(o,"non_target_pair_probability_sum",e->non_target_probability_sum);
        gl_json_d(o,"max_non_target_pair_probability",e->max_non_target_probability);
        gl_json_i(o,"max_non_target_pair_left_0based",e->max_non_target_left);
        gl_json_i(o,"max_non_target_pair_right_0based",e->max_non_target_right);
        gl_json_i(o,"target_pair_count",e->target_pair_count);
        gl_json_i(o,"ensemble_mfe_matches_reported_mfe",!strcmp(e->mfe.structure,mfe->structure));
        gl_json_s(o,"probability_source","ViennaRNA dot.ps ubox; values below its probability plotting threshold are omitted and counted as zero");
        struct json_object *pairs=json_object_new_array();
        for(int i=0;i<e->non_target_pair_count;i++) {
            struct json_object *pair=json_object_new_object(); gl_json_i(pair,"left_0based",e->non_target_pairs[i].left);
            gl_json_i(pair,"right_0based",e->non_target_pairs[i].right); gl_json_d(pair,"probability",e->non_target_pairs[i].probability);
            json_object_array_add(pairs,pair);
        }
        json_object_object_add(o,"top_non_target_pairs",pairs);
    }
    return o;
}
static void attach_ensemble(struct json_object *history,const char *seq,const Ensemble *e,const Fold *mfe) {
    for(size_t i=0;i<json_object_array_length(history);i++) {
        struct json_object *entry=json_object_array_get_idx(history,i),*saved=NULL;
        if(json_object_object_get_ex(entry,"sequence",&saved) && !strcmp(json_object_get_string(saved),seq)) {
            json_object_object_add(entry,"ensemble",ensemble_json(e,mfe)); return;
        }
    }
}
static struct json_object *metrics(const Structure *s,const Fold *f) {
    struct json_object *o=json_object_new_object();
    gl_json_s(o,"status",f->ok?"FOLDED":"UNAVAILABLE_FAILED_OR_TIMEOUT");
    if(f->ok) {
        int tp,missing,extra; int d=conflict(s,f,&tp,&missing,&extra);
        gl_json_s(o,"predicted_structure",f->structure); gl_json_d(o,"mfe_kcal_mol",f->energy);
        gl_json_i(o,"correct_pairs",tp); gl_json_i(o,"missing_pairs",missing); gl_json_i(o,"unwanted_pairs",extra);
        gl_json_i(o,"conflicting_positions",d); gl_json_i(o,"exact_match",d==0);
        gl_json_d(o,"pairwise_f1",2*tp+missing+extra?2.0*tp/(2*tp+missing+extra):1);
    }
    return o;
}
static struct json_object *stats_json(const Stats *st) {
    struct json_object *o=json_object_new_object();
#define STAT(x) gl_json_i(o,#x,(int64_t)st->x)
    STAT(domain_bits_removed); STAT(determined); STAT(alternatives); STAT(residual_tests); STAT(residual_rejections);
    STAT(interface_checks); STAT(interface_rejections); STAT(equivalent_instantiations_reused);
    STAT(variants); STAT(combinations); STAT(rejected); STAT(duplicates); STAT(truncated); STAT(queries); STAT(reused);
    STAT(template_states); STAT(template_covered_states); STAT(parametric_calls); STAT(parametric_candidates);
    STAT(parametric_equivalent_skipped); STAT(parametric_novel_candidates);
    STAT(fallback_calls); STAT(fallback_successes); STAT(fallback_candidates);
    STAT(local_csp_nodes); STAT(local_csp_pruned); STAT(local_budget_exhaustions);
    STAT(coverage_gaps); STAT(cache_hits); STAT(cache_misses);
    STAT(energy_calls); STAT(energy_cache_hits); STAT(energy_budget_exhaustions);
    STAT(mutation_flow_tests);
    STAT(pair_flow_tests); STAT(pair_residual_rejections); STAT(pair_options_removed);
    STAT(physical_move_attempts); STAT(physical_moves); STAT(physical_move_rejections);
    STAT(physical_csp_nodes); STAT(physical_csp_solutions); STAT(physical_csp_pruned);
    STAT(graph_edges_built); STAT(graph_conflicts_detected); STAT(graph_conflicts_eliminated);
    STAT(graph_conflicts_recurring); STAT(graph_hypotheses_reverted);
#undef STAT
    gl_json_d(o,"library_access_ms",st->access_ms); gl_json_d(o,"assembly_ms",st->assembly_ms); gl_json_d(o,"validation_ms",st->fold_ms);
    gl_json_d(o,"component_energy_ms",st->energy_ms); gl_json_d(o,"assembly_nonphysical_ms",st->assembly_nonphysical_ms);
    gl_json_d(o,"repair_ms",st->repair_ms);
    gl_json_s(o,"counter_scope","all instantiation attempts including repair; truncated counts actual candidates discarded by a full frontier");
    gl_json_s(o,"approximation",st->truncated?"BOUNDED_FRONTIER_DISCARDED_POTENTIALLY_VALID_ALTERNATIVES":"no frontier truncation; parameterized policy sampling remains incomplete");
    return o;
}
static bool near_target(int pair_errors,int target_pairs) {
    int tolerance=target_pairs/8;
    return pair_errors<=(tolerance>0?tolerance:1);
}
#ifdef GL_USE_VRNA_SEARCH
static void read_gap_start(const char *path,const Puzzle *p,const Structure *s,char seed[GL_MAX+1]) {
    FILE *stream=fopen(path,"r");
    if(!stream) gl_die("nao foi possivel abrir gap-start");
    int length=0;
    int c;
    while((c=fgetc(stream))!=EOF && !isspace(c) && length<p->n)
        seed[length++]=(char)c;
    seed[length]='\0';
    while(c!=EOF && isspace(c)) c=fgetc(stream);
    bool valid=c==EOF && !ferror(stream) && constraints_complete(p,s,seed);
    fclose(stream);
    if(!valid) gl_die("gap-start requer uma sequencia valida para as restricoes do puzzle");
}
#endif
int main(int argc,char **argv) {
    gl_trace_init();
    for(int i=2;i<argc;i++) if(!strcmp(argv[i],"--research") || !strcmp(argv[i],"--systematic") || !strcmp(argv[i],"--systematic-only") || !strcmp(argv[i],"--systematic-enumerate")) return research_main(argc,argv);
    if(argc<2 || !strcmp(argv[1],"--help")) {
        puts("galantic-solve PUZZLE.json --library FILE [--out REPORT] [--candidate-limit N] [--cache-size BYTES] [--max-folds N] [--physical-folds N] [--physical-beam N] [--conflict-mode legacy|exclusion|influence] [--ensemble] [--max-evals N] [--fold-timeout SECONDS] [--no-fold] [--glb-mode legacy|fallback|expanded] [--local-candidates N] [--local-nodes N] [--no-instantiation-cache]");
        puts("Energy-guided finishing: --finish-folds N [--finish-evals N] (fixed-structure energy evaluations followed by unconstrained RNAfold).");
#ifdef GL_USE_VRNA_SEARCH
        puts("RNAlib: --gap-folds N [--gap-seed N] [--gap-start SEQUENCE_FILE] and --motif-folds N.");
#endif
        puts("Research: add --research --research-state FILE [--max-folds N] [--research-rnafold PATH] [--research-seed N] [--research-strategies glb,csp,parametric,mutation,recombination,conflict,diversity] [--research-selection niches|quality] [--research-memory BYTES] [--research-max-state BYTES] [--research-nodes N] [--research-seconds N]");
        puts("Complete local search: --systematic [--systematic-only] [--systematic-enumerate] [--systematic-nodes N] [--systematic-share N] [--systematic-disk-budget BYTES] [--target-evals N]; --fold-timeout 0 allows an interruptible unlimited physical call. Budgets are per execution; resume the same state and evidence directory."); return argc<2?2:0;
    }
    const char *library_path=NULL,*out=NULL; bool nofold=false,ensemble_requested=false;
    int glb_mode=2,local_candidates=8; uint64_t local_nodes=4096; bool no_instantiation_cache=false;
    ConflictMode conflict_mode=CONFLICT_INFLUENCE;
    uint64_t cache=0; int limit=32,maxfolds=64,physicalfolds=0,physicalbeam=4,maxevals=128; double timeout=10;
    int finish_folds=0,finish_evals=128;
#ifdef GL_USE_VRNA_SEARCH
    int gap_folds=0,motif_folds=0;
    uint64_t gap_seed=1;
    const char *gap_start=NULL;
#endif
    for(int i=2;i<argc;i++) {
        if(!strcmp(argv[i],"--no-fold")) { nofold=true; continue; }
        if(!strcmp(argv[i],"--no-instantiation-cache")) { no_instantiation_cache=true; continue; }
        if(!strcmp(argv[i],"--ensemble")) { ensemble_requested=true; continue; }
        if(i+1==argc) gl_die("opcao sem valor");
        const char *key=argv[i],*value=argv[++i];
        if(!strcmp(key,"--library")) library_path=value;
        else if(!strcmp(key,"--out")) out=value;
        else if(!strcmp(key,"--candidate-limit")) { uint64_t n=gl_size(value); if(n<1 || n>4096) gl_die("candidate-limit: 1..4096"); limit=(int)n; }
        else if(!strcmp(key,"--max-folds")) { uint64_t n=gl_size(value); if(n>10000) gl_die("max-folds: 0..10000"); maxfolds=(int)n; }
        else if(!strcmp(key,"--physical-folds")) { uint64_t n=gl_size(value); if(n>10000) gl_die("physical-folds: 0..10000"); physicalfolds=(int)n; }
        else if(!strcmp(key,"--finish-folds")) { uint64_t n=gl_size(value); if(n>10000) gl_die("finish-folds: 0..10000"); finish_folds=(int)n; }
        else if(!strcmp(key,"--finish-evals")) { uint64_t n=gl_size(value); if(n>10000) gl_die("finish-evals: 0..10000"); finish_evals=(int)n; }
#ifdef GL_USE_VRNA_SEARCH
        else if(!strcmp(key,"--gap-folds")) { uint64_t n=gl_size(value); if(n>100000) gl_die("gap-folds: 0..100000"); gap_folds=(int)n; }
        else if(!strcmp(key,"--gap-seed")) gap_seed=gl_size(value);
        else if(!strcmp(key,"--gap-start")) gap_start=value;
        else if(!strcmp(key,"--motif-folds")) { uint64_t n=gl_size(value); if(n>10000000) gl_die("motif-folds: 0..10000000"); motif_folds=(int)n; }
#endif
        else if(!strcmp(key,"--physical-beam")) { uint64_t n=gl_size(value); if(n<1 || n>16) gl_die("physical-beam: 1..16"); physicalbeam=(int)n; }
        else if(!strcmp(key,"--conflict-mode")) {
            if(!strcmp(value,"legacy")) conflict_mode=CONFLICT_LEGACY;
            else if(!strcmp(value,"exclusion")) conflict_mode=CONFLICT_EXCLUSION;
            else if(!strcmp(value,"influence")) conflict_mode=CONFLICT_INFLUENCE;
            else gl_die("conflict-mode: legacy|exclusion|influence");
        }
        else if(!strcmp(key,"--max-evals")) { uint64_t n=gl_size(value); if(n>10000) gl_die("max-evals: 0..10000"); maxevals=(int)n; }
        else if(!strcmp(key,"--fold-timeout")) { uint64_t n=gl_size(value); if(n<1 || n>300) gl_die("fold-timeout: 1..300 segundos"); timeout=(double)n; }
        else if(!strcmp(key,"--glb-mode")) {
            if(!strcmp(value,"legacy")) glb_mode=0;
            else if(!strcmp(value,"fallback")) glb_mode=1;
            else if(!strcmp(value,"expanded")) glb_mode=2;
            else gl_die("glb-mode: legacy|fallback|expanded");
        }
        else if(!strcmp(key,"--local-candidates")) { uint64_t n=gl_size(value); if(n<1 || n>64) gl_die("local-candidates: 1..64"); local_candidates=(int)n; }
        else if(!strcmp(key,"--local-nodes")) { local_nodes=gl_size(value); if(local_nodes<1 || local_nodes>1000000) gl_die("local-nodes: 1..1000000"); }
        else if(!strcmp(key,"--cache-size")) cache=gl_size(value);
        else gl_die("opcao desconhecida");
    }
#ifdef GL_USE_VRNA_SEARCH
    if(gap_start && !gap_folds) gl_die("gap-start requer gap-folds positivo");
#endif
    if(!library_path) gl_die("--library e obrigatorio; montador nunca executa a fabrica");
    double started=gl_now(),parse_start=started; char error[256]; Puzzle p;
    if(!puzzle_load(&p,argv[1],error,sizeof(error))) gl_die(error);
    Structure s; if(!structure_parse(&s,p.target,error,sizeof(error))) gl_die(error);
    double parsing_ms=gl_now()-parse_start;
    Library library; if(!library_open(&library,library_path,cache,error,sizeof(error))) gl_die(error);
    library.local_mode=glb_mode; library.local_candidates=local_candidates; library.local_nodes=local_nodes;
    library.disable_instantiation_cache=no_instantiation_cache;
    double library_open_ms=gl_now()-parse_start-parsing_ms;
    Stats st={0}; Domains domains; memcpy(domains.d,p.domains,(size_t)p.n);
    double propagation_start=gl_now(); bool feasible=constraints_propagate(&p,&s,&domains,&st);
    double propagation_ms=gl_now()-propagation_start;
    GL_TRACE("constraints", "initial_propagation",
        gl_json_i(trace_record,"feasible",feasible);
        gl_json_i(trace_record,"removed_domain_values",(int64_t)st.domain_bits_removed);
        gl_json_d(trace_record,"duration_ms",propagation_ms));
    if(feasible) { memcpy(p.domains,domains.d,(size_t)p.n); memcpy(p.pair_domains,domains.pairs,(size_t)p.n); }
    double setup_start=gl_now(); bool local_energy=thermodynamics_configure(feasible && !nofold?maxevals:0,timeout);
    double setup_ms=gl_now()-setup_start;
    struct json_object *trace=json_object_new_array(),*repairs=json_object_new_array(),*validation=json_object_new_array();
    uint8_t conflict_seen[GL_MAX][GL_MAX]={0};
    Frontier candidates={.limit=limit}; Construction best={0}; Fold best_fold={0};
    bool built=feasible && assemble(&p,&s,&library,limit,&candidates,&st,trace);
    int calls=0,success_calls=0,best_distance=GL_MAX+2,best_pair_errors=GL_MAX+2,eval_calls=0;
    int target_pair_count=0,finish_folds_reallocated=0;
    for(int i=0;i<s.n;i++) target_pair_count+=s.partner[i]>i;
    bool can_finish=finish_evals>=2 && !json_object_array_length(p.unsupported);
    int baseline_fold_calls=0,physical_fold_calls=0,search_ensemble_calls=0; double search_ensemble_ms=0;
    int finish_fold_calls=0,finish_eval_calls=0;
    int final_audit_budget=0;
    bool has_candidate=built;
#ifdef GL_USE_VRNA_SEARCH
    ViennaSearch gap={0};
    ViennaMotif motif={0};
    int gap_audit=0;
    bool gap_selected=false;
    if(!nofold && feasible && !json_object_array_length(p.unsupported) && motif_folds)
        motif=vienna_motif_check(&p,&s,motif_folds);
    if(!nofold && !json_object_array_length(p.unsupported) && gap_folds && !motif.proved)
        final_audit_budget=1;
    char gap_start_sequence[GL_MAX+1]={0};
    if(final_audit_budget && feasible && gap_start) {
        read_gap_start(gap_start,&p,&s,gap_start_sequence);
        if(!built) {
            strcpy(best.seq,gap_start_sequence);
            compatibility_measure(&best,&s);
            for(int i=0;i<p.n;i++) best.mutations+=best.seq[i]!=p.initial[i];
            has_candidate=true;
        }
    }
#endif
    Fold target_energy={0};
    int construction_candidates=built?candidates.count:0;
    char initial_candidate[GL_MAX+1]={0};
    if(built) {
        qsort(candidates.v,(size_t)candidates.count,sizeof(Construction),risk_order); best=candidates.v[0];
        strcpy(initial_candidate,best.seq);
    }
    if(has_candidate) {
        int total_fold_budget=maxfolds+physicalfolds+finish_folds;
        Construction *visited=gl_alloc((size_t)(total_fold_budget+1)*sizeof(Construction));
        while(!nofold && calls<maxfolds+finish_folds && candidates.count &&
              (calls<maxfolds || !can_finish || !near_target(best_pair_errors,target_pair_count))) {
            qsort(candidates.v,(size_t)candidates.count,sizeof(Construction),risk_order);
            Construction current=candidates.v[0];
            memmove(candidates.v,candidates.v+1,(size_t)(--candidates.count)*sizeof(Construction));
            bool seen=false; for(int k=0;k<calls;k++) if(!memcmp(visited[k].seq,current.seq,GL_MAX+1)) { seen=true; break; }
            if(seen) {
                GL_TRACE("construction","discard",
                    gl_json_s(trace_record,"sequence",current.seq);
                    gl_json_s(trace_record,"reason","already_folded"));
                continue;
            }
            if(!constraints_complete(&p,&s,current.seq)) {
                GL_TRACE("construction","discard",
                    gl_json_s(trace_record,"reason","constraints");
                    json_object_object_add(trace_record,"constraints",constraints_json(&p,&s,current.seq,NULL)));
                st.rejected++;
                continue;
            }
            if(calls>=maxfolds) finish_folds_reallocated++;
            visited[calls]=current; calls++;
            double fs=gl_now(); Fold f=thermodynamics_fold(current.seq,false,NULL,timeout); st.fold_ms+=gl_now()-fs;
            gl_trace_fold("construction",current.seq,&p,&s,&f);
            if(f.ok) success_calls++;
            struct json_object *attempt=metrics(&s,&f); gl_json_i(attempt,"call",calls); gl_json_s(attempt,"sequence",current.seq);
            gl_json_i(attempt,"repair_depth",current.repair_depth);
            if(current.repair_depth) { gl_json_i(attempt,"replaced_component",current.repair_component); gl_json_i(attempt,"replacement_template",current.repair_template); }
            gl_json_i(attempt,"risk_pairs",current.risk_pairs); gl_json_i(attempt,"risk_two_pair_runs",current.risk_stems);
            gl_json_i(attempt,"risk_nonadjacent_component_contacts",current.risk_nonadjacent);
            struct json_object *pair_counts=json_object_new_object(); int recounted[PAIR_KINDS];
            target_pair_counts(&s,current.seq,recounted);
            for(int k=0;k<PAIR_KINDS;k++) gl_json_i(pair_counts,gl_pair_names[k],recounted[k]);
            json_object_object_add(attempt,"target_pair_counts",pair_counts);
            json_object_array_add(validation,attempt);
            int tp,missing,extra,d=conflict(&s,&f,&tp,&missing,&extra);
            int observed_conflicts=0,recurring_conflicts=0;
            record_conflicts(&s,&f,conflict_seen,&st,&observed_conflicts,&recurring_conflicts);
            int eliminated=current.physical_source_valid?source_conflicts_eliminated(&s,current.physical_source_structure,&f):0;
            st.graph_conflicts_eliminated+=(uint64_t)eliminated;
            gl_json_i(attempt,"non_target_conflicts_observed",observed_conflicts);
            gl_json_i(attempt,"recurring_conflicts",recurring_conflicts);
            gl_json_i(attempt,"source_conflicts_eliminated",eliminated);
            if(f.ok && d<best_distance) {
                best=current; best_fold=f; best_distance=d; best_pair_errors=missing+extra;
            }
            if(f.ok && !strcmp(f.structure,p.target)) break;
            if(!f.ok) {
                if(f.malformed_output) continue;
                break;
            }
            Frontier replacement={.limit=limit};
            repair_candidates(&p,&s,&library,&current,&f,limit,&replacement,&st,repairs);
            for(int k=0;k<replacement.count;k++) {
                bool tested=false; for(int j=0;j<calls;j++) if(!memcmp(visited[j].seq,replacement.v[k].seq,GL_MAX+1)) { tested=true; break; }
                if(!tested) frontier_add(&candidates,&replacement.v[k],&st);
            }
            free(replacement.v);
        }
        baseline_fold_calls=calls;
        if(!nofold && physicalfolds>0 && best_fold.ok && strcmp(best_fold.structure,p.target)) {
            const int PHYSICAL_BATCH=32;
            PhysicalCandidate beam[16]={0}; int beam_count=1;
            int tp0,miss0,extra0; conflict(&s,&best_fold,&tp0,&miss0,&extra0);
            beam[0]=(PhysicalCandidate){.c=best,.f=best_fold,.distance=miss0+extra0,.tp=tp0,.missing=miss0,.extra=extra0};
            if(ensemble_requested) {
                double es=gl_now(); Ensemble en=thermodynamics_ensemble(best.seq,&s,timeout<60?60:timeout);
                search_ensemble_ms+=gl_now()-es; search_ensemble_calls++;
                    beam[0].ensemble=en; beam[0].ensemble_known=en.ok && conflict_mode!=CONFLICT_EXCLUSION;
                    beam[0].target_probability_sum=en.target_probability_sum;
                beam[0].non_target_probability_max=en.max_non_target_probability;
                attach_ensemble(validation,best.seq,&en,&best_fold);
            }
            int rounds=0,physical_calls=0;
            while(calls<total_fold_budget && physical_calls<physicalfolds && beam_count &&
                  strcmp(best_fold.structure,p.target)) {
                int per_source=limit; if(per_source>512) per_source=512;
                Frontier moves={.limit=per_source*beam_count};
                for(int b=0;b<beam_count;b++) {
                    Frontier local={.limit=per_source};
                    const Ensemble *guidance=beam[b].ensemble_known?&beam[b].ensemble:NULL;
                    repair_physical_candidates(&p,&s,&beam[b].c,&beam[b].f,guidance,
                        conflict_mode,per_source,&local,&st,repairs);
                    for(int k=0;k<local.count;k++) frontier_add(&moves,&local.v[k],&st);
                    free(local.v);
                }
                if(moves.count) qsort(moves.v,(size_t)moves.count,sizeof(Construction),
                    conflict_mode==CONFLICT_LEGACY?risk_order:conflict_move_order);
                PhysicalCandidate next[16]={0}; int next_count=0,round_calls=0;
                for(int k=0;k<moves.count && calls<total_fold_budget && physical_calls<physicalfolds && round_calls<PHYSICAL_BATCH;k++) {
                    Construction current=moves.v[k];
                    if(sequence_seen(visited,calls,current.seq) || !constraints_complete(&p,&s,current.seq)) {
                        GL_TRACE("physical_repair","discard",
                            gl_json_s(trace_record,"sequence",current.seq);
                            gl_json_s(trace_record,"reason",sequence_seen(visited,calls,current.seq) ?
                                      "already_folded" : "constraints");
                            json_object_object_add(trace_record,"constraints",constraints_json(&p,&s,current.seq,NULL)));
                        continue;
                    }
                    visited[calls]=current; calls++; physical_calls++; round_calls++;
                    double fs=gl_now(); Fold f=thermodynamics_fold(current.seq,false,NULL,timeout); st.fold_ms+=gl_now()-fs;
                    gl_trace_fold("physical_repair",current.seq,&p,&s,&f);
                    if(f.ok) success_calls++;
                    struct json_object *attempt=metrics(&s,&f); gl_json_i(attempt,"call",calls);
                    gl_json_i(attempt,"physical_search_call",physical_calls); gl_json_s(attempt,"phase","CONFLICT_DIRECTED_PAIR_REPAIR");
                    gl_json_s(attempt,"sequence",current.seq); gl_json_i(attempt,"repair_depth",current.repair_depth);
                    gl_json_d(attempt,"conflict_influence_cost",current.conflict_influence_cost);
                    int pair_counts[PAIR_KINDS]; target_pair_counts(&s,current.seq,pair_counts);
                    struct json_object *pair_json=json_object_new_object();
                    for(int q=0;q<PAIR_KINDS;q++) gl_json_i(pair_json,gl_pair_names[q],pair_counts[q]);
                    json_object_object_add(attempt,"target_pair_counts",pair_json); json_object_array_add(validation,attempt);
                    int tp,missing,extra,d=conflict(&s,&f,&tp,&missing,&extra);
                    int observed_conflicts=0,recurring_conflicts=0;
                    record_conflicts(&s,&f,conflict_seen,&st,&observed_conflicts,&recurring_conflicts);
                    int eliminated=current.physical_source_valid?source_conflicts_eliminated(&s,current.physical_source_structure,&f):0;
                    st.graph_conflicts_eliminated+=(uint64_t)eliminated;
                    gl_json_i(attempt,"non_target_conflicts_observed",observed_conflicts);
                    gl_json_i(attempt,"recurring_conflicts",recurring_conflicts);
                    gl_json_i(attempt,"source_conflicts_eliminated",eliminated);
                    if(f.ok && d<best_distance) {
                        best=current; best_fold=f; best_distance=d; best_pair_errors=missing+extra;
                    }
                    if(f.ok) {
                        PhysicalCandidate item={.c=current,.f=f,.distance=missing+extra,.tp=tp,.missing=missing,.extra=extra};
                        physical_beam_add(next,&next_count,physicalbeam,&item);
                        if(!strcmp(f.structure,p.target)) break;
                    }
                }
                free(moves.v);
                if(ensemble_requested) for(int i=0;i<next_count;i++) {
                    double es=gl_now(); Ensemble en=thermodynamics_ensemble(next[i].c.seq,&s,timeout<60?60:timeout);
                    search_ensemble_ms+=gl_now()-es; search_ensemble_calls++;
                    next[i].ensemble=en; next[i].ensemble_known=en.ok && conflict_mode!=CONFLICT_EXCLUSION;
                    next[i].target_probability_sum=en.target_probability_sum;
                    next[i].non_target_probability_max=en.max_non_target_probability;
                    attach_ensemble(validation,next[i].c.seq,&en,&next[i].f);
                }
                qsort(next,(size_t)next_count,sizeof(*next),physical_candidate_order);
                beam_count=next_count;
                memcpy(beam,next,(size_t)beam_count*sizeof(*beam)); rounds++;
                if(round_calls==0 || !beam_count) break;
            }
            struct json_object *summary=json_object_new_object();
            physical_fold_calls=physical_calls;
            gl_json_i(summary,"rounds",rounds); gl_json_i(summary,"fold_calls",physical_calls);
            gl_json_i(summary,"beam_width",physicalbeam); gl_json_i(summary,"max_candidates_per_mfe_structure",2);
            gl_json_i(summary,"batch_size",PHYSICAL_BATCH);
            gl_json_i(summary,"final_beam_candidates",beam_count);
            gl_json_i(summary,"ensemble_evaluations",search_ensemble_calls);
            gl_json_d(summary,"ensemble_time_ms",search_ensemble_ms);
            gl_json_d(summary,"ensemble_conflict_pair_probability_threshold",ensemble_requested?0.15:0.0);
            gl_json_s(summary,"selection",ensemble_requested?
                "minimum target-pair symmetric difference; ties prefer more correct pairs, fewer unwanted pairs, higher summed target-pair probability, lower strongest non-target probability, lower sequence risk and mutation count":
                "minimum target-pair symmetric difference; ties prefer more correct pairs, fewer unwanted pairs, lower sequence risk and mutation count");
            json_object_array_add(repairs,summary);
        }
        int finish_budget=finish_folds-finish_folds_reallocated;
        if(!nofold && can_finish && finish_budget && best_fold.ok &&
           near_target(best_pair_errors,target_pair_count) && strcmp(best_fold.structure,p.target)) {
            enum { FINISH_BATCH = 8 };
            Construction *variants=gl_alloc(FINISH_BATCH*sizeof(*variants));
            double start_finish=gl_now();
            while(finish_fold_calls<finish_budget && strcmp(best_fold.structure,p.target)) {
                int cap=finish_budget-finish_fold_calls;
                if(cap>FINISH_BATCH) cap=FINISH_BATCH;
                int count=finishing_candidates(&p,&s,&best,&best_fold,visited,calls,variants,cap,
                                               &finish_eval_calls,finish_evals,timeout);
                int previous=best_distance;
                for(int i=0;i<count;i++) {
                    Construction *trial=&variants[i];
                    visited[calls++]=*trial;
                    finish_fold_calls++;
                    double fs=gl_now();
                    Fold f=thermodynamics_fold(trial->seq,false,NULL,timeout);
                    st.fold_ms+=gl_now()-fs;
                    if(f.ok) success_calls++;
                    gl_trace_fold("finishing",trial->seq,&p,&s,&f);
                    struct json_object *attempt=metrics(&s,&f);
                    gl_json_i(attempt,"call",calls);
                    gl_json_s(attempt,"phase","FIXED_RIVAL_ENERGY_RANK");
                    gl_json_s(attempt,"sequence",trial->seq);
                    gl_json_i(attempt,"repair_depth",trial->repair_depth);
                    json_object_array_add(validation,attempt);
                    int tp,missing,extra;
                    int d=conflict(&s,&f,&tp,&missing,&extra);
                    if(f.ok && d<best_distance) {
                        best=*trial;
                        best_fold=f;
                        best_distance=d;
                        best_pair_errors=missing+extra;
                    }
                    if(!f.ok || !d) break;
                }
                if(best_distance>=previous) break;
            }
            GL_TRACE("finishing","summary",
                gl_json_i(trace_record,"folds",finish_fold_calls);
                gl_json_i(trace_record,"energy_evals",finish_eval_calls);
                gl_json_d(trace_record,"duration_ms",gl_now()-start_finish));
            (void)start_finish;
            free(variants);
        }
#ifdef GL_USE_VRNA_SEARCH
        if(final_audit_budget && (!best_fold.ok || strcmp(best_fold.structure,p.target))) {
            Construction proposed;
            Fold in_process;
            const char *seed=gap_start?gap_start_sequence:best.seq;
            gap=vienna_gap_search(&p,&s,seed,gap_folds,gap_seed,&proposed,&in_process);
            st.fold_ms+=gap.elapsed_ms;
            if(gap.ok && (!best_fold.ok || strcmp(proposed.seq,best.seq))) {
                double fs=gl_now();
                Fold verified=thermodynamics_fold(proposed.seq,false,NULL,timeout);
                st.fold_ms+=gl_now()-fs;
                gap_audit++;
                calls++;
                success_calls+=verified.ok;
                gl_trace_fold("gap_search",proposed.seq,&p,&s,&verified);
                struct json_object *attempt=metrics(&s,&verified);
                gl_json_i(attempt,"call",calls);
                gl_json_s(attempt,"phase","RNALIB_GAP_SEARCH_VALIDATION");
                gl_json_s(attempt,"sequence",proposed.seq);
                gl_json_i(attempt,"native_structure_matches",verified.ok && !strcmp(verified.structure,in_process.structure));
                json_object_array_add(validation,attempt);
                int tp,missing,extra,old_tp,old_missing,old_extra;
                conflict(&s,&verified,&tp,&missing,&extra);
                conflict(&s,&best_fold,&old_tp,&old_missing,&old_extra);
                if(verified.ok && constraints_complete(&p,&s,proposed.seq) &&
                   (!best_fold.ok || !strcmp(verified.structure,p.target) ||
                    tp*(old_missing+old_extra)>old_tp*(missing+extra))) {
                    best=proposed;
                    best_fold=verified;
                    gap_selected=true;
                }
            }
        }
#endif
        free(visited);
        if(best_fold.ok) {
            double fs=gl_now(); target_energy=thermodynamics_fold(best.seq,true,p.target,timeout); st.fold_ms+=gl_now()-fs; eval_calls++;
        }
    }
    Ensemble ensemble={0}; double ensemble_ms=0; int ensemble_calls=0;
    if(ensemble_requested && best_fold.ok) {
        double es=gl_now(); double ensemble_timeout=timeout<60?60:timeout;
        ensemble=thermodynamics_ensemble(best.seq,&s,ensemble_timeout);
        ensemble_ms=gl_now()-es; ensemble_calls=1;
    }
    struct json_object *decomposition=NULL; char engine_version[256]="NOT_PROBED_NO_FOLD_CALLS";
    double final_validation_start=gl_now();
    if(calls) snprintf(engine_version,sizeof(engine_version),"%s",thermodynamics_version());
    if(best_fold.ok && target_energy.ok) decomposition=thermodynamics_decomposition(best.seq,p.target,&s,timeout);
    st.fold_ms+=gl_now()-final_validation_start;
    bool supported=true;
    for(int k=0;k<p.constraint_count;k++) if(p.constraints[k].kind==CT_UNKNOWN) supported=false;
    bool exact=best_fold.ok && !strcmp(best_fold.structure,p.target);
    bool all_features=json_object_array_length(p.unsupported)==0;
    const char *status=!feasible?"INFEASIBLE_PROVEN_BY_PROPAGATION":!has_candidate?(glb_mode==0 && st.coverage_gaps?"LIBRARY_COVERAGE_GAP":"BOUNDED_CONSTRUCTION_EXHAUSTED"):
        nofold?"CONSTRUCTED_NOT_FOLDED":!best_fold.ok?"ENGINE_UNAVAILABLE_FAILED_OR_BUDGET_ZERO":!exact?"STRUCTURAL_CONFLICTS_REMAIN":
        !supported || !all_features?"LOCAL_TARGET_MATCH_WITH_UNSUPPORTED_REQUIREMENTS":"SOLUTION_VIENNARNA_LOCAL";
#ifdef GL_USE_VRNA_SEARCH
    if(motif.proved && !exact) status="INFEASIBLE_PROVEN_BY_RNALIB_MOTIF";
#endif
    GL_TRACE("solver","finish",
        gl_json_s(trace_record,"status",status);
        gl_json_i(trace_record,"folds",calls);
        gl_json_d(trace_record,"assembly_ms",st.assembly_ms);
        gl_json_d(trace_record,"fold_ms",st.fold_ms);
        gl_json_d(trace_record,"repair_ms",st.repair_ms);
        if(best_fold.ok && target_energy.ok)
            gl_json_d(trace_record,"target_minus_mfe_kcal_mol",target_energy.energy-best_fold.energy));
    struct json_object *r=json_object_new_object(); gl_json_s(r,"format","galantic-construction-v1");
    gl_json_s(r,"puzzle_id",p.id); gl_json_s(r,"status",status); gl_json_s(r,"target",p.target);
    gl_json_s(r,"initial_sequence",p.initial); gl_json_s(r,"locks",p.locks);
    gl_json_s(r,"puzzle_type",p.puzzle_type); gl_json_s(r,"objective_type",p.objective_type);
    gl_json_i(r,"soft_constraints_present",p.soft_constraints);
    gl_json_i(r,"tutorial_rscript_ui_only",p.rscript_ui_only);
    if(p.shift_limit) gl_json_i(r,"editor_shift_limit",p.shift_limit);
    gl_json_i(r,"components_identified",s.count-1);
    gl_json_i(r,"components_effectively_assembled",built?s.count-1:0);
    gl_json_s(r,"library_path",library_path); json_object_object_add(r,"library",library_json(&library));
    gl_json_i(r,"complete_viable_candidates_from_assembly",construction_candidates);
    if(built) gl_json_s(r,"initial_assembled_candidate",initial_candidate);
    if(has_candidate) {
        gl_json_s(r,"candidate",best.seq); gl_json_i(r,"canonical_target_pairs_and_supported_constraints_satisfied",constraints_complete(&p,&s,best.seq));
        gl_json_i(r,"mutation_count",best.mutations); struct json_object *counts=json_object_new_object();
        gl_json_i(r,"risk_nonadjacent_component_contacts",best.risk_nonadjacent);
        for(int b=0;b<4;b++) { char name[2]={gl_bases[b],0}; gl_json_i(counts,name,best.counts[b]); }
        json_object_object_add(r,"base_counts",counts);
    }
    else json_object_object_add(r,"candidate",NULL);
    gl_json_i(r,"complete_solution",exact && supported && all_features && constraints_complete(&p,&s,best.seq));
    gl_json_s(r,"complete_solution_scope","local single-target ViennaRNA validation and supported mandatory requirements; Eterna equivalence is separate");
    json_object_object_add(r,"constraints",constraints_json(&p,&s,has_candidate?best.seq:NULL,
                                                              best_fold.ok?best_fold.structure:NULL));
    struct json_object *pair_summary=json_object_new_object(),*pair_domains=json_object_new_array();
    int recounted[PAIR_KINDS],total_pairs=0; target_pair_counts(&s,has_candidate?best.seq:NULL,recounted);
    for(int i=0;i<s.n;i++) if(s.partner[i]>i) {
        total_pairs++; struct json_object *entry=json_object_new_object(),*options=json_object_new_array();
        gl_json_i(entry,"left",i); gl_json_i(entry,"right",s.partner[i]);
        gl_json_i(entry,"options_6bit",domains.pairs[i]);
        for(int k=0;k<6;k++) if(domains.pairs[i]&(1<<k)) json_object_array_add(options,json_object_new_string(gl_pairs[k]));
        json_object_object_add(entry,"options",options); json_object_array_add(pair_domains,entry);
    }
    for(int k=0;k<PAIR_KINDS;k++) {
        struct json_object *entry=json_object_new_object(); gl_json_i(entry,"min",p.pair_min[k]); gl_json_i(entry,"max",p.pair_max[k]);
        if(has_candidate) { gl_json_i(entry,"observed",recounted[k]); gl_json_s(entry,"status",recounted[k]>=p.pair_min[k] && recounted[k]<=p.pair_max[k]?"SATISFIED":"VIOLATED"); }
        else gl_json_s(entry,"status","INDETERMINATE");
        json_object_object_add(pair_summary,gl_pair_names[k],entry);
    }
    gl_json_i(r,"target_pair_total",total_pairs); json_object_object_add(r,"target_pair_constraints",pair_summary);
    json_object_object_add(r,"propagated_target_pair_domains",pair_domains);
    json_object_object_add(r,"unsupported_features",json_object_get(p.unsupported));
    struct json_object *nodes=structure_json(&s,has_candidate?&best:NULL);
    for(int i=0;i<s.count;i++) {
        struct json_object *node=json_object_array_get_idx(nodes,(size_t)i),*incident=json_object_new_array(),*owned=json_object_new_array();
        for(int k=0;k<p.constraint_count;k++) json_object_array_add(incident,json_object_new_int(k));
        for(int k=0;k<s.nodes[i].count;k++) {
            int pos=s.nodes[i].positions[k]; struct json_object *entry=json_object_new_object();
            gl_json_i(entry,"position",pos); gl_json_i(entry,"domain_4bit",domains.d[pos]); gl_json_i(entry,"locked",p.locks[pos]=='x');
            json_object_array_add(owned,entry);
        }
        json_object_object_add(node,"incident_global_constraint_ids",incident); json_object_object_add(node,"position_domains",owned);
    }
    json_object_object_add(r,"components",nodes);
    struct json_object *ds=json_object_new_array();
    for(int i=0;i<p.n;i++) json_object_array_add(ds,json_object_new_int(domains.d[i]));
    json_object_object_add(r,"propagated_domains_4bit",ds);
    json_object_object_add(r,"assembly_trace_postorder",trace); json_object_object_add(r,"repair_trace",repairs);
    json_object_object_add(r,"validation_history",validation); json_object_object_add(r,"instrumentation",stats_json(&st));
    struct json_object *physics=metrics(&s,&best_fold);
    gl_json_s(physics,"engine",engine_version); gl_json_s(physics,"folder_requested",p.folder);
    gl_json_s(physics,"conditions","installed default parameters; 37C; dangles=2; default salt; no model equivalence with Eterna established");
    gl_json_s(physics,"energy_comparison_context","RNAeval and RNAfold receive identical temperature/dangles options; identity of their installed parameter sets is not independently verified");
    gl_json_i(physics,"rnafold_attempts",calls); gl_json_i(physics,"rnafold_successful_calls",success_calls);
    gl_json_i(physics,"rnaeval_attempts",eval_calls); gl_json_i(physics,"fold_budget",maxfolds+physicalfolds+finish_folds+final_audit_budget);
#ifdef GL_USE_VRNA_SEARCH
    if(gap_folds) {
        struct json_object *search=json_object_new_object();
        gl_json_s(search,"version",vienna_search_version());
        gl_json_i(search,"unconstrained_fold_budget",gap_folds);
        gl_json_i(search,"unconstrained_folds",gap.folds);
        gl_json_i(search,"target_energy_evaluations",gap.target_evals);
        gl_json_i(search,"cache_hits",gap.cache_hits);
        gl_json_i(search,"cli_audit_folds",gap_audit);
        gl_json_i(search,"selected",gap_selected);
        gl_json_d(search,"elapsed_ms",gap.elapsed_ms);
        if(gap.ok) {
            gl_json_s(search,"start",gap_start?"SEQUENCE_FILE":"SELECTED_CONSTRUCTION");
            gl_json_d(search,"starting_pairwise_f1",gap.start_f1);
            gl_json_d(search,"starting_gap_kcal_mol",gap.start_gap/100.);
            gl_json_d(search,"lowest_gap_kcal_mol",gap.best_gap/100.);
        }
        json_object_object_add(physics,"rnalib_gap_search",search);
    }
    if(motif_folds) {
        struct json_object *proof=json_object_new_object();
        gl_json_s(proof,"status",motif.proved?"UNSAT_RNALIB_DEFAULTS":motif.failed?"EVALUATION_FAILED":
                  nofold || !feasible || json_object_array_length(p.unsupported)?"SKIPPED":"NO_CERTIFICATE_FOUND");
        gl_json_s(proof,"version",vienna_search_version());
        gl_json_s(proof,"conditions","linked RNAlib defaults; 37C; dangles=2; default salt");
        gl_json_i(proof,"constrained_fold_budget",motif_folds);
        gl_json_i(proof,"constrained_folds",motif.folds);
        gl_json_i(proof,"checked_intervals",motif.checked_regions);
        gl_json_d(proof,"elapsed_ms",motif.elapsed_ms);
        if(motif.proved) {
            char fragment[17]={0};
            memcpy(fragment,p.target+motif.left,(size_t)(motif.right-motif.left+1));
            gl_json_i(proof,"left_1based",motif.left+1);
            gl_json_i(proof,"right_1based",motif.right+1);
            gl_json_s(proof,"target",fragment);
            gl_json_i(proof,"assignments",motif.assignments);
            gl_json_d(proof,"minimum_certified_gap_kcal_mol",motif.min_gap/100.);
            gl_json_s(proof,"minimum_gap_witness_sequence",motif.sequence);
            gl_json_s(proof,"minimum_gap_witness_structure",motif.rival);
        }
        json_object_object_add(physics,"rnalib_motif_check",proof);
    }
#endif
    if(finish_folds) {
        gl_json_i(physics,"finishing_fold_calls",finish_fold_calls);
        gl_json_i(physics,"finishing_rnaeval_calls",finish_eval_calls);
        gl_json_i(physics,"finishing_fold_budget",finish_folds);
        gl_json_i(physics,"finishing_rnaeval_budget",finish_evals);
        gl_json_i(physics,"finishing_folds_reallocated",finish_folds_reallocated);
    }
    gl_json_i(physics,"physical_search_budget",physicalfolds);
    gl_json_s(physics,"conflict_search_mode",conflict_mode==CONFLICT_LEGACY?"LEGACY_V3":
        conflict_mode==CONFLICT_EXCLUSION?"DETERMINISTIC_REVERSIBLE_EXCLUSION":"GRAPH_ENERGY_INFLUENCE");
    gl_json_i(physics,"baseline_search_calls",baseline_fold_calls);
    gl_json_i(physics,"physical_search_calls",physical_fold_calls);
    gl_json_i(physics,"ensemble_requested",ensemble_requested);
    gl_json_i(physics,"ensemble_calls",ensemble_calls); gl_json_d(physics,"ensemble_time_ms",ensemble_ms);
    gl_json_i(physics,"ensemble_search_calls",search_ensemble_calls);
    gl_json_d(physics,"ensemble_search_time_ms",search_ensemble_ms);
    if(ensemble_requested) {
        json_object_object_add(physics,"ensemble",ensemble_json(&ensemble,&best_fold));
    }
    gl_json_i(physics,"component_rnaeval_budget",maxevals); gl_json_i(physics,"component_rnaeval_calls",(int64_t)st.energy_calls);
    gl_json_i(physics,"local_energy_available",local_energy);
    gl_json_i(physics,"rnafold_version_probes",calls?1:0);
    gl_json_i(physics,"rnaeval_version_probes",feasible && !nofold && maxevals>0?1:0);
    if(target_energy.ok) {
        gl_json_d(physics,"target_energy_kcal_mol",target_energy.energy);
        gl_json_d(physics,"target_minus_mfe_kcal_mol",target_energy.energy-best_fold.energy);
    } else gl_json_s(physics,"target_energy","UNKNOWN_RNAEVAL_UNAVAILABLE_OR_NOT_RUN");
    gl_json_s(physics,"incremental_energy","RNAeval closed subtree energy minus external-loop term for STEM; full target for EXTERNAL; open loop interfaces UNKNOWN; budgeted and cached per exact sequence/structure in one physical context");
    if(decomposition) {
        json_object_object_add(physics,"target_energy_decomposition",decomposition);
        gl_json_i(physics,"decomposition_rnaeval_calls",1);
    }
    gl_json_s(physics,"compatibility_risk","canonical non-target contacts and adjacent antiparallel two-pair runs; heuristic, not thermodynamic proof");
    json_object_object_add(r,"physical_validation",physics);
    gl_json_s(r,"glb_runtime_mode",glb_mode==0?"LEGACY":glb_mode==1?"FALLBACK":"EXPANDED");
    gl_json_i(r,"local_candidate_limit",local_candidates); gl_json_i(r,"local_node_budget_per_input",(int64_t)local_nodes);
    gl_json_i(r,"instantiation_cache_enabled",!no_instantiation_cache);
    gl_json_i(r,"candidate_limit",limit); gl_json_s(r,"candidate_order","Pareto sample by composition/risk/mutations/contextual energy; validation order: two-pair risk, contacts, mutations, known energy, sequence; exact sequence deduplication only");
    gl_json_i(r,"repairs_in_selected_candidate",best.repair_depth);
    struct json_object *timing=json_object_new_object();
    gl_json_d(timing,"parse_ms",parsing_ms); gl_json_d(timing,"library_open_verify_ms",library_open_ms);
    gl_json_d(timing,"energy_backend_setup_ms",setup_ms);
    gl_json_d(timing,"initial_propagation_ms",propagation_ms); gl_json_d(timing,"total_ms",gl_now()-started);
    json_object_object_add(r,"timings",timing); gl_json_s(r,"eterna_equivalence","NOT_ESTABLISHED");
    struct rusage peak_usage; getrusage(RUSAGE_SELF,&peak_usage);
    gl_json_i(r,"peak_rss_bytes",(int64_t)peak_usage.ru_maxrss*1024);
    gl_json_s(r,"submission","DISABLED"); gl_output(r,out);
    thermodynamics_configure(0,timeout);
    free(candidates.v); json_object_put(r); json_object_put(p.unsupported); structure_free(&s); library_close(&library);
    return exact && supported && all_features?0:built && nofold?0:1;
}
