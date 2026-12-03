# Meta writer for the four re-delivered batches (D-1202-685). Every number here comes from the shared
# reading installs; the csv files are copied to -rev names so nothing the lead already pushed is
# overwritten.
$out = 'D:\Temp\cc-eval\lib-compare\redo'
. (Join-Path $out 'prov.ps1')
$rel = Get-InstallProvenance -Install 'D:\Projects\Camel-wt\read-install\out\release-install'
$pro = Get-InstallProvenance -Install 'D:\Projects\Camel-wt\read-install\out\profile-install'
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$loadNow = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
    Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
$loadTxt = if ($null -eq $loadNow) { 'n/a' } else { [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $loadNow) }
$loadBlock = [ordered]@{
    load_1m = '55.55'
    host_load_1_5_15 = '55.55 52.41 48.91'
    warning_text = '[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings'
    verdict = '同负载可比、非安静宿主读数'
    cpu_time_percent_now = $loadTxt
}
$machine = [ordered]@{
    host = $env:COMPUTERNAME; platform = 'win32 ' + $os.Version; cpu = $cpu.Name.Trim()
    physical_cores = $cpu.NumberOfCores; logical_cpus = $cpu.NumberOfLogicalProcessors
    memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1)
    load_1m_5m_15m = 'win32 无 loadavg（phase_timer.cpp:275 的 peakRssKb 只在 Linux 读 /proc），宿主的 1 分钟负载由负责人用工具读：见 load 段'
}
# GRAPH_STATS measured once per program with `camel <prog> std::stats std::nop` on the reading install.
$sizes = [ordered]@{
    'ad_three.cml' = [ordered]@{ graphs = 175; nodes = 824; edges = 728; closures = 36; branches = 18; covers = 'P1/P2/P3 三个程序在同一文件里' }
    'batch_vmap.cml' = [ordered]@{ graphs = 131; nodes = 657; edges = 588; closures = 28; branches = 23; covers = 'batched 腿与逐例循环腿在同一文件里' }
    'quant_train.cml' = [ordered]@{ graphs = 151; nodes = 590; edges = 480; closures = 28; branches = 10; covers = '训练程序' }
    'quant_predict.cml' = [ordered]@{ graphs = 146; nodes = 519; edges = 391; closures = 26; branches = 9; covers = '第一趟：字面量特化 + 规则重写' }
    'quant_arg.cml' = [ordered]@{ graphs = 146; nodes = 519; edges = 391; closures = 26; branches = 9; covers = '第二趟：--arg 绑定 + 规则重写' }
    'res_p3_r3.cml' = [ordered]@{ graphs = 156; nodes = 618; edges = 497; closures = 29; branches = 16; covers = '残差阶梯的一个轮数（3/6/9/12 只差 w[0]）' }
}
$shapes = [ordered]@{
    'P1' = 'f(w) = sum(w*w)，w: f32[1024]；前向/梯度各 1 个标量输出'
    'P2' = 'f(w) = sum(relu(X @ w))，X: f32[8,8] 固定量，w: f32[8,8]'
    'P3' = '数据相关循环：rounds = 2 + int(w[0])（实测 5），每轮一个残差，w: f32[64]'
    'batch' = 'N=1024 行，每行 D=8 → K=10；vmap 一次调用 vs 逐例循环 1024 次；张量 f32[1024,8] → f32[1024,10]'
    'quant' = 'x f32[16,8] → h = relu(x @ w1 + b1)（w1 f32[8,16]）→ y = h @ w2 + b2（w2 f32[16,4]）；留出输入 f64[16,8] → 输出 f64[16,4]'
    'residual' = 'w: f32[64]，轮数 3/6/9/12（w[0] = rounds − 2）；tape 腿与只前向的对照腿'
}
$identity = (Format-ProvenanceLine -Provenance $rel -Programs @((Join-Path $out 'ad_three.cml')))
$identityP = (Format-ProvenanceLine -Provenance $pro -Programs @((Join-Path $out 'res_p3_r3.cml')))

