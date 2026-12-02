# Produces the merge-sort layered-window readings: block L is the per-layer table (the program prints
# `MergeSorted <n> elements in <t> seconds` for every node of the recursion, on the older installation
# and on this tree, at the default width and at `-t 1`); block A is the 8e6 `-t 8` against `-t 1` leg
# with the counters (task_graphs, `fork: calls`, offered/taken); block B is `T_S/T_1`; block C is the
# shape that cannot fork.
# Quoted by: internal/reports/2026-12-02-merge-sort-layer-comparison.cn.md (the L, A, B and C tables).
# Needs: a built tree at -Tree (out\latest\bin\camel.exe), an installed older root for the 10-14 legs
# (-OldRoot and -OldCase; that installation needs <root>\libs on PATH, or the binary stops with
# 0xC06D007E), and a quiet workstation window. Each leg's raw stdout is kept under -OutDir\raw.
# 窗口跑批（D-1202-009 的新查法为主菜）：只测 timing，所以只在**工作站窗口**里跑。
#
# 块顺序：L → A → B → C （D 由 -Fanout1e8 决定，默认不跑）
#   L 逐层计时对比（主菜，1e8，各 1 次）：
#       L1 10-14 产物（`art-42d46`）默认宽度   L2 同一份 `-t 1`
#       L3 今天尖 默认宽度                     L4 今天尖 `-t 1`
#       L5 今天尖 + 逐层计时变体（多打 leaf/slice/merge）默认宽度   L6 同一份 `-t 1`
#     两份的原样 stdout 全部落盘到 window\raw\，之后按 n 聚合逐层对比。
#   A 8e6 `-t 8` vs `-t 1`（各 3 次，cpu 与 wall）+ `fanout_all=true`（给 D 估上限，同时是要的形状读数）
#   B 1e8 `T_S/T_1`（`std::prl` 默认 vs `std::nvm -t 1`，各 3 次）
#   C 安全阀：不可分叉形状（`merge_sort_pure.cml`）`prl` 不慢于 `fvm -t 1`
#
# argv 顺序：选项在目标文件之前，pass 参数在 pass 名之后。旧产物没有 `--spaces`，别给它加。
param(
    [string]$Tag = 'w1202',
    [string]$Tree = 'D:\Temp\prl-msort',
    [string]$OldRoot = '',                 # art-42d46 的**安装根**（含 bin\camel.exe、libs\libcamel.dll、stdlib\）
    [string]$OldCase = 'D:\Temp\2026-12-02-bisect\msort-1014.cml',   # 10-14 那份用例（从 42d4603427 取出）
    [string]$Blocks = 'L,A,B,C',
    [int]$Reps = 3,
    [int]$RepsL = 1,
    [int]$TimeoutSec = 300,
    [switch]$Fanout1e8,
    [string]$OutDir = 'D:\Temp\2026-12-02-bisect\window',
    [string]$Variant = 'D:\Temp\2026-12-02-bisect\msort-layer-timed.cml',
    [string]$OnlyLegs = ''                 # 只跑这些腿（逗号分隔的前缀，如 'L3,L4'）；空=全跑
)
$ErrorActionPreference = 'Stop'
$exeNew = Join-Path $Tree 'out\latest\bin\camel.exe'
$homeNew = Join-Path $Tree 'out\latest'
$rawDir = Join-Path $OutDir 'raw'
$csv = Join-Path $OutDir ("window-$Tag.csv")
New-Item -ItemType Directory -Force -Path $OutDir, $rawDir | Out-Null
if (-not (Test-Path $exeNew)) { throw "no binary: $exeNew" }
$exeSha = (Get-FileHash $exeNew -Algorithm SHA256).Hash.Substring(0, 16)
$bi = Join-Path $Tree 'out\latest\build-info.json'
$rev = if (Test-Path $bi) { (Get-Content $bi -Raw | ConvertFrom-Json).revision } else { 'unknown' }

$coreCount = [Environment]::ProcessorCount
$mask = [long]0
for ($i = 0; $i -lt [Math]::Min(16, $coreCount); $i++) { $mask = $mask -bor ([long]1 -shl $i) }

