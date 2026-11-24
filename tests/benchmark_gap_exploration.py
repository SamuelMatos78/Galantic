"""Reproduce exploratory neighborhoods of fully mutable secondary-structure puzzles."""

import argparse
import ctypes
from dataclasses import dataclass
import itertools
import json
import math
from pathlib import Path
import random
import re

from benchmark_downloaded import inspect, stem_pairs


GC = (b"GC", b"CG")
PAIRS = (*GC, b"AU", b"UA", b"UG", b"GU")
BASES = b"AUGC"


@dataclass(frozen=True)
class Result:
    seq: bytes
    structure: bytes
    tp: int
    fp: int
    fn: int
    gap: float

    @property
    def distance(self):
        return self.fp + self.fn

    @property
    def f1(self):
        denominator = 2 * self.tp + self.distance
        return 2 * self.tp / denominator if denominator else 1.0


def oracle(library_path, target, wanted):
    library = ctypes.CDLL(str(library_path.resolve()))
    library.fold_unconstrained.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    library.evaluate_target.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    library.fold_unconstrained.restype = library.evaluate_target.restype = ctypes.c_float

    def fold(seq):
        output = ctypes.create_string_buffer(len(seq) + 1)
        mfe = library.fold_unconstrained(seq, output)
        energy = library.evaluate_target(seq, target)
        if len(output.value) != len(seq) or not (math.isfinite(mfe) and math.isfinite(energy)):
            raise RuntimeError("ViennaRNA did not return a valid free fold and target energy")
        actual = stem_pairs(output.value.decode())
        return Result(seq, output.value, len(wanted & actual), len(actual - wanted),
                      len(wanted - actual), round(energy - mfe, 2))

    return fold


def proposal(seq, predicted, wanted, variables, gc_cap, rng):
    difference = wanted ^ stem_pairs(predicted.decode())
    near = {i + delta for pair in difference for i in pair for delta in (-1, 0, 1)}
    local = [(i, j) for i, j in variables if i in near or j in near]
    donors = [(i, j) for i, j in wanted if bytes((seq[i], seq[j])) in GC]
    i, j = rng.choice(local if local and rng.random() < 0.7 else variables)
    trial = bytearray(seq)
    if j < 0:
        trial[i] = rng.choice([base for base in BASES if base != seq[i]])
    else:
        old = bytes((seq[i], seq[j]))
        new = rng.choice([pair for pair in PAIRS if pair != old])
        trial[i], trial[j] = new
        if len(donors) >= gc_cap and old not in GC and new in GC:
            if not donors:
                return seq
            a, b = rng.choice(donors)
            trial[a], trial[b] = rng.choice(PAIRS[2:])
    return bytes(trial)


def rank(result):
    return (result.f1, -result.gap)


