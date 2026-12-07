# `libcamel` 拆成运行时库与编译器库：设计稿

本稿写给负责人审，审过后按第 5 节的卡交协调者的车道施工。依据是原则 10.5、10.6 与讨论记录里"`libcamel` 拆成运行时库与编译器库，去掉 `standalone`"一条；`std::cpp` 本身的设计在 `docs/design/release/backends/cpp.cn.md`（下称 cpp 第 N 节）。行号取自 fsh-dev `d5c7eb2005`；行数是 `wc -l` 的原始行数，含注释与空行，只用来比大小。

---

## 1. 为什么

今天所有 C++ 都在一个 `libcamel` 里：内核、解析器、编译器、三个执行后端与 JIT、内建算子、全部的遍。谁要执行 Camel 程序，谁就背着整个编译器。

`std::cpp` 为了让生成的程序不背编译器，另写了一份运行时：`camel/standalone/` 下 23 个头文件、6050 行，有自己的字符串、数组、格式化、整数运算、故障报告与命令行参数；遇到没有翻译的算子，再经一座桥把值逐个拷进 `libcamel` 去调。结果是同一套运行时语义有两份实现，一处语义改动要改两遍（整数细则、浮点除以零都要同时改 `std/builtin/operators/ops.cpp` 与 `standalone/num.h`），一致性只能靠 174 个对照程序逐字节比出来。

拆库要做到三件事：

- **部署出去的程序不带编译器。** 程序跑起来需要的是值、内存、算子的执行、故障报告，执行运行时产生的函数时还要一个执行器；它不需要解析、建图、实例化。这些放进运行时库，生成的程序只链接它。
- **运行时语义只有一份。** 解释器与生成的程序用同一个运行时库；热路径上的小函数放在运行时库的公开头文件里内联，`standalone` 这第二份实现就可以删掉（原则 10.5）。
- **带不带编译器由程序自己决定，转译时看得见。** 部署出去的程序默认封闭：实例与图在转译时全部定下，里面没有编译器。程序要让宿主传任意类型、或在运行时改图，就显式打开开放，链接编译器库，`std::cpp` 的报告写明原因（原则 10.6）。

Camel 主打静态类型，类型主要参与编译期构图，运行时不靠类型信息构图。这正是拆得开的前提：类型推断、重载、实例化、类型函数都是"建什么图"的问题，属于编译器一侧；运行时只把类型当数据用（值的布局、打印、多态算子按实参类型选实现、第三方算子返回值的核对），不再用类型造图。

## 2. 今天的样子

### 2.1 一个库装着一切

- `CMakeLists.txt:108-109`：`camel_layout_add_blocks()` 给 `cmake/layout-blocks.cmake` 的每个块建一个 OBJECT 库，`add_library(libcamel SHARED ${CAMEL_LAYOUT_ALL_OBJECTS})` 把它们链成一个共享库，363 个 `.cpp`。Release 开 LTO（`CMakeLists.txt:193`），Linux 加 `-Bsymbolic-functions`（`:243`），库内调用在链接时绑定。
- 里面装着：

| 部分 | 目录 | 行数 |
|---|---|---|
| 内核 | `src/kernel` | 134,751 |
| 解析 | `src/parse` | 18,048 |
| 编译 | `src/compile` | 71,350 |
| 执行 | `src/stdlib/std/{builtin,exec,nvm,fvm,prl,macro,nop}` | 46,744 |
| 其余的遍 | `src/stdlib/std/{cpp,cxx,cml,gir,gc,profile,rulesets,selftest,stats,tns}` | 33,928（含 `standalone` 头 6,050 与桥 409） |
| 工具代码 | `src/tools/profiler`（剖析器）、`src/tools/codegen/source`（只有 `camel-cli` 用） | 2,881、1,714 |

- 谁链接它：全部工具、`src/stdlib` 的 32 个标准 `.cmo`、测试模块 `test.cmo`、Python 绑定。`std::cpp` 生成的程序大多不链接它；经桥的程序链接整个 `libcamel`，今天只有一个（`test/tools/cppexec/bridged.txt` 里的 `re:test`）。
- Windows 上的导出表每次链接前生成：取各依赖目标对象文件里未定义的符号与 `libcamel` 定义的符号的交集（`CMakeLists.txt:162-172`、`:464-484`，`cmake/generate_libcamel_exports.mjs`）；生成不了的两条手写在 `cmake/libcamel_exports_manual.def`，其中一条就是桥的 `camel::standalone::bridge::call`。工具在 Windows 上延迟装载 `libcamel.dll`（`src/tools/libcamel_tool.cmake:56`）。
- 登记靠静态对象在库装载时构造：`src/stdlib/std` 下 55 处文件级的 `PassKernel` 常量；源码模块装载器（`src/compile/src/module_source.cpp:117`）；遍声明读取器（`src/parse/src/pass_declarations.cpp:257`）；图调用槽（`src/stdlib/std/nvm/nodevm.cpp:1191-1194`）；内建模块工厂（`src/stdlib/std/builtin/modules/factories.cpp:19`）。
- 构建不强制层次：`CAMEL_LAYOUT_TRANSITIONAL` 默认开（`layout-blocks.cmake:22`），每个块拿到全部包含根；守层次的是只报告的脚本 `scripts/check-layer-includes.mjs`，基线 64（`scripts/guards-baseline.json:9`）。

### 2.2 `standalone` 是什么

- 转译器在生成的翻译单元开头写 `#include "camel/standalone/runtime.h"`，用到桥时再加 `bridge.h`（`src/stdlib/std/cpp/program_emitter.cpp:763-764`）。
- `src/stdlib/std/cpp/include/camel/standalone/` 的 23 个头全是内联、`constexpr` 与模板。除核心算子外，转译器还自己翻译了 `math`、`tensor`、`array`、`str`、`random`、`bytes`、`time`、`process`、`env` 这些模块的算子（`src/stdlib/std/cpp/operator_rules.cpp`）。每个头在运行时一侧都有对应物，第 4.4 节逐个列出。
- 桥（`src/stdlib/std/cpp/standalone_bridge.cpp`，340 行）第一次调用时 `Context::create`、`importModule`，取执行器缓存起来；每次调用把值逐个元素转成运行时的槽，结果再拷出来。`importModule` 找到 `.cmo` 后会把旁边的 `.cml` 当声明模块读进来（`src/kernel/core/context/context.cpp:1088-1117`），这一步要编译器。
- 反过来被运行时一侧引用：`math` 模块的 `intAbs` 取自 `standalone/num.h`（`src/stdlib/math/operators.cpp:13,17`）；8 个 `camel/utils/*.h` 为两边共用而只依赖标准库。

