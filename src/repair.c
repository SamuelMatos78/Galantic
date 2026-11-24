#include "galantic.h"
#include <string.h>
#include <stdlib.h>

static void physical_proposal(const Puzzle *p,const Structure *s,const Construction *current,
                              const char *seq,int component,const char *source_structure,
                              const ConflictGraph *graph,Frontier *out,Stats *st) {
    st->physical_move_attempts++;
    if(!memcmp(seq,current->seq,GL_MAX+1) || !constraints_complete(p,s,seq)) {
        GL_TRACE("physical_repair","discard",
            gl_json_i(trace_record,"component",component);
            gl_json_s(trace_record,"reason",!memcmp(seq,current->seq,GL_MAX+1)?"no_change":"constraints");
            gl_trace_mutations(trace_record,current->seq,seq,p->n);
            json_object_object_add(trace_record,"constraints",constraints_json(p,s,seq,NULL)));
        st->physical_move_rejections++; return;
    }
    Construction trial=*current; memcpy(trial.seq,seq,GL_MAX+1);
    compatibility_measure(&trial,s);
    trial.mutations=0;
    for(int i=0;i<p->n;i++) trial.mutations+=trial.seq[i]!=p->initial[i];
    trial.repair_depth=current->repair_depth+1; trial.repair_component=component; trial.repair_template=0;
    trial.energy_known=false;
    trial.conflict_influence_cost=0;
    if(graph) for(int e=0;e<graph->edge_count;e++) {
        const GraphEdge *edge=&graph->edges[e];
        if(edge->sources&GRAPH_REQUIRED_PAIR) continue;
        if(gl_pair(seq[edge->left],seq[edge->right])) trial.conflict_influence_cost+=edge->confidence;
    }
    if(source_structure) { trial.physical_source_valid=true; strcpy(trial.physical_source_structure,source_structure); }
    if(out->count>=out->limit) return;
    GL_TRACE("physical_repair","propose",
        gl_json_i(trace_record,"component",component);
        gl_json_d(trace_record,"conflict_influence_cost",trial.conflict_influence_cost);
        gl_trace_mutations(trace_record,current->seq,seq,p->n));
    frontier_add(out,&trial,st); st->physical_moves++;
}

