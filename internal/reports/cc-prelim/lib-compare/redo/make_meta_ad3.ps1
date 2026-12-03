# Meta for the re-done gradient reading.
$out = 'D:\Temp\cc-eval\lib-compare\redo'
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'
$rows = Import-Csv (Join-Path $out 'lib-compare-autodiff-redo.csv')
$log = Get-Content (Join-Path $out 'lib-compare-autodiff-redo.runlog.txt')

$summary = $rows | Group-Object program, leg | ForEach-Object {
    $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
    [ordered]@{ program = $_.Group[0].program; leg = $_.Group[0].leg; n = $ns.Count; median = $ns[[int][math]::Floor($ns.Count / 2)]; min = $ns[0]; max = $ns[$ns.Count - 1] }
}
$ratio = @()
foreach ($prog in @('P1', 'P2', 'P3')) {
    $f = ($summary | Where-Object { $_.program -eq $prog -and $_.leg -eq 'forward' })
    $g = ($summary | Where-Object { $_.program -eq $prog -and $_.leg -eq 'gradient' })
    $ratio += [ordered]@{ program = $prog; forward_median = $f.median; gradient_median = $g.median; ratio = [math]::Round([double]$g.median / [double]$f.median, 1) }
}

$treeSha = (git -C 'D:\Projects\Camel' rev-parse HEAD).Trim()
$treeDirty = (git -C 'D:\Projects\Camel' status --porcelain=v1 -uall | Measure-Object).Count
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$binItem = Get-Item $exe
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$lb = ($log | Where-Object { $_ -like 'load_before=*' } | Select-Object -First 1) -replace '^load_before=', ''
$la = ($log | Where-Object { $_ -like 'load_after=*' } | Select-Object -First 1) -replace '^load_after=', ''
$ws = ($log | Where-Object { $_ -like 'window_start=*' } | Select-Object -First 1) -replace '^window_start=', ''
$we = ($log | Where-Object { $_ -like 'window_end=*' } | Select-Object -First 1) -replace '^window_end=', ''

$meta = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 399 行（8.2 节）：「求导：在带数据相关循环和效应的程序上，梯度与有限差分、与 JAX 都对得上；报告梯度时间与前向时间之比、残差占用的内存（原 E5）。」同页第 207 行：「求导：对照有限差分和 JAX 验证正确性；报告梯度与前向的时间比、残差内存（原 E5 加代价）。」被测程序：' + (Join-Path $out 'ad_three.cml')
    '2. 口径' = '三个程序各自的前向与梯度都在程序内用 `time::timed` 计时（1 次预热 + 10 次计时 × 3 次进程）；梯度用**库**的 `with_grad`（`import { with_grad } from vjp`，vjp = transpose(split(jvp(f)))），不是 C++ 引擎模块 autodiff'
    csv = 'lib-compare-autodiff-redo.csv'
    programs = @(
        'P1  f(w) = sum(w*w)，w: f32[1024]（连续性保留的一条，单独看不是主张）',
        'P2  f(w) = sum(relu(X @ w))，X: f32[8,8] 固定量，w: f32[8,8]（matmul + relu 的张量程序）',
        'P3  f(w) = 轮数由数据读出的循环（rounds = 2 + int(w[0])，本次 rounds=5），每轮一个残差（数据相关循环，主张点名的那一类）')
    units = 'ns（time::timed 返回整纳秒）'
    summary_ns = $summary
    ratios = $ratio
    backend_and_tier = 'std::fvm release 构建（工作站现成二进制）'
    residual_memory = [ordered]@{
        status = '取不到（不是没查）'
        why = @(
            '本构建的 --time-phases 里 peak_rss_kb=0、alloc_shim=false，RSS 读数列不存在（`{"schema":1,...,"peak_rss_kb":0,"alloc_shim":false}`），所以图/运行时的分配量在进程外读不到',
            '程序内没有任何接口能读到存活分配：标准库里没有分配器计数（src/stdlib 下没有 memory/arena 模块的公开计数函数）；分配器 shim 是给 C++ 站点用的（remote 工具的 -Env CAMEL_ALLOCSHIM_SITES=a.cpp:12），不是程序可读的计数',
            'tiles::inspect 的 live_bytes 是设备池的读数（src/stdlib/tiles.cml:51-53），不是 fvm 宿主分配的，也不是 split 磁带的',
            'split 的磁带确实是每轮一个残差（src/stdlib/transforms/split_loop_cut.cpp:20-40 的 tape），但这一层没有把磁带字节数暴露成程序读数；readings 只有 READING_REFUSAL / LAW_APPLIED（src/stdlib/transforms/readings.h 头写明环境变量不是提问的方式）',
            '按负责人的口径，这一格不拿进程峰值 working set 冒充，写"取不到"并给出上面四条原因')
        rounds_read_out = 'P3 的程序自己报出轮数（rounds=5），所以"每轮一个残差、共 5 个"这一层可从程序读到；残差元组的字节数读不到，因为字段布局在这一层没有接口'
    }
    correctness_note = '本次没有重跑有限差分/JAX 对照（派工只要求时间与残差两格）；上一轮 f32/f64 有限差分残差读数仍留在 lib-compare-autodiff 的旧文件里，按口径标"作废·口径不符"，其数值不能用来支撑本主张'
    reps = '3 次进程 × (1 次预热 + 10 次计时) = 每个 (程序, 腿) 30 个样本；中位与范围取自这 30 个'
    tree = "$treeSha (D:\Projects\Camel HEAD；读时脏文件 $treeDirty 个)"
    binary = "$exe sha256=$binSha mtime=$($binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))"
    machine = [ordered]@{
        host = $env:COMPUTERNAME; platform = 'win32 ' + $os.Version; cpu = $cpu.Name.Trim()
        physical_cores = $cpu.NumberOfCores; logical_cpus = $cpu.NumberOfLogicalProcessors
        memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1); load_1m_5m_15m = 'win32 无 loadavg，三值不可得'
    }
    window = "$ws .. $we"
    load = [ordered]@{ load_percentage_at_start = $lb; load_percentage_at_end = $la; proxy = '\Processor(_Total)\% Processor Time，3 × 1 s 均值' }
    reading_class = 'prelim-not-quiet：工作站当时什么样就什么样，没有等静窗，读数不作废'
    commands = @('camel --time-phases=<raw>\ad3-runN.time-phases.txt D:\Temp\cc-eval\lib-compare\redo\ad_three.cml std::fvm')
    files = @('ad_three.cml', 'gen_ad3.py', 'probe_grad_three.cml', 'run_ad3.ps1', 'raw\ad3-run*.stdout.txt', 'raw\ad3-run*.time-phases.txt')
    driver = 'run_ad3.ps1（3 次进程，解析 Pn_FWD_NS / Pn_GRD_NS / 值行）'
}
$meta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-autodiff-redo.meta.json') -Encoding utf8
'  === 比值:'
$ratio | ForEach-Object { '   {0}: forward={1} ns  gradient={2} ns  ratio={3}x' -f $_.program, $_.forward_median, $_.gradient_median, $_.ratio }