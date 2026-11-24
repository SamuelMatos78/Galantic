"""Compare A/B/C and cooperation from identical warm checkpoints on local fixtures."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
SOLVER = ROOT/'build/galantic-solve'
LIBRARY = ROOT/'data/galantic.glb'
FOLD = Path('/home/samuelm/.local/bin/RNAfold')
parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--puzzles', default='fixtures/components_hairpin.json,fixtures/components_bulge.json')
parser.add_argument('--folds', type=int, default=8)
parser.add_argument('--bootstrap-folds', type=int, default=0,
                    help='common startup fold budget; zero keeps a single unscored GLB seed for each arm')
parser.add_argument('--candidate-limit', type=int, default=1,
                    help='common candidate frontier cap, including the startup seed')
parser.add_argument('--seed', type=int, default=1)
parser.add_argument('--output', type=Path, default=ROOT/'local-data/results/diagnostic-scale/engine-arms')
args = parser.parse_args()
OUT = args.output if args.output.is_absolute() else ROOT/args.output
OUT.mkdir(parents=True, exist_ok=True)
env = dict(os.environ, RNAFOLD_BIN=str(FOLD), RNAEVAL_BIN='/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval')
ARMS = {
    'A': ['--research-strategies', 'glb,csp,parametric'],
    'B': ['--systematic', '--systematic-only', '--systematic-enumerate', '--systematic-share', '1'],
    'C': ['--research-strategies', 'mutation,recombination,conflict,diversity'],
    'ABC': ['--systematic', '--systematic-enumerate', '--systematic-share', '4',
            '--research-strategies', 'glb,csp,parametric,mutation,recombination,conflict,diversity'],
}


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run(puzzle, state, report, extra, folds):
    cmd = [SOLVER, puzzle, '--library', LIBRARY, '--research', '--research-state', state,
           '--research-rnafold', FOLD, '--research-seed', str(args.seed),
           '--candidate-limit', str(args.candidate_limit), '--research-max-candidates', '256',
           '--research-memory', '512MiB', '--research-max-state', '512MiB',
           '--research-nodes', '10000', '--research-max-steps', '2000',
           '--research-packet', '4', '--systematic-nodes', '100000',
           '--max-folds', str(folds), *extra, '--out', report]
    started = time.monotonic()
    result = subprocess.run(list(map(str, cmd)), cwd=ROOT, env=env, text=True,
                            capture_output=True, timeout=300)
    if result.returncode not in (0, 1):
        raise RuntimeError(f'{cmd}: rc={result.returncode}\n{result.stderr}\n{result.stdout[:1000]}')
    data = json.loads(Path(report).read_text())
    return data, (time.monotonic()-started)*1000


summary = {'format': 'galantic-small-engine-arms-1', 'seed': args.seed,
           'incremental_mfe_cap_per_arm': args.folds,
           'physical_model': {'RNAfold': subprocess.check_output([FOLD, '--version'], text=True, env=env).strip(),
                              'temperature_c': 37, 'dangles': 2, 'parameter_set': 'installed defaults'},
           'arms': {}, 'limitations': 'Synthetic/local fixtures; SOLVED_LOCAL does not imply Eterna acceptance.'}
for puzzle_arg in args.puzzles.split(','):
    puzzle = ROOT/puzzle_arg
    puzzle_json = json.loads(puzzle.read_text())
    tag = puzzle.stem
    folder = OUT/tag
    folder.mkdir(exist_ok=True)
    bootstrap = folder/'bootstrap.state.json'
    bootstrap_report = folder/'bootstrap.json'
    if bootstrap.exists():
        raise SystemExit(f'{bootstrap} already exists; choose a fresh output directory')
    # Generate one common GLB seed. With zero bootstrap folds, all arms start
    # from the same unevaluated sequence and spend their own equal RNAfold budget.
    boot, boot_ms = run(puzzle, bootstrap, bootstrap_report,
                        ['--research-strategies', 'glb'], args.bootstrap_folds)
    initial_hash = sha(bootstrap)
    if bootstrap.with_name(bootstrap.name+'.evidence').exists():
        evidence_source = bootstrap.with_name(bootstrap.name+'.evidence')
    else:
        evidence_source = None
    case = {'puzzle': puzzle_arg, 'id': puzzle_json.get('id'),
            'length': len(puzzle_json['secstruct']), 'unsupported_features': boot.get('unsupported_features'),
            'bootstrap': {'rnafold_calls_run': boot.get('rnafold_calls_run'),
                          'best_f1': (boot.get('best') or {}).get('f1'),
                          'candidate_count': boot.get('candidate_count'),
                          'elapsed_ms': boot_ms},
            'arms': {}}
    for name, extra in ARMS.items():
        state = folder/f'{name}.state.json'
        shutil.copy2(bootstrap, state)
        if evidence_source:
            shutil.copytree(evidence_source, state.with_name(state.name+'.evidence'))
        result_path = folder/f'{name}.json'
        r, elapsed = run(puzzle, state, result_path, extra, args.folds)
        best = r.get('best') or {}
        case['arms'][name] = {
            'status': r.get('status'), 'solver_status': r.get('solver_status'),
            'rnafold_calls_run': r.get('rnafold_calls_run'),
            'rnafold_calls_total': r.get('rnafold_calls_total'),
            'tp': best.get('tp'), 'fp': best.get('fp'), 'fn': best.get('fn'), 'f1': best.get('f1'),
            'mfe_energy_kcal_mol': best.get('energy_kcal_mol'),
            'complete_stems': best.get('complete_stems'), 'absent_stems': best.get('absent_stems'),
            'predicted_structure': best.get('predicted_structure'),
            'solver_status': r.get('solver_status'), 'systematic': r.get('systematic'),
            'strategies': r.get('strategies'), 'duplicates_reused': r.get('duplicates_reused'),
            'unique_predicted_structures': r.get('unique_predicted_structures'),
            'elapsed_ms': elapsed, 'state_sha256': sha(state),
            'checkpoint_bootstrap_sha256': initial_hash,
        }
    case['source_checkpoint_after_hash'] = sha(bootstrap)
    case['source_checkpoint_unchanged'] = case['source_checkpoint_after_hash'] == initial_hash
    summary['arms'][tag] = case
(OUT/'summary.json').write_text(json.dumps(summary, indent=2)+'\n')
print(OUT/'summary.json')
