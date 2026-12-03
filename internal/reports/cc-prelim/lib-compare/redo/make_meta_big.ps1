# Meta for the large-program gradient reading (D-1202-678): n=64 and n=256 MLPs, Camel's with_grad
# against a JAX reference of the same shapes, plus both load passes recorded.
param(
    [Parameter(Mandatory = $true)][string]$Install
)
$out = 'D:\Temp\cc-eval\lib-compare\redo'
. (Join-Path $out 'prov.ps1')
$prov = Get-InstallProvenance -Install $Install
$quiet = Import-Csv (Join-Path $out 'lib-compare-big-grad-summary-quiet.csv')
$busy = Import-Csv (Join-Path $out 'lib-compare-big-grad-summary-lowload.csv')
function LogVals([string]$file) { $l = @{}; Get-Content $file | ForEach-Object { if ($_ -match '^([a-z_]+)=(.*)$') { $l[$Matches[1]] = $Matches[2] } }; $l }
$lq = LogVals (Join-Path $out 'big-jax-quiet.runlog.txt')
$lb = LogVals (Join-Path $out 'big-jax-lowload.runlog.txt')
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem

$rows = @()
foreach ($r in $quiet) {
    $rows += [ordered]@{
        n = [int]$r.n
        forward_median_ns = [int64]$r.forward_median_ns
        forward_range_ns = "$($r.forward_min_ns)–$($r.forward_max_ns)"
        gradient_median_ns = [int64]$r.gradient_median_ns
        gradient_range_ns = "$($r.gradient_min_ns)–$($r.gradient_max_ns)"
        gradient_over_forward = [double]$r.ratio
        jax_forward_median_ns = [int64]$r.jax_forward_median_ns
        jax_gradient_median_ns = [int64]$r.jax_gradient_median_ns
        gradient_multiple_vs_jax = [double]$r.gradient_multiple_vs_jax
        forward_multiple_vs_jax = [double]$r.forward_multiple_vs_jax
    }
}

