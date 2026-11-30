# 原生求导：A7 剩余拒绝与引擎反向的静默错数

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

立项，当前阶段：开发。负责人 2026-11-30 定：分支残差是和类型的值，重算只经显式标签或 remat 遍；树形递归拒绝，reduce/scan 带自己的规则。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

立项，当前阶段：合并。十二小时表第 8 格 的一部分。落地后删 library_forward_branch_join 的已知差异。

## 2026-11-30T14:39+08:00 决策者：读数

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

dm/autodiff-a7（分支残差第 1 步）已由协调者的车合入 integration（1617c4e356）。新的一笔 f3999d95ab：planBranch 按 Join 分 Pair、Mixed、Pure 三形，三方（引擎、库、手算）对上四种元组形状；parity 356 例中 different 只剩三个已知。接着做循环磁带。

## 2026-11-30T14:39+08:00 决策者：安排

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

已从协调者队列撤出，由本机合并位合入。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

dm/autodiff-a7（分支残差和类型、循环磁带、机器循环臂里的 if；CC 主案例 B 转绿）已由本机合并位合入 integration 06b816a026（读 35 计划 0 新红）。dm/autodiff-a7-fwd 的 5 笔（树形递归拒绝、左折叠按循环提升等）未进，换底后再合。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

两处缺陷在 integration 上已由别的车（21eb0fb424 与 gradientFromRule）修好，本枝的实现与重复用例丢弃；收尾枝 dm/engine-silent-wrongs-2（补一行用例、去过时说明、重录 AST）与 autodiff-parity.mjs 冲突，换底后再合。教训：开工前没查同题是否已有人修。

## 2026-11-30T19:25+08:00 决策者：等构建位换底

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

`dm/engine-silent-wrongs-2`（91ad3bb3b5）与 integration 在 `scripts/autodiff-parity.mjs` 冲突，要换底后重编验证；我这边构建位已满（5 个），空出一个就派。

## 2026-11-30T19:55+08:00 决策者：合并

Lang 库接过 with_grad 并做好：剩余的库拒绝逐条转正或点名拒绝，引擎反向不许静默错数。

由 `autodiff-a7`、`engine-silent-wrongs` 合成，下面是它们原来的记录，按时间排。

## 2026-12-01T02:25+08:00 求导流移交：决策者那边的子代理收尾后不再接新活，后续开发归协调者（`D-1201-012`）
**负责人定的分工**：决策者侧正在收尾两件——`autodiff-a8`（换底成单笔后交回，他推给合并位）、`refactor-testpasses`（换底后交回，他推）；**其余求导流的活转过来**。
**接手的三件（按序）**：
1. **`else if` 链转正**（`A8` 子代理交回时附做法设想）——等它交回，附的做法设想先读再动；
2. **库的 `matmul` VJP 把 `tensor.kernel` 键带到 `matmul_grad`**（原则 **9.6**；判据在 `grad_library.cml`：**库与引擎答同一个数**）；
3. **A8 落地后，smoke 计划里拒绝条目的钉法跟着更新**（现在那几条拒绝的钉法是按"未落地"写的，落地后必须改，否则读数是假的）。
**协调者记账**：`refactor-testpasses` 的冲突已在 `D-1201-011` 之前的车报里报过（`struct_keyed_access.h/.cpp`，责任面在 `dm/` 侧），他换底后推给合并位，**我不重复处理**。`A8` 落地要新的先建读数，与 `smoke` 的钉法更新**同一笔或紧邻两笔**，不能只落代码不改钉法。

## 2026-12-01T04:45+08:00 (a) else-if 链：盒子内查清的落点与式子（尚未落笔）
**否决了两条捷径**：`:op/and` 串联会**提前求值内层 selector**（`else if` 的内层条件只应在外层为假时读）⇒ 语义变化；(C) 把条件搬进体区守卫 ⇒ 改控制流形状。两条都不做。
**机制可用（已核 `file:line`）**：`draft.setInsertRegion(condRegion)` 设在 **draft** 上（`tail_loop.cpp:182`），`Half` 只决定"从哪个函数抄到哪份 draft" ⇒ **把源程序现成的内层 `Join` 连同两臂抄进 `LoopCond` 区，不需要新 API**（`plainBranchHook` → `planBranch` + `buildForwardBranch` 写的就是当轮 insert 区，`split.cpp:2320-2337`）。抄完两臂的**值**要改成布尔：`draft.setRegionResult(armRegion, node)`（`draft.h:1238`）。
**(i) 死路（有据）**：`draft.h:840` 的 `addPortNode(Type*, gc_slot_idx_t dataIndex, …)` **只给运行时槽位号、端口不带初值**；`setPortValue|attachConstant|Literal|literal` 在 `draft.h` **0 命中** ⇒ draft 没有"写常量"的入口，转写层从没塞过常量。`transforms/` 里的布尔全是**算子**（`:op/not` `tail_loop.cpp:201`、`:op/eq_l` `split.cpp:2084`）。
**退路 A（待验）**：`fals = :op/not(:op/eq_l(sel_0, sel_0))`——两个都是已在用的算子，只多两个算子节点、**不带调用点、不搬动内层读**；注释须写明"假由 `sel_0` 与自身相等后取反得出，不新增常量节点"。**先验 `:op/eq_l` 的参数类型接不接受 `bool`**（用一个最小程序验，不在图里试）。
**判据（不变）**：条件区**只决定 `keep` 这个布尔**、不引额外调用点、不把内层读搬到外层之前；`nested_if_recursion.cml` 转正且输出与手算一致；**另加**"真非尾位仍被拒"（`x + run(...)`，贴 `READING_REFUSAL` 原文）与"内层条件若被提前求值会出事"（越界读，或做不到就用可观察的 `var` 计数并写明做不到）两条用例；改过 `.cml` 同笔重录 `ast_hashes`。
**状态**：树 `lane/autodiff-else-if-chain` 仍在 `e34d40b718`、`status` 0 行、**无半成品**。顺序改为：**先做 (b) `matmul` VJP**（枝 `lane/autodiff-matmul-vjp`），再回来照上面落笔 (a)——离截稿还有 2.5 天，**不搁置**。
