#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""One instrument for the three prl timing numbers, on any machine that is not idle.

This is the single reading tool the construction spec asks for
(`internal/work/release-0-3-0/prl-single-path-spec.cn.md`, P0): it merges the parts that
`prl_bench.py`, `run.sh`, `internal/tools/prl-timing.ps1` and `internal/tools/prl-window.ps1`
each carried, and nothing here decides whether a number is good.

The three quantities are the ones of docs/design/release/execution/scheduling.cn.md, quoted
rather than renamed:

    T_S   the fastest serial implementation, `std::fvm`, one thread
    T_1   `std::prl` on one worker thread
    T_P   `std::prl` on P worker threads

and the three ratios the design page asks for follow: working overhead T_1/T_S (criterion
<= 1.1), absolute speed-up T_S/T_P, self scaling T_1/T_P.

What one run does, in order:

  1. The gate. It records what makes a number comparable -- the cores it is pinned to and the
     read-back, the priority class, the power plan (Windows), the load before and after every
     run -- and it prints `verdict=可比的窗口` or `verdict=不可比` with the reason. A machine
     that cannot be pinned, or whose load is above `--load-max`, still measures when asked to:
     the verdict travels with the table and with the JSON, and the numbers say the same thing
     as their header (iron law 22: the build machine decides right and wrong, the workstation
     window decides fast and slow).
  2. Equivalence. `std::nvm` and `std::prl -t P` must print the same lines for a program before
     anything is timed (`--no-equivalence` turns the check off, and a program whose output
     genuinely differs -- a float reduction whose order changes -- says so instead of failing).
  3. The measurement. Every configuration runs once as a warm-up that is not recorded, then
     `--runs` times per cluster; configurations are interleaved round by round (A B C A B C)
     and the order rotates, so a load spike hits every configuration rather than one of them.
     `--clusters 2` runs the whole set twice back to back without changing anything between the
     clusters: two independent readings of the same window.
  4. The table. Per program: every configuration with its runs, minimum, median, CPU time,
     threads, exit and load; then T_S, T_1, T_P and the three ratios, per cluster and over both
     clusters together.
  5. Provenance. The binary's sha256, the build's own `build-info.json` (revision, whether the
     tree was clean, when it was built), the interpreter, the pin, the priority and the power
     plan, and the `[load]` line of every run.

`--stats` adds `stats=true` to the `std::prl` configurations and keeps the lines that carry the
scheduler's own count (a profile build has them): the number of task graphs and the join
bookkeeping, and the work pool's `WORK_POOL_STATS` counters (tokens pushed, popped and taken, the
taken-to-started wait, and the sums of the own, help and stopped time columns), next to the time,
without a second run.

`--camel-flag WORDS` gives camel words before the program -- an option and its value, e.g.
`--camel-flag "--spaces block_mb=8192"` -- on every run, the equivalence check's `std::nvm`
reference included, since they are options of the process. `--pass-param PASS:NAME=VALUE` writes a
parameter right after the pass word it names, in every configuration and equivalence run that names
that pass, e.g. `--pass-param std::prl:gc_stats=1` (design principles 9.3); a configuration without
that pass is left as it was, so a `std::prl` parameter never reaches a `std::fvm` leg. `--self-test`
checks the command those options build and exits.

A configuration is `<pass>[+<pass>...][:<threads>[,<threads>...]]`, as in `prl_bench.py`:
`std::fvm`, `std::prl:1,2,4,8,16`. A build is `<name>=<CAMEL_HOME>[,VAR=VALUE...]`. A program
takes parameters with `--arg NAME=VALUE` (repeatable, after the program and before the passes).

Examples:

  # the spec's baseline: five programs, fvm and the ladder, nine runs each, two clusters
  python3 benchmarks/parallel/prl_timing.py --p0 --runs 9 --clusters 2 --cpus 0-15 \
      --json out/p0-baseline.json --out out/p0-baseline.md

  # one program, one comparison, on the build host
  python3 benchmarks/parallel/prl_timing.py --build cur=$CAMEL_HOME \
      --configs std::fvm std::prl:1,4 benchmarks/parallel/cases/mc_pi.cml

Windows and Linux both: the pin, the priority, the load and the CPU time of a child are read
with the platform's own call, and a call that is missing says so in the header rather than
being guessed.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import platform
import re
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import asdict, dataclass, field
from typing import Dict, List, Optional, Sequence, Tuple

IS_WIN = os.name == "nt"
if IS_WIN:
    # Only imported on Windows: `ctypes.wintypes` raises on any other platform, and this instrument
    # runs on the build host (Linux) as well -- the pin, the priority class and the power plan are
    # the Windows-only parts, each used under its own `if IS_WIN` test below.
    import ctypes.wintypes as wintypes
