#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <json-c/json.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct { char a, b; int rank; } PairType;
typedef struct { char a, b; int cost; int rank; } PairOption;
typedef struct {
    int left, right;
    PairOption options[6];
    size_t count;
    size_t selected;
} PairMotif;
typedef struct {
    char *id, *type, *folder, *initial, *locks, *target;
    bool unsupported;
    size_t unsupported_constraints;
    bool has_max, has_min;
    long max_mutations, min_mutations;
} Puzzle;
typedef struct {
    char structure[4096];
    double energy;
    int status;
} FoldResult;

static const PairType PAIR_TYPES[] = {
    {'G','C',3}, {'C','G',3}, {'A','U',2},
    {'U','A',2}, {'G','U',1}, {'U','G',1}
};

static void die(const char *message) {
    fprintf(stderr, "eterna-solve: %s\n", message);
    exit(2);
}

static char *dupstr(const char *s) {
    char *p = strdup(s ? s : "");
    if (!p) die("memoria insuficiente");
    return p;
}

static const char *strfield(struct json_object *o, const char *key) {
    struct json_object *v = NULL;
    if (!o || !json_object_object_get_ex(o, key, &v) ||
        !json_object_is_type(v, json_type_string)) return NULL;
    return json_object_get_string(v);
}

static bool hasfield(struct json_object *o, const char *key) {
    struct json_object *v = NULL;
    return o && json_object_object_get_ex(o, key, &v) &&
           json_object_get_type(v) != json_type_null;
}

static bool nonempty_feature(struct json_object *o, const char *key) {
    struct json_object *v=NULL;
    if(!o || !json_object_object_get_ex(o,key,&v) || json_object_get_type(v)==json_type_null) return false;
    if(json_object_is_type(v,json_type_string)) return *json_object_get_string(v)!='\0';
    if(json_object_is_type(v,json_type_int) || json_object_is_type(v,json_type_boolean)) return json_object_get_int64(v)!=0;
    return true;
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "eterna-solve: %s: %s\n", path, strerror(errno)); exit(2); }
    if (fseek(f, 0, SEEK_END)) die("erro ao ler arquivo");
    long n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET)) die("erro ao ler arquivo");
    char *s = calloc((size_t)n + 1, 1);
    if (!s) die("memoria insuficiente");
    if (fread(s, 1, (size_t)n, f) != (size_t)n) die("leitura incompleta");
    fclose(f);
    return s;
}

static struct json_object *parse_json(const char *s, const char *label) {
    struct json_object *o = json_tokener_parse(s);
    if (!o) { fprintf(stderr, "eterna-solve: JSON invalido em %s\n", label); exit(2); }
    return o;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) *--end = '\0';
    return s;
}

static bool valid_base(char b) { return b=='A' || b=='U' || b=='G' || b=='C'; }

static void set_target(Puzzle *p, const char *structure) {
    free(p->target);
    p->target = dupstr(structure);
}

static void parse_target(Puzzle *p, struct json_object *raw) {
    const char *objective_text = strfield(raw, "objective");
    if (objective_text && *objective_text) {
        struct json_object *objective = parse_json(objective_text, "objective");
        if (!json_object_is_type(objective, json_type_array) || json_object_array_length(objective) == 0)
            die("objective deve conter pelo menos um estado");
        if (json_object_array_length(objective) != 1) p->unsupported = true;
        struct json_object *first = json_object_array_get_idx(objective, 0);
        const char *ss = strfield(first, "secstruct");
        if (!ss) die("objective[0].secstruct ausente");
        json_object_object_foreach(first, key, value) {
            (void)value;
            if (strcmp(key, "secstruct")) p->unsupported = true;
        }
        set_target(p, ss);
        json_object_put(objective);
    } else {
        const char *ss = strfield(raw, "secstruct");
        if (!ss || !*ss) die("puzzle sem secstruct/objective");
        set_target(p, ss);
    }
}

