# The counterpart patches

The cross-language reading times, for each benchmark, the collection's own implementations beside the
Camel one. Two collections supply the peers, and in both of them the published program has to be
changed before it can be timed as the same work:

* **Are We Fast Yet** — queens, permute, sieve and mandelbrot, in CPython, Node and C++. Three of the
  four hardcode the size they run at (a board size, an array length, a grid size), and the published
  `run()` of queens repeats its timed body ten times. Changing a few constants is what makes the peer
  do the Camel row's work.
* **Energy-Languages** — the CLBG side: binary-trees and spectral-norm, in CPython and C++ (plus the
  three peers that needed no change, below). Here the published programs are threaded, and two of them
  need a library this host does not have, so the copies that were timed are rewrites of the published
  programs, not the programs themselves.

This directory records both kinds of change as unified diffs **from the pinned original to the copy
that was timed**, nothing else:

| collection | revision | patches |
|---|---|---|
| Are We Fast Yet | 23a67e76d396e0e28e877dbe3cff766f61b1b523 | 12 |
| Energy-Languages | 1356528173d6bb07fb2512037c0ed8e2279ce440 | 4 |

A patch that changed an algorithm would make the reading measure something other than the published
program. The classes allowed are size, counting, licence header and — for the four Energy-Languages
copies — "other", which in every case means the dependency and parallelism rewrite described in its own
section below, and never a change of the algorithm.

## The twelve AWFY patches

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

The queens patches are the only AWFY patches that touch more than a constant, so every hunk is
classified here. The four classes are licence header, size, counting, and other; **the table has no
"other" rows**: every hunk below is one of the first three.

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

The counting change is the one place where an AWFY patch changes the work the peer does: the pinned
queens stops at the first solution and its `run()` returns a boolean, while the Camel row counts every
solution. The early return is therefore removed — that is the price of counting, and it is stated here
rather than left to be discovered. The search itself (the row/column/diagonal test, the recursive
placement, the order it tries rows in) is untouched.

## The other nine AWFY patches, in one line each

- `permute.*`: the permutation length `6` → `7` (**size**) and the expected call count `8660` → `69281`
  (**counting**).
- `sieve.*`: the flag count `5000` → `2500` (**size**) and the expected prime count `669` → `367`
  (**counting**).
- `mandelbrot.*`: a check value for the size that was run — `if inner_iterations == 400: return
  result == 137` (**counting**); the pinned 500 branch stays where it was, so the 500-size check still
  works.

## The four Energy-Languages patches

These four copies are **rewrites of the published programs, not the published files running unchanged**.
That has to be said plainly: binary-trees and spectral-norm in this reading do not measure the collection's
own code, they measure the same workload written so that it can run on this host and be timed as one
process. The reason each rewrite exists is given per file below.

| patch | file in the collection | copy that was timed | hunks | lines | classes |
|---|---|---|---|---|---|
| `energy-binarytrees.cpp.patch` | `C++/binary-trees/binarytrees.gpp-9.c++` | `clbg/C++/binarytrees.cpp` | 1 | +57 / −127 | other: dependency and parallelism rewrite |
| `energy-binarytrees.python.patch` | `Python/binary-trees/binarytrees.py` | `clbg/Python/binarytrees.py` | 2 | +4 / −6 | other: parallelism; other: trailing newline |
| `energy-spectralnorm.c.patch` | `C++/spectral-norm/spectralnorm.gpp-6.c++` | `clbg/C++/spectralnorm.c` | 1 | +42 / −126 | other: dependency and parallelism rewrite |
| `energy-spectralnorm.python.patch` | `Python/spectral-norm/spectralnorm.python3-5.py` | `clbg/Python/spectralnorm.py` | 4 | +5 / −7 | other: parallelism |

**Why the published programs cannot be timed as they are.** The C++ binary-trees allocates its trees
from an Apache Portable Runtime pool (`<apr_pools.h>`), and this host has no APR headers or library at
all, so the pinned file does not even compile here; the copy uses `new` / `delete` instead. The C++
spectral-norm is written for OpenMP with SSE intrinsics and pins itself to the CPUs it finds through
`sched_getaffinity` — Linux-only calls — and the Python spectral-norm and binary-trees hand their inner
loop to a `multiprocessing` worker pool. A worker pool or an OpenMP region times many cores against the
Camel row's one process, so even where such a program would run, the number would not be the peer's
work beside ours; the timed copies therefore run the same loops single-threaded, in one process.

**Why none of this is an algorithm change.** Each hunk is listed with its class below. In every one the
workload is kept: the tree shapes and depths, the number of iterations per depth, the spectral-norm
`eval_A` matrix and its ten power iterations, the printed check values and their order are all the
pinned program's. What moves is where memory comes from and who runs the loop.

`energy-binarytrees.cpp.patch` — one hunk, the whole file, class **other**:

