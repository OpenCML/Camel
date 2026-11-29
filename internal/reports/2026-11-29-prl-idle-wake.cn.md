# `std::prl` 的空闲停/醒：读数、被否掉的方向、误差棒（交接）

车道 `speed-timing`，工作树 `D:\Projects\Camel-wt\backend-speed`（只读定位在 `Camel-wt\perf`，合并试验在 `backend-speed` 的 `lane/prl-task-granularity`，已撤回）。宿主 `[load]` 22–47 且从不静，全部 wall/cpu 只当量级。

这一页是为了让下一个人**不要重走"任务粒度"那条路**，并且知道在这台机上什么样的差别才值得相信。

## 现读数

```
kfold（--arg n=440 --arg epochs=200，8 折，并行宽度小）
  std::fvm  -t 1 / -t 16 ：wall 1.73-1.76 / 1.08-1.13 左右，user 与 sys 同 -t 1，无标度
  std::jit  同上           ：wall 0.36-0.37，cpu 0.34
  std::prl  -t 1  ：wall 1.81-1.91  user 1.78-1.82   sys 0.01-0.02   vcsw 15-17
  std::prl  -t 2  ：wall 3.68-4.19  user 4.50-5.10   sys 1.88-2.54   vcsw 66,962-148,370
  std::prl  -t 4  ：wall 3.69-8.66  user 4.70-13.36  sys 3.03-18.83  vcsw 221,334-933,873
  std::prl  -t 16 ：wall 4.53-9.12  user 6.25-13.37  sys 7.48-54.87  vcsw 651,064-1,296,705

monte_carlo（--arg seeds=8 --arg m=1000000，宽度大）
  std::prl  -t 1  ：wall 1.08-1.25  user 1.06-1.17  sys 0.01-0.02
  std::prl  -t 16 ：wall 0.61-0.86  user 3.74-5.45  sys 0.02-0.14  vcsw 83-140

strace -f -c（只取次数/占比；耗时被 ptrace 放大，不可用）
  kfold -t 4 ：futex 80,779-120,781（约 35-40% 是 EAGAIN），sched_yield 251-421
  kfold -t 16：futex 177,738（其中 65,446 EAGAIN），sched_yield 2,156
  mc    -t 16：futex 38，sched_yield 2,946
```

判读：**爆炸只属 `std::prl`**（`fvm`/`jit` 的 `-t 16` 与 `-t 1` 无区别），拐点在 **`-t 2` 就已经出现**。两种程序表现相反——`kfold` 是 `sys` 与 `vcsw` 一起涨、`wall` 也变差（条件变量那一侧：停/醒）；`monte_carlo` 的 `sys` 几乎为零，代价在用户态 `sched_yield`（自旋那一侧）。输出摘要逐配置一致：`kfold` `10667a`、`monte_carlo` `b4e72c`、`mandelbrot_rows` `4c8206`。

## 被否掉的方向：任务粒度

原假设是"一个节点一个 `tf::Task` ⇒ 每任务一次调度动作 ⇒ 停/醒多"，据此把单前驱单后继的节点链合并成一个任务（`taskflow.cpp` 的 `buildRuntimeNodeTasks`，+170/−53，`addEdge` 里跳过同任务自连），任务数下降，读数反而上移：

```
kfold -t 4  sys 8.3-11.6 → 8.86-18.83   futex 313,719 → 422,203   wall 变差
kfold -t 16 sys 13.48-35.12 → 46.49-54.87  futex 377,866 → 425,654
DIGEST 五个配置（fvm1/fvm16/prl1/prl4/prl16）全一致 ⇒ 不是少算
feat/para -Tier fast：改后 105/105、同尖裸读 105/105 ⇒ 新增红名 0
```

**改动已撤回**（`git checkout --`，枝干净，无提交）。结论写成"**未分离出收益 + `futex` 次数上升**"：任务数不是主变量，且合并把可并行的相邻节点串成一个任务、并行度下降。

