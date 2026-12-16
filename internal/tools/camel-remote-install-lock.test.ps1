# A run that reads an install it did not build holds that install shared for the whole run, and a
# build waits for its readers before it writes. What the lock does is read in host-slots.test.ps1 and
# in `host-slots.sh self-test`; this reads that the run script and the build's write are wired to it:
# the lock is taken before the install is verified, a candidate that is not the install lets it go,
# the build takes it exclusive in the step that writes, and its own reading keeps it shared.

$ErrorActionPreference = 'Stop'
$runScript = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
$collect = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\..\scripts\collect-out.js') -Raw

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

Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))
