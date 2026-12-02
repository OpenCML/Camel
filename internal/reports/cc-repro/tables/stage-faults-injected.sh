#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# stage-faults-injected.sh -- the sh entry to tables/stage-faults-injected.ps1. It hands the whole argument list to that script: one
# implementation, so the two entries cannot drift. Identity is the ps1's -- revision + dirty + footprint (a
# dirty tree is refused, and the exe sha256 is a note beside it, not the identity).
#
# What this table needs from the host, and whether a Linux host can take the reading at all, is stated once in
# README.md ("Where it runs"). This entry adds nothing to that list: it needs `pwsh` and hands the arguments on.
#
# Usage: bash internal/reports/cc-repro/tables/stage-faults-injected.sh [the table's parameters, as stage-faults-injected.ps1 takes them]
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)

if ! command -v pwsh >/dev/null 2>&1; then
  echo "[cc-repro] pwsh is not on PATH: the instruments are driven from PowerShell" >&2
  exit 2
fi

exec pwsh -NoProfile -File "$here/stage-faults-injected.ps1" "$@"