typedef struct { int left,right,degree,current; bool paired; } PhysicalVar;
typedef struct { int a,b,pos_a,pos_b; bool hard; double weight; } PhysicalEdge;
typedef struct {
    const Puzzle *p; const Structure *s; const Construction *current; const Fold *fold;
    Frontier *out; Stats *stats;
    ConflictMode mode;
    const ConflictGraph *graph;
    PhysicalVar vars[GL_MAX]; int var_count,position_var[GL_MAX];
    PhysicalEdge edges[GL_MAX]; int edge_count,goal,solutions; uint64_t nodes,node_limit;
} PhysicalCsp;
static void physical_csp_edge(PhysicalCsp *c,int i,int j,bool hard,double weight) {
    if(i<0 || j<0 || i>=c->s->n || j>=c->s->n || i==j || c->s->partner[i]==j) return;
    for(int e=0;e<c->edge_count;e++) if(c->edges[e].pos_a==i && c->edges[e].pos_b==j) {
        c->edges[e].hard|=hard; if(weight>c->edges[e].weight) c->edges[e].weight=weight; return;
    }
    if(c->edge_count>=GL_MAX) return;
    int a=c->position_var[i],b=c->position_var[j];
    c->edges[c->edge_count++]=(PhysicalEdge){.a=a,.b=b,.pos_a=i,.pos_b=j,.hard=hard,.weight=weight};
    c->vars[a].degree++; c->vars[b].degree++;
}
static char physical_var_base(const PhysicalCsp *c,int var,int pos,int value) {
    const PhysicalVar *v=&c->vars[var];
    if(!v->paired) return gl_bases[value];
    return pos==v->left?gl_pairs[value][0]:gl_pairs[value][1];
}
static bool physical_edge_compatible(const PhysicalCsp *c,int edge,int va,int xa,int vb,int xb) {
    const PhysicalEdge *e=&c->edges[edge];
    char a=physical_var_base(c,va,e->pos_a,xa),b=physical_var_base(c,vb,e->pos_b,xb);
    return !gl_pair(a,b);
}
static double physical_soft_cost(const PhysicalCsp *c,int var,int option,const uint8_t *domains) {
    double cost=0;
    for(int ei=0;ei<c->edge_count;ei++) {
        const PhysicalEdge *e=&c->edges[ei]; if(e->hard) continue;
        int other=-1;
        if(e->a==var) other=e->b;
        else if(e->b==var) other=e->a;
        if(other<0) continue;
        int other_option=c->vars[other].current;
        if(gl_pop(domains[other])==1) { other_option=0; while(other_option<6 && !(domains[other]&(1<<other_option))) other_option++; }
        if(other_option>=0 && other_option<6) {
            bool compatible=e->a==var?
                physical_edge_compatible(c,ei,var,option,other,other_option):
                physical_edge_compatible(c,ei,other,other_option,var,option);
            if(!compatible) cost+=e->weight;
        }
    }
    return cost;
}
static bool physical_csp_propagate(const PhysicalCsp *c,uint8_t *domains) {
    bool changed;
    do {
        changed=false;
        for(int ei=0;ei<c->edge_count;ei++) {
            const PhysicalEdge *e=&c->edges[ei];
            if(!e->hard) continue;
            if(e->a==e->b) {
                uint8_t keep=0;
                for(int a=0;a<6;a++) if(domains[e->a]&(1<<a))
                    if(physical_edge_compatible(c,ei,e->a,a,e->a,a)) keep|=1<<a;
                if(!keep) return false;
                if(keep!=domains[e->a]) { domains[e->a]=keep; changed=true; }
                continue;
            }
            uint8_t keep_a=0,keep_b=0;
            for(int a=0;a<6;a++) if(domains[e->a]&(1<<a))
                for(int b=0;b<6;b++) if((domains[e->b]&(1<<b)) && physical_edge_compatible(c,ei,e->a,a,e->b,b)) { keep_a|=1<<a; break; }
            for(int b=0;b<6;b++) if(domains[e->b]&(1<<b))
                for(int a=0;a<6;a++) if((domains[e->a]&(1<<a)) && physical_edge_compatible(c,ei,e->a,a,e->b,b)) { keep_b|=1<<b; break; }
            if(!keep_a || !keep_b) return false;
            if(keep_a!=domains[e->a]) { domains[e->a]=keep_a; changed=true; }
            if(keep_b!=domains[e->b]) { domains[e->b]=keep_b; changed=true; }
        }
    } while(changed);
    return true;
}
static void physical_csp_visit(PhysicalCsp *c,const uint8_t *input) {
    if(c->solutions>=c->goal || c->nodes>=c->node_limit) return;
    c->nodes++; c->stats->physical_csp_nodes++;
    uint8_t domains[GL_MAX]; memcpy(domains,input,sizeof(domains));
    if(!physical_csp_propagate(c,domains)) { c->stats->physical_csp_pruned++; return; }
    int selected=-1,best_size=8,best_degree=-1;
    for(int v=0;v<c->var_count;v++) {
        int size=gl_pop(domains[v]);
        if(size>1 && (size<best_size || (size==best_size && c->vars[v].degree>best_degree))) {
            selected=v; best_size=size; best_degree=c->vars[v].degree;
        }
    }
    if(selected<0) {
        char seq[GL_MAX+1]; memcpy(seq,c->current->seq,sizeof(seq));
        for(int v=0;v<c->var_count;v++) {
            int option=0; while(option<6 && !(domains[v]&(1<<option))) option++;
            if(option>=6) return;
            const PhysicalVar *x=&c->vars[v];
            if(x->paired) { seq[x->left]=gl_pairs[option][0]; seq[x->right]=gl_pairs[option][1]; }
            else seq[x->left]=gl_bases[option];
        }
        c->solutions++; c->stats->physical_csp_solutions++;
        physical_proposal(c->p,c->s,c->current,seq,c->s->owner[0],c->fold->structure,c->graph,c->out,c->stats); return;
    }
    int choices[6],count=0,current=c->vars[selected].current;
    for(int a=0;a<6;a++) if(domains[selected]&(1<<a)) choices[count++]=a;
    for(int i=1;i<count;i++) {
        int option=choices[i],j=i;
        double score=physical_soft_cost(c,selected,option,domains);
        while(j>0) {
            int prior=choices[j-1]; double old=physical_soft_cost(c,selected,prior,domains);
            bool preferred=score<old || (score==old && option==current && prior!=current) ||
                (score==old && option!=current && prior!=current && option<prior);
            if(!preferred) break;
            choices[j]=prior; j--;
        }
        choices[j]=option;
    }
    for(int q=0;q<count && c->solutions<c->goal && c->nodes<c->node_limit;q++) {
        uint8_t next[GL_MAX]; memcpy(next,domains,sizeof(next)); next[selected]=(uint8_t)(1<<choices[q]);
        physical_csp_visit(c,next);
    }
}
static bool physical_conflict_csp_once(const Puzzle *p,const Structure *s,const Construction *current,
                                       const Fold *fold,const ConflictGraph *graph,ConflictMode mode,
                                       Frontier *out,Stats *st) {
    int before=out->count;
    PhysicalCsp c={.p=p,.s=s,.current=current,.fold=fold,.out=out,.stats=st,.mode=mode,
                   .graph=graph,.node_limit=50000};
    for(int i=0;i<GL_MAX;i++) c.position_var[i]=-1;
    for(int i=0;i<p->n;i++) if(s->partner[i]>i) {
        int v=c.var_count++; c.position_var[i]=c.position_var[s->partner[i]]=v;
        c.vars[v]=(PhysicalVar){.left=i,.right=s->partner[i],.current=-1,.paired=true};
    }
    for(int i=0;i<p->n;i++) if(s->partner[i]<0) {
        int v=c.var_count++; c.position_var[i]=v;
        c.vars[v]=(PhysicalVar){.left=i,.right=-1,.current=-1,.paired=false};
    }
    for(int i=0;i<p->n;i++) {
        int v=c.position_var[i]; PhysicalVar *x=&c.vars[v];
        if(x->paired) {
            x->current=-1; for(int a=0;a<6;a++) if(current->seq[x->left]==gl_pairs[a][0] && current->seq[x->right]==gl_pairs[a][1]) x->current=a;
        } else x->current=gl_base(current->seq[i]);
    }
    for(int i=0;i<graph->edge_count;i++) {
        const GraphEdge *e=&graph->edges[i]; if(!e->active || (e->sources&GRAPH_REQUIRED_PAIR)) continue;
        bool hard=mode!=CONFLICT_INFLUENCE;
        double weight=(e->sources&GRAPH_MFE_CONFLICT)?1.0:e->confidence;
        physical_csp_edge(&c,e->left,e->right,hard,weight);
    }
    if(!c.edge_count) return false;
    uint8_t domains[GL_MAX]={0};
    for(int v=0;v<c.var_count;v++) {
        PhysicalVar *x=&c.vars[v];
        if(x->paired) {
            uint8_t allowed=p->pair_domains[x->left]?p->pair_domains[x->left]:63;
            for(int a=0;a<6;a++) if((allowed&(1<<a)) &&
                (p->domains[x->left]&(1<<gl_base(gl_pairs[a][0]))) &&
                (p->domains[x->right]&(1<<gl_base(gl_pairs[a][1])))) domains[v]|=1<<a;
        } else domains[v]=p->domains[x->left];
        if(!domains[v]) return false;
    }
    c.goal=out->limit/4; if(c.goal<1) c.goal=1;
    physical_csp_visit(&c,domains);
    return out->count>before;
}
static void physical_conflict_csp(const Puzzle *p,const Structure *s,const Construction *current,
                                  const Fold *fold,ConflictGraph *graph,ConflictMode mode,
                                  Frontier *out,Stats *st) {
    int attempts=0;
    while(attempts++<=graph->conflict_count) {
        if(physical_conflict_csp_once(p,s,current,fold,graph,mode,out,st)) return;
        if(mode!=CONFLICT_EXCLUSION) return;
        int weakest=-1;
        for(int i=0;i<graph->edge_count;i++) if(graph->edges[i].active && graph->edges[i].reversible) {
            if(weakest<0 || graph->edges[i].confidence<graph->edges[weakest].confidence ||
               (graph->edges[i].confidence==graph->edges[weakest].confidence &&
                (graph->edges[i].left>graph->edges[weakest].left ||
                 (graph->edges[i].left==graph->edges[weakest].left && graph->edges[i].right>graph->edges[weakest].right)))) weakest=i;
        }
        if(weakest<0) return;
        graph->edges[weakest].active=false; st->graph_hypotheses_reverted++;
    }
}
static void physical_break_contact(const Puzzle *p,const Structure *s,const Construction *current,
                                   int i,int j,const uint8_t *domains,const char *source_structure,
                                   const ConflictGraph *graph,Frontier *out,Stats *st) {
    if(i<0 || j<0 || j>=p->n || s->partner[i]<0 || s->partner[j]<0) return;
    int x=i<s->partner[i]?i:s->partner[i], y=j<s->partner[j]?j:s->partner[j];
    if(x==y) return;
    int xp=s->partner[x],yp=s->partner[y];
    for(int a=0;a<6 && out->count<out->limit;a++) if((p->pair_domains[x]?p->pair_domains[x]:63)&(1<<a))
        for(int b=0;b<6 && out->count<out->limit;b++) if((p->pair_domains[y]?p->pair_domains[y]:63)&(1<<b)) {
            char base_i=i==x?gl_pairs[a][0]:gl_pairs[a][1],base_j=j==y?gl_pairs[b][0]:gl_pairs[b][1];
            if(!(domains[x]&(1<<gl_base(gl_pairs[a][0]))) || !(domains[xp]&(1<<gl_base(gl_pairs[a][1]))) ||
               !(domains[y]&(1<<gl_base(gl_pairs[b][0]))) || !(domains[yp]&(1<<gl_base(gl_pairs[b][1]))) ||
               gl_pair(base_i,base_j)) continue;
            char seq[GL_MAX+1]; memcpy(seq,current->seq,sizeof(seq));
            seq[x]=gl_pairs[a][0]; seq[xp]=gl_pairs[a][1]; seq[y]=gl_pairs[b][0]; seq[yp]=gl_pairs[b][1];
            physical_proposal(p,s,current,seq,s->owner[x],source_structure,graph,out,st);
        }
}

