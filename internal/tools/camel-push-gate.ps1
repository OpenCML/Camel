# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# A machine-wide gate on the one step of a remote run that talks to the build host: the staging
# mirror sync and the push of the run's scratch ref. Everything else a run does -- the build, the
# plan, the install -- happens on the host and is already queued there; the push is the only step
# every lane takes from its own workstation at the same moment, and twelve lanes starting together
# put twelve pushes, their hooks and twelve receive-packs on one repository. The host then spends
# its minutes accepting trees instead of building them, and every lane reads the delay as a slow
# bench.
#
# Three permits, not one: the pushes are cheap and independent, the mirror is one repository, and a
# gate of one would serialize lanes that have nothing to do with each other. Three is the width the
# host's receive-pack path was seen to carry without falling behind. A permit is a named mutex held
# for the sync and the push only -- not for the build, the plan or the install, which have their own
# queue on the host.
#
# A mutex rather than a lock file: a process that dies mid-push releases its permit when it exits,
# so a killed lane cannot wedge every other lane; a file that stands for a permit outlives the
# process that made it and needs a human to remove it. That is the whole reason for the choice.
#
# Waiters rotate over the permits and take the first free one, so no lane can be starved by a
# neighbour that always arrives first; when all three are busy they wait on all three at once and
# announce it once, a second after the wait began. Nothing here prints a heartbeat: the line is
# either "permit n" (it went straight through) or "waiting" followed by the permit line.

$script:CamelPushGatePermits = 3
$script:CamelPushGatePrefix = 'camel-push-gate'
# The shared ref integration on the staging repository is updated by one process at a time on a
# workstation: the same gate with one permit, under its own name, so no other push waits for it.
$script:CamelStagingRefGatePrefix = 'camel-staging-integration-ref'

function Enter-CamelPushGate {
    [CmdletBinding()]
    param(
        [int]$Permits = $script:CamelPushGatePermits,
        [string]$Prefix = $script:CamelPushGatePrefix,
        [int]$Wait = 250,
        [int]$BeatSeconds = 60
    )
    $mutexes = @()
    for ($i = 0; $i -lt $Permits; $i++) {
        $mutexes += New-Object -TypeName System.Threading.Mutex -ArgumentList @($false, "$Prefix-$i")
    }
    $index = -1
    $announced = $false
    # The first pass asks without waiting: a lane that arrives alone must not pay for the gate.
    for ($i = 0; $i -lt $Permits; $i++) {
        try {
            if ($mutexes[$i].WaitOne(0)) { $index = $i; break }
        } catch [System.Threading.AbandonedMutexException] {
            # The previous holder died holding it. The permit is ours now, and the run it was
            # protecting never finished -- which the caller's own reading of its push will say.
            $index = $i; break
        }
    }
    if ($index -lt 0) {
        $handles = [System.Threading.WaitHandle[]]$mutexes
        $started = [DateTime]::UtcNow
        $announced = $false
        $nextBeat = $BeatSeconds
        while ($index -lt 0) {
            # WaitAny acquires the mutex it reports: the index it returns is held from here on, and
            # asking that mutex again would take it a second time, which one release does not undo --
            # the permit would stay held until the process exits and then be found abandoned. A
            # mutex whose holder died is reported by an exception that names it; it is acquired too.
            try {
                $signaled = [System.Threading.WaitHandle]::WaitAny($handles, $Wait)
            } catch [System.Threading.AbandonedMutexException] {
                $signaled = $_.Exception.MutexIndex
            }
            $waitedSeconds = ([DateTime]::UtcNow - $started).TotalSeconds
            if (-not $announced -and $waitedSeconds -ge 1) {
                Write-Host "[camel-remote] waiting for a push gate permit (push gate: waiting, all $Permits busy; named mutexes $Prefix-0..$($Permits - 1))"
                $announced = $true
            }
            if ($announced -and $waitedSeconds -ge $nextBeat) {
                Write-Host ("[camel-remote] still waiting for a push gate permit: {0} s" -f [int]$waitedSeconds)
                $nextBeat += $BeatSeconds
            }
            if ($signaled -ge 0 -and $signaled -lt $Permits) { $index = $signaled }
        }
    }
    if ($announced) {
        Write-Host ("[camel-remote] waited {0} s for a push gate permit" -f [int]([DateTime]::UtcNow - $started).TotalSeconds)
    }
    Write-Host "[camel-remote] push gate: permit $index"
    for ($i = 0; $i -lt $Permits; $i++) {
        if ($i -ne $index) { $mutexes[$i].Dispose() }
    }
    return [pscustomobject]@{ Index = $index; Mutex = $mutexes[$index] }
}

function Exit-CamelPushGate {
    [CmdletBinding()]
    param($Gate)
    if ($null -eq $Gate) { return }
    try { [void]$Gate.Mutex.ReleaseMutex() } catch { }
    try { $Gate.Mutex.Dispose() } catch { }
}