#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Startup sampling: a new instrument, and this file is its definition.

The 2026-11-30 reading page measured a process's startup with an external script that
gdb stopped at `main`, waited 0-45 ms, then sent SIGINT and took a 45-frame backtrace,
300 times.  That script never landed, so the reading could not be repeated.  This one is
written to the same shape, and the two numbers it reports are defined here, not carried
over:

  * `at-main` -- the wall time from the driver's `spawn` to gdb reporting the stop at
    `main`, minus what the same gdb batch costs on a program that does nothing (`/bin/true`).
    Repeated `--repeats` times; reported as the minimum (the page's "lower bound") and the
    median.  It is a lower bound on startup: the process is already at `main`, and nothing
    of the program has run.
  * `in-user-code` -- the share of `--samples` runs whose interrupted thread is inside the
    camel binary rather than the loader, libc or the kernel: the driver waits a uniformly
    random 0-45 ms after spawn, sends SIGINT, and gdb prints 45 frames; the innermost frame
    decides.

A reading is taken only when the 1-minute load average is at or below `--max-load` (8 by
default): a loaded host is a different machine, and the page's own numbers were read on an
idle one.  With `--smoke` the load gate is skipped and the numbers are printed with a
`SMOKE` marker: useful to see the instrument work, never to quote.

    python3 internal/tools/startup-samples.py --camel <tree>/out/latest/bin/camel \\
        --case test/cases/smoke/core/fib10.cml --repeats 30 --samples 300
"""

import argparse
import os
import random
import re
import shutil
import subprocess
import sys
import time

FRAME_RE = re.compile(r"^#(\d+)\s+(?:0x[0-9a-f]+ in )?([^()\s]+)")
GDB_BATCH = ("-batch", "-nx", "-q")


def gdb_available():
    return shutil.which("gdb") is not None


def load1():
    with open("/proc/loadavg", "r", encoding="utf-8") as handle:
        return float(handle.read().split()[0])


def run_gdb(args, timeout):
    """One gdb batch; returns (elapsed seconds, stdout, return code)."""
    started = time.monotonic()
    try:
        done = subprocess.run(["gdb", *GDB_BATCH, *args], capture_output=True,
                              text=True, timeout=timeout)
        code, out = done.returncode, done.stdout + done.stderr
    except subprocess.TimeoutExpired:
        code, out = 124, ""
    return time.monotonic() - started, out, code


def baseline(camel, case, timeout):
    """gdb's own cost: the same batch on /bin/true, which has nothing to start."""
    took, _, _ = run_gdb(["-ex", "set confirm off", "-ex", "break main",
                          "-ex", "run", "--args", "/bin/true"], timeout)
    return took


def at_main(camel, case, passes, repeats, timeout):
    """Time from spawn to the stop at `main`, over `--repeats` runs."""
    times = []
    for _ in range(repeats):
        took, out, _ = run_gdb(["-ex", "set confirm off", "-ex", "break main",
                                "-ex", "run", "-ex", "kill", "--args", camel, case, *passes],
                               timeout)
        if "Breakpoint 1" in out:
            times.append(took)
    return times


def frame_of(out):
    """The innermost frame gdb printed, and whether it is inside the camel binary."""
    for line in out.splitlines():
        match = FRAME_RE.match(line.strip())
        if match:
            function = match.group(2)
            # gdb names a frame in the program as a plain symbol, and a frame in the
            # loader or libc with a file path or `__` prefix; `camel::` and `main` are
            # the program's own.
            return function, (function.startswith("camel::") or function in ("main", "_start")
                              or ".cml" in function)
    return "", False


def in_user_code(camel, case, passes, samples, timeout):
    """Random-moment samples: where the process is 0-45 ms after it started."""
    landed = 0
    seen = {}
    for _ in range(samples):
        delay = random.uniform(0.0, 0.045)
        process = subprocess.Popen(
            ["gdb", *GDB_BATCH, "-ex", "set confirm off", "-ex", "set pagination off",
             "-ex", "handle SIGINT stop", "-ex", "run", "-ex", "bt 45", "-ex", "kill",
             "--args", camel, case, *passes],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            start_new_session=True)
        time.sleep(delay)
        # The stop must come from us, not from a breakpoint: SIGINT is what puts the
        # thread wherever it happens to be, which is the point of the sample. It goes to
        # gdb's whole session, so gdb sees it as the interrupt and the program stops where
        # it is, instead of the driver killing the process under the debugger.
        # The signal goes to the *inferior*, not to gdb: gdb here is Python-enabled, and a
        # SIGINT to its own process interrupts that interpreter instead of stopping the
        # program.  The child is what must stop wherever it is.
        kids = subprocess.run(["pgrep", "-P", str(process.pid)], capture_output=True,
                              text=True).stdout.split()
        for kid in kids:
            try:
                os.kill(int(kid), 2)
            except (ProcessLookupError, ValueError):
                pass
        try:
            out = process.communicate(timeout=timeout)[0]
        except subprocess.TimeoutExpired:
            process.kill()
            continue
        function, user = frame_of(out)
        if function:
            seen[function] = seen.get(function, 0) + 1
        landed += 1 if user else 0
    return landed, samples, seen


def main():
    parser = argparse.ArgumentParser(description="Startup sampling (new instrument).")
    parser.add_argument("--camel", required=True)
    parser.add_argument("--case", required=True)
    parser.add_argument("--args", nargs="*", default=["std::nop"])
    parser.add_argument("--repeats", type=int, default=30)
    parser.add_argument("--samples", type=int, default=300)
    parser.add_argument("--max-load", type=float, default=8.0)
    parser.add_argument("--timeout", type=float, default=60.0)
    parser.add_argument("--smoke", action="store_true",
                        help="skip the load gate; the numbers are marked SMOKE")
    args = parser.parse_args()

    if not gdb_available():
        print("startup-samples: no gdb on this host")
        return 2
    load = load1()
    if load > args.max_load and not args.smoke:
        print(f"startup-samples: load {load:.2f} > {args.max_load:.2f}; not a window, "
              f"no reading taken (a loaded host is a different machine)")
        return 3

    mark = "SMOKE" if args.smoke else "READING"
    base = baseline(args.camel, args.case, args.timeout)
    times = at_main(args.camel, args.case, args.args, args.repeats, args.timeout)
    landed, total, seen = in_user_code(args.camel, args.case, args.args, args.samples,
                                       args.timeout)
    if not times:
        print(f"{mark}: gdb never stopped at main ({load=:.2f})")
        return 4
    times = sorted(t * 1000.0 - base * 1000.0 for t in times)
    median = times[len(times) // 2]
    print(f"{mark} load {load:.2f}")
    print(f"at-main  min {times[0]:.1f} ms   median {median:.1f} ms   "
          f"(n={len(times)}, gdb baseline {base * 1000.0:.1f} ms subtracted)")
    print(f"in-user-code  {landed}/{total}   {100.0 * landed / total:.0f}%")
    top = sorted(seen.items(), key=lambda item: -item[1])[:8]
    for function, count in top:
        print(f"    {count:4d}  {function}")
    return 0


if __name__ == "__main__":
    sys.exit(main())