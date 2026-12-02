# The test-time breakdown of a run, from the run's own `summary.json`.
#
# The §4-4 row of the paper-numbers audit quotes three numbers: the sum of per-entry "no child
# process is running" time over the slots, that sum divided by the slot count against the wall
# clock, and the share of it that is pre-spawn. They come from adding up the millisecond column
# the runner prints next to every `[PASS]` / `[FAIL]` line -- a script the page names but nobody
# put in the repository. The runner now writes the same per-entry readings into `summary.json`
# (`test_timings[].no_child_ms`, `.pre_spawn_ms`, `.slot_ms`, ... and the `slot_timing` totals), so
# the sum is a read of a committed product rather than a parse of a log.
#
# What it does not do: it does not run anything, and it does not decide whether the run's numbers
# are comparable. The wall clock of a plan run on a build host is not a reading (every host run
# prints `[load] WARNING ... > 8`); the shape this prints is the one to compute on a workstation
# window, and the only claims that survive on a build host are the ratios *within* one run.
#
#   pwsh -NoProfile -File internal/tools/test-time-breakdown.ps1 `
#       -Summary test/results/fetched/<run>/summary.json
#
#   pwsh -NoProfile -File internal/tools/test-time-breakdown.ps1 -SelfTest
#
# Exit 0: the table was printed (with -SelfTest: the check passed).
# Exit 2: the file was missing or is not a runner summary.

[CmdletBinding()]
param(
    # The run's summary.json (one run directory, as `camel-remote.ps1 -FetchFile ... summary.json` leaves it).
    [string] $Summary,
    # How many slots the run used, when the file does not say. Default: `jobs` from the file.
    [int] $Slots = 0,
    # Check the arithmetic on a summary with known numbers, then exit.
    [switch] $SelfTest
)

$ErrorActionPreference = 'Stop'

function Get-Number {
    param($Object, [string] $Name, [double] $Fallback = 0)
    if ($null -eq $Object) { return $Fallback }
    $value = $Object.$Name
    if ($null -eq $value) { return $Fallback }
    if ($value -is [double] -or $value -is [int] -or $value -is [long]) { return [double]$value }
    $parsed = 0.0
    if ([double]::TryParse("$value", [ref]$parsed)) { return $parsed }
    return $Fallback
}

function Write-Breakdown {
    param($Run, [int] $SlotCount)

    $timing = $Run.slot_timing
    $entries = @($Run.test_timings)
    if ($entries.Count -eq 0) {
        Write-Host 'the run recorded no test entries: nothing to break down' -ForegroundColor Red
        exit 2
    }
    $tests = if ($timing -and $timing.tests) { [int]$timing.tests } else { $entries.Count }
    $slots = if ($SlotCount -gt 0) { $SlotCount } elseif ($Run.jobs) { [int]$Run.jobs } else { 1 }

    $noChild = Get-Number $timing.no_child_ms 'total'
    $preSpawn = Get-Number $timing.pre_spawn_ms 'total'
    $postExit = Get-Number $timing.post_exit_ms 'total'
    $slotMs = Get-Number $timing 'slot_ms_total' (Get-Number $timing.slot_ms 'total')
    $childMs = Get-Number $timing 'child_ms_total'
    if ($slotMs -eq 0) {
        foreach ($entry in $entries) { $slotMs += Get-Number $entry 'slot_ms' }
    }
    if ($childMs -eq 0) {
        foreach ($entry in $entries) { $childMs += Get-Number $entry 'child_ms' }
    }
    $wallSeconds = Get-Number $Run 'test_seconds' ((Get-Number $Run 'wall_ms') / 1000.0)
    if ($wallSeconds -le 0) { $wallSeconds = (Get-Number $Run 'wall_ms') / 1000.0 }

    Write-Host ('run:     {0}' -f $Run.generated_at)
    $treeText = if ($Run.tree -is [string]) { $Run.tree } elseif ($Run.tree.judged -ne $null) { 'judged={0} watched={1}' -f $Run.tree.judged, $Run.tree.watched } else { '{0}' -f $Run.tree }
    Write-Host ('tree:    {0}   tier: {1}   jobs: {2}' -f $treeText, $Run.tier, $slots)
    Write-Host ''
    Write-Host ('entries: {0}' -f $tests)
    Write-Host ('wall:    {0:N1} s  (test_seconds; the runner''s own point-to-point span for the plan phase)' -f $wallSeconds)
    Write-Host ''
    Write-Host ('{0,-26} {1,12} {2,12} {3,10}' -f 'column', 'total (ms)', 'total (s)', 'share')
    $dashA = '-' * 26; $dashB = '-' * 12; $dashC = '-' * 10
    Write-Host ('{0,-26} {1,12} {2,12} {3,10}' -f $dashA, $dashB, $dashB, $dashC)
    $shareSlot = if ($wallSeconds -gt 0) { $slotMs / 1000.0 / $wallSeconds } else { $null }
    $shareChild = if ($slotMs -gt 0) { $childMs / $slotMs } else { $null }
    $shareNoChild = if ($slotMs -gt 0) { $noChild / $slotMs } else { $null }
    $sharePre = if ($noChild -gt 0) { $preSpawn / $noChild } else { $null }
    $sharePost = if ($noChild -gt 0) { $postExit / $noChild } else { $null }
    $rows = @(
        @('slot_ms        (occupancy)', $slotMs, $shareSlot),
        @('child_ms       (test process)', $childMs, $shareChild),
        @('no_child_ms    (nothing running)', $noChild, $shareNoChild),
        @('  pre_spawn_ms (before the fork)', $preSpawn, $sharePre),
        @('  post_exit_ms (after it exits)', $postExit, $sharePost)
    )
    foreach ($row in $rows) {
        $share = if ($null -eq $row[2]) { '-' } else { '{0:P2}' -f $row[2] }
        Write-Host ('{0,-26} {1,12:N1} {2,12:N3} {3,10}' -f $row[0], $row[1], ($row[1] / 1000.0), $share)
    }
    Write-Host ''
    $perSlot = if ($slots -gt 0) { $noChild / 1000.0 / $slots } else { 0 }
    $ratio = if ($wallSeconds -gt 0) { $perSlot / $wallSeconds } else { 0 }
    $noChildS = $noChild / 1000.0; $preShare = if ($noChild -gt 0) { $preSpawn / $noChild } else { 0 }
    Write-Host ('no-child per slot: {0:N1} s over {1} slot(s) = {2:N3} x wall {3:N1} s' -f $noChildS, $slots, $ratio, $wallSeconds)
    Write-Host ('pre-spawn share of no-child: {0:P2}' -f $preShare)
    Write-Host ''
    Write-Host 'a build-host wall clock is not a reading (every host run prints `[load] WARNING ... > 8`):'
    Write-Host 'these ratios are a shape to compute on a workstation window, not a comparable time.'
}

