# 模块环境表：函数值不绑 `Program` 的那张表

状态：设计稿，施工顺序见 §6。只写设计，不动代码；实现仍要等验收那一条（`internal/work/release-0-3-0/item.toml` 的"函数值不再绑定 `Program`"一行）放行。它的前置——语义层那一半（提交发布进上下文的"当前运行程序"、提交间比较并交换与合并）——已删（见 §1.1 与 §6.1）。

## 0. 一句话

`Program` 今天对函数值只办三件事：用它把 `GraphId` 换成自己的图、用它回答"这个名字是哪张图"、让它在程序换代时把函数值就地改一遍。第一件由"函数值直接持有自己的图"取代，第三件是语义层残留（冻结前删）。剩下的第二件——名字到图的绑定——**只取决于模块自己的导出**，与装载进哪个程序无关，所以它能按模块拆出来、做成不可变、在函数值之间结构共享：那就是环境表。

所以"按模块一张的环境表"与"函数值不绑 `Program`"是同一张表的两句话，不是两件事。

## 1. 初心

### 1.1 今天的样子

- **函数值 = `{Program*, 图, 闭包}`（当前树；早先的改动已把 `{GraphId}` 换成图）**。`Function` 的图目标是 `GraphFunctionTarget{program, graph, envTable}`（`src/kernel/include/camel/core/rtdata/func.h#Function`），`Function::graph()` 直接返回 `target_->graph.graph`（`src/kernel/core/rtdata/func.cpp#Function::graph`）；`program` 成员和 `envTable` 的 Program 回退还在。目标只剩 `{图, 捕获, 表}`，`Program` 成员在 S5/S6 删。
- **`Program` 仍是"`GraphId` → 该图当前版本"的表**：遍历不修改它，换表的入口是整表赋值（`adoptMissing` 已随语义层删）；它仍是流水线在遍之间传的东西、上下文里装着的那一个；**函数值找自己的图已经不走它，但按名字、按值引用（`refs_` 仍是 `GraphId`）与 `calleeOf` 仍走它**（当前树；`src/kernel/include/camel/runtime/program.h#Program`）。
- **名字按程序一份**。`ProgramExports` 的注释写明"一个程序一张导出表；同一个模块可以同时参与几个程序"，量词落在**程序**上（`src/kernel/include/camel/core/module/module.h#ProgramExports`）；运行期这套表今天是 `Program::envTables_`/`Program::envTableOfGraph`，还不是函数值的东西。
- **程序换代时函数值仍会被就地重绑**。提交交出新程序（`src/kernel/runtime/draft_session.cpp#runCommit`），并在新程序的图上跑 `rebindProgramFunctionValues`（`src/kernel/runtime/program.cpp` 的 walker），把静态槽里的函数值重指到新图；旧程序/旧函数值仍执行旧图。`Function::rebind` 的调用点还有 `src/stdlib/graph/txn.cpp`、`src/stdlib/rewrite/module.cpp`、`src/stdlib/std/exec/pass_call_operator.cpp`，`rebuildCommittedEnvTables`（`draft_session.cpp#RuntimeGraphDraftSession::rebuildCommittedEnvTables`）在 Program 上换表。目标/S2–S5：提交产出带新表的新函数值，旧值不变，`Function::rebind` 与 `rebindProgramFunctionValues` 一并删除。

### 1.2 为什么换（三笔代价，都是模块缓存先撞上的）

1. **装载即换号**。把一个单位装进另一个程序，编码器给它的每张图重新分配 `GraphId`：`encodeProgram` 按 `freshIds` 调 `encodeToRuntimeProgram`（`src/compile/src/module_source.cpp#encodeProgram`），编码时 `prepared.runtimeId = freshIds_ ? freshIds_->allocate() : graph->graphId()`（`src/compile/src/gir/graph_encode.cpp#prepareGraph`）。模块缓存已经定下"单位产出里只存本单位 `localId` 与他单位的模块键，不存程序号"（`internal/work/module-cache/history.md` 的装载清单），而函数值绑程序等于把"装一次、换一次号"写进了值的定义里。
2. **不可变的值被改**。`retargetFunctions` 这类改写说明"值"会随程序换代被就地改指针。原则 2.3 说图与程序都是不可变的值；修改只能交出**新**值（原则 9.12 的提交），不能改手里的旧值。
3. **名字表的作用域错了**。名字到图的绑定只取决于模块自己的导出与它导入的接口（原则 2.1：模块顶层只有声明、导入不执行任何代码；module-cache README：一个库的编译结果被几个导入方共用，没有可观察的差别）。按程序一份，等于把"装载进哪个程序"当成了名字语义的一部分——可它只是一个装载事实。

