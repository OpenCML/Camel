# 占位

## 2026-12-02T11:32+08:00 决策者：阶段

立项，当前阶段：开发。

## 21:50 枝的归属：`dm/core-ref-giveback`

- `dm/core-ref-giveback`（each 三件之一：prl 上 Ref 归还点按边定）按 `D-1202-278` 记在本事项名下；读数判据取验收清单 3.1 的四面（`nvm`/`fvm`/`prl -t1`/`-t4` 同答）与 `probe-b7/g_one_round_trailing.cml` 不再中止。
- 它此前没进过读数队列（10:10 排位漏了），现补在加急三件之后的第一辆。

## 22:05 fvm 镜像差 12 条 pc 的裁定

- 决策者裁定：**不算红**，接受作者逐条说明。`__root__` 本身不变（`CALL`/`RETN` 3 字），起点 68→56 是因为 `main` 缩了 12 字；`main` 里四处成员读（pc 8/16/20/24）由通用 4 字 `OPER :op/access` 改走 1 字 `ACCS` 操作码。成员读并入 `OPER` 后，fvm 对"常量成员的 `:op/access`"统一按 `inlineShapeOf` 选短形，4×(4−1)=12；每处各执行一次、执行总数不变、GIR 两边相同。
- 两棵树对齐证据（读数车道）：`fib` 与 `monte_carlo` 两个程序，`ops`/`executed`/`refSlots` 逐项相同、程序输出逐字相同、图既不增也不减；只有字节码长度 `pc` 变小。
- `fusion_group.profile.none` 仍待作者用 profile 构建取真实差异，推新尖时一并报。

## 22:43 each 的 A/B 两档读数

- `each-base@0c881ecfad`：`total 920 / pass 511 / fail 1 / skip 408`（bin `622b2ac012cd`），唯一红 `frontend.ast_record_changed` —— **基线自己的半截状态**（树里有新用例 `.cml`、没有它的 AST 记录行；那行是枝尖 `2076690ea3` 才加的）。
- `each-lane@2076690ea3`：`total 1041 / pass 611 / fail 0 / skip 430`（bin `9f1aa3e783b0`），**0 红**；同一用例在枝尖 `[PASS] 377.97 ms`。
- 两树差分只含三文件：`benchmarks/parallel/cases/each_vs_map_timed.cml`(+14/−2)、`src/stdlib/std/exec/graph_runtime_support.cpp`(+77/−0，一次调用节点绑定一次)、`test/plans/feat/parse/golden/ast_hashes.txt`(+1，新用例记录行)；两树 `status` 均空。
- 记账口径：① `var_pipelines`/`catalog.*` **未出现、非遗漏**（`--tier fast` 不读 slow 层）；② `total 920 vs 1041` = 选中计划 10 vs 11，不是 skip 口径变化；③ 宿主 load 76–112 ⇒ **本批只判对错、不含计时**。
- 明早补：逐文件论证 + "唯一的差"收口句，论证完成才谈合车；`main` 返回值那枝停在 `6bcc59bdb0`（142 处重录未动）。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项最后那一笔
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
枝 `dm/core-node-kinds`、`dm/core-ref-giveback`、`dm/core-ref-fields`
；清单按实际存在的枝重写（保留 **1** 条
，移除 **2** 条已删/已被取代的（dm/core-node-kinds、dm/core-ref-giveback）
）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 4988420a72）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-ref-fields archive/dm-core-ref-fields）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第二阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第二阶段点名（`core-ssa` 之后）。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。

## 2026-12-10T14:18+08:00 lane-misc：安排

无归属枝登记：branches 加上今天无归属清单里归本事项的 1 条 —— "lane/C-1210-611-graph-draft-ledger-record"。

## 2026-12-16 16:35 协调者：从 backlog 收 kind 表卡

`C-1204-203` 移入 [worklist-from-backlog.md](worklist-from-backlog.md)：Gate 的失败属性已由 `ownFaultOf` 与 `EffectContribution::None` 写明；Brch/Loop 的链上位置仍是 `is_chain_statement` 看 `standsForRegion`、`carriesOrdering` 对 `WithRegion` 一律 true 的两个答案。`C-1204-204` 的 12 列 `KindFacts`（含 `body`/`bodyBytes`/`identity`/`ownedRegions`/`writesArgumentsBy`/`resourceAnswerIn`/`carriesOrder`）已落 `ab4460a2b8`，按完成删行；`C-1204-207` 的 Call/Func 内容指纹未落，且原备注挂 `core-no-publish`，移入该事项。
