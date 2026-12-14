# What the checkers' and the gpu observation's readings become: entries in the run's `summary.json`,
# and reds in the same list the plan's reds are in. No host and no plan run are needed -- the summary
# is a file, and this is the code that writes it.
#
# The gpu observation is a reading of a layer with one answer per case: a red row carries the cases
# it is red for in `reds`, one row per case in the reading, and a red row without them is refused --
# by name, with the field it lacks -- instead of being written under the layer's name, which no red
# table can match and which would hide that the observation named no case at all.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'camel-remote-checkers.ps1')

$checks = 0
$failed = 0
function Check($name, $condition) {
    $script:checks++
    if ($condition) { Write-Output "PASS  $name" } else { $script:failed++; Write-Output "FAIL  $name" }
}

$root = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-check-entries-" + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
try {
    $summary = @{
        generated_at = '2026-01-01T00:00:00Z'
        summary = @{ pass = 2; fail = 0; skip = 0; xfail = 0 }
        test_timings = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.one'; red = $false })
        reading_record = @{
            commit = 'x'; tree = 'y'; tier = 'fast'; dirty = 0; cases = 'whole'
            reds = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.red'; plan_path = 'test/plans/a.plan.toml' })
        }
    }
    function FreshSummary($name) {
        $file = Join-Path $root $name
        [System.IO.File]::WriteAllText($file, ($summary | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
        return $file
    }

    # 1. Checker rows, and a gpu row the host answered "no CUDA device" for: that row is written as
    # "asked, and the answer is about the machine" -- skipped / none -- and adds no red to the reading.
    $summaryPath = FreshSummary 'summary.json'
    $entries = @(
        [pscustomobject]@{ name = 'check-doc-links'; exit = 1; status = 'fail'; severity = 'red'; plan = 'check'; decides = $true; excerpt = @('benchmarks/x.mjs:9: no such file', '13 unverified citation(s)'); findings = $null }
        [pscustomobject]@{ name = 'headers'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $true; excerpt = @(); findings = $null }
        [pscustomobject]@{ name = 'program-holders'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $false; excerpt = @(); findings = 0 }
        [pscustomobject]@{ name = 'gpu-plans'; exit = 0; status = 'skipped'; severity = 'none'; plan = 'gpu'; decides = $true; excerpt = @('not applicable on this host (no CUDA device): CUDA device 0 is not available (tiles:available() is false)'); findings = $null; lines = 1; truncated = $false }
    )
    $note = Add-CamelCheckEntries -SummaryPath $summaryPath -Entries $entries
    Check 'the note says it wrote the entries and names the file' ($note -like 'wrote 4 check reading(s) (1 red) into *')

    $doc = Get-Content -LiteralPath $summaryPath -Raw | ConvertFrom-Json
    Check 'the summary now carries a checks array of the same length' (@($doc.checks).Count -eq 4)
    $docLinks = @($doc.checks | Where-Object { $_.name -eq 'check-doc-links' })
    Check 'a red row is found by its name' ($docLinks.Count -eq 1)
    Check 'the row says red, fail and the exit code' ($docLinks[0].severity -eq 'red' -and $docLinks[0].status -eq 'fail' -and $docLinks[0].exit -eq 1)
    Check 'the row keeps what the checker printed' ((@($docLinks[0].excerpt) -join ' ') -like '*13 unverified citation(s)*')
    Check 'the row says how many lines it printed and whether the tail was all of it' ($docLinks[0].lines -eq 0 -and $docLinks[0].truncated -eq $false)
    Check 'a report-only row keeps that it does not decide' (@($doc.checks | Where-Object { $_.name -eq 'program-holders' })[0].decides -eq $false)
    Check 'the gpu observation is a row of its own, planned as gpu' (@($doc.checks | Where-Object { $_.name -eq 'gpu-plans' })[0].plan -eq 'gpu')
    Check 'a host with no device writes the gpu row as skipped / none and keeps that it decides' `
        (@($doc.checks | Where-Object { $_.name -eq 'gpu-plans' })[0].status -eq 'skipped' -and @($doc.checks | Where-Object { $_.name -eq 'gpu-plans' })[0].severity -eq 'none')

    $reds = @($doc.reading_record.reds)
    Check 'the plan red is still in the list' (@($reds | Where-Object { $_.test -eq 'a.red' }).Count -eq 1)
    Check 'check-doc-links is a red in the same list' (@($reds | Where-Object { $_.test -eq 'check-doc-links' -and $_.plan -eq 'check' }).Count -eq 1)
    Check 'the gpu row added no red to the reading' (@($reds | Where-Object { $_.plan -eq 'gpu' }).Count -eq 0)
    Check 'nothing green became a red' (@($reds).Count -eq 2)
    Check 'the plan counts the summary carried were not touched' ($doc.summary.pass -eq 2 -and $doc.summary.fail -eq 0)
    Check 'the plan timings are not touched' (@($doc.test_timings).Count -eq 1)

    # 2. A gpu row carries the cases it is red for, and each is written as its own red, keyed by case
    # name: a red table is keyed by case. The row itself stays one row, and nothing else moves.
    $casesPath = FreshSummary 'gpu-cases.json'
    $entriesWithCases = @(
        [pscustomobject]@{ name = 'check-doc-links'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $true; excerpt = @(); findings = $null }
        [pscustomobject]@{ name = 'gpu-plans'; exit = 1; status = 'fail'; severity = 'red'; plan = 'gpu'; decides = $true; excerpt = @('red: a.case, b.case'); findings = $null; reds = @('a.case', 'b.case') }
    )
    $note5 = Add-CamelCheckEntries -SummaryPath $casesPath -Entries $entriesWithCases
    Check 'the note counts rows, not the cases behind one row' ($note5 -like 'wrote 2 check reading(s) (1 red) into *')
    $doc5 = Get-Content -LiteralPath $casesPath -Raw | ConvertFrom-Json
    $gpuReds = @($doc5.reading_record.reds | Where-Object { $_.plan -eq 'gpu' })
    Check 'a gpu row writes one red row per case it is red for' ($gpuReds.Count -eq 2)
    Check 'each gpu red is keyed by the case name and keeps the list shape' `
        ((@($gpuReds | ForEach-Object { $_.test }) -join ',') -eq 'a.case,b.case' -and
            @($gpuReds | Where-Object { $null -ne $_.plan_path }).Count -eq 0 -and
            @($gpuReds | Where-Object { $_.plan -ne 'gpu' }).Count -eq 0)
    Check 'the row itself is still one row, named after the layer' `
        (@($doc5.checks | Where-Object { $_.name -eq 'gpu-plans' }).Count -eq 1 -and @($doc5.checks).Count -eq 2)
    Check 'the plan red beside them was not touched' (@($doc5.reading_record.reds | Where-Object { $_.test -eq 'a.red' }).Count -eq 1 -and @($doc5.reading_record.reds).Count -eq 3)

    # 3. Six cases, and seven: the reading keeps one red row per case, in the order the observation
    # named them, and the count of red *rows* in the note stays one (the layer was answered once).
    $six = @('gpu_case_a', 'gpu_case_b', 'gpu_case_c', 'gpu_case_d', 'gpu_case_e', 'gpu_case_f')
    $seven = @($six) + @('gpu_case_g')
    foreach ($set in @(@{ name = 'gpu-six.json'; cases = $six }, @{ name = 'gpu-seven.json'; cases = $seven })) {
        $path = FreshSummary $set.name
        $entriesN = @(
            [pscustomobject]@{ name = 'gpu-plans'; exit = 1; status = 'fail'; severity = 'red'; plan = 'gpu'; decides = $true; excerpt = @(); findings = $null; reds = $set.cases }
        )
        $noteN = Add-CamelCheckEntries -SummaryPath $path -Entries $entriesN
        $docN = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
        $rowsN = @($docN.reading_record.reds | Where-Object { $_.plan -eq 'gpu' })
        Check ("{0} cases write {1} gpu red row(s) and the plan red is still there" -f $set.cases.Count, $set.cases.Count) `
            ($rowsN.Count -eq $set.cases.Count -and (@($rowsN | ForEach-Object { $_.test }) -join ',') -eq ($set.cases -join ',') -and
                @($docN.reading_record.reds).Count -eq ($set.cases.Count + 1))
        Check ("the note for {0} cases counts the layer's row once" -f $set.cases.Count) ($noteN -like 'wrote 1 check reading(s) (1 red) into *')
    }

    # 4. A red gpu row with no case table is refused by name, with the field it lacks: a row named
    # after the layer matches no red table, and writing it would hide that the observation named no
    # case. Nothing is written -- the summary keeps what it came with.
    $noTable = FreshSummary 'gpu-no-table.json'
    $entriesNoTable = @(
        [pscustomobject]@{ name = 'gpu-plans'; exit = 1; status = 'fail'; severity = 'red'; plan = 'gpu'; decides = $true; excerpt = @(); findings = $null }
    )
    $noteNoTable = Add-CamelCheckEntries -SummaryPath $noTable -Entries $entriesNoTable
    $docNoTable = Get-Content -LiteralPath $noTable -Raw | ConvertFrom-Json
    Check 'a red gpu row with no `reds` field is refused, naming the row and the field' `
        ($noteNoTable.Contains('gpu-plans') -and $noteNoTable.Contains('`reds` field') -and $noteNoTable.Contains('not written'))
    Check 'the refusal writes nothing: no checks array, and the reds are the ones the summary came with' `
        (@($docNoTable.PSObject.Properties.Name) -notcontains 'checks' -and @($docNoTable.reading_record.reds).Count -eq 1)

    $emptyTable = FreshSummary 'gpu-empty-table.json'
    $entriesEmpty = @(
        [pscustomobject]@{ name = 'gpu-plans'; exit = 1; status = 'fail'; severity = 'red'; plan = 'gpu'; decides = $true; excerpt = @(); findings = $null; reds = @() }
    )
    $noteEmpty = Add-CamelCheckEntries -SummaryPath $emptyTable -Entries $entriesEmpty
    Check 'a red gpu row with an empty `reds` list is refused as an empty list, not as a missing one' `
        ($noteEmpty.Contains('gpu-plans') -and $noteEmpty.Contains('empty `reds` list') -and -not $noteEmpty.Contains('`reds` field'))

    # 5. A run whose summary never came back: the note says so, and nothing is invented.
    $note2 = Add-CamelCheckEntries -SummaryPath '' -Entries $entries
    Check 'no summary is said out loud, not written over' ($note2 -like '*console only*')
    $missing = Join-Path $root 'nope.json'
    $note3 = Add-CamelCheckEntries -SummaryPath $missing -Entries $entries
    Check 'a path that is not there says so' ($note3 -like '*no summary.json at*')
# 6. A row that does not decide says why, and the verdict counts only the rows that do: a
    #    report-only red leaves the code alone, and a red that decides is named. A run whose own code
    #    was not zero keeps it -- the plan's or the build's number is the more specific fact.
    $reasonPath = FreshSummary 'verdict.json'
    $reportSpec = @{ script = 'x.mjs'; reportOnly = $true; reason = 'the count coming down is the work item' }
    $verdictEntries = @(
        Get-CamelCheckEntry -Name 'headers' -Exit 1 -Excerpt @('8 member files carry a non-canonical header') -Lines 1 -Spec $reportSpec
        Get-CamelCheckEntry -Name 'check-doc-links' -Exit 1 -Excerpt @('13 unverified citation(s)') -Lines 1
    )
    $verdictNote = Add-CamelCheckEntries -SummaryPath $reasonPath -Entries $verdictEntries
    $verdictDoc = Get-Content -LiteralPath $reasonPath -Raw | ConvertFrom-Json
    $headersRow = @($verdictDoc.checks | Where-Object { $_.name -eq 'headers' })[0]
    $docLinksRow = @($verdictDoc.checks | Where-Object { $_.name -eq 'check-doc-links' })[0]
    Check 'a report-only row keeps its reason beside it in the summary' ($headersRow.reason -eq 'the count coming down is the work item')
    Check 'a deciding row carries no reason' ($docLinksRow.reason -eq '')
    Check 'a report-only row in the summary still says it does not decide' ($headersRow.decides -eq $false)
    $redVerdict = Get-CamelCheckExitCode -Code 0 -Entries $verdictEntries
    Check 'the verdict names only the red that decides' (($redVerdict.Red -join ',') -eq 'check-doc-links' -and $redVerdict.Code -eq 11)
    Check 'the verdict says why the run is not green' ($redVerdict.Why -like '*check-doc-links*')
    Check 'a run that was already red keeps its own code' ((Get-CamelCheckExitCode -Code 3 -Entries $verdictEntries).Code -eq 3)
    Check 'report-only reds alone leave the run exit 0' ((Get-CamelCheckExitCode -Code 0 -Entries @($verdictEntries[0])).Code -eq 0)
    Check 'a green run with no red rows stays exit 0' `
        ((Get-CamelCheckExitCode -Code 0 -Entries @(Get-CamelCheckEntry -Name 'x' -Exit 0)).Code -eq 0)

    # 7. A run that judged no cases (-UpdateGolden) has reading_record: null. The rows are still
    # written into the checks list, a red row stays red there, and the note says the reds have no
    # list to go into. A zero-red run is the same shape with nothing red to say.
    foreach ($shape in @(@{ label = 'one red'; exit = 1; sev = 'red'; st = 'fail'; reds = 1 }, @{ label = 'zero reds'; exit = 0; sev = 'green'; st = 'pass'; reds = 0 })) {
        $nullPath = Join-Path $root ("null-record-{0}.json" -f $shape.reds)
        [System.IO.File]::WriteAllText($nullPath, '{"generated_at":"x","reading_record":null,"checks":[]}', (New-Object System.Text.UTF8Encoding($false)))
        $nullEntries = @([pscustomobject]@{ name = 'check-doc-links'; exit = $shape.exit; status = $shape.st; severity = $shape.sev; plan = 'check'; decides = $true; excerpt = @('x'); findings = $null })
        $nullNote = $null
        $threw = $false
        try { $nullNote = Add-CamelCheckEntries -SummaryPath $nullPath -Entries $nullEntries } catch { $threw = $true }
        Check ("a null reading_record with {0} does not throw" -f $shape.label) (-not $threw)
        $nullDoc = Get-Content -LiteralPath $nullPath -Raw | ConvertFrom-Json
        Check ("a null reading_record with {0}: the row is written with its severity" -f $shape.label) `
            (@($nullDoc.checks).Count -eq 1 -and $nullDoc.checks[0].severity -eq $shape.sev)
        Check ("a null reading_record with {0}: the note reports the red count" -f $shape.label) `
            ($nullNote -like ("wrote 1 check reading(s) ({0} red) into *" -f $shape.reds) -and $nullNote -like '*reading_record is null*' -and $nullNote -like ("*its {0} red(s)*" -f $shape.reds))
    }
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}

# A checker's footer is read into a row under the checker's own name, and the run's verdict line,
# `[camel-remote] <name> exit <code> (...)`, names the checkout with the run's code. That name is
# `$name`, set once from `-Path`; the console handler runs in the script's scope, so any other
# assignment to `$name` outside a function rewrites what the verdict line prints -- a footer that did
# would make the line read `check-doc-links exit 1` for a run whose doc-links checker passed and whose cases
# failed. Every assignment to `$name` outside a function is counted from the syntax tree; there is one.
$toolPath = Join-Path $here 'camel-remote.ps1'
$parseErrors = $null
$toolAst = [System.Management.Automation.Language.Parser]::ParseFile($toolPath, [ref]$null, [ref]$parseErrors)
$nameAssignments = @($toolAst.FindAll({
    param($node)
    $node -is [System.Management.Automation.Language.AssignmentStatementAst] -and
        $node.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
        $node.Left.VariablePath.UserPath -eq 'name'
}, $true) | Where-Object {
    $inFunction = $false
    for ($at = $_.Parent; $null -ne $at; $at = $at.Parent) {
        if ($at -is [System.Management.Automation.Language.FunctionDefinitionAst]) { $inFunction = $true; break }
    }
    -not $inFunction
})
Check 'camel-remote.ps1 parses' (@($parseErrors).Count -eq 0)
Check 'the checkout name the verdict line prints is assigned once at script level, from -Path' (
    $nameAssignments.Count -eq 1 -and $nameAssignments[0].Extent.Text -match 'Split-Path -Leaf \$Path')

Write-Output ''
Write-Output ("{0} checks, {1} failed" -f $checks, $failed)
if ($failed -gt 0) { exit 1 }