DURATION_LINE = re.compile(r"(?i)second|duration|elapsed|\btook\b|\bms\b|: *[0-9.]+ *s\b")
# The scheduler's own readings, and the work pool's counters beside them: every line a `stats=true`
# run can add to the stream is kept out of the output's digest (the numbers move from run to run)
# and, when `--stats` asked for them, shown next to the time. `WORK_POOL_STATS` is the pool's
# line: tokens pushed, popped and taken, the time a taken token waited to start, the joins'
# wait, and the sums of the own, help and stopped time columns.
STATS_LINE = re.compile(r"^(\[(prl|prl-join)|WORK_POOL_STATS )")
# The one diagnostic a build can leak into a run's stream: `[camel] live-version-holders: ...` is
# the tool reporting its own version-holder counts, not the program's output, and it can appear in
# one run and not the next (it is printed by the process at exit). One class, named as it is written,
# and not "every line that starts with [camel]": a program's own line that happens to start that way
# is output and must still be compared.
BUILD_DIAGNOSTIC_LINE = re.compile(r"^\[camel\] live-version-holders:")

# The five programs of the spec's reading discipline (5. P0, "读数的做法") and the sizes that are
# compiled into them: fib(30), `each` over 64 elements, 8e6 values, 16 x 2e6 samples, 16 workers.
P0_PROGRAMS = [
    "fib.cml",
    "map_heavy.cml",
    "merge_sort.cml",
    "mc_pi.cml",
    "asian_mc.cml",
]
P0_CONFIGS = ["std::fvm", "std::prl:1,2,4,8,16"]

HIGH_PRIORITY_CLASS = 0x00000080
HIGH_POWER_PLANS = {
    "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c": "high performance",
    "9b1a2b0e-0e0e-4f4f-9c1f-0f1c3f0c6a4a": "ultimate performance",
    "381b4222-f694-41f0-9685-ff5bb260df2e": "balanced",
    "a1841308-3541-4fab-bc81-f71556f20b4a": "power saver",
}


@dataclass
class Config:
    label: str
    passes: List[str]
    threads: Optional[int]
    parallel: bool


@dataclass
class Sample:
    wall: float
    cpu: float
    threads: int
    load: float
    exit: int
    digest: str
    cluster: int
    warm: bool = False
    stats: List[str] = field(default_factory=list)


@dataclass
class Cell:
    program: str
    build: str
    config: Config
    samples: List[Sample] = field(default_factory=list)


def parse_cpus(spec: str) -> List[int]:
    cpus: List[int] = []
    for part in spec.split(","):
        part = part.strip()
        if not part:
            continue
        if "-" in part:
            lo, hi = part.split("-", 1)
            cpus.extend(range(int(lo), int(hi) + 1))
        else:
            cpus.append(int(part))
    return cpus


def parse_config(spec: str) -> List[Config]:
    # The thread list is a trailing ":1,2,4"; pass names contain "::" themselves, and several
    # passes are joined with "+" ("std::opt+std::prl:4").
    match = re.match(r"^(.*?)(?::(\d+(?:,\d+)*))?$", spec)
    assert match is not None
    passes_part, threads_part = match.group(1), match.group(2) or ""
    passes = passes_part.split("+")
    parallel = any(p == "std::prl" for p in passes)
    if not threads_part:
        return [Config(passes_part, passes, None, parallel)]
    return [
        Config(f"{passes_part} -t {int(t)}", passes, int(t), parallel)
        for t in threads_part.split(",")
    ]


def camel_binary(home: str) -> str:
    for name in ("camel.exe", "camel"):
        path = os.path.join(home, "bin", name)
        if os.path.exists(path):
            return path
    return os.path.join(home, "bin", "camel")


def binary_sha256(path: str) -> str:
    try:
        sha = hashlib.sha256()
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                sha.update(chunk)
        return sha.hexdigest()
    except OSError:
        return ""


def build_info(home: str) -> Dict[str, object]:
    try:
        with open(os.path.join(home, "build-info.json")) as handle:
            return json.load(handle)
    except (OSError, ValueError):
        return {}


# --- the window: pin, priority, power plan, load, CPU time --------------------------------


def cpu_mask(cpus: Sequence[int]) -> int:
    mask = 0
    for cpu in cpus:
        mask |= 1 << cpu
    return mask


def affinity_set(cpus: Sequence[int]) -> List[int]:
    """Pin this process (a child inherits it) and return the set that was read back."""
    if IS_WIN:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetCurrentProcess.restype = wintypes.HANDLE
        kernel32.SetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.c_size_t]
        okay = kernel32.SetProcessAffinityMask(
            kernel32.GetCurrentProcess(), ctypes.c_size_t(cpu_mask(cpus))
        )
        if not okay:
            return []
        return affinity_get()
    os.sched_setaffinity(0, set(cpus))
    return sorted(os.sched_getaffinity(0))


def affinity_get() -> List[int]:
    if IS_WIN:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetCurrentProcess.restype = wintypes.HANDLE
        kernel32.GetProcessAffinityMask.argtypes = [
            wintypes.HANDLE,
            ctypes.POINTER(wintypes.DWORD),
            ctypes.POINTER(wintypes.DWORD),
        ]
        current = wintypes.DWORD()
        system = wintypes.DWORD()
        kernel32.GetProcessAffinityMask(
            kernel32.GetCurrentProcess(), ctypes.byref(current), ctypes.byref(system)
        )
        mask = current.value
        return [bit for bit in range(64) if mask & (1 << bit)]
    return sorted(os.sched_getaffinity(0))


