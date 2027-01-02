# The lists `camel-remote.ps1` takes on its command line, and what a badly-given one means.
#
# Every list on that command line (`-Plan`, `-AstOnly`, `-AstDrop`) can arrive through
# `pwsh -File <script> ...`, where the caller's shell has already decided how the words split. Three
# forms look the same to the person typing them and are three different things to the script:
#
#   -AstOnly a,b                 one word "a,b"          -> two globs, after the split below
#   -AstOnly 'a','b'             still one word "a,b"    -> the same two globs
#   -AstOnly a -AstOnly b        rejected by PowerShell  -> "parameter 'AstOnly' is specified more
#                                                          than once"
#
# The second line is the one that cost a lane a recording: `-AstOnly 'a','b'` was documented as the
# array form, arrived as the single glob `a,b`, selected none of the record's files, and a narrowing
# that selects nothing is the bulk re-record this tool's whole `-AstOnly` exists to avoid. The third
# line cannot be fixed inside the script -- the engine binds the parameters before the body runs --
# so a caller that repeats the parameter still gets the engine's own refusal, and the documentation
# says so instead of promising a form that cannot work.
#
# `Split-CamelArgList` therefore splits on commas exactly as `-Plan` already did, and the two
# functions below turn a list into the argument text the host receives. They are here, in their own
# file, because `internal/tools/camel-remote-args.test.ps1` checks them without a host: the binding
# rule is the thing that was wrong, so it is the thing that can be measured without one.

# Every element split on commas, trimmed, empties dropped. `$null` and `$empty` both give an empty
# array, so a caller cannot tell "given nothing" from "given nothing that names anything" -- which is
# what the caller's own bound-parameter test is for.
#
# `pwsh -File script.ps1 -Plan 'a','b'` hands the script one string, quotes included: the shell that
# would have removed them is not there, so the value arrives as `a','b` and splitting on the comma
# leaves one quote on each element -- `a'` and `'b`, neither a matched pair. Every element then names
# nothing, and the run refuses both: a caller who listed two real directories is told both are
# missing. A path or a glob does not begin or end with a quote, so the quote characters are not part
# of what an element names and are trimmed from its ends here, which is the last place that still
# knows these came from one command-line word.
function Split-CamelArgList {
    param([string[]]$Values = @())
    $quoteChars = [char[]]@("'", '"')
    @($Values |
        ForEach-Object { $_ -split ',' } |
        ForEach-Object { $_.Trim().Trim($quoteChars).Trim() } |
        Where-Object { $_ })
}

# `--only '<glob>'` per element, for `check.py snapshot --update`. The globs are single-quoted because
# the whole text travels into a shell script; `Get-CamelGlobProblems` refuses a glob that would leave
# that quoting.
function Get-AstOnlyArgs {
    param([string[]]$AstOnly = @())
    (@($AstOnly | ForEach-Object { " --only '$_'" }) -join '')
}

# `--entry '<word>'` per element: the words select the entries the run starts. Under `--update-golden`
# an entry that is not started keeps its golden; in a checking run only the named entries are read.
# Empty when no word was given, which is the whole-plan meaning of both.
function Get-EntryArgs {
    param([string[]]$Entry = @())
    (@($Entry | ForEach-Object { " --entry '$_'" }) -join '')
}

# Whether `-Entry` can narrow this run, as the one sentence that says why not, or nothing when it can.
# It narrows a run of named plans: a `-UpdateGolden` recording, or a checking read -- the way a red
# case is read by name on another tree to tell an old red from a new one, without reading the whole
# plan. A `-Changed` reading is what a change touches and is never narrowed, and with no `-Plan`
# there are no plans for the words to name entries of.
function Get-CamelEntryRefusal {
    param([string[]]$Entry = @(), [string[]]$Plan = @(), [bool]$Changed = $false)
    if (@($Entry | Where-Object { $_ }).Count -eq 0) { return '' }
    if ($Changed) {
        return '-Entry narrows a run of named plans; a -Changed reading is not narrowed.'
    }
    if (@($Plan | Where-Object { $_ }).Count -eq 0) {
        return '-Entry names entries of the plans -Plan names; name those plans with -Plan.'
    }
    return ''
}

