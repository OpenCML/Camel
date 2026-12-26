# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# Reads `camel-staging-push-phases.ps1` rather than trusting it, with no host and no push: the moments
# are fed the way git's own trace would feed them, and what lands in the file is what a run would see.
#
# What this measures: the file is appended one line per moment and closed each time, so a push that
# stopped after a moment leaves the file stopped there with every earlier line still in it; the
# timestamps only ever move forward; each moment lands after the one it depends on; the summary line
# names all five moments with their stamps and the elapsed seconds; and the trace lines git adds are
# taken out of the text the failure message keeps, so the one line that says what went wrong is not
# buried under a thousand packet lines.
#
# What it does not measure: whether a real push to a real host produces those trace lines. That is a
# reading of the host, and the phases file says in its own header that the ssh, receive-pack and
# advertisement stamps are the client's moments and not the host's.

[CmdletBinding()]
param(
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-staging-push-phases.ps1')

$script:Checks = 0
$script:Failed = 0

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:Checks++
    if ($Ok) {
        Write-Output ("  PASS  {0}" -f $Name)
    } else {
        $script:Failed++
        Write-Output ("  FAIL  {0}" -f $Name)
        if ($Detail) { Write-Output ("        {0}" -f $Detail) }
    }
}

function Info {
    param([string]$Text)
    Write-Output ("  INFO  {0}" -f $Text)
}

$scratch = Join-Path ([IO.Path]::GetTempPath()) ("camel-push-phases-{0}-{1}" -f $PID, ([guid]::NewGuid().ToString('N').Substring(0, 8)))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null

# The lines git prints with GIT_TRACE=1 and GIT_TRACE_PACKET=1 while a push runs, in the order it
# prints them, and one line the push itself prints (the message a failure block keeps).
$traceLines = @(
    '15:41:02.100001 git.c:476               trace: built-in: git push --quiet --force git@bench:/srv/mirror.git HEAD:refs/camel-scratch/run'
    "15:41:02.120002 run-command.c:664       trace: run_command: ssh -o SendEnv=GIT_PROTOCOL git@bench 'git-receive-pack '\''/srv/mirror.git'\'''"
    '15:41:02.200003 pkt-line.c:85           packet:        push< \2'
    '15:41:02.300004 pkt-line.c:85           packet:  receive-pack> 0000'
    '15:41:02.350005 pkt-line.c:85          packet:        push> <old> <new> refs/camel-scratch/run'
    '15:41:02.360006 pkt-line.c:85          packet:        push> 0000'
    '15:41:02.400005 sideband.c:91           remote: hook: accepted, 1 ref'
)

function Read-Phases {
    param([string]$Path)
    @(Get-Content -LiteralPath $Path | Where-Object { $_ -and -not $_.StartsWith('#') })
}

# --- a normal push: every moment lands, in order, and the summary says so -------------------------
$normal = Join-Path $scratch 'normal.phases'
$record = New-StagingPushPhases -Path $normal -Run '20261207_000000_00000_test'
Add-StagingPushPhase -Record $record -Phase 'gate'
foreach ($line in $traceLines) { Add-StagingPushTracePhase -Record $record -Line $line }
$summary = @(Complete-StagingPushPhases -Record $record -ExitCode 0 6>&1)

$rows = Read-Phases $normal
$phases = @($rows | ForEach-Object { ($_ -split '\s+')[1] })
Check 'a normal push records the six moments once each' (($phases -join ',') -eq 'gate,ssh,receive-pack,advertisement,pack-start,end') ('got ' + ($phases -join ','))
Check 'ssh is recorded after the gate' ($phases.IndexOf('ssh') -gt $phases.IndexOf('gate'))
Check 'receive-pack is recorded after ssh' ($phases.IndexOf('receive-pack') -gt $phases.IndexOf('ssh'))
Check 'the advertisement is recorded after receive-pack' ($phases.IndexOf('advertisement') -gt $phases.IndexOf('receive-pack'))
Check 'the pack start is recorded after the advertisement' ($phases.IndexOf('pack-start') -gt $phases.IndexOf('advertisement'))
Check 'the end is recorded last' ($phases.IndexOf('end') -eq ($phases.Count - 1))

