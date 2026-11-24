#include "galantic.h"
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

/* Finite, nonredundant policy catalog. Priority is lexicographic:
 * missing structural type, missing policy, missing preferred interface/order.
 * Each descriptor has equal cost (16 B), so round-robin coverage maximizes the
 * number of represented type/policy strata before adding order diversity. */
static int generate(Template *v) {
    int count=0;
    for(int round=0;round<48;round++) for(int type=1;type<GL_TYPES;type++) {
        Template t={.type=(uint8_t)type,.domain=15,.pair_mask=63,.interface_model=1,.max_len=GL_MAX};
        if(type==STEM) {
            if(round>=18) continue;
            t.policy=round%3; t.seed=round/3; t.min_len=2;
        } else {
            t.policy=round%2; int perm=round/2, index=0;
            for(int a=0;a<4;a++) for(int b=0;b<4;b++) if(b!=a)
                for(int c=0;c<4;c++) if(c!=a && c!=b) for(int d=0;d<4;d++) if(d!=a && d!=b && d!=c) {
                    if(index++==perm) t.order=(uint8_t)(a|(b<<2)|(c<<4)|(d<<6));
                }
        }
        t.id=(uint32_t)(type*1000+t.policy*100+t.seed*24+t.order);
        if(!template_valid(&t)) gl_die("falha na avaliacao estrutural do template");
        v[count++]=t;
    }
    return count;
}
int main(int argc,char **argv) {
    if(argc<2 || !strcmp(argv[1],"--help")) {
        puts("galantic-library build|update --max-size BYTES|MiB --output FILE [--input FILE] [--memory-budget BYTES] [--time-budget SECONDS] [--max-components N] [--strategy coverage] [--out REPORT]\ngalantic-library inspect|verify FILE"); return argc<2?2:0;
    }
    if(!strcmp(argv[1],"inspect") || !strcmp(argv[1],"verify")) {
        if(argc!=3) gl_die("inspect/verify requer caminho da biblioteca");
        Library l; char error[256]; if(!library_open(&l,argv[2],0,error,sizeof(error))) gl_die(error);
        struct json_object *o=library_json(&l); gl_output(o,NULL); json_object_put(o); library_close(&l); return 0;
    }
    bool update=!strcmp(argv[1],"update"); if(!update && strcmp(argv[1],"build")) gl_die("modo desconhecido");
    uint64_t budget=0,memory=0,max_count=400,time_ms=0;
    const char *output=NULL,*input=NULL,*report=NULL;
    for(int i=2;i<argc;i++) {
        if(i+1==argc) gl_die("opcao sem valor");
        const char *key=argv[i],*value=argv[++i];
        if(!strcmp(key,"--max-size")) budget=gl_size(value);
        else if(!strcmp(key,"--memory-budget")) memory=gl_size(value);
        else if(!strcmp(key,"--time-budget")) { time_ms=gl_size(value); if(time_ms>UINT64_MAX/1000) gl_die("tempo fora da faixa"); time_ms*=1000; }
        else if(!strcmp(key,"--max-components") || !strcmp(key,"--max-variants")) max_count=gl_size(value);
        else if(!strcmp(key,"--output")) output=value;
        else if(!strcmp(key,"--input")) input=value;
        else if(!strcmp(key,"--out")) report=value;
        else if(!strcmp(key,"--strategy")) { if(strcmp(value,"coverage")) gl_die("estrategia suportada: coverage"); }
        else gl_die("opcao desconhecida");
    }
    if(!output || budget<GL_HEADER) gl_die("--output e --max-size >= 128 sao obrigatorios");
    if(budget>INT64_MAX || memory>INT64_MAX || time_ms>INT64_MAX) gl_die("orcamento excede a faixa de relatorios de 64 bits assinados");
    if(memory) {
        struct rusage usage; getrusage(RUSAGE_SELF,&usage);
        if(memory<(uint64_t)usage.ru_maxrss*1024) gl_die("memory-budget inferior ao RSS inicial do processo");
        struct rlimit limit={(rlim_t)memory,(rlim_t)memory};
        if((uint64_t)limit.rlim_cur!=memory || setrlimit(RLIMIT_AS,&limit)) gl_die("nao foi possivel limitar memoria virtual");
    }
    double started=gl_now(); Template all[400],selected[400]; int total=generate(all),retained=0;
    uint64_t allowed=(budget-GL_HEADER)/GL_RECORD;
    if(allowed>max_count) allowed=max_count;
    Library old; char error[256]; int reused=0;
    if(update) {
        if(!library_open(&old,input?input:output,0,error,sizeof(error))) gl_die(error);
        /* Deterministically reselect union: current catalog contains every v1
         * rule. Keeping stale lower-priority rules would reduce coverage. */
        for(uint32_t i=0;i<old.count;i++) {
            Template t; library_record(&old,i,&t); bool found=false;
            for(int k=0;k<total;k++) if(all[k].id==t.id) { found=true; break; }
            if(!found) gl_die("update requer catalogo de templates compativel");
        }
        library_close(&old);
    }
    for(int k=0;k<total;k++) {
        if((uint64_t)retained>=allowed || (time_ms && gl_now()-started>=time_ms)) break;
        selected[retained++]=all[k];
    }
    if(update) {
        if(!library_open(&old,input?input:output,0,error,sizeof(error))) gl_die(error);
        for(int k=0;k<retained;k++) for(uint32_t j=0;j<old.count;j++) { Template t; library_record(&old,j,&t); if(t.id==selected[k].id) { reused++; break; } }
        library_close(&old);
    }
    if(!library_write(output,selected,(uint32_t)retained,budget,error,sizeof(error))) gl_die(error);
    Library l; if(!library_open(&l,output,0,error,sizeof(error))) gl_die(error);
    struct json_object *o=library_json(&l); gl_json_s(o,"mode",update?"UPDATE":"BUILD");
    gl_json_s(o,"selection_strategy","coverage: round-robin type, then policy, then order/interface; equal 16-byte cost");
    gl_json_i(o,"components_generated",total); gl_json_i(o,"components_retained",retained);
    gl_json_i(o,"components_discarded",total-retained); gl_json_i(o,"previous_templates_retained",reused);
    gl_json_d(o,"generation_ms",gl_now()-started);
    struct rusage usage; getrusage(RUSAGE_SELF,&usage);
    gl_json_i(o,"peak_rss_bytes",(int64_t)usage.ru_maxrss*1024); gl_json_i(o,"memory_budget_bytes",(int64_t)memory);
    gl_json_i(o,"time_budget_ms",(int64_t)time_ms);
    gl_json_s(o,"time_budget_scope","cooperative generation; integrity verification and atomic save always complete");
    gl_json_s(o,"memory_budget_scope","Linux RLIMIT_AS bounds virtual address space; peak RSS measured separately");
    gl_output(o,report); json_object_put(o); library_close(&l); return 0;
}
