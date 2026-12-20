# `libcamel` 拆成内核、`std`、`compiler` 三块与模块：设计稿

本稿写给负责人审，审过后按第 5 节的卡交协调者的车道施工。依据是原则 10.5、10.6 与讨论记录（`docs/design-principles-log.cn.md`）里拆分 `libcamel` 的条目；`std::cpp` 本身的设计在 `docs/design/release/backends/cpp.cn.md`（下称 cpp 第 N 节）。行号取自 fsh-dev `ae7b29d477`，第 2.3 节的包含计数与第 3.1 节"内建算子进内核的前提"的行号取自 `57a8ed8c4a`；行数是 `.cpp` 与头文件的 `wc -l` 原始行数，含注释与空行，只用来比大小。与原则 10.5、10.6、10.7 现有文字不一致的句子列在第 8 节。

---

## 1. 为什么

### 1.1 谁用 `libcamel`，各自要什么

今天所有 C++ 都在一个 `libcamel` 里：内核、解析器、编译器、各执行器与 JIT、内建算子、全部的遍。用它的有五方，要的不一样：

- **`std::cpp` 生成的部署程序**：越小越好，只带用到的。封闭的程序（默认）要值、内存、类型对象、故障报告、入口实参，和它调到的算子；它不执行运行时产生的函数，不要执行器，也不要编译器。开放的程序再加 `std::run` 指向的那个执行器和编译器。
- **Python 宿主、`camel` 命令行与各工具**：全要，编译器在进程里（原则 10.7 现场实例化）。它们在意的是启动快、第一次用到某样东西时快。
- **C++ 扩展库（`.cmo`）**：只依赖内核接口（原则 10.5"内核是唯一公开的 C++ 接口"；仓库里的模块还用 `std` 的公开头，第 8 节第 1 条）。依赖面越小，内核以外的改动越不牵连它。
- **GPU**：`tiles` 带 CUDA（NVRTC 编内核、驱动、显存池）。驱动与 NVRTC 由 `tiles/src/cuda_backend.cpp` 在运行时装载，`tiles` 没有 CUDA SDK 也能构建；不用 `tiles` 的部署不该背这一块。
- **开发时的编译速度**：改一个算子，只重编、重链那一小块。今天改 `std/builtin/operators/ops.cpp` 一行要重链整个 `libcamel`（362 个 `.cpp`，Release 开 LTO）。

`std::cpp` 为了让生成的程序不背编译器，另写了一份运行时：`camel/standalone/` 下 23 个头文件、6050 行，有自己的字符串、数组、格式化、整数运算、故障报告与命令行参数；遇到没有翻译的算子，再经一座桥把值逐个拷进 `libcamel` 去调。同一套运行时语义有两份实现，一处语义改动要改两遍（整数细则、浮点除以零都要同时改 `std/builtin/operators/ops.cpp` 与 `standalone/num.h`），一致性只能靠 174 个对照程序逐字节比出来。

Camel 主打静态类型，类型主要参与编译期构图，运行时不靠类型信息构图。这是拆得开的前提：类型推断、重载、实例化、类型函数都是"建什么图"的问题，属于编译器；运行时只把类型当数据用（值的布局、打印、多态算子按实参类型选实现、第三方算子返回值的核对）。

### 1.2 只切成运行时库与编译器库两个库为什么不够

沿"执行一张定好的程序"与"产出或改写程序"切成两个库（运行时库是内核各层与算子的执行部分，编译器库是解析、编译、遍与标准库的编译期部分），能让部署不带编译器、能删掉 `standalone`，但对上面五方有四处不够：

1. **部署仍带全部执行器与算子库。** 运行时库是内核加全部执行器（`nvm`、`fvm` 与 JIT、`prl`、`macro`）加全部内建算子，约 18 万行；动态链接的部署整个带着它。
2. **一个安装入口登记全部，静态链接丢不掉。** 静态链接只取被引用的对象文件，本来能让封闭程序只带用到的部分；可登记必须显式（第 3.6 节），运行时库的安装入口要登记它的全部执行器工厂、调度遍与内建模块，于是引用了它们，链接器只好全部取进来。封闭程序用不着任何执行器，却背着 `fvm`、JIT 与 `prl`。
3. **CUDA 依赖无处放。** 设备放置进了核心（`#on`），设备的选择在执行一侧（`std/exec/devices.cpp`），GPU 的执行在 `tiles`。两个库把每个模块拆成执行部分与编译期部分、分进两个库，`tiles` 的 CUDA 属于执行部分，就进了运行时库，不用 `tiles` 的部署也背着它。
4. **改一个算子仍重链整个运行时库。** 开发时的单位还是 18 万行。

### 1.3 为什么是三块加模块

- **内核**：每个进程、每个部署程序都有的那一份——值、类型、图的存储与编辑、事实、故障、模块装载、遍的驱动、剖析器、编译器服务的接口，加上内建算子（语言的原语，作为内核里单独的一块，与内核的机制分开放，第 3.1 节）。
- **`std`**：标准库的核心，一块——全部执行器与它们的共用件、标准的检查打印遍与转译导出遍（第 3.2 节）。
- **`compiler`**：解析与编译，单独一块。进程里有没有它，正是封闭与开放的分界：封闭的程序不链接它；宿主第一次用到时才装；没有它时一律是"这个进程里没有编译器"那一条诊断。
- **模块**：`tensor`、`nn`、`onnx`、`tiles` 这类领域库性质上就是普通模块，各自带着执行部分与编译期部分，走现有的 `.cmo` 机制，`import` 时才装（第 3.3 节）。

第 1.2 节的四处逐条落下：第 1、2 条，封闭的程序静态链接，不调内建算子与 `std` 的安装入口，链接器只取生成的代码调到的对象（第 4.1 节）；第 3 条，CUDA 在 `tiles` 这个模块里，不导入 `tiles` 的程序不带它；第 4 条，开发形态 (c) 里改执行器或遍只重链 `std`（约 6.8 万行），改内建算子重链内核（约 15 万行，第 7.2 节第 1 条）。

**内建算子为什么在内核。** 原则 10.5 说内核是唯一公开的 C++ 接口；生成的代码要包含门面头 `camel/rt.h` 去调内建算子，内建算子若在 `std` 里，门面头就成了第二个公开接口。内建算子是语言的原语，模块也常用，放在内核里，模块不必为几个原语依赖整个 `std`。封闭部署照样静态链接，只带被调用的那几个算子的对象。前提是内建算子不引用 `std`：它今天引用的执行器共用件逐个切开（第 3.1 节）。

**`std` 为什么取粗粒度。** 封闭部署变小不靠组件粒度，靠静态链接只取被调用的对象：生成的代码直接调内核里内建算子的函数，封闭的程序不装 `std`，只在它导入的模块引用了 `std` 的对象时链进那几个，不导入模块的程序一个 `std` 对象也不带。把 `std` 再切细，换来的只是开放部署少带几个执行器（`fvm` 连 JIT 约 1.8 万行、`prl` 约 6 千行），而开放部署本来就带着约 8.9 万行的编译器。细粒度的代价是块表的行、生成的登记表、安装入口、开发形态的共享库与 Windows 的导出表都成倍增加：细分要十几份，三块只要三份。

### 1.4 要做到的

- **部署出去的程序只带用到的。** 封闭的程序是内核里被生成的代码调到的对象、它用到的模块与模块引到的 `std` 对象；开放的程序再加 `compiler`，并装上整个 `std`（全部执行器与遍）。`std::cpp` 从程序的图算出要链接的模块与是否开放，报告里写明每一项为什么在。
- **运行时语义只有一份。** 解释器与生成的程序用同一个内核、同一批内建算子；热路径上的小函数放在内核的公开头文件里内联，`standalone` 删掉（原则 10.5）。
- **宿主照旧，装载按需。** Python 与命令行照旧链接一个 `libcamel`，启动时装内核与 `std`；`compiler` 第一次用到时才装；模块在 `import` 时装，与今天相同。启动与装载的成本用读数判（第 6 节），部署与宿主不许比今天慢。
- **依赖只在一处写。** 三块的目录与依赖写在 `cmake/components.json`；模块的依赖写在模块自己的 `add_camel_module` 里（`LINK_MODULES`）。构建、守卫、源根表、登记表生成器都读这两处。

## 2. 今天的样子

### 2.1 一个库装着一切

- `CMakeLists.txt:108-109`：`camel_layout_add_blocks()` 给 `cmake/layout-blocks.cmake` 的每个块建一个 OBJECT 库，`add_library(libcamel SHARED ${CAMEL_LAYOUT_ALL_OBJECTS})` 把它们链成一个共享库，362 个 `.cpp`。Release 开 LTO（`CMakeLists.txt:193`），Linux 加 `-Bsymbolic-functions`（`:243`），库内调用在链接时绑定。
- 块与行数：内核六块（`kernel_utils`、`kernel_core`、`kernel_ops`、`kernel_facts`、`kernel_graph`、`kernel_runtime`）134,727；`parse` 18,046；`compile` 70,919；`lib_std`（`src/stdlib/std` 下 17 个目录）80,595；`tools` 块里的剖析器 2,881 与 `camel-cli` 的代码生成器 1,714。标准库的 33 个模块各是一个 `.cmo`，不在 `libcamel` 里；模块之间的依赖写在各模块 `CMakeLists.txt` 的 `LINK_MODULES` 里。
- 谁链接它：全部工具、`.cmo`、测试模块 `test.cmo`、Python 绑定。`std::cpp` 生成的程序大多不链接它；经桥的程序链接整个 `libcamel`，今天只有一个（`test/tools/cppexec/bridged.txt` 里的 `re:test`）。
- Windows 上的导出表每次链接前生成：取各依赖目标对象文件里未定义的符号与 `libcamel` 定义的符号的交集（`CMakeLists.txt:155-172`、`:455-490`，`cmake/generate_libcamel_exports.mjs`）；生成不了的手写在 `cmake/libcamel_exports_manual.def`，其中一条是桥的 `camel::standalone::bridge::call`。工具在 Windows 上延迟装载 `libcamel.dll`（`src/tools/libcamel_tool.cmake:56`）。
- 登记靠静态对象在库装载时构造：遍内核表与它的查找（`src/kernel/execute/executor.cpp:83,336`）；源码模块装载器（`src/compile/src/module_source.cpp:118`）；遍声明读取器（`src/parse/src/pass_declarations.cpp:260`）；图调用槽（`src/stdlib/std/nvm/nodevm.cpp:1191`）；内建模块工厂（`src/stdlib/std/builtin/modules/factories.cpp:28`）；遍调用算子（`src/stdlib/std/exec/pass_call_operator.cpp:237`）；两个事实种类（`src/kernel/facts/facts.cpp:1791`、`src/kernel/facts/control_regions.cpp:190`）。
- 构建不强制层次：`CAMEL_LAYOUT_TRANSITIONAL` 默认开（`layout-blocks.cmake:22`），每个块拿到全部包含根，仓库根本身也是包含根（`#include "src/stdlib/std/nvm/nodevm.h"` 这样的写法编得过）。守层次的是只报告的脚本 `scripts/check-layer-includes.mjs`，按路径前缀分十层，基线 55（`scripts/guards-baseline.json:9`）。

### 2.2 `standalone` 是什么

- 转译器在生成的翻译单元开头写 `#include "camel/standalone/runtime.h"`，用到桥时再加 `bridge.h`（`src/stdlib/std/cpp/program_emitter.cpp`）。
- `src/stdlib/std/cpp/include/camel/standalone/` 的 23 个头全是内联、`constexpr` 与模板。除核心算子外，转译器还自己翻译了 `math`、`tensor`、`array`、`str`、`random`、`bytes`、`time`、`process`、`env` 这些模块的算子（`src/stdlib/std/cpp/operator_rules.cpp`）。每个头在内核、`std` 或某个模块里都有对应物，第 4.4 节逐个列出。
- 桥（`src/stdlib/std/cpp/standalone_bridge.cpp`）第一次调用时 `Context::create`、`importModule`，取执行器缓存起来；每次调用把值逐个元素转成运行时的槽，结果再拷出来。`importModule` 找到 `.cmo` 后会把旁边的 `.cml` 当声明模块读进来（`src/kernel/core/context/context.cpp:1083-1110`），这一步要编译器。
- 反过来被运行时一侧引用：`math` 模块的 `intAbs` 取自 `standalone/num.h`（`src/stdlib/math/operators.cpp`）；8 个 `camel/utils/*.h` 为两边共用而只依赖标准库。

### 2.3 今天跨块的引用

按第 3 节的划分读今天的源码（`#include` 解析到的文件归内核、`std`、`compiler`、哪个模块或哪个使用方），与划分不符的边逐类：

