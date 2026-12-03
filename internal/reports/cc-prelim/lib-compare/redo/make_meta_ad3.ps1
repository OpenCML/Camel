# Meta for the gradient reading (times on the Release reading install; residual bytes on the profile
# binary of the same tree, with the Release run as cross-check).
param(
    [Parameter(Mandatory = $true)][string]$Install,
    [Parameter(Mandatory = $true)][string]$ProfileInstall
)
$out = 'D:\Temp\cc-eval\lib-compare\redo'
. (Join-Path $out 'prov.ps1')
$prov = Get-InstallProvenance -Install $Install
$provP = Get-InstallProvenance -Install $ProfileInstall
$rows = Import-Csv (Join-Path $out 'lib-compare-autodiff-redo.csv')

$summary = $rows | Group-Object program, leg | ForEach-Object {
    $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
    [ordered]@{ program = $_.Group[0].program; leg = $_.Group[0].leg; n = $ns.Count; median = $ns[[int][math]::Floor($ns.Count / 2)]; min = $ns[0]; max = $ns[$ns.Count - 1] }
}
$ratios = @()
foreach ($prog in @('P1', 'P2', 'P3')) {
    $f = ($summary | Where-Object { $_.program -eq $prog -and $_.leg -eq 'forward' })
    $g = ($summary | Where-Object { $_.program -eq $prog -and $_.leg -eq 'gradient' })
    $ratios += [ordered]@{ program = $prog; forward_median = $f.median; gradient_median = $g.median; ratio = [math]::Round([double]$g.median / [double]$f.median, 1) }
}

function Read-Ladder([string]$file) {
    if (-not (Test-Path $file)) { return $null }
    $lines = Get-Content $file
    $tape = @(); $fwd = @()
    foreach ($l in $lines) {
        if ($l -match '^(res_p3_r(\d+)|resfwd_p3_r(\d+)): rounds=(\d+) live_blocks=(\d+) live_bytes=(\d+) peak=(\d+) exit=(\d+)$') {
            $entry = [ordered]@{ rounds = [int]$Matches[4]; live_blocks = [int64]$Matches[5]; live_bytes = [int64]$Matches[6]; peak_bytes = [int64]$Matches[7] }
            if ($Matches[1] -like 'res_p3_*') { $tape += $entry } else { $fwd += $entry }
        }
    }
    [ordered]@{ tape = $tape; forward_only = $fwd; source = $file }
}
$ladderProfile = Read-Ladder (Join-Path $out 'residual-profile.runlog.txt')
$ladderRelease = Read-Ladder (Join-Path $out 'residual-release.runlog.txt')

function Per-Round($ladder) {
    if ($null -eq $ladder -or $ladder.tape.Count -lt 2) { return $null }
    $a = $ladder.tape[0]; $b = $ladder.tape[$ladder.tape.Count - 1]
    [ordered]@{
        bytes_per_round = ($b.live_bytes - $a.live_bytes) / ($b.rounds - $a.rounds)
        blocks_per_round = ($b.live_blocks - $a.live_blocks) / ($b.rounds - $a.rounds)
    }
}

$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$loadNow = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
    Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
$loadTxt = if ($null -eq $loadNow) { 'n/a' } else { [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $loadNow) }

