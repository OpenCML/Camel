# R6 事实存储合一：设计页（第一步，只读取证，未改代码）

基底：`origin/integration` = `78c3799d09`。施工表里的位置：`internal/plans/2026-11-30-refactor-workplan.cn.md` 的 R6，路线二"事实"；上位原则是架构页 2.3"唯一的事实"与核心抽象第 4 节"事实：从图推出的一切"。

## 1. 为什么

架构页写的目标是：一个事实是一个声明过的函数，框架按（种类、图的值身份、内容版本）缓存，并记下它读过什么；建图器、提交、遍、后端一律经框架查询，不自己算、不另存缓存。仓库现在离这个目标差一步，而且差得很具体：

- **两套存储并存，同一个键在两个注册表里各登记一遍。** `runtime::fact::FactStore`（`Context::facts()`，`KindSpec`，锚点是（程序、`GCGraph`、节点））与 `camel::facts::Store`（`Context::factsStore()`，`Kind<T>`，锚点是 `graph::Graph` 加节点号）。`core.shape`、`core.instance`、`core.reorder`、`core.permissions` 在两边都有登记，测试里还专门写了两店对照（`compareCoreKinds`，`CoreKindsCompareTestPass`），`camel inspect --facts` 每条命令印两半，每行带 `library` 字段说是哪一店答的。对照本身就是第二份真相的开销。
- **各自缓存的"关于图的事实"还有两样在店外。** `GCGraph::uses()` 的 `GCUseIndex`（挂在图上的原子指针，自己建、自己失效）；资源足迹缓存 `FootprintCache`（`resources.cpp` 里一个进程级 `static`，键是（闭包版本号、声明纪元），跨上下文共用，不受任何店管）。
- **`ExecPlan` 已经是新店的种类**（`std.execPlan`，`exec_plan.cpp:2355` 登记，`GCGraph::execPlan()` 走槽位快路径，没有旧店的份）。施工表里这一项按现状已完成，R6 里不再有它的活，只剩把头文件里陈旧的"执行计划还不是 kind"那句注释改掉。
- 后果是每新增一个读者都要先问"该问哪一店、哪一份缓存"，每个失效规则（`Dependency::Anchors/Cone/Node`、`Dependence::Reported/Anchors`、闭包版本号、声明纪元）要在两处各想一遍。

## 2. 合并后的抽象

**只剩 `camel::facts`。** 种类、存储、槽位、失效都在它里面；`runtime::fact` 命名空间整个删除，`Context::facts()` 删除，只留 `Context::factsStore()`。

**登记。** 一律 `facts::registerKind<T>(Kind<T>{…})`，键是 `owner.name`，`core.` 属核心，模块用自己的名字做前缀（`tiles.`、`transforms.`、`std.`，用户在 Camel 里写的 `fact` 用 `user.fact.<key>@<身份>`，登记时动态产生，沿用现在的办法）。种类自己声明：值类型、`Class`（Content/Derived/Target）、`Scope`、`Dependence`、`compute`、`print`，可选 `merge`/`monotone`/`encode`/`decode`/`anchorsIn`。**一个概念一个种类**：`GCUseIndex`、足迹、效应四种、资源、循环域，都是核心种类，不再是"店外的缓存"。

**谁算。** 只有种类自己的 `compute` 算，且通过 `GraphAccess` 读图（视图、身份、版本、被调图）。读者只调 `obtain<T>(kind, anchor)`，不绕过。冻结图上热路径的种类走槽位（`factSlot`，一次索引取值），与 `ExecPlan` 同一条路。

**何时失效。** 一条规则：种类的 `compute` 通过 `ReadLog` 报它读过的节点、区域、名字、算子记录，**以及它读过的别的图**（见 §6 第 1 条，这是要补的一项）；存的事实带这份读数做戳，读时核对。没报读数的种类用 `Dependence::Anchors`，锚点图及其所到之图变了就失效。目标相关的种类（`Class::Target`）带目标哈希。图被回收时，店按身份清掉它的条目（现有的 `forgetGraph` 机制）。旧店的 `Dependency::Cone` 只有测试在用，不迁。

