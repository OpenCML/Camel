# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The moments of a staging push, written down while the push is happening.
#
# A push that takes minutes cannot be attributed after the fact: the run is gone, and the only thing
# left is that it was slow. This record is taken as the push runs, one line per moment, each line
# appended and closed when it is taken -- so a push that hangs, times out or is killed leaves a file
# whose last line names the moment it never got past. That last line is the whole diagnostic value:
# `ssh` with no `receive-pack` after it says the host's side was never reached; `receive-pack` with
# an `advertisement` and no `end` says the push stopped after the refs were advertised and before the
# pack was carried -- the shape one probe measured by hand, and the reason this record exists.
#
# The moments:
#   gate           the permit was taken; the clock starts here
#   ssh            the transport started the ssh command
#   receive-pack   the remote command was started
#   advertisement  the remote's ref advertisement ended (its flush packet arrived)
#   pack-start     the client's command section was sent (its own flush packet left), so the pack is
#                  what the push is doing from here on
#   end            the push returned, with its exit code
#
# The limits of the reading, stated in the file itself: `ssh` and `receive-pack` are the moments the
# client started those commands, read from the client's own `GIT_TRACE`, not the moment the host was
# doing anything; the advertisement and the pack start are the packet lines the client read and wrote,
# also client-side. None of them is host time, and none of them says why a push was slow.
#
# Nothing here decides a cause and nothing here changes the push: the trace variables go to the one
# git process, the lines they add are taken out of what the failure message keeps, and the push is run
# with the same arguments it was run with before.

function New-StagingPushPhases {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Run
    )
    $dir = Split-Path -Parent $Path
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    }
    $encoding = New-Object System.Text.UTF8Encoding($false)
    $head = @(
        "# staging push phases of $Run"
        '# ssh and receive-pack are the moments the client started those commands (git''s own trace),'
        '# and advertisement is the last ref-advertisement line the client read, pack-start the flush'
        '# it wrote after its commands: all four are client-side moments, not host time, and none of'
        '# them names a cause.'
    ) -join "`n"
    [IO.File]::AppendAllText($Path, $head + "`n", $encoding)
    return [pscustomobject]@{
        Path  = $Path
        Run   = $Run
        Clock = $null
        Seen  = @{}
    }
}

function Add-StagingPushPhase {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Record,
        [Parameter(Mandatory = $true)][string]$Phase,
        [string]$Detail = ''
    )
    if (-not $Record) { return }
    if ($Phase -eq 'gate' -and $null -eq $Record.Clock) {
        $Record.Clock = [Diagnostics.Stopwatch]::StartNew()
    }
    $stamp = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ss.fffZ')
    $line = '{0} {1}' -f $stamp, $Phase
    if ($Detail) { $line = '{0} {1}' -f $line, $Detail }
    [IO.File]::AppendAllText($Record.Path, $line + "`n", (New-Object System.Text.UTF8Encoding($false)))
    $Record.Seen[$Phase] = $stamp
}

function Add-StagingPushTracePhase {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Record,
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Line
    )
    if (-not $Record -or -not $Line) { return }
    # git's own name for the transport step, and the remote command that step is carrying: with an ssh
    # remote the client starts one process, `ssh … git-receive-pack <path>`, so the moment it starts
    # ssh is also the moment the host's receive-pack is started -- as far as the client can see, which
    # is what the file's header says. Then the flush packet that ends the ref advertisement.
    if ($Line -match 'trace: run_command: .*\bssh\b') {
        if (-not $Record.Seen.ContainsKey('ssh')) {
            Add-StagingPushPhase -Record $Record -Phase 'ssh'
        }
        if ($Line -match 'git-receive-pack' -and -not $Record.Seen.ContainsKey('receive-pack')) {
            Add-StagingPushPhase -Record $Record -Phase 'receive-pack'
        }
    } elseif ($Line -match 'trace: run_command: .*git-receive-pack' -and -not $Record.Seen.ContainsKey('receive-pack')) {
        Add-StagingPushPhase -Record $Record -Phase 'receive-pack'
    } elseif ($Line -match 'packet: .*> 0000' -and -not $Record.Seen.ContainsKey('advertisement')) {
        Add-StagingPushPhase -Record $Record -Phase 'advertisement'
    # The client's own flush after its command lines: the command section is finished and the pack is
    # what the push is doing from here on. It is the moment that separates a push stopped after the
    # advertisement from one stopped while the pack was being carried.
    } elseif ($Line -match 'packet: .*push> 0000' -and -not $Record.Seen.ContainsKey('pack-start')) {
        Add-StagingPushPhase -Record $Record -Phase 'pack-start'
    }
}

