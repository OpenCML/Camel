# The SSA line counts the audit page's §3-4 quotes, and the residue count, as one command.
#
# Three readings, one script, because the page's three numbers must come from one tree:
#
#   1. word boundary  -- `git grep -cE '\b[Ss][Ss][Aa]\b' -- src`, summed over the files. The
#      boundary is what makes the count mean anything: without it `passa*` and `neces*` match, and
#      the same question answers 20 times as much (the page's 64 against 1295).
#   2. no boundary    -- `git grep -ci 'ssa' -- src`, summed the same way. It is here as the
#      contrast, not as a reading of its own.
#   3. residue        -- the word-boundary lines whose file has no non-comment line that mentions
#      `ssa` at all. A comment that mentions `ssa` where the code still names the mechanism
#      (`SsaEnv`, `ssa_env.*`, `--lowering ssa`) is describing something that exists; a file whose
#      only `ssa` is in prose is the shape residue had: a name left behind by a structure that is
#      gone. The page's residue = 0 is this count, and it is defined here so it can be recomputed
#      rather than read out of the page.
#
# Both line counts differ from tree to tree: the numbers the audit quotes were read on one
# particular tree, so a run on another tree answers a different pair. Pass -Rev to name the tree.
#
#   pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev <rev>
#   pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev origin/integration
#
# Exit codes: 0 the three readings were taken; 2 the revision or the `src` tree could not be read.

[CmdletBinding()]
param(
    [string]$Rev = 'origin/integration',
    [string]$Path = ''
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($Path)) {
    $Path = (git rev-parse --show-toplevel 2>$null)
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($Path)) {
        Write-Host 'ssa-residue-recount: not inside a git tree; pass -Path'
        exit 2
    }
}
$Path = (Resolve-Path -LiteralPath $Path).Path

$tree = git -C $Path rev-parse --verify "$Rev^{commit}" 2>$null
if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($tree)) {
    Write-Host "ssa-residue-recount: cannot read '$Rev' as a commit"
    exit 2
}
$tree = $tree.Trim()

function Get-NodeLines([string]$revision) {
    $lines = git -C $Path grep -nE '\b[Ss][Ss][Aa]\b' $revision -- src 2>$null
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 1) {
        Write-Host "ssa-residue-recount: git grep failed on '$revision'"
        exit 2
    }
    return @($lines)
}

# `git grep -c` answers one `file:count` line per file; the total is the sum, which is what the
# page quotes. A file with no match is not listed, so no zero has to be filtered out.
function Get-Total([string]$revision, [string]$pattern, [switch]$IgnoreCase) {
    $flags = '-c'
    if ($IgnoreCase) { $flags = '-ci' }
    $lines = @(git -C $Path grep $flags $pattern $revision -- src 2>$null)
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 1) {
        Write-Host "ssa-residue-recount: git grep $flags failed on '$revision'"
        exit 2
    }
    $sum = 0
    foreach ($line in $lines) {
        if ($line -match ':([0-9]+)$') { $sum += [int]$matches[1] }
    }
    return $sum
}

$wordBoundary = Get-Total $tree '\b[Ss][Ss][Aa]\b'
$noBoundary = Get-Total $tree 'ssa' -IgnoreCase

# The residue: every word-boundary line, grouped by file. A file counts as live when one of its
# non-comment lines mentions `ssa`; a hit in a file that is not live is residue.
$hits = Get-NodeLines $tree
$perFile = @{}
$residue = New-Object System.Collections.Generic.List[string]
foreach ($hit in $hits) {
    if ($hit -notmatch '^(?:[^:]+:)?(?<file>src/.+?):(?<line>[0-9]+):(?<text>.*)$') { continue }
    $file = $matches['file']
    $perFile[$file] = 1 + [int]($perFile[$file])
}

foreach ($file in ($perFile.Keys | Sort-Object)) {
    $content = @(git -C $Path show "${tree}:$file" 2>$null)
    $live = $false
    foreach ($line in $content) {
        $trimmed = $line.TrimStart()
        if ($trimmed.StartsWith('//') -or $trimmed.StartsWith('/*') -or $trimmed.StartsWith('*')) { continue }
        if ($line -match '(?i)ssa') { $live = $true; break }
    }
    $word = if ($live) { 'live' } else { 'comment-only' }
    Write-Host ("  {0,-56} {1,3} hit(s)  {2}" -f $file, $perFile[$file], $word)
    if (-not $live) {
        foreach ($hit in $hits) {
            if ($hit -match ('^(?:[^:]+:)?' + [regex]::Escape($file) + ':')) { $residue.Add($hit) }
        }
    }
}

Write-Host ''
Write-Host "tree           $tree ($Rev)"
Write-Host "word boundary  $wordBoundary line(s)   git grep -cE '\b[Ss][Ss][Aa]\b' <rev> -- src"
Write-Host "no boundary    $noBoundary line(s)   git grep -ci 'ssa' <rev> -- src"
Write-Host "residue        $($residue.Count) line(s)   word-boundary hits in a file whose non-comment lines never mention ssa"
foreach ($line in $residue) { Write-Host "  $line" }

exit 0