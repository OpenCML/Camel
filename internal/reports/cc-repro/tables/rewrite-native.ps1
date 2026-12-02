# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# rewrite-native -- the rewrite figure: the Camel stages against their C++ counterparts.
#
# WHAT IT MEASURES
#   Three readings, none of which this script times itself:
#     * `lines_lang` / `lines_cxx`: `benchmarks/cc/paper-data/e3-recount.py <cml> <generic.cpp> <opt.cpp>` -- the
#       archive's own counter (a line counts when, after removing comments and string-literal contents, a
#       non-blank character remains), per stage. Deterministic: same tree, same numbers.
#     * `same_graph_pct`: the share of cases whose graph the Lang pass and the C++ pass agree on, from the opt
#       plan run (`test/plans/feat/opt`, the comparison the repository already runs).
#     * `time_ratio` / `run_ratio`: the per-stage spans `rewrite-timed.cml` prints (`time::timed` inside the
#       program), read by `rewrite-eqsat.mjs`/the rewrite reading.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch: the line counts and `same_graph_pct` (87.74/96.01/...; the plan run was
#   `-Plan test/plans/feat/opt -Jobs 2`, `[SUMMARY] total: 1222, pass: 553, skip: 669`). The two time ratios are
#   `absent: 待静窗` in the preliminary CSV -- they need a quiet window. Line counts take seconds; the plan run
#   is minutes; the ratios are the window's.
#
# WHERE IT WRITES
#   <out>/e3-recount.log          the counter's own table, per stage
#   <out>/opt-plan.log            the plan run's summary (when -RunPlan is given)
#   <out>/rewrite-native.csv      the contract's six columns
#   <out>/identity.json|.txt      revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table rewrite-native -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table rewrite-native -RunPlan

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # The three files the counter is given (the contract's stages come from this triple).
    [string]$Cml = 'src/stdlib/opt.cml',
    [string]$Generic = 'src/stdlib/std/cxx/opt/generic/generic.cpp',
    [string]$OptCpp = 'src/stdlib/std/cxx/opt/opt/opt.cpp',
    # Run the opt plan for same_graph_pct (minutes; needs the build host or a quiet machine).
    [switch]$RunPlan,
    # A quality reading already computed (`rewrite-quality` shape) to shape the contract CSV from.
    [string]$Quality = '',
    [string]$Python = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'rewrite-native' $identity @{
    cml = $Cml; generic = $Generic; opt = $OptCpp; runPlan = [bool]$RunPlan; quality = $Quality
}

$pdDir = Join-Path $tree 'benchmarks\cc\paper-data'
$recount = Join-Path $pdDir 'e3-recount.py'
if (-not (Test-Path -LiteralPath $recount)) { Stop-Refusal "no counter at $recount" 'the tree may be older than this table' }
$pythonExe = if ($Python) { $Python } else { (Get-Command python -ErrorAction SilentlyContinue).Source }
if (-not $pythonExe) { Stop-Refusal 'python is not on PATH' 'the counter is a Python script' }

$log = Join-Path $out 'e3-recount.log'
if (-not $script:DryRun) {
    $printed = & $pythonExe $recount (Join-Path $tree $Cml) (Join-Path $tree $Generic) (Join-Path $tree $OptCpp) 2>&1
    if ($LASTEXITCODE -ne 0) { Stop-Refusal "the counter exited $LASTEXITCODE" 'the three files are named by -Cml/-Generic/-Opt' }
    Set-Content -LiteralPath $log -Value $printed -Encoding utf8
    Write-Host ('[wrote] ' + $log)
} else {
    Write-Host ('[step] the counter: python e3-recount.py {0} {1} {2}' -f $Cml, $Generic, $OptCpp)
}

if ($RunPlan) {
    $remote = Join-Path $tree 'internal\tools\camel-remote.ps1'
    Invoke-PwshStep 'the opt plan (same_graph_pct)' $remote @('-Path', $tree, '-Plan', 'test/plans/feat/opt', '-Jobs', '2')
} else {
    Format-Table-Note 'same_graph_pct and the two time ratios are not taken here: -RunPlan runs the opt comparison, and the ratios are the quiet window''s (rewrite-timed.cml spans).'
}

if ($Quality) {
    Invoke-NodeStep $tree 'shape the quality reading into the contract CSV' (Join-Path $pdDir 'paper-data.mjs') @(
        'rewrite-native', '--rewrite-quality', $Quality, '--camel', $camelPath, '--out', $out, '--tier', 'fast')
    Write-IdentityBeside (Join-Path $out 'rewrite-native.csv') $identity
} else {
    Format-Table-Note 'no -Quality reading was handed in, so the contract CSV is not written; the counter''s log holds the two line columns.'
}
