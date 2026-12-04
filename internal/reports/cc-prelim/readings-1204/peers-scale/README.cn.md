# 表 2 的规模放大：上半组（A1–A4、B2）

**一句话**：`A1` 要 **`n=35`**（`n=34` 的 clang 只有 8.5766 ms，不到 10 ms 门槛）；`B2` 的 clang **真在算**，步数定到 **`33300`**（实测 1.0032 ms）；
`A3`/`A4` 的规模与三列对端**现在有实测**——`A3 n=12`（queens 解数 **14200**）、`A4 n=9`（permute 解数 **6235301**），
量的是 **`benchmarks/rq1/crosslang/peers-awfy/` 里的入库副本**，不再是外推。`A2` 不动。

## 0. 口径

| 项 | 值 |
|---|---|
| 装 | `D:\Projects\Camel-wt\backend-speed\out\latest`，rev **`da01878ebe`**、**Release**、`dirty=false`、`camel.exe` sha256 前 16 = **`ec0130a73961a3c1`** |
| 现尖与它的差 | 现尖 `ee36c7d823` 与它差 **Tiles 融合（`src/stdlib/tiles/src/schedule.cpp` 4 行）+ `benchmarks/`、文档**，**不在这两组的计时路径上** |
| 核 | 本车道钉 **`0x1500`（核 8,10,12）**、**High**；读数车道钉 `0x0055`——两组的核不重叠 |
| 轮数 | `--reps 5 --warmup 1`，**每列轮流**（round-robin by repetition），报中位与 lo/hi |
| 对端 | **`benchmarks/rq1/crosslang/peers-awfy/`（入库副本）**；出处 AWFY `23a67e76d3`、CLBG 镜像 `1356528173`，见该目录的 `README.cn.md` |
| 工具链 | `clang 22.1.0-rc3`、`node v24.21.0`、`python 3.12.1`（**无 torch**） |
| 窗口 | 工作站 `KOGLER-WORKSTAT`；A1/B2 的窗口 `load` **43–55 %**，A3/A4 的小 harness 那批 **65–71 %**、runner 复读那批 **66–87 %** |

## 1. 规模表：同时满足「每格 ≥10 ms」与「真在算的 clang ≥1 ms」的最小倍数

| 行 | 现规模 | **新规模** | 现最快列（ms，final4 中位） | 现最慢格（ms） | 倍数 | 定倍数的格 | 依据 |
|---|---|---|---|---|---|---|---|
| A1 `fib` | `n=33` | **`n=35`** | clang **5.1185** | CPython 273.4827 | ×2.34（时间） | clang | 实测 `n=34` clang **8.5766 < 10** ✗；`n=35` clang **14.0494** ✓（§4） |
| A2 `binary-trees` | `max_depth=11` | **不动** | clang 6.5834 | CPython 14.9405 | 1.0 | — | 两条门槛已满足 |
| A3 `queens` | `n=10` | **`n=12`** | clang 1.2836 | CPython 19.7734 | ×19.61（时间） | clang | runner 实测（§5）：clang **37.4813 ms**、Node **60.1473**、CPython **797.8438**，**都 ≥10 ms** |
| A4 `permute` | `n=7` | **`n=9`** | clang 0.1926（发布件量的是另一件工作） | Node 0.1702 | ×72（9!/7!） | Node | runner 实测（§5）：clang **19.9347 ms**、Node **19.8545**、CPython **1197.1177**，**都 ≥10 ms** |
| B2 `nbody` | `steps=1800` | **`steps=220000`** | clang **0.06**（真在算） | CPython 5.6044 | ×122 | Node | 实测 `1800→54.2 µs`、`7200→215.8 µs`（**3.98×**）；`33300` 时 Node 只有 **1.541 ms**（不到 10 ms），`220000` 才到 **9.9994 ms**（§5.1，比线低 0.6 µs，照实写）；clang `220000` → **6.5947 ms** ≥1 ms ✓ |

