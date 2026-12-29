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
$othersAt = $search.IndexOf('"`${kept_others[@]}" "`$HOME')
$slotsAt = $search.IndexOf('"`$HOME/camel-work/.slots"/build-*/out/"$verifyTag"')
Check 'the installs other trees and promotions kept are candidates before the slot trees' ($othersAt -gt $loopAt -and $slotsAt -gt $othersAt) "loop $loopAt, others $othersAt, slots $slotsAt"
Check 'the kept install goes through the same lock and stamp check as any candidate' ($lockAt -gt $loopAt -and $stampAt -gt $lockAt) "loop $loopAt, lock $lockAt, stamp $stampAt"

# The plan reads the kept install, so the build slot goes back before the plan. The block is run as the
# tool writes it, on two scratch trees, with the lock tool and `ln` stood in for (Git bash makes copies
# of links); what it must do is move the run to its checkout, or change nothing the run reads.
$block = [regex]::Match($runScript, '(?s)# >>> plan_from_kept\r?\n(.*?)# <<< plan_from_kept').Groups[1].Value.Replace('`$', '$')
$reuse = [regex]::Match($runScript, '(?s)# >>> reuse_kept_build\r?\n(.*?)# <<< reuse_kept_build').Groups[1].Value.Replace('`$', '$')
$block += "`n" + $reuse
$block += "`n" + [regex]::Match($runScript, '(?s)# >>> clear_own_install\r?\n(.*?)# <<< clear_own_install').Groups[1].Value.Replace('`$', '$')
$block += "`n" + [regex]::Match($runScript, '(?s)# >>> restore_build_products\r?\n(.*?)# <<< restore_build_products').Groups[1].Value.Replace('`$', '$')
Check 'a -NoBuild run restores the products of the install it reads' ($runScript.Contains('restore_build_products "`$install_found"')) 'the install search does not call the restore'
Check 'a -NoBuild run makes room for the install it found before it links it' ($runScript -match '(?s)if ! clear_own_install "out/\$verifyTag"; then.{0,400}?exit 4\s+fi\s+ln -s "`\$verify_dir"') 'the link is made without it'
$slotAt = $runScript.IndexOf('take_slot build 7')
$firstAsk = $runScript.IndexOf('&& reuse_kept_build "')
$secondAsk = $runScript.IndexOf('&& reuse_kept_build "', $firstAsk + 1)
$syncAt = $runScript.IndexOf('# >>> slot_tree_sync')
Check 'a build is asked for among the kept ones before the slot wait and again once the slot is held' ($firstAsk -ge 0 -and $slotAt -gt $firstAsk -and $secondAsk -gt $slotAt -and $syncAt -gt $secondAsk) "first $firstAsk, slot $slotAt, second $secondAsk, tree $syncAt"
Check 'a promotion, an instrumented build and a run that reads the build tree are built' ($runScript.Contains('[ "$readingKind" != promote ] && [ -z ''$Sanitize'' ] && [ ''$Generate'' != ''True'' ] && [ -z ''$slotCheckList'' ]')) 'one of them may read another build'
Check 'the run script carries the move to the kept install' ($block.Contains('plan_from_kept()')) 'the plan_from_kept markers are missing'
$callAt = $runScript.IndexOf('elif ! plan_from_kept "')
$releaseAt = $runScript.IndexOf('release_slot 7', [Math]::Max($callAt, 0))
$planAt = $runScript.IndexOf('$planRunStage', [Math]::Max($callAt, 0))
Check 'the build slot goes back after that move and before the plan' ($callAt -gt $retainAt -and $releaseAt -gt $callAt -and $planAt -gt $releaseAt) "retain $retainAt, move $callAt, release $releaseAt, plan $planAt"
Check 'only a copy this build kept is read' ($runScript.Contains('if [ -z "`$kept_now" ]; then slot_stays=')) 'the move does not ask whether this build kept its install'
$slotChecksAt = $runScript.IndexOf('run_slot_checks > ')
Check 'the checks that read the build tree run after the build and before the slot goes back' ($slotChecksAt -gt $retainAt -and $slotChecksAt -lt $callAt -and $runScript.Contains('$slotCheckList = @($checkNames | Where-Object { $checkers[$_].buildTree })')) "retain $retainAt, checks $slotChecksAt, move $callAt"
# They hold the slot, so they run at once: each of the two below waits for the other's mark, which one
# after another could not both see. The output keeps the table's order and the first failure decides.
. (Join-Path $PSScriptRoot 'camel-remote-checkers.ps1')
. (Join-Path $PSScriptRoot 'git-bash.ps1')
$meet = 'touch "$S/{0}"; for i in $(seq 100); do [ -e "$S/{1}" ] && break; sleep 0.1; done; [ -e "$S/{1}" ] && echo "{0} met {1}"; checkfail={2}'
$pair = Get-CamelSlotCheckBlocks -RemoteScratch '$S' -Blocks @(
    @{ name = 'one'; block = ($meet -f 'one', 'two', 3) }, @{ name = 'two'; block = ($meet -f 'two', 'one', 5) })
