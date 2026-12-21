# 事实：从图推出的东西放在哪里

## 1. 为什么有这一篇

从图推出来的东西很多：一个节点的形状、能不能出故障、能不能挪动，一张图的效应与资源足迹、执行计划。每个读者各算各的、各留各的缓存，缓存就会在边角上互相不一致，也没人知道什么时候该作废。目标架构的约定是：派生数据只放在两处，事实存储与执行计划，而执行计划本身也是一种事实（`docs/design/architecture/README.cn.md` 2.1；设计组 `graph-model/storage.cn.md` 第 6 节）；图的版本里不写任何派生数据。

读者为什么关心：写遍的人要知道一个信息读得到还是要问事实；写新分析的人要知道把它登记成一个"种类"，而不是自己存一份；改图的人要知道一次改动让哪些事实作废。

**四类判定只在事实层得出一次**（目标架构 2.3；设计组 `evaluation/effect-facts.cn.md` 第 3 节）：

- **效应与资源**：一个节点、一个区域、一张图做了什么，由算子记录上声明的访问，加上函数实参类型里的效应，沿调用求并；节点级与图级是同一条规则在两个粒度上的结果；
- **可能出故障**：算子记录的 `panic`，转换按两端类型（`runtime::castMayFault`），区域与被调里不在 `try` 内的可能故障节点，经函数值的调用按可能故障算；
- **可自由安排**：纯、无对外效应、不出故障、已知会终止四项同时成立（`core.arrangeable`），读者问事实的合取，不自己把四项再组合一遍；
- **是不是同步链上的语句**：带效应或可能出故障，或是块里点名的值，由同一批项推出。

建图器、提交、遍的边界检查、源码打印器、`tiles`、规则引擎与后端一律经事实框架查这些答案，不自己走一遍图。检查脚本守着这条（`scripts/check-effect-facts.mjs`：同一条语句同时组合两项以上判定原子、又不在事实层与算子定义之内，就是违例）。算子记录是这些判定的唯一起点：纯度不按名字推断，"可能故障"不另立一张表（`operators-and-resources.cn.md`）。

## 2. 什么是一个事实

事实是一个声明过的函数，输入是图（经 `GraphView`），输出是值。接口在 `src/kernel/facts/include/camel/facts/facts.h`：

- **种类**（`KindInfo`，用 `registerKind<T>(Kind<T>{…})` 登记）：键 `属主.名字`（`core.shape`、`std.execPlan`，属主前缀只归该属主）、版本、值的 C++ 类型、`Class`、`Scope`、`Dependence`，以及钩子：`compute`（算值，同时是校验器：`Store::verify` 重算并比较）、`merge`（部分的并是并的值，写了它才算"分析"而不是"缓存"）、`print`（必写，`camel inspect --facts` 用它）、`encode`/`decode`（成对，值的可移植文本形式）、`anchorsIn`（批量计算时去哪些锚点）。穿过调用传播的种类另给 `join`、`meet`、`top`，需要时给 `widen`、`narrow`（与 `merge` 是不同的律，不并存）。同一个键、同版本同类型同类别再登记一次得到同一个种类编号（模块装了两次）；其余不同的登记被拒绝。
- **类别** `Class`：`Content`（图的内容本身，如程序授予的数值许可，每次从视图读，不存，不会过期）、`Derived`（能推出的，带印记存着）、`Target`（还依赖目标，带目标散列存在进程里，核心不落盘，后端自己有编译缓存）。
- **范围** `Scope`：`Node`、`Graph`、`CrossNode`、`CrossGraph`。种类带 `program` 标志时，答案需要整个程序的调用结构，在一个 `ProgramScope` 里解不动点；不在作用域内读它，按以锚点图为根的默认作用域算。
- **锚点** `Anchor`：（图的值，节点），节点缺省为整张图。锚点是图本身而不是视图：视图按需造，地址不代表图。一个事实可以有多个锚点。

