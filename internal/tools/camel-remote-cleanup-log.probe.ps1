# The cleanup record: what a removal writes, and what a refused removal must not write.
#
# `camel-remote.ps1` appends one line to `<root>/.records/cleanup.log` for every host checkout it
# removes, and writes nothing for a tree it keeps. This probe runs the *shipped* guard (the
# `$cleanupGuard` fragment in `camel-remote.ps1`) against a fake `~/camel-work` through a real bash,
# and checks that line against the state each tree was built in:
#
#   a. eligible candidates (recorded, unlocked, no process, idle) -> one line each, and the four
#      readings in #6 match what the fixture was built as, field by field;
#   b. the console line is still printed;
#   c. an ineligible candidate (a process whose cwd is inside it) -> no line, and the tree is still
#      there: "no line" therefore means "not removed", not "unknown";
#   d. appended, not overwritten: two removals, two lines, naming two trees;
#   e. this probe exits non-zero when any of the above fails, so a green summary cannot be read out
#      of a probe that did not run.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-cleanup-log.probe.ps1 -BashHost <ssh alias>
#
# It needs a bash with flock, cksum, find and /proc (the build host has all four). It starts no run,
# builds nothing, and touches only its own `mktemp -d` on the host.

[CmdletBinding()]
param(
    # ssh alias of a machine with bash, flock, cksum and find.
    [string]$BashHost = '',
    # Keep the remote scratch directory and print its path.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'

$script:failed = 0
$script:checked = 0
function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { Write-Host "        $Detail" }
    }
}

# The guard is a single-quoted here-string in camel-remote.ps1: no PowerShell escaping inside it, so
# what this probe runs is byte for byte what a run writes into `run.sh`.
$srcText = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1'))
$guardMatch = [regex]::Match($srcText, "(?s)\`$cleanupGuard = @'\r?\n(.*?)\r?\n'@")
if (-not $guardMatch.Success) { throw 'the cleanup guard was not found in camel-remote.ps1' }
$guard = $guardMatch.Groups[1].Value

# The fixtures, and what the record has to say about them:
#   dead-a   absent from live, unlocked, no process, idle 20 minutes, recorded -> removed
#   dead-c   the same, so one sweep removes two and the append is visible    -> removed
#   busy-b   absent, idle, recorded, but a process has its cwd inside         -> kept, no line
$bash = @'
set -u
export CAMEL_RUN_ID=12345-20261206052433
export CAMEL_LANE=lane-probe
T=$(mktemp -d)/camel-work
O=$(dirname "$T")
mkdir -p "$T/.records" "$T/bin"
for k in dead-a dead-c; do
    printf '%s\n' record > "$T/.records/$k"
    mkdir -p "$T/$k/sub"
    printf '0123456789\n' > "$T/$k/sub/file"
    touch -d '20 minutes ago' "$T/$k/sub/file" "$T/$k/sub" "$T/$k"
done
printf '%s\n' record > "$T/.records/busy-b"
mkdir -p "$T/busy-b"
printf '0123456789\n' > "$T/busy-b/file"
touch -d '20 minutes ago' "$T/busy-b/file" "$T/busy-b"
du -sh "$T/dead-a" | cut -f1 > "$O/size-before.txt"
( cd "$T/busy-b" && exec sleep 300 ) &
BGPID=$!
sleep 1
cleanup_host_checkouts "$T" "live-none" "1" "Camel.git" > "$O/out1.txt" 2>&1
kill "$BGPID" 2>/dev/null || true
echo "===SIZE_BEFORE==="
cat "$O/size-before.txt"
echo "===OUT1==="
cat "$O/out1.txt"
echo "===LOG==="
if [ -f "$T/.records/cleanup.log" ]; then cat "$T/.records/cleanup.log"; else echo "(no cleanup.log)"; fi
echo "===KEYS==="
for k in dead-a dead-c busy-b; do if [ -d "$T/$k" ]; then echo "$k=present"; else echo "$k=gone"; fi; done
echo "===SCRATCH==="
echo "$T"
echo "===DONE==="
'@

if (-not $BashHost) {
    Write-Host '  SKIP  the probe needs a bash with flock, cksum, find and /proc: give -BashHost <ssh alias>'
    Write-Host ''
    Write-Host '0 checks, 0 failed (nothing ran: a probe that did not run is not a green one)'
    exit 2
}

$local = Join-Path ([IO.Path]::GetTempPath()) 'cleanup-log-probe.sh'
[IO.File]::WriteAllText($local, ($guard + "`n" + $bash + "`n"))
$remoteName = 'cleanup-log-probe-' + [guid]::NewGuid().ToString('N').Substring(0, 12) + '.sh'
& scp -q -o ConnectTimeout=15 $local "${BashHost}:/tmp/$remoteName"
if ($LASTEXITCODE -ne 0) { throw "scp to $BashHost failed" }
$raw = @(& ssh -o ConnectTimeout=20 $BashHost "bash /tmp/$remoteName; echo RC=`$?")
if (-not $Keep) { & ssh -o ConnectTimeout=15 $BashHost "rm -f /tmp/$remoteName" | Out-Null }

