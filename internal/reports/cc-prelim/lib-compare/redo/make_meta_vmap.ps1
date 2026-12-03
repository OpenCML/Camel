# Meta for the re-done batching reading (vmap against the per-example loop).
$out = 'D:\Temp\cc-eval\lib-compare\redo'
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'
$rows = Import-Csv (Join-Path $out 'lib-compare-batching-redo.csv')
$log = Get-Content (Join-Path $out 'lib-compare-batching-redo.runlog.txt')

function Summarize($rows) {
    $rows | Group-Object shape | ForEach-Object {
        $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
        [ordered]@{ shape = $_.Name; n = $ns.Count; median = $ns[[int][math]::Floor($ns.Count / 2)]; min = $ns[0]; max = $ns[$ns.Count - 1] }
    }
}
$summary = Summarize $rows
$vmap = ($summary | Where-Object { $_.shape -like 'vmap*' })
$loop = ($summary | Where-Object { $_.shape -like 'loop*' })
$speedup = [math]::Round([double]$loop.median / [double]$vmap.median, 2)

$treeSha = (git -C 'D:\Projects\Camel' rev-parse HEAD).Trim()
$treeDirty = (git -C 'D:\Projects\Camel' status --porcelain=v1 -uall | Measure-Object).Count
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$binItem = Get-Item $exe
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$loadBefore = ($log | Where-Object { $_ -like 'load_before=*' } | Select-Object -First 1) -replace '^load_before=', ''
$loadAfter = ($log | Where-Object { $_ -like 'load_after=*' } | Select-Object -First 1) -replace '^load_after=', ''
$wStart = ($log | Where-Object { $_ -like 'window_start=*' } | Select-Object -First 1) -replace '^window_start=', ''
$wEnd = ($log | Where-Object { $_ -like 'window_end=*' } | Select-Object -First 1) -replace '^window_end=', ''
$consistency = $log | Where-Object { $_ -match 'CONSISTENCY' }

$path = Join-Path $out 'batch_vmap.cml'
$meta = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 21 行（1.1 节头条实验表）：「| RQ3 | 领域编译器变成库 | H3 用现成算子写一个事先没设计过的新变换 | 通用图操作确实通用 |」；第 525 行：「| 第 18、19、21 条 | vmap 是 reinterp 的一个实例；循环求导靠 split 逐轮保存残差；规则与编辑块都编译成原子算子 |」。被测程序：' + $path
    '2. 口径' = '同一输入 f32[1024, 8] 上，库的 vmap（`vmap(f)` = `reinterp<rulesets.vmap>(f)`，src/stdlib/transforms.cml:31）作用在逐例函数上一次，对逐例循环调用同一函数 1024 次；程序内 `time::timed` 包工作段，1 次预热 + 10 次计时 × 3 次进程；一致性与加速比同轮同机读出'
    csv = 'lib-compare-batching-redo.csv'
    what = '逐例函数 `one(x: f32[8]) => f32[8]`（三层逐元素行乘：x*x、a*a、b*c，c 是模块级 f32[8] 权重）分别以两种写法作用于全部 1024 行：`vmap(one)` 一次，或 `one(rows[i])` 的 fold 1024 次'
    units = 'ns（time::timed 返回整纳秒）'
    backend_and_tier = 'std::fvm release 构建（工作站现成二进制，不经构建宿）'
    summary_ns = $summary
    speedup = "loop 中位 / vmap 中位 = $($loop.median) / $($vmap.median) ns = ${speedup}x"
    consistency = [ordered]@{
        max_abs_diff = ($consistency | Where-Object { $_ -match 'max_abs_diff' } | Select-Object -First 1)
        basis = '逐元素：按行取 |vmap 行 − 循环行| 的行内最大，再对 1024 行取最大（8192 个元素全部参与），三次进程全为 0.000000000e+00'
        totals = ($consistency | Where-Object { $_ -match 'batch_sum' } | Select-Object -First 1)
        totals_note = '两个总和最后一位不同，是因为两边的求和路线不同（vmap 侧是矩阵整体归约，循环侧是 1024 个行和再累加），逐元素值逐位相同——这一格测的是逐元素一致，不看总和'
    }
    rule_set_note = 'vmap 规则集只带逐元素行算子（行乘等）；它不带 tensor:relu，也不带归约（探针分别得到 `READING_REFUSAL {"transform":"vmap","function":"with_relu","cause":"body","uri":"tensor:relu"}` 与归约同样被拒）。因此逐例函数只用规则集真正带的算子（行乘），不假装 relu/归约也能批。若要批一个带归约的逐例函数，现在会被拒——这一条写在这里是因为论文主张里"批处理"对应的正是这些逐例函数'
    per_example_work = '每例 3 次 8 宽行乘 = 24 次乘法；两种写法的每例工作量相同，差别只在批处理消掉的逐例调用与数组追加开销'
    reps = '3 次进程 × (1 次预热 + 10 次计时) = 每种写法 30 个计时样本；中位与范围取自这 30 个'
    tree = "$treeSha (D:\Projects\Camel HEAD；读时脏文件 $treeDirty 个)"
    binary = "$exe sha256=$binSha mtime=$($binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))"
    machine = [ordered]@{
        host = $env:COMPUTERNAME
        platform = 'win32 ' + $os.Version
        cpu = $cpu.Name.Trim()
        physical_cores = $cpu.NumberOfCores
        logical_cpus = $cpu.NumberOfLogicalProcessors
        memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1)
        load_1m_5m_15m = 'win32 无 loadavg，三值不可得'
    }
    window = "$wStart .. $wEnd"
    load = [ordered]@{ load_percentage_at_start = $loadBefore; load_percentage_at_end = $loadAfter; proxy = '\Processor(_Total)\% Processor Time，3 × 1 s 均值' }
    reading_class = 'prelim-not-quiet：工作站当时什么样就什么样，没有等静窗，读数不作废'
    commands = @('camel D:\Temp\cc-eval\lib-compare\redo\batch_vmap.cml std::fvm')
    files = @('batch_vmap.cml', 'gen_vmap2.py', 'probe_vmap_rules.cml', 'probe_row.cml', 'run_vmap.ps1', 'raw\vmap-run*.stdout.txt')
    driver = 'run_vmap.ps1（3 次进程，解析 BATCH_NS/LOOP_NS/CONSISTENCY 行）'
}
$meta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-batching-redo.meta.json') -Encoding utf8
$meta | ConvertTo-Json -Depth 8 | Select-String -Pattern 'speedup|max_abs_diff' | ForEach-Object { '   '+$_.Line.Trim() }