# Produces the paper's MLP row at one width, with both numbers it is asked for: the in-program
# `BENCH ... train_ns=` segment (mlp-e-size.cml on the Camel side, mlp-e-size.pytorch.py on the
# PyTorch side), the process's wall clock, and its TotalProcessorTime, so `cpu/wall` (the average
# number of cores actually busy) is a reading and not an inference.
# Quoted by: internal/reports/2026-12-02-mlp-thread-window.cn.md (the four-cell and five-cell tables).
# Needs: a built camel (out\latest\bin\camel.exe, passed with -CamelHome or -CamelExe), a Python
# interpreter that can import torch, and a quiet workstation window; -DryRun prints the commands
# without running anything, -SelfTest checks the parsed output of one run.
<#
.SYNOPSIS
  The workstation window's runner for the PyTorch-vs-Camel row: the same training segment read
  with both numbers the paper is being asked for -- the process's wall clock and the processor
  time it consumed -- on both sides, at one width.

.DESCRIPTION
  `mlp-e-size.cml` and `mlp-e-size.pytorch.py` are the two sides; both print their own
  `BENCH ... train_ns=` segment, which is the in-program span (a monotonic clock around the 8000
  steps). Beside it this runner records, per run:

    wall_ns  the process's own start-to-exit wall clock (so the interpreter start and
             `import torch` are inside the wall and outside the segment);
    cpu_ns   the process's TotalProcessorTime (user + kernel, every thread it used), which is
             what tells the two sides apart when the work is the same but the parallelism is not.

  With `-Reps` it runs each side that many times; the rows are per run, and the summary prints the
  median of the repetitions after the first (the first is a warm-up).

  The same runner reads the image pipeline row (`image-pipeline.cml` and
  `image-pipeline.numpy.py` beside these files). Its segment is `pipeline_ns=`, its peer is NumPy
  and prints a `NUMPY ...` line, and both sides print a `checksum sha256=` line, which lands in
  the `checksum` column -- the two sides are comparable bit for bit rather than to a tolerance.
  The row's own words are parameters, so nothing about it is written into this file:

    -Program      benchmarks/cc/paper-data/image-pipeline.cml
    -PytorchScript benchmarks/cc/paper-data/image-pipeline.numpy.py
    -CamelSizeWord 'steps={n}'   -PeerArgs '--steps {n}'
    -PeerLabel numpy             -PeerLine '^NUMPY '
    -Bench 'BENCH batch=(?<n>\d+) steps=(?<steps>\d+) pipeline_ns=(?<ns>\d+)'

.EXAMPLE
  pwsh -File 2026-12-02-mlp-cpu-wall-runner.ps1 -DryRun
  pwsh -File 2026-12-02-mlp-cpu-wall-runner.ps1 -Run -N 1024 -Reps 3
  pwsh -File 2026-12-02-mlp-cpu-wall-runner.ps1 -Run -N 64 -Reps 3 -Program <image-pipeline.cml> -PytorchScript <image-pipeline.numpy.py> -CamelSizeWord 'steps={n}' -PeerArgs '--steps {n}' -PeerLabel numpy -PeerLine '^NUMPY ' -Bench 'BENCH batch=(?<n>\d+) steps=(?<steps>\d+) pipeline_ns=(?<ns>\d+)'