### 2.3 运行时一侧对编译器一侧的引用

"运行时一侧"按第 3.1 节的划分：内核、`std` 的执行部分、剖析器。逐类：

| 种类 | 个数 | 位置 | 处理 |
|---|---|---|---|
| `#include` 编译器的头 | 1 | `src/stdlib/std/fvm/compile.cpp:5`（文件里没有用到 `gir::`、`compile::` 的名字） | S1 删 |
| 模块里同样的残留 | 7 | `math/operators.cpp:5`、`process/operators.cpp:5`、`pyplot/module.cpp:5`、`python/module.cpp:5`、`random/module.cpp:5`、`random/operators.cpp:5`、`time/operators.cpp:5`，均为 `camel/compile/gir.h`，均未用到 | S1 删 |
| `#include` 工具目录下的剖析器 | 9 条，3 个文件 | `std/builtin/modules/profiler.cpp:11-14`、`std/builtin/operators/profiler.cpp:12-16`、`std/fvm/gotovm.cpp:80-81` | S1 剖析器进内核 |
| 内核头文件里出现编译器的类型名 | 3 个头 | `camel/core/context/context.h:54,174,563-566`（`SemanticRecorder`）；`camel/core/module/module.h:26-27,76`（`DraftGraphBuilder` 作模块的图载荷）；`camel/runtime/graph.h:96`（前置声明 `compile::gir::Graph`） | S1 改成不透明 |
| 链接层：内核调用只在上层定义的函数 | 2 | `src/kernel/runtime/graph.cpp:3326,3330` 调 `execPlanKind`/`execPlanOf`，只定义在 `src/stdlib/std/exec/exec_plan.cpp:2232,2248`；`src/kernel/execute/camel_pass_applier.cpp:177` 调 `graphCaller()`，槽本身定义在 `src/stdlib/std/nvm/nodevm.cpp:1200,1202` | 推荐的切法下两边同在运行时库，不挡链接；S0 收图调用槽 |
| 经登记接口调编译器（方向合法） | 6 条路径 | 把入口模块编码成程序 `context.cpp:1141-1160`；`.cmo` 旁的 `.cml` 声明 `context.cpp:1088-1117`；前奏的声明检查 `context.cpp:848-880`；库的定义图 `src/kernel/runtime/definitions.cpp:350-355`；遍声明 `src/kernel/execute/pass_declarations.cpp:284-292`；Camel 写的遍 `src/kernel/execute/camel_pass*.cpp` | S2 合成一个编译器服务 |

`src/kernel` 对 `src/parse`、`src/compile` 的 `#include` 是 0；`std` 的执行部分对编译器一侧的 `std` 目录（`cxx`、`gir`、`cml`、`cpp` 等）的 `#include` 也是 0。所以真正向上伸手的只有上表前四行，都是小改动；链接层的两处在推荐的切法下不跨库；经登记接口的六条路径是编译期的活，只在有编译器的进程里走得到，封闭的程序里没有调用方。

模块一侧另有三类引用，决定它们落在哪边（第 3.1 节）：

- 直接调编译器内部：`rewrite/module.cpp` 21 处（泛型规则的实例化，`camel/compile/gir/rule_templates.h`），`transforms` 6 个文件 34 处（`rule_expand.cpp` 13、`vmap.cpp` 8、`transpose/rules.cpp` 5、`rule_expand.h` 5、`module.cpp` 2、`jvp.cpp` 1）。
- 包含编译器一侧 `std` 遍的头（C++ 版优化遍的工具、图打印）：`autodiff/pullback.cpp:12,32`、`graph/read.cpp:12`、`graph/txn.cpp:52`、`onnx/exporter.cpp:45-47`、`onnx/passes/export.cpp:27`、`rewrite/module.cpp:53`、`tiles/src/recursive_residency.cpp:9`、`tiles/src/region_pass.cpp:11`。
- 测试模块 `test.cmo` 用编译器的私有头与解析器（`test/passes/test/` 下 6 个文件）。

## 3. 拆法

### 3.1 线画在哪

原则 10.5：运行时库是内核各层与算子的执行部分；编译器库是解析、编译、遍与标准库的编译期部分，依赖运行时库；运行时库不依赖编译器库。落到代码上，线画在"执行一张定好的程序"与"产出或改写程序"之间：

**运行时库**（约 18.4 万行）：

- 内核全部（`src/kernel`）：值与内存、类型对象与驻留表、算子记录、图的存储与编辑会话与提交检查、事实、重写核心、故障与诊断、模块装载、遍的驱动、入口实参、剖析。
- `std` 的执行部分：执行计划与故障隔离（`std/exec`）、内建算子与执行器与内建模块（`std/builtin`）、**调度遍** `std::nvm`、`std::fvm`（含 JIT）、`std::jit`、`std::prl`、`std::macro`、`std::nop`（`std/{nvm,fvm,prl,macro,nop}`）。
- 剖析器：`src/tools/profiler/*` 挪进 `src/kernel/profile/`（它被内建算子与 `fvm` 在运行时调用，不是独立程序）。
- 桥的两份 `.cpp` 在删掉之前也在这边（它只用运行时的东西）。

**编译器库**（约 11.8 万行）：

- `src/parse`、`src/compile`（含 `semantic`）。
- 其余的遍：转译遍 `std::cpp`（转译器本身）、`std::gir`/`std::jgir`、`std::cml`；C++ 版优化遍 `std::cxx::*`；检查与打印的遍 `std::stats`、`std::tns`、`std::rulesets`、`std::gc::*`、`std::profile`、`std::selftest`；执行器自带的转储遍 `std::fvm::bytecode`、`std::fvm::jit_{asm,bin,mir,rmir}`、`std::tfdump`（今天在 `std/fvm/bcdump.*`、`std/fvm/jit/dump/`、`std/prl/tfdump.cpp`，共 807 行；挪进各自的 `dump/` 子目录，整个子目录归编译器库）。

