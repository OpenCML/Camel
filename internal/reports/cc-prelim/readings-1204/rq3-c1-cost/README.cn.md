# RQ3-C1-COST：三个求导程序的梯度/前向时间比，Lang 库对 JAX

**计时构建取 12/03 的 `05e5a36a90`，不用 12/04 的任何构建**：`rnn_varlen.cml` 在
`--arg mode=1 --arg reps=300` 下，12/04 的三个构建都在第 244 轮 `exit 0xC0000005`，12/03 的三个构建正常
（回归窗口 `(05e5a36a90, 50bea0f16d]`，已报决策者）。本页所有数在同一枚 12/03 构建上取；**12/04 的回归
修好或钉版本之后，本表在尖上重读**。

**被测的三支**：`benchmarks/rq3/autodiff/{rnn_varlen,adaptive_ode,early_stop_train}.cml`，都用
`--arg mode=1`（纯函数 `core` 与 `with_grad(core)` 各调一次、不打印不写盘）。两边的**前向是同一个函数**，
差别只在梯度由谁求：Lang 侧是库的 `with_grad`（`from vjp`），JAX 侧是 `jax.value_and_grad`，两种形态都报
——`eager`（Python 控制流落在具体值上，循环走多少次由数据决定，与 Camel 同形）和 `scan`
（`jit` + `lax.scan`，长度定上界加掩码，编译在计时之外）。

## 读数：每格是 5 个新进程各自的中位，再取这 5 个的中位；方括号是 5 个中位的最小–最大

| 程序 | 侧 | 梯度/前向（中位） | 5 个中位的最小–最大 | 前向 µs（中位） | 梯度 µs（中位） |
|---|---|---|---|---|---|
| `rnn_varlen`（变长 RNN） | **Lang 库** | **14.91** | [14.71, 14.97] | 24.1 | 358.3 |
| | JAX `eager` | 17.30 | [17.14, 17.79] | 859.0 | 15 457.4 |
| | JAX `scan` | 2.39 | [2.32, 2.49] | 25.0 | 61.0 |
| `adaptive_ode`（自适应步长 ODE） | **Lang 库** | **86.27** | [85.82, 95.52] | 6.5 | 565.3 |
| | JAX `eager` | 20.39 | [20.23, 21.14] | 18 496.3 | 384 082.5 |
| | JAX `scan` | 2.79 | [2.40, 3.04] | 11.9 | 36.6 |
| `early_stop_train`（提前停止的训练轮） | **Lang 库** | **8.35** | [8.26, 8.35] | 40.1 | 333.0 |
| | JAX `eager` | 14.12 | [13.93, 14.38] | 1 478.3 | 21 311.7 |
| | JAX `scan` | 1.32 | [1.31, 1.42] | 21.2 | 27.7 |

**读法（三条，缺一条就会读错）**

1. **`eager` 才是同形的对照**：数据决定轮数时用户会写的那份 Python。`scan` 是把长度补成上界再掩码、
   且 `jit` 在计时之外，**它的 1.3–2.8 不是“JAX 的梯度开销”，是“另一种算法”**；不要拿 `scan` 和库的比。
2. **比的是两个中位的比**，不是各轮比的中位再平均，也不是均值；单轮比值是重尾的（JSON 里每进程还有
   IQR 与 p5–p95，本页只用中位与最小–最大）。
3. **`adaptive_ode` 的 86.27 大在小前向**：前向只有 6.5 µs，一次梯度 565.3 µs；同一支上 JAX `eager` 的
   前向是 18.5 ms、梯度 384 ms，比值 20.39。**比值的分母是各自的实现，不是同一个分母**。

## 库这一侧：转置在每一轮里重做（本页读数包含它）

`src/stdlib/vjp.cml:110-113` 的注释说的是另一种情况：`transpose(lin)` 的**走查**按图版本缓存
（"a loop that steps a gradient many times pays for one transposition rather than one per step"）。
**实测不是这样**：`--trace transforms` 数转置相关的行，随步数线性增长——

| `--arg reps` | 转置相关行 | 其中 `TRANSPOSE op` 行 |
|---|---|---|
| 8 | 730 | 56 |
| 16 | 1426 | 112 |
| 32 | 2818 | 224 |

三列合成一条式子：`26 + 88 × 步数`；`TRANSPOSE op` 是 `7 × 步数`。**每步都重做**。所以上表的 Lang 库
梯度时间里**含着每步的转置开销**；**B 合入后本表要重读**（届时这一项若真被缓存，三支的比值会一起降）。

## 装置与环境

| 项 | 值 |
|---|---|
| 计时构建 | `D:\Temp\m45-tip\out\latest`，Release，**rev `05e5a36a90`**（`dirty=false`，2026-12-03T17:18:01Z 建；`Camel v0.2.50 (Build 96d4f16edac7_promotion/130_230_g05e5a36a90)`） |
| JAX | **0.12.1 / jaxlib 0.12.1**（win_amd64 CPU 轮，`jax.devices()` = `[CpuDevice(id=0)]`），numpy 2.4.3，Python 3.12.1 |
| venv | `D:\Temp\venvs\d169-jax`（工作站本机独立 venv，未动 `G:\DevEnvs\ml-cu130`；工件不进仓） |
| 机器 | 工作站，Intel i7-14700K：20 个物理核（8 P + 12 E）、28 个逻辑核 |
| 绑核 | 亲和掩码 **`0x0FFF5555`**（20 个逻辑核：0,2,4,6,8,10,12,14 与 16–27），Camel 与 Python 同掩码 |
| 电源 | **高性能**（`powercfg` 活动方案 = 高性能） |
| 线程 | `--threads 1`（`OMP_NUM_THREADS`、XLA intra-op 都置 1；三支用的是 3 宽张量，Camel 的 `tensor::set_num_threads` 未动） |
| 窗口 | 一轮 = 一次前向 + 一次梯度，交替、各自计时；`--rounds 60 --warmup 10 --processes 5`，每进程丢前 10 轮；整场 **165.8 s** |
| `load` | 起跑前 **40 %**，收尾后三次采样 **51 / 59 / 32 %**（本次读数**不是**安静窗，`prelim-not-quiet`） |

