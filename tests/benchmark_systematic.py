"""Warm-checkpoint, equal new-MFE-budget comparisons of the three engines.
Only copies of the preserved checkpoint are ever passed to a solver.
"""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
PRESERVED=ROOT/'local-data/results/persistent-research/5701158.state.json'
ARCHIVE=ROOT/'analysis/baselines/persistent-research.tar.gz'
SOLVER=ROOT/'build/galantic-solve'
LIB=ROOT/'data/galantic.glb'
parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--output',type=Path,default=ROOT/'local-data/results/systematic-search')
parser.add_argument('--folds',type=int,default=64)
parser.add_argument('--reuse-measured',action='store_true',help='finish an interrupted benchmark using verified existing reports/states')
args=parser.parse_args();args.output.mkdir(parents=True,exist_ok=True)
env=dict(os.environ)
FOLD=shutil.which(env.get('RNAFOLD_BIN','/home/samuelm/.local/bin/RNAfold'));assert FOLD
EVAL=shutil.which(env.get('RNAEVAL_BIN','/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval'));assert EVAL
env.update(RNAFOLD_BIN=FOLD,RNAEVAL_BIN=EVAL)

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def load(path):return json.loads(path.read_text())
def run(command,path):
    print(path.name,flush=True);start=time.monotonic()
    if args.reuse_measured and path.exists():
        previous=load(path)
        if previous.get('status')!='INCOMPLETE':
            previous['benchmark_process_ms']=None
            return previous
    p=subprocess.run([*map(str,command),'--out',str(path)],env=env,cwd=ROOT,text=True,capture_output=True,timeout=1800)
    assert p.returncode in (0,1),(p.returncode,p.stderr,p.stdout[:300])
    r=load(path);r['benchmark_process_ms']=(time.monotonic()-start)*1000
    return r

def partners(ss):
    stack=[];p=[-1]*len(ss)
    for i,c in enumerate(ss):
        if c=='(':stack.append(i)
        elif c==')':j=stack.pop();p[i]=j;p[j]=i
        else:assert c=='.'
    assert not stack;return p

def diagnose(c,target):
    p,t=partners(c['predicted_structure']),partners(target)
    tp=sum(t[i]>i and t[i]==p[i] for i in range(len(t)))
    fp=sum(p[i]>i and p[i]!=t[i] for i in range(len(t)))
    fn=sum(t[i]>i and p[i]!=t[i] for i in range(len(t)))
    assert (c['tp'],c['fp'],c['fn'])==(tp,fp,fn)
    assert abs(c['f1']-(2*tp/(2*tp+fp+fn) if 2*tp+fp+fn else 1))<1e-12

def audit(state):
    o=load(state)['payload'];ctx=json.loads(o['context']);t=partners(ctx['target']);lim=ctx['limits']
    records={c['sequence']:c for c in o['candidates']};assert len(records)==len(o['candidates'])
    evidence=Path(str(state)+'.evidence');journal=[]
    if evidence.exists():
        for file in evidence.rglob('*.json'):
            if file.name=='context.json':continue
            e=load(file)['payload'];assert e['context']==o['context'];journal.append(e['candidate'])
    for c in [*records.values(),*journal]:
        seq=c['sequence'];assert len(seq)==len(t) and set(seq)<=set('AUGC')
        for i,ch in enumerate(seq):
            assert ctx['domains'][i]&(1<<'AUGC'.index(ch))
            assert ctx['locks'][i]!='x' or ch==ctx['initial'][i]
        assert all(lim[2*k]<=seq.count(ch)<=lim[2*k+1] for k,ch in enumerate('AUGC'))
        counts=[0,0,0];oriented=['GC','CG','AU','UA','GU','UG']
        for i,j in enumerate(t):
            if j>i:
                pair=seq[i]+seq[j];k=oriented.index(pair);counts[2 if k<2 else 0 if k<4 else 1]+=1
                assert not ctx['pair_domains'][i] or ctx['pair_domains'][i]&(1<<k)
        assert all(lim[8+2*k]<=counts[k]<=lim[9+2*k] for k in range(3))
        mut=sum(a!=b for a,b in zip(seq,ctx['initial']));assert lim[14]<=mut<=lim[15]
        if c['state']=='EVALUATED':diagnose(c,ctx['target'])
    evaluated={c['sequence']:c for c in [*records.values(),*journal] if c['state']=='EVALUATED'}
    return o,evaluated,journal

