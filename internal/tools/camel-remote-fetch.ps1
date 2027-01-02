# `-FetchFile <suffix> -FromThisRun`: the pieces of it that can be decided without a host.
#
# The trouble this answers: a run's log lives in a directory on the host
# (`test/results/log/<run>/fail/<case>.nvm/stdout.txt`, `summary.json`), the console keeps one
# truncated line of it, and the run's directory name used to be a clock the caller could not know.
# Taking "the newest directory" instead was wrong whenever another, shorter runner invocation
# appeared in the same host checkout after the real one: its nearly empty `summary.json` was fetched
# in place of the full one.
#
# So the tool gives every plan run it starts its own name, hands it to the runner as
# `CAMEL_TEST_RUN_NAME`, and `-FromThisRun` reads the suffix from exactly that run's directory. A
# directory that is not there is reported and nothing is fetched; no other run is ever read instead.
#
# Kept here rather than inside `camel-remote.ps1` so that the decisions -- what a run is called, what
# a suffix may name, where the file lands -- are pure and can be read and tested without a host (the
# same reason `camel-remote-args.ps1` is a file of its own).

# The words a refusal is written with, so that a caller who typed the flag wrong is answered by the
# flag's own name and by a shape they can copy.
$script:CamelFetchUsage =
    'camel-remote: -FetchFile -FromThisRun needs a suffix inside the run log directory ' +
    '(for example -FetchFile fail/transforms/x.nvm/stdout.txt -FromThisRun)'

# A run's name: a plain name, the same rule the runner applies to `CAMEL_TEST_RUN_NAME`
# (`test/tools/run-tests.mjs`). No path separator and no dot-only name, so it can only ever name a
# direct child of the log directory.
function Test-CamelRunName {
    [CmdletBinding()]
    param(
        [string]$Name
    )
    return ($Name -match '^[A-Za-z0-9][A-Za-z0-9._-]*$')
}

# One run's name, unique per invocation: the local clock, the local process id and a few random
# characters. The clock keeps the names in the order the runs were started, the pid and the random
# tail keep two invocations in the same second apart.
function New-CamelRunName {
    [CmdletBinding()]
    param()
    $alphabet = 'abcdefghijklmnopqrstuvwxyz0123456789'
    $tail = -join (1..4 | ForEach-Object { $alphabet[(Get-Random -Maximum $alphabet.Length)] })
    return ('{0}_{1}_{2}' -f (Get-Date -Format 'yyyyMMdd_HHmmss'), $PID, $tail)
}

# Whether a name is one New-CamelRunName could have made: date, time, pid and the four-character
# tail. The directories under test/results/fetched are told apart from stray files by this, so the
# format is written here once, next to the function that makes it. It is not Test-CamelRunName: that
# one only asks whether a name is safe to put in a path, and a run another tool named is still a run.
function Test-CamelMadeRunName {
    [CmdletBinding()]
    param(
        [string]$Name
    )
    return ($Name -cmatch '^\d{8}_\d{6}_\d+_[a-z0-9]{4}$')
}

