# tiles 的需求（给专门负责 tiles 的 AI）

本页是任务书：要达到的状态，以及按"对项目的重要程度"从高到低排好的需求，分 A、B、C 三个阶段，每条带验收。按顺序做，一条做完再做下一条；同一阶段里排在前面的更重要。现状的逐条证据（文件与行号）在 `internal/reports/2026-12-02-cc-claims-audit/tiles-status.cn.md`；设计在 `docs/design/gpu/`（`README.cn.md`、`placement.cn.md`、`plan.cn.md` 的 S1–S10）。

## 0. 要达到的状态

一个写了 `#gpu` 的训练程序，经 `tiles::compile`，**前向与反向的张量算子都在设备上跑**，参数与中间量**在训练步之间留在设备上**，只在程序真要看值的地方搬回主机；结果与主机执行在声明的容差内一致；速度与 PyTorch CUDA 同量级。验收程序：C2（`showcase/c2-mlp-mnist/train.cml`）、transformer（`benchmarks/transformer/model.cml` 的 `train_step`/`step`）、HotSpot（Rodinia 的二维模板计算）。

## 1. 现状一句话

放置语义与拒绝（S1–S5）扎实、有测试；CUDA 内核是运行期生成源码经 NVRTC 编译。缺的是让训练程序真正上设备的那一半：算子覆盖不够（C2 缺 9 个、transformer 更多），只有前向上过设备，设备值还是 tiles 私有类型（S6），执行同步等待（S8），调用之间每次上传写回（S7 后半），没有形状缓存（S10），两个验收程序里没有 `#gpu`，没有端到端读数。

## 2. 阶段 A：C2 整个训练步在设备上（最重要）

A1. **构建与环境**。CMake 对"有头文件与 NVRTC、没有 nvcc"的安装也能识别（读 `CUDAToolkit_ROOT`/`CUDA_PATH`，`CMakePresets.json` 给带提示的预设）；找不到时配置摘要醒目写出"没有 GPU 后端"，不再 `QUIET` 地静默退化；`build-info` 与运行中的 `camel` 报出 GPU 后端状态与驱动/NVRTC 版本，读数 meta 从这里取。Windows 与 Linux 都要成立。
验收：工作站不手工注入 PATH 就构建出带后端的产物；没有 CUDA 的机器构建照常成功、日志一行说明。

A2. **一张算子表**。今天区域筛选读 `graph_regions.cpp` 的 `operations()`，直接编译路径（`compiler.cpp`）另认 `slice argmax_axis matmul_grad_lhs/rhs permute_inverse cast cast_like` 等——收成一张表，筛选、拒绝、census、编译都问同一处。
验收：两条路对同一算子的判断永远一致；`tiles::census` 的输出就是这张表的读数。
同属这一条：形状运行期才知的区域（`test/plans/gpu` 的 `mapped_fusion` 三条红：`:op/slice_sub` 的切片长度运行期才知）——形状编译期可知就放行，不可知就整图留主机、在放置说明里写明理由，不按算子名开特例。

A3. **C2 的算子覆盖**。先用 `tiles::census` 对 C2 跑出实际缺口，再补；预计有 `softmax_cross_entropy` 及其梯度、`adam`/`adam_state`（与 `sgd`）作为逐元素更新、`take`、`slice`、`argmax`、`strict_eq`、relu 反向的 `gt` 与 `cast_like`、`matmul_grad_lhs/rhs`、`float(...)` 一类转换。稠密矩阵乘按"内核生成交给现有系统"走运行时打开的 cuBLAS（今天只有 bf16 走它）；逐元素与归约继续生成。
验收：census 对 C2 报零缺口；每个新内核有"设备结果与主机逐位或在容差内一致"的用例，`--devices cpu` 也跑同一用例。