存储 `facts::Store` 是每个上下文一个（`camel/core/context/context.h#Context::factsStore`），按图的值建键；图结束时自己通知存储（`forgetGraph`），所以"图没了"与"以它为键的项没了"是同一件事。图上的事实一律在这一个存储里；会话（草稿）有自己不持久的存储，答案随会话丢掉。对读者：`obtainValue`（有就取，没有就算）、`getValue`（只取）、`probe`（问一次读到什么：`Absent`、`Valid`、`Revalidated`、`Stale`）、`putValue`、`invalidate`、`verify`。同一个（种类，锚点，印记）只算一次，其他线程等着复用；多线程可以同时查。

## 3. 失效：事实自己说读过什么

一个计算把它读过的东西记进 `ReadLog`：节点（读的是节点自己的内容）、区域的成员关系、解析过的名字与它们绑到的图、读过的别的图、问过的算子记录。这份记录 `Reads` 就是存下来的印记，事实在其中一项变了才失效，图在别处变了不动它。

- `Dependence::Reported`：按上面的记录判断。节点与区域的版本由属主在 `GraphAccess::nodeVersion`、`regionVersion` 里给出（冻结图的节点版本是 `GCGraph::nodeContentHash`，经 `runtime::graphNodeVersion`）；属主给了，节点没变而图的修订号变了，读到的是 `Revalidated`（还有效，只换印记）；属主没给（草稿；任何图的区域版本），读过节点或区域的事实按保守规则随图失效。一个读了"别人怎么用这个节点"或其他无法逐节点版本化的东西的计算，标 `uncovered`，同样退回保守规则。
- `Dependence::Anchors`：保守规则：锚点图或它能到达的图（被调、嵌套、静态函数值，任意深）有任何变化就失效。事实用的是图的版本线标签与修订号（`graphIdentity`、`graphRevision`，见 `graph-store.cn.md` 第 2 节），不用地址，因为提交会编码出同一版本线的新对象。
- `Dependence::CallStructure`：报告的读之外，再加程序的调用结构散列与所读函数的摘要版本（`Reads::callStructure`、`Reads::summaries`）：调用关系或被调的摘要变了就失效，锚点图没动也一样。
- 问过算子记录的事实，印记里还有算子登记簿的世代；记录在事实算出之后补全了，答案可能变。
- `perObject` 的种类：值里有指向图对象的指针（执行计划），图对象结束时它随之丢弃，不迁移到新版本。

**存储怎样拿到图**：存储不知道图有哪几种形态，由属主在建存储时交 `GraphAccess`：怎样得到视图、图的标签、版本、节点版本、被调者、静态函数值指向的图、函数值的环境表、引用表、环境表里名字的当前绑定，以及事实槽怎样写。冻结图的事实长期复用；会话（草稿）的事实随会话丢掉，因为它们读的东西不比会话活得久。

**事实槽**：已冻结的图为每个种类留一个槽（`src/kernel/include/camel/runtime/fact_slots.h`），图级事实的槽里直接是值，节点级事实的槽里是按节点编号的稠密数组。读者拿着图时一次索引就取到上次的答案。槽是存储自己的读缓存、事实存储的快路径：它不承载身份，也不独立失效，存储使一项失效或释放值时同时清槽，图只提供位置、不解释内容。图一次也没被问过事实就一个表也没有。

## 4. 登记的种类

全部登记在 `facts::Store` 的一份种类目录里，属主决定前缀：

- **判定类**（第 1 节的四类判定）：`core.effects`（图）、`core.nodeEffects`、`core.regionEffects`、`core.operatorEffects`（节点；节点做了什么、各区域做了什么、算子本身与它的函数实参带来的访问）、`core.resources`（节点对资源的访问）、`core.arrangeable`（节点；"纯、无外部效应、不出故障、会终止"与不访问被写资源五项与它们的合取，要把节点移到别处的遍问它）。
- **形状类**：`core.shape`、`core.constant`、`core.permissions`（内容类）、`core.instance`、`core.range`、`core.loopDomain`、`core.controlRegions`（哪些区域是控制区域及其拥有者）、`core.reorder`、`core.portNeedsWholeSequence`。
- **程序级**：`core.targets`、`core.calls`、`core.sequenceUse`。
- **模块登记的**：`std.execPlan`（`src/stdlib/std/exec/exec_plan.cpp`）、`tiles.` 开头的五个目标类、用户用 `fact` 声明登记的 `user.fact.<键>`（`src/stdlib/rewrite/fact.cpp`，`with` 实参与类型实参都进键）。

