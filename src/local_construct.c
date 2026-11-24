#include "galantic.h"
#include <stdlib.h>
#include <string.h>

/* No library query, hidden sequence database, energy assumption or beam here.
 * Variables are owned target pairs (six oriented values) or owned single bases.
 * Every decision propagates against the WHOLE partial puzzle, including quotas
 * reserved by unassigned neighbours. This is a bounded search, not a proof. */
typedef struct {
    Puzzle plan; const Structure *s; const Component *node;
    Construction trial, *out; int count, stop, vars;
    int left[GL_MAX],right[GL_MAX],order[GL_MAX][6];
    Domains *domain_stack;
    uint64_t nodes,budget; Stats *st;
} LocalCsp;

static void visit(LocalCsp *c,int depth) {
    if(c->count>=c->stop || c->nodes>=c->budget) return;
    c->nodes++; c->st->local_csp_nodes++;
    Domains *d=&c->domain_stack[depth];
    if(!construction_domains(&c->plan,c->s,&c->trial,d,c->st)) {
        c->st->local_csp_pruned++; return;
    }
    int selected=-1,size=7;
    for(int v=0;v<c->vars;v++) if(!c->trial.seq[c->left[v]] || (c->right[v]>=0 && !c->trial.seq[c->right[v]])) {
        int n=gl_pop(c->right[v]>=0?d->pairs[c->left[v]]:d->d[c->left[v]]);
        if(n<size) { selected=v; size=n; }
    }
    if(selected<0) {
        if(!component_connections(c->s,&c->plan,&c->trial,c->node->id,c->st)) return;
        for(int i=0;i<c->count;i++) if(!memcmp(c->out[i].seq,c->trial.seq,GL_MAX+1)) return;
        compatibility_measure(&c->trial,c->s);
        c->out[c->count++]=c->trial; return;
    }
    int a=c->left[selected],b=c->right[selected],n=b<0?4:6;
    uint8_t mask=b<0?d->d[a]:d->pairs[a];
    char old_a=c->trial.seq[a],old_b=b<0?0:c->trial.seq[b];
    for(int k=0;k<n && c->count<c->stop && c->nodes<c->budget;k++) {
        int option=c->order[selected][k];
        if(!(mask&(1<<option))) continue;
        c->trial.seq[a]=b<0?gl_bases[option]:gl_pairs[option][0];
        if(b>=0) c->trial.seq[b]=gl_pairs[option][1];
        visit(c,depth+1);
        c->trial.seq[a]=old_a; if(b>=0) c->trial.seq[b]=old_b;
    }
}

static void prefer(int order[6],int n,int first) {
    order[0]=first; int at=1;
    for(int k=0;k<n;k++) if(k!=first) order[at++]=k;
}

/* Runtime families are topology-dependent preference rules, not new on-disk
 * policies. Legacy records retain precisely their old meaning and ordering.
 * Stem caps/interiors, hairpin motif classes and discontinuous loop segments
 * cannot in general be represented by a single old uniform/cyclic schedule. */
static void family(LocalCsp *c,int plan) {
    const Component *n=c->node;
    int segment=0,offset=0;
    for(int v=0;v<c->vars;v++) {
        int pos=c->left[v];
        if(v && pos!=c->left[v-1]+1) { segment++; offset=0; }
        int first=0;
        if(n->type==STEM) {
            bool cap=v==0 || v==c->vars-1;
            switch(plan/2) {
                case 0: first=cap?0:2; break; /* GC caps / AU interior */
                case 1: first=cap?2:0; break; /* AU caps / GC interior */
                default: first=v<c->vars/2?2:4; break; /* AU/GU blocks */
            }
            first^=(plan%2)^(v%2);
        } else if(n->type==HAIRPIN) {
            if(n->count==4 && plan<3) {
                /* GNRA, UNCG, CUUG, each a local class with exact domains. */
                static const uint8_t masks[3][4]={{4,15,5,1},{2,15,8,4},{8,2,2,4}};
                int index=pos-n->positions[0];
                c->plan.domains[pos]&=masks[plan][index];
                first=plan==0?(v==0?2:0):plan==1?(v<2?1:v==2?3:2):(v==0?3:v==3?2:1);
            } else {
                /* Terminal purines and position-dependent loop interior. */
                first=(v==0 || v==c->vars-1)?(plan%2?2:0):(v+plan)%4;
            }
        } else {
            /* Segment boundaries are real strand discontinuities across child
             * helices, not arbitrary geometric sides of a junction. */
            first=(segment+plan)%4;
            if(offset && plan>=2) first=(first+offset)%4;
            if(plan>=4) {
                /* Prefer a dangling base that does not complement a concrete
                 * adjacent seam endpoint, when that endpoint is assigned. */
                for(int b=0;b<4;b++) {
                    int base=(first+b)%4;
                    bool contact=false;
                    for(int side=-1;side<=1;side+=2) {
                        int q=pos+side;
                        if(q>=0 && q<c->s->n && c->s->owner[q]!=n->id &&
                           c->trial.seq[q] && gl_pair(gl_bases[base],c->trial.seq[q])) contact=true;
                    }
                    if(!contact) { first=base; break; }
                }
            }
        }
        prefer(c->order[v],c->right[v]<0?4:6,first); offset++;
    }
}

