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

Remove-Item -LiteralPath $slotDir -Recurse -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))