### 1.3 目标（原则原话，不另立）

- 原则 2.3：**一个函数值 = 它的图 + 捕获的值 + 一张环境表**，环境表把它按名字引用的顶层名字各绑到一张图，在函数值之间结构共享，通常一个模块一张；图没有另设的编号身份。
- 核心抽象 第 2 节：`GraphId` 不再是核心概念；调用解析在链接时做一次、热路径上是直接地址，解析结果放在执行计划里，而执行计划是"程序版本（图连同它的环境表）"上的事实。
- 本页把这两句写成可施工的形状：表里有什么、谁写谁读、怎么共享、与 `GraphId`/`Program` 那一半什么关系、怎么证明做到了。

## 2. `Program` 今天办的四件事，逐项去向

| # | 今天 | 今天的符号 | 目标里由谁办 |
|---|---|---|---|
| 1 | `GraphId` → 图（函数值找自己的图、读引用表、`calleeOf`） | `Program::graph`、`Function::graph`、`Program::calleeOf` | 函数值直接持有图（图是值，身份就是它自己）；**当前树：图已直接持有；`refs_` 仍 `GraphId`、按名字与 `calleeOf` 仍走 Program** |
| 2 | 名字 → 图（模块导出、导入叫什么） | `ProgramExports`、`Entity`、`definitionGraph` | **环境表**（本页）；**当前树：运行期表仍在 `Program::envTables_`** |
| 3 | 程序级派生数据与缓存键（执行计划、事实、`specializations`） | `Program::version`、`Program::specializations`、`ExecPlan` | 按"图内容 + 表项"的版本；执行计划挂在值上（**S6 做**） |
| 4 | 程序作为可变槽：装上、换掉、比较并交换、吸收、GC 根 | `Context::installRuntimeProgram`、`Context::installRuntimeProgramIfCurrent`、`Context::currentRuntimeProgram`、`Program::adoptMissing`、`retargetFunctions`、`Context::settleRuntimeGraphs` | **删**（语义层那一半：**前五项已为 0**；`settleRuntimeGraphs` 作为图空间根仍在，S4 换成函数值根） |

读法：#1 由"持有"取代；#3 的键换成值身份，不再靠程序对象；#4 整体消失；#2 没有别的东西能接——**它就是环境表**。

所以"函数值不绑 `Program`"不是"再另找一个容器装名字"，而是"函数值只带 #2，别的都不带"。这就是同一张表的意思。

## 3. 构成

### 3.1 表里有什么

- **键**：模块 + 限定名 + 重载签名；泛型实例再加类型实参与常量实参（`docs/design/release/graph-model/model.cn.md` 第 2.1 节、原则 10.3 的实例键）。这是原则 2.2"两种引用"里**按名字**那一种的全部范围：只收模块里声明的顶层函数及其泛型实例。按值引用的（lambda、变换的产物、运行时造出来的图）不进表，持有者直接持有图（核心抽象 第 2 节）。
- **值**：一张函数图——顶层函数或它的泛型实例。
- **不收**：模块的顶层 `let`、类型、标签、算子组、泛型模板、builder。顶层 `let` 是程序顶层图上的节点，函数用到它时是一个捕获端口，绑定到"模块 + 名字"，由调用者用自己同一绑定的捕获端口（或顶层图上的那个节点）接上，沿调用链一路传到程序的顶层（`docs/design/release/graph-model/model.cn.md` 第 2.3、2.4 节）；它不经环境表。其余几样是编译期实体，不是运行期的"名字到图"（见 D6）。

### 3.2 谁写

- **模块编译一次**：产出图 + 接口（module-cache README 的"单位的产出"：函数图、泛型实例、导出签名与函数体模板）。今天这一步就在写 `ProgramExports`（`Entity` 一侧），目标只是写进模块自己的表、而不是程序的表。
- **装载**：把他单位引用按"模块键 + `localId`"链接成本程序能解析的项。今天这一步行的是"重新编码 + `freshIds` 换号"；有表之后它退化成一件事：**取那一方模块的表**——同一进程里已有一份就直接共享，没有就从缓存装载造一份。
- **提交（原则 9.12）**：只换被改的那一项，得到新表；旧表与持有旧表的人不受影响。

### 3.3 谁读

