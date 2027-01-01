# 并行调度 `std::prl`

回答：并行调度器负责什么、与字节码怎样分工、分叉与汇合的协议、并行下结果与故障为何与单线程一致。读者是改分叉点、汇合协议、`do atomic` 的人。

## 1. 职责

`std::prl` 追求并发，只回答哪些计算同时进行；每段顺序的计算执行 `std::fvm` 的同一份字节码，单线程时就是 `std::fvm`，工作开销接近 1（原则 13.1、4.2）。它自己不解释任何节点，分叉点、记号都是图的派生物，语义以图为准。

## 2. 边界与接口

- 入口：`src/stdlib/std/prl/prl_sched.h`；镜像与每线程解释器：`src/stdlib/std/fvm/hosted.h#FastVMHostImage`、`src/stdlib/std/prl/handoff.h`；编译请求置 `CompileStrategy::emitForkPoints`。
- 分叉点：`ExecPlan::forkPoints`（`src/kernel/include/camel/runtime/exec_plan.h`），由 `src/stdlib/std/exec/fork_points.cpp` 算出。
- 池：`src/stdlib/std/exec/include/camel/execute/work_pool.h`（`WorkToken`）。
- 指令：`src/stdlib/std/fvm/bytecode.h` 的 `FORK`、`JOINCHAIN`、`ENDCHAIN`、`ATOMICLOCK`、`ATOMICUNLOCK`。
- 借用：`loop_frame.h`、`src/kernel/include/camel/core/error/fault_state.h#FaultState`、`src/kernel/execute/atomic_locks.cpp#atomicLockTargets`、`FunctionInvoker`。

## 3. 不变式

1. 所有入口可达的图在开跑前编进同一份镜像，每线程一个解释器、各带帧池；运行中新建的图追加进同一镜像（镜像锁下、不挪动已有代码，入口表归镜像、原子发布）。调度器不逐节点解释图。含节点 `JOIN` 的程序在入口交给 `std::nvm`。
2. 分叉点只由计划给出，运行时不另判，没有规模、深度、时间阈值。三种：区域里互不依赖的链（先后非串并结构时计划只加先后补成串并）、`EACH` 未开始的下标区间、各轮不传状态且体可自由安排的 `LOOP`。
3. 链的分叉是 `FORK`、`JOINCHAIN`、`ENDCHAIN`：压记号，汇合时记号还在就弹出就地执行，被拿走就等它做完（等时帮别人做），原生栈紧时只等不帮。链按计划的线性顺序连续排；被拿走的链在原线程的帧上执行，同组各链写的槽两两不交，给不出此保证处不发分叉点；有尾调用的链排最后，且其前先汇合其余。分叉状态放在解释器自己的分叉栈，不进帧布局。
4. 重复的分叉是惰性二分：空闲线程拿走未开始区间的后一半，无空闲线程时区间就是一个字节码循环；下标与终点放在一个原子字里。汇合后按 `loop_frame.h` 的规则组装，结果按下标交回。
5. 分叉只压定长记号、不分配；拿的是队列里最早的记号（最大的一段）。池是每线程一个 Chase-Lev 双端队列，不依赖 `std/prl`。
6. 区域出口之前其分叉都已汇合；故障展开经过一帧时先等其被拿走的各段做完再还帧。
7. 被拿走的一段的故障记在它自己的局部 `FaultState`，在汇合处并入帧、不加锁；依赖它的节点被跳过，不依赖的照常执行（含外部访问，原则 3.6）；一次激活交出规范顺序里的第一个故障（`selectCanonicalFrameFault`，原则 10.4）。
8. 重复的早停只有 `->first` 声明的：结果一旦确定不再开新轮，按下标取首更新同一个停止下标，按完成取首由第一个非空值的轮赢；故障报结果序列里编号最小的位置。
9. 记号带着分叉处已开的非尾调用数与故障域，使递归上限在同一次调用处报、`try` 在同一故障域内生效。
10. 值的计数跨线程变动用原子操作，故"可能被多线程看到"要标记（`handed_over.h#markHandedOver`，做法见 [values-memory.cn.md](values-memory.cn.md)）：压记号时（P>1）、拿走的一段写回结果前、重复被切时带走的值。P=1 不标。同一组分叉里被两条以上链读到的值在该组内不原地更新，归还行放在汇合处。
11. `do atomic` 的体照常编；P>1 时一轮开始按规范顺序拿全部锁，结束或出故障时放掉，P=1 不拿锁。"在块里"是活的属性而不是线程的：分叉出去被拿走的链、叫进来的图、切出去的重复区间都带着交出它的活是否在块里，`atomic_locks.h#AtomicWork` 由 `AtomicGuard` 在拿锁前问当前活。块里的重复不把轮拆给别的线程（它们会等本活持有的锁），块里再进一个块按嵌套拒绝。机器码（`jit=true`）从执行线程的上下文取帧池，含分叉指令的图只编有帧代码，入口与计数原子发布。
12. 任何 P 下的输出、故障与退出码与 `std::nvm` 相同（声明不确定的按声明比）；对无规定先后的效应不保证与顺序后端同序；去掉分叉与锁指令后镜像与 `std::fvm` 的逐条相同；P=1 时这些指令只顺序落过去。

## 4. 与相邻组件

[fvm-jit.cn.md](fvm-jit.cn.md)、[exec-relation.cn.md](exec-relation.cn.md)、[nvm.cn.md](nvm.cn.md)、[values-memory.cn.md](values-memory.cn.md)；规则出处 [../design-principles.cn.md](../design-principles.cn.md) 3.3、3.6、4.2、10.4、13.1，[../execution/scheduling.cn.md](../design/execution/scheduling.cn.md)，[../evaluation/concurrency.cn.md](../design/evaluation/concurrency.cn.md)。

## 5. 链的分叉形态

```
FORK      B, cont   ; P>1：压（帧，B 入口，已开调用数，故障域）；P=1：直通
<链 A>
JOINCHAIN cont      ; 记号还在：弹出执行 B；被拿走：等它做完，跳到 cont
<链 B>
ENDCHAIN            ; 本线程走到：直通；拿走 B 的线程走到：回到池
cont:
```

三条以上的链压几个记号，汇合处后进先出地弹。参数 `stats`、`fanout_all`、`plan_print`、`jit` 只管诊断与对照，不改变结果。

支的出口（臂跳到汇合）是臂自己的位置：它排在结束本臂各链的 `ENDCHAIN` 之后、开启下一条臂的记号之前。被拿走的链在它的 `ENDCHAIN` 回池，不会走到出口；汇合后从 `ENDCHAIN` 之后接着走的就是出口；`PICK` 跳到自己选的臂上，落点在该臂自己的记号上，不落进上一条臂的出口。臂的尾正好是汇合前一个位置时，控制直接落到汇合，不另排出口。
