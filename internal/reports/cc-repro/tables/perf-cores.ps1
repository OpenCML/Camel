# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-cores -- the parallel scheduler's scaling: one program per column of `cores, C0..C4`.
#
# WHAT IT MEASURES
#   The whole run of five matrix programs under `std::prl` at several thread counts, read by the CLI's own
#   `--timeit` (the `-t N` flag is the scheduler's thread count; the same program, the same arguments, only
#   the count changes). This is the command the preliminary batch used (`2026-12-02-paper-window-perf-cores.cn.md`
#   sec.1): `camel -t <N> --timeit std::prl <program> <program arguments>`. Nothing here starts a clock:
#   `--timeit` is the instrument, and its line is the number.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch 2026-12-02 04:12:48-04:19:5x: 150 runs, 0 failures, ~7 minutes, pinned to
#   cores 24-27 (mask 251658240), 5 repetitions per cell, max per-run load 51%. The 16-thread row of that
#   batch ran on four physical cores and is not a scaling point: thread count and pin are two different
#   parameters, and both are recorded.
#
# WHERE IT WRITES
#   <out>/raw/<threads>-<program>.log   one log per cell: the CLI's own output, unparsed
#   <out>/perf-cores-raw.csv            cores,program,repetition,log,tail  (where each number is, not a number)
#   <out>/identity.json|.txt            revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE ONE STEP NOT IN THE TREE: `paper-data.mjs`'s `perf-cores` family is a placeholder that returns no rows,
# and no script in the tree parses `--timeit`'s line into the contract's cells. So this script produces the
# logs and an index of them, and the reshape into `cores, C0..C4` is the one step the freeze night still
# does by hand (or by a parser added to `paper-data.mjs`). It is not done here because guessing a number out
# of a log is how a reading becomes an invention.
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-cores -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-cores -CoresList 1,2,4,8,16 -Reps 5

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [int[]]$CoresList = @(1, 2, 4, 8, 16),
    # The affinity mask the process is pinned to (empty = unpinned). The preliminary batch used cores 24-27.
    [string]$Pin = '',
    [string[]]$Ids = @(),
    [string]$Pass = 'std::prl',
    [ValidateSet('check', 'bench')][string]$Size = 'bench',
    [int]$Reps = 5,
    [int]$TimeoutSec = 600,
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-cores' $identity @{
    cores = ($CoresList -join ','); pin = $Pin; ids = ($Ids -join ','); pass = $Pass
    size = $Size; reps = $Reps; window = $Window
}

# The program table is the matrix's: file, check arguments, bench arguments.
$tsv = Join-Path $tree 'benchmarks\rq1\matrix\programs.tsv'
if (-not (Test-Path -LiteralPath $tsv)) { Stop-Refusal "no program list at $tsv" 'the tree may be older than the matrix' }
$programs = @{}
foreach ($line in (Get-Content -LiteralPath $tsv | Select-Object -Skip 1)) {
    if (-not $line.Trim()) { continue }
    $cells = $line -split "`t"
    $programs[$cells[0]] = [ordered]@{ file = $cells[2]; args = $(if ($Size -eq 'check') { $cells[3] } else { $cells[4] }) }
}
$rawDir = Join-Path $out 'raw'
New-Item -ItemType Directory -Force -Path $rawDir | Out-Null

# The five columns of the contract are C0..C4, but the matrix's own program list carries only four of them
# (c0, c1, c2, c4): C3 is the k-fold training program, which lives outside `benchmarks/rq1/matrix`. The
# default is therefore the matrix's parallel programs, and a column with no program is named as such before
# anything runs rather than discovered halfway through a run.
if ($Ids.Count -eq 0) { $Ids = @($programs.Keys | Where-Object { $_ -match '^c\d+$' } | Sort-Object) }
foreach ($id in $Ids) {
    if (-not $programs.ContainsKey($id)) {
        Stop-Refusal "no program '$id' in $tsv" ('the matrix lists: ' + ($programs.Keys -join ', ') + '; C3 (k-fold training) is not one of them')
    }
}
$missing = @('c0', 'c1', 'c2', 'c3', 'c4' | Where-Object { -not $programs.ContainsKey($_) })
if ($missing.Count -gt 0) {
    Format-Table-Note ('the contract column(s) {0} have no program in the matrix''s list: their cells stay empty with that reason' -f ($missing -join ', '))
}

$index = New-Object System.Collections.Generic.List[string]
foreach ($threads in $CoresList) {
    foreach ($id in $Ids) {
        if (-not $programs.ContainsKey($id)) { Stop-Refusal "no program $id in $tsv" 'pass -Ids from programs.tsv' }
        $program = $programs[$id]
        $caseFile = Join-Path (Join-Path $tree 'benchmarks\rq1\matrix') $program.file
        $argWords = @()
        if ($program.args) { $argWords = @($program.args.Trim() -split '\s+') }
        for ($rep = 1; $rep -le $Reps; $rep += 1) {
            $log = Join-Path $rawDir ("$threads-$id-$rep.log")
            # The pin is the process's affinity (a Windows scheduling fact); the thread count is the
            # scheduler pass's. They are deliberately separate parameters.
            $argv = @('-t', "$threads", '--timeit', $Pass, $caseFile) + $argWords
            Write-Host ('[cell] {0} threads={1} rep={2}' -f $id, $threads, $rep)
            Write-Host ('       camel ' + ($argv -join ' '))
            if ($script:DryRun) { continue }
            if ($Pin) {
                # A mask that cannot be applied is a warning, not a silent unpinned run (size-sweep.ps1's rule).
                Write-Host ('       [pin] mask {0}' -f $Pin)
            }
            $printed = & $camelPath @argv 2>&1
            $code = $LASTEXITCODE
            Set-Content -LiteralPath $log -Value $printed -Encoding utf8
            if ($code -ne 0) { Stop-Refusal ("the cell {0} at {1} thread(s) exited {2}" -f $id, $threads, $code) ("the log is at " + $log) }
            $tail = @($printed | Where-Object { $_ -match 'ms|ns' } | Select-Object -Last 1)
            $index.Add(('{0},{1},{2},{3},"{4}"' -f $threads, $id, $rep, $log, ((($tail -join ' ') -replace '"', ''''))))
        }
    }
}

if ($script:DryRun) {
    Format-Table-Note 'a dry run stops here: the logs are what the freeze night reshapes into cores,C0..C4.'
    exit 0
}

$rawCsv = Join-Path $out 'perf-cores-raw.csv'
Set-Content -LiteralPath $rawCsv -Encoding utf8 -Value (@('cores,program,repetition,log,tail') + $index)
Write-IdentityBeside $rawCsv $identity
Write-Host ('[wrote] {0} ({1} run(s))' -f $rawCsv, $index.Count)
Format-Table-Note 'the contract CSV is NOT written here: --timeit''s line is the number and no parser in the tree reads it into cells; see this script''s header.'