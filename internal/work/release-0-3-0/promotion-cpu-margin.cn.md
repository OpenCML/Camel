# What the GEMM pool fix bought, measured five ways

This page gathers the readings that closed the card on the pool that was built large and used
small. It is written to be read against the two promotion records it quotes, not against a
summary of them: every number below is either a field in a `summary.json` or a wall-clock
reading taken by the runner itself. Nothing here was measured on a workstation, so nothing
here is a statement about absolute performance — only about one tree against another tree.

The before reading is promotion 158, the after reading is promotion 160, and the four-run
probe is a strict A/B on the commit that carried the fix.

## 1. The acceptance measure, as the ruling defines it

The list is fixed from 158 alone — `status=pass`, `cpu_ms / child_ms >= 3`, `cpu_ms >= 300` —
and then 160 is read for the same list. That is 871 cases across 162 plans.

```
158: cpu_ms   n=871  median= 741.2   max=4800.0   cpu/child median=4.71  max=12.18
160: cpu_ms   n=871  median= 117.1   max=1382.0   cpu/child median=0.91  max= 4.49
```

The acceptance figure is the median of the same list: **4.71 → 0.91**, so the "back to <= 1"
criterion holds by median.

Two things about the list itself, because both are easy to misquote:

- **871, not 683.** The thresholds and both denominators were swept with `cpu_ms >= 300`
  held fixed: `cpu/child` `>=3` gives 871, `>=3.2` 796, `>=3.5` 699, `>=4` 583, `>=4.5` 478,
  `>=5` 380; `cpu/slot` `>=3` gives 820, `>=3.5` 658, `>=4` 539. Dropping the 300 ms floor
  gives 1061. **No setting reproduces 683**; the nearest is 699, 16 cases away. The earlier
  figure's provenance is therefore unknown, and the page says so rather than restating it.
- The distribution the list is cut from: 158 has median 0.902, p90 3.538, 1061 cases at
  `>=3`; 160 has median 0.807, p90 0.978 and **3** cases at `>=3`. The before tree is not a
  few slow cases, it is a whole layer paying CPU it did not spend on wall clock.

The five cases with the largest `cpu/child` in 158, all of which came back under 1:

```
plan                              test                                cpu158   child158 ratio158 | cpu160  child160 ratio160
compile.fold_arms                 fold_arms.std_opt_fvm               1665.001   136.7   12.18  | 111.901  115.9    0.965
consistency.entering              entering.assignment.opt.fvm         1616.896   136.7   11.83  | 122.065  126.4    0.966
benchmarks.smoke                  benchmarks.rq1.c1_monte_carlo       1307.139   113.2   11.55  |  82.585   95.7    0.863
compile.rulesets                  rulesets.jvp_lift.nvm               1647.360   143.2   11.50  | 117.469  133.3    0.881
consistency.partial_application   partial_application.values.opt.nvm  1584.958   139.2   11.39  | 129.226  131.2    0.985
```

**One case in the list did not come down**, and it is not the same story:

```
plan=compile.collections  test=macro_constant_trees.prl
  cpu158=561.814 child158=127.4 ratio158=4.41 | cpu160=537.392 child160=119.8 ratio160=4.486
```

It is a single case, not a list; it stays above 3 after the fix and barely moved. It has its
own card and does not belong under this one.

Also kept apart, because it is a different denominator: the cross-run `cpu(160)/cpu(158)`
over all common cases. It gives 0 hits at `>=3`, median 0.947, max 2.451
(`compile.collections/tree_paths.prl`), with the sensitivity table `>=3:0, >=2.5:0, >=2:1,
>=1.5:14, >=1.2:229, >=1:2797`. That version is corroboration only — it compares two
different trees between which other merges landed, so it cannot isolate the fix.

## 2. The same claim as a controlled A/B

158 and 160 are two hours apart on the same host, with other merges between them, so they
cannot say the fix caused anything. The four-run probe can: the same four `gemm_budget`
entries, run on `7f2ee5f853` (before the pool commit) and on `afee5bd09d` (the pool commit),
`-Entry` naming exactly the four, `-Jobs 1`, tier slow, both Release.

```
case                      child_ms(before→after)   slot_ms(before→after)    cpu_ms(before→after)
gemm_budget.cli_one          446.0 → 443.3 ( −0.6%)   459.5 → 459.0          436.278 → 431.662 ( −1.1%)
gemm_budget.cli_four         379.3 → 373.3 ( −1.6%)   384.7 → 380.7          915.868 → 466.184 (−49.1%)
gemm_budget.cli_eight        389.8 → 388.8 ( −0.3%)   394.5 → 393.7         1579.900 → 503.404 (−68.1%)
gemm_budget.cli_sixteen      369.9 → 395.5 ( +6.9%)   374.5 → 400.4         2970.975 → 722.962 (−75.7%)
```

As a ratio of CPU to wall clock, at 1, 4, 8 and 16 workers:

```
before: 0.978 · 2.415 · 4.053 · 8.032      ← grows with the worker count
after : 0.974 · 1.249 · 1.295 · 1.828      ← flat within 1–1.8
```

Wall clock barely moved (−1.6% … +6.9%) while CPU fell by up to 75.7%, and the one-worker
case moved by −1.1% on both sides. That is the shape of "the work did not get faster, the
wasted CPU went away", and the flat one-worker case is what rules out measurement drift.

Both runs carry the tool's own warning — 1-minute load 13.7 and 13.63 on a 32-core host,
`not comparable to quiet-host readings`. Both sides sit under the same load, the deltas point
the same way, and the one-worker control does not move, so the comparison stands as a
comparison; it is not a performance claim.

Run names and trees:

```
before: run 20261209_045303_5064_pcr6  tip 7f2ee5f853  tier=slow jobs=1  4/4 pass
after : run 20261209_045427_32704_v2dq  tip afee5bd09d  tier=slow jobs=1  4/4 pass
both  : hostname=tangshan88  cpu_readings={"available":true,"platform":"linux","tests":4,"with_reading":4,"without_reading":0}
```

## 3. The reading-volume defect, before and after

The same commit that fixed the pool also stopped a reading from copying its whole tree log.
The shape of the defect is the directory count, not the megabytes:

```
before (merge seat, whole layer):  4,100 MB / 214 subdirectories in one reading
after  (this lane, four entries):      1 MB /   2 subdirectories
       (merge seat, whole layer):     2 MB /   1 subdirectory
where.txt still names the source checkout on its first line
```

The four-entry runs cannot be compared to a whole-layer run by size. What closed the defect
is the shape: a reading now holds its own run directory and its own plan stage, and nothing
else's history.

## 4. Provenance of the two promotions

```
before: hostname=tangshan88 tip=d4f6b7e5d91efe0745d493d1b3cde749f37806fd promotion 158 (develop)
        measured_at=2026-12-08T15:38:21Z run=20261208_230159_53872_0nsq tier=fast jobs=8 rows=8158 load1=10.91
after : hostname=tangshan88 tip=11112ea604d344aff5f99ae31dc37c7dd37be55f promotion 160 (= develop)
        generated_at=2026-12-08T20:22:02Z run=20261209_034835_34024_1kge tier=fast jobs=8 rows=8158 load1=9.79
```

`afee5bd09d` (the pool commit) is an ancestor of `11112ea604`, but other merges sit between
158 and 160, so the pair is a comparison and not an isolated A/B; the four-run probe in
section 2 is the isolated one. Of the 8158 rows, 7915 have both `pass` and a `cpu_ms` on both
sides; 88 rows are null (75 skipped, 13 with no report) and 4 have `cpu_ms` on one side only.
Those are recorded as missing, never substituted.