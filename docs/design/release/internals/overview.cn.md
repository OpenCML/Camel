# 总览：三块、模块与它们之间的边界

## 为什么

`libcamel` 里的东西被五类使用方拿去用，要的并不一样：`std::cpp` 生成的部署程序要越小越好、只带用到的；命令行、Python 宿主与各工具要全部，在意启动快；C++ 扩展库只要一小组稳定的公开接口；`tiles` 这样带设备运行时的库不该让不用它的部署背上；改一个算子的人希望只重编、重链一小块。一个库装着一切，这五件事互相拖累。所以代码按"谁依赖谁、谁可以被省掉"切成三块加模块，每一块的边界写在一处、由构建强制（原则 10.5、10.6）。

这一页是整组实现说明的入口：说清三块各放什么、层次怎样单向、公开接口在哪里、安装与装载怎样组织。各模块内部的数据结构与不变量在本组其余各页。

## 1. 三块

| 块 | 目录 | 依赖 | 放什么 |
|---|---|---|---|
| 内核 `kernel` | `src/kernel` | 无 | 值与内存、类型对象与驻留表、算子记录、图的存储与编辑会话、事实、故障与诊断、模块装载、遍的驱动与调用函数、剖析器、编译器服务的接口，以及内建算子 |
| 标准核心 `std` | `src/stdlib/std` | 内核 | 全部执行器与它们的共用件、检查与打印的遍、转译与导出的遍 |
| 编译器 `compiler` | `src/parse`、`src/compile` | 内核 | 解析、名字阶段、类型检查、建图；编译器服务的实现 |

- **内核是唯一公开的 C++ 接口**（原则 10.5）：C++ 写的遍、执行后端、导出器、扩展库都是某个模块里用 C++ 实现的 Camel 函数，只依赖内核接口。内核按名字调用 Camel 函数，经登记进来的执行器工厂、图调用槽、编译器服务找到实现，不认识 `std` 与 `compiler`。
- **内建算子在内核里单独一块**：它们是语言的原语，模块也常用，所以门面头 `camel/rt.h` 是内核的公开头；它放在内核分层的最上面，机制的各层不包含它，它不引用 `std`。
- **`std` 是一块粗粒度的标准核心**，内部按目录分执行器（`nvm`、`fvm`、`prl`、`macro`、`nop` 与共用的 `exec`）、检查与打印的遍、转译与导出的遍（`gir`、`cml`、`cpp`、`cxx`）。`std` 不依赖 `compiler`。块内谁依赖谁（`prl` 依赖 `fvm`，各执行器依赖 `exec`）不进块表，它们一起链接、一起安装。
- **`compiler` 只依赖内核**：编译期只有源码到图（原则 9.1），不执行任何东西。进程里有没有 `compiler`，正是封闭程序与开放程序的分界（原则 10.6）。
- **领域库是普通模块**：`tensor`、`nn`、`onnx`、`tiles` 等是 `.cml` 加 `.cmo` 的模块（原则 10.4），不属于三块。模块只包含内核的公开头、`std` 的公开头与它在 `LINK_MODULES` 里写明的模块的头，不包含 `compiler`；测试模块（`test/passes` 下）因为要查内部，另可包含内核与 `std` 的任何头和 `compiler`。

内核内部再分层，从下往上：`utils`（基础工具）→ `core`（值、类型、模块、执行驱动、剖析器）→ `ops`（算子记录）→ `graph`（图的存储与视图）→ `facts`（事实）→ `rest`（其余机制）→ `builtin`（内建算子）。每层只包含同层与下层。七层总是一起链接，对外是同一个内核。

## 2. 块表是唯一的事实

三块的目录、依赖、公开头的根，内核的分层，模块所在的根，以及可执行程序与绑定用到哪些块与模块，都写在 `cmake/components.json` 一处：

- `components`：恰好三行（内核、`std`、`compiler`）。每个源文件归目录前缀最长的那一行或那个模块。`deps` 是代码上的依赖，`public` 是模块可以包含的头的根。
- `layers`：只在内核那一行，从下往上排。
- `modules`：模块的根（`src/stdlib`、`test/passes`），一个模块是根下有 `add_camel_module` 的目录；`src/stdlib/std` 是 `std` 那一行，不是模块。
- `consumers`：不是块也不是模块的使用方——命令行（`camel-cli`）、`camel-cpp`、代码生成、格式化器、语言服务器、剖析器、调试器、Python 绑定——写它们直接用到的块、模块与别的使用方。

模块的依赖不在这张表里，写在模块自己的 `add_camel_module` 的 `LINK_MODULES` 里（`cmake/camel_module.cmake`）：模块性质上与第三方库一样，第三方改不了 Camel 的块表，仓库内外同一种写法。

