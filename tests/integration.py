"""Process-level contract tests; no network or third-party Python packages."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[1]
FACTORY = ROOT / "build/galantic-library"
SOLVER = ROOT / "build/galantic-solve"
ENV = os.environ.copy()

required_puzzles = ("puzzle-11098074.json", "puzzle-11098075.json", "puzzle-11098076.json",
                    "puzzle-5512076.json", "puzzle-5701158.json")
if not all((ROOT / "local-data/puzzles" / name).is_file() for name in required_puzzles):
    print("SKIP downloaded Eterna puzzle integration: local-data/puzzles is not present")
    raise SystemExit(0)


def run(args, codes=(0,), env=None):
    p = subprocess.run([str(a) for a in args], cwd=ROOT, env=env or ENV,
                       capture_output=True, text=True, timeout=60)
    assert p.returncode in codes, (args, p.returncode, p.stdout, p.stderr)
    return p


def load(args, codes=(0,), env=None):
    return json.loads(run(args, codes, env).stdout)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def target_pairs(structure, sequence):
    """Independent reference: iterate the dot-bracket, never component metadata."""
    counts = dict(AU=0, GU=0, GC=0)
    kinds = {frozenset("AU"): "AU", frozenset("GU"): "GU", frozenset("GC"): "GC"}
    stack = []
    for right, symbol in enumerate(structure):
        if symbol == "(":
            stack.append(right)
        elif symbol == ")":
            left = stack.pop()
            counts[kinds[frozenset((sequence[left], sequence[right]))]] += 1
    assert not stack
    return counts


def checked_pair_report(report):
    counts = target_pairs(report["target"], report["candidate"])
    for kind, count in counts.items():
        entry = report["target_pair_constraints"][kind]
        assert entry["observed"] == count and entry["min"] <= count <= entry["max"]
        assert entry["status"] == "SATISFIED"
    assert sum(counts.values()) == report["target_pair_total"]
    return counts


with tempfile.TemporaryDirectory(prefix="galantic-test-") as tmp:
    tmp = Path(tmp)
    libraries = []
    for size in (16, 128, 512):
        lib = tmp / f"{size}.glb"
        r = load([FACTORY, "build", "--max-size", f"{size}MiB", "--output", lib])
        assert lib.stat().st_size == r["persisted_bytes"] <= size * 1024**2
        assert r["templates"] == 306
        assert r["components_generated"] == r["components_retained"] + r["components_discarded"]
        assert load([FACTORY, "verify", lib])["templates"] == r["templates"]
        libraries.append(lib)
    lib = libraries[0]
    small = tmp / "small.glb"
    r = load([FACTORY, "build", "--max-size", "144", "--output", small])
    assert r["templates"] == 1 and small.stat().st_size == 144
    before = digest(small)
    run([FACTORY, "build", "--max-size", "127", "--output", small], codes=(2,))
    assert digest(small) == before
    r = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", small, "--no-fold", "--glb-mode", "legacy"], codes=(1,))
    assert r["status"] == "LIBRARY_COVERAGE_GAP"
    recovered = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", small, "--no-fold"])
    assert recovered["candidate"] and recovered["instrumentation"]["fallback_successes"] == 1
    assert recovered["instrumentation"]["fallback_candidates"] > 1
    r = load([FACTORY, "update", "--max-size", "16MiB", "--output", small])
    assert r["templates"] == 306 and r["previous_templates_retained"] == 1
    # Memory cap includes runtime virtual address space, not only record buffers.
    r = load([FACTORY, "build", "--max-size", "128MiB", "--memory-budget", "64MiB",
              "--time-budget", "1", "--max-components", "7", "--output", tmp / "limited.glb"])
    assert r["templates"] == 7 and r["peak_rss_bytes"] <= 64 * 1024**2
    run([FACTORY, "build", "--max-size", "512MiB", "--memory-budget", "1", "--output", small], codes=(2,))
    # Semantic validation is independent of CRC validity.
    original = lib.read_bytes()
    for kind in ("payload", "version", "index", "truncated", "trailing"):
        b = bytearray(original)
        if kind == "payload":
            b[-1] ^= 1
        elif kind == "version":
            b[8] = 99
        elif kind == "index":
            b[52] = 1  # root bucket must remain empty
        elif kind == "truncated":
            b = b[:-1]
        else:
            b += b"x"
        if kind in ("version", "index"):
            b[112:116] = b"\0" * 4
            b[112:116] = struct.pack("<I", zlib.crc32(b))
        bad = tmp / f"{kind}.glb"
        bad.write_bytes(b)
        run([FACTORY, "verify", bad], codes=(2,))
    # Reconstructed descriptors must round-trip byte for byte.
    copy = tmp / "copy.glb"
    load([FACTORY, "update", "--input", lib, "--output", copy, "--max-size", "16MiB"])
    assert digest(copy) == digest(lib)
    before = digest(lib)
    basic = load([SOLVER, ROOT / "fixtures/synthetic_basic.json", "--library", lib, "--no-fold"])
    seq = basic["candidate"]
    assert seq[0] == "G" and seq[-1] == "C"
    assert sum(a != b for a, b in zip(seq, "GAAAAAAC")) <= 3
    assert all(c["status"] == "SATISFIED" for c in basic["constraints"])
    unsat = load([SOLVER, ROOT / "fixtures/components_capacity_unsat.json", "--library", lib], codes=(1,))
    assert unsat["status"] == "INFEASIBLE_PROVEN_BY_PROPAGATION"
    assert unsat["physical_validation"]["rnafold_attempts"] == 0
    unknown = load([SOLVER, ROOT / "fixtures/components_unknown.json", "--library", lib, "--no-fold"])
    assert unknown["constraints"][0]["status"] == "UNSUPPORTED" and not unknown["complete_solution"]
    domain_path = tmp / "domain.json"
    domain_path.write_text(json.dumps({"secstruct": ".....", "constraints": "A,2,U,2",
                                      "domains": ["AU", "AU", "AU", "GC", "GC"]}))
    impossible = load([SOLVER, domain_path, "--library", lib], codes=(1,))
    assert impossible["status"] == "INFEASIBLE_PROVEN_BY_PROPAGATION"
    assert impossible["instrumentation"]["residual_rejections"] > 0
    # Solver copied alone into a directory with no factory executable.
    isolated = tmp / "isolated-solve"
    shutil.copy2(SOLVER, isolated)
    independent = load([isolated, ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", lib, "--no-fold"])
    assert independent["candidate"] and digest(lib) == before
    if not shutil.which(ENV.get("RNAFOLD_BIN", "RNAfold")):
        raise AssertionError("RNAfold is required for the physical acceptance tests")
    real = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098074.json", "--library", lib])
    seq = real["candidate"]
    assert all(seq.count(b) >= 4 for b in "UGC")
    assert real["physical_validation"]["exact_match"]
    assert all(c["status"] == "SATISFIED" for c in real["constraints"])
    assert real["unsupported_features"] == [] and real["complete_solution"]
    assert real["tutorial_rscript_ui_only"]
    assert checked_pair_report(real) == dict(AU=0, GU=0, GC=0)
    # Real regression: all pair constraints are enforced in assembly, with locks.
    real_pairs_raw = json.loads((ROOT / "local-data/puzzles/puzzle-11098075.json").read_text())
    real_pairs = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098075.json", "--library", lib, "--ensemble"])
    counts = checked_pair_report(real_pairs)
    assert counts["AU"] >= 1 and counts["GU"] >= 1 and counts["GC"] <= 5
    assert real_pairs["physical_validation"]["exact_match"]
    assert real_pairs["physical_validation"]["rnafold_attempts"] == 1
    assert real_pairs["physical_validation"]["ensemble"]["status"] == "AVAILABLE"
    assert real_pairs["physical_validation"]["ensemble"]["target_pair_count"] == 7
    assert real_pairs["repairs_in_selected_candidate"] == 0
    assert next(c for c in real_pairs["constraints"] if c["name"] == "SHAPE")["status"] == "SATISFIED"
    assert real_pairs["unsupported_features"] == [] and real_pairs["complete_solution"]
    assert real_pairs["tutorial_rscript_ui_only"]
    assert real_pairs["puzzle_type"] == "Progression" and real_pairs["objective_type"] == "single"
    for i, lock in enumerate(real_pairs_raw["locks"]):
        if lock == "x":
            assert real_pairs["candidate"][i] == real_pairs_raw["beginseq"][i]
    # Same result is admissible before any folding process can be called.
    constructed = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098075.json", "--library", lib, "--no-fold"])
    checked_pair_report(constructed)
    assert constructed["physical_validation"]["rnafold_attempts"] == 0
    assert next(c for c in constructed["constraints"] if c["name"] == "SHAPE")["status"] == "PENDING_PHYSICAL"
    # Progression UIs with a purely visual/editor script remain eligible for
    # the local folding check; the script is still surfaced as metadata.
    nested = load([SOLVER, ROOT / "local-data/puzzles/puzzle-11098076.json", "--library", lib, "--no-fold"])
    assert nested["candidate"] and nested["unsupported_features"] == []
    assert nested["tutorial_rscript_ui_only"] and not nested["complete_solution"]
    shifted = load([SOLVER, ROOT / "local-data/puzzles/puzzle-5512076.json", "--library", lib, "--no-fold"])
    assert shifted["candidate"] and shifted["unsupported_features"] == []
    assert shifted["editor_shift_limit"] == 5 and not shifted["complete_solution"]
    # Hard puzzle regression: construction must reach the root under GC<=6.
    hard = load([SOLVER, ROOT / "local-data/puzzles/puzzle-5701158.json", "--library", ROOT / "data/galantic.glb",
                 "--candidate-limit", "32", "--no-fold"])
    assert hard["components_identified"] == 29
    assert hard["components_effectively_assembled"] == 29
    assert hard["candidate"] and len(hard["candidate"]) == 197
    assert hard["physical_validation"]["rnafold_attempts"] == 0
    gc = next(c for c in hard["constraints"] if c["name"] == "GC")
    assert gc["status"] == "SATISFIED" and gc["observed"] <= 6
    # A populated compatible bucket can still exhaust every greedy policy.
    gap = ROOT / "fixtures/local_csp_coupled.json"
    greedy = load([SOLVER, gap, "--library", lib, "--glb-mode", "legacy", "--no-fold"], codes=(1,))
    assert greedy["status"] == "BOUNDED_CONSTRUCTION_EXHAUSTED"
    assert greedy["instrumentation"]["coverage_gaps"] == 0
    manual_gap = load([SOLVER, gap, "--library", lib, "--glb-mode", "fallback", "--no-fold"])
    assert manual_gap["instrumentation"]["fallback_successes"] > 0
    assert all(c["status"] == "SATISFIED" for c in manual_gap["constraints"])
    checked_pair_report(manual_gap)
    # Six native Eterna names, with simultaneous inclusive min/max bounds.
    pair_path = tmp / "pair-quotas.json"
    pair_path.write_text(json.dumps({"secstruct": "((((...))))", "constraints": [
        {"name": name, "args": [limit], "hard": True}
        for name, limit in [("AU", 1), ("AUMAX", 2), ("GU", 1), ("GUMAX", 2), ("GCMIN", 1), ("GC", 2)]
    ]}))
    bounded = load([SOLVER, pair_path, "--library", lib, "--no-fold"])
    checked_pair_report(bounded)
    assert all(c["status"] == "SATISFIED" for c in bounded["constraints"])
    assert [c["operator"] for c in bounded["constraints"]] == [">=", "<=", ">=", "<=", ">=", "<="]
    for fixture in [
        {"secstruct": ".....", "constraints": "AU,1"},
        {"secstruct": "(...)", "beginseq": "GAAAC", "locks": "xooox", "constraints": "GC,0"},
        {"secstruct": "(...)", "beginseq": "GAAAC", "constraints": "GU,1,MUTATION,0"},
        {"secstruct": "(...)(...)(...)", "constraints": "AU,2,GU,1", "domains":
         ["AG", "A", "A", "A", "U", "AG", "A", "A", "A", "U", "G", "A", "A", "A", "C"]},
    ]:
        pair_path.write_text(json.dumps(fixture))
        impossible_pair = load([SOLVER, pair_path, "--library", lib], codes=(1,))
        assert impossible_pair["status"] == "INFEASIBLE_PROVEN_BY_PROPAGATION"
        assert impossible_pair["physical_validation"]["rnafold_attempts"] == 0
    nested_pairs = load([SOLVER, ROOT / "fixtures/pair_quotas_nested.json", "--library", lib, "--no-fold"])
    assert sum(checked_pair_report(nested_pairs).values()) == 4
    assert all(c["status"] == "SATISFIED" for c in nested_pairs["constraints"])
    for case in ("hairpin", "internal", "bulge", "multiloop"):
        report = load([SOLVER, ROOT / f"fixtures/components_{case}.json", "--library", lib,
                       "--cache-size", "4KiB"])
        assert report["status"] == "SOLUTION_VIENNARNA_LOCAL", report
        assert report["complete_solution"]
        assert report["physical_validation"]["exact_match"]
        assert all(c["status"] == "SATISFIED" for c in report["constraints"])
        ph = report["physical_validation"]
        if ph["local_energy_available"]:
            assert ph["component_rnaeval_calls"] <= 128
            assert ph["target_energy_decomposition"]["status"] == "EXACT_LOCAL_DECOMPOSITION_SUM_CHECKED"
            assert abs(ph["target_minus_mfe_kcal_mol"]) < 0.02
        if case == "multiloop":
            assert report["instrumentation"]["cache_hits"] > 0
    repaired = load([SOLVER, ROOT / "fixtures/components_repair.json", "--library", lib,
                     "--candidate-limit", "1", "--max-evals", "0"])
    assert repaired["complete_solution"] and repaired["repairs_in_selected_candidate"] > 0
    assert repaired["physical_validation"]["rnafold_attempts"] >= 2
    assert repaired["repair_trace"][0]["conflict_positions"]
    if shutil.which(ENV.get("RNAEVAL_BIN", "RNAeval")):
        finishing = [SOLVER, ROOT / "fixtures/finishing_bulge.json", "--library", lib,
                     "--candidate-limit", "8", "--max-evals", "16"]
        unfinished = load([*finishing, "--max-folds", "16"], codes=(1,))
        assert unfinished["physical_validation"]["missing_pairs"] == 1
        finish_args = [*finishing, "--max-folds", "12", "--finish-folds", "4"]
        finished = load([*finish_args, "--finish-evals", "64"])
        ph = finished["physical_validation"]
        assert finished["complete_solution"] and ph["finishing_fold_calls"] > 0
        assert ph["rnafold_attempts"] <= 16 and 0 < ph["finishing_rnaeval_calls"] <= 64
        assert finished["validation_history"][-1]["phase"] == "FIXED_RIVAL_ENERGY_RANK"
        oracle = subprocess.run([ENV.get("RNAFOLD_BIN", "RNAfold"), "--noPS", "--dangles=2", "--temp=37"],
                                input=finished["candidate"] + "\n", text=True, capture_output=True,
                                timeout=30, check=True)
        assert oracle.stdout.splitlines()[1].split()[0] == finished["target"]
        dry_finish = load([*finish_args, "--finish-evals", "1"], codes=(1,))
        assert dry_finish["physical_validation"]["finishing_fold_calls"] == 0
        assert dry_finish["physical_validation"]["finishing_rnaeval_calls"] == 0
        assert dry_finish["physical_validation"]["finishing_folds_reallocated"] == 4
        assert dry_finish["validation_history"] == unfinished["validation_history"]
        distant = [SOLVER, ROOT / "local-data/puzzles/puzzle-5512076.json", "--library", lib,
                   "--candidate-limit", "8", "--max-evals", "16"]
        control = load([*distant, "--max-folds", "10"], codes=(1,))
        deferred = load([*distant, "--max-folds", "6", "--finish-folds", "4",
                         "--finish-evals", "64"], codes=(1,))
        assert deferred["physical_validation"]["finishing_folds_reallocated"] == 4
        assert deferred["physical_validation"]["finishing_rnaeval_calls"] == 0
        assert deferred["validation_history"] == control["validation_history"]
    # A deterministic engine double checks the search contract: the first
    # template-free construction is physically rejected; a later one can win.
    empty = tmp / "empty.glb"
    load([FACTORY, "build", "--max-size", "128", "--output", empty])
    manual = tmp / "manual.json"
    manual.write_text(json.dumps({"secstruct": "...."}))
    malformed = tmp / "malformed.json"
    for content in (
        {"constraints": "SHAPE,,0"},
        {"constraints": "GC,   "},
        {"constraints": "SOFT,5"},
        {"constraints": [{"name": "A", "args": True}]},
        {"constraints": [{"name": "SHAPE", "args": [False]}]},
        {"rscript": "HideArrow-invalid"},
    ):
        malformed.write_text(json.dumps({"secstruct": "....", **content}))
        rejected = load([SOLVER, malformed, "--library", lib, "--max-evals", "0"], codes=(1,))
        assert rejected["unsupported_features"] and not rejected["complete_solution"], content
    selective = tmp / "selective-fold"
    selective.write_text('#!/usr/bin/env python3\nimport sys\n'
                         'if "--version" in sys.argv:\n print("contract-test-engine"); sys.exit()\n'
                         'seq=sys.stdin.readline().strip()\n'
                         'print(seq)\nprint(("(..)" if seq=="AAAA" else "....")+" (0.00)")\n')
    selective.chmod(0o755)
    multiple = load([SOLVER, manual, "--library", empty, "--candidate-limit", "8",
                     "--max-folds", "4", "--max-evals", "0"],
                    env=dict(ENV, RNAFOLD_BIN=str(selective)))
    assert multiple["complete_solution"] and multiple["physical_validation"]["rnafold_attempts"] >= 2
    assert multiple["validation_history"][0]["sequence"] == "AAAA"
    assert not multiple["validation_history"][0]["exact_match"]
    assert multiple["instrumentation"]["fallback_candidates"] > 1
    malformed_fold = tmp / "malformed-fold"
    malformed_fold.write_text(selective.read_text().replace(
        '("(..)" if seq=="AAAA" else "....")+" (0.00)"',
        '("bad output" if seq=="AAAA" else ".... (0.00)")'))
    malformed_fold.chmod(0o755)
    recovered = load([SOLVER, manual, "--library", empty, "--candidate-limit", "8",
                      "--max-folds", "4", "--max-evals", "0"],
                     env=dict(ENV, RNAFOLD_BIN=str(malformed_fold)))
    assert recovered["complete_solution"] and recovered["physical_validation"]["rnafold_attempts"] == 2
    assert recovered["validation_history"][0]["status"] == "UNAVAILABLE_FAILED_OR_TIMEOUT"
    single = load([SOLVER, manual, "--library", empty, "--candidate-limit", "1",
                   "--max-folds", "4", "--max-evals", "0"],
                  env=dict(ENV, RNAFOLD_BIN=str(selective)))
    assert single["complete_solution"] and single["repairs_in_selected_candidate"] > 0
    assert single["physical_validation"]["rnafold_attempts"] >= 2
    # Debug output is opt-in, does not change search, and never overwrites a trace.
    trace = tmp / "repair.ndjson"
    traced = load([SOLVER, ROOT / "fixtures/components_repair.json", "--library", lib,
                   "--candidate-limit", "1", "--max-evals", "0"],
                  env=dict(ENV, GALANTIC_TRACE=str(trace)))
    if trace.exists():  # A build with GL_DISABLE_TRACE has no output side effects.
        rows = [json.loads(line) for line in trace.read_text().splitlines()]
        assert [r["ordinal"] for r in rows] == list(range(1, len(rows) + 1))
        assert any(r["event"] == "component" and r["stage"] == "assembly" for r in rows)
        assert any(r["event"] == "free_fold" and r["partner_conflicts_0based"] for r in rows)
        assert any(r["stage"] == "component_repair" and r["proposals"] for r in rows)
        assert rows[-1]["stage"] == "solver" and rows[-1]["event"] == "finish"
        assert traced["candidate"] == repaired["candidate"]
        assert traced["validation_history"] == repaired["validation_history"]
        before_trace = digest(trace)
        run([SOLVER, manual, "--library", lib], codes=(2,), env=dict(ENV, GALANTIC_TRACE=str(trace)))
        assert digest(trace) == before_trace
        limited = tmp / "limit.ndjson"
        load([SOLVER, manual, "--library", lib, "--no-fold"],
             env=dict(ENV, GALANTIC_TRACE=str(limited), GALANTIC_TRACE_LIMIT="1"))
        assert [json.loads(line)["event"] for line in limited.read_text().splitlines()] == [
            "loaded", "limit_reached"
        ]
    exhausted = load([SOLVER, manual, "--library", empty, "--local-nodes", "1", "--no-fold"], codes=(1,))
    assert exhausted["status"] == "BOUNDED_CONSTRUCTION_EXHAUSTED"
    assert exhausted["instrumentation"]["local_budget_exhaustions"] > 0
    assert exhausted["physical_validation"]["rnafold_attempts"] == 0
    # Deadline and process-group cleanup. Version probing never sleeps.
    sleepy = tmp / "sleepy-fold"
    sleepy.write_text('#!/bin/sh\nif [ "$1" = "--version" ]; then echo "test-only-timeout-engine"; exit 0; fi\nexec sleep 20\n')
    sleepy.chmod(0o755)
    env = dict(ENV, RNAFOLD_BIN=str(sleepy))
    start = time.monotonic()
    timed = load([SOLVER, ROOT / "fixtures/components_hairpin.json", "--library", lib,
                  "--max-evals", "0", "--fold-timeout", "1"], codes=(1,), env=env)
    assert time.monotonic() - start < 5
    assert timed["physical_validation"]["rnafold_attempts"] == 1
    assert not timed["complete_solution"]
    assert digest(lib) == before

print("PASS: independent factory/assembler, budgets, persistence, quantitative pairs/locks/mutations, nested counts, Eterna 11098074/11098075, physical fixtures, component repair, deadline")