| 种类 | 个数 | 位置 | 处理 |
|---|---|---|---|
| 内核头文件里出现编译器的类型名 | 0 个头 | `camel/core/context/context.h:158,547`（语义记录器是不透明的 `void *`）；`camel/core/module/module.h:75`（模块的图载荷是 `shared_ptr<void>`）；`camel/runtime/graph.h` 不再前置声明 `compile::gir` | S1 改成不透明（已成立） |
| 内建算子与 `std` 包含工具目录下的剖析器 | 9 条，3 个文件 | 内建算子的 `modules/profiler.cpp`（4）、`operators/profiler.cpp`（3），`std/fvm/gotovm.cpp`（2） | S1 剖析器进内核（已成立） |
| 内建算子包含 `std` 的头 | 4 条，4 个文件 | `builtin/executors/builtin.cpp:8`、`builtin/operators/tagged.cpp:24`（`fault_isolation.h`）；`builtin/operators/struct.cpp:17`（`graph_runtime_support.h`）；`builtin/executors/std_pass_call.cpp:9`（`pass_call.h`） | S1 逐个切开（第 3.1 节） |
| `std` 与 `tiles` 包含模块 `transforms` 的 `node_operator.h` | 8（`std` 2，`tiles` 6） | `std/cxx/opt/generic/generic.cpp:42`、`std/cml/cml.cpp:48`、`tiles/src/` 下 6 个文件；这个头 40 行，只包含内核的头 | S1 挪进内核 |
| `compiler` 包含 `std` 的 `fault_isolation.h` | 5 | `src/compile` 下 5 个文件 | S1 `fault_isolation` 整份回内核（即排期第 2 周"`fault_isolation.h` 回内核"一项；内建算子进内核也要它先回） |
| 模块包含 `std` 的非公开头 | 11 条，11 个文件 | `math/operators.cpp` → `standalone/num.h`（取 `intAbs`）；`tiles/src/host_jit.cpp:13` → JIT 的 `x64_encoder.h`（2,410 行，只有头，不包含仓库里别的头）；`graph/txn.cpp` 与测试模块 5 个文件 → `std/cxx/opt/generic/rewrite.h`；`jit/src/module.cpp:26` → `std/fvm/fastvm.h`（取 `fastVmRunningPass()` 与 `FastVMSchedPass::invoke`）；`rewrite/fact.cpp:56`、`rewrite/module.cpp:65` → `std/nvm/nodevm.h`（直接建参考执行器 `NodeVMSchedPass`） | S1 归位，`rewrite` 两条除外：它们按基线计，随规则引擎那条线改经内核"调用一个函数"的接口（第 5.2 节） |
| 模块包含内核的非公开头 | 65 条 | 图的四个读视图 `graph/graph_view.h`（41）、`gc_graph_view.h`（9）、`callee_graph_of.h`（6）、`draft_view.h`（3），来自 `transforms`、`tiles`、`graph`、`onnx`、`autodiff`、`rewrite` 与测试模块；另 5 条只在测试模块（`runtime/graph_build.h`、`graph/node_kind_table.h`、`graph/consistency.h`、`execute/camel_pass.h`）；`debug/operators.cpp:15` → 内建算子的 `operators/io.h` | S1 四个读视图挪进内核的公开头，`io.h` 进内建算子的公开头；测试模块那 5 条合法（第 3.3 节） |
| 模块包含 `compiler` 的头 | 15 条，10 个文件 | `rewrite/module.cpp:28`（`rule_templates.h`）；`transforms` 6 条（`jvp.cpp`、`module.cpp`、`rule_expand.h`、`vmap.cpp`）；测试模块 8 条（7 条 `compile`、1 条 `parse`） | 测试模块的 8 条合法；其余 7 条按基线计，改走编译器服务随规则引擎与变换两条线做（第 5.2 节） |
| 模块之间的包含没有写进 `LINK_MODULES` | 9 条 | `tiles` → `transforms` 6 条（`node_operator.h`）；`autodiff/pullback.cpp` → `transforms/reverse_loop.h`；`pyplot/module.cpp` → `python/embed.h`；`rewrite/module.cpp` → `verify/translate.h`（`src/stdlib/verify` 不是模块，它的源文件由 `rewrite` 的 `CMakeLists.txt` 编进 `rewrite`） | S1：第一类随 `node_operator.h` 进内核消失；`autodiff`、`pyplot` 补 `LINK_MODULES`；`verify` 挪进 `rewrite` 的目录 |
| 使用方直接用 `std` 的内部 | 1 | Python 绑定 `src/bindings/python/module.cpp:73,889` 直接建 `NodeVMSchedPass` | 与原则 10.7"用 `std::run` 指向的执行器"不符，记为缺陷 |
| 链接层：内核的机制调用只在 `std` 或 `compiler` 里定义的函数 | 0 | 图调用槽在 `src/kernel/execute/graph_caller.cpp:29,31`，执行计划的存放在 `src/kernel/runtime/exec_plan_store.cpp:47,53` | S0；S3 的链接检查守住 0。内建算子对 `std` 函数的调用随上面那 4 条一起切（第 3.1 节） |
| 经登记接口调编译器（方向合法） | 6 条路径 | 把入口模块编码成程序 `context.cpp:1150-1152`；`.cmo` 旁的 `.cml` 声明 `context.cpp:1083-1110`；前奏的声明 `context.cpp:850-880`；库的定义图 `src/kernel/runtime/definitions.cpp:353-354,416-432`；遍声明 `src/kernel/execute/pass_declarations.cpp:155-167`；Camel 写的遍 `src/kernel/execute/camel_pass*.cpp` | S2 合成一个编译器服务 |

其余跨块的包含都合法：内核的机制对 `std`、`compiler` 与模块的包含是 0（内建算子的 4 条见上表）；`std` 对 `compiler` 的包含是 0；`std` 包含内建算子的头（`std/cpp/operator_rules.cpp` 包含 `builtin/operators/struct.h`）是 `std` 引内核，方向合法；模块对 `std` 公开头的 28 条（19 个文件，`onnx`、`tiles`、`rewrite`（含它编进来的 `verify`）、`tensor`、`autodiff`、`graph` 与测试模块）与模块之间写进了 `LINK_MODULES` 的 76 条合法。真正要改的是上表前六行与"内核的非公开头""`LINK_MODULES`"两行，都是挪头文件、改包含一类的小改动；经登记接口的六条路径是编译期的活，只在有编译器的进程里走得到，封闭的程序里没有调用方。

## 3. 三块与模块

### 3.1 内核

内核是每个进程、每个部署程序都有的那一份，只含：

- 值与内存（`core/rtdata`、`core/data`、`core/mm`、`core/array`）；
- 类型对象与驻留表（`core/type`）；
- 算子记录（`kernel/ops`、`core/operator_*`）；
- 图的存储、编辑会话、提交检查与规则索引（`kernel/graph`、`runtime/graph*`、`runtime/draft*`、`core/rule_index.cpp`）；
- 事实（`kernel/facts`、`runtime/*facts*`、执行计划的存放 `runtime/exec_plan_store.cpp`）；
- 故障与诊断（`core/error`、`kernel/diagnostics`）；
- 模块装载（`core/module`、`core/context`、`kernel/abi`），含"登记一个静态链进来的模块"的入口（第 4.1 节）；
- 遍的驱动、调用一个函数、限额、执行观察钩子、入口实参（`kernel/execute`）；
- 剖析器（`kernel/profile`，S1 把 `src/tools/profiler/*` 并进来）；
- 编译器服务的接口与编译器的提供者（只有接口，实现在 `compiler`，第 3.5、3.7 节）；
- 内建算子（`src/kernel/builtin`，S1 从 `src/stdlib/std/builtin` 挪来，约 1.2 万行）：核心算子、`array` 的原生算子、前奏与调试构建的 `profiler` 内建模块。它的公开头里有门面头 `camel/rt.h` 与生成的代码、模块要调的算子声明。

按块：`cmake/layout-blocks.cmake` 的内核六块全部，加 S1 并进来的剖析器、`node_operator.h`、`fault_isolation` 与内建算子，约 15 万行。公开头是 `src/kernel` 下的各处 `include/`（`src/kernel/include`、`ops/include`、`graph/include`、`facts/include`、`builtin/include`），模块只包含它们。

内核不含执行计划的计算、帧、循环驱动、调用算子、设备的选择（它们在 `std/exec`），不含执行器与遍，不含解析与编译；它含的具体算子只有内建算子，而且只在内建算子那一块里。内核按名字调 Camel 函数，经登记进来的函数用 `std` 与 `compiler`，不认识它们（核心抽象第 9 节"依赖反转"）。

内核内部的分层（基础工具 → 核心 → 算子记录 → 图 → 事实 → 其余的机制 → 内建算子）写在块表内核那一行的 `layers` 里，每层只依赖下面的层，守卫用同一条规则查（第 3.4 节）。内建算子在最上面，只放算子的实现，机制的各层不包含它（今天内核对 `src/stdlib/std` 的包含是 0，这一条现成就满足）。机制的六层取今天 `check-layer-includes.mjs` 的 `LAYERS` 前缀，内核内部的违例计数前后接得上。七层总是一起链接，对外是一个内核。内核内部今天有向上的边（值层引图存储：`core/rtdata/{func,conv}.cpp`、`core/data/composite/func.cpp`、`core/error/runtime.cpp` 包含 `camel/runtime/graph.h`，而图存储又引值层），所以它是一个产物，不分开装；这些边按排期第 2 周的"分层与头文件"去掉。

**内建算子进内核的前提：切断它对 `std` 的引用。** 按包含的解析与对 `std`、`src/tools/profiler` 里定义的函数的调用逐个查，内建算子（今天的 `src/stdlib/std/builtin`）在内核之外的引用只有下面四处。S1 逐个切开，切完内核不依赖 `std`：

1. **`fault_isolation.h`**：`executors/builtin.cpp:8` 包含它，只用两个常量（`:855` 的 `kFaultIsolationUri`、`:862` 的 `kAttemptTransformUri`）；`operators/tagged.cpp:24` 包含它，用四个常量（`:289-302`），并调 `resolveAttemptTransformType`（`:295`）与 `resolveFaultIsolationType`（`:307`），两者定义在 `std/exec/fault_isolation.cpp:71,32`。**切法**：`fault_isolation.h` 与 `fault_isolation.cpp`（共 192 行，只包含内核的头）整份挪进内核的 `execute`。它们是"尝试"与"隔离"两个标记的类型规则与故障转错误值，不是执行器的东西；`compiler` 包含它的 5 条随之变成引内核，各执行器（`nvm`、`fvm`、`prl`、`macro`）调 `wrapIsolatedResult`、`isolatedFaultToError` 也是引内核。
2. **`graph_runtime_support.h`**：`operators/struct.cpp:17` 包含它，只调 `writeRuntimeFillSlots`（`:1647`），定义在 `std/exec/graph_runtime_support.cpp:1279-1336`。**切法**：这个函数按类型把值写进元组、数组、结构体与闭包的槽，是值层的操作，挪进内核的 `core/rtdata`，声明进内核的公开头；`std` 里另外五处调用（`std/cxx/opt/generic/generic.cpp:1449`、`std/exec/shaped_operators.cpp:137`、`std/fvm/gotovm.cpp:210`、`std/fvm/jit/runtime/trampoline.cpp:597,869`）改包含内核的头。`graph_runtime_support` 的其余部分（执行计划、帧、分支选择，约 1,560 行）留在 `std/exec`。
3. **`pass_call.h`**：`executors/std_pass_call.cpp:9` 包含它，十个算子都调 `applyPassToFunctionValue`（`:19-52`），定义在 `std/exec/pass_call_operator.cpp:132`；`modules/globals.cpp:6` 包含 `std_pass_call.h`，`:2242-2243` 用它登记 `std` 协议的执行器。**切法**：这一份不是语言的原语，是 `std` 协议上"把 `std` 的遍当函数调"的算子表，点名了 `std:cxx::cse`、`std:opt`、`std:nvm`、`std:macro` 等 `std` 的遍；它进内核，内核就点名了 `std` 的遍（第 3.5 节第 1 条不许）。所以 `std_pass_call.{h,cpp}`（133 行）不随内建算子进内核，挪进 `std/exec`，与 `pass_call_operator.cpp` 同处；`globals.cpp` 删去那两行与那条包含。`std` 协议执行器的登记归 `std` 自己：终点是 `camel_install_std`（第 3.6 节，S2 建）；S1 时它还不存在，登记先并进 `std` 里装运行时已经调用的那条登记（`installPassCallOperator`，`pass_call_operator.cpp`），与图调用槽、遍调用算子同一时刻无条件登记。内核安装对 `std` 的三条调用边（`install.cpp` 调 `installGraphCaller` 等）S1 不动，S2 随 `camel_install_std` 一起改由宿主入口调用，内核到 `std` 的调用边才清零；不为让计数先降而把登记挪到 `globals` 的 `load()`，那会让不装 `globals` 的宿主少了登记。
4. **剖析器**：`modules/profiler.cpp:11-14`、`operators/profiler.cpp:12,15,16` 包含 `src/tools/profiler` 的头，调它的跟踪函数。**切法**：S1 把剖析器并进内核（`kernel/profile`），这 7 条成了内核内部的包含。

此外没有别的引用：内建算子不包含 `std` 的其他头，不调用 `std` 或剖析器里定义的其他函数，不引用它们的全局数据。没有切不断的。链接这一级由 S3 的链接检查读对象确认：内核的对象的未定义符号只由内核定义（第 3.4 节第 5 条）。

### 3.2 `std` 与 `compiler`

| 块 | 目录 | 依赖 | 行数 | 含 |
|---|---|---|---|---|
| `std` | `src/stdlib/std`（今天的 `lib_std` 块去掉内建算子） | 内核 | 约 6.8 万 | 标准库的核心，见下 |
| `compiler` | `src/parse`、`src/compile`（今天的 `parse`、`compile` 两块） | 内核 | 88,965 | 解析、建图、类型检查；编译器服务的实现 |

