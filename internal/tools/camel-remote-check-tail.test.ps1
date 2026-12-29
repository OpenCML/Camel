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
    # The count the block printed reaches the summary: the same console lines the run captures between
    # the header and the footer, filed through the run's own functions, written and read back.
    $reportResult = Get-CamelCheckResult -Name 'report' -Exit $report.Reading.exit -Captured @($report.Output | Where-Object { $_ -match '^check=report findings=' })
    $reportCounted = Get-CamelCheckEntry -Name 'report' -Exit $reportResult.exit -Excerpt $report.Reading.excerpt -Lines $report.Reading.lines -Truncated $report.Reading.truncated -Findings $reportResult.findings -FindingsWhy $reportResult.findings_why -Spec $reportSpec
    $countFile = New-CamelCheckOnlySummary -Path $root -RunName 'count-run' -Seconds 1
    [void](Add-CamelCheckEntries -SummaryPath $countFile -Entries @($reportCounted))
    $countRow = @((Get-Content -LiteralPath $countFile -Raw | ConvertFrom-Json).checks)[0]
    Check 'a report-only check that printed findings=3 has findings 3 in summary.json' ($countRow.findings -is [int] -and $countRow.findings -eq 3) ($countRow | ConvertTo-Json -Compress)
    $noCount = Get-CamelCheckEntry -Name 'report' -Exit 1 -Spec $reportSpec
    [void](Add-CamelCheckEntries -SummaryPath $countFile -Entries @($noCount))
    $noCountRow = @((Get-Content -LiteralPath $countFile -Raw | ConvertFrom-Json).checks)[0]
    Check 'a count that was not read is `unread` with a reason, not null' ($noCountRow.findings -eq 'unread' -and $noCountRow.findings_why -like '*no findings line*') ($noCountRow | ConvertTo-Json -Compress)
    $unknownResult = Get-CamelCheckResult -Name 'report' -Exit 1 -Captured @('check=report findings=unknown mode=report')
    $unknownEntry = Get-CamelCheckEntry -Name 'report' -Exit 1 -Findings $unknownResult.findings -FindingsWhy $unknownResult.findings_why -Spec $reportSpec
    Check 'a findings=unknown line is unread with the checker-side reason' ($null -eq $unknownEntry.findings -and $unknownEntry.findings_why -like '*printed no summary*')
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
# 8. The order a queued run takes a slot in: a reading that is waiting when a merge batch
    #    arrives does not take the slot first, and the readings still keep arrival order among
    #    themselves. The shell under test is the shipped fragment itself: `$slotPrioritySh` is a
    #    single-quoted here-string, so what is driven here is the text the generated script runs,
    #    not a copy of it.
    $slotAssign = $ast.Find({
            param($n)
            $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $n.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $n.Left.VariablePath.UserPath -eq 'slotPrioritySh'
        }, $true)
    # The value of the here-string, not its assignment: the right-hand side is a pipeline
    # expression wrapping the constant, so the constant is found under it.
    $slotConst = if ($slotAssign) {
        $slotAssign.Find({ param($n) $n -is [System.Management.Automation.Language.StringConstantExpressionAst] }, $true)
    } else { $null }
    Check '$slotPrioritySh is a single-quoted here-string in camel-remote.ps1' (
        $null -ne $slotConst -and
        $slotConst.StringConstantType -eq [System.Management.Automation.Language.StringConstantType]::SingleQuotedHereString) $slotAssign
    $slotSh = if ($slotConst) { $slotConst.Value } else { '' }
    Check 'the fragment carries the mark, the clear and the liveness answer' (
        $slotSh -match 'slot_priority_mark\(\)' -and
        $slotSh -match 'slot_priority_clear\(\)' -and
        $slotSh -match 'slot_priority_waiting\(\)' -and
        $slotSh -match 'slot_may_take\(\)' -and
        $slotSh -match 'kill -0') $slotSh

    # The two shipped blocks must mark before they poll: a mark placed after the first attempt
    # would leave the window this change exists to close.
    $toolText = [System.IO.File]::ReadAllText($tool)
    $testSlotBlock = [regex]::Match($toolText, '(?s)# --- the test slot -+.*?trap ''slot_priority_clear').Value
    $buildSlotBlock = [regex]::Match($toolText, '(?s)take_slot\(\) \{.*?\n\}').Value
    Check 'the test-slot block marks before its first poll' (
        $testSlotBlock.Length -gt 0 -and $testSlotBlock.IndexOf('slot_priority_mark') -ge 0 -and
        $testSlotBlock.IndexOf('slot_priority_mark') -lt $testSlotBlock.IndexOf('while :;'))
    Check 'the build-slot block marks before its first poll' (
        $buildSlotBlock.Length -gt 0 -and $buildSlotBlock.IndexOf('slot_priority_mark') -ge 0 -and
        $buildSlotBlock.IndexOf('slot_priority_mark') -lt $buildSlotBlock.IndexOf('while :;'))

    function Invoke-SlotShape([string]$dir, [string]$name, [string]$fragment, [string]$body, [hashtable]$files = @{}) {
        $fragPath = Join-Path $dir 'priority.sh'
        [System.IO.File]::WriteAllText($fragPath, ($fragment -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        foreach ($extra in $files.Keys) {
            [System.IO.File]::WriteAllText((Join-Path $dir $extra), ($files[$extra] -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        }
        $sh = Join-Path $dir "$name.sh"
        $script = "set -u`n" + $body + "`nexit 0`n"
        [System.IO.File]::WriteAllText($sh, ($script -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        $posix = ToPosix $dir
        return @(& $bash -lc "cd '$posix' && bash '$posix/$name.sh' 2>&1")
    }

    # 8a. A merge batch arrives while a reading is waiting: the reading sees the live mark and
    #     waits; the mark's owner clears it on the way out and the reading then takes the slot.
    #     The lane's first poll is after the mark exists, and the two lines carry a clock.
    $scene = New-Scene 'slot-merge-first'
    $scenes += $scene
    $body = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
export slot_dir
export reserved_slot=1
bash -c '. "$slot_dir/priority.sh"; slot_priority_mark; echo "merge_marked_at=$(date +%s%N)"; sleep 1; slot_priority_clear' &
merge_pid=$!
sleep 0.3
reserved_slot=0
echo "mark_before_lane_poll=$([ -e "$slot_dir/priority-$merge_pid" ] && echo yes || echo no)"
echo "lane_poll_at=$(date +%s%N)"
slot_may_take; echo "lane_first_attempt=$?"
slot_say_priority
slot_say_priority
sleep 2
echo "mark_after_merge_done=$([ -e "$slot_dir/priority-$merge_pid" ] && echo yes || echo no)"
slot_may_take; echo "lane_next_attempt=$?"
'@.Replace('__DIR__', (ToPosix $scene))
    $out = Invoke-SlotShape $scene 'merge-first' $slotSh $body
    Check 'a reading that is waiting sees a merge batch arrive and keeps waiting' (
        $out -contains 'mark_before_lane_poll=yes' -and $out -contains 'lane_first_attempt=1') ($out -join ' / ')
    Check 'the merge batch is told about once, however many rounds it waits' (
        @($out | Where-Object { $_ -match 'a merge batch or a promotion is waiting for a slot' }).Count -eq 1) ($out -join ' / ')
    Check 'the merge batch is marked before the reading polls' (
        [long](([regex]::Match(($out -join "`n"), 'merge_marked_at=(\d+)')).Groups[1].Value) -lt
        [long](([regex]::Match(($out -join "`n"), 'lane_poll_at=(\d+)')).Groups[1].Value))
    Check 'the mark clears when its owner goes, and the reading then takes the slot' (
        $out -contains 'mark_after_merge_done=no' -and $out -contains 'lane_next_attempt=0') ($out -join ' / ')

    # 8a. Which slot a run starts at: a lane never at 0, a reserved run at 0, and a reserved run that
    #     leaves the reserved slot at 1 for its build, so a merge batch finds slot 0 free beside it.
    $scene = New-Scene 'slot-first'
    $scenes += $scene
    $toolText = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1')) -replace "`r", ''
    $firstSh = [regex]::Match($toolText, '(?ms)^slot_first\(\) \{.*?^\}').Value -replace '`\$', '$'
    $body = $firstSh + "`n" + @'
reserved_slot=0 leave_reserved=0; echo "lane=$(slot_first build)$(slot_first test)"
reserved_slot=1 leave_reserved=0; echo "merge=$(slot_first build)$(slot_first test)"
reserved_slot=1 leave_reserved=1; echo "beside=$(slot_first build)"
'@
    $out = Invoke-SlotShape $scene 'slot-first' $slotSh $body
    Check 'a lane starts at slot 1, a merge at 0, and a compile beside a promotion leaves 0 free' (
        $out -contains 'lane=11' -and $out -contains 'merge=00' -and $out -contains 'beside=1') ($out -join ' / ')

    # 8b. Two readings that are not waiting and no mark: neither is told to wait.
    $scene = New-Scene 'slot-two-readings'
    $scenes += $scene
    $body = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=0
slot_may_take; echo "first_reading=$?"
slot_may_take; echo "second_reading=$?"
'@.Replace('__DIR__', (ToPosix $scene))
    $out = Invoke-SlotShape $scene 'two-readings' $slotSh $body
    Check 'with nobody waiting, neither of two readings is held back' (
        $out -contains 'first_reading=0' -and $out -contains 'second_reading=0') ($out -join ' / ')
    Check 'with no mark, a reading says nothing about a merge batch' (
        @($out | Where-Object { $_ -match 'a merge batch or a promotion is waiting for a slot' }).Count -eq 0) ($out -join ' / ')

    # 8c. A mark whose process is gone is not a waiter: it is removed and the reading takes the
    #     slot. Without this, one killed merge batch would block every reading for ever.
    $scene = New-Scene 'slot-dead-mark'
    $scenes += $scene
    $body = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=0
dead_pid=999999999
: > "$slot_dir/priority-$dead_pid"
echo "mark_present_before=$([ -e "$slot_dir/priority-$dead_pid" ] && echo yes || echo no)"
slot_may_take; echo "lane_attempt=$?"
echo "mark_left_after=$([ -e "$slot_dir/priority-$dead_pid" ] && echo yes || echo no)"
'@.Replace('__DIR__', (ToPosix $scene))
    $out = Invoke-SlotShape $scene 'dead-mark' $slotSh $body
    Check 'a mark whose pid is gone does not hold a reading back' (
        $out -contains 'mark_present_before=yes' -and $out -contains 'lane_attempt=0') ($out -join ' / ')
    Check 'the dead mark is removed rather than left to block the next reading' (
        $out -contains 'mark_left_after=no') ($out -join ' / ')

    # 8d. A merger that has TAKEN its slot is not in a reading's way: the mark is live only while
    #     the merger is waiting for a slot of one kind. The reading takes another slot of the same
    #     kind at once; when the merger waits for the other kind it marks again and is served
    #     first again. The three handshakes are files, so the scene does not depend on timing.
    $scene = New-Scene 'slot-merge-holds'
    $scenes += $scene
    $merger = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=1
slot_priority_mark
: > "$slot_dir/s1"
while [ ! -e "$slot_dir/s2" ]; do sleep 0.05; done
slot_priority_clear
: > "$slot_dir/s3"
while [ ! -e "$slot_dir/s4" ]; do sleep 0.05; done
slot_priority_mark
: > "$slot_dir/s5"
while [ ! -e "$slot_dir/s6" ]; do sleep 0.05; done
slot_priority_clear
: > "$slot_dir/s7"
'@.Replace('__DIR__', (ToPosix $scene))
    $body = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=0
bash "$slot_dir/merger.sh" &
while [ ! -e "$slot_dir/s1" ]; do sleep 0.05; done
slot_may_take; echo "reading_while_merge_waits=$?"
: > "$slot_dir/s2"
while [ ! -e "$slot_dir/s3" ]; do sleep 0.05; done
slot_may_take; echo "reading_after_merge_took_slot=$?"
: > "$slot_dir/s4"
while [ ! -e "$slot_dir/s5" ]; do sleep 0.05; done
slot_may_take; echo "reading_while_merge_waits_again=$?"
: > "$slot_dir/s6"
while [ ! -e "$slot_dir/s7" ]; do sleep 0.05; done
slot_may_take; echo "reading_after_second_take=$?"
wait
'@.Replace('__DIR__', (ToPosix $scene))
    $out = Invoke-SlotShape $scene 'merge-holds' $slotSh $body @{ 'merger.sh' = $merger }
    Check 'a reading waits while the merger is waiting for a slot' (
        $out -contains 'reading_while_merge_waits=1') ($out -join ' / ')
    Check 'a merger that holds its slot does not hold the reading back' (
        $out -contains 'reading_after_merge_took_slot=0') ($out -join ' / ')
    Check 'the merger marks again for the next kind of slot, and is served first again' (
        $out -contains 'reading_while_merge_waits_again=1') ($out -join ' / ')
    Check 'and it stops holding the reading back when that slot is taken too' (
        $out -contains 'reading_after_second_take=0') ($out -join ' / ')

    # 8e. Two readings wait for one kind of slot: the later one is held back until the earlier one has
    #     its slot, however often it looks. A reading killed outright leaves its ticket behind, and
    #     neither that ticket nor one whose pid now belongs to another process holds the queue. A
    #     ticket that went missing comes back in its old place. The handshakes are files.
    $scene = New-Scene 'slot-arrival-order'
    $scenes += $scene
    $early = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=0
slot_priority_mark build
: > "$slot_dir/e1"
while [ ! -e "$slot_dir/e2" ]; do sleep 0.05; done
rm -f "$slot_queue/$slot_ticket"
slot_may_take; echo "early_after_losing_its_ticket=$?"
: > "$slot_dir/e3"
while [ ! -e "$slot_dir/e4" ]; do sleep 0.05; done
slot_priority_clear
slot_priority_mark build
: > "$slot_dir/e5"
while :; do sleep 0.05; done
'@.Replace('__DIR__', (ToPosix $scene))
    $body = @'
slot_dir="__DIR__"
. "$slot_dir/priority.sh"
reserved_slot=0
wait_for() { while [ ! -e "$slot_dir/$1" ]; do sleep 0.05; done; }
bash "$slot_dir/early.sh" &
early=$!
wait_for e1
slot_priority_mark test
slot_may_take; echo "another_kind=$?"
slot_priority_clear
slot_priority_mark build
slot_may_take; echo "late_behind_early=$?"
slot_say_priority
slot_say_priority
: > "$slot_dir/e2"
wait_for e3
slot_may_take; echo "late_behind_restored=$?"
: > "$slot_dir/e4"
wait_for e5
slot_may_take; echo "late_once_early_has_its_slot=$?"
slot_priority_clear
slot_priority_mark build
slot_may_take; echo "late_behind_the_new_wait=$?"
kill -9 "$early"
wait "$early" 2>/dev/null
slot_may_take; echo "late_once_early_is_killed=$?"
: > "$slot_queue/00000000000000000001-1-$$"
slot_may_take; echo "a_reused_pid=$?"
slot_priority_clear
echo "tickets_left=$(ls "$slot_queue" | wc -l | tr -d ' ')"
'@.Replace('__DIR__', (ToPosix $scene))
    $out = Invoke-SlotShape $scene 'arrival-order' $slotSh $body @{ 'early.sh' = $early }
    foreach ($line in @(
            'another_kind=0', 'late_behind_early=1', 'early_after_losing_its_ticket=0', 'late_behind_restored=1',
            'late_once_early_has_its_slot=0', 'late_behind_the_new_wait=1', 'late_once_early_is_killed=0',
            'a_reused_pid=0', 'tickets_left=0')) {
        Check "readings are served in the order they began to wait: $line" ($out -contains $line) ($out -join ' / ')
    }
    Check 'a reading says once what it stands behind' (
        @($out | Where-Object { $_ -match '1 run\(s\) began to wait for this slot earlier' }).Count -eq 1) ($out -join ' / ')
    Check 'both blocks take a place in the queue of their own kind' (
        $testSlotBlock.Contains('slot_priority_mark test') -and $buildSlotBlock.Contains('slot_priority_mark "`$slot_kind"'))
} finally {
    foreach ($dir in $scenes) { Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue }
}

Write-Output ''
Write-Output ("{0} checks, {1} failed" -f $checks, $failed)
if ($failed -gt 0) { exit 1 }