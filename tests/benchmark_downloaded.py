"""Measure the downloaded suite without touching checkpoints or puzzle inputs."""

import argparse
import hashlib
import json
import os
from pathlib import Path
from statistics import median
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LIBRARY = ROOT / "data/galantic.glb"
sys.path.insert(0, str(ROOT / "tools"))
from puzzle_preflight import inspect


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def stem_pairs(structure):
    stack = []
    result = set()
    for pos, symbol in enumerate(structure):
        if symbol == "(":
            stack.append(pos)
        elif symbol == ")":
            result.add((stack.pop(), pos))
        elif symbol != ".":
            raise ValueError(f"invalid dot-bracket at position {pos}")
    if stack:
        raise ValueError("unclosed pair")
    return result


def audit(report, preflight, fold):
    seq = report["candidate"]
    target = report["target"]
    assert len(seq) == len(target) == preflight["target_length"]
    assert set(seq) <= set("ACGU")
    assert all(lock != "x" or original == actual for lock, original, actual in
               zip(report["locks"], report["initial_sequence"], seq, strict=True))
    pairs = [seq[left] + seq[right] for left, right in stem_pairs(target)]
    counts = {"AU": pairs.count("AU") + pairs.count("UA"),
              "GU": pairs.count("GU") + pairs.count("UG"),
              "GC": pairs.count("GC") + pairs.count("CG")}
    assert sum(counts.values()) == len(pairs)
    output = subprocess.run([fold, "--noPS", "--temp=37", "--dangles=2"],
                            input=seq + "\n", text=True, capture_output=True,
                            timeout=30, check=True).stdout.splitlines()
    observed = next(line.split()[0] for line in output if line.startswith(("(", ".")))
    assert observed == target
    for rule in preflight["constraints"]:
        if rule["status"] == "METADATA":
            continue
        assert rule["status"] == "SUPPORTED", rule
        name, limit = rule["name"], int(rule["value"])
        if name == "SHAPE":
            assert limit == 0 and observed == target
        elif name in counts:
            assert counts[name] <= limit if name == "GC" else counts[name] >= limit
        elif name in ("AUMAX", "GUMAX", "GCMIN"):
            assert counts[name[:2]] >= limit if name == "GCMIN" else counts[name[:2]] <= limit
        elif name.startswith("CONSECUTIVE_"):
            assert name[-1] * limit not in seq
        elif name in ("MUTATION", "MINMUTATION"):
            edits = sum(a != b for a, b in zip(report["initial_sequence"], seq, strict=True))
            assert edits >= limit if name == "MINMUTATION" else edits <= limit
        elif name in ("A", "C", "G", "U"):
            assert seq.count(name) >= limit
        elif name in ("MAXA", "MAXC", "MAXG", "MAXU"):
            assert seq.count(name[-1]) <= limit
        else:
            raise ValueError(f"unexpected supported constraint {rule}")
    return {"unconstrained_audit_folds": 1, "exact": True, "target_pairs": counts,
            "sequence_sha256": hashlib.sha256(seq.encode()).hexdigest()}


def execute(binary, puzzle, options):
    cmd = [binary, puzzle, "--library", LIBRARY, *options]
    process = subprocess.run(cmd, text=True, capture_output=True, timeout=180)
    if process.returncode not in (0, 1):
        raise RuntimeError(f"{puzzle.name}: exit {process.returncode}: {process.stderr}")
    report = json.loads(process.stdout)
    assert (process.returncode == 0) == bool(report["complete_solution"])
    return report