function Get-CpuPct {
    try { return [math]::Round([double](Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue, 1) } catch { return -1 }
}

function Note([string]$m) {
    $line = ('[{0}] {1}' -f (Get-Date).ToString('HH:mm:ss'), $m)
    Write-Output $line
    Add-Content -LiteralPath (Join-Path $OutDir 'window-progress.log') -Value $line -Encoding utf8
}

# ---- 起跑前的三个闸（函数定义之后）----
$expectSha = '40BD5A557F061C47'
if ($exeSha -ne $expectSha) { throw "camel.exe sha256(16)=$exeSha，不是 $expectSha —— 不跑，先报 lead" }
$running = @(Get-Process -Name camel -ErrorAction SilentlyContinue)
if ($running.Count -gt 0) { throw ("机器上有 " + $running.Count + " 个 camel 在跑（上一家没还窗）—— 不跑，先报 lead") }
$samples = @()
for ($i = 0; $i -lt 3; $i++) { $samples += (Get-CpuPct); Start-Sleep -Milliseconds 700 }
Note ("start samples (_Total %): " + ($samples -join ' / ') + "  camel procs = 0  sha = $exeSha  cores = $coreCount  mask = $mask")
$load0 = Get-CpuPct
if ($load0 -gt 40) { Note "WARNING: 起始负载 $load0 % 偏高——读数记下，但不作判据" }
# 旧产物是安装根（bin/libs/stdlib），没有 git 元数据：provenance 只能记文件层面
if ($OldRoot) {
    $oe = Join-Path $OldRoot 'bin\camel.exe'
    if (Test-Path $oe) {
        Note ("old artefact: root=$OldRoot exe_sha256(16)=" + ((Get-FileHash $oe -Algorithm SHA256).Hash.Substring(0, 16)) + " size=" + (Get-Item $oe).Length + " mtime=" + (Get-Item $oe).LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))
    }
}

# ---- 块定义：id;file;threads;extra;pass;exeKey ----
$want = @($Blocks -split ',' | ForEach-Object { $_.Trim().ToUpper() })
$legs = @()

if ($want -contains 'L') {
    if (-not $OldRoot) { throw "L 块需要 -OldRoot（art-42d46 的安装根）；没有它就不跑 L，先报 lead" }
    if (-not (Test-Path (Join-Path $OldRoot 'bin\camel.exe'))) { throw "安装根里没有 bin\camel.exe：$OldRoot" }
    if (-not (Test-Path (Join-Path $OldRoot 'libs\libcamel.dll'))) { throw "安装根里没有 libs\libcamel.dll：$OldRoot" }
    if (-not (Test-Path $OldCase)) { throw "没有 10-14 的用例：$OldCase" }
    # 旧产物：pass 名不同（std::taskflow / std::nodevm），而且**没有 --spaces**；
    # 这两条差异都要在报告里写死，逐层对比只看形状与占比。
    $legs += @(
        ('L1-old-default;' + $OldCase + ';;;std::taskflow;old'),
        ('L2-old-t1;'      + $OldCase + ';-t 1;;std::taskflow;old'),
        ('L3-new-default;test/cases/para/core/merge_sort.cml;;--spaces block_mb=8192;std::prl;new'),
        ('L4-new-t1;test/cases/para/core/merge_sort.cml;-t 1;--spaces block_mb=8192;std::prl;new'),
        ('L5-var-default;' + $Variant + ';;--spaces block_mb=8192;std::prl;new'),
        ('L6-var-t1;'      + $Variant + ';-t 1;--spaces block_mb=8192;std::prl;new')
    )
}
if ($want -contains 'A') {
    $legs += @(
        'A1-8e6-prl-default;benchmarks/parallel/cases/merge_sort_blocks_timed.cml;;--spaces block_mb=8192 --arg n=8000000 --arg leaf=10000;std::prl;new',
        'A2-8e6-prl-t8;benchmarks/parallel/cases/merge_sort_blocks_timed.cml;-t 8;--spaces block_mb=8192 --arg n=8000000 --arg leaf=10000;std::prl;new',
        'A3-8e6-prl-t1;benchmarks/parallel/cases/merge_sort_blocks_timed.cml;-t 1;--spaces block_mb=8192 --arg n=8000000 --arg leaf=10000;std::prl;new',
        'A4-8e6-prl-fanout;benchmarks/parallel/cases/merge_sort_blocks_timed.cml;;--spaces block_mb=8192 --arg n=8000000 --arg leaf=10000;std::prl fanout_all=true;new'
    )
}
if ($want -contains 'B') {
    $legs += @(
        'B1-1e8-prl-default;test/cases/para/core/merge_sort.cml;;--spaces block_mb=8192;std::prl;new',
        'B2-1e8-nvm-t1;test/cases/para/core/merge_sort.cml;-t 1;--spaces block_mb=8192;std::nvm;new'
    )
}
if ($want -contains 'C') {
    $legs += @(
        'C1-safety-prl;benchmarks/parallel/cases/merge_sort_pure.cml;;--spaces block_mb=8192 --arg n=400000 --arg block=16;std::prl;new',
        'C2-safety-fvm-t1;benchmarks/parallel/cases/merge_sort_pure.cml;-t 1;--spaces block_mb=8192 --arg n=400000 --arg block=16;std::fvm;new'
    )
}
if (($want -contains 'D') -or $Fanout1e8) {
    $legs += @('D1-1e8-prl-fanout;test/cases/para/core/merge_sort.cml;;--spaces block_mb=8192;std::prl fanout_all=true;new')
}

