#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# Use of this source code is governed by the Apache License 2.0.
#
# host-tokens: the build host's shared budget, handed out per process instead of per run.
#
# A run that takes the whole machine for its whole duration is what made five waits of thirty
# minutes on 2026-11-24: one plan held the only test slot for twenty-five minutes while four runs
# queued behind it, three of them holding nothing but a hope. The budget this hands out is a
# **token**: one worker process, one token, returned when that process exits.
#
#   take N            take N tokens (blocking; while waiting it holds none and prints who holds what)
#   take-up-to N -- CMD
#                     take what is free now, up to N and never fewer than one, run CMD with that
#                     many workers, and give them back when CMD exits: a build asks for a width and
#                     takes what the host can carry instead of waiting for a full slot
#   run N -- CMD      take N tokens, run CMD with them, give them back when CMD exits
#   show          what the pool looks like now: free, held, and the peak so far
#   self-test     check the properties this exists for, without a host
#
#   run-quiet -- CMD  take one token and `exec` CMD: the per-case path, used by `host-case.sh`
#   serve             the host's broker: one per pool. It takes the pool's lock and holds it until it
#                     exits, so a second start says `serve is already running (pid N)` and leaves; it
#                     takes no tokens, it does not end when its stdin does, and `install` is what starts
#                     it. The pool is the file's directory, so the lock and the tokens are one thing.
#   lease             a lease for a caller that runs many cases at once (the test runner): the same
#                     protocol, and no lock -- two runs on one host both need their tokens. One
#                     long-lived process holds the tokens of the whole run, and the caller starts as
#                     many cases as it holds tokens instead of asking the pool for one per case. Lines in:
#                       hold [N]     take N tokens (default 1) at once, waiting its turn in the queue
#                                    like any taker: a run takes the width it asked for whole, or waits
#                                    for it, so runs are accounted in cores and not in halves of runs
#                       grow N       take up to N more, never waiting, and none while somebody is queued
#                       drop N       give N tokens back
#                       state        count the pool
#                       quit         give everything back and leave
#                     No line for CAMEL_LEASE_SILENCE_S seconds (60) is the same as quit: a caller that
#                     is stopped or wedged but not dead does not keep the tokens.
#                     Lines out, one per request:
#                       ready                  the process is up and the pool is prepared
#                       held H NICE WAIT_MS    after `hold`: the token is held (H is how many are held), NICE the
#                                              priority its class asks for, WAIT_MS how long the wait took
#                       held H                 after `grow` and `drop`: how many are held now
#                       none WAIT_MS           the wait ran out (CAMEL_TOKEN_WAIT_S): nothing was taken
#                       covered                the process runs inside a covering token and takes nothing
#                       state H FREE QUEUED HOLDERS POOL
#                                              H held here, FREE held by nobody, QUEUED other processes
#                                              waiting, HOLDERS processes holding tokens (this one
#                                              included), POOL the pool's size
#                     How many to hold, and when to change it, is the caller's decision: it reads `state`
#                     and the share of the pool it is owed. The locks are held on descriptors of this one
#                     process, so the kernel gives every token back when it exits for any reason, a killed
#                     caller included (end of input is the caller's death as this process sees it). The
#                     cases the caller starts run under CAMEL_TOKENS_COVERED=1, like the one `run-quiet`
#                     starts: whatever they start takes nothing more.
#
# A lease takes the run's whole width as one number of tokens (`hold N`) and is served all of them or
# waits its turn for all of them; its cases then run under it and take nothing more. Taking a part of the
# width and growing into the rest is what let several runs share a pool by halves: each held what was
# free, none was ever queued, and the host was filled by halves of runs rather than by runs. The pool's
# size is the host's cores less two (`nproc - 2`), so a token is a core and the number of tokens is the
# number of cores the machine may use; a width larger than the pool is cut to the pool and says so.
# `run-quiet` is the one place that says a process is inside a token: once its token is taken it sets
# CAMEL_TOKENS_COVERED=1 and CAMEL_TOKENS_HELD=1 for
# the case. `take`, `take-up-to` and `run` under COVERED take nothing and run the command: a
# descendant that waited for more tokens while its ancestor held one would be hold-and-wait, and several
# cases on a nearly full pool would wait on each other for good. `take-up-to` reports the width the
# covering token carries (`CAMEL_TOKENS_HELD`, at most what was asked for), so a sweep inside a case
# runs at the case's one-token width.
#
# `run-quiet` also tells its caller when the token is held and the command is about to start: if
# CAMEL_CASE_READY_FD names an open descriptor it writes one byte to it and closes it. The test runner
# starts a case's timeout on that byte, so the time a case spent in the queue is not charged to it.
#
# Waiting is not failing, and running out of the wait is not a red reading:
#
#   a token arrives in time   -> the caller runs
#   the wait runs out (CAMEL_TOKEN_WAIT_S, default 300) -> exit 6, naming who held the pool
#
# Exit 6 rather than 2 (`2` is this tool being asked something it cannot do, e.g. take more tokens
# than the pool has) and rather than 1 (a run that measured something and it was red). A run that
# could not get a token measured nothing, and that has to be its own answer.
#
# The same answer covers a host that is already too busy to be given more work, with one step before
# it: the pool waits for the host, and only a wait that runs out is a refusal.
#
#   the one-minute load (CAMEL_TOKEN_LOAD_MAX, off unless a caller names a number) has reached the limit
#        -> no token is handed out yet: `[tokens] deferred: 1m load L >= MAX` on stderr, the load is
#           re-read every CAMEL_TOKEN_RECHECK_S seconds (5), and the token is taken when it falls
#   still at or past the limit after CAMEL_TOKEN_WAIT_S (the wait a queued taker already has)
#        -> `[tokens] refused after W s: 1m load L >= MAX` on stderr and exit 6
#
# A token is one worker process, which says nothing about how many cores that process burns (a case
# driving a threaded referee under one token has burned more than one), and the machine is shared with
# work that takes no token at all. So the pool asks the kernel what the host looks like before it hands
# out more: a free token on a host past the limit is a wait turned into load. Waiting rather than
# refusing is the point: the load is the runs already on the machine, it falls as they finish, and a
# refusal would cancel the one job that may be what brings it down. A taker already in the queue
# re-reads the load on every pass, gives back what it holds and keeps its place (the head does not
# move).
#
# The pool's capacity is taken at the moment a ticket is issued, not once when the pool is
# made. The machine is shared with work that takes no token, and a token handed out into a host already
# carrying that work is a core spent competing with it:
#
#   available = nproc - 2 - max(0, 1m load - the tokens the pool is holding)
#
# clamped to [CAMEL_TOKEN_CAPACITY_FLOOR (8), nproc - 2]. `nproc - 2` is the pool's own size, and the
# difference between the load and the pool's in-use count is the work the pool did not hand out --
# another user's build, a service, a virtual machine. Only tickets not yet issued are counted against
# the number: a token already held is a worker already running, and taking it back would measure the
# machine it was cut on rather than the one it was started for. A taker that cannot be served keeps its
# place and re-reads the capacity every CAMEL_TOKEN_RECHECK_S seconds, as it re-reads the load. Every
# issuance appends one line to "$TOKEN_DIR/issue.log" with the capacity it was measured against, and
# `show` prints the current one: "the pool issued 8 of 30 because the machine carried 14 cores of other
# work" is a line a reader can check, not a number someone has to remember.
#
# There is no exemption from it. A `grow` of a lease, a `hold` of a new one and a plain
# `take` are one rule, because they are one resource: a token is a core, and a lease that holds tokens
# and asks for more is asking for cores the machine does not have free right now. It keeps the tokens it
# already holds and runs on them; the growth is granted when the load falls, which is the same way the
# load gate grants work. What a run loses to the capacity it loses without a line to appeal to, so
# nothing here grows past the number.
#
# The load limit is on work starting, and it has no exemption either.
# It used to let a lease that already held tokens grow without asking, on the argument that its growth
# replaces cases that have finished. That argument holds for the lease's bookkeeping and not for the
# machine: the token it grows into is a core running now, and a run's case that finished does not hand a
# core to the next one until the token is actually grown. A run under the limit keeps the tokens it has
# and runs on them; its growth is granted when the load falls. There is no deadlock in that: a holder
# waiting for growth waits on the machine, not on another holder's tokens, and it never gives up what it
# already has. The funnel class -- the merge gate's own work -- is not deferred at all: a gate that
# cannot start because the host is busy is the host never getting quieter.
# `CAMEL_TOKEN_LOAD_MAX=0` turns the reading off.
#
# Who holds a token is read from `/proc/locks`, not from `fuser`: `fuser` lists the processes with
# the file *open*, which includes a process that has already released it and a `$( ... )` that will
# be gone before the listing is printed. `/proc/locks` is the kernel's own table of held locks, and
# it is the only thing here that answers "held" rather than "opened".
#
# Two optional readings for a caller that takes a token per case in a long run (the test runner):
#
#   CAMEL_TOKEN_REPORT=FILE   append `<pid> <wait_ms> <tokens>` to FILE on every successful take
#   "$TOKEN_DIR/peak"         the largest number of tokens held at once, written by this script
#
# The second is why `tokensPeak` is a reading and not a zero: the pool records the high-water mark
# itself, because the caller that holds twelve tokens at once is not the one that can count them.
#
# The mechanism is `flock` on the token files, and that choice is the whole point: the kernel
# releases the lock when the holder dies, so a crashed run cannot carry a token away. No reclamation
# pass, no stale registration to clean up -- the failure mode that needed two criteria to act on
# (2026-11-24: `3312`, `47948`) cannot happen here.
#
# Who is served next is decided by an ordered wait queue, not by who polls first. A taker that finds the
# tokens it wants free and nobody waiting ahead of it takes them at once, without registering (so a
# token per test case stays cheap). Any other taker registers a ticket in "$TOKEN_DIR/queue" and keeps
# a `flock` on its own ticket file while it waits: the kernel then says which tickets are alive, and a
# ticket nobody holds a lock on belongs to a dead taker and is removed by whoever notices it. Ticket
# names carry a sequence number drawn from a counter file under its own `flock`, and the ticket becomes
# visible under that same lock, so the order of the names is the order of arrival.
#
# Only the head of the queue takes tokens. In `all` mode the head keeps what it has taken across passes
# until it has its width (a reservation), which is what stops a stream of one-token takers from
# starving a wide request; it cannot deadlock because a ticket that is not the head gives back
# everything it holds, so at most one ticket holds a partial allocation. In `upto` mode the head takes
# what is free (at least one) and goes. A waiter that is not the head blocks on the ticket directly
# ahead of it, so the next in line wakes when the one before it leaves instead of on a poll.
#
# The queue is ordered by (effective class, sequence). The class says how much the run matters to
# everyone else: `CAMEL_TOKEN_CLASS` is one of
#
#   funnel   what every lane waits on (the merge seat, a promotion)       nice 0
#   build    a build for one lane                                         nice 0
#   test     a per-case take, which is what a plan run is made of (default) nice 0
#   batch    work nobody is waiting for                                   nice 0
#
# Every class runs at nice 0: the pool decides *when* a run starts, and the CPU decides how fast the
# machine is -- a run that has been let in is not then made slower than the one beside it (D-1204-25).
# The class still orders the queue; it no longer changes the priority of what it starts.
#
# Every `CAMEL_TOKEN_AGE_S` seconds a ticket has waited (default 300) moves its effective class one step
# toward `build`, so nothing waits for ever behind a stream of more important arrivals. Aging stops at
# `build`: `funnel` is a class a caller declares, not one earned by waiting. A test ticket that has waited
# for an hour is still behind the merge seat that arrives now; were it to age into `funnel` it would tie
# with the seats by arrival and the seats' priority would be gone exactly when the pool is overloaded.
#
# A funnel ticket has that priority only while the tokens held by funnel-class holders are below a share
# of the pool, `CAMEL_TOKEN_FUNNEL_SHARE` (default half the pool, rounded down, and at least one). At or
# above the share a funnel ticket orders as `build`, so two seats that each ask for twelve of twenty-four
# cannot keep every other class out. The class of a holder is the last field of its record beside the token
# ("$TOKEN_DIR/token-NN.holder"); the count reads the records of the tokens the kernel says are locked,
# and runs only when a funnel ticket is ordered against other tickets (never on the fast path of a free
# token for a taker that is not funnel). `show` prints the count against the share. `run`,
# `take-up-to` and the per-case `run-quiet` start the command under `nice` by class; that only lowers
# the priority and needs no privilege. A process covered by `CAMEL_TOKENS_COVERED` is already inside the
# priority its covering case chose, so it is not lowered a second time.
#
# While a funnel-class run is active or queued, the classes other than funnel hold at most
# `CAMEL_TOKEN_NONFUNNEL_CORES` tokens (cores) together -- the pool less the seat's reserve, and at least
# one. The merge seat is what every lane waits on, so the rest of the pool makes room for it rather than
# filling the machine while it waits: a taker over that limit keeps its place, gives back what it
# reserved, says on stderr that it is giving way, and looks again every `CAMEL_TOKEN_RECHECK_S` seconds
# (5); a funnel run is never held back by it, and waiting out `CAMEL_TOKEN_WAIT_S` is still the one
# refusal (6). The limit is a number of cores, not of runs: a run is a name, and two runs of four cores
# each fill the same machine as one of eight. `CAMEL_TOKEN_NONFUNNEL_CORES=0` turns the rule off.
# A funnel run is known by a marker of its own under "$TOKEN_DIR/funnel" (one file per holder process,
# with the lock on it held for that process's life), so a run that is killed stops counting the moment
# the kernel releases its lock -- and the fast path of every other class costs one glob of an empty
# directory while no funnel run exists.
#
# Tokens are held on file descriptors that are inherited by the worker, so `run` is the safe form:
#   host-tokens.sh run 8 -- cmake --build build -j 8
# `take` exists for callers that must hold tokens across several commands in one shell; those callers
# hold them until they exit, which is the same guarantee.
#
# The holder record beside each token is *explanation*, not truth: it says who took it, for which
# lane, when, and in which class (the funnel share is counted from the class). If the record disagrees with the lock, the lock is right and the record is stale --
# that rule is written down because a record that is believed over the lock is how "registered but
# nothing is running" became a thing to clean up by hand.
set -u

TOKEN_DIR="${CAMEL_TOKEN_DIR:-/tmp/camel-tokens}"
# The pool is a count of cores, not of runs: `nproc` less two, which are left for git, ssh and the system
# itself. A run that takes a token is a run that should not have to wait for a core, and a
# build opened at the width it was granted (`-j $HOST_BUILD_JOBS`) is what keeps the pool's number and the
# compiler's number the same. The number is read from the host rather than written down: a written number
# is a number for one host, and a host whose cores change keeps the pool it had (a run on 40 cores bought
# nothing over one on 32). A caller that names `CAMEL_TOKENS` still decides.
host_cores() {
    local n
    n=$(nproc 2>/dev/null) || n=''
    case "$n" in
        ''|*[!0-9]*) printf '32' ;;
        *) printf '%s' "$n" ;;
    esac
}
pool_cores=$(( $(host_cores) - 2 ))
[ "$pool_cores" -ge 1 ] || pool_cores=1
POOL_SIZE="${CAMEL_TOKENS:-$pool_cores}"
# The number is the host's, and the pool's record follows it rather than deciding it: `prepare` writes
# `inodes.size` from `POOL_SIZE` and makes or clears the files that number asks for, so a pool made on a
# machine with fewer cores is raised the next time it is prepared. `inodes.size` is read for the record
# of what the pool was, never adopted as the ceiling -- a number an older host wrote would otherwise be
# the ceiling of a newer one: a pool of twenty-four on a machine with thirty cores stayed at twenty-four
# for as long as an unnamed invocation took the record for the answer instead of the host (`show`
# prepares, so it also writes the number it declares).
# Who is asking, for the record and for the queue message. A lane sets these; a bare run says so.
LANE="${CAMEL_LANE:-$(basename "$PWD")}"
WHO="${CAMEL_TOKEN_WHO:-$$}"

# --- the serve lock -------------------------------------------------------------------------------
#
# One `serve` daemon per host, and the lock is how the next one knows: replacing the installed script
# while an old serve kept its PID and its old code is how a run measured with one version and was
# accounted by another. The lock lives beside the pool and its directory is what is atomic (`mkdir`):
# a file with a PID in it is not, because two starts can both find it missing.
#
#   $CAMEL_HOST_HOME/tokens/serve.lock/{pid,version,started,cwd,script}
#
# `script` is the path of the copy that took the lock, and it is what says *whose* serve the host runs:
# a checkout's copy of this file and the installed one are the same bytes only until one of them is
# edited, and a serve left running by a checkout is how every other lane came to lease against a version
# it was not -- `[TOKEN] no token within the wait` while the pool showed free tokens, because the serve
# they started exited at the lock and their lease had nobody to ask. So no lane starts a serve: the
# serve belongs to the installed copy (`install` starts it), and a copy that is not that one refuses to
# become it (`serve_require_installed` below). A lock written before this field existed has no `script`,
# which is read as "unknown", never as "not installed".
#
# `CAMEL_HOST_HOME` is what makes the lock testable: a test points it at a temporary directory and
# starts real serves there without touching the host's own lock or pool. That is also why the
# installed-only rule below stands aside when it is set: a host home of its own is a pool of its own.
#
# `install` keeps the broker with the installed copy after the start : a broker whose command
# line names another copy is stopped there, by the PID the record names, and said before it is stopped. A
# broker that is the installed copy with another PID is a restart of the host's own serve, and is left alone.
HOST_HOME="${CAMEL_HOST_HOME:-${HOME:-/tmp}/.cache/camel-host}"
SERVE_LOCK="$HOST_HOME/tokens/serve.lock"
# The broker is the pool's one server, and the pool (the token directory every home on this host shares)
# is what it serves: the lock that says "one broker" is a kernel flock on this file *in the pool*, taken by
# the serving process and held until it exits. A PID written in a file cannot say whether its holder is
# alive -- that reading cost a night of stale-lock guessing -- but the kernel can, and it releases this
# lock however the process dies.
#
# A run's lease (`lease`) is not the broker and takes no lock: two runs' leases on one host must both get
# their tokens, and a lock there is the shape of a run that exits at a broker lock -- the second run exits at the lock, its lease
# waits out, and the run reports `no token within the wait` on a pool that had free tokens all along.
BROKER_LOCK="$TOKEN_DIR/serve.broker"
BROKER_FD=''
# The path of this file, absolute, for the record below: `$0` is whatever the caller typed, and the record
# is read by other processes from other directories (and by a post-mortem, later).
SELF_SCRIPT=$(cd "$(dirname "$0")" 2>/dev/null && printf '%s/%s' "$(pwd)" "$(basename "$0")")
[ -n "$SELF_SCRIPT" ] || SELF_SCRIPT="$0"
# Who may be the host's serve: the installed copy only (D-1204-58). `CAMEL_TOKENS_SERVE_FROM_INSTALLED=0`
# turns the rule off for a host that means to run a serve out of a checkout.
SERVE_FROM_INSTALLED_ONLY="${CAMEL_TOKENS_SERVE_FROM_INSTALLED:-1}"

die() { echo "host-tokens: $*" >&2; exit 2; }

# A name for the code in `$1`: the first twelve hex digits of its sha256, so the lock says which
# build of this script a serve is running even after the file behind it was replaced.
tokens_version() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" 2>/dev/null | cut -c1-12
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" 2>/dev/null | cut -c1-12
    else
        cksum "$1" 2>/dev/null | cut -d' ' -f1
    fi
}

# The lock's own fields, one per line on stdout, in the order the refusal prints them. Fails when the
# directory is half-written (it exists, `pid` does not yet): that start is still in progress. `script`
# is the fifth line and may be empty (a lock written before it existed, or a test's hand-written one).
serve_lock_fields() {
    local f
    for f in pid version started cwd; do
        [ -f "$SERVE_LOCK/$f" ] || return 1
        tr -d '\n' <"$SERVE_LOCK/$f"
        echo
    done
    if [ -f "$SERVE_LOCK/script" ]; then tr -d '\n' <"$SERVE_LOCK/script"; fi
    echo
}

serve_lock_pid() { cat "$SERVE_LOCK/pid" 2>/dev/null; }

# The host `install` may run on: the build host named by `sshHost` in the tree's
# internal/tools/camel-gate.local.json. `install` refuses anywhere else. It has been run on the wrong
# machine once -- a workstation WSL, where nproc is 28 rather than the build host's 32 -- and a pool
# of 30 on the wrong machine is a change nobody asked for.
install_host_expected() {
    if [ -n "${CAMEL_INSTALL_HOST:-}" ]; then printf '%s\n' "$CAMEL_INSTALL_HOST"; return 0; fi
    local cfg="${PWD}/internal/tools/camel-gate.local.json"
    [ -r "$cfg" ] || return 1
    sed -n 's/.*"sshHost"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$cfg" | head -1
}

# A temporary `CAMEL_HOST_HOME` is how the tests run a real install without touching the host's own
# lock and pool; the check is skipped there and only there.
install_host_ok() {
    local here expected
    here=$(hostname 2>/dev/null || echo '')
    [ -n "$here" ] || { echo "host-tokens: refusing to install: hostname cannot be read" >&2; return 1; }
    [ -n "${CAMEL_HOST_HOME:-}" ] && return 0
    expected=$(install_host_expected) || expected=''
    if [ -z "$expected" ]; then
        # The sentence names the variable and its use: "no expected host is known" told a person
        # what was missing, not what to set. One sentence, and the README's pool section quotes it word for
        # word, so a later change to either is a change to both.
        echo "host-tokens: refusing to install: set CAMEL_INSTALL_HOST=<host> to confirm the expected host; this host is '${here}'" >&2
        return 1
    fi
    [ "$here" = "$expected" ] && return 0
    echo "host-tokens: refusing to install: this host is '${here}', and install only runs on the build host '${expected}'" >&2
    echo "host-tokens: install reaches the build host through internal/tools/camel-remote.ps1; a workstation's own pool is not the build host's" >&2
    return 1
}

# Is this token file locked by somebody? `flock -n` is the truth, and on a kernel whose /proc/locks
# does not list a flock taken on an inherited descriptor (WSL2) it is the only reading that says a
# token is held. The descriptor is closed at once: this is a probe, not a hold.
PROBE_USED=''
probe_held() {
    local file="$1" fd=39
    eval "exec $fd>\"$file\"" 2>/dev/null || return 1
    if flock -n "$fd" 2>/dev/null; then
        eval "exec $fd>&-"
        return 1
    fi
    eval "exec $fd>&-"
    PROBE_USED=1
    return 0
}

# The script a process's command line names: the first word that is a copy of this file. Prints nothing when
# there is none (a process this script cannot read, or one whose command line names it another way).
proc_script_of() {
    local field
    while IFS= read -r field; do
        case "$field" in
            *host-tokens.sh)
                printf '%s\n' "$field"
                return 0
                ;;
        esac
    done <<<"$(tr '\0' '\n' <"/proc/$1/cmdline" 2>/dev/null)"
    return 0
}

# Whether a pid is a taker being asked to serve, read argument by argument: an argument that is a copy of
# this script, followed by the word `serve`. A whole command line that merely contains those words is a
# shell running somebody's text -- a heredoc whose body mentions `host-tokens.sh serve` -- and stopping it
# killed the shell an install was running from. So the arguments are what is compared, and an argument
# carrying whitespace is text, never a path.
pid_is_serve() {
    local pid=$1 arg next=0
    while IFS= read -r arg; do
        if [ "$next" = 1 ]; then
            [ "$arg" = 'serve' ] && return 0
            return 1
        fi
        case "$arg" in
            *[[:space:]]*) ;;
            *host-tokens.sh) next=1 ;;
        esac
    done <<<"$(tr '\0' '\n' <"/proc/$pid/cmdline" 2>/dev/null)"
    return 1
}

# The serve `install` may replace, from the record alone: the pid it names, if that pid is alive and its
# own argv is a taker being asked to serve. Nothing is scanned: a process is not a serve because its
# command line mentions one.
serve_from_record() {
    local pid
    pid=$(tr -d '\n' <"$SERVE_LOCK/pid" 2>/dev/null)
    [ -n "$pid" ] || return 1
    kill -0 "$pid" 2>/dev/null || return 1
    pid_is_serve "$pid" || return 1
    printf '%s\n' "$pid"
}

serve_refuse() {
    # The sentence names the PID, because "already running" without one is what sent a person looking for a
    # process they could not name. The PID is the kernel's: whoever holds the broker lock open.
    echo "host-tokens: serve is already running (pid ${1:-unknown})" >&2
    [ -n "${2:-}" ] && echo "host-tokens: that serve is version $2, started $3, cwd $4${5:+ script $5}" >&2
    echo "host-tokens: the broker lock is $BROKER_LOCK (stop that serve, or run \`host-tokens.sh install\` to replace it)" >&2
    exit 3
}

# A lane does not own the host's serve (D-1204-58): the serve is the installed copy's, started by
# `install`, and a copy of this script that is not that one refuses to become the owner. The failure this
# replaces was silent and expensive -- the first run of an evening started a serve out of whatever
# checkout happened to run first, every other lane's serve then exited at the lock, and their leases
# reported "no token within the wait" while the pool showed free tokens. Refusing here says which copy
# was asked, which copy is installed, and what to do about it.
#
# A `CAMEL_HOST_HOME` of the script's own is a pool of its own (how the lock tests run), so the rule
# stands aside for it: those serves never touch the host's lock or pool.
serve_require_installed() {
    [ "$SERVE_FROM_INSTALLED_ONLY" = 1 ] || return 0
    [ -z "${CAMEL_HOST_HOME:-}" ] || return 0
    local want
    want=$(installed_path)
    [ "$SELF_SCRIPT" = "$want" ] && return 0
    echo "host-tokens: refusing to serve: the host's serve belongs to the installed copy ($want), and this is $SELF_SCRIPT" >&2
    echo "host-tokens: 请在构建机执行 \`camel-run.sh install\`" >&2
    echo "host-tokens: (a lane never starts a serve: a serve of another version is what makes every other lane's lease fail while the pool has free tokens)" >&2
    exit 4
}

# The broker lock: a kernel flock on a file in the pool, held by this process until it exits. The kernel
# is the reading -- a PID in a file says who *wrote* it, not who is alive -- and the file is in the pool
# rather than in a cache directory because the pool is what every home on the host shares: two homes with
# one pool used to be able to start two brokers over the same tokens.
#
# The record beside it (`$SERVE_LOCK`: pid, version, started, cwd, script) is written after the lock is
# taken and is what `show` and `install` read to name the broker. It is a record, not a lock: nothing is
# refused or stopped because of what it says, only reported.
# The broker's PID, for the refusal sentence: the record's when that process is alive, else the first
# process the kernel names as holding the lock file open. `fuser` lists every process with the file open
# and a broker's children inherit the descriptor, so its list is not one PID -- the record is, and the
# kernel's first entry is the fallback for a broker that died before writing its record.
broker_pid() {
    local p
    p=$(serve_lock_pid 2>/dev/null)
    if [ -n "$p" ] && kill -0 "$p" 2>/dev/null; then
        printf '%s\n' "$p"
        return 0
    fi
    p=$(fuser "$BROKER_LOCK" 2>/dev/null | tr -s ' ' '\n' | sed -n '1p')
    printf '%s\n' "$p"
}

serve_broker_lock() {
    # A fixture's serve takes its own pool: the shared pool's broker lock belongs to the lane's broker,
    # and a check that starts one there holds the lock every other run on the machine needs. The
    # self-test names its own pools; a check that starts a serve without one is a defect in the check,
    # and it is refused here rather than discovered as a lane that cannot install.
    if [ "${CAMEL_SELFTEST:-0}" = 1 ] && [ "$TOKEN_DIR" = '/tmp/camel-tokens' ]; then
        die "a self-test check started a serve on the shared pool /tmp/camel-tokens: a fixture's serve takes its own pool (CAMEL_TOKEN_DIR), the shared pool's broker lock is every run's"
    fi
    mkdir -p "$TOKEN_DIR" 2>/dev/null || die "the pool directory $TOKEN_DIR cannot be made"
    # An upgraded broker inherits the lock from the image it replaced. The inherited
    # descriptor *is* the lock -- same open file description, same process -- and a second `flock` on the
    # same file would be refused even from this process (measured: the inherited fd re-locks, a fresh open
    # is blocked), so the descriptor is adopted here instead of opened again.
    if [ -n "${CAMEL_TOKEN_SERVE_FD:-}" ] && [ -e "/proc/$$/fd/${CAMEL_TOKEN_SERVE_FD}" ]; then
        BROKER_FD="$CAMEL_TOKEN_SERVE_FD"
        unset CAMEL_TOKEN_SERVE_FD
        return 0
    fi
    exec {BROKER_FD}>>"$BROKER_LOCK" || die "the broker lock $BROKER_LOCK cannot be opened"
    if ! flock -n "$BROKER_FD" 2>/dev/null; then
        local pid version started cwd script
        pid=$(broker_pid)
        if fields=$(serve_lock_fields); then
            version=$(printf '%s\n' "$fields" | sed -n '2p')
            started=$(printf '%s\n' "$fields" | sed -n '3p')
            cwd=$(printf '%s\n' "$fields" | sed -n '4p')
            script=$(printf '%s\n' "$fields" | sed -n '5p')
        fi
        serve_refuse "${pid:-unknown}" "${version:-}" "${started:-}" "${cwd:-}" "${script:-}"
    fi
}

serve_record_write() {
    mkdir -p "$SERVE_LOCK" 2>/dev/null || die "the serve record directory $SERVE_LOCK cannot be made"
    printf '%s\n' "$$" >"$SERVE_LOCK/pid"
    printf '%s\n' "$(tokens_version "$0")" >"$SERVE_LOCK/version"
    printf '%s\n' "$(date -u '+%Y-%m-%dT%H:%M:%SZ')" >"$SERVE_LOCK/started"
    printf '%s\n' "$(pwd)" >"$SERVE_LOCK/cwd"
    printf '%s\n' "$SELF_SCRIPT" >"$SERVE_LOCK/script"
}

