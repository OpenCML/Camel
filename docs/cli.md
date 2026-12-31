# Camel CLI User Guide

[中文简体](cli.cn.md) | English

    camel [options] [<target file>]
    camel <command> [command-options] <target file>

For the default run command, the input file may be given as a positional argument or via `--input <file>`. At least one is required.

A command line that cannot be honoured — an unknown option, an invalid value, an impossible combination (`--timeit` with `--profile`) or a missing input — is reported on standard error and the exit code is 1; it never runs with a default.

## Global Options (logging)

Logging is configured via a **global severity threshold** and optional **scope filters**. Output is written to **stderr** when logging is active (threshold not `off`). If nothing is set, the default threshold is **`fatal`** (only fatal-level lines).

### Threshold

- `-l`, `--log-level <level>`: `fatal` | `warn` | `info` | `debug` | `trace` | `off`  
  Messages at or above the chosen level are eligible to print (e.g. `warn` allows `warn` and `fatal`).
- Shortcuts (same as setting `--log-level`):
  - `-v`, `--verbose` → `warn`
  - `-vv` → `info`
  - `-vvv` → `debug`
  - `-vvvv` → `trace`

If both `--log-level` and `-v*` appear, the **last** one on the command line wins.

### Scope filter (after threshold)

- `--log-preset <none|wall|extra>`: Restrict logs to documented scope prefix sets (`none` = no preset filter).
- `--log-include <scopes>`: Comma-separated scope prefixes; when set, **overrides** the preset list for filtering. A log line’s scope must equal a prefix or start with `prefix.` .

**Note:** In **release** builds of `libcamel`, `debug` and `trace` **macros** are stripped at compile time, so `-vvv` / `-vvvv` / `--log-level debug|trace` will not show those lines even though the CLI accepts them. Use a **debug** build to see them.

---

## Main Execution (Default Behavior)

Executes the specified `.cml` file or directory as the entry point. **Input file** must be provided either as a positional argument or via `--input <file>` (at least one required).

