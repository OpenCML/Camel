# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Takes the W10 throughput reading under the measurement rules of the 11-30 12-to-24 page
# ("工作站测量线的口径"): a fixed set of logical cores, the process at high priority, the high
# performance power plan, and nothing else running in the window; `[load]` is recorded beside
# the samples. The numbers come from the program's own `timeit` lines (module `perf`, whose
# span is `time::timed`'s), so a repetition is a span the operator took and not a difference
# of two moments.
#
#   pwsh benchmarks/w10/run_w10.ps1 -Tip <sha> -Out <dir>
#
# What it does not do: it does not read the clock around the process. Process wall time is
# recorded as context beside the span, which is the reading.

param(
    [Parameter(Mandatory = $true)][string]$Tip,
    [int[]]$Sizes = @(40, 400, 3000, 6000),
    [int]$Repeats = 3,
    [int]$Rounds = 9,
    [int]$BigSize = 6000,
    [int]$BigRounds = 3,
    [int]$FirstCore = 24,
    [int]$CoreCount = 4,
    # Where the two CSVs go. There is no default: reading pages are not kept in this tree any more (the
    # paper's readings are archived in the paper's archive repository), and a default that writes into a
    # removed directory is a run that looks like it worked and left a page nobody owns.
    [Parameter(Mandatory = $true)][string]$Out
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$camel = Join-Path $root 'out\latest\bin\camel.exe'
if (-not (Test-Path $camel)) { throw "run_w10: no binary at $camel; build first" }

$affinity = 0
for ($i = 0; $i -lt $CoreCount; $i++) { $affinity = $affinity -bor (1 -shl ($FirstCore + $i)) }
$affinityHex = '{0:X}' -f $affinity

$schemeBefore = (& powercfg /getactivescheme) -replace '\s+', ' '
& powercfg /setactive SCHEME_MIN | Out-Null
$schemeAfter = (& powercfg /getactivescheme) -replace '\s+', ' '
if ($schemeAfter -notmatch 'SCHEME_MIN|高性能|High performance') {
    Write-Warning "run_w10: the power plan did not switch to high performance: $schemeAfter"
}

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
    $p25 = $sorted[[math]::Floor(($n - 1) * 0.25)]
    $p75 = $sorted[[math]::Ceiling(($n - 1) * 0.75)]
    return [pscustomobject]@{ n = $n; median = $median; min = $sorted[0]; max = $sorted[$n - 1]; p25 = $p25; p75 = $p75 }
}

$scratch = Join-Path $env:TEMP 'w10-run'
$rows = New-Object System.Collections.Generic.List[object]
$sampleRows = New-Object System.Collections.Generic.List[object]
$windowStart = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
$tipAtStart = (& git -C $root rev-parse HEAD).Trim()

