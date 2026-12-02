# 选择到底读了哪些计划：`--changed` 的覆盖底账

**首段一句结论**：`test/plans/**` 有 **526** 份计划文件，其中 fast 层 **456** 份；把 `6703be71ab` 往前 **40** 次一等父合并逐次按选择器自己的规则（`scripts/lib/merge-selection.mjs#selectedPlans`）重建，覆盖 **356** 份、**从未被选中 100 份（21.9%）**；这 40 次里 **6 次的选中集是空的**（只有文档/工作项改动，命中不了任何计划规则）；而 **86 份 `job.json` 没有一份带“选中计划清单”字段**，所以这个数只能重建、不能从记录读出。

**这是一个随尖移动的数。** 同一个程序、同一个 `--merges 40`，在不同的 `--base` 上给不同的答案：`9509017878` 与 `16327c4fa1` 上是 **324 / 132 / 6**，`6703be71ab` 上是 **356 / 100 / 6**（覆盖 / 从未选中 / 空选中）。所以**引用这些数时必须带上 `--base` 与 `--merges`**，否则读者会把它当成常量；本页正文的那一列固定在 `6703be71ab`。
**性质**：只读。没有改 `test/plan-selection.json`、没有改选单、没有跑闸。本页与 `internal/tools/selection-coverage.mjs` 一起提交：**页上的每个数都可以用那一个命令重跑**。

## 一、怎么数（程序与定义）

```
node internal/tools/selection-coverage.mjs --tree <检出> [--merges N] [--base <ref>] [--json]
node internal/tools/selection-coverage.mjs --self-test      # 合成输入 + 两条故意失败
```

- 计划文件：`test/plans` 下递归收 `*.plan.toml`（`planFiles`）；按目录分布是 `countsByDirectory`。
- fast 层份数：**不自己算层**，取 runner 自己的那句原文 —— `fastLayer()` 用 `--changed-files` 递一张空表，让 runner 打印 `The whole fast layer (N plan file(s) (smoke a, feat b, regress c))`，只解析这一句。
- 逐次选中：`lastMerges()` 取 `--base` 的前 N 个一等父合并，`filesOfMerge()` 取每次合并相对其第一父的差分，再交给 `selectedPlans(tree, <merge>^1, <差分文件>)` —— **选择器自己的模块**。
- 三类分开计：`plans`（选中了计划，目录按文件展开）、`empty`（没有规则命中，选中集为空）、`error`（选择器读不出差分）。**空选中不算“没选到”，也不算“报错”**。
- 覆盖与从未选中：`expand()` 把目录展开成文件，`coverage()` 取差集；`countsByLayer()` 按 `feat/<组>` 或 kind 目录聚合。

`--self-test` 用合成计划清单 + 三次假合并（一次覆盖、一次空、一次报错）验证并集、差集、三类分开计，并**含两条必须被拒的输入**：`--merges 0`，以及“覆盖数改一位”（自测里把覆盖数 +1 后必须断言失败）。原文：
```
$ node internal/tools/selection-coverage.mjs --self-test
selection-coverage self-test: 12 checks passed, 2 refusals          (rc=0)
```
**自测能拒**：`--merges 0`、覆盖数 +1 —— 两条都必须被拒绝，所以这个程序不是只证明它能通过。

## 二、表一：计划总数与分布

| 量 | 数 |
|---|---|
| 计划文件总数 | **526** |
| `test/plans/debug` | 2 |
| `test/plans/feat` | 454 |
| `test/plans/gpu` | 5 |
| `test/plans/perf` | 31 |
| `test/plans/probe` | 26 |
| `test/plans/regress` | 1 |
| `test/plans/smoke` | 1 |
| `test/plans/stress` | 6 |
| **fast 层**（runner 原文 `The whole fast layer (456 plan file(s) (smoke 1, feat 454, regress 1))`） | **456** |

⇒ fast 层 456 份 = smoke 1 + feat 454 + regress 1；其余 70 份属 perf/stress/probe/gpu/debug，**不在 fast 层**，也就不在下面这张覆盖表里。

## 三、表二：逐次合并选中了多少（含空与报错）