def summarize(reports, preflight, fold):
    report = reports[0]
    physics = report["physical_validation"]
    signatures = [(r["status"], r["candidate"], r["validation_history"]) for r in reports]
    assert all(signature == signatures[0] for signature in signatures)
    pairs = [physics.get(name) for name in ("correct_pairs", "unwanted_pairs", "missing_pairs")]
    row = {
        "status": report["status"],
        "physical_engine": physics["engine"],
        "mfe_folds": physics["rnafold_attempts"],
        "finishing_mfe_folds": physics.get("finishing_fold_calls", 0),
        "finishing_rnaeval_calls": physics.get("finishing_rnaeval_calls", 0),
        "finishing_folds_reallocated": physics.get("finishing_folds_reallocated", 0),
        "tp_fp_fn": pairs,
        "f1": physics.get("pairwise_f1"),
        "target_minus_mfe_kcal_mol": physics.get("target_minus_mfe_kcal_mol"),
        "assembly_ms_samples": [r["instrumentation"]["assembly_ms"] for r in reports],
        "total_ms_samples": [r["timings"]["total_ms"] for r in reports],
        "assembly_ms_median": median(r["instrumentation"]["assembly_ms"] for r in reports),
        "total_ms_median": median(r["timings"]["total_ms"] for r in reports),
        "residual_flow_tests": report["instrumentation"]["residual_tests"],
        "candidate_sha256": hashlib.sha256(report["candidate"].encode()).hexdigest() if report["candidate"] else None,
    }
    if report["complete_solution"]:
        row["independent_local_audit"] = audit(report, preflight, fold)
    for name in ("rnalib_gap_search", "rnalib_motif_check"):
        if name in physics:
            samples = [r["physical_validation"][name] for r in reports]
            row[name] = {key: value for key, value in samples[0].items() if key != "elapsed_ms"}
            row[name]["elapsed_ms_samples"] = [sample["elapsed_ms"] for sample in samples]
            assert all(all(sample[key] == value for key, value in row[name].items()
                           if key != "elapsed_ms_samples") for sample in samples)
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--solver", type=Path, default=ROOT / "build/galantic-solve")
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--repeat", type=int, default=3)
    parser.add_argument("--finish-folds", type=int, default=0)
    parser.add_argument("--finish-evals", type=int, default=64)
    parser.add_argument("--gap-folds", type=int, default=0)
    parser.add_argument("--motif-folds", type=int, default=0)
    parser.add_argument("--holdout", type=Path, action="append", default=[])
    parser.add_argument("--holdout-only", action="store_true")
    args = parser.parse_args()
    if args.repeat < 1 or args.output.exists() or not 0 <= args.finish_folds < 16:
        parser.error("--repeat must be positive, --output new, and --finish-folds in 0..15")
    if not 0 <= args.gap_folds <= 100000 or not 0 <= args.motif_folds <= 10000000:
        parser.error("--gap-folds in 0..100000 and --motif-folds in 0..10000000")
    if args.holdout_only and not args.holdout:
        parser.error("--holdout-only requires at least one --holdout input")
    fold = os.environ.get("RNAFOLD_BIN", "RNAfold")
    binaries = {"current": args.solver.resolve()}
    if args.baseline:
        binaries = {"baseline": args.baseline.resolve(), **binaries}
    common = ["--candidate-limit", "8", "--max-evals", "16"]
    options = {label: [*common, "--max-folds", "16"] for label in binaries}
    if args.finish_folds:
        binaries["finishing"] = binaries["current"]
        options["finishing"] = [*common, "--max-folds", str(16 - args.finish_folds),
                                "--finish-folds", str(args.finish_folds),
                                "--finish-evals", str(args.finish_evals)]
    if args.gap_folds or args.motif_folds:
        binaries["rnalib"] = binaries["current"]
        options["rnalib"] = [*options["current"], "--gap-folds", str(args.gap_folds),
                             "--motif-folds", str(args.motif_folds)]
    result = {"options": options, "repeat": args.repeat, "library_sha256": sha(LIBRARY),
              "binaries_sha256": {key: sha(path) for key, path in binaries.items()}, "puzzles": {}}
    puzzles = args.holdout if args.holdout_only else [*sorted((ROOT / "local-data/puzzles").glob("puzzle-*.json")), *args.holdout]
    for puzzle in puzzles:
        preflight = inspect(puzzle)
        row = {"sha256": sha(puzzle), "preflight": preflight, "runs": {}}
        result["puzzles"][puzzle.name] = row
        if not preflight["physical_evaluation_allowed"]:
            row["status"] = "PREFLIGHT_BLOCKED"
            continue
        print(puzzle.name, flush=True)
        reports = {label: [] for label in binaries}
        for repetition in range(args.repeat):
            order = list(binaries) if repetition % 2 == 0 else list(reversed(binaries))
            for label in order:
                reports[label].append(execute(binaries[label], puzzle, options[label]))
        row["runs"] = {label: summarize(runs, preflight, fold) for label, runs in reports.items()}
        if args.finish_folds:
            finishing = reports["finishing"][0]
            physical = finishing["physical_validation"]
            assert physical["rnafold_attempts"] <= 16, puzzle.name
            if physical.get("finishing_folds_reallocated") == args.finish_folds:
                assert finishing["validation_history"] == reports["current"][0]["validation_history"], puzzle.name
        if args.gap_folds or args.motif_folds:
            physical = reports["rnalib"][0]["physical_validation"]
            gap = physical.get("rnalib_gap_search", {})
            motif = physical.get("rnalib_motif_check", {})
            assert gap.get("unconstrained_folds", 0) <= args.gap_folds, puzzle.name
            assert gap.get("cli_audit_folds", 0) <= 1, puzzle.name
            assert motif.get("constrained_folds", 0) <= args.motif_folds, puzzle.name
            assert physical["rnafold_attempts"] <= 16 + gap.get("cli_audit_folds", 0), puzzle.name
            if reports["current"][0]["complete_solution"]:
                assert reports["rnalib"][0]["complete_solution"], puzzle.name
        if args.baseline:
            a, b = [reports[label][0] for label in ("baseline", "current")]
            row["decisions_identical"] = (a["candidate"], a["status"], a["validation_history"]) == (
                b["candidate"], b["status"], b["validation_history"]
            )
            if a["complete_solution"]:
                assert b["complete_solution"], puzzle.name
                if args.finish_folds:
                    assert reports["finishing"][0]["complete_solution"], puzzle.name
    with args.output.open("x") as output:
        json.dump(result, output, ensure_ascii=False, indent=2)
        output.write("\n")


if __name__ == "__main__":
    main()
