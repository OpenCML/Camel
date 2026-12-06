# `-FetchFile` names one file of one run, and the run's log directory used to be named after a clock
# the caller could not know. Taking "the newest directory" instead fetched the wrong file whenever
# another, shorter runner invocation appeared in the same host checkout after the real one: its
# nearly empty `summary.json` was read in place of the full one.
#
# What is fixed here: every plan run the tool starts has its own name, the host script hands it to the
# runner as CAMEL_TEST_RUN_NAME, and `-FetchFile <suffix> -FromThisRun` reads the suffix from exactly
# that run's directory. The pieces that decide the answer -- what a run is called, what a suffix may
# name, where the file lands, and the one question the host is asked -- are pure and are tested here.
#
#   powershell -NoProfile -File internal/tools/camel-remote-fetch.test.ps1
#
# Everything here is local: no host, no build, no checkout modified.

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

# The helper is the thing under test: when it lacks a function below, every check that needs it is red.
$helper = Join-Path $PSScriptRoot 'camel-remote-fetch.ps1'
if (Test-Path $helper) {
    . $helper
}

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

function Refusal {
    param([scriptblock]$Do)
    try {
        & $Do | Out-Null
        return ''
    } catch {
        return $_.Exception.Message
    }
}

Write-Host 'camel-remote-fetch: -FetchFile <suffix> -FromThisRun'

# --- 1. what a run is called -------------------------------------------------
# A plain name, the same rule the runner applies to CAMEL_TEST_RUN_NAME; and one per invocation.
$nameA = New-CamelRunName
$nameB = New-CamelRunName
Check 'a made run name is a plain name' ((Test-CamelRunName -Name $nameA) -and (Test-CamelRunName -Name $nameB)) "$nameA / $nameB"
Check 'a made run name carries the local clock and the local pid' ($nameA -match ('^\d{8}_\d{6}_' + $PID + '_[a-z0-9]{4}$')) $nameA
Check 'two invocations get two names' ($nameA -ne $nameB) "$nameA / $nameB"
Check 'a name with a path separator is not a run name' (-not (Test-CamelRunName -Name 'a/b'))
Check 'a name that climbs is not a run name' ((-not (Test-CamelRunName -Name '..')) -and (-not (Test-CamelRunName -Name '../x')))
Check 'a backslash name is not a run name' (-not (Test-CamelRunName -Name 'a\b'))
Check 'an empty name is not a run name' (-not (Test-CamelRunName -Name ''))

Check 'a made run name is recognised as made' ((Test-CamelMadeRunName -Name $nameA) -and (Test-CamelMadeRunName -Name $nameB)) "$nameA / $nameB"
Check 'fail and summary.json are not made run names' ((-not (Test-CamelMadeRunName -Name 'fail')) -and (-not (Test-CamelMadeRunName -Name 'summary.json')))
Check 'a name with an extra digit is not a made run name' (-not (Test-CamelMadeRunName -Name ($nameA + '1')))
Check 'a run another tool named is still a plain run name' ((Test-CamelRunName -Name 'batch99-r1') -and (-not (Test-CamelMadeRunName -Name 'batch99-r1')))
$runNameDefinitions = @(Get-Content -LiteralPath $helper | Where-Object { $_ -match '^function Test-CamelRunName\s*\{' }).Count
Check 'one function per name in the fetch helpers' ($runNameDefinitions -eq 1) "$runNameDefinitions definition(s)"

# --- 2. what a suffix may name ----------------------------------------------
# A suffix names a file *inside* the run's log directory (`fail/<case>.nvm/stdout.txt`). It may not
# name the live checkout, and it may not climb out of the run: `-FromThisRun` is a way to read a log,
# not a way to fetch any file on the host.
Check 'a failure log suffix is kept as written' `
    ((Resolve-CamelFetchSuffix -Suffix 'fail/transforms/x.nvm/stdout.txt') -eq 'fail/transforms/x.nvm/stdout.txt')
Check 'a leading ./ is dropped' `
    ((Resolve-CamelFetchSuffix -Suffix './fail/x/stdout.txt') -eq 'fail/x/stdout.txt')
$empty = Refusal { Resolve-CamelFetchSuffix -Suffix '' }
Check 'an empty suffix is refused, by the flag it came from' ($empty -like '*-FetchFile*FromThisRun*') $empty
$rooted = Refusal { Resolve-CamelFetchSuffix -Suffix '/etc/passwd' }
Check 'a rooted suffix is refused' ($rooted -like '*-FetchFile*FromThisRun*') $rooted
$climb = Refusal { Resolve-CamelFetchSuffix -Suffix 'fail/../../src/main.cpp' }
Check 'a suffix that climbs out of the run is refused' ($climb -like '*-FetchFile*FromThisRun*') $climb
$backslash = Refusal { Resolve-CamelFetchSuffix -Suffix 'fail\x\stdout.txt' }
Check 'a backslash suffix is refused: the host splits on /' ($backslash -like '*-FetchFile*FromThisRun*') $backslash

