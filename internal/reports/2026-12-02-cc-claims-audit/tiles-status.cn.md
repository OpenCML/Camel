# Tiles（GPU 后端）成熟度：按代码核对

基线：`decision-tools/work-tree` 的分离检出，提交 `1e74c85176`。只读代码与计划文件，没有构建也没有运行任何东西。路径相对 `src/stdlib/tiles`（简写 T/）或仓库根。

## 结论

**扎实的部分**：放置语义与拒绝这一半（S1–S5）已落地，并且有测试：`#gpu`/`#cpu` 同一个键、作用域解析、分支/循环按臂成段、`grad`/`with_grad` 由 `std::macro` 先展开、设备越界启动即报错。CUDA 代码生成（NVRTC）、显存池、传输节点与整树合批、同步的驻留结论表（`TILES_RESIDENCY`）也在。逐元素、归约、rank-2 matmul、视图类算子有设备程序，数值契约与逐位一致的测试很多。

**缺的部分，论文主张"`tiles::compile` 把 `#gpu` 训练网络的前向与反向算子搬上 GPU 并大幅加速"现在不成立，原因按重要程度**：

1. **算子面不够**。两个验收程序都用到没有设备程序的算子：C2 的 `softmax_cross_entropy`、`adam`、`take`、`argmax`，以及 relu 反向用的 `gt`、`cast_like`，matmul 反向用的 `matmul_grad_lhs/rhs`；transformer 的 `layer_norm`、`softmax`、`gelu`、`sgd`、`permute_inverse` 与对应的反向算子。`#gpu` 作用域遇到它们会被 `GpuScopeUnsupported` 整体拒绝，不会"部分上 GPU"。仓库自己的 `benchmarks/README.md:554-569` 也写着 C2 构型下 `#gpu` 写在 `loss` 上被拒（`:op/ftod`、`:op/dtof`，即 `float(...)` 转换）。
2. **S6、S8、S9（后半）、S10 没落地**：设备块仍是 Tiles 私有的 `DeviceType`/`DeviceValue`，`mm::Block::device_` 没有写入者；公共路径同步等待，没有 pending 值；没有形状签名字典，没有磁盘缓存；符号维与 `?` 维不能编译（只收静态形状）。
3. **调用边界上的驻留未做**：`#gpu` 函数之间的调用仍各自"入口上传、出口写回"，所以训练步里 `grad` 展开后的多层调用会产生多余传输（`docs/design/gpu/plan.cn.md:358`）。`#cpu` 块与 `LoopCond` 读设备张量的观察点也没落地（同文件 :356）。
4. **没有两个验收程序在 GPU 上的整体读数进测试**：`test/plans/perf/showcase_c2.plan.toml` 与 `training_steps.plan.toml` 是主机基线（C2 的 `train.cml` 自己的命令行是 `std::macro std::nvm`，不含 `tiles::compile`，源码里没有 `#gpu`）。仓库里 C2 在 GPU 上的读数只在 backlog `D-1130-225` 里有一句"`blocks.device=20`、与主机逐位相同"，没有加速比。
5. 构建面：没有任何 CUDA 安装提示，部分安装会静默退成"无 GPU 后端"（见 4）。

## 1. S1–S10 状态（判据是文件与符号）

