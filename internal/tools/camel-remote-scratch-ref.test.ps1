# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# `camel-remote.ps1` stages the commit a run reads on the build host under a ref that belongs to the run,
# not to the branch: `refs/camel-scratch/<run id>`. It used to stage it under the branch's own name
# (`refs/heads/<branch>`), which is the namespace the push hook protects with no-force-push: a run
# started after a killed run stages a merge commit whose parents are not the old ref's, that reads as a
# non-fast-forward, and the push is refused with `refusing to push <sha> to refs/heads/<branch>: ... is
# not an ancestor of ...` before anything leaves this machine (`git exit 1`, and the ref had to be
# deleted by hand before the next attempt could start).
#
# This file checks the three things the change has to hold, without a host:
#   1. the name is the run's own and every place that stages, fetches or checks out names it
#      (`$scratchRef`, `refs/camel-scratch/<run id>`, the push refspec, the host fetch and checkout);
#   2. the sweep that runs at the start of every run removes a scratch ref a killed run left, and only
#      an old one -- a fresh ref is kept, and the run's own name is never removed however old it is;
#   3. the run deletes its own ref when it ends, on every path (the `finally` block).
#
# The sweep is bash inside `$cleanupGuard`, so it is extracted from the tool and run through the bash
# that ships with git (`git-bash.ps1`). The behaviour check needs no remote: a local repository with
# loose refs is enough, and the age of a ref is the mtime of its loose file, which the test sets.
#
# Usage: pwsh -NoProfile -File internal/tools/camel-remote-scratch-ref.test.ps1
# Exit: 0 when every check holds, 1 when one does not.

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tool = Join-Path $here 'camel-remote.ps1'

$checks = New-Object System.Collections.ArrayList
function Check([string]$name, [bool]$holds, [string]$detail = '') {
    [void]$checks.Add([pscustomobject]@{ Name = $name; Holds = $holds; Detail = $detail })
}

$src = [System.IO.File]::ReadAllText($tool)

# --- 1. the name, and every place that has to use it -----------------------------------------
Check 'the staged ref is named per run, in a namespace of its own' `
    ($src -match '\$scratchRef = "refs/camel-scratch/\$\(\$run\.runId\)"') 'no $scratchRef = "refs/camel-scratch/<run id>" in the tool'
Check 'nothing stages under refs/heads any more' `
    (-not ($src -match 'refs/heads/\$branch')) 'a refs/heads/$branch refspec is still in the tool'
Check 'the push sends the commit to that ref' `
    ($src -match '\$\{commit\}:\$scratchRef') 'the -AsMerge/detached push refspec does not name $scratchRef'
Check 'the push sends a branch to that ref' `
    ($src -match '\$\{branch\}:\$scratchRef') 'the branch push refspec does not name $scratchRef'
Check 'the host fetches that ref by name' `
    ($src -match 'git fetch -q origin "\+\$\{scratchRef\}:\$\{scratchRef\}"') 'the host fetch does not bring refs/camel-scratch/<run id>'
Check 'the host checks that ref out' `
    ($src -match "git checkout -q -f -B '\`$branch' '\`$scratchRef'") 'the host checkout still reads the branch ref'
Check 'the sweep runs at the start of every run and is told this run''s own name' `
    ($src.Contains('cleanup_camel_scratch "`$HOME/$($cfg.hostBareRepo)" ''1440'' ''$($run.runId)''')) 'no cleanup_camel_scratch call with a day''s grace and the run id'
Check 'the checkout drops its own copy of the ref once it is on it' `
    ($src.Contains("git update-ref -d '`$scratchRef'")) 'the host checkout keeps one local ref per run'
Check 'the run deletes its own ref when it ends' `
    ($src -match 'update-ref -d "\$scratchRef"' -or $src -match 'update-ref -d \`"\$scratchRef\`"') 'the finally block does not delete $scratchRef'

# --- 2. the sweep, extracted and run through a real bash -------------------------------------
$m = [regex]::Match($src, "(?s)\`$cleanupGuard = @'\r?\n(.*?)\r?\n'@")
Check 'camel-remote.ps1 carries the cleanup guard as a single-quoted here-string' $m.Success
$guard = if ($m.Success) { $m.Groups[1].Value } else { '' }
$start = $guard.IndexOf('cleanup_camel_scratch() {')
$fragment = ''
if ($start -ge 0) {
    $end = $guard.IndexOf("`n}", $start)
    if ($end -gt $start) { $fragment = $guard.Substring($start, $end - $start + 2) }
}
Check 'the guard carries cleanup_camel_scratch()' ($fragment -ne '')

