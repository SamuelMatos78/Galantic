"""Measure empirical target-stem recovery and interference from evaluated RNAfolds.
Observed minima are explicitly sample bounds, never a proof over all admissible RNAs.
"""
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(__doc__)
p.add_argument('--state',type=Path,default=ROOT/'local-data/results/persistent-research/5701158.state.json')
p.add_argument('--report',type=Path,default=None,
               help='optional solver report; by default derive the champion from the state file')
p.add_argument('--output',type=Path,default=ROOT/'local-data/results/systematic-search/stem-interference.json')
a=p.parse_args()
state=json.loads(a.state.read_text())['payload']
if a.report:
 report=json.loads(a.report.read_text());best=report['best']
else:
 best=next(c for c in state['candidates'] if c['id']==state['best'])
context=json.loads(state['context']);target=context['target']
def partners(ss):
 stack=[];out={}
 for i,c in enumerate(ss):
  if c=='(':stack.append(i)
  elif c==')':
   if not stack:raise ValueError('invalid structure')
   j=stack.pop();out[i]=j;out[j]=i
  elif c!='.':raise ValueError('invalid symbol')
 if stack:raise ValueError('unclosed structure')
 return out

tp=partners(target);stems=[]
for i,j in sorted((i,j) for i,j in tp.items() if i<j):
 if tp.get(i-1)!=j+1:
  pairs=[];x,y=i,j
  while tp.get(x)==y:pairs.append([x,y]);x+=1;y-=1
  stems.append(pairs)

def complete_set(structure):
 pred=partners(structure)
 return {2+2*k for k,run in enumerate(stems) if all(pred.get(i)==j for i,j in run)}
base=best['sequence'];baseline_correct=complete_set(best['predicted_structure']);missing=sorted({2+2*k for k in range(len(stems))}-baseline_correct)
records={}
def add(c):
 if c.get('state')!='EVALUATED' or len(c.get('sequence',''))!=len(target):return
 records.setdefault(c['sequence'],c)
for c in state['candidates']:add(c)
for f in Path(str(a.state)+'.evidence').rglob('*.json'):
 if f.name=='context.json':continue
 add(json.loads(f.read_text())['payload']['candidate'])
observed=[]
for c in records.values():
 c=dict(c);c['hamming_from_champion']=sum(x!=y for x,y in zip(base,c['sequence']))
 c['complete_stems_observed']=sorted(complete_set(c['predicted_structure']))
 c['recovered_missing_stems']=sorted(set(c['complete_stems_observed'])&set(missing))
 c['lost_champion_stems']=sorted(baseline_correct-set(c['complete_stems_observed']))
 observed.append(c)