**为什么调度遍在运行时库**：调度遍就是执行器——它执行程序的效应，交回剩下的图（原则 9.1）。原则 10.6 要求开放的程序把运行时产生的函数"在运行时库上执行，用转译时写进程序的执行器"，而那个执行器就是 `std::run` 指向的调度遍。`std::macro` 也是调度遍（只执行参数已经可用的部分），它只用执行器的算子派发与内核的编辑会话，不需要编译器。其余的遍照原则 10.5 归编译器库。这是对原则字面"遍归编译器库"的一处落实，列为第 6.2 节第 1 条请负责人确认。

**模块同一条线**：一个模块的执行器、它登记的算子记录、类型与常量是它的运行时部分；它的遍，以及任何调编译器一侧的代码，是它的编译期部分。`std` 模块本身就是这样分的：它的运行时部分在运行时库，编译期部分在编译器库。今天有编译期部分的模块是 9 个（含测试模块 `test`）：

- 只有编译期部分（整个 `.cmo` 链接编译器库，入口不用改）：`autodiff`、`graph`、`rewrite`、`transforms`、`test`。它们的算子都在运行时读或改图，按原则 10.6 正是"开放"的口子。
- 两部分都有（入口分成两段，见 S4）：`jit`（`jit:exec` 是执行，`jit::compile` 是遍）、`onnx`（`onnx:run` 是执行，导出是转译）、`tensor`（算子是执行，`tensor/passes` 是遍）、`tiles`（设备上的执行是运行时部分，`tiles::compile` 等遍是编译期部分）。

其余的模块只有运行时部分。

**工具**：`src/tools/codegen/source/generator.cpp` 编进 `camel-cli` 自己，不进任何一个库。

### 3.2 边界规则与守护

1. **运行时库不包含、不命名、不调用编译器库的任何东西。**
2. **由构建强制**（原则 10.5"越层引用编译不过"在库这一级落实）：运行时库各块的包含根只有运行时一侧的目录，`#include` 编译器的头编不过；运行时共享库在 Linux 上加 `-Wl,--no-undefined`（Windows 的 DLL 本来就要求符号全部解析），调用编译器一侧的函数链接不过。
3. **一张归属表**写每个目录归哪个库，CMake 与守护都读它，不在两处各写一份。`scripts/check-layer-includes.mjs` 按这张表加一项"运行时一侧引编译器一侧"，从拆开那天起就是硬门槛、读数 0；运行时一侧的文件里（注释之外）出现 `camel::compile`、`camel::parse` 也算违例。`scripts/lib/source-roots.mjs` 的 `backends` 一部分随之按表分开。
4. **分层次序随之改为**：基础工具 → 核心（类型、算子记录）→ 图 → 事实 → 编辑与重写 → 执行与后端（含调度遍）→ 前端、变换、其余的遍 → 模块；工具在最上。架构文档原来的次序是"前端、变换、遍 → 执行与后端"，执行在前端之上；拆库要求执行在下、编译在上。`compile` 今天对 `std/exec` 的 5 条包含（`fault_isolation.h`）在新次序下是向下的。改 `docs/design/architecture/abstractions.cn.md` 第 9 节、`README.cn.md` 第 3 节与 `docs/design/release/modules/libraries.cn.md` 第 2 节；`plan-layering.cn.md` 里"`Context` 上移到 `execute`、在 `frontend` 之上"由本稿取代。
5. **运行时需要编译器时只经一个接口**：内核定一个编译器服务，编译器库登记它。第 2.3 节那六条路径都经它；进程里没有登记时，一律给同一条诊断"这个进程里没有编译器"，不再是各处各写一个 `GUARD`（如 `context.cpp:1157`、`definitions.cpp:354`）。封闭的程序走不到这些路径：会走到的程序在转译时就被要求打开开放。
6. **登记由显式的安装入口完成**：每个库一个安装入口，宿主启动时调用；库里不再靠静态对象在装载时登记（理由见 S2）。

### 3.3 值与类型在运行时的需要

- **类型**：运行时库有类型对象与驻留表，值带着类型，打印、多态算子按实参类型选实现、第三方算子返回时的类型核对（原则 10.5 契约第 2 条）都用它。类型推断、重载、实例化、类型函数、`when` 条件由编译器库驱动；它们用到的类型运算在内核里，但封闭的程序里没有调用方，静态链接时不进可执行文件。
- **值**：一种类型一种表示，在运行时库里（原则 10.5、`arrays/` memory 第 3 节、cpp 第 3 节）：堆上的值计数回收、不移动，追踪回收只管图与类型；生成的代码握着值的句柄，不需要登记根、不经安全点。今天运行时库的值在会移动的分代堆上（`src/kernel/core/mm/gen.cpp` 搬迁年轻代并留转发指针），而 `standalone` 的句柄已经是计数的。把运行时库的值改成这种表示是"值表示统一"，规模大（`autoSpace()` 分配 493 处、129 个文件；提到安全点 463 处、77 个文件），是一条单独的线（第 5.2 节）。拆库本身不改值；生成的程序改用运行时库的堆上值（S6）要等它。
- **算子的执行**：执行器的接口照旧是 `slot_t (*)(ArgsView &with, ArgsView &norm, Context &ctx)`（`camel/core/operator.h:94`），槽里是标量或句柄。生成的代码直接调运行时库里内建算子的执行部分；模块的算子经运行时库的模块表按 URI 取到执行器后调用（cpp 第 7 节），值不转换。
- **故障报告**：生成的程序沿用转译时渲染、写进故障位置常量的做法（cpp 第 6 节）——渲染器是运行时库里的那一份，只是在转译时由编译器进程调用；运行时只填占位、刷新输出、写标准错误、退出，这条退出路径与解释器共用。解释器在运行时用源管理器与 `debugMap` 渲染。

### 3.4 几种拆法的比较

