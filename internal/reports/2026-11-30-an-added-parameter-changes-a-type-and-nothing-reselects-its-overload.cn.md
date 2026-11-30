# `add_param` 加的那个参数跑起来了，记录里却还是加之前那条重载

**一句话**：**选择器按操作数类型选得对**——写 `i32` 就选 `:op/add_i`，写 `int` 就选 `:op/add_l`；缺的是**改写之后重选**：`add_param` 这条路径上两处真的动图的地方，一处也没有重选，于是图里那个加法的右操作数已经是 `i32` 端口，节点记录却仍是 `:op/add_l`。四个后端都照这条记录跑，**没有一层查**。

判词口径（本页按它写）：**改写者必须重选重载、记录忠实反映选中的重载、单开**。

## 一、现场：它不报错

判词当初描述的是"该报错"——一条按操作数类型判"记录里那条重载不接受这些参数"的检查。本树实测**没有这一层**：全仓 grep、两个二进制、两个远端基线 ref 上都找不到这样一条报文（出处见第八节），跑起来也没有任何一行是拒绝。所以这条缺陷的口径是**它不报**，不是"报错的文案不对"。

实测能拿到的现场三条，**三条都指向同一件事：图与它的记录不符，而没有人查**。

### 现场 1：GIR 里记录与操作数不符

`test::add_param` 编辑之后用 `std::jgir` 打一份图（命令见第四节），`pair` 那张图里：

- 第 399 行起是 `g2n3`，`"kind": "PORT"`、`"outputType": "i32"`、`"parameter": {"index": 2, "kind": "normal"}` —— 这就是加进来的那个参数端口；
- 第 411、413 行是 `g2n4`，`"kind": "OPER"`、`"label": ":op/add_l"`、`"outputType": "int"`；
- 第 326、328 行那条边：`"source": "g2n3"` → `"target": "g2n4"`（`targetIndex` 为 1）。

一句话读法：**这条节点记录说"我是 `int + int` 的加法"，它的右操作数却是 `i32` 端口。**

### 现场 2：四个后端一致地跑在一条错记录上

`std::nvm` / `std::fvm` / `std::jit` / `std::prl` 各跑一次同一条流水线，四次输出逐字相同，末行都是 `[add_param_run] pair=4107`。四条后端读到的是同一条记录：**记录里的重载声明是 `(int, int)` 的加法，实际操作数是 `(int, i32)`**——对任何一条已声明重载都不成立（第二节第 3 条），而四条后端谁都不查。

数为什么看着对：这条 pass 加的参数值固定为 `7`，`7` 的 32 位编码与 64 位编码同值，所以这条错记录在这一档上**碰巧**给出设计的答案。**本页不给"错数"的读数**——要看出编码差异得把值换一档，那是改码，越界；这里能判的是"记录错了、没人查"，不是"某一次输出错了"。

### 现场 3：`commit` 不拒绝

同一条流水线打印 `add_param: run: the commit published it and the program runs`。今天没有一层把"记录里的重载不接受它的操作数"当违规。

## 二、机制（每一步都有读数）

1. **`add_param` 只做一件事：加端口。** `addParamKernel`（`src/stdlib/graph/txn.cpp:368-393`）按 `like` 节点的类型调 `addParameterPort(draft, type)` 拿一个新端口，返回它；它不改声明、不动任何读点、不重选任何算子。
2. **换类型的那一步在改写者手里。** 观察到这次编辑的是测试 pass 的 run 半（`src/stdlib/test/commit_checks.cpp:1904-1924`）：`addParameterPort(calleeDraft, Type::Int32())` → `setFuncType(withOneParameter(...))` → `replaceAllValueUses(calleeDraft.normPorts()[1], port)` → 调用点多接一个 `toSlot<int32_t>(7)` 的常量。于是 `pair` 的 `a * 100 + b` 里，加法右操作数从 `b`（`int`）换成了新端口（`i32`），**那条 OPER 节点的记录不动**。
3. **`(int, i32)` 这个组合，算子表里一条重载都没有。** `src/stdlib/prelude.cml:109-115`：`#op(':op/add_i')` 是 `(x: i32, y: i32) => i32`，`#op(':op/add_l')` 是 `(x: int, y: int) => int`。所以编辑后的图对**任何**一条已声明重载都不成立，而它的记录指着 `add_l`。
4. **记录留着旧的，是有文档说明的行为，不是漏写。** `src/kernel/include/camel/runtime/retype.h` 的注释把它写明：`an OPER keeps the operator it resolved for the old types, unless the caller retargets it`。重选不自动发生——谁改类型，谁改记录。

## 三、第二张小缺陷：日志说 `int`、图里是 `i32`

一句话：**建端口的两处都按 `Type::Int32()` 建，其中一处紧接着打印 `of type 'int'`**——`src/stdlib/test/commit_checks.cpp:1792` 与 `:1908` 建的是 i32 端口，`:1794` 那行打印写的是 `add_param: added port node 2 of type 'int'`。