替代假设（待验证，尚未开做）：**停/醒次数 ≈ 进执行器的次数 × 线程数**，与任务数无关。`runOnExecutor`（`src/stdlib/std/prl/taskflow.cpp:1909-1924`）对每个 comprehension 元素调一次 `executor_.run(flow).get()`，从非 worker 线程进入时要唤醒并收拢全部 worker，退出再收一遍；`kfold` 是 8 折 × 200 轮，内层每轮还要 `corun`。

## 误差棒与双峰（判据的唯一依据）

同一份代码（`079ff36cf4`）、同一批、同一把尺子，连跑 6 次 `kfold -t 4`（`[load]` 30–32）：

```
r=1 wall 5.99 user 8.92 sys 10.26 vcsw 791,778      r=4 wall 4.44 user 5.76 sys 4.31 vcsw 280,944
r=2 wall 6.14 user 9.24 sys 10.16 vcsw 696,114      r=5 wall 4.60 user 5.87 sys 4.92 vcsw 307,429
r=3 wall 5.75 user 8.08 sys  9.78 vcsw 785,389      r=6 wall 3.69 user 4.70 sys 3.03 vcsw 221,334
⇒ wall 3.69-6.14（1.7×）、sys 3.03-10.26（3.4×）、vcsw 22 万-79 万（3.6×）
⇒ 是**双峰**：三次 ~10 s、三次 ~4-5 s，不是连续噪声
同一批 strace：futex 80,779 / 94,986 / 91,962（**1.18×**），sched_yield 379-421
```

跨批次（`[load]` 分别 39–47 / 14–21 / 18–27 / 30–32）同格 `kfold -t 4`：`futex` 12 万 ↔ 42 万，`sys` 3.0 ↔ 18.8 s。**跨批不可比**；`futex` **次数**是同批里最稳的尺子。

因此：`t=4`/`t=16` 的 `sys`、`vcsw` 单次或取中位数都判不出 20–50% 的改善；`t=1`（`sys` 0.01–0.02、`vcsw` 15–17）与 `t=2` 的 `sys`（1.88–2.54 s）稳定，可以当干净判据。

## 代码坐标

```
src/stdlib/std/prl/taskflow.cpp:1909-1924   runOnExecutor：一次 run 一个 executor，run().get() / corun()
src/stdlib/std/prl/taskflow.cpp:1503-1576   runScope：sequential 走 runItems，否则取 FlowInstance 池（1511-1520）
src/stdlib/std/prl/taskflow.cpp:1578-1641   runItems：逐 Item 执行（Leaf/Call/NativeCall/Mark/Branch）
src/stdlib/std/prl/taskflow.cpp:1643-...    runLinearBody：一条线性体逐节点 executeLinearNode
src/stdlib/std/prl/taskflow.cpp:2466-2526   buildRuntimeNodeTasks：一个节点一个 tf::Task（**不是主变量**）
build/taskflow-worker-stack/taskflow/core/executor.hpp（Conan 包在构建期被改写的拷贝）
  1251-1259 worker 主循环；1321-1352 `_explore_task`（MAX_STEALS=(num_queues()+1)<<1，:1351 yield）；
  1379-1440 `_wait_for_task`（2PC：prepare_wait → 扫全部 buffer 与 worker 队列 → commit_wait）
core/nonblocking_notifier.hpp:101/108/123/146/155  两阶段停与自旋里的 yield
```

`perf` 在本机不可用：`kernel.perf_event_paranoid = 4`，无 `CAP_PERFMON`。`strace -k` 拿不到符号（`camel.real` 无帧指针），停/醒的调用方归因仍缺口。

## 下一步判据（下一轮才能定"共用一次 flow entry"是否成立）

