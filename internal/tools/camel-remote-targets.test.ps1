# What a `-Plan` target names, as one sentence printed before the push.
#
# The two readings this pins, both taken by hand on 2026-11-24 (`internal/tools/camel-remote.ps1`):
#
#   * `-Plan <two directories>` was reported as the whole fast layer (2,763 cases / 113 plan files);
#   * `-Plan test/plans` (the whole tree) exited 2 with `--changed: the cases this change selects
#     could not be computed`, a sentence about a flag the caller never gave.
#
# `camel-remote.ps1` now says, in its first plan line, which target it read, how many plan files that
# target reaches, and whether the target is a directory, a plan file, or the whole tree. That line
# is what makes a widened run (`[tier] fast: 387 plan file(s)` for two small directories) readable as
# widened rather than as the directories' own contents.
#
# A target that names nothing is not described and then sent: it is refused here, before the push,
# with the path as the caller wrote it. The reading behind that is a batch that travelled to the
# host, made a run directory under `.remote-runs`, synced the tree and only then heard the runner
# refuse a path the file system on this side had already answered about.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-targets.test.ps1
#
# Everything here is local: no host, no build, no checkout modified.

[CmdletBinding()]
param(
    # Keep the fixture tree for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-remote-targets.ps1')

$script:failed = 0
$script:checked = 0

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { Write-Host "        $Detail" }
    }
}

# --- the fixture -------------------------------------------------------------
# A plan tree with two plan directories, one plan file, and one path that names nothing. The counts
# are small on purpose: the sentence must carry the number the walk produced, not a round one.
$scratch = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-targets-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
foreach ($dir in 'test/plans/alpha', 'test/plans/beta', 'test/plans/alpha/deep') {
    New-Item -ItemType Directory -Path (Join-Path $scratch $dir) -Force | Out-Null
}
Set-Content -Path (Join-Path $scratch 'test/plans/alpha/one.plan.toml') -Value 'id = "a.one"'
Set-Content -Path (Join-Path $scratch 'test/plans/alpha/two.plan.toml') -Value 'id = "a.two"'
Set-Content -Path (Join-Path $scratch 'test/plans/beta/three.plan.toml') -Value 'id = "b.three"'
Set-Content -Path (Join-Path $scratch 'test/plans/alpha/deep/four.plan.toml') -Value 'id = "a.deep.four"'
# Not a plan: the count is `*.plan.toml`, so this file must not be counted.
Set-Content -Path (Join-Path $scratch 'test/plans/alpha/notes.md') -Value 'not a plan'

# --- 1. a directory target prints what it reaches ----------------------------
# The number in the sentence is the point of the whole file: "2,763 cases of the whole fast layer"
# and "19 plan files under the two directories I named" must not look the same, and the only way to
# tell them apart in the output is a count the reader can compare with `git ls-files`.
$twoDirs = @(Resolve-CamelPlanTarget -Values @('test/plans/alpha', 'test/plans/beta') -Root $scratch)
$line = Format-CamelPlanTargetLine -Targets $twoDirs -Tier ''
Check 'two directories is two records, both directories' ($twoDirs.Count -eq 2 -and @($twoDirs | Where-Object { $_.Kind -eq 'directory' }).Count -eq 2) (($twoDirs | ForEach-Object { "$($_.Kind):$($_.Plans)" }) -join ' ')
Check 'the count is every *.plan.toml under them (4), not a layer' ($line -like '*4 plan file(s)*') $line
Check 'the sentence says the run starts those directories and nothing else' ($line -like '*starts the plans under those directories and nothing else*') $line
Check 'and says it is not a run of the whole plan tree' ($line -like '*not a run of the whole plan tree*') $line
Check 'with no -Tier it names the runner default, so the layer is not hidden' ($line -like '*tier fast, the runner default*') $line
# The two numbers a reader has to reconcile: the target's own `*.plan.toml` count here, and the
# runner's `[tier]` line, which counts the plan files that start at least one case of the layer. They
# differ by the plans that belong to another layer, and the sentence has to say so, or the smaller
# number reads as a plan that went missing.
Check 'and says which of the two counts the [tier] line is' ($line.Contains("runner's [tier] line counts the plan files that start one")) $line
Check 'the line is one [camel-remote] line' ($line.StartsWith('[camel-remote] plan target: ') -and -not $line.Contains("`n")) $line

