# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The copy that puts a checkout into a build slot, and what it leaves behind for the compiler to read.
#
# A tree that already existed on the host arrives with the time of its checkout, and that time can be
# older than an object the slot built later. ninja compares times, so a file whose bytes changed is
# read as unchanged and its object is reused: a build that says nothing about the source it never
# compiled. The copy compares bytes instead -- a changed file lands with the time of this sync and an
# unchanged one keeps the time it had, which keeps an unchanged tree cheap.
#
# The scenarios build that state on purpose: an object newer than every source, a changed source that
# arrives earlier than the object, an unchanged one beside it. What the copy leaves behind is what
# ninja compares, so the times are the reading. The second scene syncs another tree over a slot that
# was configured for the first, and reads the cache and the record afterwards.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'git-bash.ps1')

$checks = 0
$failed = 0
function Check($name, $condition, $detail = '') {
    $script:checks++
    if ($condition) {
        Write-Output "PASS  $name"
    } else {
        $script:failed++
        Write-Output "FAIL  $name"
        if ($detail) { Write-Output ("      " + ($detail -replace "`r?`n", " / ")) }
    }
}

$bash = Get-GitBash
if (-not $bash) {
    Write-Output 'FAIL  a Git bash is on this machine: the copy is shell, and this test runs it'
    Write-Output ''
    Write-Output '0 checks, 1 failed'
    exit 1
}

function ToPosix([string]$path) {
    $p = $path.Replace('\', '/')
    if ($p -match '^([A-Za-z]):(.*)$') { return '/' + $Matches[1].ToLower() + $Matches[2] }
    return $p
}

# The function's text as it reaches the host. The tool writes its script through a double-quoted
# here-string, so a bash `$` is stored as a backtick and a `$`, and a bash backtick as two backticks.
# The text is read out of the tool rather than copied here: a copy would go stale and this test would
# then check itself instead of the tool.
function Get-SlotSyncText([string]$tool) {
    $raw = [System.IO.File]::ReadAllText($tool)
    $start = $raw.IndexOf('# >>> slot_tree_sync')
    $end = $raw.IndexOf('# <<< slot_tree_sync')
    if ($start -lt 0 -or $end -le $start) { return $null }
    $body = $raw.Substring($start, $end - $start)
    $one = $body.Replace('``', [string][char]1)
    $one = $one -replace '`\r?\n', [char]10
    $one = [regex]::Replace($one, '`(.)', '$1')
    return $one.Replace([string][char]1, '`')
}

$tool = Join-Path $here 'camel-remote.ps1'
$syncText = Get-SlotSyncText $tool
Check 'the tool carries the copy this test reads (both markers are in place)' ($null -ne $syncText -and $syncText.Contains('slot_tree_sync()')) 'the markers around the function are missing from the tool'

$root = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-slot-sync-' + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
$posix = ToPosix $root

$template = @'
set -u
cd 'PWD'
mkdir -p from/src to/src to/build
printf 'version two\n' > from/src/changed.cpp
printf 'the same\n' > from/src/unchanged.cpp
printf 'version one\n' > to/src/changed.cpp
printf 'the same\n' > to/src/unchanged.cpp
printf 'object\n' > to/build/unit.o
touch -d '2026-12-09 04:00:00' to/src/changed.cpp to/src/unchanged.cpp
touch -d '2026-12-09 05:00:00' to/build/unit.o
printf 'another tree\n' > to/build/.camel-slot-tree
printf 'cache\n' > to/build/CMakeCache.txt
printf 'generated\n' > to/build/build.ninja
slot_tree_sync 'PWD/from' 'PWD/to' 'thistree'
echo "SYNC_EXIT=$?"
if [ 'PWD/to/src/changed.cpp' -nt 'PWD/to/build/unit.o' ]; then echo 'CHANGED_NEWER=yes'; else echo 'CHANGED_NEWER=no'; fi
if [ 'PWD/to/src/unchanged.cpp' -nt 'PWD/to/build/unit.o' ]; then echo 'UNCHANGED_TOUCHED=yes'; else echo 'UNCHANGED_TOUCHED=no'; fi
if [ -e 'PWD/to/build/CMakeCache.txt' ]; then echo 'CACHE=kept'; else echo 'CACHE=removed'; fi
echo "RECORD=$(cat 'PWD/to/build/.camel-slot-tree')"
printf 'cache2\n' > to/build/CMakeCache.txt
slot_tree_sync 'PWD/from' 'PWD/to' 'thistree'
echo "SECOND_EXIT=$?"
if [ -e 'PWD/to/build/CMakeCache.txt' ]; then echo 'SAME_CACHE=kept'; else echo 'SAME_CACHE=removed'; fi
# The control: the same two trees copied with plain tar, which keeps the source's times. The object
# stays newer than the source whose bytes changed, which is the reading the content comparison removes.
mkdir -p old/from/src old/to/src old/to/build
cp from/src/changed.cpp old/from/src/changed.cpp
cp from/src/unchanged.cpp old/from/src/unchanged.cpp
cp to/src/changed.cpp old/to/src/changed.cpp
cp to/src/unchanged.cpp old/to/src/unchanged.cpp
printf 'object\n' > old/to/build/unit.o
touch -d '2026-12-09 04:00:00' old/from/src/changed.cpp old/from/src/unchanged.cpp old/to/src/changed.cpp old/to/src/unchanged.cpp
touch -d '2026-12-09 05:00:00' old/to/build/unit.o
tar -C old/from -cf - . | tar -C old/to -xf -
if [ 'PWD/old/to/src/changed.cpp' -nt 'PWD/old/to/build/unit.o' ]; then echo 'OLD_CHANGED_NEWER=yes'; else echo 'OLD_CHANGED_NEWER=no'; fi
'@

$script = $syncText + "`n" + $template.Replace('PWD', $posix) + "`n"
$sh = Join-Path $root 'sync.sh'
[System.IO.File]::WriteAllText($sh, ($script -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
$output = @(& $bash -lc "cd '$posix' && bash '$posix/sync.sh' 2>&1")
$text = ($output -join "`n")

Check 'the copy runs and answers 0' ($text -match 'SYNC_EXIT=0') $text
Check 'a changed source arrives newer than the object, so ninja compiles it' ($text -match 'CHANGED_NEWER=yes') $text
Check 'an unchanged source keeps its time, so an unchanged tree stays incremental' ($text -match 'UNCHANGED_TOUCHED=no') $text
Check 'a slot configured for another tree has its cache and generator removed' (($text -match 'CACHE=removed') -and ($text -match 'configured for another tree')) $text
Check 'the slot records the tree it holds' ($text -match 'RECORD=thistree') $text
Check 'the same tree synced again keeps the configuration' ($text -match 'SECOND_EXIT=0' -and $text -match 'SAME_CACHE=kept') $text
Check 'the control: a copy that keeps the source time leaves the object newer, the defect this removes' ($text -match 'OLD_CHANGED_NEWER=no') $text

Write-Output ''
Write-Output "$checks checks, $failed failed"
if ($failed -gt 0) { exit 1 }