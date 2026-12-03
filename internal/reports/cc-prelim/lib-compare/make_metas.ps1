# Metas for the autodiff and batching batches. Re-reads the csv and the runlogs and writes both.
$out = 'D:\Temp\cc-eval\lib-compare'
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'

function Summarize($rows) {
    $rows | Group-Object group | ForEach-Object {
        $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
        [ordered]@{
            group  = $_.Name
            n      = $ns.Count
            median = $ns[[int][math]::Floor($ns.Count / 2)]
            min    = $ns[0]
            max    = $ns[$ns.Count - 1]
        }
    }
}

$treeSha = (git -C 'D:\Projects\Camel' rev-parse HEAD).Trim()
$treeDirty = (git -C 'D:\Projects\Camel' status --porcelain=v1 -uall | Measure-Object).Count
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$binItem = Get-Item $exe
$cpuInfo = Get-CimInstance Win32_Processor | Select-Object -First 1
$osInfo = Get-CimInstance Win32_OperatingSystem
$machine = [ordered]@{
    host           = $env:COMPUTERNAME
    platform       = 'win32 ' + $osInfo.Version
    cpu            = $cpuInfo.Name.Trim()
    physical_cores = $cpuInfo.NumberOfCores
    logical_cpus   = $cpuInfo.NumberOfLogicalProcessors
    memory_gb      = [math]::Round($osInfo.TotalVisibleMemorySize / 1MB, 1)
    load_1m_5m_15m = 'not available on win32 (there is no loadavg); the recorded proxy is \Processor(_Total)\% Processor Time averaged over 3 x 1 s samples, taken before and after each batch'
}

