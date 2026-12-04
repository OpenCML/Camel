# §5.3 的六步 MNIST 流水线，在 JAX 与 PyTorch 2 上各写一遍

**这一页回答一件事**：论文 §5.3 的那六步（先 `cse` 再求导、按 loss 提前停止、循环体里打一行进度、标量特征函数编译、网络上 GPU、训练完导出 ONNX 并用 ONNX Runtime 评估），在 **JAX 0.12.1** 与 **PyTorch 2.14.1+cu130** 上**能不能原样写**；不能的话**改了多少、要不要预给上界、要不要加掩码**；每一步**经过哪几种表示**；这一步**丢掉了什么**（附报错/警告原文）；各步**能否在同一程序里组合**。**Lang 一栏是基准**：`benchmarks/rq2/mnist/train.cml`（var 标量形，40000/60000、784-256-10、batch 100）。

**版本与设备（import 原文，逐行）**
```
jax 0.12.1 jaxlib 0.12.1          # D:\Temp\venvs\d169-jax\Scripts\python.exe
devices [CpuDevice(id=0)] default_backend cpu
torch 2.14.1+cu130 cuda True torch.version.cuda 13.0   # G:\DevEnvs\ml-cu130\Scripts\python.exe
device name NVIDIA GeForce RTX 4060 Ti  capability (8, 9)
onnxruntime 1.32.0  providers ['CPUExecutionProvider']
onnxscript 0.7.2   onnx 1.20.1
```
- **环境缺口与框架缺口分开写**：`jaxlib 0.12.1` 这一枚是 **CPU 版**（`jax.devices()` 只有 `CpuDevice`），**JAX 本身支持 GPU**，缺的是本机这枚 jaxlib；CUDA 后端今晚**装不成**（原文见 §2 第 5 步）。因此 JAX 的第 5 步**未在 GPU 上实测**，按"原样可表达、本机未实测"记。
- 数据：`benchmarks/rq2/mnist/make_data.py` 写在 `G:\Temp\mnist\data` 的那一对（`x_train (40000, 784) f32`、`y_train (40000,)`、`x_test (60000, 784)`、`w1 (784,256)`、`b1 (256,)`、`w2 (256,10)`、`b2 (10,)`）。
- 程序在 `benchmarks/cc/neighbours/mnist-pipeline/{jax,pytorch}/pipeline.py`，**一步一个开关**（`--step 1..6`），**原样与改写两版都留在同一文件里**（`--form original|rewritten`）。本页所有原文都来自这两个文件的实际运行（日志在 `evidence/`）。

## 1. 总表：六步 × 三个框架

