# A reading is not part of a checkout, and a reading carries one run's files, not the checkout's
# history.
#
# The trouble this answers, in two parts:
#
#   1. `-Clean` removes the host checkout with `rm -rf`, and a run's reading lives in that checkout
#      (`test/results/log/<run id>/`). The run copies what it wrote into `~/<workroot>/.readings/` --
#      `plan/` right after the plan, `late/` before the scratch goes -- but a checkout cleared between
#      the run and somebody reading it took whatever the copy missed with it. So the copy and `-Clean`
#      are one rule, from one function (`camel-remote-fetch.ps1#New-CamelSaveReadingsCommand`).
#
#   2. That same copy, in the run script, walked *every* run directory the checkout still held. The
#      filter that should have kept the history out compared one directory against the stamp this run
#      touches before its plan, and it never fired: the caller passed a quoted path, the template
#      quoted the placeholder again, so the shell compared against a literal `"$R/..."` that never
#      exists -- and `[ ... -nt <missing> ]` is *true*, so every directory was copied. `merge-seat-1`
#      held 213 runs and 4,097 MB in `test/results/log`; twelve 4.1 GB readings came from it in a day,
#      at 24 GB/hour.
#
#      Fixing the quotes alone does not fix it: on the host every run directory under `test/results/log`
#      has the "now" modification time (a checkout that has been cleaned and re-created gives its whole
#      log that time), so a check on the directory's own mtime says "this run's" for all 213. What
#      distinguishes them is the files inside: this run's were written after its stamp, the history's
#      are older. The stamp is this run's own mark, and when it is not there the save says so and stops
#      rather than copying everything ("I cannot read it" is said out loud, not answered with "assume
#      the newest").
#
# What is checked here, without a host and without a build:
#   1. the fragment's shape: which directories it takes, that it reads the stamp as a path, that a
#      missing stamp is an error, and that nothing else can make it copy the whole log;
#   2. the tool runs the fragment *before* its `rm -rf`, in both places that remove a checkout-side
#      reading (the run script and `-Clean`), both from the same function, with bare paths that the
#      function quotes once;
#   3. `-Clean` on a planted host layout: the checkout goes, the readings stay, and a post-stage run is
#      readable by its own id;
#   4. a plain run, planted the way the host really is (every run directory's own mtime is now, the
#      files inside an old run are days old): the history is not copied, this run's and its post-stage
#      run's are;
#   5. the same tree with the stamp file removed: the save prints the reason and exits nonzero, and
#      copies nothing.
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

# A directory planted the way the host's log really is: everything inside it was written days ago, and
# the directory's own modification time is "now" -- which is what a checkout that has been cleaned and
# re-created does to every run directory it holds. A save that reads the directory's mtime sees "now"
# for the history too; only the files inside tell the two apart.
function Set-OldTree {
    param([string]$Path, [datetime]$When)
    Get-ChildItem -LiteralPath $Path -Recurse -Force | ForEach-Object { $_.LastWriteTime = $When }
    (Get-Item -LiteralPath $Path).LastWriteTime = (Get-Date)
}

Write-Host 'camel-remote-clean-readings: a reading is one run, and it survives the checkout it was taken in'

# --- 1. the fragment: what it takes, what it refuses -------------------------------------------
$fragment = New-CamelSaveReadingsCommand -LogRoot '$R/test/results/log' -ReadingsRoot '$readings' `
    -RunId '20261209_101500_4242_own1' -Newer '$R/.readings-newer-than'
Check 'the fragment quotes the paths itself, once' `
    (($fragment -like '*if [ -d "$R/test/results/log" ]*') -and
     ($fragment -like '*mkdir -p "$readings/$camel_run/late"*') -and
     ($fragment -like '*cp -a -n "$camel_run_dir/." "$readings/$camel_run/late/"*')) $fragment
Check 'the fragment names this run and the stamp it wrote' `
    (($fragment -like '*camel_own="20261209_101500_4242_own1"*') -and
     ($fragment -like '*camel_stamp="$R/.readings-newer-than"*')) $fragment
Check 'the stamp reaches the shell as the path it is, not as a quoted literal' `
    (($fragment -like '*-newer "$camel_stamp"*') -and
     ($fragment -notmatch "-newer '")) $fragment
