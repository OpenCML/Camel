# Reading on after a lost connection: the decisions, and the loop itself against a stand-in for ssh.
# The host's half (the copy, the script beside it, the watchdog that waits) is checked by
# camel-remote-orphan.test.ps1.
#
#   powershell -NoProfile -File internal/tools/camel-remote-attach.test.ps1

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-remote-attach.ps1')
$script:failed = 0
$script:checked = 0
function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) { Write-Host "  PASS  $Name"; return }
    $script:failed++
    Write-Host "  FAIL  $Name"
    if ($Detail) { Write-Host "        $Detail" }
}

$said = "[camel-remote] this run's output is kept on the host at /home/build/camel-work/.remote-runs/20260101-000000-42.out (the .err and the script itself beside it), also after this connection is gone"
$copy = Get-CamelRunCopyPath $said
Check 'the copy is read off the line the run prints' ($copy -eq '/home/build/camel-work/.remote-runs/20260101-000000-42.out') $copy
Check 'another line names no copy' ((Get-CamelRunCopyPath '[camel-remote] a line') -eq '')
Check 'the next session starts at the byte after the last one read' `
    ((Get-CamelAttachCommand -CopyPath $copy -Received 10) -eq 'bash /home/build/camel-work/.remote-runs/20260101-000000-42.attach 11')
$srcText = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1')) -replace "`r`n", "`n"
Check 'the run prints that line in the form it is read in' ($srcText.Contains('this run''s output is kept on the host at `$orphan_copy (the .err'))

$step = { param($h, $c, $a, $l, $x, $n) Get-CamelStreamStep -HasExit $h -CopyPath $c -AttachEnded $a -LostSeconds $l -SessionExit $x -Attached $n }
Check 'a lost first session is read on from' ((& $step $false $copy $false 0 255 0) -eq 'attach')
Check 'a run that ended with its own status is over' ((& $step $false $copy $false 0 75 0) -eq 'end')
Check 'a session that failed before the run named its copy is over' ((& $step $false '' $false 0 255 0) -eq 'end')
Check 'a second session that could not connect is tried again' ((& $step $false $copy $false 60 255 1) -eq 'attach')
Check 'a run whose process is gone is over' ((& $step $false $copy $true 0 0 1) -eq 'end')
Check 'a host out of reach past the limit is given up' ((& $step $false $copy $false 3600 255 9) -eq 'give-up')

# The loop, as the script carries it: the text between its two marks, run here with its neighbours stubbed.
$loop = [regex]::Match($srcText, '(?s)\n    \$streamOut = Join-Path \$scratch ''stream\.out''\n.*?\n    \$finishedAt = Get-Date\n').Value
Check 'the loop is found in camel-remote.ps1' ($loop.Length -gt 0)
foreach ($name in 'Start-HostProcess', 'Stop-HostProcess', 'Test-CamelRemoteReadingLine', 'Read-RemoteStream') {
    $body = [regex]::Match($srcText, "(?s)\nfunction $name \{.*?\n\}\n").Value
    . ([scriptblock]::Create($body))
}
function Add-PhaseMark { param($n) }
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('camel-attach-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$null = New-Item -ItemType Directory -Path $scratch
try {
    # The stand-in keeps the whole output in a file. Its first session sends a part that stops inside a
    # line and fails as a lost connection does; the second cannot connect; the third sends the rest.
    $whole = "$said`nfirst`nsecond line`nthird`n__CAMEL_REMOTE_EXIT__=3`n"
    [IO.File]::WriteAllText((Join-Path $scratch 'whole'), $whole)
    $cut = $whole.IndexOf('second') + 3
    [IO.File]::WriteAllText((Join-Path $scratch 'ssh.mjs'), @'
import fs from 'node:fs'
import path from 'node:path'
const dir = path.dirname(process.argv[1])
const seen = path.join(dir, 'sessions')
const n = fs.existsSync(seen) ? fs.readFileSync(seen, 'utf8').trim().split('\n').length : 0
fs.appendFileSync(seen, process.argv.slice(2).join(' ') + '\n')
const whole = fs.readFileSync(path.join(dir, 'whole'))
if (n === 0) { fs.writeSync(1, whole.subarray(0, Number(process.env.CUT))); process.exit(255) }
if (n === 1) process.exit(255)
fs.writeSync(1, whole.subarray(Number(process.argv.at(-1)) - 1))
fs.writeSync(1, '__CAMEL_REMOTE_ATTACH_END__\n')
'@)
    [IO.File]::WriteAllText((Join-Path $scratch 'ssh.cmd'), "@node `"%~dp0ssh.mjs`" %*`r`n")
    $env:CUT = "$cut"
    $sshExe = Join-Path $scratch 'ssh.cmd'
    $sshHost = 'host'; $remoteScratch = '/tmp/x'; $FinishTimeoutSeconds = 0; $name = 'tree'
    $run = @{ runId = 'r' }; $cfg = @{ stateDir = $scratch }; $exitUnknown = $false
    $CamelAttachPauseSeconds = 0
    $lines = New-Object System.Collections.Generic.List[string]
    $processRemoteLine = { param($line) $lines.Add($line) }
    . ([scriptblock]::Create($loop)) 6>$null
    $got = $lines -join '|'
    Check 'every line arrives once, the one cut in half included' ($got -eq "$said|first|second line|third") $got
    Check 'the exit code is the run''s own' ($code -eq 3) "$code"
    $sessions = @([IO.File]::ReadAllLines((Join-Path $scratch 'sessions')))
    Check 'a session that could not connect is followed by another from the same byte' `
        ($sessions.Count -eq 3 -and $sessions[1] -eq $sessions[2] -and $sessions[2].EndsWith(" $($cut + 1)")) ($sessions -join ' / ')
    Check 'a dead connection is noticed' ($sessions[0] -match 'ServerAliveInterval=15')
} finally {
    Remove-Item -Recurse -Force $scratch
}
# A step before the run has started waits for a host that is out of reach, and stops at the limit.
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('camel-reach-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch | Out-Null
try {
    [IO.File]::WriteAllText((Join-Path $scratch 'ssh.mjs'), @'
import fs from 'fs'
import path from 'path'
const file = path.join(import.meta.dirname, 'tries')
const n = fs.existsSync(file) ? Number(fs.readFileSync(file, 'utf8')) : 0
fs.writeFileSync(file, String(n + 1))
process.exit(n < Number(process.env.DOWN) ? 255 : 0)
'@)
    [IO.File]::WriteAllText((Join-Path $scratch 'ssh.cmd'), "@node `"%~dp0ssh.mjs`" %*`r`n")
    $CamelAttachPauseSeconds = 0
    $ssh = Join-Path $scratch 'ssh.cmd'
    $env:DOWN = '2'
    $answer = Wait-CamelHost -SshExe $ssh -SshHost 'host' -Step 'the push' 6>$null
    Check 'a host that comes back is waited for' ($answer -eq $true -and [IO.File]::ReadAllText((Join-Path $scratch 'tries')) -eq '3') "$answer"
    $env:DOWN = '99'
    $CamelReachLimitSeconds = 0
    $answer = Wait-CamelHost -SshExe $ssh -SshHost 'host' -Step 'the push' 6>$null
    Check 'a host that stays away ends the wait at the limit' ($answer -eq $false) "$answer"
} finally {
    Remove-Item -Recurse -Force $scratch
}
$remote = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1'))
Check 'the sync, the push and the copy each wait before another try' ([regex]::Matches($remote, 'Wait-CamelHost -SshExe').Count -eq 4) ''
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
