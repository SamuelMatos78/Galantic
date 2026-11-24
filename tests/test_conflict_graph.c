#include "galantic.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const GraphEdge *edge_between(const ConflictGraph *g,int a,int b) {
    if(a>b) { int t=a; a=b; b=t; }
    for(int i=0;i<g->edge_count;i++)
        if(g->edges[i].left==a && g->edges[i].right==b) return &g->edges[i];
    return NULL;
}

int main(void) {
    Structure target,predicted; char error[160];
    assert(structure_parse(&target,"((....))",error,sizeof(error)));
    assert(structure_parse(&predicted,"(((..)))",error,sizeof(error)));
    Puzzle p={0}; p.n=8;
    for(int i=0;i<p.n;i++) p.domains[i]=15;
    target.owner[0]=target.owner[7]=1;
    target.owner[1]=target.owner[6]=1;
    target.owner[2]=target.owner[3]=target.owner[4]=target.owner[5]=2;
    PairProbability alt={.left=3,.right=4,.probability=.7};
    Ensemble ensemble={.ok=true,.non_target_pairs={alt},.non_target_pair_count=1};
    ConflictGraph exclusion,influence;
    assert(conflict_graph_build(&p,&target,&predicted,&ensemble,CONFLICT_EXCLUSION,&exclusion));
    assert(conflict_graph_build(&p,&target,&predicted,&ensemble,CONFLICT_INFLUENCE,&influence));

    assert(exclusion.required_count==2);
    const GraphEdge *required=edge_between(&exclusion,0,7);
    assert(required && (required->sources&GRAPH_REQUIRED_PAIR) && !required->reversible);
    const GraphEdge *mfe=edge_between(&exclusion,2,5);
    assert(mfe && (mfe->sources&GRAPH_MFE_CONFLICT) && mfe->reversible);
    assert(!edge_between(&exclusion,3,4));
    assert(influence.ensemble_count==1);
    const GraphEdge *soft=edge_between(&influence,3,4);
    assert(soft && (soft->sources&GRAPH_ENSEMBLE_INFLUENCE) && soft->reversible);
    assert(influence.vertices[0].target_partner==7);
    assert(influence.vertices[0].domain==15);
    assert(influence.component_count<influence.n); /* target and conflict edges connect positions */

    /* End-to-end coordinated CSP regression: neither endpoint of the
     * competing 1-4 contact can be edited without considering the target pair,
     * but the simultaneous assignment breaks the contact and keeps 0-5 paired. */
    Structure small_target;
    assert(structure_parse(&small_target,"(....)",error,sizeof(error)));
    Puzzle small={0}; small.n=6;
    memcpy(small.target,"(....)",7); memcpy(small.initial,"GCAUGC",7);
    memset(small.locks,'o',6); small.locks[6]=0;
    for(int i=0;i<6;i++) small.domains[i]=15;
    small.pair_domains[0]=63;
    for(int b=0;b<4;b++) small.max[b]=6;
    small.mut_max=6;
    Construction seed={0}; memcpy(seed.seq,"GCAUGC",7);
    Fold competing={.ok=true}; memcpy(competing.structure,"((..))",7);
    Frontier proposals={.limit=16}; Stats stats={0};
    struct json_object *trace=json_object_new_array();
    assert(repair_physical_candidates(&small,&small_target,&seed,&competing,NULL,
           CONFLICT_EXCLUSION,16,&proposals,&stats,trace));
    assert(stats.physical_csp_solutions>0);
    bool repaired=false;
    for(int i=0;i<proposals.count;i++) {
        const char *seq=proposals.v[i].seq;
        assert(gl_pair(seq[0],seq[5]));
        assert(constraints_complete(&small,&small_target,seq));
        if(!gl_pair(seq[1],seq[4])) repaired=true;
    }
    assert(repaired);
    free(proposals.v);
    json_object_put(trace);

    /* A locked canonical competitor cannot be eliminated. The exclusion is
     * reverted once, and bounded graph traversal returns without cycling. */
    Puzzle locked=small; Construction fixed={0}; memcpy(fixed.seq,"GCAUGC",7);
    for(int i=0;i<6;i++) locked.domains[i]=(uint8_t)(1<<gl_base(fixed.seq[i]));
    Frontier impossible={.limit=16}; Stats bounded={0};
    struct json_object *bounded_trace=json_object_new_array();
    assert(!repair_physical_candidates(&locked,&small_target,&fixed,&competing,NULL,
           CONFLICT_EXCLUSION,16,&impossible,&bounded,bounded_trace));
    assert(bounded.graph_hypotheses_reverted==1);
    assert(impossible.count==0);
    free(impossible.v); json_object_put(bounded_trace);
    structure_free(&small_target);
    structure_free(&target); structure_free(&predicted);
    puts("PASS: required target edges, reversible MFE conflicts, ensemble influence, domains, graph components, coordinated CSP repair and bounded contradiction handling");
    return 0;
}
