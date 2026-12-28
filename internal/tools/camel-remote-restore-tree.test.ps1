# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# `camel-remote.ps1` puts the host checkout back on the commit a run reads before every run, on the path
# that skips the fetch and the checkout as well: a modified tracked file or an untracked file an earlier
# run, a probe or a person left in it is discarded, named in the run's output and carried into its
# provenance line, and `build/` and `out/` stay.
#
# This file checks, without a host:
#   1. the generated script's fast path restores (reset --hard, clean with the same excludes as the
#      checkout path), says `restoring <tree> to <sha>: discarding N change(s): ...`, and exports the
#      sentence for the provenance line;
#   2. the restore function, extracted from the tool and run through the bash that ships with git on a
#      temporary repository: tracked and untracked leftovers go, `build/` and `out/` stay, the sentence
#      lists at most ten paths and counts the rest, and a tree that already is the commit prints nothing;
#   3. the provenance line carries the sentence as a `restored` field, and only when there is one.
#
# Usage: pwsh -NoProfile -File internal/tools/camel-remote-restore-tree.test.ps1
# Exit: 0 when every check holds, 1 when one does not.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tool = Join-Path $here 'camel-remote.ps1'
$repoRoot = Split-Path -Parent (Split-Path -Parent $here)

$checks = New-Object System.Collections.ArrayList
function Check([string]$name, [bool]$holds, [string]$detail = '') {
    [void]$checks.Add([pscustomobject]@{ Name = $name; Holds = $holds; Detail = $detail })
}

$src = [System.IO.File]::ReadAllText($tool)

# --- 1. the generated script ------------------------------------------------------------------
$fnStart = $src.IndexOf('note_tree_leftovers() {')
$restoreAt = $src.IndexOf('restore_checkout_tree() {')
Check 'the tool defines note_tree_leftovers and restore_checkout_tree' (($fnStart -ge 0) -and ($restoreAt -gt $fnStart))
$fragment = ''
if ($fnStart -ge 0) {
    $fnEnd = $src.IndexOf("`n}", $restoreAt)
    if ($fnEnd -gt $fnStart) { $fragment = $src.Substring($fnStart, $fnEnd - $fnStart + 2) }
}
Check 'the function resets hard to the target and cleans with the checkout path''s excludes' `
    ($fragment.Contains('git reset -q --hard "`$1"') -and $fragment.Contains('git clean -qfd -e build -e out')) $fragment
Check 'the function reads the list with status --porcelain -unormal before removing anything' `
    (($fragment.IndexOf('status --porcelain -unormal') -ge 0) -and
     ($fragment.IndexOf('status --porcelain -unormal') -lt $fragment.IndexOf('git reset'))) $fragment
Check 'the sentence says restoring <tree> to <sha>: discarding N change(s)' `
    ($fragment -match 'restoring `\$note_dir to `\$note_sha: discarding `\$note_count change\(s\): ') $fragment
$fast = [regex]::Match($src, '(?s)phase_mark fastpath\r?\nif \[ "`\$cur" = ''\$headSha'' \].*?\r?\nelse')
Check 'the fast path restores instead of skipping the restore' `
    ($fast.Success -and $fast.Value.Contains("restore_checkout_tree '`$headSha'") -and
     $fast.Value.Contains('export CAMEL_TREE_RESTORED="`$restored_note"')) $fast.Value
