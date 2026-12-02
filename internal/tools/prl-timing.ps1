#Requires -Version 7.0
<#
.SYNOPSIS
  The window harness for the three prl timing criteria: T_S, T_1 and T_P.

.DESCRIPTION
  These three numbers are only comparable when they are taken in a window on the owner's
  workstation (iron law 22: the build machine decides right and wrong, not fast and slow).  This
  script is the instrument for that window and nothing else: it refuses to report anything unless
  every precondition of the window holds, and it repeats every configuration so that a single run
  can never become a reading.

  The three quantities are the ones of docs/design/parallel-scheduling/README.cn.md:40-42, quoted
  rather than renamed:

    T_S   the fastest serial implementation, `std::fvm`, one thread   <program> std::fvm -t 1
    T_1   `std::prl` on one worker thread                            <program> std::prl -t 1
    T_P   `std::prl` on P worker threads                             <program> std::prl -t P

  and the ratios the design page asks for follow from them: working overhead T_1/T_S (criterion:
  <= 1.1), absolute speedup T_S/T_P, self scaling T_1/T_P.  The script reports `ratio_ts_over_t1`
  = T_S/T_1, the reciprocal of the overhead, so a value below 1 means one-thread `std::prl` is
  slower than the serial engine; the criterion T_1/T_S <= 1.1 is the same statement as
  T_S/T_1 >= 0.909.  No verdict about "faster" or "slower" is written here: the numbers are the
  reading, and the window is the only place they may come from.

  What one run of this script does:

    1. It checks and prints the window's preconditions: the power plan is high performance, this
       process runs at HIGH_PRIORITY_CLASS, no other camel process is alive, the cores asked for
       exist, P does not oversubscribe them, and -Runs is at least 5.  Any failure prints
       `verdict=不可比` with the reason and exits 3; nothing is measured then.
    2. It checks equivalence first (the rule of the recipe page): the output of `std::nvm` and of
       `std::prl -t P` on the program must be byte-identical, and both must exit 0 with no
       diagnostic.  A configuration that differs is not timed at all.
    3. It measures the three configurations, -Runs times each, every run pinned to the cores given
       (and the affinity read back), every run's wall clock taken from the process's own start and
       exit times; it prints the median and the quartiles of each configuration.
    4. It writes timing.json with the cores, the priority class, the power plan, the binary's
       sha256, the run count, the three distributions, the ratio and the verdict.

  The night of 2026-12-03 runs exactly one command (from the tree on the workstation):

    pwsh -NoProfile -File internal\tools\prl-timing.ps1 ^
      -Cores 0,2,4,6 -Runs 30 -Program benchmarks\parallel\cases\fib.cml -Threads 4

  `-DryRun` stops after step 1 and prints the three command shapes it would run; it is what shows
  that a machine which is not the window (a build host among them) reports 不可比 instead of a
  number.

.PARAMETER Cores
  The logical cores every run is pinned to, as core numbers (0,2,4,6), not a mask.  The mask that
  goes into the reading is computed from them and printed.  Required unless -DryRun is given on a
  machine that fails the gate earlier anyway.

