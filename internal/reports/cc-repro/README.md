# Reproduction scripts for the `cc-prelim` readings

**Where it runs.** These are Windows instruments. A reading's identity is a clean checkout plus the build stamp
of `<tree>/out/<tag>` (`build-info.json`), every step is driven from PowerShell, and the default binary is
`<tree>/out/latest/bin/camel.exe` -- so `repro.ps1` on Windows is what takes a reading, and `repro.sh` does not
change that: each `tables/<name>.sh` hands its whole argument list to `tables/<name>.ps1` and needs `pwsh` on the
host, and a table whose instrument is a Windows one is still not reproducible through it on Linux. The list, by
dependency (each row's evidence is the instrument named in `TABLES.md` and in that ps1's own header):

| dependency | tables | a Linux host (`pwsh` + `node` + `git` + `python`) |
|---|---|---|
| no instrument in the tree: it writes its provenance and refuses (exit 2) | `stage-faults-injected`, `stage-faults-roots` | ✅ runs, and refuses -- that is the whole of what it does |
| `pwsh` + `node`/`python` + a `camel` built for that host, named with `-Camel`; no Windows-only tool in the chain | `libraries`, `perf-bounds`, `perf-cores`, `perf-e-size`, `runtime-cost`, `rewrite-eqsat`, `crosslang`, `tensor-d`, `mlp-four-stage` | ⚠ not as shipped (the default binary is `out/latest/bin/camel.exe`); with `-Camel` these run, and take a *Linux* reading, which is not the recorded one |
| a Windows mechanism in the instrument itself | `perf-matrix`, `perf-startup` (`run_cell.ps1`: `out\latest\bin\camel.exe`, `G:\DevEnvs\LLVM\bin\clang++.exe`, `prog-<rep>.exe`, `ProcessorAffinity`/`High`), `perf-b1-size` (`size-sweep.ps1`: `ProcessorAffinity` and `High` on itself) | ❌ the instrument cannot start there |
| one leg portable, one leg Windows-only | `local-rewrite` (segments + consistency: `python` + `camel`; the five share-of-time columns: wpr + WPA), `rewrite-native` (the line counts: pure `python`; `same_graph_pct`: the `camel-remote.ps1` plan run) | ⚠ half of it |

A `.sh` entry therefore reproduces a table on Linux only in the ⚠ rows, and only against a build of that host
handed in with `-Camel`; in the ❌ rows it stops where the table refuses, and the refusal names what is missing.
No shell entry makes the sixteen tables reproducible on Linux, and this file does not claim one does.

One script per table the paper's data contract names, in the tree, so a reading can be re-taken by anyone:
sixteen tables, two entries, the tree's own instruments. Nothing here produces a number by itself -- every
script drives an instrument that already exists (`benchmarks/`, `benchmarks/cc/paper-data/`,
`benchmarks/rq1/matrix/`, `benchmarks/rq2/`) and shapes what that instrument printed.

**Two entries, one implementation.**

```powershell
pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-bounds -DryRun
pwsh -File internal/reports/cc-repro/repro.ps1 -Table perf-startup -Size bench -Reps 1 -Cores 2 -OutDir D:\Temp\cc-repro\perf-startup
```

```bash
./internal/reports/cc-repro/repro.sh perf-bounds -DryRun
./internal/reports/cc-repro/repro.sh perf-startup -Size bench -Reps 1 -Cores 2 -OutDir /d/Temp/cc-repro/perf-startup
```

(If the checkout does not carry the executable bit, `bash internal/reports/cc-repro/repro.sh <name>` is the
same entry.)

`tables/<name>.sh` hands its whole argument list to `tables/<name>.ps1`: one implementation, so the two entries
cannot drift, and the identity it writes is the ps1's. What each table needs from the host -- and which of them a
Linux host can take -- is the list at the top of this file. The freeze night runs these same scripts -- there is
no second set.

## The identity of a reading (D-1202-149)