Check 'the fast path no longer depends on the checkout looking clean' `
    ($fast.Success -and -not $fast.Value.Contains('dirty')) $fast.Value

# --- 2. the function on a real repository -----------------------------------------------------
. (Join-Path $here 'git-bash.ps1')
$bash = Get-GitBash
if ($bash -and $fragment -ne '') {
    $work = Join-Path ([System.IO.Path]::GetTempPath()) ("restore-tree-test-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    try {
        $repo = Join-Path $work 'repo'
        New-Item -ItemType Directory -Path $repo | Out-Null
        function G { $ErrorActionPreference = 'Continue'; & git -C $repo -c core.autocrlf=false @args 2>&1 | Out-Null }
        G init --quiet
        G config user.email 'restore@example.invalid'
        G config user.name 'restore'
        New-Item -ItemType Directory -Path (Join-Path $repo 'src') | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $repo 'src/rules.cml'), "original`n")
        G add -A
        G commit --quiet -m 'base'
        $sha = (& git -C $repo rev-parse HEAD).Trim()

        $shell = $fragment.Replace('`$', '$')
        $bashRepo = $repo -replace '\\', '/'
        function Run-Restore([string]$label, [string]$ownerRun = '', [string]$ownerPid = '', [switch]$released) {
            $script = Join-Path $work "$label.sh"
            $ownerLine = ''
            if ($ownerRun) {
                $ownerLine = "tree_previous_record=`"host=test pid=$ownerPid since=2026-12-18T00:00:00Z run=$ownerRun cmd=test`"`n"
            }
            $call = "restore_checkout_tree '$sha'"
            if ($released) { $call = "note_tree_leftovers `"`$R`" '$sha' `"`$tree_previous_record`" released" }
            $text = "set -u`ncd '$bashRepo' || exit 2`nR='$bashRepo'`n" + $ownerLine + $shell +
                "`n$call; rc=`$?`necho `"RC=`$rc`"`necho `"NOTE=`$restored_note`"`n"
            [System.IO.File]::WriteAllText($script, $text, (New-Object System.Text.UTF8Encoding($false)))
            & $bash -n ($script -replace '\\', '/') 2>&1 | Out-Null
            $syntax = $LASTEXITCODE
            $out = (& $bash ($script -replace '\\', '/') 2>&1) -join "`n"
            return [pscustomobject]@{ Out = $out; Syntax = $syntax }
        }

        # what an earlier run leaves: a modified tracked file, an untracked probe, a probe directory,
        # and the checkout's own products
        [System.IO.File]::WriteAllText((Join-Path $repo 'src/rules.cml'), "edited`n")
        [System.IO.File]::WriteAllText((Join-Path $repo '.lane-probe-out.txt'), "probe`n")
        New-Item -ItemType Directory -Path (Join-Path $repo 'test/plans/meanprobe') -Force | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $repo 'test/plans/meanprobe/a.plan.toml'), "x`n")
        New-Item -ItemType Directory -Path (Join-Path $repo 'build') | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $repo 'build/keep.txt'), "kept`n")
        New-Item -ItemType Directory -Path (Join-Path $repo 'out') | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $repo 'out/keep.txt'), "kept`n")

        $first = Run-Restore 'first'
        Check 'the extracted function passes bash -n' ($first.Syntax -eq 0) $first.Out
        Check 'it ends with rc 0' ($first.Out -match '(?m)^RC=0$') $first.Out
        Check 'a modified tracked file is put back' `
            (([System.IO.File]::ReadAllText((Join-Path $repo 'src/rules.cml'))).Trim() -eq 'original') $first.Out
        Check 'an untracked probe file is removed' (-not (Test-Path (Join-Path $repo '.lane-probe-out.txt'))) $first.Out
        Check 'an untracked probe directory is removed' (-not (Test-Path (Join-Path $repo 'test/plans/meanprobe'))) $first.Out
        Check 'build/ and out/ are kept' `
            ((Test-Path (Join-Path $repo 'build/keep.txt')) -and (Test-Path (Join-Path $repo 'out/keep.txt'))) $first.Out
        Check 'the sentence counts three changes and names the paths' `
            (($first.Out -match 'restoring .* to [0-9a-f]{40}: discarding 3 change\(s\): ') -and
             $first.Out.Contains('src/rules.cml') -and $first.Out.Contains('.lane-probe-out.txt') -and
             $first.Out.Contains('test/')) $first.Out
        Check 'build/ and out/ are not in the list' `
            (-not ($first.Out -match 'discarding [^\r\n]*(build/|out/)')) $first.Out
        Check 'the sentence is also what the provenance line is given (NOTE)' `
            ($first.Out -match '(?m)^NOTE=restoring ') $first.Out
        Check 'a leftover with no holder record says so' `
            ($first.Out -match 'no holder record names the run that left them') $first.Out

        # the same sentence with a holder record: it names the run and its pid and says whether that pid is still alive
        [System.IO.File]::WriteAllText((Join-Path $repo 'src/rules.cml'), "left by a live run`n")
        $live = Run-Restore 'owner-live' 'live-run' '$$'
        Check 'a leftover whose holder record names a live pid says the run is still running' `
            ($live.Out -match 'left by run live-run, pid [0-9]+, which is still running') $live.Out
        [System.IO.File]::WriteAllText((Join-Path $repo 'src/rules.cml'), "left by a run that is ending`n")
        $returned = Run-Restore 'owner-released' 'ending-run' '$$' -released
        Check 'a run that gave the slot back and is still ending is not said to be running' `
            (($returned.Out -match 'left by run ending-run, pid [0-9]+, which had given the slot back') -and
             -not ($returned.Out -match 'still running')) $returned.Out
        [System.IO.File]::WriteAllText((Join-Path $repo 'src/rules.cml'), "left by an ended run`n")
        $dead = Run-Restore 'owner-dead' 'ended-run' '999999'
        Check 'a leftover whose holder record names a dead pid says the run has ended' `
            ($dead.Out -match 'left by run ended-run, pid 999999, which has ended') $dead.Out

        # a tree that already is the commit: nothing printed, nothing to record
        $second = Run-Restore 'second'
        Check 'a tree that already is the commit prints nothing and records nothing' `
            ((-not ($second.Out -match 'restoring')) -and ($second.Out -match '(?m)^NOTE=$') -and ($second.Out -match '(?m)^RC=0$')) $second.Out
        Check 'build/ and out/ are still kept after a second restore' `
            ((Test-Path (Join-Path $repo 'build/keep.txt')) -and (Test-Path (Join-Path $repo 'out/keep.txt'))) $second.Out

        # more than ten paths: ten named, the rest counted
        foreach ($i in 1..13) { [System.IO.File]::WriteAllText((Join-Path $repo "junk$i.txt"), "j`n") }
        $third = Run-Restore 'third'
        Check 'more than ten changes name ten and count the rest' `
            (($third.Out -match 'discarding 13 change\(s\): ') -and ($third.Out -match ', \+3 more') -and
             (@([regex]::Matches(($third.Out -split "`n" | Where-Object { $_ -match 'discarding' } | Select-Object -First 1), 'junk\d+\.txt')).Count -eq 10)) $third.Out
        Check 'those files are gone too' `
            (@(Get-ChildItem -LiteralPath $repo -Filter 'junk*.txt').Count -eq 0) $third.Out

        # --- the slot tree: a copy of the checkout, repository included ---------------------------
        $sm = [regex]::Match($src, "(?s)(    slot_note=''.*?-exec chmod u\+rwx \{\} \\;)")
        $ym = [regex]::Match($src, '(?s)# >>> slot_tree_sync.*?(?=# <<< slot_tree_sync)')
        Check 'the slot tree step names the leftovers and the sync takes them away' `
            ($sm.Success -and $ym.Success) 'the slot tree step or the sync is not where this test reads it'
        if ($sm.Success -and $ym.Success) {
            $slotTree = Join-Path $work 'slot'
            Copy-Item -LiteralPath $repo -Destination $slotTree -Recurse
            $bashSlot = $slotTree -replace '\\', '/'
            # what a probe leaves in a slot tree: a modified tracked file, a dotfile, a directory, and the slot's own build/out
            [System.IO.File]::WriteAllText((Join-Path $slotTree 'src/rules.cml'), "probe edit`n")
            [System.IO.File]::WriteAllText((Join-Path $slotTree '.lane-probe-out.txt'), "probe`n")
            New-Item -ItemType Directory -Path (Join-Path $slotTree 'test/plans/meanprobe') -Force | Out-Null
            [System.IO.File]::WriteAllText((Join-Path $slotTree 'test/plans/meanprobe/b.txt'), "x`n")
            $prune = $sm.Groups[1].Value.Replace('`$', '$').Replace('$headSha', $sha)
            $sync = "slot_tree_is_mine() { return 0; }`n" + $ym.Value.Replace('`$', '$') + "`nslot_tree_sync '$($repo -replace '\\', '/')' '$bashSlot' probe"
            $script = Join-Path $work 'slot.sh'
            $text = "set -u`nslot_tree='$bashSlot'`nslot_previous_holder='host=test pid=999999 since=2026-12-18T00:00:00Z run=slot-owner cmd=test'`n" + $shell + "`n" + $prune + "`n" + $sync + "`necho `"LEFT=`$(cd '$bashSlot' && git status --porcelain -unormal | grep -vE 'build|out' | paste -sd' ' -)`"`necho `"EXPORT=`${CAMEL_TREE_RESTORED:-}`"`n"
            [System.IO.File]::WriteAllText($script, $text, (New-Object System.Text.UTF8Encoding($false)))
            $slotOut = (& $bash ($script -replace '\\', '/') 2>&1) -join "`n"
            Check 'the slot tree is the checkout again' ($slotOut -match '(?m)^LEFT=\s*$') $slotOut
            Check 'the slot tree leftovers are named with the restoring sentence' `
                (($slotOut -match 'restoring .*/slot to [0-9a-f]{40}: discarding 3 change\(s\): ') -and
                 $slotOut.Contains('src/rules.cml') -and $slotOut.Contains('.lane-probe-out.txt')) $slotOut
            Check 'the slot tree sentence names the run that left the changes and that it has ended' `
                ($slotOut -match 'left by run slot-owner, pid 999999, which has ended') $slotOut
            Check 'the sentence is exported for the provenance line' ($slotOut -match '(?m)^EXPORT=restoring ') $slotOut
        }
    } finally {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
} else {
    Write-Host 'SKIP  the restore could not be run: no bash from git here, or the tool carries no function'
}