# What a suffix may name: a file *inside* the run's log directory, written the way the runner writes
# it (`fail/<case>.<backend>/stdout.txt`). Not the live checkout, not anything above the run: a suffix
# that climbs (`../..`) or that names an absolute path (`/etc/...`) is refused here, by the flag's own
# name, because `-FromThisRun` is a way to read a log and not a way to fetch any file on the host.
#
# A backslash is refused rather than translated: the host splits on `/`, so a suffix written with
# backslashes would arrive as one long file name and fail there instead of here.
function Resolve-CamelFetchSuffix {
    [CmdletBinding()]
    param(
        [string]$Suffix
    )
    $text = if ($null -eq $Suffix) { '' } else { $Suffix.Trim() }
    if ($text -eq '') {
        throw $script:CamelFetchUsage
    }
    if ($text.Contains('\')) {
        throw "camel-remote: -FetchFile -FromThisRun takes '/' between the parts of the path, not '\' (got '$text')"
    }
    if ($text.StartsWith('/')) {
        throw "camel-remote: -FetchFile -FromThisRun names a file inside the run log directory, not an absolute path (got '$text')"
    }
    while ($text.StartsWith('./')) {
        $text = $text.Substring(2)
    }
    foreach ($part in $text.Split('/')) {
        if ($part -eq '' -or $part -eq '.' -or $part -eq '..') {
            throw "camel-remote: -FetchFile -FromThisRun refuses a path that is empty, names this directory or climbs out of the run (got '$Suffix')"
        }
    }
    return $text
}

# Where the file is read from and where it lands. The host path is the named run's own directory; the
# local path keeps the suffix as its tail, so a reader finds the file where the same words name it on
# the host -- the alternative (flattening it to a bare `stdout.txt`) would make two cases of one run
# overwrite each other.
function Get-CamelFetchPaths {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$LogRootOnHost,
        [Parameter(Mandatory = $true)][string]$Run,
        [Parameter(Mandatory = $true)][string]$Suffix,
        [Parameter(Mandatory = $true)][string]$LocalRoot
    )
    $root = $LogRootOnHost.TrimEnd('/')
    $hostPath = "$root/$Run/$Suffix"
    $localPath = Join-Path $LocalRoot ($Suffix -replace '/', '\')
    return [pscustomobject]@{
        HostPath  = $hostPath
        LocalPath = $localPath
    }
}

# The one command the host is asked about the run: it prints the run directory's absolute path (what
# `scp` needs, since it hands the path to the remote side unexpanded) when that directory exists, and
# nothing when it does not. It names exactly one directory and looks at no other.
function New-CamelRunDirCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$LogRootOnHost,
        [Parameter(Mandatory = $true)][string]$Run
    )
    if (-not (Test-CamelRunName -Name $Run)) {
        throw "camel-remote: '$Run' is not a plain run name"
    }
    $root = $LogRootOnHost.TrimEnd('/')
    return "if [ -d `"$root/$Run`" ]; then ( cd `"$root/$Run`" && pwd ); fi"
}

# Ask the host one question and take its standard output as the answer. What the ssh client says about
# the connection itself (a host-key notice, a key-exchange warning, a banner) goes to standard error and
# is not an answer: merged into the answer it either made the path read as not a path, or, under
# $ErrorActionPreference = 'Stop', turned the first such line into an exception that the caller took for
# "the host has no such directory".
function Invoke-CamelHostQuery {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$SshExe,
        [Parameter(Mandatory = $true)][string]$SshHost,
        [Parameter(Mandatory = $true)][string]$Command
    )
    # Windows PowerShell 5.1 raises a native command's standard error as an error record when the
    # preference is 'Stop', redirected or not; here it is only text to be dropped.
    $ErrorActionPreference = 'Continue'
    return ((& $SshExe -o ConnectTimeout=20 -o ServerAliveInterval=15 -o ServerAliveCountMax=4 $SshHost $Command 2>$null) | Out-String).Trim()
}

# `-FetchFile <path>` without `-FromThisRun`: did this run write the file?
#
# The tool pushes the local copy of that file to the host on purpose, so that a two-run comparison
# finds the previous reading there. A run that does not write the file (a tool that now reports under
# another name) then leaves the pushed copy in place, and fetching it back would hand last run's
# reading over as this run's. So the host takes the file's modification time (or its absence) once the
# checkout and the untracked files are in place and before the plan starts, and compares it when the
# fetch comes. Unchanged means the run did not write it: nothing is sent, and the line says so.
#
# Both halves are generated here from the one path, so they cannot disagree about what is compared.
# The stamp is the nanosecond mtime, so a rewrite within the same second is still seen.
function New-CamelFetchStampCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Rel
    )
    return 'camel_fetch_stamp=$(stat -c %y "$R/' + $Rel + '" 2>/dev/null || echo absent)'
}

