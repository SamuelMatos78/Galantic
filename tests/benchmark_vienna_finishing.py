"""Compare ViennaRNA-guided GC relocations with a matched control on puzzle 5701158."""

import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import random
import re
import subprocess
import time


ROOT = Path(__file__).resolve().parents[1]
PUZZLE = ROOT / "local-data/puzzles/puzzle-5701158.json"
BASE = ROOT / "local-data/results/diagnostic-scale/5701158-recombine-cap1"
GC = ("GC", "CG")
AU_GU = ("AU", "UA", "GU", "UG")
OPTIONS = ("--temp=37", "--dangles=2")
FOLD_LINE = re.compile(r"([().]+)\s+\(\s*(-?\d+(?:\.\d+)?)\s*\)")


def pairs(structure):
    stack = []
    result = set()
    for pos, symbol in enumerate(structure):
        if symbol == "(":
            stack.append(pos)
        elif symbol == ")" and stack:
            result.add((stack.pop(), pos))
        elif symbol != ".":
            raise ValueError(f"invalid dot-bracket at position {pos + 1}")
    if stack:
        raise ValueError("unclosed pair in dot-bracket")
    return result


def stem_groups(pair_set):
    groups = []
    for left, right in sorted(pair_set):
        if not groups or groups[-1][-1] != (left - 1, right + 1):
            groups.append([])
        groups[-1].append((left, right))
    return groups


def dot_bracket(length, pair_set):
    structure = ["."] * length
    for left, right in pair_set:
        structure[left], structure[right] = "(", ")"
    return "".join(structure)


def pair_type(sequence, pair):
    left, right = pair
    return sequence[left] + sequence[right]


def version(binary):
    return subprocess.check_output([binary, "--version"], text=True, timeout=10).strip()


def structures(binary, options, records):
    records = list(records)
    input_text = "".join(f">{i}\n{sequence}\n" + (f"{target}\n" if target else "")
                         for i, (sequence, target) in enumerate(records))
    completed = subprocess.run([binary, *OPTIONS, *options], input=input_text,
                               text=True, capture_output=True, check=True, timeout=180)
    lines = completed.stdout.splitlines()
    if len(lines) != 3 * len(records):
        raise RuntimeError(f"unexpected {binary} output: {completed.stderr[-1000:]}")
    result = []
    for i, (sequence, _) in enumerate(records):
        label, echoed, folded = lines[3 * i:3 * i + 3]
        match = FOLD_LINE.fullmatch(folded.strip())
        if label != f">{i}" or echoed != sequence or not match or len(match[1]) != len(sequence):
            raise RuntimeError(f"invalid {binary} result for record {i}: {folded}")
        result.append((match[1], float(match[2])))
    return result


def energies(binary, records):
    records = list(records)
    results = structures(binary, (), records)
    for (_, expected), (evaluated, energy) in zip(records, results, strict=True):
        if evaluated != expected:
            raise RuntimeError("RNAeval returned a different structure")
        yield energy


def measure(sequence, predicted, mfe, target_energy, target_pairs):
    observed = pairs(predicted)
    tp, fp, fn = len(target_pairs & observed), len(observed - target_pairs), len(target_pairs - observed)
    return {
        "sequence": sequence,
        "predicted_structure": predicted,
        "mfe_kcal_mol": mfe,
        "target_kcal_mol": target_energy,
        "target_minus_mfe_kcal_mol": round(target_energy - mfe, 2),
        "tp": tp, "fp": fp, "fn": fn, "f1": 2 * tp / (2 * tp + fp + fn),
        "complete_stems": sum(set(stem) <= observed for stem in stem_groups(target_pairs)),
        "target_gc_pairs": sum(pair_type(sequence, pair) in GC for pair in target_pairs),
        "shape_exact": observed == target_pairs,
    }


def relocations(sequence, recipients, donors):
    result = set()
    for (left, right), (donor_left, donor_right), accept, donate in itertools.product(
        recipients, donors, GC, AU_GU
    ):
        trial = list(sequence)
        trial[left], trial[right] = accept
        trial[donor_left], trial[donor_right] = donate
        result.add("".join(trial))
    return sorted(result)


def search(binary, evaluator, target, target_pairs, correct, selected):
    started = time.monotonic()
    folds = structures(binary, ("--noPS",), ((seq, None) for seq in selected))
    target_energies = energies(evaluator, ((seq, target) for seq in selected))
    measured = [measure(seq, pred, mfe, energy, target_pairs)
                for seq, (pred, mfe), energy in zip(selected, folds, target_energies, strict=True)]
    observed = [pairs(result["predicted_structure"]) for result in measured]
    previously_missing = target_pairs - correct
    absent_stems = [set(stem) for stem in stem_groups(previously_missing)]
    return {
        "unconstrained_folds": len(measured),
        "target_energy_evaluations": len(measured),
        "wall_seconds": round(time.monotonic() - started, 3),
        "best_new": max(measured, key=lambda m: (m["f1"], -m["target_minus_mfe_kcal_mol"])),
        "smallest_gap_new": min(measured, key=lambda m: m["target_minus_mfe_kcal_mol"]),
        "candidates_with_missing_pairs_recovered": sum(bool(p & previously_missing) for p in observed),
        "candidates_with_missing_stem_completed": sum(
            any(stem <= p for stem in absent_stems) for p in observed
        ),
        "candidates_recovering_pairs_and_keeping_all_correct_pairs": sum(
            bool(p & previously_missing) and correct <= p for p in observed
        ),
        "exact_valid": sum(m["shape_exact"] and m["target_gc_pairs"] <= 6 for m in measured),
    }


