# The host-checkout sweep: what it removes, and what it must refuse to remove.
#
# `camel-remote.ps1` removes host checkouts whose worktree is gone. On 2026-11-17 that removed trees
# whose worktree very much existed, three times, in the same minutes as a gate:
#
#   died at 200/500 and at 25/500, the whole checkout gone
#   died at 300/500 with FileNotFoundError: .../out/latest/bin/camel, and even `uv_cwd`
#                failed -- the reading of a working directory that no longer existed
#
# and `e9gate`'s own note says what makes it a defect rather than bad luck: "e9full was in every
# `git worktree list`, so a correct judgement would not have deleted it."
#
# The reading was taken by
#
#     try { git -C $Path worktree list --porcelain 2>$null | ... } catch { $liveNames = @($name) }
#     if ($liveNames -notcontains $name) { $liveNames += $name }
#
# whose comment said "keep every checkout rather than delete the wrong one" and whose body said the
# opposite. PowerShell does not throw on a native command's non-zero exit, and the error went to
# `$null`, so the catch never ran; the list came back empty; the line after it appended this run's
# own name; and the host's sweep was told that exactly one checkout exists. It then removed every
# other one -- including the checkout being measured in that same minute.
#
# Part A injects the failed and partial `git worktree list` readings and checks the decision.
# Part B extracts the shipped host-side guard from camel-remote.ps1, runs it against a fake
# ~/camel-work through a real bash, and checks that it removes only what all three conditions allow.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-cleanup.test.ps1
#   pwsh -NoProfile -File internal/tools/camel-remote-cleanup.test.ps1 -BashHost <host>
#
# Part B needs a bash that can hold a flock and read /proc: the build host always has one, and a
# local `bash` is used when the one on PATH can read a Windows path. When neither is available part
# B does not vanish from the count -- its checks are counted as skipped and the summary says how
# many -- because a part that silently does not run is green by being unread, which is how the one
# real defect in it hid for two days.

[CmdletBinding()]
param(
    # ssh alias of a machine with bash, flock, cksum and find (the build host has all four).
    [string]$BashHost = '',
    # Keep the local scratch repository for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-remote-live.ps1')
# The fetch command is read here so that the packed-run reading is checked against the pack the cap
# just made: the reader and the packer are two files, and this is the one place they meet.
. (Join-Path $PSScriptRoot 'camel-remote-fetch.ps1')

$script:failed = 0
$script:checked = 0
# Checks this run did not make. They are counted separately and printed, never dropped: a reading
# that omits what it did not run cannot be told from one that ran it green.
$script:skipped = 0

# What part B checks when it can run: one per verdict the harness prints (the number below, which the
# first `Check` after the harness's output asserts), plus its exit code and that assertion itself.
# A run without a bash counts all of them as skipped, so the total is the same number either way and
# a skipped part B cannot pass for a smaller green one.
$script:partBChecks = 227
$script:partBTotal = $script:partBChecks + 2

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { Write-Host "        $Detail" }
    }
}

function Skip {
    param([string]$Reason)
    Write-Host ("  SKIP  part B: {0} checks not run -- {1}" -f $script:partBTotal, $Reason)
    $script:skipped += $script:partBTotal
}

# --- Part A: the decision ----------------------------------------------------
Write-Host 'Part A: the reading that decides which host checkouts are removed'

$scratch = Join-Path ([IO.Path]::GetTempPath()) ('wtclean-guard-' + [guid]::NewGuid().ToString('n').Substring(0, 8))
$repo = Join-Path $scratch 'main'
New-Item -ItemType Directory -Path $repo -Force | Out-Null
git -C $repo init -q
if ($LASTEXITCODE -ne 0) { throw "git init failed in $repo" }
git -C $repo -c user.name=test -c user.email=test@example.invalid commit -q --allow-empty -m base
if ($LASTEXITCODE -ne 0) { throw "git commit failed in $repo" }
foreach ($leaf in 'wt-a', 'wt-b') {
    git -C $repo worktree add -q (Join-Path $scratch $leaf) -b $leaf
    if ($LASTEXITCODE -ne 0) { throw "git worktree add failed for $leaf" }
}
$selfA = Join-Path $scratch 'wt-a'

# The pre-fix reading, kept as the thing being proved wrong. Only the `git` call is replaced by the
# injected probe; the try/catch and the two lines around it are the shipped text.
function Get-OldLiveNames {
    param([scriptblock]$GitProbe, [string]$Name)
    $liveNames = @()
    try {
        $liveNames = @(& $GitProbe | Where-Object { $_ -like 'worktree *' } |
            ForEach-Object { Split-Path -Leaf $_.Substring(9).Trim() })
    } catch {
        $liveNames = @($Name)
    }
    if ($liveNames -notcontains $Name) { $liveNames += $Name }
    return @($liveNames)
}

# The three lines of the pre-fix host loop: whatever LIVE does not name is removed.
function Get-OldSweepRemovals {
    param([string[]]$Live, [string[]]$HostDirs, [string[]]$Skip = @())
    $spelled = ' ' + ($Live -join ' ') + ' '
    return @($HostDirs | Where-Object { $Skip -notcontains $_ } |
        Where-Object { -not $spelled.Contains(' ' + $_ + ' ') })
}

# What `git worktree list` does when it cannot answer: exit 128, nothing on stdout, and -- the
# point of the whole file -- no exception.
$failingProbe = {
    $global:LASTEXITCODE = 128
    return @()
}
# A partial reading: it answers, about a repository that is not this one.
$foreignProbe = {
    $global:LASTEXITCODE = 0
    return @('worktree C:/somewhere-else/repo', 'HEAD 0000000', '')
}
# An answer that is empty but successful.
$emptyProbe = {
    $global:LASTEXITCODE = 0
    return @()
}

$hostDirs = @('Camel', 'wt-a', 'wt-b', 'rralive', 'rrabusy', 'verify', 'Camel.git', 'bin')

# 1. the defect itself, in the shipped logic: a failed query becomes one name, and that name is
#    "this run", so every other checkout is a removal candidate.
$oldOnFailure = @(Get-OldLiveNames -GitProbe $failingProbe -Name 'wt-a')
Check 'the old reading collapses a failed query to one name' `
    (($oldOnFailure.Count -eq 1) -and ($oldOnFailure[0] -eq 'wt-a')) ($oldOnFailure -join ',')
$oldRemovals = Get-OldSweepRemovals -Live $oldOnFailure -HostDirs $hostDirs -Skip @('Camel.git', 'bin')
Check 'a failed query removes every other checkout, live ones included' `
    (($oldRemovals -contains 'rralive') -and ($oldRemovals -contains 'rrabusy') -and
     ($oldRemovals -contains 'Camel') -and ($oldRemovals -contains 'wt-b')) `
    ('would remove: ' + ($oldRemovals -join ', '))

# 2. the new reading refuses to answer
$fail = Get-CamelLiveWorktrees -Path $selfA -GitProbe $failingProbe
Check 'a failed query is not trusted' (-not $fail.Trusted) ('trusted=' + $fail.Trusted)
Check 'a failed query says why' ($fail.Why -match 'exited 128') $fail.Why
Check 'a failed query produces no list to act on' `
    ((@($fail.Names) -join ',') -eq 'wt-a') (@($fail.Names) -join ',')

# 3. an empty-but-successful answer is not trusted either
$empty = Get-CamelLiveWorktrees -Path $selfA -GitProbe $emptyProbe
Check 'an empty answer is not trusted' (-not $empty.Trusted) ('trusted=' + $empty.Trusted)
Check 'an empty answer says so' ($empty.Why -match 'named no worktree') $empty.Why

# 4. an answer about another repository is not trusted
$foreign = Get-CamelLiveWorktrees -Path $selfA -GitProbe $foreignProbe
Check 'an answer that does not name this tree is not trusted' (-not $foreign.Trusted) ('trusted=' + $foreign.Trusted)
Check 'and the reason names this tree' ($foreign.Why -match 'wt-a') $foreign.Why

# 5. the real reading, and the sweep it justifies
$live = Get-CamelLiveWorktrees -Path $selfA
Check 'a real reading is trusted' $live.Trusted $live.Why
Check 'a real reading names every worktree of this repository' `
    (((@($live.Names) | Sort-Object) -join ',') -eq 'main,wt-a,wt-b') ((@($live.Names) | Sort-Object) -join ',')
$newRemovals = Get-OldSweepRemovals -Live $live.Names -HostDirs $hostDirs -Skip @('Camel.git', 'bin')
Check 'with a real reading no live worktree is a removal candidate' `
    (@($newRemovals | Where-Object { @('main', 'wt-a', 'wt-b') -contains $_ }).Count -eq 0) `
    ('candidates: ' + ($newRemovals -join ', '))
Check 'with a real reading the checkouts that are gone are still swept' `
    (@($newRemovals | Where-Object { @('rralive', 'rrabusy') -contains $_ }).Count -eq 2) `
    ('candidates: ' + ($newRemovals -join ', '))

# 6. (b) the directory, not only git's metadata: a checkout git does not name is still somebody's
$orphan = Join-Path $scratch 'wt-orphan'
New-Item -ItemType Directory -Path $orphan -Force | Out-Null
Set-Content -Path (Join-Path $orphan '.git') -Value 'gitdir: C:/nowhere'
$liveOrphan = Get-CamelLiveWorktrees -Path $selfA
Check 'a checkout beside the worktrees that git does not name is kept' `
    (@($liveOrphan.Names) -contains 'wt-orphan') ((@($liveOrphan.Names) | Sort-Object) -join ',')

# 7. and neither a plain scratch directory nor a *separate repository* beside the worktrees is read
#    as a worktree: both would exempt that name from the sweep for as long as the directory exists,
#    which is the "cleanup quietly turned off" failure this change is not allowed to introduce.
$junk = Join-Path $scratch '_logs'
New-Item -ItemType Directory -Path $junk -Force | Out-Null
$otherRepo = Join-Path $scratch 'another-project'
New-Item -ItemType Directory -Path (Join-Path $otherRepo '.git') -Force | Out-Null
$liveJunk = Get-CamelLiveWorktrees -Path $selfA
Check 'a directory that is not a checkout is not kept' `
    (-not (@($liveJunk.Names) -contains '_logs')) ((@($liveJunk.Names) | Sort-Object) -join ',')
Check 'a separate repository beside the worktrees is not kept' `
    (-not (@($liveJunk.Names) -contains 'another-project')) ((@($liveJunk.Names) | Sort-Object) -join ',')

# 8. the guard is in camel-remote.ps1 once, and it is not built out of PowerShell escaping
$srcText = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1'))
. (Join-Path $PSScriptRoot 'git-bash.ps1')
$guardMatch = [regex]::Match($srcText, "(?s)\`$cleanupGuard = @'\r?\n(.*?)\r?\n'@")
Check 'camel-remote.ps1 carries the guard as a single-quoted here-string' $guardMatch.Success
$guard = if ($guardMatch.Success) { $guardMatch.Groups[1].Value } else { '' }
Check 'the guard needs no PowerShell escaping' (-not ($guard -match '`\$'))
Check 'the remote script is the one that carries the guard' `
    ([regex]::IsMatch($srcText, '(?m)^\$cleanupGuard$')) 'no line reading "$cleanupGuard" in the remote script'
Check 'the guard is defined once in the fragment' `
    (([regex]::Matches($guard, 'cleanup_host_checkouts\(\)')).Count -eq 1) 'the fragment defines it more than once'
# The sweep of staging refs is the one whose grace period is a policy, not a mechanism: it must be
# the six hours the fragment documents, and the call must pass exactly that, because a shorter one
# reaps a merge seat's own `seat/<...>` ref while the seat is still fetching it.
Check 'the staging-ref sweep is called with a six-hour grace' `
    ([regex]::IsMatch($srcText, '(?m)^\s*cleanup_staging_refs [^\r\n]*''360''$')) `
    'the call does not pass 360'
Check 'the sweep keeps a ref it cannot date rather than removing it' `
    ([regex]::IsMatch($guard, '(?s)age could not be read.*?continue')) 'no such branch in the fragment'
# The reclaim is a policy with a price: it spends somebody else's build to buy this host's disk.
# So it may run in exactly one place -- the branch that has just read the free space and found it
# short -- and it may be reached by exactly one call. A second call somewhere else would reclaim a
# checkout on a host with room, which is the one thing this pass must never do.
Check 'the reclaim is called once' `
    (([regex]::Matches($srcText, 'reclaim_idle_checkouts "')).Count -eq 1) 'the reclaim is called more than once'
$iFree = $srcText.IndexOf('[ "`$freekb" -lt ''$([Math]::Max($MinFreeGb, $ReclaimBelowGb) * 1048576)'' ]; then')
$iCall = $srcText.IndexOf('reclaim_idle_checkouts "`$HOME')
Check 'the reclaim runs only where the free space was read and found short' `
    ($iFree -ge 0 -and $iCall -gt $iFree -and ($srcText.Substring($iFree, $iCall - $iFree)).Length -lt 1200) `
    "free=$iFree call=$iCall"
# The bound is a parameter, not a number written into the guard twice: a run cannot raise what it is
# held to if the guard decides for it, and two copies of the number drift apart.
Check 'the disk bound is the run parameter, not a literal' `
    (($srcText.IndexOf('5242880') -lt 0) -and ([regex]::Matches($srcText, '\$MinFreeGb').Count -ge 2)) `
    'the threshold is still a literal, or the parameter is not used'
Check 'the refusal names the directories that hold the disk, read-only' `
    ([regex]::IsMatch($srcText, '(?m)^\s*du -skx ')) 'no read-only listing of what holds the disk before the refusal'
Check 'the dry-run switch reaches the host script' `
    (([regex]::Matches($srcText, '\$\(\$DryRun\.ToString\(\)\)')).Count -ge 1) 'the switch is not passed through'

# 9. the readings reference map finds names written next to Chinese punctuation and names without a
# four-character tail. The patterns come from the shipped script; a search that only finds a prefix
# would fail the exact-name checks.
$refLines = @($srcText -split "`r?`n" | Where-Object { $_ -match "What = '(top-level|nested)'; Pattern = '" })
$refPatterns = @($refLines | ForEach-Object { [regex]::Match($_, "Pattern = '([^']+)'").Groups[1].Value })
$patternRepo = Join-Path $scratch 'refs-pattern'
New-Item -ItemType Directory -Path $patternRepo -Force | Out-Null
git -C $patternRepo init -q
if ($LASTEXITCODE -ne 0) { throw "git init failed in $patternRepo" }
# This file stays ASCII so Windows PowerShell 5.1 can read it without a BOM; the names are built
# from code points here, and the three lines keep the same text they had as literals.
function ConvertFrom-CodePoint {
    param([int[]]$CodePoint)
    -join ($CodePoint | ForEach-Object { [char]$_ })
}
Set-Content -LiteralPath (Join-Path $patternRepo 'refs.md') -Encoding utf8 -Value @(
    ((ConvertFrom-CodePoint @(0x8BFB, 0x6570, 0x5DF2, 0x505A, 0x5B8C)) + ' 20261225_045834_1286274' + (ConvertFrom-CodePoint @(0xFF09, 0xFF1A, 0x540E, 0x9762))),
    ((ConvertFrom-CodePoint @(0xFF08)) + '20260101_000000_1_abcd' + (ConvertFrom-CodePoint @(0xFF09, 0x548C, 0xFF08)) + '12-20261225045834' + (ConvertFrom-CodePoint @(0xFF09, 0x90FD, 0x662F, 0x70B9, 0x540D))),
    ((ConvertFrom-CodePoint @(0x53E6, 0x4E00, 0x884C)) + ' 20260102_010203_99_xy12' + (ConvertFrom-CodePoint @(0xFF0C, 0x7ED3, 0x675F)))
)
git -C $patternRepo add refs.md
git -C $patternRepo -c user.name=test -c user.email=test@example.invalid commit -q -m refs
if ($LASTEXITCODE -ne 0) { throw "git commit failed in $patternRepo" }
$grepTop = if ($refPatterns.Count -ge 1) { @(& git -C $patternRepo grep -E -o -e $refPatterns[0] HEAD -- refs.md 2>$null) } else { @() }
$grepNested = if ($refPatterns.Count -ge 2) { @(& git -C $patternRepo grep -E -o -e $refPatterns[1] HEAD -- refs.md 2>$null) } else { @() }
$topNames = @($grepTop | ForEach-Object { ($_ -split ':')[-1] })
$nestedNames = @($grepNested | ForEach-Object { ($_ -split ':')[-1] })
Check 'the reference map finds run names next to Chinese punctuation' `
    (($topNames -contains '20261225_045834_1286274') -and ($topNames -contains '20260101_000000_1_abcd')) `
    ("found: " + ($topNames -join ' '))
