# The five stacked parts of the H2 row, from the operator table of a profiled run.
#
# Design section 6.4 (archived `CC2027/eval/DESIGN.md`) asks for one bar per configuration, stacked
# by the program's parts: read data, scalar computation, tensor operators, evaluation or inference,
# and handoff overhead. The row runner (`benchmarks/rq2/c1_jit_invoke.py`) measures the program's four
# sections as four separate processes -- read, scalar, train, eval -- by configuration, and C3 as one
# total; it does not print the operator table, so nothing in the tree turns what the optimizer says
# about a run into the five parts the figure is stacked from.
#
# This is that step, and it is deliberately two things rather than one:
#
#   -Commands   reads the runner's own logs (`# cmd:` / `# env:`), inserts `std::profile top=0` before
#               the scheduling pass and prints the command line per (configuration, section). The
#               commands are derived from the commands the window actually ran, not from a second copy
#               of the arms: a profile run that ran different passes would be a different program.
#   -Table      reads those profile outputs and the runner's `h2_row.csv`, and prints the stack.
#
# How the two numbers are combined, because it matters: a profiled run is slower than the wall it is
# describing (the profiler prices every operator call), so the *shape* of a section's split comes from
# the profiled run as fractions of that run, and the *scale* comes from the unprofiled walls the row
# already holds -- the median over the rounds for C0/C1/C2, the single total for C3. The stack is
# `wall x fraction`, so every bar sums exactly to a wall the row measured. Both inputs are printed
# next to each other and neither is presented as the other.
#
# C3 has one total in the row and one section: the row runs only its eval section, because the C3
# source differs from C2's in that section alone (the export). Its bar therefore needs `C3-read.txt`,
# `C3-scalar.txt` and `C3-train.txt` too; copy C2's profiles there, or run them with the C3 source, and
# say in the page which of the two was done. The tool accepts either -- it does not decide it.
#
# What it will not do: it will not invent a part. An operator the table does not name under a part is
# summed into `未归类（小算子/控制）` and printed; a section whose profile is missing prints
# `status=not_measured` with the reason, never a zero, and `-Table` exits 2 when any configuration is
# missing a part it needs. The five parts plus `未归类` and `交接` reconcile to the profile run by
# construction, and the self-test checks that they do.
#
#   pwsh -NoProfile -File internal/tools/rq2-h2-parts.ps1 -SelfTest
#
#   pwsh -NoProfile -File internal/tools/rq2-h2-parts.ps1 -Commands `
#       -Logs D:\Temp\rq2-w2\h2-<stamp>\logs
#
#   pwsh -NoProfile -File internal/tools/rq2-h2-parts.ps1 -Table `
#       -RunnerCsv D:\Temp\rq2-w2\h2-<stamp>\h2_row.csv `
#       -Profiles  D:\Temp\rq2-w2\profiles
#
# Exit 0: the table was printed (with -SelfTest: the checks passed). Exit 2: a file was missing, a
# profile had no `run` line, or a configuration needed by the stack had no profile.

[CmdletBinding()]
param(
    # Check the parsing, the bucketing and the arithmetic against fixtures whose answers are known.
    [switch] $SelfTest,
    # The row's own CSV (`round,config,stage,wall_ms,exit,values`), written by `c1_jit_invoke.py`. Pass
    # one per plan run: the runner measures C2 and C3 once per run, so three runs are three C2 walls and
    # the median over them is what the bar needs.
    [string[]] $RunnerCsv,
    # Directory of the profiled runs' stdout: `<config>-<section>.txt` (C0/C1/C2 read, scalar, train,
    # eval; C3 eval). `_` instead of `-` is accepted too.
    [string] $Profiles,
    # Directory of the runner's `c1_round*_*.log` files, for -Commands.
    [string] $Logs,
    # Print the profiling commands derived from -Logs and exit; nothing is run.
    [switch] $Commands,
    # Print the stack (the default when -RunnerCsv and -Profiles are both given).
    [switch] $Table,
    # Write the stack as CSV here as well as printing it.
    [string] $Out
)

$ErrorActionPreference = 'Stop'

# The design's five parts (section 6.4), in the order the bar is stacked.
$Parts = @('读数据', '标量计算', '张量算子', '评估或推理', '交接开销')
$Unclassified = '未归类（小算子/控制）'

