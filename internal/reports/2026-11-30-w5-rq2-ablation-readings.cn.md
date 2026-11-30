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
`sum |x|` 差 `1.5e-05`。**差异最大 `1.07e-6`，与 float32 累加顺序差异的量级相当（仅量级观察，不是等价结论）**，
但不因此写成"一致"：逐值比较的结论是"不同"，其余解释留给判读者。C2 那条（加 `#gpu` 标记）是逐值完全相同，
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
**C3 的表里带这一句**：与 C0 的输出**差 `1e-6` 量级（float32），`sum` 相同，`array_equal = False`**；
**不写成"逐值相同"**。`1e-6` 与 float32 累加顺序差异**量级相当（仅量级观察，不是等价结论）**；容差判据由决策者定。
**还没做完的一半（照实记）**：五段的逐段拆分**没能出数**——解析脚本把 µs 与 ms 混在一列（`c0-1` 的 `add`
取到 `122.20` 而 `load_npy` 取到 `15.72`，单位不同），**这张表不出**。原始 6 份 profile 都在
`D:\Temp\rq2-w5\window\raw\`，下一轮按"带单位的正则"重解即可，不用重跑。

**一句**：这一轮能给的只有 **C0 vs C3 的配对趋势（wall 66 → 299 ms）与各自口径**，**给不出"哪一段占比最大"**；
那个数要等五段重解。
## 八、五段重解（不重跑）：C0 五段齐；C3 的时间落进"推理"与"建模型"两处

**先自检再算**：解析器先拿一行已知真值对表——`tensor:load_npy_f32 7 2.30 ms` 必须读成 `2300.0 µs`，
自检通过才开始聚合（上次 CSV 写坏的教训）。6 份 profile 全部按**带单位**的正则读，`µs/ms/s` 统一换成 µs。
（读法：`python D:\Temp\w5-segments.py`；原始文件 `D:\Temp\rq2-w5\window\raw\`。）

**C0（3 次中位）**

| 段 | 中位（µs） | 占比 | 三次原始（µs） |
|---|---|---|---|
| **读数据** `tensor:load_npy_f32` | **1 860.0** | **52.4%** | 15 720 / 1 590 / 1 860 |
| 张量算子 `matmul`+`add`+`relu` | 1 069.8 | 30.1% | 1 394.9 / 1 005.9 / 1 069.8 |
| 交接 `tensor:save_npy` | 565.3 | 15.9% | 1 020.0 / 302.8 / 565.3 |
| 标量 `env:get_env`+`str/format` | 57.3 | 1.6% | 64.9 / 45.1 / 57.3 |
| 推理/评估 | 由 `latency_ms` 单独报（见下） | — | — |
| 五段合计 | 3 552.4 | — | — |

第一轮读数据 `15 720 µs` 是冷启动的离群值，中位取 1 860 µs 把它排掉了（三列都留着，不藏）。

**C3（3 次中位）**

| 段 | 中位（µs） | 占比 | 三次原始（µs） |
|---|---|---|---|
| **推理（运行时）** `onnx:run` | **157 040.0** | **67.0%** | 157 040 / 150 600 / 160 320 |
| 建模型/导出 `onnx:model`（交接段） | 74 701.8 | 31.9% | 79 077.4 / 74 701.8 / 72 659.8 |
| 读数据 `load_npy_f32` | 2 140.0 | 0.9% | 2 140 / 2 000 / 2 260 |
| 交接 `save_npy` | 331.9 | 0.1% | 370.3 / 309.3 / 331.9 |
| 张量算子 | **0**（在 ORT 内部，不进算子表） | — | — |
| 五段合计 | 234 213.7 | — | — |

**哪段占比最大 + C0/C3 同段比值**：**C0 是"读数据"（52.4%），C3 是"推理"（67.0%）**；同段比值——
读数据 C3/C0 = 2 140/1 860 = **×1.15**，交接（不含建模型）= 331.9/565.3 = **×0.59**，
张量算子 C3 表内为 0（都进了 ORT，不可按段比）。**"推理"这一段的 157 ms 含每次调用的 ORT 开销，不是纯算力。**

## 九、可直比的那一列：warmup 之后连做 20 次的稳态（**非窗口**）

C3 的 `latency_ms` 含会话/模型加载，**不是"单次推理的代价"**。所以另测：`CAMEL_BENCH_REPS=20`
（预热 2 次之后连做 20 次，取每次耗时），C0 与 C3 各跑 5 轮，**同样是在非窗口条件下**：

| 配置 | 5 轮（ms） | 中位 | 极差 |
|---|---|---|---|
| C0 | 0.290 / 0.300 / 0.290 / 0.300 / 0.300 | **0.298** | 0.287–0.302 |
| C3 | 43.22 / 42.58 / 42.37 / 56.32 / 43.83 | **43.216** | 42.37–56.32 |

逐轮负载（`load_before/after`）：C0 `18/16、15/8、17/18、17/13、29/23`；C3 `28/11、7/13、7/9、48/9、23/11`
（C3 第 4 轮 `56.32` 正撞上 `load 48`，极差因此宽）。

**这一列才是可直比的**：C0 `0.298 ms`、C3 `43.216 ms`（**×145**），但**两个数都只标"非窗口"**，
且 C3 是"每次调用都要过一遍 ORT 的会话"，**不是**"ORT 算得慢"的证据。**`49.129 ms` 不等于单次推理成本**——那句话留在 §七。
## 十、判据落地（`D-1130-224②` + 本轮裁定）：**"相同"分两栏，"逐位"与"在判据内"**

**两栏分开写**（表头带判据原文，混写就是错）：

| 栏 | 判据原文 | 本次读数 | 判 |
|---|---|---|---|
| **逐位相同** | 同一套算子实现、只换调度 ⇒ 逐位相同（`array_equal = True`） | **C0 vs C2**：`max_abs_diff = 0.0`、`array_equal = True` | **过** |
| **在判据内相同** | 换了浮点算子实现 ⇒ ① **绝对** `max|a−b| ≤ 2e-6` **且** ② **尺度相对** `max|a−b| / max|a| ≤ 1e-5` | **C0 vs C3**：① `1.07288e-06` ✓ ② `6.741e-07` ✓ | **过** |

**C0 vs C3 的三个数（640 元素，输出尺度 `max|a| = 1.591`）**

| 量 | 数 | 与判据的关系 |
|---|---|---|
| 最大绝对误差 `max|a−b|` | **`1.0728836059570312e-06`** | 判据 ① `≤ 2e-6` ⇒ **过** |
| 尺度相对 `max|a−b| / max|a|` | **`6.741e-07`** | 判据 ② `≤ 1e-5` ⇒ **过** |
| 折成 ulp（尺度 1.6 处 `spacing = 1.192e-07`） | 约 **9 ulp** | — |
| L2 相对 `‖a−b‖₂/‖a‖₂` | `6.940e-07` | 参考 |
| **逐元素相对（补充列）** | **`1.374e-03`**（22 个元素 > 1e-5） | **不作为通过判据**，见下 |

**逐元素相对为什么只作补充列**：它在小量级元素上会放大。本次最坏元素 `a = -1.95209e-04`、`d = 2.68e-07`
⇒ 相对 `1.374e-03`；这样的元素比输出尺度小四个数量级，同一个绝对误差落在它身上就成了千分之几。
**这不是 C3 算错，是尺度效应**；把近 0 兜底阈值提到 `1e-3` 仍剩 21 个元素超 `1e-5`，所以这条判据过不了——如实报。

**诚实的冲突说明（这条不能省）**：**按"逐元素相对 ≤ 1e-5"字面判，本次 C3 不通过（`1.374e-03`）；决策者同时判定
"本次 C3 判为相同"，故落地判据取"绝对 ≤ 2e-6 且尺度相对 ≤ 1e-5"，两档数字都列在上表里。** 判据的来由写在这里，
不藏在脚注里。

**图注（配那张堆叠柱）**：C3 的**张量算子段在算子表里是 0，不是"张量白拿"**——整段张量计算进了 ONNX 运行时，
记在 `onnx:run` 那一段（157 040 µs，占 C3 的 67.0%）；C0 的同一批算子在表里看得见（1 069.8 µs，30.1%）。
## 十一、更正（作废 §五之二 的两条判词）：C2 **能跑、能量**，缺的是 `--devices 0`

**作废的旧判词**（原文保留不改，见 §五之二）：~~"`tiles::compile` 认得出、编不出（本构建无 CUDA 后端）"~~、
~~"这台机器能不能做 C2 读数：不能"~~、~~"W5 的 C2 结论写作'配置能表达、本构建量不到'"~~。**三条全部作废**，
原因是我的三处读错，逐条更正：

| 我原来怎么读 | 实际是什么 |
|---|---|
| "本构建没编 CUDA 后端"（依据 `cuda.cpp:29` 的 `#ifdef`、`available()` 返回 false） | **定义了的**：`build/CMakeFiles/impl-Release.ninja` 里 **79 个目标**带 `-DCAMEL_TILES_CUDA=1 -DCAMEL_TILES_CUDA_BIN="G:/DevEnvs/CUDA/CUDA Dev/126/bin"`；构建日志 `-- tiles: CUDA 12.6.85 headers` |
| "Windows 侧库路径还写着 Linux 的 `libnvrtc.so`" | `cuda_backend.cpp:84-100` 的 `_WIN32` 分支就是**通配 `CUDA_PATH\bin` 下的 `nvrtc64_*.dll`**（不硬写版本号）；`libnvrtc.so` 在 `#else`（`:101-104`）。**我把 `#else` 当成了 Windows 路径** |
| "`gpu` = 0 ⇒ 没生成设备程序" | 放置表的 `gpu` 是**该阶段的计数**，设备程序在执行时才生成。**"跑在设备上"要看 `TILES_RESIDENCY` 的 `blocks.device`** |

