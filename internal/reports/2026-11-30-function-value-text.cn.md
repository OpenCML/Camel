# 函数值在文本那一侧：`std::jgir` 的结构字段，和打印器的可读拒绝

- 时间：2026-11-30
- 车道：`lane/funcvalue-text`（基 `origin/integration @ be974ffb58`）
- 缘起：决策者 `D-1130-007` ②；上一页 `internal/questions/2026-11-29-what-is-the-text-of-a-function-value.cn.md` 把三处标为"未修"：`print.cpp`、`variant.cpp`、`std::jgir`
- 判词（本页按它写）：**函数值不是数据；把它塞进 Variant 就等于丢类型。**

## 1. 一句话

一个函数值在文档里**不再是一段人读文本**：`std::jgir` 把它写成 `"function": {"graph": …, "tupleSlots": …}` 字段，`label` 回到节点种类 `DATA`；而这台打印机遇到"类型写着 Function、值却是 tagged value"的槽时，**说一句话并且不再 abort**。

## 2. 改前（两半，各自是独立读数）

**(a) JSON 里是拼进去的人读文本。** `camel <prog> std::jgir std::nop`，程序是一个顶层函数值加一次调用：

```
[jgir top_level_fn] exit 0, stdout 8886 bytes, lines 384
[jgir top_level_fn] text-of-a-function | "label": "Function(graph=main, tupleSlots=1)",
[jgir top_level_fn] text-of-a-function | "label": "Function(graph=__g_61__, tupleSlots=0)",
```

这句话来自 `printSlot` → `printScalar` → `Function::print`，经 `formatStaticDataValue` 被**当成节点的 label** 拼进 JSON（`src/stdlib/std/gir/gir_metadata.cpp#formatStaticDataValue`）。DOT 的 label 用它没问题——那是给人看的；机器文档用它，等于让"人读文本"冒充字段。

**(b) 同一个值送进打印器，进程 abort。** `test/cases/opt/defun/stream_pull.cml`，`std::opt` 之后：

```
[jgir stream_pull] exit -6, stdout 0 bytes, lines 0
[jgir stream_pull] stderr |
[jgir stream_pull] stderr | Camel Invariant Violation:
[jgir stream_pull] stderr |     Location   : ../src/kernel/core/rtdata/variant.cpp(33)
```

`std::opt` 把一个函数值写进了**类型写着 Function** 的槽，槽里却是 tagged value（Variant）：`printScalar` 按"GC 追踪的值"把类型交给对象的 `print`，`Variant::print` 第一句 `enumTypeOf(type)` 读到 type code 不是 enum，守卫直接 abort（`src/kernel/core/rtdata/variant.cpp#enumTypeOf`）。这就是判词说的那件事：函数值被塞进 Variant，类型当场丢了，打印机再问它"你叫什么"就没有答案。

## 3. 改了什么（两处）

**(1) `src/stdlib/std/gir/json/gir.cpp`：函数值成字段，label 不再拼文本。** 节点循环里，静态槽类型是 `TypeCode::Function` 的 `DATA` 节点：

- `label` 写 `"DATA"`（节点种类），不写值文本；
- 新增 `"function"` 字段：认得函数值时写 `{"graph": <图 id>, "tupleSlots": <闭包槽数>}`，并把同一个图 id 留在 `"callee"`（旧读者不断）；
- 只对**函数值**读图身份：读取之前先 `typeid(*object) == typeid(::Function)`，tagged value 不会被当成函数值读（旧代码那条 `fromSlot<::Function *>` 是无条件的）。

**(2) `src/kernel/core/rtdata/print.cpp#printScalar`：可读拒绝，不 abort。** 标量打印器在分派给对象的 `print` 之前，若类型是 `TypeCode::Function` 且槽里是 tagged value，写一句可读的话就返回：

```
<function value: no text, the slot holds a tagged value where its type says function>
```

真实函数值仍走自己的 `Function::print`（`Function(graph=…, tupleSlots=…)`）——**`println(func)` 的行为这一轮没有改**，见第 8 节。

## 4. 改前/改后：`std::jgir` 输出的对照（形态变化最容易看不出的地方）

金样 `test/plans/feat/modules/golden/rename_identity.env.jgir.json` 由 `-UpdateGolden` 重录，逐行对照只有这一处形态变化：

