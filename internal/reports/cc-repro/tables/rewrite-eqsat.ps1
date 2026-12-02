# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# rewrite-eqsat -- the rewrite-quality figure: greedy versus saturating, cost and three times.
#
# WHAT IT MEASURES
#   `benchmarks/cc/paper-data/rewrite-eqsat.mjs` runs `rewrite-timed.cml` twice per program -- once through the
#   greedy pipeline, once through the saturating one -- and reads three in-program spans: `time_greedy`,
#   `time_eqsat` and `time_saturation` (the last from the profile build's phase timing). `saturation_s` is that
#   phase's own count. `cost_greedy`/`cost_eqsat` are node counts from the pass, not times. The denominators
#   come from `w8-field-equality.mjs` (the field-equality reading, which writes its own CSV) and from
#   `camel <program> std::stats std::nop` for the graph's node count.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host: the node counts are already in the preliminary CSV (both pipelines agree: 415/45/55/36/115);
#   the three time columns are `absent: 待静窗` -- they need a quiet window, and `time_saturation` needs a
#   profile build (`npm run profile`). Five programs x 2 pipelines, seconds per program plus the profile.
#
# WHERE IT WRITES
#   <out>/w8-field-equality.csv   the node counts per program (the driver's own output)
#   <out>/rewrite-eqsat.csv       the contract's seven columns
#   <out>/identity.json|.txt      revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE TREE IS PUT BACK: `w8-field-equality.mjs` writes its CSV into its own directory (it has no `--out`), and
# that CSV is a tracked reading, so this script saves those bytes, runs, copies the result to `<out>`, writes
# the bytes back (or removes the file if it was not there) and refuses if the tree did not come back as it
# found it. Otherwise the instrument's own output would dirty the tree the reading belongs to.
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table rewrite-eqsat -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table rewrite-eqsat -OutDir D:\Temp\cc-repro\rewrite-eqsat

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # The profile build, when time_saturation is wanted (default: the same binary).
    [string]$ProfileCamel = '',
    [string]$Pass = 'opt::fold',
    [int]$TimeoutSec = 900,
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$SkipCounts,
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'rewrite-eqsat' $identity @{
    pass = $Pass; timeoutSec = $TimeoutSec; tier = $Tier; window = $Window; profileCamel = $ProfileCamel
}

$pdDir = Join-Path $tree 'benchmarks\cc\paper-data'
if (-not $SkipCounts) {
    $w8 = Join-Path $pdDir 'w8-field-equality.mjs'
    $w8Csv = Join-Path $pdDir 'w8-field-equality.csv'
    # `w8-field-equality.mjs` writes into its own directory: it has no --out, and that CSV is a tracked
    # reading. So the driver is called inside the `_common.ps1` convention -- save the bytes, run, copy the
    # result out, put the tree back as it was found (`Restore-TreeFile` refuses if it did not come back).
    $treeState = Save-TreeFile -Path $w8Csv
    try {
        Invoke-NodeStep $tree 'the node counts per program (field equality, both pipelines)' $w8 @('--bin', $camelPath)
        if (-not $script:DryRun -and (Test-Path -LiteralPath $w8Csv)) {
            Copy-Item -LiteralPath $w8Csv -Destination (Join-Path $out 'w8-field-equality.csv') -Force
            Write-IdentityBeside (Join-Path $out 'w8-field-equality.csv') $identity
        }
    }
    finally {
        if (-not $script:DryRun) { Restore-TreeFile -Tree $tree -State $treeState -Path $w8Csv }
    }
}

$binary = if ($ProfileCamel) { $ProfileCamel } else { $camelPath }
$eqsat = Join-Path $pdDir 'rewrite-eqsat.mjs'
$csv = Join-Path $out 'rewrite-eqsat.csv'
Invoke-NodeStep $tree 'the three in-program spans per program, both pipelines' $eqsat @(
    '--camel', $binary, '--out', $csv, '--pass', $Pass, '--timeout', "$TimeoutSec")

if (-not $script:DryRun) {
    if (Test-Path -LiteralPath $csv) { Write-IdentityBeside $csv $identity; Write-Host ('[wrote] ' + $csv) }
    else {
        Invoke-NodeStep $tree 'shape the columns into the contract CSV' (Join-Path $pdDir 'paper-data.mjs') @(
            'rewrite-eqsat', '--w8', (Join-Path $out 'w8-field-equality.csv'), '--camel', $camelPath, '--out', $out, '--tier', $Tier)
        Write-IdentityBeside (Join-Path $out 'rewrite-eqsat.csv') $identity
    }
}
Format-Table-Note 'a time column is empty with a reason when the window was not quiet or the profile build was missing: `absent: 待静窗`, never 0.'