def anneal(fold, initial, wanted, variables, gc_cap, budget, random_seed):
    current = best = lowest_gap = initial
    seen = {initial.seq: initial}
    rng = random.Random(random_seed)
    step = 0
    while len(seen) < budget and step < budget * 50 and best.distance:
        step += 1
        if step % 240 == 0:
            current = best if (step // 240) % 2 else lowest_gap
        seq = proposal(current.seq, current.structure, wanted, variables, gc_cap, rng)
        if seq not in seen:
            result = seen[seq] = fold(seq)
            if rank(result) > rank(best):
                best = result
            if (result.gap, result.distance) < (lowest_gap.gap, lowest_gap.distance):
                lowest_gap = result
        result = seen[seq]
        weight = 0.06 if (step // 240) % 2 else 0.18
        temperature = 0.5 * (1 - (step % 240) / 240) + 0.07
        difference = result.gap - current.gap + weight * (result.distance - current.distance)
        if difference <= 0 or rng.random() < math.exp(-difference / temperature):
            current = result
    return best, len(seen), lowest_gap.gap


def neighborhood(initial, wanted, variables):
    seq = initial.seq
    difference = wanted ^ stem_pairs(initial.structure.decode())
    near = {i + delta for pair in difference for i in pair for delta in range(-2, 3)}
    moves = {}
    for i, j in variables:
        if j < 0:
            moves[i, j] = [((i, base),) for base in BASES if base != seq[i]]
        else:
            moves[i, j] = [((i, a), (j, b)) for a, b in PAIRS if (a, b) != (seq[i], seq[j])]
    yield from itertools.chain.from_iterable(moves.values())
    for a, b in itertools.combinations(moves, 2):
        if all(i in near or j in near for i, j in (a, b)):
            for first, second in itertools.product(moves[a], moves[b]):
                yield (*first, *second)


def scan(fold, initial, wanted, variables, gc_cap):
    best = initial
    evaluations = 0
    minimum = None
    for edits in neighborhood(initial, wanted, variables):
        seq = bytearray(initial.seq)
        for position, base in edits:
            seq[position] = base
        if sum(bytes((seq[a], seq[b])) in GC for a, b in wanted) > gc_cap:
            continue
        result = fold(bytes(seq))
        evaluations += 1
        minimum = result.gap if minimum is None else min(result.gap, minimum)
        if rank(result) > rank(best):
            best = result
        if not result.distance:
            break
    return best, evaluations, minimum


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("anneal", "scan"))
    parser.add_argument("puzzle", type=Path)
    parser.add_argument("seed_file", type=Path, help="JSON with candidate or a plain sequence")
    parser.add_argument("--library", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--budget", type=int, default=16000)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    if args.output.exists() or args.budget < 1:
        parser.error("output must be new and budget must be positive")
    puzzle = json.loads(args.puzzle.read_text())
    target = puzzle["secstruct"].encode()
    rules = re.fullmatch(r"SHAPE,0(?:,GC,([0-9]+))?", puzzle.get("constraints", ""))
    if (not rules or not inspect(args.puzzle)["physical_evaluation_allowed"] or
            puzzle.get("domains") is not None or puzzle.get("locks") not in (None, "o" * len(target))):
        parser.error("experiment requires a supported SHAPE,0 target with open domains and optional GC cap")
    gc_cap = int(rules[1]) if rules[1] is not None else len(target)
    seed_text = args.seed_file.read_text().strip()
    seq = (json.loads(seed_text)["candidate"] if seed_text.startswith("{") else seed_text).encode()
    wanted = stem_pairs(target.decode())
    if (len(seq) != len(target) or set(seq) - set(BASES) or
            any(bytes((seq[i], seq[j])) not in PAIRS for i, j in wanted) or
            sum(bytes((seq[a], seq[b])) in GC for a, b in wanted) > gc_cap):
        parser.error("seed violates the target pairing alphabet or GC cap")
    variables = sorted(wanted | {(i, -1) for i, symbol in enumerate(target) if symbol == ord(".")})
    fold = oracle(args.library, target, wanted)
    initial = fold(seq)
    if args.mode == "anneal":
        best, count, minimum = anneal(fold, initial, wanted, variables, gc_cap, args.budget, args.seed)
    else:
        best, count, minimum = scan(fold, initial, wanted, variables, gc_cap)
    result = {"puzzle": str(args.puzzle), "mode": args.mode, "random_seed": args.seed,
              "candidate": best.seq.decode(), "predicted_structure": best.structure.decode(),
              "tp_fp_fn": [best.tp, best.fp, best.fn], "f1": best.f1,
              "target_minus_mfe_kcal_mol": best.gap, "minimum_measured_gap_kcal_mol": minimum,
              "folds": count if args.mode == "anneal" else count + 1,
              "new_neighbors_scanned": count if args.mode == "scan" else None,
              "exact": best.structure == target}
    with args.output.open("x") as stream:
        json.dump(result, stream, indent=2)
        stream.write("\n")


if __name__ == "__main__":
    main()
