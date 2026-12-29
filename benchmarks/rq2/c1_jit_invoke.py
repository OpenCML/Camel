# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The H2 row of the RQ2 ablation, measured in one process and one window.

The row is the four sections of `four_stage.cml` -- read, scalar features, train, eval -- under the
cumulative configurations of design section 6.3, with the cumulative mark of each on the source:

    C0      std::macro std::fvm                        the four-section program as it is
    C1      std::macro jit::compile std::fvm           `#jit` above `section_scalar`: the pass
                                                       rewrites the marked call and the base VM runs
                                                       it, so C1 differs from C0 in the rewrite alone
    C1-jit  std::macro jit::compile 'std::jit hot_threshold=0'
                                                       the same rewrite with the JIT back end behind
                                                       it: the arm whose prepared version is read back
                                                       and whose `jit:exec` runs machine code. This is
                                                       not the paper's C1 -- the back end would become
                                                       part of the difference -- and it is kept beside
                                                       it so the reading that the operator was reached
                                                       is not lost
    C2      std::macro tiles::compile std::fvm         `#on(tiles::gpu(0))` above `logits` (the variant
                                                       `four_stage_check.py` writes)
    C3      the eval section exported to ONNX and run by ONNX Runtime

C0 and C1 are the pair this file is about: they alternate inside one process -- C0, C1, C0, C1, ...
for `--rounds` rounds -- because the two bars are compared to each other and to nothing else, and a
bar read in one window is not comparable with a bar read in another. Each round gets its own output
directory, so a round cannot read what another round left. The `C1-jit` arm is read in the same round
and against the same C0 bar: it is the control that shows the rewrite was reached, not a third bar
of its own.

What is read besides the walls (the readings that say the rewrite was reached):

    j       `std::jgir` after `jit::compile`: is there a `jit:exec` in the graph
    reuse   `-vv` at `invoke` on the `C1-jit` arm: lines of "reused its prepared version" (the count
            `invokeReuseCount` keeps), so a round that compiled but never read a prepared version is
            not a reading. The count is a fact of the JIT back end, which is why the arm that carries
            the back end is the one asked for it; the paper's C1 runs the base VM and has no such count
    refused any `JitExecHasNoKernel` on that arm: the operator refusing to run is not the operator
            being slow

`/proc/loadavg` is sampled at the start, before and after every section, and at the end, and the
window is judged by the first and last sample and by the peak among them (`--max-delta`, `--max-peak`):
a window that moved is a void window, and the file exits non-zero saying so rather than printing
numbers nobody may use.

C2 and C3 are read in the same window, after the rounds: their bars belong to the same row, and a
segment that could not be measured is reported as such and exits non-zero instead of being left out
or filled with something else.

    python3 benchmarks/rq2/c1_jit_invoke.py --camel <camel> --out <dir> [--rounds 4] [--steps 200]

Writes under --out: `h2_row.csv`, `h2_row.json`, `logs/`, and the outputs of every run.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Dict, List, Optional, Tuple

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import four_stage_check as fs  # noqa: E402
from four_stage_check import (  # noqa: E402
    CONFIGS,
    PROGRAM,
    STAGES,
    camel_env,
    compare_dirs,
    section_values,
    variant_source,
)
from make_data import generate as generate_data  # noqa: E402

# The section the `#jit` mark goes above: `section_scalar` computes the standardized features, and the
# design puts `#jit` on the scalar feature work and `#on(tiles::gpu(0))` on the small network
# (`#on(tiles::gpu(0))` is written on `logits` by the C2 variant; `four_stage.cml#logits` says
# "by nothing else").
SCALAR_HEAD = "func section_scalar(dir: string, out: string) => int sync {"

ARMS: Dict[str, dict] = {
    "C0": {"passes": ["std::macro", "std::fvm"], "jit": False},
    # The paper's C1: the `#jit` call is rewritten and the base VM runs what is left, so the only
    # difference from C0 is the rewrite.
    "C1": {"passes": ["std::macro", "jit::compile", "std::fvm"], "jit": True},
    # The control beside it: the same rewrite with the JIT back end, whose prepared version and
    # machine-code path are what the reading of "was the operator reached" is taken from.
    "C1-jit": {
        "passes": ["std::macro", "jit::compile", "std::jit hot_threshold=0"],
        "jit": True,
    },
}

# Walls of the runs, by the log file they wrote. `run` here is the one `four_stage_check.run_c3`
# drives too: the module's own `run` is replaced below, so the C3 export's wall is read from the same
# table as everything else.
WALL: Dict[str, float] = {}


