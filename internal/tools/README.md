# internal/tools

Tools that move a Camel tree to the build host and start work on it, plus the two local helpers that
serialise a build or a test run when one is made on this workstation. They are here, and not outside
the repository, because every gate reading in this project passes through them: a helper that decides
what "green" means has to be readable, reviewable and diffable like anything else that decides it.

Nothing in this directory compiles Camel on the workstation. The gate pushes the tree to the build
host, builds and runs the plans there, and brings back the readings; the local helpers exist for the
work that is not a full gate run and hold a machine-wide lock so two of them cannot overlap.

## Files

| File | What it is |
|---|---|
| `camel-remote.ps1` | The gate entry. One call moves the tree, builds, runs plans and runs the repository's static checkers on the host. |
| `camel-build.ps1` | Local helper: one build at a time under a machine-wide lock, publishing its progress to the panel's state file. |
| `camel-test.ps1` | Local helper: one plan run at a time under a lock of its own, publishing to the panel's test state file. |
| `watch-fsh-dev.ps1` | Watcher for a branch moving on `origin`; not a gate entry and unrelated to the two locks. |
| `camel-gate-config.ps1` | The loader the four scripts above use for their machine-local settings. |
| `camel-gate-state.ps1` | The one write `camel-build.ps1` and `camel-test.ps1` make to `build-state.json` / `test-state.json`: the JSON goes to a temp file beside the destination and is moved over it in one rename, retried briefly when a reader holds the file, and a publish that still cannot complete is `$false` rather than an exception. The state files are advisory, so that failure is a warning and never the run's exit code. |
| `camel-gate-state.test.ps1` | Its test, with no build and no plan: `pwsh -NoProfile -File internal/tools/camel-gate-state.test.ps1` prints `13 checks, 0 failed` and exits 1 on a failure. It publishes over a missing and an existing file, holds the destination open to require "not published, not thrown" plus a complete old document and no temp file, and runs a reader beside the publisher for two seconds to require that no read ever sees half a document. |
| `run-registry.ps1` | The run registry's one writer (`Add-RunRegistryRow`) and the place that closes a row whose run is gone (`Close-RunRegistryDeadRows`): one compact JSON line per run snapshot appended to `run-registry.jsonl` under `Global\CamelRunRegistry`, compacted to the newest lines once it passes half a megabyte. Every write is best-effort -- `$false`, never an exception -- and the compaction publishes the way `camel-gate-state.ps1` does: a temp file beside the destination, one rename, retried briefly while a reader holds the file, the temp removed when it cannot land. `Move-Item -Force` reported a held destination as `ERROR_ALREADY_EXISTS` and, under `$ErrorActionPreference = 'Stop'`, threw away a compaction it had already written and left `run-registry.jsonl.<pid>.tmp` in stateDir. `Get-RunRegistryLatestRows` reads the last snapshot per run; `Close-RunRegistryDeadRows` writes `phase=abandoned`, `state=abandoned` and `finishedAt` for rows whose liveness predicate says the process is gone; `Get-RunRegistryLaneRows` picks the live same-worktree, same-branch rows a new run ends first. |
| `run-registry.test.ps1` | Its test, with no build and no plan: `pwsh -NoProfile -File internal/tools/run-registry.test.ps1` prints `19 checks, 0 failed` and exits 1 on a failure. It requires a compaction with no reader to land with the newest kept lines plus the new row, and holds the destination open to require "not published, not thrown" plus a complete old registry, no temp file and a retry before giving up; the last two are red against the `Move-Item -Force` writer. It also checks that the latest snapshot is read per run, that a dead row is closed with `phase=abandoned` while a live and a finished row stay as they were, and that the lane selector picks only the live old run of the same worktree and branch. |
| `camel-remote-args.ps1` | The argument rules `camel-remote.ps1` applies before it pushes anything: comma-split lists (`-Plan`, `-AstOnly`, `-AstDrop`), the `--only`/`--drop` words built from them, and the refusal for a glob that names no `.cml` of this tree. Separated out because those rules are the part that used to fail silently on the host. |
| `camel-remote-args.test.ps1` | Their test, run without a host: `pwsh -NoProfile -File internal/tools/camel-remote-args.test.ps1` prints `N checks, M failed` and exits 1 on a failure. |
| `camel-remote-push-retry.test.ps1` | The push retry, run instead of read: the retry loop and the failure block are taken out of `camel-remote.ps1` as they are written there and executed in a child pwsh (the failure block ends in `exit 2`, which must end the child) in front of a `git` that fails on demand and a `Start-Sleep` that records instead of waiting. A push that failed once is tried a second time, five seconds later, with the same ref, and a second try that succeeded is a success; a push that failed twice ends in exit 2 with a message that says it was the push and not a build or a test, names each try with its exit code and prints what each one said; a push that succeeded first time neither retries nor waits; the retry is one loop and not a parameter, and the tool's only whole-second wait is inside it. `pwsh -NoProfile -File internal/tools/camel-remote-push-retry.test.ps1` prints `22 checks, 0 failed` and exits 1 on a failure. No host, no checkout, nothing built. |
| `push-hooks-guard.ps1` | Whether a push from this tree would be checked **at all**. `Test-PushHookGuard` resolves the hooks directory git would use and, when `core.hooksPath` is configured, requires its `pre-push` to answer -- the hook is run the way git runs it (same `sh`, same working directory, same PATH) with an empty stdin and one ref no rule is about, so the develop lock and the arrival shape return early and the reading that comes back must be the checker's own: `scanned N files, M comment lines, no trace`, or `process traces in comments: ...`. **An empty reading with exit 0 is a push with no guard and is refused**, because a hooks directory that exists and delegates to nothing is the quiet half of the same defect. `core.hooksPath` unset is not refused: a repository that configures no hooks directory is never promised one, and a fixture's empty `.git/hooks` is its normal state. One implementation, dot-sourced by `merge-lane.ps1` (before both of its pushes), `merge-batch.ps1` (before its push) and `new-worktree.ps1`. |
| `push-hooks-guard.test.ps1` | Its test, against a throwaway repository and a checker the test writes itself: no configured hooks path passes and says it has nothing to hold anyone to; a configured one with no `pre-push` is refused, naming the file and the command that installs it; a hook that exits 0 and prints nothing is refused (the case the check exists for); a shim whose tracked hook is absent is refused the same way; a hook whose chain reaches the checker passes and reports the checker's own line and not the hook's; a reading that lists traces passes with the refusal-to-come said out loud, because whether a tree passes the checker is the checker's business on the real push. `pwsh -NoProfile -File internal/tools/push-hooks-guard.test.ps1` prints `16 checks, 0 failed` and exits 1 on a failure. |
| `new-worktree.ps1` | The one place a worktree is made, so that "made" and "guarded" are one step: `git fetch origin`, `git worktree add`, copy the settings file, run husky, and refuse to report the tree ready until the guard answers. `-VerifyOnly -Path <tree>` asks that last question about a tree that already exists and creates nothing -- it is what to run when a push from an unfamiliar tree is refused and the reason is not obvious. Exit 0 ready, 2 refused before anything was made, 1 the tree exists and is **not** guarded; in the last case the tree is left in place, because deleting it would delete whatever the caller has already put in it. Only the repository's own installer is run (`node_modules/.bin/husky` when the tree has one, `npx --yes husky` otherwise), so husky owns the files in that directory. |
| `new-worktree.test.ps1` | The pool modes of that script against a throwaway repository with a bare `origin`: `-Reuse` refuses a tracked change or an untracked source file and leaves the slot as it was; a clean slot is switched to the new branch at the base tip, keeps an ignored `build/marker`, loses a file the old branch ignored (untracked once the switch is done), gets the settings file and a push-guard reading; `-Release` refuses a dirty slot and otherwise detaches at the integration tip, leaving the branch; `-Pool` lists free and busy slots. `pwsh -NoProfile -File internal/tools/new-worktree.test.ps1` prints `N checks, 0 failed`. |
| `scripts/merge-batch.mjs` | The merge seat's one tool: merges the queued lane branches onto the integration tip as merge commits, skips the ones that conflict textually, builds once (no plan), finds a build-breaking lane inside the batch by building prefixes, and pushes with `--push`. See the merge seat's page for the command line. |
| `scripts/promote.mjs` | The promotion as a job that is started and polled, never waited on: `start` takes the one promotion lock, writes a job directory under the gate state directory and launches a detached worker; `status` reads it (and finds a dead or silent worker, ends what it left, frees the lock); `cancel` ends the worker's whole process tree. The worker measures the whole fast layer on the tip, re-runs each timeout alone with a doubled limit, compares with the immediately previous promotion's red table, writes the red table, the durations table and the record, and with `--publish` and no new red fast-forwards `develop` to exactly the measured commit; after a successful publish it starts the independent daily reading below and never waits on it. The job mechanics are in `scripts/lib/job.mjs`. See the merge seat's page. |
| `scripts/daily-all.mjs` | The whole-tree daily reading of the slow layer, started detached by `promote.mjs` after a successful publish. It decides by the newest landed `daily-all` record (its name may carry the measured commit) and the time inside it: no record, or one measured 20 hours ago or older, starts a reading, and it keeps no state of its own. The reading is the whole plan tree at `-Tier slow -Backends fvm -Jobs 16`, in a checkout of its own (`tree-daily`, one reading at a time) that the next promotion does not touch, with the owner's standing daily approval, no stress; if the runner's 30-minute cap leaves cases unrun, a second pass names exactly them at 16 jobs, the two passes become one table said as two runs, and what the second pass still cannot run is named in the record rather than counted as a pass. The eleven profile cases run afterwards by name on a profile build and are recorded separately. The table and record are written by `scripts/slow-reds.mjs` with the comparison from `scripts/lib/known-reds.mjs`, so new reds and turned-green rows are listed; the pair is committed above the measured commit and landed on integration as a records-only merge. `--dry-run` asks only whether it is due; `--no-land` writes the pair without committing; a failure is one line on stderr and cannot affect the publication. |
| `hook-integration.test.ps1` | The same rule at the push itself: `scripts/hooks/pre-push` refuses a push to `refs/heads/integration` whose first-parent chain is not made of merges that end at the remote tip. `pwsh -NoProfile -File internal/tools/hook-integration.test.ps1` runs the real hook (found by its `sh`, taken from git's own install) against a throwaway repository: `12 checks, 0 failed`. |
| `run-tests-diagnostic-file.test.ps1` | The guard for `expect_diagnostic_file`, the plan field that says which file a diagnostic came from (`test/tools/run-tests.mjs`). It needs no build and no plan of this tree: a plan is written under the system temp directory with `tool = "node"` entries whose probe prints one diagnostic in the runner's short format, and the runner's own exit code and message are read back. `pwsh -NoProfile -File internal/tools/run-tests-diagnostic-file.test.ps1` prints `36 checks, 0 failed` and exits 1 on a failure. The right file passes (relative and absolute), another file fails with the required file and the reported file both named, an array/number/empty string/`expect_no_diagnostics` beside it is refused where the plan is read (the probe's marker proves nothing ran), and an entry that does not write the field keeps its old meaning. |
| `lane-audit.mjs` | Which `lane/*` branches are already inside a merged tree, and which are really unmerged: `ahead` / `behind` / `contained` / `equiv` per branch, listed in three buckets -- deletable, suspect-merged, unmerged (by `behind`) -- with `--json` and a `--check` that exits 3 when bucket 3 is over `--limit` (default 20). The base is `seat/merge-rehearsal`, else `develop`, and the report says which one on its first line. A bucket 1 row also says whether `origin/develop` holds it yet: a rehearsal tree is built on one machine, so "contained in the base" is not "published", and a branch deleted while its content is unpublished leaves the base as the only ref holding it. It reads local refs only and fetches nothing; it deletes no ref and creates none, and it takes that reading rather than claiming it: `refs/heads/lane/*` is compared before and after the run, and a sha that moved is exit 4 with the ref named. Bucket 2 means "the same content by different commits" and belongs to the lane's owner -- a row here is a conversation, never a deletion. |
| `branch-check-strings.mjs` | The list a merge was audited by had four cells -- `GCNodeKind::Copy|::Cast` references, `addCopyNode|addCastNode` calls, diagnostic names in `registry.tsv` / `examples.tsv` / `semantic.h` -- and it passed in all four while a merge still broke a reading, because what the reading depended on was a string label: a seat commit deleted two `return "CAST"` from `src/stdlib/std/gir/gir_metadata.cpp`, git saw no conflict on those lines and took the base's version. So this program walks the population the old list had no cell for: every `"..."` / `'...'` span on every line `git diff -M -U0 <base> <lane>` puts on the lane's side, checked against the base's copy of the **same file** (and against the scan set `src/**`, `stdlib/**`, `test/tools/**` for "does the base spell it anywhere"). One row per (lane file, literal) site in three buckets: ① still spelled (in that file, or marked `elsewhere` in another), ② gone from that file while the fork point had it -- with the commit `git log -S` names, and split into `file-lost`, `file-gone` (collapsed to one line per file, and named as a modify/delete the merge stops on anyway) and `tree-gone`; ③ new to both. Exit 1 when ② is not empty, 0 when it is; `--json`, `--limit`, `--match`, `--history`, `--paths`. Prose (`.md`, `.txt`) is counted and not listed. Read-only: no file written, no ref moved, no index or build lock taken, nothing fetched, and the three shas are re-read after the run (a ref that moved is exit 4). Its header lists the seven things it cannot answer -- same spelling with another meaning, cross-file producers, run-time assembly, text-not-syntax (comments, JS regex), everything that is not a literal, undetected renames, and whether the line mattered. |
| `camel-cleanup.sh` | The cleanup door: a run's temporaries live under `~/camel-work/tmp/<lane>-<time>/` and are judged by the manifest the run wrote when it created them. `rm` accepts a path only when it is under that root **and** in a manifest. |
| `camel-cleanup.test.ps1` | Its test: the six readings against a fake home (never the real one). `pwsh -NoProfile -File internal/tools/camel-cleanup.test.ps1 -BashHost <alias>`. |
| `scripts/host-cleanup-list.sh` | The explicit-list host cleanup: `--apply` removes exactly the paths a written list names; `--move --target DIR` moves the cold ones (packed readings under `.readings`, run temp items under `.tmp`) to the mechanical-disk directory: copy, verify hash and entry count, put a symlink where the original was, remove the original, resume on a rerun, record each item; `--candidates` prints the explicit paths the cold rule selects and moves nothing; with `--out` it writes them to that new file and prints only the totals and sizes. A shell pattern is never accepted; a target that is missing, not ours, not writable or inside the cleanup roots refuses the whole list. `bash scripts/host-cleanup-list.sh --self-test` runs its checks on the host (a fake home and temporary root); the build host has no pwsh, so no plan starts it. See "Moving cold data to the mechanical disk" below. |
| `camel-remote-cleanup.test.ps1` | The host sweep's test. Part A is the decision — which checkouts may be removed, and the failed and foreign `git worktree list` readings it must refuse to act on; part B extracts the shipped bash guard from `camel-remote.ps1` and runs it against a fake `~/camel-work` through a real bash. `pwsh -NoProfile -File internal/tools/camel-remote-cleanup.test.ps1 -BashHost <alias>` prints `259 checks, 0 failed`; a local bash is used when it can read a Windows path, and with neither, part B's checks are counted as **skipped** and the reason printed, so a reading cannot omit a part and still read as green. Part B's two fixtures (a held lock, a process inside a checkout) live until the harness ends instead of for a timed interval: the sweep forks twice per host process per candidate checkout, one candidate took 35 s on the loaded host, and a 30 s fixture expired in the middle of the sweep — which read as the guard ignoring a process it could see. No plan starts this file: the build host has no pwsh, so it is recorded in `scripts/plan-inventory.mjs#SELF_CHECK_EXCEPTIONS` and run by hand from the workstation. |
| `camel-gate.example.json` | The shape of the local settings file, placeholders only. |
| `camel-remote-cleanup-sweep-cost.test.ps1` | The price of the sweep's "is any process inside this checkout" reading, and the four ways a process can be inside one. `cleanup_host_checkouts` used to answer it with two `readlink` calls per host process per candidate, so a candidate cost the host's process count times two forks and a sweep cost that times its candidates: 7.0 s per candidate and 290 s for forty on 2026-11-25 (~1780 processes), which left the reading that judged the last candidate minutes old. It is now one `ls -l /proc/*/cwd /proc/*/exe` per sweep (3544 links in 88 ms). The test shims `readlink` and `ls` on PATH and counts them: **0** readlink calls and **1** `ls` for seven candidates and for four alike, while a process in the cwd, in a subdirectory and in an executable is still named, `cand-1`'s process does not reach `cand-10`, a process that has exited stops being named, and a process list that could not be read keeps the checkout instead of reading as "nothing is using it" (21 checks). `pwsh -NoProfile -File internal/tools/camel-remote-cleanup-sweep-cost.test.ps1 -BashHost <alias>`. |
| `red-table.mjs` | Regenerates `out/red-table/<date>-develop-reds.cn.md`, the table of what is red on `develop`, from the recorded readings alone — it starts no build and no test, and takes about 6 seconds. `--tsv <file>` writes the same rows with a header stating the `tip`, `jobs`, `load` and `tier` it was taken at; `--diff <a.tsv> <b.tsv>` compares two such tables and **refuses (exit 2, "not directly comparable")** when their `jobs`/`load`/`tier` differ instead of listing every row as `new`. In a red table `fixed` means **"this red no longer appears"**, not "this case was repaired" — a table of reds cannot tell repaired from deleted, and `--cases <list>` is what separates the two (`removed`). `red-table.md` says what each of its seven columns may and may not claim. |
| `red-table-context.mjs` | The header, the whole-name reader and the comparison behind `--tsv`/`--diff`: a verdict line's case name is taken whole (never `\S+`, which truncated the ten names with spaces into `removed`), and unknown `jobs`/`load` refuses a comparison rather than passing silently. |
| `red-table-context.test.mjs` | Its test: `node internal/tools/red-table-context.test.mjs` prints `20/20 checks passed` and exits 1 on a failure. Covers the header round trip, the changed-not-removed case for a name with spaces, fixed-vs-removed with and without a `--cases` inventory, and the two refusals (different `jobs`, quiet-vs-loaded host), including the CLI wiring. |

## What `scripts/hooks/pre-push` refuses

Three rules, and all of them can be bypassed in one way:

- **`develop` is written from the merge worktree only.** The tree is read from this machine's
  settings file (`mergeWorktree`); a push from any other tree is refused with the key to set.
- **An arrival on `integration` is a merge onto the tip it landed on.** The hook reads the refs git
  is about to send, and for `refs/heads/integration` it walks the pushed range by first parent: every
  commit on that chain is a merge, and the oldest has the remote tip as its first parent (a new branch
  has no tip, so there is nothing to compare). A lane commit that would go straight in is refused by
  name; a chain that does not end at the remote tip is refused with the sentence that says what the
  operator was doing and the command that redoes it. A batch of merges is one chain, so one push may
  carry many.
- **Every merge in the push says what it carries.** Its message ends with a `Lane-Reading: <line>`
  trailer, the lane's own one-line reading as `scripts/merge-batch.mjs` writes it; a merge that only
  changes documentation carries `Lane-Reading: docs-only`. Nothing else about a merge is checked at
  the push: the build is the batch tool's, and what lanes do to each other is the promotion's.

`git push --no-verify` runs no hook at all, so no rule can stop a push that asks to skip them.
That is written here instead of being locked down, because a lock in a hook that git itself offers to
skip is a lock in name only. **A push made with `--no-verify` says so in its conclusion line**, and
the chain it wrote is then the thing to repair (the shape is re-read by the next merge, and
the work board is where a wrong arrival is recorded).

### The develop push

**Pushing `develop` publishes a tip**, so the hook runs `scripts/promotion-record.mjs <tip>`: the tip
has to carry a promotion record, `internal/reports/<date>-promotion-<n>.record.json`, which says which
tip was measured, the whole layer's four counts and its `tier`/`scope`, what it was compared with
case by case (`comparison.against`, `new_reds`, `vanished_reds`), and what the run's timeouts did
when they were run alone (`timeouts_rerun`: `count`, `green[]`, `still_red_not_timeout[]` -- every
timeout accounted for in one of the two, because a timeout is not a red until it was re-run alone
and failed again). A tip without one is refused in the words that name what is missing: *缺晋级记录*.
The record is read from this checkout's tree: a commit cannot contain a file that names its own sha,
so a record is always written above the tip it names, one merge or one push after that tip was
measured. A tip that is not on this checkout's history is exit 2 -- a checkout that cannot see a
commit has answered nothing about it.

## The machine-local settings file

None of these scripts names a host, a drive or a user's home. Those values come from one JSON file
that is **not** in version control:

```
internal/tools/camel-gate.local.json        # this machine's values; git-ignored
```

To create it:

1. Copy `internal/tools/camel-gate.example.json` to `internal/tools/camel-gate.local.json` beside it.
2. Fill in the placeholders, and delete the example's `_comment` line while you are there: it is not
   a setting, and it is the one key the loader has nothing to compare it to. `sshHost` and `stateDir`
   are required; the rest have defaults.
3. Worktree-local: the file is git-ignored, so each checkout of the repository needs its own copy.

The example file gives the shape only -- every value in it is a placeholder, and no host, drive letter
or user's home appears anywhere in the repository. The real file is the one place those values live.

Rules the loader keeps:

- A key one or two characters from a known name is an error, not a silent no-op: a key that is
  misspelled would otherwise leave a run measuring the machine its owner thought they had changed.
  A key nothing here is close to is a **file newer than the tree's scripts** -- the file is
  git-ignored and shared by path, so a checkout on an older branch reads a file written for a newer
  one. That one warns, naming the key, the file and the tree that does not read it, and the run
  continues; the alternative reports a correct file as a broken one and stops every run of the older
  tree.
- A tool that needs a setting the file does not carry stops with exit 2 and prints the path of the
  file to create. It never guesses a host.
- A parameter with the same name as a key overrides it for one run (`-LocalConfig`, `-StateDir`,
  `-Repo`). `-LocalConfig` also lets a run point at a settings file somewhere else.

The keys, and what each decides:

| Key | Decides |
|---|---|
| `sshHost` | The ssh alias or host name the gate connects to. Also what the panel shows for a host run. |
| `sshExe`, `scpExe` | The ssh and scp programs. Default: `ssh` and `scp` from `PATH`. |
| `stateDir` | The directory holding `build-state.json`, `test-state.json` and `run-registry.jsonl` — the three files the panel reads. |
| `hostWorkRoot` | On the host, the directory below `$HOME` that holds one checkout per worktree name (that lane's sources) and, under `.slots/build-<slot>/`, one build tree per build slot: `build/` and `out/` belong to the slot, not to the lane, and every lane that takes that slot builds in it. |
| `hostBareRepo` | On the host, the bare repository a run pushes its staging branch to. |
| `hostClangEnv`, `hostBuildEnv`, `hostBenchEnv` | On the host, the three toolchain prefixes the run puts on `PATH`. |
| `hostLocalBin` | On the host, the extra prefix of the run's `PATH`. |
| `hostLibStdCxxDir` | On the host, the toolchain's libstdc++ directory, exported for installs that predate carrying their own copy. |
| `watchRepo` | The checkout `watch-fsh-dev.ps1` reads. |
| `mergeWorktree` | The one worktree allowed to push `develop` (`scripts/hooks/pre-push`). One absolute path, or several separated by `;`. Leaving it out means no tree may push develop. |
| `coldMoveTarget` | On the host, the one directory on the mechanical disk that cold readings and run temp items may be moved into (`camel-remote.ps1 -HostCleanupMove`). One absolute path. Leaving it out means a move is refused (exit 2) and a list still lists. |

## `camel-remote.ps1`

The gate entry. A run pushes the worktree's branch to the host's bare staging repository, writes the
uncommitted changes as a binary patch and the untracked files as a tar, sends all three in one `scp`,
and on the host puts the checkout on that commit, applies the patch, unpacks the tar, then builds and
runs what was asked. Every line comes back as it happens, the run's clock is split into transfer,
build and plan, the phases are published to the panel's state files, and the exit code is the build's
or the plan's own.

One code is not a verdict: **exit 7 means the readings are complete and the exit code was not
obtained**, which is neither a pass nor a failure. The run reports its code as its own last line
(`__CAMEL_REMOTE_EXIT__=`) so a session that will not close cannot take the code with it, and
`-FinishTimeoutSeconds` bounds the close; a close that misses it keeps every reading and prints
`[camel-remote] <name> exit unknown` (registry: `exit=7 phase=unknown`). Read it as its own state:
not green (nothing says the run's checkers were green), not a red reading (the readings are all
there), and the one state in which a record is written with `exit=unknown` and no push follows.

A clean tree whose host checkout is already on that commit and clean skips the checkout and the patch
altogether, so an unchanged re-run costs one build pass and the plan.

| Parameter | Meaning |
|---|---|
| `-Path <worktree>` | Required. The worktree to send. Its branch name and its directory name decide the staging ref and the host checkout. |
| `-Plan <target>[,...]` | One plan file or plan directory per element; a shorthand target such as `smoke` also works. Empty means "build only". A target that names no plan is refused here, before the push, with the path as it was typed and the plans nearest to it -- it is never widened into the whole fast layer. |
| `-Entry <pattern>[,...]` | Narrow a run of named plans to the entries the patterns name (`<plan id>/<name>` or the bare name, `*` for any run of characters). A pattern that names nothing is refused by the runner with the entries nearest to it, and starts nothing: a narrowing that selects nothing is never a run of the rest. The layer is applied before the names, so a correctly spelled entry of another layer selects nothing here and is refused by name, with the layer it belongs to and the `-Tier` that reads it -- not with a missing `[SUMMARY]`. |
| `-Jobs <n>` | The plan runner's parallel width -- how many cases run at once. Default 8. A case that declares `cores` gives its program that many threads whatever the width is: a width narrower than the declaration no longer narrows the case's `--threads`, so a reading taken at `-Jobs 4` of an eight-core case ran that case's program at eight, not four. |
| `-Tier <name>` | The runner's tier (`fast`, `slow`, `debug`). `debug` also makes a `-NoBuild` run check the debug install. |
| `-Build release\|debug\|profile` | The build kind, and the spelling a reading's header prints: `release` is `Release`, `debug` is `Debug`, `profile` is `RelWithDebInfo`. Default `profile` -- the merge gate reads the diagnostics, and a Release-only gate read every one of them compiled out. A reading that names no build says `(-Build profile)` in its header, so a lane that means a Release reading has to say so. |
| `-Config Release\|Debug\|RelWithDebInfo` | The configuration named directly instead of through `-Build`. Naming both is refused when they disagree: one build, two names for it. |
| `-NoBuild` | Skip the build and run against the install already on the host. Refuses (exit 4) when that install was built from different sources, and when it is another configuration than the `-Build`/`-Config` this run named (the reading would be of the other build; see the header below). |
| `-AllowStale` | Let `-NoBuild` proceed past that refusal. The mismatch is still printed, and the switch is never implied. |
| `-AllowParallel` | Start this run even when a run of the same worktree and checked-out branch is still live. Without it that old run is ended first with `-Cancel -CancelRun <id>` and the line names which one; a lane is one run at a time. With it both runs are started, and the line names the run left running. The checkout lock is separate: a second run on the same tree still needs `-QueueOnTreeLock` to wait rather than stop as `noslot`. |
| `-Check <name>[,...]` | Run the repository's own static checkers on the host after the build and after the plan; `all` runs every one. An unknown name is exit 2 before anything runs. |
| `-Changed` | Run the plans the change touches (`--changed`) instead of a written list. The change is listed here, where the base branch is readable, and handed to the host as `--changed-files`; a base that cannot be read is exit 2 before the push, and it never widens to the whole fast layer. |
| `-ChangedBase <rev>` | The base for `-Changed`. Default `origin/develop`. Unreadable here is exit 2, naming the revision. |
| `-UpdateGolden` | Rewrite the named plans' goldens instead of checking them. It rewrites `kind = "snapshot"` goldens only, and brings every golden the run rewrote back into this tree -- all of them or none: a transfer that did not finish writes nothing and is exit 2, because the recording run is green against the files it just wrote while the next run is red against the old ones. |
| `-UpdateAstHashes` | Re-record the front-end AST snapshot: runs `test/tools/parsecheck/check.py snapshot --update` on the host, before the plan, and writes `test/plans/feat/parse/golden/ast_hashes.txt` back into this tree. It is the only way a new `.cml` case reaches that record, because `-UpdateGolden` cannot (`frontend.ast_snapshot` is `tool = "python"` and the runner never passes it `--update`). Name the parse plan beside it to verify the record in the same call. The write-back refuses a record that loses a row whose `.cml` file this tree still has, and refuses a bulk re-record (no `-AstOnly`) that loses any row, so a re-record taken on a tree that is missing another lane's files cannot delete their rows. |
| `-AstOnly <glob>[,...]` | With `-UpdateAstHashes`: name the cases the re-record rewrites. Commas split the list, so `-AstOnly 'a.cml,b.cml'` -- including what `pwsh -File` makes of `'a','b'` -- is two globs; repeating the parameter is a PowerShell binding error, and has to be written as one of those two forms. A glob that names no `.cml` of this tree is exit 2 before the push: a narrowing that selects nothing is a bulk re-record, which is exactly what the flag exists to prevent. |
| `-AstDrop <path>[,...]` | With `-UpdateAstHashes`: a recorded path whose row this re-record may lose (a case that really is deleted). Each name is printed as it is dropped, and a name that no row was dropped for is printed too. Without it the write-back refuses the drop. |
| `-Clean` | Delete this worktree's host checkout -- its sources -- and stop. What a build wrote is not in the checkout: `build/` and `out/` belong to the slot the build ran in (`~/<workroot>/.slots/build-<slot>/`), and nothing reclaims those: there are three of them, one per build slot, and each is the cache the next lane in that slot reads. Refuses (exit 3) what lives beside the checkouts: a bare repository, and the cleanup root's own bookkeeping (`tmp/`, `.records/`). A reading is not part of the checkout: every run directory the checkout holds is copied into `~/<workroot>/.readings/<run id>/late/` first (the same save point the run writes), so the reading is still readable after the checkout it was taken in is gone. |
| `-StackTrace` | Diagnostic build with assertion stack traces. Its readings do not decide green or red. |
| `-CompileCheck` | Build the profile compile check and nothing else: the Release configuration with `CAMEL_PROFILE_BUILD=1` for every target (Release's own flags, no debug information, so every command line is the same commit's Release build's but for that one definition), run to the link. It collects no install and drops the Release outputs it compiled in the slot's `build/`, so the next ordinary Release build compiles its own objects (from the shared cache); the slot's other configurations are untouched. It is build-only and profile-only: `-NoBuild`, a plan, a checker, `-RunCamel`, a recording or `-Generate` is refused. A normal profile build is unchanged. |
| `-FinishTimeoutSeconds <n>` | How long the *close* of a finished run waits, in seconds. Default 600. It counts silence after the plan's own last line (`[SPLIT]`) and nothing before it, so a quiet plan is never cut; a close that misses it keeps every reading and reports exit 7. |
| `-StateDir <dir>` | Override the settings file's `stateDir`. |
| `-LocalConfig <file>` | Use that settings file instead of the one beside the script. |
| `-LibStdCxxDir <dir>` | Override the settings file's `hostLibStdCxxDir`. |

Switches are spelled with one dash (`-NoBuild`), which is PowerShell's form; the two-dash form a shell
habit reaches for (`--NoBuild`) binds to the same switch, so it costs nothing here. What is refused is
a bare token that is not a switch at all: parameter binding is named-only, so `-Path <worktree> smoke`
stops with PowerShell's "no positional parameter accepts 'smoke'" instead of quietly becoming
`-LocalConfig smoke` -- a run that looks right and reads another settings file.

Two lines of a run's header say what the reading is, and a record keeps them:
`[camel-remote] build configuration: Release (-Build release)` and
`[camel-remote] switches: -Build release -Config Release -Tier fast -Backends all -Jobs 8 -Plan smoke`.
The first is the configuration that was compiled; the second is the switches that decided what ran, with
a switch the caller did not name printed bare (`-Tier`), so its absence is visible instead of reading as
the tool's default. Between them a reading can be compared with another without remembering a command
line: two runs on one tip that differ only in `-Build` read `Release (-Build release)` and
`RelWithDebInfo (-Build profile)`, and nothing else on either reading would say which build it measured.

The plan stage adds the line the *run* itself opens with, before `[tier]` and before any case:
`[reading] selection: 1 named target(s) (test/plans/smoke) -- those plans and nothing else; layer: fast; build: release; entries: 3404 started (no --entry: every entry of that selection)`.
It says which plans (or the recorded selection, or the whole tree), which entries it starts, which layer
and which build produced the numbers that follow -- the things that decide a reading, on one line, so a
count can never be read against a selection the caller did not make. It is printed before the selection
refusals too, so a run that starts nothing opens by saying what it selected: `entries: 0 started` and,
when the names were right and the layer left them out, `left out by layer 'fast': 1 named entry 'x' (layer
slow)`. A zero selection is never a silent run: nothing selected is exit 2 (`--entry` named an entry of
another layer, or a pattern that names nothing) or exit 1 (the plans were read and this layer holds none
of their entries, with the layers counted), and neither writes a `[SUMMARY]`.

`-NoBuild` is where the header can lie: it runs the install that is on the host, whatever build that
is. A run that names `-Build`/`-Config` therefore names the configuration to the guard too, and the
guard refuses the run (exit 4) when the install's stamp records another one, printing
`binaryBuild refused: the reading's header line "..." and the install's config say two different
builds`. A run that names neither passes no configuration and reads whatever install it finds, which is
what makes a lane's `-NoBuild` re-run a reading of the build that is there rather than a refusal.

Exit codes: the build's or the plan's own; `11` when a check that decides came back red (the deciding
reds are named on the `checks:` line); `8` when the host checkout could not be updated, so nothing was built and no plan ran; `5` when the gpu observation read a case red that its
baseline does not record; `4` when the `-NoBuild` guard refused, when the host's slot guard refused a
stage started outside a slot, or when a run could not take its own checkout within the wait (`state=noslot`:
a run that measured nothing is not a red); `3` when the host is short of disk; `2` when the worktree,
the push, the transfer or a `-Check` name was wrong; `6` when the tree under test changed while the run
held it, or the probe that reads that could not read it.

The checkers are rows of a reading, not gates of their own. Each one becomes an entry of the run's
`summary.json` under `checks` -- its `name`, its `status`, its `severity`, its `exit`, its `plan`, its
`decides`, its `reason` when it does not decide, and what it printed -- and a red one is appended to
`reading_record.reds`, the same list the plan's reds are in, so a comparison of readings finds both
without knowing which field to look in. The console's `checks: N run, M failed` is those entries
counted: `N` is the `check` rows, `M` is the reds that decide, and a report-only red is counted in a
clause of its own rather than hidden or dropped.

A red that decides is not a report: it gives this run exit `11` (a run that was already red for the
build's or a plan's own reason keeps its code, and the line still names the red). A check that should
not decide says so on its own row -- `reportOnly = $true` with a `reason` -- and the reason is refused
if it is missing and shown beside the row in the summary and on the console: an exemption nobody wrote
down is a check nobody can argue with. A `reportOnly` red changes no exit code, and its reason is what
tells a reader of a green run that the row was a reading and not a pass.

What a checker printed travels on one line of its own, base64-encoded, as the first line that names a
problem and then its last 40 lines; the entry's `excerpt` is decoded from it, `lines` is how many lines
the checker printed and `truncated` says whether the tail was the whole output. Every row is captured,
passing or failing, and a checker that printed nothing says exactly that rather than leaving the entry
empty: an empty `excerpt` reads as "nobody looked", which is the one thing this list must never mean.

Reading the host's locks: `fuser -v` lists the processes that have a file **open**, which is not the
same as holding the lock. A run that opened the descriptor and never took the lock still appears; a
descriptor inherited by a child appears under the child's pid; a process that has released the lock
can still have the file open. So a `fuser` listing answers "who could be holding this" and nothing
else -- the authority is `/proc/locks`, and the slots print what a run holds on its own lines
(`HOST_SLOTS_HELD=`, `HOST_BUILD_JOBS=`, `host-slots.sh status`). The host has one admission of each
kind, the slots below: four build slots and five test slots, slot 0 of each kept for the merge seat.
There is no per-case admission and no plan lock of its own.

The gpu plans are in no other gate: the fast layer is `test/plans/smoke` plus `test/plans/feat`, and
`test/plans/gpu` is under neither, so a red case there was read by nothing. Every run that takes a
reading (a plan, `-Changed`, or `-Check`) therefore ends with one line a lane can paste --
`check=gpu-plans total=<n> pass=<n> fail=<n> skip=<n> red=[<names>] red_more=<n> seconds=<n>
state=<read|noslot|nosummary|not-applicable> mode=report` -- and that is the whole of what the gate
says about the layer. It is not one of the checks counted in the summary above it.

Whether the host can be observed at all is asked on the host, once, with
`test/tools/have-cuda-device.mjs` -- the same probe the gpu plans' own `skip_unless` uses. A host
without a CUDA device is not swept: the line reads `state=not-applicable` with the probe's own
sentence (no driver, no visible device, and a device held by another process are different answers and
are kept apart), nothing is compared with the recorded set, and nothing from the layer reaches the
exit code. There is no switch for this: a caller that could declare the host's hardware would be a
second place where one fact is recorded.

A card is shared hardware, so "the device is there" is not enough to read a gpu case: another
process holding memory on that card, or running kernels on it, makes what a case on it states a
reading of the machine as well as of the code -- the same reason a timing taken on a loaded host is
not a timing. So before sweeping, the host prints one more line, the window the sweep is about to run
in, judged by the same `loadClassOf` the runner and the ratio gate use
(`test/tools/load-comparable.mjs --ordinals <the cards the gpu plans name>`):

```
check=gpu-plans-comparability {"comparable":false,"reason":"device busy",...} ordinals=0
```

The cards are the ones `test/plans/gpu` names in `--devices` -- a card this run never touched being
busy says nothing about its reading. What that verdict speaks about is **time**, not truth: a window
with a co-tenant makes a *timing* from it unreadable, and a functional assertion that failed in it
failed just the same. So the line is printed beside the reading, and the ratchet below judges every
functional failure in every window. Two things are kept apart because they are different claims:

* a case the machine **refused** -- CUDA out of memory, the device not there, the driver saying the
  resource is busy (the host's refusal table: `RuntimeDiag::DeviceUnavailable`, `cudaError*`,
  `CUDA_ERROR_*`, "out of memory", "insufficient memory", "device busy") -- did not run. It is
  neither red nor green: it is out of the red set, printed as `check=gpu-plans-refused [name|原句]`,
  named in the row's excerpt with the driver's own words, and it never reaches the ratchet or the
  exit code. A refusal is a claim about the machine and gets rerun; a red is a claim about the code
  and gets fixed;
* everything else that failed is red, in a quiet window and a busy one. That is what keeps the layer
  from becoming "never judged" on a host that always has co-tenants.

A window this code cannot read (no `nvidia-smi`, no load figure) is "not read", never "idle": the same
rule as elsewhere -- a host the tools cannot read must not silently excuse the reds it reports.

A report-only reading with no ratchet is a list nobody has to act on, so the red set is compared with
`internal/tools/gpu-plans.exceptions.txt` (one case name per line, `#` for provenance). A red the file
records is a known red: printed, and it decides nothing -- a bit-exactness assertion that moves with
the driver or a co-tenant must not block a merge. A red the file does not record, or a reading that
named only part of its reds, makes the run exit `5`, because that is news and news is what a gate is
for. A recorded name that is no longer red is accepted as it is, and the run says the file can be
trimmed, so a fix never waits for the bookkeeping.

None of this stands in for the fix: it makes a red gpu case visible and the next one visible without a
person watching, and it repairs nothing. The layer is guarded when the file is empty because the cases
were fixed, not because the reading is loud.

Examples:

```powershell
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree>
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Plan smoke,test/plans/feat -Jobs 8
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Plan test/plans/feat/compile/transforms.plan.toml -Tier fast -Jobs 4 -NoBuild
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Check all
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Clean
```

The header of the script states the rest as rules: the staging push, what the `-NoBuild` guard
compares and why content rather than a commit, how a checker stage reports, why the plan's stderr is
folded into its stdout, and the exact shape of the panel's state files.

## Cleaning up: the record, not the guess

Twice today a cleanup deleted something that had a user, and both times the criterion was the same
sentence — *it looks like nobody is using it*:

* a lane checkout still waiting for CI, deleted because `ahead==0 && status clean` cannot tell
  "pushed and finished" from "pushed and working";
* the shared staging bare `~/camel-work/Camel.git`, deleted by a lane clearing a temporary checkout.
  Every lane pushes through that repository, and it looks exactly like a directory nobody owns.

So rule 12 is not a convention here, it is a mechanism:

| Where | What |
|---|---|
| root | `~/camel-work/tmp` — the only place a run may put a temporary checkout, replay tree or sandbox |
| one run | `~/camel-work/tmp/<lane>-<time>/` |
| record | `~/camel-work/manifests/<lane>-<time>.tsv` — **outside** the root, because clearing the root must not delete the record the clear is judged by |
| checkouts | `~/camel-work/<name>` — the persistent per-worktree cache, which cannot live under the root because its build directory is reused across runs. Its creation record is `~/camel-work/.records/<name>`, written by the run that creates or takes over it. |

`camel-cleanup.sh` is the only door a run's own temporaries may go out through, and it refuses
everything else by construction:

```bash
# a run creates and records
run=$(bash internal/tools/camel-cleanup.sh init my-lane --purpose "replay of a gate" \
        | awk -F'\t' '$1=="runId"{print $2}')
bash internal/tools/camel-cleanup.sh add "$run" ~/camel-work/tmp/$run/replay --kind replay-tree

# a cleanup removes, and only this
bash internal/tools/camel-cleanup.sh rm ~/camel-work/tmp/$run/replay
bash internal/tools/camel-cleanup.sh prune "$run"          # every recorded path, then the run dir if empty
```

`rm` resolves `..`, an absolute spelling and every symlink to a real path **before** comparing, so
`tmp/x/../../Camel.git` is judged as the path it is (outside the root, refused, printed) and not as a
string that starts with the root. A path that is under the root but in no manifest is refused too:
being under the root is not being mine. The manifest stays after a prune — it is the evidence.

The host sweep applies the same idea to the persistent checkouts: it removes one only when
`~/camel-work/.records/<name>` exists, on top of the three liveness readings it already took (a free
per-checkout lock, no process inside, nothing written in ten minutes). A checkout with no record is
named and left, and `-Clean` is the explicit way to reclaim it.

"No process inside" is one snapshot of `/proc` per sweep — one `ls -l /proc/*/cwd /proc/*/exe`, which
is 3544 links in 88 ms on the build host — not two `readlink` forks per host process per candidate
directory. The old shape made one candidate cost the host's process count times two forks: 7.0 s per
candidate and 290 s for a forty-candidate sweep, rising with every process anyone else
started, and stale enough by the last candidate that the reading was minutes old. The snapshot is
taken at the first candidate that needs it; a sweep whose process table cannot be read at all keeps
every checkout and says so, rather than reading "I could not look" as "nothing is using it". What
keeps a run that entered a checkout after the snapshot is not the reading but the per-checkout lock,
which the removal takes again.

### Moving cold data to the mechanical disk

The home disk holds old packed readings (`.readings/<run>.tar.gz`) and old run temporary items
(`.tmp/<name>`); the cold ones go to a directory on the mechanical disk, named by the machine-local
setting `coldMoveTarget` and never by a value in this repository. `scripts/host-cleanup-list.sh`
takes no pattern: a written list is judged whole before anything is touched, and only a packed
reading or a run temp item may be on a move list -- not a build slot, a compiler cache, a checkout,
an install, a `*.size` record, the shared `camel-reading-fetch` scratch, or a line with another
line inside it.

`--candidates` selects what the cold rule names and only prints (with `--out`, writes) the explicit
paths: a top-level regular `*.tar.gz` under `.readings` at least three days old; our own top-level
`.tmp` item whose newest file is at least three days old and that no process holds or is working in.
The scan moves nothing and refuses to overwrite an existing list. A move (`--move --target DIR`)
copies one item at a time to the target, verifies the copy against the source (a file by its size
and SHA-256; a directory by entry count and a manifest of names, kinds, link targets and file sizes
and hashes -- a directory's own inode size is not content), renames the original aside, puts a
symlink in its place and removes the original; a rerun finishes an interrupted step, an item already
a link to its target is skipped, and every step is recorded in `<list>.moved.tsv`. A size, hash or
entry-count mismatch removes the copy and keeps the original.

The move is entered from the gate as an action of its own (like `-CleanupOnly`): it builds and
measures nothing.

| Switch | What it does |
|---|---|
| `-HostCleanupCandidates <host file>` | Scan for the cold-rule candidates and write them as an explicit list. Nothing is moved. |
| `-HostCleanupList <host file>` | Judge and list one written list. Nothing is moved (the default; a list never moves on its own). |
| `-HostCleanupList <host file> -HostCleanupMove` | Move exactly that list into `coldMoveTarget`. Refused (exit 2) when the setting is empty. |

The readers follow a moved pack's link: `-FetchFile -FromThisRun`, the red-text gatherer and the
bound reading fetch read `[ -f "$pkg" ]` through the symlink, and none of them writes or removes
through a symlinked `.tmp` or `.tmp/camel-reading-fetch` (the scratch extraction refuses, and the
cleanup removes nothing when either parent is a link). The readings cap does not count moved packs
against its cap and reports their count and size on a line of its own; `reclaim_readings` never
judges or removes them. `host-slots.sh usage` counts a moved pack or run temp item as `cold_MB`, not
in `readings_MB` or `tmp_MB`, and the oversight band shows it as `冷存`; it measures those links and
the `.tmp` items still on the home disk now, rather than reading the size record beside them (a run
fills a temporary item after its record is written, and a move does not refresh it). A host with the
old `host-slots.sh` installed reports no `cold_MB`; run `camel-run.sh install` from the merged tip to
refresh it.

## The host's slots: four for builds, five for tests

`camel-remote.ps1` takes the slots, and `internal/tools/host-slots.sh status` says who holds them. A
build takes one of four slots and a plan run one of five and keeps it until it ends; a slot is a plain file under `$CAMEL_SLOT_DIR`
(`$HOME/camel-slots`) held with `flock`, so the kernel releases it when the last process holding the
descriptor dies -- a killed run gives its slot back with no lease, no expiry and no reaper. There is no
daemon, and nothing to recover after a crash.

Slot 0 of each kind is kept for the work that must not wait behind a lane: the merge seat, a
promotion, a bisect step, a revert. Those ask for it with `-Reserved`;
a lane asks without and is offered the other slots only, so a lane run can never sit in front of the
work everyone else waits on. When every slot a caller may take is held, the caller waits, first come
first served, and is served when one is let go.

`camel-remote.ps1` holds a build slot before the build and a test slot before the plan. The plan's
cases are children of that one command and take nothing of their own. `CAMEL_SLOT_KIND`,
`CAMEL_SLOT_INDEX` and `CAMEL_SLOT_FD` say "this run is in a slot" to everything below it, and
`scripts/host-slots-guard.sh` is what a stage calls first: a build or a plan of a tree under
`$HOME/camel-work` that is not inside a slot is refused (exit 3, with the sentence that says to start
it through the pump), while anything outside those trees is left alone -- a guard that refused work it
does not own would be an accident, not a policy.

Widths are the slot's decision and nothing else's. A plan runs `-Jobs` cases at once from its first
case to its last (the host prints `HOST_JOBS=`, the request, at most 8, or 16 for a promotion), a build runs at the width it
was handed (printed as `HOST_BUILD_JOBS=`, which is `CMAKE_BUILD_PARALLEL_LEVEL`), and no stage grows
or shrinks on the way. The partial widths are gone with the queue: there is no width to grow from, and
nothing per case to wait for.

The one wait a run has is its own checkout, which two runs on one worktree cannot share. Without
`-QueueOnTreeLock` a held checkout stops the run at once; with it the run waits `-SlotWaitSeconds`
(300) for it and then gives up. Either way a run that did not start is `state=noslot`, which names
what the host could not take and, when it is known, the run holding it -- nothing was measured, so it
is neither a red nor a pass. `-SlotWaitSeconds` is a number and not a switch because the one case worth
measuring on purpose is the refusal.

Reading the slots: `host-slots.sh status` prints, per kind, what is held and by whom -- `index pid(s)
command` per held slot -- and a run prints `HOST_SLOTS_HELD=<build>/<test>` for the slots it holds,
`none` for a kind it does not. `camel-run.sh install` puts `camel-run` and `host-slots.sh` in
`~/camel-work/bin` together, from one commit; every run on the host uses that installed copy, and a
tree whose copy differs is told to install from the tip (the oversight plugin's `tool-version-skew`).
## `camel-build.ps1`

One build at a time on this workstation, under a machine-wide lock, because several worktrees building
at once is every core compiling for ten minutes and a machine that takes the load badly. The lock is
held only by builds; a test may overlap one.

| Parameter | Meaning |
|---|---|
| `-Path <worktree>` | Required. What to build. |
| `-Parallel <n>` | Compiler processes. Default 16 of the machine's logical cores. |
| `-Config Release\|Debug` | Which build. Both take the same lock. |
| `-Check <seconds>` | Do not build; hold the lock for that many seconds. A way to watch the queue, not a check. |
| `-StateDir <dir>`, `-LocalConfig <file>` | Override the settings file. |

Exit code: the build's own; `3` when the lock was not obtained in four hours; `2` when the path is not
a Camel worktree.

## `camel-test.ps1`

One plan run at a time, under a lock of its own, so a plan is not measured while five other worktrees
are measuring theirs. It runs the plans in the order given and reports the first non-zero exit code.

| Parameter | Meaning |
|---|---|
| `-Path <worktree>` | Required. |
| `-Plan <target>[,...]` | Required. One or more plan targets. |
| `-Jobs <n>` | Parallel width. Default 8. |
| `-Tier <name>` | The runner's tier. |
| `-TimeoutMinutes <n>` | How long to wait for the lock. Default 120. |
| `-StateDir <dir>`, `-LocalConfig <file>` | Override the settings file. |

Exit code: the last non-zero plan's, or 0.

## `watch-fsh-dev.ps1`

Reads `origin`'s `fsh-dev` ref every `-IntervalSeconds` (default 60), exits 0 and prints the new commits
when it moves, and exits 3 when `-Hours` (default 8) is reached with the branch unchanged. A missing
baseline (the remote was unreachable when it started) is exit 2. `-Repo` or the settings file's
`watchRepo` names the checkout it reads.

## The panel's files

`build-state.json`, `test-state.json` and `run-registry.jsonl`, all in `stateDir`:

- the two state files hold one holder each plus a short `recent` list, and every write is a
  read-modify-write under a named mutex (`Global\CamelBuildState`, `Global\CamelTestState`) so a local
  helper and a host run cannot lose each other's update;
- a host run's holder carries `remote`, the host alias, which is how the panel tells a host run from a
  local one;
- `run-registry.jsonl` is one compact JSON line per run snapshot, keyed by `runId`, so several
  concurrent host runs are a list instead of one overwritten slot;
- a row whose process is gone is closed by the next `camel-remote` start or `-Cancel`: a finishing
  snapshot with `phase=abandoned`, `state=abandoned` and `finishedAt` is appended, so the panel and
  the status page stop listing it as `starting` at their next read instead of waiting twenty minutes
  for their age window to drop it. `camel-oversight` also stops counting a row as running as soon as
  its pid is gone (the age window remains for a row whose pid is absent or was reused);
- a host run's line carries the width it actually ran at: `jobs` (the plan, printed by the host as
  `HOST_JOBS=`, the request, at most 8, or 16 for a promotion), `buildJobs` (`HOST_BUILD_JOBS=`, the width the build slot
  handed the build) and `jobsRequested` (what `-Jobs` said on the command line). They are separate
  because they are separate facts: the plan runs at its width from the first case to the last, and the
  build runs at its own fixed width. A `buildJobs` that disagrees with `jobsRequested` is a lane that
  named `-BuildJobs`, not a typo. A convention ("load is high, lower `-Jobs` by hand") is not a
  mechanism: it is forgotten exactly when it matters.
- all three are advisory: a locked or unwritable file never fails a build or a plan. The write is
  `camel-gate-state.ps1#Publish-CamelGateState`: one atomic rename over the old document, a short
  retry while a reader has the file open, and then a warning and a dropped update — never an
  exception, and never the run's exit code. `camel-build.ps1` and `camel-test.ps1` used to write
  through `Move-Item -Force`, which threw ERROR_ALREADY_EXISTS from a progress line
  after `cmake --build` had finished and reported a completed build as exit 1.
- a run's line carries the slots as the run read them on the host: `slots` (`<build>/<test>`, the
  indexes it holds, `none` for a kind it does not — printed by the host as `HOST_SLOTS_HELD=`) and
  `slotsInUse` (how many runs of its kind held a slot at the last report, `HOST_SLOTS held=N`). The
  host reports the slots every 10 s whether or not the work prints anything, and a row written for
  that report also carries `stageSeconds`, the time the current stage has been running: a heartbeat
  whose only new value is `updatedAt` says the writer is alive, not that the run is doing anything. A
  row whose host never reported them, or a local run that holds no host slot, has **no** `slots` key
  at all — absent means "not reported", and is never written as `0`, because zero reads as "no slot
  is held" and would invite a run the host cannot admit.
- `queuedAt` is the moment the run started waiting for admission, and `queuedAtKind` names the gate
  it waited on: `slot` for a host run (one wait, the slot of its kind) and `local` for a local
  helper's machine-wide mutex. **A row without `queuedAtKind` is a transition-period row and may only
  be read as `slot`; every row written from now on says which gate it was.** That sentence is the
  reading rule, not a remark: the default is right for the old rows by accident (they were all slot
  waits), and a default that happens to be right is the kind of inference a reader stops checking.
  One field is not asked to mean two things across one file.
- the local helpers (`camel-build.ps1`, `camel-test.ps1`) write the registry too, so a local run is
  not a run the panel cannot see. Their rows have no `slots`: the slots are the build host's, and a
  local run holds none of them.
- `run-registry.ps1` is the one writer of that file; all three callers use it, because a second copy
  of the append-and-compact rule is how two writers end up disagreeing about one file.
## The two DSH plugins

Two directories here are loaded as plugins by the agent runtime rather than run as scripts. Their
source lives here so what they compute is reviewable, and the profile links to these directories
rather than holding copies:

| Directory | What it computes | Who reads it |
|---|---|---|
| `camel-lanes/` | the lane table's gates, plus `GET /camel/state` and `POST /camel/say` | every step of a coordinating session |
| `camel-oversight/` | the decision-maker channel, the watch over the coordinator, and the band above its composer | the coordinator session and the owner |

```powershell
$base = "$env:USERPROFILE\.dsh\profiles\web\node_modules\@local"
New-Item -ItemType Junction -Path "$base\camel-lanes" -Target "<repo>\internal\tools\camel-lanes"
```

`camel-oversight` is linked to a checkout of its own that tracks `origin/develop`, not to a lane's working tree; [its README](camel-oversight/README.md) says how, and how it reloads.

`camel-lanes` reads the same three files this document describes, and takes their directory from
`camel-gate.local.json`'s `stateDir` rather than holding a second copy of that decision -- two
readers naming different directories is indistinguishable from an idle machine.

`run-registry.jsonl` is the one that carries concurrent runs, one line per snapshot keyed by
`runId`. The two state files are a single slot each, so a reader of only those sees one
run where there are three.
## A new worktree needs its own settings file and its own hooks

Two git-ignored things `git worktree add` copies neither of, and the second one fails in silence.

**The settings file.** `camel-gate.local.json` is git-ignored, so a run in the new tree stops with
exit 2 **before** it transfers anything -- it never reaches the host, so nothing is queued and no
slot is taken. That failure looks like a lane that has not started, which is what three lanes looked
until one of them said so.

**The hooks directory.** `core.hooksPath` is `.husky/_`, a path **relative to the worktree that is
pushing**, so every worktree needs its own `.husky/_` and only the tree husky last ran in has one.
Git treats a hooks directory it cannot find as "there are no hooks", not as an error: the push
succeeds and the develop lock, the arrival shape, the merge record and the process-trace check all
run against nothing. Nothing is printed, which is how a whole evening of pushes went out unguarded
without anyone noticing.

Both are one step with the script, which is why it exists:

```powershell
pwsh -NoProfile -File internal/tools/new-worktree.ps1 `
  -Path D:\Projects\Camel-wt\<name> -Branch <branch> [-Base origin/develop]
```

It fetches first (a cached `origin/develop` is a tree behind the tip before it exists), adds the
worktree, copies the settings file, runs husky, and then refuses to call the tree ready until the
guard answers with the checker's own reading. `-VerifyOnly -Path <tree>` asks that last question
about an existing tree and creates nothing.

**A pool instead of a tree per task.** Worktrees are made once, named by slot, and handed from lane to
lane, so the git-ignored build outputs stay and the next build is incremental; a tree per task fills
the disk and pays a full checkout and a full build every time.

```powershell
pwsh -NoProfile -File internal/tools/new-worktree.ps1 -Pool D:\Projects\Camel-wt          # list: free = detached and clean
pwsh -NoProfile -File internal/tools/new-worktree.ps1 -Reuse <slot> -Branch <branch> [-Base origin/develop]   # take
pwsh -NoProfile -File internal/tools/new-worktree.ps1 -Release <slot>                      # give back after the merge
```

`-Reuse` and `-Release` refuse a slot with a tracked change or an untracked file that is not ignored and
change nothing. A take fetches, runs `git switch -C <branch> <base>` and `git clean -fd` (never `-x`),
copies the settings file and reads the push guard, with the same functions the add path uses; a release
detaches at `-Integration` (default `origin/integration`). The branch is deleted by whoever merged it.

If a tree was made some other way, the steps are still just these:

```powershell
git -C D:\Projects\Camel fetch origin --prune
git -C D:\Projects\Camel worktree add D:\Projects\Camel-wt\<name> -b <branch> origin/develop
Copy-Item D:\Projects\Camel\internal\tools\camel-gate.local.json `
          D:\Projects\Camel-wt\<name>\internal\tools\camel-gate.local.json
cd D:\Projects\Camel-wt\<name> ; npx husky
```

and the reading that says the last step worked is not "the directory is there":

```powershell
git -C D:\Projects\Camel-wt\<name> hook run pre-push     # must not say "cannot find a hook named pre-push"
```

`push-hooks-guard.ps1` is what turns that into a refusal at the push itself, and
`new-worktree.ps1 -VerifyOnly` is the same question asked by hand. The push cannot be guarded
where the hooks were never installed, and a `.husky/_` sitting in a tree proves nothing on its own:
what it delegates to is read by position, so the reading is the hook's output and not the path.

## `patches/`：装/更新被补丁的第三方包后要重打

`camel-oversight` 与 DSH 的 `dsh-git-panel` 都住在 profile 的 `node_modules` 里，而 `dsh-git-panel`
每次读主检出的改动都跑 `git status --porcelain=v1 -z --untracked-files=all`。`git status` 默认刷新
索引、拿 `index.lock`，于是它会把一次正在进行的合并挡成 `fatal: Unable to write index`。
`internal/tools/patches/dsh-git-panel-optional-locks.patch` 给它的 `runner.run` 选项加上
`GIT_OPTIONAL_LOCKS: "0"`。

**装过或更新过 `dsh-git-panel` 之后要重打这个补丁**，否则 `index.lock` 会悄悄回来。重打是一次性的：

```
git -C C:\Users\<你>\.dsh\profiles\web\node_modules\@xbzbing\dsh-git-panel apply --unidiff-zero <patch>
```

上游还没修。