**正确读法**：`camel --devices 0 <case> tiles::compile std::fvm`（**写序号，不是 `cuda`**；写 `--devices cuda`
会报 `'cuda' is not a device`）。**不写 `--devices` 时回落主机路径**，程序照常算完、结果相同——所以缺这个开关
不会报错，只会悄悄走主机：这就是我上一轮误判"量不到"的全部原因。

**C2 重量（3 次，`--devices 0`，非窗口：逐轮 `load` 见下）**

| rep | wall_ms | load 前/后 | compile_ms | warmup_ms | latency_ms | `forward` 的 `blocks.device` |
|---|---|---|---|---|---|---|
| 1 | 109 | 23/23 | 0.39 | 0.74 | 0.31 | **20** |
| 2 | 102 | 32/16 | 0.38 | 0.71 | 0.29 | **20** |
| 3 | 107 | 23/34 | 0.42 | 0.80 | 0.32 | **20** |

**`TILES_RESIDENCY` 原文**：`{"blocks":{"device":20,"host":0},"body":"device",...,"graph":"forward"}` ⇒ **20 个块全在设备上、主机 0 块**。
（四设置同 §七：绑核 `0,2,4,6`、`PriorityClass=High`、高性能计划、窗口内无别的 `camel`；**但机器不独占**，故仍是"非窗口 · 配对比值"。）

