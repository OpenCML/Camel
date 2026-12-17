# A build keeps a copy of its install where no slot writes (`host-slots.sh retain`), and a `-NoBuild` run
# looks there first. What the retained install does is read in `host-slots.sh self-test`; this reads
# that the run script is wired to it: the key is taken before a build moves into its slot's tree, the
# build cleans up and then keeps its install after the install is whole and locked shared, and the
# install search tries the kept install before every other candidate, under the same lock and stamp.

$ErrorActionPreference = 'Stop'
$runScript = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw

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

$keyAt = $runScript.IndexOf('retain_key="`$(basename "`$R")-`$tree_key"')
$treeKeyAt = $runScript.IndexOf('tree_key=`$(printf')
$slotRootAt = $runScript.IndexOf('R="`$slot_tree"')
Check 'the key is the checkout name and the path checksum the tree lock already uses' ($keyAt -gt $treeKeyAt -and $treeKeyAt -ge 0) "key at $keyAt, tree_key at $treeKeyAt"
Check 'the key is taken before the build moves into its slot tree' ($keyAt -ge 0 -and $keyAt -lt $slotRootAt) "key at $keyAt, slot tree at $slotRootAt"

$cleanAt = $runScript.IndexOf('retained-clean 7')
$openAt = $runScript.IndexOf('exec 5>>"`$build_install_lock"')
$shareAt = $runScript.IndexOf('install-lock shared 5 "`$build_install_dir"')
$retainAt = $runScript.IndexOf('install_lock_tool" retain "`$retain_key"')
Check 'the build cleans up kept installs before it takes its install lock' ($cleanAt -ge 0 -and $cleanAt -lt $openAt) "clean $cleanAt, lock $openAt"
Check 'the build keeps its install after turning its lock shared' ($shareAt -ge 0 -and $retainAt -gt $shareAt) "shared $shareAt, retain $retainAt"

$search = [regex]::Match($runScript, '(?s)# >>> install_search.*?# <<< install_search').Value
$keptAt = $search.IndexOf('retained-path "`$retain_key"')
$loopAt = $search.IndexOf('for cand in "`$retained_cand" "out/')
$lockAt = $search.IndexOf('install_lock_take "`$cand"')
$stampAt = $search.IndexOf('scripts/build-info.js check --install "`$cand"')
Check 'the install search names the kept install first among its candidates' ($keptAt -ge 0 -and $loopAt -gt $keptAt) "path $keptAt, loop $loopAt"
Check 'the kept install goes through the same lock and stamp check as any candidate' ($lockAt -gt $loopAt -and $stampAt -gt $lockAt) "loop $loopAt, lock $lockAt, stamp $stampAt"

Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))
