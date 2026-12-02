# Camel 的尾调用优化（TCO）

**摘要**：哪些 `FUNC` 调用是尾调用，由**执行计划**（`ExecPlan`）一次决定；后端只读这个结论。NodeVM 在当前激活内换图换帧，FastVM 把这样的调用编成 `TAIL` 字节码。本文说明判据、计划里放了什么，以及两个后端怎么用。控制与出口的约定见 [18_sync_control_semantics.md](18_sync_control_semantics.md)，分支在计划里的形态见 [17_graph_rewrite_api_contracts.md](17_graph_rewrite_api_contracts.md) 4.1。

---

## 1. 目的

每个函数体是一张图。若递归通过 `FUNC` 节点调用子图，朴素的做法是嵌套调用：每深入一层分配一帧并加深 C++ 栈，递归很深时有栈溢出与帧池压力的风险。

一次 `FUNC` 调用若是本函数做的最后一件事、它的值就是本函数的返回值，就可以不再嵌套：在当前激活内换成被调图和它的帧，让被调图接棒。尾递归因此只占常数层 C++ 栈。

只有直接调用（`FUNC`）参与。`CALL`（调用函数值）始终走普通调用。

---

## 2. 判据在执行计划里

`ExecPlan`（`kernel/include/camel/runtime/exec_plan.h`，在 `lib/std/exec/exec_plan.cpp` 里建）为每张图算一次：

- **`tailValueRef`**：图的返回值所在的节点，沿转发用的 `GATE` 找到真正算出值的那个节点（`resolveRuntimeTailValueRef`，走 `valueBehindGates`：门放行它的第一条普通输入）。
- **`tailValueIsBranch`**：这个节点是否是一个 `BRCH`（分支本身就是分支的值）。
- **`tailAnchorOk`**：尾值在执行顺序里最后一次出现的位置之后，只剩 `GATE`（`hasOnlyTrivialRuntimeTailSuffixAfter`）。之后还有别的节点，说明调用之后还有事要做，不是尾调。一个 `BRCH` 在顺序里出现两次，取它**合并**的那一次。
- **`directCallTailEligible[i]`**：位置 `i` 上的 `FUNC` 就是尾值，并且 `tailAnchorOk`。
- **`directCallFeedsTailBranch[i]`**：尾值是分支时，一条臂的结果经转发 `GATE`（和嵌套的分支）落在这个 `FUNC` 上，而且这条臂在产生该值之后不再做任何事（`collectRuntimeTailBranchArmValues`，臂内的 `runtimeArmEndsWithValue`）；在分支外面算出的值不算。
- **`tailCalls` / `isTailCall(ref)`**：以上两类 `FUNC`，按节点号排序。
- **`tailBranchValues`**：处在尾位置的分支节点。

一个调用若改写它捕获的变量（`funcWriteMaskOf != 0`），它交回的是结果加新版本的元组，调用方不能把它当成被调图自己的值，所以**永远不是尾调**。

计划只算一次，所有后端用同一条规则。

---

## 3. NodeVM

执行到 `FUNC` 时看 `directCallTailEligible[i]` 或 `directCallFeedsTailBranch[i]`（`lib/std/nvm/nodevm.cpp`）。是尾调、且当前递归深度大于 1 时：

1. 清掉分支状态（`tillPos`、`skipPos`、外围臂）；
2. 被调图不是当前图时，换成被调图和它的计划；
3. 用 `tailCallFrame` 取帧：能复用就复用当前帧，否则按被调图的布局取新帧，实参槽按 `directCallArgSlotsOf(i)` 搬；
4. 回到循环开头，从被调图的第一个位置执行。

入口图自己的激活不是程序的一次调用，入口对 `main` 的调用总是单独要一个激活（于是在 `std::cxx::devirtualize` 之后，直接调用与经函数值的调用算同样多的活动调用），所以深度为 1 时不走这条路。

不是尾调的 `FUNC` 走普通路径：检查递归余量、取新帧、绑定实参、嵌套调用 `call`，再把结果写进节点的槽；改写捕获变量的调用把结果与新版本打包。

---

## 4. FastVM

编译字节码时（`lib/std/fvm/compile.cpp`，开关 `enableTailCallDetection`，默认开）：

- 直接调用：`directCallTailEligible[i]` 为真，就发 `TAIL` 而不是 `FUNC`。
- 尾位置的分支：臂里喂给分支值的 `FUNC` 先按 `FUNC` 发出，臂末尾的 `JUMP` 记在 `joinTargetMap` 里；到分支的**合并**位置回填跳转目标时，若这个分支在 `tailBranchValues` 里，就把跳转前那条 `FUNC` 改成 `TAIL`。

`BRCH` 字节码对应分支的头，`JOIN` 字节码对应合并（[08_fastvm_bytecode_semantics.md](08_fastvm_bytecode_semantics.md) 2.4）。

---

## 5. 已知局限

- 判据看的是执行计划里的顺序，不分析控制流之外的等价；调用之后只要还有非 `GATE` 的节点（哪怕是纯值），就不是尾调。
- 互递归的尾调也走同一条路：被调图不同时换图换帧。
- 回归用例见 `test/cases/para/core/`（`merge_sort.cml` 是性能场景）。