`std` 按目录（行数，S1 之后）：

- **执行器与共用件**：`exec`（约 7,000，执行计划的计算、帧、循环驱动、调用算子、设备的选择、遍调用算子与 `std` 协议上的遍调用）、`nvm`（1,326，`std::nvm`，参考执行器，登记图调用槽）、`fvm`（17,682，`std::fvm`、`std::jit`、字节码与 JIT 的转储、x86-64 编码器 2,410）、`prl`（6,238，`std::prl`、`std::tfdump`）、`macro`（2,090，`std::macro`）、`nop`（`std::nop`）。
- **检查与打印的遍**：`stats`、`tns`、`gc`、`profile`、`rulesets`（`std::stats`、`std::topo_node_seq`、`std::gc::*`、`std::profile`、`std::rulesets`；与 `nop` 合计 1,433）。
- **转译与导出的遍**：`gir`（3,678，`std::gir`、`std::rgir`、`std::agir`、`std::argir`、`std::jgir`、`std::gir_regions` 等）、`cml`（5,528，`std::cml`）、`cpp`（13,985，`std::cpp` 及其两个变体，含 `standalone` 头 6,050 与桥）、`cxx`（9,111，`std::opt` 与 `std::cxx::*` 优化遍）。
- **测试用的 `std::` 遍**：`selftest`（293）。

`std` 的公开头是它各目录下的 `include/`：`exec`、`cxx/opt`、`gir`、`gir/dot`、`gir/json`、`macro`、`cml` 七处，S1 加 `fvm` 一处（`cpp/include` 里是 `standalone` 头，不算公开头，S8 删去）。模块可以包含它们（第 3.3 节）；其余的头是 `std` 内部的。

从表上读出的三件事：

- **`std` 不依赖 `compiler`**：今天的包含就是 0，S3 起由守卫锁住。封闭部署只链接内核、模块与模块引到的 `std` 对象，所以不带编译器。
- **`compiler` 只依赖内核**：编译期只有源码到图，不执行任何东西。它要查的前奏与内建算子的签名都是内核里内建算子的登记，`camel_install_compiler` 先装它们（第 3.6 节），不要 `std`。今天的例外是 `fault_isolation.h` 那 5 条，S1 让它回内核（第 2.3 节）。
- **`std` 内部谁依赖谁**（`prl` 依赖 `fvm`，各执行器依赖 `exec`）不进块表，守卫不查；它们在一块里一起链接、一起安装。

### 3.3 模块

`tensor`、`nn`、`onnx`、`tiles` 这类领域库是普通模块，`tiles` 性质上近于第三方库。本设计不划分模块，只定它们怎样接入：

- **一个模块是一个单位。** 一个模块 = `.cml` + `.cmo`（原则 10.4），它的执行部分与编译期部分（遍、导出）在一起，不按块拆；它对外部库的依赖（`tiles` 的 CUDA、`python` 的 libpython）是它自己的事。仓库里有 33 个，含测试模块 `test`（`test/passes/test`）与探针 `dup_probe`。
- **依赖内核接口。** 模块只包含内核的公开头（第 3.1 节）、`std` 的公开头（第 3.2 节）与它在 `LINK_MODULES` 里写明的模块的头，不包含 `compiler`。`test/passes/` 下的测试模块只在测试里用、不随安装发出，查的正是内部，所以另可包含内核与 `std` 的任何头和 `compiler`。
- **依赖写在模块自己那里**，即 `add_camel_module` 的 `LINK_MODULES`，不进块表。理由：模块性质上与第三方库一样，第三方模块改不了 Camel 的块表，仓库内外同一种写法；依赖与模块的源文件列表在同一个文件里，加一个包含的人顺手加一行；构建今天就读它（`cmake/camel_module.cmake:31-34` 记进 `CAMEL_MODULE_LINKS`，配置时与选中的模块集核对）。守卫按 `cmake_parse_arguments` 的同一组关键字（`cmake/camel_module.cmake:18`）读每个模块的 `add_camel_module`；读不出来的写法（如依赖放在变量里）守卫失败。
- **在 `import` 时装载**，路径照旧：`Context::importModule` 找到 `.cmo`，核对 ABI 版本，调 `camel_module_create` 建模块，模块的 `load()` 登记。
- **各自的登记表**：仓库里的模块用与三块同一套登记宏与生成器（第 3.6 节），生成的登记表由模块的 `load()` 逐条调。每个模块有一个带名字的入口 `camel_module_create_<模块名>`（C 链接）建模块；`.cmo` 导出的 `camel_module_create` 转调它，静态链接时生成的 `main` 把它交给内核（第 4.1 节）。第三方模块照旧在 `load()` 里自己登记。
- **两种产物**：`.cmo`（宿主）与静态库（封闭部署），同一批对象（第 3.10 节）。

### 3.4 块表是唯一的事实

**格式**：`cmake/components.json`。

```json
{
  "format": 1,
  "components": [
    {
      "name": "kernel",
      "dirs": ["src/kernel"],
      "deps": [],
      "public": ["src/kernel/include", "src/kernel/ops/include", "src/kernel/graph/include", "src/kernel/facts/include", "src/kernel/builtin/include"],
      "layers": [
        { "name": "utils", "dirs": ["src/kernel/utils", "src/kernel/include/camel/utils"] },
        { "name": "core", "dirs": ["src/kernel/core", "src/kernel/abi", "src/kernel/diagnostics", "src/kernel/include/camel/core"] },
        { "name": "ops", "dirs": ["src/kernel/ops"] },
        { "name": "graph", "dirs": ["src/kernel/graph"] },
        { "name": "facts", "dirs": ["src/kernel/facts"] },
        { "name": "rest", "dirs": ["src/kernel"] },
        { "name": "builtin", "dirs": ["src/kernel/builtin"] }
      ]
    },
    {
      "name": "std",
      "dirs": ["src/stdlib/std"],
      "deps": ["kernel"],
      "public": ["src/stdlib/std/exec/include", "src/stdlib/std/fvm/include", "src/stdlib/std/cxx/opt/include", "src/stdlib/std/gir/include", "src/stdlib/std/gir/dot/include", "src/stdlib/std/gir/json/include", "src/stdlib/std/macro/include", "src/stdlib/std/cml/include"]
    },
    { "name": "compiler", "dirs": ["src/parse", "src/compile"], "deps": ["kernel"] }
  ],
  "modules": { "roots": ["src/stdlib", "test/passes"], "test": ["test/passes"] },
  "consumers": [
    { "name": "python", "dirs": ["src/bindings/python"], "uses": ["kernel", "std", "compiler"] },
    { "name": "camel-debugger", "dirs": ["src/tools/debugger"], "uses": ["kernel", "std", "compiler", "rewrite"] }
  ]
}
```

- `components`：恰好三行。`dirs` 是仓库相对目录，一个文件归目录前缀最长的那一行或那个模块。`deps` 是代码上的依赖——包含它的头、调用它的函数。`public` 是模块可以包含的头的根。
- `layers`：只在内核那一行，写内核内部的分层（第 3.1 节），从下往上排；目录前缀最长者胜，`rest` 收机制里其余的目录，`builtin` 是内建算子，在最上层。
- `modules`：模块所在的根；一个模块是根下一个有 `add_camel_module` 的目录（`src/stdlib/std` 是 `std` 那一行，不是模块）。`test` 列出测试模块的根。模块的依赖不在这里，在各自的 `LINK_MODULES`（第 3.3 节）。
- `consumers`：可执行程序与绑定，`uses` 写它们直接用到的块与模块。

一块或一个模块回答哪些键（遍的 URI、执行器协议、内建模块名）不写在表里：它们由登记宏声明，由生成器收进各自的登记表（第 3.6 节），只有那一处。

**谁读它**：

- CMake：`cmake/components.cmake`（S3）用 `string(JSON …)` 读（最低版本 3.25 已够），每块建目标（第 3.10 节）；`add_camel_module` 照旧读 `LINK_MODULES`。
- 守卫：`scripts/check-layer-includes.mjs` 按下面的判法查，它的 `LAYERS` 前缀表删去。
- `scripts/lib/source-roots.mjs`：`SOURCE_ROOTS` 由表生成，`part` 取内核、`std`、`compiler`、模块、测试、使用方，`PARTS` 照旧供 `code-size.mjs` 等分栏。
- 登记表生成器 `scripts/gen-registrations.mjs`（S2）：按表与模块的根知道一个源文件属于哪块或哪个模块。
- 导出表生成器（S3）：按表知道谁依赖谁。

**守卫的判法**：

1. **覆盖**：`src/` 与 `test/passes/` 下每个有 C++ 源文件的目录恰好归一块、一个模块或一个使用方；新加的目录哪里都不归，守卫失败。
2. **表与声明自身**：三行名字唯一，依赖指向表里的行，不成环；`LINK_MODULES` 指向存在的模块，不成环。
3. **包含**，按三层的方向：每条解析到仓库文件的 `#include "…"`——
   - 内核的文件只包含内核；内核内部按 `layers` 只包含同层或下层。
   - `std` 的文件只包含 `std` 与内核。
   - `compiler` 的文件只包含 `compiler` 与内核。
   - 模块的文件只包含它自己、内核的公开头、`std` 的公开头、它 `LINK_MODULES` 闭包里的模块；测试模块另可包含内核与 `std` 的任何头和 `compiler`。
   - 使用方只包含 `uses` 的闭包。

   系统与第三方的头不管。违例按"A -> B：几条、几个文件"列出。
4. **名字**：内核与 `std` 的文件里（注释之外）出现 `camel::compile`、`camel::parse` 算违例。
5. **链接**（`--link`，读构建出的对象）：用 `llvm-nm` 读每块对象文件的未定义符号，必须由它依赖闭包里的块、系统库或第三方库定义；内核的只能由内核定义。模块的静态库同样查，来源按第 3 条。导出表生成器读的是同一份符号表。
6. **键**（S2 之后）：`std:` 开头的键（遍的 URI、执行器协议）只由 `std` 登记。模块之间的重复登记照旧由运行时的诊断报（`test/plans/feat/modules/dup_protocol.plan.toml`）。

**门槛**：第 1、2、4、6 条，第 5 条里三块的部分，第 3 条里从内核出去的边与 `std` 到 `compiler`、到模块的边，从 S3 起是硬门槛。其余的边按基线计（`scripts/guards-baseline.json`）：内核内部的 50 条、模块到 `compiler` 的 7 条（包含与链接同一份名单）、`rewrite` 到 `std` 非公开头的 2 条；`compiler` 到 `std` 的 5 条与内建算子到 `std` 的 4 条在 S1 归零，到 S3 已是硬门槛。排期第 3 周"分层守护改硬门槛"时第一类变硬；后两类随规则引擎与变换两条线归零，归零即变硬。最后一行 `guard-count` 照旧，`scripts/guards.mjs` 照旧比基线。

### 3.5 边界规则

1. **内核不包含、不命名、不调用 `std`、`compiler` 与任何模块。** 内核要它们做的事只经它们登记进来的函数（执行器工厂、图调用槽、编译器服务等）与宿主交给它的编译器提供者（第 3.7 节）。
2. **`std` 与模块不依赖 `compiler`。** 测试模块除外；`transforms`、`rewrite` 的 7 条按基线计（第 3.4 节）。
3. **依赖只沿块表与 `LINK_MODULES`**：包含由守卫查；链接由第 3.4 节第 5 条与形态 (c) 查（每块的共享库只链接表里的依赖，Linux 加 `-Wl,--no-undefined`，Windows 的 DLL 本来要求符号全部解析）。仓库根作包含根（`#include "src/stdlib/…"`）去掉之前，包含这一级的强制靠守卫，不靠包含路径。
4. **运行时需要编译器时只经编译器服务**：内核定一个编译器服务接口，`compiler` 的安装入口登记它；第 2.3 节那六条路径都经它。服务不在时，内核向宿主交给它的提供者要 `compiler`（第 3.7 节）；没有提供者，一律给同一条诊断"这个进程里没有编译器"，有自己的码、可断言，不是各处各写一个 `GUARD`（如 `context.cpp:1152`、`definitions.cpp:354`）。封闭的程序走不到这些路径：会走到的程序在转译时就被要求打开开放。
5. **登记由显式的安装入口完成**：内核三个、`std` 一个、`compiler` 一个，每个模块一个带名字的入口；没有静态对象登记，也没有一个入口登记全部（第 3.6 节）。

### 3.6 登记：每块与每个模块自己的登记表与安装入口

**为什么**：

- 静态链接只取被引用的对象文件，只靠静态对象登记、没有人引用的文件整个不进来，登记悄悄少了。
- 一个入口登记全部，就引用了全部，静态链接丢不掉任何一个（第 1.2 节第 2 条）。所以入口按"谁要装"分：封闭的程序只调内核部署那一份的入口与它用到的模块的入口，不调内建算子与 `std` 的入口，链接器只取生成的代码调到的内建算子对象。
- 核心抽象第 16 节"登记只在模块加载阶段（单线程），加载完冻结"：一块或一个模块的安装就是它的装载阶段，什么时候登记、登记了什么都确定。

**怎样做**：