- `--input <file>`: Input file path (alternative to positional; use with `--passes` to avoid ambiguity)  
- `--passes <list>`: Comma-separated pass list (e.g. `--passes std::gir,other`). Each pass is followed by its parameters as `key=value` words; a comma separates passes, not parameters. If omitted, first positional is file, rest are passes. A pass may take parameters: `std::opt safe_fp=true` (see "Pass parameters")  
- `--timeit <pass>/<N>`: Measure one pass `N` times from a fresh graph; text mode prints samples plus a compact summary table, while `--output-format json` emits structured benchmark data. A run that fails names the 1-based number of the iteration that failed: text mode prints it in a `[timeit] i/N ... failed` line, and JSON mode writes one timeit object with `"iteration"`, the diagnostics (or a `"failure"` sentence when there are none) and the samples that completed before the failure. A program that did not compile is a failed run in the same way: the diagnostics are reported, no elapsed time is recorded for that iteration, no summary is printed, and the exit code is 1.
- `--dump-after-each-pass <dir>`: Write the graph before the first pass (`00_input`) and after each pass that returns a graph (`NN_<pass>`, `::` written as `.`) into `<dir>`: a readable DOT (`.rgir.dot`, the `std::rgir` format with `origin`/`span`/`srcfile` per node) and the `std::stats` counters (`.stats.json`). A scheduling pass consumes the graph and leaves no snapshot after it; a translation pass hands the graph on, so it gets one. Compare two snapshots with `python tools/graph-diff/graph_diff.py BEFORE AFTER`  
- `--time-phases`, `--time-phases=<file>`: Write the wall-clock time of each phase of the run (start-up, parse, GCT, GIR, each pass, teardown; one entry per module and per pass) as one JSON object to standard error, or to `<file>` (the file is joined to the option with `=`, so that the program after it is never taken for the file). With the counting allocator shim preloaded (`test/tools/allocshim`), each phase also carries its heap allocations. The environment variable `CAMEL_TIME_PHASES=<file>` does the same for every command. Off by default and free when off; each entry names the phase and carries its wall-clock time and its CPU time (user + system, `cpu_ns`; `-1` where the platform has no such accounting — the wall clock follows the host's load, the CPU time does not), and with the counting allocator also its allocations, bytes and peak.
- `--no-cache`: Compile every unit and use no cache file. The module cache (`docs/design/modules/cache.cn.md`) is on unless this is given, and one option turns off both sides: a run that may not read what was written may not write what it will not read. What the cache answered for each unit is in the `--time-phases` report, as one row per unit named `cache.miss` (the row says the unit was compiled from its source), `cache.disabled` (this option), or, once the writer lands, `cache.hit`; a row names the unit's fate, not a duration.
- `--cache-dir <path>`, `--cache-dir=<path>`: Where the module cache writes and the first place it reads. The default is `__cmc__/<stem>.cmc` beside the source; with a directory named here a unit's container lands at `<path>/<stem>-<eight hex digits of the source path>.cmc`, so two units of the same stem never share a file. A unit with no container in that directory is read from the container beside its source, and that read is read-only: an install pre-generates its standard library's containers beside the installed sources, so a run naming a directory still takes them. Every key is checked whichever file answered, and a container that disagrees is a miss: the unit is compiled from its source and written under the directory. A path that cannot be created or written is an error naming the path — the run creates the directory and writes a probe file into it before the first unit is looked at — not a cache that is silently turned off. The test runner gives every case a directory of its own under `tmp/test/`. Pair it with `--no-cache` when a run must touch no cache at all.
- `--cache-root-only`: Read and write the module cache only under the directory `--cache-dir` names, never the container beside a unit's source; requires `--cache-dir`. A test that must watch a cold unit write its container uses it, because a miss under a directory otherwise reads the container an install pre-generated beside the installed source.
- `--arg <name>=<value>`: Value of a parameter of `main` (repeatable; see "Programs whose `main` takes parameters")  
- `-o`, `--output <file>`: Where the value `main` returns is written (default: standard output; same section)  
- `-P`, `--profile`: Record time spent in each stage and write trace files to `profile_reports/`. Effective in debug builds only; a release build accepts the option and produces no report  
- `-S`, `--scheduler <type>`: Specify the scheduler type  
- `-t`, `--threads <num>`: The threads a run may use, for every pool of it: the parallel schedulers and the worker pool each module keeps (the tensor kernels' pool among them). Every pool takes its size from this one number; without the option each uses the machine's core count. There is no environment variable for it. `tensor::num_threads()` reports the pool's size; the program itself can change it at run time with `tensor::set_num_threads`  
- `--max-recursion-depth <n>`: Limit on the calls that may be open at once without being tail calls (1 to 1000000; see "Resource limits").  
- `--max-macro-depth <n>`: Limit on nested calls while `std::macro` evaluates a call ahead of time (default 64; same range).  
- `--commit-check <tiered|all>`: Which graphs a commit checks. `tiered` (default) asks the graphs the commit re-encoded, and of them the questions their edits owe (the tier of the edit kind). `all` asks every graph of the program the commit publishes all six questions, whether the commit re-encoded it or not, and whatever the edit record says: the reading to turn on when a check seems to have been skipped, and the one that measures what the tiering saves  
- `--max-static-rounds <n>`: Limit on the rounds one loop may run while it is evaluated ahead of time, for `std::macro` and build-time evaluation alike: a `static` call, a `static for`/`static loop`, or a known computation in a `static` expansion. One limit and one default for both (default 1000000, 1 to 2^40). A loop a build-time position must evaluate past the limit is a compile-time error that names the option; a known computation inside a `static` expansion is left for run time.
- `--gc key=value,...`: The collected spaces of a run, as the five keys `large_threshold_kb`, `large_budget_mb`, `growth_percent`, `heap_limit_mb` and `graph_mb`; no key chooses a collector (see "The collector")
- `--spaces block_mb=<megabytes>`: Limit on the block space, which holds the data blocks of run-time values (arrays, strings, tensors; default 2048 MB, 1 to 2^20 MB). It only guards against a runaway allocation: the space gives memory back as soon as the last owner of a block is gone (see "The collector")  
- `--gc graph_mb=<megabytes>`: How much the graph space may grow past what the last collection left before the collector is asked to run again (default 64; see "The collector")  
- `--gc large_threshold_kb=<kilobytes>,large_budget_mb=<megabytes>,growth_percent=<n>,heap_limit_mb=<megabytes>`: How the collector is sized, read before the heap exists: what counts as a large object (default 4 KB), the floor of the large-object bytes between collections (default 64 MB), the growth of that space above the floor (default 400 %), and the heap limit (default none). The table under "The collector" says what each one does
- `--spaces segment_kb=<kilobytes>,meta_mb=<megabytes>,graph_mb=<megabytes>,perm_mb=<megabytes>`: The first segment of every growable space (small segments make a small program grow them), and the limit of the meta, graph and permanent spaces; a space that runs out stops the program with `RuntimeDiag::MemoryExhausted`, which names the option that raises it  
- `--gc-stress <alloc=...,safepoint=...>`, `--gc-check <foreign,config,mark,counts,free,verify=...>`: Collect under stress and read the collector: `alloc=N` collects every N allocations, `safepoint=N` every N safepoints; `counts` reports a reachable value whose count is zero and an unreachable value whose count is still positive after the counts held by unreachable values already at zero are taken off (each with its value class, `kind=7 type=Struct`); in the count collector it runs at every collection and at the end of the run, stops the run on a disagreement and prints `[camel] GC counts checked: N object(s)` when clean, `verify=before|after|both` checks the invariants around a collection, `free` checks each release against its allocation record and free-list neighbours and stops at the first mismatch, `config` prints the resolved configuration at start, `mark` compares the marks the ledger clears with the whole graph space, and `foreign` prints one line when the program stops (`FOREIGN_RESOURCES created=... released=... live=... disposed=... finalized=...`): the counted blocks the program's resources had made, released and still held, and how many the exit released (the reading of a lifetime that is a count, such as a `Ref<T>` box)  
- `--coll <leaf=...,fanout=...,pad=...,validate=...>`: The widths of a `Map` or `Set` tree, read before the first collection: entries per leaf (default 64; 0 makes every collection one sorted array), children per branch (default 64), `pad=off` allocates a table below a root for its content only, and `validate=on` checks every table an operation returns  
- `--native-stack-guard <on|off>`: Check the native stack before a nested call (default `on`). `off` is for measuring where the stack really ends and is not for normal use (see "Resource limits")  
- `--devices <cpu|ordinal[,ordinal...]>`: The devices a pipeline may use (design principles 13.7): `cpu` for the host only, or CUDA ordinals in the order the pipeline may use them (for example `0` or `0,1`). A device named here must be there: the list is checked once at startup, before any graph runs, as soon as a loaded module owns devices (`--devices cpu` always passes, and without the option a missing device only means the program runs on the host). A missing ordinal is the run-time diagnostic `DeviceUnavailable` (`0x04000070`), which names the device, how many CUDA devices the machine has (or why none can be asked for), and the other named ordinals that are missing; the run exits 1. **The value is an ordinal, not a name.** `--devices 0` names CUDA device 0; `--devices cuda` is refused before anything runs, with `'cuda' is not a device; write cpu or a CUDA device ordinal (0 to 65535)`, because a name that is not a device cannot be guessed into one. The three other cases are what a reading of the device path depends on: a run that writes no `--devices` at all **prefers device 0** (`src/stdlib/tiles/src/capability.cpp`, `configuredCudaOrdinal`), so a machine with a device does not quietly fall back to the host; `--devices cpu` is the explicit host-only selection; and an ordinal this machine does not have is a hard error rather than a fallback -- on a one-device machine `--devices 1` is `DeviceUnavailable`, naming the ordinal and how many CUDA devices the machine has. When there is no usable device at all, the host runs the `#on(tiles::gpu(0))` scope and the run **warns once, naming the reason** (no device, or a driver or NVRTC that did not load), because a fallback nobody hears is the quiet fallback under another name; `--devices cpu` is the host chosen on purpose and warns nothing. A program that never reaches a device operation reports it all the same (see "Tiles" in `src/stdlib/tiles/README.md`). A pipeline executes on the first ordinal today; running on several is G7. Under `--devices cpu`, `tiles:available()` is false and an operation that needs a device is an error rather than a silent move to the GPU.
  
  The smallest program that reads the device path is one `#on(tiles::gpu(0))` function and a host twin; this runs it
  on device 0, and `--devices cpu` on the same command runs it on the host:
  
```
camel --devices 0 test/cases/modules/tiles/devices_ordinal.cml tiles::compile std::fvm
```
  
  `TILES_RESIDENCY` in that output is the graph's answer -- which block each value lives in -- and it is
  the same under `--devices 0`, under `--devices cpu` and with no `--devices` at all: the report says the
  scope was cut for the device, not which device ran it.

  The example prints the sum 12 from the device function and then 12 from its host counterpart.

  - Run `camel --gpu-info` to inspect the installed Tiles backend, driver, NVRTC and device count. If loading fails, `reason` identifies the component.
  - For `TagHasNoReader`, include `tiles::compile` in the pipeline. For a training program using `with_grad`, expand the backward graph with `std::macro` before running `tiles::compile std::fvm`.
  - For `GpuScopeUnsupported`, follow the reported function, operator and refusal reason. Put work that requires the host in a `#on(host)` block and keep tensor computation in the `#on(tiles::gpu(0))` function. The pipeline `std::macro tiles::census std::nop` lists coverage of `tensor` and `nn` operators after expansion. Even with `gap=0`, scalar math, array subscripts, or a particular input shape can prevent a region from compiling. Run `std::macro tiles::compile std::gir std::nop` to inspect the resulting regions and compilation diagnostics.

- `--tensor-isa <native|generic>`: The instruction set the kernels may use (design principles 13.7): `native` (default; what the processor reports, so the wider units run where both the CPU and the OS support them) or `generic` (the portable units only, whatever the processor has). A kernel's bits can differ between a portable and a wider unit, because a fused multiply-add rounds once: `generic` fixes the portable unit's bits on every machine, which is how the tests pin the GEMM and the fused GELU gradient (`gemm_canonical.generic_unit`, `gelu_grad.bits.generic_unit` in `test/plans/feat/modules/tensor.plan.toml`). The selection is applied once, before the first kernel is chosen.  
- `--profile-mode <normal|full>`: Mode of the profiler that `--profile` starts; `full` also opens the Perfetto UI when the report is written (debug builds; needs `--profile`)  
- `-n`, `--no-cache`: Disable cache modules  
- `-I`, `--include <dir>`: Add a module search root (can be used multiple times). A module's `import` searches, in this order: the importing module's own directory, then each `-I` directory in the order given, then the directories listed in `CAMEL_PACKAGES`, then the standard library (design principles 14.2). The entry program follows the same rule as a library module: its own directory is the directory of the entry file, which is not a root for any other module, so a library's import resolves to the same place whoever imports it. `CAMEL_PACKAGES` adds roots of the same kind as `-I`: it comes after the `-I` roots and before the standard library. A relative directory is resolved against the directory of the entry file. A `-I` root that does not exist is not passed over silently: an import that cannot be resolved is a `ModuleNotFound` diagnostic that lists every directory it tried, in that order, and says which of them do not exist (the missing root is one of them). Only `.cml` and `.cmo` name a module file: a same-stem Markdown document or text file next to the program is not the module `foo`, and in one directory a `xx.cmo` is what the name `xx` stands for, with the `xx.cml` beside it as its declaration module  
- `-L`, `--stdlib <path>`: Standard library path, added to the module search path. When omitted, the environment variable `CAMEL_STD_LIB` is used; with neither, the standard library is looked up in the `stdlib` directory next to the executable and under the installation root (`CAMEL_HOME`). `CAMEL_HOME` is checked, not trusted: a value that is not an existing directory, or that holds none of `bin`, `stdlib`, `libs` and `include`, ends the run with an error naming the variable and the path, before anything is loaded  
- `-E`, `--error-format`, `--output-format <text|short|json>`: Format of diagnostics (default: `text`), see "Diagnostics" below; `--timeit` reuses this for its own output
- `--color`, `--max-errors`, `-N`/`--max-warning`, `-W...`: see "Diagnostics" below

### Diagnostics

Every diagnostic is printed on standard error: a compile error, a run-time fault and a warning alike, each once, with its location when it is known; standard output holds the program's own output only. An error value nobody handled that reaches the exit of `main` is printed on standard error as well (`UnhandledError`, see "Programs whose `main` takes parameters or returns a value"). See [diagnostics.md](diagnostics.md) for every diagnostic and `camel explain <name or code>` for one of them.

When a command asks whether the modules it compiled or loaded failed, a run, a `check` and a `--timeit` iteration ask about the modules the program depends on — its entry module and the modules it imports, transitively — while `inspect --ops` asks about every module in the context, because its listing is that inventory. The answer and what is printed are the same set: a module that failed outside the scope is not reported, in the text and in the JSON formats alike. A pass library loaded by the pass list is not a dependency of the program, so a pass that cannot be resolved is reported as `RuntimeDiag::InvalidPassParameter` naming the pass, with the library's own error as a secondary location — also under `--timeit`, whose failed iteration reports that diagnostic and no time.

Both streams carry the same bytes on every platform: a line ends with a line feed (`\n`), also on Windows, where the C runtime would otherwise write `\r\n`. The same holds for files a program writes with `fs::write_text`: the file holds the bytes of the string.

- `-E`, `--error-format`, `--output-format <text|short|json>`: how diagnostics are written (default: `text`; `--timeit` reuses the option for its own output).
  - `text`: the message, the source line with the range underlined, secondary locations (for example the call that instantiated a generic function) each with its own excerpt, then `note:` and `help:` lines.

        error[SemanticDiag::UnresolvedReference]: Unresolved reference: 'undefined_name'.
          --> prog.cml:3:13
           |
         3 |     let x = undefined_name + 1
           |             ^^^^^^^^^^^^^^
        help: Make sure the name is declared and in scope.

        camel: 1 error

    A diagnostic the compiler knows how to repair prints the repair as well, the way rustc prints a suggestion: a `help:` line with the fix's title, and under it the source line the fix leaves behind, with `+` under the text it writes. A fix that only cuts text writes nothing to show, so the line as it stood is printed with `-` under what it cuts. The fix a tool applies from `data.fixes` in JSON is the same change, so `camel file.cml` shows both without any option:

        error[SyntaxDiag::MissingComma]: Expected ',' or ')' before 'b'.
          --> prog.cml:3:17
           |
         3 | func add(a: int b: int): int { return a + b }
           |                 ^
        help: The items of a list (parameters, arguments, elements) are separated by ','.
        help: insert ','
           |
         3 | func add(a: int, b: int): int { return a + b }
           |                +

        camel: 1 error

    A diagnostic that carries no fix has only the `help:` line in words, which is what every diagnostic printed before.

    Compile errors are followed by a line with their count (`camel: 1 error`, `camel: 3 errors`); a run-time fault is not.

  - `short`: one line per diagnostic, `(module)path:line:col: [Error]: message suggestion (name=..., code=0x...)`. A diagnostic that wraps an inner diagnostic also prints one indented `caused by: <name>: <message> (<file>:<line>:<col>)` line per cause-chain layer below its top-level line, the indentation growing with the depth. This is the form scripts match; the test runner uses it.
  - `json`: an array of objects with `range`, `severity`, `code`, `message`, `cause` (the inner diagnostic as the same object shape, nested when the chain is longer than one layer), `relatedInformation` (the secondary locations: `location.path`, `location.range`, `message`) and `data` (`stage`, `name`, `moduleName`, `modulePath`, `suggestion`, `notes`).
  - The format comes from this option and nothing else: a run that names no option gets `text`. It is not read out of the environment (design principles 10.3), so the same command line gives the same result on every machine. Every format is written to standard error, so standard output holds only what the program wrote.
  - Lines and columns start at 1 in `text` and `short` and at 0 in `json`; a column counts characters, not bytes.
- `--color <auto|always|never>`: colours in `text` and `short` (default `auto`: only when the stream is a terminal, and never when `NO_COLOR` is set).
- `--max-errors <n>`: compile errors reported before the compiler gives up (default 20; 0: no limit). When the limit is reached, the count line of the `text` format says so: `camel: 2 errors; stopped at the limit of 2 errors (--max-errors <n> raises it, 0 removes it)`. One run reports every independent error it finds; what follows from an error already reported is not reported again (see [the diagnostics design](design/tooling/diagnostics.cn.md)). A run-time fault always ends the run at the first one.
- `-N`, `--max-warning <n>`: warnings shown (default 1000); the rest are counted and the count is printed at the end (`camel: 1 more warning(s) not shown (--max-warning 0)`).
- Warnings are named as in [diagnostics.md](diagnostics.md), without the type prefix; case, `-` and `_` do not matter (`unused-assigned-value` is `UnusedAssignedValue`). A name that is not a warning is refused: `Error: -Wno-bogus: no warning is named 'bogus'. The warnings are: ...` on stderr, followed by all warning names, exit code 1, and the program is not compiled.
  - `-Wno-<name>`: do not report the warning `<name>`.
  - `-Wnone`: report no warnings.
  - `-Werror`: report every warning as an error (the program is not run; exit code 1). In the `text` format such an error carries the line `note: this warning is reported as an error because of -Werror`.
  - `-Werror=<name>`: report the warning `<name>` as an error.
  - `-Wno-error=<name>`: keep `<name>` a warning under `-Werror`.
- `camel explain <name or code>`: print the catalog entry of a diagnostic (`camel explain IndexOutOfRange`, `camel explain 0x04000002`). The name may be written without the type prefix; case, `-` and `_` do not matter here either. An unknown name or code is refused on stderr with exit code 1.

        RuntimeDiag::IndexOutOfRange  (0x04000002, Error)

          message: Index {0} is out of range for {1} of length {2}.
          help:    Ensure the index is within the valid range of the collection.

          {0}, {1}, ... stand for the values a concrete report fills in. A triggering example is in docs/diagnostics.md.

### Programs whose `main` takes parameters or returns a value (`--arg`, `-o`)

`main` is a function like any other and may take parameters, ordinary ones and `with` ones. They are the inputs of the program: a run gets their values from the command line, a translation takes them as the inputs of what it produces (see "ONNX export as a pass").

    camel model.cml --arg x=x.npy --arg p=weights --arg scale=0.5 -o out

- **`--arg name=value`** gives the parameter `name` its value; the option is repeated for each parameter. How `value` is read follows the declared type of the parameter:
  - `int`, `i32`, `float`, `f32`, `bool`, `string`: the literal (`3`, `0.5`, `true` / `false`, any text), read at the width the parameter is declared with. An `i32` is an int32 all the way and an `f32` a float all the way, so a value the declared type cannot hold is refused rather than read wider and narrowed: `--arg n=3000000000` for an `i32` names `i32` and its range. A number is one whole number token of the language, read by `camel::utils::parseNumberToken`, the function a source literal also uses: an integer token is decimal, `0x` hexadecimal, `0b` binary or `0o` octal (`0o77` is 63); a real token has digits on both sides of its point and/or an exponent; `inf`, `-inf` and `nan` are the text a float is printed as and are read back; there is no hexadecimal float and no `Infinity`, and no blanks (a leading `+` is the sign and is allowed). Unlike source, a leading-zero decimal is data text and reads as decimal (`--arg=077` is 77, `09` is 9); source refuses it as a number token and writes octal `0o77` (language reference 2.5.2). An integer token in a `float` / `f32` parameter is converted to that width, as a literal in a float position is. A nonzero real token too small to tell from zero is refused, as a source literal and a conversion function refuse it, never read as zero.
- `c64`, `c128`: a complex number in the text of the language ([language reference, lexis](reference/lexical.cn.md), section 6; Chinese): the real part, the sign of the imaginary part and the imaginary part, `1+2i` or `0.5-0.25i`, or only the imaginary part with its sign, `-2i`. Each part is read as a float of the declared width by the same whole-token rule (a `c64`'s parts are floats, so a part outside the f32 range, or a nonzero part too small to tell from zero, names the part and `c64`). A real number is its real part with an imaginary part of zero: `1.5` is `1.5+0i`, exactly as a literal takes its type from context (`let z: c128 = 1.5`, design principles 7.1).
  - `f32[...]`, `int[...]`, a multi-dimensional numeric array: a `.npy` file (the extension may be left out). The file is read as `tensor::load_npy` reads it (float64 data is stored as float32, the module's float storage) and the array is then checked against the declared element type and its extents; a mismatch (an integer file for a float parameter, another shape) is an error, not a conversion.
  - a struct or a tuple (a model's weights): a directory holding one file per leaf, named by the leaf's path with dots (`fc1.w.npy`, `0.npy`), which is the layout `nn::save_params` writes.
  - `with` parameters are given the same way as ordinary ones. A `var` parameter cannot be given.
- **Binding is partial application.** A parameter that gets a value becomes a constant of the entry graph before the first pass runs, so the passes see it as one (they fold and specialize with it). The others stay parameters of the entry graph; `std::rgir` shows them as `PORT` nodes named like the parameters.
- **Running needs every parameter.** A scheduling pass (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`, or the default run) refuses an entry graph that still has parameters with `RuntimeDiag::EntryArgumentMissing` (`0x04000010`, stage `run`), located at the definition of `main` and naming the parameters without a value. Nothing runs; no default, zero or random value is ever assumed. Rewriting and translation passes accept open parameters.
- **A bad argument** (a name that is no parameter, a name given twice, text that is not a literal of the type, a missing file, a tensor of another shape, `--arg` for a `main` without parameters) is `RuntimeDiag::EntryArgumentInvalid` (`0x04000011`), located at `main`, before any pass runs.
- **The value `main` returns is the value of an ordinary function, not a result of the program** (design principles 10.6): the program itself has no result, only effects, and the **exit code is only what `process::exit(code)` gives** — not calling it means `0`, and only an unhandled error value or a fault ends the run non-zero. A **declared return type** is the declaration asking for that value to be written out after the program has run; the type says nothing else, and it is never an exit code. The exact rule:
  - A `main` without a declared return type (`func main() sync { println('a') }`) ends with the value of its body; `println` gives back `void` (design principles 3.1: the program's output is an effect, not a value), so that value is `void`: it is neither printed nor written, and `-o` is `EntryResultNotWritten`. The exit code is 0. To print and also give a value back, write the value with `return`: `func main(): string sync { println('a'); return 'a' }` — `a` on standard output from `println`, and after the program has run the driver writes the value `'a'`.
  - `main` declared `T!`: a value that has not failed is treated as its `T` and written out as any other value is (below). An **error value nobody handled** is printed on **standard error** as the diagnostic `RuntimeDiag::UnhandledError` (`0x04000051`, stage `run`), the exit code is 1, and standard output holds only the program's own output. The diagnostic is written in the format `--error-format` chose (with `json`, one array on standard error) and located where the error value says it was made: the `error(...)` call, or the fault that `attempt` isolated. An error made by an operator (`parse_int`) records no position; the report is then located at `main` and a `note:` names the operator.
  - `main` returns nothing (declared `: void`): nothing is written. With `-o` that is `RuntimeDiag::EntryResultNotWritten` (`0x04000012`), located at `main`, reported after the program has run, with exit code 1.
  - **Every other declared type — `int`, `int64`, `bool`, `byte`, `float`, `string`, a tensor, a tuple, a struct — is printed on standard output** as `println` prints it, on a line of its own after the program's own output (a tuple or struct in its text form, e.g. `([...], [...])`: a tensor prints as the array it is, with no `tensor(...)` wrapper). **A number is a number**: a `main` that returns `0` prints `0`, and one that returns `3` prints `3` and still ends the run with exit code 0 — an exit code comes from `process::exit(code)` alone. With `-o path` the value is written to that file instead of standard output, in the layout `--arg` reads: a scalar as a text file holding the literal, a tensor as a `.npy` file (`.npy` is appended when `path` has another extension or none), a struct or tuple as the directory `path` with one file per leaf (a tensor leaf is `0.npy`, `1.w.npy`; a scalar leaf is a text file without extension, `0`, `1`).
  - A value that cannot be written to the file (an unwritable path, a type without a file format such as an array or a function) is `EntryResultNotWritten`, located at `main`; the exit status is 1.
  - The rule does not depend on whether `main` has parameters. Translation passes and dumps are not affected: they write what they always wrote.
- `--timeit` binds `--arg` like a plain run; the value of `main` is neither printed nor written there.

### Modules that start a runtime: `python` and `pyplot`

`import` executes no code (design principles 3.1), so importing these two modules creates nothing. They share one embedded CPython per process, and it is created by the **first operator call** that needs it — `plot`, or any `exec`/`eval`/`run_file`/`call`/`import_module`/... — or, if the other module already created it, that call attaches to the same interpreter. A program that imports `pyplot` and never plots never starts Python.

- **A CPython that cannot start is reported at that call, not at the import.** `import python` / `import pyplot` then succeed; the first operator call fails with `RuntimeDiag::RuntimeError`, located at the call, and the run exits 1. CPython's own diagnostic (for example the path configuration it prints when `PYTHONHOME` names no Python) is on standard error, as it was. The same failure used to happen during the import, so a script that checked the exit code of an import-only run saw 1; it now sees 0. The active venv's version is checked at the same moment, for the same reason.
- **`camel inspect --ops` does not prove an interpreter is available.** It lists `pyplot:plot` and `python`'s operators without creating one; an operator that cannot start Python fails when it runs.
- The interpreter is created once and never finalised; whichever module's operator is called first decides only that the creation happens, not how: the venv, libpython promotion, Python's output order and the site-packages paths are set the same way.

### Pass pipelines

The passes given on the command line run in the order written. Each pass transforms the graph, executes it (a scheduling pass) or translates it (a translation pass).

- **Default pipeline.** With no pass given, `std::run` runs: the step that runs the program, written by a pipeline that does not care which back end runs it. `std::run` is an alias of a scheduling pass -- `std::fvm`, unless the run configuration names another one (`.opencmlrc`'s `passes.run`, whose value must be a scheduling pass: one that is not is refused before anything runs, and the diagnostic names `passes.run`). The same default runs after the given passes when none of them consumed the graph; that list cannot be changed, and there is no prefix, suffix or fallback list. The back ends keep their own names and are written when which one runs is the point (`std::jit` is `std::jit`, `std::nvm` is `std::nvm`, and `std::prl` is `std::prl`).
- **`.opencmlrc`.** A project chooses two things about its pipeline, in the `.opencmlrc` in or above its entry file's directory: what runs when the command line writes no pass (`passes.default`, a list of passes), and what `std::run` stands for (`passes.run`, one pass). The file is found from the entry file's directory upward -- the nearest one is the whole answer, nothing is merged -- and the directory the command was typed in makes no difference (design principles 10.3). Without an entry file -- a program read from standard input -- the walk starts at the current directory. A command line that writes a pass makes `passes.default` unused: there is no prefix, suffix or fallback list and nothing is spliced into the command line. A file that is wrong is refused before any pass runs, with nothing executed: not valid JSON, an unknown key, a value of the wrong type are reported on standard error with the file, line and column of the spot and exit code 1, for example
  `path/to/.opencmlrc:2:5: unknown key 'passes.prefix'; this file reads only 'passes.default' and 'passes.run'`.
- **Every pass name is checked before anything runs.** After the program is compiled (passes contributed by modules exist only then) and before the first pass runs or the first `--dump-after-each-pass` snapshot is written, all names of the pipeline and of the fallback are resolved (aliases first). The first unknown one is reported as `RuntimeDiag::UnrecognizedGraphPass` with stage `pass:<name>`, the available passes and aliases are listed on stderr (`Pass <std::no_such_pass> not found, available passes are:`, then `Available aliases are:`), and the exit code is 1. Nothing has executed: `camel f.cml std::nvm std::no_such_pass` does not run the program. A name of the form `module::pass` is told apart by what its module is: a module that is there and provides no such pass is `RuntimeDiag::PassNotProvidedByModule` (or `RuntimeDiag::PassNotExportedByModule` when it declares the function without exporting it), naming the module and the passes it does provide, without the list of every pass; a module that is there and cannot be loaded or compiled is `RuntimeDiag::InvalidPassParameter`, with the loader's or the compiler's reason (and, for a compile error, its file and position).
- **Passes written after a scheduling pass that answered with an empty graph never run.** A scheduling pass (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`) executes the program and answers with the residual graph or an empty one; a translation pass (`std::gir`, `std::rgir`, `std::cpp`, `onnx::export_model`, the bytecode and JIT dumps) prints or exports and hands the graph on, so what follows it still runs. `std::nop` is a scheduling pass too: it hands back an empty graph and produces no effect. `camel f.cml std::nvm std::cxx::inline` runs the program on the node VM and never runs `std::cxx::inline`. This is accepted, with the warning `RuntimeDiag::PassesNeverRun` (`0x0410000F`, stage `pass:<consuming pass>`) on stderr before anything runs, naming the passes that will not run (see "Warnings").
- **Pass order is not restricted by the language, and it can matter.** A pass does not promise to produce the same graph as another order would: it modifies the graph and may have side effects. "Any pass sequence gives the same behaviour" is not a property of Camel.
- **Standard optimisation passes** (`std::cxx::devirtualize`, `std::cxx::specialize`, `std::cxx::inline`, `std::cxx::fold`, `std::cxx::cse`, `std::cxx::dce`, `std::opt`, `tensor::fuse`) aim to preserve a program's results. That is a quality requirement on those passes, checked by tests, not a language guarantee.
- **`std::macro` is optional.** Without it a `#macro` function is an ordinary function that runs with the program.
- **Libraries built on passes can have preconditions.** The `autodiff` library needs `std::macro` to run before `grad` / `with_grad` / `vjp` can be expanded: a graph on which macros have not run lacks the information differentiation needs. This is a constraint of that library, not of the language core.

### Pass parameters

A pass is a function of the standard library (design principles 10.3): its name, documentation and
parameters are one declaration in a module `.cml` file — the core's in `src/stdlib/std.cml`, a
module's in `src/stdlib/<module>.cml` — and the pipeline reads them from there. A
parameter is written as a `key=value` **word after the pass name, with no parentheses**:

```
camel m.cml std::opt safe_fp=true growth_budget=8192 std::fvm
```

The value is one word, read by the type the declaration gives the parameter (design principles
9.3). A `bool`, `int` or `float` parameter takes a Camel constant expression: literals and the
operators on them (`n=2*8`, `safe_fp=!false`), an expression with spaces written without them
(`growth_budget=2*8+1`). A `string` parameter takes the word as written and needs no quotes, so
`onnx::export_model out=model.onnx` names the file `model.onnx`; a value with spaces is quoted by the
shell, as with any command-line tool, and the quoting must arrive as part of the word, so the pass
word is quoted whole (`'onnx::export_model out="a b.onnx"'`).
Between a pass name and its parameters, and between two parameters, nothing but whitespace is
allowed. The parenthesised form (`std::opt(safe_fp=true)`), the colon spelling on the command line
(`safe_fp: true`) and positional parameters are gone: they are refused as
`RuntimeDiag::InvalidPassParameter`, and the message says how to write the parameter.

A pass word on the command line has the shape of a **module path in the source**: `std::gir`,
`tiles::compile`. The URI a declaration names in its `from` clause is another layer: a **URI**,
`<module>:<module-internal path>` (`std:gir`, `std:cxx::cse`), the identity a declaration gives an
operator. Do not unify the two spellings: they are not resolved by the same table today — see
[the operator registration page](internals/operators.cn.md).

The declarations are read when the pipeline is resolved, from the module search paths. If the
module's `.cml` file cannot be found or does not declare the pass, the pass is refused rather
than run on defaults the declaration never gave it: the message names the module and the file the
pipeline read (or the paths it looked at), so an install without its standard library says so
instead of reporting the pass as unknown. A pass the entry program declares is one of these, with
its declaration read from the entry program's own file: a parameter the command line leaves out
takes the default written there, exactly as a library pass's does.

The declaration is the function's own `with` list, so it has a function's rules (design
principles 6.4): a name, `:`, a type, and a default written `= value`:

<!-- camel-snippet: fragment: the declaration of a built-in pass stands alone; its kernel is in the core, so the fragment is not a program. -->
```camel
/// The standard optimization pipeline.
with <
    /// Keep the algebraic stage to strictly equivalent floating-point transformations
    /// (design principles 8.4).
    safe_fp: bool = false,
    /// Nodes specialization and inlining may copy before the remaining calls are left as calls;
    /// 0 stops them (design principles 10.5).
    growth_budget: int = 4096,
    /// Bytes of constants folding may materialize in a graph: a value above it is left as the
    /// computation that builds it (design principles 10.5); 0 materializes none.
    constant_budget: int = 8388608,
    /// Test of the generic passes' screens: give the graphs they skip to the pass anyway and
    /// fail if it rewrites one.
    check_screens: bool = false,
    /// How many runs of the rewrite in a row may each change the same graph before the pass
    /// reports that it does not settle. This is the engine's internal bound, exposed so that a
    /// test can prove the report happens; it is not a tuning knob, and 0 is refused rather than
    /// read as "never report".
    settle_runs: int = 32
>
export native func opt::<F>(f: F) => F! when is_function::<F>() from 'std:opt'
```

The type is `bool`, `int`, `float`, `string`, `int[]` or a function type
(`(n: Node, inputs: float[]) => float`), written `T?` where the declaration makes
the parameter nullable (`string?`, `int[]?`). The declared type decides how a value is read, not the
text of the word: a `bool`, `int`, `float` or `int[]` parameter takes a Camel constant expression of
that type (`safe_fp=!false`, `growth_budget=2*8`, `axes=[0,1]`), a `string` parameter takes the word
as written, and a nullable one takes `null` as well as a value of its type; a nullable parameter
whose default is `null` may be left out, and leaving it out is `null`. A parameter written without a
default is required; a parameter with no default may not follow one that has a default. **A default is a constant
expression evaluated once, where the declaration is**, not at each call: the help listing shows the
value (`top: int = 24`, not `top=8*3`), and every call that leaves the parameter out copies that
one value. The `when` clause is the pass's applicability: `is_function::<F>()` is what the pipeline
checks, and a declaration whose condition is something else is refused rather than applied on an
assumption. A pass takes the function it is applied to and nothing else: one ordinary parameter. A
body-less declaration with the same condition and more ordinary parameters is an operator that wants
a function, and is not a pass.

A **function parameter** is the one type a word does not read as a constant: the word names a
function value, `<module>::<function>`, the same value `f->rewrite<cost>` takes, and the pipeline
resolves it while it reads the call, so the pass receives the function itself and not its name
(`cost=<module>::<function>`). The word is a qualified name, read by the rule the runtime states for
one (`camel/core/ref.h`): its last segment is the function's name and the segments before it are
the path the name lies on, which is the library module's name — a module named `std.cost` is the file
`std/cost.cml`, and the word that names its `default` is `std::cost::default`. A name that is no
function is refused at the call, in the word's own column. A function parameter has no default — a
function is not a constant expression — so every call writes it; written `T?`, leaving it out is
`null`.

The call is checked when the pipeline is resolved, before any pass runs, and the refusal is the
language's own for a call, located at the call and in the semantic stage (`typecheck`):

| What is wrong | Diagnostic | Message |
| --- | --- | --- |
| a name the pass does not declare | `SemanticDiag::ParamArgumentUnknown` | `'safe_fpp' is not a parameter of 'std::opt'.` |
| the same name twice | `SemanticDiag::ParamArgumentDuplicate` | `The parameter 'safe_fp' of 'std::opt' is given twice.` |
| a value of the wrong type | `SemanticDiag::ParamArgumentWrongType` | `The argument 'safe_fp' of 'std::opt' has type 'int', not 'bool'.` |
| a required parameter left out | `SemanticDiag::ParamArgumentMissing` | `The call gives no value for the parameter 'flag' of 'test::params', and it has no default.` |
| a word for a function parameter that names no function | `RuntimeDiag::InvalidPassParameter` | `the parameter 'cost' takes a function value, written <module>::<function>; 'twice' names no function` |

The position is the call in the pipeline: one pass is one line, so the second pass of
`camel f.cml std::fvm 'std::opt safe_fpp=true'` is reported at ``<pipeline>:2:10` (line 2, the column
of `safe_fpp`). A specification that is not a call at all — a positional value, a missing value, an
argument that is not a constant — is still `RuntimeDiag::InvalidPassParameter` (`0x04000060`), with
the same `<pipeline>:<line>:<column>` position. Nothing has run when the diagnostic is reported.

Quote a parameterized pass in a shell (`'std::opt safe_fp=true'`). `--passes` splits at the commas
outside string literals, and within one entry the `key=value` words follow the pass name:
`--passes 'std::opt safe_fp=false,std::fvm stats=fvm.stats'`. The unknown-pass listing on stderr shows the
parameters of every pass with their defaults, read from the declarations.

Settings of a pass are parameters:

| Pass | Parameters (default) |
| --- | --- |
| `std::opt`, `std::cxx::algebra` | `safe_fp: bool = false` (strictly equivalent float algebra; design principles 8.4) |
| `std::cxx::dce` | `values_only: bool = false` (remove only the constants and pure operations that no node reads, not gates and syncs; the reference for passes that do the same, such as one written in Camel) |
| `std::cxx::algebra` | the rules library's pass (`rules::simplify`, or `rules::simplify strict=true` under `safe_fp`); `neutral_only: bool = false` applies only the integer neutral elements `x + 0`, `0 + x`, `x - 0`, `x * 1`, `1 * x`, not the merging of like terms and constant factors (a C++ reference mode with no library equivalent, for passes that do the same, such as one written in Camel) |
| `std::opt`, `std::cxx::inline` (and `::small` / `::arm` / `::hybrid`), `std::cxx::specialize`, `std::cxx::devirtualize` | `growth_budget: int = 4096` (nodes specialization and inlining may copy before the remaining calls are left as calls; 0 stops them; one budget for all rounds of `std::opt`) |
| `std::opt`, `std::cxx::fold`, `opt::fold` | `constant_budget: int = 8388608` (bytes of constants folding may materialize: an array counts its elements times the element size plus its shape, and a value above the budget is left as the computation that builds it — the program means the same, only less folded; 0 materializes none) |
| `std::opt` | `check_screens: bool = false` (test of the generic passes' screens: give the graphs they skip to the pass anyway and fail if it rewrites one), `settle_runs: int = 32` (rounds of the rewrite in a row that may each change the same graph before the pass reports that it does not settle; the engine's internal bound, exposed so that a test can prove the report happens — it is not a tuning knob, and 0 is refused rather than read as "never report") |
| `std::fvm`, `std::jit` | `stats: string? = null` (append per-graph bytecode and execution counts of the run to this file; null, the default, writes none), `config: bool = false` (print the settings this run got on standard error before the program runs, as one line `[fastvm] config jit=<mode> hot_threshold=<n> trace_mir=<on or off> stats=<file or (none)>`: the mode and the call count a graph is compiled after, whether the traced MIR is kept, and where the run's statistics go — what `std::fvm` prints by default is `[fastvm] config jit=Disabled hot_threshold=1 trace_mir=off stats=(none)`) |
| `std::jit` | `hot_threshold: int = 1` (calls from one call site before a graph is compiled; 0 compiles at the first call). A graph that runs a loop of regions is compiled at its first call under the eager thresholds (0 and 1, the default): what makes it expensive is the rounds, which a call count cannot see; an explicit threshold above 1 keeps the call-count rule (so `hot_threshold=1000000000` still compiles nothing) |
| `std::prl` | `linear: bool = false` (evaluate node by node), `fanout_all: bool = false` (fan every unordered higher-order call out), `diag: bool = false` (print the decision for every graph), `segments: bool = false` (print the segments of the plan as it stands (not those it might have been cut into): the items and chains of each, what each chain waits for, and the segment every operator landed in), `bytecode: bool = true` (hand serial graphs to the bytecode interpreter), `gc_stats: int = 0` (1: statistics at the end of the run; 2: also one line per collection), `gc_stress: bool = false` (this run's work is the collection stress: serve every collection it asks for one for one, instead of the gate's pacing), `blocking_leaves: bool = true` (a blocking operator leaves its GC region for the wait, so a worker inside a sleep or a device synchronise does not stop the world while it waits; off holds the region, a collection that finds it gives up after 500 ms, and the gate reports the refusals once they repeat) |
| `std::profile` | `top: int = 24` (rows of the operator table; 0 writes every operator that ran), `hints: bool = true` (report the element-wise loops that run on the host, and why they did not go to a device), `json: string? = null` (also write the report as one JSON object to this file; null, the default, writes none), `report: bool = true` (write the text report; false turns on only the diagnostics below), `gc_stats: int = 0` (the allocator's statistics at exit: 1 one line, 2 also one line per collection), `type_stats: bool = false` (the type storage's statistics at exit), `effect_trace: string? = null` (append one JSON line per executed effectful operator to this file; null, the default, writes none; see "Effect trace"), `opstats: bool = false` (print the kernel-timing table at exit: one row per operator with its calls, total time and time per call, as the module that serves the kernels measures them), `variant_trace: bool = false` (print one line for every value whose type the runtime reads while relocating it: the value, the type it is read as, and the tag and field count it carries), `block_trace: bool = false` (count the block space's live blocks per size class and snapshot those counts at the live-byte high-water mark, so the exit report's `blocks-at-peak:` lines say what was alive at the peak; needs `gc_stats` on to be printed) |
| `onnx::export_model` | `out: string = ""` (the model file; required by the pass; see below), `target: string = ""` (the runtime whose capability data decides whether a node this backend lowers is one that runtime has; `none` switches the check off), `trace: bool = false` (print every lowered call with the facts of its arguments to standard error), `dump: bool = false` (print the prepared graph that is translated, as `std::rgir` does), `prep_stats: bool = false` (print the size of the graph when the export receives it and after its preparation) |
| `std::cxx::saturate` | `rounds: int = 6` (rounds of saturation of the standard rules library), `strict: bool = false` (keep the rules that hold bit for bit, as `safe_fp=true` does for `std::opt`) |
| `std::jgir` | `canonical: bool = false` (keys in a canonical order, so two runs compare byte for byte), `egraph: bool = false` (write the document `egraph-serialize` reads, whose e-classes are the classes of a program with several writings; the community's `egraph-visualizer` opens it) |

What stays in the environment is the environment of the process, not of a pass: `CAMEL_HOME`, `CAMEL_STD_LIB`, `CAMEL_PACKAGES`, the logging and diagnostics-format variables, and `CAMEL_STARTUP_PROFILE`. The growth budget of the rewrite engine is the `growth_budget` parameter of the passes above; it is not read from the environment. The switches are options and pass parameters: `--gc`, `--spaces`, `--gc-stress`, `--gc-check`, `--commit-check`, `--coll`, `--max-recursion-depth`, `--max-macro-depth`, `--max-static-rounds`, `--native-stack-guard`, `--profile-mode`, and the `gc_stats`, `type_stats` and `effect_trace` parameters of `std::profile`; a test-only pass is named in the pipeline.

### Passes of modules

The `std::` prefix belongs to the passes of the core. A pass of a module is named by the module: `tiles::compile`, `tensor::fuse`, `onnx::export_model`. A pass has one name and no short alias: the name is the one its declaration writes, and resolution reads the written name. Every pass, core or module, is a body-less declaration of the module's `.cml` file — `export func fuse::<F>(f: F): F! when is_function::<F>()` — and `registerModulePass` binds only its kernel. The compiler builds neither a graph nor an operator group for such a declaration. The core does not know the names of modules.

A module's passes run only where the pipeline writes them: the pipeline is composed explicitly, so importing a module never adds a pass. A library whose pass is needed (autodiff needs `std::macro` before it) diagnoses the missing pass and says which one to add, and a tag whose reading pass is absent draws a warning. The parameters of a module's pass are its declaration's `with` list, checked like the core's.

A pass written in Camel (`<module>::<function>`, `kernel/execute/camel_pass.cpp`) declares its parameters as the `with` parameters of that function: `with <label: string, n: int> export func report::<F>(p: F): F!` is run as `mymod::report label="x" n=21`. The names, order and types of the `with` parameters are the pass's parameters (design principles 6.4 and 10.3). A `with` parameter has no default in source, so each one is required: leaving one out is `SemanticDiag::ParamArgumentMissing` at the call in the pipeline, and the message names the parameter. A parameter of such a pass is a `bool`, an `int`, a `float` or a `string`: an `int[]` or a nullable `T?` parameter needs a default (`null` for the omittable case), and a default belongs to the declaration in the module's `.cml`, which is where the pass's parameters are read from.

### Common Passes

The optimizing passes below are implemented in C++, and their registered names say so: they live
under `cxx`, `std::opt` and `std::cxx::fold` and the rest. The optimizing passes written in
Camel are the module `opt` (`opt::fold`, `opt::cse`, `opt::dce`, `opt::saturate`), and the two sets
are compared against each other before either is deleted: the same program is put through the C++
pass and the Camel one, and the two graphs are read with `std::jgir canonical=true` and compared
byte for byte (`test/plans/feat/opt/cxx_isolation.plan.toml`).
The names the C++ passes had before that separation are gone with it: `std::opt::fold`, `std::opt::inline`,
`std::inline` and the rest are not aliases, and a pipeline that still writes one is refused as an unknown
pass (`Pass <std::opt::fold> not found, available passes are: ...`, exit 1) rather than quietly resolved.
The one name that stays is `std::opt`, the default pipeline's own name: it is the choice "optimize by
default", today the C++ implementation, and nothing about a program that names no pass changes.

- `std::cxx::inline`: inline-only rewrite pass; default target strategy is `std::cxx::hybrid`
- `std::cxx::small` / `std::cxx::arm` / `std::cxx::hybrid`: explicit inline target strategies
- `std::cxx::devirtualize`: runtime-native devirtualization pass
- `std::cxx::specialize`: runtime-native specialization pass
- `std::opt` (default pipeline name: `std::opt`): integrated optimization entry point; repeats call rewriting (`devirtualize`, `specialize`, `inline`), `fold`, `cse`, `algebra`, and `dce` until stable, within shared growth and round limits
- `std::cxx::algebra`: the rules library's simplification, `rules::simplify`, so its laws are the rules in `src/stdlib/rules.cml` and a law is written once. Under `safe_fp=true` it runs `rules::simplify strict=true` (design principles 8.4: strictly equivalent float algebra); `safe_fp=false` is the default, not permission for lower precision, approximate functions or arbitrary special-value assumptions. It is valid without `std::cxx::fold` before it; `std::opt` runs fold first, which exposes the coefficient forms the corpus measurements use. `neutral_only=true` keeps the C++ reference mode (the integer neutral elements alone). Quote parameterized passes in PowerShell; parameters are validated before any pass runs.
- `std::cxx::fold` / `std::cxx::cse` / `std::cxx::dce`: standalone constant folding, common-subexpression elimination, and dead-code elimination. The Camel implementations of the same three are `opt::fold`, `opt::cse` and `opt::dce`
- `std::cxx::order`: the transitive reduction over ordering edges -- an order edge A -> C goes away when a path of order edges or of one `sync` block's chain already orders the two ends (docs/design/evaluation/evaluation.cn.md); the statements of a `sync` block are one chain, carry no redundancy and also carry "used", so they are never dropped. The control-edge kind is still in the graph, so until it is removed this pass keeps reducing control edges too: the CTRL edges that a data path, a `sync` chain or another control path already orders, with branch/loop boundaries and arm anchors retained and unselected arms never treated as mandatory dependencies. `std::opt` runs it once after its other stages finish
- `std::defunctionalize`: give every function value the form the design asks for, so that no closure and no call through a value is left. A function type the program gives values becomes one `enum`: a variant per function the program takes as a value, with the values that function captured as that variant's data, so the tag is in the value's type. A call through a value becomes a direct call of the function the tag names, with the captures as trailing arguments; a tag only known at run time becomes one match on it — `:enum/tag`, one arm per variant taking that variant's captures out of the value — and a tag known where the value is built is folded away, as is a family of one variant. Not an optimizer: it changes which calls are direct and not how much code there is. It is also the first step of `std::opt`, which runs it as part of its own definition -- the driver inserts no pass on a program's behalf (design principles 10.1, 10.2) -- so `camel m.cml std::opt std::fvm` is the whole pipeline of a program that wants its calls through values to be direct calls. Naming it runs it where it is written, and writes what it did and what it refused (`report=true`); the run `std::opt` makes inside itself stays silent, because a report there would land on the program's own output. It writes the values the program wrote: the shell's own value of the entry function is left as it is, so no program gets its entry point re-encoded. A family it cannot see whole is left on the old form, and the pass names the type and the reason (`RuntimeDiag::DefunctionalizationIncomplete`, `0x04100017`): a value read by a node that is not a call (a higher-order operator such as `map` calls it inside the operator), a function that is called directly as well as held as a value, a call whose callee waits on something, a value handed to a parameter declared as another function type (a lambda that returns its write where the parameter says `void`), a type that is an argument of the entry function. It guesses nothing: guessing which function a call reaches would change which effects run.
- `std::fvm`: high-performance bytecode VM scheduler
- `std::jit`: JIT-enabled bytecode VM scheduler. The JIT generates code for x86-64 only. In a build for another processor (arm64 macOS; `ENABLE_FASTVM_JIT` off) `std::jit` is accepted and runs the program on the bytecode interpreter, as `std::fvm` does, with the same results; the build says so once in its log (`-v`: `std::jit: this build has no native code generator ...`). It is a log line and not a warning, so the same command line runs on every platform, also under `-Werror`
- `std::gir`: dump the current graph IR and hand the program on, as a translation pass does (design principles 10.1); a pipeline that is to print and stop ends in `std::nop` (`camel f.cml std::gir std::nop`), and without it the pipeline falls through to `std::run` and runs the program
- `std::cxx::saturate`: saturate the standard rules library (`src/stdlib/rules.cml`) and stop there, leaving the program in the state where a value has several writings — the state the extractors read, and nothing else is changed: no writing is extracted, so every equivalent writing is still in the graph. `rounds: int = 6` bounds the rounds of saturation, `strict: bool = false` keeps the rules that hold bit for bit (design principles 8.4). The dumps of that state draw each class as a dashed cluster of its writings and make an input edge leave the class of the value it reads: `camel f.cml std::cxx::saturate std::gir` (`std::rgir` styles it, `std::jgir` carries the classes and `std::jgir egraph=true` writes the document `egraph-serialize` reads; the `_regions` and the role-annotated variants of the DOT dumps draw it too). They draw no cost: which writing a target would keep is the target's judgement, and the kernel has none. A pass that consumes a program — `std::fvm`, `std::jit`, `std::prl`, `std::cpp`, `onnx::export_model` — is not given that state at all: the driver stops with `PassNeedsExtraction` unless the pipeline names the extraction, `rewrite::extract cost=<module>::<function>` (for example `camel f.cml std::cxx::saturate rewrite::extract cost=rules::nodes std::nvm`).
- `std::profile`: profile the run and print a report when it ends (see "Profiling a run: `std::profile`")
- `tensor::fuse`, `onnx::export_model`: passes contributed by modules. Writing `<module>::<pass>` on the command line loads the module `<module>` when the program has not imported it, so a program need not import a module only to be translated by its pass. A module that cannot be found, or that has no such pass, leaves the name unknown (`RuntimeDiag::UnrecognizedGraphPass`)

### Pass order: `std::macro` before the inlining passes

Macro operators over functions (`grad`, `with_grad`, `vjp` of `autodiff`) transform a function's graph as compiled. Run `std::macro` first (`camel m.cml std::macro std::opt std::fvm`): it expands them ahead of time and the later passes optimize the result. Without `std::macro`, or with it after `std::cxx::inline` / `std::opt`, the operator runs with the program; to keep that working, the inlining passes inline nothing into the functions an unexpanded macro operator will transform (every function, when the operator's function argument is not a constant, e.g. a parameter). Such a pipeline gives the same results but leaves those functions unoptimized. See `docs/design/transforms/skeleton.cn.md`.

### What `std::macro` reports

`std::macro` replaces a call of a `#macro` function or macro operator by its result when every argument is a constant. Two things can keep a call in the program:

- **An argument is not a constant.** This is the normal case and not a failure; nothing is printed. With `-v` a log line on stderr names the call and the argument: `[WARN] <Macro> 'count' at m.cml:11:17 stays a run-time call: argument 1 is not a constant.`
- **The evaluation fails**: an operator raises an error (division by zero, `autodiff: no derivative rule for operator ...`), an exception escapes, or the evaluation needs more nested calls than the evaluator's limit (64 unless `--max-macro-depth` says otherwise). This is a run-time fault, the fault of the pass (design principles 9.8): `RuntimeDiag::MacroEvaluationFailed` (`0x0400000E`, stage `pass:std::macro`), located at the call, with the reason (`short` format; the suggestion and the diagnostic name follow): `(m)m.cml:19:17: [Error]: 'boom' could not be evaluated by std::macro: DivisionByZero: Attempted division by zero. ...` The pipeline stops there with exit code 1; no later pass runs and the program is not executed.

Consequences of the rule:

- A failing macro call stops the pass **even if the call would never be reached at run time** (a call in a function nothing calls, or in an arm that is not taken): `std::macro` evaluates every macro call whose arguments are constants.
- A macro recursion deeper than the evaluator's limit (64 frames by default) is a failed evaluation, so a program that runs without `std::macro` can fail with it (`count(40)` for `#macro func count(n) => int { return if n == 0 then 0 else 1 + count(n - 1) }`). The message names the limit and how to raise it: `'count' could not be evaluated by std::macro: the evaluation needs more than 64 nested calls (at 'count'). The limit is set with --max-macro-depth <n>.`
- Effects that the failed evaluation performed before it failed have happened at pass time (once per round of the pass). They are not repeated, since the program does not run.
- Without `std::macro` in the pipeline nothing changes: the call is an ordinary call and fails, if at all, when it is reached.


### Profiling a run: `std::profile`

    camel m.cml std::profile std::fvm
    camel m.cml 'std::profile json="profile.json"' std::jit
    camel train.cml --arg steps=50 'std::profile top=0' std::nvm

`std::profile` is a pass of the core, written before the scheduler like `std::stats`: it hands the
program on unchanged and starts a recording session, and the driver writes the report when the run
ends, on standard output (on standard error under `--output-format json`, so the diagnostics array
keeps its shape). It works for every back end, because nothing in it belongs to one:
`std::nvm`, `std::fvm`, `std::jit`, `std::prl` and the Tiles scheduler all record. Written after a
consuming pass it never runs, like any other pass.

What the report holds:

- **Operators.** One row per operator that ran: the device it belongs to (`cpu`, or the device
  when a `tiles:` operator drives one), the calls, the total time, what the first call cost and
  the mean of the calls after it, the share of the operator time, and the allocation part of the
  row (see below). The first call is printed apart because it pays one-time setup (a thread pool,
  a region compiled by NVRTC); a mean that mixes it in says nothing about a step.
- **Plans and bytecode.** Two entries of the phases section (text: `phases`; JSON: `phases`, with `spans`, `ns`, `first_ns`), apart from the operator table and printed only when one ran, are not operators: `exec:plan`, the computation of the execution-plan fact of a graph version (once per version a back end runs), and `fvm:bytecode`, the compilation of graph versions to bytecode by `std::fvm` (the program's graphs at the start, and each version made while the program runs, on its first call). Their spans and times are in the entry; they are in no operator count, and their time is not counted in "time inside operator calls"
- **Allocations.** The same rows carry what the Camel allocators did during the call: the time
  spent inside them (and its share of the row), the number of allocation calls, how many of them
  were data blocks, and the payload bytes those blocks asked for. An aggregate row above the
  steps gives the totals for the run and the part inside operator calls; the step block gives the
  allocations of one round. This is what separates an operator's arithmetic from the allocation
  and packing it does: a boundary timer alone cannot. The allocators counted are the block space
  (`mm::Block::create` / `grow`), the collected heap (`mm::autoSpace()`) and the permanent space
  (`mm::permSpace()`); see "What the allocation row does not see" below.
- **Steps.** A step is one round of a loop of the program: every back end reports the rounds of a
  loop from the same place (`src/stdlib/std/exec/include/camel/execute/loop_frame.h`). The report picks the loop that
  carries the most operators per round as the step loop (the training loop of a training step) and
  gives the operators, kernels, transfers, waits and allocations of one round, with the wall time
  as the median of the rounds (a mean is at the mercy of whatever else the machine was doing). A
  program with no loop reports the whole run as one step.
- **The device.** Kernel launches, bytes host->device and device->host, synchronisations, and the
  time the module spent compiling device code at run time (NVRTC). A module that drives a device
  reports these itself (the Tiles module does, through `src/stdlib/tiles/include/tiles/internal/
  profile_hooks.h`); the CPU path reports zero.
- **Compilation.** The self time of every phase of the compilation that happened before the run:
  parse, `compile`, `gct`, `gir`, `encode`, the import and load of each module, and one line per
  pass. The driver turns the phase recorder on when the pipeline names this pass, so no phase
  file is written and `--time-phases` is not needed.
- **Hints.** One entry per loop that runs on the host, with the place in the source, its
  operators, its rounds, and why it did not go to a device. The reason names the operator that
  stops it (`tensor:sum` is not element-wise) or says that the body is a pure element-wise chain
  that a device could take, and that nothing places it there yet.

The recording is always compiled in and costs one flag check where it is off: an operator call
costs a timestamp pair (the report prints what that costs on the machine it ran on), a loop round
costs a few counter reads, and an allocation in one of the three value spaces above costs one flag
check too (a timestamp pair and a few relaxed atomic adds when the session is on). The allocation
time is charged inside the operator's own wall time, so a row measured with the session on is very
slightly slower than the same row with it off; the report states the pair cost and the row's
allocation time separately, so the arithmetic and the instrument can be told apart. Nothing is
measured under `--timeit`, whose own report replaces the program's output.

**What the allocation row does not see.** The instrument counts calls the Camel allocators serve,
not every allocation the C++ program makes. A `malloc` behind `new` (the `Block` header itself,
a `std::vector`'s buffer), a BLAS library's own packing buffers, and a `memcpy` the kernel runs
over memory it already owns are invisible: the report calls the remainder "kernel time" and
cannot split it further. The free side is not timed either: the report times allocations, not
the free-list push or the collection that reclaims a block, so the column is a lower bound on
the allocator's cost. A first touch of a newly reserved segment is charged to the kernel that
writes the memory, not to the allocator. And the row is per operator URI, not per graph node: two
nodes of the same operator share a row. A parallel operator's allocations on worker threads are
counted as outside operator calls, because the attribution is per thread.

A run of a training step, short:

    PROFILE camel
      backend              std::nvm
      device               cpu
      run                  820.66 ms
      operator calls       1082 (time inside them: 817.28 ms, 99.6% of the run)
      measurement overhead 50 ns per operator call or allocation (one timestamp pair)
      allocations          5432 calls (2311 block payloads), 44.31 MiB requested, 1.93 ms inside the allocators
                           inside operator calls: 5401 calls (2311 block payloads, 44.31 MiB), 1.91 ms; the rows below

    steps - the loop at test/cases/modules/autodiff/mlp_step.cml:51:33: 50 rounds (49 measured)
      operators per step   21 (min 21, max 21)
      allocations per step 108.2 calls (46.2 block payloads, 908.0 KiB payload, 39.0 µs in the allocators)
      wall per step        median 16.22 ms, mean 16.25 ms, min 5.30 ms, max 56.16 ms

    operators (device, calls, total, first call, mean after the first, share of operator time,
               allocation: time (share of the row), allocator calls, block payloads, payload bytes)
      cpu  tensor:matmul                       100    291.43 ms      2.17 ms      2.92 ms   35.7%   1.21 ms (0.4%)       100         100   12.40 MiB
      cpu  nn:adam                              50     40.46 ms      1.23 ms     800.6 µs    5.0%   0.42 ms (1.0%)       300         300    7.80 MiB
      ...

### ONNX export as a pass (`onnx::export_model`)

    camel m.cml std::macro std::opt onnx::export_model out=model.onnx

`onnx::export_model` is a translation pass contributed by the `onnx` module. It writes an ONNX model and hands the graph on like any translating pass; write `std::nop` after it when the program is not to be executed.

- **What is exported**: the entry function (`main`) as the preceding passes left it. The pass looks for nothing else in the program: a function other than `main` is exported by a program that makes it a model and saves it (`model(fn, example)->save<out: p>`), not by this pass. `std::macro` expands macros before the pass when the program uses `grad`, `with_grad` or other macros. `std::opt` may run before it to prepare the graph; the pass itself also inlines the calls its export simplification can inline, including the call of `main`.
- **Where it is written**: the parameter `out`, which is required. A run without it is refused and writes no file.
- **What the pass does itself**: it binds each parameter's declared type and shape to a model input, re-infers node types, inlines calls that are not recursive (including the call of `main`), unrolls recursion the declared shapes make static, and folds what those types make constant on its private copy of the function; the program's own graphs are not modified. The pass does not expand macros.
- **Refusal**: if the graph still needs one of those (a macro operator such as `grad` is not expanded; a call remains that no simplification removes; a parameter has no element type or shape), or contains something ONNX cannot express (an impure operator, an operator without a lowering), the pass writes no file and exits non-zero with the diagnostic `RuntimeDiag::TranslationRefused` (`0x0400000B`, stage `pass:onnx::export_model`); the message names the pass to run. Every refusal has a source position: the offending node when there is one, otherwise the entry function (`main`). An effect anywhere in `main` is refused at the effect (`println`, a file read), not left out of the model. The pass inlines the call of `main` itself, so it also works without `std::opt`; `std::macro` is still needed for programs that use `grad` or `with_grad`.

**`main` is the model.** A program that only computes is exported by the pass, with nothing written for the export in the program (not even `import onnx`: naming the pass loads the module):

    camel model.cml std::macro std::opt onnx::export_model out=model.onnx
    camel model.cml --arg p=weights std::macro std::opt onnx::export_model out=model.onnx

The pass translates the entry graph itself, that is the computation of `main`:

- **Inputs**: one per parameter the entry graph still has, `with` parameters first, named like the parameter. An array parameter must write its element type and every extent in the type (`f32[?, 3]`); an unknown extent (`?`) is a dynamic axis (symbolic size `<name>_dim<axis>`). A parameter whose element type and shape cannot be written is refused, naming the parameter. A number is a rank-0 input. A struct or tuple gives one input per leaf, named by its path (`p_fc1_w`, `t_0`). A `main` without parameters gives a model without inputs (a constant model).
- **Weights**: a parameter given a value with `--arg` at export is a constant of the graph and becomes an initializer, named after the parameter or, for a struct, after its fields (`w`, `b`). So the usual split is: data as ordinary parameters (inputs), weights as `with` parameters, which are initializers when their values are supplied at export and inputs when they are not. A training step written as `main` (weights in as `with` parameters, updated weights in the result) is exported without values: the weights are inputs and outputs.
- **Outputs**: the value `main` returns; a tuple or struct is expanded into one output per leaf (`output`, or `output_0`, `output_1_w`, ...).
- **Where it is written**: the parameter `out`, which is required here.
- **Refusal**: as above, at the construct: an effect (`println`, a file read), an unexpanded macro (run `std::macro`), a call no simplification removes, an operator without a lowering; a parameter without an element type or shape is refused naming the parameter. There is no separate check that the program is "pure": a program that does more than compute exports one of its functions with `model` and `save`, and the refusal says so.

To check an exported model against the program itself, run the program with the same values and compare: `camel model.cml --arg x=x.npy --arg p=weights -o out` writes what `main` returns in files a NumPy script reads.

Running the program without passes (`camel m.cml`) runs `main` normally: `model` and `save` are ordinary calls there, so a program can make a model from a function applied to values that only exist at run time (random initial weights, a path from `get_env`) and save it, which the pass cannot do because it never runs the program.

### Warnings

A warning (a `[Warn]` diagnostic) does not stop a program. The table lists the compiler's warnings about effects and the warnings of the pipeline; for the others (`ExitInUnusedBranch`, `MatchWithoutDefault`) see [diagnostics.md](diagnostics.md).

| Name | Code | Where | Meaning |
|---|---|---|---|
| `SemanticDiag::UnusedAssignedValue` | `0x031001C3` | the assignment | The value an assignment to a variable stores is read by nobody. Assigning is not an effect, so what it drops is a value, and it is reported the way any result nobody uses is. Remove the write, or read the variable after it |
| `RuntimeDiag::PassesNeverRun` | `0x0410000F` | no source position (a command-line matter) | Passes are written after a scheduling pass that answered with an empty graph; they will not run. Printed with the program's warnings (the last element of the stderr array in JSON mode) |
| `RuntimeDiag::ConstantExpressionFaults` | `0x04100015` | the expression | `std::cxx::fold` (also inside `std::opt`) met an expression whose operands are all constants and whose evaluation faults (`1 / 0`). It is not folded: the program behaves the same with and without the pass, and the fault is reported with its position if the run reaches the expression. Printed on stderr when the pass has run, once per expression, before the next pass |


- **A program that compiles without an error** prints its warnings on **stderr**, once, after compilation and before the first pass runs, at the default log level (no `-v` needed). In the default `text` format a warning is written like an error, starting with `warning[SemanticDiag::UnusedAssignedValue]: ...`, with the source line and `help:`; in the `short` format, one line per warning: `(module)file:line:col: [Warn]: text suggestion (name=SemanticDiag::UnusedAssignedValue, code=0x031001C3)` (a warning without a source position is written `():?:?: [Warn]: ...`). With `--output-format json`, one JSON array on stderr with the same objects as the error array below (`"severity":"Warn"`). When there is no warning the report is the empty array `[]`: a report is always one document, so a reader always parses an array (an empty report is not an empty stream).
- **stdout is the same in both modes as without warnings**: the program's output, and the diagnostics array only when there is an error. Tools that parse stdout are not affected.
- **A module that has an error** shows its warnings with the errors on stdout, warnings first (in the same array in JSON mode); they are not repeated on stderr.
- `camel check` prints them the same way. `--timeit`, `camel inspect`, `camel-cpp` and the debugger do not print warnings.

### JSON diagnostics (`--output-format json`)

Errors are printed on stdout, after any program output, as a JSON array of objects (`[` and `]` each on a line of their own, one object per line):

```json
[
{"range":{"start":{"line":6,"character":13},"end":{"line":6,"character":14}},"severity":"Error","code":"0x04000001","source":"Camel","message":"Attempted division by zero.","data":{"stage":"run","name":"RuntimeDiag::DivisionByZero","moduleName":"m","modulePath":"m.cml","suggestion":"..."}}
]
```

- `range` is 0-based; `data.modulePath` is the file the diagnostic is located in, and `data.moduleName` the name the diagnostic carries for its module (the module's name is its file's name, [language reference, modules](reference/modules.cn.md), section 1; or the file stem for a diagnostic located by a position only). A diagnostic without a source position (an unknown pass name, a pass a module does not provide, passes that never run) has an all-zero range and both empty: what it is about is in `data.stage` (`pass:<module>::<pass>`) and in `message`.
- `data.name` is the stable diagnostic name; `code` is its numeric form.
- Every graph a pass commits (and every graph the front end encodes) is validated structurally, in release builds as well: node, slot and edge references in range, inputs and outputs mirroring each other, `PICK` arm counts, a `GATE` with a value and a control input, a direct call passing as many arguments as its callee takes. A violation is a `RuntimeDiag::PassInternalError` naming the pass that committed the graph, before anything runs.
- An exception that escapes a pass without being a diagnostic (graph validation when a rewrite is committed, a cycle met while a scheduler builds its execution order) is reported as `RuntimeDiag::PassInternalError` (`0x0400000C`) with stage `pass:<name>`, the exception text in the message, no source position, and exit code 1. It marks a defect of the compiler, not a refusal of the program. The stage names the pass even when it is a scheduling pass, so it does not tell whether part of the program had already run. An exception outside any pass is reported as `InternalDiag::UnknownInternalError` with stage `internal`.
- `data.stage` tells where in the pipeline the diagnostic was raised: `parse`, `typecheck`, `compile` (see "Resource limits"), `pass:<name>` for a rewrite or translation pass (including an unknown pass name), `run` for a scheduling pass (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`), or `internal`.
- `data.fixes`, when it is there, is the change the diagnostic asks for, in the shape of an editor's code action: an array of fixes, each applied on its own, and inside each one an array of edits that are applied together. An edit replaces the text its `range` covers with `replacement`, counted like every other range here (0-based lines and columns, `end` exclusive). The empty range inserts, the empty `replacement` deletes, and the edits of one fix name disjoint ranges of the file the diagnostic is located in (`data.modulePath`): they are applied to the text as written, never to the text an earlier edit produced.

  ```json
  [
  {"range":{"start":{"line":2,"character":16},"end":{"line":2,"character":17}},"severity":"Error","code":"0x02000007","source":"Camel","message":"Expected ',' or ')' before 'b'.","data":{"stage":"parse","name":"SyntaxDiag::MissingComma","moduleName":"m","modulePath":"m.cml","suggestion":"The items of a list (parameters, arguments, elements) are separated by ','.","fixes":[{"title":"insert ','","edits":[{"range":{"start":{"line":2,"character":15},"end":{"line":2,"character":15}},"replacement":","}]}]}}
  ]
  ```

  (For `func add(a: int b: int)` written on line 2: the fix inserts at column 15, the space that is already between `int` and `b`, so the file gets `a: int, b: int` and not `a: int , b: int`.)

  A fix is offered only where the compiler knows the text to write, so `fixes` is absent where there is nothing certain to write and `suggestion` is then the advice in words. A reader that gets `fixes` may apply them without asking; a reader that does not must not invent one. Whether a code offers fixes at all is a column of `diagnostics/registry.tsv` — `edit`, or `none: <cause>` naming why not — and `docs/diagnostics.md` prints it for every code; `node scripts/diagnostics-catalog.mjs --check` refuses a declaration that says neither. The cause is one of `runtime` (the report is raised while the program runs, so there is no text to rewrite), `choice` (the repair is a decision only the writer can make), `context` (the repair is known but is not one text: it needs a second place, another file, or a restructuring) and `internal`. A fix is not for tools alone: the `text` format prints it too (see "Diagnostics" above), so a reader who never sees the JSON is told the same change, and the `short` format still prints no fix (one line for the diagnostic itself, with any cause layers below it). A new diagnostic declares one of the two in that column, so "every code carries a fix or the reason it has none" is checked rather than remembered.

### Effect trace (`std::profile effect_trace="..."`)

Giving `std::profile effect_trace="<file>"` in the pipeline makes the process append one JSON line per executed effectful operator (any operator not registered as pure or as state-only in the operator-traits registry: `println`, file I/O, the operators of `python`, ...), in call order. `report=false` keeps the text report of `std::profile` out of the program's output:

    camel m.cml 'std::profile effect_trace="trace.jsonl" report=false' std::nvm

A `var` is a name for values: declaring, reading and writing one emit no event.

```json
{"seq":0,"uri":":io/println","stage":"run","origin":{"file":"a.cml","line":12,"col":5},"payload_sha1":"...","payload":"string=hello|||"}
{"seq":1,"uri":":io/println","stage":"run","origin":{"file":"a.cml","line":13,"col":5},"payload_sha1":"...","payload":"i64=5|||"}
```

- `stage` is `macro` while `std::macro` evaluates a call ahead of time and `run` otherwise.
- `origin` is the 1-based source position of the operator node, or `null` when the node has none (nodes synthesized by passes).
- `payload_sha1` hashes the printed argument values, taken before the operator runs.
- `payload` is the text that is hashed: each argument as `type=value` followed by `|`, the normal arguments first, then `||`, then the `with` arguments (in the hashed bytes the two separators are `0x1f` and `0x1e`). It is cut to 2048 bytes; a cut line also carries `"payload_truncated":true`, and `payload_sha1` still covers the full text.

The trace is written by a wrapper installed where operator URIs are resolved, so all back ends (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`) and the macro evaluator are covered. It does not record whether the operator ran inside a `sync` scope. The file is truncated at the first effect of each process. See `kernel/include/camel/core/effect_trace.h`.

### Resource limits

Limits of the compiler and the back ends. A pass that reaches one of its limits stops transforming and passes the program on (it means the same, it is only less optimized), unless the table says it fails.

| Limit | Value | Adjustable | When reached |
|---|---|---|---|
| Growth of `std::cxx::inline`, `std::cxx::specialize`, `std::cxx::devirtualize`, `std::opt` (nodes copied by specializing and inlining; one budget for all rounds of `std::opt`) | 4096 nodes | `growth_budget=<nodes>` on the pass, e.g. `std::opt growth_budget=8192` or `std::cxx::inline growth_budget=0` | nothing further is specialized or inlined; the remaining calls stay calls. Logged with `-v`; and when a round of `std::opt` finds nothing left to change while the inliner had left a call for this budget, that round ends the pass with `RuntimeDiag::OptimizationStoppedShort` (`0x04100019`) naming the budget and the call, not with `std::opt: fixpoint after N round(s)` — a spent budget is not a fixed point (`-Wno-optimization-stopped-short`, `-Werror` as for the round count below) |
| Size of a graph that `std::cxx::inline` inlines into | 4096 nodes | no | that call is not inlined |
| Rounds of `std::opt` | 16 | no | the program is passed on as it is, with `RuntimeDiag::OptimizationStoppedShort` (`0x04100019`, stage `pass:std::opt`) saying how many rounds ran and naming the graphs the last round still changed -- and, when that round changed only the entry wrapper, naming the functions the wrapper carries (`the last changed 'main'`) instead of the wrapper, which is where the run starts rather than a function of the program, so a pass that did less than its name says is not silent about it. It is a warning, not a failure: the run continues with the program as it stands. `-Wno-optimization-stopped-short` silences it, `-Werror` makes it an error |
| Type-only specializations of one recursive function (a tensor argument whose shape changes at every level of the recursion) | 8 | no | the call keeps its callee |
| Non-tail recursion, the same on every scheduler: `std::nvm`, `std::fvm`, `std::jit` (interpreted calls and calls compiled to native code count alike) and `std::prl` (the count follows an element onto the worker thread that runs it) | 1000 open calls | `--max-recursion-depth <n>` (1 to 1000000) | the program stops with `RuntimeDiag::MaxRecursionDepthExceeded` (`0x04000004`, stage `run`, exit 1) at the call expression that would be open call 1001; what ran before it has run and its output is written. The message gives the limit (`Maximum recursion depth (1000) exceeded when evaluating graph '...'.`), the suggestion the option |
| Native stack used by recursion in code `std::jit` compiled to native code (a self-recursive function whose branch arms were inlined, e.g. after `std::cxx::inline`) | the count of the row above, and the native stack of the thread: a native call is refused when less than 256 KiB of the stack is left | the option and variable of the row above; the size of the stack itself is the operating system's (`ulimit -s`) | Under any limit the option accepts, a native recursion either finishes or stops with `RuntimeDiag::MaxRecursionDepthExceeded` at the recursive call, as interpreted code does. Where the count is reached first the message is that of the row above (`camel f.cml std::cxx::inline std::jit`: `depth(999)` runs, `depth(1000)` is the diagnostic). Where the stack fills first the message says so, as for the nested calls of `std::nvm` (`Maximum recursion depth (101112 open calls: the native stack of the thread, 8188 KiB, is full) exceeded ...`): with a limit of 1000000 and the default 8 MiB stack of a release build, a native recursion of `depth` runs to about 100000 levels (about 80 bytes of stack a level, measured on Linux x86-64; the debug thread, sized from the limit and capped at 64 MiB, still meets the guard before 900000 levels). Compiled code compares its stack pointer with the bound before every native call; with `--native-stack-guard off` that check is off like the interpreters' |
| Native stack of a thread on `std::prl` | as in the next row: apart from the count, one more nested call is refused when the fixed margin is reached (the last 256 KiB of the stack, on every platform) | `ulimit -s` and the like (a worker thread's stack is at least 8 MiB: the process's stack limit on Unix and the executable's stack size on Windows where those are larger) | `MaxRecursionDepthExceeded` at the call; the message then gives the number of open calls and the stack size. `std::prl` runs its graphs on the bytecode interpreter on worker threads, so a direct recursion and a recursion through a function value keep their calls on the heap and the count decides; only an element call of a higher-order operator runs as a nested activation of the interpreter loop on the native stack. The default limit (1000) is far from reaching the guard on the default 8 MiB worker stack (see the cost table below) |
| Native stack of a thread, on every back end | the thread's stack (8 MiB for the main thread on Linux by default; Windows tools link 192 MiB; a Debug build of the tool runs the command on a thread sized from the recursion limit, 32–64 MiB, see the margin below) | `ulimit -s` and the like | a call that would nest on a nearly full native stack (less than 256 KiB of the stack left; the last 256 KiB are kept free on every platform, see the margin below) is refused with `MaxRecursionDepthExceeded` before the limit above is reached; the message says the native stack is full. This is what keeps a raised limit from ending in a segmentation fault. The stack bounds are read on Linux (glibc), Windows and macOS (Windows is also verified; macOS is implemented but has not been compiled or run); on another platform the limits cannot be raised above their defaults |
| Ahead-of-time evaluation of a `#macro` function by `std::macro` | 64 evaluator frames (a self-recursion of 32 levels: `count(31)` is evaluated, `count(32)` is not) | `--max-macro-depth <n>` (1 to 1000000) | the evaluation has failed: run-time fault `RuntimeDiag::MacroEvaluationFailed` at the call, the pipeline stops (see "What `std::macro` reports"). The evaluator nests on the native stack (about 630 bytes a frame), and is stopped the same way when the stack is nearly full |
| Graph space (the runtime graphs of the program; a function takes about 1 to 2 KB) | 256 MB in all, reserved by segments as the program needs them | `--spaces graph_mb=<megabytes>` | `RuntimeDiag::MemoryExhausted` (`0x04000014`, exit 1), located at the function whose graph was being encoded, naming the space, the usage, the limit and the variable. Stage `compile` when the program itself does not fit, `pass:<name>` when a pass made it grow |
| Permanent space (types and layouts; a function takes about 0.6 to 2 KB, and what a pass creates is never released) | 256 MB in all, by segments | `--spaces perm_mb=<megabytes>` | `RuntimeDiag::MemoryExhausted`, as above, without a position unless the function being compiled is known |
| Meta space (constants and function values of the graphs being compiled; about 1.2 KB for every function, lambda or branch arm that owns one) | 256 MB in all, by segments | `--spaces meta_mb=<megabytes>` | `RuntimeDiag::MemoryExhausted`, stage `compile`, located at the function being compiled |
| Auto space (run-time values, garbage collected) | the memory of the host | no | `RuntimeDiag::MemoryExhausted` (stage `pass:<scheduler>`), saying that the host refused the allocation |

**What the recursion limit counts** is the same on every back end: each call of a function that is open and was not a tail call, whether it is written as a call, made through a function value, or made by a higher-order operator (`map`, `filter`, `fold`, `scan`, `pairwise_fold`, `pairwise_scan`, `foreach`) for an element. A call in tail position replaces its caller and is not counted (see `docs/design/execution/execution.cn.md`), so tail recursion of any depth runs under any limit. The arms of an `if` are tail calls of the function they are written in. The one call the program does not make itself, the run-time's call of `main`, is not counted. So with a limit of L, for `func depth(n) => int { return if n == 0 then 0 else 1 + depth(n - 1) }` called from `main`, `depth(L - 1)` is the deepest call that runs, on `std::nvm`, `std::fvm`, `std::jit` (interpreted and compiled to native code) and `std::prl`: `depth(999)` with the default. Passes that change which calls exist (`std::cxx::inline`) change what is counted, as they change the graph.

**Setting it.** `--max-recursion-depth <n>` on the command line; `n` is an integer from 1 to 1000000. Anything else (0, text, a larger number) is refused on standard error (`Invalid --max-recursion-depth value: '0'. Expected an integer from 1 to 1000000.`) with exit code 1 before the program is compiled. There is no `.opencmlrc` key. Without the option every scheduler stops at 1000, and the parallel scheduler counts like the others (design principles 3.6).

**What a raised limit costs** (measured on Linux x86-64, release build):

| Back end | Where a call lives | Per open call | Deepest recursion on an 8 MiB stack |
|---|---|---|---|
| `std::nvm` | frame in the frame pool (heap), and one activation of the interpreter loop on the native stack | about 1.6 KiB of native stack, about 100 bytes of frame | 4827 calls; then the diagnostic (without the stack check the process crashed) |
| `std::fvm`, a direct call | frame in the frame pool and an entry of the interpreter's own call stack, both on the heap; no native stack | about 100 bytes | the limit (999000 ran under a limit of 1000000) |
| `std::fvm`, an element call of a higher-order operator (a call through a function value enters the callee the way a direct call does, on the interpreter's own call stack) | as above, plus a nested activation of the interpreter loop on the native stack | a nested activation of the interpreter loop on the native stack (size not measured) | the diagnostic at a raised limit, before the count; without the check the process crashed |
| `std::prl` | frame in a per-graph pool (heap); the call itself on the bytecode interpreter's own call stack (heap), and a nested activation of the interpreter loop on the native stack only for an element call of a higher-order operator | no native stack for a direct call or a call through a function value; a nested activation as in the row above | the limit (a direct recursion of `depth(1000000)` under a limit of 1000000 stopped at the count, measured); the guard comes first only where the calls nest, as in the row above |

**The margin of the default limit** (measured on Linux x86-64, release build; the per-call costs are the guard counts of the table above divided by the stack the guard leaves usable): the guard keeps the last 256 KiB of the thread's stack free on every platform and back end (a call is refused when less than 256 KiB is left; `nativeStackNearlyExhausted` in `src/kernel/execute/limits.cpp`), so what the deepest recursion the default allows needs of the native stack is what its calls take plus that margin: about 1.9 MiB on `std::nvm` (1000 open calls at about 1.6 KiB), about 340 KiB on `std::cxx::inline std::jit` (1000 levels at about 80 bytes), and just over 256 KiB wherever the calls keep off the native stack (`std::fvm`'s calls and `std::prl`'s calls, direct or through a function value); an element call of a higher-order operator adds its nested activation there (and in compiled code a call through a function value does too). The default 8 MiB stack of Linux therefore leaves a factor of 4 or more for the calls measured above; with a smaller stack the result is the "native stack is full" diagnostic above, not a crash. On Windows the default stack of a thread is 1 MiB, which with the fixed margin leaves 768 KiB usable — less than the 1000 open calls of `std::nvm` (2.4 to 2.9 KiB a call on that platform) and far less than the nested static expansions need; the tools are therefore linked with a 192 MiB stack in every configuration (`/STACK`, `tools/libcamel_tool.cmake`), which holds the 1000 open calls, the 128 nested static expansions and the 448 expression layers; a debug build also runs the command on the sized thread there, and that path has not been measured on Windows. On Linux and macOS the stack of the main thread is the process's stack limit (8 MiB by default) and no linker option changes it; a Debug build of the tool runs the command on a thread sized from the run's recursion limit (`src/tools/camel-cli/main.cpp`, with `kernel/include/camel/utils/big_stack_thread.h`): `clamp(limit × 8 KiB + 128 × 68 KiB + 8 MiB, 32 MiB, 64 MiB)`. The default keeps 32 MiB, which above the fixed margin leaves 31.75 MiB usable. That sizing is from the measured need of unoptimised frames: on x86-64 an interpreted call nests about 8 KiB of native stack (a release build's about 1.6 KiB) and the build of 128 nested static expansions about 64 KiB each, so the 7.75 MiB usable of an 8 MiB stack would meet the guard before 1000 open calls and before 128 expansions. A raised limit adds 8 KiB per open call, 68 KiB for each of the 128 nested static expansions, and an 8 MiB margin. The 64 MiB cap is there because the margin is the other way round from Windows: on Unix 128 MiB would leave 127.75 MiB usable, and a native recursion of 900000 levels under a limit of 1000000 would finish instead of meeting the guard; compiled `depth` at about 80 bytes a level takes about 69 MiB for those levels, more than the 63.75 MiB the cap leaves usable, so the cap keeps that stopping point below 900000. A release build stays on the main thread, whose frames are far from that margin; a debug build runs on the sized thread whatever the process stack limit is. The worker threads of `std::prl` are created with a stated stack size, 8 MiB at least, on every platform: a thread created without one would have 512 KiB on macOS, and under a host that loads `libcamel` on Windows (`python.exe`) the 1 MiB of that host (`kernel/include/camel/utils/big_stack_thread.h`, `src/stdlib/std/exec/work_pool.cpp`). The macOS side of this has not been run. A host that loads `libcamel` itself (the Python package) runs with the stack of that host. On Windows a host thread keeps all but the fixed 256 KiB margin usable: Python 3.12's main thread reports 1984 KiB (so does a thread asked for 1 MiB with `threading.stack_size`), which leaves 1728 KiB, and a 1024 KiB stack leaves 768 KiB; an ordinary module compiles there.

The frame pool of `std::nvm` and `std::fvm` is sized with the limit: 4 KiB per call that may be open (about 4 MiB for the default), at most 256 MiB; it is reserved once and only the part in use is touched. A recursion of functions with very large frames can fill it before the count is reached; that is the same located diagnostic, saying the frame pool is full. Running time is not affected by the limit. `--native-stack-guard off` switches the native-stack check off; it exists to measure where the stack really ends and is not for normal use.

The three space limits bound the size of the compiled program, not of one graph: they are totals that only guard against a compiler that does not stop allocating (a pass whose unrolling or inlining never ends is stopped by the graph or permanent space filling up, and the time that takes grows faster than the limit, which is why the defaults are not larger). `std::profile gc_stats=1` prints the occupancy of the three spaces at exit, with the allocator's own line (`[camel] spaces: ...`: bytes in use, high-water mark, bytes reserved, segments, allocations, limit).

The other limits marked "no" are compile-time constants (`generic.h`, the inliner's configuration); there is no command-line option or `.opencmlrc` key for them (`.opencmlrc` only configures the pass list).

`std::opt` unrolls a recursion whose arguments are constants one level per round (`fib(15)` would become its whole call tree); the growth budget is what stops it. `onnx::export_model` runs the export simplification on the entry program (inlining calls that are not recursive, including the call of `main`) and does not expand macros. A pipeline that runs `std::opt` before it is still subject to the inliner's growth budget for what `std::opt` has to do, for example `std::opt growth_budget=8192`; a call left after both is refused with `TranslationRefused` rather than exported partially.

---

### The collector (`--gc`)

Run-time values (arrays, strings, tuples, structs, function values, maps, tensors) are reclaimed by one collector that runs only at safepoints: calls, the element calls of higher-order operators, pass boundaries. A value never moves: an object keeps the address it was allocated at while it is alive, and a collection marks what is reachable and frees the rest.

| Place | Holds | Budget |
|---|---|---|
| the elder space | small objects, handed out of a free list of fixed-size slots | `--gc growth_percent=<n>` above its first segment, which is its floor |
| the large-object space | one block per object above `--gc large_threshold_kb=<kilobytes>` (default 4 KB) | `--gc large_budget_mb=<megabytes>` is the floor of the bytes it may hold between collections, `growth_percent` their growth above it |
| the block space | the data blocks of run-time values (an array's elements, a string's bytes, a tensor's storage), given back as soon as the last owner is gone | `--spaces block_mb=<megabytes>`, 2048 MB by default |

A collection marks the elder and the large-object spaces and sweeps what the marks did not reach. `--gc heap_limit_mb=<megabytes>` bounds what those two hold together: an allocation that crosses it asks for a collection at the next safepoint, and what is still alive above it then, an allocation past one and a half times it before a safepoint, or a single value larger than it, stops the program with `RuntimeDiag::MemoryExhausted`, which names the space, the request, the usage, the limit and the option.

`--gc` takes five keys -- `large_threshold_kb`, `large_budget_mb`, `growth_percent`, `heap_limit_mb`, `graph_mb` -- and no key chooses a collector: any other key is refused (`Invalid --gc key: 'kind'. Expected large_threshold_kb, large_budget_mb, growth_percent, heap_limit_mb, graph_mb.`, exit 1).

The data blocks of run-time values (an array, a string, a tensor) come from the block space, which gives a block back as soon as its last owner is gone. Its limit is 2048 MB and `--spaces block_mb=<megabytes>` raises it; a block that does not fit stops the program with `RuntimeDiag::MemoryExhausted`, which names `--spaces`. The graph space asks for a collection when it holds `--gc graph_mb=<megabytes>` more than it held after the last one (default 64); without a collection the graphs of the versions a program no longer uses would accumulate.

Related settings, as pass parameters and options:

| Setting | Meaning |
|---|---|
| `std::profile gc_stats=1` (`2`) | One line on standard error at exit (`[camel] gc: ...`): minor and major collections and the cause that asked for each, objects moved and promoted, megabytes allocated per space, what the elder space, the blocks promoted values hold and the large-object space hold and have reserved, the time the program was stopped (`minor_pause_ms`, `major_pause_ms`) and the longest single stop (`..._max_ms`). `2` adds a line per major collection. The graph space's part of the `[camel] spaces:` line, beside `graph_used_kb` and `graph_peak_kb`, says what the sweeps of the graph space left: `graph_collections` (sweeps), `graph_sweep_ms` (their total time), and the largest and the last count of Programs and graph versions still held after a sweep (`graph_programs_max`, `graph_programs_final`, `graph_versions_max`, `graph_versions_final`) `std::prl gc_stats=...` reports the task graphs and collections of the scheduler itself |
| `std::profile block_trace=true` | The exit report of `std::profile gc_stats=...` prints, before its per-class lines, how many blocks were alive when the block space reached its high-water mark of bytes (`[camel] blocks-at-peak: blocks=<n> of <created> created`), and then one line per size class (`[camel] blocks-at-peak: size=<KB>KB blocks=<n> bytes=<n>`, largest first, at most six). The counters are one relaxed atomic add per allocation and release, and a snapshot is taken when the peak is reached: what it answers is which size classes held the peak, not an exact account (the snapshot is taken while other threads may still be allocating). Off by default, and nothing runs while it is off |
| `std::profile type_stats=true` | One line on standard error at exit (`[camel] types: ...`): for each kind of type object in the permanent space (`tuple`, `function`, `array`, `struct`, ...), `objects/bytes` allocated by the core type system, then how many types the type table holds and how many constructions it answered with an existing object (`interned=`, `intern_hits=`). It tells which kind of type a program or a pass keeps allocating; module-defined types are not counted |
| `--gc heap_limit_mb=<megabytes>` | Limit on what the elder and large-object spaces hold together. Without it the heap is bounded by the memory of the machine only. An allocation that crosses the limit asks for a major collection at the next safepoint; if what is alive still exceeds the limit after it, or the program allocates past one and a half times the limit before it reaches a safepoint, or one value is larger than the limit, the program stops with `RuntimeDiag::MemoryExhausted`, which names the space (`auto`, run-time values), the request, the usage, the limit and the option |
| `--gc growth_percent=<n>,large_budget_mb=<megabytes>` | Pacing of major collections: allocation allowed between two of them, in percent of what the last one left alive (default 400), and its floor for the large-object space and for the block bytes of values promoted to the elder space (default 64 MB; the floor of the elder space itself is its first segment, 32 MB) |
| `--gc promotion_age=<n>` | Minor collections a value survives before it is promoted (1 to 15, default 4) |
| `--gc-check verify=...`, `--gc-stress ...` | Diagnostic modes for people who write operators in C++: `--gc-check` and `--gc-stress` are described under "The collector" |

## Information Display

- `-V`, `--version`: Show version information. The footprint line names the build: `(Build <footprint>)` for a Release build, `(Debug <footprint>)` for a Debug build, and `(Profile <footprint>)` for the instrumented build, the one whose run-time diagnostics are compiled in (`npm run profile`). The word is the switch that decides whether the binary carries those diagnostics, so the test runner reads this line rather than the directory an install was collected into: one directory holds both an ordinary build and an instrumented one  
- `--gpu-info`: Print a JSON object describing the installed Tiles GPU backend. The `status` is `available` when the driver sees a CUDA device and NVRTC answers, `unavailable` when a runtime requirement fails, or `not_built` when the install has no CUDA backend. `driver_version` is the CUDA Driver API version integer (for example, `12080` for CUDA 12.8). `nvrtc_version` is a major.minor string. The report includes `device_count` and a `reason` for an unavailable backend. Unread values are JSON null. The query does not allocate a CUDA context or compile a kernel. Use this command on the host taking a measurement. The `gpu` field in `build-info.json` records the same query at install collection time.
- `-h`, `--help`: Show help information  
- `camel docs [<module>...]`: Show documentation of package or module  
- `camel about`: Show copyright and project information  
- `camel zen`: Show the Zen of Camel
- `camel explain <name or code>`: Describe a diagnostic (see "Diagnostics")

`docs`, `about`, `zen` and `explain` are subcommands: the first word of the command line, not options. The spellings `--docs`, `--about`, `--zen` and `--explain` are unknown options, and `-a` is `--ast` under `inspect`.

---

## check: Code Health Checker

`-i` and `-s` use the frontend directly, without initializing managed runtime heaps, an execution context or built-in modules. Diagnostic formats, positions and error limits remain the same. Plain `check` still performs semantic checks.

    camel check [options] <cml file or directory>

- `-i`, `--lexical-only`: Lexical analysis only: only lexical errors (an illegal character, an unclosed string) are reported, nothing is parsed  
- `-s`, `--syntax-only`: Lexical and syntax analysis only: stops once the file is read into a syntax tree; names, types and imports are not checked  
- `-O`, `--output-format <text|short|json>`: Format of diagnostics (default: `text`)  
- `-N`, `--max-warning <num>`: Warnings shown; `--color`, `--max-errors` and the `-W...` options work as for a run (see "Diagnostics")  
- `-c`, `--config <file>`: Path to rule definition file  
- `-e`, `--ignore`: Ignore definition files  
- `-o`, `--output <file>`: Output file (default: console)  
- Available global options: `-v` / `-vv` / `-vvv` / `-vvvv`, `--verbose`, `--log-level`, `--log-preset`, `--log-include`

Errors are printed on standard output and warnings on standard error, in the same formats as for a run. `camel check` does not run the program. Its exit code is 1 when it found an error and 0 when it found none (warnings alone do not count).

---

## check-module: Exported Resource Report

    camel check-module [options] <module.cml>

`camel check-module` compiles a module, reads the resources recorded on each function it exports, and compares them with an interface baseline kept beside the source (`<module.cml>.interface.tsv`). The baseline is the tool's own file and is separate from the module cache: cache on, cache off and a cleared cache report the same interface. A missing baseline is recorded and the check succeeds. One line is printed for each exported function whose signature differs, naming the recorded and current signatures; a function the baseline lacks and a baseline function the module no longer exports are reported too. The exit code is 1 when anything differs and 0 when the exported interface matches.

- `--baseline <file>`: compare with this baseline file instead of the one beside the module  
- `--write-baseline`: record the module's current exported interface in the baseline and stop with exit code 0  
- `-O`, `--output-format <text|short|json>`: format of compilation diagnostics, as for a run; the interface report itself is text  
- Available global options: `-v` / `-vv` / `-vvv` / `-vvvv`, `--verbose`, `--log-level`, `--log-preset`, `--log-include`

`camel check-module` does not run the program.

---

## inspect: Intermediate State Viewer

    camel inspect [options] <cml file>

- `-t`, `-T`, `--tok`, `--token-stream`: Print lexical tokens  
- `-s`, `-S`, `--cst`, `--concrete-syntax-tree`: Print Concrete Syntax Tree (CST)  
  Tokens are printed one per line: index, `line:column`, what precedes the token (`n` a line break, `s` white space or a comment, `-` nothing), kind, text; comments are tokens too. The tree names its nodes after the productions of the grammar; a level that only passes on leaves no node (`a + b` is an `AdditiveExpr` directly over two `RefData`).
- `-a`, `-A`, `--ast`, `--abstract-syntax-tree`: Print Abstract Syntax Tree (AST)  
- `-c`, `-C`, `--gct`, `--graph-construct-tree`: Print Graph Construction Tree (GCT)  
- `-g`, `-G`, `--gir`, `--graph-ir`: Print Graph Intermediate Representation (GIR)  
- `--tns`, `--topo-node-seq`: Print topologically sorted node sequence  
- `--ops`, `--operators`: List the operators of the built-in module and of every module the program imports, one line `OPERATOR {json}` per overload: module, name, URI, parameter counts, declared purity (`pure`, `effectful`, `state`, `undeclared`), signature and where the signature comes from (`resolver`: `declared` for the prelude's declaration itself, `static` or `dynamic` for a C++ rule, `helper` for a rule that wraps a computed resolver), then the operator's access list -- one item per resource it touches, with the read/write mode of that access -- and the three facts derived from it: whether the accesses are itemized (`accesses_declared`), whether it reaches state outside the program (`external`) and whether it can fault (`may_fault`). An operator that itemizes none is read as writing the global resource, and that is the one item it prints. e.g. `OPERATOR {"module":"<builtin>","name":"__add__","uri":"std:op/add_l","with":0,"norm":2,"purity":"pure","signature":"(x: int, y: int) => int pure","resolver":"declared","accesses":[],"accesses_declared":true,"external":false,"may_fault":false}`  
- `--gen`, `--gene-code`: Generate code from AST  
- `--copies`: Print what the execution plan decided about every update node — an append, a path assignment, a sort rebinding, a training step's `sgd(params, g, lr)` — one line `COPIES <file>:<line>:<column> <update> <verdict>` per update, where `<update>` is the name the program writes (`append`, `set_index`, `sort_i`, `sgd`) and `<verdict>` is `in-place` (the plan proved the old value has no other holder and hands its storage to the update), `by-count` (the plan could not prove it, so the update asks the array's own reference count at run time), `declared` (the operator declares it reuses an operand and has no in-place form to say it — `nn:sgd`, `nn:adam`, whose value is a tree walked leaf by leaf; the row records the claim, and whether the run allocated is not something this command measured) `copied` (the plan proved the old value has a holder the update must leave alone, or it handed the copying form the value it was given, so the in-place form runs) or `undecided` (the plan holds the node and decided nothing about it -- the call is the copying form of the operator, which allocates by construction; no rule proved that it must, and the word exists so that a slot nobody decided is not read as a decision to copy). One line per graph follows with the count `COPIES <graph> updates <n> in-place <n> by-count <n> declared <n> copied <n> undecided <n>`, and a graph there is nothing to read for prints `COPIES <graph> no-plan`. `declared` and `by-count` are kept apart on purpose: one is a claim and the other a measurement, and a criterion written as "`in-place` or `by-count`" is not satisfied by a `declared` row. The decision is the plan's and the operator's (`camel/runtime/exec_plan.h`, `StorageReuse`; `camel/core/operator_table.h`, `inPlaceForm` and `declareReusesOperand`) and this command only prints it: this is the reading the direct-SSA plan's S3b uses to ask whether an update reuses its input's storage (`camel/runtime/storage_reuse.h`). The step's number is the plan's, and the plan's steps move: it names a stage, not a promise.
- `--reuse`: Print what every operator node's result was told about the storage it gets — one line `REUSE <file>:<line>:<column> <op> uses=<n> last-use=<position|-> alias=<yes|no|unknown>` per operator node, in the plan's order. `<op>` is the name the program writes (as in `--copies`); `uses` counts the nodes that read the value (its norm, `with` and control users — the reverse of the input table; `sync` and order edges are not reads); `last-use` is the topo position after which the planner says the value is never read again, `-` when nothing reads it. `alias` is `unknown` and never a guess: whether another live value shares the bytes behind this one is the number of holders of a block, which only the array can be asked (`Array::canWriteInPlace`), so a compile-time reading cannot answer it. One line per graph follows — `REUSE <graph> operators <n>`, and `REUSE <graph> no-plan` for a graph there is nothing to read for — then one line for the program: `REUSE observed plans <n> reuse-input <n> by-array-count <n> copy <n> counts in-place <n> copied <n>`. That last line is the run-time half, printed from counters the profile already keeps (`profile::planUpdateMarks`, `profile::arrayCountAnswer`): the first four numbers are what the plans decided -- how many plans, and how many of their nodes each of the three `StorageReuse` marks names -- and the last two are what the arrays answered when an in-place update asked. The mark is `by-array-count` and not `by-count` on purpose: `--copies` prints `by-count` for every update whose storage the plan left to the array, including the in-place forms the plan decided nothing about, while this field is the narrower count of nodes the plan actually marked `ByArrayCount`. A run whose only update is `nn:sgd` (a `declared` row, where nothing asks the array) reads zeros here and reuses storage all the same: these are answers to a question, not a measure of how much reuse a run did. Under `inspect` nothing executes, so the two count columns are 0 — that is the reading of "plans, and no run", not a defect, and `alias=unknown` with a 0 count is the compile-time and the run-time half of one question, not two answers that disagree. On a run (`camel --reuse program.cml <passes>`), only the `REUSE observed` line is printed, at the end, where both groups of counters exist (`camel/runtime/operator_reuse.h`)  
- `--loop-state`: Print, for every value of a loop's state, the answer the execution plan's rule gives about writing that state in place beside the form that decision names for the updates of the round, and whether the two agree. One line per state the plan can compare: `LOOPSTATE <file>:<line>:<column> state <j> plan=<in-place|copying|unchanged|no-array> form=<in-place|copying|unchanged|no-array> initial=<copied|reused> agree=<yes|no>`, where `plan` is the answer of the rule the plan computes from the frozen graph (the state's round value is one chain of updates, every value on that chain has one reader, the loop's first value is a private copy or a value this graph made and nobody else holds, and no reader takes the loop's value as the sequence of its rounds), `form` is the operator the run calls for that chain, read off the same decision (`ExecPlan::operatorUriFor`): the in-place form where the storage is handed over, the plain form where the round copies, `initial` is whether a copy of the first value stands between it and the loop, and `agree` is whether both answers and that fact agree. `unchanged` is the reading's word for a state whose round hands it back as its own value: the chain has no update at all, so nothing is written and nothing is copied (the round's result holds the state's own reference) and `--copies` prints no row for it; `no-array` is its word for a state whose value is not an array: there is no storage of the state to write and the round makes its own value (a struct or tuple rebuilt, an array field handed along, not copied). Both are the reading's words, not decisions the rule gives: the rule's answer and the decision stay "not in place". A state whose chain needs an input the reading cannot reach prints `LOOPSTATE <place> state <j> not-compared: <reason>` instead and is not counted as an agreement. The program's line is `LOOPSTATE observed plans <n> states <n> agree <n> disagree <n> not-compared <n>`, where `states` counts the states the two answers could be compared for. This reads the decision `docs/design/values/memory.cn.md` gives the memory plan and decides nothing (`camel/runtime/storage_reuse.h#dumpLoopStateReuse`).
- Available global options: `-v` / `-vv` / `-vvv` / `-vvvv`, `--verbose`, `--log-level`, `--log-preset`, `--log-include`

`inspect` exits 1 when what it prints depends on a program that did not compile. A `--gct` dump builds the graph construction tree and a `--gir` / `--tns` / `--instances` / `--facts` / `--tags` dump reads the program graph: when the build fails, the diagnostics are reported and nothing is dumped. A `--gct` dump stops at the construction tree, so an error that only the later graph stages would find does not suppress it. `--tok` / `--cst` / `--ast` / `--gen` read only the parse tree and can exit 0 on a program with semantic errors. `--ops` loads every module the program imports and lists its operators; if one of those modules failed to compile — most importantly a declaration file (a `.cml` beside a `.cmo`) that exists and could not be loaded — the listing would be missing that module's operators, so the diagnostics go to standard error with a line naming the module and its declaration file, no listing is printed, and the exit code is 1. A module the program does not import is not loaded and cannot fail the listing.

---

## Related Tools

Camel CLI (`camel`) handles run, check, and inspect. Formatting is provided by a separate tool:

- **camel-format**: Format `.cml` source files. Usage: `camel-format [options] <file>`  
  - `-i`, `--inplace`: Write back to file  
  - `-t`, `--tab-size <N>`: Indent size (default 4)  
  - `-u`, `--use-tabs`: Use tabs  
  - `-q`, `--quote-prefer <single|double>`  
  - `-m`, `--max-width <N>` (default 80)

- **camel-cpp**: Translate a `.cml` to C++ and build an executable in one step.
  - Usage: `camel-cpp <file.cml> [-o <executable>] [passes before std::cpp ...]`
  - Equivalent to: `camel <file.cml> std::cpp > <name>.cpp`, then `$CXX` (default `c++`, `clang++` on Windows) with `-std=c++20 -O2 -ffp-contract=off -I$CAMEL_HOME/include` and the archives the generated `CAMEL_LINK` manifest names: every program links the kernel archive statically, and a program that uses a runtime module also links `std`, `fmt` and the module's archives statically. A built program needs no shared `libcamel`. See [cpp_export_build.md](cpp_export_build.md).
  - The built program reports its own execution time on request: with the environment variable `CAMEL_TIME` set (to anything), it writes one line to standard error at exit, `camel-time exec_ns=<n>`, the wall time in nanoseconds of the program's own `main` (the run of the translated entry, without process start-up). Off by default; implemented once, in `run` of `camel/rt/core.h`.

Other tools: `camel-codegen`, `camel-pr` (the profiler), `camel-db` (the debugger), `camel-ls` (the language server). All are built under `build/tools/` and installed with `camel` into `out/latest/bin/`.

### Release and Debug installations

The two build configurations are installed side by side, each with its own `bin`, `libs`,
`include` and `stdlib`, and each addressed by its own `CAMEL_HOME`:

| Build | Command | `CAMEL_HOME` | Artifacts |
|-------|---------|--------------|-----------|
| Release | `npm run build` | `out/latest` | `out/latest/bin/camel` |
| Debug | `npm run debug` | `out/debug` | `out/debug/bin/camel` |
| Profile | `npm run profile` | `out/latest` | `out/latest/bin/camel` (RelWithDebInfo) |

On Windows the tools carry an `.exe` suffix (`out/latest/bin/camel.exe`); on Linux and macOS the
names are as in the table.

A Debug build keeps the assertions that a Release build compiles out, and reports itself as
`(Debug <footprint>)` in `--version`; it also logs the `debug` and `trace` levels that a Release
build strips (see "Threshold"). A debug installation does not overwrite `out/latest`, so a
Release binary stays available for comparison; point `CAMEL_HOME` at the tree you mean to run.
The test runner's `--build debug` / `CAMEL_TEST_BUILD=debug` does the same choice for the tests
(`docs/test-plans.md`, "The Debug Build And The Debug Layer").

---

## Examples

```bash
# Run the main file (positional)
camel main.cml

# Run with input and passes via options (no positional required)
camel --input main.cml --passes std::gir,other

# Run and record performance
camel -P main.cml

# Measure only std::jit across 10 fresh executions
camel --input test/cases/linear/fib_recursive.cml --timeit std::jit/10

# Emit the timeit summary as JSON
camel --input test/cases/linear/fib_recursive.cml --timeit std::jit/10 --output-format json

# Translate to C++ and build an executable (one step)
camel-cpp test/cases/linear/nvm/fib.cml -o fib

# Format code (use camel-format, not camel format)
camel-format -i src/xxx.cml

# Syntax check only and output in JSON
camel check -s -O json src/

# Print intermediate representation
camel inspect --gir main.cml

# View Zen of Camel
camel zen
```