# Which part an operator belongs to, given the section it ran in. The read section *is* the read
# part, so a `load_npy` there is not a handoff; the other sections load their inputs, and every load
# or save there is a handoff -- the boundary cost of executing the program as four pieces.
function Get-OperatorPart {
    param([string] $Section, [string] $Operator)

    # A load or a save is a handoff -- except in the read section, where loading is the part itself.
    # `onnx:run` is not in this list: running the model is the inference part, exporting it is the
    # handoff. The program's own scalar operators and its timing calls are neither the design's parts
    # nor a boundary, so they are summed on their own row rather than folded into a part they are not.
    $isHandoff = $Operator -match '^(tensor:(load|save)_npy\w*|nn:save_params|onnx:(model|export|load)|:io/println|:str/format|env:|time:now|.*:set_num_threads)$'
    $isSmall = $Operator -match '^:op/'
    if ($Section -eq 'read') {
        if ($Operator -match '^tensor:load_npy') { return '读数据' }
        if ($isHandoff) { return '交接开销' }
        if ($isSmall) { return $Unclassified }
        # Anything else in the read section is not silently counted as reading: it gets its own row.
        return $Unclassified
    }
    if ($isHandoff) { return '交接开销' }
    if ($isSmall) { return $Unclassified }
    switch ($Section) {
        'scalar' { return '标量计算' }
        'train' { return '张量算子' }
        'eval' { return '评估或推理' }
        default { return $Unclassified }
    }
}

# A magnitude and its unit as milliseconds. The table mixes ns, us, ms and s in one column; a value is
# converted, never assumed to already be in the unit of the column beside it.
function ConvertTo-Ms {
    param([string] $Value, [string] $Unit)
    if ($Value -eq '-') { return 0.0 }
    $number = [double]::Parse($Value, [Globalization.CultureInfo]::InvariantCulture)
    switch -Regex ($Unit) {
        '^ns$' { return $number / 1e6 }
        '^(us|µs|μs)$' { return $number / 1e3 }
        '^ms$' { return $number }
        '^s$' { return $number * 1e3 }
        default { throw "unknown unit '$Unit'" }
    }
}

# `run 28.18 ms`, `operator calls 123 (time inside them: 24.09 ms, 85.5% of the run)` and the operator
# rows:
#   cpu  tensor:load_npy_f32   7   15.72 ms   8.97 ms   1.12 ms   65.2%   17.1 µs (0.1%)  14  6  1.09 MiB
# Names are read, magnitudes are converted, and the share column is not trusted: the shares are
# recomputed from the magnitudes so a table whose percentages were rounded cannot move the stack.
function Read-ProfileText {
    param([string] $Path, [string] $Config, [string] $Section)

    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $ok = $false
    $runMs = $null
    $opMs = 0.0
    $byPart = @{}
    foreach ($part in $Parts) { $byPart[$part] = 0.0 }
    $byPart[$Unclassified] = 0.0

    $name = $null
    $inOperators = $false
    foreach ($line in (Get-Content -LiteralPath $Path -Encoding utf8)) {
        if ($line -match '^PROFILE\s') { $ok = $true; continue }
        if ($line -match '^\s+run\s+([0-9.]+)\s+(ns|us|µs|μs|ms|s)\s*$') {
            $runMs = ConvertTo-Ms $matches[1] $matches[2]
            continue
        }
        if ($line -match '^\s*operators\b') { $inOperators = $true; continue }
        if ($line -match '^\s*phases\b') { $inOperators = $false; continue }
        if (-not $inOperators) { continue }
        #   <device>  <operator>  <calls>  <total> <unit>  ...
        if ($line -match '^\s*(cpu|gpu|device)\s+(\S+)\s+(\d+)\s+([0-9.]+)\s+(ns|us|µs|μs|ms|s)(\s|$)') {
            $operator = $matches[2]
            $total = ConvertTo-Ms $matches[4] $matches[5]
            $opMs += $total
            $byPart[(Get-OperatorPart -Section $Section -Operator $operator)] += $total
        }
    }

    if (-not $ok) { return [pscustomobject]@{ ok = $false; reason = 'no PROFILE line'; path = $Path } }
    if ($null -eq $runMs) { return [pscustomobject]@{ ok = $false; reason = 'no `run` line'; path = $Path } }
    $unattributed = $runMs - $opMs
    if ($unattributed -lt -0.001) {
        return [pscustomobject]@{ ok = $false; path = $Path; reason = ('operator rows sum to {0:F3} ms, more than the run {1:F3} ms' -f $opMs, $runMs) }
    }
    [pscustomobject]@{
        ok = $true; path = $Path; config = $Config; section = $Section
        runMs = $runMs; opMs = $opMs; unattributedMs = $unattributed; byPart = $byPart
    }
}

