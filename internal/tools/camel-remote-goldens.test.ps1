# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The goldens a `-UpdateGolden` run rewrote are carried into the calling tree, each to its own path,
# whether the file here was absent, empty or already holding bytes. The host's stream is fed to the
# parser as lines, the way the tool reads it; the write is measured on a scratch directory.
$ErrorActionPreference = 'Stop'
$script:checked = 0
$script:failed = 0
function Check($name, $ok, $detail) {
    $script:checked += 1
    if ($ok) { Write-Host "  PASS  $name" } else { $script:failed += 1; Write-Host "  FAIL  $name"; if ($detail) { Write-Host "        $detail" } }
}

$here = $PSScriptRoot
. (Join-Path $here 'camel-remote-goldens.ps1')
$tool = [IO.File]::ReadAllText((Join-Path $here 'camel-remote.ps1')) -replace "`r`n", "`n"

function Get-Stream {
    param([object[]]$Files, [int]$Count = -1, [string]$State = 'read', [bool]$End = $true)
    $lines = @('some host output', '__CAMEL_REMOTE_GOLDENS_BEGIN__')
    foreach ($f in $Files) {
        $lines += "GOLDEN_PATH=$($f.path)"
        $lines += '__CAMEL_REMOTE_GOLDEN_BEGIN__'
        $b64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($f.text))
        for ($i = 0; $i -lt $b64.Length; $i += 76) { $lines += $b64.Substring($i, [Math]::Min(76, $b64.Length - $i)) }
        $lines += '__CAMEL_REMOTE_GOLDEN_END__'
    }
    if ($Count -lt 0) { $Count = @($Files).Count }
    $lines += "GOLDENS_COUNT=$Count"
    $lines += "GOLDENS_STATE=$State"
    if ($End) { $lines += '__CAMEL_REMOTE_GOLDENS_END__' }
    $lines += 'host output after'
    return $lines
}
function Read-Block {
    param([string[]]$Lines)
    $block = New-CamelGoldenBlock
    $outside = @()
    foreach ($l in $Lines) {
        if (-not (Step-CamelGoldenBlock -Block $block -Line $l -CleanLine $l.Trim())) { $outside += $l }
    }
    return [pscustomobject]@{ Block = $block; Outside = $outside }
}
function New-Root {
    $root = Join-Path ([IO.Path]::GetTempPath()) ("camel-goldens-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $root | Out-Null
    return $root
}

$newPath = 'test/plans/feat/x/golden/new_one.txt'
$emptyPath = 'test/plans/feat/x/golden/was_empty.txt'
$oldPath = 'test/plans/feat/x/golden/old.txt'
$samePath = 'test/plans/feat/x/golden/same.txt'
$odd = 'test/plans/feat/y/expected/declared_elsewhere.txt'
$files = @(
    [pscustomobject]@{ path = $newPath; text = "new golden`n" },
    [pscustomobject]@{ path = $emptyPath; text = "filled`nin`n" },
    [pscustomobject]@{ path = $oldPath; text = "rewritten`n" },
    [pscustomobject]@{ path = $samePath; text = "unchanged`n" },
    [pscustomobject]@{ path = $odd; text = "outside a golden directory`n" }
)

# --- the parser: the block's lines are consumed, the others are left to the caller ------------------
$read = Read-Block (Get-Stream -Files $files)
Check 'the lines outside the block are not consumed' ((@($read.Outside) -join '|') -eq 'some host output|host output after') ($read.Outside -join '|')
Check 'every payload of the block is read' (@($read.Block.List).Count -eq 5 -and $read.Block.Count -eq 5 -and $read.Block.State -eq 'read' -and $read.Block.Ended)

# --- the write: absent, empty, different and identical locals ----------------------------------------
$root = New-Root
try {
    foreach ($rel in @($emptyPath, $oldPath, $samePath)) {
        $p = Join-Path $root $rel
        New-Item -ItemType Directory -Path (Split-Path -Parent $p) -Force | Out-Null
    }
    [IO.File]::WriteAllBytes((Join-Path $root $emptyPath), [byte[]]@())
    [IO.File]::WriteAllText((Join-Path $root $oldPath), "old text`n")
    [IO.File]::WriteAllText((Join-Path $root $samePath), "unchanged`n")
    $out = @(Write-CamelGoldenSet -Block $read.Block -Root $root 6>&1 | ForEach-Object { "$_" })
    $text = $out -join "`n"
    Check 'a golden with no file here is written' ([IO.File]::ReadAllText((Join-Path $root $newPath)) -eq "new golden`n")
    Check 'a golden whose file here is empty is written' ([IO.File]::ReadAllText((Join-Path $root $emptyPath)) -eq "filled`nin`n")
    Check 'a golden whose file here has other bytes is rewritten' ([IO.File]::ReadAllText((Join-Path $root $oldPath)) -eq "rewritten`n")
    Check 'a golden declared outside a golden/ directory is written' ([IO.File]::ReadAllText((Join-Path $root $odd)) -eq "outside a golden directory`n")
    Check 'every file is named with its path and byte count' (
        $text -match [regex]::Escape("golden $newPath (11 bytes) written") -and
        $text -match [regex]::Escape("golden $samePath (10 bytes) already identical") -and
        $text -match [regex]::Escape("golden $odd (") )
    Check 'the summary counts agree with the lines' (
        $text -match '5 rewritten on the host, 4 written here, 1 already identical, 0 left stale' -and
        ([regex]::Matches($text, '(?m)\) written\s*$')).Count -eq 4)
} finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }

$root = New-Root
try {
    $result = Write-CamelGoldenSet -Block $read.Block -Root $root 6>$null
    Check 'the result carries the counts' ($result.Written -eq 5 -and $result.Same -eq 0 -and $result.Announced -eq 5 -and $result.Problems.Count -eq 0)
} finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }

# --- a golden the host wrote empty is an empty file here ---------------------------------------------
$root = New-Root
try {
    $emptyRead = Read-Block (Get-Stream -Files @([pscustomobject]@{ path = $newPath; text = '' }))
    $result = Write-CamelGoldenSet -Block $emptyRead.Block -Root $root 6>$null
    $target = Join-Path $root $newPath
    Check 'an empty golden is carried as an empty file' ((Test-Path -LiteralPath $target) -and ([IO.File]::ReadAllBytes($target)).Length -eq 0 -and $result.Problems.Count -eq 0)
} finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }

# --- a file that cannot be carried is named, and the others are still written -----------------------
$root = New-Root
try {
    $mixed = @(
        [pscustomobject]@{ path = $newPath; text = "fine`n" },
        [pscustomobject]@{ path = 'test/plans/../../escape/golden/x.txt'; text = "no`n" },
        [pscustomobject]@{ path = 'src/not_a_golden.txt'; text = "no`n" }
    )
    $mixedRead = Read-Block (Get-Stream -Files $mixed)
    $out = @(Write-CamelGoldenSet -Block $mixedRead.Block -Root $root 6>&1)
    $result = $out | Where-Object { $_ -is [pscustomobject] } | Select-Object -Last 1
    Check 'the good file is written beside the refused ones' ([IO.File]::ReadAllText((Join-Path $root $newPath)) -eq "fine`n")
    Check 'each refused path is named' ($result.Problems.Count -eq 2 -and ($result.Problems -join '|') -match 'escape' -and ($result.Problems -join '|') -match 'not_a_golden')
    Check 'nothing outside the tree was written' (-not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $root) 'escape')))
} finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }

# --- a block that is not whole writes nothing --------------------------------------------------------
foreach ($case in @(
    @{ name = 'no end marker'; lines = (Get-Stream -Files $files -End $false) },
    @{ name = 'a list the host could not read'; lines = (Get-Stream -Files $files -State 'unread') },
    @{ name = 'a count that does not match'; lines = (Get-Stream -Files $files -Count 6) })) {
    $root = New-Root
    try {
        $partial = Read-Block $case.lines
        $result = Write-CamelGoldenSet -Block $partial.Block -Root $root 6>$null
        Check ("writes nothing: " + $case.name) ($result.Problems.Count -eq 1 -and @(Get-ChildItem -LiteralPath $root -Recurse -File).Count -eq 0) ($result.Problems -join '; ')
    } finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
}

# --- the wiring: the tool reads the stream and writes the set through these functions ----------------
Check 'the tool reads the host stream through the block parser' ($tool -match 'Step-CamelGoldenBlock -Block \$goldenBlock')
Check 'the tool writes the set through Write-CamelGoldenSet' ($tool -match 'Write-CamelGoldenSet -Block \$goldenBlock -Root \$Path')
Check 'the host sends the plans-declared goldens as well as the golden/ directories' (
    $tool -match 'grep -qxF -- "\$gpath" "\$gdecl"' -and $tool -match "t\.kind !== 'snapshot'")

Write-Host ("{0} checked, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