表由三处读：CMake（`cmake/components.cmake`）把每块的源文件编成一个对象库（`camel_layout_<块>_objects`），再链成各种产物；两个守卫 `scripts/check-layer-includes.mjs`（包含与表自身）与 `scripts/check-layer-symbols.mjs`（链接的符号）按下面的判法查；`scripts/gen-registrations.mjs` 按它给每块生成登记表。`scripts/lib/source-roots.mjs` 的源码根也由表生成，代码量统计与各检查按同一份分栏。

## 3. 构建怎样强制

两个守卫逐条核对，违例按"A -> B：几条、几个文件"列出：

1. **覆盖**（`check-layer-includes`）：`src/` 与 `test/passes/` 下每个有 C++ 源文件的目录恰好归一块、一个模块或一个使用方；新目录哪里都不归，守卫失败。
2. **表自身**（`check-layer-includes`）：块名、模块名、使用方名各自唯一，块恰好三行，依赖指向表里的行、不成环；`LINK_MODULES` 指向存在的模块、不成环。
3. **包含方向**（`check-layer-includes`）：内核的文件只包含内核，内核内部按 `layers` 只包含同层或下层；`std` 的文件只包含 `std` 与内核；`compiler` 的文件只包含 `compiler` 与内核；模块只包含自己、内核与 `std` 的公开头、`LINK_MODULES` 闭包里的模块（测试模块另可包含内核与 `std` 的任何头和 `compiler`）；使用方只包含它 `uses` 的闭包。
4. **名字**（`check-layer-includes`）：内核与 `std` 的文件里（注释之外）不出现 `camel::compile`、`camel::parse`。
5. **链接**（`check-layer-symbols`）：读构建出的对象文件的未定义符号，每个单位的符号必须由它依赖闭包里的单位、系统库或第三方库定义；内核的只能由内核定义。

包含方向里有三类允许作为债务存在：内核内部的向上包含、非测试模块对 `compiler` 头的包含、模块对 `std` 非公开头的包含。它们按基线计数（`scripts/guards-baseline.json`，由 `scripts/guards.mjs` 汇总），只许减不许增；其余违例是硬失败。登记的写法另有各自的守卫（`scripts/check-pass-kernel-registrations.mjs`、`check-executor-factory-registrations.mjs`、`check-builtin-module-registrations.mjs`、`check-pass-call-operator-registrations.mjs`、`check-fact-kind-registrations.mjs`），基线都是零。

## 4. 登记与安装

每块与每个模块有自己的登记表与安装入口，没有一个入口登记全部：静态链接只取被引用的对象文件，一个登记全部的入口会把全部对象拖进封闭的程序，而只靠静态对象登记又会让没人引用的文件悄悄不进来。

- **登记宏**：每一种登记（遍内核 `CAMEL_PASS_KERNEL`、执行器工厂 `CAMEL_EXECUTOR_FACTORY`、内建模块工厂 `CAMEL_BUILTIN_MODULE`、图调用槽 `CAMEL_GRAPH_CALLER`、遍调用算子 `CAMEL_PASS_CALL_OPERATOR`、事实种类 `CAMEL_FACT_KIND`）一个宏，写明它的键。`scripts/gen-registrations.mjs` 按块表从源码收集宏，为每块与每个模块生成并入库登记表：遍内核表 `pass_kernels.<id>.generated.h/.cpp`，其余种类的表 `registrations.gen.h/.cpp`（`std`、模块）或 `registrations.kernel.<种类>.generated.h`（内核按安装入口分成 `analysis`、`builtin`、`executors`）；构建时重新生成并与入库的比，不一致即失败（`--check`）。
- **安装入口**：C 链接、带名字、可重复调用（装过的直接返回）。内核有三个：`camel_install_kernel`（`src/kernel/runtime/install.cpp`）装每个程序都要的（内存、类型的基础、故障出口、入口实参、遍内核的存取），`camel_install_builtin`（`src/kernel/builtin/install.cpp`）登记内建算子的执行器工厂与内建模块，`camel_install_kernel_analysis` 装只有分析与编译才要的事实种类；`camel_install_std`（`src/stdlib/std/install.cpp`）先装内核的三个入口，再登记 `std` 的全部；`camel_install_compiler`（`src/compile/src/module_source.cpp`）先装内核的三个入口，再发布编译器服务；每个模块一个 `camel_module_create_<模块名>`（`add_camel_module` 要求模块的入口文件导出它），`.cmo` 导出的 `camel_module_create` 转调它。
- **宿主的启动入口** `camel::boot()` 在 `std` 一侧（`src/stdlib/std/install.cpp`；分块共享库的形态里是 `src/stdlib/std/boot.cpp`）：装内核与 `std`，并把 `compiler` 的提供者（`camel_install_compiler_provider`）交给内核。命令行、Python 绑定与测试工具启动时调它。宿主只装了内核、没有交出提供者时，要编译 Camel 模块得到一条"这个进程里没有编译器"的诊断（`InternalDiag::KernelHasNoCompiler`），不崩溃。
- **登记只发生在模块加载阶段**，单线程；加载完成后算子表等冻结（原则 10.5 的算子契约）。