. (Join-Path $here 'git-bash.ps1')
$bash = Get-GitBash
if ($bash -and $fragment -ne '') {
    $work = Join-Path ([System.IO.Path]::GetTempPath()) ("scratch-ref-test-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    try {
        $repo = Join-Path $work 'repo'
        New-Item -ItemType Directory -Path $repo | Out-Null
        $git = { param([string[]]$a) & git -C $repo @a 2>&1 | Out-Null }
        & git -C $repo init --quiet 2>&1 | Out-Null
        & git -C $repo config user.email 'scratch@example.invalid' 2>&1 | Out-Null
        & git -C $repo config user.name 'scratch' 2>&1 | Out-Null
        # A warning about line endings would end this script under Windows PowerShell.
        & git -C $repo config core.autocrlf false 2>&1 | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $repo 'a.txt'), "a`n")
        & git -C $repo add -A 2>&1 | Out-Null
        & git -C $repo commit --quiet -m 'a base' 2>&1 | Out-Null
        $sha = (& git -C $repo rev-parse HEAD).Trim()
        foreach ($ref in @('refs/camel-scratch/111-20260101000000', 'refs/camel-scratch/222-20260301000000', 'refs/camel-scratch/333-20260101000000')) {
            & git -C $repo update-ref $ref $sha 2>&1 | Out-Null
        }
        # The sweep reads `<bare>/refs/camel-scratch/<name>`, so it is given the git directory itself: a
        # non-bare repository keeps the same layout one level down, and its refs are loose as well.
        $gitDir = Join-Path $repo '.git'
        # two days old: the killed run's ref, and the run's own name (which must be kept anyway)
        $twoDaysAgo = (Get-Date).AddDays(-2)
        (Get-Item (Join-Path $gitDir 'refs/camel-scratch/111-20260101000000')).LastWriteTime = $twoDaysAgo
        (Get-Item (Join-Path $gitDir 'refs/camel-scratch/333-20260101000000')).LastWriteTime = $twoDaysAgo
        $bashRepo = $gitDir -replace '\\', '/'
        $script = Join-Path $work 'sweep.sh'
        $text = "set -u`n" + $fragment + "`ncleanup_camel_scratch '$bashRepo' 1440 '333-20260101000000'`n"
        [System.IO.File]::WriteAllText($script, $text, (New-Object System.Text.UTF8Encoding($false)))
        $said = (& $bash ($script -replace '\\', '/') 2>&1) -join "`n"
        & $bash -n ($script -replace '\\', '/') 2>&1 | Out-Null
        Check 'the extracted sweep passes bash -n' ($LASTEXITCODE -eq 0) $said
        $left = @(& git -C $repo for-each-ref --format='%(refname)' refs/camel-scratch | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
        Check 'a scratch ref a killed run left, a day old, is removed' (-not ($left -contains 'refs/camel-scratch/111-20260101000000')) ($left -join ' ')
        Check 'a fresh scratch ref is kept' ($left -contains 'refs/camel-scratch/222-20260301000000') ($left -join ' ')
        Check 'the run''s own name is kept however old it looks' ($left -contains 'refs/camel-scratch/333-20260101000000') ($left -join ' ')
        Check 'the sweep says what it kept and what it removed' ($said -match 'scratch refs: kept 2, removed 1') $said
    } finally {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
} else {
    Write-Host 'SKIP  the sweep could not be run: no bash from git here, or the guard carries no function'
}

# --- 4. the commit the fast path compares against, and the tree the plan stage asserts --------
# A merge reading reads a commit that is not the branch's tip. The fast path compared the host
# checkout against `HEAD` (the tip), so a checkout left on the tip skipped the fetch and the forced
# checkout and ran the tip's sources while the selection was made against the tip the reading names.
# These checks hold the two places: what the fast path compares against, and the assertion that the
# tree under test is the tree the reading names, where a refusal produces no [SUMMARY].
Check 'the fast path compares against the commit being read, not HEAD' `
    ($src -match '(?m)^\s*\$headSha = \$commit\s*$') 'no `$headSha = $commit` in the tool'
Check 'the tree of that commit is computed for the host to hold itself to' `
    ($src -match '\$expectedTree = \(git -C \$Path rev-parse "\$commit\^\{tree\}"\)\.Trim\(\)') 'no $expectedTree'
