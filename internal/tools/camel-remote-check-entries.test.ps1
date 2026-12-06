# What the checkers' and the gpu observation's readings become: entries in the run's `summary.json`,
# and reds in the same list the plan's reds are in. No host and no plan run are needed -- the summary
# is a file, and this is the code that writes it.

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
    $summaryPath = Join-Path $root 'summary.json'
    $summary = @{
        generated_at = '2026-01-01T00:00:00Z'
        summary = @{ pass = 2; fail = 0; skip = 0; xfail = 0 }
        test_timings = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.one'; red = $false })
        reading_record = @{
            commit = 'x'; tree = 'y'; tier = 'fast'; dirty = 0; cases = 'whole'
            reds = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.red'; plan_path = 'test/plans/a.plan.toml' })
        }
    }
    [System.IO.File]::WriteAllText($summaryPath, ($summary | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))

    $entries = @(
        [pscustomobject]@{ name = 'check-doc-links'; exit = 1; status = 'fail'; severity = 'red'; plan = 'check'; decides = $true; excerpt = @('benchmarks/x.mjs:9: no such file', '13 unverified citation(s)'); findings = $null }
        [pscustomobject]@{ name = 'headers'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $true; excerpt = @(); findings = $null }
        [pscustomobject]@{ name = 'program-holders'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $false; excerpt = @(); findings = 0 }
        [pscustomobject]@{ name = 'gpu-plans'; exit = 0; status = 'fail'; severity = 'red'; plan = 'gpu'; decides = $false; excerpt = @(); findings = $null }
    )
    $note = Add-CamelCheckEntries -SummaryPath $summaryPath -Entries $entries
    Check 'the note says it wrote the entries and names the file' ($note -like 'wrote 4 check reading(s) (2 red) into *')

    $doc = Get-Content -LiteralPath $summaryPath -Raw | ConvertFrom-Json
    Check 'the summary now carries a checks array of the same length' (@($doc.checks).Count -eq 4)
    $docLinks = @($doc.checks | Where-Object { $_.name -eq 'check-doc-links' })
    Check 'a red row is found by its name' ($docLinks.Count -eq 1)
    Check 'the row says red, fail and the exit code' ($docLinks[0].severity -eq 'red' -and $docLinks[0].status -eq 'fail' -and $docLinks[0].exit -eq 1)
    Check 'the row keeps what the checker printed' ((@($docLinks[0].excerpt) -join ' ') -like '*13 unverified citation(s)*')
    Check 'the row says how many lines it printed and whether the tail was all of it' ($docLinks[0].lines -eq 0 -and $docLinks[0].truncated -eq $false)
    Check 'a report-only row keeps that it does not decide' (@($doc.checks | Where-Object { $_.name -eq 'program-holders' })[0].decides -eq $false)
    Check 'the gpu observation is a row of its own, planned as gpu' (@($doc.checks | Where-Object { $_.name -eq 'gpu-plans' })[0].plan -eq 'gpu')

    $reds = @($doc.reading_record.reds)
    Check 'the plan red is still in the list' (@($reds | Where-Object { $_.test -eq 'a.red' }).Count -eq 1)
    Check 'check-doc-links is a red in the same list' (@($reds | Where-Object { $_.test -eq 'check-doc-links' -and $_.plan -eq 'check' }).Count -eq 1)
    Check 'the gpu observation red is in it too' (@($reds | Where-Object { $_.test -eq 'gpu-plans' -and $_.plan -eq 'gpu' }).Count -eq 1)
    Check 'nothing green became a red' (@($reds).Count -eq 3)
    Check 'the plan counts the summary carried were not touched' ($doc.summary.pass -eq 2 -and $doc.summary.fail -eq 0)
    Check 'the plan timings are not touched' (@($doc.test_timings).Count -eq 1)

    # A gpu row carries the cases it is red for, and each is written as its own red, keyed by case name:
    # a red table is keyed by case, and a row named after the layer would say "the gpu layer is red" and
    # never which case. The row itself stays one row, and nothing else in the record moves.
    $casesPath = Join-Path $root 'gpu-cases.json'
    [System.IO.File]::WriteAllText($casesPath, ($summary | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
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

    # A host with no CUDA device: that row is written as "asked, and the answer is about the machine"
    # -- skipped / none / does not decide -- and it adds no red to the reading. A green row would be
    # read as "the gpu layer is green", which it was not asked, and a red one as a defect in the code.
    $hostPath = Join-Path $root 'nohost.json'
    $hostSummary = @{
        generated_at   = '2026-01-01T00:00:00Z'
        summary        = @{ pass = 2; fail = 0; skip = 0; xfail = 0 }
        test_timings   = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.one'; red = $false })
        reading_record = @{
            commit = 'x'; tree = 'y'; tier = 'fast'; dirty = 0; cases = 'whole'
            reds   = @(@{ plan = 'test/plans/a.plan.toml'; test = 'a.red'; plan_path = 'test/plans/a.plan.toml' })
        }
    }
    [System.IO.File]::WriteAllText($hostPath, ($hostSummary | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
    $notApplicable = @(
        [pscustomobject]@{ name = 'check-doc-links'; exit = 0; status = 'pass'; severity = 'green'; plan = 'check'; decides = $true; excerpt = @(); findings = $null; lines = 0; truncated = $false }
        [pscustomobject]@{ name = 'gpu-plans'; exit = 0; status = 'skipped'; severity = 'none'; plan = 'gpu'; decides = $true; excerpt = @('not applicable on this host (no CUDA device): CUDA device 0 is not available (tiles:available() is false)'); findings = $null; lines = 1; truncated = $false }
    )
    $note4 = Add-CamelCheckEntries -SummaryPath $hostPath -Entries $notApplicable
    Check 'a host with no CUDA device writes both rows and calls it zero red' ($note4 -like 'wrote 2 check reading(s) (0 red) into *')
    $doc4 = Get-Content -LiteralPath $hostPath -Raw | ConvertFrom-Json
    $gpuRow = @($doc4.checks | Where-Object { $_.name -eq 'gpu-plans' })[0]
    Check 'the gpu row says skipped, none, and keeps that it decides' ($gpuRow.status -eq 'skipped' -and $gpuRow.severity -eq 'none' -and $gpuRow.decides -eq $true)
    Check 'the gpu row keeps the probe sentence' ((@($gpuRow.excerpt) -join ' ') -like '*no CUDA device*')
    Check 'and the gpu row adds no red to the reading' (@($doc4.reading_record.reds | Where-Object { $_.test -eq 'gpu-plans' }).Count -eq 0)
    Check 'the plan red is still there beside it' (@($doc4.reading_record.reds | Where-Object { $_.test -eq 'a.red' }).Count -eq 1)

    # A run whose summary never came back: the note says so, and nothing is invented.
    $note2 = Add-CamelCheckEntries -SummaryPath '' -Entries $entries
    Check 'no summary is said out loud, not written over' ($note2 -like '*console only*')
    $missing = Join-Path $root 'nope.json'
    $note3 = Add-CamelCheckEntries -SummaryPath $missing -Entries $entries
    Check 'a path that is not there says so' ($note3 -like '*no summary.json at*')
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output ''
Write-Output ("{0} checks, {1} failed" -f $checks, $failed)
if ($failed -gt 0) { exit 1 }