**谁读。** 建图器、提交、遍、后端、模块，一律是店的读者。头文件里对外只留一个很薄的读口：`graphEffects`、`nodeEffects`、`nodeResourcesOf`、`regionEffectsOf`、`operatorEffectsOf`、`shapeOf`、`permissionsOf`、`instanceAt`、`uses()`、`execPlan()`、`footprintOf`，签名都改成"图（和节点）进、值出"，店从图找（`storeHolding`），不再要调用者递一个 `FactStore &` 与 `Program &`。

**两件不并入的。** 一是 `portableGraphHash`：它是图的内容身份，`definitions.cpp` 的算子定义在用，不是事实；随 R6 把它从 `fact_persist.cpp` 里搬到图层（一个文件，约 170 行）。二是 `GCUseIndex` 这个类本身：它仍是 `GCGraph` 的一个派生结构，改的只是"谁持有它"。

## 3. "四样 kind 迁移"指什么（task-229 与 task-238）

取证（`internal/backlog.md` 第 1355、1364、1408 行，`git log --grep`）：

- 四样 = **`core.shape`、`core.instance`、`core.reorder`、`core.permissions`**。当时旧店有十个 kind（这四样加 `core.effects`、`core.nodeEffects`、`core.regionEffects`、`core.operatorEffects`、`core.loopDomain`、`core.resources`），`lane/facts-kinds` 先把其中四样在新店登记了一遍（`core_kinds.cpp`），合进 integration 时没切读者、没删旧登记。当天的裁定（D-1127-86）：一个 kind 的迁移 = 新登记 + 读者全部改问新店 + 旧登记删除，三件同一笔；只登记不切读者就是第二份真相。
- 交接清单（`internal/reports/2026-11-29-refactor-handover.cn.md` 第 15、16 行）把活分成两张卡：`task-229` = 四样的完整迁移（新登记 + 读者切新店 + 删旧 `KindSpec`，一个 kind 一笔，建议顺序 `reorder → instance → permissions → shape`；判据含 `git grep '"core.<name>"'` 恰好一处）；`task-238` = `task-229` 做完之后的"后三半"：`camel inspect --facts` 逐图计算、`facts_check` 按图计数、`facts_export` 28/28（四样的编码/解码补齐，让导出往返对得上）。两张都已转到决策者名下，**均未开工**，原料是 `lane/task-229`（交接页写尖端 `38c6939373`，backlog 退场行写 `2373ba8a5a`，29 笔、落后 200 笔）与 `lane/facts-kinds @ f92b09c353a8`。**这些提交在本机与远端都取不到**（`git cat-file` 报无此对象，远端也没有 `archive/*` 标签），所以不能把它们当参考实现，要以下面的现状为准重做。
- **现状（本基底实测）：读者已切，旧登记没删。** `graph:shape/permissions`（`stdlib/graph/facts.cpp`）、规划闸门与降级读 `camel::facts::shapeOf/permissionsOf/instanceAt`；`git grep 'coreKinds().\(shape\|instance\|reorder\|permissions\)'` 在非测试代码里**零命中**。旧店里这四样的登记与计算（`core_facts.cpp:96-217`、`:393-418`、`:463-475`）还在，只被测试里的两店对照与 `camel inspect --facts` 的旧一半用着。所以四样的收尾只剩"删旧登记、删对照、检查命令只印一份"，不需要再切读者。
- `task-238` 的三半在本页里的去向：逐图计算与按图计数随 R6a、R6f 并入通用路径；`facts_export`（四样的导出往返）牵涉持久化，按 §6 第 5 条处理，建议不做。
- 旧店另外六样（四个效应、资源、循环域）才是真正没迁的，施工表里 R6 写的"含交接来的四样"只覆盖了前一半，后一半是本页 §4 的 R6c。

## 4. 搬迁清单

每一项一笔或一枝，按"新登记 + 读者全切 + 旧登记删除"同笔做（D-1127-86）。行数是按本基底读出来的估计，删与增分开写。

