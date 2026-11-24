#include "vienna_search.h"
#include "research.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ViennaRNA/constraints/hard.h>
#include <ViennaRNA/eval/structures.h>
#include <ViennaRNA/mfe/global.h>
#include <ViennaRNA/params/constants.h>
#include <ViennaRNA/structures/pairtable.h>
#include <ViennaRNA/vrna_config.h>

const char *vienna_search_version(void) {
    return VRNA_VERSION;
}

static vrna_fold_compound_t *fold_compound(const char *seq) {
    vrna_md_t md;
    vrna_md_set_default(&md);
    md.temperature=37.;
    md.dangles=2;
    return vrna_fold_compound(seq,&md,VRNA_OPTION_MFE);
}

typedef struct {
    char seq[GL_MAX+1];
    Fold fold;
    int gap, tp, errors;
} GapCandidate;

static bool evaluate(GapCandidate *c,const Structure *s,const short *target_pt,ViennaSearch *stats) {
    vrna_fold_compound_t *fc=fold_compound(c->seq);
    if(!fc) return false;
    stats->folds++;
    c->fold.energy=vrna_mfe(fc,c->fold.structure);
    stats->target_evals++;
    int energy=vrna_eval_structure_pt(fc,target_pt);
    vrna_fold_compound_free(fc);
    int partner[GL_MAX];
    if(!isfinite(c->fold.energy) || energy>=INF ||
       !structure_partner_map(c->fold.structure,s->n,partner)) return false;
    c->fold.ok=true;
    c->gap=energy-(int)lround(c->fold.energy*100);
    c->tp=c->errors=0;
    for(int i=0;i<s->n;i++) {
        if(partner[i]==s->partner[i]) c->tp+=partner[i]>i;
        else c->errors+=(partner[i]>i)+(s->partner[i]>i);
    }
    return true;
}

static bool better_shape(const GapCandidate *a,const GapCandidate *b) {
    int cmp=a->tp*b->errors-b->tp*a->errors;
    if(!a->errors || !b->errors) return a->errors<b->errors;
    return cmp>0 || (cmp==0 && a->gap<b->gap);
}

/* SplitMix64 keeps restarts independent of the global library RNG. */
static uint64_t next_random(uint64_t *state) {
    uint64_t x=(*state+=UINT64_C(0x9e3779b97f4a7c15));
    x=(x^(x>>30))*UINT64_C(0xbf58476d1ce4e5b9);
    x=(x^(x>>27))*UINT64_C(0x94d049bb133111eb);
    return x^(x>>31);
}

static int mutable_sites(const Puzzle *p,const Structure *s,Pair sites[GL_MAX]) {
    int count=0;
    for(int i=0;i<s->n;i++) {
        int j=s->partner[i];
        if(j<i && j>=0) continue;
        uint8_t mask=j<0?p->domains[i]:p->pair_domains[i];
        if(gl_pop(mask)>1) sites[count++]=(Pair){i,j};
    }
    return count;
}

static int conflict_sites(const Structure *s,const Fold *fold,const Pair *sites,int count,
                          int nearby[GL_MAX]) {
    int partner[GL_MAX];
    bool near[GL_MAX]={0};
    if(!structure_partner_map(fold->structure,s->n,partner)) return 0;
    for(int i=0;i<s->n;i++) if(partner[i]!=s->partner[i]) {
        near[i]=true;
        if(i>0) near[i-1]=true;
        if(i+1<s->n) near[i+1]=true;
    }
    int found=0;
    for(int i=0;i<count;i++)
        if(near[sites[i].left] || (sites[i].right>=0 && near[sites[i].right]))
            nearby[found++]=i;
    return found;
}

static bool replace_pair(const Puzzle *p,const Structure *s,const Pair *sites,int count,
                         const char *source,Pair at,int z,uint64_t *rng,char *seq) {
    int from=gl_pair_kind(source[at.left],source[at.right]);
    int to=gl_pair_kind(gl_pairs[z][0],gl_pairs[z][1]);
    seq[at.left]=gl_pairs[z][0];
    seq[at.right]=gl_pairs[z][1];
    if(!p->pair_constraints || from==to) return true;
    int counts[PAIR_KINDS];
    target_pair_counts(s,source,counts);
    if(counts[to]<p->pair_max[to] && counts[from]>p->pair_min[from]) return true;

    /* Transfer a pair category in the same proposal when its quota is tight. */
    int start=(int)(next_random(rng)%(uint64_t)count);
    int first_option=(int)(next_random(rng)%6);
    for(int i=0;i<count;i++) {
        Pair donor=sites[(start+i)%count];
        if(donor.right<0 || donor.left==at.left ||
           gl_pair_kind(source[donor.left],source[donor.right])!=to) continue;
        for(int k=0;k<6;k++) {
            int option=(first_option+k)%6;
            if(!(p->pair_domains[donor.left]&(1<<option)) ||
               gl_pair_kind(gl_pairs[option][0],gl_pairs[option][1])!=from) continue;
            seq[donor.left]=gl_pairs[option][0];
            seq[donor.right]=gl_pairs[option][1];
            return true;
        }
    }
    return false;
}

