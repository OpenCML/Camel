# Test Plan Reference

This document defines the structure and field constraints for `test/plans/**/*.plan.toml`.

## Purpose

Test plans describe how the repository test runner executes Camel cases, compares outputs, and records regressions.

- runner entry: `node scripts/test.js`
- executor: `node test/tools/run-tests.mjs`
- plan file suffix: `.plan.toml`
- case root: `test/cases/`
- shared variable templates: `test/vars.toml`

When adding a new feature or test case, manually run the case from the command line first, inspect the raw execution flow and stdout/stderr, then write the plan assertions that lock in the intended behavior.

## Five Kinds Of Plan

A test answers one of five questions, and the answer decides where it lives, which machine reads it
and whether anything reads it automatically. The reasoning is in `docs/design/testing/README.cn.md`;
this section is the filing rules the tree is held to.

| Kind | Judges | Directory | Read by |
|---|---|---|---|
| functional | outputs, refusals and diagnostics match what the language and libraries specify | `test/plans/feat/**` | the build host: a lane reads what it touches, a promotion reads the whole layer |
| regression | one fixed defect has not come back | `test/plans/regress/**` | the build host, under the same layer rules as functional |
| performance | time, CPU, memory, scaling | `test/plans/perf/**` | only the workstation measurement line; never the build host |
| stress | the collector and the allocator hold up under a long, heavy run (soaks, forced-collection modes, large live sets) | `test/plans/stress/**` | nothing automatic: only someone who names the plan, while working on the module it presses on |
| repo-process | this repository's own processes -- its plans, its tools, its documents -- not the language | `test/plans/repo/**` | only a run that names `test/plans/repo`; no layer, no whole-tree reading and no gate phase reads it |

The rules, each one enforced where it is cheap to:

- **A verdict that depends on time is a performance test.** An entry with `kind = "benchmark"` or
  with an assertion that compares durations belongs under `perf/`. A functional or regression
  entry may carry `timeout_ms`, but only as a hang guard, generous enough not to fire when the
  host is loaded. An entry that also checks a result is two entries: the functional one keeps the
  result and has no timing verdict; the performance one is the same program with a benchmark
  entry, or with a ratio in the table the gate reads. A count (operator calls, allocated blocks, nodes executed) is the same on every machine
  and is not a performance verdict: it is judged like any other output, in `feat/` or `regress/`.
- **A stress plan is not a performance plan and not a functional gate.** It is judged like a
  functional plan (the program must print what it prints, the checks must hold), but it costs so much
  that no reading runs it: not a merge, a promotion, the build host's whole-tree reading or the
  workstation's measurement line, and `--changed` never selects it. A developer working on the
  collector or the allocator names it: `node scripts/test.js test/plans/stress/mm/gc_soak.plan.toml`.
  Each stress plan says in its header why it is not read by default. The poison sweep
  (`feat/mm/gc_poison_sweep`) is a memory-safety check, not a stress plan: it stays in `feat/`, with
  its sampled copies in the slow layer.
- **A repo-process plan checks the repository, not the language.** The gate's own scripts and tool
  self-checks (`test/plans/repo/tools/**`), the plan-inventory walk (`repo/gate/**`) and the docs
  walks (`repo/docs_links`, `repo/docs_headers`, `repo/docs_ai_reference`)
  live under `test/plans/repo/`, with their cases and fixtures beside them under `test/cases/repo/**`
  and `test/plans/repo/**`. They are not part of the language suite: `test/plans`, `all`, `npm run
  test` and every release gate layer leave them out, and a run reads them only when it names the
  directory or a plan under it. Their `tier` lines stay as written, because `--changed` still selects
  them: a `--changed` run reads the fast entries of a repo plan a change selected, and leaves its slow
  ones alone; `node scripts/test.js test/plans/repo --tier all` reads the whole repo suite.
- **`regress/` and `stress/` mirror the tree they came from.** The regression plan of
  `feat/<path>/<stem>.plan.toml` is `regress/<path>/<stem>.plan.toml`; a stress plan moved out of
  `feat/mm/gc.plan.toml` is `stress/mm/gc.plan.toml`, and one moved out of `gpu/` is under
  `stress/gpu/`. A performance entry moved out of a functional plan goes to
  `perf/<path>/<stem>.plan.toml`; a `perf/` plan that already covers the same thing takes the entry
  instead of a new file. The selftest fails a `regress/` or `stress/` directory with no counterpart.
- **The plan `id` carries the kind.** A test is named `<id>/<test>`, and `id` is the plan's
  declared `id`, else its file stem. Functional ids keep their form (`<dir>.<stem>`, unprefixed);
  a regression id is `regress.<dir>.<stem>`, a performance id `perf.<dir>.<stem>` (or
  `perf.<stem>` for a plan directly in `perf/`) and a stress id `stress.<dir>.<stem>`. Because the
  kind is in the id, the same stem in two kinds cannot give two tests one name, and a test keeps a
  readable name when it moves. A repo-process plan declares its `id` too and keeps the unprefixed
  id it had before it moved out of the language suite, so its test names do not change with the
  move; the kind is not written into a repo id, and ids are unique across the tree. Regression,
  performance, stress and repo-process plans must declare their `id`. `node test/tools/plan-kinds.mjs`
  prints the problems, and the runner self-test fails on them.
- **Selection.** `--changed` selects `regress/` exactly as it selects `feat/`: a directory rule that
  mirrors a source path into `test/plans/feat` mirrors it into `test/plans/regress` too
  (`MIRRORED_KINDS` in `test/tools/plan-kinds.mjs`). `perf/` and `stress/` stay unselectable;
  `repo/` plans are selected by the rules that name them, which use their `repo/` paths, and a
  `test/cases/repo/` directory rule mirrors a repo case back to the plan it belongs to.