function Summary([string]$csv, [string]$legFwd, [string]$legGrd) {
    $rows = Import-Csv (Join-Path $out $csv)
    $res = @()
    foreach ($prog in @('P1', 'P2', 'P3')) {
        $f = $rows | Where-Object { $_.program -eq $prog -and $_.leg -eq $legFwd } | ForEach-Object { [int]$_.ns } | Sort-Object
        $g = $rows | Where-Object { $_.program -eq $prog -and $_.leg -eq $legGrd } | ForEach-Object { [int]$_.ns } | Sort-Object
        $res += [ordered]@{
            program = $prog
            shape = $shapes[$prog]
            forward_ns = [ordered]@{ n = $f.Count; median = $f[[int][math]::Floor($f.Count / 2)]; min = $f[0]; max = $f[$f.Count - 1] }
            gradient_ns = [ordered]@{ n = $g.Count; median = $g[[int][math]::Floor($g.Count / 2)]; min = $g[0]; max = $g[$g.Count - 1] }
            ratio = [math]::Round([double]$g[[int][math]::Floor($g.Count / 2)] / [double]$f[[int][math]::Floor($f.Count / 2)], 1)
        }
    }
    $res
}

function Load-Log([string]$file) {
    $l = @{}
    if (Test-Path $file) { Get-Content $file | ForEach-Object { if ($_ -match '^([a-z_]+)=(.*)$') { $l[$Matches[1]] = $Matches[2] } } }
    $l
}

# ---- ① 时间：两趟 ------------------------------------------------------------------------------
$passA = Summary 'lib-compare-autodiff-redo.csv' 'forward' 'gradient'
$passB = Summary 'lib-compare-autodiff-redo-lowload.csv' 'forward' 'gradient'
$logA = Load-Log (Join-Path $out 'lib-compare-autodiff-redo.runlog.txt')
$logB = Load-Log (Join-Path $out 'lib-compare-autodiff-redo-lowload.runlog.txt')

function AdMeta($title, $summary, $log, $loadNote, $csv, $runlog, $tag) {
    [ordered]@{
        '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 399 行（8.2 节）：「求导：在带数据相关循环和效应的程序上，梯度与有限差分、与 JAX 都对得上；报告梯度时间与前向时间之比、残差占用的内存（原 E5）。」同文件第 207 行：「求导：对照有限差分和 JAX 验证正确性；报告梯度与前向的时间比、残差内存（原 E5 加代价）。」'
        '2. 读数身份' = $identity
        '3. 口径' = '前向与梯度都在**程序内**用 `time::timed` 计时（1 次预热 + 10 次计时 × 3 次进程 = 每格 30 样本）；梯度用**库**的 `with_grad`（`import { with_grad } from vjp`，vjp = transpose(split(jvp(f)))），不是 C++ 引擎模块 autodiff。程序跑 `camel --time-phases=<raw> ad_three.cml std::fvm`'
        csv = $csv
        runlog = $runlog
        pass = $title
        load = [ordered]@{
            load_1m = '55.55'
            host_load_1_5_15 = '55.55 52.41 48.91'
            warning_text = '[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings'
            verdict = '同负载可比、非安静宿主读数'
            measured_load_before = $log['load_before']
            measured_window_start = $log['window_start']
            note = $loadNote
        }
        program_sizes = $sizes
        shapes = $shapes
        summary_ns = $summary
        reps = '3 次进程 × (1 次预热 + 10 次计时)'
        residual = '残差字节单独一批（② 批）：profile 二进制 + `std::profile gc_stats=1 block_trace=true`，每轮 256 B、1 块/轮、前向对照 0；见 `lib-compare-residual-redo-rev.meta.json`'
        machine = $machine
        files = @('ad_three.cml', 'gen_ad3.py', 'run_ad3.ps1', 'prov.ps1')
        reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
        round = $tag
    }
}

$metaA = AdMeta '第一趟：宿主负载高（100%）' $passA $logA `
    '机器负载 100% 时取；它的比值与低负载那趟有差，差几乎全在前向腿上（前向只有几微秒，抖动的绝对值相同而分母小）。两趟都留，不合并' `
    'lib-compare-autodiff-redo.csv' 'lib-compare-autodiff-redo.runlog.txt' 'redo-100%'
$metaA | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-autodiff-redo-rev.meta.json') -Encoding utf8
Copy-Item (Join-Path $out 'lib-compare-autodiff-redo.csv') (Join-Path $out 'lib-compare-autodiff-redo-rev.csv') -Force

$metaB = AdMeta '第二趟：同一安装、负载低的一趟（37.2%）' $passB $logB `
    '同一二进制、同一程序，宿主负载 37.2% 时取；与第一趟并列，不替换。两趟的中位梯度时间接近（1060→1245 / 1734→1745 / 3000→2946 µs），比值的变化主要来自前向腿的抖动' `
    'lib-compare-autodiff-redo-lowload.csv' 'lib-compare-autodiff-redo-lowload.runlog.txt' 'redo-lowload-37%'
