# 执行关系

这一篇回答：各后端执行同一张图时共同要知道的事实由谁算、算什么、怎样缓存；重复、尾调用、故障、等待、流的运行时规则怎样只写一份。读者是要改后端、或给执行关系加一项事实的人。后端见 [nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)、[prl.cn.md](prl.cn.md)；引用计数细则见 [values-memory.cn.md](values-memory.cn.md)，计划怎样安排帧槽的引用见 [slot-ownership.cn.md](slot-ownership.cn.md)。

## 1. 职责

程序的语义只由图定义（`../design-principles.cn.md` 2.3）。各后端与宏求值器执行同一张图，要回答同一批问题：哪些节点被用到、执行前等谁、分支与循环的区域怎样排、哪些调用在尾位置、故障沿哪些边传。各推一遍就是对同一张图的几份解释，边角分歧往往不改数、只悄悄丢掉一段工作。

所以这批问题只算一次：**执行关系**是图上的纯函数，结果叫**执行计划**（`ExecPlan`），按程序版本缓存。计划是后端之间的代码复用，不是后端必须遵循的中间层：语义以图为准，字节码、机器码、并行调度结构是后端再降出的派生物。后端与计划不一致时，错的可能是计划，以图的语义与对 `std::nvm` 的差分测试判断。后端先满足自己的目标，只共用本来就该只有一份的东西。

## 2. 边界与接口

- 计划的形状：`src/kernel/include/camel/runtime/exec_plan.h#ExecPlan`，声明在内核，因为内核的帧与引用计数要读它。
- 计算：`src/stdlib/std/exec/exec_plan.cpp#buildExecPlan`。事实种类 `std.execPlan` 由 `std::exec` 注册，经 `src/kernel/include/camel/runtime/exec_plan_store.h#setExecPlanKind` 交给内核；种类没注册时读者报错并点名缺的种类，不自己算一份。
- 读者：四个执行器、宏求值器、`std::cpp` 的发射器。
- 共用支撑在 `src/stdlib/std/exec/include/camel/execute/`：`graph_runtime_support.h`（`executionPredecessorsOf`）、`node_dispatch.h`（唯一按节点种类的分类 `nodeActionOf`）、`operator_call.h`、`fault_propagation.h`、`loop_frame.h`。


## 3. 不变式

1. 计划只读，几个线程共用，不加锁；两次计算同一张图得到同一个 `topo`（`samePlanAs`），其余表是图与 `topo` 的函数。
2. 计划里没有后端的运行状态；后端状态以计划为键、持弱引用，查到项而计划已不是同一个时丢弃。
3. "执行前等哪些前驱"只有 `executionPredecessorsOf` 一份列举（控制输入、数据边含 `with`、同步边、顺序边）；"一个位置产生的值在哪里"只有 `positionValueAt` 一处回答；"节点是否被故障挡住"只有 `faultGateSkipsNode` 一处判断；引用计数行只有 `applyRefEntriesAtPosition` 一个执行入口。
4. 顺序执行的后端对语言没有规定先后的效应给出同样的先后。
5. 重复交出的值就是各轮的值按位置排成的序列，后端选并发或按需执行，值必须相同；一轮的规则只有 `loop_frame.h`、`loop_driver.h` 一份，加快某种形状在这两个头里展开。
6. 轮数槽是循环状态机的全部控制：非负是已做轮数，-1 是已停；离开分支只在 -1 时执行，所以循环的引用归还行恰好执行一次。
7. 尾位置只在计划里定一次，后端不再组合；尾调用不使栈增长、不计递归深度，一次尾调用里引用计数的行只执行一遍；调用之后还有非 `GATE` 的节点就不是尾调用。
8. 同一输入每个后端报同样的故障（种类、消息、位置）；同时有几个报规范顺序里第一个（原则 10.4）；不依赖故障的效应在每个后端上同样发生。
9. 失败值 `T!` 是普通值，沿数据边流动，不触发故障传播；一个依赖不被执行只有一个原因：它依赖的计算出了故障。
10. 故障交出或终止的路上，每一层先归还循环、再还帧、再恢复深度，后进先出，不漏；允许转换成错误值的故障是白名单（`isIsolatableFault`），新增诊断种类默认不转换。
11. 边界只有 `try` 块的子图一种，按图上记的 `GraphExitBehavior` 处理，不按调用名字猜；跨边界的调用不作尾调用。终止前先刷出标准输出、释放外部资源再写诊断，每条诊断只写一次。
12. 一个运行只有一个钟，`now()` 与等待读它；到达不早于截止，重叠的等待共享一次取走；运行结束时表里不留项；调度器要在等待处停下，必须同时有 `arrivesLater` 事实与到达钩子，事实缺失读作"不延后"。
13. 定义一个流不执行任何东西；一条流被几处消费各开各的活动；先跑与共享只在观察不到时做；一个活动同一时刻只在一个线程上执行，元素先后保持。

