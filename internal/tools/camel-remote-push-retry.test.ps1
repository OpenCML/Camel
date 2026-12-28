# The push is tried twice and no more: what the retry does, run rather than read.
#
# A push to the staging repository is the one step that fails without anything being wrong with the
# tree: the repository's own housekeeping takes the lock a receive-pack needs, and a push that lands in
# that window dies with `failed to push some refs`. A run that died there measured nothing, so the cost
# was a whole run. The tool now tries the push once more, five seconds later, and says plainly that a
# second failure is a push failure and not a build or a test one.
#
# The retry lives inside the push block and nowhere else -- a build or a test that failed once and
# passed on a second try is a red turned green, which no runner may do behind the reader's back. This
# file pins that behaviour by running it: the loop and the failure block are taken out of
# `camel-remote.ps1` as they are written there, put in front of a `git` that fails on demand and a
# `Start-Sleep` that records instead of waiting, and executed in a child pwsh (the failure block ends in
# `exit 2`, which must end the child and not this file).
#
# Nothing here touches a host or a checkout: the `git` being pushed to is a function, and the only file
# written is the record of what that function was asked to do.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-push-retry.test.ps1

[CmdletBinding()]
param(
    # Keep the generated driver and its record for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'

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
        if ($Detail) { foreach ($line in ($Detail -split "`n")) { Write-Host "        $line" } }
    }
}

$toolPath = Join-Path $PSScriptRoot 'camel-remote.ps1'
$tokens = $null
$parseErrors = $null
$toolAst = [System.Management.Automation.Language.Parser]::ParseFile($toolPath, [ref]$tokens, [ref]$parseErrors)

# --- the two pieces of the tool that decide the retry -------------------------------------
$loops = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.ForStatementAst] -and
            ($node.Extent.Text -match 'pushTry')
        }, $true))
Check 'the retry is one loop, so it cannot spread to a build or a plan' ($loops.Count -eq 1) `
    "found $($loops.Count) loop(s) that mention pushTry"

$failureBlocks = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.IfStatementAst] -and
            ($node.Extent.Text -match 'this is a PUSH failure')
        }, $true))
Check 'a failed push has one place that explains it' ($failureBlocks.Count -eq 1) `
    "found $($failureBlocks.Count) block(s)"

# --- the tool's parameters and its other sleeps are untouched ------------------------------
# The retry is not a knob: no new switch names it, and the only sleep of whole seconds in the tool is
# the one between the two tries (the other sleeps are short waits for a file to appear).
$paramNames = @($toolAst.ParamBlock.Parameters | ForEach-Object { $_.Name.VariablePath.UserPath })
Check 'the retry did not become a parameter' (-not ($paramNames -match '(?i)retry|retries|attempt')) `
    ($paramNames -join ', ')
$secondSleeps = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.CommandAst] -and
            ($node.Extent.Text -match 'Start-Sleep\s+-Seconds')
        }, $true))
Check 'the only whole-second wait in the tool is the one between the two tries' ($secondSleeps.Count -eq 1) `
    "found $($secondSleeps.Count)"

if ($loops.Count -ne 1 -or $failureBlocks.Count -ne 1) {
    Write-Host ''
    Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
    exit 1
}

$retryLoop = $loops[0].Extent.Text
$failureBlock = $failureBlocks[0].Extent.Text

# --- running it, with a git that fails when the scenario says so --------------------------
$myPwsh = try { (Get-Process -Id $PID).Path } catch { $null }
if (-not $myPwsh) { $myPwsh = Join-Path $PSHOME 'pwsh.exe' }

$scratch = Join-Path ([IO.Path]::GetTempPath()) ('camel-push-retry-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null

# The driver sets up what the loop reads, defines the two stubs, and then runs the tool's own lines.
$driver = @'
$ErrorActionPreference = 'Stop'
$scenario = $env:CAMEL_PUSH_SCENARIO
$record = $env:CAMEL_PUSH_RECORD

$Path = 'C:\scratch\tree'
$sshHost = 'bench-host'
$bare = '/srv/staging.git'
$pushSource = 'refs/camel-scratch/run-1'
$branch = 'lane/example'
$scratchRef = 'refs/camel-scratch/run-1'
$TracePhases = $false
$pushAttempts = @()
$pushExit = 0
# The loop records the push's moments, so it runs with the functions the tool loads for that.
. '__PHASES_FILE__'
$pushPhases = New-StagingPushPhases -Path ($record + '.phases') -Run 'run-1'
# The host answers: what the wait does when it does not is read by camel-remote-attach.test.ps1.
$sshExe = 'ssh'
function global:Wait-CamelHost { return $true }

function global:Start-Sleep {
    param([int]$Seconds)
    Add-Content -LiteralPath $record -Value "sleep $Seconds"
}
$script:calls = 0
function global:git {
    param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Words)
    $script:calls++
    Add-Content -LiteralPath $record -Value ("git " + ($Words -join ' '))
    $fails = switch ($scenario) {
        'fail-once' { $script:calls -eq 1 }
        'fail-twice' { $true }
        default { $false }
    }
    if ($fails) {
        Write-Output 'error: failed to push some refs to bench-host:/srv/staging.git'
        Write-Output 'hint: updates were rejected because the remote contains work you did not have'
        $global:LASTEXITCODE = 1
    } else {
        Write-Output 'To bench-host:/srv/staging.git'
        $global:LASTEXITCODE = 0
    }
}

