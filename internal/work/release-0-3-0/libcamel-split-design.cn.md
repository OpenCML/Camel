# `libcamel` 拆成小内核与一组组件：设计稿

本稿写给负责人审，审过后按第 5 节的卡交协调者的车道施工。依据是原则 10.5、10.6 与讨论记录（`docs/design-principles-log.cn.md`）里"`libcamel` 是一个小内核加一组组件"一条；`std::cpp` 本身的设计在 `docs/design/release/backends/cpp.cn.md`（下称 cpp 第 N 节）。行号取自 fsh-dev `ae7b29d477`；行数是 `.cpp` 与头文件的 `wc -l` 原始行数，含注释与空行，只用来比大小。与原则 10.5、10.6 现有文字不一致的句子列在第 8 节。

---

## 1. 为什么

### 1.1 谁用 `libcamel`，各自要什么

今天所有 C++ 都在一个 `libcamel` 里：内核、解析器、编译器、各执行器与 JIT、内建算子、全部的遍。用它的有五方，要的不一样：

- **`std::cpp` 生成的部署程序**：越小越好，只带用到的。封闭的程序（默认）要值、内存、类型对象、故障报告、入口实参，和它调到的算子；它不执行运行时产生的函数，不要执行器，也不要编译器。开放的程序再加 `std::run` 指向的那个执行器和编译器。
- **Python 宿主、`camel` 命令行与各工具**：全要，编译器在进程里（原则 10.7 现场实例化）。它们在意的是启动快、第一次用到某样东西时快。
- **C++ 扩展库（`.cmo`）**：只依赖内核接口（原则 10.5"内核是唯一公开的 C++ 接口"）。依赖面越小，内核以外的改动越不牵连它。
- **GPU**：`tiles` 带 CUDA（NVRTC 编内核、驱动、显存池；驱动与 NVRTC 由 `tiles/src/cuda_backend.cpp` 在运行时装载）。不用 GPU 的部署不该背它，用 `tiles` 却只在 CPU 上跑的部署也不该背。
- **开发时的编译速度**：改一个算子，只重编、重链那一小块。今天改 `std/builtin/operators/ops.cpp` 一行要重链整个 `libcamel`（362 个 `.cpp`，Release 开 LTO）。

`std::cpp` 为了让生成的程序不背编译器，另写了一份运行时：`camel/standalone/` 下 23 个头文件、6050 行，有自己的字符串、数组、格式化、整数运算、故障报告与命令行参数；遇到没有翻译的算子，再经一座桥把值逐个拷进 `libcamel` 去调。同一套运行时语义有两份实现，一处语义改动要改两遍（整数细则、浮点除以零都要同时改 `std/builtin/operators/ops.cpp` 与 `standalone/num.h`），一致性只能靠 174 个对照程序逐字节比出来。

Camel 主打静态类型，类型主要参与编译期构图，运行时不靠类型信息构图。这是拆得开的前提：类型推断、重载、实例化、类型函数都是"建什么图"的问题，属于编译器；运行时只把类型当数据用（值的布局、打印、多态算子按实参类型选实现、第三方算子返回值的核对）。

### 1.2 只切成运行时库与编译器库两个库为什么不够

沿"执行一张定好的程序"与"产出或改写程序"切成两个库，能让部署不带编译器、能删掉 `standalone`，但对上面五方有四处不够：

1. **部署仍带全部执行器与算子库。** 运行时库是内核加全部执行器（`nvm`、`fvm` 与 JIT、`prl`、`macro`）加全部内建算子，约 18 万行；动态链接的部署整个带着它。
2. **一个安装入口登记全部，静态链接丢不掉。** 静态链接只取被引用的对象文件，本来能让封闭程序只带用到的部分；可登记必须显式（第 3.5 节），运行时库的安装入口要登记它的全部执行器工厂、调度遍与内建模块，于是引用了它们，链接器只好全部取进来。封闭程序用不着任何执行器，却背着 `fvm`、JIT 与 `prl`。
3. **CUDA 依赖无处放。** 设备放置进了核心（`#on`），设备的选择在执行一侧（`std/exec/devices.cpp`），GPU 的执行在 `tiles`。两个库里它要么进运行时库（每个部署都背），要么留在 `tiles` 的运行时部分（只在 CPU 上用 `tiles` 的部署照样背）。
4. **改一个算子仍重链整个运行时库。** 开发时的单位还是 18 万行。

所以单位换成"小内核加一组组件"：每个执行器、每个算子库、编译器、各组遍各是一个组件，依赖写在一张表里；部署只链接用到的组件，每个组件自己登记；宿主照旧装一个全量的 `libcamel`，组件第一次用到时才装；开发时可以把组件各编成共享库，改哪个只重链哪个。

### 1.3 要做到的

- **部署出去的程序只带用到的组件。** 封闭的程序是内核加它调到的算子所在的组件；开放的程序再加执行器组件与编译器组件。`std::cpp` 从程序的图算出这组组件，报告里写明每个为什么在。
- **运行时语义只有一份。** 解释器与生成的程序用同一个内核、同一批组件；热路径上的小函数放在内核的公开头文件里内联，`standalone` 删掉（原则 10.5）。
- **宿主照旧，装载按需。** Python 与命令行照旧链接一个 `libcamel`；组件在第一次用到某个算子、执行器、遍时才装，与 `.cmo` 在 `import` 时装载走同一套机制。启动与装载的成本用读数判（第 6 节），部署与宿主不许比今天慢。
- **依赖只在一处写。** 组件、它的目录、它依赖谁，只写在 `cmake/components.json`；构建、守卫、源根表、登记表生成器都读它。

## 2. 今天的样子

### 2.1 一个库装着一切

- `CMakeLists.txt:108-109`：`camel_layout_add_blocks()` 给 `cmake/layout-blocks.cmake` 的每个块建一个 OBJECT 库，`add_library(libcamel SHARED ${CAMEL_LAYOUT_ALL_OBJECTS})` 把它们链成一个共享库，362 个 `.cpp`。Release 开 LTO（`CMakeLists.txt:193`），Linux 加 `-Bsymbolic-functions`（`:243`），库内调用在链接时绑定。
- 块与行数：内核六块（`kernel_utils`、`kernel_core`、`kernel_ops`、`kernel_facts`、`kernel_graph`、`kernel_runtime`）134,727；`parse` 18,046；`compile` 70,919；`lib_std`（`src/stdlib/std` 下 17 个目录）80,595；`tools` 块里的剖析器 2,881 与 `camel-cli` 的代码生成器 1,714。标准库的 33 个模块各是一个 `.cmo`，不在 `libcamel` 里；模块之间的依赖写在各模块 `CMakeLists.txt` 的 `LINK_MODULES` 里。
- 谁链接它：全部工具、`.cmo`、测试模块 `test.cmo`、Python 绑定。`std::cpp` 生成的程序大多不链接它；经桥的程序链接整个 `libcamel`，今天只有一个（`test/tools/cppexec/bridged.txt` 里的 `re:test`）。
- Windows 上的导出表每次链接前生成：取各依赖目标对象文件里未定义的符号与 `libcamel` 定义的符号的交集（`CMakeLists.txt:155-172`、`:455-490`，`cmake/generate_libcamel_exports.mjs`）；生成不了的手写在 `cmake/libcamel_exports_manual.def`，其中一条是桥的 `camel::standalone::bridge::call`。工具在 Windows 上延迟装载 `libcamel.dll`（`src/tools/libcamel_tool.cmake:56`）。
- 登记靠静态对象在库装载时构造：`src/stdlib` 下 55 处文件级的 `PassKernel` 常量；遍内核表与它的查找（`src/kernel/execute/executor.cpp:83,336`）；源码模块装载器（`src/compile/src/module_source.cpp:118`）；遍声明读取器（`src/parse/src/pass_declarations.cpp:260`）；图调用槽（`src/stdlib/std/nvm/nodevm.cpp:1191`）；内建模块工厂（`src/stdlib/std/builtin/modules/factories.cpp:28`）；遍调用算子（`src/stdlib/std/exec/pass_call_operator.cpp:237`）；两个事实种类（`src/kernel/facts/facts.cpp:1791`、`src/kernel/facts/control_regions.cpp:190`）。
- 构建不强制层次：`CAMEL_LAYOUT_TRANSITIONAL` 默认开（`layout-blocks.cmake:22`），每个块拿到全部包含根，仓库根本身也是包含根（`#include "src/stdlib/std/nvm/nodevm.h"` 这样的写法编得过）。守层次的是只报告的脚本 `scripts/check-layer-includes.mjs`，按路径前缀分十层，基线 64（`scripts/guards-baseline.json:9`）。

### 2.2 `standalone` 是什么

- 转译器在生成的翻译单元开头写 `#include "camel/standalone/runtime.h"`，用到桥时再加 `bridge.h`（`src/stdlib/std/cpp/program_emitter.cpp`）。
- `src/stdlib/std/cpp/include/camel/standalone/` 的 23 个头全是内联、`constexpr` 与模板。除核心算子外，转译器还自己翻译了 `math`、`tensor`、`array`、`str`、`random`、`bytes`、`time`、`process`、`env` 这些模块的算子（`src/stdlib/std/cpp/operator_rules.cpp`）。每个头在内核或某个组件里都有对应物，第 4.4 节逐个列出。
- 桥（`src/stdlib/std/cpp/standalone_bridge.cpp`）第一次调用时 `Context::create`、`importModule`，取执行器缓存起来；每次调用把值逐个元素转成运行时的槽，结果再拷出来。`importModule` 找到 `.cmo` 后会把旁边的 `.cml` 当声明模块读进来（`src/kernel/core/context/context.cpp:1083-1110`），这一步要编译器。
- 反过来被运行时一侧引用：`math` 模块的 `intAbs` 取自 `standalone/num.h`（`src/stdlib/math/operators.cpp`）；8 个 `camel/utils/*.h` 为两边共用而只依赖标准库。

### 2.3 今天跨组件的引用

按第 3.2 节的组件表读今天的源码（`#include` 解析到的文件归哪个组件），与表不符的边逐类：