- **一种登记一个宏**：遍内核、执行器工厂、内建模块工厂、图调用槽、遍调用算子、事实种类，每个宏写明它的键。`PassKernel` 已是宏（`check-pass-kernel-registrations` 读 0，两张 `.generated.*` 表已入库），第 2.1 节列的其余静态对象也都改成这些宏。
- **编译器服务没有键，因此没有宏也没有表**：一进程只有一份 `publishCompilerService` 交接（`src/compile/src/module_source.cpp:615`、`compiler_service.h:47`），没有"哪一种"可登记，表只会是一行。这一条是**有意的省略**，不是漏做；将来多了第二种服务再按本节补。
- **登记表按块与模块生成并入库**：`scripts/gen-registrations.mjs` 按块表与模块的根，从每块、每个模块的源码里收集宏，生成它的 `registrations.gen.cpp`，放在它目录的根上，照 `core/error/diagnostics/messages` 的先例入库：构建时重新生成并与入库的那份比，不一致就失败。三块与模块用同一个宏、同一个生成器、同一条守卫。
- **安装入口**：C 链接、带名字，所以能静态链在同一个程序里（今天 32 个模块各定义一个同名的 `camel_module_create`，`camel/core/module/dynamic.h:30`，静态链在一起会重名）。入口先装它在代码上依赖的块，再逐条调自己的登记表；重复调用无害，装过的直接返回。
  - **内核三个**：`camel_install_kernel` 只装每个程序都要的（内存、类型的基础、故障出口、入口实参）；`camel_install_builtin` 登记内建算子（`""` 与 `array` 协议的执行器工厂、前奏与调试构建的 `profiler` 内建模块）；`camel_install_kernel_analysis` 装只有分析与编译要的：内核自己定义的全部事实种类（`src/kernel/facts/core_kinds.cpp` 里的每一种；判据是"只有分析与编译读它"，不是数目）。封闭部署只调第一个：生成的代码直接调内建算子的执行函数，用不着它们的登记，链接内核的静态库时也就不会被登记拖进全部内建算子与事实的代码（`src/kernel/facts` 的 `.cpp` 约 2,300 行与它们引到的分析）。
  - **`camel_install_std`**：先装内核的三份，再登记 `std` 的全部（执行器工厂、遍内核、图调用槽、遍调用算子、`std` 协议的执行器）。
  - **`camel_install_compiler`**：先装内核的三份（编译要的前奏与内建算子的签名都在内建算子的登记里），再登记编译器服务；它不要 `std`。
  - **模块**：`camel_module_create_<模块名>`（第 3.3 节），`load()` 调它的登记表。
- **宿主的启动入口** `camel::boot()`：调 `camel_install_kernel`、`camel_install_std`，把 `compiler` 的提供者交给内核（第 3.7 节）。它不在内核里：形态 (b) 在 `libcamel` 的打包部分，形态 (c) 在宿主可执行文件链接的一个小静态库 `camel-boot` 里。命令行与各工具、Python 绑定的初始化、测试工具启动时调它；形态 (a) 由生成的 `main` 直接调要装的入口。宿主没调 `boot()` 就用内核，给一条诊断（"这个进程还没有装内核：宿主先调 `camel::boot()`"），不崩；今天 `userdef.cpp:73` 把空模块交下去、`module.cpp:177` 解引用崩溃。

### 3.7 按需装载：两条路径

按需装的只有两样，各走一条现成的路径。

1. **`compiler`：第一次用到时装。** 内核持有一个编译器的提供者——一个函数，由 `boot()` 或开放程序的 `main` 交给内核：形态 (b) 是调同一映像里的 `camel_install_compiler`；形态 (c) 是先 `dlopen`/`LoadLibrary` 与 `camel-kernel` 同目录的 `camel-compiler` 再调入口；开放的静态程序是调静态链进来的入口。编译器服务被要而不在时，内核在装载锁下调提供者，`compiler` 的登记整份做完才发布，读者看到的是装完的表；装过的直接返回。没有提供者——封闭的程序、不调 `boot()` 的测试宿主——给"这个进程里没有编译器"。要它的是第 2.3 节那六条路径：读源码、`.cmo` 旁的 `.cml` 声明、前奏的声明、库的定义图、遍声明、Camel 写的遍。`camel x.cml` 一启动就用到；`camel-pr` 从不用到；Python 宿主只跑模块缓存里的图（`.cmc` 读回之后）时也用不到。
2. **模块：`import` 时装，路径照旧。** `Context::importModule` 找到 `.cmo`、核对 ABI、建模块、`load()` 登记。静态部署里没有 `.cmo`：模块静态链进可执行文件，`main` 一开始经内核的"登记一个静态链进来的模块"入口登记它们（第 4.1 节），内核在静态形态下拒绝装载 `.cmo`（第 4.3 节）。

`std` 不按需装：宿主启动时 `boot()` 装它（形态 b 里代码早已映射在进程里，装只是登记；形态 c 里宿主直接链接 `camel-std`），开放的程序 `main` 一开始装它，封闭的程序不装它。

**按键找到提供者的地方，落在哪条路径上**：

- **执行器协议**（算子 URI 的 `math:`、`rand:` 等）：`std` 的协议随 `std` 装。模块的协议由模块的 `load()` 登记，程序导入了模块就有，是第 2 条；`ExecutorManager::find` 遇到没登记的协议时导入同名的模块（`src/kernel/execute/executor.cpp:217-230`，全局的 `exit`、`sleep` 由此装上 `process`），也是第 2 条。协议名不等于模块名时（`random` 回答 `rand:`）只能经程序先导入 `random` 得到，与今天相同。静态部署里协议到模块的对应由 `std::cpp` 在转译时取自转译进程里的登记——谁登记了这个协议的执行器——不从名字推（第 4.1 节）。
- **遍的 URI**：`std::` 的遍随 `std` 装。流水线点名 `<模块>::<遍>` 时导入那个模块（`resolvePassWithModule`，`src/kernel/execute/pass.cpp:1100-1111`），是第 2 条；Camel 写的遍要编译，经编译器服务，是第 1 条。
- **内建模块**（前奏 `""`、调试构建的 `profiler`）与 `""`、`array` 两个协议：内建算子的登记，宿主里随 `std` 或 `compiler` 的入口装。
- **图调用槽**、**遍调用算子**、`std` 协议：`std` 的登记，随 `std` 装。
- **事实种类**：内核分析那一份，随 `std` 或 `compiler` 的入口装。
- **设备后端**：在提供它的模块里（CUDA 在 `tiles`），随模块的 `import`。

这几处之外，按键查的表查不到时照旧给"未知的遍""没有这个算子"。

- **枚举**：遍的列表、`camel inspect --facts` 的事实种类表、语言服务器的补全——宿主启动时内核与 `std` 已装好，枚举与今天相同；模块的遍在模块导入后出现，与今天相同；要读 `std.cml` 里遍声明的，经编译器服务。
- **执行中第一次装**：`compiler` 可能在执行中才第一次用到（开放的程序在 `std::prl` 的工作线程里改图），由装载锁与整份发布兜住；执行中第一次导入模块（`exit`、`sleep`）是今天的路径与它的锁（`executor.cpp:220`）。
- `camel empty.cml`（`empty.cml` 是只有一个什么都不做的 `main` 的程序：入口模块必须有 `main`）预期装的是内核、`std`、`compiler` 三样，加前奏导入的模块（若有）；S2 读出实际的清单。

### 3.8 值与类型在运行时的需要

- **类型**：内核有类型对象与驻留表，值带着类型，打印、多态算子按实参类型选实现、第三方算子返回时的类型核对（原则 10.5 契约第 2 条）都用它。类型推断、重载、实例化、类型函数、`when` 条件由 `compiler` 驱动；它们用到的类型运算在内核里，但封闭的程序里没有调用方，静态链接时不进可执行文件。
- **值**：一种类型一种表示，在内核里（原则 10.5、`arrays/` memory 第 3 节、cpp 第 3 节）：堆上的值计数回收、不移动，追踪回收只管图与类型；生成的代码握着值的句柄，不需要登记根、不经安全点。今天内核的值在会移动的分代堆上（`src/kernel/core/mm/gen.cpp` 搬迁年轻代并留转发指针），而 `standalone` 的句柄已经是计数的。把内核的值改成这种表示是"值表示统一"，规模大，是一条单独的线（第 5.2 节）。拆分本身不改值；生成的程序改用内核的堆上值（S6）要等它。
- **算子的执行**：执行器的接口照旧是 `slot_t (*)(ArgsView &with, ArgsView &norm, Context &ctx)`（`camel/core/operator.h:94`），槽里是标量或句柄。生成的代码直接调内核里内建算子的执行函数；模块的算子经内核的模块表按 URI 取到执行器后调用（cpp 第 7 节），值不转换。
- **故障报告**：生成的程序沿用转译时渲染、写进故障位置常量的做法（cpp 第 6 节）——渲染器是内核里的那一份，只是在转译时由编译器进程调用；运行时只填占位、刷新输出、写标准错误、退出，这条退出路径与解释器共用。解释器在运行时用源管理器与 `debugMap` 渲染。

### 3.9 粒度的取舍

- **为什么不更粗**：三块合一就是今天的 `libcamel`，部署要么带编译器，要么另写一份运行时（第 1.2 节、第 2.2 节）。`std` 也不并进内核：内核是模块作者的接口（原则 10.5），越小越稳；执行器与遍不是语言的原语，封闭的程序用不着（核心抽象第 9 节"依赖反转"）；封闭的程序装内核，不装 `std`。
- **为什么内建算子在内核**：第 1.3 节。它在内核里单独一块、在分层的最上面，机制不依赖它；它只放算子的实现，执行它们的执行器在 `std`。
- **为什么 `std` 不更细**：第 1.3 节。比块更细的取舍由静态链接给：生成的代码直接调用的函数（内建算子的执行函数、内核的数值与格式化函数）只链接、不安装（第 4.1 节），链接器按对象文件取，只取被调用的那几个和它们引用的。某个被调到的函数所在的对象文件若引用了用不着的大块代码，就把它挪进自己的 `.cpp`——这是对象文件一级的事，不是块一级的事。块的粒度只决定"装"一次装多少：封闭的程序不装 `std`，开放的程序装整个 `std`。
- **为什么 `compiler` 单独一块**：进程里有没有它正是封闭与开放的分界（原则 10.6），按需装的块也只有它（第 3.7 节）。
- **为什么模块不拆**：模块是导入与发布的单位（原则 10.4），执行部分与编译期部分随它一起。代价是：封闭的程序导入一个模块，`main` 调它的入口，入口引用它的全部登记，模块的遍与它们引到的 `std` 对象也就链进来（导入 `tiles` 的程序带上 `tiles` 的编译期遍与它们用到的 `std/cxx` 改写引擎）。要省是那个模块自己的事（例如把遍放进另一个模块），不在本设计的划分里；S4、S5 的链接读数列出每个模块带进来什么。
- **`std/exec` 不进内核**：执行计划的计算、帧、循环驱动是执行器的共用件，不是内核（讨论记录那一条列的内核没有它）；内建算子不引用它（S1 切开之后），不导入模块的封闭程序不链接它的任何对象。

### 3.10 产物与名字

- **目标**：每块一个 OBJECT 库 `camel_<块>_objects`（位置无关）。同一批对象出三种产物：
  - 静态库（形态 a）：`camel-kernel`、`camel-std`、`camel-compiler`。
  - `libcamel` 共享库（形态 b）：三块的全部对象，与今天同一批。
  - 分块共享库（形态 c，开关 `CAMEL_COMPONENT_SHARED`）：`camel-kernel`；`camel-std`、`camel-compiler` 各自只链接 `camel-kernel`。
  - 模块：`.cmo` 照旧一个模块一个，(b) 链接 `libcamel`，(c) 链接 `camel-kernel` 与 `camel-std`；另出静态库 `camel-module-<模块名>`，供形态 (a)。
- **导出宏**：今天 `camel_layout_block_definitions` 给所有块定义 `CAMEL_DLL_EXPORTS`，`camel/core/global_config.h` 按它决定数据符号导出还是导入。改成按块生成的宏，每块只给自己的对象定义；函数的导出走生成的导出表（第 4.3 节）。
- **安装**：`libcamel` 照旧；三块与各模块的静态库；公开头是内核的各处 `include/`（含门面头）与 `std` 的公开头。今天 `scripts/collect-out.js` 把整个 `src/kernel/include` 与 `standalone` 头拷出去，之后拷这两样。
- **门面头**：生成的代码只包含一个门面头。cpp 第 2 节写的是 `camel/runtime.h`、命名空间 `camel::runtime`，但 `camel::runtime` 是图存储那一层的命名空间（`src/kernel/include/camel/runtime/graph.h` 等），混用会让人以为生成的代码在碰图。门面头叫 `camel/rt.h`、命名空间 `camel::rt`（生成的代码本来就写 `rt::`），放在内建算子的公开头里（`src/kernel/builtin/include/`），是内核的公开头：里面只有转发与 `using`，指向内核与内建算子的函数与类型，不另有实现；它的包含闭包要小，生成的程序每次编译都读它。cpp 第 2 节的示例随之改。

## 4. 三种形态

### 4.1 静态部署：`std::cpp` 的封闭程序（默认）

- **算要链接的**：`std::cpp` 在转译时从程序的最终图（`std::macro` 与按候选分派之后）算：
  1. 每个算子节点的 URI：内建算子只链接；模块的算子取那个模块——协议到模块的对应取自转译进程里的登记（谁登记了这个协议的执行器），不从名字推（`rand:` 是 `random` 登记的）；
  2. 这些模块按各自的 `LINK_MODULES` 取闭包；
  3. 开放的程序（第 4.2 节）再加 `compiler`，并安装 `std`。
