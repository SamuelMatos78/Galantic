#include "galantic.h"
#include <stdlib.h>
#include <string.h>

/* Exact sequence equality is the only equivalence used: counts and closing
 * pairs alone do not describe future nonlocal contacts. Beam pruning is always
 * recorded as approximation, never presented as safe dominance. */
static bool dominates(const Construction *a,const Construction *b) {
    if(a->counts_relevant!=b->counts_relevant || a->pair_counts_relevant!=b->pair_counts_relevant) return false;
    for(int k=0;k<4;k++) if((a->counts_relevant&(1<<k)) && a->counts[k]!=b->counts[k]) return false;
    for(int k=0;k<PAIR_KINDS;k++) if((a->pair_counts_relevant&(1<<k)) && a->pair_counts[k]!=b->pair_counts[k]) return false;
    if(a->energy_known!=b->energy_known || (a->energy_known && (a->energy_context!=b->energy_context || a->energy>b->energy))) return false;
    return a->risk_pairs<=b->risk_pairs && a->risk_stems<=b->risk_stems && a->mutations<=b->mutations &&
        (a->risk_pairs<b->risk_pairs || a->risk_stems<b->risk_stems || a->mutations<b->mutations || (a->energy_known && a->energy<b->energy));
}
static bool same_stratum(const Construction *a,const Construction *b) {
    if(a->counts_relevant!=b->counts_relevant || a->pair_counts_relevant!=b->pair_counts_relevant) return false;
    for(int k=0;k<4;k++) if((a->counts_relevant&(1<<k)) && a->counts[k]!=b->counts[k]) return false;
    for(int k=0;k<PAIR_KINDS;k++) if((a->pair_counts_relevant&(1<<k)) && a->pair_counts[k]!=b->pair_counts[k]) return false;
    return true;
}
void frontier_add(Frontier *f,const Construction *c,Stats *st) {
    for(int i=0;i<f->count;i++) if(!memcmp(f->v[i].seq,c->seq,GL_MAX+1) &&
        !memcmp(f->v[i].pair_counts,c->pair_counts,sizeof(c->pair_counts))) {
        GL_TRACE("frontier","discard",gl_json_s(trace_record,"reason","duplicate"));
        if(st) st->duplicates++;
        return;
    }
    if(!f->v) f->v=gl_alloc((size_t)f->limit*sizeof(Construction));
    if(f->count<f->limit) { f->v[f->count++]=*c; return; }
    if(st) st->truncated++;
    /* Retain composition strata when possible. Within a stratum, replace a
     * dominated candidate; otherwise retain a bounded Pareto sample. */
    int replace=-1;
    bool composition_seen=false;
    for(int i=0;i<f->count;i++) {
        bool same=same_stratum(&f->v[i],c); composition_seen|=same;
        if(same && dominates(c,&f->v[i])) { replace=i; break; }
    }
    if(replace<0 && !composition_seen) {
        for(int i=f->count-1;i>=0 && replace<0;i--) for(int j=0;j<i;j++)
            if(same_stratum(&f->v[i],&f->v[j])) { replace=i; break; }
    }
    if(replace<0) {
        for(int i=f->count-1;i>=0;i--) if(dominates(c,&f->v[i])) { replace=i; break; }
    }
    if(replace>=0) f->v[replace]=*c;
    GL_TRACE("frontier",replace>=0?"replace":"discard",
        gl_json_s(trace_record,"reason","capacity");
        gl_json_i(trace_record,"risk_pairs",c->risk_pairs);
        gl_json_i(trace_record,"risk_stems",c->risk_stems);
        gl_json_i(trace_record,"slot",replace));
}
static void summarize(Construction *c,const Puzzle *p,const Structure *s) {
    c->mutations=0; c->counts_relevant=0; c->pair_counts_relevant=0;
    int total_pairs=0; for(int i=0;i<s->n;i++) total_pairs+=s->partner[i]>i;
    for(int k=0;k<4;k++) if(p->min[k]>0 || p->max[k]<p->n) c->counts_relevant|=1<<k;
    for(int k=0;k<PAIR_KINDS;k++) if(p->pair_min[k]>0 || p->pair_max[k]<total_pairs) c->pair_counts_relevant|=1<<k;
    for(int i=0;i<p->n;i++) if(c->seq[i] && c->seq[i]!=p->initial[i]) c->mutations++;
}
bool assemble(const Puzzle *p,const Structure *s,Library *l,int limit,Frontier *result,Stats *st,struct json_object *trace) {
    double started=gl_now(),initial_energy_ms=st->energy_ms; Frontier *states=gl_alloc((size_t)s->count*sizeof(Frontier)); bool ok=false;
    for(int id=0;id<s->count;id++)
        if(!component_connections(s,p,NULL,id,st)) goto done;
    for(int order=0;order<s->count;order++) {
        int id=s->postorder[order]; const Component *n=&s->nodes[id];
        Frontier joined={.limit=limit}; Construction empty={0}; frontier_add(&joined,&empty,st);
        struct json_object *joins=json_object_new_array();
        for(int child=n->first_child;child>=0;child=s->nodes[child].next_sibling) {
            Frontier next={.limit=limit};
            int input_states=joined.count,child_states=states[child].count;
            uint64_t rejected_before=st->rejected,combo_before=st->combinations;
            for(int a=0;a<joined.count;a++) for(int b=0;b<states[child].count;b++) {
                st->combinations++; Construction c=joined.v[a]; c.energy_known=false;
                for(int i=0;i<p->n;i++) if(states[child].v[b].seq[i]) c.seq[i]=states[child].v[b].seq[i];
                for(int k=0;k<s->count;k++) if(states[child].v[b].template_for_node[k]) c.template_for_node[k]=states[child].v[b].template_for_node[k];
                for(int k=0;k<s->count;k++) if(states[child].v[b].local_family_for_node[k]) c.local_family_for_node[k]=states[child].v[b].local_family_for_node[k];
                Domains d;
                if(!construction_domains(p,s,&c,&d,st)) { st->rejected++; continue; }
                compatibility_measure(&c,s);
                summarize(&c,p,s); frontier_add(&next,&c,st);
            }
            free(joined.v); free(states[child].v); states[child].v=NULL; joined=next;
            struct json_object *join=json_object_new_object();
            gl_json_i(join,"child",child); gl_json_i(join,"input_states",input_states); gl_json_i(join,"child_states",child_states);
            gl_json_i(join,"candidate_joins",(int64_t)(st->combinations-combo_before));
            gl_json_i(join,"constraint_rejections",(int64_t)(st->rejected-rejected_before));
            gl_json_i(join,"retained",joined.count); gl_json_i(join,"frontier_limit",limit);
            json_object_array_add(joins,join);
            if(!joined.count) break;
        }
        struct json_object *entry=json_object_new_object(),*used=json_object_new_array();
        gl_json_i(entry,"component",id); gl_json_s(entry,"type",gl_types[n->type]);
        uint64_t before=st->variants,pruned=st->truncated;
        uint64_t fc=st->fallback_calls,fs=st->fallback_successes,pc=st->parametric_candidates;
        uint64_t covered=st->template_covered_states;
        states[id].limit=limit;
        if(n->type==ROOT) {
            states[id]=joined; joined.v=NULL;
            for(int k=0;k<states[id].count;k++) thermodynamics_component(&states[id].v[k],&s->nodes[1],s,st);
        }
        else {
            Template templates[64]; int count=library_query(l,n->type,n->count,templates,64,st);
            /* Replay every original beam insertion in its original order. An
             * evicted sequence can otherwise re-enter through an alias policy.
             * Cache only representative schedules with aliases, before energy
             * scoring; use the old path if the 4 MiB scratch budget is exceeded. */
            int representative[64],slot[64],slots=0;
            for(int k=0;k<count;k++) {
                representative[k]=k; slot[k]=-1;
                for(int j=0;j<k;j++) if(templates_equivalent_in_domains(&templates[j],&templates[k],n,p)) {
                    representative[k]=representative[j];
                    if(slot[representative[k]]<0) slot[representative[k]]=slots++;
                    break;
                }
            }
            size_t entries=(size_t)slots*joined.count;
            bool memoize=!l->disable_instantiation_cache && entries && entries<=4u*1024u*1024u/(sizeof(Construction)+1);
            Construction *memo=memoize?gl_alloc(entries*sizeof(*memo)):NULL;
            uint8_t *valid=memoize?gl_alloc(entries):NULL;
            uint8_t *supported=gl_alloc((size_t)joined.count);
            /* New families must add sequence diversity, not let old outputs
             * re-enter after eviction. Keep exact owned strings (<=4 MiB), or
             * reconstruct on demand if this optional scratch would overflow.
             * The original template stream is always replayed unchanged. */
            size_t width=(size_t)n->count+1,keys=(size_t)count*joined.count;
            bool save_keys=keys && keys<=4u*1024u*1024u/width;
            char *legacy_keys=save_keys?gl_alloc(keys*width):NULL;
            st->template_states+=(uint64_t)joined.count;
            for(int k=0;k<count;k++) {
                json_object_array_add(used,json_object_new_int64(templates[k].id));
                for(int a=0;a<joined.count;a++) {
                    Construction c;
                    bool made;
                    int rep=representative[k];
                    size_t index=slot[rep]<0?0:(size_t)slot[rep]*joined.count+a;
                    if(memoize && rep!=k) {
                        made=valid[index];
                        if(made) { c=memo[index]; c.template_for_node[id]=(uint16_t)templates[k].id; }
                        st->equivalent_instantiations_reused++;
                    } else {
                        made=template_instantiate(&templates[k],n,p,s,&joined.v[a],&c,st);
                        if(memoize && slot[k]>=0) {
                            valid[index]=made;
                            if(made) memo[index]=c;
                        }
                    }
                    if(made) {
                        supported[a]=1;
                        if(save_keys) {
                            char *key=legacy_keys+((size_t)k*joined.count+a)*width;
                            key[0]=1;
                            for(int z=0;z<n->count;z++) key[z+1]=c.seq[n->positions[z]];
                        }
                        summarize(&c,p,s); thermodynamics_component(&c,n,s,st); frontier_add(&states[id],&c,st);
                    }
                    else st->rejected++;
                }
            }
            free(valid); free(memo);
            /* Append new proposals only after replaying the entire legacy
             * insertion stream. No sorting or deduplication ahead of the beam. */
            Construction *local=gl_alloc((size_t)l->local_candidates*sizeof(*local));
            for(int a=0;a<joined.count;a++) {
                st->template_covered_states+=supported[a];
                int nc=component_local_candidates(l,n,p,s,&joined.v[a],!supported[a],
                                                  local,l->local_candidates,st);
                for(int k=0;k<nc;k++) {
                    bool equivalent=false;
                    if(supported[a]) for(int t=0;t<count && !equivalent;t++) {
                        if(save_keys) {
                            const char *key=legacy_keys+((size_t)t*joined.count+a)*width;
                            if(!key[0]) continue;
                            equivalent=true;
                            for(int z=0;z<n->count;z++) if(key[z+1]!=local[k].seq[n->positions[z]]) { equivalent=false; break; }
                        } else {
                            Construction old;
                            if(template_instantiate(&templates[t],n,p,s,&joined.v[a],&old,st))
                                equivalent=!memcmp(old.seq,local[k].seq,GL_MAX+1);
                        }
                    }
                    if(equivalent) { st->parametric_equivalent_skipped++; continue; }
                    if(supported[a]) st->parametric_novel_candidates++;
                    summarize(&local[k],p,s); thermodynamics_component(&local[k],n,s,st);
                    frontier_add(&states[id],&local[k],st);
                }
            }
            free(local); free(supported); free(legacy_keys);
        }
        free(joined.v);
        json_object_object_add(entry,"template_ids",used);
        json_object_object_add(entry,"child_joins",joins);
        gl_json_i(entry,"variants_instantiated",(int64_t)(st->variants-before));
        gl_json_i(entry,"template_input_states",n->type==ROOT?0:joined.count);
        gl_json_i(entry,"template_covered_input_states",(int64_t)(st->template_covered_states-covered));
        gl_json_i(entry,"fallback_calls",(int64_t)(st->fallback_calls-fc));
        gl_json_i(entry,"fallback_successes",(int64_t)(st->fallback_successes-fs));
        gl_json_i(entry,"parametric_candidates",(int64_t)(st->parametric_candidates-pc));
        gl_json_i(entry,"retained",states[id].count); gl_json_i(entry,"approximate_discards",(int64_t)(st->truncated-pruned));
        GL_TRACE("assembly","component",
            json_object_object_add(trace_record,"decisions",json_object_get(entry)));
        json_object_array_add(trace,entry);
        if(!states[id].count) goto done;
    }
    *result=states[0]; states[0].v=NULL; ok=result->count>0;
done:
    for(int i=0;i<s->count;i++) free(states[i].v);
    free(states); double elapsed=gl_now()-started; st->assembly_ms+=elapsed;
    st->assembly_nonphysical_ms+=elapsed-(st->energy_ms-initial_energy_ms); return ok;
}