| # | 合并 | 类别 | 选中计划数 | 改动文件数 | 主题 |
|---|---|---|---|---|---|
| 1 | `6703be71ab` | **empty** | — | 5 | docs: five item histories |
| 2 | `21aeb1e54f` | plans | 5 | 3 | Merge tmp-emoji into integration |
| 3 | `16327c4fa1` | plans | 10 | 1 | Merge tmp-regioncount into integration |
| 4 | `9509017878` | plans | 3 | 5 | docs: the hump count, and two item branch lists |
| 5 | `faf54c983f` | plans | 11 | 6 | Merge tmp-docsnip into integration |
| 6 | `9a60c3c771` | plans | 1 | 9 | docs: the round from 08:30 to 09:00 -- the thread bound and six filed  |
| 7 | `b29341ecca` | **empty** | — | 8 | docs: the round at the 06:00 checkpoint -- eight item histories |
| 8 | `5999c95796` | plans | 1 | 2 | docs: the round from 08:20 to 08:30 -- the RQ1 window |
| 9 | `a23d8f3540` | plans | 1 | 2 | docs: the round from 08:10 to 08:20 -- the hole with two faces |
| 10 | `52ac8eb6ab` | plans | 3 | 1 | docs: the round from 08:00 to 08:10 -- the generated diagnostics page |
| 11 | `3dab9914a3` | plans | 1 | 2 | docs: the round from 07:50 to 08:00 -- where a back-end list reaches |
| 12 | `7500b1aeb7` | **empty** | — | 1 | generated files regenerated on the merged tree |
| 13 | `35091b9510` | plans | 7 | 3 | Merge tmp-cc2 into integration |
| 14 | `3f0e2bd2f4` | plans | 1 | 2 | docs: the round from 07:40 to 07:50 -- narrowing is not optional |
| 15 | `d4aee8c4ba` | plans | 1 | 1 | docs: the round from 07:30 to 07:40 -- the index after the checklist p |
| 16 | `5f5e3f9bdc` | plans | 1 | 2 | docs: the round from 07:20 to 07:30 -- the submission checklist |
| 17 | `05007f77c6` | **empty** | — | 1 | docs: the multi-back-end records lane gets its item |
| 18 | `61d762e908` | plans | 1 | 2 | Merge tmp-papernumscripts into integration |
| 19 | `5b1b22561a` | plans | 15 | 10 | Merge tmp-tangent-rebased into integration |
| 20 | `a7e128e2af` | plans | 1 | 5 | docs: the round from 07:10 to 07:20 -- ten definitions, not twenty-nin |
| 21 | `7437bc1610` | plans | 1 | 1 | docs: the round from 07:00 to 07:10 -- a count that can be run |
| 22 | `9e99c0c65c` | plans | 1 | 2 | docs: the round from 06:50 to 07:00 -- the bound on the parallel width |
| 23 | `5f0009e7bb` | plans | 1 | 2 | docs: the round from 06:40 to 06:50 -- a defect written down, not pinn |
| 24 | `9e37fc68df` | plans | 1 | 2 | docs: the round from 06:30 to 06:40 -- why the parallel scheduler is s |
| 25 | `7fb713ba45` | plans | 1 | 1 | docs: the round from 06:20 to 06:30 -- the correction of a word |
| 26 | `5d7cb984c0` | plans | 1 | 1 | docs: the index after two pages landed together |
| 27 | `2c51394370` | plans | 1 | 3 | docs: the round from 06:10 to 06:20 -- a window, a discipline and a ta |
| 28 | `3bb92b9895` | plans | 1 | 2 | docs: the round from 06:00 to 06:10 -- a table for the paper numbers |
| 29 | `3d38d5f9fe` | plans | 1 | 3 | Merge tmp-record105 into integration |
| 30 | `0306d9c16c` | plans | 1 | 2 | docs: the round from 05:50 to 06:00 -- a definition that half holds |
| 31 | `b45f58b8d0` | plans | 4 | 2 | Merge tmp-runnerskip into integration |
| 32 | `c7a5bfaeaf` | plans | 1 | 1 | Merge tmp-hashgate into integration |
| 33 | `1a38e0a79f` | plans | 1 | 3 | docs: the round from 05:40 to 05:50 -- how a stale branch is judged |
| 34 | `d1042b52de` | plans | 1 | 1 | docs: the round from 05:30 to 05:40 -- three rows re-run |
| 35 | `e777e1b977` | **empty** | — | 1 | docs: the round from 05:20 to 05:30 -- the runner counts what it did n |
| 36 | `eb317dcabb` | plans | 3 | 2 | Merge tmp-redtable into integration |
| 37 | `71e2818207` | **empty** | — | 2 | docs: the round from 05:10 to 05:20 -- the build gate fails closed |
| 38 | `d835de1cf9` | plans | 2 | 2 | Merge tmp-papernum into integration |
| 39 | `3726db98a3` | plans | 1 | 4 | docs: the round from 05:00 to 05:10 -- five boundaries of the link che |
| 40 | `4db3b12858` | plans | 5 | 3 | Merge tmp-buildfail into integration |

