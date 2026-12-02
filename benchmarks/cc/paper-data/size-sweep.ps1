# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The frozen-night plan's name for the size sweep the tree already carries:
#
#   pwsh benchmarks/cc/paper-data/size-sweep.ps1 -Id b1 -Sizes 50,100,200,400,800,1600,3200,6400,12800 `
#        -Backends nvm,fvm,jit,cpp -Opt 1 -Reps 3 -Cores 2
#
# `benchmarks/cc/paper-data/size-sweep.mjs` is the sweep itself (one row per size, back end and
# repetition, with the guarded tail the figure needs). This wrapper adds the two things a reading
# window has and a script cannot: a **CPU affinity mask** and **High** priority, and it speaks the
# plan's parameter names. `-Cores` is a mask, not a thread count (the matrix's own rule): on Windows
# a child inherits both the mask and the priority class, so one assignment here covers node and every
# camel and clang++ it starts. A mask that cannot be applied is a warning, not a silent unpinned run.
#
# `-Out` is the CSV the sweep writes (default: the core's own default, a temp path it prints).
# The reading is not committed: numbers belong in the paper's data directory, not in the tree.

[CmdletBinding()]
param(
  [string]$Id = 'b1',
  [string]$Sizes = '50,100,200,400,800,1600,3200,6400,12800',
  [string]$Backends = 'nvm,fvm,jit,cpp',
  [int]$Opt = 1,
  [int]$Reps = 3,
  [string]$Cores = '',
  [int]$TimeoutSec = 60,
  [string]$Camel = '',
  [string]$Clang = '',
  [string]$Out = '',
  [switch]$Smoke,
  [switch]$WhatIf
)

$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$sweep = Join-Path $here 'size-sweep.mjs'
if (-not (Test-Path $sweep)) { throw "size-sweep.mjs is missing beside this script: $sweep" }

$node = Get-Command node -ErrorAction SilentlyContinue
if (-not $node) { throw 'node is not on PATH: the sweep core is size-sweep.mjs' }

if ($Cores) {
  [long]$mask = 0
  foreach ($core in ($Cores -split '[,\s]+')) {
    if ($core -match '^\d+$') { $mask = $mask -bor ([long]1 -shl [int]$core) }
  }
  if ($mask -eq 0) { throw "-Cores '$Cores' holds no core number" }
  try {
    (Get-Process -Id $PID).ProcessorAffinity = [IntPtr]$mask
  } catch {
    Write-Warning "-Cores $Cores could not be applied to this process: $($_.Exception.Message)"
  }
  try {
    (Get-Process -Id $PID).PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High
  } catch {
    Write-Warning "High priority could not be applied: $($_.Exception.Message)"
  }
}

$argv = @(
  $sweep,
  '--id', $Id,
  '--sizes', $Sizes,
  '--backends', $Backends,
  '--opt', "$Opt",
  '--reps', "$Reps",
  '--timeout', "$TimeoutSec"
)
if ($Cores) { $argv += @('--cores', $Cores) }
if ($Camel) { $argv += @('--camel', $Camel) }
if ($Clang) { $argv += @('--clang', $Clang) }
if ($Out) { $argv += @('--out', $Out) }
if ($Smoke) { $argv += @('--smoke') }
if ($WhatIf) { $argv += @('--whatif') }

& $node.Source @argv
exit $LASTEXITCODE