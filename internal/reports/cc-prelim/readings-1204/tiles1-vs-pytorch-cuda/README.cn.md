# TILES-1 新程序对 PyTorch CUDA：同窗交替两轮，Camel 整环 `542.64` 对 `1086.23` ms

**一句话**：换成**训练循环上卡的 `c2_timed.cml`**（`b6214999af` 那一支）后，在 `standard` 规模（`batch 100`、`129` 步、`warmup 4`、10 对交替）上，**Camel 的整环中位 `542.64 ms`、PyTorch eager CUDA `1086.23 ms`（Camel 快约 2.00×）**；**但驱动自己判"整环不可比"**，理由原文见 §3——**这一条按"有保留可引"读，不当成干净的定版格**。

**口径先说清（页头三句）**：① **数据是合成替身，不是 MNIST 真数据**——本机没有 `mnist.npz`，`make_data.py` 用 `--source synthetic` 写确定性替身，`dataset_id` = **`c2-synthetic-train10000-val2000-hidden128-0b0379be8e48df8d`**，页里所有数都在这份数据上；② 判据 `atol=rtol=1e-4`、`seed=20261203`、`steps=129`（含 `warmup=4`）、`batch=100`、`lr=0.001`、10 对交替；③ **两枚装分开管**：计时 Release **`5f76e14489080e87`**、计数 profile **`405f62a6a0e6bd86`**，两 rev 只差本车道报告文件、`source_fingerprint` 同为 `e910fe1de1a9`。

**装（两枚，各管一件事，不混）**
| 用途 | 装 | sha256 前 16 | rev | 配置 |
|---|---|---|---|---|
| 计时 | `D:\Temp\tiles\rel-inst` | **`5f76e14489080e87`** | `f3b1d575db` | **Release**、`dirty=false` |
| 计数（complete-window） | `D:\Temp\tiles\prof-inst` | **`405f62a6a0e6bd86`** | `7e95934891` | **profile**（RelWithDebInfo，`CAMEL_PROFILE_BUILD=1`）、`dirty=false` |

- 两个 rev 之间**只差本车道的报告文件**，源码树相同（`source_fingerprint e910fe1de1a9`）。
- 窗口：第一轮 `load` **49.4 %**（**非净窗**，只用来确认流程），第二轮 `load` **21.9 %**。**下表用第二轮**（带计数的那一轮）。
- 数据：`showcase/c2-mlp-mnist/make_data.py --train 10000 --val 2000 --source synthetic --epochs 12`（**本机无 `mnist.npz`，用确定性合成替身**，`dataset_id c2-synthetic-train10000-val2000-hidden128-0b0379be8e48df8d`）；`lr=0.001`、`seed=20261203`、`steps=129`（含 `warmup=4`）、`trials=10`、`atol=rtol=1e-4`。

## 1. 同窗交替结果（第二轮，`load` 21.9 %，10 对）

| 项 | Camel（Tiles，GPU） | PyTorch eager CUDA | 比值 |
|---|---|---|---|
| **整环** 中位 | **542.64 ms** | **1086.23 ms** | **2.00×** |
| 整环 min / p95 | 522.60 / 578.93 | 951.01 / 1424.48 | — |
| 整环 95 % CI | 535.10–563.28 | 1019.41–1183.19 | — |
| 启动（`startup_ms`）中位 | **227.19 ms** | **2389.78 ms** | 10.5× |
| 建场（`setup_ms`）中位 | 51.85 ms | 11.12 ms | 0.21× |
| 整环设备同步次数 | **391** | **396** | — |
| 整环 h→d 字节 | **41 778 884** | 每步 `314 400`（≈ 40.5 MB/129 步） | — |
| 单步（末步）h→d 字节 | **314 400** | **314 400** | **相同** |
| 单步（末步）d→h 字节 | 8 | 8 | 相同 |

- **两枚装各跑了整轮**：第一轮（Release，无计数、`load` 49.4 %）整环 **608.80** 对 **1345.97 ms**（2.21×）、启动 **248.64** 对 **2045.52 ms**；**两轮同向**，第二轮数更好（窗口更静），下表与正文只用第二轮。
- **设备侧确凿**：`cuda_evidence` = **`cuBLAS call`**；Camel 整轮 **`kernels 3588` / `transfers 406` / `compiles 6`**（末步减短跑差值：`kernels 28`、`to_device 314 400`）；PyTorch 末步三条 `cudaStreamSynchronize`、`to_device_bytes 314 400`。
- **末步 h→d 字节两边相同（`314 400`）**：与 §2 的"第二步上传 0 B"不冲突——那是 HotSpot 那支程序的跨步输入复用，本行的 `314 400 B` 是**每步的批次载荷**（`100×784×4 = 313 600` B ＋ 标签），两边都在传。

## 2. 程序在这一版里变了什么（不拿旧数比）

- 训练循环**放上了卡**：`c2_timed.cml` 的一行（`b6214999af`）；**旧 TILES-1 读数是在"训练循环在 host"的旧程序上取的，不能与本页并排**。
- 计数用 profile 装取（`--profile-camel`），计时用 Release 装跑；**两枚装不混**。

## 3. 驱动自己的判词：**整环不可比**（原文照贴）

`step_comparability`：

```
"whole_loop_completed": true,
"whole_loop_comparable": false,
"reasons": [
  "whole-loop syncs differs by -5 (Camel minus PyTorch)",
  "whole-loop to_device_bytes differs by 814204 (Camel minus PyTorch)"
],
"measured_window": "cold and subsequent updates together",
"steady_window_isolated": false,
"status": "completed_whole_loop_only"
```

- **为什么这很重要**：驱动要求两边整环的设备工作**逐项相同**才算可比；这里 **Camel 少 5 次同步、多传 814 204 B**，所以它**不认**这个整环是等价对照。
- 因此本页的口径：**"Camel 在这一轮里整环更快（2.00×）"是实测读数，可以引；"Tiles 与 PyTorch 在等价设备工作下谁快"这一问，本页不回答**——那要等驱动的窗口隔离（`steady_window_isolated`）成立、或把两侧同步/传输对齐后再读。
- **`steady_step_distribution` 为空**（`status: completed_whole_loop_only`）：本轮的每步分布没取到，**只有整环**。

## 4. 复跑

```
python showcase/c2-mlp-mnist/make_data.py --out <data> --train 10000 --val 2000 --source synthetic --epochs 12

python benchmarks/e16gpu/c2_cuda.py --data <data> --out <report.json> \
  --camel <Release>/bin/camel.exe --profile-camel <profile>/bin/camel.exe \
  --torch-python G:\DevEnvs\ml-cu130\Scripts\python.exe --workload-profile standard --timeout 900
```

- `--torch-python` 指向 CUDA 那套（torch 2.14.1+cu130）；`--camel` 用 **Release**、`--profile-camel` 用 **profile**；两枚装 sha 前 16 与 `build configuration` 见页头。