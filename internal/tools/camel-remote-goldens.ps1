# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The goldens a `-UpdateGolden` run rewrote on the host, read from the host's stream and written into
# the calling tree. The host's side of it is the `$goldenStage` in `camel-remote.ps1`: which files it
# sends is what the run wrote after its marker and what a plan declares as a snapshot's `golden`
# (or lies in a `golden/` directory); this file is the receiving half.

# The state of one block between `__CAMEL_REMOTE_GOLDENS_BEGIN__` and `__CAMEL_REMOTE_GOLDENS_END__`.
function New-CamelGoldenBlock {
    [pscustomobject]@{
        Open  = $false
        Ended = $false
        List  = @()
        Path  = ''
        Buf   = $null
        Count = -1
        State = ''
    }
}

# One line of the host's stream. True when the block consumed it (a marker, or any line inside the
# block: a stage message is printed here rather than falling through to the parsers after it), false
# when the line is not the block's.
function Step-CamelGoldenBlock {
    param($Block, [string]$Line, [string]$CleanLine)
    if ($Line -match '__CAMEL_REMOTE_GOLDENS_BEGIN__') {
        $Block.Open = $true
        $Block.List = @()
        $Block.Path = ''
        $Block.Buf = $null
        $Block.Count = -1
        $Block.State = ''
        return $true
    }
    if ($Line -match '__CAMEL_REMOTE_GOLDENS_END__') {
        $Block.Open = $false
        $Block.Ended = $true
        return $true
    }
    if (-not $Block.Open) { return $false }
    if ($CleanLine -match '^GOLDEN_PATH=(.+)$') {
        $Block.Path = $Matches[1]
    } elseif ($CleanLine -match '^GOLDENS_COUNT=(\d+)$') {
        $Block.Count = [int]$Matches[1]
    } elseif ($CleanLine -match '^GOLDENS_STATE=(\w+)$') {
        $Block.State = $Matches[1]
    } elseif ($Line -match '__CAMEL_REMOTE_GOLDEN_BEGIN__') {
        $Block.Buf = New-Object System.Text.StringBuilder
    } elseif ($Line -match '__CAMEL_REMOTE_GOLDEN_END__') {
        if ($null -ne $Block.Buf -and $Block.Path) {
            $Block.List += [pscustomobject]@{ path = $Block.Path; payload = $Block.Buf.ToString() }
        }
        $Block.Buf = $null
        $Block.Path = ''
    } elseif ($null -ne $Block.Buf) {
        [void]$Block.Buf.Append($CleanLine)
    } else {
        Write-Host $Line
    }
    return $true
}

# Whether a path the host named may be written here: relative, inside the tree, under `test/` (where
# plans and their goldens live) or in a `golden/` directory, and never in `.git`.
function Test-CamelGoldenPath {
    param([string]$Rel)
    if ($Rel.StartsWith('/') -or $Rel -match '^[A-Za-z]:' -or $Rel -match '(^|/)\.\.(/|$)' -or $Rel -match '(^|/)\.git(/|$)') { return $false }
    return ($Rel -match '(^|/)golden/') -or $Rel.StartsWith('test/')
}

function Test-CamelBytesEqual {
    param([byte[]]$A, [byte[]]$B)
    if ($null -eq $A) { $A = [byte[]]@() }
    if ($null -eq $B) { $B = [byte[]]@() }
    if ($A.Length -ne $B.Length) { return $false }
    for ($i = 0; $i -lt $A.Length; $i++) { if ($A[$i] -ne $B[$i]) { return $false } }
    return $true
}

# Writes what the block carries into `$Root` and says so, one line per file with its path and byte
# count. A block that is not whole (no end marker, a list the host could not read, a count that does
# not match what arrived) writes nothing: the set is the state the stage exists to end. Inside a whole
# block each file stands alone, whether the local file was absent, empty, untracked or tracked: every
# one that can be carried is, and each one that cannot is named with its reason. Returns the counts
# and the problems; the caller turns a problem into the run's exit code.
function Write-CamelGoldenSet {
    param($Block, [string]$Root)
    $problems = @()
    $written = 0
    $same = 0
    $carried = 0
    $announced = 0
    if (-not $Block.Ended) {
        $problems += 'the host did not finish sending the goldens it rewrote (no end marker); nothing was written'
    } elseif ($Block.State -ne 'read') {
        $problems += "the host could not read the list of goldens it rewrote (GOLDENS_STATE='$($Block.State)'); nothing was written"
    } elseif ($Block.Count -ne @($Block.List).Count) {
        $problems += ("the host said it rewrote {0} golden(s) and {1} arrived; nothing was written" -f $Block.Count, @($Block.List).Count)
    } else {
        $announced = $Block.Count
        foreach ($golden in @($Block.List)) {
            $rel = ($golden.path -replace '\\', '/')
            if (-not (Test-CamelGoldenPath -Rel $rel)) {
                $problems += "the host named a path this write may not take: '$rel'"
                continue
            }
            $payload = ($golden.payload -replace '\s', '')
            # An empty payload is an empty file: the host's base64 of nothing is nothing.
            if ($payload.Length % 4 -ne 0 -or $payload -notmatch '^[A-Za-z0-9+/]*={0,2}$') {
                $problems += ("'{0}': the payload did not arrive intact ({1} chars, length mod 4 = {2})" -f $rel, $payload.Length, ($payload.Length % 4))
                continue
            }
            [byte[]]$bytes = [System.Convert]::FromBase64String($payload)
            $target = Join-Path $Root $rel
            $exists = Test-Path -LiteralPath $target -PathType Leaf
            if ($exists -and (Test-CamelBytesEqual ([System.IO.File]::ReadAllBytes($target)) $bytes)) {
                $same++
                $carried++
                Write-Host ("[camel-remote]   golden {0} ({1} bytes) already identical" -f $rel, $bytes.Length)
                continue
            }
            try {
                $dir = Split-Path -Parent $target
                if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
                [System.IO.File]::WriteAllBytes($target, $bytes)
                if (-not (Test-CamelBytesEqual ([System.IO.File]::ReadAllBytes($target)) $bytes)) {
                    throw 'the file read back differs from the bytes written'
                }
            } catch {
                $problems += ("'{0}': the host wrote it and it was not written here ({1})" -f $rel, $_.Exception.Message)
                continue
            }
            $written++
            $carried++
            Write-Host ("[camel-remote]   golden {0} ({1} bytes) written" -f $rel, $bytes.Length)
        }
    }
    if ($problems.Count -eq 0 -or $announced -gt 0) {
        Write-Host ("[camel-remote] goldens: {0} rewritten on the host, {1} written here, {2} already identical, {3} left stale in this tree" -f `
            $announced, $written, $same, ($announced - $carried))
    }
    return [pscustomobject]@{ Problems = $problems; Written = $written; Same = $same; Announced = $announced; Carried = $carried }
}
