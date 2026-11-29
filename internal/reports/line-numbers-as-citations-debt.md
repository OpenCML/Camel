# Line numbers used as citations, and where that debt actually sits

Read-only scan of the tracked tree, on `lane/edit-view-readings` at `0726c35d28`. No reference was
changed while taking it; the two references this lane already fixed (`0726c35d28`) are excluded
below by being already fixed.

## What was counted, and how

Three shapes, found with `git grep` over tracked files (so build output, `.git` and `test/results`
are out of scope by construction):

| shape | example written in the text | hits (lines containing one) |
| --- | --- | --- |
| `path:line` | `src/kernel/runtime/draft_construct.cpp:536` | 7,363 lines / 16,479 matches / 774 files |
| bare line shorthand | `` `:823` `` | 1,331 |
| diff-style anchor | `#L23` | 8 |

The `path:line` count is matches, not lines: one comment line can cite two places.

## Distribution

By the directory the citing file lives in (top of the list):

| citing directory | `path:line` hits |
| --- | --- |
| `internal/reports` | 3,188 |
| `internal/reviews` | 1,847 |
| `internal/archive` | 536 |
| `internal/backlog.md` (one file) | 518 |
| `test/plans` | 410 |
| `internal/collab` | 377 |
| `internal/questions` | 152 |
| `internal/perf` | 71 |
| `internal/plans` | 59 |
| `docs/design` | 53 |
| `docs/tutorial` | 24 |
| `docs/debugging.cn.md`, `docs/debugging.en.md` | 21 each |
| `test/cases` | 14 |
| `showcase` | 13 |
| everything else | 13 |

By the type of the citing file: `.md` 6,214; `.txt` 567; `.toml` 326; `.tsv` 84; `.csv` 67; `.log`
63; `.mjs` 17; `.py` 8; `.cml` 5.

The shorthand `:NNN` is 1,321 of its 1,331 in `internal`, 5 in `docs`, 3 in `test`, 2 in binary
assets. `#L` is 8 hits, all in `internal`.

**Nothing under `src/` cites a line.** `git grep` over `src/` finds no `path:NNN` form at all and no
`:NNN` shorthand; the two that did exist in this lane's own commits were the ones `0726c35d28`
fixed.

## The split that matters: records versus enforced pages

`scripts/check-doc-links.mjs` already holds this rule and already holds this split. Its own header
says, of `--source-line-citations`: "outside internal no source is cited by line (a line moves with
every edit; name the symbol)", and its citation pass refuses both `path:line` ("names a line; cite
`X#Symbol` instead") and a bare shorthand ("is a line shorthand; cite a symbol instead"). It exempts
the places that are **history**: `internal`, `docs/reviews`, `changes.log` — the records of a day,
which must be read as of that day.

Splitting the scan the same way (these are the corrected numbers — see the correction at the end of
the page, and read that first if you are here for the debt figure):

| | matches | line in range | out of range | target missing | no directory in the citation |
| --- | --- | --- | --- | --- | --- |
| **enforced pages** (not a record) | 1,229 | 656 | 0 | 113 | 460 |
| **records** (`internal`, `docs/reviews`, `changes.log`) | 15,250 | 9,620 | 10 | 1,502 | 4,118 |

The "no directory" column is a citation written with a bare name (`graph.cml:466`), which can be
right or wrong but cannot be answered without the page's own context; those are not counted as debt.

**No citation outside the records points past the end of its file.** The 113 "target missing" ones
are mostly not citations: a `<work>`/`<checkout>` placeholder inside a diagnostic block, a sample
path written with a leading slash (`/test/cases/compile/diag_render/...` in a golden text file), or a
module-relative name (`stdlib/vjp.cml`, `modules/transforms/jvp_operator.cpp`). Two are as-of
citations whose path has moved (`lib/tensor/CMakeLists.txt` on a page written as of `6bf31d1f`), and
one was a path that had moved (`src/execute/limits.cpp`, now `src/kernel/execute/limits.cpp`).

What is left, and what was done with it:

- `cmake/Warnings.cmake` cited `src/execute/limits.cpp:74`, a file that no longer exists. The
  function is `src/kernel/execute/limits.cpp#stackHere`; the citation names that now.
- `docs/design/op-semantics/README.cn.md` cited `lib/tensor/CMakeLists.txt:37-52` twice on a page
  whose citations are as of `6bf31d1f`; both now say the old path was that and today's is
  `src/stdlib/tensor/CMakeLists.txt`.
- 10 sample `.cml` paths in `docs/design/io-concurrency-streams/plan.cn.md`, 3 in
  `docs/design/rewrite/plan-verification.cn.md`, 2 external ones in
  `docs/technical/56_cpu_baselines_and_cuda_visible_devices.md`, and the output blocks in
  `docs/technical/57_python_bindings.md` are **samples and program output, not citations**; they are
  left as written.