# The file `-FetchFile <suffix> -FromThisRun` asked for, read out of the run's own kept directory
# (`~/<workroot>/.readings/<run id>/`) instead of out of the checkout's `test/results/log/<run id>`.
#
# The checkout is reused: the next run's `git clean` and a `-Clean` both remove what is under it, so
# a reading that only lives there lasts until somebody needs the disk. Every run copies what it wrote
# into a directory named by its own run id, beside the checkouts: `plan/` after the plan, `late/`
# before the scratch goes, and the run's stream beside them. Asking the host for the first of
# `plan/<suffix>`, `late/<suffix>`, `<suffix>` is asking *this run* -- the directory is named by the
# run id -- and that order says which stage's copy wins when two stages wrote the same file name.
#
# A run old enough and failed enough may have been packed whole into `<run>.tar.gz` beside the run
# directories (`readings_cap`): the directory is gone and its reading is the pack. The directory is
# still asked first (the ordinary reading and the legacy packs both live by "a directory wins"); only
# when it holds no such file is the pack asked, one file at a time with `tar -xzOf`, extracted into
# `<workroot>/.tmp/camel-reading-fetch/<run>/` and printed; the caller copies it and removes that
# directory. Nothing is written under `.readings` for this: an extraction is not a reading.
# A pack may have been moved to the mechanical cold store and now be a symlink beside the run
# directories: `[ -f "$pkg" ]` follows the link, so the pack is read through it. The extraction
# path must never be followed through a link, though: a `.tmp` or `.tmp/camel-reading-fetch` that is
# a symlink would put the extraction, and the caller's `rm -rf`, inside another directory. The
# pack branch therefore refuses when either is a link.
function New-CamelReadingFileCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$ReadingsRootOnHost,
        [Parameter(Mandatory = $true)][string]$Run,
        [Parameter(Mandatory = $true)][string]$Suffix
    )
    if (-not (Test-CamelRunName -Name $Run)) {
        throw "camel-remote: '$Run' is not a plain run name"
    }
    # The same rule the caller already applied, applied here too: the candidates below splice the
    # suffix into a shell word, so a suffix that climbs out of the run must not reach that splice
    # even when a second caller forgets to resolve it first.
    $Suffix = Resolve-CamelFetchSuffix -Suffix $Suffix
    $root = $ReadingsRootOnHost.TrimEnd('/')
    $candidates = '"plan/' + $Suffix + '" "late/' + $Suffix + '" "' + $Suffix + '"'
    $guard = 'w="$(dirname "' + $root + '")/.tmp"; if [ -L "$w" ] || [ -L "$w/camel-reading-fetch" ]; then echo "[camel-remote] fetch: the fetch scratch is a symlink; refusing to unpack through it" >&2; exit 3; fi; '
    return 'd="' + $root + '/' + $Run + '"; for p in ' + $candidates + '; do if [ -f "$d/$p" ]; then echo "$d/$p"; exit 0; fi; done; ' +
        'pkg="' + $root + '/' + $Run + '.tar.gz"; ' +
        'if [ -f "$pkg" ]; then ' + $guard + 't="$(dirname "' + $root + '")/.tmp/camel-reading-fetch/' + $Run + '"; ' +
        'for p in ' + $candidates + '; do ' +
        'if tar -tzvf "$pkg" -- "' + $Run + '/$p" 2>/dev/null | grep -q "^-"; then ' +
        'mkdir -p "$t/$(dirname "$p")" && tar -xzOf "$pkg" -- "' + $Run + '/$p" > "$t/$p" 2>/dev/null && { echo "$t/$p"; exit 0; }; ' +
        'fi; done; fi'
}

function New-CamelFetchStageCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Rel
    )
    $text = @'
