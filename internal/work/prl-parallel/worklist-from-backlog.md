# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入prl 并行加速。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。
## C-1204-163

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`backend`
- 现状态：`待做`

**来源**

**`shapes.prl_off` 的 verify 红：`the run gave both readings or neither: refused=false off line=false`**

**内容与判据**

销 `C-1204-159` 那趟 `handoff.plan.toml -Tier slow` 里带出来的**既有** verify 红：同组的 `shapes.fvm`/`shapes.prl_counts`/`shapes.prl_off`/`shapes.prl_gc_stress_{generational,major}` 五条是 60 s 超时（`2026-12-05-daily-all-6189227241-reds.tsv` 里已是 `timeout`，属既有红，不在 `C-1204-159` 范围），而 `shapes.prl_off` **另带一条 verify 判据失败**：`refused=false off line=false`——即“两个读数要么都给、要么都不给”这条判据不成立，说明 `prl_off`（手交关闭）这一路在 `shapes` 上确实有行为差异，**不是计时问题**。**要**：① 先判它是“`prl_off` 关交接后行为变了”（真回归）还是“verify 写法太严”（判据问题）——读 `test/plans/feat/para/handoff.plan.toml` 里 `shapes.prl_off` 的 `verify_*` 与 `test/cases/.../shapes.cml`；② 真回归就归到 `prl-element-grain` 那条线（它是 `prl_off` 的实现方）或开修复；③ 判据问题就改 verify（`铁律 14`：不为变绿改语义）。**判据**：`shapes.prl_off` 在尖上 `[PASS]`，或 verify 改成“两种读数各自成立”的写法并给出原文。

**原备注**

协调者
## C-1204-190

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`—`
- 现状态：`待做`

**来源**

`lane-arrangeable` 读实现发现（12-06 05:00）

**内容与判据**

**prl 在异常拆栈路径上跳过被放弃调用位置的 rows**：`abandonPendingCall` 只“等、丢值、还帧”、**不跑该调用位置的 rows**（`src/stdlib/std/prl/taskflow.cpp:3260-3280` 注释 “Only the outcome is dropped”）⇒ 调用者若在该调用位置有闭包 give-back，prl 会跳过它，而 nvm/fvm/jit 不会 ⇒ **同一程序在后端间行为不一致**（资源给回少一次）。**既有行为**（单槽的 abandon 也一样），不是两槽那份引入的。判据：同形状程序在四后端上 `--gc-check foreign` 的 `released/live` 读数一致；或明确写成 prl 的已知差异并有一条用例钉住。

**原备注**

（无）
## C-1204-221

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`runtime`
- 现状态：`待做`

**来源**

**`std::prl` 的亏损只在“元素体里有用户递归调用”的循环：每格要唤醒一次（`clock_nanosleep` 7.5k–9.4k 次、`sched_yield` 17.8k 次、futex 只 19–400 次），`user` 不动而 wall 涨 4.7×**

**内容与判据**

2026-12-06 同机 Release 探针（探针枝 `lane/release-0-3-0-prl-tail-cost-probe @ 113ef0930c`）：纯循环 `map` 4e5 `-t1` 0.55 s vs `-t4` 0.58 s（1.05×）、`filter`/`unordered_foreach`/模块算子 1.0×、**递归体 `call_4e3` 0.28 s → 1.30 s（4.7×）**、`map_chunks` 0.71 s → 3.09–3.91 s（4.4–5.5×）；`/usr/bin/time -v` + `strace -f -c`：`user` 0.22→0.28 s 几乎不动，自愿换入 4 → 21 100，`clock_nanosleep` 7 548–9 419 次、`sched_yield` 17 786 次，futex 仅 19–400 次 ⇒ **不是票、不是批、不是 join 停车，是“每格太小、池子为它醒一次”：每格 1.9–7 次睡眠/唤醒，一次唤醒 ~130 µs 而该格活 ~70 µs（醒比干贵）**。每轮侧：`-t1` 242 ns、`-t4` 240 ns（宽度不花钱）、`nvm` 208 ns、旧尖 63 ns。**要**：① 纯循环 `-t4` ≤ `-t1`×1.1（已达标）；② `call_4e3 -t4` ≤0.40 s 且**每格睡眠/唤醒 ≤0.1 次**；③ `map_chunks -t4` ≤0.9 s（顺带收回 fast 层那 +8.26 s）；④ 每轮 ≤100 ns（需先在 profile 构建里加分步计时，Release 编译为空）。

**原备注**

已派 lane-arrangeable（先出读数与方案再动代码；profile 计时已批但须先报计数器名字与位置）
## C-1204-222

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`runtime`
- 现状态：`待做`

**来源**

**`std::prl` 的 GC 闸会放弃回收：`gave_up=4` / `gave_up=3`，堆上限在那段时间不成立**

**内容与判据**

142 里两条记成 `timed out`（`prl_handoff_functional/prl.gc_stress_generational`、`…gc_stress_major`），单独点名重跑是**断言失败**（`Error: gave_up=4: the gate gave up on a collection`），机制原文 `[taskflow] gc: no collection for 3 polls in a row: a thread has been inside a GC region for at least 500 ms (flows=4 rss_mb=38 reason=taskflow graph boundary)`，计数器 `capped=544 gave_up=4 backoff=110212 wait_ms=2005.6 max_wait_ms=502.0 collect_ms=0.2 heap_major=0 heap_requested=2 heap_deferred=2`（另一条 `capped=785 gave_up=3`）；load 72.51 与 25.55 下都复现 ⇒ **不是负载**。**要**：查“一个线程在 GC region 里 ≥500 ms”为什么不放行（region 进来没出去、还是边界在等 join）；给出每 poll 的等待与放行判据；判据：两条用例绿、`gave_up=0`，且 `wait_ms/max_wait_ms` 不升。**记账纪律**：142 红表按真红补登（`note-tip-reds --tip 30879c57d469`），143 按已知红对照。

**原备注**

待派（需要 GC/边界owner）