per_stem={}
for sid in missing:
 candidates=[c for c in observed if sid in c['recovered_missing_stems']]
 if not candidates:
  per_stem[str(sid)]={'observed':False,'target_pairs':stems[(sid-2)//2]};continue
 d=min(c['hamming_from_champion'] for c in candidates)
 minimum=[c for c in candidates if c['hamming_from_champion']==d]
 # Pareto front shows the best observed edit/loss tradeoff; it does not claim
 # these are global minima outside the evaluated sample.
 pareto=[]
 for c in sorted(candidates,key=lambda x:(x['hamming_from_champion'],len(x['lost_champion_stems']),x['f1'])):
  loss=len(c['lost_champion_stems'])
  if not any(x['hamming_from_champion']<=c['hamming_from_champion'] and len(x['lost_champion_stems'])<=loss for x in pareto):pareto.append(c)
 def row(c):
  result={k:c.get(k) for k in ('hamming_from_champion','lost_champion_stems','complete_stems_observed','recovered_missing_stems','f1','tp','fp','fn','strategy','id','sequence','predicted_structure')}
  result['changes']=[{'position_1based':i+1,'from':old,'to':new} for i,(old,new) in enumerate(zip(base,c['sequence'])) if old!=new]
  return result
 per_stem[str(sid)]={'observed':True,'target_pairs':stems[(sid-2)//2],'sample_minimum_edits':d,'minimum_edit_tie_count':len(minimum),'minimum_edit_candidates':[row(c) for c in minimum],'best_edit_loss_tradeoffs':[row(c) for c in pareto[:20]],'sample_recovery_candidates':len(candidates)}
# Directed interference frequencies among the observed minimum-edit solutions.
interference={}
for sid in missing:
 entry=per_stem[str(sid)]
 if not entry['observed']:interference[str(sid)]={str(j):None for j in sorted(baseline_correct)};continue
 minimum=entry['minimum_edit_candidates'];interference[str(sid)]={str(j):{'lost':sum(j in c['lost_champion_stems'] for c in minimum),'trials':len(minimum)} for j in sorted(baseline_correct)}
# Multistem empirical combination front, showing how many missing stems are
# recovered at once and how much of the champion's correct set survives.
groups=[]
for c in observed:
 if len(c['recovered_missing_stems'])>=2:
  groups.append({k:c[k] for k in ('hamming_from_champion','recovered_missing_stems','lost_champion_stems','complete_stems_observed','f1','tp','fp','fn','strategy','id','sequence','predicted_structure')})
groups.sort(key=lambda x:(-len(x['recovered_missing_stems']),x['hamming_from_champion'],len(x['lost_champion_stems']),-x['f1']))
affinities=[]
for i,a_id in enumerate(missing):
 for b_id in missing[i+1:]:
  xa,xb=per_stem[str(a_id)],per_stem[str(b_id)]
  lost_a={sid:0 for sid in baseline_correct};lost_b={sid:0 for sid in baseline_correct}
  for c in xa.get('minimum_edit_candidates',[]):
   for sid in c['lost_champion_stems']:lost_a[sid]+=1
  for c in xb.get('minimum_edit_candidates',[]):
   for sid in c['lost_champion_stems']:lost_b[sid]+=1
  shared={str(sid):min(lost_a[sid],lost_b[sid]) for sid in baseline_correct if min(lost_a[sid],lost_b[sid])}
  joint=sum(a_id in c['complete_stems_observed'] and b_id in c['complete_stems_observed'] for c in observed)
  joint_lost=sum(len(set(c['lost_champion_stems']) & baseline_correct) for c in observed
                 if a_id in c['complete_stems_observed'] and b_id in c['complete_stems_observed'])
  affinities.append({'stems':[a_id,b_id],'shared_minimum_repair_losses':shared,
                     'co_recovered_candidates':joint,'joint_candidate_champion_stems_lost':joint_lost,
                     'group_priority_score':sum(shared.values())*100+joint*10-joint_lost})
affinities.sort(key=lambda x:(-x['group_priority_score'],x['stems']))
result={'format':'galantic-stem-interference-1','source_state':str(a.state),'source_state_sha256':hashlib.sha256(a.state.read_bytes()).hexdigest(),'source_report':str(a.report) if a.report else None,'source_report_sha256':hashlib.sha256(a.report.read_bytes()).hexdigest() if a.report else None,'context_hash':state['context_hash'],'champion':{k:best[k] for k in ('sequence','predicted_structure','f1','tp','fp','fn','complete_stems','partial_stems','absent_stems')},'complete_stem_ids':sorted(baseline_correct),'missing_stem_ids':missing,'stems':{str(2+2*k):{'pairs':v,'first':v[0][0],'last':v[-1][0]} for k,v in enumerate(stems)},'evaluated_unique_sequences':len(observed),'per_missing_stem':per_stem,'directed_interference_at_sample_minimum_edits':interference,'pair_group_affinity':affinities,'multistem_candidates_in_sample':len(groups),'best_multistem_candidates':groups[:50],'interpretation':'Empirical minima and interference are conditional on this evaluated population and RNAfold context. No statement that a stem always destroys another follows without broader controlled counterfactual tests.'}
a.output.parent.mkdir(parents=True,exist_ok=True)
a.output.write_text(json.dumps(result,indent=2)+'\n')
print(f"{a.output}: {len(observed)} evaluated unique sequences, missing stems {missing}, multistem candidates {len(groups)}")
for sid,x in per_stem.items():
 if not x['observed']:print(sid,'no observed recovery');continue
 print(sid,'min edits',x['sample_minimum_edits'],'ties',x['minimum_edit_tie_count'],'lost sets',[c['lost_champion_stems'] for c in x['minimum_edit_candidates']])
print('best groups',[(x['recovered_missing_stems'],x['hamming_from_champion'],x['lost_champion_stems'],x['f1']) for x in groups[:10]])