$metaB | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-autodiff-redo-rev-lowload.meta.json') -Encoding utf8
Copy-Item (Join-Path $out 'lib-compare-autodiff-redo-lowload.csv') (Join-Path $out 'lib-compare-autodiff-redo-rev-lowload.csv') -Force
Copy-Item (Join-Path $out 'lib-compare-autodiff-redo-lowload.runlog.txt') (Join-Path $out 'lib-compare-autodiff-redo-rev-lowload.runlog.txt') -Force

# ---- ② 残差 ------------------------------------------------------------------------------------
$ladP = Load-Log (Join-Path $out 'residual-profile.runlog.txt')
$ladR = Load-Log (Join-Path $out 'residual-release.runlog.txt')
$rowsP = Import-Csv (Join-Path $out 'lib-compare-residual-redo-profile.csv')
$rowsR = Import-Csv (Join-Path $out 'lib-compare-residual-redo-release.csv')
function Ladder($rows) {
    $t = @($rows | Where-Object { $_.leg -eq 'tape' } | Sort-Object { [int]$_.rounds })
    $f = @($rows | Where-Object { $_.leg -eq 'forward-only' } | Sort-Object { [int]$_.rounds })
    [ordered]@{
        tape = @($t | ForEach-Object { [ordered]@{ rounds = [int]$_.rounds; live_blocks = [int64]$_.live_blocks; live_bytes = [int64]$_.live_bytes } })
        forward_only = @($f | ForEach-Object { [ordered]@{ rounds = [int]$_.rounds; live_blocks = [int64]$_.live_blocks; live_bytes = [int64]$_.live_bytes } })
        bytes_per_round = ([int64]$t[-1].live_bytes - [int64]$t[0].live_bytes) / ([int]$t[-1].rounds - [int]$t[0].rounds)
        blocks_per_round = ([int64]$t[-1].live_blocks - [int64]$t[0].live_blocks) / ([int]$t[-1].rounds - [int]$t[0].rounds)
    }
}
$metaR = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 399 行（8.2 节）：「求导：在带数据相关循环和效应的程序上，梯度与有限差分、与 JAX 都对得上；报告梯度时间与前向时间之比、残差占用的内存（原 E5）。」（残差内存那格）'
    '2. 读数身份（正式：profile）' = $identityP
    '2b. 读数身份（交叉核对：Release）' = $identity
    '3. 口径' = '四个程序 `res_p3_r{3,6,9,12}.cml` 各跑一次 `with_grad`，带 `std::profile gc_stats=1 block_trace=true report=false`；四个对照 `resfwd_p3_r{3,6,9,12}.cml` 跑同一循环的**前向、无磁带**。存活块字节随轮数线性增长、对照组为 0，所以增长归给 split 的磁带；每轮的量由四点差分取得'
    measurement = '可测：allocator 自己的存活块计数（正式读数在 profile 二进制上，Release 那份只做交叉核对）'
    installs = [ordered]@{
        profile = [ordered]@{ install = $pro.install; camel_exe_sha256 = $pro.binary_sha256; libcamel_sha256 = $pro.libcamel_sha256; config = $pro.config; built_at = $pro.built_at }
        release = [ordered]@{ install = $rel.install; camel_exe_sha256 = $rel.binary_sha256; libcamel_sha256 = $rel.libcamel_sha256; config = $rel.config; built_at = $rel.built_at }
    }
    runlog_evidence = [ordered]@{
        profile = $ladP
        release = $ladR
        note = '两份 runlog 的 `install=` 与 `binary=… sha256=… libcamel=…` 行就是"两趟都由共享安装产生"的证据；旧二进制的 runlog（`residual.runlog.txt`）已删除，不在盘上'
    }
    ladder_profile = (Ladder $rowsP)
    ladder_release_cross_check = (Ladder $rowsR)
    verdict = 'profile 与 Release 两趟逐字节相同：1040/1808/2576/3344 B，块 6/9/12/15 ⇒ 每轮 256 B、1 块；前向对照四个轮数 0 B / 0 块'
    sources = @(
        '`[camel] blocks: live=<块数> bytes=<存活字节> peak=<字节峰值> created= freed=` — `src/kernel/core/mm/mm.cpp:463 reportBlockUsage`，数据来自 `mm::blockBytesLive / blockLiveCount / blockBytesPeak`（`src/kernel/core/mm/block.cpp:248-252`）',
        '`[camel] blocks-at-peak: size=<KB> blocks=<n> bytes=<n>` — `block_trace=true` 时按大小类给出存活块的峰值分布（`block.cpp:50-90`、`block.cpp:264-300`）',
        '开关 `std::profile gc_stats=1 block_trace=true`（`src/stdlib/std.cml:125,138`、`docs/cli.md` 的 `std::profile` 行）')
    why_it_was_called_unavailable = '之前取不到是因为找错了量具（进程 RSS 与 `READING_*`）：`src/kernel/utils/phase_timer.cpp:275` 的 `peakRssKb()` 只在 `__linux__` 读 `/proc/self/status`，Windows 上 `return 0`（"0 where it cannot be read"），且 `src` 下 `READING_*` 只有 `READING_REFUSAL` 一个读数名；**量具其实在 allocator 读数里**'
    limits = '进程 block 空间的存活字节，含固定开销；每轮的量由四点线性差分取得；256 B 是"每轮残差元组的块字节"，不是单个标量的 4 B'
    load = $loadBlock
    machine = $machine
    files = @('res_p3_r{3,6,9,12}.cml', 'resfwd_p3_r{3,6,9,12}.cml', 'gen_res_probe.py', 'run_res.ps1',
              'lib-compare-residual-redo-rev-profile.csv', 'lib-compare-residual-redo-rev-release.csv',
              'residual-profile.runlog.txt', 'residual-release.runlog.txt')
    commands = @('camel res_p3_r{3,6,9,12}.cml std::profile gc_stats=1 block_trace=true report=false std::fvm',
                 'camel resfwd_p3_r{3,6,9,12}.cml std::profile gc_stats=1 block_trace=true report=false std::fvm')
    reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
}
$metaR | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-residual-redo-rev.meta.json') -Encoding utf8
Copy-Item (Join-Path $out 'lib-compare-residual-redo-profile.csv') (Join-Path $out 'lib-compare-residual-redo-rev-profile.csv') -Force
Copy-Item (Join-Path $out 'lib-compare-residual-redo-release.csv') (Join-Path $out 'lib-compare-residual-redo-rev-release.csv') -Force