if ($OnlyLegs) {
    $w2 = @($OnlyLegs -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    $legs = @($legs | Where-Object { $id = ($_ -split ';')[0]; (@($w2 | Where-Object { $id.StartsWith($_) }).Count -gt 0) })
}
$rows = New-Object System.Collections.Generic.List[string]
$rows.Add('tag,leg,rep,own_seconds,wall_ms,cpu_ms,cpu_over_wall,load_before,load_after,exit,data_digest,raw')
Note ("begin: blocks=$($want -join '/') legs=$($legs.Count) old=$OldTree")

$skipFanoutD = $false
foreach ($spec in $legs) {
    $parts = $spec -split ';'
    $id = $parts[0]; $file = $parts[1]; $threads = $parts[2]; $extra = $parts[3]; $pass = $parts[4]; $exeKey = $parts[5]
    $isL = $id.StartsWith('L')
    $n = if ($isL) { $RepsL } else { $Reps }
    $exe = if ($exeKey -eq 'old') { Join-Path $OldRoot 'bin\camel.exe' } else { $exeNew }
    $homeDir = if ($exeKey -eq 'old') { $OldRoot } else { $homeNew }
    # 每条腿自己一份 PATH：旧产物的 bin/libs 只给旧腿，绝不留到后面的新腿（否则新 exe 会装旧 libcamel.dll）
    $legPath = if ($exeKey -eq 'old') { (Join-Path $OldRoot 'bin') + ';' + (Join-Path $OldRoot 'libs') + ';' + $env:PATH } else { (Join-Path $homeNew 'libs') + ';' + (Join-Path $homeNew 'lib') + ';' + (Split-Path -Parent $exeNew) + ';' + $env:PATH }
    # 注意：`-replace` 写在方法调用实参里会被逗号拆成两个实参（今晚踩过），单独算一行
    $relPath = $file -replace '/', '\'
    $fileAbs = if ([IO.Path]::IsPathRooted($file)) { $file } else { [IO.Path]::Combine($Tree, $relPath) }
    for ($r = 1; $r -le $n; $r++) {
        if ($skipFanoutD -and $id -like 'D1*') { Note "跳过 $id（D 已判定超窗）"; break }
        $argv = @()
        $argv += ($threads -split '\s+' | Where-Object { $_ })
        $argv += ($extra   -split '\s+' | Where-Object { $_ })
        $argv += $fileAbs
        $argv += ($pass -split '\s+' | Where-Object { $_ })
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $exe
        foreach ($a in $argv) { $psi.ArgumentList.Add([string]$a) }
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $psi.WorkingDirectory = (Split-Path -Parent $exe)
        try { $psi.Environment['CAMEL_HOME'] = $homeDir } catch { }
        try { $psi.Environment['PATH'] = $legPath } catch { }
        $lb = Get-CpuPct
        $t0 = Get-Date
        $p = [System.Diagnostics.Process]::Start($psi)
        try { $p.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High } catch { }
        try { $p.ProcessorAffinity = [IntPtr]$mask } catch { }
        $o = $p.StandardOutput.ReadToEndAsync()
        $e = $p.StandardError.ReadToEndAsync()
        $ok = $p.WaitForExit($TimeoutSec * 1000)
        $wall = ((Get-Date) - $t0).TotalMilliseconds
        $cpu = ''
        if ($ok) { try { $cpu = [math]::Round($p.TotalProcessorTime.TotalMilliseconds, 1) } catch { } } else { try { $p.Kill($true) } catch { } }
        $text = $o.Result; $errText = $e.Result
        $la = Get-CpuPct
        $exit = if ($ok) { $p.ExitCode } else { 'timeout' }
        $rawFile = Join-Path $rawDir ("$id-r$r.txt")
        Set-Content -LiteralPath $rawFile -Value $text -Encoding utf8
        Set-Content -LiteralPath ([IO.Path]::ChangeExtension($rawFile, '.err.txt')) -Value $errText -Encoding utf8

        $own = ''
        $m = [regex]::Match($text, 'sort_seconds\s*\r?\n\s*([0-9.]+)')
        if ($m.Success) { $own = [double]$m.Groups[1].Value } else {
            $m = [regex]::Match($text, 'Mergesort completed in ([0-9.]+) seconds')
            if ($m.Success) { $own = [double]$m.Groups[1].Value }
        }
        # 逐值一致：取**数组行**（`[...]`）而不是固定的抬头行——抬头行每腿都一样，抓它等于没抓
        $keep = @($text -split "\r?\n" | Where-Object { $_.Trim() -match '^\[' } | Select-Object -First 2)
        if ($keep.Count -eq 0) { $keep = @($text -split "\r?\n" | Where-Object { $_.Trim() -ne '' -and $_ -notmatch 'seconds|elapsed=|timeit|^Layer ' } | Select-Object -First 2) }
        $digest = ''
        if ($keep.Count -gt 0) {
            $sha = [System.Security.Cryptography.SHA256]::Create()
            $bytes = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes(($keep -join "`n")))
            $digest = (-join ($bytes[0..7] | ForEach-Object { $_.ToString('X2') }))
        }
        $cow = if ($cpu -ne '' -and $wall -gt 0) { [math]::Round(($cpu / $wall), 2) } else { '' }
        $rows.Add((@($Tag, $id, $r, $own, [math]::Round($wall, 1), $cpu, $cow, $lb, $la, $exit, $digest, (Split-Path -Leaf $rawFile)) -join ','))
        Note ("$id r$r own=$own wall=$([math]::Round($wall,1)) cpu=$cpu exit=$exit digest=$digest")
        if ($exit -eq 'timeout') { Note "TIMEOUT $id r$r —— 这条腿剩下的次不再跑"; break }
        # A 块跑完就地判 D 会不会超窗：8e6 的 fanout 若 > 8 s，1e8 预估 > 3 min
        if ($id -like 'A4*' -and $own -is [double] -and $own -gt 8) { $skipFanoutD = $true; Note "D 判定超窗（8e6 fanout own=$own s > 8 s）→ 1e8 fanout 不跑，记'未测—预估超窗'" }
    }
}
$rows | Set-Content -LiteralPath $csv -Encoding utf8
Note ("wrote $csv")

