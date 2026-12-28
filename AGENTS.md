# Agent Development Guide

This file is the entry point. Read the detailed rules under `agents/` before making changes.
For any branch, merge, rebase, or release task, you must read `agents/branching.md` first and follow it exactly.
In particular, before any `develop` -> `main` release merge, you must confirm the release version, confirm the next development version, and confirm the `changes.log` release-note content with the user.

## Why Camel exists (read before designing anything)
Hardware is becoming more heterogeneous and more parallel, and a language that is to be a generation ahead in what it can express cannot be a patch on the imperative model. Today's compilers and ML systems already work on graphs (JAX, XLA, MLIR), but there the graph is recovered from imperative code: order comes from the order of writing, a `yield` hides inside control flow, a `map` is a black box that calls back into the engine. Every place the system cannot see through is a place it cannot move to another device, run in parallel or fuse. Camel turns this around: the graph is the program, and there is order only where it is needed -- from data dependence and from conflicting accesses to the same resource, never from the order of writing.

The working criterion that follows: whatever decides which part of a graph runs, when, and whether, is on the graph as structure the engine and the passes read directly. A mechanism that hides it in an operator, a runtime callback or a name table is the thing to avoid, however convenient. When designing, first ask what the construct is on the graph; do not carry over an imperative mechanism (suspension, jumps, signals, polling) and look for its graph form afterwards.

## Design Principles and Architecture (read first)
- Anyone, human or AI, who changes semantics, passes, schedulers, the exporter or autodiff must read `docs/design-principles.cn.md` first (English translation: `docs/design-principles.en.md`; the Chinese file is authoritative).
- It is normative: when it conflicts with the code, with other documents or with a test result, it prevails, and the conflict is recorded as a defect or a to-do. Do not change semantics to make a test pass.
- Questions it lists as undecided, or does not cover, go to the language author. Do not decide them ad hoc.
- Where the documents are: topic designs under `docs/design/` (start at `docs/design/README.cn.md`), implementation notes under `docs/internals/`, the language and library reference under `docs/reference/`, the tutorial under `docs/tutorial/`. All of them are written against the design; where the code differs, that is recorded as work to be done, not copied into the document. A design ruling that lands changes the principles, the topic document and the reference together.
- `docs/internals/` is the target shape of the code (start at `docs/internals/overview.cn.md`). Before fixing a defect, find out whether that design keeps or replaces the mechanism it lives in, and fix it the way `agents/refactor.md` says for that case. Do not patch a mechanism that is being replaced. A change to a component's boundary or invariant changes its page in the same commit.

## Core Rules
- Runtime shell: Windows PowerShell.
- Use `;` to chain commands. Do not use `&&`.
- Prefer the repo build commands documented below.
- Follow the refactor, test, commit, and branching rules in `agents/refactor.md`, `agents/test.md`, `agents/commit.md`, and `agents/branching.md`.
- Collaboration lanes use the worktree pool described in `internal/collab`; outside that agreement, do not create additional git worktrees unless the user explicitly asks for one.
- When preparing a commit, describe the common purpose of the entire staged set, not just the most recent edit.
- Merge commits must also summarize the integrated content itself; do not use vague merge-action-only subjects.
- For branch, merge, rebase, tag, or release work, treat the process as stateful and sequential: do not continue past an unexpected state until you have re-checked the repository and confirmed the next step.

## Build And Runtime
- Standard build: `npm run build`
- Debug build: `npm run debug`
- Profiling build: `npm run profile`
- Build artifacts land in `out/latest/bin/`; executable is `camel.exe`.
- Do not modify or replace build artifacts manually.
- Use only the build commands above. They handle artifact synchronization and ensure you run the latest binaries.
- Required dynamic libraries: `libcamel.dll` in the full-host shape; with `CAMEL_COMPONENT_SHARED=ON` (or `-Env CAMEL_COMPONENT_SHARED=ON`) the core is `camel-kernel.dll`, `camel-std.dll` and `camel-compiler.dll` (or `.so`/`.dylib`) instead.
- `CAMEL_HOME` must point to the installation root, including `bin`, `lib`, and related directories.
- `CAMEL_STD_LIB` overrides the stdlib location.
- `CAMEL_PACKAGES` adds extra module search roots and uses `;` separators on Windows.
- Runtime DLLs for `out/.../libs/` come from `src/stdlib/sdks/python3xx/` after `collect-out`.
- `sync-python-sdks` copies `python3xx.dll`, `python3.dll`, and `vcruntime140*.dll` into the SDK cache.
- If SDK DLLs are missing, the build falls back to `VIRTUAL_ENV`, `CONDA_PREFIX`, or `python` on PATH.
- CMake build uses SDKs first; if the SDK root is missing, it falls back to the active virtual environment.
- SDK sync is manual: `node scripts/sync-python-sdks.js <python-archive-root>`.