- **链接**：调用解析一次，结果（直接地址）写进执行计划（原则 10.5）。
- **图里的名字引用**：`FUNC` 节点上按名字引用的被调，由持有这张图的函数值的表回答（原则 2.2）；按值引用的调用本来就是指针。
- **事实**：记录"读过哪个表的哪一项"，换绑时只失效读过它的（核心抽象 第 2 节、第 4 节）。
- **调试器、诊断、`std::cml`**：名字路径与出处。

今天读 `ProgramExports` 的正是这四类读者，所以这是一次"换实现、不换读者"的迁移。

### 3.4 怎么共享

- 表是不可变值。一个模块一张（"通常"两字留给 D2、D3 的例外），所有持有该模块函数图的函数值共用同一张；一个模块的表不必内联它导入模块的表，按名字查到再取。
- 换代：换一项 → 造新表，旧表照旧有效（原则 9.12；核心抽象 第 2 节"`edit d from f` 交出带新表的新值，持有 `f` 的人不受影响"）。
- 结构共享的形式是实现选择（D2），但判据先定死：换一项的代价不随表的大小线性增长；同一个模块的表在两个程序里"是同一张"要可观察——同一指针，或同一内容指纹，取决于 D1。

## 4. 与 `GraphId`/`Program` 语义层那一半的关系

验收那一条把"没有单独的程序层"分成两半（`internal/work/release-0-3-0/item.toml` 的原话）：

- **语义层那一半，冻结前删**：今天提交把结果"发布"进上下文的当前程序，并在提交之间比较并交换、rebase、合并冲突——`Context::installRuntimeProgram`、`installRuntimeProgramIfCurrent`、`currentRuntimeProgram`、`Program::adoptMissing`、`retargetFunctions`。这是**另一行**（`internal/work/release-0-3-0/item.toml` 那一行原话："语义层的那一半……不属这一行"），不在本页。**当前树核对：这五个名字在 `src` 已为 0，语义层那一半已完成；留着的 `Context::settleRuntimeGraphs` 是图空间根，不属这一半，S4 换掉。**
- **实现层那一半，定版后做**（本页）：函数值不再绑 `Program`、不靠 `GraphId` 找图，直接持有图加环境表。

三条界线：

1. **不依赖**。环境表与执行计划缓存都不需要"上下文里装着一个当前程序"。本页的判据里不得出现 `installRuntimeProgram` 一族——那时它已经删了。
2. **顺序**。语义层先删（冻结前），本页实现后做（定版后）。本页可以在前一半之前写，但不能把前一半当基础。
3. **已订正，不另登记**。`docs/design/graph-store/README.cn.md` §4.4 已按核心抽象写成"函数值持（图，捕获的值，环境表）"，其余按值（设计原则 2.2），调用在链接时解析一次、直接地址写进执行计划（设计原则 10.5）；本页不再登记订正。

## 5. 待定（每条给出今天的两条路，不拍板）

**D1 表项的值绑什么。** 绑"图的值"（内容身份，跨进程可比较），还是绑"图的指针 + 版本号"（进程内便宜）？跨运行缓存要内容身份，进程内执行计划缓存要指针稳定。两件都要时谁做哪一层，未定。

**D2 结构共享的形式。** 持久化映射（HAMT／不可变有序表），还是"父表 + 覆盖项"的链？前者换项 O(log n)、可两程序真共享；后者实现小、换代零拷贝，但查表要沿链。

**D3 泛型实例归谁（已定）。** 实例归请求它的编译单位产出，装载时按键（模板 + 类型实参与常量实参）合并成一份，所以表里一个实例名只绑一张图，不论几个单位请求过它（`docs/design/release/graph-model/model.cn.md` 第 2.2 节、原则 10.3）。

**D4 模块顶层值的形态（已定）。** 顶层 `let` 不进表（3.1）。每个单位交出自己的顶层段，装载时按导入顺序拼成程序的顶层图；函数图经捕获端口按"模块 + 名字"拿到它（`docs/design/release/graph-model/model.cn.md` 第 2.3、2.4 节）。改一个模块只换它自己的顶层段与函数图，别的单位的产出不重编。

**D5 键的编码与"尚未解析"。** 原则 10.1 把加载分成两个阶段（先收集所有模块的声明，再建函数体），模块可以互相导入。表在第一阶段就能建齐（名字与接口到齐），还是必须等到第二阶段？表里能否有"待链接"的槽？"模块导入自己是允许的，没有效果"也要在表里落成不重复的一项。

