# Produces the merge-sort legs of the widened task-graph criterion: one leg per invocation, reading the
# program's own `Mergesort completed in <t> seconds` / `sort_seconds` span, the process's wall clock and
# CPU time, and the scheduler counters from the same stderr (task_graphs, offered/taken, fork: calls,
# task_graph_budget_left, fork_ceiling).
# Quoted by: internal/reports/2026-12-02-merge-sort-threaded-criterion.cn.md (the case before and after,
# the same-window ratios, the timed fixture and the scalar-recursion leg).
# Needs: a built tree at D:\Temp\prl-msort (its out\latest\bin\camel.exe), the four programs named in
# the body, ProcessorAffinity 0-15 and High priority; every leg's raw stdout and stderr is kept under
# D:\Temp\prl-worthy\raw\<tag>. The first thing it does is refuse to start while a camel process runs.
# 一条腿一次：跑 camel.exe 并取回 own/墙钟/cpu 与调度计数。
# 用法：pwsh -NoProfile -File run-legs.ps1 -Tag base [-Reps 1]
# 读数一律落盘到 D:\Temp\prl-worthy\raw\<tag>\<label>-r<n>.{out,err}.txt
param(
    [Parameter(Mandatory = $true)][string]$Tag,
    [int]$Reps = 1,
    [int]$TimeoutSec = 600,
    [string]$Labels = ''      # 只跑这些腿（逗号分隔）；空=全跑
)
$ErrorActionPreference = 'Stop'
$Tree    = 'D:\Temp\prl-msort'
$Exe     = Join-Path $Tree 'out\latest\bin\camel.exe'
$HomeDir = Join-Path $Tree 'out\latest'
$Case    = Join-Path $Tree 'test\cases\para\core\merge_sort.cml'
$Timed   = Join-Path $Tree 'benchmarks\parallel\cases\merge_sort_blocks_timed.cml'
$Fib     = Join-Path $Tree 'test\cases\perf\fib_recursive.cml'
$Safe    = Join-Path $Tree 'benchmarks\parallel\cases\merge_sort_pure.cml'
$OutDir  = "D:\Temp\prl-worthy\raw\$Tag"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# 判据一：起跑三闸
$procCount = @(Get-Process -Name camel -ErrorAction SilentlyContinue).Count
if ($procCount -ne 0) { throw "起跑闸：还有 $procCount 个 camel 进程" }
$sha = ((Get-FileHash $Exe -Algorithm SHA256).Hash).Substring(0, 16).ToUpper()
$sample = @(1..3 | ForEach-Object {
        [math]::Round([double](Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue, 1)
    })
$mask = 65535

$legs = @(
    @{ label = 'oldcase-default'; exe = $Exe; args = @('--spaces', 'block_mb=8192', $Case, 'std::prl', 'gc_stats=1', 'stats=true') }
    @{ label = 'oldcase-t1';      exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', $Case, 'std::prl', 'gc_stats=1', 'stats=true') }
    @{ label = 'oldcase-fvm-t1';  exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', $Case, 'std::fvm') }
    @{ label = 'oldcase-nvm-t1';  exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', $Case, 'std::nvm') }
    @{ label = 'timed-default';   exe = $Exe; args = @('--spaces', 'block_mb=8192', '--arg', 'n=100000000', '--arg', 'leaf=1000000', $Timed, 'std::prl', 'gc_stats=1') }
    @{ label = 'timed-t1';        exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', '--arg', 'n=100000000', '--arg', 'leaf=1000000', $Timed, 'std::prl', 'gc_stats=1') }
    @{ label = 'timed-fvm-t1';    exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', '--arg', 'n=100000000', '--arg', 'leaf=1000000', $Timed, 'std::fvm') }
    @{ label = 'timed-nvm-t1';    exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', '--arg', 'n=100000000', '--arg', 'leaf=1000000', $Timed, 'std::nvm') }
    @{ label = 'timed-counters';  exe = $Exe; args = @('--spaces', 'block_mb=8192', '--arg', 'n=100000000', '--arg', 'leaf=1000000', $Timed, 'std::prl', 'gc_stats=1', 'stats=true') }
    @{ label = 'fib-prl';         exe = $Exe; args = @($Fib, 'std::prl', 'gc_stats=1', 'stats=true') }
    @{ label = 'fib-fvm-t1';      exe = $Exe; args = @('-t', '1', $Fib, 'std::fvm') }
    @{ label = 'safe-prl';        exe = $Exe; args = @('--spaces', 'block_mb=8192', '--arg', 'n=400000', '--arg', 'block=16', $Safe, 'std::prl', 'gc_stats=1', 'stats=true') }
    @{ label = 'safe-fvm-t1';     exe = $Exe; args = @('--spaces', 'block_mb=8192', '-t', '1', '--arg', 'n=400000', '--arg', 'block=16', $Safe, 'std::fvm') }
)

if ($Labels) { $want = @($Labels -split ',' | ForEach-Object { $_.Trim() }); $legs = @($legs | Where-Object { $want -contains $_.label }) }
Write-Output ("[start] {0}  sha(16)={1}  camel={2}  cores=28 mask={3}  _Total samples={4}" -f `
        (Get-Date -Format 'HH:mm:ss'), $sha, $procCount, $mask, ($sample -join ' / '))
$rows = New-Object System.Collections.Generic.List[object]
foreach ($leg in $legs) {
    for ($r = 1; $r -le $Reps; ++$r) {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $leg.exe
        foreach ($a in $leg.args) { $psi.ArgumentList.Add($a) }
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $psi.WorkingDirectory = Split-Path -Parent $leg.exe
        $psi.Environment['CAMEL_HOME'] = $HomeDir
        $psi.Environment['PATH'] = (Join-Path $HomeDir 'libs') + ';' + (Join-Path $HomeDir 'bin') + ';' + $env:PATH
        $p = [System.Diagnostics.Process]::Start($psi)
        try { $p.PriorityClass = 'High' } catch { }
        try { $p.ProcessorAffinity = [IntPtr][long]$mask } catch { }
        $o = $p.StandardOutput.ReadToEndAsync()
        $e = $p.StandardError.ReadToEndAsync()
        $sw = [Diagnostics.Stopwatch]::StartNew()
        if (-not $p.WaitForExit($TimeoutSec * 1000)) { try { $p.Kill($true) } catch { }; Write-Output ("  {0} r{1} TIMEOUT" -f $leg.label, $r) }
        $sw.Stop()
        $wall = $sw.Elapsed.TotalSeconds
        $cpu = $p.TotalProcessorTime.TotalSeconds
        $txt = $o.Result; $err = $e.Result
        Set-Content -LiteralPath (Join-Path $OutDir ("{0}-r{1}.out.txt" -f $leg.label, $r)) -Value $txt -Encoding utf8
        Set-Content -LiteralPath (Join-Path $OutDir ("{0}-r{1}.err.txt" -f $leg.label, $r)) -Value $err -Encoding utf8
        $own = [regex]::Match($txt, 'completed in ([0-9.]+) seconds').Groups[1].Value
        if (-not $own) { $own = [regex]::Match($txt, 'sort_seconds\s*\r?\n\s*([0-9.]+)').Groups[1].Value }
        if (-not $own) { $own = [regex]::Match($txt, 'in ([0-9.]+) seconds').Groups[1].Value }
        $tg = [regex]::Match($err, 'run: task_graphs=(\d+)').Groups[1].Value
        $of = [regex]::Match($err, 'offered=(\d+) taken=(\d+)').Groups
        $fc = [regex]::Match($err, 'fork: calls=(\d+)').Groups[1].Value
        $bud = [regex]::Match($err, 'task_graph_budget_left=(\d+)').Groups[1].Value
        $row = [pscustomobject]@{
            tag = $Tag; label = $leg.label; rep = $r; exit = $p.ExitCode
            own_s = $own; wall_s = [math]::Round($wall, 2); cpu_s = [math]::Round($cpu, 2)
            cpu_wall = [math]::Round($(if ($wall -gt 0) { $cpu / $wall } else { 0 }), 2)
            task_graphs = $tg; budget_left = $bud; fork_calls = $fc
            offered = $(if ($of.Count -gt 1) { $of[1].Value } else { '' })
            taken = $(if ($of.Count -gt 2) { $of[2].Value } else { '' })
        }
        $rows.Add($row)
        Write-Output ("  [{0}] r{1} exit={2} own={3} wall={4} cpu={5} cpu/wall={6} task_graphs={7} offered/taken={8}/{9} fork={10} budget_left={11}" -f `
                $leg.label, $r, $row.exit, $row.own_s, $row.wall_s, $row.cpu_s, $row.cpu_wall, `
                $row.task_graphs, $row.offered, $row.taken, $row.fork_calls, $row.budget_left)
    }
}
$csv = "D:\Temp\prl-worthy\legs-$Tag.csv"
$rows | Export-Csv -LiteralPath $csv -NoTypeInformation -Encoding utf8
Write-Output ("[done] wrote $csv")