| 步 | 判定 | 证据 |
|---|---|---|
| S1 启动设备校验 | 已落地 | `src/stdlib/std/exec/devices.cpp:75`（`parseDeviceSelection`）、`:118`（`registerDeviceValidator`）、`:124`（`validateSelectedDevices`）；`T/src/capability.cpp:30` 起的 `configuredCudaOrdinal`；诊断 `DeviceUnavailable 0x70`（`src/kernel/diagnostics/registry.tsv:543`）；计划 `device_startup.*` 六条（`test/plans/feat/modules/tiles.plan.toml:513-597`） |
| S2 放置键、两个标签 | 已落地 | `src/kernel/core/tags.cpp:227` 注册 `tiles.placement`；`src/compile/src/gir/builder.cpp:2027` 建 `GCRegionKind::Block` |
| S3 放置解析与报告 | 已落地 | `T/src/placement.cpp:64`（`classify`，`Placement::Gpu/GpuRequired/Host`）、`placementReport` 在 `T/src/region_pass.cpp` 里先于改写打印 |
| S4 拒绝 | 已落地 | `T/src/graph_regions.cpp:379`（`gpuRefusal`）；`GpuScopeUnsupported` 是错误值，造于 `T/src/region_outline.cpp:701`、`:826`；用例 `test/cases/gpu/nofallback/*` |
| S5 图内区域与派生图展开 | 已落地 | 臂/循环体各成段：`RegionNode::control`（`T/include/tiles/internal/regions.h:34`）；`grad` 判定：`T/src/region_outline.cpp:563`（`isMacro()`）、`:665`（`GpuScopeMacroNotExpanded`）；`T/src/placement.cpp` 的 `calleeGraphOf`；计划 `nofallback.branch_*`、`loop_is_a_segment`、`grad_expand.*`（`test/plans/gpu/tiles.plan.toml:1333-1583`） |
| S6 设备块值模型 | **未落地** | `mm::Block::device_` 存在（`src/kernel/include/camel/core/mm/block.h:140`，`adoptExternal` 带 `device` 参数 `src/kernel/core/mm/block.cpp:152`），但 Tiles 里 `adoptExternal`/`device_` 零引用（只有 `src/stdlib/python/operators.cpp:455` 用）。设备值仍是 `DeviceValue`+`DeviceType`（`T/include/tiles/device.h:26-45, 80`），第二个类型身份还在。计划自己的验收 `device_block_identity.cml`、`device_inplace.cml` 不存在 |
| S7 驻留推断与传输节点 | **部分** | 有：`T/src/residency.cpp:86` `planResidency`，`region_outline.cpp` 按它插 `tiles:upload`/`download`（`T/src/module.cpp` 注册，`tree_transfer.cpp` 整树合批），`residencyReport` 出 `TILES_RESIDENCY`。没有：owner 表是"块类"（device/host）的静态结论，不是块上的 owner 记录；`#cpu` 块与 `LoopCond` 观察点没落地；`#gpu` 图之间的调用仍各上传/写回一次（`plan.cn.md:356-358`） |
| S8 异步提交与就绪 | **未落地（只有后端内部异步）** | `submitProgram` 与 `Submission` 存在，但公共执行在返回前 `completion->wait()`（`T/src/cuda.cpp:651`、`:687`、`:462`、`:553`），`device.h:21-23` 注释"Camel operators must wait before publishing a Device value"；没有 pending 设备值，没有 owner 上的完成令牌。`async_execution.cml`、`async_submission.py` 测的是后端内部提交与生命周期，不是跨算子 |
| S9 整段编译（作用域, 放置）闭包 | **部分** | 有：`T/src/compiled_scope.cpp:22` 的 `tiles.compiled_scope` 目标事实，按**每个被提取的段图**缓存一份模板（:44-63），测试 `scope.one_compilation_for_two_calls`（`test/plans/gpu/tiles.plan.toml:1221`，要真卡）。没有：传递闭包里同放置被调图合并成一个 Program；同一函数两种放置→两份单元。`compileTypes` 遇到闭包值直接抛（:42-45） |
| S10 形状签名字典与持久缓存 | **未落地** | 只有进程内 `codegen_cache.cpp`，键注释写明"Process-local key schema; not a persistent semantic fingerprint"（:162）；`T/` 内没有 `CAMEL_HOME`、磁盘缓存、形状签名；符号维/`?` 维一律不编译（`graph_regions.cpp:~75` 要求 `isStaticShape()`；`README.md:38`） |

## 2. 算子覆盖

### 2.1 有设备程序的算子（`T/src/graph_regions.cpp:82-124` 的 `operations()`，`deviceCapable` 在 :376）

逐元素一元：`neg abs exp log sqrt rsqrt relu`；二元：`add subtract multiply divide maximum minimum`；`matmul`（rank-2；批维 matmul 见下）；归约：`sum_axis mean_axis max_axis`、整张量 `sum`、`mean`；`sum_to`；视图：`transpose permute reshape broadcast_like`；`zeros_like ones_like`（常量、无 kernel）。结构类（不算设备程序、区域内读）：cast/fill/access/access_key（`structuralOperator`，:348）。控制类：静态数组 `For` 循环的子集（`loop_kernel.cpp`；动态域、while、嵌套、整数元素、非逐点体不支持）。仅 f32（与 f64 标量循环状态）；窄元素类型（bf16 等）有类型位但无 kernel（`narrowElementType` 拒绝，:~196）。

