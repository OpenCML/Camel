# A number in a criterion carries its predicate: measure the predicate first

Before a count goes into a criterion or a hand-back, answer three questions in the same
sentence as the number: **what does it count** (which objects, by which shape), **by whose
rule** (which tool, which normalisation, which comment says so), and **on which tree** (which
sha, which layer, which build). Write the predicate down, measure it, then write the number.
A number that cannot answer the three is a memory, not a reading.

## 1 Put the scope in the reading

Grep for a name twice, once inside the directory the report is about and once over the whole
tree, and write both counts. `git grep -w collectRuntimeGraphs -- 'src/'` answers zero; the
same grep with no path answers five (`test/passes/test/facts.cpp:648`, `:1091`,
`test/passes/test/graph_release.cpp:54`, `:59`, `test/passes/test/keepfn.cpp:55`). "0 call
sites" was true only with the scope it was measured in, and that difference is what made a
live test hook look like a dead wrapper. Read as `0 in src/, 5 in the tree`.

## 2 Name the receiver, not the name

Three things answer to `collect`: the library function at `src/stdlib/stream.cml:180`, the
collector at `src/kernel/include/camel/runtime/graph.h:1516`, and the context wrapper at
`src/kernel/core/context/context.cpp:1231`. A grep for the name does not say which one you
counted. Write `GCGraphManager::collect()` or `Context::collectRuntimeGraphs()`, count that
symbol, and say which file and line the counted ones sit in.

## 3 Reconcile the instruments before the difference

Read the scope field of the record behind a table before subtracting anything.
`readings.fail = 54` in `internal/reports/2026-12-11-promotion-192.record.json` and
`# 59 failed in this layer; 5 taken in as known; 54 left in this table` in its red table are
both true: one counts plain failures, the table leaves out what a mark took in. The daily
table reads `# 108 failed in this layer` against a run reporting `fail = 159`, because its
record says `layer_rows: "slow"` and the 51 fast rows belong to the promotion side. A
difference in counts is not yet a loss; find the field that explains it first.

## 4 Take both readings

"I saw the string" and "the tool judges it" are two readings, and one without the other is
half a check. `scripts/work.mjs:151` contains `docs/a.md` as prose, and
`check-doc-links.mjs --citations` answers `3 unverified citation(s)` with `rc=1`: the text is
there, the checker reads it as a citation. Quote what the tree holds and what the tool says
about it, both, and treat only the pair as the result.

## 5 Give every zero its reverse term

Write a zero criterion as two counts that can fail independently. "No unowned reds" is
`46/46 cases carded, 0 without a card` **and** `418 cards whose case did not go red this
run`: the first drops if coverage falls, the second if the table stops matching the tree.
"The wrapper is dead" is `0 in src/` **and** `5 in test/passes/test/`. A single count can be
satisfied by measuring nothing at all.

## 6 Write the screened-out result down

Six lines in `test/` still carry internal card numbers: `test/tools/promote.test.mjs:140`,
`:654`, `:1323`, `:1998`, `:2033` as fixture strings, and
`test/plans/feat/trans/cml.plan.toml:16` quoting a real one. They are data and a quote, not
references, so they stay — and the reason goes beside them, so the next reader does not
re-screen them. A false positive recorded costs one line; the same lead screened again costs
a day.