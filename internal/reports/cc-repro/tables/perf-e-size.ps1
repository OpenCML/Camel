# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# perf-e-size -- the MLP's size sweep: the training program at several widths, three back ends and PyTorch.
#
# WHAT IT MEASURES
#   `benchmarks/cc/paper-data/mlp-e-size.cml` is the timed training program: it prints its own segment times
#   (`train_ns` and its parts) on stdout. One cell = one width on one back end. The pytorch column is
#   `mlp-e-size.pytorch.py` run for the same width on CPU (`torch 2.14.1`, f32, eager). The preliminary
#   batch's command, from the meta file, is exactly `camel <mlp-e-size.cml> --arg n=<n> std::nvm|fvm|jit` and
#   `python mlp-e-size.pytorch.py --n <n>`; nothing here times anything.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch 2026-12-02 04:41:16-04:51:12: cores 0-15 (mask 0xffff), `-t 16`, pytorch
#   threads 16, gate load 16.5%, ~10 minutes for the widths the meta names (64 and 1024 have numbers; the
#   other widths were not taken). A formal reading wants the same widths in a quiet window.
#
# WHERE IT WRITES
#   <out>/raw/<backend>-n<n>.log    one log per cell: the program's own output, unparsed
#   <out>/raw/pytorch-n<n>.log      the reference run
#   <out>/perf-e-size.index.csv     backend, n, repetition, log, tail  (where each number is, not a number)
#   <out>/identity.json|.txt        revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE ONE STEP NOT IN THE TREE: `paper-data.mjs`'s `perf-e-size` family is a placeholder returning no rows, and
# nothing parses `train_ns` into the contract's cells. The logs carry the numbers; the reshape is the freeze
# night's (or a parser added to `paper-data.mjs`).
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-e-size -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-e-size -Sizes 64,1024 -Reps 3

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [string]$Sizes = '64,128,256,512,1024',
    [string[]]$Backends = @('nvm', 'fvm', 'jit'),
    [int]$Reps = 3,
    [int]$Threads = 16,
    [string]$Python = '',
    [switch]$SkipPytorch,
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'perf-e-size' $identity @{
    sizes = $Sizes; backends = ($Backends -join ','); reps = $Reps; threads = $Threads; pytorch = (-not $SkipPytorch)
}

$program = Join-Path $tree 'benchmarks\cc\paper-data\mlp-e-size.cml'
if (-not (Test-Path -LiteralPath $program)) { Stop-Refusal "no program at $program" 'the tree may be older than this table' }
$sizesList = @($Sizes -split '[,\s]+' | Where-Object { $_ })
$rawDir = Join-Path $out 'raw'
New-Item -ItemType Directory -Force -Path $rawDir | Out-Null

$index = New-Object System.Collections.Generic.List[string]
foreach ($n in $sizesList) {
    foreach ($backend in $Backends) {
        for ($rep = 1; $rep -le $Reps; $rep += 1) {
            $log = Join-Path $rawDir ("$backend-n$n-$rep.log")
            $argv = @('-t', "$Threads", $program, '--arg', "n=$n", $backend)
            Write-Host ('[cell] n={0} {1} rep={2}' -f $n, $backend, $rep)
            Write-Host ('       camel ' + ($argv -join ' '))
            if ($script:DryRun) { continue }
            $printed = & $camelPath @argv 2>&1
            Set-Content -LiteralPath $log -Value $printed -Encoding utf8
            if ($LASTEXITCODE -ne 0) { Stop-Refusal "n=$n on $backend exited $LASTEXITCODE" "the log is at $log" }
            $tail = @($printed | Where-Object { $_ -match 'ns|ms' } | Select-Object -Last 1)
            $index.Add(('{0},{1},{2},{3},"{4}"' -f $backend, $n, $rep, $log, ((($tail -join ' ') -replace '"', ''''))))
        }
    }
}

if (-not $SkipPytorch) {
    $reference = Join-Path (Join-Path $tree 'benchmarks\cc\paper-data') 'mlp-e-size.pytorch.py'
    if (-not (Test-Path -LiteralPath $reference)) { Stop-Refusal "no pytorch reference at $reference" 'the tree may be older than this table' }
    $pythonExe = if ($Python) { $Python } else { (Get-Command python -ErrorAction SilentlyContinue).Source }
    if (-not $pythonExe) { Stop-Refusal 'python is not on PATH' 'pass -Python <exe>, or -SkipPytorch to leave the column empty with its reason' }
    foreach ($n in $sizesList) {
        $log = Join-Path $rawDir ("pytorch-n$n.log")
        Invoke-Step "the pytorch reference at n=$n" $pythonExe @($reference, '--n', "$n")
        if (-not $script:DryRun) {
            # the reference prints its own number; keep the whole log beside the camel logs
            Write-Host ('[wrote] ' + $log + ' (the run above printed it)')
        }
    }
}

if ($script:DryRun) {
    Format-Table-Note 'a dry run stops here: the logs are what the freeze night reshapes into n,nvm,fvm,jit,cpp,pytorch.'
    exit 0
}

$indexCsv = Join-Path $out 'perf-e-size.index.csv'
Set-Content -LiteralPath $indexCsv -Encoding utf8 -Value (@('backend,n,repetition,log,tail') + $index)
Write-IdentityBeside $indexCsv $identity
Write-Host ('[wrote] {0} ({1} run(s))' -f $indexCsv, $index.Count)
Format-Table-Note 'the contract CSV is NOT written here: no parser in the tree reads train_ns into cells; see this script''s header.'