- **APR pool → `new` / `delete`**: `apr_initialize`, `apr_pool_create_unmanaged`, `apr_palloc`,
  `apr_pool_clear` and `apr_pool_destroy` go; a `Tree` struct with two pointers replaces the pooled
  `Node`, and `release()` frees the tree. Allocation strategy, not the tree.
- **OpenMP → one loop**: the pinned `#pragma omp parallel for` over depths becomes a sequential
  `for (int depth = min_depth; depth <= max_depth; depth += 2)`. The per-depth iteration count
  `1 << (max_depth - depth + min_depth)` is the same expression.
- **per-thread output buffer removed**: the pinned file formats each depth's line into a
  `LINE_SIZE`-strided buffer from the parallel threads and prints it afterwards; the copy prints each
  line as it finishes it. That buffer exists only because of the threads.
- **default depth 10 → 20** when no argument is given. The reading passes `max_depth=11`
  (`perf-peers.meta.json`), so this default is never used; it is part of the rewrite, not a size the
  reading relied on.
- the printed lines and their check values (node counts, `stretch tree`, `long lived tree`) are the
  pinned program's.

`energy-binarytrees.python.patch` — two hunks:

| hunk | class | what it does |
|---|---|---|
| `@@ -50,9 +50,7 @@` | **other: parallelism** | `if mp.cpu_count() > 1: pool = mp.Pool(); chunkmap = pool.map else: chunkmap = map` becomes `chunkmap = map`, with three added comment lines saying the timed body should be one process's work. The tree functions, the depths loop and the check values are untouched. The `import multiprocessing as mp` line is deliberately left where it is and is now unused — the patch does not pretend to have removed the dependency, only its use. |
| `@@ -74,3 +72,3 @@` | **other: trailing newline** | the last line, `main(int(sys.argv[1]))`, gains the final newline the pinned file lacks. No content change. |

`energy-spectralnorm.c.patch` — one hunk, the whole file, class **other**: the pinned file is a C++
translation with OpenMP (`#pragma omp parallel`, `omp_get_thread_num`, `#pragma omp barrier/#pragma omp
critical`) and SSE intrinsics (`__m128d`, `_mm_set_pd`, `_mm_storeu_pd`) and calls `sched_getaffinity`
to size its thread count; the timed copy is plain C with the same `eval_A` matrix, the same ten
iterations of `A^T A`, the same `sqrt(vBv / vv)` and the same nine-decimal printed value. The reason is
the paragraph above: no OpenMP/SSE/sched path on this host, and threads would be timed, not one core.

`energy-spectralnorm.python.patch` — four hunks, class **other** throughout:

| hunk | class | what it does |
|---|---|---|
| `@@ -9,5 +9,5 @@` | **other: parallelism** | `from multiprocessing import Pool` becomes a comment saying the timed body runs single-threaded. |
| `@@ -19,9 +19,9 @@` | **other: parallelism** | the two `pool.map(part_…, args)` calls become `list(map(part_…, args))`; the `list(...)` keeps the eager evaluation the pool had, so the callers still get a list. |
| `@@ -42,6 +42,5 @@` | **other: parameter plumbing** | `def main(): n = int(argv[1])` becomes `def main(n)`: the size arrives as an argument instead of being read inside. No loop, formula or check value is touched. |
| `@@ -59,4 +58,3 @@` | **other: parallelism and trailing newline** | `pool = Pool(processes=4)` and the bare `main()` call go; the entry point becomes `main(int(argv[1]))`. The pinned file's last line had no newline, the timed copy's does. |

The `eval_A` definition, the ten power iterations and the nine-decimal printed value are unchanged.

The three CLBG peers that needed no change — `clbg/Python/nbody.py`, `clbg/C++/nbody.c++`,
`clbg/JavaScript/spectralnorm.js` — are the published files: against the pinned collection they differ
by line endings only (the copies were staged on Windows), which is why no patch is written for them.

## Applying and checking a patch

The patches are `a/…` / `b/…` diffs rooted at their own collection, so a checkout at the pinned revision
applies one with the usual prefix strip:

```sh
# the twelve AWFY patches, in a checkout of 23a67e76...
git -C <awfy checkout> apply --check -p1 benchmarks/rq1/crosslang/patches/queens.cpp.patch

# the four Energy-Languages patches, in a checkout of 13565281...
git -C <energy-languages checkout> apply --check -p1 benchmarks/rq1/crosslang/patches/energy-binarytrees.python.patch
```

Every patch in this directory was checked this way against a fresh extraction of its collection's
pinned revision (`git apply --check -p1` with `core.autocrlf` off), and after applying each one the file
was compared with the copy that was actually timed: the text is identical line for line. One caveat
about line endings: the staged copies were written on Windows and thirteen of these sixteen are CRLF,
while both collections store LF. The patches are generated against the collection's LF text, so
applying one produces LF; a `git apply` in a repository that has `core.autocrlf` on will convert the
whole file to CRLF at write time, which is a checkout setting and not part of the patch.