# One cell of the RQ1 matrix on Windows, the same reading the POSIX `run_cell.sh` takes.
#   run_cell.ps1 -Id a1 -Backend fvm|jit|cpp -Size bench [-Reps 3] [-Opt 0]
# Prints one CSV line per repetition:
#   program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
# The process runs pinned to -Cores with high priority; the caller owns the window.
# Time columns (milliseconds; README.md "Time columns" has the whole table):
#   exec_ms   the in-process execution: the scheduling stage's `pass` row of `camel --time-phases`,
#             or the `camel-time` line a std::cpp program writes with CAMEL_TIME=1.
#   frontend_ms, passes_ms, translate_ms   the timeline's other depth-0 rows.
#   startup_ms   **whole process wall clock minus the interval the program spends inside its own
#             `main` body** (the paper's definition). What is left is the loader, the runtime's
#             start-up, everything before `main` runs and the exit path. Camel back ends: the
#             scheduling stage is the body, so the cell subtracts `exec_ms` from the process wall.
#             cpp: `main-body.mjs` writes an instrumented copy of the generated source whose stderr
#             line `CAMEL_MAIN_BODY_NS=<n>` is that interval -- the same insertion as
#             `cpp-three-part.mjs`. Pages that carry the earlier `wall - exec - frontend - passes`
#             reading are frozen at it; do not mix them with this one.
param(
  [Parameter(Mandatory=$true)][string]$Id,
  [Parameter(Mandatory=$true)][string]$Backend,
  [string]$Size = 'bench',
  [int]$Opt = 0,
  [int]$Reps = 3,
  # Callers that pin the scheduler's thread count pass it here; 0 leaves the command exactly as it was.
  # Tools that read `prl` off a fixed thread count use the same number on the same cores.
  [int]$Threads = 0,
  [string]$Cores = '',
  [int]$TimeoutSec = 600,
  [string]$Camel = '',
  [string]$WorkRoot = 'D:\Temp\w1-rq1',
  # A JSON-lines file to append this cell's own record to: whether it timed out, which process tree
  # was ended by the timeout, the peak working set the process reached, and the tree it ran on.
  # Off by default, so a caller that only wants the CSV line sees exactly what it saw before.
  [string]$MetaFile = '',
  # A cell whose process grows past this is ended on the spot and reported as `memory_blowup`, so a
  # runaway optimizer on a size the protocol does not allow cannot take the machine with it.
  [int]$MemLimitGB = 8
)
$ErrorActionPreference = 'Stop'
# The matrix's own directory, so the script runs wherever the matrix is checked out. The program
# paths in programs.tsv are relative (`../binary-trees/model.cml`): a copy of this directory alone
# does not resolve them, and the cell then dies with "Cannot open file" before any backend sees it.
$here = $PSScriptRoot
if (-not $Camel) {
  $Camel = Join-Path (Resolve-Path (Join-Path $here '..\..\..')) 'out\latest\bin\camel.exe'
}
$camelExe = $Camel
$home_ = Split-Path (Split-Path $camelExe -Parent) -Parent
if (-not (Test-Path $camelExe)) { throw "camel not found: $camelExe (build the tree, or pass -Camel)" }
$clang = 'G:\DevEnvs\LLVM\bin\clang++.exe'
$node = (Get-Command node).Source

