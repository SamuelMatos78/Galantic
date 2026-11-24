#include "galantic.h"
#include <string.h>

/* Exact lower-bound circulation over the 15 possible domain masks, not 4^N.
 * 0=S, 1..15=domain groups, 16..19=bases, 20=T, 21=SS,22=TT. */
static void edge(int a[23][23],int demand[23],int u,int v,int lo,int hi) {
    a[u][v]+=hi-lo; demand[u]-=lo; demand[v]+=lo;
}
static bool assignment_feasible(int n,const uint8_t *domains,const int lower[4],const int upper[4]) {
    int groups[16]={0},a[23][23]={{0}}, demand[23]={0};
    for(int i=0;i<n;i++) { if(!domains[i] || domains[i]>15) return false; groups[domains[i]]++; }
    for(int m=1;m<16;m++) if(groups[m]) {
        edge(a,demand,0,m,groups[m],groups[m]);
        for(int b=0;b<4;b++) if(m&(1<<b)) edge(a,demand,m,16+b,0,groups[m]);
    }
    for(int b=0;b<4;b++) {
        if(lower[b]>upper[b] || lower[b]>n) return false;
        edge(a,demand,16+b,20,lower[b],upper[b]);
    }
    edge(a,demand,20,0,0,n);
    int required=0;
    for(int i=0;i<21;i++) {
        if(demand[i]>0) { a[21][i]=demand[i]; required+=demand[i]; }
        if(demand[i]<0) a[i][22]=-demand[i];
    }
    int flow=0;
    for(;;) {
        int parent[23],q[23],h=0,t=0; for(int i=0;i<23;i++) parent[i]=-1;
        parent[21]=21; q[t++]=21;
        while(h<t && parent[22]<0) {
            int u=q[h++]; for(int v=0;v<23;v++) if(parent[v]<0 && a[u][v]>0) { parent[v]=u; q[t++]=v; }
        }
        if(parent[22]<0) break;
        int f=n*4+1; for(int v=22;v!=21;v=parent[v]) if(a[parent[v]][v]<f) f=a[parent[v]][v];
        for(int v=22;v!=21;v=parent[v]) { a[parent[v]][v]-=f; a[v][parent[v]]+=f; }
        flow+=f;
    }
    return flow==required;
}
bool counts_feasible(const Puzzle *p,const Domains *d,Stats *st) {
    if(st) st->residual_tests++;
    if(assignment_feasible(p->n,d->d,p->min,p->max)) return true;
    if(st) st->residual_rejections++;
    return false;
}
static void init_pairs(const Puzzle *p,const Structure *s,Domains *d) {
    memset(d->pairs,0,sizeof(d->pairs));
    for(int i=0;i<s->n;i++) if(s->partner[i]>i) d->pairs[i]=p->pair_domains[i]?p->pair_domains[i]:63;
}
static bool pair_assignment_feasible(const Puzzle *p,const uint8_t *types,int count,Stats *st) {
    int lower[4]={p->pair_min[0],p->pair_min[1],p->pair_min[2],0};
    int upper[4]={p->pair_max[0],p->pair_max[1],p->pair_max[2],0};
    if(st) st->pair_flow_tests++;
    if(assignment_feasible(count,types,lower,upper)) return true;
    if(st) st->pair_residual_rejections++;
    return false;
}
static void reduce_pair(Domains *d,int left,uint8_t options,bool *changed,Stats *st) {
    if(options!=d->pairs[left]) {
        if(st) st->pair_options_removed+=gl_pop(d->pairs[left])-gl_pop(options);
        d->pairs[left]=options; *changed=true;
    }
}
/* The type-assignment flow is exact for target-pair quotas at current domains.
 * One unit of capacity per left endpoint, never per component/interface. */
