# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# stage-faults-injected -- the fault table: for each injected fault, whether the commit check and the
# differential test caught it.
#
# WHAT IT IS
#   A qualitative table: `kind, fault, injected, caught_commit, caught_difftest`. One row per fault injected
#   on purpose (an illegal graph, an effect beyond its type, ...), and two cells saying which of the two
#   checks noticed it. `injected` is empty in the preliminary reading -- the row list is the corpus and the
#   other two cells are the result.
#
# WHAT REPRODUCES IT
#   The runs behind the cells are plan runs of the fault plans (the commit-check cases and the differential
#   tests). No single instrument in this tree prints this table: the corpus of injected faults is not a
#   directory the tree carries, and the reading's meta names no command. Re-deriving it means re-running those
#   plans and reading their results by hand, which is the freeze night's job for the table's rows that change.
#
# WHERE IT WRITES
#   <out>/stage-faults-injected.provenance.txt   the identity and the shape of the table
#
# THIS SCRIPT THEREFORE REFUSES (exit 2) AND NAMES THE GAP, rather than printing cells it did not measure.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table stage-faults-injected -DryRun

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
$out = Initialize-OutDir $OutDir 'stage-faults-injected' $identity @{}
$text = @(
    (Format-IdentityLine $identity)
    '# stage-faults-injected: a qualitative table; the corpus is the rows, the cells are plan-run results.'
    '# No instrument in this tree prints it; the freeze night re-reads the fault plans it cites.'
)
Set-Content -LiteralPath (Join-Path $out 'stage-faults-injected.provenance.txt') -Value $text -Encoding utf8
Write-Host ('[wrote] ' + (Join-Path $out 'stage-faults-injected.provenance.txt'))
Stop-Refusal 'the stage-faults-injected table has no reproduction instrument in this tree' `
    'its cells are results of the fault plans (the commit check and the differential tests); see internal/reports/cc-prelim/stage-faults-injected.meta.json'