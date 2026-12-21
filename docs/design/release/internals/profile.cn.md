# 运行剖析：`std::profile` 的会话与调试构建的追踪器

## 为什么

要回答"一次运行花在哪里"，需要的读数散在各处：算子调用在调度器里，循环的轮在三个后端里，分配在分配器里，设备的启动与搬运在模块里，编译的各阶段在驱动里。读数不能改变被读的东西：不要求读数时，热路径上不能多出可见的代价；要求读数时，读数的计数要在并行调度器的各个工作线程上都正确。所以剖析是**一个进程级的会话**：各处的埋点只调会话的函数，会话自己判断是否在记录，汇总与打印都在会话里；遍 `std::profile` 是会话的开关与参数，不是读数的来源。

另一类读数是逐事件的追踪（函数进出、内存、文件、异常，导出给 Perfetto 看），它的量级、代价与用途都不同，只在调试构建里有，单独成一块（第 6 节）。

## 1. 位置与构建开关

- 会话与计数：`src/kernel/profile/profile.cpp`，接口在 `src/kernel/include/camel/profile/` 下的 `profile.h`（会话）、`operators.h`（算子的计时垫片）、`allocation.h`（分配记账）、`counters.h`（逐线程计数）、`build_mode.h`（构建开关）。遍本身在 `src/stdlib/std/profile/profile.cpp`（`CAMEL_PASS_KERNEL` 登记 `std:profile`），声明在 `src/stdlib/std.cml` 的 `profile`。
- **构建开关与运行开关是两件事**。`camel::profile::kProfile` 由构建决定（`CAMEL_PROFILE_BUILD`：profile 配置为 1，Release 与 Debug 为 0），所有只在剖析构建里才需要的计数写成 `if constexpr (kProfile)`，Release 里既没有读时钟也没有写计数。选 `if constexpr` 而不是 `#if`，是为了每种配置都编译两侧的代码，只编一种配置的合并不会把另一侧的编译错误藏起来。构建开关不改变打印什么：打印什么只由遍的参数决定，剖析构建与 Release 的行为相同，只多了能回答的代码。
- **运行开关**：会话默认关；每个埋点是一次读标志的调用，标志在 `libcamel` 里（`enabled()` 是导出函数而不是导出变量，因为 Windows 的动态库不导出变量）。内核自己的热路径用 `enabledInline()`：库内就是标志本身，剖析构建以外恒为 `false`，编译器折掉分支。
- 逐线程的计数（`counters.h`）：每线程一份记录，只写自己的那份，没有原子操作也没有共享缓存行；`totals()` 在最后一次调用返回之后才把各份相加。这使得计数可以留在被测的区间里。嵌套的计时作用域只算最外层，被调用者的工作已经在里面，避免把"调用本图的图"算两次。

## 2. 会话记什么

读数来自五个地方，每个都由所在的模块上报，会话只汇总：

