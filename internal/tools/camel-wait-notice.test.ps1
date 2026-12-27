# What a run says while it waits, run rather than read.
#
# A step that blocks and prints nothing reads exactly like a step that is working: one run stood 40
# minutes after "staging push phases" with no line, another ended `exit 4` with nothing in its log
# naming the step. Every wait now says what it waits for and where, once a minute that it still waits,
# and how long it took. This file pins that with no host and no build:
#
#   * the workstation side (`camel-wait-notice.ps1`) is run in a child PowerShell with a one-second
#     period: the three lines come out, and nothing is printed once the wait has ended;
#   * the host side (`$waitNoticeSh` in `camel-remote.ps1`) is a single-quoted here-string, so the
#     shell that is driven here is the text the generated script runs: the three lines come out, the
#     minute line is gone after `wait_notice_end`, and a shell that exits mid-wait leaves none behind;
#   * every wait of the tool is wrapped: the checks below read the tool for each site's begin and end.
#
#   powershell -NoProfile -File internal/tools/camel-wait-notice.test.ps1

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'git-bash.ps1')

$checks = 0
$failed = 0
function Check($name, $condition, $detail = '') {
    $script:checks++
    if ($condition) {
        Write-Output "PASS  $name"
    } else {
        $script:failed++
        Write-Output "FAIL  $name"
        if ($detail) { Write-Output ("      " + ($detail -replace "`r?`n", " / ")) }
    }
}

# --- the workstation side, run ---------------------------------------------------------------
$noticePath = Join-Path $here 'camel-wait-notice.ps1'
$driver = Join-Path ([IO.Path]::GetTempPath()) ("camel-wait-notice-{0}.ps1" -f [guid]::NewGuid().ToString('N'))
@"
. '$noticePath'
`$w = Start-CamelWait -What 'the thing' -Where 'lock /x/y' -PeriodSeconds 1
Start-Sleep -Milliseconds 2600
Stop-CamelWait `$w
Start-Sleep -Milliseconds 1500
"@ | Set-Content -LiteralPath $driver -Encoding ASCII
try {
    $psExe = (Get-Process -Id $PID).Path
    $lines = @(& $psExe -NoProfile -File $driver 2>&1 | ForEach-Object { "$_" })
} finally {
    Remove-Item -LiteralPath $driver -Force -ErrorAction SilentlyContinue
}
$joined = $lines -join "`n"
Check 'the workstation wait opens with what it waits for and where' ($lines[0] -eq '[camel-remote] waiting for the thing (lock /x/y)') $joined
Check 'the workstation wait says "still waiting" with the seconds' (@($lines | Where-Object { $_ -match '^\[camel-remote\] still waiting for the thing: \d+ s$' }).Count -ge 1) $joined
Check 'the workstation wait ends with how long it took' (@($lines | Where-Object { $_ -match '^\[camel-remote\] waited ([2-9]|[1-9][0-9]) s for the thing$' }).Count -eq 1) $joined
$endIndex = [array]::IndexOf($lines, @($lines | Where-Object { $_ -match 'waited \d+ s for the thing' })[0])
Check 'nothing is printed after the wait ended' ($endIndex -eq $lines.Count - 1) $joined