- **只把内核当运行时库**（切在内核与解析之间）：运行时库单独执行不了任何东西，没有内建算子，也没有执行器；生成的程序与桥都得带编译器库。与原则 10.5"运行时库含算子的执行部分"、10.6"在运行时库上执行"都不合。
- **内核加执行是运行时库，解析、编译与其余的遍是编译器库**（第 3.1 节，推荐）。
- **运行时库再分基础层与执行层，或各后端单独成库**：意图是让封闭程序只带它要的部分。这个好处静态链接已经给了——链接器只取被引用的对象文件，封闭程序用不到的执行器、编辑会话、遍的驱动都不进可执行文件。代价却实在：先要切断内核内部的环（值层引图存储：`core/rtdata/{func,conv}.cpp`、`core/data/composite/func.cpp`、`core/error/runtime.cpp` 包含 `camel/runtime/graph.h`；图存储引草稿与执行计划：`graph.cpp` 包含 `draft.h`、`graph_txn.h`、`exec_plan.h`），`fvm` 取帧、读执行计划这些热路径要跨库。

推荐的拆法的代价：

1. 编译器库调运行时库的地方失去 LTO 与 `-Bsymbolic-functions` 的绑定，前端对类型与图的调用变成跨库调用，编译阶段可能变慢。`fvm` 的热路径都在运行时库内部，不受影响。S3 量这两样。
2. Windows 上运行时库要导出编译器库用到的全部内核符号，PE 一个映像最多 65535 个导出名，这个数今天没人量过。S3 第一项读数就是它。
3. 运行时库里有封闭程序用不到的部分（编辑会话、重写核心、遍的驱动）。静态链接时它们不进可执行文件；动态链接的部署带着整个运行时库。
4. 静态对象登记要改成显式安装（S2），四个模块的入口分成两段（S4）。

### 3.5 产物与名字

- CMake 目标 `camel_runtime`、`camel_compiler`，产物 `libcamel-runtime` 与 `libcamel-compiler`，各出共享库与静态库，用同一批（位置无关的）对象。
- 安装：两个共享库、两个静态库、模块的静态库，以及运行时库的公开头文件。今天 `scripts/collect-out.js:404-410` 把整个 `src/kernel/include` 与 `standalone` 头拷出去；之后拷运行时库的公开头，编译器库的头不装。
- 生成的代码只包含一个门面头。cpp 第 2 节写的是 `camel/runtime.h`、命名空间 `camel::runtime`，但 `camel::runtime` 今天是图存储那一层的命名空间（`src/kernel/include/camel/runtime/graph.h` 等），混用会让人以为生成的代码在碰图。门面头改叫 `camel/rt.h`、命名空间 `camel::rt`（生成的代码本来就写 `rt::`）：里面只有转发与 `using`，指向运行时库自己的函数与类型，不另有实现；它的包含闭包要小，生成的程序每次编译都读它。cpp 第 2 节的示例随之改。

## 4. 生成的程序怎样链接

### 4.1 封闭（默认）

- **链接**：运行时库的静态库，加上程序用到的模块的运行时部分（静态库）。没有编译器库，不需要 `CAMEL_HOME`，不读任何 `.cml`，不装载 `.cmo`。部署出去是一个可执行文件；系统的库照常（C++ 运行库，用了 `python` 模块就有 libpython，用了 `tiles` 就有 CUDA 驱动）。
- **启动**：`main` 交给运行时库的运行入口——二进制标准输出、递归上限、大栈线程、按 `camel` 的规则读 `--arg`（与 `src/kernel/execute/entry_args.cpp` 是同一份代码）；登记静态链进来的模块（每个模块一个带名字的入口，S4），把要调的执行器各取一次。
- **链接清单**：转译器在文件头写一行机器可读的链接清单（运行时库与各模块），报告里也写；`camel-cpp` 照它链接。
- 这改了 cpp 第 8 节"用到模块里的算子时，程序启动时装载这些模块，依次在 `CAMEL_HOME`、可执行文件所在的目录里找"：默认的静态链接把模块链进可执行文件，那句话只在动态链接时成立（4.3）。依据是原则 10.6"部署出去是一个可执行文件"。

### 4.2 开放

- 由 `std::cpp` 的显式参数打开（建议 `open=true`，在 `std.cml` 里声明）。另链接编译器库（同样默认静态）与所用模块的编译期部分；`main` 先调 `camel::compiler::install()`。
- 可能被当作图用的函数在程序里带上它的图——提交后的版本，与模块缓存同一种落盘形状（`graph-model/` storage 第 8 节）——由运行时库的图解码装回；改图的调用交给编译器库；得到的新函数用转译时写进程序的执行器在运行时库上执行（cpp 第 9 节，原则 10.6）。
- 模块形式里，宿主用列表之外的类型调用导出的泛型函数时，由编译器库用程序带着的泛型函数体现场实例化（cpp 第 10 节）。
- `std::cpp` 的报告与文件头写明为什么开放，逐处列出。

### 4.3 动态链接（参数，非默认）

- 建议 `link=dynamic`：程序链接两个共享库；用到的模块作为 `.cmo` 在启动时装载，依次在 `CAMEL_HOME`、可执行文件所在的目录里找。
- Windows 上，生成的代码可能调用的运行时库符号必须在导出表里，而构建时没有生成的程序可扫。办法是一个"导出探针"：从转译器的算子译法表生成一个翻译单元，引用译法表能写出的每个运行时库函数，作为运行时库的导入扫描目标。译法表是唯一的事实，探针跟着它走，不另手写清单。
- **静态链接的程序不装 `.cmo`**：`.cmo` 链接的是共享的运行时库，装进来就有两份运行时（两个堆、两张类型表）。运行时库在静态形态下拒绝装载 `.cmo`，诊断说明改用动态链接。

### 4.4 `standalone` 原来承担的事由谁承担