def run(args):
    puzzle = json.loads(PUZZLE.read_text())
    target = puzzle["secstruct"]
    seed_file = BASE / "best-sequence.txt"
    sequence = seed_file.read_text().strip()
    if puzzle["constraints"] != "SHAPE,0,GC,6" or puzzle["locks"] != "o" * len(target):
        raise ValueError("benchmark expects 5701158 with the original GC quota and open locks")
    if len(sequence) != len(target) or set(sequence) - set("ACGU"):
        raise ValueError("invalid reference sequence")
    target_pairs = pairs(target)
    (predicted, mfe), = structures(args.rnafold, ("--noPS",), [(sequence, None)])
    (target_energy,) = energies(args.rnaeval, [(sequence, target)])
    baseline = measure(sequence, predicted, mfe, target_energy, target_pairs)
    if baseline["target_gc_pairs"] != 6 or not all(pair_type(sequence, p) in GC + AU_GU
                                                  for p in target_pairs):
        raise ValueError("reference sequence does not have six GC pairs and canonical target pairs")
    correct = pairs(predicted) & target_pairs
    absent_stems = [stem for stem in stem_groups(target_pairs) if not set(stem) & correct]
    if len(absent_stems) != 2 or set().union(*map(set, absent_stems)) != target_pairs - correct:
        raise ValueError("benchmark expects exactly two completely absent stems")
    donors = [p for p in sorted(correct) if pair_type(sequence, p) in GC]
    if len(donors) != 6:
        raise ValueError("benchmark expects all six GC pairs in correctly folded stems")

    forced = []
    for group in [*absent_stems, absent_stems[0] + absent_stems[1]]:
        mask = dot_bracket(len(target), group)
        (structure, energy), = structures(args.rnafold, ("--noPS", "-C", "--enforceConstraint"),
                                         [(sequence, mask)])
        observed = pairs(structure)
        if not set(group) <= observed:
            raise RuntimeError("RNAfold did not enforce the requested pairs")
        forced.append({
            "forced_pairs_1based": [[i + 1, j + 1] for i, j in group],
            "structure": structure,
            "energy_penalty_kcal_mol": round(energy - mfe, 2),
            "tp": len(observed & target_pairs),
            "fp": len(observed - target_pairs),
            "fn": len(target_pairs - observed),
        })

    started = time.monotonic()
    rng = random.Random(args.seed)
    ranked, control, pool = [], [], set()
    eval_count = 0
    for group in absent_stems:
        partial_target = dot_bracket(len(target), correct | set(group))
        rivals = {item["structure"] for item in forced if not set(group) <= pairs(item["structure"])}
        rivals.add(predicted)
        candidates = relocations(sequence, group, donors)
        count = args.folds // len(absent_stems)
        if count > len(candidates):
            raise ValueError(f"too many folds requested, maximum is {len(candidates) * len(absent_stems)}")
        scores = {}
        comparison_pairs = [(ss, pairs(ss)) for ss in [partial_target, *sorted(rivals)]]
        records = [(seq, ss) for seq in candidates for ss, pair_set in comparison_pairs
                   if all(pair_type(seq, pair) in GC + AU_GU for pair in pair_set)]
        for (seq, structure), energy in zip(records, energies(args.rnaeval, records), strict=True):
            scores.setdefault(seq, {})[structure] = energy
        eval_count += len(records)

        def rank(seq):
            values = scores[seq]
            partial_energy = values[partial_target]
            rival_energy = min([0.0, *(values[r] for r in rivals if r in values)])
            return round(partial_energy - rival_energy, 2), partial_energy, seq

        ranked.extend(sorted(candidates, key=rank)[:count])
        control.extend(rng.sample(candidates, count))
        pool.update(candidates)
    ranking_seconds = round(time.monotonic() - started, 3)

    return {
        "puzzle": str(puzzle["id"]),
        "rnafold": version(args.rnafold),
        "rnaeval": version(args.rnaeval),
        "options": list(OPTIONS),
        "seed_sha256": hashlib.sha256(seed_file.read_bytes()).hexdigest(),
        "control_seed": args.seed,
        "baseline": baseline,
        "forced_diagnostics": forced,
        "relocation_candidates": len(pool),
        "ranking_energy_evaluations": eval_count,
        "ranking_and_sampling_seconds": ranking_seconds,
        "sequences_shared_by_arms": len(set(ranked) & set(control)),
        "ranked": search(args.rnafold, args.rnaeval, target, target_pairs, correct, ranked),
        "control": search(args.rnafold, args.rnaeval, target, target_pairs, correct, control),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rnafold", default=os.environ.get("RNAFOLD_BIN", "RNAfold"))
    parser.add_argument("--rnaeval", default=os.environ.get("RNAEVAL_BIN", "RNAeval"))
    parser.add_argument("--folds", type=int, default=64, help="even number of unconstrained folds per arm")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.folds <= 0 or args.folds % 2:
        parser.error("--folds must be positive and even")
    if args.output.exists():
        parser.error(f"output already exists: {args.output}")
    result = run(args)
    with args.output.open("x") as report:
        report.write(json.dumps(result, indent=2) + "\n")
