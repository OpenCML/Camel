# W5 读数页（页头：口径 + 缺项登记；读数在窗口里填）

**这一页先把 `CC2027/eval/DESIGN.md` 第六节的口径抄下来**（`D-1130-196`/`D-1130-200` 要求"开工前抄进页头"），
窗口跑完后在同一页补第三、四节的数字。**不改口径**，逐条照抄并注明出处行号。

## 一、口径（照抄 `CC2027/eval/DESIGN.md` §6）

**问题（§6.2）**：一个程序在一个后端上运行，能否通过局部图重写，把每个部分交给最合适的执行方式？这样做是否胜过
整个程序只用一种方式执行？

**程序（§6.3）**：**一个典型的深度学习训练程序，从公开代码移植**，不用线性模型，避开和 ECOOP 图 2 撞型。程序包括
**读数据、标量特征计算、模型训练、评估或推理**四部分。

**配置（§6.3，逐级累加，每级在前一级上多开一种重写）**：

| 配置 | 内容 |
|---|---|
| C0 | `std::fvm`，`#jit` 不起作用 |
| C1 | `std::jit`，带 `#jit` 标记的函数被编译 —— **本轮缺项：等格 4 合入**（§6.8：`#jit` 改由 `jit::compile` 阶段识别、经 `invoke` 落地） |
| C2 | 在 C1 基础上加 `#gpu` |
| C3 | 在 C2 基础上，推理部分转 ONNX 交给 ORT |

`grad` 每一级都有：它是训练程序的功能，不是执行方式，**不进消融**（§6.3 末句）。

**分段（§6.4，五段一根柱子，按部分堆叠）**：**读数据 / 标量计算 / 张量算子 / 评估或推理 / 交接开销**。
读者应看到：每多开一种局部重写，只有它针对的那一段变短。正文另交代两件事：**各配置的结果一致**；**配置之间的源码
差别只有标记或一处阶段调用**（§6.4）。

**呈现（§6.4）**：一张单栏图，每个配置一根柱子，按程序各部分堆叠。

## 二、本轮要跑的三配置与替身程序

| 项 | 取什么 | 状态 |
|---|---|---|
| 替身训练程序 | `benchmarks/mlp/model.cml`（Camel 移植；同目录 `model_torch.py` 是公开代码原文，`benchmarks/README.md` 是出处）：`x[64,784] → Linear(784,256) → ReLU → Linear(256,128) → ReLU → Linear(128,10)`，`run_training` / `run_benchmark` / `export_model`（ONNX）四部分齐 |
| C0 | `std::fvm` | 待跑 |
| C2 | C1 之上加 `#gpu`（`tiles::compile`） | 待跑（**先验 GPU 可用性**，见第三节） |
| C3 | C2 之上推理转 ONNX 交 ORT（`onnx::export` + ORT 执行） | 待跑 |
| C1 | `std::jit` / `jit::compile` | **缺项：等格 4 合入**（不硬凑） |

**输出逐值相同**（§6.4 的判据）：C0 / C2 / C3 的 loss 序列与最终参数**逐值比对**，报告"相同/不同"与逐值 diff。

## 三、待核项（§6.6、§6.7 第 5 条）在这台工作站上的答案

| 待核 | 本机答案 |
|---|---|
| 测量机有没有 GPU | **有**：NVIDIA GeForce RTX 4060 Ti，16 380 MiB，驱动 630.20（`nvidia-smi`）；`Win32_VideoController` 另有一个 `OrayIddDriver`（虚拟显示器，不参与计算） |
| `#gpu` 由哪个阶段识别 | `tiles::compile`（`src/stdlib/tiles.cml` 的 `#gpu` 作用域）；**能否在本机跑起来要 W5 首跑验证**，不满足就记"缺项+原因"，不硬跑 |
| `#jit` 何时编译、编译耗时是否计入启动 | 缺项（C1 未开） |
| 交给 ORT 时数据怎么交接 | 待跑时记录（`onnx::export` 的导出面 + ORT 的输入张量来源） |

