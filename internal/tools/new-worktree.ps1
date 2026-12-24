# The one place a worktree is made, so that "made" and "guarded" are the same step.
#
# `core.hooksPath` is `.husky/_`, and a relative value is resolved against the worktree that is
# pushing -- so a worktree has no hooks until husky runs inside it. `git worktree add` does not run
# `prepare`, nothing else does either, and git treats the resulting missing hooks directory as "there
# are no hooks": every push from that tree lands with the develop lock, the arrival shape, the merge
# record and the process-trace check silently skipped. A tree that is made by copying a command out
# of a page has no step in which that could be noticed.
#
# So the command is here instead, and it does the whole of "made": fetch (a cached `origin/develop`
# is what the page's `worktree add` used to take, which is a tree behind the tip before it exists),
# add the worktree, copy the machine-local settings file the hooks and the host tooling read, run
# husky, and then prove the guard speaks before reporting success. The last two are one step because
# "husky exited 0" is not the same claim as "the hook answers": a hooks directory can be present and
# still delegate to nothing.
#
#   pwsh -NoProfile -File internal/tools/new-worktree.ps1 `
#       -Path D:\Projects\Camel-wt\<name> -Branch <branch> [-Base origin/develop]
#
# `-Detach <ref>` makes the tree at that commit with no branch, for a caller that measures or publishes
# a commit rather than works on a line (the promotion job's trees). Everything else is the same step:
# the settings file, husky, the guard check. `-Branch` and `-Detach` exclude each other and one of them
# is required.
#
#   pwsh -NoProfile -File internal/tools/new-worktree.ps1 `
#       -Path <tree> -Detach <sha> [-FromCheckout <repo>] [-NoFetch]
#
# `-VerifyOnly` asks the same question about a tree that already exists, and creates nothing: it is
# what to run when a push from an unfamiliar tree is refused and the reason is not obvious.
#
#   pwsh -NoProfile -File internal/tools/new-worktree.ps1 -VerifyOnly -Path <tree>
#
# A pool: worktrees are made once, named by slot, and handed from lane to lane, so that the git-ignored
# build outputs stay and the next lane's build is incremental instead of a full checkout and a build
# from nothing. The add path above is how a slot is made the first time; after that:
#
#   -Reuse <slot> -Branch <branch> [-Base <ref>]   take a slot: refused unless it holds no tracked
#                                                  change and no untracked file that is not ignored;
#                                                  then fetch, `git switch -C`, `git clean -fd`
#                                                  (never -x: ignored files are the build outputs),
#                                                  the settings file, the push guard. `-Detach <ref>`
#                                                  instead of -Branch for a slot at a commit.
#   -Release <slot>                                give it back: same refusal, then detached at
#                                                  -Integration (origin/integration). The branch is
#                                                  deleted by whoever merged it, not here.
#   -Pool <dir>                                    list the worktrees under <dir>: free (detached and
#                                                  clean) or busy, the branch, clean or dirty, and
#                                                  whether the branch is merged into -Integration.
#                                                  A tree the settings name as `mergeWorktree` -- the
#                                                  promotion's publish tree, which lives in the same
#                                                  directory as the slots -- is listed `reserved`
#                                                  and is never counted free nor handed out.
#
# Exit codes: 0 the tree exists and its guard spoke; 2 refused before anything was made (the path or
# the branch is taken, the base does not resolve); 1 the tree exists and is NOT guarded -- the
# message says what is missing, and the tree is left in place because deleting it would delete
# whatever the caller has already put in it.

[CmdletBinding()]
param(
    # The tree to make, or -- with -VerifyOnly -- the tree to read.
    [string] $Path,
    # The branch the new tree checks out. Making a tree takes this or -Detach; ignored with -VerifyOnly.
    [string] $Branch,
    # A commit-ish the new tree is checked out at with no branch. Excludes -Branch.
    [string] $Detach,
    # What the branch starts from. `origin/develop` is the release line every tree is cut from.
    [string] $Base = 'origin/develop',
    # The repository to add the worktree to. Defaults to the one this script lives in, which is the
    # right answer for every caller: the script is run from a checkout of the repository it is in.
    [string] $FromCheckout,
    # Read an existing tree instead of making one.
    [switch] $VerifyOnly,
    # Make the tree and skip husky, for a tree that never pushes: a fixture about to be deleted, or a
    # tree that only measures a commit. The guard is then not asked for, and the last line says the
    # tree has no hooks; every other tree gets both steps as one.
    [switch] $NoHusky,
    # Skip the fetch. For a caller that has just fetched.
    [switch] $NoFetch,
    # Take an existing worktree (a pool slot) instead of adding one: with -Branch or -Detach, it is
    # switched to that line and what the last lane left untracked is removed.
    [string] $Reuse,
    # Return a worktree to the pool: it is detached at the integration tip.
    [string] $Release,
    # List the worktrees under this directory: branch, clean or not, merged or not, free or busy.
    [string] $Pool,
    # The line a slot returns to and a branch counts as merged into.
    [string] $Integration = 'origin/integration',
    # How long a lease on a slot lasts. An expired lease is not reclaimed on its own: the next
    # taker records the takeover and takes it.
    [int] $LeaseMinutes = 120
)

