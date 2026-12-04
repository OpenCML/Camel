# 图 7(c) 线程扫描：五个程序 × 1/2/4/8/16/20 线程，同窗 5 轮

**一句话**：`perf-cores` 那张表的读法——**五个程序（`C0`–`C4`）× 六个线程数**，`camel -t P <case> std::prl`，**加速比的分母是同窗另跑的 `camel -t 1 <case> std::fvm`**（不是 `prl -t1`）。本页四件：装/窗、主表、加速比、口径。

**装与窗**：尖 `17be39a16b`、工作站自建 **Release** `bin/camel.exe` sha256 前 16 **`ac68482a1209b105`**、`Camel v0.2.50 (Build a89d22c57ca8_promotion/130_1379_g17be39a16b)`、`dirty=false`；**多线程用现掩码（未改）**、未改优先级与电源；窗口 `load` **37.7 %（开测）→ 26.6 %（收尾）**；每点 **5 轮**，取中位与五轮极值。

**`C1` 本列是"修前"**：单链直通那条修法（`lane/cc-eval-readings-prl-idle-wake`）**尚未落尖**，本页 `C1` 的 `t=8` 那一格（2.09×）请按"修前"引；落地后本车道补读一次再换代。

## 主表（`std::prl`，中位 / 五轮极值，ms）

| 程序 | `fvm -t1`（分母） | `t1` | `t2` | `t4` | `t8` | `t16` | `t20` |
|---|---|---|---|---|---|---|---|
| **C0** `markov_chain states=64 steps=200` | 76.30（75.08–79.98） | 75.44 | 76.27 | 76.65 | 76.15 | 76.71 | 76.46 |
| **C1** `monte_carlo seeds=8 m=20000` | 15.17（14.65–15.74） | 14.72 | 10.59 | 8.41 | 7.27 | 8.24 | 8.36 |
| **C2** `mandelbrot_rows n=200` | 182.64（179.66–222.61） | 184.99 | 102.01 | 56.37 | 36.45 | 27.23 | 25.53 |
| **C3** `kfold n=2000 epochs=5` | 32.43（31.69–33.64） | 33.50 | 23.51 | 16.11 | 15.15 | 14.57 | 14.99 |
| **C4** `c4_pfib n=33 cutoff=25` | 408.90（406.04–446.41） | 413.07 | 431.99 | 439.84 | 426.41 | 422.60 | 432.63 |

**C4 原来跑错了程序（这一行已换）**：第一版 C4 跑的是 `benchmarks/parallel/cases/fib.cml`（**普通递归 `fib(30)`，没有 cutoff**）；表 2 的 C4 行是 **`benchmarks/rq1/matrix/c4_pfib.cml`，`n=33 cutoff=25`**（`cutoff` 以下串行、以上分叉）。这一行是**改用 `c4_pfib` 后重测的六档**，第一版 `fib.cml` 的数**整行作废**（旧的 97.50 那一行不再引用）。
**装不同一句**：`C0`–`C3` 那四行是装 `ac68482a1209b105`（尖 `17be39a16b`）上量的；`C4` 这一行是装 **`348c7360777baed7`**（尖 `a9ec5affab`）上量的——两个尖之间**只差本车道的报告文件**，源码树相同，所以这一行与上面四行可比；两个装 sha 都写在这里，不混。

## 加速比（`fvm -t1` 中位 ÷ 该点中位）

| 程序 | `t1` | `t2` | `t4` | `t8` | `t16` | `t20` |
|---|---|---|---|---|---|---|
| C0 | 1.01 | 1.00 | 1.00 | 1.00 | 0.99 | 1.00 |
| C1 | 1.03 | **1.43** | 1.80 | **2.09** | 1.84 | 1.81 |
| C2 | 0.99 | 1.79 | 3.24 | 5.01 | 6.71 | **7.15** |
| C3 | 0.97 | 1.38 | 2.01 | 2.14 | **2.23** | 2.16 |
| C4 | 0.99 | 0.95 | 0.93 | 0.96 | 0.97 | 0.95 |

