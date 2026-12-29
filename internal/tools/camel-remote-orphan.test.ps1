# A run on the build host ends when the process that started it is gone, and the host keeps a copy
# of what the run said.
#
# `camel-remote.ps1` starts a plan as `ssh <host> "bash run.sh"`. There is no terminal, so when the
# workstation side dies (the ssh client is killed, the session is stopped, the machine sleeps) the
# host side gets no hangup: sshd's session process exits, `run.sh` is reparented, and everything under
# it keeps running. One such run sat for 5 h 14 min on 30 ms of CPU, blocked on a slot, holding host
# test slot 1 while another run queued behind it, and the only record of what it had said went down
# the ssh pipe that no longer had a reader.
#
# The host-side guard is a single-quoted here-string in camel-remote.ps1 (`$orphanGuard`). This file
# extracts it and runs it through a real bash:
#
#   * the fragment parses (`bash -n`), and the remote script carries it and ends its watchdog;
#   * a run whose starter is killed has every descendant gone -- including one that moved to its own
#     session -- and one line in the host log saying why; a run whose starter lives is not touched;
#   * the host copy of stdout and stderr equals what the stream carried, byte for byte, keeps what
#     came before when the stream's reader goes away, and keeps only the newest 20 pairs.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-orphan.test.ps1
#
# The behaviour checks need a bash that can read /proc/<pid>/stat (the build host always can; Git's
# bash on Windows has a partial /proc). When it cannot, those checks are counted as skipped and the
# summary says so -- a part that silently does not run is green by being unread.

[CmdletBinding()]
param(
    # The script that carries the guard; the default is the one beside this file.
    [string]$Source = '',
    # An ssh destination to run the behaviour checks on, for a workstation whose bash cannot run them.
    [string]$OnHost = '',
    [switch]$Keep
)

$ErrorActionPreference = 'Continue'
if (-not $Source) { $Source = Join-Path $PSScriptRoot 'camel-remote.ps1' }
$script:failed = 0
$script:checked = 0
$script:skipped = 0
$behaviourChecks = 31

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

$srcText = [IO.File]::ReadAllText($Source)
$m = [regex]::Match($srcText, "(?s)\`$orphanGuard = @'\r?\n(.*?)\r?\n'@")
Check 'camel-remote.ps1 carries the guard as a single-quoted here-string' $m.Success
$guard = if ($m.Success) { $m.Groups[1].Value -replace "`r`n", "`n" } else { '' }
Check 'the remote script carries the guard after setting the directory it writes to' `
    ([regex]::IsMatch($srcText, '(?m)^orphan_dir="[^\r\n]*\.remote-runs"\r?\n\$orphanGuard\r?$')) `
    'no line reading "$orphanGuard" right after orphan_dir'
