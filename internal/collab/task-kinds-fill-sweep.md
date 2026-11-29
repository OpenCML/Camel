# 交接：`Fill` 清零（一次扫完，四段说明，尖端才绿）

车道 `lane-kinds-oper`（worktree `D:\Projects\Camel-wt\kinds-oper`，分支 `lane/oper-no-record`）。
基线提交：`8137cc1300`（`feat/opt` 1501/1497/4、`feat/compile` 2763/2744/13、`collections` 143/142/1 全对）。
计数口径：`node scripts/count-graph-readers.mjs src`，基线 `graph=2535 kind=122 addNode=110`
（Fill 具体：`Kind::Fill` 61、`addFillNode` 28）；目标 `addNode` **110 → 0**、`Kind::Fill` **61 → 0**。

## 决议（决策者，本轮）

1. **构造点与读者必须同一个分支里走完**；中间树红可以，**只有尖端要绿**。不拆成"每族一笔可合"。
2. 提交按**四段**（四段说明，不是四笔可合）：
   ① 编译器（`fillNodeOf` + `slots` 重载 + 删 FILL 兜底 + 3 处生产者）；
   ② 14 处生产者机械迁 + 删 `addFillNode` 11 行；
   ③ 61 处 `Kind::Fill` 读者按形状问 + 执行器/转储的 FILL 臂；
   ④ 43 个金标（`test/plans` 18 + `test/cases` 25，含 `golden/*.dot`）。
   每段提交消息写一句"单独这一笔是红的，本枝的尖端才是单位"。
3. 稀疏构造**走 (A) 前端补齐**，不改内核 `__fill_value__`（`with <...slots: int>` 是排列、不是稀疏）：
   常量成员写成显式 DATA 操作数、按目标组件序传满，`with` 一条不写。**不许发明占位值**：
   无法材料化 ⇒ 内部诊断 + `BuildAbortException`（两份语料**未触发**，照实写未触发，不造用例）。
4. 冻结按 `D-1126-96`：`autodiff` 求导引擎与规则表 + C++ 优化遍**冻结**（构造点机械迁、不改语义），
   `transforms` 照常迁。17 个生产者逐条表见报告 #N+3。
5. **布局签名 2 条**（`loop_wait_after_inline.*.refused`）授权重钉，判据三条：
   (a) 规则词一个不许变（`the wait 4 and the 3 nodes it is laid out with stand at 15 again` /
   `after the loop's piece` / `before the LOOP node`）；(b) 只有 id 与 position 变（`56/23 → 54/19`），
   且算式要逐条写成"哪几个节点消失、哪几个新增、净 −2、位置净 −4"，**不许"大致因为"**——探针钉数；
   (c) 改后仍打印同一条拒绝（refused 用例 `[PASS]` = 它拒了）。
6. 金标重做**授权**，但判据是**逐字核对**：每个文件贴 diff 里变化的行，只允许 kind 字样
   （`FILL` → `OPER`）与随之而来的 attrs/边；出现节点数、id、坐标、语义文本的其他变化 ⇒ **停下报**。
   顺序：先小后大、先 plan 后 case、先 dot 后 txt。
7. 回退纪律：**别再整段回退**；每轮交回"改了什么 + 编过一次的读数 + 下一轮边界"。

## 当前进度

- 段 ① 已成型（工作区，未提交）：`Builder::fillNodeOf` 加 `slots` 重载、兜底 FILL 删除、按 URI `:op/fill`
  写节点；`builder_expr.cpp` 复合字面量按 (A) 展开（常量成员成 DATA 操作数）；
  `builder_control.cpp` 循环收集元组改调 `fillNodeOf`。
  读数：`inline.plan` **67/2**（改前 62/7，5 个 SIGABRT 消失）；剩 2 条正是上面第 5 条的 refused。
- 语料读数（段 ① 单独）：`feat/compile` **2498/261/120 signal** —— 证明"读者没跟上"必红，
  所以必须一次扫完（见决议 1）。全表 `D:\Temp\b461\kinds-full-a2.log`。
- 备份：`D:\Temp\b461\wip-fill-call-a2.patch`（段 ① 全文）。

## 下一轮边界

1. 新增 draft 级原语（`GraphDraft::addFillCall(type, tmpl, values)`，写 `:op/fill` OPER 节点，
   模板与值都是普通操作数，无 `with`）——14 处生产者形状一致：
   `addFillNode(type, makeFillPayload(kind, 0..n-1))` + `setNormInputs(node,{template})` +
   `setWithInputs(node,values)` ⇒ 换成一行原语。
2. 删 `addFillNode`（`draft.h`×2、`draft_graph_builder.h`×2、`draft_construct.cpp`×2、
   `draft_graph_builder.cpp`×2、`builder.h` 注释×1）。
3. 61 处 `Kind::Fill` 读者改问形状（`runtime::draftOperationShape` / `shapeOfKind` /
   `constructionKindOf`），含执行器与转储臂。
4. 43 个金标，按决议 6。
5. 三跑逐名（`feat/opt`、`feat/compile`、`collections`）+ 计数前后照贴。