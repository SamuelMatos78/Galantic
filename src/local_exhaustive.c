#define _POSIX_C_SOURCE 200809L
#include "galantic.h"
#include "research.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef LOCAL_USE_VRNA_API
#include <ViennaRNA/fold_compound.h>
#include <ViennaRNA/model.h>
#include <ViennaRNA/mfe/global.h>
#include <ViennaRNA/eval/structures.h>
#endif

#define LOCAL_PAIRS 10
#define LOCAL_SPACE UINT64_C(1048576)
#define LOCAL_BATCH_MAX 256
#define SEED_SLOTS 65536

typedef struct { int left, right; } MissingPair;
typedef struct {
    bool used, target_known;
    uint64_t hash;
    char seq[GL_MAX+1], structure[GL_MAX+1];
    double mfe, target;
} SeedEntry;
typedef struct {
    uint64_t cursor;
    char seq[GL_MAX+1];
    Fold mfe, target;
    int state, tp, fp, fn;
    bool constraints_ok, exact, reused;
    bool invalid_diagnostic;
    uint32_t rnafold_attempts, rnaeval_attempts;
    double f1, gap;
} Task;
typedef struct { uint32_t cursor; Task task; } Pending;
typedef struct {
    MissingPair pairs[LOCAL_PAIRS];
    Puzzle puzzle;
    Structure target;
    SeedEntry *seeds;
    uint8_t *statuses;
    uint8_t *exact_kind;
    uint8_t *reused_flags, *fresh_mfe;
    uint32_t *fold_attempts;
    int32_t *pending_index;
    Pending *pending;
    size_t pending_count, pending_cap;
    Task best_f1, best_gap;
    bool have_best_f1, have_best_gap;
    uint64_t cursor, generated, filtered, reused, evaluated, pending_mfe,
        pending_target, exact_valid, exact_invalid, physical_calls, invalid_evaluated;
    uint64_t seed_hash;
    const char *out_dir, *journal_path, *state_path, *valid_path, *invalid_path;
    int jobs;
    unsigned memory_mib, checkpoint_every;
    double timeout;
    bool evaluate_invalid_constraints;
} Search;

enum { J_FILTERED=1, J_REUSED=2, J_EVALUATED=3, J_PENDING_MFE=4, J_PENDING_TARGET=5,
       J_EVALUATED_INVALID=6, J_REUSED_INVALID=7 };