Check 'the exit trap that replaces the guard''s still ends the watchdog' `
    ([regex]::IsMatch($srcText, '(?s)finish_probe\(\) \{.*?\n\s*orphan_end\r?\n\}')) 'finish_probe does not call orphan_end'
# The out/<tag> link a run puts in its checkout is removed by its normal cleanup; the guard's endings
# take it on the ways out that never reach that line. These read the script for the wiring those endings
# need -- the note the run sets before its guard, the note at each link it makes, and -Cancel's two
# paths reading the note before the scratch that holds it goes -- since only a real run makes a link.
Check 'the run names the out link note before the guard whose watchdog reads it' `
    ([regex]::IsMatch($srcText, '(?m)^orphan_out_link=''[^''\r\n]*out-link''\r?\norphan_run_id=')) `
    'the note path is not set before orphan_run_id'
Check 'the -NoBuild search writes the note for the out link it makes' `
    ([regex]::IsMatch($srcText, '(?m)^\s*\[ -n "`\$\{orphan_out_link:-\}" \] && printf ''%s\\n'' "`\$R/out/\$verifyTag" > "`\$orphan_out_link"\r?$')) `
    'no note for the -NoBuild out link'
Check 'the kept-install switch writes the note for the out link it makes' `
    ([regex]::IsMatch($srcText, '(?m)^\s*\[ -n "`\$\{orphan_out_link:-\}" \] && printf ''%s\\n'' "`\$at/out/`\$tag" > "`\$orphan_out_link"\r?$')) `
    'no note for the kept-install out link'
Check 'the -Cancel record-only path drops the out link before the scratch goes' `
    ([regex]::IsMatch($srcText, '(?m)^\s*orphan_out_link="`\$sdir/out-link"\r?\n\s*orphan_drop_out_link\r?\n\s*\[ -n "`\$run_id" \] && rm -rf -- "`\$sdir"')) `
    'the record-only path does not clean the link before removing the scratch'
Check 'the -Cancel path names the note before the watchdog it hands the run to' `
    ([regex]::IsMatch($srcText, '(?m)^orphan_out_link="`\$sdir/out-link"\r?\n# Zero as the reader:')) `
    'the note is not set before the watchdog call'
Check 'the -Cancel path drops the out link before the scratch when the checkout is free' `
    ([regex]::IsMatch($srcText, '(?s)-Cancel: the checkout is free".*?\n\s*orphan_drop_out_link\r?\n\s*\[ -n "`\$run_id" \] && rm -rf -- "`\$sdir"')) `
    'the checkout-is-free path does not clean the link before removing the scratch'
Check 'the out link cleanup only unlinks a symlink and never its target' `
    ([regex]::IsMatch($guard, '(?s)orphan_drop_out_link\(\) \{.*?\[ -L "\$link" \].*?rm -f -- "\$link".*?\}')) `
    'the guard cleanup does not check the note names a symlink before unlinking it'

# The lock the guard exists for is a `flock` on fd 6 of the run's shell, and the kernel gives it back
# when the last descriptor on it closes. A child that inherits fd 6 therefore holds that lock after
# its holder is gone, and the runs behind it wait for a lock nobody holds. The spawn points below
# are the ones that can outlive a step, so the script must close fd 6 in each. These checks read the
# script rather than run it: the alternative is a run that has to die to show the difference.
Check 'the token reporter is started with fd 6 closed' `
    ([regex]::IsMatch($srcText, '(?m)^\) 6>&- &$')) 'the reporter subshell still inherits the checkout lock on fd 6'
Check 'the build is started with fd 6 closed' `
    ([regex]::IsMatch($srcText, '"`\$build_progress" 6>&- &')) 'the setsid build still inherits the checkout lock on fd 6'
# The plan stage's subshell is `( RUNPLAN 2>&1 )`, and there is one per place the plan's output is
# started: the rows channel and the plan itself. The rule is "every site closes fd 6", not "one does",
# because one leaking subshell holds the checkout lock for the whole run: a version of this check that
# matched a single site was green while a second, leaking site stood beside it -- it answered for a
# text it had found a good line in, not for the property it is named after.
function Test-EveryPlanStageClosesFd6 {
    param([string]$Text)
    $sites = [regex]::Matches($Text, '(?m)\( RUNPLAN 2>&1 \)').Count
    $closed = [regex]::Matches($Text, '(?m)\( RUNPLAN 2>&1 \) 6>&-').Count
    return ($sites -gt 0 -and $sites -eq $closed)
}
# What the site writes through after the close is the spelling of the day -- a `tee` today, because the
# rows and the plan's own output share one reader -- and it is not what is judged: the close is, and it
# has to come right after the subshell, before the stage hands its output to anything.
Check 'the plan stage closes fd 6' `
    (Test-EveryPlanStageClosesFd6 $srcText) 'a `( RUNPLAN 2>&1 )` site still inherits the checkout lock on fd 6'
Check 'the plan''s --ListKnown rows channel closes fd 6' `
    ([regex]::IsMatch($srcText, "\( RUNPLAN 2>&1 \) 6>&- \| tee 'TEETMP'")) 'the plan behind the rows tee still inherits the checkout lock on fd 6'
Check 'the AST recorder closes fd 6' `
    ([regex]::IsMatch($srcText, 'check\.py snapshot --update\w+ 2>&1 6>&-')) 'the parse-check recorder still inherits the checkout lock on fd 6'
Check 'the editor install closes fd 6' `
    ([regex]::IsMatch($srcText, '--no-audit --no-fund \) 6>&-')) 'the npm ci install still inherits the checkout lock on fd 6'
