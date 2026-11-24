#include "galantic.h"
#include <string.h>

static int root(int *parent,int v) {
    while(parent[v]!=v) { parent[v]=parent[parent[v]]; v=parent[v]; }
    return v;
}
static void join(int *parent,int a,int b) {
    a=root(parent,a); b=root(parent,b); if(a!=b) parent[b]=a;
}
static int find_edge(const ConflictGraph *g,int i,int j) {
    if(i>j) { int t=i; i=j; j=t; }
    for(int k=0;k<g->edge_count;k++) if(g->edges[k].left==i && g->edges[k].right==j) return k;
    return -1;
}
static bool add_edge(ConflictGraph *g,int i,int j,uint8_t source,double confidence,bool reversible) {
    if(i<0 || j<0 || i>=g->n || j>=g->n || i==j) return false;
    if(i>j) { int t=i; i=j; j=t; }
    int k=find_edge(g,i,j);
    if(k>=0) {
        GraphEdge *e=&g->edges[k];
        if((source&GRAPH_ENSEMBLE_INFLUENCE) && !(e->sources&GRAPH_ENSEMBLE_INFLUENCE)) g->overlap_count++;
        e->sources|=source; if(confidence>e->confidence) e->confidence=confidence;
        e->reversible|=reversible; return true;
    }
    if(g->edge_count>=GL_GRAPH_EDGES) return false;
    g->edges[g->edge_count++]=(GraphEdge){.left=(uint16_t)i,.right=(uint16_t)j,.sources=source,
        .active=true,.reversible=reversible,.confidence=confidence};
    if(source&GRAPH_REQUIRED_PAIR) g->required_count++;
    else {
        g->conflict_count++;
        if(source&GRAPH_ENSEMBLE_INFLUENCE) g->ensemble_count++;
    }
    return true;
}
bool conflict_graph_build(const Puzzle *p,const Structure *s,const Structure *predicted,
                          const Ensemble *ensemble,ConflictMode mode,ConflictGraph *g) {
    memset(g,0,sizeof(*g)); g->n=p->n;
    for(int i=0;i<p->n;i++) {
        g->vertices[i].domain=p->domains[i]; g->vertices[i].target_partner=(int16_t)s->partner[i];
        g->vertices[i].structural_component=(int16_t)s->owner[i];
    }
    for(int i=0;i<p->n;i++) if(s->partner[i]>i)
        add_edge(g,i,s->partner[i],GRAPH_REQUIRED_PAIR,1.0,false);
    for(int i=0;i<p->n;i++) if(predicted->partner[i]>i && predicted->partner[i]!=s->partner[i])
        add_edge(g,i,predicted->partner[i],GRAPH_MFE_CONFLICT,1.0,true);
    if(mode!=CONFLICT_EXCLUSION && ensemble) for(int k=0;k<ensemble->non_target_pair_count;k++)
        if(ensemble->non_target_pairs[k].probability>=0.15)
            add_edge(g,ensemble->non_target_pairs[k].left,ensemble->non_target_pairs[k].right,
                     GRAPH_ENSEMBLE_INFLUENCE,ensemble->non_target_pairs[k].probability,true);
    int parent[GL_MAX]; for(int i=0;i<p->n;i++) parent[i]=i;
    for(int k=0;k<g->edge_count;k++) join(parent,g->edges[k].left,g->edges[k].right);
    bool seen[GL_MAX]={false};
    for(int i=0;i<p->n;i++) {
        int r=root(parent,i); g->vertices[i].component=(int16_t)r;
        if(!seen[r]) { seen[r]=true; g->component_count++; }
    }
    return true;
}
