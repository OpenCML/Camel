# 内核的支撑设施：进程级状态、日志、断言与诊断读数

## 为什么

内核是 `libcamel`；模块是单独的共享对象（`.cmo`，以 `RTLD_LOCAL` 装载），命令行、调试器、语言服务器是各自的可执行文件；Windows 上的动态库只导出函数、不导出变量。凡是"整个进程只该有一份"的东西——日志阈值、控制台的锁、只做一次的初始化、开关——如果写成头文件里的函数局部静态或全局变量，每个共享对象会各得一份，开关在命令行里设了，另一边的代码读不到；两个模块各有一把锁，等于没有锁。这一篇讲内核里解决这件事的小设施，以及一类特殊的出口：不属于程序输出、只在被问到时才有的诊断读数。

写进来的东西共同的规则有三条：

1. **进程级状态的存储在 `libcamel` 里，别处经导出的函数读写**。头文件里不放有状态的 `static`。
2. **不求读数时没有代价**：关着的时候是一次标志读取，或者在发行构建里根本不存在。
3. **程序的输出归程序**：诊断读数写到标准错误或指定的文件，不进标准输出；开关来自命令行或遍的参数，不来自环境变量（原则 9.3），环境变量只决定去哪里找文件或终端呈现。

## 1. 进程级的共享：`once`、`console`、`big_stack_thread`

文件在 `src/kernel/include/camel/utils/`，实现在 `src/kernel/utils/`。

- **`runOnce(key, action)`**（`once.h`）：对一个字符串键，整个进程只运行一次 `action`，哪个模块先问就哪个运行。状态在 `libcamel` 里，`key` 是各模块共享的名字。`action` 抛出则视为没有运行，下一次调用重试（`std::call_once` 的规则）：环境造成的失败，第一次报告了，后来同一进程里可能成功。
- **控制台**（`console.h`）：程序的文字到标准输出与标准错误的唯一通道。没有次序的调用在并行调度器下同时运行，一次 `print` 必须整条出来，不能被另一次的文字切开，所以每次写入在一把进程级的锁下完成；两个通道共用这把锁，标准错误的写在标准输出已经出去之后，两者到人眼前的次序就是程序写的次序。锁在 `libcamel` 里，不在写它的模块里（原因见开头）。
- **`BigStackThread`**（`big_stack_thread.h`）：能指定本地栈大小的线程。求值器在本地栈上嵌套，默认递归上限是按 8 MiB 栈量出来的；不指定大小的线程得到什么随平台：glibc 取进程栈限制，Windows 取可执行文件头里的值（1 MiB，除非宿主另外链接，如 Python 的 `python.exe`），macOS 固定 512 KiB。`std::prl` 的工作线程经它创建（构建时把它放在 Taskflow 工作线程里 `std::thread` 的位置），使三个平台上都不低于 `kWorkerStackBytes`；`std::cpp` 生成的程序在这样的线程里跑 `main`，使栈够递归上限。头文件只用标准库与平台线程接口，因为生成的程序也包含它。

## 2. 日志

`src/kernel/include/camel/utils/log.h`，`src/kernel/utils/log.cpp`、`log_format.cpp`。

- **等级**：`Trace < Debug < Info < Warn < Fatal`，`Off` 关全部；消息等级不低于全局阈值才输出。`CAMEL_LOG_DEBUG` 与 `CAMEL_LOG_TRACE` 在发行构建（`NDEBUG`）里展开为空，另三个一直存在。
- **范围（scope）**：每条日志带一个点分的范围名，`CAMEL_LOG_SCOPE("a.b")` 在一个 `.cpp` 里声明一次，不带 `_S` 的宏用它，带 `_S` 的宏每条显式给。`SetScopeAllowPrefixes` 非空时，范围必须等于某个前缀或以"前缀加点"开头才输出。`LogCategoryPreset`（`Wall`、`Extra`）是一组预设的范围集合。
- **懒求值**：宏先问 `ShouldEmit`，通过了才构造消息，所以关着的时候格式参数不会被求值；构造贵的（扫目录、打印大图）用 `camel::log::emit_lazy`，传一个返回 `std::string` 的函数。
- **输出流**：可以挂多个输出流（`AddOutputStream`/`RemoveOutputStream`），整条日志写到所有流，一把锁保证整条不被切开；颜色另有开关。
- 调试器与命令行的 `verbose`、`-v`、`-l` 都设的是这个全局阈值，同一个意思。

## 3. 断言与不变式检查

`src/kernel/include/camel/utils/assert.h`，`src/kernel/utils/assert.cpp`。