serve_record_release() {
    # Only its own record: a newer broker's record is that broker's to keep.
    [ "$(serve_lock_pid)" = "$$" ] || return 0
    rm -rf "$SERVE_LOCK" 2>/dev/null
}

# Milliseconds since the epoch, in a variable and not on stdout: a `$(date +%s%N)` costs a fork and
# an exec, and this is measured on every take. Measured on the loaded host: 110 ms a take with two
# `date` execs, 6 ms with the builtin. A reading that costs more than what it measures is not worth
# keeping, and this one was close to that for a pool taking one token per test case.
now_ms() {
    if [ -n "${EPOCHREALTIME:-}" ]; then
        local t="${EPOCHREALTIME//[!0-9]/}"
        NOW_MS=$((t / 1000))
    else
        NOW_MS=$(( $(date +%s%N 2>/dev/null || echo 0) / 1000000 ))
    fi
}

# The refusal a run gets when it could not join the pool: one line, naming the tree the run
# is in, the client that tree is running, and what aligns it -- the same three things `camel-run`'s
# refusal names, because a reader who sees the line once should not have to learn a second vocabulary for
# the same finding. Exit 4, the code both refusals use: the run was not admitted.
refuse_unjoined() {
    local tree="${PWD}" ver
    ver=$(git -C "$tree" rev-parse --short=12 HEAD 2>/dev/null || true)
    if [ -z "$ver" ]; then
        # The tree is not a checkout (a run started from a home directory): the client's version is then
        # the taker's own bytes, which is the thing that would have to change for the run to join.
        ver="md5 $(md5sum "${SELF_SCRIPT:-$0}" 2>/dev/null | cut -d' ' -f1)"
    fi
    echo "host-tokens: this run did not join the pool's lease: tree=$tree client=$ver -- align: git -C $tree merge origin/integration, then rerun (a run holds one lease for its cases, not one token per case)" >&2
    exit 4
}

# The wait ran out: nothing was measured. `show` to stderr, because the caller's stdout is the
# output of the command it never ran.
die_wait() {
    # A run that was taking its own admission (`CAMEL_TAKE_REFUSE=1`, set by `run-quiet`) is refused in the
    # run's own words rather than in the pool's: the finding is "this run could not join the pool", and the
    # line that says so names the tree and what aligns it.
    [ "${CAMEL_TAKE_REFUSE:-0}" = '1' ] && refuse_unjoined
    echo "host-tokens: $*" >&2
    show >&2
    exit 6
}

# The wait is the one number `-SlotWaitSeconds` of `camel-remote.ps1` hands a run, and this is the
# default it carries when nothing hands it one: 300 s, not 0 -- a wait that defaults to nothing is not a
# default, and the caller that forgets the number must still be waiting when the pool is busy.
WAIT_S="${CAMEL_TOKEN_WAIT_S:-300}"
case "$WAIT_S" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_WAIT_S is not a number of seconds: '$WAIT_S'" ;;
esac

# The size must be a number a pool can exist at: 1 is a serial machine, 0 is not a machine.
case "$POOL_SIZE" in
    ''|*[!0-9]*) die "CAMEL_TOKENS is not a number: '$POOL_SIZE'" ;;
esac
[ "$POOL_SIZE" -ge 1 ] || die "CAMEL_TOKENS is $POOL_SIZE; a pool of fewer than one token runs nothing"

# The class of this process. RANK orders the queue (lower is served first) and NICE_N is the CPU
# priority its command runs under.
CLASS_NAMES=(funnel build test batch)
set_class() {
    case "$1" in
        funnel) CLASS_RANK=0; NICE_N=0 ;;
        build)  CLASS_RANK=1; NICE_N=0 ;;
        test)   CLASS_RANK=2; NICE_N=0 ;;
        batch)  CLASS_RANK=3; NICE_N=0 ;;
        *) die "CAMEL_TOKEN_CLASS is '$1', not one of funnel, build, test, batch" ;;
    esac
    TOKEN_CLASS="$1"
}
set_class "${CAMEL_TOKEN_CLASS:-test}"

# The load a take may not add to. `CAMEL_TOKEN_LOAD_MAX` (default 0, i.e. off) is the one-minute
# figure from `/proc/loadavg` at or above which the pool hands out nothing yet: a host already busy past
# what its workers need is not a host to start another case on, so the taker waits for the load to fall
# and is given a token when it does -- waiting, not refusing, because the load is the runs already on
# the machine and it falls as they finish; a refusal would cancel the one piece of work that may be
# what brings it down. It is off by default: on a shared host the reading is only as good as the other
# work on the machine is predictable, and a pool that stops handing out tokens stops the runs whose
# load it is measuring. A caller that wants it says the number.
LOAD_MAX="${CAMEL_TOKEN_LOAD_MAX:-0}"
case "$LOAD_MAX" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_LOAD_MAX is not a number: '$LOAD_MAX'" ;;
esac
# How often a waiting taker re-reads the load while it is over the limit.
RECHECK_S="${CAMEL_TOKEN_RECHECK_S:-5}"
case "$RECHECK_S" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_RECHECK_S is not a number of seconds: '$RECHECK_S'" ;;
esac
[ "$RECHECK_S" -ge 1 ] || die "CAMEL_TOKEN_RECHECK_S is $RECHECK_S; a re-check of under one second is a poll"
LOAD_NOW=0
LOAD_RAW='0.00'

# The one-minute load as hundredths, in LOAD_NOW and as it was written in LOAD_RAW. No `awk` and no
# `bc`: this runs on a take, and a take already pays for the token probes.
#
# `CAMEL_TOKEN_LOAD_NOW` is a load a check may hand in place of the host's own, and
# `CAMEL_TOKEN_LOAD_FILE` the same through a file it can rewrite while a long-lived process runs: a
# machine at hand may be idle, and what a check of this gate has to judge is the gate, not the machine.
# Nothing else sets either.
load_sample() {
    local l1 int frac
    l1="${CAMEL_TOKEN_LOAD_NOW:-}"
    if [ -z "$l1" ] && [ -n "${CAMEL_TOKEN_LOAD_FILE:-}" ]; then
        { read -r l1 _ < "$CAMEL_TOKEN_LOAD_FILE"; } 2> /dev/null || l1=''
    fi
    if [ -z "$l1" ]; then
        { read -r l1 _ < /proc/loadavg; } 2> /dev/null || l1=''
    fi
    case "$l1" in
        ''|*[!0-9.]*) LOAD_NOW=0; LOAD_RAW='0.00'; return 0 ;;
    esac
    LOAD_RAW="$l1"
    int="${l1%%.*}"
    frac="${l1#*.}"
    [ "$frac" = "$l1" ] && frac=''
    frac="${frac}00"
    LOAD_NOW=$(( 10#${int:-0} * 100 + 10#${frac:0:2} ))
}

# Whether this host is at or past the limit: 0 when it is, 1 when it is not. A limit of 0 is off, and
# so is the funnel class: it is the merge gate's own work, the one thing that must be able to run on a
# busy host (a gate that cannot start because the host is busy is the host never getting quieter).
load_refused() {
    [ "$LOAD_MAX" -gt 0 ] || return 1
    [ "$TOKEN_CLASS" != funnel ] || return 1
    load_sample
    [ "$LOAD_NOW" -ge $((LOAD_MAX * 100)) ]
}

# What a taker says while it waits for the load to fall, and what it says if it never does.
defer_note() {
    load_sample
    echo "[tokens] deferred: 1m load $LOAD_RAW >= $LOAD_MAX (lane=$LANE, class=$TOKEN_CLASS, re-reading every ${RECHECK_S}s)" >&2
}

# The wait for the load ran out: nothing was taken, so nothing is measured -- the same answer, and the
# same exit code, as a wait for a token that ran out (see the header).
die_load() {
    [ "${CAMEL_TAKE_REFUSE:-0}" = '1' ] && refuse_unjoined
    load_sample
    echo "[tokens] refused after $(( $1 / 1000 )) s: 1m load $LOAD_RAW >= $LOAD_MAX (lane=$LANE, class=$TOKEN_CLASS): nothing was taken, so this exits 6" >&2
    exit 6
}

# The share of the pool funnel-class holders may hold before a funnel ticket stops outranking the build
# class; empty means two thirds of the pool, rounded down, resolved when it is read because the pool
# size can change.
FUNNEL_SHARE_ENV="${CAMEL_TOKEN_FUNNEL_SHARE:-}"
case "$FUNNEL_SHARE_ENV" in
    *[!0-9]*) die "CAMEL_TOKEN_FUNNEL_SHARE is not a number of tokens: '$FUNNEL_SHARE_ENV'" ;;
esac
# FUNNEL_FULL is '' while unknown, 0 or 1 once counted for the decision in hand; callers clear it
# before each ordering decision so a count is never older than the decision it serves.
FUNNEL_FULL=''
FUNNEL_HELD=0
FUNNEL_SHARE=0

# While a funnel-class run is active or queued, the classes other than funnel may hold at most this many
# tokens (cores). What is counted is cores, not runs: a run is a name, and a name says nothing about how
# much machine it is using -- two runs holding four tokens each fill the same machine as one holding
# eight, and a rule counted in runs let two eight-wide runs plus a build in while the seat waited. The
# number is the pool less the seat's reserve, so the machine is never filled to the brim while the seat
# is on its way; 0 turns the rule off (a host with no merge seat). It is defined below, after the reserve
# it is computed from.
NONFUNNEL_HELD=0

# The last FUNNEL_RESERVE tokens of the pool are the merge seat's: a run of another class does not take
# them, so the seat finds a token waiting when it arrives instead of queueing behind a full pool. It is a
# third of the pool (`CAMEL_TOKEN_FUNNEL_RESERVE`, 8 on twenty-four), rounded down and at least one: one
# fixed number is a number for one pool, and on a smaller pool it would clamp into "leave one token and no
# more", which stops the other classes instead of making room for the seat. At least one token is always
# left to the other classes: a reserve that covers the whole pool would stop every lane, which is not a
# reserve but a stop.
reserve_default=$((POOL_SIZE / 3))
[ "$reserve_default" -ge 1 ] || reserve_default=1
FUNNEL_RESERVE="${CAMEL_TOKEN_FUNNEL_RESERVE:-$reserve_default}"
case "$FUNNEL_RESERVE" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_FUNNEL_RESERVE is not a number of tokens: '$FUNNEL_RESERVE'" ;;
esac
# A named value is honoured as named -- zero is how the reserve is turned off, and a caller that says zero
# means it; only the default is kept at one. No value may cover the whole pool.
[ "$FUNNEL_RESERVE" -lt "$POOL_SIZE" ] || FUNNEL_RESERVE=$((POOL_SIZE - 1))
[ "$FUNNEL_RESERVE" -ge 0 ] || FUNNEL_RESERVE=0

# The other classes' ceiling while the seat is active or queued, in tokens (cores): the pool less the
# reserve, and at least one. `CAMEL_TOKEN_NONFUNNEL_CORES` names another number; 0 turns the rule off.
NONFUNNEL_CORES=$((POOL_SIZE - FUNNEL_RESERVE))
[ "$NONFUNNEL_CORES" -ge 1 ] || NONFUNNEL_CORES=1
NONFUNNEL_CORES="${CAMEL_TOKEN_NONFUNNEL_CORES:-$NONFUNNEL_CORES}"
case "$NONFUNNEL_CORES" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_NONFUNNEL_CORES is not a number of cores: '$NONFUNNEL_CORES'" ;;
esac

# How many tokens one build run may hold: a third of the pool by default (`CAMEL_TOKEN_BUILD_MAX`, 8 on
# twenty-four), for the same reason -- the width a build needs is not the width the machine has, and one
# fixed number would cap a big pool's builds at a small pool's share. A build is one lane's work, and one
# build that takes the whole pool leaves the next lane's build queueing behind it for as long as the first
# one takes. Rounded down and at least one; a pool no bigger than the limit is not capped at all.
BUILD_MAX="${CAMEL_TOKEN_BUILD_MAX:-$((POOL_SIZE / 3))}"
case "$BUILD_MAX" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_BUILD_MAX is not a number of tokens: '$BUILD_MAX'" ;;
esac
[ "$BUILD_MAX" -ge 1 ] || BUILD_MAX=1
[ "$BUILD_MAX" -le "$POOL_SIZE" ] || BUILD_MAX="$POOL_SIZE"

# A ticket that has waited this long while the pool still has a free token is not a busy pool: it is a
# pool whose queue and whose seats are not being read by the same script. One line, printed by `show`
# only while both are true -- a full pool has nothing to serve and says nothing.
QUEUE_STALE_S="${CAMEL_TOKEN_QUEUE_STALE_S:-30}"
case "$QUEUE_STALE_S" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_QUEUE_STALE_S is not a number of seconds: '$QUEUE_STALE_S'" ;;
esac
AGE_S="${CAMEL_TOKEN_AGE_S:-300}"
case "$AGE_S" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_AGE_S is not a number of seconds: '$AGE_S'" ;;
esac
[ "$AGE_S" -ge 1 ] || die "CAMEL_TOKEN_AGE_S is $AGE_S; a ticket has to age by at least a second per step"

token_path() { printf '%s/token-%02d.lock' "$TOKEN_DIR" "$1"; }
record_path() { printf '%s/token-%02d.holder' "$TOKEN_DIR" "$1"; }

# Who holds a token, into HOLDER_SID and HOLDER_PPID, for the record written beside the token: the PID alone
# says which process, and the session says which process tree, which is what tells a holder that is still
# working from one that was left behind. Both come from the holder's own /proc entry, so writing a record
# costs no process.
holder_identity() {
    local tail
    HOLDER_SID='-'
    HOLDER_PPID='-'
    { IFS= read -r tail < /proc/$$/stat; } 2> /dev/null || return 0
    tail=${tail##*) }
    set -- $tail
    HOLDER_PPID="${2:--}"
    HOLDER_SID="${4:--}"
}

# Everything on the taking path is a shell builtin on purpose. This runs once per test case -- five
# thousand times in the fast layer -- and on the loaded host one fork costs 5-10 ms and one exec of
# `date`, `stat` or `wc` costs 30-70 ms. A reading that costs more than the thing it measures is not
# worth keeping: measured at 110 ms a take before this, 1-2 ms after.
prepare() {
    [ -d "$TOKEN_DIR/queue" ] || mkdir -p "$TOKEN_DIR/queue" || die "cannot make $TOKEN_DIR"
    [ -d "$TOKEN_DIR/funnel" ] || mkdir -p "$TOKEN_DIR/funnel" || die "cannot make $TOKEN_DIR"
    [ -d "$TOKEN_DIR/reserve" ] || mkdir -p "$TOKEN_DIR/reserve" || die "cannot make $TOKEN_DIR"
    # A pool that was configured at 24 and is now asked for 32 gets the extra files; a pool asked for fewer
    # clears the ones numbered past its size below, so the directory says what the pool is rather than what
    # it once was.
    local j=1 f paths=() have='' name num
    while [ "$j" -le "$POOL_SIZE" ]; do
        printf -v f '%s/token-%02d.lock' "$TOKEN_DIR" "$j"
        [ -e "$f" ] || : > "$f"
        paths[j]="$f"
        j=$((j + 1))
    done
    # A lock file numbered past the size this pool is at is the trace of a run that asked for a bigger
    # pool and one after it that asked for a smaller one: the pool hands out 1..size only, so nobody ever
    # takes it, and counting the files instead of the pool once read thirty files as a pool of thirty when
    # the pool was twenty-four. Cleared here, one line each, and only while nobody holds it -- a file with
    # a live lock on it is that holder's until it closes it.
    for f in "$TOKEN_DIR"/token-*.lock; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        num="${name#token-}"
        num="${num%.lock}"
        case "$num" in ''|*[!0-9]*) continue ;; esac
        [ "$num" -gt "$POOL_SIZE" ] || continue
        exec 18>> "$f" || continue
        if flock -n 18 2> /dev/null; then
            rm -f "$f"
            echo "host-tokens: cleared $name: its number is past this pool's $POOL_SIZE and nobody holds it" >&2
        fi
        exec 18>&-
    done
    # The inodes are the key /proc/locks is read by, and they change only when a token file is
    # replaced. Kept beside the pool, with the size they were taken at, so the freshness check is one
    # builtin `read` and a run of takes costs no process at all.
    [ -r "$TOKEN_DIR/inodes.size" ] && read -r have < "$TOKEN_DIR/inodes.size"
    if [ "$have" != "$POOL_SIZE" ]; then
        printf '%s\n' "$POOL_SIZE" > "$TOKEN_DIR/inodes.size"
        stat -c %i -- "${paths[@]:1}" > "$TOKEN_DIR/inodes" 2>/dev/null || : > "$TOKEN_DIR/inodes"
    fi
}

# Who holds a token file now. `/proc/locks` is the reading: it is the kernel's table of held locks,
# so a process that opened the file and did not lock it is not in it, and a process that released it
# is gone from it. `fuser` cannot tell those two from a holder: it reads an open descriptor as a held
# lock (internal/tools/README.md). It is used only when /proc/locks cannot be read at all, and then
# the reading says so rather than passing itself off.
read_holder_mode() {
    if [ -r /proc/locks ]; then echo /proc/locks; else echo fuser; fi
}

# The reading the last count used: the kernel's table, or -- when the table had no entry for a token
# the lock itself says is held -- the probe. Named rather than passed off as the table.
reading_mode() {
    if [ "${PROBE_USED:-}" = 1 ]; then echo flock-probe; else read_holder_mode; fi
}

# `holders_of INDEX TABLE`: TABLE is one copy of /proc/locks, taken by the caller in one builtin read
# for the whole listing. Reading the file costs as much as the kernel takes to regenerate the table,
# and a `read` loop straight on it regenerates it for every line, so on a host with a few hundred
# locks a walk per token turned a listing of the pool into a minute; `count_held` reads it once
# for the same reason.
holders_of() {
    local file ino locks="$2"
    file=$(token_path "$1")
    if [ -r /proc/locks ]; then
        ino=$(stat -c %i "$file" 2>/dev/null) || return 0
        [ -n "$ino" ] || return 0
        # `N: FLOCK ADVISORY WRITE <pid> <major>:<minor>:<inode> <start> <end>`: the pid is the field
        # before the one that ends in this inode. A blocked waiter is a `->` entry and is skipped.
        local found=''
        while read -r _ type _ _ lpid where _ _; do
            [ "$type" = 'FLOCK' ] || continue
            [ "${where##*:}" = "$ino" ] && found="$found $lpid"
        done <<< "$locks"
        if [ -n "$found" ]; then
            for one in $found; do echo "$one"; done
            return 0
        fi
        # Nobody in the kernel's table: either the file is free, or this kernel does not list this
        # kind of lock. Ask the lock itself; a holder found this way has a PID nobody knows.
        if probe_held "$file"; then echo unknown; fi
    else
        fuser "$file" 2>/dev/null | tr -s ' ' '\n' | grep -E '^[0-9]+$' | sort -u || true
    fi
}

# How many tokens are held right now, into HELD_N: the pool's own count, from /proc/locks, with no
# process. `holders_of` (which forks for its `stat` and its `ps`) is the diagnostic path; this is the
# counting path, and they read the same table.
count_held() {
    local locks=' ' ino held=0
    HELD_N=0
    [ -s "$TOKEN_DIR/inodes" ] || return 0
    # `$(< /proc/locks)` is a builtin read: on a busy host that file holds every flock in the machine
    # -- several hundred lines while plans, compilers and the panel are all holding locks -- and
    # looping it line by line in bash cost more than the take it was counting (a 700 ms difference
    # over four takers). Matching each of our inodes against the whole text is C-speed and needs no
    # process; the match is `:<inode> `, which is the tail of the `major:minor:inode` field.
    locks="$(< /proc/locks)" 2>/dev/null || return 0
    while read -r ino; do
        [ -n "$ino" ] || continue
        case "$locks" in *":$ino "*) held=$((held + 1)) ;; esac
    done < "$TOKEN_DIR/inodes"
    [ "$held" -le "$POOL_SIZE" ] || held="$POOL_SIZE"
    HELD_N=$held
}

# The capacity a ticket may be issued into, into CAP_N: the host's cores less two, less the
# work on the machine the pool did not hand out. The pool's own held tokens are `poolInUse`, so the rest
# of the one-minute load is work from outside the pool, and a token issued into it is a core spent
# competing with that work. Both sides of the reading move -- the load falls as work finishes, the pool's
# in-use count falls with the tickets it gives back -- so it is taken at every issuance and on every pass
# of a waiting taker, never once for a long-lived process.
#
#   available = nproc - 2 - max(0, 1m load - poolInUse)
#
# The floor is a pool that may still issue at all: eight cores is what a run makes progress on, and a
# pool that stops issuing stops the runs whose load it is measuring -- the same reason the load gate
# waits rather than refuses. The ceiling is the smaller of the host's cores less two and the pool's own
# size: the rule may not hand out more than the pool has, and the pool is `nproc - 2` unless a caller
# named a number. Only tickets not yet issued are counted against it.
CAPACITY_FLOOR="${CAMEL_TOKEN_CAPACITY_FLOOR:-8}"
case "$CAPACITY_FLOOR" in
    ''|*[!0-9]*) die "CAMEL_TOKEN_CAPACITY_FLOOR is not a number of cores: '$CAPACITY_FLOOR'" ;;
esac
[ "$CAPACITY_FLOOR" -ge 1 ] || die "CAMEL_TOKEN_CAPACITY_FLOOR is $CAPACITY_FLOOR; a capacity under one core is no pool"
CAP_N=0      # what the pool may issue up to, as of the last reading
CAP_ROOM=0   # what that same reading leaves of the pool: CAP_N less CAP_INUSE, never below zero
CAP_MAX=0    # the ceiling that reading was clamped to
CAP_INUSE=0  # tokens the pool was holding when it was taken
CAP_LOAD=''  # the one-minute load it was taken with
# The verb an issuance is logged under: `take`, `take-up-to`, `hold` or `grow`. The caller says which one
# it is, because the log line's reader is comparing widths asked for with widths given.
ISSUE_VERB='take'

# How many tokens the pool is holding, into INUSE_N: the kernel's table, and every token it names asked
# once. The table names a token by inode number, and an inode number is unique on its device, not on the
# host (`serve_locked_table` says the same about the same table): on a machine carrying several lanes'
# work another file's lock reads as a token's, and a capacity computed from that over-count never issues
# again -- the pool sits at "in use 12 of capacity 8" while eight tokens are free. The probe is what
# decides, and the count is the tokens the probes found held, which is what `show` counts too.
#
# When the table lists no flock at all (WSL2 does not list a flock taken on an inherited descriptor) the
# records beside the tokens are the reading: a record whose pid is alive and whose token's lock cannot be
# taken is a token held; anything else is what a holder that released left behind.
pool_inuse() {
    local f pid n held=0
    # The previous pass's conclusion does not outlive it. `grab` skips every token this set names, so a
    # token that was held when a pass read the table would stay skipped for as long as this process lives
    # -- including after its holder released it -- and the pool would show free tokens it never handed
    # out (`show` says it in one line: "the pool has room it is not giving out"). The table is read again
    # on every pass; a pass that reads it names the tokens held now, and a pass with nothing held leaves
    # the set empty so `grab` probes the token itself.
    LOCKED_SET=' '
    count_held
    if [ "$HELD_N" -gt 0 ] && [ -s "$TOKEN_DIR/inodes" ] && [ -r /proc/locks ]; then
        serve_locked_table
        set_size "$LOCKED_SET"
        # A table that names our tokens, verified: this is the same count `show` prints.
        if [ "$SET_N" -gt 0 ]; then
            INUSE_N=$SET_N
            return 0
        fi
    fi
    for f in "$TOKEN_DIR"/token-*.holder; do
        [ -e "$f" ] || continue
        n="${f##*/token-}"
        n="${n%.holder}"
        pid=''
        { read -r pid _ < "$f"; } 2> /dev/null || true
        case "$pid" in ''|*[!0-9]*) continue ;; esac
        [ -d "/proc/$pid" ] || continue
        if ! ( flock -n 9 ) 9<> "$TOKEN_DIR/token-$n.lock" 2> /dev/null; then
            held=$((held + 1))
        fi
    done
    INUSE_N=$held
}

# Every pass counts only its own reading: a cache that outlives the pass is cleared with it, and the
# tokens this acquisition already holds are counted in one place, not two. Both halves of that sentence
# came from the same defect seen twice -- a `LOCKED_SET` that named freed tokens for `grab` to skip, and
# a room that subtracted this acquisition's own tokens from a count that already includes them -- and
# both showed the same way: a pool with room, a taker with a ticket, and nothing being issued.
pool_capacity() {
    local cores cap excess load_cores
    cores=$(host_cores)
    cap=$((cores - 2))
    [ "$cap" -ge 1 ] || cap=1
    [ "$cap" -le "$POOL_SIZE" ] || cap=$POOL_SIZE
    CAP_MAX=$cap
    pool_inuse
    CAP_INUSE=$INUSE_N
    load_sample
    CAP_LOAD="$LOAD_RAW"
    # The load is a number of cores in hundredths: the whole cores it names are the ones the machine is
    # already busy with. The pool's own tokens are part of that count, so what is left over is the work
    # the pool is not accounting for.
    load_cores=$((LOAD_NOW / 100))
    excess=$((load_cores - CAP_INUSE))
    [ "$excess" -gt 0 ] || excess=0
    cap=$((cap - excess))
    [ "$cap" -ge "$CAPACITY_FLOOR" ] || cap=$CAPACITY_FLOOR
    [ "$cap" -le "$CAP_MAX" ] || cap=$CAP_MAX
    CAP_N=$cap
    # What this same reading leaves: the capacity less what the pool already holds, subtracted once. The
    # line `show` prints, the wait a taker is held in and the issuance log all read these two numbers, so
    # "capacity 8, pool holds 6" and "a width of 2 went out" cannot be true at the same time: a taker of
    # width 8 waits for a room of 8 rather than being issued the part that is left.
    CAP_ROOM=$((CAP_N - CAP_INUSE))
    [ "$CAP_ROOM" -ge 0 ] || CAP_ROOM=0
}

# The ticket log: one line per issuance, carrying the capacity that issuance was measured against. A
# reading that lives only in the issuing process cannot be compared with yesterday's, and the question
# this answers is always "how many cores were free when that token went out". Appended, never parsed
# back: it is evidence, not state.
issue_log() { # <verb> <want> <granted>
    local stamp
    stamp=$(date -u +%Y-%m-%dT%H:%M:%SZ)
    printf '%s %s want=%s granted=%s capacity=%s max=%s load1=%s inuse=%s lane=%s class=%s pid=%s\n' \
        "$stamp" "${1:-take}" "${2:-0}" "${3:-0}" "$CAP_N" "$CAP_MAX" "${CAP_LOAD:-?}" "$CAP_INUSE" \
        "$LANE" "$TOKEN_CLASS" "$$" >> "$TOKEN_DIR/issue.log" 2> /dev/null || true
}

# Whether the capacity cannot carry this many tokens now: a taker that needs more than the room the same
# reading leaves takes nothing and keeps its place. This is the one judgement, made from the two numbers
# `show` prints beside it (the capacity and what the pool holds), so a ticket is never issued a part of
# its width: seven cores of work on a machine that can carry eight is a run asking for eight and being
# given two, and the second number is what a reader of the log then has to explain.
#
# Only when the capacity is the *smaller* limit. A pool whose own size is thirty and whose capacity is
# thirty is not at its capacity when it has handed out thirty tokens -- that is a full pool, and a full
# pool is the queue's business; deferring there would turn ordinary queueing into a wait on a number that
# is doing no work.
capacity_short() { # <want>
    [ "$CAP_N" -gt 0 ] || return 1
    [ "$CAP_N" -lt "$POOL_SIZE" ] || return 1
    [ "$CAP_ROOM" -lt "${1:-1}" ]
}

# What a taker says while the capacity holds it back: the two numbers the capacity is made of, so a reader
# can check the arithmetic instead of trusting the wait.
capacity_note() {
    echo "[tokens] capacity $CAP_N of $CAP_MAX cores (1m load $CAP_LOAD, pool holds $CAP_INUSE): nothing issued until that frees (lane=$LANE, class=$TOKEN_CLASS)" >&2
}

# Raise the high-water mark without a lock: the mark is the largest N for which a marker file exists,
# so two takers writing at once cannot make it go down, and there is no read-modify-write to protect.
# A file per level, `peak-12`, because `: > file` is a redirection and not a process.
record_peak() {
    count_held
    [ "$HELD_N" -ge 1 ] || return 0
    : > "$TOKEN_DIR/peak-$HELD_N"
}

peak_of() {
    local f n
    PEAK_N=0
    for f in "$TOKEN_DIR"/peak-*; do
        [ -e "$f" ] || continue
        n="${f##*-}"
        case "$n" in ''|*[!0-9]*) continue ;; esac
        [ "$n" -gt "$PEAK_N" ] && PEAK_N=$n
    done
}

# The waiting is a reading the caller asked for: a runner that takes a token per case wants to know
# how long each case queued, and asking the kernel's clock here is the only place that knows.
report_take() {
    [ -n "${CAMEL_TOKEN_REPORT:-}" ] || return 0
    printf '%s %s %s\n' "$$" "${1:-0}" "${2:-0}" >> "$CAMEL_TOKEN_REPORT" 2>/dev/null || true
}

