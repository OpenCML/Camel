# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-b1-size -- the b1 (mandelbrot) size sweep: whole-run time against `n`, four back ends.
#
# WHAT IT MEASURES
#   `benchmarks/cc/paper-data/size-sweep.mjs` compiles or interprets one matrix program at every size and
#   runs each cell `--reps` times; each row is the program's own whole-run wall (`wall_ms`) with its status.
#   `size-sweep.ps1` is the wrapper a reading window uses: it applies a CPU affinity mask and High priority
#   to the whole tree of children, and speaks the plan's parameter names. `paper-data.mjs perf-b1-size`
#   pivots the rows to the contract (`n, nvm, fvm, jit, cpp`, seconds, median over repetitions).
#   Nothing here times anything: the sweep reads the program's own clock.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch 2026-12-02 13:14:20-13:25:17 (segment B of the 131030 window): 120 rows
#   (6 sizes x 4 back ends x 5 repetitions) in 11.0 min. The formal reading wants the same sizes in a quiet
#   window; `cpp` cells dominate at small n (a compile per run).
#
# WHERE IT WRITES
#   <out>/sweep-b1.csv          one row per size, back end and repetition, with its provenance lines
#   <out>/perf-b1-size.csv      the contract's shape (the pivot)
#   <out>/identity.json|.txt    revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint. A dirty tree is refused: its reading belongs to no tree.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-b1-size -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-b1-size -Reps 5 -Cores 2 -OutDir D:\Temp\cc-repro\perf-b1-size

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [string]$Sizes = '50,100,200,400,800,1600',
    [string[]]$Backends = @('nvm', 'fvm', 'jit', 'cpp'),
    [int]$Opt = 1,
    [int]$Reps = 5,
    [string]$Cores = '2',
    [int]$TimeoutSec = 120,
    [string]$Clang = '',
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-b1-size' $identity @{
    sizes = $Sizes; backends = ($Backends -join ','); opt = $Opt; reps = $Reps
    cores = $Cores; timeoutSec = $TimeoutSec; tier = $Tier; window = $Window
}

$sweepCsv = Join-Path $out 'sweep-b1.csv'
$sweep = Join-Path $tree 'benchmarks\cc\paper-data\size-sweep.ps1'
$sweepArgs = @('-Id', 'b1', '-Sizes', $Sizes, '-Backends', ($Backends -join ','), '-Opt', "$Opt",
    '-Reps', "$Reps", '-Cores', $Cores, '-TimeoutSec', "$TimeoutSec", '-Camel', $camelPath, '-Out', $sweepCsv)
if ($Clang) { $sweepArgs += @('-Clang', $Clang) }
Invoke-PwshStep 'sweep b1 over the sizes (size-sweep.ps1: affinity mask + High priority + the sweep itself)' $sweep $sweepArgs

if (-not $script:DryRun) { Write-IdentityBeside $sweepCsv $identity }

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
$shapeArgs = @('perf-b1-size', '--size-sweep', $sweepCsv, '--camel', $camelPath, '--out', $out, '--tier', $Tier)
if ($Window) { $shapeArgs += @('--window', $Window) }
Invoke-NodeStep $tree 'pivot the sweep rows into the contract CSV' $shaper $shapeArgs

Format-Table-Note 'a row counts only when its status is ok; a timeout is recorded with its status, never as 0.'