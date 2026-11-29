# The `ast_record` red on the hand-off case is a time difference, not a defect

`fork_cost.cml` was added by `80e386483c`, which did not re-record `ast_hashes.txt`; the record line
was added later by `cb2de8ed91` ("record: the ast hashes follow the tree"), and `80e386483c` is an
ancestor of it (`git merge-base --is-ancestor` answers true). Both `origin/develop` and
`origin/integration` today carry `89c15de9df414508 ok test/cases/para/handoff/fork_cost.cml`, and
their record is 4,781 lines, which is the "4781 read" in the reading.

So the repair is that lane's base moving to `cb2de8ed91`, not a re-record. This branch cannot
reproduce the red at all: it predates the case (`test -e` false, no `fork_cost` line in its record of
4,762 lines) and `frontend.ast_record` passes there — `[PASS] frontend.ast_record 729.63 ms`,
`[TREE] 0 before, 0 after`.