# ---- ③ 批处理 ----------------------------------------------------------------------------------
$b = Import-Csv (Join-Path $out 'lib-compare-batching-redo.csv')
$bf = @($b | Where-Object { $_.shape -like 'vmap*' } | ForEach-Object { [int]$_.ns } | Sort-Object)
$bl = @($b | Where-Object { $_.shape -like 'loop*' } | ForEach-Object { [int]$_.ns } | Sort-Object)
$blog = Load-Log (Join-Path $out 'lib-compare-batching-redo.runlog.txt')
$metaB2 = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 524-525 行：「| 第 18、19、21 条 | vmap 是 reinterp 的一个实例；循环求导靠 split 逐轮保存残差；规则与编辑块都编译成原子算子 |」；批处理作为"领域编译器变成库"的库用法，见第 386 行：「一张小图，并排列出三条规则：一条代数优化规则、一条导数规则、一条量化规则。」'
    '2. 读数身份' = (Format-ProvenanceLine -Provenance $rel -Programs @((Join-Path $out 'batch_vmap.cml')))
    '3. 口径' = '`vmap` 是库的 `reinterp<rulesets.vmap>`（`src/stdlib/transforms.cml:31`），不是循环展开也不是手写向量化：同一输入 `f32[1024,8]`，一次 `batched(rows)` vs 逐例调用 1024 次；两边都返回值并逐元素比 `max_abs_diff`；计时是程序内 `time::timed`，1 预热 + 10 计时 × 3 进程'
    csv = 'lib-compare-batching-redo-rev.csv'
    runlog = 'lib-compare-batching-redo.runlog.txt'
    program_sizes = @{ 'batch_vmap.cml' = $sizes['batch_vmap.cml'] }
    shapes = @{ batch = $shapes['batch'] }
    n = 1024; d = 8; k = 10
    vmap_ns = [ordered]@{ n = $bf.Count; median = $bf[[int][math]::Floor($bf.Count / 2)]; min = $bf[0]; max = $bf[$bf.Count - 1] }
    loop_ns = [ordered]@{ n = $bl.Count; median = $bl[[int][math]::Floor($bl.Count / 2)]; min = $bl[0]; max = $bl[$bl.Count - 1] }
    speedup = [math]::Round([double]$bl[[int][math]::Floor($bl.Count / 2)] / [double]$bf[[int][math]::Floor($bf.Count / 2)], 2)
    consistency = '三次进程都打印 `CONSISTENCY max_abs_diff=0.000000000e+00`；8192 个元素全参与比较（逐元素差的折叠最大值）'
    note = '这一批是**重跑**：先前 14.36× 那批取自旧二进制；现在 ①②③ 四格同源同一个 `out\release-install`（camel.exe 49059bff… / libcamel aa5f529e…）'
    load = $loadBlock
    machine = $machine
    files = @('batch_vmap.cml', 'gen_vmap2.py', 'run_vmap.ps1')
    commands = @('camel batch_vmap.cml std::fvm')
    reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
}
$metaB2 | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-batching-redo-rev.meta.json') -Encoding utf8
Copy-Item (Join-Path $out 'lib-compare-batching-redo.csv') (Join-Path $out 'lib-compare-batching-redo-rev.csv') -Force
Copy-Item (Join-Path $out 'lib-compare-batching-redo.runlog.txt') (Join-Path $out 'lib-compare-batching-redo-rev.runlog.txt') -Force

