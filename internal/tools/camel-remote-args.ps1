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
# plan. A `-Changed` or `-AsMerge` reading is what a merge reads and is never narrowed, and with no
# `-Plan` there are no plans for the words to name entries of.
function Get-CamelEntryRefusal {
    param([string[]]$Entry = @(), [string[]]$Plan = @(), [bool]$Changed = $false, [bool]$AsMerge = $false)
    if (@($Entry | Where-Object { $_ }).Count -eq 0) { return '' }
    if ($Changed -or $AsMerge) {
        return '-Entry narrows a run of named plans; a -Changed or -AsMerge reading is what a merge reads and is not narrowed.'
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

# The tree a `-AsMerge` run reads: the branch's tip when the integration tip is already under it, and
# otherwise a merge of that branch onto that tip, made here as a commit and read on the host.
#
# `-AsMerge` means "read on the tree the merge would have". The tip moves every few minutes and a mirror
# is always a step behind, so "the branch must already contain the tip" cannot be met for long and is not
# required: the merge is made by this function, on the tip as it stands when the run starts, and only a
# conflict or a branch left more than a day behind refuses. The merge is made in the object database, not
# in the checkout -- `merge-tree --write-tree` gives the tree the merge would have, `commit-tree` makes
# it a merge commit with the tip as first parent and the branch as second -- so the checkout is never
# moved and nothing has to be reset afterwards.
#
# Returns `@{ Base; Merge; Reading; Problem }`: `Base` is the tip the reading is measured against,
# `Merge` the commit the reading is taken on ('' when the branch already has the tip), `Reading` the one
# phrase a transcript can show for which tree was read, and `Problem` the sentence that refuses.
function Get-CamelAsMergeBase {
    param([string]$Path, [string]$Ref)
    $tip = (@(git -C $Path rev-parse --verify --quiet "$Ref^{commit}" 2>$null) | Select-Object -First 1)
    if (-not $tip) {
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = "-AsMerge: cannot read $Ref here; fetch it. What a merge would read is unknown, so nothing is selected." }
    }
    $head = (@(git -C $Path rev-parse HEAD 2>$null) | Select-Object -First 1)
    if (-not $head) {
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = '-AsMerge: HEAD does not resolve to a commit here, so there is no branch side of the merge to read.' }
    }
    git -C $Path merge-base --is-ancestor $tip $head 2>$null
    if ($LASTEXITCODE -eq 0) {
        return @{ Base = $tip; Merge = ''; Reading = "the branch tip $($head.Substring(0, 12)) (it already contains $($tip.Substring(0, 12)))"; Problem = '' }
    }
    $tipTime = [long](@(git -C $Path log -1 --format=%ct $tip 2>$null) | Select-Object -First 1)
    $headTime = [long](@(git -C $Path log -1 --format=%ct $head 2>$null) | Select-Object -First 1)
    if ($tipTime -gt 0 -and $headTime -gt 0 -and ($tipTime - $headTime) -gt 86400) {
        $behind = [math]::Floor(($tipTime - $headTime) / 86400)
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = "-AsMerge: the branch tip $($head.Substring(0, 12)) is $behind day(s) older than the tip $($tip.Substring(0, 12)); rebase onto the current tip and read again. A merge of a branch that far behind reads a tree nobody would land." }
    }
    $merged = @(git -C $Path merge-tree --write-tree --name-only $tip $head 2>&1)
    $tree = if ($merged.Count -gt 0) { "$($merged[0])".Trim() } else { '' }
    if ($LASTEXITCODE -ne 0) {
        $conflicts = @()
        for ($k = 1; $k -lt $merged.Count; $k += 1) {
            $line = "$($merged[$k])".Trim()
            if ($line -eq '') { break }
            $conflicts += $line
        }
        $named = if ($conflicts.Count -gt 0) { $conflicts -join ', ' } else { 'none named' }
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = "-AsMerge: the branch does not merge onto the tip $($tip.Substring(0, 12)); the conflicted path(s): $named. Resolve them, then read again." }
    }
    if ($tree -notmatch '^[0-9a-f]{40}$') {
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = "-AsMerge: git merge-tree named no tree for the merge of $($head.Substring(0, 12)) onto $($tip.Substring(0, 12)), so what the merge would read is unknown." }
    }
    $merge = (@(git -C $Path commit-tree $tree -p $tip -p $head -m "Merge $($head.Substring(0, 12)) onto $($tip.Substring(0, 12)): the tree a -AsMerge reading is taken on" 2>$null) | Select-Object -First 1)
    if (-not $merge) {
        return @{ Base = ''; Merge = ''; Reading = ''; Problem = "-AsMerge: the merge of $($head.Substring(0, 12)) onto $($tip.Substring(0, 12)) could not be written, so what it would read is unknown." }
    }
    return @{ Base = $tip; Merge = "$merge".Trim(); Reading = "merge of $($head.Substring(0, 12)) onto $($tip.Substring(0, 12))"; Problem = '' }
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
# The layer a `-AsMerge` run reads: the merge selection's own, asked of the file that owns it
# (`scripts/lib/merge-selection.mjs`, `MERGE_TIER`) rather than written here a second time. A copy of
# the layer in this script would be a second authority for it, and a merge reading is exactly the
# reading that must not be taken at a layer the selection did not name. Empty when the tree cannot
# answer, and the caller then refuses a named `-Tier` instead of guessing one.
function Get-CamelAsMergeLayer {
    param([string]$Path)
    $file = Join-Path $Path 'scripts/lib/merge-selection.mjs'
    if (-not (Test-Path -LiteralPath $file)) { return '' }
    $url = 'file:///' + ($file -replace '\\', '/')
    $said = @(& node --input-type=module -e "import('$url').then((m) => process.stdout.write(String(m.MERGE_TIER)))" 2>$null)
    if ($LASTEXITCODE -ne 0) { return '' }
    return (@($said) -join '').Trim()
}