实现在 `src/kernel/facts/`（`facts.cpp`、`core_kinds.cpp`、`program_kinds.cpp`、`range.cpp`、`control_regions.cpp`）与 `src/kernel/runtime/core_facts.cpp`（效应、资源、循环域）。

"是不是语句"在事实层有两个问题，各有一个答案，不合成一个：一是节点占不占一个链位（`graph::is_chain_statement`，带效应、可能出故障或是块里点名的值的节点占链位；建图、内联、删除节点、提交里整理链位问它）；二是节点是不是程序的语句，即写了什么、从外面看得见或读了被写的资源（`camel::facts::nodeIsStatement`；故障与可能不终止不算语句，内联在可能出故障的节点上写的顺序边只保住故障的位置）。读者不各自从算子记录或 `isPure` 一类原子再拼。同样，"这个节点会不会出故障"是 `core.arrangeable` 的一项（转换的答案按节点两端的类型），读者要的是整个合取就问合取，只要这一项也问事实，不绕到别处再算一遍。

**别的派生数据**同样属于事实：使用索引（谁读了一个节点，每个版本按需建一次，会话里随改动增量维护）、调用者（谁按名字引用了一个名字，是环境表版本上的事实）、规范顺序与规范编号（`src/kernel/runtime/canonical.cpp`，写法的类与同余见 `rewrite.cn.md`）。它们用同一套印记失效，不在图的版本对象里留缓存，不承担身份。判据：计算是否经视图走、是否能说出读了什么。

## 5. 执行计划

执行计划是一个事实：`std.execPlan`，范围是图，只对冻结图有（草稿问它得到"没有"）；有多种写法的图没有计划，问它是错误。读者问的是 `execPlanOf`（`src/kernel/include/camel/runtime/exec_plan.h`），不碰图的字段，也不自己算。种类编号由登记它的 `std::exec` 在程序装载时交给内核（`setExecPlanKind`，`src/kernel/include/camel/runtime/exec_plan_store.h`），内核因此不必写出这个键。

计划里有：活节点的执行序（只含出口依赖到的节点）、每条臂与每个循环区域的入口、直接调用的被调者与实参槽位、算子的实现、帧布局与槽位分配、存储复用、哪些调用在尾位置。它是"执行关系"这份计算的可缓存结果，是后端之间的代码复用，不是后端必须遵循的中间层：语义只由图定义，后端也可以直接从图上算，两者不一致时以图为准（原则 2.3）。顺序后端用计划的执行序，并行后端按边排；字节码、JIT 的中间表示、并行调度器的任务结构都是后端从图（经计划或直接）算出的派生物，用完即弃，状态归各自的引擎，不进计划。计划是一个整体不可变的值：运行时才知道的东西不写进去。

## 6. 跨进程

核心不落盘事实的值。能跨进程用的是内容：`portableGraphHash`（`src/kernel/include/camel/runtime/graph_hash.h`）是一张图连同它下面一切的内容散列，各进程相同（不含标签、修订号、类型编号、地址；算子按 URI 与语义键，常量按类型与值），模块缓存与算子定义的键用它。`Target` 类不落盘，后端各有编译缓存。种类的 `encode`/`decode` 给值一个可移植的文本形式，供检验与需要自己保存的属主使用。

## 7. 调试与测试

`camel inspect --facts <程序>` 为前端的程序算出每个种类并每个事实打一行 `FACT {json}`，含印记。`test::facts*` 系列的遍与计划检验登记簿与存储规则、事实随 `std::cxx::inline` 与 `std::opt` 的失效；`scripts/check-arrangeable.mjs` 把 `core.arrangeable` 在整个用例树上的答案按节点种类与算子汇总。
