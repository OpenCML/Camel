# 区域宿主节点原语：`builder_control` 收口交接

枝：`lane/kernel-edit-primitive`　当前 tip：`8cfe9d83d1`（本笔为文档，前一 tip `52c74caa55`）
未提交：无。

> **名字与形状按决策者 `D-1128-254` 第三、四节改过（本笔）。**代码里此刻仍是旧名
> （`BranchScope` / `finishBranch` / `addArm`，即 `52c74caa55` 的状态），改名是另一笔代码改动，
> 不在本笔范围。下文一律用**通用名**描述它该是的样子。

## 这个原语是什么（不再是"只管分支的 scope"）

它是**拥有区域的节点**的一个通用原语：**开始一个节点 → 逐个加区域 → 收尾时按节点种类检查**。

- 名字：`RegionOwner`（区域宿主节点）。不带 branch/arm 字样：分支只是它的一种宿主。
- 三个种类，各自的收尾检查：
  - **BRCH**：臂数（每个臂一个区域、按臂序）与 Join 的类型；
  - **LOOP**：条件区与状态（body/cond 两类区域各自的端口与结果）；
  - **EACH**：体的输入与输出。
- 两个结局：`close`（收尾）与 `discard`（整个 draft 不要了）；没有第三个。句柄 move-only；
  句柄若在开着的时候死掉，abort 并点名 scope 序号、`file:line`、以及它拥有的那个节点。

## 已完成（勿回滚；代码在 `52c74caa55`，仍是旧名）

- `camel/runtime/branch_draft.h`：`begin*`（可带一个"已经存在的节点"）、加区域、`finish`/`discard`、
  栈上的 RAII 糖；`discard` 只用于"拒绝路径放弃整个 draft"。
- 已改走原语的调用点：`split.cpp`、`walk.cpp`（2 处）、`pullback.cpp`、`defunctionalize.cpp`、
  `rule_expand.cpp`（"节点已存在"形状 + 四处退出 `discard`）、`jvp.cpp`（"节点已存在"形状，
  臂区改由提升那一遍建）。
- 读数：`addBrchNode|addJoinNode` 24 → 14（剩 `builder_control` 2 行）；`setBrchJoin` 5 → 6（只多原语注释）；
  `feat/trans` 101/105（红名与 `2026-11-28-promotion-89-reds.tsv` 同 4 条）、`feat/opt/defun` 23/23；
  每笔 `BUILD_EXIT=0`、smoke 10/10。

## 要做的一件事：`builder_control.cpp` 的占位对收口

`buildBranch`（`:2163`）里现在手工写：

- `:2169-2170` `addJoinNode(nullptr,nullptr,0)` + `addBrchNode(Int64, join, 0)`；
- `:1027`（`buildArm` 内）`arm->region = draft.addRegion(kind, outerRegion)` —— `kind` 有**三种**：
  `Arm`、`LoopCond`（`:3426`/`:4210`）、`LoopBody`（`:3437`/`:4352`）；`arm->region` 在臂体构建期间
  （`:1024`/`:1030`/`:1039`）就要被读 ⇒ 区必须在 `buildArm` 里先存在；
- `:2395` `setRegionOwner(arm->region, brch, i)`；
- `:2400-2427` 手写 Brch 正文 + `:2428-2436` 手写 Join 正文；
- `:2609` `linkNodes(Norm, brchNode, joinNode)`（在正文写入**之后**才连这条 norm 线）。

### 加区域有两种形态（`D-1128-254`）：

1. **新建**：原语建区并登记（`addArm(outer)` 那一类）；
2. **登记已有**：调用方已建好区，原语只登记**它原来的 `kind`** 与它在宿主里的序号（臂号/部分号）。

`builder_control.cpp:1027` **不按 `kind == Arm` 分叉**：`LoopCond` / `LoopBody` 的区**也走同一个
登记入口**，**种类原样保留**。分叉只发生在"谁来解释这些区域的语义"（收尾按宿主种类检查），
不发生在"区怎么登记"。

### `linkNodes` 测量判词（已验，勿再量）

`linkNodes`（`builder_support.h:238-245`）→ `DraftGraphBuilder::link`（`draft_graph_builder.cpp:331-335`）
→ `GraphDraft::appendInput` → **`appendInputEntry`（`draft.cpp:1409-1437`）**：**不去重**，无条件
`push_back`（注释原话 "a run keeps the order it was written in"）。
⇒ 同一对节点连两次 norm **会变两条** ⇒ `:2609` 的 norm 连边**必须交给收尾**（收尾写
`Join.normInputs = {brch}`），乐观版（保留 `:2609`）不成立。

## 保守方案（7 步）

1. `:2169-2170` → 开始一个 `BRCH` 宿主（`begin`），两个节点 id 取句柄的（注意 `node_handle_t`
   与 `gc_node_ref_t` 的类型转换：builder 侧用 `currGraph_->ref(...)` 或 `static_cast`）；
2. `:2394` `linkNodes(With, arm->output, joinNode)` → 登记臂结果（收尾一次写 With）；
3. `:2395` `setRegionOwner` → **登记已有区域**（`adopt`，带原 `kind`）；`LoopCond`/`LoopBody` 同入口；
4. `:2398-2436` 两段手写正文 → 收尾（`close(joinType, condition)`）；`BRCH` 检查臂数与 Join 类型；
   ⚠ 手工版本**没有给 Join 分配 value slot**，收尾会分配 —— 这是唯一预期的结构差异，
   若 `feat/compile` 出新红，先查这里；
5. **删掉 `:2609`** 的 norm 连边（收尾已写）；`:2609` 到 `:2636 return` 之间无读者读 Join 的
   norm 输入（`:2615 ssa_.rebind`、`:2618 linkArmEntries`、`:2627` 只用节点句柄）；
6. `draft_session.cpp` 摘掉 `if (!finishedPairs.empty())` 豁免（`git grep finishedPairs` 归零）
   —— **与第 4 步同一笔**；
7. 坏路径用例：一条"开始但没收尾就交"的 draft —— 有豁免时假绿、摘掉后拒并点名 graph/节点 id。

## 还没验的判据（如实）

> **核于 `ddb4fb24db`（2026-11-29，只读）：这一节仍未落地** —— `git grep -n 'finishedPairs' -- src` 仍 2 行（含 `src/kernel/runtime/draft_session.cpp:504` 那条豁免，第 6 步未做）；`addBrchNode`／`addJoinNode` 仍各 7 处、合计 14（页里要的 12 未达到）。其余读数（`feat/trans` 101/105、smoke 10/10、`BUILD_EXIT`、坏路径两行）**未核；要核得跑 `-Plan test/plans/feat/trans` 与 `test/plans/smoke`（约 10 分钟）**。

- 上面 1-7 全未落地（本笔只改文档）。
- 未验读数：`addBrchNode|addJoinNode` 14 → 12；`feat/trans` 101/105（同 4 红）；`feat/opt/defun` 23/23；
  `BUILD_EXIT=0`；smoke 10/10；坏路径两行；`git grep finishedPairs` 归零。
- 代码改名（`BranchScope`/`finishBranch`/`addArm` → 通用名）是**另一笔**，未做。
  **核于 `ddb4fb24db`（2026-11-29，只读）：仍未做** —— 三个名字仍在 `src/`：`BranchScope` 13 处、`finishBranch` 21 处、`addArm` 17 处（`git grep -n` 计数）。