camel_fetch_now=$(stat -c %y "$R/FETCHREL" 2>/dev/null || echo absent)
if [ "$camel_fetch_now" = "$camel_fetch_stamp" ] && [ "$camel_fetch_now" = absent ]; then
echo 'FETCH_MISSING=FETCHREL'
echo '[camel-remote] -FetchFile: the run did not write FETCHREL, and the host has none; nothing was fetched'
elif [ "$camel_fetch_now" = "$camel_fetch_stamp" ]; then
echo 'FETCH_UNCHANGED=FETCHREL'
echo '[camel-remote] -FetchFile: the run did not write FETCHREL; the file on the host is the copy this run pushed in; nothing was fetched'
elif [ -f "$R/FETCHREL" ]; then
echo '__CAMEL_REMOTE_FETCH_BEGIN__'
base64 "$R/FETCHREL"
echo '__CAMEL_REMOTE_FETCH_END__'
else
echo 'FETCH_MISSING=FETCHREL'
echo '[camel-remote] -FetchFile: the host has no FETCHREL (the run removed it); nothing was fetched'
fi
'@
    return $text.Replace('FETCHREL', $Rel)
}

# The reading's escape copy: the run directory a run wrote in a checkout's `test/results/log` is copied
# into `~/<workroot>/.readings/<run id>/late/` -- the same save point the run itself uses (`plan/` for
# what the plan wrote, `late/` for what every later stage wrote beside it).
#
# One function, two callers, because the checkout is not the reading's home:
#   * the run script calls it before it removes its scratch, so the stages that ran after the plan
#     are saved too (the gpu observation and the checkers write into the same run directory, and a
#     later stage can rewrite a name the plan used);
#   * `-Clean` calls it before it removes the checkout, so "clear this checkout" is not also "delete
#     the evidence": after a `-Clean` the run's `summary.json` is still under `.readings/<run id>/`,
#     and `-FetchFile ... -FromThisRun` reads it there (`New-CamelReadingFileCommand`).
#
# A reading carries one run's files, not the checkout's history. Two directories are copied: this run's
# own (by the run id the caller names) and a post-stage run's -- the gpu observation starts runner
# invocations of its own, each with a run id of its own -- which is recognised by a file written after
# the stamp this run touched before its plan. A directory's own modification time is not a signal: a
# checkout that has been cleaned and re-created gives every one of its run directories the "now" time,
# so a check on it copied the whole log (213 runs, 4.1 GB) into each run's reading, every run.
#
# `-EveryRun` is `-Clean`'s alone: the checkout is about to be removed, so every run directory it still
# holds is worth saving. A plain run cannot inherit that by leaving a parameter out: a call that names
# neither a run id and its stamp nor `-EveryRun` is refused here.
#
# `cp -a -n` never overwrites: the first copy of a name is the one that was read, and a later stage's
# copy of the same name goes beside it in `late/` only when it is a name `plan/` does not hold.
#
# A run kept as a pack (`<run>.tar.gz`, made by `readings_cap`) is already saved: the same name is
# never saved again as a directory, because the two would be two readings of one run and whoever
# reads one would not see the other. A checkout that still holds such a run (it may hold the run
# whole while the pack is the kept part of it) is refused: the save prints the run and the pack and
# exits 2, copying nothing of that run. The run script then stops before it writes where.txt and
# caps the archive, and `-Clean` stops before it removes the checkout -- so neither reports a save
# that did not happen nor removes the only full copy. Run names carry a timestamp and a pid and a
# random tail; this is a guard, not a routine outcome.
function New-CamelSaveReadingsCommand {
    [CmdletBinding()]
    param(
        # A shell expression for the checkout's run log directory. The template quotes it, so pass it
        # bare (`$R/test/results/log` in the run script, `$d/test/results/log` for `-Clean`) and not
        # wrapped in quotes of your own: a caller's quotes around a placeholder that the template also
        # quotes reach the shell as a literal `"$R/..."`, and `[ ... -nt '"$R/..."' ]` answers "true"
        # for a path that never exists, so the filter copies everything.
        [Parameter(Mandatory = $true)][string]$LogRoot,
        # The same kind of expression for the readings root (`$readings`, `$root/.readings`).
        [Parameter(Mandatory = $true)][string]$ReadingsRoot,
        # The run id whose reading this is; its directory is copied whatever its times are. Empty only
        # with `-EveryRun`.
        [string]$RunId = '',
        # The same kind of expression for the stamp this run touched before its plan started. A run
        # directory is this run's when it holds a file newer than the stamp; a directory an earlier run
        # left in the checkout holds older files only, so it is history and is not copied. Empty only
        # with `-EveryRun`.
        [string]$Newer = '',
        # The caller is removing the checkout (`-Clean`): save every run directory it still holds.
        [switch]$EveryRun
    )
    if ([string]::IsNullOrWhiteSpace($LogRoot) -or [string]::IsNullOrWhiteSpace($ReadingsRoot)) {
        throw 'camel-remote: the readings save point needs a log root and a readings root'
    }
    if ($EveryRun) {
        if (-not [string]::IsNullOrWhiteSpace($RunId) -or -not [string]::IsNullOrWhiteSpace($Newer)) {
            throw 'camel-remote: the readings save point takes -EveryRun, or a run id and its stamp, not both'
        }
    } elseif ([string]::IsNullOrWhiteSpace($RunId) -or [string]::IsNullOrWhiteSpace($Newer)) {
        throw 'camel-remote: the readings save point needs the run id and the stamp this run touched before its plan (or -EveryRun, which only a checkout that is being removed passes)'
    }

    # What each caller says before the loop: the run names the run and the stamp, and refuses to save
    # anything when the stamp is not there -- "I cannot tell this run's reading from the history" is
    # said out loud, not answered with a silent "copy it all".
    $head = if ($EveryRun) {
        @'
# Every run directory the checkout still holds is saved: the caller is removing the checkout, and
# anything left behind goes with it.
# A run the archive already holds as a pack is refused before anything is copied, so the caller
# stops with its checkout intact rather than removing the only full copy of a run it did not save.
for camel_packed in "READINGS"/*.tar.gz; do
    [ -f "$camel_packed" ] || continue
    camel_base=$(basename "$camel_packed" .tar.gz)
    case "$camel_base" in .*|*/*) continue ;; esac
    [ -d "LOGROOT/$camel_base" ] || continue
    echo "[camel-remote] readings: run $camel_base is already archived as $camel_packed; refusing to save the checkout as well (the pack is kept; nothing was copied)" >&2
    exit 2
done
'@
    } else {
        @'
# One reading is one run's: its own directory is copied, and a post-stage run's directory is copied too
# (it holds a file written after this run's stamp), while the history the checkout still holds is not.
camel_own="RUNID"
camel_stamp="NEWER"
if [ ! -f "$camel_stamp" ]; then
    echo "[camel-remote] readings: this run touched no stamp at $camel_stamp, so the save cannot tell this run's reading from the history the checkout still holds; nothing was copied" >&2
    exit 2
fi
if [ -f "READINGS/$camel_own.tar.gz" ]; then
    echo "[camel-remote] readings: run $camel_own is already archived as READINGS/$camel_own.tar.gz; refusing to save it as a directory as well (the pack is kept; nothing was copied)" >&2
    exit 2
fi
'@
    }
    # The guard decides one directory; the rest is one rule for both callers, so "where a reading
    # lives" has one answer.
    $guard = if ($EveryRun) {
        @'
        # -Clean: the checkout is going, so every run directory it still holds is saved.
        :
'@
    } else {
        @'
        # This run's own directory, or a post-stage run's: a file inside it written after the stamp.
        # The directory's own mtime is not consulted -- on a checkout that has been cleaned and
        # re-created it is "now" for every directory in the log.
        if [ "$camel_run" != "$camel_own" ] && [ -z "$(find "$camel_run_dir" -mindepth 1 -newer "$camel_stamp" -print -quit 2>/dev/null)" ]; then
            continue
        fi
'@
    }
    $text = @'
