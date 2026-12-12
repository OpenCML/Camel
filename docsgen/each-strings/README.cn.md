# `each` 遍历字符串与映射：一处解析、两种重复的对照页

这一页把三样东西摆在一起，都取自同一趟读数（下文的汇总行、PASS 原文与 AST 记录同出这一趟；那之后再落进枝里的改动不回写这一节）：

1. **事实**：`each` 与 `for` 的「一个值按什么元素被走」出自**同一处** —— `Builder::iterableElements`；
2. **对照**：两种重复共用的只有**解析**，诊断各归各，所以它们不会对同一个值说两种话；「接不接受流」**不是**分工 —— EACH 也走流，与 `for` 是同一个消费开场（`loop_frame.h#openStreamConsumption`）；`find`/`race` 同头（`docs/design-principles-log.cn.md` 的待定清单第 27 条）还没走流（见第 2 节与第 5 节）；
3. **读数**：新条目在四个后端的 PASS 原文，以及计划里那条既有的红（`each.race_with_a_function_value_arm_stays_an_each.nvm`）**与本条无关**的论证与原文。

这一页不是设计文档，是**读数页**：每一条断言都跟着它在树里的符号（`path#符号`）或它在构建机上的输出（原样引用）。

## 1. 一处解析

`src/compile/src/gir/builder.h#iterableElements` 把契约写在声明上：

> The elements a repetition takes from `iterable`, whose type is `type`: an array's own elements along its first dimension, or the array a `__iter__` overload answers for a string, a map, a tensor or a value of a named type (design principles 3.10, 5.4, 5.7, 11.1, 11.3). `iterable` is rewritten to the operator's answer where one is called, and `streamed` is set, with the element type returned, when the overload answers with a stream instead of an array. nullptr means nothing answers for this type … **This is the one place both repetitions take their iteration space from, so the spaces they walk cannot drift apart.**

两种重复就各自一处调用：

| 重复 | 调用点 | 原文 |
|---|---|---|
| `each` | `src/compile/src/gir/builder_control.cpp#visitEachNode` | `iterableElements(space, spaceType, gct->eachSpace(), streamed, "gir.each.space")` |
| `for` | `src/compile/src/gir/builder_control.cpp#visitLoopNode` | `iterableElements(sequence, sequenceType, expr, streamed, "gir.loop.iter")` |

它回答什么，按源的类型分（定义在 `src/compile/src/gir/builder_control.cpp#iterableElements`）：

| 源的值 | 轮次拿到的元素 | 谁回答的 |
|---|---|---|
| 任意秩的数组 | 第一维的元素：秩 1 得元素本身，更高秩得少一维的行 | 核心，`ArrayType::firstDimensionElement()`（`builder_control.cpp#firstDimensionElement`）；不走任何模块 —— `builder_control.cpp#iterableElements` 开头的注释写明：让模块参与会把可遍历位置变成 OPER 节点，把常量数组的行数从 `core.loopDomain` 里藏掉 |
| `string` | 码点，一字一个 `string` | 全局模块的 `__iter__` 内核 `:struct/iter_str`，答案 `string[]`（`src/stdlib/std/builtin/modules/globals.cpp#iter_str`） |
| `Map<K, V>` | `(key, value)` 对，**按关键字序** | 集合模块的 `__iter__` 内核 `:coll/map_items`，答案 `(K,V)[]`（`src/stdlib/std/builtin/operators/collection.cpp#map_items`） |
| 张量（数值数组） | 第一维的行 | 数组本身：张量模块的 `tensor:iter` 已随 P4 删除，「数值数组是核心的」（与字符串同段注释，`globals.cpp#iter_str`） |
| 具名类型 | 其模块导出的 `__iter__` 重载 / `func operator for(v: V)` 的答案 | 类型声明记录的模块（`builder_control.cpp#iterableElements` 的具名类型分支：`exports_->exportedOperatorOverloads(module, "__iter__")`） |
| 答案是一段流 `T..` | —— 元素类型返回给调用方，`streamed` 置位 | 同上，取 `StreamType::elemType()`（`builder_control.cpp#iterableElements`） |
| 什么都不答（或类型为空） | `nullptr` | 不在这里报：由调用方用自己的话报（见第 2 节） |

