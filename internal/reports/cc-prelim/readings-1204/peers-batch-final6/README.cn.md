# 矩阵行的 CPython / Node / clang 对端：能测的七格、测不了的十三格（各带原因）

> **本次取数根指在 AWFY 发布件与 CLBG 网页上。⚠ 四格与"测不到的十三格"是本次装置问题，不覆盖 `peers-batch-final4`**（钉版可运行副本、校验常数两边相同、**110/110**）。**表 2 的对端格以 `final4` 为准**；**撤 A4 的 Node 格**（V8 升级落在窗内）与 **B2 的 clang 格**（0.06 ms，非整循环）；**倍数按表 2 矩阵 `RQ1-M0` 的 Lang 格除 `final4` 对端格现算**，不引 final6 的比值。
>
> 三条跟着这条走：**①** 本页**保留**——它记的是**装置问题**，不是读数；它的四格与十三格**不进入表 2**。**②** 页里凡有"与 final4 相比"的读法，一律改成"**final4 为准、final6 只记装置**"。**③** **B2 的 CPython / Node / clang 三列将由仓内移植补测**（读数车道队列第 3 项），本页不补、也不引用这三格的任何数。

**一句话**：`benchmarks/cc/paper-data/peer-timing.mjs` 在 pin 的 awfy 取数根（`D:\Temp\crosslang-refs\awfy`）上跑 **a1–b4 八行 × 三种语言 × 5 次**，**35/120 步测到**；**只有 a1 一行三格是可信的数**，其余测到的四格（a3/a4/b1/b4 的 Node）都落在 **2–45 µs**——**那是"计时窗里没有活"，不是 Node 快**，按 12-04 那次"A4 Node 因 V8 tiering 落进计时窗而作废"的同一口径，**这四格不能当读数**。

## 测到了的（窗口 `ws-1204-awfy`、`--reps 5 --warmup 1`）

| 行 | 规模 | CPython (ms) | Node (ms) | clang (ms) |
|---|---|---|---|---|
| a1 `fib` | `n=33` | **293.8824** | **21.0855** | **5.5703** |
| a3 `queens` | `n=10` | — | 0.0297 ⚠ | — |
| a4 `permute` | `n=7` | — | 0.0420 ⚠ | — |
| b1 `mandelbrot` | `size=400` | — | 0.0020 ⚠ | — |
| b4 `sieve` | `size=2500 rounds=5` | — | 0.0450 ⚠ | — |

- ⚠ = **计时窗里没有算法在跑**：0.002 ms 量的是"调用一次、返回"，不是 400 步 mandelbrot；同 a1 一比就看得出（a1 的 Node 21 ms）。**这四格照实列出来、标 ⚠，不进任何表 2 的格。**
- a1 三格是本仓自己的实现对端（`benchmarks/rq1/peers/a1_fib.{py,js,h}`），**可复现、可信**。

## 测不到的（十三格，逐格原因）

| 行 | 格 | 原因（原文口径） |
|---|---|---|
| a2 `binary-trees` | CPython、clang | `not used: published as a web page, with no algorithm body to call (public/program/binarytrees-python3-6.html / -clang-6.html)` |
| a2 | Node | 清单里是 `JavaScript/binary-trees/binarytrees.node`，**pin 的取数根里没有这个文件** |
| b2 `nbody` | CPython、clang | 同上两条：`public/program/nbody-python3-2.html`、`nbody-clang-2.html` 都是页面 |
| b2 | Node | `JavaScript/n-body/nbody.node` **不存在**（awfy 里有 `benchmarks/JavaScript/nbody.js`，但清单不指它） |
| b3 `spectralnorm` | CPython、clang | `public/program/spectralnorm-python3-4.html`、`-clang-1.html` 都是页面 |
| b3 | Node | `benchmarks/JavaScript/spectralnorm.js` 在 awfy 里**不存在**（该基准不在 awfy 那套里） |
| C 行（markov / monte_carlo / mandelbrot_rows / kfold / pfib）、D 行（D1–D3） | 全部 9 格 × 3 语言 | **移植在 `lane/d1204-179-peers`（20 个文件、+1834：C 类 15 份 + A2 Node + D 类对端，与 Camel 逐位一致），尚未合进尖**；`peer-timing.mjs` 的 `PEERS` 表只到 b4。**本页在 `179-peers` 合入后补读这三列。** |

## `B2 clang` 的"0.06 ms / 1800 步不是在跑循环"这条

**这一轮没能改**：`b2` 的 clang 对端在清单里是 `public/program/nbody-clang-2.html`（**页面，不是可运行文件**），所以"让它打 checksum 再量"这件事**没有程序可改**——缺的不是 checksum，是**可编译的源**。页里照这个写，不拿 0.06 ms 当结果。

## 装与窗口

- 驱动：`benchmarks/cc/paper-data/peer-timing.mjs`；`--self-check` 全绿（`Python 3.12.1`、`v24.21.0`、`clang 22.1.0-rc3`）；口径为行内注释所写（`camel_nvm` 列留给 `perf-matrix` 的 `std::nvm`，未给 `--camel-csv` 时留空）。
- 取数根：`D:\Temp\crosslang-refs\awfy`（第一次用 `D:\Temp\crosslang-refs` 只测到 15/120，因为根下没有 `benchmarks/Python/...`）。
- 窗口：工作站，`load` **35–53 %**；`--reps 5 --warmup 1`（首跑丢弃，Node 的那次就是 V8 预热）。
- 数据：`perf-peers.csv`（8 行，空格=未测）、`perf-peers.meta.json`（工具链、`refs.mounted`、`sizes`、`discard_rule`、窗口）。
- 前一次失败的跑留作对照：`readings-1204/peers-batch-final5/`（15/120，`refs` 指在父目录）。