Check 'the plan stage asserts HEAD^{tree} against it and refuses, printing both' `
    (($src -match "refusing to plan: the checkout's tree is not the tree this reading names") -and
     ($src -match 'HEAD\^\{tree\}') -and ($src -match "TREE_STATE=wrong-tree") -and ($src -match '(?m)^\s*exit 9\s*$') -and
     ($src -match 'the reading names: commit') -and ($src -match 'the checkout has: commit')) 'the assertion block is not all there'
Check 'the reading header prints the commit and its tree' `
    (($src -match '\$asMergeTreeSha = if \(\$asMergeTree\)') -and ($src -match 'reading tree = \$asMergeReading\$asMergeSha\$asMergeTreeSha')) 'the header does not print tree='

# The assertion is bash inside the generated host script, so run it: a repository whose HEAD is one
# tree while the reading names another must be refused (exit 9, both trees printed); with the two
# trees equal it must pass through untouched.
$blockText = ''
$blockStart = $src.IndexOf("head_tree=")
if ($blockStart -ge 0) {
    $blockEnd = $src.IndexOf("`nfi`n", $blockStart)
    if ($blockEnd -gt $blockStart) { $blockText = $src.Substring($blockStart, $blockEnd + 4 - $blockStart) }
}
if (-not $bash -or $blockText -eq '') {
    Write-Host 'SKIP  the assertion could not be run: no bash from git here, or the block was not found'
} else {
    $work = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-assert-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $work | Out-Null
    try {
        $repo = Join-Path $work 'repo'
        New-Item -ItemType Directory -Path $repo | Out-Null
        & git -C $repo init -q 2>&1 | Out-Null
        & git -C $repo config user.email 't@example.com'
        & git -C $repo config user.name 't'
        Set-Content -LiteralPath (Join-Path $repo 'a.txt') -Value 'one'
        & git -C $repo add -A 2>&1 | Out-Null
        & git -C $repo commit -q -m 'one' 2>&1 | Out-Null
        $treeOne = (& git -C $repo rev-parse 'HEAD^{tree}').Trim()
        Set-Content -LiteralPath (Join-Path $repo 'a.txt') -Value 'two'
        & git -C $repo commit -q -am 'two' 2>&1 | Out-Null
        $treeTwo = (& git -C $repo rev-parse 'HEAD^{tree}').Trim()
        $body = $blockText.Replace('`$', '$').Replace('$headSha', 'deadbeefdeadbeefdeadbeefdeadbeefdeadbeef')
        function RunAssert([string]$expected, [string]$scriptPath) {
            $text = "set -u`ncd '$($repo -replace '\\', '/')'`n" + $body.Replace('$expectedTree', $expected) + "`necho REACHED_PAST_THE_ASSERTION`n"
            [System.IO.File]::WriteAllText($scriptPath, $text, (New-Object System.Text.UTF8Encoding($false)))
            $said = (& $bash ($scriptPath -replace '\\', '/') 2>&1) -join "`n"
            [pscustomobject]@{ Exit = $LASTEXITCODE; Said = $said }
        }
        $wrong = RunAssert $treeOne (Join-Path $work 'wrong.sh')
        Check 'a checkout on another tree is refused before the plan' ($wrong.Exit -eq 9) ("exit " + $wrong.Exit + "`n" + $wrong.Said)
        Check 'the refusal prints the tree the reading names and the tree the checkout has' `
            (($wrong.Said -match [regex]::Escape($treeOne)) -and ($wrong.Said -match [regex]::Escape($treeTwo)) -and ($wrong.Said -match 'TREE_STATE=wrong-tree')) $wrong.Said
        Check 'it does not reach the plan stage' (-not ($wrong.Said -match 'REACHED_PAST_THE_ASSERTION')) $wrong.Said
        $right = RunAssert $treeTwo (Join-Path $work 'right.sh')
        Check 'a checkout on the tree the reading names passes through' (($right.Exit -eq 0) -and ($right.Said -match 'REACHED_PAST_THE_ASSERTION')) ("exit " + $right.Exit + "`n" + $right.Said)
    } finally {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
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
Write-Host ("camel-remote scratch ref: {0} of {1} check(s) hold" -f ($checks.Count - $failed), $checks.Count)
exit ($(if ($failed -eq 0) { 0 } else { 1 }))