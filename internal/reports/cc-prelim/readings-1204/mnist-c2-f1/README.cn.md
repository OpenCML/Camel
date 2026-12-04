# MNIST 的 C2 臂：`train.cml` 没有 `#gpu`，所以 C2 臂整支在 host

**一句话**：F1 修好后 `train.cml` 的 `std::macro` 过了（EXIT 0），四档都能跑；但 **`train.cml` 里一个 `#gpu` 标记都没有**（`git grep '^#gpu' benchmarks/rq2/mnist/train.cml` = 0 行），所以它的 **C2 臂（`std::macro jit::compile tiles::compile std::fvm --devices 0`）在设备上什么都没做**：`device kernels 0`、`kernels per step 0.00`、`transfers per step 0.00 (0 host->device, 0 device->host)`、`syncs per step 0.00`，算子表里 **没有一行 `cuda`**（`tensor:matmul 2008 calls` 全在 `cpu`）。**这就是"未标 `#gpu` 的代码不再发设备"在 C2 臂上的样子——不是"少了几个 kernel"，是这支程序没有可发的东西。**

## 四档同一份程序（Release 装、5 次中位）

`CAMEL_RQ2_STAGE=all`、`steps=200 batch=100 lr=0.05`、`G:\Temp\mnist\data`、`load` 27–48 %：

| 臂 | `read ms` | `scalar ms` | `features_ms` | `train ms` | `eval ms` | 设备计数（profile 装） |
|---|---|---|---|---|---|---|
| C0 `std::macro std::fvm` | 448.7 | 579.7 | 208.5 | 325.8 | 32.0 | `device kernels 0`、`transfers/step 0`、`syncs/step 0` |
| C1 `… jit::compile std::fvm` | 403.1 | 583.3 | 213.2 | 321.0 | 31.6 | 同上（这一档不是 GPU 档） |
| Rjit `std::macro std::jit` | 383.7 | 555.1 | 197.5 | 325.2 | 29.0 | 同上 |
| **C2 `… tiles::compile std::fvm --devices 0`** | **349.2** | **523.6** | 194.8 | 299.5 | 31.4 | **`device kernels 0` / `transfers per step 0.00 (0 h→d, 0 d→h, max 0 bytes)` / `syncs per step 0.00 (max 0)`** |

- 四档算出的数完全相同：`loss_first=2.5254541135158117`、`loss_last=1.5533243668060592`、`eval loss=1.6397361383201847`、`logits_sum=67917.35`。
- **C2 在这支程序上最快（349.2 ms）不代表"GPU 快"**：它什么设备活都没干，和 C0 的差别只在 `tiles::compile` 这一趟本身的安排。**页里不把它写成 C2 的 GPU 读数。**

## 现尖（`b3dfabff9e`、A4 已摘）四档复读

同一支 `train.cml`、同参数、Release 自建装 `4256e579f29b8503`、`load` 19–21 %、各 5 次中位（**四档 5/5 都 `EXIT=0`**）：

| 臂 | `read ms` | `scalar ms` | `features_ms` | `train ms` | `eval ms` |
|---|---|---|---|---|---|
| C0 | 392.4 | **518.0** | 188.9 | 304.0 | 28.6 |
| C1 | 369.1 | 543.6 | 210.0 | 305.0 | 29.4 |
| Rjit | 377.4 | 526.3 | 182.2 | 307.6 | 29.7 |
| C2 | 416.6 | 548.1 | 213.7 | 319.4 | 30.4 |

- 与上一枚（F1 刚修好那版 `ac20eca092b56727`）比，**四档的相对次序没变**：C2 仍在 `tiles::compile` 那一趟上有自己的一点开销，**设备计数仍是 0/0/0**（C2 在全 host 的 `train.cml` 上不可能有设备活）。
- **C1 的标量段仍不比 C0 便宜**（543.6 对 518.0）：与图 10 那页同一结论。

## 带 `#gpu` 的那支（`train_gpu.cml`）：A4 摘出后已能读，见下一节

## 装与窗口