def load_unit() -> str:
    """The name of the quantity `loadavg` reads on this platform, printed with the window it judged."""
    return "busy*logical(1.5s)" if sys.platform == "win32" else "loadavg1m"


def loadavg() -> float:
    """The machine's load at this instant, in the unit the window is judged in.

    On Linux that is the kernel's 1-minute average. Windows has no such number, so the same quantity
    is built the way it is defined: the busy fraction of the machine over a short interval, times the
    number of logical processors -- "how many processors' worth of work are running", which is what a
    1-minute average of the run queue answers on the other platform. The reading page names which one
    it carries, because the two are not the same measurement even when the number is comparable.
    """
    if sys.platform == "win32":
        return _windows_load()
    return float(Path("/proc/loadavg").read_text().split()[0])


def _windows_load() -> float:
    """Busy fraction x logical processors, read from `GetSystemTimes` over ~1.5 s."""
    import ctypes

    class FileTime(ctypes.Structure):
        _fields_ = [
            ("low", ctypes.c_uint32),
            ("high", ctypes.c_uint32),
        ]

        def value(self) -> int:
            return (self.high << 32) | self.low

    kernel32 = ctypes.windll.kernel32

    def read() -> Tuple[int, int, int]:
        idle, kernel, user = FileTime(), FileTime(), FileTime()
        if not kernel32.GetSystemTimes(
            ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user)
        ):
            raise OSError("GetSystemTimes failed")
        return idle.value(), kernel.value(), user.value()

    idle0, kernel0, user0 = read()
    # Over one and a half seconds: the reading's own short bursts (a C3 export, a python start) are
    # part of what the machine is doing too, and a fifth of a second reports them as a moved window.
    time.sleep(1.5)
    idle1, kernel1, user1 = read()
    idle = idle1 - idle0
    kernel = kernel1 - kernel0
    user = user1 - user0
    total = kernel + user
    if total <= 0:
        return 0.0
    busy = max(0.0, min(1.0, 1.0 - (idle / float(total))))
    return busy * float(os.cpu_count() or 1)


def jit_variant_source(out_dir: Path) -> Path:
    """The four-section program with `#jit` above `section_scalar`; the source itself otherwise."""
    text = PROGRAM.read_text()
    if text.count(SCALAR_HEAD) != 1:
        raise SystemExit(
            f"c1_jit_invoke: `section_scalar` is no longer the one place to mark ({text.count(SCALAR_HEAD)} hits)"
        )
    out_dir.mkdir(parents=True, exist_ok=True)
    path = out_dir / "four_stage_jit.cml"
    path.write_text(text.replace(SCALAR_HEAD, f"#jit\n{SCALAR_HEAD}"))
    return path


def run(cmd: List[str], env: Dict[str, str], log: Path, timeout: int = 1800) -> Tuple[int, str, str]:
    """One child, its wall, and the log that keeps the command, the environment and both streams."""
    start = time.perf_counter()
    # On Windows the priority is raised the only way a child can be given it -- at creation -- and the
    # core is not named here: the runner that started this file was pinned before this process existed,
    # so every child inherits that one core (`chosen_core` reads it back for the reading). On Linux the
    # prefix carries both (`binding`).
    creationflags = getattr(subprocess, "HIGH_PRIORITY_CLASS", 0) if sys.platform == "win32" else 0
    proc = subprocess.run(
        cmd,
        env=env,
        capture_output=True,
        text=True,
        timeout=timeout,
        cwd=fs.BENCH,
        creationflags=creationflags,
    )
    wall_ms = (time.perf_counter() - start) * 1000.0
    log.parent.mkdir(parents=True, exist_ok=True)
    shown = {k: v for k, v in sorted(env.items()) if k.startswith("CAMEL_RQ2") or k == "CAMEL_HOME"}
    log.write_text(
        f"# cmd: {' '.join(cmd)}\n# env: {json.dumps(shown)}\n# exit: {proc.returncode}\n"
        f"# wall_ms: {wall_ms:.3f}\n"
        f"# ---- stdout ----\n{proc.stdout}\n# ---- stderr ----\n{proc.stderr}"
    )
    WALL[str(log)] = wall_ms
    return proc.returncode, proc.stdout, proc.stderr


# `four_stage_check.run_c3` measures the export through this name; wiring it here keeps the C3 export's
# wall in `WALL` instead of in a second bookkeeping of the same runs.
fs.run = run


