#include "galantic.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>

static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint64_t u64(const uint8_t *p) { return u32(p)|((uint64_t)u32(p+4)<<32); }
static void w32(uint8_t *p,uint32_t v) { for(int k=0;k<4;k++) p[k]=(uint8_t)(v>>(8*k)); }
static void w64(uint8_t *p,uint64_t v) { for(int k=0;k<8;k++) p[k]=(uint8_t)(v>>(8*k)); }
static uint32_t checksum(const uint8_t *p,size_t n) {
    uint32_t crc=~0u;
    for(size_t i=0;i<n;i++) {
        crc^=i>=112 && i<116?0:p[i];
        for(int k=0;k<8;k++) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));
    }
    return ~crc;
}
bool template_valid(const Template *t) {
    if(t->type<UNPAIRED_REGION || t->type>=GL_TYPES || t->policy>2 || t->domain!=15 ||
       t->pair_mask!=63 || t->interface_model!=1 || !t->max_len || t->max_len>GL_MAX) return false;
    if(t->type==STEM) return t->seed<6 && t->min_len==2 && t->order==0;
    int seen=0; for(int b=0;b<4;b++) seen|=1<<((t->order>>(2*b))&3);
    return seen==15 && t->seed==0 && t->min_len==0 && t->policy<2;
}
bool library_record(const Library *l,uint32_t index,Template *t) {
    if(index>=l->count) return false;
    const uint8_t *p=l->map+GL_HEADER+(size_t)index*GL_RECORD;
    *t=(Template){.type=p[0],.policy=p[1],.seed=p[2],.order=p[3],.domain=p[4],.pair_mask=p[5],.interface_model=p[6],
        .min_len=(uint16_t)(p[8]|p[9]<<8),.max_len=(uint16_t)(p[10]|p[11]<<8),.id=u32(p+12)};
    return p[7]==0 && template_valid(t);
}
bool library_open(Library *l,const char *path,uint64_t cache_bytes,char *error,size_t cap) {
    memset(l,0,sizeof(*l)); l->fd=-1;
    l->fd=open(path,O_RDONLY); struct stat st;
    if(l->fd<0 || fstat(l->fd,&st) || st.st_size<(off_t)GL_HEADER || (uint64_t)st.st_size>GL_HEADER+400u*GL_RECORD) goto fail;
    l->size=(size_t)st.st_size;
    l->map=mmap(NULL,l->size,PROT_READ,MAP_PRIVATE,l->fd,0);
    if(l->map==MAP_FAILED) { l->map=NULL; goto fail; }
    const uint8_t *h=l->map;
    if(memcmp(h,"GLNTLIB1",8) || u32(h+8)!=1 || u32(h+12)!=1 || u32(h+16)!=0 ||
       u32(h+20)!=GL_HEADER || u32(h+28)!=GL_RECORD || u64(h+32)!=l->size ||
       u32(h+112)!=checksum(h,l->size) || u32(h+116)!=1 || u64(h+120)!=0) goto fail;
    l->count=u32(h+24); l->budget=u64(h+40);
    if(GL_HEADER+(uint64_t)l->count*GL_RECORD!=l->size || l->size>l->budget || l->count>400) goto fail;
    uint32_t used=0;
    for(int type=0;type<GL_TYPES;type++) {
        l->start[type]=u32(h+48+8*type); l->counts[type]=u32(h+52+8*type);
        if(l->start[type]!=used || l->counts[type]>l->count-used || l->counts[type]>(type==STEM?18u:type==ROOT?0u:48u)) goto fail;
        for(uint32_t j=0;j<l->counts[type];j++) {
            Template t;
            if(!library_record(l,used+j,&t) || t.type!=type || t.id!=(uint32_t)(t.type*1000+t.policy*100+t.seed*24+t.order)) goto fail;
            /* Exact duplicate records are forbidden. Each bucket has <= 48 rules. */
            for(uint32_t k=0;k<j;k++) if(!memcmp(h+GL_HEADER+(used+j)*GL_RECORD,h+GL_HEADER+(used+k)*GL_RECORD,GL_RECORD)) goto fail;
        }
        used+=l->counts[type];
    }
    if(used!=l->count || l->count>400) goto fail;
    l->local_mode=2; l->local_candidates=8; l->local_nodes=4096;
    l->cache_limit=(uint32_t)(cache_bytes/sizeof(Template)>l->count?l->count:cache_bytes/sizeof(Template));
    if(l->cache_limit) l->cache=gl_alloc(l->cache_limit*sizeof(Template));
    return true;
fail:
    snprintf(error,cap,"biblioteca ausente, danificada ou incompativel: %s",path); library_close(l); return false;
}
void library_close(Library *l) {
    free(l->cache); if(l->map) munmap((void *)l->map,l->size); if(l->fd>=0) close(l->fd);
    memset(l,0,sizeof(*l)); l->fd=-1;
}
int library_query(Library *l,ComponentType type,int length,Template *out,int cap,Stats *st) {
    double start=gl_now(); int found=0;
    if(st) st->queries++;
    for(uint32_t k=l->start[type];k<l->start[type]+l->counts[type];k++) {
        Template t; bool hit=false;
        for(uint32_t i=0;i<l->cache_count;i++) if(l->cache[i].id==u32(l->map+GL_HEADER+(size_t)k*GL_RECORD+12)) { t=l->cache[i]; hit=true; break; }
        if(st) { if(hit) st->cache_hits++; else st->cache_misses++; }
        if(!hit) {
            if(!library_record(l,k,&t)) gl_die("registro de biblioteca invalido");
            if(l->cache_limit) {
                if(l->cache_count<l->cache_limit) l->cache[l->cache_count++]=t;
                else { memmove(l->cache,l->cache+1,(l->cache_limit-1)*sizeof(Template)); l->cache[l->cache_limit-1]=t; }
            }
        }
        if(length>=t.min_len && length<=t.max_len && t.domain==15 && t.pair_mask==63 && t.interface_model==1) {
            if(found==cap) gl_die("capacidade de consulta insuficiente");
            out[found++]=t;
        }
    }
    if(st) { st->access_ms+=gl_now()-start; st->reused+=(uint64_t)found; if(!found) st->coverage_gaps++; }
    return found;
}
static int cmp(const void *a,const void *b) {
    const Template *x=a,*y=b; return x->type!=y->type?(int)x->type-y->type:x->id<y->id?-1:x->id>y->id;
}
bool library_write(const char *path,const Template *v,uint32_t count,uint64_t budget,char *error,size_t cap) {
    uint64_t size=GL_HEADER+(uint64_t)count*GL_RECORD;
    if(size>budget || count>400) { snprintf(error,cap,"orcamento insuficiente para cabecalho e registros"); return false; }
    Template *sorted=gl_alloc(count*sizeof(Template));
    if(count) memcpy(sorted,v,count*sizeof(Template));
    qsort(sorted,count,sizeof(Template),cmp);
    uint8_t *bytes=gl_alloc((size_t)size); memcpy(bytes,"GLNTLIB1",8);
    w32(bytes+8,1); w32(bytes+12,1); w32(bytes+20,GL_HEADER); w32(bytes+24,count); w32(bytes+28,GL_RECORD);
    w64(bytes+32,size); w64(bytes+40,budget); w32(bytes+116,1);
    uint32_t start=0;
    for(int type=0;type<GL_TYPES;type++) {
        uint32_t n=0; while(start+n<count && sorted[start+n].type==type) n++;
        w32(bytes+48+type*8,start); w32(bytes+52+type*8,n); start+=n;
    }
    for(uint32_t k=0;k<count;k++) {
        const Template *t=&sorted[k]; if(!template_valid(t)) gl_die("template invalido na fabrica");
        uint8_t *p=bytes+GL_HEADER+(size_t)k*GL_RECORD;
        p[0]=t->type; p[1]=t->policy; p[2]=t->seed; p[3]=t->order; p[4]=t->domain; p[5]=t->pair_mask; p[6]=t->interface_model;
        p[8]=t->min_len&255; p[9]=t->min_len>>8; p[10]=t->max_len&255; p[11]=t->max_len>>8; w32(p+12,t->id);
    }
    w32(bytes+112,checksum(bytes,(size_t)size));
    size_t plen=strlen(path)+16; char *temp=gl_alloc(plen); snprintf(temp,plen,"%s.tmp.XXXXXX",path);
    int fd=mkstemp(temp); bool ok=false;
    if(fd<0) goto done;
    size_t used=0;
    while(used<size) { ssize_t n=write(fd,bytes+used,(size_t)size-used); if(n<=0) goto close_file; used+=(size_t)n; }
    if(fsync(fd)) goto close_file;
    if(close(fd)) { fd=-1; goto done; } fd=-1;
    /* Read and verify the complete temporary artifact before replacing output. */
    Library check;
    if(!library_open(&check,temp,0,error,cap)) goto done;
    library_close(&check);
    if(rename(temp,path)) goto done;
    /* fsync the directory as well, so rename is durable on supporting filesystems. */
    char *dir=strdup(path); if(!dir) gl_die("memoria insuficiente");
    char *slash=strrchr(dir,'/'); if(slash) { if(slash==dir) slash[1]=0; else *slash=0; } else strcpy(dir,".");
    int dfd=open(dir,O_RDONLY); free(dir);
    if(dfd>=0) { if(fsync(dfd)) { close(dfd); goto done; } close(dfd); }
    ok=true; goto done;
close_file:
    close(fd); fd=-1;
done:
    if(!ok) { unlink(temp); snprintf(error,cap,"falha no salvamento atomico da biblioteca"); }
    free(bytes); free(sorted); free(temp); return ok;
}
struct json_object *library_json(const Library *l) {
    struct json_object *o=json_object_new_object(),*coverage=json_object_new_object();
    gl_json_i(o,"format_version",1); gl_json_i(o,"component_model_version",1);
    gl_json_s(o,"physical_model","NONE: sequence rules only; no cached energy or folding result");
    gl_json_i(o,"max_size_bytes",(int64_t)l->budget); gl_json_i(o,"persisted_bytes",(int64_t)l->size);
    gl_json_i(o,"templates",l->count); gl_json_i(o,"header_index_metadata_bytes",GL_HEADER);
    gl_json_i(o,"record_bytes",GL_RECORD); gl_json_s(o,"integrity","CRC32_AND_SEMANTIC_RECONSTRUCTION_PASSED");
    for(int t=1;t<GL_TYPES;t++) gl_json_i(coverage,gl_types[t],l->counts[t]);
    json_object_object_add(o,"structural_coverage_templates",coverage);
    struct json_object *reference=json_object_new_array();
    for(uint32_t k=0;k<l->count;k++) {
        Template t; library_record(l,k,&t); struct json_object *entry=json_object_new_object();
        gl_json_i(entry,"id",t.id); gl_json_s(entry,"type",gl_types[t.type]); gl_json_i(entry,"policy",t.policy);
        gl_json_i(entry,"seed",t.seed); gl_json_i(entry,"order_2bit",t.order); gl_json_i(entry,"domain",t.domain);
        gl_json_i(entry,"pair_mask",t.pair_mask); gl_json_i(entry,"interface_model",t.interface_model);
        gl_json_i(entry,"min_length",t.min_len); gl_json_i(entry,"max_length",t.max_len); json_object_array_add(reference,entry);
    }
    size_t reference_bytes=strlen(json_object_to_json_string_ext(reference,JSON_C_TO_STRING_PLAIN)); json_object_put(reference);
    gl_json_s(o,"compression_reference","measured compact JSON array of decoded rule descriptors: id,type,policy,seed,order_2bit,domain,pair_mask,interface_model,min_length,max_length; excludes JSON header, includes entire binary file");
    gl_json_i(o,"reference_json_bytes",(int64_t)reference_bytes);
    gl_json_d(o,"compression_ratio_reference_over_file",l->size?(double)reference_bytes/l->size:0);
    gl_json_s(o,"loss","NONE; parameterized rules, 2-bit preferred base order, 4-bit domain, 6-bit pair domain");
    return o;
}
