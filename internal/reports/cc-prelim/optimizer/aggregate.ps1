$dir = 'D:\Temp\cc-eval\optimizer'
function Med($xs) {
    $s = @($xs | Sort-Object)
    $n = $s.Count
    if ($n -eq 0) { return $null }
    if ($n % 2 -eq 1) { return $s[($n - 1) / 2] }
    return ($s[$n / 2 - 1] + $s[$n / 2]) / 2
}
function Summary($csv, $keyCols, $valCol) {
    $rows = Import-Csv $csv | Where-Object { $_.$valCol -ne 'ERR' -and $_.$valCol -ne '' }
    $rows | Group-Object -Property $keyCols | ForEach-Object {
        $vals = @($_.Group | ForEach-Object { [double]$_.$valCol })
        [pscustomobject]@{
            key   = $_.Name
            n     = $vals.Count
            median = [math]::Round((Med $vals), 2)
            min   = [math]::Round(($vals | Measure-Object -Minimum).Minimum, 2)
            max   = [math]::Round(($vals | Measure-Object -Maximum).Maximum, 2)
        }
    }
}

'=== phases.csv：装载/编译、遍、提交、总（ms，1+10 的中位/范围）==='
$rows = Import-Csv (Join-Path $dir 'phases.csv') | Where-Object { $_.load_compile_ms -ne 'ERR' }
$rows | Group-Object program, side | ForEach-Object {
    $g = $_.Group
    $lc = @($g | ForEach-Object { [double]$_.load_compile_ms })
    $pa = @($g | ForEach-Object { [double]$_.passes_ms })
    $co = @($g | ForEach-Object { [double]$_.commit_ms })
    $to = @($g | ForEach-Object { [double]$_.total_ms })
    '{0,-12} {1,-5} load/compile {2,8} [{3,7}..{4,7}]  passes {5,8} [{6,7}..{7,7}]  commit {8,6}  total {9,8}  n_passes={10}' -f `
        $_.Group[0].program, $_.Group[0].side, [math]::Round((Med $lc), 2), ($lc | Measure-Object -Minimum).Minimum, ($lc | Measure-Object -Maximum).Maximum, `
        [math]::Round((Med $pa), 2), ($pa | Measure-Object -Minimum).Minimum, ($pa | Measure-Object -Maximum).Maximum, `
        [math]::Round((Med $co), 2), [math]::Round((Med $to), 2), $g[0].n_passes
}

''
'=== saturation.csv：重复饱和遍到 canonical 图不再变化（k = 遍数）==='
Import-Csv (Join-Path $dir 'saturation.csv') | Group-Object program, side | ForEach-Object {
    $g = $_.Group | Sort-Object { [int]$_.k }
    $first = ($g | Where-Object { $_.saturated_here -eq 'yes' } | Select-Object -First 1)
    $satAt = if ($first) { [int]$first.k } else { '未在 6 遍内饱和' }
    $line = '{0,-12} {1,-5} 饱和于 k={2,-3}' -f $_.Group[0].program, $_.Group[0].side, $satAt
    $g | ForEach-Object { $line += ('  k' + $_.k + ':' + $_.pass_ms + 'ms') }
    $line
}

''
'=== runtime.csv：同程序同后端（std::fvm）优化前后运行时间（ms，1+10）==='
Summary (Join-Path $dir 'runtime.csv') @('program','config') 'wall_ms' | Sort-Object key | ForEach-Object {
    '{0,-28} n={1,-3} median {2,9}  range [{3}..{4}]' -f $_.key, $_.n, $_.median, $_.min, $_.max
}

''
'=== variants.csv：(5)② 四种写法 优化前后（ms，1+10）==='
Summary (Join-Path $dir 'variants.csv') @('variant','config') 'wall_ms' | Sort-Object key | ForEach-Object {
    '{0,-30} n={1,-3} median {2,9}  range [{3}..{4}]' -f $_.key, $_.n, $_.median, $_.min, $_.max
}
''
'=== meta.json ==='
Get-Content (Join-Path $dir 'meta.json') -Raw