def raise_priority() -> str:
    """Ask for the priority class the window needs and report the class that is in force."""
    if IS_WIN:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetCurrentProcess.restype = wintypes.HANDLE
        kernel32.SetPriorityClass.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        kernel32.GetPriorityClass.argtypes = [wintypes.HANDLE]
        kernel32.GetPriorityClass.restype = wintypes.DWORD
        handle = kernel32.GetCurrentProcess()
        kernel32.SetPriorityClass(handle, HIGH_PRIORITY_CLASS)
        current = kernel32.GetPriorityClass(handle)
        return {
            HIGH_PRIORITY_CLASS: "HIGH",
            0x00000020: "NORMAL",
            0x00000040: "IDLE",
            0x00008000: "REALTIME",
            0x00004000: "BELOW_NORMAL",
            0x00010000: "ABOVE_NORMAL",
        }.get(current, f"0x{current:08x}")
    try:
        os.nice(-10)
    except OSError:
        pass
    return f"nice={os.nice(0)}"


def power_plan() -> str:
    if not IS_WIN:
        return "n/a"
    try:
        out = subprocess.run(
            ["powercfg", "/getactivescheme"],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        ).stdout
    except (OSError, subprocess.SubprocessError):
        return "unknown"
    match = re.search(r"([0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12})", out)
    if not match:
        return "unknown"
    return HIGH_POWER_PLANS.get(match.group(1).lower(), match.group(1))


def other_camel_alive() -> List[str]:
    """Other `camel` processes: a second one makes the window not a window."""
    names: List[str] = []
    if IS_WIN:
        try:
            out = subprocess.run(
                ["tasklist", "/FI", "IMAGENAME eq camel.exe", "/FO", "CSV", "/NH"],
                capture_output=True,
                text=True,
                timeout=20,
                check=False,
            ).stdout
        except (OSError, subprocess.SubprocessError):
            return names
        for line in out.splitlines():
            if line.lower().startswith('"camel.exe"'):
                names.append(line.split(",")[1].strip('"'))
        return names
    for entry in os.listdir("/proc"):
        if not entry.isdigit() or int(entry) == os.getpid():
            continue
        try:
            with open(f"/proc/{entry}/comm") as handle:
                if handle.read().strip() == "camel":
                    names.append(entry)
        except OSError:
            continue
    return names


def load1() -> float:
    """The machine's load, with the platform's own reading where there is one.

    Linux has a load average; Windows does not, so the busy fraction of the CPUs over 1/10 s is
    read from `GetSystemTimes` and multiplied by the CPU count -- the same quantity as a load
    average on a quiet machine, and labelled `sysbusy` in the header so it is not mistaken for
    the Linux number.
    """
    if not IS_WIN:
        try:
            return os.getloadavg()[0]
        except OSError:
            return float("nan")
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        idle0, kernel0, user0 = wintypes.FILETIME(), wintypes.FILETIME(), wintypes.FILETIME()
        kernel32.GetSystemTimes(
            ctypes.byref(idle0), ctypes.byref(kernel0), ctypes.byref(user0)
        )
        time.sleep(0.1)
        idle1, kernel1, user1 = wintypes.FILETIME(), wintypes.FILETIME(), wintypes.FILETIME()
        kernel32.GetSystemTimes(
            ctypes.byref(idle1), ctypes.byref(kernel1), ctypes.byref(user1)
        )

        def total(t: "wintypes.FILETIME") -> int:
            return (t.dwHighDateTime << 32) | t.dwLowDateTime

        idle = total(idle1) - total(idle0)
        busy = (total(kernel1) - total(kernel0)) + (total(user1) - total(user0)) - idle
        whole = idle + busy
        if whole <= 0:
            return float("nan")
        return (os.cpu_count() or 1) * (busy / whole)
    except (OSError, AttributeError):
        return float("nan")


def _duplicate_handle(handle: int) -> Optional[int]:
    if not IS_WIN:
        return None
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetCurrentProcess.restype = wintypes.HANDLE
        kernel32.DuplicateHandle.argtypes = [
            wintypes.HANDLE,
            wintypes.HANDLE,
            wintypes.HANDLE,
            ctypes.POINTER(wintypes.HANDLE),
            wintypes.DWORD,
            ctypes.c_bool,
            wintypes.DWORD,
        ]
        current = kernel32.GetCurrentProcess()
        copy = wintypes.HANDLE()
        okay = kernel32.DuplicateHandle(
            wintypes.HANDLE(current),
            wintypes.HANDLE(handle),
            wintypes.HANDLE(current),
            ctypes.byref(copy),
            0,
            False,
            0x00000002,  # DUPLICATE_SAME_ACCESS
        )
        return copy.value if okay else None
    except (OSError, AttributeError):
        return None


def _cpu_seconds(handle: int) -> float:
    """The CPU time a finished child used, from a handle duplicated before it exited."""
    if not IS_WIN or not handle:
        return float("nan")
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetProcessTimes.argtypes = [
            wintypes.HANDLE,
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
        ]
        created, exited = wintypes.FILETIME(), wintypes.FILETIME()
        kernel, user = wintypes.FILETIME(), wintypes.FILETIME()
        okay = kernel32.GetProcessTimes(
            wintypes.HANDLE(handle),
            ctypes.byref(created),
            ctypes.byref(exited),
            ctypes.byref(kernel),
            ctypes.byref(user),
        )
        if not okay:
            return float("nan")

        def total(t: "wintypes.FILETIME") -> int:
            return (t.dwHighDateTime << 32) | t.dwLowDateTime

        return (total(kernel) + total(user)) / 1e7
    except (OSError, AttributeError):
        return float("nan")


