# `each` 一族的实施指南：`each`、`find`、`race` 与推导式

设计见 [`docs/design/repetition/README.cn.md`](../../docs/design/repetition/README.cn.md)，规则见设计原则 3.6、3.10，足迹与冲突判定见 [`docs/design/effects/derived-properties.cn.md`](../../docs/design/effects/derived-properties.cn.md)，前两步见 [`2026-11-28-each-node.cn.md`](2026-11-28-each-node.cn.md)。本页只讲施工，按当前 fsh-dev 树写。

**分支情况**：本机没有 `lane/each-node` 或任何含 each 的分支。但 fsh-dev 树上已经有 `EACH` 节点、两个区域、nvm/fvm/jit 的执行、`--comprehension each|calls` 开关（默认 `calls`），所以下文的"现状"就是这棵树。

## 1. 现状

| 部件 | 现状 | 位置 |
|---|---|---|
| 语法 `each/find/race` | 无。`edit`/`view` 是上下文关键字的现成模板 | `src/parse/src/syntax/parser_expr.cpp:78-84`（模板）、`parseLoop` 1595 |
| 推导式语法 | 数组字面量里 `[e for x in xs if c]`，只有一个迭代空间 | `parser_expr.cpp:1011-1021`、`src/parse/src/ast/builder_data.cpp:52-79` |
| 前端节点 | `NodeKind::EACH`（`Tree::makeEach` 无调用者）与 `COMPREHENSION`，同样的子节点：空间、可选条件 EXEC、体 EXEC；`tag_` 只有 keep 一位；元素名一个 | `src/compile/include/camel/compile/gct/node.h:294-331`、`types.h:80-89`、`src/compile/src/gct/tree.cpp:621` |
| GCT 建造 | `--comprehension each` 时产出 COMPREHENSION，否则落成 `filter`+`map` 两次调用 | `src/compile/src/gct/builder_data.cpp:365-440` |
| GIR 降成 | `EACH` 与 `COMPREHENSION` 都进 `visitEachNode`，**一律成 EACH，没有 LOOP 回落** | `src/compile/src/gir/builder.cpp:938-940`、`builder_control.cpp:2896-3042` |
| 节点字段 | `EachJoin{Position,Keep}`、`spaceForm`，载荷一个字（`reserved1/2` 空着） | `src/kernel/include/camel/runtime/graph.h:406-446`、`draft_construct.cpp:386`、`draft.cpp:2930`、`graph.cpp:3406` |
| 区域 | `GCRegionKind::EachBody/EachCond` | `graph.h:551-552`、`src/kernel/runtime/draft_regions.cpp` |
| 提交检查 | `eachBodyWrite`：EACH 体或条件里**任何**非读访问一律拒，带位置；无"不定先后"声明可言 | `src/kernel/runtime/resources.cpp:2308-2360`，调用 2571 |
| 冲突判定 | `resourceConflict(a,b)` 是节点对的判定；"轮与自身"没有统一入口，`eachBodyWrite` 自己判 | `src/kernel/include/camel/runtime/resources.h:194`、`resources.cpp:1229` |
| 计划 | 共用 `ExecLoop`，`Join{Loop,Position,Keep}`；每轮的开始、测试、结束三个事件 | `src/kernel/include/camel/runtime/exec_plan.h:66-140`、`src/stdlib/std/exec/exec_plan.cpp:296-340` |
| nvm | 按计划事件跑，`Each` 节点自己不执行 | `src/stdlib/std/nvm/nodevm.cpp:811-823`；规则全在 `src/stdlib/std/exec/include/camel/execute/loop_frame.h`（`startEachValue` 184、`joinEachRound` 224、`loopTest` 286、`loopEnd` 393） |
| fvm/jit | fvm 用同一组 `loop_frame.h` 助手，`Each` 在 `compile.cpp:635` 无自己的指令；jit 的 x64 与蹦床调同一批助手 | `src/stdlib/std/fvm/compile.cpp:276-300,635`、`jit/backend/x64/x64_backend.cpp:1593`、`jit/runtime/trampoline.cpp:761` |
| prl | 计划里有循环就抛 `PlanMismatch`，整张图按节点顺序串行跑（所以能跑，不并行） | `src/stdlib/std/prl/taskflow.cpp:917-921,744` |
| cpp | 只认 `Loop`；`Each` 落进 `default`，无翻译 | `src/stdlib/std/cpp/function_emitter.cpp:468-540,1264` |
| 转储 | `std::gir` 的 DOT 标签只有 `EACH`；`std::jgir` 规范形写 `join: keep/position`、`space`；`tns` 文本也写 | `src/stdlib/std/gir/gir_metadata.cpp:156-161,204`、`gir/dot/graphviz.cpp:45`、`gir/json/gir_canonical.cpp:1064-1077`、`std/tns/topo_node_seq.cpp:178-192` |
| 测试 | `opt.each_node`（草稿 API 直接造节点）、`region.effects.each`、`consistency.comprehension` 的 `*.each` 项，`src/stdlib/test/each.cpp` | `test/plans/feat/opt/each_node.plan.toml`、`feat/compile/region_effects_each.plan.toml`、`feat/consistency/comprehension.plan.toml` |
| 库 | `map/filter/reduce/foreach` 是 `:mark/*_arr` 内置；`find/any/all` 在 `array.cml:108-133` 用 `find_index`（`loop`）；`first_of` **不存在**；`unordered_*` 在 `para.cml` | `src/stdlib/prelude.cml:1335-1353`、`array.cml`、`para.cml` |