| `standalone` 头（行数） | 承担的事 | 之后在运行时库里的哪一份 | 哪一步 |
|---|---|---|---|
| `core.h`（270） | 故障位置、故障报告与退出、递归计数、二进制标准输出、大栈线程上运行 | `core/error` 的故障与退出路径（与解释器共用）、`execute/limits`、`init.h`、`utils/big_stack_thread.h`；转译时渲染好的故障位置是运行时库给生成代码的形式 | S5 |
| `num.h`（381） | 回绕的加减乘、带位置的整数除与取余、乘方、数值转换、`intAbs` | 运行时库公开头里的一份，内建算子（`std/builtin`）、`core/numeric_convert*.h` 与生成的代码共用；`intAbs` 进 `camel/utils/int_div.h` | S5（`intAbs` 在 S1） |
| `half.h`（262）、`complex.h`（132） | bf16/f16、复数 | `core/rtdata/half.h`、`core/rtdata/complex.h` | S5 |
| `format.h`（783） | `println`、`format` 与格式说明 | `std/builtin/operators/{text,float,complex}_format.h`、`utils/format_spec.h`、`utils/number_text.h`：标量部分 S5，容器部分随堆上的值 S6 | S5、S6 |
| `entry.h`（363） | `main` 的 `--arg` | `src/kernel/execute/entry_args.cpp` | S5 |
| `str.h`、`text.h`、`bytes.h`（369）、`case_tables.h`（878） | 字符串、UTF-8 操作、字节、大小写表 | 运行时库的字符串与字节值（值表示统一）与 `str`、`bytes` 模块的执行器；大小写表只留 `str` 模块那一份（今天同一脚本生成两份） | S6 |
| `array.h`（1582） | 带形状、计数的数组与数组算子 | 运行时库的数组与数据块（值表示统一）、`std/builtin` 的数组算子、`core/math` | S6 |
| `opt.h`、`fn.h`、`hof.h`、`record.h`、`enum.h`、`recursive.h`（467） | `T?`/`T!`、闭包、高阶函数、记录、枚举、递归类型 | 运行时库的值（值表示统一）；元组与结构体在生成的代码里按值，仍是生成的 `struct`（cpp 第 3 节） | S6 |
| `clock.h`、`random.h`、`library.h`（236） | 时间、Philox 随机数、环境 | `time`、`random`、`env` 模块的运行时部分（静态链接，经模块表），共用的 `utils/philox.h` 等照旧 | S6 |
| `foreign.h`、`bridge.h`（298）与桥的两份 `.cpp`（409） | 运行时对象的句柄；调没有翻译的算子 | 删去：值就是运行时库的值，模块算子经模块表调用 | S6 |
| `runtime.h`（29） | 汇总头 | `camel/rt.h` | S5 |

转译器（编译器库）照旧做它自己的事：发射代码、在转译时渲染故障位置、静态规划（栈与区域的安排，cpp 第 4 节）、检查封闭、为开放的程序带上图与链接清单。

### 4.5 各宿主与目标链接什么

- **两个都链接**：`camel` 命令行、调试器、语言服务器、`camel-format`、`camel-parsecheck`、`camel-codegen`、Python 绑定（原则 10.7：宿主里现场实例化，编译器本来就在进程中）。启动时调 `camel::compiler::install()`。
- **只链接运行时库**：`camel-pr`、`camel-oprecord`、`camel-facts`；封闭的生成程序。
- **都不链接**：`camel-cpp`（调用旁边的 `camel` 与系统的 C++ 编译器）。
- **`.cmo`**：只有运行时部分的模块链接运行时库；有编译期部分的，共享的 `.cmo` 同时链接两个库（解释器两个库都在）；静态形态分两份，封闭程序只链运行时部分。
- **测试模块** `test.cmo`：两个都链接。

## 5. 施工分步

每张卡一条车道能各自合并、各自验收。验收一律包括：三种构建（Release、Debug、profile）在构建机上通过；快层与基线比没有新红；附 `node scripts/code-size.mjs` 的增减。下面只写各卡另外的判据与读数。区号按排期页。

### S0 收图调用槽进内核（第 1 周，已在 `.cmc` 读回那张卡里）

- **内容**：槽——`src/stdlib/std/nvm/nodevm.cpp:1183` 的静态变量与 `:1200,1202` 的 `setGraphCaller`、`graphCaller`——搬进 `src/kernel/execute/`（声明已在 `camel/execute/pass/detail/graph_caller.h:41,44`），`nvm` 只留登记（`:1188-1194`）。槽是内核的接口，不该定义在一个后端里；S2 的安装入口要从内核一侧调用它。
- **同一张卡里的另一处** `execPlanKind`/`execPlanOf`（`graph.cpp:3326,3330` → `exec_plan.cpp:2232,2248`）在推荐的拆法下两边同在运行时库，不挡拆库。它归第 2 周的内核整理，排在流的核心 S2 之后，免得抢 `exec_plan.cpp`。
- **判据**：`src/stdlib` 里 `setGraphCaller` 只剩登记一处。
- **区** ②。

### S1 清残留，内核头文件不提编译器（第 1 周末至第 2 周初）

- **内容**：
  1. 删第 2.3 节表里的 8 行未用的编译器 `#include`；某个文件若借道它得到了内核的头，改成直接包含那个内核头。
  2. 内核头里编译器的类型名换成不透明的：`Context` 的 `SemanticRecorder *`（`context.h:54,174,563-566`）照同一页 `graphBuildSession()`（`context.h:574`）的写法；`Module::graph_payload_t`（`module.h:26-27,76`）同样处理；`graph.h:96` 的前置声明删去。编译器一侧在用处转回自己的类型。
  3. `intAbs` 进 `camel/utils/int_div.h`，`math/operators.cpp:13,17` 不再包含 `standalone/num.h`。
  4. `src/tools/profiler/{advanced,analysis,core,tracers}` 挪进 `src/kernel/profile/`，改第 2.3 节那 9 条包含。
  5. `src/tools/codegen/source/generator.cpp` 编进 `camel-cli`。
  6. 转储遍挪进 `dump/` 子目录：`std/fvm/bcdump.*` → `std/fvm/dump/`，`std/prl/tfdump.cpp` → `std/prl/dump/`（JIT 的已在 `std/fvm/jit/dump/`）。
  7. 去掉 `libcamel` 对 `gtest` 的链接（`CMakeLists.txt` 的 `target_link_libraries(libcamel …)`；`src/` 里没有包含 gtest）。
- **判据与读数**：`check-layer-includes` 从 64 降到 55（`stdlib → tools` 9 条消失）；运行时一侧目录里（注释之外）`camel::compile`、`camel::parse` 的出现为 0。
- **依赖**：无。与语义层半边同改 `context.h`，改动只有几行，谁先合谁后变基。
- **区** ①⑧。

### S2 安装入口与编译器服务（第 2 周初）