Check 'a directory is this run''s by a file inside it, not by the directory''s own mtime' `
    ($fragment -like '*-mindepth 1 -newer "$camel_stamp" -print -quit*') $fragment
Check 'a missing stamp is an error and stops the save, not a silent copy of everything' `
    (($fragment -match '\[ ! -f "\$camel_stamp" \]') -and
     ($fragment -match '(?m)^\s*exit 2$') -and
     ($fragment -like '*cannot tell this run*s reading from the history*')) $fragment
Check 'the save fragment never removes anything' `
    (($fragment -notmatch '(?m)^\s*rm\b') -and ($fragment -notmatch 'mv\s')) $fragment
$refused = ''
try {
    New-CamelSaveReadingsCommand -LogRoot '' -ReadingsRoot 'x' | Out-Null
} catch {
    $refused = $_.Exception.Message
}
Check 'a save point with no roots is refused, not written as an empty fragment' ($refused -ne '') $refused
$refused = ''
try {
    New-CamelSaveReadingsCommand -LogRoot '$R/test/results/log' -ReadingsRoot '$readings' | Out-Null
} catch {
    $refused = $_.Exception.Message
}
Check 'a plain run that names neither a run id nor a stamp is refused (it cannot inherit the whole log)' `
    ($refused -like '*run id*stamp*') $refused
$every = New-CamelSaveReadingsCommand -LogRoot '$d/test/results/log' -ReadingsRoot '$root/.readings' -EveryRun
Check 'the same function serves -Clean, and -Clean alone takes every run directory' `
    (($every -like '*if [ -d "$d/test/results/log" ]*') -and
     ($every -like '*"$root/.readings/$camel_run/late"*') -and
     ($every -notmatch 'camel_stamp') -and ($every -notmatch 'find ')) $every
$refused = ''
try {
    New-CamelSaveReadingsCommand -LogRoot '$d/test/results/log' -ReadingsRoot '$root/.readings' `
        -EveryRun -RunId 'x' -Newer '$R/.readings-newer-than' | Out-Null
} catch {
    $refused = $_.Exception.Message
}
Check '-EveryRun and a run id are exclusive, not silently one of the two' ($refused -ne '') $refused
# A reading may already be a pack (`readings_cap` packs a referenced failure whole into
# `<run>.tar.gz`). Saving a run of the same name again as a directory would leave two different
# readings under one name, so both callers refuse it: `-Clean` scans every run the checkout holds
# against the packs before it copies anything, and a plain run checks its own name up front and each
# directory in the loop. The refusal names the run and the pack, copies nothing for it, and exits 2
# so the caller stops before it removes the checkout (or its scratch).
Check '-EveryRun checks the checkout against the packs before it copies anything, and refuses' `
    (($every -like '*for camel_packed in "$root/.readings"/*.tar.gz*') -and
     ($every -like '*refusing to save the checkout as well*') -and
     ($every -like '*is already archived as*') -and
     ($every -match '(?m)^\s*exit 2$')) $every
Check 'a plain run checks its own name against a pack before saving, and says nothing was copied' `
    (($fragment -like '*if [ -f "$readings/$camel_own.tar.gz" ]*') -and
     ($fragment -like '*refusing to save it as a directory as well (the pack is kept; nothing was copied)*')) $fragment
Check 'a plain run also checks each run directory it is about to copy against a pack, before mkdir' `
    (($fragment -like '*if [ -f "$readings/$camel_run.tar.gz" ]*') -and
     ($fragment -like '*refusing to save it as a directory as well (the pack is kept)*') -and
     ($fragment.IndexOf('if [ -f "$readings/$camel_run.tar.gz" ]') -lt $fragment.IndexOf('mkdir -p "$readings/$camel_run/late"'))) $fragment

# --- 2. the two places that remove a checkout-side reading run this fragment first ------------
# The tool's text: the fragment is inserted as one variable (so the bash is exactly what the
# function wrote) and the removal follows it. Reading the text is the honest check for the order --
# the script's own host path cannot be run without a host -- and the behavioural half is parts 3-5.
$tool = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
Check 'the run script saves the reading before it removes its scratch' `
    ($tool -match '(?s)\n\$saveReadings\r?\ncase "`\$\{orphan_copy.*?rm -rf \x27\$remoteScratch\x27') 'the fragment is not between the plan and the scratch removal'