Not the exe's sha256. The same sources with `dirty=false`, built twice, give a byte-identical `camel.exe`
(`lenA=lenB=1186304`, no differing run), so the build is deterministic; but the build stamp records the
*tree's* state, so a rebuild on a dirty tree writes a different exe from the same sources. A sha256 therefore
says when a build happened, not what it is built from.

    identity = revision  +  dirty  +  footprint

* `revision` -- `git rev-parse HEAD` of the clean checkout the reading belongs to;
* `dirty` -- must be false: **a dirty tree is refused**, because its reading belongs to no tree;
* `footprint` -- the build stamp's name for the binary (`<config>_<content-fingerprint>_<archive>/...`), read
  from `<tree>/out/<tag>/build-info.json` and checked against the tree by `scripts/build-info.js check` -- the
  same test `camel-remote.ps1 -NoBuild` runs before a plan, so a reading and a plan run agree on what "built
  from this tree" means.

Every script writes that identity to `<out>/identity.json` and `<out>/identity.txt` **before** the first step,
so a half-finished run still says which tree it was for. The exe's sha256 is written beside it as a note. The
identity segment is overridable (`-Tree`, `-OutDir`, `-Camel`, `-Tag`), and nothing is welded to today's date,
paths or machine. A CSV written by an instrument is left header-clean (`check-headers.mjs` reads line 1 as the
header) and gets `<csv>.identity.txt`; a CSV these scripts write themselves carries the identity as its first
`#` line.

## What each table runs

`TABLES.md` is the mapping sheet: table -> instrument command -> defaults -> where the output goes -> whether it
has been run from here. The four things that hold for all sixteen:

1. every parameter (revision, compiler, options, back end, threads and affinity, size, rounds) is a parameter
   with a default that is the value the preliminary reading used;
2. only the tree's existing instruments and benchmark programs are called -- no script here starts a clock;
3. each script's header says what it measures, where it has run and how long it takes, and where it writes;
4. `-DryRun` prints every command line and runs none, so the mapping above is auditable without a build.

## Outputs are not committed

The default output directory is `$TMPDIR/cc-repro/<table>` (`/tmp/cc-repro/<table>` under sh). Readings belong
in the paper's data directory, never in the tree.

A reading never dirties the tree it is a reading of. A driver that writes its CSV beside itself rather than
into `--out` (`w8-field-equality.mjs` is the one as written) would do exactly that, and the next run would then
refuse the tree it had only just measured; so `tables/_common.ps1` carries the convention for every table --
`Save-TreeFile` keeps the bytes, the driver runs, the result is copied to `<out>`, and `Restore-TreeFile` writes
the bytes back (or removes the file if it was not there) and refuses by name if the path did not come back as it
was found. `rewrite-eqsat` is the one table that calls a driver of that kind today, and any table that gains one
follows the same shape.

## The gaps, one by one

These are part of the delivery, not a disclaimer: each is a place where "reproduce it with the tree's own
instruments" is not yet true, named with who holds the missing piece and what would close it. None of them was
closed by writing a measurement here.