- **装与只链接**：
  - **内核与 Context**：每个程序都链接内核并使用内核公开头里的运行时；不导入模块的程序不创建 Context、不安装入口。导入模块的程序在第一次进入运行时（`bridge::runtime()`）调 `camel_install_kernel` 与 `camel_install_builtin`，创建声明 `staticModulesOnly` 的 Context，再登记静态链进来的模块；不调 `camel_install_std`，也不交 compiler 的提供者。
  - **`std`**：封闭的程序不调 `camel_install_std`。不导入模块的程序清单只有 `camel-kernel`，链接器一个 `std` 对象也不取，所以 `std` 粗不让封闭部署变大；导入模块的程序清单另列 `camel-std`，但链接器只取模块引用到的对象（如 `tensor` 用 `exec` 的共用件），这些对象按模块逐个列出；S5 用链接映射核对。
  - **模块**：生成的 `main` 在运行入口前把闭包里每个模块的 `camel_module_create_<模块名>` 工厂交给 `bridge::registerStaticModule`；第一次进入运行时用它们登记模块。模块的算子经内核的模块表按 URI 调（cpp 第 7 节），值不转换。模块整块链进来（第 3.9 节），运行时不读模块文件。
  - **开放的程序**另调 `camel_install_std`（全部执行器与遍进来：运行时产生的函数经执行器按 URI 找算子），并把静态链进来的 `camel_install_compiler` 作为提供者交给内核。
- **链接**：每个程序链接 `camel-kernel`；导入模块的程序另链闭包里各模块的静态库、`camel-std` 与 `fmt`（静态库只按引用取对象），开放时加 `camel-compiler`。封闭的程序没有编译器，不需要 `CAMEL_HOME`，不读 `.cml`，不装载 `.cmo`。部署出去是一个可执行文件；系统的库照常（C++ 运行库；用了 `python` 有 libpython；用了 `tiles` 的，CUDA 驱动与 NVRTC 照旧由 `tiles` 在运行时装载）。
- **启动**：`main` 先把闭包里的模块工厂交给静态登记，再调运行入口 `camel::rt::run`——二进制标准输出、递归上限、大栈线程、按 `camel` 的规则读 `--arg`（与 `src/kernel/execute/entry_args.cpp` 是同一份代码）；导入模块的程序第一次进入运行时装内核与内建算子、建 `staticModulesOnly` 的 Context 并登记模块；开放的程序接着装 `std`、交提供者。
- **链接清单**：每个程序的文件头都写一行机器可读的 `CAMEL_LINK` 清单（静态库名按链接序、要登记的模块、开放与否）；不导入模块的程序清单为 `modules=; libraries=camel-kernel`。报告里逐个模块写它因为哪个节点而在，开放时写为什么开放；`camel-cpp` 照清单链接。
- 这改了 cpp 第 8 节原先"用到模块里的算子时，程序启动时装载这些模块，依次在 `CAMEL_HOME`、可执行文件所在的目录里找"的说法：默认的静态链接把模块链进可执行文件，那句话只在动态链接时成立（第 4.3 节）。依据是原则 10.6"部署出去是一个可执行文件"。

### 4.2 开放

- 由 `std::cpp` 的显式参数打开（建议 `open=true`，在 `std.cml` 里声明）。链接加上 `compiler`，`main` 装 `std`、把 `compiler` 交给内核作提供者（第 4.1 节）；`compiler` 在第一次改图或现场实例化时才装（第 3.7 节）。
- 可能被当作图用的函数在程序里带上它的图——提交后的版本，与模块缓存同一种落盘形状（`graph-model/` storage 第 8 节）——由内核的图解码装回；改图的调用经编译器服务交给 `compiler`；得到的新函数用转译时写进程序的执行器执行（cpp 第 9 节，原则 10.6），这个执行器在 `std` 里。
- 模块形式里，宿主用列表之外的类型调用导出的泛型函数时，由 `compiler` 用程序带着的泛型函数体现场实例化（cpp 第 10 节）。
- `std::cpp` 的报告与文件头写明为什么开放，逐处列出。

### 4.3 全量宿主、开发形态与动态链接

- **(b) 全量宿主**：一个 `libcamel` 共享库打包三块，对象与今天同一批，Release 的 LTO 与 `-Bsymbolic-functions` 照旧。标准库的模块照旧是各自的 `.cmo`（一个模块 = `.cml` + `.cmo`，原则 10.4），`import` 时装载。`camel` 命令行、各工具、Python 绑定照旧链接它，启动调 `camel::boot()`：装内核与 `std`；`compiler` 第一次用到时调它在同一映像里的入口（第 3.7 节）。
- **(c) 开发形态**：构建开关 `CAMEL_COMPONENT_SHARED`。三个共享库：`camel-kernel`；`camel-std` 与 `camel-compiler` 各自只链接 `camel-kernel`。宿主链接 `camel-kernel`、`camel-std` 与 `camel-boot`；`camel-compiler` 在第一次用到时 `dlopen`/`LoadLibrary`。`.cmo` 链接 `camel-kernel` 与 `camel-std`，按基线依赖 `compiler` 的几个模块另链接 `camel-compiler`。改 `std` 只重链 `camel-std`，改编译器只重链 `camel-compiler`。它当不当开发构建的默认由读数定（第 6 节、第 7.2 节第 1 条）。
- **进程里只有一个内核**：(a) 全静态；(b)(c) 里 `std`、`compiler` 与全部 `.cmo` 共用一个内核共享库（`libcamel` 或 `camel-kernel`）。静态链接的程序不装 `.cmo`：`.cmo` 链接的是共享的内核，装进来就有两个内核（两个堆、两张类型表）。静态部署的 Context（创建时声明模块只来自静态登记）拒绝装载 `.cmo`，诊断说明改用动态链接。
- **动态链接的部署**（参数，非默认，建议 `link=dynamic`）：程序链接安装好的 `libcamel`；用到的模块作为 `.cmo` 在启动时装载，依次在 `CAMEL_HOME`、可执行文件所在的目录里找。Windows 上，生成的代码可能调用的内核与内建算子的符号必须在 `libcamel` 的导出表里，而构建时没有生成的程序可扫。办法是一个"导出探针"：从转译器的算子译法表生成一个翻译单元，引用译法表能写出的每个函数，作为 `libcamel` 的导入扫描目标。译法表是唯一的事实，探针跟着它走，不另手写清单。
- **导出**：(b) 的 `libcamel` 照今天的办法生成导出表（它定义的 ∩ 依赖它的目标未定义的）。(c) 三份：`camel-kernel` 导出 `std`、`compiler`、模块与宿主用到的内核符号；`camel-std` 导出模块与宿主用到的；`camel-compiler` 导出宿主与按基线依赖它的模块用到的；其余隐藏（Windows 是 `.def`，Linux 是版本脚本）。这同时是依赖的链接级检查——不在表里的依赖方用它的符号，链接不过。`cmake/generate_libcamel_exports.mjs` 推广成按块生成；手写清单在桥删掉之前只剩桥的那一条。

### 4.4 `standalone` 承担的事由谁接住

| `standalone` 头（行数） | 承担的事 | 之后在内核、`std` 或哪个模块里 | 哪一步 |
|---|---|---|---|
| `core.h`（270） | 故障位置、故障报告与退出、递归计数、二进制标准输出、大栈线程上运行 | 内核 `core/error` 的故障与退出路径（与解释器共用）、`execute/limits`、`init.h`、`utils/big_stack_thread.h`；转译时渲染好的故障位置是内核给生成代码的形式 | S5 |
| `num.h`（381） | 回绕的加减乘、带位置的整数除与取余、乘方、数值转换、`intAbs` | 内核公开头里的一份，内建算子、`core/numeric_convert*.h` 与生成的代码共用；`intAbs` 进 `camel/utils/int_div.h` | S5（`intAbs` 在 S1） |
| `half.h`（262）、`complex.h`（132） | bf16/f16、复数 | 内核 `core/rtdata/half.h`、`core/rtdata/complex.h` | S5 |
| `format.h`（783） | `println`、`format` 与格式说明 | 内建算子的 `operators/{text,float,complex}_format.h`、内核的 `utils/format_spec.h`、`utils/number_text.h`：标量部分 S5，容器部分随堆上的值 S6 | S5、S6 |
| `entry.h`（363） | `main` 的 `--arg` | 内核 `src/kernel/execute/entry_args.cpp` | S5 |
| `str.h`、`text.h`、`bytes.h`（369）、`case_tables.h`（878） | 字符串、UTF-8 操作、字节、大小写表 | 内核的字符串与字节值（值表示统一）与 `str`、`bytes` 模块；大小写表只留 `str` 模块那一份（今天同一脚本生成两份） | S6 |
| `array.h`（1582） | 带形状、计数的数组与数组算子 | 内核的数组与数据块（值表示统一）、内建算子里的数组算子、内核 `core/math` | S6 |
| `opt.h`、`fn.h`、`hof.h`、`record.h`、`enum.h`、`recursive.h`（467） | `T?`/`T!`、闭包、高阶函数、记录、枚举、递归类型 | 内核的值（值表示统一）；元组与结构体在生成的代码里按值，仍是生成的 `struct`（cpp 第 3 节） | S6 |
| `clock.h`、`random.h`、`library.h`（236） | 时间、Philox 随机数、环境 | `time`、`random`、`env` 模块（静态链接，经模块表），共用的 `utils/philox.h` 等照旧 | S6 |
| `foreign.h`、`bridge.h`（298）与桥的两份 `.cpp`（409） | 运行时对象的句柄；调没有翻译的算子 | 删去：值就是内核的值，模块算子经模块表调用 | S6 |
| `runtime.h`（29） | 汇总头 | `camel/rt.h` | S5 |

转译器（`std/cpp`）照旧做它自己的事：发射代码、在转译时渲染故障位置、静态规划（栈与区域的安排，cpp 第 4 节）、检查封闭、算要链接的模块与是否开放、为开放的程序带上图与链接清单。

### 4.5 各宿主与目标链接什么

- **链接 `libcamel`（形态 b）**：`camel` 命令行、调试器、语言服务器、`camel-format`、`camel-codegen`、`camel-pr`、`camel-parsecheck`、`camel-oprecord`、`camel-facts`、Python 绑定。启动调 `camel::boot()`；`camel-pr` 从不装编译器。形态 (c) 下它们链接 `camel-kernel`、`camel-std` 与 `camel-boot`。
- **都不链接**：`camel-cpp`（调用旁边的 `camel` 与系统的 C++ 编译器）。
- **`.cmo`**：(b) 链接 `libcamel`，(c) 链接 `camel-kernel` 与 `camel-std`；每个模块另出静态库，供形态 (a)。
- **测试模块** `test.cmo`：同模块；它依赖 `compiler`，只在宿主里用。
- **生成的程序**：形态 (a) 是 `camel-kernel`、闭包里的模块与它们引到的 `camel-std` 对象，开放时加 `camel-compiler` 并装上整个 `std`；动态链接时是 `libcamel` 加 `.cmo`。

## 5. 施工分步

每张卡一条车道能各自合并、各自验收。验收一律包括：三种构建（Release、Debug、profile）在构建机上通过；快层与基线比没有新红；附 `node scripts/code-size.mjs` 的增减；改了装载路径的卡（S2、S3、S4、S5、S7）附第 6 节的读数。下面只写各卡另外的判据与读数。区号按排期页。

### S0 图调用槽与执行计划的存放在内核（第 1 周）

- **内容**：图调用槽（`setGraphCaller`、`graphCaller`）定义在内核（`src/kernel/execute/graph_caller.cpp:29,31`），`std` 的 `nvm` 只登记（`nodevm.cpp:1188-1191`）；`execPlanKind`、`execPlanOf` 定义在内核（`src/kernel/runtime/exec_plan_store.cpp:47,53`）。内核要能单独链接（形态 a 与 c），这两处是必要条件。
- **判据**：`src/stdlib` 里 `setGraphCaller` 只剩登记一处；内核对象的未定义符号里没有 `std` 或 `compiler` 定义的（S3 的链接检查）。
- **读数**：前一条在 `ae7b29d477` 上满足；后一条随 S3 读。
- **区** ②。

### S9 装载读数的量具与基线（第 1 周末，先于 S2）

- **内容**：
  1. `scripts/load-readings.mjs`：按第 6.2 节量第 1–4 项与增量构建，参数是一份安装（`--camel <install>/bin/camel`）与形态名；形态 (a) 的程序由它调 `std::cpp` 与 `camel-cpp` 编出。输出 JSON 与一张表，头上写 `hostname`、CPU 型号与核数、操作系统、提交、构建配置、形态。
  2. 测试程序放 `test/cases/perf/load/`：空程序、导入 `math` 并调一个算子、导入 `nn` 并调一个算子、`fib`。
  3. 在专门量读数的机器上直接跑这个脚本；构建机不量性能读数（那里同时跑着构建与测试，计时没有意义）。
  4. 在 S2 合并之前的树上量出基线，记进 `test/selection/load-baseline.json`（与 `perf-ratios.json` 同一种写法：计时记比值，内存记字节）。形态 (a) 的基线是今天 `standalone` 编出的程序。