证据：现场 1 的 GIR 里同一个端口读出 `"outputType": "i32"`，而日志说 `int`。这是"记录与图不符在日志里看不见"的一半原因；它与重选无关，可以单独修。

## 四、最小复现

用例：`test/cases/runtime/add_param/one_parameter_runs.cml`（计划 `test/plans/feat/runtime/add_param.plan.toml:43`，用例名 `runtime.add_param.the_added_parameter_runs`；`--list-cases` 报 `cases: 3`，该用例 `tier` 为 `fast`）。

编辑 + 跑（这条用例今天**是绿的**，`rc=0`，列在这里是因为它就是现场 2 那条流水线）：

```
$ out/latest/bin/camel test/cases/runtime/add_param/one_parameter_runs.cml test::add_param std::nvm
add_param: graph '__root__' declares 0 parameter(s) and holds 0 port node(s)
add_param: added port node 2 of type 'int'; the graph now holds 1 port node(s) and declares 0 parameter(s)
add_param: refused at the commit: Runtime graph '__root__' publishes a signature of another type than the ports it holds (1 violation(s)):
  graph '__root__' declares 0 parameter(s) and holds 1 port node(s): port node 2 (parameter 0) is a parameter its signature does not declare
add_param: port node 2 added and the signature now declares 1 parameter(s)
add_param: the commit published it, and nothing was refused (declared=1)
add_param: run: graph 'pair' declares 2 parameter(s) and holds 2 port node(s)
add_param: run: port node 5 added, the signature declares 3 parameter(s), the call passes 3 argument(s)
add_param: run: the commit published it and the program runs
[add_param_run] pair=4107
rc=0
```

读记录（现场 1 的来源）：

```
$ out/latest/bin/camel test/cases/runtime/add_param/one_parameter_runs.cml test::add_param std::jgir std::nop > /tmp/jgir_addparam.json
$ grep -n '"id": "g2n3"\|"id": "g2n4"\|"label": ":op/add_l"\|"source": "g2n3"\|"target": "g2n4"' /tmp/jgir_addparam.json
326:          "source": "g2n3",
328:          "target": "g2n4",
399:          "id": "g2n3",
411:          "id": "g2n4",
413:          "label": ":op/add_l",
```

四个后端（现场 2）：

```
$ for p in std::nvm std::fvm std::jit std::prl; do \
    out/latest/bin/camel test/cases/runtime/add_param/one_parameter_runs.cml test::add_param $p 2>&1 | tail -1; done
[add_param_run] pair=4107
[add_param_run] pair=4107
[add_param_run] pair=4107
[add_param_run] pair=4107
```

## 五、已排除的对照：选择器本身是对的

同一棵树、同一个 `std::jgir`，**直接写出来**的 i32 加法：

```camel
func take(x: i32, y: i32) => i32 {
    return x + y
}
```

```
$ out/latest/bin/camel /tmp/i32add.cml std::jgir std::nop | grep -n 'add_i\|outputType": "i32"'
264:          "label": ":op/add_i",
266:          "outputType": "i32",
```

而 `pair` 自己的 `a * 100`（`int * int`）在 dump 第 382 行是 `"label": ":op/mul_l"`。

⇒ **按操作数类型选重载这件事是好的**：写 `i32` 就选 `add_i`，写 `int` 就选 `add_l`。缺的是"改写之后没有人重选"，以及"没有一个地方查记录与操作数是否一致"。

## 六、假设（谁该重选）

**假设一句：重选属于改写者——改变某个节点操作数类型的那一处，在 `add_param` 之后、`commit` 之前。**

支撑读数（不是推断）：树上"换掉一个 OPER 节点的算子"这个动作**已经存在**——`GraphDraft::retargetOperNode`（`src/kernel/include/camel/runtime/draft.h:759`，实现在 `src/kernel/runtime/draft_construct.cpp:170-180`），编译侧对应 `DraftGraphBuilder::retargetOperNode`（`src/compile/include/camel/compile/gir/draft_graph_builder.h:215`），后者**已有三处在调**（`builder_control.cpp:4917`、`builder_control.cpp:5284`、`builder_diagnostics.cpp:2289`）；而 `add_param` 这条路径上（`txn.cpp` 的内核、`test/commit_checks.cpp` 的 pass）**两处一处也没调**。`retype.h` 的注释把责任判给调用者（`unless the caller retargets it`）。

**本页不写修法**，也不给修改点：按规矩，这一步由接卡的实现者在读完之后定。

## 七、`add_param` 的落点清单（`git grep -n 'add_param' -- src`，32 处）

分组读法（逐条数过，合计 32）：**注释/文档 13 处、Camel 声明 1 处、模块与算子表注册 3 处、`site` 字符串 1 处、测试 pass 的打印 13 处、pass 名 1 处**；其中只有两处真的动图（内核的 `addParamKernel` 加端口、测试 pass 的 run 半换类型），而那两处都不重选。

