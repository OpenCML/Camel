# 字节码虚拟机与 JIT

回答：`std::fvm` 的字节码从哪里来、解释循环与机器码各自必须守什么。读者是改指令、窥孔、JIT 的人。

## 1. 职责

`std::fvm` 追求速度：把执行计划降成紧凑字节码，用计算跳转的循环执行，"节点是什么、输入在哪"的问题留在编译时。`std::jit` 是同一台机器打开机器码，服务调用密集的递归与小函数。字节码与机器码都是图的派生物（原则 2.3），不承载语义：与图不一致时错的是字节码，与字节码不一致时错的是机器码。指令按计划的序排列，因此与 `std::nvm` 对无规定先后的效应给出同样先后。

## 2. 边界与接口

- 入口遍：`src/stdlib/std/fvm/fastvm.h#FastVMSchedPass`（`std::fvm`、`std::jit` 共用）。
- 输入：`src/kernel/include/camel/runtime/exec_plan.h#ExecPlan`（`positionValueAt`、`slotRowSegment`、`slotRowSegmentsAt`、`crossesFaultBoundaryAt`）。
- 编译与链接：`src/stdlib/std/fvm/compile.h`（`compile`、`compileAndLink`、`compileAndLinkFrom`、`compileAndLinkGraphs`、`CompileStrategy`）。窥孔：`src/stdlib/std/fvm/optimize.h#BytecodeOptimizer`。
- 算子名到快捷指令：`src/stdlib/std/fvm/inline_operators_registry.cpp`，后端里唯一写算子名之处。
- 版本状态：`src/stdlib/std/fvm/version_state.h#FastVmVersionState`。
- 宿主：`src/stdlib/std/fvm/hosted.h#FastVMHostImage`，`acquireHostedFrame`、`callHosted`、`FastVmSafepointScope`。
- 借用内核：`src/stdlib/std/exec/include/camel/execute/loop_frame.h`（重复）、`fault_propagation.h`（故障）、`src/kernel/include/camel/execute/function_call.h#FunctionInvoker`。
- JIT：`src/stdlib/std/fvm/jit/`；`#jit` 标签属 `src/stdlib/jit`，经 `hasJitCodeFor`、`ensureJitCodeFor`、`jitRefusalOf` 交涉。

管线：执行计划，`compile`，`BytecodeOptimizer`，链接成镜像（调用与跳转填绝对地址），解释执行，热图进入机器码。

## 3. 不变式

1. 同一张图不论由谁到达，编出的字节码相同：调用者只能改说明谁在问的 `passName`。一图一版本一份，首次执行时编译（`compileLate`），版本回收时还回其代码租约（`CodeLease`）。
2. 槽编号为正是帧槽，为负是静态区槽，0 为空；`pc` 以 16 字节单元计。新增指令追加在最后，已有编号不动。
3. `PICK` 写**臂序号**（真为 0、假为 1，`match` 按序、都不中走最后一项），再落到其后的 `JUMP` 分派表；`JOIN` 用同一选择槽取臂的结果，计数类型的臂结果由汇合处的安装行进结果槽（见 [slot-ownership.cn.md](slot-ownership.cn.md) 第 4 节），`JOIN` 与合并自身不写那个槽，普通字由它写。解释器、机器码、`std::prl` 必须一致。
4. 尾调用由计划判定；`TAIL` 与带 `kTailCall` 的 `CALL` 替换活动而不嵌套；出口把故障变成错误值的被调图不做尾调用。`CALL`/`FUNC`/`TAIL` 的额外字在所有构建里布局固定。
5. 重复规则只在 `loop_frame.h` 一处，`LBEG`/`LTST`/`LEND` 与机器码的循环辅助函数都只调用它。引用计数的行按指令携带的行段执行：发射时把位置与作用域写进每条指令（`RowSite`），执行直接取，不按结果槽查位置。整数除法语义与算子定义一份。
6. 解释循环是 `callBorrowed`（computed goto）；带观察者的循环另编（`inspectvm.cpp`）。`FUNC`、`TAIL` 在同一循环内继续；`CALL` 与高阶算子元素调用走嵌套 `call`；两者同受递归上限。安全点只在调用边界、高阶算子每个元素、循环每轮结束。
7. 故障门：每次进入分派先用 `faultNodeAtPc` 问当前节点，再问 `faultGateSkipsNode`；被挡住则移到不属于该节点的第一条指令并继续问。`JOIN` 读臂结果前先问自己的节点是否已被标记。不依赖故障的节点照常执行；活动出口取规范顺序里第一个故障，与 `std::nvm` 同一份。
8. 窥孔只让指令更少，不改变执行什么：`JumpToJump`、`JumpToNext`、`JumpToRetn`、`JoinCleanup`。`PICK` 后的分派 `JUMP` 靠位置工作，任何策略不得动（`isPickDispatchJump`）；删除与移动同步更新跳转目标与 pc 到来源位置的表。
9. 宿主镜像对直接调用封闭；去掉宿主特有指令（`FORK`、`JOINCHAIN`、`ENDCHAIN`、`ATOMICLOCK`、`ATOMICUNLOCK`）后与 `std::fvm` 的镜像逐条相同；一个线程的故障留给宿主按自己的位置报告。
10. 机器码分两种：无帧（`collectRuntimeConstructs` 为空：整图没有计数动作，行段只含 `Word`；只含 `Word` 的行段直接发成搬字机器码，不调辅助函数；自调用是原生 `call`，`PICK`/`JOIN`/`JUMP`/`RETN` 与自身的 `FUNC`/`TAIL` 留在其中）与有帧（其余；两条字节码之间一切都在帧里，故可在任意一条处停下再进入）。有帧代码里调用别的 Camel 函数的指令经 `ExitToDriver` 回到驱动循环 `runFramedJit`，按解释器的做法处理。
11. 机器码与解释器行为一致：不改变故障的种类、消息与位置，不改变递归深度与回收次数；故障不用 C++ 异常，经故障桩写入 `JitContext` 后由包装器返回，边界判定仍归内核（`reportRuntimeFault`）。无帧代码期间不回收；有帧代码的安全点与解释器相同，故不需要栈映射。编码器没有溢出代码，分配不下即编译失败并给出原因，留给解释器。
12. 编译时机（`TierPolicy::shouldJit`）：`OnDemand` 在调用计数超过 `hot_threshold` 时编译，含循环的图在阈值为 0 或 1 时首次调用即编译；热点编出的与 `#jit` 提前编出的是同一种目标事实，记在图的版本上；被 `#jit` 标签的函数不静默回退。
13. C++ 异常不越过机器码：机器码的帧没有展开信息。有帧代码调用的辅助函数一律包在 `src/stdlib/std/fvm/jit/runtime/trampoline.cpp#runJitHelper` 里，它接住异常存进 `JitContext::pending`、把 `faultKind` 置为 `PendingException`、把 `faultPc` 置为该辅助函数的字节码后正常返回；机器码在每次辅助调用之后查 `faultKind`，非零就走故障出口。驱动循环（`runFramedJit`、`invokeOwnedJitFrame`）按 `faultPc` 在故障节点表里找到节点：可隔离的故障记在该节点上，这次活动余下的字节码交解释器从该节点之后跑完，解释器的故障门、交给调用节点的故障与出口取规范顺序里第一个故障都照旧；结束整个运行的故障（递归与栈的上限、内存、诊断）不落到节点上，照 `raiseJitFault` 抛出。无帧被调代码的故障由 `tryDirectFramelessCall` 交回调用方的机器码（以调用字节码的 pc），调用方走同一个故障出口，驱动把它记在调用节点上。新增辅助函数必须经过这层包装。
14. 无帧代码的自调用把帧放在机器栈上，所以帧有上限（`src/stdlib/std/fvm/jit/mir/mir.h#kMaxNativeFrameBytes`，2 KB）；超过的图编成有帧代码，帧在帧池里。每次原生自调用除了减递归余量，还拿栈指针与 `JitContext::stackLimit` 比：那是当前线程的栈底加上固定的 256 KiB 余量（`nativeStackFloor`，见 `src/kernel/execute/limits.cpp`），低于它就报 `MaxRecursionDepthExceeded`。
15. 调用 C++ 时栈按 16 字节对齐。入口包装器压栈的个数与自调用时留出的帧（16 的倍数）合起来保证这一点；改包装器保存哪些寄存器，要重新核对 SysV 与 Win64 两边的奇偶。
16. 机器码的中间表示是一条直线，没有控制流图，所以它上面的窥孔不跨控制流传播：遇到跳转目标、跳转、调用与压弹栈就丢掉记着的写。删帧写回只看槽的活跃性，跳转处并入目标处的活跃集；能读任意槽的调用视为读了全部槽。