「一处」不是审美：写两遍就是同一件事有两个答案，将来新增一种可遍历类型要教两处；两处一旦分叉，`for x in s` 与 `each for x in s` 会对同一个值给出不同的元素。共用**解析**正是为了它们不可能分叉。

## 2. 对照：共用解析，不共用诊断与策略

| | `for`（LOOP） | `each`（EACH） |
|---|---|---|
| 元素是什么 | `iterableElements` | 同一个 `iterableElements` |
| 区间 `a .. b` | 不建数组：`Range` 的 `operator for` 答 `int..`，一轮拉一个 —— 游标槽由计划给出（`src/stdlib/prelude.cml#Range`；`src/stdlib/std/exec/exec_plan.cpp#cursorSlot`） | 也不建数组：`intervalSpace` 从边界与轮次算元素（`builder_control.cpp#intervalSpace`） |
| 源答一段流 | **接受**：空间类型是流时计划给这个循环一个游标槽，轮次从开出的那一份消费里拉（`src/stdlib/std/exec/exec_plan.cpp#cursorSlot`；`src/stdlib/std/exec/include/camel/execute/loop_frame.h#openOneStreamConsumption`） | **接受**：同一个流空间 —— 空间类型是流时计划同样给 EACH 一个游标槽，`loopBegin` 处的 `openStreamConsumption` 以该槽作 `activation` 开一份消费（`builder_control.cpp#visitEachNode`；`src/stdlib/std/exec/include/camel/execute/loop_frame.h#openStreamConsumption`） |
| 没有元素可取 | `SemanticDiag::LoopSequenceNotIterable`：**来源文本 + 类型**（`builder_control.cpp#visitLoopNode`） | `SemanticDiag::ComprehensionSourceRefused`：**只带类型**（`builder_control.cpp#visitEachNode`） |
| 报告的位置 | 来源表达式 `expr->origin()` | 来源表达式 `gct->eachSpace()->origin()` |

这张表就是「共用解析、各自报错」的全部内容：一个值「按什么元素被走」属于**值的类型**，与「哪一种重复在读它」无关；而「没有元素可取怎么说」属于**重复**，所以 `for` 能说出那个值写在哪、`each` 只说得出类型。两条报告的**文本与位置与共用之前逐字相同**：这一笔只把解析挪进一个函数，诊断 id、提交位置与实参一个没动。

「源答一段流」那一行两列都写「接受」，因为代码就是这样：空间声明类型是流时，计划给这个重复一个游标槽（`src/stdlib/std/exec/exec_plan.cpp#cursorSlot`），`loopBegin` 处的 `openStreamConsumption` 以该槽作 `activation` 开一份消费，轮次从这份消费里拉 —— LOOP 与 EACH 走同一个空间、同一份消费（`src/stdlib/std/exec/include/camel/execute/loop_frame.h#openStreamConsumption`；`builder_control.cpp#visitEachNode`）。`ComprehensionSourceRefused` 讲的是「没有元素可取」，不是「这是流」，所以 number / function 两条负例钉的是前者；用例该钉的是正面行为（下标 = 元素在流里的位置），不是任何一种拒绝。

## 3. 读数：四个后端

`test/plans/feat/consistency/comprehension.plan.toml` 里这一组条目四个后端都声明了，且要求 `backends_agree = ["exit_code", "stdout_normalized", "diagnostics"]`：

| 条目 | 用例 | 钉住的东西 |
|---|---|---|
| `each.over_string` | `each_over_string.cml` | `'h€a'` 的码点：`[hh, €€, aa]`；带条件；`len(c)` 是 1（按码点，不按字节）；字面量 `'ab'` |
| `each.over_map` | `each_over_map.cml` | 按关键字序：写成 `('b',2),('a',1),('c',3)` 打 `[a, b, c]`；对值运算；条件；轮数 |
| `each.forms.four_backends` | `each_forms.cml` | EACH 的既有形态（数组源、省 `do`、两个空间配对、块体）四后端同一输出 |
| `each.err_source_is_a_number` | `err_each_over_number.cml` | `ComprehensionSourceRefused` + `has type 'int'` |
| `each.err_source_is_a_function_value` | `err_each_over_function.cml` | `ComprehensionSourceRefused` + `has no elements to take`（函数值的原诊断句尾） |

