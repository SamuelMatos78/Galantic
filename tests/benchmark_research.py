"""Controlled persistent-research experiments; no third-party Python packages.

All strategies start from the same evaluated GLB archive for each seed, receive
an equal incremental MFE budget, and retain the bootstrap cost in total counts.
The long experiment explicitly crosses a checkpoint. Baseline factorization
separates RNAeval ordering from ensemble and counts all RNAfold invocations.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile

ROOT=Path(__file__).resolve().parents[1]
SOLVER=ROOT/'build/galantic-solve';LIB=ROOT/'data/galantic.glb';PUZZLE=ROOT/'local-data/puzzles/puzzle-5701158.json'
ARMS=['glb','csp','parametric','mutation','recombination','conflict','diversity']
parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--output',type=Path,default=ROOT/'local-data/results/persistent-research')
parser.add_argument('--arm-folds',type=int,default=32)
parser.add_argument('--total-folds',type=int,default=576)
parser.add_argument('--bootstrap-folds',type=int,default=16)
parser.add_argument('--seeds',default='1,2,3')
parser.add_argument('--reuse-baselines',action='store_true')
args=parser.parse_args();args.output.mkdir(parents=True,exist_ok=True)
assert 1<=args.bootstrap_folds<args.total_folds and args.arm_folds>0
seeds=[int(s) for s in args.seeds.split(',')]
env=os.environ.copy()
if 'RNAFOLD_BIN' not in env and Path('/home/samuelm/.local/bin/RNAfold').exists():env['RNAFOLD_BIN']='/home/samuelm/.local/bin/RNAfold'
if 'RNAEVAL_BIN' not in env and Path('/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval').exists():env['RNAEVAL_BIN']='/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval'
FOLD=shutil.which(env.get('RNAFOLD_BIN','RNAfold'));assert FOLD,'RNAfold required'

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def run(command,output):
    print(output.name,flush=True)
    p=subprocess.run(['/bin/sh','-c','"$@"; code=$?; exit "$code"','research-benchmark',*map(str,command),'--out',str(output)],cwd=ROOT,env=env,capture_output=True,text=True,timeout=600)
    assert p.returncode in (0,1),(command,p.returncode,p.stderr,p.stdout[:200])
    return json.loads(output.read_text())
def partners(ss):
    result=[-1]*len(ss);stack=[]
    for i,ch in enumerate(ss):
        if ch=='(':stack.append(i)
        elif ch==')':j=stack.pop();result[i]=j;result[j]=i
        else:assert ch=='.'
    assert not stack
    return result

def diagnose(seq,pred,target,components):
    t,p=partners(target),partners(pred);tp=sum(t[i]>i and t[i]==p[i] for i in range(len(t)))
    fn=sum(t[i]>i and t[i]!=p[i] for i in range(len(t)));fp=sum(p[i]>i and p[i]!=t[i] for i in range(len(t)))
    stems=sum(c['type']=='STEM' and all(p[a]==b for a,b in c['target_pairs']) for c in components)
    correct=sum(c['type']!='ROOT' and all(p[i]==t[i] for i in c['positions']) and all(p[x['left']]==x['right'] for x in c['interfaces']) for c in components)
    return dict(tp=tp,fp=fp,fn=fn,f1=2*tp/(2*tp+fp+fn) if 2*tp+fp+fn else 1,complete_stems=stems,correct_components=correct)

def audit_state(path,components):
    state=json.loads(path.read_text())['payload'];context=json.loads(state['context']);target=context['target'];t=partners(target);limits=context['limits']
    seen=set()
    for c in state['candidates']:
        seq=c['sequence'];assert seq not in seen;seen.add(seq);assert len(seq)==len(t) and set(seq)<=set('AUGC')
        for i,ch in enumerate(seq):
            assert context['domains'][i]&(1<<'AUGC'.index(ch))
            if context['locks'][i]=='x':assert ch==context['initial'][i]
        counts=[seq.count(b) for b in 'AUGC']
        assert all(limits[2*k]<=counts[k]<=limits[2*k+1] for k in range(4))
        pairs=dict(AU=0,GU=0,GC=0);kinds={'AU':'AU','UA':'AU','GU':'GU','UG':'GU','GC':'GC','CG':'GC'}
        oriented=['GC','CG','AU','UA','GU','UG']
        for i in range(len(t)):
            if t[i]>i:
                pair=seq[i]+seq[t[i]];pairs[kinds[pair]]+=1
                mask=context['pair_domains'][i];assert not mask or mask&(1<<oriented.index(pair))
        for k,kind in enumerate(('AU','GU','GC')):assert limits[8+2*k]<=pairs[kind]<=limits[9+2*k]
        mutations=sum(a!=b for a,b in zip(seq,context['initial']));assert limits[14]<=mutations<=limits[15]
        assert c['evaluation_attempts']<=2
        if c['state']=='EVALUATED':
            d=diagnose(seq,c['predicted_structure'],target,components)
            for key,n in d.items():assert abs(c[key]-n)<1e-12,(key,c[key],n)
    evaluated_ids=[x['evaluated_candidate'] for x in state['history']];assert len(evaluated_ids)==len(set(evaluated_ids))
    assert all(x['best_f1']<=y['best_f1'] for x,y in zip(state['history'],state['history'][1:]))
    return state

def independent_fold(seq,pred):
    p=subprocess.run([FOLD,'--noPS','--dangles=2','--temp=37'],input=seq+'\n',text=True,capture_output=True,check=True,env=env,timeout=30)
    ss=next(x.split()[0] for x in p.stdout.splitlines() if x and x[0] in '.(' and len(x.split()[0])==len(seq));assert ss==pred

def summary(r):
    best=r.get('best',{});keys=('tp','fp','fn','f1','energy_kcal_mol','complete_stems','correct_components')
    return {**{k:best.get(k) for k in keys},**{k:r[k] for k in ('status','rnafold_calls_run','rnafold_calls_total','candidate_count','unique_predicted_structures','contributing_candidates','lower_f1_contributors','union_correct_target_pairs','union_complete_stems','union_correct_components','recombinations','reused_contributions','duplicates_reused','checkpoint_bytes','peak_rss_bytes','total_ms','best_f1_before_run','best_f1_after_run','generations_total')},'strategies':r['strategies']}

with tempfile.TemporaryDirectory(prefix='research-baselines-') as temp:
    temp=Path(temp)
    archives={'v4':ROOT/'analysis/baselines/structural-v1.tar.gz','preserved':ROOT/'analysis/baselines/glb-evolution.tar.gz'}
    binaries={}
    for name,archive in archives.items():
        with tarfile.open(archive) as t:t.extractall(temp/name,filter='data')
        subprocess.run(['make','-C',str(temp/name),'all'],capture_output=True,check=True)
        binaries[name]=temp/name/'build/galantic-solve'
    baselines=[]
    for energy in (0,128):
        for ensemble in (False,True):
            filename='baseline-v4-no-local-energy.json' if energy==0 and not ensemble else f'baseline-v4-energy{energy}-ensemble{int(ensemble)}.json'
            output=args.output/filename
            options=['--library',LIB,'--candidate-limit','128','--max-folds','64','--physical-folds',str(args.total_folds-64),'--physical-beam','4','--conflict-mode','exclusion','--max-evals',str(energy)]
            if ensemble:options+=['--ensemble']
            if args.reuse_baselines and output.exists():
                assert Path('/tmp/galantic-v4/build/galantic-solve').exists()
                assert sha(binaries['v4'])==sha('/tmp/galantic-v4/build/galantic-solve'),'reuse requires the identical measured baseline executable'
                r=json.loads(output.read_text())
            else:r=run([binaries['v4'],PUZZLE,*options],output)
            ph=r['physical_validation'];assert ph['rnafold_attempts']==args.total_folds and ph['rnafold_successful_calls']==args.total_folds
            if energy==0 and not ensemble:reference=r
            if r.get('candidate'):independent_fold(r['candidate'],ph['predicted_structure'])
            baselines.append({'energy_budget':energy,'ensemble':ensemble,'f1':ph['pairwise_f1'],'tp':ph['correct_pairs'],'fp':ph['unwanted_pairs'],'fn':ph['missing_pairs'],'rnafold_mfe_calls':ph['rnafold_attempts'],'ensemble_search_calls':ph['ensemble_search_calls'],'ensemble_final_calls':ph['ensemble_calls'],'rnafold_total_sequence_calls':ph['rnafold_attempts']+ph['ensemble_search_calls']+ph['ensemble_calls'],'rnaeval_calls':ph['component_rnaeval_calls'],'initial_sequence':r['initial_assembled_candidate'],'total_ms':r['timings']['total_ms'],'peak_rss_bytes':r['peak_rss_bytes'],'report':output.name})
    preserved_output=args.output/'baseline-preserved-legacy.json'
    pilot_manifest=ROOT/'local-data/results/persistent-research-pilot/summary.json'
    if args.reuse_baselines and preserved_output.exists() and pilot_manifest.exists():
        assert sha(binaries['preserved'])==json.loads(pilot_manifest.read_text())['baseline_binary_sha256']['preserved']
        preserved=json.loads(preserved_output.read_text())
    else:
        preserved=run([binaries['preserved'],PUZZLE,'--library',LIB,'--glb-mode','legacy','--candidate-limit','128','--max-folds','64','--physical-folds',str(args.total_folds-64),'--physical-beam','4','--conflict-mode','exclusion','--max-evals','0'],preserved_output)
    assert [x['sequence'] for x in preserved['validation_history']]==[x['sequence'] for x in reference['validation_history']]
    # Compare the legacy path of the changed executable with the preserved
    # source, under a short identical physical budget, independently of research.
    legacy_options=['--library',LIB,'--glb-mode','legacy','--candidate-limit','8','--max-folds','16','--max-evals','0']
    fixture=ROOT/'fixtures/components_repair.json'
    old=run([binaries['preserved'],fixture,*legacy_options],args.output/'legacy-regression-before.json')
    new=run([SOLVER,fixture,*legacy_options],args.output/'legacy-regression-after.json')
    assert old['candidate']==new['candidate'] and old['validation_history']==new['validation_history']
    components=reference['components'];experiments=[];boots=[]
    for seed in seeds:
        common=[SOLVER,PUZZLE,'--library',LIB,'--research','--research-rnafold',FOLD,'--candidate-limit','128','--research-memory','256MiB','--research-max-state','256MiB','--research-seed',str(seed),'--research-max-steps','2000']
        state=args.output/f'bootstrap-seed{seed}.state.json'
        if state.exists():state.unlink()
        boot=run([*common,'--research-state',state,'--research-strategies','glb','--max-folds',str(args.bootstrap_folds)],args.output/f'bootstrap-seed{seed}.json')
        assert boot['rnafold_calls_total']==args.bootstrap_folds
        audit_state(state,components);boots.append(summary(boot))
        for arm in [*ARMS,'all-niches','all-quality','all-transitions']:
            clone=args.output/f'{arm}-seed{seed}.state.json';shutil.copy2(state,clone)
            enabled=','.join(ARMS) if arm.startswith('all-') else arm
            selection='quality' if arm=='all-quality' else 'niches'
            r=run([*common,'--research-state',clone,'--research-strategies',enabled,'--research-selection',selection,'--research-credit','transitions' if arm=='all-transitions' else 'contributions','--max-folds',str(args.arm_folds)],args.output/f'{arm}-seed{seed}.json')
            audit_state(clone,components)
            if r.get('best'):independent_fold(r['best']['sequence'],r['best']['predicted_structure'])
            experiments.append({'seed':seed,'strategy':arm,'incremental_fold_cap':args.arm_folds,'bootstrap_fold_cost':args.bootstrap_folds,**summary(r)})
        if seed==seeds[0]:
            persistent=args.output/'5701158.state.json';shutil.copy2(state,persistent)
            remaining=args.total_folds-args.bootstrap_folds;phase1=remaining//2;phase2=remaining-phase1
            a=run([*common,'--research-state',persistent,'--max-folds',str(phase1)],args.output/'research-phase1.json')
            audit_state(persistent,components)
            # Save the actual checkpoint before continuation, not just a score.
            shutil.copy2(persistent,args.output/'5701158-phase1.state.json')
            b=run([*common,'--research-state',persistent,'--max-folds',str(phase2)],args.output/'research-phase2.json')
            audit_state(persistent,components);assert b['rnafold_calls_total']==args.total_folds
            assert b['best_f1_after_run']>=a['best_f1_after_run']
            independent_fold(b['best']['sequence'],b['best']['predicted_structure'])
            long_run={'bootstrap':summary(boot),'phase1':summary(a),'phase2':summary(b),'resume_command':b['resume_command'],'audits_rnafold_calls':1}
            control=args.output/'5701158-transition-control.state.json';shutil.copy2(state,control)
            c=run([*common,'--research-state',control,'--research-credit','transitions','--max-folds',str(remaining)],args.output/'research-transition-control.json')
            control_state=audit_state(control,components);assert c['rnafold_calls_total']==args.total_folds
            independent_fold(c['best']['sequence'],c['best']['predicted_structure'])
            long_run['credit_control']=summary(c)
            long_run['credit_control_report']='research-transition-control.json'

    # Equal caps are distinguished from actual usage; common-prefix scores
    # permit an equal-consumption comparison if an arm exhausts early.
    for seed in seeds:
        same=[x for x in experiments if x['seed']==seed];common_cost=min(x['rnafold_calls_run'] for x in same)
        for x in same:
            r=json.loads((args.output/f"{x['strategy']}-seed{seed}.json").read_text())
            history=[h for h in r['history'] if h['folds']<=args.bootstrap_folds+common_cost]
            x['common_incremental_calls']=common_cost;x['f1_at_common_cost']=history[-1]['best_f1'] if history else 0
transition_path=ROOT/'local-data/results/persistent-research-transition-credit/summary.json'
transition_reference=None
if transition_path.exists():
    transition_summary=json.loads(transition_path.read_text())
    transition_reference={'summary_sha256':sha(transition_path),'persistent_run':transition_summary['persistent_run']}
result={'baseline_archives':{k:sha(v) for k,v in archives.items()},'baseline_binary_sha256':{k:sha(v) for k,v in binaries.items()},'after_binary_sha256':sha(SOLVER),'library_sha256':sha(LIB),'rnafold_executable_sha256':sha(FOLD),'rnafold_version':subprocess.check_output([FOLD,'--version'],text=True,env=env).strip(),'conditions':'37C, dangles=2, installed defaults; research MFE-only; one independently counted final audit per research arm/seed','seeds':seeds,'bootstrap_fold_cost':args.bootstrap_folds,'arm_fold_cap':args.arm_folds,'long_fold_cap':args.total_folds,'baselines':baselines,'bootstraps':boots,'experiments':experiments,'persistent_run':long_run,'transition_credit_reference':transition_reference,'source_sha256':{str(p.relative_to(ROOT)):sha(p) for p in [*sorted((ROOT/'src').glob('*.[ch]')),ROOT/'Makefile',Path(__file__).resolve()]},'scope':'Deterministic controlled comparisons on one hard puzzle and three seeds. Seed variation is algorithmic; no generalization or Eterna acceptance claim. Wall timings have no CPU isolation. Baseline ensemble calls are counted in addition to MFE, not hidden inside equal caps.'}
    (args.output/'summary.json').write_text(json.dumps(result,indent=2)+'\n')
    print(args.output/'summary.json',flush=True)
