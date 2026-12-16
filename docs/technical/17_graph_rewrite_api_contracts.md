# Graph 重写 API 关键约束

本文聚焦 **Graph 重写 API**（不是 GIR 概念本身），用于约束 pass/工具代码在改写图时的行为边界与正确性契约。

覆盖对象（名字以代码为准）：

- `RuntimeGraphDraftSession`（`kernel/include/camel/runtime/draft_session.h`）：一次重写事务；
- `GraphDraft`（`kernel/include/camel/runtime/draft.h`）：一张运行时图 `GCGraph` 的可写副本；
- `GraphDraftGroup`（同在 `draft_session.h`）：一组新建的、可以互相引用的图；
- `inlineCallableInDraft` 等改写原语（`kernel/include/camel/runtime/draft_inline.h`）；
- 提交时的校验 `validateRuntimeGraphPayload` / `validateRuntimeBranchArms` / `validateRuntimeGraphCalls`
  （`kernel/runtime/graph_build.h`）。

前端建图用的是另一套对象（`compile/src/gir/` 下的 `Builder` 与 `DraftGraphBuilder`），它最终同样编码成
`GCGraph`，并经过同一组校验（第 4 节）。

---

## 1. 分层职责与边界

### 1.1 `RuntimeGraphDraftSession`（pass 视角）

- 一个会话对应一次事务：`edit(graph)` 取得某张图的 `GraphDraft`（第一次取时从该图解码），`commit()` 统一收口；
- `commit()` 只为**改过的图**编码新版本：图按编号（`GraphId`）引用别的图，别的图换了版本，它不必换。需要新版本的
  有：内容改变了的图、原程序没有的图（特化出的新图）、以及持有静态 `Function` 值的图——函数值指着它被做出时的
  程序，所以持有指向（直接或经调用、函数值间接）出现新版本之图的函数值的图也要重编码。其余的图原样放进新的
  `Program`。被要求编辑而没有改动的草稿（`GraphDraft::mutations() == 0`），以及编码后内容与原图相同的图
  （且不持有函数值），沿用原图；
- 没有任何改写时不要提交：`rewriteReachableGraphs`（`lib/std/cxx/opt/generic/rewrite.cpp`）在改写数为 0 时
  直接返回原来的根图；
- pass 不应绕过会话直接改已编码的 `GCGraph`：它是只读的。

### 1.2 `GraphDraft`（可写域）

- `GraphDraft::decode(graph)` 得到副本；节点用 `gc_node_ref_t` 标识，输入与使用者两个方向由 `GraphDraft`
  一起维护（`appendInput` / `unlinkInput` / `replaceInput` / `set*Inputs` / `replaceAll*Uses` / `eraseNode`）；
- 分支的臂是区域（见 4.1），节点属于哪条臂由它的区域决定；替换节点时新节点要放进旧节点的区域；
- 被调图的引用（`FUNC` 的被调图、静态 `Function` 值）在草稿里仍是 `GCGraph *`，提交时由会话换成重新编码后的图。

### 1.3 `GraphDraftGroup`（新建图）

- `reserve()` 先为每张图取得一个键，键可以写进别的草稿里（`FUNC` 的被调图、静态 `Function` 值）；
- `encode()` 一次编码全组，并把键换成编码后的图。键在编码前不可解引用。

---

## 2. 写操作硬约束

### 2.1 图归属一致

- 边的两端必须是同一个 `GraphDraft` 的节点；禁止跨图直接连边；
- 跨图的值只能经由端口（`PORT`，普通形参、`with` 形参与闭包槽位）进入。

### 2.2 已编码的图不可变

- `GCGraph` 一经编码即只读；任何结构修改都发生在 `GraphDraft` 上，经 `commit()` 得到新图。

### 2.3 依赖与子图登记由提交维护

- 草稿里只需把 `FUNC` 的被调图与静态 `Function` 值写对；`dependencies` / `subGraphs` / `staticGraphRefs` 由
  编码按节点的实际引用重建（`collectDraftDependencyGraphs` / `collectDraftStaticGraphRefs`，
  `kernel/runtime/draft_session.cpp`）；
- 提交后，同一次提交的所有图里不会留下指向旧图的引用。

### 2.4 没有控制输入的 `GATE`

- 改写可能让某个 `GATE` 失去全部控制输入（它等待的分支被剪掉了）。`commit()` 先对闭包里的每张草稿执行
  `dissolveUnorderedGates()`：这样的 `GATE` 只是转发，直接消除；
