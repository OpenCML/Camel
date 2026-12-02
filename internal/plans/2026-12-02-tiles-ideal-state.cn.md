# tiles 的需求（给专门负责 tiles 的 AI）

本页是任务书：要达到的状态、分 A、B、C 三个阶段的需求与各自的验收。现状的逐条证据（文件与行号）在 `internal/reports/2026-12-02-cc-claims-audit/tiles-status.cn.md`；设计在 `docs/design/gpu/`（`README.cn.md`、`placement.cn.md`、`plan.cn.md` 的 S1–S10）。

## 0. 要达到的状态

一个写了 `#gpu` 的训练程序，经 `tiles::compile`，**前向与反向的张量算子都在设备上跑**，参数与中间量**在训练步之间留在设备上**，只在程序真要看值的地方搬回主机；结果与主机执行在声明的容差内一致；速度与 PyTorch CUDA 同量级。验收程序：C2（`showcase/c2-mlp-mnist/train.cml`）、transformer（`benchmarks/transformer/model.cml` 的 `train_step`/`step`）、HotSpot（Rodinia 的二维模板计算）。

## 1. 现状一句话

放置语义与拒绝（S1–S5）扎实、有测试；CUDA 内核是运行期生成源码经 NVRTC 编译。缺的是让训练程序真正上设备的那一半：算子覆盖不够（C2 缺 9 个、transformer 更多），只有前向上过设备，设备值还是 tiles 私有类型（S6），执行同步等待（S8），调用之间每次上传写回（S7 后半），没有形状缓存（S10），两个验收程序里没有 `#gpu`，没有端到端读数。

## 2. 阶段 A：C2 整个训练步在设备上

1. **构建与环境**：CMake 对"有头文件与 NVRTC、没有 nvcc"的安装也能识别（读 `CUDAToolkit_ROOT`/`CUDA_PATH`，`CMakePresets.json` 给带提示的预设）；找不到时配置摘要醒目写出"没有 GPU 后端"，不再 `QUIET` 地静默退化；`build-info` 与运行中的 `camel` 能报出 GPU 后端状态与驱动/NVRTC 版本，读数 meta 从这里取。
   验收：工作站不手工注入 PATH 就构建出带后端的产物；没有 CUDA 的机器构建照常成功、日志一行说明。
2. **一张算子表**：今天区域筛选读 `graph_regions.cpp` 的 `operations()`，直接编译路径（`compiler.cpp`）另认 `slice argmax_axis matmul_grad_lhs/rhs permute_inverse cast cast_like` 等——收成一张表，筛选、拒绝、census、编译都问同一处。
3. **C2 的算子覆盖**：用 `tiles::census` 对 C2 跑出实际缺口再补，预计有 `softmax_cross_entropy` 及其梯度、`adam`/`adam_state`（与 `sgd`）作为逐元素更新、`take`、`slice`、`argmax`、`strict_eq`、relu 反向的 `gt` 与 `cast_like`、`matmul_grad_lhs/rhs`、`float(...)` 一类转换。稠密矩阵乘按"内核生成交给现有系统"走运行时打开的 cuBLAS（今天只有 bf16 走它）；逐元素与归约继续生成。
   验收：census 对 C2 报零缺口；每个新内核有"设备结果与主机逐位或在容差内一致"的用例，`--devices cpu` 也跑同一用例。
4. **反向在设备上**：库的求导变换在函数已知时由 `std::macro` 展开成张量图、派生区域继承 `#gpu` 标签——这两件是核心层，由决策者的开发子代理做（事项 `tiles-backward`）；tiles 侧要做到 `std::macro tiles::compile` 流水线下 C2 的反向区域 `TILES_PLACEMENT` 为 `body=gpu`、`host=0`，仍在主机的逐个给理由；程序里先 `with_grad` 再 `tiles::compile` 的写法同样成立。
   验收：对拍表里 owner 为 tiles-lane 的 5 条（`internal/plans/2026-12-02-vjp-library-refusals.tsv`）在 `--devices cpu` 与真卡上都过。
5. **训练步之间的驻留**（S7 后半）：`#gpu` 函数之间的调用不再"入口上传、出口写回"；参数与优化器状态作为循环状态留在设备；`#cpu` 块与 `LoopCond` 读设备值是观察点，只在那里下载。
   验收：C2 每步只搬 batch 输入与标量 loss，传输次数与字节数（`TILES_RESIDENCY`/profile 计数）写进读数 meta。
6. **C2 端到端**：C2 的 `#gpu` 版本进 `test/plans/gpu/`，设备训练与主机训练按声明容差一致（离散结果、效应完全一致）；读数同 dtype、同步数、两侧都含数据搬运地对照 PyTorch CUDA，meta 写明"搬运"算哪些；按项目的测量口径（启动/首次执行/稳态三个数，中位数与 95% 置信区间，`time::timed` 计时）。GPU 计划要有固定的卡时段跑（11-29 有 146 条里 124 条因无空闲卡跳过）。

## 3. 阶段 B：transformer 与 HotSpot，设备值即数组值

1. **transformer 的算子覆盖**：`layer_norm`、`softmax`、`gelu` 及三者梯度、`permute_inverse`、`where`、批维 matmul（rank>2，走 cuBLAS 的批量接口）、`sgd` 更新整棵参数树。census 对 transformer 报零缺口；端到端与 PyTorch CUDA 对照同阶段 A 第 6 条。
2. **HotSpot**：车道在移植程序（基准在 `benchmarks/rq2/hotspot/`）；tiles 侧要能编它的二维模板计算并在设备上跑，与主机一致，出读数。
3. **设备值即数组值（S6）**：删掉 tiles 私有的 `DeviceType`/`DeviceValue`，设备上的数组就是普通数组值，放置写在 `mm::Block::device_`；支持设备上的原地写。验收按 `plan.cn.md` 的 `device_block_identity`、`device_inplace` 用例。

## 4. 阶段 C：异步、整段编译与缓存、设备上的控制流

1. **异步（S8）**：设备值可以是"待完成"的，调度只在观察点等；公共执行不再在返回前 `wait()`。
2. **整段编译与缓存（S9 后半、S10）**：一个作用域连同同放置的被调图编成一个单元；形状签名字典、符号维编一次、磁盘持久缓存（带重新校验与失效）。
3. **设备上的控制流（G4）**：动态轮数循环、while、嵌套循环在设备上执行，训练主循环可整体下放。

## 5. 施工约束（与全项目一致）

- 同一件事一条规则：算子能力一张表；不按算子名写特例；后端不自己推导语义。
- 外部库（CUDA 驱动、NVRTC、cuBLAS）一律运行时打开，不做编译期链接依赖。
- 诊断只在 profile 构建、只用 `CAMEL_PROFILE` 一个开关；不新设 `CAMEL_*` 环境变量。
- 计时只在工作站；构建机只判对错。初步读数随时可量，标 `prelim-not-quiet`。
- 与核心层的接口：库变换的宏展开、标签继承、SSA、节点种类（`BIND`/`BRCH`）由决策者的开发子代理在 `dm/core-*` 枝上做；tiles 侧只读这些结果，冲突先问决策者。
- 提交说明与代码注释不写任务编号、日期、角色；不强推。
