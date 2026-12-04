#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Front-end share of a compile-only run, read from its `--time-phases` document.

The share is `(parse + compile + encode) / whole process`, where the three terms are the depth-0
phase entries of that name (their nested rows are what they already contain, so adding them would
count the same work twice) and the denominator is the document's own `total_ns`, which is the whole
process, not the sum of the parts.

Input: the phase documents a compile-only run leaves behind
(`camel <program> [std::opt] std::cpp std::nop <args> --time-phases=<file>`), one per program and
mode. Output: one row per document, plus a summary of the smallest and largest share.

    python r6-frontend-share.py --phases phases --out r6-frontend-share.csv

`--help` lists the rest.
"""

from __future__ import annotations

import argparse
import csv
import glob
import json
import os
import sys

# The three depth-0 phases the front end is made of. A run that names one of them twice has two
# translations in it and is a document this script should not read as one program.
FRONT_END = ("parse", "compile", "encode")


def load(path: str) -> dict:
    with open(path, encoding="utf-8") as f:
        doc = json.load(f)
    if "total_ns" not in doc or "phases" not in doc:
        raise SystemExit(f"{path}: not a --time-phases document (no total_ns/phases)")
    return doc


def front_end_ns(doc: dict) -> dict:
    out = {name: 0 for name in FRONT_END}
    seen = {name: 0 for name in FRONT_END}
    for row in doc["phases"]:
        name = row.get("name")
        if row.get("depth") != 0 or name not in out:
            continue
        out[name] += int(row.get("wall_ns", 0))
        seen[name] += 1
    return out, seen


def program_and_mode(stem: str) -> tuple[str, str]:
    """`a1.plain` -> (`a1`, `plain`); the collector writes `<id>.<mode>.translate.json`."""
    if "." in stem:
        program, mode = stem.rsplit(".", 1)
        return program, mode
    return stem, ""


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Front-end share (parse + compile + encode) of compile-only runs, from --time-phases JSON.",
        epilog="Reads every *.translate.json under --phases; writes one CSV row per document.",
    )
    ap.add_argument("--phases", required=True, help="directory of <id>.<mode>.translate.json documents")
    ap.add_argument("--out", required=True, help="CSV to write")
    ap.add_argument("--min-max", action="store_true", help="also print the two programs the share is smallest and largest for")
    args = ap.parse_args(argv)

    paths = sorted(glob.glob(os.path.join(args.phases, "*.translate.json")))
    if not paths:
        raise SystemExit(f"{args.phases}: no *.translate.json found")

    rows = []
    for path in paths:
        doc = load(path)
        parts, seen = front_end_ns(doc)
        total = int(doc["total_ns"])
        front = sum(parts.values())
        stem = os.path.basename(path)[: -len(".translate.json")]
        program, mode = program_and_mode(stem)
        rows.append(
            {
                "program": program,
                "mode": mode,
                "parse_ns": parts["parse"],
                "compile_ns": parts["compile"],
                "encode_ns": parts["encode"],
                "frontend_ns": front,
                "total_ns": total,
                "frontend_share": f"{front / total:.6f}" if total else "",
                "phases_seen": ";".join(f"{n}={seen[n]}" for n in FRONT_END),
                "source_file": os.path.basename(path),
            }
        )

    rows.sort(key=lambda r: (r["program"], r["mode"]))
    with open(args.out, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)

    print(f"[r6] wrote {len(rows)} rows to {args.out}")
    for r in rows:
        share = f"{float(r['frontend_share']) * 100:6.2f}%" if r["frontend_share"] else "   n/a"
        print(
            f"[r6] {r['program']:4s} {r['mode']:6s} parse={r['parse_ns'] / 1e6:7.3f} "
            f"compile={r['compile_ns'] / 1e6:8.3f} encode={r['encode_ns'] / 1e6:7.3f} "
            f"front={r['frontend_ns'] / 1e6:8.3f} total={r['total_ns'] / 1e6:9.3f} share={share}"
        )
    if args.min_max:
        usable = [r for r in rows if r["frontend_share"]]
        lo = min(usable, key=lambda r: float(r["frontend_share"]))
        hi = max(usable, key=lambda r: float(r["frontend_share"]))
        print(f"[r6] smallest share: {lo['program']} {lo['mode']} {float(lo['frontend_share']) * 100:.2f}%")
        print(f"[r6] largest  share: {hi['program']} {hi['mode']} {float(hi['frontend_share']) * 100:.2f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main())