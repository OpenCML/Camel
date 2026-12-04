#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""RQ2-5/RQ2-6: the local chain against whole-program `std::opt`, in one run each.

Reads three numbers from `benchmarks/rq2/opt_local.cml` and one from the pass timeline:

  t_indirect  the hot loop called through a function value, nothing optimized;
  t_local     the same loop after the in-program chain fold -> cse -> inline -> dce returned;
  t_whole     the same loop in a run whose command line carries `std::opt`;
  chain       the chain's own time, second call and later (first call reported apart);
  whole_opt   the `pass std::opt` row of the timeline, i.e. the whole-program pipeline's own time.

The program prints the times; this script runs it, takes the median over `--rounds`, and writes a
CSV whose every row carries the program, the engine, the variant, the value in ns and the source of
that number (the program for the three loop spans, the timeline for `whole_opt`).

    python rq2-5-6-chain-opt.py --camel /path/to/camel --out rq2-5-6.csv --rounds 3

`--help` lists the rest. Units are nanoseconds; the CSV also carries milliseconds.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_PROGRAM = os.path.normpath(os.path.join(HERE, "..", "..", "rq2", "opt_local.cml"))

# `RQ25 t_indirect_ns=... t_local_ns=... t_whole_ns=...`
R25 = re.compile(r"RQ25 t_indirect_ns=(-?\d+) t_local_ns=(-?\d+) t_whole_ns=(-?\d+)")
# `RQ26 chain_first_ns=... chain_ns=...`
R26 = re.compile(r"RQ26 chain_first_ns=(-?\d+) chain_ns=(-?\d+)")
# `RQ25 r_ind=... r_loc=... r_whole=...`
R25V = re.compile(r"RQ25 r_ind=(-?\d+) r_loc=(-?\d+) r_whole=(-?\d+)")


def run(camel: str, program: str, passes: list[str], steps: int, phases: str | None) -> str:
    cmd = [camel, program, *passes, f"--arg", f"steps={steps}"]
    if phases:
        cmd.append(f"--time-phases={phases}")
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        raise SystemExit(f"command failed ({p.returncode}): {' '.join(cmd)}\n{p.stderr[-2000:]}")
    return p.stdout


def opt_pass_ns(phases_path: str) -> int | None:
    with open(phases_path, encoding="utf-8") as f:
        doc = json.load(f)
    ns = None
    for row in doc.get("phases", []):
        if row.get("depth") == 0 and row.get("name") == "pass" and row.get("detail") == "std::opt":
            ns = int(row.get("wall_ns", 0))
    return ns


def parse_reading(text: str) -> dict:
    out: dict[str, int | str] = {}
    m = R25.search(text)
    if not m:
        raise SystemExit("the program printed no RQ25 timing line")
    out["t_indirect_ns"] = int(m.group(1))
    out["t_local_ns"] = int(m.group(2))
    out["t_whole_ns"] = int(m.group(3))
    m = R26.search(text)
    if m:
        out["chain_first_ns"] = int(m.group(1))
        out["chain_ns"] = int(m.group(2))
    m = R25V.search(text)
    if m:
        out["value"] = m.group(1)
    return out


def median_of(rows: list[dict], key: str) -> int | None:
    vals = [r[key] for r in rows if key in r]
    return int(statistics.median(vals)) if vals else None


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="RQ2-5 t_local/t_whole and RQ2-6 chain-vs-whole-opt times, read from one program.",
        epilog="Runs the program once per round per engine per mode; medians are the reading.",
    )
    ap.add_argument("--camel", required=True, help="the camel executable to measure with")
    ap.add_argument("--program", default=DEFAULT_PROGRAM, help=f"the program (default: {DEFAULT_PROGRAM})")
    ap.add_argument("--steps", type=int, default=1000000, help="hot-loop call count (default: 1000000)")
    ap.add_argument("--engines", default="fvm,nvm", help="comma-separated schedulers (default: fvm,nvm)")
    ap.add_argument("--rounds", type=int, default=3, help="rounds to take the median over (default: 3)")
    ap.add_argument("--out", required=True, help="CSV to write")
    ap.add_argument("--keep-phases", action="store_true", help="write the timeline documents next to the CSV")
    args = ap.parse_args(argv)

    work = os.path.dirname(os.path.abspath(args.out))
    rows = []
    for engine in [e.strip() for e in args.engines.split(",") if e.strip()]:
        plain_rows, opt_rows, whole_opt = [], [], []
        for r in range(args.rounds):
            phases = os.path.join(work, f"{engine}-plain-{r}.phases.json")
            text = run(args.camel, args.program, [f"std::{engine}"], args.steps, phases)
            plain_rows.append(parse_reading(text))
            if not args.keep_phases:
                os.remove(phases)

            phases = os.path.join(work, f"{engine}-opt-{r}.phases.json")
            text = run(args.camel, args.program, ["std::opt", f"std::{engine}"], args.steps, phases)
            entry = parse_reading(text)
            entry["whole_opt_ns"] = opt_pass_ns(phases)
            opt_rows.append(entry)
            if not args.keep_phases:
                os.remove(phases)

            whole_opt.append(entry.get("whole_opt_ns"))

        def spread(key: str, rows_in: list[dict]) -> tuple[int | None, int | None, int | None]:
            vals = [r[key] for r in rows_in if r.get(key) is not None]
            if not vals:
                return None, None, None
            return int(statistics.median(vals)), min(vals), max(vals)

        def row(
            variant: str,
            got: tuple[int | None, int | None, int | None],
            source: str,
            value: str | None = None,
        ) -> dict:
            med, lo, hi = got
            return {
                "program": os.path.basename(args.program),
                "engine": engine,
                "variant": variant,
                "value_ns": med if med is not None else "",
                "value_ms": f"{med / 1e6:.3f}" if med is not None else "",
                "min_ns": lo if lo is not None else "",
                "max_ns": hi if hi is not None else "",
                "source": source,
                "rounds": args.rounds,
                "steps": args.steps,
                "checked_value": value or "",
            }

        # The paired difference: both spans of one round come from the same process, so per round
        # `indirect - local` is the local route's gain without the machine's round-to-round drift.
        diffs = [
            a["t_indirect_ns"] - b["t_local_ns"]
            for a, b in zip(plain_rows, plain_rows)
            if "t_indirect_ns" in a and "t_local_ns" in a
        ]
        diff_got = (int(statistics.median(diffs)), min(diffs), max(diffs)) if diffs else (None, None, None)

        v = plain_rows[0].get("value")
        rows.append(row("t_indirect", spread("t_indirect_ns", plain_rows), "program: time::timed around the loop", v))
        rows.append(row("t_local", spread("t_local_ns", plain_rows), "program: time::timed around the loop after the chain", v))
        rows.append(row("t_whole", spread("t_whole_ns", opt_rows), "program: time::timed around the loop in a std::opt run", v))
        rows.append(row("chain", spread("chain_ns", plain_rows), "program: time::timed around the chain, second call", v))
        rows.append(row("chain_first", spread("chain_first_ns", plain_rows), "program: the chain's first call, reported apart", v))
        rows.append(row("whole_opt", spread("whole_opt_ns", opt_rows), "timeline: the pass std::opt row", v))
        rows.append(row("t_indirect_minus_t_local", diff_got, "paired: same round, plain run", v))

    with open(args.out, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print(f"[rq2-5-6] wrote {len(rows)} rows to {args.out}")
    for r in rows:
        print(f"[rq2-5-6] {r['engine']:4s} {r['variant']:12s} {r['value_ms']:>10s} ms   ({r['source']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())