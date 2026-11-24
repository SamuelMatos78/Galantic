"""Warm-state RNAfold trial of Engine C joint-stem repair, preserving the source.
The original 5701158 checkpoint is copied before running the solver.
"""
import hashlib,json,os,shutil,subprocess,time
import argparse
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'local-data/results/persistent-research/5701158.state.json'
parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--output',type=Path,default=ROOT/'local-data/results/systematic-search/stem-groups-champion')
parser.add_argument('--summarize-only',action='store_true',help='rebuild summary from an existing run without RNAfold calls')
args=parser.parse_args()
OUT=args.output if args.output.is_absolute() else ROOT/args.output
SOLVER=ROOT/'build/galantic-solve';LIB=ROOT/'data/galantic.glb'
OUT.mkdir(parents=True,exist_ok=True)
state=OUT/'5701158.state.json';report=OUT/'report.json'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
source_hash=sha(SOURCE)
elapsed=0.0
if args.summarize_only:
    assert state.exists() and report.exists(),'summarize-only requires an existing run'
    r=json.loads(report.read_text());payload=json.loads(state.read_text())['payload']
    prior_summary=OUT/'summary.json'
    if prior_summary.exists():
        elapsed=json.loads(prior_summary.read_text()).get('elapsed_ms') or 0.0
else:
    assert not state.exists(),'use a fresh benchmark directory'
    shutil.copy2(SOURCE,state)
    env=dict(os.environ,RNAFOLD_BIN='/home/samuelm/.local/bin/RNAfold')
    cmd=[SOLVER,ROOT/'local-data/puzzles/puzzle-5701158.json','--library',LIB,'--systematic','--systematic-share','1000000','--systematic-nodes','100000','--research-state',state,'--research-rnafold',env['RNAFOLD_BIN'],'--research-seed','1','--research-nodes','50000','--research-packet','4','--research-max-steps','2000','--research-memory','512MiB','--research-max-state','512MiB','--research-max-candidates','8192','--candidate-limit','128','--max-folds','64','--out',report]
    start=time.monotonic();proc=subprocess.run(list(map(str,cmd)),env=env,cwd=ROOT,text=True,capture_output=True,timeout=1800)
    assert proc.returncode in (0,1),(proc.returncode,proc.stderr,proc.stdout[:500])
    elapsed=(time.monotonic()-start)*1000
    r=json.loads(report.read_text());payload=json.loads(state.read_text())['payload']
    assert r['rnafold_calls_run']==64 and payload['folds']==4096+64
    assert sha(SOURCE)==source_hash
base={c['id']:c for c in payload['candidates']}
grouped=[c for c in payload['candidates'] if c.get('reverse_group_size',0)>=2]
source_payload=json.loads(SOURCE.read_text())['payload'];source_ids={c['id'] for c in source_payload['candidates']}
def partners(structure):
    stack=[];out={}
    for i,ch in enumerate(structure):
        if ch=='(':stack.append(i)
        elif ch==')':
            j=stack.pop();out[i]=j;out[j]=i
    return out
target=partners(json.loads(payload['context'])['target'])
target_stems=[]
for i,j in sorted((i,j) for i,j in target.items() if i<j):
    if target.get(i-1)!=j+1:
        run=[];x,y=i,j
        while target.get(x)==y:run.append((x,y));x+=1;y-=1
        target_stems.append(run)
def complete(structure):
    pred=partners(structure)
    return {2+2*k for k,run in enumerate(target_stems) if all(pred.get(i)==j for i,j in run)}
baseline_correct=complete(r['best']['predicted_structure'])
missing=set(2+2*k for k in range(len(target_stems)))-baseline_correct
trials=[]
for c in grouped:
    parent=base.get(c.get('parent'))
    current=complete(c['predicted_structure']);lost=sorted(complete(parent['predicted_structure'])-current) if parent else []
    trials.append({'candidate_id':c['id'],'new_candidate_in_this_run':c['id'] not in source_ids,'state':c['state'],'group':c['reverse_group_components'],'sequence':c['sequence'],'parent':c.get('parent'),'hamming_from_parent':sum(x!=y for x,y in zip(c['sequence'],parent['sequence'])) if parent else None,'hamming_from_champion':sum(x!=y for x,y in zip(c['sequence'],r['best']['sequence'])),'complete_stems':sorted(current),'recovered_missing_champion_stems':sorted(current&missing),'lost_champion_complete_stems':sorted(baseline_correct-current),'lost_parent_stems':lost,'f1':c.get('f1'),'tp':c.get('tp'),'fp':c.get('fp'),'fn':c.get('fn'),'strategy':c.get('strategy'),'operation':c.get('operation')})
exact=json.loads(payload['context'])
summary={'source_checkpoint_sha256':source_hash,'source_checkpoint_preserved':sha(SOURCE)==source_hash,'incremental_mfe_budget':64,'rnafold_calls_run':r['rnafold_calls_run'],'rnafold_calls_total':r['rnafold_calls_total'],'elapsed_ms':elapsed or None,'solver_status':r['solver_status'],'best':{k:r['best'][k] for k in ('f1','tp','fp','fn','complete_stems','partial_stems','absent_stems','sequence','predicted_structure')},'systematic':r['systematic'],'groups_tagged_in_state':len(grouped),'new_group_candidates_in_run':sum(c['id'] not in source_ids for c in grouped),'new_group_candidates_physically_evaluated':sum(c['id'] not in source_ids and c['state']=='EVALUATED' for c in grouped),'champion_complete_stem_ids':sorted(baseline_correct),'champion_missing_stem_ids':sorted(missing),'group_recovery_trials':trials,'strategy_conflict':next(x for x in r['strategies'] if x['strategy']=='conflict'),'context_hash':r['evaluation_context'],'context_model':exact['semantics'],'limitations':'Single warm checkpoint, seed 1, and 64 new MFE calls. Group annotations identify the latest joint repair proposal for each deduplicated sequence. A physical outcome is whole-sequence RNAfold and may lose other stems.'}
(OUT/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
print(json.dumps({k:summary[k] for k in ('solver_status','rnafold_calls_run','groups_tagged_in_state','new_group_candidates_in_run','new_group_candidates_physically_evaluated','best')},indent=2))
print('group ops',[(c['group'],c['new_candidate_in_this_run'],c['state'],c['recovered_missing_champion_stems'],c['lost_champion_complete_stems'],c['f1']) for c in trials])
