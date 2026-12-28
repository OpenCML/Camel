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

function Get-MarkedText([string]$raw, [string]$open, [string]$close) {
    $start = $raw.IndexOf($open)
    $end = $raw.IndexOf($close)
    if ($start -lt 0 -or $end -le $start) { return $null }
    $body = $raw.Substring($start, $end - $start)
    $one = $body.Replace('``', [string][char]1)
    $one = $one -replace '`\r?\n', [char]10
    $one = [regex]::Replace($one, '`(.)', '$1')
    return $one.Replace([string][char]1, '`')
}

# The tool interpolates its run id into the run.sh here-string; the holder and note tests run the
# extracted functions under a run id chosen per process, so that token becomes the environment.
function Use-TestRunId([string]$text) {
    return $text.Replace('''$($run.runId)''', '"$CAMEL_RUN_ID"')
}

# The run name is a PowerShell variable interpolated into run_note when the tool writes run.sh;
# the extracted bash has the token, so the note scene supplies the name through the environment.
function Use-TestRunName([string]$text) {
    return $text.Replace("'`$name'", '"$name"')
}

function ToWslPosix([string]$path) {
    $p = $path.Replace('\', '/')
    if ($p -match '^([A-Za-z]):(.*)$') { return '/mnt/' + $Matches[1].ToLower() + $Matches[2] }
    return $p
}

# A real `flock` is the point of the holder scene. Git's bash on Windows has none; WSL does on this
# machine, so the same generated scripts are run there when it is available. On a machine with
# neither, the scene is skipped, as the other slot tests skip their behaviour cases.
function Get-FlockRunner {
    $probe = (& $bash -lc 'command -v flock >/dev/null 2>&1 && echo yes' 2>&1 | Out-String)
    if ($probe -match 'yes') { return @{ Exe = $bash; Wsl = $false; Label = 'git bash' } }
    $wsl = Get-Command wsl.exe -ErrorAction SilentlyContinue
    if ($wsl) {
        try {
            $wprobe = (& $wsl.Source -e bash -lc 'command -v flock >/dev/null 2>&1 && echo yes' 2>&1 | Out-String)
            if ($wprobe -match 'yes') { return @{ Exe = $wsl.Source; Wsl = $true; Label = 'WSL bash' } }
        } catch { }
    }
    return $null
}

$tool = Join-Path $here 'camel-remote.ps1'
$toolText = [System.IO.File]::ReadAllText($tool)
$syncText = Get-SlotSyncText $tool
Check 'the tool carries the copy this test reads (both markers are in place)' ($null -ne $syncText -and $syncText.Contains('slot_tree_sync()')) 'the markers around the function are missing from the tool'

$root = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-slot-sync-' + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
$posix = ToPosix $root

$template = @'
set -u
cd 'PWD'
slot_tree_is_mine() { return 0; }
mkdir -p from/src to/src to/build
printf 'version two\n' > from/src/changed.cpp
printf 'the same\n' > from/src/unchanged.cpp
printf 'version one\n' > to/src/changed.cpp
printf 'the same\n' > to/src/unchanged.cpp
printf 'object\n' > to/build/unit.o
printf 'left by another tree\n' > 'to/src/gone with a space.cpp'
mkdir -p to/old/deep; printf 'x\n' > to/old/deep/gone.h
printf '#!/bin/sh\n' > from/src/tool.sh; chmod +x from/src/tool.sh
mkdir -p from/test/results/log/old to/test/results/log/older
printf 'x\n' > from/test/results/log/old/run.stdout; printf 'x\n' > to/test/results/log/older/run.stdout
touch -d '2026-12-09 04:00:00' to/src/changed.cpp to/src/unchanged.cpp
touch -d '2026-12-09 05:00:00' to/build/unit.o
printf 'another tree\n' > to/build/.camel-slot-tree
printf 'cache\n' > to/build/CMakeCache.txt
printf 'generated\n' > to/build/build.ninja
slot_tree_sync 'PWD/from' 'PWD/to' 'thistree'
echo "SYNC_EXIT=$?"
if [ -e 'PWD/to/src/gone with a space.cpp' ] || [ -e 'PWD/to/old' ]; then echo 'GONE=left'; else echo 'GONE=removed'; fi
if [ -e 'PWD/to/test/results' ]; then echo 'RESULTS=some'; else echo 'RESULTS=none'; fi
if [ -e 'PWD/to/build/unit.o' ]; then echo 'OBJECT=kept'; else echo 'OBJECT=removed'; fi
if [ -x 'PWD/to/src/tool.sh' ]; then echo 'TOOL=runs'; else echo 'TOOL=does not run'; fi
if ls -d 'PWD'/to.come-in* >/dev/null 2>&1; then echo 'LISTS=left'; else echo 'LISTS=gone'; fi
if [ 'PWD/to/src/changed.cpp' -nt 'PWD/to/build/unit.o' ]; then echo 'CHANGED_NEWER=yes'; else echo 'CHANGED_NEWER=no'; fi
if [ 'PWD/to/src/unchanged.cpp' -nt 'PWD/to/build/unit.o' ]; then echo 'UNCHANGED_TOUCHED=yes'; else echo 'UNCHANGED_TOUCHED=no'; fi
if [ -e 'PWD/to/build/CMakeCache.txt' ]; then echo 'CACHE=kept'; else echo 'CACHE=removed'; fi
echo "RECORD=$(cat 'PWD/to/build/.camel-slot-tree')"
printf 'cache2\n' > to/build/CMakeCache.txt
slot_tree_sync 'PWD/from' 'PWD/to' 'thistree'
echo "SECOND_EXIT=$?"
# What an ended run can leave: a directory without the write permission, in the copy's own place.
mkdir -p to.come-in/deep/readonly
printf 'left\n' > to.come-in/deep/readonly/file
chmod a-w to.come-in/deep/readonly
slot_tree_sync 'PWD/from' 'PWD/to' 'thistree'
echo "READONLY_EXIT=$?"
if [ -e to.come-in ] || [ -e to/deep ]; then echo 'READONLY=left'; else echo 'READONLY=gone'; fi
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
# A run that does not hold the slot (or whose holder record names another run) must not write the tree.
mkdir -p guarded/src guarded/build
printf 'keep\n' > guarded/src/keep.cpp
printf 'guarded\n' > guarded/untouched
(
  slot_tree_is_mine() { return 1; }
  slot_tree_sync 'PWD/from' 'PWD/guarded' 'thistree'
  echo "GUARD_EXIT=$?"
)
if [ -e 'PWD/guarded/src/keep.cpp' ] && [ "$(cat 'PWD/guarded/untouched')" = 'guarded' ] && [ ! -e 'PWD/guarded/build/.camel-slot-tree' ] && [ ! -e 'PWD/guarded.come-in' ]; then echo 'GUARD_TREE_UNTOUCHED=yes'; else echo 'GUARD_TREE_UNTOUCHED=no'; fi
'@

$script = $syncText + "`n" + $template.Replace('PWD', $posix) + "`n"
$sh = Join-Path $root 'sync.sh'
[System.IO.File]::WriteAllText($sh, ($script -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
$output = @(& $bash -lc "cd '$posix' && bash '$posix/sync.sh' 2>&1")
$text = ($output -join "`n")

Check 'the copy runs and answers 0' ($text -match 'SYNC_EXIT=0') $text
Check 'a changed source arrives newer than the object, so ninja compiles it' ($text -match 'CHANGED_NEWER=yes') $text
Check 'an unchanged source keeps its time, so an unchanged tree stays incremental' ($text -match 'UNCHANGED_TOUCHED=no') $text
Check 'a file only the slot had is removed, and the directory it was alone in' ($text -match 'GONE=removed') $text
Check 'what earlier runs wrote is neither copied nor left in the slot' ($text -match 'RESULTS=none') $text
Check 'the objects of the slot stay' ($text -match 'OBJECT=kept') $text
Check 'a file that can be run arrives so' ($text -match 'TOOL=runs') $text
Check 'nothing of the comparison is left beside the slot' ($text -match 'LISTS=gone') $text
Check 'the sync says how many files differ' ($text -match 'slot tree: 2 of 3 file') $text
Check 'the slot tree is not emptied before the sync, which would give every source a new time' (-not ($toolText -match '-maxdepth 1 ! -name build ! -name out -exec rm -rf')) 'the emptying is back'
Check 'only the run whose result is published clears build/' ($toolText -match 'slotFromNothing = if \(\$Kind -eq ''promote''\)') 'the rule is not in the tool'
Check 'a slot configured for another tree has its cache and generator removed' (($text -match 'CACHE=removed') -and ($text -match 'configured for another tree')) $text
Check 'the slot records the tree it holds' ($text -match 'RECORD=thistree') $text
Check 'the same tree synced again keeps the configuration' ($text -match 'SECOND_EXIT=0' -and $text -match 'SAME_CACHE=kept') $text
Check 'a directory left without its write permission does not stop the next run' ($text -match 'READONLY_EXIT=0' -and $text -match 'READONLY=gone') $text
Check 'the lock probe leaves the standard error of the run open' (-not ($toolText -match 'exec 8<"`\$slot_lock_file" 2>')) 'a redirection on exec lasts for the whole run'
Check 'the control: a copy that keeps the source time leaves the object newer, the defect this removes' ($text -match 'OLD_CHANGED_NEWER=no') $text
Check 'a run that does not own the slot is refused before the tree is touched' (($text -match 'GUARD_EXIT=2') -and ($text -match 'GUARD_TREE_UNTOUCHED=yes')) $text

# --- the holder record, the real flock, and the run notes ------------------------------------
# A holds build-1. A lane run may take build 1, 2 or 3, so C holds 2 and 3 while B asks for a build
# slot: B must wait, and A's tree must stay A's while it does. A's holding process is then killed
# without any release; B must get build-1 and still name A as the previous holder, with A's pid gone.
$holderText = Get-MarkedText $toolText '# >>> slot_holder' '# <<< slot_holder'
$runNotesText = Get-MarkedText $toolText '# >>> run_notes' '# <<< run_notes'
$cleanupText = Get-MarkedText $toolText '# >>> ended_run_cleanup' '# <<< ended_run_cleanup'
$holderText = Use-TestRunId $holderText
$runNotesText = Use-TestRunId $runNotesText
$runNotesText = Use-TestRunName $runNotesText
Check 'the tool carries the holder record block' ($null -ne $holderText -and $holderText.Contains('slot_holder_write()')) 'the slot_holder markers are missing'
Check 'the tool carries the run-note block' ($null -ne $runNotesText -and $runNotesText.Contains('run_note()') -and $runNotesText.Contains('others_now()')) 'the run_notes markers are missing'
Check 'the holder record writes the run id and the pid and the release clears it' `
    ($holderText -match "printf 'host=%s pid=%s since=%s run=%s" -and $holderText -match 'rm -f "\$slot_holder_file"' -and $holderText -match 'close_slot_fd "\$1"') $holderText
Check 'the slot-tree guard checks the lock and the record' `
    ($holderText -match 'slot_tree_is_mine\(\)' -and $holderText -match 'flock -n 8' -and $holderText -match '_slot_run" = ') $holderText
Check 'the run-note list skips a note whose holder pid is gone' `
    ($runNotesText -match 'kill -0 ' -and $runNotesText -match 'NF >= 5') $runNotesText
Check 'the watchdog cleanup clears the run note and the matching slot holder record' `
    ($null -ne $cleanupText -and $cleanupText -match 'rm -f "/tmp/camel-host-runs/' -and
     $cleanupText -match 'rm -f "\$_holder"' -and $cleanupText -match 'last-holder') $cleanupText

$flockRunner = Get-FlockRunner
if (-not $flockRunner) {
    Write-Output '[SKIP] the holder, concurrency and run-note behaviour: this bash has no flock (Git bash on Windows has none) and WSL is not available.'
} else {
    $hroot = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-slot-holder-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $hroot -Force | Out-Null
    $hposix = if ($flockRunner.Wsl) { ToWslPosix $hroot } else { ToPosix $hroot }
    try {
        $holderLib = "set -u`n" + $holderText + @'
slot_priority_mark() { :; }
slot_priority_clear() { :; }
slot_may_take() { return 0; }
slot_say_priority() { :; }
wait_notice_begin() { :; }
wait_notice_end() { :; }
wait_notice_stop() { :; }
sleep() { command sleep 0.2; }
'@
        $holderA = @'
set -u
export CAMEL_SLOT_DIR='PWD/slots'
export CAMEL_RUN_ID='holder-A'
. 'PWD/holder-lib.sh'
mkdir -p "$CAMEL_SLOT_DIR/tree"
printf 'A tree\n' > "$CAMEL_SLOT_DIR/tree/keep"
take_slot build 7
echo "$?" > "$CAMEL_SLOT_DIR/a.take"
if slot_tree_is_mine; then echo yes > "$CAMEL_SLOT_DIR/a.mine"; else echo no > "$CAMEL_SLOT_DIR/a.mine"; fi
cat "$CAMEL_SLOT_DIR/build-1.holder" > "$CAMEL_SLOT_DIR/a.holder" 2>/dev/null || true
touch "$CAMEL_SLOT_DIR/a.ready"
while :; do command sleep 1; done
'@
        $holderB = @'
set -u
export CAMEL_SLOT_DIR='PWD/slots'
export CAMEL_RUN_ID='holder-B'
. 'PWD/holder-lib.sh'
touch "$CAMEL_SLOT_DIR/b.started"
take_slot build 7
echo "$?" > "$CAMEL_SLOT_DIR/b.take"
echo "${CAMEL_SLOT_BUILD_INDEX:-}" > "$CAMEL_SLOT_DIR/b.index"
cat "$CAMEL_SLOT_DIR/build-1.holder" > "$CAMEL_SLOT_DIR/b.holder" 2>/dev/null || true
printf '%s\n' "$slot_previous_holder" > "$CAMEL_SLOT_DIR/b.prev"
if slot_tree_is_mine; then echo yes > "$CAMEL_SLOT_DIR/b.mine"; else echo no > "$CAMEL_SLOT_DIR/b.mine"; fi
printf 'B tree\n' > "$CAMEL_SLOT_DIR/tree/keep"
touch "$CAMEL_SLOT_DIR/b.took"
while [ ! -e "$CAMEL_SLOT_DIR/b.release" ]; do command sleep 0.1; done
release_slot 7
echo "$?" > "$CAMEL_SLOT_DIR/b.release_rc"
touch "$CAMEL_SLOT_DIR/b.released"
'@
        $holderC = @'
set -u
export CAMEL_SLOT_DIR='PWD/slots'
exec 9>"$CAMEL_SLOT_DIR/build-2.lock"
flock -n 9 || exit 1
exec 8>"$CAMEL_SLOT_DIR/build-3.lock"
flock -n 8 || exit 1
touch "$CAMEL_SLOT_DIR/c.ready"
while :; do command sleep 1; done
'@
        $holderDriver = @'
set -u
cd 'PWD'
rm -rf slots notes
mkdir -p slots notes
export CAMEL_SLOT_DIR='PWD/slots'
bash 'PWD/holder-a.sh' > 'PWD/a.out' 2>&1 &
A=$!
i=0
while [ ! -e "$CAMEL_SLOT_DIR/a.ready" ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
echo "A_READY=$([ -e "$CAMEL_SLOT_DIR/a.ready" ] && echo yes || echo no)"
echo "A_TAKE=$(cat "$CAMEL_SLOT_DIR/a.take" 2>/dev/null)"
echo "A_MINE=$(cat "$CAMEL_SLOT_DIR/a.mine" 2>/dev/null)"
echo "A_HOLDER=$(cat "$CAMEL_SLOT_DIR/a.holder" 2>/dev/null)"
echo "A_TREE_BEFORE=$(cat "$CAMEL_SLOT_DIR/tree/keep" 2>/dev/null)"
bash 'PWD/holder-c.sh' > 'PWD/c.out' 2>&1 &
C=$!
i=0
while [ ! -e "$CAMEL_SLOT_DIR/c.ready" ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
echo "C_READY=$([ -e "$CAMEL_SLOT_DIR/c.ready" ] && echo yes || echo no)"
bash 'PWD/holder-b.sh' > 'PWD/b.out' 2>&1 &
B=$!
i=0
while [ ! -e "$CAMEL_SLOT_DIR/b.started" ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
command sleep 1
echo "B_STARTED=$([ -e "$CAMEL_SLOT_DIR/b.started" ] && echo yes || echo no)"
echo "B_WHILE_A=$([ -e "$CAMEL_SLOT_DIR/b.took" ] && echo took || echo waiting)"
echo "A_TREE_WHILE_B_WAITS=$(cat "$CAMEL_SLOT_DIR/tree/keep" 2>/dev/null)"
echo "A_HOLDER_WHILE_B_WAITS=$(cat "$CAMEL_SLOT_DIR/build-1.holder" 2>/dev/null)"
kill -9 "$A" 2>/dev/null
wait "$A" 2>/dev/null
i=0
while [ ! -e "$CAMEL_SLOT_DIR/b.took" ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
echo "B_AFTER_A_DEAD=$([ -e "$CAMEL_SLOT_DIR/b.took" ] && echo took || echo waiting)"
echo "B_TAKE=$(cat "$CAMEL_SLOT_DIR/b.take" 2>/dev/null)"
echo "B_INDEX=$(cat "$CAMEL_SLOT_DIR/b.index" 2>/dev/null)"
echo "B_MINE=$(cat "$CAMEL_SLOT_DIR/b.mine" 2>/dev/null)"
echo "B_HOLDER=$(cat "$CAMEL_SLOT_DIR/b.holder" 2>/dev/null)"
echo "B_PREV=$(cat "$CAMEL_SLOT_DIR/b.prev" 2>/dev/null)"
if kill -0 "$A" 2>/dev/null; then echo 'A_ALIVE=yes'; else echo 'A_ALIVE=no'; fi
touch "$CAMEL_SLOT_DIR/b.release"
i=0
while [ ! -e "$CAMEL_SLOT_DIR/b.released" ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
echo "B_RELEASE=$(cat "$CAMEL_SLOT_DIR/b.release_rc" 2>/dev/null)"
echo "B_ACTIVE_AFTER_RELEASE=$(cat "$CAMEL_SLOT_DIR/build-1.holder" 2>/dev/null)"
echo "B_LAST=$(cat "$CAMEL_SLOT_DIR/build-1.last-holder" 2>/dev/null)"
wait "$B" 2>/dev/null
kill -9 "$C" 2>/dev/null
wait "$C" 2>/dev/null
'@
        $noteLib = "set -u`n" + $runNotesText
        $noteA = @'
set -u
export CAMEL_RUN_ID='note-A'
RUN_NOTE_DIR='PWD/notes'
name='note-lane'
. 'PWD/notes-lib.sh'
run_note starting
echo "$$" > "$RUN_NOTE_DIR/a.pid"
touch "$RUN_NOTE_DIR/a.ready"
while :; do command sleep 1; done
'@
        $noteB = @'
set -u
export CAMEL_RUN_ID='note-B'
RUN_NOTE_DIR='PWD/notes'
name='note-lane'
. 'PWD/notes-lib.sh'
printf 'OTHERS_ALIVE=%s\n' "$(others_now)"
'@
        $noteDriver = @'
set -u
cd 'PWD'
rm -rf notes
mkdir -p notes
bash 'PWD/note-a.sh' > 'PWD/note-a.out' 2>&1 &
NA=$!
i=0
while [ ! -e notes/a.ready ] && [ "$i" -lt 100 ]; do command sleep 0.1; i=$((i + 1)); done
echo "NOTE_A_READY=$([ -e notes/a.ready ] && echo yes || echo no)"
echo "NOTE_FIELDS=$(awk -F '\t' 'NR == 1 { print NF }' notes/note-A 2>/dev/null)"
echo "NOTE_ROW=$(cat notes/note-A 2>/dev/null)"
echo "NOTE_PID=$(cat notes/a.pid 2>/dev/null)"
echo "NOTE_ALIVE_OTHER=$(bash 'PWD/note-b.sh' 2>&1)"
kill -9 "$NA" 2>/dev/null
wait "$NA" 2>/dev/null
command sleep 0.2
echo "NOTE_LEFT_AFTER_KILL=$([ -e notes/note-A ] && echo yes || echo no)"
echo "NOTE_DEAD_OTHER=$(bash 'PWD/note-b.sh' 2>&1)"
'@
        $cleanupRun = 'cleanup-run-' + [guid]::NewGuid().ToString('N').Substring(0, 8)
        $cleanupOther = 'other-run-' + [guid]::NewGuid().ToString('N').Substring(0, 8)
        $cleanupScript = @'
set -u
cd 'PWD'
export HOME='PWD/home'
export CAMEL_SLOT_DIR='PWD/slots'
log='PWD/cleanup.log'
run=12345
orphan_run_id='RUNX'
mkdir -p "$HOME" "$CAMEL_SLOT_DIR" /tmp/camel-host-runs
note="/tmp/camel-host-runs/$orphan_run_id"
printf 'note\n' > "$note"
printf 'other\n' > /tmp/camel-host-runs/OTHERX
printf 'host=t pid=%s since=s run=%s\n' "$run" "$orphan_run_id" > "$CAMEL_SLOT_DIR/build-1.holder"
printf 'host=t pid=54321 since=s run=OTHERX\n' > "$CAMEL_SLOT_DIR/build-2.holder"
printf 'host=t pid=777 since=s run=old-run\n' > "$CAMEL_SLOT_DIR/build-3.last-holder"
CLEANUP_BODY
echo "CLEANUP_NOTE_REMOVED=$([ -e "$note" ] && echo no || echo yes)"
echo "CLEANUP_OTHER_NOTE_KEPT=$([ -e /tmp/camel-host-runs/OTHERX ] && echo yes || echo no)"
echo "CLEANUP_MATCHING_ACTIVE=$([ -e "$CAMEL_SLOT_DIR/build-1.holder" ] && echo kept || echo removed)"
echo "CLEANUP_MATCHING_LAST=$(cat "$CAMEL_SLOT_DIR/build-1.last-holder" 2>/dev/null)"
echo "CLEANUP_OTHER_ACTIVE=$(cat "$CAMEL_SLOT_DIR/build-2.holder" 2>/dev/null)"
echo "CLEANUP_OLD_LAST=$(cat "$CAMEL_SLOT_DIR/build-3.last-holder" 2>/dev/null)"
rm -f /tmp/camel-host-runs/OTHERX
'@
        $cleanupScript = $cleanupScript.Replace('PWD', $hposix).Replace('CLEANUP_BODY', $cleanupText).Replace('RUNX', $cleanupRun).Replace('OTHERX', $cleanupOther)
        foreach ($pair in @(
                @('holder-lib.sh', $holderLib), @('holder-a.sh', $holderA), @('holder-b.sh', $holderB), @('holder-c.sh', $holderC), @('holder-driver.sh', $holderDriver),
                @('notes-lib.sh', $noteLib), @('note-a.sh', $noteA), @('note-b.sh', $noteB), @('note-driver.sh', $noteDriver), @('cleanup.sh', $cleanupScript))) {
            $p = Join-Path $hroot $pair[0]
            $body = $pair[1].Replace('PWD', $hposix)
            [System.IO.File]::WriteAllText($p, ($body -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        }
        function Invoke-FlockBash([string]$script) {
            if ($flockRunner.Wsl) {
                return @(& $flockRunner.Exe -e bash -lc "cd '$hposix' && bash '$hposix/$script' 2>&1")
            }
            return @(& $flockRunner.Exe -lc "cd '$hposix' && bash '$hposix/$script' 2>&1")
        }

        $holderOut = (Invoke-FlockBash 'holder-driver.sh') -join "`n"
        Check 'A takes the isolated slot and its holder record names A' `
            (($holderOut -match '(?m)^A_READY=yes$') -and ($holderOut -match '(?m)^A_TAKE=0$') -and
             ($holderOut -match '(?m)^A_MINE=yes$') -and ($holderOut -match '(?m)^A_HOLDER=host=.* pid=[0-9]+ .*run=holder-A')) $holderOut
        Check 'B waits while both lane build slots are held, A owning build-1' `
            (($holderOut -match '(?m)^C_READY=yes$') -and ($holderOut -match '(?m)^B_STARTED=yes$') -and
             ($holderOut -match '(?m)^B_WHILE_A=waiting$')) $holderOut
        Check "A's tree is untouched while B waits, and A's record is still on the slot" `
            (($holderOut -match '(?m)^A_TREE_WHILE_B_WAITS=A tree$') -and
             ($holderOut -match '(?m)^A_HOLDER_WHILE_B_WAITS=host=.* pid=[0-9]+ .*run=holder-A')) $holderOut
        $aPid = if ($holderOut -match '(?m)^A_HOLDER=host=.* pid=([0-9]+) .*run=holder-A') { $Matches[1] } else { '' }
        Check "after A's holding process is killed, B takes the slot and names A's ended run as the previous holder" `
            (($aPid -ne '') -and ($holderOut -match '(?m)^B_AFTER_A_DEAD=took$') -and
             ($holderOut -match '(?m)^B_TAKE=0$') -and ($holderOut -match '(?m)^B_INDEX=1$') -and ($holderOut -match '(?m)^B_MINE=yes$') -and
             ($holderOut -match '(?m)^B_HOLDER=host=.* pid=[0-9]+ .*run=holder-B') -and
             ($holderOut -match "(?m)^B_PREV=host=.* pid=$aPid .*run=holder-A") -and
             ($holderOut -match '(?m)^A_ALIVE=no$')) $holderOut
        Check 'release_slot reads and clears the active record and keeps that holder as the last one' `
            (($holderOut -match '(?m)^B_RELEASE=0$') -and
             ($holderOut -match '(?m)^B_ACTIVE_AFTER_RELEASE=[ \t]*$') -and
             ($holderOut -match '(?m)^B_LAST=host=.* pid=[0-9]+ .*run=holder-B')) $holderOut

        $noteOut = (Invoke-FlockBash 'note-driver.sh') -join "`n"
        Check 'a run note carries the run id, its name, its state, its time and its pid' `
            (($noteOut -match '(?m)^NOTE_A_READY=yes$') -and ($noteOut -match '(?m)^NOTE_FIELDS=5$') -and
             ($noteOut -match '(?m)^NOTE_ROW=note-A\tnote-lane\tstarting\t[0-9]+\t[0-9]+$') -and
             ($noteOut -match '(?m)^NOTE_PID=[0-9]+$')) $noteOut
        Check 'the other-run list names A while A is alive' `
            ($noteOut -match '(?m)^NOTE_ALIVE_OTHER=OTHERS_ALIVE=note-A:starting[ \t]*$') $noteOut
        Check "after A's pid is dead, B does not name A as running even with A's note still on disk" `
            (($noteOut -match '(?m)^NOTE_LEFT_AFTER_KILL=yes$') -and
             ($noteOut -match '(?m)^NOTE_DEAD_OTHER=OTHERS_ALIVE=[ \t]*$')) $noteOut

        $cleanupOut = (Invoke-FlockBash 'cleanup.sh') -join "`n"
        Check 'the watchdog cleanup removes only the ended run note and moves its holder record to the last holder' `
            (($cleanupOut -match '(?m)^CLEANUP_NOTE_REMOVED=yes$') -and
             ($cleanupOut -match '(?m)^CLEANUP_OTHER_NOTE_KEPT=yes$') -and
             ($cleanupOut -match '(?m)^CLEANUP_MATCHING_ACTIVE=removed$') -and
             ($cleanupOut -match '(?m)^CLEANUP_MATCHING_LAST=host=t pid=12345 since=s run=cleanup-run-') -and
             ($cleanupOut -match '(?m)^CLEANUP_OTHER_ACTIVE=host=t pid=54321 since=s run=other-run-') -and
             ($cleanupOut -match '(?m)^CLEANUP_OLD_LAST=host=t pid=777 since=s run=old-run$')) $cleanupOut
    } finally {
        Remove-Item -LiteralPath $hroot -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Output ''
Write-Output "$checks checks, $failed failed"
if ($failed -gt 0) { exit 1 }