读数（`-Backends all`；汇总行与新条目的 PASS 原文原样引用，出处在交回里）：

```
[SUMMARY] total: 218, pass: 217, fail: 1
```

新条目的 PASS 原文：

```
[PASS] each.over_string.nvm  42.41 ms   [PASS] each.over_string.fvm  26.11 ms
[PASS] each.over_string.jit  26.84 ms   [PASS] each.over_string.prl  25.81 ms
[PASS] each.over_map.nvm     26.18 ms   [PASS] each.over_map.fvm     25.59 ms
[PASS] each.over_map.jit     23.46 ms   [PASS] each.over_map.prl     30.78 ms
[PASS] each.forms.four_backends.nvm 28.64 ms   .fvm 26.32 ms   .jit 38.50 ms   .prl 27.52 ms
[PASS] each.err_source_is_a_number.nvm          23.84 ms
[PASS] each.err_source_is_a_function_value.nvm  22.51 ms
```

`BUILD_EXIT=0`；`TREE_STATE=clean` 在 `stage=after-build` 与 `stage=after-plan` 各读到一次。AST 记录是同一笔里的：`test/plans/feat/parse/golden/ast_hashes.txt` 四行（`+4/0`），`-Check ast-hashes` 读到 `exit 0`（0 stale）。

## 4. 那条红：`each.race_with_a_function_value_arm_stays_an_each.nvm`

它就在同一个计划里，且是这一组读数里唯一的红。**它与本条无关**，理由三条，各自可核：

1. **它判的不是遍历空间，是 EACH 的回退决定。** 用例的源是数组字面量：`race for x in [0, 1] do if x == 0 then apply(spin, 1500000) else apply(double, 493)`（`test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml#run`），要判的是图里保留 `EACH[fastest]`、不回退成 `LOOP for-while`。红的三行正是这件事的反面：

```
[INFO] output does not contain 'EACH[fastest]'
[INFO] output contains 'LOOP for-while'
[INFO] output contains 'fallback.reason'
```

2. **对数组源，本条改动的那个函数在第一个分支就返回，逐字是改前的答案。** 旧代码的条件是「不是数组就拒绝」，数组源根本不进那段；新代码对 `TypeCode::Array` 直接走到数组分支的 `return tt::as_ptr<ArrayType>(type)->firstDimensionElement()`（`builder_control.cpp#iterableElements`，返回处即 `builder_control.cpp#firstDimensionElement`），不建算子节点、不加边、不置 `streamed`。本条在 `builder_control.cpp` 的改动只有五处 —— `iterableElements` 自身（`builder_control.cpp#iterableElements`）、`visitEachNode` 两处（拒绝分支与元素类型，`builder_control.cpp#visitEachNode`）、`visitLoopNode` 两处（删掉原来的内联解析、换成对 `iterableElements` 的调用，`builder_control.cpp#visitLoopNode`）—— 没有一处碰 `eachRoundsConflict`，也没有一处碰回退时写下的 `fallback.reason`；回退决定本身不在本条的改动面里。

3. **它在基上就是红的，原文相同。** 最新一张晋级红表里本来就有这一行：

```
consistency.comprehension	each.race_with_a_function_value_arm_stays_an_each.nvm	exit	status=fail
```

红卡表把这条红挂在同一张既有红卡名下，更早一次晋级的记录也是这一对。也就是说它是一条**有名有主**的既有红，不是这一条引入的；本条的读数按「绿 = 没有新红」判，正是拿它与那张表逐名比出来的。

## 5. 这一页不覆盖什么

- **不修那条红**：它在一张既有红卡名下，改它要走那张卡，不在这条活里。
- **不改期望**：两条负例与四后端条目的期望文本都是这一笔钉下的，读数对的就是它们。
- **EACH 走流已实现，`find`/`race` 尚未**：EACH 的流空间与 `for` 是同一个开场（`loop_frame.h#openStreamConsumption`），`builder_control.cpp#visitEachNode` 的拒绝分支如今只剩「源没有元素可取」，钉住它的是 number / function 两条负例，不再兼管流。`find`/`race` 同头（`docs/design-principles-log.cn.md` 第 27 条）还没走流。**不为未实现的形状开条目**：那会把未实现钉成期望。