$pairScript = "set -u`nS=`$(mktemp -d)`ncheckfail=0`n" + $pair.Replace("'", '"') + "`necho fail=`$checkfail`nrm -rf `"`$S`"`n"
$pairFile = [IO.Path]::GetTempFileName()
[IO.File]::WriteAllText($pairFile, $pairScript.Replace("`r`n", "`n"))
$pairSaid = (& (Get-GitBash) ($pairFile -replace '\\', '/')) -join '|'
Remove-Item $pairFile
Check 'the checks that hold the slot run at once and are read in order' ($pairSaid -eq 'one met two|two met one|fail=3') $pairSaid
Check 'no check keeps the slot through the plan' (-not $runScript.Contains('these checks read the build tree: $slotCheckList')) 'a run with such a check still holds the slot to its end'
$checksStageAt = $runScript.IndexOf("echo '__CAMEL_REMOTE_CHECKS_START__'")
$printedAt = $runScript.IndexOf("then cat '`$remoteScratch/slot-checks.out'; else run_slot_checks; fi")
Check 'their output stands in the checks stage, and their first failure decides there' ($printedAt -gt $checksStageAt -and $runScript.IndexOf('checkfail=`$slot_checkfail', $printedAt) -gt $printedAt) "stage $checksStageAt, printed $printedAt"
# A row that compiles by the build's own paths or reads objects says so; one that does not say it leaves the
# slot, and would then read a tree another run is building in.
$rows = [regex]::Matches($runScript, "(?m)^    '([a-z0-9-]+)'\s*= @\{.*script = '([^']+)'.*$")
Check 'the table of checks is read' ($rows.Count -gt 20) "rows $($rows.Count)"
$unmarked = @($rows | Where-Object {
        $rowScript = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) $_.Groups[2].Value
        ($_.Value -match 'compiles = \$true' -or $_.Value -match "'--build'" -or
            ((Test-Path $rowScript) -and (Get-Content -Raw $rowScript) -match 'compile_commands|conan_toolchain')) -and
        $_.Value -notmatch 'buildTree = \$true'
    } | ForEach-Object { $_.Groups[1].Value })
Check 'every check that needs the build tree is marked so' ($unmarked.Count -eq 0) ($unmarked -join ' ')
$holding = @($rows | Where-Object { $_.Value -match 'buildTree = \$true' } | ForEach-Object { $_.Groups[1].Value }) -join ' '
Check 'the checks a lane hands back with give the slot back' ($holding -notmatch 'ast-hashes|process-traces|plan-debt|plan-fields|check-doc-links|gate-static') $holding

. (Join-Path $PSScriptRoot 'git-bash.ps1')
$bash = Get-GitBash
$drive = @'
set -u
root=$(mktemp -d)
cat > "$root/tool.sh" <<'TOOL'
case "$1" in
    install-lock-path) echo "$TOOL_ROOT/kept.lock" ;;
    retained-path) echo "$TOOL_ROOT/all/$2/$3" ;;
    install-lock) [ ! -e "$TOOL_ROOT/refuse-lock" ] ;;
