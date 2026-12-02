#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

r"""D-1201-024: name the call sites of the seven allocations `autodiff:with_grad` gained.

Two builds of the same program, one commit apart, are run under the allocation shim with an
unthinned sample (`CAMEL_ALLOCSHIM_SITES`, `CAMEL_ALLOCSHIM_EVERY=1`), and the two call-site lists
are diffed. The stacks are resolved with addr2line against the binaries the process had mapped --
the same reading `benchmarks/compile/hotspots.py` takes, printed as a list of stacks instead of a
table by function, because the question here is "which seven", not "how much".

    python3 benchmarks/cc/perf-w/alloc-sites-diff.py \
        --before /home/zjwei/fgp/alloc-before --after /home/zjwei/fgp/alloc-after \
        --case test/cases/modules/tensor/fusion_group_none.cml --steps 3 --out /home/zjwei/fgp/alloc-sites

Nothing in the trees is built or changed here: each `--before`/`--after` is a tree already built,
and the program is run from the tree's own `out/latest`. The sample files and the text report are
written under `--out`.
"""

import argparse
import collections
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HEADER_KEYS = ("allocations", "frees", "bytes", "peak")


def shim_path(out: Path, capacity: int) -> Path:
    """The shim, built from test/tools/allocshim/allocshim.c with the C compiler on PATH.

    `--capacity` above the shipped 1 << 16 is applied to a **copy** of the file outside the tree:
    a run of this case makes more allocations than the shipped buffer holds (the counter stops at
    65 536 and the samples are the first ones taken), and the allocations under question are at the
    end of the run. The tree's own `test/tools/allocshim/allocshim.c` is not touched.
    """
    target = out / f"allocshim-{capacity}.so"
    if target.exists():
        return target
    source = Path(__file__).resolve().parents[3] / "test" / "tools" / "allocshim" / "allocshim.c"
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if compiler is None:
        raise SystemExit("no C compiler on PATH: the shim cannot be built")
    if capacity != 1 << 16:
        text = source.read_text(encoding="utf-8")
        patched = text.replace(
            "enum { SITE_FRAMES = 48, SITE_CAPACITY = 1 << 16 };",
            f"enum {{ SITE_FRAMES = 48, SITE_CAPACITY = 1 << {capacity.bit_length() - 1} }};",
        )
        if patched == text:
            raise SystemExit("the shim's capacity declaration moved: the copy was not made")
        source = out / f"allocshim-{capacity}.c"
        source.write_text(patched, encoding="utf-8", newline="\n")
    done = subprocess.run(
        [compiler, "-O2", "-fPIC", "-shared", "-o", str(target), str(source), "-ldl"],
        capture_output=True,
        text=True,
    )
    if done.returncode != 0:
        raise SystemExit(f"the shim did not build:\n{done.stderr}")
    return target


def camel_cli(home: Path, tree: Path) -> str:
    """The CLI to measure in a built tree.

    A tree's `out/latest/bin` holds `camel` on Linux and `camel.exe` on Windows. `camel.real` is the
    name the installed layout gives the same program behind its `bin/camel` wrapper; no build
    produces it, so looking for it in a tree finds nothing and the shim would then be reported as
    having sampled no program at all.
    """
    named = os.environ.get("CAMEL_BIN")
    if named:
        return named
    for name in ("camel", "camel.exe"):
        candidate = home / "bin" / name
        if candidate.is_file():
            return str(candidate)
    print(
        f"no camel binary at {home / 'bin'} (looked for camel, camel.exe): build {tree} once, "
        "or set CAMEL_BIN to the CLI to measure",
        file=sys.stderr,
    )
    raise SystemExit(2)


def run(tree: Path, case: str, steps: int, passes, samples: Path, capacity: int, index: int) -> dict:
    """"Run the program under the shim; returns the exit code and the counters the file states."""
    home = tree / "out" / "latest"
    path = samples / f"{tree.name}.{index}.samples"
    environment = dict(os.environ)
    environment["CAMEL_HOME"] = str(home)
    environment["LD_LIBRARY_PATH"] = f"{home / 'libs'}:{home / 'lib'}"
    environment["LD_PRELOAD"] = str(shim_path(samples, capacity))
    environment["CAMEL_ALLOCSHIM_SITES"] = str(path)
    environment["CAMEL_ALLOCSHIM_EVERY"] = "1"
    argv = [camel_cli(home, tree), case, "--arg", f"steps={steps}", *passes]
    done = subprocess.run(argv, cwd=str(tree), env=environment, capture_output=True, text=True)
    return {
        "tree": str(tree),
        "command": " ".join(argv),
        "exit": done.returncode,
        "stdout_tail": "\n".join(done.stdout.strip().splitlines()[-3:]),
        "stderr_tail": "\n".join(done.stderr.strip().splitlines()[-3:]),
        "samples": str(path),
    }


