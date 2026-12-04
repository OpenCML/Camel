# §5.3 的六步 MNIST 流水线，在 JAX 与 PyTorch 2 上各写一遍

**这一页回答一件事**：论文 §5.3 的那六步（先 `cse` 再求导、按 loss 提前停止、循环体里打一行进度、标量特征函数编译、网络上 GPU、训练完导出 ONNX 并用 ONNX Runtime 评估），在 **JAX 0.12.1** 与 **PyTorch 2.14.1+cu130** 上**能不能原样写**；不能的话**改了多少、要不要预给上界、要不要加掩码**；每一步**经过哪几种表示**；这一步**丢掉了什么**（附报错/警告原文）；各步**能否在同一程序里组合**；**每步耗时**。**Lang 一栏是基准**：`benchmarks/rq2/mnist/train.cml`（var 标量形，40000/60000、784-256-10、batch 100）。

**版本与设备（import 原文，逐行）**
```
jax 0.12.1 jaxlib 0.12.1          # D:\Temp\venvs\d169-jax\Scripts\python.exe
devices [CpuDevice(id=0)] default_backend cpu
torch 2.14.1+cu130 cuda True torch.version.cuda 13.0   # G:\DevEnvs\ml-cu130\Scripts\python.exe
device name NVIDIA GeForce RTX 4060 Ti  capability (8, 9)
onnxruntime 1.32.0  providers ['CPUExecutionProvider']
onnxscript 0.7.2   onnx 1.20.1
```
- **缺口分两类写**：**环境缺口** = 这台机器上缺件（编译器、triton、转换包、CPU 版 jaxlib）；**框架缺口** = 框架自己这一版不支持某种写法（dynamo 不承接动态控制流、JAX 无可点的 `cse` 遍、反向模式不过 `while_loop`）。表格的最后一列就标这个。
- 数据：`benchmarks/rq2/mnist/make_data.py` 写在 `G:\Temp\mnist\data` 的那一对（`x_train (40000,784) f32`、`y_train (40000,)`、`x_test (60000,784)`、`w1 (784,256)`、`b1 (256,)`、`w2 (256,10)`、`b2 (10,)`）。
- 树：`tip_sha` = 定版尖 `478091964eb39bffd6f0dc48d62b2798ec71f906`；Lang 那三支跑在**车道从定版尖自己建的 Release 装**上（`D:\Temp\tip-478091964e\out\latest`，`camel.exe` sha256 `723d5c0415a603a39ea2d6f98f2b5b1a1b4bcca4d4846e602cceb0893489cc51`，`--version` 首行 `Camel v0.2.50 (Build 15c37d686ecd_promotion/131)`），**读数不取自主检出**。`mnist/train.cml` 只作第 1/4/5/6 步的基准；第 2、3 步的基准是 `benchmarks/cc/paper-data/training-residual-chain.cml`。
- 程序在 `benchmarks/cc/neighbours/mnist-pipeline/{jax,pytorch}/pipeline.py`，**一步一个开关**（`--step 0..6`；`0` 是计时），**原样与改写两版同文件**（`--form original|rewritten|fori|vmap`）。本页所有原文来自这两个程序的实际运行，日志在 `evidence/`；计时用 `timing.ps1`。

## 1. 总表：六步 × 三个框架

