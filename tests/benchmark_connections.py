"""Controlled comparison; writes separate reports and never rebuilds the GLB.

Before snapshot: analysis/baselines/structural-v1.tar.gz (extract and make all).
Usage: python3 tests/benchmark_connections.py --baseline /tmp/before/build/galantic-solve
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--baseline', type=Path, required=True)
parser.add_argument('--repeats', type=int, default=3)
args = parser.parse_args()
assert args.repeats > 0
output = ROOT / 'local-data/results/component-connections'
output.mkdir(parents=True, exist_ok=True)
lib = ROOT / 'data/galantic.glb'
cases = [ROOT / 'fixtures' / name for name in (
    'synthetic_basic.json', 'components_hairpin.json', 'components_internal.json',
    'components_bulge.json', 'components_multiloop.json', 'components_capacity_unsat.json',
    'pair_quotas_nested.json')]
frequencies = Counter()
rows = []
with tempfile.TemporaryDirectory(prefix='galantic-connections-') as temp:
    for name, target in [
        ('single-pair', '(...)'),
        ('nested-branches', '((..((..((...))..((...))..))..((...))..))'),
        ('five-branches', '((..(...)..(...)..(...)..(...)..(...)..))')]:
        path = Path(temp) / (name + '.json')
        path.write_text(json.dumps({'id': name, 'secstruct': target}))
        cases.append(path)
    for mode in ('assembly', 'physical'):
        selected = cases if mode == 'assembly' else cases[1:5]
        repeats = args.repeats if mode == 'assembly' else 1
        options = (['--no-fold', '--candidate-limit', '8', '--max-evals', '0'] if mode == 'assembly'
                   else ['--candidate-limit', '32', '--max-evals', '128', '--max-folds', '64'])
        for case in selected:
            reports = {'before': [], 'after': []}
            # Alternate executables to reduce systematic order bias.
            for repeat in range(repeats):
                for version in (('before', 'after') if repeat % 2 == 0 else ('after', 'before')):
                    binary = args.baseline if version == 'before' else ROOT / 'build/galantic-solve'
                    # Fork from a small shell so Linux child RSS does not inherit
                    # Python's current resident size as its starting high water.
                    run = subprocess.run(['/bin/sh', '-c', '"$@"; code=$?; exit "$code"',
                                          'galantic-benchmark', str(binary), str(case), '--library', str(lib), *options],
                                         cwd=ROOT, capture_output=True, text=True, timeout=120)
                    assert run.returncode in (0, 1), run.stderr
                    r = json.loads(run.stdout)
                    reports[version].append(r)
                    (output / f'{mode}-{case.stem}-{version}-{repeat}.json').write_text(
                        json.dumps(r, indent=2) + '\n')
            if mode == 'assembly':
                frequencies.update(c['type'] for c in reports['before'][0]['components'])
            row = {'case': case.stem, 'mode': mode, 'repeats': repeats, 'options': options}
            for version, rs in reports.items():
                r = rs[0]; st = r['instrumentation']; ph = r['physical_validation']
                row[version] = {
                    'status': r['status'], 'components': r['components_identified'],
                    'assembled_components': r['components_effectively_assembled'],
                    'root_candidates': r['complete_viable_candidates_from_assembly'],
                    'valid_selected_candidate': r.get('canonical_target_pairs_and_supported_constraints_satisfied', False),
                    'exact_fold': ph.get('exact_match'),
                    'variants': st['variants'], 'joins': st['combinations'],
                    'constraint_rejections': st['rejected'],
                    'propagation_rejections': st['residual_rejections'],
                    'interface_rejections': st.get('interface_rejections', 0),
                    'interface_checks': st.get('interface_checks', 0),
                    'equivalent_instantiations_reused': st.get('equivalent_instantiations_reused', 0),
                    'rnaeval_calls': st['energy_calls'], 'rnafold_calls': ph['rnafold_attempts'],
                    'median_total_ms': statistics.median(x['timings']['total_ms'] for x in rs),
                    'median_assembly_ms': statistics.median(x['instrumentation']['assembly_ms'] for x in rs),
                    'median_peak_rss_bytes': statistics.median(x['peak_rss_bytes'] for x in rs),
                }
            row['same_selected_sequence'] = reports['before'][0]['candidate'] == reports['after'][0]['candidate']
            assert row['same_selected_sequence'], (case, mode, 'selection regression')
            for key in ('root_candidates', 'assembled_components', 'status', 'valid_selected_candidate'):
                assert row['before'][key] == row['after'][key], (case, mode, key)
            row['stable_sequences'] = all(len({r['candidate'] for r in rs}) == 1 for rs in reports.values())
            rows.append(row)
summary = {'library_sha256': hashlib.sha256(lib.read_bytes()).hexdigest(),
           'baseline_binary_sha256': hashlib.sha256(args.baseline.read_bytes()).hexdigest(),
           'after_binary_sha256': hashlib.sha256((ROOT/'build/galantic-solve').read_bytes()).hexdigest(),
           'component_frequencies': frequencies, 'runs': rows,
           'scope': 'Local deterministic policy/beam sampling, not exhaustive structural coverage. '
                    'Assembly: three runs by default; physical: one run per case. '
                    'Peak RSS includes the complete process. No folding guarantee from ports.'}
(output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
print(json.dumps(summary, indent=2))
