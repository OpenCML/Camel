# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The run registry's one writer.
#
# `run-registry.jsonl` is one compact JSON line per run snapshot, keyed by `runId`; a reader keeps the
# last line per run. Three callers publish into it -- the host runner (`camel-remote.ps1`) and the two
# local helpers (`camel-build.ps1`, `camel-test.ps1`) -- and a second copy of the append-and-compact
# rule is how two writers end up disagreeing about the same file. So the rule lives here, once.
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