# 运行时与执行

## 1. 概述

Camel 的运行时围绕 **Frame**（栈帧）、**Context**（全局/模块上下文）、**Data/Type**（值与类型）以及 **调度器**（Scheduler）展开。图（GIR）被编译为线性字节码或直接按图遍历，由调度 Pass 选择执行方式。

## 2. Frame（栈帧）

- **定义**：`kernel/include/camel/core/context/frame.h`，继承自 `Object`。
- **职责**：为一次「图执行」保存运行时状态：当前图、静态区、动态区、类型信息等。

### 2.1 与图的绑定

- **graph_**：当前执行的 GIR Graph。
- **FrameMeta**：包含 `frameSize`、`runtimeDataType`、`staticArea` 等，由 `installFrameMetaInfoForGraph(graph)` 根据图安装。

### 2.2 数据槽（Slot）

- **slot_t**：`uint64_t`，一个槽位可存整型、指针或其它装箱值。
- **data_idx_t** 约定（与 GIR 一致）：
  - **正数**：动态区（运行时参数、局部）索引。
  - **负数**：静态区索引的相反数（图内编译期常量）。
  - **0**：无效/空。
- **dynamicArea_**：动态区槽位数组；**staticArea_**：静态区（Tuple），与图的 `staticDataArr_` 对应。
- **get\<T\>(index) / set(index, value)**：按 data_idx_t 读写槽位；正负分别映射到动态区/静态区。
- **codeAt(index) / typeAt\<T\>(index)**：取槽位的 TypeCode 或 Type*，用于 ACCS、FILL、OPER 等运行时类型分发。

### 2.3 调用栈

- FastVM 使用 **pcStack_**、**frameStack_** 实现栈式调用与尾调用（TAIL）。
- 注释提到「FastVM 的优化依赖于复用刚刚释放的栈帧数据」，说明帧池或复用逻辑在 `FramePool` 等处。

## 3. Context

- **Context**（`core/context/context.h`）持有模块、全局作用域、类型解析等，贯穿编译与执行。
- 各 Pass 和调度器通过 `context_ptr_t` 访问上下文，用于查找算子、类型、模块等。

## 4. 调度器类型

### 4.1 GraphSchedulePass

- 基类：`execute/sched.h` 中的 **GraphSchedulePass**，继承 **GraphIRPass**，接口为 `apply(program, os)`（`Program` 见 04 号文档），返回（可能改写后的）程序。
- 具体调度器实现「如何执行图」：线性调度会驱动解释器或字节码 VM，并行调度会构建 DAG 并提交任务。

### 4.2 线性调度（Linear）

- **FastVMSchedPass**（`builtin/passes/sched/linear/fastvm/`）：
  - **precompile**：将 GIR 编译为字节码（`compile.cpp`），可选优化（`optimize.cpp`）。
  - **call**：用 **gotovm** 解释执行字节码，或（若启用 JIT）走 JIT 入口。
  - 字节码定义在 **bytecode.h**：定长（RETN, JUMP, LADD 等）、变长（PICK, FUNC, OPER 等），布局为 Header + operands + Extra。
  - 尾调用（`TAIL`）的合法性判据见 [19_tail_call_optimization.md](19_tail_call_optimization.md)。
- **NodeVMSchedPass**（`builtin/passes/sched/linear/nodevm/`）：
  - 不生成字节码，**getTopoNodes** 得到拓扑序，按序 **eval** 各节点（Data/Port/Copy/Fill/Accs/Func/Call/Oper 等），直接操作 Frame 槽位。
  - 对故障隔离算子（`:mark/isolate`）有专门分支：调用传入的函数值，并把故障变成结果的失败形式。
  - **FUNC** 尾调用优化与 FastVM 对齐（同一文档）。

### 4.3 并行调度（Parallel）

`std::prl` 只有一条执行路径。整个程序在开跑前编成 `std::fvm` 的同一份字节码镜像，每个工作线程一个解释器；`std::prl` 自己不逐节点解释。执行计划把每个区域分成若干条链（`ExecPlan::regions` 与 `regionChains`），互不依赖的链在字节码里由 `FORK` 压成记号交给 `WorkPool`；空闲线程取走记号执行一条链，`JOIN` 等它并汇合。P = 1 时不压记号，直接在调用线程的同一份字节码上执行。图执行、调用、故障域、递归计数与 GC 区域都在解释器内完成。

