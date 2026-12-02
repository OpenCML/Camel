# Produces the per-layer medians the layered-window table is read from: it only reads the raw stdout
# files the window runner wrote (no measuring, no binary needed) and aggregates them by n, the two
# sides side by side, into the csv the table quotes.
# Quoted by: internal/reports/2026-12-02-merge-sort-layer-comparison.cn.md (the per-layer table, the
# per-layer self-cost and the leaf share).
# Needs: only the -RawDir tree that merge-sort-window-run.ps1 wrote; run it after that window.
# 逐层聚合：把 window\raw\ 里的原样 stdout 按 n 聚起来，两份逐层并排。
# 只读落盘的原文，不跑东西。
param(
    [string]$RawDir = 'D:\Temp\2026-12-02-bisect\window\raw',
    [string]$Tag = 'w1202',
    [string]$OutDir = 'D:\Temp\2026-12-02-bisect\window'
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Read-IntoTables([string]$path) {
    $whole = @()   # 每层整次调用的时间（两边都有这一行）
    $node = @()    # 变体独有：slice / merge
    $leaf = @()    # 变体独有：叶层 sort
    foreach ($line in (Get-Content -LiteralPath $path -Encoding utf8)) {
        $m = [regex]::Match($line, 'MergeSorted (\d+) elements in ([0-9.]+) seconds')
        if ($m.Success) { $whole += [pscustomobject]@{ n = [int64]$m.Groups[1].Value; t = [double]$m.Groups[2].Value }; continue }
        $m = [regex]::Match($line, 'Layer node n=(\d+) slice=([0-9.]+) merge=([0-9.]+)')
        if ($m.Success) { $node += [pscustomobject]@{ n = [int64]$m.Groups[1].Value; slice = [double]$m.Groups[2].Value; merge = [double]$m.Groups[3].Value }; continue }
        $m = [regex]::Match($line, 'Layer leaf n=(\d+) leaf=([0-9.]+)')
        if ($m.Success) { $leaf += [pscustomobject]@{ n = [int64]$m.Groups[1].Value; leaf = [double]$m.Groups[2].Value }; continue }
    }
    return @{ whole = $whole; node = $node; leaf = $leaf }
}

function Med($a) { if ($a.Count -eq 0) { return '' }; $s = @($a | Sort-Object); if ($s.Count % 2 -eq 1) { return $s[[int](($s.Count - 1) / 2)] } else { return [math]::Round(($s[$s.Count / 2 - 1] + $s[$s.Count / 2]) / 2, 4) } }

$files = Get-ChildItem -LiteralPath $RawDir -Filter '*.txt' | Sort-Object Name
$buckets = @{}
foreach ($f in $files) {
    $key = ($f.BaseName -replace '-r\d+$', '')
    if (-not $buckets.ContainsKey($key)) { $buckets[$key] = @() }
    $buckets[$key] += $f.FullName
}
Write-Output ('  腿：' + ($buckets.Keys | Sort-Object) -join ' ')

$outCsv = Join-Path $OutDir "layers-$Tag.csv"
'leg,level_n,calls,whole_med,whole_min,whole_max,slice_med,merge_med,leaf_med' | Set-Content -LiteralPath $outCsv -Encoding utf8
$table = @{}
foreach ($key in ($buckets.Keys | Sort-Object)) {
    $whole = @(); $node = @(); $leafs = @()
    foreach ($path in $buckets[$key]) {
        $t = Read-IntoTables $path
        $whole += $t.whole; $node += $t.node; $leafs += $t.leaf
    }
    $table[$key] = @{ whole = $whole; node = $node; leaf = $leafs }
    foreach ($g in ($whole | Group-Object -Property n | Sort-Object { [int64]$_.Name })) {
        $calls = @($g.Group | ForEach-Object { $_.t })
        $nodes = @($node | Where-Object { $_.n -eq [int64]$g.Name })
        $lfs = @($leafs | Where-Object { $_.n -eq [int64]$g.Name })
        $line = (@($key, $g.Name, $g.Count, (Med $calls), ($calls | Measure-Object -Minimum).Minimum, ($calls | Measure-Object -Maximum).Maximum,
                     (Med @($nodes | ForEach-Object { $_.slice })), (Med @($nodes | ForEach-Object { $_.merge })), (Med @($lfs | ForEach-Object { $_.leaf }))) -join ',')
        Add-Content -LiteralPath $outCsv -Value $line -Encoding utf8
    }
}

Write-Output ''
Write-Output '=== 逐层并排（每层整次调用，中位；括号里是调用次数）==='
$legs = $buckets.Keys | Sort-Object
$levels = @()
foreach ($k in $legs) { $levels += @($table[$k].whole | ForEach-Object { [int64]$_.n }) }
$levels = $levels | Sort-Object -Unique -Descending
$hdr = 'level_n'.PadRight(12)
foreach ($k in $legs) { $hdr += $k.PadRight(20) }
Write-Output ('  ' + $hdr)
foreach ($lv in $levels) {
    $line = ([string]$lv).PadRight(12)
    foreach ($k in $legs) {
        $calls = @($table[$k].whole | Where-Object { $_.n -eq $lv } | ForEach-Object { $_.t })
        $cell = if ($calls.Count -gt 0) { ('{0} ({1})' -f (Med $calls), $calls.Count) } else { '-' }
        $line += $cell.PadRight(20)
    }
    Write-Output ('  ' + $line)
}

Write-Output ''
Write-Output '=== 变体独有：每层的 slice / merge / leaf（中位）==='
$varLegs = @($legs | Where-Object { $table[$_].node.Count -gt 0 -or $table[$_].leaf.Count -gt 0 })
foreach ($k in $varLegs) {
    Write-Output ('  [' + $k + ']')
    $allN = @()
    $allN += @($table[$k].node | ForEach-Object { [int64]$_.n })
    $allN += @($table[$k].leaf | ForEach-Object { [int64]$_.n })
    foreach ($lv in ($allN | Sort-Object -Unique -Descending)) {
        $nodes = @($table[$k].node | Where-Object { $_.n -eq $lv })
        $lfs = @($table[$k].leaf | Where-Object { $_.n -eq $lv })
        $whole = @($table[$k].whole | Where-Object { $_.n -eq $lv } | ForEach-Object { $_.t })
        Write-Output ('    n=' + ([string]$lv).PadRight(10) + ' whole=' + (Med $whole) + '  slice=' + (Med @($nodes | ForEach-Object { $_.slice })) + '  merge=' + (Med @($nodes | ForEach-Object { $_.merge })) + '  leaf=' + (Med @($lfs | ForEach-Object { $_.leaf })))
    }
}
Write-Output ''
Write-Output ('  csv: ' + $outCsv)