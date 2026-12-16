# The slots a build or a test run may take, checked against a real `flock`.
#
# `host-slots.sh` is bash and this runs on the workstation, where bash and `flock`
# may or may not be reachable: where they are not, every case is skipped with that
# reason, because a check that passes without the tool says nothing about the slots.

$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot 'host-slots.sh'
$scriptUnix = $script.Replace('\', '/')

$checks = 0
$failed = 0
function Check($name, [bool]$ok, $detail) {
    $script:checks++
    if ($ok) { Write-Host "PASS  $name" } else {
        $script:failed++
        Write-Host "FAIL  $name"
        if ($detail) { Write-Host "      $detail" }
    }
}

# A bash that can read this tree: `bash` on PATH may be WSL's, which answers nothing
# about a D: path. Git's own bash is the one that sees the checkout.
$bashExe = $null
$git = (Get-Command git -ErrorAction SilentlyContinue)
if ($git) {
    $candidate = Join-Path (Split-Path (Split-Path $git.Source -Parent) -Parent) 'bin\bash.exe'
    if (Test-Path $candidate) { $bashExe = $candidate }
}
if (-not $bashExe) {
    $onPath = Get-Command bash -ErrorAction SilentlyContinue
    if ($onPath) { $bashExe = $onPath.Source }
}
if (-not $bashExe) {
    Write-Host "[SKIP] every case: no bash that reads this tree"
    Write-Host "0 checks, 0 failed"
    exit 0
}
$flock = (& $bashExe -c 'command -v flock >/dev/null 2>&1 && echo yes' 2>&1 | Out-String)
if ($flock -notmatch 'yes') {
    Write-Host "[SKIP] the behaviour cases: this bash has no flock ($bashExe)."
    Write-Host "       A Windows bash has none; the slots are exercised on the build host."
}

$syntax = (& $bashExe -n $scriptUnix 2>&1 | Out-String).Trim()
Check 'host-slots.sh parses' ($LASTEXITCODE -eq 0) $syntax

# The fingerprint a slot keeps of the tree its build directory came from. What decides the case: one
# tree packed twice must fingerprint the same whatever its files' times are, a file whose content
# changed must fingerprint differently even when its time is older than the copy it is compared to,
# and the directories the slot owns must not be in it -- a build that grows its own build/ must not
# make the next run think the tree changed.
$fpRoot = (Join-Path ([System.IO.Path]::GetTempPath()) ('camel-fingerprint-' + [guid]::NewGuid().ToString('n').Substring(0, 8))).Replace('\', '/')
New-Item -ItemType Directory -Path "$fpRoot/a/src" -Force | Out-Null
Set-Content -LiteralPath "$fpRoot/a/src/one.cpp" -Value 'int answer() { return 1; }' -Encoding ascii
Set-Content -LiteralPath "$fpRoot/a/src/two.cpp" -Value 'int two() { return 2; }' -Encoding ascii
Copy-Item -LiteralPath "$fpRoot/a" -Destination "$fpRoot/b" -Recurse -Force
Copy-Item -LiteralPath "$fpRoot/a" -Destination "$fpRoot/c" -Recurse -Force
Copy-Item -LiteralPath "$fpRoot/a" -Destination "$fpRoot/d" -Recurse -Force
# b: the same content, touched later.
(Get-Item -LiteralPath "$fpRoot/b/src/one.cpp").LastWriteTime = [datetime]'2026-12-09 00:00:00'
(Get-Item -LiteralPath "$fpRoot/b/src/two.cpp").LastWriteTime = [datetime]'2026-12-09 00:00:00'
# c: one file's content changed, and its time put before the copy it is compared to.
Set-Content -LiteralPath "$fpRoot/c/src/one.cpp" -Value 'int answer() { return 3; }' -Encoding ascii
(Get-Item -LiteralPath "$fpRoot/c/src/one.cpp").LastWriteTime = [datetime]'2001-01-01 00:00:00'
# d: the same content plus a build directory the slot owns.
New-Item -ItemType Directory -Path "$fpRoot/d/build" -Force | Out-Null
Set-Content -LiteralPath "$fpRoot/d/build/CMakeCache.txt" -Value 'the last tree' -Encoding ascii
function Fingerprint([string]$dir) {
    ((& $bashExe -c "bash '$scriptUnix' tree-fingerprint '$fpRoot/$dir' '$fpRoot/$dir.tar' ./build ./out" 2>&1 | Out-String)).Trim()
}
$fpA = Fingerprint 'a'
$fpB = Fingerprint 'b'
$fpC = Fingerprint 'c'
$fpD = Fingerprint 'd'
Remove-Item -LiteralPath $fpRoot -Recurse -Force -ErrorAction SilentlyContinue
Check 'the fingerprint is a sha256 of the packed tree' ($fpA -match '^[0-9a-f]{64}$') $fpA
Check "one tree packed twice fingerprints the same whatever its files' times" ($fpA -eq $fpB) "$fpA / $fpB"
Check 'a changed file fingerprints differently even with an older time' ($fpA -ne $fpC -and $fpC -match '^[0-9a-f]{64}$') "$fpA / $fpC"
Check "the slot's own build directory is not in the fingerprint" ($fpA -eq $fpD) "$fpA / $fpD"

# `status` must find the slot script where an install puts it: both files in the install directory,
# with the record beside them. A checkout's own `camel-run.sh` and `host-slots.sh` are copied into a
# directory of their own and asked there; the record names their bytes, which is what an install's
# record names, so no host and no build are needed to read the line a host would read.
$installDir = (Join-Path ([System.IO.Path]::GetTempPath()) ('camel-install-' + [guid]::NewGuid().ToString('n').Substring(0, 8))).Replace('\', '/')
New-Item -ItemType Directory -Path $installDir -Force | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'host/camel-run.sh') (Join-Path $installDir 'camel-run')
Copy-Item $script (Join-Path $installDir 'host-slots.sh')
$digestRun = (Get-FileHash (Join-Path $installDir 'camel-run') -Algorithm SHA256).Hash.ToLower()
$digestSlots = (Get-FileHash (Join-Path $installDir 'host-slots.sh') -Algorithm SHA256).Hash.ToLower()
Set-Content -LiteralPath (Join-Path $installDir 'camel-run.sha') -Value "0123456789abcdef $digestRun $digestSlots" -Encoding ascii
$statusOut = ((& $bashExe -c "CAMEL_RUN_HOME='$installDir' bash '$installDir/camel-run' status" 2>&1 | Out-String)).Trim()
Remove-Item -LiteralPath $installDir -Recurse -Force -ErrorAction SilentlyContinue
Check "status looks for the slot script where the install puts it" ($statusOut -notmatch 'no host-slots\.sh beside' -and ($statusOut -match 'build:' -or $statusOut -match 'flock is not on this host')) $statusOut
if ($flock -match 'yes') {
    Check 'status prints the holders of the installed slots' ($statusOut -match 'build:') $statusOut
} else {
    Write-Host '[SKIP] the holder line: this bash has no flock; the status line was asked for its path only.'
}
if (-not ($flock -match 'yes')) { Write-Host "$checks checks, $failed failed"; exit ([int]([bool]$failed)) }

$slotDir = (Join-Path ([System.IO.Path]::GetTempPath()) ('camel-slots-' + [guid]::NewGuid().ToString('n').Substring(0, 8))).Replace('\', '/')
New-Item -ItemType Directory -Path $slotDir -Force | Out-Null
$prelude = "export CAMEL_SLOT_DIR='$slotDir'; export CAMEL_SLOT_POLL=1; "

function Bash([string]$code) { ((& $bashExe -c ($prelude + $code) 2>&1 | Out-String)).Trim() }

# A lane takes slot 1; slot 0 is reserved for the merge seat and is not offered.
$take = Bash "bash $scriptUnix take build --print-fd"
Check 'a lane build takes slot 1 and not the reserved 0' ($take -match 'CAMEL_SLOT_INDEX=1') $take
Check 'the take names the descriptor the holder keeps' ($take -match 'CAMEL_SLOT_FD=9') $take

# A killed holder gives its slot back, with no lease and no reaper.
$killCase = "bash $scriptUnix hold build >/dev/null 2>&1 & H=`$!; sleep 0.4; kill -9 `$H; sleep 0.5; bash $scriptUnix take build | sed -n 's/^CAMEL_SLOT_INDEX=//p'"
$after = Bash $killCase
Check 'a slot held by a killed process is free again' ($after -match '(^|\s)1$') $after

# Three slots, four askers: the fourth waits, and is served when one lets go.
$race = "bash $scriptUnix hold build >/dev/null 2>&1 & A=`$!; sleep 0.3; " +
        "bash $scriptUnix hold build >/dev/null 2>&1 & B=`$!; sleep 0.3; " +
        "( bash $scriptUnix take build >/dev/null 2>&1; echo SERVED ) & C=`$!; sleep 1.2; " +
        "if kill -0 `$C 2>/dev/null; then echo THIRD_WAITING; else echo THIRD_NOT_WAITING; fi; " +
        "kill `$A 2>/dev/null; sleep 1.2; " +
        "if kill -0 `$C 2>/dev/null; then echo THIRD_STILL_WAITING; else echo THIRD_SERVED; fi; " +
        "kill `$B `$C 2>/dev/null"
$raceOut = Bash $race
Check 'the fourth asker waits while three hold' ($raceOut -match 'THIRD_WAITING') $raceOut

# The lock on an install: a run that reads an install holds it shared, a build that writes it waits.
# The reader is a process of its own that opens the lock file and asks this tool to lock the descriptor;
# the checks below are about what the kernel does with that lock.
$instDir = "$slotDir/an-install"
$lockPath = Bash "bash $scriptUnix install-lock-path $instDir"
Check "the lock file of an install is named for that install, in the slot directory" ($lockPath -like "$slotDir/install-*an-install.lock") $lockPath
$readerWriter = "mkdir -p $instDir; " +
    "( exec 5>>'$lockPath'; bash $scriptUnix install-lock shared 5 $instDir; touch $slotDir/reader-ready; sleep 30 5>&- ) >/dev/null 2>&1 & R=`$!; " +
    "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -e $slotDir/reader-ready ] && break; sleep 0.2; done; " +
    "timeout 3 bash -c 'exec 5>>$lockPath; exec bash $scriptUnix install-lock shared 5 $instDir'; echo SECOND_READER=`$?; " +
    "timeout 1 bash -c 'exec 5>>$lockPath; exec bash $scriptUnix install-lock exclusive 5 $instDir' 2>&1; echo WRITER_WHILE_READ=`$?; " +
    "kill -9 `$R; sleep 0.3; " +
    "timeout 3 bash -c 'exec 5>>$lockPath; exec bash $scriptUnix install-lock exclusive 5 $instDir'; echo WRITER_AFTER_DEATH=`$?"
$rw = Bash $readerWriter
Check 'a second reader is let in beside a reader' ($rw -match 'SECOND_READER=0') $rw
Check 'a writer waits while a reader holds the install' ($rw -match 'WRITER_WHILE_READ=124') $rw
Check 'a writer names the readings it waits for' ($rw -match 'waiting for 1 reading(s) of ') $rw
Check 'a reader that is killed gives the install back to a writer' ($rw -match 'WRITER_AFTER_DEATH=0') $rw
$selfTest = Bash "bash $scriptUnix self-test"
Check 'the slot script self-test passes, install lock included' ($selfTest -match 'selftest: d+ checks, 0 failed') $selfTest

Remove-Item -LiteralPath $slotDir -Recurse -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))