**D6 编译期实体表与运行期表的边界。** `Entity` 里装的不只是图：泛型模板、装饰过的重载、算子组、标签、类型都在里面（`src/kernel/include/camel/core/module/module.h#Entity`）。环境表只放"名字 → 图"，其余留在哪里（编译期接口一侧、缓存文件一侧），要不要显式引入"模块接口"层，未定。

**D7 表的生命周期与 GC（已定）。** 图版本由 GC 管理（核心抽象 第 2 节；graph-store §4.2）。表跟函数值走，并在图空间里被追踪：函数值 → 图与环境表，环境表 → 各项的图，图 → 按值持有的图与常量池里的函数值；根是流水线/会话/执行中的函数值；标记清除，不用引用计数，环可收（`storage.cn.md` §7，见 §6 S4）。表的具体布局与写屏障触点是实现选择，但“谁追踪它”已定，不再是待定项。

**D8 函数值布局。** `Function` 在 rtdata 堆里，多一个表指针（或内联几个表项）会改小对象布局与写屏障的触点；是否需要"值头 + 表指针"的统一形状。

**D9 `GraphId` 的去留边界。** 进程内身份就是值本身（原则 2.3），但事实键、诊断出处（`DebugMap` 的图出处）、`NodeId` 跨版本稳定仍要某种编号。`GraphId` 是彻底退出，还是只在单位内部与缓存文件里留作 `localId`？

**D10 提交换项的所有者。** 原则说"沿持有链往上造新值，到按名字引用的那层为止"。那一层是"持有图的函数值"还是"模块的表"？换一项时哪些函数值要造新值、哪些只是查表，未定。

**D11 运行时造出来的图。** `std::opt` 的特化、autodiff 的梯度图今天走 `Program` 的卫星机制（`Program::makeSatellite`，以及"在图之上另建一个程序"的注释）。目标里这些是普通的值（不进表），但"遍把 `main` 变成另一个函数值"时它们怎么挂在同一根上、执行计划怎么复用，未定。

**D12 执行计划的归属与键。** 核心抽象说执行计划是"程序版本（图连同它的环境表）"上的事实。谁持有它——函数值、表、还是图？两张表共享同一张图时，计划共享一份还是各一份？

## 6. 迁移与验收：施工顺序

（按已定的目标形状重排；基准是当前 integration 尖。下面“已做”按当前代码核对；旧文行号仅用于对照。）

### 6.1 先核对：哪些已经做掉

- **函数值直接持图：已做一半。** 早先的改动把函数值从 `{Program*, GraphId}` 改成直接持图；`Function::graph()` 现在返回 `target_->graph.graph`，没有 `graphId_`（`func.h` 的 `GraphFunctionTarget`）。旧 §1.1 第一条、旧 §6 S1 的前半句（“直接持有图”）已成立；**Program 成员和 `Function::rebind` 还在**，后半句还不成立。
- **函数值上已经有表的位置：字段有了，权威还没有。** `Function` 的图目标带 `EnvTable*`，`Function::envTable()` 先读它、再回退到 `target_->graph.program->envTableOfGraph(...)`（`func.cpp#Function::envTable`）；按名字解析的生产路径仍走 `Program::calleeOfName`/`calleeOf` 与 `Program::envTables_`。目标“表跟函数值走”因此差“把字段变成唯一来源”，但这一步要连提交与创建函数值的路径一起改。
- **按名字直接调用：路径已存在。** 早先的改动让直接调用按名字经环境表解析；表已经有“键 + `GCGraph*`”形状（`env_table.h` 的 `EnvEntry`），但表集合挂在 `Program` 上，由 `Program::envTableOfGraph` 按图取；提交后用 `rebindCommittedEnvTables` 换表。目标只需要把这套表从“程序的表集合”改成“函数值持有的表”。
- **草稿引用与 made 记录：记录已随图值走，Program 只剩提交级标志。** 早先的改动让 draft 的引用解析到图值、让 made 记录按图值记在 `graph.h#GCGraph::madeByPass` 上（提交与收养写 `recordMadeByPass`，会话的 `draft_session.h#RuntimeGraphDraftSession::madeGraphs` 报本次提交造的图）；`Program` 只保留 `hasMadeRecord`/`recordMadeCommit` 这个“这次提交是否在能记的位置”的标志（S5/S6 再处理）。
- **语义层那一半（旧 S0）：已删。** `installRuntimeProgram`、`installRuntimeProgramIfCurrent`、`currentRuntimeProgram`、`Program::adoptMissing`、`retargetFunctions` 在当前树上都是 0 个名字；`Context` 上已没有 runtimeProgram 一族。留下的 `Context::settleRuntimeGraphs` 是图空间根的旧入口（`context.cpp#Context::settleRuntimeGraphs`），属于 S4 要换掉的 GC 根，不是“当前程序”那一半。旧 §4 第 78 行列的名字因此是已完成项，不是待办。
- **编译期盒装函数值（`FunctionData`）是另一笔独立清理。** 它只有测试/转换用途，没有生产调用者；1b 的两条 case 共 5 条 boxed 检查/expect。它不改变函数值/表的形状，不并入下面的步骤。
- **读数（供估工，不是判据；当前树，FunctionData 删除另计）：** `GraphId` 在 `src/` 133 个文件、1031 处；`Program` 在 `src/kernel/` 107 个文件、1173 处；`function/fn/func/callee/value->program()` 在 `src/` 56 行、58 次。旧 §6 的 117/832/90 是更早的读数，不要拿它当判据。