Check 'the run script keeps the reason on the line that inserts it (this run, not the history)' `
    ($tool -match '(?s)the run directories this run wrote are.*?\$saveReadings') 'the comment does not say which directories are saved'
Check 'the run script names this run and its stamp, with bare paths the function quotes' `
    ($tool -match "(?m)^\s*\`$saveReadings = New-CamelSaveReadingsCommand -LogRoot '\`$R/test/results/log' -ReadingsRoot '\`$readings' -RunId \`$runName -Newer '\`$R/\.readings-newer-than'\s*$") `
    'the save call does not pass the run id and the stamp as bare expressions'
$quotedAtTheCall = "'" + '"$R/test/results/log"' + "'"
$quotedStamp = "'" + '"$R/.readings-newer-than"' + "'"
Check 'the caller no longer quotes a path the template quotes' `
    ((-not $tool.Contains($quotedAtTheCall)) -and (-not $tool.Contains($quotedStamp))) `
    'a path is quoted at the call site and in the template: the filter cannot fire that way'
Check '`-Clean` saves the reading before it removes the checkout' `
    ($tool -match '(?s)\$cleanSaveReadings\s*\r?\n# Never gate the removal.*?rm -rf "`\$d"') 'the fragment is not before the removal'
Check '`-Clean` takes every run directory explicitly, and no stamp' `
    ($tool -match "(?m)^\s*\`$cleanSaveReadings = New-CamelSaveReadingsCommand -LogRoot '\`$d/test/results/log' -ReadingsRoot '\`$root/\.readings' -EveryRun\s*$") `
    '-Clean does not pass -EveryRun'
Check '`-Clean` still counts the readings that live beside the checkouts' `
    ($tool -match '(?s)readings kept: `\$kept run director\(ies\)') 'the kept-readings line is gone'
Check 'both callers take the fragment from the one function' `
    (($tool -match '\$saveReadings = New-CamelSaveReadingsCommand') -and
     ($tool -match '\$cleanSaveReadings = New-CamelSaveReadingsCommand')) 'the two insertions do not use the same function'
Check 'the post-stage runs are still the reason a second directory is taken' `
    ($tool -match '(?s)a post-stage run.s directory -- the gpu\s+#\s+observation.*?stamp this run touches') `
    'the post-stage reason is not recorded'

# --- 3. `-Clean` on a planted host layout: save, remove the checkout, read the run again -------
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
        $rootPosix = ($root -replace '\\', '/')
        # The fragment exactly as the function wrote it: the caller names the expressions, the function
        # quotes them, and the fixture binds the names the run script binds.
        $scriptText = "d='$treePosix'`nroot='$rootPosix'`n" +
            "# the `-Clean` fragment, then the removal its own script does`n" +
            $every + "`nrm -rf `"`$d`"`n"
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