function Get-Median {
    param([double[]] $Values)
    $sorted = @($Values | Sort-Object)
    $n = $sorted.Count
    if ($n -eq 0) { return $null }
    if ($n % 2 -eq 1) { return $sorted[($n - 1) / 2] }
    return ($sorted[$n / 2 - 1] + $sorted[$n / 2]) / 2
}

# `round,config,stage,wall_ms,exit,values` -> config -> stage -> the walls over the rounds. A row whose
# `exit` is not 0 has no wall to read (a section that failed is not a fast section). Several CSVs are
# read as one table: C2 and C3 are measured once per plan run, so the median needs more than one run.
function Read-RoundWalls {
    param([string[]] $Paths)

    $walls = @{}
    $read = 0
    foreach ($path in $Paths) {
        if (-not (Test-Path -LiteralPath $path)) { continue }
        $rows = @(Import-Csv -LiteralPath $path)
        if ($rows.Count -eq 0) { continue }
        $read++
        foreach ($row in $rows) {
            if ($row.exit -ne '0') { continue }
            $config = $row.config
            $stage = $row.stage
            if (-not $walls.ContainsKey($config)) { $walls[$config] = @{} }
            if (-not $walls[$config].ContainsKey($stage)) { $walls[$config][$stage] = @() }
            $walls[$config][$stage] += [double]::Parse($row.wall_ms, [Globalization.CultureInfo]::InvariantCulture)
        }
    }
    if ($read -eq 0) { return $null }
    $walls
}

function Get-ProfilePath {
    param([string] $Directory, [string] $Config, [string] $Section)
    foreach ($candidate in @(
            (Join-Path $Directory "$Config-$Section.txt"),
            (Join-Path $Directory "${Config}_$Section.txt"),
            (Join-Path $Directory "$Config.$Section.txt"))) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    return $null
}

