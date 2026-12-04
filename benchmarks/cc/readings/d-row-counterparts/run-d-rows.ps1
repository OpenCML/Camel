# D-row counterparts (D-1204-130 六-(3)), M9 window rules:
#   workstation, mask 0x0FFF5555, High priority, both sides alternate inside each repetition,
#   install: Release, footprint 17df7db35fc5_promotion/130_776_gf555af72e1 (revision f555af72e1).
# D1: n=2048, camel mlp-e-size.cml std::fvm  vs  PyTorch mlp-e-size.pytorch.py --n 2048, 3 reps each.
# D2: steps=64, camel image-pipeline.cml std::fvm  vs  NumPy image-pipeline.numpy.py --steps 64, 5 reps each.
# Both sides of a cell time their own work span (train_ns / pipeline_ns), not the wall clock.
param(
    [string] $OutDir = 'D:\Temp\dr',
    [string] $CamelHome = 'D:\Temp\cpp-column-tree\out\latest',
    [string] $Data = 'D:\Projects\Camel\benchmarks\cc\paper-data',
    [string] $Python = 'G:\DevEnvs\ml-cu130\Scripts\python.exe',
    [long]   $Mask = 0x0FFF5555,
    [int]    $TorchTimeoutSec = 180
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$raw = Join-Path $OutDir 'dr-raw.csv'
"row,rep,side,metric,sec,exit,wall_s,load_before,load_after" | Set-Content -Encoding utf8 $raw

$env:CAMEL_HOME = $CamelHome
$env:OMP_NUM_THREADS = '1'
$env:MKL_NUM_THREADS = '1'
$exe = Join-Path $CamelHome 'bin\camel.exe'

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
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -NoNewWindow -PassThru `
        -RedirectStandardOutput $o -RedirectStandardError (Join-Path $OutDir "run-$tag.err") `
        -WorkingDirectory $OutDir
    try { $p.ProcessorAffinity = [IntPtr] $Mask } catch {}
    try { $p.PriorityClass = 'High' } catch {}
    $finished = if ($TimeoutSec -gt 0) { $p.WaitForExit($TimeoutSec * 1000) } else { $p.WaitForExit(); $true }
    $sw.Stop()
    if (-not $finished) { try { $p.Kill() } catch {}; return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = -2; stdout = ''; timeout = $true } }
    $stdout = ''
    if (Test-Path $o) { $stdout = Get-Content $o -Raw }
    return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = $p.ExitCode; stdout = $stdout; timeout = $false }
}

function Get-Sec {
    param([string] $stdout, [string] $field)
    if ([string]::IsNullOrEmpty($stdout)) { return 'NA' }
    $m = [regex]::Match($stdout, "$field=(\d+)")
    if (-not $m.Success) { return 'NA' }
    return [math]::Round(([double] $m.Groups[1].Value) / 1e9, 6)
}

function Write-Row($row, $rep, $side, $metric, $sec, $exit, $wall, $lb, $la) {
    "{0},{1},{2},{3},{4},{5},{6},{7},{8}" -f $row, $rep, $side, $metric, $sec, $exit, $wall, $lb, $la |
        Add-Content -Encoding utf8 $raw
    Write-Host ("  {0} rep{1} {2} {3}={4} exit={5} wall={6} load {7}->{8}" -f $row, $rep, $side, $metric, $sec, $exit, $wall, $lb, $la)
}

Write-Host ("mask 0x{0:x}  camel={1}  python={2}" -f $Mask, $exe, $Python)

# ---- D1: n=2048, std::fvm vs PyTorch, 3 repetitions each, alternating ----
for ($rep = 1; $rep -le 3; $rep++) {
    $lb = Get-Load
    $r = Invoke-Pinned -Exe $exe -Arguments @((Join-Path $Data 'mlp-e-size.cml'), '--arg', 'n=2048', 'std::fvm')
    $la = Get-Load
    Write-Row 'D1' $rep 'lang_fvm' 'train_ns' (Get-Sec $r.stdout 'train_ns') $r.exit $r.wall_s $lb $la

    $lb = Get-Load
    $r = Invoke-Pinned -Exe $Python -Arguments @((Join-Path $Data 'mlp-e-size.pytorch.py'), '--n', '2048') -TimeoutSec $TorchTimeoutSec
    $la = Get-Load
    $sec = if ($r.timeout) { 'TIMEOUT' } else { Get-Sec $r.stdout 'train_ns' }
    Write-Row 'D1' $rep 'pytorch' 'train_ns' $sec $r.exit $r.wall_s $lb $la
}

# ---- D2: steps=64, std::fvm vs NumPy, 5 repetitions each, alternating ----
for ($rep = 1; $rep -le 5; $rep++) {
    $lb = Get-Load
    $r = Invoke-Pinned -Exe $exe -Arguments @((Join-Path $Data 'image-pipeline.cml'), 'std::fvm', '--arg', 'steps=64')
    $la = Get-Load
    Write-Row 'D2' $rep 'lang_fvm' 'pipeline_ns' (Get-Sec $r.stdout 'pipeline_ns') $r.exit $r.wall_s $lb $la

    $lb = Get-Load
    $r = Invoke-Pinned -Exe $Python -Arguments @((Join-Path $Data 'image-pipeline.numpy.py'), '--steps', '64')
    $la = Get-Load
    Write-Row 'D2' $rep 'numpy' 'pipeline_ns' (Get-Sec $r.stdout 'pipeline_ns') $r.exit $r.wall_s $lb $la
}
Write-Host 'D-ROW RUN DONE'