- **为什么**：(1) 工具在 Windows 上延迟装载库，第一次调用某个库的导出函数时才装它；拆成两个库后，一个工具若先只调运行时库的函数，编译器库就一直不装，它的装载器与遍不登记，读 `.cml` 时报"没有编译器"。(2) 静态链接只取被引用的对象文件，一个只靠静态对象登记、没人引用的文件整个不进来，登记悄悄少了。(3) 核心抽象第 16 节"登记只在模块加载阶段（单线程），加载完冻结"——安装入口就是这个阶段，什么时候登记、登记了什么都确定。
- **内容**：
  1. `camel::runtime::install()`：登记运行时库的全部东西——内建模块工厂、执行器工厂、调度遍、图调用槽、执行计划的事实种类等。`camel::compiler::install()`：先调前者，再登记编译器服务与编译器一侧的全部遍。两个都可重入。宿主启动时调用：第 4.5 节第一条的各工具、Python 绑定的初始化。
  2. 55 处 `PassKernel` 静态对象改成登记宏（今天它们全在 `std` 模块里，`libcamel` 本身一个也没有）。登记表按"谁装载"分：库的表由该库的安装入口调用，模块的表由模块自己的装载入口（`load()` / `camel_module_create`）调用——同一个宏、同一个生成器、同一条守护，只是调用处不同。宏是唯一的事实：构建时由脚本从每个库的源码里收集成该库的登记表（与 `cmake/generate_libcamel_exports.mjs` 同一类构建步骤），安装入口逐个调用。生成的登记表入库，放在所属库的 `src/` 块根里，照 `core/error/diagnostics/messages` 的先例：构建时重新生成并与入库的那份比对，不一致就失败；分块表不为它另开树外生成源。守护：库里不再有静态对象登记。
  3. 编译器服务：把今天的两个槽——源码模块装载器（`src/kernel/core/module/userdef.cpp:345-347`，`src/compile/src/module_source.cpp:117` 登记）与遍声明读取器（`src/kernel/execute/pass_declarations.cpp:284`，`src/parse/src/pass_declarations.cpp:257` 登记）——合成内核里的一个接口，由 `compiler::install()` 登记；没有登记时第 2.3 节六条路径给同一条诊断。
- **判据与读数**：静态对象登记计数为 0（守护数的是一切在装载时靠静态对象登记的东西：遍内核、执行器工厂与模块工厂、图调用槽，今天读到的 `executor.cpp:83,336`、`factories.cpp:28`、`nodevm.cpp:1189`、`pass_call_operator.cpp:237` 与 55 处 `PassKernel` 都算；判据是计数为 0，不是这份名单）；两条用例：只调 `runtime::install()` 的宿主导入一个 `.cml` 模块，得到"这个进程里没有编译器"；同一个宿主在流水线里点名一个源码模块里用 Camel 写的遍（`camel_pass.cpp:50,100` 在点名时动态登记，属模块自己的装载），得到同一条诊断；这条诊断今天只是 `userdef.cpp:85-97` 的内部错误，第 3 条落地时先把它做成有自己的码、可断言的出口。宿主没调 `runtime::install()` 就用运行时，给一条诊断（"这个进程还没有装运行时：宿主先调 `camel::runtime::install()`"），不崩；今天 `userdef.cpp:73` 把空模块交下去、`module.cpp:177` 解引用崩溃。空程序的墙钟时间前后对照。
- **依赖**：S0。改动落在 `nodevm.cpp`、`fastvm.cpp`、`taskflow.cpp`、`nop.cpp` 等文件末尾的登记几行，与流的核心 S1（`nodevm.cpp`）、驻留执行（`taskflow.cpp`）碰同一批文件但不碰同一段，后合的一方变基。
- **区** ⑧。

### S3 两个库（第 2 周）

- **内容**：
  1. 归属表（第 3.2 节第 3 条），建议 `cmake/libraries.json`，CMake 用 `string(JSON …)` 读（最低版本 3.25 已够），守护与 `source-roots.mjs` 也读它。
  2. CMake：`lib_std` 块按表分成运行时一侧与编译器一侧两块（`dump/` 子树归编译器一侧）；运行时库 = 内核各块 + 运行时一侧的 `std` 块 + 剖析器；编译器库 = `parse` + `compile` + 编译器一侧的 `std` 块。各出共享库与静态库。运行时一侧的块只拿运行时一侧的包含根；运行时共享库在 Linux 加 `--no-undefined`；LTO 与 `-Bsymbolic-functions` 两个库都保留。块内新加的文件照旧靠 glob 自动归入，新加的目录不在表里时守护失败。
  3. 库内宏：今天 `camel_layout_block_definitions` 给所有块定义 `CAMEL_DLL_EXPORTS`（`camel/core/global_config.h` 按它决定导出还是导入），分成两个宏，各库只给自己的块。
  4. Windows 导出：每个库一份生成的 `.def`；运行时库的导入扫描加上编译器库的对象；手写的两条归运行时库。
  5. 链接关系按第 4.5 节改各工具、Python 绑定、测试模块；`cmake/camel_module.cmake` 让有编译期部分的模块链接编译器库（S4 之前整模块链接）。经桥的那一个程序在 S6 之前链接两个库并调 `compiler::install()`——桥里的 `importModule` 会读 `.cml` 声明。
  6. 安装：`scripts/collect-out.js` 装第 3.5 节列的产物；`AGENTS.md` 的 `libcamel.dll` 一段、各处脚本与文档里的 `libcamel` 随之改。
  7. 守护：`check-layer-includes` 按第 3.2 节的次序与归属表；"运行时一侧引编译器一侧"为硬门槛。
  8. 文档：第 3.2 节第 4 条列的分层次序。
- **判据与读数**：
  - 两个库的导出数，Windows 的 Debug 与 Release 各一个；运行时库要低于 65535 并留一成余量。
  - 两个库的行数（`code-size.mjs` 加这一栏）与二进制大小。
  - `fvm` 热路径：perf 计划里 fib 等几条与基线的差在噪声内。
  - 编译阶段：三个大程序（前奏、最大的标准库模块、`tiles` 的一个用例）的 `--time-phases` 前后对照；慢了超过 5% 时列出最热的十个跨库调用，把其中的小函数挪进运行时库的公开头里内联。
  - 空程序的墙钟时间前后对照。
  - 守护：运行时→编译器为 0；`check-layer-includes` 的新基线。
- **依赖**：S1、S2。
- **区** ⑧。

### S4 模块的两部分与静态形态（第 2 周，S3 之后）