## 4. 关键数据结构

**`ExecPlan`** 是一个图版本上的完整、不可变的值：

- `topo`/`ExecStep`：执行序；`PICK` 在序里出现两次，头选臂、尾汇合。`ExecBranch` 给头尾位置、各臂入口与末尾、"走了哪条臂"的槽，后端只读这里。`ExecJoin`/`ExecJoinSegment` 给 `JOIN` 各段的范围、结果槽与是否摊开。
- 调用记录：被调图编号（`directCallTargetIds`）、实参槽（`directCallArgSlotsOf`）、形参槽（`calleePortSlots`）、`isTailCallAt`、是否越过故障边界（`crossesFaultBoundaryAt`、`exitTypeAt`）、形参是否接收失败值（`directCallParamIsFallibleAt`）。被调者的信息经建计划时交入的 `calleeOf` 取，计划的计算只锚在一张图上。
- `ExecLoop`（第 5 节）；区域与分叉点（`plan_regions.cpp`、`fork_points.cpp`，只给并行后端读）；内存部分（`StorageReuse`、`lastUseOf`、`refEntriesAt` 等，计数行的规则与静态核对见 [slot-ownership.cn.md](slot-ownership.cn.md)）；`operatorUriFor`；`ExecNode`/`nodesOfTopo` 按需交出，由后端自己持有。

**缓存**：程序版本是图连同环境表；环境表换了绑定，读过它的计划与代码要重新链接，其余沿用。计划第一次有人要时从冻结的图算出，随图版本保存。热路径用 `execPlanAtVersion` 读帧布局记录（`src/kernel/include/camel/core/frame_layout.h`）里的一份不可变发布：计划的一份共享与读它时的环境表代数放在同一条记录里，整条一次原子发布，读者只读一次记录指针、计划和代数都从这条记录取，不会把旧代数的计划配到新代数上；环境表代数变了在每布局一把的填充锁下重新取一份，旧记录随版本留到图释放。后端键在地址上的表（`FastVmVersionState`、`ResolvedOpers`）项持计划的弱引用，因为地址会被图空间交给下一个版本。

闭包程序由（图版本，环境表）定：经函数值的调用每次问 `closureProgramFor`，图版本上装的那份记录（`ClosurePrograms`）把环境编号对到程序，是一份建好后整条原子发布、旧记录留到版本死的不可变表；命中只读它，不加锁、不查哈希，记录里没有这个环境编号才进上下文的闭包缓存（`ClosureProgramCache`）取锁。记录随图版本释放一起消失，被释放的版本由缓存锁内的慢路径在下次取锁时清掉。

**`positionValueAt`**：`Own`（节点自己的槽）、`Forwarded`（`GATE`，值是第一个普通输入的槽）、`AtAnotherStep`（分支头，值在汇合处写进它的槽）、`NoSlot`（`PORT`，槽属于绑定它的区域，位置不执行）。后端与字节码编译器问它，不按种类列举。`rowsRunAtRegionExit(kind)`：`LOOP`、`EACH` 的引用计数行在重复离开时执行一次，其余在节点执行之后执行。