static void add_constraint(Puzzle *p, const char *name, long value) {
    if (!strcmp(name, "MUTATION")) {
        if (!p->has_max || value < p->max_mutations) p->max_mutations = value;
        p->has_max = true;
    } else if (!strcmp(name, "MINMUTATION")) {
        if (!p->has_min || value > p->min_mutations) p->min_mutations = value;
        p->has_min = true;
    } else {
        p->unsupported = true;
        p->unsupported_constraints++;
    }
}

static void parse_constraints(Puzzle *p, const char *s) {
    if (!s || !*s) return;
    char *copy = dupstr(s), *parts[256];
    size_t count = 0;
    char *save = NULL;
    for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        if (count == 256) { p->unsupported = true; break; }
        parts[count++] = trim(tok);
    }
    if (count && !strcmp(parts[count-1], "SOFT")) count--;
    if (count % 2) { p->unsupported = true; p->unsupported_constraints++; count--; }
    for (size_t i=0; i+1<count; i+=2) {
        char *end = NULL;
        errno = 0;
        long value = strtol(parts[i+1], &end, 10);
        if (errno || end == parts[i+1] || *trim(end) || value < 0) {
            p->unsupported = true; p->unsupported_constraints++;
        } else add_constraint(p, parts[i], value);
    }
    free(copy);
}

static Puzzle load_puzzle(struct json_object *root) {
    Puzzle p = {0};
    struct json_object *raw = root, *data = NULL, *nested = NULL;
    if (json_object_object_get_ex(root, "data", &data) && json_object_is_type(data, json_type_object) &&
        json_object_object_get_ex(data, "puzzle", &nested) && json_object_is_type(nested, json_type_object)) raw=nested;
    const char *id = strfield(raw, "id"), *type = strfield(raw, "type");
    p.id = dupstr(id ? id : ""); p.type = dupstr(type ? type : "");
    p.folder = dupstr(strfield(raw, "folder") ? strfield(raw, "folder") : "unspecified");
    if (strcmp(p.type,"Basic") && strcmp(p.type,"Challenge")) p.unsupported = true;
    parse_target(&p, raw);
    size_t n = strlen(p.target);
    const char *begin = strfield(raw, "beginseq");
    p.initial = calloc(n+1,1);
    if (!p.initial) die("memoria insuficiente");
    if (begin && *begin) {
        if (strlen(begin)!=n) die("beginseq e secstruct tem comprimentos diferentes");
        for (size_t i=0;i<n;i++) p.initial[i]=(char)toupper((unsigned char)begin[i]);
    } else memset(p.initial,'A',n);
    for (size_t i=0;i<n;i++) if (!valid_base(p.initial[i])) die("beginseq deve conter somente A/U/G/C");
    const char *locks = strfield(raw, "locks");
    if (locks && *locks) {
        if (strlen(locks)!=n) die("locks e secstruct tem comprimentos diferentes");
        p.locks=dupstr(locks);
    } else { p.locks=malloc(n+1); if(!p.locks) die("memoria insuficiente"); memset(p.locks,'o',n); p.locks[n]=0; }
    if (hasfield(raw,"usetails")) {
        struct json_object *v=NULL; json_object_object_get_ex(raw,"usetails",&v);
        if ((json_object_is_type(v,json_type_int) && json_object_get_int(v)>0) ||
            (json_object_is_type(v,json_type_string) && strtol(json_object_get_string(v),NULL,10)>0)) p.unsupported=true;
    }
    if (hasfield(raw,"check_hairpin")) {
        struct json_object *v=NULL; json_object_object_get_ex(raw,"check_hairpin",&v);
        if (json_object_get_int64(v)!=0) p.unsupported=true;
    }
    if (nonempty_feature(raw,"rscript") || nonempty_feature(raw,"events") ||
        nonempty_feature(raw,"barcode_start") || nonempty_feature(raw,"barcode_length")) p.unsupported=true;
    parse_constraints(&p,strfield(raw,"constraints"));
    return p;
}