static bool propagate_pairs(const Puzzle *p,const Structure *s,Domains *d,bool *changed,Stats *st) {
    uint8_t types[GL_MAX/2]={0}; int lefts[GL_MAX/2],count=0;
    for(int i=0;i<s->n;i++) if(s->partner[i]>i) {
        int j=s->partner[i]; uint8_t options=0,mask=0;
        for(int k=0;k<6;k++) if((d->pairs[i]&(1<<k)) &&
            (d->d[i]&(1<<gl_base(gl_pairs[k][0]))) && (d->d[j]&(1<<gl_base(gl_pairs[k][1])))) {
            options|=1<<k; mask|=1<<gl_pair_kind(gl_pairs[k][0],gl_pairs[k][1]);
        }
        reduce_pair(d,i,options,changed,st);
        if(!options) { if(st) st->pair_residual_rejections++; return false; }
        lefts[count]=i; types[count++]=mask;
    }
    if(p->pair_constraints) {
        int active=0,active_count=0;
        for(int k=0;k<PAIR_KINDS;k++) if(p->pair_min[k]>0 || p->pair_max[k]<count) { active|=1<<k; active_count++; }
        if(active_count==1) {
            int kind=0; while(!(active&(1<<kind))) kind++;
            int certain=0,possible=0;
            for(int q=0;q<count;q++) { certain+=types[q]==(1<<kind); possible+=(types[q]&(1<<kind))!=0; }
            if(certain>p->pair_max[kind] || possible<p->pair_min[kind]) {
                if(st) st->pair_residual_rejections++;
                return false;
            }
            for(int q=0;q<count;q++) if((types[q]&(1<<kind)) && types[q]!=(1<<kind)) {
                if(certain==p->pair_max[kind]) types[q]&=~(1<<kind);
                if(possible==p->pair_min[kind]) types[q]=1<<kind;
            }
            for(int q=0;q<count;q++) {
                uint8_t options=0;
                for(int k=0;k<6;k++) if((d->pairs[lefts[q]]&(1<<k)) && (types[q]&(1<<gl_pair_kind(gl_pairs[k][0],gl_pairs[k][1])))) options|=1<<k;
                reduce_pair(d,lefts[q],options,changed,st);
                if(!options) { if(st) st->pair_residual_rejections++; return false; }
            }
        } else {
        if(!pair_assignment_feasible(p,types,count,st)) return false;
        for(int q=0;q<count;q++) if(gl_pop(types[q])>1) {
            uint8_t old=types[q],keep=0;
            for(int kind=0;kind<PAIR_KINDS;kind++) if(old&(1<<kind)) {
                types[q]=1<<kind;
                if(pair_assignment_feasible(p,types,count,st)) keep|=1<<kind;
            }
            if(!keep) return false;
            types[q]=keep; uint8_t options=0;
            for(int k=0;k<6;k++) if((d->pairs[lefts[q]]&(1<<k)) && (keep&(1<<gl_pair_kind(gl_pairs[k][0],gl_pairs[k][1])))) options|=1<<k;
            reduce_pair(d,lefts[q],options,changed,st);
        }
        }
    }
    for(int q=0;q<count;q++) {
        int i=lefts[q],j=s->partner[i]; uint8_t left=0,right=0;
        for(int k=0;k<6;k++) if(d->pairs[i]&(1<<k)) { left|=1<<gl_base(gl_pairs[k][0]); right|=1<<gl_base(gl_pairs[k][1]); }
        if(left!=d->d[i] || right!=d->d[j]) {
            if(st) st->domain_bits_removed+=gl_pop(d->d[i])-gl_pop(left)+gl_pop(d->d[j])-gl_pop(right);
            d->d[i]=left; d->d[j]=right; *changed=true;
        }
    }
    return true;
}
/* Exact extrema of mutations in the count/domain assignment relaxation.
 * Groups also carry their initial base, so composition capacity and mutation
 * budget cannot independently spend the same positions. Pair correlations and
 * gaps between attainable mutation counts are not declared feasible/proven. */
