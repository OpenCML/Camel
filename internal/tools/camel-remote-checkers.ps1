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
    # A check that does not decide the run is an exemption, and an exemption without a sentence is a
    # check nobody can argue with: the reason is what the summary shows beside the row, so a reader of
    # a green run can tell a reading from a pass. The row is refused here, before anything is sent.
    if ($Spec.reportOnly -and [string]::IsNullOrWhiteSpace([string]$Spec.reason)) {
        return "checker '$Name' is marked report only and gives no reason: a check that does not decide the run says why it does not"
    }
    return $null
}

# The command a row runs, as the host shell receives it. `$VerifyTag` names the install a compiling
# checker is pointed at (`out/<tag>/bin/camel`, relative to the checkout, which is the working
# directory by then) and `$Jobs` is the width a compiling checker may narrow to the tokens it gets.
function Get-CamelCheckerCommand {
    param([string]$Name, $Spec, [string]$VerifyTag, [int]$Jobs, [string]$ChangedBase = '')
    $problem = Get-CamelCheckerProblem -Name $Name -Spec $Spec
    if ($problem) { throw $problem }
    $camelArg = if ($Spec.compiler) { " --camel `"out/$VerifyTag/bin/camel`"" } else { '' }
    # Every row but the generated-file pair is a node script; those two name their own interpreter.
    $interp = if ($Spec.interpreter) { $Spec.interpreter } else { 'node' }
    $jobsArg = if ($Spec.compiles) { " --jobs $Jobs" } else { '' }
    # A row may set environment variables for its command (`env`, name to value). A value is written
    # inside double quotes, so the host shell expands `$HOME` and the like to the host's own path.
    $envWords = ''
    if ($Spec.env) {
        foreach ($key in @($Spec.env.Keys | Sort-Object)) { $envWords += "$key=`"$($Spec.env[$key])`" " }
        $envWords = "env $envWords"
    }
    # A row that reads the run's change writes `{base}` where the commit the change is measured from
    # goes: the sha this side resolved, because the host holds the lane's commits and not the base
    # branch. A run with no base leaves the word out and the checker resolves its own.
    $argWords = @(@($Spec.args) | ForEach-Object { if ($_ -eq '{base}') { $ChangedBase } else { $_ } } | Where-Object { $_ -ne '' })
    return "$envWords$interp $($Spec.script) $($argWords -join ' ')$camelArg$jobsArg"
}

# The words a failing script prints about itself. The list is deliberately small: it names what a
# checker says when it refuses, and a line that happens to carry the word inside a longer word
# (`failed` in `refused to fail`) is still the checker's own sentence. It is used on the host, where
# the checker's output is read, so the summary can carry the first line that names a problem even
# when the report is longer than the tail below it.
$CamelCheckErrorPattern = '(^|[^A-Za-z])(error|Error|ERROR|fail|Fail|FAIL|failed|Failed|refused|Refused|panic|Panic|Traceback|cannot|Cannot|denied|Denied|not found|no such file)([^A-Za-z]|$)'

