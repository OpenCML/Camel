# 分支编辑原语：`builder_control` 收口交接

枝：`lane/kernel-edit-primitive`　当前 tip：`52c74caa55`（已入合并队列的第一笔）
未提交：无（这份文档是唯一新增）。

## 已完成（勿回滚）

- `camel/runtime/branch_draft.h`：`beginBranch(draft[, existingJoin]) -> BranchHandle`（move-only，
  两个结局 `finishBranch` / `discard`，开着析构即 abort 并点名 scope#/file:line/Brch/Join）；
  `addArm(outer)` 建臂区并按臂序登记；`BranchScope` 是栈上的 RAII 糖。
- 已改走原语的调用点：`split.cpp`、`walk.cpp`（2 处）、`pullback.cpp`、`defunctionalize.cpp`、
  `rule_expand.cpp`（`existingJoin` 形状 + 四处退出 `discard`）、`jvp.cpp`（`existingJoin` 形状，
  臂区改由提升那一遍 `addArm` 建）。
- 读数：`addBrchNode|addJoinNode` 24 → 14（剩 `builder_control` 2 行）；`setBrchJoin` 5 → 6（只多原语注释）；
  `feat/trans` 101/105（红名与 `2026-11-28-promotion-89-reds.tsv` 同 4 条）、`feat/opt/defun` 23/23；
  每笔 `BUILD_EXIT=0`、smoke 10/10。

## 要做的一件事：`builder_control.cpp` 的占位对收口

`buildBranch`（`:2163`）里现在手工写：

- `:2169-2170` `addJoinNode(nullptr,nullptr,0)` + `addBrchNode(Int64, join, 0)`；
- `:1027`（`buildArm` 内）`arm->region = draft.addRegion(kind, outerRegion)` —— `kind` 有**三种**：
  `Arm`（分支臂）、`LoopCond`（`:3426`/`:4210`）、`LoopBody`（`:3437`/`:4352`）。**不能一律 `addArm`**；
  且 `arm->region` 在臂体构建期间（`:1024`/`:1030`/`:1039`）就要被读 ⇒ 区必须在 `buildArm` 里先存在。
- `:2395` `setRegionOwner(arm->region, brch, i)`；
- `:2400-2427` 手写 Brch 正文 + `:2428-2436` 手写 Join 正文；
- `:2609` `linkNodes(Norm, brchNode, joinNode)`（在正文写入**之后**才连这条 norm 线）。

### 原语要补的第三个入口（已由测量逼出，非回滚）

`noteArm(region)`：登记一个**已存在**的臂区（写 owner 与该分支的臂号），臂表与臂号计数器与 `addArm`
共用同一个（`recordArm`）；注释写明"区由 `buildArm` 建（`kind` 可能是 `Arm`/`LoopCond`/`LoopBody`），
本入口只登记，不建区"。

### `linkNodes` 测量判词（本轮结论）

`linkNodes`（`src/compile/src/gir/builder_support.h:238-245`）
→ `DraftGraphBuilder::link`（`src/compile/src/gir/draft_graph_builder.cpp:331-335`）
→ `GraphDraft::appendInput` → `appendInputEntry`（`src/kernel/runtime/draft.cpp:1409-1437`）。

`appendInputEntry` **不去重**：它把新输入追加到该 run 的末尾（注释原话 "a run keeps the order it was
written in"），容量不足时重建时 `grown.push_back(inputId)` 也是无条件追加。
⇒ **同一对节点连两次 norm 会变成两条**。所以 `:2609` 不能保留。

## 保守方案（由上面的判词决定）

1. `:2169-2170` → `rt::beginBranch(<GraphDraft>)`，`joinNode`/`brchNode` 取句柄的两个 id
   （注意 `node_handle_t` 与 `gc_node_ref_t` 的类型转换：builder 侧用 `currGraph_->ref(...)` 或
   `static_cast`，先看 `draft_graph_builder.h` 的 `ref`）；
2. `:2394` `linkNodes(With, arm->output, joinNode)` → `branch.setArmResult(region, output)`（finish 一次写 With）；
3. `:2395` `setRegionOwner` → `branch.noteArm(arm->region)`（只对 `armList`，即 `Arm` 区；循环两种不进臂表）；
4. `:2398-2436` 两段手写正文 → `branch.finishBranch(joinType, nodeIdOf(condNode))`；
   `:2414-2416` 的 Brch slot 分配由 `addBrchNode` 负责，不需要再分配；
   ⚠ 注意：手工版本**没有给 Join 分配 value slot**，`finishBranch` 会分配 —— 这是本方案唯一预期的
   结构差异，若 `feat/compile` 出现新红，先查这里；
5. **删掉 `:2609`** 的 norm 连边（finish 已写 `Join.normInputs = {brch}`）；`:2609` 之后到 `:2636`
   return 之间没有读者读 Join 的 norm 输入（`:2615 ssa_.rebind`、`:2618 linkArmEntries`、`:2627` 只用节点句柄）。
6. `draft_session.cpp` 摘掉 `if (!finishedPairs.empty())` 豁免（`git grep finishedPairs` 归零）；
7. 坏路径用例：一条"`begin` 但没 `finish` 就交"的 draft —— 有豁免时假绿、摘掉后拒并点名 graph/Brch/Join。

## 还没验的判据（如实）

- 上面 1-7 全未落地（本轮只做了测量）。
- 未验读数：`addBrchNode|addJoinNode` 14 → 12；`feat/trans` 101/105（同 4 红）；`feat/opt/defun` 23/23；
  `BUILD_EXIT=0`；smoke 10/10；坏路径两行；`git grep finishedPairs` 归零。
- 唯一预期结构差异：Join 是否会因 `finishBranch` 多得到 value slot（见方案第 4 条）。