## 5. 重复

`loop`、`each` 在图里是区域形式的节点：条件区域、可选的 `if` 过滤区域、体区域与节点本身是计划里连续的一段（原则 4.2、4.3）。`ExecLoop` 的语义分量：

- 位置 `begin`、`testAt`、`condEnd`、`position`，条件区域是 `[begin, condEnd)`，体是 `[condEnd, position)`；`loopEventsAt(i)` 列出位置上要先做的事件（外层在前）：`Begin`、`Test`、`Filter`、`End`。
- 状态与收集：`stateCount`、`collectionCount`、`LoopLayout`（分量的下标从记录取，不自己加偏移）。体末尾是只有 `LOOP` 读的元组构造且各分量都是体自己算的值时，状态按分量保存，那个构造标成不执行（`elidedAt`）。交出流的循环，序列只被取最后一项（`last`、`last_or`）或只被问长度、且状态的数量就是每轮位置的数（不收集、`positionCount` 为零）时也按分量保存（序列的用途取计划的序列用途事实 `loopDeliveredSequenceAsksLastOrCountWith`）：值元组只在循环开始时造一个、留在状态槽，每轮结束时从分量更新，轮的值就是这个元组（`roundValueSlotOf`），所以一轮不造一个元组；取首项、或位置只暴露部分状态的读者不走这一形态。只留最后一轮收集值的循环（`lastOnlyCollections`）在各格都是状态分量本身或头声明的那几个分量组成的元组时也按分量保存（`lastOnlyEntryKind`、`lastOnlyEntryField`）：轮的值元组与那个元组构造都不执行，那一格在轮结束时写入这轮的状态、离开时按最后的状态重写，所以没有一轮的循环交出空数组。`handedStates` 的某位表示该状态初值就是这一轮要覆写的值，原地更新。
- 迭代空间：数组按轮号取；整数区间取 `from + 轮号`，从不造出区间的数组；流空间用 `cursorSlot`，是这次消费在帧的活动表里的下标，不是帧槽也不是指针；几条序列并排时每个流分量各有一次消费，任一条结束就结束。
- 交付：`delivers`（值类型是流）时走法只写出配方，轮次由消费者执行；`handsOutARun` 时一轮的值留在 `roundValueSlot`、不收集，由活动逐个交出；`terminalRecord` 表示值是 `(终值, 已交出的轮数)`。
- `EACH` 去掉状态、加汇合方式：`Position`、`Keep`（条件成立的轮按原序保留）、`Arrived`（按完成顺序保留）；带 `if` 的有一条只为测试"还有没有下一轮"的守卫记录。

事件是 `loop_frame.h` 里的 `loopBegin`、`loopTest`、`loopFilter`、`loopEnd`；离开时（轮数 -1）收紧收集数组、写回按分量保存的状态、执行 `applyRefEntriesForLoopExit`。收集数组是循环跨轮保留的唯一的值，写进它耗尽内存时报在循环上。逐节点后端在每个位置调 `stepLoops`；字节码用 `LBEG`、`LTST`、`LEND`；`std::jit` 经 `jitHelperLoop*` 辅助函数执行同样的函数；宏求值器在 `roundDone` 里按 `--max-static-rounds` 数轮。

**故障与放弃**：循环自己的输入没有值时，`Begin` 把整段标成没有值、不开始任何一轮；条件、过滤或体的结果没有值时，轮数写 -1、`LOOP` 标成没有值（条件区域里别处记录的故障也算，`loopConditionFaulted`）。运行因故障向外展开时走不到离开分支，故障路径在释放帧之前调 `releaseWithOpenLoops`（或 `giveBackOpenLoopsOfEveryFrame`），补做 `applyRefEntriesOfOpenLoops`；先归还后还帧的次序不能拆开。

