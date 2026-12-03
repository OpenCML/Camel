# C2 标准 B100 的配对 CUDA 时间线

同一块 RTX 4060 Ti 上顺序采集 Camel Tiles 和 PyTorch eager CUDA，各运行一次。每侧预热 4 步，再测量 16 步。两侧读取同一份标准 MNIST 数据、相同的初始参数和样本顺序，逐步读取标量 loss，最后将四个参数数组取回主机。保存检查点的磁盘 I/O 在计时窗口之外。20 步的 loss 最大绝对差为 `2.61e-8`，四个最终参数数组的最大绝对差为 `6.85e-7`。[先前的 B100 预实验](tiles-c2-standard-b100-20261203-221734.json)使用同一安装和输入。[采集元数据](tiles-c2-paired-cuda-timeline-20261203.meta.json)记录完整构件与输入散列、API 明细、边界和原始采集位置。

| 项目 | Camel 次数 | Camel 毫秒 | PyTorch 次数 | PyTorch 毫秒 |
| --- | ---: | ---: | ---: | ---: |
| 程序计时的 16 步窗口 | | 53.083 | | 26.934 |
| GPU kernel 执行 | 512 | 2.369 | 432 | 2.314 |
| GPU H2D 拷贝 | 444 | 2.765 | 32 | 0.439 |
| GPU D2H 拷贝 | 340 | 2.287 | 20 | 0.052 |
| 主机 launch API | 512 | 4.169 | 432 | 5.723 |
| 主机同步 API | 423 | 7.416 | 53 | 1.655 |
| 主机提交拷贝的 API | 784 | 5.010 | 52 | 1.405 |
| 主机其他 CUDA API | 2,896 | 5.257 | 484 | 0.102 |
| 主机 CUDA API 区间并集 | | 21.852 | | 8.884 |
| GPU 活动区间并集 | | 7.421 | | 2.805 |
| 主机 CUDA API 与 GPU 活动的重叠 | | 6.869 | | 1.234 |
| 主机同步 API 与 GPU 活动的重叠 | | 4.509 | | 0.445 |
| 窗口内无记录到 CUDA API 的时间 | | 31.231 | | 18.050 |
| 窗口内无记录到 CUDA API 或 GPU 活动的时间 | | 30.678 | | 16.480 |

**设备活动。** Camel H2D / D2H 实际分别传输 `27,570,296` / `26,731,688` 字节，PyTorch 分别传输 `5,030,400` / `407,208` 字节。Camel 的 512 个 kernel 包括 352 次驱动 launch 和 160 次 runtime launch，后者包含 64 个 cuBLAS split-K 归约 kernel。先前 Camel profile 的 448 是自身计数器的范围。每侧都能用 CUPTI correlation ID 将窗口内的所有 kernel 和拷贝关联到对应的主机 API。该安装的 Camel profile 字节差额与 Nsight 实测略有差异，分别少记 12,288 字节 H2D 和 512 字节 D2H。

**主机 API。** Camel 实测 326 次 `cuStreamSynchronize`、96 次 `cuEventSynchronize`、1 次末尾 `cuCtxSynchronize`。另外 182 次 `cuStreamWaitEvent` 在流上插入依赖，API 耗时合计 0.096 ms，归入其他 CUDA API。PyTorch 有 52 次流同步和 1 次末尾设备同步。同步行统计调用的主机经过时间，其中包括驱动处理和等待。GPU 同步期间仍可运行，每侧的重叠已单列。Camel 的内存申请 / 释放 API 合计 4.132 ms，流创建 / 销毁合计约 0.695 ms，事件创建 / 销毁合计 0.077 ms。当前采集没有 `cuCtxPushCurrent` / `cuCtxPopCurrent` 记录。PyTorch 的 CUDA API 同时出现在主线程和另一条线程上，表中用区间并集计算窗口的剩余时间。

**主机采样。** 这对 Nsight 时间线给出 CUDA API 之外的窗口长度，里面仍可能包含框架工作、主机算子、调度和操作系统等待。当前权限下 Nsight 禁用了 CPU 栈和上下文切换，另试 Samply 的 ETW 路径返回无效句柄。独立的一次 Camel VTune 软件采样成功解析 FVM 和 Tiles 的 PDB 栈。按 `time.cmo!__time_timed__` 祖先筛选并排除读取 NPY 的 setup 栈，训练调用内可见 `tiles::prepareProgram` 下的生成、校验和 storage planning，`DeviceRun::retainAllocation`、`uploadValues`，以及驱动 launch 和释放。该次 `timed` 用时 84.934 ms，只有六个可归到训练的栈分支，FVM 在父帧出现。采样粒度不足以估计解释器独占 CPU 时间，PyTorch 也没有配对的 CPU 栈读数。

**窗口。** Camel 使用原程序 `time::timed` 的 53.0831 ms，并用测量末尾的 `cuCtxSynchronize` 和首个训练流调用约束 SQLite 中的时间戳。预热后应答至计时开始之前的四次参数拷贝（407,080 B）被排除。边界仍允许一个 1.892 µs 的 `cuStreamDestroy_v2`，表中其他 CUDA API 只列确定在窗内的调用。PyTorch 在原有 `perf_counter_ns()` 两侧添加 NVTX 范围，按源码包含四次参数回读及最后的设备同步。Nsight Systems 2024.5.1 在 630.20 驱动上使用其 CUDA 12.6 CUPTI 库。采集含入侵开销，且没有确认工作站空闲。这一对时间线用于归因，正式的时延分布需使用原基准的无跟踪重复运行。