# --- the workstation side, redirected to a file, read while the wait is still blocked ------------------
# A run is started with its output in a file and read by tailing that file. The minute line must be on
# disk while the native command is still blocking, not after the process has ended.
$blockDriver = Join-Path ([IO.Path]::GetTempPath()) ("camel-wait-notice-block-{0}.ps1" -f [guid]::NewGuid().ToString('N'))
$blockOut = Join-Path ([IO.Path]::GetTempPath()) ("camel-wait-notice-block-{0}.txt" -f [guid]::NewGuid().ToString('N'))
@"
. '$noticePath'
`$w = Start-CamelWait -What 'the blocking call' -Where 'somewhere' -PeriodSeconds 1
`$null = @(ping -n 60 127.0.0.1 2>&1 | ForEach-Object { "`$_" })
Stop-CamelWait `$w
"@ | Set-Content -LiteralPath $blockDriver -Encoding ASCII
$child = $null
try {
    $psExe = (Get-Process -Id $PID).Path
    $child = Start-Process -FilePath $psExe -ArgumentList @('-NoProfile', '-File', $blockDriver) -RedirectStandardOutput $blockOut -RedirectStandardError ($blockOut + '.err') -PassThru -WindowStyle Hidden
    # Read until two minute lines are there. The call blocks for a minute, so a slow start only makes
    # this loop go round more often.
    do {
        Start-Sleep -Milliseconds 500
        $whileBlocked = if (Test-Path -LiteralPath $blockOut) { @(Get-Content -LiteralPath $blockOut) } else { @() }
        $stillRunning = -not $child.HasExited
    } while ($stillRunning -and @($whileBlocked | Where-Object { $_ -match 'still waiting' }).Count -lt 2)
} finally {
    if ($child -and -not $child.HasExited) { & taskkill /T /F /PID $child.Id 2>&1 | Out-Null; $child.WaitForExit() }
    Remove-Item -LiteralPath $blockDriver, $blockOut, ($blockOut + '.err') -Force -ErrorAction SilentlyContinue
}
Check 'the blocking call was still running when the file was read' $stillRunning
Check 'redirected to a file, the minute line is in the file while the call still blocks' (
    @($whileBlocked | Where-Object { $_ -match '^\[camel-remote\] still waiting for the blocking call: \d+ s$' }).Count -ge 2) ($whileBlocked -join ' / ')

# --- a connection that never answers is ended at the limit; other children and other ssh are not -------
$limitDir = Join-Path ([IO.Path]::GetTempPath()) ("camel-wait-notice-limit-{0}" -f [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $limitDir | Out-Null
$other = $null
try {
    # ping under the name ssh.exe: a process of that name that goes on and says nothing useful.
    $fakeSsh = Join-Path $limitDir 'ssh.exe'
    Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\PING.EXE') -Destination $fakeSsh
    $other = Start-Process -FilePath $fakeSsh -ArgumentList @('-n', '90', '127.0.0.1') -PassThru -WindowStyle Hidden
    $limitDriver = Join-Path $limitDir 'driver.ps1'
    @"
. '$noticePath'
`$w = Start-CamelWait -What 'the dead connection' -Where 'somewhere' -PeriodSeconds 1 -LimitSeconds 2
`$null = @(& '$fakeSsh' -n 60 127.0.0.1 2>&1)
Write-Host "exit `$LASTEXITCODE"
Stop-CamelWait `$w
`$w = Start-CamelWait -What 'a local step' -Where 'somewhere' -PeriodSeconds 1 -LimitSeconds 2
`$null = @(ping -n 5 127.0.0.1 2>&1)
Write-Host "local exit `$LASTEXITCODE"
Stop-CamelWait `$w
"@ | Set-Content -LiteralPath $limitDriver -Encoding ASCII
    $limitClock = [Diagnostics.Stopwatch]::StartNew()
    $limitLines = @(& $psExe -NoProfile -File $limitDriver 2>&1 | ForEach-Object { "$_" })
    $limitText = $limitLines -join "`n"
    Check 'a connection past the limit is ended, and the line says so' (@($limitLines | Where-Object { $_ -match 'the dead connection gave no result in 2 s: ending its connection' }).Count -eq 1) $limitText
    Check 'the step returns with a failure once its connection is ended' ($limitClock.Elapsed.TotalSeconds -lt 40 -and @($limitLines | Where-Object { $_ -match '^exit (-1|[1-9]\d*)$' }).Count -eq 1) $limitText
    Check 'a child that is no connection is left to finish' ($limitLines -contains 'local exit 0') $limitText
    Check 'an ssh this process did not start is left alone' (-not $other.HasExited)
} finally {
    if ($other -and -not $other.HasExited) { $other.Kill(); $other.WaitForExit() }
    Remove-Item -LiteralPath $limitDir -Recurse -Force -ErrorAction SilentlyContinue
}

# --- the host side, run through Git bash -------------------------------------------------------
$tool = Get-Content -LiteralPath (Join-Path $here 'camel-remote.ps1') -Raw
$tokens = $null; $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseInput($tool, [ref]$tokens, [ref]$errors)
Check 'camel-remote.ps1 parses' ($errors.Count -eq 0) (($errors | ForEach-Object { $_.Message }) -join '; ')
$assign = $ast.Find({
        param($n)
        $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
        $n.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
        $n.Left.VariablePath.UserPath -eq 'waitNoticeSh'
    }, $true)
