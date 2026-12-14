# The reduced programs of result `adb67e081` of the CC2027 evaluation

`CC2027/eval/results/adb67e081/e9_reduced/` in `Camel-Archive` holds six reduced programs of the
defects that survived on the v0.2.43 pin. Four of them still failed:

| program | pipeline | what it did |
|---|---|---|
| `rc00_seed27.cml` | `std::opt std::nvm` | SIGSEGV |
| `rc03_seed30.cml` | `std::opt` | branch-arm invariant: `DATA 30 runs between PICK 7 and its JOIN 6 and belongs to no arm` |
| `rc04_seed72.cml` | `std::cxx::inline` | edge invariants: `node 24 lies on a cycle of inputs: 24 <- 27 <- 38 <- 24` |
| `rc05_seed104.cml` | `std::cxx::fold` | branch-arm invariant: `GATE 28 reads OPER 21 (:mark/filter_arr), which lies in an arm of PICK 24` |

They are copies, unedited, kept under the name the archive gives them. The expected behaviour of
every one is the behaviour the program has without the optimization passes: exit 0 and no output
(`rc05` reads `PROGEN_I0` from the environment, so the harness sets it).

`rc05_seed104` passes now that a pruned branch hands its place to a node of the arm's own region
(`pruneBranch`, `GraphDraft::armRegionOf`); its runs are in `feat/compile/fold_arms`. `rc04_seed72`
passes too: the cycle of inputs its run reported was the place-fork guard of the inliner
(`resolvePlaceForks`, `src/kernel/runtime/draft_inline.cpp`) walking four of the five kinds of input edge,
so a chain end that reached the statement being moved through an order edge only looked free; the
move closed the cycle and the seal named it. It is in `feat/opt/e9`, as `reduced.rc04_seed72_reference`
and the two `reduced.rc04_seed72_within_call_*` entries. `rc03_seed30` was red as recorded, with the
same pipeline and the same message, and was listed there as **work owed** -- no `known_fail` mark,
so the plan's `fail` count was the debt. That debt is paid: the same program is pinned in `e9` now
as `reduced.rc03_seed30_reference` and `reduced.rc03_seed30_std_opt`, both expecting exit 0 and no
output, the folded run reproducing the run with no pass at all.

`rc00_seed27` was in **no plan**, and that was a gap rather than a decision: it crashed in the
scheduler (`std::opt std::nvm` SIGSEGV 10/10, while `std::opt` alone returned; `std::opt std::gir`
and `std::opt std::stats` were fine), which is the execution plan's business and not a rewrite's.
It is no longer a gap. The copy under `opt/e9` is the same file byte for byte, and that copy is
pinned in `feat/opt/e9` as `rc00_seed27.without_the_pass` and `rc00_seed27.opt`, both expecting exit
0, after the defunctionalize pass began asking a node's type before reading it as a function. The
copy in this directory is still named by no plan; the program is measured.

`rc03` and `rc05` are the same family -- a node placed by the folding where it does not run whenever
the statements around it run -- but they are not one defect, and not one rule: `rc05` handed the
branch's place into a nested region, and reads the value only that region computes (4.1 rule 3);
`rc03` leaves a node between the `PICK` and its `JOIN` that belongs to no arm at all (4.1 rule 2).