Check 'the reference map finds a run name without the four-character tail' `
    ($topNames -contains '20261225_045834_1286274') `
    ("found: " + ($topNames -join ' '))
Check 'the reference map finds the nested checkout spelling next to Chinese punctuation' `
    ($nestedNames -contains '12-20261225045834') `
    ("found: " + ($nestedNames -join ' '))

# --- Part B: the guard, in bash ----------------------------------------------
Write-Host ''
Write-Host 'Part B: the guard itself, on a fake ~/camel-work'

if (-not $guard) {
    Check 'part B needs the guard fragment' $false 'it was not found in camel-remote.ps1'
} else {
    # The harness is written to a file and shipped as bytes: a pipeline through a Windows shell turns
    # every LF into CRLF, and a CR before a newline is enough to break `case ... esac`.
    #
    # What each fake checkout is for:
    #   live-a   named by LIVE                                   -> kept by (a)
    #   dead-b   absent, unlocked, unused, old, recorded         -> removed
    #   busy-c   absent but a run holds its per-checkout lock    -> kept by (c1)
    #   fresh-d  absent but written within ten minutes           -> kept by (c3)
    #   probe-f  absent but a process has its cwd inside         -> kept by (c2)
    #   dead-e   absent, unlocked, unused, old, recorded         -> removed
    #   stray-g  absent, idle, old, but NO creation record       -> kept by (d) and named
    #   Camel.git / bin / x-test-tmp / tmp / .records            -> never candidates
    # The fetch command for a packed run and for a directory run, generated by the shipped helper and
    # run by the harness against the fixtures it makes below.
    $fetchFromPack = New-CamelReadingFileCommand -ReadingsRootOnHost '$T/pw/.readings-pack' -Run '20261201_010101_111111_pk1' -Suffix 'blob'
    $fetchFromDir = New-CamelReadingFileCommand -ReadingsRootOnHost '$T/pw/.readings-dir' -Run 'old-ref' -Suffix 'summary.json'
    # The same commands where the pack is a symlink to the cold store, and where the fetch scratch
    # is a symlink: a moved pack must be read through its link, and a linked scratch must be refused.
    $fetchFromCold = New-CamelReadingFileCommand -ReadingsRootOnHost '$T/coldread/.readings' -Run '20261201_010101_111111_cold' -Suffix 'blob'
    $fetchGuard = New-CamelReadingFileCommand -ReadingsRootOnHost '$T/guard/.readings' -Run '20261201_010101_111111_guard' -Suffix 'blob'
    $fetchGuardReds = New-CamelRedBodiesCommand -ReadingsRootOnHost '$T/guard/.readings' -Run '20261201_010101_111111_guard'
    $scratchRmPlain = New-CamelFetchScratchRemoveCommand -WorkRootOnHost '$T/guardp' -Run '20261201_010101_111111_guard'
    $scratchRmLink = New-CamelFetchScratchRemoveCommand -WorkRootOnHost '$T/guardt' -Run '20261201_010101_111111_guard'
    $scratchRmGuard = New-CamelFetchScratchRemoveCommand -WorkRootOnHost '$T/guard' -Run '20261201_010101_111111_guard'
    $harness = @(
        'set -u',
        'T=$(mktemp -d)/camel-work',
        'O=$(dirname "$T")',
        'mkdir -p "$T"',
        'fails=0',
        'pass() { echo "PASS $1"; }',
        'bad() { echo "FAIL $1  ${2:-}"; fails=$((fails+1)); }',
        'mk() {',
        '    mkdir -p "$T/$1"',
        '    echo x > "$T/$1/file"',
        '    touch -d "8 hours ago" "$T/$1/file" "$T/$1"',
        '}',
        '# the creation record a run writes when it creates a checkout (rule 12)',
        'mkrec() { mkdir -p "$T/.records"; printf "%s\t%s\t%s\n" "test-run" "2026-11-24T00:00:00+08:00" "$T/$1" > "$T/.records/$1"; }',
        'for d in live-a dead-b busy-c fresh-d dead-e probe-f stray-g; do mk $d; done',
        'for d in dead-b dead-e; do mkrec $d; done',
        'touch "$T/fresh-d/file"',
        'mkdir -p "$T/Camel.git/objects"; printf "ref: refs/heads/main\n" > "$T/Camel.git/HEAD"',
        'mkdir -p "$T/bin" "$T/x-test-tmp"',
        '# the cleanup root and its record are bookkeeping, not checkouts: both must survive the sweep',
        'mkdir -p "$T/tmp/lane-20260101-000000/checkout"',
        'touch -d "8 hours ago" "$T/tmp/lane-20260101-000000/checkout"',
        '# a live run holds its own checkout''s lock, and a process works inside probe-f. Both have to',
        '# outlive the sweep, and the sweep has no bound this file can know: it forks twice per process',
        '# per candidate checkout (one `$(readlink ...)` for the cwd, one for the exe), so its cost is',
        '# the host''s process count times its load. On 2026-11-25 one candidate took 35 s under twelve',
        '# copies of this harness on two cores (~1800 processes on the host), and the whole sweep took',
        '# minutes. A `sleep <n>` is therefore a guess about the host, and that guess is exactly what',
        '# failed: the old 30 s lifetime expired in the middle of the sweep, the guard then found',
        '# nothing inside probe-f at the instant it looked -- which is correct -- and the check that',
        '# failed was the one asserting it had named the process. That reads like a guard ignoring a',
        '# process it can see, and that is how it looked like a defect twice.',
        '#',
        '# So the lifetime is not a duration. Each fixture reads from a fifo whose write end this script',
        '# holds (`exec 9<>` below): it ends when the write end closes, which happens at this script''s',
        '# exit or when it is killed and its descriptors close. Two further details: their stdio is on',
        '# /dev/null, because a background process holding the harness''s stdout keeps an `ssh` channel',
        '# open after the harness exits (measured: the run hung on exactly that); and the lock holder',
        '# takes the lock on a descriptor the subshell opened, then `exec`s, so the lock and the process',
        '# end together -- the idiom camel-remote.ps1 uses for a real checkout.',
        'busykey=$(printf "%s" "$T/busy-c" | cksum | cut -d" " -f1)',
        'mkfifo "$O/gate-probe" "$O/gate-lock"',
        '( cd "$T/probe-f" && exec cat "$O/gate-probe" ) </dev/null >/dev/null 2>&1 &',
        'prockpid=$!',
        '( exec 8>"/tmp/camel-tree-$busykey.lock"; flock -n 8; exec cat "$O/gate-lock" ) </dev/null >/dev/null 2>&1 &',
        'lockpid=$!',
        'trap ''kill $lockpid $prockpid 2>/dev/null'' EXIT',
        '# let both readers through, and keep the write ends open until this script ends. `<>` rather than',
        '# `>`: opening a fifo only for writing waits for a reader, and a fixture that failed to start',
        '# would then hang this run instead of failing it.',
        'exec 9<>"$O/gate-probe" 10<>"$O/gate-lock"',
        '# Wait until both are visible -- and then say so. These two readings are the conditions the',
        '# sweep is about to judge; a fixture that never established one must be reported as the',
        '# fixture failing, not as the guard failing to name something that was not there.',
        'i=0; lock_held=0; seen=0',
        'while [ "$i" -lt 300 ]; do',
        '    for p in /proc/[0-9]*; do',
        '        [ "$(readlink "$p/cwd" 2>/dev/null)" = "$T/probe-f" ] && seen=1 && break',
        '    done',
        '    flock -n "/tmp/camel-tree-$busykey.lock" true 2>/dev/null || lock_held=1',
        '    [ "$seen" = 1 ] && [ "$lock_held" = 1 ] && break',
        '    sleep 0.1; i=$((i+1))',
        'done',
        '[ "$seen" = 1 ] && pass "the fixture put a process inside probe-f" || bad "the fixture put a process inside probe-f" "waited $i rounds, nothing has its cwd there"',
        '[ "$lock_held" = 1 ] && pass "the fixture holds busy-c''s lock" || bad "the fixture holds busy-c''s lock" "waited $i rounds, the lock is free"',
        '# the harness itself must not look like it is working inside the fake root',
        'cd /tmp',
        '',
        '# --- a reading that failed removes nothing at all',
        'cleanup_host_checkouts "$T" "live-a" "0" "Camel.git" > "$O/out0.txt" 2>&1',
        'reclaimed0=$reclaimed',
        'out=$(cat "$O/out0.txt")',
        'n=0',
        'for d in live-a dead-b busy-c fresh-d dead-e probe-f; do [ -d "$T/$d" ] && n=$((n+1)); done',
        '[ "$n" = 6 ] && pass "trusted=0 keeps all six" || bad "trusted=0 keeps all six" "kept=$n of 6"',
        '[ "$reclaimed0" = 0 ] && pass "trusted=0 reports no reclaim" || bad "trusted=0 reports no reclaim"',
        'case "$out" in *"not removing host checkouts this run"*) pass "trusted=0 prints why";; *) bad "trusted=0 prints why" "$out";; esac',
        '',
        '# --- a reading that answered removes only what nothing is using',
        '# The fixture''s own state at the moment the sweep is asked: if this line is ever part of a red,',
        '# it says whether the process was there and the guard did not name it (the guard''s defect) or',
        '# whether the fixture left first (this file''s).',
        'fixture_before="probe-f: pid=$prockpid cwd=$(readlink /proc/$prockpid/cwd 2>/dev/null) state=$(cut -d" " -f3 /proc/$prockpid/stat 2>/dev/null)"',
        'cleanup_host_checkouts "$T" "live-a Camel.git" "1" "Camel.git" > "$O/out1.txt" 2>&1',
        'reclaimed1=$reclaimed',
        'out=$(cat "$O/out1.txt")',
        'for d in live-a busy-c fresh-d probe-f stray-g Camel.git bin x-test-tmp tmp .records; do',
        '    [ -d "$T/$d" ] && pass "kept $d" || bad "kept $d" "it was removed"',
        'done',
        '[ ! -d "$T/dead-b" ] && pass "removed dead-b (gone, unlocked, unused, recorded)" || bad "removed dead-b"',
        '[ ! -d "$T/dead-e" ] && pass "removed dead-e (gone, unlocked, unused, recorded)" || bad "removed dead-e"',
        '[ ! -f "$T/.records/dead-b" ] && pass "the record goes with the checkout it describes" || bad "record removed"',
        '[ "$reclaimed1" = 1 ] && pass "the reclaim is reported" || bad "the reclaim is reported"',
        'case "$out" in *"keeping host checkout busy-c: a run holds its lock"*) pass "a held lock is named";; *) bad "a held lock is named" "lock_held=$lock_held; $out";; esac',
        'case "$out" in *"keeping host checkout probe-f: a process is using it"*) pass "a process inside it is named";; *) bad "a process inside it is named" "seen=$seen, swept with [$fixture_before]; $out";; esac',
        'case "$out" in *"keeping host checkout fresh-d: a file in it changed in the last 10 minutes"*) pass "a fresh checkout is named";; *) bad "a fresh checkout is named" "$out";; esac',
        '# (d) the creation record: idle and old is not enough, the sweep must find a record',
        'case "$out" in *"keeping host checkout stray-g: no creation record"*) pass "an unrecorded checkout is kept and named";; *) bad "unrecorded checkout kept" "$out";; esac',
        '[ -d "$T/stray-g" ] && pass "the unrecorded checkout is still there" || bad "unrecorded checkout still there"',
        '[ -d "$T/tmp/lane-20260101-000000/checkout" ] && pass "the cleanup root is not swept" || bad "cleanup root swept"',
        '',
        '# --- staging refs follow the branches that exist here',
        '# The bare keeps one ref per branch that ever ran (that is what makes the next push of the',
        '# branch small), so the sweep is the only thing that ever removes one. What each fixture is for:',
        '#   live-one        named in the keep list            -> kept, twice',
        '#   camel-sha-*     a detached run''s commit entry      -> kept',
        '#   camel-baseline-* a baseline checkout''s entry      -> kept',
        '#   gone-one        not a branch here, old            -> removed and named',
        '#   young-unknown   not a branch here, written now    -> kept by the grace period',
        'S="$T/staging/Camel.git"',
        'git init -q --bare "$S" && pass "the staging fixture is a bare repository" || bad "the staging fixture is a bare repository"',
        'emptytree=$(git -C "$S" hash-object -t tree /dev/null)',
        'c1=$(git -C "$S" -c user.name=t -c user.email=t@e commit-tree "$emptytree" -m one)',
        'for r in live-one gone-one camel-sha-abc123 camel-baseline-abc123def456 young-unknown; do git -C "$S" update-ref "refs/heads/$r" "$c1"; done',
        'touch -d "8 hours ago" "$S/refs/heads/live-one" "$S/refs/heads/gone-one" "$S/refs/heads/camel-sha-abc123" "$S/refs/heads/camel-baseline-abc123def456"',
        'cleanup_staging_refs "$S" "live-one develop" "1" "360" > "$O/refs1.txt" 2>&1',
        'removed1=$staging_refs_removed',
        'out=$(cat "$O/refs1.txt")',
        'git -C "$S" rev-parse --verify --quiet refs/heads/gone-one >/dev/null && bad "a ref with no local branch is removed" || pass "a ref with no local branch is removed"',
        'case "$out" in *"removed staging ref refs/heads/gone-one: no local branch of that name"*) pass "the removed ref is named";; *) bad "the removed ref is named" "$out";; esac',
        'git -C "$S" rev-parse --verify --quiet refs/heads/live-one >/dev/null && pass "a ref whose branch exists is kept" || bad "a ref whose branch exists is kept"',
        'git -C "$S" rev-parse --verify --quiet refs/heads/camel-sha-abc123 >/dev/null && pass "a detached run''s commit ref is kept" || bad "a detached run''s commit ref is kept"',
        'git -C "$S" rev-parse --verify --quiet refs/heads/camel-baseline-abc123def456 >/dev/null && pass "a baseline checkout''s commit ref is kept" || bad "a baseline checkout''s commit ref is kept"',
        'git -C "$S" rev-parse --verify --quiet refs/heads/young-unknown >/dev/null && pass "a ref written inside the grace period is kept" || bad "a ref written inside the grace period is kept"',
        'case "$out" in *"staging refs: 5, removed 1"*) pass "the sweep reports both counts";; *) bad "the sweep reports both counts" "$out";; esac',
        '[ "$removed1" = 1 ] && pass "the reclaim is reported to the caller" || bad "the reclaim is reported to the caller" "removed=$removed1"',
        'cleanup_staging_refs "$S" "live-one develop" "1" "360" > "$O/refs2.txt" 2>&1',
        'removed2=$staging_refs_removed',
        'git -C "$S" rev-parse --verify --quiet refs/heads/live-one >/dev/null && pass "a second sweep still keeps it" || bad "a second sweep still keeps it"',
        '[ "$removed2" = 0 ] && pass "a second sweep removes nothing" || bad "a second sweep removes nothing" "removed=$removed2"',
        '# A branch list that could not be read is not a list of no branches: nothing may go.',
        'git -C "$S" update-ref refs/heads/gone-two "$c1"',
        'touch -d "8 hours ago" "$S/refs/heads/gone-two"',
        'cleanup_staging_refs "$S" "live-one" "0" "360" > "$O/refs3.txt" 2>&1',
        'removed3=$staging_refs_removed',
        'out=$(cat "$O/refs3.txt")',
        'git -C "$S" rev-parse --verify --quiet refs/heads/gone-two >/dev/null && pass "a failed branch reading removes nothing" || bad "a failed branch reading removes nothing" "$out"',
        'case "$out" in *"could not say which branches exist"*) pass "a failed branch reading says why";; *) bad "a failed branch reading says why" "$out";; esac',
        '[ "$removed3" = 0 ] && pass "a failed branch reading reports no reclaim" || bad "a failed branch reading reports no reclaim" "removed=$removed3"',
'',
'# --- the reclaim pass: what it may remove, and what it must never remove ---------',
'# The fixtures the sweep above left are reused where they answer the same question: busy-c holds a',
'# lock, probe-f has a process inside, stray-g has no record, and live-a is the checkout a run would',
'# name as its own.',
'mk idle-h; mkrec idle-h',
'mk young-i; mkrec young-i; touch "$T/young-i/file"',
'mk merge-seat-1; mkrec merge-seat-1',
'out=$(reclaim_idle_checkouts "$T" 360 live-a False 2>&1)',
'[ -d "$T/idle-h" ] && bad "the reclaim removes a checkout no run has used for six hours" "$out" || pass "the reclaim removes a checkout no run has used for six hours"',
'[ -d "$T/young-i" ] && pass "the reclaim keeps a checkout written minutes ago" || bad "the reclaim keeps a checkout written minutes ago" "$out"',
'[ -d "$T/merge-seat-1" ] && pass "the reclaim keeps a merge seat checkout" || bad "the reclaim keeps a merge seat checkout" "$out"',
'[ -d "$T/live-a" ] && pass "the reclaim keeps the run own checkout" || bad "the reclaim keeps the run own checkout" "$out"',
'[ -d "$T/busy-c" ] && pass "the reclaim keeps a checkout whose lock is held" || bad "the reclaim keeps a checkout whose lock is held" "$out"',
'[ -d "$T/probe-f" ] && pass "the reclaim keeps a checkout a process is inside" || bad "the reclaim keeps a checkout a process is inside" "$out"',
'[ -d "$T/stray-g" ] && pass "the reclaim keeps a directory with no creation record" || bad "the reclaim keeps a directory with no creation record" "$out"',
'[ ! -f "$T/.records/idle-h" ] && pass "the reclaim drops the record of what it removed" || bad "the reclaim drops the record of what it removed" "$out"',
'grep -q "idle_minutes=360" "$T/.records/cleanup.log" 2>/dev/null && pass "the reclaim writes one log line per removal" || bad "the reclaim writes one log line per removal" "$out"',
'mk dry-k; mkrec dry-k; mk dry-l; mkrec dry-l',
'out=$(reclaim_idle_checkouts "$T" 240 "" True 2>&1)',
'[ -d "$T/dry-k" ] && [ -d "$T/dry-l" ] && pass "a dry run removes nothing" || bad "a dry run removes nothing" "$out"',
'case "$out" in *"would reclaim 2 tree(s)"*) pass "a dry run says how many trees and how much";; *) bad "a dry run says how many trees and how much" "$out";; esac',
'[ -f "$T/.records/dry-k" ] && pass "a dry run keeps the records it would have dropped" || bad "a dry run keeps the records it would have dropped" "$out"','',
'# --- the readings reclaim: two rules, and the one that must refuse to run ---------',
'# A reading is a run directory of the archive. The old one nothing points at goes whole; the one a map',
'# points at keeps its reading and loses the file that is larger than a megabyte and older than the',
'# retention (two days, the same number `reclaim-runs.sh` judges finished records by), because that shape',
'# is a trace, a dump or a core file rather than the run''s own output.',
'# The fixtures date the FILES and leave every directory''s mtime at "now", which is what the archive',
'# looks like: a reading is written into its directory, so the directory is always as new as the copy',
'# that put it there. A fixture that dated the directories too would pass while the shipped rule could',
'# never fire -- which is exactly what the first dry run against the real archive showed.',
'mkdir -p "$T/.readings"',
'mkrd() { mkdir -p "$T/.readings/$1"; echo x > "$T/.readings/$1/f"; touch -d "10 days ago" "$T/.readings/$1/f"; }',
'mkrd old-unref',
'mkrd old-ref',
'mkdir -p "$T/.readings/old-ref/plan"; printf ''{"summary":{"fail":0,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/.readings/old-ref/plan/summary.json"',
'touch -d "10 days ago" "$T/.readings/old-ref/plan/summary.json"',
'head -c 2000000 /dev/zero > "$T/.readings/old-ref/big.bin"; touch -d "10 days ago" "$T/.readings/old-ref/big.bin"',
'echo small > "$T/.readings/old-ref/small.csv"; touch -d "10 days ago" "$T/.readings/old-ref/small.csv"',
'mkrd fresh-unref; echo y > "$T/.readings/fresh-unref/g"',
'mkdir -p "$T/.readings/20261201_010101_999999_empty/x"; touch -d "10 days ago" "$T/.readings/20261201_010101_999999_empty/x"',
'out=$(reclaim_readings "$T/.readings" "old-ref" 1 2 True "$T/.records" 2>&1)',
'[ -d "$T/.readings/old-unref" ] && pass "a dry run keeps the unreferenced reading" || bad "a dry run keeps the unreferenced reading" "$out"',
'[ -f "$T/.readings/old-ref/big.bin" ] && pass "a dry run keeps the large file" || bad "a dry run keeps the large file" "$out"',
'case "$out" in *"would reclaim 1 whole director"*) pass "a dry run counts the directory it would take";; *) bad "a dry run counts the directory it would take" "$out";; esac',
'case "$out" in *"and 1 large file"*) pass "a dry run counts the large file it would take";; *) bad "a dry run counts the large file it would take" "$out";; esac',
'[ -d "$T/.readings/20261201_010101_999999_empty" ] && pass "a run directory holding no file is kept, not taken as empty of readings" || bad "a run directory holding no file is kept" "$out"',
'out=$(reclaim_readings "$T/.readings" "old-ref" 1 2 False "$T/.records" 2>&1)',
'[ -d "$T/.readings/old-unref" ] && bad "the unreferenced old reading goes" "$out" || pass "the unreferenced old reading goes"',
'[ -d "$T/.readings/old-ref" ] && pass "a referenced reading stays" || bad "a referenced reading stays" "$out"',
'[ -f "$T/.readings/old-ref/big.bin" ] && bad "the large file in a referenced reading goes" "$out" || pass "the large file in a referenced reading goes"',
'[ -f "$T/.readings/old-ref/small.csv" ] && pass "the small file in it stays" || bad "the small file in it stays" "$out"',
'[ -f "$T/.readings/old-ref/plan/summary.json" ] && pass "a referenced successful reading keeps its summary" || bad "a referenced successful reading keeps its summary" "$out"',
'[ -d "$T/.readings/fresh-unref" ] && pass "a reading whose contents are younger than the retention stays" || bad "a reading younger than the retention stays" "$out"',
'[ ! -d "$T/.readings/.records" ] && pass "the log does not live inside the archive" || bad "the log does not live inside the archive" "$out"',
'grep -q "kind=readings-unreferenced" "$T/.records/cleanup.log" && pass "the reading removal is logged" || bad "the reading removal is logged" "$out"',
'unref=$(reclaim_readings "$T/.readings" "old-ref" 0 2 True "$T/.records" 2>&1)',
'case "$unref" in *"would reclaim 0 whole director"*) pass "an unreadable map reclaims no directory";; *) bad "an unreadable map reclaims no directory" "$unref";; esac','',
'# --- a failure is kept whole, and the cap trims only referenced successes ------------',
'# The report/paper/known map is what protects a whole reading. Inside a cited reading the cap may',
'# strip a success to its summary and durations; a failure is the evidence of the failure and stays.',
'mkdir -p "$T/.readings-fail/old-fail"; head -c 2000000 /dev/zero > "$T/.readings-fail/old-fail/big.bin"',
'printf ''{"summary":{"fail":2,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/.readings-fail/old-fail/plan-summary.sent"',
'touch -d "10 days ago" "$T/.readings-fail/old-fail/big.bin" "$T/.readings-fail/old-fail/plan-summary.sent"',
'out=$(reclaim_readings "$T/.readings-fail" "old-fail" 1 2 False "$T/.records" 2>&1)',
'[ -d "$T/.readings-fail/old-fail" ] && pass "a referenced failure stays whole" || bad "a referenced failure stays whole" "$out"',
'[ -f "$T/.readings-fail/old-fail/big.bin" ] && pass "the large file of a referenced failure is kept" || bad "the large file of a referenced failure is kept" "$out"','',
'mkdir -p "$T/.readings-cap/cap-old" "$T/.readings-cap/cap-mid" "$T/.readings-cap/cap-new" "$T/.readings-cap/cap-ref"',
'for d in cap-old cap-mid cap-new cap-ref; do head -c 2000000 /dev/zero > "$T/.readings-cap/$d/blob"; done',
'touch -d "5 days ago" "$T/.readings-cap/cap-old/blob" "$T/.readings-cap/cap-mid/blob"',
'touch -d "1 hour ago" "$T/.readings-cap/cap-new/blob"; touch -d "6 days ago" "$T/.readings-cap/cap-ref/blob"',
'out=$(readings_cap "$T/.readings-cap" "cap-ref" 1 False "$T/.records" 5 "" 2>&1)',
'[ ! -d "$T/.readings-cap/cap-old" ] && pass "the cap lets go of the oldest unread whole directory first" || bad "the cap lets go of the oldest unread whole directory first" "$out"',
'[ ! -d "$T/.readings-cap/cap-mid" ] && pass "the cap goes on to the next oldest unread directory" || bad "the cap goes on to the next oldest unread directory" "$out"',
'[ -d "$T/.readings-cap/cap-new" ] && pass "the cap stops when the remaining readings fit" || bad "the cap stops when the remaining readings fit" "$out"',
'[ -d "$T/.readings-cap/cap-ref" ] && pass "the cap never takes a referenced directory whole" || bad "the cap never takes a referenced directory whole" "$out"','',
'[ -f "$T/.records/readings-removals.tsv" ] && grep -q "name=cap-old" "$T/.records/readings-removals.tsv" && grep -q "name=cap-mid" "$T/.records/readings-removals.tsv" && pass "the cap writes a name to the removal list before it goes" || bad "the cap writes a name to the removal list before it goes" "$out"','',
'mkdir -p "$T/.readings-dry/keep-a" "$T/.readings-dry/keep-b"',
'head -c 2000000 /dev/zero > "$T/.readings-dry/keep-a/blob"; head -c 2000000 /dev/zero > "$T/.readings-dry/keep-b/blob"',
'touch -d "1 day ago" "$T/.readings-dry/keep-a/blob" "$T/.readings-dry/keep-b/blob"',
'before_dry=$(find "$T/.readings-dry" -mindepth 1 -maxdepth 1 -type d | wc -l)',
'out=$(readings_cap "$T/.readings-dry" "" 1 True "$T/.records-dry" 1 "" 2>&1)',
'after_dry=$(find "$T/.readings-dry" -mindepth 1 -maxdepth 1 -type d | wc -l)',
'[ "$before_dry" = "$after_dry" ] && [ "$before_dry" -gt 0 ] && pass "a dry cap lists a candidate but removes nothing" || bad "a dry cap lists a candidate but removes nothing" "$out"','',
'[ ! -f "$T/.records-dry/readings-removals.tsv" ] && pass "a dry cap writes no removal list" || bad "a dry cap writes no removal list" "$out"','',
'mkdir -p "$T/.readings-trim/trim-ref/plan"',
'printf ''{"summary":{"fail":0,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/.readings-trim/trim-ref/plan-summary.sent"',
'echo ''{"seconds":1}'' > "$T/.readings-trim/trim-ref/test_timings.json"; echo ''{"run":"ok"}'' > "$T/.readings-trim/trim-ref/plan/summary.json"',
'head -c 2000000 /dev/zero > "$T/.readings-trim/trim-ref/big.bin"; touch -d "10 days ago" "$T/.readings-trim/trim-ref/big.bin"',
'out=$(readings_cap "$T/.readings-trim" "trim-ref" 1 False "$T/.records" 1 "" 2>&1)',
'[ ! -f "$T/.readings-trim/trim-ref/big.bin" ] && pass "the cap trims a referenced success of its large output" || bad "the cap trims a referenced success of its large output" "$out"',
'[ -f "$T/.readings-trim/trim-ref/plan-summary.sent" ] && [ -f "$T/.readings-trim/trim-ref/test_timings.json" ] && [ -f "$T/.readings-trim/trim-ref/plan/summary.json" ] && pass "a trimmed success keeps its summary and durations" || bad "a trimmed success keeps its summary and durations" "$out"','',
'mkdir -p "$T/.readings-failcap/full-fail"; head -c 2000000 /dev/zero > "$T/.readings-failcap/full-fail/big.bin"',
'printf ''{"summary":{"fail":3,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/.readings-failcap/full-fail/plan-summary.sent"',
'out=$(readings_cap "$T/.readings-failcap" "full-fail" 1 False "$T/.records" 1 "" 2>&1)',
'[ -d "$T/.readings-failcap/full-fail" ] && pass "the cap keeps a referenced failure directory" || bad "the cap keeps a referenced failure directory" "$out"',
'[ -f "$T/.readings-failcap/full-fail/big.bin" ] && pass "the cap keeps a referenced failure whole" || bad "the cap keeps a referenced failure whole" "$out"','',
'mkdir -p "$T/.readings-untrusted/uncited"; head -c 2000000 /dev/zero > "$T/.readings-untrusted/uncited/blob"',
'out=$(readings_cap "$T/.readings-untrusted" "" 0 False "$T/.records" 1 "" 2>&1)',
'[ -d "$T/.readings-untrusted/uncited" ] && pass "an unreadable map lets the cap take nothing" || bad "an unreadable map lets the cap take nothing" "$out"','',
'mkdir -p "$T/.readings-young/just-ended" "$T/.readings-young/yesterday" "$T/.readings-young/just-started/plan"',
'for d in just-ended yesterday; do head -c 2000000 /dev/zero > "$T/.readings-young/$d/blob"; done',
'touch -d "20 minutes ago" "$T/.readings-young/just-ended/blob"; touch -d "1 day ago" "$T/.readings-young/yesterday/blob"',
'out=$(readings_cap "$T/.readings-young" "" 1 False "$T/.records" 1 "another-run" 2>&1)',
'[ -d "$T/.readings-young/just-ended" ] && pass "a run that ended minutes ago is not a cap candidate for another run" || bad "a run that ended minutes ago is not a cap candidate for another run" "$out"',
'[ -d "$T/.readings-young/just-started" ] && pass "a run that has made its directory and written nothing yet is not a cap candidate" || bad "a run that has made its directory and written nothing yet is not a cap candidate" "$out"',
'[ ! -d "$T/.readings-young/yesterday" ] && pass "an older run goes in its place" || bad "an older run goes in its place" "$out"',
'case "$out" in *"remains over"*) pass "an archive young runs hold over the cap says so";; *) bad "an archive young runs hold over the cap says so" "$out";; esac','',
'mkdir -p "$T/.readings-current/current-run"; head -c 2000000 /dev/zero > "$T/.readings-current/current-run/blob"; touch -d "1 day ago" "$T/.readings-current/current-run/blob"',
'out=$(readings_cap "$T/.readings-current" "" 1 False "$T/.records" 1 "current-run" 2>&1)',
'[ -d "$T/.readings-current/current-run" ] && pass "the run being saved is not a cap candidate" || bad "the run being saved is not a cap candidate" "$out"','',
'# --- nesting: a run directory inside a run directory is a unit of its own ----------',
'# What -Clean saves is the checkout''s whole log tree, so one reading holds run directories of its own.',
'# Judged as one subtree, one young file anywhere below hides every old run in it (that is what this did',
'# before, with a week of retention, and it reclaimed nothing); judged per run directory, the',
'# old one goes and the young one stays -- and a young nested run is never torn out of its parent.',
'# The two run directories below keep the mtime the copy gave them, which is now: what makes them old is',
'# the files inside them, and that is the point of the rule.',
'mkdir -p "$T/.readings/young-parent/20261207_010101_111111_one/late"',
'echo x > "$T/.readings/young-parent/20261207_010101_111111_one/late/f"',
'touch -d "10 days ago" "$T/.readings/young-parent/20261207_010101_111111_one/late/f"',
'echo now > "$T/.readings/young-parent/now"',
'mkdir -p "$T/.readings/old-parent/20261208_010101_222222_two/late"',
'echo x > "$T/.readings/old-parent/20261208_010101_222222_two/late/f"',
'echo now > "$T/.readings/old-parent/20261208_010101_222222_two/late/now"',
'out=$(reclaim_readings "$T/.readings" "" 1 2 False "$T/.records" 2>&1)',
'[ -d "$T/.readings/young-parent" ] && pass "a young parent stays" || bad "a young parent stays" "$out"',
'[ ! -d "$T/.readings/young-parent/20261207_010101_111111_one" ] && pass "an old run directory nested in a young one is reclaimed on its own" || bad "an old run directory nested in a young one is reclaimed on its own" "$out"',
'[ -d "$T/.readings/old-parent" ] && pass "a young run nested in an old one keeps its parent instead of the parent being torn in half" || bad "a young nested run keeps its parent" "$out"',
'[ -d "$T/.readings/old-parent/20261208_010101_222222_two" ] && pass "the young nested run itself stays" || bad "the young nested run itself stays" "$out"',
'grep -q "depth=2" "$T/.records/cleanup.log" && pass "the log says how deep the removal was" || bad "the log says how deep the removal was" "$out"','',
'# --- a nested run inside a reading the map names is part of that reading ----------',
'# It is kept even when all of its own files are old: taking it out would tear the cited reading in half,',
'# which is the same reason a `<pid>-<date>` save is not a unit of its own.',
'mkdir -p "$T/.readings/cited-reading/20261203_010101_444444_old3/late"',
'echo x > "$T/.readings/cited-reading/20261203_010101_444444_old3/late/f"',
'touch -d "10 days ago" "$T/.readings/cited-reading/20261203_010101_444444_old3/late/f"',
'out=$(reclaim_readings "$T/.readings" "cited-reading" 1 2 False "$T/.records" 2>&1)',
'[ -d "$T/.readings/cited-reading/20261203_010101_444444_old3" ] && pass "an old run inside a cited reading stays, rather than being taken out of it" || bad "an old run inside a cited reading stays" "$out"','',
'# --- the same archive twice: the second pass has nothing left to take -------------',
'mkdir -p "$T/.readings2/20261201_010101_333333_old/x"',
'echo x > "$T/.readings2/20261201_010101_333333_old/x/f"',
'touch -d "10 days ago" "$T/.readings2/20261201_010101_333333_old/x/f"',
'out=$(reclaim_readings "$T/.readings2" "" 1 2 False "$T/.records" 2>&1)',
'case "$out" in *"reclaimed 1 director"*) pass "the first pass reclaims the old run";; *) bad "the first pass reclaims the old run" "$out";; esac',
'out=$(reclaim_readings "$T/.readings2" "" 1 2 False "$T/.records" 2>&1)',
'case "$out" in *"reclaimed 0 director"*) pass "a second pass over the same archive reclaims nothing";; *) bad "a second pass over the same archive reclaims nothing" "$out";; esac','',
'# A .removing-* directory (cap housekeeping, renamed away before removal) is not a reading: the',
'# reclaim does not judge or count it, nor a run directory nested inside it.',
'mkdir -p "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old"',
'echo x > "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old/f"',
'touch -d "10 days ago" "$T/.readings-rm3/.removing-orphan" "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old" "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old/f"',
'out=$(reclaim_readings "$T/.readings-rm3" "" 1 2 False "$T/.records" 2>&1)',
'[ -d "$T/.readings-rm3/.removing-orphan" ] && [ -d "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old" ] && [ -f "$T/.readings-rm3/.removing-orphan/20261201_010101_333333_old/f" ] && pass "a .removing-* directory and a run nested in it are left alone by the reclaim" || bad "a .removing-* directory and a run nested in it are left alone by the reclaim" "$out"',
'case "$out" in *"reclaimed 0 director"*) pass "the reclaim does not count a .removing-* directory";; *) bad "the reclaim does not count a .removing-* directory" "$out";; esac','',
'# --- the backfill: a record for what predates the rule that writes one ------------',
'mkdir -p "$T/bf-x"; echo x > "$T/bf-x/f"; echo "gitdir: x" > "$T/bf-x/.git"',
'mkdir -p "$T/bf-list" "$T/bf-old"; echo x > "$T/bf-list/f"; printf "backfill\tt\tx\n" > "$T/.records/bf-old"',
'mkdir -p "$T/bf-y"; echo x > "$T/bf-y/f"; mkrec bf-y',
'out=$(backfill_records "$T" 2>&1)',
'[ -f "$T/.records/bf-x" ] && pass "the backfill writes a record for a checkout that had none" || bad "the backfill writes a record for a checkout that had none" "$out"',
'[ "$(cut -f1 "$T/.records/bf-y")" = "test-run" ] && pass "the backfill leaves an existing record alone" || bad "the backfill leaves an existing record alone" "$out"',
'grep -q "kind=record-backfill" "$T/.records/cleanup.log" && pass "the backfill logs what it wrote" || bad "the backfill logs what it wrote" "$out"',
'[ ! -f "$T/.records/bf-list" ] && pass "a directory that is no git checkout gets no record" || bad "a directory that is no git checkout gets no record" "$out"',
'[ ! -f "$T/.records/bf-old" ] && [ -d "$T/bf-old" ] && pass "a backfilled record of a directory that is no git checkout is withdrawn" || bad "a backfilled record of a directory that is no git checkout is withdrawn" "$out"'
        '',
        '# --- the checkout test/results count against the same cap -----------------------',
        '# A checkout keeps a run directory of its own and the archive keeps the copy saved from it:',
        '# the copy goes first (no reading is lost), then a run the archive has no copy of goes only',
        '# when nothing cites it, oldest last write first and outside the young bound, and a checkout',
        '# a run holds is not looked at. The archive copy is a referenced success, so the cap trims its',
        '# old output rather than packing it (a referenced failure this old would be packed and the',
        '# directory would not stay -- the packing rule has its own fixture below).',
        'mkdir -p "$T/.readings-cx/20261220_010101_555555_cc1" "$T/.readings-cx/arch-old" "$T/co-a/test/results/log/20261220_010101_555555_cc1" "$T/co-a/test/results/log/20261218_010101_555555_uu1" "$T/co-a/test/results/log/20261217_010101_555555_rr1" "$T/co-a/test/results/log/20261219_010101_555555_yy1" "$T/co-b/test/results/log/20261216_010101_555555_ll1"',
        'head -c 2000000 /dev/zero > "$T/.readings-cx/20261220_010101_555555_cc1/blob"; head -c 2000000 /dev/zero > "$T/.readings-cx/arch-old/blob"',
        'printf ''{"summary":{"fail":0,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/.readings-cx/20261220_010101_555555_cc1/plan-summary.sent"',
        'for r in 20261220_010101_555555_cc1 20261218_010101_555555_uu1 20261217_010101_555555_rr1; do head -c 2000000 /dev/zero > "$T/co-a/test/results/log/$r/blob"; done',
        'head -c 2000000 /dev/zero > "$T/co-a/test/results/log/20261219_010101_555555_yy1/blob"; head -c 2000000 /dev/zero > "$T/co-b/test/results/log/20261216_010101_555555_ll1/blob"',
        'touch -d "10 days ago" "$T/.readings-cx/20261220_010101_555555_cc1" "$T/.readings-cx/20261220_010101_555555_cc1/blob" "$T/.readings-cx/20261220_010101_555555_cc1/plan-summary.sent" "$T/.readings-cx/arch-old" "$T/.readings-cx/arch-old/blob"',
        'for r in 20261218_010101_555555_uu1 20261217_010101_555555_rr1; do touch -d "6 days ago" "$T/co-a/test/results/log/$r" "$T/co-a/test/results/log/$r/blob"; done',
        'touch -d "10 days ago" "$T/co-a/test/results/log/20261220_010101_555555_cc1" "$T/co-a/test/results/log/20261220_010101_555555_cc1/blob"',
        'touch -d "20 minutes ago" "$T/co-a/test/results/log/20261219_010101_555555_yy1/blob"',
        'touch -d "6 days ago" "$T/co-b/test/results/log/20261216_010101_555555_ll1" "$T/co-b/test/results/log/20261216_010101_555555_ll1/blob"',
        'lockb="/tmp/camel-tree-$(printf "%s" "$T/co-b" | cksum | cut -d" " -f1).lock"',
        'exec 11>>"$lockb"; flock 11',
        'out=$(readings_cap "$T/.readings-cx" "20261220_010101_555555_cc1 20261217_010101_555555_rr1" 1 False "$T/.records" 5 "" 2>&1)',
        'exec 11>&-; rm -f "$lockb"',
        '[ ! -d "$T/co-a/test/results/log/20261220_010101_555555_cc1" ] && [ -d "$T/.readings-cx/20261220_010101_555555_cc1" ] && pass "a checkout copy the archive holds goes first and the archive copy stays" || bad "a checkout copy the archive holds goes first and the archive copy stays" "$out"',
        '[ ! -d "$T/co-a/test/results/log/20261218_010101_555555_uu1" ] && pass "a checkout run the archive has no copy of and nothing cites goes at the cap" || bad "a checkout run the archive has no copy of and nothing cites goes at the cap" "$out"',
        '[ -d "$T/co-a/test/results/log/20261217_010101_555555_rr1" ] && pass "a cited checkout run with no archive copy stays" || bad "a cited checkout run with no archive copy stays" "$out"',
        '[ -d "$T/co-a/test/results/log/20261219_010101_555555_yy1" ] && pass "a checkout run written within the young bound stays" || bad "a checkout run written within the young bound stays" "$out"',
        '[ -d "$T/co-b/test/results/log/20261216_010101_555555_ll1" ] && pass "a checkout a run holds is not looked at" || bad "a checkout a run holds is not looked at" "$out"',
        '[ ! -d "$T/.readings-cx/arch-old" ] && pass "the archive side still gives up its own old unreferenced directory" || bad "the archive side still gives up its own old unreferenced directory" "$out"',
        'grep -q "kind=checkout-results-copy" "$T/.records/readings-removals.tsv" && grep -q "kind=checkout-results-unique" "$T/.records/readings-removals.tsv" && pass "both checkout removals are written down before they happen" || bad "both checkout removals are written down before they happen" "$out"',
        'case "$out" in *"checkout test results: 2 run"*) pass "the cap says how many checkout runs it took";; *) bad "the cap says how many checkout runs it took" "$out";; esac',
        '',
        '# --- packing: a referenced failure older than a day is packed whole under pressure ------',
        '# A referenced failure is the evidence of its failure: neither trimmed nor removed. When the',
        '# archive is still over the cap after the whole directories and the trims, the largest such run',
        '# (referenced, not successful, last written over a day ago) is packed into <run>.tar.gz. The',
        '# pack is written as <run>.tar.gz.partial while the writer holds /tmp/camel-pack-<cksum>.lock;',
        '# the directory entry count must equal the pack entry count, and tar --compare -zf must find',
        '# the packed content equal to the directory. Only then is the marked record (<run>.tar.gz.size,',
        '# third column packed=1) written, and only then is the .partial renamed to the final name: a',
        '# final name always comes with its mark. The directory is renamed in one step to .removing-<run>',
        '# and removed from there, so a reader never sees half a directory and asks <run> (gone) then',
        '# <run>.tar.gz; it ignores .removing-*. The pack counts in the cap through its marked record',
        '# (the reclaim takes only marked packs). The next cap finishes a .removing-<run> only against',
        '# its marked pack, and a marked pack beside a complete directory the same way; an unmarked pack',
        '# beside a directory (it may be an old whole-run pack) is left alone with the directory and only',
        '# named. Largest first, one at a time, stopping as soon as the total fits or the 120 s time',
        '# budget of one cap runs out before the next pack would start. A run written within the day is',
        '# never packed; a referenced success is trimmed; a legacy .keep copy is left alone. These',
        '# roots live under $T/pw/ so that the cap, which counts the checkout runs beside a readings',
        '# root, does not pick up the co-a/co-b fixtures above.',
        'mkdir -p "$T/pw" "$T/pw/.readings-pack"',
        'pkmk() { mkdir -p "$T/pw/.readings-pack/$1"; head -c "$2" /dev/zero > "$T/pw/.readings-pack/$1/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-pack/$1/plan-summary.sent"; }',
        'pkmk 20261201_010101_111111_pk1 2000000',
        'pkmk 20261202_010101_222222_pk2 1500000',
        'pkmk 20261203_010101_333333_pk3 1000000',
        'pkmk 20261204_010101_444444_young 2000000',
        'mkdir -p "$T/pw/.readings-pack/20261205_010101_555555_unref"; head -c 2000000 /dev/zero > "$T/pw/.readings-pack/20261205_010101_555555_unref/blob"',
        'mkdir -p "$T/pw/.readings-pack/20261206_010101_666666_succ"; head -c 2000000 /dev/zero > "$T/pw/.readings-pack/20261206_010101_666666_succ/blob"; printf ''{"summary":{"fail":0,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-pack/20261206_010101_666666_succ/plan-summary.sent"',
        'mkdir -p "$T/pw/.readings-pack/20261207_010101_777777_keep.keep"; head -c 2000000 /dev/zero > "$T/pw/.readings-pack/20261207_010101_777777_keep.keep/blob"; printf "2000\t4102444800\n" > "$T/pw/.readings-pack/20261207_010101_777777_keep.keep.size"',
        'find "$T/pw/.readings-pack/20261201_010101_111111_pk1" "$T/pw/.readings-pack/20261202_010101_222222_pk2" "$T/pw/.readings-pack/20261203_010101_333333_pk3" "$T/pw/.readings-pack/20261205_010101_555555_unref" "$T/pw/.readings-pack/20261206_010101_666666_succ" -exec touch -d "5 days ago" {} +',
        'touch -d "1 hour ago" "$T/pw/.readings-pack/20261204_010101_444444_young/blob"',
        'out=$(readings_cap "$T/pw/.readings-pack" "20261201_010101_111111_pk1 20261202_010101_222222_pk2 20261203_010101_333333_pk3 20261204_010101_444444_young 20261206_010101_666666_succ" 1 False "$T/.records" 6 "" 2>&1)',
        '[ ! -d "$T/pw/.readings-pack/20261201_010101_111111_pk1" ] && [ -f "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz" ] && pass "the largest referenced failure older than a day is packed and its directory is gone" || bad "the largest referenced failure older than a day is packed and its directory is gone" "$out"',
        '[ ! -d "$T/pw/.readings-pack/20261202_010101_222222_pk2" ] && [ -f "$T/pw/.readings-pack/20261202_010101_222222_pk2.tar.gz" ] && pass "the next candidate is packed as well" || bad "the next candidate is packed as well" "$out"',
        '[ -d "$T/pw/.readings-pack/20261203_010101_333333_pk3" ] && [ ! -f "$T/pw/.readings-pack/20261203_010101_333333_pk3.tar.gz" ] && pass "packing stops as soon as the archive fits under the cap" || bad "packing stops as soon as the archive fits under the cap" "$out"',
        'tar -tzf "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz" > "$T/pk1-list.txt" 2>/dev/null',
        'grep -qx "20261201_010101_111111_pk1/blob" "$T/pk1-list.txt" && grep -qx "20261201_010101_111111_pk1/plan-summary.sent" "$T/pk1-list.txt" && pass "the pack holds the run tree under the run name, same as the directory did" || bad "the pack holds the run tree under the run name" "$out"',
        '[ -f "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz.size" ] && [ "$(cut -f1 "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz.size")" = "$(du -sk "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz" | cut -f1)" ] && pass "the pack size record is the cap own measure (du -k KiB)" || bad "the pack size record is the cap own measure" "$out"',
        '[ "$(cut -f3 "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz.size")" = "packed=1" ] && pass "the pack record carries the packed=1 mark" || bad "the pack record carries the packed=1 mark" "$out"',
        '! find "$T/pw/.readings-pack" -maxdepth 1 -name "*.tar.gz.partial" -print -quit 2>/dev/null | grep -q . && pass "a good pack leaves no partial pack behind" || bad "a good pack leaves no partial pack behind" "$out"',
        '! find "$T/pw/.readings-pack" -maxdepth 1 -name ".removing-*" -print -quit 2>/dev/null | grep -q . && pass "a good pack leaves no .removing directory behind" || bad "a good pack leaves no .removing directory behind" "$out"',
        'pkn=$(cut -f2 "$T/pw/.readings-pack/20261201_010101_111111_pk1.tar.gz.size"); pkage=$(( $(date +%s) - ${pkn%%.*} ))',
        '[ "$pkage" -ge 430000 ] && [ "$pkage" -le 434000 ] && pass "the pack keeps the run last-write time, not the packing time" || bad "the pack keeps the run last-write time" "age=$pkage"',
        '[ -d "$T/pw/.readings-pack/20261204_010101_444444_young" ] && [ ! -f "$T/pw/.readings-pack/20261204_010101_444444_young.tar.gz" ] && pass "a referenced failure written within the last day is kept whole, not packed" || bad "a referenced failure written within the last day is kept whole, not packed" "$out"',
        '[ -d "$T/pw/.readings-pack/20261206_010101_666666_succ" ] && [ -f "$T/pw/.readings-pack/20261206_010101_666666_succ/plan-summary.sent" ] && [ ! -f "$T/pw/.readings-pack/20261206_010101_666666_succ/blob" ] && [ ! -f "$T/pw/.readings-pack/20261206_010101_666666_succ.tar.gz" ] && pass "a referenced success is trimmed, not packed" || bad "a referenced success is trimmed, not packed" "$out"',
        '[ -d "$T/pw/.readings-pack/20261207_010101_777777_keep.keep" ] && [ ! -f "$T/pw/.readings-pack/20261207_010101_777777_keep.keep.tar.gz" ] && pass "a legacy .keep copy is neither packed nor removed at the cap" || bad "a legacy .keep copy is neither packed nor removed at the cap" "$out"',
        'grep -q "kind=readings-cap-pack.*name=20261201_010101_111111_pk1" "$T/.records/readings-removals.tsv" && grep -q "kind=readings-cap-pack.*name=20261202_010101_222222_pk2" "$T/.records/readings-removals.tsv" && ! grep -q "kind=readings-cap-pack.*name=20261203_010101_333333_pk3" "$T/.records/readings-removals.tsv" && pass "each packed run is written to the removal list before it goes, and only those" || bad "each packed run is written to the removal list" "$out"',
        'grep -q "kind=readings-cap-pack" "$T/.records/cleanup.log" && pass "the pack is logged to cleanup.log" || bad "the pack is logged to cleanup.log" "$out"',
        'case "$out" in *"packed 2 referenced failure run(s) into .tar.gz"*) pass "the cap says how many runs it packed";; *) bad "the cap says how many runs it packed" "$out";; esac',
        '[ ! -f "$T/pw/.readings-pack/20261201_010101_111111_pk1.size" ] && [ ! -f "$T/pw/.readings-pack/20261202_010101_222222_pk2.size" ] && pass "the directory size record goes with the directory it measured" || bad "the directory size record goes with the directory" "$out"',
        'out2=$(readings_cap "$T/pw/.readings-pack" "20261201_010101_111111_pk1 20261202_010101_222222_pk2 20261203_010101_333333_pk3 20261204_010101_444444_young 20261206_010101_666666_succ" 1 False "$T/.records" 6 "" 2>&1)',
        '[ ! -f "$T/pw/.readings-pack/20261203_010101_333333_pk3.tar.gz" ] && pass "a second cap that finds the archive under the limit packs nothing" || bad "a second cap that finds the archive under the limit packs nothing" "$out2"',
        '',
        '# a referenced failure under the cap is not packed at all',
        'mkdir -p "$T/pw/.readings-under/ref-fail"; head -c 100000 /dev/zero > "$T/pw/.readings-under/ref-fail/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-under/ref-fail/plan-summary.sent"; touch -d "5 days ago" "$T/pw/.readings-under/ref-fail/plan-summary.sent" "$T/pw/.readings-under/ref-fail/blob"',
        'out=$(readings_cap "$T/pw/.readings-under" "ref-fail" 1 False "$T/.records" 50 "" 2>&1)',
        '[ -d "$T/pw/.readings-under/ref-fail" ] && [ ! -f "$T/pw/.readings-under/ref-fail.tar.gz" ] && pass "a referenced failure the archive has room for is left whole" || bad "a referenced failure the archive has room for is left whole" "$out"',
        '',
        '# A pack whose entry count does not match its directory is dropped before any content check:',
        '# the tar wrapper leaves one entry out of the archive it writes. The original stays; no final',
        '# pack, partial or record is left. A pack whose entry count matches but whose content',
        '# tar --compare finds different is dropped the same way (a wrapper makes --compare fail).',
        'mkdir -p "$T/wrapbin"',
        'cat > "$T/wrapbin/tar" <<''WRAP''',
        '#!/bin/bash',
        'rt="${CAMEL_REAL_TAR:-/usr/bin/tar}"',
        'if [ "$1" = "-czf" ] && [ "${CAMEL_TEST_SHORT_PACK:-}" = 1 ]; then exec "$rt" -czf "$2" --exclude=blob -C "$4" "$5"; fi',
        'if [ "$1" = "-czf" ] && [ "${CAMEL_TEST_SLOW_PACK:-}" = 1 ]; then sleep 2; fi',
        'if [ "$1" = "--compare" ] && [ "${CAMEL_TEST_BAD_COMPARE:-}" = 1 ]; then exit 1; fi',
        'exec "$rt" "$@"',
        'WRAP',
        'chmod +x "$T/wrapbin/tar"',
        'real_tar=$(command -v tar)',
        'mkdir -p "$T/pw/.readings-bad/ref-fail-bad"; head -c 2000000 /dev/zero > "$T/pw/.readings-bad/ref-fail-bad/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-bad/ref-fail-bad/plan-summary.sent"',
        'find "$T/pw/.readings-bad/ref-fail-bad" -exec touch -d "5 days ago" {} +',
        'out=$(CAMEL_REAL_TAR="$real_tar" CAMEL_TEST_SHORT_PACK=1 PATH="$T/wrapbin:$PATH" readings_cap "$T/pw/.readings-bad" "ref-fail-bad" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pw/.readings-bad/ref-fail-bad" ] && [ -f "$T/pw/.readings-bad/ref-fail-bad/blob" ] && [ -f "$T/pw/.readings-bad/ref-fail-bad/plan-summary.sent" ] && pass "a pack that leaves an entry out is dropped and the original directory stays whole" || bad "a pack that leaves an entry out is dropped and the original directory stays whole" "$out"',
        '[ ! -f "$T/pw/.readings-bad/ref-fail-bad.tar.gz" ] && [ ! -f "$T/pw/.readings-bad/ref-fail-bad.tar.gz.partial" ] && [ ! -f "$T/pw/.readings-bad/ref-fail-bad.tar.gz.size" ] && pass "the short pack is dropped, with no partial and no record" || bad "the short pack is dropped, with no partial and no record" "$out"',
        'case "$out" in *"failed its check (the pack holds 2 entries, the directory has 3)"*"original directory is kept"*) pass "the cap says the pack holds fewer entries than the directory and kept the directory";; *) bad "the cap says the pack holds fewer entries than the directory and kept the directory" "$out";; esac',
        '! grep -q "ref-fail-bad" "$T/.records/cleanup.log" && pass "a short pack is not logged as packed" || bad "a short pack is not logged as packed" "$out"',
        '! grep -q "ref-fail-bad" "$T/.records/readings-removals.tsv" && pass "a short pack is not written to the removal list" || bad "a short pack is not written to the removal list" "$out"',
        '',
        '# A pack whose entry count matches but whose content tar --compare finds different is dropped',
        '# and the original stays: the wrapper makes only --compare fail, so the entry count passes first.',
        'mkdir -p "$T/pw/.readings-rb/ref-fail-rb"; head -c 2000000 /dev/zero > "$T/pw/.readings-rb/ref-fail-rb/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-rb/ref-fail-rb/plan-summary.sent"',
        'find "$T/pw/.readings-rb/ref-fail-rb" -exec touch -d "5 days ago" {} +',
        'out=$(CAMEL_REAL_TAR="$real_tar" CAMEL_TEST_BAD_COMPARE=1 PATH="$T/wrapbin:$PATH" readings_cap "$T/pw/.readings-rb" "ref-fail-rb" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pw/.readings-rb/ref-fail-rb" ] && [ -f "$T/pw/.readings-rb/ref-fail-rb/blob" ] && pass "a pack whose content tar --compare finds different is dropped and the original directory stays" || bad "a pack whose content tar --compare finds different is dropped and the original directory stays" "$out"',
        '[ ! -f "$T/pw/.readings-rb/ref-fail-rb.tar.gz" ] && [ ! -f "$T/pw/.readings-rb/ref-fail-rb.tar.gz.partial" ] && [ ! -f "$T/pw/.readings-rb/ref-fail-rb.tar.gz.size" ] && pass "the pack that failed --compare is dropped, with no partial and no record" || bad "the pack that failed --compare is dropped, with no partial and no record" "$out"',
        'case "$out" in *"failed its check (tar --compare"*"original directory is kept"*) pass "the cap says tar --compare found the pack different and kept the directory";; *) bad "the cap says tar --compare found the pack different and kept the directory" "$out";; esac',
        '! grep -q "ref-fail-rb" "$T/.records/cleanup.log" && ! grep -q "ref-fail-rb" "$T/.records/readings-removals.tsv" && pass "a compare failure is not logged or listed as packed" || bad "a compare failure is not logged or listed as packed" "$out"',
        '',
        '# A .partial left by a cap that died (its flock lock is free) is removed and the run is packed',
        '# again from its directory; the old naming never reaches the final name.',
        'mkdir -p "$T/pw/.readings-st/ref-fail-st"; head -c 2000000 /dev/zero > "$T/pw/.readings-st/ref-fail-st/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-st/ref-fail-st/plan-summary.sent"',
        'find "$T/pw/.readings-st/ref-fail-st" -exec touch -d "5 days ago" {} +',
        'printf "half a pack" > "$T/pw/.readings-st/ref-fail-st.tar.gz.partial"',
        'out=$(readings_cap "$T/pw/.readings-st" "ref-fail-st" 1 False "$T/.records" 1 "" 2>&1)',
        '[ ! -f "$T/pw/.readings-st/ref-fail-st.tar.gz.partial" ] && [ -f "$T/pw/.readings-st/ref-fail-st.tar.gz" ] && [ ! -d "$T/pw/.readings-st/ref-fail-st" ] && pass "a stale partial pack is removed and the run is packed again from its directory" || bad "a stale partial pack is removed and the run is packed again from its directory" "$out"',
        'case "$out" in *"removed a stale partial pack ref-fail-st.tar.gz.partial"*"packed referenced failed reading ref-fail-st"*) pass "the cap says it removed the stale partial and packed the run";; *) bad "the cap says it removed the stale partial and packed the run" "$out";; esac',
        'tar -tzf "$T/pw/.readings-st/ref-fail-st.tar.gz" > "$T/st-list.txt" 2>/dev/null',
        'grep -qx "ref-fail-st/blob" "$T/st-list.txt" && [ "$(cut -f3 "$T/pw/.readings-st/ref-fail-st.tar.gz.size")" = "packed=1" ] && pass "the repacked archive holds the run tree and carries the mark" || bad "the repacked archive holds the run tree and carries the mark" "$out"',
        '',
        '# A .partial whose flock lock is held has a live writer: it is left alone and its run is not',
        '# packed now, said in one line, and nothing is logged for it.',
        'mkdir -p "$T/pw/.readings-lv/ref-fail-lv"; head -c 2000000 /dev/zero > "$T/pw/.readings-lv/ref-fail-lv/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-lv/ref-fail-lv/plan-summary.sent"',
        'find "$T/pw/.readings-lv/ref-fail-lv" -exec touch -d "5 days ago" {} +',
        'printf "half a pack" > "$T/pw/.readings-lv/ref-fail-lv.tar.gz.partial"',
        'lockl="/tmp/camel-pack-$(printf "%s" "$T/pw/.readings-lv/ref-fail-lv.tar.gz" | cksum | cut -d" " -f1).lock"',
        'exec 13>>"$lockl"; flock 13',
        'out=$(readings_cap "$T/pw/.readings-lv" "ref-fail-lv" 1 False "$T/.records" 1 "" 2>&1)',
        'exec 13>&-; rm -f "$lockl"',
        '[ -d "$T/pw/.readings-lv/ref-fail-lv" ] && [ -f "$T/pw/.readings-lv/ref-fail-lv.tar.gz.partial" ] && [ ! -f "$T/pw/.readings-lv/ref-fail-lv.tar.gz" ] && pass "a partial whose lock is held is left alone and its directory is not packed" || bad "a partial whose lock is held is left alone and its directory is not packed" "$out"',
        'case "$out" in *"not packing ref-fail-lv: another cap is writing its pack"*) pass "the cap says another cap is writing that pack";; *) bad "the cap says another cap is writing that pack" "$out";; esac',
        '! grep -q "ref-fail-lv" "$T/.records/cleanup.log" && ! grep -q "ref-fail-lv" "$T/.records/readings-removals.tsv" && pass "a skipped live partial is not logged or listed" || bad "a skipped live partial is not logged or listed" "$out"',
        '',
        '# Removing the directory can fail after the pack has its final name and its mark, and after the',
        '# directory has been renamed in one step to .removing-<run>: a reader asking for the run finds',
        '# no directory and reads the pack, never half a directory. The pack and its mark stay, nothing',
        '# is logged as packed yet, and the next cap removes .removing-<run> and logs once.',
        'mkdir -p "$T/pw/.readings-df/ref-fail-df/stuck"; head -c 2000000 /dev/zero > "$T/pw/.readings-df/ref-fail-df/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-df/ref-fail-df/plan-summary.sent"; echo inner > "$T/pw/.readings-df/ref-fail-df/stuck/inner"',
        'find "$T/pw/.readings-df/ref-fail-df" -exec touch -d "5 days ago" {} +',
        'chmod 500 "$T/pw/.readings-df/ref-fail-df/stuck"',
        'out=$(readings_cap "$T/pw/.readings-df" "ref-fail-df" 1 False "$T/.records" 1 "" 2>&1)',
        '[ ! -d "$T/pw/.readings-df/ref-fail-df" ] && [ -d "$T/pw/.readings-df/.removing-ref-fail-df" ] && [ -f "$T/pw/.readings-df/ref-fail-df.tar.gz" ] && [ -f "$T/pw/.readings-df/ref-fail-df.tar.gz.size" ] && pass "when removing the directory fails, the marked pack stays and the remaining directory is .removing-<run>" || bad "when removing the directory fails, the marked pack stays and the remaining directory is .removing-<run>" "$out"',
        '[ ! -f "$T/pw/.readings-df/ref-fail-df.size" ] && [ -f "$T/pw/.readings-df/.removing-ref-fail-df/stuck/inner" ] && [ ! -f "$T/pw/.readings-df/.removing-ref-fail-df/blob" ] && pass "the directory record is gone with the directory name, and the failed removal did what it could" || bad "the directory record is gone with the directory name, and the failed removal did what it could" "$out"',
        'tar -tzf "$T/pw/.readings-df/ref-fail-df.tar.gz" 2>/dev/null | grep -qx "ref-fail-df/blob" && [ ! -d "$T/pw/.readings-df/ref-fail-df" ] && pass "a reader asking for the run finds no directory and the pack that holds its content" || bad "a reader asking for the run finds no directory and the pack that holds its content" "$out"',
        '! grep -q "ref-fail-df" "$T/.records/cleanup.log" && ! grep -q "ref-fail-df" "$T/.records/readings-removals.tsv" && pass "an unfinished removal is not logged as packed yet" || bad "an unfinished removal is not logged as packed yet" "$out"',
        'case "$out" in *"packed ref-fail-df into ref-fail-df.tar.gz"*"could not remove the directory renamed to .removing-ref-fail-df"*"next cap finishes it"*) pass "the cap says the pack and .removing-<run> are kept and the next cap finishes it";; *) bad "the cap says the pack and .removing-<run> are kept and the next cap finishes it" "$out";; esac',
        'chmod 700 "$T/pw/.readings-df/.removing-ref-fail-df/stuck"',
        'out=$(readings_cap "$T/pw/.readings-df" "ref-fail-df" 1 False "$T/.records" 1 "" 2>&1)',
        '[ ! -e "$T/pw/.readings-df/.removing-ref-fail-df" ] && [ ! -d "$T/pw/.readings-df/ref-fail-df" ] && [ -f "$T/pw/.readings-df/ref-fail-df.tar.gz" ] && [ -f "$T/pw/.readings-df/ref-fail-df.tar.gz.size" ] && pass "the next cap removes .removing-<run> and keeps the marked pack" || bad "the next cap removes .removing-<run> and keeps the marked pack" "$out"',
        'grep -q "kind=readings-cap-pack.*name=ref-fail-df" "$T/.records/readings-removals.tsv" && grep -q "kind=readings-cap-pack.*name=ref-fail-df" "$T/.records/cleanup.log" && pass "the finished removal is written to both logs once it succeeded" || bad "the finished removal is written to both logs once it succeeded" "$out"',
        'case "$out" in *"finished removing the directory of ref-fail-df after its pack ref-fail-df.tar.gz"*) pass "the cap says it finished the removal of .removing-<run> after the pack";; *) bad "the cap says it finished the removal of .removing-<run> after the pack" "$out";; esac',
        'out=$(readings_cap "$T/pw/.readings-df" "ref-fail-df" 1 False "$T/.records" 1 "" 2>&1)',
        '[ "$(grep -c "ref-fail-df" "$T/.records/readings-removals.tsv")" = 1 ] && [ "$(grep -c "ref-fail-df" "$T/.records/cleanup.log")" = 1 ] && pass "a third cap does not pack or log the run again" || bad "a third cap does not pack or log the run again" "$out"',
        '',
        '# A cap run that still holds its build slot does not pack: the first pack of a large archive',
        '# must not be done with a slot in hand. The next cap without a slot packs the run.',
        'mkdir -p "$T/pw/.readings-sl/ref-fail-sl"; head -c 2000000 /dev/zero > "$T/pw/.readings-sl/ref-fail-sl/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-sl/ref-fail-sl/plan-summary.sent"',
        'find "$T/pw/.readings-sl/ref-fail-sl" -exec touch -d "5 days ago" {} +',
        'out=$(slot_holder_file="$T/fake-slot-holder" readings_cap "$T/pw/.readings-sl" "ref-fail-sl" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pw/.readings-sl/ref-fail-sl" ] && [ ! -f "$T/pw/.readings-sl/ref-fail-sl.tar.gz" ] && pass "a cap run that still holds its build slot does not pack" || bad "a cap run that still holds its build slot does not pack" "$out"',
        'case "$out" in *"still holds its build slot"*"next cap without a slot"*) pass "the cap says it left packing to a cap without a slot";; *) bad "the cap says it left packing to a cap without a slot" "$out";; esac',
        'out=$(readings_cap "$T/pw/.readings-sl" "ref-fail-sl" 1 False "$T/.records" 1 "" 2>&1)',
        '[ ! -d "$T/pw/.readings-sl/ref-fail-sl" ] && [ -f "$T/pw/.readings-sl/ref-fail-sl.tar.gz" ] && pass "the next cap without a slot packs the run" || bad "the next cap without a slot packs the run" "$out"',
        '',
        '# An unmarked pack beside a complete directory has no evidence that anything was verified (it',
        '# may be an old whole-run pack): both stay, nothing is marked, written, renamed or logged, and',
        '# the cap only names them. An unmarked record beside the pack is not trusted and not rewritten.',
        'mkdir -p "$T/pw/.readings-uf/ref-fail-uf"; head -c 2000000 /dev/zero > "$T/pw/.readings-uf/ref-fail-uf/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-uf/ref-fail-uf/plan-summary.sent"; printf "999\t1700000000\n" > "$T/pw/.readings-uf/ref-fail-uf.tar.gz.size"',
        'find "$T/pw/.readings-uf/ref-fail-uf" -exec touch -d "5 days ago" {} +',
        'head -c 4096 /dev/zero > "$T/pw/.readings-uf/ref-fail-uf.tar.gz"',
        'out=$(readings_cap "$T/pw/.readings-uf" "ref-fail-uf" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pw/.readings-uf/ref-fail-uf" ] && [ -f "$T/pw/.readings-uf/ref-fail-uf.tar.gz" ] && [ ! -e "$T/pw/.readings-uf/.removing-ref-fail-uf" ] && pass "an unmarked pack beside a directory is left alone with the directory, nothing marked or renamed" || bad "an unmarked pack beside a directory is left alone with the directory, nothing marked or renamed" "$out"',
        '[ "$(cat "$T/pw/.readings-uf/ref-fail-uf.tar.gz.size")" = "$(printf "999\t1700000000")" ] && pass "the unmarked record beside the pack is not trusted and not rewritten" || bad "the unmarked record beside the pack is not trusted and not rewritten" "$out"',
        '! grep -q "ref-fail-uf" "$T/.records/cleanup.log" && ! grep -q "ref-fail-uf" "$T/.records/readings-removals.tsv" && pass "an unmarked pack with a directory is not packed, marked or logged" || bad "an unmarked pack with a directory is not packed, marked or logged" "$out"',
        'case "$out" in *"leaving ref-fail-uf and ref-fail-uf.tar.gz alone"*"no packed=1 mark"*) pass "the cap names the unmarked pack and its directory and leaves both";; *) bad "the cap names the unmarked pack and its directory and leaves both" "$out";; esac',
        '',
        '# A .removing-* directory with no marked pack is housekeeping the cap does not own: it is not',
        '# counted against the cap, not packed and not read; the cap only names it.',
        'mkdir -p "$T/pw/.readings-rm/.removing-orphan"; head -c 2000000 /dev/zero > "$T/pw/.readings-rm/.removing-orphan/blob"; find "$T/pw/.readings-rm/.removing-orphan" -exec touch -d "5 days ago" {} +',
        'out=$(readings_cap "$T/pw/.readings-rm" "" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pw/.readings-rm/.removing-orphan" ] && [ -f "$T/pw/.readings-rm/.removing-orphan/blob" ] && [ ! -f "$T/pw/.readings-rm/orphan.tar.gz" ] && pass "a .removing-* directory with no marked pack is left as it is" || bad "a .removing-* directory with no marked pack is left as it is" "$out"',
        'case "$out" in *"leaving .removing-orphan alone"*"no packed=1 mark"*) pass "the cap names the .removing directory it leaves alone";; *) bad "the cap names the .removing directory it leaves alone" "$out";; esac',
        'case "$out" in *"remains over"*) bad "a .removing-* directory is not counted against the cap" "$out";; *) pass "a .removing-* directory is not counted against the cap";; esac',
        '! grep -q "removing-orphan" "$T/.records/cleanup.log" && ! grep -q "removing-orphan" "$T/.records/readings-removals.tsv" && pass "a .removing-* directory is not logged by the cap" || bad "a .removing-* directory is not logged by the cap" "$out"',
        '',
        '# The pack loop has a per-call time budget: once it is spent, no further run is started (the',
        '# one begun is finished), how many remain is reported, and a later call packs them. The tar',
        '# wrapper sleeps two seconds per pack; the budget is set to one second for this test.',
        'tbmk() { mkdir -p "$T/pw/.readings-tb/$1"; head -c 2000000 /dev/zero > "$T/pw/.readings-tb/$1/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-tb/$1/plan-summary.sent"; }',
        'tbmk 20261221_010101_111111_tb1',
        'tbmk 20261221_010101_222222_tb2',
        'tbmk 20261221_010101_333333_tb3',
        'find "$T/pw/.readings-tb" -mindepth 1 -maxdepth 1 -type d -exec touch -d "5 days ago" {} +; find "$T/pw/.readings-tb" -mindepth 2 -type f -exec touch -d "5 days ago" {} +',
        'out=$(CAMEL_READINGS_PACK_BUDGET_SEC=1 CAMEL_REAL_TAR="$real_tar" CAMEL_TEST_SLOW_PACK=1 PATH="$T/wrapbin:$PATH" readings_cap "$T/pw/.readings-tb" "20261221_010101_111111_tb1 20261221_010101_222222_tb2 20261221_010101_333333_tb3" 1 False "$T/.records" 1 "" 2>&1)',
        '[ "$(find "$T/pw/.readings-tb" -mindepth 1 -maxdepth 1 -type d -name "20261221_*" | wc -l)" = 2 ] && [ "$(find "$T/pw/.readings-tb" -mindepth 1 -maxdepth 1 -type f -name "20261221_*.tar.gz" | wc -l)" = 1 ] && pass "the elapsed time budget stops the pack loop after the one pack it had started: two runs are left" || bad "the elapsed time budget stops the pack loop after the one pack it had started: two runs are left" "$out"',
        'case "$out" in *"packing stopped after 1 pack"*"2 referenced failure run(s)"*"left for the next run"*) pass "the cap says how many it packed and how many are left for later";; *) bad "the cap says how many it packed and how many are left for later" "$out";; esac',
        '[ -z "$(find "$T/pw/.readings-tb" -mindepth 1 -maxdepth 1 \( -name "*.tar.gz.partial" -o -name ".removing-*" \) -print -quit)" ] && pass "the stop leaves no partial pack and no .removing directory" || bad "the stop leaves no partial pack and no .removing directory" "$out"',
        '[ "$(grep -c "kind=readings-cap-pack.*name=20261221_010101_.*_tb" "$T/.records/readings-removals.tsv")" = 1 ] && pass "only the pack that was made is logged" || bad "only the pack that was made is logged" "$out"',
        'out=$(readings_cap "$T/pw/.readings-tb" "20261221_010101_111111_tb1 20261221_010101_222222_tb2 20261221_010101_333333_tb3" 1 False "$T/.records" 1 "" 2>&1)',
        '[ ! -d "$T/pw/.readings-tb/20261221_010101_111111_tb1" ] && [ ! -d "$T/pw/.readings-tb/20261221_010101_222222_tb2" ] && [ ! -d "$T/pw/.readings-tb/20261221_010101_333333_tb3" ] && [ -f "$T/pw/.readings-tb/20261221_010101_111111_tb1.tar.gz" ] && [ -f "$T/pw/.readings-tb/20261221_010101_222222_tb2.tar.gz" ] && [ -f "$T/pw/.readings-tb/20261221_010101_333333_tb3.tar.gz" ] && pass "the next call packs the runs the time budget left" || bad "the next call packs the runs the time budget left" "$out"',
        'case "$out" in *"packed 2 referenced failure run(s)"*) pass "the next call says it packed the two that were left";; *) bad "the next call says it packed the two that were left" "$out";; esac',
        '',
        '# a pack counts against the cap; an old pack with no record is measured now and gets no record',
        'mkdir -p "$T/pw/.readings-pc/young-fail"; head -c 2000000 /dev/zero > "$T/pw/.readings-pc/young-fail/blob"; printf ''{"summary":{"fail":1,"crashed":0,"timedOut":0,"notrun":0},"capped":false}'' > "$T/pw/.readings-pc/young-fail/plan-summary.sent"',
        'mkdir -p "$T/pk-src/20261101_010101_000000_pk-old-norec"; head -c 4000000 /dev/urandom > "$T/pk-src/20261101_010101_000000_pk-old-norec/blob"; (cd "$T/pk-src" && tar -czf "$T/pw/.readings-pc/20261101_010101_000000_pk-old-norec.tar.gz" "20261101_010101_000000_pk-old-norec")',
        'out=$(readings_cap "$T/pw/.readings-pc" "young-fail 20261101_010101_000000_pk-old-norec" 1 False "$T/.records" 5 "" 2>&1)',
        '[ -f "$T/pw/.readings-pc/20261101_010101_000000_pk-old-norec.tar.gz" ] && [ ! -f "$T/pw/.readings-pc/20261101_010101_000000_pk-old-norec.tar.gz.size" ] && pass "an old pack with no record is measured now and gets no record written beside it" || bad "an old pack with no record is measured now and gets no record written beside it" "$out"',
        'exp=$(( ( $(cut -f1 "$T/pw/.readings-pc/young-fail.size") + $(du -sk "$T/pw/.readings-pc/20261101_010101_000000_pk-old-norec.tar.gz" | cut -f1) + 1023 ) / 1024 ))',
        'case "$out" in *"$exp MB remains over 5 MB"*) pass "the total the cap reports includes the old pack, measured on the spot";; *) bad "the total the cap reports includes the old pack, measured on the spot" "expected $exp MB: $out";; esac',
        '',
        '# --- packs moved to the mechanical cold store are symlinks in the readings root: they are not',
        '# --- counted against this cap, their count and size are said on a line of their own, the cap',
        '# --- never removes a link or its target, and a sidecar record beside the link is kept',
        'mkdir -p "$T/pw/.readings-cold/old-dir" "$T/coldstore"',
        'head -c 2000000 /dev/zero > "$T/pw/.readings-cold/old-dir/blob"; touch -d "10 days ago" "$T/pw/.readings-cold/old-dir/blob"',
        'head -c 3000000 /dev/zero > "$T/coldstore/cold-1.tar.gz"; touch -d "10 days ago" "$T/coldstore/cold-1.tar.gz"',
        'head -c 2000000 /dev/zero > "$T/coldstore/cold-2.tar.gz"; touch -d "10 days ago" "$T/coldstore/cold-2.tar.gz"',
        'ln -s "$T/coldstore/cold-1.tar.gz" "$T/pw/.readings-cold/cold-1.tar.gz"',
        'ln -s "$T/coldstore/cold-2.tar.gz" "$T/pw/.readings-cold/cold-2.tar.gz"',
        'printf "3072\t%s\tpacked=1\n" "$(( $(date +%s) - 10 * 86400 ))" > "$T/pw/.readings-cold/cold-1.tar.gz.size"; touch -d "10 days ago" "$T/pw/.readings-cold/cold-1.tar.gz.size"',
        'out=$(readings_cap "$T/pw/.readings-cold" "" 1 False "$T/.records" 5 "" 2>&1)',
        'case "$out" in *"2 packed reading(s) moved to the cold store are links here; they hold 5 MB on the mechanical disk, are not counted against this cap, and are not trimmed, packed or removed here"*) pass "the cap reports the moved packs apart, by count and mechanical-disk size, even under the cap";; *) bad "the cap reports the moved packs apart, by count and mechanical-disk size, even under the cap" "$out";; esac',
        'case "$out" in *"readings cap 5 MB"*) bad "under the cap nothing is released, and the cap does not print a release line" "$out";; *) pass "under the cap nothing is released and no release line is printed";; esac',
        '[ -d "$T/pw/.readings-cold/old-dir" ] && pass "the cap keeps an ordinary directory that fits" || bad "the cap keeps an ordinary directory that fits" "$out"',
        '[ -L "$T/pw/.readings-cold/cold-1.tar.gz" ] && [ -f "$T/pw/.readings-cold/cold-1.tar.gz" ] && [ -f "$T/coldstore/cold-1.tar.gz" ] && pass "a moved pack with a record stays a link to its target" || bad "a moved pack with a record stays a link to its target" "$out"',
        '[ -L "$T/pw/.readings-cold/cold-2.tar.gz" ] && [ -f "$T/pw/.readings-cold/cold-2.tar.gz" ] && [ -f "$T/coldstore/cold-2.tar.gz" ] && pass "a moved pack with no record stays a link to its target" || bad "a moved pack with no record stays a link to its target" "$out"',
        '[ -f "$T/pw/.readings-cold/cold-1.tar.gz.size" ] && pass "the sidecar of a moved pack is kept" || bad "the sidecar of a moved pack is kept" "$out"',
        'out=$(readings_cap "$T/pw/.readings-cold" "" 1 False "$T/.records" 1 "" 2>&1)',
        'case "$out" in *"readings cap 1 MB (was 2 MB):"*) pass "the cap counts a moved pack''s link at nothing, not its bytes";; *) bad "the cap counts a moved pack''s link at nothing, not its bytes" "$out";; esac',
        'case "$out" in *"2 packed reading(s) moved to the cold store are links here; they hold 5 MB on the mechanical disk"*) pass "the over-cap cap reports the moved packs apart too";; *) bad "the over-cap cap reports the moved packs apart too" "$out";; esac',
        '[ ! -d "$T/pw/.readings-cold/old-dir" ] && pass "over the cap, the ordinary directory still goes" || bad "over the cap, the ordinary directory still goes" "$out"',
        '[ -L "$T/pw/.readings-cold/cold-1.tar.gz" ] && [ -f "$T/coldstore/cold-1.tar.gz" ] && [ -L "$T/pw/.readings-cold/cold-2.tar.gz" ] && [ -f "$T/coldstore/cold-2.tar.gz" ] && pass "over the cap, moved packs and their targets are never removed or trimmed" || bad "over the cap, moved packs and their targets are never removed or trimmed" "$out"',
        '! grep -q "cold-[12]" "$T/.records/readings-removals.tsv" && ! grep -q "cold-[12]" "$T/.records/cleanup.log" && pass "a moved pack is written to neither removal log by the cap" || bad "a moved pack is written to neither removal log by the cap" "$out"',
        'out=$(reclaim_readings "$T/pw/.readings-cold" "" 1 2 False "$T/.records" 2>&1)',
        '[ -L "$T/pw/.readings-cold/cold-1.tar.gz" ] && [ -f "$T/coldstore/cold-1.tar.gz" ] && [ -f "$T/pw/.readings-cold/cold-1.tar.gz.size" ] && pass "the reclaim leaves a moved, marked, unreferenced, old pack alone" || bad "the reclaim leaves a moved, marked, unreferenced, old pack alone" "$out"',
        '[ -L "$T/pw/.readings-cold/cold-2.tar.gz" ] && [ -f "$T/coldstore/cold-2.tar.gz" ] && pass "the reclaim leaves a moved pack with no record alone too" || bad "the reclaim leaves a moved pack with no record alone too" "$out"',
        '! grep -q "cold-[12]" "$T/.records/readings-removals.tsv" && pass "neither reclaim writes a moved pack to the removal log" || bad "neither reclaim writes a moved pack to the removal log" "$out"',
        '',
        '# --- the reclaim takes only a marked (new) aged unreferenced pack; a referenced, young or',
        '# --- unmarked old pack and a legacy .keep copy stay, and nothing is written beside an old pack',
        'mkdir -p "$T/pw/.readings-rp"',
        'printf x > "$T/pw/.readings-rp/20261101_010101_111111_pk-u.tar.gz"; printf "10\t%s\tpacked=1\n" "$(( $(date +%s) - 10 * 86400 ))" > "$T/pw/.readings-rp/20261101_010101_111111_pk-u.tar.gz.size"',
        'printf x > "$T/pw/.readings-rp/20261102_010101_222222_pk-r.tar.gz"; printf "10\t%s\tpacked=1\n" "$(( $(date +%s) - 10 * 86400 ))" > "$T/pw/.readings-rp/20261102_010101_222222_pk-r.tar.gz.size"',
        'printf x > "$T/pw/.readings-rp/20261103_010101_333333_pk-y.tar.gz"; printf "10\t%s\tpacked=1\n" "$(( $(date +%s) - 3600 ))" > "$T/pw/.readings-rp/20261103_010101_333333_pk-y.tar.gz.size"',
        'printf x > "$T/pw/.readings-rp/20261106_010101_666666_pk-n.tar.gz"; touch -d "10 days ago" "$T/pw/.readings-rp/20261106_010101_666666_pk-n.tar.gz"',
        'printf x > "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz"; touch -d "10 days ago" "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz"; printf "10\t%s\n" "$(( $(date +%s) - 10 * 86400 ))" > "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz.size"; touch -d "10 days ago" "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz.size"',
        'mkdir -p "$T/pw/.readings-rp/20261104_010101_444444_run-u"; echo x > "$T/pw/.readings-rp/20261104_010101_444444_run-u/f"; touch -d "10 days ago" "$T/pw/.readings-rp/20261104_010101_444444_run-u/f"',
        'mkdir -p "$T/pw/.readings-rp/20261105_010101_555555_keep.keep"; echo x > "$T/pw/.readings-rp/20261105_010101_555555_keep.keep/f"; touch -d "10 days ago" "$T/pw/.readings-rp/20261105_010101_555555_keep.keep/f"; printf "10\t4102444800\n" > "$T/pw/.readings-rp/20261105_010101_555555_keep.keep.size"',
        'out=$(reclaim_readings "$T/pw/.readings-rp" "20261102_010101_222222_pk-r" 1 2 True "$T/.records" 2>&1)',
        '[ -f "$T/pw/.readings-rp/20261101_010101_111111_pk-u.tar.gz" ] && [ -d "$T/pw/.readings-rp/20261104_010101_444444_run-u" ] && pass "a dry reclaim removes no pack and no directory" || bad "a dry reclaim removes no pack and no directory" "$out"',
        'case "$out" in *"would reclaim readings pack 20261101_010101_111111_pk-u.tar.gz"*) pass "a dry reclaim names the marked pack it would take";; *) bad "a dry reclaim names the marked pack it would take" "$out";; esac',
        'case "$out" in *"would reclaim 1 whole director"*"archived pack(s): 1"*) pass "a dry reclaim counts the directory and the one marked unreferenced pack";; *) bad "a dry reclaim counts the directory and the one marked unreferenced pack" "$out";; esac',
        'out=$(reclaim_readings "$T/pw/.readings-rp" "20261102_010101_222222_pk-r" 1 2 False "$T/.records" 2>&1)',
        '[ ! -f "$T/pw/.readings-rp/20261101_010101_111111_pk-u.tar.gz" ] && [ ! -f "$T/pw/.readings-rp/20261101_010101_111111_pk-u.tar.gz.size" ] && pass "an aged unreferenced marked pack goes, with its record" || bad "an aged unreferenced marked pack goes, with its record" "$out"',
        '[ -f "$T/pw/.readings-rp/20261102_010101_222222_pk-r.tar.gz" ] && pass "a marked pack the map names stays" || bad "a marked pack the map names stays" "$out"',
        '[ -f "$T/pw/.readings-rp/20261103_010101_333333_pk-y.tar.gz" ] && pass "a marked unreferenced pack written within the retention stays" || bad "a marked unreferenced pack written within the retention stays" "$out"',
        '[ -f "$T/pw/.readings-rp/20261106_010101_666666_pk-n.tar.gz" ] && [ ! -f "$T/pw/.readings-rp/20261106_010101_666666_pk-n.tar.gz.size" ] && pass "an old pack with no mark and no record stays, with nothing written beside it" || bad "an old pack with no mark and no record stays, with nothing written beside it" "$out"',
        '[ -f "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz" ] && [ -z "$(find "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz.size" -newermt "-1 hour" -print 2>/dev/null)" ] && [ "$(cut -f1 "$T/pw/.readings-rp/20261107_010101_777777_pk-o.tar.gz.size")" = 10 ] && pass "an old pack with an unmarked record stays and its record is not rewritten" || bad "an old pack with an unmarked record stays and its record is not rewritten" "$out"',
        '[ -d "$T/pw/.readings-rp/20261105_010101_555555_keep.keep" ] && pass "a legacy .keep copy is left alone by the reclaim" || bad "a legacy .keep copy is left alone by the reclaim" "$out"',
        '[ ! -d "$T/pw/.readings-rp/20261104_010101_444444_run-u" ] && pass "an old unreferenced directory still goes beside the packs" || bad "an old unreferenced directory still goes beside the packs" "$out"',
        'grep -q "kind=readings-unreferenced.*name=20261101_010101_111111_pk-u.tar.gz" "$T/.records/readings-removals.tsv" && grep -q "kind=readings-unreferenced.*pk-u.tar.gz" "$T/.records/cleanup.log" && ! grep -q "pk-n.tar.gz" "$T/.records/readings-removals.tsv" && ! grep -q "pk-o.tar.gz" "$T/.records/readings-removals.tsv" && ! grep -q "pk-n.tar.gz" "$T/.records/cleanup.log" && ! grep -q "pk-o.tar.gz" "$T/.records/cleanup.log" && pass "only the marked pack is written to both logs; the old packs are not" || bad "only the marked pack is written to both logs; the old packs are not" "$out"',
        'case "$out" in *"reclaimed 1 director"*"archived pack(s): 1"*) pass "the reclaim reports its directory and its one marked pack";; *) bad "the reclaim reports its directory and its one marked pack" "$out";; esac',
        'out=$(reclaim_readings "$T/pw/.readings-rp" "20261102_010101_222222_pk-r" 1 2 False "$T/.records" 2>&1)',
        'case "$out" in *"reclaimed 0 director"*"archived pack(s): 0"*) pass "a second reclaim has nothing left to take";; *) bad "a second reclaim has nothing left to take" "$out";; esac',
        '',
        '# A half-written pack is not an archived reading: a checkout run whose only archive trace is a',
        '# .partial must not be deleted as a "copy the archive holds". The writer lock is held so the',
        '# partial is still there when the checkout choice is made (a live writer); the checkout run is',
        '# cited, so the only reason it could go is being read as an archived copy. With the lock free',
        '# the stale partial is removed; the checkout run still stays.',
        'mkdir -p "$T/pp/.readings-pp" "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1"',
        'head -c 2000000 /dev/zero > "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1/blob"',
        'touch -d "10 days ago" "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1" "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1/blob"',
        '# A second run has only a .removing-* directory under the archive name (no pack): a reader or an',
        '# archive test that counted .removing-* would call it archived and delete the checkout run.',
        'mkdir -p "$T/pp/co-pp/test/results/log/20261216_010101_666666_pp2" "$T/pp/.readings-pp/.removing-20261216_010101_666666_pp2"',
        'head -c 2000000 /dev/zero > "$T/pp/co-pp/test/results/log/20261216_010101_666666_pp2/blob"',
        'head -c 2000000 /dev/zero > "$T/pp/.readings-pp/.removing-20261216_010101_666666_pp2/blob"',
        'touch -d "10 days ago" "$T/pp/co-pp/test/results/log/20261216_010101_666666_pp2" "$T/pp/co-pp/test/results/log/20261216_010101_666666_pp2/blob" "$T/pp/.readings-pp/.removing-20261216_010101_666666_pp2" "$T/pp/.readings-pp/.removing-20261216_010101_666666_pp2/blob"',
        'printf "half a pack" > "$T/pp/.readings-pp/20261215_010101_555555_pp1.tar.gz.partial"',
        'lockp="/tmp/camel-pack-$(printf "%s" "$T/pp/.readings-pp/20261215_010101_555555_pp1.tar.gz" | cksum | cut -d" " -f1).lock"',
        'exec 13>>"$lockp"; flock 13',
        'out=$(readings_cap "$T/pp/.readings-pp" "20261215_010101_555555_pp1 20261216_010101_666666_pp2" 1 False "$T/.records" 1 "" 2>&1)',
        'exec 13>&-; rm -f "$lockp"',
        '[ -d "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1" ] && pass "a checkout run whose only archive trace is a .partial is not deleted as a copy" || bad "a checkout run whose only archive trace is a .partial is not deleted as a copy" "$out"',
        '[ -d "$T/pp/co-pp/test/results/log/20261216_010101_666666_pp2" ] && ! grep -q "kind=checkout-results-copy.*pp2" "$T/.records/readings-removals.tsv" && ! grep -q "kind=checkout-results-unique.*pp2" "$T/.records/readings-removals.tsv" && pass "a checkout run whose only archive trace is a .removing directory is not deleted as a copy either" || bad "a checkout run whose only archive trace is a .removing directory is not deleted as a copy either" "$out"',
        '[ -f "$T/pp/.readings-pp/20261215_010101_555555_pp1.tar.gz.partial" ] && [ ! -f "$T/pp/.readings-pp/20261215_010101_555555_pp1.tar.gz" ] && pass "the live partial is left and no final pack is invented for it" || bad "the live partial is left and no final pack is invented for it" "$out"',
        '! grep -q "20261215_010101_555555_pp1" "$T/.records/readings-removals.tsv" && ! grep -q "20261215_010101_555555_pp1" "$T/.records/cleanup.log" && pass "the checkout run is written to neither removal log" || bad "the checkout run is written to neither removal log" "$out"',
        'case "$out" in *"readings cap 1 MB (was 4 MB)"*) pass "the cap counts neither the .removing directory nor the .partial as archive space";; *) bad "the cap counts neither the .removing directory nor the .partial as archive space" "$out";; esac',
        'out=$(readings_cap "$T/pp/.readings-pp" "20261215_010101_555555_pp1 20261216_010101_666666_pp2" 1 False "$T/.records" 1 "" 2>&1)',
        '[ -d "$T/pp/co-pp/test/results/log/20261215_010101_555555_pp1" ] && [ ! -f "$T/pp/.readings-pp/20261215_010101_555555_pp1.tar.gz.partial" ] && pass "with the lock free the stale partial is removed, and the checkout run still stays" || bad "with the lock free the stale partial is removed, and the checkout run still stays" "$out"',
        'case "$out" in *"removed a stale partial pack 20261215_010101_555555_pp1.tar.gz.partial"*) pass "the cap names the stale partial it removed";; *) bad "the cap names the stale partial it removed" "$out";; esac',
        '',
        '# --- a reader finds a packed run: the fetch command reads one file out of <run>.tar.gz ----',
        '# The -FetchFile command asks the directory first; when the file is not there and the run is a',
        '# pack, the one file is extracted from the pack into <workroot>/.tmp/camel-reading-fetch/<run>/',
        '# and that path is printed. The real packing above made the pack; read it back.',
        'mkdir -p "$T/pw/.readings-dir/old-ref/plan" "$T/pw/dir-pk-src/old-ref/plan"; printf "dir copy" > "$T/pw/.readings-dir/old-ref/plan/summary.json"; printf "pack copy" > "$T/pw/dir-pk-src/old-ref/plan/summary.json"; (cd "$T/pw/dir-pk-src" && tar -czf "$T/pw/.readings-dir/old-ref.tar.gz" old-ref)',
        'out=$(' + $fetchFromPack + ')',
        'case "$out" in *"/.tmp/camel-reading-fetch/20261201_010101_111111_pk1/blob") pass "the fetch command reads a file out of a packed run into the fetch temp";; *) bad "the fetch command reads a file out of a packed run into the fetch temp" "$out";; esac',
        '[ -s "$out" ] && [ "$(wc -c < "$out" | tr -d " ")" = 2000000 ] && pass "what it read is the run own 2 MB file, not a truncated or empty one" || bad "what it read is the run own 2 MB file" "$out"',
        'case "$out" in "$T/.readings/"*) bad "the fetch reads from the pack, not from a directory under .readings" "$out";; *) pass "the fetch reads from the pack, not from a directory under .readings";; esac',
        'out=$(' + $fetchFromDir + ')',
        '[ "$out" = "$T/pw/.readings-dir/old-ref/plan/summary.json" ] && [ -s "$out" ] && grep -q "dir copy" "$out" && pass "a directory reading is still read directly, before the pack beside it" || bad "a directory reading is still read directly, before the pack beside it" "$out"',
        '',
        '# --- a pack moved to the cold store is a symlink here: the reader follows it and writes nothing there',
        'mkdir -p "$T/coldread/.readings" "$T/coldstore" "$T/coldstore-src/20261201_010101_111111_cold"',
        'head -c 2000000 /dev/zero > "$T/coldstore-src/20261201_010101_111111_cold/blob"',
        '(cd "$T/coldstore-src" && tar -czf "$T/coldstore/20261201_010101_111111_cold.tar.gz" 20261201_010101_111111_cold)',
        'ln -s "$T/coldstore/20261201_010101_111111_cold.tar.gz" "$T/coldread/.readings/20261201_010101_111111_cold.tar.gz"',
        ('out=$({ ' + $fetchFromCold + '; } 2>&1)'),
        'case "$out" in *"/.tmp/camel-reading-fetch/20261201_010101_111111_cold/blob") pass "the fetch command follows a moved pack''s link and reads from the pack";; *) bad "the fetch command follows a moved pack''s link and reads from the pack" "$out";; esac',
        '[ -s "$out" ] && [ "$(wc -c < "$out" | tr -d " ")" = 2000000 ] && pass "the file read through the link is the moved pack''s own 2 MB file" || bad "the file read through the link is the moved pack''s own 2 MB file" "$out"',
        '[ -L "$T/coldread/.readings/20261201_010101_111111_cold.tar.gz" ] && [ -f "$T/coldstore/20261201_010101_111111_cold.tar.gz" ] && pass "reading through the link leaves the link and the target in place" || bad "reading through the link leaves the link and the target in place" "$out"',
        '[ ! -e "$T/coldread/.readings/20261201_010101_111111_cold" ] && pass "reading a moved pack writes nothing under .readings" || bad "reading a moved pack writes nothing under .readings" "$out"',
        '',
        '# --- a symlinked fetch scratch is never unpacked through: the reader refuses and leaves the target empty',
        'mkdir -p "$T/guard/.readings" "$T/guard/.tmp" "$T/guard-elsewhere" "$T/guardsrc/20261201_010101_111111_guard"',
        'head -c 1024 /dev/zero > "$T/guardsrc/20261201_010101_111111_guard/blob"',
        '(cd "$T/guardsrc" && tar -czf "$T/guard/.readings/20261201_010101_111111_guard.tar.gz" 20261201_010101_111111_guard)',
        'ln -s "$T/guard-elsewhere" "$T/guard/.tmp/camel-reading-fetch"',
        ('out=$({ ' + $fetchGuard + '; } 2>&1); rc=$?'),
        'if [ "$rc" = 3 ] && case "$out" in *"the fetch scratch is a symlink; refusing to unpack through it"*) true;; *) false;; esac; then pass "the fetch command refuses a symlinked scratch parent and says so"; else bad "the fetch command refuses a symlinked scratch parent and says so" "rc=$rc $out"; fi',
        '[ -z "$(ls -A "$T/guard-elsewhere" 2>/dev/null)" ] && pass "nothing is unpacked into the directory a symlinked scratch points at" || bad "nothing is unpacked into the directory a symlinked scratch points at" "$out"',
        ('out=$({ ' + $fetchGuardReds + '; } 2>&1); rc=$?'),
        'if [ "$rc" = 3 ] && case "$out" in *"the fetch scratch is a symlink; refusing to unpack through it"*) true;; *) false;; esac; then pass "the red-text gatherer refuses a symlinked scratch parent too"; else bad "the red-text gatherer refuses a symlinked scratch parent too" "rc=$rc $out"; fi',
        '[ -z "$(ls -A "$T/guard-elsewhere" 2>/dev/null)" ] && pass "the reds unpack nothing into the directory a symlinked scratch points at" || bad "the reds unpack nothing into the directory a symlinked scratch points at" "$out"',
        '',
        '# --- the cleanup that removes a packed read''s scratch never removes through a link',
        'mkdir -p "$T/guardp/.tmp/camel-reading-fetch/20261201_010101_111111_guard"; echo x > "$T/guardp/.tmp/camel-reading-fetch/20261201_010101_111111_guard/f"',
        ('out=$({ ' + $scratchRmPlain + '; } 2>&1); rc=$?'),
        '[ "$rc" = 0 ] && [ ! -e "$T/guardp/.tmp/camel-reading-fetch/20261201_010101_111111_guard" ] && pass "the scratch cleanup removes the run''s unpacked directory" || bad "the scratch cleanup removes the run''s unpacked directory" "rc=$rc $out"',
        'mkdir -p "$T/guardt/.tmp/camel-reading-fetch" "$T/guardt-elsewhere/x"; echo keep > "$T/guardt-elsewhere/x/f"',
        'ln -s "$T/guardt-elsewhere" "$T/guardt/.tmp/camel-reading-fetch/20261201_010101_111111_guard"',
        ('out=$({ ' + $scratchRmLink + '; } 2>&1); rc=$?'),
        'if [ "$rc" = 0 ] && case "$out" in *"in the fetch scratch is a symlink; left alone"*) true;; *) false;; esac; then pass "the scratch cleanup leaves a symlinked run extraction and says so"; else bad "the scratch cleanup leaves a symlinked run extraction and says so" "rc=$rc $out"; fi',
        '[ -f "$T/guardt-elsewhere/x/f" ] && pass "the scratch cleanup removes nothing through a symlinked run extraction" || bad "the scratch cleanup removes nothing through a symlinked run extraction" "$out"',
        ('out=$({ ' + $scratchRmGuard + '; } 2>&1); rc=$?'),
        'if [ "$rc" = 0 ] && case "$out" in *"the fetch scratch is a symlink; nothing removed through it"*) true;; *) false;; esac; then pass "the scratch cleanup refuses a symlinked scratch parent"; else bad "the scratch cleanup refuses a symlinked scratch parent" "rc=$rc $out"; fi',
        '[ -z "$(ls -A "$T/guard-elsewhere" 2>/dev/null)" ] && pass "the scratch cleanup removes nothing through a symlinked scratch parent" || bad "the scratch cleanup removes nothing through a symlinked scratch parent" "$out"',
        '',
        '# --- old scratch directories: only this account own, run gone, a day old ---------',
        'mkdir -p "$T/tmp-scratch/camel-remote-gone-1111-20260101000000" "$T/tmp-scratch/camel-remote-gone-1111-20260101000000-phases" "$T/tmp-scratch/camel-remote-live-2222-20260101000000" "$T/tmp-scratch/camel-remote-young-3333-20260101000000"',
        'echo x > "$T/tmp-scratch/camel-remote-gone-1111-20260101000000/f"; echo x > "$T/tmp-scratch/camel-remote-gone-1111-20260101000000-phases/f"; echo x > "$T/tmp-scratch/camel-remote-live-2222-20260101000000/f"; echo x > "$T/tmp-scratch/camel-remote-young-3333-20260101000000/f"',
        'touch -d "2 days ago" "$T/tmp-scratch/camel-remote-gone-1111-20260101000000" "$T/tmp-scratch/camel-remote-gone-1111-20260101000000/f" "$T/tmp-scratch/camel-remote-gone-1111-20260101000000-phases" "$T/tmp-scratch/camel-remote-gone-1111-20260101000000-phases/f" "$T/tmp-scratch/camel-remote-live-2222-20260101000000" "$T/tmp-scratch/camel-remote-live-2222-20260101000000/f"',
        'exec 12>>/tmp/camel-tree-wtclean-scratch-test.lock; flock 12',
        'printf "host=x pid=1 since=2026-01-01T00:00:00Z run=2222-20260101000000 cmd=test\n" > /tmp/camel-tree-wtclean-scratch-test.lock',
        'out=$(cleanup_remote_scratch 1440 False "$T/tmp-scratch" 2>&1)',
        '[ ! -d "$T/tmp-scratch/camel-remote-gone-1111-20260101000000" ] && [ ! -d "$T/tmp-scratch/camel-remote-gone-1111-20260101000000-phases" ] && pass "an old scratch of a run that is gone goes, with its phases sibling" || bad "an old scratch of a run that is gone goes, with its phases sibling" "$out"',
        '[ -d "$T/tmp-scratch/camel-remote-live-2222-20260101000000" ] && pass "a scratch whose run still holds a checkout stays" || bad "a scratch whose run still holds a checkout stays" "$out"',
        '[ -d "$T/tmp-scratch/camel-remote-young-3333-20260101000000" ] && pass "a scratch written within the day stays" || bad "a scratch written within the day stays" "$out"',
        'case "$out" in *"removed 2 old scratch"*) pass "the scratch sweep counts what it removed";; *) bad "the scratch sweep counts what it removed" "$out";; esac',
        'case "$out" in *"leaving old scratch"*camel-remote-live-2222-20260101000000*) pass "the scratch sweep names the one it left";; *) bad "the scratch sweep names the one it left" "$out";; esac',
        'mkdir -p "$T/tmp-scratch/camel-remote-dry-4444-20260101000000"; echo x > "$T/tmp-scratch/camel-remote-dry-4444-20260101000000/f"; touch -d "2 days ago" "$T/tmp-scratch/camel-remote-dry-4444-20260101000000" "$T/tmp-scratch/camel-remote-dry-4444-20260101000000/f"',
        'out=$(cleanup_remote_scratch 1440 True "$T/tmp-scratch" 2>&1)',
        '[ -d "$T/tmp-scratch/camel-remote-dry-4444-20260101000000" ] && pass "a dry scratch sweep removes nothing" || bad "a dry scratch sweep removes nothing" "$out"',
        'case "$out" in *"would remove 1 old scratch"*) pass "a dry scratch sweep says what it would remove";; *) bad "a dry scratch sweep says what it would remove" "$out";; esac',
        'exec 12>&-; rm -f /tmp/camel-tree-wtclean-scratch-test.lock'
        '',
        'cleanup_staging_refs "$T/nope" "live-one" "1" "360" > "$O/refs4.txt" 2>&1',
        'out=$(cat "$O/refs4.txt")',
        'case "$out" in *"is not a repository this run can read"*) pass "a bare that cannot be read is named and left alone";; *) bad "a bare that cannot be read is named" "$out";; esac',
        '',
        '# Closing the gates is what ends the two fixtures: their readers see EOF and exit.',
        'exec 9>&- 10>&-',
        'kill $lockpid $prockpid 2>/dev/null || true',
        'wait 2>/dev/null || true',
        'rm -rf "$O"',
        'echo "FAILS=$fails"',
        'exit "$fails"'
    ) -join "`n"
    $harness = $guard + "`n" + $harness

    $local = Join-Path ([IO.Path]::GetTempPath()) 'wtclean-guard-harness.sh'
    [IO.File]::WriteAllText($local, $harness)

    $raw = @()
    if ($BashHost) {
        $remoteName = 'wtclean-guard-test.sh'
        scp -q -o ConnectTimeout=15 $local "${BashHost}:/tmp/$remoteName"
        if ($LASTEXITCODE -ne 0) { throw "scp to $BashHost failed" }
        $raw = @(ssh -o ConnectTimeout=15 $BashHost "bash /tmp/$remoteName; echo RC=`$?")
        ssh -o ConnectTimeout=15 $BashHost "rm -f /tmp/$remoteName" | Out-Null
    } elseif ($gitBash = Get-GitBash) {
        # A `bash` on PATH is not enough: this machine's resolves to one that cannot open a Windows
        # path at all, so the harness would "fail" for a reason that has nothing to do with the
        # guard. Read a one-line file first; only a bash that can do that runs part B.
        $probe = Join-Path ([IO.Path]::GetTempPath()) 'wtclean-guard-bashprobe.sh'
        [IO.File]::WriteAllText($probe, "echo BASHOK`nif command -v flock >/dev/null 2>&1; then echo FLOCKOK; fi`n")
        $probeOut = @(& $gitBash $probe 2>$null)
        Remove-Item $probe -Force -ErrorAction SilentlyContinue
        if (@($probeOut) -contains 'BASHOK' -and @($probeOut) -contains 'FLOCKOK') {
            $raw = @(& $gitBash $local)
            $raw += 'RC=' + $LASTEXITCODE
        } else {
            Skip 'the bash here cannot read a Windows path or has no flock (Git for Windows has none); give -BashHost <ssh alias>'
        }
    } else {
        Skip 'no bash on this machine; give -BashHost <ssh alias>'
    }

    if ($raw.Count -gt 0) {
        # The harness prints one verdict line per check, and `bad <name> <reason>` puts the reason
        # after two spaces with the rest of it -- the guard's own output -- on the lines that follow.
        # Those lines used to be dropped here, so a red named a check and never showed what the
        # guard said; that is why the reading was indistinguishable from the guard ignoring a
        # process it could see. They are the detail of the FAIL now.
        $verdicts = New-Object System.Collections.ArrayList
        foreach ($line in $raw) {
            $s = "$line"
            if ($s -like 'PASS *' -or $s -like 'FAIL *') {
                $ok = $s -like 'PASS *'
                [void]$verdicts.Add([pscustomobject]@{
                        Ok   = $ok
                        Text = ($s -replace '^(PASS|FAIL) ', '')
                        More = @()
                    })
            } elseif ($verdicts.Count -gt 0 -and -not $verdicts[$verdicts.Count - 1].Ok -and $s.Trim()) {
                $verdicts[$verdicts.Count - 1].More += $s
            }
        }
        foreach ($v in $verdicts) {
            $name = ($v.Text -split '  ', 2)[0]
            $detail = @($v.More)
            if ($v.Text.Length -gt $name.Length + 2) { $detail = @($v.Text.Substring($name.Length + 2)) + $detail }
            Check $name $v.Ok (@($detail) -join "`n")
        }
        # Part B's promise, in one cell: the number skipped below is this many plus the exit code and
        # this check, and a harness that grew or lost a check without the number moving fails here
        # rather than making a skipped run look like a smaller run.
        Check 'part B made the number of checks it promises' ($verdicts.Count -eq $script:partBChecks) `
            ("$($verdicts.Count) verdicts, $script:partBChecks promised")
        $rc = @($raw | Where-Object { "$_" -like 'RC=*' }) | Select-Object -Last 1
        Check 'the bash guard exited 0' ("$rc" -eq 'RC=0') ("$rc")
    }
}

# --- result ------------------------------------------------------------------
Write-Host ''
if (-not $Keep) { Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue }
$total = $script:checked + $script:skipped
if ($script:skipped -gt 0) {
    Write-Host ("{0} checks, {1} failed, {2} skipped" -f $total, $script:failed, $script:skipped)
} else {
    Write-Host ("{0} checks, {1} failed" -f $total, $script:failed)
}
if ($script:failed -gt 0) { exit 1 }
exit 0