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

## Layout

```
crosslang/
  README.md      this page
  manifest.toml  the set: benchmark, sources, licence, revision, how the check value is printed
  <lang>/        the Camel programs, one file per benchmark
```

## Timing

Nothing here is timed. These programs exist so the outputs can be checked against each other; the
wall-clock comparison in RQ1 is taken on the workstation, by the script that ships with the
measurement line, not by these files.