1. **同批交错**：`A1 B1 A2 B2 …` 各 6 次，`kfold -t 4` 与 `-t 16` 两格；比**配对差**（同对相除），并记录每次落在哪个峰（`sys` 10 s 侧 / 4 s 侧）。
2. 主尺子：`futex` **次数**（同批 1.18×）+ `vcsw`；`sys` 只作旁证；`wall` 只在 `kfold` 上看方向。
3. 通过条件：`t=4` 的 `futex` 中位配对比值 < 0.7，且**慢峰次数从 3/6 降到 0–1/6**（慢峰次数下降本身即收益，哪怕中位差不够）；`t=2` 的 `sys` 当作拐点是否右移的硬指标。
4. 语义面：`DIGEST` 全配置一致；`std::prl` 的 `feat`/`para` 与 `feat/compile -Tier fast` 同尖裸读逐名新增 0。

## 边界

本轮只有读数与一次已撤回的试验，没有留在树上的改动。`benchmarks/parallel` 未改（用例需要 `--arg`，用的是 shell 循环 + `/usr/bin/time -v` + `strace -f -c`）。
## 噪声底与钉核协议（补记）

上一节的双峰来自**跨批**读数。这一节说明为什么只有钉核之后这一格才能量，以及按什么协议量。

1. **"慢峰次数"是不可用量**：同一二进制、同一命令、相邻两次（`X`/`Y` 只是标签）`sys` 0.71 ↔ 10.82 s（**15×**）、`vcsw` 17k ↔ 718k（**42×**），`X`/`Y` 两个标签没有差别；上一批"6 次里 3 次慢峰"、这一批"6 次里 1 次慢峰"——`[load]` 一直在 30–41，峰落在哪次与命令、与代码都无关。**拿"慢峰次数"当判据就是把噪声当信号。**
2. **钉核塌掉两峰**：`kfold -t 4` 用 `taskset -c 0-3` 钉 4 核后，6 次 `sys` 3.71–4.28 s（离散 **1.15×**）、`wall` 2.45–2.54 s（1.04×）、`vcsw` 42 万–58 万（1.37×）⇒ **可判 20% 的改动**。而 `kfold -t 16` 钉 16 核仍然两峰（`sys` 5.61 / 7.46 / 20.18 / 22.07 / 25.38 / 28.93）——宿主 `[load]` 30/32 核，**任何 16 核集合都在被抢** ⇒ **`t=16` 只记方向、不进判据**。
3. **钉核后 `sys` 从 0.7–1.6 s 升到 3.7–4.3 s 不是变差**，是**把不可控的落地抖动换成可控的稳态**（慢峰本来就在 4–10 s 那一侧，钉核只是让每一次都落在那里）。否则下一个人会以为"钉核让它变慢了"，然后朝错的方向优化。

协议（下一刀照此执行）：

- 判别格：`kfold -t 4` + `taskset -c 0-3`，每组 ≥6 次，比**中位数与离散度**（离散 > 1.3× 就加跑 3 次）；通过 = `sys` 中位下降 ≥ 20% 且 `vcsw` 同向。
- 复核格：`t=2` 的 `sys`（历史 1.88–2.54 s，稳定），看拐点是否右移。
- 主尺子：`futex` **次数**（钉核 3 次 100,259 / 71,723 / 87,052，1.4×；未钉核同批 1.18×），3 次取中位，`sys` 作旁证。
- 语义面：`DIGEST` 全配置一致；`std::prl` 的 `feat`/`para` 与 `feat/compile -Tier fast` 两层逐名新增 0。
## A1：执行器只进一次，停/醒不在执行器（补记）

临时两个 `static std::atomic` 计数（`runOnExecutor` 的 `corun` 与 `run().get()`，跑完已 `git checkout --` 撤回，树上 `status` 空），`taskset -c 0-3`、`kfold`、每档 2 次：