`std::prl` 的遍参数（`src/stdlib/std.cml`）是 `fanout_all`、`stats`、`gc_stats`、`gc_stress`、`wait_stats`、`blocking_leaves`、`clock`。`fanout_all=true` 把每条独立链都交给池，作对照；默认只在有工作线程可取时把链压成记号，调用线程继续执行自己那条链。

可切的重复（`each`、`map`、`filter`）在字节码里按范围执行：一轮或若干轮是一个范围，范围在运行时二分，可由别的线程取走；每个范围有自己的轮帧，结果按计划规定的汇合方式写回。`fanout_all` 不改变重复的拆分规则。

`stats=true` 让一次运行在 stderr 写调度器的读数：
`[prl] run: task_graphs=<n> workers=<w>`、`[prl] grain: asked=<n> taken=<n> in_place=<n> forced=<n> workers=<w> mask=<m> each_asked=<n> each_taken=<n> each_split=<n>`、`[prl] bytecode: graphs=<n> bytecodes=<n> calls=<n> interpreters=<n> appended=<n>`。`task_graphs` 是旧逐节点路径留下的计数，今天恒为 0；旧的粒度字段 `asked`、`taken`、`in_place`、`forced` 也恒为 0，`taken + in_place + forced == asked` 仍成立。`each_asked` 是问过的重复数（一个 `EACH` 或可切的 `LOOP` 在轮数大于 1 时计一次，不是范围数），`each_taken` 是被另一个线程取走并执行了某一轮的范围数，`each_split` 是切下半段的次数；一个重复可以取出很多范围，所以 `each_taken` 可以大于 `each_asked`。这些计数只在 profile 构建里写；Release 构建写 `counts not recorded...` 的说明。`gc_stats` 另打分配器的统计；`wait_stats` 打线程与等待的读数。

`gc_stats` 在 profile 构建里还写 `[prl] threads: count=<n> wall_ms=<w> own_ms=[...] help_ms=[...] stop_ms=[...] cpu_ms=[...]`：每个参与者一格自己的、帮别人的、停着的时间与线程 CPU 时间（毫秒，调用线程是最后一格，含它进池前的时间），随后是工作池自己的计数行 `WORK_POOL_STATS pool=prl threads=<n> forks=<n> selfPops=<n> stolen=<n> takeToStartNs=<n> joinWaitNs=<n> ownNs=<n> helpNs=<n> idleNs=<n>`。这一行的每个字段都是对工作池一次读数（`WorkPoolStats`，窗口是 `windowNs`）的说法：`threads` 是参与者的个数；`forks` 是压进池的记号数，`selfPops` 是记号的属主线程从自己的队列底端取走的数，`stolen` 是别的线程从顶端取走的数（每个记号只会被自己取走或被人偷走一次，所以 `selfPops + stolen <= forks`）；`takeToStartNs` 是被别人取走的记号（`stolen`）从「取到」到「开跑」的纳秒和，`joinWaitNs` 是所有汇合等待的纳秒和。`ownNs`、`helpNs`、`idleNs` 是 `[prl] threads:` 三列对全部参与者的纳秒和：后两列与各行 `help_ms`、`stop_ms` 的和除 1e6 后相等，`ownNs` 不含调用线程进池前的那一段，所以各行的 `own_ms` 之和只会更大。一个 worker 的运行没有工作池，这一行写 `WORK_POOL_STATS pool=prl none: ...`，没有数字。

#### 4.3.1 开销模型

今天没有逐节点的粒度规则，也不按调用深度、图的大小或算子名字决定是否成任务：一条链总是整条执行；一个重复的范围按轮数拆分。一次程序在 `std::prl` 上除算子本身外的花费是：