if [ -d "LOGROOT" ]; then
    for camel_run_dir in "LOGROOT"/*; do
        [ -d "$camel_run_dir" ] || continue
        camel_run=$(basename "$camel_run_dir")
        case "$camel_run" in .*|*/*) continue ;; esac
GUARD
        # A run already kept as a pack is never saved again as a directory: same name, two readings.
        if [ -f "READINGS/$camel_run.tar.gz" ]; then
            echo "[camel-remote] readings: run $camel_run is already archived as READINGS/$camel_run.tar.gz; refusing to save it as a directory as well (the pack is kept)" >&2
            exit 2
        fi
        mkdir -p "READINGS/$camel_run/late"
        cp -a -n "$camel_run_dir/." "READINGS/$camel_run/late/" 2>/dev/null || true
        echo "[camel-remote] readings: saved run $camel_run from the checkout; its plan and late stages stay readable"
    done
fi
'@
    # A here-string's content has no line ending of its own; the two halves are joined here.
    return (($head + "`n" + $text).Replace('LOGROOT', $LogRoot).Replace('READINGS', $ReadingsRoot).Replace('RUNID', $RunId).Replace('NEWER', $Newer).Replace('GUARD', $guard))
}

# The runs a promotion job record names: its layer run (`layer.run`, written by `promote.mjs` from
# the `[camel-remote] run name:` line the tool printed).
#
# A sweep of `test/results/fetched` may not delete the reading a job is about to read. Two sets are
# kept: every job that has not finished (its lock or its record says so -- the phase is not terminal),
# and the newest job, because the most recent promotion's record is the one a person or the next
# promotion reads. Everything else is a run nobody named any more.
#
# "Newest" is the job that *started* last: the record's own `startedAt`, or the job directory's name
# (`YYYYMMDD-HHMMSS-<tip>`), which is written from the same clock. A directory's modification time is
# not used for this: it moves when anything writes into the job's directory, so a `status` call or a
# cleanup touching an old job would promote it to "the most recent promotion".
function Get-CamelReferencedRuns {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$StateDir
    )
    $promotion = Join-Path $StateDir 'promotion'
    if (-not (Test-Path -LiteralPath $promotion)) { return @() }
    $jobs = @(Get-ChildItem -LiteralPath $promotion -Directory -ErrorAction SilentlyContinue)
    if ($jobs.Count -eq 0) { return @() }
    $terminal = @('done', 'failed', 'cancelled', 'dead')
    $rows = New-Object System.Collections.Generic.List[object]
    foreach ($job in $jobs) {
        $file = Join-Path $job.FullName 'job.json'
        if (-not (Test-Path -LiteralPath $file)) { continue }
        $doc = $null
        try {
            $doc = Get-Content -LiteralPath $file -Raw -ErrorAction Stop | ConvertFrom-Json -ErrorAction Stop
        } catch {
            continue
        }
        if ($null -eq $doc -or $null -eq $doc.layer -or -not $doc.layer.run) { continue }
        $run = [string]$doc.layer.run
        if (-not (Test-CamelRunName -Name $run)) { continue }
        $started = if ($doc.startedAt) { [string]$doc.startedAt } else { $job.Name }
        [void]$rows.Add([pscustomobject]@{
                Name    = $job.Name
                Run     = $run
                Phase   = [string]$doc.phase
                Started = $started
            })
    }
    if ($rows.Count -eq 0) { return @() }
    $newest = @($rows | Sort-Object -Property Started, Name -Descending) | Select-Object -First 1
    $referenced = New-Object System.Collections.Generic.List[string]
    foreach ($row in $rows) {
        $finished = $terminal -contains $row.Phase
        $latest = ($row.Name -eq $newest.Name)
        if ((-not $finished) -or $latest) {
            if (-not $referenced.Contains($row.Run)) { [void]$referenced.Add($row.Run) }
        }
    }
    return @($referenced)
}