## 四、窗口口径（`D-1130-200`，逐条执行）

1. **绑核**：固定逻辑核，**核号进读数**（例如 `0,2,4,6` 四核，`Start-Process` + `ProcessorAffinity`）。
2. **进程高优先级**：`PriorityClass = High`。
3. **电源计划高性能**：`powercfg /s SCHEME_MIN`，跑完恢复原方案并记录原方案 GUID。
4. **窗口独占**：窗口内不跑别的 `camel`/构建；`Get-Process camel` 记 0。
5. **逐轮负载落盘**：每轮写一行（时间戳、`load`、核号、PID），**先跑一次验证 CSV 有一行真数据，再跑全程**（上次空 CSV 的教训）。
6. 每配置 **3 次取中位**，报中位与极差；`spans=1` 的段写 `-`；**不量 GC/分配**（`D-1130-200` 第②条）。
7. 测量树：`D:\Temp\rq2-w5\`（`git worktree add --detach`，量完 `git worktree remove`）；**不碰任何 `rq2*` 别人的树**。
8. **`perf/` 必须点名**（`D-1130-211`）：要量 `test/plans/perf` 就在命令里**显式写这个路径**，不用 `perf` 别名靠默认层选到；
   报告里写明"点了名跑 `test/plans/perf`"。**`test/plans/stress/`（176 条，`gc_soak` 等）只在点名时跑，本轮一律不跑**
   （与 `D-1130-200` "GC 与分配不计入"一致）；快层 5143 → 4874 条是这一轮的分层变化，不是回归。

## 五、第一次跑通（**单次、非窗口**，只证明 C0 能跑、五段拆得出来）

树 `D:\Temp\rq2-w5` = `origin/integration @ 38ac791c52`，`npm run build`（Release，fingerprint `6d33f7c1a431`）。
权重与输入用仓库自带的确定性生成器（`benchmarks/common/weights.py`，`numpy.random.default_rng(1001)`，
**不需要 torch**）：

```
cd benchmarks && python -c "from common.weights import generate, MODELS; print(generate(MODELS['mlp']))"
```

跑法（C0）：

```
CAMEL_PACKAGES=<tree>\benchmarks\common
CAMEL_BENCH_WEIGHTS=<tree>\benchmarks\artifacts\mlp\weights
CAMEL_BENCH_INPUT=<tree>\benchmarks\artifacts\mlp\input.npy
CAMEL_BENCH_OUTPUT=<tree>\benchmarks\artifacts\mlp\out.npy
CAMEL_BENCH_THREADS=1 CAMEL_BENCH_REPS=1 CAMEL_BENCH_WARMUP=2
camel benchmarks\mlp\model.cml "std::profile top=0" std::fvm
```

**一次运行的算子表（C0，`std::fvm`，单次，不可当窗口读数）**——五段的原始证据在这里：

| 段 | 对应算子 | 时间 | 占比 |
|---|---|---|---|
| 读数据 | `tensor:load_npy_f32` ×7 | 2.30 ms | **58.1%** |
| 张量算子 | `tensor:matmul` ×9 (877.6 µs) + `tensor:add` ×9 (100.7 µs) + `tensor:relu` ×6 (79.2 µs) | 1.06 ms | 26.7% |
| 交接/输出 | `tensor:save_npy` ×1 | 486.8 µs | 12.3% |
| 标量 | `env:get_env` 13 + `:str/format` 3 + `:op/*` 约 50 次 | 约 60 µs | 1.5% |
| 推理/评估 | 由 `CAMEL_BENCH latency_ms` 单独报（本次 0.328 ms），不进算子表 | — | — |

`phases` 这次是**四列版**（`spans, total, first, mean after the first`）：`exec:plan` 31 spans、`total` 825.6 µs、
`first` 70.4 µs、**首次之后均值 25.2 µs**；`fvm:bytecode` 1 span 写 `-`（1.80 ms）。
`CAMEL_BENCH compile_ms=0.424`、`warmup_ms=0.806`、`latency_ms=0.328`。

## 五之二、C2 先验（`tiles::compile` 在本机 GPU 上）：**区域认出来了，设备程序 0 个**

量具在 `internal/reports/2026-11-30-w5-rq2-ablation-readings/`：`c0_fvm.cml`（原文副本）、`c2_gpu.cml`（**只多一行
`#gpu`，其余一字未改**）、`c3_ort.cml`（下一段接 ORT）。**`benchmarks/mlp/model.cml` 一个字没动。**

写法要点（试出来的）：`#gpu` 要写在 `with <m: Mlp>` **之前**；写在中间解析器不认（`Unexpected '#'; expected 'func'`）。

```
camel internal/reports/2026-11-30-w5-rq2-ablation-readings/c2_gpu.cml tiles::compile std::fvm   # EXIT=0
```

`tiles::compile` 的放置表：`forward` 整段成了 **gpu-required body 区**（`nodes:22`、`gpu_required:22`、`host:0`），
但 **`gpu`（已编译的设备程序数）是 0** ⇒ **区域被认出、没有生成任何设备程序**，真正跑的还是主机路径。
按负责人的口径：**记"缺项 + 原因"（认得出、编不出）**，不当"GPU 跑过了"。

**输出逐值对照（C0 vs C2，同一份权重、同一输入）**：形状 `(64,10)` `float32`，**逐值完全相同**
（`np.array_equal = True`，`max_abs_diff = 0.0`，`sum` 两次都是 `93.621047973632812`），前 5 个数
`-0.0050723, 0.4727083, -0.1174302, 0.0975306, -0.3032906` 两配置一致。**"加标记不改变结果"这一条成立。**

**"编不出"的分类（10 分钟只读，负责人限定不深挖、不修、不加 fallback）**：属**（乙）有码生成、本构建缺 CUDA 后端**——
设备程序生成器在源码里是齐的（`src/stdlib/tiles/src/codegen.cpp`、`compiler.cpp`、`cuda_backend.cpp`），但这棵树编出的
`camel.exe` **没有编 CUDA 后端**：`src/stdlib/tiles/src/cuda.cpp:29` 是 `#ifdef CAMEL_TILES_CUDA`，未定义时
`available()` 直接 `false`（`src/stdlib/tiles/src/cuda.cpp:897`），报错句是 `src/stdlib/tiles/src/cuda.cpp:895`
的"tiles was built without CUDA Toolkit headers; install CUDA and rebuild"；构建缓存与 `compile_commands.json` 里
都查不到 `CAMEL_TILES_CUDA`（后端路径还写的是 Linux 的 `libnvrtc.so`，`cuda_backend.cpp:103`）。
**本车不修**，留给 `tiles` 车道。**五段仍按主机路径记**，不标"GPU 参与"。

**这台机器能不能做 C2 读数：不能。** 不是本机没 GPU（RTX 4060 Ti、16 380 MiB、驱动 630.20 都在），是
**本构建没有 CUDA 后端**——Windows 侧的库路径还写的是 Linux 的 `libnvrtc.so`（`cuda_backend.cpp:103`）。
所以 W5 的 C2 结论写作"**配置能表达、本构建量不到**"，**不写成"GPU 慢/快"**。

## 五之三、C3 的 ORT 探针：**通了**——"对不上"是我调用写错，不是 `run` 不认动态长度

**先记缺项（下一个人别从零讲起）**：`test/cases` 里 `onnx::model`/`onnx::run` **0 处可抄样板**；`run` 的签名是
`<model: Model<F>> (args: A) => ResultOf<F>!`（`src/stdlib/onnx.cml:117`）；我最初写 **`m->run(xs)`**，得到
`SemanticDiag::NoMatchingFunction`（`(Model<(x: f32[...]) => f32[...] pure>, f32[])` 对不上 `(args: A)`）。

**判定的结果**：**不是 `run` 不认动态长度张量，是我的调用形态写错了**。一手材料在 `internal/backlog.md`
（`D-1127-128`、`D-1127-126` 与 1424/1427 条交回）：CC 示例写的是 `x->onnx::run<model>`，那个 `<model>` 是**位置 with**、
变量名叫 `model`；`run` 的接收者是**实参**，模型走位置 with。改成

```
let ran = xs->run<m>        // 位置 with：接收者是实参，<m> 是模型
```

之后 `EXIT=0`，探针 `D:\Temp\w7-cpp\ort_probe.cml` 打印 `3.0 / 4.0`（`relu([3.0, 4.0])`），本机
`out\latest\lib\onnxruntime.dll` 在场 ⇒ **ORT 在这台机器上可跑**。

**结论**：C3 **不记缺项**；推理段走 `run` 已接进 `c3_ort.cml`（见下），逐值对照结果是**对不上**——照实记。

**给后来人的一句坑**（文档没写清的地方）：`run` 的接收者是**实参**，模型走**位置 with** —— `x->onnx::run<model>`。
从签名 `<model: Model<F>> (args: A)` 反推，会自然地写成 `m->run(xs)`，然后得到 `NoMatchingFunction`。

## 五之四、C3 接进 `c3_ort.cml` 之后：**跑通，但输出与 C0 对不上（1e-6 量级）**

**配置差只有一处**（负责人裁定）：这份程序**只有前向、没有训练循环**，所以"训练留 fvm、只把推理切 ORT"与
"把 `forward` 的执行换成 `run`"是同一件事；多写一行反而破坏"配置之间只差一处阶段调用"这条判据。`c3_ort.cml`
里 `main` 用同一份权重与输入建一次模型，基准步走 `x->run<mod>`，失败路径打印错误而不是吞掉。

**跑通**：`EXIT=0`，`CAMEL_BENCH compile_ms=55.48`、`warmup_ms=98.93`、`latency_ms=46.12`（C0 同口径是
`compile_ms=0.42`、`warmup_ms=0.81`、`latency_ms=0.33`；**这两组不构成"慢"的结论**，只是跟着记录）。

**逐值对照（C0 vs C3，同一份权重、同一输入）**：

| 项 | C0 | C3 |
|---|---|---|
| 形状 / dtype | `(64,10)` / `float32` | `(64,10)` / `float32` |
| 前 5 个数 | `-0.005072303116321564, 0.4727083146572113, -0.11743015050888062, 0.09753061085939407, -0.30329060554504395` | `-0.005071822553873062, 0.4727083146572113, -0.11743071675300598, 0.09753035753965378, -0.30329078435897827` |
| `array_equal` | — | **`False`** |
| `max_abs_diff` | — | **`1.0728836059570312e-06`** |
| `sum` | `93.621047973632812` | `93.621047973632812`（相同） |
| `sum \|x\|` | `229.10403442382812` | `229.10404968261719`（差 `1.5e-05`） |

**判词**：**对不上**——差在 `1e-6` 量级、第 1/3/4/5 个数各差约 `1e-6`，第 2 个数完全相同；`sum` 相同但
`sum |x|` 差 `1.5e-05`。这个量级与 float32 的舍入一致（ONNX 运行时与解释器的矩阵乘累加顺序不同），
**但不因此写成"一致"**：逐值比较的结论是"不同"，其余解释留给判读者。C2 那条（加 `#gpu` 标记）是逐值完全相同，
C3 这条不是——**两条要分开记**。

## 六、窗口跑完后补（两个数必须显式给）

1. **五段占比，不是只有总墙钟**：读数据 / 标量 / 张量 / 推理 / 交接，**每配置每段 3 次的数与中位、极差**，以及
   每段占该配置总时间的**百分比**（堆叠柱要的就是这个）。
2. **"各配置结果一致"的证据**：逐值比较的结论（相同/不同）+ **至少一个程序的逐值对照**——输出张量的前 5 个数
   或校验和（C0 vs C2 vs C3 并排），不能只写"一致"两个字。
3. C0→C2→C3 各段怎么变：哪一段吃掉时间、有没有"加了 GPU 反而慢"的段。
4. 缺项登记复核（C1 等格 4；`#gpu`/ORT 若不可用则写"缺项+原因"，**不硬跑**）。
5. 每张表的脚注带工具链：`clang++ 22.1.0-rc3 (x86_64-pc-windows-msvc)`（W5 的 C++ 侧用同一条口径）。
## 七、这一次窗口：C0 与 C3 各 3 次（**判定：非独占 ⇒ 只作配对比值，绝对值不可比**）

**只放两档**：C0 与 C3。C2 不进时间表（它在本构建上"认得出、编不出"，见 §五之二）；C1 仍是"缺项：等格 4"。

**四设置（本次实际执行并留档）**：绑核 `0,2,4,6`；`PriorityClass = High`；电源计划切高性能（`SCHEME_MIN`），
原方案 GUID `8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c`，跑完已恢复；开跑时 `Get-Process camel` = **0**。
**但机器不是独占的**：逐轮 `load_before/load_after` 为 `35/40`、`37/57`、`33/7`、`14/5`、`7/3`、`7/12`
⇒ 前两轮有别的负载在跑。按口径，**这几格一律标"非窗口 · 配对比值"**，绝对值不写成可比。

**逐轮原始（`window.csv`，一行一轮，含负载）**

| 轮 | 配置 | rep | wall_ms | load_before | load_after | compile_ms | warmup_ms | latency_ms |
|---|---|---|---|---|---|---|---|---|
| 1 | C0 | 1 | 85 | 35 | 40 | 0.562 | 3.830 | 0.432 |
| 2 | C3 | 1 | 307 | 37 | 57 | 53.113 | 100.870 | 57.762 |
| 3 | C0 | 2 | 63 | 33 | 7 | 0.361 | 2.033 | 0.299 |
| 4 | C3 | 2 | 288 | 14 | 5 | 56.699 | 102.886 | 49.129 |
| 5 | C0 | 3 | 66 | 7 | 3 | 0.406 | 2.547 | 0.340 |
| 6 | C3 | 3 | 299 | 7 | 12 | 59.290 | 116.467 | 45.820 |

**中位（3 次）**：C0 `wall 66 ms`、`compile 0.406`、`warmup 2.547`、`latency 0.340 ms`；
C3 `wall 299 ms`、`compile 56.699`、`warmup 102.886`、`latency 49.129 ms`。

**`latency_ms` 的口径必须说清**：C3 的 49.129 ms **含 ORT 会话/模型加载**（同一进程里 `compile_ms=56.7`、
`warmup_ms=102.9` 也在），C0 的 0.340 ms **不含**。⇒ **两个数不同口径，不并排比大小**；要直比只能取
"warmup 之后的稳态"，而这一步还没做。

**C3 的表里带这一句**：与 C0 的输出**差 `1e-6` 量级（float32），`sum` 相同，`array_equal = False`**；
**不写成"逐值相同"**。`1e-6` 与 float32 舍入一致**只是量级观察，不是结论**；容差判据由决策者定。

**还没做完的一半（照实记）**：五段的逐段拆分**没能出数**——解析脚本把 µs 与 ms 混在一列（`c0-1` 的 `add`
取到 `122.20` 而 `load_npy` 取到 `15.72`，单位不同），**这张表不出**。原始 6 份 profile 都在
`D:\Temp\rq2-w5\window\raw\`，下一轮按"带单位的正则"重解即可，不用重跑。

**一句**：这一轮能给的只有 **C0 vs C3 的配对趋势（wall 66 → 299 ms）与各自口径**，**给不出"哪一段占比最大"**；
那个数要等五段重解。
