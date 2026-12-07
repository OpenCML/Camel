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
    # Every checker runs as a plain command: the run's slot already says the host is not being asked for
    # more work than it has seats, and a checker takes no ticket of its own.
    # Standard input is /dev/null: a checker has nothing to read from the caller, and one that tried
    # would otherwise wait for a terminal nobody is at.
    $runUnder = "timeout 2400 $shownCommand < /dev/null"
    if ($Spec.reportOnly) {
        # The output is captured so the reading can be reduced out of the checker's own summary, and
        # its exit code is kept out of `checkfail`, so a report that finds something does not turn the
        # gate red. The reading is `unknown` when the checker printed no summary (a missing script, an
        # early refusal) -- never a zero this run did not measure.
        $readingFile = "$RemoteScratch/check-$Name.out"
        return @"

echo '[camel-remote] --- check ${Name}: $shownCommand ---'
out='$readingFile'
$runUnder > "`$out" 2>&1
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
$runUnder 2>&1
c=`$?
if [ `$c -ne 0 ] && [ `$checkfail -eq 0 ]; then checkfail=`$c; fi
echo "[camel-remote] --- ${Name}: exit `$c ---"
"@
}

# One row for the gpu observation, as the run's reading states it. The observation is not a checker:
# it is a plan run whose functional results are judged in every window, and its row has three answers
# to give, kept apart here instead of in the middle of the run:
#
#   * `judged`          -- the reading's functional reds are the reds the ratchet compares, and they
#                          are what this row is red for (`decides`). A case the machine refused did not
#                          run, and a case whose red was its own timing margin in a window nobody can
#                          read did not measure: both are named in the row's excerpt, by class, with
#                          the driver's own words or the figures, and neither is a red;
#   * `not-applicable`  -- the host answered that it has no usable device, so the layer was not
#                          observed: `skipped` / `none` with the probe's own sentence;
#   * neither -- a failure count with no functional red in it (every red refused or unreadable): the
#                          row says `skipped`, because "ran and nothing passed" and "judged and red"
#                          are different answers and a red table must not see the first as the second.
#
# The row is a reading of this layer: a red in it is a red. `decides` is true for both shapes, because
# what decides is the reading and not the shape; `skipped` says which shape it was.
function Get-CamelGpuCheckEntry {
    param(
        [Parameter(Mandatory)][string]$Name,
        [int]$Exit = 0,
        [ValidateSet('judged', 'not-applicable', 'not-run')][string]$Kind = 'judged',
        [string[]]$Reds = @(),
        [string]$Reason = '',
        [object]$Refused = @(),
        [string[]]$Incomparable = @(),
        [string]$Window = '',
        [object]$Reading = $null,
        [object]$Result = $null
    )
    if ($Kind -eq 'not-applicable' -or $Kind -eq 'not-run') {
        # `not-run`: the observation got no slot or printed no summary (`state=noslot` / `nosummary`) or
        # never ran. It is not a reading, so the row is neither red nor green and carries no counts.
        $lines = if ($Reason) { 1 } else { 0 }
        $excerpt = if ($Reason) { @($Reason) } else { @() }
        return [pscustomobject]@{
            name = $Name; exit = $Exit
            status = 'skipped'; severity = 'none'; plan = 'gpu'; decides = $true
            excerpt = $excerpt; findings = $null; lines = $lines; truncated = $false; reds = @()
        }
    }
    $reds = @(@($Reds) | Where-Object { $_ })
    # The two ways a failure is not a red are in the row but not in its red set: a reader of the
    # reading has to be able to tell "not run" and "could not be measured" from "ran and passed"
    # without opening the console.
    $refusalLines = @(@($Refused) | Where-Object { $_ } | ForEach-Object {
            "not run, the machine refused its resources: $($_.name): $(if ($_.why) { $_.why } else { 'the refusal printed no code' })"
        })
    $incomparableLines = @(@($Incomparable) | Where-Object { $_ } | ForEach-Object {
            "not comparable in this window, so not red and not a pass (a timing reading, and the window it ran in cannot read one): $_"
        })
    # The reading's own numbers first: a reader of the row can then tell how many of the failures were
    # reds from the numbers alone, and the class lines that follow name them. The window's own sentence
    # is in the row too, because "ten failed and six are red" is not readable without it: four of those
    # ten were not measured in it.
    $readingLines = @()
    if ($null -ne $Reading) {
        $readingLines += ("total={0} pass={1} fail={2} skip={3} refused={4}; not comparable: {5}; red: {6}" -f `
                $Reading.total, $Reading.pass, $Reading.fail, $Reading.skip, $Reading.refused,
            $incomparableLines.Count, $reds.Count)
    }
    $windowLines = if ($Window) { @("the window this sweep ran in: $Window") } else { @() }
    $redLines = if ($reds.Count -gt 0) { @("red: " + ($reds -join ', ')) } else { @('red: none') }
    # The row is a summary of the reading and keeps no capture of its own, so every line it has is in
    # it: `lines` is what it writes and `truncated` says nothing was cut. What it leaves out is the
    # sweep's own output, which the console carried whole.
    $captured = if ($null -ne $Result) { @($Result.excerpt) } else { @() }
    $excerpt = @($readingLines) + $windowLines + $refusalLines + $incomparableLines + $redLines + $captured
    $failures = 0
    if ($null -ne $Reading -and $null -ne $Reading.fail) { $failures = [int]$Reading.fail }
    $green = $reds.Count -eq 0 -and $failures -eq 0 -and $Exit -eq 0
    $status = if ($reds.Count -gt 0) { 'fail' } elseif ($green) { 'pass' } else { 'skipped' }
    return [pscustomobject]@{
        name = $Name; exit = $Exit
        status = $status
        severity = if ($reds.Count -gt 0) { 'red' } elseif ($green) { 'green' } else { 'none' }
        plan = 'gpu'; decides = $true
        excerpt = $excerpt; findings = $null
        lines = $excerpt.Count; truncated = $false
        # The cases this row is red for, by name. The row is one reading of a whole layer, so its
        # reds are the cases and not the row: a reader that compares a run with a red table needs the
        # case name, which is what `Add-CamelCheckEntries` writes into `reading_record.reds`.
        reds = @($reds)
    }
}

# What the gpu reading says about this run: which of the answers it is, and what is news in it.
# One function, so the answer can be *asked* of it -- by a test that hands it a fake red set --
# instead of only being read out of a branch. `Kind` is one of:
#
#   * `absent`        -- no observation ran;
#   * `not-applicable`-- the host answered that it has no usable device, so there is nothing to judge;
#   * `unread`        -- the sweep itself was not read (no token, no summary of its own);
#   * `judged`        -- the reading's functional results are judged -- in every window, because
#                        whether an output is right does not depend on who else is using the card. Reds
#                        are compared with the baseline, and a red nobody recorded (or a reading that
#                        named only part of its reds, or a red recorded for another reason) is news.
#                        Cases the machine refused are out of the red set before this reading arrives,
#                        so they cannot become news.
#
# `News` is what the reading has to say, not a contribution to the run's exit code: the exit code
# says the reading came back, and a red of this layer is a line of the reading.
function Get-CamelGpuOutcome {
    param(
        [AllowNull()][object]$Reading = $null,
        [string[]]$Baseline = @(),
        [hashtable]$Reasons = @{},
        [hashtable]$Evidence = @{},
        [string[]]$Skipped = @()
    )
    $none = [pscustomobject]@{
        Kind = 'absent'; Incomplete = $false; News = $false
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
        News = $news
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
# `plan` (`check`/`gpu`), `decides` (false only for a checker row that reports and does not decide; the gpu
# row decides, because it is the run's reading of that layer), `excerpt` (the last lines) and, for the
# gpu row, `reds`: the cases it is red for. The function returns one sentence: what it wrote, or why it
# wrote nothing.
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
    #
    # A checker's row is a name per case: the check itself is the red, so its name is the case and no
    # case list is involved. The gpu observation is one reading of a whole layer and carries its cases
    # in `reds`; each of them is written as its own row, with the case as `test`, because a red table
    # is keyed by case and a row named after the layer would say "the gpu layer is red" and never
    # which case -- which is the shape that made a promotion unable to compare these at all. A red
    # gpu row that arrives without that list is refused by name instead of falling back to the
    # layer's name: a row no red table can match would hide that the observation said nothing about
    # cases, and the reading would look written when it was not.
    $reds = @()
    if ($doc.reading_record.PSObject.Properties.Name -contains 'reds') {
        $reds = @($doc.reading_record.reds)
    }
    $redCases = @{}
    $noField = @()
    $emptyList = @()
    foreach ($entry in @($Entries)) {
        $cases = @()
        $hasField = $entry.PSObject.Properties.Name -contains 'reds'
        if ($hasField) { $cases = @($entry.reds | Where-Object { $_ }) }
        $name = [string]$entry.name
        $isGpuRed = ([string]$entry.plan -eq 'gpu') -and ([string]$entry.severity -eq 'red')
        if ($isGpuRed -and -not $hasField) { $noField += $name }
        elseif ($isGpuRed -and $cases.Count -eq 0) { $emptyList += $name }
        elseif ($cases.Count -eq 0) { $cases = @($name) }
        $redCases[$name] = $cases
    }
    if ($noField.Count -gt 0) {
        return ('the gpu observation row(s) {0} are red and carry no `reds` field, so the reading was not written: ' +
            'the observation names the cases it is red for, one entry per case in `reds` -- a red table is keyed by case, ' +
            'and a row named after the layer would say the layer is red and never which case') -f ($noField -join ', ')
    }
    if ($emptyList.Count -gt 0) {
        return ('the gpu observation row(s) {0} are red with an empty `reds` list, so the reading was not written: ' +
            'a red row of that layer names the cases it is red for, one entry per case, and an observation that read no ' +
            'case red is not red') -f ($emptyList -join ', ')
    }
    foreach ($row in $rows) {
        if ($row.severity -ne 'red') { continue }
        foreach ($case in @($redCases[[string]$row.name])) {
            $reds += [pscustomobject]@{ plan = $row.plan; test = $case; plan_path = $null }
        }
    }
    $doc.reading_record | Add-Member -NotePropertyName reds -NotePropertyValue $reds -Force
    $text = $doc | ConvertTo-Json -Depth 40
    [System.IO.File]::WriteAllText($SummaryPath, $text, (New-Object System.Text.UTF8Encoding($false)))
    $red = @($rows | Where-Object { $_.severity -eq 'red' }).Count
    return ("wrote {0} check reading(s) ({1} red) into {2}" -f $rows.Count, $red, $SummaryPath)
}