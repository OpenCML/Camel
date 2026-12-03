# The owner's rules, and the machine that holds them

The owner of this repository answers for the host the lanes build on. A rule he lays down is not a
matter of taste that the next lane may improve on: it is a constraint somebody paid for with a day of
work, and it is in force until he changes it. Each rule below names the machine that holds it, so
"the rule still stands" is something a program answers rather than a sentence in a handover.

These files are protected: a change to this page or to `test/tools/owner-rules.test.mjs` carries an
`Owner-Rule-Change: <dispatch id>` line in its commit message, and the pre-push hook refuses a push to
integration whose commits change them without one. The owner's rules change when he says so, and the
line is where he says it.

## A reading belongs to the lane that made the change

1. **The merge seat does not read.** It merges the batch, builds it once, runs the guard ratchet and
   the static checks, regenerates what the batch's own step left stale, and pushes. No plan run, no
   red table, no reading of the merged tip: a red the merge would have found is found by the
   promotion that reads the line afterwards, and `scripts/bisect-merge.mjs` names the commit.
   Held by `test/tools/owner-rules.test.mjs` (a batch whose build command is a fake
   `camel-remote` records one call, a build, and no plan run) and by the tool itself: the reading
   path does not exist in `scripts/merge-batch.mjs`.

2. **The lane reads its own tip, and hands the record in.** A merge's `Lane-Reading` line names
   `<git common dir>/camel-read/<lane tip>`: the run that left it, the base it was taken against, and
   `new=`, how many of its reds the newest promotion does not list. Held by the pre-push hook, which
   refuses a merge whose line names no record, whose record does not say `new=0`, or whose base is not
   the newest promotion's tip or a descendant of it.

3. **A slow layer over the whole plan tree is the owner's call.** A run that reads the whole plan tree
   (no target, or the plans root) needs `--approved-by <dispatch id>` as soon as it includes the slow
   or milestone layer; a `--changed` selection, a named plan file and a named directory stay ordinary
   readings at any layer. `scripts/promote.mjs` keeps a promotion at the whole fast layer, and any
   other tier it is given needs the same approval. Held by `test/tools/run-tests-gate.test.mjs`.

## The line keeps moving, and a red does not wait

4. **A promotion is due every two hours.** develop follows integration after a whole-fast-layer
   reading compared name by name with the previous promotion; the reminder comes at 120 minutes
   behind, not 180. Held by the plugin's `promotion-due` rule and its limit
   (`internal/tools/camel-oversight/rules.js`).

5. **A red the promotion found is fixed or reverted within two hours.** Until one of the two happens,
   nothing else on the line is judged against a clean table. At the two-hour mark the plugin raises an
   emergency naming the reds, the promotion and the start of the clock, and says to bisect the merge
   that brought them and report its sha -- or revert it. A missing reading is not silence: the rule
   says it cannot read and asks for the reading. Held by the plugin's `unfixed-new-red` rule.

6. **A promotion reads Release only.** Its red table is what every lane compares against, and a profile
   build (RelWithDebInfo) reports some cases as green that Release does not. The promotion names
   `-Build release` itself, and a tree that already carries a build for another configuration is
   refused before any reading starts, with the configuration it found named in the refusal. Held by
   `scripts/lib/promotion-build.mjs` and the check in `test/tools/owner-rules.test.mjs` ("promotion
   reads Release").

## What a rule change owes

A change to any of the machines above is a change to the owner's rules: it carries the dispatch id of
the order that made it, in the commit message, and the reminder channel says so at once
(`Owner-Rule-Change:` in `scripts/hooks/pre-push`, `owner-rule-change` in the plugin). A lane that
cannot run these tests says so in its handover rather than editing them.