## 6. 尾调用与递归上限

调用的值就是图的结果（`tailValueRef`，沿只转发值的 `GATE` 找到真正算出值的节点），且之后的序里只剩 `GATE`（`tailAnchorOk`）；尾值是分支时，一条臂的结果经转发落在这个调用上且此后什么也不做，也是尾位置（`directCallFeedsTailBranch`）。`isTailCallAt(i)` 合并两半，`FUNC` 与 `CALL` 都参与。

- 出口把故障变成错误值的图（`FaultsBecomeErrors`）自己的体里不做尾调用，被调者的出口是这样的边界也不是；`CALL` 的被调者运行时才知道，后端解析出目标后问同一件事。


**递归上限**（`src/kernel/include/camel/execute/limits.h`）：数同时打开的、不在尾位置的调用，直接写的、经函数值的、高阶算子为元素发起的都数，尾调用与入口那一次不数。默认 1000，`--max-recursion-depth` 改；栈将满与计数到限是同一个诊断 `MaxRecursionDepthExceeded`，检查在调用之前、位置在调用处。数的是图上真的存在的调用，遍把调用内联掉同一程序就能多跑一层。

解释器的帧池跟着这个上限定大小（`src/kernel/execute/limits.cpp#framePoolBytes`）：每层按 4 KiB 算，不小于默认上限对应的大小，最多 256 MiB。帧很大的函数可能在计数到限之前先用尽帧池，报的是同一个 `MaxRecursionDepthExceeded`：对写程序的人，两者都是递归太深。

## 7. 同步与故障

**同步**没有运行时状态：先后是图上的同步边与顺序边，计划把它们排进执行序。`GATE` 是"值加同步前驱"的锚点，值原样放行，不能删、不能被它的输入替换。原地更新是计划的决定：把"读排在更新之前"的顺序边加在图上，读若依赖更新的结果排不到前面，这个状态保持复制。

**故障沿依赖传播**（原则 3.6）：依赖故障的计算不执行，不依赖它的照常执行。故障记在帧上：`src/kernel/include/camel/core/error/fault_state.h#FaultState` 在第一次出故障时才造，含这次激活产生的故障（故障、产生处、节点、序号）与"没有值的节点"位图，没有故障时帧上只是空指针；并行时每个拿走的段持局部状态，在 `JOINCHAIN` 汇合处并入帧，不共写。内建算子产生 `RuntimeFault`，调度器在节点处接住、补上产生处、`recordFrameFault` 记下后接着走；每个节点执行前问 `faultGateSkipsNode`。顺序边与控制输入不传故障，只有 `GATE` 的控制输入对 `GATE` 传。分支选择器没有值时头照常走，头到汇合之间全标没有值，汇合不交出任何东西；编辑块的 `graph:commit` 在帧上有任何故障时被挡住，块里的改动要么全进、要么全不进。

**出口**：从记下的故障里选规范顺序里最前的（`selectCanonicalFrameFault`，选真正产生的，不是因依赖被跳过的），按图的 `GraphExitBehavior`（`src/kernel/include/camel/runtime/graph.h`）处理：`PassOn` 经返回通道把故障与产生处交给调用者（不以 C++ 异常穿栈，故障的激活不发布返回值）；`Terminate` 由 `reportRuntimeFault` 记入上下文的运行时汇并终止；`FaultsBecomeErrors`（`try` 块子图）只描述不记录，由边界转成错误值。`MemoryExhausted`、资源极限、编译器缺陷不在允许转换集合里，以异常展开。每层在交出故障的路上归还循环持有的值、释放帧、恢复递归深度、通知观察者（`faultRaised`）。

**`try` 边界**：`try { … }` 在建图时成为自己的子图，出口行为写在图自己的标志里，建图器给它写 `FaultsBecomeErrors`；内联不把这张图溶进外层，因为把可能出故障的计算挪出块外会在应得错误值处造出故障。跨边界的调用分两层：