- 充当臂头或臂尾的 `GATE` 不消除，失去控制输入时改为等待它的 `PICK`。

---

## 3. `inlineCallableInDraft` 契约（当前实现）

**与 `std::cxx::inline` pass 的区分**（阅读本节时请先建立预期）：

- **`inlineCallableInDraft`**：通用的内联原语；只要调用方传入合法的 `FUNC` 节点，就展开它的被调图。
- **`std::cxx::inline`（`InlineRewritePass`）**：按策略（`InlineTargetStrategy`，
  `lib/std/cxx/opt/include/camel/passes/opt/config.h`）选择目标并调用该原语：`std::cxx::small`（Small）、
  `std::cxx::arm`（Arm，分支臂的被调图，不要求小）、`std::cxx::hybrid` / `std::cxx::inline`（Hybrid，
  默认）。对递归的限制、`blockCallsToSccEntryCallees`、大小与增长预算等选择规则见
  [`16_inline_rewrite_algorithm.md`](16_inline_rewrite_algorithm.md) §1.1 与 §6.1，本文不重复。

因此：本节描述的是 **原语的契约**；**不要**把它等同于「整个编译管线会对所有 `FUNC` 调用做内联」。

### 3.1 输入前提

- 目标节点是当前草稿里的 `FUNC`，被调图非空，有入口节点与输出节点；
- 实参个数等于被调图的形参个数（普通形参在前，`with` 形参在后）。

### 3.2 输出契约（`DraftInlineResult`）

- `valueExit`：内联后的值出口；原调用的值使用者改读它；
- `ctrlEntry`：内联体的控制入口（原调用是某条臂的臂头时，臂头迁到这里）；
- `ctrlExit`：内联体的控制完成点（原调用的控制使用者改等它；原调用是臂尾时，臂尾迁到这里）。

### 3.3 入口：调用的控制前驱交给谁

被调图的每个节点在调用方里都必须排在“原调用所排在其后的那些东西”之后：原调用的控制输入（它前面的语句、
它所在臂的 `PICK`）。原调用在哪条臂里由区域决定（`insideBranchArm`，`src/kernel/runtime/draft_inline.cpp`），
不再靠实参把它放进臂里；内联加进来的节点放进它所替换的那个节点的区域。

1. **入口根**：被调图里出口可达、不是值载体（`DATA` / `PORT`）、且输入全是 `DATA` / `PORT` 的节点
   （`collectExecutableEntryRoots`；`SYNC`、`GATE` 也算）。被调图的其余可执行节点都在某个入口根之后。
2. 入口根只有一个时，控制前驱直接接到它上面，它就是 `ctrlEntry`；有多个时新建一个 `SYNC` 接住控制前驱，
   各入口根等待这个 `SYNC`。
3. 被调图没有入口根（函数体只是转发某个形参或常量）时，在值出口上套一个 `GATE` 接住控制前驱
   （值出口本身就是下面第 4 条的形参 `GATE` 时不必再套）。否则结果不等待任何东西：原调用是臂尾时，臂尾
   成了分支外的值，实参在臂里算出的代码就不属于任何臂了。
4. **形参 `GATE`**：原调用有控制前驱时，被调图读到的每个实参都经过一个等待这些前驱（多个入口根时等待
   上面的 `SYNC`）的 `GATE`。就顺序而言它们是冗余的（每个可执行节点都在某个入口根之后）；保留它们是因为
   把图当作值 DAG 读的消费者（ONNX 导出器）把“经过 `GATE` 的常量”理解为“这个值要等分支或前一条语句之后
   才存在”，去掉后它的 4 条拒绝诊断测试失败。形参 `GATE` 不是入口：不要把控制前驱只接到它们上面。

### 3.4 控制完成语义

- 值与控制完成点分离时，新建一个 `GATE`（值输入为值出口，控制输入为控制完成点）并把它同时作为
  `valueExit` 与 `ctrlExit`；
- 校验保证 `GATE` 同时有值输入与控制输入（见第 4 节）。

### 3.5 形参端口上的使用

- 形参 `PORT` 的值使用全部改读实参；
- 形参 `PORT` 上的控制使用也改到实参上，不丢弃。前端只在一处产生这种边：分支捕获了某个形参时，
  `PORT -> PICK`（“被捕获的值在 `PICK` 之前就绪”）。

---

## 4. 验证器约束（提交时必须满足）