已经定下四件，下面按它们写，不再另问：① 环境表跟函数值走，提交**不复制** caller 图，`1b.rebind_direct_call` 期望不变，“提交时落成图上的边”作废；② 整程序操作从函数值本身来，程序就是 `main` 这个函数值，从它的图与环境表走可达闭包，`adoptProgram`、`GraphDraftGroup`、`TxnState`、`build*Graph` 收函数值，遍的产物也是函数值，made 记录移出 Program；③ 续命用追踪不用计数，图和环境表在图空间、标记清除、函数值为根，`graphHold` 计数退场；④ `equals` = 同图、捕获相等、且环境表对这张图用到的名字绑得相同（同图配两张表 = 两个程序版本）。

### 6.2 施工顺序

原则不变：每一步都能单独合入、单独回退；每条新判据在旧树上必须先红。旧 S0 已做，以下从 S1 起。

**S1（已做一半；剩下的部分独立合入）函数值直接持图，删掉编译期盒装形式。**
- 已做：`Function::graph()` 直接返回图值；`GraphFunctionTarget` 里没有 `GraphId`。
- 剩余删除：编译期 `FunctionData`（`data/composite/func.h/.cpp`、`conv.cpp` 的 `TypeCode::Function` 分支、`envtable` 1b 的 5 条 boxed 检查与 expect）；`Function::rebind` 不在这里删，它要等 S5 提交改为造新值后与 walker 一起删。
- 判据：`git grep -n FunctionData` 在代码中为 0（只剩不相关注释）；`envtable` 计划 7/7；`Function::graph()` 直接返回图；`git grep -n -e 'program_->graph' -e 'program()->graph' -- src` 为空（函数值取自己的图这一半）。类型/计数读数另记，不替代行为测试。

**S2 图引用改成图值，删 `GraphId` 的按图取法。**
- 现在：图的 `refs_` 是 `GraphId*`（`graph.h#GCGraph::refs_`），`refs()` 返回 `GraphId` 区间；`Function::rebind` 靠 `(program, graphId)` 改值；`txn` 的 `Handle` 存 `(program, GraphId)`。图之间没有按值的图指针。
- 改/删：按名字项仍留名字、仍由表回答；按值项改成图值并由图持有；`GCGraph::refs()`/引用表不再存 `GraphId`；`ruleOf`、`graphIsRecursive`、`txn::Handle` 的调用点改用图值；提交对按值引用构造新版本、对按名字引用保留原图（S3 后才完全由表回答）；旧值不改。`Function::rebind` 与 `rebindProgramFunctionValues`/`rebindFunctionValuesInSlot` 这一套“按 program 把值重新指到同 id 的新图”**不在 S2 删**：S2 仍要借它给新程序的静态槽定位新图；等 S5 把函数值改成“图 + 表”、提交直接造新值之后，**`Program*` 从函数值里去掉、按编号取图的调用方归零之后，`rebindProgramFunctionValues` 这次重绑一并删除**，`Function::rebind` 同时删除。
- 判据（计数）：`git grep -n -e 'GraphId \*refs_' -e 'std::span<const GraphId> refs' -- src/kernel/include/camel/runtime/graph.h` 0；规则/读/事务三处 `program->graph(` 0；`git grep -n 'GraphId' -- src/kernel/include/camel/runtime/graph.h` 只剩编译/诊断/契约名（施工时逐行登记，不拿一个总数当判据）。判据（行为）：`txn` 回滚/提交、改写后旧值仍执行旧图、`1b.rebind_direct_call` 仍绿且不改期望；`std::jgir canonical=true` 输出不变。判据（内容）：按值引用的改写只换可达的两张图，按名字 caller 图逐字节不变。