```
epochs=200（1600 轮）  PRL_EXEC_ENTRY corun=0 run=1  per_round=0.001   futex 161,878 / 184,338
epochs=100（ 800 轮）  PRL_EXEC_ENTRY corun=0 run=1  per_round=0.001   futex  99,735 / 133,966
t=1                    PRL_EXEC_ENTRY corun=0 run=0  per_round=0.000   futex 10
t=2                    corun=0 run=1  futex 124,162 / 137,084   futex 自己的耗时 1.39 / 1.53 s
t=4                    corun=0 run=1  futex 159,204 / 159,117   futex 自己的耗时 4.19 / 3.79 s
t=8                    corun=0 run=1  futex 286,772 / 263,856   futex 自己的耗时 15.06 / 14.50 s
```

三件事，都是读数：

1. **整个 `kfold` 只进执行器一次**（`run=1`，没有 `corun`）；`t=1` 时连这一次都不进（走线性路径，`futex=10`）。所以"每轮进一次执行器""相邻元素/相邻轮共用一次 `run()`"这两个方向**都没有可切的东西**——`runElements` 已经把元素层合并了，执行器入口本身也不是热点。
2. **futex 的次数随轮数涨、随线程数涨**：1600 轮时 t=2 约 13 万、t=4 约 16 万、t=8 约 27 万；`t=1` 是 10。⇒ 这是一个**按轮、按参与线程数**的会合（rendezvous），不是执行器的窃取/停醒。
3. **代价来自争用，不是次数**：同一份 futex 频率下，strace 记到的 futex 自身耗时从 t=2 的 1.4 s 涨到 t=8 的 15 s。这解释了为什么 `sys` 随 `-t` 涨而 `wall` 未必涨（`kfold` 在钉核后 `t=1` 1.84 s、`t=4` 2.43 s、`t=16` 2.60 s，`wall` 几乎不变，`sys` 0.01 → 2.63 → 4.30）。

**方向（修正后）**：剩下的只有一条 —— **`TaskflowGcRegion` / `TaskflowGcGate` 的每轮会合**（`region.enter/leave`、`safepoint`、`flowStarted/flowEnded`）。执行器的调度、任务粒度、元素级合并、轮/元素共用 `run()` 都被读数排除了。

## 被否掉的方向（二）：元素级合并与执行器入口

除了上面的"任务粒度"（`buildRuntimeNodeTasks` 链合并，已撤回），这两条也**不要再去切**：

- **元素级合并**：`runElements`（`taskflow.cpp:2805-2893`）已经让一个算子的**所有元素共用一次 `run()`**：一个 `tf::Taskflow`、`helpers` 个 `ELEMENTS` 任务、chunk 自适应领取、一次 `runOnExecutor`。
- **轮/元素共用执行器入口**：A1 实测整个 `kfold` **只进执行器一次**（`run=1`，`corun=0`）。
### 推断边界：`corun=0` 不等于 `corun` 那条路没有代价

上面的 `corun=0` 只说明**没有从 worker 线程**进入执行器；`kfold` 实际走的是 `run().get()` 那条（非 worker 线程进入）。**不能**拿 `corun=0` 去否定 `corun` 路径的优化价值，也不能据此说"嵌套调用不进执行器"——它只是说这一次运行里没有 worker 发起新的 flow。

## A3'：`GcGate` 那条路的读数（两个点都对不上）

用既有的量具（`std::prl gc_stats=1`，不是新加的）：

```
t=1 / t=4 / t=16：pending_polls=0 collections=0 in_flow=0 empty=0 capped=0 gave_up=0 backoff=0 wait_ms=0.0
```

⇒ **`TaskflowGcGate::collect()` 在这条负载上一次都没跑**（一次收集都没有），`region.enter/leave` 没有触发任何会合；`443-459` 那段自旋/`sleep_for` 也没有进入。

再排掉两条：

```
std::prl bytecode=true   t=4  futex 226,536 / 193,234   futex 自身耗时 5.09 / 4.45 s
std::prl bytecode=false  t=4  futex 327,401 / 347,684   futex 自身耗时 7.83 / 8.11 s
std::prl bytecode=false  t=1  futex 10
```

