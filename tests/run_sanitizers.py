"""Compile the complete explorer and structural-repair tests with ASan/UBSan.
No production binary or checkpoint is replaced. LeakSanitizer is disabled for
this restricted runtime; this script does not claim a leak check.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--log',type=Path)
args=parser.parse_args()
core=next(line.split('=',1)[1].split() for line in (ROOT/'Makefile').read_text().splitlines() if line.startswith('CORE ='))
flags=['cc','-O1','-g','-std=c11','-Wall','-Wextra','-Wpedantic','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie','-Isrc',*subprocess.check_output(['pkg-config','--cflags','json-c'],text=True).split()]
with tempfile.TemporaryDirectory(prefix='galantic-sanitizers-') as temp:
    temp=Path(temp)
    log=args.log.open('w') if args.log else None
    try:
        for name,main in [('test-systematic','tests/test_systematic.c'),('test-research','tests/test_research.c'),('solver','src/solve_main.c')]:
            subprocess.run([*flags,main,*core,'-ljson-c','-o',str(temp/name)],cwd=ROOT,check=True,stdout=log,stderr=log)
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1',GALANTIC_TEST_MEMORY='512MiB',GALANTIC_RESEARCH_SOLVER=str(temp/'solver'))
        for command in [[temp/'test-systematic'],[temp/'test-research'],['python3','tests/integration_systematic.py']]:
            subprocess.run(list(map(str,command)),cwd=ROOT,env=env,check=True,stdout=log,stderr=log)
    finally:
        if log:log.close()
print('PASS: complete-space oracle, structural recombination/repair, process resume and A/B/C integration under ASan/UBSan (leak checking disabled)')
