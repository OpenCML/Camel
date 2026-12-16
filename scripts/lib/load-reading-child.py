#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Run one command and print its wall time and peak resident memory as JSON.

The command's own process is measured, not the Python process that starts it. On Windows the
process handle is opened immediately and kept until after the process ends, because the peak
working set of a finished process can only be read through an open handle. On POSIX `wait4`
gives the peak resident set of this child, in the units the platform reports.
"""

import ctypes
import json
import os
import subprocess
import sys
import threading
import time


def open_process_query(pid):
    """A handle whose lifetime keeps the finished process's memory counters readable (Windows)."""
    if sys.platform != "win32":
        return None
    from ctypes import wintypes

    kernel32 = ctypes.windll.kernel32
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    return kernel32.OpenProcess(0x1000, False, pid)


def peak_working_set(handle):
    if handle is None:
        return None
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [
            ("cb", wintypes.DWORD),
            ("PageFaultCount", wintypes.DWORD),
            ("PeakWorkingSetSize", ctypes.c_size_t),
            ("WorkingSetSize", ctypes.c_size_t),
            ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
            ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
            ("PagefileUsage", ctypes.c_size_t),
            ("PeakPagefileUsage", ctypes.c_size_t),
        ]

    counters = Counters()
    counters.cb = ctypes.sizeof(Counters)
    if not ctypes.windll.psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
        return None
    return counters.PeakWorkingSetSize


def close_handle(handle):
    if handle is not None:
        ctypes.windll.kernel32.CloseHandle(handle)


def read_pipes(proc):
    """Read both pipes concurrently, so a child that writes a lot cannot block on a full pipe."""
    chunks = {}
    readers = [
        threading.Thread(target=lambda name=name, stream=stream: chunks.__setitem__(name, stream.read()))
        for name, stream in (("out", proc.stdout), ("err", proc.stderr))
    ]
    for reader in readers:
        reader.start()
    return readers, chunks


def run(argv, timeout_ms):
    started = time.perf_counter()
    timed_out = False
    handle = None
    readers = None
    chunks = {}
    proc = None
    try:
        proc = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if sys.platform == "win32":
            handle = open_process_query(proc.pid)

        if os.name == "posix":
            readers, chunks = read_pipes(proc)
            deadline = None if timeout_ms is None else time.monotonic() + timeout_ms / 1000.0
            while True:
                pid, status, usage = os.wait4(proc.pid, os.WNOHANG)
                if pid:
                    break
                if deadline is not None and time.monotonic() > deadline:
                    proc.kill()
                    pid, status, usage = os.wait4(proc.pid, 0)
                    timed_out = True
                    break
                time.sleep(0.005)
            ended = time.perf_counter()
            for reader in readers:
                reader.join()
            proc.returncode = os.waitstatus_to_exitcode(status)
            peak = None if timed_out else int(usage.ru_maxrss) * (1 if sys.platform == "darwin" else 1024)
            cpu_ms = None if timed_out else (usage.ru_utime + usage.ru_stime) * 1000.0
        else:
            try:
                out, err = proc.communicate(timeout=None if timeout_ms is None else timeout_ms / 1000.0)
            except subprocess.TimeoutExpired:
                proc.kill()
                out, err = proc.communicate()
                timed_out = True
            ended = time.perf_counter()
            chunks = {"out": out, "err": err}
            peak = peak_working_set(handle)
            cpu_ms = None
        wall_ms = (ended - started) * 1000.0
    except OSError as error:
        if proc is not None:
            try:
                proc.kill()
                proc.wait(timeout=5)
            except Exception:
                pass
        if readers is not None:
            for reader in readers:
                reader.join()
        return {"error": str(error), "exit": None, "wall_ms": None, "peak_bytes": None}
    finally:
        if readers is not None:
            for reader in readers:
                reader.join()
        if handle is not None:
            close_handle(handle)

    out = chunks.get("out", b"")
    err = chunks.get("err", b"")
    result = {
        "exit": proc.returncode,
        "wall_ms": wall_ms,
        "cpu_ms": cpu_ms,
        "peak_bytes": peak,
        "stdout": out.decode("utf-8", "replace") if proc.returncode != 0 or timed_out else "",
        "stderr": err.decode("utf-8", "replace") if proc.returncode != 0 or timed_out else "",
    }
    if timed_out:
        result["error"] = f"timed out after {timeout_ms} ms"
    return result


def main():
    argv = sys.argv[1:]
    timeout_ms = None
    if argv[:1] == ["--timeout-ms"]:
        if len(argv) < 3:
            print(json.dumps({"error": "--timeout-ms needs a value and a command", "exit": None, "wall_ms": None, "peak_bytes": None}))
            return 2
        try:
            timeout_ms = int(argv[1])
        except ValueError:
            print(json.dumps({"error": "--timeout-ms wants an integer", "exit": None, "wall_ms": None, "peak_bytes": None}))
            return 2
        argv = argv[2:]
    if argv[:1] == ["--"]:
        argv = argv[1:]
    if not argv:
        print(json.dumps({"error": "a command is required after --", "exit": None, "wall_ms": None, "peak_bytes": None}))
        return 2

    result = run(argv, timeout_ms)
    print(json.dumps(result, ensure_ascii=False))
    if result.get("error"):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())