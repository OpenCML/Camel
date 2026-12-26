# A run that reads an install it did not build holds that install shared for the whole run, and a
# build waits for its readers before it writes. What the lock does is read in host-slots.test.ps1 and
# in `host-slots.sh self-test`; this reads that the run script and the build's write are wired to it:
# the lock is taken before the install is verified, a candidate that is not the install lets it go,
# the build takes it exclusive in the step that writes, and its own reading keeps it shared.

$ErrorActionPreference = 'Stop'
$runScript = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
$collect = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\..\scripts\collect-out.js') -Raw
$common = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\..\scripts\common.js') -Raw
$buildScripts = 'build', 'debug', 'profile' | ForEach-Object { Get-Content -LiteralPath (Join-Path $PSScriptRoot "..\..\scripts\$_.js") -Raw }
$probe = Join-Path $PSScriptRoot '..\..\test\tools\camel-remote-install-lock-probe.mjs'

$checks = 0
$failed = 0
function Check($name, [bool]$ok, $detail) {
    $script:checks++
    if ($ok) { Write-Host "PASS  $name" } else {
        $script:failed++
        Write-Host "FAIL  $name"
        if ($detail) { Write-Host "      $detail" }
    }
}

# The install search: lock first, then the stamp.
$search = [regex]::Match($runScript, '(?s)# >>> install_search.*?# <<< install_search').Value
Check 'the install search is found' ($search.Length -gt 0) ''
$lockAt = $search.IndexOf('install_lock_take "`$cand"')
$stampAt = $search.IndexOf('scripts/build-info.js check --install "`$cand"')
Check 'a candidate is locked before its stamp is read' ($lockAt -ge 0 -and $stampAt -gt $lockAt) "lock at $lockAt, stamp at $stampAt"
Check 'a candidate that is not the install lets its lock go' ((([regex]::Matches($search, 'install_lock_drop')).Count) -ge 3) ''
Check 'the -AllowStale fallback is locked before it is checked' ($search -match 'install_lock_take "out/\$verifyTag"') ''

# The build: the lock file is opened for the build, the write takes it, the run keeps it shared.
Check 'the build opens the install lock file on descriptor 5 before it starts' ($runScript -match 'exec 5>>"`\$build_install_lock"') ''
Check 'the build says which descriptor, tool and install the write locks' `
    ($runScript -match 'CAMEL_INSTALL_LOCK_FD=5' -and $runScript -match 'CAMEL_INSTALL_LOCK_TOOL=' -and $runScript -match 'CAMEL_INSTALL_LOCK_DIR=') ''
Check 'the run turns its write lock into a shared one for its own reading' ($runScript -match 'install-lock shared 5 "`\$build_install_dir"') ''
Check 'collect-out takes the install exclusive before it removes the old install' `
    ($collect -match "install-lock', 'exclusive'" -and $collect.IndexOf('waitForReadersOfInstall(outRoot)') -lt $collect.IndexOf('fs.rmSync(outRoot')) ''
Check 'the wait notice does not keep the install lock descriptor' ($runScript -match '\) 5>&- 6>&- 7>&- 8>&- 9>&- &') ''

# The descriptor has to reach collect-out, not just be opened by the run: node carries a descriptor
# above stderr into a child only when the child's stdio names it. The old text check could not see a
# run that opened descriptor 5 and then started `npm`, which gave the build script a pipe instead.
Check 'the host runs the build script itself instead of through npm' `
    ($runScript -match '(?s)\$buildCmd = if .*?node scripts/debug\.js.*?node scripts/profile\.js.*?node scripts/build\.js' -and `
        $runScript -notmatch '\$buildCmd = if[^\n]*npm run') ''
Check 'the build, debug and profile scripts all call the one collect-out helper' `
    (($buildScripts | Where-Object { $_ -match "collectOut\('(build|debug|profile)'\)" }).Count -eq 3 -and `
        ($buildScripts | Where-Object { $_ -match 'collect-out\.js' }).Count -eq 0) ''
Check 'the helper names the install lock descriptor in the child stdio' `
    ($common -match 'export function installLockStdio' -and $common -match 'CAMEL_INSTALL_LOCK_FD' -and $common -match 'stdio\.push\(fd\)') ''
$probeOut = & node $probe 2>&1
$probeRc = $LASTEXITCODE
Check 'the install lock descriptor really reaches collect-out as a child' `
    ($probeRc -eq 0 -and "$probeOut" -match 'fd 5 reached the child of the build script collect-out call') "$probeOut"

Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))
