# One cell of the RQ1 matrix on Windows, the same reading the POSIX `run_cell.sh` takes.
#   run_cell.ps1 -Id a1 -Backend fvm|jit|cpp -Size bench [-Reps 3] [-Opt 0]
# Prints one CSV line per repetition:
#   program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
# The process runs pinned to -Cores with high priority; the caller owns the window.
param(
  [Parameter(Mandatory=$true)][string]$Id,
  [Parameter(Mandatory=$true)][string]$Backend,
  [string]$Size = 'bench',
  [int]$Opt = 0,
  [int]$Reps = 3,
  [string]$Cores = '',
  [int]$TimeoutSec = 600,
  [string]$Camel = '',
  [string]$WorkRoot = 'D:\Temp\w1-rq1'
)
$ErrorActionPreference = 'Stop'
$here = 'D:\Projects\Camel-wt\review-1127\benchmarks\rq1\matrix'
$camelExe = if ($Camel) { $Camel } else { 'D:\Projects\Camel-wt\review-1127\out\latest\bin\camel.exe' }
$home_ = 'D:\Projects\Camel-wt\review-1127\out\latest'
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
$argStr = if ($Size -eq 'bench') { $row[4] } else { $row[3] }
$argv = @()
foreach ($a in ($argStr -split '\s+')) { if ($a) { $argv += @('--arg', $a) } }
$expPath = Join-Path $here "expected\$Id-$Size.txt"
$work = Join-Path $WorkRoot ("{0}-{1}-{2}-{3}" -f $Id, $Backend, $Size, $Reps)
New-Item -ItemType Directory -Force -Path $work | Out-Null

function Get-Phases([string]$tp) {
  if (-not (Test-Path $tp)) { return @('NA','NA','NA','NA') }
  $o = & $node (Join-Path $here 'phases.mjs') $tp 2>$null
  if (-not $o) { return @('NA','NA','NA','NA') }
  return ($o -split '\s+')
}
function Read-Text([string]$p) { if (Test-Path $p) { return [IO.File]::ReadAllText($p) } return '' }
function Normalize([string]$p) {
  if (-not (Test-Path $p)) { return '' }
  (Get-Content $p -Raw) -replace "`r", '' -replace '[ \t]+(\r?\n)', '$1' -replace '\s+$', ''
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
  $finished = $proc.WaitForExit($limitSec * 1000)
  if (-not $finished) { try { $proc.Kill($true) } catch { }; $proc.WaitForExit() }
  $t1 = Get-Date
  $o = $outT.Result; $e = $errT.Result
  [IO.File]::WriteAllText($outFile, $o)
  [IO.File]::WriteAllText($errFile, $e)
  return @{ Exit = $(if ($finished) { $proc.ExitCode } else { 124 }); WallMs = ($t1 - $t0).TotalMilliseconds }
}

