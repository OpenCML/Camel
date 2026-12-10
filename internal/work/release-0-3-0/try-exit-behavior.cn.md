# 实施稿：`try` 与 `edit` 的故障边界改由子图出口的行为承担

依据：原则 2.2"子图的出口对故障只有三种行为，出口的行为是图的一部分，运行时只按它处理"、3.9（`try` 块的子图把起源在块里的故障转成错误值；资源极限不转换）；`evaluation/errors.cn.md` 第 3 节（能造出第三种出口的写法只有 `try`；内联不把它溶进外层；库函数写成 `func (x) { try { f(x) } }`）。

现状地图（12-09 只读调查，行号以 `d0f18f71aa` 为准）：`GraphExitBehavior { PassOn, Terminate, FaultsBecomeErrors }` 与图上的两位标志已有，全仓只有 `gir/builder.cpp:1280` 一处写入、零个读者；隔离实际靠 `attempt` 包装：GIR 截住 `attempt(f)` 造一张包装图，体是 OPER `std:mark/isolate`，四个执行器在这个 OPER 上开 `FaultIsolationScope`、接 C++ 异常、转成错误值；"是否转换"在抛出处按线程上的深度决定。`try` 一个块涉及三张图。`edit` 块同样走 `attempt`，但体图没有标志。

## 1. 目标形状

- `try { B }` 降成**对块体子图的一次普通调用**，没有包装图、没有 OPER。块体子图带 `FaultsBecomeErrors`。
- **块体子图的类型就是调用者拿到的类型**：块的值类型为 `T` 时子图类型是 `() => T!`，为 `U!` 时仍是 `() => U!`（错误不套两层）。正常出口把值装成成功形式由出口完成。调用处不再有任何特殊类型规则——一份真相在图上。`fault_isolation.cpp` 里的类型规则移到建块体子图处。
- `edit` 的块体同样是 `FaultsBecomeErrors` 的子图（"任何一步失败整份放弃，块的值是错误值"），冻结（提交）依赖它的出口。
- **执行器只读出口行为**：一次激活的被调图是 `FaultsBecomeErrors` 时，这次激活就是故障边界；起源在这次激活里（含它调用的一切）的故障在出口变成错误值。被调图是 `PassOn` 时故障交给外层。根图写 `Terminate`，在根的出口记录并带位置终止。
- **资源极限不转换**：`MaxRecursionDepthExceeded`、内存耗尽不在任何 `FaultsBecomeErrors` 出口被转换，一律到根终止（原则 3.9）。`runtime.cpp` 的 `isIsolatableFault` 把它算作可转换，是与原则相反的缺陷，本稿一并改；`consistency/limits/depth_isolated.cml` 与 `attempt.depth*` 的期望改成"带位置终止、报递归过深"。
- 用户可见的 `attempt` 库函数删除；需要"把一个函数的故障变成错误值"的地方写 `func (x) { try { f(x) } }`。

## 2. 分三笔，每笔单独可验

### 第 1 笔：出口行为成为唯一的真相（保留异常机制）

1. **GCT**（`gct/builder_expr.cpp` try 约 497–526、edit 约 445–459）：去掉 `attempt` 包装，直接调用块体 FUNC；edit 块体也打上同一标记。`gct/builder.h:365`、`tree.h` 的注释按代码改写。
2. **GIR**：块体子图写 `FaultsBecomeErrors` 并按第 1 节给出 `T!`/`U!` 的类型；入口（`main` 与遍的根）写 `Terminate`。删除 `builder_call.cpp` 截 `attempt` 的分支、`builder_operators.cpp` 的 `attemptFunctionValue`、`faultIsolationBodies_` 及其在 `builder_resources.cpp` 的两个读者；块体的资源足迹按普通闭包调用量。
3. **出口的装箱与转换只有一处**：`FaultsBecomeErrors` 图的正常出口把值装成成功形式、故障出口把故障变成错误值，这两步由内核提供的一对函数完成（放在今天 `kernel/execute/fault_isolation.cpp` 的位置，取代 `wrapIsolatedResult`/`isolatedFaultToError`），四个执行器与 cpp 运行时都只调它们。是否装箱按这张图返回值节点的静态类型判定（值类型已是 `U!` 就不再装），建图时即可定，不看运行时的值，也不看声明类型（声明类型分不开 `U` 与 `U!` 的来源）。编译期放行"声明 `T!`、值节点 `T`"与运行期装箱必须同一笔落，不许只有一半。
4. **执行器按被调图的出口行为开边界**（异常仍是传递手段，这是过渡形态，见第 3 节）：
   - nvm：在 `call()` 进入被调图时，若其出口行为是 `FaultsBecomeErrors`，开边界、接住、转换；删 `evalMarkedOperator_isolate` 与分派。
   - fvm：调用 `FaultsBecomeErrors` 图时强制走嵌套活动（与今天 OPER 路径相同的代价，`try` 不在热路径上）；删 `MarkOpCode::Isolate` 及字节码映射。jit 遇到这类调用退回驱动（参照 SCHD 的写法）。
   - prl：故障域从"每个 isolate 节点"挪到"每次 `FaultsBecomeErrors` 激活"；`handoff` 的拒绝条件改按被调图的出口行为。
   - macro：`executeFunction` 的出口按出口行为处理；删 `eval.cpp` 的 isolate 分支。