⇒ 关掉字节码交给解释器那条路**更费**，所以会合不在 handoff/interpreter 一侧；而 `t=1` 时同一份代码只有 10 次 ⇒ 只有在**多线程**下才出现的争用。

按地址分组（`strace -f -e trace=futex`，`epochs=20`、`t=4`）：

```
11,000 次 futex 里，9,080 次打在同一个地址 0x5adaf1bb84f0、1,843 次打在 0x5adaf22b9950；
其余地址各 1-3 次。操作分布：FUTEX_WAKE_PRIVATE 7,050 / FUTEX_WAIT_PRIVATE 3,883
```

⇒ 是**一把锁（最多两把）在每次嵌套图调用上被抢**：`kfold` 1600 次嵌套图调用 → 13–28 万次 futex；`monte_carlo` 只有 8 次调用 → 38 次 futex。**落点未定**（地址没符号化：`strace -k` 在 `camel.real` 上拿不到帧），候选只剩三处按调用取锁的地方：帧池的共享列表（`taskflow_frame_pool.cpp`）、`handoff` 的 `interpretersMutex_`（`handoff.cpp:76/93`）、分配器自己的锁。**没有为收尾硬指其中任何一个。**
### 那 9,080 次的形状：唤醒多于等待

`9,080 / 11,000` 打在**同一地址**、`1,843` 打在第二处，其余各 1–3 次；操作分布 **`FUTEX_WAKE_PRIVATE` 7,050 / `FUTEX_WAIT_PRIVATE` 3,883`**，即 **WAKE/WAIT ≈ 1.8**。这个比值本身是形状信息：**唤醒多于等待**说明有线程在**空等、或被合并唤醒**（一次唤醒叫醒的等待者少于发起的等待），不是"每个等待都有对应的唤醒"的一对一交接。地址本身不带符号（`strace -k` 在 `camel.real` 上拿不到帧），所以只记形状、不指落点。

### A3' 第②步：逐个排除，落点仍未定

按"每次嵌套图调用取一次锁"的候选逐个量（`kfold -t 4 epochs=20`，钉 4 核；仪器都是 `static std::atomic` + 退出打一行，跑完 `git checkout --` 撤回）：

```
候选                       该点的次数（实测）      和 11,000 次 futex 对得上吗
TaskflowGcGate::collect()       0 次（gc_stats=1）   否——一次收集都没发生
runOnExecutor                   1 次（A1）           否
handoff / 解释器               关掉更费（+327k）    否
帧池共享列表                    按码算 ~10 次 refill  否（差 ~1,000 倍）
autoSpace 分配器 alloc()        40 次（临时计数）     否（差 ~275 倍）
libc malloc（tcache/arena 调）  9.3k–12.6k 不变      否（在噪声内）
```

⇒ **落点不明**。剩下的可能不再是"每次调用取一次锁"这类结构（候选池已空），更可能是：库内某个按轮/按线程的会合（`WAIT/WAKE ≈ 1.8` 的形状更像"群体等待被合并唤醒"），或某个我没有建模的路径。**这一条按判据③如实写，不指认。**
### B3 / B2 / B1：它随调用数涨、四线程均摊、单峰微秒级

**B3（判据最硬）**：同一程序只改调用深度（`kfold`，8 折 × `epochs`），`t=4` 钉 4 核，每档 3 次：

```
epochs=1    8 次嵌套调用    futex   184 / 1,165 / 188      （中位 188：固定项）
epochs=20   160 次          futex 5,811 / 8,600 / 10,348
epochs=200  1,600 次        futex 126,046 / 130,676 / 163,747
⇒ 扣掉固定项后约 **52–82 次 futex / 每次嵌套调用**；次数随调用数涨（不是随程序规模涨：`n` 不变）
⇒ "每次嵌套调用一次会合"成立。
```

**B2（按线程 pid 分组，`epochs=20`、`t=4`）**：

```
4 个 worker 各 6,303 / 6,586 / 6,654 / 7,787 次；主线程 20 次；其余线程各 1–2 次
⇒ 均摊在**所有** worker 上，不是 1–2 个线程在等 ⇒ 形状是**群体会合**（每个参与线程各出一份），
  与 `WAKE/WAIT ≈ 1.8` 一致，不是"一把锁排队"。
