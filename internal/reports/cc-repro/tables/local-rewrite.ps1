# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# local-rewrite -- the figure's per-configuration attribution: what each ablation configuration spends where.
#
# WHAT IT MEASURES
#   `benchmarks/rq2/ablation.py` runs the RQ2 MLP under four configurations (C0 baseline, C1 jit, C2 GPU
#   tiles, C3 the local-rewrite candidates) and writes two tables: `segments.csv` (per configuration, the
#   program's own segment times in ms, or why a segment is not measurable) and `consistency.csv` (whether the
#   configuration's outputs equal C0's, value for value). The contract's figure columns `read / scalar /
#   tensor / infer / handoff` are the five parts of the training step, and the preliminary batch filled them
#   from a *sampling* profile (wpr + WPA), not from these segments.
#
# WHERE IT HAS RUN, AND HOW LONG
#   `ablation.py` runs on the build host (four configurations x segments; minutes). The five-column reading
#   the preliminary CSV expects has **not** been taken: that file is header-and-rows with every cell empty,
#   and the attribution comes from a WPA/perfview profile of the same four configurations.
#
# WHERE IT WRITES
#   <out>/segments.csv        per configuration: the segments in ms, or the reason one is not measurable
#   <out>/consistency.csv     per configuration: outputs equal C0's, value for value
#   <out>/local-rewrite.csv   the contract's shape (paper-data.mjs local-rewrite), if a reading is handed in
#   <out>/identity.json|.txt  revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE GAP (reported): the WPA attribution driver that turns a profile into the five share-of-time cells lives
# in the cap-probe lane's scratch, **not in this tree**; `D:\Temp\cap-probe-*` holds its output tables only.
# This script therefore measures what the tree can (the segments and the consistency), and says so rather than
# presenting segment times as if they were the attribution.
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table local-rewrite -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table local-rewrite -Reps 10 -Warmup 2 -Threads 16

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [int]$Reps = 10,
    [int]$Warmup = 2,
    [int]$Threads = 16,
    [switch]$NoProfile,
    # A WPA attribution table already computed by the cap-probe driver, in the long form of the contract's
    # figure reading (`config,read_data,scalar,tensor_ops,evaluation,handoff` per row). Hand it in to shape
    # the contract CSV; without it the contract file is not written.
    [string]$Attribution = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'local-rewrite' $identity @{
    reps = $Reps; warmup = $Warmup; threads = $Threads; noProfile = [bool]$NoProfile; attribution = $Attribution
}

$ablation = Join-Path $tree 'benchmarks\rq2\ablation.py'
if (-not (Test-Path -LiteralPath $ablation)) { Stop-Refusal "no ablation driver at $ablation" 'the tree may be older than this table' }
$python = (Get-Command python -ErrorAction SilentlyContinue)
if (-not $python) { Stop-Refusal 'python is not on PATH' 'the ablation driver is a Python script' }
$argv = @($ablation, '--camel', $camelPath, '--out', $out, '--reps', "$Reps", '--warmup', "$Warmup", '--threads', "$Threads")
if ($NoProfile) { $argv += '--no-profile' }
Invoke-Step 'the ablation: segments and consistency per configuration' $python.Source $argv

if (-not $script:DryRun) {
    foreach ($name in @('segments.csv', 'consistency.csv')) {
        $path = Join-Path $out $name
        if (Test-Path -LiteralPath $path) { Write-IdentityBeside $path $identity; Write-Host ('[wrote] ' + $path) }
    }
}

if (-not $Attribution) {
    Format-Table-Note 'the contract CSV needs the WPA attribution (read/scalar/tensor/infer/handoff), which no instrument in this tree produces: hand one in with -Attribution <csv> to shape it.'
    exit 0
}

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
Invoke-NodeStep $tree 'shape the attribution table into the contract CSV' $shaper @(
    'local-rewrite', '--ablation', $Attribution, '--camel', $camelPath, '--out', $out, '--tier', 'fast')
Write-Host ('[wrote] ' + (Join-Path $out 'local-rewrite.csv'))