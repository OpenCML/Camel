# The counterpart patches

The cross-language reading times four AWFY benchmarks — queens, permute, sieve and mandelbrot — as the
collection publishes them, in CPython, Node and C++. Three of those programs hardcode the size they run
at (a board size, an array length, a grid size), and the published `run()` of queens also repeats its
timed body ten times. A reading that wants the peer to do the same work as the Camel row therefore has
to change a few constants in the peer, and this directory records those changes as unified diffs against
the collection's own file:

| side | revision |
|---|---|
| Are We Fast Yet (the four benchmarks below) | `23a67e76d396e0e28e877dbe3cff766f61b1b523` |
| The copies that were timed | the copies this reading ran, staged outside the tree |

Everything here is a diff **from the pinned original to the copy that was timed**, nothing else. A patch
that changed an algorithm would be an algorithm change written into a peer and would make the reading
measure something other than the published program; the classes allowed are size, counting and the
licence header, and the table below says for each patch which of them it carries.

| patch | file in the collection | hunks | lines | classes |
|---|---|---|---|---|
| `queens.python.patch` | `benchmarks/Python/queens.py` | 3 | +29 / −25 | licence header, size, counting |
| `queens.node.patch` | `benchmarks/JavaScript/queens.js` | 1 | +16 / −19 | size, counting |
| `queens.cpp.patch` | `benchmarks/C++/src/queens.h` | 2 | +22 / −26 | size, counting |
| `permute.python.patch` | `benchmarks/Python/permute.py` | 2 | +3 / −3 | size, counting |
| `permute.node.patch` | `benchmarks/JavaScript/permute.js` | 1 | +3 / −3 | size, counting |
| `permute.cpp.patch` | `benchmarks/C++/src/permute.h` | 1 | +3 / −3 | size, counting |
| `sieve.python.patch` | `benchmarks/Python/sieve.py` | 2 | +3 / −3 | size, counting |
| `sieve.node.patch` | `benchmarks/JavaScript/sieve.js` | 1 | +3 / −3 | size, counting |
| `sieve.cpp.patch` | `benchmarks/C++/src/sieve.h` | 1 | +3 / −3 | size, counting |
| `mandelbrot.python.patch` | `benchmarks/Python/mandelbrot.py` | 1 | +2 / −0 | counting |
| `mandelbrot.node.patch` | `benchmarks/JavaScript/mandelbrot.js` | 1 | +1 / −0 | counting |
| `mandelbrot.cpp.patch` | `benchmarks/C++/src/mandelbrot.h` | 1 | +5 / −1 | counting |

The sizes are the ones the reading ran the peer at, taken from `perf-peers.meta.json`'s `sizes`:
queens `n = 10`, permute `n = 7`, mandelbrot `size = 400`, sieve `size = 2500, rounds = 5`. `rounds = 5`
is applied outside the program — the patched sieve is one run of 2500 flags, and the caller repeats it —
so it appears in no patch. Note that `benchmarks/rq1/crosslang/manifest.toml` states the published
defaults instead (`n = 9`, `n = 9`, `size = 500`, `size = 5000, rounds = 1`); the two sets are not the
same numbers, and this directory records the ones that were actually run, not the manifest's.

## Queens, hunk by hunk

The queens patches are the only ones that touch more than a constant, so every hunk is classified
here. The four classes are licence header, size, counting, and other; **the table has no "other" rows**:
every hunk below is one of the first three.

`queens.python.patch`

| hunk | class | what it does |
|---|---|---|
| `@@ -1,6 +1,6 @@` | licence header | the copyright line: the pinned revision credits `2001-2021` to the collection's AUTHORS list, the copy that was timed credits `2015-2016 Stefan Marr <git@stefan-marr.de>`, because it is from an older AWFY revision. The pinned revision also rewrote the licence block itself (next row). |
| `@@ -12,17 +12,23 @@` | licence header **and** counting | The same licence block, rewritten by the pinned revision, plus three added comment lines in `run()` saying that the search counts every placement instead of stopping at the first one. The comment belongs with the counting change in the next hunk. |
| `@@ -30,42 +36,40 @@` | counting **and** size | `run()` ran `queens()` ten times and returned a boolean; it now runs one search and returns the number of solutions, checked against `724` (**counting**). The board size follows: arrays `8 / 16 / 16 / 8` → `10 / 20 / 20 / 10`, `range(8)` → `range(10)`, `c == 7` → `c == 9`, `c - r + 7` → `c - r + 9` (**size**). |