# Two `--tier` words as comparable keys: `fast,slow` and `slow,fast` name one selection, `fast` does
# not. Sorted and de-duplicated, so the comparison is about the set of layers and not about spelling.
function Get-CamelLayerKey {
    param([string]$Tier)
    (@($Tier -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ } | Sort-Object -Unique) -join ',')
}

# What the selector said about a merge's selection: `@{ Empty = <bool>; Why = <sentence> }`.
#
# The selector (`scripts/test.js --changed --list`) has two ways to say "nothing is selected": it lists
# no plan, or it refuses with `the selection is empty` and exit 2 -- the second is what it does when no
# rule in `test/plan-selection.json` matches the change, and it is deliberate (an empty selection must
# not become a plan expansion). Both mean the same thing to a merge reading: nothing would start, and a
# run that starts nothing prints no `[SUMMARY]`, which is not a reading of the branch. `Empty` is true
# for both, `Why` says which of the two it was, and anything else it said (an unreadable base, a broken
# rule file) is not an empty selection: the host's own refusal stands and `Empty` is false.
#
# `-ChangedFiles` only fills the sentence in; the decision never rests on it.
function Get-CamelSelectionVerdict {
    param(
        [bool]$ExitOk = $false,
        [AllowEmptyString()][string]$Text = '',
        [int]$ChangedFiles = 0
    )
    if ($ExitOk) {
        # The listing's own shape: `[INFO]` lines say how the answer was reached, `(no plan ...)` is
        # the empty answer spelled out, and every other line is a plan path.
        $plans = @("$Text" -split "`n" |
            ForEach-Object { $_.Trim() } |
            Where-Object { $_ -and -not $_.StartsWith('[') -and -not $_.StartsWith('(no plan') })
        if ($plans.Count -gt 0) { return @{ Empty = $false; Why = '' } }
        return @{
            Empty = $true
            Why   = "the $ChangedFiles changed file(s) name no plan in test/plan-selection.json -- --changed selects nothing from them"
        }
    }
    if ("$Text" -match 'the selection is empty') {
        return @{
            Empty = $true
            Why   = "the $ChangedFiles changed file(s) match no rule in test/plan-selection.json -- the selector refuses an empty selection rather than widening it, so nothing would have started"
        }
    }
    return @{ Empty = $false; Why = '' }
}