- **`ASSERT`**：记录代码相信什么，`NDEBUG` 下展开为空。失败时报告（带栈）并中止；若装了断言处理函数（调试器装两个），则抛 `cml::AssertionFailure`，让调试器把它显示为异常并保留出错位置。
- **`GUARD(condition, reading)`**：所有构建里都在的检查，用于"代码依赖它成立"的条件——失败意味着往缓冲区外写、跟随失效指针、把值读成别的类型。条件与位置同 `ASSERT`，报告写出越界的**值与界**（`reading`），抬头是 `Camel Invariant Violation` 而不是 `Debug Assertion`，使发行版里的这个检查读起来不像一条构建期的提醒；加的分支从不进入，按被预测的分支付代价。判断用哪个：它失败后如果程序只是少了一项诊断，用 `ASSERT`；如果程序会走进未定义行为，用 `GUARD`。
- 失败路径的打印放在 `assert.cpp` 一处：打印需要 `<iostream>` 与 `<format>`，而这个头被每个翻译单元包含，所以不让它们各自解析。

## 4. 诊断读数

这类读数共同的形状：默认不存在；有人在命令行或遍的参数里要，才出现；写到诊断一侧；定义在 `libcamel` 里。

- **`--trace <区域,...>`**（`src/kernel/include/camel/core/trace.h`，`src/kernel/core/trace.cpp`）：编译器各区域的逐步读数（`transforms`：导数遍的 `TRANSPOSE`、`REINTERP`、`SPLIT`、`JVP` 行；`plan`：计划的引用点；`effects`：效应收缩的汇总；`fold`：折叠遍的计数）。**流与静音只在这里定义一次**：区域只登记名字（`traceAreas` 一行），每个地方问 `trace(area)` 得到一个流，写它一向写的文字，不加前缀——被计划钉住的读数必须逐字节不变，这个文件拥有的只是"这些字节是否写出"。问的区域开着得到标准错误，没开得到丢弃的流，所以每个调用点仍是一条表达式，不必知道开关存在。开关不是环境变量，也不是遍参数：测量过，钉读数的两条计划写 `args = ["${case}"]` 且不点名任何遍，参数无处可挂。`enableTraceAreas` 读 `--trace` 的值并回报第一个不在登记表里的名字，命令行据此拒绝运行而不是静默地什么也不追踪。拒绝一个变换不是读数，不走这里：被拒绝的变换的那句话在标准错误上永远出现，从未听说 `--trace` 的人也读得到为什么。开关的存储在 `trace.cpp` 而不是头文件的内联静态，因为读它的在 `libcamel` 里、写它的在可执行文件里，头文件里的函数局部静态会各得一份，命令行设的开关永远到不了变换。
- **效应追踪**（`src/kernel/include/camel/core/effect_trace.h`）：`std::profile effect_trace="<文件>"` 时，每个在算子表里**不是纯的**算子在被调用时往文件追加一行 JSON：`seq`（进程内效应调用的序号）、`uri`、`stage`（`macro` 为宏求值器提前算时，否则 `run`）、`origin`（源码位置，1 起，后端不报或节点由遍合成时为空）、参数文本的 SHA-1 与文本本身（超过 2048 字节截断并标 `payload_truncated`，哈希覆盖全文，参数在算子运行前取）。钩子装在把 URI 解析成函数的地方（`ExecutorManager::find`）：有效应的算子被换成一个垫片，所以每个后端、包括机器码，都无需各自的调用钩子就被覆盖；解释器另在调用前用 `setSite` 发布节点的 origin。没设文件时什么也不包，代价是每次算子解析一次缓存标志的测试。两次运行的效应序列可以逐行比对，这是"换了遍序或后端之后行为不变"的检查手段。
- **阶段计时**（`src/kernel/include/camel/utils/phase_timer.h`，`src/kernel/utils/phase_timer.cpp`）：`camel --time-phases[=<文件>]`（或 `CAMEL_TIME_PHASES=<文件>`，`-` 为标准错误）把一次编译的墙钟与 CPU 时间（用户加系统，平台没有则 -1）、有计数分配器垫片预加载时的分配次数与字节，按阶段（启动、解析、GCT、GIR、各遍、拆除）写成一个 JSON。两种时间回答不同的问题：墙钟是用户等多久、会被主机负载拉长；CPU 时间是阶段自己花了多少，是回归上限该对照的量。阶段是命名的区间，可以嵌套（一个模块的 GIR 阶段包含它导入的模块的阶段）也可以重复（每个模块一个 `gct`），只放在整个阶段（一个模块、一个遍）的外面，不放进节点循环，所以关着时的代价是两端各一次标志读取与一个分支。记录器是进程级的，只服务驱动编译的线程，别的线程打开的作用域被忽略（嵌套无法区分）。`enable(path)` 要一份报告文件，`enableRecording()` 只记录不写文件——给 `std::profile` 的报告读快照（`profile.cn.md` 第 2 节）；`counting()` 问是否有人会读计数，只为产生计数而做的工作（遍历树数节点）在它之下做。
- **`memperf`**（`src/kernel/include/camel/utils/memperf.h`）：分配的按大小桶计数（小于 16、64、256、1024、4096、16384、65536 与以上）与计时，由编译期宏 `MEMPERF_ENABLED` 打开，命令行在 profile 运行里启停它并打印分配分布（`src/tools/camel-cli/main.cpp`）；不定义时整块不存在。
- **`DebugBreakpoint`**（`src/kernel/include/camel/core/debug_breakpoint.h`）：调试构建里的"按类型暂停点"（`alloc`、`gc` 等）：埋点处 `Hit(type, context)`，类型被启用且装了处理函数才调用；`NDEBUG` 下 `Hit` 是空的内联函数，状态是函数局部静态，首次使用才建，无全局初始化。它只管调试构建的钩子；发行构建也有的调度器钩子是 `ExecutionObserver`（`pass-framework.cn.md` 第 6 节）。
- **`GlobalConfig::IsInspectionMode`**（`src/kernel/include/camel/core/global_config.h`）：调试器编译程序前置位的一个标志，解释循环、机器码蹦床与并行交接据此保留可观察的位置。内核拥有这个标志，内核之外的库经导出的函数读写，库自己的翻译单元用 `InternalGlobalConfig` 直接访问，使"组件形状"（`cmake/layout-blocks.cmake`）不要求每个库里都有这个变量的存储。

