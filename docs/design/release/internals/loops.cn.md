# 重复的执行：`LOOP`、`EACH` 与轮次驱动

## 1. 为什么

`loop` 与 `each` 在图里是区域形式的节点：条件区域、（`if` 过滤区域）、体区域与 `LOOP`/`EACH` 节点本身排成计划里的一段连续位置。一轮怎样开始、状态怎样传、每轮的值怎样收、什么让重复停下，是重复的规则，不是哪个后端的规则（设计见 `repetition/` 的 repetition、values 两页，原则 3.6、3.10）。如果几个解释器（`std::nvm`、字节码、宏求值器）各写一份，它们会在边角上分歧——一个把状态元组拆开、一个不拆；一个按位置收、一个按追加收。所以这些规则只写一处：`src/stdlib/std/exec/include/camel/execute/loop_frame.h` 与 `src/stdlib/std/exec/include/camel/execute/loop_driver.h`，各后端只提供它们的服务。

区域怎样排、事件落在哪个位置，是执行关系的共用计算给出的事实（[exec-plan.cn.md](exec-plan.cn.md)）；一轮里发生什么，是这两个头里的规则。后端不重写它们。

读这一篇的人，要么是在改重复的规则，要么是在给一个后端接上重复。

## 2. 计划里的记录

`ExecPlan::loops` 的每个 `ExecLoop`（声明在 `src/kernel/include/camel/runtime/exec_plan.h`）说一个重复在计划里的形状：

- **位置**：`begin`（条件区域的第一个位置，一轮的开头）、`testAt`（测试发生的位置：有 `while` 条件时是条件结束处，否则是过滤或体的开头）、`condEnd`（条件与过滤结束、体开始的位置）、`position`（`LOOP`/`EACH` 节点本身，一轮在此结束）。条件区域的节点是 `[begin, condEnd)`，体的节点是 `[condEnd, position)`。
- **事件**：计划按位置登记四种事件，`loopEventsAt(i)` 列出位置 `i` 上要先做的事件，外层循环在前。`Begin` 是循环开始；`Test` 是条件（如果有）跑完之后判断停不停、取下一个元素并绑定端口；`Filter` 是 `if` 过滤跑完之后，值为假就跳过这一轮的体；`End` 是体跑完之后取下一轮的状态、回到一轮开头或离开。
- **状态与收集**：`stateCount`（k，状态值个数）、`collectionCount`（s，每轮收集的值个数，对应原则 3.10 的收集输出）、`layout`（`LoopLayout`：某个分量在循环的值里、在体的结果里的下标，运行时从一个记录里取，不自己加偏移）。`handedStates` 的第 j 位为 1 表示状态 j 的初值就是循环自己这一轮要覆写的那个值（没有别的读者），入口不再为它造第二个名字，原地更新写进交来的数组。
- **端口与槽位**：`slots` 依次是状态的初值、条件的端口（k 个，有条件时）、体的端口（先元素、后 k 个状态），`bodyPortsOffset` 记体的端口从哪里起；`stateSlot`、`bodyResultSlot`、`condResultSlot`、`roundSlot`（已做轮数，停止后为 -1）；`hasFilter` 时过滤的值在 `filterResultSlot`，过滤的端口从 `filterPortsOffset` 起、共 `filterPortCount` 个。交出流、且体的一轮交出一串时 `handsOutARun` 为真，一轮的值留在 `roundValueSlot`。
- **迭代空间**：`iterates` 表示一轮取一个元素；空间是数组时 `iterableSlot` 持有它，一轮按轮号取元素；空间是整数区间时 `intervalIterates` 为真，两个界各是一个槽或常量（`intervalFrom`、`intervalTo`），一轮取 `from + 轮号`，从来不造出区间的数组。空间是流时，`cursorSlot` 是这次消费在帧的活动表里的下标，不是帧槽也不是指针（活动属于帧，不属于值）；几条序列并排作空间时（`for (x, y) in (a, b)`）每个流分量各有一次消费，`cursorCount` 是个数，`hasSpaceCap`/`spaceCap` 给出其中有数的分量的最短长度，作为"轮数到头了"的上界；全是流时没有上界，任一条结束就结束（[streams.cn.md](streams.cn.md)）。
- **交付**：`delivers` 由节点自己的值类型读出（值是流就是交付，其余不是），把自己的序列交出为流的重复，遇到它的走法只写出配方，轮次由消费者执行；交出流且一轮交出一串时 `runCursorSlot` 是这一串的消费，`runWindow` 是同时活着的轮数（到达编号的 `EACH` 在计数空间上是 `kEachRunWindow`，轮流读它们；否则 1）。`terminalRecord` 表示节点的值是 `(终值, 已交出的轮数)` 这个记录而不是各轮的值序列（[streams.cn.md](streams.cn.md)）。
- **状态按分量保存**：体末尾是一个只有 `LOOP` 节点读的元组构造、且每个分量都是体自己算的值时，计划把状态记成 k 个分量（`stateComponents`、`stateSlots`），每轮直接写体自己的槽，不再造元组；循环的值（元组）在开始时造出、结束时按分量更新。这个元组构造在计划里标成不执行（`elidedAt`）。
- **`EACH`** 是同一条链去掉状态、加一个汇合方式 `join`：`Position`（第 i 轮的结果是值的第 i 个元素）、`Keep`（条件成立的轮才保留结果，保持原来的顺序，带 `if` 的 `each`）、`Arrived`（按完成顺序保留结果，带 `each arrived`）。`->first` 不是汇合方式：数组先算完所有轮，流由读端按需求停止拉取。`EACH` 的体可以声明第二个端口 `indexPortSlot` 接收轮号。带 `if` 的 `EACH` 有一条只为测试迭代空间还有没有下一轮的守卫记录（`guard`、`guardIndex`），放在所有重复之后，避免条件读到没人绑定的端口。