| 种类 | 个数 | 位置 | 处理 |
|---|---|---|---|
| 内核头文件里出现编译器的类型名 | 3 个头 | `camel/core/context/context.h:53-54,174,563-566`（`SemanticRecorder`）；`camel/core/module/module.h:26-27,76`（`DraftGraphBuilder` 作模块的图载荷）；`camel/runtime/graph.h:96`（前置声明 `compile::gir`） | S1 改成不透明 |
| `std.builtin`、`std.fvm` 包含工具目录下的剖析器 | 9 条，3 个文件 | `std/builtin/modules/profiler.cpp`、`std/builtin/operators/profiler.cpp`、`std/fvm/gotovm.cpp` | S1 剖析器进内核 |
| `math` 包含 `standalone/num.h` 取 `intAbs` | 1 | `math/operators.cpp` | S1 |
| `std.cxx`、`std.cml`、`tiles` 包含 `transforms/node_operator.h` | 8 | `std/cxx/opt/generic/generic.cpp:42`、`std/cml/cml.cpp:48`、`tiles/src/` 下 6 个文件；这个头 40 行，只包含内核的头 | S1 挪进内核 |
| `tiles` 包含 JIT 的 `x64_encoder.h` | 1 | `tiles/src/host_jit.cpp:13`；这个头 2,410 行，只有头，不包含仓库里别的头 | S1 挪进自己的目录，成为只有头的组件 `std.fvm.x64` |
| `compiler` 包含 `std/exec` 的 `fault_isolation.h` | 5 | `src/compile` 下 5 个文件 | 排期第 2 周"`fault_isolation.h` 回内核" |
| 直接用参考执行器 `NodeVMSchedPass` | 3 个文件 | `rewrite/fact.cpp:56`、`rewrite/module.cpp:65`；Python 绑定 `src/bindings/python/module.cpp:73,889` | 表里写成依赖 `std.nvm`；绑定这一处与原则 10.7"用 `std::run` 指向的执行器"不符，记为缺陷 |
| 直接包含编译器的头 | 15 条 | `rewrite/module.cpp:28`（`rule_templates.h`）；`transforms` 6 条；测试模块 `test.cmo` 7 条 `compile`、1 条 `parse` | 表里写成依赖 `compiler`（第 3.2 节） |
| 链接层：内核调用只在组件里定义的函数 | 0 | 图调用槽在 `src/kernel/execute/graph_caller.cpp:29,31`，执行计划的存放在 `src/kernel/runtime/exec_plan_store.cpp:47,53` | S0；S3 的链接检查守住 0 |
| 经登记接口调编译器（方向合法） | 6 条路径 | 把入口模块编码成程序 `context.cpp:1150-1152`；`.cmo` 旁的 `.cml` 声明 `context.cpp:1083-1110`；前奏的声明 `context.cpp:850-880`；库的定义图 `src/kernel/runtime/definitions.cpp:353-354,416-432`；遍声明 `src/kernel/execute/pass_declarations.cpp:155-167`；Camel 写的遍 `src/kernel/execute/camel_pass*.cpp` | S2 合成一个编译器服务 |

其余跨组件的包含都是第 3.2 节表里写明的依赖。内核对任何组件的包含是 0；执行器与内建算子对 `compiler` 的包含是 0。真正要改的只有上表前五行，都是小改动；经登记接口的六条路径是编译期的活，只在有编译器的进程里走得到，封闭的程序里没有调用方。

## 3. 内核与组件

### 3.1 内核

内核是每个进程、每个部署程序都有的那一份，只含：

- 值与内存（`core/rtdata`、`core/data`、`core/mm`、`core/array`）；
- 类型对象与驻留表（`core/type`）；
- 算子记录（`kernel/ops`、`core/operator_*`）；
- 图的存储、编辑会话、提交检查与规则索引（`kernel/graph`、`runtime/graph*`、`runtime/draft*`、`core/rule_index.cpp`）；
- 事实（`kernel/facts`、`runtime/*facts*`、执行计划的存放 `runtime/exec_plan_store.cpp`）；
- 故障与诊断（`core/error`、`kernel/diagnostics`）；
- 模块装载（`core/module`、`core/context`、`kernel/abi`）；
- 遍的驱动、调用一个函数、限额、执行观察钩子、入口实参（`kernel/execute`）；
- 剖析器（`kernel/profile`，S1 把 `src/tools/profiler/*` 并进来）；
- 编译器服务的接口（只有接口，实现在 `compiler` 组件，第 3.4 节）；
- 组件目录与按需装载（第 3.6 节）。

按块：`cmake/layout-blocks.cmake` 的内核六块全部，加 S1 并进来的剖析器与 `node_operator.h`，约 13.8 万行。

内核不含执行计划的计算、帧、循环驱动、调用算子、设备的选择（它们在 `std.exec`），不含任何具体的算子、执行器、遍，不含解析与编译。内核按名字调 Camel 函数、按键问组件目录，不认识任何组件（核心抽象第 9 节"依赖反转"）。

内核内部的分层（基础工具 → 核心 → 算子记录 → 图 → 事实 → 其余）在组件表里写成内核的六行，每行只依赖下面的行，守卫用查组件的同一条规则查它们（第 3.3 节）；六行的目录取今天 `check-layer-includes.mjs` 的 `LAYERS` 前缀，内核内部的违例计数前后接得上。六行总是一起链接，对外是一个"内核"。内核内部今天有向上的边（值层引图存储：`core/rtdata/{func,conv}.cpp`、`core/data/composite/func.cpp`、`core/error/runtime.cpp` 包含 `camel/runtime/graph.h`，而图存储又引值层），所以它是一个产物，不分开装；这些边按排期第 2 周的"分层与头文件"去掉。

### 3.2 组件

每个组件都依赖内核，下表"依赖"一栏只写内核之外的。种类：**运行时**的可以进封闭部署，只依赖内核、只有头的组件与别的运行时组件；**遍**是检查、打印、优化、转译；**编译器**是 `compiler` 本身；**只有头**的没有对象、没有安装入口；**测试**只在测试里用。

`std` 与编译器：

| 组件 | 现有块与目录 | 依赖 | 行数 | 种类 | 提供 |
|---|---|---|---|---|---|
| `std.exec` | `lib_std` 块的 `std/exec` | — | 7,149 | 运行时 | 执行计划的计算、帧、循环驱动、调用算子、设备的选择、故障隔离；各执行器共用 |
| `std.builtin` | `std/builtin` | `std.exec` | 12,082 | 运行时 | 核心算子、`array` 的原生算子、`std` 协议上的遍调用、前奏与调试构建的 `profiler` 内建模块；门面头 `camel/rt.h`（S5） |
| `std.nvm` | `std/nvm` | `std.exec` | 1,326 | 运行时 | `std::nvm`；参考执行器，登记图调用槽 |
| `std.fvm` | `std/fvm`（含 `jit/`、字节码与 JIT 的转储） | `std.exec`、`std.fvm.x64` | 15,272 | 运行时 | `std::fvm`、`std::jit`、`std::fvm::bytecode`、`std::fvm::jit_{asm,bin,mir,rmir}` |
| `std.fvm.x64` | `x64_encoder.h`（S1 挪进 `std/fvm/x64/`） | — | 2,410 | 只有头 | x86-64 指令编码，`std.fvm` 的 JIT 与 `tiles` 的宿主 JIT 共用 |
| `std.prl` | `std/prl` | `std.exec`、`std.fvm` | 6,238 | 运行时 | `std::prl`、`std::tfdump` |
| `std.macro` | `std/macro` | `std.exec` | 2,090 | 运行时 | `std::macro` |
| `std.cxx` | `std/cxx` | `std.exec` | 9,111 | 遍 | `std::opt` 与 `std::cxx::*` 优化遍 |
| `std.cpp` | `std/cpp` | `std.exec`、`std.builtin` | 13,985（含 `standalone` 头 6,050 与桥） | 遍 | `std::cpp` 及其两个变体 |
| `std.gir` | `std/gir` | — | 3,678 | 遍 | `std::gir`、`std::rgir`、`std::agir`、`std::argir`、`std::jgir`、`std::gir_regions` 等 |
| `std.cml` | `std/cml` | `std.exec`、`std.gir` | 5,528 | 遍 | `std::cml` |
| `std.inspect` | `std/{stats,tns,gc,profile,rulesets,nop}` | `std.exec` | 1,433 | 遍 | `std::stats`、`std::topo_node_seq`、`std::gc::*`、`std::profile`、`std::rulesets`、`std::nop` |
| `std.selftest` | `std/selftest` | `std.nvm`、`std.fvm` | 293 | 测试 | 测试用的 `std::` 遍 |
| `compiler` | `parse`、`compile` 两块 | — | 88,965 | 编译器 | 解析、建图、类型检查；编译器服务的实现 |

模块（一个模块至少一行，主行与模块同名；有编译期部分的分行，S4）：

| 组件 | 目录 | 依赖 | 行数 | 种类 |
|---|---|---|---|---|
| `tensor`、`tensor.passes` | `tensor`、`tensor/passes` | `std.exec`；`tensor` | 19,469（两行合计） | 运行时；遍 |
| `nn`、`ckpt`、`random` | 各自目录 | `tensor` | 2,871、991、503 | 运行时 |
| `tiles` | `tiles`（下两行之外） | `tensor`、`nn`、`std.exec`、`std.fvm.x64` | 24,366（三行合计） | 运行时 |
| `tiles.compile` | `region_pass`、`recursive_residency`、`census`、`region_test_pass` 等遍（S4 挪进子目录） | `tiles`、`std.cxx` | | 遍 |
| `tiles.cuda` | `cuda*.cpp`、`capability.cpp`、`mixed_gemm.cpp`（S4 挪进 `tiles/cuda/`） | `tiles` | | 运行时 |
| `onnx`、`onnx.export` | `onnx:run` 的执行；导出与降级（S4 分开） | `tensor`、`nn`、`std.exec`；`onnx`、`transforms`、`std.cxx`、`std.gir`、`std.macro` | 13,786（两行合计） | 运行时；遍 |
| `jit`、`jit.compile` | `jit:exec`；`jit::compile` | `std.fvm`；`jit` | 425（两行合计） | 运行时；遍 |
| `transforms` | `transforms` | `compiler` | 34,329 | 遍 |
| `rewrite` | `rewrite` | `compiler`、`graph`、`verify`、`std.cxx`、`std.exec`、`std.nvm` | 6,934 | 遍 |
| `autodiff` | `autodiff` | `transforms`、`std.cxx` | 6,222 | 遍 |
| `graph` | `graph` | `std.cxx` | 4,910 | 遍 |
| `verify`、`debug`、`pyplot` | 各自目录 | `std.exec`；`std.builtin`；`python` | 613、161、286 | 运行时 |
| 其余 18 个模块 | `bytes`、`env`、`fs`、`hash`、`io`、`json`、`laws`、`math`、`para`、`process`、`python`、`re`、`sim`、`state`、`str`、`test_support`、`this`、`time`，各一行 | — | 共 9,150 | 运行时 |
| `test` | `test/passes/test` | `compiler`、`std.cxx`、`std.exec`、`std.gir` | | 测试 |
| `dup_probe` | 故意重复登记 `io` 协议的测试探针 | — | 48 | 测试（表里的 `kind` 是 `probe`） |

