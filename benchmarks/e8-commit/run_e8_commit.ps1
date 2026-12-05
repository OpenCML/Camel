# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Runs the E8 commit-section program against two binaries in one window, back to back, and prints
# what the item asks for: per size, the commit span's mean after the first repetition on each side,
# and `T_before / T_after`.
#
# The two sides are the same program on two builds -- the measurement line's rule:
# one machine, one window, before and after back to back at least three times each, and the reading
# is `phases.mean after the first` (the first repetition pays for the code and the caches, so it is
# reported but not averaged in), with the raw lines kept.
#
#   pwsh benchmarks/e8-commit/run_e8_commit.ps1 -Before <camel.exe> -After <camel.exe>
#
# The order alternates per run (before, after, after, before, ...) so a drift inside the window
# lands on both sides instead of on one. Nothing here reads the process wall clock for the reading:
# the spans come from the program's own `time::timed` lines, and the process wall time is recorded
# beside them as context.

param(
    [Parameter(Mandatory = $true)][string]$Before,
    [Parameter(Mandatory = $true)][string]$After,
    [string]$Sizes = '400,4000',
    [int]$Runs = 3,
    [int]$Reps = 5,
    [int]$FirstCore = 24,
    [int]$CoreCount = 4,
    # Where the reading goes. There is no default: reading pages are not kept in this tree any more (the
    # paper's readings are archived in the paper's archive repository), and a default that writes into a
    # directory the cleanup removed is a run that looks like it worked and left a page nobody owns.
    [Parameter(Mandatory = $true)][string]$Out
)

$ErrorActionPreference = 'Stop'
$allSizes = @($Sizes -split ',' | ForEach-Object { [int]$_.Trim() })
if ($allSizes.Count -lt 1) { throw 'run_e8_commit: -Sizes names no size' }
foreach ($binary in @($Before, $After)) {
    if (-not (Test-Path $binary)) { throw "run_e8_commit: no binary at $binary" }
}

$affinity = 0
for ($i = 0; $i -lt $CoreCount; $i++) { $affinity = $affinity -bor (1 -shl ($FirstCore + $i)) }

$scratch = Join-Path $env:TEMP 'e8-commit-run'
New-Item -ItemType Directory -Force -Path $scratch, $Out | Out-Null

function Get-LoadPercent {
    # Windows: deliberately empty. The gauge that used to live here was one
    # `Get-CimInstance Win32_Processor` per repetition -- the metric that once made a clean window
    # read 66 % / 94 % by driving WmiPrvSE itself, and 84 spawns of `powershell` slow the sweep by
    # ~1.2 s per row. The window's load is the caller's gate reading; `load_pct` is left blank and
    # the page says so, rather than publishing a number taken with an instrument that perturbs what
    # it measures.
    return ''
}

function Get-Statistics([double[]]$values) {
    $sorted = $values | Sort-Object
    $n = $sorted.Count
    $median = if ($n % 2 -eq 1) { $sorted[($n - 1) / 2] } else { ($sorted[$n / 2 - 1] + $sorted[$n / 2]) / 2 }
    return [pscustomobject]@{ n = $n; median = $median; min = $sorted[0]; max = $sorted[$n - 1] }
}

$schemeBefore = (& powercfg /getactivescheme) -replace '\s+', ' '
& powercfg /setactive SCHEME_MIN | Out-Null

$rows = New-Object System.Collections.Generic.List[object]
$windowStart = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')