static bool propose(const Puzzle *p,const Structure *s,const Pair *sites,int count,Pair at,
                    const char *source,uint64_t *rng,char *seq) {
    uint8_t mask=at.right<0?p->domains[at.left]:p->pair_domains[at.left];
    for(int z=0;z<(at.right<0?4:6);z++) {
        bool same=at.right<0?source[at.left]==gl_bases[z]:
                  source[at.left]==gl_pairs[z][0] && source[at.right]==gl_pairs[z][1];
        if(same) {
            mask&=~(1<<z);
            break;
        }
    }
    int pick=(int)(next_random(rng)%(uint64_t)gl_pop(mask));
    int z=0;
    for(;z<6;z++) if(mask&(1<<z)) {
        if(pick==0) break;
        pick--;
    }
    memcpy(seq,source,(size_t)s->n+1);
    if(at.right<0) seq[at.left]=gl_bases[z];
    else if(!replace_pair(p,s,sites,count,source,at,z,rng,seq)) return false;
    return constraints_complete(p,s,seq);
}

ViennaSearch vienna_gap_search(const Puzzle *p,const Structure *s,const char *seed,
                               int budget,uint64_t rng,Construction *out,Fold *fold) {
    enum { CACHE_SIZE=1024, CYCLE=384 };
    double started=gl_now();
    ViennaSearch stats={0};
    short *target_pt=vrna_ptable(p->target);
    GapCandidate current={0};
    strcpy(current.seq,seed);
    if(!target_pt || !evaluate(&current,s,target_pt,&stats)) {
        free(target_pt);
        stats.elapsed_ms=gl_now()-started;
        return stats;
    }
    stats.start_gap=current.gap;
    int denominator=2*current.tp+current.errors;
    stats.start_f1=denominator?2.*current.tp/denominator:1.;
    GapCandidate best=current, lowest=current;
    Pair sites[GL_MAX];
    int count=mutable_sites(p,s,sites),near[GL_MAX];
    int nearby=count?conflict_sites(s,&current.fold,sites,count,near):0;
    GapCandidate *cache=gl_alloc(CACHE_SIZE*sizeof(*cache));
    for(int step=0;count && stats.folds<budget && step<budget*32 && best.errors;step++) {
        int offset=step%CYCLE, round=step/CYCLE;
        if(!offset && step) {
            current=round%3==0?best:lowest;
            nearby=conflict_sites(s,&current.fold,sites,count,near);
        }
        bool local=nearby && next_random(&rng)%10<7;
        int index=local?near[next_random(&rng)%(uint64_t)nearby]:
                        (int)(next_random(&rng)%(uint64_t)count);
        GapCandidate trial={0};
        if(!propose(p,s,sites,count,sites[index],current.seq,&rng,trial.seq)) continue;
        size_t slot=(size_t)(research_hash(trial.seq,(size_t)s->n)%CACHE_SIZE);
        if(!strcmp(cache[slot].seq,trial.seq)) {
            trial=cache[slot];
            stats.cache_hits++;
        } else {
            if(!evaluate(&trial,s,target_pt,&stats)) break;
            cache[slot]=trial;
        }
        if(better_shape(&trial,&best)) best=trial;
        if(trial.gap<lowest.gap || (trial.gap==lowest.gap && trial.errors<lowest.errors))
            lowest=trial;

        double weight=round%3==0?12.:round%3==1?4.:0.;
        double temperature=(round%3==0?55.:75.)*(1.-(double)offset/CYCLE)+8.;
        double delta=trial.gap-current.gap+weight*(trial.errors-current.errors);
        double sample=(double)(next_random(&rng)>>11)*0x1p-53;
        if(delta<=0 || sample<exp(-delta/temperature)) {
            current=trial;
            nearby=conflict_sites(s,&current.fold,sites,count,near);
        }
    }
    free(target_pt);
    free(cache);
    stats.ok=true;
    stats.best_gap=lowest.gap;
    stats.elapsed_ms=gl_now()-started;
    memset(out,0,sizeof(*out));
    strcpy(out->seq,best.seq);
    compatibility_measure(out,s);
    for(int i=0;i<p->n;i++) out->mutations+=out->seq[i]!=p->initial[i];
    *fold=best.fold;
    return stats;
}