/* Generate deterministic, conflict-directed moves in sequence space. A target
 * pair is changed as a coordinated two-base assignment, preserving its pairing
 * and all global quotas before any new fold is requested. Adjacent pair moves
 * allow stack context to change together. */
static void physical_moves(const Puzzle *p,const Structure *s,const Construction *current,
                           const Fold *fold,const Structure *predicted,const Ensemble *ensemble,
                           ConflictGraph *graph,ConflictMode mode,Frontier *out,Stats *st) {
    uint8_t domains[GL_MAX]={0}; bool flagged[GL_MAX]={false};
    for(int i=0;i<p->n;i++) domains[i]=p->domains[i];
    for(int i=0;i<p->n;i++) if(s->partner[i]>i && s->partner[i]!=predicted->partner[i]) flagged[i]=true;
    for(int i=0;i<p->n;i++) if(flagged[i]) {
        int j=s->partner[i];
        if(i>0 && s->partner[i-1]==j+1) flagged[i-1]=true;
        if(i+1<j && s->partner[i+1]==j-1) flagged[i+1]=true;
    }
    physical_conflict_csp(p,s,current,fold,graph,mode,out,st);
    /* A predicted non-target pair often joins the endpoints of two different
     * target pairs. Co-mutate both target pairs to break that observed contact
     * in one move while keeping each required pair canonical. */
    for(int i=0;i<p->n && out->count<out->limit;i++) if(predicted->partner[i]>i && s->partner[i]!=predicted->partner[i]) {
        physical_break_contact(p,s,current,i,predicted->partner[i],domains,fold->structure,graph,out,st);
    }
    if(mode!=CONFLICT_EXCLUSION && ensemble) for(int k=0;k<ensemble->non_target_pair_count && out->count<out->limit;k++)
        if(ensemble->non_target_pairs[k].probability>=0.15)
            physical_break_contact(p,s,current,ensemble->non_target_pairs[k].left,ensemble->non_target_pairs[k].right,
                                   domains,fold->structure,graph,out,st);
    for(int i=0;i<p->n && out->count<out->limit;i++) if(flagged[i]) {
        int j=s->partner[i],owner=s->owner[i];
        for(int a=0;a<6 && out->count<out->limit;a++) if((p->pair_domains[i]?p->pair_domains[i]:63)&(1<<a)) {
            if(!(domains[i]&(1<<gl_base(gl_pairs[a][0]))) || !(domains[j]&(1<<gl_base(gl_pairs[a][1])))) continue;
            char seq[GL_MAX+1]; memcpy(seq,current->seq,sizeof(seq)); seq[i]=gl_pairs[a][0]; seq[j]=gl_pairs[a][1];
            physical_proposal(p,s,current,seq,owner,fold->structure,graph,out,st);
        }
        /* Co-mutate one adjacent target pair to retain stacking options across
         * the interface; enumerate only the six canonical orientations. */
        int neighbors[2]={i-1,i+1};
        for(int n=0;n<2 && out->count<out->limit;n++) {
            int k=neighbors[n]; if(k<0 || k>=p->n || s->partner[k]<=k) continue;
            int l=s->partner[k]; if((n==0 && l!=j+1) || (n==1 && l!=j-1)) continue;
            for(int a=0;a<6 && out->count<out->limit;a++) if((p->pair_domains[i]?p->pair_domains[i]:63)&(1<<a))
                for(int b=0;b<6 && out->count<out->limit;b++) if((p->pair_domains[k]?p->pair_domains[k]:63)&(1<<b)) {
                    if(!(domains[i]&(1<<gl_base(gl_pairs[a][0]))) || !(domains[j]&(1<<gl_base(gl_pairs[a][1]))) ||
                       !(domains[k]&(1<<gl_base(gl_pairs[b][0]))) || !(domains[l]&(1<<gl_base(gl_pairs[b][1])))) continue;
                    char seq[GL_MAX+1]; memcpy(seq,current->seq,sizeof(seq));
                    seq[i]=gl_pairs[a][0]; seq[j]=gl_pairs[a][1]; seq[k]=gl_pairs[b][0]; seq[l]=gl_pairs[b][1];
                    physical_proposal(p,s,current,seq,owner,fold->structure,graph,out,st);
                }
        }
    }
    /* For target-unpaired positions captured by an unwanted predicted pair,
     * try allowed single-base substitutions that remove that contact. */
    for(int i=0;i<p->n && out->count<out->limit;i++) if(s->partner[i]<0 && predicted->partner[i]>=0) {
        int j=predicted->partner[i]; int positions[2]={i,j};
        for(int q=0;q<2 && out->count<out->limit;q++) {
            int k=positions[q]; if(s->partner[k]>=0) continue;
            for(int b=0;b<4 && out->count<out->limit;b++) if((domains[k]&(1<<b)) && gl_bases[b]!=current->seq[k]) {
                char seq[GL_MAX+1]; memcpy(seq,current->seq,sizeof(seq)); seq[k]=gl_bases[b];
                physical_proposal(p,s,current,seq,s->owner[k],fold->structure,graph,out,st);
            }
        }
    }
}

