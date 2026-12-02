# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# stage-faults-roots -- the fault table: the root cause each symptom traces to, and what caught it.
#
# WHAT IT IS
#   A qualitative table, not a timing: `group, where, symptom, cause, root_causes, caught_by`. Each row is a
#   symptom a run produced (a seed's graph refused at the commit, a test disagreeing, a wrong answer) traced to a
#   cause in one file, and the check that catches it (the commit check or the differential test).
#
# WHAT REPRODUCES IT
#   Nothing in this tree. The rows were assembled by hand from runs of the plans that exercise the stage the
#   symptom lives in; there is no tool that turns a symptom into a row, and inventing one here would be a second
#   measurement of the same thing. The preliminary reading is the table itself; its provenance is the plan runs
#   each row names.
#
# WHERE IT WRITES
#   <out>/stage-faults-roots.provenance.txt   the identity and the plan runs the table cites
#
# THIS SCRIPT THEREFORE REFUSES (exit 2) AND NAMES THE GAP, rather than printing numbers it did not measure.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table stage-faults-roots -DryRun

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$out = Initialize-OutDir $OutDir 'stage-faults-roots' $identity @{}
$line = Format-IdentityLine $identity
$text = @(
    $line
    '# stage-faults-roots: a qualitative table assembled from the plan runs each row names.'
    '# No instrument in this tree turns a symptom into a row; the freeze night re-reads the plans it cites.'
    '# The shape of a row: group, where (file:line), symptom, cause, root_causes, caught_by.'
)
Set-Content -LiteralPath (Join-Path $out 'stage-faults-roots.provenance.txt') -Value $text -Encoding utf8
Write-Host ('[wrote] ' + (Join-Path $out 'stage-faults-roots.provenance.txt'))
Stop-Refusal 'the stage-faults-roots table has no reproduction instrument in this tree' `
    'it is assembled from the plan runs its rows name (the commit check, the differential tests); see internal/reports/cc-prelim/stage-faults-roots.meta.json for the provenance of each row'