使用方不是组件：`src/tools` 下的 `camel`、`camel-codegen`、`camel-debugger`、`camel-ls`、`camel-format`、`camel-pr`、`camel-cpp`，三个测试工具（`camel-parsecheck`、`camel-oprecord`、`camel-facts`）与 Python 绑定。表里各写一行它们的目录与直接用到的组件，守卫按它查它们的包含；它们链接什么见第 4.5 节。

从表上读出的两件事：

- 运行时组件一个也不依赖 `compiler`（S1、S4 之后由守卫锁住）。封闭部署只含内核与运行时组件，所以不带编译器。
- 依赖 `compiler` 的是 `transforms`、`rewrite`、`test`，经 `transforms` 还有 `autodiff`、`onnx.export`。按核心抽象第 9 节"遍只能看图"，目标是只剩 `test`；`rewrite`、`transforms` 改走编译器服务随规则引擎与变换两条线做（第 5.2 节）。守卫把"依赖 `compiler` 的行"列成读数。

### 3.3 组件表是唯一的事实

**格式**：`cmake/components.json`。

```json
{
  "format": 1,
  "components": [
    { "name": "kernel.utils", "kind": "kernel", "dirs": ["src/kernel/utils", "src/kernel/include/camel/utils"], "deps": [] },
    { "name": "kernel", "kind": "kernel", "dirs": ["src/kernel"], "deps": ["kernel.facts"] },
    { "name": "std.exec", "kind": "runtime", "dirs": ["src/stdlib/std/exec"], "deps": ["kernel"] },
    { "name": "std.fvm", "kind": "runtime", "dirs": ["src/stdlib/std/fvm"], "deps": ["kernel", "std.exec", "std.fvm.x64"] },
    { "name": "std.fvm.x64", "kind": "header", "dirs": ["src/stdlib/std/fvm/x64"], "deps": [] },
    { "name": "tensor", "kind": "runtime", "module": "tensor", "dirs": ["src/stdlib/tensor"], "deps": ["kernel", "std.exec"] },
    { "name": "tensor.passes", "kind": "pass", "module": "tensor", "dirs": ["src/stdlib/tensor/passes"], "deps": ["tensor"] }
  ],
  "consumers": [
    { "name": "python", "dirs": ["src/bindings/python"], "uses": ["kernel", "std.nvm"] }
  ]
}
```

- `name`：唯一。模块的行以模块名开头，与模块同名的那一行是主行（`import` 时建的就是它）。
- `dirs`：仓库相对目录。一个文件归目录前缀最长的那一行，所以行可以嵌套（`tensor/passes` 在 `tensor` 里，`std/fvm/x64` 在 `std/fvm` 里，内核的五个下层行在 `src/kernel` 里）。只有某几个文件要分出去时，先把它们挪进自己的子目录（S1、S4），表里只写目录，不写文件。
- `deps`：代码上的依赖——包含它的头、调用它的函数。运行时按键用到的不算（程序调 `math:sin`、流水线点名 `std::fvm`），那是按需装载的事（第 3.6 节）。依赖不成环。
- `kind`：`kernel`、`runtime`、`pass`、`compiler`、`header`、`test`、`probe`（`dup_probe`）。
- `module`：行所属的 Camel 模块；没有这一项的行打包进 `libcamel`（第 4.3 节）。
- `consumers`：可执行程序与绑定，`uses` 写它们直接用到的行。

一个组件回答哪些键（遍的 URI、执行器协议等）不写在表里：它们由登记宏声明，由生成器收进各组件的登记表与组件目录（第 3.5、3.6 节），只有那一处。

**谁读它**：

- CMake：`cmake/components.cmake`（S3）用 `string(JSON …)` 读（最低版本 3.25 已够），按行建目标（第 3.9 节）；`add_camel_module` 从表里取模块的依赖，`LINK_MODULES` 删去。
- 守卫：`scripts/check-layer-includes.mjs` 按下面的判法查，它的 `LAYERS` 前缀表删去。
- `scripts/lib/source-roots.mjs`：`SOURCE_ROOTS` 由表生成，`part` 由行的种类定（内核、`std`、模块、`compiler`、测试、使用方），`PARTS` 照旧供 `code-size.mjs` 等分栏。
- 登记表生成器 `scripts/gen-registrations.mjs`（S2）：按表知道一个源文件属于哪个组件。
- 导出表生成器（S3）：按表知道谁依赖谁。
- 组件目录（第 3.6 节）：由表与各组件的登记表生成。

**守卫的判法**：

1. **覆盖**：`src/` 与 `test/passes/` 下每个有 C++ 源文件的目录恰好归一行或一个使用方；新加的目录不在表里，守卫失败。
2. **表自身**：名字唯一；依赖都指向表里的行；不成环；`kernel` 行只依赖 `kernel` 行；`runtime` 行只依赖 `kernel`、`header`、`runtime` 行；`header` 行没有 `.cpp`。
3. **包含**：每条解析到仓库文件的 `#include "…"`，从行 A 到行 B 合法，当且仅当 B 就是 A 或在 A 的依赖闭包里（使用方看 `uses` 的闭包）；系统与第三方的头不管。违例按"A -> B：几条、几个文件"列出。
4. **名字**：`kernel` 与 `runtime` 行的文件里（注释之外）出现 `camel::compile`、`camel::parse` 算违例。
5. **链接**（`--link`，读构建出的对象）：用 `llvm-nm` 读每行对象文件的未定义符号，必须由它依赖闭包里的行、系统库或第三方库定义；`kernel` 行的只能由 `kernel` 行定义。导出表生成器读的是同一份符号表。
6. **键**（S2 之后）：每个键只有一行回答（`probe` 行除外）；`std:` 开头的键只由 `std.*` 行回答。

**门槛**：第 1、2、4、5、6 条，以及第 3 条里进入 `compiler` 的边与从 `kernel` 行出去的边，从 S3 起是硬门槛。第 3 条其余的边（今天是内核内部的 50 条与 `compiler` 到 `std.exec` 的 5 条）按基线计数（`scripts/guards-baseline.json`），排期第 3 周"分层守护改硬门槛"时一并变硬。最后一行 `guard-count` 照旧，`scripts/guards.mjs` 照旧比基线。

### 3.4 边界规则

1. **内核不包含、不命名、不调用任何组件。** 内核要组件做的事只经两种接口：按键问组件目录（第 3.6 节），或调组件登记进来的函数（执行器工厂、图调用槽、编译器服务）。
2. **运行时组件不依赖编译器**：`runtime` 行的依赖闭包里没有 `compiler`。
3. **依赖只沿组件表**：包含由守卫查；链接由第 3.3 节第 5 条与形态 (c) 查（每个组件的共享库只链接表里的依赖，Linux 加 `-Wl,--no-undefined`，Windows 的 DLL 本来要求符号全部解析）。仓库根作包含根（`#include "src/stdlib/…"`）去掉之前，包含这一级的强制靠守卫，不靠包含路径。
4. **运行时需要编译器时只经编译器服务**：内核定一个编译器服务接口，`compiler` 组件登记它；第 2.3 节那六条路径都经它。进程里没有编译器时，一律给同一条诊断"这个进程里没有编译器"，有自己的码、可断言，不是各处各写一个 `GUARD`（如 `context.cpp:1152`、`definitions.cpp:354`）。封闭的程序走不到这些路径：会走到的程序在转译时就被要求打开开放。
5. **登记由显式的安装入口完成**：每个组件一个，没有静态对象登记，也没有一个入口登记全部（第 3.5 节）。

### 3.5 登记：每个组件自己的登记表与安装入口

**为什么**：

- 静态链接只取被引用的对象文件，只靠静态对象登记、没有人引用的文件整个不进来，登记悄悄少了。
- 一个入口登记全部，就引用了全部，静态链接丢不掉任何一个（第 1.2 节第 2 条）。每个组件一个入口，部署程序只调它闭包里的那几个，链接器只取这几个组件。
- 核心抽象第 16 节"登记只在模块加载阶段（单线程），加载完冻结"：一个组件的安装就是它的装载阶段，什么时候登记、登记了什么都确定。

**怎样做**：

- **一种登记一个宏**：遍内核、执行器工厂、内建模块工厂、图调用槽、遍调用算子、事实种类、编译器服务、设备后端（S4），每个宏写明它的键（第 3.6 节）。55 处 `PassKernel` 与第 2.1 节列的其余静态对象都改成这些宏。
- **登记表按组件生成并入库**：`scripts/gen-registrations.mjs` 按组件表从每个组件的源码里收集宏，生成该组件的 `registrations.gen.cpp`，放在组件目录的根上，照 `core/error/diagnostics/messages` 的先例入库：构建时重新生成并与入库的那份比，不一致就失败。内核的行、`std.*` 的行、模块的行用同一个宏、同一个生成器、同一条守卫。
- **安装入口**：`extern "C" void camel_component_install_<名字>(camel_installer *)`（名字里的 `.` 写成 `_`），C 链接、带组件名，所以多个组件能静态链在同一个程序里（今天 32 个模块各定义一个同名的 `camel_module_create`，`camel/core/module/dynamic.h:30`，静态链在一起会重名）。入口逐条调自己的登记表；重复调用无害，装过的直接返回。模块的主行另由共享的 `.cmo` 导出 `camel_module_create` 转调它，ABI 版本照旧核对。
- **内核也一样**：内核的行各有登记表。`camel_component_install_kernel` 只装每个程序都要的（内存、类型的基础、故障出口、入口实参）；只有分析与编译要的（如那两个事实种类）按键在第一次用到时装。这样封闭部署链接内核的静态库时，不会被内核自己的登记拖进分析的代码。
- **宿主的启动入口** `camel::boot()`：装内核，把组件目录交给内核（第 3.6 节）。它不在内核里：形态 (b) 在 `libcamel` 的打包部分，形态 (c) 在宿主可执行文件链接的一个小静态库里，都由组件表与登记表生成。命令行与各工具、Python 绑定的初始化、测试工具启动时调它；形态 (a) 由生成的 `main` 直接调闭包里的安装入口。宿主没调 `boot()` 就用内核，给一条诊断（"这个进程还没有装内核：宿主先调 `camel::boot()`"），不崩；今天 `userdef.cpp:73` 把空模块交下去、`module.cpp:177` 解引用崩溃。

### 3.6 按需装载