**S3 环境表成为函数值自己的表，提交只换表不复制 caller 图。**
- 现在：表集合在 `Program::envTables_`，按图取表 `Program::envTableOfGraph`；提交后 `rebindCommittedEnvTables` 在 Program 上 remap；`Function::envTable` 有 Program 回退；`1b.rebind_direct_call` 已经断言 caller 图不变、旧/新 program 解析旧/新表。
- 改/删：一个模块一张不可变 `EnvTable`（键→图，按 model 2.2 的键），函数值直接持表；按名字的解析、事实的失效、VM/JIT/导出都用持有它的函数值的表；删除 `rebindCommittedEnvTables` 与 `Function::envTable` 的 Program 回退；`Program` 的 `envTables_`/`envTableOfGraph` 不再是解析权威（作为程序版本的表集合可以在过渡期保留，S6 删）；提交产出**带新表的函数值**（同一个 caller 图、另一张表），旧函数值/旧表照旧。**不复制 caller 图**。
- 判据（行为）：`1b.rebind_direct_call` 原样通过（不新增/不改 expect）：`newCaller == caller`、旧 root 解析旧图、新 root 解析新图、旧函数值仍带旧表；同图配两张表是两个版本（调用解析与执行计划按“图 + 用到的表项”分别算）；`Function::envTable()` 不再走到 Program；旧函数值提交后不变。判据（计数）：`git grep -n 'rebindCommittedEnvTables\|envTableOfGraph' -- src` 0；`calleeOfName`/`calleeOf` 的入口改成表（或函数值）而不是 Program。判据（内容）：`envtable` 1a/1b 全绿；同图同表的两份表内容指纹相同（D1/D2 的实现选择另定，不在这里拍）。

**S4 追踪回收：函数值的外部持有为根，图与环境表都在图空间，删 `graphHold`。**
- 现在：`Function` 靠 `holdsTarget_` 对 Program 做 `takeGraphHold`；`markHeldPrograms` 按 `Program::graphHolds()>0` 把整个 Program 当根；计数模式靠 static 扫描（`rootEscapedConstantFunctions`/`rootEscapedConstantFunctionTargets`/`escapedThePool`）保 escaped 常量的目标；`EnvTable`/`EnvTableSet` 还是 `shared_ptr` 所有，不在图空间；`GCGraph::updateRefs` 只 trace `staticArea_`（`graph.cpp#GCGraph::updateRefs`），不 trace 图引用，因为引用表还是 `GraphId`。
- 改/删：`EnvTable`/`EnvTableSet` 进图空间：函数值 → 图、环境表与 Program（Program 的追踪在 S4 保留，S5 去掉）；环境表 → 各项的图与 imports 的表；图 → 按值持有的图与常量池里的函数值；Program → 它的图与两张过渡索引（`envTables_`/`graphTables_`，随 Program 追踪，S5 末删）；标记清除，递归环可收。删 `takeGraphHold`/`returnGraphHold`/`graphHolds_`/`holdsTarget_`/`markHeldPrograms` 与旧 static 扫描（`rootEscapedConstantFunctions`/`rootEscapedConstantFunctionTargets`/`escapedThePool`）；`Function::rebind` 里的 `releaseTarget`/`holdTarget` 计数路径在本步删，`rebind` 方法本身留到 S5 与 walker 一起删（本步后它只改 program/graph，不再计数）；`Function::updateRefs` 的 Program 追踪保留。显式 Program 根（`settleRuntimeGraphs`/`ProgramHold`/`Handle`/`RunScope`）在 S4 保留，`RunScope` 的 Program 根在 S5 换成函数值根。根：上下文的显式 Program 根 + 计数模式下外部持有的函数值（mark-sweep 下值由堆追踪到达，不算外部持有）；外部持有只在计数模式算 = 收图空间时对“常量池可达值与堆里所有活函数值”的候选按现有 count 读持有数、减去来自常量池本身与常量池可达值的引用后 > 0；不是所有活函数值都作根，普通堆的计数回收语义不变。提交复制仍叫源 Program/图的函数值（图不在提交 Program 里、或图就是提交 Program 持有的那张）时，副本保留源值绑定的表；只有改指到提交 Program 图的副本取该 Program 该图的表。**池里函数值的图、表与 Program 在计数模式也追踪：** 图空间无论堆的计数模式都是标记清除，所以 `GCGraph::updateRefs` 走到常量池里的函数值后继续走到它持有的 Program、图与环境表（表→各项的图）；池常量指向的 Program/图/表不因外部持有为空而变成悬空指针，也不需要为常量目标另加根或把表所有权退回 Program。`keepconstcheck` 因此读到 `table=1 read=1`（旧 `table=none read=0` 记录的是这条边缺失的缺陷，判据随本步改，见 D7）。图空间一整套引用计数退场（普通堆的计数模式不在本步范围）。
- 判据（行为）：无外根的函数值常量环被回收（池常量捕获函数值、函数值装进数组再进池各一例）；池外持有（帧/RootHandle）的同一环保留；函数值转进外部数组、数组只由裸计数持有时按活值作根保留（count 主例）；**池常量持有另一个 Program 的函数值：该 Program 的其他持有者释放、触发一次收集后再调用它，结果正确（`answer= 6`，count 与 mark-sweep 两种模式）**；**互相按值引用的两张图、无外部根时被回收，有根时保留（两种模式）**；`graph_space` 的释放用例仍绿；`two_commits_keep_made_graph` 类用例仍绿；`keepfn` 的 `alive=1 freed=1 table=1 read=1` 不变；`keepconstcheck` 的计数模式期望由 `alive=1 freed=1` 改为 `alive=1 freed=0 table=1 read=1`，mark-sweep 同为 `freed=0 table=1 read=1`（D7）。判据（计数）：`git grep -n -e 'graphHold' -e 'holdsTarget_' -- src` 0；`git grep -n 'markHeldPrograms' -- src` 0；`rootEscapedConstantFunctions`/`rootEscapedConstantFunctionTargets`/`escapedThePool` 在 `src` 0；`tableForGraph`/`tableForEntry` 的调用处不增加。判据（内容）：`storage.cn.md` §7 的根/追踪路径逐条能对上；图空间不再有“引用计数决定图存活”的路径；池常量的 Program/图/表在池所属图存活期间不悬空。

