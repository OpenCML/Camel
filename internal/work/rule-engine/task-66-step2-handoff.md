# rule-engine 甲 第 2 步语句块模式 交回（lane-fmt）

## 读数（最终枝尖）
- 树：`D:\Projects\Camel-wt\rule-engine-a`；枝：`lane/rule-engine-a-engine`；底：`8279a9c084`；尖：`2cf5166ca5649db903d0ce768cdd9cfd4cadfd4b`。
- 收工 `git status --porcelain`：空（0）；未推、未合。
- 最终枝尖读取（`reading_record.commit = 2cf5166ca5649db903d0ce768cdd9cfd4cadfd4b`, `dirty = 0`, `tree = 403fb683cda27dc75f485fe9e3e0e954535f7772`）。
- 新计划 `test/plans/feat/modules/rules_statement_blocks.plan.toml`：`[SUMMARY] total: 9, pass: 9, fail: 0`，exit 0，run `20261216_205258_17092_ktmg`，host `tangshan88`。
- 既有 14 个点名计划文件（`-Plan` 全部列入，默认 fast 层）：`[SUMMARY] total: 409, pass: 186, fail: 3, skip: 220, back end not selected: 220 (jit,nvm,prl), ran as written, outside the back ends asked for: 11 (nvm)`，exit 1，run `20261216_205645_53888_172a`，host `tangshan88`。其中 `opt.extract_after_saturate` 与 `opt.writings` 是 `tier = "slow"`，fast 层无 entry；按施工清单“不做耗时”未跑 slow 层。
- `check-doc-links` exit 0：`no unverified citation: 1071 of 1071 symbol citation(s) verified, 3558 path citation(s) across 9140 file(s)`。

### 既有计划分项（run 20261216_205645_53888_172a）
| plan | pass | fail | skip |
|---|---|---|---|
| modules.rules | 111 | 2 | 0 |
| modules.rules_conditions | 10 | 0 | 0 |
| modules.rules_differential | 1 | 0 | 0 |
| modules.rules_proofs | 1 | 0 | 0 |
| opt.effects_kept | 35 | 0 | 0 |
| opt.gate_value | 4 | 0 | 0 |
| opt.regions | 5 | 1 | 0 |
| opt.rewrite_application | 1 | 0 | 0 |
| opt.splice_place | 5 | 0 | 0 |
| opt.sync_chain | 2 | 0 | 0 |
| opt.unread_gate | 2 | 0 | 0 |
| parse.rules | 9 | 0 | 0 |

### 3 条红逐名比 258 红表
`internal/reports/2026-12-16-promotion-258-reds.tsv`（tip `3e98e15e64b0d549ba40785e27e3b6d97bfc7f55`）：
- L145 `modules.rules	rules.accuracy_check_compares_error	assertion	verification exited 1`
- L146 `modules.rules	rules.accuracy_library_passes_the_check	assertion	output contains 'refuted'`
- L173 `opt.regions	regions.owner_refused	assertion	output does not contain 'REGIONS owner_refused=1 port=8 owner=9 region=2 rule=1 named_port=1 named_reader=1 violations=1'`

三条逐名都在表内；新增红 0。

`reds.txt` 原文（run 20261216_205645_53888_172a）：
```
opt.regions :: regions.owner_refused [fail] -- output does not contain 'REGIONS owner_refused=1 port=8 owner=9 region=2 rule=1 named_port=1 named_reader=1 violations=1'
modules.rules :: rules.accuracy_check_compares_error [fail] -- verification exited 1
modules.rules :: rules.accuracy_library_passes_the_check [fail] -- output contains 'refuted'
```

## 改了什么
- `parse: let a rule side be a statement block`（a）：3 个 parse 源文件（`builder_rule.cpp`、`rule_head.cpp`、`parser_rule.cpp`）+ `node_kinds.def` + 中英文语法文档；`rules.cpp` 同步输入旧拒绝：`SideReader::term` 去掉 `Sync` 前驱拒绝，旧文本 `"has an operator with a context argument or an order dependency"` 换为 `"has an operator with a context argument"`；规则体两侧可以写成 `StmtBlock`，两侧都标 `sync`（不只多语句块）。
- `runtime: match and apply statement-block rules`（b）：`rules.cpp` 的 `SideReader` 从出口读整块与尾值、段内锚点（`samePattern` 忽略 `constOnly`）、定义检查与 GATE 接线；`writings.h` 的 `Segment`；`writings_match.cpp` 的 `matchEffects_` 段规则绕过 `takesPart`/权限检查；`writings_deletion.cpp` 的段内删除；`writings_diag.cpp` 的 `why_not` 段说明/计数；`writings_driver.cpp` 主体。
- `runtime: splice statement-block rules and add cases`（c）：`writings_driver.cpp` 收尾（`forceFirst`、`rootOnChain` 判定、非同步次序凸性、出口 GATE 接线、recheck）；`test/cases/modules/rules/blocks/` 12 个 CML；`rules_statement_blocks.plan.toml` 9 条。