$meta = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 399 行（8.2 节）：「求导：在带数据相关循环和效应的程序上，梯度与有限差分、与 JAX 都对得上；报告梯度时间与前向时间之比、残差占用的内存（原 E5）。」同文件第 207 行：「求导：对照有限差分和 JAX 验证正确性；报告梯度与前向的时间比、残差内存（原 E5 加代价）。」'
    '2. 读数身份（时间）' = (Format-ProvenanceLine -Provenance $prov -Programs @((Join-Path $out 'ad_three.cml')))
    '2b. 读数身份（残差）' = (Format-ProvenanceLine -Provenance $provP -Programs @((Join-Path $out 'res_p3_r3.cml'), (Join-Path $out 'res_p3_r6.cml'), (Join-Path $out 'res_p3_r9.cml'), (Join-Path $out 'res_p3_r12.cml')))
    '3. 口径' = '前向与梯度都在程序内用 `time::timed` 计时（1 次预热 + 10 次计时 × 3 次进程）；梯度用**库**的 `with_grad`（`import { with_grad } from vjp`，vjp = transpose(split(jvp(f)))），不是 C++ 引擎模块 autodiff。残差字节用 allocator 自己的存活块计数：`std::profile gc_stats=1 block_trace=true`，四个轮数做差分、前向腿做对照'
    csv = 'lib-compare-autodiff-redo.csv'
    programs = @(
        'P1  f(w) = sum(w*w)，w: f32[1024]',
        'P2  f(w) = sum(relu(X @ w))，X: f32[8,8] 固定量，w: f32[8,8]',
        'P3  f(w) = 轮数由数据读出的循环（rounds = 2 + int(w[0])，本次 rounds=5），每轮一个残差，w: f32[64]')
    units = 'ns（time::timed 返回整纳秒）'
    summary_ns = $summary
    ratios = $ratios
    residual = [ordered]@{
        measurement = '可测：allocator 自己的存活块计数'
        method = '四个程序 `res_p3_r{3,6,9,12}.cml`（只改 w[0] 使轮数 = 3/6/9/12，其余完全相同）各跑一次 `with_grad`，带 `std::profile gc_stats=1 block_trace=true report=false`；四个对照 `resfwd_p3_r{3,6,9,12}.cml` 跑同一循环的前向、没有磁带。存活块字节随轮数线性增长、对照组为 0，所以增长归给 split 的磁带，而不是循环自身的分配'
        ladder_profile = $ladderProfile
        ladder_release_cross_check = $ladderRelease
        per_round_profile = (Per-Round $ladderProfile)
        per_round_release_cross_check = (Per-Round $ladderRelease)
        sources = @(
            '`[camel] blocks: live=<块数> bytes=<存活字节> peak=<字节峰值> created= freed=` — `src/kernel/core/mm/mm.cpp:463 reportBlockUsage`，数据来自 `mm::blockBytesLive / blockLiveCount / blockBytesPeak`（`src/kernel/core/mm/block.cpp:248-252`）',
            '`[camel] blocks-at-peak: size=<KB> blocks=<n> bytes=<n>` — `block_trace=true` 时按大小类给出存活块在峰值处的分布（`block.cpp:50-90`、`block.cpp:264-300`）',
            '打开方式：`std::profile gc_stats=1 block_trace=true`（pass 参数；`src/stdlib/std.cml:125,138`、`docs/cli.md` 的 `std::profile` 行）')
        conclusion = '之前取不到是因为找错了量具（进程 RSS 与 `READING_*`）：`phase_timer.cpp:275` 的 `peakRssKb()` 只在 Linux 读 `/proc/self/status`，Windows 上 `return 0`（"0 where it cannot be read"），且 `src` 下 `READING_*` 只有 `READING_REFUSAL` 一个读数名；**量具其实在 allocator 读数里**，profile 构建与 Release 都能打印'
        limits = '这是进程级 block 空间的存活字节，含固定开销；每轮的量由差分取得（四个轮数线性，斜率即每轮）。本程序的残差元组里还有捕获值与轮索引，故 256 B/轮是"每轮残差的块字节"，不是单个标量的 4 B'
    }
    load = [ordered]@{
        load_1m = '55.55'
        load_1m_source = '负责人实测；本机 win32 无 loadavg，`[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings` 为工具告警原文'
        verdict = '同负载可比、非安静宿主读数'
        cpu_time_percent_now = $loadTxt
    }
    machine = [ordered]@{
        host = $env:COMPUTERNAME; platform = 'win32 ' + $os.Version; cpu = $cpu.Name.Trim()
        physical_cores = $cpu.NumberOfCores; logical_cpus = $cpu.NumberOfLogicalProcessors
        memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1); load_1m_5m_15m = 'win32 无 loadavg；见 load 段'
    }
    correctness_note = '本轮没有重跑有限差分/JAX 对照（派工只要"时间 + 残差"两格）；旧口径的有限差分数值在 `void-old-binary\`，不得引用'
    reps = '3 次进程 × (1 次预热 + 10 次计时) = 每个 (程序, 腿) 30 个样本'
    commands = @(
        "camel --time-phases=<raw>\release-ad3-runN.time-phases.txt <out>\ad_three.cml std::fvm",
        "camel <out>\res_p3_r{3,6,9,12}.cml std::profile gc_stats=1 block_trace=true report=false std::fvm")
    files = @('ad_three.cml', 'gen_ad3.py', 'res_p3_r*.cml', 'resfwd_p3_r*.cml', 'gen_res_probe.py', 'run_ad3.ps1', 'run_res.ps1', 'residual-profile.runlog.txt', 'residual-release.runlog.txt')
    reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
}
$meta | ConvertTo-Json -Depth 10 | Set-Content (Join-Path $out 'lib-compare-autodiff-redo.meta.json') -Encoding utf8
'  === 比值:'
$ratios | ForEach-Object { '   {0}: forward={1} ns gradient={2} ns ratio={3}x' -f $_.program, $_.forward_median, $_.gradient_median, $_.ratio }
'  === 残差（profile）:'
$pr = Per-Round $ladderProfile
if ($pr) { '   {0} B/轮, {1} 块/轮' -f $pr.bytes_per_round, $pr.blocks_per_round } else { '   profile 阶梯还没读到' }