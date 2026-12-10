# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# What a run says while it waits.
#
# A step that blocks -- the push gate, a git call to the staging repository, the copy to the host, the
# host's own output -- prints nothing while it blocks, so a run that is stuck reads exactly like a run
# that is working. Each such step announces what it waits for and where (the lock, the ref, the path),
# says once a minute that it is still waiting and for how long, and says how long the wait took when it
# ends. The wait itself is not changed: no timeout is added or moved here.
#
# The minute line comes from a timer thread, because the step it reports on is a native command the
# script is blocked in. The thread writes to the console's standard output, the same stream
# `Write-Host` reaches when the run is redirected.

if (-not ('CamelWaitHeartbeat' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Diagnostics;
using System.Threading;

public sealed class CamelWaitHeartbeat : IDisposable
{
    private readonly string what;
    private readonly Stopwatch clock = Stopwatch.StartNew();
    private Timer timer;

    public CamelWaitHeartbeat(string what, int periodSeconds)
    {
        this.what = what;
        int period = periodSeconds * 1000;
        this.timer = new Timer(Tick, null, period, period);
    }

    private void Tick(object state)
    {
        try
        {
            Console.Out.WriteLine("[camel-remote] still waiting for " + what + ": " + (int)clock.Elapsed.TotalSeconds + " s");
            Console.Out.Flush();
        }
        catch (Exception) { }
    }

    public double Stop()
    {
        Timer t = Interlocked.Exchange(ref timer, null);
        if (t != null) { t.Dispose(); }
        return clock.Elapsed.TotalSeconds;
    }

    public void Dispose() { Stop(); }
}
'@
}

function Start-CamelWait {
    # Says what is waited for and where, and starts the minute line. Returns the handle for Stop-CamelWait.
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$What,
        [Parameter(Mandatory = $true)][string]$Where,
        [int]$PeriodSeconds = 60
    )
    Write-Host "[camel-remote] waiting for $What ($Where)"
    return [pscustomobject]@{
        What      = $What
        Heartbeat = New-Object CamelWaitHeartbeat -ArgumentList @($What, $PeriodSeconds)
    }
}

function Stop-CamelWait {
    # Ends the minute line and says how long the wait took.
    [CmdletBinding()]
    param($Wait)
    if ($null -eq $Wait) { return }
    $seconds = $Wait.Heartbeat.Stop()
    Write-Host ("[camel-remote] waited {0} s for {1}" -f [int][Math]::Round($seconds), $Wait.What)
}
