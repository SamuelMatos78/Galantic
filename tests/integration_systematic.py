"""Independent complete-space/process oracle, not a thermodynamic surrogate.
Doubles exercise search logic; real ViennaRNA smoke tests follow separately.
"""
import hashlib
import ctypes
import ctypes.util
import itertools
import json
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
SOLVER=Path(os.environ.get('GALANTIC_RESEARCH_SOLVER',str(ROOT/'build/galantic-solve')))

def run(args,env=None,codes=(0,1)):
    p=subprocess.run(list(map(str,args)),cwd=ROOT,env=env,capture_output=True,text=True,timeout=90)
    assert p.returncode in codes,(p.returncode,p.stderr,p.stdout[:300])
    return json.loads(p.stdout)

def payload(path):return json.loads(path.read_text())['payload']
def entries(state):
    result={}
    for file in Path(str(state)+'.evidence').rglob('*.json'):
        if file.name=='context.json':continue
        c=json.loads(file.read_text())['payload']['candidate'];assert c['sequence'] not in result
        result[c['sequence']]=c
    return result

def update_state(path,callback):
    o=json.loads(path.read_text());callback(o['payload'])
    # json-c emits booleans as numbers in this schema and no ASCII escaping;
    # preserve its compact layout for the independent checksum recomputation.
    path.write_text(json.dumps(o,separators=(',',':'),ensure_ascii=False))
    lib=ctypes.CDLL(ctypes.util.find_library('json-c'))
    lib.json_object_from_file.argtypes=[ctypes.c_char_p];lib.json_object_from_file.restype=ctypes.c_void_p
    lib.json_object_object_get_ex.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.POINTER(ctypes.c_void_p)]
    lib.json_object_to_json_string_ext.argtypes=[ctypes.c_void_p,ctypes.c_int];lib.json_object_to_json_string_ext.restype=ctypes.c_char_p
    lib.json_object_put.argtypes=[ctypes.c_void_p]
    root=lib.json_object_from_file(str(path).encode());payload_pointer=ctypes.c_void_p()
    assert lib.json_object_object_get_ex(root,b'payload',ctypes.byref(payload_pointer))
    raw=lib.json_object_to_json_string_ext(payload_pointer,0)
    h=14695981039346656037
    for byte in raw:h=((h^byte)*1099511628211)&((1<<64)-1)
    lib.json_object_put(root)
    o['checksum_fnv1a64']=f'{h:016x}';path.write_text(json.dumps(o,separators=(',',':'),ensure_ascii=False))


