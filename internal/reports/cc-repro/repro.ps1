# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# `repro.ps1 -Table <name> [table parameters]` -- the one entry every `cc-prelim` reading is reproduced from.
#
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-bounds -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-startup -Size bench -Reps 1 -Cores 2 -OutDir D:\Temp\cc-repro\perf-startup
#
# `-Table` names one of the sixteen tables; every other parameter this entry declares is handed to that
# table's own script, and only the ones you named are handed (`$PSBoundParameters`): a table that does not
# declare a parameter you passed refuses it by name, so a mistyped parameter is an error rather than a
# silently ignored word. The shared parameter set is the union of the sixteen scripts' parameters, which is
# what makes one entry enough.
#
# Every table script does four things, in this order, before it measures anything:
#   1. reads `revision` from a clean checkout (`git rev-parse HEAD`) and refuses a dirty tree;
#   2. reads the build stamp's `dirty` and `footprint` (`<tree>/out/<tag>/build-info.json`, checked against the
#      tree by `scripts/build-info.js check`), which together with `revision` are the reading's identity;
#   3. writes that identity to `<out>/identity.json` and `<out>/identity.txt`;
#   4. then runs the tree's own instrument. The exe's sha256 is written beside the identity as a note: it
#      changes with the build moment and the tree's dirty state, so it is not an identity (D-1202-149).
#
# Identity is `revision + dirty + footprint`. Nothing is welded to today's date, paths or machine, and the
# identity segment is overridable (`-Tree`, `-OutDir`, `-Camel`, `-Tag`): the freeze night runs these scripts.

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$Table,

    # The clean checkout the reading belongs to (default: the checkout this script is in).
    [string]$Tree,
    # Where the reading goes (default: $TMPDIR/cc-repro/<table>).
    [string]$OutDir,
    # The binary (default: <tree>/out/<tag>/bin/camel.exe).
    [string]$Camel,
    [string]$Tag,

    # The work: what to run, at what size, how many times.
    [string[]]$Ids,
    [ValidateSet('check', 'bench')][string]$Size,
    [string[]]$Backends,
    [int[]]$Opt,
    [int]$Reps,
    [string]$Cores,
    [int[]]$CoresList,
    [string]$Pin,
    [int]$TimeoutSec,
    [int]$TimeoutMs,
    [string]$Tier,
    [string]$Window,
    [string]$Only,
    [string]$Sizes,
    [int]$Threads,
    [int]$Warmup,
    [int]$Seed,
    [string]$Pass,
    [ValidateSet('matrix', 'gxx')][string]$CppLeg,
    [string]$Cml,
    [string]$Generic,
    [string]$OptCpp,
    [string]$Quality,
    [string]$Attribution,
    [string]$Libraries,
    [string]$ProfileCamel,
    [string]$Languages,
    [string]$Refs,
    [string]$Cxx,
    [string]$Python,

    # The opt-outs and the dry run.
    [switch]$RunPlan,
    [switch]$SkipCounts,
    [switch]$SkipPytorch,
    [switch]$NoProfile,
    [switch]$DryRun
)

$tables = @(
    'perf-matrix', 'perf-startup', 'perf-cores', 'perf-b1-size', 'perf-e-size', 'perf-bounds',
    'local-rewrite', 'runtime-cost', 'rewrite-eqsat', 'rewrite-native', 'libraries',
    'stage-faults-injected', 'stage-faults-roots', 'mlp-four-stage', 'crosslang', 'tensor-d'
)

if ($tables -notcontains $Table) {
    [Console]::Error.WriteLine("[cc-repro] '$Table' is not a table this entry reproduces.")
    [Console]::Error.WriteLine('  tables: ' + ($tables -join ', '))
    [Console]::Error.WriteLine('  run one of them, or read internal/reports/cc-repro/README.md for what each one is.')
    exit 2
}

$script = Join-Path $PSScriptRoot ('tables\' + $Table + '.ps1')
if (-not (Test-Path -LiteralPath $script)) {
    [Console]::Error.WriteLine("[cc-repro] the entry for '$Table' is missing: $script")
    exit 2
}

$forward = @{}
foreach ($key in $PSBoundParameters.Keys) {
    if ($key -eq 'Table') { continue }
    $forward[$key] = $PSBoundParameters[$key]
}

Write-Host ('[cc-repro] table {0}' -f $Table)
& $script @forward
exit $LASTEXITCODE