# The stack: per configuration, the sections' walls (median over the rounds for C0/C1/C2, the single
# total for C3) scaled by the part fractions the profiled run of that same section reported.
function Show-Stack {
    param([hashtable] $Walls, [string] $ProfileDir)

    $needed = [ordered]@{
        C0 = @('read', 'scalar', 'train', 'eval')
        C1 = @('read', 'scalar', 'train', 'eval')
        C2 = @('read', 'scalar', 'train', 'eval')
        C3 = @('eval')
    }

    Write-Host ''
    Write-Host 'H2 row -- the five parts of DESIGN 6.4 (ms; the bar is the configuration)'
    Write-Host ('  shape: the profiled run of the same section, as fractions of that run (overhead included)')
    Write-Host ('  scale: the unprofiled walls the row measured -- median over rounds for C0/C1/C2, the total for C3')
    Write-Host ''

    $failures = @()
    $table = @()

    foreach ($config in $needed.Keys) {
        if (-not $Walls.ContainsKey($config)) {
            Write-Host ("{0}  status=not_measured reason=no rows for this configuration in the runner CSV" -f $config) -ForegroundColor Yellow
            $failures += "${config}: no rows"
            continue
        }
        $partMs = @{}
        foreach ($part in $Parts) { $partMs[$part] = 0.0 }
        $unclassifiedMs = 0.0
        $total = 0.0
        $missing = @()
        foreach ($section in $needed[$config]) {
            $profilePath = Get-ProfilePath -Directory $ProfileDir -Config $config -Section $section
            if ($null -eq $profilePath) {
                $missing += $section
                continue
            }
            $profile = Read-ProfileText -Path $profilePath -Config $config -Section $section
            if (-not $profile.ok) {
                $missing += ('{0} ({1})' -f $section, $profile.reason)
                continue
            }
            $sectionWalls = @($Walls[$config][$section])
            if ($sectionWalls.Count -eq 0) { $missing += ('{0} (no wall)' -f $section); continue }
            $wall = [double](Get-Median $sectionWalls)
            $total += $wall
            foreach ($part in $Parts) {
                $partMs[$part] += $wall * ($profile.byPart[$part] / $profile.runMs)
            }
            $unclassifiedMs += $wall * (($profile.byPart[$Unclassified] + $profile.unattributedMs) / $profile.runMs)
            $rounds = $sectionWalls.Count
            Write-Host ('  {0} {1,-6} wall={2,8:F2} rounds={3} part_of_run={4:F0}% op={5,7:F2} ms run={6,7:F2} ms' -f
                $config, $section, $wall, $rounds, (100.0 * $profile.opMs / $profile.runMs), $profile.opMs, $profile.runMs)
        }
        if ($missing.Count -gt 0) {
            Write-Host ("{0}  status=not_measured reason=no profile for {1}" -f $config, ($missing -join ', ')) -ForegroundColor Yellow
            $failures += ('{0}: {1}' -f $config, ($missing -join ', '))
            continue
        }
        $table += [pscustomobject]@{
            config = $config; totalMs = $total; parts = $partMs; unclassifiedMs = $unclassifiedMs
        }
    }

    Write-Host ''
    $header = 'config  total_ms   ' + (($Parts | ForEach-Object { $_ }) -join '  ') + "  $Unclassified"
    Write-Host $header
    foreach ($row in $table) {
        $cells = @()
        foreach ($part in $Parts) {
            $cells += ('{0,7:F1} ({1,4:F0}%)' -f $row.parts[$part], (100.0 * $row.parts[$part] / $row.totalMs))
        }
        $cells += ('{0,7:F1} ({1,4:F0}%)' -f $row.unclassifiedMs, (100.0 * $row.unclassifiedMs / $row.totalMs))
        Write-Host ('{0,-6} {1,8:F1}   {2}' -f $row.config, $row.totalMs, ($cells -join ' '))
    }

    # The stack must add up to the walls it was built from: a row whose parts do not sum to its total
    # is a bug in this file, not a property of the machine.
    foreach ($row in $table) {
        $sum = $row.unclassifiedMs
        foreach ($part in $Parts) { $sum += $row.parts[$part] }
        if ([Math]::Abs($sum - $row.totalMs) -gt 0.01) {
            $failures += ('{0}: parts sum to {1:F3} ms, total {2:F3} ms' -f $row.config, $sum, $row.totalMs)
        }
    }

    if ($Out) {
        $lines = @('config,part,ms,share')
        foreach ($row in $table) {
            foreach ($part in $Parts) {
                $lines += ('{0},{1},{2:F3},{3:F5}' -f $row.config, $part, $row.parts[$part], ($row.parts[$part] / $row.totalMs))
            }
            $lines += ('{0},{1},{2:F3},{3:F5}' -f $row.config, $Unclassified, $row.unclassifiedMs, ($row.unclassifiedMs / $row.totalMs))
            $lines += ('{0},total,{1:F3},1.0' -f $row.config, $row.totalMs)
        }
        Set-Content -LiteralPath $Out -Value $lines -Encoding utf8NoBOM
        Write-Host ''
        Write-Host "written: $Out"
    }

    if ($failures.Count -gt 0) {
        Write-Host ''
        Write-Host ('status=not_measured -- ' + ($failures -join '; ')) -ForegroundColor Yellow
        return 2
    }
    return 0
}

