# The checkers' readings, and who was reading the exit code

A checker's result is a row of the run's `summary.json` (`checks[]`) and, when red, a row of
`reading_record.reds`. The console's `checks: N run, M failed` is counted from those rows. The run's
exit code is the build's or the plan's: a red checker does not set it.

That last sentence is the one with a blast radius. Before it, a red checker -- in practice almost
always the citation walk, which rides every run that takes a reading -- set the run's exit code to 1,
so "the command exited non-zero" was also "a checker is red". Any reader that used the code to decide
whether checkers were green now sees 0 and would lose the red unless it reads `checks[]`.

## Readers whose verdict includes the exit code

| Reader | Where | What it does | After this change |
|---|---|---|---|
| `scripts/bisect-merge.mjs` | `measure()`, green rule | `green = code === 0 && reading.verdict === 'good'`; its own comment already says green is "the plan ran and said no failure", and its retry comment treats "a checker that failed at a commit" as a property of that commit | A red citation walk no longer makes every bisected step not-green: green now follows the plan reading. This is the only piece of code whose red/green rule contained the exit code, so it is the one place where "look at `checks[]`" would have to be added if the old coupling was wanted. |
| `internal/collab/skills/camel-lane/SKILL.md` | the line that starts "`exit` non-zero ..." | tells a lane, on a non-zero code, to read `RUN_EXIT` and the `checks:` lines before calling anything red | The trigger never fires any more. It has to start from the `checks:` lines (a red row names itself) and from `[SUMMARY]`, not from the code. |
| `internal/collab/merge-seat.md` | the note about `-Check ast-hashes` and the note about re-testing the AST record after a merge | says the code may be 1 while the AST record is `0 stale`, because the citation walk shares the code | That fusion is gone: the code is the AST checker's only when it is the reason the run failed. The advice to read each checker's own exit stands; the place to read it is now `checks[]`. |
| `agents/test.md` | the AST-record paragraph | says the AST checker exits 1 when a row is stale | Still true of that checker. It is no longer the run's code, so a reader must say "the checker's own exit" rather than "exit 1". |

## Readers that decide from the reading already

| Reader | What it does | Verdict |
|---|---|---|
| `scripts/promote.mjs` | requires the layer command's code to be 0 or 1 ("a finished run"), then decides from `summary.json`'s rows; a checker never reaches its verdict | unchanged by this: a red citation walk used to make the layer exit 1 and now makes it exit 0, and both are "finished" |
| `scripts/merge-batch.mjs` | its own wrapper calls are build-only, `-Generate` and `-Clean`; its plan reading goes through `promote.mjs`; its code uses are a red build and the generated-file step, which excludes `-Check` | unaffected |
| `scripts/lib/host-generate.mjs` | the `-Generate` step's code | unaffected |
| `internal/tools/run-registry.ps1`, `internal/tools/camel-oversight/measure.js`, `internal/tools/red-table-context.mjs` | read the registry rows and the load lines, not checkers | unaffected; note that the recorded `exit` no longer carries "a checker was red", which is what `checks[]` is for |
| `internal/tools/perf-gate.mjs`, `internal/tools/camel-test.ps1`, `internal/tools/camel-remote-live.ps1`, `internal/tools/camel-remote-cleanup*.ps1`, `internal/tools/camel-remote-fetch.ps1`, `internal/tools/w6-freeze-night-dry-run.ps1`, `scripts/release-gate.mjs`, `scripts/hooks/pre-push` | mention the wrapper in prose, or run only build, clean, fetch or a dry-run command string; none reads a checker's code | unaffected |
| `test/cases/tools/camel_remote_entry/wrapper_default.mjs` | resolves the wrapper with `--print-wrapper` and never runs a plan | unaffected |

## The code answers it now, for the checks that decide

A check that decides sets the run's exit code to 8 when it comes back red, and the `checks:` line
names which one; a run that was already red for the build's or a plan's own reason keeps that code and
the line still names the check. A check that should not decide says so on its own row -- `reportOnly`
with a `reason`, refused when the reason is missing -- and its red changes no code. So the question
this page asked ("who reads the code?") now has both halves in the code: the code says a build, a
plan, or a deciding check went red, and `checks[]` says which check and what it printed. A reader that
wants to know whether a *checker* was red still reads the rows; a reader that stops at the code no
longer misses it.

What made that safe to say: every row's output travels back on one line of its own (the first line
that names a problem, then the last 40, base64), so the row's `excerpt` no longer depends on the
console capture that the previous arrangement left empty. The gpu observation is still outside the
code: its row decides the reading and never the run.

## The reading to keep

A command's code answers "did the reading come back". The `checks:` lines and `checks[]` answer "what
did each checker say". A reader that wants both reads both; a reader that reads only the code is
reading half of it, and that was true before this change too -- it was only harder to notice.