**出口携带的是体的值类型**：`FaultsBecomeErrors` 子图的出口 `GATE` 的 `value_type` 是体图交出的正常值 `T`，不是 `T!`；把它变成错误值并装成 `T!` 的是出口行为（`wrapExitResult`），块/函数声明写 `T!`，提交检查（`checkReturnValueType`）按 `faultIsolationResultType` 对照——出口的 `T` 与声明的 `T!` 不是不一致；普通 `try { … }` 同形（单值 `try` 的出口没有 `GATE`）。

- 语义层是内核的 `runAcrossBoundary`（`src/kernel/execute/fault_isolation.cpp`）：开边界、执行后端交来的激活、把可转换的故障变成错误值（`faultToExitError`）、把正常值装成 `T!` 的成功形式（`wrapExitResult`，已是 `U!` 不再加一层）。四个后端都调它，转换与装箱只写这里。
- 激活是各后端自己的：取帧、记下这一次进入的起点（自己的根帧，或进入时帧池顶的位置；回卷只归还这次进入自己打开的帧与循环，别的进入的帧不动）、线程与帧的释放。允许转换的是程序自己计算的故障、算子拒绝其操作数、`fail` 造的 `ProgramFault`；资源极限取决于机器而不是程序，照常穿过边界。边界里 `var` 写过的不回滚，已输出的不撤回。

## 8. 时钟与等待

等待是时钟的到达（原则 3.3）：`time::until(t)` 在时钟到 `t` 时到达，只保证不早于 `t`；不同轮的等待可重叠；测试可换虚拟时钟。所以等待是到达表里的一项，不是调用者自己的睡眠。

**`ArrivalTable`**（`src/kernel/core/arrival_table.cpp`）属于一个 `Context`，项按截止时刻升序持有。`waitFor(deadline)` 阻塞型；`registerWait(deadline, onArrival)` 回调型，给能在节点处停下的调度器，返回不复用的 `WaitId`，回调不得阻塞、只记下到达并让续行可运行，截止已过则返回前就回调；`forget(id)` 撤销未取走的项。真实时间下驱动线程睡到最早截止，一次读钟取走所有到期项；虚拟钟从 0.0 起，只在调度器没有可运行节点时由它调 `advanceVirtualClock()` 前进到最早截止并取走那一刻到期的全部项。`ClockRunScope` 包住一次运行，嵌套共享最外层模式；`endRun` 清掉未取走的项，阻塞型等待者以运行结束时刻作答并被唤醒。

**算子接到表上**：`time::now` 读 `ctx.arrivalTable().now()`，取一个时刻既读又写时钟，等待只读时钟（`src/stdlib/time.cml` 里 `now` 是 `uses [clock, var clock]`，`until` 是 `uses clock`；不合并、不折叠）。`time::until` 的内核阻塞，`waitFor` 前建 `mm::BlockingWaitScope` 告诉回收器。能停下的调度器靠语义事实 `arrivesLater`（`src/kernel/include/camel/core/operator_semantics.h`）与到达钩子 `ArrivalHook`：钩子从实参形成 `ArrivalRequest{deadline}` 而不跑内核，实参有问题时抛的故障与内核相同。建图器对没有任何东西用到的等待发警告，判据读 `arrivesLater`。


## 9. 流的运行时

流是重复区域在时间上铺开的那一面（原则第 5 节）。**配方**是流的值，内核里一种计数的值 `Stream`（`src/kernel/include/camel/core/rtdata/stream.h#Stream`），只带配方、不带运行状态，五种 `Stream::Form`：`Sequence`、`Region`（生产者：图版本、构造在计划里的下标、程序、捕获的值）、`Join`、`Try`（持子配方）、`Failed`（`try` 的体在交出流前就出故障：一个失败元素后结束）。创建配方只复制捕获的值，不记任何激活。

