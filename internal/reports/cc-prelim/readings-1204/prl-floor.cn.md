# `prl` 的单线程地板：现行尖上已消失，收掉它的是 `1d4dfcd7c7`

**一句话结论。** `-t 1` 下 `prl` 对 `fvm` 的每轮固定成本，在现行尖 `e71c4905f4` 上是
**`fib(30)` 1.002×、`binary_trees` 0.984×**（进程内执行段 1.007× / 1.015×，每调用差 **0.26 ns**）；
收掉它的是**已在尖上的** `1d4dfcd7c7`（"exec: bind a direct invoke once per call node, not once per call"，
`src/stdlib/std/exec/graph_runtime_support.cpp` +77 行），同一协议下它在父提交 `0c881ecfad` 上测得
**1.854× / 1.314×**（进程内 2.115× / 1.247×）。`make` 层现在**建图 0 次**。

**prelim —— 只报读数与归因，不改任何断言、不改调度判据。** 两个树是在两个不同的窗口里测的（见 §4），
比值各自在窗口内成立；绝对毫秒不与 2026-12-01 那次读数逐格比。

## 1. 尖上的三后端（`-t 1`，掩码 `0x0FFF5555`，`High`，5 跑中位）

| 程序 | `std::nvm` | `std::fvm` | `std::prl` | `prl/fvm` |
|---|---|---|---|---|
| `fib(30)` 整进程墙钟 | 974.7 ms | 113.4 ms | 113.6 ms | **1.002×** |
| `fib(30)` 进程内执行段 | 942.7 ms | 93.6 ms | 94.3 ms | **1.007×** |
| `binary_trees` 整进程墙钟 | 1045.7 ms | 291.0 ms | 286.3 ms | **0.984×** |
| `binary_trees` 进程内执行段 | 1043.5 ms | 260.4 ms | 264.2 ms | **1.015×** |

`fib(30)` 共 2 692 537 次调用 ⇒ **`prl` 35.02 ns/调用 对 `fvm` 34.76 ns/调用，差 0.26 ns**。
`nvm` 那一列是解释器自己的调用开销，列在这里只作同一个表的上界，不参与地板判据。

## 2. 修前对修后（同一协议，各自的窗口）

| 程序 | 修前 `0c881ecfad`（= `1d4dfcd7c7^`） | 尖 `e71c4905f4` |
|---|---|---|
| `fib(30)` 墙钟 | 228.0 / 123.0 = **1.854×** | 113.6 / 113.4 = **1.002×** |
| `fib(30)` 执行段 | 208.5 / 98.6 = **2.115×** | 94.3 / 93.6 = **1.007×** |
| `binary_trees` 墙钟 | 580.7 / 441.9 = **1.314×** | 286.3 / 291.0 = **0.984×** |
| `binary_trees` 执行段 | 538.8 / 432.0 = **1.247×** | 264.2 / 260.4 = **1.015×** |

`fib(30)` 每调用：修前 `prl` 77.44 ns 对 `fvm` 36.62 ns（差 40.8 ns）；修后 35.02 对 34.76（差 0.26 ns）。
同一会话稍早的另一批（`% Processor Time` 37%）在尖上读得 `fib` 1.029×、`bt` 1.009×（执行段 1.011× / 1.010×），
与上表同向 ⇒ 剩下的 ~1% 不是单批抖动。

## 3. 归因与"建图 0 次"

```
1d4dfcd7c7  exec: bind a direct invoke once per call node, not once per call
  src/stdlib/std/exec/graph_runtime_support.cpp | 77 ++++++++++++++++++++
```

一次直接调用要绑什么——caller 帧的哪个槽进 callee 的哪个槽——由 caller 图的实参记录、callee 图的端口记录与
调用节点决定，**没有值参与**。一个"会再跑一次"的调用节点（重复体的每一轮就是）以前把两张图的记录**每轮重读一遍**；
现在第一次算出来、之后照抄，仍保证实参全部先读后写（自尾调用复用自己的帧，与形参同名的实参必须看到旧值）。
每条记录记住它是在哪个 run 里算出来的（`RunPrograms::begin` 推进 epoch），因为一个 run 的图结束后会还回去。

