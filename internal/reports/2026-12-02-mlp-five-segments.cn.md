# MLP 五段剖析（第一版）：Camel 与 PyTorch 同题同机

**性质**：读数页（未静窗，只认占比、`cpu/wall` 与同窗比值；绝对秒数给区间与最好一次）。四行结论在原文标题下，下文保留原始小节编号。


**四行结论**

1. **这支程序"Camel 比 PyTorch 慢"是写法问题**：`step` 里写 `with_grad(loss)<m>(x)`，梯度图每步重建一次
   （3 步 → 3 次构造，实测）。改成 `let g = with_grad(loss)` + `g<m>(x)` 后，n=64 由 **17.0–27.4 s → 0.38 s**
   （45–70 倍），n=1024 由 **87.2 s → 21.3 s（最好一次）**。改动已提交（§1）。
2. **改完后 n=64 Camel 比 PyTorch 快 2.9 倍**（0.376 s vs 1.108 s，逐跑相接、同分钟）；**n=1024 Camel 比 PyTorch
   慢约 1.4 倍**（最好 21.30 vs 15.29 s）——大档位是**矩阵乘内核本身**的差距（PyTorch 侧 81.3 % 时间在 `aten::mm`，
   Camel 走自家 `gemm_blocked.inl`，`dumpbin` 证明没有任何外部 BLAS）。
3. **五段里矩阵乘内核占大头，分派与图开销不是瓶颈**（PyTorch 实测：矩阵乘 81.3 %、优化器更新 10.5 %、
   其他 4.8 %、分配与拷贝 1.9 %、分派与图 1.5 %；n=64 太小，`torch.profiler` 自身把每步抬 20 倍，改报相位分解）。
   **Camel 侧符号级五段没量到**（B 那条没收住，见 §6）。
4. **并行发生在算子内（gemm 内部），不在算子间**：n=1024 `-t 16` 的 `cpu/wall = 5.47`、加速 2.92×；n=64 把 `-t`
   从 1 加到 16/20，时间不动、`cpu/wall ≈ 1`——每步只有约 48 µs 的活，线程没有东西可重叠。

## 0 身份与命令

| 项 | 值 |
|---|---|
| 机 | 工作站 i7-14700K（20 物理 / 28 逻辑核），Windows 11，**未静窗**（见 §7） |
| Camel | `D:\Temp\ab-window\bins\tip`：Release，`revision=cd0021fd608914b5564bc68a4d53bbc2e7b97a0f`、`dirty=false`、`footprint=8d515d930c24_archive/ssa_var_param_call_rebase_b5c8628522_171_gcd0021fd60`、`builtAt=2026-12-02T02:31:28Z`、`camel.exe` sha256 `3CC45F30984435E72D1ED48AACF72174E38AF0571AE3891E9F227430AE816134` |
| PyTorch | `G:\DevEnvs\Python\Python311\python.exe`，**torch 2.4.1+cpu**，`OMP_NUM_THREADS=1`、`MKL_NUM_THREADS=1`，程序自己打印 `threads=1`（下方每格都写 -t/线程数） |
| 命令 | `camel -t <N> mlp-e-size.cml [std::macro] [std::opt] std::fvm --arg n=<64\|1024>` |
| 旧写法文件 | `D:\Temp\mlp-prof\mlp-e-size.cml`（改动前） |
| 新写法文件 | `D:\Temp\mlp-prof\mlp-e-size-hoist.cml`（= 提交版的关键两行，逐行核对过） |
| 提交 | `4bdef2d3e3` on `lane/cc-eval-readings-mlp-four-seg`（树 `D:\Temp\wt-mlp-prof`，从 `origin/integration@8124dc48b` 起） |
| 计时 | 程序自己的 `time::timed` 括住 8000 步（`train_ns`）；`cpu/wall` = 进程 user+sys ÷ 墙钟 |
| 原始文件 | `D:\Temp\mlp-prof\`：`camel-cells.csv`、`camel-columns.log`、`torch5-n1024.log`、`torch-phase-n64.log`、`torch-phase-n1024.log`、`clean-torch-*.log`、`vv-old.log`、`vv-new.log`、`profile-build.log`、`p*-*.log` |

## 1 写法（决策者 ②）：已改、已提交、已重量

改动只有两处（`benchmarks/cc/paper-data/mlp-e-size.cml`）：

```camel
/// The differentiated loss, built once: `with_grad` builds the graph its call runs, so a call
/// that writes the transform inside itself builds that graph again on every call.
let g = with_grad(loss)

