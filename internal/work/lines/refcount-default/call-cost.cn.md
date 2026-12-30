# 一次函数调用的执行成本：查到的与要改的

## 规矩

一次调用里，凡是建计划或发码时就定得下来的事，执行时不再查：不查哈希表、不取锁、不按图推导、不为空表走钩子。没有计数槽的图，不走任何计数路径；没有故障发生时，不为故障付每条指令的检查。

## 施工次序

每步一笔，独立可合，附 fib 的指令数前后对照（工作站 WSL 的 perf 或 callgrind，不靠墙钟）：

1. `std::nvm`：同步的激活借程序指针，只有挂起保存帧、换到别的程序时才持有（N1）。
2. `std::fvm`：返回值是否借用、本图有没有计数槽，由建计划时各算一个布尔值，执行时只读它（F1、F2）。
3. `std::fvm`：行表为空、没有故障门的指令，发码时就选不带钩子的路径；PICK 在帧槽里直接读选择器（F3、F4）。
4. 故障：记录故障的那一刻切换分发，平时每条指令不查（F5、N2）。

做完仍比基线慢两成以上，再按合并点二分找剩下的。新槽表换好后第 2 步的借用判断整段删除。

## 逐条证据（读代码得到，影响大小是推测）

缩写：gv = `src/stdlib/std/fvm/gotovm.cpp`，fr = 帧头文件 `frame.h`，oc = `operator_call.h`。


标记：[读] 代码里直接看到；[推] 推测。影响大小的排序全部是 [推]。
行号取自工作树 HEAD bf11b8061c（含 d938c14548；所列提交均在 d938c14548 内或由 log -S/blame 得出）。
缩写：gv=src/stdlib/std/fvm/gotovm.cpp，fr=src/kernel/include/camel/core/context/frame.h，oc=src/stdlib/std/exec/include/camel/execute/operator_call.h

### 0. 字节码：种类与条数基本没变
[推，按 compile.cpp:776-890 发码逻辑，未 dump] 两版 fib 都是：ILT、PICK(旧名 BRCH)、JUMP×2、ISUB、FUNC、ISUB、FUNC、IADD、JUMP、JOIN、RETN。
算术/比较处理器宏两版一样 [读]。所以变慢在每条指令“周围”的工作，不在指令数。
核对法：`std::fvm stats="file"` 两版各 dump 一次字节码与逐条执行次数。

### 1. 旧版一次调用（fvm，[读]）
FUNC：安全点 → push（深度检查）→ 取帧（复用则只看 GC 槽数，纯标量不清零）→ 单参直接写槽 → 跳转。
BRCH：withCnt==0 时内联读 bool。JOIN：拷值 + runNode。
RETN：取结果 → release（改两个指针）→ pop → 写槽 → runNode(planOf 一次)。

### 2. fvm 候选（按估计影响排序）

#### F1 每个帧都“持有计数”，连带一串工作（与回收模式无关）
- 处：fvm/fastvm.h:735 `framePool_(..., true)`；gv:283-291；fr:acquireImpl（约 990-1055）；src/kernel/runtime/exec_plan_store.cpp:277、:444
- 旧：池没有 holdsCounts；fastFrameSetSlot 就是一次写内存；取帧/还帧不清任何东西。
- 新 [读]：fastFrameSetSlot 只要新旧值不同就跨文件调 settleReplacedCountedValue（查 execPlan、哨兵值、typeAt(index)、isCountedType 后返回）；fib 每次调用约 3 处（实参、RETN 写结果、JOIN）。
  取帧多做 clearFrameOwnership + clearUnreturnedCopies（memset 4×槽数字节）；RETN 调 releaseHeldCounts(true)（execPlanAtVersion + 构造三个 span）。
- 引入：6c8d7afe75（12-18，池传 true）；ad39da0566、c7d010bc64（12-16）；写槽钩子 eafafa0cff（12-24）。
- 重要：计数/标记清除两种模式都走这条，所以“两模式只差 3.5%”不能排除计数机制。
- 证实：临时计数器数 settleReplacedCountedValue 进入次数与“走到 giveBack”次数（预期后者为 0）；或 callgrind/VTune 指令数。
- 去掉：FrameLayout 上在建计划时记“本图没有受计数槽”，这种图的帧不 markHoldsCounts，不清副表，release 直接跳过。