def binding(core: Optional[int]) -> Tuple[List[str], str]:
    """The prefix every child runs under, and the words that describe it.

    Pinning and a raised priority are the window's conditions (a reading taken while the process is
    moved between cores or deprioritised is a reading of the scheduler), so each is used when the
    machine allows it and the reading says which ones were used. A refused `nice` is not an error: the
    reading then says the priority was the default one, which is a fact about the numbers.
    """
    if sys.platform == "win32":
        # No `taskset` and no `nice` on this platform: the core is the one this process inherited from
        # the runner that was pinned before it started (`chosen_core`), and the priority is raised per
        # child at creation (`run`). Both are recorded as what they are, not as the Linux words.
        inherited = "one core (inherited)" if core is not None else "all cores"
        described = f"core={core if core is not None else 'none'} taskset=no (affinity {inherited}) nice=no (children created HIGH_PRIORITY_CLASS)"
        return [], described
    prefix: List[str] = []
    taskset = shutil_which("taskset")
    if core is not None and taskset:
        prefix += [taskset, "-c", str(core)]
    nice = shutil_which("nice")
    nice_used = False
    if nice:
        probe = subprocess.run([nice, "-n", "-5", "true"], capture_output=True, text=True)
        if probe.returncode == 0:
            prefix += [nice, "-n", "-5"]
            nice_used = True
    described = f"core={core if core is not None else 'none'} taskset={'yes' if taskset and core is not None else 'no'} nice={'yes (n -5)' if nice_used else 'no (default)'}"
    return prefix, described


def shutil_which(name: str) -> Optional[str]:
    from shutil import which

    return which(name)


def chosen_core() -> Optional[int]:
    """The core every child runs on, as this process sees it: one core for every child, and the reading
    says which. On Linux the affinity set is read from the kernel; on Windows it is read back from the
    process's own mask, which the runner set before this file started (a mask of one bit is a pinned
    run; a wider mask is not, and then there is no core to name)."""
    try:
        affinity = sorted(os.sched_getaffinity(0))
        return affinity[-1] if affinity else None
    except (AttributeError, OSError):
        pass
    if sys.platform == "win32":
        try:
            import ctypes

            mask = ctypes.c_size_t()
            system = ctypes.c_size_t()
            kernel32 = ctypes.windll.kernel32
            # The handles are pointers: without the types ctypes truncates `GetCurrentProcess`'s
            # pseudo-handle to a 32-bit int and the call fails on a 64-bit build.
            kernel32.GetCurrentProcess.restype = ctypes.c_void_p
            kernel32.GetProcessAffinityMask.argtypes = [
                ctypes.c_void_p,
                ctypes.POINTER(ctypes.c_size_t),
                ctypes.POINTER(ctypes.c_size_t),
            ]
            kernel32.GetProcessAffinityMask.restype = ctypes.c_int
            if not kernel32.GetProcessAffinityMask(
                kernel32.GetCurrentProcess(), ctypes.byref(mask), ctypes.byref(system)
            ):
                return None
            bits = [i for i in range(64) if (mask.value >> i) & 1]
            return bits[0] if len(bits) == 1 else None
        except Exception:
            return None
    return None


def arm_stages(
    camel: Path,
    program: Path,
    name: str,
    passes: List[str],
    out: Path,
    data: Path,
    logs: Path,
    prefix: List[str],
    extra: Dict[str, str],
    marker: str,
    round_no: Optional[int],
) -> Dict[str, dict]:
    """The four sections as four processes over one fresh output directory, watched one by one."""
    out.mkdir(parents=True, exist_ok=True)
    results: Dict[str, dict] = {}
    for stage in STAGES:
        env = camel_env(camel, data, out, stage, extra)
        log = logs / f"{marker.lower()}{round_no if round_no is not None else ''}_{name}_{stage}.log"
        code, stdout, stderr = run(prefix + [str(camel), str(program), *passes], env, log)
        values = section_values(stdout)
        results[stage] = {"exit": code, "values": values, "wall_ms": WALL[str(log)]}
        where = f"{marker} {round_no} {name} {stage}" if round_no is not None else f"{marker} {stage}"
        print(f"{where} wall_ms={WALL[str(log)]:.2f} values={values or '-'} exit={code}")
        if code != 0:
            reason = (stderr or stdout).strip().splitlines()
            print(f"{where} failed: {reason[0][:200] if reason else 'no output'}")
    return results


