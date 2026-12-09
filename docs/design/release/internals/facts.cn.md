# 事实：从图推出的东西放在哪里

## 1. 为什么有这一篇

从图推出来的东西很多：一个节点的形状、能不能出故障、能不能挪动，一张图的效应与资源足迹、执行计划。每个读者各算各的、各留各的缓存，缓存就会在边角上互相不一致，也没人知道什么时候该作废。目标架构的约定是：派生数据只放在两处，事实存储与执行计划，而执行计划本身也是一种事实（`docs/design/architecture/README.cn.md` 2.1；设计组 `graph-model/storage.cn.md` 第 6 节）；图的版本里不写任何派生数据，不缓存解析好的算子实现，不挂扩展槽。

读者为什么关心：写遍的人要知道一个信息读得到还是要问事实；写新分析的人要知道把它登记成一个"种类"，而不是自己存一份；改图的人要知道一次改动让哪些事实作废。

## 2. 什么是一个事实

事实是一个声明过的函数，输入是图（经 `GraphView`），输出是值。接口在 `src/kernel/facts/include/camel/facts/facts.h`：

- **种类**（`KindInfo`，用 `registerKind<T>(Kind<T>{…})` 登记）：键 `属主.名字`（`core.shape`、`std.execPlan`，属主前缀只归该属主）、版本、值的 C++ 类型、`Class`、`Scope`、`Dependence`，以及钩子：`compute`（算值，同时是校验器：`Store::verify` 重算并比较）、`merge`（部分的并是并的值，写了它才算"分析"而不是"缓存"）、`print`（必写，`camel inspect --facts` 用它）、`encode`/`decode`（成对，只给内容类与派生类）、`anchorsIn`（批量计算时去哪些锚点）。同一个键、同版本同类型同类别再登记一次得到同一个种类编号（模块装了两次）；其余不同的登记被拒绝。
- **类别** `Class`：`Content`（图的内容本身，如程序授予的数值许可，每次从视图读，不存，不会过期）、`Derived`（能推出的，带印记存着）、`Target`（还依赖目标，带目标散列存在进程里，核心不落盘，后端自己有编译缓存）。
- **范围** `Scope`：`Node`、`Graph`、`CrossNode`、`CrossGraph`。
- **锚点** `Anchor`：（图的值，节点），节点缺省为整张图。锚点是图本身而不是视图：视图按需造，地址不代表图。一个事实可以有多个锚点。

存储 `facts::Store` 是每个上下文一个（`Context::factsStore()`），按图的值建键；图结束时自己通知存储（`forgetGraph`），所以"图没了"与"以它为键的项没了"是同一件事。对读者：`obtainValue`（有就取，没有就算）、`getValue`（只取）、`probe`（问一次读到什么：`Absent`、`Valid`、`Revalidated`、`Stale`）、`putValue`、`invalidate`、`verify`。同一个（种类，锚点，印记）只算一次，其他线程等着复用；多线程可以同时查。

## 3. 失效：事实自己说读过什么

一个计算把它读过的东西记进 `ReadLog`：节点（读的是节点自己的内容）、区域的成员关系、解析过的名字与它们绑到的图、问过的算子记录。这份记录 `Reads` 就是存下来的印记，事实在其中一项变了才失效，图在别处变了不动它。

- `Dependence::Reported`：按上面的记录判断。节点与区域的版本由属主在 `GraphAccess::nodeVersion`、`regionVersion` 里给出（冻结图的节点版本是 `GCGraph::nodeContentHash`）；属主给了，节点没变而图的修订号变了，读到的是 `Revalidated`（还有效，只换印记）；属主没给，读过节点或区域的事实按保守规则随图失效。一个读了"别人怎么用这个节点"或其他无法逐节点版本化的东西的计算，标 `uncovered`，同样退回保守规则。
- `Dependence::Anchors`：保守规则：锚点图或它能到达的图（被调、嵌套、静态函数值，任意深）有任何变化就失效。事实用的是图的标签与修订号（`graphIdentity`、`graphRevision`，见 `graph-store.cn.md` 第 2 节），不用地址，因为提交会编码出同一标签的新对象。
- 问过算子记录的事实，印记里还有算子登记簿的世代；记录在事实算出之后补全了，答案可能变。
- `perObject` 的种类：值里有指向图对象的指针（执行计划），图对象结束时它随之丢弃，不迁移到新版本。