$data = @(Import-Csv -LiteralPath $csv)
Write-Output ''
Write-Output '=== 中位（按腿）==='
function Med($a) { if ($a.Count -eq 0) { return '' }; $s = @($a | Sort-Object); if ($s.Count % 2 -eq 1) { return $s[[int](($s.Count - 1) / 2)] } else { return [math]::Round(($s[$s.Count / 2 - 1] + $s[$s.Count / 2]) / 2, 4) } }
foreach ($g in ($data | Group-Object -Property leg)) {
    $owns  = @($g.Group | ForEach-Object { $_.own_seconds } | Where-Object { $_ -ne '' } | ForEach-Object { [double]$_ })
    $walls = @($g.Group | ForEach-Object { [double]$_.wall_ms })
    $cows  = @($g.Group | ForEach-Object { $_.cpu_over_wall } | Where-Object { $_ -ne '' } | ForEach-Object { [double]$_ })
    Write-Output ('  ' + $g.Name.PadRight(24) + ' own_med=' + (Med $owns) + '  wall_med=' + (Med $walls) + '  cpu/wall_med=' + (Med $cows) + '  n=' + $g.Count)
}
Write-Output ''
Write-Output '=== data_digest（同档应唯一）==='
foreach ($g in ($data | Group-Object -Property data_digest)) {
    Write-Output ('  ' + $g.Name + '  x' + $g.Count + '  腿：' + (($g.Group | ForEach-Object { $_.leg } | Select-Object -Unique) -join ' '))
}