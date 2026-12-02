# tiles 到"相对理想"要做的事（给专门负责 tiles 的 AI）

2026-12-02。负责人决定专派一个 AI 做 tiles，直接在负责人主工作树上施工。本页是它的任务书：现状、目标、按先后排的工作包与各自的验收。现状的逐条证据（文件与行号）在 `internal/reports/2026-12-02-cc-claims-audit/tiles-status.cn.md`；设计在 `docs/design/gpu/`（`README.cn.md`、`placement.cn.md`、`plan.cn.md` 的 S1–S10）。

## 0. 目标

"相对理想"指：一个写了 `#gpu` 的训练程序，经 `tiles::compile`，**前向与反向的张量算子都在设备上跑**，参数与中间量**在训练步之间留在设备上**，只在程序真要看值的地方搬回主机；结果与主机执行在声明的容差内一致；速度与 PyTorch CUDA 同量级。论文 RQ2 的 GPU 部分要的就是这个，以 C2（`showcase/c2-mlp-mnist/train.cml`）为验收程序，transformer（`benchmarks/transformer/model.cml`）为第二个。

## 1. 现状一句话

放置语义与拒绝（S1–S5）扎实、有测试；CUDA 内核是运行期生成源码经 NVRTC 编译。**缺的是让训练程序真正上设备的那一半**：算子覆盖不够（C2 缺 9 个、transformer 更多）、只有前向上过设备（−17%）、设备值还是 tiles 私有类型（S6）、执行同步等待（S8）、调用之间每次上传写回（S7 后半）、没有形状缓存（S10）、两个验收程序里没有 `#gpu`、没有端到端读数。

## 2. 工作包（按先后；P0–P5 冻结前，P6 起冻结后）

### P0 构建与环境：找得到 CUDA，找不到时说清楚
- CMake 对"有头文件与 NVRTC、没有 nvcc"的安装也能识别：读 `CUDAToolkit_ROOT`/`CUDA_PATH`，给 `CMakePresets.json` 一个带提示的预设；`find_package` 不再 `QUIET` 地退成"只做源码检查"，配置摘要醒目地写出 GPU 后端有没有、用的哪个 CUDA。
- `build-info` 与运行中的 `camel` 能报出 GPU 后端状态与驱动/NVRTC 版本，读数 meta 从这里取。
- 验收：工作站（12-02 那个残装 CUDA）不手工注入 PATH 就构建出带后端的产物；没有 CUDA 的机器构建照常成功、日志一行说明。

### P1 算子覆盖：一张表，先 C2 后 transformer
- **先修结构**：今天有两份"哪些算子能上设备"——区域筛选读 `graph_regions.cpp` 的 `operations()`，直接编译路径（`compiler.cpp`）另认 `slice argmax_axis matmul_grad_lhs/rhs permute_inverse cast cast_like` 等。收成**一张表**，两条路都读它；拒绝、census、编译都问同一处。
- C2 缺的：`softmax_cross_entropy` 及其梯度、`adam`/`adam_state`（与 `sgd`）作为逐元素更新内核、`take`、`slice`、`argmax`、`strict_eq`、relu 反向的 `gt` 与 `cast_like`、`matmul_grad_lhs/rhs`、`float(...)` 一类转换（`ftod/dtof`）。用 `tiles::census` 对 C2 跑出实际缺口清单再补，不按猜。
- transformer 缺的（P1 第二批）：`layer_norm`、`softmax`、`gelu` 及三者梯度、`permute_inverse`、`where`、批维 matmul（rank>2）。
- 稠密矩阵乘按论文立场"内核生成交给现有系统"：f32 GEMM 走运行时打开的 cuBLAS（今天只有 bf16 走它），与 CPU 侧运行时打开 OpenBLAS 是同一个原则；逐元素与归约继续生成。
- 验收：census 对 C2 报零缺口；每个新内核有"设备结果与主机逐位或在容差内一致"的用例（`--devices cpu` 也跑同一用例）。

### P2 反向上设备
- 前提（核心层，决策者的开发子代理在做，事项 `tiles-backward`）：库的求导变换在函数已知时由 `std::macro` 展开成张量图；变换派生的区域继承原区域的 `#gpu` 标签。
- tiles 侧：`std::macro tiles::compile` 流水线下，C2 的反向区域 `TILES_PLACEMENT` 显示 `body=gpu`、`host=0`；仍在主机的逐个给理由。程序里先 `with_grad` 再 `tiles::compile` 的写法同样成立。
- 验收：对拍表 tiles 那 5 条（`internal/plans/2026-12-02-vjp-library-refusals.tsv`，owner=tiles-lane）在 `--devices cpu` 与真卡上都过。

### P3 驻留：训练步之间不来回搬（S7 后半）
- `#gpu` 函数之间的调用不再"入口上传、出口写回"；循环状态（参数、优化器状态）留在设备；`#cpu` 块与 `LoopCond` 读设备值是唯一的观察点，只在那里下载。
- 验收：C2 训练循环每步的传输次数与字节数（`TILES_RESIDENCY`/profile 计数）为"每步只搬 batch 输入与标量 loss"，读数写进 meta。

### P4 C2 端到端：测试与读数
- C2 加 `#gpu` 版本（或在流水线上由遍加标签），进 `test/plans/gpu/`：设备训练与主机训练按声明容差一致（离散结果、效应完全一致）。
- 读数：同 dtype、同步数，与 PyTorch CUDA 对照，两侧都含数据搬运；meta 写明"搬运"算哪些（上传、下载、调用级、是否含同步等待）。按负责人 12-02 定的测量口径（启动/首次/稳态三个数，中位数与 95% 置信区间）。
- 给 GPU 计划排固定的卡时段：11-29 有 146 条里 124 条因无空闲卡跳过，日常门禁不能当作覆盖。

### P5 HotSpot（Rodinia）
- 车道已在移植（事项 `cc-eval-readings`，H1）。tiles 侧：二维模板计算能编、能在设备上跑；编不了就补，补不了说清卡在哪个算子。

### P6 设备值即数组值（S6）——冻结后
- 删掉 tiles 私有的 `DeviceType`/`DeviceValue`：设备上的数组就是普通数组值，放置写在 `mm::Block::device_`；设备上的原地写。

### P7 异步（S8）——冻结后
- 设备值可以是"待完成"的，调度只在观察点等；公共执行不再在返回前 `wait()`。

### P8 整段编译与缓存（S9 后半、S10）——冻结后
- 一个作用域连同同放置的被调图编成一个单元；形状签名字典、符号维编一次、磁盘持久缓存（带重新校验与失效）。

### P9 设备上的控制流（G4）——冻结后
- 动态轮数循环、while、嵌套循环在设备上执行，训练主循环可整体下放。

## 3. 施工约束（与全项目一致）

- 同一件事一条规则：算子能力一张表；不按算子名写特例；后端不自己推导语义。
- 外部库（CUDA 驱动、NVRTC、cuBLAS）一律运行时打开，不做编译期链接依赖。
- 诊断只在 profile 构建、只用 `CAMEL_PROFILE` 一个开关；不新设 `CAMEL_*` 环境变量。
- 计时只在工作站；构建机只判对错。初步读数随时可量，标 `prelim-not-quiet`。
- 与核心层的接口：库变换的宏展开、标签继承、SSA、节点种类（BIND/BRCH）由决策者的开发子代理在 `dm/core-*` 枝上做；tiles 侧只读这些结果，冲突先问决策者。
- 提交说明与代码注释不写任务编号、日期、角色；不强推；推前合当前 integration。
