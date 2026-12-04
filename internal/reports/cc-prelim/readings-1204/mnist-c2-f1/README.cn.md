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

## 带 `#gpu` 的那支：仍被另一条 `PassEffectContainment` 挡住

`benchmarks/rq2/mnist/train_gpu.cml`（唯一带 `#gpu` 的 MNIST 训练程序）在尖上的同一枚装上：

```
error[RuntimeDiag::PassEffectContainment]: Pass 'std::macro' returned a program whose call site
reaches past the type it declares: node 22 of graph 'train_loop' (a call of 'train_loop') declares pure;
the graph it runs …
```

⇒ **MNIST 的 C2/GPU 格按"未取"记**：F1 修的是另一个节点（`train.cml` 那一处），`train_loop` 这个调用点还没有。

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