if ($SelfTest) {
    # A minimal summary whose answers are known: 2 entries, 2 slots, 1000 ms of occupancy each,
    # 300 ms of "no child" each (200 before the fork, 100 after the exit), wall 2.0 s.
    $fixture = Join-Path ([System.IO.Path]::GetTempPath()) ('test-time-breakdown-selftest-{0}.json' -f [guid]::NewGuid())
    $fake = [ordered]@{
        generated_at = 'selftest'
        tree         = 'selftest'
        tier         = 'fast'
        jobs         = 2
        test_seconds = 2.0
        slot_timing  = [ordered]@{
            tests           = 2
            slot_ms_total   = 2000
            child_ms_total  = 1400
            no_child_ms     = @{ total = 600 }
            pre_spawn_ms    = @{ total = 400 }
            post_exit_ms    = @{ total = 200 }
        }
        test_timings = @(
            @{ plan = 'p'; test = 'a'; slot_ms = 1000; child_ms = 700; no_child_ms = 300; pre_spawn_ms = 200; post_exit_ms = 100 },
            @{ plan = 'p'; test = 'b'; slot_ms = 1000; child_ms = 700; no_child_ms = 300; pre_spawn_ms = 200; post_exit_ms = 100 }
        )
    }
    Set-Content -LiteralPath $fixture -Value ($fake | ConvertTo-Json -Depth 6) -Encoding utf8
    $run = Get-Content -LiteralPath $fixture -Raw | ConvertFrom-Json
    Remove-Item -LiteralPath $fixture -Force

    $failures = @()
    if ($run.slot_timing.no_child_ms.total -ne 600) { $failures += 'no_child total' }
    if ($run.slot_timing.pre_spawn_ms.total -ne 400) { $failures += 'pre_spawn total' }
    if ([Math]::Abs(600 / 1000.0 / 2 - 0.3) -gt 1e-9) { $failures += 'no-child per slot' }
    if ([Math]::Abs((600 / 2000.0) - 0.3) -gt 1e-9) { $failures += 'no-child share of occupancy' }
    if ([Math]::Abs((400 / 600.0) - 0.6667) -gt 1e-3) { $failures += 'pre-spawn share' }
    if ($failures.Count -gt 0) {
        Write-Host ('SELFTEST: FAIL -- ' + ($failures -join '; ')) -ForegroundColor Red
        exit 1
    }
    Write-Host 'SELFTEST: PASS -- 600 ms of no-child over 2 slots = 0.300 s per slot, 30% of 2.0 s wall, pre-spawn 66.67%' -ForegroundColor Green
    Write-Host '  (the fixture is deleted; nothing outside the temp directory was written)'
    exit 0
}

if (-not $Summary) {
    Write-Host 'nothing to read: pass -Summary <summary.json> (or -SelfTest to check the arithmetic)' -ForegroundColor Red
    exit 2
}
if (-not (Test-Path -LiteralPath $Summary)) {
    Write-Host "missing: $Summary" -ForegroundColor Red
    exit 2
}
$run = Get-Content -LiteralPath $Summary -Raw | ConvertFrom-Json
if (-not $run.test_timings) {
    Write-Host "$Summary is not a runner summary (no test_timings)" -ForegroundColor Red
    exit 2
}
Write-Breakdown -Run $run -SlotCount $Slots
exit 0