# 参考执行器与宏求值器

这一篇回答：`std::nvm`（参考执行器）怎样读执行计划逐节点执行，宏求值器作为同一套里的另一个后端边界在哪。读者是核对后端与参考不一致的人，或要让它们多支持一类节点的人。

## 1. 职责

`std::nvm` 是语义的参考（原则 10.2）：其余后端与 `std::cpp` 生成的程序都与它逐字节对照。所以它按计划的序一个节点一个节点地做最直接的事，逐个阻塞，不追求速度；为快而加的机制不放进它。

宏求值器执行 `#macro` 函数：参数在图上已是常量的调用，在流水线上由写下的遍展开，结果写回图成为常量（原则9.8）。它复用同一份执行关系、节点语义与算子实现，所以算出的值与后端在同一表达式上算出的相同；不一致时以图的语义为准，错的是求值器。执行计划是各后端共用计算的缓存，不是必须遵循的中间层（[exec-relation.cn.md](exec-relation.cn.md)）。

## 2. 边界与接口

- 代码：`src/stdlib/std/nvm/nodevm.h`、`src/stdlib/std/nvm/nodevm.cpp#NodeVMSchedPass`；宏：`src/stdlib/std/macro/` 下 `macro.cpp`（编排）、`scan.cpp`（找候选）、`eval.cpp`（求值）、`rewrite.cpp`（写回）、`runtime.h`。
- 读：`src/kernel/include/camel/runtime/exec_plan.h#ExecPlan` 与 `src/stdlib/std/exec/include/camel/execute/` 下的 `node_dispatch.h#nodeActionOf`、`loop_frame.h#stepLoops`、`operator_call.h`、`shaped_operators.h`；不读语法树、不调编译器。
- 入口：`apply`（执行根图，把 `main` 的值交给上下文定退出码）、`applyFrom`；`callGraph`、`callFunction`（给不持有整个程序的调用者：Camel 写的遍、规则条件、语言绑定，经 `CAMEL_GRAPH_CALLER` 登记成内核的图调用者，内核不认识这个后端）；`openRegion`（为流配方开一次消费，经 `camel::core::exec::setRegionOpener` 登记，见 [exec-relation.cn.md](exec-relation.cn.md) 第 9 节）。
- 宏求值失败以运行时故障 `MacroEvaluationFailed` 报告，流水线照常终止。

## 3. 不变式

1. `std::nvm` 严格按计划的序执行，没有并发与提前执行；所有后端对同一算子的故障行为与计数一致，不一致时先以图的语义判错在哪方。
2. 栈式帧后进先出释放；任何异常路径先释放尾帧与根帧再向外抛，递归深度在边界处恢复。
3. 被故障挡住的节点（含分支尾）不读从未被写过的槽；故障沿数据边与同步边传，不沿顺序边传。
4. 安全点只在图的边界与循环的每一轮之间（`mm::safepoint`）。
5. 宏调用的值与后端在同一表达式上算出的相同：同一份执行关系、节点语义、算子实现、循环与故障规则。
6. 宏求值不改写被读的图：重写只作用在事务的草稿上，提交一次发布；一轮之内先求完全部候选再应用重写，求值与草稿不同时存在（求值经安全点，回收器会移动值，草稿里的槽拷贝没有根覆盖）。
7. 超限是失败：嵌套深度（`--max-macro-depth`，默认 64）与循环轮数（`--max-static-rounds`，`src/kernel/include/camel/execute/limits.h#staticRoundLimit`，`std::macro` 与构建期求值共用同一个上限）都有上限，不挂起流水线；构建期只顺手算的已知调用超过轮数上限时留给运行时，不报错。
8. 宏求值器的调用走与其他后端同一条调用边界：进帧时 `prepareCallFrame`（调用者调用前的行、再被调形参的进入行；运算符把借来的实参交给函数值时用 `applyBorrowedIncomingFormals` 先为计数的形参取引用），返回时 `finishCallResult` 处理结果槽：返回行把字和它所持的那份引用一起从被调槽取出（`Frame::takeSlot`），调用者结果槽写入时结清旧值、接过字，不另取引用；丢弃的结果在这里把那一份交还（原生入口的结果自带一份、丢弃时同由它交还），正常出口在放帧前 `releaseHeldCounts(true)` 交还帧上还持有的计数（形参的预取副本、闭包捕获），异常路径照旧交还全部。宏求值不走这条边界，计数模式下调用者的取回与释放就对不上：调用前该留的没留、返回后该还的多还，形参的副本也没有人持有。


## 4. 关键数据结构