尖上 `std::prl diag=true stats=true -t 1` 跑 `fib` 的原文：

```
[taskflow] graph '__root__': 1 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph 'main': 1 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph 'fib': 2 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph 'main' is serial: runs as bytecode
[taskflow] graph 'fib' is serial: runs as bytecode
```

⇒ **建图 0 次、任务 0 个**，没有"把建图时间从每轮剥出来"这件事可做：每轮耗时就是每调用 35.02 ns。

## 4. 旧读数的出处（不再适用于尖）

`internal/reports/2026-12-01-w4-prl-window-readings.cn.md`（树 `a160d8b60e`）在**同一协议**下读到
`fib` 1.829×（0.2303 / 0.1259）、`binary_trees` 1.444×（0.7247 / 0.5020），以及该树上
"`make` 每次调用重组一张 3 任务的图，共 3 145 695 次"。那些是**旧树**的读数：那棵树既没有 `1d4dfcd7c7`，
`diag` 也还没说 `is serial: runs as bytecode`。本页的 1.854× / 1.314× 是本机在 `1d4dfcd7c7^` 上重建复现的，
说明地板不是"12-01 之后才出现"、而是"12-02 之后被收掉"。

## 5. 协议与文件

- 树：尖 `e71c4905f4`（`Camel v0.2.50 (Build 060b20f37a2b_promotion/130_604_ge71c4905f4)`，Release，`dirty false`）；
  对照 `0c881ecfad`（`Camel v0.2.50 (Build 0117db45c2ec_archive/tools_read_record_a28bea49e358_9_g0c881ecfad)`，Release）。
- 程序：`benchmarks/parallel/cases/fib.cml`（`fib(30)`，无参）、`benchmarks/classic/binary_trees/main.cml`（无参）。
- 跑法：`camel <case> std::<be> -t 1`；每跑绑核 `0x0FFF5555` + `High`（本批 10 格全部 `bound=true`），
  整进程墙钟 5 跑取中位；进程内执行段取 `--time-phases` 时间线里调度级那一行，3 跑取中位。
- 窗口：尖 `2026-12-04 05:57:09 .. 05:57:32`（`% Processor Time` 6%）；对照 `06:01:01 .. 06:01:10`（34%）。
- 机器：KOGLER-WORKSTATION（`KOGLER-WORKSTAT`），28 逻辑核 / 63.7 GB。
- 数据：本目录 `prl-floor-tip.csv`（10 行 = 6 行尖 + 4 行修前）与 `prl-floor-tip.meta.json`。

## 6. 不是这一层的部分

`-t 4` 的 `fib` 在尖上读 232.1 ms（`-t 1` 的 1.80×）、`binary_trees` 322.1 ms：`fib` 没有可并行的工作，
多线程只付开销——这是既有现象、与本页的地板无关，单独记一条。剩下的 ~1% 也不在"调用与任务图"这一层
（profile 构建下 `opstats=true` 的 `fib(20)` 两种后端都只有 1 次算子调用、都走字节码），要再压得换一层、
换一张卡，收益上限约 1%。

## 引用须知（口径）

这一节的句子照抄自定版页收窄前的那一版：定版记录页现在只记定版本身，这些口径说明挪到读数自己的页与 meta 里，定版页不再转抄。引本页的数之前先读这几条。

- 「两个树分属两个窗口（尖 6%、对照 34% `% Processor Time`），**比值在各自窗口内成立、绝对毫秒不逐格比**；不与 12-01 页逐格比」（来自定版页收窄前 §2.11）

（以上各条都是定版页收窄前的原文片段，照搬未改写；不改写、不新增判断。）