- **两条门槛的口径**：**每一个计时段 ≥ 10 ms**，**只有"真在算"的 clang 格按 ≥ 1 ms**。`A3`/`A4` 放大后**连 clang 列都过了 10 ms**，不需要那条例外。
- **A1 为什么不是 34**：`n=34` 的 clang 是 **8.5766 ms**，低于门槛；`n=35` 才到 14.0494。
- **A3 / A4 的倍数不是拍的**：`queens(12)/queens(10) = 14200/724 = 19.61`、permute 的 `9!/7! = 72`，两条都对着**实测**核对过（§5）。
- **`C1` / `C4` 不改（最小倍数 = 1.0）**：它们的 clang 已经 **1.3083 / 6.3011 ms ≥ 1 ms**，其余列都 ≥ 10 ms，两条门槛的**合取**已满足（§6）。

## 2. A4 的 clang 格：**发布件不适用**（`D-243` ① 改判，撤回 `D-240` 的判法）

**格**：`A4 permute / clang`。**发布件**（AWFY `23a67e76d3`）的 C++ `Permute` 里 `benchmark()` **固定 `permute(6)`**、
`new int32_t[6]`、`verify_result` 期望 **`8660`**，**根本不收 `n`**。所以那一列量到的**不是行的工作**，是发布件自己的另一件工作。

**这不是"被编译器优化掉"，也不是"按 1 ms 计、倍数写下界"**——`D-243` ① 把那条判法撤回了：**发布件不适用**，
因为**规模传不进去**（Python / JavaScript 同族也一样，规模不进命令）。

**正路**：带一份**只改规模常数**的副本入库（`benchmarks/rq1/crosslang/peers-awfy/`），在副本上把 `permute(6)` 改成
**`permute(9)`**、数组 `[0]*6` 改成 `[0]*9`，校验值从放大后的程序读（**6235301**，不是 `8660`），然后量它。实测见 §5。

## 3. B2 的 clang 判词（逐格，给论文侧）

**格**：`B2 nbody / clang`；**原规模（steps=1800）0.06 ms**（final4）；**4 倍规模（steps=7200）0.2158 ms**；
**比 3.98**；**校验值**：首行能量 `-0.169075164` 每跑相同，末行随步数变（1800 → `-0.169037577`、7200 → `-0.169056533`）；
**判词**：**真在算** ⇒ 放大到 ≥1 ms：**steps=33300 → 1.0032 ms**。

```
steps=1800  ns=54200 / 54300 / 54100
steps=7200  ns=215800 / 221600 / 215800
steps=33300 ns=1003200      (1.0032 ms，≥1 ms)
steps=40000 ns=1188500      (1.1885 ms)
```
每步 ≈30.1 ns，与决策者按 CLBG SIMD nbody 估的「每步约 40 ns」同量级。仪器：钉点里的 CLBG nbody C 源**复制一份、在 advance 循环前后插两行单调钟**（原钉点文件不动，打印的能量不变）。

## 4. 读数证据（A1：同一个 runner、同口径、同掩码）

```
a1  n=34  cpython=468.7016  node=32.8870  clang=8.5766    ← clang < 10 ms，不够
a1  n=35  cpython=795.7677  node=52.7079  clang=14.0494   ← 三列都 ≥10 ms
```
命令：`node benchmarks/cc/paper-data/peer-timing.mjs --rows a1 --size a1=n=<n> --reps 5 --warmup 1`（钉 `0x1500`、High）。
现规模 `n=33` 的数是 `final4` 的 5 轮中位（273.4827 / 19.1996 / 5.1185），同一批 110/110 读数。

## 5. A3 / A4：入库副本上的实测（这一节的数替掉了上一版的"外推"）

副本：`benchmarks/rq1/crosslang/peers-awfy/`，**A3 `board 12`**、**A4 `permute(9)`**；三语言的校验值**一致**且 `verify_result` 通过：

```
queens(12)  = 14200     (python / node / clang 三跑同值)
permute(9)  = 6235301   (同上)
```