## 与 `READINGS-SPEC` 的 RQ3-C1-COST 对齐

- **口径**：`timing.py` 在**工作站**上跑（构建机 `tangshan88` 不取时间），三案例、Lang 库对 JAX，同机同窗。
- **已知**：库这一侧**每步重做转置**，本读数**包含**它；**B 合入后重读**（本页首段与上节都写了，不另立结论）。
- **没有取的**：峰值内存、设备档（C2 的 GPU 侧）与 `scan` 的编译时间——`timing.py` 不报，本页不猜。

## 重现

```powershell
$install = 'D:\Temp\m45-tip\out\latest'      # rev 05e5a36a90, Release, dirty=false
$py      = 'D:\Temp\venvs\d169-jax\Scripts\python.exe'
$env:CAMEL_HOME = $install
# 绑核 + 高性能电源（本页所记的掩码与方案）
& $py D:\Temp\wt-fig8c2\benchmarks\rq3\autodiff\timing.py `
    --camel "$install\bin\camel.exe" --home $install `
    --rounds 60 --warmup 10 --processes 5 --threads 1 `
    --out D:\Temp\d169\timing-c1.json
```

Camel 侧每轮的实际调用（`timing.py` 内）：`camel <prog>.cml std::fvm --arg mode=1 --arg reps=<rounds>`；
JAX 侧 `jax.value_and_grad` 与同函数无梯度版各调一次，结果 `block_until_ready`。
**本页没有跑 `reps=300`**——那是 12/04 构建崩溃的触发参数（见页首），也是 `lane-witness` 正在修的那件事。

## 限制

- 一轮的 `reps` 取 60（不是 300）：比值与轮数关系不大（`adaptive_ode` 前向 6.5 µs 固定开销占比更高），
  但**绝对时间**只在本页这套参数下可比。
- 每次读数五个新进程；`ratio_median_range` 的宽度就是读数在本机上的可见抖动（最宽的是 `adaptive_ode` 的
  Lang 侧 [85.82, 95.52]）。
- 本页只量**时间比**；两侧算出的数值是否相同是另一条读数（`mnist-grad-vs-jax` 与 `rq3-l6-probes`）。

## 尖上重读（`--rounds 70`，每进程 60 轮入统）

本页首段说过"12/04 的回归修好或钉版本之后，本表在尖上重读"。**这一节就是那次重读**：尖 `fbf7d977b6`（`origin/integration` `9c2d5f35a7` + 一笔文档），装 `Camel v0.2.50 (Build 4e7d1cf07d8b_promotion/130_1228_gfbf7d977b6)`、`build configuration: Release`、`bin/camel.exe` sha256 前 16 **`ac20eca092b56727`**，`--rounds 70 --warmup 10 --processes 5 --threads 1`（**每进程入统 60 轮**），窗口 `load` **27–48 %**。

| 程序 | camel | `jax_eager` | `jax_scan` |
|---|---|---|---|
| `rnn_varlen` | **13.48** [12.90, 13.86] | 14.87 [14.50, 15.37] | 2.17 [1.80, 2.25] |
| `adaptive_ode` | **80.56** [72.22, 82.24] | 18.28 [17.05, 21.24] | 2.30 [2.11, 2.72] |
| `early_stop_train` | **8.05** [8.03, 8.12] | 14.90 [14.13, 15.20] | 1.38 [1.32, 1.38] |

- **三格的相互关系一个都没翻**：camel 在 `rnn_varlen` 上 ≈ `jax_eager`，在 `adaptive_ode` 上是它的 **4.4 倍**（80.56 对 18.28），在 `early_stop_train` 上比它便宜一倍。
- **`adaptive_ode` 那 4.4 倍照旧**：说的是"库这一侧的梯度比前向贵得多"，**不是**"比 JAX 慢 4 倍"，口径不换。
- **与旧页（`f555af72e1`、60 轮请求 / 50 轮入统）对照**：camel 14.91 → 13.48（`rnn_varlen`）、86.27 → 80.56（`adaptive_ode`）、8.35 → 8.05（`early_stop_train`）。**入统轮数不同（50 对 60）且装不同，绝对比值不逐格对拼**，这一栏只判"有没有翻向"。
- **`reps=300` 仍没碰**：那是崩溃参数（第 244 轮 `0xC0000005`），70 轮在崩溃点之下。
- 数据：`c1-cost-tip70.csv`；完整 json（每进程每轮比值、IQR、p5–p95、`forward/gradient_ns_median`、装指纹 `d866350da256…`→本装 `999c0137ea6c`）留在 `D:\Temp\tiles\c1cost\timing-c1-tip.json`，**不入仓**。