一次消费从配方开出一个**活动**，归属于拉取它的那次激活，所以流定义在块里还是块外不改变含义。`StreamActivity` 是持有者能问活动的全部：`resume()`、`done()`、`delivered()`、`fault()`、`endedWith()`、`handover()`、`deliveredRounds()`；状态是后端的。区域配方的生产者由执行消费者的后端打开，后端装入开启函数（`setRegionOpener`），内核不认识任何后端。活动拥有它的运行持有的帧（暂停的生产者比之后开的帧活得长，帧池后进先出），放掉活动是释放这些帧的唯一出口。

**拉取**：`resume()` 回答 `Element(槽)`、`End`、`Fault`（流在此以故障结束，消费者读这个位置的那一轮得到没有值）、`Pending`（只在按键分组的路由里）。`Sequence` 的拉取是下标加一，元素由消费者按下标取；终值"有没有"由 `deliveredRounds()` 是否非零判定；`handover()` 后本层之前已交出的个数并入子活动（`addPriorRounds`）。


**生产者的暂停**：外层遇到出口为流的构造、`JOIN` 或函数调用时只在节点的槽里放配方，计划预先算好捕获槽位；配方持有的捕获值对原地更新是一次额外的持有，计划按"装进别的值"处理；出口为流的区域没有尾位置。各后端让活动在交出元素处停下，下一次拉取接着走。`JOIN` 的段活动在出口是一串时开子活动逐个要；**最后一段摊开时把子活动直接交给消费者**（`handover()`、`FrameActivities::replace`），所以递归生成器深度为常数。每次拉取在原生栈上嵌套一层，计入递归上限。

**按需与先跑**：`std::nvm`、`std::fvm`、`std::jit` 严格按需，不预取不缓冲（原则 3.1）。`std::prl` 在同一路径上做驻留执行（[`../execution/scheduling.cn.md`](../design/execution/scheduling.cn.md)）：先跑是与分叉同队列的一种记号，只对可自由安排的轮次（纯、不读本程序里被写的资源、不出故障、已知终止，由内核谓词对体区域问一次，记为 `ExecLoop` 上的事实）；带效应的轮次只在被拉取时执行；元素进有界队列，提前停下的先跑结果丢弃，看不出来；纯的流被几个消费者同时打开时可共享一个活动，正确性不依赖共享。窗口 W 是实现常量，不是语义。

**流的故障与 `try`**：生产者在第 k 个位置出故障，流在还没交出的第一个位置以这个故障结束，之前的元素不受影响。`try` 块的值是流时由块替消费者拉取并逐位置转换：`Try` 配方的活动把子活动答 `Fault` 的位置转成错误元素（子元素不是 `T!` 时先装成成功的一臂）后 `End`，值类型是 `T!..`；体在交出流之前就出故障则交出 `Failed`。"起源在块里"按拉取它的那次激活判定。

## 10. 与相邻组件

- 向下：内核的图视图、事实存储、算子记录：[graph-store.cn.md](graph-store.cn.md)、[facts.cn.md](facts.cn.md)、[operators.cn.md](operators.cn.md)。
- 向上：[nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)、[prl.cn.md](prl.cn.md)；`std::cpp` 发射器见 [host-tools.cn.md](host-tools.cn.md)；引用计数与帧见 [values-memory.cn.md](values-memory.cn.md)。
- 设计依据：[原则](../design-principles.cn.md)、[`../execution/execution.cn.md`](../design/execution/execution.cn.md)、[`../design/evaluation/errors.cn.md`](../design/evaluation/errors.cn.md)、[`../evaluation/concurrency.cn.md`](../design/evaluation/concurrency.cn.md)、[`../design/structures/repetition.cn.md`](../design/structures/repetition.cn.md)、[`../structures/join.cn.md`](../design/structures/join.cn.md)、[`../design/streams/streams.cn.md`](../design/streams/streams.cn.md)。