static bool parse_partners(const char *ss, int *partner, size_t n) {
    int stack[4096]; size_t top=0;
    if (n>=4096) return false;
    for(size_t i=0;i<n;i++) {
        partner[i]=-1;
        if(ss[i]=='(') stack[top++]=(int)i;
        else if(ss[i]==')') { if(!top) return false; int j=stack[--top]; partner[i]=j; partner[j]=(int)i; }
        else if(ss[i]!='.') return false;
    }
    return top==0;
}

static size_t mutations(const char *a, const char *b, size_t n) {
    size_t m=0; for(size_t i=0;i<n;i++) if(a[i]!=b[i]) m++; return m;
}

static bool max_constraint_ok(const Puzzle *p, const char *seq, size_t n) {
    size_t m=mutations(p->initial,seq,n);
    return !p->has_max || m<=(size_t)p->max_mutations;
}

static bool constraints_ok(const Puzzle *p, const char *seq, size_t n) {
    size_t m=mutations(p->initial,seq,n);
    return (!p->has_max || m<=(size_t)p->max_mutations) && (!p->has_min || m>=(size_t)p->min_mutations);
}

static void make_pair_domains(const Puzzle *p, const int *target_partner, PairMotif *pairs,
                              size_t *pair_count, size_t *removed_by_locks) {
    size_t n=strlen(p->target); *pair_count=0; *removed_by_locks=0;
    for(size_t i=0;i<n;i++) if(target_partner[i]>(int)i) {
        PairMotif *m=&pairs[(*pair_count)++]; m->left=(int)i; m->right=target_partner[i]; m->count=0;
        for(size_t k=0;k<sizeof(PAIR_TYPES)/sizeof(PAIR_TYPES[0]);k++) {
            PairType t=PAIR_TYPES[k];
            bool lock_a=p->locks[i]=='x', lock_b=p->locks[target_partner[i]]=='x';
            if ((lock_a && p->initial[i]!=t.a) || (lock_b && p->initial[target_partner[i]]!=t.b)) {
                (*removed_by_locks)++; continue;
            }
            PairOption o={t.a,t.b,(t.a!=p->initial[i])+(t.b!=p->initial[target_partner[i]]),t.rank};
            m->options[m->count++]=o;
        }
        if(!m->count) die("restricoes de base fixa tornam um par-alvo impossivel");
    }
}

static size_t option_min_cost(const PairMotif *m) {
    size_t min=99; for(size_t i=0;i<m->count;i++) if((size_t)m->options[i].cost<min) min=(size_t)m->options[i].cost; return min;
}

static void choose_initial_candidate(const Puzzle *p, const int *target_partner, PairMotif *pairs,
                                     size_t pair_count, char *seq, size_t *removed_by_budget) {
    size_t n=strlen(p->target), min_total=0; memcpy(seq,p->initial,n+1);
    for(size_t i=0;i<pair_count;i++) min_total+=option_min_cost(&pairs[i]);
    if(p->has_max && min_total>(size_t)p->max_mutations) die("MUTATION nao permite uma atribuicao de pares-alvo");
    for(size_t i=0;i<pair_count;i++) {
        PairMotif *m=&pairs[i]; size_t best=0;
        for(size_t k=1;k<m->count;k++) {
            PairOption a=m->options[k], b=m->options[best];
            if(a.cost<b.cost || (a.cost==b.cost && a.rank>b.rank)) best=k;
        }
        m->selected=best; seq[m->left]=m->options[best].a; seq[m->right]=m->options[best].b;
    }
    if(p->has_max) {
        for(size_t i=0;i<pair_count;i++) for(size_t k=0;k<pairs[i].count;k++) {
            PairMotif *m=&pairs[i];
            size_t other_min=min_total-option_min_cost(m);
            if((size_t)m->options[k].cost+other_min>(size_t)p->max_mutations) (*removed_by_budget)++;
        }
    }
    if(p->has_min) {
        while(mutations(p->initial,seq,n)<(size_t)p->min_mutations) {
            long best_gain=0; size_t bi=pair_count, bk=0;
            for(size_t i=0;i<pair_count;i++) {
                PairMotif *m=&pairs[i]; int current=m->options[m->selected].cost;
                for(size_t k=0;k<m->count;k++) if(k!=m->selected) {
                    int gain=m->options[k].cost-current;
                    char trial[4096]; memcpy(trial,seq,n+1);
                    trial[m->left]=m->options[k].a; trial[m->right]=m->options[k].b;
                    if(gain>best_gain && max_constraint_ok(p,trial,n)) { best_gain=gain; bi=i; bk=k; }
                }
            }
            if(bi<pair_count) {
                PairMotif *m=&pairs[bi]; m->selected=bk;
                seq[m->left]=m->options[bk].a; seq[m->right]=m->options[bk].b;
            } else {
                size_t i=0;
                while(i<n && (target_partner[i]>=0 || p->locks[i]=='x' || seq[i]!=p->initial[i] ||
                    (p->has_max && mutations(p->initial,seq,n)>=(size_t)p->max_mutations))) i++;
                if(i==n) die("MINMUTATION nao pode ser satisfeita pelas posicoes editaveis");
                seq[i]=p->initial[i]=='A'?'C':'A';
            }
        }
    }
}