$oneDir = @(Resolve-CamelPlanTarget -Values @('test/plans/alpha') -Root $scratch)
$line = Format-CamelPlanTargetLine -Targets $oneDir -Tier ''
Check 'one directory is singular in the sentence and counts its own plans (3)' ($line -like '*you named 1 directory*' -and $line -like '*3 plan file(s)*' -and $line -like '*plans under it*') $line
Check 'a named -Tier replaces the default in the sentence' ((Format-CamelPlanTargetLine -Targets $oneDir -Tier 'slow') -like '*tier slow*') (Format-CamelPlanTargetLine -Targets $oneDir -Tier 'slow')

# --- 2. a plan file is read at the layer, like a directory --------------------
$fileTarget = @(Resolve-CamelPlanTarget -Values @('test/plans/alpha/two.plan.toml') -Root $scratch)
$line = Format-CamelPlanTargetLine -Targets $fileTarget -Tier 'slow'
Check 'a plan file is one plan file' ($fileTarget.Count -eq 1 -and $fileTarget[0].Kind -eq 'file' -and $fileTarget[0].Plans -eq 1) "$($fileTarget[0].Kind):$($fileTarget[0].Plans)"
Check 'and the sentence says it is read at the layer, like a directory' ($line -like '*is read at the layer too, as a directory is*') $line

# --- 3. a path that names nothing is refused here, not described and sent ----
# The target is judged against this tree's own file system before the push: a path that names nothing
# must never become a host run -- a transfer, a queue place, a build slot and a `.remote-runs`
# directory all paid for a typo -- so it is refused with the caller's own spelling and a sentence
# that says nothing left this side.
$gone = @(Resolve-CamelPlanTarget -Values @('test/plans/nothing-here') -Root $scratch)
$line = Format-CamelPlanTargetLine -Targets $gone -Tier ''
Check 'a path that names nothing is missing, and reaches no plan file' ($gone[0].Kind -eq 'missing' -and $gone[0].Plans -eq 0) "$($gone[0].Kind):$($gone[0].Plans)"
Check 'its sentence says it names nothing in this tree' ($line -like '*names nothing in this tree*') $line
$goneRefusal = @(Get-CamelPlanTargetRefusal -Targets $gone -Tier '')
Check 'a missing target is refused' ($goneRefusal.Count -gt 0) ($goneRefusal -join ' / ')
Check 'the refusal says `no such plan file:` and the path as typed' (@($goneRefusal | Where-Object { $_ -like '*no such plan file: test/plans/nothing-here*' }).Count -eq 1) ($goneRefusal -join ' / ')
Check 'and says nothing was sent to the host on the same line' (@($goneRefusal | Where-Object { $_ -like '*no such plan file: test/plans/nothing-here;*' -and $_ -like '*nothing was sent to the host*' }).Count -eq 1) ($goneRefusal -join ' / ')
Check 'and names what a -Plan target is, so the reader knows what to type' (@($goneRefusal | Where-Object { $_ -like '*a -Plan target is a plan file or a directory of plan files in this tree*' }).Count -eq 1) ($goneRefusal -join ' / ')
Check 'two missed paths are two lines, each with its own spelling' (@(Get-CamelPlanTargetRefusal -Targets @(Resolve-CamelPlanTarget -Values @('test/plans/nothing-here', 'test/plans/gone-too') -Root $scratch) -Tier '').Count -eq 3) 'two refusals and the explaining line'
Check 'a -Tier does not excuse a path that names nothing' ((@(Get-CamelPlanTargetRefusal -Targets $gone -Tier 'fast')).Count -gt 0) 'the layer is not the question a missing path asks'
Check 'nor does -UpdateGolden' ((@(Get-CamelPlanTargetRefusal -Targets $gone -Tier '' -Golden)).Count -gt 0) 'a recording names the plans it rewrites, and a path that names nothing is not one'
# The nearest names, on the refusal line: a mistyped target is a typo of a name this tree has, and
# `no such plan file` alone leaves the caller to search for the name they meant. The fixture's own
# names are `test/plans/alpha`, its plan files and `test/plans/beta`; `test/plans/alph` is one edit
# from the directory.
$typo = @(Resolve-CamelPlanTarget -Values @('test/plans/alph') -Root $scratch)
$typoRefusal = @(Get-CamelPlanTargetRefusal -Targets $typo -Tier '')
Check 'a near miss names the plans nearest to it, on the same line' (
    @($typoRefusal | Where-Object { $_ -like '*no such plan file: test/plans/alph*' -and $_ -like "*test/plans/alpha'*" }).Count -eq 1
) ($typoRefusal -join ' / ')
Check 'a name unlike anything suggests nothing rather than a wrong name' (
    @($typoRefusal[0] -notlike '*did you mean*') -or (@(Get-CamelPlanTargetRefusal -Targets @(Resolve-CamelPlanTarget -Values @('zzzzzzzz') -Root $scratch) -Tier '') | Where-Object { $_ -notlike '*did you mean*' }).Count -ge 1
) ($typoRefusal -join ' / ')
Check 'a plan file that exists is not refused' ((@(Get-CamelPlanTargetRefusal -Targets $fileTarget -Tier '')).Count -eq 0) 'the file target resolves'