# The runner line of a `-UpdateGolden` run, as the host shell receives it. `$PlanArgs`, `$TierArg` and
# `$ListKnownArg` are the already-quoted words of the caller's own selection; `--jobs` is the host
# script's `$CAMEL_JOBS` and never the caller's width, so the line reads the budget the host set.
function Get-UpdateGoldenCommand {
    param([string]$PlanArgs, [string[]]$Entry = @(), [string]$TierArg = '', [string]$ListKnownArg = '')
    "cd `$R/ && node test/tools/run-tests.mjs --update-golden $PlanArgs$(Get-EntryArgs -Entry $Entry) --jobs `$CAMEL_JOBS$TierArg$ListKnownArg"
}
# The same for `--drop`, the rows a recording is allowed to lose.
function Get-AstDropArgs {
    param([string[]]$AstDrop = @())
    (@($AstDrop | ForEach-Object { " --drop '$_'" }) -join '')
}

# Every `.cml` the tree holds, relative to `$Root`, `/`-separated, so a glob can be matched against
# the names the record spells. Cached per root: a run asks once, and the walk is 4000-odd files.
$script:CamelCmlCache = @{}
function Get-CamelCmlPaths {
    param([string]$Root)
    if ($script:CamelCmlCache.ContainsKey($Root)) { return $script:CamelCmlCache[$Root] }
    $paths = @(Get-ChildItem -LiteralPath $Root -Recurse -File -Filter '*.cml' -ErrorAction SilentlyContinue |
        ForEach-Object { $_.FullName.Substring($Root.Length).TrimStart('\', '/') -replace '\\', '/' })
    $script:CamelCmlCache[$Root] = $paths
    return $paths
}

# `fnmatch.fnmatchcase`, which is what `check.py` matches against: `*` crosses `/`, `?` is one
# character, and a character class is not modelled here (a glob that contains `[` is left to the host
# rather than refused on a reading this function cannot make).
function Get-CamelGlobRegex {
    param([string]$Glob)
    $pattern = [System.Text.StringBuilder]::new()
    [void]$pattern.Append('^')
    foreach ($ch in $Glob.ToCharArray()) {
        if ($ch -eq '*') {
            [void]$pattern.Append('.*')
        } elseif ($ch -eq '?') {
            [void]$pattern.Append('.')
        } else {
            [void]$pattern.Append([regex]::Escape([string]$ch))
        }
    }
    [void]$pattern.Append('$')
    return $pattern.ToString()
}

# Why this list may not be handed to the recording stage, as one line per problem. Empty means it may.
#
# Three refusals, each naming the flag rather than the stage it would reach:
#   * the flag was given and, after the split, names nothing -- the empty array a shell can produce;
#   * a glob names no `.cml` in this tree -- `check.py` would answer "selected none" on the host, and a
#     narrowing that selects nothing is a bulk re-record (that is the whole reason `-AstOnly` exists);
#   * a glob carries a `'`, which would end the single-quoted word it is pasted into.
function Get-CamelGlobProblems {
    param(
        [string[]]$Globs = @(),
        [string]$Flag,
        [string]$Root,
        # The caller saw the parameter on its command line, whatever it ended up holding.
        [switch]$Named
    )
    $problems = @()
    if ($Globs.Count -eq 0) {
        if ($Named) {
            $problems += "$Flag was given no glob. Through ``pwsh -File`` a list is one word: write '$Flag a,b', or give the array in a PowerShell session ('$Flag a','b')."
        }
        return $problems
    }
    $cml = Get-CamelCmlPaths -Root $Root
    foreach ($glob in $Globs) {
        if ($glob.Contains("'")) {
            $problems += "$Flag '$glob' contains a quote, which would end the shell word it is passed in."
            continue
        }
        if ($glob.Contains('[')) { continue }
        $regex = Get-CamelGlobRegex -Glob $glob
        $hit = @($cml | Where-Object { [regex]::IsMatch($_, $regex) })
        if ($hit.Count -eq 0) {
            $problems += "$Flag '$glob' names none of this tree's $($cml.Count) .cml file(s); a recording narrowed to nothing rewrites the whole record, so it is refused here instead."
        }
    }
    return $problems
}

# The environment variables a run may hand to the test on the host (`-Env NAME=VALUE`). The lists are
# here and only here: Camel's own settings are not environment variables, and this channel exists for the
# forensic tools under test/tools (the allocation shim's CAMEL_ALLOCSHIM_*), for the C library's heap
# checks (`MALLOC_CHECK_` stops at the first corruption it finds and names it, `MALLOC_PERTURB_` fills
# freed memory so a read after free shows), and for the test runner's own timeout scale, so it must not
# become a way to change how the runtime behaves. A name on neither list is refused.
#
# The two lists differ in what they match: a prefix admits every name under it (`CAMEL_ALLOCSHIM_SITES`),
# an exact name admits that name and nothing else -- `CAMEL_TEST_TIMEOUT_SCALE_X` is a different variable
# and stays out, which is why the second list is not folded into the first.
$script:CamelHostEnvPrefixes = @('CAMEL_ALLOCSHIM_')
$script:CamelHostEnvExact = @('CAMEL_TEST_TIMEOUT_SCALE', 'MALLOC_CHECK_', 'MALLOC_PERTURB_')
# The two names that configure the instrument rather than the runtime: `TSAN_OPTIONS` and `ASAN_OPTIONS`
# are read by the sanitizer's own runtime, so they are accepted only for a run that built one
# (`-Sanitize thread|address`). Without a `-Sanitize` there is no instrumented install for them to
# reach, and a name that silently did nothing is the failure this channel exists to prevent -- so they
# stay refused there, exactly as every unlisted name was before the switch existed.
$script:CamelHostEnvSanitizer = @('TSAN_OPTIONS', 'ASAN_OPTIONS')

# `-Env` words as the host shell receives them: `NAME='value' ` for each, one trailing space each, in
# the order given. A word is `NAME=VALUE`; `pwsh -File` joins `-Env A=1,B=2` into one word, so a
# comma starts a new assignment only where a `NAME=` follows, which leaves a value such as
# `a.cpp:12,b.cpp:3` whole. The value travels inside single quotes, so one holding a single quote or a
# line break is refused rather than rewritten. Returns `@{ Text = ...; Problem = ... }`; a problem
# means nothing is to be sent.
#
# `-Sanitizer` admits the two names above and nothing else extra: it is set from `-Sanitize`, so the
# list a run is held to follows from the build it asked for rather than from a second switch.
function Get-CamelEnvAssignments {
    param([string[]]$Values = @(), [switch]$Sanitizer)
    $text = ''
    foreach ($word in @($Values | ForEach-Object { $_ -split ',(?=[A-Za-z_][A-Za-z0-9_]*=)' } | Where-Object { $_ })) {
        if ($word -notmatch '^([A-Za-z_][A-Za-z0-9_]*)=(.*)$') {
            return @{ Text = ''; Problem = "-Env takes NAME=VALUE words, got '$word'" }
        }
        $name = $Matches[1]
        $value = $Matches[2]
        $allowed = @($script:CamelHostEnvPrefixes | Where-Object { $name.StartsWith($_) })
        $sanitizerOnly = $Sanitizer -and ($script:CamelHostEnvSanitizer -contains $name)
        if ($allowed.Count -eq 0 -and $script:CamelHostEnvExact -notcontains $name -and -not $sanitizerOnly) {
            $sanitizerNote = if ($Sanitizer) { ", and $($script:CamelHostEnvSanitizer -join ' and ') for the instrument this run built" } else { '' }
            return @{ Text = ''; Problem = "-Env $name is not allowed: this channel takes the exact name $($script:CamelHostEnvExact -join ', ')$sanitizerNote, and names starting with $($script:CamelHostEnvPrefixes -join ', ') reach the host, because Camel's own settings are not environment variables and this channel is for the test tools" }
        }
        if ($value -match "['`r`n]") {
            return @{ Text = ''; Problem = "-Env $name has a value with a single quote or a line break, which cannot travel to the host unchanged" }
        }
        $text += "$name='$value' "
    }
    return @{ Text = $text; Problem = '' }
}

# The base a `-Changed` run (and the change-scoped checks of a plan run) measure against.
#
# Not given: the one the runner uses, asked of `scripts/lib/changed-base.mjs` in the checkout (the merge
# base of HEAD and the integration line, `origin/develop` when that cannot be read). The rule lives
# there only, so the runner, `check-ast-hashes` and this script cannot drift apart. A checkout it cannot
# answer for has no base, and the caller leaves it out: the readers that take one (`check-ast-hashes`) then read the whole record, as they do on their own.
# Given and not resolving: refused, by name -- an explicit base that is wrong is the caller's mistake and
# must not turn into a different question.
# Returns `@{ Ref = <ref or sha or ''>; Problem = '' }`.
function Get-CamelChangedBase {
    param([string]$Path, [bool]$Explicit, [string]$Value = '', [string]$Tool = '')
    if ($Explicit) {
        git -C $Path rev-parse --verify --quiet "$Value^{commit}" 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) { return @{ Ref = ''; Problem = "-ChangedBase $Value does not resolve to a commit here" } }
        return @{ Ref = $Value; Problem = '' }
    }
    if ($Tool -and (Test-Path -LiteralPath $Tool)) {
        # The resolver refuses (exit 2) a CAMEL_TEST_BASE that names nothing here: that is said, not skipped.
        $errFile = [System.IO.Path]::GetTempFileName()
        Push-Location $Path
        $savedPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue' # a native tool's stderr is not an error record here
        try { $said = @(& node $Tool 2> $errFile); $exit = $LASTEXITCODE } finally { $ErrorActionPreference = $savedPreference; Pop-Location }
        $refusal = (@(Get-Content -LiteralPath $errFile -ErrorAction SilentlyContinue) -join ' ').Trim()
        Remove-Item -LiteralPath $errFile -Force -ErrorAction SilentlyContinue
        if ($exit -eq 2) { return @{ Ref = ''; Problem = $refusal } }
        $asked = $said | Select-Object -First 1
        if ($asked -and "$asked".Trim() -match '^[0-9a-f]{40}$') { return @{ Ref = "$asked".Trim(); Problem = '' } }
    }
    return @{ Ref = ''; Problem = '' }
}

# A run that ends with nothing built has no reading to show, and `state=read` in its summary said
# otherwise: `read` is the state of a run that got its readings, and a run whose plan never started
# because nothing was built must not borrow the word. The three ways "nothing was built" differ in what
# a caller does next, so the state names which one it was:
#
#   build-failed        the build ran and failed -- the exit code is the build's, the plan never ran;
#   build-cancelled     a build was running or waiting and the run was ended before it finished;
#   build-not-requested -NoBuild asked for no build, and there was no earlier build of this tree to read;
#   build-not-made      nothing built by this run, and none of the above said why.
#
# The first case is not a way of having built nothing: it is a run that never started, because another
# run held the resource it needed. It is decided here, first, and it carries its own `Phase` -- the two
# words a run publishes (`state` and `phase`) are decided in this one function, so no earlier stage may
# write either. The parse that sees the refusal records the fact (`$run.checkoutHeld`) and writes
# neither: two writers is how "the checkout was held" came out as `state=build-not-made phase=fail` six
# times in one night, and how a held checkout read as a failed build on the panel.
#
# Answers `@{ State; Phase; Sentence }`: the state goes where `state=read` used to, `Phase` is the word
# the record publishes (`$null` where the run's own ending decides it), and the sentence says the same
# thing in words, because a state word alone is what misled two lanes in one night.
function Get-CamelNotBuiltState {
    param(
        [switch]$BuildFailed,
        [int]$BuildExit = -1,
        [switch]$Cancelled,
        [switch]$CancelledByRequest,
        [switch]$NotRequested,
        [string]$CheckoutHeld = ''
    )
    if ($CancelledByRequest) {
        # The run answered a stop request that a `-Cancel` wrote for it. This is not a failed run and
        # not a reading: it is the run's own answer to the request, and `cancelled` is its own word --
        # `build-cancelled` is the other case, a run that ended without finishing a build while nobody
        # asked it to. The two are kept apart because a reader of the panel decides with the word
        # whether somebody asked (and may re-run) or something went wrong on its own.
        return @{
            State    = 'cancelled'
            Phase    = 'cancelled'
            Sentence = 'state=cancelled: this run was asked to stop (-Cancel wrote the request naming it) and it stopped itself before it finished, so nothing here is a reading'
        }
    }
    if ($CheckoutHeld) {
        # The run did not start: the host refused it because another run holds the resource, and this
        # run either did not ask to wait for it or waited out its deadline. `noslot` is the reading of
        # "nothing was measured" -- not a red and not a green -- and it is the one case whose phase is
        # not derived from the exit code.
        return @{
            State    = 'noslot'
            Phase    = 'noslot'
            Sentence = "state=noslot: the host did not start this run -- it could not take the $CheckoutHeld, which another run holds, so nothing was built and nothing here is a reading"
        }
    }
    if ($BuildFailed) {
        # A build ended for not finishing steps is not the same event as one that ran and failed: it ran
        # out of progress, not out of work. Saying "exit 124" left the reader to look up which of the two
        # it was, so the timeout says so itself, and the build's own lines carry how long it ran and
        # where it last moved.
        if ($BuildExit -eq 124) {
            return @{ State = 'build-failed'; Phase = $null; Sentence = 'state=build-failed: the build timed out (it stopped finishing steps and was ended, exit 124), so no plan ran and nothing here is a reading' }
        }
        $why = if ($BuildExit -ge 0) { "exit $BuildExit" } else { 'no exit code read' }
        return @{ State = 'build-failed'; Phase = $null; Sentence = "state=build-failed: the build ran and failed ($why), so no plan ran and nothing here is a reading" }
    }
    if ($Cancelled) {
        return @{ State = 'build-cancelled'; Phase = $null; Sentence = 'state=build-cancelled: a build was running or waiting and this run ended before it finished, so no plan ran and nothing here is a reading' }
    }
    if ($NotRequested) {
        return @{ State = 'build-not-requested'; Phase = $null; Sentence = 'state=build-not-requested: -NoBuild asked for no build and this tree has no build to read, so no plan ran and nothing here is a reading' }
    }
    return @{ State = 'build-not-made'; Phase = $null; Sentence = 'state=build-not-made: this run built nothing, so no plan ran and nothing here is a reading' }
}
# The switches a reading stands on, as the one line its header carries.
#
# The header names the build configuration, and that line is the only thing a record keeps of how the
# tree was built: two runs of one command line that differ in `-Build` are two readings of two
# different builds, and a header that does not say which switches produced it leaves the reader to
# compare a reading with another one by guesswork.
#
# The words arrive as `Name=Value` pairs in the order the caller wants them shown; `Name=` (an empty
# value) renders as the bare switch `-Name`, which says the switch was named and takes no value. A
# word without `=` names nothing and is skipped: a caller that builds the list conditionally leaves a
# hole where a parameter was not answered, and a hole is neither a switch nor a value.
function Get-CamelSwitchSetLine {
    param([string[]]$Switches = @())
    $words = @()
    foreach ($word in @($Switches | Where-Object { $_ })) {
        $split = $word.IndexOf('=')
        if ($split -lt 1) { continue }
        $name = $word.Substring(0, $split).Trim()
        if ($name -eq '') { continue }
        $value = $word.Substring($split + 1).Trim()
        if ($value -eq '') { $words += "-$name"; continue }
        $words += "-$name $value"
    }
    (@($words) -join ' ')
}

# Whether a reading may be taken on the install it found: '' when the header's build and the install's
# own stamp name the same configuration, and the sentence that refuses the reading when they do not.
#
# Two lines are compared, and both are lines a record keeps: the header's
# `[camel-remote] build configuration: Release (-Build release)`, printed before anything runs, and
# `out/<tag>/build-info.json`'s `config`, which is what the install *is* (`scripts/build-info.js`
# writes it). A run that reuses an install (`-NoBuild`) reads whichever build that directory holds: a
# directory holding the other configuration answers another question, so the plan would run the other
# binary while the header claimed this one, and every count in the reading would belong to the build
# nobody asked about. That refusal is the fallback; the root is the layer template, which inherits the
# switches it does not write (`scripts/promote.mjs`).
function Get-CamelBinaryBuildRefusal {
    param(
        [string]$Claimed = '',
        [string]$Installed = '',
        [string]$Tag = 'latest',
        [string]$HeaderLine = ''
    )
    if ("$Claimed".Trim() -eq '' -or "$Installed".Trim() -eq '') { return '' }
    if ("$Claimed".Trim() -eq "$Installed".Trim()) { return '' }
    $line = if ("$HeaderLine".Trim() -ne '') { "$HeaderLine".Trim() } else { "[camel-remote] build configuration: $Claimed" }
    return ("binaryBuild refused: the reading's header line `"{0}`" and out/{1}/build-info.json's `"config={2}`" name two different builds. The plan would run the install that is there, so every count below would answer the {2} build and not the {3} one the reading claims. Drop -NoBuild (it builds this tree with the configuration the run is about), or say the build the install actually is." -f `
        $line, $Tag, $Installed, $Claimed)
}

# The width the build runs at: `-BuildJobs` when it names one (never below four -- the tool refuses
# that before anything is transferred), and ten otherwise. The plan's width is not an argument, and
# that is the point: a build capped by the `-Jobs` of the run it belongs to compiled one file at a
# time -- a bisect step reads a few cases at `-Jobs 1` and had every core free, and still built at 1.
function Get-CamelBuildJobs {
    param([int]$BuildJobs = 0)
    if ($BuildJobs -gt 0) { return $BuildJobs }
    return 10
}

# The build slot a worktree's most recent run took, read from the run registry (one JSON line per
# snapshot; a row's `slots` is `<build>/<test>` once the host has said which slots the run holds, and
# is absent before that). `$null` when the registry is missing or no run of that worktree recorded a
# build slot; the caller then removes no build directory rather than guessing one.
function Get-CamelLastBuildSlot {
    param(
        [Parameter(Mandatory = $true)][string]$RegistryPath,
        [Parameter(Mandatory = $true)][string]$Worktree
    )
    if (-not (Test-Path -LiteralPath $RegistryPath)) { return $null }
    $lines = @(Get-Content -LiteralPath $RegistryPath)
    for ($i = $lines.Count - 1; $i -ge 0; $i--) {
        if ([string]::IsNullOrWhiteSpace($lines[$i])) { continue }
        try { $row = $lines[$i] | ConvertFrom-Json } catch { continue }
        if ($row.worktree -ne $Worktree) { continue }
        if ("$($row.slots)" -match '^(\d+)/') { return [int]$Matches[1] }
    }
    return $null
}

# The host cold-move entry, as one decision: which of its three switches was asked, what the host
# script is to be told, and the one sentence that refuses a combination. The entry is narrower than
# a run, so it is decided here, without a host, and tested by `camel-remote-args.test.ps1`.
#
#   -HostCleanupCandidates <host file>  scan for the cold-rule candidates and write the explicit list;
#                                       nothing is moved
#   -HostCleanupList <host file>        judge and list one written list; nothing is moved (default)
#   -HostCleanupList <host file> -HostCleanupMove
#                                       move exactly what that list names into the machine-local
#                                       cold target (coldMoveTarget in the local settings file)
#
# A list without -HostCleanupMove lists even when the target is set; a move without a target in the
# settings is refused (the target is a machine-local value and is never read from the repository).
# Kind is '' when none of the switches was given, so the caller can tell "this is not the entry" from
# a refusal. An absolute path is required because the value names a host path, not a workstation one.
function Get-CamelHostCleanupPlan {
    param(
        [string]$List = '',
        [bool]$Move = $false,
        [string]$Candidates = '',
        [string]$ColdMoveTarget = ''
    )
    $plan = [pscustomobject]@{ Kind = ''; List = $List; Candidates = $Candidates; Target = ''; Problem = '' }
    if ($Move -and $List -eq '') {
        $plan.Problem = '-HostCleanupMove moves the paths in -HostCleanupList, and no -HostCleanupList was given. Give the one written list to move, or use -HostCleanupCandidates to scan and write one.'
        return $plan
    }
    if ($List -ne '' -and $Candidates -ne '') {
        $plan.Problem = '-HostCleanupList and -HostCleanupCandidates are two different host cleanups and cannot be given together: list the one written list, or scan for candidates to write one.'
        return $plan
    }
    if ($List -eq '' -and $Candidates -eq '') { return $plan }
    $name = if ($Candidates -ne '') { '-HostCleanupCandidates' } else { '-HostCleanupList' }
    $value = if ($Candidates -ne '') { $Candidates } else { $List }
    if ($value -notmatch '^/') {
        $plan.Problem = "$name needs an absolute path on the host (it starts with '/'), not '$value'."
        return $plan
    }
    if ($value -match "['`r`n]") {
        $plan.Problem = "$name cannot pass '$value' to the host script: the path contains a quote or a line break."
        return $plan
    }
    if ($Candidates -ne '') {
        $plan.Kind = 'candidates'
        return $plan
    }
    $target = "$ColdMoveTarget".Trim()
    if ($target -ne '') {
        if ($target -notmatch '^/') {
            $plan.Problem = "coldMoveTarget must be an absolute path on the host (it starts with '/')."
            return $plan
        }
        if ($target -match "['`r`n]") {
            $plan.Problem = 'coldMoveTarget cannot be passed to the host script: it contains a quote or a line break.'
            return $plan
        }
    }
    if ($Move) {
        if ($target -eq '') {
            $plan.Problem = '-HostCleanupMove needs the cold target: set coldMoveTarget in the machine-local settings file (camel-gate.local.json; camel-gate.example.json shows its shape) to the directory on the mechanical disk that cold readings and run temp items move into. The target is a machine-local value and is never read from the repository. -HostCleanupList without -HostCleanupMove lists and moves nothing.'
            return $plan
        }
        $plan.Kind = 'move'
        $plan.Target = $target
        return $plan
    }
    $plan.Kind = 'list'
    $plan.Target = $target
    return $plan
}

# The words after `bash '<host script>'`: the mode the plan names, and the host paths as single-quoted
# shell words (Get-CamelHostCleanupPlan has already refused a value that would leave that quoting).
# The candidate scan writes its explicit list with --out; a list is judged as a move list (`--move
# --list`), so a path the move would refuse is refused at listing time too, and nothing is moved.
function Get-CamelHostCleanupArgs {
    param(
        [string]$Kind = '',
        [string]$List = '',
        [string]$Candidates = '',
        [string]$Target = '',
        [int]$Days = 3
    )
    switch ($Kind) {
        'candidates' { return "--candidates --days $Days --out '$Candidates'" }
        'list' {
            $targetWord = if ($Target -ne '') { " --target '$Target'" } else { '' }
            return "--move --list$targetWord '$List'"
        }
        'move' { return "--move --target '$Target' '$List'" }
        default { return '' }
    }
}
