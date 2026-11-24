#!/usr/bin/env python3
"""Audit local-exhaustive JSONL coverage and summarize MFE competitors.

This is a post-run evidence tool. It never changes the search journal/state.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from array import array
from collections import Counter
from pathlib import Path


TARGET_PAIRS = [
    (73, 185), (74, 184), (75, 183), (76, 182), (77, 181),
    (101, 156), (102, 155), (103, 154), (104, 153), (105, 152),
]
CONTEXT_TARGET_PAIRS = [
    (9, 17), (10, 16), (43, 57), (44, 56), (45, 55), (46, 54),
    (47, 53), (95, 179), (96, 178), (97, 177), (122, 136),
    (123, 135), (124, 134), (125, 133), (126, 132),
    (158, 172), (159, 171), (160, 170), (161, 169),
]
TARGET_POSITIONS = {position for pair in TARGET_PAIRS for position in pair}
TARGET_PAIRS_SET = {tuple(sorted(pair)) for pair in TARGET_PAIRS}
CONTEXT_TARGET_PAIRS_SET = {tuple(sorted(pair)) for pair in CONTEXT_TARGET_PAIRS}


def pairs_from_dot_bracket(structure: str) -> list[tuple[int, int]]:
    stack: list[int] = []
    pairs: list[tuple[int, int]] = []
    for pos, char in enumerate(structure, 1):
        if char == "(":
            stack.append(pos)
        elif char == ")":
            if not stack:
                raise ValueError("unmatched closing bracket")
            pairs.append((stack.pop(), pos))
        elif char != ".":
            raise ValueError(f"unsupported dot-bracket character {char!r}")
    if stack:
        raise ValueError("unmatched opening bracket")
    return pairs


def missing_ranges(counts: array) -> list[list[int]]:
    ranges: list[list[int]] = []
    start: int | None = None
    for cursor, count in enumerate(counts):
        if count == 0 and start is None:
            start = cursor
        elif count and start is not None:
            ranges.append([start, cursor - 1])
            start = None
    if start is not None:
        ranges.append([start, len(counts) - 1])
    return ranges


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--state", type=Path, required=True)
    parser.add_argument("--journal", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    state = json.loads(args.state.read_text())
    space_size = int(state["space_size"])
    cursor_counts = array("I", [0]) * space_size
    first_status = [""] * space_size
    first_fold_attempts = array("I", [0]) * space_size
    first_eval_attempts = array("I", [0]) * space_size
    first_had_mfe = bytearray(space_size)
    mfe_seen_cursor = bytearray(space_size)
    sequence_hashes: set[bytes] = set()
    status_counts: Counter[str] = Counter()
    endpoint_contacts: dict[int, Counter[int | None]] = {
        pos: Counter() for pos in sorted(TARGET_POSITIONS)
    }
    target_pair_counts: Counter[tuple[int, int]] = Counter()
    context_target_pair_counts: Counter[tuple[int, int]] = Counter()
    interface_contacts: Counter[tuple[int, int]] = Counter()
    exact_valid_records = 0
    exact_invalid_records = 0
    constrained_records = 0
    mfe_records = 0
    malformed_structures = 0
    duplicate_cursor_records = 0
    duplicate_sequence_records = 0
    duplicate_cursor_examples: list[int] = []
    duplicate_sequence_examples: list[dict[str, int]] = []
    duplicate_retry_events: list[dict[str, object]] = []
    cursor_to_sequence: dict[int, bytes] = {}
    total_rnafold_attempts = 0
    total_rnaeval_attempts = 0
    max_f1 = 0.0
    min_gap: float | None = None

    with args.journal.open("r", encoding="utf-8") as journal:
        for line_number, line in enumerate(journal, 1):
            record = json.loads(line)
            cursor = int(record["cursor"])
            status_counts[str(record.get("status", "missing"))] += 1
            if not 0 <= cursor < space_size:
                raise ValueError(f"cursor outside space at line {line_number}: {cursor}")

            cursor_counts[cursor] += 1
            sequence = str(record["sequence"])
            digest = hashlib.sha256(sequence.encode("ascii")).digest()
            if digest in sequence_hashes:
                duplicate_sequence_records += 1
                if len(duplicate_sequence_examples) < 20:
                    duplicate_sequence_examples.append({"line": line_number, "cursor": cursor})
            else:
                sequence_hashes.add(digest)
            prior_digest = cursor_to_sequence.get(cursor)
            if prior_digest is not None and prior_digest != digest:
                raise ValueError(f"cursor {cursor} maps to multiple sequences")
            cursor_to_sequence[cursor] = digest

            record_status = str(record.get("status", "missing"))
            fold_attempts = int(record.get("rnafold_attempts", 0))
            eval_attempts = int(record.get("rnaeval_attempts", 0))
            has_mfe = isinstance(record.get("mfe_structure"), str)
            if cursor_counts[cursor] == 1:
                first_status[cursor] = record_status
                first_fold_attempts[cursor] = fold_attempts
                first_eval_attempts[cursor] = eval_attempts
                first_had_mfe[cursor] = has_mfe
            else:
                duplicate_retry_events.append({
                    "cursor": cursor,
                    "line": line_number,
                    "previous_status": first_status[cursor],
                    "retry_status": record_status,
                    "previous_rnafold_attempts": first_fold_attempts[cursor],
                    "retry_rnafold_attempts": fold_attempts,
                    "previous_rnaeval_attempts": first_eval_attempts[cursor],
                    "retry_rnaeval_attempts": eval_attempts,
                    "previous_had_mfe": bool(first_had_mfe[cursor]),
                    "retry_has_mfe": has_mfe,
                })

            if cursor_counts[cursor] > 1:
                duplicate_cursor_records += 1
                if len(duplicate_cursor_examples) < 20:
                    duplicate_cursor_examples.append(cursor)

            total_rnafold_attempts += fold_attempts
            total_rnaeval_attempts += eval_attempts
            if record.get("constraints_satisfied") is True:
                constrained_records += 1
            if record.get("mfe_exact") is True:
                if record.get("constraints_satisfied") is True:
                    exact_valid_records += 1
                else:
                    exact_invalid_records += 1

            f1 = float(record.get("f1", 0.0))
            max_f1 = max(max_f1, f1)
            gap_value = record.get("target_minus_mfe_kcal_mol")
            if gap_value is not None:
                gap = float(gap_value)
                min_gap = gap if min_gap is None else min(min_gap, gap)

            structure = record.get("mfe_structure")
            if not isinstance(structure, str) or mfe_seen_cursor[cursor]:
                continue
            try:
                pairs = pairs_from_dot_bracket(structure)
            except ValueError:
                malformed_structures += 1
                continue
            mfe_records += 1
            mfe_seen_cursor[cursor] = 1
            partner_map: dict[int, int] = {}
            pair_set = set(pairs)
            for pair in CONTEXT_TARGET_PAIRS_SET:
                if pair in pair_set:
                    context_target_pair_counts[pair] += 1
            for left, right in pairs:
                partner_map[left] = right
                partner_map[right] = left
                ordered = (left, right)
                if ordered in TARGET_PAIRS_SET:
                    target_pair_counts[ordered] += 1
                if left in TARGET_POSITIONS or right in TARGET_POSITIONS:
                    interface_contacts[ordered] += 1

            for pos in TARGET_POSITIONS:
                partner = partner_map.get(pos)
                endpoint_contacts[pos][partner] += 1

    missing = missing_ranges(cursor_counts)
    seen_cursors = sum(1 for count in cursor_counts if count)
    repeated_cursors = sum(1 for count in cursor_counts if count > 1)
    exact_sequence_uniques = len(sequence_hashes)
    output = {
        "format": "galantic-local-exhaustive-audit-v1",
        "puzzle_id": state.get("puzzle_id"),
        "space_size": space_size,
        "journal_records": sum(status_counts.values()),
        "unique_cursors": seen_cursors,
        "missing_cursor_count": space_size - seen_cursors,
        "missing_cursor_ranges_inclusive": missing,
        "cursor_with_multiple_records": repeated_cursors,
        "extra_duplicate_cursor_records": duplicate_cursor_records,
        "duplicate_cursor_examples": duplicate_cursor_examples,
        "unique_sequence_hashes": exact_sequence_uniques,
        "duplicate_sequence_records": duplicate_sequence_records,
        "duplicate_sequence_examples": duplicate_sequence_examples,
        "duplicate_sequence_retry_events": duplicate_retry_events,
        "record_status_counts": dict(sorted(status_counts.items())),
        "mfe_records_parsed": mfe_records,
        "malformed_mfe_structures": malformed_structures,
        "constraints_satisfied_records": constrained_records,
        "exact_valid_records": exact_valid_records,
        "exact_invalid_records": exact_invalid_records,
        "sum_rnafold_attempts_in_journal": total_rnafold_attempts,
        "sum_rnaeval_attempts_in_journal": total_rnaeval_attempts,
        "maximum_f1_in_journal": max_f1,
        "minimum_target_minus_mfe_gap_kcal_mol": min_gap,
        "target_pairs_1based": [list(pair) for pair in TARGET_PAIRS],
        "target_pair_mfe_occurrences": [
            {"pair_1based": list(pair), "count": target_pair_counts[pair]}
            for pair in TARGET_PAIRS
        ],
        "context_target_pairs_1based": [list(pair) for pair in CONTEXT_TARGET_PAIRS],
        "context_target_pair_mfe_occurrences": [
            {"pair_1based": list(pair), "count": context_target_pair_counts[tuple(sorted(pair))]}
            for pair in CONTEXT_TARGET_PAIRS
        ],
        "missing_target_endpoint_mfe_partner_counts": [
            {
                "position_1based": pos,
                "desired_partner_1based": next(partner for left, partner in TARGET_PAIRS if pos == left)
                if pos in dict(TARGET_PAIRS)
                else next(left for left, partner in TARGET_PAIRS if pos == partner),
                "unpaired_count": endpoint_contacts[pos][None],
                "competitors": [
                    {"partner_1based": partner, "count": count}
                    for partner, count in sorted(
                        ((partner, count) for partner, count in endpoint_contacts[pos].items() if partner is not None),
                        key=lambda item: (-item[1], item[0]),
                    )
                ],
            }
            for pos in sorted(TARGET_POSITIONS)
        ],
        "top_target_interface_contacts_1based": [
            {"pair": list(pair), "count": count}
            for pair, count in sorted(interface_contacts.items(), key=lambda item: (-item[1], item[0]))[:200]
        ],
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.out.with_name(args.out.name + ".tmp")
    temporary.write_text(json.dumps(output, indent=2, sort_keys=True) + "\n")
    os.replace(temporary, args.out)
    print(json.dumps({
        "journal_records": output["journal_records"],
        "unique_cursors": seen_cursors,
        "missing_cursors": space_size - seen_cursors,
        "extra_duplicate_cursor_records": duplicate_cursor_records,
        "unique_sequence_hashes": exact_sequence_uniques,
        "duplicate_sequence_records": duplicate_sequence_records,
        "mfe_records_parsed": mfe_records,
        "exact_valid_records": exact_valid_records,
        "exact_invalid_records": exact_invalid_records,
        "output": str(args.out),
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