`T/src/compiler.cpp` 的直接编译路径（`run_preferred_resident`，不经区域筛选）另外认识 `slice argmax_axis expand_axis matmul_grad_lhs matmul_grad_rhs permute_inverse cast cast_like`（:1176、:1236、:1287、:1309、:1376），但**`#gpu` 作用域与 `tiles::compile` 的区域筛选只看 `operations()` 表**，所以这些名字在作用域里仍是"没有设备程序"。我没有跑过，所以"`matmul_grad_*` 在 `#gpu` 里是否被特判放行"标 **未核实**；`gpuRefusal` 的路径（:391-401）按代码是 `unsupported_operator` → "the module provides none"。

### 2.2 C2：`showcase/c2-mlp-mnist/train.cml`

| 算子（来源） | 设备程序 |
|---|---|
| `x @ w`（matmul，rank-2） | 有 |
| `+ b`（add，广播） | 有 |
| `relu` | 有 |
| `softmax_cross_entropy`（nn，`nn:softmax_cross_entropy_labels`） | **无**（不在表；`region_test_pass.cpp:~366` 把它列入"B 组"缺口） |
| `adam`、`adam_state`（nn） | **无** |
| `take`（按索引取行） | **无** |
| `slice`（取批次索引） | 仅直接编译路径有，作用域筛选里无 |
| `argmax<1>`、`===`/`strict_eq`、`sum`（评估） | `argmax` 无；`strict_eq` 无；整张量 `sum` 有 |
| `abs`、`float(...)`（`ftod/dtof`、`atof`） | `abs` 有；`float()` 转换：README 记录它让 `#gpu` 被拒（`benchmarks/README.md:569`），**未核实**当前提示是否仍如此 |
| `with_grad(loss)` 展开后的反向 | `sum_to`、`transpose`、`broadcast_like`、`multiply`、`ones_like/zeros_like` 有；`gt`+`cast_like`（relu 反向，`src/stdlib/tensor/ops/vjp.cpp:354-365`）**无**；`matmul_grad_lhs/rhs`（`vjp.cpp:348-351`）作用域内**无**；softmax_cross_entropy 的 `..._grad` **无** |
| 循环 `loop ... while`（训练主循环，含 `losses->append`、`step < steps` 条件） | **无**（动态域/while 条件/追加动态数组都在不支持清单里） |

### 2.3 transformer：`benchmarks/transformer/model.cml` 的 `train_step`/`step`

| 算子 | 设备程序 |
|---|---|
| `x @ q_w`（3 维 × 2 维、`q @ transpose(k)` 4 维批 matmul、`weights @ v`） | rank-2 有；**批维 matmul 无**（`graph_regions.cpp` 的 `matrix_rank` 拒绝；用例 `batch_matmul.cml`、`layout_grad.cml` 存在，作用域内结论 **未核实**） |
| `+ bias`、`* scale`、`x + attention`、`h + ...`（add/multiply，广播） | 有 |
| `reshape`、`permute`、`transpose`（split/merge heads） | 有（视图） |
| `layer_norm` | **无**（`tensor:layer_norm`，不在表） |
| `softmax` | **无**（README 说"softmax 写成 max/sub/exp/sum/divide"才行；`tensor:softmax` 本身不在表） |
| `gelu` | **无** |
| `mean`、`y * y` | 有 |
| `sgd`（nn）更新整个参数树 | **无** |
| `with_grad` 反向用到的：`layer_norm_grad`、`gelu_grad`、`softmax_grad`、`permute_inverse`、`matmul_grad_*`、`where` 等 | **无**（`sum_to`、`transpose`、`broadcast_like` 有） |
| `shape(t)[3]`、`sqrt(float(...))`、`f32(...)`（标量/形状事实） | 标量与形状事实由 `std::opt::fold` 折掉或留主机；`f32(float)` 转换是否被拒 **未核实** |

两个程序都没有在源码里写 `#gpu`（`grep` 零命中）。基准 README 的 C2 构型是"`#gpu` 写在 `forward` 上 + `tiles::compile`"，不是整个训练步。

census 工具可以现读缺口：`tiles::census`（`T/src/census.cpp`）输出 `TILES_CENSUS_GAP <op>` 清单，计划条目 `census.names_the_operator_without_a_device_program`。我没跑，所以上面的缺口是按表静态推出的，不是 census 的实际输出。