## 5. 编译器按需装载

内核持有一个编译器服务（`src/kernel/include/camel/core/module/compiler_service.h#CompilerService`）：一个读模块源码的加载器，加上一个读 `.cml` 里遍声明的读取器。两样一起由 `camel_install_compiler` 发布，加载器最后发布，所以看见加载器的调用方一定看见读取器。读源码、`.cmo` 旁的 `.cml` 声明、前奏的声明、库的定义图、遍的声明、用 Camel 写的遍，都经它。

- 服务在，直接用；不在，内核向宿主交给它的提供者要，在装载锁下装好、整份发布后才可见。命令行第一次读源码时装；只跑已编译的图的宿主一直用不到。
- 没有提供者（封闭的程序、没有调 `boot()` 的宿主）时，统一给一条诊断"这个进程里没有编译器"（`reportNoCompiler`，码 `KernelHasNoCompiler`，可断言），不是各处各写一个。封闭的程序走不到这些路径：会走到的程序在转译时就被要求打开开放（原则 10.6）。
- `std` 与模块不依赖 `compiler`，需要编译器只经这一个服务。

## 6. 产物与三种形态

每块编成一个位置无关的 OBJECT 库（`camel_layout_<块>_objects`，`cmake/layout-blocks.cmake`），同一批对象出三种产物（`cmake/components.cmake`）：

- **静态库**（`camel-kernel`、`camel-std`、`camel-compiler`，每个模块另有静态库）：供 `std::cpp` 的部署程序静态链接。封闭的程序只调内核的 `camel_install_kernel` 与用到的模块的入口，链接器只取生成的代码调到的内建算子对象；开放的程序另装 `std` 与 `compiler`。生成的 `main` 把静态链进来的模块交给内核登记，静态形态下内核拒绝装载 `.cmo`。
- **`libcamel` 共享库**：三块的全部对象，是宿主的形态；命令行、Python 绑定、各工具与 `.cmo` 链接它。
- **分块共享库**（构建选项 `CAMEL_COMPONENT_SHARED`，默认 OFF；构建脚本的 `-Env CAMEL_COMPONENT_SHARED=ON` 可为一次构建打开而不改选项文件）：`camel-kernel` 一个，`camel-std`、`camel-compiler` 各自只链接它，开发时改动只重链一块。

导出宏按块生成，每块只给自己的对象定义；函数的导出走生成的导出表。门面头 `src/kernel/builtin/include/camel/rt.h`（命名空间 `camel::rt`）是生成的程序包含的唯一一个头，里面只有转发，指向内核与内建算子的函数与类型，包含闭包要小。

## 7. 目录与相邻页

| 要找的 | 在哪 |
|---|---|
| 值、内存、回收 | `src/kernel/core/rtdata`、`mm`、`array`，见 [values-and-memory.cn.md](values-and-memory.cn.md) |
| 算子记录与算子表、资源 | `src/kernel/ops`、`src/kernel/core/operator_*`、`resource_*`，见 [operators-and-resources.cn.md](operators-and-resources.cn.md) |
| 模块、导入、编译单位与缓存 | `src/kernel/core/module`、`src/compile`，见 [modules-and-units.cn.md](modules-and-units.cn.md) |
| 命令行、Python、安装 | `src/tools/camel-cli`、`src/bindings/python`，见 [host-and-install.cn.md](host-and-install.cn.md) |
| 遍的驱动 | `src/kernel/execute` |
| 图的存储与视图、事实 | `src/kernel/graph`、`src/kernel/runtime`、`src/kernel/facts` |
| 解析、名字、类型检查与建图 | `src/parse`、`src/compile`，见 [parse.cn.md](parse.cn.md)、[names.cn.md](names.cn.md)、[typecheck.cn.md](typecheck.cn.md)、[compile.cn.md](compile.cn.md) |
| 各执行器、导出与转译遍 | `src/stdlib/std` 下各目录 |
| 标准库的 `.cml` 与模块 | `src/stdlib/<模块>` |