def thread_count(pid: int) -> int:
    if IS_WIN:
        return 0
    try:
        with open(f"/proc/{pid}/status") as status:
            for line in status:
                if line.startswith("Threads:"):
                    return int(line.split()[1])
    except OSError:
        pass
    return 0


# --- one run ------------------------------------------------------------------------------


def digest_of(path: str, want_stats: bool) -> Tuple[str, List[str]]:
    """A digest of the output with the lines that report a duration left out, and -- when `--stats`
    asked for them -- the lines the scheduler's own count is on, which are read by eye and never
    compared. The count's lines are always left out of the digest: a diagnostic that appears in one
    run and not the next is not a different result."""
    sha = hashlib.sha256()
    stats: List[str] = []
    with open(path, "r", errors="replace") as out:
        for line in out:
            if STATS_LINE.search(line):
                if want_stats and "gc:" not in line:
                    stats.append(line.strip())
                continue
            if BUILD_DIAGNOSTIC_LINE.search(line):
                continue
            if DURATION_LINE.search(line):
                continue
            sha.update(line.encode())
    return sha.hexdigest()[:12], stats


def flag_words(specs: Sequence[str]) -> List[str]:
    """The words `--camel-flag` gives camel before the program: each occurrence is split on whitespace."""
    words: List[str] = []
    for spec in specs:
        parts = spec.split()
        if not parts:
            raise ValueError("--camel-flag needs at least one word")
        words += parts
    return words


def pass_param_map(specs: Sequence[str]) -> Dict[str, List[str]]:
    """The pass parameters `--pass-param` adds, by the pass word they name: each occurrence is
    `PASS:NAME=VALUE` and becomes the `NAME=VALUE` word written after that pass word."""
    params: Dict[str, List[str]] = {}
    for spec in specs:
        pass_word, colon, word = spec.rpartition(":")
        name, sep, _ = word.partition("=")
        if not colon or not pass_word or not sep or not name:
            raise ValueError(f"--pass-param needs PASS:NAME=VALUE, got {spec!r}")
        params.setdefault(pass_word, []).append(word)
    return params


def camel_command(
    home: str,
    program: str,
    config: Config,
    camel_flags: Sequence[str],
    arg_words: Optional[Sequence[str]],
    pass_params: Dict[str, List[str]],
    stats: bool,
) -> List[str]:
    """The command one run starts. Camel reads its options before the program and takes a pass's
    parameters as `key=value` words after the pass name (docs/cli.md); the program's own parameters
    (`--arg`) sit after the program and before the passes."""
    command = [camel_binary(home)] + list(camel_flags)
    if config.threads is not None:
        command += ["-t", str(config.threads)]
    command += [program] + list(arg_words or [])
    for pass_word in config.passes:
        command.append(pass_word)
        command += list(pass_params.get(pass_word, []))
    if stats and config.parallel:
        command += ["stats=true"]
    return command


def run_once(
    home: str,
    program: str,
    config: Config,
    env_extra: Dict[str, str],
    timeout: float,
    stats: bool,
    retain: bool,
    arg_words: Optional[List[str]] = None,
    camel_flags: Optional[List[str]] = None,
    pass_params: Optional[Dict[str, List[str]]] = None,
) -> Sample:
    command = camel_command(
        home, program, config, camel_flags or [], arg_words, pass_params or {}, stats
    )
    env = dict(os.environ)
    env["CAMEL_HOME"] = home
    env["PATH"] = os.path.join(home, "bin") + os.pathsep + env.get("PATH", "")
    env.update(env_extra)

    handle = tempfile.NamedTemporaryFile("w+", suffix=".out", delete=False)
    handle.close()
    output = handle.name
    before = load1()
    cpu = float("nan")
    threads = 0
    begin = time.perf_counter()
    with open(output, "w") as sink:
        if IS_WIN:
            child = subprocess.Popen(command, stdout=sink, stderr=subprocess.STDOUT, env=env)
            child_handle = _duplicate_handle(int(child._handle)) if child._handle else None
            try:
                child.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
            wall = time.perf_counter() - begin
            cpu = _cpu_seconds(child_handle) if child_handle else float("nan")
            if child_handle:
                try:
                    ctypes.WinDLL("kernel32").CloseHandle(wintypes.HANDLE(child_handle))
                except (OSError, AttributeError):
                    pass
        else:
            child = subprocess.Popen(command, stdout=sink, stderr=subprocess.STDOUT, env=env)
            deadline = begin + timeout
            status = None
            usage = None
            while True:
                pid, status, usage = os.wait4(child.pid, os.WNOHANG)
                if pid != 0:
                    break
                threads = max(threads, thread_count(child.pid))
                if time.perf_counter() > deadline:
                    child.kill()
                    _, status, usage = os.wait4(child.pid, 0)
                    break
                time.sleep(0.01)
            wall = time.perf_counter() - begin
            child.returncode = os.waitstatus_to_exitcode(status)
            cpu = usage.ru_utime + usage.ru_stime
    digest, stats_lines = digest_of(output, stats)
    if not retain:
        os.unlink(output)
    return Sample(
        wall=wall,
        cpu=cpu,
        threads=threads,
        load=before,
        exit=child.returncode if child.returncode is not None else -1,
        digest=digest,
        cluster=0,
        stats=stats_lines,
    )


