# D2 (image-pipeline, the repaired constants) timed the way the RQ1 matrix cells are timed:
# one program, one back end, with or without `std::opt`, `--arg steps=64`, the first repetition
# dropped, the median of the rest.
#
# The matrix's own runner, `benchmarks/rq1/matrix/run_cell.sh`, needs a `camel-time` line that this
# Windows install does not write, so the cell is timed here the way the programme times itself:
# the `pipeline_ns` in its `BENCH` line, which is the span `timed(...)` around the `steps` passes.
#
#   pwsh -File run-d2.ps1 -Reps 6
#
# Every child runs on core 14 (`/affinity 0x4000`) at High, with the thread environment pinned.

param(
    [int] $Reps = 6,
    [string] $Worktree = 'D:\Projects\Camel-wt\neighbour-pipeline',
    [string] $CamelHome = 'D:\Projects\Camel\out\latest',
    [string] $OutDir = 'D:\Temp\d2-new-constants',
    [long] $Mask = 0x4000
)

$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$env:CAMEL_HOME = $CamelHome
$env:OMP_NUM_THREADS = '1'
$env:MKL_NUM_THREADS = '1'
$env:OPENBLAS_NUM_THREADS = '1'
$env:NUMEXPR_NUM_THREADS = '1'

$exe = Join-Path $CamelHome 'bin\camel.exe'
$program = Join-Path $Worktree 'benchmarks\cc\paper-data\image-pipeline.cml'
$raw = Join-Path $OutDir 'd2-raw.csv'
"rep,backend,opt,pipeline_ns,ms,exit,wall_s,load_before,load_after" | Set-Content -Encoding utf8 $raw

function Get-Load {
    try {
        $c = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue
        return [math]::Round($c, 1)
    } catch { return -1 }
}

function Invoke-Pinned([string] $Exe, [string[]] $Arguments) {
    $tag = [guid]::NewGuid().ToString('N')
    $o = Join-Path $OutDir "run-$tag.out"
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $o -RedirectStandardError (Join-Path $OutDir "run-$tag.err") `
        -WorkingDirectory $OutDir
    try { $p.ProcessorAffinity = [IntPtr] $Mask } catch {}
    try { $p.PriorityClass = 'High' } catch {}
    $p.WaitForExit()
    $sw.Stop()
    $stdout = if (Test-Path $o) { Get-Content $o -Raw } else { '' }
    return [pscustomobject]@{ wall_s = [math]::Round($sw.Elapsed.TotalSeconds, 4); exit = $p.ExitCode; stdout = $stdout }
}

$backends = @('nvm', 'fvm', 'jit')
foreach ($rep in 1..$Reps) {
    foreach ($be in $backends) {
        foreach ($opt in 0, 1) {
            $argsList = @($program, '--arg', 'steps=64')
            if ($opt -eq 1) { $argsList += 'std::opt' }
            $argsList += "std::$be"
            $lb = Get-Load
            $r = Invoke-Pinned $exe $argsList
            $la = Get-Load
            $m = [regex]::Match($r.stdout, 'pipeline_ns=(\d+)')
            $ns = if ($m.Success) { $m.Groups[1].Value } else { 'NA' }
            $ms = if ($m.Success) { [math]::Round(([double] $m.Groups[1].Value) / 1e6, 4) } else { 'NA' }
            "$rep,$be,$opt,$ns,$ms,$($r.exit),$($r.wall_s),$lb,$la" | Add-Content -Encoding utf8 $raw
            Write-Host ("  rep{0} {1}/opt{2} ms={3} exit={4} load {5}->{6}" -f $rep, $be, $opt, $ms, $r.exit, $lb, $la)
        }
    }
}

Write-Host ''
$rows = Import-Csv $raw
Write-Host 'median after dropping the first repetition:'
$rows | Where-Object { [int]$_.rep -gt 1 -and $_.ms -ne 'NA' } | Group-Object { "$($_.backend)/opt$($_.opt)" } | ForEach-Object {
    $vals = $_.Group.ms | ForEach-Object { [double] $_ } | Sort-Object
    $mid = if ($vals.Count % 2) { $vals[[int](($vals.Count - 1) / 2)] } else { ($vals[$vals.Count / 2 - 1] + $vals[$vals.Count / 2]) / 2 }
    Write-Host ("  {0} {1} ms (n={2})" -f $_.Name, [math]::Round($mid, 4), $vals.Count)
}