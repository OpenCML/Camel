# 今晚（2026-11-29）改变了什么：给明天没有上下文的读者

> 读者是**明天回来、手里没有今晚上下文的人**。本页只写两样东西：**结论**，和**让它成立的那条读数**。
> 读数都是今晚在这棵树（`D:\Temp\each-fannkuch`，尖端 `origin/integration = 444ad2d849`）上取的；
> 能指到提交的给 sha，能指到页的给相对路径。**没有出处的都是单次读数**——要复核，就按同一组用例名重跑。
> 这里不写"谁在什么时候说过什么"：那不可查。

## 1 一句话

本页记下 **14 件有结论的事**：**修好 4 件**、**换账本 5 件**（不是修的，是原来记错了地方）、**等裁 5 件**。
`origin/integration` 今晚从 `9ac769731d` 走到 `444ad2d849`；`develop` 仍领先 `integration` **4 笔**。

读数：`git log --oneline 9ac769731d..444ad2d849` = 2 笔（`2d507d329d` 与合并 `444ad2d849`）；
`git rev-list --count origin/integration..origin/develop` = **4**（反向 115）。

## 2 修好的（4 件）

| 件 | 结论 | 读数 |
|---|---|---|
| `registry.docs_complete` | 示例丢了 `=> int`：登记表说"这页的示例都写出返回类型"，文档里的示例没写 | `995101081c`，4 文件各 1 行：`docs/stdlib-reference.md`、`scripts/stdlib-reference.mjs`、`src/stdlib/prelude.cml`、`test/plans/feat/parse/golden/ast_hashes.txt`（`git show --stat 995101081c`） |
| `opt::inline` 漏一条 ORDER 边 | 内联拼接后，图里真的少了 `:var/get -> :op/assn_l [ORDER]` 这条边；补成用例，不再靠读 DOT 猜 | `b566ef3ec7`：新用例 `test/cases/opt/camel_inline/order_edge.cml`（40 行）+ 计划 `test/plans/feat/opt/camel_inline_order_edge.plan.toml`（79 行）；来龙去脉见 `internal/reports/2026-11-29-effect-fact-two-layers-and-the-order-edge-gap.cn.md` §5 |
| 慢层记录 | 父提交上 **1 条红测试 + 1 个红检查器**，现在是 **0** | `internal/reports/2026-11-29-slow-layer-reds.cn.md`、`internal/reports/2026-11-29-slow-layer-reds-feat.cn.md`（两张表，一张是 `feat` 全族第一次读完） |
| 打印器对 `never` 与 `T!` 的往返 | 打印出来能读回，且与原文**逐字相同**——不需要为这两种类型补金标 | 读数：往返字符串逐字相同。别和同一天量的**缺口清单**混起来：`internal/reports/2026-11-29-printer-coverage-gaps.md` 记的是**印不出来的构造**，不是往返 |

## 3 换了账本的（5 件：不是修的，是原来记错了地方）

这 5 件都不需要改代码，只需要把账本改成它真正记的东西。

| 件 | 原来记成 | 实际是 | 读数 |
|---|---|---|---|
| `var_pipelines` 的 16 格 | 实现落后 | **生成器落后两件已裁定的东西**（进入值随图走、返回记号）；16 格是生成器没跟上，不是语言没做 | `9ebc0e6314` 整笔：4 文件 15+/12−（生成器、`var_pipelines.py` 与两个工具） |
| `docs.snippets_compile` | 两条红 | **一条红、两个名字**：计划名 `docs.links` 被当成第二条红，所以"两红"是账本自己去重失败 | 读数：账本里那两行的 `plan_id` 相同、用例名不同 |
| `transpose_loop_escape.*` | 红 = 缺口 | 判据要的那张图**今天不存在**（读-写冲突没有 ORDER 边），所以红是判据悬空，不是实现缺口；已压在待裁页上 | `internal/reports/2026-11-29-two-reds-two-walls.cn.md` |
| `perf/training_steps` | 红 = 缺陷 | **编译期类型红**，而快层只跑 `smoke` 的 fast 与 `feat/**`（`AGENTS.md`，Test Execution）——`perf/**` 不在其中 ⇒ **闸门永远看不到它**，它红多久都不会有人被叫醒 | 计划 `test/plans/perf/training_steps.plan.toml`；快层选择见 `test/tools/run-tests.mjs#TIERS` |
| `plan_launch` | 红 = 慢 | **成本红**：病因是结果树无界增长——**76 ms/目录、每天 +37 个目录**；这是"量具越来越慢"，不是"程序越来越慢" | `444ad2d849`：这一行写进 `internal/reports/2026-11-28-promotion-90-reds.tsv`（写它的提交是 `2d507d329d`） |

