# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-matrix -- the timing matrix: every RQ1 program on every back end, with and without `std::opt`.
#
# WHAT IT MEASURES
#   One cell = one program run on one back end at one setting. The number is the program's *whole run*,
#   read from the program's own spans and the instrumented `main` body (`benchmarks/rq1/matrix/run_cell.ps1`,
#   `main-body.mjs`, `phases.mjs`): the matrix's 13 columns are `exec_ms`, `frontend_ms`, `passes_ms`,
#   `startup_ms`, `wall_ms`, `translate_ms`, `compile_ms` with a status. The contract's `perf-matrix` row
#   takes the wall/exec number per cell; `perf-startup` is the same readings read a different way.
#   The instrument times itself; this script only drives it and shapes the rows.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host (tangshan88, the 20-core i7-14700K), preliminary batch 2026-12-01/02 at `check` sizes
#   (seconds per cell) and at `bench` sizes (the `n=42`/`size=1000` arguments in programs.tsv: nvm
#   dominates, ~1.5-2 h for all 120 cells). A workstation quiet window is what a formal reading needs.
#
# WHERE IT WRITES
#   <out>/matrix-<size>.csv          one row per cell, one line per repetition (the driver's own columns)
#   <out>/perf-matrix.csv            the contract's shape (`node benchmarks/cc/paper-data/paper-data.mjs`)
#   <out>/identity.json|.txt         revision + dirty + footprint; the exe sha256 is a note, not the identity
#   <out>/cells/                     the driver's scratch (generated sources, compiled artefacts)
#
# IDENTITY: revision + dirty + footprint (D-1202-149). A dirty tree is refused: its reading belongs to no
# tree. The exe's sha256 changes with the build moment and the tree's dirty state, so it is not the identity.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-matrix -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-matrix -Size bench -Reps 3 -OutDir D:\Temp\cc-repro\perf-matrix

[CmdletBinding()]
param(
    # The clean checkout the reading belongs to (default: the checkout this script is in).
    [string]$Tree = '',
    # Where the CSVs go (default: $TMPDIR/cc-repro/perf-matrix).
    [string]$OutDir = '',
    # The binary (default: <tree>/out/<tag>/bin/camel.exe).
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # The program ids (default: every id in benchmarks/rq1/matrix/programs.tsv).
    [string[]]$Ids = @(),
    [ValidateSet('check', 'bench')][string]$Size = 'bench',
    [string[]]$Backends = @('nvm', 'fvm', 'jit', 'prl', 'cpp'),
    [int[]]$Opt = @(0, 1),
    [int]$Reps = 3,
    # A CPU affinity mask, not a thread count (the matrix's own rule); empty = unpinned.
    [string]$Cores = '',
    [int]$TimeoutSec = 600,
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-matrix' $identity @{
    size = $Size; backends = ($Backends -join ','); opt = ($Opt -join ','); reps = $Reps
    cores = $Cores; ids = ($Ids -join ','); timeoutSec = $TimeoutSec; tier = $Tier; window = $Window
}

if ($Ids.Count -eq 0) { $Ids = Get-MatrixIds $tree }
Format-Table-Note ("{0} program(s) x {1} backend(s) x {2} setting(s) x {3} repetition(s)" -f $Ids.Count, $Backends.Count, $Opt.Count, $Reps)

$csv = Join-Path $out ("matrix-$Size.csv")
$rows = Invoke-MatrixCells -Tree $tree -Ids $Ids -Backends $Backends -Opts $Opt -Size $Size -Reps $Reps `
    -Cores $Cores -TimeoutSec $TimeoutSec -Camel $camelPath -WorkRoot (Join-Path $out 'cells')
if (-not $script:DryRun) {
    Write-MatrixCsv $csv $rows | Out-Null
    Write-IdentityBeside $csv $identity
    Write-Host ('[wrote] {0} ({1} row(s))' -f $csv, $rows.Count)
}

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
$shapeArgs = @('perf-matrix', '--matrix-bench', $csv, '--camel', $camelPath, '--out', $out, '--tier', $Tier)
if ($Window) { $shapeArgs += @('--window', $Window) }
Invoke-NodeStep $tree 'shape the matrix rows into the contract CSV' $shaper $shapeArgs

Format-Table-Note 'the cpython/node/gxx/tensor columns are the reference readings (startup-crosslang.ps1 and the tensor peers), not this matrix; this table leaves them empty with a reason.'
Format-Table-Note 'the cpp column here is the matrix cpp branch (clang). The v020 startup reading used the g++ leg for cpp; see perf-startup.ps1.'