# --- the wait queue -------------------------------------------------------------------------------
#
# "$TOKEN_DIR/queue/" holds
#   t-NNNNNNNNNN   one ticket per waiter: `<class> <width> <registered ms> <pid> <lane>`, with the
#                  waiter holding an exclusive `flock` on the file for as long as it waits
#   seq, seq.lock  the counter the ticket numbers come from, and the lock that serialises it
#   .new-PID       a ticket that is being registered and has no number yet; nobody reads it
#
# A ticket nobody holds a lock on is dead: its owner exited or was killed, and the kernel released
# the lock with it. Whoever meets such a ticket removes it, so a dead waiter never blocks the queue.

# Count the tokens held by funnel-class holders into FUNNEL_HELD, the share into FUNNEL_SHARE and
# whether the share is reached into FUNNEL_FULL. A token counts when the kernel says it is locked and
# the class in its holder record is funnel; an unlocked token's record is stale and is not read. The
# record of a token taken a moment ago may not be written yet, so a token just handed from one holder
# to another can be counted under the previous holder's class for that moment.
count_funnel_held() {
    local locks='' ino j=0 cls n=0 rest
    # Half the pool, not two thirds: a merge reading of 38 to 54 plans runs well on twelve tokens in
    # parallel, and the other twelve are what the `build` class needs to keep the machine busy while the
    # seat runs. A pool of one would round to zero and take the priority away before a seat holds
    # anything, so the default is never below one token.
    local share_default=$((POOL_SIZE / 2))
    [ "$share_default" -ge 1 ] || share_default=1
    FUNNEL_SHARE="${FUNNEL_SHARE_ENV:-$share_default}"
    FUNNEL_HELD=0
    if [ -s "$TOKEN_DIR/inodes" ] && locks="$(< /proc/locks)" 2>/dev/null; then
        while read -r ino; do
            j=$((j + 1))
            [ "$j" -le "$POOL_SIZE" ] || break
            [ -n "$ino" ] || continue
            case "$locks" in *":$ino "*) ;; *) continue ;; esac
            cls=''
            { read -r _ _ _ _ cls rest < "$(record_path "$j")"; } 2> /dev/null || true
            [ "$cls" = funnel ] && n=$((n + 1))
        done < "$TOKEN_DIR/inodes"
    fi
    FUNNEL_HELD=$n
    if [ "$n" -ge "$FUNNEL_SHARE" ]; then FUNNEL_FULL=1; else FUNNEL_FULL=0; fi
}

# Is a funnel-class run running right now: 0 yes, 1 no. A funnel run holds a marker file under
# "$TOKEN_DIR/funnel" and keeps an exclusive lock on it for its whole life, so the marker is the run
# itself and not a note about it: a process that was killed stops counting the moment the kernel gives
# the lock back, and no cleanup pass is needed. A marker whose lock nobody holds is dead and is removed
# by whoever meets it -- the same rule the queue's tickets follow. With no funnel run at all the whole
# check is one glob of an empty directory, which is what a per-case take pays for this on the fast path.
funnel_run_active() {
    local f
    for f in "$TOKEN_DIR/funnel"/*; do
        [ -e "$f" ] || continue
        if { exec 17< "$f"; } 2>/dev/null && flock -n -s 17 2>/dev/null; then
            exec 17<&- 2>/dev/null || true
            rm -f "$f" 2>/dev/null || true
            continue
        fi
        exec 17<&- 2>/dev/null || true
        return 0
    done
    return 1
}

# Is a funnel-class run queued for its token: 0 yes, 1 no. A ticket counts once its owner is alive; a
# ticket nobody holds is not a run on its way and does not make the others wait for one.
funnel_run_queued() {
    local f cls
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        cls=''
        { read -r cls _ < "$f"; } 2> /dev/null || true
        [ "$cls" = funnel ] || continue
        ticket_alive "${f##*/}" && return 0
    done
    return 1
}

# How many tokens (cores) the other classes are holding now, into NONFUNNEL_HELD. A token is one core:
# the record beside each locked token names its class, and every locked token whose record is not the
# funnel class is one core of the machine used by a run the seat is not. Only the funnel gate asks this,
# and only while a funnel run is active or queued, so the scan is not on the idle fast path.
count_nonfunnel_cores() {
    local locks='' ino j=0 cls n=0
    NONFUNNEL_HELD=0
    [ -s "$TOKEN_DIR/inodes" ] || return 0
    locks="$(< /proc/locks)" 2> /dev/null || return 0
    while read -r ino; do
        j=$((j + 1))
        [ "$j" -le "$POOL_SIZE" ] || break
        [ -n "$ino" ] || continue
        case "$locks" in *":$ino "*) ;; *) continue ;; esac
        cls=''
        { read -r _ _ _ _ cls _ < "$(record_path "$j")"; } 2> /dev/null || true
        [ "$cls" = funnel ] && continue
        n=$((n + 1))
    done < "$TOKEN_DIR/inodes"
    NONFUNNEL_HELD=$n
}

# Whether this taker has to give way to a funnel run: 0 when it does, 1 when it may go on. A taker of
# the funnel class never gives way -- it is the run the others give way to -- and the rule is off at
# NONFUNNEL_CORES=0 or on a pool where nothing can be counted. The comparison is in cores held, not in
# runs present: the limit it is compared against is a number of cores too (see NONFUNNEL_CORES).
yield_to_funnel() {
    [ "$NONFUNNEL_CORES" -gt 0 ] || return 1
    [ "$CLASS_RANK" -ne 0 ] || return 1
    if ! funnel_run_active && ! funnel_run_queued; then return 1; fi
    count_nonfunnel_cores
    [ "$NONFUNNEL_HELD" -ge "$NONFUNNEL_CORES" ] || return 1
    return 0
}

# What a taker says while it gives way. One line, once per taker: a run that sits in the queue for the
# merge seat must not read like a run that hung.
#
# The line goes to `CAMEL_TOKEN_NOTE_FILE` when a caller names one, and to stderr otherwise. A run's
# stderr is whatever its starter happened to give it -- the self-test's own check of this line found
# the stream at /dev/null -- so a reader that has to see the note names the file it wants it in, and
# the stream keeps the line for a person watching a run by hand.
yield_note() {
    local line="[tokens] giving way to the merge seat: $NONFUNNEL_HELD token(s) of other classes are held and a funnel-class run is active or queued, so at most $NONFUNNEL_CORES of them are held at a time (lane=$LANE, class=$TOKEN_CLASS, re-reading every ${RECHECK_S}s)"
    if [ -n "${CAMEL_TOKEN_NOTE_FILE:-}" ]; then
        printf '%s\n' "$line" >> "$CAMEL_TOKEN_NOTE_FILE" 2>/dev/null || printf '%s\n' "$line" >&2
    else
        printf '%s\n' "$line" >&2
    fi
}

# Order key of a ticket: its effective class, then its sequence number. The class has moved one step
# toward `build` for every CAMEL_TOKEN_AGE_S seconds the ticket has waited, and no further: only a
# ticket declared `funnel` sorts as funnel, and it does so only while funnel holders are below their
# share. Reads NOW_MS, so the caller refreshes it (`now_ms`) once per decision. Sets TK_KEY, TK_RANK, TK_EFF, TK_WANT, TK_PID, TK_LANE
# and TK_T0. The sequence number is below 10^13, so the key sorts by class first.
read_ticket() {
    local name="$1" cls='' want='' t0='' pid='' lane='' r w eff
    { read -r cls want t0 pid lane < "$TOKEN_DIR/queue/$name"; } 2> /dev/null || true
    case "$cls" in funnel) r=0 ;; build) r=1 ;; batch) r=3 ;; *) r=2 ;; esac
    case "$want" in ''|*[!0-9]*) want=1 ;; esac
    case "$t0" in ''|*[!0-9]*) t0=$NOW_MS ;; esac
    w=$((NOW_MS - t0))
    [ "$w" -ge 0 ] || w=0
    if [ "$r" -eq 0 ]; then
        [ -n "$FUNNEL_FULL" ] || count_funnel_held
        eff=$FUNNEL_FULL
    else
        eff=$((r - w / (AGE_S * 1000)))
        [ "$eff" -ge 1 ] || eff=1
    fi
    TK_RANK=$r; TK_EFF=$eff; TK_WANT=$want; TK_T0=$t0; TK_PID=$pid; TK_LANE=$lane
    TK_KEY=$((eff * 10000000000000 + 10#${name#t-}))
}

# Is anybody holding this ticket's lock? A shared test lock: the owner holds the ticket exclusively,
# and another reader looking at the same file does not make it look held.
ticket_alive() {
    local f="$TOKEN_DIR/queue/$1"
    [ -e "$f" ] || return 1
    { exec 7< "$f"; } 2> /dev/null || return 1
    if flock -n -s 7; then
        exec 7<&-
        return 1
    fi
    exec 7<&-
    return 0
}
# find_pred KEY SELF: the live ticket that sorts directly before KEY, into PRED (return 0), or none
# (return 1), which means the caller is the head of the queue. SELF is the caller's own ticket, which
# is never its own predecessor. Dead tickets met on the way are removed. Reads only the ticket files
# and tests liveness from the nearest ticket outwards, so a long queue costs one `flock` to answer.
find_pred() {
    local key="$1" self="$2" f name bi i
    local -a names=() keys=()
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        [ "$name" = "$self" ] && continue
        read_ticket "$name"
        [ "$TK_KEY" -lt "$key" ] || continue
        names+=("$name"); keys+=("$TK_KEY")
    done
    PRED=''
    while [ "${#names[@]}" -gt 0 ]; do
        bi=''
        for i in "${!names[@]}"; do
            if [ -z "$bi" ] || [ "${keys[i]}" -gt "${keys[bi]}" ]; then bi=$i; fi
        done
        if ticket_alive "${names[bi]}"; then
            PRED="${names[bi]}"
            return 0
        fi
        rm -f "$TOKEN_DIR/queue/${names[bi]}"
        unset 'names[bi]' 'keys[bi]'
    done
    return 1
}

# Put a ticket in the queue and hold its lock (fd 8) until `drop_ticket`. The ticket is created and
# locked under a temporary name and given its number inside the counter's lock, so a ticket is never
# visible before it is locked and never visible out of order. Sets MY_TICKET.
register_ticket() {
    local q="$TOKEN_DIR/queue" tmp f
    tmp="$q/.new-$BASHPID"
    # A registration that was killed half way leaves a temporary ticket nobody holds.
    for f in "$q"/.new-*; do
        [ -e "$f" ] && [ "$f" != "$tmp" ] || continue
        { exec 7< "$f"; } 2> /dev/null || continue
        if flock -n -s 7; then rm -f "$f"; fi
        exec 7<&-
    done
    MY_TICKET=''
    while [ -z "$MY_TICKET" ]; do
        now_ms
        exec 8> "$tmp"
        flock -n 8
        printf '%s %s %s %s %s\n' "$TOKEN_CLASS" "$1" "$NOW_MS" "$BASHPID" "$LANE" >&8
        MY_TICKET=$(
            exec 9> "$q/seq.lock"
            flock 9
            n=0
            { read -r n < "$q/seq"; } 2> /dev/null || true
            # The pattern opens with `(`: bash before 5.2 finds the end of `$( ... )` by counting
            # parentheses, and a bare `pattern)` here would close the substitution early.
            case "$n" in (''|*[!0-9]*) n=0 ;; esac
            n=$((n + 1))
            printf -v name 't-%010d' "$n"
            if mv "$tmp" "$q/$name" 2> /dev/null; then
                printf '%s\n' "$n" > "$q/seq"
                printf '%s' "$name"
            fi
        )
    done
}

# Leave the queue: the lock goes with the descriptor and the file with `rm`.
drop_ticket() {
    [ -z "${MY_TICKET:-}" ] || rm -f "$TOKEN_DIR/queue/$MY_TICKET"
    exec 8>&-
    MY_TICKET=''
}

# Block until a ticket's owner lets go of it, but at most a second: an aged ticket changes the order
# without anybody leaving, so a waiter looks again at least that often. The one-second wait is a
# `flock` child with the ticket's lock as its only inherited one, so a waiter that is killed does not
# keep its own ticket alive through it.
wait_on() {
    { exec 7< "$TOKEN_DIR/queue/$1"; } 2> /dev/null || return 0
    flock -s -w 1 7 8>&- || true
    exec 7<&-
}

# The tickets in queue order, one line each, for `show`. Dead tickets are removed rather than listed.
queue_list() {
    local f name bi i n=0
    local -a names=() keys=()
    now_ms
    FUNNEL_FULL=''
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        read_ticket "$name"
        names+=("$name"); keys+=("$TK_KEY")
    done
    while [ "${#names[@]}" -gt 0 ]; do
        bi=''
        for i in "${!names[@]}"; do
            if [ -z "$bi" ] || [ "${keys[i]}" -lt "${keys[bi]}" ]; then bi=$i; fi
        done
        name="${names[bi]}"
        if ticket_alive "$name"; then
            read_ticket "$name"
            n=$((n + 1))
            echo "  ticket $name class=${CLASS_NAMES[TK_RANK]} effective=${CLASS_NAMES[TK_EFF]} waited=$(((NOW_MS - TK_T0) / 1000))s want=$TK_WANT pid=$TK_PID lane=$TK_LANE"
        else
            rm -f "$TOKEN_DIR/queue/$name"
        fi
        unset 'names[bi]' 'keys[bi]'
    done
    [ "$n" -gt 0 ] || echo '  (empty)'
}

# The longest a live ticket has waited, in seconds, for the alarm in `show`.
queue_longest_wait() {
    local f name longest=0 w
    now_ms
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        ticket_alive "$name" || continue
        read_ticket "$name"
        w=$(((NOW_MS - TK_T0) / 1000))
        [ "$w" -gt "$longest" ] && longest=$w
    done
    echo "$longest"
}


show() {
    prepare
    free=0
    free_open=0
    held=0
    PROBE_USED=''
    # A kernel whose /proc/locks lists no flock at all cannot be the reading the count below uses: it would
    # call every held token free (WSL2 does not list a flock taken on an inherited descriptor). When the
    # holder records say something is held and the table says nothing, the count comes from the probe and
    # the pool line says `reading=flock-probe` rather than passing the table off as having answered.
    if [ -r /proc/locks ] && ! grep -q ' FLOCK ' /proc/locks 2>/dev/null; then
        for one in "$TOKEN_DIR"/token-*.holder; do
            [ -e "$one" ] || continue
            PROBE_USED=1
            break
        done
    fi
    # Which machine this is, before the pool: the build host has 32 cores and the workstation's WSL 28,
    # and a pool of 30 means different things on the two. Read here so a pasted `show` carries it.
    echo "host=$(hostname 2>/dev/null || echo unknown) nproc=$(nproc 2>/dev/null || echo unknown)"
    # The serve this host is running, read from the lock: the pool line carries its version, so the
    # line changes when `install` replaces it, and the line below names the PID and when it started.
    # `none` on both when there is no lock -- which is also the reading that says the singleton is not
    # in place on this host (a host that never ran the installed copy shows `serve=none` here).
    local serve_version= serve_pid= serve_started= serve_cwd=
    if [ -f "$SERVE_LOCK/version" ]; then
        serve_version=$(tr -d '\n' <"$SERVE_LOCK/version" 2>/dev/null) || serve_version=''
        serve_pid=$(tr -d '\n' <"$SERVE_LOCK/pid" 2>/dev/null) || serve_pid=''
        serve_started=$(tr -d '\n' <"$SERVE_LOCK/started" 2>/dev/null) || serve_started=''
        serve_cwd=$(tr -d '\n' <"$SERVE_LOCK/cwd" 2>/dev/null) || serve_cwd=''
    fi
    if [ -n "$serve_pid" ] && [ -n "$serve_version" ]; then
        # A lock whose PID is gone is not a serve: say so rather than print a version for nothing.
        if [ -d "/proc/$serve_pid" ]; then
            echo "pool: $TOKEN_DIR size=$POOL_SIZE lane=$LANE serve=$serve_version reading=$(reading_mode)"
            echo "serve: pid $serve_pid version $serve_version started ${serve_started:-?} cwd ${serve_cwd:-?} (record $SERVE_LOCK)"
        else
            echo "pool: $TOKEN_DIR size=$POOL_SIZE lane=$LANE serve=none reading=$(reading_mode)"
            echo "serve: none running; the record at $SERVE_LOCK names pid $serve_pid version $serve_version, which is gone (a record the next broker overwrites)"
        fi
    else
        echo "pool: $TOKEN_DIR size=$POOL_SIZE lane=$LANE serve=none reading=$(reading_mode)"
        echo "serve: none (no record at $SERVE_LOCK; a broker that starts here writes one)"
    fi
    count_funnel_held
    echo "funnel holders: $FUNNEL_HELD of share $FUNNEL_SHARE (a funnel ticket orders as build at or above the share)"
    # The capacity a ticket would be issued into right now, with the two numbers it is made of:
    # a reader who sees `capacity 8 of 30` and `1m load 44.2` can check the subtraction instead of asking
    # the pool what it thought the machine looked like.
    pool_capacity
    echo "capacity: $CAP_N of $CAP_MAX cores (1m load $CAP_LOAD, pool holds $CAP_INUSE, floor $CAPACITY_FLOOR)"
    local table=''
    [ -r /proc/locks ] && table="$(< /proc/locks)" 2>/dev/null
    i=1
    while [ "$i" -le "$POOL_SIZE" ]; do
        pids=$(holders_of "$i" "$table")
        if [ -z "$pids" ]; then
            free=$((free + 1))
            # A free token past the reserve is not room a lane is being kept from: it is the seat's, and a
            # ticket of another class is right to wait for one inside the limit instead.
            [ "$i" -le "$((POOL_SIZE - FUNNEL_RESERVE))" ] && free_open=$((free_open + 1))
        else
            held=$((held + 1))
            rec=''
            printf -v rp '%s/token-%02d.holder' "$TOKEN_DIR" "$i"
            [ -r "$rp" ] && read -r rec < "$rp"
            # Who holds it, in which session, since when, and whether the sweep before the next take will
            # take it back: a record with only a PID cannot separate a holder that is still working from
            # one that was left behind, and that difference is what the pool acts on now. A record written
            # before the record carried these two fields has five, so the row says `?` for the session and
            # the parent -- and `record: none` where an older pool left a token with no record at all. Both
            # are that history, not a field this reader dropped; a take of this version writes all seven.
            rsid='-'; rppid='-'; rcls=''; rstamp=''
            if [ -n "$rec" ]; then
                { read -r _rpid _rlane _rwho rstamp rcls rsid rppid <<< "$rec"; } 2> /dev/null || true
            fi
            for p in $pids; do
                etime=$(ps -o etime= -p "$p" 2> /dev/null | tr -d ' ')
                # A holder found only by the lock probe has no PID to show; the row says so, and the
                # pool line's `reading=` names the probe rather than the table that had nothing to say.
                [ "$p" = unknown ] && PROBE_USED=1
                verdict=''
                if [ "$rppid" = 1 ]; then
                    esec=$(ps -o etimes= -p "$p" 2> /dev/null | tr -d ' ')
                    cap=$(reclaim_cap "$rcls")
                    case "${esec:-}" in
                        ''|*[!0-9]*) ;;
                        *) [ "$esec" -gt "$cap" ] && verdict=" reclaimable (adopted by init past ${cap} s)" ;;
                    esac
                fi
                echo "  token $(printf '%02d' "$i") held by pid $p (${etime:-?}) session ${rsid:-?} ppid ${rppid:-?}${verdict} record: ${rec:-none}"
            done
        fi
        i=$((i + 1))
    done
    reserve_report
    echo "queue: (served in this order)"
    queue_list
    # A pool with room and a ticket that has waited `QUEUE_STALE_S` seconds is the shape that broke the
    # host's one pool: the queue is written by one version of this script and read by another, so a free
    # seat is never offered to the ticket that is waiting for it. Said here, on `show`, because that is
    # the line the run's reporter already prints; and only while it is true, so a full pool is silent.
    if [ "$free_open" -gt 0 ]; then
        waited=$(queue_longest_wait)
        if [ "${waited:-0}" -ge "$QUEUE_STALE_S" ]; then
            echo "host-tokens: ALARM $free_open token(s) open of $POOL_SIZE ($free free, $FUNNEL_RESERVE kept for the seat) and a ticket waiting ${waited} s: the pool has room it is not giving out"
        fi
    fi
    peak_of
    echo "free=$free held=$held peak=$PEAK_N"
}

# Lock free tokens, lowest index first, until ACQ_N reaches the count asked for. HELD_SET (` 3 7 `)
# lists the tokens this process holds, so a later pass starts from what the earlier one kept.
#
# One pass is over the whole pool without blocking: waiting on the first token while the second
# is free would make a pool of twenty-four run exactly one thing at a time.
grab() { # <want> [all|upto]
    local n fd f limit want="$1" mode="${2:-all}" cap_ceiling
    # The capacity, read from the one subtraction `pool_capacity` made: `upto` takes what it leaves (that
    # is what the verb means), `all` takes the whole width or nothing -- a taker whose width the capacity
    # cannot carry is never handed the part that is left, because a run of two on a machine that can carry
    # eight is narrower than the run that asked for eight and reads as if the pool had decided its width.
    # The caller of `all` decides that before it comes here (`capacity_short`); this is the room `upto`
    # may use.
    if [ "$CAP_N" -gt 0 ] && [ "$mode" = upto ]; then
        cap_ceiling=$((ACQ_N + CAP_ROOM))
        [ "$want" -le "$cap_ceiling" ] || want="$cap_ceiling"
    fi
    # A run of another class stops short of the tokens reserved for the merge seat: the seat takes any
    # token, the other classes only the ones before the reserve.
    limit=$POOL_SIZE
    [ "$CLASS_RANK" -eq 0 ] || limit=$((POOL_SIZE - FUNNEL_RESERVE))
    n=1
    while [ "$n" -le "$limit" ] && [ "$ACQ_N" -lt "$want" ]; do
        case "$HELD_SET" in *" $n "*) n=$((n + 1)); continue ;; esac
        # A token `serve` has handed to a running case stays locked on its descriptor: opening that
        # descriptor again here would drop the lock and hand the token out twice.
        case "${BUSY_SET:- }" in *" $n "*) n=$((n + 1)); continue ;; esac
        # A token the kernel's table says another process holds is not probed: a probe is a `flock`
        # process. (`serve_locked_table` sets it; it is empty everywhere else.)
        case "${LOCKED_SET:- }" in *" $n "*) n=$((n + 1)); continue ;; esac
        # fds 20+ are this script's token hold, by token index. They are inherited by the worker,
        # so a token lives exactly as long as the process tree that took it. A fixed descriptor
        # number on purpose: bash's `{fd}` form can carry close-on-exec, and a token that vanishes
        # when the worker is exec'd is a token the worker never had.
        fd=$((20 + n))
        printf -v f '%s/token-%02d.lock' "$TOKEN_DIR" "$n"
        eval "exec $fd>\"$f\""
        if flock -n "$fd"; then
            ACQ_N=$((ACQ_N + 1))
            HELD_SET="$HELD_SET$n "
        else
            eval "exec $fd>&-"
        fi
        n=$((n + 1))
    done
}

# Give back every token this process holds. A reservation is given back with them: the tokens a ticket
# kept for a width it never got are the pool's again the moment the wait ends, whether it ended by being
# served, by timing out, or by the process dying and the kernel closing its descriptors.
release_held() {
    local n
    for n in $HELD_SET; do eval "exec $((20 + n))>&-"; done
    HELD_SET=' '
    ACQ_N=0
    reserve_clear
}

# The width the capacity can carry at all, not just now: a request wider than this is answered against the
# capacity (it waits, and is refused when the wait runs out) and never takes a place at the head holding
# tokens, because no token anybody gives back makes room for a width the machine cannot carry. `CAP_N` is
# zero when the capacity is not gating at all, and then the pool's own size is the width that can be had.
cap_carryable() { # <want>
    local cap="$CAP_N" limit="$POOL_SIZE"
    # The width a class can be handed at all: the tokens kept for the merge seat are not this class's to
    # have, so a request wider than what is left of the pool is answered, not kept -- a ticket that kept
    # tokens for a width the class limit never grants would hold the queue still for nothing.
    [ "$CLASS_RANK" -eq 0 ] || limit=$((POOL_SIZE - FUNNEL_RESERVE))
    [ "$limit" -ge 1 ] || limit=1
    [ "$cap" -gt 0 ] || cap=$limit
    [ "$cap" -le "$limit" ] || cap=$limit
    [ "${1:-1}" -le "$cap" ]
}

# A width that is not free yet but is on its way. The ticket at the head of the queue keeps the tokens that
# come back until it has its whole width, and then the width is issued in one go: a width is issued whole
# or not at all, so what the pool hands back between two passes belongs to the ticket at the head before it
# belongs to anybody behind it. The tokens it keeps are locked and running nowhere -- they are not the
# run's yet -- and a reader that saw them counted as held with nothing running would read the pool as
# stuck. The marker file under reserve/ is that reading: which ticket, how wide, how many it keeps now and
# since when. Nothing about the run is here: the run starts when the width is issued.
reserve_path() { printf '%s/reserve/%s' "$TOKEN_DIR" "$1"; }

reserve_note() { # <want> <have> <since_s>
    [ -n "${MY_TICKET:-}" ] || return 0
    [ -d "$TOKEN_DIR/reserve" ] || mkdir -p "$TOKEN_DIR/reserve" 2> /dev/null
    if [ "${2:-0}" -gt 0 ]; then
        printf 'want %s\nhave %s\nsince %s\npid %s\nclass %s\nlane %s\n' \
            "$1" "$2" "${3:-0}" "$$" "${TOKEN_CLASS:-?}" "${LANE:-?}" > "$(reserve_path "$MY_TICKET")" 2> /dev/null
    else
        rm -f "$(reserve_path "$MY_TICKET")" 2> /dev/null
    fi
    return 0
}

reserve_clear() {
    [ -n "${MY_TICKET:-}" ] && rm -f "$(reserve_path "$MY_TICKET")" 2> /dev/null
    return 0
}

# What the pool is keeping for the head of the queue, for `show`: the line that explains a pool with room
# taken and work waiting. A marker whose process is gone is removed here -- a killed taker cannot write,
# and a marker that outlived its process would read as a reservation nobody is waiting on.
reserve_report() {
    local f want have since pid cls lane now secs days
    now=$(date +%s)
    for f in "$TOKEN_DIR"/reserve/*; do
        [ -e "$f" ] || continue
        want=$(sed -n 's/^want //p' "$f" 2> /dev/null | head -1)
        have=$(sed -n 's/^have //p' "$f" 2> /dev/null | head -1)
        since=$(sed -n 's/^since //p' "$f" 2> /dev/null | head -1)
        pid=$(sed -n 's/^pid //p' "$f" 2> /dev/null | head -1)
        cls=$(sed -n 's/^class //p' "$f" 2> /dev/null | head -1)
        lane=$(sed -n 's/^lane //p' "$f" 2> /dev/null | head -1)
        case "${pid:-}" in
            ''|*[!0-9]*) ;;
            *) if ! kill -0 "$pid" 2> /dev/null; then rm -f "$f" 2> /dev/null; continue; fi ;;
        esac
        case "${have:-}" in ''|*[!0-9]*) continue ;; esac
        [ "$have" -gt 0 ] || continue
        secs=0
        case "${since:-}" in
            ''|*[!0-9]*) ;;
            *) [ "$now" -ge "$since" ] && secs=$((now - since)) ;;
        esac
        echo "reserve: $have of ${want:-?} token(s) kept for the head (ticket ${f##*/}, class ${cls:-?}, lane ${lane:-?}, held ${secs}s, not yet issued, pid ${pid:-?})"
    done
    return 0
}

# The one routine that takes tokens: `take`, `run` and `take-up-to` all come through here, so the
# flock, the holder record and the report are written in one place.
#
#   acquire WANT all    exactly WANT tokens, or keep waiting
#   acquire WANT upto   as many as are free now, at least one, at most WANT
#
# Sets ACQ_N (how many are held) and ACQ_MS (how long it took).
#
# A taker with nobody waiting ahead of it that finds what it wants free takes it at once and never
# touches the queue. Otherwise it registers a ticket and waits its turn (see the queue above): only
# the head takes, and in `all` mode the head keeps what it has taken until it has its width. A ticket
# that is not the head holds no token. Two callers that each want more than half of the pool, each
# holding part of it and waiting for the rest, would wait on each other until the wait runs out; here
# the one that is not the head gives its part back, so the head always completes. A caller that can use
# less than it asked for says so with `upto` and never waits for a full width.
# A ticket whose owner is gone is not a wait: nobody will ever serve it, and it sits at the head of the
# queue in place of a process that has already returned. It is what a killed run leaves behind, and it is
# why a pool can show a lane in line that has no process left. `take` sweeps before it queues, `serve`
# sweeps when it starts and when it goes, and the sweep is cheap: one stat per ticket.
reap_gone() {
    local f name pid n=0 m=0
    [ -r /proc/self/stat ] || return 0
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        pid=''
        { read -r _ _ _ pid _ < "$f"; } 2> /dev/null || true
        case "$pid" in
            ''|*[!0-9]*)
                # A ticket with no PID in it can never be served: it is corrupt, not held.
                echo "host-tokens: reaped ticket $name (no holder pid in the ticket)" >&2
                rm -f "$f"; n=$((n + 1)); continue ;;
        esac
        [ -d "/proc/$pid" ] && continue
        # Named with its holder's PID: the log says which run left it, which is what a post-mortem reads.
        echo "host-tokens: reaped ticket $name (holder pid $pid is gone)" >&2
        rm -f "$f"; n=$((n + 1))
    done
    for f in "$TOKEN_DIR"/token-*.holder; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        pid=''
        { read -r pid _ < "$f"; } 2> /dev/null || true
        case "$pid" in
            ''|*[!0-9]*)
                echo "host-tokens: cleared $name (no holder pid in the record)" >&2
                rm -f "$f"; m=$((m + 1)); continue ;;
        esac
        [ -d "/proc/$pid" ] || {
            echo "host-tokens: cleared $name (holder pid $pid is gone; the kernel released the token)" >&2
            rm -f "$f"; m=$((m + 1))
        }
    done
    if [ "$n" -gt 0 ] && [ "${CAMEL_TOKEN_QUIET:-0}" != 1 ]; then
        echo "host-tokens: reaped $n ticket(s) and cleared $m record(s) whose holder is gone"
    fi
}

