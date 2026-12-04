# D-169 4(a)：MNIST 程序上 Lang 的梯度对 JAX 的最大差

读数时间 2026-12-04 12:54（工作站本机），被测程序 `benchmarks/rq2/mnist/train.cml` 取枝
`lane/rq2-mnist-program` 的尖 `bd83e5f520`（"The four-section training program at MNIST scale,
with its own data generator"）。被测程序**未改一行**：梯度由另写的一个只读驱动取出（见"重现"）。

**归属**：本页的数由**修复车道**（`lane-enter-shape`）先算，**读数车道**（`lane-kinds-oper`）复核后采用；
不是读数车道独立取的数，引用时按这个分工写。同一轮 D-169 的 C1-COST 计时不在此页，由读数车道另取。

## 结论（一句话）

同一输入、同一参数下，Lang 的梯度与 JAX 的梯度**不是逐位相同，差在 float32 的舍入量级**：
全部 203 530 个元素上 `max|Δ| = 5.96e-8`，`‖Δ‖₂/‖g‖₂ = 2.48e-7`，`allclose(atol=1e-6, rtol=1e-6)`
为真；loss 差 `3.2e-8`（Lang 2.526958498042381，JAX 2.526958465576172）。

## 两边的张量

| 张量 | 形状 | numel | max\|Δ\| | ‖Δ‖₂/‖g‖₂ | 不同的元素 |
|---|---|---|---|---|---|
| `w1` | 784×256 | 200 704 | 9.313e-9 | 2.14e-7 | 174 950（87.2%） |
| `b1` | 256 | 256 | 4.657e-9 | 1.52e-7 | 212（82.8%） |
| `w2` | 256×10 | 2 560 | 5.960e-8 | 2.82e-7 | 2 332（91.1%） |
| `b2` | 10 | 10 | 2.980e-8 | 1.61e-7 | 8（80.0%） |
| **合计** | | **203 530** | **5.960e-8** | **2.48e-7** | 177 502（87.2%） |

- **绝对差的基准**：`max|Δ|` 是逐元素 `|g_lang − g_jax|` 的最大值，单位就是梯度的单位；
  与它同量纲的分母是各张量自己的 `max|g_lang|`（`w1` 2.446e-2、`b1` 2.410e-2、`w2` 1.551e-1、
  `b2` 1.950e-1），按这个基准的比是 `3.8e-7 / 1.9e-7 / 3.8e-7 / 1.5e-7`。
- **相对差的基准**：上表 `‖Δ‖₂/‖g‖₂` 用各自的 2-范数；逐元素最大相对差在 `|g|` 近零处自然很大
  （`w1` 最坏 1.4e-1、`w2` 6.8e-3），不是一个稳定的度量，只用来说明"差别不是结构性的"。
- **逐位**：否。四个张量全部 `bitwise=False`；差异全部落在 float32 的舍入位上（`max|Δ| ≤ 1 ULP @ ~0.15`）。

## 输入与参数（两边逐字节相同）

- 数据由 `benchmarks/rq2/mnist/make_data.py` 同一 seed（`20261130`）生成，为比较取了小一档：
  `--train 128 --test 64`（种子、生成器、抽样顺序与论文口径相同，只是样本数小）。
- 输入是程序 `scalar` 段写出的**标准化训练批** `x_std_train.npy`（128×784, f32），标签
  `y_train.npy`（128, f32→int）；参数 `w1 784×256`、`b1 256`、`w2 256×10`、`b2 10`（f32，He 缩放、零偏置）。
- 损失函数两边同形：`relu(x@w1+b1)@w2+b2`，`softmax_cross_entropy(logits, labels)` =
  行内 `-(logit[label] − logsumexp(logits))` 的行均值；Lang 侧是 `nn` 的 C++ 算子（内部按 double 累加，
  张量仍是 f32），JAX 侧是 f32 的稳定 log-sum-exp。

## 环境

| 项 | 值 |
|---|---|
| venv | `D:\Temp\venvs\d169-jax`（工作站本机，独立 venv，未动 `G:\DevEnvs\ml-cu130`；工件不进仓） |
| Python | 3.12.1 |
| jax / jaxlib | **0.12.1 / 0.12.1**（win_amd64 CPU 轮；`jax.devices()` = `[CpuDevice(id=0)]`） |
| numpy / scipy / ml_dtypes / opt_einsum | 2.4.3 / 1.18.1 / 0.7.0 / 3.4.0 |
| Camel 侧 | `D:\Temp\m45-tip\out\latest`，Release，`revision 05e5a36a90`，干净构建（2026-12-03T17:18Z） |
| 窗口 | 12:54:39–12:54:41（墙钟 1.74 s），非计时项，未绑核 |

## 重现

```powershell
# 1. 数据（小一档，同一 seed）
$py = 'D:\Temp\venvs\d169-jax\Scripts\python.exe'
#    见 D:\Temp\d169\make-small-data.py：make_data.generate(seed=20261130, train=128, test=64, out=...)
& $py D:\Temp\d169\make-small-data.py

# 2. 被测程序的 scalar 段，产出标准化训练批（程序未改，只选段）
$env:CAMEL_HOME='D:\Temp\m45-tip\out\latest'
$env:CAMEL_RQ2_DATA='D:\Temp\d169\mnist-data'; $env:CAMEL_RQ2_OUT='D:\Temp\d169\mnist-out'
$env:CAMEL_RQ2_STAGE='scalar'
& "$env:CAMEL_HOME\bin\camel.exe" D:\Projects\Camel-wt\backend-speed\benchmarks\rq2\mnist\train.cml std::fvm

# 3. Lang 侧梯度（只读驱动，镜像 train.cml 的 Net/logits/cross_entropy/step_cost，dump 四个梯度）
$env:D169_DATA='D:\Temp\d169\mnist-data'; $env:D169_OUT='D:\Temp\d169\mnist-out'; $env:D169_GRAD='D:\Temp\d169\grad'
& "$env:CAMEL_HOME\bin\camel.exe" D:\Temp\d169\grad_dump.cml std::fvm     # 打印 D169 loss=2.526958498042381

# 4. JAX 侧同一网络同参数，jax.grad，逐元素比较
& $py D:\Temp\d169\jax_compare2.py
```

驱动与比较脚本在工作站本机 `D:\Temp\d169\`（`grad_dump.cml`、`jax_compare2.py`、`make-small-data.py`），
**不进仓**；它们的做法与 `train.cml` 的同一段逐行对齐（同一 `Net`、同一 `logits`、同一
`softmax_cross_entropy`、同一 `step_cost = cross_entropy->opt::cse->with_grad !! with_grad(cross_entropy)`）。