## 5. 小而共用的数据设施

- **只增表**（`append_only_table.h`）：`索引 -> 条目`，条目永不搬动。两层结构：索引的高位选段，低位选段内的条目；增长只分配新段，不碰旧段，所以别的线程追加时，已有条目的引用仍然有效。`append` 由调用者串行化（所属的表持自己的锁）；`operator[]` 不加锁，只要索引来自已完成的 `append` 并经某种同步（锁、线程启动、原子）到了读线程——段指针以 release/acquire 发布，条目在索引出现之前已构造完。条目一次一段默认构造，不单个销毁，随表释放。这是图数据模型里全程序的符号表、算子表用 32 位索引互相指代的存储（`graph-model.cn.md`、`operators-and-resources.cn.md`）。
- **指针集**（`pointer_set.h`）：一个数组里的非空指针集（开放寻址、线性探测），不能删。给"每张图插一次"的全程序遍历用：`std::unordered_set` 每个元素分配一个节点，在这些遍历里占主导。
- **计数器式随机数**（`philox.h`）：Philox4x32-10，按键取随机的算子（`random::key`、`split`、`permutation`）与 `std::cpp` 生成的程序包含**同一份**头文件，所以一个键、一次分裂、一个排列在每个调度器、每个平台、翻译出来的 C++ 里是同样的比特；只用标准头文件与整数运算，无状态，每个函数是实参的纯函数；布局固定（键是 128 位，存成结构体 `{hi: int, lo: int}`），`split` 与 `permutation` 的域常数固定，`permutation` 按 Lemire 的拒绝法逐次抽取并把"已拒绝几次"当作流位置的一部分。
- **跨平台一致的分布**（`random.h`）：`std::mt19937_64` 的比特序列是标准规定的，但 `std::uniform_int_distribution`、`std::normal_distribution` 各标准库不同（libc++ 与 libstdc++ 抽出不同的数），所以 `random`、`sim`、`tensor` 都用这里的函数：单位区间取 64 位引擎输出乘 2^-64 并保持小于 1，整数用 Lemire 的几乎无除法的方法，正态用 Marsaglia 极坐标法（一对接受的值给两个数，第二个留给同一 `NormalSource` 的下一次抽取），对数用 fdlibm 的 `e_log.c` 以普通双精度算术写出（平台的 `std::log` 最后一位各库不同）。每个表达式按写的样子求值，不允许浮点收缩（`a*b+c` 融合成一条指令会改变最后一位）。这支持原则 11.5：同样的值在各平台上写成相同的字节。
- **路径与文本**：`path.h` 在 UTF-8 与文件系统的路径间转换（`pathFromUtf8`、`pathToUtf8`：`std::filesystem::path` 的窄字符串构造函数按进程代码页解码，源根不在代码页内就会指向不存在的文件）；`utf8.h`、`escape.h`、`number_text.h`、`format_spec.h`、`template.h` 是字符串类型的语言规则（原则 11.1、11.5）的实现；`sha256.h`（缓存与检查点的内容键）、`install_layout.h`（安装布局，见 `host-and-install.cn.md` 第 6 节）、`dll_path.h`、`env.h`（环境变量的唯一读取点）。

## 6. 不变式

- 进程级的状态只有一份，存储在 `libcamel`，经导出函数访问；
- 关着的读数不改变程序的任何输出、顺序或耗时（超出一次标志读取）；
- 发行构建里不带仅供调试的钩子，但带发行版也需要的 `GUARD` 与 `ExecutionObserver` 的指针读取；
- 诊断读数的开关只来自命令行与遍的参数；
- `ASSERT` 表达"我相信"，`GUARD` 表达"我依赖"，两者不混用。