with tempfile.TemporaryDirectory(prefix='galantic-complete-') as temp:
    temp=Path(temp);engine=temp/'fold';log=temp/'fold.log';gate=temp/'ready'
    engine.write_text('''#!/usr/bin/env python3
import os,sys,time
if '--version' in sys.argv:print('complete-oracle-contract-1');sys.exit()
seq=sys.stdin.readline().strip()
with open(os.environ['COMPLETE_LOG'],'a') as f:f.write(seq+'\\n')
if os.environ.get('COMPLETE_FAIL_UNTIL') and not os.path.exists(os.environ['COMPLETE_FAIL_UNTIL']):sys.exit(1)
time.sleep(float(os.environ.get('COMPLETE_DELAY','0')))
# All admitted test strings start A and end U. The physical predicate is
# defined independently: just one middle word has the all-unpaired target.
ss='.....' if seq=='ACGCU' else '(...)'
print(seq);print(ss+' (0.00)')
''');engine.chmod(0o755)
    problem=temp/'p.json';problem.write_text(json.dumps({'secstruct':'.....','domains':['A','AUGC','AUGC','AUGC','U']}))
    env=dict(os.environ,COMPLETE_LOG=str(log))
    common=[SOLVER,problem,'--systematic-only','--library',ROOT/'data/galantic.glb','--research-rnafold',engine,'--research-max-steps','20000','--research-memory',os.environ.get('GALANTIC_TEST_MEMORY','128MiB'),'--candidate-limit','1']
    admissible={'A'+''.join(mid)+'U' for mid in itertools.product('AUGC',repeat=3)}
    state=temp/'all.state';full=run([*common,'--systematic-enumerate','--research-state',state,'--max-folds','64'],env)
    assert full['status']=='SOLVED_LOCAL' and full['systematic']['coverage_complete'],(full['status'],full['stop_reason'],full['rnafold_calls_run'])
    assert set(entries(state))==admissible and full['systematic']['leaves']=='64'
    assert full['rnafold_calls_run']==64 and len(set(log.read_text().splitlines()))==64
    assert full['best']['sequence']=='ACGCU' and not full['all_objectives_verified']
    assert len(payload(state)['candidates'])<=full['candidate_capacity']
    # Capacity four cannot suppress exhaustive exploration. Every physical
    # result remains on disk, including the rare solution outside that cache.
    small=temp/'small.state';limited=run([*common,'--systematic-enumerate','--research-state',small,'--research-max-candidates','4','--max-folds','64'],env)
    assert limited['status']=='SOLVED_LOCAL' and limited['best_f1_after_run']==1 and len(payload(small)['candidates'])==4
    assert set(entries(small))==admissible and limited['systematic']['coverage_complete']
    # Resume with changed fold/node/step budgets, even before the first leaf.
    split=temp/'split.state';x=run([*common,'--systematic-enumerate','--research-state',split,'--systematic-nodes','1','--max-folds','0'],env)
    assert x['status']=='INCOMPLETE' and not x['systematic']['coverage_complete']
    calls=0
    for budget in (2,3,11,48):
        x=run([*common,'--systematic-enumerate','--research-state',split,'--systematic-nodes','10000','--max-folds',budget],env);calls+=x['rnafold_calls_run']
    assert calls==64 and x['systematic']['coverage_complete'] and set(entries(split))==admissible
    before=log.read_text().splitlines();again=run([*common,'--systematic-enumerate','--research-state',split,'--max-folds','64'],env)
    assert again['rnafold_calls_run']==0 and log.read_text().splitlines()==before
    # Node ordering supplied by A/C may differ; it must not alter D's set.
    coop=temp/'coop.state';cooperative=[SOLVER,problem,'--systematic','--systematic-enumerate','--library',ROOT/'data/galantic.glb','--research-rnafold',engine,'--candidate-limit','32','--research-packet','1','--research-max-steps','20000','--research-memory',os.environ.get('GALANTIC_TEST_MEMORY','128MiB')]
    co=run([*cooperative,'--research-state',coop,'--max-folds','64'],env)
    assert co['systematic']['coverage_complete'] and co['systematic']['leaves']=='64'
    cs=entries(coop);assert set(cs)==admissible
    assert co['rnafold_calls_run']==64 and co['systematic']['cache_hits']>0
    all_engines=0
    for c in cs.values():all_engines|=c['engines']
    assert all_engines==7,('engines failed to share knowledge',all_engines)
    assert any(c['engines']&2 and c['engines']&(1|4) for c in cs.values())
    # Equal total budgets across process boundaries preserve cooperative
    # physical call order as well as coverage (the saved frame orders are fixed).
    sequence_orders=[]
    for name,budgets in [('continuous',(12,)),('segmented',(5,7))]:
        local=temp/(name+'.state');start=len(log.read_text().splitlines())
        for budget in budgets:
            x=run([*cooperative,'--research-state',local,'--max-folds',budget],env)
        sequence_orders.append(log.read_text().splitlines()[start:])
    assert len(sequence_orders[0])==12 and sequence_orders[0]==sequence_orders[1]
    # No admissible physical solution: omit the unique middle word by domain.
    impossible=temp/'impossible.json';impossible.write_text(json.dumps({'secstruct':'.....','domains':['A','AUG','AUGC','AUGC','U']}))
    evaluator=temp/'eval'
    evaluator.write_text("#!/usr/bin/env python3\nimport sys\nseq=sys.stdin.readline().strip();ss=sys.stdin.readline().strip()\nprint(seq);print(ss+' (0.00)')\n")
    evaluator.chmod(0o755)
    energy_env=dict(env,RNAEVAL_BIN=str(evaluator))
    unsat=temp/'unsat.state';u=run([SOLVER,impossible,*common[2:],'--systematic-enumerate','--research-state',unsat,'--target-evals','2','--max-folds','64'],energy_env)
    expected={'A'+a+b+c+'U' for a,b,c in itertools.product('AUG','AUGC','AUGC')}
    assert u['status']=='UNSAT_LOCAL' and u['systematic']['coverage_complete'] and set(entries(unsat))==expected
    assert u['systematic']['leaves']=='48' and u['systematic']['target_energy_calls']==2
    assert any(c['target_energy_known'] and c['target_minus_competitor_kcal_mol']==0 and c['validation']['E']=='MISMATCH' for c in entries(unsat).values())
    # Unsupported requirements prevent a full-puzzle completeness declaration.
    unknown=temp/'unsupported.json';raw=json.loads(impossible.read_text());raw['constraints']=[{'name':'SHAPE','args':[1]}];unknown.write_text(json.dumps(raw))
    v=run([SOLVER,unknown,*common[2:],'--systematic-enumerate','--research-state',temp/'unknown.state','--max-folds','64'],env)
    assert v['status']=='UNSUPPORTED' and not v['systematic']['coverage_complete'] and v['systematic']['supported_domain_coverage_complete']
    unscoped_shape=temp/'unscoped-shape.json'
    unscoped_shape.write_text(json.dumps({'secstruct':'.....','constraints':'SHAPE,0'}))
    shape_unknown=run([SOLVER,unscoped_shape,'--library',ROOT/'data/galantic.glb','--no-fold'])
    assert shape_unknown['constraints'][0]['status']=='UNSUPPORTED'
    masked_shape=temp/'masked-shape.json'
    masked_shape.write_text(json.dumps({'objective':[{'type':'single','secstruct':'.....',
                                                      'structure_constrained_bases':[0,4]}],
                                        'constraints':'SHAPE,0'}))
    masked=run([SOLVER,masked_shape,'--library',ROOT/'data/galantic.glb','--no-fold'])
    assert masked['constraints'][0]['status']=='UNSUPPORTED'
    # Legacy contexts recorded the known objective type "single" as
    # unsupported. Reclassifying that metadata must retain resumability while
    # leaving all other context fields byte-for-byte significant.
    single=temp/'single-objective.json'
    single.write_text(json.dumps({'id':'single-objective','objective':[{'type':'single','secstruct':'(...)'}],
                                  'constraints':'SHAPE,0',
                                  'domains':['AUGC']*5}))
    legacy=temp/'single-objective-v1.state'
    legacy_common=[SOLVER,single,'--research','--library',ROOT/'data/galantic.glb',
                   '--research-rnafold',engine,'--research-seed','1','--candidate-limit','1',
                   '--research-packet','1','--research-max-steps','20000',
                   '--research-memory',os.environ.get('GALANTIC_TEST_MEMORY','128MiB')]
    old=run([*legacy_common,'--research-state',legacy,'--max-folds','0'],env)
    assert old['rnafold_calls_run']==0 and json.loads(legacy.read_text())['format']=='GALANTIC_RESEARCH_1'
    def make_legacy_context(payload):
        context=json.loads(payload['context']);context['unsupported']=['type']
        for row in context['requirements']:
            if row.get('name')=='SHAPE' and row.get('limit')==0:
                row.clear();row.update(name='SHAPE',limit=0,status='UNSUPPORTED')
        payload['context']=json.dumps(context,separators=(',',':'))
    update_state(legacy,make_legacy_context)
    resumed=run([*legacy_common,'--systematic','--systematic-enumerate',
                 '--research-state',legacy,'--max-folds','0'],env)
    assert resumed['rnafold_calls_run']==0 and resumed['status']=='INCOMPLETE'
    migrated_context=json.loads(payload(legacy)['context'])
    assert migrated_context['unsupported']==[]
    shape_requirement=next(row for row in migrated_context['requirements'] if row.get('name')=='SHAPE')
    assert shape_requirement['status']=='PENDING_PHYSICAL'
    # A failed physical computation never closes the pending cylinder.
    failed=temp/'failed.state';fail_env=dict(env,COMPLETE_FAIL_UNTIL=str(gate))
    bad=run([*common,'--research-state',failed,'--max-folds','3'],fail_env)
    assert bad['status']=='INCOMPLETE' and bad['systematic']['pending'] and bad['systematic']['leaves']=='0'
    gate.touch();recovered=run([*common,'--systematic-enumerate','--research-state',failed,'--max-folds','64','--fold-timeout','0'],fail_env)
    assert recovered['status']=='SOLVED_LOCAL' and recovered['systematic']['coverage_complete']
    # Physical call and storage budgets cannot silently erase a pending leaf.
    disk=temp/'disk.state';d=run([*common,'--research-state',disk,'--systematic-disk-budget','0','--max-folds','1'],env)
    assert d['status']=='INCOMPLETE' and d['rnafold_calls_run']==0 and d['systematic']['pending']
    d=run([*common,'--research-state',disk,'--max-folds','1'],env);assert d['rnafold_calls_run']==1
    # Journal durability bridges the after-fold/before-cursor-checkpoint gap.
    # Rewind the trusted cursor to an earlier checkpoint with the same context;
    # the durable evidence must be reused instead of folding again.
    rewind=temp/'rewind.state';q=run([*common,'--research-state',rewind,'--systematic-nodes','1','--max-folds','0'],env)
    early=rewind.read_bytes();q=run([*common,'--research-state',rewind,'--max-folds','1'],env)
    rewind.write_bytes(early);n=len(log.read_text().splitlines())
    q=run([*common,'--research-state',rewind,'--max-folds','0'],env)
    assert q['systematic']['leaves']=='1' and q['rnafold_calls_run']==0 and len(log.read_text().splitlines())==n
    # Proof counters are not limited to uint64; operational counter wrap must
    # not turn a fresh session budget into a permanent exploration barrier.
    wrap=temp/'wrap.state';q=run([*common,'--research-state',wrap,'--systematic-nodes','1','--max-folds','0'],env)
    update_state(wrap,lambda p:p.update(folds=-1))
    q=run([*common,'--research-state',wrap,'--max-folds','2'],env)
    assert q['rnafold_calls_run']==2 and q['systematic']['leaves']=='2'
    # A forged cursor with a valid checksum is rejected by the partition
    # invariant, not accepted as evidence of UNSAT.
    broken=temp/'broken.state';broken.write_bytes(payload_file:=state.read_bytes())
    update_state(broken,lambda p:p['systematic'].update(closed='63'))
    failed_parse=subprocess.run(list(map(str,[*common,'--research-state',broken,'--max-folds','1'])),cwd=ROOT,env=env,capture_output=True,text=True)
    assert failed_parse.returncode==2 and 'systematic' in failed_parse.stderr,(failed_parse.returncode,failed_parse.stderr,failed_parse.stdout[:120])
    # Unlimited physical calls remain interruptible; preserve the exact leaf.
    slow=temp/'slow.state';slow_env=dict(env,COMPLETE_DELAY='30')
    proc=subprocess.Popen(list(map(str,[*common,'--research-state',slow,'--max-folds','1','--fold-timeout','0'])),cwd=ROOT,env=slow_env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    deadline=time.monotonic()+10
    while time.monotonic()<deadline:
        if slow.exists() and payload(slow)['systematic']['pending']:break
        time.sleep(.01)
    else:raise AssertionError('no pending leaf checkpoint')
    proc.send_signal(signal.SIGTERM);stdout,stderr=proc.communicate(timeout=5)
    assert proc.returncode==1,(stdout,stderr)
    stopped=json.loads(stdout);assert stopped['status']=='INCOMPLETE' and stopped['systematic']['pending']
    assert stopped['systematic']['leaves']=='0'

print('PASS: independent 64/48-sequence physical oracles, rare solution, misleading heuristic, complete UNSAT, unsupported scope, tiny archive, changed budgets, cache and journal recovery, fair A/B/C cooperation, unresolved oracle errors, disk limits, counter wrap, cursor validation, interruptible unlimited oracle')
