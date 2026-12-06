# What the gpu observation answers, exercised without a host and without a card.
#
# The generated block is taken from `camel-remote.ps1`'s own here-string and run under Git for
# Windows' bash with stubs for the two programs it starts (`camel-run`, whose two answers are the
# probe's and the sweep's, and `node`, which supplies the comparability line). So the answers the
# local side parses are stated by this test instead of waited for on a machine that has them:
#
#   * the host says it has no CUDA device          -> `state=not-applicable`, one marker line, no sweep;
#   * the probe never ran                          -> `state=noslot`, no marker, no sweep;
#   * the window is not comparable (device busy)   -> the line says so and the sweep still ran, and
#                                                     its functional reds are still judged red;
#   * a case the machine refused                   -> `refused=1`, out of the red set, named with the
#                                                     driver's own words and never counted as a red.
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

    # --- 3. the device is there and the window is not comparable ----------------------
    # A busy card makes a *timing* from that window worthless; it does not make a functional assertion
    # true or false. So the sweep still runs, and the red it prints is still the run's red.
    $busyJson = '{"comparable":false,"reason":"device busy","sentence":"load 3.00 of 8 cores, but card 0 (20000/24576 MiB in use, pid 12345 holding 19000 MiB, 78% utilization): another process was using the card(s) these cases ran on","device":{"asked":true,"cards":[{"ordinal":0,"utilPct":78,"foreign":[{"pid":12345,"usedMiB":19000}]}],"busy":[0]}}'
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 0 } -SweepText $sweepText -ComparabilityJson $busyJson
    $out = $run.Lines -join "`n"
    Check 'a device that is there is swept as before' ($out -match 'state=read' -and $out -match 'red=\[case_a\]') $out
    Check 'a busy card does not take a functional red out of the red set' ($out -match 'refused=0 red=\[case_a\]') $out
    Check 'the comparability line carries the verdict and the cards it judged' `
        ($out -match 'check=gpu-plans-comparability \{"comparable":false,"reason":"device busy".*"busy":\[0\]\}\} ordinals=0') $out
    Check 'the sweep ran under a token, as the observation always did' ($out -match 'node scripts/test\.js test/plans/gpu') $out

    # --- 4. the comparability line cannot be read --------------------------------------
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 0 } -SweepText $sweepText
    $out = $run.Lines -join "`n"
    Check 'an unread comparability answers "not read", never "busy"' `
        ($out -match 'check=gpu-plans-comparability \{"comparable":true.*not read \(load-comparable\.mjs exit 1\)') $out

    # --- 5. the machine refused a case --------------------------------------------------
    # `explicit_device_synchronization`'s own failure text: the device the case names is not there in
    # the environment the case was given. That is a refusal, and it must come out of the red set and
    # keep the driver's words -- "eleven failed" and "eleven were judged red" are different readings.
    $refusedDir = Join-Path $work 'results/case_ok'
    New-Item -ItemType Directory -Path $refusedDir -Force | Out-Null
    & $lf (Join-Path $refusedDir 'output.txt') ''
    & $lf (Join-Path $refusedDir 'stderr.txt') @'
AssertionError: error[RuntimeDiag::DeviceUnavailable]: CUDA device 0 was named by --devices but is not available: this machine has no CUDA device.
'@
    & $lf (Join-Path $refusedDir 'stdout.txt') ''
    $refusedPosix = $refusedDir.Replace('\', '/')
    $refusalSweep = @"
[camel-remote] running 4 cases
[SUMMARY] total: 4, pass: 2, fail: 2
[FAIL] case_ok [0.20s]
    [INFO] full output: $refusedPosix/ (stdout.txt, stderr.txt, output.txt, meta.json)
[FAIL] case_b [0.30s]
"@
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 1 } -SweepText $refusalSweep -ComparabilityJson $noDeviceJson
    $out = $run.Lines -join "`n"
    Check 'a case the machine refused is counted as refused, not as a red' ($out -match 'refused=1 red=\[case_b\]') $out
    Check 'the refusal keeps the driver own words' ($out -match 'check=gpu-plans-refused \[case_ok\|RuntimeDiag::DeviceUnavailable\]') $out
    Check 'the failed count still says how many cases failed' ($out -match 'fail=2 ') $out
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