__RETRY_LOOP__
Write-Output ("ATTEMPTS=" + $pushAttempts.Count)
foreach ($attempt in $pushAttempts) { Write-Output ("ATTEMPT={0}:{1}" -f $attempt.Try, $attempt.Exit) }
__FAILURE_BLOCK__
Write-Output ("FINAL=" + $pushExit)
'@

$driverPath = Join-Path $scratch 'driver.ps1'
$recordPath = Join-Path $scratch 'record.txt'
[System.IO.File]::WriteAllText($driverPath,
    $driver.Replace('__PHASES_FILE__', (Join-Path $PSScriptRoot 'camel-staging-push-phases.ps1').Replace("'", "''")).Replace('__RETRY_LOOP__', $retryLoop).Replace('__FAILURE_BLOCK__', $failureBlock),
    (New-Object System.Text.UTF8Encoding($false)))

function Invoke-Scenario {
    param([string]$Name)
    if (Test-Path -LiteralPath $recordPath) { Remove-Item -LiteralPath $recordPath -Force }
    $oldScenario = $env:CAMEL_PUSH_SCENARIO
    $oldRecord = $env:CAMEL_PUSH_RECORD
    try {
        $env:CAMEL_PUSH_SCENARIO = $Name
        $env:CAMEL_PUSH_RECORD = $recordPath
        $output = @(& $myPwsh -NoProfile -File $driverPath 2>&1)
        $code = $LASTEXITCODE
    } finally {
        $env:CAMEL_PUSH_SCENARIO = $oldScenario
        $env:CAMEL_PUSH_RECORD = $oldRecord
    }
    [pscustomobject]@{
        Output  = (($output | ForEach-Object { "$_" }) -join "`n")
        Code    = $code
        Calls   = @(if (Test-Path -LiteralPath $recordPath) { Get-Content -LiteralPath $recordPath | Where-Object { $_ -like 'git *' } })
        Sleeps  = @(if (Test-Path -LiteralPath $recordPath) { Get-Content -LiteralPath $recordPath | Where-Object { $_ -like 'sleep *' } })
    }
}

try {
    # -- a push that fails once is tried once more, and the second try's success ends the retry -----
    $once = Invoke-Scenario 'fail-once'
    Check 'a push that failed once is tried a second time' ($once.Calls.Count -eq 2) `
        "the record holds $($once.Calls.Count) push(es)`n$($once.Output)"
    Check 'both tries push the same ref to the same repository' `
        ($once.Calls.Count -eq 2 -and $once.Calls[0] -eq $once.Calls[1]) `
        ($once.Calls -join "`n")
    Check 'the retry waits five seconds between the two tries' `
        ($once.Sleeps.Count -eq 1 -and $once.Sleeps[0] -eq 'sleep 5') ($once.Sleeps -join "`n")
    Check 'the retry line is said once, before the second try' `
        (([regex]::Matches($once.Output, 'trying it once more')).Count -eq 1) $once.Output
    Check 'a second try that succeeded is a success, not a failure' `
        ($once.Code -eq 0 -and $once.Output -match 'FINAL=0' -and $once.Output -notmatch 'PUSH failure') `
        "exit $($once.Code)`n$($once.Output)"
    Check 'the two tries are recorded with their own exit codes' `
        ($once.Output -match 'ATTEMPT=1:1' -and $once.Output -match 'ATTEMPT=2:0') $once.Output

    # -- a push that fails twice is a failure, and it says which failure it is ---------------------
    $twice = Invoke-Scenario 'fail-twice'
    Check 'two failures are two tries and no third one' ($twice.Calls.Count -eq 2) `
        "the record holds $($twice.Calls.Count) push(es)"
    Check 'the retry line is said once, not after the last try' `
        (([regex]::Matches($twice.Output, 'trying it once more')).Count -eq 1) $twice.Output
    Check 'two failures end the run with exit 2, the code of a run that never measured' ($twice.Code -eq 2) `
        "exit $($twice.Code)`n$($twice.Output)"
    Check 'the failure says it was the push and not a build or a test' `
        ($twice.Output -match 'this is a PUSH failure, not a build or a test failure') $twice.Output
    Check 'the failure says nothing was built and no plan ran, so nothing here is a reading' `
        ($twice.Output -match 'nothing was built and no plan ran') $twice.Output
    Check 'the failure names each try with its own exit code' `
        ($twice.Output -match 'try 1: git exit 1' -and $twice.Output -match 'try 2: git exit 1') $twice.Output
    Check 'the failure prints what each try said' `
        (([regex]::Matches($twice.Output, 'failed to push some refs')).Count -eq 2) $twice.Output
    Check 'the failure does not claim a reading was taken' `
        ($twice.Output -notmatch 'FINAL=') $twice.Output

    # -- a push that succeeds first time does not retry or wait -------------------------------------
    $first = Invoke-Scenario 'ok'
    Check 'a push that succeeded first time is the only push' ($first.Calls.Count -eq 1) `
        "the record holds $($first.Calls.Count) push(es)"
    Check 'a push that succeeded first time does not wait' ($first.Sleeps.Count -eq 0) ($first.Sleeps -join "`n")
    Check 'a push that succeeded first time says nothing about retrying' `
        ($first.Output -notmatch 'trying it once more') $first.Output
    Check 'a push that succeeded first time is a success' `
        ($first.Code -eq 0 -and $first.Output -match 'FINAL=0' -and $first.Output -match 'ATTEMPTS=1') `
        "exit $($first.Code)`n$($first.Output)"
} finally {
    if ($Keep) {
        Write-Host "  INFO  the driver and its record are kept: $scratch"
    } else {
        Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- result -------------------------------------------------------------------------------
Write-Host ''
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0