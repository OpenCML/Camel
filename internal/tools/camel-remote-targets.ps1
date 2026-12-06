# What a `-Plan` target names, printed before anything is sent to the host.
#
# `-Plan` takes a plan file or a plan directory, and the two are not the same question: a plan file
# named as a target is read *at* the layer too, exactly as a directory is
# (`test/tools/run-tests.mjs#selectTier`). Neither fact was in the run's opening lines, so the first
# thing a reader saw was the build; the only line that said what was selected came from the runner,
# after the build, as `[tier] fast: 19 plan file(s), 217 declared test entries, 217 started` -- a
# number with no statement of what it was a number *of*. Two readings of that shape were taken on
# 2026-11-24: `-Plan <two directories>` was reported as the whole fast layer (2,763 cases / 113 plan
# files), and `-Plan test/plans` (the whole tree) exited 2 with a sentence about `--changed`, a flag
# the caller had not used.
#
# So a target is resolved here, on this side, before the push: what it names, how many plan files it
# reaches, and what the run does with them. The one rule this file keeps is that the sentence is
# about *this run's target*: it never mentions `--changed` unless the caller gave it, because a
# target refusal that names a flag nobody used is the same defect at one remove.
#
# `N plan file(s)` counts `*.plan.toml` under the target -- the unit the gate's own `-Changed`
# refusal line already counts (`test/plans/smoke` + `test/plans/feat`) and the unit a reader can
# check with `git ls-files`. It is deliberately not a case count: cases are selected by the layer,
# and re-deriving them here would be a second implementation of the layer rule.

# One record per value, in the order given:
#   Kind   'file' | 'directory' | 'tree' | 'missing'
#   Name   the value as the caller wrote it (for the sentence)
#   Full   the resolved path, `/`-separated and without a trailing separator
#   Plans  plan files the target reaches (a file counts 1, a missing path 0)
function Resolve-CamelPlanTarget {
    param(
        [AllowEmptyCollection()][string[]]$Values = @(),
        [string]$Root = '.'
    )
    $rootFull = if ($Root) { (Resolve-Path -LiteralPath $Root).Path } else { (Get-Location).Path }
    $plansRoot = ((Join-Path $rootFull 'test/plans') -replace '\\', '/').TrimEnd('/')
    $resolved = @()
    foreach ($value in @($Values)) {
        $name = "$value".Trim()
        if (-not $name) { continue }
        # `all` is the shorthand the runner reads as the plan tree (`test/runner.mjs#TARGETS`).
        $full = if ($name -eq 'all') {
            $plansRoot
        } elseif ([System.IO.Path]::IsPathRooted($name)) {
            $name
        } else {
            Join-Path $rootFull $name
        }
        $full = ($full -replace '\\', '/').TrimEnd('/')
        $kind = 'missing'
        $count = 0
        if (Test-Path -LiteralPath $full -PathType Leaf) {
            $kind = 'file'
            $count = 1
        } elseif (Test-Path -LiteralPath $full -PathType Container) {
            # A directory that *is* the plans root is not a subset of the tree: it is the layer
            # question, and a run that says "the whole tree" while starting one layer is the two
            # readings this file exists to keep apart.
            $kind = if ($full -eq $plansRoot) { 'tree' } else { 'directory' }
            $count = @(Get-ChildItem -LiteralPath $full -Recurse -File -Filter '*.plan.toml' -ErrorAction SilentlyContinue).Count
        }
        $resolved += [pscustomobject]@{
            Kind  = $kind
            Name  = $name
            Full  = $full
            Plans = $count
            # The tree the name was resolved against, so the refusal below can suggest the names
            # nearest to a mistyped one without the caller passing the root a second time.
            Root  = $rootFull
        }
    }
    return $resolved
}

