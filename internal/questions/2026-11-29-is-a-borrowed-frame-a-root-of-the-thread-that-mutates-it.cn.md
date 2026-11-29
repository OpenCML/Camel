# 问作者：一个被借给别的线程运行的帧，是"池所属那个线程的根"还是"正在改它的那个线程的根"

2026-11-29。发现于 `lane/parallel-tasks`（`0b2ada29a8` 之后），目的是给 `kForkTakeEnabled` 打开清障。**本树实测，不是推演**；`kForkTakeEnabled` 仍是 `false`，我没有翻。

## 一、要打开开关，卡在这一条上

`src/stdlib/std/prl/handoff.cpp:138` `constexpr bool kForkTakeEnabled = false;`。把它临时改成 `true`、只跑 `test/plans/feat/para/handoff.plan.toml` 的 `fault_deep.prl`（`test/cases/para/handoff/fault_deep.cml`），三条判别性读数：

| 命令 | 读数 |
|---|---|
| `-t 4 ... std::prl`（默认 moving 收集器） | `[INFO] expected exit 1, got signal SIGSEGV (rc=139)`，`[stdout] Attempted division by zero. / 305` 一行后崩，stderr 空 |
| `--gc kind=mark-sweep -t 4 ... std::prl` | **PASS**：跑完，得到 31:36 的 `RuntimeDiag::IndexOutOfRange`（索引 105） |
| `--gc-check verify=both -t 4 ... std::prl` | `SIGSEGV (rc=139)` |

同一份修复后另有一次读数是 `down` 撞 1000 递归上限（`Maximum recursion depth (1000) exceeded`，`fault_deep.cml:15:45`），而不是崩。崩 / 槽变成垃圾 / 正常，三种形态只有**移动式收集器**时出现 ⇒ 障碍是"被借出去的那个激活所在的帧，移动式收集器看不见它是（或谁的）根"。

## 二、为什么不是"少登记一个根"

那个帧**已经在根集里**了：

- `src/kernel/include/camel/core/context/frame.h:448-458`：每个 `FramePool` 用 `registerExternalRootTracer(this, "FramePool.activeFrames", traceActiveFrames)` 把自己登记成根来源；`src/stdlib/std/fvm/fastvm.h:522` 里 FastVM 的池正是这样登记的。
- `src/kernel/include/camel/core/context/frame.h:627-636` 的 `forEachActiveFrame` 从 `base_` 往上走到 `top_`；被借的帧是调用方池里**已 acquire、未 release** 的活动帧（它只在 `fastvm.cpp` 的 `releaseForkedFrame` 里还回），所以它落在被走到的范围里。
- `src/kernel/include/camel/core/context/frame.h:658-676` 的 `traceActiveFrames` 会 `updateRefs` 它的动态区与静态区。

所以"多登记一个根"这条是空的 —— 根已经登记了。缺的是**这个根属于谁**：

- `src/stdlib/std/fvm/fastvm.cpp:209-211` 的注释写的是现行约定：**"The frame stays here, in the pool it came from, until the caller has the value: the thread that runs it never gives it back, because a pool belongs to its own interpreter."**
- 但 `src/stdlib/std/prl/handoff.cpp:178-206` 的 `runFork` 让**另一个线程**在这个帧上跑整个激活（`callPrepared`），也就是改这个帧的槽；而池的 tracer 是**池所属线程**的根来源。
- 同时 `src/stdlib/std/prl/handoff.cpp:208-217` 的 `joinFork` 把调用方挂在 `handle->done.wait(...)` 上：那既不是收集器的 safepoint，也没走调度器给阻塞等待登记的那对钩子（`src/stdlib/std/prl/taskflow.cpp:1328-1332` 的 `setBlockingWaitHooks`，只登记调度器自己的等待）。

于是收集器看到的局面是：一个根，归属"停在等待里的线程"，正被"另一个线程"写。**根的定义（属于哪个线程、停止世界时由谁保证它静止）要变**，这不是加一行登记。

## 三、我停在这里的原因

按派工给的停手条件 (a)：改根集要动**跨线程/跨栈的约定**（不是"多登记一个根"，而是"根的定义要变"）⇒ 停，写卡，不自行改。可选的方向（不主张，只列，等作者定）：

1. **借出期间把帧登记成"被借根"**：收集器扫它时不要求它静止，而是让出借线程在 `join` 里成为 safepoint（`joinFork` 的等待换成调度器能看见的阻塞等待），并让子激活在写槽前也处于 safepoint 协议内。
2. **借出期间不写调用方的帧**：把子激活的槽落在 worker 自己的帧里，`join` 时再抄回调用方槽（代价是返回时一次拷贝，不含递归热路径）。
3. **开关保持关**，把这半留给"fork 的收集器协议"这条独立活。

## 四、别的都试过了

- `0b2ada29a8` 修掉的是另一半（跨 fork 的故障路上，帧与句柄比等待活得久：`drainPendingFork`/`joinPendingFork` 先 `join` 再清、再还帧，而子激活的故障正是从 `join` 抛出 ⇒ `forkedFrames_` 留旧键、宿主已 `delete` handle、下一次 fork 拿到同一地址、`emplace` 静默撞键、释放已释放的帧 ⇒ 栈式池双释放）。修完后 `fault_deep.prl` 从"稳定崩"变成"崩或撞递归上限"，说明这半确实是缺陷，也说明它不是剩下那半。
- 开关 OFF 的交付树：`para.handoff` 28/28、`feat/para` 108/108，与修复前一致。

## 答复（决策者，2026-11-29）

运行时协议，按并行调度设计定：取走的子激活在工作线程自己池里的帧上跑——取走时把实参抄进去，汇合时只把结果写回调用方的结果槽。依据：帧池每个线程一份、安全点只放在任务边界（docs/design/parallel-scheduling/README.cn.md"热路径上没有共享锁"一节）；拷贝只在真被取走时发生，合 work-first。不取"跨线程的被借根"：它要另造一套根模型，与"每线程一份池"冲突。汇合处的等待用调度器已登记的阻塞等待（与 taskflow 里那处钩子同一套），不另造。

验收：开关打开后，`-t 4` 下 `fault_deep.prl` 在默认收集器与 `--gc-check verify=both` 下各连跑 20 次全过；`para.handoff` 与 `feat/para` 结果不变，再在同一车道真正打开开关。