# --- 4. a plain run does not carry the checkout's history (planted the way the host is) -------
if ($null -eq $bash) {
    Write-Host '  SKIP  the run path saves only this run: no Git for Windows bash found'
} else {
    $work4 = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-run-save-' + [guid]::NewGuid().ToString('N'))
    try {
        $tree = Join-Path $work4 'println-void'
        $logRoot = Join-Path $tree 'test/results/log'
        $readings4 = Join-Path $work4 '.readings'
        $oldA = '20261101_000000_1_old1'
        $oldB = '20261102_120000_2_old2'
        $ownRun = '20261207_023000_8988_own1'
        $postRun = '20261207_023240_8888_post'
        # The stamp the run script touches before its plan. Everything the checkout held before it is
        # the history; the two directories below are planted after it, with their files set back days,
        # which is the shape a cleaned and re-created checkout has: the directory was touched now (the
        # log was walked, a name was added, the checkout was cloned) and the reading inside it is old.
        $stamp = Join-Path $tree '.readings-newer-than'
        New-Item -ItemType Directory -Path $tree -Force | Out-Null
        Set-Content -LiteralPath $stamp -Value 'x'
        Start-Sleep -Seconds 2
        $oldWhen = (Get-Date).AddDays(-3)

        # Two runs the checkout still holds from before. A save that reads the directory's own mtime
        # takes both for this run's; a save that reads the files inside sees two old readings.
        foreach ($run in @($oldA, $oldB)) {
            New-Item -ItemType Directory -Path (Join-Path $logRoot "$run/fail/case.nvm") -Force | Out-Null
            Set-Content -LiteralPath (Join-Path $logRoot "$run/summary.json") -Value ('{"run":"' + $run + '"}')
            Set-Content -LiteralPath (Join-Path $logRoot "$run/fail/case.nvm/stdout.txt") -Value ("STDOUT-OF-$run")
            Set-OldTree -Path (Join-Path $logRoot $run) -When $oldWhen
        }

        # What this run and its post-stage run wrote after the stamp.
        New-Item -ItemType Directory -Path (Join-Path $logRoot "$ownRun/late") -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $logRoot "$ownRun/summary.json") -Value '{"run":"own"}'
        New-Item -ItemType Directory -Path (Join-Path $logRoot "$postRun") -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $logRoot "$postRun/summary.json") -Value '{"run":"post"}'

        # The fixture is only worth its name if it really has the host's shape: the history's
        # directories are as new as the stamp, and the files inside them are older.
        $oldDirTime = (Get-Item -LiteralPath (Join-Path $logRoot $oldA)).LastWriteTime
        $oldFileTime = (Get-Item -LiteralPath (Join-Path $logRoot "$oldA/summary.json")).LastWriteTime
        $stampTime = (Get-Item -LiteralPath $stamp).LastWriteTime
        Check 'the fixture has the host''s shape: an old run''s directory is as new as the stamp, its files are not' `
            (($oldDirTime -gt $stampTime) -and ($oldFileTime -lt $stampTime)) `
            ("dir=$oldDirTime file=$oldFileTime stamp=$stampTime")

        $treePosix4 = ($tree -replace '\\', '/')
        $readingsPosix4 = ($readings4 -replace '\\', '/')
        $runFragment = New-CamelSaveReadingsCommand -LogRoot '$R/test/results/log' -ReadingsRoot '$readings' `
            -RunId $ownRun -Newer '$R/.readings-newer-than'
        $scriptText4 = "R='$treePosix4'`nreadings='$readingsPosix4'`n" + $runFragment + "`n"
        $file4 = Join-Path $work4 'save.sh'
        [System.IO.File]::WriteAllText($file4, ($scriptText4 -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
        $out4 = (& $bash $file4.Replace('\', '/') | Out-String)
        Write-Host ($out4 -split "`n" | Where-Object { $_ -match 'readings:' } | ForEach-Object { "        $_" }) -Separator "`n"

        Check "the run's own reading is saved (late/ holds it)" `
            (Test-Path -LiteralPath (Join-Path $readings4 "$ownRun/late/summary.json")) $out4
        Check 'a post-stage run of its own is saved too (a file of its is newer than the stamp)' `
            (Test-Path -LiteralPath (Join-Path $readings4 "$postRun/late/summary.json")) $out4
        foreach ($old in @($oldA, $oldB)) {
            Check "a run the checkout still held from before is not copied into this reading ($old)" `
                (-not (Test-Path -LiteralPath (Join-Path $readings4 $old))) $out4
        }
        Check 'and the save names only the runs it saved' `
            (($out4 -like "*saved run $ownRun*") -and ($out4 -like "*saved run $postRun*") -and
             ($out4 -notlike "*saved run $oldA*") -and ($out4 -notlike "*saved run $oldB*")) $out4

        # --- 5. the stamp is not there: say so and stop, do not copy everything -----------------
        Remove-Item -LiteralPath $stamp -Force
        Remove-Item -LiteralPath $readings4 -Recurse -Force -ErrorAction SilentlyContinue
        # Windows PowerShell makes an error of a program's first line on its error stream.
        $ErrorActionPreference = 'Continue'
        $out5 = (& $bash $file4.Replace('\', '/') 2>&1 | Out-String -Width 4096)
        $rc5 = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        Write-Host ($out5 -split "`n" | Where-Object { $_ -match 'readings:' } | ForEach-Object { "        $_" }) -Separator "`n"
        Check 'a run with no stamp exits nonzero instead of copying the whole log' ($rc5 -ne 0) ("exit=$rc5 " + $out5)
        Check 'and says why, naming the stamp it could not read' `
            (($out5 -like '*touched no stamp*') -and ($out5 -like '*.readings-newer-than*')) $out5
        Check 'and copied nothing' `
            (-not (Test-Path -LiteralPath $readings4)) (Get-ChildItem -LiteralPath $readings4 -Recurse -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) -join ', '
    } finally {
        Remove-Item -LiteralPath $work4 -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- 6. a run name that is already a pack: refuse, keep the pack, leave the checkout -----------
# The same run name can reappear in a checkout after `readings_cap` packed it (a re-run, a restored
# log, a post-stage run). Saving it as a directory would leave the archive with two different
# readings under one name, so the save exits 2: the caller (the run script or `-Clean`) stops there,
# before the scratch or the checkout is removed.
if ($null -eq $bash) {
    Write-Host '  SKIP  the save refusal against a planted host layout: no Git for Windows bash found'
} else {
    $work6 = Join-Path ([System.IO.Path]::GetTempPath()) ('camel-pack-refuse-' + [guid]::NewGuid().ToString('N'))
    try {
        $root6 = Join-Path $work6 'camel-work'
        $checkout6 = Join-Path $root6 'checkout'
        $readings6 = Join-Path $root6 '.readings'
        $own6 = '20261208_050505_1111_own1'
        $post6 = '20261208_050606_2222_post'
        $log6 = Join-Path $checkout6 'test/results/log'
        foreach ($run in @($own6, $post6)) {
            New-Item -ItemType Directory -Path (Join-Path $log6 "$run/plan") -Force | Out-Null
            Set-Content -LiteralPath (Join-Path $log6 "$run/summary.json") -Value ('{"run":"' + $run + '"}')
        }
        New-Item -ItemType Directory -Path $readings6 -Force | Out-Null
        $stamp6 = Join-Path $checkout6 '.readings-newer-than'
        Set-Content -LiteralPath $stamp6 -Value 'x'
        (Get-Item -LiteralPath $stamp6).LastWriteTime = (Get-Date).AddSeconds(-5)
        $checkoutPosix6 = ($checkout6 -replace '\\', '/')
        $readingsPosix6 = ($readings6 -replace '\\', '/')
        $runFrag6 = New-CamelSaveReadingsCommand -LogRoot '$R/test/results/log' -ReadingsRoot '$readings' `
            -RunId $own6 -Newer '$R/.readings-newer-than'
        $save6 = Join-Path $work6 'save6.sh'
        $saveText6 = ("R='$checkoutPosix6'`nreadings='$readingsPosix6'`n" + $runFrag6 + "`n") -replace "`r`n", "`n"
        [System.IO.File]::WriteAllText($save6, $saveText6, (New-Object System.Text.UTF8Encoding($false)))

        # (a) the run's own name is already a pack: refused before anything is copied.
        Set-Content -LiteralPath (Join-Path $readings6 "$own6.tar.gz") -Value 'PACK-OWN'
        $ErrorActionPreference = 'Continue'
        $out6 = (& $bash $save6.Replace('\', '/') 2>&1 | Out-String -Width 4096)
        $rc6 = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        Check 'a run whose name is already a pack is refused before its reading is saved' `
            (($rc6 -ne 0) -and ($out6 -like "*run $own6 is already archived as $readingsPosix6/$own6.tar.gz*") -and
             ($out6 -like '*nothing was copied*') -and (-not (Test-Path -LiteralPath (Join-Path $readings6 $own6)))) ("exit=$rc6 " + $out6)
        Check 'and the pack it refused to duplicate is kept' `
            ((Test-Path -LiteralPath (Join-Path $readings6 "$own6.tar.gz")) -and
             ((Get-Content -LiteralPath (Join-Path $readings6 "$own6.tar.gz") -Raw).Trim() -eq 'PACK-OWN')) ''
        Remove-Item -LiteralPath (Join-Path $readings6 "$own6.tar.gz") -Force

        # (b) a post-stage run the checkout holds is already a pack: its own reading is already saved
        # (it was copied first), then the post-stage name stops the save instead of doubling it.
        Set-Content -LiteralPath (Join-Path $readings6 "$post6.tar.gz") -Value 'PACK-POST'
        $ErrorActionPreference = 'Continue'
        $out6 = (& $bash $save6.Replace('\', '/') 2>&1 | Out-String -Width 4096)
        $rc6 = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        Check 'a post-stage run already kept as a pack stops the save instead of making a second reading' `
            (($rc6 -ne 0) -and ($out6 -like "*run $post6 is already archived as*") -and
             (-not (Test-Path -LiteralPath (Join-Path $readings6 $post6))) -and
             (Test-Path -LiteralPath (Join-Path $readings6 "$own6/late/summary.json"))) ("exit=$rc6 " + $out6)
        Check 'the post-stage pack is kept, not saved over' `
            ((Test-Path -LiteralPath (Join-Path $readings6 "$post6.tar.gz")) -and
             ((Get-Content -LiteralPath (Join-Path $readings6 "$post6.tar.gz") -Raw).Trim() -eq 'PACK-POST')) ''

        # (c) `-Clean`: it would remove the checkout and every run it holds; it refuses before copying
        # anything and before `rm -rf`, so the checkout and the pack both survive.
        Remove-Item -LiteralPath (Join-Path $readings6 $own6) -Recurse -Force -ErrorAction SilentlyContinue
        $cleanFrag6 = New-CamelSaveReadingsCommand -LogRoot '$d/test/results/log' -ReadingsRoot '$root/.readings' -EveryRun
        $clean6 = Join-Path $work6 'clean6.sh'
        $rootPosix6 = ($root6 -replace '\\', '/')
        $cleanText6 = ("d='$checkoutPosix6'`nroot='$rootPosix6'`n" + $cleanFrag6 + "`nrm -rf `"`$d`"`n") -replace "`r`n", "`n"
        [System.IO.File]::WriteAllText($clean6, $cleanText6, (New-Object System.Text.UTF8Encoding($false)))
        $ErrorActionPreference = 'Continue'
        $out6 = (& $bash $clean6.Replace('\', '/') 2>&1 | Out-String -Width 4096)
        $rc6 = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        Check '-Clean refuses before copying or removing when a run it holds is already a pack' `
            (($rc6 -ne 0) -and ($out6 -like "*run $post6 is already archived as*") -and ($out6 -like '*refusing to save the checkout as well*') -and
             (Test-Path -LiteralPath $checkout6) -and (-not (Test-Path -LiteralPath (Join-Path $readings6 $own6)))) ("exit=$rc6 " + $out6)
        Check 'and the checkout it refused to clean is intact, with the pack kept' `
            ((Test-Path -LiteralPath (Join-Path $checkout6 "test/results/log/$own6/summary.json")) -and
             (Test-Path -LiteralPath (Join-Path $readings6 "$post6.tar.gz"))) $out6
    } finally {
        Remove-Item -LiteralPath $work6 -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Host ''
if ($script:failed -eq 0) {
    Write-Host "PASS camel-remote-clean-readings: $($script:checked) check(s)"
    exit 0
}
Write-Host "FAIL camel-remote-clean-readings: $($script:failed) of $($script:checked) check(s)"
exit 1