#include "galantic.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void puzzle(Puzzle *p,const char *ss) {
    memset(p,0,sizeof(*p)); p->n=(int)strlen(ss); p->mut_max=p->n;
    for(int b=0;b<4;b++) p->max[b]=p->n;
    for(int k=0;k<PAIR_KINDS;k++) p->pair_max[k]=p->n/2;
    memset(p->domains,15,(size_t)p->n); memset(p->initial,'A',(size_t)p->n);
}
static void compose(Library *l,const char *ss) {
    Puzzle p; puzzle(&p,ss); Structure s; char error[256]; Stats st={0};
    assert(structure_parse(&s,ss,error,sizeof(error)));
    /* Fix both ends and a nontrivial oriented pair relation. */
    int first=-1;
    for(int i=0;i<s.n;i++) if(s.partner[i]>i) { first=i; break; }
    if(first>=0) {
        p.domains[first]=4; p.domains[s.partner[first]]=8;
        p.pair_domains[first]=1; /* GC */
    }
    for(int id=0;id<s.count;id++) {
        ConnectionPort ports[GL_PORTS]; int total=0,count;
        for(int group=0;(count=component_ports(&s,&p,NULL,id,group,ports));group++) {
            assert(count<=GL_PORTS);
            for(int i=0;i<count;i++) {
                Pair expected=s.nodes[id].interfaces[total+i];
                assert(ports[i].pair.left==expected.left && ports[i].pair.right==expected.right);
            }
            total+=count;
        }
        assert(total==s.nodes[id].interface_count);
    }
    Frontier f={.limit=8}; struct json_object *trace=json_object_new_array();
    assert(assemble(&p,&s,l,8,&f,&st,trace));
    for(int k=0;k<f.count;k++) {
        assert(constraints_complete(&p,&s,f.v[k].seq));
        for(int id=0;id<s.count;id++) assert(component_connections(&s,&p,&f.v[k],id,NULL));
        if(first>=0) assert(f.v[k].seq[first]=='G' && f.v[k].seq[s.partner[first]]=='C');
    }
    if(first>=0) {
        int id=s.owner[first]; ConnectionPort a[GL_PORTS],b[GL_PORTS];
        assert(component_ports(&s,&p,&f.v[0],id,0,a)==2);
        int count=component_ports(&s,&p,&f.v[0],a[0].neighbour,0,b),mate=-1;
        for(int i=0;i<count;i++) if(ports_compatible(&s,&a[0],&b[i])) mate=i;
        assert(mate>=0); ConnectionPort bad=b[mate];
        bad.continuation[0]++; assert(!ports_compatible(&s,&a[0],&bad));
        bad=b[mate]; bad.pair_mask=4; assert(!ports_compatible(&s,&a[0],&bad));
        bad=b[mate]; bad.domains[0]=1; assert(!ports_compatible(&s,&a[0],&bad));
        bad=b[mate]; bad.neighbour=-1; assert(!ports_compatible(&s,&a[0],&bad));
        bad=b[mate]; bad.role=a[0].role; assert(!ports_compatible(&s,&a[0],&bad));
        bad=b[mate]; bad.pair.left++; assert(!ports_compatible(&s,&a[0],&bad));
        /* A corrupt seam cannot reach the CSP or RNAeval. */
        s.nodes[id].interfaces[0].right--;
        Stats rejected={0}; Frontier none={.limit=8};
        assert(!assemble(&p,&s,l,8,&none,&rejected,trace));
        assert(rejected.interface_rejections==1 && rejected.energy_calls==0 && rejected.variants==0);
    }
    free(f.v); json_object_put(trace); structure_free(&s);
}
int main(void) {
    Library l; char error[256]; assert(library_open(&l,"data/galantic.glb",0,error,sizeof(error)));
    thermodynamics_configure(0,1);
    const char *cases[]={".....","(...)" ,"((...))", "((..((...))..))",
        "((.((...))))", "((..((...))..((...))..))",
        "((..((..((...))..((...))..))..((...))..))",
        "((..(...)..(...)..(...)..(...)..(...)..))", "(...)(...)(...)(...)(...)"};
    for(size_t k=0;k<sizeof(cases)/sizeof(*cases);k++) compose(&l,cases[k]);
    /* Equivalence filtering must preserve every sampled output, with exact
     * sequence identity checked independently of the schedule comparison. */
    for(size_t k=0;k<sizeof(cases)/sizeof(*cases);k++) {
        Puzzle p; puzzle(&p,cases[k]); Structure s; assert(structure_parse(&s,cases[k],error,sizeof(error)));
        for(int id=1;id<s.count;id++) {
            Template all[64],unique[64];
            int n=library_query(&l,s.nodes[id].type,s.nodes[id].count,all,64,NULL);
            int m=0;
            for(int a=0;a<n;a++) {
                bool alias=false;
                for(int b=0;b<m;b++) if(templates_equivalent(&all[a],&unique[b],&s.nodes[id])) alias=true;
                if(!alias) unique[m++]=all[a];
            }
            for(int variant=0;variant<3;variant++) {
                Construction seed={0};
                /* Domain restriction and a partial assignment test fallbacks. */
                for(int i=0;i<p.n;i++) p.domains[i]=variant==1?11:15;
                if(variant==2) seed.seq[0]='G';
                for(int a=0;a<n;a++) {
                    Construction old; if(!template_instantiate(&all[a],&s.nodes[id],&p,&s,&seed,&old,NULL)) continue;
                    bool found=false;
                    for(int b=0;b<m;b++) { Construction next;
                        if(template_instantiate(&unique[b],&s.nodes[id],&p,&s,&seed,&next,NULL) &&
                           !memcmp(old.seq,next.seq,sizeof(old.seq))) { found=true; break; }
                    }
                    assert(found);
                }
            }
        }
        structure_free(&s);
    }
    library_close(&l);
    puts("PASS: nine compositions, double helices, nested/high-degree junctions, domains/indices, six incompatible seams, pre-energy rejection, v1 schedule equivalence");
}