def independent_fold(c):
    ledger=args.output/'audit-folds.jsonl'
    with ledger.open('a') as f:f.write(json.dumps({'calls':1,'purpose':'independent-final-MFE','sequence_sha256':hashlib.sha256(c['sequence'].encode()).hexdigest()})+'\n')
    p=subprocess.run([FOLD,'--noPS','--dangles=2','--temp=37'],input=c['sequence']+'\n',env=env,text=True,capture_output=True,check=True,timeout=30)
    ss=next(x.split()[0] for x in p.stdout.splitlines() if x and x[0] in '.(' and len(x.split()[0])==len(c['sequence']))
    assert ss==c['predicted_structure']

original=sha(PRESERVED);original_library=sha(LIB);base=load(PRESERVED)['payload']
if args.reuse_measured:
    checks=load(args.output/'validation/checks.json')
    for filename,fingerprint in checks['source_sha256'].items():
        assert sha(ROOT/filename)==fingerprint,('measured source differs',filename)
    for name in ('preserved-research','cooperative','systematic-only','cooperative-energy'):
        report=load(args.output/(name+'.json'));context=json.loads(load(args.output/(name+'.state.json'))['payload']['context'])
        assert report['rnafold_calls_total']==base['folds']+args.folds
        assert context['engine_executable_fnv1a64']==json.loads(base['context'])['engine_executable_fnv1a64']
        assert context['target']==json.loads(base['context'])['target']

