# 占位

## 2026-12-02T11:32+08:00 决策者：阶段

立项，当前阶段：开发。

## 23:05 355d 当轮读数

- 读数头：`reading tree = merge of 355d6e8b88 onto 13f458962c as 5082b4e74d`，四段 `TREE clean`，load 93/100/103（计时不引用）。
- `smoke -Tier all` 10/10；`feat/trans -Tier all` 124/124（**C 类两条打印器已绿**）；`feat/parse` 135/135（**E 类 `ast_hashes` 两行已重录、`frontend.ast_*` 全绿**）；`feat/para` 135/135；**A 类（JOIN→BRCH 金标 + poison 派生）已重录全绿**。
- `feat -Tier fast -Backends all`：7463 / 7439 / 3（`benchmarks.rq1.b4_sieve`、`node_ports.branch_and_gate`、已知的 `transpose_loop_escape.two_values_of_two_kinds.nvm`）；`feat/opt -Tier slow`：746 / 744 / 2（`branch.graph`、`second_pass.concat_chain`）。
- **不落**（决策者 `D-1202-304`），三条都算本枝、交作者 `dev-brch`：
  1. `b4_sieve` 的编译器内部错误（`Runtime graph 'sieve' breaks the branch-arm invariant: arm 0 of BRCH 17 has the result 27 and the branch reads 7 for it`）——**本枝区域化后的映射缺陷、最高优先**，修并钉最小用例；
  2. `node_ports.branch_and_gate`——**`node_kind_table` 里 BRCH 的端口声明还是旧形状**，在那张表里改；
  3. `branch.graph` 的断言仍要求 `JOIN` 节点（`feat/opt/gate_value.plan.toml:288`）——**按一节点分支改写**。
- `second_pass.concat_chain` 记**抖动、不判红**：旧尖 ratio 14.02（#1 272.9 ms → #2 3825.2）、355d 18.98（#1 199.9 → #2 3794.3）——分子几乎不变、分母变动，同一算式两个分母，不是算术回归。
- 作者推新尖后当轮重读。

## 00:58 新尖 `9d827a3fe7`：守卫增量修回 67（`D-1202-332`）

- 上一尖 `78874dce01` 被守卫增量挡：`check-edge-kind-layer` 67→68，唯一新增 `src/stdlib/std/exec/graph_runtime_support.cpp:460 orderPredsOf -- read outside the semantic layer`（枝 8 处、当尖 7 处）。
- 作者修法：`std/exec/graph_runtime_support.cpp` 里 **BRCH 与 LOOP 两处**"区域外的活的顺序前驱排在拥有者之前"合成**一个共用小函数**（同一条规则：区域拥有者承接进来的顺序等待），语义不变；守卫回到 67。
- 作者自报：smoke、`feat/trans`、`feat/consistency` 默认后端 524 过 0 红。
- 读法：`backends: default`，改动碰执行顺序排布 ⇒ **相关计划全后端**；`-AsMerge` 到当前尖、`[TREE] clean`；**过了当轮落、排最前**。

## 01:40 枝面六段读数：判不可落（1 条新红，本枝引入）

- `reading tree = merge of 9d827a3fe7c2 onto f102a399d2`，合并树 `871d392a6c`，二进制 01:07:10 `sha256 f16b22f14e38`，六段全部 `[TREE] clean`，用时 17 分钟。
- 读数：`smoke -Tier all 10/10`；`feat -Tier fast -Backends all 7465 / 7443 / 1`（`skip 19`、`known 2`）；`feat/trans -Tier all 124/124`；`feat/opt -Tier slow 746/746`；`feat/para -Tier all 135/134/1`；`feat/parse -Tier all 135/135`。
- 新红逐名：`fault.predecessors`（`test/cases/para/exec_pred/fault.cml`、`std::tfdump std::nop`）——`Error: predecessors differ at line 17 / expected # 11 <- [] / got # 11 <- [control:6, order:6, sync:6, data:8, data:9, data:10]`。
- 归因（当尖单独基线钉死）：`f102a399d2` 不并枝 `feat/para 135/135` 全绿；并上本枝后 1 红 ⇒ **本枝给那个节点补了 6 个前驱、期望是空**。尖面、期望被改这两种解释都排除。
- 三条已修复核：`b4_sieve` 绿、`node_ports.branch_and_gate` 绿（`agree=1 / mismatches=0`）、`branch.graph` 绿；`boundaries.agir/argir`、`frontend.ast_*` 仍绿。
- `second_pass.concat_chain` 本轮绿；三条读数（旧尖 14.02、`355d` 18.98、本轮绿）支持"分子几乎不变、比值随分母漂"的抖动面，比值不引用。
- 判词：**不可落**，退作者核前驱/执行计划那一处改动。branches 更新：`dm/core-brch-regions = 9d827a3fe7`。


## 2026-12-04 07:16 协调者：定版前不改语义，重开后第一顺位

- 状态：开发一天无新提交（已 1d4h），分支落后 >100 笔。
- 处置：**定版前不碰语义**（铁律 14：不为让检查变绿改语义）；定版后第一件事是换底到当时的尖再判“继续 / 存档删”。
- 依据：插件 `item-overrun` + 分支闸提醒（未合 44 条超上限 40）。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项的设计页
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
**设计未落枝**（没有分支）
；清单按实际存在的枝重写（保留 **0** 条

）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第二阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第二阶段点名（`core-ssa` 之后）。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。
## 2026-12-10T14:52+08:00 lane-misc：读数

`node scripts/work.mjs` 报 "lane/region-kind-inline" 不见：本仓无同名 branch、无含该名字的 tag、远端也没有，改不成现存名；账上保留名字，等你判（存档删还是留着当记录）。

## 2026-12-16 16:35 协调者：从 backlog 收一张 inline 区域卡

`C-1204-214` 移入 [worklist-from-backlog.md](worklist-from-backlog.md)：`std::cxx::inline` 的 `attempt.library.inline_opt.{jit,nvm,prl}` 三条仍以“OPER ... runs in the body (region 0) and reads GATE ..., which lies in the body of EACH ...”失败；该卡原备注明确归本事项。移入时原日期、来源、内容与判据原样保留。