合计：`plans` **34** 次、`empty` **6** 次、`error` **0** 次。

## 四、表三：从未被选中的计划（按层）

**356 / 456 被覆盖过；从未被选中 100 份。**

| 层 | 从未被选中的计划数 |
|---|---|
| `feat/opt` | 54 |
| `feat/runtime` | 13 |
| `feat/transforms` | 6 |
| `feat/para` | 5 |
| `feat/format` | 3 |
| `feat/gate` | 3 |
| `feat/effects` | 2 |
| `feat/benchmarks` | 1 |
| `feat/bindings` | 1 |
| `feat/capture` | 1 |
| `feat/docs` | 1 |
| `feat/docs_headers.plan.toml` | 1 |
| `feat/examples.plan.toml` | 1 |
| `feat/exemplars.plan.toml` | 1 |
| `feat/reduce_layout_counts.plan.toml` | 1 |
| `feat/showcase_d4.plan.toml` | 1 |
| `feat/showcase_i2.plan.toml` | 1 |
| `feat/showcase_s1.plan.toml` | 1 |
| `feat/showcase_s2.plan.toml` | 1 |
| `feat/step_counts.plan.toml` | 1 |
| `feat/tutorial_examples.plan.toml` | 1 |

被点名的四层：`feat/opt` **54**、`feat/tools` **0**、`feat/runtime` **13**、`feat/transforms` **6**；`feat/modules` **0**。

### 附录：`feat/opt` 的 54 份（一行一份，可逐条复核）

| # | 计划文件 |
|---|---|
| 1 | `test/plans/feat/opt/algebra.plan.toml` |
| 2 | `test/plans/feat/opt/algebra_rules.plan.toml` |
| 3 | `test/plans/feat/opt/analysis.plan.toml` |
| 4 | `test/plans/feat/opt/budget_bound.plan.toml` |
| 5 | `test/plans/feat/opt/camel_inline.plan.toml` |
| 6 | `test/plans/feat/opt/camel_inline_order_edge.plan.toml` |
| 7 | `test/plans/feat/opt/camel_optimize.plan.toml` |
| 8 | `test/plans/feat/opt/camel_passes.plan.toml` |
| 9 | `test/plans/feat/opt/commit_checks.plan.toml` |
| 10 | `test/plans/feat/opt/commit_refusal.plan.toml` |
| 11 | `test/plans/feat/opt/control.plan.toml` |
| 12 | `test/plans/feat/opt/control_data.plan.toml` |
| 13 | `test/plans/feat/opt/cost.plan.toml` |
| 14 | `test/plans/feat/opt/cxx_isolation.plan.toml` |
| 15 | `test/plans/feat/opt/defun.plan.toml` |
| 16 | `test/plans/feat/opt/devirtualize_callee.plan.toml` |
| 17 | `test/plans/feat/opt/e9.plan.toml` |
| 18 | `test/plans/feat/opt/each_find_value_slot.plan.toml` |
| 19 | `test/plans/feat/opt/each_node.plan.toml` |
| 20 | `test/plans/feat/opt/edges.plan.toml` |
| 21 | `test/plans/feat/opt/effects_kept.plan.toml` |
| 22 | `test/plans/feat/opt/equal_branch.plan.toml` |
| 23 | `test/plans/feat/opt/fault_preservation.plan.toml` |
| 24 | `test/plans/feat/opt/figure1_pipeline.plan.toml` |
| 25 | `test/plans/feat/opt/fold_warning.plan.toml` |
| 26 | `test/plans/feat/opt/gate_value.plan.toml` |
| 27 | `test/plans/feat/opt/generic.plan.toml` |
| 28 | `test/plans/feat/opt/graph_faces.plan.toml` |
| 29 | `test/plans/feat/opt/graph_identity.plan.toml` |
| 30 | `test/plans/feat/opt/inline.plan.toml` |
| 31 | `test/plans/feat/opt/inline_cycle.plan.toml` |
| 32 | `test/plans/feat/opt/inline_use.plan.toml` |
| 33 | `test/plans/feat/opt/jit_compile.plan.toml` |
| 34 | `test/plans/feat/opt/loop_collect_copy.plan.toml` |
| 35 | `test/plans/feat/opt/never_exit.plan.toml` |
| 36 | `test/plans/feat/opt/operator_records.plan.toml` |
| 37 | `test/plans/feat/opt/opt_second_pass.plan.toml` |
| 38 | `test/plans/feat/opt/pass_function.plan.toml` |
| 39 | `test/plans/feat/opt/pass_op_lookup.plan.toml` |
| 40 | `test/plans/feat/opt/pass_params.plan.toml` |
| 41 | `test/plans/feat/opt/progen.plan.toml` |
| 42 | `test/plans/feat/opt/progen8_arm.plan.toml` |
| 43 | `test/plans/feat/opt/progen_simplify.plan.toml` |
| 44 | `test/plans/feat/opt/regions.plan.toml` |
| 45 | `test/plans/feat/opt/rewrite_application.plan.toml` |
| 46 | `test/plans/feat/opt/rounds_warning.plan.toml` |
| 47 | `test/plans/feat/opt/savepoint.plan.toml` |
| 48 | `test/plans/feat/opt/screens.plan.toml` |
| 49 | `test/plans/feat/opt/splice_place.plan.toml` |
| 50 | `test/plans/feat/opt/struct_keyed_access.plan.toml` |
| 51 | `test/plans/feat/opt/sync_chain.plan.toml` |
| 52 | `test/plans/feat/opt/unread_gate.plan.toml` |
| 53 | `test/plans/feat/opt/unused_value_chain.plan.toml` |
| 54 | `test/plans/feat/opt/writings.plan.toml` |