| 步 | 内容 | 牵连的文件 | 删 / 增 |
|---|---|---|---|
| R6a | **四样收尾**：删旧店 `core.shape/instance/reorder/permissions` 的登记与计算，值类型与 `encodeShape/decodeShape` 等文本编码留在 `core_facts.h` 的值类型一节（`core_kinds.cpp` 用着）；删 `compareCoreKinds`、`CoreKindsCompareTestPass`；`camel inspect --facts` 里"四样按图逐个印"那一段并入通用路径；`facts_compare.plan.toml` 与 `facts.plan.toml` 的金标去掉 `library` 对照列 | `kernel/runtime/core_facts.{h,cpp}`、`stdlib/test/facts_compare.cpp`、`stdlib/test/facts.cpp`、`tools/camel-cli/main.cpp`、两份 plan 与金标 | 删约 330，增约 20 |
| R6b | **`GCUseIndex` 并成 `core.uses`**：`Scope::Graph`、`Class::Derived`、值是 `GCUseIndex`，登记放 `kernel/runtime`；`GCGraph::uses()` 签名不变，读走槽位，缺槽走店；删 `uses_` 原子指针与析构里的释放；测试里直接构造 `GCUseIndex` 的一处（`test/regions.cpp:579`）保留（类的构造函数仍公开） | `include/camel/runtime/graph.h`、`runtime/graph.cpp`、`runtime/operator_reuse.cpp`（读者不改）、新种类登记一个文件 | 删约 25，增约 45 |
| R6c | **六个旧店核心种类并入新店**：`core.effects`、`core.nodeEffects`、`core.regionEffects`、`core.operatorEffects`、`core.loopDomain`、`core.resources` 改成 `Kind<T>`。`effectwalk::ofGraph/ofRegion/ofNode` 已经是对 `Reader` 的模板（`effect_walk_detail.h` 的 `ProgramReader`），补一个"经 `GraphAccess` 读"的 `Reader`（约 80 行），`compute` 用它；读口 `graphEffects` 等改签名；读者共 17 处：`definitions.cpp`、`graph/facts.cpp`、`graph/read.cpp`、`kernel/execute/pass.cpp`（`resourcesOf` 两处）、`std/gir/dot/graphviz.cpp`、`std/gir/json/gir.cpp`、`tiles/src/compiler.cpp`（`LoopDomain`）、`test/*`。**依赖 R5**：`core.resources` 的计算就是 `resources.cpp` 的整套分析，R5 要把它与建图器那份合成一份，先合成再搬登记，不然搬两次 | `kernel/runtime/core_facts.{h,cpp}`、`effect_walk*.{h}`、`effects.cpp`、`resources.cpp`（只改入口）、上面 8 个读者文件、新文件 `kernel/facts/effect_kinds.cpp` | 删约 450，增约 380 |
| R6d | **足迹缓存并成 `core.footprint`**：删 `FootprintCache` 静态表与 `cachedFootprint`；`footprintOf(program, graph)` 内部走店取；一个强连通组的足迹是一起算出的不动点，`compute` 在算当前图时把组内其他图的结果顺带 `put` 进店（框架已允许）；草稿上的足迹不进店（会话结束丢，现状亦然）。23 处 `footprintOf` 调用点签名不变 | `kernel/runtime/resources.cpp`（约 `:139-232`）、`resources.h`、新种类登记 | 删约 70，增约 70 |
| R6e | **三个模块种类并入新店**：`tiles.compiled_scope`（`Class::Target`，带目标哈希）、`transforms.transpose_member`（值里持 `ProgramHold`）、`user.fact.*`（`rewrite/fact.cpp` 的动态登记，`Dependency::Node` 改按 §6 第 3 条处理）。tiles 里递来递去的 `rt::fact::FactStore &` 约 25 处改成 `facts::Store &`（`program.h`、`regions.h`、`compiled_scope.h/.cpp`、`compiler.cpp`、`graph_regions.cpp`、`module.cpp`、`region_outline.cpp`、`region_test_pass.cpp`） | `stdlib/tiles/**`（9 个文件）、`stdlib/transforms/transpose_operator.cpp`、`stdlib/rewrite/fact.cpp`、`stdlib/rewrite/module.cpp` | 删约 90，增约 110 |
| R6f | **删旧店**：`runtime/facts.{h,cpp}`（405 + 663 行）、`Context::facts()` 与 `facts_` 成员、`coreKinds()`；`fact_persist.cpp` 里 `portableGraphHash` 与 `qualifiedGraphNames` 搬出，导出/导入（`PortableFact`、`exportFacts`、`importFact`，只有 `test:facts_persist` 一处在用）删除（见 §6 第 5 条）；旧店的 857 行 `test/facts.cpp` 里仍有意义的用例（登记规则、戳、目标哈希、节点级失效）改写到新店上，约 350 行，其余删；`camel inspect --facts` 只印一份；`dumpFacts` 旧实现删 | `kernel/runtime/facts.cpp`、`include/camel/runtime/facts.h`、`fact_persist.{h,cpp}`、`core/context/context.{h,cpp}`、`stdlib/test/facts.{h,cpp}`、`stdlib/test/block_body.cpp`、`stdlib/test/tags.cpp`、`tools/camel-cli/main.cpp`、37 个 include 过这三个旧头文件的文件 | 删约 1900，增约 520 |

