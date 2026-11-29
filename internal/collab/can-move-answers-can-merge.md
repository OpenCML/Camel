# "能不能并"问的是"能不能挪"：一条注释断言了代码没守的规则

车道 `lane/order-bearing-terms`，树 `D:\Projects\Camel-wt\jgir-accesses`，读数时尖端 `f91fa5af5e`。
这一页记的是 **can-move 被借去答 can-merge** 的现场，供将来那笔修复从这里起；**本轮只写、不选**（`opt.cml` 未改一个字）。

## ① 现象：注释写明了规则，判据里没有一项在查它

`src/stdlib/opt.cml:96-98` 的注释原文：

> A pure operator that must run where the program writes it (a rule's value, a `fact`) is not merged
> either: running it is the declaration itself.

而判据 `src/stdlib/opt.cml:99-101` 的 `mergeable_operation(n)` 只问 `may_be_rearranged(n)` 与四道"操作数是值"的闸
（`op_text(n) != ''`、`!is_written_slot(n)`、`!inputs(n)->any<is_written_slot>`、`!with_inputs(n)->any<is_written_slot>`）：
**没有任何一项在问"这个算子的运行是不是它自己的声明"**。

今天注释那句话成立，靠的是**另一条事实的副作用**：`may_be_rearranged` 读
`camel::facts::nodeIsFreelyArrangeable`（`src/kernel/facts/include/camel/facts/arrangeable.h` 的五元组，
填写在 `src/kernel/runtime/facts.cpp:1326` 的 `cannotFault = !record->mayFault()`），
而"必须原地跑"的 15 个算子（`rewrite:{rule,rule_when,rule_generic,fact}`、`transforms:{jvp,transpose,vmap,remat,split,first_with_as_param}`、
`tiles:regions`、`autodiff:{grad,grad_aux,with_grad,with_grad_aux}`）**全部声明 `may_fault = true`**
（仪器 `camel inspect --ops`，25 模块探针，787 算子）⇒ 它们在 `cannotFault` 那一项就被挡掉了，`may_be_recomputed` 根本不需要被问。

**⇒ 一条规则（"运行的算子不并"）靠另一条规则（"不出错"）的副作用成立。** 谁把其中某一个算子的故障声明改成不出错，
它就会在没有任何人复核的情况下进入合并候选集。

## ② 两侧问的不是同一件事（三行原文）

| 侧 | 位置 | 合并候选的判据 |
|---|---|---|
| 库 `opt::cse` | `src/stdlib/opt.cml:99-101` | `kind(n) == NodeKind::Oper && may_be_rearranged(n) && op_text(n) != '' && !is_written_slot(n) && !inputs(n)->any<is_written_slot> && !with_inputs(n)->any<is_written_slot>` |
| C++ `std::cxx::cse` | `src/stdlib/std/cxx/opt/generic/screen.cpp:81-85` | `isPureOperNode` = `node->kind == GCNodeKind::Oper && node->hasPayload() && OperatorTable::instance().mayBeRecomputed(...)` |
| C++ 的读者 | `screen.cpp:142`（`mayFold` 筛）、`:197`（`mayMerge` 筛）、`:274`（合并前逐节点筛） | 三处同一个 `isPureOperNode` |

**库问"能挪"（`may_be_rearranged`，`core.arrangeable` 五项），C++ 问"能重算"（`mayBeRecomputed`，纯 ∧ 可折 ∧ 非宏 ∧ 终止）。**
两侧今天在干净算子上同答（787 个算子里两者都允许的是同一批），所以 `test/plans/feat/opt` 的 C++/库对照看不出差；
在第 ① 节那个角上两侧分叉，见下表。

**并 ⊂ 挪**：库侧的合并还多要"操作数是值、不是被写的槽"（`opt.cml:99-101`）、
`same_operation` 的同类型/同权限/同 tags/同控制区/操作数逐一同节点（`opt.cml:135-137`）、
以及 `is_hit` 的"锚点不并"（`opt.cml:158-162`）。借来的只是核心那一问，但借来的这一问**答的不是同一件事**。

## ③ 结构性成对读数：库少跑一次，C++ 不少跑；程序可见的判据造不出

探针（临时，已删，不入提交）：把 `:op/add_l` 改成"纯 + 不出错 + 不可重算"
（`camel::core::OperatorTable::instance().set(":op/add_l", {.pure = true, .foldable = false});` 接在
`src/stdlib/std/builtin/executors/builtin.cpp` 的 `registerBuiltinOperatorTraits()` 末尾）。
程序（同一条链上两处相同调用，两个值都被读，`sync` 块保证它们有链位）：

```camel
func step(n: int, k: int) => int sync {
    println('a'); let r = n + 1; let s = n + 1
    let t = if k > 0 then r else s
    println('b'); return t
}
```

仪器：`std::jgir`（节点 `label` 含 `add_l` 的个数；`kind == "sync"` 的边数）。两列 = 两次构建，
SUMMARY 都是 `total: 105, pass: 101, fail: 4`（`-Plan test/plans/feat/trans -Tier fast -Jobs 1`）。

| 构建 | 遍 | `add_l` 节点 | `sync` 边 |
|---|---|---|---|
| 干净（`add_l` 可重算） | 无 | 2 | 3 |
| 干净 | `opt::cse`（库） | **1** | 3 |
| 干净 | `std::cxx::cse` | **1** | 3 |
| 探针（`add_l` 不可重算） | 无 | 2 | **5** |
| 探针 | `opt::cse`（库） | **1**（并了） | **4** |
| 探针 | `std::cxx::cse` | **2**（没并） | **5** |

**读法**：在"按链语句的定义必须原地跑"的算子上，**库把它两条语句并成一条（少跑一次、少一个链位，5→4），C++ 不并（2 个节点、5 条边）**。
程序可见的输出三份逐字相同（`std::nvm` 收尾，`cmp -s` 比较：`a` / `b` / `2`）。

**⇒ 程序可见的判据造不出**：要把"少跑一次"变成输出差，需要一个"重复运行可观察"的算子（次数被数出来、被打印出来），
而这样的算子必须写、必须有副作用或必须安装事实 ⇒ 全在 `may_be_rearranged` 之外；B2 那份 787 清单里
可挪面 109 个全部 `accesses` 空、`may_fault=false`，不可重算的 15 个全部 `may_fault=true`。
缺的仪器是**一个带计数器的假算子**——那要给 builtin 加内核，要动三处注册
（executor 表、panic 表、globals 类型解析），属改代码，本轮没造。

## ④ 补法（只写、不选）

1. `src/stdlib/opt.cml:100`：`mergeable_operation` 在 `may_be_rearranged(n)` 之后并上 `may_be_recomputed(n)`
   （与 `screen.cpp:81-85` 对齐；**且比 C++ 更严一档**：C++ 不问可挪，只问可重算）。
   验收读数就是第 ③ 节探针那两行：改后库应变成 **2 节点 / 5 条 sync 边**，与 C++ 相同。
2. `docs/technical/45_graph_module.md:88-89`：现在那句把"删/并/折"写成一个判据的表格行要拆开——
   折（`may_be_recomputed`）、删（可挪 + 不必原地跑）、并（可挪 + 可重算），三者的谓词不同，不能互相代答。

两条都**未选**：决策者还没回 B2 报告里②③两处（`value_only` 加问、`dead_value` 用 `users`），本页只是把 B3 的现场与补法记下来，
让下一个接手的人不必重新量一遍 787 与那张表。

> **核于 `ddb4fb24db`（2026-11-29，只读）：一条已做、一条未做** —— ②（表要拆开）**已做**：`docs/technical/45_graph_module.md:88-90` 已按"能不能挪/并"与"能不能删"各占一行，并写明"删 与 挪/并 不是同一个判据"；①（`mergeable_operation` 并上 `may_be_recomputed`）**仍未做**：`src/stdlib/opt.cml:100` 仍只 `kind(n) == NodeKind::Oper && may_be_rearranged(n) && …`，没有 `may_be_recomputed`。①的验收要跑两侧对照：`-Plan test/plans/feat/opt`（约 5 分钟）。