| What | When | Cost |
|---|---|---|
| 一条链交出去 | 每个独立链 | 一个 `WorkToken` 入队；默认只在池里有空闲线程时付，`fanout_all=true` 时每次交出都付 |
| 一次调用 | 每个 `FUNC`、`CALL` 与元素调用 | 解释器里的一次调用，帧来自调用线程的帧池 |
| 一个重复范围 | 每个范围 | 一次范围任务、一次可能的二分与一次取走 |
| 一个节点 | 每个执行的节点 | 字节码分派；没有按节点的调度决策 |

线程数由 `-t` / `--threads` 给定，默认是硬件线程数。更早的逐节点调度器的计时表在 git 历史里；今天的读数是 `benchmarks/parallel/` 的探针与 `stats=true` 的计数。

#### 4.3.2 字节码移交

设计原则 9.10 的字节码移交现在是唯一路径：`prepareBytecodeHandoff` 为每个图建立字节码镜像，图的每次激活都由线程的解释器执行。没有"串行图"分类，也没有图会回落到逐节点评价器。每个线程的解释器与链池在 `handoff.{h,cpp}`，GC 区域与停止世界门在 `prl_sched.{h,cpp}`，执行计划的链与分叉点在 `std::exec`。

`[prl] bytecode: graphs=<n> bytecodes=<n> calls=<n> interpreters=<n> appended=<n>` 数的是编进镜像的图、字节码数、跨线程调用数、解释器数与运行中追加的图数；没有字节码移交时打印 `bytecode: off`。这个计数与 `[prl] run` 的 `workers` 一起，说明一次运行在几个线程上执行了多少字节码。
### 4.4 How each back end runs a call, a fault and the end of a program

Facts established while the four back ends were made to agree (`test/plans/feat/consistency`).
They are what "the same behaviour on every back end" rests on. The numbers were measured on
Linux x86-64 with a release build; nothing here has been run on Windows or macOS.

#### 4.4.1 Calls and frames

| | A call that is not a tail call | A tail call | Frame memory |
|---|---|---|---|
| `std::nvm` | a nested activation of `NodeVMSchedPass::call` on the native stack, for a direct call (`FUNC`), a call through a function value (`CALL`) and every element call of a higher-order operator alike | rebinds graph and frame inside the same activation (`goto loop_start`) | `FramePool`, a bump allocator over one block |
| `std::fvm` | a direct call pushes its return pc and frame on the interpreter's own stack (`pcStack_` / `frameStack_`, vectors that grow up to the limit) and jumps: no native stack. A call through a function value and an element call of a higher-order operator run in a nested `callBorrowed` on the native stack | the `TAIL` bytecode: releases the frame, takes the callee's, jumps | `FramePool` |
| `std::jit` | the interpreter of `std::fvm` for every graph the JIT does not compile (any graph with an operator, or that calls another graph). A compiled self-recursion nests on the native stack through the trampolines, uncounted | compiled as a jump | `FramePool` |
| `std::prl` | the thread's bytecode interpreter for every graph (4.3.2); independent plan chains may run as tokens on other workers | `TAIL` in the interpreter, as on `std::fvm` | the interpreter's `FramePool` per thread; `EachFramePool` for repetition range frames |
| macro evaluator (`std::macro`) | `executeFunction` -> `executeGraph` on the native stack; no tail calls, every call nests | none | its own `FramePool` |

Measured cost of one open call of `func depth(n) => int { return if n == 0 then 0 else 1 + depth(n - 1) }`:
`std::nvm` about 545 bytes of native stack and 100 bytes of frame; `std::fvm` about 100 bytes of
heap for a direct call and about 1.7 KiB of native stack for a nested activation; `std::prl`
about 520 bytes of native stack; the macro evaluator about 630 bytes of native stack a frame
(two frames a level). On an 8 MiB stack the native stack ends near 15400 open calls on
`std::nvm`, 4890 nested activations on `std::fvm`, 15860 calls on `std::prl` and 13400 frames in
the macro evaluator.

#### 4.4.2 The recursion limit

One definition for all back ends (`kernel/include/camel/execute/limits.h`): the limit is on the calls
open at once that were not tail calls; a call is a `FUNC`, a `CALL` or an element call of a
higher-order operator; the entry graph's call of `main` is not counted (`kEntryCalls`).