- **内核持有组件目录**：每行是组件的名字、依赖、它回答的键、怎样到达它的安装入口。键由登记宏声明、由生成器收进目录：遍的 URI（`std:fvm`、`std:cxx::cse`、`tiles::compile`）、执行器协议（`math`、`rand`、`array`；协议名不一定等于模块名，`random` 模块回答 `rand:`，所以键取自登记，不从名字推）、内建模块名（前奏是 `""`）、服务（`compiler`、`graph-caller`）、事实种类、设备后端（`cuda`）。到达方式按形态：同一映像里的入口地址（b）、某个共享库文件与入口名（c）、模块的 `.cmo`（经模块查找，b 与 c 都是）。目录在构建时由组件表与登记表生成，由打包的一方交给内核（第 3.5 节），内核的源码里不出现任何组件的名字。
- **查找不中时先问目录**：内核里每张按键查的表——`ExecutorManager::find` 按协议找执行器（`src/kernel/execute/executor.cpp:195`，今天对未知协议懒导入同名模块，`:224`）、`passKernelOf` 按遍的 URI（`:272`）、内建模块工厂、`graphCaller()`、编译器服务、事实种类表、设备后端表——查不到时问目录：目录里有这个键，就装它的组件再查一次；没有，照旧给"未知的遍""没有这个算子""这个进程里没有编译器"。
- **装一个组件**：在装载锁下，先按依赖序装它的依赖；然后 (b) 调同一映像里的安装入口，(c) 先 `dlopen`/`LoadLibrary` 组件的共享库再调入口；模块的行走 `Context::importModule`，与 `.cmo` 在 `import` 时装载是同一条路径——`camel_module_create` 之后调主行的入口，模块的其余行（如 `tensor.passes`）在同一个 `.cmo` 里按键另装。一个组件的登记整份做完才发布，读者看到的是装完的表；装完它的登记冻结，核心抽象第 16 节按组件成立。装过的直接返回。
- **不靠操作系统的延迟装载**：延迟装载只在第一次调用导出函数时装库，登记表里的东西没有人调用就永远不装（工具今天对 `libcamel.dll` 用的就是它，见第 2.1 节）。组件的装载一律经目录。
- **何时发生**：解析算子、点名遍与执行器都在编译与链接阶段，执行开始前该装的已经装好；执行中才第一次用到的（今天 `find` 为 `exit`、`sleep` 懒导入 `process` 就是这种）走同一条路径、同一把锁。
- **枚举读目录**：要列出全部的——`camel inspect --facts` 的事实种类表（`facts.cpp:1787-1790` 的注释说的正是这件事）、遍的列表、语言服务器的补全——读目录的键，不装载；真要算某一项时才装。
- **静态部署里**：生成的 `main` 只交闭包里的行。目录里有键、程序却没链接那个组件，诊断"这个程序没有链接组件 X（它提供 Y）"；开放的程序在转译时已把要的组件算进闭包，这条诊断是兜底。
- `camel empty.cml` 预期装的是内核、`std.builtin`（前奏）、`compiler`（读源码）、`std.exec` 与 `std.fvm`（`std::run` 的默认目标）五样；S10 读出实际的清单。

### 3.7 值与类型在运行时的需要

- **类型**：内核有类型对象与驻留表，值带着类型，打印、多态算子按实参类型选实现、第三方算子返回时的类型核对（原则 10.5 契约第 2 条）都用它。类型推断、重载、实例化、类型函数、`when` 条件由 `compiler` 驱动；它们用到的类型运算在内核里，但封闭的程序里没有调用方，静态链接时不进可执行文件。
- **值**：一种类型一种表示，在内核里（原则 10.5、`arrays/` memory 第 3 节、cpp 第 3 节）：堆上的值计数回收、不移动，追踪回收只管图与类型；生成的代码握着值的句柄，不需要登记根、不经安全点。今天内核的值在会移动的分代堆上（`src/kernel/core/mm/gen.cpp` 搬迁年轻代并留转发指针），而 `standalone` 的句柄已经是计数的。把内核的值改成这种表示是"值表示统一"，规模大，是一条单独的线（第 5.2 节）。拆分本身不改值；生成的程序改用内核的堆上值（S6）要等它。
- **算子的执行**：执行器的接口照旧是 `slot_t (*)(ArgsView &with, ArgsView &norm, Context &ctx)`（`camel/core/operator.h:94`），槽里是标量或句柄。生成的代码直接调 `std.builtin` 里内建算子的执行函数；模块的算子经内核的模块表按 URI 取到执行器后调用（cpp 第 7 节），值不转换。
- **故障报告**：生成的程序沿用转译时渲染、写进故障位置常量的做法（cpp 第 6 节）——渲染器是内核里的那一份，只是在转译时由编译器进程调用；运行时只填占位、刷新输出、写标准错误、退出，这条退出路径与解释器共用。解释器在运行时用源管理器与 `debugMap` 渲染。

### 3.8 粒度的取舍

- **为什么不更粗**：第 1.2 节。
- **为什么不更细**：一个组件的固定成本是表里一行、一份生成的登记表、一个安装入口，形态 (c) 下还有一个共享库与一次装载。比组件更细的取舍由静态链接给：生成的代码直接调用的函数（`std.builtin` 的算子、内核的数值与格式化函数）只链接、不安装（第 4.1 节），链接器只取被调用的那几个对象文件；组件的粒度只决定"经键找到的东西"一次装多少。
- **几处合并**（第 7.2 节第 2 条请负责人定）：`std::fvm` 与 `std::jit` 一个组件；五个小的检查打印遍与 `std::nop` 合成 `std.inspect`；执行器的转储遍留在各自执行器的组件里；`std.macro` 单列；`x64` 编码器单列为只有头的组件。
- **`std.exec` 不进内核**：执行计划的计算、帧、循环驱动是执行器的共用件，不是内核（讨论记录那一条列的内核没有它）；封闭部署里只有 `std.builtin` 被直接调到的函数引用的那几个 `std.exec` 对象会链进来。

### 3.9 产物与名字

- **目标**：每行一个 OBJECT 库 `camel_<名字>_objects`（位置无关）。同一批对象出三种产物：
  - 静态库（形态 a）：每个非 `header` 行一个 `camel-<名字>`，内核六行合成一个 `camel-kernel`；模块的行同样。
  - `libcamel` 共享库（形态 b）：全部非模块行（内核、`std.*`、`compiler`）的对象，与今天同一批。
  - 分组件共享库（形态 c，开关 `CAMEL_COMPONENT_SHARED`）：内核一个 `camel-kernel`，每个非模块行一个 `camel-<名字>`，各自只链接表里的依赖。
  - 模块：`.cmo` 照旧一个模块一个，含该模块的全部行；(b) 链接 `libcamel`，(c) 链接 `camel-kernel` 与依赖的组件。
- **导出宏**：今天 `camel_layout_block_definitions` 给所有块定义 `CAMEL_DLL_EXPORTS`，`camel/core/global_config.h` 按它决定数据符号导出还是导入。改成按组件生成的宏，每行只给自己的对象定义；函数的导出走生成的导出表（第 4.3 节）。
- **安装**：`libcamel` 照旧；内核、运行时行与模块各行的静态库；生成的代码要的公开头只有内核的 `include/` 与门面头。今天 `scripts/collect-out.js` 把整个 `src/kernel/include` 与 `standalone` 头拷出去，之后拷这两样。
- **门面头**：生成的代码只包含一个门面头。cpp 第 2 节写的是 `camel/runtime.h`、命名空间 `camel::runtime`，但 `camel::runtime` 是图存储那一层的命名空间（`src/kernel/include/camel/runtime/graph.h` 等），混用会让人以为生成的代码在碰图。门面头叫 `camel/rt.h`、命名空间 `camel::rt`（生成的代码本来就写 `rt::`），放在 `std.builtin` 的公开头里：里面只有转发与 `using`，指向内核与 `std.builtin` 自己的函数与类型，不另有实现；它的包含闭包要小，生成的程序每次编译都读它。cpp 第 2 节的示例随之改。

## 4. 三种形态

### 4.1 静态部署：`std::cpp` 的封闭程序（默认）

- **算闭包**：`std::cpp` 在转译时从程序的最终图（`std::macro` 与按候选分派之后）算出要的组件：
  1. 每个算子节点的 URI 经组件目录查到组件（核心算子 → `std.builtin`，`math:` → `math`，`rand:` → `random`）；用到 `tiles` 且放置点名 CUDA 设备、或设备在运行时才选的程序，再加 `tiles.cuda`；
  2. 开放的程序（第 4.2 节）再加：`std::run` 在转译时的目标（写进程序，原则 10.6）的执行器组件；代码里调用、转译后仍留着的遍各自的组件；`compiler`；
  3. 按组件表取依赖闭包。
- **装与只链接**：经键找到的组件——模块的算子经内核的模块表按 URI 调（cpp 第 7 节）、执行器、遍、服务——要调安装入口；只被生成的代码直接调用的——`std.builtin` 的算子函数、内核的数值与格式化函数——只链接、不安装。开放的程序闭包里的组件一律安装：运行时产生的函数经执行器按 URI 找算子。
- **链接**：内核的静态库加闭包里各组件的静态库。没有编译器，不需要 `CAMEL_HOME`，不读 `.cml`，不装载 `.cmo`。部署出去是一个可执行文件；系统的库照常（C++ 运行库；用了 `python` 有 libpython；`tiles.cuda` 在闭包里时，CUDA 驱动与 NVRTC 照旧在运行时装载）。
- **启动**：`main` 先调内核的安装入口与运行入口——二进制标准输出、递归上限、大栈线程、按 `camel` 的规则读 `--arg`（与 `src/kernel/execute/entry_args.cpp` 是同一份代码）——再按依赖序调要装的组件的安装入口，把它们交给内核的目录。
- **链接清单**：转译器在文件头写一行机器可读的清单（组件名、静态库名，按依赖序，标出哪些要装），报告里逐个组件写它因为哪个节点、哪个遍或"开放"而在；`camel-cpp` 照清单链接。
- 这改了 cpp 第 8 节"用到模块里的算子时，程序启动时装载这些模块，依次在 `CAMEL_HOME`、可执行文件所在的目录里找"：默认的静态链接把模块的组件链进可执行文件，那句话只在动态链接时成立（第 4.3 节）。依据是原则 10.6"部署出去是一个可执行文件"。

### 4.2 开放

