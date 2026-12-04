# m9-pytorch：Lang 与 PyTorch 同窗同掩码（prelim-not-quiet）

> **引这句时必须带 `n`**：D1 `0.36` / D3 `0.31` 这类"快约 3 倍"**只在小宽度成立**（本表 `n=32/64` 那一档）；宽度上去以后曲线交叉，单说"快约 3 倍"是错的。

## 0. 这份读数是为什么重读的

`perf-e-size.csv` 里原有的 PyTorch 列是在 **掩码 `0xFFFF`（核 0–15，16 线程跑 8 个物理核）** 那个窗口里量的，
而 Lang 列（`perf-e-size-refill.csv`）用的是 **掩码 `0x0FFF5555`（20 个物理核，每核一个逻辑）**。
两列掩码不同、线程口径不同 ⇒ **不能并排**。所以本文件把 **Lang 与 PyTorch 两列在每个规模上都重读一遍**，
同一个窗口里交替跑。旧 PyTorch 值（n=64 `2.42` s、n=1024 `5.96` s，`0xFFFF`）**不进本表**，只作旁注。

## 1. 口径

| 项 | 值 |
|---|---|
| 掩码 | `0x0FFF5555`（逻辑 0,2,…,14 即 8 个 P 核各取一个 + 逻辑 16–27 即 12 个 E 核 = 20 个物理核） |
| 优先级 / 电源 | High；电源计划本次未改（沿用机器当时设置） |
| Lang 线程 | 不写 `-t`，程序默认（该 MLP 训练是单线程） |
| PyTorch 线程 | `OMP_NUM_THREADS=1`、`MKL_NUM_THREADS=1`，脚本自报 `threads=1` |
| Lang 命令 | `camel benchmarks/cc/paper-data/mlp-e-size.cml --arg n=<n> std::nvm|std::fvm|std::jit` |
| PyTorch 命令 | `G:\DevEnvs\ml-cu130\Scripts\python.exe benchmarks/cc/paper-data/mlp-e-size.pytorch.py --n <n>`（torch 2.14.1+cu130，cpu、float32、eager） |
| 重复 | Lang 每后端 2 次（中位）；PyTorch 每规模 5 次（中位） |
| 交替 | 每个规模块内：Lang 每轮之后跑一次 PyTorch，余下的 PyTorch 在块尾补齐 ⇒ 两列同窗口 |
| 单位 | 秒，程序自报 `train_ns`（一次 timed 框住全部 8000 步） |
| 逐次 `load` | 每次运行前后各采一次 `\Processor(_Total)\% Processor Time`：**9.5 % – 75.3 %**（逐次值见 meta `raw_repetitions` 与 `D:\Temp\m9\m9-raw.csv`） |
| 标记 | **prelim-not-quiet**（非净窗，读数须连同 load 一起读） |

## 2. 表（**同一窗口、同掩码**；单位 s）

| n | Lang nvm | Lang fvm | Lang jit | PyTorch |
|---|---|---|---|---|
| 32 | 0.3514 | 0.3223 | 0.3305 | 1.3073 |
| 64 | 0.4687 | 0.4546 | 0.4446 | 1.4762 |
| 128 | 1.1458 | 1.1012 | 1.0677 | 1.5579 |
| 256 | 4.0732 | 3.7663 | 3.8344 | 2.3013 |
| 512 | 7.4631 | 7.1228 | 7.2750 | 5.0671 |
| 1024 | 14.9949 | 14.8491 | 14.8543 | 16.6274 |

**交叉点**：`n=32/64` 上 Lang 快约 **3.7×/3.1×**（`1.3073/0.3514`、`1.4762/0.4687`）；`n=256/512` 反过来 **PyTorch 快约 1.7×/1.4×**（`4.0732/2.3013`、`7.4631/5.0671`）；`n=1024` 两者差约 **10%**（Lang `14.99` 对 PyTorch `16.63`）。**PyTorch 这一列是 eager、单线程**（`OMP_NUM_THREADS=1`、`MKL_NUM_THREADS=1`，脚本自报 `threads=1`）、**batch 32、8000 步**，**计时段只含训练步**（`train_ns` 框住全部 8000 步的 forward/backward/update）。

## 3. 旁注：旧 PyTorch 值为什么不进表

| n | 旧 PyTorch（掩码 `0xFFFF`，2026-12-02 窗口） |
|---|---|
| 64 | 2.42 s |
| 1024 | 5.96 s |

`0xFFFF` = 核 0–15、16 线程、8 个物理核；本表 `0x0FFF5555` = 20 个物理核、单线程。**掩码变了，数字就不可比**。

## 4. 怎么读

- 两列都来自**同一次窗口**，所以同一行的 Lang 与 PyTorch 可以并排对照；跨窗口的 `perf-e-size.csv` 老值不行。
- 非净窗：load 见上表；中位与 min–max 已逐次写进 meta 的 `raw_repetitions`。
- Lang 只 2 次重复（每后端），PyTorch 5 次；**Lang 的中位是 2 次的均值**，这一点在 meta 的 `reps` 里写明了。

