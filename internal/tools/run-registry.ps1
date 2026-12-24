# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The run registry's one writer, and the one place that closes rows whose run is gone.
#
# `run-registry.jsonl` is one compact JSON line per run snapshot, keyed by `runId`; a reader keeps the
# last line per run. Three callers publish into it -- the host runner (`camel-remote.ps1`) and the two
# local helpers (`camel-build.ps1`, `camel-test.ps1`) -- and a second copy of the append-and-compact
# rule is how two writers end up disagreeing about the same file. So the rule lives here, once.
#
# A run whose process ended without writing its finish (a withdrawn lane, a closed window, a killed
# shell) leaves a row that still says `phase=starting` until a reader ages it out. That makes an idle
# lane look busy, and it is the row, not every reader's opinion of it, that is wrong. `camel-remote.ps1`
# closes those rows at its next start or `-Cancel`, through `Close-RunRegistryDeadRows` below; readers
# can keep reading the last line per run without knowing about pids.
#
# Every write is best-effort on purpose: the registry is a reading of the work, never a gate on it.
# A locked or unwritable file must not fail a build or a plan; the caller learns nothing (the function
# returns `$false` and the run goes on). The named mutex serialises appends between concurrent runs;
# the file is compacted only when it grows past half a megabyte, keeping the last line of each of the
# newest runs.

function Add-RunRegistryRow {
    param(
        # Absolute path of `run-registry.jsonl`.
        [Parameter(Mandatory = $true)][string]$Path,
        # The registry's own mutex (`Global\CamelRunRegistry`), shared by the three writers.
        [Parameter(Mandatory = $true)][System.Threading.Mutex]$Mutex,
        # The snapshot: a hashtable of the run's fields.
        [Parameter(Mandatory = $true)]$Row,
        [int]$CompactBytes = 524288,
        [int]$KeepRuns = 300
    )
    $encoding = New-Object System.Text.UTF8Encoding($false)
    $held = $false
    try {
        try {
            $held = $Mutex.WaitOne([TimeSpan]::FromSeconds(2))
        } catch [System.Threading.AbandonedMutexException] {
            # The previous writer died holding it; the wait succeeded and this process now owns it.
            $held = $true
        }
        if (-not $held) { return $false }
        $info = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
        if ($null -ne $info -and $info.Length -gt $CompactBytes) {
            # A reader keeps the last line per run, so compaction keeps exactly that: the newest line
            # of each of the newest $KeepRuns runs. Keeping the newest lines instead kept an hour:
            # a run writes a snapshot every few seconds, and three hundred lines were fourteen runs.
            $lines = @(Get-Content -LiteralPath $Path -ErrorAction SilentlyContinue)
            $seen = @{}
            $newestFirst = New-Object System.Collections.Generic.List[string]
            for ($i = $lines.Count - 1; $i -ge 0 -and $seen.Count -lt $KeepRuns; $i--) {
                $id = if ($lines[$i] -match '"runId"\s*:\s*"([^"]*)"') { $Matches[1] } else { "line $i" }
                if ($seen.ContainsKey($id)) { continue }
                $seen[$id] = $true
                $newestFirst.Add($lines[$i])
            }
            $newestFirst.Reverse()
            $keep = $newestFirst.ToArray()
            $tmp = "$Path.$PID.tmp"
            [System.IO.File]::WriteAllLines($tmp, [string[]]$keep, $encoding)
            # Not `Move-Item -Force`: it reports a destination a reader holds open as
            # ERROR_ALREADY_EXISTS (183, "cannot create a file when that file already exists"). Under
            # `$ErrorActionPreference = 'Stop'` -- which every caller sets -- that exception discarded
            # the compaction that had already been written, skipped the append below, and left
            # `run-registry.jsonl.<pid>.tmp` behind in stateDir. Same mechanism as
            # `camel-gate-state.ps1#Publish-CamelGateState`, spelled out here because the registry is
            # JSONL and this file is dot-sourced by `camel-remote.ps1`, which does not carry that
            # helper: one rename of a temp file beside the destination (the overwrite overload, i.e.
            # MOVEFILE_REPLACE_EXISTING, or `File.Replace` where that overload is missing), retried across the
            # milliseconds a reader holds the file. If it cannot land, the compaction is dropped and
            # the caller is told `$false`, never an exception.
            $published = $false
            # `File.Move(source, destination, overwrite)` exists on pwsh (.NET Core 3+) only; Windows
            # PowerShell 5.1 (.NET Framework) replaces the destination with `File.Replace` instead, which
            # likewise fails while a reader holds the file open.
            $overwriteMove = $null -ne [System.IO.File].GetMethod('Move', [type[]]@([string], [string], [bool]))
            for ($attempt = 0; $attempt -lt 25; $attempt++) {
                try {
                    if ($overwriteMove) {
                        [System.IO.File]::Move($tmp, $Path, $true)
                    } else {
                        [System.IO.File]::Replace($tmp, $Path, [NullString]::Value)
                    }
                    $published = $true
                    break
                } catch {
                    Start-Sleep -Milliseconds 40
                }
            }
            if (-not $published) {
                Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
                return $false
            }
        }
        $line = ($Row | ConvertTo-Json -Compress -Depth 6)
        [System.IO.File]::AppendAllText($Path, $line + "`n", $encoding)
        return $true
    } catch {
        # Advisory state only: never let the monitor break the work it monitors.
        return $false
    } finally {
        if ($held) { $Mutex.ReleaseMutex() }
    }
}

