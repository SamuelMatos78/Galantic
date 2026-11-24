#include "galantic.h"
#include <string.h>

bool template_instantiate(const Template *t,const Component *node,const Puzzle *p,
                          const Structure *s,const Construction *in,Construction *out,Stats *st) {
    if(!template_valid(t) || t->type!=node->type || node->count<t->min_len || node->count>t->max_len) return false;
    if(!component_connections(s,p,in,node->id,st)) return false;
    *out=*in; out->energy_known=false;
    out->template_for_node[node->id]=(uint16_t)t->id; out->local_family_for_node[node->id]=0; Domains d;
    if(!construction_domains(p,s,out,&d,st)) return false;
    if(st) st->variants++;
    if(node->type==STEM) {
        for(int k=0;k<node->pair_count;k++) {
            Pair pair=node->pairs[k]; bool assigned=false;
            int preferred=t->seed;
            if(t->policy==1 && k%2) preferred^=1;
            if(t->policy==2) preferred=(preferred+k)%6;
            int choices=0;
            for(int z=0;z<6;z++) if((d.pairs[pair.left] & t->pair_mask)&(1<<z)) choices++;
            if(st) { if(choices==1) st->determined++; else st->alternatives++; }
            for(int z=0;z<6;z++) {
                int option=(preferred+z)%6;
                if(!((t->pair_mask & d.pairs[pair.left])&(1<<option))) continue;
                char a=gl_pairs[option][0],b=gl_pairs[option][1];
                if(!(d.d[pair.left]&(1<<gl_base(a))) || !(d.d[pair.right]&(1<<gl_base(b)))) continue;
                out->seq[pair.left]=a; out->seq[pair.right]=b;
                Domains next;
                if(construction_domains(p,s,out,&next,st)) {
                    d=next; assigned=true; break;
                }
            }
            if(!assigned) return false;
        }
    } else {
        for(int k=0;k<node->count;k++) {
            int pos=node->positions[k]; bool assigned=false;
            if(st) { if(gl_pop(d.d[pos])==1) st->determined++; else st->alternatives++; }
            for(int z=0;z<4;z++) {
                int index=t->policy==1?(k+z)%4:z;
                int b=(t->order>>(2*index))&3;
                if(!(d.d[pos]&(1<<b)) || !(t->domain&(1<<b))) continue;
                out->seq[pos]=gl_bases[b]; Domains next;
                if(construction_domains(p,s,out,&next,st)) { d=next; assigned=true; break; }
            }
            if(!assigned) return false;
        }
    }
    compatibility_measure(out,s); return true;
}

/* Equality of the complete preference order after deleting impossible values.
 * Puzzle domains are an upper bound for every joined CSP state; further domain
 * narrowing preserves this equality. Never compare just a greedy first value. */
static unsigned schedule(const Template *t,int k,unsigned allowed,bool paired) {
    unsigned result=0; int shift=0;
    int preferred=t->seed;
    if(paired && t->policy==1 && k%2) preferred^=1;
    if(paired && t->policy==2) preferred=(preferred+k)%6;
    for(int z=0;z<(paired?6:4);z++) {
        int index=t->policy==1?(k+z)%4:z;
        int value=paired?(preferred+z)%6:(t->order>>(2*index))&3;
        if(allowed&(1u<<value)) { result|=(unsigned)(value+1)<<shift; shift+=3; }
    }
    return result;
}
bool templates_equivalent_in_domains(const Template *a,const Template *b,const Component *n,const Puzzle *p) {
    if(a->type!=b->type || a->type!=n->type || a->domain!=b->domain ||
       a->pair_mask!=b->pair_mask || a->interface_model!=b->interface_model) return false;
    int length=n->type==STEM?n->pair_count:n->count;
    for(int k=0;k<length;k++) {
        unsigned allowed=n->type==STEM?63:15;
        if(p && n->type==STEM) {
            Pair pair=n->pairs[k]; allowed=0;
            for(int z=0;z<6;z++) if((p->pair_domains[pair.left]?p->pair_domains[pair.left]:63)&(1<<z))
                if((p->domains[pair.left]&(1<<gl_base(gl_pairs[z][0]))) &&
                   (p->domains[pair.right]&(1<<gl_base(gl_pairs[z][1])))) allowed|=1u<<z;
        } else if(p) allowed=p->domains[n->positions[k]];
        if(schedule(a,k,allowed,n->type==STEM)!=schedule(b,k,allowed,n->type==STEM)) return false;
    }
    return true;
}
bool templates_equivalent(const Template *a,const Template *b,const Component *n) {
    return templates_equivalent_in_domains(a,b,n,NULL);
}
