# The `load` column of the resized-matrix readings: what it records, and what it cannot be used for

The `load` column of `matrix-resized-prelim-b1.csv` and `matrix-resized-prelim-b2.csv` records **the
build host's one-minute load average** (`88zjwei`, `/proc/loadavg`), not the machine the readings were
taken on. The matrix runs on the workstation's own 28 cores; the host only ever builds.

So the earlier `load` values (35–56 across the plain batch) say that **the host** was busy, which is
why the readings carry the `prelim-not-quiet` tag. They do **not** say how busy the machine that
produced the numbers was, and **must not be used as a measure of that machine's idleness**.

From 19:35 (2026-12-03) each reading records three numbers instead:

```
load = cpu=<the workstation's CPU utilisation, %>;queue=<its processor queue length>;host=<the build host's load1>
```

Whether a reading was taken in a quiet window is judged on `cpu` and `queue` only. `host` is kept so a
reading can still be placed beside the ones taken before the change, and so the batch's history stays
readable; it is not a criterion.

No number already published is changed by this note. The readings stand as taken; only the meaning of
one column is narrowed.

The numbers that made this concrete: in the quiet window (cpu 18–27%, queue 1–4) `a1`'s `prl` reading
came out 1426 / 500 / 1034 ms — a 2.9x spread — where the earlier window had given 1335 / 413 / 9637 ms,
a 23x spread. Same binary, same `n`, same rotation of configurations. `opt prl` was 25.9–26.5 s in both
windows, within 1.2% across three rounds. So the spike is intermittent and window-dependent, while the
`opt` path's effect on `prl` is not.