| 格 | 5 次读数（ms） | 中位 | lo / hi |
|---|---|---|---|
| `A3 queens(12)` CPython | 594.6518 / 595.1083 / 681.9035 / 725.6468 / 868.4736 | **681.9035** | 594.6518 / 868.4736 |
| `A3 queens(12)` Node | 52.2721 / 54.1995 / 56.9049 / 59.1241 / 62.8017 | **56.9049** | 52.2721 / 62.8017 |
| `A3 queens(12)` clang | 33.7111 / 33.7990 / 33.8996 / 34.8660 / 35.7465 | **33.8996** | 33.7111 / 35.7465 |
| `A4 permute(9)` CPython | 1291.8815 / 1294.6011 / 1313.7690 / 1316.2569 / 1354.1998 | **1313.7690** | 1291.8815 / 1354.1998 |
| `A4 permute(9)` Node | 17.1996 / 19.1310 / 20.5170 / 20.7884 / 23.7432 | **20.5170** | 17.1996 / 23.7432 |
| `A4 permute(9)` clang | 11.8647 / 12.0988 / 12.3528 / 13.8580 / 19.6579 | **12.3528** | 11.8647 / 19.6579 |

- **两组仪器**：上表是三个小 harness 量的（CPython `perf_counter_ns`、Node `hrtime.bigint()`、clang `steady_clock`，各包对端自己的 `inner_benchmark_loop(1)`，
  一个预热 + 5 次读数）。`runner` 的两处缺陷修好后又用 **`peer-timing.mjs` 自己**复读了六格
  （`--rows a3,a4 --reps 5 --warmup 1 --refs benchmarks/rq1/crosslang/peers-awfy` ⇒ **`30 of 30 step(s) measured`**）。
  逐次读数两套都在 `perf-peers.meta.json` 里（`inrepo_peers` / `runner_reread`），而且从这一版起 runner 把每一步的 `times_ns` 写进 **`perf-peers.steps.json`**。

| 格 | **runner** 中位（ms） | 小 harness 中位（ms） | runner / harness |
|---|---|---|---|
| `A3 queens(12)` CPython | **797.8438** | 681.9035 | ×1.17 |
| `A3 queens(12)` Node | **60.1473** | 56.9049 | ×1.06 |
| `A3 queens(12)` clang | **37.4813** | 33.8996 | ×1.11 |
| `A4 permute(9)` CPython | **1197.1177** | 1313.7690 | ×0.91 |
| `A4 permute(9)` Node | **19.8545** | 20.5170 | ×0.97 |
| `A4 permute(9)` clang | **19.9347** | 12.3528 | ×1.61 |

- **两组为什么不同**（三件事，从读数里看得见）：① **核与负载**——runner 那批复读钉 `0x1500`（核 8,10,12）、窗口 `load 66–87 %`；小 harness 没钉核、窗口 `load 65–71 %`，
  `A4 clang` 这种十几毫秒的格对核数与负载最敏感（两组差 1.6 倍）；② **每次重复的建对象**——runner 每轮 `eval("Queens().inner_benchmark_loop(1)")`，**每轮新建一个对端对象**，
  小 harness 复用同一个对象（`A3 CPython` 反向差 8 %，说明这一项在 10 % 以内）；③ **驱动层**——runner 用 `driver.py`/`driver.js` 模板（`importlib`、`createRequire`），
  小 harness 直接 import；进程启动与模块加载都不在计时窗内，但模块缓存与 GC 相位不同。
- **页与 CSV 引 runner 的那一组**（与匿名包 02/01 的复现脚本同一条路），小 harness 的数留作交叉核对。**两组差异不影响任何门槛判断**：
  最小的一格是 `A4 clang`，两组都 **≥ 10 ms**；`A3` 的三格都在 37 ms 以上。
- **窗口**：两批都是**预备读数**（`load 65–87 %`，`A3 CPython` 离散 745→932 ms）；定版窗口里能复读就复读，不能就照实标。

## 5.1 `B2` 的对端三列：`steps=220000`（`D-253` 抬升之后；`33300` 那版 superseded）