**PowerShell example:**
```powershell
$env:CAMEL_HOME = "project-root\out\latest"
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"
```

### Logging (CLI and builds)
- Default: no `-l` / `-v*` flags means the global threshold is `fatal`; logs go to stderr when enabled.
- Levels (`--log-level`): `fatal`, `warn`, `info`, `debug`, `trace`, `off`.
- Shortcuts: `-v` -> `warn`, `-vv` -> `info`, `-vvv` -> `debug`, `-vvvv` -> `trace`.
- Scope filtering: `--log-preset none|wall|extra` and `--log-include a,b,c`.
- In `npm run build` (`NDEBUG`), `CAMEL_LOG_DEBUG` / `CAMEL_LOG_TRACE` sites are compiled out.
- Low thresholds can flood output on workloads such as `fib 30`.
- Logging flags must appear before the target file; arguments after the target file are interpreted as passes.
- Use build mode for routine verification; raise thresholds only when diagnosing.
- Start with small inputs when debugging and use `Select-Object` when output throttling is required.

## Pass Execution Model
- Canonical syntax: `camel xxx.cml pass1 pass2 ...`
- `std::run` is the fallback pass when no pass is specified or when specified passes complete without yielding an empty graph: it is "run this program", an alias of a scheduling pass whose target is `.opencmlrc`'s `passes.run` (`std::fvm` when the configuration names none; a target that is not a scheduling pass is refused before anything runs). Write `std::nvm`, `std::fvm`, `std::jit` or `std::prl` when which back end runs the program is the point.
- Pass settings are pass parameters, not environment variables: `key=value` words after the pass name, with no parentheses (`std::opt safe_fp=true`, `std::jit hot_threshold=0`, `std::prl bytecode=false`, `onnx::export out=m.onnx`). The declared type decides how the value is read (design principles 10.3): a `string` parameter takes the word as written and needs no quotes, a `bool`/`int`/`float` parameter takes a constant expression, and a value with spaces is quoted by the shell. A pass is a function declared in the standard library (`src/stdlib/std.cml` for the core's, `with <...>` for its parameters); see `docs/cli.md`, "Pass parameters".
- `std::` is for the core's own passes; a module's passes use the module's name (`tiles::compile`) and the module registers them (`registerModulePass`). The pipeline is composed explicitly: importing a module never adds a pass, and a library whose pass is a precondition diagnoses the missing pass and names it.

## Test Execution
- Main entry: `node scripts/test.js`
- Test plans live under `test/plans/`; you may pass either a single `*.plan.toml` file or a plan directory.
- When adding a new feature or a new test case, first run the relevant case manually from the command line and inspect the execution flow and stdout/stderr directly before relying on the plan runner. Only add or refine automated `verify_*` logic after the manual run confirms the observable behavior you actually want to lock in.
- `npm run test` runs the **fast** layer of `smoke` plus all `feat/**` plans, in parallel (one test per core).
- `npm run test:all` runs the `all` layer: every plan and test under `test/plans/`, including
  `perf/**` and the slow tests. An entry that needs another build says so itself
  (`build = ["debug"]`, `build = ["profile"]`) and is skipped with that reason, so a Release run of
  `all` reaches every entry and starts the ones its build can answer.
- `--jobs N` sets the parallel width; `--jobs 1` reproduces the serial run.
  `--tier fast|slow|milestone|all` selects a layer (default `fast`) for a directory or the
  whole tree; a plan **file** named as the target is read at the layer too (`--tier all` for every entry). Those
  four are the whole set (`test/tools/run-tests.mjs#TIERS`) and
  `test/tools/run-tests.mjs#selectTier` is the selection; a `tier` written on a plan is only the
  default for its tests (`test/tools/run-tests.mjs#testTier`), and an old label such as `smoke`,
  `feat` or `benchmark` is read as `fast`.
- `node scripts/test.js --changed` runs the plans a change touches: directory rules in
  `test/plan-selection.json` first, file rules second; base the merge base of `HEAD` and
  `origin/integration` (`origin/develop` when that cannot be read), override with `CAMEL_TEST_BASE`;
  the first line names the base and its commit.
- The plan file format (`tier`, `cores`, `build`, `[defaults]` and the `verify_*` fields) is documented in `docs/test-plans.md`.
- In the collaboration lanes, builds and plan runs go to the build host through `internal/tools/camel-remote.ps1`. The merge gate is the fast layer run there, not GitHub Actions; see `internal/collab`.
- Prefer passing the target explicitly instead of adding new `npm run test:*` aliases.
- Shorthand targets such as `smoke`, `feat`, `all`, `parse`, `compile`, `opt`, `trans`, `linear`, `para`, `modules`, and `perf` resolve to the matching plan directories. The whole plan tree is `all` (`--all`, or the `test/plans` directory itself); `.` is not the whole tree: the leading dots of a target are stripped, so `.` is the bare name `feat`, i.e. `test/plans/feat`.
- Direct examples:
```powershell
node scripts/test.js test\plans\smoke
node scripts/test.js test\plans\feat\para
node scripts/test.js test\plans\feat\linear\recursion_and_calls.plan.toml
npm run test -- perf.para
npm run test -- feat.trans.macro
node test\tools\run-tests.mjs --update-golden test\plans\smoke\core.plan.toml
```

### Common Passes

| Pass | Description |
|------|-------------|
| `std::gir` | Translation pass: prints compact GIR DOT with semantic metadata and hands the graph on |
| `std::rgir` | Translation pass: prints rich GIR DOT with Graphviz styling and hands the graph on |
| `std::agir` / `std::argir` | Translation passes: `std::gir` / `std::rgir` with boundary roles (scalar boundary, branch contract, effect, export capability) from the node-role registry: a `role` attribute and legend, with fill colors in the rich variant |
| `std::jgir` | Translation pass: prints versioned JSON GIR with explicit graph references for tooling and hands the graph on (`canonical=true` prints the form two graphs are compared in; `egraph=true` writes the document `egraph-serialize` reads) |
| `std::cpp` | Translation pass: prints the program as standalone C++ source and hands the graph on |
| `std::nop` | Drops the graph without executing it: returns an empty graph and has no effect |
| `std::opt` | Rewrite pass: the standard optimization pipeline |
| `opt::fold` / `opt::cse` / `opt::dce` / `opt::inline` | Rewrite passes written in Camel (`src/stdlib/opt.cml`); each has a C++ counterpart under `std::cxx::`, and `test/plans/feat/opt` compares the two |
| `std::cxx::saturate` | Optimization pass: saturates the standard rules library and leaves the state where a value has several writings, extracting nothing; `std::gir` / `std::rgir` / `std::jgir` draw that state as one dashed cluster per class, and mark the writing extraction would take |
| `std::stats` | Prints `GRAPH_STATS {json}` (graphs, nodes, edges, operators, calls, closures, branches) and passes the graph on unchanged |
| `std::run` | Scheduling pass: runs this program -- the fallback when no pass is written; its target is `passes.run` from `.opencmlrc` (default `std::fvm`) |
| `std::nvm` | Scheduling pass: executes on the node VM linearly, then returns an empty graph |
| `std::fvm` | Scheduling pass: high-performance bytecode VM, returns an empty graph |
| `std::jit` | Scheduling pass: JIT-enabled bytecode VM, returns an empty graph |
| `std::prl` | Scheduling pass: parallel scheduler, returns an empty graph |
| `std::cxx::inline` | Optimization pass: inlines small functions into larger graphs to reduce call overhead; returns an optimized graph |

### Graph Inspection Preference
- Prefer `std::gir` when inspecting graphs in terminal output, snapshots intended for AI review, or structural debugging where visual styling is noise.
- Use `std::rgir` when Graphviz-oriented styling, shapes, sizing, or richer rendering metadata is specifically needed for human visualization.

### Examples
```powershell
camel fib.cml std::rgir std::nop
camel fib.cml std::gir std::nop
camel fib.cml std::cxx::inline std::fvm
```

## Priority
- If a rule here conflicts with a detailed note in `agents/`, treat this file as the entry point and the detailed file as the working instruction set.