def graph_reading(
    camel: Path,
    program: Path,
    data: Path,
    out: Path,
    logs: Path,
    prefix: List[str],
    extra: Dict[str, str],
    round_no: int,
) -> Tuple[str, int, int]:
    """Whether `jit:exec` is in the graph after the pass, and how many prepared versions were read.

    The graph dump is the authority for the operator being there (`std::jgir`, the JSON GIR of the
    rewritten graph); the `-vv` run is the authority for the fast VM's own count of a prepared version
    read back at `invoke` -- `-vv` does not print the operator's label, so the two readings are taken
    from the two instruments that do print what they are asked about.
    """
    dump_log = logs / f"round{round_no}_C1_graph.log"
    code, stdout, _ = run(
        prefix + [str(camel), str(program), "std::macro", "jit::compile", "std::jgir", "std::nop"],
        camel_env(camel, data, out / "graph", "scalar", extra),
        dump_log,
    )
    execs = stdout.count('"label": "jit:exec"')
    jit_exec = "yes" if code == 0 and execs >= 1 else "no"

    vv_out = out / f"round{round_no}_vv"
    vv_out.mkdir(parents=True, exist_ok=True)
    vv_log = logs / f"round{round_no}_C1-vv.log"
    code, stdout, stderr = run(
        prefix + [str(camel), "-vv", str(program), *ARMS["C1-jit"]["passes"]],
        camel_env(camel, data, vv_out, "scalar", extra),
        vv_log,
    )
    text = (stdout or "") + (stderr or "")
    reuse = text.count("reused its prepared version")
    refused = text.count("JitExecHasNoKernel")
    if code != 0 and reuse == 0:
        lines = text.strip().splitlines()
        print(f"C1_ROUND {round_no} read failed: {lines[0][:200] if lines else 'no output'}")
    return jit_exec, reuse, refused


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--camel", required=True, help="path of the camel binary")
    ap.add_argument("--out", required=True, help="directory for the CSVs, the logs and the outputs")
    ap.add_argument("--rounds", type=int, default=4, help="pairs of C0, C1 rounds (default 4)")
    ap.add_argument("--steps", type=int, default=None, help="CAMEL_RQ2_STEPS for every run (default: the program's)")
    ap.add_argument("--seed", type=int, default=None, help="regenerate the data with this seed")
    ap.add_argument("--core", type=int, default=None, help="core to pin every child to (default: the highest one allowed)")
    ap.add_argument("--max-delta", type=float, default=4.0, help="largest |end - start| loadavg a window may show (default 4.0)")
    ap.add_argument("--max-peak", type=float, default=25.0, help="largest loadavg a window may show (default 25.0)")
    args = ap.parse_args()

    camel = Path(args.camel).resolve()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    logs = out / "logs"
    rounds = max(1, args.rounds)

    extra: Dict[str, str] = {}
    if args.steps is not None:
        extra["CAMEL_RQ2_STEPS"] = str(args.steps)
    data = generate_data(args.seed) if args.seed is not None else generate_data()
    print(f"[rq2] data: {data}")

    programs = {
        "C0": variant_source(False, out / "src_C0"),
        "C1": jit_variant_source(out / "src_C1"),
    }
    # The `C1-jit` arm runs the same rewritten source; only the back end after the rewrite differs.
    programs["C1-jit"] = programs["C1"]
    print(f"C1_SETUP rounds={rounds} steps={args.steps if args.steps is not None else 'program default'}")
    print(f"C1_SETUP program_C1={programs['C1'].name} jit_mark=section_scalar passes_C1={' '.join(ARMS['C1']['passes'])}")
    print(f"C1_SETUP passes_C1-jit={' '.join(ARMS['C1-jit']['passes'])}")

    core = args.core if args.core is not None else chosen_core()
    prefix, described = binding(core)
    print(f"C1_BINDING {described}")

    problems: List[str] = []
    samples: List[Tuple[str, float]] = []

    def sample(label: str) -> float:
        value = loadavg()
        samples.append((label, value))
        return value

    started_at = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    start_load = sample("start")

    rows: List[dict] = []
    rounds_read: List[dict] = []
    for round_no in range(1, rounds + 1):
        sample(f"round{round_no}/start")
        arms: Dict[str, Dict[str, dict]] = {}
        for name in ("C0", "C1", "C1-jit"):
            sample(f"round{round_no}/{name}/start")
            arm_out = out / f"round{round_no}" / name
            arms[name] = arm_stages(
                camel, programs[name], name, ARMS[name]["passes"], arm_out, data, logs, prefix, extra,
                marker="C1_ROUND", round_no=round_no,
            )
            sample(f"round{round_no}/{name}/end")
            for stage, result in arms[name].items():
                rows.append(
                    {
                        "round": round_no,
                        "config": name,
                        "stage": stage,
                        "wall_ms": f"{result['wall_ms']:.3f}",
                        "exit": result["exit"],
                        "values": result["values"],
                    }
                )
                if result["exit"] != 0:
                    problems.append(f"round {round_no}: {name} {stage} exited {result['exit']}")
        params_status, params_worst = compare_dirs(
            out / f"round{round_no}" / "C0" / "params",
            out / f"round{round_no}" / "C1" / "params",
            ["w1.npy", "b1.npy", "w2.npy", "b2.npy"],
        )
        logits_status, logits_worst = compare_dirs(
            out / f"round{round_no}" / "C0", out / f"round{round_no}" / "C1", ["logits.npy"]
        )
        print(
            f"C1_ROUND {round_no} consistent params_vs_C0={params_status} max_abs_diff={params_worst:.3e} "
            f"logits_vs_C0={logits_status} max_abs_diff={logits_worst:.3e}"
        )
        if params_status != "same" or logits_status != "same":
            problems.append(f"round {round_no}: the arms disagree ({params_status}, {logits_status})")

        # The control arm has to hand back the same numbers as C0 too: a back end that answered
        # differently would make its walls a reading of another program.
        ctrl_params, ctrl_params_worst = compare_dirs(
            out / f"round{round_no}" / "C0" / "params",
            out / f"round{round_no}" / "C1-jit" / "params",
            ["w1.npy", "b1.npy", "w2.npy", "b2.npy"],
        )
        ctrl_logits, ctrl_logits_worst = compare_dirs(
            out / f"round{round_no}" / "C0", out / f"round{round_no}" / "C1-jit", ["logits.npy"]
        )
        print(
            f"C1_ROUND {round_no} control params_vs_C0={ctrl_params} max_abs_diff={ctrl_params_worst:.3e} "
            f"logits_vs_C0={ctrl_logits} max_abs_diff={ctrl_logits_worst:.3e}"
        )
        if ctrl_params != "same" or ctrl_logits != "same":
            problems.append(
                f"round {round_no}: the C1-jit arm disagrees with C0 ({ctrl_params}, {ctrl_logits})"
            )

        jit_exec, reuse, refused = graph_reading(camel, programs["C1"], data, out, logs, prefix, extra, round_no)
        print(f"C1_INVOKE {round_no} reuse={reuse} refused={refused} jit_exec={jit_exec}")
        if jit_exec != "yes":
            problems.append(f"round {round_no}: no `jit:exec` in the graph after `jit::compile`")
        if reuse < 1:
            problems.append(f"round {round_no}: no prepared version was read back (`reuse=0`)")
        if refused != 0:
            problems.append(f"round {round_no}: `jit:exec` refused {refused} time(s) (`JitExecHasNoKernel`)")
        rounds_read.append(
            {
                "round": round_no,
                "jit_exec": jit_exec,
                "reuse": reuse,
                "refused": refused,
                # The judgement itself, not only the sentence it was printed in: the page that quotes
                # this round reads the comparison here, so the JSON is enough to write it.
                "params_vs_C0": params_status,
                "params_max_abs_diff": params_worst,
                "logits_vs_C0": logits_status,
                "logits_max_abs_diff": logits_worst,
            }
        )
        sample(f"round{round_no}/end")

    # ---- C2: the same four sections, `#on(tiles::gpu(0))` on `logits`, `tiles::compile` in the pipeline ----
    c2_src = variant_source(True, out / "src_C2")
    c2_out = out / "C2"
    sample("C2/start")
    c2 = arm_stages(
        camel, c2_src, "C2", CONFIGS["C2"]["passes"], c2_out, data, logs, prefix, extra,
        marker="C2_SEGMENTS", round_no=None,
    )
    sample("C2/end")
    for stage, result in c2.items():
        rows.append(
            {
                "round": 0,
                "config": "C2",
                "stage": stage,
                "wall_ms": f"{result['wall_ms']:.3f}",
                "exit": result["exit"],
                "values": result["values"],
            }
        )
    c2_ok = all(result["exit"] == 0 for result in c2.values())
    if c2_ok:
        params_status, params_worst = compare_dirs(
            out / "round1" / "C0" / "params", c2_out / "params", ["w1.npy", "b1.npy", "w2.npy", "b2.npy"]
        )
        logits_status, logits_worst = compare_dirs(out / "round1" / "C0", c2_out, ["logits.npy"])
        print(
            f"C2_SEGMENTS consistent params_vs_C0={params_status} max_abs_diff={params_worst:.3e} "
            f"logits_vs_C0={logits_status} max_abs_diff={logits_worst:.3e}"
        )
        if params_status != "same" or logits_status != "same":
            problems.append(f"C2: the arm disagrees with C0 ({params_status}, {logits_status})")
        c2_compare = {
            "params_vs_C0": params_status,
            "params_max_abs_diff": params_worst,
            "logits_vs_C0": logits_status,
            "logits_max_abs_diff": logits_worst,
        }
    else:
        failed = [stage for stage, result in c2.items() if result["exit"] != 0]
        line = f"C2 could not be measured: section(s) {', '.join(failed)} did not exit 0"
        print(f"C2_SEGMENTS status=not_measured reason={line}")
        print(line, file=sys.stderr)
        problems.append(line)
        c2_compare = None

    # ---- C3: the eval section exported to ONNX and run by ONNX Runtime ---------------------------
    sample("C3/start")
    c3_start = time.perf_counter()
    c3 = fs.run_c3(camel, out / "round1" / "C0", data, logs, out / "round1" / "C0" / "logits.npy")
    c3_wall = (time.perf_counter() - c3_start) * 1000.0
    sample("C3/end")
    c3_ok = c3["exit"] == 0 and "logits_vs_C0=" in c3["values"]
    if c3_ok:
        print(f"C3_SEGMENTS wall_ms={c3_wall:.2f} values={c3['values']} status=ok")
        rows.append({"round": 0, "config": "C3", "stage": "eval", "wall_ms": f"{c3_wall:.3f}", "exit": c3["exit"], "values": c3["values"]})
        if "logits_vs_C0=same" not in c3["values"]:
            problems.append(f"C3: the exported logits are not C0's ({c3['values']})")
    else:
        reason = c3["note"] or f"exit {c3['exit']}"
        print(f"C3_SEGMENTS wall_ms={c3_wall:.2f} status=not_measured reason={reason}")
        print(f"C3 could not be measured: {reason}", file=sys.stderr)
        problems.append(f"C3 could not be measured: {reason}")

    ended_at = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    end_load = sample("end")
    peak = max(value for _, value in samples)
    delta = abs(end_load - start_load)
    verdict = "ok" if delta <= args.max_delta and peak <= args.max_peak else "void"
    # The unit is part of the reading: on Linux this is the kernel's 1-minute load average; on Windows
    # it is the same question asked the only way that platform can answer it (busy fraction x logical
    # processors over 1.5 s -- `loadavg`). The thresholds are the window's, unchanged.
    print(
        f"C1_WINDOW start={start_load:.2f} end={end_load:.2f} delta={delta:.2f} peak={peak:.2f} "
        f"samples={len(samples)} unit={load_unit()} verdict={verdict} started={started_at} ended={ended_at}"
    )
    if verdict == "void":
        problems.append(
            f"the window moved (delta {delta:.2f}, peak {peak:.2f}): these walls are not a reading"
        )

    with (out / "h2_row.csv").open("w", newline="") as fh:
        fieldnames = ["round", "config", "stage", "wall_ms", "exit", "values"]
        writer = csv.DictWriter(fh, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow(row)
    (out / "h2_row.json").write_text(
        json.dumps(
            {
                "rounds": rounds,
                "steps": args.steps,
                "binding": described,
                "window": {
                    "start_load": start_load,
                    "end_load": end_load,
                    "delta": delta,
                    "peak": peak,
                    "samples": [{"where": where, "load1m": value} for where, value in samples],
                    "verdict": verdict,
                    "started": started_at,
                    "ended": ended_at,
                },
                "readings": rounds_read,
                "c2_measured": c2_ok,
                "c2_compare": c2_compare,
                "c3": {"measured": c3_ok, "wall_ms": f"{c3_wall:.3f}", "values": c3["values"], "note": c3["note"]},
                "rows": rows,
                "problems": problems,
            },
            indent=2,
        )
    )

    print(f"C1_SUMMARY rounds={rounds} stage_rows={len([r for r in rows if r['round']])} problems={len(problems)}")
    for problem in problems:
        print(f"C1_PROBLEM {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())