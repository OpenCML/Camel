# What a checker's block reads back, and what the run makes of it: the tail line every row prints
# (first line that names a problem, then the last 40 lines, base64 on one line), the row it becomes,
# and the code the row gives the run. The scenes are real: each one generates the block for a checker
# whose script lives in a temporary directory, runs it through Git bash the way the host runs it, and
# reads the line back with the same function the run uses.
#
# A reading that exists on the console and not in the summary is a reading half the readers cannot
# see, so every row is captured -- passing or failing -- and a checker that printed nothing says so.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'camel-remote-checkers.ps1')
. (Join-Path $here 'git-bash.ps1')

$checks = 0
$failed = 0
function Check($name, $condition, $detail = '') {
    $script:checks++
    if ($condition) {
        Write-Output "PASS  $name"
    } else {
        $script:failed++
        Write-Output "FAIL  $name"
        if ($detail) { Write-Output ("      " + ($detail -replace "`r?`n", " / ")) }
    }
}

$bash = Get-GitBash
if (-not $bash) {
    Write-Output 'FAIL  a Git bash is on this machine: the checker blocks are shell, and this test runs them'
    Write-Output ''
    Write-Output '0 checks, 1 failed'
    exit 1
}

function ToPosix([string]$path) {
    $p = $path.Replace('\', '/')
    if ($p -match '^([A-Za-z]):(.*)$') { return '/' + $Matches[1].ToLower() + $Matches[2] }
    return $p
}

# One scene: the scripts a checker of a given shape would run, and a fresh directory to run them in.
function New-Scene([string]$name) {
    $root = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-check-tail-" + $name + '-' + [System.Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $root -Force | Out-Null
    return $root
}

# A checker's own shape: how it prints, and the code it exits with. `$Before`/`$After` are lines around
# the output; `$ErrorLine` is the one line that names a problem, where the scene has one.
function Set-Checker([string]$dir, [string]$file, [string[]]$lines, [int]$exit) {
    $text = if (@($lines).Count -eq 0) { "process.exit($exit);`n" } else {
        $json = ($lines -join "`n") | ConvertTo-Json -Compress
        "process.stdout.write($json + `"\n`");`nprocess.exit($exit);`n"
    }
    [System.IO.File]::WriteAllText((Join-Path $dir $file), $text, (New-Object System.Text.UTF8Encoding($false)))
}

# One row's block, generated the way the run generates it, run through the shell, and the lines read
# back: the tail reading, the footer line, and everything the block printed.
function Invoke-CheckerBlock([string]$dir, [string]$name, $spec) {
    $posix = ToPosix $dir
    $block = Get-CamelCheckerBlock -Name $name -Spec $spec -VerifyTag 'latest' -Jobs 8 -RemoteScratch $posix
    $script = "set -u`ncheckfail=0`n" + $block + "`nexit 0`n"
    $sh = Join-Path $dir "$name.sh"
    [System.IO.File]::WriteAllText($sh, ($script -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
    $output = @(& $bash -lc "cd '$posix' && bash '$posix/$name.sh' 2>&1")
    $tailLine = @($output | Where-Object { $_ -match '^check=[A-Za-z0-9._-]+-tail ' }) | Select-Object -First 1
    $footer = @($output | Where-Object { $_ -match '^\[camel-remote\] --- [A-Za-z0-9._-]+: exit \d+ ---$' }) | Select-Object -First 1
    return [pscustomobject]@{
        Output   = $output
        TailLine = $tailLine
        Footer   = $footer
        Reading  = $(if ($tailLine) { Get-CamelCheckTailReading -Line $tailLine } else { $null })
    }
}

$scenes = @()
try {
    # 1. A check that must fail: its own words are on the row, the first line that names a problem is
    #    there, and the run is not green. The full run of this scene is the block's own exit, so the
    #    verdict below sees the row a red deciding check makes.
    $root = New-Scene 'fail'
    $scenes += $root
    Set-Checker $root 'fail.mjs' @('list: a', 'list: b', 'error: 3 item(s) disagree', 'done: 1 case') 1
    $failSpec = @{ script = 'fail.mjs'; args = @() }
    $fail = Invoke-CheckerBlock $root 'fail' $failSpec
    Check 'a failing block prints a tail line' ($null -ne $fail.Reading) $fail.Output
    Check 'the tail line keeps the exit code the checker gave' ($fail.Reading.exit -eq 1 -and $fail.Footer -match 'exit 1')
    Check 'the failing row carries the first line that names a problem' (($fail.Reading.excerpt -join "`n").Contains('error: 3 item(s) disagree'))
    Check 'the failing row carries the tail the checker printed' (($fail.Reading.excerpt -join "`n").Contains('done: 1 case'))
    Check 'the tail is not marked truncated when it is the whole output' ($fail.Reading.truncated -eq $false -and $fail.Reading.lines -eq 4)
    $failEntry = Get-CamelCheckEntry -Name 'fail' -Exit $fail.Reading.exit -Excerpt $fail.Reading.excerpt -Lines $fail.Reading.lines -Truncated $fail.Reading.truncated -Spec $failSpec
    Check 'the failing row is red, fails, and decides' ($failEntry.severity -eq 'red' -and $failEntry.status -eq 'fail' -and $failEntry.decides)
    $failVerdict = Get-CamelCheckExitCode -Code 0 -Entries @($failEntry)
    Check 'a deciding red gives the run exit 11 and names itself' ($failVerdict.Code -eq 11 -and ($failVerdict.Red -join ',') -eq 'fail' -and $failVerdict.Why.Contains('fail'))
    $keptVerdict = Get-CamelCheckExitCode -Code 2 -Entries @($failEntry)
    Check 'a run that was already red keeps its own code and still names the red' ($keptVerdict.Code -eq 2 -and ($keptVerdict.Red -join ',') -eq 'fail')

    # 2. A check that passes: the row still carries what it printed, and the run stays green.
    $root = New-Scene 'pass'
    $scenes += $root
    Set-Checker $root 'pass.mjs' @('no unverified citation: 933 of 933 verified') 0
    $passSpec = @{ script = 'pass.mjs'; args = @() }
    $pass = Invoke-CheckerBlock $root 'pass' $passSpec
    Check 'a passing block prints a tail line too' ($null -ne $pass.Reading) $pass.Output
    Check 'the passing row carries its output, not an empty excerpt' ($pass.Reading.excerpt.Count -eq 1 -and $pass.Reading.excerpt[0].Contains('933 of 933'))
    $passEntry = Get-CamelCheckEntry -Name 'pass' -Exit $pass.Reading.exit -Excerpt $pass.Reading.excerpt -Lines $pass.Reading.lines -Truncated $pass.Reading.truncated -Spec $passSpec
    Check 'the passing row is green and decides' ($passEntry.severity -eq 'green' -and $passEntry.decides)
    Check 'a passing run is still exit 0' ((Get-CamelCheckExitCode -Code 0 -Entries @($passEntry)).Code -eq 0)

    # 3. A report-only check that is red: its reading is in the row with the reason its table row gives,
    #    and it decides nothing. The block must not feed `checkfail` for it either.
    $root = New-Scene 'report'
    $scenes += $root
    Set-Checker $root 'report.mjs' @('check-report: 3 finding(s): a, b, c') 1
    $reportSpec = @{ script = 'report.mjs'; args = @(); reportOnly = $true; reason = 'the count coming down is the work item'; findings = 's/.*check-report: ([0-9]+) finding.*/\1/p' }
    $report = Invoke-CheckerBlock $root 'report' $reportSpec
    Check 'a report-only block keeps its exit code out of checkfail' (-not $report.Output.Where({ $_ -match 'checkfail=' }).Count)
    Check 'a report-only block prints its own count beside the tail' ($report.Output -match '^check=report findings=3 mode=report$')
    $reportEntry = Get-CamelCheckEntry -Name 'report' -Exit $report.Reading.exit -Excerpt $report.Reading.excerpt -Lines $report.Reading.lines -Truncated $report.Reading.truncated -Spec $reportSpec
    Check 'the report-only row is red and does not decide' ($reportEntry.severity -eq 'red' -and -not $reportEntry.decides)
    Check 'the report-only row carries the reason it does not decide' ($reportEntry.reason -eq 'the count coming down is the work item')
    Check 'a report-only red leaves the run exit 0' ((Get-CamelCheckExitCode -Code 0 -Entries @($reportEntry)).Code -eq 0)

    # 4. A report longer than the tail: the first line that names a problem comes first, then the last
    #    40 lines, and the row says the tail is not the whole output.
    $root = New-Scene 'long'
    $scenes += $root
    # The line that names the problem is early enough that the last 40 lines do not contain it: the
    # tail is then the first error line plus 40 lines, and the reading says which is which.
    $longLines = @('head: reading 100 item(s)', 'error: item 2 disagreed') + @(3..101 | ForEach-Object { "item $_" })
    Set-Checker $root 'long.mjs' $longLines 1
    $long = Invoke-CheckerBlock $root 'long' @{ script = 'long.mjs'; args = @() }
    Check 'a long report says how many lines it printed' ($long.Reading.lines -eq 101) $long.Reading
    Check 'a long report marks the tail truncated' ($long.Reading.truncated -eq $true)
    Check 'the first line that names a problem leads the tail' ($long.Reading.excerpt[0].Contains('error: item 2 disagreed'))
    Check 'the tail is the first error line and the last 40 lines' ($long.Reading.excerpt.Count -eq 41 -and $long.Reading.excerpt[-1] -eq 'item 101')

    # 5. A checker that prints nothing says so, rather than leaving the excerpt empty.
    $root = New-Scene 'silent'
    $scenes += $root
    Set-Checker $root 'silent.mjs' @() 0
    $silent = Invoke-CheckerBlock $root 'silent' @{ script = 'silent.mjs'; args = @() }
    Check 'a checker that printed nothing leaves an excerpt saying so' ($silent.Reading.excerpt -join ' ' -like '*printed nothing*' -and $silent.Reading.lines -eq 0)

    # 5b. The run files a checker's result from the tail line when there is one, and from the console
    #     capture only when there is not. `findings` is read from the capture either way, because the
    #     block prints it beside the tail.
    $captured = @('check=report findings=3 mode=report', 'some console line')
    $tailText = [Convert]::ToBase64String([System.Text.Encoding]::UTF8.GetBytes("a`nb"))
    $tail = Get-CamelCheckTailReading -Line "check=report-tail exit=1 lines=9 trunc=1 tail64=$tailText"
    $withTail = Get-CamelCheckResult -Name 'report' -Exit 1 -Captured $captured -CapturedTotal 12 -Tail $tail
    Check 'the tail line is what the row reads when it arrived' (($withTail.excerpt -join ',') -eq 'a,b' -and $withTail.lines -eq 9 -and $withTail.truncated)
    Check 'the count printed beside the tail is still read from the capture' ($withTail.findings -eq 3)
    $withoutTail = Get-CamelCheckResult -Name 'report' -Exit 1 -Captured $captured -CapturedTotal 12
    Check 'a run with no tail line falls back to the console capture' (($withoutTail.excerpt -join ',') -eq ($captured -join ',') -and $withoutTail.truncated)
    Check 'a line that is not a tail line reads as nothing' ($null -eq (Get-CamelCheckTailReading -Line 'check=x-tail exit=1 lines=1 trunc=0'))

    # 6. The table itself: every row captures, and every report-only row carries a reason.
    $tokens = $null
    $parseErrors = $null
    $tool = Join-Path $here 'camel-remote.ps1'
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($tool, [ref]$tokens, [ref]$parseErrors)
    $tableAssignment = $ast.Find({
            param($n)
            $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $n.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $n.Left.VariablePath.UserPath -eq 'checkers'
        }, $true)
    $table = & ([scriptblock]::Create($tableAssignment.Right.Extent.Text))
    $noTail = @($table.Keys | Where-Object {
            $block = Get-CamelCheckerBlock -Name $_ -Spec $table[$_] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s'
            $block -notmatch 'tail64=' -or $block -notmatch 'check=' + [regex]::Escape($_) + '-tail'
        })
    Check 'every row of the table prints a tail line' ($noTail.Count -eq 0) ($noTail -join ', ')
    $reportOnly = @($table.Keys | Where-Object { $table[$_].reportOnly })
    Check 'the table has report-only rows' ($reportOnly.Count -gt 0) "$($reportOnly.Count)"
    $noReason = @($reportOnly | Where-Object { [string]::IsNullOrWhiteSpace([string]$table[$_].reason) })
    Check 'every report-only row says why it does not decide' ($noReason.Count -eq 0) ($noReason -join ', ')
    $problem = Get-CamelCheckerProblem -Name 'no-reason' -Spec @{ script = 'x.mjs'; reportOnly = $true }
    Check 'a report-only row with no reason is refused by name' ($problem -like "*'no-reason'*" -and $problem -like '*no reason*')
    Check 'a report-only row with a reason is not a problem' ($null -eq (Get-CamelCheckerProblem -Name 'ok' -Spec @{ script = 'x.mjs'; reportOnly = $true; reason = 'a reading, not a pass' }))

    # 7. A run that read no plan still writes a summary, and it is the shape a plan run's summary has:
    #    the keys are the same, the check rows are in `checks` and nowhere else, and the record says that
    #    no plan was read rather than leaving a plan's numbers at zero without saying why.
    $scene = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-check-only-' + [guid]::NewGuid().ToString('N'))
    $scenes += $scene
    $runName = '20261209_061500_4242_tsts'
    $file = New-CamelCheckOnlySummary -Path $scene -RunName $runName -ApprovedBy '' -Seconds 3
    Check 'the summary is written where a fetched one would be' (
        (Split-Path -Leaf $file) -eq 'summary.json' -and (Split-Path -Leaf (Split-Path -Parent $file)) -eq $runName)
    $rows = @(
        [pscustomobject]@{ name = 'check-doc-links'; status = 'pass'; severity = 'green'; exit = 0; plan = 'check'; decides = $true
            excerpt = @('no unverified citation: 931 of 931'); lines = 1; truncated = $false }
        [pscustomobject]@{ name = 'conformance'; status = 'fail'; severity = 'red'; exit = 1; plan = 'check'; decides = $true
            excerpt = @('a case failed'); lines = 2; truncated = $false }
        [pscustomobject]@{ name = 'headers'; status = 'fail'; severity = 'red'; exit = 1; plan = 'check'; decides = $false
            reason = 'a reading, not a pass'; excerpt = @('two headers disagree'); lines = 2; truncated = $false }
    )
    $note = Add-CamelCheckEntries -SummaryPath $file -Entries $rows
    $doc = Get-Content -LiteralPath $file -Raw | ConvertFrom-Json
    $read = @($doc.checks)
    Check 'the note says the rows went into the file' ($note -like '*wrote 3 check reading(s)*') $note
    Check 'the rows are in checks, in the shape a plan run writes them' (
        $read.Count -eq 3 -and $read[0].name -eq 'check-doc-links' -and [int]$read[1].exit -eq 1 -and
        [bool]$read[1].decides -and -not [bool]$read[2].decides -and [int]$read[1].lines -eq 2)
    Check 'a report-only row keeps the reason it does not decide by' ($read[2].reason -eq 'a reading, not a pass')
    Check 'the record says the run read no plan' (
        $doc.reading_record.mode -eq 'check' -and [int]$doc.reading_record.total -eq 0)
    Check 'the keys a plan summary carries are there' (
        @(@('generated_at', 'camel_exe', 'build', 'tier', 'jobs', 'approved_by', 'wall_ms', 'summary', 'tree', 'reading_record', 'checks') |
            Where-Object { -not ($doc.PSObject.Properties.Name -contains $_) }).Count -eq 0)
} finally {
    foreach ($dir in $scenes) { Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue }
}

Write-Output ''
Write-Output ("{0} checks, {1} failed" -f $checks, $failed)
if ($failed -gt 0) { exit 1 }