## 4 等裁的（5 件）

1. **`internal/questions/2026-11-29-is-a-transpose-member-only-for-homogeneous-bodies.cn.md`** — 默认（㈠）：**具名拒绝**。
2. **`internal/questions/2026-11-29-must-a-loop-over-a-constant-range-be-refused-under-jvp.cn.md`** — 默认：**不该红**。
3. **`known_fail_owner` 可写车道名，而闸门会拒** —— 这件的性质是 **闸门拒了合法东西**，不是写的人写错。读数：`internal/reports/2026-11-29-known-fail-by-owner.cn.md`（按 11-24 裁定分类：25 条、2 条无人、0 条缺结束条件）。
4. **`plan_launch` 的预算** —— 三条路选一条：**提数**（把 76 ms/目录的预算说清）、**移出快层**、**给结果树设上限**。读数见 §3 那一行。
5. **`develop` 领先 `integration` 4 笔 ⇒ 晋级不能快进** —— 要先决定这 4 笔是"该进 integration"还是"该回退"。读数：`git rev-list --count origin/integration..origin/develop` = 4。

## 5 今晚新增的 6 条判据（下一个人该照做）

1. **判结构读 `std::jgir`，不读 DOT。** 同一张图，DOT 里 **0 条边**、`jgir` 里 **105 条边**——读 DOT 得到的"没有边"是印不出来，不是不存在。
2. **观察点要放在修法影响不到的位置。** 同一个修法、四种观察点，给出四种结论；只有"改前改后都由同一条路径算出"的那种位置能判，其余三种会把修法自己的效果当成结论。
3. **一条红从表里消失，先分三类再读成"修好"**：①修好（有人动了代码）②挂标记（`known_fail`）③**尺子变了**（判据/量具改了，红是因为不再被量）。已写进 `internal/collab/skills/camel-lane/SKILL.md:778`（`bf41e00d81`、`5c0964f817`）。
4. **判据要站在读它的那条线上读。** 账本里 **59 条**"已落地、没推"的行就是反例：账本说落了，读它的那条线没读到——两边对不上时，先问"读的是同一条线吗"。
5. **行数对 ≠ 结构对。** 同一个 16 格，行数一样而结构不同；比结构要按节点与边比，不按行数比。
6. **生成物只从生成器来（含 AST 记录）。** 证据：`node scripts/reports-index.mjs --check` 曾报 **253 vs 256**（见 `internal/reports/2026-11-29-every-generated-artifact-and-its-gate.cn.md:34`）；写记录的自证形状是"**0 added and 0 removed**、`git diff --stat` 空、提交里那一行 `1 +`"，写法见 `internal/collab/skills/camel-lane/SKILL.md:718-719`、`:795`。

## 6 落库流水

- **`9ac769731d`（13 笔文档，截至它）→ `444ad2d849`（`plan_launch` 成本红入表）。** 读数：`git log --oneline 9ac769731d..444ad2d849` = 2 笔。
- **合并队列 12 车；`lane/*` 未合 17。** 读数：`internal/collab/branch-queue-2026-11-28.md:4`——"闸门是 20 条；此刻 17 条"（那一页是对 `97e6bf8a47` 写的，合并后要重算）。
- **`develop` 领先 `integration` 4 笔**（见 §4 第 5 条）。

## 明天第一件事

1. 先按 §4 裁前两件（两个 `internal/questions/` 页各一条默认判词）——它们卡着判据，不裁就只能绕。
2. 再裁 §4 第 3、4 条（闸门拒合法东西、`plan_launch` 预算）——这两件决定快层还能不能当闸门。
3. 然后从 §2 的 4 件里随便挑一件复量（每组用例名重跑，名字集合为准）——**这页的读数都是今晚的，明天的树要重新过一遍才作数**。