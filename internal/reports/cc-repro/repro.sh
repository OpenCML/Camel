#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# `repro.sh <name> [table parameters]` -- the sh entry to the same sixteen scripts `repro.ps1 -Table <name>`
# runs. Each `tables/<name>.sh` hands the whole argument list to `tables/<name>.ps1`, so the two entries are one
# implementation and cannot drift: the freeze night runs exactly these scripts. What each table needs from the
# host -- and which of them a Linux host can take at all -- is README.md's "Where it runs".
#
#   ./internal/reports/cc-repro/repro.sh perf-bounds -DryRun
#   ./internal/reports/cc-repro/repro.sh perf-startup -Size bench -Reps 1 -Cores 2 -OutDir /d/Temp/cc-repro/perf-startup
#
# Identity, in every table: revision + dirty + footprint (D-1202-149). A dirty tree is refused; the exe's
# sha256 changes with the build moment and the tree's dirty state and is not an identity.
#
# Exit: 0 when the reading was taken (or the dry run printed it), 2 when refused (dirty tree, missing
# instrument, unknown table), 1 when a step failed.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
name=${1:-}

tables='perf-matrix perf-startup perf-cores perf-b1-size perf-e-size perf-bounds local-rewrite runtime-cost
rewrite-eqsat rewrite-native libraries stage-faults-injected stage-faults-roots mlp-four-stage crosslang tensor-d'

if [ -z "$name" ]; then
  echo "[cc-repro] no table named; the tables are:" >&2
  echo "  $tables" >&2
  exit 2
fi

known=0
for one in $tables; do
  if [ "$one" = "$name" ]; then known=1; fi
done
if [ "$known" -eq 0 ]; then
  echo "[cc-repro] '$name' is not a table this entry reproduces; the tables are:" >&2
  echo "  $tables" >&2
  exit 2
fi

shift
entry="$here/tables/$name.sh"
if [ ! -f "$entry" ]; then
  echo "[cc-repro] the entry for '$name' is missing: $entry" >&2
  exit 2
fi

echo "[cc-repro] table $name"
exec "$entry" "$@"