- **算子**：每个算子一行（按 URI），记调用数与总耗时。调度器解析算子时用 `profiledOperator(uri, op)` 换成计时垫片，需要原算子时用 `unwrapThunk` 取回（取名字、做比较的地方）。会话关时 `profiledOperator` 原样返回，什么也不变。可计时的算子数有上限（`kMaxTimedOperators`），超出的算子不计时，报告里数出并说明。垫片记一对时钟读数和两次宽松的原子加；报告会打印测得的一对时钟读数的代价（`measurementOverheadNs`，第一次出报告时现测）。
- **分配**：Camel 的分配器（数据块空间、自动回收的堆、永久空间）对自己服务的每次分配计时，会话把它记到**同一线程上正在执行的最内层算子调用**上（线程局部的当前算子，调用者恢复），所以一次分配只进一行。报告每个算子行因此多出：在分配器里的时间、分配次数、其中的数据块数、请求的载荷字节。图空间与元空间是编译期空间，不计；`new`、`std::vector` 的缓冲与内核里的 `memcpy` 不经 Camel 的分配器，看不见，报告说明这个界限。
- **步（step）**：一步是程序里某个循环的一轮。三个后端与宏求值器的循环收尾共用 `loopEnd`（`src/stdlib/std/exec/include/camel/execute/loop_frame.h`），在那里调 `loopRound(origin)`。报告对每个跑过的循环读每轮的数，把"每轮算子数最多"的循环当作程序的步循环（训练循环的一轮就是一步，嵌在里面的循环每轮算子更少）。步行里还有这一轮的分配次数与代价。步的边界只在启用会话的那个线程（驱动线程）上取，程序自己的循环就在那里跑。
- **融合组**：后端对一组节点一次性执行的算子（`src/stdlib/std/exec/include/camel/execute/fusion_group.h`）不是一次算子调用，所以有自己的一行：命名它的属性、成员算子（执行顺序）、运行次数、内核耗时。成员没有自己的算子行；组行的执行数加上算子行的调用数，是程序的算子执行总数，每次执行只数一次。一个组名对应一个内核、一种形状，第一次执行定下成员表。
- **设备**：模块在做事的地方上报：内核启动（`kernelLaunch`）、主机与设备间的搬运（`transferToDevice`、`transferToHost`）、同步（`synchronise`）、设备上的运行时编译（`deviceCompile`）。后端名与设备名由 `setBackend`、`setDevice` 记下。
- **编译与运行时的阶段**：驱动的阶段记录器（`src/kernel/include/camel/utils/phase_timer.h`，解析、GCT、GIR、各遍、运行）在遍 `std::profile` 出现时打开，会话读它的快照；不是算子调用但费时的运行时工作用 `PhaseScope` 或 `phaseTime(name, ns)` 报成阶段行（`exec:plan`、`fvm:bytecode`），不进算子计数，也不进"算子调用内的时间"。

另有三项与存储复用有关的读数：每个执行计划构建时写下的更新标记（`planUpdateMarks`：决定复用输入存储、交给数组自己的计数、决定拷贝的更新节点各多少），更新算子询问数组"能否原地写"得到的回答（`arrayCountAnswer`），以及每个数组原语整体搬动载荷的次数、元素数与字节（`arrayCopied`，按 `ArrayCopySite` 记在哪个原语里，包括 `Block::grow` 为扩容搬字节）。前两者并排读，能看出"计划这么决定"与"数组实际这么回答"是否一致；后者补上分配计数看不见的一半——复用数据块的拷贝不分配，从任何分配计数里都看不到。

## 3. 遍的参数与独立的读数

`std::profile` 的参数在驱动读完遍的调用后交给会话（`setReportOptions`、`setJsonPath`）：`top`（算子表行数，0 为全部）、`hints`（是否报"留在主机上的逐元素循环"）、`json`（另写一份 JSON 报告）、`report`（是否在运行结束时打印文字报告）。`report=false` 用于只想打开某个诊断（效应追踪、分配统计）而不想在程序输出上多出报告的场合。

有几项是**独立的读数**，各有自己的开关，不启动会话：

- `opstats`（`setKernelTiming`）：由模块的内核调度表发出计时垫片并在运行结束时每个算子一行（调用、总时间、每次时间）。模块的内核表在编译时就建好，所以这一项必须在第一个模块解析之前确定，由 `pipelineAsksKernelTiming` 在建遍之前向各个已登记的读者（`registerKernelTimingProbe`）询问，读者按遍的声明读参数，不读文字；没有登记读者的进程答"否"。
- `variant_trace`（`setVariantTrace`）、`commit_check_counts`（`setCommitCheckCounts`）、`live_version_holders`（`setLiveVersionHolders`）：各一行一行地输出重定位时类型不一致的值、每次提交检查的计数、回收器每次清扫看到的根。后两项只有剖析构建带打印它们的代码；标志本身在所有构建里保留，使打印的位置不必再问一次构建。
- 效应追踪（`camel::core::effect_trace`）：见 `kernel-support.cn.md` 第 4 节。

## 4. 报告

`reportText(os, options)` 写文字报告并停止记录；`reportJson(options)` 返回同样内容的 JSON，**不**停止记录（给测试与工具）。报告的构成：后端与设备、编译与运行阶段、算子表（含分配列）、融合组、步（含每轮的算子与分配）、设备（启动、搬运、同步、设备上编译）、存储复用与数组拷贝、没有计时的调用数、"留在主机的逐元素循环"提示。