5. **不许把边界弄丢**：
   - 尾调用：对 `FaultsBecomeErrors` 图的调用不是尾调用；`FaultsBecomeErrors` 图体内的调用也不得替换这张图的帧（`exec_plan.cpp` 的尾调用判定与四个后端的尾调用路径都改）。
   - 内联、去虚、特化、defun：不把 `FaultsBecomeErrors` 的被调者溶进出口行为不同的调用者（`draft_inline.cpp` 的 `inlineCallableInDraft` 读标志拒绝；`cxx/opt/inline` 等经它）。
   - 复制与派生分开：复制出来的图仍是同一个函数（编辑草稿的写时复制、按类型实参的特化、opt 的折叠与复制、`draft_clone`），它的体就是原函数的体，出口行为照搬原图；变换造出的**不同的函数**（`split.cpp` 的前向与反向、`first_with_as_param_operator.cpp`、求导）由造它的那一处显式设出口行为，不继承原图的 `FaultsBecomeErrors`。
6. **资源极限不转换**（第 1 节）随本笔改，用例期望同笔改。
7. **转换器明确拒绝**：求导、vmap、onnx 遇到对 `FaultsBecomeErrors` 图的调用，按出口行为给出带位置的拒绝诊断（不再借"未知算子 `std:mark/isolate`"）；cpp 后端在调用这类图处生成 try/catch，`U!` 不再套一层的规则在生成器里按被调图类型给出。

判据：`consistency/attempt` 全部用例改写成 `try` 后四后端（nvm、fvm、jit、prl）一致通过；`edit` 相关约 70 个用例回归无新红；`try_block_value` 扩成四后端；`refuse_grad`、`attempt.refuse.onnx`、`attempt.translate.cpp` 的期望按新诊断与新生成形状改；`git grep exitBehavior()` 在四个执行器、尾调用判定、内联原语里各有读者；`depth_isolated` 期望改为终止。

### 第 2 笔：记录与终止在出口决定，删掉深度计数

- 今天"是否记录进 sink"在抛出处按线程深度决定（`runtime.cpp:236-247`），所以 `FaultIsolationScope` 的深度删不掉。本笔改成：抛出处一律只描述不记录；`FaultsBecomeErrors` 出口转换；`Terminate`（根）出口记录并终止。prl 的根出口（`taskflow.cpp:1668-1680`）是现成样板，nvm、fvm、macro 照做。
- 之后删 `FaultIsolationScope`、`InheritedFaultIsolation`、`tlsFaultIsolationDepth` 与 `isolationDepth` 的继承。
- 判据：多个故障同时发生时报规范顺序里的第一个（原则 3.9）的用例四后端一致；`partial_fault`、`siblings`、`lowest_index`、`concurrent` 改写后通过；grep 上述符号为零。

### 第 3 笔：删除旧名与旧通路

- 删 `prelude.cml` 的 `attempt`、`tagged.cpp` 两个算子组、`builtin.cpp` 两条特性登记、`builtin_semantics.cpp` 的元素调用形状与资源登记、`fault_isolation.h` 的四个常量、`ElementShape::Isolate`（枚举空了就连同 `isMarked`/`elementCalls` 的读者一起收掉：exec_plan、tiles、macro、fvm compile、cpp）。
- 其余 28 个写了 `attempt(` 的用例改写成 `try` 或 `func (x) { try { f(x) } }`。
- `std::gir`/`jgir` 打印出口行为；调试器的 "isolated" 过滤改按出口判断。
- 文档：`internals/faults.cn.md` 按本稿重写，`fault_isolation.h`、`hof.h` 的文件头随删。
- 判据：`git grep -n "attempt\b" -- src` 只剩英文词；`kFaultIsolation`、`mark/isolate`、`FaultIsolationScope` 为零；图转储里能读到每张图的出口行为。

## 3. 与"故障是值"的关系

本稿的三笔都还用 C++ 异常把故障从抛出处带到出口，这是过渡形态：出口行为已是唯一的真相，但"不依赖故障的效应照常执行"（原则 3.9）仍要等故障成为沿依赖传播的值才完全成立。那条车道落地时，只需把各执行器出口处的 catch 换成对故障值的判断；图、类型、遍、转换器不再改。两件互不阻塞，本稿不等它。

## 4. 风险与对策

- 去掉包装图后，沿调用走进被调图的遍第一次"看见"块体：第 1 笔第 4、6 条把每个会走进去的地方列为必改，交回时逐项给出读者所在的行。
- fvm 的直接调用不嵌套原生栈：强制嵌套只用于 `FaultsBecomeErrors` 图，代价与今天相同。
- 第 1 笔规模最大（编译器、四个执行器、遍、导出器、约 120 个用例）：可以按执行器拆车道，但图与类型那部分（GCT、GIR、类型）必须先单独落，执行器各笔以它为基。
