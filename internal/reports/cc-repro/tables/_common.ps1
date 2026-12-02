# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The steps every reproduction script in this directory takes, and the one definition of a reading's
# identity. Dot-sourced by every `tables/<name>.ps1`:
#
#     . (Join-Path $PSScriptRoot '_common.ps1')
#
# ## What a reading's identity is (D-1202-149)
#
# Not the exe's sha256. The same sources with `dirty=false`, built twice in a row, give a byte-identical
# `camel.exe` (`lenA=lenB=1186304`, no differing run), so the build is deterministic; but the build stamp
# records the *tree's* state, and a rebuild on a dirty tree therefore writes a different exe from the same
# sources. A sha256 of the binary therefore says *when* a build happened, not *what* it is built from:
#
#     identity = revision  +  dirty  +  footprint
#
# `revision` is `git rev-parse HEAD` of the clean checkout, `dirty` must be false (a reading of a dirty
# tree belongs to no tree, and the script refuses rather than record one), and `footprint` is the build
# stamp's `<config>_<content-fingerprint>_<archive>/<...>` name -- the one name a reading carries for the
# binary that produced it (`scripts/build-info.js`, `scripts/check-build-stamp.mjs`). The exe's sha256 is
# written beside them as a note and is never an identity.
#
# `Get-Identity` refuses in three cases, each with a sentence the reader can act on: the tree is not a
# checkout, the checkout is dirty, or the install is not this tree's build (`scripts/build-info.js check`,
# the same test `camel-remote.ps1 -NoBuild` runs before a plan).
#
# ## What the scripts do with it
#
# `Initialize-OutDir` writes `<out>/identity.json` and `<out>/identity.txt` before anything runs, so a
# half-finished run still says which tree it belonged to; `Write-IdentityCsv` puts the same line at the top
# of any CSV these scripts write themselves. A CSV written by an instrument is left header-clean
# (`check-headers.mjs` reads the first line as the header) and gets `<csv>.identity.txt` beside it instead.

$ErrorActionPreference = 'Stop'

function Stop-Refusal([string]$Sentence, [string]$Hint = '') {
    $text = "[cc-repro] $Sentence"
    if ($Hint) { $text = "$text; $Hint" }
    [Console]::Error.WriteLine($text)
    exit 2
}

