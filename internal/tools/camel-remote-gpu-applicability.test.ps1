# What the gpu observation answers, exercised without a host and without a card.
#
# The generated block is taken from `camel-remote.ps1`'s own here-string and run under Git for
# Windows' bash with stubs for the two programs it starts (`camel-run`, whose two answers are the
# probe's and the sweep's, and `node`, which supplies the comparability line). So the three answers
# the local side parses are stated by this test instead of waited for on a machine that has them:
#
#   * the host says it has no CUDA device          -> `state=not-applicable`, one marker line, no sweep;
#   * the probe never ran                          -> `state=noslot`, no marker, no sweep;
#   * the window is not comparable (device busy)   -> the line says so and the sweep still ran.
#
# This is a stand-in for a host without a card and for one whose cards another process holds: the
# build host has eight cards, so the first of those cannot be produced there at all, and the second
# only whenever a co-tenant happens to be running. The real host's readings are the wrapper's job;
# this file is the branch's own reading, and the hand-back says which of the two it is.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$toolPath = Join-Path $here 'camel-remote.ps1'

$checks = 0
$failed = 0
$skipped = 0
function Check($name, $condition, $message = '') {
    $script:checks++
    if ($condition) {
        Write-Output "PASS  $name"
    } else {
        $script:failed++
        Write-Output "FAIL  $name"
        if ($message) { Write-Output "        $message" }
    }
}
function Skip($name, $why) {
    $script:checks++
    $script:skipped++
    Write-Output "SKIP  $name ($why)"
}

# --- the block, as the host will read it ------------------------------------------------
$parseErrors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($toolPath, [ref]$null, [ref]$parseErrors)
Check 'the tool parses' (@($parseErrors).Count -eq 0) (($parseErrors | ForEach-Object { $_.Message }) -join '; ')

$blocks = @($ast.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $node.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $node.Left.VariablePath.UserPath -eq 'gpuBlock' -and
            $node.Right -is [System.Management.Automation.Language.CommandExpressionAst] -and
            $node.Right.Expression -is [System.Management.Automation.Language.ExpandableStringExpressionAst]
        }, $true))
Check 'the gpu block is generated as one here-string assignment' ($blocks.Count -ge 1) "found $($blocks.Count)"
$raw = $blocks[$blocks.Count - 1].Right.Expression.Extent.Text

# The escapes the host must not see: a `` `$ `` is a dollar this file meant literally. The extent
# includes the here-string's own delimiters, and those are for PowerShell, not for bash.
$text = [regex]::Replace($raw, '`\$', '$')
$text = [regex]::Replace($text, '``', '`')
$text = [regex]::Replace($text, '^\s*@"\r?\n', '')
$text = [regex]::Replace($text, '\r?\n"@\s*$', "`n")

$gpuName = 'gpu-plans'
$shownGpu = 'node scripts/test.js test/plans/gpu --jobs 2 --tier fast,slow'
$work = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-gpu-applicability-' + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null
$scratch = Join-Path $work 'scratch'
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
$bin = Join-Path $work 'bin'
New-Item -ItemType Directory -Path $bin -Force | Out-Null
$scratchPosix = $scratch.Replace('\', '/')

# The values this file would have interpolated. Each one is named, so a placeholder this test does
# not know is a failure and not a run against an empty path.
$substitutions = [ordered]@{
    '$($gpuObservationName)' = $gpuName
    '$gpuObservationName'    = $gpuName
    '$shownGpu'              = $shownGpu
    '$gpuJobs'               = '2'
    '$remoteScratch'         = $scratchPosix
    '$gpuReadingFile'        = "$scratchPosix/$gpuName.out"
    '$gpuCompareFile'        = "$scratchPosix/$gpuName-comparability.json"
}
foreach ($key in $substitutions.Keys) { $text = $text.Replace($key, $substitutions[$key]) }
$leftover = [regex]::Matches($text, '\$\((gpuObservationName|shownGpu|gpuJobs|remoteScratch|gpuReadingFile|gpuCompareFile)\)|\$(gpuObservationName|shownGpu|gpuJobs|remoteScratch|gpuReadingFile|gpuCompareFile)\b')
Check 'every value the block interpolates is one this test states' ($leftover.Count -eq 0) (($leftover | ForEach-Object { $_.Value }) -join ', ')

# --- the stubs the block starts --------------------------------------------------------
$camelRun = Join-Path $bin 'camel-run'
$nodeStub = Join-Path $bin 'node'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$lf = { param($path, $body) [System.IO.File]::WriteAllText($path, ($body -replace "`r`n", "`n"), $utf8) }
& $lf $camelRun @'
#!/usr/bin/env bash
case "$*" in
    *have-cuda-device*)
        [ -n "$STUB_PROBE_TEXT" ] && printf '%s\n' "$STUB_PROBE_TEXT"
        exit "${STUB_PROBE_CODE:-0}"
        ;;
    *)
        [ -n "$STUB_SWEEP_TEXT" ] && printf '%s\n' "$STUB_SWEEP_TEXT"
        exit "${STUB_SWEEP_CODE:-0}"
        ;;
