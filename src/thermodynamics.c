#include "galantic.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
extern volatile sig_atomic_t research_stopped;
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <math.h>

#ifndef GL_DISABLE_TRACE
void gl_trace_fold(const char *stage, const char *sequence, const Puzzle *p, const Structure *s,
                   const Fold *fold) {
    GL_TRACE(stage, "free_fold",
        gl_json_s(trace_record, "sequence", sequence);
        gl_json_i(trace_record, "fold_ok", fold->ok);
        if(!fold->ok)
            gl_json_s(trace_record,"reason",fold->malformed_output?"malformed_output":"process_failed");
        json_object_object_add(trace_record, "constraints",
                               constraints_json(p, s, sequence, fold->ok ? fold->structure : NULL));
        int partner[GL_MAX], stack[GL_MAX], top = 0;
        if (fold->ok) {
            gl_json_s(trace_record, "predicted", fold->structure);
            gl_json_d(trace_record, "mfe_kcal_mol", fold->energy);
            for (int i = 0; i < s->n; i++) {
                partner[i] = -1;
                if (fold->structure[i] == '(')
                    stack[top++] = i;
                else if (fold->structure[i] == ')') {
                    int j = stack[--top];
                    partner[i] = j;
                    partner[j] = i;
                }
            }
            struct json_object *conflicts = json_object_new_array();
            for (int i = 0; i < s->n; i++)
                if (partner[i] != s->partner[i]) {
                    struct json_object *change = json_object_new_array();
                    json_object_array_add(change, json_object_new_int(i));
                    json_object_array_add(change, json_object_new_int(s->partner[i]));
                    json_object_array_add(change, json_object_new_int(partner[i]));
                    json_object_array_add(conflicts, change);
                }
            json_object_object_add(trace_record, "partner_conflicts_0based", conflicts);
        }
    );
}
#endif

/* No shell: executable paths and sequence are never shell interpolated.
 * Parent drains output with a deadline, child belongs to its own process group. */