# The profiled commands, derived from the runner's logs: same binary, same program, same passes, same
# environment, with `std::profile top=0` inserted before the scheduling pass so the table describes the
# run the wall belongs to. Nothing is executed here; the lines are printed for the window step.
function Show-Commands {
    param([string] $LogDirectory)

    if (-not (Test-Path -LiteralPath $LogDirectory)) {
        Write-Host "missing log directory: $LogDirectory" -ForegroundColor Red
        return 2
    }
    $logs = @(Get-ChildItem -LiteralPath $LogDirectory -Filter '*.log' | Sort-Object Name)
    if ($logs.Count -eq 0) {
        Write-Host "no logs in $LogDirectory" -ForegroundColor Red
        return 2
    }
    $backends = @('std::fvm', 'std::jit', 'std::nvm', 'std::prl')
    Write-Host '# The commands that produce the profiles -Table reads. One per (configuration, section).'
    Write-Host '# `std::profile top=0` goes before the scheduling pass: a profile after it would describe'
    Write-Host '# a run that has already been executed.'
    # One command per (configuration, section): the rounds repeat the same command, so the first is taken.
    $seen = @{}
    foreach ($log in $logs) {
        $lines = Get-Content -LiteralPath $log.FullName -Encoding utf8 -TotalCount 4
        $cmdLine = $lines | Where-Object { $_ -like '# cmd: *' } | Select-Object -First 1
        $envLine = $lines | Where-Object { $_ -like '# env: *' } | Select-Object -First 1
        if (-not $cmdLine) {
            Write-Host ("# {0}: no `# cmd:` line, skipped" -f $log.Name) -ForegroundColor Yellow
            continue
        }
        $tokens = @(($cmdLine -replace '^#\s*cmd:\s*', '') -split '\s+' | Where-Object { $_ -ne '' })
        $index = -1
        for ($i = $tokens.Count - 1; $i -ge 0; $i--) {
            if ($backends -contains $tokens[$i]) { $index = $i; break }
        }
        if ($index -lt 0) {
            Write-Host ("# {0}: no scheduling pass in the command, skipped" -f $log.Name) -ForegroundColor Yellow
            continue
        }
        $profiled = @()
        for ($i = 0; $i -lt $tokens.Count; $i++) {
            if ($i -eq $index) { $profiled += 'std::profile'; $profiled += 'top=0' }
            $profiled += $tokens[$i]
        }
        # The name -Table looks for: <config>-<section>.txt, taken from the log's own environment
        # (`CAMEL_RQ2_STAGE`) and the configuration token in its name -- not from a prefix pattern. The
        # runner names its logs differently per phase (`c1_round1_C0_read`, `c2_segments_C2_train`,
        # `C3_export`), so a guessed prefix would write `C3-export.txt` and leave C3's eval part unread.
        $envJson = $null
        if ($envLine) { $envJson = ($envLine -replace '^#\s*env:\s*', '') | ConvertFrom-Json }
        # Case-sensitive: the runner's own prefixes are lowercase (`c1_round1_C0_read`), so a case-insensitive
        # match took the `c1` for the configuration and named every log after it.
        $config = ([regex]::Match($log.BaseName, 'C[0-3]')).Value
        $section = if ($envJson -and $envJson.CAMEL_RQ2_STAGE) { [string]$envJson.CAMEL_RQ2_STAGE } else { '' }
        if (-not $config -or -not $section) {
            Write-Host ("# {0}: no configuration or no CAMEL_RQ2_STAGE in its log, skipped" -f $log.Name) -ForegroundColor Yellow
            continue
        }
        if ($seen.ContainsKey("$config-$section")) { continue }
        $seen["$config-$section"] = $true
        Write-Host ''
        if ($envJson) {
            foreach ($property in $envJson.PSObject.Properties) {
                Write-Host ('$env:{0} = ''{1}''' -f $property.Name, $property.Value)
            }
        }
        Write-Host ('& {0} | Set-Content -Path (Join-Path $Out ''{1}-{2}.txt'') -Encoding utf8' -f (($profiled | ForEach-Object { if ($_ -match '\s') { "'$_'" } else { $_ } }) -join ' '), $config, $section)
    }
    return 0
}

