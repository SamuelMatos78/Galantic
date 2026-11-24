"""Exercise free-fold acceptance and a bounded RNAlib impossibility certificate."""

import json
import os
import re
import subprocess
import tempfile
from pathlib import Path

from benchmark_downloaded import LIBRARY, ROOT, audit, inspect


SOLVER = ROOT / "build/galantic-solve-vrna"


def run(puzzle, *options, expected=1, env=None):
    cmd = [SOLVER, puzzle, "--library", LIBRARY, "--candidate-limit", "8",
           "--max-evals", "16", *options]
    result = subprocess.run(cmd, text=True, capture_output=True, timeout=90, env=env)
    assert result.returncode == expected, (result.returncode, result.stderr)
    report = json.loads(result.stdout)
    return report, report["physical_validation"]


def test_search(directory):
    puzzle = ROOT / "fixtures/finishing_bulge.json"
    _, control = run(puzzle, "--max-folds", "1")
    assert control["pairwise_f1"] < 1.0
    args = ("--max-folds", "1", "--gap-folds", "128")
    report, physics = run(puzzle, *args, expected=0)
    search = physics["rnalib_gap_search"]
    assert search["selected"] and search["cli_audit_folds"] == 1
    assert 1 < search["unconstrained_folds"] <= search["unconstrained_fold_budget"]
    assert search["unconstrained_folds"] == search["target_energy_evaluations"]
    assert search["starting_gap_kcal_mol"] > search["lowest_gap_kcal_mol"] == 0
    assert report["validation_history"][-1]["phase"] == "RNALIB_GAP_SEARCH_VALIDATION"
    assert report["validation_history"][-1]["native_structure_matches"]
    auditor = os.environ.get("RNAFOLD_BIN", "RNAfold")
    audit(report, inspect(puzzle), auditor)
    seed = directory / "seed.txt"
    seed.write_text(report["candidate"] + "\n")
    resumed, evaluation = run(puzzle, "--max-folds", "0", "--gap-folds", "1",
                              "--gap-start", seed, expected=0)
    assert resumed["candidate"] == report["candidate"]
    assert evaluation["rnalib_gap_search"]["start"] == "SEQUENCE_FILE"
    seed.write_text("A" * len(report["candidate"]) + "\n")
    rejected = subprocess.run([SOLVER, puzzle, "--library", LIBRARY, "--gap-folds", "1",
                               "--gap-start", seed], capture_output=True, text=True, timeout=10)
    assert rejected.returncode == 2 and "gap-start" in rejected.stderr

    # A folding executable that never returns the target cannot turn the
    # native result into an accepted solution.
    mock = directory / "always-open"
    mock.write_text("#!/usr/bin/env python3\n"
                    "import sys\n"
                    "if '--version' in sys.argv:\n"
                    "    print('test auditor')\n"
                    "else:\n"
                    "    seq = input()\n"
                    "    print(seq, '.' * len(seq) + ' (0.00)', sep='\\n')\n")
    mock.chmod(0o700)
    report, physics = run(puzzle, *args, env=dict(os.environ, RNAFOLD_BIN=str(mock)))
    assert not report["complete_solution"]
    assert physics["rnalib_gap_search"]["cli_audit_folds"] == 1
    assert not report["validation_history"][-1]["native_structure_matches"]


def test_certificate(directory):
    motif_puzzle = directory / "motif.json"
    motif_puzzle.write_text(json.dumps({
        "objective": [{"type": "single", "secstruct": "(..(....))"}],
        "constraints": "SHAPE,0",
    }))
    _, short = run(motif_puzzle, "--max-folds", "0", "--motif-folds", "147455")
    assert short["rnalib_motif_check"]["status"] == "NO_CERTIFICATE_FOUND"
    report, physics = run(motif_puzzle, "--max-folds", "0", "--motif-folds", "147456",
                          "--gap-folds", "10")
    proof = physics["rnalib_motif_check"]
    assert report["status"] == "INFEASIBLE_PROVEN_BY_RNALIB_MOTIF"
    assert proof["status"] == "UNSAT_RNALIB_DEFAULTS"
    assert (proof["left_1based"], proof["right_1based"]) == (1, 10)
    assert proof["assignments"] == proof["constrained_folds"] == 6**2 * 4**6
    assert proof["minimum_certified_gap_kcal_mol"] >= 0.40
    assert not report["complete_solution"] and not physics["rnafold_attempts"]
    assert not physics["rnalib_gap_search"]["unconstrained_folds"]
    evaluator = os.environ.get("RNAEVAL_BIN", "RNAeval")
    seq = proof["minimum_gap_witness_sequence"]
    energy = []
    for shape in (proof["target"], proof["minimum_gap_witness_structure"]):
        result = subprocess.run([evaluator, "--temp=37", "--dangles=2"],
                                input=f"{seq}\n{shape}\n", capture_output=True,
                                check=True, text=True, timeout=10)
        match = re.search(r"\(\s*(-?\d+\.\d+)\)\s*$", result.stdout)
        assert match, result.stdout
        energy.append(float(match[1]))
    assert round(energy[0] - energy[1], 2) == proof["minimum_certified_gap_kcal_mol"]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="galantic-vrna-") as work:
        test_search(Path(work))
        test_certificate(Path(work))
    print("RNAlib search and bounded certificate passed")