$text = ($raw -join "`n")
$rc = if ($text -match 'RC=(\d+)') { [int]$Matches[1] } else { -1 }
# A section runs from its own `===NAME===` line to the next marker line; splitting on the name
# alone would hand back the whole rest of the transcript, and a comparison against that can only be
# "different".
function Section([string]$name) {
    $lines = $text -split "\r?\n"
    $start = -1
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -eq ('===' + $name + '===')) { $start = $i + 1; break } }
    if ($start -lt 0) { return '' }
    $out = @()
    for ($i = $start; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match '^===[A-Z0-9_]+===$') { break }
        $out += $lines[$i]
    }
    return ($out -join "`n").Trim()
}
$sizeBefore = (Section 'SIZE_BEFORE') -replace "`r", ''
$sizeBefore = $sizeBefore.Trim()
$out1 = Section 'OUT1'
$log = Section 'LOG'
$keys = Section 'KEYS'
$scratch = Section 'SCRATCH'
$logLines = @($log -split "`n" | Where-Object { $_.Trim() -ne '' -and $_ -notmatch '^\(no cleanup.log\)$' })
$first = if ($logLines.Count -ge 1) { $logLines[0] } else { '' }
$f = @($first -split "`t" | ForEach-Object { ($_ -replace "`r", '').Trim() })

Check 'the shipped guard ran to the end' ($rc -eq 0 -and $text -match '===DONE===') "RC=$rc"
# a. one line per removed tree, readings matching the fixture field by field.
Check 'a. the eligible trees left one line each' ($logLines.Count -eq 2) $log
Check 'a. a line has the six fields' ($f.Count -eq 6) ("fields=" + $f.Count + " line=" + $first)
Check 'a. field 1 is an ISO8601 time with an offset' ($f.Count -ge 1 -and $f[0] -match '^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}[+-]\d{2}:\d{2}$') $f[0]
Check 'a. field 2 is a host name' ($f.Count -ge 2 -and $f[1].Length -gt 0) $f[1]
Check 'a. field 3 names the run and the lane that watched it' ($f.Count -ge 3 -and $f[2] -eq 'run=12345-20261206052433 lane=lane-probe') $f[2]
Check 'a. field 4 is the tree name' ($f.Count -ge 4 -and $f[3] -match '^tree=dead-[ac]$') $f[3]
Check 'a. field 5 is the size measured before the removal' ($f.Count -ge 5 -and $f[4] -eq ("size_before=" + $sizeBefore)) ("[" + $f[4] + "] len=" + $f[4].Length + " vs [" + $sizeBefore + "] len=" + $sizeBefore.Length + " cmp=" + ($f[4] -eq ("size_before=" + $sizeBefore)))
Check 'a. field 6 says record=yes (the fixture wrote one)' ($f.Count -ge 6 -and $f[5] -match 'record=yes') $f[5]
Check 'a. field 6 says lock=FREE (nothing held it)' ($f.Count -ge 6 -and $f[5] -match 'lock=FREE') $f[5]
Check 'a. field 6 says cwd_processes=0 (measured, and it was 0)' ($f.Count -ge 6 -and $f[5] -match 'cwd_processes=0') $f[5]
Check 'a. field 6 says last_change is at least ten minutes' ($f.Count -ge 6 -and $f[5] -match 'last_change=(\d+)s' -and [int]$Matches[1] -ge 600) $f[5]
# b. the console line is still there.
Check 'b. the console line still says the tree went' ($out1 -match 'removing host checkout dead-a, its worktree is gone') $out1
# c. the ineligible tree: no line, and still on disk.
Check 'c. the busy tree is still there' ($keys -match 'busy-b=present') $keys
Check 'c. the busy tree left no line' (-not ($logLines -match 'tree=busy-b')) $log
Check 'c. the console says why it was kept' ($out1 -match 'keeping host checkout busy-b: a process is using it') $out1
Check 'c. the eligible trees are gone from disk' (($keys -match 'dead-a=gone') -and ($keys -match 'dead-c=gone')) $keys
# d. appended, not overwritten.
Check 'd. two removals left two lines, not one rewritten line' ($logLines.Count -eq 2) ("lines=" + $logLines.Count)
Check 'd. the two lines name the two trees' ((($logLines -join ' ') -match 'tree=dead-a') -and (($logLines -join ' ') -match 'tree=dead-c')) ($logLines -join ' | ')

if ($Keep) { Write-Host "  (remote scratch kept: $scratch)" }
Write-Host ''
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0