| gap | where the missing piece is | what closes it |
|---|---|---|
| `stage-faults-injected`, `stage-faults-roots` are qualitative: one row per injected fault or symptom, traced to a cause, with the check that caught it. No corpus of injected faults is a directory in the tree, and no driver turns a symptom into a row. | assembled by hand from runs of the fault plans the rows name (`internal/reports/cc-prelim/stage-faults-*.meta.json` records the provenance). | a fault corpus plus a plan that prints `kind,fault,injected,caught_commit,caught_difftest`; until then the freeze night re-reads the plans the rows cite, by hand. |
| `local-rewrite`'s five share-of-time columns (`read`/`scalar`/`tensor`/`infer`/`handoff`) come from a sampling profile (wpr + WPA) of four ablation configurations. `benchmarks/rq2/ablation.py` gives segment times and consistency, not an attribution. | the WPA attribution driver is in the cap-probe lane's scratch: `D:\Temp\cap-probe-*` holds its output tables, and the driver itself is not in this tree. | the cap-probe lane hands the driver to `internal/reports/cc-repro/tables/` (or the freeze night runs WPA by hand and hands in `-Attribution <csv>`). |
| `perf-startup`'s `cpp` leg: `benchmarks/rq1/matrix/run_cell.ps1` hardcodes the clang compiler for its cpp branch, so the matrix's cpp cell is clang. The g++ leg is a separate driver. | `D:\Temp\cpp-gxx-leg.ps1` on the workstation (it repeats run_cell's cpp branch with `G:\DevTools\CLion 2025.1.1\bin\mingw\bin\g++.exe`); `-CppLeg gxx` refuses and names it. | commit that driver under `benchmarks/rq1/matrix/` (it is a driver, not a reading), or add a compiler parameter to `run_cell.ps1`. |
| `perf-cores` and `perf-e-size` have no parser from the instrument's own line (`--timeit` spans; `train_ns` and its parts) into the contract cells: the `perf-cores` family in `paper-data.mjs` is a placeholder, and `perf-e-size` returns no rows. | `benchmarks/cc/paper-data/paper-data.mjs`, the `perf-cores` and `perf-e-size` families. | a family that reads the log line into cells -- a `paper-data.mjs` change, the freeze-night seat's, tested against one cell per back end. |
| `libraries`'s `lines` column: the preliminary reading's unit is `code_lines` (comments and string literals removed: 1509 for differentiation, 7 for quantization), and the counter exists only as the function `code_lines` inside `benchmarks/cc/paper-data/e3-recount.py`, whose `main()` runs on import and takes the stage triple -- there is no single-file CLI. | `benchmarks/cc/paper-data/e3-recount.py`. | a small `code-lines.py <file>...` beside it, or accept `wc -l` (4605 / 71) with the comment delta stated in every table that uses the column. |
| `tensor-d`: the D1/D3 peer is `mlp-e-size.pytorch.py`, but D2 (image pipeline) has no peer program in this tree at all -- the second batch took it. | nothing in this tree; the peer program lived in the second batch's scratch. | the freeze night either reuses the D1/D3 peer pattern for D2 (a small PyTorch/numpy image pipeline written and reviewed as a peer program) or leaves D2's cell empty with that reason. |
| `perf-cores`'s C3 column: the contract has C0..C4, the matrix's `programs.tsv` carries only `c0,c1,c2,c4` -- C3 is the k-fold training program, which lives outside `benchmarks/rq1/matrix`. | `benchmarks/rq1/matrix/programs.tsv`; the k-fold program itself is in the second batch's material. | add the k-fold program to the matrix (with its check and bench arguments), or accept four columns and name C3 as not-in-matrix in every table that carries it. |

## The three runs taken from here (2026-12-02, pin tree `28d89986de`, footprint `fb581f497065_archive/docs/items_55_g28d89986de`)

| table | command | result against the committed reading |
|---|---|---|
| `rewrite-native` | `-Tree D:\Projects\Camel-wt\v020 -OutDir D:\Temp\cc-repro-runs\rewrite-native` | `e3-recount.py` at this tree: fold 52/323, cse 131/120, dce 28/79 -- **all three stages agree with `cc-prelim/rewrite-native.csv` exactly**; `inline` 87 (lang) reproduces, its 1328 (cxx) needs the inline pair, which this triple does not cover |
| `libraries` | `-Table libraries -Tree ... -OutDir ...` | `rules` 203 (differentiation, 126+77) and 1 (quantization) **agree exactly** with `cc-prelim/libraries.csv`; `lines` is `wc -l` (4605 and 71) against the reading's `code_lines` (1509 and 7) -- the difference is comments and string contents, and the `code_lines` CLI does not exist in the tree (see `TABLES.md`) |
| `perf-bounds` | `-Table perf-bounds -Only fib` | a number where the preliminary CSV has none: `fib,1.099245` (`T1`=212338500 ns, `T_serial`=193167600 ns, 618 ms) |

The other thirteen are listed as not run from here, with what each one needs.