| 步 | Lang（`train.cml`，基准） | JAX 0.12.1 | PyTorch 2.14.1 | 缺口类型 |
|---|---|---|---|---|
| 1 `cse` 再求导 | **原样**：`let step_cost = cross_entropy->opt::cse->with_grad !! with_grad(cross_entropy)`（L92），`opt::cse` 是可点的遍 | **需改写**：**框架缺口**——JAX 没有可点的 `cse` 遍，重复子式**写成一次**即可（`jaxpr`：`logsumexp` 4→2、`one_hot` 5→1；StableHLO：`exponential` 2→1、`reduce` 7→4）；求导 `jax.value_and_grad(..., has_aux=True)` 通过 | **需改写**：**框架缺口**——PyTorch 也没有 `cse` 遍，靠**手写共享**（FX 28→20 节点、`logsumexp` 6→3、`one_hot` 6→3；`torch.export` 30→21 节点）；`torch.func.value_and_grad` 通过 | 框架（两边都没有 cse 遍可点）；第一次写成 `value_and_grad` 是**我的调用错**，原文 `ImportError: cannot import name 'value_and_grad' from 'torch.func'`，PyTorch 叫 `grad_and_value` |
| 2 按 loss 提前停止 | **原样**（`benchmarks/cc/paper-data/training-residual-chain.cml`）：`loop p = init, l = 1.0, i = 0 while l > 0.05 && i < 50`，`step = loss->opt::cse->with_grad`；**轮数由 loss 轨迹定**：阈值 0.05 跑到上限 `TRAIN steps=50 last_loss=0.49289071912106147`，阈值 0.5 停在前一轮 `TRAIN steps=49 last_loss=0.4979749543761005`（`mnist/train.cml` 是固定 200 步、不按 loss 停，**不能当这一步的依据**） | **需改写**：`jit` 里 python `while/break` → `ConcretizationTypeError`；`lax.while_loop` 前言可跑、**反传**失败（`Reverse-mode differentiation does not work for lax.while_loop…`，**框架缺口**）⇒ 改 `lax.scan` + **预给上界 8 + 掩码**（可导） | **原样（eager / `torch.jit.script`）**；**`torch.export` 不行**（`GuardOnDataDependentSymNode`，**框架缺口**：导出器不接数据决定的循环） | 框架 |
| 3 循环体一行进度 | **原样（每轮都输出）**：这一步的起点程序是 `benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml`——`training-residual-chain.cml` 加循环体内一行 `'progress round={} loss={}'->format<i, l1>->println`，50 行 `progress` 原文；它是本步的**起点程序本身**，不是改写 | **需改写（1 行）**：`jit` 里 python `print` **只执行一次**、打出 `JitTracer(...)`（**框架缺口**：tracing 语义）；改 `jax.debug.print` 后每轮一行 | **原样（eager）**；`torch.compile` 断图 `graph breaks: 1`，且**本机 inductor 缺 C++ 编译器**（`InductorError CppCompileError`，**环境缺口**）；`torch.export` 能过但 `print` 只在追踪时跑一次、导出物里没有它 | 环境（编译）+ 框架（断图/导出丢输出） |
| 4 标量特征函数编译（`#jit`，逐样本循环） | **原样**：`#jit` 写在 `sample_features`（L132–150），体内 `loop j = 0 while j < features` | **原样可编（代价大）**：`jit(逐样本函数)` 的 python 循环**静态界时展开 784 次**：`jaxpr` **4712 行 / 4710 方程**、`add` 1568 处；**界是 tracer 时**直接失败（`TracerBoolConversionError`，**框架缺口**）。**需改写（两种，都属改写）**：`lax.fori_loop` 把体留一份（`jaxpr` **32 行 / 22 方程**，结果相同）、**`vmap` 向量化**整批 | **原样**：`torch.jit.script` 把这个带 `while` 的函数编过（结果与 JAX/参考一致）；`torch.compile` 报 **`Unsupported … Data-dependent branching`**（**框架缺口**：dynamo 不追踪动态控制流），本机另有 inductor 缺编译器（**环境缺口**）；**需改写（向量化）**：`torch.vmap` | 环境 + 框架 |
| 5 网络上 GPU | **原样**：`#gpu` 写在 forward 上（`train_gpu.cml` L76） | **原样可表达（`jax.device_put`/默认设备，不需改写）；本机 `jaxlib 0.12.1` 为 CPU 版，未在 GPU 上实测**（`jax.devices()` 只有 `CpuDevice`；CUDA 插件在本机装不上） | **原样**：`torch.cuda.is_available() True`、`RTX 4060 Ti`、参数与批次在 `cuda:0`、5 步 3.78 ms；`torch.compile` 在卡上 `TritonMissing`（**环境缺口：Windows 上无 Triton**） | 环境（JAX 的 CUDA 插件无 Windows 发行） |
| 6 导出 ONNX + ORT 评估 | **原样**：`export_model`/`run`（`onnx` 模块） | **本次环境不支持**：`jax.export` 到 **StableHLO 成功**（40 行）；**标准转 ONNX 路径是 `jax2tf` → TF SavedModel → `tf2onnx`**，**本机未装、未实测**（`jax2tf`/`tensorflow`/`onnx` 皆 `ModuleNotFoundError`；序列化还缺 `flatbuffers`） | **需改写**：`torch.onnx.export(dynamo=True)` 先缺 `onnxscript`（装上 0.7.2 后通）；ORT 只有 CPU provider，最大差 `1.19e-06`；`CUDAExecutionProvider` 不在可用 provider 里（**环境缺口：要 `onnxruntime-gpu`**） | 环境 |