# --- 4. `all` and the plans root are the whole tree --------------------------
$treeTargets = @(Resolve-CamelPlanTarget -Values @('all') -Root $scratch)
Check 'the all shorthand is the plan tree' ($treeTargets.Count -eq 1 -and $treeTargets[0].Kind -eq 'tree') "$($treeTargets[0].Kind)"
$line = Format-CamelPlanTargetLine -Targets $treeTargets -Tier 'fast'
Check 'the tree is a layer question, not a directory subset' ($line -like '*whole plan tree (4 plan file(s))*' -and $line -like '*layer question*' -and $line -like '*tier fast*') $line

# --- 4b. the whole tree with no layer is refused, and says why --------------
# The reading that motivated this arrived as `--changed: the cases this change selects could not be
# computed` for a command that never mentioned `--changed`: a reader is sent to the change selection
# instead of to the target they typed. The refusal must name the target, the missing layer, and the
# fact that it is not a change selection.
$refusal = @(Get-CamelPlanTargetRefusal -Targets $treeTargets -Tier '')
Check 'the whole tree with no -Tier is refused' ($refusal.Count -gt 0) ($refusal -join ' / ')
Check 'the refusal says the target is the whole plan tree' (@($refusal | Where-Object { $_ -like '*names the whole plan tree (4 plan file(s))*' }).Count -eq 1) ($refusal -join ' / ')
Check 'it says which layer word is missing' (@($refusal | Where-Object { $_ -like '*name the layer with -Tier fast|slow|milestone|all*' }).Count -eq 1) ($refusal -join ' / ')
Check 'it says nothing was sent to the host' (@($refusal | Where-Object { $_ -like '*nothing was sent to the host*' }).Count -eq 1) ($refusal -join ' / ')
Check 'it says it is not a change selection' (@($refusal | Where-Object { $_ -like '*not a change selection*' -and $_ -like '*no --changed was given or needed*' }).Count -eq 1) ($refusal -join ' / ')
# The sentence this replaces, kept as the thing that must not come back.
Check 'it never says the cases of this change could not be computed' (@($refusal | Where-Object { $_ -like '*could not be computed*' }).Count -eq 0) ($refusal -join ' / ')
Check 'a named layer is not refused' ((@(Get-CamelPlanTargetRefusal -Targets $treeTargets -Tier 'fast')).Count -eq 0) 'with -Tier fast the tree is allowed'
Check 'a recording is not refused, because it reads no layer' ((@(Get-CamelPlanTargetRefusal -Targets $treeTargets -Tier '' -Golden)).Count -eq 0) '-UpdateGolden names the plans it rewrites'
Check 'a directory is never refused for being a directory' ((@(Get-CamelPlanTargetRefusal -Targets $twoDirs -Tier '')).Count -eq 0) 'two directories name what they reach'

# --- 5. nothing named is no line --------------------------------------------
Check 'no target means no sentence' ((Format-CamelPlanTargetLine -Targets @() -Tier '') -eq $null) 'a null line is printed as nothing'

# --- 6. a gpu target, decided by the path and not by a word in a name -------------
# The width of a gpu run is halved, so this classification decides how many processes a run starts.
# The targets are objects, and reading the wrong field silently classified every gpu target as plain.
$realRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$gpuFile = @(Resolve-CamelPlanTarget -Values @('test/plans/gpu/gelu.plan.toml') -Root $realRoot)
Check 'a plan file under gpu/ is a gpu target' (Test-CamelGpuPlanTarget -Targets $gpuFile) ''
$gpuDir = @(Resolve-CamelPlanTarget -Values @('test/plans/gpu') -Root $realRoot)
Check 'a gpu directory is a gpu target' (Test-CamelGpuPlanTarget -Targets $gpuDir) ''
$plain = @(Resolve-CamelPlanTarget -Values @('test/plans/smoke/core.plan.toml') -Root $realRoot)
Check 'a plan outside gpu/ is not a gpu target' (-not (Test-CamelGpuPlanTarget -Targets $plain)) ''
Check 'a word containing gpu in a name is not a path segment' `
    (-not (Test-CamelGpuPlanTarget -Targets @([pscustomobject]@{ Kind = 'file'; Name = 'test/plans/feat/gpu_fusion.plan.toml' }))) ''
# --- result ------------------------------------------------------------------
Write-Host ''
if (-not $Keep) { Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue }
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0