esac
'@
& $lf $nodeStub @'
#!/usr/bin/env bash
case "$1" in
    test/tools/load-comparable.mjs)
        if [ -n "$STUB_COMPARABILITY_FILE" ] && [ -s "$STUB_COMPARABILITY_FILE" ]; then
            cat "$STUB_COMPARABILITY_FILE"
            exit 0
        fi
        exit "${STUB_COMPARABILITY_CODE:-1}"
        ;;
    *) exit 0 ;;
esac
'@

. (Join-Path $PSScriptRoot 'git-bash.ps1')
$bash = Get-GitBash
if (-not $bash) {
    Skip 'the generated block answers "no device", "no probe" and "not comparable"' 'no Git for Windows bash on this machine'
    Write-Output ''
    Write-Output ("{0} checks, {1} failed, {2} skipped" -f $checks, $failed, $skipped)
    exit 0
}

# The block is run by the host's bash with `set -u` in force there; the same here, so a variable the
# block forgot to bind fails this test the same way it would fail a run.
$scriptFile = Join-Path $work 'gpu-block.sh'
& $lf $scriptFile $text

$savedPath = $env:PATH
$saved = @{}
foreach ($name in @('CAMEL_RUN', 'STUB_PROBE_CODE', 'STUB_PROBE_TEXT', 'STUB_SWEEP_CODE', 'STUB_SWEEP_TEXT', 'STUB_COMPARABILITY_FILE', 'STUB_COMPARABILITY_CODE')) {
    $saved[$name] = [Environment]::GetEnvironmentVariable($name)
}

