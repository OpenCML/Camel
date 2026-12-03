# cc-prelim：论文可直接引用的一张表

本页把组②③④⑤ 的读数收成一张表。**表里的每个数都是脚本从下面对应的 CSV 原样抄下来的**，不是重算或另抄：值与出处行号一一对应。要改数就改 CSV 再重新生成本页。

页别：**汇总页**。不改动任何 CSV，不改动树里的程序。

## 一、四组共用的口径

| 项 | 值 |
|---|---|
| 读数二进制 | `camel.exe` build `d5eca3ef7162_promotion/124_44_gb0d4ceb884`（`D:\Temp\ab-window\bins\tip-b0d4ceb884`，Release） |
| 机器 | KOGLER-WORKSTATION，Intel i7-14700K，20 物理核 / 28 逻辑核，63.7 GB，Windows 11 Pro |
| 绑核 | `0x0FFF5555`（每物理核一个逻辑核，掩码内 20 核） |
| 优先级 / 电源 | 进程 `High`；高性能计划 `8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c` |
| 计时器 | 程序自己打的区间：`--timeit <pass>/1` 的遍区间、`time::timed` 的段区间。**不用进程墙钟** |
| 并发 | 一次一条，窗口内外来 `camel.exe` 为 0 |
| 标记 | `prelim-not-quiet`：**prelim 读数不作废**；打断照交，负载样本写进各自 meta |
| 负载体感 | 各组 before/after 三样本写在 meta 的 `load_samples`（Windows 无 loadavg，不折算） |

## 二、组②：尺寸表（`numpy` 尺寸与程序规模）

### 2.1 MLP 训练时长（`perf-e-size` 被拒格的补读）

| 程序 / 格名 | 规模 | 后端 | 值 | 口径注 | 出处 |
|---|---|---|---|---|---|
| MLP 训练 8000 步 | n=32 | nvm / fvm / jit | 0.316 / 0.288 / 0.287 s | 3 次中位；was incomparable-high-load | `perf-e-size-refill.csv:2` |
| MLP 训练 8000 步 | n=64 | nvm / fvm / jit | 0.452 / 0.419 / 0.413 s | 3 次中位；was incomparable-high-load | `perf-e-size-refill.csv:3` |
| MLP 训练 8000 步 | n=128 | nvm / fvm / jit | 1.032 / 0.963 / 1.049 s | 3 次中位；was incomparable-high-load | `perf-e-size-refill.csv:4` |
| MLP 训练 8000 步 | n=256 | nvm / fvm / jit | 4.293 / 4.266 / 4.125 s | 3 次中位；jit was a single run before; all three re-read | `perf-e-size-refill.csv:5` |

> 与旧表的关系：这批**不覆盖** `perf-e-size.csv`。旧表那几行仍写着 `incomparable-high-load`，n=256 旧值 3.15/3.08/2.97 s 与这批 4.293/4.266/4.125 s 差约 40%，原因是旧槽 `-t 16` 在 8 物理核上超订、且是另一颗二进制；两者互不替代。第一批用 `0xFFFF` 的两组数已作废，只留在 meta 的 `first_attempt_superseded`。

### 2.2 `b1` 的 C++ 后端整段耗时