- `std::nvm` counts activations of `call` (`currRecursionDepth_`), minus the entry graph's.
- `std::fvm` counts the entries of its call stack plus its nested activations
  (`stackDepth_ + nestedCalls_`). Before, nested activations were not counted: a recursion
  through a function value was unbounded and overflowed the native stack.
- `std::prl` counts per thread (`ThreadState::callDepth`), and a task continues from the count of
  the thread that started it (`InheritedDepth`), so the count follows a recursion across
  workers. The limit is the same as on the other back ends (1000 by default). A serial graph
  it hands to the bytecode interpreter (4.3.3) is counted by the interpreter on top of the
  thread's count, so the limit is reached at the same call; such a recursion does not nest on
  the native stack (design principles 9.10).
- All of them raise the fault with `camel::execute::throwRecursionLimitReached`, in the caller
  and before the callee's frame is taken, so the diagnostic is the same text at the same call
  expression.

Every call that nests on the native stack also asks `nativeStackNearlyExhausted()` (the
thread's stack bounds, read once per thread). When less than a sixteenth of the stack (at least
128 KiB) is left, the call is refused with the same diagnostic, saying the native stack is
full. No value the limit can be set to ends in a stack overflow. The frame pool of `std::nvm`
and `std::fvm` is sized from the limit (4 KiB a call, at most 256 MiB); filling it is the same
located diagnostic.

#### 4.4.3 Faults

- A fault is a `RuntimeFault` thrown by an operator or by the scheduler. The scheduler that
  catches it knows the node (or the bytecode pc) that was running and reports it there
  (`reportRuntimeFault`), which gives the diagnostic its source position; the report is thrown
  on as a `Diagnostic` and ends the pass.
- `std::prl` reports the first fault of a run and no other:
  element functions that run concurrently can fault together, and each used to add its own
  diagnostic (a different number of them from run to run). Which of several concurrent faults
  is "the first" is whichever thread reports first; it is not defined. When a task fails,
  tasks that have started run to their end, tasks of the same flow that have not started do
  not start, and the thread that started the flow waits for all that started (so some of the
  other elements of a `map` run, a different number each run, each of them completely). The
  linear back ends run the elements in order and none after the one that faults. This policy
  is a recommendation awaiting a rule: `33_fault_isolation.md`, 3.6 and section 9.
- A fault raised inside the call made by the fault-isolation operator (`attempt`) does not end
  the program: at the operator it becomes an error value. How each back end gets back to
  that boundary, and what is restored there, is in `33_fault_isolation.md`.
- Integer division: a zero divisor is `DivisionByZero` (for `/`, `%`, `/=`, `%=`, and for
  floats too). The one quotient that does not fit, the smallest integer divided by -1, wraps
  like the other integer arithmetic (`camel/utils/int_div.h`); it used to be a hardware trap
  (SIGFPE) on every back end.
- `==` / `!=` on floats compare values (IEEE), in the operator as in the bytecode `std::fvm`
  compiles them to; the operator used to compare bit patterns, so `std::nvm` and `std::prl` had
  `nan == nan` true and `-0.0 == 0.0` false.

#### 4.4.4 How a program ends

- `main` returns: the scheduler hands the value to the context's entry-result channel, the pass
  driver sees the pipeline consumed, and the value is written where the declaration asked -- on
  standard output as `println` prints it, or to the file `-o` names; a `main` with no declared
  return type writes nothing. Every declared type is written the same way, an `int` included: the
  command line returns 0 unless `exit(n)` gave a code (design principles 9.8: the value `main`
  returns is not the exit code).
- A fault: the `Diagnostic` unwinds the scheduler (frames released, running tasks joined), the
  pass driver records the failure, the command line prints the diagnostics after the program's
  output on standard output and returns 1 from `main`.
- `exit(n)`: the operator throws `camel::core::ProcessExit` (`camel/core/process_exit.h`). It
  unwinds the scheduler like a fault; the pass driver turns it into a completed run with exit
  code `n` and no diagnostic. `exit` and `sleep` are globals implemented in the `process` module;
  the executor manager imports a module the first time an operator of it is needed, so they
  work without `import`.

