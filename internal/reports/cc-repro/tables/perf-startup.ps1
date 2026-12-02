# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-startup -- the start-up row: `startup_ms = whole-process wall clock - the interval inside main`.
#
# WHAT IT MEASURES
#   One row per column of the contract's `column, ms, ms_opt` table. The intermediate reading is the
#   matrix's own (the same driver `perf-matrix` uses), because the matrix already reads the quantity this
#   row needs: `startup_ms` = whole-process wall minus the in-`main` interval the instrumented copy reports
#   (`benchmarks/rq1/matrix/main-body.mjs`; `startup-reading.mjs` reads the same quantity at check sizes).
#   The contract's row is the median over the twelve programs, per column, at opt 0 and opt 1.
#   For `cpp` the column is the three segments of one run (translate + compile + startup), summed
#   (`paper-data.mjs ['perf-startup']`), so the row carries the generation and the compiler run too.
#
# WHERE IT HAS RUN, AND HOW LONG
#   The formal reading is the workstation's quiet window (the v020 plan, 05:00-07:00): 12 programs x 4 VM
#   back ends x 2 settings x 1 repetition, ~1.5-2 h (nvm dominates: a1/a3/c4 run >60 s each). The cpp leg
#   is a separate 3-5 min run at bench sizes.
#
# WHERE IT WRITES
#   <out>/matrix-<size>.csv     the matrix rows the row is computed from (one line per repetition)
#   <out>/perf-startup.csv      the contract's `column, ms, ms_opt`
#   <out>/identity.json|.txt    revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE CPP LEG
#   `benchmarks/rq1/matrix/run_cell.ps1` compiles its cpp cell with the clang it hardcodes (line 40, and it
#   must not be edited: the reading tree stays a clean checkout). The preliminary batch's cpp row came from
#   the matrix's own g++ instead, via the workstation file `D:\Temp\cpp-gxx-leg.ps1`, which is **not in this
#   tree**. With the default `-CppLeg matrix` the cpp cell is the matrix's clang cell; `-CppLeg gxx` refuses
#   and names the missing driver rather than silently reporting a clang number as the g++ one.
#
# IDENTITY: revision + dirty + footprint (D-1202-149); a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-startup -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-startup -Size bench -Reps 1 -Cores 2 -CppLeg gxx

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [string[]]$Ids = @(),
    [ValidateSet('check', 'bench')][string]$Size = 'bench',
    # The four VM back ends; `cpp` is its own leg below, not part of this matrix run.
    [string[]]$Backends = @('nvm', 'fvm', 'jit', 'prl'),
    [int[]]$Opt = @(0, 1),
    [int]$Reps = 1,
    [string]$Cores = '2',
    [int]$TimeoutSec = 600,
    [ValidateSet('matrix', 'gxx')][string]$CppLeg = 'matrix',
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-startup' $identity @{
    size = $Size; backends = ($Backends -join ','); opt = ($Opt -join ','); reps = $Reps
    cores = $Cores; cppLeg = $CppLeg; tier = $Tier; window = $Window
}

if ($CppLeg -eq 'gxx') {
    Stop-Refusal 'the g++ cpp leg is not in this tree' `
        'the preliminary batch used the workstation file cpp-gxx-leg.ps1 (same g++ and options as the matrix); add it to the tree or run the matrix clang leg with -CppLeg matrix'
}

if ($Ids.Count -eq 0) { $Ids = Get-MatrixIds $tree }
Format-Table-Note ("{0} program(s) x {1} backend(s) x {2} setting(s) x {3} repetition(s); cpp leg: {4}" -f $Ids.Count, $Backends.Count, $Opt.Count, $Reps, $CppLeg)

$csv = Join-Path $out ("matrix-$Size.csv")
$rows = Invoke-MatrixCells -Tree $tree -Ids $Ids -Backends $Backends -Opts $Opt -Size $Size -Reps $Reps `
    -Cores $Cores -TimeoutSec $TimeoutSec -Camel $camelPath -WorkRoot (Join-Path $out 'cells')
if (-not $script:DryRun) {
    Write-MatrixCsv $csv $rows | Out-Null
    Write-IdentityBeside $csv $identity
    Write-Host ('[wrote] {0} ({1} row(s))' -f $csv, $rows.Count)
}

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
$shapeArgs = @('perf-startup', '--matrix-bench', $csv, '--camel', $camelPath, '--out', $out, '--tier', $Tier)
if ($Window) { $shapeArgs += @('--window', $Window) }
Invoke-NodeStep $tree 'shape the startup rows into the contract CSV' $shaper $shapeArgs

Format-Table-Note 'the cpython/node/gxx columns are startup-crosslang.ps1''s readings (fib(20), 9 runs, median), the tensor column its peer''s; they are not part of this run.'
Format-Table-Note 'a cpp cell is not comparable with a VM back end and a gxx reference is not either: the meta says so and the paper''s caption repeats it.'