foreach ($size in $Sizes) {
    $rounds = if ($size -ge $BigSize) { $BigRounds } else { $Rounds }
    $program = Join-Path $scratch "w10-$size"
    & node (Join-Path $PSScriptRoot 'gen_w10.mjs') --nodes $size --rounds $rounds --out $program

    for ($rep = 1; $rep -le $Repeats; $rep++) {
        $load = Get-LoadPercent
        $output = Join-Path $scratch "out-$size-$rep.txt"
        $arguments = @((Join-Path $program 'w10_target.cml'), 'std::nvm')
        $started = Get-Date
        $startInfo = [System.Diagnostics.ProcessStartInfo]::new()
        $startInfo.FileName = $camel
        foreach ($argument in $arguments) { $startInfo.ArgumentList.Add($argument) }
        $startInfo.WorkingDirectory = (Get-Location).Path
        $startInfo.UseShellExecute = $false
        $startInfo.RedirectStandardOutput = $true
        $startInfo.RedirectStandardError = $true
        $process = [System.Diagnostics.Process]::Start($startInfo)
        # High priority and the pin are set on the running process: the timed spans come from
        # later in the run, after the program is compiled, so every repetition is inside both.
        $process.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High
        $process.ProcessorAffinity = [IntPtr]$affinity
        $stdout = $process.StandardOutput.ReadToEnd()
        $stderr = $process.StandardError.ReadToEnd()
        $process.WaitForExit()
        Set-Content -Path $output -Value $stdout
        Set-Content -Path "$output.err" -Value $stderr
        $wall = ((Get-Date) - $started).TotalSeconds
        if ($process.ExitCode -ne 0) { throw "run_w10: camel exited $($process.ExitCode) on size $size rep $rep" }

        $lines = Get-Content $output
        $counts = @{}
        $route = $null
        $samples = @{}
        foreach ($line in $lines) {
            if ($line -match '^W10-RUN') {
                foreach ($pair in ($line -split '\s+')) {
                    if ($pair -match '^(\w+)=([\d.]+)$') { $counts[$matches[1]] = [double]$matches[2] }
                }
            }
            elseif ($line -match '^W10-ROUTE\s+(\S+)') { $route = $matches[1]; $samples[$route] = New-Object System.Collections.Generic.List[double] }
            elseif ($line -match '^\s*\[\s*(\d+)\]\s+([\d.]+)\s+s') { $samples[$route].Add([double]$matches[2]) }
            elseif ($line -match 'error|Error') { Write-Warning "run_w10: size ${size} rep ${rep}: $line" }
        }
        foreach ($name in $samples.Keys) {
            $stats = Get-Statistics $samples[$name].ToArray()
            $rows.Add([pscustomobject]@{
                tip = $Tip; steps = $size; route = $name; rep = $rep
                reps = $stats.n; median_s = $stats.median; min_s = $stats.min; max_s = $stats.max
                p25_s = $stats.p25; p75_s = $stats.p75
                visited = $counts['visited']; rewrites = $counts['rewrites']; rounds = $counts['rounds']
                load_pct = $load; wall_s = [math]::Round($wall, 2)
                window = $windowStart
            })
            # Every sample, so the page's per-second rates and the drift between repetitions can
            # be recomputed from the file instead of being trusted from the summary.
            $index = 0
            foreach ($sample in $samples[$name]) {
                $index++
                $sampleRows.Add([pscustomobject]@{
                    tip = $Tip; steps = $size; route = $name; rep = $rep; sample = $index
                    seconds = $sample; visited = $counts['visited']; rewrites = $counts['rewrites']
                    load_pct = $load; window = $windowStart
                })
            }
        }
    }
}

$schemeId = ([regex]::Match($schemeBefore, '[0-9a-fA-F]{8}-[0-9a-fA-F-]{27}').Value)
if ($schemeId) { & powercfg /setactive $schemeId | Out-Null }

$csv = Join-Path $Out 'w10-throughput.csv'
$rawCsv = Join-Path $Out 'w10-throughput-raw.csv'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$rows | Export-Csv -Path $csv -Encoding utf8
$sampleRows | Export-Csv -Path $rawCsv -Encoding utf8
Write-Host "[load] window $windowStart .. $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss')), cores $FirstCore..$($FirstCore + $CoreCount - 1) (0x$affinityHex), high priority, high performance"
Write-Host "run_w10: tip $Tip (tree at $tipAtStart), $($rows.Count) rows -> $csv (+ $rawCsv)"
$rows | Group-Object steps, route | ForEach-Object {
    $median = ($_.Group | Measure-Object median_s -Average).Average
    $drift = if ($_.Group.Count -gt 1) {
        $lo = ($_.Group | Measure-Object median_s -Minimum).Minimum
        $hi = ($_.Group | Measure-Object median_s -Maximum).Maximum
        if ($lo -gt 0) { [math]::Round(($hi - $lo) / $lo * 100, 1) } else { 0 }
    } else { 0 }
    Write-Host ("  steps={0,-5} route={1,-9} median={2,10:N6} s  interval=[{3:N6}, {4:N6}]  drift-between-runs={5}%" -f $_.Group[0].steps, $_.Group[0].route, $median, ($_.Group | Measure-Object min_s -Minimum).Minimum, ($_.Group | Measure-Object max_s -Maximum).Maximum, $drift)
}