# Whether the reading left the checkout changed: `@{ Changed = <bool>; Why = <sentence> }`.
#
# `-AsMerge` merges in the object database (`Get-CamelAsMergeBase`) and pushes that commit; nothing is
# checked out, so the checkout it was given must come back with the same HEAD and the same contents.
# That is checked rather than assumed, because the failure it guards against is silent and devastating
# for whoever works in that tree: an index holding one tree and files holding another is `git status`
# full of changes the lane never made (the shape a mixed reset leaves), and a lane that cannot tell its
# own work from a reading's has lost the one thing the tool must never cost it. The tree is refused
# unless clean before the merge, so anything that differs afterwards is the reading's, not the lane's.
function Get-CamelCheckoutDrift {
    param(
        [string]$HeadBefore = '',
        [string]$HeadAfter = '',
        [string]$StatusBefore = '',
        [string]$StatusAfter = '',
        [bool]$MergeHeadLeft = $false
    )
    $short = {
        param([string]$sha)
        $text = "$sha".Trim()
        if ($text.Length -gt 12) { $text.Substring(0, 12) } else { $text }
    }
    $moved = @($StatusAfter -split "`n" | Where-Object { $_.Trim() }).Count
    $why = @(
        if ("$HeadAfter".Trim() -ne "$HeadBefore".Trim()) { "HEAD moved from $(& $short $HeadBefore) to $(& $short $HeadAfter)" }
        if ("$StatusAfter".Trim() -ne "$StatusBefore".Trim()) { "$moved path(s) differ from before the reading" }
        if ($MergeHeadLeft) { 'MERGE_HEAD is set' }
    ) -join '; '
    return @{ Changed = [bool]$why; Why = $why }
}

# Put back what can be put back without touching a file, and say what was left alone.
#
# `@{ Repaired = <bool>; Why = <sentence> }`, where `Why` is what is still different afterwards (empty
# when the repair worked). Only the index is ever moved here, and only when the tracked files on disk are
# already identical to `-Head`: that is the shape a mixed reset leaves -- the index names one tree, the
# files name another -- and `reset --mixed` repairs it while leaving every file where it is. A checkout
# whose files have been *edited* is not repaired, by anything: the tree was clean before the reading, so
# an edited file is somebody's work in progress (a person or an agent using this checkout while the run
# was away on the host), and erasing it to make a transcript tidy is exactly the trade this tool must not
# make. Untracked paths are left for the same reason. `MERGE_HEAD` is removed only in the safe case: with
# the files intact it is a marker with no content behind it.
function Restore-CamelCheckout {
    param(
        [string]$Path,
        [string]$Head = '',
        [string]$StatusBefore = ''
    )
    git -C $Path diff --quiet "$Head" -- 2>$null
    $trackedClean = ($LASTEXITCODE -eq 0)
    $untracked = @(git -C $Path ls-files --others --exclude-standard 2>$null | Where-Object { "$_".Trim() })
    $repaired = $false
    if ($trackedClean -and $untracked.Count -eq 0) {
        @(git -C $Path reset --mixed "$Head" 2>&1) | Out-Null
        $mergeHeadPath = "$(git -C $Path rev-parse --git-path MERGE_HEAD 2>$null)".Trim()
        if ($mergeHeadPath) {
            if (-not [System.IO.Path]::IsPathRooted($mergeHeadPath)) { $mergeHeadPath = Join-Path $Path $mergeHeadPath }
            Remove-Item -LiteralPath $mergeHeadPath -Force -ErrorAction SilentlyContinue
        }
        $repaired = $true
    }
    $rest = Get-CamelCheckoutDrift -HeadBefore $Head `
        -HeadAfter "$(git -C $Path rev-parse HEAD 2>$null)".Trim() `
        -StatusBefore $StatusBefore `
        -StatusAfter (@(git -C $Path status --porcelain -z -uall 2>$null) -join "`n") `
        -MergeHeadLeft (@(git -C $Path rev-parse -q --verify MERGE_HEAD 2>$null).Count -gt 0)
    return @{ Repaired = $repaired; Why = $rest.Why }
}