## 2. 施工项（按依赖排序）

每项一车道日以内。命令里 `camel` 指 CLI；用例放 `test/cases/`，计划加进上表对应的 `.plan.toml`。

### W1 载荷：汇合方式改四种，加"不定先后"位

- **改什么**：`EachJoin` 改为 `Collect=0, Keep=1, First=2, Fastest=3`（`Position` 即 `Collect`，全树 `git grep EachJoin::Position` 改名）。`GCEachRef`/`GCEachBody` 加 `uint8_t unordered`，占 `reserved1` 低字节，载荷仍是 8 字节（`graph.h:419-446`；`static_assert` 保留）。同步 `draft_graph_builder.{h:208,cpp:286}` 的 `addRegionEachNode` 参数、`draft_construct.cpp:390`、`draft.cpp:2940`、`graph.h:971`、`fact_persist.cpp:113`（哈希要含新位）。`graph.cpp:3406` 的 `bytes` 不变。
- **验收**：`opt.each_node` 的 `node_body_and_documents` 照旧绿，另加一项：草稿造 `First`、`unordered=1` 的 EACH，提交后 `std::jgir` 读回同值（编码往返）。

### W2 转储：`EACH[collect]` 与规范形

- **改什么**：`gir_metadata.cpp:161,204` 把标签改成 `EACH[collect|keep|first|fastest]`，`unordered` 时加后缀 `!`（如 `EACH[collect]!`）；`gir_canonical.cpp:1069-1072` 写 `"join"`（四个词）与 `"unordered": true|false`；`topo_node_seq.cpp:185` 同。`graphviz.cpp:45` 不动。两图只差汇合方式或标志时规范形不同，由上面两处自然得到。更新 `consistency.comprehension` 的 golden `comprehension_graph_each.dot`。
- **验收**：`camel --comprehension each test/cases/consistency/comprehension/values.cml std::gir` 的输出含 `EACH[collect]`、`EACH[keep]`；`std::jgir` 含 `"join":"keep"` 且 `"unordered":false`。

### W3 提交检查认声明

- **改什么**：`resources.cpp:2328` 起的 `eachBodyWrite` 读 `graph.eachBodyOf(owner).unordered`（owner 取 `one->owner`）：为 0 时照旧拒；为 1 时不拒"轮与自身"的写，只仍拒"体里读到的自己这一轮之外的 `var`"之类不属于本检查的事（这些由 W6 编译错误挡）。把"轮与自身是否冲突"抽成一个函数 `roundsConflict(program, graph, regionOwner)`，放 `resources.h:194` 旁，`eachBodyWrite` 与 W5 的回落都调它（同一条判定）。"每次访问原子"是运行时性质：nvm/fvm/jit 串行天然成立，prl 靠已有的整行输出保证（`test/cases/para/core/println_whole_lines.cml`），本项不新增机制。
- **验收**：改 `opt.each_node` 的 `body_write_is_refused_with_position`：`unordered=0` 仍出现 `EACH_REFUSED position=1`；新增 `unordered=1` 项输出 `EACH_ACCEPTED`。

### W4 语法：`each`/`find`/`race` 与多迭代空间