#>
#Requires -Version 7.0
[CmdletBinding(DefaultParameterSetName = 'DryRun')]
param(
    [Parameter(ParameterSetName = 'DryRun')][switch] $DryRun,
    [Parameter(ParameterSetName = 'Run')][switch] $Run,
    [Parameter(ParameterSetName = 'SelfTest')][switch] $SelfTest,

    [string] $Tree = 'D:\Temp\pe-editview-a',
    [string] $Csv = 'D:\Temp\2026-12-02-mlp-cpu-wall-window.csv',
    [string] $Cores = '0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15',
    [int] $Threads = 16,
    [string] $N = '1024',
    [int] $Reps = 3,
    [string] $Backends = 'nvm',
    [double] $LoadLimit = 71.0,
    # A cell measured while the machine was busy is still a reading when the run only wants a first
    # number: `prelim` records it and says so in the row, `formal` throws it away and keeps it out of
    # the medians. Which of the two a run is belongs to the run, not to the load it met.
    [ValidateSet('formal', 'prelim')][string] $Mode = 'formal',
    [string] $Python = 'G:\DevEnvs\ml-cu130\Scripts\python.exe',
    # The interpreter the PyTorch row is measured in. The venv's Scripts\python.exe is a launcher
    # that starts the real interpreter as a child, so the process this runner times is the launcher
    # and its TotalProcessorTime is about zero; pointing this at the base interpreter
    # (G:\DevEnvs\Python\Python312\python.exe) with -PyPath set to the venv's site-packages measures
    # the process that does the work. The program itself is not touched.
    [string] $PythonExe = '',
    [string] $PyPath = '',
    [string] $Program = '',
    [string] $PytorchScript = '',
    [string] $CamelArgs = '',
    [string] $Sides = 'both',
    # The row this runner reads. The defaults are the MLP row; the image pipeline row beside it
    # (`image-pipeline.cml` / `image-pipeline.numpy.py`) passes its own BENCH line, its own size
    # word on each side, and the line its peer prints its own version on.
    [string] $Bench = 'BENCH n=(?<n>\d+) steps=(?<steps>\d+) loss_first=(?<first>\S+) loss_last=(?<last>\S+) train_ns=(?<ns>\d+)',
    [string] $Checksum = 'checksum sha256=(?<sum>[0-9a-f]+)',
    [string] $CamelSizeWord = 'n={n}',
    [string] $PeerArgs = '--n {n}',
    [string] $PeerLabel = 'pytorch',
    [string] $PeerLine = '^PYTORCH '
)

$ErrorActionPreference = 'Stop'
if ($Program -eq '') { $Program = Join-Path $Tree 'benchmarks/cc/paper-data/mlp-e-size.cml' }
if ($PytorchScript -eq '') { $PytorchScript = Join-Path $Tree 'benchmarks/cc/paper-data/mlp-e-size.pytorch.py' }
$CsvColumns = @('side', 'config', 'n', 'backend', 'rep', 'wall_ns', 'cpu_ns', 'seg_ns', 'loss_last',
    'checksum', 'gemm', 'load_before_pct', 'load_after_pct', 'at', 'rc', 'pinned', 'status')

function Get-CoreMask {
    param([string] $CoreList)
    [long] $mask = 0
    foreach ($piece in ($CoreList -split ',')) {
        $s = $piece.Trim()
        if ($s -eq '') { continue }
        [int] $v = 0
        if (-not [int]::TryParse($s, [ref] $v)) { throw "cores: '$s' is not a core number" }
        $mask = $mask -bor ([long] 1 -shl $v)
    }
    return $mask
}

function Get-BusyPercent {
    $a = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue
    return [math]::Round($a, 1)
}

function Invoke-Timed {
    param([string] $Exe, [string[]] $ArgList, [string] $WorkingDirectory, [long] $Mask, [hashtable] $ExtraEnv)
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $Exe
    $psi.WorkingDirectory = $WorkingDirectory
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.Environment['OMP_NUM_THREADS'] = "$Threads"
    $psi.Environment['MKL_NUM_THREADS'] = "$Threads"
    if ($ExtraEnv) { foreach ($k in $ExtraEnv.Keys) { $psi.Environment[$k] = "$($ExtraEnv[$k])" } }
    foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $proc = [System.Diagnostics.Process]::Start($psi)
    $pinned = $false
    try { $proc.ProcessorAffinity = [IntPtr]$Mask; $pinned = $true } catch { }
    try { $proc.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High } catch { }
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    $proc.WaitForExit()
    $sw.Stop()
    $cpu = $proc.TotalProcessorTime
    $stdout = $outTask.Result
    $stderr = $errTask.Result
    if ($stdout.Trim() -eq '' -and $stderr.Trim() -ne '') { $stdout = $stderr }
    return @{
        wall_ns = [long]($sw.Elapsed.TotalMilliseconds * 1e6)
        cpu_ns = [long]($cpu.TotalMilliseconds * 1e6)
        stdout = $stdout
        rc = $proc.ExitCode
        pinned = $pinned
    }
}

