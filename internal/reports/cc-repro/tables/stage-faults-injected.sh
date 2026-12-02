#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# $t -- the sh entry. Every instrument below is a PowerShell driver or a Windows binary, so this entry
# hands the whole argument list to 	ables/stage-faults-injected.ps1: one implementation, so the two entries cannot drift
# (the freeze night runs the same scripts as today). Identity is the ps1's: revision + dirty + footprint;
# the exe sha256 changes with the build moment and the tree's dirty state and is not the identity.
set -euo pipefail
here=$(cd $(dirname "$0") && pwd)
if ! command -v pwsh >/dev/null 2>&1; then
  echo "[cc-repro] pwsh is not on PATH: the instruments are driven from PowerShell" >&2
  exit 2
fi
exec pwsh -NoProfile -File "$here/stage-faults-injected.ps1" "$@"