$passes = @(); if ($Opt -eq 1) { $passes = @('std::opt') }
$results = @()
for ($rep = 1; $rep -le $Reps; $rep++) {
  $tp = Join-Path $work "tp-$rep.json"
  $outFile = Join-Path $work "out-$rep.txt"
  $errFile = Join-Path $work "err-$rep.txt"
  $exec_ms='NA'; $frontend_ms='NA'; $passes_ms='NA'; $startup_ms='NA'; $wall_ms='NA'; $translate_ms='NA'; $compile_ms='NA'
  $detail = ''
  if ($Backend -eq 'cpp') {
    $progCpp = Join-Path $work "prog-$rep.cpp"
    $buildLog = Join-Path $work "build-$rep.log"
    $rc = Invoke-Pinned $camelExe (@($file) + $passes + @('std::cpp','std::nop',"--time-phases=$tp")) $progCpp $buildLog $null $null $TimeoutSec
    $ph = Get-Phases $tp
    $frontend_ms = $ph[0]; $passes_ms = $ph[1]; $translate_ms = $ph[3]
    if (-not (Test-Path $outFile)) { '' | Set-Content $outFile -Encoding utf8NoBOM }
    if (-not (Test-Path $errFile)) { '' | Set-Content $errFile -Encoding utf8NoBOM }
    if ($rc.Exit -eq 0) {
      $progExe = Join-Path $work "prog-$rep.exe"
      $inc = @('-I', (Join-Path $home_ 'include'))
      $link = @()
      $log = [IO.File]::ReadAllText($buildLog)
      if ($log -match 'TranslationLinksRuntime') { $link = @('-L', (Join-Path $home_ 'libs'), '-llibcamel') }
      $cl = Invoke-Pinned $clang (@('-std=c++20','-O2','-ffp-contract=off') + $inc + @($progCpp) + $link + @('-o', $progExe)) (Join-Path $work "clang-$rep.out") (Join-Path $work "clang-$rep.err") $null $null 300
      $compile_ms = ('{0:F1}' -f $cl.WallMs)
      if ($cl.Exit -eq 0) {
        $run = Invoke-Pinned $progExe $argv $outFile $errFile 'CAMEL_TIME' '1' $TimeoutSec
        $wall_ms = ('{0:F1}' -f $run.WallMs)
        $rc = $run
        if ($run.Exit -eq 0) {
          $errTxt = [IO.File]::ReadAllText($errFile)
          $m = [regex]::Match($errTxt, 'camel-time exec_ns=(\d+)')
          if ($m.Success) {
            $exec_ms = ('{0:F1}' -f ([double]$m.Groups[1].Value / 1e6))
            $startup_ms = ('{0:F1}' -f ($run.WallMs - [double]$exec_ms))
          }
        }
      } else { $rc = @{ Exit = 'build'; WallMs = 0 }; Copy-Item (Join-Path $work "clang-$rep.err") $errFile -ErrorAction SilentlyContinue }
    }
  } else {
    $run = Invoke-Pinned $camelExe (@($file) + $passes + @("std::$Backend") + $argv + @("--time-phases=$tp")) $outFile $errFile $null $null $TimeoutSec
    $wall_ms = ('{0:F1}' -f $run.WallMs)
    $ph = Get-Phases $tp
    $frontend_ms = $ph[0]; $passes_ms = $ph[1]; $exec_ms = $ph[2]
    if ($ph[0] -ne 'NA') { $startup_ms = ('{0:F1}' -f ($run.WallMs - [double]$ph[0] - [double]$ph[1] - [double]$ph[2])) }
    $rc = $run
  }
  if ($rc.Exit -eq 124) { $status = 'timeout'; $detail = "no result within ${TimeoutSec}s" }
  elseif ($rc.Exit -ne 0) {
    $status = 'refused'
    $txt = ((Read-Text $errFile) + (Read-Text $outFile))
    $line = ($txt -split "`n" | Where-Object { $_ -match 'error(\[|:)' } | Select-Object -First 1)
    if (-not $line) { $line = (($txt -split "`n" | Where-Object { $_.Trim() } | Select-Object -First 2) -join ' ') }
    $detail = ($line -replace ',', ';')
    if ($detail.Length -gt 300) { $detail = $detail.Substring(0, 300) }
  }
  elseif ((Normalize $outFile) -eq (Normalize $expPath)) { $status = 'same' }
  else { $status = 'different'; $detail = 'got: ' + ((Normalize $outFile) -split "`n" | Select-Object -First 2) -join '|' }
  if ($status -ne 'same') { $exec_ms = 'NA'; $startup_ms = 'NA' }
  $optName = if ($Opt -eq 1) { 'opt' } else { 'plain' }
  $results += ('{0},{1},{2},{3},{4},{5},{6},{7},{8},{9},{10},{11},{12}' -f $Id,$Backend,$optName,$Size,$status,$exec_ms,$frontend_ms,$passes_ms,$startup_ms,$wall_ms,$translate_ms,$compile_ms,$detail)
}
$results | ForEach-Object { $_ }