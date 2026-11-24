"""Reproducible target-vs-MFE energy and direct-pair conflict audit."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--rnaeval', type=Path,
                    default=Path('/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval'))
parser.add_argument('--rnafold', type=Path, default=Path('/home/samuelm/.local/bin/RNAfold'))
parser.add_argument('--solver', type=Path, default=ROOT/'build/galantic-solve')
parser.add_argument('--library', type=Path, default=ROOT/'data/galantic.glb')
parser.add_argument('--output', type=Path,
                    default=ROOT/'local-data/results/diagnostic-scale/5701158-energy-conflicts.json')
args = parser.parse_args()

puzzle = json.loads((ROOT/'local-data/puzzles/puzzle-5701158.json').read_text())
state_path = ROOT/'local-data/results/persistent-research/5701158.state.json'
stem_path = ROOT/'local-data/results/systematic-search/stem-interference.json'
state = json.loads(state_path.read_text())['payload']
if not stem_path.exists():
    subprocess.run([sys.executable, str(ROOT/'tests/analyze_stem_interference.py'),
                    '--state', str(state_path), '--output', str(stem_path)],
                   check=True, cwd=ROOT)
stems = json.loads(stem_path.read_text())
champion = next(c for c in state['candidates'] if c['id']==state['best'])
target = puzzle['secstruct']


def partners(structure):
    stack, out = [], {}
    for i, char in enumerate(structure):
        if char == '(':
            stack.append(i)
        elif char == ')':
            if not stack:
                raise ValueError('unbalanced structure')
            j = stack.pop()
            out[i] = j
            out[j] = i
        elif char != '.':
            raise ValueError(f'unsupported structure symbol {char!r}')
    if stack:
        raise ValueError('unbalanced structure')
    return out


def evaluate(sequence, structure):
    proc = subprocess.run([str(args.rnaeval), '--dangles=2', '--temp=37'],
                          input=f'{sequence}\n{structure}\n', text=True,
                          capture_output=True, check=True, timeout=60)
    match = re.search(r'\(\s*(-?\d+(?:\.\d+)?)\s*\)\s*$', proc.stdout.strip())
    if not match:
        raise RuntimeError(f'RNAeval energy not parsed: {proc.stdout[-300:]}')
    return float(match.group(1))


def ensemble(sequence, target):
    with tempfile.TemporaryDirectory(prefix='galantic-5701158-ensemble-') as directory:
        proc = subprocess.run([str(args.rnafold), '--partfunc', '--dangles=2', '--temp=37'],
                              input=sequence+'\n', text=True, capture_output=True,
                              cwd=directory, check=True, timeout=60)
        mfe_frequency = None
        ensemble_energy = None
        for line in proc.stdout.splitlines():
            energy_match = re.search(r'\[\s*(-?\d+(?:\.\d+)?)\s*\]', line)
            if energy_match:
                ensemble_energy = float(energy_match.group(1))
            frequency_match = re.search(r'frequency of mfe structure in ensemble\s+([\d.eE+-]+)', line)
            if frequency_match:
                mfe_frequency = float(frequency_match.group(1))
        dotplot = Path(directory)/'dot.ps'
        if not dotplot.exists():
            raise RuntimeError('RNAfold partition function did not produce dot.ps')
        probabilities = {}
        for line in dotplot.read_text().splitlines():
            fields = line.split()
            if len(fields) >= 4 and fields[3] == 'ubox':
                i, j, root_probability = int(fields[0]), int(fields[1]), float(fields[2])
                probabilities[(i-1, j-1)] = root_probability*root_probability
    target_partners = partners(target)
    target_pairs = [(i, j) for i, j in target_partners.items() if i < j]
    stem_probabilities = {}
    missing_ids = set(map(int, stems['missing_stem_ids']))
    for stem_id, stem in stems['stems'].items():
        if int(stem_id) not in missing_ids:
            continue
        stem_probabilities[stem_id] = [
            {'pair_1based': [i+1, j+1], 'probability': probabilities.get((i, j), 0.0)}
            for i, j in stem['pairs']
        ]
    non_target = [
        {'pair_1based': [i+1, j+1], 'bases': sequence[i]+sequence[j], 'probability': probability}
        for (i, j), probability in probabilities.items() if target_partners.get(i) != j
    ]
    non_target.sort(key=lambda item: (-item['probability'], item['pair_1based']))
    target_probs = [probabilities.get(pair, 0.0) for pair in target_pairs]
    return {
        'partition_function_free_energy_kcal_mol': ensemble_energy,
        'mfe_frequency_in_ensemble': mfe_frequency,
        'target_pair_probability_mean': sum(target_probs)/len(target_probs) if target_probs else None,
        'missing_stem_target_pair_probabilities': stem_probabilities,
        'top_non_target_pairs': non_target[:64],
        'top_non_target_probability_sum': sum(item['probability'] for item in non_target[:64]),
    }


records = {}


def add(sequence, structure, source, **metadata):
    records.setdefault(sequence, {'sequence': sequence, 'predicted_structure': structure,
                                  'sources': [], 'metadata': []})
    item = records[sequence]
    item['sources'].append(source)
    item['metadata'].append(metadata)


add(champion['sequence'], champion['predicted_structure'], 'champion',
    candidate_id=champion['id'], f1=champion['f1'], tp=champion['tp'],
    fp=champion['fp'], fn=champion['fn'])
for stem_id, item in stems['per_missing_stem'].items():
    for candidate in item.get('minimum_edit_candidates', []):
        add(candidate['sequence'], candidate['predicted_structure'], f'minimum_stem_{stem_id}',
            candidate_id=candidate['id'], component_stem=int(stem_id),
            hamming=candidate['hamming_from_champion'],
            f1=candidate['f1'], tp=candidate['tp'], fp=candidate['fp'], fn=candidate['fn'])

source_ids = {c['id'] for c in state['candidates']}
original_ids = {c['id'] for c in json.loads(
    (ROOT/'local-data/results/persistent-research/5701158.state.json').read_text()
)['payload']['candidates']}
for version in ('v2', 'v3', 'v4'):
    path = ROOT/f'local-data/results/systematic-search/stem-groups-champion-{version}/5701158.state.json'
    if not path.exists():
        continue
    payload = json.loads(path.read_text())['payload']
    for c in payload['candidates']:
        if c.get('reverse_group_size', 0) < 2 or c['id'] in original_ids or c['state'] != 'EVALUATED':
            continue
        add(c['sequence'], c['predicted_structure'], f'group_{version}',
            candidate_id=c['id'], group_components=c.get('reverse_group_components'),
            hamming_from_champion=sum(a != b for a, b in zip(c['sequence'], champion['sequence'])),
            f1=c.get('f1'), tp=c.get('tp'), fp=c.get('fp'), fn=c.get('fn'))

target_pairs = partners(target)
mfe_pairs = partners(champion['predicted_structure'])
incorrect_pairs = []
for i, j in sorted((i, j) for i, j in mfe_pairs.items() if i < j and target_pairs.get(i) != j):
    occupied = []
    for pos in (i, j):
        partner = target_pairs.get(pos)
        if partner is not None:
            occupied.append([pos+1, partner+1])
    incorrect_pairs.append({'mfe_pair_1based': [i+1, j+1],
                            'bases': champion['sequence'][i]+champion['sequence'][j],
                            'overlaps_target_pair_endpoints_1based': occupied})
missing_endpoints = []
for i, j in sorted((i, j) for i, j in target_pairs.items() if i < j and mfe_pairs.get(i) != j):
    missing_endpoints.append({'target_pair_1based': [i+1, j+1],
                              'target_pair_bases': champion['sequence'][i]+champion['sequence'][j],
                              'mfe_partner_1based': [mfe_pairs.get(i, -1)+1 if i in mfe_pairs else None,
                                                     mfe_pairs.get(j, -1)+1 if j in mfe_pairs else None]})

evaluated = []
for item in sorted(records.values(), key=lambda c: (c['sources'][0], c['sequence'])):
    seq, ss = item['sequence'], item['predicted_structure']
    item['target_energy_kcal_mol'] = evaluate(seq, target)
    item['predicted_structure_energy_kcal_mol'] = evaluate(seq, ss)
    item['target_minus_predicted_kcal_mol'] = round(
        item['target_energy_kcal_mol']-item['predicted_structure_energy_kcal_mol'], 2)
    item['hamming_from_champion'] = sum(a != b for a, b in zip(seq, champion['sequence']))
    evaluated.append(item)

context = json.loads(state['context'])
champion_ensemble = ensemble(champion['sequence'], target)
with tempfile.TemporaryDirectory(prefix='galantic-5701158-parser-') as directory:
    parser_report = Path(directory)/'parse-audit.json'
    subprocess.run([str(args.solver), str(ROOT/'local-data/puzzles/puzzle-5701158.json'), '--library', str(args.library),
                    '--no-fold', '--out', str(parser_report)], check=True, capture_output=True,
                   text=True, timeout=60)
    parser_audit = json.loads(parser_report.read_text())
result = {
    'format': 'galantic-energy-conflicts-2',
    'puzzle_id': str(puzzle['id']),
    'length': len(target),
    'context_hash': state['context_hash'],
    'physical_model': {'RNAfold_version': 'ViennaRNA 2.8.0', 'RNAeval_version': 'ViennaRNA 2.8.0',
                       'temperature_c': 37, 'dangles': 2,
                       'parameter_set': 'installed defaults',
                       'RNAfold_sha256': hashlib.sha256(args.rnafold.read_bytes()).hexdigest(),
                       'RNAeval_sha256': hashlib.sha256(args.rnaeval.read_bytes()).hexdigest(),
                       'experimental_SHAPE_reactivity_applied_to_energy_model': False},
    'puzzle_rule_scope': {'type': puzzle.get('type'), 'constraints': puzzle.get('constraints'),
                          'unsupported_features': parser_audit.get('unsupported_features'),
                          'SHAPE_semantics': 'Eterna SHAPE,0 compares the folded pair map with objective state 0; this report does not add experimental SHAPE reactivity to ViennaRNA',
                          'candidate_constraint_results': champion.get('constraints'),
                          'parser_fold_attempts': parser_audit.get('physical_validation', {}).get('rnafold_attempts')},
    'champion': {'f1': champion['f1'], 'tp': champion['tp'], 'fp': champion['fp'],
                 'fn': champion['fn'], 'complete_stems': champion['complete_stems'],
                 'mfe_energy_kcal_mol': champion['energy_kcal_mol'],
                 'ensemble': champion_ensemble},
    'incorrect_mfe_pairs': incorrect_pairs,
    'missing_target_pairs_endpoint_diagnosis': missing_endpoints,
    'rnaeval_calls': len(evaluated)*2,
    'candidates': evaluated,
    'interpretation': 'RNAeval compares fixed target and predicted structures under the installed local model. The serialized Eterna SHAPE,0 rule is an exact structure check and is reported separately; SCRIPT rules and official acceptance are not modeled here.'
}
for constraint in result['puzzle_rule_scope']['candidate_constraint_results'] or []:
    if constraint.get('name') == 'SHAPE' and constraint.get('limit') == 0:
        constraint.update(target_state=0, scope='FULL_TARGET_BASE_PAIR_MAP',
                          status='SATISFIED' if champion.get('predicted_structure') == target else 'VIOLATED')
out = args.output if args.output.is_absolute() else ROOT/args.output
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(json.dumps(result, indent=2)+'\n')
print(json.dumps({'output': str(out), 'candidate_sequences': len(evaluated),
                  'RNAeval_calls': result['rnaeval_calls'],
                  'ensemble_free_energy': champion_ensemble['partition_function_free_energy_kcal_mol'],
                  'mfe_frequency': champion_ensemble['mfe_frequency_in_ensemble'],
                  'champion_target_minus_MFE_kcal_mol': next(x['target_minus_predicted_kcal_mol']
                      for x in evaluated if 'champion' in x['sources']),
                  'incorrect_mfe_pairs': incorrect_pairs}, indent=2))