- 由 `std::cpp` 的显式参数打开（建议 `open=true`，在 `std.cml` 里声明）。闭包加上 `compiler` 与执行器组件（第 4.1 节），`main` 也装它们。
- 可能被当作图用的函数在程序里带上它的图——提交后的版本，与模块缓存同一种落盘形状（`graph-model/` storage 第 8 节）——由内核的图解码装回；改图的调用经编译器服务交给 `compiler`；得到的新函数用转译时写进程序的执行器执行（cpp 第 9 节，原则 10.6）。
- 模块形式里，宿主用列表之外的类型调用导出的泛型函数时，由 `compiler` 用程序带着的泛型函数体现场实例化（cpp 第 10 节）。
- `std::cpp` 的报告与文件头写明为什么开放，逐处列出。

### 4.3 全量宿主、开发形态与动态链接

- **(b) 全量宿主**：一个 `libcamel` 共享库打包全部非模块组件（内核、`std.*`、`compiler`），对象与今天同一批，Release 的 LTO 与 `-Bsymbolic-functions` 照旧。标准库的模块照旧是各自的 `.cmo`（一个模块 = `.cml` + `.cmo`，原则 10.4），`import` 时装载。`camel` 命令行、各工具、Python 绑定照旧链接它，启动调 `camel::boot()`；组件第一次用到时才装（第 3.6 节）——代码早已映射在进程里，"装"只是调安装入口。
- **(c) 开发形态**：构建开关 `CAMEL_COMPONENT_SHARED`。内核一个 `camel-kernel` 共享库，每个非模块组件一个共享库，各自只链接表里的依赖；`.cmo` 链接 `camel-kernel` 与它依赖的组件。宿主链接 `camel-kernel` 与目录的小静态库，组件第一次用到时 `dlopen`/`LoadLibrary`。改一个组件只重链那一个共享库。它当不当开发构建的默认由读数定（第 6 节、第 7.2 节第 1 条）。
- **进程里只有一个内核**：(a) 全静态；(b)(c) 所有组件与 `.cmo` 共用一个内核共享库（`libcamel` 或 `camel-kernel`）。静态链接的程序不装 `.cmo`：`.cmo` 链接的是共享的内核，装进来就有两个内核（两个堆、两张类型表）。内核在静态形态下拒绝装载 `.cmo`，诊断说明改用动态链接。
- **动态链接的部署**（参数，非默认，建议 `link=dynamic`）：程序链接安装好的 `libcamel`；用到的模块作为 `.cmo` 在启动时装载，依次在 `CAMEL_HOME`、可执行文件所在的目录里找。Windows 上，生成的代码可能调用的内核与 `std.builtin` 符号必须在 `libcamel` 的导出表里，而构建时没有生成的程序可扫。办法是一个"导出探针"：从转译器的算子译法表生成一个翻译单元，引用译法表能写出的每个函数，作为 `libcamel` 的导入扫描目标。译法表是唯一的事实，探针跟着它走，不另手写清单。
- **导出**：(b) 的 `libcamel` 照今天的办法生成导出表（它定义的 ∩ 依赖它的目标未定义的）。(c) 每个组件一份：依赖它的目标按组件表取，导出只含它们用到的符号，其余隐藏（Windows 是 `.def`，Linux 是版本脚本）；这同时是依赖的链接级检查——不在表里的依赖方用它的符号，链接不过。`cmake/generate_libcamel_exports.mjs` 推广成按组件生成；手写清单在桥删掉之前只剩桥的那一条。

### 4.4 `standalone` 承担的事由谁接住

| `standalone` 头（行数） | 承担的事 | 之后在内核或哪个组件里 | 哪一步 |
|---|---|---|---|
| `core.h`（270） | 故障位置、故障报告与退出、递归计数、二进制标准输出、大栈线程上运行 | 内核 `core/error` 的故障与退出路径（与解释器共用）、`execute/limits`、`init.h`、`utils/big_stack_thread.h`；转译时渲染好的故障位置是内核给生成代码的形式 | S5 |
| `num.h`（381） | 回绕的加减乘、带位置的整数除与取余、乘方、数值转换、`intAbs` | 内核公开头里的一份，`std.builtin` 的算子、`core/numeric_convert*.h` 与生成的代码共用；`intAbs` 进 `camel/utils/int_div.h` | S5（`intAbs` 在 S1） |
| `half.h`（262）、`complex.h`（132） | bf16/f16、复数 | 内核 `core/rtdata/half.h`、`core/rtdata/complex.h` | S5 |
| `format.h`（783） | `println`、`format` 与格式说明 | `std.builtin` 的 `operators/{text,float,complex}_format.h`、内核的 `utils/format_spec.h`、`utils/number_text.h`：标量部分 S5，容器部分随堆上的值 S6 | S5、S6 |
| `entry.h`（363） | `main` 的 `--arg` | 内核 `src/kernel/execute/entry_args.cpp` | S5 |
| `str.h`、`text.h`、`bytes.h`（369）、`case_tables.h`（878） | 字符串、UTF-8 操作、字节、大小写表 | 内核的字符串与字节值（值表示统一）与 `str`、`bytes` 模块的组件；大小写表只留 `str` 模块那一份（今天同一脚本生成两份） | S6 |
| `array.h`（1582） | 带形状、计数的数组与数组算子 | 内核的数组与数据块（值表示统一）、`std.builtin` 的数组算子、内核 `core/math` | S6 |
| `opt.h`、`fn.h`、`hof.h`、`record.h`、`enum.h`、`recursive.h`（467） | `T?`/`T!`、闭包、高阶函数、记录、枚举、递归类型 | 内核的值（值表示统一）；元组与结构体在生成的代码里按值，仍是生成的 `struct`（cpp 第 3 节） | S6 |
| `clock.h`、`random.h`、`library.h`（236） | 时间、Philox 随机数、环境 | `time`、`random`、`env` 模块的组件（静态链接，经模块表），共用的 `utils/philox.h` 等照旧 | S6 |
| `foreign.h`、`bridge.h`（298）与桥的两份 `.cpp`（409） | 运行时对象的句柄；调没有翻译的算子 | 删去：值就是内核的值，模块算子经模块表调用 | S6 |
| `runtime.h`（29） | 汇总头 | `camel/rt.h` | S5 |

转译器（`std.cpp`）照旧做它自己的事：发射代码、在转译时渲染故障位置、静态规划（栈与区域的安排，cpp 第 4 节）、检查封闭、算组件闭包、为开放的程序带上图与链接清单。

### 4.5 各宿主与目标链接什么

- **链接 `libcamel`（形态 b）**：`camel` 命令行、调试器、语言服务器、`camel-format`、`camel-codegen`、`camel-pr`、`camel-parsecheck`、`camel-oprecord`、`camel-facts`、Python 绑定。启动调 `camel::boot()`，各自用到什么装什么：`camel-pr` 从不装编译器，`camel-format` 不装执行器。
- **都不链接**：`camel-cpp`（调用旁边的 `camel` 与系统的 C++ 编译器）。
- **`.cmo`**：(b) 链接 `libcamel`，(c) 链接 `camel-kernel` 与依赖的组件；每个模块的行另出静态库，供形态 (a)。
- **测试模块** `test.cmo`：同模块；它依赖 `compiler`，只在宿主里用。
- **生成的程序**：形态 (a) 是内核加闭包；动态链接时是 `libcamel` 加 `.cmo`。

## 5. 施工分步

每张卡一条车道能各自合并、各自验收。验收一律包括：三种构建（Release、Debug、profile）在构建机上通过；快层与基线比没有新红；附 `node scripts/code-size.mjs` 的增减；改了装载路径的卡（S2、S3、S10、S5、S7）附第 6 节的读数。下面只写各卡另外的判据与读数。区号按排期页。

### S0 图调用槽与执行计划的存放在内核（第 1 周）

- **内容**：图调用槽（`setGraphCaller`、`graphCaller`）定义在内核（`src/kernel/execute/graph_caller.cpp:29,31`），`std.nvm` 只登记（`nodevm.cpp:1188-1191`）；`execPlanKind`、`execPlanOf` 定义在内核（`src/kernel/runtime/exec_plan_store.cpp:47,53`）。组件方案里内核要能单独链接，这两处是必要条件。
- **判据**：`src/stdlib` 里 `setGraphCaller` 只剩登记一处；内核对象的未定义符号里没有组件定义的（S3 的链接检查）。
- **读数**：前一条在 `ae7b29d477` 上满足；后一条随 S3 读。
- **区** ②。

### S9 装载读数的量具与基线（第 1 周末，先于 S2）

- **内容**：
  1. `scripts/load-readings.mjs`：按第 6.2 节量第 1–4 项与增量构建，参数是一份安装（`--camel <install>/bin/camel`）与形态名；形态 (a) 的程序由它调 `std::cpp` 与 `camel-cpp` 编出。输出 JSON 与一张表，头上写 `hostname`、CPU 型号与核数、操作系统、提交、构建配置、形态。
  2. 测试程序放 `test/cases/perf/load/`：空程序、导入 `math` 并调一个算子、导入 `nn` 并调一个算子、`fib`。
  3. `internal/tools/camel-remote.ps1` 的检查表加一项 `load-readings`，在构建机上用 `-Check load-readings -WholeWidth` 跑。
  4. 在 S2 合并之前的树上量出基线，记进 `test/selection/load-baseline.json`（与 `perf-ratios.json` 同一种写法：计时记比值，内存记字节）。形态 (a) 的基线是今天 `standalone` 编出的程序。
- **判据与读数**：基线连量两轮，每项两轮的中位数之差在第 6.2 节的噪声之内；基线文件写明机器与提交。
- **依赖**：无。
- **区** ⑩。

### S1 清残留：内核与运行时组件不提编译器，错位的引用归位（第 1 周末至第 2 周初）

- **内容**：
  1. 内核头里编译器的类型名换成不透明的：`Context` 的 `SemanticRecorder *`（`context.h:53-54,174,563-566`）照同一页 `graphBuildSession()` 的写法；`Module::graph_payload_t`（`module.h:26-27,76`）同样处理；`graph.h:96` 的前置声明删去。编译器一侧在用处转回自己的类型。
  2. `intAbs` 进 `camel/utils/int_div.h`，`math/operators.cpp` 不包含 `standalone/num.h`。
  3. `src/tools/profiler/{advanced,analysis,core,tracers}` 挪进 `src/kernel/profile/`，改第 2.3 节那 9 条包含。
  4. `src/stdlib/transforms/node_operator.h` 挪进内核（与它包含的 `camel/runtime/node_operator.h` 同处），改 8 条包含。
  5. `x64_encoder.h` 挪进 `src/stdlib/std/fvm/x64/`，`tiles/src/host_jit.cpp:13` 与 JIT 后端改包含。
  6. `src/tools/codegen/source/generator.cpp` 编进 `camel-cli`。
  7. 去掉库对 `gtest` 的链接（`camel_layout_block_links` 给每块都链了 `gtest::gtest`；`src/` 里没有包含 gtest）。