int component_local_candidates(const Library *l,const Component *node,const Puzzle *p,
                               const Structure *s,const Construction *in,bool fallback,
                               Construction *out,int cap,Stats *st) {
    if(!l->local_mode || (!fallback && l->local_mode<2) || cap<1) return 0;
    if(cap>l->local_candidates) cap=l->local_candidates;
    if(!fallback && node->count<2) return 0;
    if(fallback) st->fallback_calls++; else st->parametric_calls++;
    if(!component_connections(s,p,in,node->id,st)) return 0;
    LocalCsp c={.plan=*p,.s=s,.node=node,.trial=*in,.out=out,.st=st};
    c.trial.energy_known=false; c.trial.template_for_node[node->id]=0;
    if(node->type==STEM) {
        for(int k=0;k<node->pair_count;k++) {
            Pair pair=node->pairs[k];
            if(in->seq[pair.left] && in->seq[pair.right]) continue;
            /* Ownership is atomic in assembly/repair, but callers can provide
             * a fixed endpoint; construction_domains keeps it in the CSP. */
            c.left[c.vars]=pair.left; c.right[c.vars++]=pair.right;
        }
    } else for(int k=0;k<node->count;k++) if(!in->seq[node->positions[k]]) {
        c.left[c.vars]=node->positions[k]; c.right[c.vars++]=-1;
    }
    int rounds=fallback?cap:6;
    if(fallback && (uint64_t)rounds>l->local_nodes/(uint64_t)(c.vars+1)) {
        rounds=(int)(l->local_nodes/(uint64_t)(c.vars+1));
        if(rounds<1) rounds=1;
    }
    for(int r=0;r<rounds && c.count<cap && c.nodes<l->local_nodes;r++) {
        c.plan=*p; c.trial=*in; c.trial.energy_known=false;
        c.trial.template_for_node[node->id]=0;
        c.trial.local_family_for_node[node->id]=(uint8_t)(fallback?1:r+2);
        if(fallback) {
            /* Independent deterministic schedules diversify early decisions;
             * DFS still explores alternatives after a greedy dead end. */
            for(int v=0;v<c.vars;v++) {
                int n=c.right[v]<0?4:6;
                prefer(c.order[v],n,(r+v/n)%n);
            }
        } else family(&c,r);
        c.stop=c.count+1;
        uint64_t remaining=l->local_nodes-c.nodes;
        /* Reserve work for later families even if an early class is unsat. */
        c.budget=c.nodes+(remaining/(uint64_t)(rounds-r));
        if(c.budget==c.nodes) c.budget++;
        if(!c.domain_stack) c.domain_stack=gl_alloc((size_t)(c.vars+1)*sizeof(*c.domain_stack));
        visit(&c,0);
        if(c.nodes>=c.budget && c.count<c.stop) st->local_budget_exhaustions++;
        GL_TRACE("local_csp","family",
            gl_json_i(trace_record,"component",node->id);
            gl_json_i(trace_record,"family",c.trial.local_family_for_node[node->id]);
            gl_json_i(trace_record,"nodes",(int64_t)c.nodes);
            gl_json_i(trace_record,"budget",(int64_t)c.budget);
            gl_json_s(trace_record,"outcome",c.count>=c.stop?"candidate":
                      c.nodes>=c.budget?"node_budget":"no_candidate"));
    }
    if(fallback) {
        st->fallback_candidates+=(uint64_t)c.count;
        if(c.count) st->fallback_successes++;
    } else st->parametric_candidates+=(uint64_t)c.count;
    free(c.domain_stack);
    return c.count;
}