# A refusal is in the row as a sentence, not as a red: the cases the machine refused did not run, and
# a reader of the reading must be able to tell that from "ran and passed" without the console.
$withRefusal = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @() `
    -Refused @([pscustomobject]@{ name = 'case_ok'; why = 'RuntimeDiag::DeviceUnavailable' }) `
    -Result ([pscustomobject]@{ excerpt = @('ok'); lines = 1; truncated = $false })
Check 'a refused case is named in the row and is not counted as a red' `
    ($withRefusal.status -eq 'pass' -and $withRefusal.severity -eq 'green' -and
        ($withRefusal.excerpt -join ' ') -match 'not run, the machine refused its resources: case_ok: RuntimeDiag::DeviceUnavailable')

# The exit code, asked of the function instead of read out of a branch: a reading whose failures were
# all refused carries no red set at all, so it is the same as a run without the gpu layer, while a
# functional red that nobody recorded is exit 5. This is the executing half; the branch checks below
# are the structural half that says nobody assigns the code along the other path.
$readGreen = [pscustomobject]@{ state = 'read'; red = @(); redMore = 0 }
$outcomeQuiet = Get-CamelGpuOutcome -Reading $readGreen -Baseline @('case_recorded')
Check 'a reading whose failures were all refused contributes no exit code' `
    ($outcomeQuiet.ExitCode -eq 0 -and @($outcomeQuiet.New).Count -eq 0 -and @($outcomeQuiet.Reds).Count -eq 0)
$readNews = [pscustomobject]@{ state = 'read'; red = @('case_b'); redMore = 0 }
$outcomeNews = Get-CamelGpuOutcome -Reading $readNews -Baseline @()
Check 'a functional red the machine did not refuse is news' `
    ($outcomeNews.ExitCode -eq 5 -and @($outcomeNews.New) -contains 'case_b')
$outcomeKnown = Get-CamelGpuOutcome -Reading $readNews -Baseline @('case_b')
Check 'a recorded red the same window printed is not news' ($outcomeKnown.ExitCode -eq 0)
$outcomeAbsent = Get-CamelGpuOutcome -Reading $null
Check 'no observation at all contributes nothing' ($outcomeAbsent.ExitCode -eq 0 -and $outcomeAbsent.Kind -eq 'absent')

# --- the not-applicable branch stays print-only ---------------------------------------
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
$notApplicableBody = Get-BranchBody $ratchet "if (`$gpuOutcome.Kind -eq 'not-applicable') {" "} elseif (`$gpuReading.state -ne 'read') {"
Check 'a host without a device has a branch of its own in the ratchet' ($notApplicableBody -ne '')
Check 'the not-applicable branch does not assign the exit code' (-not ($notApplicableBody -match '\$code\s*=')) $notApplicableBody
Check 'the not-applicable branch does not compare a red set' (-not ($notApplicableBody -match '\$gpuNew|\$gpuBaseline\b')) $notApplicableBody
Check 'the not-applicable branch says what it did not do' ($notApplicableBody -match 'nothing was compared') $notApplicableBody
# The window's verdict is printed beside the reading and is not a second decision: the ratchet must not
# branch on `$gpuComparable` any more, because a busy card does not stop a functional failure being red.
Check 'the ratchet does not branch on the window comparability' `
    (-not ($ratchet -match "elseif \(\`$gpuReading\.state -eq 'read' -and -not \`$gpuComparable\)")) $ratchet.Substring(0, [Math]::Min(400, $ratchet.Length))

# `red_more` is the one field that says a reading named only part of its reds; on these two answers
# there is no reading to name, so the line the host prints for them must say `red=[]`.
Check 'the not-applicable line the host prints has no reds to compare' `
    ($text -match 'red=\[\] red_more=0 seconds=0 state=not-applicable')
# Every line the local side parses carries the field, including the two that are not readings: a line
# without `refused=` would not match the parser and would arrive as "no observation at all".
Check 'the not-applicable line carries refused=0, so the local parser reads it' `
    ($text -match 'skip=0 refused=0 red=\[\] red_more=0 seconds=0 state=not-applicable')
Check 'the noslot line carries refused=unknown, so the local parser reads it too' `
    ($text -match 'skip=unknown refused=unknown red=\[unknown\]')
Check 'the not-applicable answer comes from the probe branch, after the probe has run' `
    ($text.IndexOf('state=not-applicable') -gt $text.IndexOf('gpu_probe_code'))

Write-Output ''
Write-Output ("{0} checks, {1} failed, {2} skipped" -f $checks, $failed, $skipped)
if ($failed -gt 0) { exit 1 }
exit 0