func step(m: Mlp, x: f32[...], rate: float) => (float, Mlp) {
    let vg = g<m>(x)          // 原来是 with_grad(loss)<m>(x)
    return (vg.0, sgd(m, vg.1, rate))
}
```

提交说明写的理由：**每次 step 重建梯度图是写法问题、不是语言要求**（`docs/design-principles-log.cn.md`
"推荐把变换与调用分两步写"），语义不变——两边 `loss_first=1.0`，`loss_last` 与旧写法逐位相同
（n=64 `2.8102520310824275e-14`，n=1024 `3.25396177017212e-17`）。`mlp-e-size.md` 里那张 shakedown 表已在原处标记
**"旧写法下的读数、已失效"**（不重跑，它本来就不作为可引读数）。

## 2 三问（决策者 ③）

### (a) 旧写法下梯度图**每步重做**——是，且这就是旧写法的全部代价

口径：`-vv`（= info 级；Release 把 `CAMEL_LOG_DEBUG/TRACE` 站点编译掉了，所以没有 `rewrite` 行可数——
`vv-old.log`/`vv-new.log` 里 `rewrite` 行数 = 0，如实写），把 `let total = 8000` 临时改成 `3`，数
`constructInPlace begin: name='grad(loss)'` 与 `name='forward*'` 的图体构造行：

| 写法 | 步数 | `grad(loss)` 图体构造 | `forward*` 图体构造 | `train_ns` |
|---|---|---|---|---|
| 旧（`with_grad` 在 `step` 里） | 3 | **3 次** | 7 次 | 4 919 200 |
| 新（`let g = with_grad(loss)`） | 3 | **1 次** | 3 次 | 575 200 |

⇒ 旧写法**每步重建一次**（3 步 3 次，线性），新写法整趟 1 次。同一二进制的代价（n=64，-t 1）：
**16.96 s → 0.376 s**。**不修**：剖析指出的这条已经用写法改掉（见 §1），"同一函数值上的同一变换按函数值缓存"
另记 backlog、冻结前不做。

### (b) `@`/`relu`/`mean`/`sgd` 全原生；`gemm` 走**自家内核**，没有外部 BLAS

```
$ dumpbin /nologo /dependents D:\Temp\ab-window\bins\tip\libs\libcamel.dll
KERNEL32.dll  MSVCP140.dll  MSVCP140_ATOMIC_WAIT.dll  VCRUNTIME140.dll  VCRUNTIME140_1.dll  api-ms-win-crt-*.dll
```
只有内核与 C/C++ 运行时：**无 MKL / OpenBLAS / CBLAS / DNNL / oneDNN**。本次 RelWithDebInfo 配置阶段同一句话：
`-- Could NOT find BLAS (missing: BLAS_LIBRARIES)`、`CAMEL_TENSOR_BLAS: no CBLAS found …; the builtin GEMM is the library path`。
（**后记（12-02 晚，22:1x 更正）**：`CAMEL_TENSOR_BLAS` 这个编译期选项已删，**删除的理由是形态**——它要的是「零编译期依赖、运行时打开」；**不是「它从没生效」**：唯一被量过的那份 Linux 安装不是构建树（`cmake/`、`src/stdlib/tensor/CMakeLists.txt`、`tensor.cmo` 都缺，`lib/*.so` 为空），所以它对 Linux 产物*是否真的编进去*从未有过可信读数，先前据此写的「从未生效」是假结论，已撤。**口径按列分开**：**Windows 那一列**是工作站构建（配置阶段 `-- Could NOT find BLAS (missing: BLAS_LIBRARIES)`、`CAMEL_TENSOR_BLAS: no CBLAS found …; the builtin GEMM is the library path`）⇒ **内置内核**；**Linux 构建机上的 GEMM 后端未经核实**，凡在构建机上量的读数，meta 里 GEMM 后端一律写「未核实」。本页这行读数记的是当时的配置名，与后来的运行时加载无关。）
`@` → `src/stdlib/tensor/kernels/gemm_blocked.inl`（inline）；`relu`/`mean`/`sgd` 都是 `src/stdlib` 内算子。

### (c) 解释层不是瓶颈——不推翻，两条证据

1. 三种执行方式 `nvm`/`fvm`/`jit` 在 n=64 是 17.2/18.1/17.4 s：分派开销差一个量级，时间几乎不变 ⇒ 不在分派层；
   旧写法下那 17 s 的 97 % 是"每步重建梯度图"（(a) 的 16.96 s → 0.376 s）。
2. 改写法后：n=64 是 0.376 s / 8000 步 = **47 µs/步**（其中算术只有约 2 µs ⇒ 剩下的是每步的分派/分配开销，
   不是解释循环）；n=1024 的 21.3 s 与 PyTorch 的 15.3 s 同量级、而 PyTorch 81.3 % 在 `aten::mm`
   ⇒ 大档位的时间在矩阵乘内核。

## 3 五段（新口径），两侧对照

### PyTorch 侧（`torch.profiler`，1 线程，n=1024，300 步窗口）

| 段 | self ms | 占比 |
|---|---|---|
| 矩阵乘内核 | 1322.8 | **81.3 %** |
| 优化器更新 | 170.2 | **10.5 %** |
| 其他 | 78.4 | 4.8 % |
| 分配与拷贝 | 30.7 | 1.9 % |
| 分派与图开销 | 25.0 | 1.5 % |

十大算子（n=1024）：`aten::mm` 77.6 %、`aten::add_` 13.0 %（SGD 更新）、`aten::sum` 1.0 %、`aten::add` 0.9 %、
`aten::threshold_backward` 0.8 %、`MmBackward0` 0.6 %、`aten::clamp_min` 0.4 %、
`autograd::engine::evaluate_function: AddBackward0` 0.4 %、`AccumulateGrad` 0.4 %、`aten::mean` 0.3 %。
（`n=1024` 相位分解：前向 5034 ms / 反向 10936 ms / 更新 14354 ms。）

### n=64 的 `torch.profiler` 五段**不可用**（如实写），用相位分解替代

剖析器把每步从 0.14–0.37 ms 抬到 7.32 ms（同进程对比），小算子全被开销淹没。无剖析器、8000 步、1 线程的
相位分解（同进程内三段）：

| 相位 | 占比 |
|---|---|
| 反向 | **62.5 %** |
| 参数更新 | **26.5 %** |
| 前向 | 11.0 % |

### Camel 侧符号级五段：**没量到**（原因见 §6）

能给的实测替代：n=64 旧→新省下的 **16.6 s** 就是"分派与图开销"里"每步重建梯度图"那一段（占旧写法 97.7 %）；
n=1024 旧 87.2 s→新 21.3 s 的 65.9 s 同理（占旧写法 75.6 %）。剩下 21.3 s 与 PyTorch 的 15.3 s 同量级，
而后者 81.3 % 在矩阵乘内核。

## 4 多线程：并行在**算子内**

| 格（新写法） | n | -t | wall ms | cpu ms | **cpu/wall** | train ms | 加速 |
|---|---|---|---|---|---|---|---|
| fvm | 64 | 1 | 783.4 | — | 0.56–0.98 | 396.2 | — |
| fvm | 64 | 16 | 445.1 | 437.5 | **0.98** | 396.5 | **1.00×** |
| fvm | 64 | 20 | 438.0 | 406.2 | **0.93** | 389.0 | 1.02× |
| fvm | 1024 | 1 | 53 142 | 52 609 | 0.99 | 52 905 | — |
| fvm | 1024 | 16 | 18 255 | 99 922 | **5.47** | 18 109 | **2.92×** |

- n=64：`-t 16/20` 完全不快、`cpu/wall≈1` ⇒ 每步约 48 µs 的活，线程没事可做。
- n=1024：`-t 16` 的 `cpu/wall=5.47`（16 个线程里平均 5.5 个在跑），加速 2.92× ⇒ **多核用在同一个 gemm 内核内部**，
  但内核内部只吃到约 1/3 的线程 ⇒ 这既是"28 池只快 1.12×"那类读数的来源，也是下一步可修的地方。

## 5 两列：`std::macro` / `std::opt`（n=64，-t 1，同窗相接）

| 写法 | 遍 | `train_ms` | 同窗相对 |
|---|---|---|---|
| 旧 | `std::fvm` | **27 436.3** | 1.00× |
| 旧 | `std::macro std::fvm` | **398.6** | **0.0145×（69 倍快）** |
| 旧 | `std::opt std::fvm` | 33 248.1 | 1.21×（**opt 不展开宏，没用**） |
| 旧 | `std::macro std::opt std::fvm` | 428.3 | 0.0156× |
| 新 | `std::fvm` | 396.2 | 1.00× |
| 新 | `std::macro std::fvm` | 389.2 | 0.98×（已展开，宏遍无事可做） |
| 新 | `std::opt std::fvm` | 423.3 | 1.07× |
| 新 | `std::macro std::opt std::fvm` | 452.0 | 1.14× |

⇒ 两条路收敛：源码里写一次变换 ≈ 运行前 `std::macro` 展开，都是约 0.39–0.40 s（旧写法 27.4 s）。

## 6 没量到的格子

| 格 | 状态 | 原因（一条一句） |
|---|---|---|
| **B 那条：Camel 符号级五段（n=64 / n=1024）** | **没量到** | 见下三行 |
| ↳ Release 安装 | 无符号 | `bins\tip` 递归 `*.pdb` = 0；`libcamel.dll` 只导出 1106 个 API 面符号（`GCGraph`/`DraftGraphBuilder`/…），`gemm`/`mm`/`softmax` 一个都没有（内核是 inline 头文件） |
| ↳ 自建 RelWithDebInfo | 构建崩 | `[35/826]` 处 `clang++: error: clang frontend command failed due to signal` → `ninja: build stopped`（配置正常，`-- Could NOT find BLAS` 之后开始编；日志 `profile-build.log`） |
| ↳ 盘上现成 RelWithDebInfo | 跑不了本程序 | 另一条道的 `D:\Temp\bt-cpp-dbg`（`a93e97e8c2 + dirty 5`，11-28）：`error[SemanticDiag::ImportNameNotExported]: Reference 'timed' … not exported by its module` |
| PyTorch n=64 五段 | 没量到 | 剖析器 20× 抬升，分档失真；已用无剖析器相位分解替代（§3） |

## 7 口径：未静窗，逐跑散布很大，本页只认占比与量级

同一份活在本工作站上逐跑能差 1.6–2.5 倍（旧写法 n=64 `fvm` 四次：16.96 / 18.50 / 27.44 / 38.49 s；
n=1024 PyTorch 五次：15.29 / 15.29 / 20.52 / 23.09 / 38.09 s），期间有别的车道的进程在跑。
所以：**§5 的列在同一分钟内相接测得（比值可用）；§4 的 `cpu/wall` 是比值（可用）；§3 的占比是同进程同窗（可用）；
绝对秒数给区间并标注最好一次**。要单点绝对值需要 5× 静窗重测。