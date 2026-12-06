#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Retired: this file's measurement engine is now `prl_timing.py` beside it, which merged it with
`run.sh`, `internal/tools/prl-timing.ps1` and `internal/tools/prl-window.ps1`. This shim stays so an
older command line still runs, and it forwards every argument to the one instrument."""

import os
import runpy
import sys

if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    target = os.path.join(here, "prl_timing.py")
    print(f"prl_bench.py is retired: running {target}", file=sys.stderr)
    sys.argv[0] = target
    runpy.run_path(target, run_name="__main__")
