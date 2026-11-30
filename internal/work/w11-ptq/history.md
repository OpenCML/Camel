# W11 训练后量化：由程序选时机的例子

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。

## 2026-11-30T15:58+08:00 W11 前提实验：**前提不成立**（`lane-editview-a` 交，`lane-editview-commit` 先查）

判据是"跑通并给读数（前提实验的结论）"，结论就是**不成立**，这是一份合格读数。

**原文（`src/stdlib/graph.cml:465-477`，`graph:inline` 的文档注释）**
> Splices the body of the function value `fn` into the region `at` is in and gives the node that holds the body's value. … **`fn` takes no arguments, and only a function value that captures no variable can be expanded.**
> `@fails` fault `InvalidArgument` when **the function value captures variables**, when the node anchors its graph (`at` standing in a chain), when the body cannot be spliced, when `at` is of a published graph, or when the draft is over
> `@example inline(n, func () { 0 })`

⇒ 想用 `inline(at, func () => w)` 把权重传进去、让**程序选量化时机**，与"拒绝捕获变量的函数值"直接冲突 ⇒ **前提不成立**。能与 `inline` 共存的只有两类：**无捕获的零参函数值**，或 **`inline_call(at)`**（"The captures of the callee come with that function value, the same way the parameters do"）。

**宿主位置（查实，非猜测）**：`src/stdlib/graph/txn.cpp:1290 {"inline", inlineKernel}`（内核实现）、`src/stdlib/graph/module.cpp:257 {"inline", false}`（能力条目）、`:302 {"inline", drafts({0})}`（草案参数/效果标注）、`src/kernel/runtime/draft_edit.cpp:42 return "inline";`（名字映射）。**`graph:inline` 没有字面串注册** —— `git grep -rn 'graph:inline' -- src` 零命中是正常的，注册表在 `module.cpp` + `inlineKernel`。

**接着做**：① `lane/w11-ptq`（从尖 `ae852e3c0b` 起、空枝已建）单笔 regress 用例**钉住这个拒绝**（`expect_exit != 0` + stderr 含 `InvalidArgument`，挂 `test/plans/feat/modules/graph_inline.plan.toml`，**不新开页、不放宽禁令**）；② `inline_call(at)` 变体读数：权重作**被调图参数**穿进去，`std::stats` 前后节点/算子数对照，回答"权重能否在调用点定住"。底本：`test/cases/modules/graph_function/inline.cml`，变体照 `inline_call_place.cml`。

## 2026-11-30T19:27+08:00 协调者：阶段

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

