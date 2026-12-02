# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# mlp-four-stage -- the MLP's four-stage profile: read / scalar / tensor / infer, per stage, both implementations.
#
# WHAT IT MEASURES
#   `benchmarks/rq2/four_stage_check.py` runs `four_stage.cml` and checks the four stages' outputs against
#   `make_data.py`'s data, writing the per-stage readings and logs to `--out`. The stages are the program's own
#   (`time::timed` spans and the stage outputs); the script compares them, it does not time anything itself.
#   `--seed` regenerates the data with that seed (default: `make_data`'s own).
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host: the script runs the four stages once per side, seconds to a minute per run. The paper's
#   four-stage figure (this table) has no committed CSV in `cc-prelim` yet: it is one of the three the
#   coordinator named as "not yet a formal table".
#
# WHERE IT WRITES
#   <out>/                       the check's own CSV, logs and outputs (it names them itself)
#   <out>/identity.json|.txt     revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table mlp-four-stage -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table mlp-four-stage -Seed 7

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [int]$Seed = 0,
    [string]$Python = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'mlp-four-stage' $identity @{ seed = $Seed }

$check = Join-Path $tree 'benchmarks\rq2\four_stage_check.py'
if (-not (Test-Path -LiteralPath $check)) { Stop-Refusal "no four-stage check at $check" 'the tree may be older than this table' }
$pythonExe = if ($Python) { $Python } else { (Get-Command python -ErrorAction SilentlyContinue).Source }
if (-not $pythonExe) { Stop-Refusal 'python is not on PATH' 'the check is a Python script' }
$argv = @($check, '--camel', $camelPath, '--out', $out)
if ($Seed -gt 0) { $argv += @('--seed', "$Seed") }
Invoke-Step 'the four stages, both sides, checked against the generated data' $pythonExe $argv

if (-not $script:DryRun) {
    $files = Get-ChildItem -LiteralPath $out -File | Where-Object { $_.Name -notmatch '^identity\.' }
    foreach ($file in $files) { Write-IdentityBeside $file.FullName $identity; Write-Host ('[wrote] ' + $file.FullName) }
}
Format-Table-Note 'the four-stage figure has no committed CSV yet in cc-prelim: this run is the reading the freeze night writes from.'