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

    # --- 6. one reading, three answers ---------------------------------------------------
    # The same summary line can report three different things, and each must land in its own place:
    # the machine refused the resources (not run), the window could not read the case's own timing
    # (not comparable), or the code answered wrongly (red). The first is the language's own words in
    # the case's files, the second is the runner's own `cpu_ms`/`timeout_ms` in its `meta.json` and the
    # window's verdict, and the third is neither. All three are read by the host, so the list a red
    # table is compared with has only the case a person can act on.
    # The `meta.json` these cases carry is the runner's own shape: `JSON.stringify(record, null, 2)`,
    # with `failures` as a block of one-line strings. Written the same way here (Windows PowerShell
    # puts two spaces after a name's colon, which the runner never does), so the block reader
    # is exercised against the format it will meet.
    $classes = @(
        @{ name = 'case_refused'; stderr = 'AssertionError: error[RuntimeDiag::DeviceUnavailable]: CUDA device 0 was named by --devices but is not available.'; meta = $null },
        @{ name = 'case_slow'; stderr = ''; meta = @{
                test = 'case_slow'; status = 'fail'; cpu_ms = 25650; timeout_ms = 60000
                failures = @('used 25650 ms of CPU against a 60000 ms timeout, below the 4x margin: the bound is the work''s own time, not a bound (raise it with a stated reason, or make the test do less). The wall clock read 30000 ms, which on a shared host is the neighbours''')
            } },
        @{ name = 'case_red'; stderr = 'AssertionError: twice is not one resident call'; meta = $null },
        @{ name = 'case_both'; stderr = ''; meta = @{
                test = 'case_both'; status = 'fail'; cpu_ms = 25650; timeout_ms = 60000
                failures = @('expected exit 0, got exit 1', 'used 25650 ms of CPU against a 60000 ms timeout, below the 4x margin')
            } }
    )
    $classSweep = New-Object System.Text.StringBuilder
    [void]$classSweep.AppendLine('[camel-remote] running 4 cases')
    [void]$classSweep.AppendLine('[SUMMARY] total: 4, pass: 0, fail: 4')
    foreach ($c in $classes) {
        $dir = Join-Path $work ('results/' + $c.name)
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
        & $lf (Join-Path $dir 'output.txt') ''
        & $lf (Join-Path $dir 'stdout.txt') ''
        & $lf (Join-Path $dir 'stderr.txt') $c.stderr
        if ($c.meta) { & $lf (Join-Path $dir 'meta.json') (($c.meta | ConvertTo-Json -Depth 4) -replace '(?m)^(\s*"[^"]+":)\s+', '$1 ') }
        [void]$classSweep.AppendLine(('[FAIL] {0} [0.10s]' -f $c.name))
        [void]$classSweep.AppendLine(('    [INFO] full output: {0}/ (stdout.txt, stderr.txt, output.txt, meta.json)' -f $dir.Replace('\', '/')))
    }
    $run = Invoke-GpuBlock -Env @{ ProbeCode = 0; ProbeText = 'true'; SweepCode = 1 } -SweepText $classSweep.ToString() -ComparabilityJson $busyJson
    $out = $run.Lines -join "`n"
    Check 'a refused case, an unreadable timing and functional failures are three answers' `
        ($out -match 'refused=1 ' -and $out -match 'red=\[case_red,case_both\]') $out
    Check 'a case that failed an assertion as well as its margin stays a red' `
        ($out -notmatch 'incomparable \[[^]]*case_both') $out
    Check 'the unreadable timing is named apart instead of red' ($out -match 'check=gpu-plans-incomparable \[case_slow\]') $out
    Check 'the refused case keeps the language own words' `
        ($out -match 'check=gpu-plans-refused \[case_refused\|RuntimeDiag::DeviceUnavailable\]') $out
    Check 'the other two are not in the red line' ($out -notmatch 'red=\[[^]]*case_slow' -and $out -notmatch 'red=\[[^]]*case_refused') $out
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
    ($judgedGreen.status -eq 'pass' -and $judgedGreen.severity -eq 'green' -and $judgedGreen.decides -eq $true)
$judgedRed = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @('case_a') `
    -Result ([pscustomobject]@{ excerpt = @('case_a'); lines = 1; truncated = $false })
Check 'a judged red window writes a fail row with severity red and keeps its excerpt' `
    ($judgedRed.status -eq 'fail' -and $judgedRed.severity -eq 'red' -and ($judgedRed.excerpt -join ' ') -match 'case_a')

$noDevice = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'not-applicable' -Reason 'CUDA device 0 is not available (tiles:available() is false)'
Check 'no device writes skipped / none, and the probe sentence is the row' `
    ($noDevice.status -eq 'skipped' -and $noDevice.severity -eq 'none' -and $noDevice.decides -eq $true -and
        ($noDevice.excerpt -join ' ') -match 'tiles:available\(\) is false')

# A refusal is in the row as a sentence, not as a red: the cases the machine refused did not run, and
# a reader of the reading must be able to tell that from "ran and passed" without the console.
$withRefusal = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @() `
    -Refused @([pscustomobject]@{ name = 'case_ok'; why = 'RuntimeDiag::DeviceUnavailable' }) `
    -Result ([pscustomobject]@{ excerpt = @('ok'); lines = 1; truncated = $false })
Check 'a refused case is named in the row and is not counted as a red' `
    ($withRefusal.status -eq 'pass' -and $withRefusal.severity -eq 'green' -and
        ($withRefusal.excerpt -join ' ') -match 'not run, the machine refused its resources: case_ok: RuntimeDiag::DeviceUnavailable')

# The three answers in one row, with the counts a reader of the reading gets instead of the console: the
# functional failure is what the row is red for, and the other two are named with their own words so
# "three failed" does not read as "three were judged red".
$threeAnswers = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 1 -Kind 'judged' -Reds @('case_red', 'case_both') `
    -Refused @([pscustomobject]@{ name = 'case_refused'; why = 'RuntimeDiag::DeviceUnavailable' }) `
    -Incomparable @('case_slow') -Skipped @('case_off.jit', 'case_probe') -Window 'load 34.24 of 32 cores: a timing taken in this window states the scheduling' `
    -Reading ([pscustomobject]@{ total = 4; pass = 0; fail = 4; skip = 0; refused = 1 })
$threeText = $threeAnswers.excerpt -join ' '
Check 'the row is red for the functional failures and says how many of each it had' `
    ($threeAnswers.status -eq 'fail' -and $threeAnswers.severity -eq 'red' -and $threeAnswers.decides -eq $true -and
        $threeText -match 'total=4 pass=0 fail=4 skip=0 refused=1; not comparable: 1; red: 2') $threeText
Check 'the refused case is named in the row with the language own words' `
    ($threeText -match 'not run, the machine refused its resources: case_refused: RuntimeDiag::DeviceUnavailable') $threeText
Check 'the unreadable timing is named in the row as neither red nor a pass' `
    ($threeText -match 'not comparable in this window, so not red and not a pass.*case_slow') $threeText
Check 'the skipped cases are named on a line of their own' ($threeAnswers.excerpt -contains 'skipped: case_off.jit, case_probe') $threeText
Check 'the functional reds are named last, as the reds' ($threeText -match 'red: case_red, case_both') $threeText
Check 'the row writes every line it has, and says none of it was cut' `
    ($threeAnswers.lines -eq @($threeAnswers.excerpt).Count -and $threeAnswers.truncated -eq $false)
Check 'the row carries the window own sentence, so the counts can be read against it' `
    ($threeText -match 'the window this sweep ran in: load 34.24 of 32 cores') $threeText
$onlyUnread = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 1 -Kind 'judged' -Reds @() `
    -Incomparable @('case_slow') `
    -Reading ([pscustomobject]@{ total = 2; pass = 0; fail = 2; skip = 0; refused = 0 }) `
    -Result ([pscustomobject]@{ excerpt = @(); lines = 0; truncated = $false })
Check 'a row whose failures are all unreadable is skipped, not red' `
    ($onlyUnread.status -eq 'skipped' -and $onlyUnread.severity -eq 'none' -and $onlyUnread.decides -eq $true)

# What the reading says, asked of the function instead of read out of a branch: a reading whose failures
# were all refused carries no red set at all, so it is the same as a run without the gpu layer, while a
# functional red that nobody recorded is news. The function says news and does not say exit code: the
# run's exit code reports that the reading came back, and the branch checks below are the structural
# half that says nothing in the ratchet assigns it.
$readGreen = [pscustomobject]@{ state = 'read'; red = @(); redMore = 0 }
$outcomeQuiet = Get-CamelGpuOutcome -Reading $readGreen -Baseline @('case_recorded')
Check 'a reading whose failures were all refused has nothing to report' `
    (-not $outcomeQuiet.News -and @($outcomeQuiet.New).Count -eq 0 -and @($outcomeQuiet.Reds).Count -eq 0)
$readNews = [pscustomobject]@{ state = 'read'; red = @('case_b'); redMore = 0 }
$outcomeNews = Get-CamelGpuOutcome -Reading $readNews -Baseline @()
Check 'a functional red the machine did not refuse is news' `
    ($outcomeNews.News -and @($outcomeNews.New) -contains 'case_b')
$outcomeKnown = Get-CamelGpuOutcome -Reading $readNews -Baseline @('case_b')
Check 'a recorded red the same window printed is not news' (-not $outcomeKnown.News)
$outcomeAbsent = Get-CamelGpuOutcome -Reading $null
Check 'no observation at all reports nothing' (-not $outcomeAbsent.News -and $outcomeAbsent.Kind -eq 'absent')
Check 'the outcome says news, and no exit code' `
    (-not ($outcomeNews.PSObject.Properties.Name -contains 'ExitCode'))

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
# The run's exit code is not this observation's to set, in either direction: it says the reading came
# back, and a red of this layer is a line of the reading. An assignment here would give that number a
# second meaning, and a gate that stops for a busy host stops for the wrong reason.
$ratchetBody = Get-BranchBody $ratchet "if (`$null -ne `$gpuReading) {" "if (`$null -ne `$planStartedAt) {"
Check 'the gpu ratchet does not assign the run''s exit code' `
    ($ratchetBody -ne '' -and -not ($ratchetBody -match '\$code\b\s*=')) $ratchetBody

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

# --- the local side takes the line it printed -------------------------------------------
# Everything above states what the host prints. This section is the other half: the pump that
# folds those lines into the run. Its summary parse read the groups out of `$Matches` and then
# matched again for `refused`, which replaced them -- so `red`, `red_more`, `seconds` and `state`
# came back empty, and a sweep that printed `state=read` reached the comparison as "the sweep
# printed no summary". The host side stayed green throughout, which is why a test of the printing
# alone cannot see it: the line below is the one this observation printed, character for character.
$pumpAssignments = @($ast.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $node.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $node.Left.VariablePath.UserPath -eq 'processRemoteLine'
        }, $true))
if ($pumpAssignments.Count -ne 1) { throw "expected one `$processRemoteLine assignment, found $($pumpAssignments.Count)" }
$processRemoteLine = $pumpAssignments[0].Right.Expression.ScriptBlock.GetScriptBlock()
# The pump is dot-sourced in production, so it assigns into this file's scope and the names below
# are the ones it writes. `Publish-Run` and friends draw the panel and are not what is judged here;
# `$planStartedAt` and `-NoBuild` put the pump past its build-phase branch, which is where the
# checks stage has it when these lines arrive.
$ansiPattern = [string][char]27 + '\[[0-9;]*m'
$gpuObservationName = 'gpu-plans'
$gpuReading = $null
$gpuEvidence = @{}
$gpuSkipped = @()
$gpuRefused = @()
$gpuComparabilityText = ''
$gpuNotApplicable = ''
$publishClock = @{ at = (Get-Date) }
$planStartedAt = Get-Date
$syncedAt = Get-Date
$NoBuild = $true
# The pump asks every line for these two before it reaches the reading.
. (Join-Path $here 'camel-remote-run.ps1')
. (Join-Path $here 'camel-remote-goldens.ps1')
$runMarkers = Get-CamelRunMarkers
$goldenBlock = New-CamelGoldenBlock
$run = [pscustomobject]@{ phase = 'checks'; lastLine = ''; tokens = 0; pool = $null }
function Publish-Run { }
function Set-BuildPhase { param($phase, $line) }
function Add-PhaseMark { param($name) }
function Update-BuildProgress { param($line) }
function Update-TestProgress { param($line) }

$readingLine = 'check=gpu-plans total=187 pass=170 fail=13 skip=4 refused=0 red=[returned_loss_pullback,f32_gemm_dispatch,label_loss_and_faults,take_rows,loop_boundaries_faults_permissions,nofallback.operator_without_a_program_is_a_compile_error,resident_loop_declares_its_blocks,softmax_operators,gelu_operators,layer_norm_operators,rodinia_hotspot_recurrence,range_used_only_for_plan,strict_sum_bits] red_more=0 seconds=229 state=read mode=report'
$evidenceLine = 'check=gpu-plans-evidence [returned_loss_pullback|0x04000051;f32_gemm_dispatch|-;label_loss_and_faults|-;take_rows|-;loop_boundaries_faults_permissions|effect-id-g2n0-kind-DATA-label-1-2-origi;nofallback.operator_without_a_program_is_a_compile_error|0x04000051;resident_loop_declares_its_blocks|-;softmax_operators|TILES-PLACEMENT-body-host-body-fact-gpu-;gelu_operators|TILES-PLACEMENT-body-host-body-fact-gpu-;layer_norm_operators|TILES-PLACEMENT-body-host-body-fact-gpu-;rodinia_hotspot_recurrence|3x7-steps-2-transfers-21-608-84-12-348-8;range_used_only_for_plan|0x04000051;strict_sum_bits|-]'
$skippedLine = 'check=gpu-plans-skipped [value_gradient.nvm,value_gradient.fvm,value_gradient.jit,nofallback.one_diagnostic_lists_every_refused_operator]'
$refusedLine = 'check=gpu-plans-refused [tensor_add_arr|CUDA out of memory]'
$comparabilityLine = 'check=gpu-plans-comparability ' + $busyJson + ' ordinals=0'
foreach ($line in @($readingLine, $evidenceLine, $skippedLine, $refusedLine, $comparabilityLine)) {
    . $processRemoteLine $line 6>$null
}

$expectedReds = 'returned_loss_pullback,f32_gemm_dispatch,label_loss_and_faults,take_rows,loop_boundaries_faults_permissions,nofallback.operator_without_a_program_is_a_compile_error,resident_loop_declares_its_blocks,softmax_operators,gelu_operators,layer_norm_operators,rodinia_hotspot_recurrence,range_used_only_for_plan,strict_sum_bits'
$wantReading = "read|total=187 pass=170 fail=13 skip=4 refused=0 reds=$expectedReds red_more=0 seconds=229 state=read"
$gotReading = if ($null -eq $gpuReading) {
    'no reading'
} else {
    'read|total={0} pass={1} fail={2} skip={3} refused={4} reds={5} red_more={6} seconds={7} state={8}' -f `
        $gpuReading.total, $gpuReading.pass, $gpuReading.fail, $gpuReading.skip, $gpuReading.refused,
        (@($gpuReading.red) -join ','), $gpuReading.redMore, $gpuReading.seconds, $gpuReading.state
}
$gotRefusal = if (@($gpuRefused).Count -eq 1) { "$($gpuRefused[0].name)|$($gpuRefused[0].why)" } else { "count=$(@($gpuRefused).Count)" }
Check 'the local side reads the line it printed: the reading, its evidence, its refusals and the window' `
    ($gotReading -eq $wantReading -and $gotRefusal -eq 'tensor_add_arr|CUDA out of memory' -and
        $gpuEvidence.Count -eq 13 -and @($gpuSkipped).Count -eq 4 -and $gpuComparabilityText -eq $busyJson) `
    "reading=$gotReading`n        evidence=$($gpuEvidence.Count) skipped=$(@($gpuSkipped).Count) refused=$gotRefusal comparability=$gpuComparabilityText"

# --- a name that holds brackets of its own ------------------------------------------------
# The runner reports a file a run left in the checkout under the name `[TREE]`, and that name stands in
# the red list beside the cases: the list ends at the line's fixed text, not at the first bracket.
$gpuReading = $null
. $processRemoteLine 'check=gpu-plans total=211 pass=152 fail=2 skip=57 refused=0 red=[case_a,case_b,[TREE]] red_more=0 seconds=424 state=read mode=report' 6>$null
Check 'a red list with a bracketed name is read whole' `
    ($null -ne $gpuReading -and $gpuReading.state -eq 'read' -and (@($gpuReading.red) -join ',') -eq 'case_a,case_b,[TREE]') `
    "reading=$(if ($null -eq $gpuReading) { 'none' } else { @($gpuReading.red) -join ',' })"

# --- a sweep that was not read is not a reading --------------------------------------------
# `state=noslot` / `state=nosummary` print `unknown` for every count and for the red list. The line is
# parsed to "no value" (never 0, never a case named unknown), and its row says "not run" -- no throw,
# neither red nor green, no counts.
$noslotLine = 'check=gpu-plans total=unknown pass=unknown fail=unknown skip=unknown refused=unknown red=[unknown] red_more=0 seconds=0 state=noslot mode=report'
$nosummaryLine = 'check=gpu-plans total=unknown pass=unknown fail=unknown skip=unknown refused=0 red=[unknown] red_more=0 seconds=12 state=nosummary mode=report'
foreach ($unreadCase in @(@('noslot', $noslotLine), @('nosummary', $nosummaryLine))) {
    $stateName = $unreadCase[0]
    $gpuReading = $null
    . $processRemoteLine $unreadCase[1] 6>$null
    Check "a $stateName line is read as state=$stateName" ($null -ne $gpuReading -and $gpuReading.state -eq $stateName)
    Check "a $stateName line has no red name and no counts (unknown is no value, not 0)" `
        (@($gpuReading.red).Count -eq 0 -and $null -eq $gpuReading.total -and $null -eq $gpuReading.fail -and $null -eq $gpuReading.pass)
    $unreadOutcome = Get-CamelGpuOutcome -Reading $gpuReading
    Check "a $stateName reading is an unread outcome, not a judged one" ($unreadOutcome.Kind -eq 'unread')
    $row = $null
    $threw = $false
    try {
        $row = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'not-run' -Reds @($gpuReading.red) `
            -Reason "not run (state=$stateName)" -Reading $gpuReading
    } catch { $threw = $true }
    Check "a $stateName row is built without throwing" (-not $threw -and $null -ne $row)
    Check "a $stateName row says not run, is neither red nor green, and has no reds" `
        ($row.status -eq 'skipped' -and $row.severity -eq 'none' -and @($row.reds).Count -eq 0 -and
            ($row.excerpt -join ' ') -match "not run \(state=$stateName\)")
    # Even a judged row handed such a reading must not throw on the missing count.
    $judgedOnUnread = $null
    try { $judgedOnUnread = Get-CamelGpuCheckEntry -Name 'gpu-plans' -Exit 0 -Kind 'judged' -Reds @() -Reading $gpuReading } catch { }
    Check "a judged row handed a $stateName reading does not throw on the missing count" ($null -ne $judgedOnUnread)
}
Check 'the call site writes every outcome that is not judged as a not-run row' `
    ($toolText -match "default \{ 'not-run' \}")

Write-Output ''
Write-Output ("{0} checks, {1} failed, {2} skipped" -f $checks, $failed, $skipped)
if ($failed -gt 0) { exit 1 }
exit 0