typedef struct {
    ViennaMotif *result;
    int length, min_gap;
    short *target;
    uint8_t masks[16];
    char sequence[17], constraint[17], min_sequence[17], min_rival[17];
} Motif;

static bool strictly_dominated(Motif *m) {
    char rival[17]={0};
    vrna_fold_compound_t *fc=fold_compound(m->sequence);
    if(!fc) {
        m->result->failed=true;
        return false;
    }
    m->result->folds++;
    bool added=vrna_hc_add_from_db(fc,m->constraint,VRNA_CONSTRAINT_DB_DEFAULT|
                                   VRNA_CONSTRAINT_DB_ENFORCE_BP);
    float mfe=added?vrna_mfe(fc,rival):NAN;
    short *pt=isfinite(mfe) && strlen(rival)==(size_t)m->length?vrna_ptable(rival):NULL;
    bool valid=pt && pt[1]==m->length;
    int gap=0;
    if(valid) {
        int energy=vrna_eval_structure_pt(fc,m->target);
        int other=vrna_eval_structure_pt(fc,pt);
        valid=energy<INF && other<INF;
        gap=energy-other;
    }
    free(pt);
    vrna_fold_compound_free(fc);
    if(!valid) m->result->failed=true;
    if(!valid || gap<=0) return false;
    if(gap<m->min_gap) {
        m->min_gap=gap;
        strcpy(m->min_sequence,m->sequence);
        strcpy(m->min_rival,rival);
    }
    return true;
}

static bool enumerate_motif(Motif *m,int pos) {
    if(pos==m->length) return strictly_dominated(m);
    int j=m->target[pos+1]-1;
    if(j>=0 && j<pos) return enumerate_motif(m,pos+1);
    for(int z=0;z<(j<0?4:6);z++) if(m->masks[pos]&(1<<z)) {
        m->sequence[pos]=j<0?gl_bases[z]:gl_pairs[z][0];
        if(j>=0) m->sequence[j]=gl_pairs[z][1];
        if(!enumerate_motif(m,pos+1)) return false;
    }
    return true;
}

ViennaMotif vienna_motif_check(const Puzzle *p,const Structure *s,int budget) {
    double started=gl_now();
    ViennaMotif result={0};
    /* With the closing pair preserved, replacing the interval changes only
     * its enclosed loops. All terms outside the interval cancel at dangles=2. */
    for(int left=0;left<s->n && result.folds<budget && !result.failed;left++) {
        int right=s->partner[left], length=right-left+1;
        if(length<5 || length>16) continue;
        Motif m={.result=&result,.length=length,.min_gap=INF};
        int assignments=1, pairs=0;
        int remaining=budget-result.folds;
        for(int pos=left;pos<=right;pos++) {
            int partner=s->partner[pos];
            if(partner>=0 && partner<pos) continue;
            pairs+=partner>pos;
            uint8_t mask=partner<0?p->domains[pos]:p->pair_domains[pos];
            int size=gl_pop(mask);
            if(!size || assignments>remaining/size) {
                assignments=0;
                break;
            }
            assignments*=size;
            m.masks[pos-left]=mask;
        }
        if(!assignments || pairs<2) continue;
        char target[17]={0};
        memcpy(target,p->target+left,(size_t)length);
        m.target=vrna_ptable(target);
        if(!m.target) {
            result.failed=true;
            break;
        }
        memset(m.constraint,'.',(size_t)length);
        m.constraint[0]='(';
        m.constraint[length-1]=')';
        result.checked_regions++;
        bool proved=enumerate_motif(&m,0);
        free(m.target);
        if(proved) {
            result.proved=true;
            result.left=left;
            result.right=right;
            result.min_gap=m.min_gap;
            result.assignments=assignments;
            strcpy(result.sequence,m.min_sequence);
            strcpy(result.rival,m.min_rival);
            break;
        }
    }
    result.elapsed_ms=gl_now()-started;
    return result;
}
