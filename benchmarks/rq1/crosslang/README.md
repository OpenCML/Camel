# Cross-language references for the RQ1 comparison

This directory holds the programs RQ1 compares across languages: one algorithm per benchmark, four
implementations each — Camel, CPython, Node, and C++ — plus the manifest that says where each
implementation comes from and what its output is compared against.

Two collections supply the implementations. The Camel versions live here and are written for this
repository. The other three are the published ones of the collection, not rewrites of ours: a
benchmark whose published versions were retyped would measure the retyping.

## What is compared

Every benchmark prints one line: the check value the algorithm computes. The manifest names, per
benchmark, which part of the output is compared, because the four languages do not print alike — a
float may be printed with seven or nine decimals, a count may carry a label, and some harnesses
print timings beside the value.

Rules that keep the comparison a comparison:

- The compared token is the **numeric check value**, not the whole line. The manifest states the
  exact form each implementation prints it in, so a difference in labels is not read as a
  difference in results.
- Floats are compared **after being rounded to the number of digits the manifest pins**, never as
  raw text; the value is the same number whichever language printed it.
- A benchmark whose published versions do not print a check value, or print one that cannot be
  brought to a single number, is not in this set. That is why the set is small: it is the part of
  both collections where "the same program" is checkable by output alone.

## What the table holds, and what it does not

Six benchmarks are in the set, and not every benchmark is carried by every language. The gaps are
recorded here rather than filled in:

- **CLBG contributes no Node implementation.** The CLBG site publishes its programs one page per
  language implementation, and it has no javascript page for `nbody`, `fannkuchredux` or
  `spectralnorm`: `-javascript-*`, `-node-*` and `-javascriptcore-*` all answer 404 (read
  2026-11-30). No page name is invented for them; those three cells stay `#pending` in the manifest
  with that reason written beside them. So the `std::jit` (Node) column of this table is carried by
  the AWFY three alone. This is what the table lacks and why — not a defect.
- **The three CLBG benchmarks therefore span three implementations** (Camel, CPython, clang), and
  the AWFY three span four (Camel, CPython, Node, C++).
- **The CLBG page numbering is not contiguous, upstream.** `spectralnorm-python3-1/-2/-3` and
  `fannkuchredux-python3-1/-2/-3` answer 404; python3 has only `#4` for both benchmarks.
- **A page does not always state the check value.** `nbody-python3-2`, `nbody-clang-2`,
  `spectralnorm-python3-4` and `spectralnorm-clang-1` state it (`-0.169075164` and `1.274224153`);
  `fannkuchredux-python3-4` and `fannkuchredux-clang-1` carry the source and the build notes only.
  For those two the manifest says the check value is not printed by the page, and `731` —
  `Pfannkuchen(12) = 65` plus the checksum — is confirmed by running the published program, which is
  part of the same "the outputs agree" check this directory exists for.

## Layout

```
crosslang/
  README.md      this page
  manifest.toml  the set: benchmark, sources, licence, revision, how the check value is printed
  <lang>/        the Camel programs, one file per benchmark
```

## The set, the script that runs it, and the versions it ran with

`manifest.toml` lists six benchmarks: `awfy-queens`, `awfy-permute`, `awfy-sieve`, `awfy-mandelbrot`,
`clbg-nbody` and `clbg-spectralnorm`. Every `file` it names exists in this tree; the Camel programs
are the ones this repository already carried under `benchmarks/rq1/matrix` and `benchmarks/rq1/`.

```
node versions.mjs                    the toolchains a reading was taken with, and the compile flags
node compare.mjs --camel <path>      run each implementation and check its output
node compare.mjs --camel <path> --refs <checkout of the pinned revision>
                                     the same, with the collections' own implementations included
```

`compare.mjs` reads the manifest instead of carrying its own list: an entry whose `expected` is a
number is compared against that number (floats to nine decimals), and an entry whose `expected` is
`none` has no page-stated check value, so only the shape of its output and its exit status are
compared. Nothing in it invents an expected value.

## What is not in the set, and why

- **`storage`** was in an earlier draft of the manifest and is not in the set: the Camel program it
  named does not exist in this tree, and a row whose file is missing is a gap written as if it were
  filled.
- **`fannkuch-redux`** is not in the set either. Its published Python and C pages carry the source
  and the build notes but not the check value, so a row for it would have to read a number from a
  run of the published program rather than from the page.
- **`binary-trees`**: not carried. Its cost is allocation and collection, and the comparison here
  measures the program's own arithmetic, so a cross-language row for it would compare two different
  things.
- **`List`** (AWFY): not ported. The benchmark mutates a linked list in place, and `DESIGN 13.3`
  decides that in-place mutation of a dependent chain is not carried into this language; a rewrite
  that avoided the mutation would be a different benchmark, so there is no row for it.
- **The CLBG `node` column** is absent for the reason given above: the site publishes no javascript
  page for these programs.

## Timing

Nothing here is timed. These programs exist so the outputs can be checked against each other; the
wall-clock comparison in RQ1 is taken on the workstation, by the script that ships with the
measurement line, not by these files.