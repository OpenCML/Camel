# `macro-gradient-graph.mjs` -- what the table measures

A reading of the two shapes the macro chain question asks about: `std::macro`, the step the pass
builds ahead of the run, and `std::macro std::opt`, the same graph after the standard pipeline. The
per-graph sizes come from each shape's `jgir` document; the rewrites come from the `<Opt>` lines of
one verbose run.

Two lines worth having in front of the numbers:

- **The `cse`, `fold`, `dce` and `order` columns are the whole-program `std::opt` rewrite counts** --
  one pass's `N rewrite(s)` lines summed over the rounds of one `-vv` run -- **not per-graph counts
  of the step's graphs.** The only per-graph number in the table is `nodes`; the four counters say
  what the whole pipeline did to the graph it was handed, and dividing them by a graph count would
  be inventing a quantity nothing measured.
- **Two columns are absences and say so.** `inline` reads `not-measurable` because the pipeline's
  log names no inline pass, so no line counts inlining; the common subexpressions shared by the
  forward and the backward half are `not-counted` in the meta document because no line separates
  them from the rest, and the `cse` column is not offered as a stand-in for them.

Usage (counts on any idle machine; no timing is taken here):

```
node benchmarks/cc/paper-data/macro-gradient-graph.mjs \
  [--camel out/latest/bin/camel.exe] \
  [--out macro-gradient-graph.csv] [--meta macro-gradient-graph.meta.json] \
  [--log some-existing-optvv.err]
```

Columns: `program,pipeline,graph(forward|backward),nodes,cse,fold,dce,inline,order,opt_rounds`.
The meta document carries the tree sha, the binary sha256, the build configuration, the commands as
they were run, the meaning of every column, and the per-graph detail behind each group's sum.