.PARAMETER Runs
  Runs per configuration; default 30 (the recipe page asks for 5, the item asks for 20 in its
  functional criteria; 30 is the instrument's default so that a run is never a reading).

.PARAMETER Program
  The program measured.  Default benchmarks\parallel\cases\fib.cml.

.PARAMETER Threads
  P for T_P.  Default: the number of cores given.  A P larger than the cores is refused (an
  oversubscribed reading is not a reading).

.PARAMETER CamelHome
  The installation root (the one holding bin\ and libs\).  Default: $env:CAMEL_HOME.

.PARAMETER OutFile
  Where timing.json is written.  Default: timing.json in the current directory.

.PARAMETER DryRun
  Check the preconditions and stop.  Writes nothing and measures nothing.

.EXAMPLE
  pwsh -NoProfile -File internal\tools\prl-timing.ps1 -Cores 0,2,4,6 -Runs 30 -DryRun
#>
[CmdletBinding()]
param(
    [string[]] $Cores = @(),
    [int] $Runs = 30,
    [string] $Program = 'benchmarks\parallel\cases\fib.cml',
    [int] $Threads = 0,
    [string] $CamelHome = '',
    [string] $OutFile = 'timing.json',
    [switch] $DryRun
)

$ErrorActionPreference = 'Stop'
$script:Gate = [System.Collections.Generic.List[object]]::new()

function Add-Gate {
    param([string] $Name, [bool] $Ok, [string] $Detail)
    $script:Gate.Add([pscustomobject]@{ name = $Name; ok = $Ok; detail = $Detail })
    $state = if ($Ok) { 'ok' } else { 'FAIL' }
    Write-Host ("[prl-timing] gate {0,-14} {1,-4} {2}" -f $Name, $state, $Detail)
}

function Get-FirstFailure {
    $bad = $script:Gate | Where-Object { -not $_.ok } | Select-Object -First 1
    if ($bad) { return $bad }
    return $null
}

function Exit-Incomparable {
    param([string] $Reason, [string] $Detail)
    Write-Host ("[prl-timing] verdict=不可比 reason={0}" -f $Reason)
    if ($Detail) { Write-Host ("[prl-timing] detail: {0}" -f $Detail) }
    Write-Host '[prl-timing] 不可比的数不是读数：这一跑不产生任何计时结论。'
    exit 3
}

# --- the numbers a reading has to carry -------------------------------------------------------

function Get-Median {
    param([double[]] $Values)
    $s = @($Values | Sort-Object)
    $n = $s.Count
    if ($n -eq 0) { return [double]::NaN }
    if ($n % 2 -eq 1) { return [double]$s[($n - 1) / 2] }
    return ([double]$s[$n / 2 - 1] + [double]$s[$n / 2]) / 2.0
}

function Get-Quartile {
    # Linear interpolation between the closest ranks (the definition R and numpy share), so that a
    # quartile is not a choice of one of the two middle samples.
    param([double[]] $Values, [double] $Q)
    $s = @($Values | Sort-Object)
    $n = $s.Count
    if ($n -eq 0) { return [double]::NaN }
    $pos = ($n - 1) * $Q
    $lo = [math]::Floor($pos)
    $hi = [math]::Ceiling($pos)
    if ($lo -eq $hi) { return [double]$s[[int]$lo] }
    $w = $pos - $lo
    return ([double]$s[[int]$lo]) * (1.0 - $w) + ([double]$s[[int]$hi]) * $w
}

function Get-Distribution {
    param([double[]] $Values)
    $s = @($Values | Sort-Object)
    $median = Get-Median $s
    $min = [double]$s[0]
    $max = [double]$s[$s.Count - 1]
    return [ordered]@{
        median_s      = [math]::Round($median, 6)
        q1_s          = [math]::Round((Get-Quartile $s 0.25), 6)
        q3_s          = [math]::Round((Get-Quartile $s 0.75), 6)
        min_s         = [math]::Round($min, 6)
        max_s         = [math]::Round($max, 6)
        dispersion    = [math]::Round((($max - $min) / $median), 6)
        n             = $s.Count
        seconds       = @($s | ForEach-Object { [math]::Round($_, 6) })
    }
}

function Get-CoreMask {
    param([int[]] $CoreNumbers)
    [long]$mask = 0
    foreach ($c in $CoreNumbers) { $mask = $mask -bor ([long]1 -shl $c) }
    return $mask
}

# --- one measurement ---------------------------------------------------------------------------

function Invoke-OneRun {
    param(
        [string] $CamelExe,
        [string[]] $ArgumentList,
        [long] $AffinityMask,
        [string] $StdoutPath,
        [string] $StderrPath
    )
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $CamelExe -ArgumentList $ArgumentList -PassThru `
        -WindowStyle Hidden -RedirectStandardOutput $StdoutPath -RedirectStandardError $StderrPath
    $pinned = $false
    try {
        $p.ProcessorAffinity = [IntPtr]$AffinityMask
        $p.PriorityClass = 'High'
        $readBack = [long]$p.ProcessorAffinity
        $pinned = ($readBack -eq $AffinityMask)
    } catch {
        # The process ended before the pin landed.  Such a run is not a measurement: it is
        # discarded and repeated, never counted (a run that was not pinned is not a run of this
        # configuration).
        $pinned = $false
    }
    $p.WaitForExit()
    $sw.Stop()
    $start = $null; $end = $null
    try { $start = $p.StartTime; $end = $p.ExitTime } catch { }
    $seconds = if ($start -and $end) { ($end - $start).TotalSeconds } else { $sw.Elapsed.TotalSeconds }
    return [pscustomobject]@{
        seconds  = [double]$seconds
        wall     = [double]$sw.Elapsed.TotalSeconds
        exit     = $p.ExitCode
        pinned   = $pinned
        affinity = $AffinityMask
    }
}

function Measure-Configuration {
    param(
        [string] $Label,
        [string] $CamelExe,
        [string[]] $ArgumentList,
        [long] $AffinityMask,
        [int] $Wanted,
        [string] $ScratchDir
    )
    $values = [System.Collections.Generic.List[double]]::new()
    $codes = [System.Collections.Generic.List[int]]::new()
    $discarded = 0
    $attempts = 0
    $out = Join-Path $ScratchDir ("{0}.stdout" -f $Label)
    $err = Join-Path $ScratchDir ("{0}.stderr" -f $Label)
    while ($values.Count -lt $Wanted) {
        $attempts++
        if ($attempts -gt ($Wanted * 4 + 20)) {
            Exit-Incomparable -Reason "run-never-pinned" -Detail "$Label could not pin a run to the cores in $attempts attempts"
        }
        $run = Invoke-OneRun -CamelExe $CamelExe -ArgumentList $ArgumentList -AffinityMask $AffinityMask `
            -StdoutPath $out -StderrPath $err
        if (-not $run.pinned) { $discarded++; continue }
        if ($run.exit -ne 0) {
            $text = ''
            if (Test-Path $err) { $text = (Get-Content -Raw $err) }
            Exit-Incomparable -Reason "run-failed" -Detail "$Label exit=$($run.exit) stderr=$text"
        }
        $values.Add($run.seconds)
        $codes.Add($run.exit)
    }
    $d = Get-Distribution $values.ToArray()
    Write-Host ("[prl-timing] {0}: median={1:N3}s q1={2:N3}s q3={3:N3}s min={4:N3}s max={5:N3}s dispersion={6:P1} n={7} discarded={8}" -f `
        $Label, $d.median_s, $d.q1_s, $d.q3_s, $d.min_s, $d.max_s, $d.dispersion, $d.n, $discarded)
    return [ordered]@{
        label      = $Label
        command    = (@($CamelExe) + $ArgumentList) -join ' '
        distribution = $d
        exit_codes = @($codes)
        discarded  = $discarded
    }
}

# --- the window's preconditions ----------------------------------------------------------------

$onWindows = $true
if ($null -ne $IsWindows) { $onWindows = [bool]$IsWindows }

Add-Gate -Name 'platform' -Ok $onWindows -Detail ("windows={0}" -f $onWindows)
if (-not $onWindows) {
    Exit-Incomparable -Reason 'not-windows' -Detail 'the window is a Windows workstation: power plan, HIGH_PRIORITY_CLASS and ProcessorAffinity are Windows facts'
}

# Power plan: the machine must already be on high performance; this script does not switch it,
# because a measurement tool that changes the machine's state is a second thing to reason about.
$planName = 'unknown'
$planGuid = 'unknown'
try {
    $scheme = (& powercfg /getactivescheme) 2>&1 | Out-String
    if ($scheme -match '([0-9a-fA-F-]{36})') { $planGuid = $Matches[1] }
    if ($scheme -match '\(([^)]+)\)') { $planName = $Matches[1].Trim() }
} catch {
    $planName = 'unavailable'
}
$highPerformance = ($planGuid -eq '8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c') -or ($planName -match '高性能|High performance')
Add-Gate -Name 'power_plan' -Ok $highPerformance -Detail ("name={0} guid={1}" -f $planName, $planGuid)

$priority = 'unknown'
try {
    $self = [System.Diagnostics.Process]::GetCurrentProcess()
    try { $self.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High } catch { }
    $priority = $self.PriorityClass.ToString()
} catch { $priority = 'unavailable' }
Add-Gate -Name 'priority' -Ok ($priority -eq 'High') -Detail ("process priority class={0} (want High, HIGH_PRIORITY_CLASS)" -f $priority)

$otherCamel = @()
try {
    $otherCamel = @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -match '^camel' -and $_.Id -ne $PID
    })
} catch { }
Add-Gate -Name 'idle_camel' -Ok ($otherCamel.Count -eq 0) -Detail ("other camel processes={0}{1}" -f $otherCamel.Count, $(if ($otherCamel.Count) { ' -> ' + (($otherCamel | ForEach-Object { "$($_.ProcessName)#$($_.Id)" }) -join ', ') } else { '' }))

$logical = 0
try { $logical = [int](Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors } catch { $logical = [Environment]::ProcessorCount }
# The cores are written as core numbers ("0,2,4,6"), not as a mask: a mask is something the reader
# of the reading would have to decode.  `-File` hands the whole "0,2,4,6" in one argument, so the
# numbers are split here rather than bound by the parameter type.
$coreNumbers = @()
$coreParseError = ''
foreach ($token in $Cores) {
    foreach ($piece in ($token -split ',')) {
        $s = $piece.Trim()
        if ($s -eq '') { continue }
        $v = 0
        if ([int]::TryParse($s, [ref]$v)) { $coreNumbers += $v } else { $coreParseError = "cores='$s' is not a core number" }
    }
}
$coresGiven = ($coreNumbers.Count -gt 0) -and ($coreParseError -eq '')
$badCores = @($coreNumbers | Where-Object { $_ -lt 0 -or $_ -ge $logical })
$coresValid = $coresGiven -and ($badCores.Count -eq 0)
Add-Gate -Name 'cores' -Ok $coresValid -Detail ("asked={0} logical_cores={1}{2}" -f ($coreNumbers -join ','), $logical, $(if ($coreParseError) { ' -> ' + $coreParseError } else { '' }))

$p = if ($Threads -gt 0) { $Threads } else { $coreNumbers.Count }
$pOk = $coresGiven -and $p -ge 1 -and $p -le $coreNumbers.Count
Add-Gate -Name 'threads' -Ok $pOk -Detail ("P={0} cores_given={1} (P must not oversubscribe the pinned cores)" -f $p, $coreNumbers.Count)

$runsOk = $Runs -ge 5
Add-Gate -Name 'runs' -Ok $runsOk -Detail ("runs={0} (at least 5: one run is never a reading)" -f $Runs)

$camelHomeResolved = if ($CamelHome) { $CamelHome } else { $env:CAMEL_HOME }
if (-not $camelHomeResolved) { $camelHomeResolved = '' }
$camelExe = if ($camelHomeResolved) { Join-Path $camelHomeResolved 'bin\camel.exe' } else { '' }
$camelOk = $camelExe -and (Test-Path $camelExe)
Add-Gate -Name 'camel' -Ok ([bool]$camelOk) -Detail ("exe={0}" -f $(if ($camelExe) { $camelExe } else { '(CAMEL_HOME unset)' }))

$programPath = $Program
if (-not [System.IO.Path]::IsPathRooted($programPath)) { $programPath = Join-Path (Get-Location).Path $programPath }
$programOk = Test-Path $programPath
Add-Gate -Name 'program' -Ok $programOk -Detail ("path={0}" -f $programPath)

# Load is recorded, not gated: the recipe page asks for the load next to the number, and the
# window is the owner's promise, not something this script can check.
$load = 'unrecorded'
try {
    $q = (Get-Counter '\System\Processor Queue Length' -ErrorAction SilentlyContinue).CounterSamples[0].CookedValue
    if ($null -ne $q) { $load = [string]$q }
} catch { }

$mask = Get-CoreMask $coreNumbers
$maskHex = '0x{0:X}' -f $mask

$failed = Get-FirstFailure
if ($failed) {
    Exit-Incomparable -Reason $failed.name -Detail $failed.detail
}

$binarySha = ''
$binaryMtime = ''
try {
    $binarySha = (Get-FileHash -Algorithm SHA256 -Path $camelExe).Hash.ToLowerInvariant().Substring(0, 16)
    $binaryMtime = (Get-Item $camelExe).LastWriteTime.ToString('yyyy-MM-ddTHH:mm:sszzz')
} catch { }

$provenance = "[provenance] binary {0} | mtime {1} | sha256 {2} | cores {3} (mask {4}) | priority {5} | power_plan {6} | runs {7} | region wall-clock of one process" -f `
    $camelExe, $binaryMtime, $binarySha, (($Cores | ForEach-Object { $_ }) -join ','), $maskHex, $priority, $planName, $Runs

Write-Host $provenance
Write-Host ("[prl-timing] host={0} logical_cores={1} queue_length={2} started={3}" -f $env:COMPUTERNAME, $logical, $load, (Get-Date -Format 'yyyy-MM-ddTHH:mm:sszzz'))

if ($DryRun) {
    Write-Host '[prl-timing] dry run: nothing is measured, no timing.json is written; the three commands would be'
    Write-Host ("  T_S  {0} {1} std::fvm -t 1" -f $camelExe, $programPath)
    Write-Host ("  T_1  {0} {1} std::prl -t 1" -f $camelExe, $programPath)
    Write-Host ("  T_P  {0} {1} std::prl -t {2}" -f $camelExe, $programPath, $p)
    Write-Host '[prl-timing] verdict=可读 (dry run: the window preconditions hold; nothing was measured)'
    exit 0
}

# --- equivalence first: a configuration that prints something else is not timed -----------------

$scratch = Join-Path ([System.IO.Path]::GetTempPath()) ("prl-timing-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
try {
    $refOut = Join-Path $scratch 'ref.stdout'
    $refErr = Join-Path $scratch 'ref.stderr'
    $ref = Invoke-OneRun -CamelExe $camelExe -ArgumentList @($programPath, 'std::nvm') -AffinityMask $mask `
        -StdoutPath $refOut -StderrPath $refErr
    $parOut = Join-Path $scratch 'par.stdout'
    $parErr = Join-Path $scratch 'par.stderr'
    $par = Invoke-OneRun -CamelExe $camelExe -ArgumentList @($programPath, 'std::prl', '-t', "$p") -AffinityMask $mask `
        -StdoutPath $parOut -StderrPath $parErr
    $same = $false
    if ((Test-Path $refOut) -and (Test-Path $parOut)) {
        $same = (Get-FileHash -Algorithm SHA256 $refOut).Hash -eq (Get-FileHash -Algorithm SHA256 $parOut).Hash
    }
    Write-Host ("[prl-timing] equivalence nvm vs prl -t {0}: {1} (nvm exit={2}, prl exit={3})" -f $p, $(if ($same) { 'IDENTICAL' } else { 'DIFFERS' }), $ref.exit, $par.exit)
    if (-not $same) {
        Exit-Incomparable -Reason 'outputs-differ' -Detail 'the two back ends do not print the same bytes; equivalence comes before timing (recipe page, section 5)'
    }
    if ($ref.exit -ne 0 -or $par.exit -ne 0) {
        Exit-Incomparable -Reason 'run-failed' -Detail ("equivalence run exit: nvm={0} prl={1}" -f $ref.exit, $par.exit)
    }

    # --- the three measurements ---------------------------------------------------------------

    $ts = Measure-Configuration -Label 'T_S (std::fvm -t 1)' -CamelExe $camelExe `
        -ArgumentList @($programPath, 'std::fvm', '-t', '1') -AffinityMask $mask -Wanted $Runs -ScratchDir $scratch
    $t1 = Measure-Configuration -Label 'T_1 (std::prl -t 1)' -CamelExe $camelExe `
        -ArgumentList @($programPath, 'std::prl', '-t', '1') -AffinityMask $mask -Wanted $Runs -ScratchDir $scratch
    $tp = Measure-Configuration -Label ("T_P (std::prl -t {0})" -f $p) -CamelExe $camelExe `
        -ArgumentList @($programPath, 'std::prl', '-t', "$p") -AffinityMask $mask -Wanted $Runs -ScratchDir $scratch

    $ratio = [math]::Round(($ts.distribution.median_s / $t1.distribution.median_s), 6)
    $ratioT1OverTs = [math]::Round(($t1.distribution.median_s / $ts.distribution.median_s), 6)
    $ratioTsOverTp = [math]::Round(($ts.distribution.median_s / $tp.distribution.median_s), 6)
    $ratioT1OverTp = [math]::Round(($t1.distribution.median_s / $tp.distribution.median_s), 6)

    Write-Host ("[prl-timing] ratios: T_1/T_S={0} (criterion <= 1.1) | T_S/T_P={1} | T_1/T_P={2} | ratio_ts_over_t1={3}" -f `
        $ratioT1OverTs, $ratioTsOverTp, $ratioT1OverTp, $ratio)

    $doc = [ordered]@{
        cores             = @($coreNumbers)
        cores_mask        = $maskHex
        priority          = $priority
        power_plan        = [ordered]@{ name = $planName; guid = $planGuid }
        binary_sha256     = $binarySha
        binary_path       = $camelExe
        binary_mtime      = $binaryMtime
        runs              = $Runs
        program           = $programPath
        program_sha256    = (Get-FileHash -Algorithm SHA256 -Path $programPath).Hash.ToLowerInvariant().Substring(0, 16)
        threads           = $p
        t1                = $t1.distribution
        ts                = $ts.distribution
        tp                = $tp.distribution
        ratio_ts_over_t1  = $ratio
        ratio_t1_over_ts  = $ratioT1OverTs
        ratio_ts_over_tp  = $ratioTsOverTp
        ratio_t1_over_tp  = $ratioT1OverTp
        equivalence       = [ordered]@{ back_ends = @('nvm', 'prl'); same_bytes = $true }
        timing_region     = 'wall clock of one camel process (StartTime -> ExitTime), startup included'
        host              = $env:COMPUTERNAME
        logical_cores     = $logical
        queue_length      = $load
        preconditions     = @($script:Gate | ForEach-Object { [ordered]@{ name = $_.name; ok = $_.ok; detail = $_.detail } })
        provenance        = $provenance
        verdict           = '可读'
        started           = (Get-Date -Format 'yyyy-MM-ddTHH:mm:sszzz')
        commands          = [ordered]@{ ts = $ts.command; t1 = $t1.command; tp = $tp.command }
        discarded         = [ordered]@{ ts = $ts.discarded; t1 = $t1.discarded; tp = $tp.discarded }
    }

    $json = $doc | ConvertTo-Json -Depth 8
    $jsonPath = if ([System.IO.Path]::IsPathRooted($OutFile)) { $OutFile } else { Join-Path (Get-Location).Path $OutFile }
    [System.IO.File]::WriteAllText($jsonPath, $json + "`n", [System.Text.UTF8Encoding]::new($false))
    Write-Host ("[prl-timing] timing.json written: {0}" -f $jsonPath)
    Write-Host ("[prl-timing] verdict=可读  (window held: {0} runs per configuration, pinned to {1}, {2})" -f $Runs, $maskHex, $planName)
    exit 0
}
finally {
    Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue
}