**S5 整程序操作收函数值，遍的产物是函数值。**
- 现在：52 处 `function->program()` 里，查名字 6、续命 6、取编号 3、统计/诊断 10、整程序/其他 27（另 walker 1、注释 3）；`adoptProgram`、`GraphDraftGroup`、`TxnState`、`build*Graph`、`Compiler`、`RuntimeGraphDraftSession`、`camel_pass_applier` 的 `collectGivenProgram`/`producedHold_` 都以 Program 为整程序基座；pass 返回的函数值靠 `function->program()` 接回 pipeline；`Program::madeGraphs` 仍是 made 记录的 owner。
- 改/删：`adoptProgram` 改成从函数值（图 + 表）收养可达闭包；`GraphDraftGroup`、`TxnState`、`build*Graph`、`Compiler`、`RuntimeGraphDraftSession`、`draft_inline`、`pullback`、`rewrite`、`tiles`、`pass_call_operator` 的基座参数改收函数值；遍的输出类型是函数值；`camel_pass_applier` 不再从返回的函数值里取 Program，pass 自己把整程序结果作为函数值交出，`producedHold_` 改为对结果函数值的根；`collectGivenProgram` 从根函数值的可达图闭包取图；`inspectRegions`、`requireSingleWriting`、`graphWritings` 从函数值/图+表取；VM/JIT/ONNX 的编译/导出入口用函数值（表）；made 记录（按图值记）从 Program 移到图/会话/函数值一侧；`why_not` 的等值判断改为“图 + 该图用到的表的绑定”；`Function::equals` 改为同图、捕获相等、用到的表项绑定相同。`Function::rebind`、`rebindProgramFunctionValues`/`rebindFunctionValuesInSlot` 和 walker 在这里连同调用方一起删（非闭包句：`Program*` 从函数值里去掉、按编号取图的调用方归零后，这次重绑一并删除）。
- 判据（计数）：`Function` 没有 `program()` 也没有 `program` 成员，由编译保证（walker 随 `rebindProgramFunctionValues` 一起删）；`git grep -n 'adoptProgram\|producedHold_\|collectGivenProgram' -- src` 只剩新形状；`Program::madeGraphs` 在 `src/kernel` 0（移到图/值一侧）；`tableForGraph`、`tableForEntry` 在 `src` 0；**`Program` 的 `envTables_`/`graphTables_` 两张过渡索引随 Program 在本步末删除**（与 `byId_` 同性质）。判据（行为）：foreign function 的梯度/vmap/transpose 不靠原 Program 也能建新值；pass pipeline 的 produced 用例；`why_not` 全部用例；ONNX 导出；`1b.rebind_direct_call`；FVM/NVM 入口与 tiles 编译；`std::jgir` canonical。判据（关系）：同一张图配两张表，`why_not` 按用到的绑定判等，不再按“哪个程序造的”。
- 说明：这一条是 52 处不能靠“换成图访问器”一次做完的原因；它先于删 `Program`，但已不要求 `Program` 作为组所有者，只允许它在 S6 前作为过渡的编译/装载侧容器。