# The last line of each run in `run-registry.jsonl`. A reader that sees every snapshot would call a
# run both queued and done; the file is append-only until compaction, so the last snapshot is the run.
function Get-RunRegistryLatestRows {
    param([Parameter(Mandatory = $true)][string]$Path)
    $latest = [ordered]@{}
    if (-not (Test-Path -LiteralPath $Path)) { return @() }
    try {
        foreach ($line in @(Get-Content -LiteralPath $Path -ErrorAction Stop)) {
            if ([string]::IsNullOrWhiteSpace($line)) { continue }
            try { $row = $line | ConvertFrom-Json -ErrorAction Stop } catch { continue }
            if ($null -eq $row) { continue }
            $id = if ($null -ne $row.PSObject.Properties['runId'] -and "$($row.runId)" -ne '') {
                "$($row.runId)"
            } elseif ($null -ne $row.PSObject.Properties['pid'] -and "$($row.pid)" -ne '') {
                "pid-$($row.pid)-$($row.startedAt)"
            } else {
                ''
            }
            if ($id -eq '') { continue }
            $latest[$id] = $row
        }
    } catch {
        # An unreadable registry is not an empty one: close nothing rather than guess.
        return @()
    }
    return @($latest.Values)
}

# Close every open row whose process is gone, by appending its finishing snapshot. `IsAlive` is given
# the row, because `camel-remote.ps1` alone knows how to tell a run from a pid that now belongs to
# something else; this file only writes the result. A row already finished, or one with no pid to
# check, is left alone. `now` is a parameter so the test can pin the timestamp it asserts.
function Close-RunRegistryDeadRows {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][System.Threading.Mutex]$Mutex,
        [AllowEmptyCollection()][object[]]$Rows = @(),
        [Parameter(Mandatory = $true)][scriptblock]$IsAlive,
        [datetime]$Now = (Get-Date)
    )
    $closed = @()
    foreach ($row in @($Rows)) {
        if ($null -eq $row) { continue }
        if ($null -ne $row.PSObject.Properties['finishedAt'] -and "$($row.finishedAt)" -ne '') { continue }
        if ($null -eq $row.PSObject.Properties['pid'] -or $null -eq $row.pid -or "$($row.pid)" -eq '') { continue }
        if (& $IsAlive $row) { continue }
        # The writer takes the snapshot as a hashtable; the reader hands back pscustomobjects. Keep
        # every field so a closed row still says what it was, and add only what makes it finished.
        $snapshot = @{}
        foreach ($prop in $row.PSObject.Properties) { $snapshot[$prop.Name] = $prop.Value }
        $snapshot['state'] = 'abandoned'
        $snapshot['phase'] = 'abandoned'
        $snapshot['finishedAt'] = $Now.ToString('o')
        $snapshot['updatedAt'] = $Now.ToString('o')
        if (Add-RunRegistryRow -Path $Path -Mutex $Mutex -Row $snapshot) {
            $closed += [pscustomobject]@{
                runId    = "$($row.runId)"
                pid      = $row.pid
                worktree = if ($null -ne $row.PSObject.Properties['worktree']) { "$($row.worktree)" } else { '' }
                branch   = if ($null -ne $row.PSObject.Properties['branch']) { "$($row.branch)" } else { '' }
                phase    = "$($row.phase)"
            }
        }
    }
    return @($closed)
}

# The open rows of one lane -- the same worktree and the same branch -- whose run is still alive.
# `IsAlive` is again the caller's rule; a run of the same checkout on another branch is a different
# lane, and a finished or dead row is not a run to end. Rows written before `branch` was carried are
# not matched: guessing which lane they were would be the one way to end another lane's work.
function Get-RunRegistryLaneRows {
    param(
        [AllowEmptyCollection()][object[]]$Rows = @(),
        [string]$Path = '',
        [string]$Worktree = '',
        [string]$Branch = '',
        [int]$CurrentPid = 0,
        [Parameter(Mandatory = $true)][scriptblock]$IsAlive
    )
    $normalize = {
        param($value)
        if ([string]::IsNullOrWhiteSpace("$value")) { return '' }
        $text = "$value"
        try { if ([IO.Path]::IsPathRooted($text)) { $text = [IO.Path]::GetFullPath($text) } } catch { }
        return (($text -replace '\\', '/').TrimEnd('/'))
    }
    $wantPath = & $normalize $Path
    $found = @()
    if ($Branch -eq '') { return @() }
    foreach ($row in @($Rows)) {
        if ($null -eq $row) { continue }
        if ($null -ne $row.PSObject.Properties['finishedAt'] -and "$($row.finishedAt)" -ne '') { continue }
        if ($CurrentPid -gt 0 -and "$($row.pid)" -eq "$CurrentPid") { continue }
        $rowBranch = if ($null -ne $row.PSObject.Properties['branch']) { "$($row.branch)" } else { '' }
        if (-not [string]::Equals($rowBranch, $Branch, [StringComparison]::OrdinalIgnoreCase)) { continue }
        $rawPath = if ($null -ne $row.PSObject.Properties['path']) { "$($row.path)" } else { '' }
        $rowPath = & $normalize $rawPath
        # A full path names the worktree; a row that recorded a relative path (or none) can only be
        # matched by the worktree leaf it recorded, which is how the panel names the lane.
        $sameTree = if ([IO.Path]::IsPathRooted($rawPath) -and $wantPath -ne '' -and $rowPath -ne '') {
            [string]::Equals($rowPath, $wantPath, [StringComparison]::OrdinalIgnoreCase)
        } else {
            $null -ne $row.PSObject.Properties['worktree'] -and "$($row.worktree)" -eq $Worktree
        }
        if (-not $sameTree) { continue }
        if (-not (& $IsAlive $row)) { continue }
        $found += $row
    }
    return @($found)
}