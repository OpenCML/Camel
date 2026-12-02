# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# tensor-d -- the D rows' tensor peer: D1 (MLP, large), D2 (image pipeline), D3 (MLP, small).
#
# WHAT IT MEASURES
#   The `tensor` and `tensor_peer` columns of `perf-matrix` -- the framework peer each D row is compared with
#   (D1 PyTorch, D2 NumPy, D3 PyTorch). The cell is the peer program's own run, timed inside the peer
#   (PyTorch's CUDA events or CPU clock, NumPy's own timer): the same rule as `crosslang-timing.mjs`, and the
#   reason `paper-data.mjs` carries the column empty with a reason instead of a guess.
#
# WHAT THIS SCRIPT CAN RUN TODAY
#   The MLP peer: `benchmarks/cc/paper-data/mlp-e-size.pytorch.py --n <n>` (torch 2.14.1, CPU, f32, eager) is
#   the D1/D3 peer in the tree. The image-pipeline peer (D2) has **no program in this tree**: the second batch
#   took it, and nothing here reproduces it.
#
# WHERE IT WRITES
#   <out>/pytorch-mlp-n<n>.log    the peer's own output, one log per width
#   <out>/tensor-d.index.csv      row, peer, n, log  (where each number is, not a number)
#   <out>/identity.json|.txt      revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table tensor-d -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table tensor-d -Sizes 64,1024

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    # The D1/D3 widths (the MLP peer). D2 has no peer program in the tree.
    [string]$Sizes = '64,1024',
    [int]$Reps = 3,
    [string]$Python = '',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'tensor-d' $identity @{ sizes = $Sizes; reps = $Reps }

$peer = Join-Path $tree 'benchmarks\cc\paper-data\mlp-e-size.pytorch.py'
if (-not (Test-Path -LiteralPath $peer)) { Stop-Refusal "no MLP peer at $peer" 'the D1/D3 peer program is not in this tree either' }
$pythonExe = if ($Python) { $Python } else { (Get-Command python -ErrorAction SilentlyContinue).Source }
if (-not $pythonExe) { Stop-Refusal 'python is not on PATH' 'the peer is a Python script' }

$index = @('row,peer,n,log')
foreach ($n in @($Sizes -split '[,\s]+' | Where-Object { $_ })) {
    $log = Join-Path $out ("pytorch-mlp-n$n.log")
    for ($rep = 1; $rep -le $Reps; $rep += 1) {
        Write-Host ('[peer] D1/D3 pytorch n={0} rep={1}' -f $n, $rep)
        Write-Host ('       python ' + $peer + ' --n ' + $n)
        if ($script:DryRun) { continue }
        $printed = & $pythonExe $peer --n $n 2>&1
        Add-Content -LiteralPath $log -Value $printed -Encoding utf8
        if ($LASTEXITCODE -ne 0) { Stop-Refusal "the peer at n=$n exited $LASTEXITCODE" "the log is at $log" }
    }
    $index += ('D1/D3,pytorch,{0},{1}' -f $n, $log)
}

if ($script:DryRun) {
    Format-Table-Note 'D2 (image pipeline) has no peer program in this tree: its cell stays empty with that reason.'
    exit 0
}
$indexCsv = Join-Path $out 'tensor-d.index.csv'
Set-Content -LiteralPath $indexCsv -Value $index -Encoding utf8
Write-IdentityBeside $indexCsv $identity
Write-Host ('[wrote] ' + $indexCsv)
Format-Table-Note 'D2 (image pipeline) has no peer program in this tree: its cell stays empty with that reason, never a number from another row.'