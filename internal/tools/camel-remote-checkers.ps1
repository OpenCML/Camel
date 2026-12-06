# The per-checker block of the host script `camel-remote.ps1` generates, as functions.
#
# A checker is a row of the `$checkers` table in that script: a script, its arguments, and a few
# marks. The host runs one block per row, and a block whose command came out as an interpreter with no
# script (`node` alone) reads its program from standard input and never returns -- while it holds the
# checkout's lock. Two rules keep that from being writable:
#
#   * a row without a script is refused on this side, by the row's name, before anything is pushed or
#     transferred (`Get-CamelCheckerProblem`, and `Get-CamelCheckerBlock` throws on the same test);
#   * every checker runs with standard input from /dev/null, so a checker that does ask for input gets
#     end-of-file at once instead of waiting.
#
# They are here, in their own file, because `internal/tools/camel-remote-args.test.ps1` reads the
# generated text without a host.

# Why this row cannot be run, as one line; `$null` when it can. The row is whatever the table holds
# under the name, so a name the table does not have arrives as `$null`.
function Get-CamelCheckerProblem {
    param([string]$Name, $Spec)
    if ($null -eq $Spec) {
        return "checker '$Name' has no row in the checkers table, so there is no command to run for it"
    }
    if ([string]::IsNullOrWhiteSpace([string]$Spec.script)) {
        return "checker '$Name' has a row with no script, so its command would be an interpreter reading standard input"
    }
    return $null
}