### 提交与 numstat
| 提交 | 内容 | 文件数 / 增删 |
|---|---|---|
| `3dfcdc032a` | parse: let a rule side be a statement block | 7 / +115 -15 |
| `64cf06e279` | runtime: match and apply statement-block rules | 6 / +1145 -42 |
| `2cf5166ca5` | runtime: splice statement-block rules and add cases | 14 / +486 -12 |
| 合计 | `8279a9c084..HEAD` | 25 / +1736 -57 |

`git diff --numstat 8279a9c084..HEAD` 原文：
```
1	1	docs/language/08_top_level_and_grammar.md
1	1	docs/language/en/08_top_level_and_grammar.md
33	2	src/kernel/include/camel/runtime/writings.h
332	11	src/kernel/runtime/rules.cpp
3	0	src/kernel/runtime/writings_deletion.cpp
44	5	src/kernel/runtime/writings_diag.cpp
750	21	src/kernel/runtime/writings_driver.cpp
39	6	src/kernel/runtime/writings_match.cpp
1	1	src/parse/include/camel/parse/syntax/node_kinds.def
45	5	src/parse/src/ast/builder_rule.cpp
55	0	src/parse/src/ast/rule_head.cpp
6	4	src/parse/src/syntax/parser_rule.cpp
14	0	test/cases/modules/rules/blocks/bad_effect.cml
11	0	test/cases/modules/rules/blocks/bad_effect_target.cml
16	0	test/cases/modules/rules/blocks/bad_order.cml
14	0	test/cases/modules/rules/blocks/bad_order_target.cml
61	0	test/cases/modules/rules/blocks/blocks.cml
61	0	test/cases/modules/rules/blocks/blocks_report.cml
13	0	test/cases/modules/rules/blocks/drop_target.cml
12	0	test/cases/modules/rules/blocks/forward_target.cml
12	0	test/cases/modules/rules/blocks/keep_target.cml
12	0	test/cases/modules/rules/blocks/new_target.cml
72	0	test/cases/modules/rules/blocks/pair_target.cml
18	0	test/cases/modules/rules/blocks/why_not_target.cml
110	0	test/plans/feat/modules/rules_statement_blocks.plan.toml
```

## 9.11 连续段读法与反例
- 读法：每一侧的语句块按“每个资源连续”读，跨资源的数据边（及序/同步边）夹在中间也算打断；段内两侧都写的语句是锚点、保留原样，只左写的删、只右写的新写以块内次序接在区域出口 GATE；不同资源之间不排序。定义检查：RHS 效应 ⊆ LHS 效应，锚点相对次序不变。
- 反例原文（钉在 `pair_target` 的 `put_p`/`put_p(2)`/`put_q`）：`把 `put_p(x); put_q(z)` 融合成 `put_pq(x, z)` 时，若两句中间夹着 `put_p(2)` 喂给 `put_q` 的实参，拼接后会成环`。
- 正控输出：`put_p 42 1 1`、`put_p(2) 2 2 2`、`put_q 2 2 2`；同步版 `sync_contiguous 42 1 1`、`sync_interrupted 2 2 2`。
- `why_not<pair, getIn(d, 'put_q')>` 命中：`statement block is not a contiguous segment here: only 2 statement(s) precede the value where the block needs 3`，并输出 `2 2 2`。
- 其他 pin：`forward 1 1\nforward 0 1\n5 5\n`；`keep 6 5\n`；`drop 8 7\n`；`new 1 2\n`；`bad_effect` 拒 `has an effect the left side does not cover`；`bad_order` 拒 `different order`；`saturate` 拒 `is a statement-block rule`；`test/cases/modules/rules/blocks/` 中 12 个 CML 覆盖正反例成对。
- `check` 判词：本步新增条目没有新的 `proved`/`refuted`/`sampled` 行；run27 中 `rules.accuracy_*` 的 `refuted`/`sampled` 判词仍在，归 258 红表两条 `rules.accuracy_*` 已知红。

## 构建账
- 实际 `-Build release` 调用 **25 次**（host 全程 `tangshan88`）：`build1`、`build2`、`run3`–`run22`（20 次）、`run24`、`run25`、`run27`。
- 其中 3 次编译失败后重试：`build1`、`run6`、`run11`。
- `run23`、`run26` 为 `-NoBuild`，守卫回 exit 4（“this tree has no build to read”），不是读数、未计构建；此前也因工作树改动被 `-NoBuild` 拒过。
- 与清单“每笔 1 次 / 共 1 次 Release”口径不符，实际为 25 次；预算超支如实报。

## 卡点与下一步
- 第 3 步：等 `internal/work/graph-editing-design/designs/final.cn.md` §9 第 1 条（static 调用写法）与第 8 条（`cost:` 是否改 `charge:`）；口子按 task-66 已裁，未开。
- 第 4 步：等 §9 第 4 条与第 3 步落地，暂缓。
- `task-66` 本轮第 2 步已完成；未推、未合、未动 `internal/work/`、未删 C++ 参照实现、未碰 `412` 的 `opt.cml`/`analysis.cml`/`builder_control.cpp`。