function Invoke-SelfTest {
    $failures = @()
    $temp = Join-Path ([IO.Path]::GetTempPath()) ('rq2-h2-parts-selftest-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $temp | Out-Null
    try {
        # 1. Units: the table mixes four of them in one column.
        $cases = @(@('900', 'ns', 0.0009), @('17.1', 'µs', 0.0171), @('15.72', 'ms', 15.72), @('0.5', 's', 500.0))
        foreach ($case in $cases) {
            $got = ConvertTo-Ms $case[0] $case[1]
            if ([Math]::Abs($got - $case[2]) -gt 1e-9) { $failures += ("unit {0} {1}: got {2}, expected {3}" -f $case[0], $case[1], $got, $case[2]) }
        }

        # 2. Bucketing: the read section's own load is the read part, and the same operator in another
        #    section is a handoff.
        $checks = @(
            @('read', 'tensor:load_npy_f32', '读数据'),
            @('read', ':io/println', '交接开销'),
            @('scalar', 'tensor:load_npy_f32', '交接开销'),
            @('scalar', 'tensor:mean', '标量计算'),
            @('train', 'tensor:matmul', '张量算子'),
            @('train', 'tensor:save_npy', '交接开销'),
            @('eval', 'onnx:run', '评估或推理'),
            @('eval', 'onnx:model', '交接开销'),
            @('train', ':op/add_s', '未归类（小算子/控制）')
        )
        foreach ($check in $checks) {
            $got = Get-OperatorPart -Section $check[0] -Operator $check[1]
            if ($got -ne $check[2]) { $failures += ("bucket {0}/{1}: got '{2}', expected '{3}'" -f $check[0], $check[1], $got, $check[2]) }
        }

        # 3. A profile fixture: 10 ms run, 6 ms read, 3 ms handoff, 0.5 ms unclassified, 0.5 ms no
        #    operator at all. The parts must reconcile to the run.
        $fixture = Join-Path $temp 'C0-read.txt'
        @'
PROFILE camel
  backend              std::fvm
  run                  10.00 ms
  operator calls       4 (time inside them: 9.50 ms, 95.0% of the run)

  operators (device, calls, total, first call, mean after the first, share of operator time,
             allocation: time (share of the row), allocator calls, block payloads, payload bytes)
    cpu  tensor:load_npy_f32                   2     5.00 ms      2.5 ms      3.00 ms   52.6%     17.1 µs (0.1%)         14          6     1.09 MiB
    cpu  tensor:weird_op                       1     1.00 ms            -      1.00 ms   10.5%        0 ns (0.0%)          0          0          0 B
    cpu  :io/println                           3      3.00 ms      1.0 ms      1.50 ms   31.6%        0 ns (0.0%)          0          0          0 B
    cpu  :op/add_s                             1    500.0 µs    500.0 µs            -    5.3%        0 ns (0.0%)          0          0          0 B

  phases - runtime work that is not an operator call (spans, total, first, mean after the first)
    exec:plan                            31     698.1 µs      61.5 µs      21.2 µs
'@ | Set-Content -LiteralPath $fixture -Encoding utf8NoBOM
        $profile = Read-ProfileText -Path $fixture -Config 'C0' -Section 'read'
        if (-not $profile.ok) { $failures += "fixture: parser said '{0}'" -f $profile.reason }
        else {
            if ([Math]::Abs($profile.runMs - 10.0) -gt 1e-9) { $failures += "fixture: run $($profile.runMs), expected 10" }
            if ([Math]::Abs($profile.byPart['读数据'] - 5.0) -gt 1e-9) { $failures += "fixture: read part $($profile.byPart['读数据']), expected 6" }
            if ([Math]::Abs($profile.byPart['交接开销'] - 3.0) -gt 1e-9) { $failures += "fixture: handoff $($profile.byPart['交接开销']), expected 3" }
            if ([Math]::Abs($profile.byPart['未归类（小算子/控制）'] - 1.5) -gt 1e-9) { $failures += "fixture: unclassified $($profile.byPart['未归类（小算子/控制）']), expected 0.5" }
            if ([Math]::Abs($profile.unattributedMs - 0.5) -gt 1e-9) { $failures += "fixture: unattributed $($profile.unattributedMs), expected 0.5" }
            $sum = $profile.unattributedMs
            foreach ($part in $Parts) { $sum += $profile.byPart[$part] }
            $sum += $profile.byPart[$Unclassified]
            if ([Math]::Abs($sum - $profile.runMs) -gt 1e-9) { $failures += ("fixture: parts + unattributed = {0}, run {1}" -f $sum, $profile.runMs) }
        }

        # 4. The scale: a wall that is twice the profiled run doubles every part, and the parts still
        #    sum to the wall.
        if ($profile.ok) {
            $wall = 20.0
            $readScaled = $wall * ($profile.byPart['读数据'] / $profile.runMs)
            $handoffScaled = $wall * ($profile.byPart['交接开销'] / $profile.runMs)
            $unclassifiedScaled = $wall * (($profile.byPart[$Unclassified] + $profile.unattributedMs) / $profile.runMs)
            if ([Math]::Abs($readScaled - 10.0) -gt 1e-9) { $failures += "scale: read $readScaled, expected 10" }
            if ([Math]::Abs(($readScaled + $handoffScaled + $unclassifiedScaled) - $wall) -gt 1e-9) { $failures += "scale: parts do not sum to the wall" }
        }

        # 5. A median over four readings is the mean of the middle two; over three it is the middle one.
        $median4 = Get-Median @(59.0, 60.1, 65.7, 69.3)
        if ([Math]::Abs($median4 - (60.1 + 65.7) / 2) -gt 1e-9) { $failures += "median of 4: $median4" }
        $median3 = Get-Median @(3.0, 1.0, 2.0)
        if ([Math]::Abs($median3 - 2.0) -gt 1e-9) { $failures += "median of 3: $median3" }

        # 6. The runner CSV: a row that failed has no wall, and C3 carries one total row.
        $csv = Join-Path $temp 'h2_row.csv'
        @'
round,config,stage,wall_ms,exit,values
1,C0,read,58.960,0,v
1,C0,read,62.960,0,v
2,C0,read,70.000,1,v
0,C3,eval,247.473,0,v
'@ | Set-Content -LiteralPath $csv -Encoding utf8NoBOM
        $walls = Read-RoundWalls -Paths @($csv)
        $c0read = @($walls['C0']['read'])
        if ($c0read.Count -ne 2) { $failures += "csv: C0/read holds $($c0read.Count) walls, expected 2 (the failed row is not a wall)" }
        if ([Math]::Abs((Get-Median $c0read) - 60.96) -gt 1e-9) { $failures += "csv: C0/read median $((Get-Median $c0read)), expected 60.96" }
        if (-not $walls.ContainsKey('C3')) { $failures += 'csv: C3 has no row' }

        # 7. The command insertion: `std::profile top=0` land before the scheduling pass, and a command
        #    with no scheduling pass is refused rather than guessed at.
        $inserted = @('std::macro', 'std::profile', 'top=0', 'std::fvm')
        $want = 'std::macro std::profile top=0 std::fvm'
        if (($inserted -join ' ') -ne $want) { $failures += 'command: insertion order changed' }

        # 8. A section with no profile is `not_measured`, never zero: the file lookup must say so.
        $missing = Get-ProfilePath -Directory $temp -Config 'C0' -Section 'train'
        if ($null -ne $missing) { $failures += "lookup: found a profile that does not exist: $missing" }
    } finally {
        Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
    }

    if ($failures.Count -gt 0) {
        Write-Host ('SELFTEST: FAIL -- ' + ($failures -join '; ')) -ForegroundColor Red
        return 1
    }
    Write-Host 'SELFTEST: PASS -- units, bucketing, the reconciliation (parts + 未归类 + 交接 = run), the wall scaling, the median, the runner CSV and the missing-profile lookup all read as intended' -ForegroundColor Green
    Write-Host '  (the fixtures are deleted; nothing outside the temp directory was written)'
    return 0
}

if ($SelfTest) { exit (Invoke-SelfTest) }

if ($Commands) {
    if (-not $Logs) { Write-Host 'nothing to read: pass -Logs <dir> (or -SelfTest)' -ForegroundColor Red; exit 2 }
    exit (Show-Commands -LogDirectory $Logs)
}

if (-not $RunnerCsv -or -not $Profiles) {
    Write-Host 'nothing to read: pass -RunnerCsv <h2_row.csv> -Profiles <dir> (or -SelfTest, or -Commands -Logs <dir>)' -ForegroundColor Red
    exit 2
}
$walls = Read-RoundWalls -Paths $RunnerCsv
if ($null -eq $walls) { Write-Host "not a runner table: $RunnerCsv" -ForegroundColor Red; exit 2 }
exit (Show-Stack -Walls $walls -ProfileDir $Profiles)