static volatile sig_atomic_t interrupted;
static void on_signal(int sig) { (void)sig; interrupted=1; research_stopped=1; }
static const char *evaluation_engine(void) {
#ifdef LOCAL_USE_VRNA_API
    return "ViennaRNA 2.8.0 RNAlib C API; 37C; dangles=2";
#else
    return "RNAfold/RNAeval CLI; ViennaRNA defaults; 37C; dangles=2";
#endif
}
#ifdef LOCAL_USE_VRNA_API
static vrna_fold_compound_t *api_compound(const char *seq,unsigned options) {
    vrna_md_t md; vrna_md_set_default(&md); md.temperature=37.; md.dangles=2;
    return vrna_fold_compound(seq,&md,options);
}
static bool api_fold_and_eval(const char *seq,const char *target,Fold *mfe,Fold *target_energy) {
    vrna_fold_compound_t *fc=api_compound(seq,VRNA_OPTION_MFE);
    if(!fc) return false;
    float e=vrna_mfe(fc,mfe->structure);
    mfe->structure[strlen(seq)]=0; mfe->energy=e; mfe->ok=isfinite(e);
    float te=vrna_eval_structure(fc,target);
    target_energy->energy=te; target_energy->ok=isfinite(te);
    if(target_energy->ok) strcpy(target_energy->structure,target);
    vrna_fold_compound_free(fc);
    return mfe->ok;
}
static bool api_eval_target(const char *seq,const char *target,Fold *target_energy) {
    vrna_fold_compound_t *fc=api_compound(seq,VRNA_OPTION_EVAL_ONLY);
    if(!fc) return false;
    float e=vrna_eval_structure(fc,target);
    target_energy->energy=e; target_energy->ok=isfinite(e);
    if(target_energy->ok) strcpy(target_energy->structure,target);
    vrna_fold_compound_free(fc); return target_energy->ok;
}
#endif
static struct json_object *field(struct json_object *o,const char *name) {
    struct json_object *v=NULL;
    if(o && json_object_is_type(o,json_type_object)) json_object_object_get_ex(o,name,&v);
    return v;
}
static const char *jstr(struct json_object *o,const char *name) {
    struct json_object *v=field(o,name);
    return v && json_object_is_type(v,json_type_string)?json_object_get_string(v):NULL;
}
static double jdouble(struct json_object *o,const char *name,double fallback) {
    struct json_object *v=field(o,name);
    return v && (json_object_is_type(v,json_type_double)||json_object_is_type(v,json_type_int))?
        json_object_get_double(v):fallback;
}
static bool jbool(struct json_object *o,const char *name) {
    struct json_object *v=field(o,name); return v&&json_object_get_boolean(v);
}
static uint64_t juint(struct json_object *o,const char *name,uint64_t fallback) {
    struct json_object *v=field(o,name);
    return v && json_object_is_type(v,json_type_int)?(uint64_t)json_object_get_int64(v):fallback;
}
static uint64_t hash_bytes(const void *data,size_t n) {
    const unsigned char *p=data; uint64_t h=UINT64_C(14695981039346656037);
    for(size_t i=0;i<n;i++) { h^=p[i]; h*=UINT64_C(1099511628211); }
    return h?h:1;
}
static uint64_t hash_seq(const char *s) { return hash_bytes(s,strlen(s)); }
static void hash_file_hex(const char *path,char out[17]) {
    FILE *f=fopen(path,"rb"); uint64_t h=UINT64_C(14695981039346656037);
    if(f) { unsigned char b[8192]; size_t n;
        while((n=fread(b,1,sizeof(b),f))>0)
            for(size_t i=0;i<n;i++) { h^=b[i]; h*=UINT64_C(1099511628211); }
        fclose(f);
    }
    snprintf(out,17,"%016llx",(unsigned long long)h);
}
static bool pair_map(const char *ss,int n,int partner[GL_MAX]) {
    int stack[GL_MAX],top=0;
    if(!ss || strlen(ss)!=(size_t)n) return false;
    for(int i=0;i<n;i++) partner[i]=-1;
    for(int i=0;i<n;i++) {
        if(ss[i]=='(') stack[top++]=i;
        else if(ss[i]==')') { if(!top) return false; int j=stack[--top]; partner[i]=j; partner[j]=i; }
        else if(ss[i]!='.') return false;
    }
    return top==0;
}
static bool file_read_all(const char *path,char **out,size_t *len) {
    FILE *f=fopen(path,"rb"); if(!f) return false;
    if(fseek(f,0,SEEK_END)) { fclose(f); return false; }
    long n=ftell(f); if(n<0 || fseek(f,0,SEEK_SET)) { fclose(f); return false; }
    char *p=malloc((size_t)n+1); if(!p) { fclose(f); return false; }
    size_t got=fread(p,1,(size_t)n,f); fclose(f);
    if(got!=(size_t)n) { free(p); return false; }
    p[got]=0; *out=p; if(len) *len=got; return true;
}
static void set_path(char *dst,size_t cap,const char *dir,const char *name) {
    snprintf(dst,cap,"%s/%s",dir,name);
}
static void usage(FILE *f) {
    fprintf(f,"Uso: galantic-local-exhaustive --puzzle ARQ --seed-sequence ARQ --seed-validation ARQ\n"
              "       --seed-state ARQ [--seed-state ARQ ...] --out-dir DIR\n"
              "       [--jobs N] [--memory-mib N] [--checkpoint-every N]\n"
              "       [--max-candidates N] [--fold-timeout SEGUNDOS]\n"
              "       [--evaluate-constraint-violations]\n");
}
static bool json_write_line(FILE *f,struct json_object *o) {
    const char *s=json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN);
    return s && fprintf(f,"%s\n",s)>=0;
}
static void seed_add(Search *s,const char *seq,const char *structure,double mfe,
                     bool target_known,double target) {
    if(!seq||!structure || strlen(seq)!=(size_t)s->puzzle.n ||
       strlen(structure)!=(size_t)s->puzzle.n || !isfinite(mfe)) return;
    for(int i=0;i<s->puzzle.n;i++) {
        bool mutable=false; for(int k=0;k<LOCAL_PAIRS;k++)
            if(i==s->pairs[k].left || i==s->pairs[k].right) { mutable=true; break; }
        if(!mutable && seq[i]!=s->best_f1.seq[i] && s->best_f1.seq[0]) return;
    }
    uint64_t h=hash_seq(seq); size_t slot=(size_t)h&(SEED_SLOTS-1);
    for(size_t n=0;n<SEED_SLOTS;n++,slot=(slot+1)&(SEED_SLOTS-1)) {
        SeedEntry *e=&s->seeds[slot];
        if(!e->used) {
            e->used=true; e->hash=h; e->mfe=mfe; e->target=target;
            e->target_known=target_known; strcpy(e->seq,seq); strcpy(e->structure,structure); return;
        }
        if(e->hash==h && !strcmp(e->seq,seq)) {
            if(target_known) { e->target=target; e->target_known=true; }
            return;
        }
    }
    fprintf(stderr,"Tabela de sementes cheia; aumente SEED_SLOTS.\n"); exit(2);
}
static SeedEntry *seed_find(Search *s,const char *seq) {
    uint64_t h=hash_seq(seq); size_t slot=(size_t)h&(SEED_SLOTS-1);
    for(size_t n=0;n<SEED_SLOTS;n++,slot=(slot+1)&(SEED_SLOTS-1)) {
        SeedEntry *e=&s->seeds[slot]; if(!e->used) return NULL;
        if(e->hash==h && !strcmp(e->seq,seq)) return e;
    }
    return NULL;
}
static bool compatible_state_context(struct json_object *payload,const Puzzle *p) {
    const char *context=jstr(payload,"context"); if(!context) return false;
    struct json_object *o=json_tokener_parse(context); if(!o) return false;
    const char *sem=jstr(o,"semantics"),*target=jstr(o,"target"),*ver=jstr(o,"rnafold_version");
    const char *bin=getenv("RNAFOLD_BIN"); if(!bin||!*bin) bin="RNAfold";
    const char *srcbin=jstr(o,"rnafold_bin"),*src_hash=jstr(o,"engine_executable_fnv1a64");
    char live_hash[17]; hash_file_hex(bin,live_hash);
    bool ok=sem && !strcmp(sem,"research-mfe-v1;37C;dangles=2;installed-defaults") &&
        target && !strcmp(target,p->target) && ver && !strcmp(ver,thermodynamics_version()) &&
        srcbin && !strcmp(srcbin,bin) && src_hash && !strcmp(src_hash,live_hash);
    json_object_put(o); return ok;
}
static void load_seed_state(Search *s,const char *path) {
    struct json_object *root=json_object_from_file(path),*payload=field(root,"payload"),*cand=field(payload,"candidates");
    if(!root||!payload||!json_object_is_type(cand,json_type_array)||!compatible_state_context(payload,&s->puzzle)) {
        fprintf(stderr,"Ignorando checkpoint de contexto diferente/ilegível: %s\n",path);
        if(root) json_object_put(root);
        return;
    }
    size_t n=json_object_array_length(cand),added=0;
    for(size_t i=0;i<n;i++) {
        struct json_object *c=json_object_array_get_idx(cand,i);
        const char *state=jstr(c,"state"),*seq=jstr(c,"sequence"),*ss=jstr(c,"predicted_structure");
        if(!state||strcmp(state,"EVALUATED")||!seq||!ss) continue;
        double e=jdouble(c,"energy_kcal_mol",NAN); if(!isfinite(e)) continue;
        seed_add(s,seq,ss,e,false,0); added++;
    }
    fprintf(stderr,"Cache importado de %s: %zu candidatos avaliados compatíveis.\n",path,added);
    json_object_put(root);
}
static void make_sequence(const Search *s,uint64_t cursor,char out[GL_MAX+1]) {
    static const char *const options[]={"AU","UA","GU","UG"};
    strcpy(out,s->best_f1.seq);
    for(int k=0;k<LOCAL_PAIRS;k++) {
        int digit=(int)(cursor&3); cursor>>=2;
        out[s->pairs[k].left]=options[digit][0]; out[s->pairs[k].right]=options[digit][1];
    }
}
static void measure_task(Search *s,Task *t) {
    int a[GL_MAX],b[GL_MAX];
    t->tp=t->fp=t->fn=0; t->f1=0; t->exact=false;
    if(!pair_map(t->mfe.structure,s->puzzle.n,a)||!pair_map(s->puzzle.target,s->puzzle.n,b)) return;
    int target_pairs=0,mfe_pairs=0;
    for(int i=0;i<s->puzzle.n;i++) {
        if(b[i]>i) target_pairs++;
        if(a[i]>i) mfe_pairs++;
        if(b[i]>i && a[i]==b[i]) t->tp++;
    }
    t->fp=mfe_pairs-t->tp; t->fn=target_pairs-t->tp;
    double denom=2.0*t->tp+t->fp+t->fn; t->f1=denom?2.0*t->tp/denom:0;
    t->exact=!strcmp(t->mfe.structure,s->puzzle.target);
    if(t->target.ok) t->gap=t->target.energy-t->mfe.energy;
}
static void process_task(Search *s,Task *t) {
    if(t->state==J_PENDING_TARGET && t->mfe.ok) {
        t->rnaeval_attempts++;
#ifdef LOCAL_USE_VRNA_API
        api_eval_target(t->seq,s->puzzle.target,&t->target);
#else
        t->target=thermodynamics_fold(t->seq,true,s->puzzle.target,s->timeout);
#endif
        if(!t->target.ok) { t->state=J_PENDING_TARGET; measure_task(s,t); return; }
        t->state=t->constraints_ok?J_EVALUATED:J_EVALUATED_INVALID; measure_task(s,t); return;
    }
    t->constraints_ok=constraints_complete(&s->puzzle,&s->target,t->seq);
    if(!t->constraints_ok&&!s->evaluate_invalid_constraints) { t->state=J_FILTERED; return; }
    t->invalid_diagnostic=!t->constraints_ok;
    if(t->state!=J_PENDING_MFE) {
        SeedEntry *e=seed_find(s,t->seq);
        if(e) {
            strcpy(t->mfe.structure,e->structure); t->mfe.energy=e->mfe; t->mfe.ok=true;
            t->reused=true;
            if(e->target_known) { t->target.ok=true; t->target.energy=e->target; strcpy(t->target.structure,s->puzzle.target); }
        }
    }
    if(!t->mfe.ok) {
        t->rnafold_attempts++;
#ifdef LOCAL_USE_VRNA_API
        t->rnaeval_attempts++;
        api_fold_and_eval(t->seq,s->puzzle.target,&t->mfe,&t->target);
#else
        t->mfe=thermodynamics_fold(t->seq,false,NULL,s->timeout);
#endif
    }
    if(!t->mfe.ok) { t->state=J_PENDING_MFE; return; }
    if(!t->target.ok) {
        t->rnaeval_attempts++;
#ifdef LOCAL_USE_VRNA_API
        api_eval_target(t->seq,s->puzzle.target,&t->target);
#else
        t->target=thermodynamics_fold(t->seq,true,s->puzzle.target,s->timeout);
#endif
    }
    measure_task(s,t);
    if(!t->target.ok) t->state=J_PENDING_TARGET;
    else if(t->invalid_diagnostic) t->state=t->reused?J_REUSED_INVALID:J_EVALUATED_INVALID;
    else t->state=t->reused?J_REUSED:J_EVALUATED;
}
typedef struct {
    Search *search; Task *tasks; size_t count; atomic_size_t next;
} WorkQueue;
static void *worker(void *arg) {
    WorkQueue *q=arg;
    for(;;) {
        size_t i=atomic_fetch_add_explicit(&q->next,1,memory_order_relaxed);
        if(i>=q->count) break;
        process_task(q->search,&q->tasks[i]);
    }
    return NULL;
}
static const char *status_name(int state) {
    switch(state) {
        case J_FILTERED:return "filtered_constraints";
        case J_REUSED:return "reused_prior_fold";
        case J_EVALUATED:return "evaluated";
        case J_PENDING_MFE:return "pending_rnafold";
        case J_PENDING_TARGET:return "pending_rnaeval";
        case J_EVALUATED_INVALID:return "evaluated_constraint_violation";
        case J_REUSED_INVALID:return "reused_constraint_violation";
        default:return "unknown";
    }
}
static struct json_object *task_json(const Search *s,const Task *t) {
    struct json_object *o=json_object_new_object();
    gl_json_i(o,"cursor",(int64_t)t->cursor); gl_json_s(o,"sequence",t->seq);
    gl_json_s(o,"status",status_name(t->state));
    json_object_object_add(o,"constraints_satisfied",json_object_new_boolean(t->constraints_ok));
    json_object_object_add(o,"constraint_violation_diagnostic",json_object_new_boolean(t->invalid_diagnostic));
    if(t->mfe.ok) {
        gl_json_s(o,"mfe_structure",t->mfe.structure); gl_json_d(o,"mfe_energy_kcal_mol",t->mfe.energy);
        gl_json_i(o,"tp",t->tp); gl_json_i(o,"fp",t->fp); gl_json_i(o,"fn",t->fn); gl_json_d(o,"f1",t->f1);
        json_object_object_add(o,"mfe_exact",json_object_new_boolean(t->exact));
    }
    if(t->target.ok) {
        gl_json_d(o,"target_energy_kcal_mol",t->target.energy);
        gl_json_d(o,"target_minus_mfe_kcal_mol",t->target.energy-t->mfe.energy);
    }
    gl_json_i(o,"rnafold_attempts",t->rnafold_attempts);
    gl_json_i(o,"rnaeval_attempts",t->rnaeval_attempts);
    if(t->reused) json_object_object_add(o,"mfe_reused_from_prior_checkpoint",json_object_new_boolean(true));
    gl_json_s(o,"domain","phase1: AU,UA,GU,UG at target pairs only; all other positions frozen");
    gl_json_s(o,"evaluation_engine",evaluation_engine());
    (void)s; return o;
}
static bool better_f1(const Task *a,const Task *b) {
    if(a->f1!=b->f1) return a->f1>b->f1;
    if(a->tp!=b->tp) return a->tp>b->tp;
    if(a->fp!=b->fp) return a->fp<b->fp;
    if(a->target.ok && b->target.ok && a->gap!=b->gap) return a->gap<b->gap;
    return strcmp(a->seq,b->seq)<0;
}
static bool better_gap(const Task *a,const Task *b) {
    if(a->gap!=b->gap) return a->gap<b->gap;
    if(a->f1!=b->f1) return a->f1>b->f1;
    return strcmp(a->seq,b->seq)<0;
}
static void update_best(Search *s,const Task *t) {
    if(!t->mfe.ok || !t->target.ok) return;
    if(!s->have_best_f1 || better_f1(t,&s->best_f1)) { s->best_f1=*t; s->have_best_f1=true; }
    if(!s->have_best_gap || better_gap(t,&s->best_gap)) { s->best_gap=*t; s->have_best_gap=true; }
}
static bool status_pending(int state) { return state==J_PENDING_MFE||state==J_PENDING_TARGET; }
static void pending_set(Search *s,const Task *t) {
    uint32_t id=(uint32_t)t->cursor; int32_t idx=s->pending_index[id];
    if(idx<0) {
        if(s->pending_count==s->pending_cap) {
            size_t cap=s->pending_cap?s->pending_cap*2:16;
            Pending *v=realloc(s->pending,cap*sizeof(*v)); if(!v) return;
            s->pending=v; s->pending_cap=cap;
        }
        idx=(int32_t)s->pending_count++; s->pending_index[id]=idx;
    }
    s->pending[idx].cursor=id; s->pending[idx].task=*t;
}
static void pending_remove(Search *s,uint32_t id) {
    int32_t idx=s->pending_index[id]; if(idx<0) return;
    size_t last=--s->pending_count;
    if((size_t)idx!=last) { s->pending[idx]=s->pending[last]; s->pending_index[s->pending[idx].cursor]=idx; }
    s->pending_index[id]=-1;
}
static void count_statuses(Search *s) {
    s->generated=s->filtered=s->reused=s->evaluated=s->pending_mfe=s->pending_target=0;
    s->exact_valid=s->exact_invalid=s->invalid_evaluated=0;
    s->physical_calls=0;
    for(uint64_t i=0;i<LOCAL_SPACE;i++) {
        s->reused+=s->reused_flags[i]!=0;
        s->evaluated+=s->fresh_mfe[i]!=0;
        s->physical_calls+=s->fold_attempts[i];
        switch(s->statuses[i]) {
            case J_FILTERED:s->generated++;s->filtered++;break;
            case J_REUSED:s->generated++;break;
            case J_EVALUATED:s->generated++;break;
            case J_EVALUATED_INVALID:s->generated++;s->invalid_evaluated++;break;
            case J_REUSED_INVALID:s->generated++;s->invalid_evaluated++;break;
            case J_PENDING_MFE:s->generated++;s->pending_mfe++;break;
            case J_PENDING_TARGET:s->generated++;s->pending_target++;break;
            default:break;
        }
    }
    s->cursor=0; while(s->cursor<LOCAL_SPACE && s->statuses[s->cursor]) s->cursor++;
    for(uint64_t i=0;i<LOCAL_SPACE;i++) {
        if(s->exact_kind[i]==1) s->exact_valid++;
        else if(s->exact_kind[i]==2) s->exact_invalid++;
    }
}
static bool append_record(FILE *journal,const Task *t) {
    struct json_object *o=task_json(NULL,t); bool ok=json_write_line(journal,o); json_object_put(o); return ok;
}
static bool read_journal(Search *s) {
    FILE *f=fopen(s->journal_path,"r"); if(!f) return errno==ENOENT;
    char *line=NULL; size_t cap=0; ssize_t n;
    while((n=getline(&line,&cap,f))>=0) {
        struct json_object *o=json_tokener_parse(line); if(!o) continue;
        uint64_t id=juint(o,"cursor",LOCAL_SPACE); const char *seq=jstr(o,"sequence"),*st=jstr(o,"status");
        if(id>=LOCAL_SPACE||!seq||!st) { json_object_put(o); continue; }
        int state=!strcmp(st,"filtered_constraints")?J_FILTERED:!strcmp(st,"reused_prior_fold")?J_REUSED:
            !strcmp(st,"evaluated")?J_EVALUATED:!strcmp(st,"pending_rnaeval")?J_PENDING_TARGET:
            !strcmp(st,"pending_rnafold")?J_PENDING_MFE:
            !strcmp(st,"evaluated_constraint_violation")?J_EVALUATED_INVALID:
            !strcmp(st,"reused_constraint_violation")?J_REUSED_INVALID:0;
        if(!state) { json_object_put(o); continue; }
        s->statuses[id]=(uint8_t)state;
        Task t={0}; t.cursor=id; snprintf(t.seq,sizeof(t.seq),"%s",seq); t.state=state;
        t.constraints_ok=jbool(o,"constraints_satisfied");
        t.invalid_diagnostic=!t.constraints_ok&&state!=J_FILTERED;
        const char *mfe=jstr(o,"mfe_structure");
        if(mfe) { t.mfe.ok=true; snprintf(t.mfe.structure,sizeof(t.mfe.structure),"%s",mfe);
            t.mfe.energy=jdouble(o,"mfe_energy_kcal_mol",NAN); t.tp=(int)juint(o,"tp",0); t.fp=(int)juint(o,"fp",0); t.fn=(int)juint(o,"fn",0);
            t.f1=jdouble(o,"f1",0); t.exact=jbool(o,"mfe_exact"); }
        if(field(o,"target_energy_kcal_mol")) { t.target.ok=true; strcpy(t.target.structure,s->puzzle.target);
            t.target.energy=jdouble(o,"target_energy_kcal_mol",NAN); t.gap=jdouble(o,"target_minus_mfe_kcal_mol",NAN); }
        t.reused=jbool(o,"mfe_reused_from_prior_checkpoint");
        t.rnafold_attempts=(uint32_t)juint(o,"rnafold_attempts",0);
        t.rnaeval_attempts=(uint32_t)juint(o,"rnaeval_attempts",0);
        s->reused_flags[id]=t.reused;
        s->fresh_mfe[id]=t.mfe.ok&&!t.reused;
        s->fold_attempts[id]=t.rnafold_attempts;
        if(t.exact) s->exact_kind[id]=t.constraints_ok?1:2;
        if(status_pending(state)) pending_set(s,&t); else pending_remove(s,(uint32_t)id);
        update_best(s,&t);
        json_object_put(o);
    }
    free(line); fclose(f); count_statuses(s); return true;
}
static struct json_object *best_json(const Search *s,const Task *t,const char *metric) {
    (void)s;
    struct json_object *o=json_object_new_object();
    gl_json_s(o,"metric",metric);
    if(t->cursor==UINT64_MAX) json_object_object_add(o,"cursor",json_object_new_null());
    else gl_json_i(o,"cursor",(int64_t)t->cursor);
    gl_json_s(o,"sequence",t->seq);
    gl_json_s(o,"mfe_structure",t->mfe.structure); gl_json_d(o,"mfe_energy_kcal_mol",t->mfe.energy);
    gl_json_d(o,"target_energy_kcal_mol",t->target.energy); gl_json_d(o,"target_minus_mfe_kcal_mol",t->gap);
    gl_json_i(o,"tp",t->tp); gl_json_i(o,"fp",t->fp); gl_json_i(o,"fn",t->fn); gl_json_d(o,"f1",t->f1);
    json_object_object_add(o,"mfe_exact",json_object_new_boolean(t->exact));
    json_object_object_add(o,"constraints_satisfied",json_object_new_boolean(t->constraints_ok));
    gl_json_s(o,"interpretation","exact MFE plus puzzle constraints is required for a valid local solution");
    return o;
}
static bool atomic_json(const char *path,struct json_object *o) {
    char tmp[4096]; snprintf(tmp,sizeof(tmp),"%s.tmp.%ld",path,(long)getpid());
    FILE *f=fopen(tmp,"w"); if(!f) return false;
    bool ok=json_write_line(f,o) && !fflush(f) && !fsync(fileno(f));
    if(fclose(f)) ok=false;
    if(ok && rename(tmp,path)) ok=false;
    if(!ok) unlink(tmp);
    return ok;
}
static void save_state(Search *s,const char *status) {
    struct json_object *o=json_object_new_object();
    gl_json_s(o,"format","galantic-local-exhaustive-v1"); gl_json_s(o,"puzzle_id",s->puzzle.id);
    gl_json_s(o,"status",status); gl_json_s(o,"enumeration","deterministic base-4 cursor; least-significant digit is first missing target pair");
    gl_json_s(o,"physical_context",thermodynamics_version()); gl_json_i(o,"cursor_next",(int64_t)s->cursor);
    gl_json_s(o,"evaluation_engine",evaluation_engine());
    gl_json_i(o,"space_size",(int64_t)LOCAL_SPACE); gl_json_i(o,"generated",(int64_t)s->generated);
    gl_json_i(o,"filtered_constraints",(int64_t)s->filtered); gl_json_i(o,"reused_prior_folds",(int64_t)s->reused);
    gl_json_i(o,"new_mfe_evaluations",(int64_t)s->evaluated); gl_json_i(o,"pending_rnafold",(int64_t)s->pending_mfe);
    gl_json_i(o,"pending_rnaeval",(int64_t)s->pending_target); gl_json_i(o,"deduplicated_sequences",(int64_t)s->reused);
    gl_json_i(o,"evaluated_constraint_violations",(int64_t)s->invalid_evaluated);
    json_object_object_add(o,"evaluate_constraint_violations",json_object_new_boolean(s->evaluate_invalid_constraints));
    gl_json_i(o,"physical_rnafold_calls",(int64_t)s->physical_calls);
    gl_json_i(o,"exact_valid_count",(int64_t)s->exact_valid); gl_json_i(o,"exact_invalid_count",(int64_t)s->exact_invalid);
    gl_json_i(o,"jobs_effective",s->jobs); gl_json_i(o,"memory_limit_mib",s->memory_mib);
    gl_json_i(o,"checkpoint_batch",s->checkpoint_every); gl_json_d(o,"fold_timeout_seconds",s->timeout);
    struct json_object *ps=json_object_new_array();
    for(int k=0;k<LOCAL_PAIRS;k++) { struct json_object *p=json_object_new_array();
        json_object_array_add(p,json_object_new_int(s->pairs[k].left+1)); json_object_array_add(p,json_object_new_int(s->pairs[k].right+1));
        json_object_array_add(ps,p); }
    json_object_object_add(o,"mutable_target_pairs_1based",ps);
    gl_json_s(o,"pair_domains","AU,UA,GU,UG");
    gl_json_s(o,"frozen_positions","all 177 remaining nucleotide positions equal the preserved cap1 champion");
    json_object_object_add(o,"coverage_complete",json_object_new_boolean(s->cursor==LOCAL_SPACE));
    json_object_object_add(o,"physical_coverage_complete",json_object_new_boolean(s->cursor==LOCAL_SPACE&&!s->pending_mfe&&!s->pending_target));
    if(s->have_best_f1) json_object_object_add(o,"best_f1",best_json(s,&s->best_f1,"maximum F1"));
    if(s->have_best_gap) json_object_object_add(o,"best_energy_gap",best_json(s,&s->best_gap,"minimum target minus MFE energy"));
    gl_json_s(o,"results_jsonl",s->journal_path); gl_json_s(o,"exact_valid_jsonl",s->valid_path); gl_json_s(o,"exact_invalid_jsonl",s->invalid_path);
    json_object_object_add(o,"solution_validity_rule",json_object_new_string("MFE exactly equals target AND constraints_complete; exact-but-invalid records are segregated and never counted as solutions"));
    if(!atomic_json(s->state_path,o)) fprintf(stderr,"Falha ao salvar checkpoint %s: %s\n",s->state_path,strerror(errno));
    json_object_put(o);
}
static bool rebuild_exact_populations(Search *s) {
    FILE *in=fopen(s->journal_path,"r"); if(!in) return errno==ENOENT;
    char valid_tmp[4096],invalid_tmp[4096]; snprintf(valid_tmp,sizeof(valid_tmp),"%s.rebuild.%ld",s->valid_path,(long)getpid());
    snprintf(invalid_tmp,sizeof(invalid_tmp),"%s.rebuild.%ld",s->invalid_path,(long)getpid());
    FILE *v=fopen(valid_tmp,"w"),*iv=fopen(invalid_tmp,"w"); if(!v||!iv) { if(v)fclose(v);if(iv)fclose(iv);fclose(in);return false; }
    uint8_t *written=calloc(LOCAL_SPACE,1); if(!written) { fclose(v);fclose(iv);fclose(in);return false; }
    char *line=NULL; size_t cap=0; ssize_t n; bool ok=true;
    while((n=getline(&line,&cap,in))>=0) {
        struct json_object *o=json_tokener_parse(line); if(!o) continue;
        uint64_t id=juint(o,"cursor",LOCAL_SPACE);
        if(id<LOCAL_SPACE&&!written[id]&&jbool(o,"mfe_exact")) {
            written[id]=1; bool valid=jbool(o,"constraints_satisfied");
            if(!json_write_line(valid?v:iv,o)) ok=false;
        }
        json_object_put(o);
    }
    free(line); free(written); fclose(in);
    if(fflush(v)||fsync(fileno(v))||fclose(v)) ok=false;
    if(fflush(iv)||fsync(fileno(iv))||fclose(iv)) ok=false;
    if(ok && rename(valid_tmp,s->valid_path)) ok=false;
    if(ok && rename(invalid_tmp,s->invalid_path)) ok=false;
    if(!ok) { unlink(valid_tmp); unlink(invalid_tmp); }
    return ok;
}
static void count_exact_populations(Search *s) {
    s->exact_valid=s->exact_invalid=0;
    const char *paths[]={s->valid_path,s->invalid_path}; uint64_t *counts[]={&s->exact_valid,&s->exact_invalid};
    for(int k=0;k<2;k++) { FILE *f=fopen(paths[k],"r"); if(!f) continue; char *line=NULL;size_t cap=0;
        while(getline(&line,&cap,f)>=0) (*counts[k])++;
        free(line); fclose(f); }
}
static void write_batch(Search *s,Task *tasks,size_t n,FILE *journal) {
    FILE *valid=NULL,*invalid=NULL;
    for(size_t i=0;i<n;i++) {
        if(!append_record(journal,&tasks[i])) { fprintf(stderr,"Erro escrevendo diário no cursor %llu\n",(unsigned long long)tasks[i].cursor); interrupted=1; break; }
        uint64_t id=tasks[i].cursor;
        int old_state=s->statuses[id],new_state=tasks[i].state;
        if(!old_state) s->generated++;
        if(old_state==J_FILTERED) s->filtered--;
        if(new_state==J_FILTERED) s->filtered++;
        bool is_reused=tasks[i].reused,was_reused=s->reused_flags[id];
        bool is_fresh=tasks[i].mfe.ok&&!tasks[i].reused,was_fresh=s->fresh_mfe[id];
        if(is_reused&&!was_reused) s->reused++; else if(was_reused&&!is_reused) s->reused--;
        if(is_fresh&&!was_fresh) s->evaluated++; else if(was_fresh&&!is_fresh) s->evaluated--;
        if(old_state==J_PENDING_MFE) s->pending_mfe--;
        if(old_state==J_PENDING_TARGET) s->pending_target--;
        if(new_state==J_PENDING_MFE) s->pending_mfe++;
        if(new_state==J_PENDING_TARGET) s->pending_target++;
        bool old_invalid=old_state==J_EVALUATED_INVALID||old_state==J_REUSED_INVALID;
        bool new_invalid=new_state==J_EVALUATED_INVALID||new_state==J_REUSED_INVALID;
        if(old_invalid&&!new_invalid) s->invalid_evaluated--;
        if(new_invalid&&!old_invalid) s->invalid_evaluated++;
        if(tasks[i].rnafold_attempts>=s->fold_attempts[id]) s->physical_calls+=tasks[i].rnafold_attempts-s->fold_attempts[id];
        s->statuses[tasks[i].cursor]=(uint8_t)tasks[i].state;
        s->reused_flags[tasks[i].cursor]=tasks[i].reused;
        s->fresh_mfe[tasks[i].cursor]=tasks[i].mfe.ok&&!tasks[i].reused;
        s->fold_attempts[tasks[i].cursor]=tasks[i].rnafold_attempts;
        if(tasks[i].exact) {
            uint8_t kind=tasks[i].constraints_ok?1:2;
            if(!s->exact_kind[tasks[i].cursor]) {
                if(kind==1) s->exact_valid++; else s->exact_invalid++;
                FILE **dest=kind==1?&valid:&invalid;
                if(!*dest) *dest=fopen(kind==1?s->valid_path:s->invalid_path,"a");
                if(*dest) { struct json_object *o=task_json(s,&tasks[i]); json_write_line(*dest,o); json_object_put(o); }
            }
            s->exact_kind[tasks[i].cursor]=kind;
        }
        if(status_pending(tasks[i].state)) pending_set(s,&tasks[i]); else pending_remove(s,(uint32_t)tasks[i].cursor);
        update_best(s,&tasks[i]);
    }
    while(s->cursor<LOCAL_SPACE&&s->statuses[s->cursor]) s->cursor++;
    fflush(journal); fsync(fileno(journal));
    if(valid) { fflush(valid);fsync(fileno(valid));fclose(valid); }
    if(invalid) { fflush(invalid);fsync(fileno(invalid));fclose(invalid); }
}
static void run_workers(Search *s,Task *tasks,size_t n) {
    WorkQueue q={.search=s,.tasks=tasks,.count=n}; atomic_init(&q.next,0);
    if(s->jobs<=1 || n<=1) { worker(&q); return; }
    pthread_t *threads=calloc((size_t)s->jobs,sizeof(*threads)); if(!threads) { worker(&q); return; }
    int made=0; for(;made<s->jobs;made++) if(pthread_create(&threads[made],NULL,worker,&q)) break;
    if(!made) worker(&q);
    for(int i=0;i<made;i++) pthread_join(threads[i],NULL);
    free(threads);
}
static void retry_pending(Search *s,FILE *journal) {
    size_t saved_count=s->pending_count;
    Task *saved=calloc(saved_count?saved_count:1,sizeof(*saved)); if(!saved) return;
    for(size_t i=0;i<saved_count;i++) saved[i]=s->pending[i].task;
    size_t start=0;
    while(start<saved_count&&!interrupted) {
        size_t n=saved_count-start; if(n>s->checkpoint_every)n=s->checkpoint_every;
        Task *batch=calloc(n,sizeof(*batch)); if(!batch) return;
        for(size_t i=0;i<n;i++) batch[i]=saved[start+i];
        run_workers(s,batch,n); write_batch(s,batch,n,journal); free(batch);
        save_state(s,interrupted?"INTERRUPTED":"INCOMPLETE");
        start+=n;
    }
    free(saved);
}
int main(int argc,char **argv) {
    const char *puzzle_path=NULL,*seed_seq_path=NULL,*validation_path=NULL,*out_dir=NULL;
    const char *seed_states[128]; int seed_state_count=0;
    int jobs=1; unsigned memory_mib=512,checkpoint=64; uint64_t max_candidates=UINT64_MAX; double timeout=120;
    bool evaluate_invalid=false;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--help")) { usage(stdout); return 0; }
        else if(!strcmp(argv[i],"--puzzle")&&i+1<argc) puzzle_path=argv[++i];
        else if(!strcmp(argv[i],"--seed-sequence")&&i+1<argc) seed_seq_path=argv[++i];
        else if(!strcmp(argv[i],"--seed-validation")&&i+1<argc) validation_path=argv[++i];
        else if(!strcmp(argv[i],"--seed-state")&&i+1<argc&&seed_state_count<128) seed_states[seed_state_count++]=argv[++i];
        else if(!strcmp(argv[i],"--out-dir")&&i+1<argc) out_dir=argv[++i];
        else if(!strcmp(argv[i],"--jobs")&&i+1<argc) jobs=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--memory-mib")&&i+1<argc) memory_mib=(unsigned)strtoul(argv[++i],NULL,10);
        else if(!strcmp(argv[i],"--checkpoint-every")&&i+1<argc) checkpoint=(unsigned)strtoul(argv[++i],NULL,10);
        else if(!strcmp(argv[i],"--max-candidates")&&i+1<argc) max_candidates=strtoull(argv[++i],NULL,10);
        else if(!strcmp(argv[i],"--fold-timeout")&&i+1<argc) timeout=strtod(argv[++i],NULL);
        else if(!strcmp(argv[i],"--evaluate-constraint-violations")) evaluate_invalid=true;
        else { usage(stderr); return 2; }
    }
    if(!puzzle_path||!seed_seq_path||!validation_path||!out_dir||!seed_state_count||jobs<1||memory_mib<96||!checkpoint||checkpoint>LOCAL_BATCH_MAX||timeout<=0) {
        usage(stderr); return 2;
    }
    if(mkdir(out_dir,0755)&&errno!=EEXIST) { perror("mkdir"); return 2; }
    char lock_path[4096]; set_path(lock_path,sizeof(lock_path),out_dir,"phase1.lock");
    int lockfd=open(lock_path,O_CREAT|O_RDWR,0644); if(lockfd<0||flock(lockfd,LOCK_EX|LOCK_NB)) { fprintf(stderr,"A busca local já está ativa ou o lock falhou.\n"); return 2; }
    Search s={0}; s.out_dir=out_dir;s.jobs=jobs;s.memory_mib=memory_mib;s.checkpoint_every=checkpoint;s.timeout=timeout;s.evaluate_invalid_constraints=evaluate_invalid;
    long cpus=sysconf(_SC_NPROCESSORS_ONLN); if(cpus>0&&s.jobs>cpus)s.jobs=(int)cpus;
    unsigned mem_jobs=memory_mib/96; if((unsigned)s.jobs>mem_jobs)s.jobs=(int)mem_jobs;
    s.seeds=calloc(SEED_SLOTS,sizeof(*s.seeds)); s.statuses=calloc(LOCAL_SPACE,1); s.exact_kind=calloc(LOCAL_SPACE,1);
    s.reused_flags=calloc(LOCAL_SPACE,1); s.fresh_mfe=calloc(LOCAL_SPACE,1); s.fold_attempts=calloc(LOCAL_SPACE,sizeof(*s.fold_attempts));
    s.pending_index=malloc(LOCAL_SPACE*sizeof(*s.pending_index));
    if(!s.seeds||!s.statuses||!s.exact_kind||!s.reused_flags||!s.fresh_mfe||!s.fold_attempts||!s.pending_index) { fprintf(stderr,"Memória insuficiente para índice/cursor.\n"); return 2; }
    for(uint64_t i=0;i<LOCAL_SPACE;i++) s.pending_index[i]=-1;
    char err[512]={0};
    if(!puzzle_load(&s.puzzle,puzzle_path,err,sizeof(err))||!structure_parse(&s.target,s.puzzle.target,err,sizeof(err))) { fprintf(stderr,"Puzzle inválido: %s\n",err); return 2; }
    if(json_object_array_length(s.puzzle.unsupported)) { fprintf(stderr,"Puzzle possui regra obrigatória não suportada pelo modelo local.\n"); return 2; }
    char *seed_text=NULL; if(!file_read_all(seed_seq_path,&seed_text,NULL)) { perror(seed_seq_path); return 2; }
    seed_text[strcspn(seed_text,"\r\n")]=0;
    if(strlen(seed_text)!=(size_t)s.puzzle.n) { fprintf(stderr,"Semente tem comprimento incorreto.\n"); return 2; }
    /* Keep the champion separately: seed_add uses its frozen positions. */
    strcpy(s.best_f1.seq,seed_text); s.seed_hash=hash_seq(seed_text);
    struct json_object *val=json_object_from_file(validation_path);
    const char *val_seq=jstr(val,"sequence"),*val_ss=jstr(val,"predicted_structure");
    double val_mfe=jdouble(val,"mfe_energy_kcal_mol",NAN),val_target=jdouble(val,"target_energy_rnaeval_kcal_mol",NAN);
    if(val_seq&&val_ss&&strlen(val_seq)==(size_t)s.puzzle.n) seed_add(&s,val_seq,val_ss,val_mfe,isfinite(val_target),val_target);
    Task preserved={0};
    if(val_seq&&val_ss&&strlen(val_seq)==(size_t)s.puzzle.n&&strlen(val_ss)==(size_t)s.puzzle.n&&isfinite(val_mfe)&&isfinite(val_target)) {
        preserved.cursor=UINT64_MAX; strcpy(preserved.seq,val_seq); strcpy(preserved.mfe.structure,val_ss);
        strcpy(preserved.target.structure,s.puzzle.target); preserved.mfe.energy=val_mfe;
        preserved.target.energy=val_target;preserved.mfe.ok=preserved.target.ok=true;
        preserved.constraints_ok=constraints_complete(&s.puzzle,&s.target,preserved.seq);
        measure_task(&s,&preserved); update_best(&s,&preserved);
    }
    if(val) json_object_put(val);
    int desired[GL_MAX],observed[GL_MAX];
    if(!pair_map(s.puzzle.target,s.puzzle.n,desired)) { fprintf(stderr,"Alvo dot-bracket inválido.\n"); return 2; }
    struct json_object *vjson=json_object_from_file(validation_path); const char *mfe_ss=jstr(vjson,"predicted_structure");
    if(!pair_map(mfe_ss,s.puzzle.n,observed)) { fprintf(stderr,"Validação-semente sem estrutura MFE válida.\n"); return 2; }
    int missing=0;
    for(int i=0;i<s.puzzle.n;i++) if(desired[i]>i&&observed[i]!=desired[i]) {
        if(missing==LOCAL_PAIRS) { fprintf(stderr,"Esperava exatamente %d pares-alvo ausentes.\n",LOCAL_PAIRS); return 2; }
        s.pairs[missing++]=(MissingPair){i,desired[i]};
    }
    json_object_put(vjson);
    if(missing!=LOCAL_PAIRS) { fprintf(stderr,"Esperava %d pares-alvo ausentes; encontrei %d.\n",LOCAL_PAIRS,missing); return 2; }
    for(int k=0;k<seed_state_count;k++) load_seed_state(&s,seed_states[k]);
    if(strlen(s.puzzle.target)!=strlen(seed_text)) return 2;
    char path[4096]; set_path(path,sizeof(path),out_dir,"phase1.evaluations.jsonl"); s.journal_path=strdup(path);
    set_path(path,sizeof(path),out_dir,"phase1.state.json"); s.state_path=strdup(path);
    set_path(path,sizeof(path),out_dir,"phase1.exact-valid.jsonl"); s.valid_path=strdup(path);
    set_path(path,sizeof(path),out_dir,"phase1.exact-invalid.jsonl"); s.invalid_path=strdup(path);
    struct json_object *prior_state=json_object_from_file(s.state_path);
    if(prior_state&&juint(prior_state,"generated",0)>0&&
       jbool(prior_state,"evaluate_constraint_violations")!=s.evaluate_invalid_constraints) {
        fprintf(stderr,"A política de avaliação de violações mudou; use outro --out-dir para preservar a cobertura.\n");
        json_object_put(prior_state); return 2;
    }
    if(prior_state) json_object_put(prior_state);
    if(!read_journal(&s)) { fprintf(stderr,"Não foi possível ler diário local.\n"); return 2; }
    if(!rebuild_exact_populations(&s)) fprintf(stderr,"Aviso: falha ao reconstruir populações exatas iniciais.\n");
    FILE *journal=fopen(s.journal_path,"a"); if(!journal) { perror(s.journal_path); return 2; }
    signal(SIGINT,on_signal); signal(SIGTERM,on_signal);
    fprintf(stderr,"phase1: cursor=%llu/%llu, gerados=%llu, filtros=%llu, folds novos=%llu, reutilizados=%llu, jobs=%d, RSS orçamento=%u MiB\n",
        (unsigned long long)s.cursor,(unsigned long long)LOCAL_SPACE,(unsigned long long)s.generated,(unsigned long long)s.filtered,
        (unsigned long long)s.evaluated,(unsigned long long)s.reused,s.jobs,s.memory_mib);
    retry_pending(&s,journal);
    uint64_t invocation_start=s.generated;
    Task *batch=calloc(checkpoint,sizeof(*batch)); if(!batch) return 2;
    while(!interrupted && s.cursor<LOCAL_SPACE && s.generated-invocation_start<max_candidates) {
        size_t n=0; uint64_t id=s.cursor;
        while(id<LOCAL_SPACE && n<checkpoint && s.generated-invocation_start+n<max_candidates) {
            if(!s.statuses[id]) { Task *t=&batch[n++]; memset(t,0,sizeof(*t));t->cursor=id;make_sequence(&s,id,t->seq); }
            id++;
        }
        if(!n) { s.cursor=id; while(s.cursor<LOCAL_SPACE&&s.statuses[s.cursor])s.cursor++; continue; }
        run_workers(&s,batch,n); write_batch(&s,batch,n,journal);
        save_state(&s,interrupted?"INTERRUPTED":s.cursor==LOCAL_SPACE?(s.pending_mfe||s.pending_target?"PHYSICAL_PENDING":"EXHAUSTED"):"INCOMPLETE");
        fprintf(stderr,"progresso: %llu/%llu gerados, %llu RNAfold novos, %llu pendentes, melhor F1 %.6f, menor gap %.3f kcal/mol\n",
            (unsigned long long)s.generated,(unsigned long long)LOCAL_SPACE,(unsigned long long)s.evaluated,
            (unsigned long long)(s.pending_mfe+s.pending_target),s.have_best_f1?s.best_f1.f1:0,s.have_best_gap?s.best_gap.gap:INFINITY);
        if(interrupted) break;
    }
    fflush(journal);fsync(fileno(journal));fclose(journal);free(batch);
    count_statuses(&s); if(!rebuild_exact_populations(&s)) fprintf(stderr,"Aviso: falha ao reconstruir populações exatas.\n");
    count_exact_populations(&s);
    const char *final_status=interrupted?"INTERRUPTED":s.cursor==LOCAL_SPACE?(s.pending_mfe||s.pending_target?"PHYSICAL_PENDING":"EXHAUSTED"):"INCOMPLETE";
    save_state(&s,final_status);
    fprintf(stderr,"fim: status=%s cursor=%llu/%llu gerados=%llu filtrados=%llu fold_novos=%llu reutilizados=%llu exatos_validos=%llu exatos_invalidos=%llu pendentes=%llu\n",
        final_status,(unsigned long long)s.cursor,(unsigned long long)LOCAL_SPACE,(unsigned long long)s.generated,
        (unsigned long long)s.filtered,(unsigned long long)s.evaluated,(unsigned long long)s.reused,
        (unsigned long long)s.exact_valid,(unsigned long long)s.exact_invalid,(unsigned long long)(s.pending_mfe+s.pending_target));
    if(s.have_best_f1) fprintf(stderr,"best F1 %.6f TP/FP/FN %d/%d/%d MFE %s\n",s.best_f1.f1,s.best_f1.tp,s.best_f1.fp,s.best_f1.fn,s.best_f1.exact?"EXATA":"nao-exata");
    if(s.have_best_gap) fprintf(stderr,"best energy gap %.3f kcal/mol sequence=%s\n",s.best_gap.gap,s.best_gap.seq);
    close(lockfd); free(seed_text);free(s.seeds);free(s.statuses);free(s.exact_kind);free(s.reused_flags);free(s.fresh_mfe);free(s.fold_attempts);free(s.pending_index);free(s.pending);
    structure_free(&s.target); if(s.puzzle.unsupported)json_object_put(s.puzzle.unsupported);
    return 0;
}