static size_t structure_distance(const int *target, const int *folded, size_t n) {
    size_t d=0; for(size_t i=0;i<n;i++) if(target[i]!=folded[i]) d++; return d;
}

static bool parse_fold_output(const char *output, size_t n, FoldResult *result) {
    char *copy=dupstr(output), *save=NULL;
    for(char *line=strtok_r(copy,"\n",&save);line;line=strtok_r(NULL,"\n",&save)) {
        char structure[4096]; double energy;
        if(sscanf(line,"%4095s (%lf)",structure,&energy)==2 && strlen(structure)==n) {
            bool good=true; for(size_t i=0;i<n;i++) if(structure[i]!='.' && structure[i]!='(' && structure[i]!=')') good=false;
            if(good) { strcpy(result->structure,structure); result->energy=energy; free(copy); return true; }
        }
    }
    free(copy); return false;
}

static FoldResult run_rnafold(const char *seq, size_t n, const char *binary, unsigned *calls) {
    FoldResult result={0}; int inpipe[2], outpipe[2];
    if(pipe(inpipe) || pipe(outpipe)) return result;
    pid_t pid=fork(); if(pid<0) return result;
    if(pid==0) {
        dup2(inpipe[0],STDIN_FILENO); dup2(outpipe[1],STDOUT_FILENO);
        close(inpipe[0]); close(inpipe[1]); close(outpipe[0]); close(outpipe[1]);
        char *const args[]={(char *)binary,"--noPS","--dangles=2","--temp=37",NULL};
        execvp(binary,args); _exit(127);
    }
    (*calls)++; close(inpipe[0]); close(outpipe[1]);
    FILE *input=fdopen(inpipe[1],"w"); if(input) { fprintf(input,"%.*s\n",(int)n,seq); fclose(input); } else close(inpipe[1]);
    char output[16384]; size_t used=0; ssize_t got;
    while(used<sizeof(output)-1 && (got=read(outpipe[0],output+used,sizeof(output)-used-1))>0) used+=(size_t)got;
    output[used]=0; close(outpipe[0]);
    int status=0; waitpid(pid,&status,0);
    if(!WIFEXITED(status) || WEXITSTATUS(status)!=0) { result.status=1; return result; }
    result.status=parse_fold_output(output,n,&result)?2:1;
    return result;
}