```diff
       {
         "callee": "g1",
+        "function": {
+          "graph": "g1",
+          "tupleSlots": 0
+        },
         "id": "g0n0",
         "kind": "DATA",
-        "label": "Function(graph=main, tupleSlots=0)",
+        "label": "DATA",
         "origin": "<ORIGIN>",
         "outputType": "() => string uses var console, env",
```

改后同一个程序的五条读数（`std::jgir std::nop`，`funcvalue_text.py jgir`）：

```
[jgir top_level_fn]     exit 0, 9006 bytes, parses as JSON
  {"callee": "g2", "function": {"graph": "g2", "tupleSlots": 1}, "id": "g0n0", "kind": "DATA", "label": "DATA"}
  {"callee": "g1", "function": {"graph": "g1", "tupleSlots": 0}, "id": "g0n1", "kind": "DATA", "label": "DATA"}
[jgir returned_closure] exit 0, 10069 bytes, parses as JSON
  {"callee": "g3", "function": {"graph": "g3", "tupleSlots": 1}, "id": "g2n0", "kind": "DATA", "label": "DATA"}
[jgir param_closure]    exit 0, 10135 bytes, parses as JSON
  {"callee": "g3", "function": {"graph": "g3", "tupleSlots": 0}, "id": "g1n0", "kind": "DATA", "label": "DATA"}
[jgir println_fn]       exit 0, 7066 bytes, parses as JSON
[jgir stream_pull]      exit 0, 125023 bytes, lines 5109, parses as JSON      # 改前 exit -6
```

`stream_pull` 那一行是硬对照：同一个程序、同一条 pass 链，改前 `-6`（abort），改后 `0` 且 JSON 可解析。

## 5. 改后：打印器的拒绝（`std::gir` 的 DOT label 里读到的原文）

`stream_pull` 在 `std::opt` 之后、`std::gir std::nop`：

```
[refuse stream_pull std::opt std::gir std::nop] exit 0
N62 [label="FnValue___g_64___1::__g_64__(<function value: no text, the slot holds a tagged value where its type says function>, 0)", type="DATA", origin=11321, span="31:11-36:5", srcfile="…/out/latest/stdlib/stream.cml", value_type="FnValue___g_64___1"];
```

同一条 pass 链换成 `std::jgir std::nop` 也是 `exit 0`。这句拒绝说的是事实：外层是一个 Variant（`FnValue___g_64___1`），它的载荷字段类型是 Function，槽里那个值又是个 tagged value——一层层的类型都在，值不在。

## 6. 语句侧没变（这是刻意的）

五条小程序的直接运行（`funcvalue_text.py print`）：

```
[print top_level_fn]     exit 0, stdout '3'
[print returned_closure] exit 0, stdout '11'
[print param_closure]    exit 0, stdout '6'
[print println_fn]       exit 0, stdout 'Function(graph=__g_61__, tupleSlots=0)'
[print stream_pull]      exit 0, stdout 'pull 6'
```

`println_fn` 打印函数值**仍然给它身份文本**：`println(f)` 今天本来就不 abort，abort 的是"塞进 Variant/类型对不上"的那条路。把它也改成拒绝，会同时改掉 `std::gir`/`std::rgir`/`std::agir` 的 label（`internal/exemplars/*/expected/*.agir.dot` 与教程图都写着 `Function(graph=…)`），那是语言的可见行为——见第 8 节，留给负责人裁定。

## 7. 计划读数（逐名，`-Jobs 2`，binary `2026-11-30T00:32:58+08:00`）

| 计划 | 读数 |
|---|---|
| `test/plans/feat/trans` | 107 / 107 |
| `test/plans/feat/consistency` | 1203 / 1203 |
| `test/plans/feat/modules` | 2104：2096 pass、0 fail、4 skip、4 known（重录前是 2 fail = 两份 jgir 金样，见下） |
| `test/plans/feat/compile` | 2791：2785 pass、3 fail（3 条 known）、3 skip |
| `test/plans/smoke` | 10 / 10 |
| `test/plans/feat/opt` | 1503：1501 pass、2 fail = `camel_passes.fold_fault.by_cpp` 与 `algebra_rules.divergence.by_cpp`，两份 `std::jgir` 快照里的 `Function(graph=main, tupleSlots=0)`——同一处形态变化，重录后应 1503/1503（本页基 `be974ffb58` 是 1503 条；负责人的 1504 含 `lane/oper-shape-guard` 后来加的第 4 条） |
| `test/plans/feat/opt/effects_kept.plan.toml` | 165：164 pass、1 fail（`pass_written.inventory.nvm`，改前改后同一条） |