# One block: a header naming the checker and its command, the command's own stdout and stderr, a line
# carrying the reading's tail, and a footer naming its exit code.
#
# The block tees the command's output into a file of its own, so the rest of it reads that file instead
# of depending on what reached the caller's console: the tail line carries the first line that names a
# problem and the last `TailLines` lines, base64-encoded on one line, because a reading that exists on
# the console and not in the summary is a reading half the readers cannot see. Every row is captured,
# passing or failing: a check that has something to say says it whether or not it decided the run.
#
# `checkfail` carries the first failure out of the stage for a row that decides; a `reportOnly` row
# keeps its exit code out of it and publishes its count instead, and its reason travels in the row.
function Get-CamelCheckerBlock {
    param([string]$Name, $Spec, [string]$VerifyTag, [int]$Jobs, [string]$RemoteScratch, [int]$TailLines = 40, [string]$ChangedBase = '')
    $shownCommand = Get-CamelCheckerCommand -Name $Name -Spec $Spec -VerifyTag $VerifyTag -Jobs $Jobs -ChangedBase $ChangedBase
    # Every checker runs as a plain command: the run's slot already says the host is not being asked for
    # more work than it has seats, and a checker takes no ticket of its own.
    # Standard input is /dev/null: a checker has nothing to read from the caller, and one that tried
    # would otherwise wait for a terminal nobody is at.
    # A report-only row that reads the build tree runs while the run still holds its build slot. Its number
    # decides nothing, so it gets ten minutes of that slot and then reads `unknown`.
    $limitSeconds = if ($Spec.reportOnly -and $Spec.buildTree) { 600 } else { 2400 }
    $runUnder = "timeout $limitSeconds $shownCommand < /dev/null"
    $outputFile = "$RemoteScratch/check-$Name.out"
    if ($Spec.reportOnly) {
        # The reading is `unknown` when the checker printed no summary (a missing script, an early
        # refusal) -- never a zero this run did not measure. A row with no `findings` expression says
        # `unknown` outright rather than running an empty reduction over the output.
        $findings = [string]$Spec.findings
        if ([string]::IsNullOrWhiteSpace($findings)) {
            $body = 'echo "check=__NAME__ findings=unknown mode=report"'
        } else {
            $body = @'
n=$(sed -nE '__FINDINGS__' "$out" | head -n 1)
echo "check=__NAME__ findings=${n:-unknown} mode=report"
'@
            $body = $body.Replace('__FINDINGS__', $findings)
        }
        $body = $body.Replace('__NAME__', $Name)
    } else {
        $body = 'if [ $c -ne 0 ] && [ $checkfail -eq 0 ]; then checkfail=$c; fi'
    }
    $text = @'
echo '[camel-remote] --- check __NAME__: __CMD__ ---'
out='__OUT__'
__RUN__ > "$out" 2>&1
c=$?
cat "$out"
lines=$(wc -l < "$out" | tr -d ' ')
first=$(grep -n -m1 -E '__ERR__' "$out" | cut -d: -f1)
sel=$(mktemp)
{ if [ -n "$first" ]; then sed -n "${first}p" "$out"; fi; tail -n __TAIL__ "$out"; } > "$sel"
kept=$(mktemp)
awk '!seen[$0]++' "$sel" > "$kept"
keptlines=$(wc -l < "$kept" | tr -d ' ')
enc=$(head -c 12000 "$kept" | base64 -w0 2>/dev/null || head -c 12000 "$kept" | base64 | tr -d '\n')
if [ "$keptlines" -lt "$lines" ]; then trunc=1; else trunc=0; fi
# A checker that printed nothing says so, rather than leaving the row's excerpt empty: "we do not
# know" and "it said nothing" are two different facts and a reader must be able to tell them apart.
if [ -z "$(tr -d '[:space:]' < "$kept")" ]; then
    enc=$(printf '%s' '(the checker printed nothing)' | base64 -w0 2>/dev/null || printf '%s' '(the checker printed nothing)' | base64 | tr -d '\n')
fi
rm -f "$sel" "$kept"
# A leading newline: a checker whose last line had no newline would otherwise glue the reading to it.
printf '\n'
echo "check=__NAME__-tail exit=$c lines=$lines trunc=$trunc tail64=$enc"
__BODY__
rm -f "$out"
echo "[camel-remote] --- __NAME__: exit $c ---"
'@
    return "`n" + $text.
        Replace('__NAME__', $Name).
        Replace('__CMD__', $shownCommand).
        Replace('__RUN__', $runUnder).
        Replace('__OUT__', $outputFile).
        Replace('__ERR__', $CamelCheckErrorPattern).
        Replace('__TAIL__', [string]$TailLines).
        Replace('__BODY__', $body)
}