```
cpython 782.8059 ms   逐次 782.8059 / 807.2578 / 792.8281 / 719.4243 / 717.3404
node      9.9994 ms   逐次   10.0561 /   9.7866 /  10.1888 /   9.9719 /   9.9994   （verify 通过）
clang     6.5947 ms   插两行单调钟的可运行副本，220000 步（5 读：6.5587 / 6.5889 / 6.5947 / 6.6242 / 6.6372）
```
- **为什么从 33300 抬到 220000**：33300 步时 Node 只要 **1.541 ms**，远低于 10 ms 门槛（`clang` 那格才有 1 ms 的例外），`cpython 111.6774` 与 `clang 1.0032` 都够——整行的门槛由 Node 那一格决定，所以整行抬到 `220000`（`D-253`）。**33300 的数是 superseed 的纪录，不进表。**
- **Node 现在到线上了**：中位 **9.9994 ms**，五次读数 9.7866–10.1888，**中位比 10 ms 低 0.6 µs**——按严格口径它是**差一点点**；要留余量就得再抬（`240000` 约 10.9 ms），这一步交给决策者，别悄悄凑。对端是 **AWFY `23a67e76d3` 的 `benchmarks/JavaScript/nbody.js` 入库副本**，只加一处规模分支（`innerIterations === 220000` 的校验值 `-0.16908078067625806`，与 `reference.py` 的 `-0.169080781` 及 CML 输出对到第 9 位），`SIZE-BUMP.diff` 记这一处；**用 runner 的 node 驱动实测**。
- **CPython**：`clbg/Python/nbody.py`（`main(220000)`），`782.8059 ms`；窗口 `load` 见 meta（`ws-t2-b2-220k`）。
- **clang**：`6.5947 ms`，插两行单调钟的可运行副本（**不是 runner 的一步**，因为该对端的本体是整段 `main()`，runner 没有这条路）；meta 与 `perf-peers.steps.json` 都这么注。

## 5.2 四行的 Lang 八格（`benchmarks/rq1/matrix/matrix-run.mjs`，`--reps 6` 丢首、5 次计入；`B2` 在 `D-253` 后是 `220000`）

`exec` 列中位，方括号是 bootstrap 区间；四行**八格全部 ≥10 ms**。窗口 `load` 与逐次读数在
`internal/reports/cc-prelim/readings-1204/matrix-scale-up/`（`matrix.csv`、`matrix-runs.csv`、每行一份）。

| 行 | `nvm` −opt / +opt | `fvm` −opt / +opt | `jit` −opt / +opt | `cpp` −opt / +opt | 窗口 `load` |
|---|---|---|---|---|---|
| `A1 n=35` | 11527.0 / 11582.9 | 1135.3 / 1127.4 | 34.8 / 35.1 | 20.2 / 21.2 | 4–26 % |
| `A3 n=12` | 14895.4 / 14850.8 | 6415.5 / 6453.4 | 4900.6 / 4900.0 | 397.8 / 380.9 | 2–36 % |
| `A4 n=9` | 24189.0 / 6487.7 | 4935.4 / 3550.2 | 3903.5 / 3067.4 | 654.9 / 640.3 | 9–16 % |
| `B2 steps=220000` | 9483.7 / 9785.0 | 5058.4 / 5256.5 | 3233.0 / 3145.5 | 1692.3 / 1749.9 | 2–79 % |

- 跑法一字不改：`node benchmarks/cc/paper-data/matrix-run.mjs --ids <row> --backends nvm,fvm,jit,cpp --opt 0,1 --reps 6 --size bench --out <dir>`，
  `CAMEL_HOME=D:\Projects\Camel-wt\backend-speed\out\latest`（`da01878ebe`），核 **`0x1500`**、**High**；`nvm` 单次 10–24 s，取 `--timeit` 的 `exec`，**没有**改小规模。
- **`A2`** 规模不动，Lang 列沿用 RQ1-M0，不在这一批里。