## 3. 代码生成路径

- 设备 kernel：**运行期生成的 CUDA C 源码 + NVRTC 编译**。`T/src/codegen.cpp`、`kernel_ir.cpp`、`scalar_expr.cpp`、`index_expr.cpp` 打印源码；`cuda_backend.cpp` 装载驱动与 NVRTC（动态加载，`nvrtcPaths()`：`CAMEL_TILES_NVRTC`、Windows 的 `CUDA_PATH/bin` 与构建时 Toolkit 目录通配 `nvrtc64_*.dll`，Linux 的 `libnvrtc.so`）；`cuda.cpp` 启动。没有预编译 kernel 库。bf16 matmul 另走 cuBLAS（`cuda.cpp` 里 `implementation == "cublas_bf16"`，`mixed_gemm.cpp`）。
- 非 CUDA 的编译路径：**没有**。`T/src/serial_execute.cpp`/`serial_kernel.cpp` 是"同一 kernel 体在主机上的串行执行器"，供测试与可移植执行用，不是 CPU 编译后端；`README.md:38-42` 明说"Compiled CPU kernels ... are not yet implemented"。
- `--devices cpu` 对 `#gpu` 区域：`selectedHostOnly()`（`capability.cpp`）为真时遍照样做放置解析与拒绝（**同样的错误**，计划 §2.7 与 `gpu_scope.unsupported_operator_is_a_compile_error`、`devices.cpu_runs_the_program_on_the_host`），但不写任何传输节点（`region_outline.cpp` 插传输以 `device` 非空为条件），区域由现有调度器解释执行，数值读数与无 `tiles::compile` 时逐位相同。
- 无 CUDA 头的构建：`CAMEL_TILES_CUDA` 未定义，`cuda.cpp:29` 整个后端被 `#ifdef` 掉，`available()` 为假，程序仍然跑（主机），但 `#gpu` 在有 `--devices <序号>` 时报设备不可用。

## 4. 构建

- `T/CMakeLists.txt:44` `find_package(CUDAToolkit QUIET)`；找到则 `:64` 起给目标传 `CAMEL_TILES_CUDA=1`、`CAMEL_TILES_CUDA_BIN`、`CAMEL_TILES_CUDA_LIB` 与头文件目录；找不到只打 `:79` "tiles: source inspection only (CUDA Toolkit not found)"，构建照常成功。**只取头文件，没有链接 cudart**（`internal/reports/2026-11-29-three-readings-that-say-there-is-no-gpu.cn.md:134-141`）。
- 提示/预设：仓库里**没有**。`CUDAToolkit_ROOT`、`CUDA_PATH`、`CMAKE_CUDA_COMPILER`、`CMakePresets.json` 全部零命中（`grep` 过 CMake、脚本、文档；只有运行期代码读 `CUDA_PATH`）。`cmake_minimum_required(3.25)`（`CMakeLists.txt:1`）。
- 所以"部分 CUDA 安装（有头文件和 NVRTC 却无 nvcc）使 configure 报找不到"在代码里**没有任何兜底**：失败是静默的（`QUIET`），只表现为日志里的 `-- tiles: source inspection only` 一行。CMake 的 FindCUDAToolkit 在没有 nvcc 时按 `CUDAToolkit_ROOT`/环境变量找头文件的具体行为，我没有在这台机器上核对：**未核实**。能确定的是，要走通只能由使用者在 configure 时传 `-DCUDAToolkit_ROOT=<安装目录>`，仓库不提供此路径、也不在构建日志之外提醒。
- 反例（互相印证）：backlog `D-1130-225` 记录另一台 Windows 构建机（CUDA 12.6，`G:/DevEnvs/CUDA`）一直定义了 `CAMEL_TILES_CUDA`，缺的是调用口径 `--devices 0`——没写 `--devices` 时缺设备是静默回落到主机（`capability.cpp:28-37`）。

## 5. 已知拒绝