function Invoke-GpuBlock {
    param([hashtable]$Env, [string]$SweepText = '', [string]$ComparabilityJson = '')
    $env:PATH = ($bin + ';' + $savedPath)
    $env:CAMEL_RUN = $camelRun.Replace('\', '/')
    $env:CAMEL_LANE = ''
    $env:CAMEL_BRANCH = ''
    $env:STUB_PROBE_CODE = "$($Env.ProbeCode)"
    $env:STUB_PROBE_TEXT = [string]$Env.ProbeText
    $env:STUB_SWEEP_CODE = "$($Env.SweepCode)"
    $env:STUB_SWEEP_TEXT = $SweepText
    $comparabilityFile = Join-Path $work 'comparability.json'
    if ($ComparabilityJson) { [System.IO.File]::WriteAllText($comparabilityFile, $ComparabilityJson, $utf8) } else { Remove-Item -LiteralPath $comparabilityFile -Force -ErrorAction SilentlyContinue }
    $env:STUB_COMPARABILITY_FILE = if ($ComparabilityJson) { $comparabilityFile.Replace('\', '/') } else { '' }
    $env:STUB_COMPARABILITY_CODE = '1'
    $lines = @(& $bash '-c' "set -u`n. '$($scriptFile.Replace('\', '/'))'" 2>&1 | ForEach-Object { "$_" })
    return [pscustomobject]@{ Lines = $lines; Code = $LASTEXITCODE }
}

$sweepText = @'
[camel-remote] running 4 cases
[SUMMARY] total: 4, pass: 3, fail: 1
[FAIL] case_a [0.20s]
'@
$noDeviceJson = '{"comparable":true,"reason":null,"sentence":"load 3.00 of 8 cores","device":{"asked":true,"cards":[],"busy":[],"readError":""}}'

try {
    # --- 1. the host has no device -----------------------------------------------------
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 1; ProbeText = 'CUDA device 0 is not available (tiles:available() is false)'; SweepCode = 0 } -ComparabilityJson $noDeviceJson
    $out = $run.Lines -join "`n"
    Check 'the block itself runs under bash with set -u' ($run.Code -eq 0) (($run.Lines | Select-Object -Last 5) -join ' | ')
    Check 'a host without a device prints state=not-applicable' ($out -match 'state=not-applicable') $out
    Check 'the probe sentence travels to the local side as the marker' `
        ($out -match '__CAMEL_REMOTE_GPU_NOT_APPLICABLE__ CUDA device 0 is not available \(tiles:available\(\) is false\)') $out
    Check 'nothing was swept on a host without a device' (-not ($out -match 'scripts/test\.js test/plans/gpu')) $out
    Check 'and no comparability line was asked of that host' (-not ($out -match 'check=gpu-plans-comparability')) $out
    Check 'the gpu block still ends with its exit line' ($out -match 'gpu-plans: exit 0') $out

    # --- 2. the probe never ran --------------------------------------------------------
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 1; ProbeText = '[camel-run] no token within 300 s'; SweepCode = 0 } -ComparabilityJson $noDeviceJson
    $out = $run.Lines -join "`n"
    Check 'a probe that never ran prints state=noslot, not not-applicable' ($out -match 'state=noslot' -and $out -notmatch 'state=not-applicable') $out
    Check 'a probe that never ran prints no not-applicable marker' (-not ($out -match '__CAMEL_REMOTE_GPU_NOT_APPLICABLE__')) $out
    Check 'a probe that never ran sweeps nothing either' (-not ($out -match 'scripts/test\.js test/plans/gpu')) $out

    # --- 3. the device is there and the window is comparable ---------------------------
    $busyJson = '{"comparable":false,"reason":"device busy","sentence":"load 3.00 of 8 cores, but card 0 (20000/24576 MiB in use, pid 12345 holding 19000 MiB, 78% utilization): another process was using the card(s) these cases ran on","device":{"asked":true,"cards":[{"ordinal":0,"utilPct":78,"foreign":[{"pid":12345,"usedMiB":19000}]}],"busy":[0]}}'
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 0 } -SweepText $sweepText -ComparabilityJson $busyJson
    $out = $run.Lines -join "`n"
    Check 'a device that is there is swept as before' ($out -match 'state=read' -and $out -match 'red=\[case_a\]') $out
    Check 'the comparability line carries the verdict and the cards it judged' `
        ($out -match 'check=gpu-plans-comparability \{"comparable":false,"reason":"device busy".*"busy":\[0\]\}\} ordinals=0') $out
    Check 'the sweep ran under a token, as the observation always did' ($out -match 'node scripts/test\.js test/plans/gpu') $out

    # --- 4. the comparability line cannot be read --------------------------------------
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 0 } -SweepText $sweepText
    $out = $run.Lines -join "`n"
    Check 'an unread comparability answers "not read", never "busy"' `
        ($out -match 'check=gpu-plans-comparability \{"comparable":true.*not read \(load-comparable\.mjs exit 1\)') $out
} finally {
    foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
    $env:PATH = $savedPath
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

# --- the rows those answers become -----------------------------------------------------
. (Join-Path $here 'camel-remote-checkers.ps1')
$judgedGreen = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @() `
    -Result ([pscustomobject]@{ excerpt = @('ok'); lines = 1; truncated = $false })
Check 'a judged green window writes a pass row with severity green' `
    ($judgedGreen.status -eq 'pass' -and $judgedGreen.severity -eq 'green' -and $judgedGreen.decides -eq $false)
$judgedRed = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @('case_a') `
    -Result ([pscustomobject]@{ excerpt = @('case_a'); lines = 1; truncated = $false })
Check 'a judged red window writes a fail row with severity red and keeps its excerpt' `
    ($judgedRed.status -eq 'fail' -and $judgedRed.severity -eq 'red' -and ($judgedRed.excerpt -join ' ') -match 'case_a')

$noDevice = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'not-applicable' -Reason 'CUDA device 0 is not available (tiles:available() is false)'
Check 'no device writes skipped / none / decides=false, and the probe sentence is the row' `
    ($noDevice.status -eq 'skipped' -and $noDevice.severity -eq 'none' -and $noDevice.decides -eq $false -and
        ($noDevice.excerpt -join ' ') -match 'tiles:available\(\) is false')

$notComparable = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'not-comparable' -Reason 'card 0 held by pid 12345, 78% utilization'
Check 'a window that is not comparable writes not-comparable / none / decides=false, and never red' `
    ($notComparable.status -eq 'not-comparable' -and $notComparable.severity -eq 'none' -and
        $notComparable.decides -eq $false -and ($notComparable.excerpt -join ' ') -match 'pid 12345')

# --- the exit code and the ratchet are not reached on those answers --------------------
$toolText = [System.IO.File]::ReadAllText($toolPath)
$ratchetStart = $toolText.IndexOf("if (`$null -ne `$gpuReading) {")
Check 'the gpu ratchet block is found' ($ratchetStart -ge 0)
$ratchet = if ($ratchetStart -ge 0) { $toolText.Substring($ratchetStart) } else { '' }
function Get-BranchBody([string]$source, [string]$header, [string]$nextHeader) {
    $start = $source.IndexOf($header)
    if ($start -lt 0) { return '' }
    $stop = if ($nextHeader) { $source.IndexOf($nextHeader, $start) } else { -1 }
    if ($stop -lt 0) { $stop = $source.Length }
    return $source.Substring($start, $stop - $start)
}
$notApplicableBody = Get-BranchBody $ratchet "if (`$gpuReading.state -eq 'not-applicable') {" "} elseif (`$gpuReading.state -eq 'read'"
$notComparableBody = Get-BranchBody $ratchet "} elseif (`$gpuReading.state -eq 'read' -and -not `$gpuComparable) {" "} elseif (`$gpuReading.state -ne 'read') {"
Check 'a host without a device has a branch of its own in the ratchet' ($notApplicableBody -ne '')
Check 'a window that is not comparable has a branch of its own in the ratchet' ($notComparableBody -ne '')

foreach ($pair in @(
        @{ label = 'not-applicable'; body = $notApplicableBody }
        @{ label = 'not-comparable'; body = $notComparableBody }
    )) {
    # The two answers are print-only on purpose: a red the machine's state explains must not become
    # this run's exit code, and a red nobody may act on must not enter the set the ratchet compares.
    Check "the $($pair.label) branch does not assign the exit code" (-not ($pair.body -match '\$code\s*=')) $pair.body
    Check "the $($pair.label) branch does not compare a red set" (-not ($pair.body -match '\$gpuNew|\$gpuBaseline\b')) $pair.body
    Check "the $($pair.label) branch says what it did not do" ($pair.body -match 'nothing was compared') $pair.body
}

# `red_more` is the one field that says a reading named only part of its reds; on these two answers
# there is no reading to name, so the line the host prints for them must say `red=[]`.
Check 'the not-applicable line the host prints has no reds to compare' `
    ($text -match 'red=\[\] red_more=0 seconds=0 state=not-applicable')
Check 'the not-applicable answer comes from the probe branch, after the probe has run' `
    ($text.IndexOf('state=not-applicable') -gt $text.IndexOf('gpu_probe_code'))

Write-Output ''
Write-Output ("{0} checks, {1} failed, {2} skipped" -f $checks, $failed, $skipped)
if ($failed -gt 0) { exit 1 }
exit 0