- **判据与读数**：基线连量两轮，每项两轮的中位数之差在第 6.2 节的噪声之内；基线文件写明机器与提交。
- **依赖**：无。
- **区** ⑩。

### S1 清残留：内建算子进内核，内核与 `std` 不提编译器，错位的引用归位（第 1 周末至第 2 周初）

- **内容**：
  1. 内核头里编译器的类型名换成不透明的：`Context` 的 `SemanticRecorder *`（`context.h:158,547`）照同一页 `graphBuildSession()` 的写法；`Module::graph_payload_t`（`module.h:26-27,76`）同样处理；`graph.h:96` 的前置声明删去。编译器一侧在用处转回自己的类型。
  2. `intAbs` 进 `camel/utils/int_div.h`，`math/operators.cpp` 不包含 `standalone/num.h`。
  3. `src/tools/profiler/{advanced,analysis,core,tracers}` 挪进 `src/kernel/profile/`，改第 2.3 节那 9 条包含（已成立）。
  4. `src/stdlib/transforms/node_operator.h` 挪进内核（与它包含的 `camel/runtime/node_operator.h` 同处），引用它的 20 个文件随之改包含（`autodiff`、`std/cml`、`std/cxx/opt/generic`、`tiles` 6 个、`transforms` 11 个）。
  5. `fault_isolation.h` 与 `std/exec/fault_isolation.cpp` 整份挪进内核的 `execute`，改 `compiler` 的 5 条与内建算子、各执行器的包含（第 3.1 节"前提"第 1 条）。
  6. `writeRuntimeFillSlots` 挪进内核的 `core/rtdata`，声明进内核的公开头，改它的六处调用（同上第 2 条）。
  7. `std_pass_call.{h,cpp}` 挪进 `std/exec`，`std` 协议执行器的登记从 `builtin/modules/globals.cpp:2242-2243` 挪进 `std` 的 `installPassCallOperator`（同上第 3 条）。这一条做完，内核对 `std` 的包含少一条；内核安装对 `std` 的三条调用边留到 S2 的 `camel_install_std`。`declareStdPassCallTraits()` 留在 `globals.cpp`（它要在算子表固定之前登记，挪到安装期会在启动时失败）。`std` 的执行器经内核里一张进程级的执行器工厂表交给内核：表由内核持有，`std` 在安装时经 `setInstalledExecutorFactory` 填一次，安装完成后表固定，再登记被拒绝；内核只经这张表取执行器，不调用 `std`。
  8. `src/stdlib/std/builtin` 其余部分挪进 `src/kernel/builtin`；生成的代码与模块要调的算子声明（含 `debug` 用的 `operators/io.h`）进 `src/kernel/builtin/include/`；`layout-blocks.cmake` 与源文件列表随之改，`std/cpp/operator_rules.cpp` 那条包含改路径。这一条只挪目录、改包含，不改行为；第 5—7 条先做，挪完内核对 `std` 的包含是 0。
  9. `x64_encoder.h` 挪进 `std` 的公开头 `src/stdlib/std/fvm/include/camel/jit/x64_encoder.h`，`tiles/src/host_jit.cpp:13` 与 JIT 后端（`x64_backend.h`、`mir_encode.h`）改包含。放在 `std` 而不放进 `tiles`：`std` 的 JIT 与 `tiles` 的宿主 JIT 共用它，挪进 `tiles` 则 `std` 要么包含模块（第 3.4 节第 3 条不许），要么另留一份——一个指令编码器两份实现，正是第 1.1 节说的那种重复；它只有头，`tiles` 包含它不多出对 `std` 对象的链接。
  10. 模块对 `std` 非公开头的其余包含：`graph` 模块（`txn.cpp`）要的改写接口由新的公开头 `std/cxx/opt/include/camel/passes/opt/rewrite.h` 声明，只声明它真正用到的名字：`MergeKey`、`mergeKeyOf` 与它调用的三个改写函数（与模块已在用的 `generic.h`、`inline.h` 同处）；`jit` 模块要的 `fastVmRunningPass()` 与 `FastVMSchedPass::invoke` 由新的公开头 `std/fvm/include/camel/fvm/schedule.h` 声明，只露 `jit` 用到的部分：`fastVmRunningPass()` 与 `FastVMSchedPass` 的四个成员（`invoke`、`ensureJitCodeFor`、`jitRefusalOf` 与返回类型 `JitRefusal`），基类与各个 driver 不露，`jit/src/module.cpp` 不包含 `fastvm.h`。`rewrite` 的两条 `nodevm.h` 留给规则引擎那条线（第 5.2 节）。
  11. 图的四个读视图（`graph_view.h`、`gc_graph_view.h`、`callee_graph_of.h`、`draft_view.h`）挪进 `src/kernel/graph/include/camel/graph/`，全树 134 条包含改成 `camel/graph/...`。
  12. `LINK_MODULES`：`autodiff` 加 `transforms`，`pyplot` 加 `python`；`src/stdlib/verify` 挪进 `src/stdlib/rewrite/verify/`。
  13. `src/tools/codegen/source/generator.cpp` 编进 `camel-cli`。
  14. 去掉库对 `gtest` 的链接（`camel_layout_block_links` 给每块都链了 `gtest::gtest`；`src/` 里没有包含 gtest）。
- **判据与读数**：`check-layer-includes` 从 55 降到 50（`compile → stdlib` 的 5 条消失：`gct/builder_expr.cpp`、`gir/builder_call.cpp`、`gir/builder_composition.cpp`、`gir/builder_operator_writes.cpp`、`gir/builder_operators.cpp` 对 `camel/execute/fault_isolation.h` 的包含，第 5 条一并做完即到 50；`stdlib → tools` 的 9 条已改）；内核与 `std` 的文件里（注释之外）`camel::compile`、`camel::parse` 的出现为 0（今天 7 行，在第 2.3 节那 3 个头里）；按第 3.4 节第 3 条的分法读（S3 的守卫之前用一个只报告的读数脚本），内核（含内建算子）到 `std`、`compiler` 到 `std`、`std` 到模块、模块到 `std` 非公开头（`rewrite` 两条除外）、测试模块以外的模块到内核非公开头、没写进 `LINK_MODULES` 的模块间包含都是 0；内建算子挪进内核后，内核内部机制各层到内建算子的包含是 0；快层与挪动之前结果相同。
- **依赖**：无。与语义层半边同改 `context.h`，改动只有几行，谁先合谁后变基；第 8 条挪 `ops.cpp` 等文件，与改它们的车道（整数细则、浮点除以零）见第 5.2 节。
- **区** ①⑧（第 9 条碰 `tiles` 的一行包含，⑤）。

### S2 登记表与安装入口、编译器服务、`compiler` 按需装（第 2 周初）

- **为什么**：第 3.6、3.7 节。
- **内容**：
  1. `cmake/components.json` 第一版：三行与模块的根，格式按第 3.4 节。这一步只有登记表生成器读它；构建与守卫读它在 S3。
  2. 第 3.6 节的登记宏；第 2.1 节列的其余静态对象改成宏（`PassKernel` 已是宏，守卫读 0，两张 `.generated.*` 表已入库）；`scripts/gen-registrations.mjs` 生成并入库三块与各模块的登记表；内核的三个入口、`camel_install_std`、`camel_install_compiler`；模块的 `camel_module_create_<模块名>`，`.cmo` 的 `camel_module_create` 转调它，`load()` 调登记表。
  3. 编译器服务：把源码模块装载器（`userdef.cpp:345-347`，`module_source.cpp:118` 登记）与遍声明读取器（`src/kernel/execute/pass_declarations.cpp:177-179`，`src/parse/src/pass_declarations.cpp:260` 登记）合成内核里的一个接口，由 `camel_install_compiler` 登记。"这个进程里没有编译器"今天只是 `userdef.cpp:85-97` 的内部错误，先把它做成有自己的码、可断言的出口。
  4. 编译器的提供者与装载锁（第 3.7 节第 1 条）；`camel::boot()` 装内核与 `std`、交提供者（第 3.6 节）。宿主启动时调它：第 4.5 节第一条的各工具与 Python 绑定的初始化。`--time-phases` 加 `compiler_load` 一项。
- **判据与读数**：
  - 静态对象登记计数为 0（守卫数一切在装载时靠静态对象登记的东西，今天读到第 2.1 节列的那些；判据是计数为 0，不是这份名单）。
  - 三块与每个仓库里的模块有登记表与入口；入库的登记表与重新生成的逐字相同。
  - 三条用例：测试目录里一个只调 `camel_install_kernel`、`camel_install_std`、不交提供者的宿主导入一个 `.cml` 模块，得到"这个进程里没有编译器"；同一个宿主在流水线里点名一个源码模块里用 Camel 写的遍（`camel_pass.cpp` 在点名时动态登记，属模块自己的装载），得到同一条诊断；宿主不调 `boot()` 就建上下文，得到"这个进程还没有装内核"，不崩。
  - 一个只调 `camel_install_compiler`、不装 `std` 的测试宿主能编译前奏与一个普通程序、不报错（核对编译只要内核的登记）。
  - `camel empty.cml` 装的是第 3.7 节预期的三样（`--time-phases` 里一次 `compiler_load`），多出来的逐个说明原因；`camel-pr` 跑完没有 `compiler_load`。
  - 并发：测试目录里一个宿主在两个线程里同时第一次要编译器服务，`compiler` 只装一次（`compiler_load` 只有一项），两边结果相同。
  - 遍的列表、`camel inspect --facts` 的事实种类表与 S2 之前逐字相同；"未知的遍"的诊断用例照旧通过。
  - 第 6 节第 1–4 项，(b) 不比基线慢。
- **依赖**：S9 的基线；S1 的第 5—8 条（内建算子的登记进的是内核的入口）。改动落在 `nodevm.cpp`、`fastvm.cpp`、`taskflow.cpp`、`nop.cpp` 等文件末尾的登记几行，与流的核心（`nodevm.cpp`）、驻留执行（`taskflow.cpp`）碰同一批文件但不碰同一段，后合的一方变基。
- **区** ⑧。

### S3 三个目标与守卫（第 2 周前半）

- **内容**：
  1. `cmake/components.cmake` 读块表建目标（第 3.10 节）：每块一个 OBJECT 库，三种产物。`cmake/layout-blocks.cmake` 的块定义换成读表；过渡开关 `CAMEL_LAYOUT_TRANSITIONAL` 照旧，排期第 3 周分层守护改硬门槛时关。
  2. 模块：`add_camel_module` 照旧，按形态链接 `libcamel` 或 `camel-kernel` 与 `camel-std`（第 3.10 节）。
  3. 导出：(c) 的三份导出表（第 4.3 节）；数据符号的导出宏按块生成（第 3.10 节）。
  4. 开关 `CAMEL_COMPONENT_SHARED`（形态 c）、它的编译器提供者（装 `camel-compiler`）与 `camel-boot`；`scripts/collect-out.js` 按形态收产物与公开头；`AGENTS.md` 的 `libcamel.dll` 一段在 (b) 下照旧，加一句 (c) 的产物。
  5. 守卫：`check-layer-includes.mjs` 按第 3.4 节判，读各模块的 `LINK_MODULES`，加 `--link`；`source-roots.mjs` 读表；门槛按第 3.4 节。
  6. 文档：核心抽象第 9 节"每一块是一个独立的构建目标""层次单向"两段与 `kernel/` 那一行（加内建算子）、`docs/design/architecture/README.cn.md` 第 3 节、`docs/design/release/modules/libraries.cn.md` 第 2 节按块表改；`docs/design/architecture/layout-map.cn.md` 里块名的说明指向块表。
- **判据与读数**：
  - (b)：`libcamel` 的对象清单与 S3 之前逐个相同；第 6 节第 1–4 项不比基线慢；第 5 项（`fvm` 热路径，perf 计划里 fib 等几条）在限内。
  - (c)：构建通过，快层结果与 (b) 相同；三个共享库各自的导出数（Windows 的 Debug 与 Release 各一份），`camel-kernel` 低于 65535 并留一成余量；第 6 节第 1–6 项的读数。
  - (a)：三块的静态库只靠各自的依赖闭包就能解析（链接检查为 0）。
  - 编译阶段：三个大程序（前奏、最大的标准库模块、`tiles` 的一个用例）的 `--time-phases`，(b) 与基线相同，(c) 报。
  - 守卫：新基线（第 3.4 节"门槛"列的三类按基线计，硬门槛那几条为 0）。
- **依赖**：S1、S2。
- **区** ⑧。

### S4 模块的静态产物（第 2 周中，S3 之后）

- **内容**：
  1. `add_camel_module` 让每个模块另出静态库 `camel-module-<模块名>`，与 `.cmo` 同一批对象，减去 `.cmo` 专用的 ABI 胶水对象；静态模块按同一次构建即 ABI 匹配。
  2. 内核给"登记一个静态链进来的模块"的入口：做 `loadCmoModule`（`src/kernel/core/module/dynamic.cpp:391`）在打开动态库之后做的事——建模块、`load()`（静态模块与内核同一次构建，ABI 已由构建匹配，不读逐模块的版本符号）——不找旁边的 `.cml`：声明在转译时已经核过。
  3. 静态部署的 Context（创建时声明模块只来自静态登记）拒绝装载 `.cmo`（第 4.3 节）。