# What a sweep of `test/results/fetched` keeps: this run, the runs a job names (in flight or the
# newest record), and the newest runs that this tool itself named.
#
# The newest-runs rule is the old one (a fetched directory is a copy for reading, not an archive);
# the two other sets are why it is not the whole rule. A run a job is about to read, or the run the
# most recent promotion record names, is kept whatever its age: deleting it turns "a run measured
# this" into "some run measured something".
function Get-CamelFetchedKeepList {
    [CmdletBinding()]
    param(
        # The directory names under the fetched root.
        [string[]]$Names = @(),
        # Runs named by a job record (`Get-CamelReferencedRuns`).
        [string[]]$Referenced = @(),
        # This invocation's own run.
        [string]$ThisRun = '',
        # How many of the newest made run names stay.
        [int]$Newest = 20
    )
    $keep = New-Object System.Collections.Generic.List[string]
    $add = {
        param($one)
        if ($one -and (Test-CamelRunName -Name $one) -and -not $keep.Contains($one)) { [void]$keep.Add($one) }
    }
    foreach ($one in @($Referenced)) { & $add $one }
    & $add $ThisRun
    foreach ($one in @(@($Names) | Where-Object { Test-CamelMadeRunName -Name $_ } | Sort-Object -Descending | Select-Object -First $Newest)) {
        & $add $one
    }
    return @($keep)
}

