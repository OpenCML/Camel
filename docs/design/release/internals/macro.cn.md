# `std::macro`：宏调用的求值器

## 1. 为什么

`#macro` 函数是在程序运行之前、由流水线上写下的一个遍展开的函数：它的参数在图上已经是常量时，调用就被执行，结果写回图里成为常量，交回剩下的图（[backends.cn.md](../backends/backends.cn.md) 第 1 节、原则第 8 节）。这不是编译期：它是一个用户写下的普通遍，执行时效应照常发生（记在运行效应的轨迹里，阶段标为 `macro`），求值失败按运行时故障处理，循环有轮数上限。

宏求值器是一个后端，不是另一种语义：它复用各后端共用的那份执行关系计算（用到哪些节点、执行前等谁、区域、尾调用，缓存为执行计划，[exec-plan.cn.md](exec-plan.cn.md)）、共用的节点语义与同样的算子实现，所以在它里面算出的值，与之后由后端在同一个表达式上算出的相同；两者不一致时以图的语义为准（原则 2.3），错的是求值器。

读这一篇的人，是要改宏的展开顺序、或要让求值器多支持一类节点的人。代码在 `src/stdlib/std/macro/` 下：`src/stdlib/std/macro/macro.cpp`（遍的编排）、`src/stdlib/std/macro/scan.cpp`（找候选）、`src/stdlib/std/macro/eval.cpp`（求值）、`src/stdlib/std/macro/rewrite.cpp`（把结果写回）、`src/stdlib/std/macro/runtime.h`（模型）；公共头在 `src/stdlib/std/macro/include/camel/passes/macro/macro.h`。

## 2. 三层与一个事务

一次 `std::macro` 是一个对运行时图的重写事务，分三层：

1. **找候选**（`src/stdlib/std/macro/scan.cpp#collectMacroCandidates`）：在从入口可达的图的闭包里，记下所有可能是宏调用的节点：直接调用（`FUNC`）、经函数值的调用（`CALL`）与带宏标记的算子节点。只记位置，不判断；"参数是不是静态""要不要执行"归求值器。
2. **求值**（`src/stdlib/std/macro/eval.cpp#MacroEvaluator::tryEvaluate`）：只读当前的不可变图，按节点种类走三支：直接调用的宏函数（`tryExecuteDirectFunc`）、经函数值调用的宏函数（`tryExecuteIndirectCall`）、静态算子（`tryExecuteStaticOper`）；其余种类不是候选。参数都是静态值（常量，或是前面已展开的宏的结果）才执行，否则这个调用留着：这是常态不是失败，只在日志里记一笔（`-v` 可见），因为这一轮不是常量的调用，可能在下一轮——前一轮的展开造出了它的实参——变成常量。
3. **重写**（`src/stdlib/std/macro/rewrite.cpp#applyMacroRewrite`）：把求出的值物化进事务拥有的草稿里，原来的图保持只读；值是函数时，作为带着同样捕获变量的新代码绑定上去。宏调用所在的节点若是 `sync` 块里的一条语句，重写放一个 `GATE` 顶替它在链上的位置：值是工作的结果而不是工作，没有任何顺序边可以落在它上面，位置要靠门保住。

**一轮的次序**：先求完这一轮的全部候选，再应用全部重写，最后提交一次。求值与重写之间不能存在草稿：求值会经过安全点，回收器会移动这一轮的值，求值器用一个会被更新的根持有每个结果（`MacroEvalResult` 通过它读槽），而草稿里放的是槽的普通拷贝，没有任何根覆盖它。所以所有重写在最后一次求值之后应用，其间没有安全点。候选是已安装的图里的调用，同一轮的重写不改变它们，所以求值的次序不影响结果。

**轮的循环**：提交后用新程序开始下一轮，直到某一轮什么也没有改变。没有变化的最后一轮：还不是常量的调用留到运行时，由 `reportNotStatic` 记下；这一轮里失败的求值就是最终的失败，由 `reportFailures` 报告。只报最后一轮的失败：别的展开可能让现在失败的调用变得可求值。每个 `MacroEvaluator` 属于一轮，一个评估器的结果不带进下一轮——提交把静态的函数值克隆、旧的图载体退役，保留旧结果就是追踪还指着退役的图的函数。