# ---------------- autodiff ----------------
$ad = Import-Csv (Join-Path $out 'lib-compare-autodiff.csv')
$adGroups = $ad | ForEach-Object { [pscustomobject]@{ group = "$($_.backend) | $($_.leg)"; ns = $_.ns } }
$adSummary = Summarize $adGroups
$adLog = Get-Content (Join-Path $out 'deriv.runlog.txt')
$adLoadBefore = ($adLog | Where-Object { $_ -like 'load_before=*' } | Select-Object -First 1) -replace '^load_before=', ''
$adLoadAfter = ($adLog | Where-Object { $_ -like 'load_after=*' } | Select-Object -First 1) -replace '^load_after=', ''
$adPeaks = @()
foreach ($line in ($adLog | Where-Object { $_ -like '*peak_ws_mb=*' })) {
    if ($line -match '^(?<arm>.+?) run(?<run>\d+): exit=(?<exit>\d+) peak_ws_mb=(?<mb>[0-9.]+)$') {
        $adPeaks += [ordered]@{ arm = $Matches.arm; run = [int]$Matches.run; exit = [int]$Matches.exit; peak_ws_mb = [double]$Matches.mb }
    }
}
$resid32 = @(); $resid64 = @()
# The runlog keeps one summary line per run; the per-coordinate and the f64 lines are read from
# the raw stdout of the first fvm run, which holds the whole program output.
foreach ($line in ($adLog | Where-Object { $_ -like 'std::fvm run1: RESID *' })) {
    $resid32 += ($line -replace '^std::fvm run1: ', '')
}
$rawStdout = Join-Path $out 'raw\deriv-std__fvm-run1.stdout.txt'
if (Test-Path $rawStdout) {
    foreach ($line in (Get-Content $rawStdout)) {
        if ($line -match '^RESID_F64') { $resid64 += $line }
        elseif ($line -match '^RESID_COORD') { $resid32 += $line }
    }
}
$adMeta = [ordered]@{
    csv          = 'lib-compare-autodiff.csv'
    what         = 'f(x) = sum(x*x) over f32[1024]: forward time and gradient time on std::fvm and on a #jit twin (jit::compile + std::jit), 1 untimed warm-up call + 10 timed calls per run, 3 runs per arm; the gradient against a central difference (f32 and f64 legs)'
    units        = 'ns (time::timed answers whole nanoseconds); the value column is the measured f32 result'
    backend_and_tier = 'std::fvm release build of D:\Projects\Camel\out\latest; the #jit arm is the same program with #jit on loss/fwd and the pipeline `jit::compile std::jit`. std::fvm alone cannot run a #jit function (RuntimeDiag::JitExecHasNoKernel: "the back end named no operator"), which is why the pair is fvm against jit, not fvm against fvm-with-a-tag'
    tree         = "$treeSha (D:\Projects\Camel HEAD; dirty files at reading time: $treeDirty; the binary is the main checkout's out/latest build, mtime below)"
    binary       = "$exe sha256=$binSha mtime=$($binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))"
    reps         = '3 process runs per arm x (1 warm-up + 10 timed) = 30 timed samples per (arm, leg); median and range are over those 30'
    summary_ns   = $adSummary
    peak_memory  = [ordered]@{
        basis      = 'whole-process peak working set (Win32 PeakWorkingSet64), polled every 5 ms while the process ran'
        per_run_mb = $adPeaks
        note       = 'the program''s own --time-phases file reports peak_rss_kb=0 with alloc_shim=false in this build, so no RSS column is readable there; the process peak working set is the stated basis, and it is a whole-process number (parse, compile and run together), not the forward leg alone'
    }
    residual     = [ordered]@{
        f32_leg = $resid32
        f64_leg = $resid64
        note    = 'the f32 leg residual (~1.2e-2) is dominated by f32 rounding inside the finite difference (a sum near 3.3e2 carries ~1e-5 of it and the step is 2e-3), so it measures the arithmetic; the f64 twin (1.6e-8) is the derivative check, a central difference of a quadratic being exact up to rounding'
    }
    timing       = 'program-internal only: every time cell comes from `time::timed` inside the program; the driver starts no clock of its own except the process memory poll'
    machine_and_window = $machine
    load         = [ordered]@{ load_percentage_at_start = $adLoadBefore; load_percentage_at_end = $adLoadAfter; load_1m_5m_15m = 'not available on win32' }
    reading_class = 'prelim-not-quiet: measured on the workstation as it was (no quiet window waited for); the numbers are the reading, not a discarded attempt'
    commands     = @(
        'camel --time-phases=<raw>\deriv-std__fvm-runN.time-phases.txt D:\Temp\cc-eval\lib-compare\ad_fvm.cml std::fvm',
        'camel --time-phases=<raw>\deriv-jit-runN.time-phases.txt D:\Temp\cc-eval\lib-compare\ad_jit.cml jit::compile std::jit')
    files        = @('ad_fvm.cml', 'ad_jit.cml', 'gen_ad.ps1', 'run_deriv.ps1', 'raw\deriv-*.stdout.txt', 'raw\deriv-*.time-phases.txt')
    driver       = 'run_deriv.ps1 (3 runs per arm, parses FWD_NS/GRAD_NS/RESID lines, polls the peak working set)'
}
$adMeta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-autodiff.meta.json') -Encoding utf8

# ---------------- batching ----------------
$bt = Import-Csv (Join-Path $out 'lib-compare-batching.csv')
$btGroups = $bt | ForEach-Object { [pscustomobject]@{ group = $_.shape; ns = $_.ns } }
$btSummary = Summarize $btGroups
$btLog = Get-Content (Join-Path $out 'lib-compare-batching.runlog.txt')
$btLoadBefore = ($btLog | Where-Object { $_ -like 'load_before=*' } | Select-Object -First 1) -replace '^load_before=', ''
$btLoadAfter = ($btLog | Where-Object { $_ -like 'load_after=*' } | Select-Object -First 1) -replace '^load_after=', ''
$btWindowStart = ($btLog | Where-Object { $_ -like 'window_start=*' } | Select-Object -First 1) -replace '^window_start=', ''
$btWindowEnd = ($btLog | Where-Object { $_ -like 'window_end=*' } | Select-Object -First 1) -replace '^window_end=', ''
$btPeaks = @()
foreach ($line in ($btLog | Where-Object { $_ -like '*peak_ws_mb=*' })) {
    if ($line -match '^run(?<run>\d+): exit=(?<exit>\d+) peak_ws_mb=(?<mb>[0-9.]+)$') {
        $btPeaks += [ordered]@{ run = [int]$Matches.run; exit = [int]$Matches.exit; peak_ws_mb = [double]$Matches.mb }
    }
}
$btConsistency = ($btLog | Where-Object { $_ -like 'run1: CONSISTENCY*' }) -replace '^run1: ', ''
$btTotals = ($btLog | Where-Object { $_ -like 'run1: BATCH_TOTAL*' }) -replace '^run1: ', ''