# The parameters `-AsMerge` cannot honour, as the one sentence that says so, or nothing when it can.
#
# `-AsMerge` is the reading a merge of this branch would take: the plans and the back ends the merge
# selection names, at the layer that selection names. A parameter naming another selection
# (`-Plan`, `-Changed`), another layer (`-Tier` that is not the selection's own), a recording
# (`-UpdateGolden`/`-Entry`, `-UpdateAstHashes`/`-AstOnly`/`-AstDrop`), another file to fetch
# (`-FetchFile`/`-FromThisRun`), or a maintenance mode (`-Clean`/`-Cancel`) cannot change what this
# run reads. Accepting one of them in silence used to mean the transcript looked like a normal run
# while the reading was not the one asked for; each is refused before the push now, with a sentence
# that says what to do instead. `-Backends`, `-ChangedBase` and `-Env` are honoured and are not here.
function Get-CamelAsMergeArgRefusal {
    param(
        [string[]]$Plan = @(),
        [bool]$Changed = $false,
        [bool]$TierNamed = $false,
        [string]$Tier = '',
        [string]$MergeLayer = '',
        [bool]$UpdateGolden = $false,
        [string[]]$Entry = @(),
        [bool]$UpdateAstHashes = $false,
        [string[]]$AstOnly = @(),
        [string[]]$AstDrop = @(),
        [bool]$FetchFileNamed = $false,
        [bool]$FromThisRun = $false,
        [bool]$Clean = $false,
        [bool]$Cancel = $false,
        [string]$CancelCheckout = ''
    )
    if (@($Plan).Count -gt 0 -or $Changed) {
        return '-AsMerge reads what a merge reads; it excludes -Plan and -Changed, which name another selection.'
    }
    if ($TierNamed -and "$Tier".Trim() -ne '') {
        if ("$MergeLayer".Trim() -eq '') {
            return ("-AsMerge reads the layer the merge selection names, and this tree cannot say which one it is (scripts/lib/merge-selection.mjs); -Tier '{0}' would be replaced in silence. Drop -Tier." -f $Tier)
        }
        if ((Get-CamelLayerKey $Tier) -ne (Get-CamelLayerKey $MergeLayer)) {
            return ("-AsMerge reads the layer the merge selection names ({0}); -Tier '{1}' names another one and would be replaced in silence. Drop -Tier, or read a whole layer with -Tier all -Backends all and no -AsMerge." -f $MergeLayer, $Tier)
        }
    }
    if ($UpdateGolden -or @($Entry).Count -gt 0) {
        return '-AsMerge reads what a merge reads, on the tree and the layer the merge names; -UpdateGolden writes a golden and -Entry narrows a reading, and neither of them is part of this reading.'
    }
    if ($UpdateAstHashes -or @($AstOnly).Count -gt 0 -or @($AstDrop).Count -gt 0) {
        return '-AsMerge reads what a merge reads; -UpdateAstHashes, -AstOnly and -AstDrop rewrite a record of this tree, which a merge reading must not do.'
    }
    if ($FetchFileNamed -or $FromThisRun) {
        return '-AsMerge fetches summary.json from its own run; -FetchFile and -FromThisRun name another file, which this mode replaces in silence.'
    }
    if ($Clean -or $Cancel -or "$CancelCheckout".Trim() -ne '') {
        return '-AsMerge names a reading; -Clean, -Cancel and -CancelCheckout remove or end a checkout and read nothing.'
    }
    return ''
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