- **改什么**：
  - 在 `parseExpr`（`parser_expr.cpp:78-84` 旁）加上下文关键字分支：`atWord(0,"each"|"find"|"race") && peek(1)==TK::KwFor` 才进 `parseEach`，其余仍是普通名字（`xs->find<f>`、`find(r)`、`re.find(...)` 不受影响）。登记进 `scripts/context-keywords.mjs`。
  - 文法：`each for x in xs (, y in ys)* (if c)? (do e)?`。省略 `do` 要求恰一个循环变量，体即该变量；多变量省 `do` 是语法错误。
  - CST 新增 `EachExpr`（`node_kinds.def:95` 旁），AST 新增 `EachExprLoad`（照 `data.h:362` 的 `LoopExprLoad`：names、种类 each/find/race、子节点：各空间、可选条件、体）。数组字面量推导式 `parser_expr.cpp:1011` 也接受 `for x in xs, y in ys`，AST 用同一个载荷（`builder_data.cpp:52` 现在是四子节点，改成与 `EachExprLoad` 一致）。
  - GCT：`COMPREHENSION`/`EACH` 的元素名已是列表（`node.h:309` 取 `names->items[0]`），改为多名、多空间：子节点 = N 个空间、可选条件、体；`eachCondition()` 现在靠 `size()==3` 判（`node.h:319`），改为在 `tag_` 里记空间数与是否有条件。`tag_` 同时记汇合方式（0..3）与"不定先后"（`each/find/race` 写出的为真，推导式为假）。`Tree::makeEach`（无调用者）接上。
  - GIR：`visitEachNode` 对多空间逐个取元素类型，迭代空间都作 Norm 输入（现在 0 号是空间，1、2 号是区间两端，`builder_control.cpp:3002-3010`，多空间要重排并同步 `exec_plan.cpp:296-340` 与 `loop_frame.h` 的取元素），长度不等在 `loopTest` 里报与 `zip` 同文的故障。
- **验收**：见第 3 节 A 组；`camel fmt` 往返不变（`src/tools/format/fmt.cpp` 要认新节点，文法注释同步）。

### W5 推导式回落与 `each` 的形态

- **改什么**：`visitEachNode` 末尾分情况：`EACH` 节点（`each/find/race`）一律建 EACH，写入 `unordered=1`、汇合方式取 `tag_`。`COMPREHENSION`（`isComprehension()`）先建成 EACH 草稿，调 W3 的 `roundsConflict`：无冲突保留 EACH（`unordered=0`）；有冲突则撤销这个节点，改成按下标收集的 `LOOP`（状态是结果数组，每轮 `append`，条件为假的轮不追加；`visitLoopNode` 已有集合状态与 `:struct/append_arr` 路径，`runtime/loop.cpp:517`）。值与故障与 EACH 相同。同时把 `--comprehension` 的默认改为 `each`，删 `calls` 分支与 `builder_data.cpp:417-420,445-` 的 `filter`/`map` 降法（等 W7 以后后端齐了再做，见第 4 节风险 1）。
- **验收**：第 3 节 B 组。

### W6 体里给外面的 `var` 赋值是编译错误

- **改什么**：新增诊断 `EachAssignsOuterVar`（模板：`src/kernel/diagnostics/registry.tsv:687` 的 `ClosureAssignsCapturedName`，同时加 `messages/semantic.cpp`、`examples.tsv`），位置取赋值的 token。`visitEachNode` 在 `buildArm` 后检查体与条件区域写过的外层变量（`builder_control.cpp:3032` 的"attachRegionStatement ... its rounds write"一带，`carriedVersions_` 有记录），非空即报。`each/find/race` 与推导式都适用。
- **验收**：第 3 节 A4。

### W7 汇合方式 First/Fastest 的执行规则（所有后端共用）

- **改什么**：规则只写在 `loop_frame.h` 一处，nvm、fvm、jit 都调它，不为后端各写。`ExecLoop::Join` 加 `First`、`Fastest`（`exec_plan.h:85-97`），`exec_plan.cpp:306` 映射。值槽是 `T?`：`startEachValue` 对这两种先置 `null`（不建数组）；`joinEachRound` 对它们：体值非空即命中，写入值槽并置 `roundSlot=-1` 使下一次 `loopTest` 停。`First` 在串行下就是"第一个命中即停"，命中前的故障沿用现有的故障冒泡（即下标最小者，命中之后的轮根本没跑，故障不报）。`Fastest` 串行实现取下标最小的成功者，**每轮要捕获故障**（出错的轮不算赢）：在 `loopEnd`/事件层把本轮故障记下"最小下标的故障"，全部结束且无命中时抛它。条件区域为假、体值为 `null` 都"不算"。
- **验收**：第 3 节 C、D 组在 `nvm`、`fvm`、`jit` 三个后端输出逐字节相同。