static bool execute(const char *binary,char *const *args,const char *input,char *output,size_t cap,double timeout,
                    const char *working_directory) {
    int ip[2],op[2];
    if(pipe(ip)) return false;
    if(pipe(op)) { close(ip[0]); close(ip[1]); return false; }
    pid_t pid=fork();
    if(pid<0) { close(ip[0]); close(ip[1]); close(op[0]); close(op[1]); return false; }
    if(!pid) {
        setpgid(0,0); dup2(ip[0],0); dup2(op[1],1);
        close(ip[0]); close(ip[1]); close(op[0]); close(op[1]);
        if(working_directory && chdir(working_directory)) _exit(126);
        execvp(binary,args); _exit(127);
    }
    setpgid(pid,pid); close(ip[0]); close(op[1]);
    signal(SIGPIPE,SIG_IGN);
    size_t sent=0,len=strlen(input);
    while(sent<len) { ssize_t w=write(ip[1],input+sent,len-sent); if(w<0 && errno==EINTR) continue; if(w<=0) break; sent+=(size_t)w; }
    close(ip[1]);
    double start=gl_now(); size_t used=0; bool failed=false,eof=false;
    while(!eof && !research_stopped && gl_now()-start<timeout*1000) {
        struct pollfd p={.fd=op[0],.events=POLLIN|POLLHUP};
        int ready=poll(&p,1,50); if(ready<0 && errno==EINTR) continue; if(ready<0) { failed=true; break; }
        if(ready) {
            char buf[4096]; ssize_t n=read(op[0],buf,sizeof(buf));
            if(n==0) eof=true;
            else if(n>0) { size_t copy=(size_t)n; if(copy>cap-1-used) copy=cap-1-used; memcpy(output+used,buf,copy); used+=copy; }
            else if(errno!=EINTR) { failed=true; break; }
        }
    }
    output[used]=0; close(op[0]);
    int status=0; bool done=false;
    while(!research_stopped && gl_now()-start<timeout*1000) {
        pid_t r=waitpid(pid,&status,WNOHANG);
        if(r==pid) { done=true; break; }
        if(r<0 && errno!=EINTR) break;
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    if(!done) { kill(-pid,SIGKILL); while(waitpid(pid,&status,0)<0 && errno==EINTR) {} }
    return done && eof && !failed && sent==len && WIFEXITED(status) && !WEXITSTATUS(status);
}
Fold thermodynamics_fold(const char *seq,bool eval,const char *target,double timeout) {
    Fold result={0}; const char *bin=getenv(eval?"RNAEVAL_BIN":"RNAFOLD_BIN");
    if(!bin || !*bin) bin=eval?"RNAeval":"RNAfold";
    char *const fold_args[]={(char *)bin,"--noPS","--dangles=2","--temp=37",NULL};
    char *const eval_args[]={(char *)bin,"--dangles=2","--temp=37",NULL};
    char input[GL_MAX*2+8],output[16384];
    if(eval) snprintf(input,sizeof(input),"%s\n%s\n",seq,target);
    else snprintf(input,sizeof(input),"%s\n",seq);
    if(!execute(bin,eval?eval_args:fold_args,input,output,sizeof(output),timeout,NULL)) return result;
    char *save=NULL;
    for(char *line=strtok_r(output,"\n",&save);line;line=strtok_r(NULL,"\n",&save)) {
        char ss[GL_MAX+1]; double e;
        if(sscanf(line,"%2048s (%lf)",ss,&e)==2 && isfinite(e) && strlen(ss)==strlen(seq)) {
            bool valid=true; int depth=0;
            for(size_t i=0;ss[i];i++) {
                if(ss[i]=='(') depth++; else if(ss[i]==')') { if(--depth<0) valid=false; } else if(ss[i]!='.') valid=false;
            }
            if(valid && !depth && (!eval || !strcmp(ss,target))) { strcpy(result.structure,ss); result.energy=e; result.ok=true; return result; }
        }
    }
    result.malformed_output=true;
    return result;
}
const char *thermodynamics_version(void) {
    static char version[256]; const char *bin=getenv("RNAFOLD_BIN"); if(!bin || !*bin) bin="RNAfold";
    char *const args[]={(char *)bin,"--version",NULL};
    if(!execute(bin,args,"",version,sizeof(version),2,NULL)) strcpy(version,"unavailable");
    version[strcspn(version,"\r\n")]=0; return version;
}

typedef struct { char seq[GL_MAX+1],ss[GL_MAX+1]; double internal,full; bool ok; } EnergyCache;
static EnergyCache *energy_cache;
static int energy_count,energy_budget;
static double energy_timeout;
static bool eval_available;
static bool eval_verbose(const char *seq,const char *ss,char *output,size_t cap,double timeout) {
    const char *bin=getenv("RNAEVAL_BIN"); if(!bin || !*bin) bin="RNAeval";
    char *const args[]={(char *)bin,"--verbose","--dangles=2","--temp=37",NULL};
    char input[2*GL_MAX+8]; snprintf(input,sizeof(input),"%s\n%s\n",seq,ss);
    return execute(bin,args,input,output,cap,timeout,NULL);
}
bool thermodynamics_configure(int budget,double timeout) {
    free(energy_cache); energy_cache=NULL; energy_count=0; energy_budget=budget; energy_timeout=timeout;
    const char *bin=getenv("RNAEVAL_BIN"); if(!bin || !*bin) bin="RNAeval";
    char *const args[]={(char *)bin,"--version",NULL}; char output[256];
    eval_available=budget>0 && execute(bin,args,"",output,sizeof(output),2,NULL);
    if(eval_available) energy_cache=gl_alloc((size_t)budget*sizeof(EnergyCache));
    return eval_available;
}
void thermodynamics_component(Construction *c,const Component *node,const Structure *s,Stats *st) {
    c->energy_known=false;
    if(!eval_available || (node->type!=STEM && node->type!=EXTERNAL_REGION)) return;
    int len=node->hi-node->lo+1; if(len<=0) return;
    char seq[GL_MAX+1]={0},ss[GL_MAX+1]={0};
    for(int i=0;i<len;i++) {
        int k=node->lo+i; if(!c->seq[k]) return;
        seq[i]=c->seq[k]; ss[i]=s->partner[k]<0?'.':s->partner[k]>k?'(':')';
        if(s->partner[k]>=0 && (s->partner[k]<node->lo || s->partner[k]>node->hi)) return;
    }
    EnergyCache *cached=NULL;
    for(int k=0;k<energy_count;k++) if(!strcmp(energy_cache[k].seq,seq) && !strcmp(energy_cache[k].ss,ss)) { cached=&energy_cache[k]; st->energy_cache_hits++; break; }
    if(!cached) {
        if(energy_count==energy_budget) { st->energy_budget_exhaustions++; return; }
        cached=&energy_cache[energy_count++]; strcpy(cached->seq,seq); strcpy(cached->ss,ss);
        char output[32768]; st->energy_calls++; double started=gl_now();
        bool evaluated=eval_verbose(seq,ss,output,sizeof(output),energy_timeout); st->energy_ms+=gl_now()-started;
        if(evaluated) {
            char *save=NULL; bool external_found=false,total_found=false; double external=0,full=0;
            for(char *line=strtok_r(output,"\n",&save);line;line=strtok_r(NULL,"\n",&save)) {
                if(!strncmp(line,"External loop",13)) { const char *colon=strrchr(line,':'); if(colon && sscanf(colon+1,"%lf",&external)==1) external_found=true; }
                char target[GL_MAX+1]; if(sscanf(line,"%2048s (%lf)",target,&full)==2 && !strcmp(target,ss)) total_found=true;
            }
            cached->ok=external_found && total_found && isfinite(external) && isfinite(full);
            if(cached->ok) { cached->full=full; cached->internal=full-external/100.0; }
        }
    }
    if(cached->ok) {
        c->energy_known=true; c->energy_context=node->type==STEM?1:2;
        c->energy=node->type==STEM?cached->internal:cached->full;
    }
}
struct json_object *thermodynamics_decomposition(const char *seq,const char *target,const Structure *s,double timeout) {
    struct json_object *result=json_object_new_object(),*terms=json_object_new_array(); char output[32768];
    json_object_object_add(result,"terms",terms);
    if(!eval_verbose(seq,target,output,sizeof(output),timeout)) { gl_json_s(result,"status","UNAVAILABLE"); return result; }
    char *save=NULL; double sum=0,total=0; bool found_total=false,parsed=true;
    for(char *line=strtok_r(output,"\n",&save);line;line=strtok_r(NULL,"\n",&save)) {
        char ss[GL_MAX+1];
        if(sscanf(line,"%2048s (%lf)",ss,&total)==2 && !strcmp(ss,target)) found_total=true;
        char *colon=strrchr(line,':'); if(!colon) continue;
        double energy; if(sscanf(colon+1,"%lf",&energy)!=1 || !isfinite(energy)) { parsed=false; continue; }
        int id=-1,left=0,right=0;
        if(!strncmp(line,"External loop",13)) id=1;
        else {
            char *paren=strchr(line,'(');
            if(paren && sscanf(paren,"( %d, %d)",&left,&right)==2 && left>=1 && right<=s->n && left<right && s->partner[left-1]==right-1) {
                int stem=s->owner[left-1];
                id=(left<s->n && s->partner[left]==right-2)?stem:s->nodes[stem].first_child;
            }
        }
        if(id<0) { parsed=false; continue; }
        struct json_object *t=json_object_new_object(); gl_json_i(t,"component",id);
        *colon=0; gl_json_s(t,"viennarna_term",line); gl_json_d(t,"kcal_mol",energy/100.0);
        json_object_array_add(terms,t); sum+=energy/100.0;
    }
    gl_json_d(result,"sum_kcal_mol",sum);
    gl_json_s(result,"status",parsed && found_total && isfinite(total) && sum-total<0.02 && total-sum<0.02?"EXACT_LOCAL_DECOMPOSITION_SUM_CHECKED":"UNRECOGNIZED_OUTPUT_OR_SUM_MISMATCH");
    gl_json_s(result,"scope","RNAeval verbose loop terms with full sequence interfaces; stacks belong to stems; closing loops belong to loop nodes");
    return result;
}

Ensemble thermodynamics_ensemble(const char *seq,const Structure *s,double timeout) {
    Ensemble e={0}; e.target_probability_min=1.0;
    char directory[]="/tmp/galantic-ensemble-XXXXXX";
    if(!mkdtemp(directory)) return e;
    const char *bin=getenv("RNAFOLD_BIN"); if(!bin || !*bin) bin="RNAfold";
    char *const args[]={(char *)bin,"--partfunc","--noPS","--dangles=2","--temp=37",NULL};
    char output[32768];
    if(!execute(bin,args,seq,output,sizeof(output),timeout,directory)) { rmdir(directory); return e; }
    char *save=NULL;
    for(char *line=strtok_r(output,"\n",&save);line;line=strtok_r(NULL,"\n",&save)) {
        char ss[GL_MAX+1]; double energy;
        if(sscanf(line,"%2048s (%lf)",ss,&energy)==2 && strlen(ss)==(size_t)s->n && isfinite(energy)) {
            bool valid=true; int depth=0;
            for(int i=0;i<s->n;i++) {
                if(ss[i]=='(') depth++; else if(ss[i]==')') { if(--depth<0) valid=false; }
                else if(ss[i]!='.') valid=false;
            }
            if(valid && depth==0) { strcpy(e.mfe.structure,ss); e.mfe.energy=energy; e.mfe.ok=true; }
        }
        char *bracket=strchr(line,'[');
        if(bracket) { char *end=strchr(bracket+1,']'); if(end) { *end=0; char *ep=NULL; double value=strtod(bracket+1,&ep); if(ep!=bracket+1 && isfinite(value)) e.ensemble_energy=value; } }
        char *frequency=strstr(line,"frequency of mfe structure in ensemble ");
        if(frequency) {
            frequency+=strlen("frequency of mfe structure in ensemble ");
            char *end=NULL; double value=strtod(frequency,&end); if(end!=frequency && isfinite(value)) e.mfe_frequency=value;
            char *diversity=strstr(line,"ensemble diversity ");
            if(diversity) { diversity+=strlen("ensemble diversity "); value=strtod(diversity,&end); if(end!=diversity && isfinite(value)) e.diversity=value; }
        }
    }
    char dot_path[256]; snprintf(dot_path,sizeof(dot_path),"%s/dot.ps",directory);
    FILE *dot=fopen(dot_path,"r"); double probabilities[GL_MAX]={0};
    if(dot) {
        char line[512],token[32]; int i,j; double root_probability;
        while(fgets(line,sizeof(line),dot)) if(sscanf(line,"%d %d %lf %31s",&i,&j,&root_probability,token)==4 &&
            !strcmp(token,"ubox") && i>=1 && j>i && j<=s->n && root_probability>=0 && isfinite(root_probability)) {
            double probability=root_probability*root_probability;
            if(s->partner[i-1]==j-1) probabilities[i-1]=probability;
            else {
                e.non_target_probability_sum+=probability;
                if(probability>e.max_non_target_probability) {
                    e.max_non_target_probability=probability; e.max_non_target_left=i-1; e.max_non_target_right=j-1;
                }
                int at=e.non_target_pair_count;
                if(at>GL_TOP_PAIRS) at=GL_TOP_PAIRS;
                if(at==GL_TOP_PAIRS && probability<=e.non_target_pairs[at-1].probability) continue;
                if(at<GL_TOP_PAIRS) e.non_target_pair_count++;
                else at=GL_TOP_PAIRS-1;
                while(at>0 && e.non_target_pairs[at-1].probability<probability) {
                    e.non_target_pairs[at]=e.non_target_pairs[at-1]; at--;
                }
                e.non_target_pairs[at]=(PairProbability){.left=i-1,.right=j-1,.probability=probability};
            }
        }
        fclose(dot); unlink(dot_path);
    }
    rmdir(directory);
    if(e.mfe.ok && dot) {
        e.target_probability_min=1.0;
        for(int i=0;i<s->n;i++) if(s->partner[i]>i) {
            double probability=probabilities[i]; e.target_probability_sum+=probability;
            if(probability<e.target_probability_min) e.target_probability_min=probability;
            if(probability>=0.5) e.target_probability_ge_half++;
            e.target_pair_count++;
        }
        if(e.target_pair_count) e.target_probability_mean=e.target_probability_sum/e.target_pair_count;
        e.ok=true;
    }
    return e;
}