## 3. 事件

事件都是 `loop_frame.h` 里的函数，作用在当前帧上：

- `loopBegin`：把轮数置 0，造出第一个状态（`startLoopState`：k 个值时是元组，收集时是"状态加 s 个收集数组"一个元组，收集数组只追加不复制）；空间是流时先打开这次消费；`EACH` 则造出值的数组并绑定第一轮条件的端口。数组迭代空间在这里检查一次它真是数组、有第一维、是宿主元素（`eachIterableArray`、`requireFirstDimension`），之后每一轮不再检查。
- `loopTest`：先看条件是否没有值（见第 5 节），再看条件结果（`while`、`for … while` 的条件结果为假就停），再取下一个元素；数组按轮号取（`loopRoundValue`，按端口声明的类型决定交元素本身还是少一维的行），区间按界算，流向消费拉一个。停止时把轮数写成 -1 并返回真。`EACH` 的条件只决定这一轮产不产生结果：不成立的轮返回真让解释器跳到结束这一轮的节点，轮数不动。否则把元素、轮号（若体声明了）与状态绑到体的端口。
- `loopFilter`：过滤的值为假，返回真，这一轮不执行体、状态不变、不交出东西；过滤没有值时停下重复。
- `loopEnd`：轮数为 -1 时是离开：`Keep` 与 `Arrived` 的数组收紧容量、按分量保存的状态写回循环的值，并执行计划放在此处的引用归还行（`applyRefEntriesForLoopExit`，这是 `LOOP` 节点位置上唯一运行一次的东西）。否则是一轮结束：`LOOP` 取体的结果为下一个状态并追加收集值（`takeLoopRound`），`EACH` 把这一轮的结果按汇合方式写进值（`joinEachRound`）；然后轮数加一，通知后端"这一轮结束了"（`roundDone`，后端在这里放安全点与上限），为下一轮绑定条件的端口，返回真。
  - **一轮交出一串时**：`delivers && handsOutARun` 的 `LOOP` 不调用 `takeLoopRound`，`EACH` 的 `joinEachRound` 也只把这一轮的结果放进 `roundValueSlot` 而不收集。体已经把这一轮的状态与 run 写好；`loopEnd` 照常把轮数加一、走法站到下一轮，run 留在 `roundValueSlot` 里；活动在让走法继续下一轮之前把 run 的元素逐个交出去（数组 run 按轮号取，流 run 在 `runCursorSlot` 开一次消费，见 [streams.cn.md](streams.cn.md)）。空 run 不交元素，条件跳过的轮不交。

写进收集数组可能耗尽内存，报告点在循环（`loopRoundSafepoint` 把这一轮结束处的 `MemoryExhausted` 改报在循环上），因为收集数组是循环跨轮保留的唯一的值。

## 4. 各后端怎样接

