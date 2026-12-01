# The medians behind the W1 rows, from the repetition files `run_cell.ps1` writes.
#
# The W1 rows of the paper-numbers audit quote one number per cell -- a median over three
# repetitions -- and the raw files those medians came from are workstation products:
# `cells-{fvm,jit,cpp,prl}-reps3.csv`. Nothing in the repository turned those files into the
# quoted numbers, so the rows read "missing script" even though the driver that writes the files
# (`benchmarks/rq1/matrix/run_cell.ps1`) is in the tree. This is that missing step: read the
# repetition files, take the median over the reps of one column, and print the range next to it.
#
# It reads the columns `run_cell.ps1` writes:
#   program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
# A row whose `status` is not `same` carries `NA` for the timed columns; those rows are counted
# and left out, never read as zero.
#
# What it does not do: it does not run anything. The numbers it prints are only as good as the
# files handed to it, and those files come from a workstation with a pinned window -- on a build
# host every timed column here is not comparable across machines or across load.
#
#   pwsh -NoProfile -File internal/tools/rq1-cell-reps.ps1 `        # the check that the math holds
#       -SelfTest
#
#   pwsh -NoProfile -File internal/tools/rq1-cell-reps.ps1 `
#       -Csv D:\Temp\w1-rq1\cells-prl-reps3.csv,D:\Temp\w1-rq1\cells-fvm-reps3.csv `
#       -Column wall_ms -Reps 3 -ComparedBackend fvm
#
# Exit 0: the table was printed (with -SelfTest: the check passed).
# Exit 2: a file was missing, a column was unknown, or a cell did not hold -Reps readings.

[CmdletBinding()]
param(
    # The repetition files. Each holds -Reps rows per (program, backend) cell.
    [string[]] $Csv,
    # The column to summarise. `wall_ms` is the column the W1-2 `prl` row quotes; `frontend_ms`,
    # `startup_ms` and `compile_ms` are the W1-3 row.
    [string] $Column = 'wall_ms',
    # How many readings a cell must hold. Three is what `-reps3` files carry.
    [int] $Reps = 3,
    # The backend the ratio column divides by (`prl/fvm` in the page).
    [string] $ComparedBackend = 'fvm',
    # Check the median/range/ratio arithmetic against a table whose answer is known, then exit.
    [switch] $SelfTest
)

$ErrorActionPreference = 'Stop'

$columns = @('program', 'backend', 'opt', 'size', 'status', 'exec_ms', 'frontend_ms', 'passes_ms',
    'startup_ms', 'wall_ms', 'translate_ms', 'compile_ms', 'detail')

function Get-Median {
    param([double[]] $Values)
    $sorted = @($Values | Sort-Object)
    $n = $sorted.Count
    if ($n -eq 0) { return $null }
    if ($n % 2 -eq 1) { return $sorted[($n - 1) / 2] }
    return ($sorted[$n / 2 - 1] + $sorted[$n / 2]) / 2
}

function Format-Reading {
    # ms with one decimal, and the same number in seconds -- the page quotes both units, so the
    # table prints both rather than leaving the reader to divide.
    param([double] $Ms)
    $msText = if ([Math]::Abs($Ms) -ge 1000) { '{0:N1}' -f $Ms } else { '{0:F1}' -f $Ms }
    '{0} ms ({1:F3} s)' -f $msText, ($Ms / 1000.0)
}

function Read-RepetitionFile {
    param([string] $Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        Write-Host "missing: $Path" -ForegroundColor Red
        exit 2
    }
    $rows = @(Import-Csv -LiteralPath $Path)
    if ($rows.Count -eq 0) {
        Write-Host "empty: $Path" -ForegroundColor Red
        exit 2
    }
    $missing = @($columns | Where-Object { $rows[0].PSObject.Properties.Name -notcontains $_ })
    if ($missing.Count -gt 0) {
        Write-Host ("{0}: not a run_cell.ps1 table -- no column(s) {1}" -f $Path, ($missing -join ', ')) -ForegroundColor Red
        exit 2
    }
    $rows
}