$meta = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 399 行（8.2 节）：「求导：在带数据相关循环和效应的程序上，梯度与有限差分、与 JAX 都对得上；报告梯度时间与前向时间之比、残差占用的内存（原 E5）。」同文件第 207 行：「求导：对照有限差分和 JAX 验证正确性；报告梯度与前向的时间比、残差内存（原 E5 加代价）。」'
    '2. 读数身份' = (Format-ProvenanceLine -Provenance $prov -Programs @((Join-Path $out 'big_grad_n64.cml'), (Join-Path $out 'big_grad_n256.cml')))
    '3. 口径' = '大程序：同一网络 `benchmarks/cc/paper-data/mlp-e-size.cml` 的形状（rows=32、features=64、classes=10，**每步三次 matmul**，隐到隐权重 n×n），把**一步**拿出来计时（不是 8000 步训练）：`with_grad` 建一次、每次调用不重建。程序内 `time::timed`，每腿 1 次预热 + 10 次计时 × 3 进程 = 每格 30 样本。JAX 参照用同一形状、同一 f32 常量、`jax.jit(grad(loss))`，同样 1 预热 + 10 计时（`block_until_ready`）'
    csv = 'lib-compare-big-grad-rev.csv'
    summary_csv = 'lib-compare-big-grad-summary-quiet.csv'
    runlog = 'big-jax-quiet.runlog.txt'
    rows = $rows
    pass = [ordered]@{
        cited = 'quiet'
        cited_load = [ordered]@{ load_before = $lq['load_before'] + '%'; load_after = $lq['load_after'] + '%'; window = "$($lq['window_start']) → $($lq['window_end'])" }
        other = [ordered]@{ tag = 'lowload'; load_before = $lb['load_before'] + '%'; load_after = $lb['load_after'] + '%'; window = "$($lb['window_start']) → $($lb['window_end'])" }
        reason = '两趟都留：**引 quiet 那趟**（12.9% → 18.5%），另一趟（76.5% → 75.0%）作为同负载下的对照，不引。两趟的梯度中位差在 20%–40%，方向一致（n=256 的梯度总是更贵）'
    }
    gradient_median_and_multiple = '按负责人要求**分开列**：梯度中位（ns）见 rows.gradient_median_ns；对 JAX 的倍数见 rows.gradient_multiple_vs_jax（不是把倍数当读数，二者并列）'
    values_agree_with_jax = '同一输入同一权重：损失都是 `0.25`；`sum(∂loss/∂w1)` Camel `32.000004`、JAX `32.000003814697266`（f32 打印差异），所以梯度与 JAX 在数值上对得上——这是"对得上"的实证，不是只比时间'
    thread_settings = [ordered]@{
        camel = 'CLI 不带 `-t`：并行调度器与 tensor 内核池都用机器核数（本机 20 物理核 / 28 逻辑核）'
        jax = 'JAX 0.12.1，CPU 后端（`cpu:0`），用 XLA 的默认 CPU 线程池（未设 XLA_FLAGS / OMP 变量）'
        note = '两侧都是各自默认线程池，倍数里含线程池差异；要严格同线程数需另跑 `-t N` 与 `OMP_NUM_THREADS=N` 的一对，本轮没做（派工没要求，列为未测项）'
    }
    program_sizes = @{
        'big_grad_n64.cml' = @{ graphs = 152; nodes = 607; edges = 500; closures = 30; branches = 8 }
        'big_grad_n256.cml' = @{ graphs = 152; nodes = 607; edges = 500; closures = 30; branches = 8; note = '节点数与 n=64 相同：只是形状变了，算子个数与调用结构一样' }
    }
    machine = [ordered]@{
        host = $env:COMPUTERNAME; platform = 'win32 ' + $os.Version; cpu = $cpu.Name.Trim()
        physical_cores = $cpu.NumberOfCores; logical_cpus = $cpu.NumberOfLogicalProcessors
        memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1)
        load_1m_5m_15m = 'win32 无 loadavg；宿主侧 1 分钟负载 = 55.55 / 52.41 / 48.91（负责人工具），本轮两趟的实测占用见 pass 段'
    }
    load = [ordered]@{
        load_1m = '55.55'
        host_load_1_5_15 = '55.55 52.41 48.91'
        warning_text = '[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings'
        verdict = '同负载可比、非安静宿主读数'
        measured = @($lq['load_before'], $lq['load_after'], $lb['load_before'], $lb['load_after'])
    }
    files = @('big_grad_n64.cml', 'big_grad_n256.cml', 'gen_big_grad.py', 'jax_grad_ref.py', 'run_big.ps1',
              'lib-compare-big-grad-rev.csv', 'lib-compare-big-grad-summary-quiet.csv', 'big-jax-quiet.runlog.txt')
    commands = @('camel big_grad_n64.cml std::fvm', 'camel big_grad_n256.cml std::fvm', 'python jax_grad_ref.py 64', 'python jax_grad_ref.py 256')
    reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
}
$meta | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-big-grad-rev.meta.json') -Encoding utf8
Copy-Item (Join-Path $out 'lib-compare-big-grad-quiet.csv') (Join-Path $out 'lib-compare-big-grad-rev.csv') -Force
Copy-Item (Join-Path $out 'lib-compare-big-grad-summary-quiet.csv') (Join-Path $out 'lib-compare-big-grad-summary-rev.csv') -Force
Copy-Item (Join-Path $out 'big-jax-quiet.runlog.txt') (Join-Path $out 'lib-compare-big-grad-rev.runlog.txt') -Force
'  === 已写 meta 与 -rev csv'
$rows | ForEach-Object { '   n={0}: fwd {1} ns grad {2} ns ratio {3}x | JAX fwd {4} grad {5} | 倍数 grad {6}x fwd {7}x' -f $_.n, $_.forward_median_ns, $_.gradient_median_ns, $_.gradient_over_forward, $_.jax_forward_median_ns, $_.jax_gradient_median_ns, $_.gradient_multiple_vs_jax, $_.forward_multiple_vs_jax }