# The rule above was written once as "does fd 6 get closed at a plan stage", which a text with two
# sites answers by finding one good line. These three texts are what keeps it from drifting back: the
# one it has to refuse is the real shape of the defect, a closed site beside a leaking one.
Check 'the fd 6 rule refuses a leaking plan stage beside a closed one' `
    (-not (Test-EveryPlanStageClosesFd6 "( RUNPLAN 2>&1 ) 6>&- | tee 'T'`n( RUNPLAN 2>&1 ) | tee 'T'`n")) `
    'the rule called a text with one leaking site green'
Check 'the fd 6 rule accepts two closed plan stages' `
    (Test-EveryPlanStageClosesFd6 "( RUNPLAN 2>&1 ) 6>&- | tee 'T'`n( RUNPLAN 2>&1 ) 6>&- | tee 'T'`n") `
    'the rule called a text with two closed sites red'
Check 'the fd 6 rule refuses a text that carries no plan stage' `
    (-not (Test-EveryPlanStageClosesFd6 "echo not a plan stage`n")) `
    'the rule called a text with no plan stage green (a moved line would read as a close)'

. (Join-Path $PSScriptRoot 'git-bash.ps1')
$bash = Get-GitBash
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('camel-orphan-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
function ToBash([string]$p) { $p -replace '\\', '/' }
$utf8 = New-Object System.Text.UTF8Encoding($false)
function WriteLf([string]$path, [string]$text) {
    [IO.File]::WriteAllText($path, ($text -replace "`r`n", "`n"), $utf8)
}

if ($guard -and $bash) {
    WriteLf (Join-Path $scratch 'syntax.sh') ("orphan_dir=x`n" + $guard + "`n")
    & $bash -n (ToBash (Join-Path $scratch 'syntax.sh')) 2>$null
    Check 'the fragment passes bash -n' ($LASTEXITCODE -eq 0)
} elseif (-not $bash) {
    $script:skipped++
    Write-Host '  SKIP  the fragment passes bash -n -- no Git for Windows bash found'
} else {
    Check 'the fragment passes bash -n' $false 'no fragment'
}

# --- behaviour ----------------------------------------------------------------
$canRun = $false
$why = ''
if (-not $guard) { $why = 'no fragment' }
elseif (-not $bash) { $why = 'no Git for Windows bash found' }
else {
    # The guard ends what a run started by process group and by pid, and MSYS has neither: `kill --
    # -<pgid>` does not exist there and `/proc` shows only the shell's own processes, so a sweep that
    # is right on the host reads nothing here. Measured on Git for Windows: the adopted process is
    # alive at the run's end and stays alive, and it is gone on the build host. A check that cannot
    # mean anything is skipped with the reason, not counted as a pass.
    $platform = if ($OnHost) { 'the host' } else { (& $bash -c 'uname -o 2>/dev/null || echo unknown' 2>$null) -join '' }
    if ("$platform" -match 'Msys|Cygwin') {
        $why = "Git's bash on $platform has no process groups and only a partial /proc"
    } elseif ($OnHost) {
        $canRun = $true
    } else {
        WriteLf (Join-Path $scratch 'probe.sh') ('read -r s < /proc/$$/stat && set -- ${s##*) } && [ -n "$2" ] && bash -c ''read -r t < /proc/$PPID/stat && echo yes; :''')
        $probe = & $bash (ToBash (Join-Path $scratch 'probe.sh')) 2>$null
        if ("$probe".Trim() -eq 'yes') { $canRun = $true } else { $why = '/proc/<pid>/stat is not readable in this bash' }
    }
}

if (-not $canRun) {
    $script:skipped += $behaviourChecks
    Write-Host ("  SKIP  {0} behaviour checks not run -- {1}" -f $behaviourChecks, $why)
} else {
    $w = if ($OnHost) { '/tmp/' + (Split-Path -Leaf $scratch) } else { ToBash $scratch }
    # The guard as shipped: it begins itself at the top of whatever sources it, taking its starter from
    # `$PPID` exactly as the top of the remote script does.
    WriteLf (Join-Path $scratch 'guard.sh') ($guard + "`n")
    # The guard's functions without the line that starts it on the caller: -Cancel runs
    # `orphan_watch 0 <holder>` itself, and case J drives that same call beside a run.
    $guardFns = (($guard -split "`n") | Where-Object { $_.TrimEnd("`r") -ne 'orphan_begin "$PPID"' }) -join "`n"
    WriteLf (Join-Path $scratch 'guardfn.sh') ($guardFns + "`n")

    # The stub run: the guard on top as in the remote script, then a child that stays, a grandchild,
    # and one in its own session; each records its pid. Then it waits, like a run queued for a slot.
    WriteLf (Join-Path $scratch 'stub.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
echo "line-out-1"
echo "line-err-1" >&2
bash -c 'echo $$ > "__W__/pid.child"; exec sleep 300' &
bash -c 'bash -c "echo \$\$ > __W__/pid.grand; exec sleep 300" & wait' &
if command -v setsid >/dev/null 2>&1; then
    setsid bash -c 'echo $$ > "__W__/pid.session"; exec sleep 300' &
else
    bash -c 'echo $$ > "__W__/pid.session"; exec sleep 300' &
fi
echo $$ > "__W__/pid.run"
wait
'@ -replace '__W__', $w)

    # A run that talks and ends; the second half comes after the stream's reader has left (case D).
    WriteLf (Join-Path $scratch 'talk.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
for i in 1 2 3; do echo "out $i"; echo "err $i" >&2; done
sleep 2
for i in 4 5 6; do echo "out $i"; echo "err $i" >&2; done
echo "__CAMEL_REMOTE_EXIT__=0"
'@ -replace '__W__', $w)

    # A run that starts two long-lived children and then has its own shell killed between two polls:
    # by then the kernel has adopted the children, and one of them moved to a session of its own, so
    # the parent links the sweep reads are gone. What ends them is the list the watchdog wrote down
    # while the run was still alive, which is the whole reason it writes one down.
    WriteLf (Join-Path $scratch 'short.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
bash -c 'echo $$ > "__W__/pid.short"; exec sleep 300' &
if command -v setsid >/dev/null 2>&1; then
    setsid bash -c 'echo $$ > "__W__/pid.short_session"; exec sleep 300' &
else
    bash -c 'echo $$ > "__W__/pid.short_session"; exec sleep 300' &
fi
echo $$ > "__W__/pid.short_run"
sleep 5
'@ -replace '__W__', $w)

    # A run that ends on its own with two children still under it, one in a session of its own: the
    # shape of a run whose cases outlive it, with nobody left to notice. The run's exit is the last
    # place that can take them, and its own copies of its two streams have to survive that sweep.
    WriteLf (Join-Path $scratch 'exitrun.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
echo "before-exit"
bash -c 'echo $$ > "__W__/pid.exit_child"; exec sleep 300' &
if command -v setsid >/dev/null 2>&1; then
    setsid bash -c 'echo $$ > "__W__/pid.exit_session"; exec sleep 300' &
else
    bash -c 'echo $$ > "__W__/pid.exit_session"; exec sleep 300' &
fi
sleep 1
echo "after-exit"
'@ -replace '__W__', $w)

    # A run that starts a process which is adopted by init while the run is still alive -- the shape
    # of the four processes one plan's run left on the host for 21 hours. The parent links cannot
    # name it by the time the run ends; the record the watchdog writes down can.
    WriteLf (Join-Path $scratch 'adopted.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
bash -c 'bash -c "echo \$BASHPID > __W__/pid.adopted; exec sleep 300" & sleep 3' &
sleep 4
if kill -0 "$(cat "__W__/pid.adopted" 2>/dev/null)" 2>/dev/null; then
    echo "ADOPTED_ALIVE=1"
else
    echo "ADOPTED_ALIVE=0"
fi
echo "adopted-run-ends"
'@ -replace '__W__', $w)

    # A run that prints a line a second for eight seconds and ends with its exit line.
    WriteLf (Join-Path $scratch 'slow.sh') (@'
set -u
orphan_dir="__W__/runs"
. "__W__/guard.sh"
for i in 1 2 3 4 5 6 7 8; do echo "slow $i"; sleep 1; done
echo "__CAMEL_REMOTE_EXIT__=0"
'@ -replace '__W__', $w)

    # A run that puts an install link in its checkout (out/latest toward a kept copy) and writes the
    # note the guard's endings read. The two ways a run can be ended from outside are tried on it:
    # -Cancel's watchdog (case J) and the run's own watchdog when its reader goes away (case K).
    WriteLf (Join-Path $scratch 'linkrun.sh') (@'
set -u
orphan_dir="__W__/runs"
orphan_out_link="__W__/out-link"
. "__W__/guard.sh"
mkdir -p "__W__/checkout/out" "__W__/kept"
echo kept > "__W__/kept/product"
ln -s "__W__/kept" "__W__/checkout/out/latest"
printf '%s\n' "__W__/checkout/out/latest" > "$orphan_out_link"
echo $$ > "__W__/pid.link_run"
sleep 300
'@ -replace '__W__', $w)

    # A run that refuses early, after it has put its link in the checkout: its exit goes through
    # the guard's exit trap, not the normal cleanup line that removes the link.
    WriteLf (Join-Path $scratch 'earlyexit.sh') (@'
set -u
orphan_dir="__W__/runs"
orphan_out_link="__W__/out-link"
. "__W__/guard.sh"
mkdir -p "__W__/checkout/out" "__W__/kept" "__W__/real/out/latest"
echo kept > "__W__/kept/product"
echo real > "__W__/real/out/latest/file"
ln -s "__W__/kept" "__W__/checkout/out/latest"
printf '%s\n' "__W__/checkout/out/latest" "__W__/real/out/latest" > "$orphan_out_link"
echo "refusing: the run ends before its normal cleanup"
exit 4
'@ -replace '__W__', $w)

    WriteLf (Join-Path $scratch 'drive.sh') (@'
set -u
export CAMEL_ORPHAN_POLL_S=1 CAMEL_ORPHAN_GRACE_S=2 CAMEL_ORPHAN_ATTACH_S=0
W="__W__"
alive() { [ -n "$1" ] && kill -0 "$1" 2>/dev/null; }
pid_of() { cat "$W/pid.$1" 2>/dev/null; }
wait_for_pids() {
    for i in $(seq 1 40); do
        [ -s "$W/pid.run" ] && [ -s "$W/pid.child" ] && [ -s "$W/pid.grand" ] && [ -s "$W/pid.session" ] && return 0
        sleep 0.25
    done
    return 1
}
wait_for_short() {
    for i in $(seq 1 40); do
        [ -s "$W/pid.short_run" ] && [ -s "$W/pid.short" ] && [ -s "$W/pid.short_session" ] && return 0
        sleep 0.25
    done
    return 1
}
res() { echo "RESULT $1 $2"; }
logged() { grep -l 'is gone' "$W"/runs/*.err 2>/dev/null | wc -l; }
killall_recorded() {
    for f in run child grand short short_run short_session; do p=$(pid_of $f); [ -n "$p" ] && kill -9 "$p" 2>/dev/null; done
    rm -f "$W"/pid.*
}
# Nothing of the last case may still be running when the next one starts: a case's stdout/stderr
# copies are written by tees the shell starts asynchronously, and a tee that starts after the next
# case wiped the directory recreates a file under an earlier case's name -- which is then the newest
# thing `ls | head -1` picks. That is a race in the harness, not in the guard, so the harness waits.
quiesce() {
    local i
    for i in $(seq 1 40); do
        [ -z "$(ps -ef 2>/dev/null | grep -F "$W" | grep -v grep)" ] && return 0
        sleep 0.25
    done
    return 0
}

# A: the starter (a shell that started run.sh and waits for it) is killed.
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
bash -c "bash $W/stub.sh > $W/a.out 2> $W/a.err & wait" &
reader=$!
if wait_for_pids; then res started 1; else res started 0; fi
kill -9 "$reader" 2>/dev/null
sleep 6
gone=1
for f in run child grand session; do alive "$(pid_of $f)" && gone=0; done
res a_gone $gone
res a_logged "$(logged)"
killall_recorded

# B: the starter lives; nothing is touched over several polls.
quiesce; rm -rf "$W/runs"
bash -c "bash $W/stub.sh > $W/b.out 2> $W/b.err & wait" &
reader=$!
wait_for_pids
sleep 5
kept=1
for f in run child grand session; do alive "$(pid_of $f)" || kept=0; done
res b_untouched $kept
res b_not_logged "$(logged)"
kill -9 "$reader" 2>/dev/null
killall_recorded


# C: the copy equals the stream; 25 old pairs are pruned so that 20 pairs stay.
quiesce; rm -rf "$W/runs"; mkdir -p "$W/runs"
for i in $(seq 1 25); do
    : > "$W/runs/old-$i.out"; : > "$W/runs/old-$i.err"
    touch -d "2020-01-01 00:00:$(printf %02d $i)" "$W/runs/old-$i.out" "$W/runs/old-$i.err"
done
bash "$W/talk.sh" > "$W/c.out" 2> "$W/c.err"
# The copies are written by tees this shell starts asynchronously, so they can still be arriving when
# the run has ended: wait until the pair stops growing, up to five seconds, and compare then.
settle_pair() {
    local last="" size i
    for i in $(seq 1 20); do
        size=$(cat "$W"/runs/*.out "$W"/runs/*.err 2>/dev/null | wc -c)
        [ "$size" = "$last" ] && return 0
        last=$size
        sleep 0.25
    done
    return 0
}
settle_pair
cp_out=$(ls "$W"/runs/*.out | grep -v old- | head -1)
cp_err=$(ls "$W"/runs/*.err | grep -v old- | head -1)
if cmp -s "$W/c.out" "$cp_out"; then res copy_out 1; else res copy_out 0; fi
if cmp -s "$W/c.err" "$cp_err"; then res copy_err 1; else res copy_err 0; fi
# The script that was executed is kept under the same stamp, so a failure on one of its own lines can
# be read afterwards rather than guessed at from the log's order once the scratch it was generated in
# is gone. Here the guard is sourced rather
# than embedded, so the file it names is the guard fragment itself.
cp_sh=$(ls "$W"/runs/*.sh 2>/dev/null | grep -v old- | head -1)
if [ -n "$cp_sh" ] && cmp -s "$W/guard.sh" "$cp_sh"; then res copy_script 1; else res copy_script 0; fi
res pairs "$(ls "$W"/runs/*.out | wc -l)"

# D: the stream's reader leaves after the first line; the host copy still has all seven lines.
quiesce; rm -rf "$W/runs"
bash "$W/talk.sh" 2>/dev/null | head -n 1 > /dev/null
sleep 4
res kept_after_reader "$(cat "$W"/runs/*.out 2>/dev/null | wc -l)"
# E: the run's own shell is killed between two polls. Its children are nobody's children after that
# and one of them is in a session of its own, so this is the reading that what the watchdog wrote
# down is what ends them -- and a process left running is what keeps the checkout lock held.
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
bash -c "bash $W/short.sh > $W/e.out 2> $W/e.err & wait" &
reader=$!
if wait_for_short; then res e_started 1; else res e_started 0; fi
sleep 2
kill -9 "$(pid_of short_run)" 2>/dev/null
sleep 6
gone=1
for f in short short_session; do alive "$(pid_of $f)" && gone=0; done
res e_gone $gone
res e_logged "$(logged)"
kill -9 "$reader" 2>/dev/null
killall_recorded

# F: the run ends by itself while two children are still under it -- one in the run's own group and
# one in a session of its own. Nobody is watching the starter any more, and the run's exit is the
# last place that can take them.
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
bash "$W/exitrun.sh" > "$W/f.out" 2> "$W/f.err"
sleep 1
gone=1
for f in exit_child exit_session; do alive "$(pid_of $f)" && gone=0; done
res f_gone $gone
settle_pair
res f_copy "$(cat "$W"/runs/*.out 2>/dev/null | wc -l)"
killall_recorded

# G: the run ends with a process under it that init adopted while the run was still alive -- the
# orphan the parent links cannot name any more, and the one that sits on a host for hours. The run
# says in its own stream that the process was alive when it ended, so "gone" cannot be read off a
# pid that was never written.
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
export CAMEL_ORPHAN_POLL_S=1
bash "$W/adopted.sh" > "$W/g.out" 2> "$W/g.err"
sleep 1
res g_alive "$(grep -c 'ADOPTED_ALIVE=1' "$W/g.out" 2>/dev/null)"
gone=1
alive "$(pid_of adopted)" && gone=0
res g_gone $gone
kill -9 "$(pid_of adopted)" 2>/dev/null
killall_recorded

# H: the starter is gone while the run still talks, and a second session reads on from the byte the
# first one reached. The run is not ended, both parts together are the whole output, and the exit line
# arrives. Then the same with nobody coming back: the run is ended once the wait is over.
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
export CAMEL_ORPHAN_ATTACH_S=6
bash -c "bash $W/slow.sh > $W/h1.out 2> $W/h1.err & wait" &
reader=$!
sleep 3
kill -9 "$reader" 2>/dev/null
got=$(wc -c < "$W/h1.out")
head -c "$got" "$W/h1.out" > "$W/h.all"
copy=$(ls "$W"/runs/*.out | head -1)
bash -c "bash ${copy%.out}.attach $((got + 1)) > $W/h2.out; :"
cat "$W/h2.out" >> "$W/h.all"
res h_lines "$(grep -c '^slow ' "$W/h.all")"
res h_exit "$(grep -c '^__CAMEL_REMOTE_EXIT__=0' "$W/h2.out")"
res h_end "$(tail -n 1 "$W/h2.out" | grep -c '^__CAMEL_REMOTE_ATTACH_END__')"
res h_logged "$(grep -l 'reads on' "$W"/runs/*.err 2>/dev/null | wc -l)"
quiesce; rm -rf "$W/runs"; rm -f "$W"/pid.*
bash -c "bash $W/stub.sh > $W/i.out 2> $W/i.err & wait" &
reader=$!
wait_for_pids
kill -9 "$reader" 2>/dev/null
sleep 3
alive "$(pid_of run)" && res i_waits 1 || res i_waits 0
sleep 10
alive "$(pid_of run)" && res i_gone 0 || res i_gone 1
killall_recorded

# J: -Cancel's way of ending a run -- its watchdog (reader zero) ends a run that put out/latest in
# its checkout. The link goes; the kept copy it pointed at stays.
quiesce; rm -rf "$W/runs" "$W/checkout" "$W/kept" "$W/real"; rm -f "$W"/pid.* "$W/out-link"
bash -c "bash $W/linkrun.sh > $W/j.out 2> $W/j.err & wait" &
reader=$!
for i in $(seq 1 40); do [ -s "$W/pid.link_run" ] && break; sleep 0.25; done
if [ -L "$W/checkout/out/latest" ]; then res j_linked 1; else res j_linked 0; fi
. "$W/guardfn.sh"
orphan_out_link="$W/out-link"
( orphan_watch 0 "$(pid_of link_run)" /dev/null )
sleep 1
if [ -e "$W/checkout/out/latest" ] || [ -L "$W/checkout/out/latest" ]; then res j_link_gone 0; else res j_link_gone 1; fi
if [ -f "$W/kept/product" ]; then res j_kept 1; else res j_kept 0; fi
kill -9 "$reader" 2>/dev/null
killall_recorded

# K: the reader goes away: the run's own watchdog ends it the same way, and the link goes too.
# The attach wait case H exported is reset: this case is about the ending, not about a reader that
# may come back.
export CAMEL_ORPHAN_ATTACH_S=0
quiesce; rm -rf "$W/runs" "$W/checkout" "$W/kept"; rm -f "$W"/pid.* "$W/out-link"
bash -c "bash $W/linkrun.sh > $W/k.out 2> $W/k.err & wait" &
reader=$!
for i in $(seq 1 40); do [ -s "$W/pid.link_run" ] && break; sleep 0.25; done
kill -9 "$reader" 2>/dev/null
sleep 8
if [ -e "$W/checkout/out/latest" ] || [ -L "$W/checkout/out/latest" ]; then res k_link_gone 0; else res k_link_gone 1; fi
if [ -f "$W/kept/product" ]; then res k_kept 1; else res k_kept 0; fi
killall_recorded

# L: a run that ends early on its own (an early refusal) leaves through the exit trap; the link it
# made goes, the install it points at stays, and a real out/<tag> directory the note names is left
# alone -- only a symlink is the note's to remove.
quiesce; rm -rf "$W/runs" "$W/checkout" "$W/kept" "$W/real"; rm -f "$W"/pid.* "$W/out-link"
bash "$W/earlyexit.sh" > "$W/l.out" 2> "$W/l.err"
rc=$?
res l_rc $rc
if [ -e "$W/checkout/out/latest" ] || [ -L "$W/checkout/out/latest" ]; then res l_link_gone 0; else res l_link_gone 1; fi
if [ -f "$W/kept/product" ]; then res l_kept 1; else res l_kept 0; fi
if [ -f "$W/real/out/latest/file" ]; then res l_real_kept 1; else res l_real_kept 0; fi
killall_recorded
'@ -replace '__W__', $w)

    $raw = if ($OnHost) {
        & scp -q -r $scratch "${OnHost}:$w" 2>&1
        & ssh -o ConnectTimeout=20 $OnHost "bash $w/drive.sh; rm -rf $w" 2>&1
    } else {
        & $bash (ToBash (Join-Path $scratch 'drive.sh')) 2>&1
    }
    $r = @{}
    foreach ($l in $raw) { if ("$l" -match '^RESULT (\S+) (\d+)') { $r[$Matches[1]] = [int]$Matches[2] } }
    $detail = (($raw | Out-String) -replace "`r", '').Trim()
    Check 'the stub run started its three children' ($r['started'] -eq 1) $detail
    Check 'starter killed: the run, a child, a grandchild and one in its own session are all gone' ($r['a_gone'] -eq 1) $detail
    Check 'starter killed: the host log has the line saying so' ($r['a_logged'] -eq 1) $detail
    Check 'starter alive: run and descendants are untouched' ($r['b_untouched'] -eq 1) $detail
    Check 'starter alive: nothing is logged as gone' ($r['b_not_logged'] -eq 0) $detail
    Check 'the host copy of stdout equals the stream' ($r['copy_out'] -eq 1) $detail
    Check 'the host copy of stderr equals the stream' ($r['copy_err'] -eq 1) $detail
    Check 'the script that was executed is kept beside the output' ($r['copy_script'] -eq 1) $detail
    Check 'only the newest 20 pairs stay (19 old + this run)' ($r['pairs'] -eq 20) $detail
    Check 'the host copy keeps all of stdout after the stream''s reader left' ($r['kept_after_reader'] -eq 7) $detail
    Check 'run''s own shell killed: what it started is gone even though it is nobody''s child by then' ($r['e_gone'] -eq 1) $detail
    Check 'run''s own shell killed: the host log has the line saying so' ($r['e_logged'] -eq 1) $detail
    Check 'the run ends with children under it: the children are gone' ($r['f_gone'] -eq 1) $detail
    Check 'the run ends with children under it: its copy still has the last line' ($r['f_copy'] -eq 2) $detail
    Check 'the run ends with one that init adopted: it was alive when the run ended' ($r['g_alive'] -eq 1) $detail
    Check 'the run ends with one that init adopted: the adopted process is gone' ($r['g_gone'] -eq 1) $detail
    Check 'connection lost: what the two sessions read is the whole output, no line twice' ($r['h_lines'] -eq 8) $detail
    Check 'connection lost: the second session gets the exit line' ($r['h_exit'] -ge 1) $detail
    Check 'connection lost: the second session says the run is over' ($r['h_end'] -eq 1) $detail
    Check 'connection lost: the host log names the reader that took over' ($r['h_logged'] -eq 1) $detail
    Check 'connection lost and nobody back yet: the run is still there' ($r['i_waits'] -eq 1) $detail
    Check 'connection lost and nobody came back: the run is ended' ($r['i_gone'] -eq 1) $detail
    Check 'a run''s out link is in its checkout while it runs' ($r['j_linked'] -eq 1) $detail
    Check '-Cancel''s ending: the out link the run put in the checkout is gone' ($r['j_link_gone'] -eq 1) $detail
    Check '-Cancel''s ending: the kept copy the link pointed at is still there' ($r['j_kept'] -eq 1) $detail
    Check 'reader gone: the run''s own watchdog takes the out link away' ($r['k_link_gone'] -eq 1) $detail
    Check 'reader gone: the kept copy the link pointed at is still there' ($r['k_kept'] -eq 1) $detail
    Check 'a run that refuses early: the out link it made is gone' ($r['l_link_gone'] -eq 1) $detail
    Check 'a run that refuses early: the kept copy the link pointed at is still there' ($r['l_kept'] -eq 1) $detail
    Check 'a run that refuses early: a real out/<tag> directory the note named is left alone' ($r['l_real_kept'] -eq 1) $detail
    Check 'a run that refuses early keeps its own exit code' ($r['l_rc'] -eq 4) $detail
}

if (-not $Keep) { Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue } else { Write-Host "kept: $scratch" }
Write-Host ''
Write-Host ("{0} checks, {1} failed, {2} skipped" -f $script:checked, $script:failed, $script:skipped)
if ($script:failed -gt 0) { exit 1 }
exit 0
