# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Turns the samples `run_w10.ps1` recorded into the numbers W10 asks for: matches and rewrites per
# second, with a median and an interval, per size and route. A rate is a count over a span, and the
# count is per program (the same `visited`/`rewrites` in every sample of a row), so the rate is the
# count divided by each sample's own span -- not the count divided by a median span, which would be
# a rate of a median rather than the median of the rates.
#
#   pwsh benchmarks/w10/summarize_w10.ps1 -Dir internal/reports/cc-eval-w10/2026-11-30

param(
    [string]$Dir = 'internal/reports/cc-eval-w10/2026-11-30',
    [double]$DriftThreshold = 20.0
)

$ErrorActionPreference = 'Stop'
$raw = Import-Csv (Join-Path $Dir 'w10-throughput-raw.csv')

function Get-Quantile([double[]]$sorted, [double]$q) {
    if ($sorted.Count -eq 1) { return $sorted[0] }
    $position = ($sorted.Count - 1) * $q
    $low = [math]::Floor($position)
    $high = [math]::Ceiling($position)
    if ($low -eq $high) { return $sorted[$low] }
    return $sorted[$low] + ($sorted[$high] - $sorted[$low]) * ($position - $low)
}

$results = New-Object System.Collections.Generic.List[object]
foreach ($group in ($raw | Group-Object steps, route | Sort-Object { [int]($_.Group[0].steps) }, { $_.Group[0].route })) {
    $first = $group.Group[0]
    $steps = [int]$first.steps
    $route = $first.route
    $visited = [double]$first.visited
    $rewrites = [double]$first.rewrites
    $seconds = @($group.Group | ForEach-Object { [double]$_.seconds } | Sort-Object)
    $rateMatch = @($group.Group | ForEach-Object { $visited / [double]$_.seconds } | Sort-Object)
    $rateRewrite = @($group.Group | ForEach-Object { $rewrites / [double]$_.seconds } | Sort-Object)
    $rateCall = @($group.Group | ForEach-Object { 1.0 / [double]$_.seconds } | Sort-Object)
    $targetNodes = 2.0 * $steps + 1.0
    $rateNodes = @($group.Group | ForEach-Object { $targetNodes / [double]$_.seconds } | Sort-Object)

    # Drift: the medians of the process repetitions, the largest against the smallest. A window where
    # the machine changed under the run shows up here and is printed rather than averaged away.
    $perRep = @($group.Group | Group-Object rep | ForEach-Object {
        $sorted = @($_.Group | ForEach-Object { [double]$_.seconds } | Sort-Object)
        Get-Quantile $sorted 0.5
    })
    $drift = 0.0
    if ($perRep.Count -gt 1) {
        $lo = ($perRep | Measure-Object -Minimum).Minimum
        $hi = ($perRep | Measure-Object -Maximum).Maximum
        if ($lo -gt 0) { $drift = ($hi - $lo) / $lo * 100.0 }
    }

    $results.Add([pscustomobject]@{
        steps = $steps; route = $route; samples = $group.Group.Count
        median_s = Get-Quantile $seconds 0.5
        min_s = $seconds[0]; max_s = $seconds[$seconds.Count - 1]
        rate_kind = if ($route -eq 'run') { 'visited' } elseif ($route -eq 'saturate') { 'visited' } else { 'calls' }
        per_second_p50 = Get-Quantile $rateMatch 0.5
        per_second_min = $rateMatch[0]; per_second_max = $rateMatch[$rateMatch.Count - 1]
        rewrites_per_second_p50 = if ($rewrites -gt 0) { Get-Quantile $rateRewrite 0.5 } else { $null }
        rewrites_per_second_min = if ($rewrites -gt 0) { $rateRewrite[0] } else { $null }
        rewrites_per_second_max = if ($rewrites -gt 0) { $rateRewrite[$rateRewrite.Count - 1] } else { $null }
        calls_per_second_p50 = Get-Quantile $rateCall 0.5
        target_nodes_per_second_p50 = Get-Quantile $rateNodes 0.5
        target_nodes_per_second_min = $rateNodes[0]; target_nodes_per_second_max = $rateNodes[$rateNodes.Count - 1]
        drift_pct = [math]::Round($drift, 1)
        drift_over_threshold = ($drift -gt $DriftThreshold)
        visited = $visited; rewrites = $rewrites
    })
}

$csv = Join-Path $Dir 'w10-rates.csv'
$results | Export-Csv -Path $csv -Encoding utf8

$results | ForEach-Object {
    $driftNote = if ($_.drift_over_threshold) { "  DRIFT $($_.drift_pct)% (> $DriftThreshold%)" } else { '' }
    Write-Host ("steps={0,-5} route={1,-9} n={2,-3} {3,10:N0}/s  [{4:N0}, {5:N0}]  span={6:N6} s  drift={7}%{8}" -f `
            $_.steps, $_.route, $_.samples, $_.per_second_p50, $_.per_second_min, $_.per_second_max, $_.median_s, $_.drift_pct, $driftNote)
}
Write-Host "summarize_w10: $($results.Count) rows -> $csv"