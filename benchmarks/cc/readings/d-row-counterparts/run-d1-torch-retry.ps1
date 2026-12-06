# D1 PyTorch retry: the first pass had two runs killed at the 180 s cap (machine load 63-66 %).
# This runs the PyTorch side three times with a 300 s cap so all three repetitions finish.
param(
    [string] $OutDir = 'D:\Temp\dr',
    [string] $Data = 'D:\Projects\Camel\benchmarks\cc\paper-data',
    [string] $Python = 'G:\DevEnvs\ml-cu130\Scripts\python.exe',
    [long]   $Mask = 0x0FFF5555,
    [int]    $TimeoutSec = 300
)
$ErrorActionPreference = 'Stop'
$env:OMP_NUM_THREADS = '1'
$env:MKL_NUM_THREADS = '1'
$raw = Join-Path $OutDir 'dr-d1-torch-retry.csv'
"row,rep,side,metric,sec,exit,wall_s,load_before,load_after" | Set-Content -Encoding utf8 $raw

function Get-Load {
    try {
        $c = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue
        return [math]::Round($c, 1)
    } catch { return -1 }
}
function Invoke-Pinned {
    param([string] $Exe, [string[]] $Arguments, [int] $TimeoutSec = 0)
    $tag = [guid]::NewGuid().ToString('N')
    $o = Join-Path $OutDir "run-$tag.out"
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $o -RedirectStandardError (Join-Path $OutDir "run-$tag.err") -WorkingDirectory $OutDir
    try { $p.ProcessorAffinity = [IntPtr] $Mask } catch {}
    try { $p.PriorityClass = 'High' } catch {}
    $finished = if ($TimeoutSec -gt 0) { $p.WaitForExit($TimeoutSec * 1000) } else { $p.WaitForExit(); $true }
    $sw.Stop()
    if (-not $finished) { try { $p.Kill() } catch {}; return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = -2; stdout = ''; timeout = $true } }
    $stdout = if (Test-Path $o) { Get-Content $o -Raw } else { '' }
    return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = $p.ExitCode; stdout = $stdout; timeout = $false }
}
function Get-Sec($stdout, $field) {
    if ([string]::IsNullOrEmpty($stdout)) { return 'NA' }
    $m = [regex]::Match($stdout, "$field=(\d+)")
    if (-not $m.Success) { return 'NA' }
    return [math]::Round(([double] $m.Groups[1].Value) / 1e9, 6)
}
for ($rep = 1; $rep -le 3; $rep++) {
    $lb = Get-Load
    $r = Invoke-Pinned -Exe $Python -Arguments @((Join-Path $Data 'mlp-e-size.pytorch.py'), '--n', '2048') -TimeoutSec $TimeoutSec
    $la = Get-Load
    $sec = if ($r.timeout) { 'TIMEOUT' } else { Get-Sec $r.stdout 'train_ns' }
    "D1,$rep,pytorch,train_ns,$sec,$($r.exit),$($r.wall_s),$lb,$la" | Add-Content -Encoding utf8 $raw
    Write-Host ("  D1 rep{0} pytorch train_ns={1} exit={2} wall={3} load {4}->{5}" -f $rep, $sec, $r.exit, $r.wall_s, $lb, $la)
}
Write-Host 'D1 TORCH RETRY DONE'