bool repair_candidates(const Puzzle *p,const Structure *s,Library *l,const Construction *current,
                       const Fold *fold,int limit,Frontier *out,Stats *st,struct json_object *trace) {
    double started=gl_now(); char error[160]; Structure predicted;
    if(!structure_parse(&predicted,fold->structure,error,sizeof(error))) return false;
    bool affected[GL_NODES]={false}; int conflict_score[GL_NODES]={0};
    struct json_object *event=json_object_new_object(),*positions=json_object_new_array(),*components=json_object_new_array();
    for(int i=0;i<p->n;i++) if(s->partner[i]!=predicted.partner[i]) {
        affected[s->owner[i]]=true; conflict_score[s->owner[i]]++;
        int parent=s->nodes[s->owner[i]].parent; if(parent>=0) affected[parent]=true;
        json_object_array_add(positions,json_object_new_int(i));
    }
    structure_free(&predicted); out->limit=limit;
    int order[GL_NODES],order_count=0;
    for(int id=0;id<s->count;id++) if(affected[id] && s->nodes[id].type!=ROOT) order[order_count++]=id;
    /* Process the leaves carrying the most observed conflicts first. Stable ID
     * tie-break makes the bounded repair search reproducible. */
    for(int i=1;i<order_count;i++) {
        int id=order[i],j=i-1;
        while(j>=0 && (conflict_score[order[j]]<conflict_score[id] ||
              (conflict_score[order[j]]==conflict_score[id] && order[j]>id))) { order[j+1]=order[j]; j--; }
        order[j+1]=id;
    }
    /* Neighbouring group reconfiguration follows component replacement.
     * Preserve all input candidates in the caller; no monotone-distance gate. */
    int examined=0,search_budget=limit*32;
    for(int group=0;group<2 && out->count<limit && examined<search_budget;group++) for(int oi=0;oi<order_count && out->count<limit && examined<search_budget;oi++) {
        int id=order[oi];
        const Component *node=&s->nodes[id];
        if(!group) json_object_array_add(components,json_object_new_int(id));
        Construction seed=*current;
        for(int k=0;k<node->count;k++) seed.seq[node->positions[k]]=0;
        if(group) for(int c=node->first_child;c>=0;c=s->nodes[c].next_sibling) {
            if(!affected[c]) continue;
            for(int k=0;k<s->nodes[c].count;k++) seed.seq[s->nodes[c].positions[k]]=0;
        }
        Template ts[64]; int count=library_query(l,node->type,node->count,ts,64,st);
        bool template_made=false;
        for(int t=0;t<count && out->count<limit && examined<search_budget;t++) {
            examined++;
            Construction trial;
            if(!template_instantiate(&ts[t],node,p,s,&seed,&trial,st)) continue;
            template_made=true;
            bool good=true;
            if(group) for(int child=node->first_child;child>=0 && out->count<limit && examined<search_budget;child=s->nodes[child].next_sibling) if(affected[child]) {
                Template cs[64]; int nc=library_query(l,s->nodes[child].type,s->nodes[child].count,cs,64,st); bool made=false;
                for(int k=0;k<nc && examined<search_budget;k++,examined++) { Construction next; if(template_instantiate(&cs[(k+t)%nc],&s->nodes[child],p,s,&trial,&next,st)) { trial=next; made=true; break; } }
                if(!made && l->local_mode) {
                    Construction *local=gl_alloc((size_t)l->local_candidates*sizeof(*local));
                    int num=component_local_candidates(l,&s->nodes[child],p,s,&trial,true,local,l->local_candidates,st);
                    if(num) { trial=local[t%num]; made=true; }
                    free(local);
                }
                if(!made) { good=false; break; }
            }
            if(!good || !constraints_complete(p,s,trial.seq) || !memcmp(trial.seq,current->seq,GL_MAX+1)) continue;
            trial.mutations=0; for(int k=0;k<p->n;k++) trial.mutations+=trial.seq[k]!=p->initial[k];
            trial.repair_depth=current->repair_depth+1; trial.repair_component=id; trial.repair_template=ts[t].id;
            thermodynamics_component(&trial,&s->nodes[1],s,st);
            frontier_add(out,&trial,st);
        }
        /* Single-component runtime replacement follows the legacy stream;
         * parent/child template replacement retains its existing priority. */
        if(!group && l->local_mode && out->count<limit && examined<search_budget) {
            Construction *local=gl_alloc((size_t)l->local_candidates*sizeof(*local));
            int num=component_local_candidates(l,node,p,s,&seed,!template_made,local,l->local_candidates,st);
            for(int k=0;k<num && out->count<limit && examined<search_budget;k++,examined++) {
                Construction trial=local[k];
                if(!constraints_complete(p,s,trial.seq) || !memcmp(trial.seq,current->seq,GL_MAX+1)) continue;
                trial.mutations=0; for(int j=0;j<p->n;j++) trial.mutations+=trial.seq[j]!=p->initial[j];
                trial.repair_depth=current->repair_depth+1; trial.repair_component=id; trial.repair_template=0;
                thermodynamics_component(&trial,&s->nodes[1],s,st);
                frontier_add(out,&trial,st);
            }
            free(local);
        }
    }
    json_object_object_add(event,"conflict_positions",positions); json_object_object_add(event,"affected_components_and_interfaces",components);
    gl_json_i(event,"replacement_candidates",out->count);
    gl_json_i(event,"components_ranked",order_count); gl_json_i(event,"template_attempts",examined);
    gl_json_i(event,"template_attempt_budget",search_budget);
    gl_json_i(event,"physical_moves_generated",(int64_t)(st->physical_moves));
    gl_json_i(event,"search_stopped_at_frontier_limit",out->count>=limit);
    gl_json_s(event,"strategy","replace component interfaces/variants, then parent-child groups; retain nonmonotone alternatives");
    GL_TRACE("component_repair","decisions",
        json_object_object_add(trace_record,"repair",json_object_get(event));
        struct json_object *edits=json_object_new_array();
        for(int k=0;k<out->count;k++) {
            struct json_object *proposal=json_object_new_object();
            gl_json_i(proposal,"component",out->v[k].repair_component);
            gl_json_i(proposal,"template",out->v[k].repair_template);
            gl_trace_mutations(proposal,current->seq,out->v[k].seq,p->n);
            json_object_array_add(edits,proposal);
        }
        json_object_object_add(trace_record,"proposals",edits));
    json_object_array_add(trace,event); st->repair_ms+=gl_now()-started; return out->count>0;
}