### W8 `find`/`race` 的 GIR 降成

- **改什么**：`visitEachNode` 在 `join` 为 First/Fastest 时：体区域的期望类型设为 `T?`（`ExpectedValueScope`，`builder_control.cpp:2983` 处现为 `nullptr`），体值为 `T` 时用现有可空装入；EACH 的值类型是 `T?` 而不是数组（`builder_control.cpp:2994` 的 `ArrayType::create` 只给 Collect/Keep）。`if` 子句落在 `EachCond`，对 `find` 也是"体之前判断，不成立的轮体不跑"。
- **验收**：第 3 节 C、D 组的类型错误项：体的值既不是 `T` 也不是 `T?`，报与 `return` 同文的类型不符。

### W9 prl：并行调度

- **现状**：已经正确地串行（`PlanMismatch`）。本项拆两步，第二步可晚做。
  1. 不改行为，加用例证明 prl 与 nvm 在 EACH 全族上输出相同。
  2. 去掉 `taskflow.cpp:917` 对 EACH 的拒绝：按相对代价把下标范围切块并发（粒度同 3.6），`Collect/Keep` 全跑；`First` 找到下标 i 后，起点大于 i 的块不再开始，取最小命中；`Fastest` 有一轮成功即取消未开始的块，已开始的丢弃结果。是否并行由 `roundsConflict`（`unordered=0` 时）或声明（`unordered=1` 时各轮本就允许交错）与体足迹决定，同一个判定，不另写。
- **验收**：步骤 1 用 `backends = ["nvm","fvm","jit","prl"]` 的 `backends_agree`；步骤 2 在工作站量，另外 `race` 用例每个后端的输出集合相同。

### W10 cpp：`for` 循环

- **改什么**：`function_emitter.cpp:534` 旁加 `Each` 分支，仿 `lowerLoop`（1264）：按下标走，`Collect` 向结果数组写位置、`Keep` 追加，`First`/`Fastest` 命中即 `break`，`Fastest` 在体外 `try` 捕故障（照 `attempt` 的翻译）。`ownedByLoops`（468-500）把 `Each` 的区域节点也算进去。
- **验收**：第 3 节 A1、B1、C1 经 `std::cpp` 编译运行，输出与 nvm 相同。

### W11 库改写与删除

- **改什么**：`array.cml:108-133`：`find_index` 保持（返回下标）；`find`、`any`、`all` 改用 `find for i in 0 .. len(xs) if pred(xs[i]) do i` 形式（元素本身可能是可空类型，所以按下标找）。新增 `first_of(cs)` = `race for c in cs do c()`（放 `array.cml` 或 `para.cml`）。删 `unordered_foreach`：`para.cml:11-30`、`para/module.cpp`、`std/builtin/executors/builtin.cpp:386-388,877-882`、`builtin_semantics.cpp:26-33,157-235,760-782`、`std/cml/cml.cpp:1720,4349`、`scripts/rule-proofs.mjs:937`、`kernel/include/camel/core/index_semantics.h:383` 的注释、`test/cases/para/core/unordered_foreach_{smoke,timing}.cml` 与 `unordered_reduce_sum.cml`、`benchmarks/pipeline/exclusions.json:78`、`docs/stdlib-reference.md` 与 `docs/diagnostics.md` 的引用（`git grep -n unordered_foreach -- . ':!internal'` 为零）。`:mark/{map,filter,reduce,foreach}_arr`（`prelude.cml:1335-1353`、`builtin.cpp:877-880`、`builtin_semantics.cpp:230-235,760-774`、`showcase/c2-mlp-mnist/phases.py:60`）**只在库的 `map/filter/fold/reduce` 已用推导式、`loop`、递归重写、W5 默认切到 `each` 之后**才删，那是 2026-11-28 计划的第 6 步，不在本页之内。
- **验收**：`git grep -nE 'unordered_(foreach|reduce)' -- . ':!internal'` 零命中；`first_of`、`find`、`any`、`all` 的用例在四后端一致。

## 3. 验收用例