- **The whole tree leaves out performance, stress and repo-process plans.** With no target, with
  `all`, or with `test/plans`, the runner reads every plan outside `test/plans/perf/`,
  `test/plans/stress/` and `test/plans/repo/`; each is read only when a target names it
  (`test/plans/perf`, `--perf`, a stress plan's path, `test/plans/repo`). The daily whole-tree
  reading, the promotion layer command and the release gate all name the tree this way, so asking
  for "everything" cannot start a timing verdict, a soak or a walk over the repository's own
  processes. `WHOLE_TREE_EXCLUDED_KINDS` in `test/tools/plan-kinds.mjs` is the one definition. To
  resume a stress plan as an automatic reading, move it back under `feat/` with its tier.
- **Moving entries.** A batch that moves entries between plans records `old name -> new name` in
  `test/selection/moved-entries.json` and is reported with
  `node scripts/check-moved-entries.mjs --before <ref> --after <ref>`: the entries the batch adds,
  removes and moves are listed by name, and a moved row whose entry differs from its source prints a
  note. The report decides nothing; the push hook prints it.

## Running The Tests

- `npm run test` runs the **fast** layer: what a developer runs after a change.
- `npm run test:all` runs everything, fast and slow (`--all --tier all`). It does **not** run the debug
  layer, which needs a Debug build.
- `npm run release-gate` runs the release evidence instead of everything: the fast layer, then the
  runnable slow plans **by explicit plan file** (never a directory, never `--tier all`), then the
  static checks. It skips the plans `agents/test.md` reserves for a milestone on a quiet machine,
  prints them by name, and refuses when asked for one; see `docs/npm-scripts.md`.
- `node scripts/test.js <plan file>` reads that plan at the layer, like a directory: `--tier` selects
  test by test whatever named the plan (a directory, a file on the command line, a change that
  edited the file). The default layer is fast, so a plan file's slow entries need `--tier slow` and
  all of its entries need `--tier all`; the layer is orthogonal to the target.
  The whole plan tree is the `all` target (`all`, `--all` or `test/plans`), and `.` is **not**
  it: the leading dots of a target are stripped, so `.` is the bare name `feat`, i.e.
  `test/plans/feat`, which holds no `smoke`. A target that is not a directory but names a plan
  may omit the suffix: `test/plans/feat/exemplars` resolves to
  `test/plans/feat/exemplars.plan.toml`, and a bare plan id such as `feat.exemplars` resolves
  the same way. A path that is neither a directory nor a plan is still an error.
- `node scripts/test.js --build debug` runs a Debug build (see "The Debug Build"); it builds
  nothing and refuses to run without a Debug binary. The entries that need one say
  `build = ["debug"]` and are skipped with that reason on any other build.
- `--build release|debug` picks the build a run addresses: `release` is `out/latest` (the
  default), `debug` is `out/debug`. `CAMEL_TEST_BUILD` sets the same thing for a shell session.
- `--camel <path>` names the install a run measures instead: the `camel` binary at that path is
  `${camel}`, the binary `preflightBuild` checks, and the root every test child reads as
  `CAMEL_HOME`. With none, the install is the `--build` one above. `CAMEL_HOME` never chooses it;
  an exported `CAMEL_HOME` is only what a program outside the runner reads to find its runtime.
- `--jobs N` sets how many tests run at once (default: the processor count). `--jobs 1` is the
  serial execution, useful to reproduce a failure or to compare output.
- `node scripts/test.js --changed` selects the plans a change touches (see "Selecting plans from
  a change").
- `node scripts/test.js --tier-report` answers what a layer's entry count is made of instead of
  running anything: the entries the plan files declare, the entries a `[[sweeps]]` entry derives
  from them, and how many sweep entries do the deriving, per layer. It starts no test and needs no
  build (`scripts/tier-report.mjs`). `--tier <name>` narrows it to one layer, `--quiet` prints the
  totals only, and a target or `--changed` beside it is refused: a query about the plan tree has no
  run to narrow. See "What A Layer's Entry Count Is Made Of".

The runner prints one line per test and, at the end, `[SUMMARY]` counts and the wall time with
the job count and layer, then the gate's split:

```
[SPLIT] build 370.0 s, test 193.3 s, total 563.3 s
```

`build` is the build's own clock, passed by the remote gate helper as
`CAMEL_GATE_BUILD_SECONDS`; a run that built nothing (`-NoBuild`, or a local plan run) prints
`build 0.0 s`. `test` is the runner's wall time, and `total` is their sum. The format and the
arithmetic are pinned by `test/tools/selftest/run.mjs`.

`scripts/gate-time-check.mjs` measures the build side on the gate host: an unchanged tree must
be a no-op (`ninja -n` builds nothing), touching one header must rebuild exactly the objects that
include it (the expected set comes from `ninja -t deps`, and the count is printed), and
`scripts/build-info.js check` must accept the install, which is the precondition of `-NoBuild`.

`node test/tools/selftest/run.mjs` checks the runner itself: the back-end matrix, the per-test
scratch directories and the run root, parallel versus serial output, the tier filter, whatever
names the plan, the risk-based sweep sample, and the `--changed` mapping (directory rule, file
rules, `ownCases`, `CAMEL_TEST_BASE`). It also walks every plan file under
`test/plans/` and fails, by name, when no case path a plan names selects it, and it checks the
suffix-less plan target.

## Layers: fast, slow, milestone And debug

`tier` puts a test in one of four layers. It may be set on the plan (the default for all its
tests) or on one `[[tests]]` entry (an override), with the values `fast`, `slow`, `milestone` and
`debug`:

- `fast` is the default layer and the one `npm run test` runs. It must stay useful for a
  developer loop: on an 8-core machine a parallel fast run is expected to finish in about two
  minutes (measured on a machine that other worktrees were using at the same time, so it
  took longer).
- `slow` is the release gate's layer: every plan file that holds a test whose own tier says `slow`,
  the performance, stress and repo plans aside. `scripts/plan-inventory.mjs#slowLayer` reads them from the
  tree, and running that script prints how many files and entries there are. The layer is started as **one command, not one plan
  after another**: `scripts/release-gate.mjs#slowArgv` is every such file, then `--tier slow --jobs N`, and
  the gate decides that `N` and hands it to the command (`8` when no flag is given,
  `scripts/release-gate.mjs#DEFAULT_JOBS`). Its `--dry-run` prints one command line per file,
  which is the display and not the command. The files are read at `--tier slow`, so only their
  slow entries run here and the fast phase keeps its own.
  **What is serial in this layer is a test, not a plan**: one whose plan or `[[tests]]` entry says
  `parallel = false` takes every slot and starts only when no other test is running
  (`test/tools/run-tests.mjs#isSerial`). Six entries in five of these files say so, for four
  reasons -- a path outside the test's own scratch that its neighbours read (`opt/pass_params`
  twice), a figure the neighbours move (`consistency/runner`, a
  sum over its own process tree; `modules/stdlib_registry`, a count that falls when the host is
  loaded), a speedup that needs more than one core (`perf/para_speedup`), and one kept for the
  layer's throughput rather than for its numbers (`mm/gc_pacing`). It is everything whose result is
  still worth having but whose cost does not belong in the developer loop, and that a shared host
  can still carry: the large front-end and debugger suites, every case that costs more than **2 s**
  of its own time (measured, never guessed -- see below), and the GPU tile plans. 2 s is the line
  because below it the case is cheaper than the bookkeeping around it, and above it a case that
  runs in every developer loop spends the loop's own budget: the fast layer's whole run is about
  220 s for about 7,300 cases, so one case over 2 s is already a percent of it.
- **What the slow layer also holds, and why.** Beyond the cases over 2 s, it holds the work that is large
  but answers a question the developer loop does not ask each time: the corpus sweeps (one case per
  file of `examples`, `exemplars`, `showcase_*`), the drivers that read the whole tree
  (`modules/stdlib_registry`), the timing readings, the entries marked `known_fail`, and the entries that
  rerun a program under `--gc-stress` or `--gc-check` -- they guard that no raw pointer is held across a
  safepoint while the collector moves objects, which only a collection-heavy run can show. A program that
  one plan runs under three or more pass chains keeps its first two in the fast layer and the rest here. The
  pack-spelling probes `probe/dpack` and `probe/dpack5` are here too: they are the only guard that the old
  pack spelling is still refused. The back-end copies of a program stay in the fast layer; which of them a
  merge runs is the runner's selection, not a layer.
- **The slow layer's only whole plan is `gpu/tiles` (103 entries, and it needs devices): it cannot
  move into the fast layer** (103 of its 104 entries are in this layer). Its entries skip when the
  cards are busy (`tiles:available()`), so
  the number that runs swings with what else is on the host -- a fast-layer green there would mean
  "the cards were free", not "the compiler is right" -- and a whole-plan run takes about 89 s, of
  which the fast layer's two minutes has none to give. One entry of it (the derived-graph
  `gpu_scope` case) is already `tier = "fast"`, because it needs the compiler and not a card.
  **The two collection plans stay in this layer, and they must be run whole every night:
  `feat/mm/gc_pacing` (15) + `feat/mm/gc_soak` (22) = 37 entries, one whole run takes 6.7 s**
  (`-Tier slow -Jobs 4`, 37 pass, 0 fail). Flipping them to `tier = "fast"` was tried and reverted,
  and the numbers say why the bookkeeping was right: the fast layer's total went 8032 -> 8069 (+37)
  but its wall went 227.5 s -> 275.3 s (**+47.8 s**), so those "6.7 s" entries cost the gate seven
  times their own time -- they are memory-bandwidth work, not CPU work, and they compete with
  everything beside them. The class also cannot be named by a rule (the runner self-test: "is a plan
  an ordinary change must not run"), and the eight cases they read mirror to the milestone
  `feat/mm/gc.plan.toml`; so the layer stays, the class stays, and nothing is renamed to route around
  either. A nightly whole run is what keeps them from being forgotten.
  **The nightly entry is one command: `node scripts/test.js test/plans --tier slow --jobs 8`.**
  There is no `nightly` script and no plan file that includes the layer (the plan format has no
  `includes`), so the command is the
  entry; paste it, do not remember it. It is **not the same selection as the gate's slow phase**,
  and the two must not be read as one: this command keeps every entry whose own tier is `slow`,
  wherever it lives in the tree, while the gate names the files and reads each at `--tier slow` -- so "the
  slow layer" is two different sets of entries, and a figure read for one is not a figure for the
  other. Measured on this host at `d7ab3a6ab` (clean): **163 entries**
  (the three whole slow plans are 140 of them; `perf/*`, `lsp`, `debugger`, `cpp`, `autodiff`,
  `random`, `frontend`, `linear/var_reference` carry the rest as single slow entries), `wall`
  131.4-160.5 s over three runs, and **it is not green**: `agree_with_fvm` fails in every run --
  three cases "does not build: clang: error: linker command failed with exit code 1"
  (`test/cases/consistency/values/max_min_special.cml`, `trans/cpp/exec/scalars.cml`,
  `compile/diag_render/runtime_regex.cml`), which is the host's C++ link, not the compiler.
  `gpu/tiles` is in it and skips what it cannot get: `skip: 19` when the cards were mostly free,
  `skip: 47` when they were not -- the same command, a different number, which is why the skip
  count is read beside the card report and never as "the GPU suite passed".
  `feat/modules/random.plan.toml`'s `keyed_random.std_cpp_agrees` is the same shape -- it compiles
  C++ like `trans/cpp`'s `agree_with_fvm` -- and it is in this layer: its own line says `slow` and
  its file is one of the named ones, so the gate runs it, and what does not run it is an ordinary
  developer run. Many entries are still `tier = "slow"` inside plans that are mostly fast, which is
  why those files are named at all: 10 in `feat/modules/autodiff`, 11 in `feat/tools/debugger`, 3
  in `feat/parse/frontend`, 6 in `feat/linear/var_reference`, 10 in `feat/trans/cpp` and 1 each in
  `feat/modules/random` and `feat/tools/lsp`, read at `1b7b986117`.
  **The layer stopped being "a few single entries" on 2026-11-24**: the first full-record inventory
  measured every case of the 2026-11-12 fast-layer run and found **261 cases over 2 s**
 (appendix B: child wall clock, because
  no record of that batch carried CPU time). **257 of them moved**, and they took the layer from
  164 declared entries to 559: 218 whole entries (396 started cases, because an entry with
  `backends` moves its back ends with it) and 17 plan files whose every case is over the line,
  which say `tier = "slow"` on the plan instead of on each entry. Four did not move, each for a
  reason written where it applies: `agree_with_fvm` (81.3 s, the slowest case in the tree) says
  `tier = "fast"` and argues it in its own comment -- it is the only test that catches a generated
  C++ program that builds and runs but prints what the interpreter does not, so it runs with the
  plan; two belong to `feat/mm/gc_root_window`, a milestone plan that had already left the fast
  layer; and `var_capture.macro_fold` no longer exists (the entry is `var_capture.default` today).
  **A moved case is still selectable, and `--tier all` is the reading that says so**: the whole
  tree at `--tier all` selects every layer but `debug`, so `node scripts/test.js test/plans/feat/gate
  --tier all` starts the slow-tier gate entries (`13/13` on 2026-11-24) and `--tier slow` starts the
  same cases alone.
- `milestone` is the layer that only runs at a milestone, on a quiet machine: the plans
  `agents/test.md` holds back (the full suite, the GC poison sweep and stress plans, the
  PyTorch comparisons and the perf/timeit plans -- the ones `scripts/plan-inventory.mjs` lists in
  `FORBIDDEN`, whose own files say `tier = "milestone"`), the copies a sweep did not sample, and
  any other test whose cost or whose measurement is a property of the machine. No ordinary run and
  no gate selects them by tier; `--tier milestone` does. A plan file that a rule names is read at
  the layer asked for like any other plan.
  **From 2026-11-05 this layer also runs on a schedule: the merge lane runs it once a day at 09:00
  Asia/Shanghai and once before every release, as
  `node scripts/test.js test/plans --tier milestone --jobs 8`.** A red in it is an ordinary red:
  it is reworked and re-gated like any other, and it gets no ledger of its own -- the reading is the
  run's `[SUMMARY]` line together with the names of the entries that failed.
- `debug` is not a layer. A test that is only meaningful with assertions compiled in -- it aborts
  on purpose, or it checks something a Release build removes -- is an ordinary entry of its layer
  that says `build = ["debug"]`: a run measuring another build skips it with the reason, and a
  Debug build run of that layer starts it. `--tier debug` is not a name the runner accepts.

A layer is defined by the rule above and not by how many tests are in it: the count moves with every
case the tree gains, so a number written here would be a claim nobody re-measures. How many tests a
run selected is what the run prints. `node scripts/test.js` ends with the runner's own count,
`[SUMMARY] total: <n>, pass: <n>, fail: <n>`, with `, skip: <n>` when a `skip_unless` precondition
held a test back, `, skipped by build: <n>` when an entry's own `build` list left this build out
(see "An entry that asserts a whole stream"), and `, known failures: <n>` when a `known_fail` mark
did; and
`npm run release-gate` prints the batch it holds back for the milestone layer as
`[gate] held by policy for the milestone layer: <n> plan files, <n> cases`, read from the same plan
files through the runner's own loader.

Every run also prints the layer twice, because the layer's size is two numbers and each was read as
the layer on its own (`3330` was quoted while a run of that layer started `3404`):

```
[tier] milestone: 27 plan file(s), 3330 declared test entries, 3404 started
```

`declared` counts the entries the plan files name for this layer; `started` counts the tests the run
launches. **Started above declared is normal**: a test that names `backends` becomes one test per
back end, and a `compare_to` companion joins the run without being declared for the layer. **Declared
above started is a defect** -- an entry the file declares for this layer that neither ran nor was
skipped appears in no summary, so the plan proves less than its file says while printing green -- and
it names the plan and fails the run. Both numbers are counted, never computed: multiplying by
`backends.length` reads `7339` for a layer that starts `3404`.

`declared` in that line means *one per entry the runner's loader returns*, and the loader returns
the copies a `[[sweeps]]` entry generates as well as the entries the files write. At `946b6f4d4`
the milestone layer's 3539 entries are 246 written entries and 3293 copies of one sweep entry --
and the same measurement read 3518 / 3272 eleven hours earlier, because the number moves with the
plans a sweep names, not with the sweep: it is a reading of a commit, never a constant.
`node scripts/test.js --tier-report --tier milestone` re-measures it and says which part is which.
The two lines answer different questions about the same total: "What A Layer's Entry Count Is Made
Of", below.

Immediately before `[SUMMARY]`, every run states the artifact its numbers belong to:

```
[provenance] tip 97fd0bf9bda2e782e8097f1f9dad6e582b7e9d5e | binary built 2026-11-01T22:40:46-05:00 | tree /home/zjwei/camel-work/h-a3 | tier fast | jobs 8
```

- **`tip` is the tested checkout's `git rev-parse HEAD`**, character for character -- never a branch
  ref (`origin/develop` names a different tree's commit, and that conflation cost a night).
- **A dirty tree has no tip**: it prints `(dirty: N files)` and no sha, because what ran is that
  commit plus edits nobody recorded, so a sha would claim a provenance that does not exist. The count
  includes untracked files: a new case or plan the commit does not carry is part of what ran.
- **`binary built` is the executable's mtime, not the build's log time.** "The build ran" is not "the
  binary is new": a failed link, a stale `out/latest` and another tree's artifacts all leave the log
  looking right. A tree with no binary (a plan of `tool = "node"` cases, an unbuilt checkout) says
  `unknown` rather than an empty field. `out/latest/build-info.json` carries the build's own stamp for
  anyone who needs to know which tree produced the binary -- the two answer different questions.

The line after `[SUMMARY]` says whether the run left anything in the tree it tested:

```
[TREE] clean: nothing appeared under the checkout during this run (git status --porcelain -u normal: 0 before, 0 after, 2392 directories watched)
```

- **The verdict is `git status --porcelain --untracked-files=normal` read twice**, once before the
  first test and once after the last, and the failure is the difference: a path that appeared during
  the run and is not ignored. Ignored is decided by `.gitignore`, not by this check, so
  `test/results` and `tmp/test` -- the two trees a run owns -- need no exception, and there is no
  list of paths that are allowed to be dirty.
- **A path the run left behind fails the run.** It is not advice: a red gate whose only defect is a
  file in the checkout is a red gate, because a tree the run made dirty is what makes the next
  `[provenance]` read `(dirty: N files)` and stop naming a commit. `camel-remote.ps1` also carries
  the untracked files to the host on every run, and `--changed` counts them as changed files.
- **Each path is printed with the tests that were running when it appeared**, which is the only part
  of the line a watcher supplies: a path the watcher did not see still fails (the attribution is a
  diagnosis, never the verdict). `--update-golden` rewrites tracked files on purpose and prints
  `[TREE] not judged: ...` rather than a green line; a `git status` that cannot be read is a failure,
  not a clean tree.
- **Paths already uncommitted when the run started are printed and are not this run's.** A lane that
  edits and then runs `--changed` before committing would otherwise red every run it makes; the line
  is printed anyway, because a file left by the run before this one has to be visible somewhere.
- **Only the outermost run judges.** A test may start a run of this runner -- `feat/tools` does: the
  layer-accounting and provenance cases drive two or three nested runs each -- and the nested window
  lies inside the outer one's, which read the tree before its first test and after its last. A nested
  run therefore reads no tree and starts no watcher; its own line reads
  `[TREE] nested: tree guard deferred to the outer run`. Judging twice gave one phenomenon two
  verdicts, and they disagreed: `test/.provenance-probe-*.tmp`, written and removed by a sibling
  test, was still there when the nested window closed (`1 path appeared ...`, red) and gone when the
  outer window closed (`appeared in the checkout and were gone again`, an annotation) -- same gate,
  one line apart. The runner marks every process it starts with `CAMEL_TREE_GUARD=nested`; an unset
  or unrecognised value means the outer run, because the failure mode of the wrong default here is a
  gate that is off and still prints.
- Where a test may write, and the fourteen files that made this line exist:
  [Test Scratch](#test-scratch).

The line after `[TREE]` says whether the run wrote into the install it measured:

```
[CACHE] clean: the install's standard-library caches are byte for byte what they were before the run (51 files under 2 __cmc__ directories, 0 changed)
```

- **The verdict is the install's `stdlib` tree read twice** -- every `__cmc__` directory under it, with the size, SHA-256 and mtime of each file -- once before the first test and once after the last, and the failure is the difference. `scripts/collect-out.js` pre-generates those containers beside the installed sources at build time and the library is installed read-only; a read hit moves neither a byte nor an mtime, so a run that only reads them stays clean, while a file that appeared, changed, went, or was rewritten with the same bytes fails the run and is named with both readings. A `__cmc__` directory that appeared or went is a change of its own. The install is shared by every case of the run, which is why the reading brackets the whole run: `prelude.cmc` written wrong once poisoned every run that read it (895).
- **A test that starts `camel` itself gives it a cache root of its own.** The runner adds `--cache-dir <scratch>` to a `camel` case that runs a program and names no cache root of its own, so a direct case writes inside the test's scratch tree. A node script, an embedded host, or a `check`/`inspect` subcommand the runner hands no cache root must pass one itself: a `camel` started without `--cache-dir` writes the container beside the source it compiled, which for the standard library is the install every later case reads. `[CACHE]` is the gate that sees such a write: the run is red, the changed file is named, and the writer is found by the file's mtime against `test_timings`.
- **An install with no `stdlib` directory is not judged, not clean.** The runner's own self-tests start a stand-in install (`bin/camel` only) whose plans never compile a library; the line reads `[CACHE] not judged: ...` for it. An install whose caches cannot be read at all is a failure, not a clean reading.
- **Only the outermost run judges**, on the same mark as the tree guard: the runner sets `CAMEL_TREE_GUARD=nested` for every process it starts, and a nested run prints `[CACHE] nested: install cache guard deferred to the outer run` and reads no install cache. The outer run's window covers the nested one's; two verdicts on the same phenomenon disagree about a file a sibling test wrote.
- The verdict is recorded in `summary.json` as `install_cache` (every changed entry with both readings), beside `tree`. The guard is `test/tools/install-cache-guard.mjs`; its pure readings and the end-to-end run are `repo/tools/install_cache_guard` and `selfchecks.install_cache_guard`.

Rules for a new test:

- It is fast by default: do not mark a test slow to make the default set look fast.
- If it takes about five seconds or more, it **must** be marked `slow` and say in its `desc` (or
  in a comment) why the time is inherent. The same applies when a plan's tests are slow as a
  group: put `tier = "slow"` on the plan itself and say why in the plan's `desc`. A test that takes
  minutes, or whose number depends on what else the machine is doing, belongs in `milestone`
  instead.
- A test that needs another test's result (`compare_to`, `backends_agree`) is kept in the same
  layer as that test. When a layer filter would separate them, the runner keeps the reference
  too, so a selected test never fails only because its baseline was filtered out.
- A plan written before the split still works: any `tier` other than `slow` or `milestone` is the
  fast layer.
- Naming a plan **file** as the target runs all its tests, whatever `--tier` says; the layer
  still filters a directory target and the whole tree. This keeps a named slow test reachable
  without `--tier all` and keeps `--tier` meaningful for a broad run.
- A test that expects an abort states `expect_signal = "ABRT"` (the process dies of the abort, and
  there is no exit code to compare) and asserts the message, and also asserts that the "not caught"
  line is **absent**: the positive form is what makes a missing guard a failure instead of a pass.
  Such an entry also says `build = ["debug"]`, because the guard it reads is compiled out of a
  Release build.

## The Debug Build

A Release build compiles the debug assertions out (`NDEBUG`), so a test that relies on one can
only run against a Debug build. The two builds are kept in separate trees:

| Build | `--build` | Artifacts | Binary marker |
|-------|-----------|-----------|---------------|
| Release | `release` (default) | `out/latest` | `(Build <footprint>)` |
| Debug | `debug` | `out/debug` | `(Debug <footprint>)` |

`npm run debug` builds Debug and `scripts/collect-out.js debug` collects it to `out/debug`; the
runner never reads `out/latest` for a debug run and never silently falls back. Before a run it
checks that the binary exists and that `camel --version` says `(Debug ...)`, and exits 2 with
both the path it wanted and the build command when either check fails.

An entry that relies on an assertion -- it aborts on purpose, or it checks something a Release
build removes -- says which build it is worth running on, in the field every build requirement is
written in (see "The builds an entry is worth running on"):

```toml
# test/plans/feat/mm/blocks.plan.toml
[[tests]]
name = "blocks.view_escape_aborts"
build = ["debug"]
```

It stays an ordinary entry of its ordinary layer: a Release run of that layer reaches it and
**skips it with the reason**, and a Debug build run starts it.

```text
[SKIP] blocks.view_escape_aborts  build: this entry declares build = [debug]; this build is Release
```

```powershell
npm run debug
node scripts/test.js --build debug test\plans\feat\mm\blocks.plan.toml  # one plan's entries of the default layer
```

There is no debug layer and no `--tier debug`: the build an entry needs is a property of the
entry, and the layer that selects it is its tier like every other entry's. Each test's timeout is
multiplied by four on the Debug build, because unoptimised code runs the same loops tens of times
slower; a test that exceeds that is still a failure, not a slow machine.

### An entry that needs a Profile build: `build = ["profile"]`

Some cases read output only a Profile build produces -- the profiler's own counters, the cost
probes. On a Release build they cannot pass, and they cannot honestly be called red either: the
build under them lacks the instrumentation the case reads. The plan that holds them says which
build they need, once for all of its entries:

```toml
# test/plans/feat/runtime/cost_probes_profile.plan.toml
build = ["profile"]

[[tests]]
name = "cost_probes.commit_counts_all_asks_the_whole_program"
kind = "behavior"
case = "test/cases/runtime/commit_check/all_graphs.cml"
```

Every entry of that plan is then **skipped with the reason**, on every layer and every run that is
not the Profile build:

```text
[SKIP] cost_probes.commit_counts_all_asks_the_whole_program  build: the plan declares build = [profile]; this build is Release
```

and it runs when the run measures that build:

```powershell
node scripts/test.js --build profile test\plans\feat\runtime\cost_probes_profile.plan.toml
```

The question the field asks is *which build the binary under the run is*, not where it was built or
what the caller passed: the runner reads the measured binary's `--version` once per run and takes
the build word from it -- `(Build <footprint>)` for Release, `(Profile <footprint>)` when the
profile counters are compiled in, `(Debug <footprint>)` for a Debug build. A build's own statement
cannot go stale the way a directory or an option can: `--build profile` builds RelWithDebInfo into
`out/latest`, the same directory a Release build lands in, so neither the path nor `--build` tells
the two apart.

Where every entry of a plan reads that instrumentation, write the field once for the plan, as here;
where one entry of a plan does, write it on that entry (the next section gives the order the two are
read in). A `skip_unless` probe is not the way to ask this: it asks the same question once per case
and answers it differently when one probe is mistyped.

### An entry that asserts a whole stream: `build = [...]`

A second question about the build has the opposite shape. Some entries compare a whole stream --
`expect_stdout_exact`, or a `verify_script` that asserts `stderr === ''`, a line count, or every
line -- and a Profile build prints its **readings** on stderr: `[camel] live-version-holders`,
`[prl-join] join_wait_ns=...`, `[prl] threads=...`, the work pool's `WORK_POOL_STATS ...` line (a
`std::prl` run with `gc_stats=1`), and the exit report's `[camel] spaces:` /
`blocks-at-peak:` lines. On such a build one of those entries is red for a line the build printed,
not for anything the program did. The entry says which builds its assertion is meaningful on:

```toml
[[tests]]
name = "warnings_none_stderr_empty"
kind = "behavior"
case = "test/cases/compile/diag_json/warnings_none_stderr_empty.cml"
build = ["release"]
```

and it is skipped, with the reason, on every other build:

```text
[SKIP] warnings_none_stderr_empty                    build
build: this entry declares build = [release]; this build is Profile
```

The list holds the build names the runner knows -- `release`, `profile`, `debug` -- and nothing
else: a name outside them is a plan error, not a list that matches nothing. The reason it is a
*list* and not a boolean is that the question is "which builds is this reading meaningful on", and
an entry whose assertion survives one instrumented build but not another has to be able to say so.

The field may be written on an entry, in `[defaults]`, or at the top of the plan file; the most
specific one wins. A plan-level `build` covers every entry of the file, and an entry that writes its
own list overrides it:

```toml
# every entry of this file is a whole-stderr assertion
build = ["release"]

[[tests]]
name = "one_exception"
case = "test/cases/compile/one_exception.cml"
build = ["release", "profile"]   # this one reads only the program's own diagnostics
```

The build is read from the measured binary's `--version`, once per run, not from `--build` and not
from the install directory (see above).

**What this field is not for.** It does not mean "skip this test on the build where it fails". An
entry whose assertion is wrong on one build is a defect or a `known_fail`, not a `build` list; the
list is for an assertion that is *meaningful* on one build and silent on another. It is also the
only field that answers which build an entry is for: saying it anywhere else is the same statement
written twice, and a tree that says one thing twice is a defect of its own.

Skipped entries are counted on the summary line as their own number, beside `skip` and never inside
`pass` or `fail`:

```text
[SUMMARY] total: 6203, pass: 6101, fail: 0, skip: 102, skipped by build: 88
```

## Whole-layer GC settings

`--gc-mode counts|count` puts one collector setting in front of every ordinary case of a selected
layer, without editing a plan file. It is a switch of the runner, not a layer, a default, or a field
of a plan: nothing in `test/vars.toml`, `[defaults]`, `[[sweeps]]`, the timer or a selection
carries it, and it is never implied.

| Mode | What the runner writes | Build | What it prints |
|---|---|---|---|
| `counts` | `--gc-check counts`, merged with any existing check words | Debug only | the collector's count reports and a closing `[gc-attribution]` block |
| `count` | `--gc kind=count`, merged with any existing GC words | any | no counts reports and no attribution block |

There is no `both`: the switch takes one word, and the two words name two different things -- the
check (`counts`) and the collector (`count`). A case whose own words ask for both is run under both:
the count collector runs the check at every collection and again at the end of the run, names the
value class of each disagreement, fails the run on one, and prints how many objects it compared
when the comparison is clean (`[camel] GC counts checked: N object(s)`). The
runner refuses `both` at argv time, and `test/runner.mjs#main` refuses to combine `--gc-mode` with
the query forms `--list`, `--list-cases`, `--list-backends` and `--tier-report`.
`test/tools/run-tests.mjs` refuses it with `--list-known`, `--print-time-sensitive`,
`--selection-cases`, `--selection-empty`, `--list-cases`, `--compile-only` and `--update-golden`.
The wrapper's own `--changed` narrowing is not a query: it runs the selected cases, so
`--gc-mode --changed` is allowed.

### What is selected

The selection is taken after the tier, entry, back-end and sweep expansion. Only ordinary camel
cases are rewritten: `tool` absent or `camel`, `kind` one of `behavior`, `negative`, `positive` or
`snapshot`, no `known_fail`, no `sweep = false`, the expanded arguments contain the case path and
the first word is not an information subcommand (`docs`, `about`, `zen`, `explain`, `check`,
`inspect`) or `--version`/`--help`. Benchmarks, differential tests, non-camel tools and tests whose
subject is a GC refusal (`argProblems` on `--gc` or `--gc-check`) are left out. `--gc-stress` is
kept. The selection rule is `test/tools/gc-mode.mjs#classifyGcTest`.

Two mode conflicts are excluded and counted rather than rewritten: `count` leaves out a case that
already asks for `--gc-check counts`, and `counts` leaves out a case whose effective `kind` is
`count`. A `build = [...]` entry this build skips is counted in the header and in the attribution's
`build_skipped`, not injected: a test that did not start cannot produce a report.

### What is rewritten

`test/tools/gc-mode.mjs#rewriteGcArgs` removes every `--gc` and `--gc-check` from before the case,
merges each option's words in argv order, and writes at most one of each at the front, before the
case. Other options keep their order; the case and the pass words after it are untouched. The mode
word is written last: `count` leaves one `kind=count`, and `counts` keeps one `counts` word, adding
it at the end when the check words did not already have it. The function is idempotent: applying
it to its own output returns the same arguments. A value of another option is not read as a GC
setting, and GC words after the case are pass words rather than settings.

`-GcMode counts|count` in `internal/tools/camel-remote.ps1` forwards this switch to the plan command.
It is a setting of a plan run and needs `-Plan` or `-Changed`; the wrapper refuses it beside
`-ListKnown`, `-UpdateGolden`, `-Generate`, `-Clean`, `-Cancel`, `-CancelCheckout`, `-RunCamel`
and the bare-guard install.

### The two output blocks

At the start of the plan output, before the cases, the runner prints which entries it selected:

```text
[gc-mode] counts | selected=7912 | injected=799 | excluded=7113 (kind-count=2, tool=101, kind=29, sweep=false=4, known_fail=5, build=11, not-run=6961, unparsed=0) | build=debug
```

The numbers in parentheses are the reasons the entry was left out; every selected entry is either
injected or under one of them. `build=` is the build the binary answered with, through the same
`buildWordOf` probe the build-skip gate uses.

A `counts` reading ends beside `[SUMMARY]` with an attribution block read only from the stderr of the
cases it injected:

```text
[gc-attribution] mode=counts tests=7912 injected=799 tests_with_report=641 tests_without_report=158 reports=652 clean_reports=640 nonzero_reports=12 build_skipped=11
[gc-attribution] directory src/kernel/core/mm: tests=31 reports=34 max_premature=2 max_leak=1
[gc-attribution] site <file>:<line> directory=src/kernel/core/mm kind=7: tests=4 reports=4 max_premature=1 max_leak=0
[gc-attribution] unknown-directory: tests=0 reports=0 max_premature=0 max_leak=0
[gc-attribution] unknown-site: tests=2 reports=2 max_premature=1 max_leak=0
[gc-attribution] site-truncated-reports=0
[gc-attribution] not-observed: 158 injected test(s) printed no counts report; they are not a zero and no site or directory is claimed clean for them
```

`tests` is the selected count; `injected` is the count the switch rewrote; `tests_with_report` counts
distinct cases that printed at least one report, and `tests_without_report` is the injected minus
that, never a zero. A report is printed only after a major collection, and only in `CollectorMode::
MarkSweep`; a case that collected nothing, a case that was skipped, and every case in `count` mode
are in the unobserved set. A site line names the source file and its line, written as `<file>:<line>`
in the sample above. The site lines the collector prints are capped at 64 per report and it
prints directory totals only for a non-zero directory; `site-truncated-reports` counts reports whose
summary carries `(first mismatches listed)`. A site or directory named `unknown` is kept in its own
row: allocation from a direct `mm::autoSpace()` has no recorded site, and a directory the allocator
cannot name is not a directory with zero mismatches. Per-test report counts are the largest report
for that test and site, not a sum across a re-run; `reports` counts every report, so a retried case
appears twice there and once in `tests_with_report`.

`count` mode prints no second block: it has no counts report, and printing an empty one would read as
a clean attribution. `--gc-mode` is a reading switch only; the run's `[SUMMARY]`, `[provenance]`,
tree verdict, rosters, log directory and `summary.json` keep their shape. The closure of the block
is a reading of the existing collector output, not a new diagnostic: positive per-site allocation
counts, zero directory rows and a report from a case that never collects are not in this output and
belong to the separate Debug diagnostic question.

## Parallel Execution

Tests run in parallel by default, one per core (`--jobs N` overrides; `--jobs 1` is serial).
Every test already has its own scratch directory under the run's own root, so files do not
collide, and two runner instances can run at the same time. What must not run next to another
test is marked instead of being dropped:

- `parallel = false` on a `[[tests]]` entry, or on the plan to mark all its tests, runs that
  test alone: no other test runs while it does.
- `kind = "benchmark"` tests run alone unless they say `parallel = true`, because the machine's
  load is part of what they measure.
- `cores = N` on a `[[tests]]` entry (or in `[defaults]`, for every test of the plan) says the
  test keeps N cores busy at once -- the worker threads of a parallel scheduler, the programs a
  driver starts together. The test holds N of the run's slots, never more than `--jobs`, so
  `--jobs` and the host's tokens count cores and not tests. `${cores}` in its `args` is the number
  the entry declares, not the share it holds: a case that would otherwise take a pool of the
  machine's size keeps giving its program `--threads ${cores}` even under a narrower `--jobs` --
  the width decides how many tests run at once and how many slots one holds, `min(cores, --jobs)`,
  not how many cores its program may keep busy. The runner does not count a test's threads or children: a test that keeps
  more cores busy than it declares still overloads the host. A test that runs alone
  (`parallel = false`, a benchmark) holds every slot whatever it declares.
  On a host with `taskset`, the test's process starts pinned to N cores taken from the runner's own
  cores (held until it ends, so `hardwareThreadCount()` answers N); its `[INFO]` line and
  `meta.json` carry `cores=<declared> mask=<cores the case reported>`, and a mask below the
  declaration prints a `[WARN]` line. A test that declares nothing keeps the runner's mask. The
  mask is the case's own reading -- the parallel scheduler prints it, from the affinity the process
  itself was given -- and not the cores the runner pinned it to: those are the request, and the two
  are different numbers wherever the host had fewer cores to give. Where a case reports none (a tool
  that is not the scheduler, a build that keeps no counts) the record says `mask=unknown` rather
  than borrowing the request; a case that declares more cores than it can be given is withheld as
  not comparable. `meta.json` keeps the request beside the reading: `pinned_cores` is the cores the
  runner pinned the case to (or the cores the run had, where the entry declares none), `mask_cores`
  is what the case reported -- so `pinned_cores: 8, mask_cores: null` says the case did not report
  and the request was eight.
- **The runner gives every child the threads it holds.** It writes `-t N` for the share the entry
  was given: `cores` when it declares one, otherwise the machine's processor count divided by
  `--jobs`, rounded down and at least 1 (`--jobs 1` therefore hands a case the whole machine). The
  word goes where every run setting goes, before the case file. An entry that starts with an
  information subcommand (`docs`, `about`, `zen`, `explain`, `check`, `inspect`) gets no `-t`:
  those subcommands refuse it, one as an unknown option and the other as a run setting written
  before the subcommand, so there is nowhere honest to put it. This is not a refinement of the
  rule above -- it is what makes `--jobs` mean what it says. A batch of eight tests used to be
  eight programs each starting the machine's whole pool, so the host was subscribed eight times
  over and the CPU a case was charged read as a case doing eight times the work: one timing case
  was charged 13633 ms of CPU against a 10000 ms bound and failed on the margin rule while its
  wall clock read 3088 ms, and the same case read 152 ms once each process held its own share.
  What a case is charged now is the work of the threads it was actually given.
- `threads = "machine"` says the runner writes no `-t`: the case starts the pool of the machine's
  full size. A case that compares the pool against the machine's processor count has to say this,
  or the default it reads is the runner's share and not the machine's (`modules.threads`'
  `count.default_hardware` and `count.env_ignored` say it for exactly that reason). The program's
  own default is unchanged -- asked for no `-t`, the pool still starts one worker per processor.

Use `parallel = false` only when a test shares something outside `${test_tmp}`: a compiler
cache or a build directory, a port, a global counter file. A fixed output path under `tmp/test`
is no longer a reason: it belongs in `${test_tmp}`. The examples and mnist tests used to be
marked because they wrote `tmp/examples` or shared `tmp/mnist`; both now run in parallel,
against their own `${test_tmp}`, and the marks are gone.

Two declarations are checked before the run rather than left to the scheduler:
`node test/tools/check-load-class.mjs` reports a path in `args` or `envs` that the plan does not
already hold as a file and that a second test also names, a literal port (`--port 8765`,
`port=8765`), and a fixed OS temporary path in a case. The runner's per-test CPU and wall-clock
reading (above) covers the wall-clock half of the same class: a case whose wall clock moved while
its own CPU did not was sharing the host with something. The guard says in its header what it cannot
see: a path
computed from a variable, a port a test's own client picks at run time.

The output is the serial run's output: results are printed in plan and test order, whichever
test finished first, and the exit code and failure text are the same. The run's log directory
and `summary.json` land under `test/results/log/` as before.

### What Holds a Slot, And Where The Rest Of The Time Goes

A slot is held for the test program. Everything the runner does around it is its own work on its
own thread, and none of it needs a slot: it happens with the slot already back, next to the tests
that are still running. Two of those steps are processes of their own, and each gets a width of
its own instead of a test slot:

- **A `skip_unless` precondition** is the runner asking the host a question, not the test running.
  It runs before the slot is taken, under a width of `--jobs` like the verification scripts: a
  probe that hangs for its whole `skip_unless_timeout_ms` cannot take a slot away from a test, and
  it costs one lane rather than every probe behind it. A one-wide lane was measured and rejected:
  two 120 s MNIST preconditions left 42 probe tests queued and the run's last 150 s with no slot
  held at all, because a test waits for its probe before it takes a slot.
- **A verification script** starts after the slot went back, under a width of `--jobs`: the test's
  own process is gone and its output is already checked, so the verification's node starts next to
  the next test instead of in its place.

A test marked `parallel = false` (and a benchmark, `isSerial`) is the exception: it keeps its slot
through its probe, its verification and its cleanup, because it was marked precisely because it
shares something outside its own scratch directory.

`summary.json` records where every slot went, so the next person does not have to guess.
`slot_timing` is the whole run: `child_ms_total` (children running), `slot_ms_total` (slots held),
`no_child_ms_total` (slots held with no child in them) with its distribution, and the same for
`pre_spawn_ms` (slot taken -> child created) and `post_exit_ms` (child gone -> slot released).
Each step is reported twice, because moving a step out of the slot changes the first number and
not the second: `verify_ms_total` / `verify_in_slot_ms_total` and the same pair for `probe_ms`,
`settle_ms` (resuming from the child's `close` and normalizing), `validate_ms`, `cleanup_ms`
(removing the test's scratch directory) and `verify_wait_ms_total` (the queue in front of the
verification width). `components_ms` is the partition of `no_child_ms_total` into `scratch`,
`probe`, `prep`, `spawn`, `settle`, `validate`, `verify`, `cleanup` and `tail`, so it always sums
to it. There is a one-second `timeline` of slots held and children running, a `loop_lag` block (a
timer that reports how late it fired: the runner's own thread being unavailable is what makes a
chatty child wait on a full stdout pipe), and the top contributors by name for each field — a
total without names is how the wrong thing gets optimized. `test_timings` is one record per test
with all of those intervals and its `at` marks relative to the start of the run, the plan that ran
it (`plan`, the name every record uses, and `plan_path`), and its own CPU figure -- `cpu_ms`, with
`cpu_reason` where the host read none, so the per-test cost is in the record the timing questions
are already asked of. A red row also says why it is red: `red_reason`, one of `assertion` (a check about
what the case said: a golden, a substring, a diagnostic, a verify script), `timeout` (the bound ended
it), `signal` (a signal ended it), `exit` (a check
about how the process ended: its code, or the signal the entry expected) and `runner` (the case never
started), decided where the verdict was made -- the runner knows when it ended the child itself,
which a platform also reports
as a signal -- together with `first_failure`, the first line the failure carried, verbatim. A record
written before the margin became a reading can also carry `cpu-margin` (the margin rule's own
sentence), a class this runner no longer produces. A reader
of a red table takes both from here rather than dividing a CPU figure by a timeout and calling the
quotient a diagnosis; both are null on a case that is not red, and a record written before them has
neither field. The run prints one `[SLOT]` line with the ratio and the totals. A `[PHASES]` line follows it with the slot time of the phases before and after a child and the cases each counts: pre-spawn (scratch, prep, spawn), validation, probes, and the serial cases with the time they locked the others out. A case takes no token of its own (see "The host's tokens" below), so `token take 0 per case` stands where the take once was, and the cost of the lease -- the wait for the first token, and the time and number of the helper calls -- is beside it. With a pool, the `[TOKEN]` line says what the lease held: its average and largest holding against `--jobs`, how often it grew, shrank for the share and gave back at the tail.

Each of those records also carries the case's own cost in the currency the case spends: `cpu_ms`
is the CPU time (user + system) the kernel charged this case's process tree, read by the wrapper
the runner already starts for it (`test/tools/child-cpu.mjs`, fd 3), so no extra process exists to
measure it. The descriptor the wrapper hands over is named `CAMEL_CPU_REPORT_FD`: the case reads it,
reports its own figure on it and unsets the variable, so the number arrives with the case's own
process rather than from a reader outside it. `cpu_reading` is the sentence that goes with the number: where it was read, or why this
platform has none. Three readings, kept apart on purpose, because "cheap", "nobody measured it" and
"this case did not run" are three different answers to "which cases are expensive":

- the figure, with `CPU_READING_WRAPPED` saying how it was read;
- `absent: this platform reports no per-process CPU time (there is no /proc/self/stat), and the
  runner starts no process to invent one` -- a Windows or macOS developer machine. The record never
  carries `0` here, which a reader would take as "this case is free";
- `not run: the case was skipped, so this run charged it no CPU`, for a case a `skip_unless`
  precondition held back.

The run prints one `[CPU]` line with how many cases carry a figure and what the rest say, and
`summary.json`'s `slot_timing.cpu` holds the count, the total, the distribution, the top cases by
CPU and the distinct absence sentences. The wall clock in the same record is provenance, not a
cheap stand-in for this figure: on a shared host it measures what the neighbours were doing.

Measured on the `smoke` + `feat` fast layer at `-Jobs 8` (a 32-core host shared with
other gates), eight runs before and eight after:

| per run | before | after |
|---|---|---|
| slots held with no child in them | 255-532 s, 28% of all held slot time | 51-78 s, 6.9% |
| of it: verification scripts booting node | 168-265 s (1,920 scripts, 88-145 ms each) | 0 s in the slot, 209-277 s beside it |
| of it: `skip_unless` probes | 44-304 s (75-83 tests) | 0 s in the slot, 35-46 s beside it |
| of it: everything else | 2.9-4.4 s (scratch, prep, settle, validate, cleanup, tail) | `prep` 13-17 s, `scratch` 0.7 s |
| children / plan wall | 5.64 of 8 (median) | 6.70 of 8 (median) |
| plan wall | 124.2 s (median, 114-197 s) | 124.4 s (median, 97-272 s) |

The plan wall is the one number that does not move, and the reason is in the same table: the host
runs several gates at once, and the summed child time alone varied from 648 s to 995 s between runs
of the same tests, more than the change is worth. Where the load happened to match, the wall moved:
the final gate run summed 713 s of child time against 674-721 s in three of the before runs, and took
100.0 s against their 118-128 s.

The two mechanisms the numbers rule out are worth naming: writing the log files blocks the runner's
thread for 4-6 s over the run and is charged to the slots it blocks (`log_block_ms`), not to the
hundreds of seconds above; and `validateTest`'s own JavaScript (resuming, normalizing, comparing)
is 0.7 s over the whole layer. The irreducible part of what is left is `spawn` itself: 6.6-11 ms per
test, 37-62 s of synchronous work in the runner's thread for the run.

Removing those 213-346 s from the slots does not remove them from the plan: the same work now runs
beside the tests, so the wall is bounded by the machine rather than by the eight slots. On a host
loaded by other work the plan wall moves by more than the change does — the children alone varied
from 648 s to 995 s between runs — which is why the ratio and the slot accounting, not the wall, are
the numbers this section reports.

## Runner Output

A run writes two trees inside the checkout, and neither is part of it. `test/results/log/<timestamp>_<pid>/`
is the run's record: `run.json` (what the run was), `summary.json`, `transcript.txt`, and one directory per test holding
the captured `stdout.txt`, `stderr.txt`, `output.txt`, `meta.json` and any verification output.
`tmp/test/run-<pid>` is the run's scratch root. Both are gitignored, so `git clean` does not remove
them, and both grow per run rather than per test.

`transcript.txt` is one line per verdict, plain text with no colour, in the order the run printed
them: the record that does not pass through a pipe. It closes with the run's `[SUMMARY]` line, the
text the console got minus the colour, so the file states the total its own lines were counted
under and can be checked by whoever fetches it without also being told the number. The run counts a
verdict and prints its line in one act (`printResult`), and at the end it reads the file back. When
the transcript does not hold one case line per counted verdict, the run prints

```
[PLAN ERROR] the transcript holds N case lines but the summary counted M: this run cannot be read
```

and exits **2**: `[SUMMARY] total:` is never adjusted to make the two agree, and the line printing is
never switched off. 1 is "measured, and not right"; 2 is "this run cannot be read", the code a run
already gets when its install or its selection could not be read. The reading exists because a count
and the lines it counted are two facts about one run, and on 2026-11-24 three runs of one base
printed `total: 9159` and all 9159 of their case lines while the `--list-known` block, printed in the
last loop immediately before `process.exit`, arrived with 9159, 5265 and 1239 rows. The block that
was cut is the only one printed in a single burst immediately before the exit, the run that lost the
most was the slowest, and the loss moved between two runs of one base: that is the shape of output
still queued in a process that ends before its stream drains, so the runner now flushes standard
output before it exits.

The same rule is applied to a capture that has already left the runner, where a whole block can be
lost and not only its tail: `node test/tools/transcript.mjs --check <capture.txt|->` counts the case
lines in a captured text -- a console capture, or a run's own `transcript.txt` fetched on its own --
and compares them with the `[SUMMARY] total:` line the text states,
exiting 2 when they disagree and also when the capture states no total at all -- a capture with no
summary is not a run of zero cases. The colours are stripped before counting, which is the whole
difference between 6 rows and 0 rows on a complete capture. A run that was asked for
`--list-known` carries a second per-case channel, its `{"name":...}` rows, and that channel is
counted and reported on its own, because the two fail separately: the three runs of 2026-11-24 kept
every case line and lost rows, so a single number would have said only that something disagreed.

```
$ node test/tools/transcript.mjs --check capture.txt
[PLAN ERROR] the transcript holds 1239 case rows but the summary counted 9159: this run cannot be read (its case lines are whole, so the row block was cut)
transcript: case lines: 9159 of 9159, rows: 1239 of 9159
```

The reading line is printed on success too (`-- readable`), and `rows: none in this capture` says the
run was not asked for the channel rather than that the block was cut. Exit 0 means both channels
agree with the total the capture states.

The runner bounds the record itself, at the start of every run: **`test/results/log` keeps the newest
20 run directories** (`RUN_DIRS_KEPT`, next to the policy it belongs to, in
`test/tools/runner-output.mjs`). A failing run's log is read while the run is happening and just after
it -- nothing in the repository reads an older run back, and the only reader of a run directory is the
run itself, which reads its own `transcript.txt` back before it exits -- so what ages out is the
record of a run nobody is looking at. Three directories are never removed,
whatever their age or their place in the order:

- the directory of the run doing the pruning;
- a directory whose `<pid>` is a process that is still alive: the runner's own self-test starts nested
  runs beside an outer one, and they write into the same tree;
- a directory the runner did not write, whose name is not `<timestamp>_<pid>`: it is counted and
  reported, not deleted;
- a directory whose `summary.json` records a failed test: a green run's twelve-line tail may age out,
  a red run's whole output is the record someone has to read the next morning, so the bound keeps it
  (`[RETAIN]` counts them as "kept because they recorded failures"). This is the one place where the
  bound is not about size: a directory of failures is why the tree keeps a record at all.

A failed test's log entry ends with one line naming where its whole output is,
`[INFO] full output: test/results/log/<run>/fail/<plan>/<test>/ (stdout.txt, stderr.txt, output.txt,
meta.json)`, with the path relative to the checkout so it reads the same on a build machine. What
follows in the log is at most the last twelve lines of stdout and stderr, and only with `CI` or
`CAMEL_TEST_SHOW_OUTPUT` set: it is enough to see the shape of a failure and not enough to read its
cause. Read the file.

A scratch root `tmp/test/run-<pid>` goes when its run is gone and the root has not been touched for an
hour. The runner keeps its root when a test failed precisely so that the files can be read, and that
read happens seconds after the run; an hour retires a root whose run was killed.

The run prints one `[RETAIN]` line with what the bound cost: how many run directories it examined, how
many it removed, and the entries and bytes of what went. The numbers are counted while the directories
are removed, so the receipt is the tree's own measurement. A directory that ages out is removed
recursively at the start of the next run, and the next run's line says so.

Nothing is lost with it. A run's `run.json` carries the revision it ran at, the build, the tier and
every plan it selected, and each test's `meta.json` carries `plan_path` and `case_path`; neither the
plan nor the case is copied into the record. The copy was written once per test and nothing ever read
it back -- the guards that name `test/results` skip it, and the one reader is a person looking at the
run they just made -- so a `smoke` + `feat` gate rewrote the same plan file once for every test in it.
That copy, not the output, was most of what a run directory weighed: of the 43,898 entries and
245.0 MB of a full `smoke` + `feat` fast layer run directory (measured on the integration
checkout), the copy of the plan and of the case was 11,382 files and 214.2 MB -- 87% of the bytes and
26% of the entries. What a test's record actually holds is its captured output and its `meta.json`:
the same gate run on this branch wrote 32,461 entries and 31.0 MB (112 MB of disk blocks, at 4 KB a
file), and every one of the 26,578 files in it is one the runner wrote. Twenty of those is the whole
bound, at most about 0.6 GB of content, and the `run.json` that replaced the plan copies is 11 KB.
What the tree actually settles at is smaller still, because a nested run is a run: a gate starts the
runner's self-test, which starts dozens of nested runs of its own, and their directories take places
in the window like any other. Measured right after a gate on this host: 22 run directories, 114 MB,
26,992 files, one of them the gate's own -- the newest twenty runs, which is about one gate's worth of
directories rather than twenty gates of history. The window is measured in runs, and the runs a gate
starts are most of them.

A test's record names exactly one plan, and always names it. `plan_path` is the plan that ran the
test and `plan_id` its `id`; a plan file that declares no `id` is recorded under its file name -- the
same fallback its tests already carry -- so no record has a `plan` that `JSON.stringify` dropped for
being undefined (303 of 8,932 rows of a full fast-layer run had none) and no log directory is called
`undefined`. A `[[sweeps]]` copy belongs to the sweep's plan, not to the plan it was copied from:
`plan_path` and `plan_id` are the sweep's, `sweep`, `source_plan` and `source_test` name what was
copied, and the copy's `case` (and `golden`, and `verify_script_path`) is resolved against the source
plan while the expansion still knows it. A copy whose two identity fields pointed at two different
plans was how a sweep's cost got charged to the plan it copied from.

`isRunnerOutput(path)` in the same module is also the answer to *which* trees a run writes, for
everything that walks the checkout (`test/tools/check-doc-pass-forms.mjs`, `scripts/check-doc-links.mjs`,
`scripts/headers.mjs --root`, `scripts/clean.js`). A guard that hard-codes `test/results` is one more
place a new tree has to be remembered, and the cost of remembering late is measured: the doc-form
guard spent 41.4 s in a bare walk of a 6.8 M-entry log tree against 0.42 s in a checkout that had run
the gate once -- 99.4% of its 70 s budget, which pushed a passing check past the runner's margin and
turned it red on a busy host. That tree reached 52,442 MB and 6,809,438 entries in 3,963 run
directories, and within four hours of being pruned to 20 by hand it was back to about 660 run
directories and 8.8 GB, every one of them written that morning: a bound a person applies by hand is
a bound for one afternoon.

The bound is a property, not a count of what happens to be there: `retention.policy` and
`retention.runner` (`test/plans/repo/tools/retention.plan.toml`) prune the same planted tree under two
bounds -- one that must remove and one that must not -- and then run the real runner twice into a
scratch tree, with `CAMEL_TEST_RESULTS_ROOT` and `CAMEL_TEST_RUN_DIRS_KEEP=1`, and check what survived.

`CAMEL_TEST_RUN_NAME=<name>` names the run directory (a plain name: letters, digits, `.`, `_`, `-`, starting with a letter or digit) so that a caller can read exactly that directory back whatever other runner invocations appear in the same results tree; a malformed name, or one that already names a directory, is refused with exit 2. `retention.name` checks it.

`npm run clean -- --tmp` removes both trees whole, for a checkout that wants them gone now.

## Selecting Plans From A Change

**A green `--changed` run says that the plans the selection named passed. It does not say the tree
is good, and it cannot: the selection is the thing under test as much as the change is.** When the
selection is incomplete, the run is green over a smaller question than the one it looks like it
asked, and nothing in the report is worded differently. That is not a hypothetical: on 2026-11-15 a
collection added after the entry graph returned in `lib/std/nvm/nodevm.cpp` selected
`feat/linear`, `feat/para`, `feat/trans` and `smoke`, passed them at 1356/1352, and left nine
`defun` tests red on a pushed `develop` -- eight of them killed by a signal -- because no rule tied a
scheduler file to a plan that runs a program whose function values stay alive. So when a change
touches a class of file that decides *when an object dies* (a scheduler, a collector, anything that
names a root), the plans that depend on that timing belong in the rule, and the rule is written from
the class and not from the last incident.

`node scripts/test.js --changed` takes the files that differ from the base branch (committed,
staged or not) and runs the plans they touch, so a small change does not start the whole fast
layer. The base is the merge base of `HEAD` and `origin/integration`, since work branches start from
integration and `origin/develop` trails it by many commits (taken as the base, it would select
every plan the gap touched); `origin/develop` is the base only when `origin/integration` cannot be
read. `CAMEL_TEST_BASE` overrides both for a release branch or a local comparison. The first line
of a run names the base (the ref, and the commit it resolved to).

`test/plan-selection.json` is applied to every changed file, and both kinds of rule contribute:

- **Directory rules** (`directoryRules`): a change under `modules/`, `tools/` or `test/cases/`
  selects the plan mirroring its directory. The deepest existing match wins, so
  `lib/tensor/ops/linalg_ops.cpp` selects `test/plans/feat/modules/tensor/`,
  `test/cases/compile/enum/shapes.cml` selects `test/plans/feat/compile/enum.plan.toml`, and
  `test/cases/modules/tensor/comparison.cml` selects `test/plans/feat/modules/tensor/`. This names
  the plan that mirrors the path; it cannot name a plan that lives outside that tree. Its `also`
  list adds plans that read *every* change under the directory beside the mirrored one, which is
  what a plan reading a class of files rather than a directory of them needs: the `test/cases/` rule
  carries `"also": ["feat/parse/frontend.plan.toml"]`, because the front-end AST
  snapshot hashes every `.cml` of the repository, so a case that lands unrecorded is a file that
  changed and no plan read.
- **Rules for every file of a kind** (`alsoEverywhere`): a suffix, the path prefixes and directory
  names it leaves out, and the plans it adds beside whatever the first matching rule selects. The
  `.cml` rule adds `feat/parse/frontend.plan.toml` for a `.cml` anywhere outside `internal/` and the
  directories the record skips, so a `.cml` under `benchmarks/` or `examples/` reads the AST record
  too. The same scope is `inAstScope` in `scripts/lib/reading-scope.mjs`, which
  `scripts/check-ast-hashes.mjs` counts with; `test/tools/selection-ast-scope.test.mjs` holds the two
  to one set of files.
- **File rules** (`rules`): the first matching prefix adds the plans the directory rule cannot
  reach but the same change can break. This is how `lib/tiles/**` selects the GPU plans under
  `test/plans/gpu/` (a change to the tiles C++ used to select only the CPU tiles plan),
  `lib/onnx/**` selects the exporter dumps in `feat/trans`, and `lib/tensor/**` selects
  autodiff and the operator/index semantics plans. The union of the directory match and the file
  rule is the selection; a file rule with `"self": true` selects the changed plan file itself, and
  its `"except"` list keeps the forbidden plans out (see below).

A rule entry is a path under `test/plans` (a directory or a `*.plan.toml`). Every plan follows
`--tier`, however it was selected: `--tier fast` runs a plan's fast cases and filters its slow ones,
which is what keeps the comparisons the project will not run from an ordinary change (autodiff's
PyTorch gradients, onnx's ONNX Runtime/PyTorch comparisons) out of a fast reading.

An entry may also be `{ "plan": "...", "ownCases": true }`: the plan is added only when the
changed file is one of the `case` paths that plan names. A plan that does not run the changed case
cannot be invalidated by it, so a slow plan must not ride a shared directory into an edit it never
reads. This is how a tiles case edit stops selecting the three GPU plans; the
`lib/tiles/` rule still names all three, because a change to the module can invalidate all
of them, while the case-directory rule adds each GPU plan only for the cases it runs.

The rules are checked in the other direction too: `test/tools/selftest/run.mjs` walks every
plan file under `test/plans/`, resolves the `case` paths it names the way the runner does, and
feeds each path and its directory to the same selection function `--changed` uses. A plan that no
case path selects is a plan whose cases nobody runs on the change that breaks them, and the
self-test fails by name. Only the plans the project deliberately keeps out of an ordinary change
are exempt: `perf/**`, the GC-stress/`progen` plans on the self rule's `except` list, and a
sweep-only plan (`feat/mm/gc_poison_sweep`), which has no cases of its own. The
rules that came out of that check name the plans a directory mirror cannot reach: the linear plans
that read cases under `test/cases/linear/loops/` beside the mirrored `loops.plan.toml`
(`hof_declared`, `loops_in_arms`, `loop_collect`), the
JSON cases under `test/cases/modules/std/json/` (the three
JSON plans and the std facade), the unicode-path case (`feat/modules/unicode_paths`),
`feat/consistency/print_formats`, the compiler benchmark (`feat/tools/compile_bench`), and the
progen finding cases (`progen_simplify` with `capacity`). That last rule also stops those cases
from resolving, through the generic `test/cases/` rule, to `feat/opt/progen.plan.toml`, the slow
random-program check an ordinary change must not run: a narrower directory rule for
`test/cases/opt/progen/` comes first and selects no plan for the finding directory by itself.

The graph-space gradient case in `test/cases/mm/gc/` and the formatted-print case in
`test/cases/trans/cpp/exec/` each resolve through their directory to a slow plan that does not run
them, so a narrower directory rule comes first and the file rule names the plan that does.

What a rule deliberately does **not** select, because the project forbids it on a shared host:

- `test/plans/perf/**` (benchmarks and the PyTorch showcase comparisons);
- the stress plans, `test/plans/stress/**` (the collector's soaks and forced-collection runs).

No file rule names them, and the `test/plans/` self rule excludes them: editing one of those plan
files falls back to the fast layer instead of running the plan. A change that is only relevant to
one of them (say `benchmarks/`) therefore runs the fast layer, and the report says so; the only
way to run them is to name the plan file deliberately. The ordinary opt selection still includes
`feat/opt`, but as a **directory**, so `--tier fast` runs its fast plans and filters the slow
progen plan while `--tier all` runs it.

Two rows of that list stopped matching their cost on 2026-11-25, when the milestone layer of
`feat/mm` was read case by case (`-Plan test/plans/feat/mm -Tier milestone -Jobs 8`, 4,889 cases):
`feat/mm/gc`'s 44 milestone entries cost 0.12-0.86 s each, all under the 2 s line, so its plan file
now says `tier = "fast"` and the fallback this list produces runs them; the row stays only because
`test/tools/selftest/run.mjs` names that file as its example of the class, and removing the example
is the self-test's edit, not this page's. `feat/mm/gc_elder_exhaustion` left the list outright: its
22 entries are 0.38-8.47 s, so it says `tier = "slow"`; it is a stress plan, read when a target names it.

The random-program plan `feat/opt/progen.plan.toml` is the one plan with a **door and a lock**. Its
case is the generator itself, so a change under `test/tools/progen/` -- the generator, the model,
the runner -- selects it, and nothing else does: a progen case or the plan file itself still
selects nothing, and the self-test holds both ends of that (the plan is read at the
layer asked for like every plan: its entries are slow, so a merge reads none of them and the
release gate's slow layer reads them). The reason for the door is that a check no change selects does not exist: the
classes of red that `--tier fast` hid went unseen for exactly that reason. The reason for the lock
is cost: the plan is 1,025 compiler runs (27 s of wall at `-Jobs 8`), which must not ride on an
ordinary change of that corpus.

### The cases a change selects

`--changed` no longer hands the run a list of plans. A plan is a directory of cases, so "the plan
was selected" is not a reason for a case to run: a change to one `.cml` case used to select the plan
file or directory that mirrors it, and every case of that plan ran -- a `--tier fast` gate run
included the plan's slow cases too, because a *named* plan used to run in full whatever the layer said; every plan now follows `--tier`.

`node scripts/test.js --changed --list-cases` prints the **cases** instead, one JSON row each:
`{name, plan, case, tier, cause}`. The plan list is still computed (and printed by `--changed
--list`); the case list is that list narrowed by three causes, and every case carries the one that
put it in:

- `case:<file>` -- the changed file is one of the `case` inputs a plan names (a `.cml`, a script, a
  directory of them). Only the cases that name that input are selected. This is the narrowing: a
  change to `test/cases/compile/enum/shapes.cml` selects the five `compile.enum` cases that name it,
  not the plan's cases as a whole.
- `plan:<target>` -- the changed file names the plan itself (a plan file, a golden, a rule's `also`
  entry, a file rule). Every case of that target is the reading the rule asked for, so the target is
  kept whole -- and the record says so per case, so this is a stated plan-level reading rather than
  an expansion nobody can see.
- `source:<dir>` -- a source directory mirrors the target (`src/kernel/**` -> `feat/trans`, ...).
  Without a coverage table this is the honest residue: the plan's cases, not a claim that each one
  executes the changed file. Its count is what still rides on a plan, and it is the reading the
 coverage step is meant to
  shrink.

The layer applies to every case by its own declaration, including a plan the change named: a slow
case does not run in the fast gate because its plan was selected. `--tier slow`/`all` select the
same way at those layers, and the daily layer runs what the gate leaves out.

The run executes exactly that list. `--changed` writes it beside the run and passes
`--selection-cases <file>`; `test/tools/run-tests.mjs` keeps only the named cases of the plans it
was given, and refuses (exit 2) a name it would not start, because a stale record must not become a
run that quietly proves less than the record says.

The record the run reads is computed for that run's **targets**: `--targets <list>` names the plans
the run starts, and the case list is computed over those, so a plan the change selected but the run
does not start contributes no case. `--changed` passes its own target list, which is why the record
it hands over is a description of the run and not a second selection. The narrowing lives where the
record is computed, not in the runner: a record and a target list that disagree are two different
selections, and only the one the run executes can be a reading of the run. `--selection-cases`
remains what it is -- a guard against a record from somewhere else, whose refusal is exit 2 and one
`[PLAN ERROR]` line.

The record must also describe the run that reads it. A `--changed` record narrows the run it was
computed for, and that is what a change selection is; a record whose `plans` name another target set
was computed for another run, and a change's case list handed to a layer run is not a narrow layer,
it is a run that starts a subset while printing the layer's name. Every reading a gate takes (exit 0,
a `[SUMMARY]` with no failure) would read the same as a complete layer. So such a record is refused
with exit 2 and the two numbers that make the difference visible: `the selection covers N of M cases
in this layer; a layer run cannot sign for the layer if the record narrows it`. A whole-tree run is
the floor under the rule: a record that covers fewer of its cases than the layer holds is a change's
list whatever its `plans` say. `M` is the layer's own count, read through the same loader a run uses,
so it is the number `scripts/tier-report.mjs --tier fast --quiet` reports for the same tree, and
`test/tools/selftest/selection-cases.mjs` fails when that number and the rows of `--list-cases` over
`test/plans` disagree: two tools that each call themselves the layer must not answer differently.

`scripts/selection-cases.mjs` is the engine and the record:

```bash
node scripts/test.js --changed --list-cases      # the cases this change selects
node scripts/selection-cases.mjs --print         # the same, with base, tree, counts and digest
node scripts/selection-cases.mjs --write /tmp/this-run.json --names   # the list a run executes
node scripts/selection-cases.mjs --verify test/selection/readings/<merge>.json   # a past change, by hand
```

A record names the base, the head, the tree the plan rules were read from, the changed files with a
digest over them, the plan-level count and the case-level count, the case list with each case's
cause, and a digest over the sorted case names. `--verify` replays the record's own file list and
compares count, digest and every cause: same input, same tree, same list, or a named difference. A
stored reading keeps a count and a digest rather than 9,000 rows, and the digest is over the same
sorted names, so the comparison is not weaker. A **run** cannot take a digest: `--selection-cases`
starts cases by name, so the list `--changed` hands to the run is written with `--names`, which keeps
the rows past the size a stored reading caps at. A record that holds only a digest is refused by the
run as a digest -- not as an empty selection, which is a different answer.

**No gate step reads a stored record.** The records kept under `test/selection/` are readings of past
changes: they say what a past tree selected, and `--verify` replays one by hand. A gate that read one
would answer with the last commit that wrote it, and the next commit that adds a case would move the
answer without touching the gate -- so a gate computes its record on the spot, every time, and
`test/tools/selftest/selection-cases.mjs` fails if a surface a gate runs (a plan, `scripts/`,
`test/tools/`, `internal/tools/`, CI, `package.json`) so much as names that directory. A stored
record that no longer replays is a fact about the policy it was taken under, not a broken gate: the
one recorded during the whole-layer widening (`38b7aec1bf`) no longer reproduces, because its change
selects nothing now.

A merge is replayed with `--base <merge>^1 --head <merge> --files <git diff --name-only list>`: the
record then names the tree it was taken on, which is the only tree it is a reading of.

Three ways the selection can come up empty are not the same answer and no longer read the same
either. A change that **matches no rule** selects no plan and is refused with exit 2, naming every
file no rule matched: an empty selection must not become a plan expansion, and a layer is a question
asked with `--all` or with a plan name. It used to widen to the whole fast layer, and that widening
is what this refusal replaces: it ran 9,894 cases for a change that names no plan, it printed a
`[SUMMARY]` no gate can tell from a correct selection, and because a whole-layer selection keeps a
count and a digest instead of its rows, the record it left held no case at all -- so the run refused
the record it was handed as an empty selection, after the layer had already been chosen. The classes
that used to rely on the widening (perf, GC stress, a progen case) are the ones this now names
plainly. A change with **no file in it** selects nothing and starts nothing, and prints
`changed: 0 target(s)` beside the size of the layer it did **not** run: an empty target list reaches
`test/tools/run-tests.mjs#loadPlans` as "no target", and no target is the whole plan tree, so a
measured-empty selection travels as `--selection-empty` instead of as an absent target. It used to
widen there: 0 changed files started 336 plan files and printed a `[SUMMARY]` with no failure -- the
reading a correct selection of one plan gives -- so the number was the only symptom. **A run that
starts no test exits 2** -- not measured, and neither red nor green. The code is the only place that
difference can live: a zero-row `[SUMMARY]` prints the same three numbers a green run prints, and 1
would blame a test that never ran. It printed `total: 0` and exited 0 before that ruling, so a lane
that ran nothing read as a lane that found nothing wrong; the run now says
`nothing was started, so nothing was measured: exit 2` above the summary it explains. A base branch, a
changed-file list or a rule file that cannot be **read**
is refused with exit 2: the plans the change touches are unknown, so none is selected and no layer
is run, and the refusal names the base (or the list, or the rules file) that failed and the layer
it declines to run. `--tier all` combines
with `--changed` to run the slow tests of the selected plans too, so `--tier all` is what reaches
the autodiff/onnx comparisons. `--changed --list` prints the
plan targets the changed files select without running them, and `--changed-files <path>` reads the
changed paths from a file that a caller listed where the base branch was readable: that is how
`internal/tools/camel-remote.ps1` hands the change to a host that holds the lane's commits but not
the base branch, and it is the same selection code either way.

A non-plan file under `test/plans/` (a golden, a fixture) selects the nearest directory that
holds a plan: editing `feat/parse/golden/ast_hashes.txt` runs `feat/parse`, and editing a golden
under `feat/modules/tensor/` runs that plan directory. The file has no plan of its own, and this
is the plan that reads it.

A tracked file that matches no rule used to be invisible in a mixed change: another file's rule
kept the fallback away, and this file contributed nothing. Two things now make that
visible. `--changed` prints a `[WARN]` naming every changed file no rule matched (the plan files
the policy excludes are not called holes). And the self-test `test/tools/selftest/run.mjs` walks
every file in the index plus the untracked, not ignored files, and fails on a class that neither
a directory rule nor a file rule selects, unless the class is on its allowlist with a reason. The
plan side is checked the same way, except that its verdict is about the branch: every plan file in
git's index must be selected by a case path it names, or the self-test fails and names the plan.
A plan file that is only in the working tree -- an agent's scratch plan, written to try a
case out -- is not one of the branch's plans, and the self-test names it as a note instead of
failing the run: the live tree is shared with whoever is working in it, and two gates of another
task went red on exactly such a draft. Committing the file makes the check red for real.
The
allowlist names only the deliberately unselectable layers (perf, GC stress, the PyTorch
comparisons) and files no plan reads (vendored code, packaging, CI configuration, repository
metadata). A new kind of file therefore cannot appear without a rule or a reason: add
the rule, or add the class and its reason to the self-test.

That check is why the file rules now cover the classes the first rule set could not have known about: the
`stdlib/<module>.cml` declaration bodies (`feat/modules` plus `feat/compile`) and their computed
halves in `stdlib/signatures/` (the registry plan, which runs `--verify-ops` and `--verify-doc`),
the documentation and release-gate scripts (`repo/docs_links`), the gate entry and its helpers
under `internal/tools/` (`repo/docs_links` too, and for the reason the rule states: no plan can run
a PowerShell gate, but the conflict-marker and citation walkers both read those `.ps1`, `.md` and
`.json` files, so that is the plan a change there runs and the whole of the guard it gets), the
debugger race harness (`feat/tools/debugger`), exemplars, root Markdown and assets, the public
headers under `include/` (mirroring `src/`), the rest of `src/` and the test harnesses. The
plan-reachability check added the case directories whose plans live elsewhere: the loop, macro,
JSON, unicode-path, print-format and compiler-benchmark cases. `test/selection/perf-ratios.json`
and `scripts/perf-gate.mjs` / `scripts/perf-run.mjs` are the one class left without a perf plan on
purpose: perf is manual (the rule that perf is manual), so a change there must not select a perf plan.

Keep the file short and honest: map the smallest set of plans that would catch a regression in
that area, specific rules first (`src/passes/sched/` before `src/passes/`, `lib/tiles/` before
`modules/`). A rule that selects one plan too many is better than a rule that selects none, but say
the cost: `lib/rules/rules.cml` selects the whole `feat/opt` directory (the rewrite engine can change
any optimized result), which is 710 tests plus smoke; `lib/tiles/**` selects six plan files and
the 87 GPU tests among them. Add a rule when a new subsystem gets a plan of its own; do not add a
rule that maps every change to every plan.

### Which Back Ends A Run Reads

A case that runs over several back ends (`backends = [...]`, see "One Test On Several Back Ends") is one
copy per back end, and the copies are meant to agree. Reading all of them every time is about half of the
fast layer's cases, so a reading names a set of back ends and says why:

- The **default** is the default back end: `default_backend` in `test/vars.toml`, the back end
  `std::run` takes when no pass is written. A run with no `--backends` and no `--changed` reads that one. Nothing here
  remembers a name: the runner, the merge tool and the promotion tool all read the same line of the same
  file, so a tree that changes its default changes what every one of them reads.
- `--backends <list>` (comma-separated) names the back ends of every entry that expands instead:
  `--backends fvm,jit` starts `<name>.fvm` and `<name>.jit`; `--backends all` starts every copy. A back
  end is also kept when one of the `_`-separated words of its name is listed (`jit` keeps `inline_jit`
  and `jit_hot_threshold0`). The first back end that stays is the reference the others agree with, so
  the comparison stays inside what ran. An entry without `backends` is not affected, and neither is an
  entry none of whose back ends is listed (a case written for `prl` runs as written); the list chooses
  among copies and does not delete a case. So `--backends` is a **selector among copies**, not a filter
  on entries. The run says what it actually read rather than leaving the reader to guess: the summary
  carries `, ran as written, outside the back ends asked for: N (nvm)` and one
  `[INFO] <case> ran as written, outside the back ends asked for (nvm)` line per such case. Neither
  number is `skip` (the case ran) and neither is `back end not selected` (that counts copies the list
  chose away from); without them a green narrow reading would read as "the back end that was asked for
  carried this case".
- A **`--changed` run** with no `--backends` reads what its change touches, by the selection
  `--list-backends` prints: every back end when a changed path is one a back end is implemented in, the default one
  otherwise. A reading taken on the way, where one back end is enough, says so with `--backends fvm`, and
  its header line then says `asked on the command line`.
- A **merge** builds and reads no plan. The checks that need no install -- the guards, the process
  traces, the doc links and the plan fields -- are asked of the merged tree before the build, and a red
  one refuses the batch without a build. What a lane's change does to the tests is read by the lane
  before it hands in, with `--changed`, and by the promotion afterwards.
- A **promotion** reads the whole fast layer on the same rule, over its own range (the develop tip to the
  tip it promotes): the default back end alone when the range touches no back end's sources, every back
  end when it does. It counts the layer's entries that declare several back ends and reports the copies
  its answer leaves out; it does not widen the answer because of them, since a count that replaced the
  rule would be a second rule.
  A promotion takes that reading itself, at its own tip: there is no second reading to reuse (the
  merge seat builds and does not read), so a red the merge did not look for is found there, and a
  promotion that finds it is repeated without the branch that caused it.
- The **daily full run** passes `--backends all` (`-Backends all` to `camel-remote.ps1`).

The back end to source map is the `backends` block of `test/plan-selection.json`: `touches` maps a back
end to the source prefixes that implement it -- its bytecode VM, its JIT, its parallel scheduler, the two
whose pass set ends in `std::nop` (`gir`, `rgir`), the `std::cxx::inline` pass every `inline_*` copy runs
first, the C++ emitter, the executor and its passes, the built-in operators -- and `default` says where the
default back end comes from. The pass declarations under `src/stdlib/std/cml/` are in the map for the same
reason even though they implement no back end: rewiring the pass set changes what a back end actually runs.
That is the rule the whole map is written to: a path is in it when a change to it can change what some back
end runs. A path under `docs/` is never in the map: documentation describes the back ends and implements
none of them, so a branch that only edits prose reads the default back end alone. To test one back end on
purpose, name it: `node scripts/test.js test/plans/feat/linear --backends jit`. A back end with no entry in
the map is read only that way, or by the daily full run.

Every reading prints the answer as one line, in a fixed vocabulary, so "no new red" cannot be read
without knowing which back ends produced it:

```
backends: default (fvm)
backends: all (because src/stdlib/std/fvm/bytecode.cpp (fvm) changed)
backends: nvm,jit (asked on the command line)
backends: nvm (declared by the plan)
```

The first three are printed at the head of the reading, beside `[provenance]` and `[SUMMARY]`; the last
one is printed after `[SUMMARY]`, because only then is it known which copies actually ran as their plan
declared them. `summary.json` carries the same sentence as `backendsWhy`, and the merge and promotion
records carry it beside the names, so a stored reading can be checked without its transcript.

## Top-Level Plan Fields

Each plan file may define:

- `id`
  Stable plan identifier such as `linear.control_flow_and_ops`.
- `order`
  Numeric ordering key used when the runner sorts plans.
- `tier`
  The plan's default layer, `fast`, `slow` or `milestone` (see "Layers"). A test may override it. A
  value that names none of the three is the fast layer (see "Layers"), and
  `scripts/tier-report.mjs` counts the entries that reached a layer that way apart from the ones a
  plan said so.
- `parallel`
  `false` runs every test of the plan alone; a per-test `parallel` is narrower and preferred.
- `tags`
  Free-form string array for indexing and search.
- `build`
  The builds every entry of the file is worth running on, as a list of `release`, `profile` and
  `debug`; an entry that writes its own list overrides it (see "An entry that asserts a whole
  stream"). An entry whose list does not hold this run's build is skipped with the reason and counted
  as `skipped by build` on the summary line.
- `desc`
  Optional plan description shown in logs.
- `[defaults]`
  A table of test fields every entry of the plan inherits (see "Plan Defaults").
- `[[tests]]`
  Repeated test entries.
- `[[sweeps]]`
  Repeated sweep entries (see "Sweeps").

The schema is closed: a key that is not listed here, in "Common Test Fields", or in the section
of the kind it configures is an **error**, not a comment. A plan with an unknown key fails as
one failing `<invalid plan>` test in that plan — the error names the plan file, the test and the
key (with a suggestion when the key is a near miss), the plan's tests do not run, and the rest of
the run continues to its summary. A key the runner silently ignored used to be the worse
failure: the test passed while asserting nothing. There is deliberately no escape hatch,
neither in the plan file nor in the environment: a plan the runner only partly understands is
not evidence.

## Common Test Fields

Every `[[tests]]` entry may use these common fields:

- `name`
  Required. Must be unique across the run because differential tests reference prior test names directly.
- `desc`
  Optional human-readable description.
- `kind`
  Required. Supported values are `behavior`, `snapshot`, `differential`, and `benchmark`.
  `negative` is also in use: it is an ordinary behavior test whose case is expected to fail, and
  the runner treats it as `behavior`; it is a label for readers, not a different execution path.
- `case`
  Required. Path to the `.cml` case, resolved relative to the plan file.
- `args`
  Required in practice. Argument vector passed to `camel`. Variable tokens like `${case}` or `${run_jit}` are expanded before execution.
- `build`
  The builds this entry's assertion is meaningful on, as a list of `release`, `profile` and `debug`
  (a name outside them is a plan error). An entry that lists this run's build runs as it does
  without the field; one that does not is **skipped with the reason**, never started and never
  counted as a pass or a red, and the run says how many on its `[SUMMARY]` line as
  `, skipped by build: <n>`. Write it on an entry whose assertions read a whole stream -- byte-equal
  stdout, empty stderr, a line count, every line matched -- because a Profile build prints its
  readings on stderr (see "An entry that asserts a whole stream: `build = [...]`"). A `build` at the
  top of the plan file covers every entry of the file; `[defaults]` and the entry override it.
- `expect_exit`
  Optional integer expected process exit code, or the word `"script"` when the entry's
  `verify_script` judges the exit code and the signal itself (its payload carries `exit_code` and
  `signal`); an entry that writes neither expects `0`. It and `expect_signal` are one question with
  one answer: a table that writes both is a plan error, because a process killed by a signal has no
  exit code to compare.
- `expect_signal`
  Optional signal the test's process must have been killed by, written as a name (`"ABRT"`,
  `"SIGABRT"`) or as the number this platform numbers it by (`15`, which is SIGTERM on both Windows
  and Linux); the three are one expectation. A number is this platform's number and no other's --
  `6` is SIGABRT on POSIX but no signal at all on Windows, where Node numbers SIGABRT 22 -- so a
  name is what a plan writes when it means one particular signal.
  There is no default and no boolean form: an entry that expects a death has to name the signal,
  because "it dies somehow" is not a reading a reader can check and would pass a death by any other
  signal. It stands in place of `expect_exit`, so the entry is green when the process dies of
  exactly that signal and red otherwise, and the failure prints what happened instead
  (`expected signal SIGSEGV, got signal SIGABRT (rc=134, 0.03 s)`); a signal that did not arrive
  is `expected signal SIGABRT, got exit 0`. **It is only for a guard that stops the process by
  design** -- the always-on invariants, which abort on purpose when a precondition does not hold. A
  crash signal has no place in an expectation: `SIGSEGV` (or a second `SIGABRT`) written here would
  accept exactly the defect the test exists to find, and it would accept it in the build where the
  guard is the only instrument. Before this field existed, the only way to record "this
  run is meant to die" was `known_fail`, which says the run is wrong today and turns the entry green
  again the day the process stops dying -- the opposite of what the entry is for. See
  `test/tools/selftest/signal/` for the fixture that pins both directions.
- `timeout_ms`
  Optional process timeout in milliseconds. Default is `10000`. A timeout is a pass condition: the
  runner kills a child at its `timeout_ms` on every platform, so a test that really runs too long
  still fails. The bound itself is **not judged**: a test's own CPU time is read against a quarter of
  it (`TIMEOUT_MARGIN` in `test/tools/run-tests.mjs`), and the figure, that line and the room left
  under it are **recorded** — a case over the line stays green and is named in the run's
  `over the margin line` roster. This layer says whether a program answered right, not how long it
  took: the build host carries other lanes' work, and a parallel case is charged its threads' time,
  so a bound crossed by scheduling would turn this layer into a speed assertion on a machine it does
  not own. A reading that must not grow is a performance case (`scripts/perf-run.mjs`, `npm run
  perf`), which is where a time bound is a verdict. The quantity is the work's, not the host's: on a
  shared host a passing test's wall clock is who else is running, and a rule that read it failed the
  plan runner's own self-test at random. A host whose kernel reports no CPU time (no
  `/proc/self/stat`) has no such reading, so there the reading is **skipped** with that reason
  (`skipped: this host reports no CPU time`, said once at the start of the run and counted at the
  end), never read off the wall clock, which on such a host measures the load as much as the test;
  a host that has the reading and does not get one for a test fails that test, because
  a reading nobody can take is not a reading. A test that legitimately needs a large bound states the
  measurement in a comment next to the value ("20 s: 2.1 s alone, 4.2 s at `-Jobs 8`"); a test that
  sits at its bound on a quiet machine has no margin for a busy one and is fixed, not raised. A fast
  case with no reason for a special bound uses the runner default (`10000`). A
  test whose own CPU time exceeds its wall clock is multi-threaded work: the reading sums its
  threads, so the figure reads the work and not the schedule (measured over the whole fast layer on
  2026-10-24: 21 tests, all ONNX-runtime, dlpack and fuzz cases).
  Every test's `meta.json` records the reading, the line it is read against and the room left
  under it — `cpu_ms`, `cpu_limit_ms` and `cpu_margin_x` (`cpu_limit_ms / cpu_ms`, 1.0 at the line),
  with `cpu_margin_basis` naming the rule the line belongs to — so a green run says how far from the
  line each test is, not only that none reached it. A green whose room nobody can read is a green
  nobody looked at, and on 2026-11-16 two cases were read as unstable for three rounds because the record
  held `cpu_ms: null` for them and nothing could show they were 0.1–4.2% past the line.
  Where the host reports no CPU time at all, the null is not left to be read as a zero: each
  `meta.json` and each `test_timings[]` row carries `cpu_reason` (why no figure was read), and
  `summary.json` carries one `cpu_readings` block -- whether any test had a reading, how many did,
  and the reasons counted. Before that block the only statement a run
  made about a host with no `/proc/self/stat` was one `[WARN]` line on the console, so a record read
  a week later could not tell "this host has no figure" from "the runner stopped measuring".
  **Whether the reading was taken on a comparable host is a third answer, not a red**: the rule
  compares the 1-minute load average with the host's core count through one function
  (`test/tools/load-comparable.mjs#loadClassOf`, used by the runner, `scripts/release-gate.mjs` and
  `scripts/perf-run.mjs`), and a case the runner's bound **ended** while `load1 >= nproc` and the
  case's own CPU time was under the bound is `[NOTCOMPARABLE]` -- counted on the summary line as
  `, not comparable: N`, named with its window
  on the `[INFO]` roster, and neither in `pass` nor in `fail`. (The margin reading is not judged, so
  it never takes a case into this state: only a kill does, where the wall clock the bound measured
  held somebody else's work.) The figures (load, core count, and
  `CAMEL_AVAILABLE_CORES` where the invoice step exported it) are recorded in the `load` block of `summary.json`
  and in the roster rows, so the verdict can be re-read against the window it was taken in. The
  old form of this rule was an absolute load figure, which on a 32-core host calls an idle machine
  busy and on a 4-core host calls an overloaded one quiet; a host that reports no
  load or no core count is not called busy, and the run says which figure it could not read.
  Any red reached some other way (a real timeout, a failed assertion) stays red: this only
  withholds the margin verdict. The same function has a fourth half where a caller has one: the
  **cards** a reading's cases ran on. A CUDA card is shared hardware, so a compute process other
  than the run's own holding memory on it, or its utilization above a floor, makes a *timing* taken on
  it a reading of the co-tenant's work as well as of the code. The gpu observation asks that half
  before it sweeps (`test/tools/load-comparable.mjs --ordinals <the ordinals the gpu plans name in
  `--devices`>`, read with `nvidia-smi`) and prints the answer beside its reading. A card the run
  never touched being busy says nothing about its reading, and a host whose cards cannot be read is
  "not read", never "idle" -- a host the tools cannot read must not silently excuse the reds it
  reports. That half speaks about **time**: a window
  with a co-tenant makes a timing from it unreadable, and a functional assertion that failed in it
  failed just the same, so the gpu observation prints the comparability line beside its reading and
  judges every functional failure in every window. A failure is one of three things, and the reading
  keeps them apart: a **red** (the code answered wrongly -- compared with the baseline and reported
  as a new red), a case the machine **refused** (CUDA out of memory, the device not there, the driver
  saying the resource is busy, a `#on(tiles::gpu(0))` scope this machine cannot run -- the case never ran), or a
  case whose red was its **own timing margin** in a window the comparability line calls not
  comparable (a record written before the margin became a reading: the runner's `below the 4x margin`
  sentence in the case's own `meta.json`, and its only
  failure -- the figure states how the case was scheduled, so it did not measure; a case that also
  failed an assertion stays red). The last
  two are taken out of the red set, named on their own lines, and are neither red nor green. The
  observation's row in `summary.json` says all three: it decides, and its excerpt carries the
  reading's `total`/`pass`/`fail`/`skip`/`refused`, the count of each class, the window's own
  sentence, and each class's names with the words it was given. The row is a summary and keeps no
  capture of its own, so `lines` is what it writes and `truncated` is false: nothing of it is cut, and
  the sweep's whole output is the console's.
- `normalizers`
  Optional string array applied to captured output before assertions.
- `envs`
  Optional string array of `NAME=value` entries merged into the child process environment for this
  test only. (`env` is not a field: a plan that writes it is rejected.) The tiles test pass is the
  switch this field exists for: `CAMEL_TILES_TEST_INVALIDATION=1` makes it check the binding kinds
  every round, and `CAMEL_TILES_TEST_I64=1` makes it report the i64 shapes. Neither has a command-line
  form, because they instrument the test pass rather than decide what a run does.
- `failure_note`
  Optional explanatory note printed only when the test fails.
- `skip_unless`
  Optional precondition command (same variable expansion as `args`, run from the repository root).
  A non-zero exit skips the test and prints the command's output as the reason; skipped tests
  count as neither passed nor failed. Use it only for conditions outside the code under test,
  such as a device or an optional Python package:
  `skip_unless = ["node", "test/tools/have-cuda-device.mjs", "0"]`,
  `skip_unless = ["${python}", "-c", "import onnxruntime"]`.
- `skip_unless_timeout_ms`
  Optional time limit for the precondition command, default `120000`. A probe that does not return
  within it ends the entry with a failure that names the probe; it is never read as "not met". The
  probe holds no card from the device selection.
- `require_artifacts`
  Optional string array of paths this test reads out of the build, with the same variable expansion
  as `args` and resolved from the repository root. A leading `<install>` is the install this run
  measures (`out/latest`, `out/debug`, or the root a `--camel <path>` named), and a last segment may
  carry `*`: `require_artifacts = ["<install>/bin/tiles-plan-check*"]`.

  A path that is not there **fails** the test, and the failure prints every path it looked for. It is
  not a precondition and never a skip: 产物的缺失是一个读数(读不到),不是一个结论(不用测) -- a
  missing product is a reading ("nothing could be read") and not a conclusion ("nothing to test"),
  because a skip and a pass are the same number in the summary. An entry that skipped over a product
  its build had stopped producing therefore kept its place in the green count while the check body
  inside it never started; the entries that do that are indistinguishable from the ones that hold.

  The division with `skip_unless` is the subject of the question: use `skip_unless` for the host's
  conditions -- a device, a compiler, an optional Python package -- and this field for the build's own
  products. A case's launcher asks the install for the same reason (`test/tools/native_check.py`).
- `cuda_devices`
  Optional boolean, default `false`: `true` declares that this test's Python child wants the
  machine's CUDA devices, and the runner then leaves `CUDA_VISIBLE_DEVICES` exactly as it found it.
  A test that does not declare it sees no device at all, so a CPU-only PyTorch program cannot die
  on a card another tenant holds. See "CUDA visibility"; every plan tagged `gpu` declares it in
  `[defaults]`.
- `cuda_free_device`
  Optional boolean, default `false`: `true` declares that this test runs on **one card the runner
  chooses**, and that which card is the runner's decision rather than the test's. The runner asks
  the host for every card's `memory.used` and `memory.total`, hands the child the card with the
  most remaining memory (`total - used`) among those with at least `2048 MiB` left (through
  `CUDA_VISIBLE_DEVICES`, with `CUDA_DEVICE_ORDER=PCI_BUS_ID` so the ordinal means the same thing
  to CUDA as to `nvidia-smi`), and records the choice in the test's `meta.json` under
  `cuda_device`. A host whose cards all have less than that **skips** the test with their numbers in
  the reason; a host that lists no card at all leaves the test to run as it would have. The choice
  is made once per test, after its `skip_unless` probe passed: the probe is a static question about
  the host and holds no card. A test that writes `CUDA_VISIBLE_DEVICES` itself keeps its own value.
  A driver out-of-memory on a card the runner chose is retried once on another card, and is
  `not_run` if no other card can take it; the lock that keeps only one of our GPU cases on a machine
  at a time and the retry are described under "A card that is not device 0".
- `tier`
  `fast`, `slow` or `debug`, overriding the plan's layer for this test only.
- `parallel`
  `false` runs the test alone (no other test of the run starts while it runs); `true` opts a
  `kind = "benchmark"` test into the parallel pool. See "Parallel Execution".

## Plan Defaults

A plan may start its tests with a `[defaults]` table. Every field in it is a field of every
`[[tests]]` entry of the plan that does not set the field itself:

```toml
[defaults]
kind = "behavior"
args = ["${case}", "${backend}"]
backends = ["nvm", "fvm", "jit", "prl"]
normalizers = ["strip_ansi", "normalize_newlines", "trim_trailing_space", "normalize_paths"]
```

## One Test On Several Back Ends

A test entry with `backends` is one test per back end, so that a case meant to behave the same
everywhere is written once:

- `backends`
  String array, for example `["nvm", "fvm", "jit", "prl"]`. The entry becomes the tests
  `<name>.nvm`, `<name>.fvm`, ... in that order. In `args`, `${backend}` is the pass list
  `run_<backend>` of `test/vars.toml` (`run_inline_jit` gives the back end `inline_jit`). Every
  assertion of the entry is checked for each of them. `backends = false` in an entry switches
  off a `backends` of the plan defaults.
- `backends_agree`
  Fields on which every back end after the first must equal the first: the differential fields
  below (`exit_code`, `stdout_normalized`, `stderr_normalized`, `output_normalized`) and
  `diagnostics` (name, code, line and column of every diagnostic, in the order printed).
- `known_fail`
  How a test that is expected to fail is marked. **One spelling per shape of the entry**, and the
  runner refuses the other at load, by name:
  - with `backends = [...]`, a list of back ends of that list, `known_fail = ["nvm"]`; a name that
    is not in `backends` is refused;
  - without a `backends` list the entry is one run, and the mark is `known_fail = true`. A list
    here is refused (`names back ends (...), but the test has no backends list, so no back end of
    that name runs here: write known_fail = true`), because it used to be read by nobody: the
    expansion returned the entry before the mark was read, so the case failed, the run went red and
    the mark was never mentioned (fixed 2026-11-02, `test/tools/run-tests.mjs`).

  A marked test is reported as
  `[XFAIL]`, counted apart in the summary (`known failures: N`) and does not fail the run. When
  it passes it fails the run, with the request to remove the mark: a mark cannot go stale
  unnoticed. `known failures: N` can rise without anything regressing -- a mark only applies to a
  run that happens, so a case that skipped before and starts now turns its mark into an `[XFAIL]`
  for the first time (2026-11-02: compiling `modules/transforms` moved `skip 43 -> 10` and
  `known failures 3 -> 6` in the same run). Read the two numbers together before calling it a
  regression.
- `known_fail_owner`
  Who is responsible for making a marked case green: a lane (`lane-transforms`) or a person.
  **Required on every mark**, and the plan is refused when it is loaded if it is missing, naming the
  plan, the case and the field (`test/tools/run-tests.mjs`, `checkKnownFailMark`). The author's
  ruling of 2026-11-03 00:30 asks a case that cannot pass today to stay in the plan with three
  things -- the mark, the owner and the reason -- and the other two used to be prose inside
  `known_fail_note`, which nothing checked and a review had to remember to read. There is
  deliberately no default: a default owner would let a case nobody owns pass the check, which is the
  state the ruling is about. A placeholder (`unassigned`, `tbd`, `nobody`, `待定`) is refused for the
  same reason. The owner is inherited from `[defaults]` like the mark, and it is printed as
  `known_fail_owner: …` under every `[XFAIL]`, so it is a field the run reads and not a promise kept
  in a file.
- `known_fail_reason`
  **Required on every mark**, one sentence saying where the case is stuck -- which refusal, which
  law, which missing slot -- written in one of the three shapes this tree already records walls in:
  - the refusal or the law in backticks: `` `skip=rule uri=tensor:sum reason=unbound` ``;
  - the file and the symbol that refuses: `lib/transforms/vmap.cpp#liftConstant`;
  - the page that decides the question:
 the review record.

  It is refused at load with the same refusal the owner gets, and three more shapes are refused with
  it: an empty value, a stock phrase (`待修`, `todo`, `known issue`, …) and a sentence that names no
  wall ("this case does not pass yet"). Each of those records that the case is red, which the mark
  already said, and leaves the next reader nothing to act on. It is not a replacement for
  `known_fail_note`: the reason says where the wall is, the note keeps the readings, the counts and
  the history.
- `known_fail_note`
  Printed with an `[XFAIL]`: why, and what will fix it.
- `known_fail_ends_when`
  The reading that removes the mark, in one of exactly two shapes -- both of which a run evaluates:

  ```toml
  known_fail_ends_when = { prints = "the line this entry prints when the wall moves" }
  known_fail_ends_when = { passes = "another case, whose passing means this one is over" }
  ```

  `prints` is looked for in the entry's own output -- what its process wrote, normalized as the
  entry's assertions read it -- and in nothing else on every run; `passes` is read off another case's
  verdict once every case has settled. The "nothing else" is the whole of the rule and not a
  preference: an entry that also pins the line with `expect_output_contains` gets a failure message
  that *quotes* it (`output does not contain '<line>'`), so a condition searched for in the runner's
  own text would be satisfied by the sentence saying it is unmet, and a legitimate mark would read as
  ended. A mark records a red; `known_fail_owner` says who ends it and
  `known_fail_reason` where the case is stuck, and neither says *what* would end it -- so a mark can
  outlive its wall and read as permanent debt. The runner decides the two moments it can see (the case
  starts passing: `marked known_fail ... but passes`; the refusal changes: `known failure changed its
  mind`), and this field states the condition those two readings are the evidence of, in the terms the
  run compares.

  **Strict xfail**: when the stated reading has arrived, the mark has ended, and the run says so and
  records a failure -- `known failure has ended: this entry already prints "<line>" -- delete the
  mark`, or, for the `passes` shape, the same block after the results. A mark that keeps excusing a
  case whose ending has arrived is a green nobody ever has to read again; that is the debt the STALE
  snippet entries carried, and the reading exists to make somebody delete the entry.

  Prose is refused: a sentence is not something a run can disagree with, so it would be a promise
 nobody re-reads. The ruling of 2026-11-24 is why the field is structured rather than deleted:
  structured rather than deleted: eleven marks carry it *instead of* `known_fail_msg`, so removing
  the field would make two plan files refuse to load. `test/tools/check-plan-fields.mjs` counts the
  marks that carry none (`mark-without-end-trigger`, ratcheted: it may not grow), refuses a value
  that is neither shape (`mark-without-end-trigger`), a `prints` that is not one of the entry's own
  pinned lines (`end-trigger-names-another-reading`) and a `passes` that names no case in the tree
  (`end-trigger-names-nowhere`). The field is not required at load -- a mark written before it
  existed keeps working -- but a new mark is expected to carry it.
- `known_fail_msg`
  A fragment of the reason a marked test fails with, so the reason is pinned and not only the
  failure. When a marked test fails and the fragment does not appear in what it failed with, the case
  stays `fail` and the runner prints
  `known failure changed its mind: expected "<pinned>", got "<first line>"` (`test/tools/run-tests.mjs`,
  `executePlans`): a pin whose reason drifted is reported instead of staying a quiet `[XFAIL]`. What it
  is matched against is the run's *verdict* about the entry -- the failure lines the runner assembled,
  then what the case printed -- and not the case's output alone: an entry with a verification script is
  judged by two programs, and the verifier's words reach the pin through
  `verification output: ...` (`verifyFailureLines`). Measured on the gate host at `1e01eaa0a9` by
  narrowing that column to the case's own output and running every plan that carries a pin: the two
  pins of `feat.linear.effects_model_edges` stopped matching and every other pin still matched. This
  is exactly the column a `known_fail_ends_when = { prints }` condition must never be read against --
  a failure line quotes the line a run did not find, so a condition that matched here would be
  satisfied by the sentence saying it is unmet. A
  fragment identifies the reason -- the words the refusal uses, not a whole message. Absent is legal
  and pins nothing: `expandBackends` reads the field as `null`, so every mark written before it
  existed keeps working, and the mechanism grows by pinning cases one at a time rather than by a
  migration. A mark without this field is therefore still legal; one that carries it is the only kind
  that can say its reason moved.
- **A mark names either the sentence it fails with or the reading that ends it**, and the author's
  ruling of 2026-11-21 02:20 chose the second shape for a case whose target is a number and whose
  wall is being built: a sentence quoted from a refused run follows the implementation, so a pin on
  it has to be re-typed every time the wall moves, which records the wall's progress as the case's
  debt. `known_fail_ends_when` states the line the entry has to print instead (`prints`) or a case
  whose passing ends this one (`passes`), and no wall moves either. `known_fail` needs one of the two
  -- the plan is refused at load when it has neither, with the same `checkKnownFailMark`
  (`test/tools/run-tests.mjs`) -- and the trade is worth stating where a reader weighs it: the
  sentence is the only field the run *compares*, so a mark that states its ending reading accepts any
  failure as the expected one until the reading arrives, and a different defect can wear that mark's
  name in the meantime. The owner and the reason are required either way, and the reason keeps naming
  the wall as it stands today.

`test/tools/selftest/run.mjs` checks these fields on fixture plans, together with the parallel
ordering (the same status lines as a serial run, tests really overlapping), the serial mark (a
`parallel = false` test overlaps nothing), the tier filter (`fast`, `slow` and `all` select
the expected tests) and the `--changed` mapping (`src/passes/sched/` selects the scheduler
plans, `docs/` the documentation checks, `lib/tiles/` the GPU plans, `lib/onnx/` the
exporter plans, a plan file itself, the forbidden perf/GC-stress plans nothing, an unknown
path nothing); it runs with the default test set (`test/plans/feat/consistency/runner.plan.toml`).
The `known_fail` gate has five plan files of its own under `test/tools/selftest/knownfail/`: four
ways to be incomplete -- no owner, no reason, a placeholder reason and a reason that names no wall --
each refused with its file, its case and its missing field named, and one complete entry that loads,
runs and reports `[XFAIL]` with its owner printed. A default owner or a default reason would make
the four pass and that check red, which is the direction that matters.

## Supported Normalizers

`normalizers` currently supports:

- `strip_ansi`
- `normalize_newlines`
- `trim_trailing_space`
- `normalize_paths`
  Replaces the repository root with `<ROOT>` and writes the rest of that path with forward
  slashes. On Windows the root is recognised with native separators and with escaped backslashes
  (a path inside a quoted DOT or JSON string) as well. Use it on every snapshot whose output
  carries an absolute path (for example the `srcfile` attribute of `std::rgir` / `std::argir`),
  otherwise the golden only matches the checkout it was recorded in.
  It replaces the install a run measures with `<INSTALL>` the same way. That root is the binary
  `--camel` names, its grandparent, and it need not be inside this checkout: a worktree running
  another tree's `out/latest/bin/camel` is told where the file is as that install's absolute path,
  so without this rule an assertion on `lib/vjp/vjp.cml` hit in the checkout that owned the install
  and missed in the worktree -- one reading, red or green by where the run started. The repository
  root is replaced first, so a checkout measuring its **own** `out/latest` keeps the `<ROOT>`
  reading it has today, and the install rule only fires on an install outside the checkout. The
  tail is untouched: `<INSTALL>/stdlib/vjp.cml` still pins the file, and a run that never found it
  still prints a path that does not carry the asserted fragment.
- `normalize_addresses`
- `normalize_origins`
  Replaces an origin id with `<ORIGIN>`, in the DOT form (`origin=63` in `std::gir`, `std::rgir`,
  `std::agir` and `std::argir`) and in the JSON form (`"origin": "63"` in `std::jgir`). An origin
  id is a compiler-internal identifier for a source position: parsing or compiling any other file
  first renumbers it, so it is an identifier, not graph structure, and a golden that pins it fails
  when an unrelated file changes. The source position the id stands for stays in the golden as
  `span` and `srcfile` (the span fields in `jgir`), and `origin=<ORIGIN>` still asserts that a node
  has an origin. Use it on a `text_exact` snapshot that prints origins; a `gir_dot_isomorphic`
  comparison already ignores them.
  A *profile* golden pins a source position too: `test/cases/modules/tensor/fusion_group_none.profile.golden.json`
  records an `origin` that is a position in the concatenated module source, not a compiler id.
  Adding a declaration to `stdlib/tensor.cml` moved it (604 -> 615) and reddened
  `fusion_group.profile.none` with no change to the report. Regenerate that golden from the current
  build (the case's `none` mode prints the failing check; write the two goldens from
  `normalize_doc` / `normalize_text`), do not hand-edit the number, and do not loosen the case: a
  profile row's position is not a count and moves whenever an imported declaration does.
- `normalize_graph_ids`
  Replaces the graph id in a transform's reading line with `<GRAPH>` (`REINTERP remat function=h
  in_recompute=0 out_recompute=1 graph=49`, `REINTERP jvp function=h graph=56 type=...`). The id is
  the per-run allocation index of the graph the transform made, not the reading itself: adding any
  declaration that reserves a graph renumbers it, the way an origin id is renumbered by parsing
  another file. **Only the run's allocation index is normalized; the bits, the function name and the
  structural claim stay exact** -- a golden asserts that the transform made one graph and set these
  bits on it, not which number the run gave it. Normalizing the id lets a plan pin the whole line
  with `expect_stdout_exact` instead of matching fragments, and without a red test whenever an
  unrelated module grows.
  Only a `REINTERP` line is touched; an id printed elsewhere (a `forward=` / `backward=` half, a
  slot or an origin) is a different claim and keeps its number.
- `normalize_node_ids`
  Renumbers `node#N` in a rich DOT dump (`std::rgir`, `std::argir`) by first appearance *within
  each graph*: the first id a graph prints becomes `n0`, the next distinct one `n1`, and an id
  already seen keeps its label. A tooltip names the slot a node's value lives in — its
  `dataIndex`, a frame slot when positive and a static slot when negative — which the compiler's
  allocator numbers: a lowering change that allocates one temporary more, or materializes a
  constant earlier, moves every id after it while the graph the dump describes is the same. The
  relation the ids state is what is worth pinning, and it survives renumbering: two nodes that
  name one slot are one value (a `GATE` names its producer's slot, a constant written twice shares
  a static slot) and two that name different slots must not collapse into one. The graph name is
  printed beside the label, so renumbering per graph is what the ids mean: static slot 1 of `main`
  and static slot 1 of `gate` are different slots. Use it on a `text_exact` snapshot of a rich
  dump, whose golden keeps the absolute ids as the record of what the tree emitted; a
  `gir_dot_isomorphic` comparison ignores tooltips entirely and needs nothing. `std::agir` and
  `std::gir` print no tooltip, so their snapshots do not name it. A real change still reddens such
  a golden: it moves the nodes' order, the set of nodes sharing a slot, or any other attribute,
  and `feat/trans/annotated_dump`'s `boundaries.tooltip_slots` states the slot relation itself as
  an assertion rather than as text.
- `normalize_duration_seconds`

`test/tools/normalizers.mjs` holds the one definition of these; the plan runner and
`exemplars/check.mjs` (whose goldens the plan only launches) both call it, so a separate
comparison path cannot keep comparing less than a plan snapshot does. `exemplars/check.mjs` names
`normalize_node_ids` too, so an exemplar golden recorded from a rich dump cannot pin the
compiler's numbering either, and it additionally refuses a golden that still records a raw origin
id, so the next such pin fails where it is recorded instead of on another machine.

Normalizers affect:

- inline and path-based verification payloads under `input.normalized.*`
- snapshot comparisons
- `expect_stdout_contains`, `expect_stdout_exact`, `expect_stdout`,
  `expect_stdout_starts_with`, `expect_stderr_contains`, `expect_output_contains` and
  `expect_output_not_contains`
- differential field comparisons that use normalized streams

## Tools

`tool` selects the program a test runs (default `camel`): `camel-format`, `python` (the active
virtual environment's interpreter, else `benchmarks/.venv`'s, else PATH's; also `${python}`) and
`node` (the interpreter running the test runner). `case` and `args` are passed to it as usual.

## Behavior Assertions

Behavior-style tests may combine:

- `expect_exit` (or `expect_signal` in its place: a process ends with a code or of a signal)
- `expect_stdout_contains`
- `expect_stdout_exact`
- `expect_stdout`
- `expect_stdout_matches`
- `expect_stdout_starts_with`
- `expect_stderr_contains`
- `expect_output_contains`
- `expect_output_not_contains`
- `expect_diagnostic_name`
- `expect_diagnostic_code`
- `expect_diagnostic_line`
- `expect_diagnostic_column`
- `expect_diagnostic_file`
- `expect_cause_name`
- `expect_no_diagnostics`
- `expect_refusal`
- `verify_script`
- `verify_script_path`
- `verify_timeout_ms`

Every assertion above is checked in addition to the others: a test may combine them. The runner
checks every field it is given; a field it does not know is a plan-schema error (see "Top-Level
Plan Fields"), never a silent no-op.

### `expect_diagnostic_file`

`expect_diagnostic_name`, `_code`, `_line` and `_column` say *what* the diagnostic says and *where in
it* the position is; none of them says *which file* it was reported in, so they are satisfied by a
diagnostic of any file the program loaded. `expect_diagnostic_file` names that file: the run must
produce a diagnostic matching the other pins **in this one file**.

```toml
expect_diagnostic_name = "SemanticDiag::OperatorOverloadConflict"
expect_diagnostic_line = 5
expect_diagnostic_column = 1
expect_diagnostic_file = "plus_c.cml"     # read from the directory of the entry program
```

A relative value is read from the directory of the entry's own program — the place its `import`s
resolve from — so the line above means the `plus_c.cml` that `case` actually loads; an absolute path
is taken as written, and `${test_tmp}` (and the other text tokens) expand as in the other assertion
strings. It is **one path, not a list**: a diagnostic has exactly one file, and a list would let any
of several satisfy the pin, which is the hole the field exists to close. A list, a number, a boolean
or an empty string is refused where the plan is loaded, with the file, the entry and the key named;
so is an entry that pairs it with `expect_no_diagnostics = true`.

It takes effect **only for an entry that writes it**, and an entry that does not keeps exactly the
meaning it had. A failure names both files: `expected diagnostic … in <the file the entry requires>:
that diagnostic is reported in <the file it did come from>, not in the file the entry requires`.

The reading behind the field: `operator_overloads.conflict_import` pinned `line = 4, column = 1` for
`SemanticDiag::OperatorOverloadConflict` and was green for as long as `plus_c.cml` declared the
conflicting overload on its line 4 — the pin never said it meant `plus_c.cml`, and the entry's own
file has a diagnostic at 4:1 as well (`ImportedModuleHasErrors`, the follow-on of that same
conflict), so the coordinates alone could not tell a reader which file was meant. When a formatter
pass moved the declaration to line 5 the pin went red, and the entry then had to be re-read against
the output rather than repaired by the number.

### `expect_cause_name`

`expect_diagnostic_name` pins the **top-level** diagnostic. When a report wraps an inner diagnostic
as its cause (a pass library whose instance for this program does not compile, for one), the short
format prints the chain as indented `caused by:` lines below the top-level line and the JSON form
nests it under `cause`. `expect_cause_name` names a diagnostic that must appear in that chain, at
any depth; the top-level name does not count as a cause.

```toml
expect_diagnostic_name = "RuntimeDiag::UnhandledError"       # the outer report
expect_cause_name = "SemanticDiag::InvalidTypeArgument"      # the inner refusal it carries
```

It belongs to the same group of diagnostic pins as `expect_diagnostic_name`: name, code, line,
column and file still select the top-level diagnostic, and the cause name is looked for under that
diagnostic. An entry that writes only `expect_cause_name` accepts any diagnostic whose chain
contains the name. `expect_cause_name = ""` asserts nothing, the way an empty
`expect_diagnostic_name` does. The runner reads the chain from the short form, which it requests
for an entry that names no format itself; an entry that passes `--diag-format text` or `json` has
no short line for it to read. The JSON `cause` object is for a tool that reads the object itself.

### `expect_stdout_contains` / `expect_stderr_contains`

Use these for simple substring checks after normalizers are applied.

### `expect_stdout_exact` / `expect_stdout`

The whole normalized standard output must equal the string, character for character: the trailing
newline a program printed is part of the comparison, and so is a trailing space. Use it when the
test is about exactly what the program printed — the order of lines, the absence of an extra
line, the formatting. Prefer it over a set of `expect_stdout_contains` strings when the output is
short enough to state once.

`expect_stdout` is the older name of the same comparison; new tests use
`expect_stdout_exact`. Both keys may be written (they then assert the same output), but a test
does not need both. The failure names the first differing offset and shows the whole text when it
is short (the text around it when it is long).

A multiline value written as `"""` followed by a newline starts with that newline, exactly as TOML
specifies; put the first output line on the same line as the opening `"""` when the program does
not print a leading blank line. The reader of a failing test should not have to discover that
difference by hand.

### `expect_stdout_matches`

A pattern -- or a list of patterns -- each of which must match some line of the normalized standard
output. **It is a search, line by line: any line matching passes.** It is not "the whole output
matches" (then `^` and `$` would anchor the file instead of a line, and no plan could say "a line
that starts with ...") and it is not "every line matches" -- no test wants that, and it would turn
one extra printed line into a red, which is a different assertion.

The anchor is the difference between the two most common mistakes, so both are spelled out. With
`expect_stdout_matches = ["24\\.0"]` a line containing `24.0` anywhere passes -- `width 24.0 height
7` passes. With `expect_stdout_matches = ["^24\\.0$"]` only a line that is exactly `24.0` passes,
and `width 24.0 height 7` does not. An unanchored pattern is a substring of a line; add the anchors
when the line's whole shape is what the test is about.

Use it for output whose shape is what matters and whose values are not pinned
(`^width \\d+\\.\\d+ height \\d+$`); use `expect_stdout_exact` when every line is pinned.

Three shapes are **plan errors**, refused at load with `plan:line`, and the run starts nothing:
a pattern that does not compile (`"["`), an empty pattern (`""`, which matches every line and would
be green forever), and this field together with `expect_stdout_contains`, `expect_stdout_exact` or
`expect_stdout` -- two assertions on one stdout, whose precedence is written nowhere, so the plan
states one of them.

A pattern that is legal and matches nothing is a **failing test**, and its message carries the
pattern as written, that the expression is legal, and the head of the output (twelve lines) it
matched against:

```
[FAIL] probe.missing.entry
    [INFO] expect_stdout_matches: /^never printed$/ (a legal regular expression) matches no line of the normalized stdout
    [match] pattern /^never printed$/ -- a legal regular expression that matched no line
    [stdout head] 3 of 3 line(s)
      width 24.0 height 7
      24.0
      done
```

### `expect_stdout_starts_with`

A string that the normalized standard output must begin with: what a program printed before a
fault is there, complete and in order, ahead of the diagnostic.

### `expect_output_contains` / `expect_output_not_contains`

The same substring checks on the merged output (stdout followed by stderr), for text whose
stream does not matter, such as a diagnostic's detail. `expect_output_not_contains` fails when
any of its strings appears (for example output that must not be reached).

### Diagnostic Expectations

The runner parses compiler/runtime diagnostics from merged process output and can match:

- diagnostic symbolic name
- diagnostic code
- line
- column

These fields are independent filters over the parsed diagnostic list.

### `expect_refusal`

A transform's refusal is a value, and this compares the value instead of the sentence:

```toml
expect_refusal = ["jvp cause=rule function=f uri=math:sin_d"]
```

The transform writes the machine-readable half of its reading beside the line a reader sees —
`READING_REFUSAL {"transform":"jvp","function":"f","cause":"rule","uri":"math:sin_d"}` on stderr,
from `lib/transforms/refusal_readings.h#noteRefusal` — and each entry here names the record
fields it decides: `transform` (which may be written on its own first, as in the example above),
`function`, `cause` (the named cause the transform's table spells,
`refusal_readings.h#RefusalCause`) and the place the refusal names (`uri`, `rule`, `callee`,
`construct`). A record has to answer every field an entry names; a field an entry does not name is
not compared. A value with a space is quoted (`construct="a call"`).

The `REINTERP` line is not read by the runner at all: it is what a person reads, and its wording is
kept, but it is not the criterion. A cause renamed in the table is one edit and no case changes
colour on the rename; what goes red is a case whose transform stops making the same decision.
`test/tools/reading-refusal.mjs` is the reader, and `test/tools/reading_refusal/check.py` holds the
table and the sites together (one word per cause, one site per cause, one record per printed cause).

## Verification Script Fields

Use exactly one of the following:

- `verify_script`
  Inline JavaScript verification source stored directly in TOML.
- `verify_script_path`
  Relative path to an external `.mjs` verification script.

Do not set both in the same test.

### `verify_script`

`verify_script` is for short, case-local assertions. It accepts either:

- a function expression
- a function body

Function expression example:

```toml
verify_script = """
({ input, assert, match }) => {
    assert(input.exit_code === 0)
    const found = match(/value=([0-9]+)/, input.normalized.stdout)
    assert(Number(found[1]) === 42)
}
"""
```

Function body example:

```toml
verify_script = """
assert(input.exit_code === 0)
const found = match(/value=([0-9]+)/, input.normalized.stdout)
assert(Number(found[1]) === 42)
"""
```

Available helpers:

- `input`
  JSON payload describing the executed test result.
- `assert(condition, message?)`
- `fail(message?)`
- `approx(actual, expected, tolerance?)`
- `ulp(actual, expected, bound?, bits?)` — the assertion a transcendental result is allowed to carry.
  Design principles 8.1 promises `exp`, `log` and the rest an error of at most a written number of
  ulps, "not the same bits on every device", so a case that pins such a number bit for bit asserts
  something the language never promised, and a platform-limited `known_fail` around it hides the
  real errors that come later. `ulp` answers whether `actual` is within `bound` (default 2) units in
  the last place of the **declared** value `expected` — the declared value's grid, not the
  measured one's, so a wrong answer cannot move its own tolerance — at `bits` of precision (default
  53, the `float`/f64 width; `24` for an `f32` answer). A declared zero, a NaN and an infinity are
  compared exactly, because 7.1 promises those exactly. `ulpDistance(actual, expected, bits?)`
  answers the distance itself, for the message a failing assertion should carry.

  The bound is a claim about the program, so it lives in the entry's own `desc` with its
  derivation (how many chained transcendental steps, and what the licence adds); a number chosen to
  make the case pass is not a bound. Two rules for using it: **a cross-back-end comparison's
  reference is the declared value, never another back end** — "A and B agree" is never evidence that
  a number is right, and folding a tolerance into `backends_agree` would call "both wrong the same
  way" a pass, which is the trap this rule exists to close; and **an exact operator keeps its exact
  assertion** — 7.1 promises bit-identity for `+ - * /` and `sqrt` under `#strict`, so a difference
  there is a defect on any platform and must be neither loosened nor registered.
- `match(pattern, text?)`

Important payload fields:

- `input.command`
- `input.exit_code`
- `input.signal`
- `input.timed_out`
- `input.stdout`
- `input.stderr`
- `input.output`
- `input.normalized.stdout`
- `input.normalized.stderr`
- `input.normalized.output`
- `input.diagnostics`
- `input.benchmark`
- `input.cpu_ms`, `input.cpu_limit_ms`, `input.cpu_margin_x`, `input.cpu_margin_basis` — the test's
  own CPU time (user + system; `null` where this host reports none), the line its cost verdict was
  read against, how many times the reading fits under that line, and which rule that line belongs
  to (`timeout_margin`, whose line is `timeout_ms / 4`). `cpu_margin_x` is `cpu_limit_ms / cpu_ms`, so
  1.0 is the line itself and 39 is a reading with thirty-nine times the room it needs; it is `null`
  where there is no reading, and where the reading is 0 ms (below the kernel's tick, so the ratio is
  not a number) the line and the reading are still there. The same four fields are in the test's
  `meta.json`.
- `input.case_path` — the resolved absolute path of the case: the plan's `case` resolved against
  the plan's directory, which is what the tool was invoked with. The output may repeat it (a
  graph dump names its source file), and it is absolute, so it differs between two checkouts of
  the same commit. A verify script that digests such output must replace `case_path` (or the
  absolute prefix of the case's file name) before hashing; a digest that still contains it is
  only valid in the checkout that recorded it.
- `input.repo_root`, `input.test_root` — the repository root and the `test/` root, absolute.
- `input.plan_path`, `input.test_name` — the plan file and the test's name, including a sweep
  prefix when the test is a sweep copy.
- `input.test_tmp`, `input.test_tmp_relative` — the test's scratch directory, absolute and
  repository-relative.

### `verify_script_path`

Use `verify_script_path` when the assertion logic is large or shared.

Example:

```toml
verify_script_path = "./verify/check-loss.mjs"
```

The runner invokes:

```powershell
node relative\script.mjs <payload.json>
```

The script reads the JSON payload from `process.argv[2]`.

### `verify_timeout_ms`

Optional timeout for the verification script process. Default is `5000`.

## Sweeps

A plan may list `[[sweeps]]` next to its tests. A sweep runs the tests of other plans again
under extra command-line words (`args`), with all their assertions; the copies are named
`<sweep name>:<source plan id>:<original name>` and count as tests of the plan that lists the
sweep. The source plan's `id` (its file name when it has none) is part of the name because two
source plans may both have a test called `shapes` — `feat/compile/enum` and `feat/para/handoff`
do. Without it the copies collide, and a back end waits for, and compares against, whichever
copy of its first back end ran last: the run reports a failure although every test ran.
One source test reused under two sweeps keeps two distinct copies, one per sweep name. A source
plan listed twice in the same sweep is expanded once.

```toml
[[sweeps]]
name = "poison"
plans = ["../modules", "../linear"]   # plan files or directories, relative to this plan
exclude = ["modules/onnx"]            # substrings of plan paths that are left out
args = ["--gc-check", "poison"]     # words put before the case of every copy
skip_args_prefix = "--gc-"           # leave out tests that already name such an option
timeout_scale = 20                    # their timeouts are multiplied by this
sample = 1                       # keep one test per source plan in the `sample_tier` layer (default fast)
risk_tags = ["collections", "closures", "iterators"]  # plans whose sample is larger
risk_sample = 2                       # keep two or three of those instead
```

Every test of the `camel` tool is taken, whatever it expects: a program that runs to completion
(`behavior`), a stored picture (`snapshot`), or a diagnostic, a refusal or a fault the test expects
to see (`negative`). A benchmark is left out (it carries a budget, not a property), and so is a
differential test (it compares two runs to each other, not one run to its assertions). A test
marked `known_fail` or `sweep = false` is left out, and a sweep with `args` also leaves out the
tests that do not drive a run (`check`, `inspect`, `--version`): the words go in front of the
entry file of a run, and those tests have no entry file to put them in front of.

The fast sample is risk-based. A source plan whose `tags` include one of `risk_tags` keeps
`risk_sample` tests (two or three: a collection, a closure or an iterator moves objects across
safepoints in more ways, so one sample is thin there); every other source plan keeps
`sample`. The first tests of each source plan are taken, preferring one whose program runs
to completion; without either field every copy follows the plan's layer, and with `sample`
the copies the sample did not take are the `milestone` layer -- the full sweep is a milestone run,
and `--tier milestone` is what selects those copies. A sweep's copies follow `--tier` even when the plan file that holds the sweep is named as a target (an edit to that file names it): a plain run of it starts the fast copies, `--tier slow` the sample, `--tier milestone` or `--tier all` every copy. `sample_tier = "slow"` puts the sampled copies in the slow layer instead of the fast one (`fast` is the default; the poison sweep uses `slow`). `feat/mm/gc_poison_sweep.plan.toml` is the
sweep: it checks the handle rules of the collector
against the tests of the modules, so an operator added later is covered as soon as it has a
test. A test that cannot run under a sweep (it asserts wall-clock time, or which graphs a back
end compiles) says `sweep = false` with a comment.

## What A Layer's Entry Count Is Made Of

A layer's size is quoted as one number, and one number cannot separate the entries somebody wrote
from the entries a sweep copies out of them. `node scripts/test.js --tier-report` answers that per
layer. It reads the plan files through the runner's own loader
(`test/tools/run-tests.mjs#expandSweeps`, `#loadPlanTests`, `#testTier`), so it needs no build and
no install, and `--tier <name>` narrows it to one layer:

```
$ node scripts/test.js --tier-report --tier milestone
[tier-report] tree <tip> | 366 plan files
[tier-report] milestone: 246 declared test entries / 3293 derived / 1 [[sweeps]] entry = 3539 total (93% derived)
[tier-report]   declared: 242 distinct commands (4 repeated, most launched 3 time(s))
[tier-report]   test/plans/feat/mm/gc_poison_sweep.plan.toml#poison: 3293 copies, 3241 distinct (tool, case, args, envs) commands (52 repeated, most launched 4 time(s)), 3266 distinct command+assertion pairs (27 repeated), from 177 source plan(s)
```

The first line is the commit the numbers belong to: a tree with uncommitted edits has no tip and
prints `(dirty: N files)` instead, because what it would read is that commit plus edits nobody
recorded. `--quiet` prints the layer totals without the per-sweep lines.

- **declared** -- entries a plan file's own `[[tests]]` name for the layer, back ends expanded, as
  `loadPlanTests` reads them.
- **derived** -- entries a `[[sweeps]]` entry generates out of other plans' entries.
- **the third number** -- how many `[[sweeps]]` entries those derived entries come from.

| layer | declared | derived | sweep entries | total | derived share |
|-------|---------:|--------:|--------------:|------:|--------------:|
| fast | 8624 | 214 | 1 | 8838 | 2% |
| slow | 163 | 0 | 0 | 163 | 0% |
| milestone | 246 | 3293 | 1 | 3539 | 93% |
| debug | 2 | 0 | 0 | 2 | 0% |

Measured on 2026-11-05 at `946b6f4d4`. Every number here is a reading of a commit: the same
measurement read 3272 copies (3518 entries) earlier that night and 3273 at `eacdf5b65` eleven hours
before this one, because a sweep's source set is *whatever the plans it names contain* -- a test
added to `smoke`, `modules`, `compile`, `linear`, `para`, `trans` or `consistency` adds a copy the
same day, and nothing announces it.

**A sweep's entry count is a function of the plans it names, not a constant.** Add a test to one of
those 215 plans and the milestone layer grows by one entry that day: no command reports the growth,
the `[tier]` line prints the total of whatever run somebody started, and `--tier-report` is how the
split is asked for. Whether that multiplier should be unbounded belongs to the layer's owner rather
than to the runner, and it is asked in
the review record.

### The one sweep, and what it expands to

The milestone layer's whole derived part was one entry: a `[[sweeps]]` table named `poison`.
The plan file that carried it is no longer on the tree, so this section records the reading it
produced while it was there, and the file that wrote it read:

```toml
name = "poison"
plans = ["../../smoke", "../modules", "../compile", "../linear", "../para", "../trans",
         "../consistency/attempt.plan.toml", "../consistency/faults.plan.toml",
         "../consistency/cleanup.plan.toml", "../consistency/values.plan.toml",
         "../consistency/match.plan.toml"]
exclude = ["modules/autodiff", "modules/onnx"]
args = ["--gc-check", "poison"]
skip_args_prefix = "--gc-"
timeout_scale = 20
sample = 1
risk_tags = ["collections", "closures", "iterators", "comprehension", "loops", "collect",
             "higher_order", "rules"]
risk_sample = 3
```

Its dimensions, measured through `test/tools/run-tests.mjs#expandSweeps`:

| dimension | count |
|-----------|------:|
| `plans` entries (directories and plan files) | 11 |
| plan files those entries reach | 220 |
| left out by `exclude` (`lib/autodiff/`, `lib/onnx/`) | 5, leaving 215 |
| source plans with at least one eligible test | 186 (29 contribute none) |
| eligible source tests -- one copy each | 3507 |
| tests those 215 plans declare, left out as ineligible | 1902 of 5409 (not `behavior`/`snapshot`, `sweep = false`, `known_fail`, own `--gc-` option, or not a run) |
| copies sampled into the fast layer (`sample = 1`; 14 of the 16 plans that carry a `risk_tags` tag keep 3, the other 172 keep 1) | 214 |
| copies the sample did not take -- **the milestone layer** | 3293 |

So the 93% is not a layer that grew by thousands of decisions: it is one decision -- "every
eligible test of those 215 plans runs once more under `--gc-check poison`" -- priced at 3293 runs.

**If that sweep were collapsed into one entry, the milestone layer would read 247 entries:**

```
3539 - 3293 + 1 = 247   (246 written entries + 1 sweep entry)
```

and the same arithmetic on the earlier reading is `3518 - 3272 + 1 = 247`, because the written part
is 246 in both.

### The copies are not thereby redundant, and this report does not decide that

"All 3293 copies come from one entry" and "3293 copies are 3293 claims" can both be true, and only
one of them being false makes a defect. A count of provenance cannot tell them apart, so the report
also counts what the copies launch: `(tool, case, args, envs)` with the variables resolved the way
`test/tools/run-tests.mjs#runOneTest` resolves them, and then `(command, the assertions made about
it)`.

- 3293 copies launch **3241 distinct commands**: 52 copies launch a command another copy already
  launches.
- of those, 27 also assert the same fields: **27 copies are one assertion paid for twice**.
- that is the rate the written entries already repeat at, not a rate the sweep creates: the fast
  layer's 8624 declared entries are 8469 distinct commands (155 repeated, 1.8%), and the copies
  repeat at 1.6%. The mechanism is in the source plans -- `linear.captured_writes` names one case
  once for `opt` and once for `simplify` -- and the sweep copies both halves. Fixing it in the
  source plan fixes both.

**The trap this reading exists in spite of**: count the argument lists *as written* and the same
sweep reads 2233 distinct with 1060 repeats. `${backend}` is a pass list from `test/vars.toml`
(`run_nvm`, `run_fvm`, ...), so the `.nvm`/`.fvm`/`.jit` copies of one test spell it identically
while running different pipelines. A count of the written words is not a count of what runs, which
is why `scripts/tier-report.mjs#commandOf` expands through `test/tools/run-tests.mjs#expandArgs`
instead of comparing text.

What the report cannot answer is whether 3293 poisoned runs of 3241 commands is the right price for
the handle rules it checks -- that is a ruling about design, not a reading. Nothing here cuts,
merges, re-tiers or deletes a plan entry: the layers, the plan files and every `tier` line are
exactly as they were, and the report is a measurement of them.

## Runner environment

- `CAMEL_TEST_TIMEOUT_SCALE=<n>` multiplies every test and verification timeout: for running
  whole plans under a mode that slows every program down, e.g.
  `--gc-check poison CAMEL_TEST_TIMEOUT_SCALE=20 node scripts/test.js feat`.
- Variables in the environment of the runner reach every test; a test's own `envs` win. The one
  exception is `CUDA_VISIBLE_DEVICES`, which the runner writes for a Python child that did not ask
  for the devices: see "CUDA visibility".
- `--jobs N` limits the parallel tests; it is an option of the runner process, not an
  environment variable, so a test cannot change how many of its neighbours run.
- `CAMEL_TEST_RESULTS_ROOT=<dir>` writes the run's record into `<dir>` instead of `test/results`, and
  `CAMEL_TEST_RUN_DIRS_KEEP=<n>` lowers the retention bound for that run ("Runner Output"). Both are
  knobs a check uses: the retention check runs two real runs into a scratch tree with a bound of one,
  so the pruning is watched over runs that really happened rather than over a fixture alone. The bound
  follows the record: a run whose record was moved prunes the tree it is writing to, not the checkout's
  `test/results`, which nothing in that run is adding to.
- The timeouts above apply to one test; a parallel run does not relax them, and a test whose
  time depends on the machine's load belongs alone (`parallel = false`) or in a layer a gate does
  not run: `slow` when a shared host can still carry it, `milestone` when it cannot.

## CUDA visibility

A Python test that imports a CUDA-aware library can reach a card without naming one, and then it
answers to whoever else is on the host. `torch.optim.Adam(...).step()` calls torch's
`_accelerator_graph_capture_health_check()`, which asks for the current accelerator and its current
stream and so retains the primary context of every card; `cuDevicePrimaryCtxRetain` returns
`CUDA_ERROR_UNKNOWN` (999) while another tenant holds one, and the process dies before its first
assertion. `SGD` makes no such call, so a CPU-only program's `Adam` step is green on an idle host
and red on a busy one: one test of `feat/modules/onnx` failed for a reason that had nothing to do
with the code it tested, and the same program with `SGD` in its place passed.

The runner hides the machine's devices from every Python child of a test that did not ask for them:
it writes `CUDA_VISIBLE_DEVICES=` (empty, CUDA's spelling for "names no device") into the
environment of a `tool = "python"` test process and of a `skip_unless = ["${python}", ...]`
precondition. The value is written before the test's own `envs`, so a test that names the variable
itself keeps its value; `CUDA_VISIBLE_DEVICES=-1` is the other spelling that names no device.

A test that really wants a device says so:

```toml
[[tests]]
name = "compiles_and_runs_on_a_card"
cuda_devices = true
case = "../../cases/..."
```

`cuda_devices = true` means "do not touch my Python child's devices": the runner then leaves the
machine's `CUDA_VISIBLE_DEVICES` exactly as it found it, so a test that uses several cards keeps
them, and a missing or busy card stays that test's own failure instead of something the runner
hides. Every plan tagged `gpu` declares it in `[defaults]`, because its tests exist to run against
the cards.

The default lives in the runner rather than in a pin per plan, deliberately. The protection has to
reach a plan nobody has written yet; a test's `envs` never reach its `skip_unless` process (a
precondition that stops holding is a silent skip, so a lost pin would cost coverage rather than
fail a run); a pinned value has to name an ordinal, and `CUDA_VISIBLE_DEVICES=0` cannot express
"the cards" for a test that uses several; and a `[defaults]` line or a generated copy can be
dropped without the plan noticing. The price of the default is that a device test which forgets
its declaration measures the CPU and still passes, so
`test/tools/check-cuda-visibility.mjs` refuses a Python test in a plan tagged `gpu` that does not
declare, and a test that names a card in its own `envs` without declaring.

The guard reads every plan under `test/plans/` -- the perf layer excepted, because those plans are
manual and pin inside `showcase/` -- and refuses a test that reaches Python with a CUDA-aware import
and is neither hidden (by the runner's default, by its plan, or by the case script) nor declared.
It prints how many tests it examined and fails when that number moves, so it cannot stop examining
anything unnoticed. `test/tools/selftest/cuda-visibility/` is its fixture and the runner's:
`visibility.plan.toml` runs the default, its precondition, the opt-in and a test's own value against
an untouched `node` reference, and `unpinned/` is the plan the guard must refuse, test by test.

## A card that is not device 0

A GPU test that does not name a card used to get device 0, which is a bet about the host: on a
machine other people share, the lowest ordinal is often the one a tenant has already filled.
`cuDevicePrimaryCtxRetain` then answers `CUDA_ERROR_OUT_OF_MEMORY`, the run dies with "CUDA device 0
has no free memory for a context", and that reads as a defect in the code under test. It was not
one: on the same host the same plan passed once `CUDA_VISIBLE_DEVICES` named an idle card.

So a plan that needs a card declares `cuda_free_device = true` and lets the runner choose, once per
test, after the test's `skip_unless` probe has passed:

| the host answers | what the runner does |
|---|---|
| at least one card with at least `2048 MiB` free (`memory.total - memory.used`) | gives the child the card with the most remaining memory; an ordinal tie goes to the lower ordinal: `CUDA_VISIBLE_DEVICES=<ordinal>` and `CUDA_DEVICE_ORDER=PCI_BUS_ID`; the test runs |
| cards, none with that much free | **skips** the test, with every card and its `used/total` MiB and remaining room in the reason |
| no card at all (`nvidia-smi` absent or lists nothing) | hands out nothing; the test runs as it did before, because nothing is occupied |

Three things follow from that split, and each is deliberate:

- **A skip is not a green.** The reason names the host state ("no CUDA device has at least 2048
  MiB free: card 0 ...") and the summary counts a skip as neither passed nor failed, so a run on a
  busy host looks like what it is rather than like a passed test.
- **A skip cannot hide our own bug.** Only the selection skips. Once a card is chosen the test runs;
  a driver out-of-memory on that card gets the one retry below and, if that cannot be given or fails
  the same way, is `not_run` -- never a pass -- while every other failure (including a host or
  compiler out-of-memory) stays red.
- **A host with no card is not a busy host.** Nothing is taken from anyone there, and several gpu
  plans assert host-path behaviour on the same cases, so taking a cardless machine away from them
  would lose coverage. A test that cannot hold without a device keeps saying so with its own
  precondition (`have-cuda-device.mjs`, `have-cuda-build.mjs`), which is asked with the chosen card
  in its environment.

**One of our GPU cases at a time.** The machine-wide lock is taken before the `skip_unless` probe
and the card choice, and held through the case and its verification. It covers the runner's GPU
cases -- `cuda_free_device = true`, `cuda_devices = true`, and a test whose precondition is a
`have-cuda-device` probe -- not only the tests whose card the runner chooses. On a POSIX host the
lock is `/tmp/camel-gpu-case.lock` (machine-wide, not one user's `TMPDIR`), held with `flock` so a
killed runner releases it with no lease or reaper. A host without `flock` uses an exclusive lock
file with a holder file and reclaims it when the holder pid is gone. A second case waits and prints
`[GPU] waiting for the machine's GPU case lock: <plan>/<test> (runner pid <pid>)`. That name comes
from the holder file the runner itself writes -- its case label and its own pid -- never from
another account's process table, so a plan log carries no other tenant's pid, user, start time or
command. `CAMEL_TEST_GPU_LOCK_PATH` overrides the path for the runner's own self-test.

**A driver out-of-memory gets one retry on another card.** Only a card the runner chose can be
retried: a test that writes `CUDA_VISIBLE_DEVICES` itself keeps its decision and its failure. When
the case's own output on a failed (not timed-out, not signalled) attempt contains a CUDA
out-of-memory (`CUDA_ERROR_OUT_OF_MEMORY`, `CUDA out of memory`, "CUDA device N has no free memory
for a context", ...), the runner waits two seconds (`CAMEL_TEST_GPU_OOM_WAIT_MS` is a self-test
hook; the default is the production wait), asks for a card again with the failed card excluded, and
takes the one with the most remaining memory among the others. It gives that card a fresh scratch
directory and runs the case once more. If that second attempt passes, the case is green. If there
is no other eligible card, or the second attempt is a driver out-of-memory again, the case is
**not run**: a yellow `[NOTRUN]` line, `not run: N` in the summary, neither in `pass` nor in `fail`,
and no red exit of its own; its detail names the cards and the wait. A host out-of-memory
(`FastVM compile ran out of memory`) and every non-OOM failure after the retry remain red.

The choice is written to the test's `meta.json` as `cuda_device` (`ordinal`, `uuid`, `used_mib`,
`total_mib`), because which card a result came from is not derivable from its output. A test that
writes `CUDA_VISIBLE_DEVICES` itself is left alone: its value wins, and no card is chosen for it.
When a driver out-of-memory was retried, `gpu_oom` records the card that refused, the card tried
after the wait, the wait and the attempt count; null when there was no retry.

The threshold is `FREE_MEMORY_MIB` in `test/tools/free-device.mjs`, and the bar is on remaining
memory: a card is eligible while `memory.total - memory.used` is at least that much.
`CAMEL_TEST_GPU_FREE_MIB` moves it for one run; `0` admits every card whose reading is non-negative,
so to reproduce the skip state raise the bar above the host's free memory or supply a listing in
which no card reaches it. A listing can also be supplied through `CAMEL_TEST_GPU_CARDS`, which is
what the runner's self-test does to see both answers on whatever host it runs on. Neither can turn
a red green: a listing that claims a busy card is idle only makes the test run, and then it fails
on the card.

## Snapshot Tests

Snapshot tests require:

- `kind = "snapshot"`
- `snapshot_stream`
  `stdout` or `stderr`
- `snapshot_compare`
  Currently `text_exact` or `gir_dot_isomorphic`
- `golden`
  Golden file path, resolved relative to the plan file

When the runner is called with `--update-golden`, the selected snapshot stream overwrites the golden file before comparison.

That switch reaches `kind = "snapshot"` and nothing else. The one test of the front end that
records a file of its own, `frontend.ast_snapshot`, is `kind = "behavior"` with `tool = "python"`
(it runs `test/tools/parsecheck/check.py snapshot`), and the runner never passes it `--update`: its
record is `test/plans/feat/parse/golden/ast_hashes.txt`, written by the tool. A `.cml` case added to
the tree is therefore *not* recorded by `--update-golden`, and until it is recorded the parse plan
reports it as a file with no reading. Record it with the tool itself, from the repository root:

```bash
python3 test/tools/parsecheck/check.py snapshot --update
```

Through the gate, `internal/tools/camel-remote.ps1 -UpdateAstHashes` runs exactly that on the build
host, before the plan, and brings the file back into the calling tree; `-UpdateAstHashes -Plan
test/plans/feat/parse/frontend.plan.toml` records and then verifies in one call. A lane on a
workstation that cannot build has no other way to record it, which is why the switch exists.

## Differential Tests

Differential tests require:

- `kind = "differential"`
- `compare_to`
  Name of a previously executed test in the same run
- `compare_fields`
  Supported values:
  - `exit_code`
  - `stdout_normalized`
  - `stderr_normalized`
  - `output_normalized`

The referenced test must have already run. Keep dependent test ordering explicit inside the plan.

## Benchmark Tests

Benchmark tests may use:

- `kind = "benchmark"`
- `perf_budget_mean_ms`
- `perf_budget_tolerance_pct`
- `perf_budget_platform`
  Optional string naming the platform the budget was recorded on (`local.sample` in
  `perf/fib.plan.toml`). It is provenance, not an assertion: the runner accepts it, copies it
  into the test's `meta.json`, and does not change the budget comparison with it.

The case must emit the expected JSON benchmark payload format used by the runner.

## Comparing Two Builds, Or Two Back Ends

A plan asserts what one run of a program must say. `test/tools/diff-compare.mjs` asks the other
question: **what is different between two runs of the same suite**, which is the reading a step that
is supposed to change nothing is accepted on (stage 0 of the refactor: the dispatch of passes, the
loading of source modules and the reading of rules move, and no program's behaviour may move with
them).

It is configured with *what compares to what*, and it reads three things:

- **output** -- exit status, signal and timeout always, and the printed text where the plan declares
  the text. A block that pins its output (`expect_stdout_exact` / `expect_stdout`, or a `golden`
  snapshot compared as text) declares that stream to be the program's answer, and that stream is
  compared line by line after the block's own `normalizers` (the list `test/tools/normalizers.mjs`
  defines, the same one the runner and `exemplars/check.mjs` apply), with numbers at the declared
  error bound, not bit for bit: `ulp(actual, declared, bound, bits)`, the helper a `verify_script`
  gets (`run-tests.mjs`, the block that defines `ulpStep`, `ulpDistance` and `ulp`; read from that
  file at load time, so there is one definition of the bound). The default is the licence's two ulps
  at 53 bits; a case that declares a wider bound in its `desc` names it in the configuration's
  `output.overrides`. An integer is compared exactly -- it is a count, an index or a code, and no
  licence promises those two units apart -- and a differing line that is inside the bound is
  reported as `within-bound`, not as a difference. `expect_stdout_exact` pins standard output and
  says nothing about standard error, which is where the compiler writes its own notices
  (`[INFO] <GCGraphBuild> ... staticArea=0x...` carries an address the run chose), so the stream a
  block does not pin is not compared.
  A block that asserts fragments (`expect_stdout_contains`, `expect_stdout_starts_with`), a pattern
  (`expect_stdout_matches`) or bounds inside a `verify_script` has declared that its wording is
  **not** the promise, and the tool reports it as `not-pinned` rather than comparing it: `mm.gc_pacing`
  prints `minor_pause_ms=0.11` and asserts that the peak stays inside a window, and a comparison that
  read the millisecond figure would report a difference the suite never declared. The count of lines
  that moved in those cases is reported too (`not_pinned_drifted`), because "the suite does not pin
  this text" is a choice that has a size, and a tool that silently skipped it would be hiding it.
- **the canonical form of the graph** -- the block's pipeline with its terminal scheduling pass
  replaced by `graph.pass` (default `std::gir`), compared up to isomorphism by
  `compareGirDotIsomorphic` (`test/tools/gir-dot.mjs`, the same comparison
  `snapshot_compare = "gir_dot_isomorphic"` uses). A dump that differs only in the drawing is
  reported as `isomorphic`: the same shape, so not a difference and not a silence either.
- **time** -- CPU milliseconds per run, from `test/tools/child-cpu.mjs`, the reading the timeout
  margin is judged against. **Reported and never judged**: this tool has no timing verdict.

Two configurations ship in `test/tools/diff-compare/`:

- `two-commits.example.json` -- two install roots, one build each of two revisions; the plan files
  and cases always come from the checkout the tool lives in, so the two sides are two compilers of
  the same programs;
- `backends.example.json` -- one install on both sides, each side naming the pass list it runs the
  program with (`std::nvm` against `std::fvm`, `std::jit` or `std::prl`). The block's own terminal
  scheduling pass is replaced by the side's list. The graph reading is not part of this
  configuration and says so: both sides share the front end, so the graph is the same graph by
  construction.

```
node test/tools/diff-compare.mjs --config <file.json> [--jobs N] [--limit N] [--report out.json]
```

Every `[[tests]]` block under the selected plans is one case -- the block, not the runner's
expansion of it -- and the run accounts for all of them:

```
[COVERAGE] declared=6798 compared=6424 excluded=374 measured=6424 time_only=28 plans=411 jobs=8
[EXCLUDED] n=208 tool=node: the case drives a script of this repository rather than a binary of the install ...
[EXCLUDED] n=155 tool=python: ...
[EXCLUDED] n=11  tier=debug: this tier is not run on a Release install ...
```

A block that carries `--timeit` (or `kind = "benchmark"`) is `time-only`: its standard output is a
measurement, so only the time reading applies. A block whose invocation prints no DOT is
`not-a-graph` -- a `check`, a `-E`, a `--version` -- which is a different number from a graph that
matched. `--limit N` measures the first N comparable cases; `--limit 0` takes the coverage reading
and nothing else. The exit status is 0 when no case differs, 1 when one does, 2 when the
configuration or a side is unusable.

A harness that reports "identical" for everything would pass every acceptance here, so
`--self-test` plants two differences in a scratch copy of a real case and requires the tool to see
them: a changed string literal must come out as an output difference (and not as a graph one -- a
literal is a value, not a structure), and a deleted statement must come out as a graph difference.
The tool is not a gate leg: it reads two installs that a lane built, and it is run by whoever needs
the reading.

## Fields a Kind Does Not Read

The schema is closed, but it is not kind-aware: a field spelled correctly is accepted under every
kind, and only the kind's own block in `validateTest` (`test/tools/run-tests.mjs`) evaluates it.
`compare_to` on a `negative` entry, `golden` on a `behavior` entry, `perf_budget_mean_ms` on a
`benchmark` entry that never emits a payload -- each is accepted, silent, and never read, so the
entry reads as a comparison it does not make. That is the failure this section is written against:
a plan field the runner never reads is not a test.

`negative` and `positive` are labels for `behavior` (see "Common Test Fields"): the runner has no
block for either, so a `negative` entry with no `expect_exit` (or `expect_signal`) says nothing
about failing. Which fields each kind evaluates:

| field | behavior | negative | positive | snapshot | differential | benchmark |
| --- | --- | --- | --- | --- | --- | --- |
| `expect_exit`, `expect_signal` | yes | yes | yes | yes | yes | yes |
| `expect_stdout_contains`, `_matches`, `_exact`, `_starts_with`, `_not_contains` | yes | yes | yes | yes | yes | yes |
| `expect_stdout` (legacy name of `_exact`) | yes | yes | yes | yes | yes | yes |
| `expect_stderr_contains` | yes | yes | yes | yes | yes | yes |
| `expect_output_contains`, `_not_contains` | yes | yes | yes | yes | yes | yes |
| `expect_refusal`, `expect_diagnostic_*`, `expect_cause_name` | yes | yes | yes | yes | yes | yes |
| `verify_script`, `verify_js`, `verify_script_path` | yes | yes | yes | yes | yes | yes |
| `normalizers` | yes | yes | yes | yes | yes | yes |
| `expect_no_diagnostics` | yes | yes | yes | yes | yes | yes |
| `golden`, `snapshot_stream`, `snapshot_compare` | no | no | no | yes | no | no |
| `compare_to`, `compare_fields` | no | no | no | no | yes | no |
| `perf_budget_mean_ms`, `perf_budget_tolerance_pct` | no | no | no | no | no | yes |
| `backends_agree` | only for an entry whose `backends` is a list | | | | | |
| `perf_budget_platform` | never an assertion: provenance for `meta.json` | | | | | |

Two rows are conditional on the value rather than on the kind, and both are silent:
`expect_diagnostic_name`, `expect_cause_name` and `expect_diagnostic_code` are read only when they
are truthy, so `expect_diagnostic_name = ""` or `expect_cause_name = ""` names nothing; and every
list field is a loop over nothing when it is empty, so `compare_fields = []` on a `differential`
entry compares nothing at all. A
`differential` entry with no `compare_to` is the one shape that fails loudly (`compare_to target not
found: undefined`).

**"No diagnostic at all"** is `expect_no_diagnostics = true`: the entry fails when the run recorded
any diagnostic. It stands in place of `expect_diagnostic_*` rather than joining them, because an
entry cannot both require a diagnostic and require none; an entry that does not name the field keeps
exactly the meaning it had. Before this field existed the claim could not be made, and
`expect_diagnostic_name = ""` was the nearest thing -- which is not the same thing at all: because
`[defaults]` is merged into every entry, that empty value **cancels** the name the block inherited
and then the whole diagnostic block is skipped. The entry holds no expectation, and nothing verifies
the absence. Deleting such a line is not a cleanup either: the inherited name comes back and the
entry starts demanding a diagnostic it never wanted (`match.complete` in
`consistency/match.plan.toml` was red that way when the line was deleted). Read it as "this entry
inherits nothing here", and write the absence as `expect_no_diagnostics = true` -- the reasoning and
the readings are kept in the history.

`test/tools/check-plan-fields.mjs` reads the plan tree against that table and reports every entry
that writes a field its kind does not evaluate, naming the plan, the line and the entry:

```bash
node test/tools/check-plan-fields.mjs                  # report, ratcheted against the baseline
node test/tools/check-plan-fields.mjs --enforce         # every finding fails the run
node test/tools/check-plan-fields.mjs --verify-runner    # the table against run-tests.mjs
node test/tools/check-plan-fields.mjs --update-baseline  # accept the count it just measured
```

It is a **wall** on the gate (`-Check all` in `internal/tools/camel-remote.ps1`): the check is pure
static analysis over `test/plans/**`, deterministic and a few seconds, so its exit code decides the
run. What makes that fair on the day it was turned on is the ratchet: the last accepted count lives in
`test/tools/plan-fields-baseline.json`, findings that grow past it exit non-zero by name and by
category, and findings that come down exit zero with the line that says to accept the new number
(`--update-baseline` is the only writer; a missing baseline is a red, never a pass over nothing). A
check that can only ever print is a number nobody has to answer for; the ratchet is what makes "may
not grow" a rule and "came down" a reward. `--enforce` is the stricter mode it becomes once the count
reaches zero, `--report-only` is the numbers without the exit code, and all three are one edit apart.

The report keeps the two states apart, because they call for opposite actions and used to print the
same three hundred lines. **A broken ratchet** -- the count moved, or a category did while the total
did not -- prints the entries one by one, then one line saying how many entries the two disagree on,
and exits non-zero: the set changed, the baseline has to follow, and the list is the evidence. **A
tree in agreement** -- the count is exactly the baseline's and no category grew -- prints neither the
rows nor any claim about them; the `ratchet=ok` line is the whole report and the exit code is zero.
Nothing is claimed there because nothing is known: the baseline keeps a count and per-category
counts, not per-entry identities, so with the total and every category unchanged the check has no
evidence of a disagreement to name. A list that appears on every gate is a list that gets skipped,
and a sentence that says "N entries do not match" on every green run is read as noise -- both cost
what a false green costs.

The table above is copied into that script, so `--verify-runner` fails by name when `validateTest`'s
gated blocks change: a guard whose table outlives the code it describes is the defect it exists to
catch, one level up.

**It is also a plan**: `repo/tools/plan_fields.plan.toml` (`tools.plan_fields`, slow) runs the
ratcheted tree reading as `plan_fields.tree` and `--verify-runner` as `plan_fields.table`. `-Check
all` was the only door before that plan existed, and a door somebody has to remember to ask for is
not a wall: the count moved from 331 to 333 inside one lane's merge and every gate stayed green.
The plan is the door `npm run test` opens on its own. What it must not become is a check that
rewrites its own baseline -- `--update-baseline` stays a separate command a lane runs and commits
with the fix, so the ratchet can only move down, and a red means the tree moved and nobody
accepted it.

## Performance Measurement

The plans under `test/plans/perf/` -- one plan file per benchmark, every one of them carrying the
`milestone` tier -- are measured on purpose, never by a gate. They are not in
`npm run test` (which runs `--tier fast`), editing one of them does not select it from `--changed`
(see "Selecting Plans From A Change"), and no CI job runs them: the only tooling that runs them is
the plan runner, with the plan file named as its target. That is the policy, not an
oversight: `agents/test.md` treats the perf/timeit plans as heavy -- they saturate every core for
minutes and are worth running only at a milestone, by a maintainer, on a quiet machine -- and the
performance notes record what running the whole layer on a shared host would cost. The price of
the exclusion is that nothing notices a performance regression, so the
measurement has one manual entry point:

The count guards that used to sit here, `step_counts` and `reduce_layout_counts`, assert the
operator calls one round of the step issues and the blocks `sum_to` allocates. A count is the same on
every machine, so they are functional plans (`feat/step_counts`, `feat/reduce_layout_counts`)
and a build host judges them; the measured halves stay here.

```bash
node scripts/perf-gate.mjs --list        # every plan of the directory, what each measures, and why it is in or out
node scripts/perf-gate.mjs               # measure the gateable subset and print the numbers
node scripts/perf-gate.mjs --reps 9
node scripts/perf-run.mjs --camel <install>/bin/camel   # the ratio gate: measure, write the table, judge by ratio
```

`--list` prints the classification of every plan in that directory and the kind of each refusal
(a repetition that costs minutes, a measurement that only means anything inside its own run, or the
policy `agents/test.md` quotes), and the classification is checked against the directory itself: a
plan added under `test/plans/perf/` cannot go unclassified or be classified twice without `--list`
saying so. It says so before it prints anything and exits 2. The ten plans that were unclassified for
a while (`docs_links`, `gc_tools`, `gemm_library_status`, `instruction_counts`,
`instruction_counts_load`, `merge_sort_pure`, `reduce_layout_counts`, `rq2_c1`, `showcase_c3`,
`showcase_d4`) are now refused by name, so `--list` names all 25 plans of the directory and exits 0.

`node scripts/perf-gate.mjs` measures only the plans whose commands can be repeated often enough:
today `perf.startup` (a few seconds per repetition) and `perf.fib` (about 11 s); every other plan is
refused by name with the kind `--list` prints. Running one of those stays a milestone decision: name
the plan file to the runner yourself.

How the numbers are read:

- one fresh `camel` process per repetition, with the repetitions interleaved and the order rotated;
- the wall clock, and on Linux the child's own CPU time (user+system, from `/proc/self/stat`).
  A case whose CPU median is at least 250 ms is read on CPU, which does not grow when the host
  is busy; the millisecond cases are read on the wall clock, where the spread is the protection;
- the median and its p10..p90 spread per case, and the host's 1-minute load.

It has no verdict. A red is the ratio gate's to say and there is only one gate: `node
scripts/perf-run.mjs` measures the same plans around the native anchor, writes
`test/selection/perf-ratios.json`, and judges a case by how many times larger its ratio to the anchor
is than the recorded one. A round it cannot read -- the host carrying more work than it has cores, or
the anchor moving past the table's drift limit -- is reported and never red. That single criterion
is why the old baseline of medians and the threshold on them are gone: two gates on one host is one
answer too many, and the ratio is the one that survives a busy machine.

`test/selection/perf-ratios.json` is the ratio gate's table, not a ceiling: the ratio of every case
to the anchor in the round that wrote it, with the anchor reading and the limits. The header records
where the round ran -- hostname, core count, the 1-minute load and the tree's commit -- because a
reading taken on another machine is not "a little slower": `loadClassOf` calls it not comparable, with
the reason `'host'`, and `perf-run.mjs` refuses to judge or write a table for a round it cannot read.
The
performance notes have the cost of each plan and the evidence for the
split. The plans left out keep the measurement they already have: `perf.startup` keeps
`declaration.cost`'s per-declaration figure and structural assertion (its absolute CPU ceiling
retired with the field, and the 30% compile-work share with the rule), `perf.gc`
asserts what must not grow with the length of the run, and the showcases compare against PyTorch.

A plan in any layer may carry the same unit on one test: the runner reads the test's own CPU time
through `test/tools/child-cpu.mjs`, records it against a quarter of its `timeout_ms`
(`TIMEOUT_MARGIN` above) and does not judge it, with `timeout_ms` left as the liveness bound. That is
the form for a test whose wall clock is the host's, not the test's: `modules.autodiff/benchmark_gradients_vs_torch`
reads 943-979 s of its own CPU against 127-211 s of wall clock, and it used to be red on the
runner's `TIMEOUT_MARGIN` for that reason alone — the class of red a timing bound on this layer
no longer produces.

### A Quiet Window For A Startup Comparison

The ceilings above answer "is the compiler slower than its own budget". They cannot answer "did
this change save 2 ms", which is what a change to the startup path asks: the standard library's
three passes over `prelude.cml` and the modules they pull in are 6.76 ms of a 12.24 ms run, read
as phase CPU time in the window those figures come from (the declarations are 55% of that run), and
the size of a change there is a difference between two builds, never a value against a bound.

The sections above say child CPU time "does not grow when the host is busy". That holds for the
commands judged there, whose CPU is hundreds of milliseconds of real work; it does not hold for a
phase-level reading of a few milliseconds. Three readings of the same work, on this host:

| reading | value | provenance |
|---|---:|---|
| `declaration.cost`, per declaration (294 declarations, 21 rounds) | 152.9 us | load 101.9 / 102.2 / 104.7 |
| the same reading as `perf.startup` records it (`test/plans/perf/startup.plan.toml`) | 27.5-28.5 us | its record, at load 68-112 |
| `declare prelude`, phase CPU, self time, 15 runs of one command | 1.80 / 1.95 / 3.06 ms (min / median / max) | load 79.9 / 87.0 / 96.7 |
| the phase sum of those same 15 runs | 9.86 / 11.02 / 15.40 ms | same window |

The first two rows are one measurement a factor of five apart, at a load the record calls quiet and
this run does not: either the CPU clock stopped describing the work at that load, or the two host
images are not comparable. The last two rows settle what that means for a comparison: one command,
one window, nothing changed between the runs, and its own reading moves by 1.7x for one phase and
1.6x for the whole compile. A change that claims 2 ms claims less than the spread of the instrument
that measures it.

#### The protocol

1. **Probe.** Read the 1/5/15-minute load. The window is open when the 1-minute figure is inside
   the band the perf gate uses (`baseline + 2 + 10%`), on a machine whose core count matches the
   one the baseline was seeded on. Print the three figures beside every number the run reports:
   they are provenance, not an excuse.
2. **Calibrate a build against itself.** Run the *same* binary twice, interleaved with itself,
   medians over the same samples the comparison uses. That difference is the floor of what the
   window can resolve.
3. **Interleave the two builds.** One fresh `camel` process per repetition, the order rotated each
   round (the rotation `scripts/perf-gate.mjs` already uses), N samples of R runs each, medians
   and p10..p90.
4. **Read the phase table, not only the total.** Phases come from `--time-phases` (`cpu_ns` per
   phase, `kernel/utils/phase_timer.cpp`); a saving is claimed against named phase rows, and the
   report says which rows moved and by how much or says nothing.

#### The verdicts, and "it cannot be resolved"

Three verdicts, and the third is a result: **faster**, **slower**, **inconclusive**.

- `inconclusive` is written when the medians' p10..p90 spreads overlap, or when the floor from
  step 2 is at least as large as the effect claimed, or when the load left the band. It reads
  "measured at load N, cannot resolve X ms". It is never rounded into a pass, and never into a win.
- A change whose own cost is of the same order as what it saves is reported as **unresolvable on
  this instrument**, with both figures. That is not hypothetical: a cache of the parser's product
  in this repository's record cost 0.50 ms to read an entry back against 0.35 ms to compile what
  the entry stood for, on a 12 ms run. A load band would have hidden it; the phase table did not.
- A green `npm run test` says nothing about any of this. The fast layer carries no ceiling of this
  size, and `perf.startup` (milestone tier) carries absolute ceilings, not a difference.

## Variable Expansion

`args` tokens support `${name}` interpolation from:

- `test/vars.toml`
- the implicit `${case}` variable
- the implicit `${test_tmp}` variable, described under "Test scratch"
- the built-in `${python}` variable: the active virtual environment's interpreter, else `python`
  on Windows and `python3` elsewhere (`test/vars.toml` may override it)
- the built-in `${camel}` variable: the compiler of the build under test
  (`out/<tag>/bin/camel[.exe]`, the path the runner prints and records in `summary.json`). A test
  whose program starts a compiler names the install with `--camel ${camel}`: an explicitly named
  install travels as a command-line argument, never as an environment switch; `CAMEL_HOME` is the install location's
  convention and stays

Rules:

- a token equal to `${name}` may expand to one string or many arguments
- embedded `${name}` inside larger text must resolve to a scalar string
- missing variables are errors

`${test_tmp}` is also expanded in `envs` values and in the `expect_*` string fields, so that a
test can name its own output path in an assertion about what a program printed.

## Test Scratch

Every test runs with its own fresh scratch directory, exposed three ways:

- `${test_tmp}`: its repository-relative path with forward slashes
  (`tmp/test/run-<pid>/<plan>/<test>`; the root is one per runner process)
- `CAMEL_TEST_TMPDIR`: its absolute path in the child process environment
- `test_tmp` / `test_tmp_relative`: the absolute and repository-relative paths in the
  `verify_script` payload (`input.test_tmp`, `input.test_tmp_relative`)

A test that writes a file writes it under `${test_tmp}` (or `CAMEL_TEST_TMPDIR`), never under a
fixed path that an earlier test or an earlier run could have written. The directory is removed
after the test; the run's root (`tmp/test/run-<pid>`) is removed when the run succeeds, and is
kept, with its path printed (`[INFO] test scratch kept: ...`), when it fails. Nothing else under
`tmp/test` is cleared: a file another run keeps there survives, which is what lets two runner
instances run at the same time without seeing each other's files. A case run outside the runner
(a benchmark, or a direct `camel` command) may keep its older fixed path as a fallback when
`CAMEL_TEST_TMPDIR` is unset; the examples and mnist cases take it through
`get_env('CAMEL_TEST_TMPDIR') ?? ''`, and the ONNX pass rows name their model file with the pass
parameter `out` (`onnx::export_model out="${test_tmp}/..."`).

**A test's own program runs from the checkout root, and a program that starts other programs must
give them a directory of their own.** That is the rule this section is about, stated twice because
the two halves are what a defect of 2026-11-16 got wrong. `${test_tmp}` is a *repository-relative*
path, so a program the runner starts anywhere but here resolves it one level too deep: measured with
the child's cwd set to its scratch directory, `feat/modules` went from 3 failures to 98, and every
one of the 95 new ones was `ENOENT .../tmp/test/run-<pid>/<plan>/<test>/<file>` -- the file had been
written under `<scratch>/tmp/test/...` while the verification script looked for the absolute path.
So the runner keeps `cwd: REPO_ROOT` (`runOneTest`), and the second half carries the weight: one gate
of the whole `feat` tree left fourteen files in the repository root -- twelve models from
`test/cases/modules/onnx/ort_*.cml` (saved with `save<out: 'affine.onnx'>` and similar literals) and `子 目录/嵌套 文件.txt`
and `数据 文件 🐪.txt` from `env_paths.cml`, which writes beside `get_cwd()` -- because
`test/plans/repo/tools/plan_refs_sweep.plan.toml` starts one `camel` per case in the tree
(`scripts/check-plan-refs.mjs`) and those 3,844 case programs were executed from the checkout root.
That script now runs each case in a directory of its own under `CAMEL_TEST_TMPDIR`, removed with the
case: what a case writes lands where the test's other output goes and goes with it. The sweeps
(`scripts/check-plan-refs.mjs`, `scripts/check-plan-slots.mjs` and `scripts/check-arrangeable.mjs`)
name their module cache root in that scratch too (`--cache-dir`): a case that imports a module under
`test/cases` would otherwise write `__cmc__/<stem>.cmc` beside the module's source, in the checkout.
Any other harness that runs case programs owes the same, and a harness that starts `camel` itself
gives it a cache root of its own for the same reason: a `camel` without `--cache-dir` writes beside
the installed standard-library sources when a container is missing or answers a key differently, and
that is the install every later case reads. The `[CACHE]` line after `[TREE]` fails a run that wrote
there and names the files.

**A program's own save can choose its directory.** `save<out: p>` takes a runtime path, so a case can
go further and take `get_env('CAMEL_TEST_TMPDIR') ?? ...`: `test/cases/modules/std/env/unicode/env_paths.cml`
writes beside the scratch directory when the runner gives it one and beside `get_cwd()` on a direct
run. A case whose model name is a literal (`ort_*.cml`: `save<out: 'affine.onnx'>`, and similar) is
safe because every harness starts it in a directory of its own -- the python drivers in a
`TemporaryDirectory()` (`cwd=` on the child), the sweep in its per-case directory -- and not because
of anything in the case. On the pass side, `out` is the pass parameter (`camel x.cml onnx::export_model
out=model.onnx`), not a value in the program.

What a *user* sees: `camel x.cml onnx::export_model out=model.onnx` and a program's
`save<out: 'model.onnx'>` both write to the directory the user ran in. The exporter resolves both
paths against the process's current directory, and the rule above only changes where a test's
programs are started. A `skip_unless` precondition also runs from the repository root -- it is
a command a plan writes against the checkout, not a test's own program.

## Field Constraints And Style

- A field must be one this document defines. The runner rejects an unknown key (and a known key
  of the wrong type for the fields it types) with an error naming the plan file, the test and
  the key; fix the plan, do not work around the runner. A new field is added to the runner and
  to this document in the same change, so the next plan can rely on it.
- **`args` is checked against the CLI's own option values at load.** `--gc-check`, `--gc-stress`
  and `--gc` take a closed set of words, and a plan that names anything else is a **plan error**:
  the run prints `[PLAN ERROR] <plan>:<line>: test '<name>': <word> -- <what the option takes>`
  and starts nothing (exit 2). It is not a failing test, and must not be read as one: the CLI
  refuses the word while parsing, so the exit code it produces says nothing about the program the
  test runs. Six entries of `test/plans/feat/linear/jit_framed.plan.toml` were investigated as a
  GC defect over `--gc-check verify=1` before anyone read the option.
  The values are `moves, poison, config, verify=before|after|both` (also `pre`, `post`) for
  `--gc-check`; `kind=minor|major|both, alloc=<n>, safepoint=<n>` for `--gc-stress`; and
  `generational|gen|1|mark-sweep|marksweep|0` for `--gc`. The table lives in
  `test/tools/cli-arg-domains.mjs`, which reads those values out of `tools/camel-cli/config.cpp`
  and `kernel/core/mm/mm.cpp` and fails when either side moves (`cli.arg_domains_match_the_cli`).
  Compound values (`alloc=3,safepoint=1,kind=major`, `poison,verify=both`) and pass parameters
  (`std::opt safe_fp=true`) are not run options and are left alone.
- Prefer explicit `expect_exit = 0` for successful behavior tests.
- **`null` is not an exit code; it is the absence of one.** A run can end without an exit code in
  three ways, and the failure line says which:
  `expected exit 0, got signal SIGSEGV (rc=139, 0.03 s)` (the shell's `128 + n` for the signal),
  `expected exit 0, got timeout after 30000 ms` (only a real timeout says this), and
  `expected exit 0, could not start: <message>` (the process never existed). `[SUMMARY]` keeps the
  first two apart as well -- `, timed out: <n>` and `, killed by a signal: <n>`, printed only when
  one happened -- because a crash reported as a hang sends the reader to the wrong instrument: a
  0.03 s SIGSEGV was read as a timeout for two rounds. A timeout count is followed by the batch it
  is a part of (`timed out: 6 (of 8 first-pass timeouts)`): the count is the cases still red on a
  timeout when the runner stopped asking, and the batch is the cases whose first attempt the bound
  killed and which were given a second one, so the two numbers sit four characters apart and say
  which questions they answer.
- Prefer `verify_script` over `verify_script_path` for short, local checks.
- Prefer `verify_script_path` for reusable or multi-test logic.
- Do not encode final pass/fail semantics only inside Camel output like `"ok"`.
- Print observable runtime state from the case, then assert on it externally.
- Keep `name` stable; logs and differentials depend on it.
- Keep `normalizers` intentional. Over-normalizing can hide real regressions.
- When a snapshot pins a compiler-internal counter (an origin id, a node's slot, an index into a
  table), compare the *identity* the counter stands for, not the number. A normalizer that
  renumbers the counter by first appearance (`normalize_origins`, `normalize_node_ids`) keeps the
  relation the counter states and stops reddening when unrelated code moves the allocator; a
  counter that *is* the artifact under test (an exported operator list, a growth budget, the node
  count a pass reports) stays exactly as printed.

## Migration Note

`verify_js` is deprecated. Use:

- `verify_script` for inline JavaScript
- `verify_script_path` for external scripts

`expect_stdout` is the older name of `expect_stdout_exact`; both are supported and compare the
whole normalized standard output. New tests use `expect_stdout_exact`.
## 层、后端与自带列表

一个文件的层不高于命令行的层才跑（`fast ⊂ slow ⊂ all`），点名的计划文件也按层读。
实际跑的后端是条目声明的后端与命令行所选后端的交集；条目没写就取命令行，命令行没写时，`--changed` 碰到后端实现就是全部后端，其余是 `test/vars.toml` 的 `default_backend`（`std::run` 在没有写 pass 时取的那个后端）。
被排除的每一条按原因计入 `skip`（`后端未选`、`层未选`），绝不并进 `pass`。
A reading of this page reads no case: prose is not a back end, and a change to it is read on
the default back end alone.
