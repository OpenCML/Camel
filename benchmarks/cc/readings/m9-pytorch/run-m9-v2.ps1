# M9 (D-1204-118) v2: both columns, one window, mask 0x0FFF5555.
# Env is set on the session so children inherit it; each child is started with Start-Process,
# then pinned to the mask and set to High priority before it is allowed to finish.
param(
    [string] $OutDir = 'D:\Temp\m9',
    [string] $CamelHome = 'D:\Temp\ab-window\bins\tip-b0d4ceb884',
    [string] $Program = 'D:\Projects\Camel\benchmarks\cc\paper-data\mlp-e-size.cml',
    [string] $PytorchScript = 'D:\Projects\Camel\benchmarks\cc\paper-data\mlp-e-size.pytorch.py',
    [string] $Python = 'G:\DevEnvs\ml-cu130\Scripts\python.exe',
    [string] $Sizes = '32,64,128,256,512,1024',
    [int]    $LangReps = 2,
    [int]    $TorchReps = 5,
    [long]   $Mask = 0x0FFF5555
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$raw = Join-Path $OutDir 'm9-raw.csv'
"n,backend,rep,sec,exit,wall_s,load_before,load_after" | Set-Content -Encoding utf8 $raw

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
    param([string] $Exe, [string[]] $Arguments)
    $tag = [guid]::NewGuid().ToString('N')
    $o = Join-Path $OutDir "run-$tag.out"
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -NoNewWindow -PassThru `
        -RedirectStandardOutput $o -RedirectStandardError (Join-Path $OutDir "run-$tag.err") `
        -WorkingDirectory $OutDir
    try { $p.ProcessorAffinity = [IntPtr] $Mask } catch {}
    try { $p.PriorityClass = 'High' } catch {}
    $p.WaitForExit()
    $sw.Stop()
    $stdout = ''
    if (Test-Path $o) { $stdout = Get-Content $o -Raw }
    return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = $p.ExitCode; stdout = $stdout }
}

function Get-Sec {
    param([string] $stdout)
    if ([string]::IsNullOrEmpty($stdout)) { return 'NA' }
    $m = [regex]::Match($stdout, 'train_ns=(\d+)')
    if (-not $m.Success) { return 'NA' }
    return [math]::Round(([double] $m.Groups[1].Value) / 1e9, 4)
}

function Write-Row($n, $backend, $rep, $sec, $exit, $wall, $lb, $la) {
    "{0},{1},{2},{3},{4},{5},{6},{7}" -f $n, $backend, $rep, $sec, $exit, $wall, $lb, $la |
        Add-Content -Encoding utf8 $raw
    Write-Host ("  {0} rep{1} sec={2} exit={3} wall={4} load {5}->{6}" -f $backend, $rep, $sec, $exit, $wall, $lb, $la)
}

Write-Host ("mask 0x{0:x}  camel={1}  python={2}  OMP=MKL=1  LangReps={3} TorchReps={4}" -f $Mask, $exe, $Python, $LangReps, $TorchReps)
foreach ($n in ($Sizes -split ',')) {
    $n = $n.Trim()
    Write-Host ("=== n={0} ===" -f $n)
    for ($rep = 1; $rep -le $LangReps; $rep++) {
        foreach ($be in @('std::nvm', 'std::fvm', 'std::jit')) {
            $lb = Get-Load
            $r = Invoke-Pinned -Exe $exe -Arguments @($Program, '--arg', "n=$n", $be)
            $la = Get-Load
            Write-Row $n $be $rep (Get-Sec $r.stdout) $r.exit $r.wall_s $lb $la
        }
        $lb = Get-Load
        $r = Invoke-Pinned -Exe $Python -Arguments @($PytorchScript, '--n', "$n")
        $la = Get-Load
        Write-Row $n 'pytorch' $rep (Get-Sec $r.stdout) $r.exit $r.wall_s $lb $la
    }
    for ($rep = $LangReps + 1; $rep -le $TorchReps; $rep++) {
        $lb = Get-Load
        $r = Invoke-Pinned -Exe $Python -Arguments @($PytorchScript, '--n', "$n")
        $la = Get-Load
        Write-Row $n 'pytorch' $rep (Get-Sec $r.stdout) $r.exit $r.wall_s $lb $la
    }
}
Write-Host 'M9 RUN DONE'