- **判据与读数**：`check-layer-includes` 从 64 降到 55（`stdlib → tools` 9 条消失）；内核与运行时组件的文件里（注释之外）`camel::compile`、`camel::parse` 的出现为 0（今天 7 行，在第 2.3 节那 3 个头里）；按第 3.2 节的表，`std.cxx`、`std.cml`、`tiles` 到 `transforms`，`tiles` 到 `std.fvm`，`math` 到 `std.cpp` 的包含都是 0。
- **依赖**：无。与语义层半边同改 `context.h`，改动只有几行，谁先合谁后变基。
- **区** ①⑧（第 5 条碰 `tiles` 的一行包含，⑤）。

### S2 组件表、每个组件的登记表与安装入口、编译器服务（第 2 周初）

- **为什么**：第 3.5 节。
- **内容**：
  1. `cmake/components.json` 第一版：第 3.2 节的两张表，格式按第 3.3 节。这一步只有登记表生成器读它；构建与守卫读它在 S3。
  2. 第 3.5 节的登记宏；55 处 `PassKernel` 与第 2.1 节列的其余静态对象改成宏；`scripts/gen-registrations.mjs` 生成并入库每个组件的登记表；每个组件的安装入口。模块的行同一套，`.cmo` 的 `load()` 调它主行的入口。
  3. 编译器服务：把源码模块装载器（`userdef.cpp:345-347`，`module_source.cpp:118` 登记）与遍声明读取器（`src/kernel/execute/pass_declarations.cpp:177-179`，`src/parse/src/pass_declarations.cpp:260` 登记）合成内核里的一个接口，由 `compiler` 的安装入口登记；没有登记时第 2.3 节六条路径给同一条诊断。这条诊断今天只是 `userdef.cpp:85-97` 的内部错误，先把它做成有自己的码、可断言的出口。
  4. `camel::boot()` 与组件目录的生成（第 3.5、3.6 节）。这一步的 `boot()` 装内核后按依赖序装目录里的全部组件——与今天静态对象在库装载时登记的是同一批，行为不变；S10 把它换成按需。宿主启动时调它：第 4.5 节第一条的各工具与 Python 绑定的初始化。
- **判据与读数**：
  - 静态对象登记计数为 0（守卫数一切在装载时靠静态对象登记的东西，今天读到第 2.1 节列的那些；判据是计数为 0，不是这份名单）。
  - 组件表里每个非 `header` 行有登记表与安装入口；入库的登记表与重新生成的逐字相同。
  - 三条用例：测试目录里一个只装内核与 `std.builtin` 的宿主（不调 `boot()`，只调这两个安装入口）导入一个 `.cml` 模块，得到"这个进程里没有编译器"；同一个宿主在流水线里点名一个源码模块里用 Camel 写的遍（`camel_pass.cpp` 在点名时动态登记，属模块自己的装载），得到同一条诊断；宿主不调 `boot()` 就建上下文，得到"这个进程还没有装内核"，不崩。
  - 遍的列表与 S2 之前逐字相同；"未知的遍"的诊断用例照旧通过。
  - 第 6 节第 1–4 项，(b) 不比基线慢。
- **依赖**：S9 的基线。改动落在 `nodevm.cpp`、`fastvm.cpp`、`taskflow.cpp`、`nop.cpp` 等文件末尾的登记几行，与流的核心（`nodevm.cpp`）、驻留执行（`taskflow.cpp`）碰同一批文件但不碰同一段，后合的一方变基。
- **区** ⑧。

### S3 按组件表出构建目标（第 2 周）

- **内容**：
  1. `cmake/components.cmake` 读组件表建目标（第 3.9 节）：每行一个 OBJECT 库，三种产物。`cmake/layout-blocks.cmake` 的块定义换成读表；过渡开关 `CAMEL_LAYOUT_TRANSITIONAL` 照旧，排期第 3 周分层守护改硬门槛时关。
  2. 模块：`add_camel_module` 从表里取依赖，`LINK_MODULES` 删去；各模块的行出静态库。
  3. 导出：按组件的导出表（第 4.3 节）；数据符号的导出宏按组件生成（第 3.9 节）。
  4. 开关 `CAMEL_COMPONENT_SHARED`（形态 c）；`scripts/collect-out.js` 按形态收产物与公开头；`AGENTS.md` 的 `libcamel.dll` 一段在 (b) 下照旧，加一句 (c) 的产物。
  5. 守卫：`check-layer-includes.mjs` 按第 3.3 节判，加 `--link`；`source-roots.mjs` 读表；门槛按第 3.3 节。
  6. 文档：核心抽象第 9 节"每一块是一个独立的构建目标""层次单向"两段、`docs/design/architecture/README.cn.md` 第 3 节、`docs/design/release/modules/libraries.cn.md` 第 2 节按组件表改；`docs/design/architecture/layout-map.cn.md` 里块名的说明指向组件表。
- **判据与读数**：
  - (b)：`libcamel` 的对象清单与 S3 之前逐个相同；第 6 节第 1–4 项不比基线慢；第 5 项（`fvm` 热路径，perf 计划里 fib 等几条）在限内。
  - (c)：构建通过，快层结果与 (b) 相同；每个共享库的导出数（Windows 的 Debug 与 Release 各一份），`camel-kernel` 低于 65535 并留一成余量；第 6 节第 1–6 项的读数（这一步的 (c) 是启动时全部装）。
  - (a)：每个组件的静态库只靠它的依赖闭包就能解析（链接检查为 0）。
  - 编译阶段：三个大程序（前奏、最大的标准库模块、`tiles` 的一个用例）的 `--time-phases`，(b) 与基线相同，(c) 报。
  - 守卫：新基线（内核内部的 50 条、`compiler` 到 `std.exec` 的 5 条按基线计；硬门槛那几条为 0）；依赖 `compiler` 的行的清单。
- **依赖**：S1、S2。
- **区** ⑧。

### S4 模块成为组件（第 2 周，S3 之后）

- **内容**：
  1. 有编译期部分的模块分行：`jit`/`jit.compile`、`onnx`/`onnx.export`、`tensor`/`tensor.passes`、`tiles`/`tiles.compile`。遍的源文件与包含 `std.cxx`、`std.gir`、`transforms` 头的源文件挪进各自子目录，归编译期的行（如 `tiles/src/{region_pass,recursive_residency,census,region_test_pass}.cpp`、`onnx` 的导出、`jit::compile`；`tensor/passes/` 已是子目录）。`load()` 里的登记分到各行的登记表。
  2. `tiles.cuda`：`tiles` 给一张设备后端表（键是后端名），CUDA 后端（`cuda.cpp`、`cuda_backend.cpp`、`cuda_pool.cpp`、`cuda_resources.cpp`、`cuda_submission.cpp`、`capability.cpp`、`mixed_gemm.cpp`）挪进 `tiles/cuda/`，由 `tiles.cuda` 的安装入口登记；`resident_block.cpp` 等直接调 CUDA 的地方改经这张表。放置点名 CUDA 设备时按键装 `tiles.cuda`。
  3. 内核给"登记一个静态链进来的模块"的入口：做 `loadCmoModule`（`src/kernel/core/module/dynamic.cpp:391`）在打开动态库之后做的事，不找旁边的 `.cml`——声明在转译时已经核过。
  4. 静态形态的内核拒绝装载 `.cmo`（第 4.3 节）。
- **判据与读数**：每个模块的行两种形态都构建；测试目录里一个小宿主静态链接内核、`std.builtin` 与 `math`、`str`、`random`、`time`、`env` 的组件，不设 `CAMEL_HOME`、没有标准库目录，经模块表各调一个算子，结果与解释器相同，链接结果里没有 `compiler` 的符号（`nm`/`dumpbin` 读数）；一个只在 CPU 上用 `tiles` 的静态链接里没有 `tiles.cuda` 的对象；`tiles` 的 GPU 计划在有卡的机器上结果不变。
- **依赖**：S3。碰 `tiles`（区⑤）与 `tensor` 的模块入口，与 `tiles` 以 `each` 为主路那条线错开合并。
- **区** ⑧⑤。

### S10 按需装载（第 2 周，S3 之后，与 S4 并行）

- **内容**：第 3.6 节全部——内核各查找点接目录；装载锁与整份发布；`boot()` 只装内核、交目录；(c) 的行按文件装；模块的行走 `importModule`；枚举读目录；`--time-phases` 加 `component_load:<名字>` 一项；静态部署里"没有链接组件"的诊断。
- **判据与读数**：
  - 快层在 (b) 与 (c) 下结果与 S3 相同。
  - `camel empty.cml` 装的组件清单是第 3.6 节预期的五样；多出来的逐个说明原因。
  - 遍的列表、`camel inspect --facts` 的事实种类表与 S10 之前逐字相同。
  - 并发：`std::prl` 下在工作线程里第一次用到一个模块的算子，结果与串行相同，组件只装一次（`component_load` 只有一项）。
  - 第 6 节第 1–4 项：(b) 不比基线慢；(c) 报，与 S3 的 (c) 读数并列（S3 是全部装，S10 是按需）。
- **依赖**：S2、S3。
- **区** ⑧①。

### S5 标量、故障与入口进内核；生成的程序按组件闭包链接（第 2 周末）

- **内容**：
  1. 第 4.4 节标 S5 的几行：`standalone` 里与堆上的值无关的那一半，在内核与 `std.builtin` 里只留一份，解释器与生成的程序共用。内建算子改调同一批内联函数。
  2. 门面头 `camel/rt.h`（第 3.9 节）。
  3. `std::cpp` 算闭包、写链接清单与报告（第 4.1 节）；生成的 `main` 装内核与要装的组件；`camel-cpp` 照清单链接静态库；`standalone` 里对应的头删去（堆上值的那些留到 S6）。
  4. 内核的安装入口只做部署程序一定要的事（第 3.5 节）；图空间、驻留表的大表在第一次用到时建。
  5. `test/plans/feat/trans/cpp.plan.toml:26` 的"输出里不得出现 `camel/core/`、`libcamel`"一类期望随之改写。