## 4. 退路与构建

含节点 `JOIN` 的图（`joins` 非空）使入口遍把整个程序交给 `std::nvm`，`std::jit`、`std::prl` 同；字节码里的 `JOIN` 指令是分支的尾，不是该节点。只有 x86-64 构建带代码生成器（`ENABLE_FASTVM_JIT`），其余构建中 `std::jit` 照 `std::fvm` 执行并报 `JitWithoutCodeGenerator` 警告。

## 5. 看产物与覆盖面

怀疑机器码时先看它从哪一步开始不对：`std::fvm::bytecode` 与 `std::fvm::linked_bytecode` 打印链接前后的字节码，`std::fvm::jit_rmir`、`std::fvm::jit_mir` 打印优化前后的中间表示，`std::fvm::jit_asm`、`std::fvm::jit_bin` 打印汇编与二进制。它们打印后把程序原样交下去。

想知道哪些图没编成机器码、为什么，给 `std::fvm` 或 `std::jit` 写 `stats="<文件>"`：运行结束时逐图写出字节码数、解释器执行了多少条、JIT 的结论与原因。`test/tools/jitcov/jitcov.py` 对一批程序各跑两个后端并汇总，用来看一项改动让多少字节码离开了解释器。

## 6. 与相邻组件

[exec-relation.cn.md](exec-relation.cn.md)、[nvm.cn.md](nvm.cn.md)、[prl.cn.md](prl.cn.md)、[values-memory.cn.md](values-memory.cn.md)；规则出处 [../design-principles.cn.md](../design-principles.cn.md) 2.3、13.1。

## 7. 指令集边界

- 定长：`RETN`、`CAST`、`COPY`、`ACCS`、`JUMP`。变长：`PICK`、`JOIN`、`CONSTRUCT`、`CALL`（经函数值）、`FUNC`（直接）、`TAIL`、`OPER`、`SCHD`。重复的三个事件：`LBEG`、`LTST`（停止时跳 `LEND`，`if` 过滤用带 `kLoopFilter` 的一条）、`LEND`。
- 快捷指令：`I`/`L`/`F`/`D` 的四则与比较、`IMOD`、`LMOD`、`LEN`；两个操作数都是槽。
- 并行宿主的镜像另带链指令 `FORK`、`JOINCHAIN`、`ENDCHAIN`（`JOINCHAIN` 是链的汇合，不是分支的 `JOIN`）与锁指令；`std::fvm`、`std::jit` 不要它们。
- 递归上限由解释器与机器码共同遵守：进入机器码前写入余量，原生自调用每层减一，另查机器栈余量，使同一递归在同一次调用处超限；尾自调用不计深度。