结构检查在**所有构建模式**下执行（不是 `ASSERT`），位置是运行时图编码之后：前端编码
（`compile/src/gir/graph_encode.cpp`）、每次 `RuntimeGraphDraftSession::commit()` 与
`GraphDraftGroup::encode()`（`kernel/runtime/draft_session.cpp`）。失败时抛出 `std::runtime_error`；在 pass
内由 pass 驱动（`kernel/execute/pass.cpp`）转为 `RuntimeDiag::PassInternalError`，诊断中给出**pass 名**
（即哪个遍的提交），程序不会开始执行。

`validateRuntimeGraphPayload`（单图，`kernel/runtime/graph.cpp`）：

1. 入口/出口/输出/返回锚点、端口、闭包节点、所有边的节点引用有效；数据槽位在范围内；无残留 `DREF`；
2. 邻接表双向一致（每条输入边在对端的输出表中出现，反之亦然）；
3. `PICK` 的 norm 输入是选择子加每条臂一个结果，个数等于 1 加负载里的臂数；
4. `GATE` 同时有值输入与控制输入；
5. `FUNC` 有被调图，`CALL` 有被调输入；
6. 分支臂不变量（4.1；`validateRuntimeBranchArms`，`kernel/runtime/branch_arms.cpp`）。

`validateRuntimeGraphCalls`（同一次提交的图全部编码之后）：

7. 每个 `FUNC` 的普通实参数与 `with` 实参数等于被调图的端口数。

旧的 `compile/src/gir/` 下的 `validate.cpp`（`assertGraphSealingPreconditions` 等，以 `ASSERT` 实现、没有任何调用点）
已删除（图数据模型迁移第 1 步）；上面的检查取代了它。

测试用的故障注入遍（`lib/test/fault.cpp`）是只供测试的遍：在流水线里写出名字即可用，没有任何环境变量门控，
用来验证破坏结构的图会在提交时被拒绝：`test::drop_call_argument`（条款 7）、`test::leak_branch_arm`
（条款 6）与 `test::arm_loop_regions`（4.1 里循环区域的规则）。

### 4.1 分支臂不变量

**臂是区域。** 一个 `PICK` 的每条臂是图里的一个 `Arm` 区域（`GCRegion`，`owner` 为该 `PICK`，`index` 为臂号）；
臂里的代码就是属于这个区域（或嵌在其中的区域）的节点。`PICK` 的负载只有臂数；它的 norm 输入第 0 条是选择子，
第 `1 + i` 条是第 `i` 条臂的结果，也就是该臂区域的 `result`。`PICK` 自己就是分支的值，没有单独的汇合节点，
也没有臂头、臂尾这样的记录。

**后端怎样执行一个分支。** 四个调度器（NodeVM、FastVM 及其 JIT、Taskflow）和宏求值器都从同一个执行计划出发
（`computeExecutionOrder`，`lib/std/exec/graph_runtime_support.cpp`）：从出口沿三种输入边（norm / with / ctrl）
做后序遍历。遇到 `PICK` 时，先排好选择子与各臂从分支外面读的一切，然后排 `PICK` 的**头**，再**按臂的顺序**把各臂
区域的节点各排成一段连续的区间，最后再排一次 `PICK`，这一次是**尾**，它取被走那条臂的结果。一个 `PICK` 因此在
线性顺序里出现两次，计划里用 `ExecStep` 区分头与尾，`ExecBranch` 记它的臂（`ExecPlan::branchAt`）：每条臂的
入口（区间里**第一个**节点，哪怕它只是臂里的一个常量或端口；头跳到入口后，执行器先跑这个位置上的循环
事件，再跑节点，所以入口必须是区间开头而不是"第一个真正干事的节点"）与末尾，以及放被选中那条臂的帧槽
（`ExecBranch::choiceSlot`，帧的最后几个槽，每个 `PICK` 一个，`GCGraph::branchChoiceSlots()`）。头写下选中的臂并
跳到它的入口，末尾之后跳到尾；其余区间整段跳过。这个顺序只给顺序后端当执行次序用；并行后端按边排。

**不变量**（`validateRuntimeBranchArms`，`kernel/runtime/branch_arms.cpp`，每次提交都检查；只看活节点，即出口沿
输入边可达的节点）。对每个活的 `PICK` `B`：

1. **臂都有区域，且结果一致**：`B` 的每条臂都有一个区域；`B` 的第 `1 + i` 条 norm 输入与第 `i` 条臂区域的 `result`
   是同一个节点。改写只动了一边就在这里被拒绝。
