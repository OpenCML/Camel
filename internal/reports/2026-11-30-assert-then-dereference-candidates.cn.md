# `ASSERT` 之后解引用：筛到哪一步、留下哪些站

**这一页只交清单，不动 `src/`。** 判据三条：① `ASSERT` 之后 **1–3 行内确实解引用同一个被守对象**；② 在
`NDEBUG` 下 `ASSERT` 变成 `((void)0)`，**该站点会真的出问题**（不是"少一层校验、后面有人兜住"）；
③ 排除已做的四组、排除 `const` 只读访问。

## 一、筛选过程（107 → 53 → 37）

| 步 | 数 | 做了什么 |
|---|---|---|
| ① 全量 | 360 行 / 92 文件 | `git grep -n 'ASSERT' -- src`（含注释与多行宏，故行数不等于站点数） |
| ② 宽筛 | **107** | 断言后 3 行内出现 `->`、`[`、`reinterpret_cast`、`payloadAs`、`std::get`、`.value(`、`.at(` |
| ③ 紧筛 | **53** | 只留**解引用的是断言里被守的那个标识符**（`x != nullptr` → `x->`／`x[`／`x.get<`），且在同一条语句或紧接的一两行里 |
| ④ 排除①：纯校验/已被兜住 | −5 | `arena.h:284`（`hdr != nullptr` 后只读 `objSize`）、`graph.cpp:512`（`frozen->isInterned`）、`tuple.cpp:133`（`as_ptr<TupleType>` 读 `size`）、`globals.cpp:114/126`（下一行就有 `if (dynamic != nullptr)`） |
| ⑤ 排除②：尺寸/索引类 | −9 | `gct/node.h:253`、`gct/node.h:413`（`index < count` 后取 `items[index]`）、`arena.h:197`（`used+size <= capacity`）、`struct.cpp:1138/1154/1186`（两个 `size()` 相等后按 `size()` 建结果）、`binary.cpp:163`（`isCompact && !isView`）、`pullback.cpp:5016/5019`（迭代器状态，只读） |
| ⑥ 排除③：已做四组 | −0 | 本批 53 条里**没有** `setNodeRegion`/`setBrchJoin`/`setRegionResult`/`regions_[id]` 那四组（那四组已在基上 GUARD） |
| ⑦ 排除④：`const` 只读 | −2 | `camel_pass.cpp:216`（`root->funcType()` 只读）、`tensor.cpp:47`（`source->numel()` 只读，且下一行就是 `throw std::invalid_argument`） |
| **留下** | **37 站 / 15 组** | 见下节 |

**一句话**：107 是"断言附近有解引用"，53 是"解引用的是被守的那个对象"，37 是"在 `NDEBUG` 下会出事且不属于四类排除"。
**37 不是 7**——仓库里没有"11 组"的账，本页就是"剩 N 组"的唯一来源。

## 二、清单（37 站 / 15 组）

风险列的三种值：**静默错**（`NDEBUG` 下读垃圾或写坏状态，没人知道）、**崩**（空指针解引用，`SIGSEGV`）、**不可达**（类型或构造保证，附依据）。
"组"是同一个函数/同一族入口，可合成一笔。