def read_samples(path: Path):
    """(header lines, [(size, [address...])], [(start, end, offset, path)])."""
    maps, samples, header, in_samples = [], [], [], False
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("--- samples"):
            in_samples = True
            continue
        if in_samples:
            parts = line.split()
            if parts:
                samples.append((int(parts[0]), [int(x, 16) for x in parts[1:]]))
            continue
        header.append(line)
        found = re.match(r"([0-9a-f]+)-([0-9a-f]+) (\S+) ([0-9a-f]+) \S+ \S+\s+(/\S+)", line)
        if found and "x" in found.group(3):
            maps.append(
                (int(found.group(1), 16), int(found.group(2), 16), int(found.group(4), 16), found.group(5))
            )
    return header, samples, maps


def symbolize(addresses, maps) -> dict:
    """Address -> ("function", "file:line"), with addr2line against the binary that mapped it."""
    by_file = collections.defaultdict(list)
    names = {}
    for address in addresses:
        for start, end, offset, path in maps:
            if start <= address < end:
                by_file[path].append((address, address - start + offset))
                break
        else:
            names[address] = ("??", "", "")
    tool = shutil.which("addr2line") or shutil.which("llvm-addr2line")
    for path, items in by_file.items():
        binary = Path(path).name
        if tool is None or not Path(path).exists():
            for address, _ in items:
                names[address] = ("?? " + binary, "", binary)
            continue
        query = "\n".join(hex(offset) for _, offset in items) + "\n"
        done = subprocess.run([tool, "-f", "-C", "-e", path], input=query, capture_output=True, text=True)
        lines = done.stdout.splitlines()
        for index, (address, _) in enumerate(items):
            function = lines[2 * index] if 2 * index < len(lines) else "??"
            place = lines[2 * index + 1] if 2 * index + 1 < len(lines) else "??:0"
            if binary.startswith("libc.so"):
                function = "(libc)"
            names[address] = (function if function != "??" else f"?? {binary}", place, binary)
    return names


# A stack is cut to the frames of the program: from the first frame whose binary is the CLI or the
# core library to the frame before `main`. Everything before that is the measuring (`note_alloc`),
# the C allocator and the C++ `operator new` on top of it; everything after is the runtime's start.
# Both CLI names are here on purpose: `camel` is the ELF a tree's `out/latest/bin` holds, and
# `camel.real` is the deployment layout's name for the same program (a tree never produces it), so a
# stack from an older capture is trimmed the same way as one from today's build.
PROGRAM_BINARIES = ("camel", "camel.real", "libcamel.so")


def trim(frames):
    """The frames of one sample that belong to the program, innermost first."""
    start = None
    for index, (_, _, binary) in enumerate(frames):
        if binary in PROGRAM_BINARIES:
            start = index
            break
    if start is None:
        return ()
    trimmed = []
    for function, place, binary in frames[start:]:
        if function.split("(")[0].strip() in ("main", "_start", "__libc_start_main"):
            break
        trimmed.append((function, place, binary))
    return tuple(trimmed)


def stacks_of(path: Path):
    """The sample file as a list of stacks, each a tuple of "function (file:line)" from innermost out."""
    header, samples, maps = read_samples(path)
    addresses = sorted({address for _, frames in samples for address in frames})
    names = symbolize(addresses, maps)
    stacks = []
    for size, frames in samples:
        stacks.append((size, trim([names[a] for a in frames])))
    return header, stacks