#### F2 RETN 新增“借用返回值要不要加计数”的现场推导
- 处：gv:847 → exec/graph_runtime_support.cpp:1594 retainBorrowedGraphReturn
- 旧：没有。
- 新 [读]：跨文件调用；execPlanAtVersion；`refBorrowedAt.empty()` 永远不成立（exec_plan.cpp:3602 按节点数 assign）；
  于是 valueBehindGates(tail) → branchOfNode（unordered_map 查找）→ armResultsOf → 读 choiceSlot → 再解析 → branchOfNode 再查一次（未命中）→ 发现不是借用，返回。
  fib 的尾值正好是 if 的汇合，所以每次返回都走全程（两次哈希查找）。
- 引入：9d7a392686（12-21）。
- 证实：计数该函数中走过 refBorrowedAt.empty() 之后的次数与 retain 次数（fib 应为 N 与 0）。
- 去掉：建计划时算一个 bool“没有任何节点是借用的/尾值不可能借用”，为假直接返回；更好是编进 RETN 的 flag。

#### F3 调用/汇合/返回处的计划行与故障门钩子（行表为空也照走）
- 处：gv:673-686 callInputFailure；gv:1751 prepareCallFrameForSlot（oc:423-437）；gv:leaveActivationWith（约 693-724）与 label_JOIN 的 runNode（oc:333-361）
- 旧：FUNC 侧没有任何钩子；RETN、JOIN 各一次轻 runNode。
- 新 [读]：每次 FUNC 之前 planOf + siteOfSlot + faultAmongInputs（跨文件）；进帧后 planOf×2 + applyRefEntriesBeforeCall + applyRefIncomingFormals（跨文件）；
  RETN/JOIN 的 runNode 多了 faultAmongInputs、ReturnedValueFrameScope 构造+析构（kernel/core/rtdata/foreign.cpp:388-396，两次跨文件调用读写 thread_local）、refTransfersOperandAt 判断、applyRefEntriesAtPosition；另有 fastVmFrameReturns（thread_local 钩子，fastvm.h:116）。
- 每个激活 execPlanAtVersion 约 9 次（旧约 1-2 次）[读后数]，每次还调 environmentTableEpoch()（exec_plan_store.cpp:92-105，program.cpp:63；5e69496e21，12-21）。
- 引入：f4dbf24fb0（12-16 门）、0e6bee47e0（12-17 过调用边界交接计数）、88c3428a69/3153d91a9b（ValueFrameScope）。
- 证实：profile 构建现成计数器 execPlanOf + execPlanCacheHits ÷ 调用次数（oc:164-196，只覆盖经 planOf 的那些）。
- 去掉：compile.cpp 在发 FUNC/JOIN/RETN 时按计划判定“此位置无行、输入类型无失败形式”，置 flag 走无钩子快路径；帧上缓存 plan 指针一次取用；epoch 检查挪到进入解释器时。

#### F4 PICK 丢了内联快路径
- 处：gv:1297-1310 → fvm/runtime_support.cpp:24-72
- 旧：`withCnt()==0` 时内联 `fastFrameGet<bool>`，只有多臂匹配才调 selectBranchArm。
- 新 [读]：一律跨文件调 selectBranchArm：GUARD、nargs/wargs 解码、frame->get<bool>、frameLayout、planOf、查 armReleaseActions 是否空。
- 引入：286e8b3d2b（12-17 未选臂的引用在分支头释放）。证实：反汇编 label_PICK 是否有 call；函数进入计数。
- 去掉：编译时无 armRelease 行就置 flag，恢复内联两臂路径。

#### F5 每条字节码都问一次帧故障状态
- 处：gv:176-201 NEXT/JUMP → faultSkipAtPc（gv:413）→ fr:397-402、faultStateSlot()
- 旧：取指→跳转。
- 新 [读]：每条指令读 layout_、dynamicAreaType_->size()、loopBorrowedFlags，算出尾部指针再对齐、解引用判空，然后 bc 取两次。fib 每个内部激活约 12 条。
  RETN 里 handleFaultedReturn（gv:734）、JOIN 里 frameHasFaults（gv:1334）再各问一次。