**图 7(c) 用的规模**：`C0`–`C3` 用 `benchmarks/parallel/cases` 里的规模（`C0` `steps=200`、`C1` `m=20000`、`C2` `n=200`、`C3` `n=2000 epochs=5`），`C4` 用 `benchmarks/rq1/matrix/c4_pfib.cml` 的 `n=33 cutoff=25`；**表 2 的 `programs.tsv` 是另一套规模**（`C0` `steps=50`、`C2` `size=340`、`C1` `m=4000` 等）——**图 7(c) 这张表就是本页这套规模，两套不并排**。

**文件名一句**：`monte_carlo` / `mandelbrot_rows` 在仓里的文件名是 `benchmarks/parallel/cases/monte_carlo.cml` 与 `mandelbrot_rows.cml`（**没有** `c1_` / `c2_` 前缀）；第一遍按带前缀的名字跑，`C1`/`C2` 两列全 `EXIT≠0`，改回真名后重跑，本页只收重跑后的数。

## 判读（口径）

- **只有"按样本切开"的程序才涨**：`C2` 7.15×（`t20`）、`C3` 2.23×（`t16`）、`C1` 2.09×（`t8`，修前）；`C0`（步间依赖）**在 1.00× 附近不动**；`C4`（`c4_pfib`，`cutoff=25` 以上的递归**是分叉的**）**0.93–0.99×，没有一档超过 1.00×**——原因见 §3：**分叉交出去了，但活没摊开**，所以**不能写成"递归本身串行"**。
- **`t16` 起曲线抬头/回落**：`C1` 从 2.09×（`t8`）回落到 1.84×（`t16`）、1.81×（`t20`）；`C3` 到 2.23× 后持平。**16/20 线程混了 E 核**（现掩码未改），这一段**不解释成并行回归**，只记读数。
- **`C4` 的 `t4` 最低（0.93×）但只能读"平"**：`439.84` ms 对分母 `408.90` ms，五轮极值 `409.28–473.10` 与分母极值 `406.04–446.41` 重叠 ⇒ **本窗读不出"越多个线程越慢"**，只读得出"没有收益"。
- 每点 5 轮极值都在 `fig7c-threads.csv`；`C2`/`C0` 的 `fvm` 分母极值区间较宽（222.61 / 79.98）是窗口内头几轮偏吵，中位不受影响。

## 3. `C4` 为什么平：`t8` 上的计数原文（改跑 `c4_pfib` 之后）

**这节的开关**：那几行只在**真 profile 装**（`npm run profile`，RelWithDebInfo，`CAMEL_PROFILE_BUILD=1`）里打印，且要传 **`std::prl stats=true`**（`[prl] offered/taken`）与 **`gc_stats=1`**（`[taskflow] …` 那几行）。**上一版页写"这枚装不打"是我没传参数，那句作废**；下面这三次就是传了参数之后的原文。profile 装 `bin/camel.exe` sha256 前 16 **`7619e8e3ab4c05cd`**（尖 `a9ec5affab`、`dirty=false`）、窗口 `load` **10.7–11.4 %**、`-t 8`、现掩码。