- **`NodeWalk`**：一次走一张图的全部局部状态：图、帧、程序、计划与节点记录（`nodesOfTopo`）、已解析算子表、序中位置、分支与循环的行走状态（`tillPos`、`skipPos`、`mergePos`、`enclosingArms`、`resumedLoop`）、融合组延后表、尾调用的两个帧。它是对象而不是局部变量，为的是走法可以在中间停下再接着走（流的生产者靠它）。
- **帧**：`FramePool` 栈式分配；一次 `call` 持有根帧加至多两个尾帧（`tailLow` 在下、`tailHigh` 在上），当前帧总是这三个之一。尾调用到已占有尾帧的图则切换过去，自递归改写当前帧，否则暂存实参、释放尾帧、重取；退出按 `tailHigh`、`tailLow`、根帧的次序释放。
- **`ResolvedOpers`**：每版本一张已解析算子表，以计划为键、持弱引用。
- **`RunPrograms`**：本次运行涉及的程序；冻结的图按编号引用被调者，编号只在携带它的程序里有意义，函数值自己说明它的程序。
- **策略**：每个位置要后端做什么由 `nodeActionOf` 一处分类，`std::nvm` 与宏求值器各提供策略，经 `dispatchNode` 接上。
- **宏的三层与一个事务**：找候选（`collectMacroCandidates`，只记直接调用、经函数值调用与带宏标记的算子节点的位置）；求值（`MacroEvaluator::tryEvaluate`，参数都是静态值才执行，否则留着，是常态不是失败，下一轮可能变成常量）；重写（`applyMacroRewrite`，把值物化进草稿；宏调用若是 `sync` 块里的语句，放 `GATE` 顶替它在链上的位置）。提交后开始下一轮，直到某轮无变化，只报最后一轮的失败；每个 `MacroEvaluator` 属于一轮，结果不带进下一轮。求值器持有的程序用 `ProgramHold`（`src/kernel/include/camel/runtime/graph.h`）根住。

## 5. 参考执行器对计划的读法

对 `topo` 里每个位置，要求如下：

- 分支：选定臂之后臂外的位置跳过；`selectRuntimeBranchArm` 把臂序号写进计划给的选择槽；分支尾按选择槽取臂的结果槽写成分支的值。
- `JOIN` 与交出流的重复：不执行段与轮次，把配方写进节点的槽后跳到构造末尾，由消费者拉取时执行；走的恰是这个构造的生产者走法则不跳。
- 循环：每个位置先调 `stepLoops`；回到一轮开头时不重新开始这个循环与外围正在中途的循环。
- 位置的值不在节点自己槽里的种类，按 `positionValueAt` 回答，不按种类列举；`elidedAt` 标出的节点不执行。
- 故障门：执行前问 `faultGateSkipsNode`；被挡住的分支头照常走，被标记的分支尾不执行。故障不让走法停下，走到末尾时由 `finishFaultedExit` 按规范节点号取第一个故障、按出口行为处理（[exec-relation.cn.md](exec-relation.cn.md) 第 7 节）。
- 调用：直接调用按 `directCallTargetIds` 取被调图、`directCallArgSlotsOf` 搬实参；函数值调用由 `fillFrameForIndirectCall` 填帧；非尾调用在调用之前检查递归余量（`requireRecursionRoom`）；被调图出口是故障边界时调用在被调者自己的活动里作答；尾调用见 [exec-relation.cn.md](exec-relation.cn.md) 第 6 节。调用被调者之前同样问输入里有没有被调者不接收的失败值。
- 引用计数行经 `callOperator`、`runNode` 执行（`LOOP`、`EACH` 与转发的 `GATE` 除外）。

## 6. 宏求值器怎样执行

读计划，与具体后端无关：按 `topo` 逐位置执行，先问 `positionValueAt`，节点按 `nodeActionOf` 分类；分支、循环（`stepLoops`）、`JOIN` 与 `std::nvm` 同一读法；形状算子走 `runShapedOperator`，与其余算子一样经 `callOperator` 走自己位置的行：构造把计数成员留给那些行装（读出的成员由算子取一份引用），所以形状算子写完自己的槽之后行才执行；其余按 `ExecPlan::operatorUriFor` 取出经 `callNativeOperator` 执行；按调用形状调用函数值参数的算子由算子表登记的 `OperatorTable::elementCalls` 决定，求值器不按名字列举，说不出的按名拒绝。调用与返回按第 3 节第 8 条走共享的调用边界，不另有一套计数行；其余节点经 `runNode` 走自己位置的行。回收器的安全点在每个静态算子之前、每次进入函数与每个节点处。

## 7. 与相邻组件

执行关系、重复、故障、流：[exec-relation.cn.md](exec-relation.cn.md)；字节码与机器码：[fvm-jit.cn.md](fvm-jit.cn.md)；并行：[prl.cn.md](prl.cn.md)；引用计数与帧：[values-memory.cn.md](values-memory.cn.md)；宏作为遍：[passes-rewrite.cn.md](passes-rewrite.cn.md)。设计依据：[原则](../design-principles.cn.md)、[`../execution/execution.cn.md`](../design/execution/execution.cn.md)。