- **判据与读数**：
  - 测试目录里一个小宿主静态链接 `camel-kernel`、`camel-std` 与 `math`、`str`、`random`、`time`、`env` 的静态库，只调 `camel_install_kernel`、`camel_install_builtin`（内核内建块入口：`""` 工厂是 `Context::create` 的前提；仍是内核三个入口之一，不是 `std`）与这几个模块的入口、不调 `camel_install_std`，创建 Context 时声明 `staticModulesOnly`，不设 `CAMEL_HOME`、没有标准库目录，经模块表各调一个算子，结果与解释器相同；链接映射里没有 `compiler` 的对象，也没有 `std` 的执行器（`nvm`、`fvm`、`prl`、`macro`）与遍的对象（`nm`/`dumpbin` 与链接映射读数）。
  - 每个模块的静态库连同它 `LINK_MODULES` 的闭包，只给内核与 `std` 时缺哪些符号，逐个列出。能不带 `compiler` 链接的模块逐个列出；`onnx` 必须在其中（`onnx:run` 要能进封闭程序）。`onnx` 经 `foldLoopOf` 链到 `split.cpp` 的 `copyHalf` 与几个只读类型的 Lift 读取，这些读取原先在 `jvp.cpp`（引编译器规则模板）：把 `liftSignature`、`jvpSignature`、`liftedShapeOf`、`liftedMemberOf`、`liftedOperatorType` 拆到不引编译器的 `lift_shape.cpp`，`jvp.cpp` 与 `split`、`foldLoopOf` 共用同一份定义，`onnx` 的静态闭合不再拉 `jvp.cpp`；不在 `onnx` 里重写。不在能链接名单里的只应是算子本身就是运行时改图的模块（`transforms`、`rewrite`、`autodiff`）与测试模块。
  - 每个模块链进来的 `std` 对象（目录与大小）作读数，`tiles` 连同它的编译期遍带进来的一并列出（第 3.9 节）。
- **依赖**：S2、S3。
- **区** ⑧。

### S5 标量、故障与入口进内核；生成的程序按要链接的模块链接（第 2 周后半至周末）

- **内容**：
  1. 第 4.4 节标 S5 的几行：`standalone` 里与堆上的值无关的那一半，在内核（含内建算子）里只留一份，解释器与生成的程序共用。内建算子改调同一批内联函数。
  2. 门面头 `camel/rt.h`，内核的公开头（第 3.10 节）。
  3. `std::cpp` 算要链接的模块与是否开放、写链接清单与报告（第 4.1 节）；生成的 `main` 装内核、登记模块；`camel-cpp` 照清单链接静态库；`standalone` 里对应的头删去（堆上值的那些留到 S6）。
  4. 内核的部署入口 `camel_install_kernel` 只做部署程序一定要的事（第 3.6 节）；图空间、驻留表的大表在第一次用到时建。
  5. `test/plans/feat/trans/cpp.plan.toml:26` 的"输出里不得出现 `camel/core/`、`libcamel`"一类期望随之改写。
- **判据与读数**：
  - `test/tools/cppexec/expect.txt` 的 190 个程序（172 条；12-20 核）照旧与 `std::fvm` 一致（已知的 8 + 2 条"状态类入口值"红照旧，不新增）；每个程序的链接清单与实际的链接输入相同，没有一个链接 `camel-compiler`。
  - 链接映射：没有一个程序带 `compiler` 的对象；不导入模块的程序不带 `std` 的任何对象，导入模块的程序带进来的 `std` 对象按模块逐个列出（目录与大小）；链进来的内建算子对象逐个列出。这一条核的就是"`std` 粗不让封闭部署变大"与"内建算子在内核不让封闭部署变大"。
  - 形态 (a) 的第 1、4 项不比基线（今天 `standalone` 编出的程序）慢、多；二进制大小与链接映射里最大的二十个内核对象，与今天的大小并列。
  - 每个程序 `-O2` 的编译时间前后对照，`camel/rt.h` 包含闭包的行数；`agree_with_fvm` 的 CPU 读数（今天 214.8 s）。
  - 生成程序的运行时间：cppexec 里计时的几条（递归、循环、格式化）前后对照，差在噪声内。
  - 两份变一份的函数逐项列出，附行数。
- **依赖**：S3、S4。**整数细则与浮点除以零两条先合**：它们改的正是 `num.h` 与 `ops.cpp` 这两份，先改对再并成一份，免得改两遍。
- **区** ⑧②。

### S6 堆上的值与模块算子经内核（第 3 周前半）

- **内容**：字符串、字节、数组、闭包、`T?`/`T!`、记录与枚举、`Ref`、映射与集合在生成的程序里用内核的值；时间、随机数、环境与其他模块的算子经内核的模块表调用（模块静态链进来，`main` 登记了它），值不转换；删桥（`standalone_bridge.cpp`、`standalone_foreign.cpp`、`bridge.h`、`foreign.h`）与 `libcamel_exports_manual.def` 里 `bridge::call` 一条；第 4.4 节标 S6 的头删去，大小写表只留 `str` 模块那一份。
- **判据与读数**：cppexec 全部一致；`bridged.txt` 删去（`re:test` 链接内核与 `re` 模块和它引到的 `std` 对象，不链接 `compiler`）；交给模块算子的大数组不复制（用分配读数断言）；数组多的几个程序运行时间前后对照。
- **依赖**：值表示统一交出第 5.2 节的四样、S4、S5。
- **区** ⑧。

### S7 封闭与开放（第 3 周）

- **内容**：`std::cpp` 的两个参数（打开开放、动态链接）在 `std.cml` 里声明；封闭检查（cpp 第 8–10 节：对外接口要具体类型、导出的泛型函数在导出处列实例、需要开放而没打开时逐处报错）；开放的程序链接 `compiler`、装 `std`、把 `compiler` 交给内核作提供者，带图的函数带上图的字节并由内核解码；导出处的实例列表读 `#instances`（第 7.2 节第 2 条）；动态链接时 Windows 的导出探针（第 4.3 节）。
- **判据与读数**：封闭性逐个程序查，开放程序的名单两个方向都查（cpp 第 11 节）；封闭程序的链接映射里没有 `compiler` 与执行器的对象，开放程序装了 `std` 与 `compiler`（`std::run` 的目标在 `std` 里）；两个开放的例子——模块形式的泛型导出被 C++ 宿主用列表外的类型调用；运行时从未知候选里选出函数再求导——打开时运行正确，没打开时转译报错并逐处点名；开放的程序在没有 `CAMEL_HOME` 的环境里运行（图来自程序自带的字节）；开放的程序在 `std::prl` 的工作线程里第一次改图，`compiler` 只装一次；第 6 节第 3 项的 (a) 一栏。
- **依赖**：S6；`.cmc` 读回那条线交出的图编解码（第 5.2 节）；负责人定 `#instances`。
- **区** ⑧③。

### S8 去掉 `standalone` 的收尾（第 3 周末）

- **内容**：`src`、`scripts`、`cmake`、`test/tools` 里 `standalone` 的名字清干净（`cppexec/run.py --standalone`、`collect-out.js` 的路径与注释、转译器里的名字）；`docs/design/cpp-standalone/` 归档；cpp 第 2、8、12 节按本稿改。
- **判据与读数**：上述目录里 `standalone` 为 0；`code-size` 读数（`standalone` 头 6,050 行与桥删去）；cppexec 全绿。
- **依赖**：S6、S7。

### 5.1 先后一览

- S0 的判据已满足；S9 先做，S2 合并前要有基线；S1 不等别的。
- S2 等 S9 与 S1 的第 5—8 条；S3 等 S1、S2；S4 等 S3；S5 等 S3、S4。
- S6 等 S5 与值表示统一；S7 等 S6、`.cmc` 读回那条线的图编解码与 `#instances`；S8 等 S6、S7。

排期：第 1 周 S0（已满足）、S9，周末起 S1；第 2 周初 S2，前半 S3，周中 S4，后半至周末 S5；第 3 周前半 S6，接着 S7，周末 S8。排期第 2 周的拆分一项对应 S1–S5，它们都不等 `.cmc` 读回与值表示统一；等这两条线的只有生成的程序改用内核的堆上值（S6）与开放（S7），在第 3 周，与排期"`std::cpp` 默认封闭部署、去掉 `standalone`"同处。

### 5.2 与别的车道

- **`.cmc` 读回、模块缓存**：图的编码与解码（提交后的版本与字节互换、常量按类型编码，`graph-model/` storage 第 8 节）是内核图存储的一部分；装载不解析、不做类型检查，本来就不需要编译器。缓存的单位、有效性、接口指纹、警告重放在 `compiler` 里。照这样写，S7 直接用它；宿主只跑缓存里的图时用不到 `compiler`（第 3.7 节）。
- **值表示统一**：要它单独一份施工规格。S6 要它交出四样：(1) 每种值一种对象布局，句柄计数、不移动，生成的代码握着它不需要根与安全点；(2) 公开头里的句柄类型带内联的计数加减、下标与带位置的边界检查；(3) 算子的执行函数直接收发这些值，执行器的槽接口不变；(4) 区域分配的运行时支持（cpp 第 4 节的静态规划）。还有一处要它的规格回答：生成的程序里元组与结构体按值，交给模块算子时要成为内核的对象，这一步装箱在规格里怎样说明、算不算 cpp 第 8 节说的"边界上转换"。它与 `Program`/`GraphId` 退场（第 3 周）都改函数值的表示，两份规格先对齐先后。
- **语义层半边**（第 2 周，`Context`）：S1 只改 `context.h` 几行，谁先合谁后变基。
- **整数细则、浮点除以零**：排在 S5 之前（见 S5）。S1 把 `ops.cpp` 等内建算子的文件挪进 `src/kernel/builtin`，与这两条改的是同一批文件；挪动只改路径与包含，后合的一方变基（git 认得出改名）。
- **流的核心、驻留执行、`prl` 一条路径、宏求值器并入执行器**：都在 `std` 内部，`std` 内部谁依赖谁不进块表，这几条线怎么改都不牵连拆分；S2 只改各执行器文件末尾的登记几行（`prl-single-path-spec.cn.md` 说的就是这件事），后合的一方变基。
- **放置 `#on`**：设备的选择在 `std`（`std/exec/devices.cpp`），GPU 的执行与 CUDA 在 `tiles` 模块里。放置要按设备找到后端时，后端由提供它的模块在 `load()` 里登记，随模块的 `import`（第 3.7 节第 2 条）；拆分本身不碰这一块。
- **规则引擎、变换**：`rewrite`、`transforms` 直接包含编译器的头（7 条）、`rewrite` 直接建参考执行器（2 个文件），与核心抽象第 9 节"遍只能看图"、`libraries` 第 5 节"只看得见内核接口"不符；改走编译器服务与内核"调用一个函数"的接口随这两条线做，`vmap.cpp` 改用 Camel 写之后那几处自然消失。它们改完，守卫里这两类基线归零、变硬。
- **编译前端重写**（第 3 周）：全在 `compiler` 内部；新目录若不在 `src/parse`、`src/compile` 下，要写进 `compiler` 那一行，否则守卫的覆盖条失败。
- **分层守护改硬门槛**（第 3 周）：第 3.4 节按基线计的内核内部那一类在这时变硬，`CAMEL_LAYOUT_TRANSITIONAL` 关掉。

## 6. 装载性能

### 6.1 成本从哪来

- **今天**：`camel` 启动，Windows 上第一次调用 `libcamel` 的导出函数时延迟装载它，Linux 上进程启动时就装；装载时全部静态对象构造，登记 55 个遍内核、内建模块工厂、内核的事实种类等（第 2.1 节）；然后建上下文、读前奏、解析与编译程序、跑遍。`import` 一个 `.cmo` 是一次 `dlopen`/`LoadLibrary`、核对 ABI 版本、`load()` 登记、读旁边的 `.cml` 声明。`std::cpp` 生成的程序只有 C++ 运行库的启动与 `main`。
- **(b)**：映射的是同一个映像；装载时没有静态对象登记；`boot()` 调内核与 `std` 的安装入口，登记的与今天静态对象在库装载时登记的是同一批（编译器服务那几条除外）；`compiler` 在第一次用到时调它的入口；模块在 `import` 时装，与今天相同。比今天少的是不用编译器的进程（`camel-pr`）不登记编译器那几条；多的是第一次要编译器服务时一次检查与加锁。预期不比今天慢；风险在于某个安装入口提前做了今天在用到时才做的事（如建大表），判据会抓到。
- **(a)**：没有任何动态装载，`main` 调内核的部署入口与闭包里模块的入口（开放时加 `std` 的入口），然后是程序。比今天的 `standalone` 程序多的是内核的安装入口与静态链进来的内核代码（页面装入与常驻内存），所以内核的部署入口只做部署程序一定要的事（S5）。
- **(c)**：宿主启动时操作系统装 `camel-kernel` 与 `camel-std`（宿主直接链接它们）；`compiler` 第一次用到时装 `camel-compiler`（映射、重定位、解析导入；Windows 的 `LoadLibrary` 比 Linux 的 `dlopen` 贵）。`std` 调内核的热路径（`fvm` 的帧、值、内存与它直接调的内建算子）跨库经 PLT/IAT，没有 LTO 与 `-Bsymbolic-functions` 的绑定，可能变慢；`std` 内部的调用仍在一个库里。换来的是增量构建：改 `std` 只重编那几个对象、重链 `camel-std`。

### 6.2 判据与读数

**量什么**（每项基线与三种形态各一栏）：