**读表一句**：**六步里第 3 步对 Lang 也是原样**（起点程序本身带循环体内的那行打印；要改的是 JAX——`jax.debug.print` 换掉 `print`，1 行）；**JAX** 两步是**框架缺口**（无 cse 遍、反传不过 `while_loop`）、两步要**改写**（进度输出换 API、ONNX 要另装转换链）、一步**只能"可表达但本机未实测"**（GPU）、第 4 步**原样可编但代价是展开 784 次**；**PyTorch** 四步原样，卡住的两处一处是**框架**（dynamo/export 不接数据决定的控制流）、一处是**环境**（inductor 缺 C++ 编译器、无 Triton、无 ort-gpu）。

## 2. 逐步的证据（原文照贴）

### 2.1 先 `cse` 再求导

- **JAX**：没有可调的 `cse`（**框架缺口**）。重复写法与共享写法的计数：`logsumexp` **4 → 2**、`one_hot` **5 → 1**、方程 **57 → 34**；StableHLO 里 `exponential` **2 → 1**、`reduce` **7 → 4**（XLA 在 lower 之后才并）。求导：
```
value_and_grad with the auxiliary output ok: loss 2.977644205093384 aux shape (2048,) grad w1 sum 297.20037841796875
```
  两种写法 `grad w1 sum` 都是 `297.20037841796875` ⇒ 改写不改数。
- **PyTorch**：`torch.fx.symbolic_trace` **28 节点、`logsumexp` 6、`one_hot` 6**；共享写法 **20 节点、3/3**；`torch.export` **30 → 21 节点**。`torch.func` 求导：**第一次写成 `value_and_grad` 是我的调用错**（PyTorch 没有这个名），原文
```
torch.func failed: ImportError
cannot import name 'value_and_grad' from 'torch.func' (G:\DevEnvs\ml-cu130\Lib\site-packages\torch\func\__init__.py)
```
  改成 `torch.func.grad_and_value`（**框架本身支持**，只是名字不同）后通过：`loss 2.9776439666748047 grad w1 sum 297.20037841796875`（与 JAX 的 `2.977644205093384` / `297.20037841796875` 同值）。

### 2.2 按 loss 提前停止

- **JAX 原样**（`jit` 里 python `while … break`）失败原文：
```
jit with a python while/break failed: ConcretizationTypeError
Abstract tracer value encountered where concrete value is expected: traced array with shape float32[]
The problem arose with the `float` function. ...
```
- **JAX `lax.while_loop`**：前言 `steps taken 8 final loss 2.497328519821167`；**反传**（框架缺口）原文：
```
grad through while_loop failed: ValueError
Reverse-mode differentiation does not work for lax.while_loop or lax.fori_loop with dynamic start/stop values. Try using lax.scan, or using fori_loop with static start/stop.
```
- **JAX 改写（上界 + 掩码）**：`lax.scan` 上界 8、`jnp.where(active, new, old)` 只让未停的轮生效：`rounds that did work, by the mask: 8`，**可导**（`grad through the masked scan 200704.0`）。
- **PyTorch 原样**：`eager loop stopped after 2 rounds, loss 1.8979830741882324`；`torch.jit.script` → `scripted loop rounds 8`；**`torch.export` 失败**（框架缺口）原文：
```
torch.export failed: GuardOnDataDependentSymNode
Could not guard on data-dependent expression Eq(u0, 1) (unhinted: Eq(u0, 1)).  (Size-like symbols: none)
```

### 2.3 循环体里的进度输出

- **JAX 原样——只执行一次，且是 tracer**：
```
progress python-print JitTracer(int32[]) JitTracer(float32[])
python print executed 1 times for 5 rounds
```
  改 `jax.debug.print`：5 轮 5 行（`progress debug-print 0 …` 到 `4`）。
- **Lang 原样（每轮都输出）**：第 3 步的起点程序就是带那行打印的 `benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml`（`training-residual-chain.cml` + 循环体内 `'progress round={} loss={}'->format<i, l1>->println`），原文最后几行——
```
D:\Temp\tip-478091964e\out\latest\bin\camel.exe benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml std::macro std::opt std::run
progress round=47 loss=0.5031637162094167
progress round=48 loss=0.4979749543761005
progress round=49 loss=0.49289071912106147
TRAIN steps=50 last_loss=0.49289071912106147 w1_sum=9.881271 w2_sum=-1.6690388
EXIT=0
```
  整支 50 行 `progress`（`EXIT=0`），原文在 `evidence/lang-residual-chain-progress.txt`。
- **PyTorch**：eager 5 轮 5 行；`torch._dynamo.explain` → **`graph breaks: 1`**；`torch.compile` → **`InductorError CppCompileError: C++ compile error`**（环境缺口：本机缺可用的 C++ 编译器，`fullgraph=True` 同样）；`torch.export` 能导出，`print` **只在追踪时执行一次**（`progress inside the exported programme torch.Size([4, 784])`），导出图里没有它。