**存储怎样拿到图**：存储不知道图有哪几种形态，由属主在建存储时交 `GraphAccess`：怎样得到视图、图的标签、版本、节点版本、被调者、以及事实槽怎样写。冻结图的事实长期复用；会话（草稿）的事实随会话丢掉，因为它们读的东西不比会话活得久。

**事实槽**：已冻结的图为每个种类留一个槽（`camel/runtime/fact_slots.h`），图级事实的槽里直接是值，节点级事实的槽里是按节点编号的稠密数组。读者拿着图时一次索引就取到上次的答案。存储写槽、在释放值之前清槽。图一次也没被问过事实就一个表也没有。

## 4. 现有的种类

框架 `camel::facts` 登记的：`core.arrangeable`（节点；"纯、无外部效应、不出故障、会终止"四项与它们的合取，要把节点移到别处的遍问它）、`core.controlRegions`（图；哪些区域是控制区域及其拥有者）、`core.shape`、`core.permissions`、`core.instance`、`core.reorder`（`src/kernel/facts/core_kinds.cpp`），以及模块登记的 `std.execPlan`（`src/stdlib/std/exec/exec_plan.cpp`）与用户用 `fact` 声明登记的 `user.fact.<键>`（`src/stdlib/rewrite/fact.cpp`，`with` 实参与类型实参都进键）。

`Context::facts()` 返回的是另一个存储 `runtime::fact::FactStore`（`camel/runtime/facts.h`），按（图标签，节点）与种类建键，印记是被锚点图的 `(标签, 闭包修订号)`、需要时的声明世代与目标散列、`Cone` 种类的锥散列；`core.effects`、`core.nodeEffects`、`core.regionEffects`、`core.operatorEffects`、`core.loopDomain`、`core.resources` 登记在这里（`src/kernel/runtime/core_facts.cpp`）。闭包修订号是从图可达的所有（标签，修订号）的散列，所以改一个被调图会让它的调用者的事实也失效，这是保守规则。两个存储互相不知道，一个事实只会在其中一个里；读者问谁，看这个种类登记在哪里。

不在存储里、各自留在算它的代码里的派生数据：使用索引（`GCGraph::uses()`，冻结图第一次问时建）、规范顺序与编号（`canonical.cpp`）、写法的类与同余（`writings.cpp`，见 `rewrite.cn.md`）。它们是图的版本对象上的缓存，随对象一起消失，不承担身份；要不要改成登记的种类，判据是计算是否经存储的视图走、是否能说出读了什么。

## 5. 执行计划

执行计划是一个事实：`std.execPlan`，范围是图，只对冻结图有（草稿问它得到"没有"）；有多种写法的图没有计划，问它是错误。读者问的是 `execPlanOf`（`camel/runtime/exec_plan.h`），不碰图的字段，也不自己算。种类编号由登记它的 `std::exec` 在程序装载时交给内核（`setExecPlanKind`，`camel/runtime/exec_plan_store.h`），内核因此不必写出这个键。

计划里有：活节点的执行序（只含出口依赖到的节点）、每条臂与每个循环区域的入口、直接调用的被调者与实参槽位、帧布局与槽位分配、哪些调用在尾位置。顺序后端用这个执行序，并行后端按边排；字节码、JIT 的中间表示、并行调度器的任务结构都是计划之后的降级产物，状态归各自的引擎，不进计划。计划是一个整体不可变的值：运行时才知道的东西不写进去。

## 6. 落盘

事实可以带着缓存走。`src/kernel/include/camel/runtime/fact_persist.h`：

- `portableGraphHash`：一张图连同它下面一切的内容散列，各进程相同（不含标签、修订号、类型编号、地址；算子按 URI 与语义键，常量按类型与值）；
- `exportFacts`：把根下每个有效的、会编码的派生事实与内容事实导出成 `PortableFact`（种类、版本、按名字与节点的锚点、被锚图的散列、编码值），一行文本，`parsePortableFact` 读回；
- `importFact`：核对种类、版本、图与散列后解码存入；内容类只与图比较。

`Target` 类不由核心落盘。

## 7. 调试与测试

`camel inspect --facts <程序>` 为前端的程序算出每个种类并每个事实打一行 `FACT {json}`，含印记。`test::facts*` 系列的遍与计划检验登记簿与存储规则、事实随 `std::cxx::inline` 与 `std::opt` 的失效、落盘往返。