1. **空程序启动**：`camel empty.cml` 的进程墙钟；(b)(c) 同时报 `--time-phases` 里的 `compiler_load`。(a) 是同一个程序经 `std::cpp` 与 `camel-cpp` 编出的可执行文件，基线是今天 `standalone` 编出的那个。
2. **导入一个模块**：`import_math.cml`（导入 `math`、调一个算子）与 `import_nn.cml`（`nn` 带着 `tensor`）各减去空程序；(b)(c) 同时报 `--time-phases` 里的 `cmo_load`。
3. **第一次调用执行器**：`camel empty.cml std::nvm`、`std::fvm`、`std::jit`、`std::prl` 各减去 `camel empty.cml std::nop`；(a) 在 S7 之后量开放程序第一次经执行器运行一个运行时产生的函数。
4. **常驻内存**：上面各程序与 `fib.cml` 的峰值常驻集（Linux 用 `/usr/bin/time -f %M`，Windows 读进程的峰值工作集）。

另外两项守住别的东西：

5. **热路径**：`scripts/perf-run.mjs` 跑性能计划；(a)(b) 在它的限内，(c) 报比值。
6. **增量构建**（只为 c）：四处探针改动——`src/stdlib/std/builtin/operators/ops.cpp`（S1 之后是 `src/kernel/builtin/operators/ops.cpp`）、`src/stdlib/std/fvm/fastvm.cpp`、`src/compile/src/module_source.cpp`、`src/kernel/runtime/graph.cpp` 各加一个不被调用的函数——之后 `cmake --build` 到完成的墙钟，Debug 与 Release 各量；再加快层的墙钟（`node scripts/test.js`，同一台机器、同样的并行宽度）。

**怎么量**：

- 每个读数先跑 3 次热身，再跑 21 次，报中位数与四分位距；各形态轮流排（基线、a、b、c、基线……），负载的漂移平摊到每一栏。增量构建每处改动量 5 次。
- 计时用比值：除以同一窗口里固定原生程序（`test/tools/perf-ratio/anchor.c`）的时间；锚在一轮前后各量一次，两次之差超过 `test/selection/perf-ratios.json` 的 `anchorDrift` 时这一轮不可比、重跑——与 `scripts/perf-run.mjs` 同一套算术（`scripts/lib/perf-ratio.mjs`）。基线记的也是比值，所以跨窗口可比。
- 在专门量读数的机器上量：拿一份 release 安装，`node scripts/load-readings.mjs --camel <install>/bin/camel` 逐形态跑，这段时间机器上没有别的活；构建机不量。(c) 是同一棵树打开 `CAMEL_COMPONENT_SHARED` 的另一份构建，脚本两份一起量。
- 报告头写 `hostname`、CPU 型号与核数、操作系统、提交、构建配置、形态；基线与读数的 `hostname` 不同就不比。
- Windows 另量一份：DLL 的装载成本 Windows 与 Linux 差得最多，(c) 当不当默认要看两边。量不到时那一栏写"缺"，不从 Linux 的数推。

**判据**：

- **"不比基线慢"**：中位数不超过基线的中位数乘以（1 + 噪声），噪声取基线 21 次的四分位距占中位数的比例与 3% 中较大者；内存不超过基线加 2% 与 1 MB 中较大者。
- **(a)、(b)**：第 1–4 项都不比基线慢，第 5 项在限内。任一项不满足，那张卡不合并，按读数找原因（如内核的部署入口做了部署不需要的事、某个安装入口提前建了大表）。
- **(c)**：不设上限；第 1–4 项写明慢多少（比值与绝对值），与第 6 项一起交第 7.2 节第 1 条。
- (a) 的二进制大小与链接进来的内核对象清单作读数，不设门槛，与今天 `standalone` 程序的大小并列。

### 6.3 在哪几步量

- S9：基线（今天的树：`camel` 与 `standalone` 程序）。
- S2：(b)，登记从静态对象换成安装入口，`compiler` 按需装。
- S3：(b) 与 (c)，增量构建，快层墙钟，导出数。
- S5：(a) 的封闭程序。
- S7：(a) 的开放程序。

## 7. 风险与要负责人定的

### 7.1 风险

1. **值表示统一规模大，S6–S8 等它。** 第 3 周开始时它若还没交出第 5.2 节的四样，S6–S8 顺延；S1–S5 不受影响，生成的程序在此之前照旧正确（堆上的值仍用 `standalone` 的那几个头，桥仍在）。对策：它的规格第 1 周写出、第 2 周开工，与 S3 并行。
2. **Windows 的导出上限。** (b) 的 `libcamel` 导出与今天同一批。(c) 只有三份导出表：`camel-std` 只导出模块与宿主用到的，`camel-compiler` 只导出宿主与按基线依赖它的模块用到的，都小；`std` 内部（执行器之间）的调用留在一个库里，不进任何导出表。压力在 `camel-kernel`：`std` 与 `compiler` 调内核（含执行器直接调的内建算子）在 (b) 里是库内调用，到 (c) 成了跨库调用，它们用到的内核符号全要导出，Debug 下模板与未内联的函数很多，可能逼近 65535。S3 先量；超了的对策按读数定：跨块最多的模板实例收进内核的非模板接口。(c) 只是开发形态，超限只挡 (c)。
3. **跨 DLL 的全局数据与单例**（只在 c）。新的 DLL 边界只有两条：`std` 到内核、`compiler` 到内核；模块到 `libcamel` 本来就跨 DLL，数据符号经 `global_config.h` 的导入导出宏，照旧。`std` 第一次从库外读内核的全局数据（`camel/core/mm/gen.h` 的 `autoSpaceSafepointSlowPath`、`nativeCodeDepth`，`camel/profile/profile.h:67`，`global_config.h:21`），链接时会点名，按点名改成经函数读或用同一套导入宏；头文件里带静态局部变量的内联函数在 Windows 上每个 DLL 一份，单例会变成几个，S3 扫一遍 `std` 与 `compiler` 包含的内核头，挪进 `.cpp`。`std` 内部的单例不跨库；(a)(b) 都是一个映像，不受影响。
4. **静态库与 LTO。** Release 的对象是 LTO 中间码，只有同一个编译器能链接。仓库内的测试用构建本身的编译器，没有问题；发给用户的静态库要另编一份不带 LTO 的对象，只在打包时编。另外内核、`std` 与模块的接口是 C++ 的，生成的程序要用 ABI 相容的工具链（Linux 上同一个 C++ 标准库，Windows 上同一个 CRT），`std::cpp` 的文件头写明。
5. **生成程序的编译时间。** 更早的产物包含运行时的大半头文件，编译一个 fib 要 6.9 秒；换成 `standalone` 后每个程序约 1–2.5 秒（中位 2.1 秒），几乎都花在 C++ 标准库的头上（`docs/design/cpp-standalone/README.cn.md`）。改包含内核的头，不能退回 6.9 秒那一档：门面头 `camel/rt.h` 的包含闭包要压小，`cppexec` 照旧把门面头预编译一次；S5 读每个程序的编译时间。
6. **登记漏了。** 显式安装之后，漏收一处登记，行为会悄悄变（某个遍"未知"）。对策是 S2 的登记宏、构建时生成与比对、守卫，加上现有的"未知的遍"诊断用例与遍列表的逐字对照。
7. **依赖"装载时全部登记好"的代码。** 宿主启动时内核与 `std` 已全部登记，枚举表的（遍的列表、事实种类表、补全）与在执行器建好时一次性收进遍内核的（`installPassKernels`）照旧；晚到的只有 `compiler` 的登记，要它的路径都经编译器服务（第 3.5 节第 4 条），服务不在时装它。S2 的逐字对照守住。
8. **执行中第一次装 `compiler`。** 开放的程序可能在工作线程里第一次改图；并发由装载锁与整份发布兜住（第 3.7 节），S2、S7 的并发用例守它。
9. **(c) 拖慢测试。** 由读数定默认（第 7.2 节第 1 条）；合并闸门始终测 (b)。
10. **模块整块进封闭程序。** 导入一个模块的封闭程序带上它的全部登记引到的对象（第 3.9 节）。若某个模块的对象经别的模块间接引到了依赖 `compiler` 的对象，封闭程序就链接不成；算子本身是运行时改图的模块（`transforms`、`rewrite`、`autodiff`）出现即要求开放（cpp 第 9 节），碰不到这种情况，经别的模块间接引用的（今天 `onnx` 引 `transforms` 的 `foldLoopOf`）由 S4 的链接读数逐个核对。

### 7.2 要负责人定的

1. **开发形态默认用不用分块共享库。** **推荐**：Release 与 profile（合并闸门用的就是它）始终是 (b)；Debug 由 S3 的读数定——四处探针改动的增量构建中位数至少快一倍，且快层墙钟慢不超过 10% 时，Debug 默认 (c)；否则 (c) 只是开关。理由：用户拿到的与闸门测的都是 (b)，(c) 只为改代码时少等；它换来的只有构建时间，就只拿构建时间与测试时间来判。三块之下，探针里改 `fastvm.cpp`、`module_source.cpp` 的两处只重链 `camel-std`、`camel-compiler`（7–9 万行）；改 `graph.cpp`、`ops.cpp` 的两处重链 `camel-kernel`（内建算子在内核里），`camel-std`、`camel-compiler` 是否随之重链取决于内核的导出变没变，读数照实报。改算子那一处若达不到，(c) 可把内建算子单编一个共享库（只在 c，三种产物的划分不变），由读数定。
2. **导出的泛型函数在导出处怎样列实例**（原则 10.6 只说"在导出处列出"，没有写法；S7 要它）。**推荐**：一个标签，贴在导出的泛型函数上，实参是若干个显式实例化的函数，如 `#instances(area::<f32>, area::<f64>)`。理由：实例列表只对封闭部署有意义，由 `std::cpp` 读——它把列出的实例编进程序，实例里调到的算子随之进链接（内建算子的对象、所在的模块）；Python 等宿主现场实例化，不读它——这正是标签的用法（标签是事实，读它的遍决定它起不起作用）；实参是编译期已知的函数，在原则 5.4"编译期的值"的封闭集合里，不用为类型另开一种标签实参。标签名与一次能写几个实参由负责人定。

## 8. 需要随之改的原则句子

只列出，不在本稿里改原则（`docs/design/release/principles.cn.md`）：

1. **10.5"内核是唯一公开的 C++ 接口"一条**："层次单向，由构建强制，越层引用编译不过"——依赖沿三块与模块单向：内核不依赖任何一块（内建算子在内核里，是机制之上的一层），`std` 与 `compiler` 只依赖内核，模块只依赖内核、`std` 的公开头与它写明的模块。构建在链接这一级强制（第 3.5 节第 3 条），包含这一级由守卫强制——仓库根仍是包含根，越过块表的 `#include` 编得过，只是守卫不放行。同一条的"其余头文件不公开"补一句：模块还可以包含 `std` 的公开头（今天 28 条，`tensor`、`tiles`、`onnx` 用 `exec` 的 `camel/execute/*`，`tiles`、`onnx`、`autodiff`、`graph`、`rewrite` 用 `cxx/opt` 的改写接口），它们与 `std` 同版本发布（第 3.3 节）。
2. **10.5"运行时库与编译器库"一条整条**：两个库、"运行时库是内核各层与算子的执行部分；编译器库是解析、编译、遍与标准库的编译期部分""命令行工具与 Python 绑定两个都链接""`std::cpp` 生成的程序链接运行时库，程序开放时再链接编译器库""解释器与生成的程序用的是同一个运行时库，热路径上的小函数放在它的公开头文件里内联"，都按三块加模块重写：内核是值、类型、图、事实、故障、模块装载、遍的驱动与内建算子；`std` 是执行器与标准的遍；`compiler` 是解析与编译；领域库是各自的模块，执行部分与编译期部分在一起。`std` 与模块不依赖 `compiler`。宿主装一个全量 `libcamel`，启动装内核与 `std`，`compiler` 第一次用到时装；生成的程序静态链接内核里被调到的部分与用到的模块（模块引到的 `std` 对象随之链入），开放时再链接 `compiler`、装上 `std`。运行时语义只有一份，是同一个内核（含内建算子），热路径的小函数在内核的公开头文件里。
3. **10.5 算子契约第 (7) 条**："算子表在模块加载完成后固定"与零开销一档里"注册接口在模块加载完成后拒绝登记"。`compiler` 第一次用到时才装，可能在程序的模块都加载完之后；它登记的是编译器服务，不是算子。改成按块与模块说：每块、每个模块装完，它的登记固定，之后对它的登记被拒绝；算子表在内建算子与程序导入的模块装完后固定。
4. **10.6 第一条**："生成的程序链接运行时库（10.5），默认静态链接"——改成静态链接内核里被生成的代码调到的部分与程序用到的模块（模块引到的 `std` 对象随之链入）。
5. **10.6 第二条**："由 `std::cpp` 的一个显式参数打开，链接编译器库"——改成再链接 `compiler`，并装上整个 `std`。
6. **10.6 第三条**："改图的调用交给编译器库，得到的新函数在运行时库上执行"——改成交给 `compiler`，新函数用 `std::run` 指向的执行器执行，它在 `std` 里。
7. **10.7**（引了 10.5 的两个库）："Python 绑定链接编译器库（10.5），编译器本来就在进程中"——改成 Python 绑定装全量 `libcamel`，`compiler` 第一次用到时装上，现场实例化照旧。