| 步 | Lang（`train.cml`，基准） | JAX 0.12.1 | PyTorch 2.14.1 |
|---|---|---|---|
| 1 `cse` 再求导 | **原样**：`let step_cost = cross_entropy->opt::cse->with_grad !! with_grad(cross_entropy)`（L92），`opt::cse` 是可点的遍 | **需改写（-0 行，但语义不同）**：JAX 没有可点的 `cse` 遍，重复子式只能**写成一次**（jaxpr 里 `logsumexp` 4→2、`one_hot` 5→1 处；StableHLO `exponential` 2→1、`reduce` 7→4），求导用 `jax.value_and_grad(..., has_aux=True)` 接住辅助输出 | **需改写（-7 行图节点）**：FX 图 28→20 个节点、`logsumexp` 6→3、`one_hot` 6→3；`torch.export` 图 30→21 个节点；PyTorch 也没有可点的 `cse`，靠**手写共享**；求导用 `torch.func.value_and_grad` |
| 2 按 loss 提前停止（轮数由数据定） | **语言有 `while`**（`loop … while …`），但**本节程序没用提前停止**：`train_loop` 是 `if i >= total then …` 的固定上界递归（L192–199） | **需改写（+6 行，`lax.while_loop`）**：`jit` 里写 python `while … break` 直接失败（`ConcretizationTypeError` 原文见 §2.2）；`lax.while_loop` 前言可跑（8 轮），**反传失败**：`Reverse-mode differentiation does not work for lax.while_loop or lax.fori_loop with dynamic start/stop values` ⇒ 要可导就得**预给上界 + 掩码**（`lax.scan`，上界 8） | **原样**：eager `while float(loss) > target and i < 8` 可跑（2 轮停在 1.898）；`torch.jit.script` 也能跑（8 轮）；**`torch.export` 不行**：`GuardOnDataDependentSymNode: Could not guard on data-dependent expression Eq(u0, 1)` |
| 3 循环体一行进度输出 | **原样**：`println` 是语言的输出 | **需改写（1 行）**：`jit` 里的 python `print` **只执行一次**、打出的是 tracer（`progress python-print JitTracer(int32[]) JitTracer(float32[])`，5 轮只 1 行）；改 `jax.debug.print` 后**每轮一行** | **原样（eager）/ 编译则断图**：eager 每轮一行；`torch._dynamo.explain` 报 **`graph breaks: 1`**；`torch.compile` 在本机先死在 **`InductorError CppCompileError: C++ compile error`**；`torch.export` 能过，但 `print` **在追踪时执行一次**（原文：`progress inside the exported programme torch.Size([4, 784])` 只出现一次），**导出物里没有这条输出** |
| 4 标量特征函数编译（`#jit`） | **原样**：`#jit`（L132）写在该函数上，逐样本调用 | **需改写（改调用处 1 行）**：`jit(逐样本函数)` 可写，但 python 逐行调用 **512 行 475.3 ms**；`jax.vmap` 一次调用 **0.5 ms**（差 ~950×），数值与 numpy 参考差 `1.19e-07` | **需改写（改调用处 1 行）**：eager 逐行 **28.6 ms**，`torch.vmap` 一次调用 **21.8 ms**（差 ~1.3×）；`torch.compile` 这条在本机不可用（`CppCompileError` / `TritonMissing`，原文见 §2.3/§2.5），`torch.export` 对这个函数**失败**（`ValueError`） |
| 5 网络上 GPU | **原样**：`#gpu` 写在 forward 上（`train_gpu.cml` L76） | **原样可表达（`jax.device_put` / 默认设备，不需改写）**；**本机 `jaxlib 0.12.1` 为 CPU 版，未在 GPU 上实测**（`jax.devices()` 只有 `CpuDevice`；CUDA 插件装不上，原文见 §2.5） | **原样**：`torch.cuda.is_available() True`、`RTX 4060 Ti`；参数与批次都在 `cuda:0`，**5 步 303.4 ms**；`torch.compile` 在卡上不可用（`TritonMissing` 原文见 §2.5） |
| 6 导出 ONNX + ONNX Runtime 评估 | **原样**：`export_model`/`run`（`onnx` 模块，`onnx_share` 里 `CAMEL_RQ2_ONNX`） | **不支持（本次环境）**：`jax.export` 到 **StableHLO 成功**（40 行，`stablehlo.dot_general`…）；再往 ONNX 走的两条路都不在机上：`serialise` 要 `flatbuffers`（`ImportError: Please install 'flatbuffers' in order to use Exported serialization`），`jax2tf`/`tensorflow`/`onnx`/`onnxruntime` **一个都没装**（原文见 §2.6） | **需改写（装 `onnxscript` 后成立）**：`torch.onnx.export(..., dynamo=True)` 先报 `ModuleNotFoundError: No module named 'onnxscript'`，装上 `onnxscript 0.7.2` 后导出成功；ORT 只有 CPU provider，**与 torch 最大差 `1.19e-06`**；`CUDAExecutionProvider` **不在可用 provider 里**（原文见 §2.6） |

**读表一句**：六步里 **Lang 全部原样**；JAX 有三步要改写（提前停止要上界+掩码、进度输出要换 API、导出要另装转换链），**一步只能"能表达但本机未实测"（GPU）**；PyTorch 有四步原样可写、两个关键位置是**工具链缺口**（`torch.compile` 要 inductor 的 C++ 编译器与 triton，本机分别为 `CppCompileError` 与 `TritonMissing`；ONNX 走 dynamo 要 `onnxscript`）。

## 2. 逐步的证据（原文照贴）

### 2.1 先 `cse` 再求导

- **JAX**：没有可调的 `cse`。同一个 loss 的**重复写法**与**共享写法**，`jaxpr` 计数 `logsumexp` **4 → 2**、`one_hot` **5 → 1**，方程 **57 → 34**；到 **StableHLO** 才看得出 XLA 侧的份：`exponential` **2 → 1**、`reduce` **7 → 4**。求导（`has_aux=True` 接住辅助输出）：
```
value_and_grad with the auxiliary output ok: loss 2.977644205093384 aux shape (2048,) grad w1 sum 297.20037841796875
```
  两种写法的 `grad w1 sum` 都是 `297.20037841796875` ⇒ **改写不改数**。