**改这次碰到的 jgir 快照一共四份**（都是"标签里写着人读文本"的同一种形状变化，不是断言放宽）：`feat/modules` 的 `rename_identity.env.jgir.json` / `rename_identity.process.jgir.json`、`feat/opt` 的 `camel_passes.fold_fault.jgir` / `algebra_rules.divergence.cpp.jgir`。DOT 那类快照（`smoke` 的 `gir.dot`、`feat/trans` 的 `boundaries.agir.dot`、`feat/consistency` 的一整排 `*_graph.dot`）**没有动**：`std::gir`/`std::agir` 走 `formatStaticDataValue`，那里仍然写图身份，所以它们保持绿。

`feat/modules` 那两条红是谁：`rename.env_graph_identity` / `rename.process_graph_identity`，金样是 `std::jgir` 的整份快照，形态变了就得重录——不是放宽断言，快照如实记录了新形态（第 4 节 diff）。重录用 `-UpdateGolden -Plan test/plans/feat/modules/rename_identity.plan.toml`，宿主退出 0，`checks: 1 run, 0 failed`。

**桥接检查**：`node scripts/check-doc-links.mjs --citations` rc 0（1289/1289 符号引用、2763 路径引用）；`node scripts/coverage-table.mjs --check` rc 0。`check-doc-links` 在基线上原本是红的——`test/plans/feat/modules/rename_identity.plan.toml` 里一句 `…gir.cpp:257` 的行号引用，改成符号引用 `…gir.cpp#accesses`（一行注释，不动断言）。

## 8. 列给负责人的一条：`println(func)` 该不该有输出

**现状**（这一轮不改）：真实的函数值打印出 `Function(graph=<图名>, tupleSlots=<n>)`；函数值被塞进 Variant/类型对不上的槽，打印出上面那句可读拒绝。

**要裁的是第一种**：

- **该有输出**：保留现在的身份文本（也要写进 `docs/language` 的打印规则，`Function(graph=…)` 就成了语言的一部分）；
- **不该有输出**（按沙箱前定的"未裁前按拒绝"）：`println(func)` 打拒绝——那么 `std::gir`/`std::rgir`/`std::agir` 的 label 需要另走一条不做拒绝的路径，否则 `internal/exemplars/*/expected/*.agir.dot`、`docs/tutorial/images/01_hello.{dot,svg}` 都要跟着重录；这是可见行为的变化，不是实现细节。

我这一轮**只修了会 abort 的那条路**（决策者点名"硬缺陷"的那条），第一种留着等裁定；两句都不选，等于让"函数值有文本"继续只靠 DOT 一处先例。

## 9. 还没做的两件

1. **Variant 载荷里的函数值，在 `std::jgir` 的 `label` 里仍是一段文本**（第 5 节那句拒绝文本就是它）：那个节点的静态类型是 Variant（`FnValue___g_64___1`），不是 Function，所以"函数值成字段"那一支够不到它。它不再 abort，但也不是结构化字段——要把 Variant 载荷的类型树走一遍才知道里面有没有函数值。
2. **A3**（判据 A3、`lane/a3-opt-order @ 5e4c38c068`）：`var` 参数上补 `valueKeys` 的那个补丁**不够**——六条最小程序（body 自造 `var` 数组、`var` 数组参数读写、`var` 标量参数、两条递归）在**补丁之前就全绿**，A3 的 pair 落在 `loop` 里的 `if` 分支、两次访问在不同 region，缺的是跨 region 的 GATE 输入那一层。下一步按负责人的话回到那条车道。

## 10. 交回

- 分支 `lane/funcvalue-text`，提交：`print.cpp` 的可读拒绝、`gir.cpp` 的结构字段、`rename_identity` 的两份金样重录、`check-doc-links` 的一行符号引用、`coverage-table.json` 重生成、本页、探针（`test/cases/probe/funcvalue_text.py` 与 `test/plans/probe/funcvalue_text.plan.toml`）。
- **不要**把"函数值有文本"当成结论引这条分支：只有"不会 abort"和"JSON 里是字段"这两条被证明了。
