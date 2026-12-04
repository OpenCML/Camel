# RQ1-R6: the front end's share of a compile-only run

**Label: `prelim-not-quiet`.** This is a summary of readings already taken in the RQ1-M6 window; no
measurement was redone for it.

## Definition

```
share = (parse + compile + encode) / whole process
```

The three terms are the depth-0 phase rows of those names in one `--time-phases` document — the
nested `order`, `declare` and `gir` rows sit *inside* `compile`, so adding them would count the same
work twice. The denominator is the document's own `total_ns`, which is the whole process of that run,
not the sum of the parts.

Each document is one compile-only run: `camel <program> [std::opt] std::cpp std::nop <args>
--time-phases=<file>`.

## Numbers (smallest and largest, ns)

| cell | parse | compile | encode | front end | whole process | share |
|---|---|---|---|---|---|---|
| **a4 +opt** (smallest) | 0.387 ms | 11.445 ms | 0.706 ms | 12.538 ms | 257.429 ms | **4.87 %** |
| **a2 plain** (largest) | 0.381 ms | 99.735 ms | 0.834 ms | 100.950 ms | 106.895 ms | **94.44 %** |

Ranges: without `std::opt` the share is 67.7 % (a4) to 94.4 % (a2); with `std::opt` it is 4.9 % (a4)
to 27.2 % (a2). The front end's own nanoseconds barely move between the two columns (a4: 12.5 ms in
both); what moves is the denominator, because a `std::opt` run adds the whole-program pipeline to it
(a4: 19.6 ms plain against 257.4 ms with `std::opt`).

## Why both columns are reported

A compile-only run's whole process *is* mostly front end, which is why the without-opt column is
67–94 %. Quoting only that column would say "the compiler is the program"; quoting only the with-opt
column would hide that `std::opt` is most of that column's process. The pair says what R6 needs: the
front end is a bounded cost (10–13 ms on most programs, 100 ms on a2) and the rest of a run's startup
is whatever else the run was asked to do.

## Files

- `phases/<id>.<mode>.translate.json` — the 32 phase documents this was computed from (16 programs ×
  2 modes), copied from the M6 window's work directory.
- `r6-frontend-share.py` — computes the table from them; `--help` lists the options.
- `r6-frontend-share.csv` — one row per document with the three terms in ns, the total and the share.
- `r6-frontend-share.meta.json` — binary sha, revision, machine, window, and the manifest hash of the
  inputs.

## Reproduce

```bash
python internal/reports/cc-prelim/readings-1204/r6-frontend-share/r6-frontend-share.py \
  --phases internal/reports/cc-prelim/readings-1204/r6-frontend-share/phases \
  --out internal/reports/cc-prelim/readings-1204/r6-frontend-share/r6-frontend-share.csv --min-max
```

No timing is redone: the inputs are the window's own documents, and the script only sums and divides.