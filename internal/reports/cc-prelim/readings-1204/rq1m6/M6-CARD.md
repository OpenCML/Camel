# `RQ1-M6` Start-up row — what the spec asks, what exists, what is missing

Tree read: `origin/integration` @ `2a70c813b9` (worktree `vmap-arms`). Nothing was run: no `camel`, no build.

## 1. The spec, verbatim (`READINGS-SPEC.md` L94–100)

```
### RQ1-M6 Start-up row
- **Claim:** Table perf-matrix, row "Start-up (ms)": `std::cpp` -opt and +opt, CPython, Node, clang, tensor peer (`\mock{?}`).
- **Path:** native `std::cpp` translation + clang; external peers.
- **Metric:** start-up as in §0; for `std::cpp` the three parts separately and their sum; median over programs and rounds.
- **Programs:** the 12 rows A1--C4 (`std::cpp`, CPython/Node/clang per pairing); D1--D3 for the tensor peer (`mlp-e-size.pytorch.py`, `image-pipeline.numpy.py`).
- **Not:** g++ numbers (2.97--4.00 s, voided); whole-process wall as start-up.
- **Blocked by:** drivers-cpp-timed. **Output:** `<batch>/perf-startup.csv` (columns `column,ms,ms_opt`).
```

§0's definition of the metric (L19–20), which the row must obey:

```
- **Three numbers per cell.** first = call 1 of a process (cold); steady = median of calls 2..1+k;
  start-up = whole-process wall minus the `time::timed` interval of `main`'s body in the same run.
  For `std::cpp`, start-up = translate run + clang compile + (executable wall - its `main` body); list the three parts.
```

§0's protocol for rounds and statistics (L16, L21–22): about 10 process rounds per cell, configurations
interleaved within each round, **round 1 dropped**; median over kept rounds, 95 % bootstrap CI over rounds,
record the resample count, min and the distribution.

Inventory status (`READINGS-LIST.md` L15, `readings-map.json`): **prelim** —
`perf-startup-three-numbers.csv`, note: "one program (b1), one size: a sample, not the full start-up row".

## 2. What already exists (both instruments are on the tip)

| instrument | lines | what it produces | why it matters here |
|---|---|---|---|
| `benchmarks/cc/paper-data/startup-reading.mjs` | 303 | `startup-readings.csv` columns `program,backend,opt,startup_ms,wall_ms,main_body_ms,args,phases,status,file,command`, one line per repetition | this **is** the `std::cpp`/Camel-side cell definition (D-1202-008); it refuses when the `--time-phases` timeline has no scheduling row, more than one, or a body interval longer than the wall |
| `benchmarks/cc/paper-data/cpp-three-part.mjs` | 417 | the cpp row's three addends beside the sum: `translate_ms` (depth-0 phases except `teardown` and the scheduling row), `compile_ms` (wall around the `g++` child, labelled as such), `outside_main_ms` (executable wall minus `CAMEL_MAIN_BODY_NS`) | the spec's "three parts separately and their sum" |

Both files carry the same warning and it is the reason the old numbers cannot be reused:
the revision before **2026-12-02** summed every `wall_ns` in the timeline object, walking nested entries,
so a parent and its children were each counted. `startup-reading.mjs`'s own header records that this
produced a start-up of **1381 ms on a process whose whole wall clock was 1289–1294 ms** — arithmetically
impossible. Those rows "must not be carried into the paper; a re-read is required".

Existing sample (the prelim file, b1 only, marker `prelim-not-quiet`):

```
b1/nvm/opt0  startup 58.797  (lo95 53.857, hi95 187.954, n=9)
b1/nvm/opt1  startup 137.464 (lo95 131.617, hi95 166.456, n=9)
```

That is one cell of one program — a good signal that the instrument runs, and nothing more.

## 3. What is missing (this is the blocker the spec names)

- **CPython, Node, clang start-up drivers: absent.** `benchmarks/rq1/crosslang/compare.mjs` (137 lines) runs
  the peers and **compares their outputs only** — `grep -c startup` = 0, `grep -c wall` = 0 in that file.
  So the three external columns have no instrument, which is exactly `drivers-cpp-timed` on the dev side
  ("peer drivers ran 0 of 80 steps; `std::cpp` output must time the work segment with `time::timed`").
- **Tensor peer (D1–D3): drivers time the work segment, not start-up.** `mlp-e-size.pytorch.py` and
  `image-pipeline.numpy.py` put `perf_counter` around the training loop (that is `RQ1-M9`'s metric), so
  the "tensor peer" cell of this row also has no start-up instrument.
- **Resulting state:** with today's tree, the row can be filled for the **`std::cpp` -opt/+opt cells only**.
  The three peer columns and the tensor-peer column would be `not_measured` with the reason above.

## 4. The collector skeleton (writes nothing into the tree)

`D:\Temp\rq1m6\collect-startup.mjs` — dry-run by default; `--run` needed for anything to execute.

```
node D:\Temp\rq1m6\collect-startup.mjs --camel <camel.exe> --repo <repo> --rounds 10 --reps 1 \
  [--backends nvm,fvm,jit,prl] [--out D:\Temp\rq1m6\out] [--run]
```

- It does not measure anything itself: it drives the two instruments and aggregates.
- Protocol: rounds 2..10 kept (round 1 recorded but dropped), `--reps` within a round; median/min/n per
  column; **a repetition whose `status` is not `ok`, or whose `startup_ms` is empty, makes the column
  `not_measured` with the reason** and the column never enters the median.
- It records `binary_sha256` (its own hash of `--camel`), the host, the window and the round/reps counts
  into `startup-summary.json`; peer columns are emitted as `not_measured` with their reasons, so a reader
  of the output sees the gap rather than an empty row.
- Acceptance criterion (as it is encoded, and as it should be quoted in a hand-back):
  **same binary (sha256), same host, idle window, 10 rounds / round 1 dropped, median/min/n plus the
  phase names and their ms.**
- Dry run verified: 8 Camel grid rows (4 back ends × opt0/1) + 2 cpp rows, 4 peer columns `not_measured`,
  exit 0, nothing executed, no output written.

## 5. Judgement

- **Can the whole row be produced tonight? No.** Three of the five columns (CPython, Node, clang) and the
  tensor-peer column have no instrument at all; the spec itself names `drivers-cpp-timed` as the blocker.
  Writing those drivers is *building an instrument*, not running a reading, and it is not this card.
- **Can the `std::cpp` -opt/+opt cells be produced in one window? Yes.** Cost estimate from the existing
  matrix medians (compile part only, 12 rows × 2 modes): ≈ 48 s per round of compilation ⇒ **≈ 8 minutes
  of pure compile time for 10 rounds**, plus `std::cpp` translate and executable wall per round
  (sub-second, from `cpp_compile` vs `cpp_exec` in `perf-matrix-median.csv`) ⇒ **a 15-minute window is
  enough**, same binary, idle.
- **Recommended next step (needs the Lead's word):** either (a) book a 15-minute window for the `cpp` cells
  and hand the row in with the four peer columns `not_measured` + reasons, or (b) order the peer start-up
  drivers first (a lane task), then one window fills all five columns.