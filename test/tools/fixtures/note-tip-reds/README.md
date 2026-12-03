# Fixtures: a registered tip red is excused only while its evidence and item still stand

Both fixtures drive `scripts/promote.mjs` against a throwaway copy of a promotion state directory,
the way `test/tools/promote.test.mjs` does; nothing here runs a layer or publishes anywhere.

## `refuse-no-evidence.tsv` — a row that is not a record of a reading

Two rows without their evidence: one has four columns, one has the six with an empty load.
`note-tip-reds` refuses the whole batch and writes nothing.

Expected verdict (verbatim):

```
note-tip-reds: refused: line 3: needs 6 columns (plan, test, run, load, baseline_same_red, item), got 4
note-tip-reds: refused: line 4: load empty
promote: note-tip-reds: every row needs plan, test, run, load, baseline_same_red and item; nothing was written
```

## `accept-with-evidence.tsv` — eight reds, each with its evidence

Eight rows: plan, test, the run it was read in, the load, the baseline's verdict on the same case,
and the item that owns the fix. Five were red on the baseline the same way; three have
`baseline_same_red=no`, which says there is no baseline print to compare (its run needed a
`node_modules`/p129 tree that was lost and whose rebuild stopped in the conan step with
`BUILD_EXIT=124`), so their attribution is by case and by the dispatcher's call: `prl-parallel` owns
them under `D-1202-700` / `702(1)`. Registered, they make `publish` say `no new red` for a reading
whose only reds are these eight.

Expected verdict (verbatim, abbreviated to one accepted line):

```
[note-tip-reds] consistency.attempt/attempt.depth.limit.prl  run=20261203-095208-d686a919 load=... baseline_same_red=yes item=prl-parallel
...
note-tip-reds: registered 8 known tip red(s) in <record> (<reason>)
accepted red: consistency.attempt/attempt.depth.limit.prl — <reason>
...
published d686a91939dd to develop from job 20261203-095208-d686a919 (promotion 130)
```

## A `--tip` that is not the record's tip

A registration counts only against the tip it was measured on: pointing `--tip` at another commit
refuses the batch and prints both shas.

Expected verdict (verbatim):

```
promote: note-tip-reds: no promotion record names the tip 688db3e33c7f; the newest one names d686a91939dd -- nothing was written, because a registration counts only against the tip it was measured on
```

## The state directory the fixtures need

1. copy a finished job's directory (`job.json`, `reports/*.record.json`, and the two tables the publish
   step copies) into `<fixture>/state/promotion/<job-id>/`;
2. point `config.repo` at a throwaway clone of the repository at the tip the record names, and
   `config.publishCommand` at a command that does nothing;
3. leave `newReds` as the reading wrote them (the eight cases above) — the accept fixture must make
   them all known, or `publish` rightly refuses.

## Commands

```powershell
cd <tip-reds tree>
node scripts/promote.mjs note-tip-reds --tip <record tip> --reds test/tools/fixtures/note-tip-reds/refuse-no-evidence.tsv --reason "fixture: missing evidence" --state-dir <fixture>/state --repo <fixture>/repo
node scripts/promote.mjs note-tip-reds --tip <record tip> --reds test/tools/fixtures/note-tip-reds/accept-with-evidence.tsv --reason "fixture: eight known prl reds" --state-dir <fixture>/state --repo <fixture>/repo
node scripts/promote.mjs publish --job <job-id> --state-dir <fixture>/state
```