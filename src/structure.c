#include "galantic.h"
#include <stdlib.h>
#include <string.h>

static int node(Structure *s,ComponentType type,int parent,int lo,int hi) {
    int id=s->count++; Component *n=&s->nodes[id];
    n->id=id; n->type=type; n->parent=parent; n->lo=lo; n->hi=hi;
    n->first_child=n->next_sibling=-1;
    if(parent>=0) {
        int *c=&s->nodes[parent].first_child;
        while(*c>=0) c=&s->nodes[*c].next_sibling;
        *c=id;
    }
    return id;
}
static void own(Structure *s,int id,int pos) { Component *n=&s->nodes[id]; n->positions[n->count++]=pos; s->owner[pos]=id; }
static void region(Structure *s,int id,int lo,int hi);
static void stem(Structure *s,int parent,int lo,int hi) {
    int id=node(s,STEM,parent,lo,hi), a=lo,b=hi;
    for(;;) {
        Component *n=&s->nodes[id]; n->pairs[n->pair_count++]=(Pair){a,b};
        own(s,id,a); own(s,id,b);
        a++; b--;
        if(a>=b || s->partner[a]!=b) break;
    }
    Component *n=&s->nodes[id];
    n->interfaces[n->interface_count++]=(Pair){lo,hi};
    n->interfaces[n->interface_count++]=(Pair){a-1,b+1};
    int children=0,first=-1,last=-1;
    for(int k=a;k<=b;) {
        if(s->partner[k]>k) { if(first<0) first=k; last=s->partner[k]; children++; k=s->partner[k]+1; }
        else k++;
    }
    ComponentType type=!children?HAIRPIN:children>1?MULTILOOP:
        (first==a || last==b)?BULGE:INTERNAL_LOOP;
    int loop=node(s,type,id,a,b);
    s->nodes[loop].interfaces[s->nodes[loop].interface_count++]=(Pair){a-1,b+1};
    region(s,loop,a,b);
}
static void region(Structure *s,int id,int lo,int hi) {
    for(int i=lo;i<=hi;) {
        if(s->partner[i]>i) {
            int j=s->partner[i]; Component *n=&s->nodes[id];
            n->interfaces[n->interface_count++]=(Pair){i,j};
            stem(s,id,i,j); i=j+1;
        } else { own(s,id,i); i++; }
    }
}
static void post(const Structure *s,int id,int *v,int *used) {
    for(int c=s->nodes[id].first_child;c>=0;c=s->nodes[c].next_sibling) post(s,c,v,used);
    v[(*used)++]=id;
}
bool structure_partner_map(const char *ss,int n,int partner[GL_MAX]) {
    if(n<1 || n>GL_MAX || strlen(ss)!=(size_t)n) return false;
    int stack[GL_MAX], top=0;
    for(int i=0;i<n;i++) {
        partner[i]=-1;
        if(ss[i]=='(') stack[top++]=i;
        else if(ss[i]==')') {
            if(!top) return false;
            int j=stack[--top]; partner[i]=j; partner[j]=i;
        } else if(ss[i]!='.') return false;
    }
    return top==0;
}
bool structure_parse(Structure *s,const char *ss,char *error,size_t cap) {
    memset(s,0,sizeof(*s)); size_t len=strlen(ss);
    if(!len || len>GL_MAX) { snprintf(error,cap,"comprimento suportado: 1..%d",GL_MAX); return false; }
    s->n=(int)len;
    if(!structure_partner_map(ss,s->n,s->partner)) {
        snprintf(error,cap,"dot-bracket invalido; somente .() sem pseudonos e suportado");
        return false;
    }
    for(int i=0;i<s->n;i++) s->owner[i]=-1;
    s->nodes=gl_alloc(GL_NODES*sizeof(Component));
    node(s,ROOT,-1,0,s->n-1);
    int ext=node(s,EXTERNAL_REGION,0,0,s->n-1);
    region(s,ext,0,s->n-1);
    int used=0; post(s,0,s->postorder,&used);
    return true;
}
void structure_free(Structure *s) { free(s->nodes); s->nodes=NULL; }
struct json_object *structure_json(const Structure *s,const Construction *c) {
    Puzzle topology={0};
    memset(topology.domains,15,sizeof(topology.domains));
    struct json_object *a=json_object_new_array();
    for(int i=0;i<s->count;i++) {
        const Component *n=&s->nodes[i]; struct json_object *o=json_object_new_object();
        gl_json_i(o,"id",i); gl_json_s(o,"type",gl_types[n->type]); gl_json_i(o,"parent",n->parent);
        gl_json_i(o,"lo",n->lo); gl_json_i(o,"hi",n->hi);
        gl_json_s(o,"construction_state",c?"ASSIGNED":"UNASSIGNED");
        if(c && c->local_family_for_node[i]) {
            gl_json_s(o,"construction_method",c->local_family_for_node[i]==1?"LOCAL_CSP_FALLBACK":"RUNTIME_PARAMETRIC_FAMILY");
            gl_json_i(o,"local_family",c->local_family_for_node[i]);
        }
        if(c && c->template_for_node[i]) gl_json_i(o,"selected_template",c->template_for_node[i]);
        struct json_object *pos=json_object_new_array(), *pairs=json_object_new_array(), *inter=json_object_new_array();
        for(int k=0;k<n->count;k++) json_object_array_add(pos,json_object_new_int(n->positions[k]));
        for(int k=0;k<n->pair_count;k++) { struct json_object *v=json_object_new_array(); json_object_array_add(v,json_object_new_int(n->pairs[k].left)); json_object_array_add(v,json_object_new_int(n->pairs[k].right)); json_object_array_add(pairs,v); }
        for(int k=0;k<n->interface_count;k++) {
            Pair p=n->interfaces[k]; struct json_object *v=json_object_new_object();
            ConnectionPort ports[GL_PORTS];
            component_ports(s,&topology,NULL,i,k/GL_PORTS,ports);
            const ConnectionPort *port=&ports[k%GL_PORTS];
            static const char *roles[]={"stem_outer","stem_inner","loop_closing","loop_branch"};
            gl_json_s(v,"connection_type","oriented_target_pair_seam");
            gl_json_s(v,"role",roles[port->role]);
            gl_json_i(v,"neighbour",port->neighbour);
            gl_json_i(v,"logical_group",k/GL_PORTS); gl_json_i(v,"logical_slot",k%GL_PORTS);
            gl_json_i(v,"left_continuation",port->continuation[0]);
            gl_json_i(v,"right_continuation",port->continuation[1]);
            gl_json_i(v,"left",p.left); gl_json_i(v,"right",p.right);
            char bases[3]={c?c->seq[p.left]:'?',c?c->seq[p.right]:'?',0};
            gl_json_s(v,"bases",bases); gl_json_s(v,"orientation","5prime_left_3prime_right");
            json_object_array_add(inter,v);
        }
        json_object_object_add(o,"positions",pos); json_object_object_add(o,"target_pairs",pairs);
        json_object_object_add(o,"interfaces",inter); json_object_array_add(a,o);
    }
    return a;
}