用例沿用现有写法（`func main() sync { ... }`、`println`）。计划项 `args = ["${case}", "${backend}"]`，`backends = ["nvm","fvm","jit","prl"]`；含 `println` 且声明了 `each` 的用例不进"逐字节相同"，改比行集合（`normalizers` 加排序）。

### A 组：`each`

**A1 `test/cases/repetition/each_basic.cml`**
```
func main() sync {
    let xs = [1, 2, 3, 4]
    println(each for x in xs if x > 2 do x * 10)
    println(each for x in xs if x % 2 == 0)
    println(each for x in xs do x + 1)
    println(each for x in [1, 2, 3], y in [10, 20, 30] do x + y)
}
```
期望：
```
[30, 40]
[2, 4]
[2, 3, 4, 5]
[11, 22, 33]
```

**A2 `each_zip_unequal.cml`**：`println(each for x in [1, 2], y in [10] do x + y)`。期望：非零退出，故障与 `zip([1, 2], [10])` 同文（车道照 `zip` 的现有输出抄）。

**A3 `each_shared_write.cml`**（体里写共享资源，声明了不定先后，被接受）
```
func main() sync {
    each for x in [1, 2, 3] do println(x)
}
```
期望：输出三行 `1`、`2`、`3`，行集合一致（顺序后端是 1、2、3），每行完整。无退出码错误。

**A4 `err_each_assigns_outer_var.cml`**（负例）
```
func main() sync {
    var total = 0
    let ys = each for x in [1, 2, 3] do {
        total = total + x
        x
    }
    println(ys, total)
}
```
期望：编译错误 `EachAssignsOuterVar`，位置在 `total = total + x` 所在行与列，非零退出，不运行。

### B 组：推导式与回落

**B1 `comprehension_pure.cml`**：`println([x * x for x in [1, 2, 3, 4] if x > 1])` → `[4, 9, 16]`；`std::gir` 转储含 `EACH[keep]`、不含 `LOOP`。

**B2 `comprehension_prints.cml`**（体有输出，回落）
```
func show(x: int) => int sync {
    println('round ' + string(x))
    return x * 2
}
func main() sync {
    println([show(x) for x in [1, 2, 3]])
}
```
期望（全部后端逐字节相同，因为按下标顺序）：
```
round 1
round 2
round 3
[2, 4, 6]
```
并且 `std::gir` 转储含 `LOOP`、不含 `EACH`。把同一体写成 `each for x in [1, 2, 3] do show(x)`：转储含 `EACH[collect]!`，输出行集合相同。

**B3 `comprehension_outer_var.cml`**：推导式体里给外层 `var` 赋值同样报 `EachAssignsOuterVar`（W6 对推导式也生效）。

### C 组：`find`

**C1 `find_basic.cml`**
```
func main() sync {
    println(find for x in [3, 9, 2, 12] if x > 4)
    println(find for x in [1, 2] if x > 4)
    println(find for x in [3, 9, 12] do if x > 4 then x * 2 else null)
}
```
期望：
```
9
null
18
```

**C2 `find_fault_before_hit.cml`**
```
func main() sync {
    println(find for x in [5, 0] if 10 / x > 1 do x)
    println(find for x in [0, 5] if 10 / x > 1 do x)
}
```
期望：第一行 `5`（命中在下标 0，下标 1 的除零不算，也不会被报）；第二行**不输出**，程序以下标 0 的除零故障终止，非零退出（故障文字照现有整数除零的输出）。四个后端一致。把两行拆成两个用例文件，以免第二行的故障掩盖第一行的读数。

### D 组：`race`

**D1 `race_basic.cml`**
```
func main() sync {
    println(race for x in [1, 2, 3] do if x == 2 then x * 100 else null)
    println(race for x in [0, 4] do 8 / x)
}
```
期望：`200`，`2`（下标 0 的轮出错不算赢；下标 1 成功）。顺序后端取下标最小的成功者，所以这两行在 nvm/fvm/jit 上确定；prl 上只有一个成功者，也确定。

**D2 `race_all_fail.cml`**：`println(race for x in [1, 2, 3] do if x > 9 then x else null)` → `null`。另一个用例 `race_all_fault.cml`：`race for x in [0, 0] do 8 / x` → 非零退出，报下标 0 的故障。

