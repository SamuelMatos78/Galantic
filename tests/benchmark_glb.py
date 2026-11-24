"""Reproducible GLB evolution benchmark, standard library only.

Default baseline is the archived v4 source, compiled afresh. No ensemble calls:
all RNAfold sequence evaluations are charged to the same MFE search budget.
Early exact matches stop normally. Audits are separate, one per built sequence.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tarfile
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--baseline', type=Path)
parser.add_argument('--output', type=Path, default=ROOT/'local-data/results/glb-evolution')
parser.add_argument('--repeats', type=int, default=3)
parser.add_argument('--hard-folds', type=int, default=512)
parser.add_argument('--skip-hard', action='store_true')
args = parser.parse_args()
assert args.repeats > 0 and args.hard_folds >= 0
args.output.mkdir(parents=True, exist_ok=True)
ENV = os.environ.copy()
if 'RNAEVAL_BIN' not in ENV and Path('/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval').exists():
    ENV['RNAEVAL_BIN'] = '/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(command, timeout=300):
    # Small shell prevents child RSS inheriting Python's high-water footprint.
    p = subprocess.run(['/bin/sh', '-c', '"$@"; code=$?; exit "$code"', 'glb-benchmark',
                        *map(str, command)], cwd=ROOT, env=ENV, capture_output=True,
                       text=True, timeout=timeout)
    assert p.returncode in (0, 1), (command, p.stderr, p.stdout[:300])
    return json.loads(p.stdout)


def pair_counts(ss, seq):
    stack, counts = [], dict(AU=0, GU=0, GC=0)
    kinds = {'AU': 'AU', 'UA': 'AU', 'GU': 'GU', 'UG': 'GU', 'GC': 'GC', 'CG': 'GC'}
    for i, ch in enumerate(ss):
        if ch == '(':
            stack.append(i)
        elif ch == ')':
            counts[kinds[seq[stack.pop()]+seq[i]]] += 1
    assert not stack
    return counts


def audit(r, case, physical):
    seq = r.get('candidate')
    if not seq:
        return {'built': False, 'rnafold_audit_calls': 0}
    raw = json.loads(case.read_text())
    assert len(seq) == len(r['target']) and set(seq) <= set('AUGC')
    for i, ch in enumerate(raw.get('locks', 'o'*len(seq))):
        if ch == 'x':
            assert seq[i] == r['initial_sequence'][i]
    for i, domain in enumerate(raw.get('domains', ['AUGC']*len(seq))):
        assert seq[i] in domain
    for entry in r['constraints']:
        assert entry['status'] in ('SATISFIED', 'UNSUPPORTED')
    counts = pair_counts(r['target'], seq)
    for kind, n in counts.items():
        q = r['target_pair_constraints'][kind]
        assert n == q['observed'] and q['min'] <= n <= q['max']
    result = {'built': True, 'target_pair_counts': counts, 'rnafold_audit_calls': 0}
    if physical and r['physical_validation'].get('predicted_structure'):
        p = subprocess.run([ENV.get('RNAFOLD_BIN', 'RNAfold'), '--noPS', '--dangles=2', '--temp=37'],
                           input=seq+'\n', text=True, capture_output=True, env=ENV, check=True, timeout=30)
        predicted = next(line.split()[0] for line in p.stdout.splitlines()
                         if line and line[0] in '.(' and len(line.split()[0]) == len(seq))
        assert predicted == r['physical_validation']['predicted_structure']
        result['rnafold_audit_calls'] = 1
    return result


def summarize(rs):
    r = rs[0]; st = r['instrumentation']; ph = r['physical_validation']; trace = r['assembly_trace_postorder']
    # Coverage/fallback denominators concern initial assembly only. Global
    # counters additionally include repair and are retained in raw reports.
    inputs = sum(x.get('template_input_states', 0) for x in trace)
    covered = sum(x.get('template_covered_input_states', 0) for x in trace)
    fb = sum(x.get('fallback_calls', 0) for x in trace)
    fs = sum(x.get('fallback_successes', 0) for x in trace)
    if not inputs:  # v4 did not instrument successful template/input states
        coverage = None
    else:
        coverage = covered/inputs
    return {
        'status': r['status'], 'built': bool(r.get('candidate')),
        'valid_selected': bool(r.get('canonical_target_pairs_and_supported_constraints_satisfied')),
        'root_candidates': r['complete_viable_candidates_from_assembly'],
        'queried_components_without_records': st['coverage_gaps'],
        'template_input_states': inputs or None, 'template_coverage_rate': coverage,
        'fallback_calls_assembly': fb, 'fallback_success_rate': fs/fb if fb else None,
        'fallback_frequency': fb/inputs if inputs else None,
        'fallback_candidates_total': st.get('fallback_candidates', 0),
        'parametric_candidates_total': st.get('parametric_candidates', 0),
        'parametric_novel_candidates': st.get('parametric_novel_candidates', 0),
        'parametric_equivalent_skipped': st.get('parametric_equivalent_skipped', 0),
        'local_csp_nodes': st.get('local_csp_nodes', 0),
        'local_budget_exhaustions': st.get('local_budget_exhaustions', 0),
        'equivalent_reuse': st.get('equivalent_instantiations_reused', 0),
        'template_instantiations': st['variants'], 'combinations': st['combinations'],
        'beam_discards': st['truncated'], 'exact_match': bool(ph.get('exact_match')),
        'selected_f1': ph.get('pairwise_f1'),
        'first_f1': r['validation_history'][0].get('pairwise_f1') if r['validation_history'] else None,
        'max_history_f1': max((x.get('pairwise_f1', 0) for x in r['validation_history']), default=None),
        'mfe_kcal_mol': ph.get('mfe_kcal_mol'), 'target_minus_mfe': ph.get('target_minus_mfe_kcal_mol'),
        'rnafold_search_calls': ph['rnafold_attempts'],
        'rnafold_successful_calls': ph['rnafold_successful_calls'],
        'rnafold_total_sequence_calls': ph['rnafold_attempts']+ph.get('ensemble_search_calls', 0)+ph.get('ensemble_calls', 0),
        'rnaeval_component_calls': ph['component_rnaeval_calls'],
        'median_total_ms': statistics.median(x['timings']['total_ms'] for x in rs),
        'median_assembly_ms': statistics.median(x['instrumentation']['assembly_ms'] for x in rs),
        'median_assembly_nonphysical_ms': statistics.median(x['instrumentation']['assembly_nonphysical_ms'] for x in rs),
        'median_peak_rss_bytes': statistics.median(x['peak_rss_bytes'] for x in rs),
        'stable_candidate': len({x.get('candidate') for x in rs}) == 1,
    }


with tempfile.TemporaryDirectory(prefix='galantic-glb-bench-') as temp:
    temp = Path(temp)
    archive = ROOT/'analysis/baselines/structural-v1.tar.gz'
    baseline = args.baseline
    if baseline is None:
        with tarfile.open(archive) as t:
            t.extractall(temp/'v4', filter='data')
        subprocess.run(['make', '-C', str(temp/'v4'), 'all'], check=True, capture_output=True)
        baseline = temp/'v4/build/galantic-solve'
    full = ROOT/'data/galantic.glb'
    empty, sparse = temp/'empty.glb', temp/'sparse.glb'
    factory = ROOT/'build/galantic-library'
    run([factory, 'build', '--max-size', '128', '--output', empty])
    run([factory, 'build', '--max-size', '240', '--output', sparse])
    cases = [ROOT/'fixtures'/f'components_{kind}.json' for kind in
             ('hairpin', 'bulge', 'internal', 'multiloop', 'repair')]
    cases += [ROOT/'fixtures/pair_quotas_nested.json', ROOT/'local-data/puzzles/puzzle-11098075.json', ROOT/'fixtures/local_csp_coupled.json']
    hard = ROOT/'local-data/puzzles/puzzle-5701158.json'
    suites = [('assembly', full, cases, args.repeats),
              ('assembly-empty', empty, cases[:4]+cases[5:6], args.repeats),
              ('assembly-sparse', sparse, cases, args.repeats),
              ('physical', full, cases, 1), ('physical-empty', empty, cases[:4], 1)]
    if not args.skip_hard:
        suites += [('hard-assembly', full, [hard], 1), ('hard-physical', full, [hard], 1)]
    rows = []
    for suite, lib, selected, repeats in suites:
        for case in selected:
            physical = 'physical' in suite
            options = ['--candidate-limit', '128' if suite.startswith('hard') else '32',
                       '--max-evals', '128' if physical else '0']
            if physical:
                options += ['--max-folds', '64', '--physical-folds', str(args.hard_folds if suite.startswith('hard') else 0),
                            '--physical-beam', '4', '--conflict-mode', 'exclusion']
            else:
                options += ['--no-fold']
            versions = {'v4': (baseline, []), 'legacy': (ROOT/'build/galantic-solve', ['--glb-mode', 'legacy']),
                        'fallback': (ROOT/'build/galantic-solve', ['--glb-mode', 'fallback']),
                        'expanded': (ROOT/'build/galantic-solve', [])}
            reports = {v: [] for v in versions}
            audits = {}
            for repeat in range(repeats):
                for version in (versions if repeat%2 == 0 else reversed(versions)):
                    binary, extra = versions[version]
                    print(f'{suite} {case.stem} {version} repeat={repeat}', flush=True)
                    r = run([binary, case, '--library', lib, *options, *extra])
                    reports[version].append(r)
                    (args.output/f'{suite}-{case.stem}-{version}-{repeat}.json').write_text(json.dumps(r, indent=2)+'\n')
                    if repeat == 0:
                        audits[version] = audit(r, case, physical)
                    assert r['physical_validation']['rnafold_attempts'] <= (64+(args.hard_folds if suite.startswith('hard') else 0))
                    assert not r['physical_validation'].get('ensemble_calls')
                    assert not r['physical_validation'].get('ensemble_search_calls')
            # v4 archive predates the connection cache. Legacy is the same
            # selection/insertion stream and isolates its efficiency benefit.
            a, b = reports['v4'][0], reports['legacy'][0]
            assert a['candidate'] == b['candidate'], (suite, case, 'legacy compatibility')
            assert [x['sequence'] for x in a['validation_history']] == [x['sequence'] for x in b['validation_history']]
            rows.append({'suite': suite, 'case': case.stem, 'repeats': repeats, 'options': options,
                         'library_sha256': sha(lib), 'audits': audits,
                         'versions': {v: summarize(rs) for v, rs in reports.items()}})
            (args.output/'partial.json').write_text(json.dumps(rows, indent=2)+'\n')
    version = subprocess.run([ENV.get('RNAFOLD_BIN', 'RNAfold'), '--version'], text=True, capture_output=True, check=True).stdout.strip()
    source_paths = sorted((ROOT/'src').glob('*.[ch]'))+[ROOT/'Makefile']
    result = {'rnafold': version, 'rnaeval': ENV.get('RNAEVAL_BIN', 'RNAeval'),
              'conditions': '37C, dangles=2, installed defaults; ensemble disabled for strictly counted equal RNAfold budgets',
              'baseline_archive_sha256': sha(archive), 'baseline_binary_sha256': sha(baseline),
              'after_binary_sha256': sha(ROOT/'build/galantic-solve'), 'full_library_sha256': sha(full),
              'source_sha256': {str(p.relative_to(ROOT)): sha(p) for p in source_paths},
              'scope': 'Deterministic cases, equal per-case search caps, early stop on exact MFE. '
                       'RNAfold audits are separate, one per built physical candidate. No Eterna submission. '
                       'Assembly repetitions alternate binary order; physical results have one run per case. '
                       'Input-state coverage is not coverage of all possible RNA sequences.',
              'runs': rows}
    (args.output/'summary.json').write_text(json.dumps(result, indent=2)+'\n')
    (args.output/'partial.json').unlink()
    print(args.output/'summary.json')