2. **臂里没有节点等待 `B`**：`B` 读各臂的结果，所以臂里的节点不能再等 `B`。
3. **只读一定会执行的节点**：一个节点只读与它同一个控制区域、或包住它的控制区域里的节点；分支内部的值只经由
   `B` 流出（`B` 读各臂的结果）。读另一条臂里的节点，意味着只有那条臂被选中时它才会算过。

**循环的三块区域在循环所在的地方。** 一个 `LOOP` 的条件区域（`LoopCond`）、筛选区域（`LoopFilter`，`if` 子句的
判定）与体区域（`LoopBody`）是它所在区域的子区域：条件与筛选按语法有则建，体总有；循环写在臂里，这些区域就是这条
臂的区域（或臂里更内层区域的子区域）；循环写在另一个循环的条件、筛选或体里，它们就在那个区域里。检查对每个活的
`LOOP` 比较它有的每一块（条件、筛选、体）的 `parentControl` 与循环的 `controlOf`，并要求 `within(part, 循环所在
区域)`（没有一块落在外面）；否则报错，同时给出循环、它所在的区域、哪一块（条件、筛选或体）以及那块区域实际所在的
区域。违反的图没有办法从源码建出（前端在写循环的地方直接建出这些区域），只有用 draft API 手工构造才可能；
`test::arm_loop_regions` 就是这样造一张图并检查提交被拒绝。例：

```
Runtime graph 'then_for' breaks the branch-arm invariant: LOOP 8 is in arm 0 of PICK 3 (region 1) but
its body region 4 is a region of the body (region 0): the condition, the filter and the body of a loop
are regions of where the loop is (see docs/technical/17_graph_rewrite_api_contracts.md, 4.1).
```

**区域由谁维护。** 前端在写臂的地方直接建出臂：臂的每个节点落在这条臂的区域里（`GraphDraft::setInsertRegion`），
臂的结果就是 `PICK` 的 norm 输入（第 `1 + i` 条）；`PICK` 没有指向臂内节点的边，臂里读外面的节点由区域归属说明它们随这条臂才跑。自动微分在原地改写臂区域（`GraphDraft::armRegionOf`），不再把臂提成子图。改写遍
维护区域：新加或改接输入的节点落在其输入中最内层的控制区域里（`GraphDraft::inheritRegion`）；
`rewriteNode` 保留区域；擦除 `PICK`/`LOOP` 时它拥有的区域并入外层（`dissolveRegionsOf`）；一个遍替换节点时，
新节点要放进被替换节点所在的区域（`DraftNodeInit::region`、`setNodeRegion`）。

**违反时的报告。** 一条 `PassInternalError`，说明是哪张图、哪个节点（种类、编号、算子或被调函数名）、属于哪个
`PICK` 的哪条臂；pass 名由诊断的阶段给出。例：

```
Pass 'test::leak_branch_arm' failed with an internal error: Runtime graph 'main' breaks the
branch-arm invariant: OPER 13 (:op/cast) runs in an arm of PICK 5 and waits on it: the branch waits
on its arms (see docs/technical/17_graph_rewrite_api_contracts.md, 4.1).
```

### 4.2 边的不变量（`graph_edges.cpp`）

提交（与建图编码）对每张产出的图检查两件事，随调用检查一起执行，失败是一条带图名与节点编号的运行时错误：

1. **无环**：沿输入（值、`with`、控制）走，回不到自己。消息给出环上的路径。
2. **边上的类型相容**：`COPY`/`GATE` 的类型与输入相容，`CAST` 不是被禁止的转换，`PICK` 的每条臂的结果能放进 `PICK` 的类型，`ACCS` 取出的元素类型相容，调用的实参、结果与被调图的形参、结果相容。**相容**指相等、互为细化（已知形状的张量与同元素类型的无形状张量）、或可互相赋值（`Type::unify`、`assignableFrom`），形参名与字段名不计。算子的结果不与算子的类型解析器比较：节点的类型是解析器结果的细化（形状推断之后）。

新增一类检查时，先让一个测试 pass 在快层上只收集违规（不拒绝），列出已有 pass 的违规，再让它强制。测试：`test/plans/feat/opt/edges.plan.toml`。

### 4.3 提交冲突