# --- the table ----------------------------------------------------------------------------


def fmt(value: Optional[float], spec: str = "{:.3f}") -> str:
    return "-" if value is None or (isinstance(value, float) and value != value) else spec.format(value)


def stats_of(cell: Cell, cluster: Optional[int]) -> Optional[Tuple[int, float, float, float]]:
    okay = [
        s
        for s in cell.samples
        if s.exit == 0 and not s.warm and (cluster is None or s.cluster == cluster)
    ]
    if not okay:
        return None
    walls = [s.wall for s in okay]
    return len(okay), min(walls), statistics.median(walls), statistics.median(
        s.cpu for s in okay if s.cpu == s.cpu
    ) if any(s.cpu == s.cpu for s in okay) else float("nan")


def cell_for(cells: List[Cell], program: str, build: str, pred) -> Optional[Cell]:
    for cell in cells:
        if cell.program == program and cell.build == build and pred(cell.config):
            return cell
    return None


def print_table(
    cells: List[Cell],
    programs: List[str],
    thread_counts: List[int],
    clusters: int,
    sink: List[str],
) -> None:
    for program in programs:
        name = os.path.basename(program)
        sink.append("")
        sink.append(f"## {name}")
        header = (
            f"{'config':<20} {'cluster':>7} {'n':>2} {'min':>9} {'median':>9} {'cpu med':>8} "
            f"{'thr':>3} {'load med':>8} {'exit':>4}  digest"
        )
        sink.append(header)
        for cell in [c for c in cells if c.program == program]:
            for cluster in list(range(clusters)) + [None]:
                st = stats_of(cell, cluster)
                label = "both" if cluster is None else str(cluster + 1)
                samples = [
                    s
                    for s in cell.samples
                    if s.exit == 0 and not s.warm and (cluster is None or s.cluster == cluster)
                ]
                if st is None:
                    sink.append(f"{cell.config.label:<20} {label:>7} {'0':>2} {'-':>9} {'-':>9}")
                    continue
                loads = [s.load for s in samples if s.load == s.load]
                sinks = sorted({s.digest for s in samples})
                sink.append(
                    f"{cell.config.label:<20} {label:>7} {st[0]:>2} {fmt(st[1]):>9} "
                    f"{fmt(st[2]):>9} {fmt(st[3]):>8} "
                    f"{(int(statistics.median(s.threads for s in samples)) if samples and not IS_WIN else 0):>3} "
                    f"{fmt(statistics.median(loads) if loads else None, '{:.1f}'):>8} "
                    f"{(int(statistics.median(s.exit for s in samples)) if samples else 0):>4}  "
                    f"{','.join(sinks)}"
                )
        # T_S, T_1, T_P and the three ratios, per cluster and over both.
        for cluster in list(range(clusters)) + [None]:
            serial = cell_for(cells, program, "cur", lambda c: not c.parallel)
            if serial is None:
                serial = cell_for(cells, program, cells[0].build, lambda c: not c.parallel)
            one = cell_for(cells, program, cells[0].build, lambda c: c.parallel and c.threads == 1)
            serial_st = stats_of(serial, cluster) if serial else None
            one_st = stats_of(one, cluster) if one else None
            if not serial_st or not one_st:
                continue
            label = "both" if cluster is None else f"cluster {cluster + 1}"
            parts = [
                f"T_S={fmt(serial_st[2])}",
                f"T_1={fmt(one_st[2])}",
                f"T_1/T_S={fmt(one_st[2] / serial_st[2], '{:.2f}')}",
            ]
            for threads in [t for t in thread_counts if t > 1]:
                cell = cell_for(
                    cells, program, cells[0].build, lambda c, t=threads: c.parallel and c.threads == t
                )
                st = stats_of(cell, cluster) if cell else None
                if st is None:
                    continue
                parts.append(f"T_{threads}={fmt(st[2])}")
                parts.append(f"T_S/T_{threads}={fmt(serial_st[2] / st[2], '{:.2f}')}")
                parts.append(f"T_1/T_{threads}={fmt(one_st[2] / st[2], '{:.2f}')}")
            sink.append(f"  [{label}] " + "  ".join(parts))


