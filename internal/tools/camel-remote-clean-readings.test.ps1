# A reading is not part of a checkout, and `-Clean` must not decide that evidence is deleted.
#
# The trouble this answers: `-Clean` removes the host checkout with `rm -rf`, and a run's reading
# lives in that checkout (`test/results/log/<run id>/`). The run copies what it wrote into
# `~/<workroot>/.readings/<run id>/` -- `plan/` right after the plan, `late/` before the scratch
# goes -- but a checkout cleared between the run and somebody reading it took whatever the copy
# missed with it. So the copy and `-Clean` are one rule, from one function
# (`camel-remote-fetch.ps1#New-CamelSaveReadingsCommand`): *every* run directory the checkout holds
# is saved beside it before anything is removed, and a post-stage runner's own directory (the gpu
# observation starts runner invocations of its own) is saved by its own run id rather than left with
# the tree.
#
# What is checked here, without a host and without a build:
#   1. the fragment saves every run directory, not just the one whose name the caller knows;
#   2. the tool runs the fragment *before* its `rm -rf`, in both places that remove a checkout-side
#      reading (the run script and `-Clean`), and both places use the same fragment;
#   3. planted the way the host is laid out, the fragment followed by the removal leaves the run's
#      `summary.json` readable under `.readings/<run id>/` -- the criterion the change exists for.
#
#   powershell -NoProfile -File internal/tools/camel-remote-clean-readings.test.ps1

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$helper = Join-Path $PSScriptRoot 'camel-remote-fetch.ps1'
. $helper
. (Join-Path $PSScriptRoot 'git-bash.ps1')
$bash = Get-GitBash

$script:failed = 0
$script:checked = 0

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

Write-Host 'camel-remote-clean-readings: a reading survives the checkout it was taken in'

# --- 1. the fragment: every run directory, saved under its own id ---------------------------
$fragment = New-CamelSaveReadingsCommand -LogRoot '"$R/test/results/log"' -ReadingsRoot '"$readings"'
Check 'the save fragment walks every run directory the checkout holds' `
    (($fragment -like '*for camel_run_dir in "$R/test/results/log"/*; do*') -and
     ($fragment -like '*camel_run=$(basename "$camel_run_dir")*')) $fragment
Check 'the save fragment writes into the readings root, under the run id and `late/`' `
    (($fragment -like '*mkdir -p "$readings"/"$camel_run/late"*') -and
     ($fragment -like '*cp -a -n "$camel_run_dir/." "$readings"/"$camel_run/late/"*')) $fragment
Check 'the save fragment never removes anything' `
    (($fragment -notmatch '(?m)^\s*rm\b') -and ($fragment -notmatch 'mv\s')) $fragment
$refused = ''
try {
    New-CamelSaveReadingsCommand -LogRoot '' -ReadingsRoot 'x' | Out-Null
} catch {
    $refused = $_.Exception.Message
}
Check 'a save point with no roots is refused, not written as an empty fragment' ($refused -ne '') $refused
$dotRun = New-CamelSaveReadingsCommand -LogRoot '"$d/test/results/log"' -ReadingsRoot '"$root/.readings"'
Check 'the same function serves -Clean (a checkout named $d, readings beside it)' `
    (($dotRun -like '*"$d/test/results/log"/*') -and ($dotRun -like '*"$root/.readings"/"$camel_run/late"*')) $dotRun