### 2.4 标量特征函数编译（Lang 的 `#jit`）

**"原样"= 把同一个逐元素循环函数直接交给 `jax.jit` / `torch.jit.script`（PyTorch 的 `torch.compile` 同理）**，不换算法、不向量化。

- **JAX 原样**：`jit(逐样本函数)`，体内 python `while j < features`。
  - **界是静态（784）**：tracing 时**展开 784 次** —— `jaxpr lines: 4712`、`equations in jaxpr: 4710`、`adds in jaxpr: 1568`；结果 `[0.4772941470146179, 5.129353046417236, 2.224135160446167]`。
  - **界是 tracer**：失败原文 `jit with a traced loop bound failed: TracerBoolConversionError`（框架缺口：tracing 下不能用 Python 控制流）。
- **JAX 改写一（循环结构）**：`lax.fori_loop` —— `jaxpr lines: 32`、`equations in jaxpr: 22`，**结果与展开版相同**。
- **JAX 改写二（向量化，**属"需改写"**）**：`jax.vmap` 覆盖 512 行 —— 一次调用 **18.4 ms**（原样的逐行 python 调用 **475.3 ms**，差约 26×；对照 numpy 参考差 `1.19e-07`）。
- **PyTorch 原样**：`torch.jit.script` 编过同一个带 `while` 的函数，结果 `[0.4772941470146179, 5.129353046417236, 2.224135160446167]`（与 JAX 同值）。
  - `torch.compile` → **`Unsupported … Data-dependent branching`**：`Detected data-dependent branching (e.g. \`if my_tensor.sum() > 0:\`). Dynamo does not support tracing dynamic control flow.`（**框架缺口**）；本机 inductor 另有 `CppCompileError`（**环境缺口**）。
  - 逐行 eager 调用 512 行 **5252.4 ms**（TorchScript 逐行调用不在这一步的计时里）。
- **PyTorch 改写（向量化，属"需改写"）**：`torch.vmap` 一次调用 **21.8 ms**（eager 逐行 28.6 ms），差 `0.0`。

### 2.5 网络上 GPU

- **JAX（本机）**：
```
devices [CpuDevice(id=0)] default_backend cpu
no device other than the CPU is visible to this jaxlib
```
  另建独立 venv 装同版本 CUDA 后端（**未动 `d169-jax`**），**20 分钟未装成**，pip 原文 **`ERROR: No matching distribution found for jax-cuda13-plugin`**（**环境缺口：该插件在 Windows 上没有发行**）。⇒ **原样可表达（`device_put`/默认设备，不需改写）；本机 `jaxlib 0.12.1` 为 CPU 版，未在 GPU 上实测**。**不写"不支持"**：JAX 支持 GPU，缺的是本机这枚 jaxlib。
- **PyTorch**：`torch.cuda.is_available() True`、`device name NVIDIA GeForce RTX 4060 Ti`、`parameter device cuda:0`、**5 步 3.79 ms**（§5）；`torch.compile` 在卡上 `TritonMissing: Cannot find a working triton installation`（**环境缺口：Windows 上无 Triton**）。

### 2.6 导出 ONNX 并用 ONNX Runtime 评估

- **JAX**：`jax.export` → **StableHLO 40 行**（`stablehlo.dot_general`…）。**标准转 ONNX 的路径**是 **`jax2tf` → TensorFlow SavedModel → `tf2onnx`**，**本机未装、未实测**；缺件原文：
```
serialise failed: ImportError Please install 'flatbuffers' in order to use Exported serialization
import jax2tf failed: ModuleNotFoundError No module named 'jax2tf'
import tensorflow failed: ModuleNotFoundError No module named 'tensorflow'
import onnx failed: ModuleNotFoundError No module named 'onnx'
```
- **PyTorch**：`dynamo=True` 先 `No module named 'onnxscript'`（**环境缺口**），装上 `onnxscript 0.7.2` 后**通**；ORT `1.32.0`、`providers ['CPUExecutionProvider']`、与 torch 最大差 **`1.19e-06`**；GPU provider 原文 `Specified provider 'CUDAExecutionProvider' is not in available provider names`（环境缺口：要 `onnxruntime-gpu`）。

## 3. 各步能否在同一个程序里组合

