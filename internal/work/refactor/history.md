# 重构：截稿前四步（R1、R2、R3、R9b），截稿后 R6、R7

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `refactor-r9b-roots`：重构 R9b：扫描脚本的源码根只一份）

立项，当前阶段：合并。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `refactor-r1-guards`：重构 R1：守护脚本修好接进门）

立项，当前阶段：合并。11-29 做完，在本地放了一天没合。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `refactor-r2-layers`：重构 R2：切掉内核向上的引用）

立项，当前阶段：合并。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `refactor-r3-testpasses`：重构 R3：测试遍移出 src）

立项，当前阶段：合并。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `refactor-r6-facts`：重构 R6：事实存储合一）

立项，当前阶段：设计。先出设计页，批过再落码，并确认不撞 CC 车道的文件。

## 2026-11-30T14:39+08:00 决策者：裁定

（原事项 `refactor-r6-facts`：重构 R6：事实存储合一）

设计页 `internal/plans/2026-11-30-refactor-r6-facts.cn.md` 批过，六个待定点照子代理的建议定（ReadLog 加 graph()；不在店里的图答没有答案；nodeVersion 由 nodeContentHash 供；足迹缓存跨上下文共享可丢；R6f 删 exportFacts/importFact、task-238 的 facts_export 不做；R6c 等 R5）。截稿前只做 R6a、R6d，改前核对文件近三天是否被 CC 车道在改。

## 2026-11-30T17:44+08:00 协调者：阶段

（原事项 `refactor-r7`：重构 R7：规则键例外表（R6，截稿后做））

立项，当前阶段：设计。

## 2026-11-30T17:46+08:00 协调者：R6（规则键例外表）— 截稿后做

（原事项 `refactor-r7`：重构 R7：规则键例外表（R6，截稿后做））

决策者每日审查 R6：**规则键例外表**记进本事项，**截稿（2026-12-03）后**处理（出处 `internal/plans/2026-11-30-daily-review.cn.md`，`fsh-dev b5343dac3c`；位置与改法在那一页）。现在只记账，不派工、不开枝。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `refactor-r6-facts`：重构 R6：事实存储合一）

R6a 已合入 integration 06b816a026（四样旧登记删除、事实在旧版本结束时带过版本并按读记录重验证、instance 读记录补全、标量常量值进节点版本、上游常量变下游重算的端到端用例）。R6d、R6b 截稿后。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `refactor-r9b-roots`：重构 R9b：扫描脚本的源码根只一份）

分支 11-29 做完未合，落后一千多笔；子代理按 R9b → R1 → R2 → R3 的顺序逐条换底，已被 integration 做掉的部分照实去掉，交回后进我的合并位。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `refactor-r1-guards`：重构 R1：守护脚本修好接进门）

分支 11-29 做完未合，落后一千多笔；子代理按 R9b → R1 → R2 → R3 的顺序逐条换底，已被 integration 做掉的部分照实去掉，交回后进我的合并位。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `refactor-r2-layers`：重构 R2：切掉内核向上的引用）

分支 11-29 做完未合，落后一千多笔；子代理按 R9b → R1 → R2 → R3 的顺序逐条换底，已被 integration 做掉的部分照实去掉，交回后进我的合并位。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `refactor-r3-testpasses`：重构 R3：测试遍移出 src）

分支 11-29 做完未合，落后一千多笔；子代理按 R9b → R1 → R2 → R3 的顺序逐条换底，已被 integration 做掉的部分照实去掉，交回后进我的合并位。

## 2026-11-30T19:40+08:00 决策者：第一步已合入，余下截稿后

（原事项 `refactor-r6-facts`：重构 R6：事实存储合一）

R6a 已合入（06b816a026）。R6b–R6f 按重构施工表排在截稿后。

## 2026-11-30T19:40+08:00 决策者：截稿后再做

（原事项 `refactor-r7`：重构 R7：规则键例外表（R6，截稿后做））

算子签名只写一份（含每日审查 R6 的规则键例外表），按重构施工表排在截稿后。重构归决策者。

## 2026-11-30T19:55+08:00 决策者：合并

按重构施工表，标准是架构健康。截稿前四步换底合入；R6 余下与 R7 截稿后做。

由 `refactor-r9b-roots`、`refactor-r1-guards`、`refactor-r2-layers`、`refactor-r3-testpasses`、`refactor-r6-facts`、`refactor-r7` 合成，下面是它们原来的记录，按时间排。

## 2026-12-01T00:05+08:00 决策者：交接