# The red cases of a run, by name, read out of the `summary.json` that came back. `test_timings` has
# one row per case with `red`, `status`, `red_reason` and `first_failure`; those rows are the list, so
# a count of reds and the names behind it are one reading. A row's reason is its first failure line
# (or its `red_reason` word when there is no line), cut to one line. Returns an empty array when the
# summary holds no red row, and `$null` when it cannot be read at all -- the caller says which.
function Get-CamelRedRows {
    [CmdletBinding()]
    param([string]$SummaryPath)
    if ([string]::IsNullOrWhiteSpace($SummaryPath) -or -not (Test-Path -LiteralPath $SummaryPath)) { return $null }
    try {
        $doc = Get-Content -LiteralPath $SummaryPath -Raw | ConvertFrom-Json
    } catch {
        return $null
    }
    if ($null -eq $doc -or -not ($doc.PSObject.Properties.Name -contains 'test_timings')) { return $null }
    $rows = @()
    foreach ($row in @($doc.test_timings)) {
        if ($null -eq $row -or $row.red -ne $true) { continue }
        $why = ''
        if ($row.PSObject.Properties.Name -contains 'first_failure' -and $null -ne $row.first_failure) { $why = [string]$row.first_failure }
        if ([string]::IsNullOrWhiteSpace($why) -and $row.PSObject.Properties.Name -contains 'red_reason' -and $null -ne $row.red_reason) { $why = [string]$row.red_reason }
        $why = ($why -replace '\s+', ' ').Trim()
        if ($why.Length -gt 240) { $why = $why.Substring(0, 237) + '...' }
        $rows += [pscustomobject]@{ plan = [string]$row.plan; test = [string]$row.test; status = [string]$row.status; reason = $why }
    }
    return , $rows
}

# One line per red case, every name listed whatever the count: `<plan> :: <test> [<status>] -- <reason>`.
function Format-CamelRedLines {
    [CmdletBinding()]
    param([object[]]$Rows)
    $lines = @()
    foreach ($row in @($Rows)) {
        $tail = if ($row.reason -ne '') { ' -- ' + $row.reason } else { '' }
        $lines += ('{0} :: {1} [{2}]{3}' -f $row.plan, $row.test, $row.status, $tail)
    }
    return , $lines
}