$stamps = @($rows | ForEach-Object { [datetime]::Parse(($_ -split '\s+')[0]).ToUniversalTime() })
$monotonic = $true
for ($i = 1; $i -lt $stamps.Count; $i++) { if ($stamps[$i] -lt $stamps[$i - 1]) { $monotonic = $false } }
Check 'the stamps only move forward' $monotonic ($stamps -join ' ')

$summaryText = ($summary | Out-String -Width 4096)
Check 'the summary names all six moments' (@('gate=', 'ssh=', 'receive-pack=', 'advertisement=', 'pack-start=', 'end=' | Where-Object { $summaryText -notmatch [regex]::Escape($_) }).Count -eq 0) $summaryText.Trim()
Check 'the summary names the elapsed seconds' ($summaryText -match '\(\+\d+(\.\d+)? s\)') $summaryText.Trim()
Info ('summary: ' + $summaryText.Trim())

$header = @(Get-Content -LiteralPath $normal | Where-Object { $_.StartsWith('#') }) -join ' '
Check 'the file states that its stamps are the client side, not the host side' ($header -match 'client-side moments, not host time') $header
Check 'the file states that it names no cause' ($header -match 'names a cause') $header

# --- a push that stops at a moment: the file stops there, and keeps what it already said ----------
$hung = Join-Path $scratch 'hung.phases'
$record = New-StagingPushPhases -Path $hung -Run '20261207_000000_00000_hung'
Add-StagingPushPhase -Record $record -Phase 'gate'
Add-StagingPushTracePhase -Record $record -Line $traceLines[1]
Add-StagingPushTracePhase -Record $record -Line $traceLines[2]
# Nothing else happens: the push hung after the transport started and before the advertisement.
$hungRows = Read-Phases $hung
$hungPhases = @($hungRows | ForEach-Object { ($_ -split '\s+')[1] })
Check 'a push stopped at a moment leaves the file stopped there' (($hungPhases -join ',') -eq 'gate,ssh,receive-pack') ('got ' + ($hungPhases -join ','))
Check 'the moments before the stop are still in the file' ($hungPhases -contains 'gate')
Check 'no end is written for a push that did not end' (-not ($hungPhases -contains 'end'))

# --- the trace lines do not reach the failure message --------------------------------------------
$kept = @($traceLines | ForEach-Object { Get-StagingPushOutputLine -Line $_ } | Where-Object { $_ -ne '' })
Check 'the trace and packet lines are taken out of the kept output' ($kept.Count -eq 1) ('kept ' + $kept.Count)
Check 'the push own line is kept' ($kept.Count -eq 1 -and $kept[0] -match 'hook: accepted') ('kept ' + ($kept -join '|'))

# --- the copy to the host, when it cannot be made, is said and does not fail the run ---------------
$quiet = @(Send-StagingPushPhasesToHost -Record $record -SshExe (Join-Path $scratch 'no-such-ssh') -SshHost 'bench' -ScpExe (Join-Path $scratch 'no-such-scp') -RemoteDir '/tmp/camel-remote-test-1' 6>&1)
$quietText = ($quiet | Out-String -Width 4096)
Check 'a copy that cannot be made is said, not thrown' ($quietText -match 'could not be made') $quietText.Trim()
Check 'a copy that cannot be made names where the record still is' ($quietText -match [regex]::Escape($hung)) $quietText.Trim()

if (-not $Keep) { Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue } else { Info "the records are kept: $scratch" }

Write-Output ("{0} checks, {1} failed" -f $script:Checks, $script:Failed)
if ($script:Failed -gt 0) { exit 1 }
exit 0