**C2 vs C0：走"逐位相同"栏**（与 C3 的"在判据内相同"分开）

| 对照 | 判据 | 读数 | 判 |
|---|---|---|---|
| **C0 vs C2** | 只换调度、同一套浮点算子实现 ⇒ **逐位相同** | 3 次全部 `array_equal = True`、`max_abs_diff = 0`；前 5 数 `-0.005072303, 0.472708315, -0.117430151, 0.097530611, -0.303290606` 三次一致 | **过** |
| C0 vs C3 | 换实现 ⇒ 绝对 ≤2e-6 且尺度相对 ≤1e-5 | 见 §十 | 过 |

**结论段更正（不是只标一句作废）**：W5 从"C0 可跑、C2 量不到、C3 可跑"改为——**C0 / C2 / C3 三档都可量**：
C0 与 C2 **逐位相同**，C3 与 C0 **在判据内相同**；C1 仍是"缺项：等格 4"。C2 的 `latency_ms`
（0.29–0.32 ms）与 C0（0.298 ms 中位）**同口径可比**，因为 C2 走的是 `tiles::compile` 之后的主机/设备混合执行，
`compile_ms`/`warmup_ms` 与 C0 同量级（0.38–0.42 / 0.71–0.80 ms）。
### 十一之二、`--devices` 的三条补充读数（C2 真在设备上的机械证据）

**① `blocks.device = 20` 是恒值，不是"最多 20"。** `--devices 0` 独立跑两次，各存一份 `TILES_RESIDENCY` **全文**
（`D:\Temp\rq2-w5\window\resid_dev0-6962.txt`、`resid_dev0-7f3e.txt`，各 **31 行**），两次都只有 `forward` 那一行是
`{"blocks":{"device":20,"host":0},"body":"device"}`，其余 30 行全 `device:0`。⇒ 20 是 `forward` 的 22 个节点
排成 20 个块的**稳定结果**；重复跑不变。**判据用这个数（机械），不用时间读数。**

**② `--devices 1`（越界）是硬报错，不回落**（`EXIT=1`，全文在 `resid_dev1.txt`）：