function Read-Bench {
    param([string] $Text, [string] $Pattern = $Bench)
    # The checksum the peer and Camel print on their own line, when the row prints one.
    $sum = ''
    $checksum = [regex]::Match($Text, $Checksum)
    if ($checksum.Success) { $sum = $checksum.Groups['sum'].Value }
    # The GEMM source the row's program printed: which library the run opened, its version and
    # digest, and the thread counts (`GEMM gemm=... threads=... lib_threads=...`). Empty on a
    # program that prints no such line, and on a run that opened no library it says so itself.
    $gemm = ''
    $gemmMatch = [regex]::Match($Text, 'GEMM gemm=(?<gemm>.*?) threads=\d+')
    if ($gemmMatch.Success) { $gemm = $gemmMatch.Groups['gemm'].Value }
    foreach ($line in ($Text -split "`r?`n")) {
        if ($line -match $Pattern) {
            $found = $matches
            return @{
                n = $found['n']
                seg_ns = [long]$found['ns']
                last = $(if ($found.ContainsKey('last')) { $found['last'] } else { '' })
                sum = $sum
                gemm = $gemm
            }
        }
    }
    return $null
}

function Get-Median {
    param([double[]] $Values)
    if ($null -eq $Values -or $Values.Count -eq 0) { return $null }
    $s = @($Values | Sort-Object)
    $n = $s.Count
    if ($n % 2 -eq 1) { return $s[($n - 1) / 2] }
    return ($s[$n / 2 - 1] + $s[$n / 2]) / 2.0
}

function Add-Row {
    param([hashtable] $Row)
    $values = foreach ($c in $CsvColumns) { if ($null -eq $Row[$c]) { '' } else { "$($Row[$c])" } }
    ($values -join ',') | Add-Content -LiteralPath $Csv -Encoding utf8
}

$exe = Join-Path $Tree 'out/latest/bin/camel.exe'

if ($DryRun) {
    $info = $null
    if (Test-Path (Join-Path $Tree 'out/latest/build-info.json')) {
        $info = Get-Content (Join-Path $Tree 'out/latest/build-info.json') -Raw | ConvertFrom-Json
    }
    "tree        : $Tree"
    "HEAD        : $((& git -C $Tree rev-parse --short=10 HEAD).Trim())"
    "revision    : $(if ($null -eq $info) { '(none)' } else { $info.revision })"
    "camel       : $(if (Test-Path $exe) { (Get-FileHash $exe -Algorithm SHA256).Hash.Substring(0,16).ToLower() } else { '(missing)' })"
    "python      : $(if ($PythonExe -ne '') { $PythonExe } else { $Python })"
"python path : $(if ($PyPath -ne '') { $PyPath } else { '(not set)' })"
    "threads     : $Threads (OMP/MKL set to it; the python side prints its own thread count)"
    $sizes = @($N -split ',').Count
    $camelRuns = $(if ($Sides -in @('both', 'camel')) { $sizes * (@($Backends -split ',').Count) * $Reps } else { 0 })
    $peerRuns = $(if ($Sides -in @('both', 'pytorch', 'peer', $PeerLabel)) { $sizes * $Reps } else { 0 })
    "runs        : $camelRuns camel + $peerRuns $PeerLabel"
    "busy now    : $(Get-BusyPercent)% (limit $LoadLimit%)"
    "foreign     : $(@(Get-Process camel -ErrorAction SilentlyContinue).Count) camel process(es)"
    return
}

if ($SelfTest) {
    $t = "BENCH n=1024 steps=8000 loss_first=1.0 loss_last=4.6e-18 train_ns=35700000000`nPYTORCH version=2 threads=16"
    $b = Read-Bench $t
    "selftest: n=$($b.n) seg_ns=$($b.seg_ns) last=$($b.last) checksum='$($b.sum)'"
    if ($b.seg_ns -ne 35700000000) { throw 'selftest: the BENCH line is not read' }
    # The image pipeline row: the segment is `pipeline_ns`, and the checksum is on its own line.
    $pipeline = 'BENCH batch=(?<n>\d+) steps=(?<steps>\d+) pipeline_ns=(?<ns>\d+)'
    $t2 = "BENCH batch=8 steps=64 pipeline_ns=113313000`nchecksum sha256=7b6436b0c98f62380866d9432c2af0ee08ce16a171bda6951aecd95ee1307d61`nNUMPY version=2.4.3 dtype=float32 threads=1"
    $b2 = Read-Bench $t2 -Pattern $pipeline
    "selftest: pipeline batch=$($b2.n) seg_ns=$($b2.seg_ns) last='$($b2.last)' checksum=$($b2.sum)"
    if ($b2.seg_ns -ne 113313000) { throw 'selftest: the pipeline BENCH line is not read' }
    if ($b2.sum -ne '7b6436b0c98f62380866d9432c2af0ee08ce16a171bda6951aecd95ee1307d61') {
        throw 'selftest: the checksum line is not read'
    }
    "selftest: median(5,1,9)=$(Get-Median @(5,1,9)) (expect 5)"
    "selftest: ok"
    return
}