A4. **反向在设备上**。另有人在核心层做两件事：库的求导变换在函数已知时由 `std::macro` 展开成张量图，变换派生的区域继承原区域的 `#gpu` 标签（事项 `tiles-backward`，在 `dm/core-*` 枝上，合进 integration 后可用）。在它们合入之前，用今天已能宏展开的引擎求导（`autodiff` 的 `with_grad` 配 `std::macro`）推进 tiles 侧；不改 `src/stdlib/transforms` 与 `src/stdlib/autodiff`。tiles 侧要做到：`std::macro tiles::compile` 流水线下，C2 的反向区域 `TILES_PLACEMENT` 为 `body=gpu`、`host=0`，仍在主机的逐个写明理由；程序里先 `with_grad` 再 `tiles::compile` 的写法同样成立。
验收：对拍表里 owner 为 tiles-lane 的 5 条（`internal/plans/2026-12-02-vjp-library-refusals.tsv`）在 `--devices cpu` 与真卡上都过（核心层两件合入后复核一次）。

A5. **训练步之间的驻留**（S7 后半）。`#gpu` 函数之间的调用不再"入口上传、出口写回"；参数与优化器状态作为循环状态留在设备；`#cpu` 块与 `LoopCond` 读设备值是观察点，只在那里下载。
验收：C2 每步只搬 batch 输入与标量 loss，传输次数与字节数（`TILES_RESIDENCY`/profile 计数）写进读数 meta。

A6. **C2 端到端测试**。C2 的 `#gpu` 版本进 `test/plans/gpu/`：设备训练与主机训练按声明容差一致，离散结果与效应完全一致。GPU 计划要能稳定跑到（11-29 有 146 条里 124 条因无空闲卡跳过）：给出在工作站上独占卡跑全部 GPU 计划的命令与时段做法，并实跑一次、贴结果。

A7. **C2 读数与复现脚本**。与 PyTorch CUDA 同 dtype、同步数、两侧都含数据搬运地对照；meta 写明"搬运"算哪些（上传、下载、调用级、是否含同步等待）。测量口径：每格记启动、首次执行、稳态三个数；约 10 次、交错、丢第一次；报中位数与 95% bootstrap 置信区间，另给最小值与分布；计时用 `time::timed`。脚本放 `benchmarks/`，一条命令复现。

A8. **用户文档**。`#gpu`/`#cpu`、`tiles::compile`、`--devices`、拒绝诊断怎么读、常见错误怎么改，写进 `docs/`（用户文档，不是设计稿），带一个能跑的小例子。

## 3. 阶段 B：transformer 与 HotSpot，设备值即数组值（重要）

B1. **transformer 的算子覆盖**：`layer_norm`、`softmax`、`gelu` 及三者梯度、`permute_inverse`、`where`、批维 matmul（rank>2，走 cuBLAS 的批量接口）、`sgd` 更新整棵参数树。census 零缺口；端到端测试与读数同 A6、A7。

B2. **HotSpot**：程序由另一条车道移植到 `benchmarks/rq2/hotspot/`。tiles 侧要能编它的二维模板计算并在设备上跑，与主机一致，出读数（口径同 A7）。

B3. **设备值即数组值（S6）**：删掉 tiles 私有的 `DeviceType`/`DeviceValue`，设备上的数组就是普通数组值，放置写在 `mm::Block::device_`；支持设备上的原地写。验收按 `plan.cn.md` 的 `device_block_identity`、`device_inplace` 用例。

B4. **内核融合**：相邻的逐元素与归约链融合成一个内核，减少中间张量与启动次数；C2/transformer 的读数里给出融合前后内核数与时间。

B5. **剖析**：在 profile 构建（`CAMEL_PROFILE`）下，`std::profile` 列出每个设备内核的时间、启动次数、传输时间与字节，与主机算子同表；Release 构建无此开销。

B6. **显存**：显存池的使用量与峰值能读出；显存不足时给出点名哪个张量、多大的诊断，而不是崩溃。

## 4. 阶段 C：异步、整段编译与缓存、设备上的控制流（锦上添花）

C1. **异步（S8）**：设备值可以是"待完成"的，调度只在观察点等；公共执行不再在返回前 `wait()`。

C2. **整段编译与缓存（S9 后半、S10）**：一个作用域连同同放置的被调图编成一个单元；形状签名字典、符号维编一次、磁盘持久缓存（带重新校验与失效）。

C3. **设备上的控制流（G4）**：动态轮数循环、while、嵌套循环在设备上执行，训练主循环可整体下放。

C4. **窄精度**：f16/bf16 的逐元素与归约内核，矩阵乘用 Tensor Core（cuBLAS）；数值契约写明容差。

