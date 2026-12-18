# until：等待由运行时持有——定时表、虚拟钟、PRL 的 Wait 挂到单路径

**状态**（12-18，裁定 `D-1218-36`）：施工分两半。**前半**（`lane-exec-unify` 本卡）：单钟、Context 所有的 `ArrivalTable`（`WaitId`/`registerWait`/`forget`）、D2 算子声明钩子、虚拟钟、nvm/prl `clock=virtual`、表 API 判据。**PRL 的 Wait** 不另开走法，挂到 `lane-prl-each` 的 P3/P4 之后（排期页 `internal/plans/release-0-3-0-plan.cn.md` §「12-18 车道排期与依赖」）。依据：`docs/language/04_execution_model.md` §4.3.5（222–245 行）。

## 1. 硬约束

- PRL 的 `runLinearBody`/`runNodesInRange` 是递归 C++ 栈；`__time_until__` 返回 `slot_t`，没有"未完成"的返回形状；`sleep` 是 CALL 节点，等待在 callee 的线性走法里（`time.cml:43-45`；`plan_regions` 拒的正是 callee 图）。
- 所以只在 `switch` 里加一个 `LinearAction::Wait` 不够：不把线性走法改成可保存/可恢复的激活，就只剩 worker 阻塞（已否）或每条等待占一个线程（已否）两条路。

## 2. 裁定

- **不另造 `runWaitWalk`**：含等待节点的图另走一条走法是 PRL 的第二条执行路径，正撞 prl 单路径（P3 改成单线程走字节码、P6 删逐节点那条路）；在要删的递归走法旁再造显式激活栈，等于给 P6 多删一份。
- **可恢复激活长在单路径上**：字节码走法的状态本来就是 pc+帧（与 fvm `producerResumePc_` 同形）；`Wait` 是一条让出指令，到点把（帧, pc）投回就绪队列。挂 `lane-prl-each` 的 P3/P4；下面第 3 节的登记 / forget / 取消 / 根规则原样留用。
- **表与钟归 Context 所有**（`D-1218-36` 改 D3）：`ArrivalTable` 与时钟源（真实/虚拟）归这次运行的 `Context` 所有、随它析构（与 `C-1216-190` 收回 `FrameActivities` 同一条规则）；"两次 run 各一个 now"自然成立；driver 线程要共用就做成 Context 持有的句柄，共用的只是线程；run 结束或 Context 析构清掉待等、停 driver。
- **时钟只一处**：`__time_now__` 与 `ArrivalTable::clockNow()` 合并；真实模式 epoch 秒 `double`，醒来后重读 now、保证不早于 t；虚拟起点 `0.0`；系统钟跳变不特判。
- **算子声明钩子（D2）**：`OperatorSemantics`/`OperatorTable` 上可选的"开始等待"声明，与 `arrivesLater` 并列，返回 deadline / 等待请求；不做 URI 特判；阻塞 `until` 内核留给顺序后端。
- **表 API**：`WaitId` 稳定，每次节点激活一枚、不复用；`register(deadline, completion/ready queue)`；`forget(WaitId)` 与到期在同一把锁下线性化（忘记赢 → 不回调、不写结果、不投后继；无回调、无结果写、后继永不就绪；已到达后再 forget 是 no-op）；`waitFor` 保留给 nvm/fvm/jit，PRL 不再调它。
- **虚拟钟入口**：pass 参数 `clock=virtual`（无环境变量、无 `test_support` 入口），至少 nvm+prl，fvm/jit 便宜则做。
- **不在本卡**：`ticks`、`with_timeout` 另立卡（`C-1216-191`/`C-1216-192`，紧接本卡派）；结构化计划拒 `arrivesLater` 节点保持；不改执行语义。

## 3. PRL 的 Wait（后半，挂 P3/P4；规则留用）

- 节点状态 `WaitNodeState { Ready, Waiting, Arrived, Cancelled }`；一 `WaitId` 一枚，另存 `activationId`（每次激活递增、不复用）、帧、计划、节点下标；落点在 `runNodesInRange` 与 `runLinearBody` 的同一 `Wait` 动作（不是算子体调用）；普通节点走原 `LinearAction` 分支。
- 登记由调度器在 Wait 动作里做：D2 钩子返回 `WaitRequest{deadline}` → `registerWait(deadline, WaitId, 回调)`；真实钟 driver 或虚拟钟 `AdvanceVirtualClock`（调度器无可运行节点时调）标到点；表回调只把 `Arrived` 写进该记录并向调度器就绪队列投一个运行项，不执行、不碰后继；后继就绪只在"表标完成且调度器处理完成"之后。
- 取消：每激活 atomic `cancelled`；**每个节点边界**检查（已开始的节点不抢占、不撤销；被取消轮后继不开始、不产出输出，如 `LOSER_RAN`）；race 输家、find 命中、流不再拉只决定何时 forget。
- 根：停住的激活挂外部根（`FrameActivities`/GC gate 运行根）；`region.leave()` 在登记后、离开前；完成/忘记时释放根、归还帧；不改 GC 根协议本身。

## 4. 本卡（前半）的落与判据

- 落：单钟；Context 所有的 `ArrivalTable` 与钟源；`WaitId`/`registerWait`/`forget`；D2 声明钩子；虚拟钟；nvm/prl `clock=virtual`。
- 判据：同一用例两次虚拟钟运行 stdout 逐字节相同；不早于 t；虚拟 sleep 负/NaN/过去值；unused-wait 警告且不执行（虚拟钟不前进）；nvm/fvm/jit 既有用例；结构化计划拒绝保持；run 结束/Context 析构清等待；**"N 轮 `sleep(d)` 模拟经过 = d（不是 N·d）"的重叠判据等 PRL Wait（P3/P4）落地再量**，本卡交回写明未落。
- 读数：fast 层 + 点名用例，对 `internal/reports/2026-12-18-promotion-279-reds.tsv` 逐名比 0 新红 0 新崩；`code-size`。