static int mutation_extreme(const Puzzle *p,const Domains *d,bool maximize) {
    int group[4][16]={{0}},ids[4][16]={{0}},groups=0;
    for(int i=0;i<p->n;i++) group[gl_base(p->initial[i])][d->d[i]]++;
    for(int b=0;b<4;b++) for(int m=1;m<16;m++) if(group[b][m]) ids[b][m]=++groups;
    int base=groups+1,sink=base+4,ss=sink+1,tt=ss+1,n=tt+1;
    int capacity[69][69]={{0}},cost[69][69]={{0}},demand[69]={0};
    for(int b=0;b<4;b++) for(int mask=1;mask<16;mask++) if(group[b][mask]) {
        int id=ids[b][mask],number=group[b][mask]; demand[0]-=number; demand[id]+=number;
        for(int k=0;k<4;k++) if(mask&(1<<k)) {
            capacity[id][base+k]=number; cost[id][base+k]=(k!=b)*(maximize?-1:1); cost[base+k][id]=-cost[id][base+k];
        }
    }
    for(int b=0;b<4;b++) {
        if(p->min[b]>p->max[b]) return -1;
        capacity[base+b][sink]=p->max[b]-p->min[b]; demand[base+b]-=p->min[b]; demand[sink]+=p->min[b];
    }
    capacity[sink][0]=p->n; int required=0;
    for(int i=0;i<ss;i++) { if(demand[i]>0) { capacity[ss][i]=demand[i]; required+=demand[i]; } else capacity[i][tt]=-demand[i]; }
    int flow=0,total=0;
    for(;;) {
        int distance[69],parent[69];
        for(int i=0;i<n;i++) { distance[i]=1000000; parent[i]=-1; } distance[ss]=0;
        for(int round=0;round<n-1;round++) {
            bool changed=false;
            for(int u=0;u<n;u++) if(distance[u]<1000000) for(int v=0;v<n;v++)
                if(capacity[u][v]>0 && distance[v]>distance[u]+cost[u][v]) { distance[v]=distance[u]+cost[u][v]; parent[v]=u; changed=true; }
            if(!changed) break;
        }
        if(parent[tt]<0) break;
        int f=p->n*4+1;
        for(int v=tt;v!=ss;v=parent[v]) if(capacity[parent[v]][v]<f) f=capacity[parent[v]][v];
        for(int v=tt;v!=ss;v=parent[v]) { capacity[parent[v]][v]-=f; capacity[v][parent[v]]+=f; }
        flow+=f; total+=f*distance[tt];
    }
    return flow==required?(maximize?-total:total):-1;
}
static bool composition_limited(const Puzzle *p) {
    for(int b=0;b<4;b++) if(p->min[b]>0 || p->max[b]<p->n) return true;
    return false;
}
static bool quotas(const Puzzle *p,const Domains *d,Stats *st) {
    if(!composition_limited(p)) return true; /* cheap() already checked nonempty domains. */
    if(!counts_feasible(p,d,st)) return false;
    if(p->mut_min==0 && p->mut_max>=p->n) return true;
    if(st) st->mutation_flow_tests++;
    int min=mutation_extreme(p,d,false),max=mutation_extreme(p,d,true);
    if(min<0 || min>p->mut_max || max<p->mut_min) { if(st) st->residual_rejections++; return false; }
    return true;
}
static bool cheap(const Puzzle *p,const Structure *s,Domains *d,bool *changed,Stats *st) {
    if(!propagate_pairs(p,s,d,changed,st)) return false;
    int certain[4]={0},possible[4]={0},ml=0,mh=0;
    for(int i=0;i<p->n;i++) {
        uint8_t mask=d->d[i]; if(!mask) return false;
        for(int b=0;b<4;b++) { if(mask&(1<<b)) possible[b]++; if(mask==(1<<b)) certain[b]++; }
        uint8_t initial=(uint8_t)(1<<gl_base(p->initial[i]));
        ml+=!(mask&initial); mh+=!!(mask&~initial);
    }
    if(ml>p->mut_max || mh<p->mut_min) return false;
    for(int b=0;b<4;b++) if(certain[b]>p->max[b] || possible[b]<p->min[b]) return false;
    for(int i=0;i<p->n;i++) {
        uint8_t old=d->d[i],m=old,initial=(uint8_t)(1<<gl_base(p->initial[i]));
        for(int b=0;b<4;b++) {
            if(certain[b]==p->max[b] && old!=(1<<b)) m&=~(1<<b);
            if(possible[b]==p->min[b] && (old&(1<<b))) m&=1<<b;
        }
        if(ml==p->mut_max && (old&initial)) m&=initial;
        if(mh==p->mut_min && (old&~initial)) m&=~initial;
        if(!m) return false;
        if(m!=old) { d->d[i]=m; *changed=true; if(st) st->domain_bits_removed+=gl_pop(old)-gl_pop(m); }
    }
    for(int k=0;k<p->constraint_count;k++) if(p->constraints[k].kind==CT_CONSECUTIVE) {
        const Constraint *c=&p->constraints[k];
        if(c->base<0 || c->base>=4 || c->limit<=0) return false;
        int forced=0,bit=1<<c->base;
        for(int i=0;i<p->n;i++) {
            if(d->d[i]==bit) { if(++forced>=c->limit) return false; }
            else forced=0;
        }
    }
    return true;
}
bool constraints_propagate(const Puzzle *p,const Structure *s,Domains *d,Stats *st) {
    init_pairs(p,s,d);
    bool composition=composition_limited(p);
    bool changed;
    do {
        changed=false;
        if(!cheap(p,s,d,&changed,st)) return false;
        if(!quotas(p,d,st)) return false;
        /* Generalized arc consistency of count domains via exact residual flow.
         * Pair and mutation coupling remains conservative until construction. */
        for(int i=0;composition && i<p->n;i++) if(gl_pop(d->d[i])>1) {
            uint8_t old=d->d[i],keep=0;
            for(int b=0;b<4;b++) if(old&(1<<b)) {
                d->d[i]=1<<b; if(quotas(p,d,st)) keep|=1<<b;
            }
            d->d[i]=keep;
            if(!keep) return false;
            if(keep!=old) { changed=true; if(st) st->domain_bits_removed+=gl_pop(old)-gl_pop(keep); }
        }
    } while(changed);
    return true;
}
bool construction_domains(const Puzzle *p,const Structure *s,const Construction *c,Domains *d,Stats *st) {
    memcpy(d->d,p->domains,(size_t)p->n);
    init_pairs(p,s,d);
    for(int i=0;i<p->n;i++) if(c->seq[i]) {
        int b=gl_base(c->seq[i]); if(b<0) return false;
        d->d[i]&=1<<b;
    }
    bool changed;
    do { changed=false; if(!cheap(p,s,d,&changed,st)) return false; } while(changed);
    return quotas(p,d,st);
}
bool constraints_complete(const Puzzle *p,const Structure *s,const char *seq) {
    if(!seq || strlen(seq)!=(size_t)p->n) return false;
    int count[4]={0},m=0;
    for(int i=0;i<p->n;i++) {
        int b=gl_base(seq[i]); if(b<0 || !(p->domains[i]&(1<<b))) return false;
        count[b]++; m+=seq[i]!=p->initial[i];
        if(s->partner[i]>i && !gl_pair(seq[i],seq[s->partner[i]])) return false;
    }
    for(int b=0;b<4;b++) if(count[b]<p->min[b] || count[b]>p->max[b]) return false;
    int longest[4]={0},run=0,last=-1;
    for(int i=0;i<p->n;i++) {
        int b=gl_base(seq[i]); run=(b==last)?run+1:1; last=b;
        if(run>longest[b]) longest[b]=run;
    }
    for(int k=0;k<p->constraint_count;k++) if(p->constraints[k].kind==CT_CONSECUTIVE) {
        const Constraint *c=&p->constraints[k];
        if(c->base<0 || c->base>=4 || longest[c->base]>=c->limit) return false;
    }
    if(p->pair_constraints) {
        int pairs[PAIR_KINDS]; target_pair_counts(s,seq,pairs);
        for(int k=0;k<PAIR_KINDS;k++) if(pairs[k]<p->pair_min[k] || pairs[k]>p->pair_max[k]) return false;
    }
    return m>=p->mut_min && m<=p->mut_max;
}
void target_pair_counts(const Structure *s,const char *seq,int counts[PAIR_KINDS]) {
    memset(counts,0,PAIR_KINDS*sizeof(*counts));
    if(!seq) return;
    for(int i=0;i<s->n;i++) if(s->partner[i]>i) {
        int kind=gl_pair_kind(seq[i],seq[s->partner[i]]);
        if(kind>=0) counts[kind]++;
    }
}
struct json_object *constraints_json(const Puzzle *p,const Structure *s,const char *seq,
                                     const char *predicted_structure) {
    int counts[4]={0},pairs[PAIR_KINDS],m=0; bool complete=seq && strlen(seq)==(size_t)p->n;
    target_pair_counts(s,complete?seq:NULL,pairs);
    if(complete) for(int i=0;i<p->n;i++) { int b=gl_base(seq[i]); if(b<0) complete=false; else counts[b]++; m+=seq[i]!=p->initial[i]; }
    struct json_object *a=json_object_new_array();
    for(int k=0;k<p->constraint_count;k++) {
        const Constraint *c=&p->constraints[k]; struct json_object *o=json_object_new_object();
        gl_json_s(o,"name",c->name); gl_json_i(o,"limit",c->limit);
        if(c->kind==CT_SHAPE) {
            gl_json_i(o,"target_state",c->limit);
            gl_json_s(o,"scope","FULL_TARGET_BASE_PAIR_MAP");
            const char *status=!predicted_structure || !complete ? "PENDING_PHYSICAL"
                              : strlen(predicted_structure)==(size_t)p->n &&
                                !strcmp(predicted_structure,p->target) ? "SATISFIED" : "VIOLATED";
            gl_json_s(o,"status",status);
            json_object_array_add(a,o);
            continue;
        }
        bool pair_constraint=c->kind==CT_PAIR_MIN || c->kind==CT_PAIR_MAX;
        int v=pair_constraint?pairs[c->pair_type]:c->base>=0?counts[c->base]:m;
        bool minimum=c->kind==CT_MIN || c->kind==CT_MUT_MIN || c->kind==CT_PAIR_MIN;
        bool pass=minimum?v>=c->limit:v<=c->limit;
        if(c->kind==CT_CONSECUTIVE) {
            v=0;
            if(complete) for(int i=0,run=0;i<p->n;i++) {
                run=(i>0 && seq[i-1]==seq[i])?run+1:1;
                if(gl_base(seq[i])==c->base && run>v) v=run;
            }
            pass=!complete || v<c->limit;
            gl_json_s(o,"operator","<");
            gl_json_i(o,"maximum_allowed_run",c->limit-1);
            gl_json_s(o,"scope","WHOLE_SEQUENCE_LONGEST_CONSECUTIVE_RUN");
        } else if(c->kind!=CT_UNKNOWN) gl_json_s(o,"operator",minimum?">=":"<=");
        if(pair_constraint) { gl_json_s(o,"pair_type",gl_pair_names[c->pair_type]); gl_json_s(o,"scope","TARGET_PAIRS_EACH_LEFT_ENDPOINT_ONCE"); }
        gl_json_s(o,"status",c->kind==CT_UNKNOWN?"UNSUPPORTED":!complete?"INDETERMINATE":pass?"SATISFIED":"VIOLATED");
        if(complete && c->kind!=CT_UNKNOWN) gl_json_i(o,"observed",v);
        json_object_array_add(a,o);
    }
    return a;
}

/* Every deletion below is implied by domains, canonical target pairs, count
 * bounds or an exact capacity flow relaxation. Mutation coupling is interval
 * only. Failure proves no completion of this prefix; success proves nothing. */
bool constraints_necessary(const Puzzle *p,const Structure *s,const Construction *c,Domains *d,Stats *st) {
    memcpy(d->d,p->domains,(size_t)p->n);init_pairs(p,s,d);
    for(int i=0;i<p->n;i++) {
        if(p->locks[i]=='x')d->d[i]&=(uint8_t)(1<<gl_base(p->initial[i]));
        if(c->seq[i]){int b=gl_base(c->seq[i]);if(b<0)return false;d->d[i]&=(uint8_t)(1<<b);}
    }
    bool changed;
    do {changed=false;if(!cheap(p,s,d,&changed,st))return false;}while(changed);
    return !composition_limited(p) || counts_feasible(p,d,st);
}