# The host side of "the red cases' text comes back": the plan's own copy of the run
# (`~/<workroot>/.readings/<run id>/plan/`) holds `<status>/<plan>/<test>/{stdout,stderr,output}.txt`
# and `meta.json` for every case that is not green (and `rerun/first|second/` for the reruns). The
# command copies exactly those files, with their directories, into `<run id>/failures/` beside it, and
# prints that directory when it holds a file; it prints nothing otherwise.
#
# A run packed into `<run>.tar.gz` (`readings_cap`) has no `<run>/plan/` left, and the same files live
# inside the pack. They are unpacked to `<workroot>/.tmp/camel-reading-fetch/<run>/plan/`, the same
# selection is made into `<workroot>/.tmp/camel-reading-fetch/<run>/failures/`, the unpacked plan is
# removed, and that `failures/` directory is printed; the caller copies it and removes the fetch
# directory. A directory reading is still asked first, and the old whole-run packs (which hold the
# whole `plan/`) are read the same way. Nothing is written under `.readings` for this.
# A pack moved to the cold store is a symlink beside the run directories and is read through it
# (`[ -f "$pkg" ]` follows). The scratch path is never followed through a link: when `.tmp` or
# `.tmp/camel-reading-fetch` is a symlink the pack branch refuses, so the `rm -rf` below cannot take
# anything but the extraction this command created.
function New-CamelRedBodiesCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$ReadingsRootOnHost,
        [Parameter(Mandatory = $true)][string]$Run
    )
    if (-not (Test-CamelRunName -Name $Run)) {
        throw "camel-remote: '$Run' is not a plain run name"
    }
    $root = $ReadingsRootOnHost.TrimEnd('/')
    $notRed = '^\./(rerun/(first|second)/)?(pass|skip|xfail|capped|notcomparable)/'
    $gather = '(cd "$d" && find . -type f \( -name stdout.txt -o -name stderr.txt -o -name output.txt -o -name meta.json -o -name "verify_*.txt" \) ' +
        "| grep -Ev '" + $notRed + "' | xargs -r -d '\n' cp --parents -t `"`$o`")"
    $guard = 'w="$(dirname "' + $root + '")/.tmp"; if [ -L "$w" ] || [ -L "$w/camel-reading-fetch" ]; then echo "[camel-remote] fetch: the fetch scratch is a symlink; refusing to unpack through it" >&2; exit 3; fi; '
    return 'd="' + $root + '/' + $Run + '/plan"; o="' + $root + '/' + $Run + '/failures"; ' +
        'if [ -d "$d" ]; then rm -rf "$o"; mkdir -p "$o"; ' + $gather + '; ' +
        'if [ -n "$(find "$o" -type f 2>/dev/null | head -n 1)" ]; then echo "$o"; fi; ' +
        'elif [ -f "' + $root + '/' + $Run + '.tar.gz" ]; then ' + $guard + 't="$(dirname "' + $root + '")/.tmp/camel-reading-fetch/' + $Run + '"; rm -rf "$t"; mkdir -p "$t"; ' +
        'if tar -xzf "' + $root + '/' + $Run + '.tar.gz" -C "$t" -- "' + $Run + '/plan" 2>/dev/null; then ' +
        'd="$t/' + $Run + '/plan"; o="$t/failures"; mkdir -p "$o"; ' + $gather + '; ' +
        'if [ -n "$(find "$o" -type f 2>/dev/null | head -n 1)" ]; then rm -rf "$t/' + $Run + '"; echo "$o"; else rm -rf "$t"; fi; ' +
        'else rm -rf "$t"; fi; fi'
}

# The caller's cleanup after it copied what New-CamelReadingFileCommand or New-CamelRedBodiesCommand
# unpacked: remove `<workroot>/.tmp/camel-reading-fetch/<run>`, and nothing at all when either
# parent is a symlink. A plain `rm -rf` on that path would otherwise follow the link and delete what
# is on the other side. The command prints nothing and always succeeds with status 0: a skipped
# cleanup leaves at most our own scratch, never a deleted target.
function New-CamelFetchScratchRemoveCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$WorkRootOnHost,
        [Parameter(Mandatory = $true)][string]$Run
    )
    if (-not (Test-CamelRunName -Name $Run)) {
        throw "camel-remote: '$Run' is not a plain run name"
    }
    $work = $WorkRootOnHost.TrimEnd('/')
    return 'w="' + $work + '/.tmp"; if [ -L "$w" ] || [ -L "$w/camel-reading-fetch" ]; then echo "[camel-remote] fetch: the fetch scratch is a symlink; nothing removed through it" >&2; exit 0; fi; ' +
        't="$w/camel-reading-fetch/' + $Run + '"; if [ -L "$t" ]; then echo "[camel-remote] fetch: ' + $Run + ' in the fetch scratch is a symlink; left alone" >&2; exit 0; fi; rm -rf -- "$t"'
}
