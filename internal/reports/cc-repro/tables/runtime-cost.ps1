# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# runtime-cost -- the commit's cost and the program-level counts (the paragraph of the paper with no mock file).
#
# WHAT IT MEASURES
#   Two different quantities, both read from a program's own output:
#     * the commit's cost: `benchmarks/cc/paper-data/e8-commit-cost.mjs` runs one fixed E8 program under
#       `--commit-check` on/off for each set size and reports `A - B` (median over repetitions, the first
#       being the warm-up). It is not a stopwatch around a process.
#     * the counts: `camel --gc graph_mb=1 benchmarks/cc/probes/v1_version_live.cml opt::cse std::profile
#       gc_stats=1 report=false hints=false std::fvm` -- the probe's header names that exact command; the
#       counts (nodes, writes, versions, live) are `gc_stats`' own.
#   The long table's every row carries its provenance in `meta`, which is why this script records one row per
#   quantity rather than a single number.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch 2026-12-02 06:24:23-06:24:37 (reps=5, gate load 12.3% at start, three
#   samples 25.0/16.7/8.9% after; not pinned, no `-t`): 4 sizes x 2 settings x 5 repetitions, seconds per
#   size at 100 and 1000 nodes, minutes at 10^4/10^5.
#
# WHERE IT WRITES
#   <out>/e8-commit-cost.csv        the commit cost per size and setting (the driver's own columns)
#   <out>/v1-version-live.log       the counts run's output
#   <out>/runtime-cost.csv          the contract's long table (paper-data.mjs runtime-cost)
#   <out>/identity.json|.txt        revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table runtime-cost -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table runtime-cost -Sizes 100,1000 -Reps 5

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [string]$Sizes = '100,1000,10000,100000',
    [int]$Reps = 5,
    [string]$Pass = 'std::fvm',
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'runtime-cost' $identity @{
    sizes = $Sizes; reps = $Reps; pass = $Pass; tier = $Tier; window = $Window
}

$costCsv = Join-Path $out 'e8-commit-cost.csv'
$cost = Join-Path $tree 'benchmarks\cc\paper-data\e8-commit-cost.mjs'
Invoke-NodeStep $tree 'the commit cost: A - B per size, both commit-check settings' $cost @(
    '--camel', $camelPath, '--sizes', $Sizes, '--reps', "$Reps", '--out', $costCsv)

$probe = Join-Path $tree 'benchmarks\cc\probes\v1_version_live.cml'
$log = Join-Path $out 'v1-version-live.log'
$probeArgs = @('--gc', 'graph_mb=1', $probe, 'opt::cse', 'std::profile', 'gc_stats=1', 'report=false', 'hints=false', $Pass)
Write-Host '[step] the counts: the probe''s own header names this command'
Write-Host ('       camel ' + ($probeArgs -join ' '))
if (-not $script:DryRun) {
    $printed = & $camelPath @probeArgs 2>&1
    Set-Content -LiteralPath $log -Value $printed -Encoding utf8
    if ($LASTEXITCODE -ne 0) { Stop-Refusal "the counts run exited $LASTEXITCODE" "the log is at $log" }
    Write-Host ('[wrote] ' + $log)
}

if (-not $script:DryRun) { Write-IdentityBeside $costCsv $identity }

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
$shapeArgs = @('runtime-cost', '--runtime-cost', $costCsv, '--camel', $camelPath, '--out', $out, '--tier', $Tier)
if ($Window) { $shapeArgs += @('--window', $Window) }
Invoke-NodeStep $tree 'shape the rows into the contract long table' $shaper $shapeArgs

Format-Table-Note 'the counts row is read from gc_stats in the log; the commit row from e8-commit-cost.csv. A row without its own meta is not citable.'