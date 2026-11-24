#include "galantic.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void puzzle(Puzzle *p,const char *ss) {
    memset(p,0,sizeof(*p)); p->n=(int)strlen(ss); p->mut_max=p->n;
    memset(p->domains,15,(size_t)p->n); memset(p->initial,'A',(size_t)p->n);
    for(int k=0;k<4;k++) p->max[k]=p->n;
    for(int k=0;k<3;k++) p->pair_max[k]=p->n/2;
}
static void valid(const Puzzle *p,const Structure *s,const Construction *c) {
    Domains d; assert(construction_domains(p,s,c,&d,NULL));
    for(int i=0;i<s->n;i++) if(s->partner[i]>i && c->seq[i]) {
        int z=0; while(z<6 && (c->seq[i]!=gl_pairs[z][0] || c->seq[s->partner[i]]!=gl_pairs[z][1])) z++;
        assert(z<6 && (!p->pair_domains[i] || (p->pair_domains[i]&(1<<z))));
    }
}
static void families(Library *l,const char *ss,ComponentType type) {
    Puzzle p; puzzle(&p,ss); Structure s; char error[256];
    assert(structure_parse(&s,ss,error,sizeof(error)));
    int id=-1; for(int k=1;k<s.count;k++) if(s.nodes[k].type==type) { id=k; break; }
    assert(id>=0); const Component *n=&s.nodes[id];
    Construction seed={0},local[8],old[64]; Template ts[64];
    int nt=library_query(l,type,n->count,ts,64,NULL),no=0;
    for(int k=0;k<nt;k++) if(template_instantiate(&ts[k],n,&p,&s,&seed,&old[no],NULL)) no++;
    Stats st={0}; int count=component_local_candidates(l,n,&p,&s,&seed,false,local,8,&st),novel=0;
    assert(count>1);
    for(int k=0;k<count;k++) {
        valid(&p,&s,&local[k]); bool seen=false;
        for(int j=0;j<no;j++) if(!memcmp(local[k].seq,old[j].seq,GL_MAX+1)) seen=true;
        novel+=!seen;
        for(int j=0;j<k;j++) assert(memcmp(local[k].seq,local[j].seq,GL_MAX+1));
    }
    assert(novel>0);
    structure_free(&s);
}
static void greedy_gap(Library *l) {
    const char *ss="((((((....))))))"; Puzzle p; puzzle(&p,ss);
    Structure s; char error[256]; assert(structure_parse(&s,ss,error,sizeof(error)));
    memcpy(p.initial,"GUACGUACGUACGUAC",17); p.mut_min=p.mut_max=9;
    int bases[]={7,4,3,2},pairs[]={3,1,2},masks[]={25,39,62,58,53,46};
    p.pair_constraints=true;
    for(int k=0;k<4;k++) p.min[k]=p.max[k]=bases[k];
    for(int k=0;k<3;k++) p.pair_min[k]=p.pair_max[k]=pairs[k];
    for(int k=0;k<6;k++) p.pair_domains[k]=(uint8_t)masks[k];
    Construction seed={0},out[8]; for(int i=6;i<10;i++) seed.seq[i]='A';
    Template ts[64]; int nt=library_query(l,STEM,12,ts,64,NULL);
    for(int k=0;k<nt;k++) assert(!template_instantiate(&ts[k],&s.nodes[2],&p,&s,&seed,&out[0],NULL));
    Stats st={0}; int count=component_local_candidates(l,&s.nodes[2],&p,&s,&seed,true,out,8,&st);
    assert(count>0 && st.local_csp_pruned>0 && st.fallback_successes==1);
    for(int k=0;k<count;k++) { valid(&p,&s,&out[k]); assert(constraints_complete(&p,&s,out[k].seq)); }
    /* A fixed endpoint is immutable even when its partner must be built. */
    seed.seq[0]=out[0].seq[0]; st=(Stats){0};
    assert(component_local_candidates(l,&s.nodes[2],&p,&s,&seed,true,out,8,&st));
    assert(out[0].seq[0]==seed.seq[0]);
    uint64_t budget=l->local_nodes; l->local_nodes=1; st=(Stats){0};
    assert(!component_local_candidates(l,&s.nodes[2],&p,&s,&seed,true,out,8,&st));
    assert(st.local_csp_nodes==1 && st.local_budget_exhaustions>0); l->local_nodes=budget;
    structure_free(&s);
}
static int energy_budget;
static void replay(Library *l,const char *ss,int limit,bool restricted) {
    Puzzle p; puzzle(&p,ss); Structure s; char error[256]; Stats a={0},b={0};
    assert(structure_parse(&s,ss,error,sizeof(error)));
    if(restricted) {
        /* Ban GC in all future states, plus a global GC maximum of zero. */
        p.pair_constraints=true; p.pair_max[PAIR_GC]=0;
        for(int i=0;i<p.n;i++) if(s.partner[i]>i) p.pair_domains[i]=60;
    }
    Frontier x={.limit=limit},y={.limit=limit}; struct json_object *trace=json_object_new_array();
    l->disable_instantiation_cache=false;
    thermodynamics_configure(energy_budget,1);
    bool ax=assemble(&p,&s,l,limit,&x,&a,trace);
    l->disable_instantiation_cache=true;
    thermodynamics_configure(energy_budget,1);
    bool by=assemble(&p,&s,l,limit,&y,&b,trace);
    assert(ax==by && x.count==y.count);
    for(int k=0;k<x.count;k++) {
        assert(!memcmp(&x.v[k],&y.v[k],sizeof(Construction)));
        assert(constraints_complete(&p,&s,x.v[k].seq)); valid(&p,&s,&x.v[k]);
    }
    assert(a.truncated==b.truncated && a.duplicates==b.duplicates && a.energy_calls==b.energy_calls);
    if(restricted) assert(a.equivalent_instantiations_reused>0);
    free(x.v); free(y.v); json_object_put(trace); structure_free(&s);
    l->disable_instantiation_cache=false;
}
int main(void) {
    Library l; char error[256]; assert(library_open(&l,"data/galantic.glb",0,error,sizeof(error)));
    thermodynamics_configure(0,1);
    families(&l,"((((....))))",STEM);
    families(&l,"((....))",HAIRPIN);
    families(&l,"((..((....))...))",INTERNAL_LOOP);
    families(&l,"((..((....))..((....))..))",MULTILOOP);
    greedy_gap(&l);
    const char *cases[]={"(...)" ,"((....))", "((..((....))...))", "((..((....))..((....))..))"};
    for(int mode=0;mode<=2;mode++) {
        l.local_mode=mode;
        int limits[]={1,4,16,32};
        for(int j=0;j<4;j++) for(int k=0;k<4;k++) replay(&l,cases[k],limits[j],true);
    }
    l.local_mode=2;
    energy_budget=32;
    replay(&l,"((....))",4,true);
    energy_budget=0;
    /* Zero records remain a valid GLB v1; local assembly never invokes factory. */
    char path[]="/tmp/galantic-local-empty-XXXXXX"; int fd=mkstemp(path); assert(fd>=0); close(fd);
    assert(library_write(path,NULL,0,128,error,sizeof(error)));
    Library empty; assert(library_open(&empty,path,0,error,sizeof(error))); unlink(path);
    empty.local_nodes=(uint64_t)(GL_MAX+1)*3;
    replay(&empty,"((..((....))..((....))..))",8,false);
    char maximum[GL_MAX+1]; memset(maximum,'.',GL_MAX); maximum[GL_MAX]=0;
    Puzzle p; puzzle(&p,maximum); Structure s;
    assert(structure_parse(&s,maximum,error,sizeof(error)));
    Construction seed={0},out[8]; Stats st={0};
    int count=component_local_candidates(&empty,&s.nodes[1],&p,&s,&seed,true,out,8,&st);
    assert(count>1 && st.local_csp_nodes<=empty.local_nodes);
    for(int k=0;k<count;k++) assert(constraints_complete(&p,&s,out[k].seq));
    structure_free(&s);
    library_close(&empty); library_close(&l);
    puts("PASS: new stem/hairpin/internal/junction sequences, greedy failure recovered by backtracking, oriented domains and quotas, fixed endpoint, bounded failure, ordered cache replay at four beam sizes in three modes, zero-template composition");
}