`queens.node.patch` — one hunk, carrying both classes for the reason above: the ten-fold `run()` loop
becomes one search checked against `724` (**counting**), and `8 / 16 / 16 / 8` → `10 / 20 / 20 / 10`,
`c === 7` → `c === 9`, `c - r + 7` → `c - r + 9` (**size**).

`queens.cpp.patch`

| hunk | class | what it does |
|---|---|---|
| `@@ -12,17 +12,17 @@` | size **and** counting | The allocation sizes `8 / 16 / 16 / 8` → `10 / 20 / 20 / 10` (**size**), and `queens()` / `place_queen()` return `int32_t` instead of `bool` so the count can come back (**counting**). |
| `@@ -32,45 +32,41 @@` | counting **and** size | `place_queen()` accumulates into `total` instead of returning at the first solution, `run()` loses its ten-fold loop and asserts `724` (**counting**); `r < 8` → `r < 10`, `c == 7` → `c == 9`, `c - r + 7` → `c - r + 9` (**size**). |

The counting change is the one place where a patch changes the work the peer does: the pinned queens
stops at the first solution and its `run()` returns a boolean, while the Camel row counts every
solution. The early return is therefore removed — that is the price of counting, and it is stated here
rather than left to be discovered. The search itself (the row/column/diagonal test, the recursive
placement, the order it tries rows in) is untouched.

## The other eleven hunks, in one line each

- `permute.*`: the permutation length `6` → `7` (**size**) and the expected call count `8660` → `69281`
  (**counting**).
- `sieve.*`: the flag count `5000` → `2500` (**size**) and the expected prime count `669` → `367`
  (**counting**).
- `mandelbrot.*`: a check value for the size that was run — `if inner_iterations == 400: return
  result == 137` (**counting**); the pinned 500 branch stays where it was, so the 500-size check still
  works.

## What is *not* in this directory, and must be disclosed anyway

Four of the seven CLBG peers the reading ran are **rewrites of the published programs, not the
published files**. They are not AWFY programs, so they get no patch here, but a material that lists
only "the peer files" without saying this would be describing the timing as if it had run upstream
code:

| file the reading ran | lines that differ from the pinned collection | what the rewrite is |
|---|---|---|
| `clbg/Python/binarytrees.py` | +3 / −5 | the published Python program uses `multiprocessing`; this copy is the same workload single-threaded, in one process |
| `clbg/C++/binarytrees.cpp` | +57 / −127 | the published C++ program allocates through the Apache Portable Runtime (`apr_pools.h`), which this host does not have; this copy is the same workload written with the standard library only |
| `clbg/Python/spectralnorm.py` | +5 / −7 | same workload, rewritten to run without the published program's harness |
| `clbg/C++/spectralnorm.c` | +42 / −126 | same workload, rewritten without the published program's dependency |

The other three CLBG peers (`clbg/Python/nbody.py`, `clbg/C++/nbody.c++`,
`clbg/JavaScript/spectralnorm.js`) are the published files: against the pinned collection they differ
by line endings only (the copies were staged on Windows), which is why no rewrite is claimed for them.

## Applying and checking a patch

The patches are `a/…` / `b/…` diffs rooted at the AWFY collection, so a checkout at the pinned
revision applies one with the usual prefix strip:

```sh
git -C <awfy checkout> apply --check -p1 benchmarks/rq1/crosslang/patches/queens.cpp.patch
# or, to the working tree:
git -C <awfy checkout> apply -p1 benchmarks/rq1/crosslang/patches/queens.cpp.patch
```

Every patch in this directory was checked this way against a fresh extraction of
`23a67e76d396e0e28e877dbe3cff766f61b1b523`, and after applying each one the file was compared with the
copy that was actually timed: the text is identical line for line. One caveat about line endings: the
staged copies were written on Windows and eleven of the twelve are CRLF, while the collection stores LF.
The patches are generated against the collection's LF text, so applying one produces LF; a `git apply`
in a repository that has `core.autocrlf` on will convert the whole file to CRLF at write time, which is
a checkout setting and not part of the patch.