# --- 2. the two places that remove a checkout-side reading run this fragment first -----------
# The tool's text: the fragment is inserted as one variable (so the bash is exactly what the
# function wrote) and the removal follows it. Reading the text is the honest check here -- the
# script's own host path cannot be run without a host -- and the behavioural half is part 3.
$tool = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
Check 'the run script saves the reading before it removes its scratch' `
    ($tool -match '(?s)\n\$saveReadings\r?\ncase "`\$\{orphan_copy.*?rm -rf \x27\$remoteScratch\x27') 'the fragment is not between the plan and the scratch removal'
Check 'the run script keeps the reason on the line that inserts it (this run, not the history)' `
    ($tool -match '(?s)the run directories this run wrote are.*?\$saveReadings') 'the comment does not say which directories are saved'
Check 'the run script tells the save point what this run wrote (a stamp it touches before the plan)' `
    (($tool -match '\$saveReadings = New-CamelSaveReadingsCommand .* -Newer ''"\$R/\.readings-newer-than"''') -and
     ($tool -match '(?s)readings-newer-than.*?__CAMEL_REMOTE_PLAN_START__')) 'the stamp is not passed or not touched before the plan'
Check '`-Clean` saves the reading before it removes the checkout' `
    ($tool -match '(?s)\$cleanSaveReadings\s*\r?\n# Never gate the removal.*?rm -rf "`\$d"') 'the fragment is not before the removal'
Check '`-Clean` still counts the readings that live beside the checkouts' `
    ($tool -match '(?s)readings kept: `\$kept run director\(ies\)') 'the kept-readings line is gone'
Check 'both callers take the fragment from the one function' `
    (($tool -match '\$saveReadings = New-CamelSaveReadingsCommand -LogRoot ''"\$R/test/results/log"'' -ReadingsRoot ''"\$readings"''') -and
     ($tool -match '\$cleanSaveReadings = New-CamelSaveReadingsCommand -LogRoot ''"\$d/test/results/log"'' -ReadingsRoot ''"\$root/.readings"''')) 'the two insertions do not use the same function'
Check 'the post-stage runs are why: the comment says the gpu observation starts its own runs' `
    ($tool -match '(?s)post-stage runs \(the gpu observation.*?stay readable') 'the post-stage reason is not recorded'

# --- 3. planted like the host: save, remove the checkout, read the run again -----------------
if ($null -eq $bash) {
    Write-Host '  SKIP  the save fragment against a planted host layout: no Git for Windows bash found'
} else {
    $work = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-clean-readings-' + [guid]::NewGuid().ToString('N'))
    try {
        $root = Join-Path $work 'camel-work'
        $checkout = Join-Path $root 'transforms-skeleton'
        $readings = Join-Path $root '.readings'
        $own = '20261206_101500_4242_own1'
        $post = '20261206_102800_8888_post'
        foreach ($run in @($own, $post)) {
            New-Item -ItemType Directory -Path (Join-Path $checkout "test/results/log/$run/fail/case.nvm") -Force | Out-Null
            Set-Content -LiteralPath (Join-Path $checkout "test/results/log/$run/summary.json") -Value ('{"run":"' + $run + '"}')
            Set-Content -LiteralPath (Join-Path $checkout "test/results/log/$run/fail/case.nvm/stdout.txt") -Value ("STDOUT-OF-$run")
        }
        # The plan stage already saved its copy for the run it knew about: the fragment must add the
        # later stages and the post-stage run, and must not overwrite the plan's copy.
        New-Item -ItemType Directory -Path (Join-Path $readings "$own/plan") -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $readings "$own/plan/summary.json") -Value '{"run":"plan-copy"}'

        $treePosix = ($checkout -replace '\\', '/')
        $readingsPosix = ($readings -replace '\\', '/')
        $scriptText = "d='$treePosix'`nroot='$root'`n" +
            "# the `-Clean` fragment, then the removal its own script does`n" +
            $dotRun.Replace('"$d/test/results/log"', "'$treePosix/test/results/log'").Replace('"$root/.readings"', "'$readingsPosix'") +
            "`nrm -rf `"`$d`"`n"
        $file = Join-Path $work 'clean.sh'
        [System.IO.File]::WriteAllText($file, ($scriptText -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        $out = (& $bash $file.Replace('\', '/') | Out-String)
        Write-Host ($out -split "`n" | Where-Object { $_ -match 'readings:' } | ForEach-Object { "        $_" }) -Separator "`n"

        Check '-Clean removed the checkout' (-not (Test-Path -LiteralPath $checkout)) $work
        Check "the run's reading is still readable after -Clean (summary.json)" `
            (Test-Path -LiteralPath (Join-Path $readings "$own/late/summary.json")) (Get-ChildItem -LiteralPath $readings -Recurse -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) -join ', '
        Check 'and the plan stage copy was not overwritten by the later copy' `
            ((Get-Content -LiteralPath (Join-Path $readings "$own/plan/summary.json") -Raw) -match 'plan-copy') ''
        Check 'and the later stages'' failure log came with it' `
            (Test-Path -LiteralPath (Join-Path $readings "$own/late/fail/case.nvm/stdout.txt")) ''
        Check 'and a post-stage run of its own (the gpu observation) is readable by its own id' `
            (Test-Path -LiteralPath (Join-Path $readings "$post/late/summary.json")) ''
        Check 'and the -Clean output says which runs it saved' `
            (($out -like '*saved run 20261206_101500_4242_own1*') -and ($out -like '*saved run 20261206_102800_8888_post*')) $out
    } finally {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}


# --- 4. saving a reading does not save the checkout's history with it ------------------------
if ($null -eq $bash) {
    Write-Host '  SKIP  the run path saves only this run: no Git for Windows bash found'
} else {
    $work3 = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-run-save-' + [guid]::NewGuid().ToString('N'))
    try {
        $tree3 = Join-Path $work3 'println-void'
        $readings3 = Join-Path $work3 '.readings'
        $oldRun = '20261101_000000_1_old1'
        $ownRun = '20261207_023000_8988_own1'
        New-Item -ItemType Directory -Path (Join-Path $tree3 "test/results/log/$oldRun") -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $tree3 "test/results/log/$oldRun/summary.json") -Value '{"run":"old"}'
        # The stamp the run script touches before its plan: the old directory stands before it, this
        # run's own directory after it, which is exactly what tells the two apart.
        $stamp = Join-Path $work3 'stamp'
        Set-Content -LiteralPath $stamp -Value 'x'
        Start-Sleep -Milliseconds 1200
        New-Item -ItemType Directory -Path (Join-Path $tree3 "test/results/log/$ownRun/late") -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $tree3 "test/results/log/$ownRun/summary.json") -Value '{"run":"own"}'
        $treePosix3 = ($tree3 -replace '\\', '/')
        $readingsPosix3 = ($readings3 -replace '\\', '/')
        $stampPosix = ($stamp -replace '\\', '/')
        $runFragment = New-CamelSaveReadingsCommand -LogRoot '"$R/test/results/log"' -ReadingsRoot '"$readings"' -Newer '"$R/.readings-newer-than"'
        $scriptText3 = "R='$treePosix3'`nreadings='$readingsPosix3'`n" +
            $runFragment.Replace('"$R/test/results/log"', "'$treePosix3/test/results/log'").Replace('"$readings"', "'$readingsPosix3'").Replace('"$R/.readings-newer-than"', "'$stampPosix'") + "`n"
        $file3 = Join-Path $work3 'save.sh'
        [System.IO.File]::WriteAllText($file3, ($scriptText3 -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        $out3 = (& $bash $file3.Replace('\', '/') | Out-String)
        Check "the run's own reading is still saved (late/ holds it)" `
            (Test-Path -LiteralPath (Join-Path $readings3 "$ownRun/late/summary.json")) $out3
        Check 'a run the checkout still held from before is not copied into this reading' `
            (-not (Test-Path -LiteralPath (Join-Path $readings3 $oldRun))) $out3
        Check 'and the save names only the run it saved' `
            (($out3 -like "*saved run $ownRun*") -and ($out3 -notlike "*saved run $oldRun*")) $out3
    } finally {
        Remove-Item -LiteralPath $work3 -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host "PASS camel-remote-clean-readings: $($script:checked) check(s)"
    exit 0
}
Write-Host "FAIL camel-remote-clean-readings: $($script:failed) of $($script:checked) check(s)"
exit 1