function Get-StagingPushOutputLine {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][AllowEmptyString()][string]$Line)
    # The trace and packet lines are the record's own; the push's message is what the failure block
    # prints, and a hundred packet lines in it would bury the one line that says what went wrong.
    if ($Line -match '^\d{2}:\d{2}:\d{2}\.\d+\s+\S+\s+(trace|packet): ') { return '' }
    return $Line
}

function Complete-StagingPushPhases {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][AllowNull()]$Record,
        [int]$ExitCode = 0,
        [switch]$Quiet
    )
    if (-not $Record) { return }
    Add-StagingPushPhase -Record $Record -Phase 'end' -Detail "exit=$ExitCode"
    if (-not $Quiet) {
        $elapsed = if ($null -ne $Record.Clock) { [math]::Round($Record.Clock.Elapsed.TotalSeconds, 1) } else { 0 }
        $words = foreach ($phase in @('gate', 'ssh', 'receive-pack', 'advertisement', 'pack-start', 'end')) {
            $value = if ($Record.Seen.ContainsKey($phase)) { $Record.Seen[$phase] } else { 'not-reached' }
            '{0}={1}' -f $phase, $value
        }
        Write-Host ("[camel-remote] staging push phases: {0} (+{1} s)" -f ($words -join ' '), $elapsed)
    }
}

function Send-StagingPushPhasesToHost {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][AllowNull()]$Record,
        [Parameter(Mandatory = $true)][string]$SshExe,
        [Parameter(Mandatory = $true)][string]$SshHost,
        [Parameter(Mandatory = $true)][string]$ScpExe,
        [Parameter(Mandatory = $true)][string]$RemoteDir,
        [string[]]$SshArguments = @(),
        [string[]]$ScpArguments = @()
    )
    if (-not $Record -or -not (Test-Path -LiteralPath $Record.Path)) { return }
    # Both calls happen after the push has returned: they are the record's journey, not a step of the
    # push, and the gate is already released. A copy that cannot be made is said out loud and does not
    # fail the run -- the file is still on this workstation, and a reading that exists in one place is
    # worth more than a run turned red by its own bookkeeping.
    # A connection that opens and then says nothing is given up after half a minute: the run waits here.
    $bounded = @('-o', 'ConnectTimeout=15', '-o', 'ServerAliveInterval=10', '-o', 'ServerAliveCountMax=3')
    try {
        $null = & $SshExe @bounded @SshArguments $SshHost "mkdir -p $RemoteDir" 2>&1
        & $ScpExe @bounded @ScpArguments -q $Record.Path ("{0}:{1}/staging-push.phases" -f $SshHost, $RemoteDir) 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) {
            Write-Host "[camel-remote] staging push phases: also kept at $RemoteDir/staging-push.phases"
        } else {
            Write-Host "[camel-remote] staging push phases: the copy to ${SshHost}:$RemoteDir could not be made (scp exit $LASTEXITCODE); the record is at $($Record.Path)"
        }
    } catch {
        Write-Host "[camel-remote] staging push phases: the copy to ${SshHost}:$RemoteDir could not be made ($($_.Exception.Message)); the record is at $($Record.Path)"
    }
}