# How long a holder may have been adopted by init before its token is taken back. A worker exec-ed past its
# wrapper is normal and still the run, so the cap is what a run may last, not what a wrapper may: a take is
# seconds, a build of the whole tree tens of minutes, a reading of a whole layer an hour. Past these the
# holder has no reader left and its token is dead weight -- `show` counts it held, another lane waits behind
# it, and no exit of its own will give it back. Two caps because the classes run for different lengths: the
# funnel class is what builds and reads a whole layer, everything else is a run of cases.
reclaim_cap() {
    case "${1:-}" in
        funnel) printf '%s' "${CAMEL_TOKEN_RECLAIM_FUNNEL_S:-21600}" ;;
        *) printf '%s' "${CAMEL_TOKEN_RECLAIM_S:-10800}" ;;
    esac
}

# One process's identity from its own /proc entry: `pid (comm) state ppid pgrp session ... starttime`, where
# the comm field may hold spaces and parentheses, so the fields are counted from the last `)`. Fills
# PID_PPID, PID_SID and PID_START_TICKS; non-zero when the process is gone.
proc_identity() {
    local tail
    PID_PPID=''
    PID_SID=''
    PID_START_TICKS=''
    { IFS= read -r tail < "/proc/$1/stat"; } 2> /dev/null || return 1
    tail=${tail##*) }
    set -- $tail
    PID_PPID="${2:-}"
    PID_SID="${4:-}"
    PID_START_TICKS="${20:-}"
    [ -n "$PID_START_TICKS" ]
}

# Take back the tokens of holders that were adopted by init and have outlived the cap for their class. It
# runs before the pool is asked for a free token, not on a timer: a pool whose records say full while it has
# tokens to give is what makes the next lane wait, and that wait is the whole cost this removes.
#
# The lock is the truth and the record beside it is explanation, so a token counts as reclaimed only when
# its lock opens afterwards. The signal names the holder's *session*, not only its PID: the token's
# descriptor is inherited by everything the holder starts, so the command it runs holds the same lock, and
# ending the wrapper alone would leave the token held by a child nobody is watching. The session is one
# number per process tree, which is why the record carries it; this process's own session is never signalled.
# One `TERM`, waited for; a tree that ignores it is named and left for a person, because a process the pool
# ends is still a process somebody started.
reclaim_adopted() {
    local f pid rlane rwho rstamp rcls rsid rppid cap etime up hz try mine name ino holders one free
    [ "${CAMEL_TOKEN_RECLAIM:-1}" = '1' ] || return 0
    [ -d "$TOKEN_DIR" ] || return 0
    # This runs on the taking path, which is a builtin-only path on purpose (a fork there costs more than
    # the take), so the clock tick is read once per process and remembered rather than asked per take.
    if [ -z "${HZ_TICKS:-}" ]; then
        HZ_TICKS=$(getconf CLK_TCK 2> /dev/null) || HZ_TICKS=100
        case "$HZ_TICKS" in ''|*[!0-9]*) HZ_TICKS=100 ;; esac
    fi
    hz=$HZ_TICKS
    { IFS= read -r up < /proc/uptime; } 2> /dev/null || return 0
    up=${up%%.*}
    mine=''
    if proc_identity $$; then mine=$PID_SID; fi
    # The records that exist are the ones to look at: a pool of thirty with nothing held has none, and the
    # sweep then costs one glob.
    for f in "$TOKEN_DIR"/token-*.holder; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        rcls=''
        { read -r pid rlane rwho rstamp rcls rsid rppid < "$f"; } 2> /dev/null || continue
        case "$pid" in ''|*[!0-9]*) continue ;; esac
        # Gone: `reap_gone` clears that record, and this path is about a holder that is still alive.
        proc_identity "$pid" || continue
        [ "$PID_PPID" = 1 ] || continue
        etime=$((up - PID_START_TICKS / hz))
        [ "$etime" -gt 0 ] || continue
        cap=$(reclaim_cap "$rcls")
        [ "$etime" -gt "$cap" ] || continue
        # The index the log names comes from the record's own name, `token-NN.holder`.
        n="${name#token-}"
        n="${n%%.holder}"
        case "$n" in ''|*[!0-9]*) n='?' ;; esac
        # What has to close is the descriptor, and the process that holds the descriptor may be a child of the
        # record's process rather than that process: the token is inherited by everything the holder starts.
        # So the processes are named by the token file itself -- the one path that cannot be a stranger -- and
        # only those in the record's tree (same session, or a child of the record's process) are ended. A
        # host without `fuser` names nobody, and then nothing is ended: an unnamed descriptor holder cannot be
        # told from a live run, and a reclaim that guesses is worse than one that waits for a person.
        # `CAMEL_TOKEN_FUSER=0` asks for that behaviour on a host that does have `fuser`, which is how the
        # self-test and the boundary readings reach it.
        holders=''
        if [ "${CAMEL_TOKEN_FUSER:-1}" = '1' ] && command -v fuser > /dev/null 2>&1; then
            holders=$(fuser "$(token_path "$n")" 2> /dev/null | tr -s ' ' '\n' | grep -E '^[0-9]+$' | sort -u | tr '\n' ' ')
        fi
        if [ -z "$holders" ]; then
            echo "host-tokens: [tokens] ticket $n is held by pid $pid, adopted by init for ${etime} s and past its cap of ${cap} s, and the process holding the descriptor was not named: no reclaim, left for a person" >&2
            continue
        fi
        kill -TERM "$pid" 2> /dev/null || true
        for one in $holders; do
            [ "$one" = "$pid" ] && continue
            proc_identity "$one" || continue
            [ "$PID_SID" = "$rsid" ] || [ "$PID_PPID" = "$pid" ] || continue
            kill -TERM "$one" 2> /dev/null || true
        done
        # The lock is what decides, not the signal: the sweep asks it a few times while the ends take
        # effect, and calls the token reclaimed only when the file opens.
        free=1
        try=0
        while [ "$try" -lt 6 ]; do
            if ( flock -n 9 ) 9> "$(token_path "$n")" 2> /dev/null; then
                free=0
                break
            fi
            sleep 0.3
            try=$((try + 1))
        done
        if [ "$free" -eq 0 ]; then
            rm -f "$f"
            echo "host-tokens: [tokens] reclaimed ticket $n from pid $pid (adopted by init, waited ${etime} s)" >&2
        else
            echo "host-tokens: [tokens] ticket $n is held by pid $pid, adopted by init for ${etime} s and past its cap of ${cap} s, and the lock did not open: left for a person" >&2
        fi
    done
}

# The share is a ceiling, not a priority: below its share a funnel taker goes ahead of the queue,
# and once it has had its share it queues like the rest -- the seat must never starve another class,
# and a class that has had its share must never starve the seat. A free token is taken at once, so a
# queue cannot hold a token nobody is using; the order still decides which waiter gets the next one
# wherever the order is what keeps a class alive.
acquire() {
    local want="$1" mode="$2" t0 tms attempts=0 served=0 behind stamp n own f holding=0 parked=0 yield_said=0 order_first=0 cap_ask grab_want
    now_ms; t0=$NOW_MS
    HELD_SET=' '
    ACQ_N=0
    MY_TICKET=''
    reap_gone
    reclaim_adopted
    # The capacity is what the machine looks like now; a taker that read it once and waited on that
    # number would wait behind a reading that stopped being true as the work it counted finished.
    pool_capacity
    # A build run asks the pool for a width, and a build that takes the whole pool starves the next
    # build: the other lane's build then waits behind a run it cannot shorten, which has cost twenty
    # minutes of empty waiting three times in one day. So one build run holds at most BUILD_MAX tokens
    # (`CAMEL_TOKEN_BUILD_MAX`, 8 by default) -- a third of the pool -- and the width it builds at is
    # the number it actually got (`take-up-to` reports that as HOST_BUILD_JOBS, and the build stage
    # starts from that line). Reading
    # takes are not capped: a plan run is made of many short `test` takes, and the share rules above are
    # what bound those.
    if [ "$CLASS_RANK" -eq 1 ] && [ "$want" -gt "$BUILD_MAX" ]; then want="$BUILD_MAX"; fi
    # The host past its load limit hands out nothing *yet*: the load is the work already running, and it
    # falls as that work finishes, so this taker waits for it instead of being turned away -- a refusal
    # would cancel the very job that may be what brings the load down, and the job a limit like this is
    # most likely to catch is the build that would install the limit.
    #
    # No holder is exempt from it, a lease included. A lease that
    # already holds tokens keeps them and runs on them; the growth it asks for is work starting now, and
    # it is granted when the load falls. The wait cannot deadlock: what a lease waits on is the machine,
    # not another holder's tokens, and it never gives back what it holds to wait.
    if load_refused; then
        ACQ_MS=0
        defer_note
        holding=1
    fi
    # Fast path: no live ticket sorts before a taker of this class that arrives now. A funnel taker
    # arrives as build when funnel holders are at their share, which takes a count; the count is made
    # only when somebody is queued, so a free token with an empty queue costs nothing extra.
    FUNNEL_FULL=''
    own=$CLASS_RANK
    if [ "$own" -eq 0 ]; then
        for f in "$TOKEN_DIR/queue"/t-*; do
            [ -e "$f" ] || continue
            count_funnel_held
            own=$FUNNEL_FULL
            break
        done
    fi
    # The capacity is read before the fast path too: a free token past the capacity is room the machine
    # does not have, and the fast path is where a width would otherwise slip past the rule.
    if [ "$mode" = upto ]; then cap_ask=1; else cap_ask=$want; fi
    if [ "$holding" = 0 ] && ! capacity_short "$cap_ask" && ! yield_to_funnel && ! find_pred "$((own * 10000000000000 + 9999999999999))" ''; then
        grab "$want" "$mode"
        if [ "$ACQ_N" -ge "$want" ] || { [ "$mode" = upto ] && [ "$ACQ_N" -ge 1 ]; }; then
            served=1
        else
            release_held
        fi
    fi
    while [ "$served" = 0 ]; do
        # `serve` answers the gives that arrived while this take waits, so a token a case has just
        # finished with is in the pool before the next pass looks at it.
        [ -z "${WAIT_HOOK:-}" ] || "$WAIT_HOOK"
        # A taker that was killed while it waited leaves its ticket behind, and nobody walks the
        # queue after the last taker leaves: the ticket is reaped here, on every pass a taker waits,
        # so the queue is clean once the waiters are gone and not only when the next one arrives.
        reap_gone
        # The capacity, re-read on the same schedule as the load and for the same reason: both sides of it
        # move while a taker waits. A taker held back by it keeps its place, gives back nothing it did not
        # have to, and looks again in CAMEL_TOKEN_RECHECK_S seconds.
        pool_capacity
        # `all` waits for a room that carries the rest of its width; `upto` is content with one token of it.
        # What the taker already keeps is not counted against it: those tokens are its place in the pool.
        if [ "$mode" = upto ]; then cap_ask=1; else cap_ask=$((want - ACQ_N)); [ "$cap_ask" -ge 1 ] || cap_ask=1; fi
        grab_want=$want
        if capacity_short "$cap_ask"; then
            if [ "$mode" = all ] && cap_carryable "$want"; then
                # The capacity can carry this width; what it does not have yet is the room, because other
                # work is running. The ticket at the head waits with the tokens that come back kept for it
                # -- up to what the capacity leaves -- and the width goes out whole when all of it is there.
                # It is in the queue while it waits, because a wait is what the queue is for.
                grab_want=$((ACQ_N + CAP_ROOM)); [ "$grab_want" -ge 1 ] || grab_want=1
                if [ "$grab_want" -gt "$want" ]; then grab_want=$want; fi
                if [ -z "$MY_TICKET" ] || [ ! -e "$TOKEN_DIR/queue/$MY_TICKET" ]; then register_ticket "$want"; fi
            else
                release_held
                # A wait for room is a wait for tokens to come back, so it takes a place in the queue: the
                # queue is what says somebody is waiting, and a taker that waits without one reads afterwards
                # as a taker that never waited -- `queued ticks 0/0` beside a six-hundred-second wait is how a
                # waiting run gets reported as an instant refusal. A width the capacity cannot carry at all is
                # the other case: no release of anybody's tokens makes room for it, so it waits holding no
                # place, and a small request behind it is not blocked by a number that is not going to move.
                if [ "$CAP_N" -gt 0 ] && [ "$want" -le "$CAP_N" ]; then
                    if [ -z "$MY_TICKET" ] || [ ! -e "$TOKEN_DIR/queue/$MY_TICKET" ]; then register_ticket "$want"; fi
                elif [ -n "$MY_TICKET" ]; then
                    drop_ticket
                    MY_TICKET=''
                fi
                now_ms; tms=$((NOW_MS - t0))
                if [ "$tms" -ge $((WAIT_S * 1000)) ]; then
                    drop_ticket
                    if [ -n "${SERVING:-}" ]; then
                        ACQ_MS=$tms
                        echo "host-tokens: no $want token(s) of $POOL_SIZE within ${WAIT_S} s (lane=$LANE, class=$TOKEN_CLASS)" >&2
                        return 6
                    fi
                    die_wait "no $want token(s) of $POOL_SIZE within ${WAIT_S} s ($((tms / 1000)) s waited, lane=$LANE, class=$TOKEN_CLASS): nothing was measured, so this exits 6"
                fi
                [ "${CAMEL_TOKEN_QUIET:-0}" = 1 ] || capacity_note
                attempts=$((attempts + 1))
                sleep "$RECHECK_S" 8>&-
                continue
            fi
        fi
        # A taker in the queue re-reads the load on every pass. Past the limit it hands back what it
        # holds and keeps its place -- the head does not move, and a token held while the host is over
        # the limit is the thing the limit exists to stop -- and it waits for the load to fall, which
        # it does as the runs on the machine finish. The wait runs out on its own clock, and only then
        # is the answer a refusal. A lease holding tokens is deferred here like any other taker
        #; it has the tokens it already holds, and what it asks for now is work starting.
        if load_refused; then
            release_held
            now_ms; tms=$((NOW_MS - t0))
            if [ "$tms" -ge $((WAIT_S * 1000)) ]; then
                drop_ticket
                if [ -n "${SERVING:-}" ]; then
                    ACQ_MS=$tms
                    echo "host-tokens: no $want token(s) of $POOL_SIZE within ${WAIT_S} s (lane=$LANE, class=$TOKEN_CLASS)" >&2
                    return 6
                fi
                die_load "$tms"
            fi
            [ "${CAMEL_TOKEN_QUIET:-0}" = 1 ] || defer_note
            attempts=$((attempts + 1))
            sleep "$RECHECK_S" 8>&-
            continue
        fi
        if [ -z "$MY_TICKET" ] || [ ! -e "$TOKEN_DIR/queue/$MY_TICKET" ]; then
            register_ticket "$want"
        fi
        now_ms
        FUNNEL_FULL=''
        read_ticket "$MY_TICKET"
        # The merge seat goes first, and this is the part of that rule the queue order cannot carry: a
        # taker of another class that would be the third run while a funnel run is active or queued
        # gives back what it reserved and keeps its place, rather than adding one more run to the
        # machine the seat is waiting on. It re-reads the count on every pass (RECHECK_S), so the
        # moment the funnel run ends the pool is ordinary again.
        if yield_to_funnel; then
            parked=1
        else
            parked=0
        fi
        # A token that is free is taken before the queue order is read: order decides which waiter gets
        # the next token, it does not hold a token nobody is using. Read the other way round -- order
        # first -- a queued ticket parks every taker behind it while the pool shows open seats, which is
        # the shape a busy host shows when the queue is long and the seats are not.
        # `share` is a ceiling, not a priority: a funnel taker below its share goes first and may take
        # a free token ahead of the queue; one that has had its share queues like the rest, and a taker
        # of another class leaves the free token alone while the seat is on the pool -- the seat is not
        # starved by a queue, and nothing is starved by a token the seat has already had.
        count_funnel_held
        order_first=0
        if [ "$CLASS_RANK" -ne 0 ]; then
            if funnel_run_active || funnel_run_queued; then order_first=1; fi
        elif [ "$FUNNEL_FULL" = 1 ]; then
            order_first=1
        fi
        if [ "$parked" = 1 ]; then
            release_held
            behind=''
        elif [ "$order_first" = 1 ]; then
            if find_pred "$TK_KEY" "$MY_TICKET"; then
                release_held
                behind="$PRED"
            else
                grab "$grab_want" "$mode"
                if [ "$ACQ_N" -ge "$want" ] || { [ "$mode" = upto ] && [ "$ACQ_N" -ge 1 ]; }; then
                    break
                fi
                # The head keeps what came back until it has the whole width (see `reserve_note`). A part of
                # the width is not the width: the run does not start on it, and the tokens are not offered to
                # anybody behind the head -- they are this ticket's place in the pool, waiting to become its
                # width. `upto` is the verb that says "what is free is enough", and it never keeps a part.
                if [ "$mode" = all ] && [ "$ACQ_N" -gt 0 ] && cap_carryable "$want"; then
                    reserve_note "$want" "$ACQ_N" "$((t0 / 1000))"
                else
                    release_held
                fi
                behind=''
            fi
        else
            grab "$grab_want" "$mode"
            if [ "$ACQ_N" -ge "$want" ] || { [ "$mode" = upto ] && [ "$ACQ_N" -ge 1 ]; }; then
                break
            fi
            if find_pred "$TK_KEY" "$MY_TICKET"; then
                # Not the head: what it took is not its to keep, and a token kept by a taker that is not
                # being served is a token nobody behind it can have either.
                release_held
                behind="$PRED"
            else
                if [ "$mode" = all ] && [ "$ACQ_N" -gt 0 ] && cap_carryable "$want"; then
                    reserve_note "$want" "$ACQ_N" "$((t0 / 1000))"
                else
                    release_held
                fi
                behind=''
            fi
        fi
        now_ms; tms=$((NOW_MS - t0))
        # Out of time is not out of tokens, and it is not a red reading either: the caller ran
        # nothing, and that has to be its own answer (6), not "your choice was wrong" (2).
        if [ "$tms" -ge $((WAIT_S * 1000)) ]; then
            release_held
            drop_ticket
            if [ -n "${SERVING:-}" ]; then
                ACQ_MS=$tms
                echo "host-tokens: no $want token(s) of $POOL_SIZE within ${WAIT_S} s (lane=$LANE, class=$TOKEN_CLASS)" >&2
                return 6
            fi
            die_wait "no $want token(s) of $POOL_SIZE within ${WAIT_S} s ($((tms / 1000)) s waited, lane=$LANE, class=$TOKEN_CLASS): nothing was measured, so this exits 6"
        fi
        # The wait is not silent: a run that queues without saying who it waits for looks exactly
        # like a run that hung, and a silent queue has cost a whole measurement.
        if [ $((attempts % 30)) -eq 0 ] && [ "${CAMEL_TOKEN_QUIET:-0}" != 1 ]; then
            echo "host-tokens: waiting for $want token(s) of $POOL_SIZE (lane=$LANE, class=$TOKEN_CLASS, holding $ACQ_N, waited $((tms / 1000))s)"
            show | sed 's/^/  /'
        fi
        attempts=$((attempts + 1))
        if [ -n "$behind" ]; then
            wait_on "$behind"
        elif [ "$parked" = 1 ]; then
            # One line, once: a taker that gave way and said nothing reads like a taker that hung.
            if [ "$yield_said" = 0 ] && [ "${CAMEL_TOKEN_QUIET:-0}" != 1 ]; then
                yield_note
                yield_said=1
            fi
            sleep "$RECHECK_S" 8>&-
        else
            sleep "0.$((RANDOM % 150 + 100))" 8>&-
        fi
    done
    # The width is issued now: what was being kept for this ticket is the run's, and the marker that said
    # so goes with the wait. (Before the ticket is dropped: the marker is named after it.)
    reserve_clear
    drop_ticket
    stamp=$(date -u +%Y-%m-%dT%H:%M:%SZ)
    holder_identity
    for n in $HELD_SET; do
        printf '%s %s %s %s %s %s %s\n' "$$" "$LANE" "$WHO" "$stamp" "$TOKEN_CLASS" "$HOLDER_SID" "$HOLDER_PPID" > "$(record_path "$n")"
    done
    # A funnel run says so for as long as it runs: the lock on this marker is the run, held on a
    # descriptor this process keeps until it exits, so the kernel gives the lock back for any death --
    # killed, crashed, or a worker exec-ed past its shell -- and no cleanup pass is needed. The record
    # beside the token stays what it is (explanation); this one is a lock, so it cannot go stale.
    if [ "$CLASS_RANK" -eq 0 ]; then
        {
            exec 16> "$TOKEN_DIR/funnel/$$"
            flock -n 16
        } 2> /dev/null || true
    fi
    # The issuance goes into the log with the capacity it was measured against: the log is what
    # makes "the pool issued k of N because the machine carried m cores of other work" checkable after the
    # fact, instead of a number the issuing process alone ever saw.
    [ "$ACQ_N" -le 0 ] || issue_log "${ISSUE_VERB:-take}" "$want" "$ACQ_N"
    now_ms; ACQ_MS=$(( NOW_MS - t0 ))
    record_peak
    report_take "$ACQ_MS" "$ACQ_N"
}

# Start a command at the CPU priority of this process's class. Lowering the priority needs no
# privilege and a nice value is inherited by everything the command starts. Under a covering run the
# whole tree is already at the priority that run chose, and lowering it again would stack the two.
run_niced() {
    if [ "$NICE_N" -gt 0 ] && [ "${CAMEL_TOKENS_COVERED:-0}" != 1 ]; then
        nice -n "$NICE_N" "$@"
    else
        "$@"
    fi
}

# Tell the caller that named a descriptor in CAMEL_CASE_READY_FD that the command is about to start:
# one byte, then the descriptor is closed so the command does not inherit it. Nothing happens when no
# descriptor is named or the one named is not open.
signal_ready() {
    local fd="${CAMEL_CASE_READY_FD:-}"
    unset CAMEL_CASE_READY_FD
    case "$fd" in ''|*[!0-9]*) return 0 ;; esac
    { printf x >&"$fd"; } 2>/dev/null || true
    eval "exec $fd>&-" 2>/dev/null || true
}

# Whether this process really runs inside a token. `CAMEL_TOKENS_COVERED=1` is a claim, and a
# claim is not a credential: an environment variable is whatever the last process to write it said, and a
# shell that was handed `COVERED=1` by a caller who never took a token would run its cases outside the
# pool while reading exactly like a covered run. What makes the claim true is a token held by a process in
# this one's own ancestry: a holder record whose pid is on the chain, and whose `flock` the kernel still
# says is taken. Answers COVERED_BY (that pid) and COVERED_TOKEN (that token) when the claim holds, 1 when
# it does not -- and the caller then takes a token of its own instead of continuing uncovered.
covered_holder() {
    local f pid chain=' ' rpid n
    COVERED_BY=''
    COVERED_TOKEN=''
    [ -r "/proc/$$/stat" ] || return 1
    # This process and its ancestors, nearest first: bounded by the depth of the process tree, not by the
    # pool. A host without /proc has no ancestry to prove, and then no claim is believed.
    pid=$$
    while :; do
        { read -r _ _ _ rpid _ < "/proc/$pid/stat"; } 2> /dev/null || break
        case "${rpid:-}" in ''|0|1|*[!0-9]*) break ;; esac
        chain="$chain$rpid "
        pid="$rpid"
    done
    for f in "$TOKEN_DIR"/token-*.holder; do
        [ -e "$f" ] || continue
        rpid=''
        { read -r rpid _ < "$f"; } 2> /dev/null || true
        case "$rpid" in
            ''|*[!0-9]*) continue ;;
            "$$") ;;
            *) case "$chain" in *" $rpid "*) ;; *) continue ;; esac ;;
        esac
        n="${f##*/token-}"
        n="${n%.holder}"
        # The record is a name; the lock is the fact. A token whose lock this probe can take is a token
        # nobody holds, and its record is what a holder that was killed left behind. The probe opens the
        # token's lock file read-write (`<>`, not `>`): `9> file` would truncate the file it opens, and a
        # record beside a token is not something a reader gets to empty.
        if ( flock -n 9 ) 9<> "$TOKEN_DIR/token-$n.lock" 2> /dev/null; then
            continue
        fi
        COVERED_BY="$rpid"
        COVERED_TOKEN="$n"
        return 0
    done
    return 1
}

take() {
    local want="$1"
    if [ "${CAMEL_TOKENS_COVERED:-0}" = 1 ]; then
        # The claim is checked before it is believed: "covered" means a token is really held
        # above this process, not that someone exported a number.
        if covered_holder; then
            [ "${CAMEL_TOKEN_QUIET:-0}" = '1' ] || echo "host-tokens: covered by token $COVERED_TOKEN held by pid $COVERED_BY; taking nothing" >&2
            return 0
        fi
        unset CAMEL_TOKENS_COVERED
        echo "[tokens] COVERED was claimed and is not true: no ancestor holds a token; taking one of this process's own (lane=$LANE)" >&2
    fi
    [ "$want" -ge 1 ] || die "take needs at least one token"
    want=$(pool_width "$want")
    prepare
    ISSUE_VERB='take'
    acquire "$want" all
    # One line per case would drown the run it is measuring: a caller that hands a token to every
    # case in a plan passes CAMEL_TOKEN_QUIET=1 and hears nothing, not even while it waits (the waiting
    # lines would otherwise land in the output of the case that is about to start).
    [ "${CAMEL_TOKEN_QUIET:-0}" = '1' ] || echo "host-tokens: took $want of $POOL_SIZE tokens (lane=$LANE, waited $((ACQ_MS / 1000))s)"
}

# Take what the pool has, up to a wanted width, and run a command at that width.
#
#   take-up-to N -- CMD
#
# A build asks for a width and the pool decides what it gets: as many tokens as are free at this
# moment, never more than N, and never fewer than one (a caller with no token at all waits, which is
# the same wait any worker does). Waiting for a *full* width while four tokens sit free is the queue
# this verb exists to remove -- the host was idle while a lane held nothing but its request.
#
# The count reaches CMD as `CAMEL_TOKENS_HELD` and `CMAKE_BUILD_PARALLEL_LEVEL`, because a number
# written in the calling shell does not cross into the command: the width has to be decided where the
# locks are. `HOST_BUILD_JOBS=<n>` is printed first, so a caller that reads the run's stream learns
# the width the build actually got rather than the width it asked for.
take_up_to() {
    local want="$1"
    shift
    [ "$want" -ge 1 ] || die "take-up-to needs at least one token"
    want=$(pool_width "$want")
    if [ "${CAMEL_TOKENS_COVERED:-0}" = 1 ] && covered_holder; then
        # Inside a covering token: nothing is taken, the width is that token's own, capped by the request.
        ACQ_N="${CAMEL_TOKENS_HELD:-$want}"
        case "$ACQ_N" in ''|*[!0-9]*) ACQ_N="$want" ;; esac
        [ "$ACQ_N" -le "$want" ] || ACQ_N="$want"
        [ "$ACQ_N" -ge 1 ] || ACQ_N=1
        ACQ_MS=0
    else
        # The claim did not hold (or was never made): a width is taken here like any other taker's, and
        # the claim is not passed on to the command.
        if [ "${CAMEL_TOKENS_COVERED:-0}" = 1 ]; then
            unset CAMEL_TOKENS_COVERED
            echo "[tokens] COVERED was claimed and is not true: no ancestor holds a token; taking the width here (lane=$LANE)" >&2
        fi
        prepare
        ISSUE_VERB='take-up-to'
        acquire "$want" upto
    fi
    echo "host-tokens: running at $ACQ_N of $want worker(s) (lane=$LANE, $((ACQ_MS / 1000))s to take them)"
    echo "HOST_BUILD_JOBS=$ACQ_N"
    export CAMEL_TOKENS_HELD="$ACQ_N"
    export CMAKE_BUILD_PARALLEL_LEVEL="$ACQ_N"
    run_niced "$@"
}

# The tokens /proc/locks says are locked, into LOCKED_SET, for `grab` to skip: probing is a `flock`
# process, and a pool shared with a lane that holds most of it made every pass a dozen forks. Where the
# table cannot be read or says nothing about the pool the set is empty and every token is probed.
LOCKED_SET=' '
LOCKS_USABLE=''
serve_locked_table() {
    local locks ino n=0 f
    LOCKED_SET=' '
    LOCKS_USABLE=''
    [ -s "$TOKEN_DIR/inodes" ] && [ -r /proc/locks ] || return 0
    locks="$(< /proc/locks)" 2> /dev/null || return 0
    [ -n "$locks" ] || return 0
    LOCKS_USABLE=1
    while read -r ino; do
        n=$((n + 1))
        [ -n "$ino" ] || continue
        case "$locks" in *":$ino "*) LOCKED_SET="$LOCKED_SET$n " ;; esac
    done < "$TOKEN_DIR/inodes"
    # The table names a locked file by device and inode, and an inode number is unique on its device,
    # not on this host: /proc/locks lists every file system, so a token whose number some other file
    # also carries reads as held while nobody holds it. A lease that believes that never grows -- it
    # skips a token that is free -- which is what made `grow` answer with one token less on this host
    # while the same check passed under WSL. So each token the table names is asked once, and the
    # probe is what decides: one `flock` per suspect, not one per token.
    for n in $LOCKED_SET; do
        printf -v f '%s/token-%02d.lock' "$TOKEN_DIR" "$n"
        if ( flock -n 9 ) 9> "$f" 2> /dev/null; then LOCKED_SET="${LOCKED_SET/ $n / }"; fi
    done
}