- **按节点走的后端**（`std::nvm`、宏求值器）在每个位置先调 `stepLoops(plan, at, frame, resumed, roundDone)`：它逐个处理位置 `at` 上的事件，要回到一轮开头时返回那个位置并把 `resumed` 设为这个循环，调用方下次到达时不重新开始它，也不重新开始、测试外围正在中途的循环；没有跳转返回 `kNoLoopJump`。
- **字节码**为事件各发一条指令（`LBEG`、`LTST`、`LEND`，额外字是 `ExecLoop`；过滤是带 `kLoopFilter` 标志的 `LTST`），每条调用同一个函数；`LTST` 与 `LEND` 带跳转目标。
- **`std::jit`** 的编译代码不重写这些规则：事件经辅助函数在帧上执行（`jitHelperLoopBegin`、`jitHelperLoopTest`、`jitHelperLoopFilter`、`jitHelperLoopEnd`），返回 1 时跳转。含循环的图因此总是有帧代码（[jit.cn.md](jit.cn.md)）。
- **宏求值器**用同一组函数，另在 `roundDone` 里按 `--max-macro-rounds`（默认一百万轮）数轮，超限使求值失败而不是挂起（[macro.cn.md](macro.cn.md)）。
- **`std::prl`**：重复与别的计算一样是字节码里的循环；可切的重复在字节码里带"可切"标志，被空闲线程拿走时按下标对半分（[prl.cn.md](prl.cn.md)）。拿走的线程跑自己那一段的轮次，用循环外读到的值与值数组的引用，段跑完回到池；原线程等所有段做完，再按汇合方式组装。

## 5. 故障与放弃

故障沿依赖传播，不让重复整个展开（原则 3.9，[exec-plan.cn.md](exec-plan.cn.md) 第 5 节）：

- **循环自己的输入没有值**：`stepLoops` 在 `Begin` 事件上发现迭代空间或状态依赖的节点没有值时，整个构造（从 `begin` 到 `position`）被标记为没有值，走法越过它，不开始任何一轮，也不留下要关的东西。
- **没有值的条件、过滤或体停下重复**：条件、过滤或体的结果没有值（它依赖的节点出了故障）时，`loopTest`、`loopFilter`、`loopEnd` 把轮数写成 -1、标记 `LOOP` 节点为没有值，不再开新的一轮，读这个重复的值的节点被故障挡住。条件区域里别处出的故障（短路臂、内联调用的汇合）没来得及标到条件结果上时，条件区域位置范围里的任何已记录的故障也算条件没有值（`loopConditionFaulted`）。故障的帧不再收紧数组、不读这一轮没写的状态，由帧的释放归还。
- **放弃**：一个运行因故障向外展开时，不会走到循环的离开分支。每个后端的故障路径在释放帧之前调 `releaseWithOpenLoops`（或经 `giveBackOpenLoopsOfEveryFrame` 对池里正被展开的所有帧调用），它让每个仍在循环中的帧执行 `applyRefEntriesOfOpenLoops`：这些帧里循环为之持有值的归还行在此补做。先归还、后还帧的次序是循环自己的知识，两件事不能分开——帧还给池之后，行要读的槽就没了。已经正常离开的循环轮数是 -1，不会被重复归还。

## 6. 不变量

- 重复交出的值就是各轮的值按位置排成的序列（`docs/design/release/repetition/values.cn.md`）：`LOOP` 的收集输出按轮追加，`EACH` 按轮号写自己的位置，`Keep` 是条件成立的轮按顺序追加。后端不改变这一点；选择"并发执行各轮"还是"按需只算到取走为止"是后端的自由，值必须相同。
- 一轮的规则只有 `loop_frame.h`、`loop_driver.h` 一份；任何后端想加快某一种形状（例如分量保存、一个状态值、无收集），在这两个头里按形状展开，不在后端里另写。
- 轮数槽是循环状态机的全部控制：非负是已做轮数，-1 是已停。离开分支只在 -1 时执行，所以引用归还行恰好执行一次。
- 区间的元素数用两个 64 位整数无符号相减，任意两个整数的区间都有定义；元素本身小于上界，不会溢出。
- 空间是流的重复，它打开的消费随重复结束关闭（`LOOP`；`EACH` 的空间终值在帧释放前仍可读），被放弃时随帧的释放一并关闭。