- `test/plans` citations are pins inside assertions, a different class with its own criterion; not
  touched.

## Tonight's three readings (quoted, not re-checked)

- `src/compile/src/gir/builder_literal.cpp` cited `` `:823` ``; line 823 is now the `return false;`
  at the tail of a lambda, and what the comment means is the `assignableFrom` test that consumes
  that answer. Fixed in `0726c35d28`.
- `src/kernel/include/camel/runtime/branch_draft.h` cited
  `src/kernel/runtime/draft_construct.cpp:536`; line 536 is now the `return true;` of
  `GraphDraft::unlinkInput`, and the symbol the comment relies on,
  `GraphDraft::setNodeDataType`, is at line 551. Fixed in `0726c35d28`.
- `trans.pass_dump` (`test` side): a dump compared `line 10` against `11:17` — a position that moved,
  read as a difference.

## Which kind should be what

1. **A code symbol exists at the place cited: cite the symbol.** `path#Symbol`, never `path:line` —
   a line moves with the next edit, a symbol name does not. This is what the checker already asks
   for, and what `0726c35d28` did to both of its citations.
2. **The cited thing is a span and not a symbol: keep the line, and say so.** A diagnostic's output
   block, a sample program that is not in the tree, a page citing its own lines, a `.cml` example in
   a plan — none of these has a symbol to name. They are the `.cml`/sample half of the 209 above, and
   the right answer is to leave them and, where it is ambiguous, say "sample"/"as of" beside them.
3. **The file is a record: leave it, and let the checker keep exempting it.** 15,250 of the 16,479
   citations live there. A record that is re-pointed at today's lines stops being a record of the day
   it names.

## What it would cost, three ways

**Small: fix only the enforced-area real drift.** What is real outside the records came to four
citations, two of them the same as-of path twice (`src/execute/limits.cpp`, `lib/tensor/CMakeLists.txt`
in `docs/design/op-semantics/README.cn.md`). Both batches are done: `cmake/`'s in one commit,
`docs/`'s in another. Touch: comment and page text only, no code. Cost of not doing it: a reader sent
to a file that is not there, and the class keeps growing because nothing stops a new one.

**Medium: make the checker refuse new ones.** Its modes for this exist (`--source-line-citations`,
`--citations`); what does not exist is a gate that fails a commit which adds a `path:line` to an
enforced page. Touch: `test/plans` membership or the CI check list; no code. Turning it on is cheap
now that the enforced area has nothing in it.

**Large: convert the records too.** 15,250 rewrites, and the result is worse than the debt: a record
whose citations point at today's lines says something false about the day it records. The only
honest form of that change is a re-scan note per page, which is a different project.

## 量具数错了：209 → 4

The first version reported 96 citations past the end of their file in the enforced area and 1,395 in
the records, and put the enforced-area debt at 209. Those figures were wrong, and the way they were
wrong is worth keeping: the instrument was miscounting, not the tree.

The counting read each file with `Get-Content | Measure-Object -Line`, which does not answer the
number of lines of a file: it counts lines **within** the strings it is given, and a file read as an
array of lines is mostly strings that hold none. Every file's line count came out too small, so
citations late in a file looked past its end. `[System.IO.File]::ReadAllLines(path).Count` answers
the question; on that count the enforced area has **no** out-of-range citation (`outOfRange=0`) and
the records have 10 rather than 1,395.

So: **the 96 out-of-range citations were an artefact of the instrument, not a defect.**
`docs/design/graph-store/plan-roundtrip.cn.md` is **945 lines, not 645**, and its self-citations at
743-881 are inside it. The enforced-area debt, recounted, is four occurrences over three distinct
paths — the ones the list of fixes above names.

This is the fifth reading of the night that a measurement, not the code, turned red: the
`nodeContentKey` renumbering, the `trans.pass_dump` line number, the `:823` shorthand in
`builder_literal.cpp`, the nine expired line pins, and this one. The four before it were false reds
about the tree; this one is a false red about the debt, from the same family: a number taken from a
tool that did not measure what it was asked.

What does not change: the totals (16,479 matches, 1,331 shorthands, 8 `#L`), the distribution, the
rule and the split the checker already makes (records exempt as history), and the conclusion that no
line citation under `src/` exists.

No change is proposed; the numbers above are the deliverable.

The full list is longer than this page — 16,479 matches is not something to paste. The scan is
reproducible in three commands:

```powershell
git grep -nE '[A-Za-z0-9_./\-]+\.(cpp|cc|cxx|h|hpp|c|md|cml|ts|mjs|js|toml|py|ps1|json|txt|tsv|yml|yaml):[0-9]+'
git grep -nE '`:[0-9]+'
git grep -nE '#L[0-9]+'
```