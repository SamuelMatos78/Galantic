"""Produce reproducible local evidence without modifying the legacy reports."""
import json
import argparse
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--output", type=Path, default=ROOT / "local-data/results")
args = parser.parse_args()
RESULTS = args.output.resolve()
RESULTS.mkdir(parents=True, exist_ok=True)
DATA = RESULTS / "benchmark-libraries"
DATA.mkdir(exist_ok=True)


def execute(binary, args, report, codes=(0,)):
    output = RESULTS / report
    p = subprocess.run([str(ROOT / "build" / binary), *map(str, args), "--out", str(output)],
                       cwd=ROOT, capture_output=True, text=True, env=os.environ, timeout=120)
    if p.returncode not in codes:
        raise RuntimeError((p.returncode, p.stdout, p.stderr))
    return json.loads(output.read_text())


library = DATA / "galantic.glb"
budgets = []
for budget in (16, 128, 512):
    path = library if budget == 16 else DATA / f"galantic-{budget}MiB.glb"
    r = execute("galantic-library", ["build", "--max-size", f"{budget}MiB", "--output", path],
                f"library-{budget}MiB.json")
    subprocess.run([str(ROOT / "build/galantic-library"), "verify", str(path)],
                   check=True, capture_output=True, text=True)
    budgets.append({"budget_mib": budget, "bytes": r["persisted_bytes"], "templates": r["templates"],
                    "peak_rss_bytes": r["peak_rss_bytes"], "generation_ms": r["generation_ms"]})

old = execute("eterna-solve", [ROOT / "local-data/puzzles/puzzle-11098074.json"], "legacy-11098074.json")
real = execute("galantic-solve", [ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", library],
               "real-11098074.json")
real_pairs = execute("galantic-solve", [ROOT / "local-data/puzzles/puzzle-11098075.json", "--library", library],
                     "real-11098075.json")
assert real["complete_solution"] and real_pairs["complete_solution"]
synthetic = []
for case, extra in [("hairpin", []), ("internal", []), ("bulge", []), ("multiloop", ["--cache-size", "4KiB"]),
                    ("repair", ["--candidate-limit", "1", "--max-evals", "0"])]:
    r = execute("galantic-solve", [ROOT / f"fixtures/components_{case}.json", "--library", library, *extra],
                f"synthetic-{case}.json")
    ph = r["physical_validation"]
    synthetic.append({"fixture": case, "sequence": r["candidate"], "target": r["target"],
                      "status": r["status"], "folds": ph["rnafold_attempts"],
                      "component_evals": ph["component_rnaeval_calls"],
                      "repairs": r["repairs_in_selected_candidate"],
                      "mfe_kcal_mol": ph["mfe_kcal_mol"], "total_ms": r["timings"]["total_ms"]})
small = DATA / "minimal.glb"
tiny = execute("galantic-library", ["build", "--max-size", "144", "--output", small], "library-144bytes.json")
gap = execute("galantic-solve", [ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", small, "--no-fold"],
              "coverage-gap.json", codes=(0, 1))
expanded_path = DATA / "expanded.glb"
expanded = execute("galantic-library", ["update", "--max-size", "16MiB", "--input", small,
                                        "--output", expanded_path], "library-updated.json")
# Keep both artifacts so the coverage gap and its repair can be reproduced.
subprocess.run([str(ROOT / "build/galantic-library"), "verify", str(expanded_path)], check=True, capture_output=True)
summary = {
    "engine": real["physical_validation"]["engine"],
    "budget_runs": budgets,
    "coverage_expansion": {"bytes_before": tiny["persisted_bytes"], "templates_before": tiny["templates"],
                           "small_library_solve_status": gap["status"], "bytes_after": expanded["persisted_bytes"],
                           "templates_after": expanded["templates"]},
    "legacy": {"candidate": old["candidate"], "unsupported_constraints": old["unsupported_constraint_count"],
               "folds": old["physical_validation"]["calls_to_folding_engine"], "total_ms": old["elapsed_ms"]},
    "structural": {"candidate": real["candidate"], "constraints": real["constraints"],
                   "status": real["status"], "unsupported_features": real["unsupported_features"],
                   "folds": real["physical_validation"]["rnafold_attempts"],
                   "component_evals": real["physical_validation"]["component_rnaeval_calls"],
                   "total_ms": real["timings"]["total_ms"]},
    "structural_pair_constraints": {
        "puzzle_id": real_pairs["puzzle_id"], "candidate": real_pairs["candidate"],
        "target_pair_constraints": real_pairs["target_pair_constraints"],
        "constraints": real_pairs["constraints"], "unsupported_features": real_pairs["unsupported_features"],
        "status": real_pairs["status"], "folds": real_pairs["physical_validation"]["rnafold_attempts"],
        "component_evals": real_pairs["physical_validation"]["component_rnaeval_calls"],
        "repairs": real_pairs["repairs_in_selected_candidate"], "total_ms": real_pairs["timings"]["total_ms"],
    },
    "synthetic_runs": synthetic,
    "timing_scope": "one local run per case; not statistical performance claims; component evaluations and folding calls reported separately",
}
(RESULTS / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
print(json.dumps(summary, indent=2))
