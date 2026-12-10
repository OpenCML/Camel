# The push gate: three permits for the one step of a run that talks to the build host, run rather than
# read.
#
# Every lane's run pushes its scratch ref from its own workstation at the same moment, and a dozen of
# them starting together put a dozen pushes and their hooks on one repository: the host spends its
# minutes accepting trees instead of building them. `camel-push-gate.ps1` puts a machine-wide gate of
# three permits in front of that step. This file pins the two properties the gate is for:
#
#   * six contenders at once: never more than three inside, and all six inside eventually -- a gate
#     that starves a lane is the same defect as no gate, with a longer wait;
#   * a lone run does not pay for the gate: the first permit is taken without waiting, so a workstation
#     with nothing else running reads exactly as it did before.
#
# Nothing here touches a host, a checkout or a build: the "push" is a sleep, and the permits are the
# same named mutexes the tool takes. The children are real pwsh processes, because a mutex is
# machine-wide and one process cannot measure the gate it holds itself.
#
#   pwsh -NoProfile -File internal/tools/camel-push-gate.test.ps1

[CmdletBinding()]
param(
    # Keep the scratch directory (the workers and their records) for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-push-gate.ps1')

$script:checked = 0
$script:failed = 0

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

function Info {
    param([string]$Text)
    Write-Host "  INFO  $Text"
}

$scratch = Join-Path ([IO.Path]::GetTempPath()) ("camel-push-gate-{0}-{1}" -f $PID, [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null

try {
    # --- a lone run ----------------------------------------------------------
    $elapsed = [Diagnostics.Stopwatch]::StartNew()
    $gate = Enter-CamelPushGate
    $elapsed.Stop()
    Check 'a lone run takes a permit without waiting' ($elapsed.ElapsedMilliseconds -lt 500) "elapsed $($elapsed.ElapsedMilliseconds) ms"
    Check 'a lone run is given the first permit' ($gate.Index -eq 0) "permit $($gate.Index)"
    Exit-CamelPushGate $gate
    Info "lone run: permit $($gate.Index) in $($elapsed.ElapsedMilliseconds) ms"

    # --- six contenders ------------------------------------------------------
    # Every worker waits for the same file, so the six do not race the process start-up: the moment
    # they all read it is the moment the contention begins.
    $goFile = Join-Path $scratch 'go'
    $worker = Join-Path $scratch 'worker.ps1'
    $workerBody = @'
param($GatePath, $OutFile, $Index, $HoldMs, $GoFile)
$ErrorActionPreference = 'Stop'
. $GatePath
while (-not (Test-Path -LiteralPath $GoFile)) { Start-Sleep -Milliseconds 10 }
$gate = Enter-CamelPushGate
$in = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
[IO.File]::AppendAllText($OutFile, "in $Index $($gate.Index) $in`n")
Start-Sleep -Milliseconds $HoldMs
$out = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
[IO.File]::AppendAllText($OutFile, "out $Index $out`n")
Exit-CamelPushGate $gate
'@
    Set-Content -LiteralPath $worker -Value $workerBody -Encoding UTF8

    $contenders = 6
    $holdMs = 1200
    $processes = @()
    $logs = @()
    for ($i = 0; $i -lt $contenders; $i++) {
        $outFile = Join-Path $scratch ("worker-{0}.log" -f $i)
        $stdout = Join-Path $scratch ("worker-{0}.stdout" -f $i)
        $stderr = Join-Path $scratch ("worker-{0}.stderr" -f $i)
        $logs += $outFile
        $processes += Start-Process -FilePath (Get-Process -Id $PID).Path -NoNewWindow -PassThru `
            -RedirectStandardOutput $stdout -RedirectStandardError $stderr `
            -ArgumentList @('-NoProfile', '-File', "`"$worker`"", '-GatePath', "`"$(Join-Path $PSScriptRoot 'camel-push-gate.ps1')`"",
                '-OutFile', "`"$outFile`"", '-Index', "$i", '-HoldMs', "$holdMs", '-GoFile', "`"$goFile`"")
    }
    Start-Sleep -Seconds 3
    Set-Content -LiteralPath $goFile -Value 'go' -Encoding UTF8
    foreach ($process in $processes) { $null = $process.WaitForExit(60000) }

    $events = @()
    $acquired = 0
    $permits = @()
    foreach ($log in $logs) {
        foreach ($line in @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue)) {
            $words = "$line".Trim() -split '\s+'
            if ($words[0] -eq 'in' -and $words.Count -ge 4) {
                $acquired++
                $permits += [int]$words[2]
                $events += [pscustomobject]@{ At = [long]$words[3]; Delta = 1 }
            } elseif ($words[0] -eq 'out' -and $words.Count -ge 3) {
                $events += [pscustomobject]@{ At = [long]$words[2]; Delta = -1 }
            }
        }
    }
    # A departure at the same millisecond as an arrival is counted first: the reading then never
    # claims more inside than the permits it saw.
    $sorted = $events | Sort-Object -Property @{ Expression = 'At'; Ascending = $true }, @{ Expression = 'Delta'; Ascending = $true }
    $inside = 0
    $maxInside = 0
    foreach ($event in $sorted) {
        $inside += $event.Delta
        if ($inside -gt $maxInside) { $maxInside = $inside }
    }

    Check "all $contenders contenders got in" ($acquired -eq $contenders) "acquired $acquired"
    Check 'never more than three were inside at once' ($maxInside -le 3) "max inside $maxInside"
    Check 'the gate lets more than one in' ($maxInside -ge 2) "max inside $maxInside"
    $distinct = @($permits | Sort-Object -Unique)
    Check 'the contenders were spread over the permits' ($distinct.Count -ge 2) "permits $($distinct -join ',')"
    Info "contenders: $contenders, acquired $acquired, max inside $maxInside (limit 3), permits $($distinct -join ',')"

    $waited = 0
    for ($i = 0; $i -lt $contenders; $i++) {
        $stdout = Join-Path $scratch ("worker-{0}.stdout" -f $i)
        if (@(Get-Content -LiteralPath $stdout -ErrorAction SilentlyContinue | Where-Object { $_ -match 'push gate: waiting' }).Count -gt 0) { $waited++ }
    }
    Info "workers that announced a wait: $waited of $contenders"
    Check 'a contender that waits announces it once' ($waited -ge 1) "announced $waited of $contenders"

    # --- a holder that dies while others wait -------------------------------------------
    # One permit under a private name. A child takes it and exits five seconds later without giving it
    # back, while this process is already waiting for it. The wait then ends with the permit abandoned:
    # the waiter owns it, and the gate hands it over instead of failing the run.
    $prefix = "camel-push-gate-test-$PID"
    $exe = (Get-Process -Id $PID).Path
    $holdScript = "`$m = New-Object System.Threading.Mutex(`$false, '$prefix-0'); [void]`$m.WaitOne(); Start-Sleep -Seconds 5; exit 0"
    $holder = Start-Process -FilePath $exe -NoNewWindow -PassThru -ArgumentList @('-NoProfile', '-Command', $holdScript)
    Start-Sleep -Seconds 3
    $abandonedGate = $null
    $abandonedError = ''
    try { $abandonedGate = Enter-CamelPushGate -Permits 1 -Prefix $prefix } catch { $abandonedError = "$_" }
    $null = $holder.WaitForExit(10000)
    Check 'a permit whose holder died while others waited is handed to a waiter' (($null -ne $abandonedGate) -and ($abandonedGate.Index -eq 0)) "error: $abandonedError"
    Exit-CamelPushGate $abandonedGate
    $askScript = "`$m = New-Object System.Threading.Mutex(`$false, '$prefix-0'); try { if (`$m.WaitOne(0)) { `$m.ReleaseMutex(); exit 0 } else { exit 3 } } catch [System.Threading.AbandonedMutexException] { exit 4 }"
    $asker = Start-Process -FilePath $exe -NoNewWindow -PassThru -Wait -ArgumentList @('-NoProfile', '-Command', $askScript)
    Check 'the permit is free again after the waiter released it' ($asker.ExitCode -eq 0) "the next process asking got exit $($asker.ExitCode) (3: still held, 4: abandoned)"

    # --- the one-permit gate on the staging's shared integration ref ------------------------
    # Two seats on one workstation update the same ref on the staging repository. The three-permit
    # gate lets both in, so the update has its own gate of one permit: two real processes enter it at
    # the same moment and the records must show that never both were inside.
    $refPrefix = "camel-staging-integration-ref-test-$PID"
    $refWorker = Join-Path $scratch 'ref-worker.ps1'
    $refBody = @'
param($GatePath, $OutFile, $Index, $HoldMs, $GoFile, $Prefix)
$ErrorActionPreference = 'Stop'
. $GatePath
while (-not (Test-Path -LiteralPath $GoFile)) { Start-Sleep -Milliseconds 10 }
$gate = Enter-CamelPushGate -Permits 1 -Prefix $Prefix
$in = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
[IO.File]::AppendAllText($OutFile, "in $Index $in`n")
Start-Sleep -Milliseconds $HoldMs
$out = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
[IO.File]::AppendAllText($OutFile, "out $Index $out`n")
Exit-CamelPushGate $gate
'@
    Set-Content -LiteralPath $refWorker -Value $refBody -Encoding UTF8
    $refGo = Join-Path $scratch 'ref-go'
    $refProcesses = @()
    $refLogs = @()
    for ($i = 0; $i -lt 2; $i++) {
        $refLog = Join-Path $scratch ("ref-worker-{0}.log" -f $i)
        $refLogs += $refLog
        $refProcesses += Start-Process -FilePath $exe -NoNewWindow -PassThru `
            -RedirectStandardOutput (Join-Path $scratch ("ref-worker-{0}.stdout" -f $i)) -RedirectStandardError (Join-Path $scratch ("ref-worker-{0}.stderr" -f $i)) `
            -ArgumentList @('-NoProfile', '-File', "`"$refWorker`"", '-GatePath', "`"$(Join-Path $PSScriptRoot 'camel-push-gate.ps1')`"",
                '-OutFile', "`"$refLog`"", '-Index', "$i", '-HoldMs', '1500', '-GoFile', "`"$refGo`"", '-Prefix', $refPrefix)
    }
    Start-Sleep -Seconds 3
    Set-Content -LiteralPath $refGo -Value 'go' -Encoding UTF8
    foreach ($process in $refProcesses) { $null = $process.WaitForExit(60000) }
    $refEvents = @()
    $refIn = 0
    foreach ($log in $refLogs) {
        foreach ($line in @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue)) {
            $words = "$line".Trim() -split '\s+'
            if ($words[0] -eq 'in' -and $words.Count -ge 3) { $refIn++; $refEvents += [pscustomobject]@{ At = [long]$words[2]; Delta = 1 } }
            elseif ($words[0] -eq 'out' -and $words.Count -ge 3) { $refEvents += [pscustomobject]@{ At = [long]$words[2]; Delta = -1 } }
        }
    }
    $refInside = 0
    $refMax = 0
    foreach ($event in ($refEvents | Sort-Object -Property @{ Expression = 'At'; Ascending = $true }, @{ Expression = 'Delta'; Ascending = $true })) {
        $refInside += $event.Delta
        if ($refInside -gt $refMax) { $refMax = $refInside }
    }
    Check 'both processes got through the one-permit gate' ($refIn -eq 2) "entered $refIn"
    Check 'never more than one was inside the one-permit gate' ($refMax -eq 1) "max inside $refMax"

    # --- the sync uses that gate and retries a refused update once --------------------------
    $remoteText = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
    $syncStart = $remoteText.IndexOf('function Sync-StagingIntegration')
    $syncEnd = $remoteText.IndexOf('function Get-PushHooksProblem')
    $syncText = if ($syncStart -ge 0 -and $syncEnd -gt $syncStart) { $remoteText.Substring($syncStart, $syncEnd - $syncStart) } else { '' }
    Check 'the staging sync updates the shared ref under the one-permit gate' (($syncText -match 'Enter-CamelPushGate -Permits 1 -Prefix \$script:CamelStagingRefGatePrefix') -and ($syncText -match 'Exit-CamelPushGate \$refGate')) 'Sync-StagingIntegration does not enter and leave the one-permit gate'
    Check 'the staging sync tries a refused update exactly twice' (($syncText -match '\$moveTry -le 2') -and ($syncText -match 'failed to update ref')) 'no single retry on a refused update'
    Check 'the one-permit gate has its own name' ((Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-push-gate.ps1') -Raw) -match "CamelStagingRefGatePrefix = 'camel-staging-integration-ref'") ''
}
finally {
    if ($Keep) {
        Write-Host "  INFO  the workers and their records are kept: $scratch"
    } else {
        Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- result -------------------------------------------------------------------------------
Write-Host ''
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0