def counter(header, key):
    for line in header:
        found = re.match(rf"\s*{key}\s+(\d+)", line, re.IGNORECASE)
        if found:
            return int(found.group(1))
    return None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--before", required=True, help="tree at the commit before the change")
    parser.add_argument("--after", required=True, help="tree at the commit after it")
    parser.add_argument("--case", default="test/cases/modules/tensor/fusion_group_none.cml")
    parser.add_argument("--steps", type=int, default=3)
    parser.add_argument("--passes", nargs="*", default=["std::nvm"])
    parser.add_argument("--out", required=True)
    parser.add_argument("--depth", type=int, default=6, help="frames compared per stack")
    parser.add_argument("--capacity", type=int, default=1 << 18, help="the shim copy sample slots")
    parser.add_argument("--runs", type=int, default=3, help="runs per tree; the per-site minimum is compared")
    args = parser.parse_args()

    trees = {"before": Path(args.before).resolve(), "after": Path(args.after).resolve()}
    for tree in trees.values():
        # Before anything is written: a tree with no binary would sample every stack empty, and the
        # diff would then read "no site moved" -- a result where there is none.
        camel_cli(tree / "out" / "latest", tree)

    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)

    runs = {}
    lists = {}
    for label, tree in trees.items():
        per_run = []
        for index in range(args.runs):
            one = run(tree, args.case, args.steps, args.passes, out, args.capacity, index)
            runs.setdefault(label, one)
            header, stacks = stacks_of(Path(one["samples"]))
            depth = args.depth
            per_run.append(collections.Counter(stack[:depth] for _, stack in stacks))
            print(f"{label} run {index + 1}/{args.runs}: exit {one['exit']}  samples {len(stacks)}")
        # The minimum over the runs, site by site: a path taken because of a hash order, a thread
        # schedule or a temporary name appears in some runs and not others, and the seven
        # allocations under question are in every run. The minimum is the part that does not move.
        minimum = collections.Counter()
        for counter_of_run in per_run:
            for site, count in counter_of_run.items():
                minimum[site] = min(minimum.get(site, count), count)
        lists[label] = {"header": header, "runs": per_run, "minimum": minimum, "stacks": []}
        print(f"{label}: sites {len(minimum)}, allocations per run {[sum(c.values()) for c in per_run]}")

    before_counter = lists["before"]["minimum"]
    after_counter = lists["after"]["minimum"]
    extra = after_counter - before_counter
    missing = before_counter - after_counter

    lines = []
    lines.append(f"# D-1201-024: the call sites of the allocations `autodiff:with_grad` gained")
    lines.append("")
    lines.append(f"program: `{args.case}`, `--arg steps={args.steps}`, passes `{' '.join(args.passes)}`")
    lines.append(f"shim: `CAMEL_ALLOCSHIM_SITES=<file>`, `CAMEL_ALLOCSHIM_EVERY=1` (every allocation)")
    lines.append("")
    for label in ("before", "after"):
        lines.append(f"## {label}: `{runs[label]['tree']}`")
        lines.append("")
        lines.append("```")
        lines.append(f"$ {runs[label]['command']}")
        for item in lists[label]["header"]:
            if item.strip():
                lines.append(item)
        lines.append("```")
        lines.append("")
        lines.append(f"exit code {runs[label]['exit']}; stdout:")
        lines.append("")
        lines.append("```")
        lines.append(runs[label]["stdout_tail"])
        lines.append("```")
        lines.append("")
        lines.append(f"site counts, one row per site (runs: {args.runs} per tree, the per-site minimum compared)")
        lines.append("")
    lines.append(f"## the diff, top {depth} frames per stack")
    lines.append("")
    lines.append(f"sites whose count is higher in `after`: **{sum(extra.values())}** allocations over {len(extra)} site(s)")
    lines.append("")
    for index, (stack, count) in enumerate(sorted(extra.items(), key=lambda kv: -kv[1]), 1):
        lines.append(f"### extra {index}: +{count}")
        lines.append("")
        for function, place, binary in stack:
            lines.append(f"- `{function}` -- `{place}` -- in `{binary}`")
        lines.append("")
    lines.append(f"sites whose count is higher in `before`: **{sum(missing.values())}** allocations over {len(missing)} site(s)")
    lines.append("")
    for index, (stack, count) in enumerate(sorted(missing.items(), key=lambda kv: -kv[1]), 1):
        lines.append(f"### missing {index}: -{count}")
        lines.append("")
        for function, place, binary in stack:
            lines.append(f"- `{function}` -- `{place}` -- in `{binary}`")
        lines.append("")

    report = out / "alloc-sites-diff.cn.md"
    report.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    (out / "runs.json").write_text(json.dumps(runs, indent=2), encoding="utf-8")

    print("")
    print(f"before {len(lists['before']['minimum'])} sites  after {len(lists['after']['minimum'])} sites")
    print(f"extra {sum(extra.values())} allocation(s) over {len(extra)} site(s), missing {sum(missing.values())} over {len(missing)} site(s)")
    for stack, count in sorted(extra.items(), key=lambda kv: -kv[1]):
        print(f"  +{count}  {stack[0][0] if stack else '(no frames)'}")
    for stack, count in sorted(missing.items(), key=lambda kv: -kv[1]):
        print(f"  -{count}  {stack[0][0] if stack else '(no frames)'}")
    print(f"report: {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())