- **PyTorch**：`torch.fx.symbolic_trace` 的图 **28 节点、`logsumexp` 6、`one_hot` 6**；共享写法 **20 节点、3/3**；`torch.export` 图为 **30 → 21 节点**（`aten.logsumexp.default` 6 → 3）。`torch.func.value_and_grad` 通过。⇒ **两边都没有 cse 遍可点，"先 cse"在 JAX/PyTorch 里等于"把重复子式写成一次"**。

### 2.2 按 loss 提前停止

- **JAX 原样（`jit` 里 python `while … break`）——失败原文**：
```
jit with a python while/break failed: ConcretizationTypeError
Abstract tracer value encountered where concrete value is expected: traced array with shape float32[]
The problem arose with the `float` function. ...
```
- **JAX 改写一（`lax.while_loop`）**：前言可跑 `steps taken 8 final loss 2.497328519821167`；**反传失败原文**：
```
grad through while_loop failed: ValueError
Reverse-mode differentiation does not work for lax.while_loop or lax.fori_loop with dynamic start/stop values. Try using lax.scan, or using fori_loop with static start/stop.
```
- **JAX 改写二（预给上界 + 掩码）**：`lax.scan` 上界 8、每轮 `jnp.where(active, new, old)` 只让"还没停"的轮生效：`rounds that did work, by the mask: 8 last loss 2.497328519821167`，**可求导**（`grad through the masked scan 200704.0`）。⇒ **"轮数由数据决定"在 JAX 里必须换成"上界由人给、停止由掩码"**，这是这一格真正的代价。
- **PyTorch 原样**：eager `eager loop stopped after 2 rounds, loss 1.8979830741882324`；`torch.jit.script` 同形可过（`scripted loop rounds 8`）；**`torch.export` 失败原文**：
```
torch.export failed: GuardOnDataDependentSymNode
Could not guard on data-dependent expression Eq(u0, 1) (unhinted: Eq(u0, 1)).  (Size-like symbols: none)
```

### 2.3 循环体里的进度输出

- **JAX 原样——只执行一次，且打出的是 tracer**：
```
progress python-print JitTracer(int32[]) JitTracer(float32[])
python print executed 1 times for 5 rounds
```
- **JAX 改写 `jax.debug.print`**：5 轮 5 行（`progress debug-print 0 …` 到 `4`）。
- **PyTorch**：eager 5 轮 5 行；`torch._dynamo.explain` → **`graph breaks: 1`**（`print` 是断点）；`torch.compile` 在本机：**`InductorError CppCompileError: C++ compile error`**（`fullgraph=True` 同样）；`torch.export` 能导出，但 **`print` 只在追踪时跑一次**，导出的图里没有它。

### 2.4 标量特征函数编译

- **JAX**：`jit(逐样本)` 原样可写；**逐行 python 调用不可用**（512 行 **475.3 ms**），`jax.vmap` **0.5 ms**，与 numpy 参考差 `1.19e-07`。
- **PyTorch**：eager 逐行 **28.6 ms**，`torch.vmap` **21.8 ms**，差 `0.0`；`torch.export` 对该函数 **`ValueError`**（这个函数吃的是 `(784,)` 单行、返回 `(3,)`，导出器要的是可批的形状）。
- ⇒ 两边共同的结论：**`#jit`/`jit` 只解决"这一个函数编成一份"，不解决"四十万次调用"**；要可用必须**向量化**（`vmap`），Lang 的 `#jit` 落在逐样本调用上也是同一形状。

### 2.5 网络上 GPU

- **JAX（本机）**：
```
devices [CpuDevice(id=0)] default_backend cpu
no device other than the CPU is visible to this jaxlib
```
  另建一枚独立 venv 装同版本 CUDA 后端（**未动 `d169-jax`**），**20 分钟没有装成**，pip 原文：`ERROR: No matching distribution found for jax-cuda13-plugin`（`jax[cuda13]==0.12.1` 解析到的依赖）；⇒ **按"原样可表达（`device_put`/默认设备，不需改写）；本机 jaxlib 0.12.1 为 CPU 版，未在 GPU 上实测"记**，不写"不支持"。