# --- 3. the provenance line -------------------------------------------------------------------
$node = Get-Command node -ErrorAction SilentlyContinue
if ($node) {
    $modUrl = ([System.Uri](Join-Path $repoRoot 'test/tools/provenance.mjs')).AbsoluteUri
    $js = "import('$modUrl').then(m => { const s = 'restoring /t to abc: discarding 1 change(s): a.txt'; " +
          "console.log(JSON.stringify([m.treeRestoredMark({}), m.treeRestoredMark({ CAMEL_TREE_RESTORED: '  ' }), m.treeRestoredMark({ CAMEL_TREE_RESTORED: s })])) })"
    $got = (& node -e $js 2>&1) -join "`n"
    Check 'the provenance line has no restored field when nothing was discarded' ($got.Contains('["","",')) $got
    Check 'the provenance line carries the sentence as a restored field' `
        ($got.Contains('" | restored restoring /t to abc: discarding 1 change(s): a.txt"')) $got
} else {
    Write-Host 'SKIP  node is not on PATH: the provenance field was not read'
}
$rt = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'test/tools/run-tests.mjs'))
Check 'run-tests prints the restored field on the [provenance] line' `
    ($rt -match '\[provenance\]\$\{COLORS\.reset\} \$\{readProvenance\(options\)\}\$\{treeRestoredMark\(\)\}') 'run-tests.mjs does not append treeRestoredMark()'

# --- 4. the -AsMerge check for uncommitted paths ----------------------------------------------
$am = [regex]::Match($src, '\$dirty = @\((git -C \$Path status --porcelain [^\r\n]*?) \| Where-Object')
Check 'the -AsMerge check reads status with the mode attached (-unormal)' `
    ($am.Success -and $am.Groups[1].Value.Contains('-unormal') -and -not $am.Groups[1].Value.Contains('-u normal')) 'the -AsMerge dirty check is not written with -unormal'
if ($am.Success) {
    $asWork = Join-Path ([System.IO.Path]::GetTempPath()) ("asmerge-test-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $asWork | Out-Null
    try {
        $Path = Join-Path $asWork 'seat'
        New-Item -ItemType Directory -Path $Path | Out-Null
        function Seat([string[]]$a) { $ErrorActionPreference = 'Continue'; & git -C $Path -c core.autocrlf=false @a 2>&1 | Out-Null }
        Seat @('init', '--quiet'); Seat @('config', 'user.email', 'a@example.invalid'); Seat @('config', 'user.name', 'a')
        [System.IO.File]::WriteAllText((Join-Path $Path 'a.txt'), "a`n")
        Seat @('add', '-A'); Seat @('commit', '--quiet', '-m', 'base')
        $expr = '@(' + $am.Groups[1].Value + ' | Where-Object { "$_".Trim() -ne [string]::Empty })'
        $clean = @(Invoke-Expression $expr)
        Check 'the -AsMerge check accepts a clean seat' ($clean.Count -eq 0) ($clean -join "`n")
        [System.IO.File]::WriteAllText((Join-Path $Path 'a.txt'), "changed`n")
        $dirtyList = @(Invoke-Expression $expr)
        Check 'the -AsMerge check refuses a seat with an uncommitted tracked change' ($dirtyList.Count -eq 1) ($dirtyList -join "`n")
        $old = @(& git -C $Path status --porcelain -u normal 2>$null | Where-Object { "$_".Trim() -ne '' })
        Check 'the old spelling (-u normal) listed nothing for the same seat' ($old.Count -eq 0) ($old -join "`n")
    } finally {
        Remove-Item -LiteralPath $asWork -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- report -----------------------------------------------------------------------------------
$failed = 0
foreach ($one in $checks) {
    if ($one.Holds) {
        Write-Host ("ok    {0}" -f $one.Name)
    } else {
        $failed += 1
        Write-Host ("FAIL  {0}" -f $one.Name)
        if ($one.Detail) { Write-Host ("      {0}" -f ($one.Detail -split "`n" -join "`n      ")) }
    }
}
Write-Host ("camel-remote restore tree: {0} of {1} check(s) hold" -f ($checks.Count - $failed), $checks.Count)
exit ($(if ($failed -eq 0) { 0 } else { 1 }))
