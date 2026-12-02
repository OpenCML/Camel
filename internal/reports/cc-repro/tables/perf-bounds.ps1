# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-bounds -- the upper bound line: `bound = T1 / T_serial` per program.
#
# WHAT IT MEASURES
#   `benchmarks/cc/paper-data/bounds.mjs` runs each program's timed variant under `std::prl` with `-t 1` and
#   reads two spans the program takes inside itself (`time::timed`): the whole body (`total_ns`) and the
#   segments `bounds.json` declares serial (with the reason each is serial). The ratio T1/T_serial is the
#   bound. The instrument times nothing itself; the two numbers are the program's own, which is why the
#   ratio is comparable across machines even though the millisecond values are not.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Not yet: the preliminary `perf-bounds.csv` is header-only (no program row has a number). The instrument
#   has been run at check sizes on the build host (the five programs of `bounds.json`, ~1-2 min); the formal
#   line is a workstation quiet-window reading, and the same command produces it.
#
# WHERE IT WRITES
#   <out>/perf-bounds.csv          the contract's `program, bound`
#   <out>/perf-bounds-spans.csv    program,total_ns,serial_ns,... -- what the ratio was read from
#   <out>/perf-bounds.meta.json    revision, binary sha256, arguments, the declarations used
#   <out>/identity.json|.txt       revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-bounds -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-bounds -Only fib,markov_chain -OutDir D:\Temp\cc-repro\perf-bounds

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # A comma list of the programs in bounds.json (default: every program it declares).
    [string]$Only = '',
    [int]$TimeoutMs = 900000,
    [string]$Tier = 'fast',
    [string]$Window = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-bounds' $identity @{
    only = $Only; timeoutMs = $TimeoutMs; tier = $Tier; window = $Window
}

$bounds = Join-Path $tree 'benchmarks\cc\paper-data\bounds.mjs'
$argv = @('--bin', $camelPath, '--root', $tree, '--out', $out, '--tier', $Tier, '--timeout', "$TimeoutMs", '--json')
if ($Only) { $argv += @('--only', $Only) }
if ($Window) { $argv += @('--window', $Window) }
Invoke-NodeStep $tree 'read the two spans per program and write the bound' $bounds $argv

if (-not $script:DryRun) {
    foreach ($name in @('perf-bounds.csv', 'perf-bounds-spans.csv', 'perf-bounds.meta.json')) {
        $path = Join-Path $out $name
        if (Test-Path -LiteralPath $path) { Write-Host ('[wrote] ' + $path) }
    }
    Write-IdentityBeside (Join-Path $out 'perf-bounds.csv') $identity
}
Format-Table-Note 'a program whose declared field it does not print is an error here, not an empty cell; a program missing from bounds.json is not measured.'