| 程序 / 格名 | 规模 | 后端 | 值 | 口径注 | 出处 |
|---|---|---|---|---|---|
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=50 | cpp | 1.826 s | 构建 1677 ms、运行 18 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:2` |
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=100 | cpp | 1.732 s | 构建 1592 ms、运行 17 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:3` |
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=200 | cpp | 1.718 s | 构建 1580 ms、运行 22 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:4` |
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=400 | cpp | 1.717 s | 构建 1565 ms、运行 35 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:5` |
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=800 | cpp | 1.829 s | 构建 1623 ms、运行 82 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:6` |
| `b1` mandelbrot（写 C++ + 构建 + 运行） | size=1600 | cpp | 1.972 s | 构建 1571 ms、运行 264 ms，3 次中位，编译器 clang++ | `perf-b1-size-cpp.csv:7` |

> 与旧列的关系：`perf-b1-size.csv` 的 cpp 列按矩阵注是 **g++**（1.8–2.3 s），本批是 **clang++**；两把不同的尺，本表不替代旧列，引用时必须写明编译器。

## 三、组③：run 侧 28 个 opt 格

**程序清单为推定**（树里没有原始 28 格清单）：`benchmarks/rq1/matrix/programs.tsv` 的 12 行 + D 类两行（MLP n=2048、n=64），× 两档（`std::fvm` / `+std::opt`）= 28。

| 程序 / 格名 | 规模 | 后端 | 值 | 口径注 | 出处 |
|---|---|---|---|---|---|
| `a1` 的 `std::fvm` 遍 | n=25 | fvm / fvm+opt | 8.6304 / 9.1728 ms（1.063×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:2` |
| `a2` 的 `std::fvm` 遍 | max_depth=14 | fvm / fvm+opt | 541.3973 / 479.3452 ms（0.885×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:3` |
| `a3` 的 `std::fvm` 遍 | n=11 | fvm / fvm+opt | 878.4581 / 880.9251 ms（1.003×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:4` |
| `a4` 的 `std::fvm` 遍 | n=8 | fvm / fvm+opt | 361.5429 / 392.9349 ms（1.087×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:5` |
| `b1` 的 `std::fvm` 遍 | size=800 | fvm / fvm+opt | 2077.6165 / 2046.744 ms（0.985×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:6` |
| `b2` 的 `std::fvm` 遍 | steps=50000 | fvm / fvm+opt | 5465.7129 / 5653.7659 ms（1.034×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:7` |
| `b3` 的 `std::fvm` 遍 | n=500 | fvm / fvm+opt | 1091.1531 / 969.7289 ms（0.889×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:8` |
| `b4` 的 `std::fvm` 遍 | size=5000 rounds=30 | fvm / fvm+opt | 832.5109 / 864.0505 ms（1.038×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:9` |
| `c0` 的 `std::fvm` 遍 | states=64 steps=200 | fvm / fvm+opt | 72.5912 / 81.5037 ms（1.123×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:10` |
| `c1` 的 `std::fvm` 遍 | streams=8 m=20000 | fvm / fvm+opt | 555.9107 / 468.8949 ms（0.843×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:11` |
| `c2` 的 `std::fvm` 遍 | size=800 | fvm / fvm+opt | 2080.589 / 2093.1671 ms（1.006×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:12` |
| `c4` 的 `std::fvm` 遍 | n=30 cutoff=15 | fvm / fvm+opt | 91.3135 / 98.7419 ms（1.081×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:13` |
| `D1` 的 `std::fvm` 遍 | n=2048 | fvm / fvm+opt | 215468.3422 / 223163.1106 ms（1.036×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:14` |
| `D3` 的 `std::fvm` 遍 | n=64 | fvm / fvm+opt | 424.2418 / 424.5628 ms（1.001×） | 3 次中位；只计 `std::fvm` 这一遍 | `opt-run-cells.csv:15` |

> 读法：`opt_over_base` < 1 表示优化有赚。本批真正赚的是 `a2` 0.885、`b3` 0.889、`c1` 0.843，其余在 1.00–1.12 之间 —— 只在这批规模与这颗二进制上成立。同族的两格编译侧（`pass std::cxx::fold` / `pass std::cxx::cse`）**未量**：驱动是 Linux 口径（`taskset` + `/proc/loadavg`）。

## 四、组④：四段程序级计时（**插桩版**）

读数来自 `benchmarks/rq2/four_stage.cml` **加了四个 `time::timed` span 之后**的版本：**与论文原版不是同一份程序**，引用时必须标"插桩版"；两档（C0/C1）与 C2 用的是同一颗二进制。

| 程序 / 格名 | 规模 | 后端 | 值 | 口径注 | 出处 |
|---|---|---|---|---|---|
| `C0` / read 段 | 256 样本 × 16 特征；train 200 步 | C0 | 4.797 ms | reps=3；instrumented version | `four-stage-instrumented.csv:2` |
| `C0` / scalar 段 | 256 样本 × 16 特征；train 200 步 | C0 | 4.812 ms | reps=3；instrumented version | `four-stage-instrumented.csv:3` |
| `C0` / train 段 | 256 样本 × 16 特征；train 200 步 | C0 | 122.35 ms | reps=3；instrumented version | `four-stage-instrumented.csv:4` |
| `C0` / eval 段 | 256 样本 × 16 特征；train 200 步 | C0 | 5.411 ms | reps=3；instrumented version | `four-stage-instrumented.csv:5` |
| `C1` / read 段 | 256 样本 × 16 特征；train 200 步 | C1 | 3.754 ms | reps=3；instrumented version | `four-stage-instrumented.csv:6` |
| `C1` / scalar 段 | 256 样本 × 16 特征；train 200 步 | C1 | 4.109 ms | reps=3；instrumented version | `four-stage-instrumented.csv:7` |
| `C1` / train 段 | 256 样本 × 16 特征；train 200 步 | C1 | 122.365 ms | reps=3；instrumented version | `four-stage-instrumented.csv:8` |
| `C1` / eval 段 | 256 样本 × 16 特征；train 200 步 | C1 | 4.877 ms | reps=3；instrumented version | `four-stage-instrumented.csv:9` |
| `C2` / eval 段 | 256 样本 × 16 特征；train 200 步 | C2 | 6.076 ms | reps=3；tiles::compile on device 0; instrumented version | `four-stage-instrumented.csv:10` |
| `C3` / eval 段 | 256 样本 × 16 特征；train 200 步 | C3 | 未计时 | reps=0；not timed: the design's C3 run is driven from Python over the exported ONNX and produces no span; the checker verified it agrees with C0 (logits_vs_C0=same, max_abs_diff 0) | `four-stage-instrumented.csv:11` |