def self_test() -> int:
    """The words the options give camel: options before the program, `--arg` after the program and
    before the passes, a pass parameter after the pass word it names and nowhere else."""
    home = os.path.join("self-test-home")
    camel = camel_binary(home)
    fvm = Config("std::fvm", ["std::fvm"], None, False)
    nvm = Config("std::nvm", ["std::nvm"], None, False)
    prl = Config("std::opt+std::prl -t 4", ["std::opt", "std::prl"], 4, True)
    params = {"std::opt": ["safe_fp=false"], "std::prl": ["gc_stats=1", "fanout_all=true"]}
    checks: List[Tuple[str, object, object]] = [
        (
            "a program and its pass",
            camel_command(home, "p.cml", fvm, [], None, {}, False),
            [camel, "p.cml", "std::fvm"],
        ),
        (
            "the thread count before the program",
            camel_command(home, "p.cml", prl, [], None, {}, False),
            [camel, "-t", "4", "p.cml", "std::opt", "std::prl"],
        ),
        (
            "camel flags before the program and the thread count",
            camel_command(home, "p.cml", prl, ["--spaces", "block_mb=8192"], None, {}, False),
            [camel, "--spaces", "block_mb=8192", "-t", "4", "p.cml", "std::opt", "std::prl"],
        ),
        (
            "program arguments after the file and before the passes",
            camel_command(home, "p.cml", prl, ["--no-cache"], ["--arg", "n=8"], {}, False),
            [camel, "--no-cache", "-t", "4", "p.cml", "--arg", "n=8", "std::opt", "std::prl"],
        ),
        (
            "each pass parameter after its own pass, the profile count last",
            camel_command(home, "p.cml", prl, [], ["--arg", "n=8"], params, True),
            [
                camel,
                "-t",
                "4",
                "p.cml",
                "--arg",
                "n=8",
                "std::opt",
                "safe_fp=false",
                "std::prl",
                "gc_stats=1",
                "fanout_all=true",
                "stats=true",
            ],
        ),
        (
            "a configuration without the named pass is left as it was",
            camel_command(home, "p.cml", fvm, [], None, params, True),
            [camel, "p.cml", "std::fvm"],
        ),
        (
            "the equivalence reference keeps camel flags, arguments and its own pass parameter only",
            camel_command(home, "p.cml", nvm, ["--no-cache"], ["--arg", "n=8"], params, False),
            [camel, "--no-cache", "p.cml", "--arg", "n=8", "std::nvm"],
        ),
        (
            "a flag occurrence is split into words",
            flag_words(["--spaces block_mb=8192", "--no-cache"]),
            ["--spaces", "block_mb=8192", "--no-cache"],
        ),
        (
            "a pass parameter names its pass and keeps one word",
            pass_param_map(["std::prl:gc_stats=1", "std::opt:safe_fp=false"]),
            {"std::prl": ["gc_stats=1"], "std::opt": ["safe_fp=false"]},
        ),
    ]
    failed = [
        f"{name}: got {got!r}, want {want!r}" for name, got, want in checks if got != want
    ]
    for bad in ("gc_stats=1", "std::prl:=1", "std::prl:gc_stats", "std::prl"):
        try:
            pass_param_map([bad])
        except ValueError:
            continue
        failed.append(f"--pass-param {bad!r} was accepted")
    if failed:
        for line in failed:
            print(f"prl_timing self-test: FAILED: {line}")
        return 1
    print(f"prl_timing self-test: OK ({len(checks)} checks)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="One instrument for T_S, T_1, T_P and the three ratios of std::prl."
    )
    parser.add_argument("programs", nargs="*", help="program files; --p0 selects the spec's five")
    parser.add_argument("--p0", action="store_true", help="the spec's five programs and the ladder")
    parser.add_argument(
        "--build",
        action="append",
        default=[],
        metavar="NAME=CAMEL_HOME[,VAR=VALUE...]",
        help="a build to run; VAR=VALUE pairs are set for this build only",
    )
    parser.add_argument("--configs", nargs="+", default=[], metavar="PASS[:T,T...]")
    parser.add_argument("--arg", action="append", default=[], metavar="NAME=VALUE")
    parser.add_argument(
        "--camel-flag",
        action="append",
        default=[],
        metavar="WORDS",
        help="words camel reads before the program, e.g. --camel-flag '--spaces block_mb=8192' (repeatable)",
    )
    parser.add_argument(
        "--pass-param",
        action="append",
        default=[],
        metavar="PASS:NAME=VALUE",
        help="a parameter written after the pass word it names, e.g. std::prl:gc_stats=1 (repeatable)",
    )
    parser.add_argument("--self-test", action="store_true", help="run the built-in checks and exit")
    parser.add_argument("--cpus", default="", help="CPU list to pin to, e.g. 0-15 or 0,2,4,6")
    parser.add_argument("--pin-per-thread", action="store_true")
    parser.add_argument("--runs", type=int, default=9, help="timed runs per configuration per cluster")
    parser.add_argument("--warmup", type=int, default=1, help="runs before the timed ones")
    parser.add_argument("--clusters", type=int, default=2, help="independent passes over the set")
    parser.add_argument("--timeout", type=float, default=900.0, help="seconds per run")
    parser.add_argument("--load-max", type=float, default=5.0, help="load above which the window is 不可比")
    parser.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    parser.add_argument("--stats", action="store_true", help="add stats=true to std::prl (profile build)")
    parser.add_argument("--json", default="", help="write every sample to this file")
    parser.add_argument("--out", default="", help="write the printed table to this file")
    parser.add_argument("--no-equivalence", action="store_true", help="skip the nvm-vs-prl check")
    parser.add_argument(
        "--resume",
        action="store_true",
        help="add these runs to the samples already in --json, as a further cluster",
    )
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return self_test()
    programs = list(args.programs)
    if args.p0 or not programs:
        here = os.path.dirname(os.path.abspath(__file__))
        programs = programs or [os.path.join(here, "cases", name) for name in P0_PROGRAMS]
    configs: List[Config] = []
    for spec in args.configs or (P0_CONFIGS if args.p0 else ["std::fvm", "std::prl:1,2,4,8"]):
        configs.extend(parse_config(spec))
    builds: List[Tuple[str, str]] = []
    build_envs: Dict[str, Dict[str, str]] = {}
    for spec in args.build or [f"cur={os.environ.get('CAMEL_HOME', '')}"]:
        name, _, rest = spec.partition("=")
        home, *assignments = rest.split(",")
        if not os.path.exists(camel_binary(home)):
            parser.error(f"no camel under {home!r} (build {name!r})")
        builds.append((name, home))
        build_envs[name] = dict(item.split("=", 1) for item in assignments)
    env_extra = dict(item.split("=", 1) for item in args.env)
    arg_words: List[str] = []
    for spec in args.arg:
        name, sep, value = spec.partition("=")
        if not name or not sep:
            parser.error(f"--arg needs NAME=VALUE, got {spec!r}")
        arg_words += ["--arg", spec]
    try:
        camel_flags = flag_words(args.camel_flag)
        pass_params = pass_param_map(args.pass_param)
    except ValueError as problem:
        parser.error(str(problem))

    cpus = parse_cpus(args.cpus) if args.cpus else []
    if args.runs < 5 and not args.quiet:
        print("[gate] --runs is below 5: a single run never becomes a reading", file=sys.stderr)
    online = os.cpu_count() or 1
    if cpus and max(cpus) >= online:
        parser.error(f"--cpus {args.cpus}: core {max(cpus)} of {online} does not exist")

    readback = affinity_set(cpus) if cpus else affinity_get()
    priority = raise_priority()
    plan = power_plan()
    others = other_camel_alive()
    load_begin = load1()
    reasons: List[str] = []
    if not cpus:
        reasons.append("no core pin (-Cpus/--cpus)")
    elif readback != sorted(cpus):
        reasons.append(f"pin read back as {readback}, asked {sorted(cpus)}")
    if IS_WIN and priority != "HIGH":
        reasons.append(f"priority class {priority}, not HIGH")
    if IS_WIN and plan not in ("high performance", "ultimate performance"):
        reasons.append(f"power plan {plan}")
    if others:
        reasons.append(f"{len(others)} other camel process(es) alive")
    if load_begin == load_begin and load_begin > args.load_max:
        reasons.append(f"load {load_begin:.1f} > {args.load_max:.1f}")

    build_header = []
    for name, home in builds:
        info = build_info(home)
        build_header.append(
            f"{name}: home={home} sha256={binary_sha256(camel_binary(home))[:16]} "
            f"rev={str(info.get('revision', '?'))[:10]} dirty={info.get('dirty', '?')} "
            f"built={info.get('builtAt', info.get('built_at', '?'))}"
        )
    header = [
        f"# prl-timing  python={platform.python_version()} host={platform.node()} "
        f"cores={online} pin={' '.join(str(c) for c in readback) or 'none'} "
        f"priority={priority} power={plan}",
        f"[load] source={'sysbusy' if IS_WIN else 'loadavg'} begin={load_begin:.2f} "
        f"max_allowed={args.load_max:.1f}",
    ] + [f"# build {line}" for line in build_header]
    if camel_flags:
        header.append("# camel-flags " + " ".join(camel_flags))
    if pass_params:
        header.append(
            "# pass-params " + " ".join(f"{p}:{w}" for p, words in pass_params.items() for w in words)
        )
    verdict = "可比的窗口" if not reasons else "不可比"
    header.append(f"verdict={verdict}" + ("" if not reasons else " (" + "; ".join(reasons) + ")"))
    header.append(
        f"# runs={args.runs} warmup={args.warmup} clusters={args.clusters} "
        f"configs={len(configs)} programs={len(programs)}"
    )
    if args.out:
        os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)

    cells: List[Cell] = [
        Cell(program, build, config)
        for program in programs
        for build, _ in builds
        for config in configs
    ]
    homes = dict(builds)

    # --resume: the runs already in --json are further clusters of the same measurement, so a long
    # set can be taken in several short invocations without changing anything in between.
    first_cluster = 0
    if args.resume:
        if not args.json or not os.path.exists(args.json):
            parser.error("--resume needs a --json file that exists")
        with open(args.json) as previous:
            saved = json.load(previous)
        for entry in saved.get("cells", []):
            for cell in cells:
                if (
                    cell.program == entry["program"]
                    and cell.build == entry["build"]
                    and cell.config.label == entry["config"]
                ):
                    for sample in entry["samples"]:
                        sample["warm"] = False
                        cell.samples.append(Sample(**sample))
        first_cluster = 1 + max(
            [sample.cluster for cell in cells for sample in cell.samples] or [-1]
        )

    def measure(cell: Cell, index: int, cluster: int, warm: bool) -> Sample:
        sample = run_once(
            homes[cell.build],
            cell.program,
            cell.config,
            {**env_extra, **build_envs[cell.build]},
            args.timeout,
            args.stats,
            retain=False,
            arg_words=arg_words,
            camel_flags=camel_flags,
            pass_params=pass_params,
        )
        sample.cluster = cluster
        sample.warm = warm
        cell.samples.append(sample)
        if not args.quiet:
            state = "warm" if warm else f"run {index + 1}/{args.runs}"
            print(
                f"[{cluster + 1}/{args.clusters}] {state} {os.path.basename(cell.program)} "
                f"{cell.build} {cell.config.label}: wall={sample.wall:.3f}s "
                f"cpu={sample.cpu:.3f}s load={sample.load:.1f} exit={sample.exit}",
                file=sys.stderr,
                flush=True,
            )
        return sample

    # Equivalence: the same lines from std::nvm and from std::prl at the widest thread count.
    widest = max((c.threads or 1) for c in configs if c.parallel) if any(
        c.parallel for c in configs
    ) else 1
    equivalence: Dict[str, str] = {}
    if not args.no_equivalence:
        for program in programs:
            probe = Cell(program, builds[0][0], Config("std::nvm", ["std::nvm"], None, False))
            # The reference is the plain std::nvm stack: the camel flags are options of the process
            # and apply on both sides, and a pass parameter reaches this run only if it names the
            # pass this run has.
            reference = run_once(
                homes[probe.build],
                program,
                probe.config,
                {**env_extra, **build_envs[probe.build]},
                args.timeout,
                False,
                retain=False,
                arg_words=arg_words,
                camel_flags=camel_flags,
                pass_params=pass_params,
            )
            parallel_config = next(
                (c for c in configs if c.parallel and c.threads == widest), None
            )
            other = run_once(
                homes[probe.build],
                program,
                parallel_config or Config(f"std::prl -t {widest}", ["std::prl"], widest, True),
                {**env_extra, **build_envs[probe.build]},
                args.timeout,
                False,
                retain=False,
                arg_words=arg_words,
                camel_flags=camel_flags,
                pass_params=pass_params,
            )
            same = reference.digest == other.digest and reference.exit == 0 == other.exit
            equivalence[program] = "same" if same else "differs"
            print(
                f"[equivalence] {os.path.basename(program)}: nvm={reference.digest} "
                f"prl-t{widest}={other.digest} -> {equivalence[program]}",
                file=sys.stderr,
            )

    load_mid = load1()
    for cluster in range(first_cluster, first_cluster + args.clusters):
        for _ in range(args.warmup):
            for cell in cells:
                measure(cell, 0, cluster, warm=True)
        for run in range(args.runs):
            order = cells[run % len(cells):] + cells[: run % len(cells)]
            for cell in order:
                measure(cell, run, cluster, warm=False)
    load_end = load1()

    lines: List[str] = list(header)
    lines.append(
        f"[load] source={'sysbusy' if IS_WIN else 'loadavg'} mid={load_mid:.2f} end={load_end:.2f} "
        f"peak={max([s.load for c in cells for s in c.samples if s.load == s.load] + [0.0]):.1f}"
    )
    if equivalence:
        lines.append(
            "[equivalence] "
            + " ".join(f"{os.path.basename(k)}={v}" for k, v in equivalence.items())
        )
    thread_counts = sorted({c.threads for c in configs if c.parallel and c.threads})
    print_table(cells, programs, thread_counts, args.clusters, lines)
    for program in programs:
        stats_lines = [
            line
            for cell in cells
            if cell.program == program
            for sample in cell.samples
            if not sample.warm
            for line in sample.stats
        ]
        if stats_lines:
            lines.append("")
            lines.append(f"## {os.path.basename(program)} stats (stats=true, first three runs)")
            lines.extend(stats_lines[:3 * len([c for c in cells if c.program == program])])
    text = "\n".join(lines)
    print(text)
    if args.out:
        with open(args.out, "w") as handle:
            handle.write(text + "\n")
    if args.json:
        payload = {
            "header": header,
            "load": {"begin": load_begin, "mid": load_mid, "end": load_end},
            "equivalence": equivalence,
            "runs": args.runs,
            "clusters": args.clusters,
            "camel_flags": camel_flags,
            "pass_params": list(args.pass_param),
            "cells": [
                {
                    "program": cell.program,
                    "build": cell.build,
                    "config": cell.config.label,
                    "samples": [asdict(sample) for sample in cell.samples],
                }
                for cell in cells
            ],
        }
        with open(args.json, "w") as handle:
            json.dump(payload, handle, indent=1)
    if reasons:
        print("verdict=不可比", file=sys.stderr)
    status = 0
    for program in programs:
        digests = {
            s.digest
            for c in cells
            if c.program == program
            for s in c.samples
            if s.exit == 0 and not s.warm
        }
        if len(digests) > 1:
            print(f"OUTPUT DIFFERS in {program}: {sorted(digests)}", file=sys.stderr)
            status = 2
        if any(
            s.exit != 0
            for c in cells
            if c.program == program
            for s in c.samples
            if not s.warm
        ):
            print(f"NONZERO EXIT in {program}", file=sys.stderr)
            status = status or 3
    return status


if __name__ == "__main__":
    sys.exit(main())