```

**B1（单次耗时分布，同一份 trace，`-T`）**：

```
<10us 503 | 10-100us 13,302 | 0.1-1ms 396 | 1-10ms 25 | 10-100ms 2 | >100ms 1     （n=14,229）
mean 63.7us，最长 0.352 s，合计 0.907 s
⇒ **单峰**在 10–100 µs（93.5%），带一条极薄长尾；不是"少数长等待"的双峰，
  也不是纯自旋（自旋不会 sleep 几十微秒）。
```

**收束：落点未定**。六个候选已排除（gate 0 次、executor 1 次、handoff 更费、帧池 ~10 次 refill、分配器 40 次、libc malloc 调参无效），而现在还知道：它**按嵌套调用计一次**、**四线程均摊**、**每次几十微秒的单峰等待**。`src/kernel/include/camel/execute` 与 `src/kernel/core/execute` 里**没有任何 `std::mutex`/`condition_variable`**，所以这个会合也不在 execute 层。再往深挖需要一个能给出符号的工具（未 strip 构建或 `perf`，两者今晚都不可用），不在本轮范围。
## A2 该不该批：先把上限算出来

A2 = 相邻轮/元素共用一条执行流。它**还没有被批准**，这一节只给"该不该批"的证据，不改代码。

### ① 现状代价（同一份二进制，`kfold` `n=440 epochs=100`，各 5 次，`wall_ms`）

```
nvm      1919 2031 2056 2336 2452     中位 2056
fvm      1346 1175 1299 1031 1464     中位 1299
prl t=1  1377 1377 1140 1303 1295     中位 1303
prl t=4  1558 1355 1407 1617 1482     中位 1482
prl t=16 1431 1497 1708 1810 1810     中位 1708
[load] 28.11 → 41.12（跑批期间）
```

**`[load]` 一直在 28–41 ⇒ 这些 wall 中位数只当趋势，不作结论。** 形状：`prl t=1 ≈ fvm`（1303 vs 1299），`prl t=4` 比它们慢 **179 ms（12.1%）**，`t=16` 更慢。**这个负载上并行没有收益**（`kfold` 只有 8 折，窄）。

### ② 代价在哪（只用既有探针，没加量具）

```
std::stats            GRAPH_STATS {"graphs":10,"nodes":190,"edges":223,"opers":77,
                                   "direct_calls":14,"indirect_calls":1,"loops":3,"branches":3,...}
std::prl diag=true    每个图都是 "1 scope(s), 0 run as task graphs (0 tasks)"；
                      main / train_fold "evaluated node by node: it has a loop"
