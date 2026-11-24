import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PYTHON = sys.executable
sys.path.insert(0, str(ROOT / "tools"))
from puzzle_preflight import inspect

cases = {
    "puzzle-5701158.json": (197, True, set(), {"SHAPE", "GC"}),
    "puzzle-5823971.json": (400, True, set(), {"SHAPE"}),
    "puzzle-11098074.json": (15, True, set(), {"U", "G", "C"}),
    "puzzle-11098075.json": (19, True, set(), {"AU", "GU", "GC", "SHAPE"}),
    "puzzle-11098076.json": (48, True, set(), {"SHAPE"}),
    "puzzle-5512076.json": (68, True, set(), {"SHAPE"}),
    "puzzle-13570997.json": (1317, False,
                             {"SCRIPT", "requested_folder_not_implemented"},
                             {"CONSECUTIVE_U", "CONSECUTIVE_A", "CONSECUTIVE_G"}),
    "puzzle-13567801.json": (5193, False,
                             {"SCRIPT", "solver_length_limit", "requested_folder_not_implemented"},
                             {"CONSECUTIVE_U", "CONSECUTIVE_A", "CONSECUTIVE_G"}),
}

for filename, (length, allowed, expected_unsupported, expected_supported) in cases.items():
    puzzle_path = ROOT / "local-data/puzzles" / filename
    if not puzzle_path.is_file():
        print(f"SKIP downloaded Eterna puzzle (not distributed): {filename}")
        continue
    result = subprocess.run(
        [PYTHON, "tools/puzzle_preflight.py", str(puzzle_path)], cwd=ROOT,
        capture_output=True, text=True, check=True,
    )
    row = json.loads(result.stdout)
    assert row["target_length"] == length, (filename, row["target_length"])
    assert row["truncated"] is False
    assert row["balanced_dot_bracket"]
    assert row["physical_evaluation_allowed"] is allowed, (filename, row["unsupported_features"])
    assert expected_unsupported <= set(row["unsupported_features"]), (filename, row["unsupported_features"])
    assert expected_supported <= {item["name"] for item in row["constraints"]
                                  if item["status"] == "SUPPORTED"}, (filename, row["constraints"])
    if filename in {"puzzle-11098074.json", "puzzle-11098075.json", "puzzle-11098076.json"}:
        assert row["tutorial_rscript_ui_only"] and row["rscript_commands"]
    if filename == "puzzle-5512076.json":
        assert row["editor_shift_limit"] == 5
    if filename.startswith("puzzle-135"):
        assert row["soft_constraints_present"]
        assert {c["name"]: c["maximum_allowed_run"] for c in row["constraints"]
                if "maximum_allowed_run" in c} == {
                    "CONSECUTIVE_U": 3, "CONSECUTIVE_A": 4, "CONSECUTIVE_G": 5
                }
        assert [c["value"] for c in row["constraints"]
                if c["name"] == "SCRIPT" and c["status"] == "UNSUPPORTED"] == ["10863429", "10134061"]

row = inspect(ROOT / "fixtures/consecutive_soft_ui.json")
assert row["physical_evaluation_allowed"] and row["soft_constraints_present"]
assert row["tutorial_rscript_ui_only"]
assert next(c for c in row["constraints"] if c["name"] == "CONSECUTIVE_A")["status"] == "SUPPORTED"

row = inspect(ROOT / "fixtures/unsupported_soft_object.json")
assert row["soft_constraints_present"] and not row["physical_evaluation_allowed"]
assert "constraint:A" in row["unsupported_features"]

bad_script = ROOT / "build/preflight-unknown-rscript.json"
bad_script.write_text(json.dumps({"secstruct": "....", "rscript": "ChangeSequence AAAA;"}))
try:
    result = subprocess.run([PYTHON, "tools/puzzle_preflight.py", str(bad_script)], cwd=ROOT,
                            capture_output=True, text=True, check=True)
    assert "rscript" in json.loads(result.stdout)["unsupported_features"]
finally:
    bad_script.unlink(missing_ok=True)

with tempfile.TemporaryDirectory() as folder:
    path = Path(folder) / "malformed.json"
    for content in (
        {"constraints": "SHAPE,,0"},
        {"constraints": "GC,   "},
        {"constraints": "SOFT,5"},
        {"constraints": [{"name": "A", "args": True}]},
        {"constraints": [{"name": "SHAPE", "args": [False]}]},
        {"rscript": "HideArrow-invalid"},
    ):
        path.write_text(json.dumps({"secstruct": "....", **content}))
        assert not inspect(path)["physical_evaluation_allowed"], content
    path.write_text(json.dumps({"secstruct": "....", "constraints": ""}))
    assert inspect(path)["physical_evaluation_allowed"]
    path.write_text(json.dumps({"secstruct": "....", "constraints": [
        {"name": "CONSECUTIVE_C", "args": [3]}, {"name": "CONSECUTIVE_A", "args": [False]}
    ]}))
    first, second = inspect(path)["constraints"]
    assert first["operator"] == "<" and first["maximum_allowed_run"] == 2
    assert second["status"] == "UNSUPPORTED" and "maximum_allowed_run" not in second

print("PASS: downloaded puzzle semantics (soft, consecutive, shift metadata and UI scripts),")
print("      full-length target preflight, and conservative SCRIPT/size blocking")