function Summarise {
    param([object[]] $Rows, [string] $ColumnName, [int] $RepCount, [string] $CompareBackend)

    if ($columns -notcontains $ColumnName) {
        Write-Host "unknown column: $ColumnName (the driver writes: $($columns -join ', '))" -ForegroundColor Red
        exit 2
    }

    $cells = [ordered]@{}
    $skipped = 0
    foreach ($row in $Rows) {
        $key = '{0} / {1}' -f $row.program, $row.backend
        if (-not $cells.Contains($key)) { $cells[$key] = @() }
        $raw = "$($row.$ColumnName)".Trim()
        $value = 0.0
        if ($raw -eq 'NA' -or $raw -eq '' -or -not [double]::TryParse($raw, [ref]$value)) {
            $skipped++
            continue
        }
        $cells[$key] += $value
    }

    $medianBy = @{}
    $line = 0
    Write-Host ('column: {0}   reps wanted: {1}   rows read: {2}   rows without a reading: {3}' -f
        $ColumnName, $RepCount, $Rows.Count, $skipped)
    Write-Host ''
    Write-Host ('{0,-24} {1,6}  {2,-26} {3,-26} {4}' -f 'program / backend', 'reps', 'median', 'range', 'ratio vs ' + $CompareBackend)
    Write-Host ('{0,-24} {1,6}  {2,-26} {3,-26} {4}' -f (('-' * 24), ('-' * 6), ('-' * 26), ('-' * 26), ('-' * 20)))
    foreach ($key in $cells.Keys) {
        $values = @($cells[$key])
        $program, $backend = $key -split ' / '
        if ($values.Count -ne $RepCount) {
            Write-Host ('{0,-24} {1,6}  {2}' -f $key, $values.Count, "expected $RepCount readings -- the cell is not a median") -ForegroundColor Yellow
            continue
        }
        $median = Get-Median $values
        $medianBy[$key] = $median
        $low = ($values | Measure-Object -Minimum).Minimum
        $high = ($values | Measure-Object -Maximum).Maximum
        $range = 'min {0} / max {1}' -f (Format-Reading $low), (Format-Reading $high)
        $ratio = ''
        $compareKey = '{0} / {1}' -f $program, $CompareBackend
        if ($medianBy.ContainsKey($compareKey) -and $medianBy[$compareKey] -ne 0) {
            $ratio = '{0:F3}' -f ($median / $medianBy[$compareKey])
        }
        elseif ($backend -eq $CompareBackend) {
            $ratio = '1.000 (the denominator)'
        }
        $line++
        Write-Host ('{0,-24} {1,6}  {2,-26} {3,-26} {4}' -f $key, $values.Count,
            (Format-Reading $median), $range, $ratio)
    }
    Write-Host ''
    Write-Host ('cells: {0}   readings per cell: {1}   (a cell with fewer is printed but not used as a median)' -f $line, $RepCount)
    Write-Host 'build-host readings are not comparable: a timed column here is only a reading on the workstation that pinned the window.'
}