$ErrorActionPreference = 'Stop'

function Write-Stop {
    param([string] $Reason, [string[]] $Detail, [int] $Code = 2)
    Write-Host ''
    Write-Host "STOPPED: $Reason (exit $Code)" -ForegroundColor Red
    foreach ($line in @($Detail)) { if ("$line".Trim()) { Write-Host "  $line" } }
    exit $Code
}

$here = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$repo = if ($FromCheckout) { $FromCheckout } else { $here }

$repoRoot = "$(& git -C $repo rev-parse --show-toplevel 2>$null)".Trim()
if (-not $repoRoot) {
    Write-Stop "the repository could not be read" @(
        "'$repo' is not inside a worktree, so there is nothing to add a worktree to.")
}

. (Join-Path $PSScriptRoot 'push-hooks-guard.ps1')

# --- steps shared by making a tree and taking one ------------------------------
function Invoke-FetchOrStop {
    param([string] $Consequence)
    $fetch = @(& git -C $repoRoot fetch origin --prune 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Stop "git fetch origin failed" @(
            ($fetch | ForEach-Object { "  $_" }),
            'A base that could not be refreshed is not a base: the tree would start from the last',
            "cache this checkout happened to hold. $Consequence")
    }
}

# The settings file is git-ignored and machine-local, so a new tree never has one. The pre-push hook
# reads `mergeWorktree` from it and refuses a develop push from a tree without it, and the host tools
# read the rest; a tree without it is a tree whose first refusal is about a missing file rather than
# about the change.
function Copy-GateSettings {
    param([string] $Tree)
    $settingsSource = Join-Path $repoRoot 'internal/tools/camel-gate.local.json'
    $settingsTarget = Join-Path $Tree 'internal/tools/camel-gate.local.json'
    # A tree switched from inside itself has its settings already: a file cannot be copied onto itself.
    if ([System.IO.Path]::GetFullPath($settingsSource) -ieq [System.IO.Path]::GetFullPath($settingsTarget)) { return }
    if (Test-Path -LiteralPath $settingsSource) {
        Copy-Item -LiteralPath $settingsSource -Destination $settingsTarget -Force
        Write-Host "copied internal/tools/camel-gate.local.json from $repoRoot"
    } else {
        Write-Host "warning: $settingsSource does not exist, so the new tree has no settings file; a develop push from it will be refused until one is written" -ForegroundColor Yellow
    }
}