# How many tokens a set holds, into SET_N.
set_size() { set -- $1; SET_N=$#; }

# The width a caller may ask for: the pool's own. A request above it is cut to the pool, with one line
# that says so -- a width that silently became the pool's would read as "the run asked for what it got",
# and the run's own record of what it asked for would be the only place the difference lived. The line
# goes to stderr so a caller reading a width off stdout is not given a sentence where a number belongs.
pool_width() {
    local want="$1"
    case "$want" in ''|*[!0-9]*) want=1 ;; esac
    if [ "$want" -gt "$POOL_SIZE" ]; then
        echo "[tokens] width $want > pool $POOL_SIZE: using $POOL_SIZE (lane=$LANE)" >&2
        want=$POOL_SIZE
    fi
    [ "$want" -ge 1 ] || want=1
    printf '%s' "$want"
}

# What the pool looks like to the lease, into FREE_N (tokens nobody holds), QUEUED_N (processes waiting in
# the queue, this one excluded) and HOLDERS_N (processes holding tokens, this one included when it holds
# any). The table decides where it can be read; otherwise each token is probed with a `flock`.
serve_census() {
    local n f pid held seen=' ' name
    set_size "$BUSY_SET"; held=$SET_N
    FREE_N=0; QUEUED_N=0; HOLDERS_N=0
    serve_locked_table
    for ((n = 1; n <= POOL_SIZE; n++)); do
        case "$BUSY_SET" in *" $n "*) continue ;; esac
        if [ -n "$LOCKS_USABLE" ]; then
            case "$LOCKED_SET" in *" $n "*) ;; *) FREE_N=$((FREE_N + 1)); continue ;; esac
        else
            printf -v f '%s/token-%02d.lock' "$TOKEN_DIR" "$n"
            if ( flock -n 9 ) 9> "$f" 2> /dev/null; then FREE_N=$((FREE_N + 1)); continue; fi
        fi
        pid=''
        { read -r pid _ < "$(record_path "$n")"; } 2> /dev/null || true
        case "$pid" in ''|*[!0-9]*) pid="unknown-$n" ;; esac
        case "$seen" in *" $pid "*) ;; *) seen="$seen$pid "; HOLDERS_N=$((HOLDERS_N + 1)) ;; esac
    done
    [ "$held" -eq 0 ] || HOLDERS_N=$((HOLDERS_N + 1))
    seen=' '
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        name="${f##*/}"
        ticket_alive "$name" || continue
        pid=''
        { read -r _ _ _ pid _ < "$f"; } 2> /dev/null || true
        case "$pid" in ''|*[!0-9]*|"$$") continue ;; esac
        case "$seen" in *" $pid "*) ;; *) seen="$seen$pid "; QUEUED_N=$((QUEUED_N + 1)) ;; esac
    done
}

# Write the holder record of every token in HELD_SET and add them to BUSY_SET.
serve_adopt() {
    local n stamp
    TZ=UTC printf -v stamp '%(%Y-%m-%dT%H:%M:%SZ)T' -1
    holder_identity
    for n in $HELD_SET; do
        printf '%s %s %s %s %s %s %s\n' "$$" "$LANE" "$WHO" "$stamp" "$TOKEN_CLASS" "$HOLDER_SID" "$HOLDER_PPID" > "$(record_path "$n")"
        BUSY_SET="$BUSY_SET$n "
    done
    HELD_SET=' '
    ACQ_N=0
    record_peak
}

# More tokens, never waiting: as many as are free now, at most `$1`, and none while anybody is queued --
# a taker that is waiting its turn is served before one that is only asking for more.
serve_grow() {
    local want="$1" room grew
    case "$want" in ''|*[!0-9]*) want=0 ;; esac
    # A lease holding nothing does not grow on a host past the limit: that is a run about to start work
    # on a host already busy. And a lease holding tokens is not exempt either: the tokens it
    # grows into are cores running now, so past the limit it keeps what it has and grows nothing. It never
    # waits here: the caller is still there and needs an answer.
    if load_refused; then
        echo "[tokens] deferred: 1m load $LOAD_RAW >= $LOAD_MAX, no growth (lane=$LANE, class=$TOKEN_CLASS)" >&2
        return 0
    fi
    set_size "$BUSY_SET"
    room=$((POOL_SIZE - SET_N))
    [ "$want" -le "$room" ] || want=$room
    if [ "$want" -gt 0 ]; then
        now_ms
        if ! find_pred "$((CLASS_RANK * 10000000000000 + 9999999999999))" ''; then
            serve_locked_table
            pool_capacity
            # Held to the capacity like everything else, and told so: a run that asked for four and got
            # none should be able to read the two numbers the answer came from. The refusal is logged
            # too -- a log that carried only the grants could not show a growth that was held back, and
            # the held-back one is half the evidence that the number is doing the deciding.
            if capacity_short "$want"; then
                capacity_note
                issue_log grow "$want" 0
                return 0
            fi
            ISSUE_VERB='grow'
            HELD_SET=' '
            ACQ_N=0
            # A growth is not a width: it asks for more room on a lease that is already running, and it
            # takes what the pool has rather than waiting for a whole number (the verb's contract, and the
            # check that reads it). What it may not do is go past the capacity: a growth the capacity
            # cannot carry as a whole is none of it, logged with the numbers the answer came from.
            grab "$want" upto
            grew=$ACQ_N
            if [ "$grew" -gt 0 ]; then
                serve_adopt
            fi
            issue_log grow "$want" "$grew"
        fi
    fi
}

# Give back `$1` tokens of the ones held.
serve_drop() {
    local want="$1" n
    case "$want" in ''|*[!0-9]*) want=0 ;; esac
    for n in $(set -- $BUSY_SET; for t in "$@"; do echo "$t"; done | sort -rn); do
        [ "$want" -gt 0 ] || break
        eval "exec $((20 + n))>&-"
        BUSY_SET="${BUSY_SET/ $n / }"
        want=$((want - 1))
    done
}

# The lease behind the `serve` verb (see the header): one token it waits for, more it takes without
# waiting, and the ones it is told to give back. What to hold, and when to change it, is the caller's.
LEASE_SILENCE_S="${CAMEL_LEASE_SILENCE_S:-60}"
# How often an idle serve wakes to sweep the queue and the holder records (see the loop below). One
# second by default: a ticket left by a killed run costs the next caller at most this much, and the
# sweep itself is a `stat` per file.
SERVE_POLL_S="${CAMEL_TOKEN_POLL_S:-1}"
# `serve` is the host's broker: the one process every run on the host leases tokens through. It takes the
# pool's broker lock and holds it for its whole life, so the kernel's account of the lock -- not a PID in a
# file -- is what says whether a broker is already running. A second start says who holds it and exits.
serve() {
    local line verb rest rc
    # The host's serve is the installed copy's: a checkout that finds no serve does not become one.
    serve_require_installed
    serve_broker_lock
    serve_record_write
    # The version this process is running, taken now and never re-read: the file behind `$SELF_SCRIPT` is
    # the thing an install replaces, and the upgrade below is how this process stops being the old bytes.
    SERVE_VERSION=$(tokens_version "$SELF_SCRIPT")
    # Its tickets are its own to clear: a helper that is killed leaves the tickets it was waiting on, and
    # the next take must not queue behind them.
    trap 'serve_record_release; reap_gone' EXIT
    trap 'exit 0' INT TERM
    serve_loop 1
}

# `lease` is one run's own serve: the process a run's plan runner talks to for the whole of that run. It is
# not the broker -- it takes no lock, because two runs' leases on one host must both get their tokens, and a
# lock there is the same shape -- and it ends when its caller stops asking (EOF or silence).
lease() {
    local line verb rest rc
    serve_require_installed
    trap 'reap_gone' EXIT
    trap 'exit 0' INT TERM
    serve_loop 0
}

serve_loop() { # $1 = 1 for the broker, 0 for a run's lease
    local broker="$1"
    prepare
    BUSY_SET=' '
    SERVING=1
    CAMEL_TOKEN_QUIET=1
    # An upgraded broker is not a broker that just started: it prints the line the upgrade printed and
    # nothing else, so an install's log has one `ready` per start, not one per upgrade.
    if [ "${CAMEL_TOKEN_SERVE_FROM_EXEC:-0}" = 1 ]; then
        unset CAMEL_TOKEN_SERVE_FROM_EXEC
    else
        echo ready
    fi
    # The caller asks every second (its lease reads the pool on a timer), so silence is a caller that is
    # stopped or wedged: its tokens come back after $LEASE_SILENCE_S without a line, as they do when it dies,
    # and the queue is swept every $SERVE_POLL_S (a ticket left by a killed run costs the next caller at most
    # one poll). A `read` that times out is a check and not a stop; the silence is counted from the last line.
    #
    # The broker and a run's lease end differently. The broker -- started by `install`, one per pool -- has no
    # caller to lose: its stdin is a fifo, or /dev/null when a person starts it by hand, and a writer that
    # went away is not a reason to stop serving the other lanes. A lease does have a caller: EOF or silence
    # means the run is gone, and its tokens come back.
    local last=$SECONDS idle=0
    while :; do
        # The broker follows the installed bytes: one comparison per pass, and a replacement
        # only when the pool is quiet. A lease is not the host's serve and does not follow anything.
        serve_upgrade_pass "$broker"
        if IFS= read -r -t "$SERVE_POLL_S" line; then
            last=$SECONDS
            idle=0
        else
            rc=$?
            if [ "$rc" -le 128 ]; then
                # EOF. A run's lease: the caller closed the pipe without saying `quit`, and the trap reaps
                # on the way out. The broker: whatever its stdin was, it keeps the pool -- measured
                # tonight, a broker whose stdin was /dev/null printed `ready` and exited at once, and the
                # host went back to having no broker at all.
                #
                # The interval is waited, not assumed: `read -t` returns as soon as the descriptor says
                # EOF, so a broker that treated EOF as a poll would come straight back here and spend a
                # full core on holding a pool nobody was asking for. Measured at 2360 ms of CPU in the
                # first three seconds with the wait missing, and at a few milliseconds with it.
                [ "$broker" = 1 ] || exit 0
                sleep "$SERVE_POLL_S"
                idle=$((idle + SERVE_POLL_S))
                reap_gone
                continue
            fi
            idle=$((SECONDS - last))
            reap_gone
            if [ "$idle" -ge "$LEASE_SILENCE_S" ] && [ "$broker" != 1 ]; then exit 0; fi
            continue
        fi
        verb="${line%% *}"
        rest="${line#* }"
        case "$verb" in
            hold)
                # A runner started inside a covering token (a test case that runs a plan of its own) takes
                # nothing: the case's token already covers what it starts, and taking more while holding
                # it would wait on the pool the outer run is using. The claim is checked, not believed
                #: a `COVERED=1` with no token held above this process is not a cover.
                if [ "${CAMEL_TOKENS_COVERED:-0}" = 1 ] && covered_holder; then
                    echo covered
                    continue
                fi
                # The whole width at once, or the queue: a run asks for the width it will use as one
                # number of tokens, and is served all of them together or waits its turn for all of them.
                # Taking a part of it and growing into the rest is what let seven runs of eight width sit
                # on a thirty-core pool at once -- each one held "what was free" and no run was ever
                # queued, so the machine was filled by halves of runs instead of by runs. A width larger
                # than the pool is cut to the pool and said so (`pool_width`).
                ISSUE_VERB='hold'
                acquire "$(pool_width "${rest:-1}")" all
                rc=$?
                if [ "$rc" -ne 0 ]; then
                    # A width that was asked for and never issued is evidence too: the log that carries
                    # only grants cannot show that the capacity, not the pool, was the answer.
                    issue_log hold "$(pool_width "${rest:-1}")" 0
                    printf 'none %s\n' "$ACQ_MS"
                    continue
                fi
                serve_adopt
                set_size "$BUSY_SET"
                printf 'held %s %s %s\n' "$SET_N" "$NICE_N" "$ACQ_MS"
                ;;
            grow)
                serve_grow "$rest"
                set_size "$BUSY_SET"
                printf 'held %s\n' "$SET_N"
                ;;
            drop)
                serve_drop "$rest"
                set_size "$BUSY_SET"
                printf 'held %s\n' "$SET_N"
                ;;
            state)
                serve_census
                set_size "$BUSY_SET"
                printf 'state %s %s %s %s %s\n' "$SET_N" "$FREE_N" "$QUEUED_N" "$HOLDERS_N" "$POOL_SIZE"
                ;;
            quit) exit 0 ;;
        esac
    done
}

# --- install: replace the installed copy and the serve running it ----------------------------------
#
# The host has one pool script and runs load the installed copy (`${CAMEL_RUN_HOME:-$HOME/camel-work/bin}
# /host-tokens.sh`, the same rule `camel-run.sh` and `camel-remote.ps1` use). Replacing that file while an
# old `serve` keeps running is how a run was measured with one version and accounted by another, so
# `install` stops the old serve first, and only then
# starts the new one.
#
# The old serve is found the way it was started: through the record's PID, and only there. A command line
# that mentions a taker is not a serve -- a shell running a heredoc whose text quotes `host-tokens.sh serve`
# is one -- and scanning for one is how an install once stopped the shell it was being run from. With no
# record, or a record whose PID is gone or is not a taker being asked to serve, nothing is scanned and
# nothing is stopped: the line says there is no serve to replace, and the next install finds whatever runs
# then by the record it writes.
# A serve whose lock names another copy of this script (a checkout's) is this script's to replace: it
# says which one it was, and stops it by the PID the lock gave (D-1204-58 -- that is the serve every
# other lane could not lease against while the pool had free tokens).
installed_path() {
    printf '%s\n' "${1:-${CAMEL_RUN_HOME:-${HOME:-/tmp}/camel-work/bin}/host-tokens.sh}"
}

# The broker follows the installed bytes. A host's serve is the installed copy; when a new copy
# is written over that path, the process already serving is still the old code until it becomes the new
# file. Each pass of its loop it compares the version it started from with the one on disk and, when they
# differ and the pool is quiet, `exec`s the new file: same lock (inherited -- a second `flock` on the same
# file would be refused even from this process), same pool, and no token cleared. A holder or a waiting
# ticket is a reason to wait for the pool to be quiet, not to interrupt it -- the rule every change of the
# pool's shape follows.
#
# A read that cannot be trusted is said out loud and is NOT read as "the same version": a file that is
# gone, a `stat` that fails, or bytes that changed between the size the hash was taken from and the size
# after it are all "cannot compare this pass". That is the shape of the three failures this line of work
# started with: a reading that could not be taken was reported as a reading that said nothing had changed.
SERVE_VERSION=''
SERVE_UPGRADE_NOTE=''
serve_note() { # <line>: one line per distinct finding, not one per pass
    [ "$1" = "$SERVE_UPGRADE_NOTE" ] && return 0
    SERVE_UPGRADE_NOTE="$1"
    printf '%s\n' "$1" >&2
}

serve_upgrade_pass() { # $1 = 1 for the broker, 0 for a run's lease
    [ "${1:-0}" = 1 ] || return 0
    [ -n "$SERVE_VERSION" ] || return 0
    local target size1 mtime1 size2 mtime2 v held n f
    target=$(installed_path)
    if [ ! -e "$target" ]; then
        serve_note "serve ${SERVE_VERSION}: the installed copy at ${target} is gone; still serving, nothing to compare"
        return 0
    fi
    size1=$(stat -c %s "$target" 2>/dev/null)
    mtime1=$(stat -c %Y "$target" 2>/dev/null)
    if [ -z "$size1" ] || [ -z "$mtime1" ]; then
        serve_note "serve ${SERVE_VERSION}: cannot stat the installed copy at ${target}; not comparing it this pass"
        return 0
    fi
    v=$(tokens_version "$target" 2>/dev/null)
    size2=$(stat -c %s "$target" 2>/dev/null)
    mtime2=$(stat -c %Y "$target" 2>/dev/null)
    if [ -z "$v" ] || [ "$size1" != "$size2" ] || [ "$mtime1" != "$mtime2" ]; then
        serve_note "serve ${SERVE_VERSION}: could not read the installed copy at ${target} from one end to the other (a write in progress?); not comparing it this pass"
        return 0
    fi
    if [ "$v" = "$SERVE_VERSION" ]; then
        SERVE_UPGRADE_NOTE=''
        return 0
    fi
    count_held
    held=$HELD_N
    n=0
    for f in "$TOKEN_DIR/queue"/t-*; do
        [ -e "$f" ] || continue
        ticket_alive "${f##*/}" && n=$((n + 1))
    done
    if [ "$held" -ne 0 ] || [ "$n" -ne 0 ]; then
        serve_note "serve ${SERVE_VERSION}: ${target} is version ${v}; waiting for the pool to be quiet (held ${held}, queued ${n})"
        return 0
    fi
    # The new file has to be a program before the old one is gone: a file that does not parse, or whose
    # `show` does not run, is found here, while this process can still serve the pool.
    if ! bash -n "$target" 2>/dev/null; then
        serve_note "serve ${SERVE_VERSION}: ${target} is version ${v} but does not parse; staying on ${SERVE_VERSION}"
        return 0
    fi
    if ! bash "$target" show >/dev/null 2>&1; then
        serve_note "serve ${SERVE_VERSION}: ${target} is version ${v} but does not run (show failed); staying on ${SERVE_VERSION}"
        return 0
    fi
    serve_note "serve upgraded ${SERVE_VERSION} -> ${v}"
    export CAMEL_TOKEN_SERVE_FD="$BROKER_FD"
    export CAMEL_TOKEN_SERVE_FROM_EXEC=1
    # A failed `exec` would end the pool, so the shell is told to stay: the line after it says what
    # happened instead of leaving a host with no broker and no sentence saying why.
    shopt -s execfail
    exec bash "$target" serve
    serve_note "serve ${SERVE_VERSION}: exec of ${target} failed; staying on ${SERVE_VERSION}"
}

