# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# What a run says while it waits.
#
# A step that blocks -- the push gate, a git call to the staging repository, the copy to the host, the
# host's own output -- prints nothing while it blocks, so a run that is stuck reads exactly like a run
# that is working. Each such step announces what it waits for and where (the lock, the ref, the path),
# says once a minute that it is still waiting and for how long, and says how long the wait took when it
# ends.
#
# The wait has a limit. An ssh client can stop answering with its keep-alive options set, and the step
# is a native command the script cannot leave. When the limit passes, the timer ends the ssh and scp
# processes this process started during the wait, and only those; the step then returns with a failure,
# which its caller handles as it handles any other. A step that tries again gets the limit again.
#
# The minute line comes from a timer thread, because the step it reports on is a native command the
# script is blocked in. The thread writes to the console's standard output, the same stream
# `Write-Host` reaches when the run is redirected.

if (-not ('CamelWaitHeartbeat' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

public sealed class CamelWaitHeartbeat : IDisposable
{
    private readonly string what;
    private readonly Stopwatch clock = Stopwatch.StartNew();
    private readonly DateTime began = DateTime.Now;
    private readonly double limit;
    private double next;
    private Timer timer;

    public CamelWaitHeartbeat(string what, int periodSeconds, int limitSeconds)
    {
        this.what = what;
        this.limit = limitSeconds;
        this.next = limitSeconds;
        int period = periodSeconds * 1000;
        this.timer = new Timer(Tick, null, period, period);
    }

    private void Tick(object state)
    {
        try
        {
            Console.Out.WriteLine("[camel-remote] still waiting for " + what + ": " + (int)clock.Elapsed.TotalSeconds + " s");
            Console.Out.Flush();
            if (limit > 0 && clock.Elapsed.TotalSeconds >= next)
            {
                next = clock.Elapsed.TotalSeconds + limit;
                foreach (int pid in Connections())
                {
                    Console.Out.WriteLine("[camel-remote] " + what + " gave no result in " + (int)limit + " s: ending its connection (pid " + pid + ")");
                    Console.Out.Flush();
                    try { using (Process p = Process.GetProcessById(pid)) { p.Kill(); } } catch (Exception) { }
                }
            }
        }
        catch (Exception) { }
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct Entry
    {
        public uint size, usage, pid;
        public IntPtr heap;
        public uint module, threads, parent;
        public int priority;
        public uint flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string name;
    }
    [DllImport("kernel32.dll", SetLastError = true)] private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint pid);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern bool Process32FirstW(IntPtr snapshot, ref Entry entry);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern bool Process32NextW(IntPtr snapshot, ref Entry entry);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);

    // The ssh and scp processes below this process that started during the wait. The start time is
    // read at every step down: a parent's number may have been given to another process since.
    private List<int> Connections()
    {
        List<Entry> all = new List<Entry>();
        IntPtr snapshot = CreateToolhelp32Snapshot(2, 0);
        try
        {
            Entry entry = new Entry();
            entry.size = (uint)Marshal.SizeOf(typeof(Entry));
            for (bool more = Process32FirstW(snapshot, ref entry); more; more = Process32NextW(snapshot, ref entry)) { all.Add(entry); }
        }
        finally { CloseHandle(snapshot); }
        List<int> found = new List<int>();
        Queue<uint> below = new Queue<uint>();
        below.Enqueue((uint)Process.GetCurrentProcess().Id);
        while (below.Count > 0)
        {
            uint parent = below.Dequeue();
            foreach (Entry e in all)
            {
                if (e.parent != parent || e.pid == parent) { continue; }
                try { using (Process p = Process.GetProcessById((int)e.pid)) { if (p.StartTime < began.AddSeconds(-1)) { continue; } } }
                catch (Exception) { continue; }
                below.Enqueue(e.pid);
                string name = e.name.ToLowerInvariant();
                if (name == "ssh.exe" || name == "scp.exe") { found.Add((int)e.pid); }
            }
        }
        return found;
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
        [int]$PeriodSeconds = 60,
        [int]$LimitSeconds = 600
    )
    Write-Host "[camel-remote] waiting for $What ($Where)"
    return [pscustomobject]@{
        What      = $What
        Heartbeat = New-Object CamelWaitHeartbeat -ArgumentList @($What, $PeriodSeconds, $LimitSeconds)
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
