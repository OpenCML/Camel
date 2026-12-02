# fork 交接的有根化 —— 设计（草案）

**行号核对树** `47f62504f4`（`origin/integration`，均在此尖 `git grep` 过）　**证据基** `lane/prl-parallel-forkbody-safepoint @ a43f175ed8`　**状态** 草案，待决策者答；**不含代码**。

## 结论

三件洞（fork body 漏接安全点、`joinFork` 的等待未声明、`args`/`value` 跨线程无根）**一笔改完**：等待处按 prl 自己的规矩出区，并让交接的每个 slot 都落在**已有的根**上——`args` 换成 GC 元组 + `mm::RootHandle` 持有，`value` 不再过 handle，由子线程在区内直接写进**调用者帧的 `resultSlot`**。**不新增根来源。**

## 1 在飞交接的生命周期（`handoff.cpp:134-160`）

提交（`takeCallForFork`，`handoff.cpp:191-246`）登记三样，全在 `ForkHandle` 里：`argTuple`（GC 元组 + 其 `RootHandle`）、`callerFrame`、`resultSlot`；删掉裸字段 `args`（`:226`）与 `value`（`:289-294` 赋值、`:320` 读取）。

**注销**：`joinFork` 读完把 handle 推进 `retired_`（`:366`、`:372`），`destroyForkHandles` 删 handle 时 `RootHandle` 析构、从 `rootHandles_` 链表解链（`gen.cpp:247-260`）——注销点即"父线程读过值"之后，与今天的 retire 同一处，**不新增时序**。

**异常/取消**：子线程 fault 只写 `handle->fault`（`:299`），值不写；父线程 `takePendingFork` 抛出（`fastvm.cpp:277-293`），帧槽不被读；`abandonPendingFork`（`fastvm.cpp:317` 起）仍等子任务结束；run 结束 `~TaskflowBytecodeHandoff` 等 `tasksPending_` 归零才删（`handoff.cpp:70-72`）。

## 2 收集器在哪一步读它

`safepoint()`（`gen.cpp:388`）停世界后调 `collectAtSafepointUnlocked`（`:817`，`:825` 断言 `atSafepoint_`）。根枚举是**既有两处**：minor `relocateYoung`（`gen.cpp:1007`）与 major `markRef`（`:1504`），`RootHandle::trace` 与帧（`taskflow_frame_pool.cpp:67` 注册的 tracer）在同一次枚举里——**不是额外一遍**；搬动前枚举、同一 trace 在搬动后回填（`root_handle.h:41-45`）。元组自身的槽由其 `TupleType` 描述。

## 3 谁持锁

`RootHandle` 链入/链出各取一次分配器锁（`gen.cpp:247-260`），收集器持同一把锁枚举（函数名即 `...Unlocked`）。**join 侧不需要锁**：值在调用者自己的帧槽，只有父线程读写；元组提交后只被取走线程在 claim 时读一次（`fastvm.cpp:219-245`），父线程不再触碰；handle 的 `state` 已 release/acquire 发布（`handoff.cpp:302-303`）。

## 4 等待怎么声明：prl 的 `region.leave()/enter()`，不是 `BlockingWaitScope`

`mm::BlockingWaitScope` 在 `src/stdlib/std/prl/` **零使用**（全仓唯一使用点 `src/stdlib/process/operators.cpp:65`）。prl 内部"会等就出区"的等价声明是 `TaskflowGcRegion::leave()`/`enter()`（`taskflow.cpp` 18 处；A 类 1/2/4 处即此写法）。闸侧 hook（`taskflow.cpp:344-354`）是给 **prl 之外**代码用的同一机制：记 `ts.depth`、逐层 `gate.leave`，回来逐层 `gate.enter`，**但不维护 `TaskflowGcRegion::held_`**；在 prl 内部对已持有的 region 用它会让 `held_` 与实际深度脱节（析构不再 leave）⇒ **用 `region.leave()/enter()`**，与 A 类一致，也不引入第二种声明。

**因此要把"调用者的区"送到 `joinFork`**：hook 现在只有 `host`（`handoff.cpp:45/50`），区在 `HostedCall::call`（`handoff.h:89`）与 `runForkBody`（`handoff.cpp:269`）手里 ⇒ 加 `thread_local TaskflowGcRegion *tActiveRegion`，两处入口设置、退出恢复。

**等待点三个**（本改动内）：`joinFork` 主自旋 `handoff.cpp:317-319`、同组兄弟 `:356-358`、fastvm `abandonPendingFork` 等待（`fastvm.cpp:317` 起，复用同一 `tActiveRegion`）。

**不动的**：闸内等别人出区（`taskflow.cpp:459-475`，自带 500 ms 上限与 `give_up` 计数）是闸的规矩；teardown 的 `wait_for_all`（`handoff.cpp:421`/`:502`、`:70-72`）不持区。

## 5 选型：乙

**乙（采用）**：`args` → `rtdata::Tuple`（`tuple.h:91`，类型取 `site->directCallArgTypes()`）+ `mm::RootHandle`（`root_handle.h:30-70`）持有；`value` → 调用者帧 `resultSlot`（`fastvm.h:97`，帧上 `pendingForkSlot` 已在记它：`frame.h:286-294`）。**根来源就是既有的 `rootHandles_` 与帧池那一套，没有新表。**

**甲（不采用）**：用 `registerExternalRootTracer`（`gen.cpp:225-241`；prl 已用它注册帧池 `taskflow_frame_pool.cpp:67`）登记 fork 在飞表，条目 `{slot_t *slots, const type::Type *const *types, size_t n}`，tracer 在 `:1007`/`:1504` 两阶段各走一遍。代价：能复用注册点，但**表本身是第二套根**，表项（提交/注销改）与 tracer（收集时读）需同一把锁担保；好处是每次 fork 零分配。

**判**：乙——口径"不另起第二套"，且"谁活着"由 handle 一个对象说清，注销 = 析构。

## 6 落地顺序

**一笔提交、两段可读**（不能拆两笔：段 A 单独提交必然红，而那段红正是证据枝今天的 `gave_up=1`）。

- **段 A**：`runForkBody` 的 `FastVmSafepointScope`（`handoff.cpp:264-305`）+ 三处等待声明 + `tActiveRegion`；单独读：`prl_handoff_functional` 红（= 证据枝现状）、poison 300 次 0 错值。
- **段 B**：元组 + `RootHandle` + value 入帧；读：`prl_handoff_functional` 6/6 绿且 `gave_up=0`、poison 默认/`-t 8`/`-t 1` 各 300 次 0 非正确、无 poison 300 次 0 非正确、`feat/para`+`smoke` 两遍、`-AsMerge`。

## 影响面（不缩）

`fastvm.h:79-107`（`argValues` 去留）、`fastvm.cpp:205-208`（捕获点改元组）、`:277-293`（`takePendingFork` 改读帧槽）、`handoff.cpp:134-160`/`:221-229`/`:264-305`/`:307` 起、`handoff.h:89` 与 §4 的 `tActiveRegion` 设值点。范围外：`offerCallForFork` 的 `openCalls`/`kForkDepthCeiling(64)` 闸不动——P0 改的是**触发次数**（∝n 的 65535 → 15），不是路径；`merge_sort_pure` 今天 `fork: calls=0`，实测面是 poison/map 类形状（`taken=144`）。