- 引入：017d465441（12-18）、8484d5fff1（12-22）。
- 证实：反汇编 ISUB 处理器指令数两版对比；硬件 instructions 计数。
- 去掉：记录故障时切换到“带门”的分发表（opTable 机制已有，gv:658）；正常路径零成本。

#### F6 取帧/还帧的其他新增
- fr acquire：activityTable 原子读比较；initializeLoopRounds()（exec_plan_store.cpp:494，跨文件 + execPlanAtVersion + 空循环表遍历；e455a14123 12-21）。
- fr release：FrameActivities::releaseAll（frame_activities.cpp:320/146，哈希分桶 + 原子读；d00d2ffabe 12-17）、clearFaultState()（frame.cpp:21）。
- 证实：函数进入计数。去掉：FrameLayout 记 hasLoops / mayOpenActivity，为假时跳过。

#### F7 次要 / [推]
- 分发外多了 `for(;;)` + `try`，加上 gotovm 函数从 1186 行长到 2935 行、多个按引用捕获的 lambda：[推] 寄存器分配变差，currFrame/pc/bc 被迫落栈。证实：看旧新 ISUB 处理器汇编里的栈读写。去掉：冷指令体移出成 noinline 函数。
- FUNC 多 hasArrayHandoff（call_handoff.h:43）、exitBehavior() 判断：很小。
- 递归深度检查 push()（fastvm.cpp:1005）两版都有；安全点两版都有。

### 3. nvm（nodevm.cpp，1363→1996 ms）

#### N1 每个激活都钉住一次 Program（互斥锁）
- 处：nodevm.cpp:615 `walk.closure = ProgramHold(*context_, rootProgram)`；src/kernel/runtime/program.cpp:878-928
- 旧：`walk.program = rootProgram` 裸指针赋值。
- 新 [读]：构造 pin（mutex 锁 + unordered_map 查找自增），析构 unpin（再锁 + 查找 + 递减）。每次调用两次加解锁、两次哈希。
- 引入：00bb49731e（12-30）。
- 证实：计数 GCGraphManager::pin 次数（应≈fib 调用数）；d938 与其前一笔对照指令数。
- 去掉：同步调用里调用者已持根，walk 只借裸指针；仅在挂起成 activity 或尾调用换 program 时钉。

#### N2 每节点钩子变重
- 处：nodevm.cpp:2486-2700 的节点循环
- 新增 [读]：positionValueAt、faultGateSkipsNode、BranchMerge 的故障判断、FUNC/CALL 前的 faultOfInputs、dispatchNode + try/catch、runNode 内 ReturnedValueFrameScope 与 faultAmongInputs。
- 引入：017d465441/6b7c05c49d（12-18）、47d2e53132（12-21）、a213b205eb（12-16）。
- 去掉：同 F3、F5：图无故障时整段跳过；按计划预先标“此位置无行”。

#### N3 每次调用的边界与帧
- onFunc：crossesFaultBoundaryAt/exitBehavior/exitValueType、prepareCallFrame（planOf×1-2）、finishCallResult；CallFrameScope。
- 帧：同 F1（nvm 池也传 true，nodevm.cpp:303 旧版无）、F6；call() 进出还有 frameSize 复核与 finishFaultedExit。
- run() 里每个激活 execPlanAtVersion + nodesOfTopo() 拷贝 + resolvedOpersOf 哈希：后两项旧版已有 [读]，不算退化但可缓存。

### 4. 未查
- jit（105→175 ms）的蹦床与 x64 发码未读；F1/F2 的运行时函数大概率同样被调用 [推]。
- 编译 45→105 ms 不在本任务内；它占总时间里约 60 ms 的增量，应单独查。

### 5. 建议的验证顺序
一次做四个消融开关各测指令数：池不持计数(F1)、跳过 retainBorrowedGraphReturn(F2)、NEXT 去故障门(F5)、nvm 去 ProgramHold(N1)；剩余差额归 F3/F4/F6。
