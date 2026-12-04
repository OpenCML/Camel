# HotSpot 分段（`C0`/`C1`/`C2`/`Rjit`）：host 三档一半时间在起步与建图，`C2` 的 218 ms exec 里 127 ms 是设备编译

**`prelim-not-quiet`**：2026-12-04 09:43:34–09:44:17，工作站，**profile 装**（`out\profile-f555a`，`_gf555af72e1`、`RelWithDebInfo`、`dirty=false`）。程序 `benchmarks/rq2/hotspot/hotspot.cml`（sha256 `a032d88a67ea…`），**512×512、`steps=2`**（Rodinia 发布脚本的网格）。四档 × 5 轮 = 20 次，**0 失败**，每次 exit 0；**不写 `-t`**，与 `prl-threads` 那页**不混表**（那里是 `--timeit` 的除法，这里是单次的 PROFILE 块）。

**为什么用 profile 装**：Release 不打印 `PROFILE` 块，分段就是从这个块读的；`C2` 还要走设备。四档**同一枚装**，没有跨装比较。Release 装（`out\latest`）原封未动，留给 12:00 的 GPU 窗。

## 表一：阶段 → ms（5 次中位；分母：**整进程 wall**，另列 exec）

| 档 | 流水线 | 设备 | wall（min–max） | startup | compile | **exec** | Σ 已分段 | 未分段 |
|---|---|---|---|---|---|---|---|---|
| **C0** | `std::profile std::fvm` | cpu | **65.0**（58.4–76.2） | 15.81 | 5.80 | **13.03** | 34.84 | 28.75 |
| **C1** | `+ jit::compile` | cpu | **61.0**（58.5–61.3） | 16.66 | 6.25 | **13.05** | 36.17 | 24.72 |
| **C2** | `--devices 0 + jit::compile tiles::compile` | **cuda:0** | **327.0**（321.8–335.3） | 16.67 | 25.16 | **218.09** | 259.90 | 69.35 |
| **Rjit** | `std::jit`（自动 JIT） | cpu | **57.5**（56.7–58.8） | 15.69 | 5.86 | **12.62** | 34.16 | 23.80 |

**分段口径**（都来自 PROFILE 块的 `compilation - self time by phase` 表 + `run`/`device compiles`）：
- **startup** = `parse` / `gct` / `declare` / `resolve` / `cmo_load` 开头的行（读程序、prelude、类型与模块并绑定）；
- **compile** = `gir` / `encode` / `commit` + 三个 pass 行（`std::profile`、`jit::compile`、`tiles::compile`）；
- **exec** = 调度 pass 行（`std::fvm`；Rjit 是 `std::jit`）；
- **未分段** = wall − Σ。**这不是凑数误差**，见第三节对账。

⇒ **host 三档的 wall 里 exec 只占 20–21 %**（13 ms / 61–65 ms），起步 16 ms、建图+编译 6 ms，剩下的是进程与打印。**`C2` 反过来：exec 占 67 %（218/327），其中 `device compiles 5 (127.04 ms)`**。

`run` 行（13.78 / 14.10 / 237.67 / 13.68 ms）与 exec 行（13.03 / 13.05 / 218.09 / 12.62 ms）差 0.7 ms 上下：`run` 是执行器自己的总账，exec 是调度 pass 的自计时。

## 表二：exec 内的热区（5 次中位）

| 档 | 热区 | ms | 说明 |
|---|---|---|---|
| C0 | `tensor:load_npy_f32` 2.75 ／ `tensor:add` 2.36 ／ `tensor:transpose` 2.13 ／ `tensor:take` 1.31 | 13.0 合计 | 摊在张量算子上；**I/O 两个算子占 exec 的 ~29 %**（load 2.75 + save 1.04） |
| C1 | `load_npy_f32` 2.67 ／ `add` 2.43 ／ `transpose` 2.18 ／ `multiply` 1.47 ／ `take` 1.33 | 13.1 | 与 C0 几乎同形（`jit::compile` 只花了 0.45 ms，没用上） |
| C2 | **`cuda tiles:exec_block` 132.3 ／ `cuda tiles:retain_block` 78.85** ／ `load_npy_f32` 2.81 ／ `save_npy` 0.96 | 218.1 | 两个设备算子吃掉 211/218 ms；`retain_block` 就是那 5 次设备编译（127.0 ms） |
| Rjit | `load_npy_f32` 2.55 ／ `add` 2.37 ／ `transpose` 2.05 ／ `take` 1.375 ／ `multiply` 1.28 ／ phase `jit:compile` 0.293 | 12.6 | 自动 JIT 只编译了 0.29 ms，没进热区 |

