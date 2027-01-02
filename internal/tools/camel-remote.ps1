# The gate entry: build and run Camel's plans (and its static checkers) on the build host.
#
# This workstation does not compile Camel (its Windows build takes the machine down), and the plans
# need a real toolchain, so every reading of "is this tree green" is taken there. This script is the
# one place that moves a tree to the host and starts work on it; nothing else in the repository
# reaches the host for a build or a plan.
#
# --- this file is the gate's only entry -------------------------------------
# 闸门入口只认 `internal/tools/camel-remote.ps1`；`<worktree root>/camel-remote.ps1` 是历史遗留副本，不要用
#
# Copies of this script were once kept at each worktree's root, from before the machine-specific
# values moved into camel-gate.local.json and before the -NoBuild guard could name the build
# configuration. Such a copy is wider than this file on three counts, and it says none of them: its
# guard has no `--config` to pass, so `-Build debug -NoBuild` verifies and accepts an install built
# Release (the options fingerprint it compares is a Release one); the plan's stderr is not brought
# back, so a plan that wrote only its reason to stderr reaches the caller as a bare non-zero exit;
# and the host, the bare repository, the panel's state file and the libstdc++ directory are baked
# into it, so a run from another machine or another host reaches the one it names. A lane that runs
# the copy therefore believes it ran the gate while it read a different, laxer reading.
#
# What a run does, in order:
#   * pushes the worktree's branch to the host's bare staging repository, writes the uncommitted
#     changes with `git diff HEAD --binary`, and tars the untracked files;
#   * sends the patch, the tar and the shell script that drives the host in ONE scp, because every
#     ssh/scp pays for a connection and the Windows client has no ControlMaster to amortise it;
#   * on the host: takes the checkout's lock, drops the checkouts whose local worktree is gone,
#     puts the checkout on this run's commit, applies the patch, unpacks the untracked files, then
#     builds, runs the plans and runs the checkers;
#   * streams every line back, splits the run's clock into transfer / build / plan, publishes each
#     phase to the panel's state files, and exits with the build's or the plan's own exit code.
#
# The host keeps one checkout per worktree name for its **sources**, and one tree per **build slot**
# for the `build/` and `out/` that a build writes (`~/<workroot>/.slots/build-<slot>/`, four of them,
# shared by the lanes). A checkout holds no build output, so it is cheap to keep, and a slot's tree is
# the build directory every lane that takes that slot reuses: `cmake` records the absolute path of the
# source directory in its cache, so a slot's tree is always filled at the same path and the sources
# are copied into it before the build. Three things keep that affordable, and they matter more as the
# number of worktrees grows:
#
#   * a run whose tree is clean and whose host checkout already sits on that exact commit skips the
#     fetch, the checkout and the patch -- an unchanged re-run costs one ninja pass and the plan; the
#     host checkout is still put back on the commit (reset --hard, clean), and what that discards is
#     named in the run's output and its provenance line;
#   * at the start of each run the host removes the checkouts whose worktree no longer exists here,
#     prunes day-old scratch directories under /tmp, prints the free space it has, and refuses to
#     build under `-MinFreeGb` (five GB unless the run names another bound). Under `-ReclaimBelowGb`
#     (120 GB, never less than `-MinFreeGb`) it first reclaims the idle readings (see
#     `reclaim_readings`) and the checkouts no run has touched for six hours (see `reclaim_idle_checkouts`),
#     because the alternative is that every lane waits on one lane's finished build. A run that is
#     still under the bound after the reclaim is refused, and the refusal names the five directories
#     under the work root that hold the most, so the disk is freed where it is taken. What it never
#     reclaims is a checkout a run holds or is inside, a `merge-seat-*` checkout, or anything the disk
#     guard's own bookkeeping lives in; `-DryRun` prints that list and removes nothing.
#
#     A checkout now holds sources only: the 130-220 MB of `build/` is in a slot's tree, and there are
#     three of those by construction. Nothing sweeps a slot's tree -- it is the cache the next lane in
#     that slot reads, and reclaiming it would reclaim the very thing this layout exists to keep.
#
#     A checkout is removed only when the readings agree: for the sweep above, this machine's
#     `git worktree list` answered and does not name it, no directory of that name is left beside
#     the worktrees, and nothing on the host is using it (its
#     per-checkout lock is free, no process's cwd or executable is inside it, it was not written in
#     the last ten minutes). A reading that failed is never read as "gone": the run then removes
#     nothing and says why. `internal/tools/camel-remote-cleanup.test.ps1` is the proof of that;
#   * `-Clean` drops one checkout by name when a task is finished. It drops that lane's sources and the
#     `build/` of the build slot this checkout's last run used (`.slots/build-<slot>/build`, read from
#     the run registry; no other slot is touched, and a slot another run holds is left alone). One line
#     says which directory went and how large it was.
#
# Exit code is the exit code of the build or of the plan run, or 11 when a check that decides came back
# red. A report-only check is not in it: a reading that came back is a reading, and a check that does
# not decide keeps its own exit code in its entry of the run's `checks` with the reason it gives for
# not deciding (see "-Check runs the repository's own checkers there"). 6 means the tree under test
# changed while the run held it, or the probe that reads that could not read it (see "the tree under
# test is the tree this run handed over"). 5 means the gpu observation read a case red
# that its baseline does not name (see "the gpu layer is observed, and never gates"; the known reds
# never decide a run). 4 means the -NoBuild guard refused before anything ran; 3 means the host is
# short of disk; 2 means the worktree, the push or the transfer failed, -Check named a checker
# that does not exist, or `-Plan` named the whole plan tree without -Tier naming a layer of it (that
# refusal is about the target and is printed before anything is pushed; see
# `camel-remote-targets.ps1`, which also says why it is not a `--changed` refusal).
# It is also the code a run exits with when the host staging is not the repository's `integration` tip
# and could not be brought forward (`Sync-StagingIntegration`): that refusal prints both sides and
# measures nothing.
#
# 8 means **the host checkout could not be updated**: the `git fetch` or the forced checkout that
# brings the host's copy to the commit this run pushes failed there (typically `cannot lock ref` from
# a renamed lane branch, whose stale `refs/remotes/origin/tmp` file is in the way of `origin/tmp/<leaf>`).
# Nothing was built and nothing was planned, so this is not a verdict about the lane's change either
# way; it is a host-checkout problem, it is printed with git's own first line first, and `-Clean` then
# a re-run is the next step. It had been `exit 2`, the class of "the worktree, the push or the transfer
# failed", whose summary (`state=read buildJobs=not built planJobs=no plan`) reads like a build that
# gave no verdict -- the misreading this code exists to end.
#
# 7 means **the reading is complete and the exit code was not obtained**, which is neither a pass nor
# a failure. It is the run that printed every line it had -- [provenance], [SUMMARY], [SPLIT] -- and
# then did not close: the closing session outlived its own work (`exit` ends the remote shell, not
# the stdout fd the run's descendants inherited), so for a while the exit code and the registry entry
# went missing together. The run now carries its code in-band
# (`__CAMEL_REMOTE_EXIT__=`, its last line) and the finish has a deadline
# (`-FinishTimeoutSeconds`); a finish that misses the deadline keeps the readings and reports this
# code. Readers must treat 7 as its own state: not a green (nothing says the run's checkers were
# green), not a red reading (the readings are all there and can be compared), and exactly the reason
# a reading may be kept with `exit=unknown` and no push may follow it. The registry entry says
# `exit=7 phase=unknown`.
#
# 10 means **this run was asked to stop and said so itself**: a `-Cancel` wrote a stop request naming
# the run, the run read it in the loop that was already waiting on its stream, ended that side, printed
# `state=cancelled` and exited 10. It is not a red build and not a reading: what it printed before the
# stop is above, and a caller that only needs to know "no verdict" has its answer. The `-Cancel` is the
# other half: it writes the request and waits, and only a run that does not answer within the grace
# gets the old ending (freeze, TERM, KILL) -- that one is recorded as `cancelled-forced`, a different
# word because nothing in it was the run's own answer. A forced end is never 10 at the run's own
# hand: the process was killed, and its exit status is the killer's.
#
# --- where the machine-specific values live ---------------------------------
# Nothing in this file names a host, a drive or a user's home. The ssh alias, the ssh/scp binaries,
# the directory holding the panel's state files, and the host's own layout (work root, bare
# repository, toolchain prefixes) come from camel-gate.local.json beside this file, which is
# git-ignored; camel-gate.example.json shows its shape. A run that cannot find a setting it needs
# stops with exit 2 and names the file, rather than guessing and reaching the wrong machine. The
# same settings can be overridden for one run by the matching parameter.
#
# --- the staging push -------------------------------------------------------
# The push is forced, and the ref is left in place afterwards: the host fetches it just-in-time and
# keeps its own branch, and the ref is what makes the next push of the same branch incremental. The
# force is what makes a reused name at another commit a push rather than a refusal; it is also why
# keeping the ref is harmless, since a ref that no longer matches is overwritten rather than refused.
#
# --- -NoBuild is guarded ----------------------------------------------------
# A build writes out/<tag>/build-info.json -- from scripts/collect-out.js, through
# scripts/common.js: writeBuildInfo -- recording the HEAD it was built at, whether that tree was
# dirty, a SHA-256 over the content of every path the build reads (src, include, modules, tools,
# stdlib, ... -- `BUILD_INFO_ROOTS` and `BUILD_INFO_ROOT_FILES` in scripts/common.js), and the build options it compiled with
# (scripts/common.js: buildOptions: the `-D` values a build would pass, the two environment
# overrides cmake/Options.cmake honours, the platform and the compiler selection). `-NoBuild`
# compares that stamp with the checkout it is about to verify, on the host, before the plan starts:
#
#   * same content, same options -> nothing is printed and the plan runs (a correct run gains no
#                          noise);
#   * different content -> exit 4, with both revisions (HEAD + dirty state), both fingerprints and
#                          the source files that moved;
#   * different options -> exit 4, with both fingerprint hashes and every option that moved
#                          (`ENABLE_FASTVM_JIT: built OFF, a rebuild would use ON`): the sources are
#                          the same bytes, but a no-JIT install and a JIT install are two different
#                          binaries and reusing one for the other answers a question the tree never
#                          asked;
#   * another configuration -> exit 4 for the debug tag only, which is the one tag the configuration
#                          follows from (out/debug is the Debug build); out/latest holds Release and
#                          RelWithDebInfo, so no `--config` is passed there and `-Build debug
#                          -NoBuild` keeps verifying out/debug without building;
#   * no stamp, or a stamp from before the option record -> exit 4: it cannot be proven to match,
#                          so it is refused rather than trusted; build once without -NoBuild;
#   * -AllowStale       -> the mismatch of THIS tree's own out/<tag> is still printed, followed by
#                          "continuing anyway"; the run proceeds (explicit, loud, and never implied).
#                          It does not reach an install outside this run's tree: another checkout's or a
#                          slot tree's build is another tree's reading, and the run is refused with that
#                          path named, whatever the build type.
#
# Why content and not the commit: a commit that only touches docs/, test/ or scripts/ changes HEAD
# but not one byte the build consumes, and refusing there would train people to pass the override.
# test/ and docs/ changes are meant to take effect without a rebuild (a test case is read at plan
# time); `-NoBuild` reads out/<tag>/stdlib, which the build copies from stdlib/, so a stdlib/ change
# does move the fingerprint.
#
# `-Build debug` makes the plan runner read out/debug (`--build debug`), so the guard checks
# out/debug; every other run checks out/latest -- the guard checks the install the plan will actually use, not the one the last
# build wrote.
#
# --- which install `-NoBuild` reads ----------------------------------------
# out/<tag> in this checkout is the first place the guard looks, and it is not the only one. A tree
# that was renamed, or removed and cloned again, keeps the install of the same sources under its old
# checkout name -- the worktree pool is where that happens (`~/camel-work/*`). So when out/<tag> does
# not hold a build of these sources, the guard searches every other checkout's out/<tag> and takes the
# one whose stamp matches this tree's content (`scripts/build-info.js check --install <dir> --root
# $R`), which is what makes an install this tree's: the bytes it was built from, never its directory
# or its branch name. Nothing found is exit 4, and the message lists every path searched and what was
# wrong with it -- a search nobody can audit is a search that did not happen.
#
# An install found that way is read for the whole run: the plan is handed `--camel <path>/bin/camel`
# (so the provenance line names the install its reading belongs to), out/<tag> is pointed at it while
# the run lasts so the checkers that name out/<tag> read the same install, and the link is removed
# with the run. The run's header names the path and says the match was by fingerprint.
#
# --- a build that makes no step is not a failed build ----------------------
# A `-Build` run on a tree that is already the latest compiles nothing, and that is a reading, not a
# failure: the build says `BUILD_STEPS steps=0`, the run prints that the tree is already the latest,
# the plan runs against the install already there, and the exit code is the plan's and the checkers'.
# `state=build-not-made` is for a run that has nothing to read; this one has its plan.
#
# --- the build configuration is the profile build unless a caller says otherwise -------
# `-Build` names the configuration by the build command's own name (`release` = `npm run build`,
# `debug` = `npm run debug`, `profile` = `npm run profile`) and `-Config` by the CMake name
# (Release, Debug, RelWithDebInfo); the two are derived from each other, and naming both and meaning
# two different configurations is exit 2 before anything runs. A run that reads a plan (`-Plan`,
# `-Changed`) must name `-Build` itself, `-NoBuild` runs included (there it names the
# install tag read): without it the run is refused with exit 2 before anything is synced or built,
# because the promotion's readings are `release` and a profile reading skips the entries that only run
# on release. A run that reads no plan (`-RunCamel`, a pure build, `-Check`, ...) with neither named
# builds **RelWithDebInfo**: the diagnostic counts (`if constexpr`/`NDEBUG` paths) are folded out of a
# Release build, so a gate that only ever built Release read the diagnostic promises in their
# refusal branch alone and never in their accepting one -- the merge gate now reads the profile
# build, and `-Build release` is how a caller that wants the faster Release build says so. The
# profile build is the slow one (about 290 s on the host plus a 28.9 s cache layer), and that
# slowness is a cost of the reading, not a reason to quietly build Release instead.
#
# The run prints its configuration on its second line (`build configuration: RelWithDebInfo
# (-Build profile)`) and the switches that decided what ran on the third, so a log never has to be told
# from another configuration's by its speed, nor from another command line's by guesswork.
#
# A run that names its build reads a reading of that build, and `-NoBuild` is where the two can part:
# the install on the host is whatever build it is. So a named `-Build`/`-Config` is passed to the guard
# as the configuration this run is about, and an install of another one refuses the run (exit 4) with
# `binaryBuild` naming both lines rather than measuring the other build under this header. A run that
# names neither keeps the fallback and no configuration claim: out/latest holds Release *and*
# RelWithDebInfo, and a lane's `-NoBuild` re-run is a reading of whichever is there.
#
# A checkout that predates the guard has no scripts/build-info.js: the run prints a warning that it
# cannot be verified and continues. That is the one honest hole: an old branch cannot be guarded, and
# refusing would block every old worktree. With git unavailable the stamp records no revision and
# says so; the fingerprint still works (it is file content), so the guard stays effective.
#
# --- the tree under test is the tree this run handed over --------------------
# A build or a test that writes a tracked file changes, without saying so, both what is compiled and
# what is asserted: the reading this run reports is then a reading of a tree that is not the commit
# it was given. That is not hypothetical. `npm run build` ran `scripts/diagnostics-catalog.mjs
# --generate` before CMake configured, and on a registry.tsv that had moved ahead of its tables it
# rewrote `src/kernel/core/error/diagnostics/messages/semantic.cpp` (md5 045daa5c… -> a5a33101…)
# inside the build: the build was green, and `--check` on the commit it was given was red, and no
# run ever said so.
#
# So the host reads one thing twice, in the checkout it builds and tests (`$R`):
# `git status --porcelain --untracked-files=no`, once at hand-over -- after the checkout, the patch
# and the untracked files are in place, so a lane's own uncommitted change is the baseline and not a
# finding -- and again after the build and after the plan. Only lines that are *new* against that
# baseline are reported, so this measures "written during this run" and not "dirty when it started".
#
#   * only tracked paths are asked about (`--untracked-files=no`): build outputs are ignored or
#     untracked by construction, and a wall that reds on them is one readers learn to skip. The
#     files that must be caught are the *tracked* generated ones (`registry.tsv`, `semantic.cpp`),
#     because those are what gets compiled;
#   * the names are printed, not just the fact: "a tracked file changed" sends the next reader to
#     `git checkout -- .`, which erases the reading and leaves the writer in place, while the name
#     points at the generator that wrote it;
#   * a probe that could not read its own status is red, never green -- an unread reading is not a
#     clean tree;
#   * the after-plan probe is not taken under `-UpdateGolden` / `-UpdateAstHashes`: those modes exist
#     to record into tracked files (the goldens, the AST hashes), so the run prints that it stood
#     down and why instead of reporting the recording as a defect. A silent skip would be a green
#     that proves nothing.
#
# The reading is `TREE_STATE=clean stage=after-build|after-plan` or `TREE_STATE=dirty` followed by
# one `[TREE]` line per file; a dirty or unread probe is exit 6.

# --- -Check runs the repository's own checkers there ------------------------
# The static checkers have to run against the tree this run just built and patched, and a lane that
# opens its own ssh session to do it carries a hand-written copy of every checker's command line
# (and of the environment it needs) that drifts from the repository's. `-Check <name>[,<name>]`
# runs them on the host instead, after the build and after the plan when one is given, and prints
# each checker's own stdout and stderr verbatim between a header naming it and a footer naming its
# exit code:
#
#   * the names are the table below, and every entry is the invocation the repository already uses,
#     so a lane runs what the gate runs and not a paraphrase. `-Check all` runs all of them in order,
#     except the entries marked `planStage`: those read the plan stage's own record and are asked for
#     by name beside the plan they read (`-Plan <target> -Check plan-debt`), because a check with no
#     reading of its own must refuse rather than pass over nothing;
#   * `all` is therefore the static layer and not the whole table, and the closing summary says which
#     entries that leaves out instead of leaving it to the reader: the line after "N run" names every
#     `planStage` entry this run skipped, and a run that named one prints that it is not part of
#     `all`. Both read the table as it stands, so a new `planStage` entry appears there by itself;
#   * there is a second marking that keeps an entry out of `all`, for the other reason a check can be
#     asked for by name rather than started by every gate: `namedOnly`. `e9-full` is that entry -- the
#     E9 differential at the tier its ratchet is defined at, 500 seeds and 31,680 cells, half an hour
#     on this host -- and it is out of `all` because a stage that every `all` started is a stage
#     people learn to skip, which is the same reason `test/tools/e9diff/README.md` gives for the tool
#     having no plan of the two slower tiers. Its reason is its cost, not a missing reading, so the
#     closing summary names it on a line of its own (`named-only check(s) not run by -Check all`)
#     rather than under the plan-stage line;
#   * an entry marked `reportOnly` is not a wall yet: it runs on every gate and prints one line a
#     lane can paste, `check=<name> findings=<n> mode=report`, where the number is the checker's own
#     count and never a second count kept here. Its exit code does not decide the run's, so `-Check
#     all` stays green while the number is still coming down; the closing summary tags it `report
#     only`, because a red check that does not fail the run must not be read as a green one either.
#     An entry becomes a wall by losing that marking, and the checker's own `--enforce` is the mode
#     it then runs in;
#   * one entry rides every run that takes a reading and is not left to `-Check`: the citation walk
#     (`check-doc-links --citations`). A citation that names a file or a symbol the tree does not
#     have is a broken promise inside the tree this run just measured, so it cannot be a question
#     the caller may leave out -- see the section "the citation walk is not a check somebody asks
#     for" below for the two citations that survived because it was. It is still the same table
#     entry (one invocation, no paraphrase), and it is a wall, not `reportOnly`;
#   * the stages are build -> plan -> checks, so one call answers both questions and a failing plan
#     still gets its checkers (their readings are not thrown away with the plan's);
#   * the run's exit code is the plan's (or the build's), never a checker's: each checker's own code
#     is in its entry of the run's `checks`, with the lines it printed, so "the reading came back"
#     and "a checker is red" are two readings and not one number. A name this script does not know
#     is still exit 2 before anything runs: a check that was silently skipped is a green that proves
#     nothing;
#   * -NoBuild's guard runs before the checkers, exactly as it does before a plan, so a checker that
#     reads the install cannot be pointed at another tree's build.
#
# The entries marked `compiler` start the tree's own `camel` binary, so they are pointed at this
# run's install with `--camel out/<tag>/bin/camel` -- the tag the run built and -NoBuild guarded,
# not the default. A current install carries the toolchain's libstdc++.so.6 in its `libs/` and
# finds it through its own `$ORIGIN` rpath, so no stage needs a library export of its own; the one
# global export further down serves older installs still sitting in host checkouts.
#
# --- the gpu layer is observed, and never gates a known red -----------------
# test/plans/gpu is in no timed gate. The fast layer is test/plans/smoke + test/plans/feat, and
# `gpu/**` is under neither, so the red cases of test/plans/gpu/tiles.plan.toml -- bit-exactness
# assertions that move with the driver and with whoever else is on the card, plus cases that have
# been red long enough that nobody remembers them being green -- were read by no gate at all. They
# ran only when a -Changed directory rule named that plan file, and a plan file named as a target
# was read at the layer too, so nothing skipped the layer for them. A red nobody reads is not one that
# was decided; it is one that was never looked at.
#
# So the gate reads them, and decides only what is news. `gpu-plans` borrows the `reportOnly` *line*
# shape of the table below -- one machine-readable line, and no exit code out of `checkfail` -- but
# not its answer: the row it writes decides, because that row is the reading this layer has to give.
# It is a plan run and not a checker, so it is emitted as a block of its own after the checkers
# instead of a table row. `N run` in the closing summary is the static layer's count (the rows `-Check all` runs), and
# one more row would have changed a number every lane compares. The number it prints is the
# runner's own [SUMMARY] reduced to one line, never a second count kept here, and it is `unknown` --
# not zero -- when the runner printed no summary at all. It runs at the caller's -Jobs, capped at
# eight, after the checkers, and under the test slot like any plan run: it *is* a plan run and not a
# reader of one, so it runs under the plan's own slot.
#
# Its reading never reaches the run's exit code. The exit code answers the question the gate asked --
# a build, a plan, and now a check that decides -- and a red of the gpu layer is not that question:
# it is a red, written into the run's own reading and compared by the promotion against the previous
# reading. A gate whose exit code means "this layer is red" and whose row means "this layer is red" has
# said it twice, and the second time it is a number nobody can tell from a broken connection.
#
# What it prints is `check=gpu-plans total=<n> pass=<n> fail=<n> skip=<n> red=[<names>]
# red_more=<n> seconds=<n> state=<read|noslot|nosummary|not-applicable> mode=report`. `state` says
# whether the layer was read at all: 'noslot' is a layer that never started -- the runner exited 2
# having taken no reading (no reading, and no red invented from it); 'nosummary' is an
# observation that could not read its own runner, and 'not-applicable' is a host with no CUDA device
# (see below).
#
# --- whether the host can be observed is the host's answer, not the caller's --
# The gpu layer is observable only where there is a device to observe it on, and that is a fact about
# the machine. So the run script asks the host for a device once, with the tool that already answers
# that question -- `test/tools/have-cuda-device.mjs`, whose answer also drives the gpu plans' own
# `skip_unless` -- and the answer decides, in that one place: with a device the sweep below runs; with
# none, the run prints one line naming the probe's own sentence (no driver, no visible device, or a
# device held by another process are three different answers and are kept apart), emits
# `state=not-applicable` with nothing in it, and does not sweep. A probe that never started at all --
# the runner took no reading -- is not that answer: it reads `state=noslot`, a reading that was not
# taken, and decides nothing either. Nothing is compared with the baseline,
# nothing reaches the exit code, and the reading carries a row with `status: skipped`, `severity:
# none` -- the shape of "asked, and the answer is about the machine". The row still decides: what it
# decides is the reading, and "asked, and there is no device to observe" is a reading. There is no
# switch: a caller that could declare the host's hardware would be a second place where the same fact
# is recorded, and the two would drift. On such a host the sweep is not merely useless -- its red set
# moves from run to run (the same host named 13, 18 and 12 cases in three runs an hour apart), so a
# ratchet over it would put the machine's noise in front of the code's.
#
# --- a device that is there is not always a device to read --------------------
# A CUDA card is shared hardware, and a *timing* taken on it while another process holds memory or
# runs kernels on it is a reading of the machine as well as of the code -- the same reason a timing
# taken above the host's core count is not a timing, and judged by the same function
# (`test/tools/load-comparable.mjs`, whose `device` half reads the cards the gpu plans name in
# `--devices`; only those are judged, because a card this run never touched being busy says nothing
# about its reading). So the host prints one `check=<name>-comparability` line before it sweeps, and
# the local side prints it beside the reading: it says what a timing from that window is worth.
#
# It does not stop a *functional* result being judged. Whether a case's output is right, and what it
# hands back, does not change because somebody else is using the card, so a functional failure is red
# in a quiet window and in a busy one. Two things follow, and they are the whole of this rule:
#
#   * a case the machine *refused* -- CUDA out of memory, the device not there, the driver saying the
#     resource is busy, a `#gpu` scope this machine cannot run (`GpuScopeUnsupported`: the case never
#     reached a card) (`camel-remote-checkers.ps1`, `Get-CamelGpuOutcome`, and the host's refusal
#     table) -- did not run. It is neither red nor green: it is `refused`, named with the driver's own
#     words, and it never reaches the ratchet. Calling it red would spend a person's afternoon on a
#     co-tenant; calling it green would hide a case that never ran;
#   * a failure whose own reading is the case's *timing* -- the runner's `below the 4x margin`
#     sentence, whose figures are the case's own CPU and its bound -- did not measure in a window the
#     comparability line calls not comparable. The figure states the scheduling the case got, so it is
#     neither red nor a pass: it is `incomparable`, named with the two figures the case's own
#     `meta.json` holds, and out of the red set exactly as a refusal is;
#   * everything else that failed is a red, compared with the baseline and decided by the ratchet
#     below -- in every window. That is what keeps this from becoming "the layer is never judged" on
#     a host that is always busy.
#
# A window this code cannot read (no `nvidia-smi`, no load figure) is "not read", never "idle": a host
# the tools cannot read must not silently excuse its reds, and the comparability line says so.
#
# --- and the ratchet is what keeps it from being background noise -------------
# A report-only reading with no ratchet is a reading nobody has to act on: the layer could grow a new
# red every week and every gate would still be green, and a list that is allowed to grow is a list
# nobody reads. So the red set is compared with one that was written down,
# `internal/tools/gpu-plans.exceptions.txt` (one case name per line, `#` for provenance, the same
# plain-text shape the repository's exception lists use), and the comparison is the hard part of the
# rule:
#
#   * a red the file names is a known red: printed on every gate, and it decides nothing. It is
#     known because a GPU reading depends on the card, the driver and the co-tenants (docs/
#     test-plans.md, "CUDA visibility", and "A card that is not device 0"): a bit-exactness assertion
#     that fails on this host must not block a merge;
#   * a red the file does not name is news, and news is what this row exists to say: it is printed,
#     written into the run's own reading, and compared by the promotion against the previous reading.
#     The file says what was red when it was written, so a case that is red now and is not in it is a
#     change -- and a change is what a gate is for. `red_more>0` (a reading that named only part of its
#     reds) is news too: the names it did not print are exactly the ones nobody would look at, so the
#     comparison refuses rather than passing over them;
#   * a name in the file that is no longer red is accepted as it is, and the run says the file can be
#     trimmed. A fix must not have to wait for the bookkeeping to land in the same change, and a
#     stale entry is not a failure -- it is a line to delete;
#   * a sweep that was never taken (`state=noslot`) decides nothing and says so; a sweep whose runner
#     printed no summary (`state=nosummary`) is a fault in this observation, printed as one, and it
#     decides nothing either; and a host with no CUDA device (`state=not-applicable`) was not swept at
#     all, so there is nothing to ratchet. Cases the machine refused are already out of the red set
#     before this comparison, so they are not names in it and cannot become news.
#
# None of these answers is an exit code: the run's exit code is the plan's and the build's, and the
# gpu reading is a red in the run's own reading whether or not the sweep could be read.
#
# **This does not stand in for the fix, and it does not guard the layer.** The line makes a red gpu
# case visible, the ratchet makes the *next* one visible without a person watching, and nothing here
# repairs a case: the names in the baseline stay red until someone fixes them. The layer becomes
# guarded by fixing them and trimming the file to empty; only then is this observation a wall, and it
# becomes one by having nothing left to report, not by losing `reportOnly`.
#
# Two selection traps, each of which would print the same false green this line exists to remove:
# `test/plans/gpu` is a directory, so it is read at a tier, and the default tier is `fast` while the
# cases this observation exists for are `tier = "slow"` -- so `--tier all` is passed rather than the
# caller's `-Tier`; and a run that selected nothing prints the same three numbers as a green one,
# which is why the reading above is `unknown` when there is no summary line to reduce.
#
# --- the plan's stderr travels with its stdout ------------------------------
# A plan's reason for being red is written to stderr by the runner ("this run selected no test at
# all", the ENOENT stack of a mistyped plan path). That reason has to arrive, or a red gate hands
# back an exit code and nothing a reader can act on -- indistinguishable from a run that measured
# nothing. So the plan is started with `2>&1` on the host, before anything leaves this script:
# the reason then travels on the same stream as RUN_EXIT and the markers, in the order it happened,
# instead of as a second connection-level side channel that arrives interleaved or not at all.
#
# --- what the panel sees ---------------------------------------------------
# The desk panel reads three files: build-state.json and test-state.json -- the same two the local
# helpers write, same field names, plus one extra field so the panel can tell a host run from a
# local one -- and run-registry.jsonl, one compact JSON line per run snapshot so several concurrent
# host runs are a list instead of one overwritten slot:
#
#   { "updatedAt": iso,
#     "holder": { "worktree": "verify", "config": "Release", "path": "<the worktree>", "pid": 123,
#                 "queuedAt": iso, "startedAt": iso,
#                 "done": 12, "total": 453, "phase": "compiling", "lastLine": "...",
#                 "remote": "<the host>" } | null,
#     "waiters": [ ... ],                 # never added here: a host run queues for nothing local
#     "recent": [ { "worktree": "...", "queuedAt": iso, "startedAt": iso, "finishedAt": iso,
#                   "exit": 0, "seconds": 120, "remote": "<the host>" } ] }
#
# The test file has the same shape, with camel-test.ps1's holder fields instead of config/done/total:
#
#     "holder": { "worktree": "...", "path": "...", "pid": 123, "queuedAt": iso, "startedAt": iso,
#                 "plan": ["smoke"], "target": "smoke", "tier": "", "jobs": 12,
#                 "phase": "running", "lastLine": "...", "remote": "<the host>" } | null,
#     "recent": [ { ..., "plan": ["smoke"], "tier": "", "remote": "<the host>" } ]
#
# `remote` is the host alias, so the panel shows one run per machine. The build holder is set before
# the first slow step (the push) and lasts through the host build; the plan then replaces it with a
# test holder. Every write takes the same Global\CamelBuildState / Global\CamelTestState mutex as the
# local helpers, so a local build and a host run cannot lose each other's update. A host run does NOT
# take Global\CamelBuildSerialized / Global\CamelTestSerialized: those locks mean "this machine's
# cores", and the work is on the host. It therefore never queues and never appears in `waiters`.
# Two host runs on different worktrees can run at once (the host serialises its own work); since the
# state files have one holder slot, the run that wrote the holder last is the one the panel shows,
# and a finishing run only clears the holder when that holder is still its own (same pid and remote).
#
# If the host run dies or this script is interrupted, the finally block clears the holder: a stale
# holder would tell the panel that work is still going on when it is not.
#
# --- usage ------------------------------------------------------------------
#
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree>
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> `
#        -Build release -Plan test/plans/feat/modules/graph.plan.toml -Jobs 8
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> `
#        -Build release -Plan test/plans/smoke/core.plan.toml -Jobs 1 -BuildJobs 6
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Build release -Plan smoke -NoBuild
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Build debug -Plan smoke
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Build release -Plan feat/opt -Check plan-debt
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Clean
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -NoBuild `
#        -RunCamel 'test/cases/foo.cml std::jgir canonical=true'
#   pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -NoBuild -RunCamel 'inspect --facts'
#
# `-RunCamel '<words...>'` is a read-only look at what the host's `camel` prints for one invocation. It
# uses the same sync, the same build (or, with `-NoBuild`, the same guarded install), the same checkout
# lock, build slot and test slot as a `-Plan` run, and then starts `out/<tag>/bin/camel <words...>` once,
# from the root of the host's tree. The words are split on white space and given to camel as its
# arguments, one each, with no shell in between. A word that looks like a path (it has a `/` or `\`, or
# ends in `.cml`) must be a relative path to something in the tree (an absolute path, `~` or a `..` part
# is refused before anything is sent); any other word (a subcommand, `key=value`, `--flag`, a pass name)
# goes through as written. stdout, stderr and the exit code come back and are printed, and are written to
# `test/results/fetched/<run>/run.stdout`, `run.stderr` and `run.exit`. The invocation is bounded by
# `-RunCamelTimeoutSeconds` (300 by default); one that is ended by it prints a line saying so, and the
# exit file holds timeout's code (124). It takes no part in the verdict: it writes no test record, the run's
# exit code stays the build's (2 when the reading did not arrive), and a tracked file it wrote is reported
# by the same tree probe that watches every run. It excludes every other way to name work for the run
# (`-Plan`, `-Changed`, `-Check`, `-Generate`, the two recording modes, `-FetchFile`) and is
# no part of any merge reading.
#
# `-Clean` is an action of its own, not a modifier that clears the tree before a run: an invocation
# that carries it drops the host checkout, keeps the readings, and returns. Naming it together with
# another action (`-Build`, `-Plan`, `-Entry`, `-Changed`, `-Generate`, ...) is refused rather than
# silently doing one of the two, the way an unknown parameter is refused -- one switch keeps one
# meaning, so a run that wants a fresh build asks for `-Clean` first and builds in a second
# invocation.

# Named binding only: a token that is not a switch must not become the next parameter by position.
# Without this, `-Path <worktree> smoke` binds `smoke` to -LocalConfig -- a run that looks right and
# reads another settings file, or stops with a message about a setting the caller never named.
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Mandatory = $true)][string]$Path,
    # The local settings file; empty means camel-gate.local.json beside this script. That file is the
    # only place a machine-specific value (the host, the ssh binaries, the state directory, the
    # host's layout) may appear -- see camel-gate.example.json.
    [string]$LocalConfig = '',
    # The directory holding build-state.json, test-state.json and run-registry.jsonl. Empty means
    # the local settings file decides.
    [string]$StateDir = '',
    # The build configuration. It follows `-Build` when `-Config` is not named (`release` ->
    # Release, `debug` -> Debug, `profile` -> RelWithDebInfo), and the caller may name either one;
    # naming both and meaning two different configurations is refused rather than guessed. The
    # default is the profile build: a merge gate that only ever built Release measured the diagnostic
    # paths compiled out (`if constexpr`), so the "two readings" promises about diagnostics were
    # only ever read in their refusal branch.
    [ValidateSet('', 'Release', 'Debug', 'RelWithDebInfo')][string]$Config = '',
    # The build the plan reads, handed to the runner as `--build <value>` (`release` = out/latest,
    # `debug` = out/debug). `-Build debug` both builds that install and makes the plan read it; a
    # layer never chooses the build (the runner has no debug layer: an entry that needs Debug says
    # `build = ["debug"]`). `profile` (the default) builds RelWithDebInfo into out/latest, and no
    # `--build` is passed for it: out/latest holds both Release and RelWithDebInfo, so the runner's
    # own choice reaches the same install (see "another configuration" above). A run that reads a
    # plan (`-Plan`, `-Changed`), `-NoBuild` included, must name it: it is refused with
    # exit 2 otherwise, and the promotion's readings are `release`.
    [ValidateSet('release', 'debug', 'profile')][string]$Build = 'profile',
    # One plan file or plan directory per element; empty means "build only".
    [string[]]$Plan = @(),
    [int]$Jobs = 8,
    # The width the build runs at. `0` (the default) builds at the fixed width of ten; a lane that
    # knows its work is low priority may name a smaller number. It is a number of its own and not the
    # plan's: `-Jobs` is how many cases run at once, and a build capped by it compiled one file at a
    # time (see "the build's width").
    [int]$BuildJobs = 0,
    # The layer the plan runner selects (`fast`, `slow`, `milestone`, `all`). There is no debug
    # layer: the build a run reads is `-Build`, and `-Tier debug` is refused by name below.
    [string]$Tier = '',
    # What the reading is, for the monitor: `merge` (the merge seat's reading of a branch or a batch),
    # `promote` (integration -> develop) or `lane` (anything else). Empty means `lane`. The monitor
    # judges the test phase of a merge and of a promotion against
    # different limits, and the slot alone cannot tell them apart (both hold the reserved one).
    [ValidateSet('', 'lane', 'merge', 'promote')][string]$Kind = '',
    # The dispatch id that carries the owner's approval of a full-tier or stress run
    # (`-Tier all`, a stress plan): forwarded to the runner as `--approved-by`, which enforces it.
    [string]$ApprovedBy = '',
    # Comma-separated back ends the plan run keeps (`--backends` of the runner): of the cases that run
    # over several back ends, only these copies start. Empty is every one (`all`) for plans named with
    # `-Plan`: a caller who names a plan is answered for the whole plan, and one who wants fewer copies
    # says which. Under `-Changed` empty leaves the choice to the runner, which reads every one when
    # the change touches a back end (`--list-backends`) and the tree's default back end otherwise.
    [string]$Backends = '',
    # Skip the build and run the plan against whatever is already built there. Refuses (exit 4)
    # when out/<tag>/build-info.json says that install was built from different sources; see the
    # header. `-AllowStale` overrides the refusal explicitly.
    [switch]$NoBuild,
    # Run -NoBuild even when the install was built from different sources. The guard still prints
    # the mismatch and says it is continuing; this switch is never implied. It speaks for this run's
    # own out/<tag> only: an install it finds in another checkout or in a slot's tree is refused by
    # path (exit 4), because a number read from another tree's build is not this tree's number.
    [switch]$AllowStale,
    # Run although this checkout's tool files are behind origin/integration's. The run prints a loud
    # warning; never implied (see camel-tool-version.ps1).
    [switch]$AllowStaleTool,
    # Push from a tree that has no push hook anyway. The push is then unguarded -- no arrival rule, no
    # develop lock, no merge record, no trace check -- and the warning says so. This is never implied,
    # and it exists because a machine that cannot install the hook must still be able to take a
    # reading rather than be locked out of one.
    [switch]$AllowNoHooks,
    # Drop this worktree's checkout on the host and the `build/` of the build slot its last run used
    # (`~/<workroot>/.slots/build-<slot>/build`, the slot recorded in the run registry; only that one
    # slot, and not while another run holds it), print which directory was removed and its size, and
    # stop. The branch itself lives in the bare repository and locally; only the compiled output is lost.
    [switch]$Clean,
    # Run the host's existing checkout, staging-ref, scratch and readings sweeps and stop, without
    # taking a checkout lock or a build/test slot and without building or measuring. This is
    # the build-host half of the scheduled cleanup: the workstation's `camel-auto-cleanup.mjs` asks
    # for it on an apply pass, and a person can ask for it on its own. It is an action of its own:
    # naming it with a run option is refused like `-Clean` beside a plan.
    [switch]$CleanupOnly,
    # The host cold-data entry (`scripts/host-cleanup-list.sh`), an action of its own: it builds and
    # measures nothing, and cannot be given beside a run option. `-HostCleanupList <host path>` judges
    # and lists one written list and moves nothing (the default); with `-HostCleanupMove` the same
    # list is moved into the directory the machine-local setting `coldMoveTarget` names (never a value
    # from this repository); `-HostCleanupCandidates <host path>` scans for the cold-rule candidates
    # and writes them as an explicit list, moving nothing. The list paths and the target are host
    # paths; see `internal/tools/README.md` and the script's own header for the rules.
    [string]$HostCleanupList = '',
    [switch]$HostCleanupMove,
    [string]$HostCleanupCandidates = '',
    # The disk guard's reclaim as a reading instead of a removal: when the host is under the threshold,
    # say which checkouts it would remove and how much that is, remove nothing, and stop before the build.
    # What it names is what the automatic pass itself would pick, because it is the same pass -- the switch
    # only turns its `rm` off. Refused with -Clean and -Cancel, which are removals of their own.
    [switch]$DryRun,
    # The free space a run requires on the host, in GB. Below it the disk guard reclaims the checkouts
    # no run has touched, and a run still below it after the reclaim is refused before anything is
    # built -- with the directories that hold the disk named, so the person who has to free it knows
    # where to look. Five is the bound every run was held to while the number was written into the
    # guard instead of passed to it.
    [ValidateRange(1, 1048576)][int]$MinFreeGb = 5,
    # The free space under which the host reclaims what is idle before the run, in GB. It is not the
    # bound a run needs (`-MinFreeGb`): reclaiming only when a run is about to be refused leaves the
    # shared disk full most of the time, and the walk over the readings then costs the run that
    # triggered it minutes on a disk with no room. Reclaiming while there is still room keeps it from
    # filling; a run under `-MinFreeGb` after the reclaim is refused as before.
    [ValidateRange(1, 1048576)][int]$ReclaimBelowGb = 120,
    # End the run that holds this checkout's lock on the host -- the one whose host, pid, run id and
    # start time the lock records -- and end this workstation's own side of it, so the host's
    # watchdog does not go on believing somebody is waiting for the reading. This is what a person
    # runs after a lane session was interrupted: killing the session leaves the host run alive (its
    # watchdog only acts when the process that started it is gone, and a workstation-side survivor
    # is enough to keep it waiting), and the checkout stays held while everybody else gets `exit 4`.
    #
    # It ends only what the lock names: the pid in the record, or when that pid is gone, the
    # processes that have the lock file open -- never a process by name. A checkout with no run
    # says so and exits 0, because "there was nothing to end" is not a failure.
    [switch]$Cancel,
    # Put the staging mirror's guard in place on the build host and stop: the bare repository's
    # `hooks/pre-receive` (`internal/tools/host-bare-guard/pre-receive.sh`) refuses a push to
    # `refs/heads/integration` and `refs/heads/develop`, and lets every other ref through. This is an
    # action of its own for the same reason `-Clean` is: it changes the host, not a reading, and a
    # reading beside it would be read as having measured something. It moves no branch: the two refs
    # are printed before and after the install, so the transcript shows they did not move.
    [switch]$InstallHostBareGuard,
    # With -Cancel, end the run holding THIS checkout's lock on the host, named by its checkout
    # (the leaf of -Path, which is also the checkout's name there). This switch names a *different*
    # checkout for the case where the tree that started the run is itself gone or is not the one
    # this command can be run from.
    [string]$CancelCheckout = '',
    # With -Cancel, end only the run of this id (`<pid>-<time>`, as the registry and the checkout's
    # lock name it), and leave the other runs of the same checkout alone: how an older run is dropped while a newer one waits.
    [string]$CancelRun = '',
    # Diagnostic build: assertion stack traces on (`npm run build -- --stack-trace`). Off by default;
    # **its readings do not decide green or red** -- use it to read a trace, then rebuild without it.
    # The switch is spelled -StackTrace; its variable has another name because $StackTrace is a
    # PowerShell automatic variable, set to the trace of the last error, which turns a test of the
    # switch true in a run that never gave it.
    [Alias("StackTrace")][switch]$DiagnosticStackTrace,
    # Compile check: build the Release configuration with CAMEL_PROFILE_BUILD=1, for every target, to
    # answer only whether the commit still compiles and links. Release's own flags are its flags (no
    # debug information), so each command line is the same commit's Release build's but for the one
    # definition and the Release objects answer it from the shared cache; `--compile-check` of the
    # build script turns the macro on and records it. It collects no install and drops the Release
    # outputs it compiled, so the next ordinary Release build compiles its own objects; the slot's
    # other configurations are untouched. It is a build-only mode: no plan, checker, recording or
    # -NoBuild, and the configuration must be the profile one. Off by default; a normal profile build
    # is unchanged.
    [switch]$CompileCheck,
    # A passing case keeps what it printed, as a failing one does (`--keep-output` of the runner). For a
    # reading that counts how often a case fails: the failing runs alone are a numerator without a
    # denominator. Off by default; it changes what is written, not what is run or judged.
    [switch]$KeepOutput,
    # Instrumented build: `thread` (ThreadSanitizer) or `address` (AddressSanitizer), passed to the
    # build script as `--sanitize <value>` and installed into its own `out/sanitize-<value>` --
    # never over `out/latest`, because an instrumented binary is a different build and the next
    # plain run must not read it as the release one. The value also reaches the build stamp
    # (`scripts/common.js: buildOptions` records `CAMEL_SANITIZE`), so a `-NoBuild` run without this
    # switch is refused the instrumented install by fingerprint rather than reusing it, and one with
    # it looks in `out/sanitize-<value>`. Off by default; **its readings do not decide green or
    # red**, as with `-StackTrace`: an instrumented build is slower, and a failure it reports is
    # the instrument's to read first.
    [ValidateSet('', 'thread', 'address')][string]$Sanitize = '',
    # Print the transfer's own breakdown: one line naming every segment between the run's start and
    # the host's `__CAMEL_REMOTE_SYNCED__`, and one naming what travelled. The verdict line splits a
    # run into transfer / build / plan, and "the transfer took 18 s" is a number a reader cannot act
    # on -- it is a push, one scp, and everything the host does before it says it has the tree.
    # Off by default: a run whose output is a reading must not grow lines because a diagnostic
    # exists. With the switch off no mark is taken locally and the host script carries no timing
    # code at all (`PHASE_TRACE` below), so the default output and the host's work are unchanged.
    [switch]$TracePhases,
    # Run the plans the change touches instead of a written list: `node scripts/test.js --changed`,
    # with `origin/develop` as the base unless -ChangedBase names another revision. This is the
    # per-merge gate; the full fast layer is for batch points, not for every merge.
    # The change is listed *here*, where the base branch exists, and travels with the patch as
    # `--changed-files`: the host holds the lane's commits but not the base branch (the staging
    # repository is not upstream and the host reaches no upstream), so a selection made there
    # answered "cannot read origin/develop" and every gate run took the widening to the whole fast
    # layer without printing a symptom. A base that cannot be read here is exit 2 before the push,
    # naming the base and the layer it declines to run; it is never a run of the whole layer.
    [Alias('Changed')][switch]$ChangedArg,
    [string]$ChangedBase = '',
    # Environment variables for the test on the host, `-Env CAMEL_ALLOCSHIM_SITES=a.cpp:12`: the
    # allocation shim's settings and the other forensic tools' (names starting with `CAMEL_ALLOCSHIM_`)
    # and the test runner's own timeout scale (`CAMEL_TEST_TIMEOUT_SCALE`, the exact name and no other);
    # the two lists are in `camel-remote-args.ps1` and any other name is refused. `-Env A=1,B=2` is two
    # words. `TSAN_OPTIONS` and `ASAN_OPTIONS` are accepted **only under `-Sanitize`**: they tune the
    # instrument this run built, and without the instrument there is nothing for them to configure.
    [string[]]$Env = @(),
    # Rewrite the goldens of the named plans instead of checking them: runs the golden tool,
    # not the runner, because a golden mismatch cannot be fixed through the checking path.
    [switch]$UpdateGolden,
    # With -Plan: start only the entries named here (`<name>` or `<plan id>/<name>`, `*` is a wildcard,
    # comma-separated). Each word reaches the runner as `--entry`. Under -UpdateGolden no other entry's
    # golden is rewritten; in a checking run only the named entries are read, which is how a red case
    # is read by name. Without it, both mean every entry of the named plans. A word that names no
    # entry refuses the run, and the refusal names the entries nearest to it: the narrowing is never
    # widened into a run of the rest, and -Changed readings are never narrowed. A word
    # that names an entry of another layer is refused too, with the layer it belongs to and the -Tier
    # that reads it: the layer is applied before the names, so that entry selects nothing here.
    [string[]]$Entry = @(),
    # Re-record the front-end AST snapshot instead of checking it: runs
    # `test/tools/parsecheck/check.py snapshot --update` on the host, after the build and before the
    # plan, and brings `test/plans/feat/parse/golden/ast_hashes.txt` back into this tree.
    #
    # This exists because `-UpdateGolden` cannot record that file: `--update-golden` rewrites only
    # `kind = "snapshot"` goldens, while `frontend.ast_snapshot` is `tool = "python"` and the runner
    # never passes `--update` to it. A `.cml` case added to the tree therefore had no way of getting
    # into the record through the gate at all -- the record had to be made by hand on the host, which
    # a lane cannot do, and a lane that skipped it left a red window on the base branch. The record is
    # a file of *this* tree, so the tool runs where the sources are and the file travels back on the
    # same stream as the reading (base64, between two markers), which needs no second connection.
    #
    # The stage runs before the plan on purpose: the plan reads the record, so a record that failed
    # must stop the run rather than be read later as a plan that failed. `-Plan <the parse plan>`
    # beside it is the verification, and needs no separate call.
    #
    # It prints the build time of the binary it records with -- `out/<tag>/bin/camel-parsecheck built
    # YYYY-MM-DD HH:mm` -- because the one failure mode this stage cannot show on its own is a stale
    # binary: with `-NoBuild` beside it, the record is taken by whatever the host built last, which may
    # be days older than the tree asking for it, and the line then says `(NOT REBUILT -- may be
    # stale)` instead of looking like a fresh build. A record whose provenance is invisible is how a
    # golden gets silently re-recorded from the wrong parser.
    [switch]$UpdateAstHashes,
    # With -UpdateAstHashes, re-hash only these files (globs, repeatable) instead of the whole list.
    # `--only` restricts what is rewritten, not what the record must cover, so the check that follows
    # still reads every line: recording the whole list also *replaces* every line that no longer
    # matches, which would turn a golden into whatever the tree happens to produce, while a name
    # selected here can only move the lines it names.
    [string[]]$AstOnly = @(),
    # With -UpdateAstHashes, a `test/plans/feat/parse/golden/ast_hashes.txt` path this recording may
    # take the row out of (repeatable). A re-record is a whole-table rewrite: a row leaves the record
    # when the tree that records does not hold its file, which is how a bulk re-record on a tree
    # missing seven `.cml` files deleted their seven rows on 2026-11-17 (`agents/test.md`). The
    # write-back therefore refuses to drop a row while that file is still here, and refuses a bulk
    # re-record that drops any row at all; this switch is how a case that really is deleted leaves
    # the record, and each name is printed as it is written. Names are paths as the record spells
    # them (`test/cases/parse/x.cml`), and the host takes them as `--drop`.
    [string[]]$AstDrop = @(),
    # Run these of the repository's static checkers on the host, after the build and after the plan:
    # names from the table below, comma-separated, or `all` for every one of them. Each checker's
    # output is printed verbatim with its exit code, and the run exits non-zero when one failed.
    # `all` leaves out the entries marked `planStage` (they read the plan stage's own record and are
    # named beside the plan they read); the run's closing summary names the ones it left out.
    # An unknown name is exit 2 before anything runs; see "what the panel sees" and the -Check
    # section of the header for the stages and the exit code.
    [string[]]$Check = @(),
    # (The gpu observation has no switch. Whether this host can be observed at all is the host's own
    # fact, so it is read on the host -- by the run script's CUDA probe, the same one the gpu plans'
    # `skip_unless` uses -- and the run prints what the host answered. A caller never declares it.)
    # Carry one row per case back from the plan stage: `--list-known` goes to the runner, and the rows
    # travel on this run's own stream between two markers, after the plan's output and before the
    # checkers. The block's presence is the only sign the channel ran -- a consumer must not read a
    # transcript without one as "no reds" -- so the markers are printed exactly when this switch is
    # given and a plan was selected, and the run's own narration is printed unchanged either way.
    # The rows are what a reader compares case by case; nothing in this script reads them.
    [switch]$ListKnown,
    # Carry one whole-layer GC setting to the plan runner as `--gc-mode <value>`: `counts` adds the
    # collector's count check and needs the Debug build, `count` sets the collector to Count and prints
    # no counts report. It is a setting of a plan run, so it needs `-Plan` or `-Changed`; the runner
    # owns the selection, the rewrite and the attribution block. It is forwarded only: the runner
    # refuses a query form, and this script refuses it beside `-ListKnown` or
    # `-UpdateGolden`, whose runs carry no `--gc-mode`.
    [ValidateSet('', 'counts', 'count')][string]$GcMode = '',
    # Run the repository's generated-file step on the host and send each file back. The step is
    # `scripts/generated-files.json`'s own: every entry marked `host` names a file whose generator
    # needs the built compiler (`docs/stdlib-reference.md` compiles the examples it documents), so a
    # merge seat -- which does not build -- can only get it from here. For each entry the `check` runs
    # first: a file whose check passes is current and is not rewritten. A file whose check fails is
    # regenerated by its own `regenerate` command and checked again; a check that still fails names
    # the file and makes this run fail (exit 4), so a caller can use "rc=0" as its own exit
    # condition. The files travel back the way `-UpdateAstHashes`' record does -- base64 between two
    # markers on this run's stream -- and are written into `-Path` once the run has ended, so a
    # truncated stream writes nothing rather than half a page.
    #
    # It is a stage, not a selection: it excludes `-Plan`, `-Changed`, `-Check` and the
    # two recording modes. `-NoBuild` is the expected companion: the tree it reads is one another run
    # (the merge batch's) has just built, and rebuilding would measure a different tree.
    [switch]$Generate,
    # One read-only `camel` invocation on the host: `<file.cml, relative to the repository root> <pass
    # and arguments...>`. See the usage notes above `[CmdletBinding]`. Empty means no such invocation.
    [string]$RunCamel = '',
    # The longest the `-RunCamel` invocation may run, in seconds; it is ended when it passes it.
    [ValidateRange(1, 3600)][int]$RunCamelTimeoutSeconds = 300,
    # Which dirty tracked files a run may carry from the MAIN checkout. The patch this script sends
    # is `git diff HEAD`, i.e. the working tree, not the commit: a file somebody edited and did not
    # commit is built and measured as part of the change. In a lane's own worktree that is the point
    # -- the author is measuring the edit. In the main checkout it is never the point, because the
    # main checkout is where a commit is made, so a dirty file there belongs to somebody else's
    # unfinished work and a green gate would be reporting "measured" about a mixture of two changes.
    # A machine-local value (the gate settings file is git-ignored) usually belongs here.
    [string[]]$AllowDirty = @('internal/tools/camel-remote.ps1'),
    # The toolchain's libstdc++ directory, put first on the single LD_LIBRARY_PATH this run exports
    # (see the header). A current build carries its own copy in `libs/` with a `$ORIGIN` rpath, so
    # the export only serves the older installs still sitting in host checkouts. Empty means the
    # local settings file decides.
    [string]$LibStdCxxDir = '',
# A file inside this tree that the host sends back after the run: base64 between two markers on the
# same stream as RUN_EXIT, which is the channel `-UpdateAstHashes` already uses (one channel, so one
# place to fix it). Relative to -Path and it must stay inside the tree.
#
# What it is for: a check that needs two runs -- `-UpdateGolden` writes a record, the next run
# compares against it -- cannot leave the record on the host, because the host checkout is reset to
# the patch on every run: an untracked file written by one run is gone by the next (measured
# 2026-11-16: the golden written by `-UpdateGolden` was reported missing by the run right after it).
# Pair this with a path `.gitignore` covers (e.g. `out/trace-golden/...`), so a fetched record can
# never be committed by accident.
[Alias('FetchFile')][string]$FetchFileArg = '',
    # Read the fetched suffix from this invocation's own run directory instead of the live checkout:
    # `-FetchFile fail/<case>.<backend>/stdout.txt -FromThisRun` brings that file back from the run
    # this invocation just made. Every plan run is given its own name (printed as
    # `[camel-remote] run name`, handed to the runner as CAMEL_TEST_RUN_NAME), so another runner
    # invocation appearing later in the same host checkout cannot change which directory is read. If
    # the named directory is not there, nothing is fetched and no other run is read instead.
    [Alias('FromThisRun')][switch]$FromThisRunArg,
    # How long a wait for admission lasts, in seconds. There is one admission: a run holds one slot of
    # one kind at a time (`internal/tools/host-slots.sh`), and when every slot it may take is held it
    # waits, first come first served, for as long as it takes -- the tool reports the wait it had. A
    # test case never waits for anything of its own: the plan's width is `-Jobs` under the plan width
    # limit (sixteen for a promotion, eight otherwise), and its cases start as the semaphore frees
    # them. The lock of the
    # run's own checkout -- which two runs on one worktree cannot share -- is waited for with it only
    # when the caller asks to wait (`-QueueOnTreeLock`); otherwise a held checkout stops the run at
    # once. A wait that runs out on the lock is `state=noslot` and names the run that holds it. 300 s
    # is the shape every wait here has: a queue behind other lanes' builds is
    # waiting, not a failure, and a reading that was never taken is not a red. It is a number, not a
    # switch, because the one case worth measuring on purpose is the refusal -- a lane that wants to see
    # 'noslot' should not have to book a shared host for the length of a real build.
    # The default is this number and not zero on purpose: a wait that defaults to nothing is not a
    # default, and a caller that does not name the number must still be waiting when the slots are full.
    # 300 s is long enough for a queue behind a build and short enough that a wrong guess costs minutes
    # rather than a lane's whole evening.
    [int]$SlotWaitSeconds = 300,
    # Take the reserved slot of each kind (slot 0) instead of the lane slots (1 and 2). Only the
    # callers that must not queue behind a lane of this repository pass it: the merge seat, a
    # promotion, a bisect step and a revert. The tool does not guess it from a tree name -- the
    # caller says which of its own runs may not wait, so a renamed seat tree cannot silently drop to
    # a lane slot. A run that does not pass it may never hold slot 0, which is also what keeps a
    # lane run from sitting in front of the work everyone else waits on.
    [switch]$Reserved,
    # With -Reserved: still in front of the lanes, but in one of their build slots, never slot 0. A long
    # compile beside a promotion's own reading passes it, so a merge batch that arrives meanwhile finds
    # the reserved slot free.
    [switch]$LeaveReservedSlot,
    # Wait for this run's checkout when another run holds it, instead of stopping at once.
    #
    # Two runs on one worktree cannot share it: the second one's build replaces `out/latest`
    # underneath the first one's tests. Waiting used to be the only behaviour, and a run that waited
    # said nothing about who it was waiting for -- 1,200 s of a shared host went into a queue whose
    # holder was never named. A run that finds its checkout held now stops at once and names the
    # holder (pid, when it took the lock, its run id, its command line); waiting is what a caller
    # asks for, with this switch, and then it says once a minute how far it has got.
    [switch]$QueueOnTreeLock,
    # Start even when a run of the same worktree and branch is still in the registry. Without it that
    # old run is ended first, by `-Cancel -CancelRun`, and the line names which one; a lane is one run
    # at a time, and a second run on the same checkout would otherwise wait behind the same tree lock
    # (or, without -QueueOnTreeLock, stop as noslot) while the panel showed two live rows.
    [switch]$AllowParallel,
    # How long the *closing* of a finished run waits, in seconds.
    #
    # After the plan's own last line ([SPLIT], the runner's summary) the run is over; what is left is
    # the after-plan tree probe, the record stages, the checkers and the scratch removal, and then the
    # host prints the exit code and closes the session. On 2026-11-25 four runs printed [SPLIT] and
    # then never returned: the session waited for a channel that remote descendants kept open, the
    # line after the pipeline (`$code = $LASTEXITCODE`) never ran, and the reading was complete on
    # screen while the record, the exit code and the merge all said nothing happened.
    #
    # So the finish has a deadline, and only the finish: a plan is allowed to be quiet and slow (a
    # case that prints nothing for ten minutes is a reading, not a hang), and a run is never cut
    # before [SPLIT]. A finish that misses it keeps every reading it has and reports
    # `exit unknown` (exit 7), which is neither a pass nor a failure.
    #
    # Generous by default because `-Check clang-syntax` beside a plan compiles the tree after the
    # plan; a caller that only waits for the tree probe and the scratch removal passes 120.
    [int]$FinishTimeoutSeconds = 600
)

$ErrorActionPreference = 'Stop'

# The first thing a run does: say which version of this tool it is. A stale one hands the run to
# integration's own copy, and is refused when its checkout has tool changes of its own.
. (Join-Path $PSScriptRoot 'camel-tool-version.ps1')
$currentTool = Get-CurrentToolCopy -ScriptDir $PSScriptRoot -Allow:$AllowStaleTool
if ($currentTool) {
    Write-Host "[camel-remote] this checkout's tools are older than origin/integration's; running those instead: $currentTool"
    & (Join-Path $currentTool 'camel-remote.ps1') @PSBoundParameters
    exit $LASTEXITCODE
}
if (-not (Test-ToolVersion -ScriptDir $PSScriptRoot -Allow:$AllowStaleTool)) { exit 2 }

# A build's width has a floor of four. `-BuildJobs` is the one place a caller may name a
# narrower build, and 1..3 is refused here rather than honoured: a build at width one is
# what this branch exists to end -- it is how a bisect step compiled the whole tree one
# file at a time while every core sat free -- and a lane with low-priority work queues for
# a slot instead of shrinking the build it shares.
if ($BuildJobs -ge 1 -and $BuildJobs -le 3) {
    Write-Host ("[camel-remote] -BuildJobs {0} is below the floor: a build's width is never lower than 4." -f $BuildJobs) -ForegroundColor Yellow
    Write-Host "              A lane with low-priority work queues for a slot; it does not shrink the build."
    exit 2
}

# --- the slot's order: a merge batch or a promotion goes first -------------------
# A lane's reading waits its turn, but not in front of a merge batch: the run that pushes
# `integration` or `develop` is the work every other run is waiting on, so a reading that is
# waiting when a merge batch arrives yields the slot to it and takes its turn again after.
#
# Two readings are served in the order they began to wait. Each leaves a ticket in the queue of the
# kind of slot it waits for, and only the first live ticket may try the locks: with polling alone a
# freed slot went to whichever run looked first, and an early one could be passed again and again.
#   * A ticket is named by its arrival, its process's start and its pid. One whose process is gone, or
#     whose pid now belongs to another process, is removed by the next run that reads the queue.
#   * A run whose own ticket is missing puts it back under the same name, so it keeps its place.
#
# A merge batch goes in front of that queue by a mark:
#   * A run started with `-Reserved` (a merge batch, a promotion, a bisect step, a revert) marks
#     itself while it WAITS for a slot of one kind -- `priority-<pid>` beside the slot files,
#     placed before the first poll of that wait -- and clears the mark the moment it has that
#     slot. A merger that holds the slot is not in anybody's way: it is using it, and the next
#     reading may take another slot of the same kind. When the merger must wait for the other
#     kind of slot it marks again, and says its line again -- at most once per wait.
#   * A run that may take any slot scans the marks before each attempt: a live mark means a
#     merger is waiting, so this run says so once and waits another round; a mark whose pid is
#     gone is removed and ignored there and then -- without that, one killed merge batch would
#     block every reading for ever. The trap clears the mark on every way out that reaches a
#     trap; a SIGKILL reaches none, which is why the scan reads the pid and not a timestamp.
#   * A live mark is never timed out: a merger waits as long as it must, and a reading waits
#     behind it for as long as it stays alive. With no mark present the loop is the one it
#     always was.
#
# A mark that lived for the whole run was this change's first draft, and it is NOT this: a merger
# holding its slot would then keep every reading off the other slot of the same kind for the
# length of its run -- that is not "goes first", it is "holds the queue". The mark's life is one
# wait, and it ends the moment the run has the slot it was waiting for.
#
# This is one single-quoted here-string so that the same text is what the generated shell runs
# and what `camel-remote-check-tail.test.ps1` extracts and drives: nothing here is interpolated.
$slotPrioritySh = @'
slot_started() {   # the start time of a process, which tells two processes of one pid apart
    local stat
    stat=$(cat "/proc/$1/stat" 2>/dev/null) || return 0
    stat=${stat##*) }
    # shellcheck disable=SC2086
    set -- $stat
    printf '%s' "${20:-}"
}
slot_priority_mark() {   # slot_priority_mark <kind>: take a place, before the first poll of one wait
    [ -n "${slot_dir:-}" ] || return 0
    slot_said=
    if [ "${reserved_slot:-0}" = 1 ]; then
        : > "$slot_dir/priority-$$" 2>/dev/null || true
        return 0
    fi
    slot_queue="$slot_dir/queue-$1-lane"
    mkdir -p "$slot_queue" 2>/dev/null || true
    slot_ticket="$(printf '%020d' "$(date +%s%N)")-$(slot_started "$$")-$$"
    : > "$slot_queue/$slot_ticket" 2>/dev/null || true
}
slot_priority_clear() {   # give the place up: the caller clears it as it takes the slot it waited for
    [ -n "${slot_dir:-}" ] || return 0
    rm -f "$slot_dir/priority-$$" 2>/dev/null || true
    if [ -n "${slot_ticket:-}" ]; then
        rm -f "$slot_queue/$slot_ticket" 2>/dev/null || true
    fi
    slot_ticket=
}
slot_queue_ahead() {   # how many live runs began to wait for this kind of slot before this one
    local f name pid rest n=0
    if [ ! -e "$slot_queue/$slot_ticket" ]; then
        : > "$slot_queue/$slot_ticket" 2>/dev/null || true
    fi
    for f in "$slot_queue"/*; do   # the names sort by arrival
        name=${f##*/}
        [ "$name" = "$slot_ticket" ] && break
        [ -e "$f" ] || continue
        pid=${name##*-}
        rest=${name%-*}
        if kill -0 "$pid" 2>/dev/null && [ "${rest##*-}" = "$(slot_started "$pid")" ]; then
            n=$(( n + 1 ))
        else
            rm -f "$f" 2>/dev/null
        fi
    done
    echo "$n"
}
slot_priority_waiting() {   # 0 when a live merge batch or a promotion is waiting for a slot
    local f pid live=1
    for f in "$slot_dir"/priority-*; do
        [ -e "$f" ] || continue
        pid=${f##*/priority-}
        case "$pid" in
            '' | *[!0-9]*)
                rm -f "$f" 2>/dev/null
                continue
                ;;
        esac
        if [ "$pid" = "$$" ]; then
            continue
        fi
        if kill -0 "$pid" 2>/dev/null; then
            live=0
        else
            rm -f "$f" 2>/dev/null
        fi
    done
    return "$live"
}
slot_may_take() {   # 0 when this run may try the locks now
    slot_behind=
    if [ "${reserved_slot:-0}" = 1 ]; then
        return 0
    fi
    if slot_priority_waiting; then
        slot_behind='a merge batch or a promotion is waiting for a slot'
        return 1
    fi
    if [ -n "${slot_ticket:-}" ]; then
        local ahead
        ahead=$(slot_queue_ahead)
        if [ "$ahead" != 0 ]; then
            slot_behind="$ahead run(s) began to wait for this slot earlier"
            return 1
        fi
    fi
    return 0
}
slot_say_priority() {   # what a waiting run stands behind, said when it changes
    if [ "${slot_said:-}" = "$slot_behind" ]; then
        return 0
    fi
    echo "[camel-remote] $slot_behind"
    slot_said=$slot_behind
}
'@

# --- what the host side says while it waits ---------------------------------------
# Every wait in the generated script (the checkout's lock, a build or a test slot, the host's git fetch
# and checkout, the search for an install) says what it waits for and where, once a minute that it
# still waits and for how long, and how long the wait took when it ended. The minute line is a
# background subshell that closes the lock descriptors (6 to 9: a child that held one would keep the
# lock after its holder was gone), counts in one-second steps so it is gone within a second of its
# parent, and is ended by `wait_notice_end` / `wait_notice_stop`. It changes no wait and adds no
# timeout. `CAMEL_WAIT_NOTICE_SECONDS` is the period (60) and exists so a test need not wait a minute.
# One single-quoted here-string, like the fragment above: the shell that runs is this text.
$waitNoticeSh = @'
wait_notice_stop() {   # end the minute line of the wait in progress, if any
    if [ -n "${wait_notice_pid:-}" ]; then
        kill "$wait_notice_pid" 2>/dev/null
        wait "$wait_notice_pid" 2>/dev/null
        wait_notice_pid=
    fi
}
wait_notice_seconds() {   # whole seconds since the wait in progress began
    echo $(( $(date +%s) - ${wait_notice_started:-$(date +%s)} ))
}
wait_notice_begin() {   # wait_notice_begin <what> <where>: say what is waited for, then once a minute
    wait_notice_stop
    wait_notice_what=$1
    wait_notice_started=$(date +%s)
    echo "[camel-remote] waiting for $1 ($2)"
    (
        beat_parent=$$
        beat_what=$1
        beat_started=$wait_notice_started
        beat_last=$beat_started
        while :; do
            sleep 1
            kill -0 "$beat_parent" 2>/dev/null || exit 0
            beat_now=$(date +%s)
            if [ $(( beat_now - beat_last )) -ge "${CAMEL_WAIT_NOTICE_SECONDS:-60}" ]; then
                echo "[camel-remote] still waiting for $beat_what: $(( beat_now - beat_started )) s"
                beat_last=$beat_now
            fi
        done
    ) 5>&- 6>&- 7>&- 8>&- 9>&- &
    wait_notice_pid=$!
}
wait_notice_end() {   # the wait is over: end the minute line and say how long it took
    wait_notice_stop
    echo "[camel-remote] waited $(wait_notice_seconds) s for $wait_notice_what"
}
'@

# --- the build configuration ---------------------------------------------------
# `-Build` names the configuration by the name the build commands use (release | debug | profile)
# and `-Config` by the CMake name (Release | Debug | RelWithDebInfo). One is derived from the other:
# the caller may name either, naming both and meaning two configurations is refused instead of
# guessed, and naming neither builds the profile (RelWithDebInfo) -- the merge gate reads the
# diagnostics, and a Release-only gate read every one of them compiled out.
$script:ConfigForBuild = @{ release = 'Release'; debug = 'Debug'; profile = 'RelWithDebInfo' }
$script:BuildForConfig = @{ Release = 'release'; Debug = 'debug'; RelWithDebInfo = 'profile' }
$script:namedBuild = $PSBoundParameters.ContainsKey('Build')
$script:namedConfig = $PSBoundParameters.ContainsKey('Config') -and -not [string]::IsNullOrWhiteSpace($Config)
if ($script:namedBuild -and $script:namedConfig -and $script:ConfigForBuild[$Build] -ne $Config) {
    Write-Host ("[camel-remote] -Build '{0}' is configuration '{1}', but -Config named '{2}': one build, two names for it -- name one of them" -f `
        $Build, $script:ConfigForBuild[$Build], $Config)
    exit 2
}
# A parameter may normalise itself and may not otherwise be rewritten at script scope (the rule
# `camel-remote-args.test.ps1` enforces, and the reason is in that check: a script-scope assignment
# silently replaces the caller's word). Both lines below are that one allowed form.
$Config = if ([string]::IsNullOrWhiteSpace($Config)) { $script:ConfigForBuild[$Build] } else { $Config }
$Build = if ($script:namedConfig -and -not $script:namedBuild) { $script:BuildForConfig[$Config] } else { $Build }
# One line, early, so every reading below says which configuration it measured (a build log that does
# not name its configuration cannot be told from another one's). A -NoBuild run that names no build
# builds nothing and claims no configuration: it reads whichever build its install is, and the line
# says so here; the install's own configuration is printed once the install is found.
if ($NoBuild -and -not $script:namedBuild -and -not $script:namedConfig) {
    Write-Host ("[camel-remote] build configuration: not named (-NoBuild reads whichever build out/latest holds; the install's own configuration is printed below)")
} else {
    Write-Host ("[camel-remote] build configuration: {0} (-Build {1})" -f $Config, $Build)
}

# --- the machine-local settings --------------------------------------------
# Nothing below names a host or a path on this workstation: those come from
# camel-gate.local.json beside this script (git-ignored), and a run that needs a setting the file
# does not carry stops here, with the file to create, instead of reaching the wrong machine.
. (Join-Path $PSScriptRoot 'camel-gate-config.ps1')
# The host-checkout sweep's reading: which worktrees still exist, read so that a failed reading is
# kept apart from an empty one. Its own file because it is the one decision here that can delete
# another lane's work, and `camel-remote-cleanup.test.ps1` has to be able to call it.
. (Join-Path $PSScriptRoot 'camel-remote-live.ps1')
# Reading on from the host's copy when the connection to a run is lost.
. (Join-Path $PSScriptRoot 'camel-remote-attach.ps1')
# The command-line lists and what a badly-given one means. Also its own file, for the same reason:
# `camel-remote-args.test.ps1` measures the binding rule without a host.
. (Join-Path $PSScriptRoot 'camel-remote-args.ps1')
# The machine-wide gate on the one step every lane takes from its own workstation: the staging sync
# and the push of the run's scratch ref. Also its own file, for the same reason: the gate is measured
# by `camel-push-gate.test.ps1` with no host and no build.
. (Join-Path $PSScriptRoot 'camel-push-gate.ps1')
# The moments of the staging push, recorded while the push runs. Its own file for the same reason, and
# the same self-check rule: `camel-staging-push-phases.test.ps1` reads it with no host and no build.
. (Join-Path $PSScriptRoot 'camel-staging-push-phases.ps1')
# What a run says while a step blocks: what it waits for, where, once a minute, and how long it took.
# Its own file for the same reason: `camel-wait-notice.test.ps1` drives it with no host and no build.
. (Join-Path $PSScriptRoot 'camel-wait-notice.ps1')
# Whether a generated file the host sends back is of this tree: the host names the commit its tree sits
# on, and the file is written here only when that is the commit this run staged. Its own file for the
# same reason: `camel-remote-generated-tree.test.ps1` drives it with no host and no build.
. (Join-Path $PSScriptRoot 'camel-remote-generated-tree.ps1')
# The switches this reading stands on, printed beside the configuration for the same reason: a reading
# is compared with another reading of the same command line, and a header that names only the build
# leaves the tier, the back ends and the target to be remembered. A switch the caller did not name
# renders bare (`-Tier`), which says it was not given rather than what it fell back to -- the fallbacks
# are the tool's own and are documented in `internal/tools/README.md`, and a layer template that means
# to ask for one of them has to write it (`scripts/promote.mjs` now inherits what a template leaves
# out).
$switchWords = @(
    "Build=$Build"
    "Config=$Config"
    "Tier=$Tier"
    "Backends=$Backends"
    $(if ($PSBoundParameters.ContainsKey('Jobs')) { "Jobs=$Jobs" } else { 'Jobs=' })
)
if ($Changed) { $switchWords += 'Changed=' }
else { $switchWords += "Plan=$(@($Plan) -join ',')" }
if ($Sanitize) { $switchWords += "Sanitize=$Sanitize" }
if ($DiagnosticStackTrace) { $switchWords += 'StackTrace=' }
if ($CompileCheck) { $switchWords += 'CompileCheck=' }
if ($NoBuild) { $switchWords += 'NoBuild=' }
if ($AllowStale) { $switchWords += 'AllowStale=' }
if ($AllowParallel) { $switchWords += 'AllowParallel=' }
if ($Kind) { $switchWords += "Kind=$Kind" }
if ($GcMode) { $switchWords += "GcMode=$GcMode" }
if (@($Entry).Count -gt 0) { $switchWords += "Entry=$(@($Entry) -join ',')" }
if (@($Check).Count -gt 0) { $switchWords += "Check=$(@($Check) -join ',')" }
if ($RunCamel -ne '') { $switchWords += "RunCamel=$RunCamel" }
Write-Host ("[camel-remote] switches: {0}" -f (Get-CamelSwitchSetLine -Switches $switchWords))
# The three below are the parameters of those names; the rest of the script reads these and never
# the parameters.
$Changed = [bool]$ChangedArg
$FetchFile = $FetchFileArg
$FromThisRun = [bool]$FromThisRunArg
# The runner has no debug layer (`docs/test-plans.md`): handed `--tier debug` it stops before a single
# case with exit 1 and no summary, which a caller reads as a run that measured nothing. The build a run
# reads is `-Build`, so `-Tier debug` is refused here, before anything is sent, with the one that does
# what it means.
if ($Tier -eq 'debug') {
    Write-Host '[camel-remote] -Tier debug: there is no debug layer; the build a run reads is -Build. Use -Build debug (add -NoBuild to reuse out/debug) and keep -Tier for the layer (fast, slow, milestone, all).'
    exit 2
}
# `-Generate`: the entries of `scripts/generated-files.json` whose generator needs a build, read here
# once so the host script and the write-back below both use the same list. The file is this tree's
# own record of what it generates, so the mode needs no list of its own and cannot drift from it.
$generatedHostEntries = @()
if ($Generate) {
    if ($Plan.Count -gt 0 -or $Changed -or $UpdateGolden -or $UpdateAstHashes -or $Check.Count -gt 0 -or $GcMode) {
        Write-Host '[camel-remote] -Generate runs the generated-file step by itself; it excludes -Plan, -Changed, -Check, the two recording modes and -GcMode, which name other work for this run.'
        exit 2
    }
    $generatedListPath = Join-Path $Path 'scripts/generated-files.json'
    if (-not (Test-Path -LiteralPath $generatedListPath)) {
        Write-Host '[camel-remote] -Generate: this tree has no scripts/generated-files.json, so there is no step to run'
        exit 2
    }
    try {
        $generatedParsed = Get-Content -LiteralPath $generatedListPath -Raw | ConvertFrom-Json
    } catch {
        Write-Host ("[camel-remote] -Generate: scripts/generated-files.json does not parse: {0}" -f $_.Exception.Message)
        exit 2
    }
    $generatedHostEntries = @($generatedParsed.generated | Where-Object { $null -ne $_ -and $_.host })
    if ($generatedHostEntries.Count -eq 0) {
        Write-Host '[camel-remote] -Generate: no entry in scripts/generated-files.json is marked host, so this mode has nothing to produce'
        exit 2
    }
    foreach ($generatedEntry in $generatedHostEntries) {
        foreach ($generatedField in @('file', 'regenerate', 'check')) {
            if ([string]::IsNullOrWhiteSpace($generatedEntry.$generatedField)) {
                Write-Host ("[camel-remote] -Generate: an entry marked host has no '{0}': {1}" -f $generatedField, ($generatedEntry.file -as [string]))
                exit 2
            }
        }
    }
}
# `-RunCamel`: the request is read here, before anything is pushed, by the helper that also decides what
# the host is given (`camel-remote-run.ps1`). It is a stage of its own and a look at the host's build, so
# it is not combined with any other way of naming what a run reads or records.
. (Join-Path $PSScriptRoot 'camel-remote-run.ps1')
$runRequest = $null
if ($PSBoundParameters.ContainsKey('RunCamelTimeoutSeconds') -and $RunCamel -eq '') {
    Write-Host '[camel-remote] -RunCamelTimeoutSeconds bounds the -RunCamel invocation; give -RunCamel, or drop it.'
    exit 2
}
if ($RunCamel -ne '') {
    $runCamelOthers = @('Plan', 'Entry', 'Check', 'ChangedArg', 'Tier', 'Generate', 'UpdateGolden', 'UpdateAstHashes',
        'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'Backends', 'ApprovedBy', 'GcMode', 'KeepOutput') |
        Where-Object { $PSBoundParameters.ContainsKey($_) }
    if (@($runCamelOthers).Count -gt 0) {
        $runCamelNamed = (@($runCamelOthers) | ForEach-Object { if ($_ -eq 'ChangedArg') { '-Changed' } else { "-$_" } }) -join ', '
        Write-Host "[camel-remote] -RunCamel starts one camel invocation by itself and is no part of a plan, a check or a merge reading, so it cannot be given beside $runCamelNamed."
        exit 2
    }
    try {
        $runRequest = Resolve-CamelRunRequest -Text $RunCamel
    } catch {
        Write-Host "[camel-remote] $($_.Exception.Message); nothing was pushed or transferred"
        exit 2
    }
    foreach ($runPath in @($runRequest.Paths)) {
        if (-not (Test-Path -LiteralPath (Join-Path $Path ($runPath -replace '/', '\')))) {
            Write-Host "[camel-remote] -RunCamel: this tree has no file '$runPath'; nothing was pushed or transferred"
            exit 2
        }
    }
}
# The generated files a host run may produce: the entries of `scripts/generated-files.json` marked
# `host`. Read for every run and not only for `-Generate`, because the trouble they can be in is not
# this mode's: the forced checkout at the start of a run replaces what is in the host worktree with
# the branch, so a copy one run made and did not carry back would be lost -- and the next run would
# read a tree whose generated files are older than the sources they were made from. The host sends
# such a file back before it resets anything (the sync stage below) and this tree writes it.
$keptGeneratedList = @()
$keptGeneratedListPath = Join-Path $Path 'scripts/generated-files.json'
if (Test-Path -LiteralPath $keptGeneratedListPath) {
    try {
        $keptGeneratedParsed = Get-Content -LiteralPath $keptGeneratedListPath -Raw | ConvertFrom-Json
        $keptGeneratedList = @($keptGeneratedParsed.generated |
            Where-Object { $null -ne $_ -and $_.host -and -not [string]::IsNullOrWhiteSpace($_.file) } |
            ForEach-Object { ($_.file -replace '\\', '/') })
    } catch {
        # An unreadable list is the caller's own failure to compile, and `-Generate` reports it; every
        # other mode keeps going without a guard rather than refusing a run over a comment.
        $keptGeneratedList = @()
    }
}
# Parameters of a test run, given to a run with no test in it -- no -Plan and no -Changed -- are
# carried nowhere: `-Backends` narrows the cases such a run would start, `-Env` (unless `-RunCamel`
# takes it) reaches that run's environment on the host, and `-CancelCheckout` names the checkout
# `-Cancel` ends. A request nobody carries out must not look like one that ran, so each is refused
# here, before the machine settings are read and before anything is pushed.
$planRunNamed = (@($Plan | Where-Object { $_ -and "$_".Trim() -ne '' }).Count -gt 0) -or $Changed
if (-not $planRunNamed) {
    if ($Backends) {
        Write-Host '[camel-remote] -Backends names the back ends a plan run keeps; with no -Plan or -Changed this run starts no plan. Give one, or drop -Backends.'
        exit 2
    }
    if ($Env.Count -gt 0 -and $RunCamel -eq '') {
        Write-Host '[camel-remote] -Env sets the environment of the test run or of the -RunCamel invocation; with no -Plan, -Changed or -RunCamel this run starts neither. Give one, or drop -Env.'
        exit 2
    }
}
# A plan's cases that run over several back ends are red on one of them alone as often as on all, so a
# named plan is read on every one unless the caller narrows it; see `-Backends` above. Snapshots are
# written from the default back end, so a run that rewrites them keeps the runner's choice.
$planBackends = if ($planRunNamed -and -not $Changed -and -not $Backends -and -not $UpdateGolden) { 'all' } else { $Backends }
# `-CompileCheck` is the build only, and only the profile build's compile check: it builds the
# Release configuration with CAMEL_PROFILE_BUILD=1, collects no install and drops the Release
# outputs it compiled, so anything that reads an install or records something has nothing of this
# build to read. Refuse those combinations before anything leaves this machine.
if ($CompileCheck) {
    if ($NoBuild) {
        Write-Host '[camel-remote] -CompileCheck runs the build and nothing else; it cannot be given beside -NoBuild, which would read an existing install. Give one, or drop -CompileCheck. Nothing was pushed or built.'
        exit 2
    }
    if ($Config -ne 'RelWithDebInfo') {
        Write-Host ("[camel-remote] -CompileCheck is the profile build's compile check, but this run names configuration '{0}'. Use -Build profile (or drop -CompileCheck). Nothing was pushed or built." -f $Config)
        exit 2
    }
    $compileCheckOthers = @()
    if (@($Plan | Where-Object { $_ -and "$_".Trim() -ne '' }).Count -gt 0) { $compileCheckOthers += '-Plan' }
    if ($Changed) { $compileCheckOthers += '-Changed' }
    if ($RunCamel -ne '') { $compileCheckOthers += '-RunCamel' }
    if ($Check.Count -gt 0) { $compileCheckOthers += '-Check' }
    if ($Generate) { $compileCheckOthers += '-Generate' }
    if ($UpdateGolden) { $compileCheckOthers += '-UpdateGolden' }
    if ($UpdateAstHashes) { $compileCheckOthers += '-UpdateAstHashes' }
    if ($GcMode) { $compileCheckOthers += '-GcMode' }
    if ($KeepOutput) { $compileCheckOthers += '-KeepOutput' }
    if ($Clean) { $compileCheckOthers += '-Clean' }
    if ($Cancel) { $compileCheckOthers += '-Cancel' }
    if (@($compileCheckOthers).Count -gt 0) {
        Write-Host ("[camel-remote] -CompileCheck is the build and nothing else, so it cannot be given beside {0}. Give one, or drop -CompileCheck. Nothing was pushed or built." -f (@($compileCheckOthers) -join ', '))
        exit 2
    }
}
# A run that reads a plan names its build. The default build is `profile`, and the reading a plan run
# is compared with (the promotion's red table) is a `release` one: entries that only run on release
# are skipped on profile, so an unnamed build reads cleaner than it is and cannot be compared. `-NoBuild`
# is no exception, since there `-Build` names which install tag is read.
# A second action beside -Clean or -Cancel is refused further down for being one, build or no build.
if ($planRunNamed -and -not $script:namedBuild -and -not $Clean -and -not $Cancel) {
    $buildChoices = @($MyInvocation.MyCommand.Parameters['Build'].Attributes |
        Where-Object { $_ -is [System.Management.Automation.ValidateSetAttribute] } |
        ForEach-Object { $_.ValidValues }) -join ', '
    Write-Host ("[camel-remote] A run that reads a plan must name its build with -Build ({0}); the promotion's readings are release, so -Build release is the one they are compared with. Nothing was pushed or built." -f $buildChoices)
    exit 2
}
if ($CancelCheckout -ne '' -and -not $Cancel) {
    Write-Host '[camel-remote] -CancelCheckout names the checkout -Cancel acts on; give -Cancel, or drop -CancelCheckout.'
    exit 2
}
if ($CancelRun -ne '' -and (-not $Cancel -or $CancelRun -notmatch '^[A-Za-z0-9_-]+$')) {
    Write-Host '[camel-remote] -CancelRun takes the id of one run and goes with -Cancel.'
    exit 2
}
# `-FetchFile -FromThisRun`: what a run is called, what a suffix may name, and where the file lands.
# Also its own file: `camel-remote-fetch.test.ps1` decides all three without a host.
. (Join-Path $PSScriptRoot 'camel-remote-fetch.ps1')
. (Join-Path $PSScriptRoot 'camel-remote-goldens.ps1')
# The host text of one checker, and the refusal of a table row that has no command.
. (Join-Path $PSScriptRoot 'camel-remote-checkers.ps1')
# The full tier and the stress plans need the owner's approval; the runner refuses them without one,
# and this side says so before anything is pushed or built.
$fullSuite = $Tier -eq 'all' -and -not $Changed -and (@($Plan | Where-Object { $_ }).Count -eq 0 -or @($Plan | Where-Object { ($_ -replace '\\', '/').TrimEnd('/') -match '^(\./)?test/plans$' }).Count -gt 0)
if (-not $ApprovedBy -and ($fullSuite -or @($Plan | Where-Object { $_ -match '(^|[\\/])stress([\\/]|$)' }).Count -gt 0)) {
    Write-Host '[camel-remote] refused: the full run (the whole plan tree at -Tier all) and stress plans need the owner''s approval; -ApprovedBy takes only the dispatch id that relays the owner''s approval of this run -- without that approval, no dispatch id of the decision-maker or the coordinator stands in for it'
    exit 2
}
$readingKind = if ($Kind) { $Kind } else { 'lane' }
# This invocation's run name, made once so the host script and the fetch after it agree on it.
$runName = New-CamelRunName
# 1 for a run the caller declared may not queue behind a lane (see -Reserved).
$reservedFlag = if ($Reserved) { 1 } else { 0 }
# The last slot index of each kind (0 is the reserved one): four build slots, five test slots. A plan
# run spends most of its time on a few long cases and uses about five cores on average, so four plan
# runs of the lanes fit on the host at once. `host-slots.sh` (last_slot_of) reads the same numbers.
$buildSlotLast = 3
$testSlotLast = 4
$leaveReservedFlag = if ($LeaveReservedSlot) { 1 } else { 0 }
# The plan width limit for this run: sixteen for a promotion and for a run that carries an approval
# (the daily slow layer, which has to fit the time cap), eight for every other run (a merge seat in
# the reserved slot included). A gpu target halves this limit; the separate gpu observation at the end
# of the plan stage asks for eight at most regardless.
$planWidthLimit = if ($Kind -eq 'promote' -or $ApprovedBy) { 16 } else { 8 }
# Where a `-FromThisRun` fetch lands in this tree: under a directory named after this run, keeping the
# run's relative path as its tail, so two cases of one run cannot overwrite each other and the path
# says which run the file came from. A path without the run in it was the same for every run, and a
# file an earlier run fetched there was read as this run's. `.gitignore` covers `test/results/`, so a
# fetched log can never be committed.
if ($FromThisRun) {
    if ([string]::IsNullOrWhiteSpace($FetchFile)) {
        Write-Host $script:CamelFetchUsage
        exit 2
    }
    $fetchSuffix = Resolve-CamelFetchSuffix -Suffix $FetchFile
    $fetchLocalRel = "test/results/fetched/$runName/$fetchSuffix"
    $fetchDisplay = "test/results/log/$runName/$fetchSuffix"
} else {
    $fetchSuffix = ''
    $fetchLocalRel = $FetchFile
    $fetchDisplay = ''
}
# The run registry's writer, shared with the local helpers so the append-and-compact rule exists
# once (`internal/tools/run-registry.ps1`).
. (Join-Path $PSScriptRoot 'run-registry.ps1')

# Whether the process a registry row names is still there, for closing a row whose run is gone. A
# row carrying no pid (older rows) is kept: not knowing is not the same as knowing it died. The
# current pid is not a live old row -- this run has not published yet -- and is treated as gone so a
# pid the operating system reused from a killed run does not keep that row alive.
#
# Liveness is decided by the pid alone, not by the command line. A run started through a wrapper
# script that calls `& camel-remote.ps1` in its own process has the wrapper's command line and is as
# live as one started with `-File`.
function Test-CamelRunRowHasProcess {
    param($Row)
    if ($null -eq $Row -or $null -eq $Row.PSObject.Properties['pid'] -or $null -eq $Row.pid -or "$($Row.pid)" -eq '') { return $true }
    $processId = 0
    if (-not [int]::TryParse("$($Row.pid)", [ref]$processId)) { return $true }
    if ($processId -eq $PID) { return $false }
    return ($null -ne (Get-Process -Id $processId -ErrorAction SilentlyContinue))
}

# Whether a row is a host run still alive on the same workstation, which is the kind this script may
# try to end. The same pid reading as above: a local helper row is not a host run, and a row with a
# live pid is not something to start beside. Whether the old run can be ended is `-Cancel`'s question.
function Test-CamelRunRowIsLiveLaneRun {
    param($Row)
    if ($null -eq $Row -or $null -eq $Row.PSObject.Properties['pid'] -or $null -eq $Row.pid -or "$($Row.pid)" -eq '') { return $false }
    $processId = 0
    if (-not [int]::TryParse("$($Row.pid)", [ref]$processId)) { return $false }
    if ($processId -eq $PID) { return $false }
    $local = $null -ne $Row.PSObject.Properties['local'] -and [bool]$Row.local
    $remote = if ($null -ne $Row.PSObject.Properties['remote']) { "$($Row.remote)" } else { '' }
    if ($local -or $remote -eq 'local') { return $false }
    return ($null -ne (Get-Process -Id $processId -ErrorAction SilentlyContinue))
}

# Close the rows in `Rows` whose run is gone. `Rows` is what the caller has already chosen to look at
# (all rows at a start, one checkout's rows at -Cancel); this function only applies the liveness rule
# and the writer, and returns the rows it closed so the caller can name them.
function Close-CamelDeadRegistryRows {
    param(
        [Parameter(Mandatory = $true)][string]$RegistryPath,
        [Parameter(Mandatory = $true)][System.Threading.Mutex]$Mutex,
        [AllowEmptyCollection()][object[]]$Rows = @()
    )
    return @(Close-RunRegistryDeadRows -Path $RegistryPath -Mutex $Mutex -Rows $Rows `
        -IsAlive { param($row) Test-CamelRunRowHasProcess -Row $row })
}

# The base a change is read against is not decided here: `Get-CamelChangedBase` asks the runner's own
# resolver (`scripts/lib/changed-base.mjs`), a checkout it cannot answer for passes none on, and a base
# given with -ChangedBase that does not resolve is refused by name before anything is pushed.
$changedBaseRef = ''
$changedBaseResult = Get-CamelChangedBase -Path $Path -Explicit $PSBoundParameters.ContainsKey('ChangedBase') -Value $ChangedBase -Tool (Join-Path $PSScriptRoot '../../scripts/lib/changed-base.mjs')
if ($changedBaseResult.Problem) {
    Write-Host "[camel-remote] $($changedBaseResult.Problem)"
    exit 2
}
$changedBaseRef = $changedBaseResult.Ref

$cfg = Get-CamelGateConfig -LocalConfig $LocalConfig -ScriptRoot $PSScriptRoot -Override @{
    stateDir         = $StateDir
    hostLibStdCxxDir = $LibStdCxxDir
}
if (-not $cfg.sshHost) { Stop-CamelGateConfig 'camel-remote' $cfg 'sshHost' }
if (-not $cfg.stateDir) { Stop-CamelGateConfig 'camel-remote' $cfg 'stateDir' }
$sshHost = $cfg.sshHost
$sshExe = $cfg.sshExe
$scpExe = $cfg.scpExe
$bare = $cfg.hostBareRepo
# The bare repository's own directory name: the host's sweep of dead checkouts skips it by name.
$bareLeaf = Split-Path -Leaf $bare
# Stored as holder.remote and recent.remote; also how a writer recognises its own holder.
$remoteName = $sshHost

# `-File script.ps1 -Plan a,b` can arrive as the single string "a,b"; split and drop empties so
# `target = $Plan[0]` is a real target and the plan list matches what camel-test.ps1 publishes.
# The same rule for the two recording lists: `pwsh -File` does not split a comma, so `-AstOnly
# 'a','b'` is one glob named `a,b` unless it is split here -- and a narrowing that selects nothing is
# a whole-record re-record, which is what `-AstOnly` exists to prevent (`camel-remote-args.ps1`).
$Plan = @(Split-CamelArgList -Values $Plan)
$AstOnly = @(Split-CamelArgList -Values $AstOnly)
$AstDrop = @(Split-CamelArgList -Values $AstDrop)
$Entry = @(Split-CamelArgList -Values $Entry)
$hostEnvText = ''
if ($Env.Count -gt 0) {
    $hostEnv = Get-CamelEnvAssignments -Values $Env -Sanitizer:([bool]$Sanitize)
    if ($hostEnv.Problem) {
        Write-Host "[camel-remote] $($hostEnv.Problem)"
        exit 2
    }
    $hostEnvText = $hostEnv.Text
}
if ($Backends -and $Backends -notmatch '^[A-Za-z0-9_]+(,[A-Za-z0-9_]+)*$') {
    Write-Host "[camel-remote] -Backends is a comma-separated list of back end names (letters, digits, underscore), got '$Backends'"
    exit 2
}
$entryRefusal = Get-CamelEntryRefusal -Entry $Entry -Plan $Plan -Changed ([bool]$Changed)
if ($entryRefusal) {
    Write-Host "[camel-remote] $entryRefusal"
    exit 2
}
if (@($Entry | Where-Object { $_.Contains("'") }).Count -gt 0) {
    Write-Host "[camel-remote] -Entry words travel inside single quotes and may not contain one"
    exit 2
}

# A backslash in a plan path is not a separator on the host: the path is resolved on Linux, where
# `test\plans\feat\trans\cml.plan.toml` is one file name containing backslashes. The plan loader
# refuses the selection and the gate answers exit 2, but the run before that point has already
# reported a failure for every selected case in a second or two -- which reads like six broken tests
# and is one broken argument. A lane's six-point run came back all-red at
# 1s each for this reason. The refusal belongs here, before the transfer, where the argument that did
# it is still in sight, and it names the form that works instead of translating it: a silent
# conversion would leave the next reader writing backslashes into a path a Linux host resolves.
$planBackslashed = @($Plan | Where-Object { $_ -match '\\' })
if ($planBackslashed.Count -gt 0) {
    $named = $planBackslashed -join "', '"
    Write-Host "[camel-remote] -Plan takes forward slashes ('test/plans/feat/trans/cml.plan.toml'): '$named' is one file name on the Linux host, where a backslash is an ordinary character."
    Write-Host '[camel-remote] The plan loader would refuse the selection (exit 2) after reporting a failure for every selected case.'
    exit 2
}

# -ListKnown asks for the rows one plan run produced, so it needs a plan run: with neither -Plan nor
# -Changed this run would build and stop, the caller would get no marker block, and the only reading
# it could take from that is "the row channel did not run" -- which is the same sentence a broken
# channel prints. A request that cannot be answered is refused here, where the answer is still known.
if ($ListKnown -and $Plan.Count -eq 0 -and -not $Changed) {
    Write-Host '[camel-remote] -ListKnown needs -Plan or -Changed: the row channel reports the cases one plan run read, and this run would start no plan.'
    exit 2
}

# -GcMode is a setting of an ordinary plan run: the runner rewrites the selected cases and reads
# their reports. -ListKnown and -UpdateGolden are other readings, and an update-golden run starts the
# golden tool, not the runner, so neither of them would carry the setting; both would silently lose
# it. Refused here, and a run with no plan at all is refused for the same reason as -ListKnown.
if ($GcMode -and ($ListKnown -or $UpdateGolden)) {
    $gcAlso = @(
        $(if ($ListKnown) { '-ListKnown' }),
        $(if ($UpdateGolden) { '-UpdateGolden' })
    ) | Where-Object { $_ }
    Write-Host "[camel-remote] -GcMode is a setting of a plan run and cannot be given beside $($gcAlso -join ', '): that reading does not carry --gc-mode."
    exit 2
}
if ($GcMode -and $Plan.Count -eq 0 -and -not $Changed) {
    Write-Host '[camel-remote] -GcMode needs -Plan or -Changed: the switch rewrites the selected cases and reads their reports, and this run would start no plan.'
    exit 2
}

# The checkers -Check knows, in the order `all` runs them. Every entry is the invocation the
# repository already uses, so this channel cannot drift into checking something else than the gate
# does; `compiler = $true` marks the entry that starts the tree's own `camel` binary and therefore
# has to be pointed at this run's install (see the header).
# `buildTree` marks a row that needs the tree the build ran in: it compiles by the paths of
# compile_commands.json, or reads object files. Such a row runs right after the build, while the run
# still holds the build slot, and the slot goes back before the plan starts.
# Every other row reads sources, or starts the install this run kept, and both are in the run's checkout.
$checkers = [ordered]@{
    'diagnostics-catalog' = @{ script = 'scripts/diagnostics-catalog.mjs'; args = @('--check'); compiler = $false }
    'camel-for-ai'        = @{ script = 'scripts/camel-for-ai.mjs'; args = @('--check'); compiler = $false }
    'check-doc-links'     = @{ script = 'scripts/check-doc-links.mjs'; args = @('--citations'); compiler = $false }
    # The reports index is a generated page: a page added to the reports directory without it is refused by
    # the merge (scripts/generated-files.json), so a lane reads the same check before it hands back.
    'reports-index'       = @{ script = 'scripts/reports-index.mjs'; args = @('--check'); compiler = $false }
    # The include layering: the grouped list of upward edges and its guard-count line, the same reading
    # the merge's guard step compares with the baseline; here it reports and does not decide.
    'check-layer-includes' = @{ script = 'scripts/check-layer-includes.mjs'; args = @(); compiler = $false; reportOnly = $true; reason = 'the guard step of the merge compares its count with the baseline; this row only makes it callable by name' }
    # The standard headers are reached or not, and which ones: the check prints its own count line and
    # the sentence about every header the library uses. It is `namedOnly`: asked for by name and out of
    # `all`, because making it a step of every batch would add a gate where a run passes today, and the
    # decision was not to add one yet. It reports -- the count and the names are in the summary.
    'check-std-includes'  = @{ script = 'scripts/check-std-includes.mjs'; args = @(); compiler = $false; namedOnly = $true; reportOnly = $true; reason = 'asked for by name only: a wall here would add a gate where a run passes today, and the decision was not to add one yet' }
    # The header check reads every tracked file's first lines and names the ones that are not canonical.
    # Eight member files and two undecided ones are red on this tree, and the debt is older than this
    # rule: a wall here would redden every run until those files are fixed, which is its own work item.
    # The row still reports -- the count and the names are in the summary -- and it does not decide.
    'headers'             = @{ script = 'scripts/headers.mjs'; args = @('--check'); compiler = $false; reportOnly = $true; reason = '8 member files carry a non-canonical header and 2 are undecided; the debt predates this rule and its own card fixes it' }
    # A plan's fixtures can sit in a directory named after the plan, beside it: the short name still
    # reaches `D.plan.toml`, the full path reaches the fixtures and selects nothing. The runner
    # refuses that target now; this check keeps the pairing documented rather than discovered.
    'plan-dir-markers'    = @{ script = 'scripts/plan-dir-markers.mjs'; args = @('--check'); compiler = $false }
    'check-grammar'       = @{ script = 'scripts/check-grammar.mjs'; args = @('--check'); compiler = $false }
    # The reference check reads every declaration in `src/stdlib` against the ops the compiler registers.
    # It is red on this tree, and until this change the reading carried no output back, so what the
    # checker refused was not readable anywhere: the reason is unknown and must not be guessed. A wall
    # comes back when a reading with the output in hand says what it refuses, and the red is then read
    # against that sentence.
    'stdlib-reference'    = @{ script = 'scripts/stdlib-reference.mjs'; args = @('--verify-ops'); compiler = $true; reportOnly = $true; reason = 'the checker''s own output did not come back until this change carried it; the reason is unknown and must not be guessed' }
    # The conformance matrix: recorded readings compared with the implementation before and after
    # std::opt, on the four back ends. It starts the tree's binary, so it is a compiler entry too.
    'conformance'         = @{ script = 'scripts/check-conformance.mjs'; args = @(); compiler = $true }
    # The two generated files that are neither a document nor a golden: each marks its own tree
    # against its generator byte for byte, so a generated file that drifted from the script that
    # owns it fails here instead of at the next person who re-runs the generator. Both resolve
    # their paths from __file__, so the working directory does not matter; `interpreter` defaults
    # to node and is the only entry shape that is not a node script.
    'export-matrix'       = @{ interpreter = 'python3'; script = 'scripts/gen_export_matrix.py'; args = @('--check'); compiler = $false }
    'model-generators'    = @{ interpreter = 'python3'; script = 'benchmarks/resnetbn/tools/gen_model_cml.py'; args = @('--check'); compiler = $false }
    # The rule library decided by an SMT solver, the last static check of the gate. `--require-solver`
    # and not the bare form: this is the one checker whose dependency can be missing, and a check that
    # skips when its solver is absent is not a check. The script searches $CAMEL_Z3, `z3` on PATH and
    # ~/.local/bin/z3 itself, so the host's copy is found without an environment variable here; it
    # reads sources only and never starts the tree's binary, so it is not a compiler entry.
    'rule-proofs'         = @{ script = 'scripts/rule-proofs.mjs'; args = @('--require-solver'); compiler = $false }
    # The plan's own prose against the plan's own reading: a `desc`, a `known_fail_note` or a `#`
    # comment that says its case is red today must find that case running red in the run this gate
    # just took (`scripts/check-plan-debt.mjs`). It is the one checker whose evidence is the plan
    # stage and not the checkout, so it needs a plan in the same call -- `-Plan <target> -Check
    # plan-debt` -- and it is left out of `all`: with no plan selected it has no reading to judge
    # against, and it says so (exit 2) rather than passing over nothing.
    'plan-debt'           = @{ script = 'scripts/check-plan-debt.mjs'; args = @(); compiler = $false; planStage = $true }
    # The E9 differential at the tier its ratchet is defined at: 500 seeds, 99 cells each, 31,680
    # cells, and the three numbers a merge is judged by, compared with
    # `test/tools/e9diff/baseline.json`. Until this row existed that run was reachable only from a
    # hand-written shell on the host, which on the books is the same as not being reachable -- while
    # `test/tools/e9diff/README.md` says why it has no plan of the two slower tiers: "a full run is
    # 25 minutes on this host, and a gate that starts one by itself is a gate people learn to skip".
    # Both halves of that reason survive here: there is still no plan, and `all` still does not
    # start it. It is `namedOnly` -- asked for by name, like the plan-stage checks, and out of `all`
    # for its own reason: it is slow, and it is a reading somebody asks for, not a static layer. The
    # script adds no judgement of its own; the tool decides against its baseline and its exit code
    # is this entry's (`scripts/check-e9-full.mjs`).
    'e9-full'             = @{ script = 'scripts/check-e9-full.mjs'; args = @('--matrix', 'full'); compiler = $true; namedOnly = $true }
    # The other configuration, compiled: `ENABLE_FASTVM_JIT=OFF`, through the repository's own `-D`
    # list, into its own build directory, and no further (`scripts/check-nojit-compile.mjs`). Twice
    # now a compile error has lived only outside the x86-64 JIT branch -- the tree compiled with the
    # option ON and not with it OFF, and neither CI nor this gate looked at the second
    # configuration. It is `namedOnly` because it is a whole second build of the tree: the daily
    # full gate asks for it by name (`-Check nojit-compile`), and the frequent paths -- merge
    # batches, pre-push, `--changed` -- must never pay for it. It does not read and does not write
    # `.camel-opts.json`: the option is turned off in the flag array, in memory.
    'nojit-compile'       = @{ script = 'scripts/check-nojit-compile.mjs'; args = @(); compiler = $false; buildTree = $true; namedOnly = $true }
    # The promises of the slot and install locks, which need a real `flock` and so are read on the host
    # only. `namedOnly`: a change of that script asks for it, and no other reading is about it.
    'host-slots'          = @{ interpreter = 'bash'; script = 'internal/tools/host-slots.sh'; args = @('self-test'); compiler = $false; namedOnly = $true }
    # The whole static layer of the release gate, in the gate's own order and with the gate's own
    # criterion: this entry exists because the layer had never actually been run on the mainline.
    # The merges only ever ran plans, and the gate's static phase -- thirteen checks, four of which
    # start the tree's binary -- was measured for the first time where all four of
    # those four failed with `GLIBCXX_3.4.36 not found`. The cause was not four defects but one:
    # `release-gate.mjs` appends `--camel <install>` to the four checks that read the install and
    # says nothing about the library that install needs, so they loaded the host's system
    # `libstdc++.so.6`, which is older than the one the binary links against. The install answers
    # that itself now (26888783c: the toolchain's copy in `libs/`, named by a `$ORIGIN` rpath), so
    # the gate's criteria are untouched and it runs in the same environment as every other command
    # in this script, with no per-stage prefix of its own.
    'gate-static'         = @{ script = 'scripts/release-gate.mjs'; args = @('--only', 'static'); compiler = $true }
    # A plan field the entry's kind never evaluates is not a test: the entry reads as a comparison and
    # makes none (`docs/test-plans.md`, "Fields a Kind Does Not Read"; the shape it was written for was
    # a `negative` entry carrying `compare_to`, green for seven months while it checked only an exit
    # code). It lives under test/tools/ because its subject is the plan tree, and its table is checked
    # against `validateTest` by `--verify-runner`, so the guard cannot outlive the code it describes.
    # A wall rather than a report-only entry: it is pure static analysis, deterministic, a few
    # seconds, and its count is already ratcheted in test/tools/plan-fields-baseline.json -- findings
    # may not grow past that file, and a missing baseline is itself a red rather than a pass over
    # nothing. 331 findings; the number coming down is the work item, and this entry
    # going red is what says it went up.
    'plan-fields'         = @{ script = 'test/tools/check-plan-fields.mjs'; args = @(); compiler = $false }
    # The new slot table of the redo (docs/design/release/internals/slot-ownership.cn.md), checked
    # over every graph of every case the tree has by the one test pass that prints it
    # (`test::plan_refs`, `scripts/check-plan-slots.mjs`). The plan computes
    # the table beside the old rows and no back end reads it yet; this sweep is its reading -- the
    # graphs the table answers for and that pass the check, and the graphs it does not answer for
    # yet grouped by the construct that stopped them. `namedOnly`: it starts the tree's binary once
    # per case (5,623 cases), so no batch pays for it, and it gates only when asked for by name --
    # a graph whose table was checked and did not pass is a red; a graph the table does not answer
    # for yet is the reading and not a red (no back end enables the table yet).
    'plan-slots'          = @{ script = 'scripts/check-plan-slots.mjs'; args = @(); compiler = $true; namedOnly = $true }
    # CI's own compiler on this tree's own compile lines. The local gate compiles with one
    # toolchain on one platform, so a diagnostic only another one reports -- `-Wc++11-narrowing` at
    # `src/stdlib/onnx/lowering_grad.cpp:480` is the one that cost a day -- stayed invisible until a CI
    # run, and CI runs are the slowest reading in this project. The host's clang is a newer major and
    # does not report what 19 does (measured: clang 23 exit 0, clang 19 red), so the
    # script runs clang 19 from the image it names. It reads no install -- so `compiler` is false and
    # the entry is meaningful under `-NoBuild` -- and it reads the flags from
    # `build/compile_commands.json` rather than carrying a copy of `cmake/Warnings.cmake`, which is the
    # only way it cannot drift from CI by a flag somebody forgot. `--changed` is the change's units plus
    # every unit that includes a changed header, from the build's own dependency graph; a file the graph
    # cannot answer for widens it to every unit rather than narrowing it to "fast but leaky".
    # `compiles`: this checker starts compilers on the host, so it is a build with another name and
    # runs in its own process under this run's slot (`scripts/check-clang-syntax.mjs`), which is what
    # bounds it to the host's admission. Without that it ran after the build had ended: the panel
    # showed no build holder while the box ran at load 192, and the reading was taken with nothing
    # bounding it.
    'clang-syntax'        = @{ script = 'scripts/check-clang-syntax.mjs'; args = @('--changed'); compiler = $false; buildTree = $true; changed = $true; compiles = $true }
    # The front end's AST snapshot against the tree, before the plan that is red on it: every `.cml`
    # the tree holds, and the probes `probes.py` makes, hashed by `camel-parsecheck hashes` -- the
    # tool `frontend.ast_snapshot` itself starts -- with the line
    # `test/plans/feat/parse/golden/ast_hashes.txt` records for each compared with the reading the
    # file gives now. A `.cml` whose reading moved, or a `.cml` nobody registered, is a red on the
    # base branch that the merge position has to find and patch after the fact; that happened five
    # times (the fifth: `4363 lines, 3 added, 3 removed`), and each time the repair
    # was right and the reader was late. This is the reader: one process, one line per stale file,
    # from the lane's own worktree, before the push.
    #
    # `compiler = $true`: it starts the install's `camel-parsecheck`, beside the `camel` the
    # `--camel` argument names, so it reads the install this run built and -NoBuild guarded. A
    # `.cml` edit is in the build stamp's fingerprint (`scripts/common.js`, `sourceFingerprint`),
    # so `-NoBuild` after one needs `-AllowStale` -- the parser's reading of a file does not depend
    # on the tree its binary was built from, which is the one thing that stamp cannot know.
    'ast-hashes'          = @{ script = 'scripts/check-ast-hashes.mjs'; args = @(); compiler = $true }
    # The build stamp's two directions, measured on a tree it writes in the temp directory: the same
    # content stamps the same in a fresh configure, one byte of build-read content moves it, and a
    # document edit does not. `BUILD_FOOTPRINT` is the only name a reading carries for the binary
    # that produced it, so the two properties are what make two readings comparable -- and a stamp
    # that names a wall clock instead has to be read as "the same" or "different" with the reader's
    # own memory, which is what this check exists to keep out. A wall: pure static reading, about a
    # second, no compiler and no install.
    'build-stamp'         = @{ script = 'scripts/check-build-stamp.mjs'; args = @(); compiler = $false }
    # A comment says what the code does and why; it does not record how the project got there. This
    # checker reads comment text only -- after `//`, inside `/* */`, with `#` in CMake, TOML, shell
    # and PowerShell, and a test plan's `name`/`desc`/`known_fail_*` prose, which a reader takes the
    # case by -- so a date or a path that is data in a string literal is not its business. It reads
    # four trees (`src/`, `scripts/`, `internal/tools/`, `test/`) and counts a dated ruling, a
    # handover page, a role or a lane, a work item number, a commit hash, the step a refactor had
    # reached, the word that stands in for who decides what, and a sentence about what the code
    # used to be. A wall whose threshold is zero: the tree does not meet it yet -- the checker's
    # own reading line says how many comment lines still carry one -- and every one of those is a
    # comment to rewrite rather than a threshold to move. The checker's exit 1, with the
    # `file:line` list it prints above it, is what the gate returns.
    # The tree is named, not inherited: this command runs with the checkout as its working directory
    # (see the block that builds it), so `.` is that checkout, and the checker has no default that
    # could read the directory the run was started in instead (iron rule 17).
    # The trace check walks every comment the tree tracks, and its finding is the published text itself:
    # plan descriptions under `test/plans/feat/compile` and comments under `test/tools/selftest`, read
    # as text the tree already carries. Rewriting that text is a work item of its own, so the row
    # reports and does not decide; the lines it names are in the summary.
    'process-traces'      = @{ script = 'scripts/check-process-traces.mjs'; args = @('--root', '.'); compiler = $false; reportOnly = $true; reason = 'the finding is in history the tree already published; rewriting it is not this tree''s business -- it is plan descriptions under test/plans/feat/compile and comments under test/tools/selftest, text the tree already carries' }
    # --- report only -----------------------------------------------------------
    # The checks the target architecture asks for before they are walls: they run on every gate and
    # publish their own reading, and their exit code does not decide the run's. Every row here names
    # its `reason`, and a row without one is refused before the run is sent (a check that does not
    # decide must say why, or a green run would read like a pass).
    #
    # No row writes down how to read the checker's output. Each checker prints one line
    # `guard-count: <name> <n>` -- the shape `scripts/guards.mjs` already reads, one number per
    # guard and zero when the tree holds none -- and the gate reduces that line and nothing else:
    # `guard` names the line when it is not the script's own name (one script that prints two counts
    # names the second one), and the expression is built from it where the blocks are built, so this
    # table cannot hold a second copy of a sentence a checker does not print. A checker that printed
    # no such line has not measured anything, and the row says `unknown` rather than a zero this run
    # did not observe.
    #
    # `--enforce` is deliberately absent: the checker offers it as the mode this entry becomes once
    # its list is empty, and a lane that switched it on now would gate the baseline each entry
    # printed.
    'program-holders'       = @{ script = 'scripts/check-program-holders.mjs'; args = @(); compiler = $false; reportOnly = $true; reason = 'the target architecture asks for this guard; the tree still holds holders it must explain, and the count coming down is the work item' }
    # The three layering rows of the target architecture's section 7 (守护), each read as its own
    # script: only the semantic layer enumerates a kind of edge; an effect is answered by the fact
    # layer and not assembled from `isPure`/`hasExternalEffect`; an operator's URI is spelled in its
    # definition and its registry, not in business code. Each script's header comment states the
    # rule it derives its boundary from -- the declaring header, the fact that answers the
    # question, the files that define and register an operator -- because that boundary is the part
    # a reader has to be able to argue with.
    'edge-kind-layer'       = @{ script = 'scripts/check-edge-kind-layer.mjs'; args = @(); compiler = $false; reportOnly = $true; reason = 'the target architecture asks for this guard; the tree still reads edge-kind calls the rule names, and the list coming down is the work item' }
    'effect-facts'          = @{ script = 'scripts/check-effect-facts.mjs'; args = @(); compiler = $false; reportOnly = $true; guard = 'check-effect-facts-readings'; reason = 'the target architecture asks for this guard; the tree still reads an effect atom as itself in places, and the list coming down is the work item' }
    # Every switch over a stored node kind in the units the run's change reaches, read from the
    # compiler's own AST instead of by a text
    # pattern: a qualified spelling, an alias and a `using enum` are one arm, and a fenced code block
    # in a page is not an arm. The flags are what decide that the enum in hand is the one being asked
    # about, so it reads the build's own `build/compile_commands.json`, which exists only where a build
    # ran; with no build directory the checker says it has no compile commands to read and exits 2, and
    # this entry is `reportOnly`, so that is a row saying "not measured this time" rather than a red
    # that decides a run -- while a green over nothing would need no line at all. `findings` is the
    # checker's own `guard-count-changed:` number, so the figure a lane pastes is the one it printed.
    # One unit's dump is tens of seconds and the tree holds thousands, so the whole tree does not fit
    # the checker's time limit: `--changed-since {base}` reads the changed files that hold a switch,
    # each through one unit that compiles it, from the run's base sha, and a change that writes no
    # switch ends in seconds with zero units. The whole-tree reading is the checker run by hand.
    # `compiles` gives this one the run's job count: it starts one clang per translation unit it reads.
    'node-kind-switch'      = @{ script = 'scripts/check-node-kind-switch.mjs'; args = @('--compile-commands', 'build/compile_commands.json', '--changed-since', '{base}'); compiler = $false; buildTree = $true; compiles = $true; env = @{ CML_NODE_KIND_SWITCH_CACHE = '$HOME/.cache/camel/check-node-kind-switch' }; reportOnly = $true; reason = 'the guard needs a build''s compile commands and a tree that has not been built has none: it reports that it measured nothing, and a report is not a red' }
    # A diagnostic is raised by the stage that owns its rule: the registry's stage column is read
    # against the source, and a name written outside its own stage's directory is the finding
    # (`scripts/check-diagnostic-ownership.mjs`). `--enforce` is the tool's own mode -- without it the
    # script exits 0 whatever it reads, so the row would carry no reading at all. Report-only because
    # the rule has names raised outside their stage: the list coming down is the work item, not this
    # run's verdict. It reads the registry and the source files and nothing this run builds, so a tree
    # that has not been compiled measures the whole rule where `node-kind-switch` has nothing to read.
    'diagnostic-ownership'  = @{ script = 'scripts/check-diagnostic-ownership.mjs'; args = @('--enforce'); compiler = $false; reportOnly = $true; reason = 'the tree still raises names outside the stage that owns them: the list is the work item, and the reading needs no build' }
    'operator-uri-literals' = @{ script = 'scripts/check-operator-uri-literals.mjs'; args = @(); compiler = $false; reportOnly = $true; reason = 'the target architecture asks for this guard; the tree still spells operator URIs outside their definitions and registries, and the list coming down is the work item' }
    # The link-time direction of the layer rule, read with `nm` over the objects this run built: an
    # object of a lower layer that leaves a symbol undefined which a higher layer defines. The
    # source-level guards read what a file includes, and a definition that moved to another layer
    # leaves the call site and the include graph unchanged while the object still names the higher
    # layer at link time -- only the objects say so. Report-only: the tree is not clean in this
    # direction yet, and the number coming down is what this row shows. `--build build` is named
    # rather than defaulted because the checker runs with the checkout as its working directory, and
    # the build directory whose objects are read is this run's.
    'layer-symbols'         = @{ script = 'scripts/check-layer-symbols.mjs'; args = @('--build', 'build'); compiler = $false; buildTree = $true; reportOnly = $true; reason = 'the check reads the objects this run built with nm; a run that did not build has nothing to read, and a report is not a red' }
    # The effect debt: the operators of `registry_all.cml`'s modules whose record carries no `uses`
    # clause, one line each -- nobody stated the effect at either entrance. It is a reading and not a
    # wall: the list is the declarations still to write, and the number coming down is what this row
    # exists to show. The count is read out of `camel inspect --ops`, that is, from the record, because
    # a module writes most of its statements in loops over the names of an implementation map
    # (`for (const auto &[name, op] : getOpsImplMap())`), where no reader of the source can attribute
    # the statement to an operator -- `scripts/check-operator-uses.mjs` states the measurement that
    # settled it. The day the list is empty the check stops printing a finding and the row becomes a
    # wall by having nothing left to say, the same way every other `reportOnly` entry turns over.
    # The operator record itself, one sorted line per row with every field: what a change to the
    # declarations or the tables is compared by, run once before and once after and diffed. It reads
    # and judges nothing, so it runs only when named.
    'ops-table'             = @{ script = 'scripts/check-operator-uses.mjs'; args = @('--dump'); compiler = $true; namedOnly = $true }
    'operator-uses'         = @{ script = 'scripts/check-operator-uses.mjs'; args = @(); compiler = $true; reportOnly = $true; reason = 'the report is a count of operators whose record states no effect; the list is the work item, not this run''s verdict'}
    # The library's derivative against the engine's, case by case: `scripts/autodiff-parity.mjs` runs
    # every case that differentiates through `autodiff` twice -- as written, and with those names moved
    # to the library's `vjp` -- and classifies the pair. Its own summary line is the reading:
    # `[PARITY] cases=<n> different=<n> different-text=<n> ...`, and `different` is the number of cases
    # where both sides ran and the numbers disagree by more than 1e-6 relative: a silent wrong answer
    # on one side. `findings` reduces exactly that number, so the line a lane pastes is the script's
    # own count and not a second count kept here.
    #
    # `reportOnly` today, and by the table's own rule that is honest rather than convenient: the
    # script exits 0 whatever it finds (it prints a reading, it does not judge one), so an unmarked row
    # would be a wall whose exit code is always zero -- a green that proves nothing. The criterion this
    # row is heading for is `different = 0` apart from the differences the script records with their
    # reason (`KNOWN_DIFFERENCES` at `scripts/autodiff-parity.mjs`); the row becomes that wall by
    # losing this mark on the decision that the number has come down, not by this row deciding it.
    #
    # `namedOnly`: it runs every differentiating case twice, tens of minutes on a loaded host, for a
    # number no run is decided by. A change to the derivative library asks for it by name. It starts the
    # kept install and reads nothing of the build tree, so it runs after the build slot has gone back.
    #
    # It starts the tree's binary on every case, four at a time. `compiler =
    # $false` because the script resolves the install itself (`CAMEL_HOME`, else `out/latest`) and has
    # no `--camel` argument to be pointed at this run's tag with: the row reads a release build, and a
    # run that built another tag would read `out/latest` instead. The checks stage prints the tree and
    # the install it read before the first checker for exactly this reason.
    'autodiff-parity'       = @{ script = 'scripts/autodiff-parity.mjs'; args = @('--jobs', '4'); compiler = $false; namedOnly = $true; reportOnly = $true; reason = 'a values-and-timings differential over cases; the differing cases are the work item, and their count moves with the corpus rather than with a merge'}
}

# The same "a,b can arrive as one string" split as -Plan, so `-Check all` and `-Check a,b` both
# work. An unknown name stops here: nothing has been pushed yet, and the alternative -- running the
# checkers that happen to match -- would report a green over the ones that were never run.
$Check = @($Check | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$checkNames = @()
foreach ($requested in $Check) {
    if ($requested -eq 'all') {
        # A `planStage` entry reads the plan stage's own record, so it is not part of the static
        # layer `all` means: it would refuse (exit 2) on every call that selects no plan, which is
        # what `-Check all` is for. It is asked for by name, beside the plan it reads.
        # A `namedOnly` entry is out of `all` for the other reason a check can be: it is a deliberate
        # reading -- `e9-full` is a 25-minute differential -- and a stage that every `all` started
        # would be a stage people learn to skip. Both marks mean "named by the caller", so both are
        # skipped here, and the closing summary names which ones and why.
        foreach ($known in $checkers.Keys) {
            if ($checkers[$known].planStage -or $checkers[$known].namedOnly) { continue }
            if ($checkNames -notcontains $known) { $checkNames += $known }
        }
    } elseif ($checkers.Contains($requested)) {
        if ($checkNames -notcontains $requested) { $checkNames += $requested }
    } else {
        Write-Host "[camel-remote] unknown -Check name '$requested'; known names: $(($checkers.Keys) -join ', '), all"
        exit 2
    }
}

# What `all` cannot mean, read out of the table above and never out of a list written beside it.
# Every entry marked `planStage` is a check whose evidence is the plan stage, and `all` has no plan
# to offer it. Typing those names here would just move "remember which checks are named-only" from a
# person's head into a second list that misses the next added entry; derived from `$checkers`, the
# closing line below picks a new `planStage` entry up with no edit of its own.
#
# `$planStageSkipped` is what this run left out, not what `all` leaves out: `-Check all,plan-debt`
# runs it, and a line claiming otherwise would be the same wrong reading this line exists to remove.
$checkHasAll = $Check -contains 'all'
$planStageNames = @($checkers.Keys | Where-Object { $checkers[$_].planStage })
$planStageSkipped = @($planStageNames | Where-Object { $checkNames -notcontains $_ })
# The same reading for the entries `all` leaves out because they are asked for, not because they
# have nothing to read: a run that printed one count over both reasons would say "named-stage" about
# a check whose reason is its cost.
$namedOnlyNames = @($checkers.Keys | Where-Object { $checkers[$_].namedOnly })
$namedOnlySkipped = @($namedOnlyNames | Where-Object { $checkNames -notcontains $_ })

# The gpu observation, beside the table and deliberately not in it: it is a plan run, so it is no
# row of `$checkers` -- and `N run` in the closing summary must stay the static layer's count (the
# rows -Check all runs), which one more row would have changed for every lane that compares that
# number. It reuses the report-only shape instead (one machine-readable line, an exit code that
# reaches nothing at all -- not this run's, and not `checkfail`) and is emitted as a block of its own
# after the checkers; the header section "the gpu layer is observed, and never gates a known red"
# states what it is, what it is not, and how its baseline ratchet decides.
#
# It rides any run that takes a reading -- a plan, -Changed, or the check stage -- and not a
# build-only run (nothing to compare) or a -UpdateGolden run (an authoring pass that rewrites goldens
# and reads none of them back). Whether the host can be observed at all is the host's answer: the run
# script asks it once for a CUDA device, and a host without one prints `state=not-applicable` with the
# probe's own sentence instead of sweeping the layer. A caller has nothing to declare and nothing to
# leave out, so a missing line is not a thing a caller can ask for and a green one is never implied.
$gpuObservationName = 'gpu-plans'
# The recorded red set, read here rather than on the host: the worktree's copy is the one a lane
# edits when it records or clears a red, and this side is where the exit code is decided.
$gpuBaselineRel = 'internal/tools/gpu-plans.exceptions.txt'
$gpuBaselinePath = Join-Path $Path $gpuBaselineRel
$gpuReadingWanted = $Plan.Count -gt 0 -or $Changed -or $checkNames.Count -gt 0
# The sweep is the promotion's, and no other run's. A lane's reading is about the cases it named;
# the whole gpu layer is read where the tree is judged, which is the promotion that publishes it, and
# a promotion reads it for the tree rather than for one lane's diff. Every lane run used to carry a
# full `test/plans/gpu` sweep at `--jobs` widths of its own after its plan had finished -- eight of
# them at once on one host, none of them inside a test slot -- and that is what put a host at load
# 150 while its slot table showed two holders. The merge seat keeps none either: the tree it would
# sweep is the tree the promotion sweeps when it is published.
$gpuWanted = (-not $UpdateGolden) -and $gpuReadingWanted -and ($readingKind -eq 'promote')

# --- the citation walk is not a check somebody asks for ----------------------
# `check-doc-links --citations` is an entry of the table above, so `-Check all` runs it -- and that
# was the whole of what it gated. A run that names a plan and no check (which is every lane's run)
# and a merge stage that names one check (the header and clang-syntax stages) measured no citation
# at all. On 2026-11-25 the tree carried two that pointed at nothing: one in the process-trace
# check's own test cited a *line* of a C++ file, and a comment in the plan runner cited a symbol of
# `test/runner.mjs` that had been renamed out from under it. (Neither is spelled out here as a
# citation: a `path#Symbol` in a comment of this file is itself one, and this file is scanned -- the
# same trap that check's own source records.) Both were red *readings* in `feat/docs_links` and
# neither was a failing gate: the plan case that reports them is slow-tier, so a `--changed` run
# filtered it out, and the checker itself ran only when somebody typed `-Check all`.
#
# So the walk rides every run that takes a reading, beside `-Check` instead of through it: whether a
# citation points at something real is a property of the tree this run just measured, not a question
# the caller may leave out. It is the same table entry -- the invocation cannot drift into a
# paraphrase -- and it is a wall and not `reportOnly`, because a citation that points at nothing is a
# broken promise in the tree and a report nobody has to act on is exactly how those two survived. It
# costs about 2 s against the checkout, and an unobservable gpu layer does not reach it: that is a
# plan run on devices, and this is a static read.
#
# A build-only run (`-Path` with neither `-Plan` nor `-Changed`) is left out on purpose: it takes no
# reading, and the sentence this stage enforces is "what this run measured is sound". That is the
# same distinction `$gpuReadingWanted` already draws above, so it is what decides here rather than a
# second condition written beside it.
$citationWalkName = 'check-doc-links'
if ($gpuReadingWanted -and $checkNames -notcontains $citationWalkName) {
    $checkNames += $citationWalkName
}

# --- the commits a hand-back carries are read one by one -----------------------
# A hand-back is a branch, and what a reader of the merge inherits is every line its commits added --
# not the net diff against the tip. Those are not the same question, and three merges in one night were
# refused for traces the net diff did not show: a comment naming the dispatch it came from, written in
# one commit; a commit message naming the batch directory its evidence sat in; a plan citation added and
# rewritten in the same branch. The checker reads the lines a range adds, so a branch whose last commit takes a trace back out
# reads clean while the branch still published the step it recorded on the way.
#
# The push hook already reads a branch commit by commit (`judge_range` in `scripts/hooks/pre-push`), and
# it never sees a lane: the lane's branch hook refuses the push, which is why the trace reaches the merge
# seat at all. So the same walk runs here, on the tree this run is about to hand over, before anything is
# transferred -- and it runs on the checkout side, where the branch and its `origin/integration` are, not
# on the host, whose checkout holds a pushed tree and not a branch.
#
# `scripts/check-process-traces-commits.mjs` hands each commit to the checker as `<first parent>..<commit>`,
# so the pattern and the verdict are one reader's, and what the walk adds is which commit wrote the line.
# A window it cannot read is a refusal and not an empty range, the same rule the hook states: a check
# that did not run must not read like one that passed.
# The fast-lane watcher's checkout is not a lane's tree. `scripts/fast-lane.mjs` records its seat in
# `camel-fast-lane.json` in the common git directory; a plan, checker or recording started there takes
# the checkout the auto-merge watcher merges in, and because the lane name a run records is derived
# from the checkout's leaf, a borrowed run there would be recorded as the watcher's own lane. Refuse
# those runs here, before the trace check, transfer or build. The watcher's own merge-seat host runs
# (`-Kind merge` and its promotion counterpart), whether they run a build and a program or only check
# the slot script, are exempt; so are builds without a plan or program, `-Generate`, `-Clean` and
# `-Cancel`.
$seatRunExempt = $Reserved -and ($Kind -eq 'merge' -or $Kind -eq 'promote')
if (-not $Clean -and -not $Cancel -and -not $seatRunExempt -and ($planRunNamed -or $RunCamel -ne '' -or "$Tier".Trim() -ne '' -or $Check.Count -gt 0 -or $UpdateGolden -or $UpdateAstHashes)) {
    $guardRoot = ''
    $guardName = ''
    $seat = ''
    try {
        $guardRoot = (Resolve-Path $Path).Path
        $guardName = Split-Path -Leaf $guardRoot
        $common = (git -C $guardRoot rev-parse --git-common-dir 2>$null | Out-String).Trim()
        if ($common) {
            $commonFull = if ([System.IO.Path]::IsPathRooted($common)) { $common } else { Join-Path $guardRoot $common }
            $stateFile = Join-Path $commonFull 'camel-fast-lane.json'
            if (Test-Path -LiteralPath $stateFile) {
                $seat = [string](Get-Content -Raw -LiteralPath $stateFile | ConvertFrom-Json).seat
            }
        }
    } catch {
        $seat = ''
    }
    $seat = "$seat".Trim()
    if ($guardRoot -and $seat -and ($seat.TrimEnd('\', '/') -ieq $guardRoot.TrimEnd('\', '/'))) {
        Write-Host "[camel-remote] $guardRoot is the fast-lane watcher's checkout (its seat in camel-fast-lane.json), so no plan run, checker or recording runs here"
        Write-Host "[camel-remote] use your own worktree for this run: a run here would take the checkout the auto-merge watcher merges in and would be recorded as lane '$guardName'"
        exit 2
    }
}
$traceWalkBase = ''
foreach ($candidate in @('origin/integration', 'integration', 'origin/develop', 'develop')) {
    & git -C $Path rev-parse --verify --quiet "$candidate^{commit}" *> $null
    if ($LASTEXITCODE -eq 0) { $traceWalkBase = $candidate; break }
}
if ($gpuReadingWanted) {
    if (-not $traceWalkBase) {
        Write-Host "[camel-remote] the commits this hand-back carries could not be read: this checkout has no origin/integration (or another base) to walk from, and an unreadable window is not a clean one. Nothing was pushed or transferred."
        exit 2
    }
    $traceWalkOut = @(& node (Join-Path $Path 'scripts/check-process-traces-commits.mjs') --root $Path --base $traceWalkBase 2>&1)
    if ($LASTEXITCODE -ne 0) {
        foreach ($traceLine in $traceWalkOut) { Write-Host "[camel-remote] $traceLine" }
        Write-Host "[camel-remote] refused: the commits this hand-back carries write process traces, each named above with the line it wrote ($traceWalkBase..HEAD). Nothing was pushed or transferred; the history is the commit message, so the fix is to rewrite the comment and not to name the dispatch."
        exit 2
    }
    $traceWalkLast = @($traceWalkOut | Where-Object { "$_" -match '^check-process-traces-commits: ' }) | Select-Object -Last 1
    Write-Host "[camel-remote] $traceWalkLast"
}
# The names the host script runs, in order, now that every one of them is decided: the entries the
# caller asked for and the walk above. `$checkList` empty is what tells the host stage to skip
# itself (`if [ -n '$checkList' ]`), so it is written once, after both sources.
foreach ($checkName in $checkNames) {
    $checkProblem = Get-CamelCheckerProblem -Name $checkName -Spec $checkers[$checkName]
    if ($checkProblem) {
        Write-Host "[camel-remote] $checkProblem; nothing was pushed or transferred"
        exit 2
    }
}
$checkList = $checkNames -join ' '
# The ones that read the tree the build ran in: they run between the build and the slot's release.
$slotCheckList = @($checkNames | Where-Object { $checkers[$_].buildTree }) -join ' '

# `-UpdateAstHashes` may not take a row out of the AST record while the file that row records is
# still here, and a bulk re-record may not take one out at all. This is that rule as a function, so
# it can be read and exercised without a host: it takes the record's lines before and after and
# answers what would be dropped, in three classes. The write-back below prints the answer and writes
# nothing when it refuses.
#
# The three conditions of the failure -- the record gets shorter, the rows it loses still name a
# `.cml` file this tree has, and no `-AstDrop` named them -- are `StillHere` and `Refused`. The tree
# that question is asked about is an argument with no default: a default would have asked it about
# the directory the tool was started in (iron rule 17). The bulk
# condition is the one that does not depend on where a file is: on 2026-11-17 a re-record ran
# with the bulk flag on a tree that was missing the seven `test/cases/compile/var/loop_*.cml` a
# parallel lane had just added, and those rows went with the files (4400 lines to 4393). Those files
# were in neither that tree nor its base branch, so no `Test-Path` could have seen the loss; a bulk
# rewrite could have known it was rewriting the whole table. the rows were put back by hand,
# and `agents/test.md` now carries the rule this function enforces.
function Get-AstDropVerdict {
    param(
        [AllowEmptyCollection()][string[]]$Before = @(),
        [AllowEmptyCollection()][string[]]$After = @(),
        [AllowEmptyCollection()][string[]]$Drop = @(),
        # The tree the dropped rows are tested against. There is no default: a run that names no tree
        # would read the directory it was started in, and that directory is the owner's main checkout
        # (iron rule 17), not the tree whose record is being rewritten.
        [string]$Root = '',
        [bool]$Bulk = $true
    )
    if (-not $Root) {
        Write-Host "[camel-remote] Get-AstDropVerdict needs -Root: the tree is named by the caller and never inherited, because the directory a tool was started in is the main checkout, not this tree (iron rule 17)."
        exit 2
    }
    # A line is `<16 hex> <ok|no> <path>`, and the question is about the paths: a hash that moved is
    # one line lost and one line gained, never a row that went, so a set of whole lines would call
    # every re-read row a deletion.
    $pathOf = { param($line) $fields = $line -split ' ', 3; if ($fields.Count -lt 3) { '' } else { $fields[2] } }
    $rows = [ordered]@{}
    foreach ($line in $Before) {
        $path = & $pathOf $line
        if ($path -and -not $rows.Contains($path)) { $rows[$path] = $line }
    }
    $kept = [System.Collections.Generic.HashSet[string]]::new()
    foreach ($line in $After) {
        $path = & $pathOf $line
        if ($path) { [void]$kept.Add($path) }
    }
    # A probe is recorded under a name of the record's own (`probes/probe_xxx.cml`) and no file
    # answers to it: a line that goes is a probe probes.py no longer makes, not a file the
    # repository lost.
    $dropped = @($rows.Keys | Where-Object { -not $kept.Contains($_) -and -not $_.StartsWith('probes/') })
    $unnamed = @($dropped | Where-Object { $Drop -notcontains $_ })
    $stillHere = @($unnamed | Where-Object { Test-Path -LiteralPath (Join-Path $Root $_) -PathType Leaf })
    $deleted = @($unnamed | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Root $_) -PathType Leaf) })
    [pscustomobject]@{
        Rows      = $rows
        OldCount  = @($Before).Count
        NewCount  = @($After).Count
        Dropped   = $dropped
        Named     = @($dropped | Where-Object { $Drop -contains $_ })
        StillHere = $stillHere
        Deleted   = $deleted
        Unused    = @(@($Drop) | Where-Object { $_ -and $dropped -notcontains $_ })
        Bulk      = $Bulk
        Refused   = ($stillHere.Count -gt 0 -or ($Bulk -and $deleted.Count -gt 0))
    }
}

# A reading taken on a loaded host is not comparable to one taken on a quiet one: this machine also
# runs every other lane's build, and several lanes at -Jobs 8 is more work than there are cores. So
# every run states the host's load before and after, and says so when it is high enough that a
# number measured now should not be compared with a quiet-host number. It is a warning and never a
# different exit code: judging the number belongs to whoever reads it.
#
# That is what the load reading is for; how it is taken, and why it is taken as a process with a
# deadline, is beside `Get-HostLoad` below.
#
# Start a host-side command as a process this script owns.
#
# Why not `& $exe ...`: the call operator hands the process to PowerShell, and this script cannot then
# give its wait an end. A command that never returns then holds the gate forever -- which is exactly
# what four runs did on 2026-11-25: every reading printed, and the closing ssh never came back. A
# process this script started can be waited on with a deadline and killed when it misses it.
#
# `$Exe` may be a wrapper script (the settings file allows any program for `sshExe`/`scpExe`, and a
# site that wraps ssh in a .cmd needs one), so a .cmd/.bat is started through the command processor.
function Start-HostProcess {
    param([string]$Exe, [string[]]$Arguments, [string]$OutFile, [string]$ErrFile)
    $file = $Exe
    $argv = $Arguments
    if ($Exe -match '\.(cmd|bat)$') {
        $file = $env:ComSpec
        $argv = @('/c', "`"$Exe`"") + $Arguments
    }
    $started = Start-Process -FilePath $file -ArgumentList $argv -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $OutFile -RedirectStandardError $ErrFile
    # The exit status can be read later only from a handle taken while the process is known.
    $null = $started.Handle
    return $started
}

# Kill a process and anything it started. Best-effort by design: every caller is on a path that must
# keep going, and a process that is already gone is not a failure.
function Stop-HostProcess {
    param($Process)
    if ($null -eq $Process) { return }
    try { if ($Process.HasExited) { return } } catch { }
    try { & taskkill /PID $Process.Id /T /F 2>&1 | Out-Null } catch { }
    try { if (-not $Process.HasExited) { $Process.Kill() } } catch { }
}

# Is this line a reading, or only a keep-alive?
#
# The finish deadline after `[SPLIT]` exists to stop waiting on a session that will not close. It is
# pushed out by a line because a run that is still working is still printing: the tree probe, the
# checkers, the gpu observation and the run's own `RUN_EXIT` all arrive after `[SPLIT]`, and cutting
# one of those short would throw away a reading that was about to arrive.
#
# A heartbeat is not one of those. `HOST_SLOTS held=N` -- and `HOST_ALIVE` beside it -- is the
# seat's reporter saying the host is still there, once per tick, for as long as the host lives. It
# says nothing about what the run found, and it is printed by a process the run owns: when the plan
# stage ends or the plan stage hangs, that reporter keeps ticking either way.
# A deadline a heartbeat can postpone is not a deadline -- the pre-fix run sat
# behind exactly this and its 600 s cutoff never fired, because every tick reset the clock.
#
# So the rule is one line wide: a keep-alive does not reset the clock, everything else does. Written
# as an allow-everything-but test on purpose -- a new kind of reading must not need a change here,
# while a new kind of keep-alive must state its prefix and be added deliberately.
function Test-CamelRemoteReadingLine {
    param([string]$Line)
    return -not ($Line -match '^HOST_(SLOTS|ALIVE)\b')
}

# The lines a growing file has gained since the last call.
#
# `$State` is a hashtable the caller keeps (path, byte position, the partial line's bytes): reading is
# a poll, so the position and the carry live across calls. Only bytes up to the last newline are
# decoded, so a multi-byte character split across two reads is never decoded as two halves -- test
# names and diagnostics are UTF-8, and a mangled one would be a wrong reading rather than a late one.
function Read-RemoteStream {
    param([hashtable]$State, [System.Text.Encoding]$Encoding)
    if ($State.path -eq '' -or -not (Test-Path -LiteralPath $State.path)) { return @() }
    $read = 0
    $buf = New-Object byte[] 0
    $fs = $null
    try {
        $fs = [System.IO.File]::Open($State.path, [System.IO.FileMode]::Open,
            [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
        if ($fs.Length -le $State.pos) { return @() }
        $fs.Position = $State.pos
        $count = [int]($fs.Length - $State.pos)
        $buf = New-Object byte[] $count
        $read = $fs.Read($buf, 0, $count)
        $State.pos = $State.pos + $read
    } finally {
        if ($null -ne $fs) { $fs.Dispose() }
    }
    if ($read -le 0) { return @() }
    $chunk = New-Object byte[] ($State.carry.Length + $read)
    [Array]::Copy($State.carry, 0, $chunk, 0, $State.carry.Length)
    [Array]::Copy($buf, 0, $chunk, $State.carry.Length, $read)
    $lastNewline = [Array]::LastIndexOf($chunk, [byte]10)
    if ($lastNewline -lt 0) {
        # No complete line yet: keep the bytes and decode none of them.
        $State.carry = $chunk
        return @()
    }
    $text = $Encoding.GetString($chunk, 0, $lastNewline)
    $rest = New-Object byte[] ($chunk.Length - $lastNewline - 1)
    [Array]::Copy($chunk, $lastNewline + 1, $rest, 0, $rest.Length)
    $State.carry = $rest
    return @($text -split "`n" | ForEach-Object { $_ -replace "`r$", '' })
}

# The readings of the host's load. One line per run at each end, and never a reason to wait forever:
# the command is one round trip, so it is given its own short deadline (`-TimeoutSeconds`, 30 s), not
# the run's finish deadline, and a miss reads as `unknown`, which every caller already handles by printing no [load] line at all. `$Link` says
# which program to ask -- the settings' ssh by default, and the tests point it somewhere that answers.
function Get-HostLoad {
    param($Link = $null, [int]$TimeoutSeconds = 30)
    if ($null -eq $Link) { $Link = @{ exe = $sshExe; args = @() } }
    $stamp = [guid]::NewGuid().ToString('N')
    $outFile = Join-Path ([System.IO.Path]::GetTempPath()) "camel-load-$PID-$stamp.txt"
    $errFile = "$outFile.err"
    $proc = $null
    try {
        $proc = Start-HostProcess -Exe $Link.exe -Arguments (@($Link.args) + @($sshHost, 'cat /proc/loadavg')) `
            -OutFile $outFile -ErrFile $errFile
        if (-not $proc.WaitForExit([math]::Max(1000, $TimeoutSeconds * 1000))) {
            Stop-HostProcess $proc
            # Not a `[load]` line: that prefix is the reading's own shape (three numbers), and a line
            # with the prefix and no numbers would be a reading a parser has to special-case. The
            # absence of the reading is said in this script's own voice instead.
            Write-Host ("[camel-remote] the host did not answer in {0} s, so the load is unknown" -f $TimeoutSeconds)
            return $null
        }
        $raw = if (Test-Path -LiteralPath $outFile) { Get-Content -Raw -LiteralPath $outFile } else { '' }
        if ("$raw" -match '^\s*([0-9.]+)\s+([0-9.]+)\s+([0-9.]+)') {
            return @([double]$Matches[1], [double]$Matches[2], [double]$Matches[3])
        }
    } catch { } finally {
        foreach ($file in @($outFile, $errFile)) {
            try { if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force } } catch { }
        }
    }
    return $null
}
$loadStart = Get-HostLoad
if ($null -ne $loadStart) {
    Write-Host ("[load] {0} {1} {2} (1m/5m/15m) before run" -f $loadStart[0], $loadStart[1], $loadStart[2])
}


# An instrumented build is not the install `-Build` names: `-Sanitize thread` writes
# `out/sanitize-thread` (scripts/collect-out.js takes the tag from `CAMEL_SANITIZE`), so the guard,
# the plan and the checkers all follow the tag this run builds. That is also what keeps a plain run
# from ever reading an instrumented install: its own tag is out/latest or out/debug.
$verifyTag = if ($Sanitize) { "sanitize-$Sanitize" } elseif ($Build -eq 'debug') { 'debug' } else { 'latest' }
# The install `CAMEL_HOME` names for the host: the default out/latest, except for an instrumented
# run, whose install is the tag above. `CAMEL_HOME` is what the checkers read (the plan reaches its
# install by `--camel`, from `CAMEL_PLAN_INSTALL`), and it is exported twice below -- once before the
# build and again after the slot tree replaces `R` -- so this is the one place the name is decided.
$slotFromNothing = if ($Kind -eq 'promote') { 'yes' } else { '' }
$homeTag = if ($Sanitize) { $verifyTag } else { 'latest' }
# `--config` is passed only where the tag decides the configuration. out/debug holds the Debug build
# by construction (scripts/collect-out.js writes that tag from `npm run debug`), so naming it lets
# the guard refuse a Release install sitting in out/debug too. out/latest holds Release *and*
# RelWithDebInfo, and a run that names no build reuses whichever of the two is there, so naming a
# configuration on its behalf would refuse a correct install. A sanitized tag decides nothing either
# (`out/sanitize-thread` can hold any of the three configurations), so there the configuration this
# run named is the claim the guard is given.
# It is named again when the caller names the build (`-Build`/`-Config`): that is the one case where
# the header's claim is an assertion rather than the tool's fallback, so the guard can answer it -- an
# install of the other configuration is refused by name (`Get-CamelBinaryBuildRefusal` beside
# `scripts/build-info.js check`'s own line). A run that names neither keeps the fallback
# and passes no word about configuration: out/latest may hold either build, so a `-NoBuild` lane run
# reusing the other one is a reading of that build, not a refused one.
$script:buildClaimNamed = $script:namedBuild -or $script:namedConfig
# What the install's own stamp said, when the guard printed a difference of configuration: the refusal
# below quotes the two lines instead of repeating "sources, options or configuration".
$script:guardStampConfig = ''
$guardConfig = if ($verifyTag -eq 'debug') { '--config Debug' } elseif ($Sanitize -or $script:buildClaimNamed) { "--config $Config" } else { '' }
$guardArgs = if ($AllowStale) { "--allow-stale $guardConfig" } else { $guardConfig }

$Path = (Resolve-Path $Path).Path
if (-not (Test-Path (Join-Path $Path 'package.json'))) {
    Write-Host "[camel-remote] not a Camel worktree: $Path"
    exit 2
}
$name = Split-Path -Leaf $Path

# Which checkout this run will use (`-Path`) and which lane is calling are two names, and they differ
# when a lane runs its work in another lane's tree -- the borrowing that made several lanes take turns
# on one checkout, so that a run waits for a tree somebody else is using instead of for its own
# previous run. The caller's directory names the lane, because a lane runs this script from the root of
# its own worktree. One line says so when the two differ. It decides nothing: the exit code and every
# step below are the same, and when the caller's directory cannot be named (a shell outside a
# worktree, or a run started from the main checkout) nothing is printed.
$callerRoot = ''
try {
    $callerRoot = (Get-Location).Path
} catch {
    $callerRoot = ''
}
if ($callerRoot -and (Test-Path (Join-Path $callerRoot 'package.json'))) {
    $callerLeaf = Split-Path -Leaf $callerRoot
    if ($callerLeaf -and $callerLeaf -ne $name) {
        Write-Host "[camel-remote] this checkout is $name; you are calling from $callerLeaf -- run on your own checkout, or say why you are borrowing"
    }
}

# The promotion's publish tree is not a lane's tree. It sits in the directory the slot pool hands out,
# beside the seats' own worktrees, and "detached and clean" is what the pool calls a free slot, so a
# lane that takes "a free slot" can take it. A reading taken there leaves work in the tree the publish
# checks the measured commit out in and commits the records in, and the publish then refuses -- after
# the whole layer has been measured. The trees a publish runs in are the settings' `mergeWorktree` --
# the same list the pre-push hook reads as "the one worktree allowed to push develop" -- and this
# refuses a run in one of them here, before any transfer or build, instead of letting the tree be
# dirtied and the refusal come from the publish.
#
# `-Clean` and `-Cancel` are not refused: the first drops the checkout on the host and the second ends
# a run holding the host lock, and neither reads a plan, so both are recovery the publish may need.
if (-not $Clean -and -not $Cancel) {
    $publishTrees = @(($cfg.mergeWorktree -split ';') | Where-Object { "$_".Trim() } | ForEach-Object {
        try { [System.IO.Path]::GetFullPath("$_".Trim()).TrimEnd('\', '/') } catch { '' }
    })
    $mine = $Path.TrimEnd('\', '/')
    if (@($publishTrees | Where-Object { $_ -and ($_ -ieq $mine) }).Count -gt 0) {
        Write-Host "[camel-remote] $Path is the promotion's publish tree (settings key mergeWorktree): it is reserved for publish, so no build, plan run, generate or golden rewrite runs here"
        Write-Host "[camel-remote] take a pool slot instead -- pwsh -NoProfile -File internal/tools/new-worktree.ps1 -Pool (the directory holding it) -- and leave this tree detached and clean for scripts/promote.mjs"
        Write-Host "[camel-remote] the pool listing marks this tree 'reserved' and never hands it out"
        exit 2
    }
}
# A `-FetchFile` that names a file inside a run directory is asking for a reading, and a cancelled run
# has none: its result directory carries the marker the cancel wrote (who cancelled, when, which run),
# and reading the file anyway would turn "this run was stopped" into a reading that looks finished.
# The question is asked before the run starts, because the answer does not depend on the run.
function Get-CamelCancelMarker([string]$RelDir) {
    $hostDir = '$HOME/camel-work/{0}/{1}' -f $name, $RelDir
    # Double quotes, not single: the path carries a literal `$HOME` for the host to expand, and single
    # quotes would turn it into a directory name that does not exist -- the marker would read as absent
    # and a cancelled run would be fetched as if it had finished.
    $cmd = 'cat "' + $hostDir + '/CANCELLED" 2>/dev/null'
    return Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost -Command $cmd
}
function Write-CamelCancelled([string]$Marker) {
    Write-Host '[camel-remote] this run was cancelled: it is not a reading'
    foreach ($one in ($Marker -split "`r?`n")) {
        if ($one -ne '') { Write-Host ("[camel-remote]   " + $one) }
    }
}

# The fetch the caller asked for: `test/results/log/<run>/...` names a reading of that run.
$fetchRelNormalized = ($FetchFile -replace '\\', '/')
if ($fetchRelNormalized -match '^test/results/log/([^/]+)/') {
    $cancelMarker = Get-CamelCancelMarker ('test/results/log/{0}' -f $Matches[1])
    if ($cancelMarker -ne '') {
        Write-CamelCancelled $cancelMarker
        exit 2
    }
}
# The ref this run stages its commit under, set beside the push below and empty until then: a name of
# this run's own (`refs/camel-scratch/<run id>`), not a branch's, so nothing of another run's stands in
# the way of a re-run and nothing has to be deleted by hand before one can start.
$scratchRef = ''
$branch = (git -C $Path rev-parse --abbrev-ref HEAD).Trim()
# A detached HEAD is a real position to measure from, and the place it matters is the merge: the
# merge is made in a throwaway checkout of the commit it lands on, and no branch may be created
# there for the reader to mistake for the one being merged. So the identity of the tree is the
# commit, not a name a branch gave it: the staging ref is derived from the commit, which also makes
# two checkouts of different commits unable to collide under one ref name. `$commit` travels in the
# run record for the same reason -- a registry that says only the worktree leaf name cannot tell two
# runs on the same path apart.
$commit = "$(git -C $Path rev-parse HEAD 2>$null)".Trim()
# The published revision: a promotion keeps its install on the host beside the promotions' own. Empty when
# this checkout has no such ref; the newest installs are then all that is kept.
$publishedSha = "$(git -C $Path rev-parse --verify --quiet 'refs/remotes/origin/develop^{commit}' 2>$null)".Trim()
$detached = $false
if ($branch -eq 'HEAD') {
    if ($commit -notmatch '^[0-9a-f]{40}$') {
        Write-Host "[camel-remote] $name is not on a branch and HEAD does not resolve to a commit, so there is nothing to name this run by"
        exit 2
    }
    $branch = "camel-sha-$($commit.Substring(0, 12))"
    $detached = $true
    Write-Host "[camel-remote] $name is a detached HEAD at $($commit.Substring(0, 12)); the run is recorded by that commit and staged under this run's own scratch ref"
}
# `-AstOnly` selects which lines a recording rewrites; with no recording there is no stage that could
# read it, and a request nobody carries out must not look like one that ran.
if ($AstOnly.Count -gt 0 -and -not $UpdateAstHashes) {
    Write-Host "[camel-remote] -AstOnly names what -UpdateAstHashes rewrites; give -UpdateAstHashes, or drop -AstOnly"
    exit 2
}
# The same rule for the other side of the same stage: `-AstDrop` is a permission the write-back
# reads, and with no write-back there is nothing that could honour it.
if ($AstDrop.Count -gt 0 -and -not $UpdateAstHashes) {
    Write-Host "[camel-remote] -AstDrop names a row -UpdateAstHashes may lose; give -UpdateAstHashes, or drop -AstDrop"
    exit 2
}
# And the narrowing itself has to narrow. A glob that names no `.cml` of this tree, or a flag that
# arrived with nothing after the split, reaches the host as `--only` selecting none -- where the
# answer is a sentence about the selection rather than about the flag, one host run later. Both are
# refused here, from the flag's own name.
$astProblems = @()
if ($PSBoundParameters.ContainsKey('AstOnly')) {
    $astProblems += @(Get-CamelGlobProblems -Globs $AstOnly -Flag '-AstOnly' -Root $Path -Named)
}
if ($astProblems.Count -gt 0) {
    foreach ($problem in $astProblems) { Write-Host "[camel-remote] $problem" }
    exit 2
}

# What `-Plan` names, said before the push (see `camel-remote-targets.ps1`). The opening lines of a
# run used to say nothing about the target, so a reader had to wait for the runner's `[tier]` line,
# after the build, to learn how many plan files the run was about -- and that line never says whether
# the number is the target's own contents or a layer the target was silently widened to.
. (Join-Path $PSScriptRoot 'camel-remote-targets.ps1')
# These three are read unconditionally when the host script is built, and only one of the three
# target paths (`-Plan`, `-Changed`, `-Clean`) computes them: a run with no `-Plan`, or a `-Clean`,
# or a `-Changed`, must still build. So they get their defaults here, before the branch, and the
# `-Plan` branch only refines them. `$null.ToString()` on the host-script path was what turned a
# `-Clean` into "You cannot call a method on a null-valued expression".
$planTargetsText = ''
# This run's slot class, for the reading's [budget] line: a run in the reserved slot (the merge
# seat, a promotion) or a lane slot, and the line has to say which class it was. Width is a separate
# fact: only a `-Kind promote` run may reach sixteen cases; every other run, a merge seat in the
# reserved slot included, is capped at eight.
$budgetKind = if ($Reserved) { 'reserved' } else { 'lane' }
$planIsGpuPlan = $false
if ($Changed -and $Plan.Count -gt 0) {    # `-Changed` selects the plans the change touches and the plan stage runs that selection, not the
    # `-Plan` list (`$runPlan` below). Saying which of the two is being read is the whole point here.
    Write-Host ("[camel-remote] plan target: -Changed selects the plans this change touches; the {0} -Plan target(s) named here ({1}) are not read" -f `
        $Plan.Count, ($Plan -join ', '))
} elseif (-not $Clean -and $Plan.Count -gt 0) {
    $planTargets = @(Resolve-CamelPlanTarget -Values $Plan -Root $Path)
# `--jobs` is the width one run works at. A `gpu` target starts a worker pair per case (a cpu
# worker and the device side), so its width is counted at two cores a job and is half the plan
# width limit (sixteen for a promotion, eight otherwise; the reserved slot's merge seat is under
# that limit too). The halving and the limit are applied in the plan stage, and the reading's
# [budget] line says which class it was.
# Only a path segment counts: a directory named `gpu` or a file `gpu.plan.toml`. A case or plan whose
# *name* happens to contain `gpu` (a `gpu_fusion` case that runs on the CPU) is not a gpu plan, and
# narrowing it would be measuring the wrong tree.
# The question lives beside the resolver: `$planTargets` are objects (`Kind`/`Name`/`Full`/`Plans`), and
# joining the objects themselves stringifies to nothing that names a path, so this pattern never
# matched and every gpu target ran at the plain width. `Test-CamelGpuPlanTarget` reads `Name` and has
# its own checks in camel-remote-targets.test.ps1.
$planIsGpuPlan = Test-CamelGpuPlanTarget -Targets $planTargets

    # The whole plan tree is a layer question, and the runner answers it silently with `fast`. A run
    # that starts one layer while its target says "the whole tree" cannot be told from a complete
    # reading afterwards, so the target is refused before anything is pushed -- one word says what
    # was meant, and `-UpdateGolden` (which reads no layer) is exempt.
    $targetRefusal = @(Get-CamelPlanTargetRefusal -Targets $planTargets -Tier $Tier -Golden:$UpdateGolden)
    if ($targetRefusal.Count -gt 0) {
        foreach ($reason in $targetRefusal) { Write-Host $reason }
        exit 2
    }
    Write-Host (Format-CamelPlanTargetLine -Targets $planTargets -Tier $Tier -Golden:$UpdateGolden)
}

    $orphanGuard = @'
# --- host orphan guard: extracted and run by internal/tools/camel-remote-orphan.test.ps1 ---
# This script is started by sshd's session process and has no terminal, so when the workstation side
# dies (the ssh client is killed, the session is stopped, the machine sleeps) nothing sends it a
# hangup: the session process exits, this script is reparented, and everything under it keeps running,
# queued for a slot nobody will ever read the result of. The watchdog below is what ends it.
orphan_ppid() {
    local s
    s=$(cat "/proc/$1/stat" 2>/dev/null) || return 1
    s=${s##*) }
    set -- $s
    printf '%s' "$2"
}
# Every descendant of $1 (never the subtree rooted at $2), found through the parent links in
# /proc/*/stat: a descendant may have moved to its own process group or session, so the process group
# says nothing about who belongs to the run.
orphan_descendants() {
    local root="$1" skip="$2" f s pid ppid cur
    local -A kids=()
    for f in /proc/[0-9]*/stat; do
        { read -r s < "$f"; } 2>/dev/null || continue
        pid=${f#/proc/}; pid=${pid%/stat}
        s=${s##*) }
        set -- $s
        ppid=$2
        kids[$ppid]="${kids[$ppid]:-} $pid"
    done
    local queue=("$root") out=()
    while [ ${#queue[@]} -gt 0 ]; do
        cur=${queue[0]}; queue=("${queue[@]:1}")
        for pid in ${kids[$cur]:-}; do
            [ "$pid" = "$skip" ] && continue
            out+=("$pid"); queue+=("$pid")
        done
    done
    echo "${out[@]:-}"
}
# The process group of $1, from the same line `orphan_ppid` reads: after `(comm)` come the state,
# the parent and then the group, so the group is field 3.
orphan_pgrp() {
    local s
    s=$(cat "/proc/$1/stat" 2>/dev/null) || return 1
    s=${s##*) }
    set -- $s
    printf '%s' "$3"
}
# The out/<tag> link a run puts in its checkout -- to an install it found, or to the kept copy of a
# build whose tree it left for a slot -- is removed by the run's own cleanup on its normal exit. An
# ending that never reaches that line (an early refusal, the watchdog ending it for a gone reader,
# -Cancel) must take the link too: left in the checkout it answers the next run's out/<tag> with this
# run's install, and the next -NoBuild run reads its own sources as newer than that install's binary
# and refuses with exit 4. The run writes the link's path to a note beside its scratch when it makes
# the link; only the link the note names, and only while it is a symlink, is unlinked here. What it
# points at (a kept install, or another tree's) is never touched, and a real out/<tag> directory is
# not this note's to remove. The note is read before the scratch that holds it goes.
orphan_drop_out_link() {
    local note="${orphan_out_link:-}" link target
    [ -n "$note" ] && [ -f "$note" ] || return 0
    while IFS= read -r link; do
        [ -n "$link" ] && [ -L "$link" ] || continue
        target=$(readlink -- "$link" 2>/dev/null)
        rm -f -- "$link" 2>/dev/null || continue
        echo "[camel-remote] out/${link##*/}: the symlink to ${target:-?} is removed with the run that made it: the run was ended before its own cleanup, and the install it points at is not touched"
    done < "$note"
    rm -f -- "$note" 2>/dev/null
    return 0
}
orphan_watch() {
    local reader="$1" run="$2" log="$3" poll="${CAMEL_ORPHAN_POLL_S:-5}" grace="${CAMEL_ORPHAN_GRACE_S:-10}"
    local me="$BASHPID" now seen=" " my_pg
    my_pg=$(orphan_pgrp "$me" 2>/dev/null)
    # Every pid this run has been seen with, not only the ones under it at the end. The parent links
    # answer "who is under the run now", and they stop answering the moment the run's own shell dies:
    # the kernel reparents its children, and a build started under `setsid` is a session of its own
    # from the first instant. So each poll writes down what it can see, and the end kills the union:
    # what is under the run then, and everything that was. A process left behind keeps the checkout
    # lock held and keeps the CPU time it was given, which is why the sweep does not lean on the
    # parent links alone.
    orphan_remember() {
        local one pgid
        for one in $(orphan_descendants "$run" "$me"); do
            case " $seen " in *" $one "*) ;; *) seen="$seen$one ";; esac
        done
        # The same list on disk, with the group each pid leads. The run's own exit sweeps from this
        # file: by then a process the run started may have been adopted by init, and the parent links
        # no longer name it. Rewritten every poll rather than appended to, because it is a reading of
        # what was alive, and the sweep below is the one place that decides what to do about it.
        if [ -n "${orphan_seen:-}" ]; then
            : > "$orphan_seen" 2>/dev/null || return 0
            for one in $seen; do
                pgid=$(orphan_pgrp "$one" 2>/dev/null)
                [ -n "$pgid" ] && echo "$one $pgid" >> "$orphan_seen" 2>/dev/null
            done
        fi
    }
    # The same list, ended -- and then the groups it leads. A build runs under `setsid`, so ending
    # its leader leaves the compilers under it running; the group is the only handle on them. This
    # watchdog's own group is skipped: it is the run's group, and ending it would end the kill before
    # its second pass.
    orphan_end_pids() {
        local one pgid
        [ -n "${seen// /}" ] || return 0
        for one in $seen; do
            kill "-$1" "$one" 2>/dev/null
            pgid=$(orphan_pgrp "$one" 2>/dev/null)
            [ -n "$pgid" ] && [ "$pgid" != "$my_pg" ] && kill "-$1" -- "-$pgid" 2>/dev/null
        done
    }
    # A reader that is gone may be a network that dropped: the caller then connects again and names its
    # new session in the reader file. The run is given `attach` seconds for that before it is ended.
    # `-Cancel` calls this without a copy, and then there is nobody to wait for.
    local attach="${CAMEL_ORPHAN_ATTACH_S:-30}" waited=0 attached= next=
    [ -n "${orphan_copy:-}" ] || attach=0
    while :; do
        orphan_remember
        now=$(orphan_ppid "$run") || break
        if kill -0 "$reader" 2>/dev/null && { [ "$now" = "$reader" ] || [ -n "$attached" ]; }; then
            waited=0; sleep "$poll"; continue
        fi
        next=
        [ -n "${orphan_copy:-}" ] && next=$(cat "${orphan_copy%.out}.reader" 2>/dev/null)
        if [ -n "$next" ] && [ "$next" != "$reader" ] && kill -0 "$next" 2>/dev/null; then
            echo "[camel-remote] the reader $reader is gone and $next reads on" >> "$log"
            reader=$next; attached=1; continue
        fi
        [ "$waited" -lt "$attach" ] || break
        sleep "$poll"; waited=$((waited + poll))
    done
    echo "[camel-remote] the process that started this run ($reader) is gone: ending the run $run and everything under it" >> "$log"
    # Frozen first, so that the run does not go on to its next step as its children die. Frozen is not
    # dead, and that is the point of doing it first: a stopped process keeps its parent links, so the
    # sweep below still sees what it started rather than a set of children the kernel has adopted.
    kill -STOP "$run" 2>/dev/null
    orphan_remember
    orphan_end_pids TERM
    sleep "$grace"
    orphan_remember
    orphan_end_pids KILL
    kill -KILL "$run" 2>/dev/null
    # Ending the processes closes their descriptors, and that is how the slots this run held
    # (`flock`s) are given back: nothing here releases them by name.
    #
    # The record in the lock file is not a descriptor, and closing the fd does not clear it: a
    # record naming this run's own pid is what the next job reads as "this checkout is busy", so
    # it is cleared here by the side that ended the run. The record names the pid it belongs to
    # (`pid=<pid>`), and `$run` is that pid, so only this run's own record matches -- the lock may
    # have passed to another run while this one was being ended, and its record is not ours.
    if [ -n "${tree_lock:-}" ] && [ -r "$tree_lock" ]; then
        _rec=$(head -n 1 "$tree_lock" 2>/dev/null)
        case "$_rec" in
            *"pid=$run "*) : > "$tree_lock" 2>/dev/null
                            echo "[camel-remote] the lock record naming pid $run is cleared" >> "$log" ;;
        esac
    fi
    # >>> ended_run_cleanup
    # The run note is the host's other half of "who was running": the note names the run and
    # its pid, and a note left by a killed run is what the next run would list as company.
    # The watchdog that ended the run is the side that clears it.
    if [ -n "${orphan_run_id:-}" ]; then
        rm -f "/tmp/camel-host-runs/${orphan_run_id:-}" 2>/dev/null
        echo "[camel-remote] the run note naming ${orphan_run_id:-} is cleared" >> "$log"
    fi
    # The active holder record of a slot names the pid that held it; it is not a descriptor
    # and closing the slot does not clear it. Only the record naming this run's pid is cleared,
    # and the same line is kept as the slot's last-holder record so the next occupant can say
    # whose tree leftovers it is discarding and that the run has ended.
    _slot_dir="${CAMEL_SLOT_DIR:-$HOME/camel-slots}"
    for _holder in "$_slot_dir"/*.holder; do
        [ -r "$_holder" ] || continue
        case "$_holder" in *.last-holder) continue ;; esac
        _hrec=$(head -n 1 "$_holder" 2>/dev/null)
        case "$_hrec" in
            *"pid=$run "*)
                printf '%s\n' "$_hrec" > "${_holder%.holder}.last-holder" 2>/dev/null
                rm -f "$_holder" 2>/dev/null
                echo "[camel-remote] the slot holder record naming pid $run is cleared" >> "$log" ;;
        esac
    done
    # The out/<tag> link the run put in its checkout goes the way the normal exit takes it, and this
    # was the ending that never reached that line. `tee` because the run's own watchdog writes its
    # log to /dev/null while -Cancel's caller reads this output.
    orphan_drop_out_link | tee -a "$log"
    # <<< ended_run_cleanup
    exit 0
}
orphan_begin() {
    local stamp base f n
    mkdir -p "$orphan_dir" 2>/dev/null || return 0
    stamp=$(date +%Y%m%d-%H%M%S)-$$
    base="$orphan_dir/$stamp"
    # The name of this run's copy, for the pointer the remote script prints after the guard is sourced
    # (and for anyone reading the host afterwards): the copy is the only place a `[SUMMARY]` survives
    # the workstation side going away, so the path is said rather than hunted for afterwards.
    orphan_copy="$base.out"
    # What the watchdog has seen under the run, with the group each pid leads: the reading the run's
    # own exit sweeps from. Beside the output for the same reason the output is kept.
    orphan_seen="$base.pids"
    # The script itself, kept beside the output for the same reason and with the same stamp. A run
    # that fails on a line of this script leaves nothing readable behind: the scratch the caller
    # generated it in is removed when the run ends, so a run that fails on one of its own lines leaves
    # no readable copy behind and the failing line has to be guessed at from the log's order. Kept rather than the whole scratch: what a failure of this kind needs is
    # the text that was executed, and that is this file. BASH_SOURCE rather than $0 because a sourced
    # fragment keeps the caller's $0 but names itself here.
    orphan_script="$base.sh"
    if [ -n "${BASH_SOURCE[0]:-}" ] && [ -r "${BASH_SOURCE[0]}" ]; then
        cp -- "${BASH_SOURCE[0]}" "$orphan_script" 2>/dev/null || orphan_script=
    else
        orphan_script=
    fi
    # The host's copy of the run's output. Each stream still reaches ssh byte for byte; a tee whose
    # reader went away ignores the broken pipe and keeps writing the file, so what came before is kept.
    # The pair is made on disk before the prune below counts it: a tee the shell starts asynchronously
    # may create the file a moment after the count, and then "the newest 20 pairs" keeps 21.
    : >> "$base.out"
    : >> "$base.err"
    # What a caller whose connection was lost starts to read on: `bash <stamp>.attach <first byte>`.
    # The copy is followed until the run's process is gone; its exit line is then said once more, since
    # the tee may write it a moment after that process ended.
    cat > "$base.attach" 2>/dev/null <<'ATTACH'
base=${0%.attach}
echo "$PPID" > "$base.reader"
tail -c "+$1" --pid="${base##*-}" -f -- "$base.out" 2>/dev/null
sleep 1
echo
grep -a '^__CAMEL_REMOTE_EXIT__=' "$base.out" | tail -n 1
echo "__CAMEL_REMOTE_ATTACH_END__"
ATTACH
    exec > >(trap '' PIPE; exec tee --output-error=warn-nopipe -a "$base.out") \
         2> >(trap '' PIPE; exec tee --output-error=warn-nopipe -a "$base.err" >&2)
    # Only the newest 20 pairs stay.
    n=0
    for f in $(ls -1t "$orphan_dir"/*.out 2>/dev/null); do
        n=$((n + 1))
        if [ "$n" -gt 20 ]; then rm -f "$f" "${f%.out}.err" "${f%.out}.sh" "${f%.out}.pids" "${f%.out}.attach" "${f%.out}.reader"; fi
    done
    orphan_watch "$1" "$$" "$base.err" </dev/null >/dev/null 2>&1 &
    orphan_watch_pid=$!
    trap orphan_end EXIT
}
# The command line of $1 as one word, for telling the run's own copies of its streams from the
# processes it started: `tee` writes those copies, so `tee` is what the sweep below must leave alone.
orphan_comm() {
    sed -n '1p' "/proc/$1/comm" 2>/dev/null
}
# The watchdog ends with the run, and so does whatever the run still has under it. A case is started
# as its own process group and a build under `setsid`, so ending the run's own shell leaves them
# running on a host nobody is watching: that is how four cases of one plan were still alive 21 hours
# after the run they belonged to had ended. The groups are ended first (the group is the only handle
# on what a `setsid` build started), then the pids, and the copies of the two streams are skipped:
# killing a `tee` here would cut the run's own last lines out of the file kept for it. A later
# `trap ... EXIT` replaces this one, so it calls this itself.
orphan_end() {
    local grace="${CAMEL_ORPHAN_GRACE_S:-10}" pass one pgid comm my_pg reader_pg found
    # The watchdog ends the run by `exit`ing, and that runs this too: there `orphan_watch_pid` is not
    # set (it is assigned after the watchdog is started), and the pass already ended what it found.
    [ -n "${orphan_watch_pid:-}" ] || return 0
    kill "$orphan_watch_pid" 2>/dev/null
    orphan_watch_pid=
    my_pg=$(orphan_pgrp "$BASHPID" 2>/dev/null)
    # The group of whatever started this run is not ended: it is the session's, and the sweep is
    # here to end what the run started, not the run's own caller.
    reader_pg=$(orphan_pgrp "$(orphan_ppid "$BASHPID" 2>/dev/null)" 2>/dev/null)
    for pass in TERM KILL; do
        found=" "
        if [ -n "${orphan_seen:-}" ] && [ -s "$orphan_seen" ]; then
            while read -r one pgid; do
                [ -n "$one" ] || continue
                case $found in *" $one "*) continue ;; esac
                kill -0 "$one" 2>/dev/null || continue
                found="$found$one "
                [ -n "$pgid" ] && [ "$pgid" != 0 ] && [ "$pgid" != "$my_pg" ] && [ "$pgid" != "$reader_pg" ] \
                    && kill "-$pass" -- "-$pgid" 2>/dev/null
                comm=$(orphan_comm "$one")
                [ "$comm" = tee ] || kill "-$pass" "$one" 2>/dev/null
            done < "$orphan_seen"
        fi
        for one in $(orphan_descendants "$$" "" 2>/dev/null); do
            case $found in *" $one "*) continue ;; esac
            found="$found$one "
            comm=$(orphan_comm "$one")
            pgid=$(orphan_pgrp "$one" 2>/dev/null)
            [ -n "$pgid" ] && [ "$pgid" != "$my_pg" ] && [ "$pgid" != "$reader_pg" ] \
                && kill "-$pass" -- "-$pgid" 2>/dev/null
            [ "$comm" = tee ] || kill "-$pass" "$one" 2>/dev/null
        done
        # A run that ends with nothing under it ends as it did before this sweep existed.
        [ -n "${found// /}" ] || break
        [ "$pass" = TERM ] && sleep "$grace"
    done
    [ -n "${orphan_seen:-}" ] && rm -f "$orphan_seen" 2>/dev/null
    # A run that refuses early (or leaves by any other way that reaches this trap) may already have
    # put its out/<tag> link in the checkout: the normal cleanup line never ran, so it goes here,
    # before the scratch that holds the note is removed.
    orphan_drop_out_link
    # The run's scratch goes with it on every way out that reaches a trap: the watchdog's end, a
    # signal or an early refusal never reaches the line that removes it on the normal path.
    [ -n "${orphan_scratch:-}" ] && rm -rf -- "$orphan_scratch" 2>/dev/null
    return 0
}
orphan_begin "$PPID"
# --- end host orphan guard ---
'@
# One checkout per worktree name, kept for its sources; its build directory is its slot's. `-Clean` throws
# the checkout and that slot's `build/` away when a task is finished; the stale ones are reclaimed at the start of a run, but only those
# that carry a creation record (`~/camel-work/.records/`) and that no run is inside -- a checkout
# whose local worktree is gone is only disk, and "looks only like disk" is not a reading.
if ($DryRun -and ($Clean -or $Cancel -or $CleanupOnly)) {
    Write-Host '[camel-remote] -DryRun reports what the disk guard would reclaim, so it cannot be combined with -Clean, -Cancel or -CleanupOnly, which are removals of their own'
    exit 2
}

# -Clean removes the checkout and exits before anything is built, planned or measured, so it is an
# action of its own and not a modifier of another one. Beside another action the combination is
# refused: a run that removes the checkout and has nothing to report must not be read as a run that
# measured nothing and passed, so the refusal names the two steps it needs -- clean first, then a
# second run that asks for what was asked here. `-Cancel` and `-CancelCheckout` are actions of the
# same kind and answer the same way.
if ($Clean -or $Cancel -or $CancelCheckout) {
    $cleanAction = if ($Clean) { '-Clean' } elseif ($Cancel) { '-Cancel' } else { '-CancelCheckout' }
    $cleanAlsoGiven = @(
        'Build', 'Plan', 'Entry', 'Check', 'ChangedArg', 'Tier', 'Generate', 'DryRun', 'UpdateGolden',
        'UpdateAstHashes', 'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'NoBuild', 'Jobs',
        'BuildJobs', 'Config', 'Kind', 'ApprovedBy', 'Backends', 'RunCamel', 'RunCamelTimeoutSeconds', 'GcMode', 'KeepOutput', 'CleanupOnly'
    ) | Where-Object { $PSBoundParameters.ContainsKey($_) }
    if (@($cleanAlsoGiven).Count -gt 0) {
        $cleanNamed = (@($cleanAlsoGiven) | ForEach-Object { if ($_ -eq 'ChangedArg') { '-Changed' } else { "-$_" } }) -join ', '
        Write-Host "[camel-remote] $cleanAction removes the checkout and exits, building and measuring nothing, so it is an action of its own: it cannot be given beside $cleanNamed. Run $cleanAction first, then start a second run that asks for $cleanNamed."
        exit 2
    }
}
if ($CleanupOnly) {
    # The scheduled cleanup's host half: sweeps and exits, taking no checkout lock, build slot or test
    # slot and asking for no plan. It is an action of its own for the same reason -Clean is.
    $cleanupAlsoGiven = @(
        'Build', 'Plan', 'Entry', 'Check', 'ChangedArg', 'Tier', 'Generate', 'DryRun', 'UpdateGolden',
        'UpdateAstHashes', 'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'NoBuild', 'Jobs',
        'BuildJobs', 'Config', 'Kind', 'ApprovedBy', 'Backends', 'RunCamel', 'RunCamelTimeoutSeconds',
        'GcMode', 'KeepOutput', 'Clean', 'Cancel', 'CancelCheckout', 'CancelRun', 'InstallHostBareGuard'
    ) | Where-Object { $PSBoundParameters.ContainsKey($_) }
    if (@($cleanupAlsoGiven).Count -gt 0) {
        $cleanupNamed = (@($cleanupAlsoGiven) | ForEach-Object { if ($_ -eq 'ChangedArg') { '-Changed' } else { "-$_" } }) -join ', '
        Write-Host "[camel-remote] -CleanupOnly runs the host sweeps and exits, building and measuring nothing, so it is an action of its own: it cannot be given beside $cleanupNamed. Run -CleanupOnly on its own."
        exit 2
    }
}
if ($InstallHostBareGuard) {
    # The staging guard is installed here rather than by hand: the host is not a machine a lane edits
    # directly, and a hook copied in "to see if it works" is a hook nobody knows the state of. The
    # script is transferred from this tree, made executable, and moved into place in one step, so the
    # bare never has a half-written hook. The two guarded refs are read before and after: the install
    # touches no branch, and the transcript has to show that rather than say it.
    $guardAlsoGiven = @(
        'Build', 'Plan', 'Entry', 'Check', 'ChangedArg', 'Tier', 'Generate', 'DryRun', 'UpdateGolden',
        'UpdateAstHashes', 'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'NoBuild', 'Jobs',
        'BuildJobs', 'Config', 'Kind', 'ApprovedBy', 'Backends', 'RunCamel', 'RunCamelTimeoutSeconds',
        'Clean', 'Cancel', 'CancelCheckout', 'CancelRun', 'CleanupOnly', 'GcMode', 'KeepOutput'
    ) | Where-Object { $PSBoundParameters.ContainsKey($_) }
    if (@($guardAlsoGiven).Count -gt 0) {
        $guardNamed = (@($guardAlsoGiven) | ForEach-Object { if ($_ -eq 'ChangedArg') { '-Changed' } else { "-$_" } }) -join ', '
        Write-Host "[camel-remote] -InstallHostBareGuard writes the staging guard and exits, building and measuring nothing, so it is an action of its own: it cannot be given beside $guardNamed."
        exit 2
    }
    $guardSource = Join-Path $PSScriptRoot 'host-bare-guard/pre-receive.sh'
    if (-not (Test-Path $guardSource)) {
        Write-Host "[camel-remote] -InstallHostBareGuard needs $guardSource, and this tree has no such file."
        exit 2
    }
    $guardHostName = (@(& $sshExe $script:CamelAliveOptions $sshHost 'uname -n' 2>&1) | ForEach-Object { "$_".Trim() }) -join ' '
    $guardRefs = @('refs/heads/integration', 'refs/heads/develop')
    $guardRead = {
        $lines = @(git -C $Path ls-remote "${SshHost}:$Bare" $guardRefs 2>&1)
        $readExit = $LASTEXITCODE
        foreach ($line in $lines) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        if ($readExit -ne 0) { Write-Host "[camel-remote]   (git ls-remote exited $readExit)" }
    }
    Write-Host "[camel-remote] host = $guardHostName; staging bare = $SshHost`:$Bare; guard = $Bare/hooks/pre-receive"
    Write-Host '[camel-remote] the staging before the install:'
    & $guardRead
    $guardIncoming = "${sshHost}:$Bare/hooks/pre-receive.incoming"
    $copied = @(& $scpExe $script:CamelAliveOptions $guardSource $guardIncoming 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Host '[camel-remote] the guard could not be copied to the staging:'
        foreach ($line in $copied) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] camel-remote exit 2 (the staging guard was not installed)'
        exit 2
    }
    $placed = @(& $sshExe $script:CamelAliveOptions $sshHost "chmod 0755 '$Bare/hooks/pre-receive.incoming' && mv '$Bare/hooks/pre-receive.incoming' '$Bare/hooks/pre-receive' && ls -l '$Bare/hooks/pre-receive'" 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Host '[camel-remote] the guard could not be put in place on the staging:'
        foreach ($line in $placed) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] camel-remote exit 2 (the staging guard was not installed)'
        exit 2
    }
    foreach ($line in $placed) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
    Write-Host '[camel-remote] the staging after the install:'
    & $guardRead
    Write-Host '[camel-remote] the staging guard is in place: a push to refs/heads/integration or refs/heads/develop is refused there, and every other ref is let through.'
    exit 0
}
# The host cold-data entry (`scripts/host-cleanup-list.sh`): judge and list one written list, move
# exactly that list, or scan and write a candidate list. It is an action of its own like
# -CleanupOnly: no build, no plan, no slot. The target of a move is the machine-local setting
# coldMoveTarget; a move without one is refused before anything is sent to the host, and a list is
# only listed whatever the settings say. The host script is copied to the host's temporary directory
# for this one invocation and removed after it. The script's own rules (explicit list only, copy ->
# verify hash and entry count -> symlink -> remove, resume, per-item record) are in its header.
if ($HostCleanupList -ne '' -or $HostCleanupMove -or $HostCleanupCandidates -ne '') {
    $coldAlsoGiven = @(
        'Build', 'Plan', 'Entry', 'Check', 'ChangedArg', 'Tier', 'Generate', 'DryRun', 'UpdateGolden',
        'UpdateAstHashes', 'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'NoBuild', 'Jobs',
        'BuildJobs', 'Config', 'Kind', 'ApprovedBy', 'Backends', 'RunCamel', 'RunCamelTimeoutSeconds',
        'Clean', 'Cancel', 'CancelCheckout', 'CancelRun', 'CleanupOnly', 'InstallHostBareGuard',
        'GcMode', 'KeepOutput'
    ) | Where-Object { $PSBoundParameters.ContainsKey($_) }
    if (@($coldAlsoGiven).Count -gt 0) {
        $coldNamed = (@($coldAlsoGiven) | ForEach-Object { if ($_ -eq 'ChangedArg') { '-Changed' } else { "-$_" } }) -join ', '
        Write-Host "[camel-remote] -HostCleanupList/-HostCleanupMove/-HostCleanupCandidates run the host cold-data entry and exit, building and measuring nothing, so it is an action of its own: it cannot be given beside $coldNamed."
        exit 2
    }
    $coldPlan = Get-CamelHostCleanupPlan -List $HostCleanupList -Move ([bool]$HostCleanupMove) -Candidates $HostCleanupCandidates -ColdMoveTarget "$($cfg.coldMoveTarget)"
    if ($coldPlan.Problem -ne '') {
        Write-Host "[camel-remote] $($coldPlan.Problem)"
        exit 2
    }
    $coldTree = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
    $coldScript = Join-Path (Join-Path $coldTree 'scripts') 'host-cleanup-list.sh'
    if (-not (Test-Path -LiteralPath $coldScript)) {
        Write-Host "[camel-remote] -HostCleanupList/-HostCleanupCandidates need $coldScript, and this tree has no such file."
        exit 2
    }
    $coldRemote = '/tmp/camel-remote-{0}-{1}-hostcleanup.sh' -f $name, (Get-Date -Format 'yyyyMMddHHmmss')
    $coldCopied = @(& $scpExe $script:CamelAliveOptions $coldScript "${sshHost}:$coldRemote" 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Host '[camel-remote] the host cold-data script could not be copied to the host:'
        foreach ($line in $coldCopied) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] camel-remote exit 2 (the host cold-data entry did not run)'
        exit 2
    }
    $coldKindText = switch ($coldPlan.Kind) {
        'candidates' { 'scan for cold candidates (nothing is moved)' }
        'move' { 'move the listed cold items (copy, verify, link, remove; resumable)' }
        default { 'list the written cold list (nothing is moved)' }
    }
    Write-Host "[camel-remote] host cold-data entry: $coldKindText"
    $coldArgs = Get-CamelHostCleanupArgs -Kind $coldPlan.Kind -List $coldPlan.List -Candidates $coldPlan.Candidates -Target $coldPlan.Target -Days 3
    $coldOut = @(& $sshExe $script:CamelAliveOptions $sshHost "bash '$coldRemote' $coldArgs 2>&1" 2>&1 | ForEach-Object { "$_" })
    $coldCode = $LASTEXITCODE
    foreach ($line in $coldOut) { if ("$line".Trim()) { Write-Host "[camel-remote] cold: $("$line".TrimEnd())" } }
    & $sshExe $script:CamelAliveOptions $sshHost "rm -f -- '$coldRemote'" 2>&1 | Out-Null
    if ($coldCode -eq 255) {
        Write-Host '[camel-remote] the host cold-data entry could not reach the host; nothing is known to have run.'
        Write-Host '[camel-remote] camel-remote exit 2 (the host cold-data entry did not run)'
        exit 2
    }
    Write-Host "[camel-remote] host cold-data entry exit $coldCode"
    exit $coldCode
}
if ($Clean) {
    # The build slot this checkout's last run took, from the run registry: a slot is taken per run, so the
    # registry is where "the slot this checkout used" is written down. Empty when no run of it recorded one.
    $cleanSlot = Get-CamelLastBuildSlot -RegistryPath (Join-Path $cfg.stateDir 'run-registry.jsonl') -Worktree $name
    # The reading's save point, from the one function the run script also uses (`$saveReadings`): what
    # the checkout holds is copied beside it before the checkout is removed. `-EveryRun` is this
    # caller's alone -- the checkout is going, so every run directory still in it is worth saving -- and
    # a plain run cannot inherit it by leaving a parameter out.
    $cleanSaveReadings = New-CamelSaveReadingsCommand -LogRoot '$d/test/results/log' -ReadingsRoot '$root/.readings' -EveryRun
    $cleanScript = @"
: "`${HOME:=`$(getent passwd "`$(id -un)" | cut -d: -f6)}"
root=`$HOME/$($cfg.hostWorkRoot)
d=`$root/$name
# `-Clean` removes a checkout because a person named it, which is not the guess rule 12 forbids.
# What it must still never remove is what lives beside the checkouts:
#   * the shared staging bare `~/camel-work/Camel.git`. On 2026-11-23 a lane cleared exactly that
#     while clearing a temporary checkout, and every lane pushes through it. A bare is not a
#     checkout: HEAD and objects sit at its top level.
#   * the bookkeeping this mechanism keeps (`tmp/`, the root; `.records/`, the creation records).
case "`$d" in "`$root"/?*) ;; *) echo "refusing to remove `$d: it is not under `$root"; exit 3;; esac
case "`$d" in */tmp|*/.records) echo "refusing to remove `$d: it is the cleanup root's own bookkeeping"; exit 3;; esac
if [ -f "`$d/HEAD" ] && [ -d "`$d/objects" ]; then echo "refusing to remove `$d: it is a bare repository, not a checkout"; exit 3; fi
# The checkout is about to go, and its `test/results/log/` goes with it. A reading is not part of
# the checkout: save every run directory the checkout holds into `~/<workroot>/.readings/<run id>/`
# first -- the same save point the run itself writes (`plan/` and `late/`), from the same function --
# so a `-Clean` never decides that the evidence it happened to find is deleted. This is also why the
# post-stage runs (the gpu observation's own runner invocations) stay readable: they are copied here
# by their own run id, not only this checkout's last run.
$cleanSaveReadings
# Never gate the removal on `[ -d ]`: a half-removed checkout (a leftover tmp/ or test/results/)
# makes the test false while the directory still exists, and the next clone then refuses a
# non-empty destination. Report what was there and remove it either way.
if [ -e "`$d" ]; then n=`$(du -sm "`$d" 2>/dev/null | cut -f1); rm -rf "`$d"; if [ -e "`$d" ]; then echo "still there after rm -rf: `$d"; else echo "removed `$n MB"; fi; else echo 'already gone'; fi
# The build directory of the one slot this checkout's last run used, and nothing of any other slot. A
# slot's lock is taken without waiting: a run that holds the slot is building in that directory, and
# removing it under that run is not a cleanup.
slot_n='$cleanSlot'
if [ -z "`$slot_n" ]; then
    echo 'no build slot recorded for this checkout: no build directory removed'
else
    b="`$root/.slots/build-`$slot_n/build"
    lock="`${CAMEL_SLOT_DIR:-`$HOME/camel-slots}/build-`$slot_n.lock"
    if [ -d "`$b" ]; then
        n=`$(du -sm "`$b" 2>/dev/null | cut -f1)
        if ( flock -n 9 || exit 1; rm -rf "`$b"; rm -f "`$root/.slots/build-`$slot_n.tree" ) 9>>"`$lock" && [ ! -e "`$b" ]; then
            echo "removed build directory `$b (`$n MB)"
        else
            echo "kept build directory `$b (`$n MB): slot `$slot_n is held by a run or the removal failed"
        fi
    else
        echo "no build directory at `$b: nothing to remove"
    fi
fi
rm -f "`$root/.records/$name"
# `-Clean` removes a checkout, not what the checkout left behind as a reading. The kept readings live
# beside the checkouts (`~/<workroot>/.readings/<run id>/`), are counted here so a person can see they
# survived, and are removed by the retention rule for readings and by nothing else -- a cleanup that
# deletes the record too is how evidence was lost the night this was written. Dot-named housekeeping
# (a `.removing-*` directory) and a `.partial` pack are not readings; they are not counted.
kept=`$(ls -1 "`$root/.readings" 2>/dev/null | grep -v '^\.' | grep -v '\.partial$' | wc -l)
echo "readings kept: `$kept run director(ies) under `$root/.readings (not removed by -Clean)"
"@
    # A here-string carries its line endings verbatim, and a carriage return before a newline
    # makes the remote shell read `d` with a trailing CR: `[ -e "$d" ]` is false for a directory
    # that is really there, and the run reports 'already gone' without removing anything. The run
    # script goes through the same normalization when it is written out.
    $cleanScript = $cleanScript -replace "`r`n", "`n"
    # One line per thing that happened: the script now names every run it saved before removing the
    # checkout, and an array interpolated into one string would join them with spaces -- the save list
    # (and the kept count after it) would arrive as one unreadable line exactly when it is longest.
    $cleanWait = Start-CamelWait -LimitSeconds 1800 -What "the host checkout clean-up (ssh)" -Where "checkout $name on $sshHost"
    try {
        $freed = @(& $sshExe $script:CamelAliveOptions $sshHost $cleanScript 2>&1 | ForEach-Object { "$_" })
    } finally {
        Stop-CamelWait $cleanWait
    }
    $cleanExit = $LASTEXITCODE
    foreach ($line in $freed) { Write-Host "[camel-remote] host checkout $name`: $line" }
    # A refusal is not a cleanup: report it as one, so a script calling `-Clean` cannot read
    # "nothing to remove" as "the disk is free".
    exit $cleanExit
}
# --- -Cancel: end the run that holds this checkout on the host --------------
# Two sides belong to one run, and both have to end before the checkout is anybody else's:
#
#   * this workstation's side -- the `camel-remote.ps1` process that started the run and the ssh
#     session under it. The host's watchdog ends a run when the process that started it is gone,
#     and only then: a workstation-side survivor is enough for the watchdog to believe somebody
#     is still waiting for the reading, so the run goes on and takes the checkout with it;
#   * the run on the host, which holds `/tmp/camel-tree-<cksum>.lock` for its whole life and whose
#     children (a build under `setsid` among them) keep holding it after their own shell is gone.
#
# So the workstation side is ended first, from the run registry (`run-registry.jsonl`), where each
# run records its own pid, checkout and phase; a pid is ended only when its command line still
# names this script, so a recycled pid is never somebody else's process. The host side then goes
# through the watchdog's own shutdown -- the same functions, extracted from the guard below, with
# `orphan_watch` called against the pid the lock names -- so "stop a run" has one implementation:
# freeze it, end what it started and the groups it leads, then KILL after a grace. The run's result
# directory takes a `CANCELLED` marker, so a reading cut short is never read back as one that
# finished.
#
# Only what the lock names is ended: the pid in the record, or when that pid is gone, the processes
# that have the lock file open. Nothing here ever ends a process by name. A checkout with no run
# says so and exits 0: nothing to end is not a failure.
if ($Cancel) {
    $cancelCheckout = if ($CancelCheckout -ne '') { $CancelCheckout } else { $name }
    $cancelPath = if ($CancelCheckout -ne '') { '' } else { $Path }

    $registryPath = Join-Path $cfg.stateDir 'run-registry.jsonl'
    $ended = 0
    $targets = @()
    $cancelPathFull = if ($cancelPath -ne '') {
        try { [IO.Path]::GetFullPath($cancelPath) } catch { $cancelPath }
    } else { '' }
    $sameCancelTree = {
        param($row)
        if ($cancelPathFull -ne '') {
            if ($null -eq $row.path) { return $false }
            try {
                return [string]::Equals([IO.Path]::GetFullPath([string]$row.path), $cancelPathFull,
                                        [StringComparison]::OrdinalIgnoreCase)
            } catch {
                return $false
            }
        }
        return ($null -ne $row.worktree -and $row.worktree -eq $cancelCheckout)
    }
    if (Test-Path $registryPath) {
        # One line per snapshot and several per run, so the last line per pid is the row to read.
        $rows = @{}
        foreach ($line in (Get-Content -Path $registryPath)) {
            if ([string]::IsNullOrWhiteSpace($line)) { continue }
            try { $row = $line | ConvertFrom-Json } catch { continue }
            if ($null -eq $row.pid) { continue }
            $rows["$($row.pid)"] = $row
        }
        foreach ($row in $rows.Values) {
            if ($row.pid -eq $PID) { continue }
            if (-not (& $sameCancelTree $row)) { continue }
            if ($CancelRun -ne '' -and "$($row.runId)" -ne $CancelRun) { continue }
            if (-not (Get-Process -Id $row.pid -ErrorAction SilentlyContinue)) { continue }
            $proc = Get-CimInstance Win32_Process -Filter "ProcessId = $($row.pid)" -ErrorAction SilentlyContinue
            $cmdLine = if ($null -ne $proc) { [string]$proc.CommandLine } else { '' }
            if ($cmdLine -notmatch 'camel-remote\.ps1') {
                Write-Host ("[camel-remote] -Cancel: pid {0} is alive but its command line does not name camel-remote.ps1; not ending it ({1})" -f $row.pid, $cmdLine)
                continue
            }
            $targets += $row
        }
    }

    # A row whose process is already gone is not a target -- nothing can be asked to stop -- but it is
    # still what the panel and the status page see as `starting`. `-Cancel` is the action a person takes
    # after a run was withdrawn, so close those rows for this checkout here, by appending the finish
    # they never wrote. A row of a live target is skipped by the same liveness rule.
    $closureRows = @()
    if (Test-Path -LiteralPath $registryPath) {
        foreach ($row in @(Get-RunRegistryLatestRows -Path $registryPath)) {
            if ($row.pid -eq $PID) { continue }
            if (-not (& $sameCancelTree $row)) { continue }
            if ($CancelRun -ne '' -and "$($row.runId)" -ne $CancelRun) { continue }
            $closureRows += $row
        }
    }
    if ($closureRows.Count -gt 0) {
        $closeMutex = New-Object System.Threading.Mutex($false, 'Global\CamelRunRegistry')
        $closedRows = @()
        try {
            $closedRows = @(Close-CamelDeadRegistryRows -RegistryPath $registryPath -Mutex $closeMutex -Rows $closureRows)
        } finally {
            $closeMutex.Dispose()
        }
        foreach ($one in $closedRows) {
            Write-Host ("[camel-remote] -Cancel: run {0} of this checkout has no live process; marked abandoned, so the panel and status page stop listing it as starting" -f $one.runId)
        }
    }

    # The first half is a request, not a kill. Each run that may be stopped is asked to stop by a file
    # named for it under `cancel-requests/` in stateDir -- the run reads it in the loop that is already
    # waiting on its own stream -- so that the run itself ends its side, prints `state=cancelled` and
    # exits 10. The word proves the run answered: a killed process cannot say a word.
    $requestDir = Join-Path $cfg.stateDir 'cancel-requests'
    $requested = @()
    foreach ($target in $targets) {
        $null = New-Item -ItemType Directory -Path $requestDir -Force -ErrorAction SilentlyContinue
        $requestPath = Join-Path $requestDir ("{0}.stop" -f $target.runId)
        try {
            [System.IO.File]::WriteAllText($requestPath, ("requested {0}`n" -f (Get-Date).ToString('o')))
        } catch {
            Write-Host ("[camel-remote] -Cancel: could not write the stop request for run {0} ({1}); it will be ended as before" -f $target.runId, $_)
        }
        Write-Host ("[camel-remote] -Cancel: asked run {0} (pid {1}, phase {2}) to stop: it ends itself and reports state=cancelled (exit 10)" -f $target.runId, $target.pid, $target.phase)
        $requested += [pscustomobject]@{ row = $target; request = $requestPath; answered = $false }
    }

    # The second half is the wait for that answer. `state=cancelled` in the registry is the run saying
    # it; a pid that is gone is not an answer, and neither is a word this script writes on the run's
    # behalf. When the registry cannot be read at all, the wait ends at once and every target is ended
    # the old way -- a `-Cancel` that cannot hear the answer still stops the run.
    if ($requested.Count -gt 0) {
        $graceSeconds = 30
        $registryReadable = Test-Path -LiteralPath $registryPath
        if (-not $registryReadable) {
            Write-Host "[camel-remote] -Cancel: the run registry is not there, so no run's own answer can be heard; every run that may be stopped is ended as before"
        }
        $deadline = (Get-Date).AddSeconds($graceSeconds)
        while ($registryReadable -and (Get-Date) -lt $deadline) {
            $pending = @($requested | Where-Object { -not $_.answered })
            if ($pending.Count -eq 0) { break }
            foreach ($one in $pending) {
                $answered = $false
                try {
                    foreach ($line in (Get-Content -Path $registryPath -ErrorAction SilentlyContinue)) {
                        if ([string]::IsNullOrWhiteSpace($line)) { continue }
                        $row = $null
                        try { $row = $line | ConvertFrom-Json } catch { continue }
                        if ($null -eq $row.runId -or "$($row.runId)" -ne "$($one.row.runId)") { continue }
                        if ($row.state -eq 'cancelled') { $answered = $true; break }
                    }
                } catch { }
                if ($answered) { $one.answered = $true }
            }
            Start-Sleep -Milliseconds 250
        }
    }

    # The third half is what did not answer: ended as before, and recorded under a different word.
    # Nothing here is the run's own answer -- the process was killed -- so the row says
    # `cancelled-forced`, and a reader that sees the two words knows which happened.
    foreach ($one in $requested) {
        if ($one.answered) {
            Write-Host ("[camel-remote] -Cancel: run {0} answered: it reports state=cancelled and exits 10; its process is left to finish on its own" -f $one.row.runId)
            $ended++
            if (Test-Path -LiteralPath $one.request) { Remove-Item -LiteralPath $one.request -Force -ErrorAction SilentlyContinue }
            continue
        }
        Write-Host ("[camel-remote] -Cancel: run {0} did not answer within {1} s; ending it as before, and recording that as cancelled-forced" -f $one.row.runId, $graceSeconds)
        $null = & taskkill.exe /T /F /PID $one.row.pid 2>&1
        try {
            $forcedRow = @{}
            foreach ($key in $one.row.PSObject.Properties.Name) { $forcedRow[$key] = $one.row.$key }
            $forcedRow['state'] = 'cancelled-forced'
            $forcedRow['phase'] = 'cancelled-forced'
            # Not 10: the process was killed, so its exit code is the killer's and not the run's.
            # A word that claimed 10 here would be this script answering for the run.
            $forcedRow['exit'] = $null
            $forcedRow['finishedAt'] = (Get-Date).ToString('o')
            $forcedRow['updatedAt'] = (Get-Date).ToString('o')
            $forcedMutex = New-Object System.Threading.Mutex($false, 'Global\CamelRunRegistry')
            try {
                [void](Add-RunRegistryRow -Path $registryPath -Mutex $forcedMutex -Row $forcedRow)
            } finally {
                $forcedMutex.Dispose()
            }
        } catch {
            Write-Host ("[camel-remote] -Cancel: could not record cancelled-forced for run {0} ({1})" -f $one.row.runId, $_)
        }
        if (Test-Path -LiteralPath $one.request) { Remove-Item -LiteralPath $one.request -Force -ErrorAction SilentlyContinue }
        $ended++
    }
    if ($ended -eq 0) {
        Write-Host "[camel-remote] -Cancel: no camel-remote.ps1 process of this workstation is running for checkout $cancelCheckout"
    }

    # The host side: the guard's functions without its `orphan_begin` line, which is the whole of
    # the guard but the start of this run's own watchdog.
    $guardFunctions = [System.Collections.Generic.List[string]]::new()
    foreach ($one in ($orphanGuard -split "`n")) {
        if ($one.TrimEnd("`r") -eq 'orphan_begin "$PPID"') { break }
        $guardFunctions.Add($one)
    }
    $cancelScript = ($guardFunctions -join "`n") + @"

: "`${HOME:=`$(getent passwd "`$(id -un)" | cut -d: -f6)}"
R="`$HOME/$($cfg.hostWorkRoot)/$cancelCheckout"
tree_lock="/tmp/camel-tree-`$(printf '%s' "`$R" | cksum | cut -d' ' -f1).lock"
record=""
[ -r "`$tree_lock" ] && record=`$(head -n 1 "`$tree_lock" 2>/dev/null)
holder=`$(printf '%s' "`$record" | sed -n 's/.* pid=\([0-9][0-9]*\).*/\1/p')
run_id=`$(printf '%s' "`$record" | sed -n 's/.* run=\([^ ]*\).*/\1/p')
exec 6>>"`$tree_lock"
want_run="$CancelRun"
if [ -n "`$want_run" ] && [ "`$run_id" != "`$want_run" ]; then
    echo "[camel-remote] -Cancel: run `$want_run does not hold this checkout; whatever does is left alone"
    exit 0
fi
if flock -n 6; then
    # The lock is free and a record still names a run: that run is over -- its watchdog ended it
    # when the workstation side went away -- and the record is what the next run reads as "this
    # checkout is busy", so it is left holding the checkout for good. Clear it here, where the
    # checkout is provably free, and say which run's record it was.
    if [ -n "`$record" ]; then
        : > "`$tree_lock"
        echo "[camel-remote] -Cancel: no run holds the lock; the record it left was stale and is cleared: `$record"
    else
        echo "[camel-remote] -Cancel: this checkout has no run in progress; nothing to end"
    fi
    # The run the record named is over: its scratch goes with it, as on the path below, and so does
    # an out/<tag> link it may have put in the checkout. The note naming the link is in the scratch;
    # the run's own watchdog takes it when it got there, and a run that ended before the guard read
    # the note is cleaned here, before the scratch goes.
    sdir="/tmp/camel-remote-`$(basename -- "`$R")-`$run_id"
    orphan_out_link="`$sdir/out-link"
    orphan_drop_out_link
    [ -n "`$run_id" ] && rm -rf -- "`$sdir"
    exit 0
fi
echo "[camel-remote] -Cancel: the lock records: `$record"
if [ -z "`$holder" ] || ! kill -0 "`$holder" 2>/dev/null; then
    # The record's pid is gone and something still holds the lock. The holders are listed, and the
    # one that is ended must belong to the run the record names: the run's children inherit
    # `CAMEL_TEST_RUN_NAME=<run id>`, and a job queued on this same lock does not. Nothing is
    # ended by name, and when no holder carries the id nothing is ended at all -- the lock then
    # belongs to somebody else's run, and its record is not ours to clear.
    seen=""; holder=""
    for d in /proc/[0-9]*/fd; do
        p=`${d#/proc/}; p=`${p%/fd}
        [ "`$p" = "`$`$" ] && continue
        for l in "`$d"/*; do
            if [ "`$(readlink "`$l" 2>/dev/null)" = "`$tree_lock" ]; then
                seen="`$seen `$p"
                if [ -n "`$run_id" ] && tr '\0' '\n' < "/proc/`$p/environ" 2>/dev/null | grep -qx "CAMEL_TEST_RUN_NAME=`$run_id"; then
                    holder="`$p"
                fi
                break
            fi
        done
        [ -n "`$holder" ] && break
    done
    if [ -z "`$holder" ]; then
        echo "[camel-remote] -Cancel: the record's pid is gone and no holder belongs to run `$run_id (holders seen:`$seen); not ending anything"
        exit 0
    fi
fi
# The marker goes down before the run is stopped: a reading cut short must not be read back as a
# reading that finished, and the run's own closing steps will not run.
if [ -n "`$run_id" ] && [ -d "`$R/test/results" ]; then
    mkdir -p "`$R/test/results/log/`$run_id" 2>/dev/null &&
        printf 'CANCELLED\t%s\treason=cancelled on request\thost=%s\tpid=%s\trun=%s\n' \
            "`$(date -u +%Y-%m-%dT%H:%M:%SZ)" "`$(uname -n)" "`$holder" "`$run_id" \
            > "`$R/test/results/log/`$run_id/CANCELLED" 2>/dev/null
fi
echo "[camel-remote] -Cancel: ending pid `$holder and everything it started (the watchdog's own shutdown)"
# The ended run never reaches the two lines its normal exit has: the one that removes the out/<tag>
# link it put in its checkout, and the one that removes its scratch. The link's note is in the
# scratch, so the watchdog below and this script both name the note before the scratch that holds
# it goes.
sdir="/tmp/camel-remote-`$(basename -- "`$R")-`$run_id"
orphan_out_link="`$sdir/out-link"
# Zero as the reader: it is not this script's pid, so the watch does not wait for anybody to go away
# and ends the run on its first pass -- freeze, TERM what it started and the groups it leads, KILL.
# In a subshell: orphan_watch ends by exiting, which is right for the run it belongs to and
# wrong here -- this script has lines after it to print.
( orphan_watch 0 "`$holder" /dev/null )
if flock -n 6; then
    echo "[camel-remote] -Cancel: the checkout is free"
    # A run that ended before its guard read the note (or whose watchdog ended before it got there)
    # leaves the link to this script: the link goes, and the scratch holding the note goes with it.
    orphan_drop_out_link
    [ -n "`$run_id" ] && rm -rf -- "`$sdir"
else
    on_lock=""
    for d in /proc/[0-9]*/fd; do
        p=`${d#/proc/}; p=`${p%/fd}
        [ "`$p" = "`$`$" ] && continue
        for l in "`$d"/*; do
            if [ "`$(readlink "`$l" 2>/dev/null)" = "`$tree_lock" ]; then
                on_lock="`$on_lock `$p(`$(tr '\0' ' ' < "/proc/`$p/cmdline" 2>/dev/null | cut -c1-100))"
                break
            fi
        done
    done
    echo "[camel-remote] -Cancel: the checkout is still held by:`${on_lock:- nothing visible}"
fi
exit 0
"@
    # Every carriage return goes: the guard text is joined from lines that still end with one, and a
    # CR before a newline makes the remote shell read `fi` as `fi\r` -- the script then ends at its own
    # syntax error and the checkout stays held, which is the opposite of what -Cancel is for.
    $cancelScript = $cancelScript -replace "`r", ""
    $cancelWait = Start-CamelWait -What "the cancel on the host (ssh)" -Where "checkout $name on $sshHost"
    try {
        $cancelOutput = & $sshExe $script:CamelAliveOptions $sshHost $cancelScript 2>&1
    } finally {
        Stop-CamelWait $cancelWait
    }
    $cancelExit = $LASTEXITCODE
    foreach ($one in $cancelOutput) { Write-Host $one }
    exit $cancelExit
}


# --- published state --------------------------------------------------------
# Same read-modify-write rules as camel-build.ps1 / camel-test.ps1; the two files have a mutex
# each, and the two helpers already use these exact names.
$buildStatePath = Join-Path $cfg.stateDir 'build-state.json'
$testStatePath = Join-Path $cfg.stateDir 'test-state.json'
$buildStateMutex = New-Object System.Threading.Mutex($false, 'Global\CamelBuildState')
$testStateMutex = New-Object System.Threading.Mutex($false, 'Global\CamelTestState')

# --- run registry -----------------------------------------------------------
# The build/test state files hold ONE holder, so with several host runs going at once the panel
# showed whichever one wrote last and had no way to show the others, the slot wait, or the fact
# that two runs were compiling while the rest queued. This file is the missing list: one compact
# JSON line per run snapshot, keyed by runId, and the panel keeps the last line per run. Every write
# is best-effort: a locked or unwritable file must never fail a build or a plan. The reading below,
# before this run publishes its own row, is the one exception for a different reason: it ends an old
# run of the same lane first, which is the rule this block exists to keep.
#
# The registry is also where the slots are read: `slots` and `slotsInUse` in these rows are the run's
# own reading of the host's slots (see the `HOST_SLOTS` handlers below), and a row that has no
# `slots` field says the host never reported them -- it does not say no slot was held.
$runRegistryPath = Join-Path $cfg.stateDir 'run-registry.jsonl'
$runRegistryMutex = New-Object System.Threading.Mutex($false, 'Global\CamelRunRegistry')

# --- one run per lane -------------------------------------------------------
# A lane is one worktree and the branch checked out in it. Two host runs of the same lane are not two
# readings: the second waits behind the same checkout lock (or stops as noslot), while the panel shows
# two live rows and the lane looks twice as busy and twice as stuck. So before this run publishes its
# row, a live run of the same path and branch is ended through the one supported way to end a run --
# `-Cancel -CancelRun <id>` in a child of this script, with the host watchdog's own shutdown -- and the
# line says which run was ended. `-AllowParallel` is the explicit exception for a caller that really
# wants both at once; without it, an old run that cannot be ended stops this one before it starts.
#
# The same read closes rows whose process is already gone: a withdrawn run leaves its last snapshot
# saying `phase=starting` until a reader ages it out, and that is what makes an idle lane look stuck
# for twenty minutes. Closing it writes the finish it never wrote, with `phase=abandoned`, so the panel
# and the status page drop it at their next read -- they need no knowledge of pids.
$oneRunAtATime = -not ($DryRun -or $CleanupOnly -or $InstallHostBareGuard)
if ($oneRunAtATime) {
    $lanePath = if (Test-Path -LiteralPath $Path) { (Resolve-Path -LiteralPath $Path).Path } else { $Path }
    $laneRows = @(Get-RunRegistryLatestRows -Path $runRegistryPath)
    if ($laneRows.Count -gt 0) {
        $closedBeforeStart = @(Close-CamelDeadRegistryRows -RegistryPath $runRegistryPath -Mutex $runRegistryMutex -Rows $laneRows)
        foreach ($closedOne in $closedBeforeStart) {
            Write-Host ("[camel-remote] registry: run {0} (pid {1}, worktree {2}, phase {3}) has no live process; marked abandoned, so the panel and status page stop listing it as starting" -f $closedOne.runId, $closedOne.pid, $closedOne.worktree, $closedOne.phase)
        }
    }
    if (-not $AllowParallel) {
        $oldLaneRuns = @(Get-RunRegistryLaneRows -Rows $laneRows -Path $lanePath -Worktree $name -Branch $branch -CurrentPid $PID `
            -IsAlive { param($row) Test-CamelRunRowIsLiveLaneRun -Row $row })
        foreach ($oldRun in $oldLaneRuns) {
            Write-Host ("[camel-remote] same lane: run {0} (pid {1}, worktree {2}, branch {3}) is still running; ending it first with -CancelRun {0}" -f $oldRun.runId, $oldRun.pid, $oldRun.worktree, $oldRun.branch)
            $cancelExe = (Get-Process -Id $PID -ErrorAction SilentlyContinue).Path
            if ([string]::IsNullOrWhiteSpace($cancelExe)) { $cancelExe = Join-Path $PSHOME 'pwsh.exe' }
            $cancelStamp = [guid]::NewGuid().ToString('N')
            $cancelOut = Join-Path ([IO.Path]::GetTempPath()) ("camel-remote-cancel-$PID-$cancelStamp.out")
            $cancelErr = "$cancelOut.err"
            $cancelArgs = @('-NoProfile', '-File', "`"$PSCommandPath`"", '-Path', "`"$Path`"", '-Cancel', '-CancelRun', "$($oldRun.runId)", '-AllowStaleTool')
            if ($LocalConfig -ne '') { $cancelArgs += @('-LocalConfig', "`"$LocalConfig`"") }
            if ($StateDir -ne '') { $cancelArgs += @('-StateDir', "`"$StateDir`"") }
            try {
                $cancelProc = Start-HostProcess -Exe $cancelExe -Arguments $cancelArgs -OutFile $cancelOut -ErrFile $cancelErr
                if (-not $cancelProc.WaitForExit(120000)) {
                    Stop-HostProcess $cancelProc
                    Write-Host ("[camel-remote] same lane: -CancelRun {0} did not return in 120 s; stopping that cancel and not starting a second run" -f $oldRun.runId)
                    exit 2
                }
                $cancelCode = $cancelProc.ExitCode
                foreach ($cancelFile in @($cancelOut, $cancelErr)) {
                    if (Test-Path -LiteralPath $cancelFile) {
                        foreach ($cancelLine in @(Get-Content -LiteralPath $cancelFile)) {
                            if ($cancelLine -ne '') { Write-Host $cancelLine }
                        }
                    }
                }
                if ($cancelCode -ne 0) {
                    Write-Host ("[camel-remote] same lane: -CancelRun {0} exited {1}; not starting a second run" -f $oldRun.runId, $cancelCode)
                    exit 2
                }
            } catch {
                Write-Host ("[camel-remote] same lane: could not run -CancelRun {0} ({1}); not starting a second run" -f $oldRun.runId, $_)
                exit 2
            } finally {
                foreach ($cancelFile in @($cancelOut, $cancelErr)) {
                    try { if (Test-Path -LiteralPath $cancelFile) { Remove-Item -LiteralPath $cancelFile -Force } } catch { }
                }
            }
        }
        if ($oldLaneRuns.Count -gt 0) {
            # The old run may have answered and written its finish, or it may have died without one.
            $afterCancelRows = @(Get-RunRegistryLatestRows -Path $runRegistryPath)
            $closedAfterCancel = @(Close-CamelDeadRegistryRows -RegistryPath $runRegistryPath -Mutex $runRegistryMutex -Rows $afterCancelRows)
            foreach ($closedOne in $closedAfterCancel) {
                Write-Host ("[camel-remote] registry: run {0} (pid {1}) has no live process; marked abandoned, so the panel and status page stop listing it as starting" -f $closedOne.runId, $closedOne.pid)
            }
            $stillLive = @(Get-RunRegistryLaneRows -Rows $afterCancelRows -Path $lanePath -Worktree $name -Branch $branch -CurrentPid $PID `
                -IsAlive { param($row) Test-CamelRunRowIsLiveLaneRun -Row $row })
            if ($stillLive.Count -gt 0) {
                Write-Host ("[camel-remote] same lane: {0} is still live after -CancelRun; not starting a second run (give -AllowParallel to start one anyway)" -f (($stillLive | ForEach-Object { "$($_.runId)" }) -join ', '))
                exit 2
            }
            Write-Host '[camel-remote] same lane: the old run is ended; this run continues'
        }
    } else {
        $parallelOldRuns = @(Get-RunRegistryLaneRows -Rows $laneRows -Path $lanePath -Worktree $name -Branch $branch -CurrentPid $PID `
            -IsAlive { param($row) Test-CamelRunRowIsLiveLaneRun -Row $row })
        foreach ($parallelOld in $parallelOldRuns) {
            Write-Host ("[camel-remote] -AllowParallel: run {0} (pid {1}) is live on this worktree and branch; leaving it running and starting this second run" -f $parallelOld.runId, $parallelOld.pid)
        }
    }
}

# ANSI colours: scripts/common.js always emits them, and over ssh (no console) they arrive verbatim.
# camel-build.ps1 matches plain console text, so strip the escapes before applying its patterns.
$ansiPattern = [char]27 + '\[[0-9;]*[A-Za-z]'

function Get-IntegrationSha {
    # The commit a `git ls-remote` answer names for refs/heads/integration, or '' when it names none.
    param([string[]]$Lines)
    foreach ($line in $Lines) {
        if ("$line" -match '^([0-9a-f]{40})\s+refs/heads/integration$') { return $Matches[1] }
    }
    return ''
}

# The scratch ref the mirror step carries an object in under. The staging's `integration` and
# `develop` are guarded against pushes (`internal/tools/host-bare-guard/pre-receive.sh`): a push to
# one of those names is refused, because a mirror ahead of the repository is a tree nobody has. So
# the object travels under this name -- which the guard lets through -- and the branch is moved
# inside the bare with `update-ref`, which no receive hook sees. `scripts/merge-batch.mjs` moves its
# half of the mirror the same way. The process id keeps two runs that move the mirror at once from
# sharing the name: one would delete the ref the other is about to read.
$script:CamelStagingMirrorRef = "refs/camel-mirror/integration-remote-$PID"

function Sync-StagingIntegration {
    # The host's bare repository is the mirror of `integration`, and the push step keeps it so.
    #
    # `integration`'s truth is the repository's (`origin`). The bare at `<host>:<bare>` is a mirror of
    # it, and every host checkout reads the tip through that mirror: its own `git fetch origin` fills
    # `origin/integration`, `camel-run.sh install` refuses a checkout whose HEAD is not that tip, and a
    # reading that names the tip cannot read the object at all when the mirror never carried it.
    # A mirror left behind is therefore not "a little old": it is a bench that measures a tree the
    # repository does not have, and nothing in the run is red for it. The symptoms look unrelated and
    # are this one fact: an install the gate refuses until `CAMEL_RUN_INSTALL_ANY_REF=1` is set, a merge
    # reading that ends `cannot read <sha>; the selection is unknown so nothing is selected`, and a host
    # that measures an older base.
    #
    # The rule is one rule with two ends. The end that *moves* integration moves the mirror in the same
    # step (`scripts/merge-batch.mjs`, right after its push). The end that *reads* compares the two
    # before it reads -- this function, on the push step every run takes: equal is the normal case and
    # says nothing; behind is brought forward; and what cannot be brought forward is refused with both
    # sides printed, never a silent read of the old tip. A staging that carries commits the repository
    # does not is not "behind" but is not a mirror either, and the refusal prints git's own words for
    # why the push would not fast-forward.
    param([string]$Path, [string]$SshHost, [string]$Bare, [string]$Name)

    $truth = @(git -C $Path ls-remote origin refs/heads/integration 2>&1)
    $truthExit = $LASTEXITCODE
    if ($truthExit -ne 0) {
        # The repository could not be asked. That is not the staging's fault and not a reason to refuse
        # a run that measures the tree it was given: it is said, and the run does not claim the mirror.
        Write-Host "[camel-remote] the staging's integration was not compared with the repository's: git ls-remote origin failed in $Path (git exit $truthExit)."
        foreach ($line in $truth) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] this run still measures the tree it was given; it does not claim the staging is the repository tip.'
        return
    }
    $truthSha = Get-IntegrationSha $truth
    if (-not $truthSha) {
        Write-Host '[camel-remote] the staging was not compared: origin names no refs/heads/integration, so there is no repository tip to compare the mirror with.'
        return
    }
    $staging = @(git -C $Path ls-remote "${SshHost}:$Bare" refs/heads/integration 2>&1)
    $stagingExit = $LASTEXITCODE
    if ($stagingExit -ne 0 -and (Wait-CamelHost -SshExe $sshExe -SshHost $SshHost -Step 'the staging sync')) {
        $staging = @(git -C $Path ls-remote "${SshHost}:$Bare" refs/heads/integration 2>&1)
        $stagingExit = $LASTEXITCODE
    }
    if ($stagingExit -ne 0) {
        Write-Host "[camel-remote] the staging's integration could not be read: git ls-remote $SshHost`:$Bare failed (git exit $stagingExit)."
        foreach ($line in $staging) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] refusing to run: the mirror cannot be shown to be the repository tip, and a reading through it would name a tree nobody has checked.'
        Write-Host ("[camel-remote] {0} exit 2 (the staging could not be read)" -f $Name)
        exit 2
    }
    $stagingSha = Get-IntegrationSha $staging
    if ($stagingSha -eq $truthSha) { return }
    $stagingShown = if ($stagingSha) { $stagingSha } else { 'nothing (the ref does not exist)' }
    Write-Host ("[camel-remote] the staging's integration is not the repository's: origin has {0}, the staging has {1}; bringing the mirror forward before anything is measured." -f $truthSha, $stagingShown)
    # The object has to be here to be pushed: the tree under test may never have fetched it.
    $fetched = @(git -C $Path fetch --quiet origin integration 2>&1)
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[camel-remote] the staging's integration could not be brought forward: git fetch origin integration failed in $Path (git exit $LASTEXITCODE)."
        foreach ($line in $fetched) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host ("[camel-remote] {0} exit 2 (the staging is not the integration tip)" -f $Name)
        exit 2
    }
    # `refs/heads/integration` on the staging is one ref shared by every merge seat on this workstation,
    # and two seats updating it at once leave the later one with `! [remote rejected] ... (failed to
    # update ref)`. The update is therefore made under a gate of one permit (the push gate's three
    # permits do not order two updates of the same ref), and a refusal is answered once: the tip is
    # read again from the repository and the staging, and the update is made again. A second refusal
    # is reported with git's own words.
    $refGate = Enter-CamelPushGate -Permits 1 -Prefix $script:CamelStagingRefGatePrefix
    try {
        $moved = @()
        $moveExit = 0
        $afterSha = ''
        for ($moveTry = 1; $moveTry -le 2; $moveTry++) {
            if ($moveTry -eq 2) {
                if (-not (Wait-CamelHost -SshExe $sshExe -SshHost $SshHost -Step 'the staging sync')) { break }
                Write-Host "[camel-remote] the update of refs/heads/integration in the staging did not finish; reading both tips again and trying once more."
                $again = @(git -C $Path ls-remote origin refs/heads/integration 2>&1)
                if ($LASTEXITCODE -eq 0 -and (Get-IntegrationSha $again)) { $truthSha = Get-IntegrationSha $again }
                $fetchedAgain = @(git -C $Path fetch --quiet origin integration 2>&1)
                if ($LASTEXITCODE -ne 0) { $moved += $fetchedAgain; $moveExit = 1; break }
            }
            $now = @(git -C $Path ls-remote "${SshHost}:$Bare" refs/heads/integration 2>&1)
            if ($LASTEXITCODE -eq 0) {
                $stagingNow = Get-IntegrationSha $now
                if ($stagingNow -eq $truthSha) { $moved = @(); $moveExit = 0; $afterSha = $truthSha; break }
            }
            # The object travels under the scratch ref and the branch moves inside the bare: pushing
            # `refs/heads/integration` itself is what the staging's guard refuses, and it is right to
            # refuse it -- see the constant above. `update-ref` is not a receive, so the guard is not
            # in the way of the one step that is allowed to move this name.
            $moved = @(git -C $Path push --quiet "${SshHost}:$Bare" "+${truthSha}:$($script:CamelStagingMirrorRef)" 2>&1)
            $moveExit = $LASTEXITCODE
            if ($moveExit -eq 0) {
                $moved = @(& $sshExe $script:CamelAliveOptions $SshHost "git -C '$Bare' update-ref refs/heads/integration $truthSha && git -C '$Bare' update-ref -d '$($script:CamelStagingMirrorRef)'" 2>&1)
                $moveExit = $LASTEXITCODE
            }
            if ($moveExit -eq 0) { break }
            # 255 is ssh's own exit: the connection ended, and the host may have moved the branch
            # before it did. The second try reads the tip first and is done when it is there.
            if ($moveExit -ne 255 -and -not ("$($moved -join "`n")" -match 'failed to update ref|non-fast-forward|(fetch first)|rejected|Could not read from remote repository')) { break }
        }
        if ($moveExit -eq 0 -and -not $afterSha) {
            $after = @(git -C $Path ls-remote "${SshHost}:$Bare" refs/heads/integration 2>&1)
            if ($LASTEXITCODE -eq 0) { $afterSha = Get-IntegrationSha $after }
        }
    } finally {
        Exit-CamelPushGate $refGate
    }
    if ($moveExit -ne 0 -or $afterSha -ne $truthSha) {
        Write-Host '[camel-remote] the staging is not the repository tip and could not be made so:'
        Write-Host ("[camel-remote]   the repository's integration  {0}" -f $truthSha)
        Write-Host ("[camel-remote]   the staging's integration     {0}" -f $stagingShown)
        foreach ($line in $moved) { if ("$line".Trim()) { Write-Host "[camel-remote]   $("$line".Trim())" } }
        Write-Host '[camel-remote] refusing to run: a reading taken through a mirror that is not the tip names a tree the repository does not have, and nothing would say so. Nothing was measured.'
        Write-Host ("[camel-remote] {0} exit 2 (the staging is not the integration tip)" -f $Name)
        exit 2
    }
    Write-Host ("[camel-remote] the staging now has {0} at refs/heads/integration (it had {1})." -f $truthSha, $stagingShown)
}

# The hook a push from this tree would run. `core.hooksPath` is `.husky/_`, and a relative value is
# resolved against the worktree that pushes, so the directory is the tree's own: a tree made by
# `git worktree add` has none of it, and git reads a hooks directory that is not there as "there are
# no hooks" -- the push succeeds, and the develop lock, the arrival rules, the merge record and the
# trace check are all skipped with nothing said. This is the cheap half of the answer -- the files are
# there and the hook is not an empty one -- asked before anything is transferred; the deep half runs
# the hook, and `internal/tools/push-hooks-guard.ps1` is what making a worktree uses for it.
function Get-PushHooksProblem([string]$Tree) {
    $configured = "$(& git -C $Tree config --get core.hooksPath 2>$null)".Trim()
    # A repository may configure no hooks path on purpose: git then runs the hooks directory of the
    # repository itself, which a bare repository or a fixture may leave empty by design. Nothing is
    # promised there, so nothing is refused.
    if (-not $configured) { return '' }
    $dir = "$(& git -C $Tree rev-parse --path-format=absolute --git-path hooks 2>$null)".Trim()
    if (-not $dir) {
        return "the tree at $Tree`: 'core.hooksPath' is '$configured', but git cannot say which directory that is, so whether this push would be checked cannot be answered."
    }
    $count = 0
    if (Test-Path -LiteralPath $dir) {
        $count = @(Get-ChildItem -LiteralPath $dir -Force -File -Recurse -ErrorAction SilentlyContinue).Count
    }
    $hook = Join-Path $dir 'pre-push'
    $present = (Test-Path -LiteralPath $hook -PathType Leaf) -and ((Get-Item -LiteralPath $hook).Length -gt 0)
    if ($count -gt 0 -and $present) { return '' }
    return (@(
            'the tree this run pushes from has no push hook:'
            "  the tree             $Tree"
            "  the hooks directory  $dir"
            "  the hook git runs    $hook"
            "  files in it          $count"
            "  'core.hooksPath' is '$configured', which is relative, so it resolves against the tree that pushes, and this one has none."
            '  Git reads a hooks directory that is not there as "there are no hooks": the push would run and every rule in it would be skipped, with nothing said.'
            "  What installs it: cd '$Tree' ; npx husky     (internal/tools/new-worktree.ps1 does this when it makes a tree, and -VerifyOnly -Path <tree> asks again)"
        ) -join "`n")
}

function Read-State([string]$statePath) {
    if (-not (Test-Path $statePath)) {
        return [pscustomobject]@{ updatedAt = $null; holder = $null; waiters = @(); recent = @() }
    }
    try {
        $state = Get-Content -Raw -Path $statePath | ConvertFrom-Json
    } catch {
        $state = $null
    }
    # A truncated or zero-filled file (a write interrupted by a crash) must not become an
    # object without the fields the callers set; rebuild it instead.
    $fresh = [pscustomobject]@{ updatedAt = $null; holder = $null; waiters = @(); recent = @() }
    if ($null -eq $state -or -not ($state.PSObject.Properties['waiters']) -or
        -not ($state.PSObject.Properties['recent']) -or -not ($state.PSObject.Properties['holder'])) {
        return $fresh
    }
    return $state
}

# Every state change is a read-modify-write under the file's mutex, so a local build and a host run
# cannot lose an update. The abandoned-mutex exception means the wait succeeded -- the previous
# holder died owning the mutex (a crash) and this process now owns it -- so it must not be treated
# as an error that skips the ReleaseMutex below.
function Edit-State([string]$statePath, [System.Threading.Mutex]$stateMutex, [scriptblock]$change) {
    try {
        $null = $stateMutex.WaitOne([TimeSpan]::FromSeconds(30))
    } catch [System.Threading.AbandonedMutexException] {
    }
    try {
        $state = Read-State $statePath
        $change.Invoke($state)
        $state.updatedAt = (Get-Date).ToString('o')
        $json = $state | ConvertTo-Json -Depth 6
        $tmp = "$statePath.$PID.tmp"
        Set-Content -Path $tmp -Value $json -Encoding utf8
        # The panel polls these files, and a reader that has the destination open makes Windows
        # refuse the replace ("cannot create a file when that file already exists"). With
        # $ErrorActionPreference = 'Stop' that non-terminating Move-Item error becomes an exception,
        # which must not kill a build or a plan: the published state is advisory, and the next
        # progress line tries again. Retry briefly, then drop this update.
        $published = $false
        for ($attempt = 0; $attempt -lt 25; $attempt++) {
            try {
                Move-Item -Force -Path $tmp -Destination $statePath
                $published = $true
                break
            } catch {
                Start-Sleep -Milliseconds 40
            }
        }
        if (-not $published) {
            Remove-Item -Path $tmp -Force -ErrorAction SilentlyContinue
            Write-Host "[camel-remote] reader kept $statePath busy; skipped one state update"
        }
    } finally {
        $stateMutex.ReleaseMutex()
    }
}

function Set-Holder([string]$statePath, [System.Threading.Mutex]$stateMutex, $holder) {
    Edit-State $statePath $stateMutex {
        param($state)
        $state.holder = $holder
    }
}

# Clear this process's holder (only if it is still ours) and optionally prepend a recent entry, in
# one read-modify-write so a reader never sees the holder gone with the history not yet written.
# The pid+remote guard matters because the state files hold one holder for the whole machine and
# host: another worktree's run (or a local build) may have replaced ours while we were running, and
# its holder is not ours to wipe.
function Complete-Run([string]$statePath, [System.Threading.Mutex]$stateMutex, $recentEntry) {
    Edit-State $statePath $stateMutex {
        param($state)
        if ($null -ne $state.holder -and $state.holder.pid -eq $PID -and
            $state.holder.remote -eq $remoteName) {
            $state.holder = $null
        }
        if ($null -ne $recentEntry) {
            $recent = @($state.recent | Where-Object { $_ } | Select-Object -First 29)
            $state.recent = @($recentEntry) + $recent
        }
    }
}

# Progress lines update the holder without touching anything else. They only fire for our own
# holder, so a local build that took the slot meanwhile keeps its own numbers.
function Set-BuildPhase([string]$phase, [string]$line) {
    Edit-State $buildStatePath $buildStateMutex {
        param($state)
        if ($null -ne $state.holder -and $state.holder.pid -eq $PID -and
            $state.holder.remote -eq $remoteName) {
            $state.holder.phase = $phase
            $state.holder.lastLine = $line
            # A host run waits for its slot after the transfer, so the run's own start is not the
            # queue start and definitely not the build start. Keep the holder's clocks honest for
            # readers that only have this file: queuedAt = first slot-wait line, startedAt = first
            # build output.
            if ($null -ne $script:queueStartedAt) {
                $state.holder.queuedAt = $script:queueStartedAt.ToString('o')
            }
            if ($null -ne $script:buildStartedAt) {
                $state.holder.startedAt = $script:buildStartedAt.ToString('o')
            }
        }
    }
}

# Append one snapshot for this run through the shared writer (`run-registry.ps1`), then remember when
# it was written and which phase it was written in: `stageSeconds` in the next row is measured from
# the moment the stage actually changed, not from the run's start. A row whose only new number is
# `updatedAt` says nothing that a reader can use -- "this stage has been going for N seconds" is the
# reading that tells a slow run apart from a dead one.
function Publish-Run {
    try {
        if ($null -eq $run) { return }
        $now = Get-Date
        if ($run.phase -ne $script:publishedPhase) {
            $script:publishedPhase = $run.phase
            $script:stageStartedAt = $now
        }
        if ($null -ne $script:stageStartedAt) {
            $run.stageSeconds = [int](($now - $script:stageStartedAt).TotalSeconds)
        }
        $run.updatedAt = $now.ToString('o')
        # A field that was never read is *absent*, not null: the reader of this file is told
        # "nobody reported" by the key not being there, and by nothing else. The slot fields are
        # the ones this happens to; every other field is written from the run's first row.
        $row = @{}
        foreach ($key in $run.Keys) { $row[$key] = $run[$key] }
        if ($null -eq $run.slots) { $row.Remove('slots') }
        if ($null -eq $run.slotsInUse) { $row.Remove('slotsInUse') }
        if ($row.ContainsKey('slotsInUse')) { $script:publishedSlotsInUse = $row['slotsInUse'] }
        [void](Add-RunRegistryRow -Path $runRegistryPath -Mutex $runRegistryMutex -Row $row)
        # Script scope: a plain assignment here would create a local and leave the throttle outside
        # reading the old value, which would publish on every line.
        $publishClock.at = $now
    } catch {
        # Advisory state only: never let the monitor break the work it monitors.
    }
}

# Same two patterns camel-build.ps1 applies: "N/M" is the compiler progress, and the build script's
# [STEP] / [DONE] / [FAIL] lines are the coarser phase.
function Update-BuildProgress([string]$line) {
    $clean = ($line -replace $ansiPattern, '').Trim()
    if ($clean -match '^\[(\d+)/(\d+)\]') {
        $done = [int]$Matches[1]
        $total = [int]$Matches[2]
        Edit-State $buildStatePath $buildStateMutex {
            param($state)
            if ($null -ne $state.holder -and $state.holder.pid -eq $PID -and
                $state.holder.remote -eq $remoteName) {
                $state.holder.done = $done
                $state.holder.total = $total
                $state.holder.phase = 'compiling'
                $state.holder.lastLine = $clean
            }
        }
    } elseif ($clean -match '^\[(STEP|DONE|FAIL)\]') {
        $phase = $Matches[1].ToLower()
        Edit-State $buildStatePath $buildStateMutex {
            param($state)
            if ($null -ne $state.holder -and $state.holder.pid -eq $PID -and
                $state.holder.remote -eq $remoteName) {
                $state.holder.phase = $phase
                $state.holder.lastLine = $clean
            }
        }
    }
}

# camel-test.ps1 keeps the per-test status lines and drops the rest; the plan runner's output comes
# over the same ssh stream, so the same filter applies here.
function Update-TestProgress([string]$line) {
    $clean = ($line -replace $ansiPattern, '').Trim()
    if (-not $clean) { return }
    if ($clean -match '^(FAIL|pass |fail )|^\[|^PASS|^ok ') {
        Edit-State $testStatePath $testStateMutex {
            param($state)
            if ($null -ne $state.holder -and $state.holder.pid -eq $PID -and
                $state.holder.remote -eq $remoteName) {
                $state.holder.phase = 'running'
                $state.holder.lastLine = $clean
            }
        }
    }
}

# --- what has to travel -----------------------------------------------------
$startedAt = Get-Date
# The transfer's own clock (see -TracePhases). Two lists: the marks this script takes, and the marks
# the host script prints (`PHASE_MARK <name> <ms>`, milliseconds since that script started). Nothing
# is recorded when the switch is off, so a default run reads and behaves exactly as before.
$script:phaseMarks = New-Object System.Collections.Generic.List[object]
$script:remoteMarks = New-Object System.Collections.Generic.List[object]
$script:firstRemoteMarkAt = $null
function Add-PhaseMark {
    param([string]$Name)
    if (-not $TracePhases) { return }
    $script:phaseMarks.Add([pscustomobject]@{ name = $Name; at = (Get-Date) })
}
Add-PhaseMark 'start'
# The run's own start is neither the queue start nor the build start. queuedAt below stays the
# submission time only until the host prints its first wait line; buildStartedAt is the first build
# output line the host prints; buildFinishedAt is its BUILD_EXIT line. The panel draws the grey wait
# segment from the first to the second and the build segment from the second to the third.
$queuedAt = $startedAt
$queueStartedAt = $null
$slotWaitedSoFar = 0
$buildStartedAt = $null
$buildFinishedAt = $null
$planStartedAt = $null
$buildExit = $null
$code = 2
# The third state: the reading arrived and the exit code did not (`-FinishTimeoutSeconds`). It is set
# once, where the stream is closed, and every reader below -- the summary, the registry entry, the
# merge record, the exit code -- asks this instead of inferring it from a zero.
$exitUnknown = $false
# Whether the tree probe caught a tracked file written by this run (`__CAMEL_REMOTE_TREE_FAILED__`).
# It decides the registry entry for a build-only run, whose own exit is the build's 0: without this,
# a run that failed on the probe would be recorded as a green build.
$treeFailed = $false
# Phase marks for the summary line: transfer ends at the sync marker, the plan starts at its own.
$syncedAt = $null
# How long the host waited for this checkout's lock (`HOST_CHECKOUT_WAIT_MS`). It falls inside the
# span from the start to the sync marker, so the summary reports it as `wait` and leaves it out of
# `transfer`: a run that queued half an hour behind another on the same checkout did not transfer
# for half an hour.
$checkoutWaitSeconds = 0.0
# The gpu observation's skipped cases (`check=<name>-skipped [...]`): a recorded red that was skipped
# is not shown to pass, so it is never offered for trimming.
$gpuSkipped = @()
# The checker stage's own clock and results. The start is the stage's marker; the results are read
# back from the per-checker footers, so the summary at the end names what actually ran instead of
# what was asked for.
$checksStartedAt = $null
$checkResults = @()
# The checker's own output, kept while it runs: its header names it, its footer gives its exit code, and
# the lines in between are what its entry in the reading carries. A console line that counts checkers is
# a view of those entries, not a second count.
$checkCapturing = $null
$checkCaptured = New-Object System.Collections.Generic.List[string]
# What each checker's block read back, by name: the tail line the block prints after the command
# (`exit`, `lines`, `trunc` and the base64 tail). It is read in preference to the console capture,
# because a reading that exists on the console and not in the summary is a reading half the readers
# cannot see: the tail line is written by the same block that ran the checker, and it is on one line
# of its own.
$checkTails = @{}
# The verdict the check rows give the run, computed where the rows are printed and applied again at
# the end: a run that was green until a deciding check came back red exits with the checks' code.
$checkVerdict = $null
# How many lines the checker printed, so an entry that keeps only the tail says so instead of looking
# like the whole output. 40 is enough for a checker whose findings are a list (a citation walk prints
# one line per citation) and small enough that a summary does not carry a checker's transcript.
$checkCaptureTotal = 0
# The gpu observation's own reading, kept apart from the check results: it is not one of the checks
# and it does not pass through `$checkers`, but its `red=[...]` is what the ratchet below compares
# with the recorded red set. Null means the observation did not run (a build-only run) or never
# printed a reading.
$gpuReading = $null
# The sentence the host's CUDA probe printed when it found no device. Set only in that case, and it
# is what the run's reading says instead of a sweep: "not applicable" with the reason the probe gave.
$gpuNotApplicable = ''
# The window the sweep ran in, as `loadClassOf` judged it on the host: the JSON line the gpu block
# printed before sweeping. Kept as text and read once, after the run -- a second reading here of the
# same figures would be a second verdict, and two verdicts on one window is how a gate starts
# disagreeing with itself.
$gpuComparabilityText = ''
# Why each red is red, by case name: the `-evidence` line that follows the reading. Empty when the
# host printed none (an older host script), which reads as "no reason recorded for any case".
$gpuEvidence = @{}
# The cases the machine refused -- no memory on the card, the device not there, the driver saying the
# resource is busy, a `#gpu` scope this machine cannot run -- as `<name>|<the driver's own words>`.
# They did not run: neither red nor green, and taken out of the red set on the host, so the ratchet
# never sees them.
$gpuRefused = @()
# The cases whose failure was their own timing margin while the card was somebody else's: the runner's
# `below the 4x margin` sentence is a reading of how this host scheduled the case, and in a window the
# comparability line calls not comparable that figure is unreadable. Neither red nor green; taken out
# of the red set on the host, and named here so the reading says which cases it was.
$gpuIncomparable = @()
# The AST snapshot's own exit (`-UpdateAstHashes`) and the file it sent back. The record is written to
# this tree only after the host says it made one, so a failed stage leaves the tree as it was.
$astExit = $null
$astCapture = $null
$astPayloadText = $null
# The file `-FetchFile` asks for: same shape as the AST record above.
$fetchCapture = $null
$fetchPayloadText = $null
# The plan's `summary.json` with `-FromThisRun`: the host fixes a copy of it right after the plan, before
# the checkers and the gpu observation (see the run script), and names that file and its size on the
# stream. The file is taken by scp when the run ends, and only a copy whose size is the named one is
# written to the workstation.
$summaryHostFile = $null
$summaryHostBytes = $null
$summarySentBack = $false
$summaryTarget = $null
# Set when the host says the run did not write the file (or the host has none): nothing is fetched.
$fetchRefused = $false
# What the `-RunCamel` invocation sent back, between its own markers (`camel-remote-run.ps1`): the exit
# code, whether the clock ended it, each stream's base64 text, and what the host said when it never ran it.
$runMarkers = Get-CamelRunMarkers
$runExit = $null
$runTimedOut = $false
$runNotRun = $null
$runCapture = $null
$runCaptureName = ''
$runPayload = @{ stdout = ''; stderr = '' }
$runTruncated = @{}
# The generated files `-Generate` sends back (`__CAMEL_REMOTE_GENERATED_FILE__`), and the ones the
# sync found on the host before replacing it (`__CAMEL_REMOTE_KEPT_GENERATED__`): one base64 payload
# per file between two markers. Both are written into the tree after the run; the names a failing
# check reported are kept apart so the reason can be printed once.
# What each generated file's copy is recorded under, and the ones whose bytes moved between the
# reading that vouched for them and the sending.
$generatedDigests = @{}
# The commit the host's tree sat on for the files it made (`host`) and for the ones it kept (`kept`).
$generatedTrees = @{}
$generatedChanged = New-Object System.Collections.Generic.List[object]
$generatedCapture = $null
$generatedPath = ''
$generatedFiles = @()
$generatedKept = @()
$generatedFailed = @()
# The goldens a `-UpdateGolden` run rewrote (`-UpdateGolden` only): one payload per file, the count
# the host announced after the last one, and whether the host could read its own list at all. They
# are written together or not at all -- a set that arrived in part is the tree-keeps-old-goldens
# state the stage exists to end.
$goldenBlock = New-CamelGoldenBlock
# The row channel (`-ListKnown`): whether the block is open, whether it reached its end marker, and
# how many rows arrived inside it. Read here rather than by a later consumer, because a truncated
# stream leaves an open block and nothing else would say so.
$rowsChannel = $false
$rowsOpen = $false
$rowsEnded = $false
$rowsSeen = 0
$publishClock = @{ at = [datetime]::MinValue }
# The stage clock behind `stageSeconds`: reset by Publish-Run whenever the phase changes, so a
# heartbeat row carries "this stage has been running for N seconds" rather than repeating the same
# numbers with a newer `updatedAt` -- a row whose only new value is the timestamp says the writer is
# alive, not that the run is doing anything.
$stageStartedAt = $startedAt
$publishedPhase = $null
# The last `slotsInUse` value actually written, so a heartbeat can say whether that reading moved.
$publishedSlotsInUse = $null

# One line per run for the panel's run registry. The fields that say *how* this run was scheduled
# are reported by the host itself and not guessed here: `overlapping` is the record's field name;
# it holds the other runs the host listed in the period when this one started and when it stopped,
# as `runId:phase` or `none`. They are listed, not claimed to have overlapped: a listed run may
# have ended before this one began, and a run whose process is gone is not listed.
# `loadAtStart`/`loadAtEnd` are the host's 1-minute load at the same two moments. Without them a
# duration is a number taken in unknown company: two runs red
# side by side and two runs red one after the other are different readings, and only these four
# fields tell them apart. `state` is `read` when the run was measured and 'noslot' when the host
# refused to start it because the run's own checkout was held.
$run = @{
    runId           = "$PID-$($startedAt.ToString('yyyyMMddHHmmss'))"
    pid             = $PID
    worktree        = $name
    path            = $Path
    # The branch the tree has checked out: a tree is lent from lane to lane, so its name says where
    # a run happens and this says whose work it is.
    branch          = $branch
    commit          = $commit
    detached        = $detached
    remote          = $remoteName
    startedAt       = $startedAt.ToString('o')
    updatedAt       = $startedAt.ToString('o')
    phase           = 'starting'
    state           = $null
    noslotWaitedFor = $null
    # Who held this run's checkout when it stopped at that lock, in the holder's own words (pid, when
    # it took the lock, its run id, its command line). Null when no lock was contended.
    lockHolder      = $null
    # The processes actually on that lock file, by pid and command: the record names the run that took
    # the lock, and when that run is gone these are what keep it held. Naming them is the difference
    # between a message and an action.
    lockHolders     = $null
    # Where this run's output stays on the host when the workstation side is killed: the guard's copy
    # under `~/<workroot>/.remote-runs/`. Null when the host did not say.
    hostCopy        = $null
    overlapping     = @{ atStart = $null; atEnd = $null }
    loadAtStart     = if ($null -ne $loadStart) { "$([math]::Round($loadStart[0], 2))" } else { $null }
    loadAtEnd       = $null
    # The host's own name for itself (`HOST_NAME=`); null until the host says it.
    hostName        = $null
    queuedAt        = $null
    # Which gate `queuedAt` measured. There is one gate now -- the slot of the run's kind -- so every
    # row written from here on says `slot`; the field stays because a row *without* it is a
    # transition-period row and may only be read as `slot`, and that reading rule is written down in
    # `README.md`. A default that happens to be right for the old rows is not a field that answers the
    # question.
    queuedAtKind    = $null
    queueSeconds    = $null
    buildStartedAt  = $null
    buildFinishedAt = $null
    planStartedAt   = $null
    finishedAt      = $null
    exit            = $null
    buildExit       = $null
    done            = 0
    total           = 0
    # `jobs` is the width the host opened the plan run at (`HOST_JOBS`: the caller's request,
    # narrowed to the plan width limit -- sixteen for a promotion, eight otherwise -- and halved for
    # a gpu target); `jobsRequested` is what the caller wrote on the command line. They are two
    # fields because they are two facts. Neither says how many cases ran at once -- the plan runs at
    # that width from its first case to its last, and nothing narrows it mid-run. `buildJobs` is the
    # width the build slot ran at (`HOST_BUILD_JOBS`).
    jobs            = $null
    jobsRequested   = $Jobs
    buildJobs       = $null
    tier            = $Tier
    # merge | promote | lane: which reading this is, so the monitor can hold its test phase to the
    # limit of its kind. `planStartedAt` below is when the test phase began.
    kind            = $readingKind
    # The dispatch id that approved a full-tier or stress run, and what the runner said about its cap:
    # `capped` when the runner's 30-minute *layer* test-time cap (`test/tools/run-tests.mjs:913`
    # `TEST_CAP_MINUTES`) ended the run -- the clock starts at the layer's first case, so the build,
    # the merge and every stage after the layer (`gpu-plans`, `check-doc-links`) are not counted --
    # and `cappedUnrun` the cases it did not run. A capped reading is not usable as a criterion: the
    # cases it never ran measured nothing, so it is neither red nor a pass.
    approvedBy      = $null
    capped          = $false
    cappedUnrun     = 0
    plan            = @($Plan)
    target          = if ($Plan.Count -gt 0) { $Plan[0] } else { '' }
    lastLine        = "[camel-remote] pushing $branch to $sshHost"
    # The slots this run holds, as the host names them (`HOST_SLOTS_HELD=<build>/<test>`, `none`
    # for a kind it does not hold), and how many runs of its kind held a slot at the last report
    # (`HOST_SLOTS held=N`). Until the host says either, the key is *absent* from the row, not null
    # and never zero: "no row said anything" and "nothing else was running" must not look alike on a
    # panel, because zero reads as permission to start another run.
    slots           = $null
    slotsInUse      = $null
    # Set when the build ran and made no step: the tree is already the latest and the install below it
    # is this tree's own, so a run that ends without its plan is not a build that failed to happen.
    buildUptodate   = $false
    # The resource the host could not take, recorded as a fact by the parse that saw `HOST_NOSLOT=`
    # and read by the classifier at the end: a run that never started is not a run that failed, and
    # which word its summary carries is decided in that one place.
    checkoutHeld    = $null
    # The install a `-NoBuild` run read when its own out/<tag> held none of these sources: found by
    # fingerprint in another checkout, and the one path the reading belongs to.
    install         = $null
    # Seconds the current stage has been running; the number a heartbeat row can change every time.
    stageSeconds    = $null
}
if (-not $CleanupOnly) { Publish-Run }

# -AllowStale has to be loud even when the guard then finds nothing: the caller asked for a run that
# may not describe the tree (H149). Without -NoBuild there is no guard to override.
if ($AllowStale -and $NoBuild) {
    Write-Host "[camel-remote] -AllowStale: a -NoBuild run will proceed even when this tree's own out/$verifyTag was built from different sources (an install found outside this tree is refused, and named)"
} elseif ($AllowStale) {
    Write-Host "[camel-remote] -AllowStale has no effect without -NoBuild (a build always stamps the install it produces)"
}

try {
    # Published before the push: the push is already work the panel should show. -CleanupOnly is not a
    # run: it holds no host lock or slot, so it must not replace the holder a live run published.
    if (-not $CleanupOnly) {
        Set-Holder $buildStatePath $buildStateMutex ([pscustomobject]@{
            worktree  = $name
            config    = $Config
            path      = $Path
            pid       = $PID
            queuedAt  = $queuedAt.ToString('o')
            startedAt = $startedAt.ToString('o')
            done      = 0
            total     = 0
            phase     = 'starting'
            lastLine  = "[camel-remote] pushing $branch to $sshHost"
            remote    = $remoteName
        })
    }

    # The workstation half of the scratch. Its name carries this run's id, so the delete below can
    # only reach a directory that a run with this exact id left behind -- the creation record, not
    # "looks unused" (rule 12). It used to be the fixed `camel-remote-<name>`, cleared at the start
    # of every run, which deleted the scratch of a second run on the same worktree while that run
    # was still using it (two runs on one worktree are refused later by the tree lock, not here).
    $scratch = Join-Path $env:TEMP "camel-remote-$name-$($run.runId)"
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse -Force }
    New-Item -ItemType Directory -Path $scratch | Out-Null
    [void](Clear-CamelLocalScratch -Root $env:TEMP)
    $patchFile = Join-Path $scratch 'changes.patch'
    $untrackedTar = Join-Path $scratch 'untracked.tar'

    $sw = [Diagnostics.Stopwatch]::StartNew()

    # The change, listed on this side where the base branch is readable. It travels with the patch
    # (`--changed-files`) and it is the same list the runner would build for itself: `git diff
    # --name-only` against the base plus the untracked files. Two things depend on it -- `-Changed`
    # and the milestone stage's selection -- and both read a list that says "cannot read" rather
    # than a list that says nothing, so the widening to the whole layer has no branch left to take.
    # It is computed before the push: a base nobody can read must cost a push and a build nothing.
    #
    # One `git status` answers both questions this run has about the working tree -- what has to
    # travel untracked, and what is dirty against HEAD -- because on this side a git process is an
    # interpreter start plus a directory scan, and the second call was one of those. `-z` so a path
    # with a space or a quote arrives as itself rather than in git's C-quoting, and `-uall` so an
    # untracked *file* is listed instead of the directory holding it, which is what the tar names.
    $statusOk = $true
    $untracked = @()
    $dirtyTracked = @()
    try {
        $statusRaw = @(git -C $Path status --porcelain -z -uall 2>$null) -join "`n"
        $statusOk = ($LASTEXITCODE -eq 0)
    } catch {
        $statusRaw = ''
        $statusOk = $false
    }
    if ($statusOk) {
        $statusFields = $statusRaw -split "`0"
        for ($i = 0; $i -lt $statusFields.Count; $i++) {
            $statusField = $statusFields[$i]
            if ($statusField.Length -lt 4) { continue }
            $code = $statusField.Substring(0, 2)
            $rel = $statusField.Substring(3)
            if ($code[1] -eq '?') { $untracked += $rel; continue }
            $dirtyTracked += $rel
            # A rename or a copy is two fields: the destination, then the source. The source is
            # stepped over -- both names are in the patch, and the guard's question is about the
            # path that exists now.
            if ($code[0] -eq 'R' -or $code[0] -eq 'C') { $i++ }
        }
    }
    # A file `-FetchFile` brought back last run is named here even when it is ignored, because the two
    # halves of the two-run check need it to travel: the fetch writes it under a path `.gitignore`
    # covers (so a record can never be committed by accident), and `--exclude-standard` then leaves
    # it out of the tar -- the next run would compare against nothing. Naming it adds it to the tar
    # and nothing else: it is never staged, and a run without `-FetchFile` does not mention it.
    if ($FetchFile -ne '') {
        $fetchLocal = Join-Path $Path $fetchLocalRel
        if (Test-Path -LiteralPath $fetchLocal) {
            $untracked = @($untracked | Where-Object { $_ -ne $fetchLocalRel }) + @($fetchLocalRel)
        }
    }
    $changedListFile = Join-Path $scratch 'changed.txt'
    if ($Changed -and -not $UpdateGolden) {
        $changedList = @()
        $listProblem = $null
        if (-not $changedBaseRef) { $listProblem = 'cannot read a base: this checkout has no integration line to measure the change against (fetch origin/integration, or name one with -ChangedBase)' }
        try {
            # Three different refusals used to read as one: a ref that does not resolve, a ref with
            # no merge-base (a shallow clone, another root's history -- `git diff` answers across
            # that and reports every file), and a diff that failed. Each names itself here.
            if ($changedBaseRef) {
                git -C $Path rev-parse --verify --quiet "$changedBaseRef^{commit}" 2>$null | Out-Null
                if ($LASTEXITCODE -ne 0) {
                    $listProblem = "cannot read $changedBaseRef`: it does not resolve to a commit here"
                }
            }
            if (-not $listProblem) {
                $common = @(git -C $Path merge-base $changedBaseRef HEAD 2>$null)
                $commonOk = ($LASTEXITCODE -eq 0) -and (@($common | Where-Object { "$_".Trim() }).Count -gt 0)
                if (-not $commonOk) {
                    $listProblem = "cannot read $changedBaseRef`: it shares no merge-base with HEAD (unrelated history, or a shallow clone), so the change against it is undefined"
                }
            }
            if (-not $listProblem) {
                $changedList = @(git -C $Path diff --name-only $changedBaseRef 2>$null)
                if ($LASTEXITCODE -ne 0) { $listProblem = "cannot read $changedBaseRef`: git diff --name-only against it failed" }
            }
        } catch {
            $listProblem = "cannot read $changedBaseRef`: $($_.Exception.Message)"
        }
        if ($listProblem) {
            # What the fallback would have run, counted the way the run reads it: the report has to
            # carry the size of the thing that is not run, or "it failed" is itself unreadable.
            $layerPlans = @(git -C $Path ls-files --cached --others --exclude-standard -- test/plans/smoke test/plans/feat 2>$null |
                Where-Object { "$_" -like '*.plan.toml' })
            Write-Host "[camel-remote] ERROR -Changed: $listProblem"
            Write-Host "[camel-remote] ERROR -Changed: the plans this change touches are unknown, so none is selected and no plan runs. The fallback this replaces would have run the whole fast layer ($($layerPlans.Count) plan file(s) under test/plans/smoke and test/plans/feat), which reads exactly like a correct selection in every reading a gate takes."
            Write-Host "[camel-remote] ERROR -Changed: name the layer deliberately with -Plan all if that is the question."
            exit 2
        }
        $lines = @($changedList) + @($untracked) |
            ForEach-Object { "$_".Trim().Replace('\', '/') } |
            Where-Object { $_ }
        [System.IO.File]::WriteAllText($changedListFile, (($lines -join "`n") + "`n"),
            (New-Object System.Text.UTF8Encoding($false)))
        Write-Host ("[camel-remote] -Changed: {0} changed file(s) against {1}, listed here for the host" -f $lines.Count, $changedBaseRef)
    }
    # --force: a worktree re-created at another commit (a rebuilt lane, an A/B run) is a
    # non-fast-forward to the same ref name, and without the force the run stopped before it reached
    # the host. The ref stays afterwards (see the finally block) so this push has a nearby "have".
    # A detached HEAD has no local branch to push, so the refspec names the commit and the ref it
    # becomes on the far side in one word: `HEAD:refs/heads/<the name derived from the commit>`. The
    # rest of the run -- the host checkout, the marker -- then reads that one name.
# The commit travels under a ref this run owns and nothing else uses: `refs/camel-scratch/<run id>`.
# It used to travel under the branch's own name (`refs/heads/<branch>`), which is the namespace the
# push hook protects with no-force-push: a run after a killed run stages a merge commit whose parents
# are not the old ref's, that reads as a non-fast-forward, and the run died before it reached the
# host with "refusing to push ... is not an ancestor of ..." and an instruction to delete the branch by
# hand. A name per run cannot collide with a branch or with another run, so none of that is needed.
$scratchRef = "refs/camel-scratch/$($run.runId)"
$pushSource = if ($detached) { "${commit}:$scratchRef" } else { "${branch}:$scratchRef" }
    # -TracePhases asks git for its own pack statistics ("Writing objects: ... 1.20 MiB"), which is
    # the only place the size of what this push sent is written down. `--progress` forces those lines
    # without a terminal and `--quiet` still keeps everything else off, so the push itself is the
    # same push. (Two call sites rather than a splatted argument list: PowerShell does not splat an
    # array into a native command's arguments, it passes the array's *characters* -- measured here,
    # and git answered with one `src refspec p does not match any` per letter.)
    # The push below is the tree's own: its hook is what reads the arrival rules and the trace check,
    # and a tree that has none of it pushes silently. Asked here, before anything is transferred.
    $hooksProblem = Get-PushHooksProblem -Tree $Path
    if ($hooksProblem) {
        if ($AllowNoHooks) {
            Write-Host "[camel-remote] WARNING: $($hooksProblem -replace "`r?`n", "`n[camel-remote] ")"
            Write-Host '[camel-remote] -AllowNoHooks: continuing, and nothing this run pushes will be checked'
        } else {
            foreach ($line in @($hooksProblem -split "`r?`n")) { Write-Host "[camel-remote] $line" }
            Write-Host '[camel-remote] refusing to run: a push whose hook cannot be shown to be there is not a guarded push. Nothing was measured.'
            Write-Host "[camel-remote] $name exit 2 (the tree has no push hook)"
            exit 2
        }
    }
    # The staging is the mirror the repository's integration reaches the bench through, and this is the
    # step that already talks to it: the mirror is brought forward before anything is measured.
    #
    # The sync and the push below are the two steps a run takes from its own workstation; the build and
    # the plan queue on the host and have their own slot there, and only these two do not. A dozen lanes
    # starting together therefore arrive at this repository together, and the host spends its minutes
    # taking trees instead of building them. Three permits machine-wide bound how many lanes are at this
    # step at once; the permit covers the sync and both tries of the push and nothing else.
    #
    # The moments of the push are recorded as it runs (`camel-staging-push-phases.ps1`): which one a slow
    # push never got past is the one thing that says where to look next, and it cannot be read after the
    # run is gone. The record is written on this workstation, one line per moment, flushed as it is
    # taken, so a push that hangs leaves the file stopped at the moment it reached.
    $pushPhases = New-StagingPushPhases -Path (Join-Path $cfg.stateDir ("staging-push-{0}.phases" -f $run.runId)) -Run $run.runId
    $pushGate = Enter-CamelPushGate
    Add-StagingPushPhase -Record $pushPhases -Phase 'gate'
    try {
        $syncWait = Start-CamelWait -What "the staging sync (git ls-remote, fetch and push to $sshHost`:$bare)" -Where "ref refs/heads/integration on $sshHost`:$bare"
        try {
            Sync-StagingIntegration -Path $Path -SshHost $sshHost -Bare $bare -Name $name
        } finally {
            Stop-CamelWait $syncWait
        }
        Add-PhaseMark 'push'
        # The push is the one step that fails transiently on a busy bench: the staging repository's own
        # housekeeping takes the lock a receive-pack needs, and a push that arrives inside that window dies
        # with `failed to push some refs` while the same push seconds later succeeds. One retry is what
        # tolerance looks like -- and it is here and nowhere else: a build or a test that failed once and
        # passed on a second try is a red turned green, which no runner may do behind the reader's back.
        $pushAttempts = @()
        $pushExit = 0
        $pushWait = Start-CamelWait -What "the staging push (git push to $sshHost`:$bare)" -Where "ref $scratchRef on $sshHost`:$bare, phases in $($pushPhases.Path)"
        for ($pushTry = 1; $pushTry -le 2; $pushTry++) {
            $pushArguments = @('push', '--quiet', '--force')
            if ($TracePhases) { $pushArguments += '--progress' }
            $pushArguments += "$sshHost`:$bare"
            $pushArguments += $pushSource
            # The trace variables reach this one git process and are put back below. They are what the
            # phase record is read from, and the lines they add are taken out of the output the failure
            # message keeps; the push itself is the same push, with the same arguments.
            $savedTrace = $env:GIT_TRACE
            $savedPacket = $env:GIT_TRACE_PACKET
            try {
                $env:GIT_TRACE = '1'
                $env:GIT_TRACE_PACKET = '1'
                $pushOutput = @(git -C $Path @pushArguments 2>&1 | ForEach-Object {
                    $traceLine = "$_"
                    Add-StagingPushTracePhase -Record $pushPhases -Line $traceLine
                    $kept = Get-StagingPushOutputLine -Line $traceLine
                    if ($kept -ne '') { $kept }
                })
            } finally {
                $env:GIT_TRACE = $savedTrace
                $env:GIT_TRACE_PACKET = $savedPacket
            }
            $pushExit = $LASTEXITCODE
            $pushAttempts += [pscustomobject]@{ Try = $pushTry; Exit = $pushExit; Output = $pushOutput }
            if ($pushExit -eq 0) { break }
            if ($pushTry -eq 1) {
                Add-StagingPushPhase -Record $pushPhases -Phase 'retry' -Detail "exit=$pushExit"
                Write-Host "[camel-remote] the push to $sshHost`:$bare failed (git exit $pushExit); trying it once more after 5 s. A receive-pack and the repository's own housekeeping take turns, so a push that lands in the window fails with nothing wrong with this tree."
                Start-Sleep -Seconds 5
                if (-not (Wait-CamelHost -SshExe $sshExe -SshHost $sshHost -Step 'the staging push')) { break }
            }
        }
        Stop-CamelWait $pushWait
        $pushProgress = ''
        if ($TracePhases -and $pushExit -eq 0) {
            $pushProgressLine = @($pushAttempts[-1].Output | Where-Object { "$_" -match 'Writing objects' } | Select-Object -Last 1)
            if ($pushProgressLine.Count -gt 0) { $pushProgress = "$($pushProgressLine[0])".Trim() }
            Add-PhaseMark 'pushed'
        }
    } finally {
        Exit-CamelPushGate $pushGate
    }
    Complete-StagingPushPhases -Record $pushPhases -ExitCode $pushExit
    if ($pushExit -ne 0) {
        # A push failure is not a reading: nothing was built, no plan ran, and the words the reader
        # gets must not be the ones a red build or a red test prints. Both tries are named with their
        # own exit code and the tail of their stderr, because "it failed twice" without them reads as
        # one unknown failure, and the second try's line is what says whether the first one was the
        # race or the host.
        Write-Host "[camel-remote] could not push $branch to $sshHost`:$bare -- this is a PUSH failure, not a build or a test failure: nothing was built and no plan ran, so nothing here is a reading. The push was tried twice."
        foreach ($attempt in $pushAttempts) {
            Write-Host "[camel-remote]   try $($attempt.Try): git exit $($attempt.Exit)"
            foreach ($line in @($attempt.Output | Select-Object -Last 8)) {
                if ("$line".Trim()) { Write-Host "[camel-remote]     $("$line".Trim())" }
            }
        }
        # The ref is this run's own (`$scratchRef`, one name per run id) and it lives in a namespace no
        # branch lives in, so a failed push is no longer the stale-branch case earlier versions had to
        # explain: nothing of another run's is in the way, and nothing has to be deleted before the
        # next attempt. What is left is the host itself, and a name that could not be written -- run
        # ids are a pid and a second, so two runs of one second are the only way that happens.
        Write-Host "[camel-remote] the scratch ref $scratchRef belongs to this run alone; nothing of another run's stands in its way, and nothing has to be deleted before the next attempt."
        Write-Host "[camel-remote] check that $sshHost is reachable, $bare is writable, and no housekeeping of the repository is running."
        exit 2
    }

    # --- what this run would measure, said before it travels --------------------
    # The patch below carries the WORKING TREE (`git diff HEAD`), not the commit, so every reading a
    # gate prints is about "the commit plus whatever else is uncommitted in this checkout". In a lane
    # worktree that is exactly what the author wants. In the main checkout it is an accident waiting
    # to happen: two of them in one night (a half-finished rename, and a probe dropped into
    # src/runtime/draft.cpp) turned a build into somebody else's compile error, and a green run would
    # have been just as wrong in the other direction. So the main checkout -- the checkout whose
    # --git-dir is the common directory, i.e. not a linked worktree -- refuses a dirty tree outside
    # $AllowDirty, and every run prints which files it is about to carry, so that "measured" can be
    # read off the output instead of assumed.
    # The dirty list came from the `git status` taken before the push, beside the untracked one: one
    # process answers both, and a second reading of the same tree would be a second chance to
    # disagree with it. `$statusOk` is what keeps a status that could not be read from arriving as
    # "a clean tree" -- the refusal below only ever sees a list, and a list nobody could read is
    # empty in exactly the same way.
    Add-PhaseMark 'status'
    $gitDir = ''
    $commonDir = ''
    # One `rev-parse` for both, in the order the two flags were written: on Windows each git process
    # costs an interpreter start and a directory scan, and these two readings are always taken
    # together. A git too old to know `--path-format` refuses the whole call, and the two readings
    # then stay empty -- which is what the separate calls reported for that case as well.
    try {
        $gitDirs = @(git -C $Path rev-parse --absolute-git-dir --path-format=absolute --git-common-dir 2>$null)
        if ($gitDirs.Count -ge 2) {
            $gitDir = "$($gitDirs[0])".Trim()
            $commonDir = "$($gitDirs[1])".Trim()
        }
    } catch {
        $gitDir = ''
        $commonDir = ''
    }
    $isMainCheckout = ($gitDir -ne '' -and $gitDir -eq $commonDir)
    # Whether this run builds the commit and nothing else: only then does a green build say that
    # the commit compiles, and only then is it recorded for the push hook (see where BUILD_EXIT is
    # read).
    $buildsCommitAlone = $statusOk -and $dirtyTracked.Count -eq 0 -and
        @($untracked | Where-Object { $_ -ne $fetchLocalRel }).Count -eq 0
    if ($dirtyTracked.Count -gt 0) {
        # A comma also separates, because `pwsh -File` hands every argument over as one string: the
        # array syntax the parameter asks for is read literally there, so a whitelist written that
        # way matches nothing and refuses every run. Measured, not predicted: it did exactly that.
        $allowed = @($AllowDirty | ForEach-Object { $_ -split ',' } | Where-Object { $_ -ne '' })
        $foreign = @($dirtyTracked | Where-Object {
            $rel = $_
            -not ($allowed | Where-Object { $rel -eq $_ -or $rel -like $_ })
        })
        $carried = @($dirtyTracked | Where-Object { $foreign -notcontains $_ })
        if ($carried.Count -gt 0) {
            Write-Host ("[camel-remote] carrying {0} allowed dirty file(s): {1}" -f $carried.Count, ($carried -join ', '))
        }
        if ($foreign.Count -gt 0) {
            Write-Host ("[camel-remote] {0} dirty file(s) that -AllowDirty does not name:" -f $foreign.Count)
            foreach ($rel in $foreign) { Write-Host ("[camel-remote]   {0}" -f $rel) }
            if ($isMainCheckout) {
                Set-BuildPhase 'starting' ("[camel-remote] refusing: {0} dirty file(s) in the main checkout" -f $foreign.Count)
                Write-Host '[camel-remote] refusing to send: the main checkout is dirty outside -AllowDirty, so a'
                Write-Host '[camel-remote] reading taken now would be about this commit plus somebody else''s unfinished'
                Write-Host '[camel-remote] work, and "this commit was measured" would not be true. Commit it, revert it,'
                Write-Host '[camel-remote] or name it in -AllowDirty if it really is part of this change.'
                exit 5
            }
            Write-Host '[camel-remote] continuing: this is a linked worktree, where a dirty tree is the point.'
        }
    }

    # `git diff --output=` writes the patch as raw bytes; `>` in PowerShell would write UTF-16.
    #
    # A clean tree has nothing to diff, and the host's script tests the patch for size, so an empty
    # file is the same instruction as no file -- but only the status above can say "clean", and a
    # status nobody could read is not that answer. Both cases keep the file, because the copy that
    # follows sends the scratch directory as it finds it.
    Add-PhaseMark 'probe'
    if ($statusOk -and $dirtyTracked.Count -eq 0) {
        [System.IO.File]::WriteAllText($patchFile, '')
    } else {
        git -C $Path diff HEAD --binary --output=$patchFile 2>&1 | Out-Null
    }
    Add-PhaseMark 'diff'

    if ($untracked.Count -gt 0) {
        # Paths with spaces and non-ASCII names travel through a list file, one per line.
        $listFile = Join-Path $scratch 'untracked.txt'
        Set-Content -Path $listFile -Value $untracked -Encoding utf8
        Push-Location $Path
        try {
            & tar -cf $untrackedTar -T $listFile 2>&1 | Out-Null
        } finally {
            Pop-Location
        }
    }
    # A clean tree has an empty patch, and Get-Content -Raw gives $null for a zero-byte file.
    $patchText = Get-Content $patchFile -Raw
    if ($null -eq $patchText) { $patchText = '' }
    $changedCount = ([regex]::Matches($patchText, '(?m)^diff --git ')).Count
    # The change by content, not by count. The run's record says `dirty=<n>` and, when this run carried a
    # patch, `patch=<sha256>`; the host computes none of it because the patch is built here. An empty patch
    # gets no hash: a clean tree has no change to name.
    $patchHash = ''
    if ($changedCount -gt 0) {
        $patchHash = (Get-FileHash -LiteralPath $patchFile -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    Write-Host ("[camel-remote] {0}: pushed {1}, {2} changed file(s), {3} untracked ({4:N1} s)" -f `
        $name, $branch, $changedCount, $untracked.Count, $sw.Elapsed.TotalSeconds)
    if ($changedCount -gt 0) {
        # The names, not just the count: a count cannot tell "my one file" from "mine and a probe".
        $changedNames = @([regex]::Matches($patchText, '(?m)^diff --git a/(\S+) ') |
            ForEach-Object { $_.Groups[1].Value })
        Write-Host ("[camel-remote] measuring: {0}" -f ($changedNames -join ', '))
    } else {
        Write-Host '[camel-remote] measuring: the commit alone (no tracked change)'
    }
    Set-BuildPhase 'starting' ("[camel-remote] {0}: {1} changed file(s), {2} untracked; sending to {3}" -f `
        $name, $changedCount, $untracked.Count, $sshHost)

    # --- carry it over ------------------------------------------------------
    # The patch, the untracked files and the run script travel in one scp: each ssh/scp costs a
    # connection, and there is no ControlMaster on the Windows client to amortise it.
    # The name carries this run's id, so two runs on one worktree started in the same second cannot
    # share -- and then remove -- one scratch directory.
    $remoteScratch = "/tmp/camel-remote-$name-$($run.runId)"

    # What the checkout should be at afterwards, and which host checkouts are still wanted. `-s` on
    # the patch and `-f` on the tar are the fast path's guard: a clean tree needs neither.
    #
    # It is the commit this run reads, not `HEAD`: a merge reading reads a commit that is not the
    # branch's tip, and comparing the tip let a host checkout left on the tip take the fast path,
    # skip the fetch and the forced checkout, and run the tip's sources while the selection was made
    # against the tip the reading names -- a run that looks whole and measured another tree. The tree
    # of this commit is what the plan stage asserts below, so the two cannot drift apart again.
    $headSha = $commit
    $expectedTree = (git -C $Path rev-parse "$commit^{tree}").Trim()
    # Which host checkouts are still wanted. The old code here was
    #   try { git ... --porcelain 2>$null | ... } catch { $liveNames = @($name) }
    # whose comment said "keep every checkout rather than delete the wrong one" and whose body did
    # the opposite: a native command's non-zero exit does not throw, so the catch never ran, the
    # list came back empty, and the line after it appended this run's own name -- the sweep was then
    # told that exactly one checkout exists and removed all the others. On 2026-11-17 that killed
    # three measurements (25/500, 200/500, 300/500) on the host where they were running. The
    # reading now reports whether it answered, and an unanswered reading removes nothing.
    Add-PhaseMark 'tar'
    $live = Get-CamelLiveWorktrees -Path $Path
    Add-PhaseMark 'live'
    $liveNames = @($live.Names)
    # What the readings on the host are pointed at, read here because the map lives in the repository and
    # not on the host: every run id the TRACKED files of the integration tip carry, in both spellings, plus
    # the two names the archive points at -- a fixed pair, written here because the archive is a different
    # repository and this host does not read it. A name the tree carries is a name a reading can be cited
    # by; a name nothing carries is not. The search reads `origin/integration`'s tracked files and never
    # the work tree, which also holds untracked leftovers from local runs: a name found there is not a
    # name the tree carries, and searching there is what once made this list read as empty.
    # An empty list or a failed search makes the whole rule refuse to run -- `trusted` travels to the host
    # as 0, the host then treats every directory as referenced, and only rule (b) applies.
$readingsRefNames = @()
$readingsRefTrusted = $true
$refRev = 'origin/integration'
$refPaths = @('internal', 'docs', 'test')
# Top-level run directory (`YYYYMMDD_HHMMSS_<pid>`, with or without an alphanumeric tail) and the
# nested spelling a checkout lock writes (`<pid>-<yyyymmddHHMMSS>`). The tally is printed per shape so
# a search that quietly stopped finding anything is visible as a number rather than as a short list.
#
# No word boundary (`\b`) here: Git's ERE counts Chinese punctuation as a word character, so a name
# written next to `，` or `）` failed the boundary and was left out of the map (the leading or the
# trailing one, depending on the neighbour). Without it the search only finds more names; the map is
# a protection list, so a wider hit can keep a reading and can never delete one. The top-level tail is
# optional and of any alphanumeric length: some runs are named date_time_pid alone, and limiting the
# tail to four characters both missed names with no tail or a shorter one and cut a longer tail to its
# first four characters. Both shapes are tested next to Chinese punctuation.
$refSearches = @(
    @{ What = 'top-level'; Pattern = '[0-9]{8}_[0-9]{6}_[0-9]+(_[a-z0-9]+)?' },
    @{ What = 'nested'; Pattern = '[0-9]+-[0-9]{14}' })
$refTallies = @()
$refFileNames = @()
$refTracked = 0
$refGit = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $refGit) { $readingsRefTrusted = $false }
if ($readingsRefTrusted) {
    foreach ($refSearch in $refSearches) {
        $refHits = @(& git -C $Path grep -E -o -e $refSearch.Pattern $refRev -- @refPaths 2>$null)
        if ($LASTEXITCODE -gt 1) { $readingsRefTrusted = $false; break }
        $refNames = @($refHits | ForEach-Object { ($_ -split ':')[-1] })
        $readingsRefNames += $refNames
        $refTallies += ("{0}: {1} hit(s), {2} unique" -f $refSearch.What, $refNames.Count, @($refNames | Sort-Object -Unique).Count)
        $refFileNames += @($refHits | ForEach-Object { ($_ -split ':')[1] })
    }
}
if ($readingsRefTrusted) {
    $refTracked = @(& git -C $Path ls-tree -r --name-only $refRev -- @refPaths 2>$null).Count
    if ($LASTEXITCODE -ne 0) { $readingsRefTrusted = $false }
}
$readingsRefNames += @('20261204_021748_14636_cduf', '20261204_040639_4968_bwny')
$readingsRefNames = @($readingsRefNames | Where-Object { $_ } | Sort-Object -Unique)
# A search that found nothing is not a map that says nothing: it is a map that could not be read, and the
# only safe reading of it is "every directory counts as referenced".
if ($readingsRefTrusted -and ($readingsRefNames.Count -le 2)) { $readingsRefTrusted = $false }
# The host script tests the flag as `1`; a PowerShell boolean put into the script reads `True`, which
# made every directory count as referenced and kept rule (a) from ever reclaiming one.
$readingsRefTrustedFlag = if ($readingsRefTrusted) { '1' } else { '0' }
Write-Host ("[camel-remote] readings map: {0} name(s) referenced ({1} tree run id(s) from {2} tracked file(s) of {3}; {4}; plus 2 named by the archive), {5}" -f $readingsRefNames.Count, @($refFileNames | Sort-Object -Unique).Count, $refTracked, $refRev, ($refTallies -join ', '), $(if ($readingsRefTrusted) { 'map read' } else { 'map not readable, so every directory counts as referenced' }))
$liveTrustedFlag = if ($live.Trusted) { '1' } else { '0' }
    if ($live.Trusted) {
        # Printed every run: when a checkout does go, this is the line that says what the run knew.
        Write-Host ("[camel-remote] live worktrees: {0}" -f ($liveNames -join ' '))
        # A root too large to walk is named here rather than passed over: what the run did not look
        # at belongs in the same line as what it found, and a name that is only absent because
        # nobody looked must not read as a name that is gone.
        foreach ($skipped in @($live.Skipped)) {
            if ($null -eq $skipped) { continue }
            Write-Host ("[camel-remote] not scanning {0} for hand-made checkouts: {1} entries, over the {2} this reading walks; its registered worktrees are still in the list above" -f `
                $skipped.Root, $skipped.Entries, $skipped.Ceiling)
        }
    } else {
        Write-Host ("[camel-remote] not cleaning up host checkouts this run: {0}; 'could not read which worktrees exist' is not 'there are no other worktrees'" -f $live.Why)
    }

    # The staging refs in the bare follow the branches that exist here (see the guard's
    # cleanup_staging_refs): the ref a run leaves behind is what keeps the next push of that branch
    # small, so a ref whose branch is gone is the one thing nobody ever removed. The keep list is
    # this reading, and like the worktree reading it has to say whether it answered -- an unread
    # list is not a list of no branches, and the host sweep deletes nothing when it cannot tell.
    $stagingKeep = @()
    $stagingKeepFlag = '0'
    $stagingKeepWhy = ''
    try {
        $stagingKeep = @(git -C $Path for-each-ref --format='%(refname:lstrip=2)' refs/heads 2>$null |
            ForEach-Object { "$_".Trim() } | Where-Object { $_ -ne '' })
        $stagingKeepWhy = if ($LASTEXITCODE -ne 0) { "git exited $LASTEXITCODE" } else { 'it named no branch' }
        if ($LASTEXITCODE -eq 0 -and $stagingKeep.Count -gt 0) { $stagingKeepFlag = '1' }
    } catch {
        $stagingKeep = @()
        $stagingKeepFlag = '0'
        $stagingKeepWhy = "$_"
    }
    if ($stagingKeepFlag -ne '1') {
        Write-Host ("[camel-remote] not removing staging refs this run: {0}; 'could not read which branches exist' is not 'there are no branches'" -f $stagingKeepWhy)
    }

    # A reading is a plan's result. With no `-Plan` and no `-Changed` the plan stage below is `:`,
    # so the run prints a build and no `[SUMMARY]` -- and used to exit 0, which reads as "measured,
    # green". `-Tier` is the layer *a plan* runs at, not a build option: asked alone it is a question
    # about a selection nobody made. Refused here, before the host is touched, and not turned into a
    # build-only run.
    if (-not $Plan -and -not $Changed -and $PSBoundParameters.ContainsKey('Tier')) {
        Write-Host '[camel-remote] -Tier names the layer a plan runs at; with no -Plan (and no -Changed) there is no plan, so the run would print a build and no [SUMMARY] and read as a green. Give -Plan, give -Changed, or drop -Tier.'
        exit 2
    }

    Set-BuildPhase 'starting' "[camel-remote] syncing $name on $sshHost"

    # --- run it there -------------------------------------------------------
    $planArgs = ''
    foreach ($p in $Plan) {
        $p = $p.Trim()
        if ($p) { $planArgs += " '$p'" }
    }
    $tierArg = if ($Tier) { " --tier '$Tier'" } else { '' }
    if ($ApprovedBy) { $tierArg += " --approved-by '$ApprovedBy'" }
    if ($planBackends) { $tierArg += " --backends '$planBackends'" }
    if ($KeepOutput) { $tierArg += ' --keep-output' }
    # The install the plan reads, when the caller named one: the runner takes `--build` on a layer
    # it did not choose the build for, so `-Build debug -Tier fast` reads the Debug install without
    # the debug layer. Empty is nothing, and the runner's choice stands. `-Build profile` passes
    # nothing: the RelWithDebInfo build collects into out/latest (scripts/collect-out.js), which is
    # the install the runner's own choice names, so `--build profile` would name a directory the
    # runner does not know -- and it does not need to. An instrumented run passes nothing either and
    # for a stronger reason: its install is `out/sanitize-<value>`, a name the runner has never heard
    # of, so the plan reaches it by path (`CAMEL_PLAN_INSTALL`, exported in the host script) instead.
    $buildArg = if ($Sanitize) { '' } elseif ($Build -eq 'release' -or $Build -eq 'debug') { " --build '$Build'" } else { '' }
    # The back ends this run asks the runner to keep, said on this side: `-Plan` and `-Changed` hand
    # it to the runner as given. What actually ran is in the fetched `summary.json`'s
    # `reading_record` (`backends_read=` / `backends_covered=`); this line is the ask, not the answer.
    if ($planBackends) {
        $askedBackEnds = @($planBackends -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
        if ($askedBackEnds.Count -eq 1 -and $askedBackEnds[0] -eq 'all') {
            Write-Host '[camel-remote] back ends this reading asks for: all (the record names the ones that ran)'
        } else {
            Write-Host ("[camel-remote] back ends this reading asks for: {0} ({1} name(s))" -f ($askedBackEnds -join ','), $askedBackEnds.Count)
        }
    }
    # The row channel, in all three ways a plan can be selected: `--list-known` is the runner's own
    # word for "one line per case", and it travels in the same argument list as the targets so the
    # three branches cannot drift into recording in one and not in another. Empty when the channel
    # was not asked for, which is what keeps the block out of an ordinary run's output.
    $listKnownArg = if ($ListKnown) { ' --list-known' } else { '' }
    # The whole-layer GC switch reaches the runner in the same place on each plan command. The value
    # is one of the two words the parameter accepts, so it needs no quoting beyond the single quotes
    # that carry it through the host shell.
    $gcModeArg = if ($GcMode) { " --gc-mode '$GcMode'" } else { '' }
    # A `-NoBuild` run reads an install this tree's own out/<tag> may not hold: the guard looks for a
    # build of these sources (by fingerprint) and exports the path it found as `CAMEL_PLAN_INSTALL`.
    # The plan then names that install rather than letting the runner default to out/<tag>, so the
    # run's own provenance line carries the path its reading belongs to instead of a path that does
    # not exist in this checkout. Unset -- every run that built, and every `-NoBuild` whose own
    # out/<tag> was the tree's build -- expands to nothing, so the command is unchanged.
    $installArg = '${CAMEL_PLAN_INSTALL:+ --camel "$CAMEL_PLAN_INSTALL/bin/camel"}'
    # A plan can carry a case whose check reads a diff (`--changed` inside the case, e.g. the record's
    # fast case). On the host that base branch does not exist: the host has this checkout's commits,
    # not `origin/develop`, so the checker falls back to `HEAD~1` -- the last commit only -- and on a
    # merge car, whose last commit usually touches no `.cml`, it reads nothing and reports "nothing
    # for this gate to read": a green that measured nothing, exactly what this gate exists to remove.
    # The base travels as a commit sha because only this side has the base branch, and as an
    # assignment rather than an export so it reaches no other command in this run. When it cannot be
    # resolved the line below says so: the fallback is then visible in the transcript instead of
    # being silent.
    $planBaseSha = ''
    if ($planArgs -and $changedBaseRef) {
        $planBaseSha = "$(& git -C $Path merge-base $changedBaseRef HEAD 2>$null)".Trim()
    }
    $planBaseArg = if ($planBaseSha) { "CAMEL_TEST_BASE='$planBaseSha' " } else { '' }
    if ($planArgs -and -not $planBaseSha) {
        Write-Host '[camel-remote] no base for change-scoped checks; they read HEAD~1'
    }
    # `-StackTrace`, `-Sanitize` and `-CompileCheck` are the entry points of a build that is not
    # the ordinary one, and each reaches the build script as its own word: `--stack-trace`, which
    # records `CAMEL_STACK_TRACE=1` in the build's environment and in its stamp (nothing in
    # `scripts/` read the flag before this, so a run that named it looked exactly like an ordinary
    # one), `--sanitize <value>`, which builds an instrumented tree into `out/sanitize-<value>`, and
    # `--compile-check`, which builds the Release configuration with CAMEL_PROFILE_BUILD=1 for a
    # compile/link answer alone, collects no install and drops the Release outputs it compiled.
    # Leave all three off for any reading that decides green or red: each is a different build.
    $buildWords = ''
    if ($DiagnosticStackTrace) { $buildWords += ' --stack-trace' }
    # Unquoted on purpose: the build command is placed inside the single-quoted `bash -c '...'` of the
    # host script, where a quote of its own would end that string. The value is one of the words
    # `-Sanitize` accepts (`thread`, `address`), so it needs none.
    if ($Sanitize) { $buildWords += " --sanitize $Sanitize" }
    # `-CompileCheck` is the Release configuration with CAMEL_PROFILE_BUILD=1, every target; the
    # build script turns the macro on from this word, collects no install and drops the Release
    # outputs it compiled.
    if ($CompileCheck) { $buildWords += ' --compile-check' }
    $stackTraceFlag = if ($DiagnosticStackTrace) { '1' } else { '0' }
    $compileCheckFlag = if ($CompileCheck) { '1' } else { '0' }
    # The host runs the build script directly instead of through `npm run`: npm starts the script as
    # a grandchild, and the install lock descriptor the run holds does not reach a grandchild. The
    # scripts are the ones package.json names (`node ./scripts/build.js`, `debug.js`, `profile.js`),
    # with the same arguments; npm adds no step to them.
    $buildCmd = if ($Config -eq 'Debug') { "node scripts/debug.js$buildWords" } elseif ($Config -eq 'RelWithDebInfo') { "node scripts/profile.js$buildWords" } else { "node scripts/build.js$buildWords" }

    # `--jobs "$CAMEL_JOBS"` and never `--jobs $Jobs`: the width the plan runs at is the one the
    # host script sets from the width this side asks for. A promotion may ask for at most sixteen
    # cases, every other run is capped at eight, and a gpu target at half of that limit. `$jobsBudget`
    # (below) sets it, between the request and this line.
    # Starts every plan command: no core file for the shell itself, and the runner is asked to append
    # a backtrace to a case that crashed (test/tools/crash-backtrace.mjs).
    $crashPrefix = 'ulimit -S -c 0 2>/dev/null; export CAMEL_TEST_CRASH_BACKTRACE=1; '
    $runPlan = if ($UpdateGolden) {
        Get-UpdateGoldenCommand -PlanArgs $planArgs -Entry $Entry -TierArg $tierArg -ListKnownArg $listKnownArg
    } elseif ($Changed) {
        # The list above travels with the patch: the host has the lane's commits but not the base
        # branch, so a selection made there answered "cannot read origin/develop" and the run fell
        # back to the whole fast layer. `CAMEL_TEST_BASE` stays for the sentences the runner prints
        # -- the list is the one taken against that base -- but the list is what it reads.
        "${crashPrefix}cd `$R/ && CAMEL_TEST_BASE='$changedBaseRef' node scripts/test.js --changed --changed-files '$remoteScratch/changed.txt' --jobs " + "`$CAMEL_JOBS$tierArg$buildArg$listKnownArg$gcModeArg$installArg"
    } elseif ($planArgs) {
        # No CAMEL_TEST_EXTRA_LIB_DIRS here any more: the install a 26888783c-or-later build writes
        # carries the toolchain's libstdc++.so.6 in its `libs/` and finds it through its own
        # `$ORIGIN` rpath (2026-11-03 15:35 ruling), so the plan step needs no extra directory --
        # and `-Changed` and `-UpdateGolden`, which never had one, now read exactly like this branch.
        # The base travels with the plan command for the same reason it travels with `-Changed`: a
        # change-scoped check inside a case asks the question against this side's base, and the host
        # cannot answer it. It stands after the run name and before the runner, which is the shape the
        # run-name check below reads: `CAMEL_TEST_RUN_NAME='...' WORD='...' node ...`.
        "${crashPrefix}cd `$R/ && $($planBaseArg)node scripts/test.js $planArgs$(Get-EntryArgs -Entry $Entry) --jobs " + "`$CAMEL_JOBS$tierArg$buildArg$listKnownArg$gcModeArg$installArg"
    } else {
        ':'
    }
    # Whether this run asked the host for a plan at all. A run that did and got no summary back is not
    # a run that "read no plan": the end of the run says which of the two it was.
    $planStageAsked = $runPlan -ne ':'
    # The run name belongs to the plan step and to nothing else in this run: the runner names its run
    # directory after it, the fetch after the plan (-FromThisRun) reads that directory, and a second
    # runner in the same script (the gpu observation, a checker) given the same name would be refused
    # for replacing another run's record. So it is set on this one command and not exported.
    # The name is a prefix assignment, so it reaches only the command it stands before: that command
    # must be the runner (after any other assignments), or the runner names its own directory and the
    # fetch after the plan finds nothing. A plan command shaped otherwise is refused here, not there.
    if ($runPlan -ne ':') {
        $runPlan = $runPlan.Replace('cd $R/ && ', "cd `$R/ && CAMEL_TEST_RUN_NAME='$runName' $hostEnvText")
        if ($runPlan -notmatch "CAMEL_TEST_RUN_NAME='[^']*' (\w+='[^']*' )*node ") {
            throw "camel-remote: the plan command does not hand its run name to the runner: $runPlan"
        }
        # The plan runs as its own process (`camel-run plan` executes this file), so it takes the
        # test slot itself and gives it back when it ends: a slot taken at the run's start cannot be
        # inherited across that boundary. The slot is one for the whole plan -- the cases under it are
        # children of this one command and never take slots of their own; the old per-case tickets are
        # gone and must not come back.
        #
        # The build slot is given back before this stage: the plan reads the checkout and the install
        # the build kept for it, not the slot's tree (see "the plan reads the kept install").
        $testSlotHead = @"

# --- the test slot ------------------------------------------------------------------------
slot_dir="`${CAMEL_SLOT_DIR:-`$HOME/camel-slots}"
reserved_slot='$reservedFlag'
mkdir -p "`$slot_dir" 2>/dev/null || true
$slotPrioritySh
$waitNoticeSh
slot_first=1
[ "`$reserved_slot" = 1 ] && slot_first=0
# The mark is placed before the first poll (see `slot_priority_mark`): the plan child is its own
# process, so it places its own mark and clears it as it takes the test slot -- and again from its
# own EXIT trap if the wait ends any other way.
slot_priority_mark test
while :; do
    slot_taken=0
    if slot_may_take; then
        slot_try=`$slot_first
        while [ "`$slot_try" -le $testSlotLast ]; do
            exec 9>"`$slot_dir/test-`$slot_try.lock"
            if flock -n 9; then
                [ -n "`${wait_notice_pid:-}" ] && wait_notice_end
                CAMEL_SLOT_INDEX=`$slot_try
                export CAMEL_SLOT_KIND=test CAMEL_SLOT_INDEX CAMEL_SLOT_HELD=1
                # The scratch follows the test slot, not the lane: the runner's own directories are
                # written under it, and two runs of one lane that hold two test slots must not read
                # each other's half-written case. Printed because the path is the reading -- an
                # exported variable nobody prints cannot be pasted into a report.
                export CAMEL_TEST_TMP="`$HOME/$($cfg.hostWorkRoot)/.slots/test-tmp-`$CAMEL_SLOT_INDEX"
                echo "[camel-remote] test slot `$slot_try"
                # The plan's half of the reading. The test slot's own name in this block is
                # ``CAMEL_SLOT_INDEX`` -- it is the one slot this child holds -- and reading
                # ``CAMEL_SLOT_TEST_INDEX`` here would print ``none`` forever: that name is set
                # by nothing in this child, which is why the second half of this line used to
                # arrive as ``none``.
                echo "HOST_SLOTS_HELD=`${CAMEL_SLOT_BUILD_INDEX:-none}/`${CAMEL_SLOT_INDEX:-none}"
                echo "[camel-remote] plan scratch: `$CAMEL_TEST_TMP"
                # The slot is this run's now: the mark said "I am waiting" and that is no longer
                # true of this kind of slot. It comes off here, not when the run ends.
                slot_priority_clear
                slot_taken=1
                break
            fi
            exec 9>&-
            slot_try=`$(( slot_try + 1 ))
        done
    else
        slot_say_priority
    fi
    [ "`$slot_taken" = 1 ] && break
    # Said when the wait begins and once a minute after: every slot this run may take is held.
    [ -n "`${wait_notice_pid:-}" ] || wait_notice_begin 'a free test slot' "`$slot_dir/test-<n>.lock, every slot this run may take is held"
    sleep 5
done
trap 'slot_priority_clear; echo "[camel-remote] test slot returned"; exec 9>&-' EXIT

"@
        $runPlan = $testSlotHead + $runPlan
    }

    # The plan runs as a child of `camel-run`, which holds the test slot for it until that command
    # exits. The command travels as a file, byte for byte: quoting it into `bash -c` would rewrite it,
    # and a rewritten command is exactly how a run ends up looking normal while running less.
    #
    # NOT `exec`, and that is not style. This script's last lines are the run's own report of its
    # exit -- `RUN_EXIT=` and the `__CAMEL_REMOTE_EXIT__` marker the caller takes the code from --
    # and `exec` replaces the shell that would print them, so a plan started that way finishes and
    # the marker is never written; the caller then has every reading and no exit, which is the
    # defect the marker exists to end. The two halves cannot both hold. It takes the EXIT trap with
    # it as well (`trap finish_probe EXIT`, which takes the end load and stops the slot reporter),
    # because a replaced shell has no exit to trap.
    #
    # Measured on the merged tree 2026-11-25 (`-Plan smoke`): with `exec` the stream carried
    # `[SUMMARY] total: 10, pass: 9, fail: 1` and `[SPLIT]`, then nothing -- no `RUN_EXIT`, no
    # marker -- and the reporter kept the pipe open, so the finish timeout never fired either: the
    # reading was complete and the run never returned. That is the same state the seat reported
    # twice, reproduced through the merge rather than through the defect.
    $runPlanExec = '"$CAMEL_RUN" plan --lane "${CAMEL_LANE:-}" --branch "${CAMEL_BRANCH:-}" -- bash ''' +
        $remoteScratch + '/plan.sh'''
    # --- a duration is not judged on this host ---------------------------------
    # A reading that is a duration (perf/**, a `perf_budget_*` entry, an `opt_twice`-style
    # measurement) is only comparable to another duration taken in the same company, and this host
    # carries every other lane's build. So this host does not take such a reading: a case whose only
    # evidence is how long it took belongs to the lane that measures on a quiet machine, and which
    # cases a run chooses is a question about the layer (`--tier`), asked once, in the plan tree.

    # Markers delimit the phases for the state writer; they are consumed locally and not printed.
    # The plan marker is only emitted when a plan will actually run.
    # The stamp the reading's save point compares a run directory against: everything this run writes
    # is newer than it, and every run directory an earlier run left in the checkout is older, so the
    # save copies this run's reading and not the history that happened to still be there.
    $stampLine = 'touch "$R/.readings-newer-than" 2>/dev/null || true'
    $planMarker = if ($planArgs -or $Changed) { "$stampLine; echo '__CAMEL_REMOTE_PLAN_START__'" } else { $stampLine }

    # --- the plan stage, and the rows when they were asked for -------------------
    # `-ListKnown` makes the plan stage carry one line per case back to this side, and the block
    # below is the whole of that channel: two markers, and the runner's `{`-lines between them.
    # Three things about it are deliberate:
    #
    #   * the run is piped through `tee` and not written to a file and printed afterwards. The plan
    #     panel on this side reads this stream while the plan runs; a run whose output arrives only
    #     when it ends is a run that looks stalled for twenty minutes, and the panel exists because
    #     that was read as a hang;
    #   * the exit status is `${PIPESTATUS[0]}`. After a pipeline, `$?` is `tee`'s status, so a plan
    #     that failed would report success -- the one reading a gate must never get wrong. The
    #     statuses of this bash are the same ones `$runPlan 2>&1` alone produced, because `cd $R/ &&
    #     cmd | tee` is `cd $R/ && (cmd | tee)`: a failing `cd` is still the command's status;
    #   * `grep` is allowed to match nothing. A plan set with no case in it prints no row, and that
    #     has to arrive as "0 rows" for the consumer to refuse (exit 2); a `grep` that failed here
    #     would turn it into a host error instead, which is a different fact about a different thing.
    #
    # The block is emitted only when this run really selected a plan: with no `-Plan` and no
    # `-Changed` the stage below is the plain run, and no marker appears at all. That is the one
    # thing a consumer may rely on -- the presence of the block is the evidence that it was asked
    # for, and its absence is not evidence about the tree.
    $rowsChannel = [bool]($ListKnown -and ($planArgs -or $Changed))
    # `( ... ) 6>&-`: the plan is the one child that runs for hours with compilers under it, so it is
    # the one whose inheritance of the checkout lock's fd 6 matters most -- a plan left behind by a
    # dead run kept a whole checkout unavailable (see the note beside the slot reporter below). A
    # subshell changes nothing else: `code=${PIPESTATUS[0]}` is the subshell's status, which is the
    # plan's, because it is the subshell's last command.
    # The plan's output is kept on the host as it streams, so the check after it can ask whether the
    # runner printed a `[SUMMARY]` at all. A plan stage that ends without one measured nothing -- a
    # mistyped target, a selection that came back empty, a runner that died before its first case --
    # and `RUN_EXIT=0` over an empty output is the "no reading reads as a pass" this gate removes.
    $summaryCheck = if ($runPlan -ne ':') {
        @'
if ! grep -q '\[SUMMARY\]' 'TEETMP'; then
    echo "[camel-remote] no [SUMMARY] in this run's plan output: the plan stage is what makes a run a reading, and a build alone is not one. Treated as a failed run, not a green." >&2
    if [ "$code" -eq 0 ]; then code=1; fi
fi
'@.Replace('TEETMP', "$remoteScratch/plan.out")
    } else { '' }
    $planRunStage = if ($rowsChannel) {
        @'
( RUNPLAN 2>&1 ) 6>&- | tee 'TEETMP'
code=${PIPESTATUS[0]}
SUMMARYCHECK
echo '__CAMEL_REMOTE_ROWS_START__'
grep '^{' 'TEETMP' || true
echo '__CAMEL_REMOTE_ROWS_END__'
'@.Replace('RUNPLAN', $runPlanExec).Replace('SUMMARYCHECK', $summaryCheck).Replace('TEETMP', "$remoteScratch/plan.out")
    } else {
        @'
( RUNPLAN 2>&1 ) 6>&- | tee 'TEETMP'
code=${PIPESTATUS[0]}
SUMMARYCHECK
'@.Replace('RUNPLAN', $runPlanExec).Replace('SUMMARYCHECK', $summaryCheck).Replace('TEETMP', "$remoteScratch/plan.out")
    }

    # The width the plan asks for: `$planWidthLimit` processes (sixteen for a promotion, eight
    # otherwise), narrowed by -Jobs and never widened. `camel-run plan` runs the plan at that width
    # from its first case to its last and says it as `HOST_JOBS=` (the number the registry records);
    # nothing narrows it mid-run.
    # `-UpdateGolden` rewrites files and runs one test at a time whatever --jobs says (run-tests.mjs),
    # so its width is 1.
    $jobsBudget = if (-not ($planArgs -or $Changed)) {
        ':'
    } elseif ($UpdateGolden) {
        @'
export CAMEL_JOBS=1
echo "HOST_JOBS=$CAMEL_JOBS"
'@
    } else {
        @'
# A gpu plan starts a worker pair per case (a cpu worker and the device side), so its width is
# counted at two cores a job: half the plan width limit, never less than one. The class is decided
# by the target path and printed, so a run that came out narrower says why instead of looking
# narrowed.
plan_class='plain'
plan_requested=$PLAN_JOBS
if [ 'GPUCLASSMARK' = 'True' ]; then
    plan_class='gpu'
    PLAN_JOBS=$((PLAN_JOBS / 2))
    if [ "$PLAN_JOBS" -lt 1 ]; then PLAN_JOBS=1; fi
fi
export CAMEL_JOBS="$(budget_jobs "$PLAN_JOBS")"
echo "HOST_JOBS=$CAMEL_JOBS"
if [ "$plan_class" = 'gpu' ]; then
    echo "[budget] this run works at $CAMEL_JOBS of $requested_jobs (kind=KINDMARK, target class=gpu: two cores per job, width halved from $plan_requested)"
else
    echo "[budget] this run works at $CAMEL_JOBS of $requested_jobs (kind=KINDMARK, target class=plain)"
fi
'@
    }

    # The two marks are PowerShell-side facts and have to be written into the host text: a
    # single-quoted here-string interpolates nothing, so `GPUCLASSMARK` and `KINDMARK` are placed
    # after construction. `GPUCLASSMARK` is decided by the target paths this invocation resolved
    # (`-Plan` naming a `gpu` directory or file); `KINDMARK` is this run's slot class (`reserved` or
    # `lane`).
    $jobsBudget = $jobsBudget.Replace('GPUCLASSMARK', $planIsGpuPlan.ToString()).Replace('KINDMARK', $budgetKind)
    # The editor grammar's snapshot tests skip without their dev dependencies, and this helper runs
    # `npm run build`, which is not the repo's install step. A fresh checkout would therefore skip
    # that plan silently, so install them once per checkout, only when a plan will actually run.
    # Idempotent and never fatal: without npm the plan skips, as it did before. `npm ci`, not
    # `npm install`: the scope snapshots record what the pinned versions produce, so the install
    # must be the lockfile's tree and never a fresh resolution of the ranges.
    $vscodeDeps = if ($planArgs -or $Changed) {
        "if [ -d `"`$R/editors/vscode`" ] && [ ! -d `"`$R/editors/vscode/node_modules/vscode-textmate`" ]; then" + "`n" +
        "    echo '[camel-remote] installing editors/vscode dev dependencies (npm ci) so the grammar snapshot runs'" + "`n" +
        "    ( cd `"`$R/editors/vscode`" && timeout 600 npm ci --no-audit --no-fund ) 6>&- || echo '[camel-remote] editors/vscode install failed: the grammar snapshot will skip'" + "`n" +
        "fi"
    } else { ':' }

    # The AST snapshot record, when `-UpdateAstHashes` asks for one. A single-quoted here-string: the
    # shell's `$R` and `$?` must reach the host verbatim, and only the build tag is substituted
    # (`out/latest` for a Release run, `out/debug` for a Debug one -- the install this run built, not
    # whichever one happens to be newest). The recorded file leaves base64-encoded between two
    # markers, so it costs no second connection and cannot be mangled by the line filter above it.
    #
    # The `[machine]` line comes first and names the build time of the binary that does the recording:
    # a stale binary is the one failure mode this stage cannot show in its own output, and with
    # `-NoBuild` the record is taken by whatever the host built last. `-NoBuild` therefore appends
    # `(NOT REBUILT -- may be stale)` to that line rather than leaving it looking like a fresh build.
    $astBuiltNote = if ($NoBuild) { ' (NOT REBUILT -- may be stale)' } else { '' }
    $astOnlyArgs = Get-AstOnlyArgs -AstOnly $AstOnly
    # The rows the recording may lose, by path as the record spells it: the host's guard refuses a
    # drop it was not told about, and this is what tells it (`check.py`, `--drop`).
    $astDropArgs = Get-AstDropArgs -AstDrop $AstDrop
# The file `-FetchFile` asks for, sent back the same way the AST record is: base64 between two
# markers, after the plan. It runs after `RUN_EXIT` so a record the plan wrote is complete, and it
# names the path when the host has nothing there -- a fetch that silently sends nothing would look
# exactly like a run whose comparison passed.
$fetchRel = ($FetchFile -replace '\\', '/')
# `-FromThisRun` names the file by its place inside this invocation's own run directory
# (`test/results/log/<run name>`, the name the plan step hands its runner as CAMEL_TEST_RUN_NAME). It does not
# travel with the plan. The run directory exists only once the plan has run, so the fetch is a
# second, small connection after it (the block beside the AST record, further down); the stage here
# is the named path's, unchanged.
# What `-FetchFile` compares at fetch time: the file as it stands once the tree is in place and before
# the plan starts (`camel-remote-fetch.ps1`).
$fetchStamp = if ($FetchFile -ne '' -and -not $FromThisRun) { New-CamelFetchStampCommand -Rel $fetchRel } else { ':' }
$fetchStage = if ($FetchFile -ne '' -and -not $FromThisRun) {
    New-CamelFetchStageCommand -Rel $fetchRel
} else { ':' }
# The `-RunCamel` invocation, placed in the run script after the plan stage and before the tree probe
# that follows it. The script it runs travels in the scratch directory beside `plan.sh`.
$runStage = if ($runRequest) {
    Get-CamelRunStageBlock -Request $runRequest -VerifyTag $verifyTag -RemoteScratch $remoteScratch -TimeoutSeconds $RunCamelTimeoutSeconds
} else { ':' }
    # Whether the after-plan tree probe is taken. Two modes write tracked files on purpose, and the
    # host script prints that it stood down instead of calling the recording a defect; every other run
    # takes it. The after-build probe is never skipped: no mode here writes a source file during the
    # build, which is the defect this probe exists for.
    $treeProbeAfterPlan = -not ($UpdateGolden -or $UpdateAstHashes)
    $astStage = if ($UpdateAstHashes) {
        @'
echo '__CAMEL_REMOTE_AST_START__'
echo "[machine] out/TAG/bin/camel-parsecheck built $(date -r out/TAG/bin/camel-parsecheck '+%Y-%m-%d %H:%M')NOTE"
echo '[camel-remote] recording the AST snapshot (frontend.ast_snapshot) on the host'
CAMEL_HOME="$R/out/TAG" python3 test/tools/parsecheck/check.py snapshot --updateONLYDROP 2>&1 6>&-
astc=$?
echo "AST_UPDATE_EXIT=$astc"
if [ $astc -ne 0 ]; then
    echo '__CAMEL_REMOTE_AST_FAILED__'
    exit $astc
fi
echo '__CAMEL_REMOTE_AST_FILE_BEGIN__'
base64 "$R/test/plans/feat/parse/golden/ast_hashes.txt"
echo '__CAMEL_REMOTE_AST_FILE_END__'
# The record was just rewritten in the host's checkout, and that checkout is a working tree this tool
# reuses: a modified file there is what the next run's forced checkout refuses to overwrite
# (`build-not-made`), so the write-back puts the file back. The copy that matters has already left on
# this stream, and the caller writes it into the workstation tree.
git -C "$R" checkout -- test/plans/feat/parse/golden/ast_hashes.txt 2>/dev/null || true
echo '[camel-remote] the host checkout is clean again: its copy of the AST record was put back'
'@.Replace('TAG', $verifyTag).Replace('NOTE', $astBuiltNote).Replace('ONLY', $astOnlyArgs).Replace('DROP', $astDropArgs)
    } else { ':' }

    # The generated-file step (`-Generate`). A file whose own `check` passes is current and is not
    # rewritten, which is what makes this a step a merge batch can run on every batch: the usual case
    # costs one check. A file whose check fails is regenerated by its own command and checked again;
    # a check that still fails names the file and fails the run, so the caller can use rc=0 as its
    # own exit condition. The files travel back on this stream (base64 between two markers), never
    # a second connection, and the caller writes them after the run.
    #
    # The generators run under this run's own slot, like the checkers do: `stdlib-reference --write`
    # compiles the examples it documents, and the width it does that at is the run's, not a second
    # admission of its own. Standard input is /dev/null for the same reason the checkers use it.
    $generateStage = if ($Generate) {
        $generatedBlocks = New-Object System.Collections.Generic.List[string]
        $generatedBlocks.Add('genfail=0')
        # The commit the tree these files are made in sits on, named before any of them is made; the
        # caller writes them only into a tree on that same commit.
        $generatedBlocks.Add('echo "__CAMEL_REMOTE_GENERATED_TREE__ host $(git -C "$R" rev-parse HEAD 2>/dev/null || echo unknown)"')
        $generatedBlocks.Add("echo '[camel-remote] --- generated files: the host build produces the ones marked host ---'")
        foreach ($generatedEntry in $generatedHostEntries) {
            $generatedRel = ($generatedEntry.file -replace '\\', '/')
            $generatedCheck = [string]$generatedEntry.check
            $generatedRegenerate = [string]$generatedEntry.regenerate
            # The two commands travel as files, beside the plan command, so what the host runs is the
            # text this side wrote -- quoting rules, word splitting and a $0 nobody asked for are all
            # out of the picture.
            $generatedSlug = ($generatedRel -replace '[^A-Za-z0-9]+', '-')
            $generatedCheckFile = Join-Path $scratch "gen-$generatedSlug-check.sh"
            $generatedRegenFile = Join-Path $scratch "gen-$generatedSlug-regen.sh"
            foreach ($generatedCommand in @(
                    @($generatedCheckFile, $generatedCheck),
                    @($generatedRegenFile, $generatedRegenerate))) {
                [System.IO.File]::WriteAllText($generatedCommand[0],
                    ($generatedCommand[1] -replace "`r`n", "`n") + "`n",
                    (New-Object System.Text.UTF8Encoding($false)))
            }
            $generatedCheckOnHost = "$remoteScratch/gen-$generatedSlug-check.sh"
            $generatedRegenOnHost = "$remoteScratch/gen-$generatedSlug-regen.sh"
            $generatedBlock = @'
echo '[camel-remote] --- generated REL: CHECKFILE ---'
# The command runs from a file and not from 'bash -c', for the reason the plan command does: a text
# handed to 'bash -c' is re-read as a word list, so a command whose first word is an interpreter
# ('bash -c node scripts/check-ast-hashes.mjs') runs 'node' with the script path as its own '$0' and
# no arguments, reads /dev/null, and exits 0 whatever the tree holds -- a generated file that was
# never read reads as current. The file came with this run's scratch, so the bytes that run here are
# the bytes written on the workstation.
# Standard error joins this stream: a command that dies says why there, and the record of the run
# keeps this stream only.
gstart=$SECONDS
if timeout 2400 bash "CHECKFILE" < /dev/null 2>&1; then
    echo "[camel-remote] generated REL is current ($((SECONDS - gstart)) s)"
else
    echo '[camel-remote] generated REL is stale: REGEN'
    echo "[camel-remote] generated REL: the first reading took $((SECONDS - gstart)) s"
    if timeout 2400 bash "REGENFILE" < /dev/null 2>&1 && timeout 2400 bash "CHECKFILE" < /dev/null 2>&1; then
        echo "[camel-remote] generated REL regenerated and current ($((SECONDS - gstart)) s in all)"
    else
        echo '__CAMEL_REMOTE_GENERATED_FAILED__ REL'
        genfail=1
    fi
fi
if [ ! -f "$R/REL" ]; then
    echo '__CAMEL_REMOTE_GENERATED_FAILED__ REL (the host has no such file after the step)'
    genfail=1
elif [ "$genfail" -eq 0 ]; then
    # What the check above read, stated before the copy leaves.
    gcheckdigest=$(sha256sum "$R/REL" | cut -d' ' -f1)
    echo '__CAMEL_REMOTE_GENERATED_FILE_BEGIN__ REL'
    base64 "$R/REL"
    echo ''
    echo '__CAMEL_REMOTE_GENERATED_FILE_END__ REL'
    # The digest the copy is recorded under, taken after it left. The writer compares the bytes it
    # writes with this number: equal means the bytes written here are the copy the host's check read.
    # A file that moved between the reading and the sending -- a check that rewrites the file it
    # checks -- is named here, and the step fails rather than carrying a copy nothing vouched for.
    gdigest=$(sha256sum "$R/REL" | cut -d' ' -f1)
    echo "__CAMEL_REMOTE_GENERATED_DIGEST__ REL $gdigest"
    if [ "$gcheckdigest" != "$gdigest" ]; then
        echo "__CAMEL_REMOTE_GENERATED_CHANGED__ REL $gcheckdigest $gdigest"
        genfail=1
    fi
fi
'@
            $generatedBlocks.Add($generatedBlock.Replace('CHECKFILE', $generatedCheckOnHost).Replace('REGENFILE', $generatedRegenOnHost).Replace('REL', $generatedRel).Replace('CHECK', $generatedCheck).Replace('REGEN', $generatedRegenerate))
        }
        $generatedBlocks.Add(@'
if [ "$genfail" -ne 0 ]; then
    echo '__CAMEL_REMOTE_GENERATED_STOPPED__'
    if [ "$code" -eq 0 ]; then code=4; fi
fi
'@)
        $generatedBlocks -join "`n"
    } else { ':' }

    # The guard the sync needs more than this mode does: a generated file one run made here and that
    # never came home is still the newest copy of itself, while the branch below is about to replace
    # it with an older one. It travels back before the reset, so the order two runs happen in never
    # has to be remembered -- the caller writes it into its tree, and a batch that owns the file
    # commits it. Only a file that differs from the branch is sent: the normal case is silence.
    $keptGeneratedStage = if ($keptGeneratedList.Count -gt 0) {
        $keptQuoted = ($keptGeneratedList | ForEach-Object { "'$_'" }) -join ' '
        @"
if [ -d "`$R/.git" ]; then
    for gf in $keptQuoted; do
        if [ -f "`$R/`$gf" ] && [ -n "`$(git -C "`$R" status --porcelain -- "`$gf" 2>/dev/null)" ]; then
            echo "[camel-remote] keeping the host's `$gf: a run made it and the sync would replace it"
            echo "__CAMEL_REMOTE_GENERATED_TREE__ kept `$(git -C "`$R" rev-parse HEAD 2>/dev/null || echo unknown)"
            echo "__CAMEL_REMOTE_KEPT_GENERATED__ `$gf"
            base64 "`$R/`$gf"
            echo ''
            echo "__CAMEL_REMOTE_KEPT_GENERATED_END__ `$gf"
        fi
    done
fi
"@
    } else { ':' }

    # Every golden `--update-golden` rewrote, sent back the way the AST record is: base64 between two
    # markers, on the same stream, after the plan.
    #
    # The host checkout is reset to the patch on every run, so a golden written there and not carried
    # back is gone by the next run -- and the two runs read differently: the recording run is green
    # (it just wrote the file it compares with) and the next run is red against the old file. That
    # reading has been attributed to a stale build and to nondeterministic output, and it is neither;
    # it is a record that never came home. Only the AST record used to travel back, so every other
    # `kind = "snapshot"` golden stayed on the host.
    #
    # Which files: what this run *wrote*, by mtime against a marker created just before the plan.
    # The first attempt here read `git status` instead, and it answered zero on a run that had
    # rewritten a golden: the update writes the file it just compared with, so a golden whose
    # recorded content is the committed one is invisible to `git status` while still being a write
    # this tree needed. A marker is the honest question -- "which files did this run touch" -- and it
    # also catches a golden rewritten to the same bytes, which is exactly the case that has to show
    # up as "already identical" rather than as silence.
    #
    # The listing is restricted to a file a plan declares as a snapshot's `golden` (the plans are
    # read by the runner's own loader, so a golden outside a `golden/` directory is one too) or a file
    # in a `golden/` directory. Anything else a run leaves behind is a `[TREE]` red, not a recording,
    # and is deliberately not carried: fetching it would let a tree look tested by a file the test
    # wrote. `GOLDENS_STATE` separates "the run rewrote none" from "the list could not be read": both
    # would otherwise arrive as `GOLDENS_COUNT=0`. The AST record is excluded because the stage above
    # owns it (`-UpdateGolden` cannot record it, and two carriers would let the wrong copy win).
    $goldenMark = if ($UpdateGolden) {
        @'
gmarker=SCRATCH/golden-marker
rm -f "$gmarker"
touch "$gmarker" || echo '[camel-remote] could not mark the start of the plan: the goldens it rewrites cannot be listed afterwards'
'@.Replace('SCRATCH', $remoteScratch)
    } else { ':' }
    $goldenStage = if ($UpdateGolden) {
        @'
echo '__CAMEL_REMOTE_GOLDENS_BEGIN__'
gmarker=SCRATCH/golden-marker
glist=/tmp/camel-goldens.$$
gdecl=/tmp/camel-goldens-declared.$$
gjs=/tmp/camel-goldens-declared.$$.mjs
gstate=read
cat > "$gjs" <<'CAMEL_GOLDEN_DECLARED_JS'
import fs from 'node:fs'
import path from 'node:path'
import { pathToFileURL } from 'node:url'
const root = path.resolve(process.argv[2])
const { loadPlanTests } = await import(pathToFileURL(path.join(root, 'test/tools/run-tests.mjs')).href)
const plans = []
const walk = (dir) => {
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        if (e.name === 'results' || e.name === 'node_modules') continue
        const p = path.join(dir, e.name)
        if (e.isDirectory()) walk(p)
        else if (e.name.endsWith('.plan.toml')) plans.push(p)
    }
}
walk(path.join(root, 'test'))
const seen = new Set()
for (const plan of plans) {
    let tests = []
    try { tests = loadPlanTests(plan).tests } catch { continue }
    for (const t of tests) {
        if (t.kind !== 'snapshot' || typeof t.golden !== 'string') continue
        const rel = path.relative(root, path.resolve(path.dirname(plan), t.golden)).split(path.sep).join('/')
        if (!rel.startsWith('..') && !seen.has(rel)) { seen.add(rel); console.log(rel) }
    }
}
CAMEL_GOLDEN_DECLARED_JS
if ! node "$gjs" "$R" > "$gdecl" 2>/dev/null; then
    : > "$gdecl"
    echo '[camel-remote] the golden paths the plans declare could not be read on the host; only files in a golden/ directory are carried'
fi
rm -f "$gjs"
if [ ! -f "$gmarker" ]; then
    gstate=unmarked
elif ! find "$R" \( -path "$R/out" -o -path "$R/build" -o -path "$R/.git" -o -path "$R/test/results" -o -name node_modules \) -prune -o -type f -newer "$gmarker" -print0 > "$glist" 2>/dev/null; then
    gstate=unread
fi
if [ "$gstate" != read ]; then
    echo "[camel-remote] the goldens this run wrote could not be listed ($gstate); nothing was carried back"
fi
gcount=0
if [ "$gstate" = read ]; then
    while IFS= read -r -d '' gfull; do
        gpath=${gfull#"$R"/}
        # The AST record is the previous stage's, never this one's.
        if [ "$gpath" = 'test/plans/feat/parse/golden/ast_hashes.txt' ]; then continue; fi
        case "$gpath" in
            */golden/*) ;;
            *) grep -qxF -- "$gpath" "$gdecl" || continue ;;
        esac
        gcount=$((gcount + 1))
        echo "GOLDEN_PATH=$gpath"
        echo '__CAMEL_REMOTE_GOLDEN_BEGIN__'
        base64 "$gfull"
        echo '__CAMEL_REMOTE_GOLDEN_END__'
    done < "$glist"
fi
rm -f "$glist" "$gdecl"
echo "GOLDENS_COUNT=$gcount"
echo "GOLDENS_STATE=$gstate"
echo '__CAMEL_REMOTE_GOLDENS_END__'
'@.Replace('SCRATCH', $remoteScratch)
    } else { ':' }

    # One block per checker: a header naming it and the command it runs, the command's own stdout and
    # stderr verbatim, a line with the tail this script reads back, and a footer naming its exit code.
    # The console shows one line per checker and the run summarises them at the end; `checkfail` carries
    # the first deciding failure out of the stage, which the caller turns into the run's exit code.
    $checkBlocks = ''
    $slotCheckEntries = @()
    # The commit the run's change is measured from, resolved here where the base branch exists; a row
    # that reads the change names it with `{base}`.
    $checkBaseSha = ''
    if ($changedBaseRef) { $checkBaseSha = "$(& git -C $Path merge-base $changedBaseRef HEAD 2>$null)".Trim() }
    # A checker that compiles starts its own workers at a fixed width; nothing here takes a lock on
    # its behalf: a hold opened in this shell would be invisible to the process it was meant to
    # protect, and the run's slot is what bounds how many checkers are on the host at once.
    foreach ($checkName in $checkNames) {
        # The row was validated where the names were decided; the block generator refuses the same
        # case again, so a row without a script cannot reach the host text by any other path.
        $checkerSpec = $checkers[$checkName]
        # A `--changed` checker reads a diff, and a diff needs two different commits. When this
        # checkout's HEAD is already contained in the base it compares against (a lane that has
        # been merged once, or a checkout sitting on develop itself) that diff is empty forever, and
        # the checker's own `units=0` would then be a green that measured nothing -- the shape this
        # gate exists to remove. The base the host sees is useless for the question (the host's base
        # ref is the commit this run just pushed), so the question is asked here, on the caller's
        # checkout, before anything is transferred.
        if ($checkerSpec.changed -and $changedBaseRef) {
            $headSha = "$(& git -C $Path rev-parse HEAD 2>$null)".Trim()
            $baseSha = "$(& git -C $Path merge-base $changedBaseRef HEAD 2>$null)".Trim()
            if ($headSha -and $baseSha -and $headSha -eq $baseSha) {
                Write-Host ''
                Write-Host "[camel-remote] ${checkName}: the base and this tree are the same commit ($($headSha.Substring(0, 10))): there was no change to measure, so nothing was checked" -ForegroundColor Yellow
                Write-Host "[camel-remote] this checkout's HEAD is already in $changedBaseRef, so a diff against it is empty: the check can only pass by measuring nothing. Commit the change you want read (or read it against the commit it adds to) and run this again."
                Write-Host ''
                exit 2
            }
        }
        # The install is named rather than left to the default (this tree's out/latest): a Debug run
        # builds out/debug, and this check must measure the tag the run built and -NoBuild guarded.
        # A checker that compiles is handed the width the caller asked for, and it runs under this
        # run's own slot: the count of our processes on the host is the slots' business and not each
        # checker's. A checker that started outside a slot would be the one path where that count went
        # above it, every run, silently -- which is what `scripts/host-slots-guard.sh` refuses.
        # A `reportOnly` row's number is the checker's own `guard-count:` line, and the expression that
        # reduces it is built here rather than written in the table: the row names the line (`guard`,
        # defaulting to the script's name without its extension) and nothing else, so a checker that
        # changes its sentence cannot leave the gate reading a sentence that no longer exists. A
        # reading of a change carries its number as `guard-count-changed:` (the whole tree's line is
        # what the baseline reads, and printing it in that mode would be a number about another
        # population), so both shapes are read here and neither is guessed. The expression is
        # anchored at both ends, so `guard-count-raw:` and the `-changed-raw:` variant are other
        # lines and not this one, and a checker that printed no line at all yields no number -- which
        # the block reports as `unknown`, never as a zero this run did not measure.
        if ($checkerSpec.reportOnly) {
            $guardName = [string]$checkerSpec['guard']
            if (-not $guardName) { $guardName = [IO.Path]::GetFileNameWithoutExtension([string]$checkerSpec.script) }
            $checkerSpec['guard'] = $guardName
            $checkerSpec['findings'] = 's/^guard-count(-changed)?: {0} ([0-9]+)[[:space:]]*$/\2/p' -f ([regex]::Escape($guardName))
        }
        $checkBlock = Get-CamelCheckerBlock -Name $checkName -Spec $checkerSpec `
            -VerifyTag $verifyTag -Jobs $Jobs -RemoteScratch $remoteScratch -ChangedBase $checkBaseSha
        if ($checkerSpec.buildTree) { $slotCheckEntries += @{ name = $checkName; block = $checkBlock } } else { $checkBlocks += $checkBlock }
    }

    $slotCheckBlocks = Get-CamelSlotCheckBlocks -Blocks $slotCheckEntries -RemoteScratch $remoteScratch

    # --- the gpu observation -------------------------------------------------
    # The shape of a `reportOnly` entry, for a thing that is not a checker: the plan run's output is
    # captured, one machine-readable line is printed, and the exit code never reaches `checkfail`.
    # Three differences are the reading's own, and each is why the line can be trusted:
    #   * it is a plan run (`scripts/test.js`, on the caller's -Jobs, capped at eight) under this
    #     run's test slot -- it is a second plan run and not a reader of the first one, and a number
    #     taken while five other lanes are running plans is a different number;
    #   * `--tier all` rather than the caller's `-Tier`: `test/plans/gpu` is a directory, so it is read
    #     at a tier, and the default `fast` layer would leave out the slow cases this observation
    #     exists for (the header states this trap);
    #   * the reading is the runner's own [SUMMARY] reduced here, never a count of our own: `fail=`
    #     is its `fail:`, `red=` is the names its own `[FAIL]` lines print, and a run that printed no
    #     summary reads `unknown` because a zero nobody measured is the reading of a green run.
    # `awk` prints the failing tests' own block (the `[FAIL]` line and the indented detail under it)
    # and nothing about the tests that passed, because the line already counts those.
    $gpuBlock = ''
    if ($gpuWanted) {
        $gpuReadingFile = "$remoteScratch/$gpuObservationName.out"
        $gpuCompareFile = "$remoteScratch/$gpuObservationName-comparability.json"
        # A second plan run, under the same test slot the first one holds: the gpu observation asks
        # for eight at most (-Jobs can only narrow it: a gpu case is a pair of workers), even for a
        # promotion whose gating plan may ask for sixteen, and runs at that width. The width is
        # computed here because the command is also printed in the header, and two different asks
        # in those two places is how a reading starts lying about itself.
        $gpuJobs = [Math]::Min($Jobs, 8)
        # The back ends are the layer's: a case of a back end the layer reads is skipped here otherwise.
        $gpuBackends = if ($planBackends) { " --backends $planBackends" } else { '' }
        $shownGpu = "node scripts/test.js test/plans/gpu --jobs $gpuJobs --tier fast,slow$gpuBackends"
        $gpuBlock = @"

# --- the gpu layer: observed, never gating (see the header) -----------------
# Whether this host has a CUDA device is asked here, once, with the tool that already answers that
# question (`test/tools/have-cuda-device.mjs`, the same probe the gpu plans' own `skip_unless`
# asks), and it is asked before the sweep: on a host without one the sweep names a different red
# set every run, and comparing that with a recorded set would put a machine's noise in front of the
# code. The probe runs under this run's slot, like every other process this run starts.
echo '[camel-remote] --- $($gpuObservationName): node test/tools/have-cuda-device.mjs 0 ---'
gpu_probe_file='$remoteScratch/$gpuObservationName-device.out'
CAMEL_JOBS=1 "`$CAMEL_RUN" plan --lane "`${CAMEL_LANE:-}" --branch "`${CAMEL_BRANCH:-}" -- bash -c 'node test/tools/have-cuda-device.mjs 0' > "`$gpu_probe_file" 2>&1
gpu_probe_code=`$?
if [ "`$gpu_probe_code" -eq 0 ]; then
echo '[camel-remote] --- $($gpuObservationName): $shownGpu ---'
# Which cards this sweep's cases ask for: the ordinals `test/plans/gpu` names in `--devices` (a case
# that names none runs on the binary's default, card 0). The ordinals are what the cases see, so they
# are read in the same ordinal space the cases run in; a card this run never touched being busy says
# nothing about its reading, and that is why only these are read.
gpu_ordinals=`$(grep -rhoE '"--devices",[[:space:]]*"[0-9]+"' test/plans/gpu 2>/dev/null | grep -oE '[0-9]+' | sort -un | paste -sd, -)
[ -z "`$gpu_ordinals" ] && gpu_ordinals=0
# The window the sweep is about to run in: `loadClassOf` with those cards in it -- the same function
# the runner and the ratio gate judge a reading with, so a gpu reading and a timing are told apart by
# one rule and not two. The verdict travels as one line of JSON and the local side reads it; nothing
# here re-derives a verdict of its own.
node test/tools/load-comparable.mjs --ordinals "`$gpu_ordinals" > '$gpuCompareFile' 2>&1
gpu_compare_code=`$?
if [ "`$gpu_compare_code" -eq 0 ] && [ -s '$gpuCompareFile' ]; then
    echo "check=$($gpuObservationName)-comparability `$(cat '$gpuCompareFile') ordinals=`$gpu_ordinals"
else
    # Not read is not idle: the line says the window was not read, and the local side treats an
    # unread window like a missing figure rather than as an excuse for every red the sweep reports.
    echo "check=$($gpuObservationName)-comparability {\"comparable\":true,\"reason\":null,\"sentence\":\"the comparability of this window was not read (load-comparable.mjs exit `$gpu_compare_code)\",\"device\":{\"asked\":false,\"cards\":[],\"busy\":[],\"readError\":\"\"}} ordinals=`$gpu_ordinals"
fi
# The observation is a plan run like any other: `camel-run plan` opens it at the width asked for, and
# the cases run at that width from the first to the last. A run that took no reading exits 2, which
# is a reading that was not taken and not a red.
# The sweep's own clock starts here, because the checks stage's seconds carry it: a lane
# comparing that number with an earlier run's has to be able to see what the extra time was.
gpu_started_ns=`$(date +%s%N)
# A sweep that hangs is ended here and read as a reading that was not taken. Left unbounded it holds
# the host's disk, its cards and this run's own wrapper for as long as the queue in front of it is
# long, and the way it ends then is a killed run -- which reads as the run's own failure although
# every case the run was asked for had already passed.
timeout 1800 env CAMEL_JOBS=$gpuJobs "`$CAMEL_RUN" plan --lane "`${CAMEL_LANE:-}" --branch "`${CAMEL_BRANCH:-}" -- bash -c 'node scripts/test.js test/plans/gpu --jobs "`$CAMEL_JOBS" --tier fast,slow$gpuBackends' > '$gpuReadingFile' 2>&1
gpu_code=`$?
if [ "`$gpu_code" -eq 124 ]; then
    # Ended by the clock above: nothing was measured, and this observation says so instead of
    # borrowing the run's exit code for it.
    echo '[camel-remote] $($gpuObservationName): the sweep was ended after 1800 s without a reading, so the gpu layer was not read'
    echo "check=$($gpuObservationName) total=unknown pass=unknown fail=unknown skip=unknown refused=unknown red=[unknown] red_more=0 seconds=1800 state=nosummary mode=report"
elif [ "`$gpu_code" -eq 2 ]; then
    # The runner exits 2 when it took no reading: nothing started, or the transcript fell short of
    # the count. Neither is a red; this observation decides nothing, so it says it did not read and
    # goes.
    echo '[camel-remote] $($gpuObservationName): the runner took no reading (exit 2: nothing started, or the transcript fell short), so the gpu layer was not read'
    echo "check=$($gpuObservationName) total=unknown pass=unknown fail=unknown skip=unknown refused=unknown red=[unknown] red_more=0 seconds=0 state=noslot mode=report"
else
    gpu_ms=`$(( (`$(date +%s%N) - gpu_started_ns) / 1000000 ))
    gpu_seconds=`$(( gpu_ms / 1000 ))
    gpu_esc=`$(printf '\033')
    gpu_clean=`$(sed "s/`${gpu_esc}\[[0-9;]*m//g" '$gpuReadingFile')
    gpu_summary=`$(printf '%s\n' "`$gpu_clean" | grep -E '^\[SUMMARY\]' | head -n 1)
    if [ -n "`$gpu_summary" ]; then
        gpu_total=`$(printf '%s\n' "`$gpu_summary" | sed -nE 's/^\[SUMMARY\] total: ([0-9]+).*/\1/p')
        gpu_pass=`$(printf '%s\n' "`$gpu_summary" | sed -nE 's/.*, pass: ([0-9]+).*/\1/p')
        gpu_fail=`$(printf '%s\n' "`$gpu_summary" | sed -nE 's/.*, fail: ([0-9]+).*/\1/p')
        # The runner prints `skip:` and `known failures:` only when they are non-zero; an absent one
        # is a measured zero and not an unknown, so those two default to 0.
        gpu_skip=`$(printf '%s\n' "`$gpu_summary" | sed -nE 's/.*, skip: ([0-9]+).*/\1/p')
        gpu_skip=`${gpu_skip:-0}
        gpu_reds=`$(printf '%s\n' "`$gpu_clean" | sed -nE 's/^\[FAIL\] ([^ ]+).*/\1/p')
        gpu_nfail=`$(printf '%s\n' "`$gpu_reds" | grep -c . || true)
        # EVERY name, not the first twenty. A truncated list was read as the whole list by the
        # ratchet below, and that made 'no longer red ... can be trimmed' print for recorded names
        # that were red in the very same run. The count is in 'fail=';
        # 'red_more' now says how many names the line withheld, and it is 0. The awk prints each name
        # with an explicit format and the whole record, not with a bare format: a missing argument prints
        # nothing, which read as "no red names" while 'fail=' said sixteen. This text is a PowerShell
        # here-string, so a backtick followed by a letter is an escape ('n' is a line break) and every
        # dollar sign the host must see is escaped; a comment is not exempt from either, so it carries
        # neither.
        gpu_red=`$(printf '%s\n' "`$gpu_reds" | awk 'NR>1{printf ","} {printf "%s", `$0}')
        # The skipped names, so the local side can tell "not red because it passed" from "not red
        # because it did not run": only the first lets a recorded name go.
        gpu_skipped=`$(printf '%s\n' "`$gpu_clean" | sed -nE 's/^\[SKIP\] ([^ ]+).*/\1/p' | awk 'NR>1{printf ","} {printf "%s", `$0}')
        gpu_more=0
        # WHY each red is red, one `<name>|<reason>` per fail, so a recorded entry can be checked
        # against the reason it was recorded for and not only against its name. The reason is the
        # diagnostic's own code (`code=0x040001B0`) when the failure printed one -- that is the
        # language's own name for the diagnostic and it does not drift with the wording -- and the
        # assertion's own words otherwise. `-` says the reading carried neither.
        gpu_evidence=''
        # A case the machine refused -- no memory on the card, the device not there, the driver saying
        # the resource is busy -- did not run. It is not a red and not a pass, and the difference
        # matters: a red is a claim about the code and gets fixed, while a refusal is a claim about
        # the machine and gets rerun. The table is the driver's and the language's own names for that
        # refusal, and the case's own words travel with it, because "refused" alone does not say what
        # to free up. A case that merely mentions one of these words in a message it printed stays a
        # red only if nothing in its three files is the driver saying it.
        gpu_refused=''
        gpu_refused_names=''
        # The window's verdict, as the line above printed it: `"comparable":false` is a window in which
        # a timing figure says how this host scheduled the case. Read here and not re-derived, so the
        # gate and the runner judge a reading by one rule.
        gpu_window_busy=0
        if [ -s '$gpuCompareFile' ] && grep -q '"comparable":false' '$gpuCompareFile'; then
            gpu_window_busy=1
        fi
        # The failures whose reading is the window's and not the code's: named apart so the row can
        # say "not comparable in this window" instead of calling them red, and so the red set the
        # ratchet compares has only the cases a person can act on.
        gpu_incomparable=''
        gpu_incomparable_names=''
        for gpu_dir in `$(printf '%s\n' "`$gpu_clean" | sed -nE 's/^[[:space:]]*\[INFO\] full output: (\S+).*/\1/p'); do
            gpu_case=`$(basename "`$gpu_dir")
            # The three files are all written for a failing case and a diagnostic may land in any of
            # them: a refusal written to stdout, a Python assertion to stderr. ``resident_graph_transfers``
            # asserts `p.stderr` on a program whose refusal went to stdout, so its output.txt carries
            # the assertion and not the code -- reading only output.txt made it look like a red for a
            # different reason than the one recorded, which was this reading's own error.
            gpu_why=`$(grep -ohE 'code=0x[0-9A-Fa-f]{8}' "`$gpu_dir/output.txt" "`$gpu_dir/stdout.txt" "`$gpu_dir/stderr.txt" 2>/dev/null | head -n 1 | sed 's/^code=//')
            if [ -z "`$gpu_why" ]; then
                # The assertion's own words, kept as words: a run of whitespace -- a newline in the
                # middle of the sentence, the indent under it -- becomes one space, and nothing else
                # is rewritten. Quotes, colons and the `key=value` pairs stay, because folding
                # punctuation into dashes made the next key name read as the previous one's value:
                # `{"body":"host","body_fact":"","gpu":0}` collapsed to `body-host-body-fact-gpu-`,
                # and a night's readings said `body_fact` was `gpu`. Cut to 80 characters: the
                # sentence's own words name what the case is about, and the reason has to stay short
                # enough for the one line the evidence record travels on. A `;` separates cases on
                # that line, so it becomes a space here rather than splitting one reason in two.
                gpu_why=`$(grep -ohE 'AssertionError: .*' "`$gpu_dir/output.txt" "`$gpu_dir/stdout.txt" "`$gpu_dir/stderr.txt" 2>/dev/null | head -n 1 |
                    sed -e 's/^AssertionError: *//' -e 's/[[:space:]]\{1,\}/ /g' -e 's/;/ /g' -e 's/^ //' -e 's/ *$//' | cut -c1-80)
            fi
            # A plan-level exact-output assertion prints neither a code nor an assertion, so the two
            # sides of its comparison are read from the test's own record: `meta.json` carries
            # `expect_stdout_exact differs: ... expected "...", got "..."` JSON-escaped onto one line.
            # Only the FIRST line of each side is kept -- that is where an outlined count moves, and a
            # window from the middle of a long output names nothing -- and the pair is the reason, so a
            # red that starts differing elsewhere is news. The arrow is `->` and not a character: this
            # string travels back to PowerShell (see the local side's `-evidence` parse) and is
            # compared byte for byte, so a byte an encoding may rewrite would turn every one of these
            # into "recorded for another reason" for good, which is silent rather than loud.
            if [ -z "`$gpu_why" ]; then
                gpu_diff=`$(grep -o 'differs: .*' "`$gpu_dir/meta.json" 2>/dev/null | head -n 1)
                gpu_exp=`$(printf '%s' "`$gpu_diff" | sed -nE 's/.*expected \\"([^\\]*).*/\1/p' |
                    sed -e 's/[^A-Za-z0-9]\{1,\}/-/g' -e 's/^-*//' | cut -c1-24)
                gpu_act=`$(printf '%s' "`$gpu_diff" | sed -nE 's/.*got \\"([^\\]*).*/\1/p' |
                    sed -e 's/[^A-Za-z0-9]\{1,\}/-/g' -e 's/^-*//' | cut -c1-24)
                if [ -n "`$gpu_exp" ] && [ -n "`$gpu_act" ]; then
                    gpu_why="exact-output-diff:`$gpu_exp->`$gpu_act"
                fi
            fi
            [ -z "`$gpu_why" ] && gpu_why=-
            gpu_evidence="`$gpu_evidence`$gpu_case|`$gpu_why;"
            # The refusal, if these three files carry one. `head -n 1` keeps the first thing the
            # driver said, which names the resource; the rest of its message is the same sentence.
            # `GpuScopeUnsupported` is in the table because it is the language's own name for a scope
            # this machine cannot run: the case never got to the card, so it did not run -- reading it
            # as a red would put a host without a usable `#gpu` path in front of a person as code.
            gpu_refusal=`$(grep -ohE 'RuntimeDiag::DeviceUnavailable|GpuScopeUnsupported|cudaError[A-Za-z]+|CUDA_ERROR_[A-Z_]+|out of memory|insufficient memory|device busy' "`$gpu_dir/output.txt" "`$gpu_dir/stdout.txt" "`$gpu_dir/stderr.txt" 2>/dev/null | head -n 1)
            if [ -n "`$gpu_refusal" ]; then
                gpu_refused="`$gpu_refused`$gpu_case|`$gpu_refusal;"
                gpu_refused_names="`$gpu_refused_names`$gpu_case,"
            fi
            # A case whose failure is its own timing margin -- the runner's `below the 4x margin`
            # sentence -- is a reading of how this host scheduled it, not of the code. The runner
            # already keeps those out of the red set, but it judges the load alone; this observation's
            # window is judged with the cards in it too, and a card another process held makes the
            # same figure unreadable. So the case is neither red nor a pass here. The record is the
            # runner's own `meta.json` and its own `failures` array, not a figure counted here: the
            # margin has to be its only failure, because a case that also failed an assertion failed
            # it whatever the window was.
            gpu_margin=0
            if [ "`$gpu_window_busy" = 1 ] && [ -f "`$gpu_dir/meta.json" ]; then
                # `meta.json` is pretty-printed by the runner (`JSON.stringify(.., null, 2)`), so the
                # failures are read as the block between `"failures": [` and its closing `]`: one
                # entry per line, exactly as the record writes them.
                gpu_fail_n=`$(awk '
                    /^[[:space:]]*"failures": \[/ { on = (/\]/) ? 0 : 1; next }
                    on && /^[[:space:]]*\][,]?[[:space:]]*$/ { on = 0; next }
                    on && /^[[:space:]]*"/ { n++ }
                    END { print n + 0 }' "`$gpu_dir/meta.json" 2>/dev/null)
                gpu_margin_n=`$(grep -cE 'below the 4x margin|no CPU reading to judge the margin' "`$gpu_dir/meta.json" 2>/dev/null || true)
                case "`$gpu_fail_n" in ''|*[!0-9]*) gpu_fail_n=0 ;; esac
                case "`$gpu_margin_n" in ''|*[!0-9]*) gpu_margin_n=0 ;; esac
                # The margin has to be *every* failure the record names: a case that also failed an
                # assertion failed it whatever the window was, and a real failure wins.
                if [ "`$gpu_fail_n" -ge 1 ] && [ "`$gpu_margin_n" -eq "`$gpu_fail_n" ]; then
                    gpu_margin=1
                fi
            fi
            if [ "`$gpu_margin" = 1 ]; then
                gpu_incomparable="`$gpu_incomparable`$gpu_case;"
                gpu_incomparable_names="`$gpu_incomparable_names`$gpu_case,"
            fi
        done
        # What is left of the red set after the refusals and the unreadable windows are taken out is
        # what gets judged and ratcheted. `fail=` stays the runner's own count -- the cases that failed
        # -- so a reader can see both numbers and tell "eleven failed" from "eleven were judged red".
        gpu_refused_count=0
        if [ -n "`$gpu_refused_names" ]; then
            gpu_refused_count=`$(printf '%s' "`$gpu_refused_names" | tr ',' '\n' | grep -c . || true)
        fi
        if [ -n "`$gpu_refused_names`$gpu_incomparable_names" ]; then
            gpu_kept=''
            for gpu_name in `$(printf '%s' "`$gpu_red" | tr ',' '\n'); do
                case ",`$gpu_refused_names`$gpu_incomparable_names" in
                    *",`$gpu_name,"*) ;;
                    *) gpu_kept="`$gpu_kept`$gpu_name," ;;
                esac
            done
            gpu_red=`$(printf '%s' "`$gpu_kept" | sed 's/,$//')
        fi
        gpu_state=read
        if [ "`${gpu_nfail:-0}" -gt 0 ]; then
            printf '%s\n' "`$gpu_clean" | awk '/^\[FAIL\]/ {p=1} p && /^\[/ && !/^\[FAIL\]/ {p=0} p'
        fi
    else
        # No summary line: the runner refused before it measured anything (a target it could not
        # resolve, an install it could not start). Its tail is the reason, so the reason travels
        # instead of a zero this run did not measure.
        printf '%s\n' "`$gpu_clean" | tail -n 20
        gpu_total=unknown; gpu_pass=unknown; gpu_fail=unknown; gpu_skip=unknown
        gpu_red=unknown; gpu_more=0; gpu_state=nosummary
        gpu_skipped=''
        gpu_refused=''
        gpu_refused_count=0
        # Symmetric with the refusal list: a run that read nothing named no unreadable case either,
        # and both lines below read these under `set -u`.
        gpu_incomparable=''
        # No reading, so no reasons either; set, because the evidence line below reads it under set -u.
        gpu_evidence=''
    fi
    rm -f '$gpuReadingFile'
    # ``state`` is what the local side ratchets on: ``read`` is a reading, the other two are "the layer
    # was not read" (a busy host, a runner that said nothing), which is never turned into a red.
    echo "check=$($gpuObservationName) total=`${gpu_total:-unknown} pass=`${gpu_pass:-unknown} fail=`${gpu_fail:-unknown} skip=`${gpu_skip:-unknown} refused=`${gpu_refused_count:-0} red=[`${gpu_red}] red_more=`${gpu_more:-0} seconds=`${gpu_seconds:-0} state=`${gpu_state:-read} mode=report"
    # The reading says which cases are red; this line says why each one is. It is a second line on
    # purpose: the shape of the `check=` line above is what every lane and the tools' own tests read,
    # and a recorded entry can be checked against its reason without changing that shape.
    if [ -n "`$gpu_evidence" ]; then
        echo "check=$($gpuObservationName)-evidence [`${gpu_evidence%;}]"
    fi
    # The cases the machine refused, with the driver's or the language's own words: neither red nor
    # green, and named here so "eleven failed" does not read as "eleven were judged red".
    if [ -n "`$gpu_refused" ]; then
        echo "check=$($gpuObservationName)-refused [`${gpu_refused%;}]"
    fi
    # And the cases whose red was their own timing margin in a window this run cannot read. Separate
    # from the refusals because the three answers are different: "the machine refused it", "the window
    # cannot read its timing" and "the code is wrong".
    if [ -n "`$gpu_incomparable" ]; then
        echo "check=$($gpuObservationName)-incomparable [`${gpu_incomparable%;}]"
    fi
    echo "check=$($gpuObservationName)-skipped [`${gpu_skipped}]"
    echo "[camel-remote] --- $($gpuObservationName): exit `$gpu_code ---"
fi
else
    # Two different things can make the probe exit non-zero, and they must not read the same: the
    # probe answering "no usable device here" is a fact about the machine, while a probe that never
    # started (the runner took no reading) is a reading that was not taken. The probe's own sentence
    # is what tells them apart -- and it is also what keeps "no driver", "no visible device" and
    # "the device is held by another process" apart, because a single sentence written here would
    # flatten those three into one.
    gpu_probe_why=`$(grep -v -e '^[[:space:]]*`$' -e '^\[camel' "`$gpu_probe_file" | tail -n 1 | cut -c1-300)
    [ -z "`$gpu_probe_why" ] && gpu_probe_why="the CUDA probe exited `$gpu_probe_code and printed nothing"
    if grep -qE 'tiles:available\(\)|cannot run ' "`$gpu_probe_file"; then
        # The probe answered: this host has no usable device, so there is no layer to observe.
        echo "[camel-remote] $($gpuObservationName): not applicable on this host (no CUDA device), so nothing was swept: `$gpu_probe_why"
        echo "__CAMEL_REMOTE_GPU_NOT_APPLICABLE__ `$gpu_probe_why"
        echo "check=$($gpuObservationName) total=0 pass=0 fail=0 skip=0 refused=0 red=[] red_more=0 seconds=0 state=not-applicable mode=report"
    else
        # The probe was never run: that is not the host saying it has no device.
        echo "[camel-remote] $($gpuObservationName): the CUDA probe never ran (exit `$gpu_probe_code), so the gpu layer was not read: `$gpu_probe_why"
        echo "check=$($gpuObservationName) total=unknown pass=unknown fail=unknown skip=unknown refused=unknown red=[unknown] red_more=0 seconds=0 state=noslot mode=report"
    fi
    echo "[camel-remote] --- $($gpuObservationName): exit 0 ---"
fi
rm -f "`$gpu_probe_file"
"@
    }

    # Housekeeping first: a checkout whose local worktree is gone is only disk, and this run needs
    # room to build. Which ones are gone was decided on the workstation, in camel-remote-live.ps1;
    # this half adds the one check only the host can make -- that nothing is using the checkout --
    # and does nothing at all when the workstation could not read its worktree list.
    #
    # Three conditions, and a checkout is removed only when all three hold:
    #   (a) the workstation's `git worktree list` answered and does not name it (trusted=1);
    #   (b) no directory with that name exists beside its worktrees (also trusted=1:
    #       camel-remote-live.ps1 folds the filesystem reading into that one flag);
    #   (c) nothing on the host is using it: its own per-checkout lock is free, no process's cwd or
    #       executable lies inside it, and nothing in it changed in the last ten minutes.
    # Anything else keeps the checkout and prints why. A failed reading is never read as "gone": the
    # cost of keeping a dead checkout is disk, and the cost of the opposite is somebody's whole run.
    #
    # (c)'s "no process inside" is one snapshot of /proc per sweep, not two `readlink` forks per host
    # process per candidate directory. On a loaded host (32 cores, 1 m load 15, 1750 host
    # processes): one candidate cost 7.0 s, so the 40-candidate sweep this guard runs in spent four
    # to five minutes there, its cost rose with every process anybody else started, and by the last
    # candidate the reading judging it was minutes old. The snapshot is taken at the first candidate
    # that needs it and ages as the sweep goes; what protects a run that entered a checkout after the
    # snapshot was taken is not this reading but the lock the removal below takes again.
    #
    # A single-quoted here-string: the shell's `$` must reach the host verbatim, and this fragment is
    # also what internal/tools/camel-remote-cleanup.test.ps1 extracts and runs.
    $cleanupGuard = @'
# --- host cleanup guard: extracted and run by internal/tools/camel-remote-cleanup.test.ps1 ---
# The one /proc reading (c2) judges every candidate by, taken once per sweep. Two passes, both
# fork-free after the single `ls`: keep only the links whose target is under this sweep's root --
# a handful out of thousands -- and then answer each candidate from that short list.
# `proc_hits` is (pid directory, link name, target) in the order `ls` printed them, which is what
# keeps the process a candidate names identical to the one the per-process loop named.
proc_hits=()
proc_snapshot_ms=''
proc_snapshot_lines=0
proc_snapshot_age_ms=''
proc_used_by=''
proc_snapshot_take() {
    local root="$1" listing line path target total=0
    if [ -n "$proc_snapshot_ms" ]; then return 0; fi
    proc_snapshot_ms=$(date +%s%N)
    # No `|| listing=''` here: `ls` exits 2 when any one of the several thousand operands vanished
    # between the glob and the read, which happens on every run and says nothing about the rest. What
    # it printed is the listing, and only a listing with no lines at all is a reading that failed --
    # `proc_snapshot_lines` is how (c2) tells those apart, because "I could not read" and "nothing is
    # using it" are not the same answer.
    listing=$(LC_ALL=C ls -l /proc/[0-9]*/cwd /proc/[0-9]*/exe 2>/dev/null)
    while IFS= read -r line; do
        [ -n "$line" ] || continue
        total=$((total + 1))
        case "$line" in *' -> '*) ;; *) continue;; esac
        target=${line##* -> }
        path=${line% -> *}
        path=${path##* }
        case "$target" in "$root"/*) proc_hits+=("${path%/*}" "${path##*/}" "$target");; esac
    done <<< "$listing"
    proc_snapshot_lines=$total
}
proc_hit_for() {
    local dd="$1" i
    proc_used_by=''
    for ((i = 0; i < ${#proc_hits[@]}; i += 3)); do
        case "${proc_hits[i + 2]}" in
            "$dd"|"$dd"/*) proc_used_by="${proc_hits[i]} ${proc_hits[i + 1]}=${proc_hits[i + 2]}"; return 0;;
        esac
    done
    return 1
}
cleanup_host_checkouts() {
    local root="$1"
    local logroot="$root/.records"
    local live="$2"
    local trusted="$3"
    local skip="$4"
    reclaimed=0
    # The snapshot belongs to one sweep. It is reset here and not only initialized at the top of the
    # fragment: a caller that runs two sweeps (every test of this guard does) must not have the
    # second one judged by the first one's minutes-old reading.
    proc_hits=()
    proc_snapshot_ms=''
    proc_snapshot_lines=0
    proc_snapshot_age_ms=''
    if [ "$trusted" != 1 ]; then
        echo '[camel-remote] not removing host checkouts this run: the workstation could not say which worktrees exist, and a failed reading is not an empty one'
        return 0
    fi
    local d dd n key lockf
    for d in "$root"/*/; do
        [ -d "$d" ] || continue
        dd="${d%/}"
        n=$(basename "$dd")
        case "$n" in "$skip"|bin) continue;; esac
        # The runner's scratch root lives next to the checkouts and is regenerated every run:
        # removing it here is not a cleanup, and it would invalidate the cached size measurement.
        case "$n" in *-test-tmp) continue;; esac
        # The cleanup root and the creation records are this mechanism's own bookkeeping, not
        # checkouts: `tmp/` holds per-run directories that only `camel-cleanup.sh` may remove, and
        # `.records/` is the bookkeeping this sweep itself reads. A sweep that walked into either
        # would delete the record it judges by (and `tmp/` has no HEAD/objects, so nothing else
        # would stop it).
        case "$n" in tmp|.records) continue;; esac
        # A bare repository is not a checkout: HEAD and objects sit at its top level, and removing it
        # would take the staging remote every lane pushes through.
        if [ -f "$dd/HEAD" ] && [ -d "$dd/objects" ]; then continue; fi
        # (a)+(b) the workstation's readings, which are only worth acting on when they answered.
        case " $live " in *" $n "*) continue;; esac
        # (c1) The run's own lock. Every checkout this script creates is created while its holder has
        # the lock open, so a free lock means no run is inside this one -- which also covers a
        # worktree created a second after this run read its list, the case a snapshot cannot see.
        key=$(printf '%s' "$dd" | cksum | cut -d' ' -f1)
        lockf="/tmp/camel-tree-$key.lock"
        if ! flock -n "$lockf" true 2>/dev/null; then
            echo "[camel-remote] keeping host checkout $n: a run holds its lock (or its lock file cannot be opened)"
            continue
        fi
        # (c2) A build, a test, or a person inside it. The executable matters as much as the
        # directory: a plan runs out/latest/bin/camel from a checkout whose cwd can be elsewhere.
        #
        # Judged from the sweep's one snapshot, not from two forks per process per candidate (see
        # the note above the function). `ls -l` resolves every /proc/<pid>/cwd and
        # /proc/<pid>/exe in a single process -- 3544 links in 88 ms on the host above, against
        # 7.0 s for one candidate's per-process loop -- prints a line per link even when the link
        # cannot be read, with no target, which is the same "cannot see it" that a failed
        # `readlink` produced and never a match; and it sorts by name, so the process named here is
        # the one the per-process loop named: `cwd` before `exe`, then pids in spelling order.
        proc_snapshot_take "$root"
        # The one answer here that the per-process loop gave differently: when the reading failed
        # outright, that loop found no match and this guard said "not busy". A reading that could
        # not be taken is not an empty one, so it keeps the checkout and says so.
        if [ "$proc_snapshot_lines" = 0 ]; then
            echo "[camel-remote] keeping host checkout $n: the host's process list could not be read, so this sweep cannot say nothing is using it"
            continue
        fi
        if proc_hit_for "$dd"; then
            echo "[camel-remote] keeping host checkout $n: a process is using it ($proc_used_by)"
            continue
        fi
        # (c3) Something in it changed within ten minutes: a run that has just handed over, or one
        # that died half-written. Ten minutes costs nothing; a wrong delete costs a whole run.
        if [ -n "$(find "$dd" -maxdepth 3 -mmin -10 -print -quit 2>/dev/null)" ]; then
            echo "[camel-remote] keeping host checkout $n: a file in it changed in the last 10 minutes"
            continue
        fi
        # (d) The creation record; everything above is a guess about whether anyone is using this,
        # and a guess is what deleted a live checkout and the shared bare. A run writes
        # `~/camel-work/.records/<name>` when it creates (or takes over) a checkout, and this sweep
        # removes only what carries one. A directory without a record is not this sweep's to delete,
        # however idle it looks: it is named and left, and `-Clean` is the explicit way to reclaim it.
        if [ ! -f "$root/.records/$n" ]; then
            echo "[camel-remote] keeping host checkout $n: no creation record ($root/.records/$n); run -Clean on its worktree when you know it is done"
            continue
        fi
        # Measured before the removal, because after it there is nothing left to measure: the
        # record this sweep leaves is for the question "who removed that tree, and what did the
        # four readings say when it happened".
        dup=$(du -sh "$dd" 2>/dev/null | cut -f1)
        newest=$(find "$dd" -maxdepth 3 -printf '%T@\n' 2>/dev/null | sort -n | tail -1 | cut -d. -f1)
        [ -n "$newest" ] || newest=$(date +%s)
        quiet_s=$(( $(date +%s) - newest ))
        # The number that goes in the record is measured here, a moment before the removal, and not
        # taken from the decision above: "no process was found when the candidate was judged" and
        # "no process points at it now" are two readings, and the record is for the second one.
        cwd_now=$(ls -l /proc/[0-9]*/cwd 2>/dev/null | grep -c -F -e " -> $dd" -e " -> $dd/")
        [ -n "$cwd_now" ] || cwd_now='unknown (the process list could not be read)'
        # The lock is taken again for the removal itself: a run that grabbed it in the last
        # millisecond must not have its checkout disappear underneath it.
        if flock -n "$lockf" rm -rf "$dd" 2>/dev/null; then
            reclaimed=1
            rm -f "$root/.records/$n"
            echo "[camel-remote] removing host checkout $n, its worktree is gone"
            # The console says a tree went; this says which run watched it go and on what reading.
            # Appended, never rewritten: two removals are two lines. The run id is `unknown` and
            # says why -- the sweep runs on the host and nothing exports the id into it; the lane
            # is exported (`CAMEL_LANE`) and falls back to `unknown` the same way.
            printf '%s\t%s\trun=%s lane=%s\ttree=%s\tsize_before=%s\treadings: record=%s lock=%s cwd_processes=%s last_change=%ss\n' \
                "$(date -Iseconds)" "$(uname -n)" "${CAMEL_RUN_ID:-unknown (not exported into the cleanup sweep)}" "${CAMEL_LANE:-unknown}" \
                "$n" "${dup:-unknown}" "yes" "FREE" "${cwd_now:-unknown}" "$quiet_s" >> "$logroot/cleanup.log"
        else
            echo "[camel-remote] keeping host checkout $n: a run took its lock while it was being removed"
        fi
    done
    # How old (c2)'s reading was when the last candidate was judged by it. A snapshot that decides
    # every candidate in a sweep has to say how stale it got; this is that number, and
    # camel-remote-cleanup-sweep-cost.test.ps1 is what reads it.
    if [ -n "$proc_snapshot_ms" ]; then
        proc_snapshot_age_ms=$(( ($(date +%s%N) - proc_snapshot_ms) / 1000000 ))
    fi
}
# --- checkouts no run has touched for six hours, and only when the disk is short ---
# The sweep above removes what the workstation says is gone: a checkout whose worktree it no longer
# lists. It cannot remove a checkout somebody still has a worktree for, and on a full host those are most
# of the space -- a lane's build is a few gigabytes, it is wanted for one item, and after that nothing
# asks for it again until the lane's next run rebuilds it from the same sources.
#
# So a second pass, asking a different question: not "does the workstation still list this" but "has any
# run touched it for six hours". It runs only when the free space is under the guard's threshold, so a
# host with room keeps every checkout it has, and it takes the same lock, process and record readings the
# sweep takes. The idle period is longer than the sweep's ten minutes because those measure different
# things: ten minutes is a run that is still writing, six hours is a session nobody has come back to.
#
# What it never removes: this run's own checkout, the staging bare, the cleanup root and its records, the
# runner's scratch beside the checkouts, anything a run holds the lock of or is working inside, and any
# checkout whose name begins `merge-seat-` -- a seat serves a batch of other people's merges, and an idle
# seat is waiting for its next one rather than done. A directory without a creation record is not this
# mechanism's to remove, the same rule as (d) above.
#
# The record is one line per removal in the same `cleanup.log` the sweep writes, so the question "who
# removed that tree, and what did the readings say when it went" has one answer whatever removed it.
reclaim_idle_checkouts() {
    local root="$1"
    local logroot="$root/.records"
    local grace_minutes="$2"
    local own="$3"
    local dry="$4"
    local d dd n key lockf du_mb total=0 count=0
    proc_hits=()
    proc_snapshot_ms=''
    proc_snapshot_lines=0
    for d in "$root"/*/; do
        [ -d "$d" ] || continue
        dd="${d%/}"
        n=$(basename "$dd")
        case "$n" in "$own"|bin|tmp|.records) continue;; esac
        case "$n" in *-test-tmp) continue;; esac
        case "$n" in merge-seat-*) continue;; esac
        if [ -f "$dd/HEAD" ] && [ -d "$dd/objects" ]; then continue; fi
        if [ ! -f "$root/.records/$n" ]; then continue; fi
        if [ -n "$(find "$dd" -maxdepth 3 -mmin "-$grace_minutes" -print -quit 2>/dev/null)" ]; then continue; fi
        key=$(printf %s "$dd" | cksum | cut -d" " -f1)
        lockf="/tmp/camel-tree-$key.lock"
        if ! flock -n "$lockf" true 2>/dev/null; then
            echo "[camel-remote] keeping host checkout $n: a run holds its lock"
            continue
        fi
        proc_snapshot_take "$root"
        if [ "$proc_snapshot_lines" = 0 ]; then
            echo "[camel-remote] keeping host checkout $n: the host's process list could not be read, so this pass cannot say nothing is using it"
            continue
        fi
        if proc_hit_for "$dd"; then
            echo "[camel-remote] keeping host checkout $n: a process is using it ($proc_used_by)"
            continue
        fi
        du_mb=$(du -sm "$dd" 2>/dev/null | cut -f1)
        case "$du_mb" in ''|*[!0-9]*) du_mb=0;; esac
        if [ "$dry" = True ]; then
            echo "[camel-remote] would remove host checkout $n: no run has used it for $((grace_minutes / 60)) h, ${du_mb} MB"
            total=$((total + du_mb))
            count=$((count + 1))
            continue
        fi
        if flock -n "$lockf" rm -rf "$dd" 2>/dev/null; then
            reclaimed=1
            rm -f "$root/.records/$n"
            total=$((total + du_mb))
            count=$((count + 1))
            echo "[camel-remote] removing host checkout $n: no run has used it for $((grace_minutes / 60)) h, ${du_mb} MB"
            printf "%s\t%s\trun=%s lane=%s\ttree=%s\tsize_before=%s MB\treadings: record=yes lock=FREE processes=0 idle_minutes=%s\n" \
                "$(date -Iseconds)" "$(uname -n)" "${CAMEL_RUN_ID:-unknown}" "${CAMEL_LANE:-unknown}" \
                "$n" "$du_mb" "$grace_minutes" >> "$logroot/cleanup.log"
        else
            echo "[camel-remote] keeping host checkout $n: a run took its lock while it was being removed"
        fi
    done
    if [ "$dry" = True ]; then
        echo "[camel-remote] -DryRun: would reclaim $count tree(s), $total MB; nothing was removed"
    else
        echo "[camel-remote] reclaimed $count tree(s), $total MB"
    fi
}
# --- staging refs follow the branches that exist here ---
# A run pushes the branch it stages into the bare and leaves that ref behind, so the next run of
# the same branch pushes eleven objects instead of four thousand (measured on one branch: 11 in
# 0.9 s against 4438 in 2.0 s). Nothing else ever removed them, so every branch that ever ran keeps
# one: the bare goes on advertising commits nobody can reach, one ref per branch, for good.
#
# The keep list is the workstation's own `refs/heads`, read once per run before the push, plus the
# commit-named refs a run stages for a commit rather than for a branch (`camel-sha-*` for a detached
# run, `camel-baseline-*` for a baseline checkout): those never had a branch, a seat that needs one
# asks for it again, and dropping them would make the next baseline push its whole history to get
# one back. They are counted in the line below, so what the sweep declined to look at is visible in
# every run's output and not only in this comment.
#
# A ref written inside the grace period is left alone even when its name is unknown here: a seat's
# merge pushes `seat/<...>` from a detached tree (so it has no local branch either) and then fetches
# it back, and a full merge with its build and its suite can run for most of an hour. Six hours is
# the wide side of that, and a dead ref waiting six hours to be reaped costs nothing it was not
# already costing -- which is the same trade as (c3) on the checkouts above, only longer.
#
# `ok != 1` removes nothing at all: a branch list that could not be read is not a list of no
# branches, and "delete every ref in the shared bare" is what acting on it would do.
# --- this run's scratch refs: the run's own, and the ones a killed run left ---
# A run stages its commit under `refs/camel-scratch/<run id>` and deletes that ref when it ends. A run
# that is killed -- Ctrl-C, a dead connection, a cancelled job -- never reaches that line, so its ref
# stays: it names no branch, nothing reads it after the host has checked its commit out, and it only
# keeps that commit advertised in a bare every run talks to. They are swept here, by age, at the start
# of every run: a day back, never the one this run is about to write, and never by name. A ref whose
# age cannot be read is kept and named, because "could not tell" is not "old".
cleanup_camel_scratch() {
    local bare="$1"
    local grace_minutes="${2:-1440}"
    local own="$3"
    local name loose age now cutoff kept=0 removed=0
    now=$(date +%s)
    cutoff=$((now - grace_minutes * 60))
    for name in $(git -C "$bare" for-each-ref --format='%(refname:lstrip=2)' refs/camel-scratch/ 2>/dev/null); do
        if [ "$name" = "$own" ]; then
            kept=$((kept + 1))
            continue
        fi
        loose="$bare/refs/camel-scratch/$name"
        if [ -f "$loose" ]; then
            age=$(stat -c %Y "$loose" 2>/dev/null)
            if [ -z "$age" ]; then
                echo "[camel-remote] keeping scratch ref refs/camel-scratch/$name: its age could not be read"
                kept=$((kept + 1))
                continue
            fi
            if [ "$age" -gt "$cutoff" ]; then
                kept=$((kept + 1))
                continue
            fi
        else
            kept=$((kept + 1))
            continue
        fi
        if git -C "$bare" update-ref -d "refs/camel-scratch/$name" 2>/dev/null; then
            removed=$((removed + 1))
            echo "[camel-remote] removed scratch ref refs/camel-scratch/$name: more than $((grace_minutes / 60)) h old, and no run of that id is running"
        else
            echo "[camel-remote] could not remove scratch ref refs/camel-scratch/$name"
        fi
    done
    echo "[camel-remote] scratch refs: kept $kept, removed $removed"
}
# --- old scratch directories under /tmp: a run's own goes with the run ---
# A run removes `/tmp/camel-remote-<tree>-<run>`, with its `-phases` sibling, on the normal path, when
# it is cancelled, and when the watchdog ends it; one killed outright (or one whose host was
# restarted) leaves its directory behind. The sweep takes those and only those: this account's
# directory, its run no longer holding any checkout lock, and nothing written in it for a day. A
# directory a run still holds is left and named; another account's is never touched or named.
cleanup_remote_scratch() {
    local grace_minutes="${1:-1440}"
    local dry="${2:-False}"
    local root="${3:-/tmp}"
    local me now cutoff live='' lockf rec dir own when base rest pid ts rid alive doomed=() total
    me=$(id -un)
    now=$(date +%s)
    cutoff=$((now - grace_minutes * 60))
    for lockf in /tmp/camel-tree-*.lock; do
        [ -f "$lockf" ] || continue
        if ! flock -n "$lockf" true 2>/dev/null; then
            rec=$(head -n 1 "$lockf" 2>/dev/null)
            rid=$(printf '%s' "$rec" | sed -n 's/.* run=\([^ ]*\).*/\1/p')
            [ -n "$rid" ] && live="$live $rid "
        fi
    done
    for dir in "$root"/camel-remote-*; do
        [ -d "$dir" ] || continue
        [ "$(stat -c %U "$dir" 2>/dev/null)" = "$me" ] || continue
        when=$(stat -c %Y "$dir" 2>/dev/null)
        case "$when" in ''|*[!0-9]*) continue;; esac
        [ "$when" -le "$cutoff" ] || continue
        base=${dir##*/camel-remote-}
        ts=${base##*-}
        rest=${base%-*}
        case "$ts" in phases) ts=${rest##*-}; rest=${rest%-*} ;; esac
        pid=${rest##*-}
        case "$pid$ts" in ''|*[!0-9]*) continue;; esac
        rid="$pid-$ts"
        alive=0
        case "$live" in *" $rid "*) alive=1;; esac
        if [ "$alive" = 1 ]; then
            echo "[camel-remote] leaving old scratch $dir: its run still holds a checkout"
            continue
        fi
        doomed+=("$dir")
    done
    [ "${#doomed[@]}" -gt 0 ] || return 0
    total=$(du -sk -- "${doomed[@]}" 2>/dev/null | awk '{s += $1} END {print s + 0}')
    if [ "$dry" = True ]; then
        echo "[camel-remote] -DryRun: would remove ${#doomed[@]} old scratch director(ies) ($(( (total + 1023) / 1024 )) MB): their runs are gone, more than $((grace_minutes / 60)) h old"
    elif rm -rf -- "${doomed[@]}"; then
        echo "[camel-remote] removed ${#doomed[@]} old scratch director(ies) ($(( (total + 1023) / 1024 )) MB): their runs are gone, more than $((grace_minutes / 60)) h old"
    else
        echo "[camel-remote] could not remove every one of the ${#doomed[@]} old scratch director(ies) ($(( (total + 1023) / 1024 )) MB)"
    fi
}
cleanup_staging_refs() {
    local bare="$1"
    local keep="$2"
    local ok="$3"
    local grace_minutes="${4:-360}"
    staging_refs_total=0
    staging_refs_removed=0
    staging_refs_named=0
    if [ "$ok" != 1 ]; then
        echo '[camel-remote] not removing staging refs this run: the workstation could not say which branches exist, and a failed reading is not an empty one'
        return 0
    fi
    if ! git -C "$bare" rev-parse --git-dir >/dev/null 2>&1; then
        echo "[camel-remote] not removing staging refs this run: $bare is not a repository this run can read"
        return 0
    fi
    local name loose age now cutoff
    now=$(date +%s)
    cutoff=$((now - grace_minutes * 60))
    for name in $(git -C "$bare" for-each-ref --format='%(refname:lstrip=2)' refs/heads/ 2>/dev/null); do
        staging_refs_total=$((staging_refs_total + 1))
        case " $keep " in *" $name "*) continue;; esac
        case "$name" in camel-sha-*|camel-baseline-*) staging_refs_named=$((staging_refs_named + 1)); continue;; esac
        loose="$bare/refs/heads/$name"
        if [ -f "$loose" ]; then
            age=$(stat -c %Y "$loose" 2>/dev/null)
            if [ -z "$age" ]; then
                echo "[camel-remote] keeping staging ref refs/heads/$name: its age could not be read"
                continue
            fi
            if [ "$age" -gt "$cutoff" ]; then continue; fi
        fi
        if git -C "$bare" update-ref -d "refs/heads/$name" 2>/dev/null; then
            staging_refs_removed=$((staging_refs_removed + 1))
            echo "[camel-remote] removed staging ref refs/heads/$name: no local branch of that name"
        else
            echo "[camel-remote] could not remove staging ref refs/heads/$name"
        fi
    done
    echo "[camel-remote] staging refs: $staging_refs_total, removed $staging_refs_removed, kept $staging_refs_named commit-named"
}
# --- the run directories nothing points at, and the big files inside the ones that are pointed at ---
# `.readings` is the archive of what each run said: one directory per run, and on a host that runs all
# day it grows without limit -- tens of gigabytes of it are binary dumps, traces, core files and logs a
# single debugging session wrote once. Two rules, and the second is the careful one:
#
#   (a) a RUN DIRECTORY that no report and no archive points at, and whose contents nothing has written
#       for two days, is reclaimed whole. The retention is the one finished run records are judged by in
#       `internal/tools/reclaim-runs.sh` (`retention_days=2`, its line 24): those two lines are the only
#       places the number is written, and each names the other so the next reader can find both.
#       What counts as a point is a name in the preliminary report tree's readings map or in the archive
#       tree's evaluation results; both are read on the workstation, because the host has neither
#       checkout. If either of them could not be read, this rule does not run at all -- an unreadable map
#       is not an empty one, and "I could not find the reference" must never be read as "nothing refers
#       to it";
#   (b) inside a directory that IS pointed at, a file larger than a megabyte and older than the same two
#       days is reclaimed one by one. The small files stay: the csv, json, toml, txt and meta of a run
#       are the reading itself, and a directory worth keeping is not made worthless to save four
#       kilobytes.
#
# Age is asked of the FILES a run directory holds and never of a directory node: saving a reading into
# a directory refreshes that directory's mtime, and so does copying a run into another one, so a
# directory -- the unit itself or any directory under it -- reads "written now" for an archive days old.
# The first dry run against the real archive made this concrete: every one of eighty-four top-level
# directories and every nested run held a directory node whose mtime was the moment of the copy, so a
# `find -newermt` that matched any file type found "something new" in all of them and no directory was
# ever reclaimed, while 1524 files inside them were two days old by their own mtime.
#
# A run directory is recognised by the run id it is named after -- `<yyyymmdd>_<HHMMSS>_...` -- at any
# depth. `-Clean` saves a checkout's whole log tree, so one reading holds the run directories that were
# in it, and one of those is old long before the directory holding it. Judging each run directory by the
# age of the files it holds, deepest first, is what makes a nested old run readable: a young file in a
# subdirectory no longer hides it. Judging the top directory's whole subtree once -- what this did
# before -- reads "new" whenever anything below it was written recently, and reclaims nothing.
# The other spelling found in the tree, `<pid>-<yyyymmddHHMMSS>` (the id a checkout lock records), is
# NOT a unit of its own: it holds only the run's `late/` save, so removing it alone would tear a parent
# run's archive in half. It goes only when the run directory around it goes whole. A nested run directory
# inside a reading the map does name is kept for the same reason, even when its own files are old: it is
# part of that reading.
#
# A run's summary says whether it passed: no failed, crashed, timed-out or unrun test, and not capped.
# The summary sits near the front of even a very large plan-summary, so its head is enough; a missing,
# unreadable or incomplete summary is read as a failure and kept whole. The json parser is not assumed
# on the host; the fields are flat integers and one boolean in the summary block.
readings_is_success() {
    local unit="$1" f chunk fail crashed timedout notrun capped
    f="$unit/plan-summary.sent"
    [ -f "$f" ] || f="$unit/plan/summary.json"
    [ -f "$f" ] || return 1
    chunk=$(head -c 131072 -- "$f" 2>/dev/null) || return 1
    fail=$(printf '%s' "$chunk" | grep -o '"fail"[[:space:]]*:[[:space:]]*[0-9][0-9]*' | head -n 1 | sed 's/.*:[[:space:]]*//')
    crashed=$(printf '%s' "$chunk" | grep -o '"crashed"[[:space:]]*:[[:space:]]*[0-9][0-9]*' | head -n 1 | sed 's/.*:[[:space:]]*//')
    timedout=$(printf '%s' "$chunk" | grep -o '"timedOut"[[:space:]]*:[[:space:]]*[0-9][0-9]*' | head -n 1 | sed 's/.*:[[:space:]]*//')
    notrun=$(printf '%s' "$chunk" | grep -o '"notrun"[[:space:]]*:[[:space:]]*[0-9][0-9]*' | head -n 1 | sed 's/.*:[[:space:]]*//')
    capped=$(printf '%s' "$chunk" | grep -o '"capped"[[:space:]]*:[[:space:]]*true\|"capped"[[:space:]]*:[[:space:]]*false' | head -n 1 | sed 's/.*:[[:space:]]*//')
    [ "$fail" = 0 ] && [ "$crashed" = 0 ] && [ "$timedout" = 0 ] && [ "$notrun" = 0 ] && [ "$capped" != true ]
}

readings_keep_file() {
    case "$(basename -- "$1")" in
        plan-summary.sent|plan-summary.json|summary.json|where.txt|run.json) return 0;;
        *duration*|*timing*|*timings*|*.dur) return 0;;
    esac
    return 1
}

# The time a run's directory was last written: the newest file in it, or, while it holds no file yet, the
# directory's own time. A run makes its directory before it has anything to put there, and an empty
# directory read as time zero was the oldest thing in the archive -- the cap of another run took it.
readings_newest_write() {
    local newest
    newest=$(find "$1" -type f -printf '%T@\n' 2>/dev/null | sort -nr | head -n 1)
    [ -n "$newest" ] || newest=$(stat -c %Y -- "$1" 2>/dev/null)
    printf '%s\n' "${newest:-0}"
}

# A run's size and last-file time are recorded in `<run>.size` beside it, measured once when the run's
# directory is written (or the first time the cap meets an unrecorded older one). The cap and the usage
# figure add those small records; nothing walks a whole archive on a write. A sidecar is
# `<size_kib>\t<newest_file_epoch>`; the time is read from files only when that record is first made.
readings_record_size() {
    local unit="$1" stamp="${2:-}" sc size newest
    sc="$unit.size"
    size=$(du -sk -- "$unit" 2>/dev/null | awk '{print $1}')
    case "$size" in ''|*[!0-9]*) size=0;; esac
    if [ -n "$stamp" ]; then
        newest=$stamp
    else
        newest=$(readings_newest_write "$unit")
    fi
    printf '%s\t%s\n' "$size" "$newest" > "$sc" 2>/dev/null || true
    printf '%s\t%s\n' "$size" "$newest"
}

# Read one run's size record into READINGS_REC without a subshell. The cap reads thousands of records;
# a command substitution per run costs minutes on the build host, so loops call this and fall back to
# readings_unit_record only for a run that has no record yet.
readings_read_record() {
    local unit="$1" sc size newest
    sc="$unit.size"
    [ -f "$sc" ] || return 1
    IFS=$'\t' read -r size newest < "$sc" 2>/dev/null || true
    case "$size" in ''|*[!0-9]*) return 1;; esac
    READINGS_REC="$size"$'\t'"${newest:-0}"
}

readings_unit_record() {
    local unit="$1" dry="$2" size newest
    if readings_read_record "$unit"; then
        printf '%s\n' "$READINGS_REC"
        return 0
    fi
    if [ "$dry" = True ]; then
        size=$(du -sk -- "$unit" 2>/dev/null | awk '{print $1}')
        case "$size" in ''|*[!0-9]*) size=0;; esac
        newest=$(readings_newest_write "$unit")
        printf '%s\t%s\n' "$size" "$newest"
    else
        readings_record_size "$unit"
    fi
}

# Read a pack's record only when the pack carries the mark this change writes: the third column
# `packed=1` in `<run>.tar.gz.size`. A pack without it is an old whole-run pack; nothing is written
# beside it, its record (if any) is not trusted, and its size and age are measured now.
readings_pack_record() {
    local unit="$1" sc size newest mark rest
    sc="$unit.size"
    [ -f "$sc" ] || return 1
    IFS=$'\t' read -r size newest mark rest < "$sc" 2>/dev/null || true
    case "$size" in ''|*[!0-9]*) return 1;; esac
    [ "$mark" = packed=1 ] || return 1
    READINGS_REC="$size"$'\t'"${newest:-0}"
    return 0
}

# Complete a packed reading's directory step in one place: take the pack's lock (unless the caller
# already holds it), rename the directory to `.removing-<run>` if it is not named that yet, remove it,
# and only when that removal succeeded write the two removal-log lines and the success line. The three
# callers differ only in wording and in whether they already hold the lock:
#   a  the finish step for a directory already renamed `.removing-<run>` beside a marked pack; the
#      lock (fd 14) is taken here, and a held lock means another cap is working on the pack.
#   b  the finish step for a marked pack beside a complete `<run>` directory; the lock (fd 14) is
#      taken here too.
#   p  the pack chain, which made the pack and holds its lock (fd 13) across the write and verify;
#      the lock is already held, so it is not taken again.
# The lock is `/tmp/camel-pack-<cksum of the pack path>.lock`, the same file every writer of that pack
# uses. On a lock another cap holds, nothing is touched and the busy line is said. On any failure the
# pack and the directory are kept, no success is logged, and the fd is closed. On success the two logs
# are written (the pack is the reading), the success line is said, and the fd is closed. The fd is
# closed on every path, so a caller that passed a held lock must not close it again. `size` is the
# directory's KiB measure; empty means measure it here now (finish a/b), while the pack chain passes
# the size it already counted. `entries` is the verified entry count, used by the pack chain's lines
# only. Returns 0 when the directory is gone, 1 when another cap holds the lock, 2 on other failure.
readings_finish_pack() {
    local mode="$1" lock_fd="$2" held="$3" run="$4" pkg="$5" root="$6" size="$7" pk="$8" entries="$9" logroot="${10}"
    local unit removing lockf rec size_mb
    case "$lock_fd" in ''|*[!0-9]*) lock_fd=14;; esac
    if [ "$mode" = a ]; then unit="$root/.removing-$run"; else unit="$root/$run"; fi
    removing="$root/.removing-$run"
    if [ "$held" != 1 ]; then
        lockf="/tmp/camel-pack-$(printf '%s' "$pkg" | cksum | cut -d' ' -f1).lock"
        eval "exec $lock_fd>>\"\$lockf\""
        if ! flock -n "$lock_fd"; then
            eval "exec $lock_fd>&-"
            if [ "$mode" = a ]; then
                echo "[camel-remote] readings: not touching .removing-$run now: another cap is working on $run.tar.gz"
            else
                echo "[camel-remote] readings: not touching $run and $run.tar.gz now: another cap is working on $run.tar.gz"
            fi
            return 1
        fi
    fi
    if [ -z "$size" ]; then
        rec=$(readings_unit_record "$unit" True)
        size=${rec%%$'\t'*}
        case "$size" in ''|*[!0-9]*) size=0;; esac
    fi
    size_mb=$(( (size + 1023) / 1024 ))
    if [ "$mode" != a ]; then
        if [ -e "$removing" ]; then
            eval "exec $lock_fd>&-"
            if [ "$mode" = b ]; then
                echo "[camel-remote] readings: leaving $run and $run.tar.gz alone: $removing already exists; both are kept as they are"
            else
                echo "[camel-remote] readings: packed $run into $run.tar.gz (verified: $entries entries, content matches) but $removing already exists; the pack and the directory are kept as they are"
            fi
            return 2
        fi
        if ! mv -- "$unit" "$removing"; then
            eval "exec $lock_fd>&-"
            if [ "$mode" = b ]; then
                echo "[camel-remote] readings: $run has its marked pack $run.tar.gz but its directory could not be renamed to .removing-$run; the pack and the directory are kept as they are"
            else
                echo "[camel-remote] readings: packed $run into $run.tar.gz (verified: $entries entries, content matches) but its directory could not be renamed to .removing-$run; the pack and the directory are kept as they are"
            fi
            return 2
        fi
        rm -f -- "$root/$run.size"
    fi
    if rm -rf -- "$removing"; then
        if [ "$mode" = a ]; then rm -f -- "$root/$run.size"; fi
        printf "%s\t%s\tkind=readings-cap-pack\tname=%s\tpath=%s\tsize_before=%s MB\tpack=%s KiB\n" \
            "$(date -Iseconds)" "$(uname -n)" "$run" "$pkg" "$size_mb" "$pk" >> "$logroot/readings-removals.tsv"
        printf "%s\t%s\tkind=readings-cap-pack\tname=%s\tsize_before=%s MB\tpack=%s KiB\tpath=%s\n" \
            "$(date -Iseconds)" "$(uname -n)" "$run" "$size_mb" "$pk" "$pkg" >> "$logroot/cleanup.log"
        if [ "$mode" = p ]; then
            echo "[camel-remote] packed referenced failed reading $run into $run.tar.gz: $size_mb MB -> ${pk} KiB (verified: $entries entries, content matches; the directory is gone)"
        else
            echo "[camel-remote] readings: finished removing the directory of $run after its pack $run.tar.gz (made earlier and verified; the pack is kept): $size_mb MB -> ${pk} KiB pack"
        fi
        eval "exec $lock_fd>&-"
        return 0
    fi
    eval "exec $lock_fd>&-"
    if [ "$mode" = a ]; then
        echo "[camel-remote] readings: $run has its marked pack $run.tar.gz but its leftover directory .removing-$run could not be removed; the pack and .removing-$run are kept, and the next cap tries again"
    elif [ "$mode" = b ]; then
        echo "[camel-remote] readings: $run has its marked pack $run.tar.gz; its directory was renamed to .removing-$run and could not be removed completely; the pack and .removing-$run are kept, and the next cap finishes it (no success is logged yet)"
    else
        echo "[camel-remote] readings: packed $run into $run.tar.gz (verified: $entries entries, content matches) but could not remove the directory renamed to .removing-$run; the pack and .removing-$run are kept, and the next cap finishes it (no success is logged yet)"
    fi
    return 2
}

# A successful reading that a report, a paper or a known-result table points at keeps its summary and
# its durations under cap pressure; a failed reading is kept whole because the evidence of the failure
# is the reading. A top-level run that nothing points at can go whole at the cap, oldest idle first. An
# unreadable reference map means nothing is unreferenced, so the cap takes nothing. The run being saved
# right now is not a candidate for either rule. Nor is a run last written within `CAMEL_READINGS_YOUNG_MIN`
# minutes (six hours, as long as an idle checkout is kept): another workstation process may still have to
# fetch its summary, and no file on the host says whether it has. Such runs can hold the archive over the
# cap; that is said, and they go at the next cap after they have aged. A dry run only prints; an actual removal first writes
# the name to the removal list beside the cleanup log, then removes it.
#
# A referenced FAILURE older than a day is the run that has no smaller form: its evidence is the reading,
# so it is neither trimmed nor removed. When the removals above have not brought the archive under the
# cap, such a run is packed whole instead: `<run>.tar.gz` beside the run directories, holding the same
# tree under `<run>/`, counted in the cap through `<run>.tar.gz.size` (du -k KiB, the same measure a
# directory's record uses; the record keeps the directory's last-write time, so packing does not make
# the reading young again, and carries a third column `packed=1` marking it as a pack this rule made).
# The pack is written under the temporary name `<run>.tar.gz.partial`, and the cap's count, the
# checkout's "the archive already holds this run" test and every reader know only the final name. The
# directory's entry count must equal the pack's (`tar -tzf`), which catches an entry left out of the
# pack; then `tar --compare -zf` reads the packed content back against the directory, byte for byte. A
# pack that fails either check is dropped and the directory kept. Only after both checks pass is the
# marked record written, and only then is the `.partial` renamed to the final name: a final name never
# exists without its `packed=1` mark, so a cap that died at any point leaves evidence of what was
# verified. The directory is then renamed in one step to `<root>/.removing-<run>` and removed from
# there: a reader asks `<run>` and then `<run>.tar.gz`, so it never sees a half-removed directory and
# reads the pack instead. From the final name on the pack is the reading and is never dropped, even
# when the removal fails or the cap dies: the next cap finishes a `.removing-<run>` only against its
# marked pack, and renames a complete `<run>` directory beside a marked pack the same way. An unmarked
# pack beside a directory (it may be an old whole-run pack, with no evidence of any check) is left
# alone with the directory and reported by name; `.removing-*` is never counted, packed or read as a
# reading. A pack being written or finished holds `/tmp/camel-pack-<cksum>.lock` with flock; the kernel
# drops the lock when its cap dies, so a `.partial` whose lock is free is stale and is removed, the run
# packed again from its directory. Largest first, one at a time, stopping as soon as the total fits
# again, and with a time budget per call: once two minutes have gone by no further run is started, the
# rest are reported and left to the next run, the low-disk guard or the half-day cleanup. Runs written
# within the last day are never packed, and a cap does not pack while this run still holds its build
# slot: the first pack of a large archive takes many minutes and must not be done with a slot in hand.
#
# OLD PACKS AND LEGACY KEEP COPIES ARE READ-ONLY HERE. An old whole-run pack has no `packed=1`
# record: the cap measures it with `du -sk` now and writes nothing beside it, and
# `reclaim_readings` never removes it (only a marked pack, unreferenced and past the retention, goes).
# A legacy `<run>.keep` copy is counted (its record if it has one, else measured now) and is never
# written, trimmed, packed or removed; its files keep the future "young" time they were given.
# PACKS MOVED TO THE COLD STORE are symlinks named `<run>.tar.gz` in the readings root: the bytes are
# on the mechanical disk, not this one. They are not counted against this cap, never trimmed, packed
# or removed here (every removal test uses `-f`/regular files and `rm -f` on a link removes the link
# only, never the target), and their count and size are reported on a line of their own -- through
# the marked record when one is beside the link, else `du -skL` -- so mechanical-disk occupancy stays
# visible after the move. Housekeeping keeps the sidecar of a moved pack (`-f` follows the link) and
# finishing a directory beside a marked pack is safe: it is the directory the moved pack replaces.
readings_cap() {
    local root="$1" referenced="$2" trusted="$3" dry="$4" logroot="$5" cap_mb="${6:-${CAMEL_READINGS_CAP_MB:-20480}}" protect="${7:-}"
    local young_min="${CAMEL_READINGS_YOUNG_MIN:-360}" old_before
    case "$young_min" in ''|*[!0-9]*) young_min=360;; esac
    old_before=$(( $(date +%s) - young_min * 60 ))
    local total_kib=0 cap_kib unit n ref age size dirs=0 dmb=0 files=0 fmb=0 f fsize before after before_kib after_kib rec newest trim_files trim_kb trim_mb
    local cold_kib=0 cold_n=0 cold_sz=0
    local workroot checkout lockf run run_mtime base copies='' uniques='' rule when size_kib size_mb why co_dirs=0 co_kib=0
    local packs=0 pack_out_kib=0 pack_before pkg partial lockf entries p_entries pk
    local pack_start=0 pack_budget=120 remaining=0 cand_total=0 cand_seen=0 c=''
    local -a candidates=()
    [ -d "$root" ] || return 0
    case "$cap_mb" in ''|*[!0-9]*) cap_mb=20480;; esac
    cap_kib=$((cap_mb * 1024))
    [ -n "$logroot" ] || logroot="$(dirname "$root")/.records"
    mkdir -p "$logroot"
    # Housekeeping before the cap is measured. A pack's mark is written before its final name appears,
    # so a final `<run>.tar.gz` always carries `packed=1` evidence unless it is an old whole-run pack,
    # which kept no directory beside it. What a cap that died, or a failed removal, can leave behind:
    #   A. `.removing-<run>`: a directory the cap renamed away from `<run>` before removing it, so no
    #      reader ever sees a half-removed reading. Against a marked pack, remove it now and log the
    #      pack as done. Without a marked pack (missing, or no `packed=1`) it is left and named.
    #   B. A marked `<run>.tar.gz` beside a complete `<run>` directory: rename the directory to
    #      `.removing-<run>` and remove it the same way. An UNMARKED pack beside a directory has no
    #      evidence that anything was verified (it may be an old whole-run pack): both stay, named.
    #   C. Orphan records: a marked `<run>.tar.gz.size` with no pack, or a `<run>.size` with no
    #      directory. Their reading is gone; remove them. (Old whole-run packs had no record.)
    # A dry run removes nothing. `.removing-*` is never counted, packed or read as a reading, and a
    # pack's lock being held means a cap is still working on it, so the housekeeping leaves it alone.
    if [ "$dry" != True ]; then
        # A. Directories already renamed away: finish only against a marked pack.
        while IFS= read -r -d '' unit; do
            base=${unit##*/}
            run=${base#.removing-}
            [ -n "$run" ] || continue
            [ -n "$protect" ] && [ "$run" = "$protect" ] && continue
            pkg="$root/$run.tar.gz"
            if [ -f "$pkg" ] && readings_pack_record "$pkg"; then
                readings_finish_pack a 14 0 "$run" "$pkg" "$root" "" "${READINGS_REC%%$'\t'*}" "" "$logroot"
            else
                echo "[camel-remote] readings: leaving .removing-$run alone: $run.tar.gz is missing or has no packed=1 mark, so there is no verified pack to finish against"
            fi
        done < <(find "$root" -mindepth 1 -maxdepth 1 -type d -name '.removing-*' -print0 2>/dev/null)
        # B. A marked pack beside a complete directory: rename the directory away, then remove it.
        while IFS= read -r -d '' unit; do
            n=${unit##*/}
            [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
            case "$n" in .*|*.keep) continue;; esac
            pkg="$root/$n.tar.gz"
            [ -f "$pkg" ] || continue
            if ! readings_pack_record "$pkg"; then
                echo "[camel-remote] readings: leaving $n and $n.tar.gz alone: the pack has no packed=1 mark, so nothing shows it was verified"
                continue
            fi
            readings_finish_pack b 14 0 "$n" "$pkg" "$root" "" "${READINGS_REC%%$'\t'*}" "" "$logroot"
        done < <(find "$root" -mindepth 1 -maxdepth 1 -type d -print0 2>/dev/null)
        # C. Orphan records whose reading is gone.
        while IFS= read -r -d '' f; do
            base=${f##*/}
            case "$base" in .*|*.tar.gz) continue;; esac
            case "$base" in
                *.tar.gz.size)
                    run=${base%.tar.gz.size}
                    [ -n "$run" ] || continue
                    [ -f "$root/$run.tar.gz" ] && continue
                    lockf="/tmp/camel-pack-$(printf '%s' "$root/$run.tar.gz" | cksum | cut -d' ' -f1).lock"
                    if ! flock -n "$lockf" true 2>/dev/null; then
                        echo "[camel-remote] readings: not touching the record $base now: another cap is writing $run.tar.gz"
                        continue
                    fi
                    if readings_pack_record "$root/$run.tar.gz"; then
                        rm -f -- "$f"
                        echo "[camel-remote] readings: removed the orphan pack record $base (no pack beside it)"
                    else
                        echo "[camel-remote] readings: leaving $base alone: there is no pack beside it and it is not a marked record"
                    fi ;;
                *.size)
                    n=${base%.size}
                    [ -n "$n" ] || continue
                    case "$n" in .*|*.keep) continue;; esac
                    # Keep the record when the name is not a directory only because it was renamed to
                    # .removing-<run> and that leftover is still there (unverified or not yet removed).
                    if [ -d "$root/$n" ] || [ -d "$root/.removing-$n" ]; then continue; fi
                    rm -f -- "$f"
                    echo "[camel-remote] readings: removed the orphan directory record $base (no directory beside it)" ;;
            esac
        done < <(find "$root" -mindepth 1 -maxdepth 1 -type f -name '*.size' -print0 2>/dev/null)
    fi
    # Run directories and packed runs (`<run>.tar.gz`) count against the same cap, each through its
    # `<name>.size` record; both measures are du -k KiB, the same measure the cap uses for directories.
    # A pack this rule made has a marked record; an old whole-run pack has none, is measured with
    # `du -sk` now and gets nothing written beside it. A legacy `.keep` copy is measured the same way
    # when it has no record: it is never written, trimmed, packed or removed here.
    while IFS= read -r -d '' unit; do
        if [ ! -d "$unit" ] && [ ! -f "$unit" ]; then continue; fi
        if [ -d "$unit" ]; then
            case "${unit##*/}" in
                *.keep)
                    if readings_read_record "$unit"; then rec="$READINGS_REC"; else
                        size=$(du -sk -- "$unit" 2>/dev/null | awk '{print $1}')
                        case "$size" in ''|*[!0-9]*) continue;; esac
                        rec="$size"$'\t'"0"
                    fi ;;
                *)
                    if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi ;;
            esac
        else
            if readings_pack_record "$unit"; then rec="$READINGS_REC"; else
                size=$(du -sk -- "$unit" 2>/dev/null | awk '{print $1}')
                case "$size" in ''|*[!0-9]*) continue;; esac
                rec="$size"$'\t'"0"
            fi
        fi
        size=${rec%%$'\t'*}
        case "$size" in ''|*[!0-9]*) continue;; esac
        total_kib=$((total_kib + size))
    done < <(find "$root" -mindepth 1 -maxdepth 1 ! -name '.*' \( -type d -o \( -type f -name '*.tar.gz' \) \) -print0 2>/dev/null)
    # Packs moved to the mechanical cold store are symlinks here: their bytes are on that disk, so
    # they are not counted against this cap (the move tool's contract), and the count is reported on
    # its own line below so the mechanical disk's occupancy does not become invisible.
    while IFS= read -r -d '' unit; do
        if readings_pack_record "$unit"; then cold_sz=${READINGS_REC%%$'\t'*}; else
            cold_sz=$(du -skL -- "$unit" 2>/dev/null | awk '{print $1}')
        fi
        case "$cold_sz" in ''|*[!0-9]*) cold_sz=0;; esac
        cold_kib=$((cold_kib + cold_sz))
        cold_n=$((cold_n + 1))
    done < <(find "$root" -mindepth 1 -maxdepth 1 ! -name '.*' -type l -name '*.tar.gz' -print0 2>/dev/null)
    # A checkout's test/results/log keeps every run the checkout wrote, and the archive keeps the
    # copy saved from it: the two count against this one cap. A copy the archive already holds -- as
    # the run's directory or as its pack, `<run>.tar.gz` -- is the first to go (no reading is lost by
    # that), and a run the archive has no copy of goes only when nothing the tracked tree carries
    # cites it, oldest last write first, and not written in the young bound. A checkout a run holds
    # is a run in progress and is not looked at.
    workroot=$(dirname "$root")
    if [ "$workroot" != "$root" ] && [ -d "$workroot" ]; then
        for checkout in "$workroot"/*/; do
            checkout=${checkout%/}
            [ -d "$checkout/test/results/log" ] || continue
            [ -f "$checkout/HEAD" ] && [ -d "$checkout/objects" ] && continue
            lockf="/tmp/camel-tree-$(printf '%s' "$checkout" | cksum | cut -d' ' -f1).lock"
            flock -n "$lockf" true 2>/dev/null || continue
            while IFS=$'\t' read -r size_kib run_mtime run; do
                [ -n "$run" ] && [ -d "$run" ] || continue
                base=${run##*/}
                case "$base" in .*|*/*) continue;; esac
                total_kib=$((total_kib + size_kib))
                if [ -d "$root/$base" ] || [ -f "$root/$base.tar.gz" ]; then
                    copies="$copies$size_kib"$'\t'"$run"$'\n'
                else
                    uniques="$uniques$run_mtime"$'\t'"$size_kib"$'\t'"$run"$'\n'
                fi
            done < <(du -sk --time --time-style=+%s -- "$checkout/test/results/log"/* 2>/dev/null)
        done
    fi
    if [ "$total_kib" -le "$cap_kib" ]; then
        # Under the cap nothing is released, but the moved packs are still reported: their bytes are
        # on the mechanical disk and would otherwise be invisible in this run's reading.
        [ "$cold_n" -eq 0 ] || echo "[camel-remote] readings: $cold_n packed reading(s) moved to the cold store are links here; they hold $(( (cold_kib + 1023) / 1024 )) MB on the mechanical disk, are not counted against this cap, and are not trimmed, packed or removed here"
        return 0
    fi
    local cap_start_kib="$total_kib"
    # The checkout runs go before the archive's own directories: a copy is no reading lost, and a
    # run with no copy in the archive is a unique reading the cap takes only under the two rules
    # above. One loop reads both lists, copies first, then the unique runs by last write.
    while IFS=$'\t' read -r rule when size_kib run; do
        [ -n "$run" ] || continue
        [ "$total_kib" -le "$cap_kib" ] && break
        base=${run##*/}
        why='the archive holds this run'
        if [ "$rule" = unique ]; then
            [ "$trusted" = 1 ] || continue
            case " $referenced " in *" $base "*) continue;; esac
            case "${when:-}" in ''|*[!0-9]*) continue;; esac
            [ "$when" -le "$old_before" ] || continue
            why='nothing the tracked tree carries cites it'
        fi
        size_mb=$(( (size_kib + 1023) / 1024 ))
        if [ "$dry" = True ]; then
            echo "[camel-remote] would reclaim checkout test results $base at the cap: $why, ${size_mb} MB"
        elif printf "%s\t%s\tkind=checkout-results-%s\tname=%s\tpath=%s\tsize_before=%s MB\n" \
                "$(date -Iseconds)" "$(uname -n)" "$rule" "$base" "$run" "$size_mb" >> "$logroot/readings-removals.tsv" &&
             rm -rf -- "$run"; then
            echo "[camel-remote] reclaiming checkout test results $base at the cap: $why, ${size_mb} MB"
            printf "%s\t%s\tkind=checkout-results-%s\tname=%s\tsize_before=%s MB\tpath=%s\n" \
                "$(date -Iseconds)" "$(uname -n)" "$rule" "$base" "$size_mb" "$run" >> "$logroot/cleanup.log"
        else
            continue
        fi
        total_kib=$((total_kib - size_kib))
        co_dirs=$((co_dirs + 1)); co_kib=$((co_kib + size_kib))
    done < <(
        printf '%s' "$copies" | while IFS=$'\t' read -r size_kib run; do [ -n "$run" ] && printf 'copy\t0\t%s\t%s\n' "$size_kib" "$run"; done
        printf '%s' "$uniques" | sort -n -t $'\t' -k1,1 | while IFS=$'\t' read -r when size_kib run; do [ -n "$run" ] && printf 'unique\t%s\t%s\t%s\n' "$when" "$size_kib" "$run"; done
    )
    # Whole unreferenced directories, oldest recorded write first. The size and time come from the
    # sidecar the total pass just read, so this order does not walk the archive again.
    while IFS=$'\t' read -r newest unit; do
        [ -n "$unit" ] || continue
        [ "$total_kib" -le "$cap_kib" ] && break
        n=$(basename "$unit")
        [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
        case "$n" in *.keep) continue;; esac
        ref=1
        if [ "$trusted" = 1 ]; then
            ref=0
            case " $referenced " in *" $n "*) ref=1;; esac
        fi
        [ "$ref" = 0 ] || continue
        if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi
        size=${rec%%$'\t'*}
        case "$size" in ''|*[!0-9]*) size=0;; esac
        size_mb=$(( (size + 1023) / 1024 ))
        if [ "$dry" = True ]; then
            echo "[camel-remote] would reclaim readings directory $n at the cap: nothing points at it, ${size_mb} MB"
            total_kib=$((total_kib - size))
            dirs=$((dirs + 1)); dmb=$((dmb + size_mb))
        elif printf "%s\t%s\tkind=readings-cap-whole\tname=%s\tpath=%s\tsize_before=%s MB\n" \
                "$(date -Iseconds)" "$(uname -n)" "$n" "$unit" "$size_mb" >> "$logroot/readings-removals.tsv" &&
             rm -rf "$unit" "$unit.size"; then
            echo "[camel-remote] reclaiming readings directory $n at the cap: nothing points at it, ${size_mb} MB"
            printf "%s\t%s\tkind=readings-cap-whole\tidle_days>0\tdepth=1\tsize_before=%s MB\tpath=%s\n" \
                "$(date -Iseconds)" "$(uname -n)" "$size_mb" "$n" >> "$logroot/cleanup.log"
            total_kib=$((total_kib - size))
            dirs=$((dirs + 1)); dmb=$((dmb + size_mb))
        fi
    done < <(
        find "$root" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print0 2>/dev/null | while IFS= read -r -d '' unit; do
            n=$(basename "$unit")
            [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
            case "$n" in *.keep|.*) continue;; esac
            ref=1
            if [ "$trusted" = 1 ]; then
                ref=0
                case " $referenced " in *" $n "*) ref=1;; esac
            fi
            [ "$ref" = 0 ] || continue
            if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi
            newest=${rec#*$'\t'}
            # A time that does not read as a number is no evidence that the run is old.
            case "${newest%%.*}" in ''|*[!0-9]*) continue;; esac
            [ "${newest%%.*}" -le "$old_before" ] || continue
            printf '%s\t%s\n' "$newest" "$unit"
        done | sort -n
    )
    if [ "$total_kib" -gt "$cap_kib" ] && [ "$trusted" = 1 ]; then
        while IFS=$'\t' read -r newest unit; do
            [ -n "$unit" ] || continue
            [ "$total_kib" -le "$cap_kib" ] && break
            n=$(basename "$unit")
            [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
            case " $referenced " in *" $n "*) ;; *) continue;; esac
            readings_is_success "$unit" || continue
            if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi
            before_kib=${rec%%$'\t'*}
            case "$before_kib" in ''|*[!0-9]*) before_kib=0;; esac
            trim_files=0; trim_kb=0; trim_mb=0
            while IFS= read -r -d '' f; do
                readings_keep_file "$f" && continue
                if [ "$dry" = True ]; then
                    fsize=$(du -sk -- "$f" 2>/dev/null | awk '{print $1}'); case "$fsize" in ''|*[!0-9]*) fsize=0;; esac
                    trim_kb=$((trim_kb + fsize)); trim_files=$((trim_files + 1))
                elif printf "%s\t%s\tkind=readings-cap-trim\tname=%s\tpath=%s\n" \
                        "$(date -Iseconds)" "$(uname -n)" "$n" "$f" >> "$logroot/readings-removals.tsv" &&
                     rm -f -- "$f"; then
                    trim_files=$((trim_files + 1))
                fi
            done < <(find "$unit" -type f -print0 2>/dev/null)
            if [ "$dry" = True ]; then
                total_kib=$((total_kib - trim_kb))
                trim_mb=$(( (trim_kb + 1023) / 1024 ))
                files=$((files + trim_files)); fmb=$((fmb + trim_mb))
                [ "$trim_files" -gt 0 ] && echo "[camel-remote] would trim a referenced successful reading $n to its summary and durations: $trim_files file(s), ${trim_mb} MB"
            else
                if [ "$trim_files" -gt 0 ]; then
                    rec=$(readings_record_size "$unit")
                    after_kib=${rec%%$'\t'*}
                    case "$after_kib" in ''|*[!0-9]*) after_kib=0;; esac
                    total_kib=$((total_kib - before_kib + after_kib))
                    trim_mb=$(( (before_kib - after_kib + 1023) / 1024 ))
                    files=$((files + trim_files)); fmb=$((fmb + trim_mb))
                    echo "[camel-remote] trimmed a referenced successful reading $n to its summary and durations: $trim_files file(s), ${trim_mb} MB"
                    printf "%s\t%s\tkind=readings-cap-trim\tfiles=%s\tsize_before=%s MB\tpath=%s\n" \
                        "$(date -Iseconds)" "$(uname -n)" "$trim_files" "$(( (before_kib + 1023) / 1024 ))" "$n" >> "$logroot/cleanup.log"
                fi
            fi
        done < <(
            find "$root" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print0 2>/dev/null | while IFS= read -r -d '' unit; do
                n=$(basename "$unit")
                [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
                case " $referenced " in *" $n "*) ;; *) continue;; esac
                readings_is_success "$unit" || continue
                if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi
                newest=${rec#*$'\t'}
                printf '%s\t%s\n' "${newest:-0}" "$unit"
            done | sort -n
        )
    fi
    # Whole unreferenced directories and the trim of referenced successes are done; if the archive is
    # still over the cap, a referenced failure older than a day is packed whole (the rule is described
    # above the function). A dry run writes no archive: it says nothing about packing and the pack
    # step is a real run's alone. A run that still holds its build slot does not pack either: the
    # first pack of a large archive takes many minutes and must not be done with a slot in hand; the
    # next cap without a slot packs it. Largest first, one at a time, stopping as soon as the total
    # fits or the per-call time budget is spent before the next run would start: the pack already
    # begun is finished, and the rest are counted and left for a later cap.
    if [ "$total_kib" -gt "$cap_kib" ] && [ "$trusted" = 1 ] && [ "$dry" != True ] && command -v tar >/dev/null 2>&1 && [ -z "${slot_holder_file:-}" ]; then
        pack_before=$(( $(date +%s) - 86400 ))
        pack_start=$(date +%s)
        pack_budget="${CAMEL_READINGS_PACK_BUDGET_SEC:-120}"
        case "$pack_budget" in ''|*[!0-9]*) pack_budget=120;; esac
        # A `.partial` pack is one a cap is writing or left behind when it died. The writer holds
        # `/tmp/camel-pack-<cksum>.lock` with flock for the whole write; the kernel drops that lock
        # when the cap dies, so a `.partial` whose lock is free is stale: remove it and let the run be
        # packed again from its directory. A `.partial` is never counted and never reads as an
        # archived reading; only the final `<run>.tar.gz` does.
        for partial in "$root"/*.tar.gz.partial; do
            [ -f "$partial" ] || continue
            pkg=${partial%.partial}
            lockf="/tmp/camel-pack-$(printf '%s' "$pkg" | cksum | cut -d' ' -f1).lock"
            if flock -n "$lockf" rm -f -- "$partial" 2>/dev/null; then
                echo "[camel-remote] readings: removed a stale partial pack ${partial##*/} (no cap holds its lock); its run is packed again from its directory when it is a candidate"
            fi
        done
        # List the candidates first, largest first, so a stop at the time budget can say how many were
        # not tried yet.
        mapfile -t candidates < <(
            find "$root" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print0 2>/dev/null | while IFS= read -r -d '' unit; do
                n=$(basename "$unit")
                [ -n "$protect" ] && [ "$n" = "$protect" ] && continue
                case "$n" in *.keep|.*) continue;; esac
                case " $referenced " in *" $n "*) ;; *) continue;; esac
                readings_is_success "$unit" && continue
                if readings_read_record "$unit"; then rec="$READINGS_REC"; else rec=$(readings_unit_record "$unit" "$dry"); fi
                size=${rec%%$'\t'*}
                newest=${rec#*$'\t'}
                case "$size" in ''|*[!0-9]*) continue;; esac
                case "${newest%%.*}" in ''|*[!0-9]*) continue;; esac
                [ "${newest%%.*}" -le "$pack_before" ] || continue
                printf '%s\t%s\t%s\n' "$size" "$newest" "$unit"
            done | sort -rn -k1,1
        )
        cand_total=${#candidates[@]}
        for c in "${candidates[@]}"; do
            [ -n "$c" ] || continue
            [ "$total_kib" -le "$cap_kib" ] && break
            if [ $(( $(date +%s) - pack_start )) -ge "$pack_budget" ]; then
                remaining=$((cand_total - cand_seen))
                echo "[camel-remote] readings: packing stopped after $packs pack(s) in $(( $(date +%s) - pack_start )) s (the time budget is ${pack_budget} s per cap); $remaining referenced failure run(s) still to pack are left for the next run, the low-disk guard or the cleanup"
                break
            fi
            cand_seen=$((cand_seen + 1))
            IFS=$'\t' read -r size newest unit <<< "$c"
            n=$(basename "$unit")
            pkg="$root/$n.tar.gz"; partial="$pkg.partial"
            if [ -e "$pkg" ]; then
                echo "[camel-remote] readings: not packing $n: $pkg already exists (two readings of one run name; left as they are)"
                continue
            fi
            lockf="/tmp/camel-pack-$(printf '%s' "$pkg" | cksum | cut -d' ' -f1).lock"
            exec 13>>"$lockf"
            if ! flock -n 13; then
                exec 13>&-
                echo "[camel-remote] readings: not packing $n: another cap is writing its pack"
                continue
            fi
            if [ -e "$partial" ]; then
                rm -f -- "$partial"
                echo "[camel-remote] readings: removed a stale partial pack ${n}.tar.gz.partial (no cap holds its lock); packing $n again from its directory"
            fi
            entries=$(find "$unit" -printf '.' 2>/dev/null | wc -c | tr -d ' ')
            if ! tar -czf "$partial" -C "$root" "$n" 2>/dev/null; then
                rm -f -- "$partial"; exec 13>&-
                echo "[camel-remote] readings: packing $n failed (tar exited non-zero); the original directory is kept"
                continue
            fi
            p_entries=$(tar -tzf "$partial" 2>/dev/null | wc -l | tr -d ' ')
            if [ "$entries" -ne "$p_entries" ]; then
                rm -f -- "$partial"; exec 13>&-
                echo "[camel-remote] readings: packing $n failed its check (the pack holds $p_entries entries, the directory has $entries); the original directory is kept"
                continue
            fi
            if ! tar --compare -zf "$partial" -C "$root" "$n" >/dev/null 2>&1; then
                rm -f -- "$partial"; exec 13>&-
                echo "[camel-remote] readings: packing $n failed its check (tar --compare: the pack content differs from the directory); the original directory is kept"
                continue
            fi
            pk=$(du -sk -- "$partial" 2>/dev/null | awk '{print $1}')
            case "$pk" in ''|*[!0-9]*) pk=0;; esac
            # The mark goes down while the pack is still `.partial`; only then does the final name
            # appear. A final `<run>.tar.gz` therefore always carries `packed=1`: a cap that dies at
            # any point cannot leave an unmarked final pack, and no final pack is ever dropped.
            if ! printf '%s\t%s\tpacked=1\n' "$pk" "$newest" > "$pkg.size"; then
                rm -f -- "$partial"; exec 13>&-
                echo "[camel-remote] readings: packing $n failed (its marked record could not be written); the original directory is kept"
                continue
            fi
            if ! mv -f -- "$partial" "$pkg"; then
                rm -f -- "$partial" "$pkg.size"; exec 13>&-
                echo "[camel-remote] readings: packing $n failed (the verified pack could not be moved to $n.tar.gz); the original directory is kept"
                continue
            fi
            # The pack has its final name and its mark: it is the reading now and is never dropped.
            # The directory step (rename to `.removing-<run>`, remove, log) is shared with finish A/B;
            # the fd 13 lock is held across the write and verify, so the helper does not take it again
            # and closes it on every path. Counters count the final pack before the directory goes.
            total_kib=$((total_kib - size + pk))
            packs=$((packs + 1)); pack_out_kib=$((pack_out_kib + pk))
            readings_finish_pack p 13 1 "$n" "$pkg" "$root" "$size" "$pk" "$entries" "$logroot"
        done
    elif [ "$total_kib" -gt "$cap_kib" ] && [ "$trusted" = 1 ] && [ "$dry" != True ] && [ -n "${slot_holder_file:-}" ] && command -v tar >/dev/null 2>&1; then
        echo "[camel-remote] readings: over cap but this run still holds its build slot; packing is left to the next cap without a slot (the half-day cleanup packs too)"
    fi
    if [ "$dry" = True ]; then
        echo "[camel-remote] -DryRun: readings cap $cap_mb MB (was $(( (cap_start_kib + 1023) / 1024 )) MB): would release $dirs whole director(ies) ($dmb MB) and $files file(s) from referenced successes ($fmb MB); checkout test results: $co_dirs run(s) ($(( (co_kib + 1023) / 1024 )) MB)"
    else
        pack_text="${pack_out_kib} KiB"
        [ "$pack_out_kib" -ge 1024 ] && pack_text="$(( (pack_out_kib + 1023) / 1024 )) MB"
        echo "[camel-remote] readings cap $cap_mb MB (was $(( (cap_start_kib + 1023) / 1024 )) MB): released $dirs whole director(ies) ($dmb MB) and $files file(s) from referenced successes ($fmb MB); checkout test results: $co_dirs run(s) ($(( (co_kib + 1023) / 1024 )) MB); packed $packs referenced failure run(s) into .tar.gz ($pack_text)"
    fi
    [ "$total_kib" -le "$cap_kib" ] || echo "[camel-remote] readings cap: $(( (total_kib + 1023) / 1024 )) MB remains over $cap_mb MB; referenced failures are packed whole once older than a day; failures and runs written in the last day, and runs written in the last $young_min minutes, are kept whole"
    [ "$cold_n" -eq 0 ] || echo "[camel-remote] readings: $cold_n packed reading(s) moved to the cold store are links here; they hold $(( (cold_kib + 1023) / 1024 )) MB on the mechanical disk, are not counted against this cap, and are not trimmed, packed or removed here"
    return 0
}

reclaim_readings() {
    local root="$1"
    local referenced="$2"
    local trusted="$3"
    local retention_days="$4"
    local dry="$5"
    local logroot="$6"
    local dirs=0 dmb=0 files=0 fmb=0 packs=0 pmb=0 depth unit n ref mb f fsize anc removed_here=0 pack_mode aged newest cut_off
    [ -d "$root" ] || return 0
    [ -n "$logroot" ] || logroot="$(dirname "$root")/.records"
    mkdir -p "$logroot"
    cut_off=$(( $(date +%s) - retention_days * 86400 ))
    # Every unit, deepest first: a run directory nested in another is judged and removed on its own, and
    # a parent that goes takes what is left of its children with it. A top-level directory is a unit
    # whatever it is called -- a name is not evidence that what it holds is not a reading -- while below
    # the top only a run id names one. A dot-named top-level entry (`.removing-<run>`, a pack's or a
    # directory's housekeeping) is never a reading here: the cap's finish step removes `.removing-*`
    # against its marked pack, and a `.partial` pack is not a reading either. A top-level `<run>.tar.gz`
    # is a unit too, but only a pack this
    # change made (its record carries `packed=1`): the reading of a run packed whole by the cap, judged
    # by the run name its base carries and by the last write the pack's record preserved. An old
    # whole-run pack (no `packed=1`) is read-only here: never judged, never removed, and nothing is
    # written beside it -- its size, name and date are for listing only, not for this pass to take.
    # A `.keep` directory is a legacy kept-file copy: left alone here, never
    # judged -- its name is not a run id, so the map cannot speak for it, and its sidecar time was
    # written so the cap keeps it.
    while IFS=$'\t' read -r depth unit; do
        pack_mode=0
        if [ -d "$unit" ]; then
            n=$(basename "$unit")
            case "$n" in *.keep|.*) continue;; esac
        else
            case "$unit" in *.tar.gz) pack_mode=1; n=$(basename "$unit" .tar.gz);; *) continue;; esac
        fi
        # A unit is pointed at when its own name is in the map, and also when any directory above it is:
        # a nested run directory is part of the reading that holds it, so taking it out of a reading
        # somebody cites would tear that reading in half -- the same argument that keeps a
        # `<pid>-<yyyymmddHHMMSS>` save from being a unit of its own. Reading too little is the error
        # this pass is allowed to make; reading too much is not. A pack is judged by the run name its
        # base carries (the map holds run names; `<run>.tar.gz` is a reading of `<run>`).
        ref=1
        if [ "$trusted" = 1 ]; then
            ref=0
            if [ "$pack_mode" = 1 ]; then
                case " $referenced " in *" $n "*) ref=1;; esac
            else
                anc="$unit"
                while [ -n "$anc" ]; do
                    case " $referenced " in *" $(basename "$anc") "*) ref=1; break;; esac
                    [ "$anc" = "$root" ] && break
                    anc=$(dirname "$anc")
                done
            fi
        fi
        # The unit goes only when every FILE in it is older than the retention and there is at least one
        # of them: `-type f` is what keeps directory nodes out of the judgement (see the note above), and
        # the second test keeps this from removing a directory it could not read or one that holds no
        # reading at all -- "I found no young file" must not be read as "there is nothing here". A pack
        # goes only when it is marked (`packed=1`, so this change made it) and its recorded last write
        # (the run's own last write, which packing preserved) is past the retention; an old pack with
        # no mark is skipped before this test and stays. A referenced pack is never taken here -- the
        # map protects the reading it holds.
        aged=0
        if [ "$pack_mode" = 1 ]; then
            readings_pack_record "$unit" || continue
            newest=${READINGS_REC#*$'\t'}
            case "${newest%%.*}" in ''|*[!0-9]*) newest=0;; esac
            [ "${newest%%.*}" -le "$cut_off" ] && aged=1
        else
            [ -n "$(find "$unit" -type f -print -quit 2>/dev/null)" ] \
                && [ -z "$(find "$unit" -type f -newermt "-$retention_days days" -print -quit 2>/dev/null)" ] && aged=1
        fi
        if [ "$ref" = 0 ] && [ "$aged" = 1 ]; then
            mb=$(du -sm -- "$unit" 2>/dev/null | cut -f1)
            case "$mb" in ''|*[!0-9]*) mb=0;; esac
            if [ "$pack_mode" = 1 ]; then
                packs=$((packs + 1)); pmb=$((pmb + mb))
                if [ "$dry" = True ]; then
                    echo "[camel-remote] would reclaim readings pack ${unit#"$root"/} (depth=$depth): nothing points at it, archived over $retention_days d, ${mb} MB"
                elif printf "%s\t%s\tkind=readings-unreferenced\tname=%s\tpath=%s\tsize_before=%s MB\n" \
                        "$(date -Iseconds)" "$(uname -n)" "${unit#"$root"/}" "$unit" "$mb" >> "$logroot/readings-removals.tsv" &&
                     rm -f -- "$unit" "$unit.size"; then
                    echo "[camel-remote] reclaiming readings pack ${unit#"$root"/} (depth=$depth): nothing points at it, archived over $retention_days d, ${mb} MB"
                    printf "%s\t%s\tkind=readings-unreferenced\tidle_days>%s\tdepth=%s\tsize_before=%s MB\tpath=%s\n" \
                        "$(date -Iseconds)" "$(uname -n)" "$retention_days" "$depth" "$mb" "${unit#"$root"/}" >> "$logroot/cleanup.log"
                fi
                continue
            fi
            dirs=$((dirs + 1)); dmb=$((dmb + mb))
            if [ "$dry" = True ]; then
                echo "[camel-remote] would reclaim readings directory ${unit#"$root"/} (depth=$depth): nothing points at it, idle over $retention_days d, ${mb} MB"
            elif printf "%s\t%s\tkind=readings-unreferenced\tname=%s\tpath=%s\tsize_before=%s MB\n" \
                    "$(date -Iseconds)" "$(uname -n)" "${unit#"$root"/}" "$unit" "$mb" >> "$logroot/readings-removals.tsv" &&
                 rm -rf "$unit" "$unit.size"; then
                echo "[camel-remote] reclaiming readings directory ${unit#"$root"/} (depth=$depth): nothing points at it, idle over $retention_days d, ${mb} MB"
                printf "%s\t%s\tkind=readings-unreferenced\tidle_days>%s\tdepth=%s\tsize_before=%s MB\tpath=%s\n" \
                    "$(date -Iseconds)" "$(uname -n)" "$retention_days" "$depth" "$mb" "${unit#"$root"/}" >> "$logroot/cleanup.log"
                if [ "$depth" != 1 ]; then
                    anc="$unit"
                    while [ "$(dirname -- "$anc")" != "$root" ] && [ "$anc" != "$root" ]; do anc=$(dirname -- "$anc"); done
                    [ -f "$anc.size" ] && rm -f -- "$anc.size"
                fi
            fi
            continue
        fi
        [ "$depth" = 1 ] || continue
        [ "$pack_mode" = 0 ] || continue
        # A successful run directory somebody points at keeps its reading and loses the debris in it, one
        # file at a time: larger than a megabyte and untouched for the retention, which is the shape of a
        # trace, a dump or a core file rather than of the run's own output. A failure's evidence is the
        # reading; its large files stay, and the cap pass below does not trim them either.
        removed_here=0
        if readings_is_success "$unit"; then
            for f in $(find "$unit" -type f -size +1024k -mtime "+$retention_days" 2>/dev/null); do
                fsize=$(du -m "$f" 2>/dev/null | cut -f1)
                case "$fsize" in ''|*[!0-9]*) fsize=0;; esac
                files=$((files + 1))
                fmb=$((fmb + fsize))
                if [ "$dry" = True ]; then
                    echo "[camel-remote] would reclaim readings file $n/${f#"$unit"/}: over ${fsize} MB and idle over $retention_days d"
                elif printf "%s\t%s\tkind=readings-largefile\tname=%s\tpath=%s\tsize_before=%s MB\n" \
                        "$(date -Iseconds)" "$(uname -n)" "$n/${f#"$unit"/}" "$f" "$fsize" >> "$logroot/readings-removals.tsv" &&
                     rm -f "$f"; then
                    removed_here=1
                    printf "%s\t%s\tkind=readings-largefile\tidle_days>%s\tdepth=%s\tsize_before=%s MB\tpath=%s/%s\n" \
                        "$(date -Iseconds)" "$(uname -n)" "$retention_days" "$depth" "$fsize" "$n" "${f#"$unit"/}" >> "$logroot/cleanup.log"
                fi
            done
        fi
        [ "$removed_here" = 1 ] && [ "$dry" != True ] && readings_record_size "$unit" >/dev/null
        echo "[camel-remote] readings $n (depth=$depth): kept, large files reclaimed: $files so far"
    done < <(
        { find "$root" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -printf '%d\t%p\n' 2>/dev/null
          find "$root" -mindepth 1 -maxdepth 1 -type f -name '*.tar.gz' ! -name '.*' -printf '%d\t%p\n' 2>/dev/null
          find "$root" -mindepth 2 -type d \
              ! -path '*.keep/*' \
              ! -path '*/.removing-*' \
              -name '[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]_[0-9][0-9][0-9][0-9][0-9][0-9]_*' \
              -printf '%d\t%p\n' 2>/dev/null
        } | sort -rn
    )
    if [ "$dry" = True ]; then
        echo "[camel-remote] -DryRun: readings would reclaim $dirs whole director(ies) ($dmb MB) and $files large file(s) ($fmb MB); archived pack(s): $packs ($pmb MB)"
    else
        echo "[camel-remote] readings: reclaimed $dirs director(ies) ($dmb MB) and $files large file(s) ($fmb MB); archived pack(s): $packs ($pmb MB)"
    fi
    readings_cap "$root" "$referenced" "$trusted" "$dry" "$logroot" "${CAMEL_READINGS_CAP_MB:-20480}" ""
}
# --- a creation record for a checkout that predates the rule that writes one ---
# The record is what the sweep above and the reclaim beside it judge by: a checkout without one is never
# removed, which is right for a directory this mechanism did not create but wrong for the many that were
# created before every run wrote the record. So once, per checkout, the record is written from the one
# fact the tree itself offers -- when it was last written -- and said so in the log. It is written by the
# same rule as a run's own record, so a reader cannot tell the two apart except by the log line, and that
# is deliberate: the record means "this checkout is ours", not "which run made it".
#
# Only a git checkout gets one. Any other directory beside the checkouts -- a list, a reading somebody
# put there -- is not this mechanism's to remove, and a record is what would let the sweep remove it; a
# backfilled record such a directory already has is withdrawn.
backfill_records() {
    local root="$1"
    local logroot="$root/.records"
    local d n ts added=0
    [ -d "$root" ] || return 0
    mkdir -p "$root/.records"
    for d in "$root"/*/; do
        [ -d "$d" ] || continue
        n=$(basename "${d%/}")
        case "$n" in tmp|.records|bin) continue;; esac
        case "$n" in *-test-tmp) continue;; esac
        if [ -f "${d%/}/HEAD" ] && [ -d "${d%/}/objects" ]; then continue; fi
        if [ ! -e "${d%/}/.git" ]; then
            if [ "$(cut -f1 "$root/.records/$n" 2>/dev/null)" = backfill ]; then
                rm -f "$root/.records/$n"
                printf "%s\t%s\tkind=record-withdrawn\ttree=%s\treason=not a git checkout\n" \
                    "$(date -Iseconds)" "$(uname -n)" "$n" >> "$logroot/cleanup.log"
            fi
            continue
        fi
        [ -f "$root/.records/$n" ] && continue
        ts=$(stat -c %y "${d%/}" 2>/dev/null)
        [ -n "$ts" ] || continue
        printf "%s\t%s\t%s\n" "backfill" "$ts" "${d%/}" > "$root/.records/$n"
        printf "%s\t%s\tkind=record-backfill\ttree=%s\tlast_write=%s\n" \
            "$(date -Iseconds)" "$(uname -n)" "$n" "$ts" >> "$logroot/cleanup.log"
        added=$((added + 1))
    done
    echo "[camel-remote] creation records: wrote $added for checkouts that had none"
}

# --- end host cleanup guard ---
'@
    if ($CleanupOnly) {
        # The scheduled cleanup's host half: the same sweeps a run performs, run on their own. No
        # checkout lock, build slot or test slot is taken, and nothing is built or measured.
        $cleanupRunId = "cleanup-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
        $cleanupOnlyScript = @'
: "${HOME:=$(getent passwd "$(id -un)" | cut -d: -f6)}"
__CLEANUP_GUARD__
backfill_records "$HOME/__WORKROOT__"
cleanup_host_checkouts "$HOME/__WORKROOT__" '__LIVE_NAMES__' '__LIVE_TRUSTED__' '__BARE_LEAF__'
cleanup_staging_refs "$HOME/__BARE_REPO__" '__STAGING_KEEP__' '__STAGING_FLAG__' '360'
cleanup_camel_scratch "$HOME/__BARE_REPO__" '1440' '__CLEANUP_ID__'
cleanup_remote_scratch '1440' 'False'
host_tool="$HOME/__WORKROOT__/bin/host-slots.sh"
if [ -f "$host_tool" ]; then
    CAMEL_CHECKOUT_ROOT="$HOME/__WORKROOT__" bash "$host_tool" retained-enforce >&2 || true
    bash "$host_tool" cleanup-labels "$HOME/__WORKROOT__/.slots" 1440 >&2 || true
    bash "$host_tool" cleanup-tmp "$HOME/__WORKROOT__" 1440 >&2 || true
fi
reclaim_readings "$HOME/__WORKROOT__/.readings" '__READINGS_REFS__' '__READINGS_TRUSTED__' '2' 'False' "$HOME/__WORKROOT__/.records"
echo "[camel-remote] cleanup-only: host sweeps finished"
'@
        $cleanupOnlyScript = $cleanupOnlyScript.Replace('__CLEANUP_GUARD__', $cleanupGuard).
            Replace('__WORKROOT__', $cfg.hostWorkRoot).
            Replace('__BARE_REPO__', $cfg.hostBareRepo).
            Replace('__BARE_LEAF__', $bareLeaf).
            Replace('__LIVE_NAMES__', ($liveNames -join ' ')).
            Replace('__LIVE_TRUSTED__', $liveTrustedFlag).
            Replace('__STAGING_KEEP__', ($stagingKeep -join ' ')).
            Replace('__STAGING_FLAG__', $stagingKeepFlag).
            Replace('__CLEANUP_ID__', $cleanupRunId).
            Replace('__READINGS_REFS__', ($readingsRefNames -join ' ')).
            Replace('__READINGS_TRUSTED__', $readingsRefTrustedFlag).
            Replace('__NAME__', $name)
        $cleanupOnlyScript = $cleanupOnlyScript -replace "`r`n", "`n"
        # The script is too long for one Windows command line, and a PowerShell pipeline into ssh does not
        # close stdin while ssh waits for it: send it as a file and run that file, then remove it.
        $cleanupScriptFile = Join-Path $scratch 'cleanup-only.sh'
        Set-Content -LiteralPath $cleanupScriptFile -Value $cleanupOnlyScript -Encoding utf8 -NoNewline
        $remoteCleanup = "/tmp/camel-remote-$name-$($run.runId)-cleanup.sh"
        $cleanupCopied = @(& $scpExe -q $script:CamelAliveOptions $cleanupScriptFile "${sshHost}:$remoteCleanup" 2>&1)
        if ($LASTEXITCODE -ne 0) {
            foreach ($cleanupLine in $cleanupCopied) { if ("$cleanupLine".Trim()) { Write-Host "[camel-remote] $cleanupLine" } }
            Write-Host '[camel-remote] the cleanup script could not be copied to the host'
            exit 2
        }
        $cleanupWait = Start-CamelWait -LimitSeconds 3600 -What "the host cleanup pass (ssh)" -Where "the host's checkouts and readings on $sshHost"
        try {
            $cleanupOut = @(& $sshExe $script:CamelAliveOptions $sshHost "bash '$remoteCleanup'" 2>&1 | ForEach-Object { "$_" })
        } finally {
            & $sshExe $script:CamelAliveOptions $sshHost "rm -f '$remoteCleanup'" 2>&1 | Out-Null
            Stop-CamelWait $cleanupWait
        }
        $cleanupExit = $LASTEXITCODE
        foreach ($cleanupLine in $cleanupOut) { Write-Host "[camel-remote] $cleanupLine" }
        exit $cleanupExit
    }
    # The run's end when its reader is gone, and a host-side copy of what the run said. Single-quoted
    # so the fragment is bash exactly as written; internal/tools/camel-remote-orphan.test.ps1 extracts
    # and runs it. `orphan_dir` is set by the line before it in the remote script.

    # The reading's escape copy, from one function for both callers (see
    # `camel-remote-fetch.ps1#New-CamelSaveReadingsCommand`): the run directories this run wrote are
    # saved beside the checkout, so a reading is still there after the scratch and the checkout are
    # gone -- and the ones an earlier run left in `test/results/log` are not copied along with them.
    # The paths are bare shell expressions and the function quotes them; quoting them here as well is
    # what reached the shell as a literal `"$R/.readings-newer-than"`, which `-nt` answered "true" for
    # (a path that never exists) and which copied the whole log on every run.
    # Inserted as a variable, so the bash it carries is exactly as that function wrote it.
    $saveReadings = New-CamelSaveReadingsCommand -LogRoot '$R/test/results/log' -ReadingsRoot '$readings' -RunId $runName -Newer '$R/.readings-newer-than'

    # The roots the build reads, from the one list the stamp is computed over (scripts/common.js).
    $buildInfoRoots = (& node --input-type=module -e "import('$([uri]::new((Join-Path $PSScriptRoot '..\..\scripts\common.js')).AbsoluteUri)').then((m) => console.log(m.BUILD_INFO_ROOTS.join(' ')))")
    if ($LASTEXITCODE -ne 0 -or -not $buildInfoRoots) { throw 'camel-remote: could not read BUILD_INFO_ROOTS from scripts/common.js' }
    # What this run reads, for the install lock's waiting line: the plan it names, or the selector
    # when the plan is chosen by the change; empty for a run that only builds. The line is read from
    # this run's run.sh by host-slots.sh, so it names the run that holds a reading.
    $planLabel = if (@($Plan | Where-Object { $_ }).Count -gt 0) {
        (@($Plan | Where-Object { $_ }) -join ', ')
    } elseif ($Changed) {
        '-Changed'
    } elseif ($UpdateAstHashes) {
        '-UpdateAstHashes'
    } elseif (@($Check).Count -gt 0) {
        '-Check ' + (@($Check) -join ', ')
    } else {
        ''
    }
    $remoteScript = @"
set -u
$slotPrioritySh
$waitNoticeSh
# The note naming the install link this run may put in its checkout (out/<tag> toward an install it
# found or a kept copy), read by the guard's endings when the normal exit, which removes the link
# itself, is not reached. Set before the guard, whose watchdog is a child and reads it from there.
orphan_out_link='$remoteScratch/out-link'
orphan_run_id='$($run.runId)'
orphan_dir="`$HOME/$($cfg.hostWorkRoot)/.remote-runs"
$orphanGuard
# The run's scratch, so the exit trap removes it on the ways out that never reach the 'rm -rf'
# beside 'exit' (a signal, the watchdog's end, an early refusal).
orphan_scratch='$remoteScratch'
# Where this run's output lives on this host, said before anything else runs. If the workstation side
# is killed, the ssh pipe and this script's own session go with it -- but the guard's copy keeps
# writing to ``~/<workroot>/.remote-runs/<stamp>.out`` and nothing else does: the run's scratch
# directory is removed when the run ends, that directory is not. Printing the path here means the
# last line a person saw names the file that still holds the whole run (``[SUMMARY]``, stack, exit
# code), rather than leaving a person to find out what happened by running it again. The script that
# was executed is kept under the same stamp (``<stamp>.sh``): a failure on one of its own lines can be
# read afterwards instead of being guessed at from the log's order.
[ -n "`${orphan_copy:-}" ] && echo "[camel-remote] this run's output is kept on the host at `$orphan_copy (the .err and the script itself beside it), also after this connection is gone`${orphan_script:+ -- the script: `$orphan_script}"
# The host's half of -TracePhases: one monotonic mark per segment of "get this checkout to the run's
# commit". Nothing is printed unless the caller asked, and the mark is taken at the line *after* the
# work it names -- so a segment's duration is the distance between two marks. ``date +%s%N`` is
# wall-clock, not monotonic, so a clock step between two marks shows up as a negative segment; that
# reads as "not measured" in the summary rather than as a fast segment.
phase_start_ns=`$(date +%s%N)
phase_mark() {
    [ '$($TracePhases.IsPresent)' = 'True' ] || return 0
    echo "PHASE_MARK `$1 `$(( (`$(date +%s%N) - phase_start_ns) / 1000000 ))"
}
phase_mark script-start
# >>> stage_clock
# Where this run's seconds went, on one line, in every run: the build's own clock says what the build
# cost, and a run can spend several times that around it. ``stage_end`` names the stage that has just
# finished; its length is the time since the previous one.
stage_prev=`$(date +%s)
stage_line=''
stage_end() {
    stage_now=`$(date +%s)
    stage_line="`${stage_line:+`$stage_line, }`$1 `$(( stage_now - stage_prev )) s"
    stage_prev=`$stage_now
}
# <<< stage_clock
R=`$HOME/camel-work/$name
# One lock per checkout, taken before anything touches the tree and released only at the end: two
# runs against the same checkout must not overlap at all, because the second one's build replaces
# out/latest underneath the first one's tests (2026-11-03: that, not the load, is what made a
# concurrent run exit 1 with a plan half-run). The key is a checksum of the path, so a name with
# spaces or a longer path cannot produce an invalid lock file name.
tree_key=`$(printf '%s' "`$R" | cksum | cut -d' ' -f1)
# The same notion of "this tree" names the install a build keeps for it (``internal/tools/host-slots.sh``:
# ``retain``): the checkout's name and the checksum of its path, taken here, before a build moves ``R`` into
# a slot's tree.
retain_key="`$(basename "`$R")-`$tree_key"
tree_lock="/tmp/camel-tree-`$tree_key.lock"
# Opened for append: opening must not erase the record of the run that holds the lock, which is what
# a waiter reads. The record carries the host, the holder's pid, when it took the lock, the run it
# belongs to and the command line that started it: "held by pid 1234" does not name the machine, the
# person, the lane or the command, and a run that waits an hour without a name in its output is a
# queue nobody can act on. The host leads because the question "who holds this checkout" is asked
# from another machine as often as from this one -- a lock lives in one host's ``/tmp``, and a lane
# reading its own output has no other way to tell which machine is holding the tree it wants.
tree_holder() {
    local rec host pid since run cmd
    rec=`$(head -n 1 "`$tree_lock" 2>/dev/null)
    # A record written before the host was recorded still parses: the host is the field that goes
    # missing, never the pid.
    host=`$(printf '%s' "`$rec" | sed -n 's/^host=\([^ ]*\).*/\1/p')
    pid=`$(printf '%s' "`$rec" | sed -n 's/.* pid=\([0-9][0-9]*\).*/\1/p')
    since=`$(printf '%s' "`$rec" | sed -n 's/.* since=\([^ ]*\).*/\1/p')
    run=`$(printf '%s' "`$rec" | sed -n 's/.* run=\([^ ]*\).*/\1/p')
    cmd=`$(printf '%s' "`$rec" | sed -n 's/.* cmd=\(.*\)`$/\1/p')
    if [ -z "`$pid" ]; then
        printf 'no holder record in %s' "`$tree_lock"
        return
    fi
    # The process answers for itself while it is alive: the record is a sentence about when the lock
    # was taken, the command line in /proc is what is running now.
    if [ -r "/proc/`$pid/cmdline" ]; then
        cmd=`$(tr '\0' ' ' < "/proc/`$pid/cmdline" | cut -c1-240)
    fi
    if kill -0 "`$pid" 2>/dev/null; then
        printf 'host=%s pid=%s since=%s run=%s cmd=%s (running)' "`${host:-?}" "`$pid" "`${since:-?}" "`${run:-?}" "`${cmd:-?}"
    else
        printf 'host=%s pid=%s since=%s run=%s cmd=%s (that pid is gone: a process it started may still hold the lock)' "`${host:-?}" "`$pid" "`${since:-?}" "`${run:-?}" "`${cmd:-?}"
    fi
}
# Which processes have the lock file open, named by pid and command. 'flock' says the lock is taken
# and the record in the file says which run took it; neither says who is holding it *now*. Those are
# different facts exactly when the run has died and something it started lives on: the record names a
# pid that is gone, the lock is still held, and a message that stops there leaves a reader nothing to
# act on. Reading the descriptor out of /proc answers it: whoever has this file open is what keeps it
# held.
# Only fd 6 and above are looked at, because that is the number this shell opens the lock as and
# every child inherits it under that number; nothing here opens a descriptor above 5.
tree_lock_holders() {
    local ino pid list="" out="" mine d l
    # The kernel's own table is asked first: ``/proc/locks`` names a FLOCK entry by the pid that holds it
    # and by the inode it is taken on, so it answers "who keeps this lock held" rather than "which run
    # wrote the record". It also cannot name this shell: a reader that has the file open without the
    # lock is not in that table at all.
    ino=`$(stat -c %i "`$tree_lock" 2>/dev/null)
    if [ -n "`$ino" ]; then
        list=`$(awk -v ino="`$ino" '`$2 == "FLOCK" { n = split(`$5, f, ":"); if (f[n] == ino) print `$4 }' /proc/locks 2>/dev/null | paste -sd' ' -)
    fi
    if [ -z "`$list" ]; then
        # No entry in that table: the descriptors are read instead. This shell's own tree is left out
        # -- it holds the file open for the attempt that just failed, and the scan's subshells hold it
        # too, so reporting either would name the reader as a holder. The table above is what names a
        # holder that happens to be a descendant of this shell.
        mine=" `$(orphan_descendants "`$`$" "") `$`$ "
        for d in /proc/[0-9]*/fd; do
            pid=`${d#/proc/}; pid=`${pid%/fd}
            case "`$mine" in *" `$pid "*) continue;; esac
            for l in "`$d"/*; do
                if [ "`$(readlink "`$l" 2>/dev/null)" = "`$tree_lock" ]; then
                    case " `$list " in *" `$pid "*) ;; *) list="`$list `$pid";; esac
                    break
                fi
            done
        done
    fi
    for pid in `$list; do
        out="`$out `$pid(`$(tr '\0' ' ' < "/proc/`$pid/cmdline" 2>/dev/null | cut -c1-100))"
    done
    if [ -n "`$out" ]; then printf '%s' "`${out# }"; else printf 'none'; fi
}
# What a run that cannot get the checkout prints: who the record names, and who is actually on the
# lock. When the record's pid is gone and something still holds the lock, those holders are the whole
# answer -- naming them is what turns a message into an action, so the sentence says so and names them.
tree_busy_note() {
    local rec_pid holders
    rec_pid=`$(printf '%s' "`$(head -n 1 "`$tree_lock" 2>/dev/null)" | sed -n 's/.* pid=\([0-9][0-9]*\).*/\1/p')
    holders=`$(tree_lock_holders)
    if [ "`$holders" = none ]; then
        printf 'the lock is held, and no process on this host shows it: the holder is not in this host process table, or this user cannot see it. What was written when the lock was taken is below, and it is not the holder: %s' "`$(tree_holder)"
        return
    fi
    printf '%s; processes on the lock: %s' "`$(tree_holder)" "`$holders"
    if [ -n "`$rec_pid" ] && ! kill -0 "`$rec_pid" 2>/dev/null; then
        printf ' -- the run that took the lock is gone and these are what keep it: end them and this checkout frees'
    fi
}
exec 6>>"`$tree_lock"
tree_wait_started_ns=`$(date +%s%N)
if ! flock -n 6; then
    # A checkout is one run's at a time. Waiting is what a caller asks for; the default is to stop
    # here and say who holds it, because a run that silently queues for half an hour reads exactly
    # like a run that is building.
    if [ '$($QueueOnTreeLock.IsPresent)' != 'True' ]; then
        echo "[camel-remote] this checkout is busy: another run holds its lock, and this run did not ask to wait for it (-QueueOnTreeLock): `$(tree_busy_note)"
        echo "HOST_LOCK_HOLDER=`$(tree_holder)"
        echo "HOST_LOCK_HOLDERS=`$(tree_lock_holders)"
        echo "HOST_CHECKOUT_WAIT_MS=`$(( (`$(date +%s%N) - tree_wait_started_ns) / 1000000 ))"
        echo 'HOST_NOSLOT=checkout'
        echo "[camel-remote] to end it: internal/tools/camel-remote.ps1 -Cancel -Path '<a local tree>' -CancelCheckout '$name' -- the lock records: `$(tree_holder)"
        exit 4
    fi
    echo "[camel-remote] this checkout is held; waiting for it (-QueueOnTreeLock, at most $SlotWaitSeconds s): `$(tree_busy_note)"
    wait_notice_begin "the checkout lock of $name" "`$tree_lock, at most $SlotWaitSeconds s"
    tree_waited=0
    while ! flock -n 6; do
        if [ "`$tree_waited" -ge '$SlotWaitSeconds' ]; then
            wait_notice_stop
            echo "[camel-remote] no slot on this checkout within $SlotWaitSeconds s (-SlotWaitSeconds): stopped at the checkout lock, waiting for the lock file `$tree_lock for `$(wait_notice_seconds) s; it is held by: `$(tree_busy_note)"
            echo "HOST_LOCK_HOLDER=`$(tree_holder)"
        echo "HOST_LOCK_HOLDERS=`$(tree_lock_holders)"
            echo "HOST_CHECKOUT_WAIT_MS=`$(( (`$(date +%s%N) - tree_wait_started_ns) / 1000000 ))"
            echo 'HOST_NOSLOT=checkout'
        echo "[camel-remote] to end it: internal/tools/camel-remote.ps1 -Cancel -Path '<a local tree>' -CancelCheckout '$name' -- the lock records: `$(tree_holder)"
            exit 4
        fi
        sleep 5
        tree_waited=`$((tree_waited + 5))
    done
    wait_notice_end
fi
tree_previous_record=`$(head -n 1 "`$tree_lock" 2>/dev/null || true)
printf 'host=%s pid=%s since=%s run=%s cmd=%s\n' "`$(uname -n)" "`$`$" "`$(date -u +%Y-%m-%dT%H:%M:%SZ)" '$($run.runId)' "`$(tr '\0' ' ' < "/proc/`$`$/cmdline" | cut -c1-240)" > "`$tree_lock"
tree_wait_ms=`$(( (`$(date +%s%N) - tree_wait_started_ns) / 1000000 ))
# The local side takes this wait out of the transfer it reports: the clock it reads transfer by runs
# from the start to the sync marker, and this wait sits inside that span.
echo "HOST_CHECKOUT_WAIT_MS=`$tree_wait_ms"
phase_mark lock
C=`$HOME/$($cfg.hostClangEnv)
V=`$HOME/$($cfg.hostBuildEnv)
B=`$HOME/$($cfg.hostBenchEnv)
$cleanupGuard
stage_end checkout-lock
# The sweep walks every checkout on the host, and what it removes is hours old: once in half an hour
# is enough for all runs together, and a run that finds a recent sweep, or one under way, goes on. The
# free-space guard below is not part of it and runs every time.
sweep_stamp="`$HOME/$($cfg.hostWorkRoot)/.last-sweep"
exec 8>>"`$sweep_stamp.lock"
if [ -z "`$(find "`$sweep_stamp" -mmin -30 2>/dev/null)" ] && flock -n 8; then
    backfill_records "`$HOME/$($cfg.hostWorkRoot)"
    cleanup_host_checkouts "`$HOME/$($cfg.hostWorkRoot)" '$($liveNames -join ' ')' '$liveTrustedFlag' '$bareLeaf'
    cleanup_staging_refs "`$HOME/$($cfg.hostBareRepo)" '$($stagingKeep -join ' ')' '$stagingKeepFlag' '360'
    cleanup_camel_scratch "`$HOME/$($cfg.hostBareRepo)" '1440' '$($run.runId)'
    cleanup_remote_scratch '1440' '$($DryRun.ToString())'
    touch "`$sweep_stamp"
else
    echo '[camel-remote] host sweep: one ran within the last half hour or is running; not repeated'
fi
exec 8>&-
stage_end host-sweep
phase_mark cleanup
# Other runs' scratch directories in /tmp are swept by the sweep above (cleanup_remote_scratch), by
# the same rule as every other old thing it removes: this account's, its run gone, a day old.
freekb=`$(df -P -k "`$HOME" 2>/dev/null | awk 'NR==2{print `$4}')
# The reading this line prints is the free space, because that is what decides whether a build may
# start, and ``df`` answers it without walking the tree. The footprint of the checkouts is not measured
# here: it walked every file under ~/camel-work (~50 s on a loaded host, once per run) for a number
# that nothing gates on, and on a full disk those walks were what kept the run from starting.
# ``[ "" -lt <the bound> ]`` is an error, not a small number: bash takes the else branch and the disk
# guard silently does not run, which is a broken reading that looks like "there is room". Say so
# instead, and never print the empty answer as '0 GB free'.
case "`$freekb" in
    ''|*[!0-9]*)
        echo "[camel-remote] host: free space unknown (df answered '`$freekb'); the low-disk guard did not run"
        ;;
    *)
        echo "[camel-remote] host: `$((freekb/1048576)) GB free (a run needs '$($MinFreeGb)' GB)"
        # The installs kept for earlier builds go first, oldest first, not one a reading holds and not a
        # promotion's: a build can make them again, and a refusal here must not stand beside a hundred
        # gigabytes of them. The tool is the one in this checkout, or in another when this one is new.
        if [ "`$freekb" -lt '$($ReclaimBelowGb * 1048576)' ]; then
            echo "[camel-remote] NOTICE: host free space is below the '$($ReclaimBelowGb)' GB line; kept installs and idle readings may be reclaimed before a build"
        fi
        build_room_gib=`${CAMEL_BUILD_FREE_GIB:-45}
        if [ "`$freekb" -lt "`$((build_room_gib * 1048576))" ] && [ '$($DryRun.ToString())' != True ]; then
            for room_tool in "`$R/internal/tools/host-slots.sh" "`$HOME/$($cfg.hostWorkRoot)"/*/internal/tools/host-slots.sh; do
                [ -f "`$room_tool" ] || continue
                bash "`$room_tool" make-room "`$HOME" "`$((build_room_gib * 1048576))" ||
                    echo "[camel-remote] WARNING: under `$build_room_gib GB free even after letting go of the installs kept for earlier builds"
                break
            done
            freekb=`$(df -P -k "`$HOME" 2>/dev/null | awk 'NR==2{print `$4}')
            echo "[camel-remote] host: `$((freekb/1048576)) GB free after letting go of kept installs"
        fi
        # Under the reclaim threshold (``-ReclaimBelowGb``, never lower than ``-MinFreeGb``) the reclaim runs
        # before the verdict: what is idle on this host is often
        # enough, and a guard whose only advice is "go and run -Clean" turns one lane's disk problem into
        # every lane's afternoon. The reading is taken again afterwards, because what decides whether the
        # build may start is the free space now, not the number that asked for the reclaim.
        # The reclaim walks the checkouts and the readings, minutes at a time, and what it may take is
        # hours old. A host that stays under the threshold would pay that in every run, so above the
        # bound that refuses a build it runs once in half an hour for all runs together; under that
        # bound it always runs.
        reclaim_stamp="`$HOME/$($cfg.hostWorkRoot)/.last-reclaim"
        reclaim_due=yes
        exec 8>>"`$reclaim_stamp.lock"
        if [ "`$freekb" -ge '$($MinFreeGb * 1048576)' ] && [ '$($DryRun.ToString())' != True ]; then
            if [ -n "`$(find "`$reclaim_stamp" -mmin -30 2>/dev/null)" ] || ! flock -n 8; then reclaim_due=''; fi
        fi
        if [ -n "`$reclaim_due" ] && [ "`$freekb" -lt '$([Math]::Max($MinFreeGb, $ReclaimBelowGb) * 1048576)' ]; then
# The retention is ``internal/tools/reclaim-runs.sh``'s (``retention_days=2``, its line 24) and it is the
# same literal at both places; the two comments name each other instead of a shared file, because the
# host has no checkout of this tree to read one from.
reclaim_readings "`$HOME/$($cfg.hostWorkRoot)/.readings" '$($readingsRefNames -join ' ')' '$($readingsRefTrustedFlag)' '2' '$($DryRun.ToString())' "`$HOME/$($cfg.hostWorkRoot)/.records"
            reclaim_idle_checkouts "`$HOME/$($cfg.hostWorkRoot)" '360' '$name' '$($DryRun.ToString())'
            [ '$($DryRun.ToString())' = True ] || touch "`$reclaim_stamp"
            freekb=`$(df -P -k "`$HOME" 2>/dev/null | awk 'NR==2{print `$4}')
            echo "[camel-remote] host: `$((freekb/1048576)) GB free after the reclaim (a run needs '$($MinFreeGb)' GB)"
            if [ '$($DryRun.ToString())' = True ]; then echo '[camel-remote] -DryRun: the reclaim above was a reading, not a removal; stopping before the build'; exit 3; fi
            if [ "`$freekb" -lt '$($MinFreeGb * 1048576)' ]; then
                echo "[camel-remote] refusing to build: `$((freekb/1048576)) GB free on the host after the reclaim, under the '$($MinFreeGb)' GB this run needs. The five directories under ~/$($cfg.hostWorkRoot) that hold the most, on this file system only (a reading: nothing was removed):"
                du -skx "`$HOME/$($cfg.hostWorkRoot)"/*/ 2>/dev/null | sort -rn | head -5 | while read -r held dir; do
                    echo "[camel-remote]   `$((held/1024)) MB  `$(basename "`$dir")"
                done
                echo '[camel-remote] those directories belong to the runs that made them: run -Clean on the trees that are done'
                exit 3
            fi
        fi
        exec 8>&-
        ;;
esac
# -DryRun never builds, whatever the disk reading was: over the threshold there was nothing to reclaim
# above, and an unreadable reading skipped the guard; either way the run stops here instead of going on
# to the build it was asked only to describe.
if [ '$($DryRun.ToString())' = True ]; then echo '[camel-remote] -DryRun: nothing to reclaim; stopping before the build'; exit 3; fi
phase_mark size
stage_end disk-guard
mkdir -p "`$R"
# The creation record this sweep and every later sweep judge by (rule 12), written before the
# clone because this is the line that creates the checkout. A run that takes over a checkout
# created before this record existed adopts it here: the run knows the directory is real and in
# use, which is exactly the reading the sweep cannot take from the outside.
mkdir -p "`$HOME/$($cfg.hostWorkRoot)/.records"
printf '%s\t%s\t%s\n' '$($run.runId)' "`$(date -Is)" "`$R" > "`$HOME/$($cfg.hostWorkRoot)/.records/`$(basename "`$R")"
phase_mark records
# ``git clone`` refuses a non-empty destination, and a half-removed checkout (a leftover tmp/ or
# test/results/) leaves exactly that: on 2026-10-24 a lane's run died with exit 2 because the
# destination existed without a ``.git``. Clear the path first; the branch's content comes from the
# bare repository and the patch below, so nothing of value is in the way.
# What must not be cleared is the shared staging bare itself: on 2026-11-23 a lane cleared
# ``~/camel-work/Camel.git`` while clearing a temporary checkout, and every lane pushes through it.
if [ -f "`$R/HEAD" ] && [ -d "`$R/objects" ]; then
    echo "[camel-remote] refusing to clear `$R: it is a bare repository (the shared staging remote is $bare)"; exit 2
fi
if [ ! -d "`$R/.git" ]; then rm -rf "`$R"; mkdir -p "`$R"; git clone -q "$bare" "`$R" || { echo '[camel-remote] clone failed'; exit 2; }; fi
phase_mark clone
stage_end clone
cd "`$R" || exit 2
# This checkout is the tool's own tree and the run holding the lock above is its only user, so every
# run puts it back on the commit it reads, whichever path gets it there: whatever an earlier run, a
# probe or a person left in it (a modified tracked file, an untracked file) is discarded and named.
# What the fast path below skips is the fetch and the forced checkout, and nothing else.
# ``build`` and ``out`` are the checkout's own products and stay. The list is read with ``-unormal``
# (the mode is attached to the flag; ``-u normal`` would take "normal" for a path and list nothing)
# before anything is removed, so the sentence names what is about to go; for a tree that already is
# the commit the list is empty and nothing is printed.
note_tree_leftovers() {
    note_dir=`$1
    note_sha=`$2
    note_owner=`${3:-}
    # A run gives its slot back before it ends: for the seconds its shell takes to finish, its pid is
    # alive and the tree is no longer its own. 'released' says the record is of such a run.
    note_released=`${4:-}
    note_pending=`$(git -C "`$note_dir" status --porcelain -unormal 2>/dev/null | grep -vE '^.. "?(build|out)/?"?`$' || true)
    restored_note=''
    if [ -n "`$note_pending" ]; then
        note_count=`$(printf '%s\n' "`$note_pending" | wc -l | tr -d ' ')
        note_shown=`$(printf '%s\n' "`$note_pending" | awk 'NR<=10 { printf "%s%s", (NR>1 ? ", " : ""), substr(`$0, 4) }')
        [ "`$note_count" -gt 10 ] && note_shown="`$note_shown, +`$((note_count - 10)) more"
        restored_note="restoring `$note_dir to `$note_sha: discarding `$note_count change(s): `$note_shown"
        if [ -n "`$note_owner" ]; then
            note_owner_run=`$(printf '%s' "`$note_owner" | sed -n 's/^host=[^ ]* pid=[0-9][0-9]* since=[^ ]* run=\([^ ]*\).*/\1/p')
            note_owner_pid=`$(printf '%s' "`$note_owner" | sed -n 's/^host=[^ ]* pid=\([0-9][0-9]*\) .*/\1/p')
            if [ -n "`$note_owner_run" ] && [ -n "`$note_owner_pid" ]; then
                if [ "`$note_released" = released ]; then
                    restored_note="`$restored_note (left by run `$note_owner_run, pid `$note_owner_pid, which had given the slot back)"
                elif kill -0 "`$note_owner_pid" 2>/dev/null; then
                    restored_note="`$restored_note (left by run `$note_owner_run, pid `$note_owner_pid, which is still running)"
                else
                    restored_note="`$restored_note (left by run `$note_owner_run, pid `$note_owner_pid, which has ended)"
                fi
            else
                restored_note="`$restored_note (no holder record names the run that left them)"
            fi
        else
            restored_note="`$restored_note (no holder record names the run that left them)"
        fi
        echo "[camel-remote] `$restored_note"
    fi
}
# What a run starts without: files nobody committed, and the module cache earlier runs left beside
# the test sources. Git ignores that cache, so the first clean passes it by, and a case started with
# an empty cache of its own still reads the container beside its source: a left one makes it a hit.
# The caches of the build and of the install are not under test/ and stay.
clean_checkout_tree() {
    git clean -qfd -e build -e out || return 1
    git ls-files -z --others --ignored --exclude-standard -- ':(glob)test/**/__cmc__/**' |
        xargs -0 -r rm -f -- || return 1
}
restore_checkout_tree() {
    note_tree_leftovers "`$R" "`$1" "`${tree_previous_record:-}"
    git reset -q --hard "`$1" || return 1
    clean_checkout_tree || return 1
}
cur=`$(git rev-parse HEAD 2>/dev/null || true)
phase_mark fastpath
if [ "`$cur" = '$headSha' ] && [ ! -s '$remoteScratch/changes.patch' ] && [ ! -f '$remoteScratch/untracked.tar' ]; then
    if ! restore_checkout_tree '$headSha'; then
        echo "[camel-remote] the host checkout could not be restored to $headSha in `$R -- nothing was built or planned. Run -Clean and re-run"
        exit 8
    fi
    # The same sentence goes into the run's provenance line (test/tools/provenance.mjs: treeRestoredMark).
    export CAMEL_TREE_RESTORED="`$restored_note"
    echo '[camel-remote] checkout already at this commit, with nothing to apply'
else
    $keptGeneratedStage
    # Updating the host checkout is not a measurement, and its failures must not read like one. A
    # git fetch here writes every branch of the staging bare into refs/remotes/origin/*; when this
    # checkout still holds refs/remotes/origin/tmp as a file (a lane branch named tmp/... was
    # renamed after it was fetched) and the bare now has refs/heads/tmp/<leaf>, git refuses with
    # "cannot lock ref refs/remotes/origin/tmp/<leaf>: refs/remotes/origin/tmp exists" and exits 1.
    # That used to arrive as a bare "|| exit 2" with git's message buried among the run's lines:
    # the summary then read state=read buildJobs=not built planJobs=no plan exit 2, which is the
    # shape of a build that gave no verdict, and readers went looking at the build and at the lane.
    # It is neither: nothing was built and nothing was planned. Git's own first line goes out first,
    # then one line saying what failed and that it is the checkout update, then git's rest verbatim;
    # the exit is 8, its own class (2 stays "the worktree, the push or the transfer failed").
    wait_notice_begin "the host checkout's git fetch" "`$R, remote origin = the staging repository, ref ${scratchRef}"
    fetch_failed=''
    fetch_out=`$(git fetch -q origin 2>&1 && git fetch -q origin "+${scratchRef}:${scratchRef}" 2>&1) || fetch_failed=1
    wait_notice_end
    if [ -n "`$fetch_failed" ]; then
        echo "[camel-remote] `$(printf '%s\n' "`$fetch_out" | head -n 1)"
        echo "[camel-remote] the host checkout could not be updated: git fetch failed in `$R -- this is the checkout update, not the build and not the lane's change; nothing was built or planned. A stale refs/remotes/origin entry (a branch renamed from tmp/<leaf> to tmp-<leaf>) is the usual cause: run -Clean and re-run"
        printf '%s\n' "`$fetch_out" | sed 's/^/[camel-remote]   /'
        exit 8
    fi
    phase_mark fetch
    stage_end fetch
    wait_notice_begin "the host checkout's git checkout" "`$R, branch '$branch' at ${scratchRef}, index lock `$R/.git/index.lock"
    checkout_failed=''
    checkout_out=`$(git checkout -q -f -B '$branch' '$scratchRef' 2>&1) || checkout_failed=1
    wait_notice_end
    if [ -n "`$checkout_failed" ]; then
        echo "[camel-remote] `$(printf '%s\n' "`$checkout_out" | head -n 1)"
        echo "[camel-remote] the host checkout could not be updated: the forced checkout of '$branch' failed in `$R -- this is the checkout update, not the build and not the lane's change; nothing was built or planned. Run -Clean and re-run"
        printf '%s\n' "`$checkout_out" | sed 's/^/[camel-remote]   /'
        exit 8
    fi
    git reset -q --hard || true
    # This checkout keeps the run's ref only while it is being put on it: the checkout is reused by
    # every run of the branch this checkout is on, so a name per run would leave one local ref per run
    # here for good.
    git update-ref -d '$scratchRef' 2>/dev/null || true
    phase_mark checkout
    clean_checkout_tree || true
    phase_mark clean
    if [ -s '$remoteScratch/changes.patch' ]; then git apply --whitespace=nowarn '$remoteScratch/changes.patch' || { echo '[camel-remote] patch did not apply'; exit 2; }; fi
    # ``-m``: an unpacked file gets this host's time, not the one it had on the sending machine. With
    # that time a file could be older than the object built from its previous content, and the
    # build would keep the stale object (the build also compares content: scripts/common.js
    # touchChangedSources).
    if [ -f '$remoteScratch/untracked.tar' ]; then tar -xmf '$remoteScratch/untracked.tar' -C "`$R" || exit 2; fi
    phase_mark apply
fi
$fetchStamp
# --- the tree under test, as it was handed over -----------------------------
# The baseline for 'tree_probe' below, taken once the tree is in the state this run asked for: the
# commit, this run's own uncommitted change (the patch above), and its untracked files. A porcelain
# line that shows up in a later reading but not in this one was written *during* this run, which is
# the question -- a lane's own dirty tree is its business, not the build's doing.
tree_handover='$remoteScratch/tree-handover'
git -C "`$R" status --porcelain --untracked-files=no > "`$tree_handover" 2>/dev/null ||
    echo '[camel-remote] the hand-over listing could not be read; the tree probe below will say so'
phase_mark handover
stage_end checkout
# ``--untracked-files=no`` is the discrimination the whole probe rests on: build outputs are ignored or
# untracked by construction, so they never appear here, while the tracked generated files
# ('registry.tsv', 'semantic.cpp') are exactly what a generator that runs inside the build must not
# touch. Dropping the flag would turn the probe into noise about ``out/``, and a wall that reds on
# build outputs is one readers learn to skip.
tree_probe() {
    probe_stage=`$1
    probe_now='$remoteScratch/tree-now'
    probe_read=''
    # A reading that fails is taken again: the build behind it is long, and one failed read of the
    # tree says nothing about the tree. Git's own words go out with the last
    # failure, on standard output like the verdict: a caller's log need not hold the other stream.
    for probe_try in 1 2 3; do
        if probe_said=`$(git -C "`$R" status --porcelain --untracked-files=no 2>&1 > "`$probe_now"); then probe_read=1; break; fi
        [ "`$probe_try" = 3 ] || sleep 3
    done
    if [ -z "`$probe_read" ]; then
        echo "[TREE] state=unread stage=`$probe_stage: git status could not be read in `$R, so whether this is still the tree the run was given is not known; an unread probe is not a clean tree"
        printf '%s\n' "`$probe_said" | sed 's/^/[TREE]   git: /'
        echo "TREE_STATE=unread stage=`$probe_stage"
        return 2
    fi
    probe_said=`$(grep -vxF -f "`$tree_handover" "`$probe_now" 2>&1 > "`$probe_now.new")
    probe_grep=`$?
    if [ "`$probe_grep" -gt 1 ]; then
        echo "[TREE] state=unread stage=`$probe_stage: the hand-over listing could not be compared (grep exit `$probe_grep: `$probe_said)"
        echo "TREE_STATE=unread stage=`$probe_stage"
        return 2
    fi
    # grep selected nothing (exit 1) is the clean reading, not a failure: every line was in the
    # hand-over listing, so nothing was written.
    if [ ! -s "`$probe_now.new" ]; then
        echo "TREE_STATE=clean stage=`$probe_stage"
        return 0
    fi
    echo "[TREE] state=dirty stage=`$probe_stage: this run wrote tracked files in the tree it is testing, so the tree it built and tested is not the tree it was given"
    sed 's/^/[TREE]   /' "`$probe_now.new"
    echo '[TREE] a build or a plan that writes a tracked file is the defect, not the file: fix the writer, regenerate, and commit the result -- never carry the dirty tree forward'
    echo "TREE_STATE=dirty stage=`$probe_stage"
    return 1
}
export PATH="`$HOME/$($cfg.hostLocalBin):`$B:`$V:`$C/bin:`$HOME/$($cfg.hostWorkRoot)/bin:`$PATH"
# The tree's ``camel`` binary needed a libstdc++ newer than the host's system one
# (GLIBCXX_3.4.31/32/35/36 not found), and only two things ever provided it: the plan step, through
# CAMEL_TEST_EXTRA_LIB_DIRS (the runner's own mechanism), and the -Check entries marked ``compiler``.
# Everything else in this script ran without it -- and so did every command a person typed over ssh
# by hand, which is the case that cost a lane half a night on 2026-11-03: the self-test's sweep
# fixture starts the binary itself, so all thirteen of its copies came back FAIL with ``pass: 0``,
# a shape that reads exactly like "the width followed its neighbours". It was not the width; the
# binary could not start. The root fix is in the install now -- a build from 26888783c on copies
# the toolchain's libstdc++.so.6 into its ``libs/`` and names it with a ```$ORIGIN`` rpath -- and the
# 15:35 the rule deleted those two per-stage exports. This one global export stays for
# the older installs still sitting in host checkouts; ```$C/lib`` stays after it, where it always was.
export CC=clang CXX=clang++
export LD_LIBRARY_PATH='$($cfg.hostLibStdCxxDir)'":`$C/lib:`${LD_LIBRARY_PATH:-}"
# (the generated shell runs under ``set -u``: an rpath written as a bare dollar-variable here would
#  abort the run, so this line names the thing and not the syntax).
echo "[camel-remote] libstdc++: a current build carries libs/libstdc++.so.6 and finds it by its own rpath; this export is for older builds only"
# CMAKE_BUILD_PARALLEL_LEVEL is not set here. It is the width the build got from the pool, and that is
# only known after the pool has handed it out: a flat 24 for every run is how two lawful builds filled
# 48 compile jobs on a 32-core host (load 88).
export CAMEL_HOME="`$R/out/$homeTag"
# The build's own three names, exported for every run of this script rather than left to the login
# shell: the build script reads ``CAMEL_SANITIZE`` (the tag it collects into and the stamp it writes),
# ``CAMEL_STACK_TRACE`` (a diagnostic build is a different build) and ``CAMEL_COMPILE_CHECK_ONLY``
# (the profile compile check: the Release configuration with CAMEL_PROFILE_BUILD=1 and every target),
# and the -NoBuild guard reads the same three when it compares an install's stamp with the tree -- a
# guard whose environment differed from the build's would refuse an install that is in fact this
# tree's.
# ``off``/``0`` is the ordinary build to ``scripts/common.js`` and nothing at all to ``CMakeLists.txt``.
export CAMEL_SANITIZE='$Sanitize'
export CAMEL_STACK_TRACE='$stackTraceFlag'
export CAMEL_COMPILE_CHECK_ONLY='$compileCheckFlag'
# The plan is pointed at the instrumented install below, once the slot's tree has a name: an install
# under out/sanitize-<value> is not the tag the runner names by default, and the name depends on the
# tree the build wrote into, not on the checkout this script started from.
# The plan's scratch is not named here: it follows the **test slot** (see "the test slot" below), so
# two runs of one lane in two test slots write their scratch under different roots and neither reads
# the other's half-written case. Naming it per checkout here was the one name a slot tree could not
# be shared across, which is why it went.
# A failed test's own output is echoed to the console only under this variable
# (test/tools/run-tests.mjs: printFailedOutput). Without it a red gate prints nothing but
# "expected exit 0, got 1", so the gate hands back a red with no reason in it -- 
# that hid "imports_all: median 92.8 ms exceeds ceiling 90 ms" behind a bare exit 1 for a day.
export CAMEL_TEST_SHOW_OUTPUT=1
# A gate run on a branch cut from a base that was already built compiles the same 600 translation
# units as the run before it. ccache turns those into cache hits across checkouts; the build script
# already knows how to use it (scripts/common.js: getCmakeCcacheFlags, CAMEL_USE_CCACHE=1), and CI
# enables it. The cache is per user and bounded; CCACHE_BASEDIR is the checkout, so the same source
# in another worktree hashes the same, and CCACHE_NOHASHDIR keeps the directory name out.
if command -v ccache >/dev/null 2>&1; then
    export CAMEL_USE_CCACHE=1
    export CCACHE_DIR="`$HOME/.cache/ccache-camel"
    export CCACHE_BASEDIR="`$R"
    export CCACHE_NOHASHDIR=true
    # Twenty gigabytes hold about two configurations of the tree, so lanes on different bases evict
    # each other and a build in a fresh checkout compiles from scratch. Forty is taken when the disk
    # under the cache has twice that free; otherwise the old bound stays, so the cache never fills it.
    # The directory and the bound are this run's own: a bare ccache -s reads the user's default cache
    # with the default bound, which is neither the cache this run fills nor the size it keeps it to.
    ccache_free_kb=`$(df -Pk "`$HOME" 2>/dev/null | awk 'NR == 2 { print `$4 }')
    if [ "`${ccache_free_kb:-0}" -gt 83886080 ]; then export CCACHE_MAXSIZE=40G; else export CCACHE_MAXSIZE=20G; fi
    echo "[camel-remote] ccache: `$(ccache --version | head -1), cache `$CCACHE_DIR, bound `$CCACHE_MAXSIZE"
fi
phase_mark ccache
# The split the plan runner prints: unless a build runs below, this run built nothing.
export CAMEL_GATE_BUILD_SECONDS=0
cd "`$R" || exit 2
# --- who else is on this host, and how loaded it was ------------------------
# The registry on the workstation holds one line per run, but a run cannot see the other ones from
# there: what a reading needs is the set that overlapped *this* run, reported by the machine that
# ran it. So each run leaves a one-line note on the host while it lives, and reads the other notes
# at its start and at its end. The note is not a lock and decides nothing -- the locks are below --
# it is the "who else was running" half of a duration that would otherwise be unattributable
# (load 15-42 is normal here, so a duration without its company is not comparable to another one).
# A note left behind by a run that was killed goes stale on its own: six hours is not a co-tenant.
# The note also names the run's own pid, so a note whose holder is gone is not listed as company
# even before the watchdog has cleared it -- this list is what the next run answers as "other runs
# in the period", and that answer must not name a process that has ended.
RUN_NOTE_DIR=/tmp/camel-host-runs
mkdir -p "`$RUN_NOTE_DIR"
# >>> run_notes
run_note() { printf '%s\t%s\t%s\t%s\t%s\n' '$($run.runId)' '$name' "`$1" "`$(date +%s)" "`$`$" > "`$RUN_NOTE_DIR/'$($run.runId)'"; }
others_now() {
    awk -v me='$($run.runId)' -v now="`$(date +%s)" '
        NF >= 4 {
            if (`$1 == me) next
            if (now - `$4 > 21600) next
            if (NF >= 5 && `$5 ~ /^[0-9]+`$/ && system("kill -0 " `$5 " 2>/dev/null") != 0) next
            printf "%s%s:%s", sep, `$1, `$3
            sep = ","
        }' "`$RUN_NOTE_DIR"/* 2>/dev/null
}
# <<< run_notes
finish_probe() {
    # The slot reporter is a background loop; it must not outlive the run that started it.
    [ -n "`${slots_reporter:-}" ] && kill "`$slots_reporter" 2>/dev/null
    # The slot's priority mark comes off on every way out that reaches this trap -- a normal
    # exit, a ``set -e`` stop, Ctrl-C. A hard kill (SIGKILL, a reboot) never reaches a trap, and
    # the mark it leaves is reaped by the liveness scan the waiting readings do before each
    # attempt (``slot_priority_waiting``), not by a timeout here.
    slot_priority_clear
    echo "HOST_LOAD_END=`$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo unknown)"
    echo "HOST_OVERLAP_END=`$(others_now)"
    # An exit that never reached the release point (a refused slot tree, a failed build) would
    # otherwise close the lock and leave its active holder record behind naming a run that is
    # gone. Release reads and clears that record here, before the lock goes with the shell.
    if [ -n "`${CAMEL_SLOT_BUILD_INDEX:-}" ] && [ -n "`${slot_holder_file:-}" ]; then
        release_slot 7
    fi
    rm -f "`$RUN_NOTE_DIR/'$($run.runId)'"
    orphan_end
}
# Every exit path, including a failed build and a wait that runs out: the end reading is taken on
# the way out, so a run that never reached the plan still says how the host looked when it stopped.
trap finish_probe EXIT
run_note starting
# The machine this run is on, as the machine itself names it: the one place the name is read, so
# a record that carries it was told by the host and not worked out from how it was reached.
host_name=`$(hostname 2>/dev/null || true)
if [ -n "`$host_name" ]; then echo "HOST_NAME=`$host_name"; fi
echo "HOST_LOAD_START=`$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo unknown)"
echo "HOST_OVERLAP_START=`$(others_now)"
# --- the process budget of a run -------------------------------------------
# How many runs are on the host at once is a slot (``internal/tools/host-slots.sh``), one per kind, taken
# by ``camel-remote`` and released by the kernel when the holder dies. Within a run the numbers are
# fixed and independent of the host's load: a plan runs ``-Jobs`` cases at once, never more than eight
# (a merge seat in the reserved slot is under the same limit); a promotion is the exception at
# sixteen, because one runs at a time and everyone waits for it; a
# build runs at ten. Neither grows, neither shrinks, and neither asks a pool: the pool that used to
# hand out a token per worker process is gone.
PLAN_JOBS=$planWidthLimit
requested_jobs=$Jobs
# The build's own width: zero means ten (the default), and ``-BuildJobs`` names another width, never one
# below four (the caller's check refuses that before anything is transferred). It is not derived from
# ``requested_jobs``: the plan's width is how many cases run at once.
requested_build_jobs=$BuildJobs
budget_jobs() {
    if [ "`$requested_jobs" -lt "`$1" ]; then printf '%s' "`$requested_jobs"; else printf '%s' "`$1"; fi
}
# Every stage below overwrites this before anything reads it; the initial value is the request only so
# that a missed branch cannot abort a run under ``set -u``.
CAMEL_JOBS=`$requested_jobs
echo "HOST_JOBS_REQUESTED=`$requested_jobs"
export CAMEL_LANE='$name'
# Which run this is, so a cleanup line can say which run watched the tree go instead of unknown:
# the id is the scratch name this run already carries (pid-stamp, the same one in the run panel).
export CAMEL_RUN_ID='$($run.runId)'
# The plan this run reads, or the selector that chose it; the install lock's waiting line shows it.
export CAMEL_PLAN_TARGET='$planLabel'
export CAMEL_BRANCH='$branch'
# The patch this run carries, by content (empty for a clean tree): the run's record writes it as
# ``patch=<sha256>`` beside ``dirty=<n>``, so a reading of HEAD plus a change says which change.
export CAMEL_PATCH_SHA256='$patchHash'
# --- the run's slots ---------------------------------------------------------
# A run holds a build slot while it builds and a test slot while it runs its plan. The two kinds are
# separate files, so a build never waits behind a plan and a plan never waits behind one
# build. Each slot is a file under ```$slot_dir`` held with ``flock``: the kernel drops a
# held lock when the last holder dies, so a run that is killed -- a lane's own timeout, a
# reboot -- gives its slots back with no lease, no expiry and nothing to reap.
#
# Slot 0 of each kind is the reserved one. A run started with ``-Reserved`` (the merge
# seat, a promotion, a bisect step, a revert) starts at 0; every other run starts at 1 and
# may never take 0, so a lane cannot sit in front of the work everyone else waits on. A reserved
# run with ``-LeaveReservedSlot`` goes first too, but builds in 1 to 3. When
# a run finds all the slots it may take held, it waits, first come first served.
# >>> slot_holder ---------------------------------------------------------------------------
# A slot lock is the ``flock``; it has no record of its holder. Beside it is a one-line record
# naming the run id and pid that hold it, and a last-holder record kept after the holder
# releases: the next occupant reads that one before it discards what the last occupant left
# in the slot's tree, and can name whose changes they are and whether that run has ended.
# The records are outside the tree, so they are not themselves a change in it.
slot_dir="`${CAMEL_SLOT_DIR:-`$HOME/camel-slots}"
reserved_slot='$reservedFlag'
mkdir -p "`$slot_dir" 2>/dev/null || true
leave_reserved='$leaveReservedFlag'
slot_first() {   # slot_first <kind>
    if [ "`$reserved_slot" = 1 ] && { [ "`$1" != build ] || [ "`$leave_reserved" != 1 ]; }; then echo 0; else echo 1; fi
}
# take_slot <kind> <fd>: hold one slot of that kind on that descriptor, waiting for one.
open_slot_fd() {   # open_slot_fd <fd> <path>: open the slot file on that descriptor
    case "`$1" in
        7) exec 7>"`$2" ;;
        8) exec 8>"`$2" ;;
        9) exec 9>"`$2" ;;
        *) echo "[camel-remote] no slot descriptor `$1" >&2; return 1 ;;
    esac
}
close_slot_fd() {
    case "`$1" in
        7) exec 7>&- ;;
        8) exec 8>&- ;;
        9) exec 9>&- ;;
    esac
}
slot_holder_path() {   # slot_holder_path <kind> <index> <suffix>
    printf '%s/%s-%s.%s' "`$slot_dir" "`$1" "`$2" "`$3"
}
slot_holder_write() {   # slot_holder_write <kind> <index>: record this run as the holder, keeping the one before it
    slot_holder_file=`$(slot_holder_path "`$1" "`$2" holder)
    slot_last_file=`$(slot_holder_path "`$1" "`$2" last-holder)
    slot_lock_file="`$slot_dir/`$1-`$2.lock"
    slot_previous_holder=''
    slot_previous_released=''
    if [ -r "`$slot_holder_file" ]; then
        slot_previous_holder=`$(head -n 1 "`$slot_holder_file" 2>/dev/null)
    fi
    if [ -z "`$slot_previous_holder" ] && [ -r "`$slot_last_file" ]; then
        slot_previous_holder=`$(head -n 1 "`$slot_last_file" 2>/dev/null)
        slot_previous_released=released
    fi
    printf 'host=%s pid=%s since=%s run=%s\n' "`$(uname -n)" "`$`$" "`$(date -u +%Y-%m-%dT%H:%M:%SZ)" '$($run.runId)' > "`$slot_holder_file"
}
slot_tree_is_mine() {   # the slot lock is still held and its holder record names this run
    [ -n "`${slot_holder_file:-}" ] && [ -r "`$slot_holder_file" ] || return 1
    _slot_rec=`$(head -n 1 "`$slot_holder_file" 2>/dev/null)
    _slot_pid=`$(printf '%s' "`$_slot_rec" | sed -n 's/^host=[^ ]* pid=\([0-9][0-9]*\) .*/\1/p')
    _slot_run=`$(printf '%s' "`$_slot_rec" | sed -n 's/^host=[^ ]* pid=[0-9][0-9]* since=[^ ]* run=\([^ ]*\).*/\1/p')
    [ "`$_slot_pid" = "`$`$" ] && [ "`$_slot_run" = '$($run.runId)' ] || return 1
    [ -n "`${slot_lock_file:-}" ] && [ -r "`$slot_lock_file" ] || return 1
    # A fresh non-blocking lock succeeds only when nobody holds this slot; this run's own
    # descriptor is still on it, so success means the lock was lost.
    # Braces hold the redirection to this one command: on the exec itself it would close the
    # standard error of the rest of the run.
    { exec 8<"`$slot_lock_file"; } 2>/dev/null || return 1
    if flock -n 8; then
        exec 8<&-
        return 1
    fi
    exec 8<&-
    return 0
}
take_slot() {   # take_slot <kind> <fd>: hold one slot of that kind, waiting for one
    slot_kind=`$1
    slot_fd=`$2
    first=`$(slot_first "`$slot_kind")
    # The last index of each kind; ``host-slots.sh`` (last_slot_of) reads the same numbers.
    last=$testSlotLast
    [ "`$slot_kind" = build ] && last=$buildSlotLast
    # The mark is placed BEFORE the first poll, so a reading that arrives after this line sees
    # a merger waiting; one that was already waiting sees it on its next round. It says "I am
    # waiting for one of these", and comes off the moment this run has one (``slot_priority_clear``
    # below): a merger that holds the slot is not in a reading's way.
    slot_priority_mark "`$slot_kind"
    while :; do
        if slot_may_take; then
            i=`$first
            while [ "`$i" -le "`$last" ]; do
                open_slot_fd "`$slot_fd" "`$slot_dir/`$slot_kind-`$i.lock" || { wait_notice_stop; return 1; }
                if flock -n "`$slot_fd"; then
                    [ -n "`${wait_notice_pid:-}" ] && wait_notice_end
                    if ! slot_holder_write "`$slot_kind" "`$i"; then
                        echo "[camel-remote] the slot holder record could not be written; giving the slot back" >&2
                        close_slot_fd "`$slot_fd"
                        wait_notice_stop
                        return 1
                    fi
                    echo "[camel-remote] `$slot_kind slot `$i"
                    slot_priority_clear
                    if [ "`$slot_kind" = build ]; then
                        CAMEL_SLOT_BUILD_INDEX=`$i
                    else
                        CAMEL_SLOT_TEST_INDEX=`$i
                    fi
                    return 0
                fi
                close_slot_fd "`$slot_fd"
                i=`$(( i + 1 ))
            done
        else
            slot_say_priority
        fi
        # Said when the wait begins and once a minute after (``wait_notice_begin``).
        [ -n "`${wait_notice_pid:-}" ] || wait_notice_begin "a free `$slot_kind slot" "`$slot_dir/`$slot_kind-<n>.lock, every slot this run may take is held"
        sleep 5
    done
}
release_slot() {   # release_slot <fd>: read and clear this run's holder record, then close the descriptor
    if [ -n "`${slot_holder_file:-}" ] && [ -r "`$slot_holder_file" ]; then
        _rel_rec=`$(head -n 1 "`$slot_holder_file" 2>/dev/null)
        _rel_pid=`$(printf '%s' "`$_rel_rec" | sed -n 's/^host=[^ ]* pid=\([0-9][0-9]*\) .*/\1/p')
        _rel_run=`$(printf '%s' "`$_rel_rec" | sed -n 's/^host=[^ ]* pid=[0-9][0-9]* since=[^ ]* run=\([^ ]*\).*/\1/p')
        if [ "`$_rel_pid" = "`$`$" ] && [ "`$_rel_run" = '$($run.runId)' ]; then
            printf '%s\n' "`$_rel_rec" > "`${slot_last_file:-/dev/null}" 2>/dev/null
            rm -f "`$slot_holder_file" 2>/dev/null
            echo "[camel-remote] holder record for run '$($run.runId)' (pid `$`$) read and cleared"
        else
            echo "[camel-remote] the holder record does not name this run; it is left for the run it names" >&2
        fi
    fi
    close_slot_fd "`$1"
    slot_holder_file=''
}
# <<< slot_holder ---------------------------------------------------------------------------
# test run of this checkout that is started without it.
export CAMEL_SLOT_BUILD_INDEX CAMEL_SLOT_TEST_INDEX
export CAMEL_SLOT_HELD=1
# The plan step's runner names its run directory this (it is set on that one command, see ```$runPlan``),
# so the fetch after the plan (-FromThisRun) reads exactly this run's directory.
echo "[camel-remote] run name: $runName"
# The plan is a child of ``camel-run`` now, in a process of its own, and a shell variable of this
# script is not that process's environment. ``R`` names the checkout the plan must run in, so it
# crosses the boundary like the lane and the branch do: without it the plan's own ``cd ```$R/`` empties
# to ``cd /``, and every plan dies with ``Cannot find module '/scripts/test.js'`` -- a reading that looks
# like a broken tree rather than a variable that did not travel (measured, 2026-11-24).
export R
# Which slots this run holds, said every time that answer changes. Said once, here, before any slot is
# taken, the line always reads none/none, and the tool consumes it (it becomes the registry row's
# slots) so nobody sees it either way. A run's slots change twice -- the build slot at the run's last
# stage, the test slot at the plan -- so the same line is said at those two points. It is written out
# twice rather than as a shell function because the plan's half runs in a bash of its own, where a
# function of this script does not exist.
phase_mark synced
echo '__CAMEL_REMOTE_SYNCED__'
# --- the run is alive, and which slots it holds -----------------------------
# The registry used to be written only when a stage changed, so a run sitting in one long case -- or
# in a build that prints no progress lines -- wrote nothing for half an hour, and the panel's own
# rule ("no new snapshot for five minutes means dead") drew a live run as dead (11-24: opertarget's
# registry stood still for 35 minutes while its process kept starting cases). So this reporter speaks
# every 10 s whether or not the work does.
#
# What it says is the run's own slots: ``host-slots.sh status`` prints, for each slot of each kind, the
# pid that holds it and that process's command line, and the slot this run holds is the one whose
# record names this run. There is no pool to read any more, and "no number" is printed as no number
# rather than as zero.
(
    while :; do
        sleep 10
        slot_line=`$(bash "`$R/internal/tools/host-slots.sh" status 2>/dev/null |
            awk -v run='$($run.runId)' '
                /^build-|^test-/ { if (`$0 ~ ("run " run)) held++ }
                END { if (held) printf "held=%d", held; }')
        if [ -n "`$slot_line" ]; then printf 'HOST_SLOTS %s\n' "`$slot_line"; else printf 'HOST_ALIVE\n'; fi
    done
# 6>&-: the checkout lock lives on fd 6 of this shell, and the kernel gives it back when the last
# process holding that file description exits. A child that inherits fd 6 therefore holds the lock
# after its holder is gone, and the runs behind it wait for a lock nobody holds. So every process here
# that can outlive one step -- this reporter, the build, the plan, the two installers -- is started
# with fd 6 closed, and the lock is held by this shell alone.
) 6>&- &
slots_reporter=`$!
# The core's product names depend on the shape the install was built in: the old component shape
# and shape (c) name one library per table component (``libcamel_<component>`` for old installs,
# ``camel-<component>`` now); shape (b) is the one ``libcamel``. The install's own ``build-info.json``
# records the shape under ``buildOptions`` (``cmake.CAMEL_COMPONENT_SHARED`` or the environment's
# answer); an old install without that option is the old shape. Read the table and
# ``scripts/common.js`` as data, so a component added to the table is a product here without an
# edit and the platform suffix has one statement.
core_lib_names() {
    node -e 'const { pathToFileURL } = require("url");
    const fs = require("fs");
    const root = process.argv[1];
    const install = process.argv[2];
    import(pathToFileURL(root + "/scripts/common.js").href).then((m) => {
        const table = JSON.parse(fs.readFileSync(root + "/cmake/components.json", "utf8"));
        const legacy = table.components.map((component) => "libcamel_" + component.name + m.libName.slice("libcamel".length));
        let shape = "legacy";
        try {
            const info = JSON.parse(fs.readFileSync(install + "/build-info.json", "utf8"));
            const options = info.buildOptions || {};
            const cmake = options.cmake && options.cmake.CAMEL_COMPONENT_SHARED;
            const env = options.env && options.env.CAMEL_COMPONENT_SHARED;
            if (cmake != null || env != null) {
                const on = (value) => /^(1|true|yes|on)$/i.test(String(value));
                shape = on(cmake) || on(env) ? "component" : "full";
            }
        } catch {}
        const names = shape === "full" ? [m.libName] : shape === "component" ? [m.componentLibNames].flatMap((n) => (typeof n === "function" ? n() : n)) : legacy;
        for (const name of names) console.log(name);
    })' "`$R" "`$1"
}
# --- the install a run reads is locked for the run ---------------------------------------------
# A ``-NoBuild`` run reads an install it did not build, and the build slot it sits in is not held: the next
# lane to take that slot builds over it, and the reading then carries two binaries. So the install has a
# lock of its own (``internal/tools/host-slots.sh``: ``install-lock``), one file per install directory in
# the slot directory. A reader takes it shared on descriptor 5 and keeps it until the process ends; a
# build takes it exclusive before it writes the install and waits for the readers to finish. The lock
# is the shell's own descriptor, so the kernel gives it back when this run dies. It is taken before an
# install is checked against these sources, so what is verified is what is read; a candidate that is not
# the install lets its lock go.
install_lock_tool="`$R/internal/tools/host-slots.sh"
export CAMEL_CHECKOUT_ROOT="`$HOME/$($cfg.hostWorkRoot)"
install_lock_warned=''
install_lock_take() {   # install_lock_take <dir>: hold that install shared on descriptor 5, waiting for a build writing it
    local lock_file
    if lock_file=`$(bash "`$install_lock_tool" install-lock-path "`$1" 2>/dev/null) && exec 5>>"`$lock_file" &&
        bash "`$install_lock_tool" install-lock shared 5 "`$1"; then
        return 0
    fi
    exec 5>&-
    if [ -z "`$install_lock_warned" ]; then
        echo "[camel-remote] WARNING: the install `$1 could not be locked for this run (`$install_lock_tool install-lock); a build in its slot could write over it while it is read"
        install_lock_warned=1
    fi
    return 1
}
install_lock_drop() {   # a candidate that is not the install: let its lock go
    exec 5>&-
}
# A checkout can hold an install of its own from a build that ran in it, and a link cannot take the
# place of a directory. One that is not of these sources goes, unless another run is reading it.
# >>> clear_own_install
clear_own_install() {   # clear_own_install <out/<tag>>: leave nothing there, or answer 1 with it untouched
    local own="`$1" own_lock
    if [ -L "`$own" ]; then rm -f "`$own"; return; fi
    [ -e "`$own" ] || return 0
    own_lock=`$(bash "`$install_lock_tool" install-lock-path "`$own") || return 1
    ( flock -n -x 6 && rm -rf -- "`$own" ) 6>>"`$own_lock" || return 1
    echo "[camel-remote] removed `$own: an install left by an earlier build in this checkout, not the one this run reads"
}
# <<< clear_own_install
# A build leaves products in its build tree that entries read beside the install (the compile database,
# the test-only modules, the static-link map and module-link list). The test-only modules carry the
# instrument, the configuration and the component shape of the build that made them, so a copy another
# build left in this checkout is not the install's: the products the install's build kept
# (``<install>.buildtree``, written where the install was retained) replace this tree's copies, so a
# -NoBuild reading reads the products of the build it reads the install of. A product the build did
# not keep is left as the tree has it (missing when it had none), and its entry fails.
# >>> restore_build_products
restore_build_products() {   # restore_build_products <install>: put this build's products in build/
    local install="`$1" kept_path kept
    [ -d "`$install.buildtree" ] || return 0
    mkdir -p build || return 1
    for kept_path in "`$install.buildtree"/*; do
        [ -e "`$kept_path" ] || continue
        kept=`$(basename -- "`$kept_path")
        rm -rf -- "build/`$kept" &&
            cp -a -- "`$install.buildtree/`$kept" "build/`$kept" &&
            echo "[camel-remote] restored build/`$kept from the build that made this install"
    done
}
# <<< restore_build_products
if [ '$NoBuild' = 'True' ]; then
    # --- which install this run reads ---------------------------------------
    # A ``-NoBuild`` run reads a build of *these sources*, and this tree's own out/<tag> is the first
    # place to look. It is not the only place: a checkout that was renamed, or removed and cloned
    # again, leaves the install of the same sources under its old name, and a run that refuses there
    # is refusing an install it already has. What makes an install this tree's is the stamp inside it
    # checked against these sources ('build-info.js check --install <dir> --root the checkout') -- never its
    # directory name or its branch, because two checkouts of one commit are the same sources and two
    # branches of one checkout are not.
    #
    # Every path looked at is kept: "no install of this tree" is only useful with the paths that were
    # searched beside it, and a lane that has to build anyway needs to see that the search happened
    # before it gives up an hour.
    # >>> install_search
    verify_dir="out/$verifyTag"
    install_found=''
    install_searched=''
    own_real=`$(cd "out/$verifyTag" 2>/dev/null && pwd -P)
    # A ``-NoBuild`` run reads an install some build wrote. A build now writes it into its slot's tree
    # (``~/<workroot>/.slots/build-<slot>/out/<tag>``), so that is a place to look beside this tree's own
    # ``out/<tag>`` and the checkouts' -- and the search has to cover it, or a lane asking for the
    # install the last build in its slot wrote would be told there is none. It comes last, after the
    # copies kept for other trees and for promotions: a slot's install is the next build in that
    # slot's to write over, while a kept copy is not.
    # Every candidate is judged on its own stamp, strictly: --allow-stale is left out of the candidate
    # check, because a check that passes everything would take the first candidate in directory order
    # (an old slot) instead of the one built from these sources. The first candidate whose stamp
    # matches is the install; the others are only listed, with the reason each one was not it.
    wait_notice_begin "the install search for out/$verifyTag" "the install kept for this tree by its last build, this tree's out/$verifyTag, the other checkouts' under `$HOME/camel-work, the installs kept for other trees and for the latest promotions, the slot trees' under `$HOME/camel-work/.slots; each candidate is checked with build-info.js"
    # The install a build of this very tree kept comes first: it is the one no slot's next build can have
    # written over (host-slots.sh: ``retain``), and it is judged by the same stamp as every other candidate.
    retained_cand=`$(bash "`$install_lock_tool" retained-path "`$retain_key" "$verifyTag" 2>/dev/null)
    # Before the slot trees come the copies other trees' builds kept, and the installs of the latest
    # promotions: a reading on a published commit then needs no build, and so no build slot, and a
    # same-source run does not have to read an install a slot's next build is about to replace.
    kept_others=()
    if [ -n "`$retained_cand" ]; then
        retained_all=`$(dirname -- "`$(dirname -- "`$retained_cand")")
        for kept_one in "`$retained_all"/*/"$verifyTag" "`$retained_all"/promotion/*; do
            case "`$kept_one" in *.buildtree|*.new.[0-9]*) continue ;; */promotion/*) [ '$verifyTag' = latest ] || continue ;; esac
            [ -d "`$kept_one" ] && [ "`$kept_one" != "`$retained_cand" ] && kept_others+=("`$kept_one")
        done
    fi
    for cand in "`$retained_cand" "out/$verifyTag" "`$HOME/camel-work"/*/out/"$verifyTag" "`${kept_others[@]}" "`$HOME/camel-work/.slots"/build-*/out/"$verifyTag"; do
        [ -n "`$cand" ] || continue
        cand_real=`$(cd "`$cand" 2>/dev/null && pwd -P)
        # This tree's own out/<tag> under its absolute name is the same candidate, not a second one.
        if [ -n "`$cand_real" ] && [ -n "`$own_real" ] && [ "`$cand_real" = "`$own_real" ] && [ "`$cand" != "out/$verifyTag" ]; then
            continue
        fi
        if [ ! -d "`$cand" ]; then
            install_searched="`$install_searched`$cand: no such directory
"
            continue
        fi
        # The lock comes before the stamp is read: a build that is writing this install has no stamp yet,
        # and the answer to "is this the install" must be given for the install that will be read.
        install_lock_take "`$cand" || true
        if [ ! -f "`$cand/build-info.json" ]; then
            install_searched="`$install_searched`$cand: no build-info.json, so it does not say which sources it was built from
"
            install_lock_drop
            continue
        fi
        cand_out=`$(node scripts/build-info.js check --install "`$cand" --root "`$R" $guardConfig 2>&1)
        cand_rc=`$?
        if [ "`$cand_rc" -eq 0 ]; then
            verify_dir="`$cand"
            install_found="`$cand"
            break
        fi
        install_lock_drop
        # One line per path, not the checker's whole comparison: what the refusal has to answer is
        # "where did you look, and what was wrong there", and ten candidates' worth of per-file
        # differences buries that in a wall nobody reads. The one-line reason is the checker's own
        # summary of the difference; the comparison itself is one command away, and the last line of
        # the refusal names it.
        cand_reason=`$(printf '%s\n' "`$cand_out" | sed -n 's/^\[camel-remote\] *//; s/^ *//; s/ *$//; /^changed since the build: /p' | head -1)
        if [ -z "`$cand_reason" ]; then
            cand_reason=`$(printf '%s\n' "`$cand_out" | sed -n 's/^ *//; /^fingerprint [0-9a-f][0-9a-f]* /p' | head -1)
        fi
        if [ -z "`$cand_reason" ]; then
            cand_reason=`$(printf '%s\n' "`$cand_out" | grep -v '^$' | head -1 | sed 's/^\[camel-remote\] *//; s/^ *//')`
        fi
        install_searched="`$install_searched`$cand: built from other sources -- `$cand_reason
"
    done
    wait_notice_end
    # -AllowStale vouches for this tree's own out/<tag> being older than these sources and for nothing
    # else, so it is consulted only when no candidate matched, and only for that one path.
    if [ -z "`$install_found" ] && [ '$AllowStale' = 'True' ] && [ -f "out/$verifyTag/build-info.json" ]; then
        install_lock_take "out/$verifyTag" || true
        if node scripts/build-info.js check --install "out/$verifyTag" --root "`$R" $guardArgs >/dev/null 2>&1; then
            verify_dir="out/$verifyTag"
            install_found="out/$verifyTag"
        else
            install_lock_drop
        fi
    fi
    # <<< install_search
    if [ -z "`$install_found" ]; then
        echo "[camel-remote] -NoBuild refused: no install of these sources was found, so this run has nothing to read. The paths searched, in this order:"
        printf '%s' "`$install_searched" | sed 's/^/[camel-remote]   /'
        echo '[camel-remote] the full comparison for one of those paths: node scripts/build-info.js check --install <path> --root <this checkout>'
        echo "[camel-remote] -NoBuild reads a build of this tree's own sources: run the same command with -Build once, and this case has an install to read"
        # The search reads one kind of install: an instrumented one (out/sanitize-<value>) is not a
        # candidate unless the run names it, so "none found" here is about plain installs only.
        if [ -z '$Sanitize' ]; then
            echo '[camel-remote] an instrumented install (out/sanitize-thread, out/sanitize-address) is not searched by a run without -Sanitize: the same command with -Sanitize <value> reads it'
        fi
        echo '__CAMEL_REMOTE_STALE_BINARY__'
        exit 4
    fi
    restore_build_products "`$install_found"
    # The allowance -AllowStale grants is this tree's own staleness and nothing else. An install the
    # search found in another checkout, or in a slot's tree, is that tree's build: the flag can make its
    # stamp pass, and a number read from its binary is then not this tree's number. The path decides,
    # here, once: everything below that would use the flag speaks only when the install is inside this
    # run's tree. Every build type comes through this one place -- the tag is whatever the run asked for.
    install_real=`$(cd "`$verify_dir" 2>/dev/null && pwd -P)
    tree_real=`$(cd "`$R" 2>/dev/null && pwd -P)
    install_outside=''
    case "`$install_real/" in
        "`$tree_real"/*) ;;
        *) install_outside=1 ;;
    esac
    refuse_allow_stale_outside() {
        echo "[camel-remote] -AllowStale refused: the install this run would read is not in this run's tree, so a reading from it would be another tree's"
        echo "[camel-remote]   install: `$install_real"
        echo "[camel-remote]   tree:    `$tree_real"
        echo "[camel-remote] -AllowStale lets this tree's own out/<tag> be older than these sources; it does not reach a build another tree made -- run the same command with -Build in this tree, and the install is these sources'"
        echo '__CAMEL_REMOTE_STALE_BINARY__'
        exit 4
    }
    if [ '$AllowStale' = 'True' ] && [ -n "`$install_outside" ]; then
        # Asked strictly, so a stamp that matches these sources still passes wherever it is (that is the
        # search's ordinary answer, not an allowance); only a stamp the flag would be vouching for is
        # judged by its path, and an outside one is refused before anything reads from it.
        strict_out=`$(node scripts/build-info.js check --install "`$verify_dir" --root "`$R" $guardConfig 2>&1)
        strict_rc=`$?
        if [ "`$strict_rc" -ne 0 ]; then
            printf '%s\n' "`$strict_out" | grep -v '^$' | head -3 | sed 's/^/[camel-remote]   /'
            refuse_allow_stale_outside
        fi
    fi
    if [ "`$verify_dir" != "out/$verifyTag" ]; then
        echo "[camel-remote] -NoBuild: out/$verifyTag in this tree holds no install of these sources; found this tree's build by fingerprint at `$verify_dir"
        echo "[camel-remote] -NoBuild: install=`$verify_dir (found by fingerprint -- not by a directory or branch name -- so the plan and the checkers of this run read this path)"
        export CAMEL_PLAN_INSTALL="`$verify_dir"
        # The plan command, the checkers and the product notes below all name the install as
        # out/<tag>. One symlink is how one install answers every one of them, so no path in this run
        # reads a directory this run did not find.
        mkdir -p out
        if ! clear_own_install "out/$verifyTag"; then
            echo "[camel-remote] -NoBuild refused: out/$verifyTag in this checkout is an install of other sources that another run is reading, so `$verify_dir cannot take its place"
            echo '__CAMEL_REMOTE_STALE_BINARY__'
            exit 4
        fi
        ln -s "`$verify_dir" "out/$verifyTag"
        symlinked_install='True'
        # The guard's endings read this note when the normal exit, which removes the link, is not
        # reached; the note sits in the scratch, which those endings remove after reading it.
        [ -n "`${orphan_out_link:-}" ] && printf '%s\n' "`$R/out/$verifyTag" > "`$orphan_out_link"
    else
        # The first candidate answers, which is the ordinary case: the reading says so, so that
        # "which install did this run read" has one answer in every -NoBuild run, found here or found
        # in another checkout.
        echo "[camel-remote] -NoBuild: install=out/$verifyTag (this tree's own out/$verifyTag; its stamp was checked against these sources)"
    fi
    # Release and RelWithDebInfo are built from the same sources, so a fingerprint match says
    # nothing about which of the two this is; the install's own stamp does, and the run says it.
    echo "[camel-remote] -NoBuild: the install read is a `$(node -e 'try { process.stdout.write(String(JSON.parse(require("fs").readFileSync(process.argv[1] + "/build-info.json", "utf8")).config || "unknown")) } catch { process.stdout.write("unknown") }' "`$verify_dir") build (its own build-info.json)"
    # The install is judged by what it is, not by what a stamp says it is. Two runs share a checkout:
    # one builds, and the next one sends its own sources over the same files and runs -NoBuild against
    # the install the first one produced. The stamp agrees with the tree in that case -- it was written
    # from the same commit -- while the binary below it is another build's, and the reading that comes
    # out belongs to a tree that is not this run's. So the products are read: their own mtime and hash,
    # and whether any source this run sent is newer than them.
    art_bin="`$verify_dir/bin/camel"
    art_products="`$art_bin"
    for core_lib in `$(core_lib_names "`$verify_dir"); do
        art_products="`$art_products `$verify_dir/libs/`$core_lib"
    done
    art_note=''
    art_missing=''
    for art in `$art_products; do
        if [ -f "`$art" ]; then
            art_note="`$art_note`$(basename "`$art") mtime=`$(date -r "`$art" +%Y-%m-%dT%H:%M:%S) sha256=`$(sha256sum "`$art" | cut -c1-12); "
        else
            art_note="`$art_note`$(basename "`$art") missing; "
            art_missing="`$art_missing`$(basename "`$art") "
        fi
    done
    echo "[camel-remote] out/$verifyTag artifacts: `$art_note"
    if [ -n "`$art_missing" ]; then
        # A product the build makes and the install does not carry is a broken install, not a name
        # this run may skip: the reading below would belong to a core that is not the one built.
        echo "[camel-remote] refused: out/$verifyTag does not carry every product a build makes: `$art_missing"
        echo "[camel-remote]   the build makes the core's libraries for the shape it was built in; run the same command with -Build, and the install has them"
        echo '__CAMEL_REMOTE_STALE_BINARY__'
        exit 4
    fi
    # The bytes, against the bytes this install's own build recorded. A product can be replaced (a
    # half-copied collect, another tree's build landed on top) or merely touched, and either way its
    # mtime stops answering "is this the product that build made". The record beside the install is
    # what answers that, so it is read before anything below trusts the numbers.
    art_rec="`$verify_dir/.camel-artefacts"
    art_replaced=''
    art_touched=''
    if [ -f "`$art_rec" ]; then
        while read -r rec_name rec_mtime rec_sha; do
            case "`$rec_name" in
                camel) art="`$art_bin" ;;
                # The record names the libraries of the shape that built this install: ``libcamel``
                # in shape (b), the three ``camel-<component>`` libraries now, and
                # ``libcamel_<component>`` in an old component-shape install.
                libcamel.so|libcamel.dll|libcamel_*.so|libcamel_*.dll|camel-*.so|camel-*.dll) art="`$verify_dir/libs/`$rec_name" ;;
                *) continue ;;
            esac
            if [ ! -f "`$art" ]; then
                art_replaced="`$art_replaced`$rec_name missing; "
                continue
            fi
            if [ -n "`$rec_sha" ]; then
                now_sha=`$(sha256sum "`$art" | cut -d' ' -f1)
                now_mtime=`$(date -r "`$art" +%s)
                if [ "`$now_sha" != "`$rec_sha" ]; then
                    art_replaced="`$art_replaced`$rec_name sha256 now=`$(printf %.12s "`$now_sha") recorded=`$(printf %.12s "`$rec_sha"); "
                elif [ -n "`$rec_mtime" ] && [ "`$now_mtime" != "`$rec_mtime" ]; then
                    art_touched="`$art_touched`$rec_name mtime `$(date -d @`$rec_mtime +%Y-%m-%dT%H:%M:%S) -> `$(date -r "`$art" +%Y-%m-%dT%H:%M:%S) with sha256 unchanged (`$(printf %.12s "`$now_sha")); "
                fi
            fi
        done < "`$art_rec"
    else
        echo "[camel-remote] out/$verifyTag has no product record (.camel-artefacts is absent): this install was built before that record, so its mtime against these sources is all this run can read"
    fi
    if [ -n "`$art_replaced" ]; then
        echo "[camel-remote] -NoBuild refused: the products are not the ones this install's own build recorded: `$art_replaced"
        if [ '$AllowStale' = 'True' ]; then
            # A product is this tree's product, or the flag would be reading another tree's build.
            if [ -n "`$install_outside" ]; then refuse_allow_stale_outside; fi
            echo '[camel-remote] -AllowStale: continuing anyway -- the numbers below belong to the products named above'
            export CAMEL_GATE_STALE_ALLOWED="[STALE-ALLOWED products-replaced]"
        else
            echo '__CAMEL_REMOTE_STALE_BINARY__'
            exit 4
        fi
    fi
    if [ -n "`$art_touched" ]; then
        echo "[camel-remote] -NoBuild refused: a product's mtime moved after the build while its bytes did not, so which build it belongs to can no longer be read from the product: `$art_touched"
        if [ '$AllowStale' = 'True' ]; then
            # Same rule as the products above: the flag does not reach out of this tree.
            if [ -n "`$install_outside" ]; then refuse_allow_stale_outside; fi
            echo '[camel-remote] -AllowStale: continuing anyway -- the product above no longer tells which build it is'
            export CAMEL_GATE_STALE_ALLOWED="[STALE-ALLOWED products-touched]"
        else
            echo '__CAMEL_REMOTE_STALE_BINARY__'
            exit 4
        fi
    fi
    art_newer=''
    if [ "`$verify_dir" != "out/$verifyTag" ]; then
        # An install found in another checkout carries that checkout's file times, not this run's
        # transfer's, so "a source is newer than the product" answers a question about two machines'
        # clocks here instead of about these sources. The stamp above and the product record below
        # are what this run read; the mtime comparison is left out and said so.
        echo "[camel-remote] out/${verifyTag}: the source-newer-than-product comparison is not read for an install found in another checkout (its times are that checkout's); the stamp and the product record are this run's reading"
    elif [ -f "`$art_bin" ]; then
        art_newer=`$(find $buildInfoRoots -type f -newer "`$art_bin" 2>/dev/null | head -5 )
    fi
    if [ -n "`$art_newer" ]; then
        echo "[camel-remote] -NoBuild refused: this run sent sources that are newer than out/$verifyTag/bin/camel (`$art_note); the install below it was built before them"
        printf '%s\n' "`$art_newer" | sed 's/^/[camel-remote]   newer: /'
        if [ '$AllowStale' = 'True' ]; then
            # And the same rule again: an install in another tree is not this run's reading.
            if [ -n "`$install_outside" ]; then refuse_allow_stale_outside; fi
            echo '[camel-remote] -AllowStale: continuing anyway -- the numbers below belong to the install named above, not to this tree'
            export CAMEL_GATE_STALE_ALLOWED="[STALE-ALLOWED artifacts-newer-than-sources=`$(printf '%s' "`$art_newer" | head -1)]"
        else
            echo '__CAMEL_REMOTE_STALE_BINARY__'
            exit 4
        fi
    fi
    if [ -f scripts/build-info.js ]; then
        # Captured rather than piped so the marker the guard prints past -AllowStale can be handed
        # to the plan run: a reading that replayed a refused install has to carry that fact on its
        # own lines (test/tools/provenance.mjs: staleAllowedMark), and the only copy of it is this
        # output.
        guard_out=`$(node scripts/build-info.js check --install "`$verify_dir" --root "`$R" $guardArgs 2>&1)
        guard=`$?
        printf '%s\n' "`$guard_out"
        stale=`$(printf '%s\n' "`$guard_out" | grep -o '\[STALE-ALLOWED[^]]*\]' | head -1)
        if [ -n "`$stale" ]; then
            export CAMEL_GATE_STALE_ALLOWED="`$stale"
        fi
        if [ `$guard -ne 0 ]; then
            echo '__CAMEL_REMOTE_STALE_BINARY__'
            exit `$guard
        fi
    else
        echo "[camel-remote] WARNING: scripts/build-info.js is missing in this checkout; -NoBuild cannot verify out/$verifyTag (the tree predates the H149 guard)"
    fi
fi
# The plan can read a kept install in place of a build of its own: one this run's build kept, or one
# another run kept of exactly these sources.
# >>> plan_from_kept
plan_from_kept() {   # plan_from_kept <checkout> <kept install> <tag>: move this run there, or answer 1 with nothing changed
    local at="`$1" kept_at="`$2" tag="`$3" lock_file one
    [ -f "`$kept_at/build-info.json" ] && [ -d "`$kept_at.buildtree" ] || return 1
    # An install of the checkout's own stays when it is of these sources, or when its stamp gives no answer.
    if [ -e "`$at/out/`$tag" ] && [ ! -L "`$at/out/`$tag" ]; then
        node "`$at/scripts/build-info.js" check --install "`$at/out/`$tag" --root "`$at" >/dev/null 2>&1
        [ "`$?" -eq 4 ] || return 1
    fi
    lock_file=`$(bash "`$install_lock_tool" install-lock-path "`$kept_at") || return 1
    mkdir -p "`$at/out" "`$at/build" || return 1
    for one in "`$kept_at.buildtree"/*; do
        [ -e "`$one" ] || continue
        rm -rf "`$at/build/`$(basename -- "`$one")"
        cp -a -- "`$one" "`$at/build/" || return 1
    done
    clear_own_install "`$at/out/`$tag" || return 1
    ln -s "`$kept_at" "`$at/out/`$tag" || return 1
    [ -n "`${orphan_out_link:-}" ] && printf '%s\n' "`$at/out/`$tag" > "`$orphan_out_link"
    # Descriptor 5 leaves the slot's install and takes the kept one. The slot is still held here, so
    # nothing writes the slot's install in between.
    exec 5>>"`$lock_file"
    if ! bash "`$install_lock_tool" install-lock shared 5 "`$kept_at"; then
        rm -f "`$at/out/`$tag"
        return 1
    fi
    cd "`$at" || return 1
    R="`$at"
    export CAMEL_HOME="`$at/out/`$tag" CAMEL_PLAN_INSTALL="`$kept_at"
    install_found="`$kept_at"
    symlinked_install='True'
}
# <<< plan_from_kept
# A build of sources that are already built gives the same install again, minutes of a slot later. The
# installs every tree's builds kept are asked first, by their stamp (sources, options, configuration), and
# asked again once a slot is held, because the build a run waited behind can be of the same tree. A
# promotion builds its own, an instrumented build is not kept for others, a compile check always builds
# (its answer is the build; it collects no install to read), and a checker or a generated-file step
# that reads the build tree needs one.
# >>> reuse_kept_build
reuse_kept_build() {   # reuse_kept_build <checkout> <tag> <config>: read such an install, or answer 1 with nothing changed
    local at="`$1" tag="`$2" config="`$3" kept_root one name mtime sum
    local kept_all=()
    kept_root=`$(dirname -- "`$(dirname -- "`$(bash "`$install_lock_tool" retained-path any "`$tag" 2>/dev/null)")")
    for one in "`$kept_root"/*/"`$tag"; do
        [ -f "`$one/.camel-artefacts" ] && [ -d "`$one.buildtree" ] && kept_all+=("`$one")
    done
    [ "`${#kept_all[@]}" -gt 0 ] || return 1
    one=`$(node "`$at/scripts/build-info.js" find --config "`$config" --root "`$at" "`${kept_all[@]}" 2>/dev/null) && [ -n "`$one" ] || return 1
    plan_from_kept "`$at" "`$one" "`$tag" || return 1
    # Read again now that it is locked: its tree may have built something else in between.
    if node "`$at/scripts/build-info.js" find --config "`$config" --root "`$at" "`$one" >/dev/null 2>&1; then
        while read -r name mtime sum; do
            [ -n "`$sum" ] || continue
            find "`$one" -maxdepth 2 -name "`$name" -type f -exec sha256sum {} + 2>/dev/null | grep -q "^`$sum " || { sum=bad; break; }
        done < "`$one/.camel-artefacts"
        if [ "`${sum:-}" != bad ]; then
            echo "[camel-remote] these sources are already built: this run reads `$one, and nothing is compiled"
            return 0
        fi
    fi
    rm -f "`$at/out/`$tag"
    exec 5>&-
    unset CAMEL_HOME CAMEL_PLAN_INSTALL
    install_found=''; symlinked_install=''
    return 1
}
# <<< reuse_kept_build
may_reuse=''
if [ '$NoBuild' != 'True' ] && [ "$readingKind" != promote ] && [ -z '$Sanitize' ] && [ '$Generate' != 'True' ] && [ -z '$slotCheckList' ] && [ '$CompileCheck' != 'True' ]; then
    may_reuse=1
fi
# The checks that read the build tree, as one function: a run that builds calls it while it holds the
# build slot, and a run that built nothing calls it in the checks stage. ``slot_checkfail`` is their
# first deciding failure.
slot_checkfail=0
slot_checks_read=''
run_slot_checks() {
    checkfail=0
$slotCheckBlocks
    slot_checkfail=`$checkfail
}
build_here=''
if [ '$NoBuild' != 'True' ]; then
    build_here=1
    if [ -n "`$may_reuse" ] && reuse_kept_build "`$R" '$verifyTag' '$Config'; then
        build_here=''
        echo 'BUILD_SECONDS=0.0'
        echo 'BUILD_EXIT=0'
        stage_end before-build
    fi
fi
if [ -n "`$build_here" ]; then
    # A ``-NoBuild`` run that read an install from another checkout leaves out/<tag> as a symlink to it,
    # and this run must build nowhere near that: ``collect-out`` writes into out/<tag>, which through a
    # link is the other checkout's install. A link left behind by a run that died before its cleanup
    # is removed here, before anything writes below it.
    if [ -L "out/$verifyTag" ]; then
        echo "[camel-remote] out/$verifyTag is a symlink left by an earlier -NoBuild run (it points at `$(readlink "out/$verifyTag")); removing the link, so this build writes its own install"
        rm -f "out/$verifyTag"
    fi
    # --- the build, at the width its slot hands it ---------------------------
    # A build is a set of worker processes, and its width is fixed before the first compiler starts:
    # the build slot hands it ten, and nothing narrows or widens it while it runs.
    #
    # The build is bounded on progress, not on its total. On a host other work has filled, a build
    # runs slower rather than narrower, and a bound on the total stopped such a build halfway and left
    # the run with no reading
    # at all. What says a build is stuck is that the generator's step number has stopped changing --
    # it writes one line per finished step, ``[k/n]`` -- so the bound is the time since the last step
    # that finished, and a build that keeps finishing steps runs to its end whatever it takes. The
    # build runs in a session of its own so that stopping it stops every compiler under it.
    # Where the build's time goes, so a slow build arrives with its cause: ccache writes this run's
    # own statistics log (concurrent runs share the cache, so the cache's global counters cannot say
    # what one run did), and the generator's log gains one line per step this build ran.
    # The log is written beside the **checkout**, not in the slot's tree: this line runs before the slot
    # tree is filled (see "the slot's tree" below), so `$R still names the checkout here, and the tool
    # that reads the log looks for it under the checkout it transferred to. A slot's tree is copied over
    # by the next lane in that slot, so a log left there would be read by nobody.
    export CCACHE_STATSLOG="`$R/.camel-build-ccache.log"
    rm -f "`$CCACHE_STATSLOG"
    # The width is fixed at ten, and the machine's load does not change it. A build that runs beside
    # other work takes longer; it does not shrink, and it never runs at one. A host whose other users
    # fill the cores answers a build of ten by running each compile slower, which is the slower answer
    # we accept; a build that re-derived its width from the load was the slower answer we stopped
    # accepting -- a whole-tree build at width one took an hour and a half.
    build_width=10
    # ``-BuildJobs`` names a smaller width for a lane with low-priority work, and the tool refuses a
    # width below four before anything is transferred; 0, the default, leaves the build at ten. The
    # run's ``-Jobs`` is not the build's width: it is one *case* at a time, and reading it as the
    # build's width compiled the whole tree one file at a time.
    if [ "`$requested_build_jobs" -gt 0 ] 2>/dev/null; then
        echo "[camel-remote] the build runs at the width -BuildJobs names: `$requested_build_jobs"
        build_width="`$requested_build_jobs"
    fi
    echo "HOST_BUILD_JOBS=`$build_width"
    # The run list names the stage: a run still waiting for its build slot shares no tree with the run
    # that holds it, and a list that called both "starting" read as two runs in one slot.
    run_note build-wait
    stage_end before-build
    take_slot build 7 || exit 2
    stage_end build-slot-wait
    run_note build
    echo "HOST_SLOTS_HELD=`${CAMEL_SLOT_BUILD_INDEX:-none}/`${CAMEL_SLOT_TEST_INDEX:-none}"
    # The guard, called from inside the slot it was just given: this is the reading that says a stage
    # started through the pump is allowed, and the same call from a bare shell on the host is refused
    # (``scripts/host-slots-guard.sh``).
    if ! bash "`$R/scripts/host-slots-guard.sh" build; then
        echo "[camel-remote] the build was refused by the guard: it is not running in a slot" >&2
        exit 3
    fi
    if [ -n "`$may_reuse" ] && reuse_kept_build "`$R" '$verifyTag' '$Config'; then
        build_here=''
        release_slot 7
        echo "[camel-remote] build slot returned: another run built these sources meanwhile"
        echo 'BUILD_SECONDS=0.0'
        echo 'BUILD_EXIT=0'
        stage_end build
    fi
fi
if [ -n "`$build_here" ]; then
    # >>> slot_tree_sync --------------------------------------------------------------------
    # A tree that already existed on the host arrives with the time of its checkout, and that time
    # can be older than an object the slot built later. ninja compares times, so it reads "unchanged"
    # about a file whose bytes changed and keeps the object: a build that says nothing about the
    # source it never compiled. The copy therefore compares bytes -- a file the slot already holds
    # unchanged is dropped before extraction and the rest lands with this sync's time on it, so every
    # changed file is newer than any object compared against it while an unchanged tree keeps its
    # times and stays incremental.
    #
    # The slot's build/ is told which tree it belongs to: the configure and the objects beside it
    # were made for whatever tree was there last, so a different tree removes the cache and the
    # generator and the build reconfigures. The object files stay -- the times above decide which of
    # them a compile replaces.
    # Removes trees whole. A case that takes the write permission from a directory and is ended before
    # it gives it back leaves one 'rm -rf' cannot empty, so directories are made writable first. Only
    # directories: a file under .git can be a hard link into another repository.
    remove_trees() {
        for _tree in "`$@"; do
            if [ -d "`$_tree" ] && [ ! -L "`$_tree" ]; then
                find "`$_tree" -type d ! -perm -u+rwx -exec chmod u+rwx {} \;
            fi
        done
        rm -rf -- "`$@"
    }
    # The files of a tree but for build/, out/ and the repository, a line each: whether it can be run,
    # its checksum, its path.
    slot_tree_list() {
        ( cd "`$1" && for _run in x -; do
            if [ "`$_run" = x ]; then _not=''; else _not='!'; fi
            find . \( -path ./build -o -path ./out -o -path ./.git \) -prune -o -type f `$_not -perm -u+x -print0 |
                xargs -0 -r sha256sum | sed "s/ [ *]/ /; s/^/`$_run /"
        done | LC_ALL=C sort )
    }
    slot_tree_sync() {
        if ! slot_tree_is_mine; then
            echo '[camel-remote] refusing to write the slot tree: this run does not hold its slot, or the holder record names another run' >&2
            return 2
        fi
        sync_from="`$1"
        sync_to="`$2"
        sync_id="`$3"
        came_in="`$sync_to.come-in"
        # What earlier runs wrote under test/results is read by no build and no plan, and a checkout
        # holds tens of thousands of such files: it is neither copied nor left in the slot.
        remove_trees "`$came_in" "`$sync_to/test/results"
        mkdir -p "`$came_in" || return 2
        tar -C "`$sync_from" -cf - --exclude=./build --exclude=./out --exclude=./test/results . | tar -C "`$came_in" -xf - || {
            echo '[camel-remote] the slot tree could not be copied from the checkout; nothing was built or planned' >&2
            remove_trees "`$came_in"
            return 2
        }
        # One line a file of what arrives and of what the slot holds. A line
        # on both sides is a file that stays as it is, time included; a path only the slot has is not a
        # source of this tree and goes. Links and the repository are laid down again whole.
        if ! slot_tree_list "`$came_in" > "`$came_in.new" || ! slot_tree_list "`$sync_to" > "`$came_in.old"; then
            echo '[camel-remote] the slot tree could not be compared with the checkout; nothing was built or planned' >&2
            remove_trees "`$came_in" "`$came_in.new" "`$came_in.old"
            return 2
        fi
        LC_ALL=C comm -12 "`$came_in.new" "`$came_in.old" | cut -d' ' -f3- | tr '\n' '\0' |
            ( cd "`$came_in" && xargs -0 -r rm -f -- )
        cut -d' ' -f3- "`$came_in.new" | LC_ALL=C sort > "`$came_in.names"
        cut -d' ' -f3- "`$came_in.old" | LC_ALL=C sort | LC_ALL=C comm -13 "`$came_in.names" - | tr '\n' '\0' |
            ( cd "`$sync_to" && xargs -0 -r rm -f -- )
        echo "[camel-remote] slot tree: `$(LC_ALL=C comm -23 "`$came_in.new" "`$came_in.old" | wc -l | tr -d ' ') of `$(wc -l < "`$came_in.new" | tr -d ' ') file(s) differ from what the slot held"
        rm -rf -- "`$sync_to/.git" "`$came_in.new" "`$came_in.old" "`$came_in.names"
        find "`$sync_to" -mindepth 1 \( -path "`$sync_to/build" -o -path "`$sync_to/out" \) -prune -o -type l -exec rm -f {} +
        find "`$sync_to" -mindepth 1 \( -path "`$sync_to/build" -o -path "`$sync_to/out" \) -prune -o -type d -empty -exec rmdir -p --ignore-fail-on-non-empty {} + 2>/dev/null
        mkdir -p "`$sync_to"
        tar -C "`$came_in" -cf - . | tar -C "`$sync_to" -xf - --touch || {
            echo '[camel-remote] the slot tree could not be given the checkout; nothing was built or planned' >&2
            remove_trees "`$came_in"
            return 2
        }
        remove_trees "`$came_in"
        built_id=''
        if [ -f "`$sync_to/build/.camel-slot-tree" ]; then
            built_id=`$(cat "`$sync_to/build/.camel-slot-tree" 2>/dev/null)
        fi
        if [ -n "`$built_id" ] && [ "`$built_id" != "`$sync_id" ]; then
            echo "[camel-remote] this slot's build/ was configured for another tree; configuring again"
            rm -f "`$sync_to/build/CMakeCache.txt" "`$sync_to/build/build.ninja"
        fi
        mkdir -p "`$sync_to/build"
        printf '%s\n' "`$sync_id" > "`$sync_to/build/.camel-slot-tree"
        return 0
    }
    # <<< slot_tree_sync --------------------------------------------------------------------
    # --- the slot's tree ------------------------------------------------------
    # A build directory belongs to the slot, not to the lane's checkout: ``cmake`` records the absolute
    # path of the source directory in its cache, so a build directory can only be reused by sources at
    # that same path. So a slot keeps the tree it builds, at ``~/<workroot>/.slots/build-<slot>/``: the
    # lane's checkout is copied there -- everything but the two directories that are the slot's own,
    # build/ and out/ -- and the rest of this run continues in the copy. What survives from the
    # previous lane in this slot is build/ and out/; ccache turns its compiles into hits.
    #
    # The copy is tar, not rsync: tar is on this host for certain (a run's untracked files already
    # travel through it) and rsync is not installed everywhere here.
    slot_tree="`$HOME/$($cfg.hostWorkRoot)/.slots/build-`${CAMEL_SLOT_BUILD_INDEX:-unknown}"
    if [ "`$slot_tree" = "`$HOME/$($cfg.hostWorkRoot)/.slots/build-unknown" ]; then
        echo "[camel-remote] the build slot did not say its index, so there is no slot tree to build in" >&2
        exit 2
    fi
    echo "[camel-remote] build tree: `$slot_tree"
    if ! slot_tree_is_mine; then
        echo "[camel-remote] refusing to touch the slot tree `$slot_tree: this run does not hold its slot, or the holder record names another run" >&2
        exit 2
    fi
    mkdir -p "`$slot_tree" || exit 2
    # What is in the slot tree and not in the lane checkout at its commit goes, in the sync below, which
    # leaves a file whose bytes are the same where it is: an object is compiled again when a source of it
    # differs, and a slot emptied first would give every source a new time and every build the whole tree.
    # A leftover (a modified tracked file, an untracked file, a probe's output)
    # is named first with the sentence the checkout restore uses, and joins the provenance line's field.
    # build/ and out/ stay -- they are what the slot is.
    slot_note=''
    if [ -d "`$slot_tree/.git" ]; then
        note_tree_leftovers "`$slot_tree" '$headSha' "`${slot_previous_holder:-}" "`${slot_previous_released:-}"
        slot_note="`$restored_note"
    fi
    if [ -n "`$slot_note" ]; then export CAMEL_TREE_RESTORED="`${CAMEL_TREE_RESTORED:+`$CAMEL_TREE_RESTORED; }`$slot_note"; fi
    # Directories an ended case left without the write permission are given it back first.
    find "`$slot_tree" -mindepth 1 \( -path "`$slot_tree/build" -o -path "`$slot_tree/out" \) -prune -o \
        -type d ! -perm -u+rwx -exec chmod u+rwx {} \;
    stage_end slot-tree-clear
    # Which tar it is, and whether it takes --exclude, is said here rather than discovered halfway
    # through a slot tree on a host that has another one.
    echo "[camel-remote] copying the checkout into the slot tree with: `$(tar --version 2>/dev/null | head -n 1)"
    # >>> slot_tree_stamp
    # A slot outlives any one tree: the next lane in it brings different sources. Its objects stay, and
    # the sync gives every source that differs a time newer than any of them, so ninja compiles what
    # reads one and nothing else; the configuration goes when the tree is another. What ninja cannot see
    # is a new header that hides one of the same name further along the include path, so the run whose
    # result is published starts from no build/ at all.
    #
    # The fingerprint is the checksum of one archive of the sources, with the times taken out of its
    # headers and its entries in name order: the same sources packed twice are the same bytes, and one
    # changed file is not. What is in it is what the objects are built from -- every source in the
    # tree -- and what is out of it is what the slot owns or what is not built from at all: build/
    # and out/ (the slot's own, and they change every build) and the repository under .git (metadata,
    # not sources; a run's own git commands rewrite it, so it would say a tree changed when nothing
    # did).
    #
    # The record lives beside the slot's tree and not in it (one file per slot, build-<slot>.tree, next
    # to the build-<slot>/ directory): the tree is read as a git worktree, and a file of the tool's
    # inside it would be an untracked change in every reading taken there. Out here it is not hidden
    # from that count by an exclude -- it is simply not in the tree the count is taken in.
    slot_stamp="`$slot_tree.tree"
    slot_tar="$remoteScratch/slot-tree.tar"
    if tree_fp=`$(bash "`$R/internal/tools/host-slots.sh" tree-fingerprint "`$R" "`$slot_tar" ./build ./out ./.git ./test/results); then
        stage_end fingerprint
        last_fp=`$(cat "`$slot_stamp" 2>/dev/null || echo none)
        if [ "`$tree_fp" != "`$last_fp" ]; then
            echo "[camel-remote] this slot's build/ was made from another tree (`$last_fp, this tree `$tree_fp); compiling what differs"
        else
            echo "[camel-remote] this slot's build is this tree's (`$tree_fp): keeping build/"
        fi
        if [ -n '$slotFromNothing' ]; then
            if ! slot_tree_is_mine; then
                echo "[camel-remote] refusing to clear this slot's build/: this run does not hold its slot, or the holder record names another run" >&2
                exit 2
            fi
            echo '[camel-remote] this run builds from nothing: clearing build/'
            rm -rf "`$slot_tree/build"
        fi
        # The tree this run is: the commit, plus the change a lane may have left uncommitted on it. The
        # copy writes it into build/ beside the configuration it belongs to, and reads it back on the
        # next sync, so a slot that was configured for another tree drops the cache and the generator
        # and lets the build configure again for the sources that are there.
        slot_tree_id=`$(git -C "`$R" rev-parse HEAD 2>/dev/null):`$(git -C "`$R" diff HEAD 2>/dev/null | sha256sum | cut -d' ' -f1)
        stage_end old-build-removal
        slot_tree_sync "`$R" "`$slot_tree" "`$slot_tree_id" ||
            { echo '[camel-remote] the slot tree could not be given the checkout; nothing was built or planned'; exit 2; }
        rm -f "`$slot_tar"
        printf '%s\n' "`$tree_fp" > "`$slot_stamp"
        # An earlier shape of this record lived inside the tree (a dotfile, so the prune above did not
        # remove it): taken out of the tree here, so the tree is left with nothing of the tool's in it.
        rm -f "`$slot_tree/.camel-slot-tree"
    else
        echo "[camel-remote] the checkout could not be fingerprinted for the slot tree; nothing was built or planned" >&2
        exit 2
    fi
    # <<< slot_tree_stamp
    # The three names that used the checkout by path now name the slot's tree: the root the build and
    # the plan run in, the install this run reads, and the cache's base (the source sits at the same
    # relative place in every slot tree, so a file hashes the same whatever the lane's checkout is).
    checkout_root="`$R"
    R="`$slot_tree"
    export R
    cd "`$R" || exit 2
    export CAMEL_HOME="`$R/out/$homeTag"
    # The runner is never told ``--build sanitize-<value>``: that name is this tool's, not the
    # runner's, and it would be widened by every step that reads a --build value. The install is
    # passed by path instead, and the path is the slot's -- the tree the build wrote into.
    if [ -n '$Sanitize' ]; then
        export CAMEL_PLAN_INSTALL="`$R/out/$verifyTag"
    fi
    [ -n "`${CCACHE_BASEDIR:-}" ] && export CCACHE_BASEDIR="`$R"
    phase_mark slot-tree
    stage_end slot-tree-copy
    # A cache remembers absolute paths, and this checkout can be one build older than the file such a
    # path names: a launcher the tree no longer carries stays in build/CMakeCache.txt, configure reads
    # the cached value instead of asking again, and nothing consults the wrapper until a unit is linked
    # -- so the build compiles and then ends at 127. A path the cache names and this tree does not have
    # is not this tree's cache: the directory is moved aside (the old configuration kept as evidence,
    # the way ``host-build-env.sh rebuild`` keeps it) and the next configure writes a fresh one.
    cache="`$R/build/CMakeCache.txt"
    if [ -f "`$cache" ]; then
        stale=''
        for key in CMAKE_CXX_COMPILER_LAUNCHER CMAKE_CXX_COMPILER; do
            seen=`$(grep -m1 "^`$key:" "`$cache" 2>/dev/null | sed 's/^[^=]*=//')
            case "`$seen" in
                /*) [ -e "`$seen" ] || stale="`$seen" ;;
            esac
            [ -n "`$stale" ] && break
        done
        if [ -n "`$stale" ]; then
            echo "[camel-remote] the build cache names a path this tree no longer has (`$stale); moving build/ aside and configuring again"
            moved="`${TMPDIR:-/tmp}/camel-build-stale-`$(date +%Y%m%d-%H%M%S)"
            if mv "`$R/build" "`$moved" 2>/dev/null; then
                echo "[camel-remote] the old configuration is kept at `$moved"
            else
                echo "[camel-remote] build/ could not be moved aside; removing it"
                rm -rf "`$R/build"
            fi
        fi
    fi
    # The generator's log is in the tree the build runs in, which is the slot's from here on.
    ninja_log="`$R/build/.ninja_log"
    ninja_before=`$( [ -f "`$ninja_log" ] && wc -l < "`$ninja_log" || echo 0 )
stage_end build-setup
build_started_s=`$(date +%s)
    # The build's clock, in nanoseconds, so the total this run reports carries the build's own span
    # and not the wrapper's. Set here, before the build starts: the total is read after it ends.
    build_started_ns=`$(date +%s%N)
    # A build is ended when it stops working, and for no other reason: on a host other work has filled,
    # every unit rebuilt at a width of one or two is slow, not hung, so a bound on the total ends a build
    # that is still working. Working is two facts, and either one keeps the build alive: the generator
    # writes a line per finished step (``[k/n]``), and the tree's compilers spend CPU. The step line alone
    # is not enough -- the whole width can be inside one long compile line, printing nothing for twenty
    # minutes while every core is busy -- so the bound is that neither has moved for twenty minutes. A
    # build that keeps working runs to its end however long that takes.
    build_stall_limit=1200
    build_progress=`$(mktemp)
    # The CPU seconds of every process in the build's session, read the same way the kill names it: the
    # build runs under ``setsid``, so its session is its own and no other run's CPU is counted in.
    build_group_cpu() {
        ps -o cputimes= -g "`$build_pid" 2>/dev/null | awk '{s += `$1} END {printf "%.2f\n", s + 0}'
    }
# The install this build writes is guarded against the ``-NoBuild`` runs that read it (see "the
    # install a run reads is locked for the run"). The lock file is opened here, on descriptor 5, which
    # the build below inherits: compiling runs freely, and when ``collect-out`` is about to write the
    # install it takes the lock exclusive on that descriptor and waits for the readers to finish
    # (scripts/collect-out.js). The lock then stays with this shell, which turns it into the shared lock
    # of its own reading once the install is whole, so the install is never unlocked between the
    # build's write and this run's reads of it.
    build_install_dir="`$R/out/$verifyTag"
    build_install_locked=''
    # Installs kept for trees that have not been built for a week are let go first; one that a reading
    # holds is left.
    bash "`$install_lock_tool" retained-clean 7 ||
        echo "[camel-remote] WARNING: the installs kept for earlier builds could not be cleaned up"
    bash "`$install_lock_tool" cleanup-labels "`$HOME/$($cfg.hostWorkRoot)/.slots" 1440 ||
        echo "[camel-remote] WARNING: old slot labels could not be cleaned up"
    bash "`$install_lock_tool" cleanup-tmp "`$HOME/$($cfg.hostWorkRoot)" 1440 ||
        echo "[camel-remote] WARNING: old compiled snapshots under .tmp could not be cleaned up"
    # The disk is shared by every slot, every retained install and the cache, and a build writes
    # several gigabytes: room is made before it starts, by letting go of the retained installs kept
    # longest ago (not one a reading holds, not a promotion's), rather than found missing minutes in.
    build_room_gib=`${CAMEL_BUILD_FREE_GIB:-45}
    if ! bash "`$install_lock_tool" make-room "`$R" "`$(( build_room_gib * 1024 * 1024 ))"; then
        echo "[camel-remote] WARNING: the disk holding `$R has less than `$build_room_gib GiB free even after letting go of every retained install no reading holds; this build may fail for room"
        df -h -- "`$R" 2>/dev/null | tail -n 1
    fi
    # The build scripts carry this descriptor into collect-out's stdio (CAMEL_INSTALL_LOCK_FD,
    # scripts/common.js#installLockStdio): collect-out locks it exclusive before replacing the install,
    # so the wait is for every reading the search above took shared. A compile check collects no
    # install (``-CompileCheck``: its answer is the build), so it takes no lock on one and holds no
    # reader up while it compiles.
    if [ '$CompileCheck' != 'True' ]; then
        if build_install_lock=`$(bash "`$install_lock_tool" install-lock-path "`$build_install_dir" 2>/dev/null) && exec 5>>"`$build_install_lock"; then
            export CAMEL_INSTALL_LOCK_FD=5 CAMEL_INSTALL_LOCK_TOOL="`$install_lock_tool" CAMEL_INSTALL_LOCK_DIR="`$build_install_dir"
            build_install_locked=1
        else
            echo "[camel-remote] WARNING: the install `$build_install_dir could not be given a lock file; this build writes it without waiting for readers"
        fi
    fi
# ``6>&-`` for the reason beside the reporter above: the compilers under this build are the
    # processes that were still holding the checkout lock a day after their run died.
    CMAKE_BUILD_PARALLEL_LEVEL="`$build_width" setsid bash -c '$buildCmd 2>&1 | tee "`$1"; exit "`${PIPESTATUS[0]}"' _ "`$build_progress" 6>&- &
    build_pid=`$!
    build_stopped=''
    build_last_step=''
    build_last_cpu=''
    build_last_step_at=`$(date +%s)
    build_last_step_elapsed=0
    while kill -0 "`$build_pid" 2>/dev/null; do
        sleep 15
        build_now=`$(date +%s)
        build_total=`$(( build_now - build_started_s ))
        # The step number is read from the build's own log, not from the log's mtime: a compiler warning
        # or a warning line moves the mtime without a step finishing, and reading that as progress is how
        # a stuck build stays alive.
        build_step=`$(tail -c 400000 "`$build_progress" 2>/dev/null | grep -oE '\[[0-9]+/[0-9]+\]' | tail -1)
        build_cpu=`$(build_group_cpu)
        build_cpu_grew=''
        if [ -n "`$build_cpu" ]; then
            if [ -z "`$build_last_cpu" ]; then
                build_cpu_grew='yes'
            elif awk "BEGIN {exit !(`$build_cpu > `$build_last_cpu)}"; then
                build_cpu_grew='yes'
            fi
            build_last_cpu="`$build_cpu"
        fi
        if { [ -n "`$build_step" ] && [ "`$build_step" != "`$build_last_step" ]; } || [ -n "`$build_cpu_grew" ]; then
            # A finished step or a busy compiler: either way the build is working, and the twenty
            # minutes start again from here.
            [ -n "`$build_step" ] && build_last_step="`$build_step"
            build_last_step_at=`$build_now
            build_last_step_elapsed="`$build_total"
        fi
        build_idle=`$(( build_now - build_last_step_at ))
        if [ "`$build_idle" -ge "`$build_stall_limit" ]; then
            build_stopped='yes'
            kill -TERM -- "-`$build_pid" 2>/dev/null
            sleep 5
            kill -KILL -- "-`$build_pid" 2>/dev/null
            break
        fi
    done
    wait "`$build_pid"
    code=`$?
    if [ -n "`$build_stopped" ]; then
        # Two facts, and the second is the one that separates "slow" from "stuck": the total is how long
        # the build ran, the step is where it stopped moving.
        echo "[camel-remote] build timed out after `${build_total} s, no plan run"
        if [ -n "`$build_last_step" ]; then
            echo "[camel-remote] last progress `${build_last_step} at `${build_last_step_elapsed} s"
        else
            echo "[camel-remote] last progress: none (no step finished and the tree's CPU did not grow)"
        fi
        code=124
    fi
    # A build that did not exit zero, OR that printed a compiler error and still exited zero, fails the
    # whole run here: nothing below this line may read an install this build did not produce. The log
    # the build was tee'd into is kept until this gate has read it, so the failure arrives with its own
    # last lines rather than with a run that looks like it built.
    build_errors=''
    if [ -f "`$build_progress" ]; then
        build_errors=`$(grep -nE '(^|: )(error|fatal error): |^\[FAIL\]|^Error: ' "`$build_progress" | head -5)
    fi
    build_ms=`$(( (`$(date +%s%N) - `${build_started_ns:-`$(date +%s%N)}) / 1000000 ))
    # The plan runner folds this into its [SPLIT] line; it is the build's own clock, not this
    # script's (which also carries the npm wrapper).
    export CAMEL_GATE_BUILD_SECONDS=`$(awk "BEGIN{printf \"%.1f\", `$build_ms/1000}")
    echo "BUILD_SECONDS=`$CAMEL_GATE_BUILD_SECONDS"
    stage_end build
    echo "BUILD_EXIT=`$code"
# The build slot is not given back on this line: the run that takes it empties the slot's tree, and
    # the stamps, the kept copy and the tree-state check below still read it. It goes back once this
    # run has moved to its checkout and the kept install (see "the plan reads the kept install").
    # Whether the cache carried this build: its hit rate, size and evictions on one line, naming the
    # directory they came from.
    if [ "`${CAMEL_USE_CCACHE:-}" = 1 ]; then
        echo "[camel-remote] ccache after build (cache `${CCACHE_DIR:-}): `$(ccache -s 2>/dev/null | grep -iE 'hits|cache size|cleanups' | tr -s ' ' | paste -sd ';' -)"
    fi
    # Captured so the number of steps this build ran can be read here. Zero steps on a clean tree is
    # "nothing to rebuild": the tree is already the latest, and the install below it is this tree's
    # own. Treating that as a build that failed to happen sends the caller to look at a build with
    # nothing wrong with it, and at a plan that was never the thing that stopped.
    build_report=`$(node "`$R/scripts/build-report.mjs" --ninja-log "`$ninja_log" --from-line "`$ninja_before" --ccache-log "`$CCACHE_STATSLOG" 2>&1 || true)
    printf '%s\n' "`$build_report"
    build_steps=`$(printf '%s\n' "`$build_report" | sed -n 's/^BUILD_STEPS steps=\([0-9][0-9]*\).*/\1/p' | head -n 1)
    if [ "`$code" -eq 0 ] && [ "`${build_steps:-x}" = "0" ]; then
        echo "[camel-remote] build: nothing to rebuild -- this tree is already the latest, so this run reads the install already in out/$verifyTag; a build that makes no step is not a failure"
        echo 'BUILD_UPTODATE=1'
    fi
    if [ `$code -ne 0 ] || [ -n "`$build_errors" ]; then
        if [ -n "`$build_errors" ]; then
            echo "[camel-remote] the build printed a compile error while exiting `$code:"
            printf '%s\n' "`$build_errors"
            if [ "`$code" -eq 0 ]; then code=5; fi
        fi
        if [ -f "`$build_progress" ]; then
            echo '[camel-remote] build log tail:'
            tail -n 25 "`$build_progress"
        fi
        rm -f "`$build_progress"
        echo '__CAMEL_REMOTE_BUILD_FAILED__'
        exit `$code
    fi
    rm -f "`$build_progress"
    if [ '$CompileCheck' = 'True' ]; then
        # A compile check's answer is the build and nothing after it. It collected no install (the
        # build script writes none, and drops the Release outputs it compiled), so there is no
        # install to record, lock, keep, hand to a plan or read, and no retained copy to make; the
        # tree probe of the tree it built in is still taken here. The build slot stays held to the
        # end of this run (the tail gives it back): the run still reads the slot tree's HEAD and
        # tree, and the next run to take the slot would overwrite them. ``may_reuse`` was off for
        # the same reason: a check always builds.
        echo "[camel-remote] compile check: the build answered; it collected no install, so nothing is recorded, kept or read; the slot goes back when this run ends"
        if ! tree_probe after-build; then
            echo '__CAMEL_REMOTE_TREE_FAILED__'
            exit 6
        fi
    else
    # What this build produced, recorded beside the install: a later -NoBuild run has to be able to
    # tell "the bytes this build made" from "some other build's bytes", and a product's mtime alone
    # stops answering that the moment anything touches or replaces it. The hash is what survives a
    # touch and what changes on a replacement, so both are written here, by the run that made them.
    art_record=''
    art_products="out/$verifyTag/bin/camel"
    for core_lib in `$(core_lib_names "out/$verifyTag"); do
        art_products="`$art_products out/$verifyTag/libs/`$core_lib"
    done
    art_note=''
    art_missing=''
    for art in `$art_products; do
        if [ -f "`$art" ]; then
            art_record="`$art_record`$(basename "`$art") `$(date -r "`$art" +%s) `$(sha256sum "`$art" | cut -d' ' -f1)
"
            art_note="`$art_note`$(basename "`$art") mtime=`$(date -r "`$art" +%Y-%m-%dT%H:%M:%S) sha256=`$(sha256sum "`$art" | cut -c1-12); "
        else
            art_note="`$art_note`$(basename "`$art") missing; "
            art_missing="`$art_missing`$(basename "`$art") "
        fi
    done
    echo "[camel-remote] out/$verifyTag artifacts: `$art_note"
    if [ -n "`$art_missing" ]; then
        # The build reported success and did not leave a product the table makes: the plan below
        # would read a core that is not the one built, so the run stops here saying which.
        echo "[camel-remote] refused: the build left out/$verifyTag without a product it makes: `$art_missing"
        echo '__CAMEL_REMOTE_BUILD_FAILED__'
        exit 5
    fi
    if [ -n "`$art_record" ]; then
        printf '%s' "`$art_record" > "out/$verifyTag/.camel-artefacts" 2>/dev/null || true
    fi
    # The install is whole: this run keeps it for its own reading, shared, on the descriptor the write
    # was made under, so no other build can write over it until this process ends.
    if [ -n "`$build_install_locked" ]; then
        unset CAMEL_INSTALL_LOCK_FD CAMEL_INSTALL_LOCK_TOOL CAMEL_INSTALL_LOCK_DIR
        bash "`$install_lock_tool" install-lock shared 5 "`$build_install_dir" ||
            echo "[camel-remote] WARNING: the install `$build_install_dir could not be locked shared after the build; a build in its slot could write over it while it is read"
    fi
    # The slot is given back when this run ends and the next lane to take it builds over this install,
    # so a ``-NoBuild`` run that follows later would find it gone. A copy of the install is kept for this
    # tree, where no slot writes, and that run looks there first.
    kept_now=''
    if kept_install=`$(bash "`$install_lock_tool" retain "`$retain_key" "$verifyTag" "`$build_install_dir"); then
        kept_now=1
        # The script is the measured tree's own, and one that prints no place has only the first.
        [ -n "`$kept_install" ] || kept_install=`$(bash "`$install_lock_tool" retained-path "`$retain_key" "$verifyTag")
        echo "[camel-remote] kept a copy of this build's install for this tree: `$kept_install"
    else
        kept_install=''
        echo "[camel-remote] WARNING: this build's install could not be kept for this tree; a later -NoBuild run reads whatever the slot holds then"
    fi
    # The build-tree products entries read beside the install go with the kept copy, so a -NoBuild run
    # that reads this install reads this build's products too (restored at the install search above).
    if [ -n "`$kept_install" ] && [ -d "`$kept_install" ]; then
        rm -rf "`$kept_install.buildtree.new" && mkdir -p "`$kept_install.buildtree.new"
        # The one list of them: what an entry reads out of build/ beside the install. The restore
        # above puts back whatever was kept here, so a product added to this list needs nothing more.
        for kept_path in "`$R/build/compile_commands.json" "`$R/build/test-modules" "`$R/build/camel-staticcheck.map" "`$R/build"/camel-module-links-*.txt "`$R/build"/camel-module-outputs-*.txt; do
            [ -e "`$kept_path" ] && cp -a -- "`$kept_path" "`$kept_install.buildtree.new/"
        done
        rm -rf "`$kept_install.buildtree" "`$kept_install.buildtree.size" && mv -- "`$kept_install.buildtree.new" "`$kept_install.buildtree" ||
            echo "[camel-remote] WARNING: this build's build-tree products could not be kept beside its install; a later -NoBuild run reads the entries that need them as missing"
    fi
    # The install just kept and its buildtree are now both in the count. Re-apply the bound after the
    # buildtree lands so what a keep costs is what the bound sees.
    if [ -n "`$kept_install" ] && [ -d "`$kept_install" ]; then
        bash "`$install_lock_tool" retained-enforce >&2 || echo "[camel-remote] WARNING: the retained-keeps rules could not be re-applied after this build"
    fi
    # A promotion's install is the baseline later readings compare against, and the tree's own copy
    # above is replaced by that tree's next build. It is kept a second time by the revision it was
    # built from, with the promotion before it and the published one (internal/tools/host-slots.sh:
    # retain-promotion).
    if [ "$readingKind" = promote ]; then
        promo_rev=`$(sed -n 's/.*"revision": *"\([0-9a-f]\{7,\}\)".*/\1/p' "out/$verifyTag/build-info.json" 2>/dev/null | head -n 1)
        if [ -n "`$promo_rev" ] && bash "`$install_lock_tool" retain-promotion "`$promo_rev" "`$build_install_dir" 2 '$publishedSha'; then
            echo "[camel-remote] kept this promotion's install by its revision: `$(bash "`$install_lock_tool" retained-path promotion "`$promo_rev")"
        else
            echo "[camel-remote] WARNING: this promotion's install could not be kept by its revision (revision '`$promo_rev'); a baseline read later may find it gone"
        fi
    fi
    # What the build was handed, and what it left behind: a generator that ran inside it would have
    # rewritten a tracked file here, and every target compiled from that file would be compiled from
    # bytes that are not in the commit. This is the reading that says so, before the plan runs against
    # the same rewritten tree.
    if ! tree_probe after-build; then
        echo '__CAMEL_REMOTE_TREE_FAILED__'
        exit 6
    fi
    # The plan reads the kept install: this run goes back to its checkout, which holds the same sources
    # the slot's tree was copied from, names the kept copy as its out/<tag> as a -NoBuild run does, and
    # gives the build slot to the next build. A checker marked ``buildTree`` reads the build tree itself
    # (compile paths, objects), so it runs here, before the slot goes back: a plan takes minutes and needs
    # nothing of this tree. The generated-file step reads it after the checks, so a run with that step stays
    # in the slot, and so does one whose copy could not be kept or locked.
    if [ -n '$slotCheckList' ]; then
        echo '[camel-remote] the checks that read the build tree run now: $slotCheckList (their output stands with the other checks)'
        run_slot_checks > '$remoteScratch/slot-checks.out' 2>&1
        slot_checks_read=1
    fi
    slot_stays=''
    if [ -z "`$kept_now" ]; then slot_stays='no copy of this build was kept'
    elif [ '$Generate' = 'True' ]; then slot_stays='the generated-file step reads the build tree'
    elif ! plan_from_kept "`$checkout_root" "`$kept_install" '$verifyTag'; then slot_stays="the checkout could not read `$kept_install (an install of these sources or one being read in out/$verifyTag, no kept build products, or no lock)"
    fi
    if [ -z "`$slot_stays" ]; then
        release_slot 7
        echo "[camel-remote] build slot returned: the plan reads `$kept_install from `$R"
    else
        echo "[camel-remote] the build slot stays with this run: `$slot_stays"
    fi
    fi
fi
# The AST snapshot record (only with -UpdateAstHashes): before the plan, because the plan reads the
# record this stage writes.
$astStage
$vscodeDeps
# The plan runs ``-Jobs`` cases at once and nothing else decides how many: the runner's permits are the
# width it was given, and the test slot this run already holds is what says the host is not being asked
# for more runs than it has seats. A case never waits for a ticket, so no case can be "waiting" rather
# than running. The shell that starts the runner sets the soft core limit to 0 and asks the runner
# for crash backtraces (CAMEL_TEST_CRASH_BACKTRACE): a case the runner starts raises its own soft
# limit, writes a core if it crashes, and the runner prints that case's stack into its stderr on the
# host (scripts/host-core-backtrace.sh) and deletes the core. Nothing but a crashing case writes one.
CAMEL_RUN="`${CAMEL_RUN:-`$HOME/camel-work/bin/camel-run}"
if [ ! -x "`$CAMEL_RUN" ]; then
    echo "[camel-remote] no admission tool at `$CAMEL_RUN; refusing to run without one." >&2
    echo "[camel-remote] install it from a checkout tracking origin/integration: camel-run.sh install" >&2
    exit 3
fi
echo "CAMEL_RUN_AT=`$CAMEL_RUN"
run_note plan
stage_end after-build
# The plan's width limit: 16 for a promotion, 8 otherwise, narrowed by -Jobs. ``camel-run plan``
# hands the width straight to the runner and takes nothing of its own; the test slot this run holds
# is what admits it. -UpdateGolden rewrites
# files and the runner drops to one test at a time whatever --jobs says (run-tests.mjs), so that run
# asks for 1.
$jobsBudget
# Taken before this run's own runner starts: every process this counts is a plan running BESIDE this
# one. A run started by hand over ssh holds no slot, so this is the number that says whether the
# reading about to be taken was taken in company. One line, and the caller carries it into 'busy'.
echo "HOST_TEST_PROCS_AT_START=`$(pgrep -fc 'run-tests\.mjs' 2>/dev/null || echo 0)"
$planMarker
# The plan's stderr is folded into its own stdout here, on the host, before it leaves this script.
# The runner writes a red run's reason to stderr ("this run selected no test at all", the ENOENT
# stack of a mistyped plan path), so without this the caller gets ``RUN_EXIT=1`` and not one word of
# why -- a red that says nothing, indistinguishable from a run that measured nothing. Do not remove
# the ``2>&1``: it is what puts the reason on the same stream as RUN_EXIT, in the order it happened.
$goldenMark
# The tree under test is the tree the reading names. The reading names a commit (a merge reading
# names the merge commit, whose tree is not the branch tip's) and the selection the plan stage makes
# is made against that same commit, so a checkout left on another commit would run another tree's
# sources under that selection. Checked here, immediately before the plan stage: a refusal must
# produce no [SUMMARY], because a summary is what makes a run a reading, and nothing downstream may
# take this for one. Both trees and the commit are printed, because a refusal has to say what it saw.
head_tree=`$(git rev-parse 'HEAD^{tree}' 2>/dev/null || true)
if [ "`$head_tree" != '$expectedTree' ]; then
    echo "[camel-remote] refusing to plan: the checkout's tree is not the tree this reading names"
    echo "[camel-remote]   the reading names: commit $headSha tree $expectedTree"
    echo "[camel-remote]   the checkout has: commit `$(git rev-parse HEAD 2>/dev/null || echo '?') tree `$head_tree"
    echo 'TREE_STATE=wrong-tree'
    exit 9
fi
$planRunStage
$runStage
echo "RUN_EXIT=`$code"
# After the plan, because a test can write a tracked file too -- a golden re-recorded from the wrong
# parser, a case that touches a source file. Only the two record modes write tracked files on purpose
# (``-UpdateGolden`` rewrites goldens, ``-UpdateAstHashes`` the AST record), and those runs say they stood
# the probe down instead of reporting the recording as this defect.
if [ '$($treeProbeAfterPlan.ToString())' = 'True' ]; then
    if ! tree_probe after-plan; then
        echo '__CAMEL_REMOTE_TREE_FAILED__'
        # A red plan keeps its own exit code; a red checker is a reading whose code the caller
        # applies (it makes the run 8 only when nothing else was red), so it does not take the
        # plan's place. The tree reading still
        # reaches the caller through the marker and the printed block.
        if [ "`$code" -eq 0 ]; then code=6; fi
    fi
else
    echo '[TREE] the after-plan probe is not taken: this run records into tracked files on purpose (-UpdateGolden / -UpdateAstHashes); the after-build probe was taken'
fi
$goldenStage
$fetchStage
# --- this run's own reading, copied out of the checkout it was taken in ---------------------
# ``test/results/log/<run id>`` lives inside the checkout, and the checkout is reused: the next run's
# ``git clean`` and a ``-Clean`` both remove what is under it. A reading that only exists there lasts
# until somebody needs the disk -- which is how a run that printed ``fail=136`` was left with a set
# difference and no stderr. So every run copies what it wrote into a directory named by its own run
# id, beside the checkouts (``~/<workroot>/.readings/``): the checkout sweep walks ``"`$root"/*/`` and
# never matches a dot-name, and ``-Clean`` removes one checkout and its record, so the readings outlive
# both. ``plan/`` is taken here, right after the plan and before the checkers and the gpu observation,
# so the plan's own ``.out`` files are what lands there; everything the later stages write is taken
# into ``late/`` before the scratch goes. Nothing is overwritten: ``cp -n`` leaves an earlier copy alone,
# because the earlier copy is the one that was read.
readings="`$HOME/$($cfg.hostWorkRoot)/.readings/$runName"
mkdir -p "`$readings/plan"
if [ -d "`$R/test/results/log/$runName" ]; then
    cp -a -n "`$R/test/results/log/$runName/." "`$readings/plan/" 2>/dev/null || true
    echo "[camel-remote] readings: this run's reading is kept at `$readings (named by its run id, outside the checkout that a later run or -Clean would remove)"
else
    echo "[camel-remote] readings: this run wrote no test/results/log/$runName in `$R; the kept directory is empty and says so rather than staying absent"
fi
# --- the reading is fixed before anything else can touch it -------------------------------
# The plan's ``summary.json'' is copied, byte for byte, to a name of its own in the run's kept directory
# right here, before the checkers, the gpu observation and the generated-file step run. Those stages
# write into the same run directory and can rewrite a name the plan already used -- a plan's ``.out''
# being replaced by a later stage's ``.out'' is what left one run with a set difference and no
# stderr. The copy is the plan's own bytes and the one the workstation takes when the run ends: it
# travels by scp and not on this stream, because this stream carries the registry's heartbeat, which
# is written by another process into the same pipe and can land in the middle of a long line. The two
# lines below name the file and its size; the workstation compares what it received with that size.
if [ -f "`$R/test/results/log/$runName/summary.json" ]; then
    cp "`$R/test/results/log/$runName/summary.json" "`$readings/plan-summary.sent" &&         echo "SUMMARY_FILE=`$readings/plan-summary.sent" &&         echo "SUMMARY_BYTES=`$(wc -c < "`$readings/plan-summary.sent")" &&         echo "[camel-remote] readings: the plan's summary.json is fixed now, before the checkers and the gpu observation run; it is taken when the run ends"
else
    echo "[camel-remote] readings: the plan wrote no summary.json, so nothing is fixed yet -- a run without one is not a reading, and nothing in this tool reads its absence as a pass"
fi
stage_end plan-with-test-slot-wait
# --- the checkers -----------------------------------------------------------
# One stage, one report: each checker prints its own block -- a header naming it and its command, the
# command's own output, a line with the tail it read back, and a footer naming its exit code. The
# stage's own exit stays the plan's (or the build's): ``checkfail`` is not added to ``code`` here,
# because the reading travels in the run's ``checks`` entries and the caller is what turns a deciding
# red into the run's exit code. A red plan keeps its own exit code, and so does a red check when the
# run was already red.
if [ -n '$checkList' ]; then
    checkfail=0
    echo '__CAMEL_REMOTE_CHECKS_START__'
    # What the checkers below read: the tree this run built and patched, and the install a checker that
    # starts the binary is pointed at. A reading of a checker that names neither can be read against
    # the wrong tree, and a lane comparing two runs cannot tell whether it compared the same binary.
    echo "[camel-remote] checks: reading tree `$(git rev-parse --short HEAD) with out/$verifyTag/bin/camel sha256 `$(sha256sum out/$verifyTag/bin/camel 2>/dev/null | cut -c1-12)"
    if [ -n '$slotCheckList' ]; then
        if [ -n "`$slot_checks_read" ]; then cat '$remoteScratch/slot-checks.out'; else run_slot_checks; fi
    fi
    checkfail=`$slot_checkfail
$checkBlocks
    if [ `$checkfail -ne 0 ]; then
        # ``checkfail`` says a deciding check came back red; the caller reads the run's ``checks``
        # entries and gives the run its exit code (11 when nothing else was red). The stage's own
        # ``code`` is left alone here: a reading that came back is a reading, red or not.
        echo '__CAMEL_REMOTE_CHECKS_FAILED__'
    fi
fi
# --- the generated-file step (only with -Generate) ---------------------------
# After the checkers and before the exit code: a file whose own check still fails after being
# regenerated makes this run fail, and the caller's 'rc=0' is then its exit condition. It touches
# ``code`` and not ``checkfail``: it is not one of the -Check rows and must not be counted as one.
$generateStage
# --- the gpu observation ----------------------------------------------------
# After the checkers and outside their ``if``: it is not one of the checks, so it does not need -Check
# to be asked for, and it is not counted by ``N run``. Its own block explains what it reads; the one
# thing it does not do is touch ``code`` -- ``checkfail`` is untouched by it, so no reading it prints can
# decide this run.
$gpuBlock
# A ``-NoBuild`` run that read an install found in another checkout pointed out/<tag> at it for the
# length of the reading (the plan command and the checkers name that path). The link goes with the
# run: a checkout left holding it would answer the next run's out/<tag> with another tree's install,
# which is exactly the "a reading of a tree that is not this run's" the guard exists to refuse.
if [ -n "`${symlinked_install:-}" ]; then
    rm -f "`$R/out/$verifyTag"
    echo "[camel-remote] out/${verifyTag}: the symlink to `$install_found is removed with this run (until the next build, this checkout's out/$verifyTag is empty)"
fi
# --- this run's reading again, before the scratch goes ----------------------------------------
# The checkers, the gpu observation and the generated-file step all write into the same run
# directory, and each of them can rewrite a name the plan already used (a case's ``.out`` is the one a
# ``fail=136`` run lost). The plan's copy is in ``plan/``; everything the later stages wrote is saved
# in ``late/`` beside it, so both are readable and neither is the last writer's alone.
#
# The save takes this run's directory (by the run id) and a post-stage run's directory -- the gpu
# observation starts runner invocations of its own, each with its own run id -- told apart from the
# history the checkout still holds by a file written after the stamp this run touches before its plan.
# The directory's own mtime cannot do that: a checkout that has been cleaned and re-created gives every
# run directory the "now" mtime, and a filter on it copied the whole log into each run's reading.
# One rule for both callers -- this stage and ``-Clean`` -- so "where a reading lives" has one answer:
# ``~/<workroot>/.readings/<run id>/{plan,late}/``.
$saveReadings
case "`${orphan_copy:-}" in
    '') ;;
    *) if [ -f "`$orphan_copy" ]; then cp -a -n "`$orphan_copy" "`$readings/stream.out" 2>/dev/null || true; fi ;;
esac
for f in '$remoteScratch'/*.out; do
    [ -f "`$f" ] || continue
    cp -a -n "`$f" "`$readings/" 2>/dev/null || true
done
printf '%s\t%s\t%s\t%s\n' '$($run.runId)' '$name' "`$(uname -n)" "`$(date -Is)" > "`$readings/where.txt"
readings_record_size "`$readings" "`$(date +%s)" >/dev/null
readings_cap "`$HOME/$($cfg.hostWorkRoot)/.readings" '$($readingsRefNames -join ' ')' '$($readingsRefTrustedFlag)' 'False' "`$HOME/$($cfg.hostWorkRoot)/.records" "`${CAMEL_READINGS_CAP_MB:-20480}" $runName
# The scratch directory goes with the run: doing it here saves a connection. The path carries this
# run's id (``/tmp/camel-remote-<name>-<stamp>``, made above by ``scp -r``), so this is the one
# 'rm -rf' here that removes a directory this run created -- a run that dies before this line
# leaves its own directory behind, and a later run names it instead of deleting it.
cd /tmp && rm -rf '$remoteScratch'
# The exit code travels in-band, on its own line, as the run's last output.
#
# Why: the caller reads ```$LASTEXITCODE`` on the line after the ssh pipeline, so a session that never
# closes takes the code with it -- and 'exit' closes the shell, not the fd that every process the
# run started inherited. On 2026-11-25 four runs printed every reading and hung there, and the record
# that has to name the run's exit could not be written. This line is written after the scratch
# directory is removed, so a marker means the run finished; the caller takes the code from it, cuts
# the session and never waits for an EOF that one leaked writer can withhold forever.
# Nothing this run started outlives it. A child the run left behind keeps the checkout's lock and the
# run's slot after the exit code has been decided: one sweep ran for 26 minutes after the plan had
# already finished, so the run looked over and the next run on that checkout read ``checkout busy``,
# and the run's own exit code was decided while a case it never asked for was still running. The
# children are named, ended by their own pids and waited for -- a leftover that will not die is
# printed rather than hidden, because a silent kill would conceal the very thing this line ends.
run_leftovers=`$(jobs -p)
if [ -n "`$run_leftovers" ]; then
    echo "[camel-remote] ending what this run started and did not collect: `$(printf '%s ' `$run_leftovers)"
    for run_leftover_pid in `$run_leftovers; do kill -TERM "`$run_leftover_pid" 2>/dev/null || true; done
    # The wait names the leftovers. A bare ``wait`` also waits for the process substitutions, and the
    # two tees that copy this run's streams are process substitutions: each one ends only when this
    # shell closes its end, which it does two lines below, so a bare ``wait`` here never returns.
    wait `$run_leftovers 2>/dev/null
fi
# A run that stayed in its slot's tree has read it and the readings are packed: the slot can go to the
# next run now. ``release_slot`` reads the
# holder record this run wrote at ``take_slot`` and clears it before closing the lock; the record is
# kept beside the tree as the last holder's so the next run's restore can name whose changes it is
# discarding. A ``-NoBuild`` run never took the slot, so nothing is closed for it.
if [ -n "`${CAMEL_SLOT_BUILD_INDEX:-}" ] && [ -n "`${slot_holder_file:-}" ]; then
    release_slot 7
    echo "[camel-remote] build slot returned"
fi
stage_end after-plan
echo "[camel-remote] stages: `$stage_line"
echo "__CAMEL_REMOTE_EXIT__=`$code"
# The exit builtin ends the shell, not the two descriptors the tees are reading: bash keeps its own end
# open while it waits for them, they never see EOF, and the session the caller holds stays open with
# the checkout lock on it. Closing them here lets each tee end on its own.
exec 1>&- 2>&-
exit `$code
"@

    # The script travels as a file: a string piped into `ssh bash -s` arrives with the pipe's
    # encoding, and a CR before a newline makes exit 0 fail with "numeric argument required".
    # The plan command, byte for byte. `camel-run plan` executes this file and holds the test slot for
    # as long as it runs, so the command the gate meant to run and the command that ran are the same
    # characters.
    $planFile = Join-Path $scratch 'plan.sh'
    [System.IO.File]::WriteAllText($planFile, ($runPlan -replace "`r`n", "`n") + "`n",
        (New-Object System.Text.UTF8Encoding($false)))
    if ($runRequest) {
        [System.IO.File]::WriteAllText((Join-Path $scratch 'run-argv.txt'), (Get-CamelRunArgvText -Request $runRequest),
            (New-Object System.Text.UTF8Encoding($false)))
        [System.IO.File]::WriteAllText((Join-Path $scratch 'run-camel.sh'),
            ((Get-CamelRunHostScript -VerifyTag $verifyTag -RemoteScratch $remoteScratch -TimeoutSeconds $RunCamelTimeoutSeconds -EnvText $hostEnvText) -replace "`r`n", "`n"),
            (New-Object System.Text.UTF8Encoding($false)))
    }
    $scriptFile = Join-Path $scratch 'run.sh'
    [System.IO.File]::WriteAllText($scriptFile, ($remoteScript -replace "`r`n", "`n"),
        (New-Object System.Text.UTF8Encoding($false)))

    # One connection for the whole transfer: scp copies the scratch directory itself, so the remote
    # directory is created by scp and no separate mkdir round trip is needed. (Piping a tar through
    # the PowerShell pipeline would risk re-encoding it; scp keeps the bytes.)
    Add-PhaseMark 'prep'
    $scpWait = Start-CamelWait -What "the copy of the run's scratch directory to the host (scp)" -Where "$scratch -> ${sshHost}:$remoteScratch"
    $scpOutput = & $scpExe -q $script:CamelAliveOptions -r $scratch "${sshHost}:$remoteScratch" 2>&1
    # A copy that broke off can have made the directory, and a second copy would land inside it.
    if ($LASTEXITCODE -ne 0 -and (Wait-CamelHost -SshExe $sshExe -SshHost $sshHost -Step 'the copy of the run script')) {
        & $sshExe $script:CamelAliveOptions $sshHost "rm -rf '$remoteScratch'" 2>&1 | Out-Null
        $scpOutput = & $scpExe -q $script:CamelAliveOptions -r $scratch "${sshHost}:$remoteScratch" 2>&1
    }
    Stop-CamelWait $scpWait
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[camel-remote] scp failed: $scpOutput"
        exit 2
    }
    Add-PhaseMark 'scp'

    # Each line is streamed to the console *and* folded into the holder. The marker lines switch the
    # phase (sync -> build -> plan); everything else goes to the build parser until the plan starts,
    # then to the test parser, matching which local helper would have shown that line.
    #
    # The line handler is a scriptblock and not a `ForEach-Object` body, because the loop that feeds it
    # has to own the process: see `Read-RemoteStream` and the loop below. It is invoked with `.` (dot
    # source) so its assignments land in this script's scope, exactly as they did inside the pipeline.
    # The overlap list names runs, and a run id begins with the pid of the workstation process that
    # started the run. A run that ended leaves its note on the host for up to six hours, so the list
    # the host prints can name runs that are not running; the pid is asked here, where that process
    # lives, and a dead one is dropped. A pid can be reused, so the process must also have started no
    # later than the run's own stamp: a process that began after the run did is another process that
    # happens to carry the same number, not this run. An entry whose first field is not a number is
    # kept: this function judges liveness and nothing else.
    function Get-LiveRuns([string]$text) {
        $kept = New-Object System.Collections.Generic.List[string]
        foreach ($one in ($text -split ',')) {
            $entry = $one.Trim()
            if (-not $entry) { continue }
            $head = ($entry -split ':')[0]
            $fields = $head -split '-'
            $runPid = 0
            if (-not [int]::TryParse($fields[0], [ref]$runPid)) { $kept.Add($entry); continue }
            $proc = Get-Process -Id $runPid -ErrorAction SilentlyContinue
            if ($null -eq $proc) { continue }
            $stamp = if ($fields.Count -gt 1) { $fields[1] } else { '' }
            $ranAt = [datetime]::MinValue
            $hasStamp = $stamp.Length -eq 14 -and [datetime]::TryParseExact($stamp, 'yyyyMMddHHmmss', [System.Globalization.CultureInfo]::InvariantCulture, [System.Globalization.DateTimeStyles]::None, [ref]$ranAt)
            if ($hasStamp) {
                $started = $null
                try { $started = $proc.StartTime } catch { $started = $null }
                if ($null -ne $started -and $started -gt $ranAt.AddMinutes(2)) { continue }
            }
            $kept.Add($entry)
        }
        if ($kept.Count -eq 0) { return 'none' }
        return ($kept -join ',')
    }
    $processRemoteLine = {
        param([string]$line)
        # NOT $clean: PowerShell is case-insensitive and the script has a [switch]$Clean.
        $cleanLine = ($line -replace $ansiPattern, '').Trim()
        # The host's own marks (-TracePhases). Kept for the one segment line printed before the
        # verdict rather than echoed: twelve timestamp lines in the middle of a build's output are
        # noise to a reader and to every parser downstream.
        if ($cleanLine -match '^PHASE_MARK (\S+) (\d+)$') {
            if ($null -eq $script:firstRemoteMarkAt) { $script:firstRemoteMarkAt = Get-Date }
            $script:remoteMarks.Add([pscustomobject]@{ name = $Matches[1]; ms = [int]$Matches[2] })
            return
        }
            # The registry's heartbeat and its slot reading. The host reports how many runs of this
            # run's kind hold a slot every 10 s whether or not the work prints anything, and a row
            # written here carries `stageSeconds` -- a number that changes because the stage is still
            # running -- so "alive and quiet" stays a different reading from "dead". Neither line is
            # printed: ten a minute would drown the run they measure, and the registry is where a
            # reader looks.
            if ($cleanLine -match '^HOST_SLOTS\s+held=(\d+)\s*$') {
                $run.slotsInUse = [int]$Matches[1]
                $sincePublish = ((Get-Date) - $publishClock.at).TotalSeconds
                # A reading that moved is worth a row, at most one every 10 s; when nothing moved, a
                # heartbeat row at most one every 60 s (the panel treats five silent minutes as dead).
                if (($run.slotsInUse -ne $publishedSlotsInUse -and $sincePublish -ge 10) -or $sincePublish -ge 60) {
                    Publish-Run
                }
                return
            }
            # The slots this run holds, printed once by the host when it has taken them.
            if ($cleanLine -match '^HOST_SLOTS_HELD=(\S+)$') {
                $run.slots = $Matches[1]
                Publish-Run
                return
            }
            if ($cleanLine -match '^HOST_ALIVE\s*$') {
                if (((Get-Date) - $publishClock.at).TotalSeconds -ge 60) { Publish-Run }
                return
            }
            # The host names the file it fixed after the plan and its size; the file itself is taken by
            # scp when the run ends (see `Receive-CamelPlanSummary`), never read from this stream.
            if ($cleanLine -match '^SUMMARY_FILE=(/\S.*)$') {
                $summaryHostFile = $Matches[1]
                return
            }
            if ($cleanLine -match '^SUMMARY_BYTES=(\d+)\s*$') {
                $summaryHostBytes = [int64]$Matches[1]
                return
            }
            # -UpdateAstHashes sends the recorded file back on this stream, base64 between two markers.
            # It is a file and not a reading, so it is not printed: the lines are collected and the
            # file is written once the run has ended (the markers bracket the payload in order, so a
            # truncated stream leaves `$astCapture` non-null and nothing is written).
            if ($line -match '__CAMEL_REMOTE_AST_FILE_BEGIN__') {
                $astCapture = New-Object System.Text.StringBuilder
                return
            }
            if ($line -match '__CAMEL_REMOTE_AST_FILE_END__') {
                # The payload is complete: capture ends here and everything after this line (the plan's
                # own output) goes to the console again. Leaving `$astCapture` open would swallow the
                # plan and decode the two together -- which is how the first run of this switch failed.
                $astPayloadText = $astCapture.ToString()
                $astCapture = $null
                return
            }
            if ($null -ne $astCapture) {
                [void]$astCapture.Append($cleanLine)
                return
            }
            # -FetchFile sends one file back the same way the AST record travels: base64 between
            # two markers, collected here and written after the run (so a truncated stream writes
            # nothing rather than half a record).
            if ($cleanLine -match '^FETCH_(MISSING|UNCHANGED)=') {
                $fetchRefused = $true
            }
            if ($line -match '__CAMEL_REMOTE_FETCH_BEGIN__') {
                $fetchCapture = New-Object System.Text.StringBuilder
                return
            }
            if ($line -match '__CAMEL_REMOTE_FETCH_END__') {
                $fetchPayloadText = $fetchCapture.ToString()
                $fetchCapture = $null
                return
            }
            if ($null -ne $fetchCapture) {
                [void]$fetchCapture.Append($cleanLine)
                return
            }
            # -RunCamel sends the invocation's exit code and its two streams back on this stream: a marker for
            # each fact, and each stream as base64 between two markers. Nothing here is printed as it
            # arrives; the reading is printed whole, once the run has ended.
            if ($cleanLine -match $runMarkers.Exit) { $runExit = [int]$Matches[1]; return }
            if ($cleanLine -match $runMarkers.Timeout) { $runTimedOut = $true; return }
            if ($cleanLine -match $runMarkers.Truncated) { $runTruncated[$Matches[1]] = [int64]$Matches[2]; return }
            if ($cleanLine -match $runMarkers.NotRun) { $runNotRun = $Matches[1]; return }
            if ($cleanLine -match $runMarkers.StdoutBegin) { $runCapture = New-Object System.Text.StringBuilder; $runCaptureName = 'stdout'; return }
            if ($cleanLine -match $runMarkers.StderrBegin) { $runCapture = New-Object System.Text.StringBuilder; $runCaptureName = 'stderr'; return }
            if ($cleanLine -match $runMarkers.StdoutEnd -or $cleanLine -match $runMarkers.StderrEnd) {
                if ($null -ne $runCapture) { $runPayload[$runCaptureName] = $runCapture.ToString() }
                $runCapture = $null
                $runCaptureName = ''
                return
            }
            if ($null -ne $runCapture) { [void]$runCapture.Append($cleanLine); return }
            # -Generate sends each generated file back the way the AST record travels, and names the
            # files whose own check still failed; the sync guard sends back a file the host had and
            # the reset would have replaced. All of them are collected here and written after the
            # run: a truncated stream must write nothing rather than half a page.
            if ($line -match '^__CAMEL_REMOTE_GENERATED_TREE__\s+(host|kept)\s+(\S+)$') {
                $generatedTrees[$Matches[1]] = $Matches[2]
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GENERATED_FAILED__\s+(.+)$') {
                $generatedFailed += $Matches[1].Trim()
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GENERATED_DIGEST__\s+(\S+)\s+([0-9a-f]{64})$') {
                $generatedDigests[$Matches[1]] = $Matches[2]
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GENERATED_CHANGED__\s+(\S+)\s+([0-9a-f]{64})\s+([0-9a-f]{64})$') {
                $generatedChanged += [pscustomobject]@{ path = $Matches[1]; read = $Matches[2]; sent = $Matches[3] }
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GENERATED_FILE_BEGIN__\s+(.+)$') {
                $generatedPath = $Matches[1].Trim()
                $generatedCapture = New-Object System.Text.StringBuilder
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GENERATED_FILE_END__') {
                if ($null -ne $generatedCapture) {
                    $generatedFiles += [pscustomobject]@{ path = $generatedPath; payload = $generatedCapture.ToString(); kept = $false }
                }
                $generatedCapture = $null
                $generatedPath = ''
                return
            }
            if ($line -match '^__CAMEL_REMOTE_KEPT_GENERATED__\s+(.+)$') {
                $generatedPath = $Matches[1].Trim()
                $generatedCapture = New-Object System.Text.StringBuilder
                $generatedKept += $generatedPath
                return
            }
            if ($line -match '^__CAMEL_REMOTE_KEPT_GENERATED_END__') {
                if ($null -ne $generatedCapture) {
                    $generatedFiles += [pscustomobject]@{ path = $generatedPath; payload = $generatedCapture.ToString(); kept = $true }
                }
                $generatedCapture = $null
                $generatedPath = ''
                return
            }
            if ($null -ne $generatedCapture) {
                [void]$generatedCapture.Append($cleanLine)
                return
            }
            # The goldens a `-UpdateGolden` run rewrote: one block, a path line and a base64 payload
            # per file, then the count and the state of the host's own listing. Collected here and
            # written together after the run; every line inside the block is consumed, so a stage
            # message is printed under this branch rather than falling through to the parsers below.
            if (Step-CamelGoldenBlock -Block $goldenBlock -Line $line -CleanLine $cleanLine) { return }
            # The row channel (`-ListKnown`): the rows arrive twice on this stream and only one copy
            # is for a person. `--list-known` prints them inline at the end of the run, and the host
            # then repeats them inside the marker block. The inline copy is dropped here and the
            # block is printed verbatim, so the console reads exactly as it did before this channel
            # existed and a caller that captures this output (the merge position does) still gets
            # the rows, between markers it can find.
            #
            # Row-shaped is `{"name":` at the start of a line: that is the runner's own row
            # (`test/tools/run-tests.mjs`, `listedName`), and it is matched only while this run asked
            # for the channel -- an ordinary run's stream is filtered by nothing at all.
            if ($rowsChannel) {
                if ($line -match '__CAMEL_REMOTE_ROWS_START__') {
                    $rowsOpen = $true
                    $rowsSeen = 0
                    Write-Host $line
                    return
                }
                if ($line -match '__CAMEL_REMOTE_ROWS_END__') {
                    $rowsOpen = $false
                    $rowsEnded = $true
                    Write-Host $line
                    return
                }
                if ($rowsOpen) {
                    $rowsSeen++
                    Write-Host $line
                    return
                }
                if ($cleanLine -match '^\{"name"') { return }
            }
            if ($line -match '^AST_UPDATE_EXIT=(\d+)\s*$') {
                $astExit = [int]$Matches[1]
                $run.lastLine = if ($astExit -eq 0) {
                    '[camel-remote] the AST snapshot was recorded on the host'
                } else {
                    "[camel-remote] recording the AST snapshot failed on the host (exit $astExit)"
                }
                Publish-Run
                Write-Host $line
                return
            }
            # --- how the host scheduled this run -----------------------------
            # Four readings, all of them from the host and printed as well as recorded: a duration
            # is only comparable to another duration when the company it
            # was taken with and the load at both ends travel with it. They arrive before the sync
            # marker, so the "first line after SYNCED is the build start" rule below is untouched.

            # The width the run actually got, reported by the stage that got it: the pool's count for
            # the build, `budget_jobs` for the plan. Recorded as it arrives rather than written from
            # `$Jobs` at the start, so a request of 32 is not what the registry reports as what ran.
            if ($cleanLine -match '^HOST_CHECKOUT_WAIT_MS=(\d+)$') {
                $checkoutWaitSeconds = [int64]$Matches[1] / 1000.0
                return
            }
            if ($cleanLine -match '^HOST_JOBS_REQUESTED=(\d+)$') {
                $run.jobsRequested = [int]$Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_BUILD_JOBS=(\d+)$') {
                $run.buildJobs = [int]$Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_JOBS=(\d+)$') {
                $run.jobs = [int]$Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_NAME=(\S+)$') {
                $run.hostName = $Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_LOAD_START=(\S+)$') {
                $run.loadAtStart = $Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_OVERLAP_START=(.*)$') {
                $othersAtStart = Get-LiveRuns $Matches[1].Trim()
                $run.overlapping = @{ atStart = $othersAtStart; atEnd = 'not read' }
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_OVERLAP_END=(.*)$') {
                $othersAtEnd = Get-LiveRuns $Matches[1].Trim()
                if ($null -eq $run.overlapping) {
                    $run.overlapping = @{ atStart = 'unknown'; atEnd = $othersAtEnd }
                } else {
                    $run.overlapping.atEnd = $othersAtEnd
                }
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_LOAD_END=(\S+)$') {
                $run.loadAtEnd = $Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_LOCK_HOLDER=(.*)$') {
                # Who holds this checkout's lock, in the holder's own words: pid, when it took the
                # lock, its run id and its command line. Kept because the run that stops here has to
                # be able to say what it was waiting behind, on the line a reader sees.
                $run.lockHolder = $Matches[1].Trim()
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_LOCK_HOLDERS=(.*)$') {
                # ... and who is actually on the lock file, pid and command each: a holder record names
                # the run that took the lock, which is a different fact once that run is gone.
                $run.lockHolders = $Matches[1].Trim()
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match "^\[camel-remote\] this run's output is kept on the host at (\S+)") {
                # The guard's copy of this run's output, named by the host before anything else runs.
                # Kept so the summary can end with it: a run whose workstation side dies still has a
                # `[SUMMARY]` on the host, and this is the path that finds it.
                $run.hostCopy = $Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            if ($cleanLine -match '^HOST_NOSLOT=(\S+)$') {
                # The host refused to start: the run's own checkout was held and this run either did not
                # ask to wait for it or waited out the deadline. What this line is evidence of is the
                # *fact* -- which resource the host could not take -- and nothing more: `state` and
                # `phase` are decided in one place at the end (`Get-CamelNotBuiltState`).
                # Writing them here as well is how the summary came out `state=build-not-made
                # phase=fail` for six refused runs, with the sentence that says why never printed.
                $run.checkoutHeld = $Matches[1]
                $run.noslotWaitedFor = $Matches[1]
                $held = if ($run.lockHolder) { " -- held by $($run.lockHolder)" } else { '' }
                $run.lastLine = "[camel-remote] state=noslot: no host $($Matches[1]) within the wait$held"
                Publish-Run
                Write-Host $line
                return
            }
            if ($line -match '__CAMEL_REMOTE_PLAN_START__') {
                if ($null -eq $planStartedAt) {
                    $planStartedAt = Get-Date
                    # A plan runs only after a successful build (or with -NoBuild, no build at all).
                    if ($null -eq $buildExit) { $buildExit = 0 }
                    if ($NoBuild) {
                        # The sync-only build holder was useful while it lasted, but no build ran:
                        # clear it without inventing a build in `recent`.
                        Complete-Run $buildStatePath $buildStateMutex $null
                    } else {
                        # The build's own clock, not this process's: queue from the first slot-wait
                        # line to the first build output, build from there to BUILD_EXIT.
                        $buildStartForPanel = if ($null -ne $buildStartedAt) { $buildStartedAt } elseif ($null -ne $syncedAt) { $syncedAt } else { $startedAt }
                        $queueForPanel = if ($null -ne $queueStartedAt) { $queueStartedAt } else { $startedAt }
                        $buildEndForPanel = if ($null -ne $buildFinishedAt) { $buildFinishedAt } else { $planStartedAt }
                        $buildSeconds = [math]::Round(($buildEndForPanel - $buildStartForPanel).TotalSeconds)
                        Complete-Run $buildStatePath $buildStateMutex ([pscustomobject]@{
                            worktree   = $name
                            queuedAt   = $queueForPanel.ToString('o')
                            startedAt  = $buildStartForPanel.ToString('o')
                            finishedAt = $buildEndForPanel.ToString('o')
                            exit       = $buildExit
                            seconds    = $buildSeconds
                            remote     = $remoteName
                        })
                    }
                    # The plan's own clock starts now; queuedAt = startedAt because nothing queued.
                    Set-Holder $testStatePath $testStateMutex ([pscustomobject]@{
                        worktree  = $name
                        path      = $Path
                        pid       = $PID
                        queuedAt  = $planStartedAt.ToString('o')
                        startedAt = $planStartedAt.ToString('o')
                        plan      = @($Plan)
                        target    = $Plan[0]
                        tier      = $Tier
                        # The width the host granted, never the -Jobs the caller wrote: this is the
                        # number a reader compares against the load on the host.
                        jobs      = $run.jobs
                        phase     = 'running'
                        lastLine  = "[camel-remote] running $($Plan -join ', ') on $sshHost"
                        remote    = $remoteName
                    })
                    $run.phase = 'plan'
                    $run.planStartedAt = $planStartedAt.ToString('o')
                    $run.lastLine = "[camel-remote] running $($Plan -join ', ') on $sshHost"
                    Publish-Run
                }
                return
            }
            if ($line -match '__CAMEL_REMOTE_SYNCED__') {
                $syncedAt = Get-Date
                Add-PhaseMark 'synced'
                $what = if ($NoBuild) { "preparing the plan on $sshHost" } else { "building $Config on $sshHost" }
                Set-BuildPhase 'starting' "[camel-remote] synced $name; $what"
                $run.lastLine = "[camel-remote] synced $name; $what"
                Publish-Run
                return
            }
            if ($line -match '__CAMEL_REMOTE_BUILD_FAILED__') {
                Set-BuildPhase 'fail' "[camel-remote] build failed on $sshHost"
                $run.phase = 'fail'
                $run.lastLine = "[camel-remote] build failed on $sshHost"
                Publish-Run
                return
            }
            if ($line -match '__CAMEL_REMOTE_TREE_FAILED__') {
                # The [TREE] block above already names the files; this is only what the panel and the
                # registry show, so it says the one thing that decides the run: the tree under test is
                # not the commit it was given.
                $treeFailed = $true
                $run.phase = 'fail'
                $run.lastLine = "[camel-remote] the tree under test changed during the run on $sshHost (a tracked file was written)"
                Set-BuildPhase 'fail' $run.lastLine
                Publish-Run
                return
            }
            if ($line -match 'the install was collected as a (\S+) build; this run is about the (\S+) build') {
                # The guard's own line, kept so the refusal below can name the two lines by what they say
                # instead of repeating "sources, options or configuration".
                $script:guardStampConfig = $Matches[1]
            }
            if ($line -match '__CAMEL_REMOTE_STALE_BINARY__') {
                $binaryBuildRefusal = Get-CamelBinaryBuildRefusal -Claimed $Config -Installed $script:guardStampConfig `
                    -Tag $verifyTag -HeaderLine ("[camel-remote] build configuration: {0} (-Build {1})" -f $Config, $Build)
                if ($binaryBuildRefusal) { Write-Host "[camel-remote] $binaryBuildRefusal" }
                Set-BuildPhase 'fail' "[camel-remote] -NoBuild refused: out/$verifyTag was built from different sources, options or configuration"
                $run.phase = 'fail'
                $run.lastLine = "[camel-remote] -NoBuild refused: out/$verifyTag was built from different sources, options or configuration"
                Publish-Run
                return
            }
            if ($line -match '__CAMEL_REMOTE_CHECKS_START__') {
                $checksStartedAt = Get-Date
                $run.phase = 'checks'
                $run.lastLine = "[camel-remote] running $($checkNames.Count) checker(s) on $sshHost"
                Publish-Run
                # Only a run with no plan still holds the build phase; a plan replaced the holder with
                # the test one, and either holder shows the run on the host.
                Set-BuildPhase 'checks' $run.lastLine
                return
            }
            # The gpu observation's reading: one machine-readable line, kept apart from the checks
            # because it is not one of them, and kept at all because its `red=[...]` is what the
            # ratchet below compares with the recorded red set. The line still falls through to the
            # tail below, because it is one of the lines a lane reads. A name in the list may hold brackets
            # of its own (the runner reports a file left in the checkout as `[TREE]`), so each list ends at
            # the last bracket the line's fixed text allows and not at the first one.
            if ($cleanLine -match '^check=([A-Za-z0-9._-]+) total=(\S+) pass=(\S+) fail=(\S+) skip=(\S+) refused=(\S+) red=\[(.*)\] red_more=(\d+) seconds=(\S+) state=(\S+) mode=report$') {
                if ($Matches[1] -eq $gpuObservationName) {
                    # The groups are copied out first, because `$Matches` is one variable for the whole
                    # scope: the `if` on `refused` below matches again, and a second `-match` replaces
                    # every group. Read straight from `$Matches`, the groups after that test came back
                    # empty -- `red`, `redMore`, `seconds` and `state` -- so a line that said
                    # `state=read` reached the comparison as "the sweep printed no summary".
                    $reading = @{}
                    foreach ($group in 2..10) { $reading[$group] = $Matches[$group] }
                    # `unknown` is "no value": a run that was never read prints it for every count and
                    # for the red list, and it is parsed to $null and to no names -- never to 0 and
                    # never to a case called `unknown`.
                    $gpuCount = { param($word) if ($word -eq 'unknown') { $null } else { $word } }
                    $gpuReading = [pscustomobject]@{
                        total   = & $gpuCount $reading[2]
                        pass    = & $gpuCount $reading[3]
                        fail    = & $gpuCount $reading[4]
                        skip    = & $gpuCount $reading[5]
                        refused = if ($reading[6] -match '^\d+$') { [int]$reading[6] } else { & $gpuCount $reading[6] }
                        red     = @($reading[7] -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -ne 'unknown' })
                        redMore = [int]$reading[8]
                        seconds = $reading[9]
                        state   = $reading[10]
                    }
                }
            }
            if ($cleanLine -match ('^check=' + [regex]::Escape($gpuObservationName) + '-refused \[(.*)\]$')) {
                $gpuRefused = @($Matches[1] -split ';' | Where-Object { $_.Trim() } | ForEach-Object {
                        $parts = $_.Split('|', 2)
                        [pscustomobject]@{ name = $parts[0].Trim(); why = if ($parts.Count -eq 2) { $parts[1].Trim() } else { '' } }
                    })
            }
            if ($cleanLine -match ('^check=' + [regex]::Escape($gpuObservationName) + '-skipped \[(.*)\]$')) {
                $gpuSkipped = @($Matches[1] -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
            }
            # The failures whose reading was the window's and not the code's -- the runner's own CPU
            # margin, in a window the comparability line calls not comparable. A third answer beside
            # red and refused, and read as its own list so the row can say which cases it was.
            if ($cleanLine -match ('^check=' + [regex]::Escape($gpuObservationName) + '-incomparable \[(.*)\]$')) {
                $gpuIncomparable = @($Matches[1] -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
            }
            # The reason line that follows the reading: `<name>|<reason>` per red, `;` between them.
            # A name is checked against the reason it was recorded for, so a case that is red for a
            # different reason than the one written down is news rather than a known red.
            if ($cleanLine -match '^check=([A-Za-z0-9._-]+)-evidence \[(.*)\]$') {
                if ($Matches[1] -eq $gpuObservationName) {
                    foreach ($evidenceItem in @($Matches[2] -split ';' | Where-Object { $_.Trim() })) {
                        $parts = $evidenceItem.Split('|', 2)
                        if ($parts.Count -eq 2) {
                            $gpuEvidence[$parts[0].Trim()] = $parts[1].Trim()
                        }
                    }
                }
            }
            # The checker's header starts its capture; every line up to the footer is its own output.
            if ($cleanLine -match '^\[camel-remote\] --- check ([A-Za-z0-9._-]+): ') {
                $checkCapturing = $Matches[1]
                $checkCaptured.Clear()
                $checkCaptureTotal = 0
                $run.lastLine = $cleanLine
                Publish-Run
                Write-Host $line
                return
            }
            # What the block read back: one line carrying the checker's exit code, how many lines it
            # printed, whether the tail is the whole output, and the tail itself base64-encoded on one
            # line (the first line that names a problem, then the last 40). Read here, inside the
            # capture, and not printed: the summary and the end of this run are where it is read.
            if ($null -ne $checkCapturing) {
                $tailReading = Get-CamelCheckTailReading -Line $cleanLine
                if ($null -ne $tailReading) {
                    $checkTails[$tailReading.name] = $tailReading
                    $run.lastLine = $cleanLine
                    return
                }
            }
            if ($null -ne $checkCapturing -and $cleanLine -notmatch '^\[camel-remote\] --- ([A-Za-z0-9._-]+): exit (\d+) ---$') {
                if (-not [string]::IsNullOrWhiteSpace($cleanLine)) {
                    $checkCaptureTotal++
                    [void]$checkCaptured.Add($cleanLine)
                    while ($checkCaptured.Count -gt 40) { $checkCaptured.RemoveAt(0) }
                }
                return
            }
            # The per-checker footer: the name and the exit code of one checker, kept for the run's
            # own summary. The line itself is printed, because that is what a lane reads.
            if ($cleanLine -match '^\[camel-remote\] --- ([A-Za-z0-9._-]+): exit (\d+) ---$') {
                # Its own name: `$name` is the checkout's, which the run's verdict line prints, and a
                # checker's name written there reads as that checker's exit.
                $footerName = $Matches[1]
                # The tail line the block printed is the row's reading; the console capture is the
                # fallback for a run whose tail line never arrived, not a second source of it.
                $checkResults += Get-CamelCheckResult -Name $footerName -Exit ([int]$Matches[2]) `
                    -Captured @($checkCaptured) -CapturedTotal $checkCaptureTotal -Tail $checkTails[$footerName]
                $checkCapturing = $null
                $checkCaptured.Clear()
                $run.lastLine = $cleanLine
                Publish-Run
                Set-BuildPhase 'checks' $cleanLine
                Write-Host $line
                return
            }
            if ($line -match '__CAMEL_REMOTE_CHECKS_FAILED__') {
                # A deciding check is red: the reading came back, and the row that is red says so by name.
                # The code the row gives the run is applied at the summary, where the rows are (8 when
                # nothing else was red); this line only keeps the live state honest.
                $run.lastLine = "[camel-remote] a check that decides is red on $sshHost (the reading is back; see the checks entries)"
                Publish-Run
                Set-BuildPhase 'checks' $run.lastLine
                return
            }
            if ($line -match '^check=([A-Za-z0-9._-]+)-comparability (\{.*\})\s+ordinals=(\S*)\s*$' -and
                $Matches[1] -eq $gpuObservationName) {
                $gpuComparabilityText = $Matches[2]
                return
            }
            if ($line -match '^__CAMEL_REMOTE_GPU_NOT_APPLICABLE__ (.*)$') {
                # The host answered that it has no CUDA device. The sentence is the probe's own and
                # travels to the two places a reader looks (the console line and the reading row);
                # the exit code is untouched, because a machine with no device is not a red layer.
                $gpuNotApplicable = $Matches[1].Trim()
                $run.lastLine = "[camel-remote] gpu-plans: not applicable on $sshHost (no CUDA device)"
                Publish-Run
                return
            }
            if ($line -match '^BUILD_EXIT=(\d+)\s*$') {
                $buildExit = [int]$Matches[1]
                $buildFinishedAt = Get-Date
                $run.buildFinishedAt = $buildFinishedAt.ToString('o')
                $run.buildExit = $buildExit
                $run.phase = 'built'
                if ($buildExit -eq 0) {
                    Set-BuildPhase 'done' '[camel-remote] build finished on the host'
                    $run.lastLine = '[camel-remote] build finished on the host'
                    # The record the push hook asks for before a change the build reads goes onto
                    # integration (scripts/hooks/pre-push: check_integration_built). It sits in the
                    # common git directory, so a build made in any worktree of this repository
                    # counts for the commit it built.
                    if ($buildsCommitAlone -and $commonDir -ne '' -and $commit -match '^[0-9a-f]{40}$') {
                        try {
                            $builtDir = Join-Path $commonDir 'camel-built'
                            New-Item -ItemType Directory -Force -Path $builtDir | Out-Null
                            [System.IO.File]::WriteAllText((Join-Path $builtDir $commit), "$Config $((Get-Date).ToString('o'))`n")
                        } catch {
                            Write-Host "[camel-remote] the build of $($commit.Substring(0, 9)) could not be recorded for the push hook: $($_.Exception.Message)"
                        }
                    } elseif ($commonDir -ne '' -and $commit -match '^[0-9a-f]{40}$' -and $dirtyTracked.Count -eq 0) {
                        # The other reason a green build leaves no record, and the one that cost a merge
                        # gate two refusals: an untracked file (a `attrs*.tsv` pulled off a run) is not
                        # carried by the build, so `$buildsCommitAlone` is false and nothing is written
                        # for `camel-built/<sha>`. The push hook then refuses "no commit from there to
                        # the tip was built", which reads as if no build ran. Saying it here, where the
                        # decision is made and the file list is in hand, is the one line that turns
                        # that refusal into a repair; nothing about what is written or when changes.
                        $hintUntracked = @($untracked | Where-Object { $_ -ne $fetchLocalRel })
                        if ($hintUntracked.Count -gt 0) {
                            Write-Host ("[camel-remote] {0} untracked file(s) in the tree ({1}), so this build recorded no camel-built/{2}: integration's hook will refuse 'no commit from there to the tip was built' -- move them aside, build, move them back (their content does not change)" -f $hintUntracked.Count, (($hintUntracked | Select-Object -First 3) -join ', '), $commit.Substring(0, 9))
                        }
                    }
                } else {
                    Set-BuildPhase 'fail' "[camel-remote] build failed on the host (exit $buildExit)"
                    $run.lastLine = "[camel-remote] build failed on the host (exit $buildExit)"
                }
                Publish-Run
                Write-Host $line
                return
            }
            # A build that ran and made no step: the tree is already the latest, and the install
            # below it is this tree's own. Recorded as its own reading rather than inferred from the
            # exit code, because the state of a run that ends without its plan is decided from what
            # the build said, and "nothing to rebuild" has to arrive as a reading, not as a silence.
            if ($line -match '^BUILD_UPTODATE=1\s*$') {
                $run.buildUptodate = $true
                Publish-Run
                Write-Host $line
                return
            }
            # The install a `-NoBuild` run reads, when the guard found it by fingerprint somewhere
            # other than this checkout's own out/<tag>. Kept on the row, because a reading is only
            # comparable with another from the same install and its own lines are the only place the
            # path is said.
            if ($line -match '^\[camel-remote\] -NoBuild: install=(\S+)') {
                $run.install = $Matches[1]
                Publish-Run
                Write-Host $line
                return
            }
            # A queue is a wait for a slot now, and the wait is this side's own: a run that finds every
            # slot it may take held prints its waiting line and blocks there, so the only queue a run
            # records is the one before it started. Nothing here waits for a token any more, so no line on
            # host's stream starts a queue.
            if ($cleanLine -match '^\[camel-remote\] waiting for a free (build|test) slot') {
                if ($null -eq $queueStartedAt) { $queueStartedAt = Get-Date }
                $run.phase = 'queued'
                $run.queuedAt = $queueStartedAt.ToString('o')
                # Which gate this wait was for. `queuedAt` keeps one meaning ("waiting for admission
                # began here") and this field says which gate it was, rather than the same key meaning
                # two things across one file.
                $run.queuedAtKind = 'slot'
                $run.queueSeconds = $slotWaitedSoFar
                $run.lastLine = $cleanLine
                Set-BuildPhase 'queued' $cleanLine
                Publish-Run
                Write-Host $line
                return
            }
            # The host counts the wait once a minute; the row says how long it is while it lasts.
            if ($cleanLine -match '^\[camel-remote\] still waiting for a free (?:build|test) slot: (\d+) s') {
                $run.queueSeconds = $slotWaitedSoFar + [int]$Matches[1]
                $run.lastLine = $cleanLine
                Publish-Run
                Write-Host $line
                return
            }
            # The end of that wait, with the seconds the host counted. The wait is not compile time, so a
            # build that had to wait starts here.
            if ($cleanLine -match '^\[camel-remote\] waited (\d+) s for a free (build|test) slot') {
                $waitedFor = $Matches[2]
                $slotWaitedSoFar += [int]$Matches[1]
                $run.queueSeconds = $slotWaitedSoFar
                if ($waitedFor -eq 'build') {
                    $buildStartedAt = Get-Date
                    $run.buildStartedAt = $buildStartedAt.ToString('o')
                    $run.phase = 'building'
                    Set-BuildPhase 'compiling' "[camel-remote] building $Config on $sshHost"
                }
                $run.lastLine = $cleanLine
                Publish-Run
                Write-Host $line
                return
            }
            # The first line after the sync marker is the build command's first output. That is the
            # build start: before it, the run was transferring or queued, and neither is compile time.
            if (-not $NoBuild -and $null -ne $syncedAt -and $null -eq $buildStartedAt -and
                $null -eq $planStartedAt) {
                $buildStartedAt = Get-Date
                $run.buildStartedAt = $buildStartedAt.ToString('o')
                $run.phase = 'building'
                $run.lastLine = $cleanLine
                Publish-Run
                Set-BuildPhase 'compiling' "[camel-remote] building $Config on $sshHost"
            }
            if ($null -eq $planStartedAt) {
                Update-BuildProgress $line
                if ($null -ne $buildStartedAt) {
                    $run.lastLine = $cleanLine
                    if ($cleanLine -match '^\[(\d+)/(\d+)\]') {
                        $run.done = [int]$Matches[1]
                        $run.total = [int]$Matches[2]
                    }
                    # Progress lines can arrive several times a second; the registry only needs a
                    # heartbeat, so throttle to one snapshot every few seconds.
                    if (((Get-Date) - $publishClock.at).TotalSeconds -ge 3) {
                        Publish-Run
                        $publishClock.at = Get-Date
                    }
                }
            } else {
                Update-TestProgress $line
                # The runner's own words about an approval it used: only a run that needed one says so.
                if ($cleanLine -match '^\[APPROVED\] approved: (\S+)') {
                    $run.approvedBy = $Matches[1]
                    $run.lastLine = $cleanLine
                    Publish-Run
                }
                # The runner's own words about its cap: the heading carries how many cases it left unrun.
                if ($cleanLine -match '^\[CAP\] .*: not run \((\d+) case') {
                    $run.capped = $true
                    $run.cappedUnrun = [int]$Matches[1]
                    $run.lastLine = $cleanLine
                    Publish-Run
                }
                if (((Get-Date) - $publishClock.at).TotalSeconds -ge 3) {
                    $run.lastLine = $cleanLine
                    $run.phase = 'plan'
                    Publish-Run
                    $publishClock.at = Get-Date
                }
            }
            Write-Host $line
        }
    # --- the stream, with an end -----------------------------------------------
    #
    # Why this is not `& $sshExe ... | ForEach-Object { ... }` any more. The exit code was read on the
    # line after that pipeline, so a channel that did not close took the code with it -- and `exit
    # $code` closes the remote shell, not the stdout fd that every process the run started inherited.
    # Measured 2026-11-25: four runs printed [SPLIT] and then returned nothing; the registry entry of
    # one of them says `phase=plan, exit=null, finishedAt=null`, which is the line after the pipeline
    # never having run. Killing the ssh by hand was the only way on, and it left the reading with no
    # exit code and no record.
    #
    # Here the process is this script's own: the code arrives as the host's last line
    # (`__CAMEL_REMOTE_EXIT__=<code>`), the session is cut as soon as that marker is read, and a run
    # that has printed its [SPLIT] and then goes silent is cut after -FinishTimeoutSeconds. Nothing
    # before [SPLIT] is ever cut: a quiet plan is a slow plan, not a hang.
    $streamOut = Join-Path $scratch 'stream.out'
    $streamErr = Join-Path $scratch 'stream.err'
    foreach ($streamFile in @($streamOut, $streamErr)) {
        if (Test-Path -LiteralPath $streamFile) { Remove-Item -LiteralPath $streamFile -Force }
    }
    Add-PhaseMark 'ssh'
    $streamProc = Start-HostProcess -Exe $sshExe `
        -Arguments (@($CamelAliveOptions) + @($sshHost, "bash '$remoteScratch/run.sh'")) `
        -OutFile $streamOut -ErrFile $streamErr
    $streamOutState = @{ path = $streamOut; pos = [long]0; carry = (New-Object byte[] 0) }
    $streamErrState = @{ path = $streamErr; pos = [long]0; carry = (New-Object byte[] 0) }
    $streamEncoder = New-Object System.Text.UTF8Encoding($false)
    $streamExit = $null
    $streamTimedOut = $false
    $finishArmed = $false
    $lastStreamData = Get-Date
    $finishLimit = if ($FinishTimeoutSeconds -gt 0) { $FinishTimeoutSeconds } else { 0 }
    # Which stage was running the last time the run said anything. The cutoff message names it,
    # because "cut while the checker clang-syntax was compiling" and "the plan finished and nobody
    # took its code" are different situations with different next steps, and one sentence has to
    # tell them apart on its own.
    $silentStage = 'the plan'
    $draining = $false
    # The run's copy on the host and how much of it has arrived: what a lost connection is resumed from.
    $copyPath = ''
    $receivedBefore = [long]0
    $attachEnded = $false
    $attachCount = 0
    $lostAt = $null
    $attachAt = $null
    # The host's output is what this loop waits for, and a run that is queued on the host, building or
    # inside one case prints nothing for minutes. It says what it waits for, then once a minute how long
    # the host has been silent and which stage spoke last, and how long the whole stream took.
    $streamWhat = "the host run's output (ssh $sshHost, bash $remoteScratch/run.sh)"
    Write-Host "[camel-remote] waiting for $streamWhat (run $($run.runId); the host's own waits are named by the host)"
    $streamClock = [Diagnostics.Stopwatch]::StartNew()
    $streamNextBeat = 60
    # A `-Cancel` elsewhere asks this run to stop by leaving a file named for this run's id under
    # `cancel-requests/` in stateDir. The request is read here, in the loop that already waits on the
    # stream: the run then ends this side itself, says `state=cancelled` and exits 10, so the caller
    # gets a word of its own instead of a killed process's exit status. The canceller force-kills only
    # when the file goes unanswered past its grace, and that case is recorded as `cancelled-forced`.
    $cancelRequestPath = Join-Path $cfg.stateDir ("cancel-requests\{0}.stop" -f $run.runId)
    $cancelRequested = $false

    while ($true) {
        $arrived = $false
        foreach ($line in (Read-RemoteStream $streamOutState $streamEncoder)) {
            # Only a line that carries a reading postpones the finish deadline; see
            # `Test-CamelRemoteReadingLine`.
            if (Test-CamelRemoteReadingLine $line) { $arrived = $true }
            # The host's last line, written after the scratch directory is removed: the run finished
            # and this is its code, whatever the channel does afterwards.
            if ($line -match '^__CAMEL_REMOTE_EXIT__=(\d+)\s*$') {
                $streamExit = [int]$Matches[1]
                continue
            }
            # What has announced itself since: the stages print a header naming themselves, so the
            # last one seen is where the run was when the silence began. `[SPLIT]` is the plan
            # runner's last line, so what follows it is the run's tail until something else says so.
            if ($line -eq '__CAMEL_REMOTE_ATTACH_END__') { $attachEnded = $true; continue }
            if ($copyPath -eq '') { $copyPath = Get-CamelRunCopyPath $line }
            if ($line -match '^\[SPLIT\]') {
                $finishArmed = $true
                $silentStage = "the run's tail (the tree probe and the scratch removal)"
            } elseif ($line -match '^\[camel-remote\] --- check (\S+):') {
                $silentStage = "the checker $($Matches[1])"
            } elseif ($line -match '^\[camel-remote\] --- (\S+):\s') {
                $silentStage = "the $($Matches[1]) stage"
            } elseif ($line -match '^__CAMEL_REMOTE_CHECKS_START__') {
                $silentStage = 'the checkers'
            }
            . $processRemoteLine $line
        }
        foreach ($line in (Read-RemoteStream $streamErrState $streamEncoder)) {
            $arrived = $true
            Write-Host $line
        }
        if ($arrived) { $lastStreamData = Get-Date; $streamNextBeat = 60 }
        $streamSilent = ((Get-Date) - $lastStreamData).TotalSeconds
        if ($streamSilent -ge $streamNextBeat) {
            Write-Host ("[camel-remote] still waiting for {0}: {1} s since its last line, last stage seen: {2}" -f $streamWhat, [int]$streamSilent, $silentStage)
            $streamNextBeat += 60
        }
        if ($null -ne $streamExit) { break }
        if ($streamProc.HasExited) {
            # One more pass takes whatever it wrote on its way out; the pass after that finds
            # nothing, and that is the end of the stream.
            if (-not $draining) { $draining = $true; continue }
            if ($streamOutState.pos -gt 0) { $lostAt = $null }
            if ($null -eq $lostAt) { $lostAt = Get-Date }
            $step = Get-CamelStreamStep -HasExit ($null -ne $streamExit) -CopyPath $copyPath -AttachEnded $attachEnded `
                -LostSeconds ((Get-Date) - $lostAt).TotalSeconds -SessionExit $streamProc.ExitCode -Attached $attachCount
            if ($step -ne 'attach') { break }
            if ($null -eq $attachAt) {
                # The bytes that arrived are counted over every session; the partial line at the break is
                # kept and completed by the next one.
                $receivedBefore += $streamOutState.pos
                if ($streamOutState.pos -gt 0) {
                    Write-Host ("[camel-remote] the connection to the run was lost after {0} bytes; the run goes on on the host, reading on from {1}" -f $receivedBefore, $copyPath)
                }
                $attachAt = (Get-Date).AddSeconds($CamelAttachPauseSeconds)
                $streamOutState.pos = [long]0
                $streamOutState.path = ''
            } elseif ((Get-Date) -ge $attachAt) {
                $attachAt = $null
                $attachCount++
                $attachOut = Join-Path $scratch "stream-$attachCount.out"
                $attachErr = Join-Path $scratch "stream-$attachCount.err"
                $streamProc = Start-HostProcess -Exe $sshExe `
                    -Arguments (@($CamelAliveOptions) + @($sshHost, (Get-CamelAttachCommand -CopyPath $copyPath -Received $receivedBefore))) `
                    -OutFile $attachOut -ErrFile $attachErr
                $streamOutState = @{ path = $attachOut; pos = [long]0; carry = $streamOutState.carry }
                $streamErrState = @{ path = $attachErr; pos = [long]0; carry = (New-Object byte[] 0) }
                $draining = $false
            }
        }
        if ($finishArmed -and $finishLimit -gt 0 -and
            ((Get-Date) - $lastStreamData).TotalSeconds -ge $finishLimit) {
            $streamTimedOut = $true
            break
        }
        if ($cancelRequested -eq $false -and (Test-Path -LiteralPath $cancelRequestPath)) {
            # The request is taken once. The run is the one that says it stopped: the file is removed
            # (so a later run of the same id does not inherit it), this side of the stream is ended,
            # and the code below is the cancel's own. The host side ends with this side, exactly as it
            # does when this process is killed -- the watchdog's own rule.
            $cancelRequested = $true
            Remove-Item -LiteralPath $cancelRequestPath -Force -ErrorAction SilentlyContinue
            Write-Host ("[camel-remote] a -Cancel asked this run to stop (run {0}): ending this side of the stream, and the run reports state=cancelled itself" -f $run.runId)
            Stop-HostProcess $streamProc
            break
        }
        Start-Sleep -Milliseconds 150
    }

    Write-Host ("[camel-remote] waited {0} s for {1}" -f [int]$streamClock.Elapsed.TotalSeconds, $streamWhat)
    if ($cancelRequested) {
        # The request was read and this side of the stream is already ended. The code is the cancel's
        # own: not the cut session's, and not a red build's -- a cancelled run is not a failed run.
        $code = 10
        if (-not $streamProc.HasExited) { Stop-HostProcess $streamProc }
    } elseif ($null -ne $streamExit) {
        # The marker is the run's own report of its exit code. It is taken and the session is cut:
        # waiting for the channel to close is exactly what this cannot do.
        $code = $streamExit
        if (-not $streamProc.HasExited) { Stop-HostProcess $streamProc }
    } elseif ($streamTimedOut) {
        # The third state. Not a pass: nothing here says the run's checkers were green. Not a red
        # reading either: every line the run printed is above, and the caller can compare the rows
        # that did arrive. The code is unknown, and the summary below says so (exit 7).
        Stop-HostProcess $streamProc
        $code = 7
        $exitUnknown = $true
        Write-Host ("[camel-remote] {0} went silent {1} s after [SPLIT] while {2} was running, so the session was cut; the readings above are kept and the exit code was not obtained" -f `
            $name, $FinishTimeoutSeconds, $silentStage)
    } elseif ($attachCount -gt 0) {
        # The run ended without saying its code, or stayed out of reach: what arrived is above, and it
        # is not a complete reading.
        $code = 2
        Write-Host ("[camel-remote] {0}; what it printed is on the host at {1}" -f $(
            if ($attachEnded) { 'the run ended on the host without an exit code' }
            else { "the host could not be reached for $CamelAttachLimitSeconds s" }), $copyPath)
    } else {
        # ssh's own status is the remote command's when it exits by itself.
        $code = $streamProc.ExitCode
    }
    $finishedAt = Get-Date
    if ($null -ne $summaryHostFile) {
        $summaryTarget = Join-Path (Join-Path $Path "test/results/fetched/$runName") 'summary.json'
        $summaryPart = $summaryTarget + '.part'
        $summaryDir = Split-Path -Parent $summaryTarget
        if ($summaryDir -and -not (Test-Path -LiteralPath $summaryDir)) {
            New-Item -ItemType Directory -Path $summaryDir -Force | Out-Null
        }
        if (Test-Path -LiteralPath $summaryPart) { Remove-Item -LiteralPath $summaryPart -Force }
        $summaryWait = Start-CamelWait -What "the plan's summary.json back from the host (scp)" -Where "${sshHost}:$summaryHostFile -> $summaryTarget"
        try {
            $summaryScp = & $scpExe -q $script:CamelAliveOptions "${sshHost}:$summaryHostFile" $summaryPart 2>&1
        } finally {
            Stop-CamelWait $summaryWait
        }
        $summaryGot = if (Test-Path -LiteralPath $summaryPart) { (Get-Item -LiteralPath $summaryPart).Length } else { -1 }
        if ($LASTEXITCODE -ne 0 -or $summaryGot -lt 0) {
            Write-Host ("[camel-remote] readings: run {0}'s summary.json is at {1} on the host and could not be copied ({2}); nothing was written to {3}" -f
                $runName, $summaryHostFile, ($summaryScp | Out-String).Trim(), $summaryTarget)
            if ($code -eq 0) { $code = 2 }
        } elseif ($null -eq $summaryHostBytes -or $summaryGot -ne $summaryHostBytes) {
            Write-Host ("[camel-remote] readings: run {0}'s summary.json came back with {1} bytes, expected {2}; the file is at {3} on the host; nothing was written to {4}" -f
                $runName, $summaryGot, $(if ($null -ne $summaryHostBytes) { $summaryHostBytes } else { 'no size' }), $summaryHostFile, $summaryTarget)
            Remove-Item -LiteralPath $summaryPart -Force
            if ($code -eq 0) { $code = 2 }
        } else {
            Move-Item -LiteralPath $summaryPart -Destination $summaryTarget -Force
            $summarySentBack = $true
            Write-Host ("[camel-remote] readings: run {0}'s summary.json ({1} bytes) is on the workstation at {2} -- the copy the host fixed right after the plan, before the checkers and the gpu observation ran" -f
                $runName, $summaryGot, $summaryTarget)
        }
    }
    # The end load is taken here, not after the summaries below: this is the moment the run stopped
    # being the thing that loaded the host, and a reading taken a minute later is a reading of other
    # people's work. The summary further down reuses this reading instead of taking a second one.
    if ($null -eq $loadEnd) { $loadEnd = Get-HostLoad }
    if ($null -ne $loadEnd) { $run.loadAtEnd = "$([math]::Round($loadEnd[0], 2))" }
    if ($null -eq $run.loadAtStart -and $null -ne $loadStart) {
        $run.loadAtStart = "$([math]::Round($loadStart[0], 2))"
    }
    # `read` is the state of a run that got its readings. A run that ends with nothing built got none:
    # the plan never started, and `state=read buildJobs=not built planJobs=no plan` said "read" about a
    # run that read nothing -- two lanes took that for a reading in one night. So the state names which
    # way nothing was built (see `Get-CamelNotBuiltState`), and the sentence below the summary says it in
    # words.
    $notBuilt = $null
    # A build that ran and made no step is not a run with nothing built: the tree was already the
    # latest, the install under it is this tree's own, and the plan reads the install that is there.
    # So this case is never one of the not-built states, whatever the exit code says -- the exit code
    # of such a run is the plan's (or the build's), not a verdict about a build that had nothing left
    # to do.
    #
    # "Nothing was built" also has to mean "and nothing was read": `-NoBuild` runs never build, so
    # their exit code is the plan's -- and a red check (8, or the plan's own number) was
    # once read as `build-not-made` and told a reader with a plan's [SUMMARY] above them that no plan
    # had run. The plan stage's own
    # start is what says a reading exists; without it, and with nothing built, the state names the
    # way the run had nothing to read.
    if ($run.checkoutHeld -or ($null -eq $run.buildJobs -and $code -ne 0 -and $null -eq $planStartedAt -and -not $run.buildUptodate)) {
        $notBuilt = Get-CamelNotBuiltState -BuildFailed:($null -ne $buildExit -and $buildExit -ne 0) `
            -BuildExit $(if ($null -ne $buildExit) { [int]$buildExit } else { -1 }) `
            -Cancelled:$streamTimedOut -NotRequested:($NoBuild -and $null -eq $buildExit) `
            -CheckoutHeld ([string]$run.checkoutHeld)
        $run.state = $notBuilt.State
    }
    if ($null -eq $run.state) { $run.state = 'read' }
    # A run that answered a stop request says so in its own word, whatever it had built or planned by
    # then: `read` would claim it read something to the end, and `fail` would claim something went
    # wrong. The word and the sentence both come from the one place that classifies such endings.
    if ($cancelRequested) {
        $notBuilt = Get-CamelNotBuiltState -CancelledByRequest
        $run.state = $notBuilt.State
        $code = 10
    }
    $run.finishedAt = $finishedAt.ToString('o')
    $run.exit = $code
    # `unknown` is the third state and not a shade of either: a record that says `exit 0` or `exit 1`
    # is a claim about the run, and this one makes no claim -- the readings are what it has.
    $run.phase = if ($exitUnknown) { 'unknown' } elseif ($code -eq 0) { 'done' } else { 'fail' }
    # ...unless the classifier above published a phase of its own: a run that never started is not a
    # failed run, and its word comes from the same one place its state does.
    if ($notBuilt -and $notBuilt.Phase) { $run.phase = $notBuilt.Phase }
    Publish-Run

    # The goldens a `-UpdateGolden` run rewrote, written as one set. The recording run is green
    # because it compared against the files it had just written; if those files stay on the host, the
    # next run compares the same tree against the old ones and is red -- the "recorded green, red on
    # the next run" reading that gets attributed to a stale build or to nondeterministic output.
    #
    # The block is all or nothing, and a failure writes nothing and is exit 2 (the transfer's failure,
    # not the tests'): it reached its end marker, the host read its own list (`GOLDENS_STATE=read`;
    # `unread` would otherwise arrive as a count of zero), and the number of payloads equals the count
    # the host announced. Inside a whole block every file is carried to its own path whether the file
    # here was absent, empty, untracked or tracked; a file that cannot be (a path outside `test/` and
    # the `golden/` directories, a payload that arrived damaged, a write that failed) is named with
    # its reason and is exit 2, and the others are still written. The path rule is also what stops a
    # host path from reaching this checkout at all (`camel-remote-goldens.ps1`).
    if ($UpdateGolden) {
        $goldenResult = Write-CamelGoldenSet -Block $goldenBlock -Root $Path
        if ($goldenResult.Problems.Count -gt 0) {
            foreach ($goldenProblem in $goldenResult.Problems) { Write-Host ("[camel-remote] goldens: {0}" -f $goldenProblem) }
            if ($code -eq 0) { $code = 2 }
        }
    }

    # The `-RunCamel` reading: printed whole and written under test/results/fetched/<run>/. It is not part
    # of the verdict, so the run's code is left as it is -- except that a reading that did not arrive
    # (the host never ran it, or the stream ended before its markers) is a transfer's failure, exit 2.
    if ($runRequest) {
        if ($null -eq $runExit -or $null -ne $runNotRun) {
            $runWhy = if ($null -ne $runNotRun) { "the host did not start it (the admission ended with ${runNotRun})" } else { 'the run''s stream ended before the invocation''s markers' }
            Write-Host "[camel-remote] -RunCamel: no reading came back -- $runWhy"
            if ($code -eq 0) { $code = 2 }
        } else {
            $runBytes = @{}
            foreach ($runName2 in @('stdout', 'stderr')) {
                $runText = ($runPayload[$runName2] -replace '\s', '')
                if ($runText.Length % 4 -ne 0 -or $runText -notmatch '^[A-Za-z0-9+/]*={0,2}$') {
                    Write-Host "[camel-remote] -RunCamel: the $runName2 did not arrive intact ($($runText.Length) chars); nothing was written"
                    $runBytes = $null
                    if ($code -eq 0) { $code = 2 }
                    break
                }
                $runBytes[$runName2] = [System.Convert]::FromBase64String($runText)
            }
            if ($null -ne $runBytes) {
                $runDir = Write-CamelRunReading -Root $Path -RunName $runName -Stdout $runBytes['stdout'] -Stderr $runBytes['stderr'] -ExitCode $runExit
                Write-Host "[camel-remote] -RunCamel: camel $($runRequest.Argv -join ' ')"
                Write-Host "[camel-remote] --- stdout ($($runBytes['stdout'].Length) bytes) ---"
                $runOut = [System.Text.Encoding]::UTF8.GetString($runBytes['stdout'])
                if ($runOut -ne '') { Write-Host $runOut.TrimEnd("`r", "`n") }
                Write-Host "[camel-remote] --- stderr ($($runBytes['stderr'].Length) bytes) ---"
                $runErr = [System.Text.Encoding]::UTF8.GetString($runBytes['stderr'])
                if ($runErr -ne '') { Write-Host $runErr.TrimEnd("`r", "`n") }
                foreach ($runCut in @($runTruncated.Keys)) {
                    Write-Host "[camel-remote] -RunCamel: the $runCut was $($runTruncated[$runCut]) bytes and only the first $($script:CamelRunStreamCap) were brought back"
                }
                if ($runTimedOut) {
                    Write-Host "[camel-remote] -RunCamel: ended after $RunCamelTimeoutSeconds s (the limit); the exit code below is timeout's, not camel's"
                }
                Write-Host "[camel-remote] --- exit $runExit ---"
                Write-Host "[camel-remote] -RunCamel: the reading is in $runDir (run.stdout, run.stderr, run.exit)"
            }
        }
    }
    # The generated files `-Generate` produced on the host, and any the sync guard kept from a run
    # before this one: written into this tree here, for the same reason the goldens are written after
    # the run. Written only when this run's code is 0 and no file's own check failed, so a failed
    # step leaves every page as it was instead of half-regenerated. The bytes are the host's build's
    # own output; a merge seat does not build, so this is where its generated pages come from.
    if ($generatedFiles.Count -gt 0) {
        $generatedWanted = @{}
        foreach ($generatedEntry in $generatedHostEntries) { $generatedWanted[($generatedEntry.file -replace '\\', '/')] = $true }
        $generatedProblems = @()
        $generatedWritten = 0
        $generatedSame = 0
        $generatedWrittenList = @()
        foreach ($generatedOne in $generatedFiles) {
            $generatedRel = ($generatedOne.path -replace '\\', '/')
            if ($generatedRel -eq '' -or $generatedRel.StartsWith('/') -or $generatedRel -match '(^|/)\.\.(/|$)') {
                $generatedProblems += "the host named a path this write may not take: '$generatedRel'"
                continue
            }
            if (-not $generatedOne.kept -and -not $generatedWanted.ContainsKey($generatedRel)) {
                $generatedProblems += "the host sent back '$generatedRel', which scripts/generated-files.json does not mark host"
                continue
            }
            # Which tree the host made this file in: only a file of this tree's commit is written.
            $generatedTreeKind = if ($generatedOne.kept) { 'kept' } else { 'host' }
            $generatedTreeVerdict = Get-CamelGeneratedTreeVerdict `
                -HostSha ([string]$generatedTrees[$generatedTreeKind]) -StagedSha $commit `
                -LocalSha ("$(git -C $Path rev-parse HEAD 2>$null)".Trim())
            if (-not $generatedTreeVerdict.Write -and $generatedOne.kept) {
                Write-Host ("[camel-remote] generated: '{0}': kept from host tree {1}, not the local tree {2}; discarded, not written back" -f $generatedRel, $generatedTreeVerdict.HostSha, $generatedTreeVerdict.Against)
                continue
            }
            if (-not $generatedTreeVerdict.Write) {
                $generatedProblems += ("'{0}': {1}" -f $generatedRel, $generatedTreeVerdict.Message)
                continue
            }
            $generatedPayload = ($generatedOne.payload -replace '\s', '')
            if ($generatedPayload.Length -eq 0 -or $generatedPayload.Length % 4 -ne 0 -or $generatedPayload -notmatch '^[A-Za-z0-9+/]*={0,2}$') {
                $generatedProblems += ("'{0}': the payload did not arrive intact ({1} characters)" -f $generatedRel, $generatedPayload.Length)
                continue
            }
            $generatedBytes = [System.Convert]::FromBase64String($generatedPayload)
            # The bytes about to be written, hashed the same way the host hashed its copy: a digest it
            # did not print, or one that names other bytes, is a refusal -- the file would be written
            # and never checked.
            $generatedWriter = [System.Security.Cryptography.SHA256]::Create()
            try {
                $generatedHashed = ($generatedWriter.ComputeHash($generatedBytes) | ForEach-Object { $_.ToString('x2') }) -join ''
            } finally {
                $generatedWriter.Dispose()
            }
            if (-not $generatedOne.kept) {
                if (-not $generatedDigests.ContainsKey($generatedRel)) {
                    $generatedProblems += ("'{0}': the host sent the file back without a digest of the copy its check read" -f $generatedRel)
                    continue
                }
                if ($generatedDigests[$generatedRel] -ne $generatedHashed) {
                    $generatedProblems += ("'{0}': the bytes written here are not the copy the host's check read (host {1}, written {2})" -f $generatedRel, $generatedDigests[$generatedRel], $generatedHashed)
                    continue
                }
            }
            $generatedTarget = Join-Path $Path $generatedRel
            $generatedBefore = if (Test-Path -LiteralPath $generatedTarget) { [System.IO.File]::ReadAllBytes($generatedTarget) } else { $null }
            $generatedIdentical = $null -ne $generatedBefore -and $generatedBefore.Length -eq $generatedBytes.Length
            if ($generatedIdentical) {
                for ($generatedIndex = 0; $generatedIndex -lt $generatedBefore.Length; $generatedIndex++) {
                    if ($generatedBefore[$generatedIndex] -ne $generatedBytes[$generatedIndex]) { $generatedIdentical = $false; break }
                }
            }
            if ($generatedIdentical) {
                $generatedSame++
                Write-Host ("[camel-remote]   generated {0} ({1} bytes) already identical" -f $generatedRel, $generatedBytes.Length)
                continue
            }
            $generatedDir = Split-Path -Parent $generatedTarget
            if ($generatedDir -and -not (Test-Path -LiteralPath $generatedDir)) { New-Item -ItemType Directory -Path $generatedDir -Force | Out-Null }
            [System.IO.File]::WriteAllBytes($generatedTarget, $generatedBytes)
            $generatedWritten++
            $generatedWrittenList += $generatedRel
            $generatedWhat = if ($generatedOne.kept) { 'kept from the host (the sync would have replaced it)' } else { 'written from the host build' }
            Write-Host ("[camel-remote]   generated {0} ({1} bytes) {2}" -f $generatedRel, $generatedBytes.Length, $generatedWhat)
        }
        foreach ($generatedMoved in $generatedChanged) {
            Write-Host ("[camel-remote] generated {0}: the file changed between the copy that was sent and the reading that vouched for it ({1} -> {2}); what came back was not what was checked" -f $generatedMoved.path, $generatedMoved.read, $generatedMoved.sent)
        }
        foreach ($generatedName in $generatedFailed) {
            Write-Host ("[camel-remote] generated {0}: its own check does not pass on the host's build" -f $generatedName)
        }
        if ($generatedFailed.Count -gt 0 -and $code -eq 0) { $code = 4 }
        if ($generatedChanged.Count -gt 0 -and $code -eq 0) { $code = 2 }
        if ($Generate -and $generatedFailed.Count -eq 0) {
            foreach ($generatedRel in $generatedWanted.Keys) {
                $generatedArrived = @($generatedFiles | Where-Object { ($_.path -replace '\\', '/') -eq $generatedRel })
                if ($generatedArrived.Count -eq 0) { $generatedProblems += "'$generatedRel' was asked for and did not come back from the host" }
            }
        }
        if ($generatedProblems.Count -gt 0) {
            foreach ($generatedProblem in $generatedProblems) { Write-Host ("[camel-remote] generated: {0}" -f $generatedProblem) }
            if ($code -eq 0) { $code = 2 }
        } else {
            Write-Host ("[camel-remote] generated: {0} file(s) read from the host, {1} written here, {2} already identical" -f $generatedFiles.Count, $generatedWritten, $generatedSame)
        }
    }

    # The AST snapshot record (`-UpdateAstHashes`): the host sent back the file it recorded, and this is
    # where it lands in this tree. All three conditions must hold -- the stage said it recorded, the
    # stream carried the payload to its end marker, and the run did not fail -- so a failed or truncated
    # stage leaves the file exactly as it was. The text is written as UTF-8 without a BOM and with LF
    # endings, because the record is compared byte for byte by `check.py` on a Linux host.
    #
    # A fourth condition now precedes the write: the record may not lose a row while the file that row
    # records is still here (`$astStillHere` below). This is the tree the record belongs to, so it is
    # the only place the question "does that file exist" has the answer that matters -- the host
    # records from its own checkout, which can be missing files this tree has (
    # `agents/test.md`). A row that goes has to be named by -AstDrop, and a bulk re-record may not
    # lose one at all; the refusal prints the rows it would have dropped, with their recorded hash,
    # and writes nothing.
# A fetched `summary.json` of a plan run carries the record of the tree the run read
# (`reading_record`); `scripts/read-record.mjs` makes the reading's record from it -- one text, the
# same one the runner writes where the plans ran -- into this repository's git directory, beside the
# copy of the summary it was made from, where the merge seat looks for it by the path a
# `Lane-Reading` line names. A summary the tool refuses (a narrowed run, a red the newest promotion
# does not list), a tree whose scripts lack the tool, or a failure of the tool only says so: the
# fetch itself is not made red by it.
function Write-CamelReadRecord {
    param([string]$Summary)
    if ((Split-Path -Leaf $Summary) -ne 'summary.json') { return }
    $tool = Join-Path $Path 'scripts/read-record.mjs'
    $node = Get-Command node -ErrorAction SilentlyContinue
    if (-not (Test-Path -LiteralPath $tool) -or $null -eq $node) { return }
    $said = & $node.Source $tool --summary $Summary --root $Path 2>&1 | Out-String
    Write-Host ("[camel-remote] reading record: {0}" -f $said.Trim())
}

# The file `-FetchFile` asked for. Written after the run, on the same rule as the AST record:
# the host sent it base64 between two markers, a payload that does not decode is reported and
# nothing is written, and a directory the path needs is created first.
if ($null -ne $fetchPayloadText -and $FetchFile -ne '') {
    $fetchPayload = ($fetchPayloadText -replace '\s', '')
    $fetchTarget = Join-Path $Path $fetchLocalRel
    if ($fetchPayload.Length -eq 0 -or $fetchPayload.Length % 4 -ne 0 -or
        $fetchPayload -notmatch '^[A-Za-z0-9+/]*={0,2}$') {
        Write-Host ("[camel-remote] -FetchFile: the file did not arrive intact ({0} chars); nothing was written" -f $fetchPayload.Length)
        $code = 2
    } else {
        $fetchDir = Split-Path -Parent $fetchTarget
        if ($fetchDir -and -not (Test-Path -LiteralPath $fetchDir)) {
            New-Item -ItemType Directory -Path $fetchDir -Force | Out-Null
        }
        $fetchText = [System.Text.Encoding]::UTF8.GetString(
            [System.Convert]::FromBase64String($fetchPayload)) -replace "`r`n", "`n"
        [System.IO.File]::WriteAllText($fetchTarget, $fetchText, (New-Object System.Text.UTF8Encoding($false)))
        Write-Host ("[camel-remote] -FetchFile: {0} bytes written to {1}" -f $fetchText.Length, $fetchTarget)
        Write-CamelReadRecord -Summary $fetchTarget
    }
}

# A fetch the host refused (the run did not write the file): the line it printed says why, and the
# tool's code for "nothing was fetched" applies unless the plan already failed on its own.
if ($fetchRefused -and $FetchFile -ne '' -and $code -eq 0) { $code = 2 }

# A run that was cancelled is not a reading, and the marker the cancel wrote says why, when, and
# which run -- the three things a person needs to decide whether to run it again. So the fetch side
# reads that marker before it reads any file: a summary that was cut short would otherwise come back
# looking exactly like one that finished, which is the one mistake a fetch must not make. The marker
# travels back verbatim rather than being parsed into fields, so what a caller reads is what the
# cancel wrote.
function Get-CamelCancelMarker([string]$RelDir) {
    $hostDir = '$HOME/camel-work/{0}/{1}' -f $name, $RelDir
    # Double quotes, not single: the path carries a literal `$HOME` for the host to expand, and single
    # quotes would turn it into a directory name that does not exist -- the marker would read as absent
    # and a cancelled run would be fetched as if it had finished.
    $cmd = 'cat "' + $hostDir + '/CANCELLED" 2>/dev/null'
    return Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost -Command $cmd
}
function Write-CamelCancelled([string]$Marker) {
    Write-Host '[camel-remote] this run was cancelled: it is not a reading'
    foreach ($one in ($Marker -split "`r?`n")) {
        if ($one -ne '') { Write-Host ("[camel-remote]   " + $one) }
    }
}
# The file `-FetchFile <suffix> -FromThisRun` asked for: this invocation's own run's copy of it,
# brought back by two small commands after the plan. The run is named by this tool (`$runName`,
# handed to the plan step's runner as CAMEL_TEST_RUN_NAME), so the directory read is exactly the one this run
# wrote and never another one that appeared in the same checkout later. Nothing is guessed when the
# answer is missing: a run directory that is not there, and a file that is not in it, each say so and
# name the run.

# The red cases of this run, by name, and their text. The plan's `summary.json` is already here (sent
# back right after the plan), and its rows are the list: every red case is printed as
# `<plan> :: <test> [<status>] -- <first failure line>` whatever the count, and the same lines are
# written to `reds.txt` beside the summary. The text of those cases (`stdout.txt`, `stderr.txt`,
# `output.txt`, `meta.json`, with their `<status>/<plan>/<test>/` directories) is copied out of the
# run's kept reading on the host into `failures/` beside the summary. A run with no red prints
# `reds: 0` and writes an empty `reds.txt`; a list that cannot be read or a copy that cannot be made
# is said in its own line and changes no exit code.
$redListLine = ''
if ($summarySentBack -and $null -ne $summaryTarget -and (Test-Path -LiteralPath $summaryTarget)) {
    $redRows = Get-CamelRedRows -SummaryPath $summaryTarget
    $redDir = Split-Path -Parent $summaryTarget
    if ($null -eq $redRows) {
        Write-Host ("[camel-remote] reds: the summary at {0} has no test_timings to list the red cases from" -f $summaryTarget)
        $redListLine = 'reds: not listed (summary has no test_timings)'
    } else {
        $redLines = Format-CamelRedLines -Rows $redRows
        $redFile = Join-Path $redDir 'reds.txt'
        [System.IO.File]::WriteAllText($redFile, ((($redLines) -join "`n") + $(if ($redLines.Count -gt 0) { "`n" } else { '' })),
            (New-Object System.Text.UTF8Encoding($false)))
        Write-Host ("[camel-remote] reds: {0} red case(s) in run {1} (list: {2})" -f $redLines.Count, $runName, $redFile)
        foreach ($redLine in $redLines) { Write-Host ("[camel-remote]   {0}" -f $redLine) }
        $redListLine = ('reds: {0} (list: {1})' -f $redLines.Count, $redFile)
        if ($redLines.Count -gt 0) {
            $redBodiesDir = ''
            # The directory a packed run's red text is unpacked into on the host (see
            # New-CamelRedBodiesCommand); removed after the copy, whether or not it succeeded, by
            # New-CamelFetchScratchRemoveCommand, which refuses to follow a symlinked scratch parent.
            try {
                $redBodiesDir = Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost `
                    -Command (New-CamelRedBodiesCommand -ReadingsRootOnHost ('$HOME/{0}/.readings' -f $cfg.hostWorkRoot) -Run $runName)
            } catch {
                $redBodiesDir = ''
            }
            if ($redBodiesDir -notlike '/*') {
                Write-Host ("[camel-remote] reds: the host has no text of the red cases under .readings/{0}/plan or in .readings/{0}.tar.gz, so none came back" -f $runName)
            } else {
                $redBodiesLocal = Join-Path $redDir 'failures'
                if (Test-Path -LiteralPath $redBodiesLocal) { Remove-Item -LiteralPath $redBodiesLocal -Recurse -Force }
                $redWait = Start-CamelWait -What "the text of the red cases back from the host (scp)" -Where "${sshHost}:$redBodiesDir -> $redBodiesLocal"
                try {
                    $redScp = & $scpExe -q $script:CamelAliveOptions -r "${sshHost}:$redBodiesDir" $redDir 2>&1
                } finally {
                    Stop-CamelWait $redWait
                }
                # Take the copy's exit before the cleanup below: a native command after it would
                # overwrite $LASTEXITCODE, and a failed copy would then read as a success.
                $redScpCode = $LASTEXITCODE
                # A packed run's red text was unpacked into the host's `.tmp/camel-reading-fetch/<run>/`
                # (New-CamelRedBodiesCommand); the copy is done, so the extraction goes. A reading
                # directory's own `failures/` is under `.readings` and is not touched by this. Done
                # whether or not the copy succeeded, so a failure leaves no unpacked plan behind. The
                # cleanup command follows no symlinked scratch parent; it removes nothing then.
                & $sshExe $script:CamelAliveOptions $sshHost (New-CamelFetchScratchRemoveCommand -WorkRootOnHost ('$HOME/{0}' -f $cfg.hostWorkRoot) -Run $runName) 2>&1 | Out-Null
                if ($redScpCode -ne 0 -or -not (Test-Path -LiteralPath $redBodiesLocal)) {
                    Write-Host ("[camel-remote] reds: the text of the red cases is at {0} on the host and could not be copied ({1})" -f $redBodiesDir, ($redScp | Out-String).Trim())
                } else {
                    $redFiles = @(Get-ChildItem -LiteralPath $redBodiesLocal -Recurse -File).Count
                    Write-Host ("[camel-remote] reds: the text of the red cases ({0} file(s): stdout.txt, stderr.txt, output.txt, meta.json under <status>/<plan>/<test>/) is in {1}" -f $redFiles, $redBodiesLocal)
                    $redListLine += (' text: ' + $redBodiesLocal)
                }
            }
        }
    }
}
if ($FromThisRun -and $FetchFile -ne '') {
    $remoteLogRoot ='$HOME/{0}/{1}/test/results/log' -f $cfg.hostWorkRoot, $name
    $readingsRoot = '$HOME/{0}/.readings' -f $cfg.hostWorkRoot
    # Where a packed run's file is unpacked on the host (see New-CamelReadingFileCommand); removed
    # after the copy by New-CamelFetchScratchRemoveCommand (it follows no symlinked scratch parent),
    # so a fetch leaves nothing behind and can never remove through a link.
    $runPath = ''
    try {
        $runPath = Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost `
            -Command (New-CamelRunDirCommand -LogRootOnHost $remoteLogRoot -Run $runName)
    } catch {
        $runPath = ''
    }
    # A cancelled run has a directory and no reading: the marker is checked first, so the answer is
    # "this run was cancelled" rather than "that file is not there".
    $cancelMarker = if ($runPath -ne '' -and $runPath -like '/*') { Get-CamelCancelMarker ('test/results/log/{0}' -f $runName) } else { '' }
    $fileOnHost = ''
    $fileFrom = ''
    $alreadyHere = $false
    if ($cancelMarker -eq '') {
        # The run's own kept directory first: `~/<workroot>/.readings/<run id>/`, named by this run's
        # id, holding `plan/` (what the plan wrote), `late/` (what the checkers and the gpu observation
        # wrote afterwards) and the stream. It is outside the checkout, so a later run's `git clean`
        # and a `-Clean` cannot take it. The checkout's own `test/results/log/<run id>` is read only
        # when the kept copy has nothing to offer -- a run from before this directory existed.
        if ($summarySentBack -and $fetchSuffix -eq 'summary.json') {
            # Already here: the host sent it back right after the plan, before the later stages. A
            # second copy fetched now would be the one the later stages could have touched, so the
            # answer is the copy taken first, and the line says so.
            $alreadyHere = $true
            $fileFrom = 'the copy sent back after the plan'
            Write-Host ("[camel-remote] -FetchFile -FromThisRun: run {0}'s summary.json is already on the workstation at {1} -- it was sent back after the plan, before the checkers and the gpu observation" -f
                $runName, $summaryTarget)
            $fileOnHost = ''
        } else {
            try {
                $fileOnHost = Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost `
                    -Command (New-CamelReadingFileCommand -ReadingsRootOnHost $readingsRoot -Run $runName -Suffix $fetchSuffix)
            } catch {
                $fileOnHost = ''
            }
            if ($fileOnHost -like '/*') {
                $fileFrom = if ($fileOnHost -like '*/.tmp/camel-reading-fetch/*') { 'the run''s pack (.readings/<run id>.tar.gz)' } else { 'the run''s kept reading' }
            } elseif ($runPath -like '/*') {
                $candidate = "$runPath/$fetchSuffix"
                $found = Invoke-CamelHostQuery -SshExe $sshExe -SshHost $sshHost `
                    -Command ('if [ -f "' + $candidate + '" ]; then echo "' + $candidate + '"; fi')
                if ($found -like '/*') {
                    $fileOnHost = $found
                    $fileFrom = 'the checkout copy (this run predates the kept reading)'
                }
            }
        }
    }
    if ($cancelMarker -ne '') {
        Write-CamelCancelled $cancelMarker
        $code = 2
    } elseif ($alreadyHere) {
        # Already delivered and reported above: nothing to copy, nothing missing.
    } elseif ($fileOnHost -notlike '/*') {
        # Two different things, said apart: "this run's reading was not sent back" is about a run that
        # existed and whose file is missing, and it names every place the file was looked for.
        Write-Host ("[camel-remote] -FetchFile -FromThisRun: 本趟读数没有回传 -- this run's reading was not sent back: run {0} has no {1} under {2}/{0} (looked in plan/, late/ and the run root, as a directory or a pack) or in {2}/{0}.tar.gz, and none under {3}/{0}; nothing was fetched" -f
            $runName, $fetchSuffix, $readingsRoot, $remoteLogRoot)
        # A passing case writes its text only under -KeepOutput, and -FromThisRun reads this call's own
        # run: a `pass/` file asked for without the switch was never written, whatever an earlier run kept.
        if ($fetchSuffix -like 'pass/*' -and -not $KeepOutput) {
            Write-Host '[camel-remote] -FetchFile -FromThisRun: a passing case keeps its text only when the run that measured it had -KeepOutput, and this call did not -- give -KeepOutput and -FetchFile in the one call that runs the plan'
        }
        $code = 2
    } else {
        $fetchTarget = Join-Path (Join-Path $Path "test/results/fetched/$runName") ($fetchSuffix -replace '/', '\')
        $fetchDir = Split-Path -Parent $fetchTarget
        if ($fetchDir -and -not (Test-Path -LiteralPath $fetchDir)) {
            New-Item -ItemType Directory -Path $fetchDir -Force | Out-Null
        }
        if (Test-Path -LiteralPath $fetchTarget) {
            Remove-Item -LiteralPath $fetchTarget -Force
        }
        $fetchWait = Start-CamelWait -What "the copy of this run's reading back from the host (scp)" -Where "${sshHost}:$fileOnHost -> $fetchTarget"
        try {
            $scpOutput = & $scpExe -q $script:CamelAliveOptions "${sshHost}:$fileOnHost" $fetchTarget 2>&1
        } finally {
            Stop-CamelWait $fetchWait
        }
        # Take the copy's exit before the cleanup below: a native command after it would overwrite
        # $LASTEXITCODE, and a failed copy would then read as a success.
        $fetchScpCode = $LASTEXITCODE
        # A packed run's file was unpacked into the host's `.tmp/camel-reading-fetch/<run>/` (see
        # New-CamelReadingFileCommand); the copy is done, so the extraction goes. Done whether or not
        # the copy succeeded. The cleanup command follows no symlinked scratch parent; it removes
        # nothing then.
        & $sshExe $script:CamelAliveOptions $sshHost (New-CamelFetchScratchRemoveCommand -WorkRootOnHost ('$HOME/{0}' -f $cfg.hostWorkRoot) -Run $runName) 2>&1 | Out-Null
        if ($fetchScpCode -ne 0 -or -not (Test-Path -LiteralPath $fetchTarget)) {
            Write-Host ("[camel-remote] -FetchFile -FromThisRun: 本趟读数没有回传 -- this run's reading was not sent back: {0} is at {1} but could not be copied ({2})" -f
                $fetchSuffix, $fileOnHost, ($scpOutput | Out-String).Trim())
            $code = 2
        } else {
            $bytes = (Get-Item -LiteralPath $fetchTarget).Length
            Write-Host ("[camel-remote] -FetchFile -FromThisRun: {0} bytes of run {1} written to {2} (from {3})" -f $bytes, $runName, $fetchTarget, $fileFrom)
            Write-CamelReadRecord -Summary $fetchTarget
            # Fetched runs are kept for reading, not for ever: the newest twenty run directories
            # stay, and anything else under the fetched directory (a file laid out without its run)
            # goes, so no path there can be mistaken for this run's.
            # A run's name starts with its date and time, so the newest sort last by name.
            #
            # The newest twenty is not the whole rule: a run a promotion job names -- the job whose
            # layer is still running (its phase is not terminal), and the newest job's record -- is
            # kept whatever its age. Deleting it turns "this job measured this tree" into "some run
            # measured something", which is the shape the promotion read as `(no run fetched a
            # summary.json)` on 12-06 01:36.
            $fetchedRoot = Join-Path $Path 'test/results/fetched'
            $fetchedEntries = @(Get-ChildItem -LiteralPath $fetchedRoot -Force -ErrorAction SilentlyContinue)
            $referencedRuns = @(Get-CamelReferencedRuns -StateDir $cfg.stateDir)
            $keptRuns = @(Get-CamelFetchedKeepList -Names @($fetchedEntries | Where-Object { $_.PSIsContainer } | ForEach-Object { $_.Name }) `
                    -Referenced $referencedRuns -ThisRun $runName -Newest 20)
            if ($referencedRuns.Count -gt 0) {
                Write-Host ("[camel-remote] -FetchFile -FromThisRun: runs a promotion job names are kept too: {0}" -f ($referencedRuns -join ', '))
            }
            $fetchedEntries | Where-Object { $keptRuns -notcontains $_.Name } |
                ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
        }
    }
}

    if ($null -ne $astPayloadText -and $astExit -eq 0) {
        $astPayload = ($astPayloadText -replace '\s', '')
        $astTarget = Join-Path $Path 'test/plans/feat/parse/golden/ast_hashes.txt'
        # A payload that is not base64 means the stream carried something else (a shell message on
        # stdout, a last line cut in half). Writing a half-decoded record would be worse than writing
        # none: it is reported, the file is left alone, and the run is red -- exit 2 is the transfer's
        # failure, which is what this is.
        if ($astPayload.Length -eq 0 -or $astPayload.Length % 4 -ne 0 -or
            $astPayload -notmatch '^[A-Za-z0-9+/]*={0,2}$') {
            Write-Host ("[camel-remote] AST snapshot: the record did not arrive intact ({0} chars, length mod 4 = {1}); the file was left alone: {2}" -f `
                $astPayload.Length, ($astPayload.Length % 4),
                $astPayload.Substring(0, [Math]::Min(80, $astPayload.Length)))
            $code = 2
        } else {
            $astText = [System.Text.Encoding]::UTF8.GetString(
                [System.Convert]::FromBase64String($astPayload)) -replace "`r`n", "`n"
            $astBefore = if (Test-Path -LiteralPath $astTarget) { @(Get-Content -LiteralPath $astTarget) } else { @() }
            $astNewLines = @($astText -split "`n" | Where-Object { $_ -ne '' })
            # What this write would take out of the record, and whether it is allowed to (`Get-AstDropVerdict`
            # above carries the rule). `$astBefore.Count` is the record's line count before the write, which
            # is the number a reader compares: a re-record that makes the file shorter is the reading the
            # guard exists to stop from being silent.
            $astVerdict = Get-AstDropVerdict -Before $astBefore -After $astNewLines -Drop $AstDrop -Root $Path -Bulk ($AstOnly.Count -eq 0)
            if ($astVerdict.Refused) {
                $astWhy = if ($astVerdict.StillHere.Count -gt 0) {
                    "and {0} of them name a .cml file this tree still has" -f $astVerdict.StillHere.Count
                } else {
                    'and this is a bulk re-record (no -AstOnly), which may not lose a row'
                }
                Write-Host ("[camel-remote] AST snapshot: refusing the write-back: the record would go from {0} line(s) to {1}, {2}" -f `
                    $astVerdict.OldCount, $astVerdict.NewCount, $astWhy)
                foreach ($astPath in @($astVerdict.StillHere + $astVerdict.Deleted)) {
                    Write-Host ("[camel-remote]   - {0}" -f $astVerdict.Rows[$astPath])
                }
                Write-Host "[camel-remote] re-record on a tree that holds them (git merge origin/develop first), or name the rows that really should go: -AstDrop '<path>'"
                Write-Host ("[camel-remote] nothing was written; {0} is unchanged ({1} line(s))" -f $astTarget, $astVerdict.OldCount)
                $code = 2
            } else {
                [System.IO.File]::WriteAllText($astTarget, $astText, (New-Object System.Text.UTF8Encoding($false)))
                $astAfter = @(Get-Content -LiteralPath $astTarget)
                # What the workstation tree now holds, so a caller can compare it with what it had: the
                # hash of the file written, and how many lines it gained or lost. The line numbers are
                # the record's, not this run's, because that is how a reader opens the file.
                $astHash = (Get-FileHash -LiteralPath $astTarget -Algorithm SHA256).Hash.ToLowerInvariant()
                $astDelta = $astAfter.Count - $astBefore.Count
                Write-Host ("[camel-remote] AST snapshot: wrote {0} ({1} line(s), {2:+0;-0;0} vs before), sha256 {3}" -f `
                    $astTarget, $astAfter.Count, $astDelta, $astHash)
                $astBeforeSet = [System.Collections.Generic.HashSet[string]]::new()
                foreach ($astLine in $astBefore) { [void]$astBeforeSet.Add($astLine) }
                $astAfterSet = [System.Collections.Generic.HashSet[string]]::new()
                foreach ($astLine in $astAfter) { [void]$astAfterSet.Add($astLine) }
                $astAdded = @($astAfter | Where-Object { -not $astBeforeSet.Contains($_) })
                $astRemoved = @($astBefore | Where-Object { -not $astAfterSet.Contains($_) })
                Write-Host ("[camel-remote] AST snapshot: {0} lines recorded, {1} added and {2} removed ({3})" -f `
                    $astAfter.Count, $astAdded.Count, $astRemoved.Count, $astTarget)
                foreach ($astLine in $astAdded) { Write-Host ("[camel-remote]   + {0}" -f $astLine) }
                foreach ($astLine in $astRemoved) { Write-Host ("[camel-remote]   - {0}" -f $astLine) }
                if ($astVerdict.Deleted.Count -gt 0) {
                    Write-Host ("[camel-remote] AST snapshot: dropped {0} row(s) whose .cml file no longer exists (删掉 {0} 条，对应文件已不存在): {1}" -f `
                        $astVerdict.Deleted.Count, ($astVerdict.Deleted -join ', '))
                }
                if ($astVerdict.Named.Count -gt 0) {
                    Write-Host ("[camel-remote] AST snapshot: {0} row(s) dropped as named by -AstDrop: {1}" -f `
                        $astVerdict.Named.Count, ($astVerdict.Named -join ', '))
                }
                if ($astVerdict.Unused.Count -gt 0) {
                    Write-Host ("[camel-remote] AST snapshot: -AstDrop named {0} path(s) that no row was dropped for: {1}" -f `
                        $astVerdict.Unused.Count, ($astVerdict.Unused -join ', '))
                }
            }
        }
    }

    # One line per checker: the output above is the command's own, and this list says which name
    # each exit code belongs to, next to the run's exit code.
    #
    # The gpu observation's footer travels on the same regex as a checker's, so its reading arrives
    # in `$checkResults` too. It is taken out here rather than left in: `N run` below is the static
    # layer's count (20 under -Check all), and the observation is a plan run that is not one of those
    # checks -- a twenty-first name in that count would change a number every lane compares. It is
    # listed on its own line instead, with the same "report only" tag and a word about the count, so
    # that a green check summary is not read over a gpu layer somebody forgot to look at.
    $gpuObserved = @($checkResults | Where-Object { $_.name -eq $gpuObservationName })
    $checkResults = @($checkResults | Where-Object { $_.name -ne $gpuObservationName })
    # The window's verdict, read once from the JSON line the host printed before sweeping. `comparable`
    # is `loadClassOf`'s own answer, so a gpu reading and a timing are judged by one rule. `device busy`
    # is named ahead of that function's `reason` because for a gpu reading it is the specific fact a
    # reader needs -- the shared function's sentence (which may name the load) travels beside it.
    $gpuVerdict = $null
    if ($gpuComparabilityText -ne '') {
        try { $gpuVerdict = $gpuComparabilityText | ConvertFrom-Json } catch { $gpuVerdict = $null }
    }
    $gpuDeviceBusy = $null -ne $gpuVerdict -and @($gpuVerdict.device.busy).Count -gt 0
    $gpuComparable = -not ($null -ne $gpuVerdict -and -not [bool]$gpuVerdict.comparable)
    $gpuComparabilityReason = if ($gpuDeviceBusy) { 'device busy' } elseif (-not $gpuComparable) { [string]$gpuVerdict.reason } else { '' }
    # What a person reads: the shared function's sentence, and the busy card's own figures when there
    # is one, because "busy" alone does not say whether to wait for a co-tenant or look elsewhere.
    $gpuComparabilityNote = if ($null -eq $gpuVerdict) { '' } else { [string]$gpuVerdict.sentence }
    # The reading's own rows: one per checker, plus the gpu observation, built here and written into
    # the run's `summary.json` below. Every line this script prints about checkers is a view of this
    # list; none of them counts anything a second time.
    $checkEntries = @()
    foreach ($result in $checkResults) {
        $spec = $checkers[$result.name]
        # The row says what it is: a report-only row does not decide, and carries the sentence its
        # table row gives for that exemption. Every row carries the tail its block read back, so a
        # passing reading has its output in the summary too.
        $checkEntries += Get-CamelCheckEntry -Name $result.name -Exit ([int]$result.exit) `
            -Excerpt @($result.excerpt) -Lines ([int]$result.lines) -Truncated ([bool]$result.truncated) `
            -Findings $result.findings -FindingsWhy ([string]$result.findings_why) -Spec $spec
    }
    foreach ($result in $gpuObserved) {
        # Two shapes: not applicable (no device to observe) or a reading this run judges. The window's
        # comparability is printed beside it, not on it: whether the cards were somebody else's while
        # the sweep ran says what a *timing* taken in that window is worth, and says nothing about
        # whether a functional assertion failed.
        $gpuOutcomeForRow = Get-CamelGpuOutcome -Reading $gpuReading
        # Only a read sweep is a judged reading. A sweep that got no slot, printed no summary, or never
        # ran is not a reading at all: its row says "not run" with the state, and has no counts.
        $gpuKind = switch ($gpuOutcomeForRow.Kind) {
            'not-applicable' { 'not-applicable' }
            'judged' { 'judged' }
            default { 'not-run' }
        }
        $gpuRowReason = if ($gpuKind -eq 'not-applicable') {
            $why = if ($gpuNotApplicable) { $gpuNotApplicable } else { 'the host has no CUDA device' }
            "not applicable on this host (no CUDA device): $why"
        } elseif ($gpuKind -eq 'not-run') {
            $gpuRowState = if ($gpuReading -and $gpuReading.state) { $gpuReading.state } else { 'absent' }
            "not run (state=$gpuRowState)"
        } else {
            ''
        }
        # The row's own lines are the reading's, so the captured console text of this block is not
        # passed: a checker's capture is another checker's numbers, and a row that carried them would
        # say "lines=2, truncated=true" about a text it never had.
        $checkEntries += Get-CamelGpuCheckEntry -Name $gpuObservationName -Exit ([int]$result.exit) `
            -Kind $gpuKind -Reds @($gpuReading.red) -Reason $gpuRowReason -Refused $gpuRefused `
            -Incomparable @($gpuIncomparable) -Skipped @($gpuSkipped) -Window $gpuComparabilityNote -Reading $gpuReading
    }
    if ($checkEntries.Count -gt 0) {
        # A run that read no plan sent no summary back, and its readings would then live on the console
        # only. The file is written where a fetched one would be, and the rows are written into it by
        # the call below, the one a plan run uses: the console keeps the lines it printed.
        if (-not $summarySentBack) {
            $checkSeconds = if ($null -ne $checksStartedAt) { [math]::Round(((Get-Date) - $checksStartedAt).TotalSeconds) } else { 0 }
            $summaryTarget = New-CamelCheckOnlySummary -Path $Path -RunName $runName -ApprovedBy $ApprovedBy -Seconds $checkSeconds
            if ($summaryTarget -and -not $planStageAsked) {
                Write-Host "[camel-remote] readings: this run read no plan, so its summary.json is written at $summaryTarget -- the check readings are in it, and nothing a plan would have measured"
            } elseif ($summaryTarget) {
                Write-Host "[camel-remote] readings: the plan this run asked for sent no summary back, so the summary.json written at $summaryTarget holds the check readings only -- it is not a plan reading"
            }
        }
        # The one place a check result becomes a reading. It writes the entries and their reds into
        # `summary.json`, and says what it wrote; a run whose summary never came back keeps them on the
        # console, and the sentence says that instead of pretending a file was written.
        $checkReadingNote = Add-CamelCheckEntries -SummaryPath $summaryTarget -Entries $checkEntries
        Write-Host "[camel-remote] readings: $checkReadingNote"
    }
    # A plan was asked for and the host never named a summary file: the runner stopped before it wrote
    # one (a refusal, a selection it could not make, a crash of the runner itself). Its own words are in
    # the plan stage's lines above. Such a run measured nothing, so it does not end with the exit of a
    # build that went through.
    if ($planStageAsked -and -not $summarySentBack -and $null -eq $summaryHostFile -and -not $cancelRequested) {
        Write-Host ("[camel-remote] plan: the plan stage was asked for ({0}) and the host sent no summary back, so this run has no plan reading; the runner's own lines in the plan stage above say why it stopped" -f `
            $(if ($Plan.Count -gt 0) { $Plan -join ', ' } elseif ($Changed) { '-Changed' } else { 'the plan stage' }))
        if ($code -eq 0) { $code = 2 }
    }
    if ($checkResults.Count -gt 0) {
        $checksSeconds = if ($null -ne $checksStartedAt) { [math]::Round(($finishedAt - $checksStartedAt).TotalSeconds) } else { 0 }
        # `N run` and `M failed` are the reading's own rows: run is every entry whose plan is `check`,
        # and failed is the reds that decide. A report-only red is counted in the second clause, so a
        # number nobody can see cannot be watched coming down.
        $checkRows = @($checkEntries | Where-Object { $_.plan -eq 'check' })
        $checkFailed = @($checkRows | Where-Object { $_.severity -eq 'red' -and $_.decides })
        $checkReportRed = @($checkRows | Where-Object { $_.severity -eq 'red' -and -not $_.decides })
        $failedClause = if ($checkReportRed.Count -gt 0) { ", {0} report-only red (not deciding)" -f $checkReportRed.Count } else { '' }
        Write-Host ("[camel-remote] checks: {0} run, {1} failed{2} ({3} s)" -f `
            $checkRows.Count, $checkFailed.Count, $failedClause, $checksSeconds)
        foreach ($result in $checkResults) {
            $spec = $checkers[$result.name]
            $only = if ($spec.reportOnly) { " (report only: $($spec.reason); does not decide the run)" } else { '' }
            Write-Host ("[camel-remote]   {0} exit {1}{2}" -f $result.name, $result.exit, $only)
            # A red is what a reader must not have to open the summary to see, so its own words are
            # printed under it: the first line that named a problem and the tail. That holds for a
            # report-only red too -- not deciding the run is not the same as having nothing to say.
            if ($result.exit -ne 0) {
                foreach ($excerptLine in @($result.excerpt)) { Write-Host "[camel-remote]     $excerptLine" }
            }
        }
        # The verdict the rows give the run, printed where the rows are: `checks:` says how many, and
        # this line names the deciding reds and the code they make the run exit with. A run that was
        # already red for its own reason keeps its code -- the number a plan or a build gave is the
        # more specific fact -- and the line says so.
        $checkVerdict = Get-CamelCheckExitCode -Code $code -Entries $checkRows
        if (@($checkVerdict.Red).Count -gt 0) {
            $code = $checkVerdict.Code
            Write-Host ("[camel-remote] checks: {0} (exit {1})" -f $checkVerdict.Why, $code)
        }

        # `N run` above is the static layer, not the whole table, and that count has been read as
        # "every check ran" while a named-stage check had not run at all. So the count is followed by
        # what it leaves out. The names come from `$planStageNames`, the table, so a new entry marked
        # `planStage` shows up here without this line being touched; a run with none to name prints
        # nothing, because then there is nothing the count is not counting.
        if ($checkHasAll -and $planStageSkipped.Count -gt 0) {
            Write-Host ("[camel-remote] checks: {0} named-stage check(s) not run by -Check all: {1} (use -Check <name>)" -f `
                $planStageSkipped.Count, ($planStageSkipped -join ', '))
        }
        # The other reason `all` leaves an entry out: the check is a deliberate reading and costs
        # minutes, so it is asked for by name. Named here, or a run that says "N run" would be read
        # as "everything ran" while the slowest reading in the table never started.
        if ($checkHasAll -and $namedOnlySkipped.Count -gt 0) {
            Write-Host ("[camel-remote] checks: {0} named-only check(s) not run by -Check all: {1} (use -Check <name>; each is a reading somebody asks for, not a stage of the static layer)" -f `
                $namedOnlySkipped.Count, ($namedOnlySkipped -join ', '))
        }
        # The other direction, for a run that named one: it did run, and it is still not part of
        # `all`. Without this line the same "all green" sentence is read over a check `all` never runs.
        foreach ($result in @($checkResults | Where-Object { $checkers[$_.name].planStage })) {
            Write-Host ("[camel-remote] checks: {0} is a named-stage check, not part of -Check all; it ran because it was named" -f $result.name)
        }
        foreach ($result in @($checkResults | Where-Object { $checkers[$_.name].namedOnly })) {
            Write-Host ("[camel-remote] checks: {0} is a named-only check, not part of -Check all; it ran because it was named" -f $result.name)
        }
    }
    # The gpu reading, named as what it is: one line, and the two things a reader could otherwise get
    # wrong -- that it was one of the checks above (it was not) and that a red there decides this run
    # (it does not). Printed after the check list so it is read after the count it is not part of.
    # A host with no CUDA device gets its own sentence: "exit 0" would read as a green gpu layer, and
    # what happened is that the layer was not asked of this machine at all.
    foreach ($result in $gpuObserved) {
        if ($null -ne $gpuReading -and $gpuReading.state -eq 'not-applicable') {
            $notApplicableWhy = if ($gpuNotApplicable) { $gpuNotApplicable } else { 'the host has no CUDA device' }
            Write-Host ("[camel-remote]   {0} not applicable on this host (no CUDA device): {1}" -f `
                $result.name, $notApplicableWhy)
        } else {
            Write-Host ("[camel-remote]   {0} exit {1} (its reading is the run's gpu entry, not one of the checkers counted above, and the run's exit code does not come from it)" -f `
                $result.name, $result.exit)
        }
    }
    # The window the sweep ran in, said beside the reading and not on it: `comparable: false` here is a
    # statement about a *timing* taken in this window (a card another process held is as unreadable as
    # a host above its core count), and a functional assertion that failed in it failed just the same.
    if ($null -ne $gpuVerdict -and $gpuReading -and $gpuReading.state -eq 'read') {
        $windowWhy = if ($gpuComparabilityNote) { $gpuComparabilityNote } else { "not comparable ($($gpuComparabilityReason))" }
        Write-Host ("[camel-remote] gpu-plans: the window this sweep ran in: {0} (timing readings in it are not comparable; functional results are judged as usual)" -f $windowWhy)
    }
    # The cases the machine refused: neither red nor green. Named here, with the driver's own words,
    # because a count of failures that nobody can act on is the thing this observation exists not to be.
    foreach ($refusal in $gpuRefused) {
        Write-Host ("[camel-remote] gpu-plans: {0} did not run, the machine refused its resources: {1} (not red, not green)" -f `
            $refusal.name, $(if ($refusal.why) { $refusal.why } else { 'the refusal printed no code' }))
    }
    # The cases whose red was their own timing margin, in a window the comparability line calls not
    # comparable: the figure says how this host scheduled the case, so it is neither red nor a pass,
    # and it is named -- a count of failures nobody can act on is what this observation exists not
    # to be, and so is a red spent on a co-tenant.
    foreach ($notComparable in $gpuIncomparable) {
        Write-Host ("[camel-remote] gpu-plans: {0} did not measure, the window it ran in cannot read a timing (see the comparability line): not red, not a pass" -f `
            $notComparable)
    }

    # --- the gpu ratchet -----------------------------------------------------
    # The reading alone would be background noise: a list that is allowed to grow is a list nobody
    # reads. So the red set is compared with the one written down in `$gpuBaselineRel`, and the
    # comparison decides the only thing this observation is allowed to decide -- a case that is red
    # now and was not recorded then. The four outcomes, all of them stated in the header section "the
    # gpu layer is observed, and never gates a known red":
    #   * every red is recorded -> the run is told so and nothing changes (a known bit-exactness red
    #     never blocks a merge);
    #   * a red is not recorded, or the reading named only part of its reds (`red_more>0`, so the
    #     names it did not print cannot be compared) -> the news is named and written into the run's
    #     reading, where the promotion compares it against the previous reading;
    #   * a recorded name is no longer red -> accepted, and the run says the file can be trimmed, so
    #     a fix never waits for the bookkeeping;
    #   * no reading at all (`state=noslot`, `state=nosummary`, or no observation) -> nothing is
    #     compared and nothing is invented, and the reason is printed when there is one.
    # None of them is an exit code: the run's exit code says the reading came back, and a red gpu case
    # is a line of the reading, not a second meaning for that number.
    if ($null -ne $gpuReading) {
        $gpuBaselineFound = Test-Path -LiteralPath $gpuBaselinePath
        # An entry is `name` or `name :: reason`. The reason is compared, not printed and forgotten:
        # a name recorded for one failure and red for another is news (see the comparison below).
        $gpuBaseline = @()
        $gpuReason   = @{}
        if ($gpuBaselineFound) {
            foreach ($baselineLine in @(Get-Content -LiteralPath $gpuBaselinePath |
                    ForEach-Object { "$_".Trim() } |
                    Where-Object { $_ -and -not $_.StartsWith('#') })) {
                if ($baselineLine -match '^(\S+)(?:\s*::\s*(.*?))?\s*$') {
                    $entryName   = $Matches[1]
                    $entryReason = if ($Matches.ContainsKey(2)) { "$($Matches[2])".Trim() } else { '' }
                    $gpuBaseline += $entryName
                    $gpuReason[$entryName] = $entryReason
                }
            }
        }
        # The answers come from the one function that says what a gpu reading changes; the branches below
        # only print what it found and never decide a second time.
        $gpuOutcome = Get-CamelGpuOutcome -Reading $gpuReading `
            -Baseline $gpuBaseline -Reasons $gpuReason -Evidence $gpuEvidence -Skipped $gpuSkipped
        if ($gpuOutcome.Kind -eq 'not-applicable') {
            # The host has no CUDA device. Nothing was swept, so there is nothing to compare, and the
            # run says which of the two it is: not "the layer was not read" (that would be a busy host
            # or a broken runner, both of which can hide a reading) but "there is no layer to read
            # here". The probe's sentence is the reason a reader needs, and no exit code comes of it.
            $notApplicableWhy = if ($gpuNotApplicable) { $gpuNotApplicable } else { 'the host has no CUDA device' }
            Write-Host "[camel-remote] gpu-plans: not applicable on this host (no CUDA device): $notApplicableWhy"
            Write-Host "[camel-remote] gpu-plans: nothing was compared with $gpuBaselineRel, and this run's exit code does not come from the gpu layer"
        } elseif ($gpuReading.state -ne 'read') {
            $why = if ($gpuReading.state -eq 'noslot') {
                'the runner took no reading, so the gpu layer was not read'
            } else {
                'the sweep printed no summary, so the gpu layer was not read'
            }
            Write-Host "[camel-remote] gpu-plans: $why; nothing was compared with $gpuBaselineRel"
            if ($gpuReading.state -ne 'noslot') {
                # A sweep that cannot read its own runner is a fault in this observation. It is said
                # out loud and it decides nothing: no exit code comes from the observation at all --
                # not for a gpu case that turned red, and not for a tool that broke -- and a merge must
                # not wait on it. The line above is how the break is seen.
                Write-Host "[camel-remote] gpu-plans: that is a fault in this observation and not a gpu red; the layer is unguarded this run"
            }
        } else {
            $gpuReds = @($gpuReading.red)
            # A reading that named only part of its reds cannot be compared by name, and the names it
            # did not print are exactly the ones nobody would look at: they count as news, and -- this
            # is what was wrong before -- a recorded name it did not print is NOT evidence that the
            # name stopped being red. `red_more` is 0 when the reading named every red.
            $gpuIncomplete = $gpuReading.redMore -gt 0
            $gpuNew     = @($gpuReds | Where-Object { $gpuBaseline -notcontains $_ })
            $gpuStill   = @($gpuBaseline | Where-Object { $gpuReds -contains $_ })
            # Recorded for one reason, red for another: the entry says what the gate should accept,
            # and the gate now measures that claim instead of trusting the name. An entry with no
            # reason recorded cannot be checked, and says so rather than pretending.
            $gpuChanged = @($gpuStill | Where-Object {
                    $gpuReason[$_] -and $gpuEvidence.ContainsKey($_) -and
                    $gpuEvidence[$_] -ne '-' -and $gpuEvidence[$_] -ne $gpuReason[$_] })
            # A case whose failure printed no code and no assertion says nothing about why it is
            # red. That is not the same as "red for another reason": it is a reading that does not
            # reach the reason, and it is said to be that rather than turned into a verdict.
            $gpuUnchecked = @($gpuStill | Where-Object {
                    $gpuReason[$_] -and (-not $gpuEvidence.ContainsKey($_) -or $gpuEvidence[$_] -eq '-') })
            # Only a reading that named every red may say a recorded name is gone, and only of a name
            # that ran: a skipped case is not red and did not pass either, so it stays recorded and is
            # said to have been skipped.
            $gpuGone = if ($gpuIncomplete) {
                @()
            } else {
                @($gpuBaseline | Where-Object { $gpuReds -notcontains $_ -and $gpuSkipped -notcontains $_ })
            }
            $gpuSkippedRecorded = @($gpuBaseline | Where-Object { $gpuSkipped -contains $_ })
            $gpuKnown = $gpuReds.Count - $gpuNew.Count
            Write-Host ("[camel-remote] gpu-plans: {0} red, {1} recorded, {2} new, {3} recorded for another reason, {4} recorded name(s) no longer red" -f `
                $gpuReds.Count, $gpuKnown, $gpuNew.Count, $gpuChanged.Count, $gpuGone.Count)
            if (-not $gpuBaselineFound) {
                Write-Host "[camel-remote] gpu-plans: there is no $gpuBaselineRel in this worktree, so every red above reads as new"
            }
            if ($gpuIncomplete) {
                Write-Host "[camel-remote] gpu-plans: the reading named only part of its reds ($($gpuReading.redMore) not named), so a recorded name it did not print is not shown to have stopped: nothing was called no longer red"
            }
            if ($gpuChanged.Count -gt 0) {
                foreach ($changedName in $gpuChanged) {
                    Write-Host "[camel-remote] gpu-plans: RED FOR ANOTHER REASON: $changedName was recorded for '$($gpuReason[$changedName])', red now for '$($gpuEvidence[$changedName])' -- the entry no longer says what is wrong, so this is news and not a known red"
                }
            }
            # An entry with no reason cannot be checked against anything, and says so rather than
            # passing for a verified one.
            $gpuNoReason = @($gpuStill | Where-Object { -not $gpuReason[$_] })
            if ($gpuNoReason.Count -gt 0) {
                Write-Host "[camel-remote] gpu-plans: recorded with no reason, so nothing checks what they are red for: $($gpuNoReason -join ', ') -- write 'name :: reason' in $gpuBaselineRel"
            }
            if ($gpuUnchecked.Count -gt 0) {
                Write-Host "[camel-remote] gpu-plans: the failure printed neither a diagnostic code nor an assertion, so the recorded reason could not be checked: $($gpuUnchecked -join ', ')"
            }
            if ($gpuNew.Count -gt 0 -or $gpuIncomplete) {
                $listing = if ($gpuNew.Count -gt 0) { $gpuNew -join ', ' } else { 'none named' }
                if ($gpuIncomplete) {
                    $listing += " (and $($gpuReading.redMore) more case(s) the line did not name)"
                }
                Write-Host "[camel-remote] gpu-plans: NOT RECORDED, so this layer is red here: $listing"
                Write-Host "[camel-remote] gpu-plans: fix the case, or record it in $gpuBaselineRel when it is red for the host's reason and not the code's (docs/test-plans.md, 'CUDA visibility')"
                Write-Host "[camel-remote] gpu-plans: the red is the run's gpu reading and the promotion compares it with the previous one; this run's exit code does not come from it"
            }
            if ($gpuGone.Count -gt 0) {
                Write-Host "[camel-remote] gpu-plans: no longer red, and accepted as it is: $($gpuGone -join ', ') -- $gpuBaselineRel can be trimmed"
            }
            if ($gpuSkippedRecorded.Count -gt 0) {
                Write-Host "[camel-remote] gpu-plans: recorded but skipped in this run, so not shown to pass and kept: $($gpuSkippedRecorded -join ', ')"
            }
        }
    }

    if ($null -ne $planStartedAt) {
        $seconds = [math]::Round(($finishedAt - $planStartedAt).TotalSeconds)
        Complete-Run $testStatePath $testStateMutex ([pscustomobject]@{
            worktree   = $name
            queuedAt   = $planStartedAt.ToString('o')
            startedAt  = $planStartedAt.ToString('o')
            finishedAt = $finishedAt.ToString('o')
            exit       = $code
            seconds    = $seconds
            plan       = @($Plan)
            tier       = $Tier
            remote     = $remoteName
        })
    } elseif (-not $NoBuild -or $checkNames.Count -gt 0) {
        # Build-only run, a checks run with no plan, or the build/link died before a plan started.
        # Record the build's own exit when there is one and no checker followed it; the ssh exit
        # code covers a dead connection. The timestamps are the build's, so
        # history shows slot wait + compile, never transfer + queue folded into compile time; a
        # checks run is credited with its own stage, because it is work this entry must not hide.
        $recordedExit = if ($null -ne $astExit -and $astExit -ne 0) { $astExit }
            elseif ($treeFailed) { $code }
            elseif ($null -ne $buildExit -and $checkNames.Count -eq 0) { $buildExit } else { $code }
        $buildStartForPanel = if ($null -ne $buildStartedAt) { $buildStartedAt } elseif ($null -ne $syncedAt) { $syncedAt } else { $startedAt }
        $queueForPanel = if ($null -ne $queueStartedAt) { $queueStartedAt } else { $startedAt }
        $buildEndForPanel = if ($null -ne $buildFinishedAt -and $checkNames.Count -eq 0) { $buildFinishedAt } else { $finishedAt }
        $seconds = [math]::Round(($buildEndForPanel - $buildStartForPanel).TotalSeconds)
        Complete-Run $buildStatePath $buildStateMutex ([pscustomobject]@{
            worktree   = $name
            queuedAt   = $queueForPanel.ToString('o')
            startedAt  = $buildStartForPanel.ToString('o')
            finishedAt = $buildEndForPanel.ToString('o')
            exit       = $recordedExit
            seconds    = $seconds
            remote     = $remoteName
        })
    } else {
        # -NoBuild with no plan and no -Check: nothing ran, so nothing enters `recent`.
        Complete-Run $buildStatePath $buildStateMutex $null
    }

    # The run script removed its own scratch directory.
    # Per-phase seconds, because "the run took 300 s" cannot tell a slow build from a slow plan.
    $transferEnd = if ($syncedAt) { $syncedAt } else { $finishedAt }
    $buildEnd = if ($planStartedAt) { $planStartedAt } elseif ($syncedAt) { $finishedAt } else { $transferEnd }
    $planEnd = if ($planStartedAt) { $finishedAt } else { $planStartedAt }
    $transferSpan = ($transferEnd - $startedAt).TotalSeconds
    $waitPart = [Math]::Min($checkoutWaitSeconds, $transferSpan)
    $phases = "transfer {0:N1} s, wait {1:N1} s, build {2:N1} s" -f ($transferSpan - $waitPart), $waitPart, ($buildEnd - $transferEnd).TotalSeconds
    if ($null -ne $planStartedAt) { $phases += ", plan {0:N1} s" -f ($finishedAt - $planStartedAt).TotalSeconds }
    $loadEnd = if ($null -ne $loadEnd) { $loadEnd } else { Get-HostLoad }
    if ($null -ne $loadEnd) {
        Write-Host ("[load] {0} {1} {2} (1m/5m/15m) after run" -f $loadEnd[0], $loadEnd[1], $loadEnd[2])
    }
    $loadLow = if ($null -ne $loadStart -and $null -ne $loadEnd) { [math]::Min($loadStart[0], $loadEnd[0]) }
        elseif ($null -ne $loadStart) { $loadStart[0] } elseif ($null -ne $loadEnd) { $loadEnd[0] } else { $null }
    if ($null -ne $loadLow) { $phases += ", load (min 1m) {0}" -f $loadLow }
    if ($null -ne $loadLow -and $loadLow -gt 8) {
        Write-Host ("[load] WARNING: 1m load {0} > 8 -- readings taken now are not comparable to quiet-host readings" -f $loadLow)
    }
    # How this run was scheduled, on one line and next to the readings it qualifies: a duration
    # without its company and its load is a number taken in unknown conditions, and the difference
    # between "two runs red side by side" and "two runs red one after the other" is exactly this
    # line. `buildJobs` says what width the pool gave the build and `jobs` what it gave the plan,
    # which are the numbers they actually ran at.
    $jobsText = if ($null -eq $run.jobs) { 'no plan' } else { "$($run.jobs)" }
    $buildJobsText = if ($null -eq $run.buildJobs) { 'not built' } else { "$($run.buildJobs)" }
    $overlapText = if ($null -eq $run.overlapping -or $null -eq $run.overlapping.atStart) {
        'not reported'
    } else {
        "start [$($run.overlapping.atStart)] end [$($run.overlapping.atEnd)]"
    }
    Write-Host ("[camel-remote] run {0}: state={1} buildJobs={2} planJobs={3} load {4} -> {5} (1m) other runs in the same period {6}" -f `
        $run.runId, $run.state, $buildJobsText, $jobsText,
        $(if ($run.loadAtStart) { $run.loadAtStart } else { 'unknown' }),
        $(if ($run.loadAtEnd) { $run.loadAtEnd } else { 'unknown' }), $overlapText)
    if ($notBuilt) {
        Write-Host "[camel-remote] $($notBuilt.Sentence) (exit $code)"
    }
    if ($run.state -eq 'noslot') {
        # The lock is a fact and not a judgement: it says a run holds this checkout, not whether
        # anyone still wants that run. What tells the two apart is here, where the person who is
        # about to wait (or to cancel) can see it: who holds it, whether the wrapper that would
        # give the slot back is still running, and the one command that ends it without guessing
        # at process names. Nothing is cancelled by this tool on its own.
        $checkoutName = Split-Path -Leaf $Path
        $holderNote = if ($run.lockHolder) { $run.lockHolder } else { 'the lock file names no holder' }
        # Whether the run that holds the lock still has a wrapper on this machine: the holder lives on
        # the host and outlives a killed wrapper, so "a process holds the lock" alone does not say
        # whether anyone is still waiting for that run's reading. A wrapper is a process of this
        # machine whose command line names this checkout and is not this one.
        $wrapperLive = $false
        if ($run.lockHolder) {
            try {
                $wrapperLive = @(Get-CimInstance Win32_Process -ErrorAction Stop | Where-Object {
                        $_.ProcessId -ne $PID -and $_.CommandLine -and $_.CommandLine -like "*-Path*$checkoutName*"
                    }).Count -gt 0
            } catch { $wrapperLive = $false }
        }
        $wrapperNote = if ($run.lockHolder) {
            if ($wrapperLive) { 'the run that holds it is still running on this machine' }
            else { 'nothing on this machine is attached to it any more: the holder is a leftover, and the run it belonged to is over' }
        } else { 'no holder could be read, so nothing is known about it' }
        $cancelNote = "internal/tools/camel-remote.ps1 -Cancel -Path . -CancelCheckout '$checkoutName'"
        if ($run.noslotWaitedFor -eq 'checkout' -and -not $QueueOnTreeLock) {
            Write-Host ("[camel-remote] state=noslot: this checkout is held by another run, so this run did not start -- nothing above is a reading. It stopped at once instead of waiting; pass -QueueOnTreeLock to wait for the checkout instead. Held by: {0}" -f `
                $holderNote)
            if ($run.lockHolders) { Write-Host "[camel-remote] processes on that lock: $($run.lockHolders)" }
        }
        else {
            Write-Host ("[camel-remote] state=noslot: the host did not start this run -- it waited {0} s for the host's {1} and gave up (-SlotWaitSeconds). The checkout was held by another run, so this is a run that was not started rather than one that failed: nothing above is a reading" -f `
                $SlotWaitSeconds, $run.noslotWaitedFor)
            if ($run.lockHolder) { Write-Host "[camel-remote] held by: $($run.lockHolder)" }
            if ($run.lockHolders) { Write-Host "[camel-remote] processes on that lock: $($run.lockHolders)" }
        }
        Write-Host "[camel-remote] that lock: $wrapperNote"
        Write-Host "[camel-remote] to end it and free the checkout (the tool's own shutdown, not a kill by name): $cancelNote"
    }
    # Where this run's own output stays on the host. Said at the end so a finished run names it too,
    # and said on every run rather than only on a failed one: the case this exists for is a run whose
    # workstation side is killed, where there is no later line to print it on.
    if ($run.hostCopy) { Write-Host "[camel-remote] this run's output on the host: $($run.hostCopy) (the .err beside it)" }
    # The transfer's own breakdown, under -TracePhases. Two lines: where the transfer's seconds went,
    # and what travelled. Segments are the distance between consecutive marks, each named by the mark
    # it ends at, so a run whose host took the fast path simply has no `fetch`/`checkout`/`clean`/
    # `apply` segment -- "the segment is absent" and "the segment was zero" stay different readings.
    # `connect` is the one segment spanning two clocks: it is measured here, from spawning ssh to the
    # first mark the host printed, and it therefore includes ssh's handshake *and* the host's first
    # line reaching this side (the stream is polled every 150 ms, so it is good to about that).
    if ($TracePhases) {
        # Inside a try: this is a diagnostic, so it must not be able to decide the run. It already
        # did once -- a format expression that threw after a green run turned its exit into 1.
        try {
        $segments = New-Object System.Collections.Generic.List[string]
        $prevMark = $null
        foreach ($mark in $script:phaseMarks) {
            if ($null -eq $prevMark) { $prevMark = $mark; continue }
            # `synced` is this side's reading of the host's marker: it closes the timeline, and the
            # host segments plus `poll` already account for the seconds it spans.
            if ($mark.name -eq 'synced') { continue }
            $label = switch ($mark.name) {
                'push'   { 'local-before-push' }
                'pushed' { 'push' }
                'status' { 'local-status' }
                'probe'  { 'local-revparse' }
                'diff'   { 'local-diff' }
                'tar'    { 'local-untracked' }
                'live'   { 'local-worktrees' }
                'prep'   { 'local-script' }
                'scp'    { 'scp' }
                'ssh'    { 'local-spawn' }
                default  { "local-$($mark.name)" }
            }
            $segments.Add(("{0} {1:N1}" -f $label, ($mark.at - $prevMark.at).TotalSeconds))
            $prevMark = $mark
        }
        if ($null -ne $script:firstRemoteMarkAt -and $null -ne $prevMark) {
            $segments.Add(("connect {0:N1}" -f ($script:firstRemoteMarkAt - $prevMark.at).TotalSeconds))
        }
        $prevMs = $null
        foreach ($mark in $script:remoteMarks) {
            if ($null -eq $prevMs) { $prevMs = $mark.ms; continue }
            # The division is parenthesised: `-f` binds tighter than `/`, so an unparenthesised
            # `"{0} {1:N1}" -f $label, ($a - $b) / 1000.0` formats first and then divides the
            # formatted *string* -- which threw, and a diagnostic that can end a green run is worse
            # than no diagnostic (measured here on the first traced run: exit 1 with RUN_EXIT=0).
            $segments.Add(("host-{0} {1:N1}" -f $mark.name, (($mark.ms - $prevMs) / 1000.0)))
            $prevMs = $mark.ms
        }
        # The time the marker took to reach this side after the host's last mark: the reader's poll
        # interval plus whatever the host's own tail cost. Stacked with the host segments it closes
        # the transfer exactly.
        if ($null -ne $syncedAt -and $null -ne $script:firstRemoteMarkAt -and $null -ne $prevMs) {
            $pollLag = ($syncedAt - $script:firstRemoteMarkAt).TotalSeconds - ($prevMs / 1000.0)
            $segments.Add(("poll {0:N1}" -f $pollLag))
        }
        $transferSeconds = if ($null -ne $syncedAt) { ($syncedAt - $startedAt).TotalSeconds } else { ($finishedAt - $startedAt).TotalSeconds }
        Write-Host ("[phase] transfer {0:N1} s: {1}" -f $transferSeconds, ($segments -join ', '))
        $scratchBytes = 0
        try {
            $scratchBytes = ((Get-ChildItem -LiteralPath $scratch -Recurse -File -ErrorAction SilentlyContinue |
                Measure-Object -Property Length -Sum).Sum)
        } catch { $scratchBytes = 0 }
        $patchBytes = if (Test-Path -LiteralPath $patchFile) { (Get-Item -LiteralPath $patchFile).Length } else { 0 }
        $tarText = if (Test-Path -LiteralPath $untrackedTar) { "{0} B of untracked files" -f (Get-Item -LiteralPath $untrackedTar).Length } else { 'no untracked files' }
        $pushText = if ($pushProgress) { $pushProgress } else { 'no pack written (nothing to send)' }
        Write-Host ("[phase] travelled: {0} changed file(s), patch {1} B; {2}; scp {3} file(s), {4} B; push: {5}" -f `
            $changedCount, $patchBytes, $tarText, (@(Get-ChildItem -LiteralPath $scratch -Recurse -File -ErrorAction SilentlyContinue)).Count, `
            $scratchBytes, $pushText)
        } catch {
            Write-Host ("[phase] the segment line could not be built: {0}" -f $_)
        }
    }
    if ($exitUnknown) {
        # The third state, stated once and in the place the reader looks for the verdict: the code
        # was not obtained, the readings above are the run's, and this is neither a pass nor a fail.
        # Exit 7 is the code for it -- 0/1 are the two verdicts, 2 is "no reading", 3 file system,
        # 4 a stale or wrong install, 5 a gpu reading, 6 the tree probe, 8 a host checkout that could
        # not be updated.
        Write-Host ("[camel-remote] {0} exit unknown ({1}; total {2} s)" -f `
            $name, $phases, [math]::Round($sw.Elapsed.TotalSeconds))
        $unknownWhy = 'the exit code was not obtained: the run printed its summary and the session did not ' +
            "close within $FinishTimeoutSeconds s after it, while $silentStage was running. The readings " +
            'above are complete and are kept; this run is neither green nor red (exit 7), and a merge ' +
            'record may name it only as exit=unknown.'
        Write-Host "[camel-remote] $unknownWhy"
    } else {
        # 4 is "this run did not start": the checkout is held by another run. The tag puts the criterion
        # in the verdict line itself, because 'exit 4' printed beside 'exit 1' reads like a verdict, and a
        # reader matching `exit \d+` cannot tell a run that never started from one that came back red.
        # 1 needs no tag (its `[SUMMARY]` is the criterion) and 7 says `exit unknown` for itself.
        # The reason goes *inside* the one parenthesis the line already has: it is half of the same
        # verdict, not a second remark -- two brackets in a row read as two statements.
        $codeWhy = if ($code -eq 4 -and $run.state -eq 'noslot') { 'checkout held by another run; ' }
            elseif ($code -eq 8) { 'the host checkout could not be updated; ' }
            else { '' }
        Write-Host ("[camel-remote] {0} exit {1} ({2}{3}; total {4} s)" -f `
            $name, $code, $codeWhy, $phases, [math]::Round($sw.Elapsed.TotalSeconds))
        # 8 is not a verdict, and a summary that names no reading (a state of `build-…` rather than
        # `read`, `buildJobs=not built`) is exactly the shape of one -- a build that gave no conclusion.
        # Say what it is in the place the reader looks for the verdict, and say that nothing about the
        # lane's change was decided.
        if ($code -eq 8) {
            Write-Host '[camel-remote] exit 8: the host checkout could not be updated (see the first line of the failure above, quoted from git). Nothing was built and no plan was run, so this is not a build that gave no verdict and not a red: the lane''s change was never measured. Run internal/tools/camel-remote-cleanup.ps1 -Branch <name> -Apply (or -Clean), then re-run.'
        }
    }
    # `exit 4` is a message a program reads, not lines a person scrolls back through: the merge seat
    # runs this tool and its exit code is what decides its next step, so the facts a caller needs to
    # act -- which run holds the checkout, and how to end it -- are left in the seat as a file.
    if ($code -eq 4 -and $null -ne $run -and -not [string]::IsNullOrWhiteSpace([string]$run.lockHolder)) {
        try {
            $heldDir = Join-Path $Path ("test/results/log/{0}" -f $run.runId)
            if (-not (Test-Path -LiteralPath $heldDir)) { New-Item -ItemType Directory -Path $heldDir -Force | Out-Null }
            $heldLines = @(
                ("checkout: {0}" -f $name),
                ("holder: {0}" -f $run.lockHolder),
                ("processes on the lock: {0}" -f $run.lockHolders),
                ("to end it: internal/tools/camel-remote.ps1 -Cancel -Path '<a local tree>' -CancelCheckout '{0}'" -f $name)
            )
            [System.IO.File]::WriteAllText((Join-Path $heldDir 'HELD'), (($heldLines -join "`n") + "`n"),
                (New-Object System.Text.UTF8Encoding($false)))
        } catch {
            Write-Host ("[camel-remote] could not leave the held record in the seat: {0}" -f $_)
        }
    }
    # The checks' verdict, applied here as well as where it was printed: a plan or a build that went
    # red after the summary gave the run its own code, and this only fills in the one case the checks
    # decide on their own -- a run that was green until a deciding check came back red.
    if ($code -eq 0 -and $null -ne $checkVerdict -and @($checkVerdict.Red).Count -gt 0) { $code = 11 }
    # Everything above is printed with Write-Host, which a redirect of this script run inside a
    # PowerShell session (`> file`, `| Out-File`) does not carry: that file stays at 0 bytes. This one
    # line is on the output stream, so such a redirect holds the run's verdict and where its lists are;
    # the full console is what `*> file` (or a `powershell -File ... > file` process) captures.
    # The host is named here as well, as the host named itself (`HOST_NAME=` at the start of the run),
    # so a record kept from this line alone still says which machine the reading came from.
    Write-Output ("[camel-remote] result: run {0} exit {1}; host {2}; {3}; the console above is Write-Host text, captured by '*> file' and not by '> file' or '| Out-File'" -f
        $runName, $code, $(if ($run.hostName) { $run.hostName } else { 'not reported' }),
        $(if ($redListLine -ne '') { $redListLine } else { 'reds: not listed (no plan summary came back)' }))
    exit $code
} finally {
    # The scratch ref this run staged under goes with the run. It names no branch, nothing reads it
    # once the host has checked its commit out, and leaving it would leave one ref per run in a bare
    # every run advertises -- the opposite of the old arrangement, where one ref per branch was
    # overwritten by the next push and therefore cost the transfer one nearby "have". A name per run
    # has no next push to give that to, so here the deletion is the cheaper side.
    # A run that is killed cannot reach this line; what it leaves is reaped by the next run's start
    # (`cleanup_camel_scratch`, a day back). Best-effort like every other write here: an unreachable
    # host leaves one ref, which that sweep collects.
    if ($scratchRef -ne '' -and $sshHost -ne '' -and $bare -ne '') {
        $refWait = Start-CamelWait -What "the removal of the scratch ref (ssh)" -Where "ref $scratchRef on $sshHost`:$bare"
        try {
            & $sshExe $script:CamelAliveOptions $sshHost "git -C `"$bare`" update-ref -d `"$scratchRef`" 2>/dev/null" | Out-Null
        } catch {
        } finally {
            Stop-CamelWait $refWait
        }
    }
    # Whatever happened -- normal finish, exception, Ctrl-C -- no holder may keep claiming that this
    # run is still going. This is a no-op after the normal path already completed the run. The two
    # files are cleared independently: a failure on one must not skip the other.
    foreach ($state in @(
        @{ path = $buildStatePath; mutex = $buildStateMutex },
        @{ path = $testStatePath; mutex = $testStateMutex }
    )) {
        try {
            Complete-Run $state.path $state.mutex $null
        } catch {
            Write-Host "[camel-remote] could not clear $($state.path): $_"
        }
    }
    # A run that died before its normal completion (push failure, Ctrl-C, an exception) would
    # otherwise stay "live" in the registry until the reader's staleness timeout. Record the end,
    # best-effort like every other registry write.
    try {
        if ($null -ne $run -and $null -eq $run.finishedAt) {
            $run.finishedAt = (Get-Date).ToString('o')
            if ($null -eq $run.exit) { $run.exit = $code }
            $run.phase = if ($run.exit -eq 0) { 'done' } else { 'fail' }
            Publish-Run
        }
    } catch {
    }
    $buildStateMutex.Dispose()
    $testStateMutex.Dispose()
    $runRegistryMutex.Dispose()
}