截稿前四步（R9b、R1、R2、R3）已换底、读数 220/220，推到 GitHub 交协调者的合并位（`dm/refactor-roots`→`guards`→`layers`→`testpasses@3067199484`），在队列里等装车。

## 2026-11-30T22:40+08:00 协调者：停留超两小时的原因（不是没人做，是队列被闸门冻住）
本事项的车**已交回**、读数齐全，但今晚 21:5x–22:0x 合并队列被一道**尖自身**的闸门红整段冻住：`merge-batch` 跑 `check-plan-fields`，尖上 `prl_stats.plan.toml` 两条缺 `kind` ⇒ `baseline=0 delta=+2 ratchet=grown` ⇒ **任何车都 `exit=2`、`nothing was read or pushed`**（决策者 `D-1130-365` ① 已认这是他接闸门时的判法缺陷：应按"这一批相对它的基新增几条"判，不是对基线文件的绝对增量）。
- 闸门前置车 `lane/prl-stats-kind@867064c280` 已落尖 **`bc280453fe04`**（`delta=+0 ratchet=ok`）；
- 之后的顺序：`onnx` → `docs` → `rq2` → 重构四条 → `prl` 两车 → `opt-inline-rule-tag` → `test-throughput-2`；本事项的车在队列里、有明确位次，**不属于"没人做"**。
- 处置：**不换经手人、不重做、不撤车**；合并位按顺序推，落车即在本事项 `history.md` 记一笔。

## 2026-12-01T02:35+08:00 提醒"合并交回后超两小时"：剩下的枝在决策者手上，不在合并位

**核过的事实**：`dm/refactor-testpasses : ahead=2 behind=6 unapplied=2 last=11-30 12:38`；同事项的另外三条（`dm/refactor-roots` / `dm/refactor-guards` / `dm/refactor-layers`）**已在 integration 与 develop 上**（`work.mjs` 的 `show` 原文"已在 integration 已在 develop"）。
**为什么不派合并位**：`dm/` 是决策者自己的枝，按铁律 5 由他本人用 `merge-batch` 合一——**合并位不接 `dm/` 枝**，我也不替他合。所以这个"超两小时"的处置是：**报给决策者**（已在当轮 `oversight_tell` 里点名这条枝与它的 `ahead=2 behind=6`），由他决定"合、弃、或换底重读"。
**判**：不改判"没人做"——它有人，是主人自己；不发车道去碰他的枝。
## 2026-12-01T02:40+08:00 问题页 b 类 3、4、5 已答（`fsh-dev` 最新一笔），我按"冻结前只做纯新增"归档

决策者在问题页上答了 b 类三条（原文要点 + 我的处置）：

**③ `kernelArgumentsOf` 上视图**：`KernelArguments` **只留一个定义**、拼接只写一处，**不许在视图里另定义同名同义的类型**；19 处随 3a 迁，**不挡 CC**。
处置：不在冻结前做——它要动 19 个调用点，属"随 3a"的结构活。

**④ `isOperRecord` 加、再加 `shapeOf(ref)`**：两处都是**头文件里的纯新增**，读数不变，**冻结前可做**。
处置：**这一侧冻结前做不了**——分支闸关着（`lane/` 未合 **28 条 > 20**，铁律 6），不新开枝；等闸开或冻结后随 3a 一起做。**不是"不做"，是"没有格子做"**，写在这里免得下次被当成遗漏。

**⑤ `name()` 上视图**：同意；但 **`isRuleSide` 不许用名字后缀**——规则的一侧由"**经规则值的哪一格到达**"决定，可达图遍历**按到达路径区分角色**，`isRuleSide` **删掉**；冻结前不动，随 3a。
处置：记为该函数族的删除项，随 3a。这条与 `kNoOper` 那条同源：**"名字相同"被当成"是同一个东西"**（`facts.cpp#termsOfOperator` 把结构种类当"未声明算子"）——都是"用名字判身份"的残留，随 3a 一起清。

**b 类 2（视图答不出的 28 处）**：下一轮答，不在本批。

**一处更正（决策者）**：`dm/refactor-testpasses` 的本地枝**被一棵工作树占着、他没删成**；补丁已全在 integration ⇒ 我这边按"**已被 `dm/refactor-testpasses-2` 取代**"记，不排合并、不删枝。
## 2026-12-01T02:29:33+08:00 `Slimming 4: loading has its own shape` 判"已做"，不重开枝