esac
TOOL
export TOOL_ROOT="$root"
flock() { [ ! -e "$root/being-read" ]; }
install_lock_tool="$root/tool.sh"
ln() { mkdir -p "$3" && echo "$2" > "$3/link"; }
fresh() {
    rm -rf "$root/at" "$root/kept" "$root/kept.buildtree" "$root/slot"
    mkdir -p "$root/at/build" "$root/kept" "$root/kept.buildtree/test-modules" "$root/slot"
    echo '{}' > "$root/kept/build-info.json"
    echo new > "$root/kept.buildtree/compile_commands.json"
    echo old > "$root/at/build/compile_commands.json"
    R="$root/slot"; install_found=''; symlinked_install=''
    cd "$R"
}
where() { [ "$R" = "$root/$1" ] && [ "$(pwd -P)" = "$(cd "$root/$1" && pwd -P)" ]; }
say() { if [ "$1" = 0 ]; then echo "$2=yes"; else echo "$2=no"; fi; }
fresh
plan_from_kept "$root/at" "$root/kept" latest; say $? MOVED
where at; say $? AT_CHECKOUT
[ "$(cat "$root/at/out/latest/link")" = "$root/kept" ] && [ "$CAMEL_PLAN_INSTALL" = "$root/kept" ]; say $? READS_KEPT
[ "$(cat "$root/at/build/compile_commands.json")" = new ] && [ -d "$root/at/build/test-modules" ]; say $? PRODUCTS
fresh; mkdir -p "$root/at/out/latest"; echo real > "$root/at/out/latest/file"
plan_from_kept "$root/at" "$root/kept" latest; [ $? = 1 ] && where slot && [ -f "$root/at/out/latest/file" ]; say $? REAL_INSTALL_LEFT
own_install() {   # an install of the checkout's own, whose stamp check exits with $1
    fresh; mkdir -p "$root/at/out/latest" "$root/at/scripts"; echo real > "$root/at/out/latest/file"
    echo "process.exit($1)" > "$root/at/scripts/build-info.js"
}
own_install 0; plan_from_kept "$root/at" "$root/kept" latest; [ $? = 1 ] && where slot && [ -f "$root/at/out/latest/file" ]; say $? SAME_SOURCES_LEFT
own_install 4; plan_from_kept "$root/at" "$root/kept" latest > /dev/null; [ $? = 0 ] && where at && [ ! -e "$root/at/out/latest/file" ] && [ "$(cat "$root/at/out/latest/link")" = "$root/kept" ]; say $? OLD_INSTALL_GOES
own_install 4; touch "$root/being-read"; plan_from_kept "$root/at" "$root/kept" latest; [ $? = 1 ] && where slot && [ -f "$root/at/out/latest/file" ]; say $? READ_INSTALL_LEFT
rm -f "$root/being-read"
fresh; rm -rf "$root/kept.buildtree"
plan_from_kept "$root/at" "$root/kept" latest; [ $? = 1 ] && where slot; say $? INCOMPLETE_STAYS
fresh; touch "$root/refuse-lock"
plan_from_kept "$root/at" "$root/kept" latest; [ $? = 1 ] && where slot; say $? UNLOCKED_STAYS
# one kept install per tree; the stand-in answers the one whose stamp is the checkout's, once per line of `asks`
kept_of() {
    mkdir -p "$root/all/$1/latest/bin" "$root/all/$1/latest.buildtree"
    echo "$2" > "$root/all/$1/latest/build-info.json"
    echo "binary of $1" > "$root/all/$1/latest/bin/camel"
    echo "camel 1 $(sha256sum < "$root/all/$1/latest/bin/camel" | cut -d' ' -f1)" > "$root/all/$1/latest/.camel-artefacts"
}
reuse_world() {
    fresh; rm -rf "$root/all" "$root/refuse-lock"; mkdir -p "$root/at/scripts"
    echo mine > "$root/at/fp"; echo 2 > "$root/at/asks"
    cat > "$root/at/scripts/build-info.js" <<'JS'
const fs = require('fs'), a = process.argv.slice(2)
const root = a[a.indexOf('--root') + 1], left = Number(fs.readFileSync(root + '/asks', 'utf8'))
fs.writeFileSync(root + '/asks', String(left - 1))
const hit = left > 0 && a.slice(a.indexOf('--root') + 2).find((one) => fs.readFileSync(one + '/build-info.json', 'utf8') === fs.readFileSync(root + '/fp', 'utf8'))
if (!hit) process.exit(4)
console.log(hit)
JS
    kept_of other theirs; kept_of same mine; R="$root/at"; cd "$R"; unset CAMEL_PLAN_INSTALL
}
reuse_world; reuse_kept_build "$root/at" latest Release > /dev/null; [ $? = 0 ] && [ "$(cat "$CAMEL_PLAN_INSTALL/bin/camel")" = 'binary of same' ]; say $? REUSED
reuse_world; echo none > "$root/at/fp"; reuse_kept_build "$root/at" latest Release; [ $? = 1 ] && [ ! -e "$root/at/out/latest" ]; say $? NONE_BUILDS
reuse_world; echo 1 > "$root/at/asks"; reuse_kept_build "$root/at" latest Release; [ $? = 1 ] && [ -z "${CAMEL_PLAN_INSTALL:-}" ]; say $? REPLACED_BUILDS
reuse_world; echo other > "$root/all/same/latest/bin/camel"; reuse_kept_build "$root/at" latest Release; [ $? = 1 ] && [ -z "${CAMEL_PLAN_INSTALL:-}" ]; say $? DAMAGED_BUILDS
# A run reads the products of the build that made its install, not copies another build left here:
# the instrumented modules an earlier build wrote are replaced by the kept build's, and a product the
# kept build did not keep is left as the tree has it.
fresh
mkdir -p "$root/at/build/test-modules"
echo thread > "$root/at/build/test-modules/impl_body.cmo"
echo only-at > "$root/at/build/camel-module-outputs-Release.txt"
echo release > "$root/kept.buildtree/test-modules/impl_body.cmo"
R="$root/at"; cd "$R"; install_found="$root/kept"
restore_build_products "$install_found" > /dev/null
[ "$(cat "$root/at/build/test-modules/impl_body.cmo")" = release ] && [ "$(cat "$root/at/build/compile_commands.json")" = new ] && [ "$(cat "$root/at/build/camel-module-outputs-Release.txt")" = only-at ]; say $? PRODUCTS_REPLACED
rm -rf "$root/kept.buildtree"
restore_build_products "$root/kept" > /dev/null
[ "$(cat "$root/at/build/test-modules/impl_body.cmo")" = release ] && [ -d "$root/at/build/test-modules" ]; say $? PRODUCTS_LEFT_WITHOUT_BUILDTREE
cd /; rm -rf "$root"
'@
$file = [System.IO.Path]::GetTempFileName()
[System.IO.File]::WriteAllText($file, (($block + "`n" + $drive) -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
$ErrorActionPreference = 'Continue'
$out = (& $bash $file.Replace('\', '/') 2>&1 | Out-String)
Remove-Item -LiteralPath $file -Force
foreach ($one in @(
        @('MOVED', 'a kept install moves the run'), @('AT_CHECKOUT', 'the run continues in its checkout'),
        @('READS_KEPT', 'out/<tag> and the plan name the kept install'), @('PRODUCTS', 'the kept build products replace older ones'),
        @('REAL_INSTALL_LEFT', 'an install in the checkout whose stamp gives no answer is left, and the run stays in the slot'),
        @('SAME_SOURCES_LEFT', 'an install of these sources in the checkout is left'),
        @('OLD_INSTALL_GOES', 'an install of other sources in the checkout makes way for the kept one'),
        @('READ_INSTALL_LEFT', 'an install another run is reading is left'),
        @('INCOMPLETE_STAYS', 'a copy without its build products leaves the run in the slot'),
        @('UNLOCKED_STAYS', 'a copy that cannot be locked leaves the run in the slot'),
        @('PRODUCTS_REPLACED', 'the build products of the install read replace copies another build left in the checkout'),
        @('PRODUCTS_LEFT_WITHOUT_BUILDTREE', 'a tree copy stays when the install kept no build products'),
        @('REUSED', 'a build another tree kept of these sources is read'),
        @('NONE_BUILDS', 'no kept build of these sources: the run builds, and the checkout is as it was'),
        @('REPLACED_BUILDS', 'a kept build replaced before it was locked is not read'),
        @('DAMAGED_BUILDS', 'a kept build whose binary is not the recorded one is not read'))) {
    Check $one[1] ($out -match "(?m)^$($one[0])=yes") $out
}

Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))
