# MNIST 的两条设备臂在 jit 修法落尖后重测：`train_gpu.cml` 跑通，库形仍被 `HostArrayAccess` 拒

**一句话**：本页是 `REMEASURE.md` 里 MNIST 两格的重测版。尖 `c97323d5b7`（含 `da01878ebe` 的 `jit:exec` 修法与 `2c9060732a`），工作站自建 Release 装 `bin/camel.exe` sha256 前 16 **`c08b1d4a926fa7ee`**、`Camel v0.2.50 (Build 6b698951eed1_promotion/130_1324_gc97323d5b7)`、`build configuration: Release`；窗口 `load` **38.2 → 19.4 %**。计数取同尖 profile 装（`c97323d5b7 (dirty: 3 file(s))`）。

## 一、`train_gpu.cml`（引擎 `with_grad` + `#gpu` 前向）：两臂都 `EXIT=0`

| 臂 | `read ms` | `scalar ms` | `train ms` | `eval ms` |
|---|---|---|---|---|
| C0 `std::macro std::fvm` | 486.6 | 512.6 | **151.8** | 26.9 |
| C2 `… jit::compile tiles::compile std::fvm` | 406.8 | 486.4 | **437.0** | 133.4 |

- **C2 训练段仍比 C0 慢（151.8 → 437.0 ms，2.88×）**：`batch=100`、`200` 步这个规模撑不住设备放置与每步上载的开销。**页里照实写"更慢"，不写成加速。**
- 计数原文（C2 臂）：`device kernels **3816**`；`kernels per step 0.00`、`transfers per step 0.00 (0 h→d, 0 d→h, max 0 bytes)`、`syncs per step 0.00` —— 这台程序把步数写在 `run_steps` 里而不是被 profile 记的循环，**每步计数为 0 是计数口径，不是"没上设备"**；上设备由 `device kernels 3816` 与算子表里的 `cuda tiles:exec_block / retain_block` 两行证明。

## 二、`train_gpu_lib.cml`（库 `with_grad` + 同一处 `#gpu`）：C2 仍 `EXIT=1`

```
error[RuntimeDiag::HostArrayAccess]: Host operator 'nn:softmax_cross_entropy_labels_grad' cannot access the elements of an array on CUDA device 0.
help: Download the array to the CPU before using its elements in this host operation.
```

- **`jit:exec` 的修法没有覆盖这一条**：判词与撤 A4 那枚装上一字不差 ⇒ **这一格仍按"未取"记**，不编数。`std::macro std::nop` 通过、C0 跑通（`read 702.0 / scalar 491.7 / train 296.5 / eval 27.9`），说明**程序与管线没问题，是梯度段把设备数组交给了 host 算子**。

## 与旧版的差别（旧数保留，标 `superseded`）

| 量 | 撤 A4 装（尖 `b3dfabff9e`、`4256e579f29b8503`） | **本版（尖 `c97323d5b7`、`c08b1d4a926fa7ee`）** |
|---|---|---|
| `train_gpu` C2 `train ms` | 732.1 | **437.0** |
| `train_gpu` C2 `eval ms` | 150.2 | **133.4** |
| `train_gpu` C2 `device kernels` | 3816 | **3816** |
| `train_gpu_lib` C2 | `HostArrayAccess` | **`HostArrayAccess`（同一句）** |

- 两枚装的绝对时间不并排读；**并排只用来显示判词与计数是否变**：计数没变、判词没变。

## 复跑

```
camel --devices 0 benchmarks/rq2/mnist/train_gpu.cml \
  std::macro jit::compile tiles::compile std::profile report=true std::fvm
```

- 环境：`CAMEL_RQ2_STAGE=all`、`STEPS=200`、`BATCH=100`、`LR=0.05`、`DATA=G:\Temp\mnist\data`、`OUT=<fresh dir>`。