# The checkpoint is authoritative; historical report snapshots may be older.
initial_best=max((c for c in base['candidates'] if c['state']=='EVALUATED'),key=lambda c:(c['f1'],-c['fp']))
common=[ROOT/'local-data/puzzles/puzzle-5701158.json','--research','--library',LIB,'--research-rnafold',FOLD,'--candidate-limit','128','--research-seed','1','--research-nodes','50000','--research-packet','4','--research-max-steps','2000','--research-memory','512MiB','--research-max-state','512MiB','--research-max-candidates','8192']
experiments=[]
with tempfile.TemporaryDirectory(prefix='galantic-before-systematic-') as d:
    d=Path(d)
    with tarfile.open(ARCHIVE) as tar:tar.extractall(d,filter='data')
    subprocess.run(['make','-C',str(d),'build/galantic-solve'],capture_output=True,check=True)
    old=d/'build/galantic-solve';old_sha=sha(old)
    variants=[('preserved-research',old,[]),('cooperative',SOLVER,['--systematic']),('systematic-only',SOLVER,['--systematic-only']),('cooperative-energy',SOLVER,['--systematic','--target-evals','16']),('assembler-led',SOLVER,['--systematic','--research-strategies','glb,csp,parametric','--systematic-share','1000000']),('reverse-led',SOLVER,['--systematic','--research-strategies','mutation,recombination,conflict,diversity','--systematic-share','1000000'])]
    for name,binary,options in variants:
        state=args.output/(name+'.state.json')
        assert not state.exists() or args.reuse_measured,'choose a fresh --output to avoid mixing trials'
        if not state.exists():shutil.copy2(PRESERVED,state)
        r=run([binary,*common,*options,'--research-state',state,'--max-folds',args.folds,'--systematic-nodes','100000'] if options else [binary,*common,'--research-state',state,'--max-folds',args.folds],args.output/(name+'.json'))
        assert r['rnafold_calls_run']==args.folds,(name,r['stop_reason'],r['rnafold_calls_run'])
        assert r['rnafold_calls_total']==base['folds']+args.folds
        o,all_evaluated,journal=audit(state)
        assert o['folds']==r['rnafold_calls_total'],('report/state budget mismatch',name)
        assert r['best']['sequence'] in all_evaluated
        independent_fold(r['best'])
        new=[c for seq,c in all_evaluated.items() if seq not in {x['sequence'] for x in base['candidates']}]
        useful_recomb=[c for c in new if c['strategy']=='recombination' and c.get('donor') and c['f1']>initial_best['f1']]
        by_id={c['id']:c for c in o['candidates']}
        def correct(c):
            t,p=partners(json.loads(o['context'])['target']),partners(c['predicted_structure'])
            return {(i,j) for i,j in enumerate(t) if j>i and p[i]==j}
        recomb_local=[c for c in new if c['strategy']=='recombination' and c.get('parent') in by_id and correct(c)-correct(by_id[c['parent']])]
        repairs=[c for c in new if c['strategy'] in ('conflict','mutation','diversity') and c.get('parent') in by_id]
        recovered=[c for c in repairs if correct(c)-correct(by_id[c['parent']])]
        conflict_removed=[c for c in repairs if c.get('source_conflicts_removed',0)>0]
        improvements=[h for h in r['history'] if h['folds']>base['folds'] and h['improvement']]
        arms_before={a['name']:a for a in base['arms']}
        arm_delta={a['strategy']:{k:a[k]-arms_before[a['strategy']][{'progress_events':'progress'}.get(k,k)] for k in ('folds','proposed','accepted','progress_events')} for a in r['strategies']}
        experiment={k:r.get(k) for k in ('status','solver_status','stop_reason','rnafold_calls_run','rnafold_calls_total','best_f1_before_run','best_f1_after_run','candidate_count','unique_predicted_structures','union_correct_target_pairs','union_complete_stems','union_correct_components','contributing_candidates','lower_f1_contributors','recombinations','reused_contributions','duplicates_reused','checkpoint_bytes','peak_rss_bytes','total_ms','benchmark_process_ms','systematic','systematic_nodes_run','evidence_bytes_run')}
        experiment.update(name=name,best={k:r['best'][k] for k in ('sequence','f1','tp','fp','fn','energy_kcal_mol','complete_stems','correct_components')},unique_evaluated_on_disk=len(all_evaluated),new_unique_evaluated=len(new),new_unique_predicted_structures=len({c['predicted_structure'] for c in new}),evidence_records=len(journal),evidence_file_bytes=sum(f.stat().st_size for f in Path(str(state)+'.evidence').rglob('*') if f.is_file()) if journal else 0,new_recombinations_strictly_improving_global_f1=len(useful_recomb),improvement_events=improvements,strategy_deltas=arm_delta,report=name+'.json',resume_command=r['resume_command'])
        for k in ('duplicates_reused','recombinations','reused_contributions'):
            oldkey={'duplicates_reused':'duplicates'}.get(k,k);experiment[k+'_run']=r[k]-base[oldkey]
        experiment.update(new_recombinations_recovering_parent_missing_pairs=len(recomb_local),new_structural_descendants=len(repairs),new_structural_descendants_recovering_parent_missing_pairs=len(recovered),new_structural_descendants_removing_parent_competing_pairs=len(conflict_removed),time_per_strict_f1_improvement_ms=r['total_ms']/sum(h['best_f1']>initial_best['f1'] for h in improvements) if any(h['best_f1']>initial_best['f1'] for h in improvements) else None)
        experiment['physical_duplicate_rate_new']=1-len(new)/r['rnafold_calls_run']
        gaps=[c['target_minus_competitor_kcal_mol'] for c in journal if c['target_energy_known']]
        experiment.update(known_target_energy_gaps=len(gaps),target_gap_min=min(gaps) if gaps else None,target_gap_max=max(gaps) if gaps else None)
        proposals=sum(x['proposed'] for x in arm_delta.values());experiment['duplicate_rate_proposals']=experiment['duplicates_reused_run']/proposals if proposals else None
        experiments.append(experiment)
    # Same physical budget split into two invocations: all old knowledge and
    # the deterministic systematic continuation must survive the boundary.
    state=args.output/'split.state.json'
    if not state.exists():shutil.copy2(PRESERVED,state)
    phases=[]
    for i,budget in enumerate((args.folds//2,args.folds-args.folds//2)):
        phases.append(run([SOLVER,*common,'--systematic','--research-state',state,'--max-folds',budget,'--systematic-nodes','100000'],args.output/f'split-phase{i+1}.json'))
    _,split_evaluated,_=audit(state);_,continuous_evaluated,_=audit(args.output/'cooperative.state.json')
    assert set(split_evaluated)==set(continuous_evaluated),'process boundary changed admitted evaluated set'
    cursor=phases[-1]['systematic'];reference=experiments[1]['systematic']
    for key in ('partial_sequence','stack','closed','leaves','nodes','ticks','pending'):assert cursor[key]==reference[key],key
    split_summary={'folds_run':[x['rnafold_calls_run'] for x in phases],'best_f1':[x['best_f1_after_run'] for x in phases],'equal_evaluated_set':True,'equal_persistent_cursor':True,'checkpoint_preserved_before_run':original}
    # Legacy path is not replaced: compare complete physical histories on a
    # constrained fixture under an identical, small budget.
    legacy=[]
    for name,binary in [('before',old),('after',SOLVER)]:
        legacy.append(run([binary,ROOT/'fixtures/components_repair.json','--library',LIB,'--glb-mode','legacy','--candidate-limit','8','--max-folds','16','--max-evals','0'],args.output/f'legacy-{name}.json'))
    assert legacy[0]['candidate']==legacy[1]['candidate'] and legacy[0]['validation_history']==legacy[1]['validation_history']

# Real physical oracles: all 96 canonical strings of a too-short hairpin are
# enumerated independently, then matched to the solver's durable leaves.
short=args.output/'real-impossible.json';short.write_text(json.dumps({'secstruct':'(..)'}))
real=run([SOLVER,short,'--systematic-only','--systematic-enumerate','--library',LIB,'--research-rnafold',FOLD,'--research-state',args.output/'real-impossible.state.json','--max-folds','96','--systematic-nodes','10000','--research-memory','512MiB'],args.output/'real-impossible-report.json')
assert real['status']=='UNSAT_LOCAL' and real['systematic']['leaves']=='96' and real['systematic']['coverage_complete']
_,physical_set,_=audit(args.output/'real-impossible.state.json')
expected={a+x+y+b for a,b in ('GC','CG','AU','UA','GU','UG') for x,y in itertools.product('AUGC',repeat=2)}
assert set(physical_set)==expected and all(c['fn']==1 for c in physical_set.values())
solvable=run([SOLVER,ROOT/'fixtures/components_hairpin.json','--systematic','--library',LIB,'--research-rnafold',FOLD,'--research-state',args.output/'real-solved.state.json','--max-folds','64','--systematic-nodes','10000','--research-memory','512MiB'],args.output/'real-solved-report.json')
assert solvable['status']=='SOLVED_LOCAL' and solvable['best']['fp']==solvable['best']['fn']==0
independent_fold(solvable['best'])
assert sha(PRESERVED)==original and sha(LIB)==original_library
summary={'starting_checkpoint':{'sha256':original,'folds':base['folds'],'candidates':len(base['candidates']),'best_f1':initial_best['f1'],'tp':initial_best['tp'],'fp':initial_best['fp'],'fn':initial_best['fn']},'incremental_mfe_budget':args.folds,'physical_model':'RNAfold MFE only; 37C; dangles2; installed defaults; no ensemble; RNAeval target vs competitor reported separately','rnafold_sha256':sha(FOLD),'rnafold_version':subprocess.check_output([FOLD,'--version'],text=True).strip(),'rnaeval_sha256':sha(EVAL),'preserved_source_sha256':sha(ARCHIVE),'preserved_binary_sha256':old_sha,'new_binary_sha256':sha(SOLVER),'glb_sha256':sha(LIB),'experiments':experiments,'split_resume':split_summary,'legacy_history_equal':True,'real_oracles':{'impossible':{'rnafold_calls':real['rnafold_calls_run'],'admissible':len(expected),'status':real['status']},'solvable':{'rnafold_calls':solvable['rnafold_calls_run'],'status':solvable['status'],'sequence':solvable['best']['sequence']}},'extra_independent_final_audit_mfe_calls':len(experiments)+1,'all_invocations_independent_audit_mfe_calls':sum(json.loads(line)['calls'] for line in (args.output/'audit-folds.jsonl').read_text().splitlines()),'legacy_regression_mfe_calls':[x['physical_validation']['rnafold_attempts'] for x in legacy],'source_sha256':{str(p.relative_to(ROOT)):sha(p) for p in [*sorted((ROOT/'src').glob('*.[ch]')),ROOT/'Makefile',Path(__file__).resolve()]},'limitations':'Single fixed warm checkpoint and seed; no CPU isolation, no statistical generalization. B coverage counts ambient canonical-domain assignments, not physically admissible solutions. RAM aggregate coverage and journal counts are separate. 5701158 SHAPE/type pending; no Eterna submission.'}
summary['derived_metric_definitions']={'duplicate_rate_proposals':'duplicates_reused_run / all proposed admissions, including B admissions under the CSP arm; not physical duplicate rate','recombination_recovering_pairs':'physically evaluated unique child has at least one target pair absent in its parent; does not imply global F1 improvement','structural_descendants_recovering_pairs':'same local metric for mutation/conflict/diversity descendants','structural_descendants_removing_competing_pairs':'evaluated descendant removes at least one observed parent off-target pair; may introduce others','time_per_strict_f1_improvement_ms':'null if no strict improvement over starting F1'}
_,plain,_=audit(args.output/'cooperative.state.json');_,with_energy,_=audit(args.output/'cooperative-energy.state.json')
energy=experiments[3]
summary['energy_ablation']={'equal_evaluated_sequence_sets':set(plain)==set(with_energy),'known_full_target_gaps':energy['known_target_energy_gaps'],'target_minus_competitor_kcal_mol_min':energy['target_gap_min'],'target_minus_competitor_kcal_mol_max':energy['target_gap_max'],'additional_rnaeval_calls':energy['systematic']['target_energy_calls']}
(args.output/'summary.json').write_text(json.dumps(summary,indent=2)+'\n');print(args.output/'summary.json',flush=True)
