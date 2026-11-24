"""Persistent research process contracts. Engine doubles test control flow;
actual ViennaRNA acceptance remains in tests/integration.py and benchmarks.
"""
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
SOLVER=Path(os.environ.get('GALANTIC_RESEARCH_SOLVER',str(ROOT/'build/galantic-solve')))

def run(args, codes=(0,1), env=None):
    p=subprocess.run(list(map(str,args)),cwd=ROOT,env=env,capture_output=True,text=True,timeout=40)
    assert p.returncode in codes,(p.returncode,p.stdout,p.stderr)
    return json.loads(p.stdout) if p.stdout.strip() else p

def payload(path):
    return json.loads(path.read_text())['payload']

with tempfile.TemporaryDirectory(prefix='galantic-research-contract-') as temp:
    temp=Path(temp);engine=temp/'fold';log=temp/'fold.log'
    engine.write_text('''#!/usr/bin/env python3
import os,sys,time
if '--version' in sys.argv:
 print('research-contract-engine-v1');sys.exit()
seq=sys.stdin.readline().strip()
with open(os.environ['RESEARCH_TEST_LOG'],'a') as f:f.write(seq+'\\n')
time.sleep(float(os.environ.get('RESEARCH_TEST_DELAY','0')))
print(seq);print('.'*len(seq)+' (0.00)')
''')
    engine.chmod(0o755)
    puzzle=temp/'puzzle.json';puzzle.write_text(json.dumps({'id':'research-contract','secstruct':'((...))..((...))'}))
    base=[SOLVER,puzzle,'--library',ROOT/'data/galantic.glb','--research','--research-rnafold',engine,
          '--candidate-limit','8','--research-packet','2','--research-nodes','2000','--fold-timeout','1']
    env=dict(os.environ,RESEARCH_TEST_LOG=str(log))
    one=temp/'one.json';split=temp/'split.json'
    whole=run([*base,'--research-state',one,'--max-folds','16'],env=env)
    full_log=log.read_text().splitlines();assert len(full_log)==len(set(full_log))==16
    log.unlink()
    first=run([*base,'--research-state',split,'--max-folds','7'],env=env)
    second=run([*base,'--research-state',split,'--max-folds','9'],env=env)
    assert second['rnafold_calls_total']==16 and second['rnafold_calls_run']==9
    assert log.read_text().splitlines()==full_log,'resume changed physical evaluation order'
    a,b=payload(one),payload(split)
    assert a['jobs']==b['jobs'] and a['history']==b['history']
    for ca,cb in zip(a['candidates'],b['candidates']):
        assert ca==cb,'resume lost candidate/provenance/diagnosis'
    assert a['since_generation']==b['since_generation']
    for key in ('global_champions','component_specialists','structurally_diverse','pending_reserved_by_strategy'):
        assert a['populations'][key]==b['populations'][key]
    assert not whole['all_objectives_verified'] and whole['external_acceptance'].startswith('UNKNOWN')
    assert whole['best']['validation']['E']=='MISMATCH'
    assert all(x['folds']>0 for x in whole['strategies'] if x['strategy'] not in ('recombination',))
    old=hashlib.sha256(split.read_bytes()).hexdigest()
    bad=subprocess.run(list(map(str,[*base,'--research-state',split,'--max-folds','1','--research-context','different'])),cwd=ROOT,env=env,capture_output=True,text=True)
    assert bad.returncode==2 and 'context' in bad.stderr
    assert hashlib.sha256(split.read_bytes()).hexdigest()==old
    corrupt=temp/'corrupt.json';corrupt.write_text(split.read_text()+'garbage')
    bad=subprocess.run(list(map(str,[*base,'--research-state',corrupt,'--max-folds','1'])),cwd=ROOT,env=env,capture_output=True,text=True)
    assert bad.returncode==2 and 'corrupt' in bad.stderr
    limited=run([*base,'--research-state',temp/'limited.json','--max-folds','64','--research-max-candidates','4'],env=env)
    assert limited['status']=='STATE_CAPACITY_CHECKPOINTED' and limited['candidate_count']==4
    assert limited['checkpoint_bytes']<=128*1024**2
    # Budget aliases are order-independent, and imports never trust physical
    # outcomes from another file as universal/context-free cached results.
    order_a=run([*base,'--research-state',temp/'order-a.json','--max-folds','1','--physical-folds','2'],env=env)
    order_b=run([*base,'--research-state',temp/'order-b.json','--physical-folds','2','--max-folds','1'],env=env)
    assert order_a['rnafold_calls_run']==order_b['rnafold_calls_run']==3
    proposals=temp/'proposals.json'
    run([*base,'--research-state',proposals,'--research-strategies','csp','--max-folds','0'],env=env)
    imported=temp/'imported.json'
    adopted=run([*base,'--research-state',imported,'--research-import',proposals,'--research-strategies','csp','--max-folds','2'],env=env)
    imported_records=payload(imported)['candidates']
    assert any(c['strategy']=='glb' and c['evaluation_strategy']=='csp' and c['state']=='EVALUATED' for c in imported_records)
    assert adopted['rnafold_calls_run']==2
    # Initial/imported candidates must not be starved by a static risk score:
    # admission order wins for generation-zero seeds, while risk still orders
    # proposals from the same later generation.
    proposal_records=payload(proposals)['candidates']
    distinct={c['sequence']:c for c in proposal_records}
    assert len(distinct)>=2
    low_risk=min(distinct.values(),key=lambda c:(c['risk_stems'],c['risk_pairs']))
    high_risk=max(distinct.values(),key=lambda c:(c['risk_stems'],c['risk_pairs']))
    assert high_risk['sequence']!=low_risk['sequence']
    assert (high_risk['risk_stems'],high_risk['risk_pairs'])>(low_risk['risk_stems'],low_risk['risk_pairs'])
    priority_import=temp/'priority-import.json'
    priority_import.write_text(json.dumps({'validation_history':[{'sequence':high_risk['sequence']},
                                                                 {'sequence':low_risk['sequence']}]}))
    log.write_text('')
    priority=run([*base,'--research-state',temp/'priority.json','--research-import',priority_import,
                  '--research-strategies','glb','--max-folds','1'],env=env)
    assert priority['rnafold_calls_run']==1
    assert log.read_text().splitlines()==[high_risk['sequence']]
    log.write_text('')
    conflict_seed=run([*base,'--research-state',temp/'conflict-seed.json','--research-import',priority_import,
                       '--research-strategies','conflict','--max-folds','1'],env=env)
    conflict_records=payload(temp/'conflict-seed.json')['candidates']
    assert conflict_seed['rnafold_calls_run']==1
    assert any(c['evaluation_strategy']=='conflict' and c['state']=='EVALUATED' for c in conflict_records)
    assert log.read_text().splitlines()==[high_risk['sequence']]
    # SIGTERM saves finished results; concurrent writers are refused.
    slow_env=dict(env,RESEARCH_TEST_DELAY='0.2');interrupted=temp/'interrupted.json'
    proc=subprocess.Popen(list(map(str,[*base,'--research-state',interrupted,'--max-folds','100'])),cwd=ROOT,env=slow_env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    deadline=time.monotonic()+10
    while time.monotonic()<deadline:
        if interrupted.exists() and any(c['state']=='IN_FLIGHT' for c in payload(interrupted)['candidates']):break
        time.sleep(.01)
    else:raise AssertionError('no in-flight checkpoint')
    busy=subprocess.run(list(map(str,[*base,'--research-state',interrupted,'--max-folds','1'])),cwd=ROOT,env=slow_env,capture_output=True,text=True)
    assert busy.returncode==2 and 'locked' in busy.stderr
    proc.send_signal(signal.SIGTERM);stdout,stderr=proc.communicate(timeout=5);assert proc.returncode in (0,1),(stdout,stderr)
    stopped=json.loads(stdout);assert stopped['status']=='INTERRUPTED_CHECKPOINTED'
    before=stopped['rnafold_calls_total'];resumed=run([*base,'--research-state',interrupted,'--max-folds','2'],env=slow_env)
    assert resumed['rnafold_calls_total']==before+2
    # SIGKILL leaves a durable uncertain reservation. Retry is bounded and
    # charged again; a result never committed is not falsely marked evaluated.
    crash=temp/'crash.json'
    proc=subprocess.Popen(list(map(str,[*base,'--research-state',crash,'--max-folds','100'])),cwd=ROOT,env=slow_env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    deadline=time.monotonic()+10
    while time.monotonic()<deadline:
        if crash.exists() and any(c['state']=='IN_FLIGHT' for c in payload(crash)['candidates']):break
        time.sleep(.01)
    else:raise AssertionError('no crash reservation')
    proc.kill();proc.communicate(timeout=5)
    recovered=run([*base,'--research-state',crash,'--max-folds','4'],env=slow_env)
    pc=payload(crash);assert all(c['evaluation_attempts']<=2 for c in pc['candidates'])
    assert any(any(x['status']=='INTERRUPTED_RESULT_UNKNOWN' for x in c['previous_results']) for c in pc['candidates'])
    assert recovered['rnafold_calls_total']>=recovered['successful_evaluations']
    # Regression for reward cycling: changing a non-target contact into
    # another non-target contact supplies no new target/component knowledge.
    # The transition-credit ablation still measures those removals, while the
    # default controller must not accumulate unbounded credit from them.
    rival=temp/'rival-fold'
    rival.write_text("""#!/usr/bin/env python3
import sys
if '--version' in sys.argv:print('research-rival-contract-v1');sys.exit()
seq=sys.stdin.readline().strip();target='((...))..((...))';stack=[];partner={}
for i,ch in enumerate(target):
 if ch=='(':stack.append(i)
 elif ch==')':j=stack.pop();partner[i]=j;partner[j]=i
pairs=[(i,j) for i in range(len(seq)) for j in range(i+4,len(seq)) if partner.get(i)!=j and seq[i]+seq[j] in ('AU','UA','GC','CG','GU','UG')]
ss=['.']*len(seq)
if pairs:
 i,j=pairs[sum(map(ord,seq))%len(pairs)];ss[i]='(';ss[j]=')'
print(seq);print(''.join(ss)+' (0.00)')
""")
    rival.chmod(0o755)
    rewards={}
    for policy in ('contributions','transitions'):
        result=run([SOLVER,puzzle,'--library',ROOT/'data/galantic.glb','--research','--research-rnafold',rival,
                    '--research-state',temp/(policy+'.json'),'--research-credit',policy,
                    '--research-strategies','glb,csp,mutation,diversity','--candidate-limit','8',
                    '--research-packet','1','--research-nodes','2000','--max-folds','24'],env=env)
        records=payload(temp/(policy+'.json'))['candidates']
        assert result['rnafold_calls_run']==24
        assert any(c.get('source_conflicts_removed',0)>0 for c in records)
        assert all(c.get('tp',0)==0 and c.get('correct_components',0)==0 for c in records)
        rewards[policy]=sum(a['observed_reward'] for a in result['strategies'])
    assert rewards['contributions']==0 and rewards['transitions']>0
    # Exact local match remains distinct from unsupported requirements and G.
    opened=temp/'open.json';opened.write_text(json.dumps({'secstruct':'.....','constraints':[{'name':'SHAPE','args':[1]}]}))
    exact=run([SOLVER,opened,'--library',ROOT/'data/galantic.glb','--research','--research-rnafold',engine,
               '--research-state',temp/'exact.json','--max-folds','2'],env=env)
    assert exact['supported_local_objectives_satisfied'] and exact['unsupported_requirements_pending']
    assert not exact['all_objectives_verified'] and exact['best']['constraints'][0]['status']=='UNSUPPORTED'
    assert exact['best']['validation']['G_eterna'].startswith('PENDING')

print('PASS: deterministic 16 vs 7+9 resume, physical dedup, reserved strategies, provenance and niches, changed-context/corruption rejection, capacity, single writer, SIGTERM, SIGKILL uncertainty, unsupported/external pending')