合计：**删约 2900 行，增约 1150 行，净约 −1750 行**（上下 500 行的误差，主要在 R6c 的读者改写与 R6f 旧测试的取舍）。要求新增框架能力（§6 第 1、3 条）另计约 150 行，包括在上面的"增"里。

**顺序。** R6a → R6b → R6d → （R5 完成后）R6c → R6e → R6f。R6a 与 R6b 不依赖任何别的路线，可以先做；R6d 先于 R6c 因为足迹是 `core.resources` 的下层；R6f 必须最后，它删的是前面所有步的对手。

**验收。** 每步：`git grep` 旧登记键恰好一处；`feat/tools/facts`、`feat/tools/facts_compare`、`feat/tools/arrangeable`、`feat/runtime`、`feat/modules/graph_facts` 整层逐名与基底相同；R6b、R6d 另跑热路径读数（`uses()`、`execPlan()` 在工作站上与基底比，构建机只管对错）。R6f 之后：`git grep 'runtime::fact::'` 零命中、`git grep 'Context::facts\b|\.facts()'` 零命中、`camel inspect --facts` 只有一份输出、`code-size` 的净变化写进交回。

## 5. 与 CC 车道正在改的文件相撞

`git log --since=3.days` 看 `gh/integration` 上的最近改动（`--no-merges`，主题判断属于哪条线，未与施工表的车道表核对，请你对一下）：

- **撞得多、R6 要碰**：`kernel/runtime/resources.cpp`（近 3 天 14 笔，EACH 拒绝读被调足迹、冲突判定合一、提交检查合并等，C4 一线）；`kernel/runtime/graph.cpp`、`include/camel/runtime/graph.h`（14/19 笔，EACH 载荷、`#vjp` 规则读取，C4 与求导线）；`stdlib/std/exec/exec_plan.cpp`（14 笔，fvm 计划与成本探针）；`kernel/execute/pass.cpp`（28 笔，遍即函数，C1 一线；R6c 只改 `resourcesOf` 两处）；`stdlib/graph/read.cpp`（4 笔，求导线）；`tools/camel-cli/main.cpp`（15 笔）；`kernel/facts/**`（近 3 天 5 笔非合并提交，EACH 的 `arrangeable` 与"事实跟着图对象走"）。
- **基本没人动**：`kernel/runtime/facts.cpp`（11-23 之后零笔）、`stdlib/tiles/src/compiled_scope.cpp`（11-22）、`kernel/runtime/definitions.cpp`（11-27）、`stdlib/rewrite/fact.cpp`（1 笔）、`transpose_operator.cpp`（2 笔）、`core_facts.{h,cpp}`（2 笔，11-29）。
- 处理办法：R6a、R6e、R6f 里不碰热文件的部分先做；碰 `resources.cpp`、`graph.cpp/.h`、`pass.cpp` 的部分（R6b 的 `uses_`、R6c、R6d）拆成小笔，每笔只动一处，合并时先 `git fetch` 再 rebase，撞了以对方为准重放我的那一处。

