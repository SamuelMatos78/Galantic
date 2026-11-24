#!/usr/bin/env python3
"""Read full Eterna puzzle records and audit scope before physical evaluation."""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path
from typing import Any

MAX_SOLVER_BASES = 2048
SUPPORTED = {
    "A", "C", "G", "U", "MAXA", "MAXC", "MAXG", "MAXU", "MUTATION", "MINMUTATION",
    "AU", "GU", "GC", "AUMAX", "GUMAX", "GCMIN",
}
UI_RSCRIPT_COMMANDS = {
    "HideArrow", "HideHighlight", "HideTextBox", "HideTextbox", "HideUI", "HideUIArrow",
    "NativeMode", "RNAChangeMode", "RNAEnableModification", "ShowArrowLocation", "ShowHighlight",
    "ShowTextBoxLocation", "ShowTextboxLocation", "ShowUI", "ShowUIArrow", "ShowUIHighlight",
    "WaitForClickUI", "WaitForTextBox", "WaitForTextbox",
}
OBJECTIVE_METADATA = {"shift_limit", "shift_locks", "custom-numbering", "annotations",
                      "structure_constrained_bases"}


def _active(value: Any) -> bool:
    return value is not None and value is not False and value != 0 and value != ""


def _parse_objective(raw: dict[str, Any]) -> tuple[str | None, str, list[str]]:
    unsupported: list[str] = []
    objective = raw.get("objective")
    if isinstance(objective, str):
        try:
            objective = json.loads(objective)
        except json.JSONDecodeError:
            return None, "", ["malformed_objective"]
    if objective is None:
        return raw.get("secstruct"), "", unsupported
    if not isinstance(objective, list) or not objective:
        return None, "", ["malformed_objective"]
    if len(objective) != 1:
        unsupported.append("multiple_objectives")
    first = objective[0]
    if not isinstance(first, dict):
        return None, "", [*unsupported, "malformed_objective"]
    kind = first.get("type", "")
    if kind != "single":
        unsupported.append(f"objective_type:{kind or 'unspecified'}")
    for key, value in first.items():
        if key in {"secstruct", "type"}:
            continue
        if key in OBJECTIVE_METADATA:
            valid = True
            if key == "shift_limit":
                valid = isinstance(value, int) and not isinstance(value, bool) and value >= 0
            elif key == "shift_locks":
                valid = isinstance(value, str)
            elif key == "custom-numbering":
                valid = isinstance(value, str)
            elif key == "annotations":
                valid = isinstance(value, list)
            elif key == "structure_constrained_bases":
                valid = isinstance(value, list) and len(value) == 0
            if not valid:
                unsupported.append(f"invalid_objective_metadata:{key}")
            continue
        else:
            unsupported.append(key)
    return first.get("secstruct"), kind, unsupported


def _constraint_support(raw: dict[str, Any], objective_type: str,
                        prior_unsupported: list[str]) -> tuple[list[dict[str, Any]], list[str], bool]:
    entries: list[dict[str, Any]] = []
    unsupported = []
    soft_constraints = False
    constraints = raw.get("constraints")
    def known_rule(name: str | None) -> bool:
        return isinstance(name, str) and (name in SUPPORTED or
               (len(name) == 13 and name.startswith("CONSECUTIVE_") and name[-1] in "AUGC"))

    def add_rule(name: str | None, value: Any, status: str) -> None:
        row = {"name": name, "value": value, "status": status}
        if status == "SUPPORTED" and isinstance(name, str) and name.startswith("CONSECUTIVE_"):
            row["operator"] = "<"
            row["maximum_allowed_run"] = int(value) - 1
        entries.append(row)

    if isinstance(constraints, str):
        fields = [part.strip() for part in constraints.split(",")] if constraints else []
        i = 0
        while i < len(fields):
            name = fields[i]
            value = fields[i + 1] if i + 1 < len(fields) else None
            if name == "SOFT":
                soft_constraints = True
                valid = value in (None, "0")
                entries.append({"name": name, "value": value,
                                "status": "METADATA" if valid else "UNSUPPORTED",
                                "scope": "PUZZLE_LEVEL_CONFIRMATION"})
                if not valid:
                    unsupported.append("soft_constraint_parameter")
                i += 2 if i + 1 < len(fields) else 1
                continue
            i += 2 if value is not None else 1
            numeric = (value is not None and len(value) <= 80 and
                       re.fullmatch(r"[+-]?[0-9]+", value) and
                       0 <= int(value) <= 536870911)
            if name == "SHAPE" and numeric and int(value) == 0 and objective_type == "single" and not prior_unsupported:
                status = "SUPPORTED"
            elif known_rule(name) and numeric:
                status = "SUPPORTED"
            elif name == "SCRIPT" and value is not None:
                status = "UNSUPPORTED"
                unsupported.append("SCRIPT")
            else:
                status = "UNSUPPORTED"
                unsupported.append(name if name == "SCRIPT" else f"constraint:{name}")
            add_rule(name, value, status)
    elif isinstance(constraints, list):
        for item in constraints:
            name = item.get("name") if isinstance(item, dict) else None
            hard_value = item.get("hard", True) if isinstance(item, dict) else None
            hard = hard_value is True
            if hard_value is False:
                soft_constraints = True
            args = item.get("args", []) if isinstance(item, dict) else []
            value = args[0] if isinstance(args, list) and len(args) == 1 else None
            numeric = type(value) is int and 0 <= value <= 536870911
            supported = hard and numeric and (known_rule(name) or
                                  (name == "SHAPE" and value == 0 and objective_type == "single" and
                                   not prior_unsupported))
            status = "SUPPORTED" if supported else "UNSUPPORTED"
            add_rule(name, value, status)
            if not supported:
                unsupported.append(f"constraint:{name}")
    elif _active(constraints):
        unsupported.append("malformed_constraints")
    return entries, unsupported, soft_constraints