static void decompose(const char *ss, const int *partner, size_t n,
                      size_t *stems, size_t *hairpins, size_t *internal_loops,
                      size_t *multiloops, size_t *unpaired) {
    *stems=*hairpins=*internal_loops=*multiloops=*unpaired=0;
    for(size_t i=0;i<n;i++) {
        if(partner[i]<(int)i) continue;
        int j=partner[i];
        bool continuation=i>0 && j+1<(int)n && partner[i-1]==j+1;
        if(!continuation) (*stems)++;
        size_t children=0, unpaired_inside=0;
        for(int k=(int)i+1;k<j;) {
            if(partner[k]>k) { children++; k=partner[k]+1; }
            else { unpaired_inside++; k++; }
        }
        if(!children) (*hairpins)++;
        else if(children==1 && unpaired_inside) (*internal_loops)++;
        else if(children>1) (*multiloops)++;
    }
    for(size_t i=0;i<n;i++) if(ss[i]=='.') (*unpaired)++;
}

static size_t count_pairs(const int *partner,size_t n) { size_t p=0; for(size_t i=0;i<n;i++) if(partner[i]>(int)i)p++; return p; }

static bool is_pair(char a, char b) {
    for(size_t i=0;i<sizeof(PAIR_TYPES)/sizeof(PAIR_TYPES[0]);i++)
        if(PAIR_TYPES[i].a==a && PAIR_TYPES[i].b==b) return true;
    return false;
}