C5. **主机编译路径**：同一份内核中间表示也能生成主机代码（今天主机侧只有串行解释执行器），`--devices cpu` 下的 `#gpu` 区域可以编译执行。

C6. **多卡（G7）**：`#shard` 的放置与数据并行。

## 5. 施工约束（与全项目一致）

- 同一件事一条规则：算子能力一张表；不按算子名写特例；后端不自己推导语义。
- 外部库（CUDA 驱动、NVRTC、cuBLAS）一律运行时打开，不做编译期链接依赖。
- 诊断只在 profile 构建、只用 `CAMEL_PROFILE` 一个开关；不新设 `CAMEL_*` 环境变量。
- 计时只在工作站。初步读数标 `prelim-not-quiet`。
- 核心层（`src/compile`、`src/kernel`、`src/stdlib/transforms`、`src/stdlib/autodiff`、SSA、节点种类 `BIND`/`BRCH`）有人在别处同时改：tiles 只读它们的结果、不改它们；在 develop 上开枝施工，每次 develop 前进（晋级）后合进来跟上；某个核心件还没合入时，用今天已有的路径推进 tiles 侧，并在提交说明里写清依赖的是哪件。
- 提交说明与代码注释不写任务编号、日期、角色；不强推；每一条做完提交一次，说明里写验收读数。

## 6. 对照 wzj-dev@457f3d43a2 的现状与下一步

已达成：A1 构建与环境、A2 一张算子表、A3 C2 算子覆盖（类标签交叉熵及梯度、比较与转换、按行取、SGD/Adam 整树更新）、A5 训练步之间的驻留、A6 C2 主机与设备整段训练对拍、A8 用户文档；B1 transformer 的 layer norm、softmax、GELU 及梯度与批量矩阵乘（cuBLAS）；B6 显存用量与分配失败点名。A7 的对照脚本已写好（`benchmarks/e16gpu/c2_cuda.py`、`benchmarks/transformer/compare_cuda.py`），还没有读数。

下一步，按顺序：

0. **先把 integration 合进 wzj-dev**（只合并，不换底、不强推）。截至 12-03 下午，wzj-dev 有 79 笔不在 integration 上，与 integration 冲突的是 `src/stdlib/tiles/src/region_extract.cpp`、`region_outline.cpp`、`src/tools/camel-cli/config.cpp` 和 `test/plans/feat/parse/golden/ast_hashes.txt`。Tiles 的两个文件由你按 Tiles 的语义解；`ast_hashes.txt` 用工具重新生成，不手改；`config.cpp` 两边都保留。推上 wzj-dev 后报提交号，读数记录由协调者一侧写，然后合入。格式线（S3–S7，`dm/core-edges-storage-2`）落地后再合一次 integration：格式线改了 `src/stdlib/tiles/src/compiler.cpp`（Tiles 经图视图读等待边），那次只多这一处冲突。
1. **C2 初步读数**：在工作站上用流水线写法（`std::macro tiles::compile std::fvm`）量冷启动与预热后两段窗口，标 `preliminary_not_quiet` 交来。不必等净窗，但避开 CC 正式矩阵占用工作站的时段（12-03 18:30 起），之前或之后都行。
2. **B2 HotSpot**：二维模板计算编到设备上，与主机一致，出读数（口径同 A7）。这是 CC 评估 H2 里非深度学习那组柱子。
3. **程序里写的那种形式**（`loss -> with_grad -> tiles::compile`）：反向卡在库求导的宏展开上，核心一侧的修复在 `dm/core-macro-transforms-2` 上，排在合并队列。落进 integration 后复核 A4 的五行与这一形式的反向读数。

几处机制问题，不急，排在上面三件之后：

- "数组元素必须在主机上"的检查散在三个执行器与循环驱动十来处，每处用字符串写算子名。同一件事应只有一处：收进循环驱动与高阶算子的统一入口。
- Tiles 按名字认 nn 的 Adam 系列算子编设备内核。作为后端的内核表可以接受；按算子语义的设计，长远应由 nn 声明、Tiles 按语义取。
- Adam 偏差修正先在设备上算候选，主机按两组参考位模式核对，不一致改用参考值。机制偏绕，值得复查能否直接按声明的数值契约算。
- B3 未做：tiles 私有的 `DeviceValue` 仍在，设备上的数组还不是普通数组值。