- `GpuScopeUnsupported`（错误值，不是诊断；`registry.tsv:545-549` 注释）：`tiles::compile` 在编译期发现 `#gpu` 作用域（含它调用的函数）里有设备程序做不了的算子——三类原因：`no device program for this operator`、`... for this shape`、`the module provides none`（`regions.h` 的 `gpuRefusal`）。一次列全部被拒算子（`nofallback.one_diagnostic_lists_every_refused_operator`）。主机效果（`println` 等）与结构性主机代码（分支、调用、循环体）不算拒绝。
- `GpuScopeNoDeviceProgram 0x1A7`（`registry.tsv:557`；抛出处 `T/src/module.cpp:602`）：**运行期**版本。编译期把形状推给实际参数时设备才说"做不了"，由 `run_compiled`/`run_preferred_resident` 报告，不在主机重放。
- `GpuScopeMacroNotExpanded 0x1A9`（`registry.tsv:574`；`region_outline.cpp:563-665`）：作用域里还留着 `grad`/`with_grad` 宏算子，且它的函数操作数是静态已知的，说明没有 `std::macro` 在前。
- `grad`/`with_grad` 在 `#gpu` 里：由 `std::macro` **先展开**成派生图（`region_pass.cpp` 注释写明本遍"不是作者"），派生图继承放置（`placement.cpp::calleeGraphOf`）。调用的函数运行期才知道 → 拒绝（`grad_expand.a_function_the_run_chooses_is_refused`）。没有 `std::macro` 时报缺前置遍并点名它（`grad_expand.missing_prerequisite_is_named`）。

## 6. 测试覆盖

- `test/plans/feat/modules/tiles.plan.toml`：90 条（20 条 negative）。设备无关，可在无卡机器上跑：放置事实与报告（`placement.*`、`gpu_scope.placement_*`）、设备启动与 `--devices` 校验（`device_startup.*`、`devices.*`）、拒绝（`gpu_scope.*_is_a_compile_error`、`macro_*`）、区域/段检查（`regions.*`、`gpu_scope.inspect_segments`）、census、循环结构、窄类型门。
- `test/plans/gpu/tiles.plan.toml`：106 条（13 条 negative），`[defaults] cuda_free_device = true`，要真卡；多数同一用例跑 `std::nvm`/`fvm`/`jit` 三套引擎。内容：数值与逐位一致（matmul 舍入、max 特殊值、融合、梯度 `gradients.*`、`value_gradient.*`、`consistency.*`、math ulp、extrema）、传输与驻留（`resident_*`、`resident_loop_declares_its_blocks`）、异步（`async_native_submissions`、`async_public_completion`）、`scope.one_compilation_for_two_calls`、`nofallback.*`（分支/循环成段、拒绝）、`grad_expand.*`、`devices.ordinal_runs_on_device_zero`。另外 `profile`（6）、`reading`（1）、`tiles_rows`（2）、`tiles_transfer`（3）。
- 用例文件：`test/cases/modules/tiles` 共 130 个文件（98 个 `.cml`，其余 py/mjs/cpp 检查器）；`test/cases/gpu` 18 个 `.cml`（15 个 `nofallback`）。native 检查：`tiles-plan-check`（无需 CUDA）、`tiles-async-check`、`tiles-module-lease`（要 CUDA 头）。
- 缺的类型：**没有把任何训练网络（C2 或 transformer）放进 `#gpu` + `tiles::compile` 做端到端数值对比或加速读数的测试**；与 PyTorch 的对照只在 `showcase/c2-mlp-mnist/compare.py`（主机 `std::nvm`）。设备路径的数值参照都是"同一程序在主机上的逐位结果"。
- 卡的可得性：`internal/reports/2026-11-29-three-readings-that-say-there-is-no-gpu.cn.md:151-170` 记录一次读数，146 条 gpu 计划里 124 条因无空闲卡跳过——日常门禁实际覆盖到的 GPU 用例很少，不能当作已被持续验证。

## 7. 未核实清单

- `float()` 转换（`ftod/dtof/atof`）当前是否仍让 `#gpu` 被拒：只有 `benchmarks/README.md:569` 的文字，没有重跑。
- `matmul_grad_lhs/rhs`、`cast_like`、`gt` 在 `#gpu` 作用域内是否被其他路径放行：按 `operations()` 与 `gpuRefusal` 的代码推断为拒绝，没有跑 census。
- 批维 matmul 在作用域内的结论。
- CMake 对"无 nvcc 的部分安装"的具体判定；只能确认仓库没有提示/预设。
- 实际的 GPU 加速比：仓库内的数字只有 `docs/design/gpu/perf-report-2026-10-21.md`（外部报告，主机侧 15–50 倍慢于 PyTorch 的诊断，不是 Tiles 路径读数）与 backlog 一句 `blocks.device=20`。
