# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# A generated file the host sends back is written only into the tree it was made for.
#
# The host names the commit its tree sits on; the write happens when that is the commit the run staged
# and the tree here is still on it. A file made on another commit (a leftover of an earlier run, a
# lane rebased onto a newer integration since) carries rows that were true there, and writing it
# overwrites the rows this tree has. The verdict is measured on a real repository with two commits; the
# wiring is read from the tool's text.
$ErrorActionPreference = 'Stop'
$script:checked = 0
$script:failed = 0
function Check($name, $ok, $detail) {
    $script:checked += 1
    if ($ok) { Write-Host "  PASS  $name" } else { $script:failed += 1; Write-Host "  FAIL  $name"; if ($detail) { Write-Host "        $detail" } }
}

$here = $PSScriptRoot
. (Join-Path $here 'camel-remote-generated-tree.ps1')
$tool = [IO.File]::ReadAllText((Join-Path $here 'camel-remote.ps1')) -replace "`r`n", "`n"

# --- the verdict, on a repository with an older and a newer commit ---------------
$repo = Join-Path ([IO.Path]::GetTempPath()) ("camel-gen-tree-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $repo | Out-Null
try {
    git -C $repo init -q
    git -C $repo config user.email t@example.invalid
    git -C $repo config user.name t
    Set-Content -LiteralPath (Join-Path $repo 'a.txt') -Value 'one'
    git -C $repo add a.txt
    git -C $repo commit -q -m one
    $older = "$(git -C $repo rev-parse HEAD)".Trim()
    Set-Content -LiteralPath (Join-Path $repo 'a.txt') -Value 'two'
    git -C $repo commit -q -am two
    $newer = "$(git -C $repo rev-parse HEAD)".Trim()

    $same = Get-CamelGeneratedTreeVerdict -HostSha $newer -StagedSha $newer -LocalSha $newer
    Check 'the host tree on the staged commit, local still on it: written' $same.Write ($same.Message)

    $stale = Get-CamelGeneratedTreeVerdict -HostSha $older -StagedSha $newer -LocalSha $newer
    Check 'the host tree on an older commit: not written' (-not $stale.Write) 'the file would overwrite newer rows'
    Check 'the refusal names both commits and says nothing was written back' `
        ($stale.Message -eq "host tree $older is not the local tree $newer; generated files not written back") $stale.Message

    $moved = Get-CamelGeneratedTreeVerdict -HostSha $newer -StagedSha $newer -LocalSha $older
    Check 'the local tree moved off the staged commit during the run: not written' (-not $moved.Write) $moved.Message

    $silent = Get-CamelGeneratedTreeVerdict -HostSha '' -StagedSha $newer -LocalSha $newer
    Check 'the host did not name its commit: not written, and the line says unknown' `
        ((-not $silent.Write) -and ($silent.Message -match '^host tree unknown ')) $silent.Message
} finally {
    Remove-Item -LiteralPath $repo -Recurse -Force -ErrorAction SilentlyContinue
}

# --- the wiring --------------------------------------------------------------------
Check 'the -Generate stage names the host tree commit before it makes any file' `
    ($tool -match "generatedBlocks\.Add\('genfail=0'\)\n(?:[^\n]*\n){0,3}\s*\`$generatedBlocks\.Add\('echo ""__CAMEL_REMOTE_GENERATED_TREE__ host ") `
    'no host commit line in the generate stage'

Check 'the kept-file stage names the commit the kept file was made on' `
    ($tool -match '__CAMEL_REMOTE_GENERATED_TREE__ kept ') 'no commit line before a kept file'

Check 'the stream reader takes the commit line' `
    ($tool.Contains("'^__CAMEL_REMOTE_GENERATED_TREE__\s+(host|kept)\s+(\S+)`$'")) 'the line is not parsed'

$verdictAt = $tool.IndexOf('Get-CamelGeneratedTreeVerdict `')
$writeAt = $tool.IndexOf('[System.IO.File]::WriteAllBytes($generatedTarget, $generatedBytes)')
Check 'the verdict is asked before a generated file is written' `
    (($verdictAt -gt 0) -and ($writeAt -gt $verdictAt)) "verdict=$verdictAt write=$writeAt"

Check 'a kept file of another commit is discarded with a line and adds no problem' `
    ($tool.Contains('-not $generatedTreeVerdict.Write -and $generatedOne.kept') -and $tool.Contains('kept from host tree {1}, not the local tree {2}; discarded, not written back')) `
    'the kept case still fails the run'

$keptStale = Get-CamelGeneratedTreeVerdict -HostSha 'aaaa' -StagedSha 'bbbb' -LocalSha 'bbbb'
Check 'the verdict hands the caller both commits for the kept line' (($keptStale.HostSha -eq 'aaaa') -and ($keptStale.Against -eq 'bbbb')) $keptStale.Message
$keptFresh = Get-CamelGeneratedTreeVerdict -HostSha 'bbbb' -StagedSha 'bbbb' -LocalSha 'bbbb'
Check 'a kept file of the staged commit is written' $keptFresh.Write ''

Check 'the verdict compares with the commit this run staged' `
    ($tool -match '-StagedSha \$commit ') 'the staged commit is not the comparison'

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host "PASS camel-remote-generated-tree: $($script:checked) check(s)"
    exit 0
}
Write-Host "FAIL camel-remote-generated-tree: $($script:failed) of $($script:checked) check(s)"
exit 1
