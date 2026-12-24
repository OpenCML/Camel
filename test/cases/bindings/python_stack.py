#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""A Camel recursion on a Python thread of a named stack: the diagnostic, not a crash.

The Python binding runs the module on the thread that calls it (`src/bindings/python/module.cpp`),
so the native stack the runtime reads is the calling thread's. The cases name the stack the host
asks for: 1024 KiB, the small host stack, and 8192 KiB, the stack a `std::prl` worker has under a
host. Windows is the platform that makes the small case the sharp one: the thread it gives for a
1 MiB request there is 1984 KiB (the same size `python.exe`'s main thread has, measured), and the
Windows SEH dispatch unwinds a fault on the stack below the frame that raised it, so the guard
must leave room for the frames it let through to unwind, not only for the diagnostic itself
(`src/kernel/execute/limits.cpp#stackReserve`).

`dive(1000000)` is a recursion of the default limit (1000 open calls): the call is not a tail
call, so each level stays open and nests on the native stack. On the small stack the native stack
guard meets it before the count; the 8 MiB stack stops at the count on Unix and at the guard on
Windows (the rule keeps part of it for the unwind). Either way the run must come back as a
`RuntimeDiag::MaxRecursionDepthExceeded` diagnostic and the process must survive: no end of the
process by the stack overflow is the answer this case refuses. Before the reserve followed the
stack, a 1984 KiB Windows thread whose guard tripped with 382 KiB left ended the process with
0xC00000FD.

    python3 test/cases/bindings/python_stack.py 1024
    python3 test/cases/bindings/python_stack.py 8192
"""

import os
import re
import sys
import threading
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

sys.path.insert(0, str(REPO / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

EXE, ARGV = camel_from_argv(REPO)
INSTALL = str(Path(EXE).resolve().parents[1])

# The package is a source tree, not a build product; see python_binding.py.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))
os.environ["CAMEL_HOME"] = INSTALL

import camel  # noqa: E402

GUARD = re.compile(r"\((\d+) open calls: the native stack of the thread, (\d+) KiB, is full\)")
COUNT = "(1000) exceeded"


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


def main():
    stack_kib = int(ARGV[0]) if ARGV else 1024
    stack_bytes = stack_kib * 1024
    module = camel.load(str(CASES / "python_stack.cml"))
    outcome = {}

    def body():
        try:
            module.dive(1000000)
            outcome["text"] = "returned"
        except camel.CamelError as failure:
            outcome["kind"] = type(failure).__name__
            outcome["name"] = failure.name
            outcome["message"] = failure.message

    # The thread's stack is the one the runtime reads for the thread that calls the module; the
    # module itself is already compiled, on the main thread.
    previous = threading.stack_size(stack_bytes)
    try:
        thread = threading.Thread(target=body, name=f"camel-stack-{stack_kib}kib")
        thread.start()
    finally:
        threading.stack_size(previous)
    thread.join()

    text = outcome.get("text")
    check(text is None, f"the recursion came back instead of stopping: {text}")
    check(
        "MaxRecursionDepthExceeded" in outcome.get("name", ""),
        f"the diagnostic is a recursion limit, not {outcome.get('kind')} {outcome.get('name')}",
    )
    message = outcome.get("message", "")
    guard = GUARD.search(message)
    count = COUNT in message
    check(
        guard is not None or count,
        f"the message is the recursion limit's (the count, or the native stack guard): {message}",
    )
    if guard is not None:
        open_calls = int(guard.group(1))
        thread_kib = int(guard.group(2))
        check(
            open_calls < 1000,
            f"the guard stops the recursion before the count limit does: {open_calls} open calls",
        )
    else:
        # The count limit comes first: the stack has room for the whole default recursion, and
        # its message names no stack size, so the case reports none.
        open_calls = 1000
        thread_kib = 0
    if stack_kib == 1024:
        # The small host stack: the guard must stop this recursion (it nests one fvm activation
        # per open call, so the count cannot come first on a stack this small).
        check(
            guard is not None,
            f"the small stack is stopped by its native stack guard: {message}",
        )
    # On Windows the guard reports the stack the host actually gave the thread, which for a
    # 1 MiB request is larger than the request. The case pins the stop, not a size.
    if os.name == "nt" and stack_kib == 8192:
        check(
            guard is not None,
            f"an 8 MiB Windows stack keeps part of itself for the unwind and the guard stops "
            f"the recursion: {message}",
        )
    if guard is not None:
        print(f"stack: {stack_kib} KiB asked, {thread_kib} KiB reported; stopped at {open_calls} "
              f"open calls")
    else:
        print(f"stack: {stack_kib} KiB asked, stopped at {open_calls} open calls, the count first")
    print(f"stopped: {outcome['name']}: {message}")
    print("python stack: PASS")


if __name__ == "__main__":
    main()