- 装：`Camel v0.2.50 (Build 4e7d1cf07d8b_promotion/130_1228_gfbf7d977b6)`（尖 `fbf7d977b6` = `9c2d5f35a7` + 一笔文档），**`build configuration: Release`**，`bin/camel.exe` sha256 前 16 **`ac20eca092b56727`**。
- 计数那台：同尖 `npm run profile` 产物（`RelWithDebInfo`），只用来看 `device kernels/transfers/syncs` 与算子表，**时间不取它**。
- 窗口：工作站，`load` **27–48 %**；`steps=200 batch=100`，数据 `G:\Temp\mnist\data`（8 万张，`train=40000 test=60000 features=784 classes=10`）。
- 数据：`mnist-four-arms-runs.csv`（20 行原值）、`mnist-four-arms-medians.csv`（4 行中位）。

## 复现

```
camel --devices 0 benchmarks/rq2/mnist/train.cml \
  std::macro jit::compile tiles::compile std::profile report=true opstats=true std::fvm
```

- 环境同上；`CAMEL_RQ2_OUT` 指向的目录**要先建**，否则 `save_npy` 报 `cannot open file for writing`。

## 补读（A4 revert 之后、尖 `b3dfabff9e`）：带 `#gpu` 的那支 C2 臂取到了

- **`train_gpu.cml` 现在过 `std::macro`**（`EXIT=0`，只剩两条 `TagHasNoReader` 警告），C2 臂 `--devices 0` 跑通：`device kernels **3816**`、`cuda tiles:exec_block 604 calls / 582.28 ms`、`cuda tiles:retain_block 2004 calls / 432.65 ms`；放置 `logits` `gpu-required`（15 节点）、`TILES_RESIDENCY {"blocks":{"device":13,"host":0},"body":"device","graph":"logits"}`、`logits.fwd` 16 块、`logits.pb` 20 块。
- 墙钟（Release、单次、`steps=200 batch=100`）：C0 `read 425.8 / scalar 548.3 / train 164.2 / eval 33.1`；C2 `read 492.6 / scalar 615.5 / **train 732.1** / eval 150.2` —— **C2 的训练段反而慢（164→732 ms）**：batch 100、200 步的规模撑不住设备放置的开销，页里照实写，不写成加速。
- `TILES_PLACEMENT_FALLBACK` 里有 `split_of_jvp_of_logits_backward` 的 `tensor:matmul_stated` 与 `rulesets.transpose::spread_over<f32>` 的 `tensor:full` 因 `runtime_shape_dependency` 判到 host——**照实留在页里，不当缺陷**。
- 装：`Camel v0.2.50 (Build e55d9aaa8dc2_promotion/130_1256_g0e89a0c5d4)`、`bin/camel.exe` 前 16 **`4256e579f29b8503`**、`build configuration: Release`；计数取同尖 `npm run profile` 那枚（`0e89a0c5d4 (dirty: 2 file(s))`）。

## `train_gpu_lib.cml`（`train.cml` 的库形 + 同一处 `#gpu`）：C2 臂未取，判词在下面

- 这支按 `train.cml` + `train_gpu.cml` 同一处前向 `#gpu` 写进 `benchmarks/rq2/mnist/`（**只加这一支，`train.cml` 未动**）；`std::macro std::nop` **`EXIT=0`**，C0 跑通（`read / 447.2 · scalar / 636.9 · train / 367.3 · eval / 28.3`）。
- **C2 臂 `EXIT=1`**：

```
error[RuntimeDiag::HostArrayAccess]: Host operator 'nn:softmax_cross_entropy_labels_grad' cannot access the elements of an array on CUDA device 0.
help: Download the array to the CPU before using its elements in this host operation.
```

⇒ **库形（`vjp` 的 `with_grad`）+ `#gpu` 前向**这条路，梯度段把设备上的数组交给了 host 算子，**C2 三行时间与 kernels/syncs 未取**。这一格按"未取"写，判词照贴——**不给它编数**。

## 结果表（三条一句话）

- `train.cml`（无 `#gpu`）：C2 全 host，`0/0/0`，**不是 GPU 读数**。
- `train_gpu.cml`（引擎 `with_grad`）：C2 真上设备（3816 kernels），**训练段 164→732 ms 更慢**。
- `train_gpu_lib.cml`（库 `with_grad`）：C2 **被 `HostArrayAccess` 拒**，未取。