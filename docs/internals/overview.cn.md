# 总览：三块、分层与组件地图

这一篇回答：`libcamel` 分成哪几块、谁可以依赖谁、登记与安装怎样组织、产物有哪几种，以及本组各篇各管什么。读者是要加文件或模块、或不知该读哪一篇的人。

## 1. 职责

使用方要的不一样：`std::cpp` 的部署程序要小、只带用到的；命令行与宿主要全部、启动快；扩展库只要一小组稳定的公开接口；带设备运行时的库不该让不用它的部署背上。所以代码按"谁依赖谁、谁可被省掉"切成三块加模块，边界写在一处、由构建强制（原则 14.4、13.2）。

- **内核 `kernel`**（`src/kernel`，无依赖）：值与内存、类型与驻留表、算子记录、图的存储与编辑会话、事实、故障与诊断、模块装载、遍的驱动、剖析器、编译器服务的接口、内建算子。内核是唯一公开的 C++ 接口：C++ 写的遍、后端、导出器、扩展库都只依赖它。内核按名字调用 Camel 函数，经登记的执行器工厂、图调用槽、编译器服务找到实现，不认识 `std` 与 `compiler`。
- **标准核心 `std`**（`src/stdlib/std`，依赖内核）：全部执行器与共用件、检查与打印的遍、转译与导出的遍。
- **编译器 `compiler`**（`src/parse`、`src/compile`，依赖内核）：解析、名字、类型检查、建图，以及编译器服务的实现。编译期只有源码到图（原则 10.1）；进程里有没有它，是封闭程序与开放程序的分界（原则 13.2）。

领域库（`tensor`、`nn`、`onnx`、`tiles` 等）是 `.cml` 加 `.cmo` 的普通模块，不属于三块。

## 2. 边界与接口

**块表** `cmake/components.json` 是唯一的事实：`components`（恰好三行，每个源文件归目录前缀最长的一行或一个模块；`deps` 是代码依赖，`public` 是模块可包含的头的根）；`layers`（只在内核一行，自下而上：`utils`、`core`、`ops`、`graph`、`facts`、`rest`、`builtin`，总是一起链接）；`modules`（根 `src/stdlib`、`test/passes`）；`consumers`（命令行、`camel-cpp`、代码生成、格式化器、语言服务器、剖析器、调试器、Python 绑定，各写直接用到的块与模块）。模块的依赖写在 `add_camel_module` 的 `LINK_MODULES`（`cmake/camel_module.cmake`），不进块表。CMake（`cmake/components.cmake`、`cmake/layout-blocks.cmake`）、两个守卫与 `scripts/gen-registrations.mjs` 都读这张表。

**谁可以依赖谁**：块之间，`std` 与 `compiler` 各自只依赖内核，彼此不见面；模块依赖内核、`std` 与它声明的模块；使用方在最上面。内核内部再分层，每层只用同层与下面的层：`utils` 是与 Camel 无关的基础工具；`core` 是值、类型、内存、上下文、诊断与模块装载；`ops` 是算子记录；`graph` 是图的种类与视图；`facts` 是事实框架；`rest` 是图的存储与编辑会话、执行计划与遍的驱动；`builtin` 是内建算子。加一个文件前先问它最少要知道什么，放在知道得最少的那一层；放高了，下层想用时只能反过来引用。

**依赖反转**：下层需要上层做事时，下层定义接口，上层登记实现。内核按名字调用 Camel 函数，不认识是谁实现的；驱动遍的代码不逐个引用遍；读源码由内核定义装载接口、编译器实现并登记。

**公开头**：内核的 `src/kernel/include` 与 `ops`、`graph`、`facts`、`builtin` 下的 `include`；生成的程序只包含门面头 `src/kernel/builtin/include/camel/rt.h`（`camel::rt`，只有转发）。模块只包含内核与 `std` 的公开头和 `LINK_MODULES` 闭包的头，不含 `compiler`；测试模块（`test/passes`）另可含内核与 `std` 的任何头和 `compiler`。

**登记与安装**：每块与每个模块有自己的登记表与安装入口，没有登记全部的入口，否则静态链接会把全部对象拖进封闭的程序。登记宏一种一个：`CAMEL_PASS_KERNEL`、`CAMEL_EXECUTOR_FACTORY`、`CAMEL_BUILTIN_MODULE`、`CAMEL_GRAPH_CALLER`、`CAMEL_PASS_CALL_OPERATOR`、`CAMEL_FACT_KIND`；`gen-registrations.mjs` 生成并入库登记表，构建时重新生成比对（`--check`）。安装入口为 C 链接、带名字、可重复调用：内核有 `camel_install_kernel`（`src/kernel/runtime/install.cpp`）、`camel_install_builtin`（`src/kernel/builtin/install.cpp`）、`camel_install_kernel_analysis`；`camel_install_std`（`src/stdlib/std/install.cpp`）与 `camel_install_compiler`（`src/compile/src/module_source.cpp`）先装内核三个再装自己的；每个模块一个 `camel_module_create_<名>`。宿主启动入口 `camel::boot()`（`src/stdlib/std/install.cpp`）装内核与 `std`，并把 `compiler` 的提供者 `camel_install_compiler_provider` 交给内核。

