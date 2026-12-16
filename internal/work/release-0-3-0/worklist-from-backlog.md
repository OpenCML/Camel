# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入0.3.0 发布。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-178

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`release-0-3-0`
- 现状态：`待做`

**来源**

`seat-merge-2` 晋级实测（12-06 03:04）

**内容与判据**

**从非座位树起晋级会被拒**：`promote.mjs` 报 `the orchestrating tree … is not at the measured commit … test/tools/run-tests.mjs differs` —— 根因是 `camel-gate.local.json` 的 `mergeWorktree` 默认指 `D:\Projects\Camel`（负责人主检出），而座位树被租给别的车道后不能当测量树。当日处置：改从专用测量树 `D:\Temp\camel-gate-state\promotion\tree`（`checkout --detach <tip>`）起，并**显式**给 `--publish-worktree D:\Projects\Camel-wt\publish`。**归决策者（元层）**：要么让“测量树”与“publish 树”在配置里各有一项且都可缺省，要么在 `promote.mjs` 的报错里点名缺的那一项。判据：从任意干净测量树起晋级、不给 `--publish-worktree` 也能跑到出账（默认值指向 publish 树而非主检出），且主检出仍不可写。

**原备注**

seat-merge-2

## C-1204-104

- 原日期：2026-12-05
- 原状态：`todo`
- 原车道：`test`
- 现状态：`待做`

**来源**

**`capacity.fold_clone_limit` 在 `mm/capacity` 上崩溃（SIGSEGV，`killed by a signal: 1`），且底 `410935132b69` 上就崩**

**内容与判据**

`lane-witness` 的控制组读数（2026-12-04 23:51，`tangshan88`，`RelWithDebInfo`，`-Tier all -NoBuild`，10 个计划）：`[SUMMARY] total 389 / pass 229 / fail 13 / skip 147`，其中 `capacity.fold_clone_limit` **FAIL 153.56 ms**、判词 `killed by a signal: 1`（SIGSEGV），同一跑里 `runtime.graph_draft_ledger.never_rises`（FAIL 814 ms）、`pass_written.inventory.nvm`、`new_values.sort_rebinding.graph`、`graph_space.library_gradients_do_not_pile_up`、`progen_check`/`progen_fixed`、`camel_passes.dce.by_camel`、`rounds.promoted_by_werror`、`loop_wait_after_inline.non_contiguous_loop.refused`、`order_direct_user.graph` **10 条同样在底上红** ⇒ **这 11 条全是既有，与 `dm/review-transforms-loop-cuts` 无关**。本卡只记 `capacity.fold_clone_limit`：**崩溃**比“红”重，不许当既有红放过。**定版后**：先钉“底上就崩的区间”（`git bisect` 起点用 `410935132b69`），再判它是容量上界（`fold` 克隆次数上界）判据把程序压到崩溃，还是判据本身太松（`expected exit 1, got signal`）；判据 = 最小程序在尖上 `exit 1` 并给出点名诊断，**不许**改成“捕获 SIGSEGV 当通过”。其它 10 条各自归族记在 `internal/work/release-0-3-0/history.md` 与 `lane-witness` 交回里。

**原备注**

（无）

## C-1204-140

- 原日期：2026-12-05
- 原状态：`todo`
- 原车道：`release-0-3-0`
- 现状态：`待做`

**来源**

**`autodiff.reduce_statement_keeps_the_fold.{nvm,fvm}` 期望的拒绝文本还是旧标记 `:mark/reduce_arr`**

**内容与判据**

`prl-each` 之后 `reduce` 是库里的 `fold`（Camel 函数、可被 jvp 当 loop 抬起，`jvp.cpp:5350-5361`），旧标记算子已不存在（`src` 里只剩 `jvp.cpp:3865` 一句注释）⇒ 失败路径变成 `vjp.cml:184-186` 的 `split(jvp(...))` 在 `split_operator.cpp:152-158` 的兜底句 `transforms: split has no rule for this function`，机器可读原因 `READING_REFUSAL …"construct":"a linear half"`（`split_internal.h:1400-1407`）。**口径（协调者定，B）**：断言钉 **`transforms: split has no rule` + `"construct":"a linear half"` 两条**（stderr），保留 `not contains "seen"` 与 `exit 1`；**不**只钉兜底句（那等于把“切不动累加器那一半”的能力边界钉成正确行为），`desc` 加一句“钉的是切口的边界，不是 fold 没有导数”。只跑这两条，不跑 `-Changed` 全集。**12-05 23:1x 更新**：**无经手人**（原车道已交回别的活）；`mark/reduce_arr` 在 `src` 与 `test` 里仍有 9 个文件命中 ⇒ 断言未改；等静窗点名跑这两条再改，别混进 `-Changed`。

**原备注**

（无）

## C-1204-141

- 原日期：2026-12-05
- 原状态：`todo`
- 原车道：`release-0-3-0`
- 现状态：`待做`

**来源**

**`mm.graph_space.library_gradients_do_not_pile_up` 断言“版本留存数”（`2159 versions stayed alive of 300 rounds`）**

**内容与判据**

改前它是**编译红**；`C-1204-137` 把调用点改 `fold` 后编译过了，卡在图版本留存数。`fold` 与旧的左折叠是同一个 loop 体，**留存数与调用点写法无关** ⇒ 属图空间/内存在 `prl-each` 之后的行为。**要查**：300 轮里 2159 个版本活着的来源（draft ledger / version 回收），是泄漏还是断言口径（`C-1204-132` `ARRANGEABLE_UNREAD`、CPU 584→648 s 同族）。

**原备注**

（无）

## C-1204-147

- 原日期：2026-12-05
- 原状态：`todo`
- 原车道：`release-0-3-0`
- 现状态：`待做`

**来源**

**HotSpot 第二步不再是 0/0：`steps=2` 比 `steps=1` 多搬 9 次 transfers、260 B h2d**

**内容与判据**

落尖后 `D-1205-021` 的只记账读数（profile 构建 `RelWithDebInfo`、`6189227241`、`tangshan88`、load 5.34 起）三行原样：`steps=0` → `transfers=0 h2d=0 d2h=0 syncs=0`；`steps=1` → `transfers=12 h2d=348 d2h=84 syncs=11`；`steps=2` → `transfers=21 h2d=608 d2h=84 syncs=20`。`benchmarks/rq2/hotspot/check.py:102` 期望“多走一步不多搬”（`steps=2` 应与 `steps=1` 同为 `12/348/84`），实测 `AssertionError: 3x7 steps=2: transfers (21, 608, 84) != (12, 348, 84)`；后三条形状（`steps=3`、`1x4 steps=2`、`4x1 steps=1`）因此没量到。**判**：`dm/review-tiles-postfreeze @ 82c56d5caf` 撤掉程序自己手写的驻留后，**稳态每步仍搬一次**（不是 0/0）；**程序不回退、不改**（`D-1205-021`：归引擎），开卡归 Tiles/后端；判据 = `steps=2` 与 `steps=1` 的 `transfers/h2d/d2h` 相等且 `steps=0` 全 0，四条形状跑完不 assert。**注意**：`transfers` 有 9 次增量、`kernels` 从 7→14、`syncs` 11→20（每步本就有的），要分清“每步必须的搬”与“多出来的一次”。

**原备注**

（无）