# The checks that read the build tree hold the run's build slot, so they run at the same time and the
# slot waits for the slowest of them instead of for their sum. Each writes its own output and its own
# deciding failure; the two are read back in the table's order, so the stage prints what it would have
# printed one check after another, and the first deciding failure is the same one.
function Get-CamelSlotCheckBlocks {
    param([object[]]$Blocks, [string]$RemoteScratch)
    if (@($Blocks).Count -eq 0) { return '' }
    $start = ''
    foreach ($entry in $Blocks) {
        $own = "$RemoteScratch/slot-check-$($entry.name)"
        $start += "`n(`ncheckfail=0`n$($entry.block)`necho `"`$checkfail`" > '$own.fail'`n) > '$own.log' 2>&1 &`nslot_check_pids=`"`$slot_check_pids `$!`"`n"
    }
    $names = (@($Blocks) | ForEach-Object { $_.name }) -join ' '
    $read = @'
wait $slot_check_pids || true
for slot_check in __NAMES__; do
    cat "__SCRATCH__/slot-check-$slot_check.log"
    slot_check_fail=$(cat "__SCRATCH__/slot-check-$slot_check.fail" 2>/dev/null || echo 1)
    if [ "$slot_check_fail" -ne 0 ] && [ $checkfail -eq 0 ]; then checkfail=$slot_check_fail; fi
done
'@
    return "`nslot_check_pids=''" + $start + $read.Replace('__NAMES__', $names).Replace('__SCRATCH__', $RemoteScratch)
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
        [string[]]$Skipped = @(),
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
    # The skipped cases by name: a red an earlier reading named is gone only if the case ran here.
    $skippedLines = @($Skipped | Where-Object { $_ })
    if ($skippedLines.Count -gt 0) { $skippedLines = @("skipped: " + ($skippedLines -join ', ')) }
    $windowLines = if ($Window) { @("the window this sweep ran in: $Window") } else { @() }
    $redLines = if ($reds.Count -gt 0) { @("red: " + ($reds -join ', ')) } else { @('red: none') }
    # The row is a summary of the reading and keeps no capture of its own, so every line it has is in
    # it: `lines` is what it writes and `truncated` says nothing was cut. What it leaves out is the
    # sweep's own output, which the console carried whole.
    $captured = if ($null -ne $Result) { @($Result.excerpt) } else { @() }
    $excerpt = @($readingLines) + $windowLines + $refusalLines + $incomparableLines + $skippedLines + $redLines + $captured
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

# One tail line, read: `check=<name>-tail exit=<n> lines=<n> trunc=<0|1> tail64=<base64>`. The reading
# is on one line so the excerpt cannot be lost or reordered by the stream it travels on, and the name in
# it is the row's own, so the caller files it under the name its header used. A line that is not one
# reads as `$null`: the same function is what both the run and its tests read with.
function Get-CamelCheckTailReading {
    param([string]$Line)
    if ($Line -notmatch '^check=([A-Za-z0-9._-]+)-tail exit=(\d+) lines=(\d+) trunc=([01]) tail64=(\S*)$') {
        return $null
    }
    $excerpt = @()
    if ($Matches[5]) {
        try {
            $text = [System.Text.Encoding]::UTF8.GetString([System.Convert]::FromBase64String($Matches[5]))
            $excerpt = @($text -split "`r?`n" | Where-Object { $_ -ne '' })
        } catch {
            $excerpt = @()
        }
    }
    return [pscustomobject]@{
        name      = $Matches[1]
        exit      = [int]$Matches[2]
        lines     = [int]$Matches[3]
        truncated = ($Matches[4] -eq '1')
        excerpt   = @($excerpt)
    }
}

# One checker's result as the run files it: the tail reading the block printed when there is one, and
# the console capture only as the fallback for a run whose tail line never arrived. `findings` is
# reduced out of the captured lines, because it is printed beside the tail by the block itself.
function Get-CamelCheckResult {
    param([string]$Name, [int]$Exit, [string[]]$Captured = @(), [int]$CapturedTotal = 0, $Tail = $null)
    $findings = $null
    $findingsWhy = ''
    foreach ($line in @($Captured)) {
        if ($line -match '^check=[^ ]+ findings=([0-9]+) ') { $findings = [int]$Matches[1] }
        elseif ($line -match '^check=[^ ]+ findings=unknown ') {
            $findingsWhy = 'the checker printed no summary its findings expression reads'
        }
    }
    return [pscustomobject]@{
        name      = $Name
        exit      = $Exit
        excerpt   = $(if ($null -ne $Tail) { @($Tail.excerpt) } else { @($Captured) })
        findings  = $findings
        findings_why = $findingsWhy
        lines     = $(if ($null -ne $Tail) { [int]$Tail.lines } else { $CapturedTotal })
        truncated = $(if ($null -ne $Tail) { [bool]$Tail.truncated } else { $CapturedTotal -gt @($Captured).Count })
    }
}

# One checker's row, built from the reading the host sent back: its exit code decides pass/fail and
# red/green, its row decides only when it is not report-only, and a report-only row carries the reason
# its own row gives. `excerpt`, `lines` and `truncated` come from the block's tail line, so the row
# carries what the checker printed whether it passed or failed.
function Get-CamelCheckEntry {
    param(
        [string]$Name,
        [int]$Exit,
        [string[]]$Excerpt = @(),
        [int]$Lines = 0,
        [bool]$Truncated = $false,
        $Findings = $null,
        [string]$FindingsWhy = '',
        $Spec = $null
    )
    $reportOnly = [bool]($null -ne $Spec -and $Spec.reportOnly)
    # A count that was not read says why: a row with no number and no reason would read like a zero
    # nobody measured, or a count nobody asked for.
    if ($null -ne $Findings) {
        $FindingsWhy = ''
    } elseif ([string]::IsNullOrWhiteSpace($FindingsWhy)) {
        $FindingsWhy = if ($reportOnly) { 'no findings line reached the run' } else { 'a deciding check prints no count line' }
    }
    return [pscustomobject]@{
        name      = $Name
        exit      = $Exit
        status    = $(if ($Exit -eq 0) { 'pass' } else { 'fail' })
        severity  = $(if ($Exit -eq 0) { 'green' } else { 'red' })
        plan      = 'check'
        decides   = -not $reportOnly
        reason    = $(if ($reportOnly) { [string]$Spec.reason } else { '' })
        excerpt   = @($Excerpt)
        findings  = $Findings
        findings_why = $FindingsWhy
        lines     = [int]$Lines
        truncated = [bool]$Truncated
    }
}

# The run's exit code, read with the check rows in hand. A red check that decides makes the run's code
# 6 -- the code that says "a reading came back, and it is red" -- and names itself in `Red`; a code the
# run already had (a plan's or a build's) is kept, because the run is already not green and the plan's
# own number is the more specific fact. A red row that does not decide (a report-only check) changes
# nothing: its reason is in the row, and `Red` stays empty so a caller can tell the two apart.
function Get-CamelCheckExitCode {
    param([int]$Code, [object[]]$Entries = @())
    $deciding = @(@($Entries) | Where-Object {
            [string]$_.plan -eq 'check' -and [string]$_.severity -eq 'red' -and [bool]$_.decides
        })
    if ($deciding.Count -eq 0) {
        return [pscustomobject]@{ Code = $Code; Red = @(); Why = '' }
    }
    $names = @($deciding | ForEach-Object { [string]$_.name })
    if ($Code -ne 0) {
        return [pscustomobject]@{
            Code = $Code
            Red  = $names
            Why  = ('a check decides this run and is red: ' + ($names -join ', ') + "; the run's own exit $Code is kept")
        }
    }
    return [pscustomobject]@{
        Code = 11
        Red  = $names
        Why  = 'a check decides this run and is red: ' + ($names -join ', ')
    }
}

# A run that read no plan has no summary of its own, and a reading that stays on the console is a
# reading half the readers cannot see. The file written here carries the keys a plan run's summary
# carries -- the same names in the same place -- with the plan's own measurements at zero and a record
# that says no plan was read, so a reader that compares two runs does not have to know which kind it
# is looking at, and the check rows go into `checks` where they always go.
function New-CamelCheckOnlySummary {
    param([string]$Path, [string]$RunName, [string]$ApprovedBy = '', [double]$Seconds = 0)
    $dir = Join-Path (Join-Path $Path 'test/results/fetched') $RunName
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $file = Join-Path $dir 'summary.json'
    $doc = [ordered]@{
        generated_at   = (Get-Date).ToString('MM/dd/yyyy HH:mm:ss')
        camel_exe      = ''
        build          = ''
        update_golden  = $false
        tier           = $null
        jobs           = 0
        approved_by    = $ApprovedBy
        capped         = $false
        capped_unrun   = @()
        wall_ms        = [int]($Seconds * 1000)
        build_seconds  = 0
        test_seconds   = 0
        total_seconds  = $Seconds
        test_root      = $null
        test_root_kept = $false
        summary        = [ordered]@{
            pass = 0; fail = 0; skip = 0; xfail = 0; timedOut = 0; crashed = 0; skippedByBuild = 0
            capped = 0; cappedRows = @(); capReached = $false; capLimitMs = 1800000
            rerun = 0; rerunPassed = 0; knownRows = @(); notcomparable = 0; notComparableRows = @()
        }
        slot_timing    = @()
        cpu_readings   = @()
        test_timings   = @()
        tree           = [ordered]@{
            judged = $false; failed = $false; beforeCount = 0; afterCount = 0
            appeared = @(); preexisting = @(); transient = @()
            failure = 'no plan ran in this run'; watched = 0
        }
        reading_record = [ordered]@{
            commit = ''; tree = ''; mode = 'check'; base = ''
            cases = 0; plans = @(); backends = @(); backendsWhy = ''; backendsRead = $false
            backendsCovered = 0; backEndsNotSelected = 0; backEndsNotSelectedNames = @()
            tier = $null; dirty = $false; patch = ''; total = 0; pass = 0; fail = 0; reds = @()
        }
        load           = @()
        checks         = @()
    }
    $doc | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $file -Encoding utf8
    return $file
}

# The checkers' and the gpu observation's readings, written into the run's own `summary.json`: one entry
# per name, with the status its exit code says, what it printed, and its reds in `reading_record.reds`
# beside the plan's. A console line is a view of this list, never a second count of its own.
#
# `Entries` are objects with `name`, `exit`, `status` (`pass`/`fail`), `severity` (`red`/`green`),
# `plan` (`check`/`gpu`), `decides` (false only for a checker row that reports and does not decide; the gpu
# row decides, because it is the run's reading of that layer), `reason` (the sentence a report-only row
# does not decide by), `excerpt` (the lines the tail line carried), `findings` (the count the check
# printed; `unread` with `findings_why` when none was read) and, for the gpu row, `reds`: the
# cases it is red for. The function returns one sentence: what it wrote, or why it wrote nothing.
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
        # `findings` is the count the check printed, as an integer; a count that was not read is the word
        # `unread` with the reason in `findings_why`, never null.
        $hasCount = ($entry.PSObject.Properties.Name -contains 'findings') -and $null -ne $entry.findings
        $why = if ($entry.PSObject.Properties.Name -contains 'findings_why') { [string]$entry.findings_why } else { '' }
        if (-not $hasCount -and [string]::IsNullOrWhiteSpace($why)) {
            $why = if ([string]$entry.plan -eq 'gpu') { 'the gpu row carries its counts in its excerpt' } else { 'no count came with this row' }
        }
        $rows += [pscustomobject]@{
            name     = [string]$entry.name
            status   = [string]$entry.status
            severity = [string]$entry.severity
            exit     = [int]$entry.exit
            plan     = [string]$entry.plan
            decides  = [bool]$entry.decides
            # A row that does not decide says why, beside the row: a green run whose reading came from
            # an exemption must not read like a green run whose reading was a pass.
            reason   = $(if ($entry.PSObject.Properties.Name -contains 'reason') { [string]$entry.reason } else { '' })
            excerpt  = @($entry.excerpt)
            findings = $(if ($hasCount) { [int]$entry.findings } else { 'unread' })
            findings_why = $(if ($hasCount) { '' } else { $why })
            lines    = [int]$entry.lines
            truncated = [bool]$entry.truncated
        }
    }
    $doc | Add-Member -NotePropertyName checks -NotePropertyValue $rows -Force
    # A run that judged no cases (`--update-golden`, `--compile-only`) has `reading_record: null`: there is no
    # list to put reds into, so the rows in `checks` carry them and the sentence says so.
    $hasRecord = $null -ne $doc.reading_record
    if ($hasRecord) {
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
    }
    $text = $doc | ConvertTo-Json -Depth 40
    [System.IO.File]::WriteAllText($SummaryPath, $text, (New-Object System.Text.UTF8Encoding($false)))
    $red = @($rows | Where-Object { $_.severity -eq 'red' }).Count
    $where = if ($hasRecord) { '' } else { ("; this run judged no cases (reading_record is null), so its {0} red(s) are in the checks list only" -f $red) }
    return ("wrote {0} check reading(s) ({1} red) into {2}{3}" -f $rows.Count, $red, $SummaryPath, $where)
}