提示（`HostLoopHint`）是遍在程序图上找出来的：对每个 `LOOP` 节点，看循环体是否是一条纯的逐元素链（每个算子 `pure` 且 `elementwise`，没有 `PICK`，没有函数调用，没有效应），是则一次内核就能做一轮；`reason` 写成一句话，说明为什么没有上设备。这条判断只读算子表里的事实与图，不读循环的来源。`noteLoopPosition(origin, position)` 由同一个遍记下每个循环在源码里的位置，步的报告据此写文件与行号，而不是 origin 编号。

## 5. 不变式

- 会话关时，埋点的代价是一次调用加一次标志读取；剖析构建以外的内核热路径不留这次调用。
- 一次算子执行只被数一次：融合组的成员没有算子行，算子行与组行互不重叠。
- 一次分配只记在一个算子行里（最内层）。
- 步循环由数据选出（每轮算子数最多），不由名字选。
- 运行结束时的文字报告由命令行驱动写出，且只写一次（`src/tools/camel-cli/main.cpp`：运行自己的结束与退出处理两处里先到者写）。报告不读程序的源码，只读图、算子表与会话的计数；位置来自 origin。
- 读数的开关都是遍的参数，不读环境变量（原则 9.3）；唯一的例外是阶段记录器的 `CAMEL_TIME_PHASES`，它只决定把报告写到哪里。

## 6. 调试构建的追踪器

`src/kernel/profile/advanced/`、`core/`、`tracers/`、`analysis/` 是一套事件追踪：

- **事件与缓冲**（`core/event.h`、`buffer.h`、`sender.h`、`trace.h`）：事件是 Chrome trace 格式的一条（名字、类别、相位 `B`/`E`/`i`/`X`/`C`、时间戳微秒、线程、参数）。生产者把事件推进带锁的队列（`TraceBuffer`），一个后台线程（`TraceSender`）取出写文件，使写文件不进被测线程。`TRACE_EVENT_*` 与 `TRACE_FUNCTION()` 是埋点宏，**只在 `NDEBUG` 未定义时存在**，Release 里展开为空。
- **三个追踪器**（`tracers/`）：`CallTracer` 记函数进出、内存分配与释放、文件打开读写、异常的抛出与捕获，可限最大深度；`CompilerTracer` 记编译各阶段（词法、语法、语义、类型检查、代码生成的起止与错误）；`VisualTracer` 把事件写成 Chrome trace 的 JSON 文件（`startTracing`、`recordEventBegin`、`recordEventEnd`）。
- **`AdvancedTracer`**（`advanced/advanced_tracer.h`）：进程唯一的总开关（`getInstance`），`Config` 选开哪几类追踪、最大调用深度、最短时长、采样率与样本数、包含与排除的函数名、输出文件与 Perfetto 输出文件、是否生成调用图与汇总。`start_advanced_tracing`、`stop_advanced_tracing`、`generate_advanced_report` 是对外的三个动作。
- **分析**（`analysis/`）：`statistics` 汇总（调用次数、总时与自时、热点），`perfetto_integration` 把事件写成 Perfetto 能打开的文件，`--profile-mode full` 时在写完后打开 Perfetto 界面。
- **入口**：`camel` 命令行的 `--profile` 与 `--profile-mode normal|full`（`src/tools/camel-cli/config.cpp`）、内建模块 `profiler` 的算子（`src/kernel/builtin/operators/profiler.cpp`，让 Camel 程序自己开关追踪并按函数名打点）、独立工具 `camel-profiler`（`src/tools/profiler/main.cpp`，`start`、`stop`、`report` 三个子命令）。Release 里这些入口存在，但追踪器不在，`camel-profiler` 直接说"Release 构建里没有"并以非零码退出。

追踪器与第 2 节的会话互不依赖：会话回答"各算子、各步、各设备花了多少"（常驻、可在发布版里用），追踪器回答"这一段时间里发生了什么事件、顺序如何"（只在调试构建、量大）。