# --- 3. where it lands -------------------------------------------------------
# The host path is the run's own directory; the local path keeps the suffix as its tail, so a reader
# finds the file where the same words name it on the host.
$paths = Get-CamelFetchPaths -LogRootOnHost '/srv/camel/test/results/log' `
    -Run '20261124_123343_3556634_ab12' -Suffix 'fail/probe/stdout.txt' `
    -LocalRoot 'C:\Projects\Camel-wt\refgen\test\results\fetched'
Check 'the host path is the named run plus the suffix' `
    ($paths.HostPath -eq '/srv/camel/test/results/log/20261124_123343_3556634_ab12/fail/probe/stdout.txt') `
    $paths.HostPath
Check 'the local path keeps the suffix as its tail' `
    ($paths.LocalPath -eq 'C:\Projects\Camel-wt\refgen\test\results\fetched\fail\probe\stdout.txt') `
    $paths.LocalPath

# --- 4. the one question the host is asked -----------------------------------
# One command about one directory: it prints that run's absolute path when the directory is there and
# nothing when it is not. It never lists the log root, so no other run can be answered in its place.
$root = '/srv/camel/test/results/log'
$cmd = New-CamelRunDirCommand -LogRootOnHost $root -Run '20261124_123343_3556634_ab12'
Check 'the command names the one run directory' ($cmd -like "*$root/20261124_123343_3556634_ab12*") $cmd
Check 'the command does not list the log root' (($cmd -notlike '*find*') -and ($cmd -notlike '*tail*') -and ($cmd -notlike '*sort*')) $cmd
$badRun = Refusal { New-CamelRunDirCommand -LogRootOnHost $root -Run '../x' }
Check 'a run name that climbs is refused before any command is written' ($badRun -like '*not a plain run name*') $badRun