**编译器服务** `src/kernel/include/camel/core/module/compiler_service.h#CompilerService`：读模块源码的加载器加读 `.cml` 里遍声明的读取器，由 `camel_install_compiler` 一起发布（加载器最后）。服务不在时，内核向宿主交给它的提供者要，在装载锁下装好、整份发布后才可见；没有提供者时统一经 `reportNoCompiler` 报可断言的诊断 `InternalDiag::KernelHasNoCompiler`，不崩溃。`std` 与模块需要编译器只经这一个服务。

**产物**：每块编成位置无关的对象库，出三种产物——静态库（供 `std::cpp` 部署程序；封闭的程序只调 `camel_install_kernel` 与用到的模块入口，静态形态内核拒绝装载 `.cmo`）、`libcamel` 共享库（宿主形态，三块全部对象）、分块共享库（选项 `CAMEL_COMPONENT_SHARED`，开发时只重链一块）。导出宏按块生成，函数导出走生成的导出表。

**进程级设施**（`src/kernel/include/camel/utils/`）：模块是单独的共享对象、Windows 动态库不导出变量，头文件里的静态变量会每个对象各得一份，所以进程只该有一份的东西（`runOnce` 的一次性初始化、控制台的锁与输出通道、日志阈值、`BigStackThread`）存储在 `libcamel`，经导出函数读写。日志宏在级别关着时不求值参数，`DEBUG`/`TRACE` 在发行构建为空；`ASSERT` 在 `NDEBUG` 下为空，`GUARD(condition, reading)` 在所有构建里都在，失败报告值与界。跨平台比特一致的随机（`philox.h`、`random.h`）与只增表（`append_only_table.h`）也在这里，用法见 [values-memory.cn.md](values-memory.cn.md)、[operators.cn.md](operators.cn.md)。

## 3. 不变式

1. `src/`、`test/passes/` 下每个有 C++ 源文件的目录恰好归一块、一个模块或一个使用方；块名、模块名、使用方名唯一，块依赖与 `LINK_MODULES` 无环（`scripts/check-layer-includes.mjs`）。
2. 内核只包含内核且按层只含同层与下层；`std` 只含 `std` 与内核；`compiler` 只含 `compiler` 与内核；模块与使用方按上述公开头与 `uses` 闭包（同一守卫）。
3. 内核与 `std` 的文件（注释之外）不出现 `camel::compile`、`camel::parse`（同一守卫）。
4. 每个单位的未定义符号由其依赖闭包、系统库或第三方库定义，内核的只能由内核定义（`scripts/check-layer-symbols.mjs`）。
5. 各登记的写法由 `check-pass-kernel-registrations.mjs`、`check-executor-factory-registrations.mjs`、`check-builtin-module-registrations.mjs`、`check-pass-call-operator-registrations.mjs`、`check-fact-kind-registrations.mjs` 守；入库登记表与重新生成的一致。
6. 内核到 `std`、`compiler` 的一切联系只经登记表、图调用槽与编译器服务；登记在模块加载阶段单线程完成，之后算子表冻结。
7. 违例按基线计数（`scripts/guards-baseline.json`，`scripts/guards.mjs` 汇总），只许减不许增。
8. 进程级状态只有一份、存储在 `libcamel`；头文件不放有状态的静态变量。
9. 关着的诊断读数不改变程序的输出与顺序，开关只来自命令行与遍的参数（原则 10.3），诊断不进标准输出。
10. `ASSERT` 表达"我相信"，失败只损失诊断；`GUARD` 表达"我依赖"，失败意味着未定义行为；两者不混用。发行构建不带仅供调试的钩子。

## 4. 组件地图

各篇自下而上：

- [architecture.cn.md](architecture.cn.md)：贯穿各篇的约束，即哪几件事只许有一处、守护、规模、头文件、命名空间；不属于某一层。
- [values-memory.cn.md](values-memory.cn.md)：值的表示、内存与回收；最下层。
- [operators.cn.md](operators.cn.md)：算子记录与表、资源与效应声明。
- [graph-store.cn.md](graph-store.cn.md)：图的冻结布局、草稿、编码、版本、提交检查、来源追踪。依赖值与算子。
- [facts.cn.md](facts.cn.md)：从图推出的一切。依赖图存储与算子。
- [exec-relation.cn.md](exec-relation.cn.md)：从图算出执行关系，缓存为执行计划，供各后端复用，语义以图为准。依赖事实。
- [nvm.cn.md](nvm.cn.md)：参考语义执行器。[fvm-jit.cn.md](fvm-jit.cn.md)：字节码与机器码。[prl.cn.md](prl.cn.md)：并行调度，建在 fvm 上。三者依赖执行关系。
- [frontend.cn.md](frontend.cn.md)：解析、名字、类型检查、建图（`compiler` 块）。
- [modules-units.cn.md](modules-units.cn.md)：模块、导入、编译单位与缓存。依赖前端与图存储。
- [passes-rewrite.cn.md](passes-rewrite.cn.md)：遍的驱动、重写引擎、宏求值、优化遍。
- [transforms-tiles.cn.md](transforms-tiles.cn.md)：变换、求导与目标库。依赖遍与重写。
- [host-tools.cn.md](host-tools.cn.md)：命令行、Python 绑定、安装、工具、剖析与诊断读数；最上层。

依赖只自下而上，上层可经登记表使用实现，下层不引用上层。

## 5. 与相邻组件

规则出处：[../design-principles.cn.md](../design-principles.cn.md)（8.8、13.2、14.4）；[../design/modules/README.cn.md](../design/modules/README.cn.md)。
