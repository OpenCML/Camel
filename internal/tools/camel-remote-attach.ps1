# Reading on after the connection to a run on the build host was lost.
#
# A run's output travels over the ssh session that started it. When the network drops, the run goes on
# and its host copy (`~/<workroot>/.remote-runs/<stamp>.out`, written by the guard in camel-remote.ps1)
# goes on with it, but the session is dead. The guard leaves a small script beside the copy,
# `<stamp>.attach`: given a byte position it sends the copy from there, follows it until the run ends,
# and names its own session as the run's reader, so the host's watchdog does not end the run. The caller
# starts that script with the bytes it already has, and the stream continues where it broke off.
#
# This file holds what can be decided without a host; `camel-remote-attach.test.ps1` runs it.

# A dead connection is noticed after a minute without an answer. Without this a session whose network
# went away for good waits for ever: TCP says nothing to a side that only listens.
$script:CamelAliveOptions = @('-o', 'ConnectTimeout=20', '-o', 'ServerAliveInterval=15', '-o', 'ServerAliveCountMax=4')

# How long the host stays unreachable before the caller stops trying, and the pause between two tries.
$script:CamelAttachLimitSeconds = 3600
$script:CamelAttachPauseSeconds = 5

# The host copy's path, from the line the run prints before anything else; '' for any other line.
function Get-CamelRunCopyPath {
    param([string]$Line)
    if ($Line -match "^\[camel-remote\] this run's output is kept on the host at (/[A-Za-z0-9._/-]+\.out) ") { return $Matches[1] }
    return ''
}

# The remote command that continues the copy after `$Received` bytes. No character in it is special to
# a shell, the command processor or ssh: the argument passes through all three.
function Get-CamelAttachCommand {
    param([string]$CopyPath, [long]$Received)
    return 'bash {0} {1}' -f ($CopyPath -replace '\.out$', '.attach'), ($Received + 1)
}

# What to do once the session has ended and everything it wrote has been read:
#   'end'      the run said its exit code, or there is no copy to go on from, or the run is over;
#              a first session that ended with the run's own status is a run that is over;
#   'attach'   the session is gone and the run may not be: connect again;
#   'give-up'  the host has been out of reach for longer than the limit.
# `$AttachEnded` is set when an attached session said the run's process is gone. `$SessionExit` is the status
# of the session that ended: ssh's own failure is 255, and anything else came from the host. An attached
# session that ended without saying the run is over is a connection that failed, whatever its status.
function Get-CamelStreamStep {
    param([bool]$HasExit, [string]$CopyPath, [bool]$AttachEnded, [double]$LostSeconds, $SessionExit, [int]$Attached)
    if ($HasExit -or $AttachEnded -or $CopyPath -eq '') { return 'end' }
    if ($Attached -eq 0 -and $SessionExit -ne 255) { return 'end' }
    if ($LostSeconds -ge $script:CamelAttachLimitSeconds) { return 'give-up' }
    return 'attach'
}

# How long a step before the run has started waits for a host that does not answer.
$script:CamelReachLimitSeconds = 1800

# Asked after a step that talks to the host has failed: waits until the host answers, and says whether
# the step is worth another try. A host that answers at once is an answer too: a network that was gone
# for less than one timeout is back by the time this asks.
function Wait-CamelHost {
    param([string]$SshExe, [string]$SshHost, [string]$Step)
    # ssh says why it could not connect on its error stream, and that is not an error of this script.
    $ErrorActionPreference = 'Continue'
    $since = Get-Date
    $said = $false
    while ($true) {
        & $SshExe $script:CamelAliveOptions $SshHost 'true' 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) {
            if ($said) { Write-Host ("[camel-remote] {0} answers again after {1} s; going on with {2}" -f $SshHost, [int]((Get-Date) - $since).TotalSeconds, $Step) }
            return $true
        }
        if (((Get-Date) - $since).TotalSeconds -ge $script:CamelReachLimitSeconds) {
            Write-Host ("[camel-remote] {0} has not answered for {1} s" -f $SshHost, [int]((Get-Date) - $since).TotalSeconds)
            return $false
        }
        if (-not $said) {
            Write-Host ("[camel-remote] {0} does not answer at {1}; waiting for it, up to {2} minutes" -f $SshHost, $Step, [int]($script:CamelReachLimitSeconds / 60))
            $said = $true
        }
        Start-Sleep -Seconds $script:CamelAttachPauseSeconds
    }
}