# The command a row runs, as the host shell receives it. `$VerifyTag` names the install a compiling
# checker is pointed at (`out/<tag>/bin/camel`, relative to the checkout, which is the working
# directory by then) and `$Jobs` is the width a compiling checker may narrow to the tokens it gets.
function Get-CamelCheckerCommand {
    param([string]$Name, $Spec, [string]$VerifyTag, [int]$Jobs)
    $problem = Get-CamelCheckerProblem -Name $Name -Spec $Spec
    if ($problem) { throw $problem }
    $camelArg = if ($Spec.compiler) { " --camel `"out/$VerifyTag/bin/camel`"" } else { '' }
    # Every row but the generated-file pair is a node script; those two name their own interpreter.
    $interp = if ($Spec.interpreter) { $Spec.interpreter } else { 'node' }
    $jobsArg = if ($Spec.compiles) { " --jobs $Jobs" } else { '' }
    return "$interp $($Spec.script) $(@($Spec.args) -join ' ')$camelArg$jobsArg"
}

# One block: a header naming the checker and its command, the command's own stdout and stderr, and a
# footer naming its exit code. The footer is what the workstation reads back; `checkfail` carries the
# first failure out of the stage. A `reportOnly` row captures the output so a count can be reduced out
# of it, and its exit code never reaches `checkfail`.
function Get-CamelCheckerBlock {
    param([string]$Name, $Spec, [string]$VerifyTag, [int]$Jobs, [string]$RemoteScratch)
    $shownCommand = Get-CamelCheckerCommand -Name $Name -Spec $Spec -VerifyTag $VerifyTag -Jobs $Jobs
    # Every checker runs under a token, and `run-quiet` hands it back the moment the checker is gone.
    # Standard input is /dev/null: a checker has nothing to read from the caller, and one that tried
    # would otherwise wait for a terminal nobody is at.
    $runUnderToken = "timeout 2400 bash `"`$R/internal/tools/host-tokens.sh`" run-quiet -- $shownCommand < /dev/null"
    if ($Spec.reportOnly) {
        # The output is captured so the reading can be reduced out of the checker's own summary, and
        # its exit code is kept out of `checkfail`, so a report that finds something does not turn the
        # gate red. The reading is `unknown` when the checker printed no summary (a missing script, an
        # early refusal) -- never a zero this run did not measure.
        $readingFile = "$RemoteScratch/check-$Name.out"
        return @"

echo '[camel-remote] --- check ${Name}: $shownCommand ---'
out='$readingFile'
$runUnderToken > "`$out" 2>&1
c=`$?
cat "`$out"
n=`$(sed -nE '$($Spec.findings)' "`$out" | head -n 1)
rm -f "`$out"
echo "check=${Name} findings=`${n:-unknown} mode=report"
echo "[camel-remote] --- ${Name}: exit `$c ---"
"@
    }
    return @"

echo '[camel-remote] --- check ${Name}: $shownCommand ---'
$runUnderToken 2>&1
c=`$?
if [ `$c -ne 0 ] && [ `$checkfail -eq 0 ]; then checkfail=`$c; fi
echo "[camel-remote] --- ${Name}: exit `$c ---"
"@
}

# One row for the gpu observation, as the run's reading states it. The observation is not a checker:
# it is a plan run whose functional results are judged in every window, and its row has two shapes,
# kept apart here instead of in the middle of the run:
#
#   * `judged`          -- the reading is a pass or a fail of the cases it printed, and its reds are
#                          the reds the ratchet compares. A case the machine refused is not among
#                          them: it did not run, and it is named in the row's excerpt with the
#                          driver's own words instead of being counted as either;
#   * `not-applicable`  -- the host answered that it has no usable device, so the layer was not
#                          observed: `skipped` / `none` / it does not decide, and the probe's own
#                          sentence is what the row says.
#
# A row of the second shape adds no red to the reading: a red nobody may act on must not appear in the
# list a red table is compared with.
function Get-CamelGpuCheckEntry {
    param(
        [Parameter(Mandatory)][string]$Name,
        [int]$Exit = 0,
        [ValidateSet('judged', 'not-applicable')][string]$Kind = 'judged',
        [string[]]$Reds = @(),
        [string]$Reason = '',
        [object]$Refused = @(),
        [object]$Result = $null
    )
    if ($Kind -eq 'not-applicable') {
        $lines = if ($Reason) { 1 } else { 0 }
        $excerpt = if ($Reason) { @($Reason) } else { @() }
        return [pscustomobject]@{
            name = $Name; exit = $Exit
            status = 'skipped'; severity = 'none'; plan = 'gpu'; decides = $false
            excerpt = $excerpt; findings = $null; lines = $lines; truncated = $false
        }
    }
    $green = $Exit -eq 0 -and @($Reds).Count -eq 0
    # The refusals are in the row but not in its red set: "not run" is a third answer, and a reader of
    # the reading has to be able to tell it from "ran and passed" without opening the console.
    $refusalLines = @(@($Refused) | Where-Object { $_ } | ForEach-Object {
            "not run, the machine refused its resources: $($_.name): $(if ($_.why) { $_.why } else { 'the refusal printed no code' })"
        })
    return [pscustomobject]@{
        name = $Name; exit = $Exit
        status = if ($green) { 'pass' } else { 'fail' }
        severity = if ($green) { 'green' } else { 'red' }
        plan = 'gpu'; decides = $false
        excerpt = @($Result.excerpt) + $refusalLines; findings = $null
        lines = $Result.lines; truncated = [bool]$Result.truncated
    }
}

# What the gpu reading changes about this run: which of the answers it is, and what the layer
# contributes to the exit code. One function, so the answer can be *asked* of it -- by a test that
# hands it a fake red set -- instead of only being read out of a branch. `Kind` is one of:
#
#   * `absent`        -- no observation ran;
#   * `not-applicable`-- the host answered that it has no usable device, so there is nothing to judge;
#   * `unread`        -- the sweep itself was not read (no token, no summary of its own);
#   * `judged`        -- the reading's functional results are judged -- in every window, because
#                        whether an output is right does not depend on who else is using the card. Reds
#                        are compared with the baseline, and a red nobody recorded (or a reading that
#                        named only part of its reds, or a red recorded for another reason) is news,
#                        which is the only thing that adds exit 5. Cases the machine refused are out of
#                        the red set before this reading arrives, so they cannot become news.
#
# `ExitCode` is the layer's contribution and nothing else: 0 unless this is `judged` news.
function Get-CamelGpuOutcome {
    param(
        [AllowNull()][object]$Reading = $null,
        [string[]]$Baseline = @(),
        [hashtable]$Reasons = @{},
        [hashtable]$Evidence = @{},
        [string[]]$Skipped = @()
    )
    $none = [pscustomobject]@{
        Kind = 'absent'; Incomplete = $false; ExitCode = 0
        Reds = @(); New = @(); Still = @(); Changed = @(); Unchecked = @(); Gone = @()
        SkippedRecorded = @(); NoReason = @(); Known = 0
    }
    if ($null -eq $Reading) { return $none }
    if ($Reading.state -eq 'not-applicable') {
        $none.Kind = 'not-applicable'
        return $none
    }
    if ($Reading.state -ne 'read') {
        $none.Kind = 'unread'
        return $none
    }
    $reds = @($Reading.red)
    # A reading that named only part of its reds cannot be compared by name, and the names it did not
    # print are exactly the ones nobody would look at: they count as news, and a recorded name it did
    # not print is NOT evidence that the name stopped being red. `red_more` is 0 when the reading
    # named every red.
    $incomplete = $Reading.redMore -gt 0
    $new = @($reds | Where-Object { $Baseline -notcontains $_ })
    $still = @($Baseline | Where-Object { $reds -contains $_ })
    # Recorded for one reason, red for another: the entry says what the gate should accept, and this
    # measures that claim instead of trusting the name. An entry with no reason recorded cannot be
    # checked, and says so rather than pretending.
    $changed = @($still | Where-Object {
            $Reasons[$_] -and $Evidence.ContainsKey($_) -and
            $Evidence[$_] -ne '-' -and $Evidence[$_] -ne $Reasons[$_] })
    # A case whose failure printed no code and no assertion says nothing about why it is red. That is
    # not the same as "red for another reason": it is a reading that does not reach the reason.
    $unchecked = @($still | Where-Object {
            $Reasons[$_] -and (-not $Evidence.ContainsKey($_) -or $Evidence[$_] -eq '-') })
    # Only a reading that named every red may say a recorded name is gone, and only of a name that ran:
    # a skipped case is not red and did not pass either, so it stays recorded and is said to be skipped.
    $gone = if ($incomplete) { @() } else { @($Baseline | Where-Object { $reds -notcontains $_ -and $Skipped -notcontains $_ }) }
    $news = $new.Count -gt 0 -or $incomplete -or $changed.Count -gt 0
    return [pscustomobject]@{
        Kind = 'judged'; Comparable = $true; Incomplete = $incomplete
        ExitCode = if ($news) { 5 } else { 0 }
        Reds = $reds; New = $new; Still = $still; Changed = $changed; Unchecked = $unchecked; Gone = $gone
        SkippedRecorded = @($Baseline | Where-Object { $Skipped -contains $_ })
        NoReason = @($still | Where-Object { -not $Reasons[$_] })
        Known = $reds.Count - $new.Count
    }
}

# The checkers' and the gpu observation's readings, written into the run's own `summary.json`: one entry
# per name, with the status its exit code says, what it printed, and its reds in `reading_record.reds`
# beside the plan's. A console line is a view of this list, never a second count of its own.
#
# `Entries` are objects with `name`, `exit`, `status` (`pass`/`fail`), `severity` (`red`/`green`),
# `plan` (`check`/`gpu`), `decides` (false for a report-only row) and `excerpt` (the checker's own last
# lines). The function returns one sentence: what it wrote, or why it wrote nothing.
function Add-CamelCheckEntries {
    param([string]$SummaryPath, [object[]]$Entries)
    if ([string]::IsNullOrWhiteSpace($SummaryPath)) {
        return 'no summary.json came back from this run, so the check readings are on the console only'
    }
    if (-not (Test-Path -LiteralPath $SummaryPath)) {
        return "no summary.json at $SummaryPath, so the check readings are on the console only"
    }
    $doc = $null
    try {
        $doc = Get-Content -LiteralPath $SummaryPath -Raw | ConvertFrom-Json
    } catch {
        return "the summary.json at $SummaryPath could not be read ($($_.Exception.Message)); the check readings are on the console only"
    }
    if ($null -eq $doc -or -not ($doc.PSObject.Properties.Name -contains 'reading_record')) {
        return "the summary.json at $SummaryPath carries no reading_record, so the check readings were not written into it"
    }
    $rows = @()
    foreach ($entry in @($Entries)) {
        $rows += [pscustomobject]@{
            name     = [string]$entry.name
            status   = [string]$entry.status
            severity = [string]$entry.severity
            exit     = [int]$entry.exit
            plan     = [string]$entry.plan
            decides  = [bool]$entry.decides
            excerpt  = @($entry.excerpt)
            lines    = [int]$entry.lines
            truncated = [bool]$entry.truncated
        }
    }
    $doc | Add-Member -NotePropertyName checks -NotePropertyValue $rows -Force
    # The reds go to the same list the plan's reds are in: a reader that compares a run with a red
    # table must not have to know that one kind of red lives in another field.
    $reds = @()
    if ($doc.reading_record.PSObject.Properties.Name -contains 'reds') {
        $reds = @($doc.reading_record.reds)
    }
    foreach ($row in $rows) {
        if ($row.severity -eq 'red') {
            $reds += [pscustomobject]@{ plan = $row.plan; test = $row.name; plan_path = $null }
        }
    }
    $doc.reading_record | Add-Member -NotePropertyName reds -NotePropertyValue $reds -Force
    $text = $doc | ConvertTo-Json -Depth 40
    [System.IO.File]::WriteAllText($SummaryPath, $text, (New-Object System.Text.UTF8Encoding($false)))
    $red = @($rows | Where-Object { $_.severity -eq 'red' }).Count
    return ("wrote {0} check reading(s) ({1} red) into {2}" -f $rows.Count, $red, $SummaryPath)
}