```
--- run 1
[prl] offered=29 taken=29 inlined=0
[taskflow] bytecode: graphs=3 bytecodes=56 calls=30 interpreters=4
[taskflow] fork: calls=29 unbounded=29 idle=29 taken=29 busy=0 workers=8
[taskflow] run: task_graphs=0 workers=8
[taskflow] run: fork_ceiling=4 task_graph_budget_left=48
[taskflow] threads: count=4 wall_ms=429.5 busy_ms=[428.9,39.5,63.4,15.3] idle_ms=[0.6,390.0,366.1,414.2]
[prl-join] join_wait_ns=118203500 workers=8 wall_ns=429516600
--- run 2
[prl] offered=29 taken=29 inlined=0
[taskflow] fork: calls=29 unbounded=29 idle=29 taken=29 busy=0 workers=8
[taskflow] run: task_graphs=0 workers=8
[taskflow] run: fork_ceiling=4 task_graph_budget_left=48
[taskflow] threads: count=4 wall_ms=433.7 busy_ms=[433.4,101.0,37.4,22.8] idle_ms=[0.2,332.7,396.3,410.9]
[prl-join] join_wait_ns=161162700 workers=8 wall_ns=433696700
--- run 3
[prl] offered=27 taken=27 inlined=0
[taskflow] fork: calls=27 unbounded=27 idle=27 taken=27 busy=0 workers=8
[taskflow] run: task_graphs=0 workers=8
[taskflow] run: fork_ceiling=4 task_graph_budget_left=48
[taskflow] threads: count=5 wall_ms=432.8 busy_ms=[432.5,99.4,40.3,62.6,25.0] idle_ms=[0.2,333.4,392.4,370.1,407.7]
[prl-join] join_wait_ns=227338700 workers=8 wall_ns=432759600
```

- **分叉确实交出去了**：三次都是 **`taken = calls = offered`（27–29 个）、`inlined=0`**——**不是"分叉没交出去"**，所以平线**不是** `C1` 那种"没交出去"的机制。
- **但活没摊开**：`task_graphs=0`；`fork_ceiling=4`（`task_graph_budget_left=48`）把这场递归的并行宽度钉住；**发起线程 `busy_ms` 几乎等于 `wall_ms`**（`428.9/429.5`、`433.4/433.7`、`432.5/432.8`），被叫起来的线只干 **15.3–101.0 ms**、`idle_ms` 大多在 **330–414 ms**。`join_wait_ns` 占 `wall` 的 **27 %–52 %**。
- **为什么平**：并行下总忙时约 **547 / 594 / 660 ms**（三行 `busy_ms` 求和），**比单线程 `fvm -t1` 的 408.9 ms 还多**——分叉与调度带来的额外工作把理论上的并行收益吃掉了，`wall` 停在 426–440 ms（0.93–0.99×）。
- **判词**：**交是交了，但没换成时间**；`fork_ceiling=4` 是这台机器的形状给出的上限（源码注释就是这么写的），**改它要动调度语义，本车道不擅自改**——页里只记这条读数与这句判断，不留空白。
- **C4 的数是 `c4_pfib` 重测的那六档**（见主表）；`t8` 是多线程，**用现掩码（未改）**，**16/20 线程混 E 核**照旧。

## 复跑

```
camel -t P benchmarks/parallel/cases/markov_chain.cml --arg states=64 --arg steps=200 std::prl

camel -t P benchmarks/rq1/matrix/c4_pfib.cml --arg n=33 --arg cutoff=25 std::prl   # C4

camel -t P benchmarks/rq1/matrix/c4_pfib.cml --arg n=33 --arg cutoff=25 std::prl stats=true gc_stats=1   # 计数（profile 装）
camel -t 1 benchmarks/parallel/cases/markov_chain.cml --arg states=64 --arg steps=200 std::fvm   # 分母
```

- `P = 1,2,4,8,16,20`；取 `--timeit 'std::prl/1'` 的 `elapsed=`，分母取 `--timeit 'std::fvm/1'`。
- 数据：`fig7c-threads.csv`（`case,threads,pass,median_ms,lo,hi,speedup`，35 行，`C4` 那 7 行是 **`fib.cml` 旧程序、已作废**）、`fig7c-threads-runs.csv`（175 次原值）、**`fig7c-c4-pfib.csv`（`c4_pfib` 重测的 7 行，替代旧 C4）**、`fig7c-c4-t8-counters.txt`（`t8` 三次计数原文）。