foreach ($size in $allSizes) {
    $program = Join-Path $scratch "e8-$size"
    & node (Join-Path $PSScriptRoot 'gen_e8_commit.mjs') --nodes $size --reps $Reps --out $program

    for ($run = 1; $run -le $Runs; $run++) {
        # Alternate the side per run and per size: the window's drift then hits both sides.
        $sides = if ($run % 2 -eq 1) { @('before', 'after') } else { @('after', 'before') }
        foreach ($side in $sides) {
            $binary = if ($side -eq 'before') { $Before } else { $After }
            $load = Get-LoadPercent
            $output = Join-Path $scratch "out-$size-$run-$side.txt"

            $startInfo = [System.Diagnostics.ProcessStartInfo]::new()
            $startInfo.FileName = $binary
            $startInfo.ArgumentList.Add((Join-Path $program 'e8_commit.cml'))
            $startInfo.ArgumentList.Add('std::nvm')
            $startInfo.UseShellExecute = $false
            $startInfo.RedirectStandardOutput = $true
            $startInfo.RedirectStandardError = $true
            $process = [System.Diagnostics.Process]::Start($startInfo)
            $process.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High
            $process.ProcessorAffinity = [IntPtr]$affinity
            $stdout = $process.StandardOutput.ReadToEnd()
            $stderr = $process.StandardError.ReadToEnd()
            $process.WaitForExit()
            Set-Content -Path $output -Value $stdout
            Set-Content -Path "$output.err" -Value $stderr
            if ($process.ExitCode -ne 0) { throw "run_e8_commit: $side exited $($process.ExitCode) on size $size run $run" }

            $spans = @()
            $nodes = $null
            foreach ($line in ($stdout -split "`n")) {
                # The line carries the filler function count between the two numbers since the
                # programme became many functions with one fixed edited graph; the node count is
                # still the last number on it, and it is the edited graph's.
                if ($line -match '^E8-SIZE steps=(\d+)(?: functions=(\d+))? nodes=(\d+)') { $nodes = [int]$matches[3] }
                elseif ($line -match '^E8-COMMIT rep=(\d+) seconds=([\d.]+)') { $spans += [double]$matches[2] }
            }
            if ($spans.Count -lt 2) { throw "run_e8_commit: $side on size $size gave $($spans.Count) spans" }

            # `mean after the first`: the first repetition is the warm-up and is reported separately.
            $afterSpans = $spans[1..($spans.Count - 1)]
            $stats = Get-Statistics $afterSpans
            $rows.Add([pscustomobject]@{
                side = $side; steps = $size; nodes = $nodes; run = $run
                reps = $spans.Count; first_s = $spans[0]
                mean_after_first_s = [math]::Round(($afterSpans | Measure-Object -Average).Average, 9)
                min_s = $stats.min; max_s = $stats.max
                load_pct = $load; window = $windowStart
            })
        }
    }
}

$schemeId = ([regex]::Match($schemeBefore, '[0-9a-fA-F]{8}-[0-9a-fA-F-]{27}').Value)
if ($schemeId) { & powercfg /setactive $schemeId | Out-Null }
$schemeAfter = (& powercfg /getactivescheme) -replace '\s+', ' '

$csv = Join-Path $Out 'e8-commit-spans.csv'
$rows | Export-Csv -Path $csv -Encoding utf8

Write-Host "[load] window $windowStart .. $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss')), cores $FirstCore..$($FirstCore + $CoreCount - 1) (0x$('{0:X}' -f $affinity)), high priority, high performance"
Write-Host "run_e8_commit: $($rows.Count) rows -> $csv"

foreach ($size in $allSizes) {
    $beforeRows = @($rows | Where-Object { $_.side -eq 'before' -and $_.steps -eq $size })
    $afterRows = @($rows | Where-Object { $_.side -eq 'after' -and $_.steps -eq $size })
    if (-not $beforeRows -or -not $afterRows) { continue }
    $meanBefore = ($beforeRows | Measure-Object mean_after_first_s -Average).Average
    $meanAfter = ($afterRows | Measure-Object mean_after_first_s -Average).Average
    $ratio = if ($meanAfter -gt 0) { $meanBefore / $meanAfter } else { 0 }
    Write-Host ("  steps={0,-6} nodes={1,-7} T_before={2,10:N6} s  T_after={3,10:N6} s  T_before/T_after={4:N2}  before={5}  after={6}" -f `
            $size, $beforeRows[0].nodes, $meanBefore, $meanAfter, $ratio,
        (($beforeRows | ForEach-Object { $_.mean_after_first_s }) -join ', '),
        (($afterRows | ForEach-Object { $_.mean_after_first_s }) -join ', '))
}
Write-Host "run_e8_commit: power plan restored: $schemeAfter (已还原)"