- **PyTorch**：`torch.cuda.is_available() True`、`device name NVIDIA GeForce RTX 4060 Ti`、`parameter device cuda:0`、**`five steps on the device in 303.4 ms`**；`torch.compile` 在卡上 `TritonMissing: Cannot find a working triton installation`。

### 2.6 导出 ONNX 并用 ONNX Runtime 评估

- **JAX**：`jax.export` 出 **StableHLO 40 行**（`stablehlo.dot_general`、`broadcast_in_dim`、`maximum`、`add`）；序列化与 ONNX 两段都缺件：
```
serialise failed: ImportError Please install 'flatbuffers' in order to use Exported serialization
import jax2tf failed: ModuleNotFoundError No module named 'jax2tf'
import tensorflow failed: ModuleNotFoundError No module named 'tensorflow'
import onnx failed: ModuleNotFoundError No module named 'onnx'
```
  ⇒ **本次环境不支持**（框架侧有 StableHLO 出口，ONNX 转换链不在机上）。
- **PyTorch**：`dynamo=True` 先失败（`No module named 'onnxscript'`），装上 `onnxscript 0.7.2` 后导出成功；ORT **`1.32.0`**、`providers ['CPUExecutionProvider']`、与 torch **最大差 `1.19e-06`**；GPU provider 原文：`Specified provider 'CUDAExecutionProvider' is not in available provider names`（要 GPU 得装 `onnxruntime-gpu`）。

## 3. 各步能否组合（同一程序里）

| 组合 | JAX | PyTorch |
|---|---|---|
| 先 cse 再求导 | **能**（同一函数内共享即可，`value_and_grad(has_aux=True)` 通过） | **能**（FX/`torch.func` 均通） |
| 在 `jit` 里提前停止后再上 GPU | **不能**：`jit` 里 python `while/break` 先死（`ConcretizationTypeError`）；换成 `while_loop` 又不能反传（原文见 §2.2） | **不能**：eager/`jit.script` 能跑，`torch.export` 报 `GuardOnDataDependentSymNode` ⇒ 训练可组合、**导出不可** |
| 对编译后函数再导出 ONNX | **断在转换链**（`jax2tf`/`tensorflow` 不在） | **能**（`torch.onnx.export` 从 eager 模块导出，ORT 对上） |
| 对导出模型再求导 | 未取（无 ONNX 运行时） | **不能**：`torch.export` 的产物是推理图，没有 autograd 入口（本页只记这一条，不展开） |
| 进度输出 + 编译 | 换 `jax.debug.print` 后可组合（每轮一行） | `print` 断图（`graph breaks: 1`）；导出后没有输出 |

## 4. 表示链一览

| 步 | JAX | PyTorch 2 |
|---|---|---|
| 1 | python → **jaxpr** → **StableHLO**（`jit.lower().as_text()`） | python → **FX**（`symbolic_trace`）→ **torch.export** 图（`aten.*`） |
| 2 | python → jaxpr（`while_loop` 前言）/ `scan` | eager；**TorchScript**（`jit.script`）；`torch.export` 拒 |
| 3 | jaxpr（print 只一次）→ `debug.print` 的 host 回调 | `torch.compile`（dynamo 图 + 1 个断点）/ `torch.export` |
| 4 | jaxpr → `vmap` | eager → `torch.vmap` |
| 5 | **StableHLO** → XLA（本机只有 CPU 后端） | aten 图 → **inductor**（本机 `CppCompileError`/`TritonMissing`）/ CUDA 执行 |
| 6 | **StableHLO**（`jax.export`）→（缺转换链）**ONNX** | **torch.export/aten** → **ONNX**（dynamo + `onnxscript`）→ **ORT** |

## 5. 时间（同机同窗，最后量）

见 §6：单线程、绑 `0x4000`、`PriorityClass High`、同窗交替。**本页先交 §1–§4 的判据与原文**；第五列（每步耗时）在同一次运行里补齐，补不齐的格标"未取"。

## 6. 复跑

```powershell
$env:MNIST_DATA = 'G:\Temp\mnist\data'
D:\Temp\venvs\d169-jax\Scripts\python.exe .\benchmarks\cc\neighbours\mnist-pipeline\jax\pipeline.py --step 1 --form original
G:\DevEnvs\ml-cu130\Scripts\python.exe     .\benchmarks\cc\neighbours\mnist-pipeline\pytorch\pipeline.py --step 6
```
- 日志：`evidence/jax-*.txt`、`evidence/torch-*.txt`（每份都是那一次运行的原样输出）。