# The command run for real against two run directories, the named one the older. Needs a POSIX shell;
# the host's own is one, and Git's bash stands in for it here.
. (Join-Path $PSScriptRoot 'git-bash.ps1')
$bash = Get-GitBash
if ($null -eq $bash) {
    Write-Host '  SKIP  the command against a planted tree: no Git for Windows bash found'
} else {
    $tree = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-fetch-test-' + [guid]::NewGuid().ToString('N'))
    try {
        $logRoot = Join-Path $tree 'log'
        $older = '20261124_100000_111_aaaa'
        $newer = '20261124_110000_222_bbbb'
        foreach ($run in @($older, $newer)) {
            New-Item -ItemType Directory -Path (Join-Path $logRoot $run) -Force | Out-Null
        }
        Set-Content -LiteralPath (Join-Path (Join-Path $logRoot $older) 'summary.json') -Value 'full'
        Set-Content -LiteralPath (Join-Path (Join-Path $logRoot $newer) 'summary.json') -Value 'short'
        # Git's bash reads `C:/x/y` as a path as it is, so forward slashes are enough.
        $posixRoot = $logRoot -replace '\\', '/'

        $answer = (& $bash -c (New-CamelRunDirCommand -LogRootOnHost $posixRoot -Run $older) | Out-String).Trim()
        Check 'the named run answers with its own directory, though a newer one exists' ($answer -like "*$older") $answer
        $missing = (& $bash -c (New-CamelRunDirCommand -LogRootOnHost $posixRoot -Run '20261124_120000_333_cccc') | Out-String).Trim()
        Check 'a run directory that is not there answers nothing, not the newest one' ($missing -eq '') $missing
    } finally {
        Remove-Item -LiteralPath $tree -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- 5. the sentence a caller reads ----------------------------------------
# The whole point: a refusal names the flag, the shape of a suffix, and the words that ask for it.
Check 'the refusal says which words ask for it' `
    ($script:CamelFetchUsage -like '*-FetchFile *-FromThisRun*' -and $script:CamelFetchUsage -like '*fail/*') `
    $script:CamelFetchUsage

# --- 6. the tool itself ------------------------------------------------------
# The generated host script and the fetch after it have to agree on the run's name, and the old flag
# is gone. The host script is a string inside the tool, so its text is read.
$tool = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
Check 'the run name is set on the plan step''s command' ($tool -like '*CAMEL_TEST_RUN_NAME=''$runName'' *')
Check 'the run name is not exported to the rest of the host script' (-not ($tool -like '*export CAMEL_TEST_RUN_NAME*'))
Check 'the run name is printed' ($tool.Contains('[camel-remote] run name: '))
Check 'the fetch asks the host about the run it named' ($tool -like '*New-CamelRunDirCommand -LogRootOnHost $remoteLogRoot -Run $runName*')
# The contract, not the sentence: a run that exists but whose reading is not there is reported by
# this flag, the report names the run (the message formats the run id into `run {0}`), and it says
# nothing was fetched -- on the line that ends the fetch, not somewhere else in the file. It read
# `the host has no run directory $runName`, prose the tool no longer prints, so the check went red
# against a tool that behaved as the contract says; the plan/late wording is left to the message.
Check 'a missing run directory is reported, names the run, and nothing is fetched' `
    ($tool -match '(?m)^\s*Write-Host \("\[camel-remote\] -FetchFile -FromThisRun: .*?was not sent back: run \{0\}.*?; nothing was fetched"') 'the missing-run report no longer says it, names the run, or stops the fetch'
Check 'the old flag is gone' (($tool -notmatch '\$Latest\b') -and ($tool -notmatch '-Latest\b'))

# --- 7. -FetchFile without -FromThisRun: did this run write the file? ---------
# The local copy of the file travels to the host on purpose (a two-run comparison needs the previous
# reading there), so a run that does not write it leaves the pushed copy in place, and a plain fetch
# would hand last run's reading back as this run's. The host's two fragments -- the stamp taken before
# the plan and the stage after it -- are run for real over planted directories; a command between
# them plays the plan.
if ($null -eq $bash) {
    Write-Host '  SKIP  the fetch stage against planted trees: no Git for Windows bash found'
} else {
    $rel = 'test/results/report.json'
    $hostScript = {
        param([string]$Tree, [string]$Plan)
        $stamp = New-CamelFetchStampCommand -Rel $rel
        $stage = New-CamelFetchStageCommand -Rel $rel
        $treePosix = $Tree -replace '\\', '/'
        $text = "R='$treePosix'`n$stamp`n$Plan`n$stage`n"
        # Through a file: Windows PowerShell 5.1 strips the double quotes from a native argument.
        $scriptFile = Join-Path $Tree 'host-stage.sh'
        [System.IO.File]::WriteAllText($scriptFile, ($text -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        return ((& $bash $scriptFile.Replace('\', '/')) | Out-String)
    }
    $tree2 = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-fetch-stage-' + [guid]::NewGuid().ToString('N'))
    try {
        New-Item -ItemType Directory -Path (Join-Path $tree2 'test/results') -Force | Out-Null
        $file = Join-Path $tree2 'test/results/report.json'

        # A pushed copy the run does not rewrite.
        Set-Content -LiteralPath $file -Value 'LOCAL-MARKER-9f2c'
        $out = & $hostScript $tree2 'sleep 1'
        Check 'a pushed file the run does not rewrite is refused with the line saying so' `
            ($out -like '*the run did not write test/results/report.json; the file on the host is the copy this run pushed in*') $out
        Check 'a refused file is not sent' (($out -notlike '*__CAMEL_REMOTE_FETCH_BEGIN__*') -and ($out -notlike '*TE9DQUw*')) $out
        Check 'a refusal leaves the marker the tool turns into its nothing-was-fetched code' ($out -like '*FETCH_UNCHANGED=test/results/report.json*') $out

        # A file the run rewrites, in the same second as the push.
        $out = & $hostScript $tree2 'echo FRESH-READING > "$R/test/results/report.json"'
        Check 'a file the run rewrites is fetched' (($out -like '*__CAMEL_REMOTE_FETCH_BEGIN__*') -and ($out -like '*__CAMEL_REMOTE_FETCH_END__*')) $out
        $b64 = (($out -split "\r?\n") | Where-Object { $_ -match '^[A-Za-z0-9+/=]{8,}$' }) -join ''
        $decoded = ''
        if ($b64 -ne '') { $decoded = [System.Text.Encoding]::UTF8.GetString([System.Convert]::FromBase64String($b64)).Trim() }
        Check 'what is fetched is the run''s reading, not the pushed one' ($decoded -eq 'FRESH-READING') $decoded

        # Absent before, written by the run.
        Remove-Item -LiteralPath $file -Force
        $out = & $hostScript $tree2 'echo NEW-READING > "$R/test/results/report.json"'
        Check 'a file absent before and written by the run is fetched' ($out -like '*__CAMEL_REMOTE_FETCH_BEGIN__*') $out

        # Absent before and after.
        Remove-Item -LiteralPath $file -Force
        $out = & $hostScript $tree2 'true'
        Check 'a file absent before and after is refused, saying the host has none' `
            (($out -like '*the run did not write test/results/report.json, and the host has none*') -and ($out -notlike '*__CAMEL_REMOTE_FETCH_BEGIN__*')) $out
    } finally {
        Remove-Item -LiteralPath $tree2 -Recurse -Force -ErrorAction SilentlyContinue
    }
}
Check 'the tool takes the stamp once the tree is in place and before the plan' `
    ($tool -match '(?s)phase_mark apply\s+fi\s+\$fetchStamp.*\$planRunStage')
Check 'the tool turns a refused fetch into its nothing-was-fetched code' `
    ($tool -match '\$fetchRefused -and \$FetchFile -ne .. -and \$code -eq 0\) \{ \$code = 2 \}')

# --- 8. a sweep of `test/results/fetched` keeps the runs a job names -------------------------
# The directory is a copy for reading, not an archive: the newest twenty runs stay. But the newest
# twenty is not the whole rule, because deleting the run a promotion job names turns "this job
# measured this tree" into "some run measured something". The two sets are the job records: every
# job that has not finished (its phase is not terminal) and the newest job.
$names = @(1..25 | ForEach-Object { '20261206_1200{0:00}_1_r{1:000}' -f $_, $_ })
$keep = Get-CamelFetchedKeepList -Names $names -Referenced @('20261101_090000_9_old1') -ThisRun '20261102_090000_9_mine' -Newest 20
$newest20 = @($names | Sort-Object -Descending | Select-Object -First 20)
Check 'the newest twenty made runs are kept' (@($newest20 | Where-Object { $keep -contains $_ }).Count -eq 20) ($keep -join ',')
Check 'the older ones are not, so the rule still bounds the directory' (-not ($keep -contains $names[0])) $names[0]
Check 'a run a job names is kept whatever its age' ($keep -contains '20261101_090000_9_old1') ($keep -join ',')
Check 'this run is kept even when it is not among the newest' ($keep -contains '20261102_090000_9_mine') ($keep -join ',')
Check 'a name that is not a run name is not kept' (-not ($keep -contains 'not a run')) ($keep -join ',')

$stateDir = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-ref-' + [guid]::NewGuid().ToString('N'))
try {
    $makeJob = {
        param($id, $phase, $run, $when, $started)
        $dir = Join-Path $stateDir "promotion/$id"
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
        $doc = [ordered]@{
            phase     = $phase
            startedAt = $started
            layer     = $(if ($run) { [ordered]@{ run = $run } } else { $null })
        }
        [System.IO.File]::WriteAllText((Join-Path $dir 'job.json'), ($doc | ConvertTo-Json), (New-Object System.Text.UTF8Encoding($false)))
        (Get-Item -LiteralPath $dir).LastWriteTime = $when
    }
    $now = Get-Date
    # The older finished job's directory is the most recently written one and its record is older:
    # "the most recent promotion" must be read from when the job started, not from the file's clock.
    & $makeJob '20261206-010000-aaaa' 'measure' '20261206_125000_1_live' $now.AddMinutes(-2) '2026-12-06T01:00:00.000Z'
    & $makeJob '20261205-090000-bbbb' 'done' '20261205_230000_1_older' $now '2026-12-05T09:00:00.000Z'
    & $makeJob '20261206-020000-cccc' 'done' '20261206_130000_1_newest' $now.AddMinutes(-30) '2026-12-06T02:00:00.000Z'
    & $makeJob '20261205-080000-dddd' 'failed' '' $now.AddMinutes(-700) '2026-12-05T08:00:00.000Z'
    $referenced = @(Get-CamelReferencedRuns -StateDir $stateDir)
    Check 'a job that has not finished names its run, and it is kept' ($referenced -contains '20261206_125000_1_live') ($referenced -join ',')
    Check 'the newest job names its run even when the job is done' ($referenced -contains '20261206_130000_1_newest') ($referenced -join ',')
    Check 'an older finished job names nothing, so a stale record does not keep a run for ever' (-not ($referenced -contains '20261205_230000_1_older')) ($referenced -join ',')
    Check 'the newest is the job that started last, not the one whose directory was written last' `
        ($referenced -contains '20261206_130000_1_newest' -and -not ($referenced -contains '20261205_230000_1_older')) ($referenced -join ',')
    Check 'a job record with no run names nothing' ($referenced -notcontains '') ($referenced -join ',')
    Check 'a state directory with no promotion records names nothing' (@(Get-CamelReferencedRuns -StateDir (Join-Path $stateDir 'absent')).Count -eq 0) ''
} finally {
    Remove-Item -LiteralPath $stateDir -Recurse -Force -ErrorAction SilentlyContinue
}
Check 'the tool keeps the referenced runs when it sweeps' `
    ($tool -match '\$referencedRuns = @\(Get-CamelReferencedRuns -StateDir \$cfg\.stateDir\)' + '\s*' +
        '(?s).*Get-CamelFetchedKeepList -Names') 'the sweep does not ask the job records'

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host "PASS camel-remote-fetch: $($script:checked) check(s)"
    exit 0
}
Write-Host "FAIL camel-remote-fetch: $($script:failed) of $($script:checked) check(s)"
exit 1
