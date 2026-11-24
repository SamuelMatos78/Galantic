"""Controlled 5701158 run for source-local conflict-group ordering."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--source-state', type=Path,
                    default=ROOT/'local-data/results/persistent-research/5701158.state.json')
parser.add_argument('--output-dir', type=Path,
                    default=ROOT/'local-data/results/diagnostic-scale/5701158-conflict-coupling')
parser.add_argument('--folds', type=int, default=64)
parser.add_argument('--seed', type=int, default=1)
parser.add_argument('--rnafold', type=Path, default=Path('/home/samuelm/.local/bin/RNAfold'))
parser.add_argument('--rnaeval', type=Path,
                    default=Path('/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval'))
args = parser.parse_args()


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


source = args.source_state if args.source_state.is_absolute() else ROOT/args.source_state
outdir = args.output_dir if args.output_dir.is_absolute() else ROOT/args.output_dir
outdir.mkdir(parents=True, exist_ok=False)
source_hash = sha(source)
state = outdir/'5701158.state.json'
report = outdir/'report.json'
shutil.copy2(source, state)
evidence = Path(str(source)+'.evidence')
if evidence.is_dir():
    shutil.copytree(evidence, Path(str(state)+'.evidence'))
initial = json.loads(state.read_text())['payload']
first_new_id = max((int(c['id']) for c in initial['candidates']), default=-1) + 1
cmd = [str(ROOT/'build/galantic-solve'), str(ROOT/'local-data/puzzles/puzzle-5701158.json'), '--research',
       '--library', str(ROOT/'data/galantic.glb'), '--research-state', str(state),
       '--max-folds', str(args.folds), '--research-max-steps', '2000', '--research-seed', str(args.seed),
       '--research-memory', '536870912', '--research-max-state', '536870912',
       '--research-max-candidates', '4544', '--research-nodes', '50000', '--candidate-limit', '128',
       '--research-packet', '4', '--systematic', '--systematic-nodes', '100000',
       '--systematic-share', '1000000', '--systematic-disk-budget', '67108864', '--target-evals', '0',
       '--fold-timeout', '10', '--research-rnafold', str(args.rnafold),
       '--research-strategies', 'glb,csp,parametric,mutation,recombination,conflict,diversity',
       '--research-selection', 'niches', '--research-credit', 'contributions',
       '--research-context', 'installed-defaults', '--out', str(report)]
env = dict(os.environ, RNAFOLD_BIN=str(args.rnafold), RNAEVAL_BIN=str(args.rnaeval))
started = time.monotonic()
proc = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True, timeout=360)
elapsed = (time.monotonic()-started)*1000
if proc.returncode not in (0, 1):
    raise SystemExit(f'Galantic failed (exit={proc.returncode}):\n{proc.stderr}\n{proc.stdout[-3000:]}')

result = json.loads(report.read_text())
payload = json.loads(state.read_text())['payload']
new_candidates = [c for c in payload['candidates'] if int(c['id']) >= first_new_id]
groups = Counter(tuple(c.get('reverse_group_components', [])) for c in new_candidates
                 if c.get('reverse_group_size', 0) >= 2)
best = result.get('best') or {}
baseline_path = ROOT/'local-data/results/systematic-search/stem-groups-champion-v4/summary.json'
baseline = json.loads(baseline_path.read_text()) if baseline_path.exists() else None
summary = {
    'format': 'galantic-conflict-coupling-benchmark-1',
    'puzzle_id': '5701158',
    'source_checkpoint_sha256': source_hash,
    'source_checkpoint_preserved': sha(source) == source_hash,
    'copied_checkpoint_sha256': sha(state),
    'library_sha256': sha(ROOT/'data/galantic.glb'),
    'rnafold_sha256': sha(args.rnafold),
    'rnaeval_sha256': sha(args.rnaeval),
    'rnafold_version': result.get('engine'),
    'physical_model': '37C, dangles=2, installed defaults; MFE-only; no experimental SHAPE reactivity; Eterna SHAPE,0 checked against the MFE pair map',
    'incremental_mfe_budget': args.folds,
    'seed': args.seed,
    'rnafold_calls_run': result.get('rnafold_calls_run'),
    'rnafold_calls_total': result.get('rnafold_calls_total'),
    'best_before': result.get('best_f1_before_run'),
    'best_after': result.get('best_f1_after_run'),
    'best_metrics': {k: best.get(k) for k in
                     ('f1', 'tp', 'fp', 'fn', 'complete_stems', 'partial_stems', 'absent_stems')},
    'new_unique_candidates': len(new_candidates),
    'new_group_candidates': sum(c.get('reverse_group_size', 0) >= 2 for c in new_candidates),
    'new_group_pairs': {str(k): v for k, v in groups.items()},
    'systematic_progress': {k: result.get('systematic', {}).get(k)
                            for k in ('leaves', 'nodes', 'pruned_nodes', 'coverage_complete')},
    'duplicates_reused': result.get('duplicates_reused'),
    'unique_predicted_structures': result.get('unique_predicted_structures'),
    'elapsed_ms': result.get('total_ms'),
    'elapsed_ms_wall': elapsed,
    'peak_rss_bytes': result.get('peak_rss_bytes'),
    'solver_status': result.get('solver_status'),
    'unsupported_features': result.get('unsupported_features'),
    'baseline_v4': ({k: baseline.get(k) for k in
                     ('incremental_mfe_budget', 'rnafold_calls_run', 'best', 'elapsed_ms', 'peak_rss_bytes')}
                    if baseline else None),
    'argv': cmd,
    'report': str(report.relative_to(ROOT)),
}
(outdir/'summary.json').write_text(json.dumps(summary, indent=2)+'\n')
print(json.dumps(summary, indent=2))