## 6. 我拿不准的设计点

1. **被调图的读取要记进读数。** `Reads` 现在只有节点、区域、名字、算子记录，没有"读过别的图"。效应、资源、足迹都是跨函数的不动点，旧店用 `closureRevision(program, graph)` 把被调图都算进戳。新店若只靠 `Dependence::Anchors`，没有说清"锚点图所到之图"怎么算。建议给 `ReadLog` 加 `graph(const Graph &)`，戳里记被读图的（身份，版本）；不记就必须证明"冻结图的被调图不会变"，而我读到的是同一程序里一次提交会换掉被调图的新版本（身份不变）。请你确认走哪条。
2. **锚点不再带程序。** 旧锚点有 `Program *` 用来算闭包版本；新店经 `GraphAccess::callee`（上下文的图管理器）解析被调图。没有任何店持有的图（测试里直接造的、建图中间产物）问事实时按现状答"没有答案"，不另算。`footprintOf(program, graph)` 在这种图上要不要退回无缓存的直接计算？我倾向不退回（退回就是第二条算法路径），测试改成把图放进店再问。
3. **节点级失效从哪来。** 旧店有 `Dependency::Node`（读 `core.shape` 与用户 `fact` 在用），新店的 `GraphAccess::nodeVersion` 钩子写着"没有人供"。不供就是这两类事实在图上任何改动后都重算，命中率下降。冻结图上现成有 `GCGraph::nodeContentHash`，供上约 20 行。建议供，R6a 与 R6e 前先做。
4. **足迹的跨上下文共享会丢。** 现在 `FootprintCache` 是进程级静态，同一个标准库图在两个上下文里只走一遍；并入店后按上下文各算一次。多上下文同进程只在测试与 Python 嵌入里出现，我判断可以接受，请确认。
5. **持久化怎么办。** `exportFacts/importFact` 只有一个测试遍在用，它为的是将来的 `.cmo` 缓存（R9）。我建议 R6f 直接删掉导出/导入，保留 `Kind::encode/decode` 钩子与 `portableGraphHash`，R9 在新店上重写一遍；理由是现有实现锚点按 `GCGraph` 与旧戳写，搬也要重写。若你要它不断档，就得把约 300 行改写到新店上，R6f 多出一笔。
6. **R5 的先后。** R6c 依赖 R5（资源分析合一）。若 R5 要晚很久，R6c 可以先把 `core.effects` 三种（不含 `core.resources`）搬了，资源留旧店，但那样旧店要多活一轮，R6f 也推后。我的建议是等 R5。
7. **槽位路线。** `uses()` 与 `execPlan()` 走冻结图上的槽位；效应四种在 `compute` 里要不要也进槽位，取决于读热不热（`prl` 调度时每次都读）。先不进，量过再说。

## 7. 本页没有做的

没有改代码、没有构建、没有跑计划。数字都是读文件与 `grep` 得来的，行数估计在落码前要再核；`archive/task-229` 取不到，不能作为参考实现。

## 8. 已定

设计页已批，第 6 节六个点按建议定：

1. `ReadLog` 加 `graph()`，戳里记被读图的（身份，版本）。
2. 不在任何店里的图问事实时答"没有答案"，不退回直接计算。
3. 用冻结图的 `nodeContentHash` 供 `GraphAccess::nodeVersion`。
4. 足迹缓存跨上下文共享丢掉，可以接受。
5. R6f 删 `exportFacts`/`importFact`，保留 `portableGraphHash` 与编码钩子；`task-238` 的 `facts_export` 不做，R9 在新店上重写。
6. R6c 等 R5 做完。

截稿前只做不撞 CC 车道文件的两步：先 R6a，再 R6d。R6b 暂不动；落码时复核每步要改的文件近三天的提交，若是 CC 主题（C1 到 C4、EACH、`#vjp`、导出）且超过两笔，停下报告而不硬改。