- **内容**：
  1. `jit`、`onnx`、`tensor`、`tiles` 把模块 `load()` 里的登记分成运行时与编译期两段；遍的源文件与包含编译器一侧头的源文件归编译期部分（如 `tiles/src/{region_pass,recursive_residency,census,region_test_pass}.cpp`、`tensor/passes/`、`onnx` 的导出、`jit::compile`）。
  2. `cmake/camel_module.cmake` 给每个模块再出静态库，运行时部分一份、编译期部分一份。入口改成带模块名的 `camel_module_create_<模块>`：`src/stdlib` 下 32 个文件今天各定义一个同名的 `camel_module_create`（`camel/core/module/dynamic.h:30`），静态链在一起会重名；共享的 `.cmo` 另导出 `camel_module_create` 转调它，ABI 版本照旧核对。
  3. 运行时库给"登记一个静态链进来的模块"的入口：做 `loadCmoModule`（`context.cpp:1083`）在装载动态库之后做的事，不找旁边的 `.cml`——声明在转译时已经核过。
  4. 静态形态的运行时库拒绝装载 `.cmo`（第 4.3 节）。
- **判据与读数**：每个模块两种形态都构建；测试目录里一个小宿主静态链接运行时库与 `math`、`str`、`random`、`time`、`env` 的运行时部分，不设 `CAMEL_HOME`、没有标准库目录，经模块表各调一个算子，结果与解释器相同；它的链接结果里没有编译器库的符号（`nm`/`dumpbin` 读数）。
- **依赖**：S3。碰 `tiles`（区⑤）与 `tensor` 的模块入口，与 `tiles` 以 `each` 为主路那条线错开合并。
- **区** ⑧⑤。

### S5 标量、故障与入口进运行时库，生成的程序链接运行时库（第 2 周末）

- **内容**：
  1. 第 4.4 节标 S5 的几行：`standalone` 里与堆上的值无关的那一半，在运行时库里只留一份，解释器与生成的程序共用。内建算子改调同一批内联函数。
  2. 门面头 `camel/rt.h`（第 3.5 节）。
  3. 转译器改发这些名字；生成的程序静态链接运行时库；`standalone` 里对应的头删去（堆上值的那些留到 S6）。`camel-cpp` 照链接清单加运行时库。
  4. `test/plans/feat/trans/cpp.plan.toml:26` 的"输出里不得出现 `camel/core/`、`libcamel`"一类期望随之改写。
- **判据与读数**：
  - `test/tools/cppexec/expect.txt` 的 174 个程序照旧与 `std::fvm` 一致（已知的 8 + 2 条"状态类入口值"红照旧，不新增）；每个程序链接运行时库、不链接编译器库。
  - 每个程序 `-O2` 的编译时间前后对照，`camel/rt.h` 包含闭包的行数；`agree_with_fvm` 的 CPU 读数（今天 214.8 s）。
  - 生成程序的运行时间：cppexec 里计时的几条（递归、循环、格式化）前后对照，差在噪声内。
  - 两份变一份的函数逐项列出，附行数。
- **依赖**：S3。**整数细则与浮点除以零两条先合**：它们改的正是 `num.h` 与 `ops.cpp` 这两份，先改对再并成一份，免得改两遍。
- **区** ⑧②。

### S6 堆上的值与模块算子经运行时库（第 3 周前半）

- **内容**：字符串、字节、数组、闭包、`T?`/`T!`、记录与枚举、`Ref`、映射与集合在生成的程序里用运行时库的值；时间、随机数、环境与其他模块的算子经运行时库的模块表调用，值不转换；删桥（`standalone_bridge.cpp`、`standalone_foreign.cpp`、`bridge.h`、`foreign.h`）与 `libcamel_exports_manual.def` 里 `bridge::call` 一条；第 4.4 节标 S6 的头删去，大小写表只留 `str` 模块那一份。
- **判据与读数**：cppexec 全部一致；`bridged.txt` 删去（`re:test` 链接运行时库与 `re` 的运行时部分，不链接编译器库）；交给模块算子的大数组不复制（用分配读数断言）；数组多的几个程序运行时间前后对照。
- **依赖**：值表示统一交出第 5.2 节的四样、S4、S5。
- **区** ⑧。

### S7 封闭与开放（第 3 周）

- **内容**：`std::cpp` 的两个参数（打开开放、动态链接）在 `std.cml` 里声明；封闭检查（cpp 第 8–10 节：对外接口要具体类型、导出的泛型函数在导出处列实例、需要开放而没打开时逐处报错）；开放的程序链接编译器库、启动时调 `compiler::install()`、带图的函数带上图的字节并由运行时库解码；动态链接时 Windows 的导出探针（第 4.3 节）。
- **判据与读数**：封闭性逐个程序查，开放程序的名单两个方向都查（cpp 第 11 节）；两个开放的例子——模块形式的泛型导出被 C++ 宿主用列表外的类型调用；运行时从未知候选里选出函数再求导——打开时运行正确，没打开时转译报错并逐处点名；开放的程序在没有 `CAMEL_HOME` 的环境里运行（图来自程序自带的字节）。
- **依赖**：S6；`.cmc` 读回那条线交出的图编解码（第 5.2 节）；负责人定导出处列实例的写法（第 6.2 节第 2 条）。
- **区** ⑧③。

### S8 去掉 `standalone` 的收尾（第 3 周末）

- **内容**：`src`、`scripts`、`cmake`、`test/tools` 里 `standalone` 的名字清干净（`cppexec/run.py --standalone`、`collect-out.js` 的路径与注释、转译器里的名字）；`docs/design/cpp-standalone/` 归档；cpp 第 2、8、12 节按本稿改。
- **判据与读数**：上述目录里 `standalone` 为 0；`code-size` 读数（`standalone` 头 6,050 行与桥 409 行删去）；cppexec 全绿。
- **依赖**：S6、S7。

### 5.1 先后一览

- S2 等 S0；S3 等 S1、S2；S4、S5 等 S3，两者可以并行；
- S6 等 S4、S5 与值表示统一；
- S7 等 S6、`.cmc` 读回那条线的图编解码、负责人定的列实例写法；
- S8 等 S6、S7。

排期写"拆库在第 2 周，前提是 `.cmc` 读回与值表示统一"。细看依赖，两个库本身（S0–S5）不等它们；等的是生成的程序改用运行时库的堆上值（S6）与开放（S7）。所以 S1–S5 可以第 2 周就做完，不受那两条线的进度牵连。

