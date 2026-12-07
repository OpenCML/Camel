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

function Enter-CamelPushGate {
    [CmdletBinding()]
    param(
        [int]$Permits = $script:CamelPushGatePermits,
        [string]$Prefix = $script:CamelPushGatePrefix,
        [int]$Wait = 250
    )
    $mutexes = @()
    for ($i = 0; $i -lt $Permits; $i++) {
        $mutexes += New-Object -TypeName System.Threading.Mutex -ArgumentList @($false, "$Prefix-$i")
    }
    $index = -1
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
        while ($index -lt 0) {
            $signaled = [System.Threading.WaitHandle]::WaitAny($handles, $Wait)
            if (-not $announced -and ([DateTime]::UtcNow - $started).TotalSeconds -ge 1) {
                Write-Host "[camel-remote] push gate: waiting, all $Permits busy"
                $announced = $true
            }
            if ($signaled -lt 0) { continue }
            for ($i = 0; $i -lt $Permits; $i++) {
                try {
                    if ($mutexes[$i].WaitOne(0)) { $index = $i; break }
                } catch [System.Threading.AbandonedMutexException] {
                    $index = $i; break
                }
            }
        }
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