**S6 删 `Program`，派生数据按“图 + 用到的表绑定”计。**
- 现在：`Program` 仍是图集合、表集合、made 集合、版本/特化/事实缓存的 owner；`Program::version`、`specializations`、`envTables_` 还在；`Function::equals`/`why_not` 比 program；事实/执行计划/VM 缓存按 Program 键。
- 改/删：删除运行期 `Program`（程序就是根函数值；编译/装载侧的模块接口与表保留）；`Context` 不再有 runtime program；事实按（事实种类、图、内容版本）缓存并记下读过的表项（storage §6.1）；执行计划按“图 + 它用到的那几项表绑定”计（storage §6.2）；VM/JIT/ONNX 的缓存按图值 + 用的表项；`Function::equals` 不再有 program 比较；`why_not` 不再比 program；`GraphId` 只留在编译期、缓存文件与诊断出处的 `localId`，运行期图身份是图值本身。
- 判据（计数）：`git grep -l 'Program' -- src/kernel` 只剩编译期与装载期（阈值施工前定；S6 前先记基数）；`Function` 没有 `program()` 也没有 `program` 成员，由编译保证；`git grep -n 'Function::rebind\|rebindProgramFunctionValues' -- src` 0；`tableForGraph`、`tableForEntry` 在 `src` 0。判据（行为）：同一张图配两张表，用到的表项相同则共用计划、换一项只重链接读过它的计划；`Function::equals` 同图/同捕获/同绑定为真，换一项绑定为假；`test/tools/value-handles` 中不同图对象仍为假（旧树预期不变，不能按 GraphId 比）；`compare_functions.cml` 仍拒绝用户层函数比较；`why_not` 的同图跨 program 情形按“同图同绑定”通过。判据（反判据）：`std::jgir canonical=true` 对同一程序输出不变；`std::opt` 的 `total(n)` 在 n+2 轮收敛、`maxRounds=16` 警告文本不变；nodevm 与 fastvm 差分用例不变；`docs/cli.md` 行为不变。
- 需要的验收条：验收条目里“函数值不再绑 `Program`”这一行与语义层那一半已删；本页作为实现层那一半的顺序表。

### 6.3 判据分类与依赖

- S1 的 `FunctionData`/`program_->graph` 读数与 `envtable` 用例、S2 的 `refs_`/`program->graph` 读数与 `txn` 行为、S3 的 `1b.rebind_direct_call` 行为与 `rebindCommittedEnvTables` 计数（S3 表判据 `envTableOfGraph` 归零实为改名 `tableForGraph` 并加 `tableForEntry`，只是过渡、不算达到）、S4 的环回收行为与 `graphHold`/`holdsTarget_`/`markHeldPrograms`/static scan 计数、S5 的“`Function` 无 `program()` 也无 `program` 成员（由编译保证）”与 foreign function/pass 行为、S6 的 `Program`/`equals` 关系判据与 `std::opt` 反判据，分别按计数/行为/内容三类记，不互相替代。
- 依赖：S1 独立；S2 与 S3 都可在 Program 还在时单独合入（S2 先删按编号取法，S3 把表挂到值上）；S4 依赖 S2+S3（图引用与表都在追踪路径上）；S5 依赖 S3（整程序从函数值的图+表走闭包），部分依赖 S2；S6 依赖 S5。S5/S6 之间可以先把缓存键（S6 前半）与删 `Program`（S6 后半）拆成两笔，各自单独合入。
- 旧 S2 的装载判据（`ProgramExports` 的运行时那一半并入表；同模块同表装进导入顺序不同的两个程序，逐字节相同；五条装载判据）仍属于 S3 的内容判据，移到那里一并验收，不另立一步。

## 7. 这一页不写

- 缓存文件格式、命中与失效判据：module-cache README 与它的装载清单。
- 语义层那一半怎么删：验收的另一条，不在本页。
- SSA、三项格式重构、并行编译：各自的设计稿。
- 实施排期与分支：另定。