# A plan name is a typo of a name that exists more often than it is something new, so the refusal
# below names the few nearest. The distance is Levenshtein on the name as typed and on its own last
# segment, because both are spellings a caller uses (`test/plans/feat/para` and `para`), and the
# bound is a third of the word's length with a floor of two: `parra` is kept, a word unlike every
# name suggests nothing -- a suggestion that is nothing like what was meant invites a second wrong
# name.
function Get-CamelPlanNameDistance {
    param([string]$Left, [string]$Right)
    $l = "$Left".ToLowerInvariant()
    $r = "$Right".ToLowerInvariant()
    $previous = @(0..$r.Length)
    for ($i = 1; $i -le $l.Length; $i++) {
        $current = @($i) + @(0) * $r.Length
        for ($j = 1; $j -le $r.Length; $j++) {
            $cost = if ($l[$i - 1] -eq $r[$j - 1]) { 0 } else { 1 }
            $current[$j] = [Math]::Min([Math]::Min($previous[$j] + 1, $current[$j - 1] + 1), $previous[$j - 1] + $cost)
        }
        $previous = $current
    }
    return [int]$previous[$r.Length]
}

function Get-CamelClosestPlanNames {
    param([string]$Word, [string[]]$Candidates = @(), [int]$Limit = 3)
    $bound = [Math]::Max(2, [int][Math]::Ceiling("$Word".Length / 3))
    $rows = foreach ($candidate in $Candidates) {
        if (-not $candidate) { continue }
        $bare = $candidate.Substring($candidate.LastIndexOf('/') + 1)
        $distance = [Math]::Min((Get-CamelPlanNameDistance $Word $candidate), (Get-CamelPlanNameDistance $Word $bare))
        if ($distance -le $bound) { [pscustomobject]@{ Name = $candidate; Distance = $distance } }
    }
    return @($rows | Sort-Object Distance, Name | Select-Object -First $Limit)
}