$row = $null
Get-Content (Join-Path $here 'programs.tsv') | ForEach-Object {
  if ($_ -and -not $_.StartsWith('id')) {
    $c = $_ -split "`t"
    if ($c[0] -eq $Id) { $row = $c }
  }
}
if (-not $row) { throw "unknown id $Id" }
$file = Join-Path $here $row[2]
if (-not (Test-Path $file)) {
  throw "program not found: $file -- the matrix's relative program paths only resolve in the tree it was written for, not in a copy of benchmarks/rq1/matrix alone"
}
$argStr = if ($Size -eq 'bench') { $row[4] } else { $row[3] }
$argv = @()
foreach ($a in ($argStr -split '\s+')) { if ($a) { $argv += @('--arg', $a) } }
$expPath = Join-Path $here "expected\$Id-$Size.txt"
# One directory per run, stamped: a reused directory kept the previous run's artifacts, and a failed
# cell then read as "the exe was built, it just printed nothing".
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$work = Join-Path $WorkRoot ("{0}-{1}-{2}-{3}-{4}" -f $Id, $Backend, $Size, $Reps, $stamp)
if (Test-Path $work) { Remove-Item -Path $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $work | Out-Null

function Get-Phases([string]$tp) {
  if (-not (Test-Path $tp)) { return @('NA','NA','NA','NA') }
  $o = & $node (Join-Path $here 'phases.mjs') $tp 2>$null
  if (-not $o) { return @('NA','NA','NA','NA') }
  return ($o -split '\s+')
}
function Read-Text([string]$p) { if (Test-Path $p) { return [IO.File]::ReadAllText($p) } return '' }
function Get-LinkLibraries([string]$source) {
  $line = [IO.File]::ReadAllLines($source) | Where-Object { $_ -like '// CAMEL_LINK: *' } | Select-Object -First 1
  if (-not $line) { throw 'the generated C++ has no CAMEL_LINK manifest' }
  $m = [regex]::Match($line, 'libraries=([^;]*)')
  if (-not $m.Success) { throw 'the CAMEL_LINK manifest names no libraries' }
  $names = @($m.Groups[1].Value -split ',' | Where-Object { $_ })
  if ($names.Count -eq 0) { throw 'the CAMEL_LINK manifest names no libraries' }
  return $names
}
function Resolve-Archive([string]$name, [string]$libs) {
  $stem = if ($name -eq 'camel-kernel') { 'camel-kernel-static' } elseif ($name -eq 'camel-std') { 'camel-std-static' } elseif ($name -eq 'fmt') { 'fmt' } elseif ($name.StartsWith('camel-module-')) { "$name-static" } else { throw "the CAMEL_LINK manifest names an unknown library '$name'" }
  $archive = Join-Path $libs ($stem + '.lib')
  if (-not (Test-Path $archive)) { throw "the CAMEL_LINK manifest names $archive, which is not installed" }
  return $archive
}
function Normalize([string]$p) {
  if (-not (Test-Path $p)) { return '' }
  $t = (Get-Content $p -Raw) -replace "`r", '' -replace '[ \t]+(\r?\n)', '$1' -replace '\s+$', ''
  # The D rows print their own timing on the same line as the value that is being checked
  # (`BENCH n=2048 steps=8000 loss_last=... train_ns=41616037200`). That number is the program's own
  # duration: it differs on every run, so comparing it as text made every D cell read as `different`
  # and threw away a good `exec_ms`. Blank the field on both sides -- what is compared stays the
  # loss the training reached and the pipeline's checksum, which are the parts that must not move.
  if ($Id -in @('d1', 'd2', 'd3')) { $t = $t -replace '(train_ns|pipeline_ns)=\d+', '$1=<own timing>' }
  # `GEMM gemm=<path>` names the matrix-multiplication kernel this installation opened. That is a
  # property of the install, not a result of the run: the same program on a host whose install has no
  # library prints the fallback kernel there, and the expected file carries no such line at all. Drop the
  # fragment, and record which kernel this host got in the page.
  $t = $t -replace '[\r\n]*GEMM gemm=[^\r\n]*', ''
  return $t
}
# Runs a process pinned and at high priority; returns @{ Exit; WallMs; Stdout; Stderr }
function Invoke-Pinned([string]$exe, [string[]]$argv, [string]$outFile, [string]$errFile, [string]$envName, [string]$envValue, [int]$limitSec) {
  $psi = New-Object System.Diagnostics.ProcessStartInfo
  $psi.FileName = $exe
  $psi.ArgumentList.Clear()
  foreach ($a in $argv) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.WorkingDirectory = $here
  if ($envName) { $psi.EnvironmentVariables[$envName] = $envValue }
  $proc = [System.Diagnostics.Process]::Start($psi)
  try { $proc.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High } catch { }
  if ($Cores) {
    [long]$mask = 0
    foreach ($c in ($Cores -split '[,\s]+')) { if ($c) { $mask = $mask -bor ([long]1 -shl [int]$c) } }
    try { $proc.ProcessorAffinity = [IntPtr]$mask } catch { }
  }
  $t0 = Get-Date
  $outT = $proc.StandardOutput.ReadToEndAsync()
  $errT = $proc.StandardError.ReadToEndAsync()
  # Waiting in slices rather than one `WaitForExit(limit)`: the wait has to keep reading the peak
  # working set (the matrix records it per cell) and it has to notice a runaway before the machine
  # does. A cell whose process grows past the limit is ended the same way a timeout is.
  $timedOut = $false; $memoryBlowup = $false; $killed = $null; $peak = [long]0
  $deadline = $t0.AddSeconds($limitSec)
  while ($true) {
    if ($proc.WaitForExit(25)) { break }
    try { $ws = $proc.PeakWorkingSet64; if ($ws -gt $peak) { $peak = $ws } } catch { }
    if ($peak -gt ([long]$MemLimitGB * 1GB)) { $memoryBlowup = $true; break }
    if ((Get-Date) -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut -or $memoryBlowup) {
    # The tree, not the child: on this host `camel.exe` outlives a killed parent often enough that a
    # timeout that ended only the direct child left a 52.2 GB process behind. `taskkill /T /F` by the
    # recorded pid is the same ending `test/tools/kill-tree.mjs` gives its children; nothing here
    # matches by process name.
    $killed = $proc.Id
    $null = & taskkill /pid $proc.Id /T /F 2>&1
    try { if (-not $proc.HasExited) { $proc.Kill($true) } } catch { }
    try { $proc.WaitForExit(10000) } catch { }
  }
  $t1 = Get-Date
  # A cell short enough to finish inside one poll slice never entered the sampling loop, and a peak
  # of 0 in the record would read as "not measured" on exactly the cheap cells. Read it once more
  # after the exit: the peak is still on the process object then.
  try { $ws = $proc.PeakWorkingSet64; if ($ws -gt $peak) { $peak = $ws } } catch { }
  $o = $outT.Result; $e = $errT.Result
  [IO.File]::WriteAllText($outFile, $o)
  [IO.File]::WriteAllText($errFile, $e)
  $exitCode = if ($timedOut) { 124 } elseif ($memoryBlowup) { 125 } else { $proc.ExitCode }
  return @{ Exit = $exitCode; WallMs = ($t1 - $t0).TotalMilliseconds; TimedOut = $timedOut; MemoryBlowup = $memoryBlowup; Killed = $killed; PeakBytes = $peak }
}

$passes = @(); if ($Opt -eq 1) { $passes = @('std::opt') }
# A CLI option has to sit before the input file: everything after it is read as a pass.
$cli = @(); if ($Threads -gt 0) { $cli = @('-t', [string]$Threads) }
$results = @()
for ($rep = 1; $rep -le $Reps; $rep++) {
  $tp = Join-Path $work "tp-$rep.json"
  $outFile = Join-Path $work "out-$rep.txt"
  $errFile = Join-Path $work "err-$rep.txt"
  $exec_ms='NA'; $frontend_ms='NA'; $passes_ms='NA'; $startup_ms='NA'; $wall_ms='NA'; $translate_ms='NA'; $compile_ms='NA'
  $detail = ''
  $buildLog = ''
  if ($Backend -eq 'cpp') {
    $progCpp = Join-Path $work "prog-$rep.cpp"
    $buildLog = Join-Path $work "build-$rep.log"
    $rc = Invoke-Pinned $camelExe ($cli + @($file) + $passes + @('std::cpp','std::nop',"--time-phases=$tp")) $progCpp $buildLog $null $null $TimeoutSec
    $ph = Get-Phases $tp
    $frontend_ms = $ph[0]; $passes_ms = $ph[1]; $translate_ms = $ph[3]
    if (-not (Test-Path $outFile)) { '' | Set-Content $outFile -Encoding utf8NoBOM }
    if (-not (Test-Path $errFile)) { '' | Set-Content $errFile -Encoding utf8NoBOM }
    if ($rc.Exit -eq 0) {
      $progExe = Join-Path $work "prog-$rep.exe"
      $inc = @('-I', (Join-Path $home_ 'include'))
      # The generated source's CAMEL_LINK manifest names the archives to link: every program has
      # camel-kernel-static, and a bridged program also names camel-std-static, fmt and its module
      # archives. They are static, so the executable needs no PATH entry for libcamel.
      $link = @()
      try {
        foreach ($libName in (Get-LinkLibraries $progCpp)) {
          $link += (Resolve-Archive $libName (Join-Path $home_ 'libs'))
        }
      } catch {
        Add-Content -Path $buildLog -Value $_.Exception.Message
      }
      $progTimed = Join-Path $work "prog-$rep.timed.cpp"
      # The copy that gets built is the instrumented one: its stderr carries the `main` body
      # interval, and its stdout is the cell's program exactly, so the status check is unchanged.
      $instrument = Invoke-Pinned (Get-Command node).Source @((Join-Path $here 'main-body.mjs'), $progCpp, $progTimed) (Join-Path $work "instrument-$rep.out") (Join-Path $work "instrument-$rep.err") $null $null 120
      $cl = Invoke-Pinned $clang (@('-std=c++20','-O2','-ffp-contract=off') + $inc + @($progTimed) + $link + @('-o', $progExe)) (Join-Path $work "clang-$rep.out") (Join-Path $work "clang-$rep.err") $null $null 300
      if ($instrument.Exit -ne 0) { $cl = @{ Exit = 'build'; WallMs = 0 }; Copy-Item (Join-Path $work "instrument-$rep.err") (Join-Path $work "clang-$rep.err") -ErrorAction SilentlyContinue }
      $compile_ms = ('{0:F1}' -f $cl.WallMs)
      if ($cl.Exit -eq 0) {
        $run = Invoke-Pinned $progExe $argv $outFile $errFile 'CAMEL_TIME' '1' $TimeoutSec
        $wall_ms = ('{0:F1}' -f $run.WallMs)
        $rc = $run
        if ($run.Exit -eq 0) {
          $errTxt = [IO.File]::ReadAllText($errFile)
          $m = [regex]::Match($errTxt, 'camel-time exec_ns=(\d+)')
          if ($m.Success) { $exec_ms = ('{0:F1}' -f ([double]$m.Groups[1].Value / 1e6)) }
          # whole process wall - the interval inside `main` (the instrumented copy's stderr line).
          $body = [regex]::Match($errTxt, 'CAMEL_MAIN_BODY_NS=(\d+)')
          if ($body.Success) { $startup_ms = ('{0:F1}' -f ($run.WallMs - [double]$body.Groups[1].Value / 1e6)) }
        }
      } else { $rc = @{ Exit = 'build'; WallMs = 0 }; Copy-Item (Join-Path $work "clang-$rep.err") $errFile -ErrorAction SilentlyContinue }
    }
  } else {
    $run = Invoke-Pinned $camelExe ($cli + @($file) + $passes + @("std::$Backend") + $argv + @("--time-phases=$tp")) $outFile $errFile $null $null $TimeoutSec
    $wall_ms = ('{0:F1}' -f $run.WallMs)
    $ph = Get-Phases $tp
    $frontend_ms = $ph[0]; $passes_ms = $ph[1]; $exec_ms = $ph[2]
    # whole process wall - the scheduling stage, which is the program's own `main` body here.
    if ($ph[2] -ne 'NA') { $startup_ms = ('{0:F1}' -f ($run.WallMs - [double]$ph[2])) }
    $rc = $run
  }
  if ($rc.Exit -eq 125) { $status = 'memory_blowup'; $detail = "peak working set passed ${MemLimitGB} GB; the tree of pid $($rc.Killed) was ended" }
  elseif ($rc.Exit -eq 124) { $status = 'timeout'; $detail = "no result within ${TimeoutSec}s; the tree of pid $($rc.Killed) was ended" }
  elseif ($rc.Exit -ne 0) {
    $status = 'refused'
    # The camel invocation's stderr is build-N.log: a frontend refusal says nothing in err-N.txt,
    # and reading only the run's output left "refused" with an empty detail.
    $txt = ((Read-Text $buildLog) + (Read-Text $errFile) + (Read-Text $outFile))
    $line = ($txt -split "`n" | Where-Object { $_ -match 'error(\[|:)' } | Select-Object -First 1)
    if (-not $line) { $line = (($txt -split "`n" | Where-Object { $_.Trim() } | Select-Object -First 2) -join ' ') }
    $detail = ($line -replace ',', ';')
    if (-not $detail -and $rc.Exit -is [int]) {
      $code = [uint32]$rc.Exit
      $detail = 'exit code {0} (0x{1:X8}){2}' -f $rc.Exit, $code, $(if ($code -eq 0xC0000135) { ': the program did not start, a DLL it needs was not found' } else { '' })
    }
    if ($detail.Length -gt 300) { $detail = $detail.Substring(0, 300) }
  }
  elseif ((Normalize $outFile) -eq (Normalize $expPath)) { $status = 'same' }
  else { $status = 'different'; $detail = 'got: ' + ((Normalize $outFile) -split "`n" | Select-Object -First 2) -join '|' }
  if ($status -ne 'same') { $exec_ms = 'NA'; $startup_ms = 'NA' }
  $optName = if ($Opt -eq 1) { 'opt' } else { 'plain' }
  if ($MetaFile) {
    # One JSON line per repetition: what the cell cost, whether anything had to be ended, and under
    # which process tree. `wall_ms` is the wall clock up to the moment the cell stopped -- for a cell
    # that was ended, that is "ran until killed", not a duration the program finished in.
    $rec = [ordered]@{
      row = $Id; backend = $Backend; opt = $optName; size = $Size; rep = $rep
      status = $status
      timed_out = [bool]$rc.TimedOut
      killed = $rc.Killed
      memory_blowup = [bool]$rc.MemoryBlowup
      peak_working_set_bytes = if ([long]$rc.PeakBytes -gt 0) { [long]$rc.PeakBytes } else { $null }
      wall_ms_until_stopped = if ($wall_ms -ne 'NA') { [double]$wall_ms } else { $null }
      cores = $Cores; threads = $Threads; host = $env:COMPUTERNAME
    }
    ($rec | ConvertTo-Json -Compress) | Add-Content $MetaFile -Encoding utf8
  }
  $results += ('{0},{1},{2},{3},{4},{5},{6},{7},{8},{9},{10},{11},{12}' -f $Id,$Backend,$optName,$Size,$status,$exec_ms,$frontend_ms,$passes_ms,$startup_ms,$wall_ms,$translate_ms,$compile_ms,$detail)
}
$results | ForEach-Object { $_ }