'  === 已写四份 meta:'
Get-ChildItem $out -Filter '*-rev*.meta.json' | ForEach-Object { '   {0,-52} {1} B' -f $_.Name, $_.Length }
'  === ① 两趟的比值:'
$passA | ForEach-Object { '   A {0}: {1} ns / {2} ns = {3}x' -f $_.program, $_.forward_ns.median, $_.gradient_ns.median, $_.ratio }
$passB | ForEach-Object { '   B {0}: {1} ns / {2} ns = {3}x' -f $_.program, $_.forward_ns.median, $_.gradient_ns.median, $_.ratio }
'  === ③ 批处理: vmap={0} ns loop={1} ns speedup={2}x' -f $bf[[int][math]::Floor($bf.Count/2)], $bl[[int][math]::Floor($bl.Count/2)], [math]::Round([double]$bl[[int][math]::Floor($bl.Count/2)]/[double]$bf[[int][math]::Floor($bf.Count/2)],2)

# ---- ④ 量化第二趟：--arg 绑定 ------------------------------------------------------------------
$argRows = Import-Csv (Join-Path $out 'lib-compare-quantization-arg-rev.csv')
$wallSave = ($argRows | Where-Object { $_.row -eq 'wall-save-params' }).note
$wallConst = ($argRows | Where-Object { $_.row -eq 'wall-is-constant' }).note
$routeNote = ($argRows | Where-Object { $_.row -eq 'route' }).note
$metaQ = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 208 行（RQ3 节）：「量化精度符合规格（原 C4）；导出 ONNX 结果一致，含带控制流的程序（原 E6）。」流程句在同文件第 50 行：「**训练后特化**：把训练好的 `w` 绑进 `predict<w>`，然后做常量折叠、量化，交给 ONNX Runtime；」，规则集写作在第 386 行'
    '2. 读数身份' = (Format-ProvenanceLine -Provenance $rel -Programs @((Join-Path $out 'quant_train.cml'), (Join-Path $out 'quant_arg.cml')))
    '3. 口径' = '第二趟：Lang 训练（`vjp` 的 `with_grad` + `nn` 的 `sgd`，300 步）→ 训练权重写成 `.npy` → `camel --arg w1=… --arg b1=… --arg w2=… --arg b2=… quant_arg.cml std::opt std::fvm`（`--arg` = 偏应用：值在第一趟 pass 之前成为入口图常量，`std::opt` 先特化折叠，再由程序内的 `rewrite` 的 `run<[matmul_int8]>` 重写）。第一趟（字面量特化）的 csv 是 `lib-compare-quantization-redo.csv`'
    csv = 'lib-compare-quantization-arg-rev.csv'
    rows = $argRows
    program_sizes = @{ 'quant_train.cml' = $sizes['quant_train.cml']; 'quant_arg.cml' = $sizes['quant_arg.cml']; 'quant_predict.cml' = $sizes['quant_predict.cml'] }
    shapes = @{ quant = $shapes['quant'] }
    outcome = '**走不通**：`--arg` 绑定本身成功（float64 的 .npy 能绑、入口图里成为常量），但规则 `matmul_int8` 的 `when is_constant(w)` 看的是**被重写函数体里那个节点**；权重经 `with <m: Mlp>` 参数送进去时，matmul 的权重操作数是参数读取节点，不是常量节点 ⇒ `rewrites=0`，量化后的输出与参考**逐位相同**'
    wall_steps = @(
        [ordered]@{ step = '1. 训练并保存权重'; what = '训练照旧（300 步，损失 0.19900893 → 0.026208127）；`nn::save_params` 为 f32 张量写 f32 的 .npy'; result = '成功（写 w1/b1/w2/b2 四个 .npy）' }
        [ordered]@{ step = '2. 用 save_params 的 .npy 直接绑定'; what = '`--arg w1=…/w1.npy` 绑到 `main(w1: float[8,16], …)`'; result = '**失败**：' + $wallSave; raw = 'RuntimeDiag::EntryArgumentInvalid: Cannot bind the argument ''w1'' of ''main'': conversion to ''float[8, 16]'' failed: the array has element type f32.' }
        [ordered]@{ step = '3. 把权重写成 float64 的 .npy 再绑'; what = '规则声明是 `float[...]`（f64），所以权重按 f64 落盘（数值是训练出的 f32 值加宽）'; result = '成功：绑定通过，程序跑通并打印 REF / QUANT / REWRITES' }
        [ordered]@{ step = '4. 让规则看到常量权重'; what = '`with <m: Mlp>` 把权重送进被重写函数，前面加 `std::opt` 特化折叠'; result = '**失败**：' + $wallConst }
    )
    evidence = [ordered]@{
        route_line = $routeNote
        probe_literal_bound_with_param = 'probe_with_const.cml：权重在 main 里是字面量、经 `with` 参数进函数 ⇒ `WITH_PARAM rewrites=0`，ref 与 quant 逐位相同（[[2.85, 5.15], [6.525, 10.475…]]）'
        probe_arg_bound_with_param = 'probe_arg_const.cml：权重经 `--arg` 绑到 main 的参数再经 `with` 参数进函数 ⇒ 带与不带 `std::opt` 都是 `ARG rewrites=0`'
        rule_source = 'src/stdlib/rulesets/int8.cml:70-72 `export rule matmul_int8(x: float[...], w: float[...]) when is_constant(w)`；`is_constant` 在 `src/stdlib/graph.cml:309`「Whether the node is a constant of the graph」'
        first_route_for_contrast = '同一棵树上权重写在函数体里的字面量 ⇒ `run<[matmul_int8]>` 的 `rewrites=2`（第一趟 csv）—— 差别只在权重是"函数体里的字面量"还是"参数读出的节点"'
    }
    first_route_numbers = '第一趟（字面量特化）：权重误差占 s/2 0.997578 / 0.988409；输出 max_abs=2.914610386e-03、相对 max|y| 3.529737053e-03。第二趟**不做量化**，所以不给"误差很小"这类数——那是第一趟的数，不能拿来充（`rewrites=0` 时 quant 与 ref 逐位相同，差 0 只说明没量化）'
    load = $loadBlock
    machine = $machine
    files = @('quant_train.cml', 'quant_arg.cml', 'quant_save.cml', 'gen_quant_arg.py', 'quant_arg_stage.py', 'mknpy.py',
              'probe_with_const.cml', 'probe_arg_const.cml', 'weights-arg/', 'weights-arg64/')
    commands = @(
        'camel quant_train.cml std::fvm',
        'camel --arg w1=weights-arg64/w1.npy --arg b1=… --arg w2=… --arg b2=… quant_arg.cml std::opt std::fvm',
        'camel --arg w1=weights-arg/w1.npy … quant_arg.cml std::fvm   // 这一步是墙：f32 .npy 绑不进 float 参数')
    reading_class = 'route-report（不是读数：第二趟走不通，报的是哪一步 + 原始错误）'
}
$metaQ | ConvertTo-Json -Depth 12 | Set-Content (Join-Path $out 'lib-compare-quantization-arg-rev.meta.json') -Encoding utf8
'  === ④ meta 已写'
'  走不通的两步：'
$metaQ.wall_steps | ForEach-Object { '   {0} → {1}' -f $_.step, ([string]$_.result).Substring(0, [Math]::Min(100, ([string]$_.result).Length)) }
'  === ③ 批处理: vmap={0} ns loop={1} ns speedup={2}x' -f $b2v.median, $b2l.median, $b2s