**失败的报告**：算子的故障、宏的参数求值失败、超限，都收集成"一个调用一条原因"，失败的调用点是诊断的位置；一个故障带了好几个位置时每个位置各是一条拒绝，因为展开发生在编译时，一轮里的全部拒绝一次收齐，不在第一个就停；报告的是源码顺序里的第一个，其余作为它的相关位置。失败以运行时故障 `MacroEvaluationFailed` 报告，使流水线像任何一个遍运行时出错那样终止（原则第 8 节）。同一个调用同一段文字在进程里只报一次。

## 3. 求值怎样执行

求值器读的是计划，不是别的后端的状态，与具体后端无关。

- **按计划走**（`MacroEvaluator::executeGraph`）：对一张图的序（`topo`）逐个位置执行；每个位置先问运行时"这个位置的值在哪"（`src/kernel/include/camel/runtime/exec_plan.h#positionValueAt`），没有槽的（参数端口、区域的端口）不执行，分支头的值在汇合处；节点按种类的分类与分派（`src/stdlib/std/exec/include/camel/execute/node_dispatch.h#nodeActionOf`、`dispatchNode`）是各后端共用的，求值器只提供每一类动作的策略。分支用计划里的头、尾与各臂的入口、末尾（`ExecStep::BranchHead`、`BranchMerge`），选臂的方式与 `std::nvm` 相同；循环调 `stepLoops`（`src/stdlib/std/exec/include/camel/execute/loop_frame.h`，[loops.cn.md](loops.cn.md)），没有自己的重复规则。`JOIN` 与 `std::nvm` 同一读法：走到它时把配方写进节点自己的槽，段由消费它的一方在拉取时执行（[nvm.cn.md](nvm.cn.md) 第 3 节），所以宏函数里写流的拼接，宏内算出的值与后端运行时相同；求值器不执行的节点种类按名拒绝。
- **算子**：构造、成员读取等形状走共用的 `runShapedOperator`（`src/stdlib/std/exec/include/camel/execute/shaped_operators.h`）；其余算子按计划的 `operatorUriFor`（`src/kernel/include/camel/runtime/exec_plan.h#ExecPlan::operatorUriFor`）取出执行，经 `callNativeOperator` 开一个函数调用的范围：调用图的算子在这个求值器里调用它们，带着它的深度与栈检查，别的算子遮蔽外面正在运行的范围。
- **标记算子**（按调用形状调用函数值参数的算子）：算子表登记了它怎样调用函数值（`OperatorTable::elementCalls`），执行器按这个声明运行它，求值器不按名字列举：表里说得出怎样执行它，宏体里就能用它，说不出的算子按名拒绝（"在宏求值里不可用"）。
- **上限**：嵌套调用的深度超过 `--max-macro-depth`（默认 64）时求值失败；一个循环在求值期间最多跑 `--max-macro-rounds` 轮（默认一百万，`src/kernel/include/camel/execute/limits.h#macroRoundLimit`），超限使编译失败而不是挂起。尾调用也数深度：每个调用都数。
- **回收器**：求值器在每个静态算子之前、每次进入函数、每个节点处到达安全点；它持有的程序用 `ProgramHold`（`src/kernel/include/camel/runtime/graph.h`）根住，裸指针不被回收器追踪，回收之后槽里是旧地址。
- **静态区**：每张宏函数的图有自己的静态区存储，求值期间的静态值进到那里。

## 4. 不变量

- 一个宏调用的值，与之后后端在同一表达式上算出的值相同：求值器复用同一份执行关系、同样的节点语义与算子实现、同样的循环与故障规则。
- 求值不改写被读的图：重写只作用在事务的草稿上，提交一次发布。
- 一轮之内先求完再写，求值与草稿不同时存在。
- 超限是失败：嵌套深度与循环轮数都有上限，宏求值不会让流水线挂起。
- `std::macro` 是流水线上显式写的遍，驱动不替程序插它（原则 9.2）；参数 `report` 开时，每一轮开始前往标准错误写一行读数（每张图的调用、分支、循环的个数与已应用的重写数），一次不返回的运行因此能说明停在哪张图上；它不改变遍的行为，也不写进程序的标准输出。