All three leave through the return of the command line's `main`, never through `std::exit` or
a signal, so the same clean-up runs: C++ streams are flushed (text written with `print`, which
does not flush by itself, is not lost), files written by the `fs` operators are complete (each
operator opens, writes and closes), and static destructors run. The Python bridge's
interpreter is never finalized; its standard output is put in line mode when the module loads
and flushed at process exit (`lib/python/module.cpp`), so Python's `print` output arrives
and stays in order. External resources still held when the run ends (a Python object is one)
are released by the command line before it returns, newest first
(`disposeAllForeignResources`, `33_fault_isolation.md` 4.2); before, a wrapper alive at the end
was never finalized, so a file a Python object held open was not flushed.

## 5. 算子与类型分发

- **operator_t**（`core/operator.h`）：算子索引类型，与 GIR 的 **OperNode** 对应。
- 运行时根据操作数类型选择具体实现（如整型加法、浮点加法），OPER 字节码或 NodeVM 的 **evalMarkedOperator** 会调用到这些实现。
- **FunctionType**：函数类型（with 参数、普通参数、形参名、返回类型），与 Graph 的 **funcType_** 一致，用于调用约定与类型检查。驻留在类型表里、不可变；只有前端正在建的函数的签名是 `OpenFunctionType`（不驻留，返回类型由函数体定下后填入）。图捕获了哪些名字记在图上（`GCGraph::captureNames`），不在函数类型里。
- **原生算子回调 Camel 子图**：`camel::execute::invokeFunction`（`kernel/execute/function_call.cpp`）是 `camel/execute` 下公开的同步函数值调用服务，签名是 `slot_t invokeFunction(Context &, Function *, std::span<const slot_t> withArguments, std::span<const slot_t> normalArguments)`。它复用当前后端的调用机制——捕获、形参绑定、故障、递归计数、观察事件——不另建解释器，也不重置递归深度。声明了 `callsGraphs` 的算子由后端在进入时装一个 RAII 调用作用域，作用域是线程局部的栈，同时校验当前 `Context`；不在作用域里调用显式失败，作用域不能逃出这次原生调用或被别的线程调用。NodeVM 对会调用函数的算子改用调用自有的实参索引存储（`operIndices_` 会被嵌套调用顶掉），FastVM 的两种派发、JIT 的原生调用跳板、`std::prl` 的解释器与宏求值器（`MacroEvaluator::callNativeOperator`，`lib/std/macro/eval.cpp`）都接同一个服务。NodeVM、FastVM、JIT 与 `std::prl` 都有原生回调的用例（`test/cases/linear/loops/native_callback.cml`、`test/cases/linear/jit/native_calls.cml`，测试算子 `test::native_callback` 在 `lib/test/native_call.cpp`）。
- **回调 Camel 的算子建立在这项服务上**：`map`、`filter`、`fold`、`foreach` 是用 Camel 写的库函数（`src/stdlib/prelude.cml`），不是算子；留下的一个是故障隔离算子 `:mark/isolate`（`attempt` 的被标记调用），它声明 `elementCalls`（形状 `Isolate`），NodeVM、FastVM 的 `SCHD` 标记指令、`std::prl` 与 C++ 发射器据此各留一条路径；没有这项声明的算子走服务本身。见 `docs/technical/09_operator_registration.md`。

## 6. 数据与类型（Data / Type）

- **Data**（`core/data/`）：运行时值（primary、composite、special 等），与 GIR 的静态数据、槽位中的装箱值对应。
- **Type**（`core/type/`）：类型系统，包含复合类型、函数类型等；GIR Node 的 **dataType_** 指向这些类型。
- **core/rtdata/**：运行时数据结构（array、string、struct、tuple、func 等），供 ACCS、FILL、CALL 等使用。

## 7. 小结

- **Frame** 是单次图执行的「栈帧」，槽位与 GIR 的 data_idx 约定一致；**Context** 提供全局环境。
- **线性执行**：FastVM（字节码 + 可选 JIT）或 NodeVM（直接拓扑序执行图）。
- **并行执行**：`std::prl` 把图编成一份字节码镜像，执行计划把独立链交给工作池。
- 算子与类型在运行时通过 **operator_t** 与 **TypeCode/Type** 分发，与 GIR 的 OPER 节点和类型信息一致。