static struct json_object *make_report(const Puzzle *p, const char *seq, const int *target_partner,
    size_t pair_count, size_t lock_elims, size_t budget_elims,
    size_t attempts, size_t engine_calls, size_t max_folds, bool fold_skipped, const FoldResult *fold,
    const int *fold_partner, size_t n, const char *fold_failure, double elapsed_ms) {
    struct json_object *r=json_object_new_object();
    size_t mutation_count=mutations(p->initial,seq,n), target_pairs=count_pairs(target_partner,n);
    bool alphabet_ok=true, locks_ok=true, pair_constraints_ok=true;
    for(size_t i=0;i<n;i++) {
        if(!valid_base(seq[i])) alphabet_ok=false;
        if(p->locks[i]=='x' && seq[i]!=p->initial[i]) locks_ok=false;
        if(target_partner[i]>(int)i && !is_pair(seq[i],seq[target_partner[i]])) pair_constraints_ok=false;
    }
    size_t stems,hairpins,internal_loops,multiloops,unpaired;
    decompose(p->target,target_partner,n,&stems,&hairpins,&internal_loops,&multiloops,&unpaired);
    json_object_object_add(r,"format",json_object_new_string("eterna-solver-report-v1"));
    json_object_object_add(r,"puzzle_id",json_object_new_string(p->id));
    json_object_object_add(r,"puzzle_type",json_object_new_string(p->type));
    json_object_object_add(r,"folder_requested",json_object_new_string(p->folder));
    json_object_object_add(r,"candidate",json_object_new_string(seq));
    json_object_object_add(r,"initial_sequence",json_object_new_string(p->initial));
    json_object_object_add(r,"locks",json_object_new_string(p->locks));
    json_object_object_add(r,"sequence_length",json_object_new_int64((int64_t)n));
    json_object_object_add(r,"elapsed_ms",json_object_new_double(elapsed_ms));
    json_object_object_add(r,"target_structure",json_object_new_string(p->target));
    json_object_object_add(r,"target_pairs",json_object_new_int64((int64_t)target_pairs));
    json_object_object_add(r,"mutation_count",json_object_new_int64((int64_t)mutation_count));
    json_object_object_add(r,"sequence_alphabet",json_object_new_string(alphabet_ok?"PASS":"FAIL"));
    json_object_object_add(r,"lock_constraints",json_object_new_string(locks_ok?"PASS":"FAIL"));
    json_object_object_add(r,"target_pair_constraints",json_object_new_string(pair_constraints_ok?"PASS":"FAIL"));
    json_object_object_add(r,"mutation_constraints",json_object_new_string(constraints_ok(p,seq,n)?"PASS":"FAIL"));
    if(p->has_max) json_object_object_add(r,"max_mutations",json_object_new_int64((int64_t)p->max_mutations));
    if(p->has_min) json_object_object_add(r,"min_mutations",json_object_new_int64((int64_t)p->min_mutations));
    json_object_object_add(r,"unsupported_features_present",json_object_new_boolean(p->unsupported));
    json_object_object_add(r,"unsupported_constraint_count",json_object_new_int64((int64_t)p->unsupported_constraints));
    struct json_object *d=json_object_new_object();
    json_object_object_add(d,"stems",json_object_new_int64((int64_t)stems));
    json_object_object_add(d,"hairpin_loops",json_object_new_int64((int64_t)hairpins));
    json_object_object_add(d,"internal_loops",json_object_new_int64((int64_t)internal_loops));
    json_object_object_add(d,"multiloops",json_object_new_int64((int64_t)multiloops));
    json_object_object_add(d,"unpaired_positions",json_object_new_int64((int64_t)unpaired));
    json_object_object_add(r,"decomposition",d);
    struct json_object *lib=json_object_new_object();
    json_object_object_add(lib,"pair_motifs",json_object_new_string("AU,UA,GC,CG,GU,UG"));
    json_object_object_add(lib,"target_pair_coverage",json_object_new_double(100.0));
    json_object_object_add(lib,"coverage_basis",json_object_new_string("all target pairs have a nonempty canonical-pair domain after locks"));
    json_object_object_add(r,"motif_library",lib);
    struct json_object *elim=json_object_new_object();
    json_object_object_add(elim,"pair_choices_before_constraints",json_object_new_int64((int64_t)(pair_count*6)));
    json_object_object_add(elim,"pair_choices_removed_by_locks",json_object_new_int64((int64_t)lock_elims));
    json_object_object_add(elim,"pair_choices_removed_by_mutation_bound",json_object_new_int64((int64_t)budget_elims));
    json_object_object_add(elim,"pair_decisions",json_object_new_int64((int64_t)pair_count));
    json_object_object_add(r,"constraint_propagation",elim);
    struct json_object *physical=json_object_new_object();
    json_object_object_add(physical,"engine",json_object_new_string("ViennaRNA RNAfold CLI"));
    json_object_object_add(physical,"command",json_object_new_string("RNAfold --noPS --dangles=2 --temp=37"));
    json_object_object_add(physical,"temperature_C",json_object_new_int(37));
    json_object_object_add(physical,"dangles_model",json_object_new_int(2));
    json_object_object_add(physical,"turner_parameters",json_object_new_string("installed ViennaRNA default; version not probed"));
    json_object_object_add(physical,"salt_parameters",json_object_new_string("installed ViennaRNA default; not overridden"));
    json_object_object_add(physical,"calls_to_folding_engine",json_object_new_int64((int64_t)engine_calls));
    json_object_object_add(physical,"folding_process_attempts",json_object_new_int64((int64_t)attempts));
    json_object_object_add(physical,"call_budget",json_object_new_int64((int64_t)max_folds));
    if(fold_skipped) json_object_object_add(physical,"status",json_object_new_string("SKIPPED_BY_FLAG"));
    else if(fold_failure) {
        json_object_object_add(physical,"status",json_object_new_string("ENGINE_UNAVAILABLE_OR_FAILED"));
        json_object_object_add(physical,"detail",json_object_new_string(fold_failure));
    } else {
        json_object_object_add(physical,"status",json_object_new_string("FOLDED_VIENNARNA_LOCAL_ONLY"));
        json_object_object_add(physical,"predicted_structure",json_object_new_string(fold->structure));
        json_object_object_add(physical,"mfe_kcal_mol",json_object_new_double(fold->energy));
        size_t distance=structure_distance(target_partner,fold_partner,n), pred_pairs=count_pairs(fold_partner,n), tp=0;
        for(size_t i=0;i<n;i++) if(target_partner[i]>(int)i && fold_partner[i]==target_partner[i]) tp++;
        json_object_object_add(physical,"conflicting_positions",json_object_new_int64((int64_t)distance));
        json_object_object_add(physical,"true_pairs",json_object_new_int64((int64_t)tp));
        json_object_object_add(physical,"false_positive_pairs",json_object_new_int64((int64_t)(pred_pairs-tp)));
        json_object_object_add(physical,"false_negative_pairs",json_object_new_int64((int64_t)(target_pairs-tp)));
        double denom=(double)(2*tp+(pred_pairs-tp)+(target_pairs-tp));
        json_object_object_add(physical,"pairwise_f1",json_object_new_double(denom?2.0*tp/denom:1.0));
        json_object_object_add(physical,"exact_structure_match",json_object_new_boolean(distance==0));
    }
    json_object_object_add(r,"physical_validation",physical);
    json_object_object_add(r,"eterna_server_validation",json_object_new_string("NOT_CHECKED"));
    json_object_object_add(r,"submission",json_object_new_string("DISABLED"));
    const char *local=fold_skipped?"CANDIDATE_BUILT_FOLDING_SKIPPED":fold_failure?"CANDIDATE_BUILT_FOLDING_UNAVAILABLE":
        (fold && structure_distance(target_partner,fold_partner,n)==0)?
            (p->unsupported?"TARGET_MATCH_VIENNARNA_WITH_UNSUPPORTED_FEATURES":"TARGET_MATCH_VIENNARNA_LOCAL_ONLY"):
            "FOLDING_CONFLICTS_REMAIN";
    json_object_object_add(r,"local_result",json_object_new_string(local));
    json_object_object_add(r,"eterna_equivalence",json_object_new_string("NOT_ESTABLISHED"));
    return r;
}