### 5.2 与别的车道

- **`.cmc` 读回、模块缓存**：图的编码与解码（提交后的版本与字节互换、常量按类型编码，`graph-model/` storage 第 8 节）是内核图存储的一部分，写在运行时库一侧；装载不解析、不做类型检查，本来就不需要编译器。缓存的单位、有效性、接口指纹、警告重放写在编译器一侧。照这样写，S7 直接用它。
- **值表示统一**：要它单独一份施工规格。S6 要它交出四样：(1) 每种值一种对象布局，句柄计数、不移动，生成的代码握着它不需要根与安全点；(2) 公开头里的句柄类型带内联的计数加减、下标与带位置的边界检查；(3) 算子的执行函数直接收发这些值，执行器的槽接口不变；(4) 区域分配的运行时支持（cpp 第 4 节的静态规划）。还有一处要它的规格回答：生成的程序里元组与结构体按值，交给模块算子时要成为运行时库的对象，这一步装箱在规格里怎样说明、算不算 cpp 第 8 节说的"边界上转换"。它与 `Program`/`GraphId` 退场（第 3 周）都改函数值的表示，两份规格先对齐先后。
- **语义层半边**（第 2 周，`Context`）：S1 只改 `context.h` 几行，谁先合谁后变基。
- **整数细则、浮点除以零**：排在 S5 之前（见 S5）。
- **流的核心、驻留执行**：`std/prl`、`std/nvm` 整体在运行时库，与拆库没有依赖；S2 只改它们文件末尾的登记几行。
- **规则引擎、变换**：`rewrite`、`transforms` 整体在编译期一侧，照旧链接编译器库。它们直接调编译器内部（第 2.3 节），与 `libraries` 第 5 节"只看得见内核接口"不符；改走编译器服务随这两条线做，`vmap.cpp` 改用 Camel 写之后那 8 处自然消失。
- **编译前端重写**（第 3 周）：全在编译器库内部；新目录要进归属表。
- **分层守护改硬门槛**（第 3 周）：库这一级从 S3 起就是硬门槛；层这一级仍按排期。

## 6. 风险与要负责人定的

### 6.1 风险

1. **值表示统一规模大，S6–S8 等它。** 第 3 周开始时它若还没交出第 5.2 节的四样，S6–S8 顺延；S1–S5 不受影响，生成的程序在此之前照旧正确（堆上的值仍用 `standalone` 的那几个头，桥仍在）。对策：它的规格第 1 周写出、第 2 周开工，与 S3 并行。
2. **Windows 的导出上限。** 运行时库要导出编译器库用到的全部内核符号，Debug 下模板与未内联的函数很多，可能逼近 65535。S3 第一项先量；超了的对策按读数定：编译器库里跨库最多的模板实例收进运行时库的非模板接口。
3. **跨 DLL 的全局数据与单例。** 编译器库第一次从库外读运行时库的全局数据（`camel/core/mm/gen.h:183,187` 的 `autoSpaceSafepointSlowPath`、`nativeCodeDepth`，`camel/profile/profile.h:67`，`global_config.h:21`）；头文件里带静态局部变量的内联函数在 Windows 上每个 DLL 一份，单例会变成两个。前者链接时会点名，按点名改成经函数读；后者 S3 里扫一遍运行时库的公开头，挪进 `.cpp`。
4. **静态库与 LTO。** Release 的对象是 LTO 中间码，只有同一个编译器能链接。仓库内的测试用构建本身的编译器，没有问题；发给用户的静态库要另编一份不带 LTO 的对象，只在打包时编。另外运行时库的接口是 C++ 的，生成的程序要用 ABI 相容的工具链（Linux 上同一个 C++ 标准库，Windows 上同一个 CRT），`std::cpp` 的文件头写明。
5. **生成程序的编译时间。** 更早的产物包含运行时的大半头文件，编译一个 fib 要 6.9 秒；换成 `standalone` 后每个程序约 1–2.5 秒（中位 2.1 秒），几乎都花在 C++ 标准库的头上（`docs/design/cpp-standalone/README.cn.md:49,475`）。改包含运行时库的头，不能退回 6.9 秒那一档：门面头 `camel/rt.h` 的包含闭包要压小，`cppexec` 照旧把门面头预编译一次；S5 读每个程序的编译时间。
6. **登记漏了。** 显式安装之后，漏收一处登记，行为会悄悄变（某个遍"未知"）。对策是 S2 的登记宏加构建时收集与守护，加上现有的"未知的遍"诊断用例。
7. **编译阶段变慢**（第 3.4 节代价 1）：S3 读数，超 5% 按读数挪内联。

### 6.2 要负责人定的

1. **调度遍归运行时库。** 原则 10.5 写编译器库含"遍"；10.6 又要求开放的程序用 `std::run` 指向的执行器在运行时库上执行运行时产生的函数，而 `std::run` 指向的是调度遍。**推荐**：调度遍（`std::nvm`、`std::fvm`、`std::jit`、`std::prl`、`std::macro`、`std::nop`）整个归运行时库，其余的遍（重写、转译、检查与打印）归编译器库；分层次序随之改成"……编辑与重写 → 执行与后端（含调度遍）→ 前端、变换、其余的遍 → 模块"（第 3.2 节第 4 条）。备选：只把执行引擎放进运行时库，调度遍的壳与 `std::macro` 放进编译器库——要把 `fastvm.cpp`、`nodevm.cpp`、`taskflow.cpp` 里的壳拆出来，而封闭的程序本来就不引用这些壳（静态链接不会带进来），换不来什么。
2. **导出的泛型函数在导出处怎样列实例**（原则 10.6 只说"在导出处列出"，没有写法；S7 要它）。**推荐**：一个标签，贴在导出的泛型函数上，实参是若干个显式实例化的函数，如 `#instances(area::<f32>, area::<f64>)`。理由：实例列表只对封闭部署有意义，由 `std::cpp` 读；Python 宿主现场实例化，不读它——这正是标签的用法（标签是事实，读它的遍决定它起不起作用）；实参是编译期已知的函数，在原则 5.4"编译期的值"的封闭集合里，不用为类型另开一种标签实参。标签名与一次能写几个实参由负责人定。