| 组合 | JAX | PyTorch |
|---|---|---|
| 先 cse 再求导 | **能**（共享子式 + `value_and_grad(has_aux=True)`） | **能**（FX / `torch.func`） |
| `jit` 里提前停止再上 GPU | **不能**：`jit` 里 python `while/break` → `ConcretizationTypeError`；换 `while_loop` 又不能反传（§2.2） | **不能**：eager/`jit.script` 能跑，`torch.export` → `GuardOnDataDependentSymNode` ⇒ 训练可组合、**导出不可** |
| 对编译后函数再导出 ONNX | **断在转换链**（`jax2tf`/`tensorflow`/`tf2onnx` 不在机上；路径本身有） | **能**（`torch.onnx.export` → ONNX → ORT 对上） |
| 对导出模型再求导 | 未取（无 ONNX 运行时） | **不能**：`torch.export` 产物是推理图，没有 autograd 入口 |
| 进度输出 + 编译 | 换 `jax.debug.print` 后可组合（每轮一行） | `print` 断图（`graph breaks: 1`）；导出后无输出 |

## 4. 表示链一览

| 步 | JAX | PyTorch 2 |
|---|---|---|
| 1 | python → **jaxpr** → **StableHLO** | python → **FX** → **torch.export** 图（`aten.*`） |
| 2 | python → jaxpr（`while_loop` 前言 / `scan`） | eager；**TorchScript**；`torch.export` 拒 |
| 3 | jaxpr（print 一次）→ `debug.print` 的 host 回调 | dynamo 图（1 断点）/ `torch.export` |
| 4 | jaxpr（静态界展开 784 次）→ `fori_loop`（1 个体）/ `vmap` | **TorchScript**（编过）/ eager；`torch.compile` 拒（动态分支） |
| 5 | **StableHLO** → XLA（本机只有 CPU 后端） | aten → **inductor**（本机 `CppCompileError`/`TritonMissing`）/ CUDA |
| 6 | **StableHLO**（`jax.export`）→（标准路径 `jax2tf` → TF SavedModel → `tf2onnx`，未实测）→ **ONNX** | **aten/torch.export** → **ONNX**（dynamo + `onnxscript`）→ **ORT** |

## 5. 每步耗时（同机同窗，单线程，绑 `0x4000`，High）

`timing.ps1`：每轮交替跑两边（JAX 进程 → PyTorch 进程），每个形状在进程内重复 5 次取中位；5 轮再取中位。`OMP/OPENBLAS/MKL/NUMEXPR=1`、`XLA_FLAGS=--xla_cpu_multi_thread_eigen=false intra_op_parallelism_threads=1`、`torch.set_num_threads(1)`；子进程 `/affinity 0x4000 /high`。

| 形状 | JAX | PyTorch 2 | 备注 |
|---|---|---|---|
| (1) 一次求导（2048 行） | **33.88 ms** | **13.15 ms** | 同批、同模型 |
| (2) 提前停止的八轮（batch 100） | **5.85 ms** | **7.33 ms** | JAX 是 `scan`（8 轮）；PyTorch 是 eager 八轮（含反传与更新） |
| (3) 五轮进度输出 | **16.41 ms** | **32.40 ms** | PyTorch 的数是**含 print 的 eager 五轮**（打印落控制台，属同一口径） |
| (4) 标量特征，512 行 | **0.35 ms** | **0.47 ms** | 两边都是 `vmap` 版；§2.4 的 18.4 ms 是另一次运行的单次量，含首次编译 |
| (5) 卡上五步 | 未实测（CPU 版 jaxlib） | **3.75 ms** | 同一张 4060 Ti |
| (6) ONNX 导出 / ORT 推理 | 未实测（无转换链） | **365.5 ms / 0.030 ms** | 导出=建图+写文件；推理=4 行 |

- 每轮 `load`：62.1 / 45.9 / 39.6 / 46.3 / 62.6 %（工作站在用，**不是净窗**，数值只作同窗相对比较）。
- Lang 一栏的对应读数在本车道的 `freeze-two-items/` 页（四段：`train` 333.08 ms / `eval` 28.24 ms 等，200 步、默认宽度），**不是同一次绑核运行**，故本表不并排。

## 6. 复跑

```powershell
$env:MNIST_DATA = 'G:\Temp\mnist\data'
D:\Temp\venvs\d169-jax\Scripts\python.exe .\benchmarks\cc\neighbours\mnist-pipeline\jax\pipeline.py --step 1 --form original
G:\DevEnvs\ml-cu130\Scripts\python.exe     .\benchmarks\cc\neighbours\mnist-pipeline\pytorch\pipeline.py --step 6
pwsh -File .\benchmarks\cc\neighbours\mnist-pipeline\timing.ps1 -Rounds 5
```
- 日志：`evidence/*.txt`；计时原始行：`D:\Temp\neighbour-timing\timing.csv`。


