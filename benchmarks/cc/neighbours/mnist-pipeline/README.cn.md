# 邻域对照：论文 §5.3 的六步流水线，JAX 与 PyTorch 2 各写一遍

这份目录是 `internal/reports/cc-prelim/readings-1204/neighbour-pipeline/` 那一页的程序。它不产出
读数以外的结论：每一个开关做的事情就是**把某一步按那边的框架写出来、跑起来、把原文留下**。

## 两个文件

| 文件 | 解释器 | 跑什么 |
|---|---|---|
| `jax/pipeline.py` | `D:\Temp\venvs\d169-jax\Scripts\python.exe`（jax / jaxlib 0.12.1，CPU 版 jaxlib） | 六步，`--step 1..6` |
| `pytorch/pipeline.py` | `G:\DevEnvs\ml-cu130\Scripts\python.exe`（torch 2.14.1+cu130） | 六步，`--step 1..6` |

```
python pipeline.py --step 1 --form original    # Lang 的写法，照那边的框架能写多近写多近
python pipeline.py --step 1 --form rewritten   # 能跑起来的最小改写
```

**两版都留在同一个文件里**：`--form original` 是"按 Lang 的形状先写"，`--form rewritten` 是"改到能跑"。
哪一版跑过，运行输出第一行就写着。改写的**行数、要不要预给上界、要不要加掩码**，都在那一页的表里，
这里只保证程序本身可复跑。

## 数据

`G:\Temp\mnist\data`：`x_train (40000,784) f32`、`y_train (40000,)`、`x_test (60000,784)`、
`w1 (784,256)`、`b1 (256,)`、`w2 (256,10)`、`b2 (10,)`，即
`benchmarks/rq2/mnist/make_data.py` 在论文规模上写出的那一份。用 `MNIST_DATA` 指到别处也可以。

## 六步

1. `cse` 再求导 —— 重复子式写两遍（original）与写成一遍（rewritten）；JAX 打 `jaxpr` 与 `StableHLO`，
   PyTorch 打 `torch.fx` 图与 `torch.export` 图，最后各自求一次导。
2. 按 loss 提前停止 —— `jit`/`export` 里的 python `while … break`（original）与
   `lax.while_loop` / `lax.scan`+掩码（rewritten）；失败原文一律留在输出里。
3. 循环体一行进度 —— python `print`（original）与 `jax.debug.print` / eager 循环（rewritten）；
   PyTorch 侧另跑 `torch._dynamo.explain`。
4. 标量特征函数编译 —— `jit`/eager 逐行调用（original）与 `vmap` 一次调用（rewritten）。
5. 网络上 GPU —— 设备清单、`device_put`/`.to('cuda')`、五步训练的耗时与结果所在设备。
6. 导出 ONNX 并在 ONNX Runtime 里评估 —— `jax.export` 到 StableHLO、`torch.onnx.export`（dynamo 与
   TorchScript 两条路）、ORT 推理与数值对照。

不在这里的东西：论文里的 Lang 程序（`benchmarks/rq2/mnist/train.cml`）本身，以及那一页的读数。