# Trees a lane may not take, whatever their state: the promotion's publish trees. They are the
# settings' `mergeWorktree` -- the same list the pre-push hook reads as "the one worktree allowed to
# push develop" -- and the publish tree usually sits *inside* the pool's directory. "Detached and
# clean, therefore free" is the pool's own rule, and it hands that tree to a lane; a lane's work there
# leaves the next promotion measuring a whole layer and then refusing to publish, because the publish
# commits its records in that tree. The listing marks one of these `reserved` and the take refuses it,
# so the pool cannot hand it out.
#
# The seat of scripts/fast-lane.mjs is reserved the same way. It is detached and clean between two
# passes, and each pass checks integration out in it: a lane there stops the passes while its work is
# uncommitted, and loses its branch from under it once the work is committed. The seat is the one the
# last pass wrote down.
function Get-FastLaneSeat {
    $common = "$(& git -C $repoRoot rev-parse --path-format=absolute --git-common-dir 2>$null)".Trim()
    if (-not $common) { return '' }
    $file = Join-Path $common 'camel-fast-lane.json'
    if (-not (Test-Path -LiteralPath $file)) { return '' }
    try { ([System.IO.Path]::GetFullPath("$((Get-Content -Raw -LiteralPath $file | ConvertFrom-Json).seat)")).TrimEnd('\', '/') } catch { '' }
}
$fastLaneSeat = Get-FastLaneSeat
function Get-ReservedTrees {
    $file = Join-Path $repoRoot 'internal/tools/camel-gate.local.json'
    if (-not (Test-Path -LiteralPath $file)) { return @() }
    try { $settings = Get-Content -Raw -LiteralPath $file | ConvertFrom-Json } catch { return @() }
    $value = $settings.PSObject.Properties['mergeWorktree']
    if ($null -eq $value) { return @() }
    $text = if ($value.Value -is [System.Array]) { (@($value.Value) | ForEach-Object { "$_" }) -join ';' } else { "$($value.Value)" }
    @(($text -split ';') | Where-Object { "$_".Trim() } | ForEach-Object {
        try { ([System.IO.Path]::GetFullPath("$_".Trim())).TrimEnd('\', '/') } catch { '' }
    } | Where-Object { $_ })
}
$reservedTrees = @(Get-ReservedTrees)
function Test-ReservedTree {
    param([string] $Given)
    $full = ([System.IO.Path]::GetFullPath($Given)).TrimEnd('\', '/')
    ($fastLaneSeat -and $fastLaneSeat -ieq $full) -or (@($reservedTrees | Where-Object { $_ -ieq $full }).Count -gt 0)
}
function Get-ReservedUse {
    param([string] $Given)
    $full = ([System.IO.Path]::GetFullPath($Given)).TrimEnd('\', '/')
    if ($fastLaneSeat -and $fastLaneSeat -ieq $full) { "the fast lane's seat" } else { "the promotion's publish tree" }
}

# The claim "husky exited 0" is about a directory; this claim is about a push. Exits 1 when the guard
# does not answer, and returns the answer when it does.
function Confirm-PushGuard {
    param([string] $Tree, [string] $Target, [string] $Made = 'made')
    $guard = Test-PushHookGuard -Tree $Tree -Target $Target
    if (-not $guard.Ok) {
        Write-Host ''
        Write-Host "STOPPED: the tree at $Tree was $Made but its push guard does not answer (exit 1)" -ForegroundColor Red
        foreach ($line in $guard.Message) { Write-Host "  $line" }
        Write-Host "  What fixes it: cd '$Tree' ; npx husky    -- and check again with -VerifyOnly."
        exit 1
    }
    foreach ($line in $guard.Message) { Write-Host $line }
    $guard
}

# What `git status` says is in a tree, ignored files left out: a tracked change or an untracked file
# that is not ignored. Build outputs are ignored, so they are never in this list.
function Get-TreeContent {
    param([string] $Tree)
    @(& git -C $Tree status --porcelain 2>$null | Where-Object { "$_".Trim() })
}

# The worktrees git lists for this repository other than the main checkout, each with its path, the
# branch it is on (empty when detached) and the commit it is at.
function Get-Worktrees {
    $items = @()
    $current = $null
    foreach ($line in @(& git -C $repoRoot worktree list --porcelain 2>$null)) {
        if ("$line" -match '^worktree (.+)$') {
            if ($current) { $items += $current }
            $current = [ordered] @{ Path = [System.IO.Path]::GetFullPath($Matches[1]); Branch = ''; Head = '' }
        } elseif ($current -and "$line" -match '^HEAD (\S+)') {
            $current.Head = $Matches[1]
        } elseif ($current -and "$line" -match '^branch refs/heads/(.+)$') {
            $current.Branch = $Matches[1]
        }
    }
    if ($current) { $items += $current }
    # The first record is the main checkout, which is never a slot.
    @($items | Select-Object -Skip 1 | ForEach-Object { [pscustomobject] $_ })
}

function Resolve-SlotOrStop {
    param([string] $Given)
    $full = [System.IO.Path]::GetFullPath($Given)
    $match = @(Get-Worktrees | Where-Object { $_.Path.TrimEnd('\', '/') -ieq $full.TrimEnd('\', '/') })
    if ($match.Count -eq 0 -or -not (Test-Path -LiteralPath $full)) {
        Write-Stop "$full is not a worktree of this repository" @(
            "A slot is a linked worktree of $repoRoot (see 'git worktree list'). Nothing was changed.")
    }
    $full
}

function Stop-UnlessEmpty {
    param([string] $Tree, [string] $Doing)
    $content = Get-TreeContent $Tree
    if ($content.Count -gt 0) {
        Write-Stop "the tree at $Tree is not empty of work, so it was not $Doing" @(
            ($content | Select-Object -First 20 | ForEach-Object { "  $_" }),
            'Tracked changes and untracked files that are not ignored are work in progress. Commit or',
            'remove them in that tree first. Nothing was changed.')
    }
}

function Remove-Untracked {
    param([string] $Tree)
    # `-fd` and never `-x`: ignored files are the build outputs the next lane keeps.
    $cleaned = @(& git -C $Tree clean -fd 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Stop "git clean failed in $Tree" @(($cleaned | ForEach-Object { "  $_" }), 'The switch has been made; the tree may hold leftovers.') 1
    }
    foreach ($line in $cleaned) { if ("$line".Trim()) { Write-Host "  $line" } }
}

function Switch-Slot {
    param([string] $Tree, [string[]] $SwitchArgs)
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $out = @(& git -C $Tree switch --quiet @SwitchArgs 2>&1)
    $exit = $LASTEXITCODE
    $ErrorActionPreference = $previous
    if ($exit -ne 0) {
        Write-Stop "git switch failed in $Tree" @(($out | ForEach-Object { "  $_" }), 'Nothing was changed.')
    }
}

# --- the read-only mode: does this tree's guard speak? ------------------------
if ($VerifyOnly) {
    $treeToRead = if ($Path) { $Path } else { $repoRoot }
    $target = if ($Branch) { $Branch } else { 'the branch it pushes' }
    $guard = Test-PushHookGuard -Tree $treeToRead -Target $target
    Write-Host ''
    Write-Host ("push guard at {0}: {1}" -f $guard.Tree, $guard.Kind)
    foreach ($line in $guard.Message) { Write-Host $line }
    if ($guard.Ok) { exit 0 }
    exit 2
}

# --- the pool: a slot is a lease ---------------------------------------------------
# A slot is a lease and not a suggestion. "detached and clean" says nothing about a run that is
# still going on the tree: a slot read that way can be taken while the first run is measuring, and
# both runs then write readings from one checkout -- the first one's `-AsMerge` reading is void and
# its `-Release` is refused. So taking a slot writes a lease (holder, the time, the commit the slot
# was left at and when the lease runs out), a held slot is refused rather than overwritten, a
# release is checked against the holder, and an expired lease is taken over with the old holder's
# readings marked void.
#
# The leases live in the git common directory, not in a worktree, so they are shared by every
# worktree of this repository and never show up as a tracked or untracked change in one.
#
#
# An expired lease is not reclaimed on its own: the next lane to take the slot records the
# takeover ("lease expired, taken over by X at sha Y"), marks the old holder's readings void,
# and gets a fresh lease. A holder is named by CAMEL_SLOT_HOLDER when that is set, and otherwise by
# user@machine:<the lane's own checkout, the resolved -FromCheckout>, the same for every run of
# one lane; user@machine#pid is the last resort when no -FromCheckout is given.
function Get-LeaseStorePath {
    $common = "$(& git -C $repoRoot rev-parse --git-common-dir 2>$null)".Trim()
    if (-not $common) { return $null }
    if (-not [System.IO.Path]::IsPathRooted($common)) { $common = Join-Path $repoRoot $common }
    return (Join-Path $common 'camel-slot-leases.json')
}
function Read-Leases {
    $path = Get-LeaseStorePath
    $out = @{}
    if (-not $path -or -not (Test-Path -LiteralPath $path)) { return $out }
    try { $doc = Get-Content -LiteralPath $path -Raw -ErrorAction Stop | ConvertFrom-Json } catch { return $out }
    if ($doc) { foreach ($prop in $doc.PSObject.Properties) { $out[$prop.Name] = $prop.Value } }
    return $out
}
function Write-Leases {
    param([hashtable] $Leases)
    $path = Get-LeaseStorePath
    if (-not $path) { return }
    $dir = Split-Path -Parent $path
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $ordered = [ordered]@{}
    foreach ($key in ($Leases.Keys | Sort-Object)) { $ordered[$key] = $Leases[$key] }
    ($ordered | ConvertTo-Json -Depth 8) | Set-Content -LiteralPath $path -Encoding utf8
}
# The lease is written while nobody else can write it: a check that only reads would let two lanes
# pass the same test at the same moment and both switch the tree -- which is the accident, one
# layer down. The lock is a file made with CreateNew, which fails when it exists, so it is a mutex
# between processes and not only between threads of one.
function Invoke-UnderLeaseLock {
    param([scriptblock] $Body)
    $path = Get-LeaseStorePath
    if (-not $path) { return (& $Body) }
    $lockPath = "$path.lock"
    $deadline = (Get-Date).AddSeconds(15)
    while ($true) {
        try {
            $stream = [System.IO.File]::Open($lockPath, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
            break
        } catch {
            if ((Get-Date) -gt $deadline) {
                Write-Stop "the lease store is locked" @(
                    "Another process has held $lockPath for more than 15 s. Nothing was changed.",
                    'A lock left behind by a process that died can be removed by hand; it is not a lease.')
            }
            Start-Sleep -Milliseconds 50
        }
    }
    try { return (& $Body) } finally { $stream.Dispose(); Remove-Item -LiteralPath $lockPath -ErrorAction SilentlyContinue }
}
# An instant from the store: PowerShell's JSON reader hands back a DateTime for an ISO string, and a
# DateTime read back as text loses the zone it was written with. Comparing a lease's expiry without
# settling that turned a live lease into an expired one in the same second it was written -- a
# takeover of a slot whose holder was still reading it. Everything is compared in UTC.
function ConvertTo-UtcInstant {
    param($Value)
    if ($null -eq $Value) { return $null }
    if ($Value -is [datetime]) { return $Value.ToUniversalTime() }
    $text = "$Value".Trim()
    $invariant = [System.Globalization.CultureInfo]::InvariantCulture
    if ($text -match '(Z|[+-]\d{2}:?\d{2})$') {
        return [datetime]::Parse($text, $invariant, [System.Globalization.DateTimeStyles]::AdjustToUniversal)
    }
    return [datetime]::Parse($text, $invariant, [System.Globalization.DateTimeStyles]::AssumeUniversal)
}
function Get-HolderName {
    if ($env:CAMEL_SLOT_HOLDER) { return "$($env:CAMEL_SLOT_HOLDER)".Trim() }
    if ($FromCheckout) {
        $lane = [System.IO.Path]::GetFullPath($FromCheckout).TrimEnd('\', '/')
        return ("{0}@{1}:{2}" -f [Environment]::UserName, [Environment]::MachineName, $lane)
    }
    # A lane runs every command from its own tree, so the tree it stands in names it the same way on
    # the call that claims a slot and on the later call that releases it. A process id would not:
    # each call is a new process, and a holder no later call can match is a lease only expiry ends.
    $here = (& git -C (Get-Location).Path rev-parse --show-toplevel 2>$null)
    if ($LASTEXITCODE -ne 0 -or -not $here) { $here = (Get-Location).Path }
    $lane = [System.IO.Path]::GetFullPath("$here".Trim()).TrimEnd('\', '/')
    return ("{0}@{1}:{2}" -f [Environment]::UserName, [Environment]::MachineName, $lane)
}
function Get-LeaseExpiry {
    return (Get-Date).ToUniversalTime().AddMinutes($LeaseMinutes).ToString('o')
}
# A slot that is leased is not free, whatever its tree looks like: the holder's run is what
# the tree is for. Returns the lease (or $null) and never changes anything.
function Get-LeaseOf {
    param([string] $SlotName)
    $leases = Read-Leases
    if ($leases.ContainsKey($SlotName)) { return $leases[$SlotName] }
    return $null
}
function Assert-LeaseFree {
    param([string] $SlotName, [string] $Commit)
    # Read-check-and-write under the lock: the lease is written before the tree is touched, so a
    # second lane sees it at once and is refused; the switch below only confirms the commit.
    Invoke-UnderLeaseLock { Assert-LeaseFreeLocked -SlotName $SlotName -Commit $Commit } | Out-Null
}
function Assert-LeaseFreeLocked {
    param([string] $SlotName, [string] $Commit)
    $leases = Read-Leases
    if (-not $leases.ContainsKey($SlotName)) { Write-Lease -SlotName $SlotName -Commit $Commit; return }
    $lease = $leases[$SlotName]
    $me = Get-HolderName
    $now = (Get-Date).ToUniversalTime()
    $expired = $true
    if ($lease.expiresAt) { try { $expires = ConvertTo-UtcInstant $lease.expiresAt; $expired = ($null -eq $expires) -or ($expires -le $now) } catch { $expired = $true } }
    if ($lease.holder -eq $me) { return }
    if (-not $expired) {
        Write-Stop "the slot '$SlotName' is held" @(
            ("slot {0} is held by {1} until {2}: {3}" -f $SlotName, $lease.holder, $lease.expiresAt, $lease.sha),
            "That holder's run is reading that tree. This script does not take a held slot over and does not overwrite its lease. Nothing was changed.",
            'Wait for it to be released, or take another slot.') 3
    }
    # Expired: the next taker may have it, and the record says so. The old holder's readings are
    # void from this moment -- the tree is about to be switched, so anything it measured after this
    # point was measured on somebody else's checkout.
    $voided = @()
    if ($lease.voided) { $voided = @($lease.voided) }
    $voided += [pscustomobject][ordered]@{
        holder = $lease.holder
        sha = $lease.sha
        claimedAt = $lease.claimedAt
        expiresAt = $lease.expiresAt
        reason = 'lease expired'
        voidedAt = $now.ToString('o')
    }
    $takeover = [pscustomobject][ordered]@{
        holder = $me
        sha = $Commit
        at = $now.ToString('o')
        from = $lease.holder
    }
    $leases[$SlotName] = [pscustomobject][ordered]@{
        slot = $SlotName
        holder = $me
        claimedAt = $now.ToString('o')
        expiresAt = (Get-LeaseExpiry)
        sha = $Commit
        takenOver = $takeover
        voided = $voided
    }
    Write-Leases $leases
    Write-Host ("lease expired, taken over by {0} at {1} (was {2})" -f $me, $Commit, $lease.holder) -ForegroundColor Yellow
}
function Write-Lease {
    param([string] $SlotName, [string] $Commit)
    $leases = Read-Leases
    $now = (Get-Date).ToUniversalTime()
    $previous = if ($leases.ContainsKey($SlotName)) { $leases[$SlotName] } else { $null }
    $entry = [ordered]@{
        slot = $SlotName
        holder = (Get-HolderName)
        claimedAt = $now.ToString('o')
        expiresAt = (Get-LeaseExpiry)
        sha = $Commit
    }
    if ($previous -and $previous.voided) { $entry.voided = $previous.voided }
    if ($previous -and $previous.takenOver) { $entry.takenOver = $previous.takenOver }
    $leases[$SlotName] = [pscustomobject]$entry
    Write-Leases $leases
    Write-Host ("lease: slot {0} held by {1} until {2} at {3}" -f $SlotName, $entry.holder, $entry.expiresAt, $Commit) -ForegroundColor Green
}
function Clear-Lease {
    param([string] $SlotName)
    $leases = Read-Leases
    if (-not $leases.ContainsKey($SlotName)) { return $false }
    $leases.Remove($SlotName)
    Write-Leases $leases
    return $true
}

# --- the pool: which slots are free ---------------------------------------------
if ($Pool) {
    if (-not $NoFetch) { Invoke-FetchOrStop 'Nothing was listed.' }
    $integrationSha = "$(& git -C $repoRoot rev-parse --verify --quiet "$Integration^{commit}" 2>$null)".Trim()
    if (-not $integrationSha) {
        Write-Stop "'$Integration' does not resolve to a commit" @('The listing says whether a branch is merged into it. Nothing was listed.')
    }
    $poolFull = [System.IO.Path]::GetFullPath($Pool).TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar
    $inPool = @(Get-Worktrees | Where-Object { $_.Path.StartsWith($poolFull, [System.StringComparison]::OrdinalIgnoreCase) })
    $reservedHere = @($inPool | Where-Object { Test-ReservedTree $_.Path })
    $slots = @($inPool | Where-Object { -not (Test-ReservedTree $_.Path) })
    Write-Host "pool $($poolFull.TrimEnd('\')): $($slots.Count) worktrees, merged into $Integration at $($integrationSha.Substring(0, 9))"
    foreach ($tree in $reservedHere) {
        Write-Host ("{0,-16} reserved  ({1}; never a slot, whatever its state)" -f (Split-Path -Leaf $tree.Path), (Get-ReservedUse $tree.Path))
    }
    $free = 0
    foreach ($slot in ($slots | Sort-Object Path)) {
        $name = Split-Path -Leaf $slot.Path
        if (-not (Test-Path -LiteralPath $slot.Path)) {
            Write-Host ("{0,-16} missing    (the directory is gone; git worktree prune)" -f $name)
            continue
        }
        $detachedSlot = -not $slot.Branch
        $clean = (Get-TreeContent $slot.Path).Count -eq 0
        $merged = '-'
        if (-not $detachedSlot) {
            & git -C $repoRoot merge-base --is-ancestor $slot.Branch $integrationSha 2>$null
            $merged = if ($LASTEXITCODE -eq 0) { 'yes' } else { 'no' }
        }
        $heldLease = Get-LeaseOf $name
        $isFree = $detachedSlot -and $clean -and (-not $heldLease)
        if ($isFree) { $free++ }
        $where = if ($detachedSlot) { "detached @ $($slot.Head.Substring(0, [Math]::Min(9, $slot.Head.Length)))" } else { $slot.Branch }
        $leaseNote = if ($heldLease) { " leased by $($heldLease.holder) until $($heldLease.expiresAt)" } else { "" }
        Write-Host ("{0,-16} {1,-5} {2,-8} merged={3,-3} {4}{5}" -f $name, $(if ($isFree) { 'free' } elseif ($heldLease) { 'leased' } else { 'busy' }), $(if ($clean) { 'clean' } else { 'dirty' }), $merged, $where, $leaseNote)
    }
    Write-Host "free: $free of $($slots.Count) (a slot is free when it is detached and clean; merged=yes on a branch with no commits of its own is a lane that has just started)"
    exit 0
}

# --- the pool: give a slot back ---------------------------------------------------
if ($Release) {
    $slotPath = Resolve-SlotOrStop $Release
    $releaseName = Split-Path -Leaf $slotPath
    $heldLease = Get-LeaseOf $releaseName
    # The same rule as taking a slot: a lease that has expired no longer holds it, so anyone may
    # release it, and the line says whose lease it was. A live lease is only its holder's to release.
    $leaseExpired = $true
    if ($heldLease -and $heldLease.expiresAt) {
        try { $until = ConvertTo-UtcInstant $heldLease.expiresAt; $leaseExpired = ($null -eq $until) -or ($until -le (Get-Date).ToUniversalTime()) } catch { $leaseExpired = $true }
    }
    if ($heldLease -and $heldLease.holder -ne (Get-HolderName) -and $leaseExpired) {
        Write-Host ("release: the lease of {0} on {1} expired at {2}; releasing it" -f $heldLease.holder, $releaseName, $heldLease.expiresAt)
    }
    if ($heldLease -and $heldLease.holder -ne (Get-HolderName) -and -not $leaseExpired) {
        Write-Stop "the slot '$releaseName' is not yours to release" @(
            ("slot {0} is held by {1} until {2}: only that holder may release it" -f $releaseName, $heldLease.holder, $heldLease.expiresAt),
            'Nothing was changed.') 3
    }
    Stop-UnlessEmpty $slotPath 'released'
    if (-not $NoFetch) { Invoke-FetchOrStop 'Nothing was changed.' }
    $integrationSha = "$(& git -C $repoRoot rev-parse --verify --quiet "$Integration^{commit}" 2>$null)".Trim()
    if (-not $integrationSha) {
        Write-Stop "'$Integration' does not resolve to a commit" @('A slot returns to the integration tip. Nothing was changed.')
    }
    $wasOn = "$(& git -C $slotPath branch --show-current 2>$null)".Trim()
    Switch-Slot $slotPath @('--detach', $integrationSha)
    Remove-Untracked $slotPath
    $left = if ($wasOn) { " (branch $wasOn is left for whoever merged it to delete)" } else { '' }
    if (Clear-Lease $releaseName) { Write-Host "lease: slot $releaseName released" }
    Write-Host "released ${slotPath}: detached at $Integration $($integrationSha.Substring(0, 9))$left" -ForegroundColor Green
    exit 0
}

# --- the pool: take a slot ------------------------------------------------------------
if ($Reuse) {
    if ($Branch -and $Detach) {
        Write-Stop "-Branch and -Detach together" @('A slot is either on a new branch or detached at a commit. Nothing was changed.')
    }
    if (-not $Branch -and -not $Detach) {
        Write-Stop "no -Branch and no -Detach" @('Give the branch the slot switches to, or -Detach <ref>. Nothing was changed.')
    }
    $slotPath = Resolve-SlotOrStop $Reuse
    if ($fastLaneSeat -and (Get-ReservedUse $slotPath) -eq "the fast lane's seat") {
        Write-Stop "$slotPath is the fast lane's seat, not a slot" @(
            'scripts/fast-lane.mjs checks integration out in it at every pass, under whatever is there.',
            'Take a slot the pool lists as free instead. Nothing was changed.')
    }
    if (Test-ReservedTree $slotPath) {
        Write-Stop "$slotPath is the promotion's publish tree, not a slot" @(
            'It is the settings'' mergeWorktree: the tree scripts/promote.mjs checks out the measured',
            'commit in, commits the records in and pushes develop from. A lane in it leaves the next',
            'promotion measuring a whole layer and then refusing to publish.',
            'Take a slot the pool lists as free instead. Nothing was changed.')
    }
    $claimName = Split-Path -Leaf $slotPath
    $claimSha = if ($Detach) { "$Detach" } else { "$Base" }
    Assert-LeaseFree -SlotName $claimName -Commit $claimSha
    Stop-UnlessEmpty $slotPath 'taken'
    if ($Branch -and "$(& git -C $repoRoot rev-parse --verify --quiet "refs/heads/$Branch" 2>$null)".Trim()) {
        Write-Stop "the branch '$Branch' already exists" @(
            'Taking a slot starts a new branch; reusing a name would move whatever is on it. Nothing was changed.')
    }
    if (-not $NoFetch) { Invoke-FetchOrStop 'Nothing was changed.' }
    $reuseRef = if ($Detach) { $Detach } else { $Base }
    $reuseSha = "$(& git -C $repoRoot rev-parse --verify --quiet "$reuseRef^{commit}" 2>$null)".Trim()
    if (-not $reuseSha) {
        Write-Stop "'$reuseRef' does not resolve to a commit" @('The slot has to start from a commit. Nothing was changed.')
    }
    if ($Detach) { Switch-Slot $slotPath @('--detach', $reuseSha) } else { Switch-Slot $slotPath @('-C', $Branch, $reuseSha) }
    Remove-Untracked $slotPath
    $reuseName = if ($Detach) { "detached $Detach" } else { $Branch }
    Write-Host "took ${slotPath} on $reuseName at $($reuseSha.Substring(0, 9))"
    Write-Lease -SlotName $claimName -Commit $reuseSha
    Copy-GateSettings $slotPath
    $guard = Confirm-PushGuard -Tree $slotPath -Target $(if ($Detach) { 'the commit it publishes' } else { $Branch }) -Made 'taken'
    Write-Host ''
    Write-Host "ready: ${slotPath} on $reuseName at $($reuseSha.Substring(0, 9)), hooks at $($guard.HookFile)" -ForegroundColor Green
    exit 0
}

if (-not $Path) {
    Write-Stop "no -Path" @(
        'Give the tree to make, e.g. -Path D:\Projects\Camel-wt\<name>. This script names no default',
        'because a default path is a directory nobody chose, and the tree has to go somewhere a',
        'person can find it again.')
}
if ($Branch -and $Detach) {
    Write-Stop "-Branch and -Detach together" @(
        'A tree is either on a new branch or detached at a commit. Nothing was made.')
}
if (-not $Branch -and -not $Detach) {
    Write-Stop "no -Branch and no -Detach" @(
        'Give the branch the new tree checks out, or -Detach <ref> for a tree at a commit with no branch.',
        'This script names no default: a branch name is a policy, and one invented here would be a',
        'second place that policy is written.')
}
$detached = [bool] $Detach
$checkoutName = if ($detached) { "detached $Detach" } else { $Branch }

$pathFull = [System.IO.Path]::GetFullPath($Path)
if ((Test-Path -LiteralPath $pathFull) -and
    (-not (Test-Path -LiteralPath $pathFull -PathType Container) -or (Get-ChildItem -LiteralPath $pathFull -Force | Select-Object -First 1))) {
    Write-Stop "$pathFull already exists and is not an empty directory" @(
        'A worktree is added to a path that does not exist yet, or to an empty one. Nothing was made.')
}
if (-not $detached -and "$(& git -C $repoRoot rev-parse --verify --quiet "refs/heads/$Branch" 2>$null)".Trim()) {
    Write-Stop "the branch '$Branch' already exists" @(
        "git worktree add -b refuses a branch that exists, and reusing one would move whatever is on it.",
        'Pick the branch this tree is for, or check the tree that already holds it out with',
        '`git worktree list`. Nothing was made.')
}

# --- the base, read after a fetch --------------------------------------------
# The page's command took whatever `origin/develop` the local cache held, which is a tree behind the
# tip by however long since the last fetch, and the first measurement inside it is then a reading
# about a base nobody has.
if (-not $NoFetch) { Invoke-FetchOrStop 'Nothing was made.' }
$startRef = if ($detached) { $Detach } else { $Base }
$baseSha = "$(& git -C $repoRoot rev-parse --verify --quiet "$startRef^{commit}" 2>$null)".Trim()
if (-not $baseSha) {
    Write-Stop "'$startRef' does not resolve to a commit" @(
        "The tree has to start from a commit, and '$startRef' is not one in this repository. Nothing was made.")
}

# --- make it ----------------------------------------------------------------
# git reports progress on stderr; under Windows PowerShell 5.1 a redirected stderr line is an error record,
# which `Stop` turns into a failure of a command that succeeded.
$previousPreference = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$add = if ($detached) {
    @(& git -C $repoRoot worktree add --detach $pathFull $baseSha 2>&1)
} else {
    @(& git -C $repoRoot worktree add $pathFull -b $Branch $baseSha 2>&1)
}
$addExit = $LASTEXITCODE
$ErrorActionPreference = $previousPreference
if ($addExit -ne 0) {
    Write-Stop "git worktree add failed" @(
        ($add | ForEach-Object { "  $_" }),
        "Nothing was made at $pathFull.")
}
Write-Host "made $pathFull on $checkoutName at $($baseSha.Substring(0, 9))"

Copy-GateSettings $pathFull

# --- install the guard ------------------------------------------------------
# Only the repository's own installer is run: husky owns the files in that directory, and a copy
# written by hand here would be a second implementation of the shim, correct until husky changes it.
$hooksPathBefore = "$(& git -C $pathFull config --get core.hooksPath 2>$null)".Trim()

if (-not $NoHusky) {
    # The tree has no `node_modules` of its own until something installs them, so the local binary is
    # tried first (a tree that was set up some other way has it) and `npx` after it. `npx` asks for
    # the version this repository's package.json pins.
    $localHusky = Join-Path $pathFull 'node_modules/.bin/husky'
    $install = if (Test-Path -LiteralPath $localHusky) {
        @{ File = $localHusky; Arguments = @(); How = 'node_modules/.bin/husky' }
    } else {
        @{ File = 'npx'; Arguments = @('--yes', 'husky'); How = 'npx --yes husky' }
    }
    Write-Host "installing hooks: $($install.How)"
    Push-Location $pathFull
    try {
        $installOut = @(& $install.File @($install.Arguments) 2>&1)
        $installExit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    foreach ($line in $installOut) { if ("$line".Trim()) { Write-Host "  $line" } }
    if ($installExit -ne 0) {
        Write-Host ''
        Write-Host "STOPPED: $($install.How) failed with exit $installExit, so the tree at $pathFull is NOT guarded (exit 1)" -ForegroundColor Red
        Write-Host "  The tree is left in place: deleting it would delete whatever is already in it."
        Write-Host "  What fixes it: cd '$pathFull' ; npx husky    -- and check again with -VerifyOnly."
        exit 1
    }
}

$hooksPathAfter = "$(& git -C $pathFull config --get core.hooksPath 2>$null)".Trim()
if ($hooksPathBefore -ne $hooksPathAfter) {
    # `core.hooksPath` is shared by every worktree of this repository, so a step that moves it does
    # something to all of them. Said out loud rather than passed over: the value belongs to the
    # machine, not to the tree that was just made.
    Write-Host "warning: core.hooksPath changed by the install: '$hooksPathBefore' -> '$hooksPathAfter' (that setting is shared by every worktree of this repository)" -ForegroundColor Yellow
}

# --- prove the guard speaks -------------------------------------------------
if ($NoHusky) {
    Write-Host ''
    Write-Host "ready: $pathFull on $checkoutName at $($baseSha.Substring(0, 9)), with no hooks (-NoHusky): a push from it runs no rule" -ForegroundColor Yellow
    exit 0
}
$guard = Confirm-PushGuard -Tree $pathFull -Target $(if ($detached) { 'the commit it publishes' } else { $Branch })

Write-Host ''
Write-Host "ready: $pathFull on $checkoutName at $($baseSha.Substring(0, 9)), hooks at $($guard.HookFile)" -ForegroundColor Green
exit 0