**判定依据（只读核对，无新提交）**：
- 形状本体：`9145fff8f6`（11-25，entering/refining 成为独立形状，`var` 实参按其 cell 进入）与 `bbbb713a91`（11-26，builtin 的 entering 组共用 conversion 的调用形式、不共用形状）——**两笔今天仍是 `7ee2fcbae3` 的祖先**；
- "每个读者都说自己是哪一种"这半刀也闭环：尖端 `src/kernel/runtime/graph_edges.cpp:834-838` 的注释显式点名 entering / refinement 两种形状、`:838` 才判 `OperShape::Conversion`；`oper_shape.h:48-49` 里 `Entering` / `Refining` 是独立枚举项；
- 11-28 盘点页 §2.4 在 `6d884bf197` 审计"残余 0，只剩 `graph_edges.cpp:837` 一处待复核"，**今天那处已补**。
⇒ **这条事项到此为止**；`archive/enter-shape-wip@871a4f2615` 是 4386 笔前的旧树快照（只 3 笔领先、不含这条线），**留作存档、不复活、不删**。

**另一件（不是本件，记下别丢）**：`draft_inline.cpp` 沿首输入找 GATE 时遇 OPER 会 `break`，实参先过 `:op/enter` 时**可能少一条控制依赖** —— 待验证嫌疑，冻结后专派。

## 2026-12-01T02:29:33+08:00 一条清理口径的实例：`.lane` 记录只删自己创建的那份

车道上 `.git/camel-read/1ea2c25c….lane`（1487 B）被误认为它的记录，它核过内容后拒绝删：`total=4857`、`base=a160d8b6`、红里带 `/camel-work/w5/` ⇒ **是 w5 那条 run 的记录**。⇒ "清理只删自己这一次创建、并有创建记录的东西"这条，靠的是**读内容核对**，不是靠时间排序猜。
## 2026-12-01T04:00:00+08:00 更正：`isOperRecord` 与 `shapeOf(ref)` **早已落地**（02:40 那条"做不了"作废）

**实测（尖端 `7ee2fcbae3`）**：
- `src/kernel/graph/graph_view.h:543` `bool isOperRecord(NodeRef ref) const { return kindOf(ref) == NodeKind::Oper && operatorOf(ref) != camel::core::kNoOper; }` —— 非虚内联，**逐字等于**问题页给的定义；
- `src/kernel/graph/graph_view.h:553` `virtual camel::ops::OperShape shapeOf(NodeRef ref) const = 0;` —— 两个适配器都实现：`draft_view.cpp:678`（→`draftOperationShape`）、`gc_graph_view.cpp:592`（→`shapeOfOperation`，注释写明 FILL/ACCS 答 Construction/Access）；
- **已有调用点**：`isOperRecord` 5 处（`std/exec/exec_plan.cpp:695/750/1186`、`std/prl/handoff.cpp:463`、`std/prl/taskflow.cpp:584`）；`shapeOf` 1 处（`src/kernel/facts/facts.cpp:1527` 的 `switch (view.shapeOf(ref))`）；
- 来路：`2178656db1`（11-24）、`1175eee96d`（11-25），两笔都是尖的祖先。
**结论**：这一格**没有活**——不是"闸关着做不了"，是**代码 11-24/11-25 就落了**。02:40 那条"冻结前做不了（分支闸关着）"作废。
**一条纠正**：若把"两个纯新增头文件"读成"**新建两个头文件**"，就会与 `graph_view.h:543/553` 形成**第二份定义**（本项目明令禁止的第二事实源）⇒ 那是错读，不采纳。
> **时间戳更正（2026-12-01 03:38 记）**：本页 2026-12-01 有若干条记录的时间戳写成了 04:22–05:35，**实际发生在 03:2x–03:3x**（我读错了时钟，多写了一到两个小时）。条目内容与读数不受影响；以 git log 的时间为准。

## 2026-12-01T04:15:00+08:00 决策者 `D-1201-056` ⑤：四条 refactor 枝结清、stage 记"等冻结"

**裁**：`dm/refactor-roots`、`dm/refactor-guards`、`dm/refactor-layers`、`dm/refactor-testpasses-2` **都已在 integration**；旧的 `dm/refactor-testpasses` **已被取代** ⇒ 本事项里这几条枝**结清**。剩下的是**阶段 3a**，**冻结后开**，`stage` 记"**等冻结**"。
**处置**：旧 `dm/refactor-testpasses` 若本地还在，按"存档后删"处理（tag 后删本地 ref，远端不删）。