$batchMedian = ($btSummary | Where-Object { $_.group -like 'batch*' }).median
$loopMedian = ($btSummary | Where-Object { $_.group -like 'loop*' }).median
$speedup = [math]::Round([double]$loopMedian / [double]$batchMedian, 2)

$btMeta = [ordered]@{
    csv          = 'lib-compare-batching.csv'
    what         = 'the same batch of N=1024 examples of 8 features, y_i = sum(relu(x_i @ w)) with w: f32[8,8] a module-level value: one whole-batch call (batch) against 1024 calls of the one-example function (loop), on std::fvm'
    units        = 'ns (time::timed answers whole nanoseconds)'
    backend_and_tier = 'std::fvm, release build of D:\Projects\Camel\out\latest'
    tree         = "$treeSha (D:\Projects\Camel HEAD; dirty files at reading time: $treeDirty)"
    binary       = "$exe sha256=$binSha mtime=$($binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))"
    reps         = '3 process runs x (1 warm-up + 10 timed) = 30 timed samples per shape'
    summary_ns   = $btSummary
    speedup      = "loop median / batch median = $loopMedian / $batchMedian ns = ${speedup}x"
    consistency  = [ordered]@{
        max_abs_diff = ($btConsistency | Where-Object { $_ -like 'max_abs_diff=*' })
        totals       = $btTotals
        note         = 'elementwise over the 1024 per-row results (batch sums per row vs the loop''s materialised results): the difference is exactly 0. The timed loop accumulates a scalar instead of materialising the array, because appending 1024 times is a data-structure cost the per-example call is not about; a second, untimed loop materialises the results once for this comparison'
    }
    pmap_note    = 'no pmap exists in this tree (git grep pmap: zero hits); the parallel module para exports unordered_foreach/unordered_reduce only. So the batch arm is the whole-batch tensor call (the one-call shape) and a pmap arm is not measured -- noted rather than invented'
    peak_memory  = [ordered]@{ basis = 'whole-process peak working set (Win32 PeakWorkingSet64), polled every 5 ms'; per_run_mb = $btPeaks }
    timing       = 'program-internal only: `time::timed` inside the program'
    machine_and_window = $machine
    window       = "$btWindowStart .. $btWindowEnd on $($machine.host)"
    load         = [ordered]@{ load_percentage_at_start = $btLoadBefore; load_percentage_at_end = $btLoadAfter; load_1m_5m_15m = 'not available on win32' }
    reading_class = 'prelim-not-quiet: measured on the workstation as it was (no quiet window waited for)'
    commands     = @('camel --time-phases=<raw>\batching-runN.time-phases.txt D:\Temp\cc-eval\lib-compare\batch.cml std::fvm')
    files        = @('batch.cml', 'gen_batch.ps1', 'run_batch.ps1', 'raw\batching-run*.stdout.txt', 'raw\batching-run*.time-phases.txt')
    driver       = 'run_batch.ps1 (3 runs, parses BATCH_NS/LOOP_NS/CONSISTENCY lines, polls the peak working set)'
}
$btMeta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-batching.meta.json') -Encoding utf8

'  === autodiff 汇总:'
$adSummary | ForEach-Object { '   {0,-40} n={1} median={2} min={3} max={4}' -f $_.group, $_.n, $_.median, $_.min, $_.max }
'   负载: '+$adLoadBefore+' -> '+$adLoadAfter
'   f64 残差: '+($resid64 | Select-Object -Last 1)
'  === batching 汇总:'
$btSummary | ForEach-Object { '   {0,-40} n={1} median={2} min={3} max={4}' -f $_.group, $_.n, $_.median, $_.min, $_.max }
'   加速比: '+$speedup+'x'
'   负载: '+$btLoadBefore+' -> '+$btLoadAfter+'  窗口: '+$btWindowStart+' .. '+$btWindowEnd
'   一致性: '+($btConsistency -join ' ; ')
'  === JSON 自检:'
foreach ($f in (Get-ChildItem $out -Filter '*.meta.json')) {
    try { $null = Get-Content $f.FullName -Raw | ConvertFrom-Json; '   ok  ' + $f.Name } catch { '   BAD ' + $f.Name + ' :: ' + $_.Exception.Message }
}