四档共有的小项：`exec:plan` ~0.28–0.35 ms、`fvm:bytecode` ~0.59–0.77 ms。

## 对账（判据②：分段之和与整量）

**对不上，差得还不小，但差额是点名的、可测的两个量**：Σ / wall = **54 %（C0）、59 %（C1）、79 %（C2）、59 %（Rjit）**。

- **进程地板**：`camel --version` 五次 **14.0 / 14.6 / 14.8 / 17.8 / 18.7 ms，中位 14.8 ms**——只起进程、不跑程序。
- **只编译不执行的交叉核对**：`camel <hotspot> std::profile std::nop` 五次 **46.1 / 45.3 / 45.5 / 44.8 / 44.3 ms，中位 45.3 ms**；它自己的行给出 startup+compile = 21.6 ms ⇒ **其中 23.7 ms 是进程 + 打印**（进程 14.8，打印 ~8.9）。
- **验算 C0**：45.3（除 exec 以外的一切）+ 13.03（exec）= 58.3 ms，实测 65.0 ms；多出的 ~6.7 ms 是"有 exec 时要打印更多表"（算子表、每步行）。差额有来源，不是丢时间。

⇒ 未分段行 = **进程 14.8 ms（实测）+ PROFILE 块打印（nop 处 8.9 ms，有 exec 时更大）**；本页把它当独立一行报出，**不摊进三段**。

## 未做 / 不声称

- **不声明静窗**：20 次逐次采样 6.3–22.9 %（比 `prl-threads` 那页的 10–61 % 安静得多，但仍标 `prelim-not-quiet`）。
- **不与 `prl-threads` 混表**：那页是 `--timeit` 的 `fvm -t1 / prl -tP` 除法；这页是单次 `PROFILE` 块的分段。器具不同、程序不同、问题不同。
- **`C2` 的 327 ms 是一次性设备编译的账**：只跑 2 步时编译占 exec 的 58 %；步数多了会摊薄——那是另一个读数，本页不说。
- 没取显存/设备利用率。

## 复现

```
set CAMEL_HOME=D:\Projects\Camel-wt\fc-fetch\out\profile-f555a
camel                          benchmarks\rq2\hotspot\hotspot.cml --arg temperature=<t.npy> --arg power=<p.npy> ^
                               --arg output=<o.npy> --arg steps=2 --arg stats=false std::profile std::fvm
camel --devices 0              ... std::profile jit::compile tiles::compile std::fvm
camel                          ... std::profile jit::compile std::fvm          # C1
camel                          ... std::profile std::jit                        # Rjit
```

输入是 `measure.py` 的整数配方（`temperature = 36 + (11i²+19i) mod 131`、`power = ((i+3)·71) mod 397`，f32 512×512）：`temperature.npy` sha256 `932b61750b1f…`——**与旧 HotSpot 页记录的哈希一致**，是论文那一行用的同一组数组。

数据：`hotspot.csv`（20 行，逐次 wall/分段/负载/设备/编译数），meta 记装、段规则、窗口、逐次 load、两枚探针、对账，以及"不与 prl 混表"的说明。

**另见** [`../hotspot-release/hotspot-release.cn.md`](../hotspot-release/hotspot-release.cn.md)：同一支程序、同一 512×512 两步，但在 **Release 装**上用程序内 `time::timed` 量四档的冷/热总量，并把 `C0` 对 `C2` 扫到 1024² 与 2000 步。装不同、量不同，两页不共表。

**另见** [`../hotspot-parts-profile/hotspot-parts-profile.cn.md`](../hotspot-parts-profile/hotspot-parts-profile.cn.md)：同一枚 profile 装、同一格子，按 RQ2-4 的四个名字（Read / Scalar / Tensor / Hand-off）再切一次——本页的 `tensor:load_npy_f32` 行即那页的 Read，设备编译的 5 次 / 127.04 ms 也在那页单列。切法不同，不共表。