if ($SelfTest) {
    # Three readings per cell, chosen so the median is the middle one and the ratio is exact.
    $fixture = Join-Path ([System.IO.Path]::GetTempPath()) ('rq1-cell-reps-selftest-{0}.csv' -f [guid]::NewGuid())
    $lines = @($columns -join ',')
    # fvm before prl on purpose: the ratio is read off the fvm row of the same program, so a
    # fixture that put prl first would leave the prl row without one and the printer check below
    # would have no ratio to match.
    foreach ($row in @(
            @('a1', 'fvm', 32690.0, 32692.3, 32694.0),
            @('a1', 'prl', 40600, 40631, 40664),
            @('c4', 'fvm', 32600.0, 32630.0, 32660.0),
            @('c4', 'prl', 65600, 65636.2, 65670))) {
        $lines += ('{0},{1},-,-,same,NA,NA,NA,NA,{2},NA,NA,-' -f $row[0], $row[1], $row[2])
        $lines += ('{0},{1},-,-,same,NA,NA,NA,NA,{2},NA,NA,-' -f $row[0], $row[1], $row[3])
        $lines += ('{0},{1},-,-,same,NA,NA,NA,NA,{2},NA,NA,-' -f $row[0], $row[1], $row[4])
    }
    Set-Content -LiteralPath $fixture -Value $lines -Encoding utf8
    $rows = Read-RepetitionFile $fixture
    Remove-Item -LiteralPath $fixture -Force

    $failures = @()
    $cells = @{}
    foreach ($row in $rows) {
        $key = '{0} / {1}' -f $row.program, $row.backend
        if (-not $cells.ContainsKey($key)) { $cells[$key] = @() }
        $cells[$key] += [double]$row.wall_ms
    }
    $a1prl = Get-Median @($cells['a1 / prl'])
    $a1fvm = Get-Median @($cells['a1 / fvm'])
    $c4prl = Get-Median @($cells['c4 / prl'])
    if ($a1prl -ne 40631) { $failures += "a1/prl median $a1prl, expected 40631" }
    if ($a1fvm -ne 32692.3) { $failures += "a1/fvm median $a1fvm, expected 32692.3" }
    if ($c4prl -ne 65636.2) { $failures += "c4/prl median $c4prl, expected 65636.2" }
    $ratio = $a1prl / $a1fvm
    if ([Math]::Abs($ratio - 1.2428) -gt 0.0005) { $failures += ('a1 prl/fvm ratio {0:F4}, expected 1.2428' -f $ratio) }
    $range = ((@($cells['a1 / prl']) | Measure-Object -Minimum).Minimum, (@($cells['a1 / prl']) | Measure-Object -Maximum).Maximum)
    if ($range[0] -ne 40600 -or $range[1] -ne 40664) { $failures += "a1/prl range $($range -join '..'), expected 40600..40664" }

    # The table itself, not only the arithmetic: the printer below was broken for as long as this
    # fixture existed (an invalid alignment in the format string throws before the first row) and
    # the checks above never called it, so `-SelfTest` stayed green on a tool that could not print.
    # Capturing the host output is the point: a header, the min/max range text and a ratio are what
    # a reader takes from a run, and the denominator row is the one the page quotes.
    try {
        $printed = @(& { Summarise -Rows $rows -ColumnName 'wall_ms' -RepCount 3 -CompareBackend 'fvm' } 6>&1 | ForEach-Object { "$_" })
    }
    catch {
        $failures += "the table printer threw: $($_.Exception.Message)"
        $printed = @()
    }
    if (-not ($printed | Where-Object { $_ -match 'program / backend' })) {
        $failures += 'the table printer wrote no header'
    }
    if (-not ($printed | Where-Object { $_ -match 'a1 / fvm' -and $_ -match '32,692\.3 ms' })) {
        $failures += 'the table printer wrote no a1 / fvm row with its median'
    }
    if (-not ($printed | Where-Object { $_ -match 'a1 / prl' -and $_ -match '1\.243' })) {
        $failures += 'the table printer wrote no a1 / prl row with its ratio against fvm'
    }
    if (-not ($printed | Where-Object { $_ -match 'min 40,600\.0 ms .* max 40,664\.0 ms' })) {
        $failures += 'the table printer wrote no min/max range'
    }

    if ($failures.Count -gt 0) {
        Write-Host ('SELFTEST: FAIL -- ' + ($failures -join '; ')) -ForegroundColor Red
        exit 1
    }
    Write-Host 'SELFTEST: PASS -- median over 3 reps, min/max range, the prl/fvm ratio and the printed table all read as expected' -ForegroundColor Green
    Write-Host "  (the table printer wrote $($printed.Count) line(s) for the fixture; nothing outside the temp directory was written)"
    exit 0
}

if (-not $Csv -or $Csv.Count -eq 0) {
    Write-Host 'nothing to read: pass -Csv <file>[,<file>...] (or -SelfTest to check the arithmetic)' -ForegroundColor Red
    exit 2
}

$all = @()
foreach ($file in $Csv) { $all += Read-RepetitionFile $file }
Summarise -Rows $all -ColumnName $Column -RepCount $Reps -CompareBackend $ComparedBackend
exit 0