std::prl segments=true x0_at / x1_at / noise_at / y_at：1 segment、5 operator、全部 inline
std::fvm counts=true  COUNTS execPlanOf=4624846 cacheHits=308052 ownerSwitches=4624845（100 epochs）
```

⇒ **这条负载上 prl 一个 Taskflow 任务都没建**（`0 tasks`），也没有任务图可切；每 epoch 约 4.6 万次 plan 层执行（`counts` 行，`test/plans/feat/para/plan_counts.plan.toml:19` 是同一行的既有判读口径）。`diag` 的打印点 `src/stdlib/std/prl/taskflow.cpp:3280`、`segments` 的打印点 `:773`、任务构建入口 `:2466`（本负载未进入）。

⇒ 那 179 ms **不是任务/分段的钱**，而是 A1–B3 测到的**每次调用一次的会合**（futex ∝ epoch 数、四线程均摊、单峰 10–100 µs）。A2 想动的是这个会合的次数。

### ③ A2 的上限（含前提）

- 可省上限 = `prl t=4 − prl t=1` = **179 ms = 12.1%**（`t=1` 已经不慢于 `fvm`，所以"并行侧"的钱全在这 179 ms 里）。
- A2 是**摊薄**不是**消除**：把 k 轮并进一次执行流，会合次数降到 1/k，能省的 ≤ **12.1% × (1 − 1/k)**；k=8 ⇒ ≈ **10.5%**，k→∞ ⇒ 12.1%。
- 前提（逐条可反驳）：**P1** 会合代价与调用数线性（B3 支持：epochs 1/20/200 ⇒ futex 188/8,600/130,676）；**P2** 合并后每一批仍要付一次同样的会合；**P3** 没有 task graph 可省（`diag` 已证 0 tasks）；**P4** 上面 wall 中位数因 `[load]` 28–41 只当趋势。

### 判词（可反驳）

**不值得按现在这样批。** 上限 12.1%（现实 ~10%），而这条负载上并行本身已经是负收益；为 ~1/8 的 `wall` 去改调度器的执行流，风险与收益不成比例。

**若下列任一成立，此结论反转**：① 某个有真实 task graph（`diag` 报 tasks > 0）的负载上 `prl t=N − fvm` 的差距远大于 12%；② 会合能被"不动调用语义"地去掉（例如每线程快路径），那时该修的是会合本身而不是把轮子并起来；③ P2 不成立（合并一批后每批的会合代价明显低于单次调用，例如按批唤醒一次）——那 A2 的上限会高于 12.1%，需要重新算。

## 新基复核（2026-11-29，基 `2d82c98bf0`）

上面 A2 那一组读数取自旧基。这一节把同一组命令在新基上重取一遍，**只放读数与协议：不作归因，不写"提速/退步"**。

### 命令与协议

```
宿主 88zjwei（与旧批同一台）；CASE = benchmarks/parallel/cases/kfold.cml
camel -t <1|4> --arg n=440 --arg epochs=100 $CASE std::<fvm|prl>
钉核 taskset -c 0-3；逐次串行；每格 3 次取中位；wall 由 /usr/bin/time -f "%e" 落盘
```

### 两列读数（wall，秒）与宿主 `[load]`

| 项 | 旧基（未钉核） | 新基未钉核 | 新基钉核 |
|---|---|---|---|
| `fvm t=1` | 1299 ms | 0.94 0.94 0.92 → 0.94 s | 0.93 0.94 0.93 → 0.93 s |
| `prl t=1` | 1303 ms | 1.03 1.01 1.03 → 1.03 s | 1.03 1.02 1.02 → 1.02 s |
| `prl t=4` | 1482 ms | 3.65 3.68 2.75 → 3.65 s | 1.27 1.27 1.29 → 1.27 s |

旧批 `[load]` 28–41；新批 `[load]` 11.35 / 10.91 / 11.56。

### 形状变化

- `prl t=1 ≈ fvm` 在新基钉核口径下**不再成立**：差 +90 ms（9.7%）。
- `prl t=4` 钉核后 1.27–1.29 s，离散 **1.02×**；旧批没有钉核读数，所以这一格只作**新基上的稳态读数**，不与旧批相减。
- **未钉核的 `prl t=4` 仍是双簇**：2.75 / 3.65 / 3.68。⇒ **"钉核塌两峰"不是一次性现象**——同一台机器、同一条命令、今天重取，形状照样复现。

### futex（口径不同，不可比）

```
strace -f -c -e trace=futex，钉核，prl t=4
epochs=100：186,541 / 203,731 / 177,712  → 中位 186,541
epochs=20 ： 54,123 /  39,050            → 中位 46,587
```

页上 B3 的 `epochs=20 → 8,600` 取自**未钉核**批，这里是**钉核**批 ⇒ 差 +5.4× **不能读作退步**，记作**"待用同一协议重测"**。

### 归因边界

**基换了 121 笔、协议改了钉核、宿主 `[load]` 从 28–41 降到 11–15，三样混在一起；换底后我枝上自有提交 0，不能归因于我的改动。**