## 五、这为什么不是“记录缺失”造成的假象

记录确实缺：`D:\Temp\camel-gate-state\promotion` 下 86 份记录，`job.json` 的字段是 `id / startedAt / updatedAt / kind / tip / phase / worker / children / config / paths / phases / verdict / promotion / comparedWith / newReds / mergesInRange / files / published / endedAt`，**没有“选中计划清单”**；`changed-since-develop.txt` 记的是**文件**（117 行），`layer-summary.json` 只有 pass/fail/skip 总数。

但上表的覆盖不是从记录推的，也不是从“哪些文件改了”猜的：**计划由选择器自己的模块给出**（`scripts/lib/merge-selection.mjs#selectedPlans`，输入是每次合并的一等父差分，写在临时文件里交给它 —— 和 `camel-remote.ps1` 传 `--changed-files` 的方式一致）。所以“100 份没被选中”是**规则的结果**，不是记录的空洞。

另一种假象是“空选中被当成没选到”：本页把空选中单独计（6 次）。选择器对这几次合并的答复是同一句：

```
6703be71ab  docs: five item histories
b29341ecca  docs: the round at the 06:00 checkpoint -- eight item histories
7500b1aeb7  generated files regenerated on the merged tree
05007f77c6  docs: the multi-back-end records lane gets its item
e777e1b977  docs: the round from 05:20 to 05:30 -- the runner counts what it did n
71e2818207  docs: the round from 05:10 to 05:20 -- the build gate fails closed

[ERROR] --changed: no rule in test/plan-selection.json matches the changed file(s): …, so the selection is empty;
        an empty selection must not become a plan expansion
```

## 六、这页不主张什么

- **不主张“应该选更多计划”**，也**不主张改选择规则**：这页只报数。改不改、怎么改，是决策者的事。
- **不替代记录面**：把“这次读了哪些计划”写进 `job.json` 是另一件事，本页只是证明**没有它也能把数重算出来**。
- **不说明红在哪里**：覆盖少不等于有缺陷；未被选中的计划里有没有红，本页不回答 —— 那是另一次读数。

## 七、一处要一起读的窗口说明

同一个程序、同一个 `--merges 40`，在不同 `--base` 上给不同的数，因为窗口随尖移动：

| `--base` | 覆盖 | 从未选中 | 空选中 |
|---|---|---|---|
| `6703be71ab`（本页正文） | 356 | 100 | 6 |
| `9509017878` | 324 | 132 | 6 |
| `16327c4fa1` | 324 | 132 | 6 |

⇒ 本页正文取**成页时的尖**；复核请带上同一个 `--base` 与同一个 `--merges`。