def _rscript_audit(script: Any) -> tuple[bool, list[str]]:
    if not _active(script):
        return True, []
    if not isinstance(script, str):
        return False, []
    commands: list[str] = []
    for part in re.split(r"[;\n]", script):
        part = part.strip()
        if not part:
            continue
        if part.startswith("#PRE-"):
            part = part[5:].lstrip()
        elif part.startswith("#"):
            continue
        match = re.match(r"([A-Za-z_][A-Za-z_0-9]*)(?=\s|$)", part)
        if not match:
            return False, commands
        command = match.group(1)
        commands.append(command)
        if command not in UI_RSCRIPT_COMMANDS:
            return False, commands
    return True, commands


def _structure_audit(target: str) -> dict[str, Any]:
    stack: list[int] = []
    pairs = 0
    valid = True
    for index, symbol in enumerate(target):
        if symbol == "(":
            stack.append(index)
        elif symbol == ")":
            if not stack:
                valid = False
                break
            stack.pop()
            pairs += 1
        elif symbol != ".":
            valid = False
            break
    valid &= not stack
    return {"target_length": len(target), "target_pairs": pairs,
            "balanced_dot_bracket": valid, "truncated": False}


def inspect(path: Path) -> dict[str, Any]:
    root = json.loads(path.read_text(encoding="utf-8"))
    raw = root
    if isinstance(root.get("data"), dict) and isinstance(root["data"].get("puzzle"), dict):
        raw = root["data"]["puzzle"]
    target, objective_type, unsupported = _parse_objective(raw)
    if not isinstance(target, str):
        target = ""
        unsupported.append("missing_target")
    constraints, constraint_unsupported, soft_constraints = _constraint_support(raw, objective_type, unsupported)
    unsupported.extend(constraint_unsupported)
    for key in ("usetails", "check_hairpin", "barcode_start", "barcode_length", "events",
                "oligo", "anti_secstruct", "experimental", "boosters", "temperature", "salt", "parameters"):
        if _active(raw.get(key)):
            unsupported.append(key)
    rscript_ui_only, rscript_commands = _rscript_audit(raw.get("rscript"))
    if _active(raw.get("rscript")) and not rscript_ui_only:
        unsupported.append("rscript")
    raw_structure_constraints = raw.get("structure_constrained_bases")
    if raw_structure_constraints not in (None, []):
        unsupported.append("structure_constrained_bases")
    if raw.get("rna_type") and raw["rna_type"] != "single":
        unsupported.append("rna_type")
    folder = raw.get("folder") or "unspecified"
    if folder not in {"unspecified", "Vienna", "Vienna2", "RNAfold"}:
        unsupported.append("requested_folder_not_implemented")
    if target and len(target) > MAX_SOLVER_BASES:
        unsupported.append("solver_length_limit")
    structure = _structure_audit(target)
    if not structure["balanced_dot_bracket"]:
        unsupported.append("invalid_dot_bracket")
    unsupported = sorted(set(unsupported))
    physical_allowed = not unsupported and bool(target)
    objective_rows = raw.get("objective")
    if isinstance(objective_rows, str):
        try:
            objective_rows = json.loads(objective_rows)
        except json.JSONDecodeError:
            objective_rows = []
    shift_limit = next((item.get("shift_limit") for item in (objective_rows or [])
                        if isinstance(item, dict) and "shift_limit" in item), None)
    return {
        "format": "galantic-puzzle-preflight-v1",
        "source": str(path),
        "puzzle_id": str(raw.get("id", raw.get("uid", "unknown"))),
        "puzzle_type": raw.get("type"),
        "solver_limit_bases": MAX_SOLVER_BASES,
        **structure,
        "objective_type": objective_type,
        "folder_requested": folder,
        "constraints": constraints,
        "soft_constraints_present": soft_constraints,
        "tutorial_rscript_ui_only": rscript_ui_only and bool(rscript_commands),
        "rscript_commands": rscript_commands,
        "editor_shift_limit": shift_limit,
        "unsupported_features": unsupported,
        "physical_evaluation_allowed": physical_allowed,
        "status": "PREFLIGHT_OK" if physical_allowed else "PREFLIGHT_ONLY_UNSUPPORTED_OR_OVERSIZE",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("puzzles", nargs="+", type=Path)
    args = parser.parse_args()
    results = []
    for path in args.puzzles:
        try:
            results.append(inspect(path))
        except (OSError, json.JSONDecodeError) as exc:
            results.append({"source": str(path), "status": "PREFLIGHT_INVALID", "error": str(exc)})
    print(json.dumps(results if len(results) != 1 else results[0], indent=2))
    return 0 if all(row.get("status") != "PREFLIGHT_INVALID" for row in results) else 2


if __name__ == "__main__":
    raise SystemExit(main())