bool repair_physical_candidates(const Puzzle *p,const Structure *s,const Construction *current,
                                 const Fold *fold,const Ensemble *ensemble,ConflictMode mode,int limit,Frontier *out,Stats *st,
                                 struct json_object *trace) {
    double started=gl_now(); char error[160]; Structure predicted;
    if(!structure_parse(&predicted,fold->structure,error,sizeof(error))) return false;
    out->limit=limit; uint64_t before=st->physical_moves,attempts=st->physical_move_attempts;
    uint64_t reverted=st->graph_hypotheses_reverted;
    ConflictGraph graph; conflict_graph_build(p,s,&predicted,ensemble,mode,&graph);
    st->graph_edges_built+=graph.edge_count;
    physical_moves(p,s,current,fold,&predicted,ensemble,&graph,mode,out,st);
    struct json_object *event=json_object_new_object(),*positions=json_object_new_array();
    struct json_object *graph_json=json_object_new_object();
    for(int i=0;i<p->n;i++) if(s->partner[i]!=predicted.partner[i]) json_object_array_add(positions,json_object_new_int(i));
    json_object_object_add(event,"conflict_positions",positions);
    gl_json_s(event,"strategy","directed target-pair substitutions, adjacent stacked pair co-mutations, and unpaired competitor disruption");
    gl_json_i(event,"attempts",(int64_t)(st->physical_move_attempts-attempts));
    gl_json_i(event,"retained_moves",out->count); gl_json_i(event,"generated_moves",(int64_t)(st->physical_moves-before));
    gl_json_i(event,"limit",limit);
    gl_json_i(graph_json,"vertices",graph.n); gl_json_i(graph_json,"edges",graph.edge_count);
    gl_json_i(graph_json,"required_pair_edges",graph.required_count);
    gl_json_i(graph_json,"conflict_edges",graph.conflict_count);
    gl_json_i(graph_json,"ensemble_edges",graph.ensemble_count);
    gl_json_i(graph_json,"mfe_ensemble_overlap",graph.overlap_count);
    gl_json_i(graph_json,"connected_components",graph.component_count);
    gl_json_i(graph_json,"hypotheses_reverted",(int64_t)(st->graph_hypotheses_reverted-reverted));
    struct json_object *reverted_edges=json_object_new_array();
    for(int i=0;i<graph.edge_count;i++) if(!graph.edges[i].active && graph.edges[i].reversible) {
        struct json_object *edge=json_object_new_object();
        gl_json_i(edge,"left_0based",graph.edges[i].left); gl_json_i(edge,"right_0based",graph.edges[i].right);
        gl_json_d(edge,"confidence",graph.edges[i].confidence); gl_json_i(edge,"sources",graph.edges[i].sources);
        json_object_array_add(reverted_edges,edge);
    }
    json_object_object_add(graph_json,"reverted_hypotheses",reverted_edges);
    gl_json_s(graph_json,"mode",mode==CONFLICT_LEGACY?"LEGACY":mode==CONFLICT_EXCLUSION?"DETERMINISTIC_EXCLUSION":"ENERGY_INFLUENCE");
    json_object_object_add(event,"dynamic_conflict_graph",graph_json);
    GL_TRACE("physical_repair","graph",
        json_object_object_add(trace_record,"decisions",json_object_get(event)));
    json_object_array_add(trace,event);
    structure_free(&predicted); st->repair_ms+=gl_now()-started; return out->count>0;
}