- **判据与读数**：
  - `test/tools/cppexec/expect.txt` 的 174 个程序照旧与 `std::fvm` 一致（已知的 8 + 2 条"状态类入口值"红照旧，不新增）；每个程序的链接清单与实际的链接输入相同，没有一个链接 `compiler`。
  - 形态 (a) 的第 1、4 项不比基线（今天 `standalone` 编出的程序）慢、多；二进制大小与链接映射里最大的二十个内核对象，与今天的大小并列。
  - 每个程序 `-O2` 的编译时间前后对照，`camel/rt.h` 包含闭包的行数；`agree_with_fvm` 的 CPU 读数（今天 214.8 s）。
  - 生成程序的运行时间：cppexec 里计时的几条（递归、循环、格式化）前后对照，差在噪声内。
  - 两份变一份的函数逐项列出，附行数。
- **依赖**：S3、S4。**整数细则与浮点除以零两条先合**：它们改的正是 `num.h` 与 `ops.cpp` 这两份，先改对再并成一份，免得改两遍。
- **区** ⑧②。

### S6 堆上的值与模块算子经内核（第 3 周前半）

- **内容**：字符串、字节、数组、闭包、`T?`/`T!`、记录与枚举、`Ref`、映射与集合在生成的程序里用内核的值；时间、随机数、环境与其他模块的算子经内核的模块表调用（模块的组件在闭包里，`main` 装了它），值不转换；删桥（`standalone_bridge.cpp`、`standalone_foreign.cpp`、`bridge.h`、`foreign.h`）与 `libcamel_exports_manual.def` 里 `bridge::call` 一条；第 4.4 节标 S6 的头删去，大小写表只留 `str` 模块那一份。
- **判据与读数**：cppexec 全部一致；`bridged.txt` 删去（`re:test` 链接内核与 `re` 的组件，不链接 `compiler`）；交给模块算子的大数组不复制（用分配读数断言）；数组多的几个程序运行时间前后对照。
- **依赖**：值表示统一交出第 5.2 节的四样、S4、S5。
- **区** ⑧。

### S7 封闭与开放（第 3 周）

- **内容**：`std::cpp` 的两个参数（打开开放、动态链接）在 `std.cml` 里声明；封闭检查（cpp 第 8–10 节：对外接口要具体类型、导出的泛型函数在导出处列实例、需要开放而没打开时逐处报错）；开放的程序闭包加 `compiler` 与执行器组件并全部安装，带图的函数带上图的字节并由内核解码；导出处的实例列表读 `#instances`（第 7.2 节第 3 条）；动态链接时 Windows 的导出探针（第 4.3 节）。
- **判据与读数**：封闭性逐个程序查，开放程序的名单两个方向都查（cpp 第 11 节）；封闭程序的闭包里没有 `compiler` 与任何执行器，开放程序的闭包里有 `compiler` 与 `std::run` 的执行器组件；两个开放的例子——模块形式的泛型导出被 C++ 宿主用列表外的类型调用；运行时从未知候选里选出函数再求导——打开时运行正确，没打开时转译报错并逐处点名；开放的程序在没有 `CAMEL_HOME` 的环境里运行（图来自程序自带的字节）；第 6 节第 3 项的 (a) 一栏。
- **依赖**：S6；`.cmc` 读回那条线交出的图编解码（第 5.2 节）；负责人定 `#instances`。
- **区** ⑧③。

### S8 去掉 `standalone` 的收尾（第 3 周末）

- **内容**：`src`、`scripts`、`cmake`、`test/tools` 里 `standalone` 的名字清干净（`cppexec/run.py --standalone`、`collect-out.js` 的路径与注释、转译器里的名字）；`docs/design/cpp-standalone/` 归档；cpp 第 2、8、12 节按本稿改。
- **判据与读数**：上述目录里 `standalone` 为 0；`code-size` 读数（`standalone` 头 6,050 行与桥删去）；cppexec 全绿。
- **依赖**：S6、S7。

### 5.1 先后一览

- S0 的判据已满足；S9 先做，S2 合并前要有基线；S1 不等别的。
- S2 等 S9；S3 等 S1、S2；S4、S10 等 S3，两者可以并行；S5 等 S3、S4。
- S6 等 S5 与值表示统一；S7 等 S6、`.cmc` 读回那条线的图编解码与 `#instances`；S8 等 S6、S7。

排期第 2 周的拆分一项对应 S1–S5 与 S10，它们都不等 `.cmc` 读回与值表示统一；等这两条线的只有生成的程序改用内核的堆上值（S6）与开放（S7），在第 3 周，与排期"`std::cpp` 默认封闭部署、去掉 `standalone`"同处。

### 5.2 与别的车道

- **`.cmc` 读回、模块缓存**：图的编码与解码（提交后的版本与字节互换、常量按类型编码，`graph-model/` storage 第 8 节）是内核图存储的一部分；装载不解析、不做类型检查，本来就不需要编译器。缓存的单位、有效性、接口指纹、警告重放在 `compiler` 里。照这样写，S7 直接用它。
- **值表示统一**：要它单独一份施工规格。S6 要它交出四样：(1) 每种值一种对象布局，句柄计数、不移动，生成的代码握着它不需要根与安全点；(2) 公开头里的句柄类型带内联的计数加减、下标与带位置的边界检查；(3) 算子的执行函数直接收发这些值，执行器的槽接口不变；(4) 区域分配的运行时支持（cpp 第 4 节的静态规划）。还有一处要它的规格回答：生成的程序里元组与结构体按值，交给模块算子时要成为内核的对象，这一步装箱在规格里怎样说明、算不算 cpp 第 8 节说的"边界上转换"。它与 `Program`/`GraphId` 退场（第 3 周）都改函数值的表示，两份规格先对齐先后。
- **语义层半边**（第 2 周，`Context`）：S1 只改 `context.h` 几行，谁先合谁后变基。
- **整数细则、浮点除以零**：排在 S5 之前（见 S5）。
- **流的核心、驻留执行、`prl` 一条路径**：`std.prl`、`std.nvm` 各是组件，与拆分没有依赖；S2 只改它们文件末尾的登记几行（`prl-single-path-spec.cn.md` 说的就是这件事）。`prl` 一条路径若去掉 `std.prl` 对 `std.fvm` 的依赖，表里那一格随之改。
- **执行语义统一（宏求值器并入）**：落地时 `std.macro` 的行并进接收它的那个执行器的行。
- **放置 `#on`**：设备后端的键（`cuda`）与 `tiles.cuda` 的行由 S4 立，放置那条线按键找后端。
- **规则引擎、变换**：`rewrite`、`transforms` 的行依赖 `compiler`，它们直接调编译器内部（第 2.3 节），与核心抽象第 9 节"遍只能看图"、`libraries` 第 5 节"只看得见内核接口"不符；改走编译器服务随这两条线做，`vmap.cpp` 改用 Camel 写之后那几处自然消失。它们改完，表里删掉那两格 `compiler`。
- **编译前端重写**（第 3 周）：全在 `compiler` 内部；新目录要进组件表，否则守卫失败。
- **分层守护改硬门槛**（第 3 周）：第 3.3 节按基线计的那些边在这时变硬，`CAMEL_LAYOUT_TRANSITIONAL` 关掉。

## 6. 装载性能

### 6.1 成本从哪来

- **今天**：`camel` 启动，Windows 上第一次调用 `libcamel` 的导出函数时延迟装载它，Linux 上进程启动时就装；装载时全部静态对象构造，登记 55 个遍内核、内建模块工厂、两个事实种类等（第 2.1 节）；然后建上下文、读前奏、解析与编译程序、跑遍。`import` 一个 `.cmo` 是一次 `dlopen`/`LoadLibrary`、核对 ABI 版本、`load()` 登记、读旁边的 `.cml` 声明。`std::cpp` 生成的程序只有 C++ 运行库的启动与 `main`。
- **(b)**：映射的是同一个映像；装载时没有静态对象登记；`boot()` 装内核、交目录；之后只装用到的组件（空程序预期五样，第 3.6 节），每样是一次安装入口的调用。比今天少的是没用到的组件的登记；多的是每个键第一次不中时问一次目录（一次哈希查找、一次加锁），之后命中。预期不比今天慢；风险在于某个热的查找每次都走目录，判据会抓到。
- **(a)**：没有任何动态装载，`main` 调内核与闭包里组件的安装入口，然后是程序。比今天的 `standalone` 程序多的是内核的安装入口与静态链进来的内核代码（页面装入与常驻内存），所以内核的安装入口只做部署程序一定要的事（S5）。
- **(c)**：每个组件第一次用到是一次共享库的装载（映射、重定位、解析导入；Windows 的 `LoadLibrary` 比 Linux 的 `dlopen` 贵）加一次安装入口；组件之间的调用经 PLT/IAT，跨组件没有 LTO 与 `-Bsymbolic-functions` 的绑定，`fvm` 调内核的热路径可能变慢。换来的是增量构建：改一个组件只重编那几个对象、重链那一个共享库。

### 6.2 判据与读数

**量什么**（每项基线与三种形态各一栏）：

1. **空程序启动**：`camel empty.cml` 的进程墙钟。(a) 是同一个程序经 `std::cpp` 与 `camel-cpp` 编出的可执行文件，基线是今天 `standalone` 编出的那个。
2. **导入一个模块**：`import_math.cml`（导入 `math`、调一个算子）与 `import_nn.cml`（`nn` 带着 `tensor`）各减去空程序；(b)(c) 同时报 `--time-phases` 里的 `cmo_load` 与 `component_load`。
3. **第一次调用执行器**：`camel empty.cml std::nvm`、`std::fvm`、`std::jit`、`std::prl` 各减去 `camel empty.cml std::nop`；(b)(c) 同时报 `component_load:<执行器>`；(a) 在 S7 之后量开放程序第一次经执行器运行一个运行时产生的函数。
4. **常驻内存**：上面各程序与 `fib.cml` 的峰值常驻集（Linux 用 `/usr/bin/time -f %M`，Windows 读进程的峰值工作集）。

另外两项守住别的东西：

5. **热路径**：`scripts/perf-run.mjs` 跑性能计划；(a)(b) 在它的限内，(c) 报比值。
6. **增量构建**（只为 c）：四处探针改动——`src/stdlib/std/builtin/operators/ops.cpp`、`src/stdlib/std/fvm/fastvm.cpp`、`src/compile/src/module_source.cpp`、`src/kernel/runtime/graph.cpp` 各加一个不被调用的函数——之后 `cmake --build` 到完成的墙钟，Debug 与 Release 各量；再加快层的墙钟（`node scripts/test.js`，同一台机器、同样的并行宽度）。

**怎么量**：