| 落点 | 是什么 | 有没有机会重选 |
|---|---|---|
| `src/kernel/include/camel/runtime/draft.h:1620` | 注释：参数是两条陈述，`add_param` 写其中一条 | 无（注释） |
| `src/kernel/runtime/graph_edges.cpp:242` | 注释：端口比声明多的图会被 commit 拒绝 | 无（注释；它只判"多出来的端口"，不判重载） |
| `src/stdlib/graph.cml:120` | 注释：端口是编辑加参数的地方 | 无 |
| `src/stdlib/graph.cml:533` | 注释：块形写在块头里 | 无 |
| `src/stdlib/graph.cml:537` | `@example add_param(n)` | 无 |
| `src/stdlib/graph.cml:538` | **声明** `export func add_param(like: Node) => Node` | 无（只声明） |
| `src/stdlib/graph/module.cpp:260` | 模块表的副作用位 | 无 |
| `src/stdlib/graph/module.cpp:305` | 模块表的 draft 参数位（`drafts({0})`） | 无 |
| `src/stdlib/graph/txn.cpp:359-367` | 内核注释（含设计页指引） | 无 |
| `src/stdlib/graph/txn.cpp:369` | `site = "graph.add_param"` | 无 |
| `src/stdlib/graph/txn.cpp:1294` | 算子表登记 `{"add_param", addParamKernel}` | 无 |
| **`src/stdlib/graph/txn.cpp:368-393`（`addParamKernel`）** | **加端口**：`addParameterPort(draft, type)`，返回新端口 | **没有**——它不改任何读点，也不碰任何 OPER 记录 |
| `src/stdlib/test/commit_checks.cpp:1746` | pass 的注释 | 无 |
| `:1774`、`:1779` | 开头两行打印（无根图的分支、图名与参数/端口计数） | 无 |
| `:1794` | 负半打印 `of type 'int'`（实际建的是 i32） | 无；**第三节那张小缺陷** |
| `:1801`、`:1807` | 负半的"published/refused"打印 | 无 |
| `:1821`、`:1826`、`:1830` | 正半的打印 | 无 |
| `:1895`、`:1900`、`:1925` | run 半的找图与打印 | 无 |
| `:1931`、`:1934` | run 半的"published/refused"打印 | 无 |
| **`src/stdlib/test/commit_checks.cpp:1904-1924`（run 半）** | **换类型**：`addParameterPort(..., Type::Int32())` → `setFuncType` → `replaceAllValueUses(normPorts()[1], port)` → 调用点多一个常量 | **正该在这里，但今天没有**——它就是造出 `(int, i32)` 的那一处 |
| `src/stdlib/test/include/camel/passes/test/commit_checks.h:370`、`:372`、`:392`、`:393` | pass 的注释 | 无 |
| `src/stdlib/test/include/camel/passes/test/commit_checks.h:397` | `kAddParamTestPass = "test:add_param"` | 无（名字） |

## 八、出处（每条读数的命令）

1. 那条报错不在树上：把它的两段特征措辞各做一次全仓 `git grep`（各 0 命中）；两个远端基线 ref 上同样 0（`git grep -n <模式> <ref> -- src`）；`strings out/latest/bin/camel` 与 `strings out/latest/libs/libcamel.so` 里没有这两个片段。
2. 现场 1：`... test::add_param std::jgir std::nop > /tmp/jgir_addparam.json`，`grep -n` 行号见第四节；`g2n3` 块在 `sed -n '395,412p'`，读出 `"outputType": "i32"`。
3. 现场 2：`for p in std::nvm std::fvm std::jit std::prl; do ... done`，四行 `pair=4107`。
4. 对照：`camel /tmp/i32add.cml std::jgir std::nop | grep -n 'add_i'` → 第 264 行 `:op/add_i`（第 266 行 `"outputType": "i32"`）；`pair` 的乘法在 dump 第 382 行 `:op/mul_l`。
5. 重载表：`src/stdlib/prelude.cml:109-115`（`add_i` 与 `add_l` 各一行）。
6. 重选动作存在：`git grep -n 'retarget' -- src` → `draft.h:759`、`draft_construct.cpp:170-180`、`draft_graph_builder.h:215`、`builder_control.cpp:4917`、`builder_control.cpp:5284`、`builder_diagnostics.cpp:2289`。
7. 用例名：`node test/tools/run-tests.mjs --list-cases test/plans/feat/runtime/add_param.plan.toml` → `runtime.add_param/runtime.add_param.the_added_parameter_runs`、`cases: 3`。
8. 这条用例今天不是红的：同一计划 `3/3 pass`（上面的命令各自 `rc=0`）。

## 九、边界

- 本页只读代码、只写这一页；没有改任何 `.cpp`，没有加 `known_fail`，没有动 `ast_hashes.txt`。
- 不写修法、不给修改点；"谁该重选"只到"改写者 / `add_param` 之后、`commit` 之前"这一层。
- 判词的三条（改写者必须重选、记录忠实反映选中的重载、单开）落在第一、二、六节；本页就是"单开"的那一张。