# Start a serve that stays up: its stdin is a pipe this function keeps open (a serve with no caller
# and no lock is a daemon, and one that reads its stdin from /dev/null exits at once).
#
# This is the one caller allowed to start one: `install` has just decided which copy is the host's serve
# (its `target`), so the installed-only rule -- which exists to keep a *lane* from becoming the owner --
# stands aside here and nowhere else (D-1204-58).
start_serve() {
    local script="$1" log="$2" fifo="$HOST_HOME/tokens/serve.stdin" pid holder
    mkdir -p "$(dirname "$fifo")" || return 1
    rm -f "$fifo"
    mkfifo "$fifo" 2>/dev/null || return 1
    # Detached: the install that starts a serve is a command somebody ran, and when that command
    # returns its session is torn down. A serve that lives in it dies with it -- measured tonight: the
    # serve `install` reported was gone before the next prompt.
    local launcher=''
    command -v setsid >/dev/null 2>&1 && launcher='setsid'
    # `serve`: the broker -- it is the host's, not a run's, and does not end when its stdin does.
    ( exec env CAMEL_TOKENS_SERVE_FROM_INSTALLED=0 $launcher bash "$script" serve <"$fifo" >"$log" 2>&1 ) &
    pid=$!
    # Its stdio goes to /dev/null: a caller capturing this function's output waits for every writer of
    # the pipe, and a holder that inherits stdout never closes it.
    ( exec $launcher sleep 100000000 >"$fifo" ) >/dev/null 2>&1 &
    holder=$!
    # The holder is the pipe: it dies with this script, and the serve with it (silence timeout), which
    # is why its PID is written beside the serve's rather than left for someone to find.
    printf '%s\n' "$holder" >"$HOST_HOME/tokens/serve.stdin.holder"
    # Started is not running: the broker has died of a stdin it did not expect, a lock it could not take,
    # or a script that is not what it was installed as. Five seconds is long enough to have read the
    # pool and printed `ready`, and short enough that an install has not yet reported success when this
    # returns. The log is printed because the reason is in it, not in the PID.
    local waited=0
    while [ "$waited" -lt 50 ] && kill -0 "$pid" 2>/dev/null; do
        sleep 0.1
        waited=$((waited + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        echo "host-tokens: the serve is up 5 s after it started (pid $pid)" >&2
    else
        echo "host-tokens: the serve (pid $pid) did not survive its first 5 s; the pool is not served" >&2
        sed 's/^/host-tokens:   /' "$log" 2>/dev/null | tail -5 >&2
        return 1
    fi
    echo "$pid"
}

install_tokens() {
    install_host_ok || exit 4
    local target="${1:-$(installed_path)}"
    mkdir -p "$(dirname "$target")" || die "the install directory of $target cannot be made"
    # The cart cannot be loaded from itself: an install run from the installed copy would copy that file
    # onto itself (`cp: … are the same file`), and the version it records would be the one already there.
    local self_real target_real
    self_real=$(cd "$(dirname "$0")" 2>/dev/null && pwd -P)/$(basename "$0")
    target_real=$(cd "$(dirname "$target")" 2>/dev/null && pwd -P)/$(basename "$target")
    if [ "$self_real" = "$target_real" ]; then
        die "install must run from a checkout, not from the installed copy: $self_real is also the target. Run internal/tools/host-tokens.sh install from the tree whose bytes you mean, or run camel-run.sh install"
    fi
    local pid version started cwd owner new
    if [ -d "$SERVE_LOCK" ]; then
        if fields=$(serve_lock_fields); then
            pid=$(printf '%s\n' "$fields" | sed -n '1p')
            version=$(printf '%s\n' "$fields" | sed -n '2p')
            started=$(printf '%s\n' "$fields" | sed -n '3p')
            cwd=$(printf '%s\n' "$fields" | sed -n '4p')
            owner=$(printf '%s\n' "$fields" | sed -n '5p')
            if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
                echo "host-tokens: stopping the serve running version ${version:-unknown} (pid $pid, started ${started:-unknown}, cwd ${cwd:-unknown}, script ${owner:-unknown})" >&2
                # Whose serve it is, said before it is stopped: a serve a checkout started is exactly the
                # one this install exists to replace (D-1204-58), and the lock's PID is how it is found.
                if [ -n "$owner" ] && [ "$owner" != "$target" ]; then
                    echo "host-tokens:   it was started by $owner, not by the installed copy $target; stopping it by its lock PID" >&2
                fi
                kill "$pid" 2>/dev/null
                local waited=0
                while [ "$waited" -lt 100 ] && kill -0 "$pid" 2>/dev/null; do
                    sleep 0.1
                    waited=$((waited + 1))
                done
                if kill -0 "$pid" 2>/dev/null; then
                    echo "host-tokens: pid $pid did not stop after 10 s; sending KILL" >&2
                    kill -9 "$pid" 2>/dev/null
                    sleep 0.2
                fi
            else
                echo "host-tokens: the lock names pid ${pid:-?} (version ${version:-?}), which is gone; removing the stale lock" >&2
            fi
            rm -rf "$SERVE_LOCK" 2>/dev/null
        fi
    else
        # No record: nothing here is known to be a serve, so nothing is stopped. A process whose command
        # line mentions one is not a serve -- an install once killed the shell it was running from because
        # that shell's text held the words -- and a serve that runs without a record is left to the next
        # install, which finds it by the record that one writes.
        echo "host-tokens: no serve to replace: no record at $SERVE_LOCK names one (nothing was scanned or stopped)" >&2
    fi
    cp "$0" "$target" || die "the script could not be copied to $target"
    chmod +x "$target" 2>/dev/null
    echo "host-tokens: installed $target (version $(tokens_version "$target"))" >&2
    new=$(start_serve "$target" "$HOST_HOME/tokens/serve.log")
    [ -n "$new" ] || die "the new serve did not start"
    local tries=0
    while [ "$tries" -lt 100 ] && [ ! -f "$SERVE_LOCK/pid" ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    echo "host-tokens: started the serve of version $(tokens_version "$target") (pid $new)" >&2
    printf '%s\n' "$new"
}
#
# The self-test judges order and concurrency from what the workers write, never from a clock: a busy,
# shared host stretches every wait, so "it took under N ms" says how loaded the machine was. A worker
# appends `start NAME WANT HELD` once it holds its tokens (HELD is the pool's own count of held
# tokens at that moment) and `end NAME WANT` before it lets them go, both under one lock, so the
# order of the lines is the order things happened in. Time appears only as a liveness bound, a limit
# long enough that reaching it means a hang.

# st_log FILE LINE: append one line, serialised.
st_log() { ( flock 9; printf '%s\n' "$2" >> "$1" ) 9> "$1.lock"; }

# st_starts FILE: how many workers have logged a start.
st_starts() { grep -c '^start' "$1" 2> /dev/null || true; }

# st_summary FILE: key=value readings of the log, for eval.
#   starts/ends/fails  workers that started, finished, could not take
#   maxopen            most workers holding at once
#   maxtokens          most tokens the open workers asked for at once
#   maxheld            largest pool-held count any worker saw when it started
#   heldwrong          workers whose own held count was not what they asked for
st_summary() {
    awk '
        $1 == "start" { s++; o++; t += $3; if (o > mo) mo = o; if (t > mt) mt = t; if ($4 > mh) mh = $4; if ($4 != $3) hw++ }
        $1 == "end"   { e++; o--; t -= $3 }
        $1 == "fail"  { f++ }
        END { printf "starts=%d ends=%d fails=%d maxopen=%d maxtokens=%d maxheld=%d heldwrong=%d\n", s+0, e+0, f+0, mo+0, mt+0, mh+0, hw+0 }
    ' "$1"
}

# st_free_count: how many token files can be locked right now, by trying each one without waiting. This
# does not depend on how /proc/locks names a file, which a container's overlay file system can change.
st_free_count() {
    local i f free=0
    for ((i = 1; i <= POOL_SIZE; i++)); do
        printf -v f '%s/token-%02d.lock' "$TOKEN_DIR" "$i"
        if ( flock -n 9 ) 9> "$f" 2> /dev/null; then free=$((free + 1)); fi
    done
    echo "$free"
}

# st_worker FILE NAME WANT TAKER GATE: take WANT tokens with TAKER (`new` is `take`, `old` is
# `take_old`), log the start, hold until GATE workers have started (or the liveness bound), log the
# end. The tokens go back when the subshell running this exits.
st_worker() {
    local log="$1" name="$2" want="$3" taker="$4" gate="$5" i=0
    WAIT_S="${ST_WAIT:-120}"
    set_class "${ST_CLASS:-test}"
    if [ "$taker" = old ]; then
        # A taker that waited out keeps what it holds until its twin has waited out too, so the twin
        # cannot finish on the tokens the first one gave up.
        take_old "$want" "$log.barrier" || { st_log "$log" "fail $name"; sleep 3; return 3; }
    else
        CAMEL_TOKEN_QUIET=1 take "$want" > /dev/null 2>&1 || { st_log "$log" "fail $name"; return 3; }
    fi
    count_held
    st_log "$log" "start $name $want $HELD_N"
    while [ "$(st_starts "$log")" -lt "$gate" ] && [ "$i" -lt 300 ]; do sleep 0.1; i=$((i + 1)); done
    [ "${ST_HOLD:-0}" = 0 ] || sleep "$ST_HOLD"
    st_log "$log" "end $name $want"
}

# The old taker, kept only as the negative control: one token per pass, holding what it has while it
# waits for the rest. `take_old WANT BARRIER` takes one token, then waits until two takers (this one
# and its twin) each hold one -- the situation two large takers reach by chance and this makes
# certain -- and then keeps going one token a pass, never giving anything back. Nothing is left for
# either to finish with, so it waits out (returns 6) instead of running.
take_old() {
    local want="$1" barrier="$2" n fd got=0 held=' ' t0 i=0
    prepare
    now_ms; t0=$NOW_MS
    while [ "$got" -lt "$want" ]; do
        n=1
        while [ "$n" -le "$POOL_SIZE" ]; do
            case "$held" in *" $n "*) n=$((n + 1)); continue ;; esac
            fd=$((20 + n))
            eval "exec $fd>\"$(token_path "$n")\""
            if flock -n "$fd"; then held="$held$n "; got=$((got + 1)); break; fi
            eval "exec $fd>&-"
            n=$((n + 1))
        done
        if [ "$got" -eq 1 ] && [ ! -e "$barrier.$$" ]; then
            : > "$barrier.$$"
            while [ "$(ls "$barrier".* 2> /dev/null | wc -l)" -lt 2 ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
        fi
        [ "$got" -ge "$want" ] && break
        now_ms
        [ $((NOW_MS - t0)) -lt $((WAIT_S * 1000)) ] || return 6
        sleep 0.1
    done
    return 0
}

# st_stream LOG STOP [PAUSE]: a continuous stream of one-token takers: take one, log it, hold it a moment,
# give it back, and again, until STOP exists. With PAUSE given, the stream stands still while that file
# exists: see check 15 for why a check wants a stream that can be held still. The deadline is a cap, not a
# wait: a stream whose stop file is never written must end on its own, because a taker left running holds a
# token for as long as it runs and nothing outside will end it.
st_stream() {
    local log="$1" stop="$2" pause="${3:-}" deadline
    deadline=$((SECONDS + ${ST_MAX_S:-600}))
    WAIT_S="${ST_WAIT:-120}"
    set_class test
    while [ ! -e "$stop" ] && [ "$SECONDS" -lt "$deadline" ]; do
        if [ -n "$pause" ] && [ -e "$pause" ]; then sleep 0.1; continue; fi
        CAMEL_TOKEN_QUIET=1 take 1 > /dev/null 2>&1 || { st_log "$log" "fail stream"; return 3; }
        st_log "$log" "start stream 1 0"
        sleep 0.15
        release_held
    done
}

# st_pool N: the pool the next check runs on, for this process and for the scripts it starts, empty of
# tickets and of the funnel markers of the check before it. The pool files of a larger size are made on
# the spot.
st_pool() {
    POOL_SIZE="$1"
    export CAMEL_TOKENS="$1"
    # The pool is a directory of its own: the checks before a serve check leave holders behind on
    # purpose (a lease that was asked to keep its tokens), and a token one of them still holds would
    # make the next check wait for a token rather than for what it is testing. A fresh directory says
    # "this check's pool" without depending on which check ran before it.
    TOKEN_DIR="$(mktemp -d)/pool"
    export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    mkdir -p "$TOKEN_DIR"
    prepare
}

# st_wait_tickets N: wait until N tickets are queued; the limit says they never were.
st_wait_tickets() {
    local i=0 k f
    while [ "$i" -lt 300 ]; do
        k=0
        for f in "$TOKEN_DIR/queue"/t-*; do [ -e "$f" ] && k=$((k + 1)); done
        [ "$k" -ge "$1" ] && return 0
        i=$((i + 1))
        sleep 0.1
    done
    return 1
}

# st_order LOG: the workers in the order they started, one line.
st_order() { awk '$1 == "start" { printf "%s ", $2 }' "$1"; }

# settle PATTERN: poll `show` into OUT until it contains PATTERN. The limit says the pool never got
# there; the caller's check then reports what it did see.
settle() {
    local i=0
    while :; do
        out=$(show)
        case "$out" in *"$1"*) return 0 ;; esac
        i=$((i + 1))
        [ "$i" -lt 300 ] || return 1
        sleep 0.1
    done
}

# two_takers_log LOG WANT TAKER: two takers of WANT tokens at once, joined; the evidence is in LOG.
two_takers_log() {
    local log="$1" want="$2" taker="$3" pids='' p k
    : > "$log"; rm -f "$log".barrier.*
    for k in 1 2; do
        ( ST_HOLD=1 st_worker "$log" "t$k" "$want" "$taker" 0 ) &
        pids="$pids $!"
    done
    for p in $pids; do wait "$p" || true; done
}

self_test() {

    local root bad=0 out
    root=$(mktemp -d)
    # A host home of its own, so this test is a pool of its own: the serve readings below start real
    # serves, and one of them would otherwise be the host's serve (D-1204-58: only the installed copy
    # may be that, and this is a checkout's copy).
    export CAMEL_HOST_HOME="$root/host-home"
    HOST_HOME="$root/host-home"
    SERVE_LOCK="$HOST_HOME/tokens/serve.lock"
    # The size is resolved once, at start, so the test sets the variable it was resolved into rather
    # than hoping an environment prefix on a function call changes it.
    export CAMEL_TOKEN_DIR="$root/pool"
    # And the same value for this process: `TOKEN_DIR` was resolved from the environment when the
    # script started, so exporting it for children is not enough -- the checks below run in this
    # process, and they were reading the live pool beside every other lane.
    TOKEN_DIR="$root/pool"
    export CAMEL_LANE=selftest
    # The self-test judges the queue and the locks, never this host's load: the checks below run on
    # whatever machine is at hand, and a busy build host would turn every take here into a refusal.
    # Exported, not only set: the workers it starts are new shells, and they read the environment.
    LOAD_MAX=0
    export CAMEL_TOKEN_LOAD_MAX=0
    # Nor does the seat's reserve: these checks run on pools of three, where the default reserve is one
    # token, and a check about the queue is not a check about how a machine shares its pool. The check
    # about the reserve sets its own, and the one about the defaults leaves them alone on purpose.
    FUNNEL_RESERVE=0
    export CAMEL_TOKEN_FUNNEL_RESERVE=0
    # The share is pinned one short of the pool the checks below use: a holder of two tokens is then at the
    # share, which is the line those checks read. Written as the pool less one rather than as a number: a
    # literal would go stale the day the pool size here changes, and fail a check about something else.
    POOL_SIZE=3
    FUNNEL_SHARE_ENV=$((POOL_SIZE - 1))
    export CAMEL_TOKEN_FUNNEL_SHARE="$FUNNEL_SHARE_ENV"
    # No cap on a build here: the biggest pool used below is no bigger than this, so the limit never binds
    # and no check that is not about the limit is narrowed by it.
    BUILD_MAX=$POOL_SIZE
    export CAMEL_TOKEN_BUILD_MAX="$BUILD_MAX"
    export CAMEL_TOKENS=3
    # The test measures its own pool, so a cover it inherited does not apply to it: run inside a plan
    # run (as a case is), CAMEL_TOKENS_COVERED=1 would make every take below take nothing and every
    # check below read an empty pool.
    unset CAMEL_TOKENS_COVERED CAMEL_TOKENS_HELD
    # Nor does the class or the aging step it inherited: the order checks below set their own.
    unset CAMEL_TOKEN_CLASS CAMEL_TOKEN_AGE_S
    set_class test
    AGE_S=300
    local checks=17

    # Where the seconds went, when a run asks: each block below prints the time since the previous
    # one. Off by default, so the reading of a normal run is the checks and nothing else.
    st_tick() {
        [ "${ST_SELFTEST_TRACE:-0}" = '1' ] || return 0
        local now=${EPOCHREALTIME/./}
        if [ -n "${st_last:-}" ]; then
            printf '    [t] %6d ms  %s\n' "$(( (now - st_last) / 1000 ))" "${1:-}"
        fi
        st_last=$now
    }
    st_tick start

    st_tick '1. three tokens exist and none is held'
    # 1. three tokens exist and none is held
    out=$(show)
    case "$out" in
        *'free=3 held=0'*) echo 'ok    a pool of three starts with three free' ;;
        *) echo "FAIL  a pool of three starts with three free: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '2. four tokens from a pool of three is'
    # 2. four tokens from a pool of three is cut to the pool, and says so: a width above the pool is a
    # request the machine cannot meet, and the run has to be able to see that its width was cut rather
    # than read a sentence where a number belongs. What is checked is both halves -- the line, and that
    # the take itself went on at the pool's own width instead of failing.
    cut=$( take 4 2>&1 >/dev/null )
    if [ "${cut#*width 4 > pool 3: using 3}" = "$cut" ]; then
        echo "FAIL  taking four from a pool of three said nothing about the cut: '$cut'"; bad=$((bad + 1))
    else
        echo 'ok    taking four from a pool of three is cut to three, and the cut is said'
    fi

    st_tick '3. a holder keeps its tokens and a sec'
    # 3. a holder keeps its tokens and a second run cannot take them
    ( take 2 >/dev/null; exec sleep 30 ) &
    holder=$!
    settle 'free=1 held=2'
    case "$out" in
        *'free=1 held=2'*) echo 'ok    two held leaves one free' ;;
        *) echo "FAIL  two held leaves one free: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '4. the tokens come back when the holde'
    # 4. the tokens come back when the holder dies -- the property the whole design is for
    kill -9 "$holder" 2>/dev/null
    wait "$holder" 2>/dev/null
    settle 'free=3 held=0'
    case "$out" in
        *'free=3 held=0'*) echo 'ok    a killed holder returns its tokens without a cleanup pass' ;;
        *) echo "FAIL  a killed holder returns its tokens: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '5. run gives them back when the comman'
    # 5. run gives them back when the command ends
    "$0" run 2 -- true >/dev/null
    out=$(show)
    case "$out" in
        *'free=3 held=0'*) echo 'ok    run gives its tokens back when the command ends' ;;
        *) echo "FAIL  run gives its tokens back: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '7. a token survives one more exec laye'
    # 7. a token survives one more exec layer. This is the failure that makes a pool look full and
    # behave leaky: if the descriptor is closed when the worker replaces its shell, `take` reports a
    # token it does not hold, the pool over-subscribes, and the reading looks exactly like a quiet
    # pool. Measured by asking the pool from inside the worker: two of three free, one held.
    out=$("$0" run 1 -- "$0" show)
    case "$out" in
        *'free=2 held=1'*) echo 'ok    a token survives the worker being exec-ed, and the pool still shows it held' ;;
        *) echo "FAIL  a token survives an exec layer: $out"; bad=$((bad + 1)) ;;
    esac
    st_tick '8. four takers on a pool of two run tw'
    # 8. four takers on a pool of two run two at a time. Waiting on the first token while the second
    # is free would make a pool of twenty-four run one thing at a time, which is the old defect from
    # the other side. Each worker holds until a second one has started, so a taker that serialises
    # the pool never sees a neighbour start and the log shows one open worker at a time; the liveness
    # bound only keeps that case from hanging.
    POOL_SIZE=2; prepare
    log=$(mktemp); : > "$log"
    pids=''
    for i in 1 2 3 4; do ( st_worker "$log" "w$i" 1 new 2 ) & pids="$pids $!"; done
    for p in $pids; do wait "$p" || true; done
    eval "$(st_summary "$log")"
    if [ "$starts" -eq 4 ] && [ "$ends" -eq 4 ] && [ "$fails" -eq 0 ] && [ "$maxtokens" -eq 2 ] && [ "$maxheld" -le 2 ]; then
        echo 'ok    four takers on a pool of two run two at a time'
    else
        echo "FAIL  four takers on a pool of two: $(st_summary "$log") (needs starts=4 ends=4 fails=0 maxtokens=2 maxheld<=2)"
        bad=$((bad + 1))
    fi
    rm -f "$log" "$log.lock"
    POOL_SIZE=3; prepare
    st_tick '6. a size that is not a number is refu'
    # 6. a size that is not a number is refused rather than read as a pool of zero
    if CAMEL_TOKENS=many "$0" show >/dev/null 2>&1; then
        echo 'FAIL  a pool size of "many" was accepted'; bad=$((bad + 1))
    else
        echo 'ok    a pool size that is not a number is refused'
    fi
    st_tick '9. the peak is a reading, not a zero. '
    # 9. the peak is a reading, not a zero. Three tokens held at once must leave the mark at three
    #    even after they are all back: that is the number `tokensPeak` reports, and a pool that never
    #    records it is a pool nobody can tell from an unused one. It starts from an idle pool: a
    #    worker of check 8 still holding a token would let the holder below take two at a pass and
    #    give them back, so the mark would read two however the peak is recorded.
    settle 'free=3 held=0' || { echo "FAIL  the pool did not go idle after the four takers: $out"; bad=$((bad + 1)); }
    ( take 3 >/dev/null; exec sleep 20 ) &
    holder2=$!
    settle 'peak=3'
    case "$out" in
        *'peak=3'*) echo 'ok    the peak records three held at once' ;;
        *) echo "FAIL  the peak did not record three: $out"; bad=$((bad + 1)) ;;
    esac
    kill -9 "$holder2" 2>/dev/null
    wait "$holder2" 2>/dev/null
    settle 'free=3 held=0 peak=3'
    case "$out" in
        *'free=3 held=0 peak=3'*) echo 'ok    the peak stays at three after every token is back' ;;
        *) echo "FAIL  the peak did not stay: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '10. a wait that runs out is its own an'
    # 10. a wait that runs out is its own answer: 6, not 2 (a refusal) and not 1 (a red reading)
    ( take 3 >/dev/null; exec sleep 20 ) &
    holder3=$!
    settle 'free=0 held=3'
    ( WAIT_S=2; take 1 >/dev/null 2>&1 )
    rc=$?
    if [ "$rc" -eq 6 ]; then
        echo 'ok    a wait that runs out exits 6'
    else
        echo "FAIL  a wait that runs out exited $rc, not 6"; bad=$((bad + 1))
    fi
    kill -9 "$holder3" 2>/dev/null
    wait "$holder3" 2>/dev/null

    st_tick '11. the report file carries the wait p'
    # 11. the report file carries the wait per take, which is what `tokenWaitSeconds` is summed from
    report=$(mktemp)
    CAMEL_TOKEN_REPORT="$report" "$0" run 1 -- true >/dev/null 2>&1
    n=$(wc -l < "$report")
    first=$(head -1 "$report")
    case "$n:$first" in
        1:*[0-9]) echo "ok    the report records one take: $first" ;;
        *) echo "FAIL  the report has '$n' line(s): $first"; bad=$((bad + 1)) ;;
    esac
    rm -f "$report"

    st_tick '12. a build gets what is free, not wha'
    # 12. a build gets what is free, not what it asked for: with two of three held, asking for three
    # takes one, and the width the command sees is the one it got. A build that waits for its full
    # width while a token sits free is the queue this verb exists to remove.
    ( take 2 >/dev/null; exec sleep 30 ) &
    holder4=$!
    settle 'free=1 held=2'
    width=$("$0" take-up-to 3 -- true 2>/dev/null | sed -n 's/^HOST_BUILD_JOBS=//p' | tail -1)
    seen=$("$0" take-up-to 3 -- sh -c 'printf "width-in-cmd=%s\n" "$CAMEL_TOKENS_HELD"' 2>/dev/null | sed -n 's/^width-in-cmd=//p' | tail -1)
    case "$width:$seen" in
        1:1) echo 'ok    take-up-to takes the one token that is free rather than waiting for three' ;;
        *) echo "FAIL  take-up-to reported width '$width' and the command saw '$seen', not 1 and 1"; bad=$((bad + 1)) ;;
    esac
    kill -9 "$holder4" 2>/dev/null
    wait "$holder4" 2>/dev/null

    st_tick '12b. inside a covering token nothing i'
    # 12b. inside a covering token nothing is taken: with every token held, a nested take returns at
    # once and a nested take-up-to runs at the covering token's width instead of waiting for the pool
    # (the width is CAMEL_TOKENS_HELD; the plan's CAMEL_JOBS, set beside it, is not the case's width).
    # The cover is real: this shell takes the third token, so the claim is a token an
    # ancestor holds -- which is what a covered run can check for itself.
    ( take 2 >/dev/null; exec sleep 30 ) &
    holder5=$!
    take 1 >/dev/null
    settle 'free=0 held=3'
    CAMEL_TOKENS_COVERED=1 timeout 20 "$0" run 3 -- true >/dev/null 2>&1
    rc=$?
    nested=$(CAMEL_TOKENS_COVERED=1 CAMEL_TOKENS_HELD=2 CAMEL_JOBS=9 timeout 20 "$0" take-up-to 3 -- sh -c 'printf "w=%s\n" "$CAMEL_TOKENS_HELD"' 2>/dev/null | sed -n 's/^w=//p' | tail -1)
    release_held
    if [ "$rc" -eq 0 ] && [ "$nested" = 2 ]; then
        echo 'ok    under a covering token a nested take finishes at once on a full pool, and take-up-to reports the token'"'"'s width'
    else
        echo "FAIL  nested takers under CAMEL_TOKENS_COVERED: run exit $rc, take-up-to width '$nested' (needs 0 and 2)"; bad=$((bad + 1))
    fi
    kill -9 "$holder5" 2>/dev/null
    wait "$holder5" 2>/dev/null

    st_tick '12c. a cases command starts inside it'
    # 12c. a case's command starts inside its token: run-quiet covers it at a width of one (so a sweep
    # under it takes nothing more), writes the readiness byte to the descriptor named for it and closes
    # that descriptor before the command starts, and says nothing on stdout while it takes the token.
    checks=$((checks + 1))
    ready_file=$(mktemp)
    out=$(CAMEL_CASE_READY_FD=7 "$0" run-quiet -- sh -c 'echo "c=$CAMEL_TOKENS_COVERED h=$CAMEL_TOKENS_HELD v=${CAMEL_CASE_READY_FD:-unset}"; if [ -e /proc/$$/fd/7 ]; then echo fd7=open; else echo fd7=closed; fi' 7>"$ready_file" 2>/dev/null)
    bytes=$(wc -c < "$ready_file" | tr -d ' ')
    rm -f "$ready_file"
    case "$bytes:$out" in
        "1:c=1 h=1 v=unset"*"fd7=closed") echo 'ok    run-quiet signals readiness once, closes the descriptor, and runs the command covered at width one' ;;
        *) echo "FAIL  run-quiet: $bytes readiness byte(s), command saw: $out"; bad=$((bad + 1)) ;;
    esac

    st_tick '12d. a cover that is claimed and not real'
    # 12d. `COVERED=1` is a claim, not a credential. With no ancestor holding a token, a
    # run-quiet takes its own token (and says why) instead of running "covered" outside the pool.
    out=$(CAMEL_TOKENS_COVERED=1 "$0" run-quiet -- sh -c 'ls -l /proc/$$/fd | grep -c "token-"' 2> "$root/claim.err")
    claimed=$(tr '\n' ' ' < "$root/claim.err" 2>/dev/null)
    case "$out" in
        0) echo "FAIL  a claimed cover with no holder behind it ran with no token"; bad=$((bad + 1)) ;;
        *) case "$claimed" in
               *'COVERED was claimed and is not true'*)
                   echo "ok    a claimed cover with no holder behind it takes its own token ($out lock(s)) and says so" ;;
               *) echo "FAIL  a false cover did not say why: '$claimed'"; bad=$((bad + 1)) ;;
           esac ;;
    esac
    checks=$((checks + 1))

    st_tick '12e. a cover that is real is believed'
    # 12e. And a real one is believed: this shell holds a token, the take beneath it returns at once on a
    # request larger than the pool, taking nothing.
    take 1 >/dev/null
    out=$(CAMEL_TOKENS_COVERED=1 "$0" take 5 2>&1)
    rc=$?
    release_held
    case "$rc:$out" in
        0:*'covered by token'*) echo "ok    a cover whose holder exists is believed: $out" ;;
        *) echo "FAIL  a real cover was not believed: rc=$rc out='$out'"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))

    st_tick '13. two takers that each want more tha'
    # 13. two takers that each want more than half of the pool both finish, one after the other.
    # Each takes two of three and holds them; taking one token at a time and waiting for the second
    # would leave each holding one and waiting on the other. The verdict is the log: both started and
    # finished, never two open at once (two and two do not fit in three), each saw exactly its own two
    # held, and the pool's held count never passed the pool. (The count a worker sees may include
    # the tokens the other one is reserving while it waits to be the one that runs, so it is bounded
    # by the pool and not compared with the worker's own width.)
    log=$(mktemp)
    ST_WAIT=120 two_takers_log "$log" 2 new
    eval "$(st_summary "$log")"
    peak_of
    if [ "$starts" -eq 2 ] && [ "$ends" -eq 2 ] && [ "$fails" -eq 0 ] && [ "$maxopen" -eq 1 ]         && [ "$maxheld" -le "$POOL_SIZE" ] && [ "$PEAK_N" -le "$POOL_SIZE" ]; then
        echo 'ok    two takers that each want two of three both finish, one after the other'
    else
        echo "FAIL  two takers of two on a pool of three: $(st_summary "$log"), peak $PEAK_N"
        bad=$((bad + 1))
    fi
    rm -f "$log" "$log.lock"

    st_tick '14. the negative control: the same two'
    # 14. the negative control: the same two-large-takers check, run against the old taker (one token
    # per pass, holding while it waits, each holding one before either asks for a second). It must
    # fail, and by waiting out -- a taker that never got its tokens -- not by a comparison of times.
    # Both want all three, which is what makes the two certain to meet each other's holds.
    log=$(mktemp)
    ST_WAIT=4 two_takers_log "$log" 3 old
    eval "$(st_summary "$log")"
    if [ "$fails" -ge 1 ] && ! { [ "$starts" -eq 2 ] && [ "$ends" -eq 2 ] && [ "$maxopen" -eq 1 ]; }; then
        echo "ok    the old taker fails the two-large-takers check by waiting out ($(st_summary "$log"))"
    else
        echo "FAIL  the old taker passed the two-large-takers check: $(st_summary "$log")"
        bad=$((bad + 1))
    fi
    rm -f "$log" "$log.lock" "$log".barrier.*

    # The checks from here judge the queue. Each reads what the workers wrote (the order they
    # started in, whether they finished) and never how long anything took; waiting happens only
    # where a check needs a ticket to have aged, and it says so.

    st_tick '15. a wide request finishes while a co'
    # 15. a wide request finishes while a continuous stream of one-token takers runs. Ten streams on a
    # pool of twelve keep it nearly full; the request is for eight, and the pool hands a width over whole
    # or not at all, so the eight have to be free at one instant. A stream that never stops taking cannot
    # be relied on to leave that instant: ten takers that each hold one token between their take and their
    # give-back leave eight free only by arrangement. The fixture therefore makes the instant instead of
    # hoping for it -- the streams are held still for a moment (the pause file), the request is made in
    # that moment, and the streams resume after it -- and the check reads what the log must show: the
    # request started and ended. The wait is a liveness cap, ten times the ~1 s the pause needs to let the
    # streamers give back what they hold; reaching it would mean the request was not served at all.
    st_pool 12
    log=$(mktemp); : > "$log"; : > "$log.s"
    stop="$root/stop-wide"; pause="$root/pause-wide"; rm -f "$stop" "$pause"
    spids=''
    for i in 1 2 3 4 5 6 7 8 9 10; do ( ST_WAIT=120 st_stream "$log.s" "$stop" "$pause" ) & spids="$spids $!"; done
    i=0
    while [ "$(st_starts "$log.s")" -lt 10 ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    : > "$pause"
    # The streamers hold a token for 0.15 s between take and give-back; two seconds is the moment the
    # fixture asked for, and the request for eight is made inside it.
    sleep 2
    ( ST_WAIT=60 st_worker "$log" w8 8 new 0 ) &
    wide=$!
    wait "$wide" || true
    rm -f "$pause"
    : > "$stop"
    for p in $spids; do wait "$p" || true; done
    eval "$(st_summary "$log")"
    if [ "$starts" -eq 1 ] && [ "$ends" -eq 1 ] && [ "$fails" -eq 0 ]; then
        echo 'ok    a request for eight finishes while a stream of one-token takers runs (made in the pause the fixture holds)'
    else
        echo "FAIL  a request for eight against a stream of one-token takers, in the pause the fixture holds: $(st_summary "$log")"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock" "$log.s" "$log.s.lock" "$stop" "$pause"

    st_tick '16. a funnel waiter that arrives after'
    # 16. a funnel waiter that arrives after three test waiters is served before them, and the test
    # waiters keep their own order. Each wants the whole pool, so they are served one at a time and
    # the order of the start lines is the order of service.
    st_pool 2
    log=$(mktemp); : > "$log"
    ( take 2 > /dev/null; exec sleep 60 ) &
    holder=$!
    settle 'free=0 held=2'
    pids=''
    j=0
    for k in t1 t2 t3; do
        ( ST_CLASS=test ST_WAIT=60 st_worker "$log" "$k" 2 new 0 ) &
        pids="$pids $!"
        j=$((j + 1)); st_wait_tickets "$j"
    done
    ( ST_CLASS=funnel ST_WAIT=60 st_worker "$log" F 2 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 4
    kill -9 "$holder" 2> /dev/null
    wait "$holder" 2> /dev/null
    for p in $pids; do wait "$p" || true; done
    eval "$(st_summary "$log")"
    order=$(st_order "$log")
    # The reading is about the seat: the funnel waiter is served before the three test waiters, which is
    # what makes the seat's measurement not wait on the machine's other runs. The order *among* the three
    # is not a judgement and is not asserted: a free token is taken by a waiter before the queue order is
    # read (holding a token nobody uses is the thing that stalls a pool), so which of three identical
    # requests wakes first decides which of them starts. Measured: the tail order came back t1 t3 t2 in
    # one run and t1 t2 t3 in others, with the funnel first in both. So the test compares the first name
    # and the set of the rest, not the line.
    first=${order%% *}
    rest=$(printf '%s\n' "${order#* }" | tr ' ' '\n' | sed '/^$/d' | sort | tr '\n' ' ')
    if [ "$first" = 'F' ] && [ "$rest" = 't1 t2 t3 ' ] && [ "$ends" -eq 4 ] && [ "$fails" -eq 0 ]; then
        echo "ok    a funnel waiter that arrived last is served before three test waiters (order '$order')"
    else
        echo "FAIL  a funnel waiter behind three test waiters: order '$order' (needs F first, then t1 t2 t3 in any order), $(st_summary "$log")"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '17. a ticket whose holder was killed d'
    # 17. a ticket whose holder was killed does not block the queue. The first waiter is a process of
    # its own so that it can be killed; the second is behind it and must be served once it is gone.
    st_pool 2
    log=$(mktemp); : > "$log"
    ( take 2 > /dev/null; exec sleep 60 ) &
    holder=$!
    settle 'free=0 held=2'
    "$0" run 2 -- true > /dev/null 2>&1 &
    victim=$!
    st_wait_tickets 1
    ( ST_WAIT=60 st_worker "$log" B 2 new 0 ) &
    behind=$!
    st_wait_tickets 2
    kill -9 "$victim" 2> /dev/null
    wait "$victim" 2> /dev/null
    kill -9 "$holder" 2> /dev/null
    wait "$holder" 2> /dev/null
    wait "$behind" || true
    left=0
    for f in "$TOKEN_DIR/queue"/t-*; do [ -e "$f" ] && left=$((left + 1)); done
    order=$(st_order "$log")
    if [ "$order" = 'B ' ] && [ "$left" -eq 0 ]; then
        echo 'ok    a waiter that was killed in the queue is passed over and its ticket is removed'
    else
        echo "FAIL  a killed waiter in the queue: order '$order' (needs 'B '), $left ticket(s) left"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '18. a batch waiter is served in the en'
    # 18. a batch waiter is served in the end: after it has waited long enough (the aging step is one
    # second here, and the check waits four) it sorts ahead of test waiters that arrived later, which
    # it would sort behind for ever without aging. The wait is what the check is about; the verdict
    # is still the order the workers started in.
    st_pool 1
    AGE_S=1
    log=$(mktemp); : > "$log"
    ( take 1 > /dev/null; exec sleep 60 ) &
    holder=$!
    settle 'free=0 held=1'
    ( ST_CLASS=batch ST_WAIT=60 st_worker "$log" B 1 new 0 ) &
    pids="$!"
    st_wait_tickets 1
    sleep 4
    ( ST_CLASS=test ST_WAIT=60 st_worker "$log" T1 1 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 2
    ( ST_CLASS=test ST_WAIT=60 st_worker "$log" T2 1 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 3
    kill -9 "$holder" 2> /dev/null
    wait "$holder" 2> /dev/null
    for p in $pids; do wait "$p" || true; done
    AGE_S=300
    order=$(st_order "$log")
    if [ "$order" = 'B T1 T2 ' ]; then
        echo 'ok    a batch waiter that has aged is served ahead of test waiters that arrived after it'
    else
        echo "FAIL  an aged batch waiter: order '$order' (needs 'B T1 T2 ')"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '18a. aging stops at build: a test wait'
    # 18a. aging stops at build: a test waiter that has waited more than two aging steps (one second
    # each here, four waited) is still served after a funnel waiter that arrived later. Were it to age
    # into funnel it would tie with the funnel waiter and win by arrival.
    st_pool 1
    AGE_S=1
    log=$(mktemp); : > "$log"
    ( take 1 > /dev/null; exec sleep 60 ) &
    holder=$!
    settle 'free=0 held=1'
    ( ST_CLASS=test ST_WAIT=60 st_worker "$log" T 1 new 0 ) &
    pids="$!"
    st_wait_tickets 1
    sleep 4
    ( ST_CLASS=funnel ST_WAIT=60 st_worker "$log" F 1 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 2
    out=$(show)
    kill -9 "$holder" 2> /dev/null
    wait "$holder" 2> /dev/null
    for p in $pids; do wait "$p" || true; done
    AGE_S=300
    order=$(st_order "$log")
    case "$out" in *'class=test effective=build'*) eff_ok=1 ;; *) eff_ok=0 ;; esac
    if [ "$order" = 'F T ' ] && [ "$eff_ok" = 1 ]; then
        echo 'ok    a test waiter that has aged past two steps is still served after a funnel waiter that arrived later'
    else
        echo "FAIL  an aged test waiter against a late funnel waiter: order '$order' (needs 'F T '), effective build shown: $eff_ok"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '18b. the funnel share: with funnel hol'
    # 18b. the funnel share: with funnel holders at or above the share (two of three tokens here, and the
    # share is the pool's own half -- one token on three), a funnel waiter orders as build and no longer
    # jumps a build waiter that arrived before it; the test waiter that arrived first still comes last.
    # `show` states the count, and the count it is asked for is the one this pool's size gives.
    st_pool 3
    log=$(mktemp); : > "$log"
    ( set_class funnel; take 2 > /dev/null; exec sleep 60 ) &
    holder=$!
    ( take 1 > /dev/null; exec sleep 60 ) &
    holder2=$!
    settle 'free=0 held=3'
    pids=''
    ( ST_CLASS=test ST_WAIT=60 st_worker "$log" T 1 new 0 ) &
    pids="$!"
    st_wait_tickets 1
    ( ST_CLASS=build ST_WAIT=60 st_worker "$log" B 1 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 2
    ( ST_CLASS=funnel ST_WAIT=60 st_worker "$log" F 1 new 0 ) &
    pids="$pids $!"
    st_wait_tickets 3
    out=$(show)
    kill -9 "$holder2" 2> /dev/null
    wait "$holder2" 2> /dev/null
    for p in $pids; do wait "$p" || true; done
    kill -9 "$holder" 2> /dev/null
    wait "$holder" 2> /dev/null
    order=$(st_order "$log")
    case "$out" in *"funnel holders: 2 of share $FUNNEL_SHARE_ENV"*'class=funnel effective=build'*) shown=1 ;; *) shown=0 ;; esac
    if [ "$order" = 'B F T ' ] && [ "$shown" = 1 ]; then
        echo 'ok    with funnel holders at the share a funnel waiter orders as build, and show says so'
    else
        echo "FAIL  funnel share: order '$order' (needs 'B F T '), show states the share: $shown"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '19. two requests for fourteen of twent'
    # 19. two requests for fourteen of twenty-four tokens both finish, one after the other: neither
    # can be satisfied while the other holds its share, so a pair that each kept part of it would
    # wait on each other.
    st_pool 24
    log=$(mktemp)
    # The capacity is handed in as an idle host for this check: it asks whether a pair of large takers
    # that cannot both fit resolves one after the other, and the machine at hand may be carrying other
    # lanes' work. What the capacity does with a busy host is the business of its own checks below.
    saved_load=${CAMEL_TOKEN_LOAD_NOW:-}
    export CAMEL_TOKEN_LOAD_NOW=0.00
    ST_WAIT=120 two_takers_log "$log" 14 new
    if [ -n "$saved_load" ]; then export CAMEL_TOKEN_LOAD_NOW="$saved_load"; else unset CAMEL_TOKEN_LOAD_NOW; fi
    eval "$(st_summary "$log")"
    if [ "$starts" -eq 2 ] && [ "$ends" -eq 2 ] && [ "$fails" -eq 0 ] && [ "$maxopen" -eq 1 ]; then
        echo 'ok    two requests for fourteen of twenty-four tokens both finish'
    else
        echo "FAIL  two requests for fourteen of twenty-four: $(st_summary "$log")"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock"

    st_tick '20. the fast path: with nobody waiting'
    # 20. the fast path: with nobody waiting a take is served at once and never registers. A
    # registration draws a number from the counter, so the counter file not existing afterwards is
    # the evidence; a leftover ticket that nobody holds counts as nobody waiting and is removed.
    st_pool 3
    q="$TOKEN_DIR/queue"
    printf 'test 1 0 1 gone\n' > "$q/t-0000000099"
    rm -f "$q/seq"
    ( CAMEL_TOKEN_QUIET=1 take 1 > /dev/null 2>&1 )
    rc=$?
    if [ "$rc" -eq 0 ] && [ ! -e "$q/seq" ] && [ ! -e "$q/t-0000000099" ]; then
        echo 'ok    with nobody waiting a take is served at once, without a ticket'
    else
        echo "FAIL  the fast path: exit $rc, counter present: $([ -e "$q/seq" ] && echo yes || echo no), dead ticket present: $([ -e "$q/t-0000000099" ] && echo yes || echo no)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21. serve is a lease. It holds the fir'
    # 21. serve is a lease. It holds the first token, grows by what is free without waiting, counts the
    # pool for the caller, gives back what it is told to, and leaves nothing held when it ends. A pool of
    # four with another process holding one: the lease takes the first token, a grow of five takes the two
    # that are free and no more, a drop of two gives two back, and the state says so each time.
    st_pool 4
    ( take 1; exec sleep 60 ) >/dev/null 2>&1 &
    other=$!
    sleep 1
    coproc SRV { exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    echo 'grow 5' >&"$srv_in"; read -r -t 20 lg <&"$srv_out"
    echo state >&"$srv_in"; read -r -t 20 ls1 <&"$srv_out"
    echo 'drop 2' >&"$srv_in"; read -r -t 20 ld <&"$srv_out"
    free_dropped=$(st_free_count)
    echo state >&"$srv_in"; read -r -t 20 ls2 <&"$srv_out"
    echo quit >&"$srv_in"
    wait "$SRV_PID" 2>/dev/null || true
    free_after=$(st_free_count)
    kill "$other" 2>/dev/null; wait "$other" 2>/dev/null || true
    set -- $lh; hn=${2:-}
    if [ "$l0" = ready ] && [ "$hn" = 1 ] && [ "$lg" = 'held 3' ] && [ "$ld" = 'held 1' ] && [ "$free_dropped" = 2 ] && [ "$free_after" = 3 ] \
        && [ "$ls1" = 'state 3 0 0 2 4' ] && [ "$ls2" = 'state 1 2 0 2 4' ]; then
        echo 'ok    serve holds one token, grows by what is free and no more, counts the pool, gives back, and frees all when it ends'
    else
        echo "FAIL  serve lease: ready='$l0' hold='$lh' grow='$lg' state='$ls1' drop='$ld' free_dropped=$free_dropped state2='$ls2' free_after=$free_after"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21b. a lease does not grow past a take'
    # 21b. a lease does not grow past a taker that is waiting. A ticket held by a live process stands in the
    # queue while a token is free: the state counts it, a grow takes nothing, and once its holder is gone
    # (a dead ticket is nobody waiting) the same grow takes the token.
    st_pool 3
    coproc SRV { exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    q="$TOKEN_DIR/queue"
    printf 'test 1 %s %s fake
' "$(( $(date +%s) * 1000 ))" "$$" > "$q/t-0000000050"
    # The ticket's holder is `exec`-ed: a ticket whose lock is held by a `sleep` child of a killed shell is
    # a ticket nobody owns that still reads as alive, and a grow behind it takes nothing for ever.
    ( exec 9< "$q/t-0000000050"; flock -x 9; exec sleep 20 ) &
    ticket=$!
    sleep 1
    echo state >&"$srv_in"; read -r -t 20 ls1 <&"$srv_out"
    echo 'grow 1' >&"$srv_in"; read -r -t 20 lg1 <&"$srv_out"
    kill "$ticket" 2>/dev/null; wait "$ticket" 2>/dev/null || true
    sleep 0.3
    echo 'grow 1' >&"$srv_in"; read -r -t 20 lg2 <&"$srv_out"
    echo quit >&"$srv_in"
    wait "$SRV_PID" 2>/dev/null || true
    if [ "$ls1" = 'state 1 2 1 1 3' ] && [ "$lg1" = 'held 1' ] && [ "$lg2" = 'held 2' ]; then
        echo 'ok    serve reports a waiting taker in its state, does not grow past it, and grows once it is gone'
    else
        echo "FAIL  serve queue: state='$ls1' grow='$lg1' then '$lg2'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21c. a killed lease returns every toke'
    # 21c. a killed lease returns every token: the kernel releases the locks with the process.
    st_pool 3
    coproc SRV { exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    echo 'grow 5' >&"$srv_in"; read -r -t 20 lg <&"$srv_out"
    held_before=$(st_free_count)
    kill -9 "$SRV_PID" 2>/dev/null
    wait "$SRV_PID" 2>/dev/null || true
    free_after=$(st_free_count)
    if [ "$lg" = 'held 3' ] && [ "$held_before" = 0 ] && [ "$free_after" = 3 ]; then
        echo 'ok    a killed lease returns every token without a cleanup pass'
    else
        echo "FAIL  killed lease: grow='$lg' free_before=$held_before free_after=$free_after"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21c2. a lease asks for its whole width'
    # 21c2. a lease asks for its whole width in one line and is served all of it: `hold 2` on an empty pool
    # of three answers `held 2`, and the census counts two held by this lease and one free. This is the
    # unit a run takes -- its `--jobs` in cores -- rather than a first token and growth into the rest.
    st_pool 3
    coproc SRV { exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo 'hold 2' >&"$srv_in"; read -r -t 20 l2 <&"$srv_out"
    echo state >&"$srv_in"; read -r -t 20 ls1 <&"$srv_out"
    echo quit >&"$srv_in"
    wait "$SRV_PID" 2>/dev/null || true
    set -- $l2; hn=${2:-}
    if [ "$l0" = ready ] && [ "$hn" = 2 ] && [ "$ls1" = 'state 2 1 0 1 3' ]; then
        echo 'ok    a lease asks for its whole width in one request and is served all of it'
    else
        echo "FAIL  hold a width: ready='$l0' hold='$l2' state='$ls1'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21d. a caller that goes silent (stoppe'
    # 21d. a caller that goes silent (stopped or wedged, not dead) does not keep the tokens: with no line
    # for CAMEL_LEASE_SILENCE_S seconds the lease gives everything back and ends, and a caller that keeps
    # asking inside that time keeps them.
    st_pool 3
    coproc SRV { CAMEL_LEASE_SILENCE_S=3 exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    srv_pid=$SRV_PID
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    echo 'grow 5' >&"$srv_in"; read -r -t 20 lg <&"$srv_out"
    sleep 2
    echo state >&"$srv_in"; read -r -t 20 ls1 <&"$srv_out"
    free_alive=$(st_free_count)
    sleep 5
    free_silent=$(st_free_count)
    if kill -0 "$srv_pid" 2>/dev/null; then srv_alive=yes; else srv_alive=no; fi
    wait "$srv_pid" 2>/dev/null || true
    if [ "$lg" = 'held 3' ] && [ "$ls1" = 'state 3 0 0 1 3' ] && [ "$free_alive" = 0 ] && [ "$free_silent" = 3 ] && [ "$srv_alive" = no ]; then
        echo 'ok    a lease whose caller goes silent gives every token back and ends'
    else
        echo "FAIL  silent lease: grow='$lg' state='$ls1' free_while_asking=$free_alive free_after_silence=$free_silent alive=$srv_alive"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '21e. a lease and a taker of the per-ca'
    # 21e. a lease and a taker of the per-case kind share one pool: a lease asks for more only from what is
    # free, and a plain `take` that waits behind it is served as soon as the lease gives one back. A pool of
    # two with a plain taker holding one: the lease gets the other and grows by nothing; the taker that
    # waits sees the lease's state as queued, and is served after a drop once the first taker is gone.
    st_pool 2
    # The holder is `exec`-ed, as elsewhere: killing it must release its token, and a `sleep` left as a
    # child would keep the descriptor the token is locked on.
    ( take 1; exec sleep 30 ) >/dev/null 2>&1 &
    first=$!
    sleep 1
    coproc SRV { exec bash "$0" lease; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    echo 'grow 5' >&"$srv_in"; read -r -t 20 lg <&"$srv_out"
    rm -f "$root/served"
    ( take 1 >/dev/null 2>&1; echo yes > "$root/served"; exec sleep 20 ) &
    second=$!
    sleep 1.5
    echo state >&"$srv_in"; read -r -t 20 ls1 <&"$srv_out"
    kill "$first" 2>/dev/null; wait "$first" 2>/dev/null || true
    sleep 1
    served_early=$(cat "$root/served" 2>/dev/null || echo no)
    echo state >&"$srv_in"; read -r -t 20 ls2 <&"$srv_out"
    echo quit >&"$srv_in"
    wait "$SRV_PID" 2>/dev/null || true
    kill "$second" 2>/dev/null; wait "$second" 2>/dev/null || true
    if [ "$lg" = 'held 1' ] && [ "$ls1" = 'state 1 0 1 2 2' ] && [ "$served_early" = yes ]; then
        echo 'ok    a lease and a per-case taker share the pool: the lease takes only what is free, the waiting taker is served when a token comes back'
    else
        echo "FAIL  lease beside a per-case taker: grow='$lg' state='$ls1' served_after_release='$served_early' state2='$ls2'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '22. a lease inside a covering token (a t'
    # 22. a lease inside a covering token (a test case that runs a plan of its own) takes nothing: the
    # outer case's token covers what it starts, so the inner run does not wait on the pool the outer run
    # is using. The pool is held whole by another process while it runs.
    st_pool 1
    # A real cover: this shell holds the pool's one token, so the lease is really inside a
    # token instead of being told so by an environment variable with no holder behind it.
    take 1 >/dev/null
    cover_out=$(printf 'hold\nquit\n' | CAMEL_TOKENS_COVERED=1 timeout 10 bash "$0" lease 2>/dev/null | tr '\n' '|')
    release_held
    if [ "$cover_out" = 'ready|covered|' ]; then
        echo 'ok    a lease under a covering token answers at once and takes nothing'
    else
        echo "FAIL  a lease under a covering token: '$cover_out'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '23. the merge seat goes first: while a'
    # 23. the merge seat goes first: while a funnel-class run holds a token, the other classes together
    # hold at most CAMEL_TOKEN_NONFUNNEL_CORES tokens (cores) -- two here -- and the next taker waits,
    # says in the file it was told to write that it is giving way, and goes on as soon as the seat's run
    # ends, which is the moment the kernel gives back the lock on its marker.
    #
    # The pool is its own, empty: the checks before this one leave holders behind on purpose (a lease
    # that was asked to keep its tokens), and a token another check still holds would make this one
    # wait for a token rather than for the seat -- and read as a seat nobody named.
    #
    # Every holder is a process of its own (`run`), as a run on this host is: each holds one token, so
    # what the cap counts here is two cores held by two runs. A holder ends when its stop file appears
    # and gives its tokens back the way a real run does -- killing one would leave the token to the
    # command it started.
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=5; export CAMEL_TOKENS=5
    CAMEL_TOKEN_NONFUNNEL_CORES=2
    export CAMEL_TOKEN_NONFUNNEL_CORES
    st_pool 5
    stopd=$(mktemp -d)
    log=$(mktemp); : > "$log"
    errf=$(mktemp)
    notef=$(mktemp)
    CAMEL_TOKEN_CLASS=funnel bash "$0" run 1 -- timeout "${ST_PROBE_S:-300}" sh -c "while [ ! -e '$stopd/seat' ]; do sleep 0.1; done" > /dev/null 2>&1 &
    seat=$!
    settle 'free=4 held=1'
    pids=''
    for k in 1 2; do
        CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" run 1 -- \
            timeout "${ST_PROBE_S:-300}" sh -c "echo \"start n$k 1 0\" >> '$log'; while [ ! -e '$stopd/n$k' ]; do sleep 0.1; done" > /dev/null 2>&1 &
        pids="$pids $!"
    done
    i=0
    while [ "$(st_starts "$log")" -lt 2 ] && [ "$i" -lt 300 ]; do sleep 0.1; i=$((i + 1)); done
    CAMEL_TOKEN_NOTE_FILE="$notef" CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_WAIT_S=60 bash "$0" run 1 -- \
        sh -c "echo \"start n3 1 0\" >> '$log'" > /dev/null 2> "$errf" &
    third=$!
    sleep 3
    early=$(st_starts "$log")
    : > "$stopd/seat"
    wait "$seat" 2> /dev/null || true
    i=0
    while [ "$(st_starts "$log")" -lt 3 ] && [ "$i" -lt 300 ]; do sleep 0.1; i=$((i + 1)); done
    late=$(st_starts "$log")
    said=$(grep -c 'giving way to the merge seat' "$notef" 2> /dev/null || true)
    onstream=$(grep -c 'giving way to the merge seat' "$errf" 2> /dev/null || true)
    : > "$stopd/n1"; : > "$stopd/n2"
    for p in $pids "$third"; do wait "$p" 2> /dev/null || true; done
    rm -rf "$stopd"
    TOKEN_DIR="$saved_dir"; CAMEL_TOKEN_DIR="$saved_env_dir"; export CAMEL_TOKEN_DIR
    st_pool 5
    if [ "$early" -eq 2 ] && [ "$late" -eq 3 ]; then
        echo 'ok    with a funnel run active the third run of another class waits for it, and goes on when it ends'
    else
        echo "FAIL  the merge seat first: $early run(s) of another class ran while it held (needs 2), $late after it ended (needs 3)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    if [ "$said" -ge 1 ] && [ "$onstream" -eq 0 ]; then
        echo "ok    the taker that waited says it is giving way to the merge seat, in the file it was told to write: '$(head -c 200 "$notef")'"
    elif [ "$said" -ge 1 ]; then
        echo "FAIL  the giving-way note went to the stream as well as the file: '$(head -c 200 "$errf")'"; bad=$((bad + 1))
    else
        echo "FAIL  the taker that waited said nothing about giving way: file '$(head -c 200 "$notef")', stream '$(head -c 200 "$errf")'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock" "$errf" "$notef"

    st_tick '24. no funnel run: the cap is the seat'
    # 24. no funnel run: the cap is the seat's and not the pool's, so three runs of another class run at
    # once. Without this the check above would pass for a pool that simply ran two things at a time.
    st_pool 5
    log=$(mktemp); : > "$log"
    pids=''
    for k in 1 2 3; do
        ( ST_CLASS=test ST_HOLD=2 ST_WAIT=60 st_worker "$log" "m$k" 1 new 3 ) &
        pids="$pids $!"
    done
    for p in $pids; do wait "$p" || true; done
    eval "$(st_summary "$log")"
    if [ "$starts" -eq 3 ] && [ "$ends" -eq 3 ] && [ "$maxopen" -eq 3 ] && [ "$fails" -eq 0 ]; then
        echo 'ok    with no funnel run three runs of another class run at once'
    else
        echo "FAIL  no funnel run, three runs of another class: $(st_summary "$log")"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$log" "$log.lock" "$errf"

    st_tick '25. the load gate: a host past the lim'
    # 25. the load gate: a host past the limit hands out nothing yet, and a taker of another class waits
    # for the load to fall -- but a funnel-class taker is not held back by it. The load is made of the
    # runs the seat is waiting on; a seat turned away by their load is the one wait that never ends. The
    # number is handed in (`CAMEL_TOKEN_LOAD_NOW`) because the machine at hand may be idle and the check
    # is about the gate, not about this host.
    st_pool 2
    LOAD_MAX=1
    export CAMEL_TOKEN_LOAD_MAX=1 CAMEL_TOKEN_LOAD_NOW=40.00
    ( CAMEL_TOKEN_CLASS=funnel CAMEL_TOKEN_QUIET=1 timeout 20 "$0" take 1 > /dev/null 2>&1 )
    seat_rc=$?
    ( CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 CAMEL_TOKEN_WAIT_S=2 CAMEL_TOKEN_RECHECK_S=1 \
        timeout 20 "$0" take 1 > /dev/null 2>&1 )
    other_rc=$?
    unset CAMEL_TOKEN_LOAD_NOW
    export CAMEL_TOKEN_LOAD_MAX=0
    LOAD_MAX=0
    if [ "$seat_rc" -eq 0 ] && [ "$other_rc" -eq 6 ]; then
        echo 'ok    past the load limit a funnel taker takes its token and a taker of another class waits (and exits 6)'
    else
        echo "FAIL  the load gate by class: funnel exit $seat_rc (needs 0), another class exit $other_rc (needs 6)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '26. the load gate is one rule, so a lease'
    # 26. One resource, one rule: a lease that already holds a token is deferred past the limit
    # like any other taker. It keeps what it holds and grows nothing; the same growth under the limit is
    # granted. There is no deadlock in that -- it waits on the machine, not on another holder's tokens.
    # The load is a file the check writes: the lease's environment is fixed when it starts, and the
    # machine at hand may be idle.
    st_pool 4
    LOAD_MAX=1
    export CAMEL_TOKEN_LOAD_MAX=1
    load_file=$(mktemp)
    printf '0.00\n' > "$load_file"
    export CAMEL_TOKEN_LOAD_FILE="$load_file"
    errf=$(mktemp)
    coproc SRV { exec bash "$0" lease 2> "$errf"; }
    srv_in=${SRV[1]}
    srv_out=${SRV[0]}
    read -r -t 20 l0 <&"$srv_out"
    echo hold >&"$srv_in"; read -r -t 20 lh <&"$srv_out"
    printf '40.00\n' > "$load_file"
    echo 'grow 2' >&"$srv_in"; read -r -t 20 lg <&"$srv_out"
    printf '0.00\n' > "$load_file"
    echo 'grow 2' >&"$srv_in"; read -r -t 20 lg2 <&"$srv_out"
    echo quit >&"$srv_in"
    wait "$SRV_PID" 2> /dev/null || true
    deferred=$(grep -c 'no growth' "$errf" 2> /dev/null || true)
    unset CAMEL_TOKEN_LOAD_FILE
    export CAMEL_TOKEN_LOAD_MAX=0
    LOAD_MAX=0
    case "$lh" in 'held 1 '*) held_one=1 ;; *) held_one=0 ;; esac
    if [ "$held_one" -eq 1 ] && [ "$lg" = 'held 1' ] && [ "${deferred:-0}" -ge 1 ] && [ "$lg2" = 'held 3' ]; then
        echo 'ok    past the load limit a lease that already holds a token grows nothing, and grows again once the load falls'
    else
        echo "FAIL  a lease growing past the load limit: hold='$lh' grow='$lg' deferred lines=${deferred:-0} after='$lg2'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    rm -f "$load_file" "$errf"

    st_tick '27. the last CAMEL_TOKEN_FUNNEL_RESERV'
    # 27. the last CAMEL_TOKEN_FUNNEL_RESERVE tokens are the merge seat's. A run of another class stops
    # short of them: on a pool of five with two reserved it takes three and no more, although nothing
    # holds the other two -- and the seat, arriving after it, still finds its two. Without this a lane
    # that fills the pool leaves the seat queueing behind work it can never make room for.
    # its own pool, for the reason check 23 gives: earlier checks leave holders behind on purpose, and a
    # token another check still holds would read as the reserve refusing it.
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=5; export CAMEL_TOKENS=5
    st_pool 5
    CAMEL_TOKEN_FUNNEL_RESERVE=2
    export CAMEL_TOKEN_FUNNEL_RESERVE
    stopr=$(mktemp -d)
    lanef=$(mktemp)
    CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 5 -- \
        timeout "${ST_PROBE_S:-300}" sh -c "while [ ! -e '$stopr/lane' ]; do sleep 0.1; done" > "$lanef" 2>&1 &
    lanepid=$!
    i=0
    while [ "$i" -lt 300 ]; do
        case "$(cat "$lanef" 2> /dev/null)" in *HOST_BUILD_JOBS=*) break ;; esac
        sleep 0.1; i=$((i + 1))
    done
    lanewidth=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$lanef" 2> /dev/null)
    lanetokens=$(for n in 1 2 3 4 5; do
        rp=''
        { read -r rp _ < "$(record_path "$n")"; } 2> /dev/null || true
        [ "$rp" = "$lanepid" ] && printf '%s ' "$n"
    done)
    CAMEL_TOKEN_CLASS=funnel CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 2 -- true > /dev/null 2>&1
    funnelrc=$?
    : > "$stopr/lane"
    wait "$lanepid" 2> /dev/null || true
    rm -rf "$stopr" "$lanef"
    unset CAMEL_TOKEN_FUNNEL_RESERVE
    FUNNEL_RESERVE=0
    if [ "$lanewidth" = 3 ] && [ "$(echo "$lanetokens" | wc -w)" = 3 ]; then
        echo "ok    with two tokens reserved a run of another class takes three of five, and stops at the reserve"
    else
        echo "FAIL  the reserve: a lane took width='$lanewidth' tokens='$lanetokens' (needs 3 and 3)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    if [ "$funnelrc" -eq 0 ]; then
        echo 'ok    the merge seat still takes the reserved tokens after a lane has taken all it may'
    else
        echo "FAIL  the merge seat after a lane filled its share: take-up-to 2 exited $funnelrc"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '28. one build run takes at most the bu'
    # 28. one build run takes at most the build limit, and the next build still finds tokens: a build that
    # takes the whole pool is a build every other lane waits on, for as long as it runs. The reading take
    # beside them is not capped by it -- a plan run is many short `test` takes, and the share rules bound
    # those instead.
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=5; export CAMEL_TOKENS=5
    CAMEL_TOKEN_FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE
    CAMEL_TOKEN_BUILD_MAX=2; export CAMEL_TOKEN_BUILD_MAX
    st_pool 5
    stopb=$(mktemp -d)
    b1f=$(mktemp); b2f=$(mktemp); tf=$(mktemp)
    CAMEL_TOKEN_CLASS=build CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 5 -- \
        timeout "${ST_PROBE_S:-300}" sh -c "while [ ! -e '$stopb/b1' ]; do sleep 0.1; done" > "$b1f" 2>&1 &
    b1pid=$!
    i=0
    while [ "$i" -lt 300 ]; do
        case "$(cat "$b1f" 2> /dev/null)" in *HOST_BUILD_JOBS=*) break ;; esac
        sleep 0.1; i=$((i + 1))
    done
    b1width=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$b1f" 2> /dev/null)
    # The reading take comes before the second build, so what it finds is fixed: the first build holds
    # two of five, three are free, and a take that is not a build asks for three and gets three. (With the
    # second build in front of it the count would be a race against that build's own exit.)
    CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 3 -- true > "$tf" 2>&1
    twidth=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$tf" 2> /dev/null)
    # Now the second build, while the first still holds its two: it must still find tokens, and its own
    # limit caps it at two.
    CAMEL_TOKEN_CLASS=build CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 5 -- true > "$b2f" 2>&1
    b2width=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$b2f" 2> /dev/null)
    : > "$stopb/b1"
    wait "$b1pid" 2> /dev/null || true
    rm -rf "$stopb" "$b1f" "$b2f" "$tf"
    TOKEN_DIR="$saved_dir"; CAMEL_TOKEN_DIR="$saved_env_dir"; export CAMEL_TOKEN_DIR
    POOL_SIZE=3; export CAMEL_TOKENS=3
    FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE=0
    BUILD_MAX=$POOL_SIZE; export CAMEL_TOKEN_BUILD_MAX="$BUILD_MAX"
    st_pool 3
    if [ "$b1width" = 2 ] && [ "$b2width" = 2 ]; then
        echo "ok    a build takes at most two of five with a limit of two, and the next build still takes two"
    else
        echo "FAIL  the build limit: first build width='$b1width' (needs 2), second='$b2width' (needs 2)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    if [ "$twidth" = 3 ]; then
        echo 'ok    a reading take beside those builds is not held to the build limit: it took three'
    else
        echo "FAIL  a reading take beside two builds took '$twidth' (needs 3)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    st_pool 5

    st_tick '29. the three numbers follow the pool '
    # 29. the three numbers follow the pool instead of being written here: on a pool of six the defaults
    # are a third for the build limit (two), a third for the reserve (two) and half for the seat's share
    # (three), so a run of another class takes four of six and one build takes two. Nothing is pinned in
    # this check -- it is the one that says the defaults scale, which is what keeps a small pool from being
    # clamped into "one token for everybody else".
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=6; export CAMEL_TOKENS=6
    unset CAMEL_TOKEN_FUNNEL_RESERVE CAMEL_TOKEN_BUILD_MAX CAMEL_TOKEN_FUNNEL_SHARE
    # Also in this process: `count_funnel_held` reads the value resolved at startup, so unsetting the
    # environment name alone would leave `show` reporting the pinned share of the pool of three.
    FUNNEL_SHARE_ENV=''
    st_pool 6
    scalef=$(mktemp); buildf=$(mktemp); showf=$(mktemp)
    CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 6 -- true > "$scalef" 2>&1
    scalew=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$scalef" 2> /dev/null)
    CAMEL_TOKEN_CLASS=build CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 6 -- true > "$buildf" 2>&1
    buildw=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$buildf" 2> /dev/null)
    show > "$showf" 2>&1
    sharew=$(sed -n 's/.*of share \([0-9][0-9]*\).*/\1/p' "$showf" 2> /dev/null | head -1)
    rm -f "$scalef" "$buildf" "$showf"
    TOKEN_DIR="$saved_dir"; CAMEL_TOKEN_DIR="$saved_env_dir"; export CAMEL_TOKEN_DIR
    POOL_SIZE=3; export CAMEL_TOKENS=3
    FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE=0
    FUNNEL_SHARE_ENV=$((POOL_SIZE - 1)); export CAMEL_TOKEN_FUNNEL_SHARE="$FUNNEL_SHARE_ENV"
    BUILD_MAX=$POOL_SIZE; export CAMEL_TOKEN_BUILD_MAX="$BUILD_MAX"
    st_pool 3
    if [ "$scalew" = 4 ] && [ "$buildw" = 2 ] && [ "$sharew" = 3 ]; then
        echo "ok    on a pool of six the defaults follow it: a run takes four, a build two, the seat's share is three"
    else
        echo "FAIL  the defaults on a pool of six: a run took '$scalew' (needs 4), a build '$buildw' (needs 2), share '$sharew' (needs 3)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '31. a killed holder does not keep the '
    # 31. a killed holder does not keep the queue: its tokens come back when its processes are gone, and
    # the ticket it left behind is swept instead of being served in its name. Without the sweep the next
    # take reads a ticket whose owner no longer exists and waits for a process that will never call back.
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=3; export CAMEL_TOKENS=3
    CAMEL_TOKEN_FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE
    st_pool 3
    victim=$(mktemp)
    CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" take-up-to 2 -- sleep 300 > "$victim" 2>&1 &
    vpid=$!
    i=0
    while [ "$i" -lt 300 ]; do
        case "$(cat "$victim" 2>/dev/null)" in *HOST_BUILD_JOBS=*) break ;; esac
        sleep 0.1; i=$((i + 1))
    done
    before=$(sed -n 's/^HOST_BUILD_JOBS=//p' "$victim" 2> /dev/null)
    pkill -P "$vpid" -9 2> /dev/null || true
    kill -9 "$vpid" 2> /dev/null || true
    wait "$vpid" 2> /dev/null || true
    sleep 0.5
    said=$(CAMEL_TOKEN_CLASS=test bash "$0" take-up-to 1 -- true 2>&1)
    after=$(printf '%s' "$said" | sed -n 's/^HOST_BUILD_JOBS=//p')
    reapline=$(printf '%s' "$said" | sed -n 's/.*\(reaped [0-9][0-9]* ticket(s) whose holder is gone\).*/\1/p' | head -1)
    heldnow=$(show | sed -n 's/^free=.*held=\([0-9][0-9]*\).*/\1/p')
    rm -f "$victim"
    TOKEN_DIR="$saved_dir"; CAMEL_TOKEN_DIR="$saved_env_dir"; export CAMEL_TOKEN_DIR
    POOL_SIZE=3; export CAMEL_TOKENS=3
    FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE=0
    FUNNEL_SHARE_ENV=$((POOL_SIZE - 1)); export CAMEL_TOKEN_FUNNEL_SHARE="$FUNNEL_SHARE_ENV"
    BUILD_MAX=$POOL_SIZE; export CAMEL_TOKEN_BUILD_MAX="$BUILD_MAX"
    st_pool 3
    if [ "$before" = 2 ] && [ "$after" = 1 ] && [ "${heldnow:-9}" -le 1 ]; then
        echo "ok    a killed holder gives its tokens back and its ticket is swept: ${reapline:-no sweep line} (held $heldnow after)"
    else
        echo "FAIL  a killed holder: it held '$before' (needs 2), the next take got '$after' (needs 1), said '${reapline:-nothing}', held after '$heldnow' (needs <= 1)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '30. a holder adopted by init is taken'
    # A holder adopted by init is the other shape a killed run leaves: the process is alive, so the sweep
    # above has nothing to clear, and it holds a token no reader will ever take back. The record carries the
    # session for this: the sweep ends the tree, and counts the token reclaimed only when the lock opens.
    saved_dir="$TOKEN_DIR"; saved_env_dir="${CAMEL_TOKEN_DIR:-}"
    TOKEN_DIR="$(mktemp -d)/pool"; export CAMEL_TOKEN_DIR="$TOKEN_DIR"
    POOL_SIZE=3; export CAMEL_TOKENS=3
    CAMEL_TOKEN_FUNNEL_RESERVE=0; export CAMEL_TOKEN_FUNNEL_RESERVE
    CAMEL_TOKEN_RECLAIM_S=1
    export CAMEL_TOKEN_RECLAIM_S
    st_pool 3
    # A wrapper that exits at once: the taker it started keeps the token and is adopted by init, which is
    # the shape of a run whose shell was killed while the work it started went on.
    bash -c "CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash '$0' run 1 -- sleep 300 > /dev/null 2>&1 &"
    settle 'free=2 held=1'
    adoptp=$(for n in 1 2 3; do
        rp=''
        { read -r rp _ < "$(record_path "$n")"; } 2> /dev/null || true
        [ -n "$rp" ] && printf '%s ' "$rp"
    done)
    sleep 2
    said=$(CAMEL_TOKEN_CLASS=test bash "$0" take-up-to 1 -- true 2>&1)
    reclaimline=$(printf '%s' "$said" | sed -n 's/.*\(\[tokens\] reclaimed ticket [0-9][0-9]* from pid [0-9][0-9]*\).*/\1/p' | head -1)
    adoptalive=0
    for one in $adoptp; do [ -d "/proc/$one" ] && adoptalive=1; done
    if [ -n "$reclaimline" ] && [ "$adoptalive" -eq 0 ]; then
        echo "ok    a token held by a tree adopted by init is taken back before the next take: $reclaimline"
    else
        echo "FAIL  an adopted holder: said '${reclaimline:-nothing}', its pid alive=$adoptalive (needs a reclaim line and the pid gone)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick '31. a live holder is left alone by the'
    # The pair to the check above: a holder whose parent is still there is a run, and the sweep must not end
    # it however long it has held -- the cap is about a tree nobody owns, not about a slow one.
    CAMEL_TOKEN_CLASS=test CAMEL_TOKEN_QUIET=1 bash "$0" run 1 -- sleep 300 > /dev/null 2>&1 &
    livepid=$!
    settle 'free=2 held=1'
    sleep 2
    CAMEL_TOKEN_CLASS=test bash "$0" take-up-to 1 -- true > /dev/null 2>&1 || true
    livealive=0
    [ -d "/proc/$livepid" ] && livealive=1
    kill "$livepid" 2> /dev/null || true
    wait "$livepid" 2> /dev/null || true
    TOKEN_DIR="$saved_dir"; CAMEL_TOKEN_DIR="$saved_env_dir"; export CAMEL_TOKEN_DIR
    unset CAMEL_TOKEN_RECLAIM_S
    st_pool 3
    if [ "$livealive" -eq 1 ]; then
        echo 'ok    a holder whose parent is still running keeps its token past the cap: the sweep ends trees nobody owns'
    else
        echo "FAIL  a live holder was ended by the sweep: alive=$livealive after a take (needs 1)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    st_tick 'the capacity a ticket is issued into'
    # The capacity: nproc - 2 less the work the pool did not hand out, floored at eight. The
    # pool here is the host's own size and the load is handed in (`CAMEL_TOKEN_LOAD_NOW`), because the
    # machine at hand is not the machine this check is about.
    local cap_pool="$root/cap-pool" cap_max cap_exp cap_holder
    cap_max=$(( $(host_cores) - 2 ))
    [ "$cap_max" -ge 1 ] || cap_max=1
    mkdir -p "$cap_pool"
    cap_line() { # <load1>
        env CAMEL_TOKEN_DIR="$cap_pool" CAMEL_TOKENS="$cap_max" CAMEL_TOKEN_LOAD_MAX=0 \
            CAMEL_TOKEN_LOAD_NOW="${1:-0}" bash "$0" show 2>/dev/null | sed -n 's/^capacity: \([0-9]*\).*/\1/p'
    }
    out=$(cap_line 0)
    if [ "$out" = "$cap_max" ]; then
        echo "ok    an idle host carries the pool's whole size: capacity $out of $cap_max"
    else
        echo "FAIL  an idle host's capacity is not the pool's size: '$out' (expected $cap_max)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    out=$(cap_line "$((cap_max + 10)).00")
    if [ "$out" = 8 ]; then
        echo 'ok    a host carrying more work than the pool can account for is cut to the floor of eight'
    else
        echo "FAIL  the capacity did not fall to the floor: '$out' (expected 8)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    # The pool's own tokens are part of the sum: what is not the pool's is the load less what it holds.
    # The holder keeps its tokens by running a command under them (`run`); a `take` in a child process
    # would have handed them back when that process exited, and the check would read an idle pool.
    ( env CAMEL_TOKEN_DIR="$cap_pool" CAMEL_TOKENS="$cap_max" bash "$0" run 6 -- sleep 30 >/dev/null 2>&1 ) &
    cap_holder=$!
    n=0
    while [ "$n" -lt 100 ]; do
        case "$(env CAMEL_TOKEN_DIR="$cap_pool" CAMEL_TOKENS="$cap_max" bash "$0" show 2>/dev/null)" in
            *"free=$((cap_max - 6)) held=6"*) break ;;
        esac
        sleep 0.1; n=$((n + 1))
    done
    cap_exp=$((cap_max - 6))
    [ "$cap_exp" -ge 8 ] || cap_exp=8
    out=$(cap_line 12)
    if [ "$out" = "$cap_exp" ]; then
        echo "ok    six tokens held and a load of twelve leave $out of $cap_max: what the pool holds is in the sum"
    else
        echo "FAIL  the capacity does not subtract the pool's own tokens: '$out' (expected $cap_exp)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    # And it decides only what goes out next: a wider request gets the room the capacity leaves, and the
    # six tokens already held are not taken back.
    out=$(env CAMEL_TOKEN_DIR="$cap_pool" CAMEL_TOKENS="$cap_max" CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW=12 \
        bash "$0" take-up-to 100 -- sh -c 'printf "w=%s\n" "$CAMEL_TOKENS_HELD"' 2>/dev/null | sed -n 's/^w=//p')
    cap_exp=$((cap_max - 12))
    [ "$cap_exp" -ge 2 ] || cap_exp=2
    if [ "$out" = "$cap_exp" ]; then
        echo "ok    a wider request is issued only the room left ($out), and the tokens already held stay"
    else
        echo "FAIL  a wider request was not held to the room left: '$out' (expected $cap_exp)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    case "$(tail -1 "$cap_pool/issue.log" 2>/dev/null)" in
        *'capacity='*) echo "ok    the issuance log carries the capacity it went out under: $(tail -1 "$cap_pool/issue.log")" ;;
        *) echo "FAIL  no issue log line with a capacity in it: $(ls "$cap_pool" 2>/dev/null | tr '\n' ' ')"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    kill -9 "$cap_holder" 2>/dev/null
    wait "$cap_holder" 2>/dev/null

    # No exemption: a lease that already holds tokens asks for more and is held to the same
    # capacity a new one is. A pool of ten with the capacity at eight: the lease takes eight, then grows
    # nothing; and with the load back at zero the same growth is granted. Both readings are logged.
    local cap_gpool="$root/cap-grow-pool"
    mkdir -p "$cap_gpool"
    cap_lease() { # <load1> <commands>
        printf '%s' "$2" | env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$cap_gpool" \
            CAMEL_TOKENS=20 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW="$1" bash "$0" lease 2>/dev/null | tr '\n' '|'
    }
    out=$(cap_lease 40 'hold 8
grow 4
quit
')
    case "$out" in
        # The `hold` answer carries the census beside the width (`held 8 0 50`); the `grow` answer the
        # width alone. The check reads the width out of both rather than the whole line.
        *'held 8 '*) held_at_cap=1 ;;
        *) held_at_cap=0 ;;
    esac
    case "$out" in
        *'|held 8|'*) grow_at_cap=1 ;;
        *) grow_at_cap=0 ;;
    esac
    if [ "$held_at_cap" -eq 1 ] && [ "$grow_at_cap" -eq 1 ]; then
        echo "ok    a lease already holding eight grows nothing past the capacity: $out"
    else
        echo "FAIL  a lease holding eight grew past the capacity: '$out' (needs held 8 twice)"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    echo "    $(grep ' grow ' "$cap_gpool/issue.log" 2>/dev/null | tail -1 || echo 'no grow line (nothing was issued)')"
    rm -rf "$cap_gpool"; mkdir -p "$cap_gpool"

    out=$(cap_lease 0 'hold 8
grow 4
quit
')
    case "$out" in
        *'held 12'*) echo "ok    the same growth under a load of zero is granted: $out" ;;
        *) echo "FAIL  the same growth was not granted once the load fell: '$out' (needs held 12)"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))

    # A width is issued whole or not at all. The capacity at the floor carries a width of eight (eight is
    # the floor) and cannot carry twelve: the first must come out as eight, the second as none -- the
    # "two of eight" a narrower reading used to show is the defect this check exists for.
    st_tick 'a width is issued whole or not at all'
    local cap_wpool="$root/cap-width-pool" cap_wline cap_wcap
    mkdir -p "$cap_wpool"
    cap_wline() { # <load1> <commands>
        printf '%s' "$2" | env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$cap_wpool" \
            CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW="$1" CAMEL_TOKEN_WAIT_S=6 \
            bash "$0" lease 2>/dev/null | tr '\n' '|'
    }
    cap_wcap=$(env CAMEL_TOKEN_DIR="$cap_wpool" CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW=100 \
        bash "$0" show 2>/dev/null | sed -n 's/^capacity: \([0-9]*\).*/\1/p')
    out=$(cap_wline 100 'hold 8
quit
')
    case "$out" in
        *'held 8 '*) echo "ok    a width of eight is issued whole where the capacity is the floor of eight: $out" ;;
        *) echo "FAIL  a width of eight was not issued whole: '$out' (needs held 8)"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    # The log line and the printed line are one reading: the capacity in the log is the number `show`
    # printed a moment ago, and the width in it is the width that was asked for.
    cap_logline=$(tail -1 "$cap_wpool/issue.log" 2>/dev/null)
    case "$cap_logline" in
        *"want=8 granted=8 capacity=$cap_wcap "*) echo "ok    the issuance log carries the capacity show printed: $cap_logline" ;;
        *) echo "FAIL  the log line and the printed capacity disagree: '$cap_logline' (show said $cap_wcap)"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    out=$(cap_wline 100 'hold 12
quit
')
    case "$out" in
        *'none '*) echo "ok    a width wider than the capacity is issued none of it, not a part: $out" ;;
        *) echo "FAIL  a width wider than the capacity was issued something: '$out' (needs none)"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    cap_logline=$(tail -1 "$cap_wpool/issue.log" 2>/dev/null)
    case "$cap_logline" in
        *'want=12 granted=0 capacity='*) echo "ok    the refusal is logged with the capacity it was measured against: $cap_logline" ;;
        *) echo "FAIL  the refusal was not logged: '$cap_logline'"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    # Head of line, observed and not asserted: a width the capacity cannot carry waits without taking a
    # place in the queue, so a take of one beside it is served at once. The reading is printed because the
    # question -- whether a small request needs a bypass past a wide one -- is answered by this number.
    ( printf 'hold 12\nsleep 20\nquit\n' | env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$cap_wpool" \
        CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW=100 CAMEL_TOKEN_WAIT_S=20 \
        bash "$0" lease > /dev/null 2>&1 ) &
    cap_wide=$!
    sleep 2
    cap_t0=$(date +%s%N)
    env CAMEL_TOKEN_DIR="$cap_wpool" CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW=100 \
        CAMEL_TOKEN_QUIET=1 CAMEL_TOKEN_WAIT_S=20 bash "$0" take 1 > /dev/null 2>&1
    cap_ms=$(( ($(date +%s%N) - cap_t0) / 1000000 ))
    kill -9 "$cap_wide" 2> /dev/null; wait "$cap_wide" 2> /dev/null
    echo "ok    a take of one beside a waiting width of twelve: served in about $cap_ms ms (the wide request holds no place in the queue)"
    checks=$((checks + 1))
    rm -rf "$cap_wpool"; mkdir -p "$cap_wpool"

    # A width that is not free yet is kept for the ticket at the head of the queue. The tokens that come
    # back are locked and counted as this ticket's place in the pool -- not issued, so the run does not
    # start on a part of a width -- and the width goes out whole once all of it is there. The reading
    # matters as much as the rule: a pool showing five held with nothing running would read as stuck, so
    # `show` names the ticket, how many it keeps and for how long.
    st_tick 'the head keeps what comes back until the width is whole'
    local rpool="$root/reserve-pool"
    mkdir -p "$rpool"
    ( env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_TOKEN_QUIET=1 bash "$0" run 4 -- sleep 10 > /dev/null 2>&1 ) &
    rholder=$!
    i=0
    while [ "$i" -lt 100 ]; do
        case "$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 bash "$0" show 2> /dev/null)" in
            *'held=4'*) break ;;
        esac
        sleep 0.1; i=$((i + 1))
    done
    ( env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_TOKEN_WAIT_S=30 bash "$0" run 6 -- true > "$root/r6.out" 2>&1 ) &
    rtake=$!
    sleep 1
    rline=$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 bash "$0" show 2> /dev/null | sed -n 's/^\(reserve:.*\)/\1/p')
    case "$rline" in
        'reserve: 2 of 6 '*) echo "ok    the head keeps what came back and the reading says so: $rline" ;;
        *) echo "FAIL  the head's reservation is not in the reading: '${rline:-none}' (needs 'reserve: 2 of 6')"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    wait "$rtake" 2> /dev/null || true
    # The width went out whole: the issuance log says six were granted, not two and then the rest.
    if grep -q 'take want=6 granted=6 ' "$rpool/issue.log" 2> /dev/null; then
        echo "ok    the width is issued whole once it is whole: $(grep 'take want=6 granted=6 ' "$rpool/issue.log" | tail -1)"
    else
        echo "FAIL  the width was not issued whole: '$(tail -1 "$rpool/issue.log" 2> /dev/null)'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    kill -9 "$rholder" 2> /dev/null; wait "$rholder" 2> /dev/null

    # A wait that runs out gives the kept tokens back: a reservation that outlived its wait would leave the
    # pool holding seats for a ticket nobody is waiting on, which is worse than the wait it came from.
    st_tick 'a wait that runs out gives the kept tokens back'
    ( env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_TOKEN_QUIET=1 bash "$0" run 5 -- sleep 40 > /dev/null 2>&1 ) &
    rholder=$!
    i=0
    while [ "$i" -lt 100 ]; do
        case "$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 bash "$0" show 2> /dev/null)" in
            *'held=5'*) break ;;
        esac
        sleep 0.1; i=$((i + 1))
    done
    ( env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_TOKEN_WAIT_S=2 bash "$0" take 6 > "$root/r6b.out" 2>&1 ) &
    rtake=$!
    sleep 1
    rline=$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 bash "$0" show 2> /dev/null | sed -n 's/^\(reserve:.*\)/\1/p')
    case "$rline" in
        'reserve: 1 of 6 '*) echo "ok    the wait keeps one token and says so: $rline" ;;
        *) echo "FAIL  the wait's kept token is not in the reading: '${rline:-none}' (needs 'reserve: 1 of 6')"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    wait "$rtake" 2> /dev/null; rrc=$?
    rafter=$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 bash "$0" show 2> /dev/null)
    case "$rafter" in
        *'reserve:'*) echo "FAIL  a reservation outlived the wait that made it: $(printf '%s\n' "$rafter" | sed -n 's/^\(reserve:.*\)/\1/p')"; bad=$((bad + 1)) ;;
        *'free=1 held=5'*) echo "ok    a wait that ran out gave the kept token back (rc=$rrc, free=1 held=5)" ;;
        *) echo "FAIL  the kept token did not come back: '$(printf '%s\n' "$rafter" | sed -n 's/^\(free=.*\)/\1/p')' (needs free=1 held=5)"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))
    kill -9 "$rholder" 2> /dev/null; wait "$rholder" 2> /dev/null

    # A width the capacity cannot carry never keeps anything: no token anybody gives back makes room for it,
    # so it waits without a place at the head and is answered against the capacity, as before.
    st_tick 'a width the capacity cannot carry keeps nothing'
    ( env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_TOKEN_LOAD_NOW=100 CAMEL_TOKEN_WAIT_S=3 CAMEL_TOKEN_QUIET=1 bash "$0" take 12 > "$root/r12.out" 2>&1 ) &
    rwide=$!
    sleep 1
    rline=$(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=30 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_LOAD_NOW=100 \
        bash "$0" show 2> /dev/null | sed -n 's/^\(reserve:.*\)/\1/p')
    if [ -z "$rline" ]; then
        echo 'ok    a width wider than the capacity keeps nothing (no reserve line while it waits)'
    else
        echo "FAIL  a width wider than the capacity kept tokens: '$rline'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))
    wait "$rwide" 2> /dev/null || true
    echo "    its answer: $(head -1 "$root/r12.out")"
    rm -rf "$rpool"; mkdir -p "$rpool"

    # The census line keeps its shape: the new reading is a line of its own, so every check and every run
    # that reads `free= held= peak=` still reads what it read before.
    st_tick 'the census line keeps its shape'
    rcensus=$(env CAMEL_HOST_HOME="$root/home" CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 CAMEL_TOKEN_LOAD_MAX=0 \
        bash "$0" show 2> /dev/null | grep -c '^free=[0-9][0-9]* held=[0-9][0-9]* peak=[0-9][0-9]*$')
    if [ "${rcensus:-0}" -eq 1 ]; then
        echo 'ok    the census line is still free=N held=N peak=N, with no field added to it'
    else
        echo "FAIL  the census line changed shape: $(env CAMEL_TOKEN_DIR="$rpool" CAMEL_TOKENS=6 bash "$0" show 2> /dev/null | grep '^free=')"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    # The broker follows the installed bytes. A serve is started from a copy of this file, a
    # token is taken, the copy is replaced by a newer one, and the assertions are: no upgrade while the
    # token is held and `show` still names the old version; after the token is back, `serve upgraded
    # <old> -> <new>` within tens of seconds, `show` names the new version, and the pool gave back exactly
    # what it took (the census, which is the ledger: free=3 held=0).
    st_tick 'the broker follows the installed bytes'
    up_root="$root/upgrade"
    mkdir -p "$up_root/bin" "$up_root/home" "$up_root/pool"
    cp "$SELF_SCRIPT" "$up_root/bin/host-tokens.sh"
    up_old=$(tokens_version "$up_root/bin/host-tokens.sh")
    { cat "$SELF_SCRIPT"; echo '# the newer copy an install would have written'; } > "$up_root/new.sh"
    up_new=$(tokens_version "$up_root/new.sh")
    up_show() {
        env CAMEL_HOST_HOME="$up_root/home" CAMEL_RUN_HOME="$up_root/bin" CAMEL_TOKEN_DIR="$up_root/pool" \
            CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 bash "$SELF_SCRIPT" show 2>/dev/null
    }
    ( exec env CAMEL_HOST_HOME="$up_root/home" CAMEL_RUN_HOME="$up_root/bin" CAMEL_TOKEN_DIR="$up_root/pool" \
        CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKENS_SERVE_FROM_INSTALLED=0 \
        bash "$up_root/bin/host-tokens.sh" serve < /dev/null > "$up_root/serve.log" 2>&1 ) &
    up_serve=$!
    i=0
    while [ "$i" -lt 100 ]; do
        grep -q '^ready$' "$up_root/serve.log" 2>/dev/null && break
        sleep 0.1; i=$((i + 1))
    done
    up_ver0=$(up_show | sed -n 's/^serve: pid [0-9]* version \([^ ]*\).*/\1/p')
    # The token has to outlive the `take` that took it: `take` is a function of *this* shell (a subprocess
    # of the script would return the lock when it exits), and the subshell keeps the descriptors across
    # `exec`, so the sleep is the holder and killing it returns the token the way killing any holder does.
    ( TOKEN_DIR="$up_root/pool" POOL_SIZE=3 CAMEL_HOST_HOME="$up_root/home" CAMEL_TOKEN_DIR="$up_root/pool" \
      CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_QUIET=1 CAMEL_LANE=selftest take 1 > /dev/null 2>&1; exec sleep 20 ) &
    up_holder=$!
    i=0
    while [ "$i" -lt 100 ]; do
        case "$(up_show)" in *'held=1'*) break ;; esac
        sleep 0.1; i=$((i + 1))
    done
    cp "$up_root/new.sh" "$up_root/bin/host-tokens.sh"
    sleep 3
    up_mid=$(sed -n 's/^\(serve upgraded.*\)/\1/p' "$up_root/serve.log")
    up_ver_mid=$(up_show | sed -n 's/^serve: pid [0-9]* version \([^ ]*\).*/\1/p')
    kill "$up_holder" 2> /dev/null; wait "$up_holder" 2> /dev/null
    i=0
    while [ "$i" -lt 300 ]; do
        up_line=$(sed -n 's/^\(serve upgraded.*\)/\1/p' "$up_root/serve.log")
        [ -n "$up_line" ] && break
        sleep 0.1; i=$((i + 1))
    done
    up_ver_after=$(up_show | sed -n 's/^serve: pid [0-9]* version \([^ ]*\).*/\1/p')
    up_census=$(up_show | sed -n 's/^\(free=.*\)/\1/p')
    kill "$up_serve" 2> /dev/null; wait "$up_serve" 2> /dev/null
    if [ -n "$up_old" ] && [ "$up_old" != "$up_new" ] && [ "$up_ver0" = "$up_old" ] && [ -z "$up_mid" ] \
        && [ "$up_ver_mid" = "$up_old" ] && [ "$up_line" = "serve upgraded ${up_old} -> ${up_new}" ] \
        && [ "$up_ver_after" = "$up_new" ] && [ "${up_census%% peak=*}" = 'free=3 held=0' ]; then
        echo "ok    the broker follows the installed bytes: held ${up_old} -> no upgrade, released -> ${up_line}, census ${up_census}"
    else
        echo "FAIL  the broker did not follow the installed bytes: old='$up_old' new='$up_new' version-at-start='$up_ver0' upgraded-while-held='${up_mid:-none}' version-while-held='$up_ver_mid' upgrade-line='${up_line:-none}' version-after='$up_ver_after' census='${up_census:-none}'"; bad=$((bad + 1))
    fi
    checks=$((checks + 1))

    # The refusal to install says which variable confirms the host, and the same command with
    # that variable set installs. The half that refuses runs with no `CAMEL_HOST_HOME` (the check host
    # stands aside only for a fixture's own home) and in a directory with no settings file, so the
    # sentence is produced rather than inherited.
    st_tick 'install says which variable confirms the host'
    in_root="$root/installmsg"
    mkdir -p "$in_root/nohost/home" "$in_root/nohost/pool" "$in_root/withhost/home" "$in_root/withhost/pool"
    in_msg=$(cd "$in_root/nohost" && env -u CAMEL_HOST_HOME -u CAMEL_INSTALL_HOST -u CAMEL_TOKEN_DIR -u CAMEL_TOKENS \
        HOME="$in_root/nohost/home" CAMEL_RUN_HOME="$in_root/nohost/bin" \
        bash "$SELF_SCRIPT" install 2>&1 > /dev/null)
    in_rc=$?
    in_ok=$(cd "$in_root/withhost" && env -u CAMEL_HOST_HOME -u CAMEL_TOKEN_DIR -u CAMEL_TOKENS \
        HOME="$in_root/withhost/home" CAMEL_RUN_HOME="$in_root/withhost/bin" \
        CAMEL_TOKEN_DIR="$in_root/withhost/pool" CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 \
        CAMEL_INSTALL_HOST="$(hostname)" bash "$SELF_SCRIPT" install 2>&1 > /dev/null)
    in_ok_rc=$?
    if [ -d "$in_root/withhost/home/.cache/camel-host/tokens/serve.lock" ]; then
        kill "$(cat "$in_root/withhost/home/.cache/camel-host/tokens/serve.lock/pid" 2>/dev/null)" 2> /dev/null
    fi
    if [ -f "$in_root/withhost/home/.cache/camel-host/tokens/serve.stdin.holder" ]; then
        kill "$(cat "$in_root/withhost/home/.cache/camel-host/tokens/serve.stdin.holder" 2>/dev/null)" 2> /dev/null
    fi
    case "$in_msg" in
        *"refusing to install: set CAMEL_INSTALL_HOST=<host> to confirm the expected host; this host is '"*"'"*)
            if [ "$in_rc" -eq 4 ] && [ "$in_ok_rc" -eq 0 ] && [ -x "$in_root/withhost/bin/host-tokens.sh" ]; then
                echo "ok    the refusal names the variable and the same command installs with it: ${in_msg}"
            else
                echo "FAIL  the refusal names CAMEL_INSTALL_HOST, but rc=$in_rc and with it set rc=$in_ok_rc (target present: $([ -x "$in_root/withhost/bin/host-tokens.sh" ] && echo yes || echo no)); its words: $in_ok"; bad=$((bad + 1))
            fi ;;
        *)
            echo "FAIL  the install refusal does not name CAMEL_INSTALL_HOST (rc=$in_rc): '${in_msg:-none}'"; bad=$((bad + 1)) ;;
    esac
    checks=$((checks + 1))

    st_tick 'end'
    # A fixture's serve is not left running. The serves the checks start are detached so that they
    # outlive the command that started them, which is right for `install` and wrong for a check: a check
    # that ends early leaves a broker holding a pool's lock, and on a shared pool that is every lane's
    # `install` failing with "serve is already running". Its record names it; stop it here.
    if fields=$(serve_lock_fields 2>/dev/null); then
        fixture_serve=$(printf '%s\n' "$fields" | sed -n '1p')
        if [ -n "$fixture_serve" ] && kill -0 "$fixture_serve" 2>/dev/null; then
            echo "    stopping the serve this self-test started (pid $fixture_serve)"
            kill "$fixture_serve" 2>/dev/null
            sleep 1
            kill -9 "$fixture_serve" 2>/dev/null
        fi
    fi
    rm -rf "$root"
    if [ "$bad" -eq 0 ]; then echo "selftest: $checks checks, 0 failed"; return 0; fi
    echo "selftest: $bad failed"; return 1
}