| # | 组 | 站点（文件:行） | 守什么 | 解引用/写表形态 | 风险 |
|---|---|---|---|---|---|
| 1 | `nodeBodyAs` | `runtime/graph.h:1049` | `n != nullptr && n->hasPayload()` | `chunkOf(ref).payload + n->payload` 再 `reinterpret_cast<const Body *>` | **静默错**：无载荷的节点按 Body 读，读到相邻字节 |
| 2 | `Tree::operator<<` | `common/tree.h:63` | `node->parent_ == nullptr` | `node->parent_ = this`；`children_.push_back(node)` | **静默错**：已有父的节点被再挂一次，树成了两处都指它 |
| 3 | `defunctionalize` 的 capture 类型 | `cxx/opt/defun/defunctionalize.cpp:583` | `variant.captures[field] != nullptr` | `ty::Type *taken = variant.captures[field]` → `addOperNode(taken, …)` | **静默错**：空类型进图，之后按错误类型下降 |
| 4 | `exec_plan` 直调目标 | `std/exec/exec_plan.cpp:2289` | `plan->directCallTargetIds[idx] != kInvalidGraphId` | 继续用这个 id 填 `directCallArgSlots` | **静默错**：非法 id 进执行计划 |
| 5 | `initializeNodeStorage` 尾块 | `runtime/draft.cpp:159` | `draftNode->tail != nullptr` | `std::memset(draftNode->tail, 0, capacityBytes)` | 崩 |
| 6 | `initializeNodeStorage` 头 | `runtime/draft.cpp:138` | `draftNode != nullptr` | `draftNode->header.* = …`（七处写） | 崩 |
| 7 | `makeInitFromNode` | `runtime/draft.cpp:116` | `node != nullptr` | `node->header.dataIndex/dataType/kind/runtimeFlags` | 崩 |
| 8 | `resolveDraftNodeDataType` | `runtime/draft.cpp:92` / `:93` | `graph != nullptr` / `sourceNode != nullptr` | `sourceNode->dataType()` | 崩 |
| 9 | `draft_clone` 三处 | `runtime/draft_clone.cpp:65` / `:105` / `:131` / `:174` | `sourceNode`/`node` 非空 | `sourceNode->kind`、`node->dataType` | 崩 |
| 10 | `draft_construct` 三个 setter | `runtime/draft_construct.cpp:559` / `:567` / `:575` | `draftNode != nullptr` | `draftNode->header.dataType/dataIndex/runtimeFlags = …` | 崩 |
| 11 | `draft_inline` 快照/编码 | `runtime/draft_inline.cpp:368` / `:405` / `:757` / `:1238` / `:1280` / `:1281` | `header`/`graph`/`baseGraph`/`function`/`tupleType` 非空 | `header->dataIndex`、`graph->normPorts()`、`baseGraph->mangledName()`、`function->tuple()`、`tupleType->size()` | 崩 |
| 12 | `draft_session` 两处 | `runtime/draft_session.cpp:1395` / `:2316` | `graph != nullptr` / `transaction != nullptr` | `graph->id()`、`transaction->edit()` | 崩 |
| 13 | `DLPack` 导出入口 | `core/array/dlpack.cpp:150` / `:151` / `:152` / `:222` / `:231` / `:234` | `tensor != nullptr`（`:222` 是 `versioned`） | `tensor->isCompact()`、`->dtype()`、`->ensureBlock()`、`->block()`、`versioned->dl_tensor` | 崩（`:150/:231` 一组、`:222` 单独入口） |
| 14 | 解析器/图读 | `parse/ast/base.h:106`、`ast/builder_expr.cpp:1520`、`stdlib/graph/read.cpp:1000` | `opt->type()==Optional`、`pattern->get<IdentRef>()`、`answer != nullptr` | `opt->load()`、`pattern->get<IdentRef>()->text()`、`answer->payloadType()` | 崩 |
| 15 | 其余单点 | `core/data/composite/func.cpp:21`、`std/builtin/operators/mem.cpp:32`、`std/exec/exec_plan.cpp:45`、`std/exec/include/camel/execute/loop_frame.h:411`、`tensor/binary.cpp:158` | `program`+`program->graph(graph)`、`structType` 且 `size()==4`、`node != nullptr`、`value != nullptr`、`array != nullptr` | `program->graph(graph)->funcType()`、`structType->size()`、`node->dataIndex`、`value->set(…)`（**写**）、`array->elemType()` | 崩 |

**可达性**：上表 `#1`–`#4` 是"状态/不变量成立与否"而不是指针非空，**能进到静默错的那一类**；`#5`–`#15` 都是空指针解引用，
在 `NDEBUG` 下的表现是崩（`SIGSEGV`），不是静默错数。**每一条的"可达/不可达"必须在改那一组时用负例证明**，本页不替它下结论；
`#15` 里的 `loop_frame.h:411` 是唯一"断言后**写**"的单点，其余是读。

## 三、最该先改的前 3 条（我的判断）

1. **`runtime/graph.h:1049`（`nodeBodyAs`）——静默错，且这条读的是"节点体"**：`hasPayload()` 不成立时，
   `n->payload` 只是个偏移量，`reinterpret_cast<const Body *>` 会把相邻字节当成 `DraftBrchPayload` / `DraftLoopPayload` 用。
   **最低成本负例**：在 `test::*` 探针里对一个**没有载荷**的节点（例如 `Data` 节点）调一次 `nodeBodyAs`，
   改前输出/行为是"读相邻字节"（打印 `payload` 字段即可看到脏值），改后是具名拒绝。
2. **`common/tree.h:63`（`Tree::operator<<`）——静默错，且修法最便宜**：把同一个 `node_ptr_t` 挂到两个父上，
   改前在 `NDEBUG` 下**静默成功**（`children_` 两份、`parent_` 指向后一个），改后具名拒绝。
   **负例**：同一节点 `<<` 两次（或先挂 A 再挂 B），断言"第二次数到拒绝"。
3. **`defunctionalize.cpp:583`（capture 类型为空）——静默错**：空 `ty::Type *` 进 `addOperNode`，
   之后按 `taken->code()` 之类的类型面下降。**负例**：构造一个 capture 类型未定（`nullptr`）的函数族变体，
   改前是空类型进图（后面某处崩或错值），改后是这一站具名拒绝。

**为什么不是那 11 条空指针**：它们改前改后都是"崩 vs 具名拒绝"，价值是"崩得有名字"，不是"止住静默错数"；
按页里的分类（崩溃 / 静默错 / 只丢诊断），**静默错那一类先改**。

## 四、边界

- 本页**不改 `src/`**、不改断言口径、不加 `known_fail`；探针与负例在开发树里做，**交回前撤净**。
- 改法照 `agents/`：`ASSERT` 保留（不变式文档），**在其后加 `GUARD`**（具名拒绝 + 早返回/抛错），不删断言、不改其语义。
- **一组一笔**，每组一条负例 + 改前/改后读数；确实不可达的**记卡不硬写**。
- 清单与判据的核对命令（可复算）：`git grep -n 'ASSERT' -- src`；本页的 53 条重扫脚本在 `D:\Temp\assert-scan\`（**不进树**）。