```
error[RuntimeDiag::DeviceUnavailable]: CUDA device 1 was named by --devices but is not available: this machine has 1 CUDA device (ordinal 0).
help: Name a device this machine has (--devices <ordinal>), or run on the host with --devices cpu. Without --devices a missing device is not an error: the program runs on the host.
```

**③ `--devices cpu` 存在**：它是"**明确选择主机路径**"的写法；与"**不写 `--devices` 时静默回落主机**"是**两条不同的行为**
——不写时不报错（所以我第一轮把 C2 当成"量不到"），写错序号时**硬报错**，写 `cpu` 时明说走主机。

### 十一之三、文档要抄的三句（`lane-misc` 可直接引用）

1. `--devices <ordinal>`：**写序号**（`--devices 0`）；`--devices cuda` **不行**，报
   `'cuda' is not a device; write cpu or a CUDA device ordinal (0 to 65535)`。
2. `--devices cpu`：明确选择主机路径。
3. **不写 `--devices` 时回落主机**（不报错）；**序号越界是硬报错**
   （`RuntimeDiag::DeviceUnavailable`，原文见上），不回落。

**判据一行**：`camel --devices 0 <case> tiles::compile std::fvm` 后，`TILES_RESIDENCY` 里目标 graph 的
`blocks.device > 0`（本机 `forward` = **20**）且 `host` 块为 0 ⇒ 真在设备上。
## 十二、再更正：**不带 `--devices` 也照样跑在设备上**（§十一 里"缺开关就回落主机"作废）

**决策者的依据是对的**：`capability.cpp:28-36` 写着——没有 `--devices` 时 `configuredCudaOrdinal()` **返回 0**
（首选 0 号设备），只有本机没有设备时才由主机跑；`--devices cpu` 才走主机（`selectedHostOnly()`，`:38-41`）。
所以"设备程序数为 0"**不能**用"少写 `--devices 0`"解释。实测与那段代码**一致**：

| 命令（原文） | EXIT | `forward` 的 `TILES_RESIDENCY`（全文见 `D:\Temp\rq2-w5\window\cmp_*.txt`） | vs C0 |
|---|---|---|---|
| `camel c2_gpu.cml tiles::compile std::fvm`（**不带**） | 0 | `{"blocks":{"device":20,"host":0},"body":"device","calls":[],"crossings":[],"downloads":0,"graph":"forward","per_round":0,"uploads":0}` | `array_equal = True`、`max_abs = 0.0` |
| `camel --devices 0 c2_gpu.cml tiles::compile std::fvm`（**带**） | 0 | 同上，逐字相同（`device:20 / host:0`） | `array_equal = True`、`max_abs = 0.0` |

两次各存 `TILES_RESIDENCY` **全文 31 行**（`cmp_nodev.txt`、`cmp_dev0.txt`），两次都只有 `forward` 那一行是 `20/0`。

**因此 §十一 里这几句作废**（原文不改，标作废）：~~"缺这个开关不会报错，只会悄悄走主机：这就是我上一轮误判'量不到'的全部原因"~~、
~~"**不写 `--devices` 时回落主机路径**"（作为对 C2 的解释）~~。**实测：不带开关也走设备**；
"回落主机"只在**本机没有设备**或 `--devices cpu` 时发生。

**那第一轮的 `gpu:0` 到底从哪来——三条，全是我的读法错，不是代码缺陷**：
1. **截断**：第一次 C2 的输出我只看了前 8 行（`Select-Object -First 8`），`forward` 的 PLACEMENT/RESIDENCY 行在**第 8 行之后**，所以根本没看到；
2. **读错字段**：我把放置表的 `gpu`（阶段计数）当成了"设备程序数"，它始终是 0；
3. **读错分支**：我把 `cuda.cpp:887-897` 的 `#else`（无 CUDA 构建）当成 Windows 实际路径——本构建走的是 `#ifdef` 里的分支。

**结论**：与 `capability.cpp:28-36` **一致，不是缺陷**；`--devices 0` 在本机**不改变**设备使用（设备本来就是首选），
它只是**显式指定**。§十一之二/之三 里"越界硬报错""`--devices cpu` 存在""不带则回落主机"仍成立（其中"回落主机"按上文条件读）。

**探针不可观测（如实记）**：`ProbeOutcome` 的 `kind`/`reason` 与 `tiles::available()` **在 CLI 里没有任何输出**
（`-vv` 也只有 `[INFO] <Pass> run | passes | plan (2): tiles::compile -> std::fvm`），没有可引用的原文。
机械判据只能取 `TILES_RESIDENCY.blocks.device`——**用例断言就该断这个**。