function Get-CcRepoRoot {
    # internal/reports/cc-repro/tables/_common.ps1 -> the checkout this file lives in
    return (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
}

function Get-TreeRoot([string]$Explicit) {
    $root = if ($Explicit) { $Explicit } else { Get-CcRepoRoot }
    if (-not (Test-Path -LiteralPath $root)) { Stop-Refusal "the tree $root does not exist" 'pass -Tree <checkout>' }
    return (Resolve-Path -LiteralPath $root).Path
}

function Invoke-Git([string]$Tree, [string[]]$GitArgs) {
    $out = & git -C $Tree @GitArgs 2>&1
    if ($LASTEXITCODE -ne 0) { Stop-Refusal "git $($GitArgs -join ' ') failed in $Tree" ($out -join ' ') }
    return $out
}

function Get-BinarySha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

<#
 The identity of a reading: revision + dirty + footprint, and the note that is not one.
#>
function Get-Identity([string]$Tree, [string]$Tag = 'latest', [string]$Config = '') {
    $revision = (Invoke-Git $Tree @('rev-parse', 'HEAD')).Trim()
    $status = @(Invoke-Git $Tree @('status', '--porcelain', '-u', 'normal'))
    if ($status.Count -gt 0) {
        Stop-Refusal "the tree $Tree is dirty ($($status.Count) path(s)), so a reading taken here belongs to no tree" `
            'commit or discard the changes, or point -Tree at the clean checkout the reading is for'
    }
    $install = Join-Path $Tree ('out\' + $Tag)
    $stampFile = Join-Path $install 'build-info.json'
    if (-not (Test-Path -LiteralPath $stampFile)) {
        Stop-Refusal "no build stamp at $stampFile, so the binary's identity is unknown" `
            "build the tree first (npm run build), or point -Tree at a checkout that was built"
    }
    $stamp = Get-Content -LiteralPath $stampFile -Raw | ConvertFrom-Json -AsHashtable
    # The stamp must be this tree's build: same content, same options. `check` is the guard
    # `camel-remote.ps1 -NoBuild` runs before a plan, so a reading and a plan run agree on what
    # "built from this tree" means.
    $check = & node (Join-Path $Tree 'scripts\build-info.js') check --tag $Tag --root $Tree 2>&1
    if ($LASTEXITCODE -ne 0) {
        Stop-Refusal "the install under $install is not this tree's build" `
            (($check | Select-Object -Last 3) -join ' ')
    }
    if ($Config -and $stamp['config'] -ne $Config) {
        Stop-Refusal "the install under $install is the $($stamp['config']) build, not $Config" 'build the configuration the table is read at'
    }
    $camel = Join-Path (Join-Path $install 'bin') 'camel.exe'
    $binarySha256 = if (Test-Path -LiteralPath $camel) { Get-BinarySha256 $camel } else { '' }
    return [ordered]@{
        revision   = $revision
        dirty      = [bool]$stamp['dirty']
        dirtyCount = [int]$stamp['dirtyCount']
        footprint  = [string]$stamp['footprint']
        config     = [string]$stamp['config']
        builtAt    = [string]$stamp['builtAt']
        buildRevision = [string]$stamp['revision']
        tree       = $Tree
        tag        = $Tag
        binary     = $camel
        binarySha256 = $binarySha256
        note       = 'the exe sha256 changes with the build moment and the tree''s dirty state: it is not the identity'
    }
}

function Get-CamelPath([string]$Explicit, [string]$Tree, [string]$Tag = 'latest') {
    if ($Explicit) {
        if (-not (Test-Path -LiteralPath $Explicit)) { Stop-Refusal "no binary at $Explicit" 'pass -Camel <path> or build the tree' }
        return (Resolve-Path -LiteralPath $Explicit).Path
    }
    $candidate = Join-Path (Join-Path (Join-Path $Tree 'out') $Tag) 'bin\camel.exe'
    if (-not (Test-Path -LiteralPath $candidate)) {
        Stop-Refusal "no binary at $candidate" 'pass -Camel <path> or build the tree'
    }
    return $candidate
}

function Format-IdentityLine($Identity) {
    return ('# revision={0} dirty={1} footprint={2} tree={3} config={4}' -f
        $Identity.revision, $Identity.dirty.ToString().ToLowerInvariant(), $Identity.footprint, $Identity.tree, $Identity.config)
}

<#
 Resolve the output directory, create it, and put the identity there before the first step runs.
 Default: $TMPDIR/cc-repro/<table> -- nothing a reading produces is committed to the tree.
#>
function Initialize-OutDir([string]$OutDir, [string]$Table, $Identity, [hashtable]$Parameters) {
    $dir = if ($OutDir) { $OutDir } else { Join-Path (Join-Path ([IO.Path]::GetTempPath()) 'cc-repro') $Table }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $dir = (Resolve-Path -LiteralPath $dir).Path
    $doc = [ordered]@{
        table      = $Table
        identity   = $Identity
        parameters = $Parameters
        machine    = [ordered]@{
            computer = $env:COMPUTERNAME
            os       = [System.Runtime.InteropServices.RuntimeInformation]::OSDescription
            cpus     = [Environment]::ProcessorCount
        }
        outDir     = $dir
    }
    $doc | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $dir 'identity.json') -Encoding utf8
    $lines = @(
        (Format-IdentityLine $Identity)
        ('# table={0} out={1}' -f $Table, $dir)
        ('# built {0} (config {1}); exe {2}' -f $Identity.builtAt, $Identity.config, $Identity.binary)
        ('# exe sha256 {0} -- a note, not the identity' -f $Identity.binarySha256)
        ('# parameters ' + (($Parameters.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' '))
    )
    Set-Content -LiteralPath (Join-Path $dir 'identity.txt') -Value $lines -Encoding utf8
    Write-Host ('[identity] revision {0} dirty {1} footprint {2}' -f $Identity.revision.Substring(0, 12), $Identity.dirty.ToString().ToLowerInvariant(), $Identity.footprint)
    Write-Host ('[out] {0}' -f $dir)
    return $dir
}

<#
 Put the identity at the top of a CSV these scripts wrote themselves. An instrument's CSV is left
 header-clean and gets `<csv>.identity.txt` instead, because `check-headers.mjs` reads line 1 as the header.
#>
function Write-IdentityCsv([string]$Path, $Identity) {
    $body = if (Test-Path -LiteralPath $Path) { Get-Content -LiteralPath $Path -Raw } else { '' }
    Set-Content -LiteralPath $Path -Value ((Format-IdentityLine $Identity) + "`n" + $body) -NoNewline -Encoding utf8
    Set-Content -LiteralPath ($Path + '.identity.txt') -Value (Format-IdentityLine $Identity) -Encoding utf8
}

function Write-IdentityBeside([string]$Path, $Identity) {
    Set-Content -LiteralPath ($Path + '.identity.txt') -Value (Format-IdentityLine $Identity) -Encoding utf8
}

<#
 Run one step, print the exact command line (so the mapping is auditable without running anything), and
 stop on a non-zero exit. `-DryRun` prints every step and runs none.
#>
function Invoke-Step([string]$What, [string]$File, [string[]]$Arguments) {
    $shown = '{0} {1}' -f $File, (($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' ')
    Write-Host ('[step] ' + $What)
    Write-Host ('       ' + $shown)
    if ($script:DryRun) { return }
    & $File @Arguments
    $code = $LASTEXITCODE
    if ($code -ne 0) {
        Stop-Refusal "the step '$What' exited $code" 'the output above names the failure'
    }
}

function Invoke-NodeStep([string]$Tree, [string]$What, [string]$Script, [string[]]$Arguments) {
    if (-not (Test-Path -LiteralPath $Script)) { Stop-Refusal "no instrument at $Script" 'the tree may be older than the instrument' }
    $node = (Get-Command node -ErrorAction SilentlyContinue)
    if (-not $node) { Stop-Refusal 'node is not on PATH' 'install Node or point PATH at it' }
    Invoke-Step $What $node.Source (@($Script) + $Arguments)
}

function Invoke-PwshStep([string]$What, [string]$Script, [string[]]$Arguments) {
    if (-not (Test-Path -LiteralPath $Script)) { Stop-Refusal "no instrument at $Script" 'the tree may be older than the instrument' }
    $pwsh = (Get-Command pwsh -ErrorAction SilentlyContinue)
    if (-not $pwsh) { Stop-Refusal 'pwsh is not on PATH' 'install PowerShell 7' }
    Invoke-Step $What $pwsh.Source (@('-NoProfile', '-File', $Script) + $Arguments)
}

function Assert-Tool([string]$Name, [string]$Hint) {
    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) { Stop-Refusal "$Name is not on PATH" $Hint }
}

function Format-Table-Note([string]$Text) { Write-Host ('[note] ' + $Text) }

<#
 Drive the RQ1 matrix's own cell runner over every (program, backend, setting) the caller names, and hand
 back the CSV rows it printed. `benchmarks/rq1/matrix/run_cell.ps1` is the instrument: it generates, compiles
 or interprets one case, reads the program's own `time::timed` spans and the instrumented `main` body, and
 prints the matrix's 13-column row. This wrapper adds nothing to what it measures.
#>
function Invoke-MatrixCells([string]$Tree, [string[]]$Ids, [string[]]$Backends, [int[]]$Opts,
    [string]$Size, [int]$Reps, [string]$Cores, [int]$TimeoutSec, [string]$Camel, [string]$WorkRoot) {
    $runCell = Join-Path $Tree 'benchmarks\rq1\matrix\run_cell.ps1'
    if (-not (Test-Path -LiteralPath $runCell)) { Stop-Refusal "no matrix driver at $runCell" 'the tree may be older than the matrix' }
    $pwsh = (Get-Command pwsh -ErrorAction SilentlyContinue)
    if (-not $pwsh) { Stop-Refusal 'pwsh is not on PATH' 'the matrix driver is a PowerShell script' }
    New-Item -ItemType Directory -Force -Path $WorkRoot | Out-Null
    $rows = New-Object System.Collections.Generic.List[string]
    foreach ($id in $Ids) {
        foreach ($be in $Backends) {
            foreach ($opt in $Opts) {
                $argv = @('-NoProfile', '-File', $runCell, '-Id', $id, '-Backend', $be, '-Opt', "$opt",
                    '-Size', $Size, '-Reps', "$Reps", '-TimeoutSec', "$TimeoutSec", '-Camel', $Camel, '-WorkRoot', $WorkRoot)
                if ($Cores) { $argv += @('-Cores', $Cores) }
                Write-Host ('[cell] {0} {1} opt={2} size={3} reps={4}' -f $id, $be, $opt, $Size, $Reps)
                Write-Host ('       pwsh ' + ($argv -join ' '))
                if ($script:DryRun) { continue }
                $printed = & $pwsh.Source @argv
                if ($LASTEXITCODE -ne 0) {
                    Stop-Refusal "the cell $id/$be/opt=$opt exited $LASTEXITCODE" 'the step above names the failure'
                }
                foreach ($line in $printed) {
                    # the driver prints its own header; the caller writes one header for the whole file
                    if ($line -match '^program,' -or $line -match '^#') { continue }
                    if ($line.Trim()) { $rows.Add($line) }
                }
            }
        }
    }
    return $rows
}

function Get-MatrixIds([string]$Tree) {
    $tsv = Join-Path $Tree 'benchmarks\rq1\matrix\programs.tsv'
    if (-not (Test-Path -LiteralPath $tsv)) { Stop-Refusal "no program list at $tsv" 'the tree may be older than the matrix' }
    return @(Get-Content -LiteralPath $tsv | Select-Object -Skip 1 | Where-Object { $_.Trim() } | ForEach-Object { ($_ -split "`t")[0] })
}

$script:MatrixHeader = 'program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail'

function Write-MatrixCsv([string]$Path, $Rows) {
    $lines = @($script:MatrixHeader) + @($Rows)
    Set-Content -LiteralPath $Path -Value $lines -Encoding utf8
    return $Path
}

# -- an instrument that writes into the tree ---------------------------------------------------
#
# A few drivers write their CSV beside themselves rather than into `--out` (`w8-field-equality.mjs` is the one
# as written). That file is usually a tracked reading, so running the driver dirties the tree the reading
# belongs to -- and the next run then refuses it, correctly. Everything that calls such a driver wraps the
# call:
#
#     $state = Save-TreeFile -Path $path
#     try { Invoke-NodeStep ... } finally { Restore-TreeFile -Tree $tree -Path $path -State $state }
#
# `Save-TreeFile` keeps the bytes (or records that the file was not there); `Restore-TreeFile` writes them back
# (or removes the file) and then asks git whether the path came back as it was: a step that leaves the tree
# changed is refused by name, instead of being left for the next identity check to discover. A reading never
# dirties the tree it is a reading of.

function Save-TreeFile([Parameter(Mandatory = $true)][string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        $full = (Resolve-Path -LiteralPath $Path).Path
        return [ordered]@{ path = $full; existed = $true; bytes = [System.IO.File]::ReadAllBytes($full) }
    }
    return [ordered]@{ path = $Path; existed = $false; bytes = $null }
}

function Restore-TreeFile([Parameter(Mandatory = $true)][string]$Tree, [Parameter(Mandatory = $true)]$State, [string]$Path = '') {
    $target = if ($Path) { $Path } else { $State.path }
    if ($State.existed) { [System.IO.File]::WriteAllBytes($State.path, $State.bytes) }
    elseif (Test-Path -LiteralPath $State.path) { Remove-Item -LiteralPath $State.path -Force }
    $relative = $target
    if ($target.StartsWith($Tree, [System.StringComparison]::OrdinalIgnoreCase)) {
        $relative = $target.Substring($Tree.Length).TrimStart('\', '/').Replace('\', '/')
    }
    $rows = @(git -C $Tree status --porcelain -u normal -- $relative)
    if ($rows.Count -gt 0) {
        Stop-Refusal ('the tree did not come back as the step found it: ' + $relative) ('restore it with: git -C ' + $Tree + ' checkout -- ' + $relative)
    }
    Write-Host ('[tree] ' + $relative + ' put back as found')
}
