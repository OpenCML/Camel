# 一个控制区域的结果，能不能取它祖先区（含 body 区 0）里的值？

**提给：负责人 / 设计层**（全图共用的契约；`docs/design-principles.cn.md` 的规矩是不由实现决定）

## 一句话

`exitThroughNestedControlRegions`（`src/kernel/runtime/draft_inline.cpp:1439-1469`）今天规定：**答案在某个区域里、而调用落在嵌套区域内 ⇒ 这个调用保持原形，且区域结果必须落在区域内**（落在 `:1453-1457` 的 `here == 0` 分支就直接返回空）。**问：这条要不要放宽成"允许区域结果取祖先区（含 body 区 0）的值"？**

## 这条是怎么被问出来的（不是推测，是读数）

一个真实的内联机会卡在这里。零构建读 `std::jgir` 图（`-RunCamel '<case> std::cxx::fold std::cxx::inline std::jgir std::nop'`）：

- **被调者** `__g_92__$lift3`，签名 `(bool, int) => int`：体只有**两个 PORT、0 条边**，`exit` 是第 2 个形参 ⇒ 它交回的**就是普通形参端口**（不是闭包形参、不是常量、不是 GATE）；
- **调用点** `main` 的 `g1n70`（`region: "g1r82"`，`each_body`），**正是那个区域的 `result`**；入边 `g1n67 →(normal 0) g1n70`、`g1n11 →(normal 1) g1n70` ⇒ 交回的值对应**实参 `g1n11`**（`main` 的 body 区 0 里算出来的 int），**不是** `materializeStaticValue` 造的常量；
- **形参表是通的**：`orderedClonedDirectCallFormalNodes`（`:419-438`）就是 `graph->normPorts()+withPorts()`，`remapFormalNodeToActual` 映射正确，`resolveValueCandidate(g1n11)` 也通过；
- **拦住它的是区域这一层**：`here = controlRegionOf(g1n11) = 0`、`intoControl = g1r82`、`regionWithin(0, g1r82)` 为 false ⇒ `:1453-1457` 的 `here == 0` 分支 ⇒ 空 ⇒ `:1507` decline。

后果：这个调用**结构性不内联**，而它看起来完全可内联（体是恒等转发）。这条链上已经花了 7 次构建才定位到这里，前面三次猜错方向（"缺 access 记录""收窄宽度""closure 形参"）——**这次是被读数钉住的**。

## 三处依据，逐条引原文

1. **可见性规则**（`docs/design/release/internals/graph-model.cn.md:61`）："一个节点可以读它**所在区域及外层区域**里的节点与端口；区域的拥有者只可以读该区域的出口 `result`。" ⇒ **内层读外层是允许的**；没说 `result` 必须来自内层。

2. **区域不变量**（`docs/design/release/internals/commit.cn.md:36`）：对每个活的 `PICK`，要求"第 `1+i` 个普通输入与第 `i` 个臂区域的 `result` 是同一个节点"、"臂里没有节点等待这个 `PICK`"、"一个节点只读与它同一控制区域或包住它的控制区域里的节点"。**没有任何一句要求 `result` 落在本区域内。**

3. **代码侧的同一关**（`src/kernel/runtime/branch_arms.cpp:184-203`，`validateRuntimeBranchArms`）：只比 `arm->result != armValues[1 + k]`，**不检查 `result` 的区域归属**。

⇒ **三处都指向"允许"**。所以这更像"实现比设计更保守"，而不是"设计禁止"。

## 可能允许的代价（为什么不能由实现方顺手决定）

一旦允许，`each_body` 的 `result` 会由区域内的节点变成**外部值**（本例 `g1n11`）。原程序每轮返回同一个外部值，**语义等价**；但读 `regions[].result` 的地方不止一处：

- 提交检查按它比对分支/循环的交回值；
- `1151` 那层"区域进入程序表"的路径也读它（本周已按"结构性不可达"结案，但那层的读取面仍在）；
- 各后端按区域结果组装帧的位置。

⇒ **这是全图共用的契约，不是一个 pass 的私事。** 改它的判据不是"这条例能过"，而是"所有读 `result` 的地方在'结果来自外层'之后仍然成立"。

## 建议的处置（默认，未动实现）

1. **由设计层裁定**：允许 / 不允许，二选一；
2. **允许** ⇒ 改点很小（`here` 是 `intoControl` 的祖先时原样交回该节点），但要同时列出"读 `result` 的全部位置"并逐个核；判据是那个调用能内联、且 `inline` 与 `region` 相关的既有读数一条不变红；
3. **不允许** ⇒ 本条按设计结案，卡面写清"该调用按结构性不内联记账"，**并把这条规则写进设计页**（今天是注释里的一句话，读者只能在代码里发现）；
4. **不论哪种**：`1153` 已交付的那一半（10 次静默失败变具名 decline）与本条无关，不需要回退。

**工作项**：`C-1210-1163`（backlog）。**不是发布阻塞项**：它是"结构性不内联"，不产生红。