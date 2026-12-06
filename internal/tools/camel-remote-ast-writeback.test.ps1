# The AST record's write-back: what it says it wrote, and what it leaves behind on the host.
#
# The record is rewritten in two places by one run: the host's checkout, which this tool reuses for the
# next run, and the workstation tree, which is where a lane reads it. A host checkout left dirty is what
# the next run's forced checkout refuses (`build-not-made`), and a workstation write nobody printed is a
# change a lane cannot check -- so the wrapper does both, and these cases read the wrapper.
$ErrorActionPreference = 'Stop'
$script:checked = 0
$script:failed = 0
function Check($name, $ok, $detail) {
    $script:checked += 1
    if ($ok) { Write-Host "  PASS  $name" } else { $script:failed += 1; Write-Host "  FAIL  $name"; if ($detail) { Write-Host "        $detail" } }
}

$here = $PSScriptRoot
$tool = [IO.File]::ReadAllText((Join-Path $here 'camel-remote.ps1')) -replace "`r`n", "`n"

Check 'the write-back prints the sha256 of the file it wrote' `
    (($tool -match 'Get-FileHash -LiteralPath \$astTarget -Algorithm SHA256') -and ($tool -match 'sha256 \{3\}')) `
    'the hash is not computed, or not printed'

Check 'the write-back prints the line delta against the file it had' `
    (($tool -match '\$astDelta = \$astAfter\.Count - \$astBefore\.Count') -and ($tool -match '\{2:\+0;-0;0\} vs before')) `
    'the line delta is not computed, or not printed'

Check 'the host checkout is put back after the record has left' `
    ($tool -match 'git -C "\$R" checkout -- test/plans/feat/parse/golden/ast_hashes\.txt 2>/dev/null \|\| true') `
    'the host copy is not restored'

# The order is the whole point: restoring before the send would put back an unfinished record, and the
# caller would write the old file into the workstation tree.
$sendAt = $tool.IndexOf('base64 "$R/test/plans/feat/parse/golden/ast_hashes.txt"')
$endAt = $tool.IndexOf("echo '__CAMEL_REMOTE_AST_FILE_END__'")
$restoreAt = $tool.IndexOf('git -C "$R" checkout -- test/plans/feat/parse/golden/ast_hashes.txt')
Check 'the restore comes after the record was sent back' `
    (($sendAt -gt 0) -and ($endAt -gt $sendAt) -and ($restoreAt -gt $endAt)) `
    "send=$sendAt end=$endAt restore=$restoreAt"

Check 'the restore cannot fail the run on its own (a put-back is not a result)' `
    ($tool -match "checkout -- test/plans/feat/parse/golden/ast_hashes\.txt 2>/dev/null \|\| true") `
    'the restore is allowed to fail the run'

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host "PASS camel-remote-ast-writeback: $($script:checked) check(s)"
    exit 0
}
Write-Host "FAIL camel-remote-ast-writeback: $($script:failed) of $($script:checked) check(s)"
exit 1