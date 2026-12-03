# M13 重读：三行都不走 BLAS——它们按设计走 canonical 内核，所以"缺 BLAS 的旧构建"这条对它们不成立

**2026-12-04 06:15–06:20，宿主 F_c2。** 这一页记 class D（MLP 对 PyTorch）的**重读**：`tensor-blas` 的运行期打开（`openblas_library.cpp` 的 `LoadLibraryW`/`dlopen`，编译期 `CAMEL_TENSOR_USE_CBLAS` 已无）进了尖，所以旧读数可能是"用不了 BLAS 的构建"上取的——按要求在 **F_c2 的干净 Release 装**上重取。

## 一行结论

**M13 的三行不经过 BLAS 路径；编译期/运行期 BLAS 的差别挪不动它们的数——它们按设计走 canonical 内核。'旧读数可能是在没有 BLAS 的构建上取的'这条对这三行不成立。**

## 表（camel，宿主，5 次）

| 行 | 程序 / 参数 | 中位数 | min | max | 每次 `lib_threads` |
|---|---|---|---|---|---|
| D1-large-MLP | `mlp-e-size.cml` `n=2048` | **106.53 s** | 103.78 s | 118.32 s | **0**（5/5） |
| D3-small-MLP | `mlp-e-size.cml` `n=64` | **0.6905 s** | 0.6786 s | 0.7585 s | **0**（5/5） |
| D2-image-pipeline | `image-pipeline.cml` `steps=64` | **102.65 ms** | 80.16 ms | 106.09 ms | —（该程序不打印 GEMM 行） |

## 库真的开了，"没走 BLAS"有两道门

宿主上 OpenBLAS 是真的、也真的被打开了——每一行 MLP 自己打的 `GEMM` 行就是证据：

```
GEMM gemm=openblas@/lib/x86_64-linux-gnu/libopenblas.so.0 version=0.3.20
     sha256=1dedc9fee9ca46eb73e1abc9d989093acbb5bf1bb474fe673af7f0591fa4b2d9
     threads=32 budget_threads=32 lib_threads=0
```

同一行里的 **`lib_threads=0`** 就是"这一行的乘加没交给库"：`gemm_library_threads()` 在 canonical 路径上报 0，在库路径上报至少 1（`src/stdlib/tensor/kernels/gemm.cpp`）。

两道门都没过：

1. **属性门**：`tensor:matmul` 只在节点带 `tensor.kernel="library"` 时才走库，而这个属性由 `tensor::fuse` 写（`src/stdlib/tensor/ops/linalg_ops.cpp`，`matmulKernel`/`usesLibraryGemm`）。这三行是 `camel <program> std::fvm`，**流水线里没有 `tensor::fuse`**，所以没有节点带这个属性。
2. **阈值门**：即便带了属性，`sgemmLibrary` 在 `M*N*K < kLibraryMinProducts = 2^30`（每次调用 1 073 741 824 次乘加）时也会退回 canonical。三行的隐藏层乘积是 `32×2048×2048 = 1.34e8`（n=2048）、`32×64×64 = 1.3e5`（n=64），**都远低于阈值**；batch=32 时阈值要 `n ≥ 5793`，而 `1024³` 恰等于 2^30。

**实测对照（不是推断）**：同一条 MLP 加上 `tensor::fuse` 再跑 n=2048，仍然 `lib_threads=0`（104.86 s）——属性有了、乘积不够，还是 canonical。

## 正对照：库确实会被用

| 跑法 | 打印 | `lib_threads` |
|---|---|---|
| `gemm_threads.cml`，1024³（恰 2^30），`std::fvm` | `pool=32 plain=32 plain_lib=0 batched=1 batched_lib=0 … library=openblas@…` | **0**（canonical） |
| `gemm_threads.cml`，1024³，`tensor::fuse std::fvm` | `pool=32 plain=1 plain_lib=32 batched=1 batched_lib=1 …` | **32**（库，拿到整个预算） |
| 单乘积探针，2048³ = 8.59e9，`tensor::fuse std::fvm` | `PROBE sum=8589935000.0 gemm=openblas@… threads=32 lib_threads=32 budget_threads=32` | **32**（0.407 s） |

⇒ 库是可达的、也会被用；**M13 这三行只是够不到它**。

## 没有的东西（不凑）

- **PyTorch 侧本页不量、比值不给**：宿主 `python3` 是 3.10.12，`import torch`/`import numpy` 都是 `ModuleNotFoundError`，且不在共享宿主上装包；工作站有 torch 2.4.1+cpu，但 `D-1204-97` 之后 Windows 侧没有可用安装。两边放不到一台机器上，**跨机比值不是两个实现的比值**，所以留空。
- **D1 的 106.53 s 不是"变慢"**：旧读数的 41.75 s 在工作站（i7-14700K，20 线程，绑核 0x0FFF5555，High 优先级），这次在宿主（EPYC 7343，32 线程，未绑核、未提优先级）。机器、预算、绑核都不同，**跨机不可比**。
- 旧的两侧各 5 rep 的表在 git 历史里（`a8dbd4cbf6`），本页的 CSV 不带它。

## 这台机器与这份安装

- 安装：`/home/zjwei/camel-work/edges-s3s7/out/install-Release-5504`，`Camel v0.2.50 (Build 4ee729ab82c6_archive/bare_integration_20261128_7751_g550498a39c)`，**`_g550498a39c`、`dirty=false`（dirtyCount 0）**，`Release`，`builtAt=2026-12-03T22:04:02Z`，`bin/camel` sha256 `99bfc0c2cd9a…`。程序与二进制取自同一棵树（`edges-s3s7 @ 550498a39c`，`git status` 0 行）。
- 机器：AMD EPYC 7343 ×2 = 32 核 / 无 SMT / 503 GB / Ubuntu 22.04.4 LTS（`Linux 6.8.0-138-generic`）。
- 线程：**`-t 32`（默认，未绑核、未提优先级）**；逐 rep 的 `load1` 与墙钟在 meta 的 `window` 里。
- 库：`/lib/x86_64-linux-gnu/libopenblas.so.0` → `openblas-pthread/libopenblasp-r0.3.20.so`，版本 **0.3.20**，sha256 `1dedc9fe…`，包 `libopenblas0-pthread 0.3.20+ds-1`。

## 阈值那件事

`kLibraryMinProducts = 2^30` 是**现**阈值，正在按单 GEMM 的 canonical↔openblas 交叉点重测（`docsgen/gemm-threshold-page`）；若阈值下调，这三行之后可能会走 BLAS，届时本页要重读。本页记的是**现阈值下的真相**，是论文要的基线。

## 复现

```
export CAMEL_HOME=/home/zjwei/camel-work/edges-s3s7/out/install-Release-5504
export PATH=$CAMEL_HOME/bin:$PATH
cd /home/zjwei/camel-work/edges-s3s7
camel benchmarks/cc/paper-data/mlp-e-size.cml std::fvm --arg n=2048
camel benchmarks/cc/paper-data/mlp-e-size.cml std::fvm --arg n=64
camel benchmarks/cc/paper-data/image-pipeline.cml std::fvm --arg steps=64
camel test/cases/modules/tensor/gemm_threads.cml tensor::fuse std::fvm --arg expected=32   # 正对照
```

数据：`m13-classd.csv`（15 行 = 3 行 × 5 rep，`extra` 里有墙钟、逐 rep `load1`、`budget_threads`、`lib_threads`、`gemm` 版本）；`m13-classd.meta.json`（安装身份、库的四项、两道门与对照、负载、未量的两样）。