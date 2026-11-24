#include "galantic.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#ifndef GL_DISABLE_TRACE
#include <fcntl.h>
#include <unistd.h>
#endif

const char *gl_types[GL_TYPES]={"ROOT","UNPAIRED_REGION","STEM","HAIRPIN","BULGE","INTERNAL_LOOP","MULTILOOP","EXTERNAL_REGION"};
const char gl_bases[5]="AUGC";
const char *gl_pairs[6]={"GC","CG","AU","UA","GU","UG"};
const char *gl_pair_names[PAIR_KINDS]={"AU","GU","GC"};
_Noreturn void gl_die(const char *s) { fprintf(stderr,"galantic: %s\n",s); exit(2); }
void *gl_alloc(size_t n) { void *p=calloc(1,n?n:1); if(!p) gl_die("memoria insuficiente"); return p; }
double gl_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000.0+t.tv_nsec/1e6; }
int gl_base(char c) { const char *p=strchr(gl_bases,c); return p && c ? (int)(p-gl_bases):-1; }
int gl_pop(uint8_t d) { int n=0; for(;d;d>>=1) n+=d&1; return n; }
bool gl_pair(char a,char b) { for(int k=0;k<6;k++) if(a==gl_pairs[k][0] && b==gl_pairs[k][1]) return true; return false; }
int gl_pair_kind(char a,char b) {
    for(int k=0;k<6;k++) if(a==gl_pairs[k][0] && b==gl_pairs[k][1]) return k<2?PAIR_GC:k<4?PAIR_AU:PAIR_GU;
    return -1;
}
uint64_t gl_size(const char *s) {
    if(!s || *s<'0' || *s>'9') gl_die("orcamento/numero invalido");
    char *e; errno=0; unsigned long long n=strtoull(s,&e,10), mult=1;
    if(errno) gl_die("orcamento fora da faixa");
    if(*e) {
        if(!strcmp(e,"KiB")) mult=1024;
        else if(!strcmp(e,"MiB")) mult=1024*1024;
        else if(!strcmp(e,"GiB")) mult=1024ULL*1024*1024;
        else gl_die("use bytes, KiB, MiB ou GiB");
    }
    if(n>UINT64_MAX/mult) gl_die("orcamento fora da faixa");
    return n*mult;
}
void gl_json_s(struct json_object *o,const char *k,const char *v) { json_object_object_add(o,k,json_object_new_string(v)); }
void gl_json_i(struct json_object *o,const char *k,int64_t v) { json_object_object_add(o,k,json_object_new_int64(v)); }
void gl_json_d(struct json_object *o,const char *k,double v) { json_object_object_add(o,k,json_object_new_double(v)); }
void gl_output(struct json_object *o,const char *path) {
    FILE *f=path?fopen(path,"w"):stdout; if(!f) gl_die("nao foi possivel abrir relatorio");
    if(fprintf(f,"%s\n",json_object_to_json_string_ext(o,JSON_C_TO_STRING_PRETTY))<0) gl_die("erro ao escrever relatorio");
    if(path && fclose(f)) gl_die("erro ao fechar relatorio");
}

#ifndef GL_DISABLE_TRACE
static FILE *trace_stream;
static uint64_t trace_limit, trace_count;
static double trace_start;

void gl_trace_init(void) {
    const char *path = getenv("GALANTIC_TRACE");
    if (!path || !*path)
        return;
    const char *limit = getenv("GALANTIC_TRACE_LIMIT");
    trace_limit = limit ? gl_size(limit) : 100000;
    if (!trace_limit || trace_limit > INT64_MAX - 1)
        gl_die("GALANTIC_TRACE_LIMIT fora da faixa");
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        gl_die("GALANTIC_TRACE requer um arquivo novo e gravável");
    trace_stream = fdopen(fd, "w");
    if (!trace_stream) {
        close(fd);
        gl_die("não foi possível abrir GALANTIC_TRACE");
    }
    trace_start = gl_now();
}

bool gl_trace_enabled(void) {
    return trace_stream && trace_count <= trace_limit;
}

void gl_trace_write(const char *stage, const char *event, struct json_object *record) {
    if (trace_count == trace_limit) {
        json_object_put(record);
        record = json_object_new_object();
        stage = "trace";
        event = "limit_reached";
    }
    gl_json_s(record, "stage", stage);
    gl_json_s(record, "event", event);
    gl_json_i(record, "ordinal", (int64_t)++trace_count);
    gl_json_d(record, "elapsed_ms", gl_now() - trace_start);
    if (fprintf(trace_stream, "%s\n", json_object_to_json_string_ext(record, JSON_C_TO_STRING_PLAIN)) < 0 ||
        fflush(trace_stream)) {
        fputs("galantic: falha na gravação do trace\n", stderr);
        fclose(trace_stream);
        trace_stream = NULL;
    }
    json_object_put(record);
}

void gl_trace_mutations(struct json_object *record, const char *before, const char *after, int n) {
    struct json_object *edits = json_object_new_array();
    for (int i = 0; i < n; i++)
        if (before[i] != after[i]) {
            struct json_object *edit = json_object_new_array();
            json_object_array_add(edit, json_object_new_int(i));
            json_object_array_add(edit, json_object_new_string_len(before + i, 1));
            json_object_array_add(edit, json_object_new_string_len(after + i, 1));
            json_object_array_add(edits, edit);
        }
    json_object_object_add(record, "mutations_0based", edits);
}
#endif