> 四段之和 C0 约 137 ms，其中 train 约 122 ms（≈89%）。C2 是 `tiles::compile` 在 device 0 上的 eval，6.076 ms 比 C0 的 5.411 ms 慢 —— 只对这个 15 节点 × 256 行的图成立。C3（ONNX → ORT）**有验证无计时**：checker 报 `logits_vs_C0=same, max_abs_diff=0`，但那是 Python 驱动 ONNX，取必然是进程墙钟，与本批口径冲突。

## 五、组⑤：opt 交错（六臂，最快格 ≥10 ms）

规模按"最快后端那一格必须 ≥10 ms"定：`a1` 试到 n=33（jit 14.63 ms）才达标，n=27 时 jit 只有 1.40 ms、仍在线下，那一批弃用。五轮交错，每轮含全部六臂。

| 程序 / 格名 | 规模 | 后端（六臂） | 值 | 口径注 | 出处 |
|---|---|---|---|---|---|
| `a1` | n=33 | nvm / nvm+opt · fvm / fvm+opt · jit / jit+opt | 4264.1027 / 3918.1366 · 410.7742 / 410.5102 · 14.6284 / 15.2916 ms（最快 14.6284） | 5 轮交错中位 | `perf-opt-interleave-rerun.csv:2` |
| `a2` | max_depth=14 | nvm / nvm+opt · fvm / fvm+opt · jit / jit+opt | 4314.6736 / 3303.6372 · 558.3031 / 490.3339 · 400.7271 / 342.8507 ms（最快 342.8507） | 5 轮交错中位 | `perf-opt-interleave-rerun.csv:3` |
| `a3` | n=11 | nvm / nvm+opt · fvm / fvm+opt · jit / jit+opt | 1923.9922 / 1870.3739 · 886.9267 / 889.9669 · 748.4466 / 764.5052 ms（最快 748.4466） | 5 轮交错中位 | `perf-opt-interleave-rerun.csv:4` |
| `a4` | n=8 | nvm / nvm+opt · fvm / fvm+opt · jit / jit+opt | 1133.1415 / 649.5406 · 369.6698 / 398.8446 · 345.562 / 406.4816 ms（最快 345.562） | 5 轮交错中位 | `perf-opt-interleave-rerun.csv:5` |
| `b1` | size=800 | nvm / nvm+opt · fvm / fvm+opt · jit / jit+opt | 21158.7331 / 20618.3039 · 2155.4712 / 2153.3241 · 472.6939 / 2096.1179 ms（最快 472.6939） | 5 轮交错中位 | `perf-opt-interleave-rerun.csv:6` |

> 读法：后端的差别远大于 opt 的作用（a1 从 4264 ms 到 14.6 ms）；opt 只在 `a2` 三臂都赚（0.766 / 0.878 / 0.856）。**`b1` 是最该看的一行**：opt 一上，jit 从 472.69 ms 变成 2096.12 ms（4.4×），而同程序 fvm 不动（2155.47 / 2153.32）—— 像是 opt 让 `std::jit` 赖以变快的那条热路失效，不是计时假象（该格轮内极差 1.02–1.04）。

## 六、引用这张表时要带的三句话

1. **都是 prelim 读数**：标记 `prelim-not-quiet`，每组 meta 里有当时负载样本与"一次一条"的记录；打断或被负载影响不使读数作废，但不宣称"静窗读数"。
2. **三处必须写明的限定**：组③ 的程序清单是**推定**；组④ 是**插桩版**、不是论文原版；组② 2.2 的编译器是 **clang++**，与旧列的 g++ 不是同一把尺。
3. **两处缺口**：组③ 编译侧两格未量（Linux 口径）；组④ 的 C3 有验证无计时（Python 驱动）。

## 七、出处一览

| 文件 | 内容 |
|---|---|
| `perf-e-size-refill.csv` / `.meta.json` | 组② MLP 四行补格 |
| `perf-b1-size-cpp.csv` / `.meta.json` | 组② b1 的 C++ 后端六行 |
| `opt-run-cells.csv` / `.meta.json` | 组③ 28 格 |
| `four-stage-instrumented.csv` / `.meta.json` | 组④ 四段（插桩版） |
| `perf-opt-interleave-rerun.csv` / `.meta.json` | 组⑤ 六臂交错 |
| `perf-cores-ratio.csv` / `.meta.json` | 组① 四核比值（另有专项表，本页不重复其数值） |

