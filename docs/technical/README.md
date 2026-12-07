# Camel 技术文档

本目录为 Camel 编程语言的**技术文档**集合。Camel 是一种**以图为核心**的新型编程语言：程序被表示为图中间表示（GIR），计算由图的调度与执行完成，并行性由依赖关系隐式表达。

## 文档索引

| 文档 | 说明 |
|------|------|
| [语言参考](../language/README.md) | **Camel 语言参考**（在 `docs/language/**`：词法、类型、执行模型、表达式、语句、文法概要） |
| [01_overview.md](01_overview.md) | 项目总览、设计哲学与核心概念 |
| [03_trees_and_structures.md](03_trees_and_structures.md) | 各种树与中间结构详解（CST、AST、GCT 及 GIR 视图） |
| [04_compilation_pipeline.md](04_compilation_pipeline.md) | 编译流水线：从源码到图与字节码 |
| [05_graph_ir.md](05_graph_ir.md) | 图中间表示（GIR）详解 |
| [06_runtime_and_execution.md](06_runtime_and_execution.md) | 运行时、虚拟机与调度器 |
| [07_jit_architecture.md](07_jit_architecture.md) | FastVM JIT 模块架构设计 |
| [08_fastvm_bytecode_semantics.md](08_fastvm_bytecode_semantics.md) | FastVM 字节码执行语义（BRCH/JOIN 等与解释器一致约定） |
| [09_operator_registration.md](09_operator_registration.md) | 算子注册：OperatorGroup 与类型解析器、URI 格式与 Executor 分派、纯度等语义性质登记、全局内置模块与 `.cmo` 模块的注册流程 |
| [10_source_mapping_and_debug_locations.md](10_source_mapping_and_debug_locations.md) | 源码映射、Origin 派生链，以及 GCT/GIR/Runtime 如何回到源码区间 |
| [11_semantic_models_and_reverse_mapping_foundation.md](11_semantic_models_and_reverse_mapping_foundation.md) | AST/GCT/GIR 节点语义、层间 lowering、基础缺口审计与相对精确逆映射底座 |
| [12_namespace_convention.md](12_namespace_convention.md) | **命名空间规范**：路径与命名空间映射、别名约定、新代码规则及迁移状态 |
| [16_inline_rewrite_algorithm.md](16_inline_rewrite_algorithm.md) | `std::cxx::inline` 重写算法、SCC 调度、Graph API 协作与不变量 |
| [17_graph_rewrite_api_contracts.md](17_graph_rewrite_api_contracts.md) | Graph 重写 API 契约：事务边界、可写域、内联入口规则与验证器约束 |
| [18_sync_control_semantics.md](18_sync_control_semantics.md) | 同步控制语义解读：`BRCH/GATE` 分工、`EXIT` 锚点规则与后端契约 |
| [19_tail_call_optimization.md](19_tail_call_optimization.md) | 尾调用优化（TCO）：以 NodeVM 为主的机制说明（拓扑、判据、帧与尾调路径）；附录含 FastVM 对照 |
| [21_gcgraph_runtime_bridge.md](21_gcgraph_runtime_bridge.md) | `GCGraph` 运行时桥接层：compile/runtime graph 分层、materialization 入口与过渡形态 |
| [22_gcgraph_native_layout.md](22_gcgraph_native_layout.md) | `GCGraph` / `GCNode` 原生布局：只读运行时图规则、节点标识与索引宽度、统一节点块与边区、分支臂区、两阶段 materialization |
| [23_gc_runtime_lifetime.md](23_gc_runtime_lifetime.md) | 运行时 GC 生命周期模型：四个分配域及其所有权、可增长的程序空间、追踪契约、根来源、安全点、写屏障与外部资源契约 |
| [24_gc_verification_guide.md](24_gc_verification_guide.md) | GC 验证指南：测试组织、`std::gc::*` 遍、环境变量开关、标准验证命令、分阶段检查与故障排查 |
| [25_tensor_stack_and_onnx_export.md](25_tensor_stack_and_onnx_export.md) | Tensor stack design: typed kernels, single operator registry (OpDef), refined TensorType, graph optimization, ONNX export, benchmark harness |
| [26_autodiff_as_graph_rewrite.md](26_autodiff_as_graph_rewrite.md) | Automatic differentiation as graph rewriting: pullback transform, derivative registry, tree models and optimizers |
| [27_entry_parameters_and_pure_export.md](27_entry_parameters_and_pure_export.md) | 带参数的 `main`：入口图的参数、从外部绑定实参、未导入模块的遍，以及对纯程序执行 `onnx::export_model` |
| [28_generic_functions_and_type_functions.md](28_generic_functions_and_type_functions.md) | Generic functions (`::<T>`) as subgraph templates instantiated per set of argument types; type declarations with parameters as type functions |
| [29_nullable_and_fallible_values.md](29_nullable_and_fallible_values.md) | `T?` and `T!`: where the one-bit tag lives, `??` / `!!` / `->` / `match` patterns as branches, the `return` of an error value as an exit, and the questions left to the language author |
| [30_diagnostics_reporting.md](30_diagnostics_reporting.md) | 诊断报告：诊断携带的字段、可机器应用的改法（`data.fixes`）与哪些码带改法、文本形式、一次编译报告多个错误、运行期故障、警告、诊断目录、选第一批码的审计，以及留给语言作者的问题 |
| [31_map_and_set.md](31_map_and_set.md) | The built-in `Map<K, V>` and `Set<T>`: the two implementation routes and the one taken, key types, key order, the run-time table and how the collector traces it, the operators, typed JSON decoding, measurements, and the questions left to the language author |
| [32_semantic_query_layer.md](32_semantic_query_layer.md) | How a tool asks the compiler about a source text by position: the syntactic index, the facts the builders report to a recorder, the join, generic instances and overloads, what is available in text with errors, rename, and the measured cost |
| [33_fault_isolation.md](33_fault_isolation.md) | The fault-isolation operator `attempt`: its type and graph form, which faults it isolates, how each back end returns to the boundary and what is restored, parallel siblings, release of external resources when a run ends, and the questions left to the language author |
| [34_handwritten_parser.md](34_handwritten_parser.md) | 手写的词法分析器、解析器与具体语法树：两条排版规则（尖括号紧贴、换行结束语句）、文法判定表、错误恢复、与 ANTLR 解析器的差分结果、性能数据 |
| [35_debugger.md](35_debugger.md) | The debugger `camel-db`: the source view and the graph view of a stopped program, line and node breakpoints and steps, the stack on both back ends, variables by source name, faults, the execution observer in the schedulers and its cost, the Debug Adapter Protocol coverage, and the questions left to the language author |
| [36_gc_handle_rules.md](36_gc_handle_rules.md) | Handle rules: what C++ code (operators, schedulers, passes) may do with run-time objects under a collector that moves them: safepoints, roots and `RootHandle`, write barriers, foreign resources and finalizers, the audit of the repository, and the safepoint-poisoning mode that finds violations |
| [39_loops.md](39_loops.md) | Loops: the `do` form, the AST and GCT nodes, the LOOP node and its capture twins, storage and checks, `LoopView`, how each back end runs it (native on nvm and in the macro evaluator, the private lowering to tail recursion on fvm/jit by default and on prl and cpp, a native fvm instruction under a debugger, refusals in ONNX and autodiff), the recursion limit, timings |
| [40_graph_facts.md](40_graph_facts.md) | Graph facts: the three classes of information, kinds and their registration (`core.*`; `tiles.*` reserved to Tiles), the store and its stamps (lineage and serial standing in for GraphId and Revision), how rewrites make facts stale, the core's kinds, `camel inspect --facts`, the persistence hooks; and how operators that read graphs see the program's own graphs |
| [41_resources_and_definitions.md](41_resources_and_definitions.md) | Resources and definition graphs of operators: what an operator touches (variables, objects, foreign objects, ambient state; regions; modes; the result's aliasing), its registration and checks, the declarations of today (variables, assignments, I/O, generators, Tiles), the per-node query, footprints, aliasing, conflicts and orderings for a scheduler, `core.resources`; definition graphs: declaring, building (a library compiled on its own, pinned graphs, the checks, recursion, content hash), expanding, the tensor definitions and the tests against the kernels |
| [42_enums.md](42_enums.md) | Enums (`type E = enum { ... }`): the three variant shapes, construction with a qualified variant, `match` as a tag test and field extraction, generics and recursion, the type/decl/instance split and interning, the run-time `Variant` object and how the collectors trace it, printing and equality by content, the four schedulers and the translation passes that refuse an enum |
| [43_rows_labels_and_keys.md](43_rows_labels_and_keys.md) | `take` rows (shape, copy, bounds, scatter-add reverse, ONNX `Gather`), `one_hot`, the integer-label overload of `softmax_cross_entropy` (same value and gradient as one-hot), and the pure Philox4x32-10 keyed random (`key`, `split`, `permutation`, the `{ hi, lo }` Key layout, determinism in all schedulers and `std::cpp`), with its verification and open questions |
| [44_values_with_several_writings.md](44_values_with_several_writings.md) | Values with several writings (graph store step 7): the log of equivalences as a column of the graph, the executable state, classes per permission context, congruence closure, rules and saturation with count budgets, extraction by cost, the driver gate, and what is left open |
| [45_graph_module.md](45_graph_module.md) | The module `graph`: a program as a value. Handles, reads, transactions, function to function, passes written in Camel, and the differential tests against the C++ passes |
| [47_command_line_over_environment.md](47_command_line_over_environment.md) | 行为从命令行来，不从环境来：GC 与集合树的 21 个开关如何变成选项、--coll/--gc-stress/--gc-check 的取值写法、迁移代价（poison sweep 3508 → 3054）与那片没有人钉住的用例 |
| [46_rules.md](46_rules.md) | Rules (graph store step 8): `rule` as a pair of functions and the `Rule` value it declares, rule sets as `Rule[]`, the scheduling combinators of `lib/rules/rules.cml`, the module `rewrite` (`rewrite`, `run`, `saturate`, `extract`, `check`) and the cost a run reports, compiling a rule to the engine, the check a rule passes before it enters a library, and what is left open |
| [50_pyplot_cpython_init.md](50_pyplot_cpython_init.md) | `pyplot` 的 CPython 初始化能否推迟到首次 `plot`：`cmo_load` 的数字、边际导入测量、为什么导入期错误码与“第一个初始化者”设置使推迟可见，以及需要作者裁定的 P1/P2 |
| [57_python_bindings.md](57_python_bindings.md) | Python 绑定：从 Python 调用 Camel 模块的导出函数，数组经 DLPack 零拷贝进出（地址、时间、内存三处实测），诊断与故障按位置映射成 Python 异常，以及 `pip install` 装出来的 wheel 与一个示例 |
| [58_install_cxx_runtime.md](58_install_cxx_runtime.md) | 安装自带 C++ 运行时：`$ORIGIN` rpath 的两条入口与 `libs/libstdc++.so.6` 的复制规则（链接解析在发行版目录里就不复制）、为什么"运行时太旧"只能由 `bin/camel` 启动器在加载前说出（GLIBCXX 版本要求在 `main` 之前解析，实测七行加载器报错、程序一个字都没跑）、用户看到的两句话与退出码 1、`libs/` 增加 23.9 MB，以及哪些工具没有被包住 |
| [gir-interchange.md](gir-interchange.md) | GIR 导出：`std::gir` / `rgir` / `jgir` / `agir` / `argir` 的格式与分工，以及供编辑器消费的 JSON 版本 1 |
| [optim.md](optim.md) | 模块 `optim`：用 Camel 写在 `tree` 上的优化器（`sgd` / `adam` / `adamw` / 学习率表，纯函数 `init` / `update`），一步的逐叶算术与原生路径逐位一致，与 `nn` 的对照测试，以及挡住删除 C++ 优化器的缺口 |
| [jit/README.md](jit/README.md) | FastVM JIT 实现级注解的目录索引 |
| [jit/bytecode-to-asm.md](jit/bytecode-to-asm.md) | JIT 字节码到机器码翻译注解：槽模型、调用约定、逐条字节码经 MIR（V* 虚拟寄存器）与寄存器分配生成 x64 汇编 |
| [jit/optimization-architecture.md](jit/optimization-architecture.md) | JIT 基础优化与架构改进方案：发射时状态、发射缓冲（MIR）与优化 pass、完整 MIR 三层方案 |


## 相关文档（docs 目录）

- [../language/README.md](../language/README.md) — **语言参考（详细版）**：按主题分章，含大量示例
- [../setup.cn.md](../setup.cn.md) / [../setup.en.md](../setup.en.md) — 开发环境配置
- [../cli.cn.md](../cli.cn.md) / [../cli.md](../cli.md) — CLI 使用说明
- [../debugging.cn.md](../debugging.cn.md) / [../debugging.en.md](../debugging.en.md) — 调试 Camel 程序（命令行与 VS Code，单步在 Camel 里的含义）
- [../../src/tools/debugger/README.md](../../src/tools/debugger/README.md) — 调试器（camel-db）的 Web 界面与按类型断点 API（libcamel `DebugBreakpoint`）
- [../Camel.asdl](../Camel.asdl) — AST 结构定义（ASDL 格式，实现用）

## 术语速查

- **CST**：具象语法树（Concrete Syntax Tree）
- **AST**：抽象语法树（Abstract Syntax Tree）
- **GCT**：图构造树（Graph Construct Tree）
- **GIR**：Graph IR，图中间表示
- **FastVM**：基于字节码的线性调度虚拟机
- **NodeVM**：基于图节点直接遍历的线性调度器
- **Taskflow**：基于 DAG 的并行调度器