cmd="${1:-show}"
shift || true
case "$cmd" in
    show)     show ;;
    take)     take "${1:-1}" ;;

    take-up-to)
        n="${1:-1}"; shift 2>/dev/null || true
        [ "${1:-}" = '--' ] && shift
        [ "$#" -ge 1 ] || die 'take-up-to needs a command after --'
        take_up_to "$n" "$@"
        exit "$?"
        ;;
    run)
        n="${1:-1}"; shift 2>/dev/null || true
        [ "${1:-}" = '--' ] && shift
        [ "$#" -ge 1 ] || die 'run needs a command after --'
        take "$n" >/dev/null
        run_niced "$@"
        code=$?
        exit "$code"
        ;;
    serve)    serve ;;
    lease)    lease ;;
    install)  install_tokens "$@" ;;
    run-quiet)
        [ "${1:-}" = '--' ] && shift
        [ "$#" -ge 1 ] || die 'run-quiet needs a command after --'
        # The token is taken first and its answer is read: a take that does not come back 0 is
        # a run that could not join the pool, and it is refused with the line that names the tree, the
        # client and what aligns them -- not run under a cover it does not have. The cover is exported only
        # after the take succeeded, so nothing below believes a claim this shell did not establish.
        covered=0
        if [ "${CAMEL_TOKENS_COVERED:-0}" = 1 ]; then
            if covered_holder; then
                covered=1
            else
                echo "[tokens] COVERED was claimed and is not true: no ancestor holds a token; taking one of this process's own (lane=$LANE)" >&2
                unset CAMEL_TOKENS_COVERED CAMEL_TOKENS_HELD
            fi
        fi
        # Decided before the cover is set below: a case already inside a token keeps the priority it has.
        lower=0
        if [ "$NICE_N" -gt 0 ] && [ "$covered" = 0 ]; then lower=1; fi
        if [ "$covered" = 0 ]; then
            CAMEL_TOKEN_QUIET=1 CAMEL_TAKE_REFUSE=1
            export CAMEL_TOKEN_QUIET CAMEL_TAKE_REFUSE
            take 1 >/dev/null
            rc=$?
            unset CAMEL_TAKE_REFUSE
            if [ "$rc" -ne 0 ]; then refuse_unjoined; fi
        fi
        signal_ready
        # The command is inside this token: anything it starts that would take tokens must not wait for
        # more while holding this one, and a sweep under it runs at this one-token width.
        if [ "$covered" = 0 ]; then
            export CAMEL_TOKENS_COVERED=1 CAMEL_TOKENS_HELD=1
        fi
        # The per-case path pays the extra `exec` only when its class asks for a lower priority.
        if [ "$lower" = 1 ]; then exec nice -n "$NICE_N" "$@"; fi
        exec "$@"
        ;;
    self-test) self_test ;;
    *) die "unknown command '$cmd' (take, take-up-to, run, run-quiet, serve, lease, install, show, self-test)" ;;
esac