$const = if ($assign) { $assign.Find({ param($n) $n -is [System.Management.Automation.Language.StringConstantExpressionAst] }, $true) } else { $null }
Check '$waitNoticeSh is a single-quoted here-string' (
    $null -ne $const -and $const.StringConstantType -eq [System.Management.Automation.Language.StringConstantType]::SingleQuotedHereString)
$sh = if ($const) { $const.Value } else { '' }
Check 'the fragment says "waiting for", "still waiting for" and "waited"' (
    $sh -match 'waiting for \$1 \(\$2\)' -and $sh -match 'still waiting for' -and $sh -match 'waited .* s for')
Check 'the fragment ends the minute line when the wait ends' ($sh -match 'wait_notice_end\(\)' -and $sh -match 'wait_notice_stop\(\)' -and $sh -match 'kill "\$wait_notice_pid"')
Check 'the minute line does not hold the lock descriptors' ($sh -match '6>&- 7>&- 8>&- 9>&-')

$bash = Get-GitBash
if (-not $bash) {
    Check 'a Git bash is on this machine: the host side is shell, and this test runs it' $false
} else {
    function ToPosix([string]$path) {
        $p = $path.Replace('\', '/')
        if ($p -match '^([A-Za-z]):(.*)$') { return '/' + $Matches[1].ToLower() + $Matches[2] }
        return $p
    }
    $dir = Join-Path ([IO.Path]::GetTempPath()) ("camel-wait-notice-sh-{0}" -f [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $dir | Out-Null
    try {
        $enc = New-Object System.Text.UTF8Encoding($false)
        [IO.File]::WriteAllText((Join-Path $dir 'frag.sh'), ($sh -replace "`r`n", "`n") + "`n", $enc)
        # A wait of 2.6 s at a one-second period, then the check that no minute line follows the end.
        [IO.File]::WriteAllText((Join-Path $dir 'ended.sh'), @'
set -u
. "$1/frag.sh"
export CAMEL_WAIT_NOTICE_SECONDS=1
wait_notice_begin 'a free build slot' '/slots/build-<n>.lock'
sleep 2.6
wait_notice_end
sleep 2.2
echo done
'@.Replace("`r`n", "`n"), $enc)
        # A shell that exits while the wait is still in progress: the minute line must go with it.
        [IO.File]::WriteAllText((Join-Path $dir 'exits.sh'), @'
set -u
. "$1/frag.sh"
export CAMEL_WAIT_NOTICE_SECONDS=1
wait_notice_begin 'the checkout lock' '/tmp/x.lock'
sleep 1.5
exit 4
'@.Replace("`r`n", "`n"), $enc)
        $posix = ToPosix $dir
        $ended = @(& $bash -c "bash '$posix/ended.sh' '$posix' 2>&1" | ForEach-Object { "$_" })
        $endedText = $ended -join "`n"
        Check 'the host wait opens with what it waits for and where' ($ended[0] -eq '[camel-remote] waiting for a free build slot (/slots/build-<n>.lock)') $endedText
        Check 'the host wait says "still waiting" with the seconds' (@($ended | Where-Object { $_ -match '^\[camel-remote\] still waiting for a free build slot: \d+ s$' }).Count -ge 1) $endedText
        Check 'the host wait says how long it took' (@($ended | Where-Object { $_ -match '^\[camel-remote\] waited ([2-9]|[1-9][0-9]) s for a free build slot$' }).Count -eq 1) $endedText
        $waitedAt = [array]::IndexOf($ended, @($ended | Where-Object { $_ -match 'waited \d+ s for' })[0])
        Check 'after the end there is no minute line, only what the script prints' ($ended.Count -eq $waitedAt + 2 -and $ended[-1] -eq 'done') $endedText

        $sw = [Diagnostics.Stopwatch]::StartNew()
        $exited = @(& $bash -c "bash '$posix/exits.sh' '$posix' 2>&1" | ForEach-Object { "$_" })
        $sw.Stop()
        $exitedText = $exited -join "`n"
        Check 'a shell that exits mid-wait is not held open by the minute line' ($sw.Elapsed.TotalSeconds -lt 30) $exitedText
        Check 'a shell that exits mid-wait prints no minute line after its parent is gone' (@($exited | Where-Object { $_ -match 'still waiting' }).Count -le 5) $exitedText
    } finally {
        Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- every wait of the tool is wrapped -----------------------------------------------------------
function CountOf([string]$pattern) { return ([regex]::Matches($tool, $pattern)).Count }
Check 'the fragment is put into both generated scripts (the run and the plan child)' ((CountOf '(?m)^\$waitNoticeSh\s*$') -eq 2)
foreach ($site in @(
        @{ name = 'the checkout lock';             begin = 'wait_notice_begin "the checkout lock of';        end = 'wait_notice_end\s*\r?\nfi' },
        @{ name = 'a build slot';                  begin = 'wait_notice_begin "a free `\$slot_kind slot"';   end = 'wait_notice_end\r?\n\s+if ! slot_holder_write "`\$slot_kind"' },
        @{ name = 'a test slot';                   begin = "wait_notice_begin 'a free test slot'";           end = 'wait_notice_end\r?\n\s+CAMEL_SLOT_INDEX' },
        @{ name = 'the host git fetch';            begin = "wait_notice_begin ""the host checkout's git fetch""";    end = 'wait_notice_end\r?\n\s+if \[ -n "`\$fetch_failed" \]' },
        @{ name = 'the host git checkout';         begin = "wait_notice_begin ""the host checkout's git checkout"""; end = 'wait_notice_end\r?\n\s+if \[ -n "`\$checkout_failed" \]' },
        @{ name = 'the install search';            begin = 'wait_notice_begin "the install search for';     end = 'done\r?\n\s+wait_notice_end' },
        @{ name = 'the staging sync';              begin = 'Start-CamelWait -What "the staging sync';        end = 'Stop-CamelWait \$syncWait' },
        @{ name = 'the staging push';              begin = 'Start-CamelWait -What "the staging push';        end = 'Stop-CamelWait \$pushWait' },
        @{ name = 'the host checkout clean-up';    begin = 'Start-CamelWait -LimitSeconds 1800 -What "the host checkout clean-up'; end = 'Stop-CamelWait \$cleanWait' },
        @{ name = 'the cancel on the host';        begin = 'Start-CamelWait -What "the cancel on the host';    end = 'Stop-CamelWait \$cancelWait' },
        @{ name = 'the reading copied back';       begin = 'Start-CamelWait -What "the copy of this run''s reading back'; end = 'Stop-CamelWait \$fetchWait' },
        @{ name = 'the scratch ref removal';       begin = 'Start-CamelWait -What "the removal of the scratch ref'; end = 'Stop-CamelWait \$refWait' },
        @{ name = 'the copy to the host';          begin = 'Start-CamelWait -What "the copy of the run';     end = 'Stop-CamelWait \$scpWait' },
        @{ name = 'the host output stream';        begin = 'waiting for \$streamWhat';                       end = 'waited \{0\} s for \{1\}" -f \[int\]\$streamClock' })) {
    Check "$($site.name): says what it waits for" ($tool.Contains($site.begin.Replace('`\$', '`$').Replace('\$', '$'))) $site.begin
    Check "$($site.name): says how long it took" ([regex]::IsMatch($tool, $site.end)) $site.end
}
Check 'the checkout-lock timeout names the step, the lock file and the seconds waited' ($tool -match 'stopped at the checkout lock, waiting for the lock file `\$tree_lock for `\$\(wait_notice_seconds\) s')
Check 'the push gate says what it waits for and how long' (
    (Get-Content -LiteralPath (Join-Path $here 'camel-push-gate.ps1') -Raw) -match 'still waiting for a push gate permit' -and
    (Get-Content -LiteralPath (Join-Path $here 'camel-push-gate.ps1') -Raw) -match 'waited \{0\} s for a push gate permit')

Write-Output ''
Write-Output "$checks checks, $failed failed"
if ($failed -gt 0) { exit 1 }
