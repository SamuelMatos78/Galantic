#include "galantic.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void setup(Puzzle *p,Structure *s,const char *ss) {
    memset(p,0,sizeof(*p)); char error[160];
    assert(structure_parse(s,ss,error,sizeof(error)));
    p->n=s->n; strcpy(p->target,ss); memset(p->initial,'A',(size_t)p->n);
    memset(p->domains,15,(size_t)p->n); p->mut_max=p->n; p->pair_constraints=true;
    for(int b=0;b<4;b++) p->max[b]=p->n;
    int count=0; for(int i=0;i<s->n;i++) count+=s->partner[i]>i;
    for(int k=0;k<PAIR_KINDS;k++) p->pair_max[k]=count;
}
static bool propagate(const Puzzle *p,const Structure *s,Domains *d) {
    memcpy(d->d,p->domains,(size_t)p->n); return constraints_propagate(p,s,d,NULL);
}
static void sequence(const Structure *s,const int *options,char *seq) {
    memset(seq,'A',(size_t)s->n); seq[s->n]=0; int pair=0;
    for(int i=0;i<s->n;i++) if(s->partner[i]>i) {
        seq[i]=gl_pairs[options[pair]][0]; seq[s->partner[i]]=gl_pairs[options[pair]][1]; pair++;
    }
}
static uint32_t rng=0x98765432;
static uint32_t random32(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static void enumerate(const Puzzle *p,const Structure *s,int pos,int counts[3],uint8_t *selected,uint8_t *supports) {
    if(pos==s->n) {
        for(int k=0;k<3;k++) if(counts[k]<p->pair_min[k] || counts[k]>p->pair_max[k]) return;
        for(int i=0;i<s->n;i++) supports[i]|=selected[i];
        return;
    }
    if(s->partner[pos]<pos) { enumerate(p,s,pos+1,counts,selected,supports); return; }
    /* Independent mapping of the six orientation options to AU/GU/GC. */
    static const int kind[6]={2,2,0,0,1,1};
    for(int k=0;k<6;k++) if((p->pair_domains[pos]&(1<<k)) &&
        (p->domains[pos]&(1<<gl_base(gl_pairs[k][0]))) && (p->domains[s->partner[pos]]&(1<<gl_base(gl_pairs[k][1])))) {
        selected[pos]=1<<k; counts[kind[k]]++;
        enumerate(p,s,pos+1,counts,selected,supports); counts[kind[k]]--;
    }
    selected[pos]=0;
}
int main(void) {
    const int kind[6]={PAIR_GC,PAIR_GC,PAIR_AU,PAIR_AU,PAIR_GU,PAIR_GU};
    for(int k=0;k<6;k++) {
        Puzzle p; Structure s; Domains d; setup(&p,&s,"(...)");
        int options[]={k}; char seq[GL_MAX+1]; sequence(&s,options,seq);
        for(int i=0;i<s.n;i++) p.domains[i]=(uint8_t)(1<<gl_base(seq[i]));
        p.pair_min[kind[k]]=1;
        assert(propagate(&p,&s,&d)); assert(d.pairs[0]==(1<<k));
        int counts[3]; target_pair_counts(&s,seq,counts);
        assert(counts[kind[k]]==1 && counts[0]+counts[1]+counts[2]==1);
        assert(constraints_complete(&p,&s,seq));
        p.pair_min[(kind[k]+1)%3]=1; assert(!propagate(&p,&s,&d));
        assert(!constraints_complete(&p,&s,seq)); structure_free(&s);
    }
    Puzzle p; Structure s; Domains d; setup(&p,&s,"(((((((.....)))))))");
    p.pair_min[PAIR_AU]=p.pair_min[PAIR_GU]=1; p.pair_max[PAIR_GC]=5;
    int five_gc[]={0,1,0,1,0,2,4},four_gc[]={0,1,0,1,2,3,4},two_gu[]={0,1,0,1,2,4,5},bad[]={0,0,0,0,0,0,2};
    char seq[GL_MAX+1];
    sequence(&s,five_gc,seq); assert(constraints_complete(&p,&s,seq));
    sequence(&s,four_gc,seq); assert(constraints_complete(&p,&s,seq));
    sequence(&s,two_gu,seq); assert(constraints_complete(&p,&s,seq));
    sequence(&s,bad,seq); assert(!constraints_complete(&p,&s,seq));
    p.pair_min[PAIR_AU]=4; p.pair_min[PAIR_GU]=4; assert(!propagate(&p,&s,&d)); structure_free(&s);

    setup(&p,&s,"(...)"); p.pair_max[PAIR_GU]=0;
    assert(propagate(&p,&s,&d));
    /* AU/GC allowed, GU removed, even though both projected base domains are
     * still AUGC. The six-bit relation must survive projection/instantiation. */
    assert(d.d[0]==15 && d.d[4]==15 && d.pairs[0]==15);
    Template t={.type=STEM,.seed=4,.domain=15,.pair_mask=63,.interface_model=1,.min_len=2,.max_len=GL_MAX};
    Construction empty={0},made; Stats stats={0};
    assert(template_instantiate(&t,&s.nodes[2],&p,&s,&empty,&made,&stats));
    assert(made.pair_counts[PAIR_GU]==0);
    p.constraint_count=1; p.constraints[0]=(Constraint){.kind=CT_PAIR_MIN,.pair_type=PAIR_AU,.base=-1,.limit=1};
    strcpy(p.constraints[0].name,"AU"); p.pair_min[PAIR_AU]=1;
    int gu[]={4}; sequence(&s,gu,seq);
    struct json_object *report=constraints_json(&p,&s,seq,NULL),*row=json_object_array_get_idx(report,0),*status=NULL,*observed=NULL;
    assert(json_object_object_get_ex(row,"status",&status) && !strcmp(json_object_get_string(status),"VIOLATED"));
    assert(json_object_object_get_ex(row,"observed",&observed) && json_object_get_int(observed)==0); json_object_put(report); structure_free(&s);

    setup(&p,&s,"((..((...))..))"); int nested[]={0,2,4,1}; sequence(&s,nested,seq);
    Construction nested_state={0}; strcpy(nested_state.seq,seq); compatibility_measure(&nested_state,&s);
    assert(nested_state.pair_counts[PAIR_AU]==1 && nested_state.pair_counts[PAIR_GU]==1 && nested_state.pair_counts[PAIR_GC]==2);
    int interfaces=0; for(int i=0;i<s.count;i++) interfaces+=s.nodes[i].interface_count;
    assert(interfaces>4); structure_free(&s);

    setup(&p,&s,"(..)"); Frontier f={.limit=2};
    Construction a={0},b={0},c={0}; strcpy(a.seq,"AGUU"); strcpy(b.seq,"AUGU"); strcpy(c.seq,"GAUU");
    compatibility_measure(&a,&s); compatibility_measure(&b,&s); compatibility_measure(&c,&s);
    a.pair_counts_relevant=b.pair_counts_relevant=c.pair_counts_relevant=7;
    assert(!memcmp(a.counts,c.counts,sizeof(a.counts)) && memcmp(a.pair_counts,c.pair_counts,sizeof(a.pair_counts)));
    frontier_add(&f,&a,&stats); frontier_add(&f,&b,&stats); frontier_add(&f,&c,&stats);
    assert(f.count==2);
    assert(f.v[0].pair_counts[PAIR_GU]+f.v[1].pair_counts[PAIR_GU]==1);
    int duplicates=(int)stats.duplicates; frontier_add(&f,&c,&stats); assert(stats.duplicates==(uint64_t)duplicates+1);
    free(f.v); structure_free(&s);

    for(int trial=0;trial<3000;trial++) {
        int count=1+(int)(random32()%4); char ss[9]={0};
        for(int k=0;k<count;k++) { ss[2*k]='('; ss[2*k+1]=')'; }
        setup(&p,&s,ss);
        for(int i=0;i<s.n;i++) { p.domains[i]=(uint8_t)(1+random32()%15); if(s.partner[i]>i) p.pair_domains[i]=(uint8_t)(1+random32()%63); }
        if(trial%2) for(int k=0;k<3;k++) { p.pair_min[k]=(int)(random32()%(count+2)); p.pair_max[k]=(int)(random32()%(count+2)); }
        int counts[3]={0}; uint8_t selected[GL_MAX]={0},support[GL_MAX]={0};
        enumerate(&p,&s,0,counts,selected,support); bool possible=support[0]!=0;
        assert(propagate(&p,&s,&d)==possible);
        if(possible) for(int i=0;i<s.n;i++) if(s.partner[i]>i) assert(d.pairs[i]==support[i]);
        structure_free(&s);
    }
    puts("PASS: oriented pairs, inclusive quotas, locks, impossible/shared capacity, pair relations, nested counting, final violations, frontier strata; 3,000 pair-flow vs exhaustive support checks");
    return 0;
}
