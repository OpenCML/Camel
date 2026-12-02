# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# crosslang -- the cross-language comparison: `fib(20)` in cpython, node and g++ against the Camel back ends.
#
# WHAT IT MEASURES
#   `benchmarks/cc/paper-data/crosslang-timing.mjs` drives each reference program inside its own language's
#   high-resolution clock and reports what the program printed: `time.perf_counter_ns()` for cpython,
#   `process.hrtime.bigint()` for node, `std::chrono::steady_clock` for g++. The timed interval is the algorithm
#   body, not the process (start-up is `perf-startup`'s quantity, read elsewhere); the run order is round-robin
#   over languages so a load change does not land on one language; a timeout is recorded as not-measured with
#   its reason, never as 0. One warm-up run is discarded, then `--reps` timed runs, and the column takes the
#   median.
#
# WHERE IT HAS RUN, AND HOW LONG
#   The workstation (lane-misc), 9 runs per language, median taken; the C++ column is the matrix's own
#   `g++ 13.1.0 -std=c++20 -O2 -ffp-contract=off`. The same quantity is what `startup-crosslang.ps1` reads for
#   `perf-startup`'s three reference columns.
#
# WHERE IT WRITES
#   <out>/crosslang-timing.csv     one row per (program, language, repetition) with the compile time separate
#   <out>/crosslang.meta.json      the run's meta (order, argv, timeouts, window), when -WriteMeta is given
#   <out>/identity.json|.txt       revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table crosslang -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table crosslang -Reps 9 -Cxx G:\DevTools\CLion-2025.1.1\bin\mingw\bin\g++.exe

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # Which languages (all three by default).
    [string]$Languages = 'all',
    # The pinned reference checkout the three programs live in (default: the tree's own benchmarks/rq1/crosslang).
    [string]$Refs = '',
    [int]$Reps = 5,
    [int]$Warmup = 1,
    [int]$TimeoutMs = 120000,
    [string]$Cxx = '',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'crosslang' $identity @{
    languages = $Languages; reps = $Reps; warmup = $Warmup; timeoutMs = $TimeoutMs; window = $Window; cxx = $Cxx
}

$runner = Join-Path $tree 'benchmarks\cc\paper-data\crosslang-timing.mjs'
if (-not (Test-Path -LiteralPath $runner)) { Stop-Refusal "no crosslang runner at $runner" 'the tree may be older than this table' }
$refsDir = if ($Refs) { $Refs } else { Join-Path $tree 'benchmarks\rq1\crosslang' }
$argv = @($Languages, '--out', $out, '--reps', "$Reps", '--warmup', "$Warmup", '--timeout-ms', "$TimeoutMs",
    '--write-meta', (Join-Path $out 'crosslang.meta.json'), '--camel', $camelPath)
if (Test-Path -LiteralPath $refsDir) { $argv += @('--refs', $refsDir) }
if ($Cxx) { $argv += @('--cxx', $Cxx) }
if ($Window) { $argv += @('--window', $Window) }
Invoke-NodeStep $tree 'the three reference programs, round-robin, warm-up discarded' $runner $argv

if (-not $script:DryRun) {
    foreach ($name in @('crosslang-timing.csv', 'crosslang.meta.json')) {
        $path = Join-Path $out $name
        if (Test-Path -LiteralPath $path) { Write-IdentityBeside $path $identity; Write-Host ('[wrote] ' + $path) }
    }
}
Format-Table-Note 'these columns are the reference programs'' own spans: they are not comparable with a whole-process start-up and are not the matrix''s cpp number.'