# Every name a `-Plan` target could have been: the plan files in this tree (as a path, without the
# suffix, and by their own file name) and the directories that hold plans. Cached per root: a target
# list asks once, and the walk is 4000-odd files.
$script:CamelPlanNameCache = @{}
function Get-CamelPlanNameCandidates {
    param([string]$Root = '.')
    $rootFull = (Resolve-Path -LiteralPath $Root).Path
    if ($script:CamelPlanNameCache.ContainsKey($rootFull)) { return $script:CamelPlanNameCache[$rootFull] }
    $names = New-Object System.Collections.Generic.List[string]
    $plansRoot = Join-Path $rootFull 'test/plans'
    if (Test-Path -LiteralPath $plansRoot) {
        foreach ($file in Get-ChildItem -LiteralPath $plansRoot -Recurse -File -Filter '*.plan.toml' -ErrorAction SilentlyContinue) {
            $rel = ($file.FullName.Substring($rootFull.Length).TrimStart('\', '/')) -replace '\\', '/'
            $names.Add($rel)
            $names.Add(($rel -replace '\.plan\.toml$', ''))
            $names.Add($file.BaseName)
        }
        foreach ($dir in Get-ChildItem -LiteralPath $plansRoot -Recurse -Directory -ErrorAction SilentlyContinue) {
            $rel = ($dir.FullName.Substring($rootFull.Length).TrimStart('\', '/')) -replace '\\', '/'
            if ($rel -match '(^|/)(golden|goldens)(/|$)') { continue }
            $names.Add($rel)
            $names.Add($dir.Name)
        }
    }
    $script:CamelPlanNameCache[$rootFull] = @($names)
    return $script:CamelPlanNameCache[$rootFull]
}

# The one line about the plan selection, printed before the push. It states the three things a
# reader needs in order to compare it with the `[SUMMARY]` at the end: which targets, how many plan
# files they reach, and what the run will do with them.
function Format-CamelPlanTargetLine {
    param(
        [AllowEmptyCollection()]$Targets = @(),
        [string]$Tier = '',
        # `-UpdateGolden` rewrites the goldens of the named plans and reads no layer, so the layer
        # sentence would be wrong there.
        [switch]$Golden
    )
    $targets = @($Targets)
    if ($targets.Count -eq 0) { return $null }
    $tierName = if ("$Tier".Trim()) { $Tier.Trim() } else { 'fast, the runner default' }
    $layer = if ($Golden) { 'a recording reads no layer' } else { "tier $tierName" }
    $files = @($targets | Where-Object { $_.Kind -eq 'file' })
    $dirs = @($targets | Where-Object { $_.Kind -eq 'directory' })
    $tree = @($targets | Where-Object { $_.Kind -eq 'tree' })
    $missing = @($targets | Where-Object { $_.Kind -eq 'missing' })
    $parts = @()

    if ($files.Count -gt 0) {
        $names = ($files | ForEach-Object { $_.Name }) -join ', '
        $count = if ($files.Count -eq 1) { '1 plan file' } else { "$($files.Count) plan files" }
        $parts += "$count ($names): a plan file named as a target is read at the layer too, as a directory is"
    }
    if ($dirs.Count -gt 0) {
        $names = ($dirs | ForEach-Object { $_.Name }) -join ', '
        $plans = ($dirs | Measure-Object -Property Plans -Sum).Sum
        $word = if ($dirs.Count -eq 1) { 'directory' } else { 'directories' }
        $under = if ($dirs.Count -eq 1) { 'it' } else { 'those directories' }
        $poss = if ($dirs.Count -eq 1) { 'its' } else { 'their' }
        # The number here is the target's own contents. The runner's `[tier]` line counts a subset of
        # it -- the plan files that start at least one case of the layer -- and on 2026-11-24 the two
        # read 20 and 19 for the same two directories. Both are true and one of them looks like a
        # plan went missing, so the sentence says which count is which.
        $parts += "you named $($dirs.Count) $word ($names): this run starts the plans under $under and " +
            "nothing else -- $plans plan file(s) under $under; the layer ($layer) then decides which of " +
            "$poss cases run, and the runner's [tier] line counts the plan files that start one; it is " +
            'not a run of the whole plan tree'
    }
    if ($tree.Count -gt 0) {
        $names = ($tree | ForEach-Object { $_.Name }) -join ', '
        $plans = ($tree | Measure-Object -Property Plans -Sum).Sum
        $parts += "$names is the whole plan tree ($plans plan file(s)), not a directory subset: " +
            "a whole-tree target is a layer question -- it runs the plans of the layer -Tier names " +
            "$layer, and that layer decides which of those plan files start a case"
    }
    if ($missing.Count -gt 0) {
        $names = ($missing | ForEach-Object { $_.Name }) -join ', '
        $parts += "$names names nothing in this tree (no such file or directory), and a target like that is refused before anything is sent to the host"
    }
    return "[camel-remote] plan target: " + ($parts -join '; ')
}

# Why a `-Plan` target is refused before the push, as the lines to print. Empty means it may run.
#
# Two targets are refused here, and both are refused *before* anything is sent:
#
#   * a path that names nothing in this tree -- no plan file and no directory of plan files. Before
#     this refusal, a target the caller mistyped travelled to the host, the host made a run
#     directory under `~/<workroot>/.remote-runs/`, synced the tree, and only then did the runner
#     refuse the path: a wasted transfer, a queue place and a build slot, and a directory left
#     behind on the host. The file system on this side answers the question in the first microsecond
#     of the run, so a path like that is refused here, named exactly as the caller wrote it.
#   * the whole plan tree with no `-Tier` -- the tree is a layer question, and the runner answers it
#     with `fast` when nothing names a layer (`test/tools/run-tests.mjs#selectTier`), so `-Plan
#     test/plans` read as "the whole tree" in the command and as "the fast layer" in the output --
#     measured as `[tier] fast: 387 plan file(s), 9919 declared test entries, 9919 started`, with
#     nothing in the run saying one layer had been chosen for it. A run that measured the wrong
#     layer cannot be told from a complete one afterwards, so the target is refused here instead:
#     one word (`-Tier`) says what was meant, and this refusal costs no transfer, no build and no
#     slot.
#
# The wording matters as much as the refusal. The reading that motivated this arrived as
# `[ERROR] --changed: the cases this change selects could not be computed` -- a sentence about a
# flag the caller had not given, which sends a reader to look at the change selection instead of at
# the target they typed. Every line here is about the target, and the last one says so.
function Get-CamelPlanTargetRefusal {
    param(
        [AllowEmptyCollection()]$Targets = @(),
        [string]$Tier = '',
        # `-UpdateGolden` rewrites the goldens of the plans it is given and reads no layer, so a
        # whole tree is a legitimate recording there and there is no layer to name.
        [switch]$Golden
    )
    $missing = @(@($Targets) | Where-Object { $_.Kind -eq 'missing' })
    if ($missing.Count -gt 0) {
        # One line per missed path, each carrying the caller's own spelling: a sentence that summed
        # the list up would leave the reader to work out which of several is the wrong one. The line
        # also names the few plans nearest to the misspelling: a wrong target is a typo of a name
        # that exists far more often than it is something new, and "no such plan file" alone leaves
        # the caller to search the tree for the name they meant.
        $lines = @()
        foreach ($one in $missing) {
            $root = if ($one.PSObject.Properties['Root'] -and $one.Root) { $one.Root } else { '.' }
            $closest = @(Get-CamelClosestPlanNames -Word $one.Name -Candidates @(Get-CamelPlanNameCandidates -Root $root))
            $hint = if ($closest.Count -gt 0) {
                ' (did you mean ' + (($closest | ForEach-Object { "'$($_.Name)'" }) -join ', ') + '?)'
            } else { '' }
            $lines += "[camel-remote] no such plan file: $($one.Name)$hint; nothing was sent to the host (exit 2)."
        }
        $lines += '[camel-remote] a -Plan target is a plan file or a directory of plan files in this tree, and that path is neither: the run would have travelled to the host, synced the tree and left a run directory under .remote-runs before the runner refused it, so it is refused here instead.'
        return $lines
    }
    $tree = @(@($Targets) | Where-Object { $_.Kind -eq 'tree' })
    if ($tree.Count -eq 0) { return @() }
    if ($Golden) { return @() }
    if ("$Tier".Trim()) { return @() }
    $names = ($tree | ForEach-Object { $_.Name }) -join ', '
    $plans = ($tree | Measure-Object -Property Plans -Sum).Sum
    return @(
        "[camel-remote] -Plan $names names the whole plan tree ($plans plan file(s)), and no -Tier says which layer of it: the whole tree is a layer question (fast|slow|milestone|all), and the runner quietly answers 'fast' when nothing names one, so the run would read as a complete reading of the tree while covering one layer.",
        '[camel-remote] name the layer with -Tier fast|slow|milestone|all, or name the plans you mean; nothing was sent to the host (exit 2).',
        '[camel-remote] this refusal is about the -Plan target; it is not a change selection, and no --changed was given or needed.'
    )
}

# Is this run's plan target a gpu one? A gpu plan starts a worker pair per case (a cpu worker and the
# device side), so `camel-remote.ps1` counts its width at two cores a job. Only a path segment counts:
# a directory named `gpu` or a file `gpu.plan.toml`. A case or plan whose *name* merely contains `gpu`
# (a `gpu_fusion` case running on the CPU) is not narrowed.
#
# The targets are objects, and the field to read is `Name`, the path as the caller wrote it: joining
# the objects stringifies to nothing that names a path, which is how every gpu target once came out
# `target class=plain` and ran at the plain width.
function Test-CamelGpuPlanTarget {
    param([object[]]$Targets)
    $text = ((@($Targets) | ForEach-Object {
        if ($_ -is [string]) { $_ } elseif ($_.PSObject.Properties['Name']) { $_.Name } else { [string]$_ }
    }) -join '/') -replace '\\', '/'
    return [bool]($text -match '(^|/)gpu(/|$|\.plan\.toml$)')
}