static void usage(FILE *f) {
    fprintf(f,"Uso: eterna-solve PUZZLE.json [--no-fold] [--max-folds N] [--out REPORT.json]\n");
}

int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--help")) { usage(stdout); return 0; }
    if(argc<2) { usage(stderr); return 2; }
    bool no_fold=false; size_t max_folds=64; const char *out_path=NULL;
    for(int i=2;i<argc;i++) {
        if(!strcmp(argv[i],"--no-fold")) no_fold=true;
        else if(!strcmp(argv[i],"--max-folds") && i+1<argc) max_folds=(size_t)strtoul(argv[++i],NULL,10);
        else if(!strcmp(argv[i],"--out") && i+1<argc) out_path=argv[++i];
        else { usage(stderr); return 2; }
    }
    struct timespec started, finished; clock_gettime(CLOCK_MONOTONIC,&started);
    char *text=read_file(argv[1]); struct json_object *root=parse_json(text,argv[1]); Puzzle p=load_puzzle(root);
    size_t n=strlen(p.target); if(n>=4096) die("sequencia excede limite de 4095 bases desta PoC");
    int target_partner[4096], fold_partner[4096];
    if(!parse_partners(p.target,target_partner,n)) die("dot-bracket invalido ou pseudono nao suportado");
    PairMotif *pairs=calloc(n/2+1,sizeof(*pairs)); char *candidate=calloc(n+1,1);
    if(!pairs || !candidate) die("memoria insuficiente");
    size_t pair_count=0, lock_elims=0, budget_elims=0;
    make_pair_domains(&p,target_partner,pairs,&pair_count,&lock_elims);
    choose_initial_candidate(&p,target_partner,pairs,pair_count,candidate,&budget_elims);
    if(!constraints_ok(&p,candidate,n)) die("candidata nao satisfaz restricoes de mutacao");

    unsigned fold_attempts=0, engine_calls=0; FoldResult current={0}; bool have_fold=false; const char *fold_failure=NULL;
    const char *binary=getenv("RNAFOLD_BIN"); if(!binary || !*binary) binary="RNAfold";
    if(!no_fold && max_folds>0) {
        current=run_rnafold(candidate,n,binary,&fold_attempts);
        if(current.status==2 && parse_partners(current.structure,fold_partner,n)) { have_fold=true; engine_calls++; }
        else fold_failure="RNAfold ausente, falhou ou retornou estrutura nao reconhecida";
        while(have_fold && structure_distance(target_partner,fold_partner,n)>0 && fold_attempts<max_folds) {
            size_t best_distance=structure_distance(target_partner,fold_partner,n);
            double best_energy=current.energy; char best_seq[4096]; strcpy(best_seq,candidate);
            FoldResult best_fold=current; int best_partner[4096]; memcpy(best_partner,fold_partner,n*sizeof(int));
            for(size_t i=0;i<pair_count && fold_attempts<max_folds;i++) {
                PairMotif *m=&pairs[i];
                if(fold_partner[m->left]==m->right && fold_partner[m->right]==m->left) continue;
                for(size_t k=0;k<m->count && fold_attempts<max_folds;k++) {
                    PairOption option=m->options[k];
                    if(candidate[m->left]==option.a && candidate[m->right]==option.b) continue;
                    char trial[4096]; strcpy(trial,candidate); trial[m->left]=option.a; trial[m->right]=option.b;
                    if(!constraints_ok(&p,trial,n)) continue;
                    FoldResult f=run_rnafold(trial,n,binary,&fold_attempts); int pp[4096];
                    if(f.status==2) engine_calls++;
                    if(f.status!=2 || !parse_partners(f.structure,pp,n)) continue;
                    size_t d=structure_distance(target_partner,pp,n);
                    if(d<best_distance || (d==best_distance && f.energy<best_energy)) {
                        best_distance=d; best_energy=f.energy; strcpy(best_seq,trial); best_fold=f;
                        memcpy(best_partner,pp,n*sizeof(int));
                    }
                    if(d==0) break;
                }
                if(best_distance==0) break;
            }
            if(best_distance>0) for(size_t i=0;i<n && fold_attempts<max_folds;i++) {
                if(p.target[i]!='.' || fold_partner[i]<0 || p.locks[i]=='x') continue;
                for(const char *b="AUGC";*b && fold_attempts<max_folds;b++) {
                    if(*b==candidate[i]) continue;
                    char trial[4096]; strcpy(trial,candidate); trial[i]=*b;
                    if(!constraints_ok(&p,trial,n)) continue;
                    FoldResult f=run_rnafold(trial,n,binary,&fold_attempts); int pp[4096];
                    if(f.status==2) engine_calls++;
                    if(f.status!=2 || !parse_partners(f.structure,pp,n)) continue;
                    size_t d=structure_distance(target_partner,pp,n);
                    if(d<best_distance || (d==best_distance && f.energy<best_energy)) {
                        best_distance=d; best_energy=f.energy; strcpy(best_seq,trial); best_fold=f;
                        memcpy(best_partner,pp,n*sizeof(int));
                    }
                    if(d==0) break;
                }
                if(best_distance==0) break;
            }
            if(best_distance>=structure_distance(target_partner,fold_partner,n)) break;
            strcpy(candidate,best_seq); current=best_fold; memcpy(fold_partner,best_partner,n*sizeof(int));
        }
    } else if(!no_fold) fold_failure="orcamento de chamadas ao motor igual a zero";
    clock_gettime(CLOCK_MONOTONIC,&finished);
    double elapsed_ms=(finished.tv_sec-started.tv_sec)*1000.0+(finished.tv_nsec-started.tv_nsec)/1000000.0;
    struct json_object *report=make_report(&p,candidate,target_partner,pair_count,lock_elims,budget_elims,
        fold_attempts,engine_calls,max_folds,no_fold,have_fold?&current:NULL,fold_partner,n,fold_failure,elapsed_ms);
    const char *serialized=json_object_to_json_string_ext(report,JSON_C_TO_STRING_PRETTY);
    if(out_path) { FILE *out=fopen(out_path,"w"); if(!out) die("nao foi possivel criar relatorio"); fprintf(out,"%s\n",serialized); fclose(out); }
    else puts(serialized);
    int exit_code=no_fold || fold_failure ? 0 : (have_fold && structure_distance(target_partner,fold_partner,n)==0 ? 0 : 1);
    json_object_put(report); json_object_put(root); free(text); free(candidate); free(pairs);
    free(p.id); free(p.type); free(p.folder); free(p.initial); free(p.locks); free(p.target);
    return exit_code;
}