- 每个读数先跑 3 次热身，再跑 21 次，报中位数与四分位距；各形态轮流排（基线、a、b、c、基线……），负载的漂移平摊到每一栏。增量构建每处改动量 5 次。
- 计时用比值：除以同一窗口里固定原生程序（`test/tools/perf-ratio/anchor.c`）的时间；锚在一轮前后各量一次，两次之差超过 `test/selection/perf-ratios.json` 的 `anchorDrift` 时这一轮不可比、重跑——与 `scripts/perf-run.mjs` 同一套算术（`scripts/lib/perf-ratio.mjs`）。基线记的也是比值，所以跨窗口可比。
- 在构建机上经 `internal/tools/camel-remote.ps1 -Path <工作树> -Build release -Check load-readings -WholeWidth` 量；计时读数用整宽票，这段时间机器上没有别的活。(c) 是同一棵树打开 `CAMEL_COMPONENT_SHARED` 的另一份构建，脚本两份一起量。
- 报告头写 `hostname`、CPU 型号与核数、操作系统、提交、构建配置、形态；基线与读数的 `hostname` 不同就不比。
- Windows 另量一份：DLL 的装载成本 Windows 与 Linux 差得最多，(c) 当不当默认要看两边。量不到时那一栏写"缺"，不从 Linux 的数推。

**判据**：

- **"不比基线慢"**：中位数不超过基线的中位数乘以（1 + 噪声），噪声取基线 21 次的四分位距占中位数的比例与 3% 中较大者；内存不超过基线加 2% 与 1 MB 中较大者。
- **(a)、(b)**：第 1–4 项都不比基线慢，第 5 项在限内。任一项不满足，那张卡不合并，按读数找原因（如内核的安装入口做了部署不需要的事、某个查找每次都走目录）。
- **(c)**：不设上限；第 1–4 项写明慢多少（比值与绝对值），与第 6 项一起交第 7.2 节第 1 条。
- (a) 的二进制大小与链接进来的内核对象清单作读数，不设门槛，与今天 `standalone` 程序的大小并列。

### 6.3 在哪几步量

- S9：基线（今天的树：`camel` 与 `standalone` 程序）。
- S2：(b)，登记从静态对象换成 `boot()`，装的仍是全部。
- S3：(b) 与 (c)（全部装），增量构建，快层墙钟，导出数。
- S10：(b) 与 (c)（按需）。
- S5：(a) 的封闭程序。
- S7：(a) 的开放程序。

## 7. 风险与要负责人定的

### 7.1 风险

1. **值表示统一规模大，S6–S8 等它。** 第 3 周开始时它若还没交出第 5.2 节的四样，S6–S8 顺延；S1–S5、S10 不受影响，生成的程序在此之前照旧正确（堆上的值仍用 `standalone` 的那几个头，桥仍在）。对策：它的规格第 1 周写出、第 2 周开工，与 S3 并行。
2. **Windows 的导出上限。** (b) 的 `libcamel` 导出与今天同一批；(c) 的 `camel-kernel` 要导出全部组件用到的内核符号，Debug 下模板与未内联的函数很多，可能逼近 65535。S3 先量；超了的对策按读数定：跨组件最多的模板实例收进内核的非模板接口。(c) 只是开发形态，超限只挡 (c)。
3. **跨 DLL 的全局数据与单例**（只在 c）。组件第一次从库外读内核的全局数据（`camel/core/mm/gen.h` 的 `autoSpaceSafepointSlowPath`、`nativeCodeDepth`，`camel/profile/profile.h:67`，`global_config.h:21`）；头文件里带静态局部变量的内联函数在 Windows 上每个 DLL 一份，单例会变成几个。前者链接时会点名，按点名改成经函数读；后者 S3 扫一遍内核与各组件的公开头，挪进 `.cpp`。(a)(b) 都是一个映像，不受影响。
4. **静态库与 LTO。** Release 的对象是 LTO 中间码，只有同一个编译器能链接。仓库内的测试用构建本身的编译器，没有问题；发给用户的静态库要另编一份不带 LTO 的对象，只在打包时编。另外内核与组件的接口是 C++ 的，生成的程序要用 ABI 相容的工具链（Linux 上同一个 C++ 标准库，Windows 上同一个 CRT），`std::cpp` 的文件头写明。
5. **生成程序的编译时间。** 更早的产物包含运行时的大半头文件，编译一个 fib 要 6.9 秒；换成 `standalone` 后每个程序约 1–2.5 秒（中位 2.1 秒），几乎都花在 C++ 标准库的头上（`docs/design/cpp-standalone/README.cn.md`）。改包含内核的头，不能退回 6.9 秒那一档：门面头 `camel/rt.h` 的包含闭包要压小，`cppexec` 照旧把门面头预编译一次；S5 读每个程序的编译时间。
6. **登记漏了。** 显式安装之后，漏收一处登记，行为会悄悄变（某个遍"未知"）。对策是 S2 的登记宏、构建时生成与比对、守卫，加上现有的"未知的遍"诊断用例与遍列表的逐字对照。
7. **依赖"装载时全部登记好"的代码。** 枚举表的（遍的列表、事实种类表、补全）与在执行器建好时一次性收进遍内核的（`installPassKernels`；`executor.cpp` 已有"执行器建在遍内核之前也能答"的路径）在按需装载下会少东西。S10 把它们一并改成读目录，判据是逐字对照。
8. **执行中第一次装载。** 并发由装载锁与整份发布兜住（第 3.6 节），S10 的并发用例守它。
9. **(c) 拖慢测试。** 由读数定默认（第 7.2 节第 1 条）；合并闸门始终测 (b)。

### 7.2 要负责人定的

1. **开发形态默认用不用分组件共享库。** **推荐**：Release 与 profile（合并闸门用的就是它）始终是 (b)；Debug 由 S3、S10 的读数定——四处探针改动的增量构建中位数至少快一倍，且快层墙钟慢不超过 10% 时，Debug 默认 (c)；否则 (c) 只是开关。理由：用户拿到的与闸门测的都是 (b)，(c) 只为改代码时少等；它换来的只有构建时间，就只拿构建时间与测试时间来判。
2. **组件粒度上的几处合并。** **推荐**照第 3.2 节的表：
   - `std::fvm` 与 `std::jit` 一个组件。`fastvm.h` 直接包含 JIT 的分层策略与跳板，`std::jit` 就是开了 JIT 的 `fvm`，同在 `fastvm.cpp` 登记；拆开要先在 `fvm` 里开一个 JIT 挂钩，换来的只是 `run=std::fvm` 的开放部署少带 JIT 约一万行——封闭部署本来不带任何执行器。
   - `std.inspect`：`stats`、`tns`、`gc`、`profile`、`rulesets` 五个遍与 `std::nop` 合成一个。每个不到 400 行、依赖相同（`std.exec`）、只在检查流水线里出现；一个组件的固定成本（表里一行、一份登记表、一个安装入口，(c) 下一个共享库与一次装载）比它们本身还大。
   - 执行器的转储遍（字节码与 JIT 的转储、`std::tfdump`，共 807 行）留在各自执行器的组件里：它们只依赖那个执行器，单列只多出几个组件。
   - `std.macro` 单列，宏求值器并入执行器时随之合并（第 5.2 节）。
   - `x64` 编码器单列为只有头的组件 `std.fvm.x64`：不然 `tiles` 为一个只有头的文件依赖整个 `std.fvm`，用 `tiles` 的部署闭包里就多出 `fvm` 与 JIT。
3. **导出的泛型函数在导出处怎样列实例**（原则 10.6 只说"在导出处列出"，没有写法；S7 要它）。**推荐**：一个标签，贴在导出的泛型函数上，实参是若干个显式实例化的函数，如 `#instances(area::<f32>, area::<f64>)`。理由：实例列表只对封闭部署有意义，由 `std::cpp` 读——它把列出的实例编进程序，实例里调到的算子随之进组件闭包；Python 等宿主现场实例化，不读它——这正是标签的用法（标签是事实，读它的遍决定它起不起作用）；实参是编译期已知的函数，在原则 5.4"编译期的值"的封闭集合里，不用为类型另开一种标签实参。标签名与一次能写几个实参由负责人定。

## 8. 需要随之改的原则句子

只列出，不在本稿里改原则（`docs/design/release/principles.cn.md`）：

1. **10.5"内核是唯一公开的 C++ 接口"一条**："层次单向，由构建强制，越层引用编译不过"。组件方案里依赖沿组件表单向；构建在链接这一级强制（第 3.4 节第 3 条），包含这一级由守卫强制——仓库根仍是包含根，越过组件表的 `#include` 编得过，只是守卫不放行。
2. **同一条的"其余头文件不公开"**：生成的程序还包含门面头 `camel/rt.h`，它在 `std.builtin` 的公开头里，随安装发出去（第 3.9 节）。要么写明"供模块作者用的 C++ 接口只有内核；`std::cpp` 生成的代码另经门面头调内建算子，门面头与 `std::cpp` 同版本发布"，要么规定门面头只转发内核的函数（那样内建算子的执行函数要进内核，与"内核不含具体算子"相抵）。推荐前者。
3. **10.5"运行时库与编译器库"一条整条**：两个库、"运行时库是内核各层与算子的执行部分；编译器库是解析、编译、遍与标准库的编译期部分""命令行工具与 Python 绑定两个都链接""`std::cpp` 生成的程序链接运行时库，程序开放时再链接编译器库""解释器与生成的程序用的是同一个运行时库，热路径上的小函数放在它的公开头文件里内联"，都要按小内核加一组组件重写：宿主装一个全量 `libcamel`、组件第一次用到时装；生成的程序链接内核与它用到的组件；运行时语义只有一份，是同一个内核与同一批组件，热路径的小函数在内核的公开头文件里。
4. **10.5 算子契约第 (7) 条**："算子表在模块加载完成后固定"与零开销一档里"注册接口在模块加载完成后拒绝登记"。按需装载下，一个组件可以在程序的模块都加载完之后才装；固定与拒绝要按组件说：每个组件（模块）装完，它的登记固定，之后对它的登记被拒绝。
5. **10.6 第一条**："生成的程序链接运行时库（10.5），默认静态链接"——改成链接内核与程序用到的组件。
6. **10.6 第二条**："由 `std::cpp` 的一个显式参数打开，链接编译器库"——改成闭包里带上编译器组件。
7. **10.6 第三条**："改图的调用交给编译器库，得到的新函数在运行时库上执行"——改成交给编译器组件，新函数用 `std::run` 指向的执行器组件执行。
8. **10.7**（引了 10.5 的两个库）："Python 绑定链接编译器库（10.5），编译器本来就在进程中"——改成 Python 绑定装全量 `libcamel`，编译器组件第一次用到时装上。