**D3 `err_race_body_type.cml`**（负例）：`race for x in [1, 2] do 'a'` 与 `T?` 位置不符（若 `race` 的元素类型由体决定，则此例改为：体一部分分支是 `int` 一部分是 `string`，报分支类型不符）。

### 转储与库

**E1** `std::jgir` 规范形：`each for x in [1,2] do x` 的 EACH 节点含 `"join":"collect"`、`"unordered":true`；推导式 `[x for x in [1,2]]` 含 `"unordered":false`；二者规范形不同。

**E2 `find_any_all.cml`**：`[3, 9, 2]->find<func (x) { x > 4 }>` → `9`；`any` → `true`；`all` → `false`；`[]->all` → `true`；`first_of([func () => 1, func () => 2])` → `1`。

## 4. 风险与待问

1. **默认值切换**：`calls` 是现在唯一在 prl、cpp 上无差别可用的路径；`--comprehension each` 默认化要等 W10 与 W9-1，否则 cpp 翻译对推导式回归。W5 先不删 `calls`。
2. **回落的时机**：W5 需要"建成 EACH 后撤销再建 LOOP"。草稿是否有可靠的检查点与回滚（`GraphDraft::eraseNode` 会拆区域，`draft.h`）没确认；退路是在建区域前用 GCT 与算子声明做一次保守的静态足迹判定，但那又是第二份判定，违背"一条判定"。需先确认回滚能力。
3. **足迹在建图时是否可得**：`roundsConflict` 读 `NodeAccessTable`（`resources.cpp` 的 `FootprintWalk`）要一个已提交的 `Program`，而回落发生在建图时。可能需要对草稿算足迹，或把回落推迟到提交之后的一步。
4. **`Fastest` 的故障捕获**：循环事件层现在没有"捕获本轮故障后继续"的路径，`attempt` 是算子级。W7 在 `loop_frame.h` 加的捕获要和 GC 安全点、栈保护（`taskflow.cpp:219`）一起查。
5. **`T?` 值槽**：`First/Fastest` 的值槽类型是可空，`startEachValue`/`joinEachRound` 现在假定数组；可空值的槽表示（`null` 的 `slot_t`）要照可空类型的现有读写。
6. **多空间的端口顺序**：区间两端是 EACH 的 1、2 号 Norm 输入（`builder_control.cpp:3002`、`exec_plan.cpp:334`），多空间与区间混用需要重定顺序，建议多空间只支持数组，区间与多空间同写时先转数组。
7. **`find` 作关键字的歧义**：`find for` 才触发，但 `find` 作为变量名后接 `for` 的写法在今天的文法里不存在，应无碰撞；`race`、`each` 作普通名字照旧可用。
8. **"原子"**：设计要求每次访问原子，prl 已保证整行输出，其他资源（`Ref` 的 `set`）是否原子没查；先读后写丢更新是设计所接受的。
9. **`reduce` 的 `unordered_reduce`**：`para.cml:34-37` 还有它，设计页没给它的替身（`reduce` 二分递归是另一个计划）。W11 先只删 `unordered_foreach`，`unordered_reduce` 留到 `reduce` 重写时一并删。
10. **自动求导**：`pullback.cpp:1949` 注明梯度不穿过 EACH；`First/Fastest` 按设计梯度为零，`Collect/Keep` 的反向是第 8 步，不在本页。

## 5. 决策者补充（2026-11-29）

- **推导式落 `EACH` 还是 `LOOP`，在建图时决定，不靠回滚**：先把体建成一个尚未挂上的区域，用建图侧的足迹（`Builder::footprintOf`）问"各轮是否冲突"，再决定把这个区域挂到 `EACH` 还是挂到按下标收集的 `LOOP` 上。区域由"拥有区域的节点"那个通用编辑原语建造，挂到哪一种节点上是同一个操作，所以不需要先建 `EACH` 再撤销。冲突判定只有一条规则，建图侧与冻结图侧各读各的表示（`resource_semantics.h` 里已经写明两种遍历"表示不同、规则相同"）；W3 抽出的那个判定要同时服务这两侧。
- **`:mark/*_arr` 的范围按本页**：本页只删 `unordered_foreach`；`:mark/{map,filter,reduce,foreach}_arr` 与 `unordered_reduce` 在 2026-11-28 计划第 6 步（库改用 Camel 写、`reduce` 重写）时一起删。
- **篇幅不删**：施工项与验收用例是给车道照做的，长一点无妨；用例里故障的原文由车道按真实输出补。
