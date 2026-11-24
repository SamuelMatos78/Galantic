#include "galantic.h"
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static void tree(const char *ss,ComponentType expected,int expected_count) {
    Structure s; char error[256]; assert(structure_parse(&s,ss,error,sizeof(error)));
    int seen[GL_MAX]={0},found=0,order[GL_NODES];
    for(int k=0;k<s.count;k++) order[s.postorder[k]]=k;
    for(int k=0;k<s.count;k++) {
        const Component *n=&s.nodes[k]; found+=n->type==expected;
        for(int j=0;j<n->count;j++) { assert(s.owner[n->positions[j]]==k); seen[n->positions[j]]++; }
        for(int c=n->first_child;c>=0;c=s.nodes[c].next_sibling) { assert(s.nodes[c].parent==k); assert(order[c]<order[k]); }
        for(int j=0;j<n->interface_count;j++) assert(s.partner[n->interfaces[j].left]==n->interfaces[j].right);
    }
    for(int i=0;i<s.n;i++) assert(seen[i]==1);
    assert(found==expected_count); structure_free(&s);
}
static bool brute(const Puzzle *p,const Domains *d,int pos,int *counts) {
    if(pos==p->n) { for(int b=0;b<4;b++) if(counts[b]<p->min[b] || counts[b]>p->max[b]) return false; return true; }
    for(int b=0;b<4;b++) if(d->d[pos]&(1<<b)) { counts[b]++; bool ok=brute(p,d,pos+1,counts); counts[b]--; if(ok) return true; }
    return false;
}
static uint32_t rng=0x12345678;
static uint32_t random32(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static void compatibility_oracle(void) {
    const char *shapes[] = {
        ".", "...................", "((.....))", "((.((........))..))",
        "...(((....)))..((....))...", "((..((...))..((...))..))",
        "((..((..((...))..))..((.....))..))", ".(.((.(....).).))..."
    };
    char error[256];
    for (size_t shape = 0; shape < sizeof(shapes) / sizeof(*shapes); shape++) {
        Structure s;
        assert(structure_parse(&s, shapes[shape], error, sizeof(error)));
        for (int trial = 0; trial < 500; trial++) {
            Construction c = {0};
            for (int i = 0; i < s.n; i++)
                c.seq[i] = gl_bases[random32() % (trial % 2 ? 5 : 4)];
            int contacts = 0, distant = 0, stacks = 0;
            for (int i = 0; i < s.n; i++)
                for (int j = i + 4; j < s.n; j++) {
                    if (s.partner[i] == j || !gl_pair(c.seq[i], c.seq[j]))
                        continue;
                    contacts++;
                    int a = s.owner[i], b = s.owner[j];
                    distant += a != b && s.nodes[a].parent != b && s.nodes[b].parent != a;
                    stacks += j - i >= 6 && s.partner[i + 1] != j - 1 &&
                              gl_pair(c.seq[i + 1], c.seq[j - 1]);
                }
            compatibility_measure(&c, &s);
            assert(c.risk_pairs == contacts && c.risk_nonadjacent == distant && c.risk_stems == stacks);
        }
        structure_free(&s);
    }
}
static void supports(const Puzzle *p,const Domains *d,int pos,int *counts,int mutations,char *seq,uint8_t *out) {
    if(pos==p->n) {
        for(int b=0;b<4;b++) if(counts[b]<p->min[b] || counts[b]>p->max[b]) return;
        if(mutations<p->mut_min || mutations>p->mut_max) return;
        for(int i=0;i<p->n;i++) out[i]|=1<<gl_base(seq[i]);
        return;
    }
    for(int b=0;b<4;b++) if(d->d[pos]&(1<<b)) {
        counts[b]++; seq[pos]=gl_bases[b]; supports(p,d,pos+1,counts,mutations+(seq[pos]!=p->initial[pos]),seq,out); counts[b]--;
    }
}
int main(void) {
    compatibility_oracle();
    tree("(((...)))",STEM,1); tree("(((...)))",HAIRPIN,1);
    tree("..((..((...))..))...",INTERNAL_LOOP,1);
    tree("((.((...))))",BULGE,1);
    tree("((..((...))..((...))..))",MULTILOOP,1);
    tree("...((...))..((...))...",STEM,2);
    tree("...............",EXTERNAL_REGION,1);
    Structure s; char error[256];
    assert(!structure_parse(&s,"([..)]",error,sizeof(error)));
    assert(!structure_parse(&s,")(",error,sizeof(error)));
    assert(!structure_parse(&s,"((..)",error,sizeof(error)));
    Puzzle parsed; char puzzle_error[256];
    FILE *puzzle_corpus=fopen("local-data/puzzles/puzzle-5701158.json","r");
    if(puzzle_corpus) {
        fclose(puzzle_corpus);
        assert(puzzle_load(&parsed,"local-data/puzzles/puzzle-5701158.json",puzzle_error,sizeof(puzzle_error)));
        assert(!strcmp(parsed.objective_type,"single"));
        bool objective_type_pending=false,shape_supported=false;
        for(size_t i=0;i<json_object_array_length(parsed.unsupported);i++)
            objective_type_pending |= !strcmp(json_object_get_string(json_object_array_get_idx(parsed.unsupported,i)),"type");
        for(int i=0;i<parsed.constraint_count;i++)
            shape_supported |= !strcmp(parsed.constraints[i].name,"SHAPE") && parsed.constraints[i].limit==0 &&
                               parsed.constraints[i].kind==CT_SHAPE;
        assert(!objective_type_pending && shape_supported);
        json_object_put(parsed.unsupported);
        const char *supported_puzzles[]={"puzzle-11098074.json","puzzle-11098075.json",
            "puzzle-11098076.json","puzzle-5512076.json","puzzle-5823971.json",NULL};
        char puzzle_path[256];
        for(int i=0;supported_puzzles[i];i++) {
            snprintf(puzzle_path,sizeof(puzzle_path),"local-data/puzzles/%s",supported_puzzles[i]);
            assert(puzzle_load(&parsed,puzzle_path,puzzle_error,sizeof(puzzle_error)));
            assert(json_object_array_length(parsed.unsupported)==0);
            if(!strcmp(supported_puzzles[i],"puzzle-5512076.json")) assert(parsed.shift_limit==5);
            json_object_put(parsed.unsupported);
        }
        assert(puzzle_load(&parsed,"local-data/puzzles/puzzle-13570997.json",puzzle_error,sizeof(puzzle_error)));
        assert(parsed.n==1317 && json_object_array_length(parsed.unsupported)==3);
        assert(!strcmp(json_object_get_string(json_object_array_get_idx(parsed.unsupported,0)),"SCRIPT"));
        assert(!strcmp(json_object_get_string(json_object_array_get_idx(parsed.unsupported,1)),"SCRIPT"));
        assert(!strcmp(json_object_get_string(json_object_array_get_idx(parsed.unsupported,2)),"requested_folder_not_implemented"));
        assert(parsed.soft_constraints && parsed.constraints[2].kind==CT_CONSECUTIVE);
        assert(structure_parse(&s,parsed.target,error,sizeof(error)) && s.n==1317);
        structure_free(&s); json_object_put(parsed.unsupported);
    }
    assert(puzzle_load(&parsed,"fixtures/consecutive_soft_ui.json",puzzle_error,sizeof(puzzle_error)));
    assert(parsed.soft_constraints && parsed.rscript_ui_only);
    assert(json_object_array_length(parsed.unsupported)==0 && parsed.constraint_count==1);
    assert(parsed.constraints[0].kind==CT_CONSECUTIVE && parsed.constraints[0].base==0 && parsed.constraints[0].limit==4);
    assert(structure_parse(&s,parsed.target,error,sizeof(error)));
    assert(constraints_complete(&parsed,&s,"AAAU"));
    assert(!constraints_complete(&parsed,&s,"AAAA"));
    Domains run_domains={0}; Construction forced_run={0}; strcpy(forced_run.seq,"AAAA");
    assert(!constraints_necessary(&parsed,&s,&forced_run,&run_domains,NULL));
    struct json_object *run_report=constraints_json(&parsed,&s,"AAAU",NULL),*run_row=json_object_array_get_idx(run_report,0),*run_status=NULL;
    assert(json_object_object_get_ex(run_row,"status",&run_status) && !strcmp(json_object_get_string(run_status),"SATISFIED"));
    json_object_put(run_report); structure_free(&s); json_object_put(parsed.unsupported);
    assert(puzzle_load(&parsed,"fixtures/unsupported_soft_object.json",puzzle_error,sizeof(puzzle_error)));
    assert(parsed.soft_constraints && json_object_array_length(parsed.unsupported)==1);
    assert(parsed.constraints[0].kind==CT_UNKNOWN && parsed.min[0]==0);
    json_object_put(parsed.unsupported);
    assert(puzzle_load(&parsed,"fixtures/unknown_rscript.json",puzzle_error,sizeof(puzzle_error)));
    assert(!parsed.rscript_ui_only && json_object_array_length(parsed.unsupported)==1);
    assert(!strcmp(json_object_get_string(json_object_array_get_idx(parsed.unsupported,0)),"rscript"));
    json_object_put(parsed.unsupported);
    Puzzle shape={.n=5,.mut_max=5,.max={5,5,5,5},.constraint_count=1};
    strcpy(shape.target,"(...)"); strcpy(shape.initial,"AAAAA"); memset(shape.domains,15,shape.n);
    shape.constraints[0]=(Constraint){.kind=CT_SHAPE,.base=-1,.pair_type=-1,.limit=0};
    strcpy(shape.constraints[0].name,"SHAPE");
    assert(structure_parse(&s,shape.target,error,sizeof(error)));
    const char *shape_seq="GAAAC";
    assert(constraints_complete(&shape,&s,shape_seq));
    struct json_object *shape_report=constraints_json(&shape,&s,shape_seq,NULL),*shape_row=NULL,*shape_status=NULL;
    shape_row=json_object_array_get_idx(shape_report,0);
    assert(json_object_object_get_ex(shape_row,"status",&shape_status) &&
           !strcmp(json_object_get_string(shape_status),"PENDING_PHYSICAL")); json_object_put(shape_report);
    shape_report=constraints_json(&shape,&s,shape_seq,"(...)"); shape_row=json_object_array_get_idx(shape_report,0);
    assert(json_object_object_get_ex(shape_row,"status",&shape_status) &&
           !strcmp(json_object_get_string(shape_status),"SATISFIED")); json_object_put(shape_report);
    shape_report=constraints_json(&shape,&s,shape_seq,"....."); shape_row=json_object_array_get_idx(shape_report,0);
    assert(json_object_object_get_ex(shape_row,"status",&shape_status) &&
           !strcmp(json_object_get_string(shape_status),"VIOLATED")); json_object_put(shape_report);
    structure_free(&s);
    for(int trial=0;trial<20000;trial++) {
        Puzzle p={0}; Domains d={0}; int count[4]={0}; p.n=1+(int)(random32()%6);
        for(int i=0;i<p.n;i++) d.d[i]=(uint8_t)(random32()%16);
        for(int b=0;b<4;b++) { p.min[b]=(int)(random32()%(p.n+2)); p.max[b]=(int)(random32()%(p.n+2)); }
        assert(counts_feasible(&p,&d,NULL)==brute(&p,&d,0,count));
    }
    Puzzle p={.n=4,.mut_max=4,.max={4,4,4,4},.min={2,2,0,0}};
    Domains d={.d={3,12,12,12}};
    /* A and U individually appear feasible under looser min=1, but share one
     * position: their combined demand cannot fit that position. */
    p.min[0]=p.min[1]=1; assert(!counts_feasible(&p,&d,NULL));
    assert(structure_parse(&s,"....",error,sizeof(error)));
    strcpy(p.initial,"AAAA"); p.min[0]=3; p.min[1]=1; p.max[0]=3;
    d=(Domains){.d={3,1,1,1}};
    assert(constraints_propagate(&p,&s,&d,NULL)); assert(d.d[0]==2);
    structure_free(&s);
    p=(Puzzle){.n=9,.mut_max=9,.max={9,9,9,9}}; strcpy(p.initial,"GAAAAAAAA");
    assert(structure_parse(&s,"(((...)))",error,sizeof(error)));
    memset(d.d,15,9); d.d[0]=4;
    assert(constraints_propagate(&p,&s,&d,NULL)); assert(d.d[8]==(2|8));
    d.d[8]=1; assert(!constraints_propagate(&p,&s,&d,NULL)); structure_free(&s);
    p=(Puzzle){.n=4,.mut_max=0,.max={4,4,4,4}};
    strcpy(p.initial,"AAAA");
    assert(structure_parse(&s,"....",error,sizeof(error)));
    d=(Domains){.d={15,15,15,15}};
    Stats unlimited_composition={0};
    assert(constraints_propagate(&p,&s,&d,&unlimited_composition));
    assert(d.d[0]==1 && d.d[3]==1 && unlimited_composition.residual_tests==0);
    d=(Domains){.d={2,15,15,15}};
    assert(!constraints_propagate(&p,&s,&d,NULL));
    structure_free(&s);
    for(int trial=0;trial<3000;trial++) {
        Puzzle sample={0}; Domains input={0}; char ss[7]={0},seq[7]={0}; uint8_t support[GL_MAX]={0}; int counts[4]={0};
        sample.n=1+(int)(random32()%5);
        for(int i=0;i<sample.n;i++) { ss[i]='.'; sample.initial[i]=gl_bases[random32()%4]; input.d[i]=(uint8_t)(1+random32()%15); }
        for(int b=0;b<4;b++) { sample.min[b]=(int)(random32()%2); sample.max[b]=(int)(random32()%(sample.n+1)); }
        sample.mut_min=(int)(random32()%(sample.n+1)); sample.mut_max=(int)(random32()%(sample.n+1));
        supports(&sample,&input,0,counts,0,seq,support);
        assert(structure_parse(&s,ss,error,sizeof(error)));
        Domains propagated=input; bool ok=constraints_propagate(&sample,&s,&propagated,NULL);
        if(support[0]) {
            assert(ok);
            for(int i=0;i<sample.n;i++) assert((propagated.d[i]&support[i])==support[i]);
        }
        structure_free(&s);
    }
    puts("PASS: structural ownership/nesting/interfaces; 4,000 risk comparisons; 20,000 exact flow vs exhaustive assignments; 3,000 joint count/mutation support checks; capacity/lock propagation");
    return 0;
}