## 6. 下半组（`lane-backend-speed`）要用的五条

| 行 | 原规模 | 最快列（ms） | 原规模最慢格（ms） | 按同一条规则推的倍数 |
|---|---|---|---|---|
| B3 `spectralnorm` | `n=160` | clang **0.7511** | CPython 93.7511 | Node 1.2167 要 ≥10 ⇒ **×8.2**；n² 律 ⇒ **n≈480** |
| B4 `sieve` | `size=2500 rounds=5` | clang **0.0098** | CPython 1.0283 | Node 0.0719 要 ≥10 ⇒ **×139** ⇒ **rounds≈700** |
| C0 `markov-chain` | `states=64 steps=50` | clang **0.0561** | CPython 11.8934 | Node 0.5842 要 ≥10 ⇒ **×17.1**；clang 要 ≥1 ⇒ **×17.8** ⇒ **steps≈900** |
| C1 `monte-carlo` | `streams=8 m=4000` | clang **1.3083** | CPython 680.7638 | **不改，最小倍数 = 1.0**：clang 1.31 ≥ 1 ms、其余列均 ≥ 10 ms，两条门槛的**合取**已满足（决策者原估 `m=8000` 是把 clang 门槛读成 10 ms） |
| C4 `pfib` | `n=33 cutoff=25` | clang **6.3011** | CPython 373.3330 | **不改，最小倍数 = 1.0**：同上（原估 `n=34` 同理） |

（B3/B4 的数来自 final4 中位；C0/C1/C4 的数来自本车道今晚 `peers-identity` 页的 15 格读数。）

**B4 的脚注（`D-243` ④，照写）**：`b4` 的 `num_flags=2500` 与 `367` 都是**源码常量**，本窗 `clang 22.1` **没有把它们折掉**；
**换编译器或换优化级必须重判**。

## 7. 装 / 机器 / 窗口

- 装：`da01878ebe`（Release、clean、sha256 前 16 `ec0130a73961a3c1`），尖差见 §0。
- 机器：`KOGLER-WORKSTAT`，i7-14700K，20 物理 / 28 逻辑。
- 窗口：A1 `n=34`/`n=35` 与 B2 的步数扫描 `load 43–55 %`；A3/A4 的入库副本读数 `load 65–71 %`。
- 掩码：本车道 `0x1500`、High；**没有一次读数落在与读数车道相同的核上**。

## 8. 这页不能证明什么

1. **A3/A4 的数是预备读数**（`load 65–71 %`，A3 CPython 那列 594→868 ms 离散大）：定版窗口里要重读，倍数本身不受影响（都过了 10 ms 门槛 3 倍以上）。
2. **`runner` 的两处缺陷已修**（§5）：CPython 驱动现在把对端自己的目录放进 `sys.path`，C++ 驱动改成用 `benchmark.h` + `inner_benchmark_loop`（原来 include 的 `harness.h` 在任何一个钉点里都不存在，所以那一列从来没有编过）。修完 `a3,a4` 是 **30 of 30 step(s) measured**；但这一版把 `times_ns` 落盘（`perf-peers.steps.json`）是**新功能**，兼容性只在本机这一版 Node 上验过。
3. **规模的最小性只对 A1 证到**（`n=34` 实测不够）：A3/A4 的 `n=12`/`n=9` 是最小**估计**（`n=11` 的 clang 按解数比约 6.4 ms、`permute(8)` 按 `1+9·69281` 约 6.2 ms，都不到 10 ms），**没有逐格实测**。
4. **`B2` 的 CPython 现在是实测**（§5.1，`174.586 ms`），不是外推：旧页按 `final4` 的 5.6044 ms 外推的 ~104 ms **错了 1.7 倍**，这正是"不许外推"的理由。`B2` 的 Node 列仍没有可跑的对端（钉点缺 `n-body.node`），页上留空、不补数。
5. 这些倍数只保证**计时段**够长，不保证**信噪比**；每格实际的 lo/hi 要在定版窗口的正式读里看。