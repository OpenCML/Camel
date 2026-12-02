# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# libraries -- the library table: what each Camel library is written in, and what it is worth.
#
# WHAT IT MEASURES
#   Sizes and rule counts, counted from the tree -- no timing, and no backend:
#     * `lines`: physical lines (`wc -l`'s count, the column's own definition) per library row;
#     * `rules`: the `export rule` declarations per row;
#     * `operators`: the transforms a row's rulesets are written against (a vocabulary the reading names, not
#       a count: it is carried in the reading's meta, not measured).
#   The multi-file rows are `name=file1+file2` pairs: the differentiation row is `jvp.cml + transpose.cml`,
#   the quantization row is the single `int8.cml`. The other three rows' file sets are written in the
#   preliminary meta (`cells.<row>.lines_sum`), so they are named by `-Libraries`, not guessed here.
#
# WHERE IT HAS RUN, AND HOW LONG
#   Build host, preliminary batch 2026-12-02: pure source counting, load-insensitive, seconds. The four
#   comparison cells of the same table (`contract/metric/value/...`) are five separate probe readings, each
#   citing its own tree in the meta (`comparison_readings`); they are not reproduced here.
#
# WHERE IT WRITES
#   <out>/libraries-size.csv    category,lines_wc_l,decl_kind,decl_count -- the size reading's shape
#   <out>/libraries.csv         the contract's nine columns (`paper-data.mjs libraries`)
#   <out>/identity.json|.txt    revision + dirty + footprint (D-1202-149); exe sha256 is a note, not the identity
#
# THE COUNTER: `lines` here is `wc -l`, the column's stated definition. The preliminary reading's `lines` are
# `code_lines` (comments and string literals removed: 917 for jvp.cml against ~1100 physical), and that counter
# is `benchmarks/cc/paper-data/e3-recount.py`'s `code_lines`, which has no CLI of its own for a single file
# (`main()` runs on import, and it takes the stage triple). So this script reports the physical count beside the
# preliminary number and the difference is the comments; a `code_lines` CLI is a gap the freeze night must close
# if the paper wants the comment-free count.
#
# IDENTITY: revision + dirty + footprint; a dirty tree is refused.
#
# EXAMPLE
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table libraries -DryRun
#   pwsh -File internal/reports/cc-repro/repro.ps1 -Table libraries -Libraries 'differentiation=src/stdlib/rulesets/jvp.cml+src/stdlib/rulesets/transpose.cml;quantization=src/stdlib/rulesets/int8.cml'

[CmdletBinding()]
param(
    [string]$Tree = '',
    [string]$OutDir = '',
    [string]$Camel = '',
    [string]$Tag = 'latest',
    [string]$Libraries = 'differentiation=src/stdlib/rulesets/jvp.cml+src/stdlib/rulesets/transpose.cml;quantization=src/stdlib/rulesets/int8.cml',
    [switch]$DryRun
)

. (Join-Path $PSScriptRoot '_common.ps1')
$script:DryRun = [bool]$DryRun

$tree = Get-TreeRoot $Tree
$identity = Get-Identity -Tree $tree -Tag $Tag
$camelPath = Get-CamelPath $Camel $tree $Tag
$out = Initialize-OutDir $OutDir 'libraries' $identity @{ libraries = $Libraries }

$rows = @('category,lines_wc_l,decl_kind,decl_count')
$seen = 0
foreach ($row in ($Libraries -split ';' | Where-Object { $_.Trim() })) {
    $pair = $row -split '=', 2
    if ($pair.Count -ne 2) { Stop-Refusal "the row '$row' is not name=files" 'give -Libraries "name=file1+file2;name2=file"' }
    $name = $pair[0].Trim()
    $files = $pair[1] -split '\+' | ForEach-Object { $_.Trim() } | Where-Object { $_ }
    $lines = 0
    $rules = 0
    foreach ($file in $files) {
        $path = Join-Path $tree $file
        if (-not (Test-Path -LiteralPath $path)) { Stop-Refusal "no file $file in the tree" 'the reading names its files; name them with -Libraries' }
        # `wc -l` counts newlines, not lines: a last line with no trailing newline is not counted, which
        # is the count the preliminary meta records for int8.cml (71).
        $raw = Get-Content -LiteralPath $path -Raw
        $physical = ([regex]::Matches($raw, "`n")).Count
        $ruleCount = @((Get-Content -LiteralPath $path) | Where-Object { $_ -match '^\s*export\s+rule\b' }).Count
        $lines += $physical
        $rules += $ruleCount
        Write-Host ('[count] {0}: {1} physical line(s), {2} export rule(s)' -f $file, $physical, $ruleCount)
        $seen += 1
    }
    $rows += ('{0},{1},rule,{2}' -f $name, $lines, $rules)
}

if ($script:DryRun) { Format-Table-Note 'a dry run stops here: the counts above are not written.'; exit 0 }

$sizeCsv = Join-Path $out 'libraries-size.csv'
# paper-data.mjs reads this file with skip=2: two preamble lines (the reading's own title and units),
# then the header, then the rows.
$preamble = @('# libraries size reading', '# lines_wc_l is wc -l''s physical count; decl_kind=rule with decl_count = the export rule declarations')
Set-Content -LiteralPath $sizeCsv -Value ($preamble + $rows) -Encoding utf8
Write-IdentityBeside $sizeCsv $identity
Write-Host ('[wrote] {0} ({1} file(s) counted)' -f $sizeCsv, $seen)

$shaper = Join-Path $tree 'benchmarks\cc\paper-data\paper-data.mjs'
Invoke-NodeStep $tree 'shape the size reading into the contract CSV' $shaper @(
    'libraries', '--libraries', $sizeCsv, '--camel', $camelPath, '--out', $out, '--tier', 'fast')
Write-IdentityBeside (Join-Path $out 'libraries.csv') $identity
Format-Table-Note 'the four comparison cells of each row are separate probe readings (each cites its own tree in the meta); they are not counted here.'