if ($Run) {
    $foreign = @(Get-Process camel -ErrorAction SilentlyContinue)
    if ($foreign.Count -gt 0) { throw "window: $($foreign.Count) camel process(es) already running" }
    $plan = (powercfg /getactivescheme | Out-String)
    if ($plan -notmatch '8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c') { throw "window: active power scheme is not high performance: $($plan.Trim())" }
    $dirty = @(& git -C $Tree status --porcelain 2>$null)
    if ($dirty.Count -ne 0) { throw "window: tree is dirty ($($dirty.Count) line(s))" }
    $busy = Get-BusyPercent
    if ($busy -ge $LoadLimit) {
        if ($Mode -ne 'prelim') { throw "window: busy $busy% is over the limit $LoadLimit%" }
        "window: busy $busy% is over the limit $LoadLimit%, and this run is prelim: the cells are recorded as prelim-not-quiet, not thrown away"
    }
    $head = (& git -C $Tree rev-parse HEAD).Trim()
    $bin = (Get-FileHash $exe -Algorithm SHA256).Hash.Substring(0,16).ToLower()
    "window: HEAD $head, binary $bin, busy $busy%"
    if (-not (Test-Path $Csv)) { ($CsvColumns -join ',') | Set-Content -LiteralPath $Csv -Encoding utf8 }
    else {
        # Rows recorded before the checksum column existed cannot take one: the header is the shape
        # of the file, and appending a wider row under an older header would misread both.
        $header = (Get-Content -LiteralPath $Csv -TotalCount 1)
        if ($header -ne ($CsvColumns -join ',')) { throw "csv: $Csv has an older header; point -Csv at a new file" }
    }
    $mask = Get-CoreMask $Cores
    $camelSeg = @(); $camelCpu = @(); $camelWall = @()
    $pySeg = @(); $pyCpu = @(); $pyWall = @()

    foreach ($n in ($N -split ',')) {
        $n = $n.Trim()
        foreach ($backend in (@($Backends -split ',') | Where-Object { $Sides -in @('both', 'camel') -and $_.Trim() -ne '' })) {
            $backend = $backend.Trim()
            for ($rep = 1; $rep -le $Reps; $rep++) {
                $before = Get-BusyPercent
                $camelArgList = @()
                if ($CamelArgs -ne '') { $camelArgList += @($CamelArgs -split ' ' | Where-Object { $_ -ne '' }) }
                $camelArgList += @($Program, "std::$backend", '--arg', ($CamelSizeWord -replace '\{n\}', $n))
                $r = Invoke-Timed -Exe $exe -ArgList $camelArgList -WorkingDirectory $Tree -Mask $mask -ExtraEnv @{ CAMEL_HOME = (Join-Path $Tree 'out/latest') }
                $after = Get-BusyPercent
                $b = Read-Bench $r.stdout
                $row = @{
                    side = 'camel'; config = $(if ($CamelArgs -ne '') { $CamelArgs } else { 'no -t (pools = cores)' }); n = $n; backend = $backend; rep = $rep
                    wall_ns = $r.wall_ns; cpu_ns = $r.cpu_ns
                    seg_ns = $(if ($b) { $b.seg_ns } else { '' })
                    loss_last = $(if ($b) { $b.last } else { '' })
                    checksum = $(if ($b) { $b.sum } else { '' })
                    gemm = $(if ($b) { $b.gemm } else { '' })
                    load_before_pct = $before; load_after_pct = $after
                    at = (Get-Date).ToString('HH:mm:ss'); rc = $r.rc; pinned = $r.pinned
                    status = 'ok'
                }
                if ($r.rc -ne 0) { $row.status = "rc=$($r.rc)" } elseif ($null -eq $b) { $row.status = 'no-BENCH' }
                elseif ($after -ge $LoadLimit) { $row.status = $(if ($Mode -eq 'prelim') { 'prelim-not-quiet' } else { 'discarded-not-quiet' }) }
                Add-Row $row
                if ($rep -gt 1 -and $row.status -in @('ok', 'prelim-not-quiet')) { $camelSeg += $b.seg_ns; $camelCpu += $r.cpu_ns; $camelWall += $r.wall_ns }
                "  camel n=$n $backend rep=$rep wall=$([math]::Round($r.wall_ns/1e9,3))s cpu=$([math]::Round($r.cpu_ns/1e9,3))s seg=$([math]::Round([double]$row.seg_ns/1e9,3))s [$($row.status)]"
            }
        }
        $pyReps = $(if ($Sides -in @('both', 'pytorch', 'peer', $PeerLabel)) { $Reps } else { 0 })
        for ($rep = 1; $rep -le $pyReps; $rep++) {
            $before = Get-BusyPercent
            $pyExe = $(if ($PythonExe -ne '') { $PythonExe } else { $Python })
            $pyEnv = @{}
            if ($PyPath -ne '') { $pyEnv['PYTHONPATH'] = $PyPath }
            # Built one word at a time: a word that carries spaces is one argument, and the size is
            # substituted rather than concatenated onto its neighbour.
            $peerArgList = @($PytorchScript)
            if ($PeerArgs -ne '') {
                foreach ($piece in ($PeerArgs -split ' ')) {
                    if ($piece -ne '') { $peerArgList += ($piece -replace '\{n\}', $n) }
                }
            }
            $r = Invoke-Timed -Exe $pyExe -ArgList $peerArgList -WorkingDirectory $Tree -Mask $mask -ExtraEnv $pyEnv
            $after = Get-BusyPercent
            $b = Read-Bench $r.stdout
            $row = @{
                side = $PeerLabel; config = "OMP=MKL=$Threads"; n = $n; backend = 'cpu'; rep = $rep
                wall_ns = $r.wall_ns; cpu_ns = $r.cpu_ns
                seg_ns = $(if ($b) { $b.seg_ns } else { '' })
                loss_last = $(if ($b) { $b.last } else { '' })
                checksum = $(if ($b) { $b.sum } else { '' })
                load_before_pct = $before; load_after_pct = $after
                at = (Get-Date).ToString('HH:mm:ss'); rc = $r.rc; pinned = $r.pinned
                status = 'ok'
            }
            if ($r.rc -ne 0) { $row.status = "rc=$($r.rc)" } elseif ($null -eq $b) { $row.status = 'no-BENCH' }
            elseif ($after -ge $LoadLimit) { $row.status = $(if ($Mode -eq 'prelim') { 'prelim-not-quiet' } else { 'discarded-not-quiet' }) }
            Add-Row $row
            if ($rep -gt 1 -and $row.status -in @('ok', 'prelim-not-quiet')) { $pySeg += $b.seg_ns; $pyCpu += $r.cpu_ns; $pyWall += $r.wall_ns }
            "  $PeerLabel n=$n rep=$rep wall=$([math]::Round($r.wall_ns/1e9,3))s cpu=$([math]::Round($r.cpu_ns/1e9,3))s seg=$([math]::Round([double]$row.seg_ns/1e9,3))s [$($row.status)]"
            $lines = @(($r.stdout -split "`r?`n") | Where-Object { $_ -match $PeerLine })
            if ($lines.Count) { "    $($lines[0])" }
        }
    }

    "summary (median of the repetitions after the first):"
    if ($camelSeg.Count) { "  camel   seg=$([math]::Round((Get-Median $camelSeg)/1e9,3))s cpu=$([math]::Round((Get-Median $camelCpu)/1e9,3))s wall=$([math]::Round((Get-Median $camelWall)/1e9,3))s cpu/seg=$([math]::Round((Get-Median $camelCpu)/(Get-Median $camelSeg),2))" }
    if ($pySeg.Count) { "  $PeerLabel seg=$([math]::Round((Get-Median $pySeg)/1e9,3))s cpu=$([math]::Round((Get-Median $pyCpu)/1e9,3))s wall=$([math]::Round((Get-Median $pyWall)/1e9,3))s cpu/seg=$([math]::Round((Get-Median $pyCpu)/(Get-Median $pySeg),2))" }
    if ($camelSeg.Count -and $pySeg.Count) { "  seg ratio camel/$PeerLabel = $([math]::Round((Get-Median $camelSeg)/(Get-Median $pySeg),2))x; cpu ratio = $([math]::Round((Get-Median $camelCpu)/(Get-Median $pyCpu),2))x" }
    "rows -> $Csv"
    return
}

throw 'nothing to do: pass -DryRun, -Run or -SelfTest'