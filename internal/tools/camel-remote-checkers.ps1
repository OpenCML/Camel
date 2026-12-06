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
# it is a plan run that is judged only when the window it ran in is comparable, so its row has three
# shapes and they are kept apart here instead of in the middle of the run:
#
#   * `judged`          -- the window was comparable: the row is a pass or a fail of the reading it
#                          printed, and its reds are the reds the ratchet compares;
#   * `not-applicable`  -- the host answered that it has no usable device, so the layer was not
#                          observed: `skipped` / `none` / it does not decide, and the probe's own
#                          sentence is what the row says;
#   * `not-comparable`  -- the layer was read, but in a window whose host or cards were carrying
#                          somebody else's work: `not-comparable` / `none` / it does not decide, and
#                          the comparability sentence is what the row says. A red there is a reading
#                          of the machine, not of the code, and it enters no ratchet.
#
# A row of the second or third shape adds no red to the reading: a red nobody may act on must not
# appear in the list a red table is compared with.
function Get-CamelGpuCheckEntry {
    param(
        [Parameter(Mandatory)][string]$Name,
        [int]$Exit = 0,
        [ValidateSet('judged', 'not-applicable', 'not-comparable')][string]$Kind = 'judged',
        [string[]]$Reds = @(),
        [string]$Reason = '',
        [object]$Result = $null
    )
    if ($Kind -ne 'judged') {
        $status = if ($Kind -eq 'not-applicable') { 'skipped' } else { 'not-comparable' }
        $lines = if ($Reason) { 1 } else { 0 }
        $excerpt = if ($Reason) { @($Reason) } else { @() }
        return [pscustomobject]@{
            name = $Name; exit = $Exit
            status = $status; severity = 'none'; plan = 'gpu'; decides = $false
            excerpt = $excerpt; findings = $null; lines = $lines; truncated = $false
        }
    }
    $green = $Exit -eq 0 -and @($Reds).Count -eq 0
    return [pscustomobject]@{
        name = $Name; exit = $Exit
        status = if ($green) { 'pass' } else { 'fail' }
        severity = if ($green) { 'green' } else { 'red' }
        plan = 'gpu'; decides = $false
        excerpt = @($Result.excerpt); findings = $null
        lines = $Result.lines; truncated = [bool]$Result.truncated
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