一个会话从某个程序开始；提交时上下文的程序可能已被别的提交换成了新的。`conflicts()` 给出会话读过或写过、而在上下文的程序里是另一个版本的图；`commitChecked()` 在非空时抛 `GraphCommitConflict`（调用者用当前程序开新会话重做）。**只有可能替换上下文的程序的会话才有冲突**：它在上下文那一版程序上打开（`mayPublish_`），且它的根图就是那张程序的根图。对一个私有程序打开的会话（导出器绑定后的副本、函数值的程序、子图根）没有可与之比较的版本——两份程序的图 id 并不指同一批版本——所以它的 `conflicts()` 为空，`commitChecked()` 与 `commit()` 相同。普通的 `commit()` **不**失败：过期会话的提交得到一个自己的程序（从它开始时的程序而来，不是上下文的程序）。这是常态：运行中的程序对旧程序的函数值调用 `with_grad`、导出等，在快层里每次运行都有上千次。过期而不冲突的提交目前不并入最新程序（设计 4.3.1 的“在最新快照上替换改过的图”还没有做）。

---

## 5. 对 pass 作者的建议

- 通过 `RuntimeGraphDraftSession` 完成改写，不直接改已编码的图；
- 不要假设“值出口等于控制完成出口”，统一使用 `DraftInlineResult` 的三个字段；
- 删除或替换节点时用 `replaceNode`（`lib/std/cxx/opt/generic/rewrite.h`）：它把被删节点的顺序约束交给使用者，
  ；
- 涉及 `PICK` 时，一个节点属于哪条臂由它的区域决定（`nodeRegion`、`armRegionOf`）；加节点时给对区域，
  提交时的校验会拦住读了另一条臂、或在臂里等待 `PICK` 的节点。

## Caller-selected deletion and boundary checks

`rewrite`, `run` and `saturate` accept `protect_order` and `protect_faults`, both
true by default. These local deletion guards are independent of numeric `strict`.
`protect_order` keeps a computation whose place in the order is the program's -- one that
carries an ordering edge, one something waits on, one whose value is written in place -- and
does not decide whether an external access or a final write to a variable that
outlives the call may be dropped: the region or the exit keeps them, only the graph interface's
dedicated effect-deleting operation removes one, and no `replace` or `graft` does
(design principles 9.7). `protect_faults` is the guard that still selects a deletion, and a
wrapper forwards it explicitly. A disabled fault guard does not disable structural validation or
the effect invariant either. Unknown calls and control-region summaries
are conservative; sharing can make a local refusal unnecessary for actual execution.
The guards do not certify equivalence, movement, duplication, reordering or termination.

`DraftWritings` admits candidates using these guards, transfers named anchors and
waits, and removes permitted unread nodes without an automatic keeper. Remaining
users and synchronization can still demand a computation. Saturation applies the
same admission checks. Extraction chooses from admitted alternatives, preserves
structural roots and live dependencies, and trims undemanded operators; it cannot
retrospectively restore a disabled protection. `Proof` records a derivation under
supplied rules and guards, not a proof of full observational equality.

The generic pipeline always checks ports, entry/exit and effect credentials;
transactions also retain type, handle ownership and region checks. An effect
operator returned to the pipeline must have a value reader, named result or chain
place. Permitted deletion cleans up orphan operators rather than disabling this
admission invariant.

`graph::check_pass_boundary` explicitly selects the existing comparative check
for the graphs before and after a pass and returns `after` when accepted. It compares the enclosing
program snapshots: standard ambient resource/access-mode sets and order of matched
effect sites, as well as ordinary admission. It emits a named context diagnostic on refusal. Although it returns `F!`, catching
the error value does not clear that diagnostic or recover outer execution; this is
a refusing checking stage, not a recoverable predicate.
It does not compare traces, event counts, payloads or faults. Deleting one of two
stdout writes may pass; deleting the only stdout write fails. Generic invocation
and a wrapper omitting this check do not infer preservation from `(f: F) => F!`.
The optimizer's internal `checkPassBoundary` calls retain their selected check.

The support comparison sorts and deduplicates `(standard resource name, access mode)`
from `collectEffects` over every graph, not only the invoked function's reachable body.
The order matcher keys sites by origin, inline copy site and operator URI. It requires
exactly one occurrence of the key before; it takes the first matching occurrence after
and skips subsequent ones. For matched sites sharing an ambient resource, an order
established before must still be established after. Unmatched sites are not compared.
These are the implemented correspondence limits, not a general event bijection.

The credential admission test applies to effect operators with external resources,
ambient access, or non-read access. An operator has a credential if it has a normal
or with user, is the graph exit/output/return, or has a sync predecessor/user or control
input/user. This is a syntactic admission check, not a reachability or trace analysis.
