# Camel 编译器启动耗时剖析（2026-11-29 测，develop 顶 ea778b18ec 的 Release 构建）

只测量，没有改源码、没有构建。被测物：容器 `camel-lanes` 内 `/work/dm/eval/out/latest/bin/camel`（Release，`Camel v0.2.49`）。临时文件在 `/work/dm/scratch-startup/`。

## 0. 测量条件与可信度

- 机器是共享的：测量全程 `uptime` 的 load average 为 14 到 22（18 核），所以中位数被严重抬高、方差很大（同一条命令的中位数 40 到 100 ms 不等）。下面凡写“下限”的数，都是 20 到 60 次重复里的最小值，它最接近安静机器上的读数，真实安静机器上应当略高于它（估计高 0 到 30%）。中位数与最大值另列，只作噪声说明。
- 容器里没有 perf、strace、ltrace、valgrind，也不能装包。可用的是：`--time-phases`（JSON 阶段表）、`LD_DEBUG=statistics`、gdb（只用作取样器）、`getrusage`。
- 取样方法（因为没有 callgrind）：gdb 在 `main` 断点处触发一个标志文件，外部脚本再在 0 到 45 ms 内随机延迟后给进程发 SIGINT，取 45 层回溯，共 300 次，其中 109 次落在 camel 用户代码里。这是粗略的“穷人剖析器”，只用于看热点的相对占比，不是精确的 callgrind 包含时间表。已知偏差：信号倾向于停在系统调用边界，所以样本里 `clock_gettime` 占 9% 是假象（实测每次 1.3 微秒，整个运行只有 22 个阶段，远小于 0.1 ms），应忽略；另外 gdb 启动期间的加载器阶段样本被丢弃，因此样本偏向进程较晚阶段，不覆盖 `main` 之前。
- 没有旧构建可对照，回归判断靠阅读仓库历史推算（见第 5 节）。

## 1. 端到端的拆分（空程序 `func main() => int { return 0 }`，`std::nop`）

| 层 | 下限 | 中位（高负载） | 说明 |
|---|---|---|---|
| `/bin/true`（进程创建基线） | 1.3 ms | 3.4 ms | 参照 |
| `camel`（启动脚本）+ `std::nop` 的整次运行 | 约 54 ms | 约 100 到 137 ms | 墙钟，含脚本 |
| `camel.real` 直接运行 | 35 到 38 ms | 70 到 100 ms | 去掉脚本 |
| 进程内 `total_ns`（`--time-phases`） | 27.7 ms | 35 到 104 ms | 从 `main` 到析构结束 |
| `camel.real --version` | 7.6 到 8.2 ms | 11 到 13 ms | 不编译任何东西 |
| `camel-pr --help`（链接同一 libcamel.so、`main` 近乎为空） | 5.4 ms | 11 ms | 度量“载入 libcamel + 静态初始化” |
| `std::nvm` 替代 `std::nop` | 进程内 30.1 ms | 34.3 ms | 比 `std::nop` 多约 2 ms，其中 pass 阶段本身 0.46 对 0.13 ms |

由此得到的分解（均为下限，单位 ms，空程序，`std::nop`）：

| 项 | ms | 占端到端（脚本入口，约 50） | 依据 |
|---|---|---|---|
| A. 启动脚本 `bin/camel`（shell 守卫） | 约 6 到 19（同一时刻成对测量，中位差 31） | 12% 到 35% | 成对交替跑 60 次：`--version` 脚本 29.7 对真身 11.9（下限差 18），空程序脚本 54.0 对真身 35.0 |
| B. 序言（prelude）每次运行都编译 | 17.7 | 约 35%（占进程内 64%） | 见第 3 节 |
| C. 进程创建、载入 22 MB 的 libcamel.so、静态初始化 | 约 4 | 8% | `camel-pr --help` 5.4 减 `/bin/true` 1.3 |
| D. `context` 阶段的内建模块加载 | 2.2 到 2.3 | 4.5% | `startup` 阶段下限 4.2，其中 `builtin_module` 2.22 |
| E. `startup` 里 `main` 之后其余部分（参数解析、`ScopedRuntime`、打开文件） | 约 1.8 | 3.6% | 4.2 − 2.34(context) − 0.06(mm_init)；`--version` 比 `camel-pr` 多 2.2 与之相符 |
| F. 入口模块 parse/declare/gir | 0.29 + 0.10 + 0.03 + 0.40 | 1.6% | |
| G. encode、pass、teardown | 0.30 + 0.13 + 0.43 | 1.7% | `teardown` 在 import 越多时略升（tensor 0.71，nn 0.53） |
| H. 进程退出时卸载 28 MB 常驻内存等（进程内之外） | 约 2 到 3 | 约 5% | 真身整次 35 到 38 减进程内 27.7 再减 C 的一部分，只能粗估 |

注：各阶段下限不同时出现，所以 B+D+E+F+G 之和（约 24.7）小于进程内下限 27.7，差额是阶段之间的空隙。

页面错误：空程序 3057 次缺页（`ru_minflt`，对比 `--version` 687、`camel-pr` 471、`/bin/true` 53），用户态与系统态 CPU 约 3:1 到 2.7:1。在 WSL2 上缺页很贵，因此“少碰内存页”本身就是启动成本的一部分（常驻内存峰值 28.3 MB）。

## 2. 动态链接与 `main` 之前

- `LD_DEBUG=statistics`：加载器总计 1.2 到 1.5 百万周期（约 0.4 到 0.5 ms，3.0 GHz），其中重定位占 68% 到 75%（6338 次符号重定位，4338 次来自缓存，11818 次相对重定位），载入对象占 13%。所以动态链接本身不是问题。
- `camel.real` 只链接 libcamel.so、libstdc++、libm、libgcc_s、libc，不会载入 libonnxruntime.so.1（29 MB）。导入 `onnx` 时只 `dlopen` 一个 1.9 MB 的 `onnx.cmo`，没有拉 onnxruntime。
- libcamel.so 22 MB，有 42 个翻译单元带 `_GLOBAL__sub_I_*` 静态初始化（`rule_index.cpp`、`rulesets.cpp`、`opt.cpp`、`macro.cpp`、`specialize.cpp`、`pass_declarations.cpp`、`facts.cpp` 等；清单见 `nm -C libcamel.so | grep _GLOBAL__sub_I`）。`.init_array` 只有 44 项，`.rela.dyn` 17.5k 条，`.rela.plt` 9.4k 条。没有分析器就无法把约 4 ms 的“载入 + 静态初始化 + 缺页”再拆开；`camel-pr` 那一行把它们作为整体量出来了：约 4 ms。要拆需要在构建机上用 `perf` 或 callgrind 跑 `camel-pr --help`（建议排给有构建权的一方，不是本轮可做的）。

## 3. 进程内的阶段（`--time-phases`，下限 / 中位，20 次，单位 ms）

空程序，`std::nop`（总计 27.7 / 104，噪声大）：

| 阶段 | 下限 | 说明 |
|---|---|---|
| startup | 4.20 | 其中 mm_init 0.06；context 2.34，其中 builtin_module 2.22 |
| parse（入口） | 0.29 | |
| compile（入口，含序言） | 19.29 | 下面是它的组成 |
| ├ parse 序言 | 4.31 | 67 KB，5460 个 AST 节点（含 types） |
| ├ gct 序言 | 8.09 | 其中嵌套：resolve types 0.21，parse types 0.77，gct types 0.89，declare types 0.24（共 2.1，是序言 `import ... from types`）；序言自己的 gct 约 6.0 |
| ├ （counting，只为统计节点数） | 0.25 | 见第 4 节 |
| ├ declare 序言 | 5.30 | 全部是对约 250 条无函数体声明做 `declareNativeOperator` |
| ├ 入口 gct / declare / gir | 0.10 / 0.03 / 0.40 | |
| encode | 0.30 | |
| pass | 0.13（nvm 0.46） | |
| teardown | 0.43 | |

计数器：`ast.nodes` 5460、`gct.nodes` 1955、`graph.nodes` 3、`modules` 3（入口 + 序言 + types）。即：一个空程序，编译器里 99% 的图/树工作是在序言上做的，用户程序的节点数是 3。

序言本身：`src/stdlib/prelude.cml` 67280 字节，1284 行，约 257 个 `func` 声明、241 个 `#op`、46 处 `when`；每次运行都从头 parse、建 GCT、declare。

我做的二分实验：把序言复制到 `scratch-startup/sl/stdlib`，用 `-L` 指过去，删掉所有注释行（67280 → 20321 字节，少了 70%）：`parse:prelude` 下限 4.35 对 4.47（原版），`gct`、`declare` 也无差别。结论：序言的 parse 成本与注释和字节数无关，成本在 AST/GCT 的节点数与每节点开销，而不是词法分析。

导入模块的增量（下限，相对空程序 27.7）：

| 程序 | 进程内总计 | 增量 | 构成（下限） |
|---|---|---|---|
| `import { sum } from tensor` | 36.9 | +9.2 | `cmo_load:tensor` 2.48（dlopen 2.3 MB 的 tensor.cmo + `mod->load()`）、解析 `tensor.cml`（30 KB）0.80、其 gct 0.64、declare 0.54；入口 gct 5.11 含这些；`tensor` 缺页与符号重定位也在其中 |
| `import nn` | 32.7 | +5.0 | `cmo_load:nn` 2.43（415 KB），`nn.cml` 2.4 KB 几乎免费 |
| `import onnx` | 30.3 | +2.6 | `cmo_load:onnx` 1.52（1.9 MB），`onnx.cml` 8.4 KB 的 parse/gct/declare 共 0.9 |

所以导入库的代价主要是 `dlopen` 一个 `.cmo`（1.5 到 2.5 ms，随 .cmo 大小增长不明显，主要是 `mod->load()` 里逐算子注册）加其 `.cml` 声明文件的 parse/gct/declare（与文件大小成正比，约 0.03 ms/KB）。与序言相比是小头。

### 序言内部的热点（gdb 取样，109 个有效样本，下面是“包含”占比，约等于占运行总时间的比例）

- 108/109 在 `runCommand`；92（84%）在 `Context::checkPreludeDeclarations` 之内，即序言占了几乎全部用户态时间；与阶段表（序言 17.7 / 27.7 = 64%）有出入，原因是取样偏向较晚阶段，应取阶段表为准，取样只看序言内部的相对形状。
- 序言内部：`buildConstructionTree`（GCT 构建）49 个样本，占序言的 53%；其中 `visitFuncDecl` 25、`visitFuncData` 19、`visitFuncType` 12（构造并驻留 `FunctionType`：`FunctionType::Parts` 拷贝、`SymbolTable::intern` 字符串哈希，`allocTypeStorage`）。
- `readSource`（parse）21，即 `ast::Builder::visitProgram → visitDecl → visitFuncDecl`，ANTLR 之后的 AST 构建占了几乎全部，ANTLR 解析本身在样本里几乎看不见。
- `gir::Builder::declareModule` 25，其中 `declareNativeOperator` 21，其中 `whenOf*`/`evaluateWhenCondition`/`separateWhenConditions` 11（约 10% 总样本，折合 2.5 ms 左右）：这是对同名泛型重载两两比较 `when` 条件，每次探测都 `instantiateGeneric` 去实例化谓词函数体（`createCompileGraph`、`buildFuncBody`、`DraftGraphBuilder` 构造都出现在栈里）。
- `OriginTable::create` / `derive` / `setOriginFromAst` 约 9 个样本（8%）；叶子里 `std::vector<OriginRecord>::_M_realloc_append` 4 个，即来源表在不断倍增扩容并搬运带 `std::string` 与 `std::vector` 的记录。
- 内建模块（context 阶段）：`registerBuiltinDerivatives` → `DerivativeRegistry::setRule` → `OperatorTable::intern` → `Registry::intern`（字符串哈希入表）；`BasicBuiltinExecutor` 构造中建大哈希表（逐节点 `operator new`）；`GlobalsBuiltinModule` 构造里 `getGlobalOperatorGroups()` 重建所有算子组。只有 7 个样本，只能定性。

## 4. 从源码找到的重复工作（file:line，相对 `/work/dm/eval/src`）

1. `compile/src/gir/builder_modules.cpp:661`：`for (auto &group : unit_->nativeOperators) { if (group.name != name) continue; ... }`。每个无函数体声明都线性扫描整个已声明算子组列表，只为找同名的那个组，约 250 次声明对约 150 个组，是字符串比较的 O(N·M)；`:760` 处另一处同样的扫描。组内 `:663` 起，同名的每条已有规则又逐一 `signaturesCanAgree`，对 `when` 重载还走 `separateWhenConditions`（`:687`），即同名 k 条重载做 O(k²) 次谓词探测，每次探测实例化谓词函数体。这是 declare 序言 5.3 ms 里最可观的一块（样本里约 10%）。
2. `compile/src/gir/builder_modules.cpp:483-499`：对序言的每一条声明，都 `context_->importModule("")`（走 `getBuiltinModule("")` 的 `unordered_map::find`）、构造一个 `Reference(name)`（`Reference::parse` 按分隔符切分字符串，样本里出现过 `Reference::Reference`）、`getNativeEntity`，再遍历该名字的整个算子组 `resolvers()` 比较 URI：对同名重载多的运算符（`+`、`-`、`*`、`len` 等，每个有十来个到几十个重载）是 O(n²)。`:772-775` 对内建模块同样重复一遍。
3. `kernel/include/camel/core/source/manager.h:189-192` 和 `:270-273`：`OriginTable::reserve` / `reserveOrigins` 有，但全仓库没有一处调用（`grep reserveOrigins|origins().reserve` 在 compile 与 kernel 里无命中），所以 `OriginTable::create`（`kernel/core/source/manager.cpp:247`）靠 `std::vector<OriginRecord>` 倍增扩容，每次搬运带 `std::string label` 与 `std::vector inputs` 的记录。序言与 types 的 7415 个 AST+GCT 节点每个都创建来源记录，另有 `registerGctSemantic`（`compile/src/gct/builder.cpp:418, 475, 703`）为每条语句登记语义部件。这些调试与错误定位用的来源数据，在序言（以及标准库的所有模块）里几乎从不被读。
4. `compile/src/module_source.cpp:176-189`：`if (camel::utils::phase::enabled())` 里的 `(counting)` 阶段遍历整棵 AST 与 GCT 去数节点（`countNodes`，样本里 `AbstractTreeNode::traverse<countNodes>` 出现过）。注意 `main.cpp:425` 的 `phase::enableRecording()` 在每次运行里都把 `enabled()` 打开（注释说“从这里起一直记录”），所以不带 `--time-phases` 也会白数一遍，实测 0.25 ms（序言）；入口模块再加一点。
5. 序言每次运行重新读取、重新 parse、重新 GCT、重新 declare（`kernel/core/context/context.cpp:826-868` `checkPreludeDeclarations`，由 `kernel/core/module/userdef.cpp:123` 在每个上下文的第一个模块编译时调用）。内容在一次安装里不变，但没有任何缓存。标准库的 C++ 模块有 `.cmo`，序言这个纯 `.cml` 声明文件没有对应物。
6. `stdlib/std/builtin/modules/globals.cpp:2375-2410` 与 `:2389-2410`：`GlobalsBuiltinModule` 构造里每个上下文重建 `getGlobalOperatorGroups()` 与 `getCollectionOperatorGroups()`，再对每个全局组在集合组里 `std::find_if` 线性找同名组（O(n·m)）；`registerBuiltinOperatorTraits()`（`stdlib/std/builtin/executors/builtin.cpp:531`）与 `registerBuiltinDerivatives()`（`stdlib/std/builtin/operators/derivative.cpp:730`，进程内只一次）把每个算子 URI 字符串驻留进 `OperatorTable`/`Registry`（`kernel/core/operator_table.cpp:242`）。这是 `builtin_module` 2.2 ms 的来源，我没有拆到函数级，数字只有总数。
7. 没有找到：启动期的正则编译（`std::regex` 一类，源码中没有出现在启动路径上）、嵌入文本的重复 parse（标准库是磁盘文件，不是嵌入字符串）。

## 5. 回归判断

负责人记得“简单用例端到端约 20 ms”。现在空程序整次运行（经脚本）下限约 54 ms（同机成对测，load 约 20），中位数约 100 ms，大约是 2.5 到 5 倍。三个可以从历史查实的原因，排序如下：

1. 序言每次运行都编译（最大头）。`git log -S"checkPreludeDeclarations"`：该机制由 6532c872da（2026-10-27，“The prelude's declaration file is read with every program”）引入。引入当天序言文件（当时叫 `docs/handover/stdlib/prelude.signatures.cml`）为 18954 字节；2026-11-23 为 58635 字节；今天 67280 字节，也就是一个月内增长到 3.5 倍，而每个程序都要为它付 parse + gct + declare。按现在序言的 17.7 ms 与大小成比例推回 19 KB，当时约 5 ms，进程内约 15 ms，加上脚本以外的进程开销约 8 ms，整次约 23 ms，与“约 20 ms”吻合。所以回归的主因是“序言每次编译”与“序言变大”的乘积，不是某一次提交。
2. 启动脚本 `bin/camel`（2026-11-04 起，338fd5024e “The install answers a too-old C++ runtime ...”）：每次运行先 fork 约 5 个子进程（`command -v`、`readlink -f`、`dirname`、`cd … && pwd -P` 的命令替换、`ld.so --list`），再 `exec`。实测下限增加 6 到 19 ms，同一时刻成对中位差约 31 ms（高负载下，每个 fork 都被调度延迟放大）。
3. 其余是缓慢增长：`libcamel.so` 22 MB、`.cmo` 数量、算子数量带来的载入、静态初始化与 `builtin_module`（2.2 ms）。

## 6. 排序后的启动成本与最便宜的改法（下限 ms，占经脚本的端到端约 50 ms，不含代码）

| 序 | 成本 | ms | 占比 | 最便宜且不改行为的改法 |
|---|---|---|---|---|
| 1 | 序言每次 parse+gct+declare | 17.7 | 35% | 方案 a（便宜、立刻能做）：用第 4 节第 1、2、3、4 条把序言的 declare 从 5.3 ms 与 gct 从 6.0 ms 里各削掉 30% 到 40%，合计约 4 到 5 ms。方案 b（改动大但收益最大，约 12 到 14 ms）：像 `.cmo` 一样把序言声明完成后的状态缓存，需要序列化 GCT 或声明表，落点是 `kernel/core/context/context.cpp:826 checkPreludeDeclarations`；这是设计级改动，要先立项，不属于“最便宜”。 |
| 2 | 启动脚本的 shell 守卫 | 6 到 19 | 12% 到 35% | 在 `scripts/cxx-runtime-guard.mjs`（`:113-125`、`:149`、`:181`；产物 `out/latest/bin/camel:35-37, 59, 88`）里：路径解析改用 shell 内建（`${self%/*}`、`cd`、`pwd -P`，只在 `[ -L "$self" ]` 时才 `readlink -f`），去掉 `command -v`、`dirname` 的子进程；`ld.so --list` 那一次检查只在第一次运行时做并在安装目录写一个标记文件，或者改成先 `"$binary" "$@"` 看返回码 127 再诊断（要权衡：不再 `exec` 会让父进程多存活一个 shell，超时杀进程要杀进程组）。前者行为不变，约省 4 到 8 ms。 |
| 3 | 载入 libcamel + 静态初始化 + 缺页 | 约 4 | 8% | 先用 `perf`/callgrind 对 `camel-pr --help` 拆开（容器里没有工具）。不用工具也能做的：链接选项 `-Wl,-z,now` 与预链接对 0.4 ms 的加载器时间收益很小；缺页多是 22 MB 映像与 28 MB 常驻，减页要靠 4、5 项。暂不建议动。 |
| 4 | 内建模块加载 `builtin_module` | 2.2 | 4.5% | 第 4 节第 6 条：每个上下文重建全局算子组的两次线性 `find_if` 改成按名的哈希索引；`OperatorTable`/`Registry` 的 `intern` 先 `reserve` 桶数（约 1000+ 个 URI，哈希表逐次 rehash）。需要先拆开才知道哪块大，建议先用 callgrind。 |
| 5 | `main` 之后到 context 之前（参数解析、`ScopedRuntime`、cli 选项表） | 约 1.8 | 3.6% | `camel --version` 本身比 `camel-pr --help` 多 2.2 ms，说明命令行解析（`camel_cli` 的选项语法对象）在启动时构造；改成只在需要时构造帮助串，落点 `tools/camel-cli/config.cpp:321-353` 一带。收益小，列在最后。 |
| 6 | 每个导入的 `.cmo` 模块 | 1.5 到 2.5 | 每个 3% 到 5% | `kernel/core/context/context.cpp:1059-1100` 的 `cmo_load` 在 `.cml` 同名时先 `dlopen` 再 `mod->load()` 再 parse 声明文件。可改：`dlopen` 用 `RTLD_LAZY`（不设 `RTLD_NOW`，已知的话无需动），`mod->load()` 里的逐算子注册同第 4 项处理。 |
| 7 | 来源表倍增扩容与语义登记（已含在 1 的方案 a 内） | 约 2 | 4% | 在每个模块 parse 之后调用一次 `reserveOrigins(astNodeCount * 2)`（`manager.h:270` 已有，无人调用）；最便宜，约省 1 ms。 |
| 8 | `(counting)` 白数节点 | 0.25 到 0.5 | 0.5% 到 1% | `compile/src/module_source.cpp:183` 的条件由 `phase::enabled()` 改成“报告确有读者”（即 `--time-phases` 或 profile 通道），不是 `enableRecording()` 的常开状态；最便宜。 |

按改动成本与收益排序，建议先做：2（脚本，4 到 8 ms，行为不变）、7+8（1.3 ms，各一行）、1 方案 a（4 到 5 ms，在 `declareNativeOperator` 里改索引与缓存）。三者合计约 10 到 15 ms，能把空程序整次运行拉回约 35 ms。再往 20 ms 靠近，则要做序言的缓存（1 方案 b）。

## 7. 没有做到或结论不确定的地方

- 没有 callgrind/perf：第 3 节的取样占比是 gdb 取样的粗略读数（109 个有效样本，对 10% 以内的差别没有分辨力），第 1、2、3、5、6 的数值是阶段表与成对测量，较可靠；第 4 项（`builtin_module`）和第 3 项（静态初始化）没拆到函数。
- 所有绝对数字受 load 14 到 22 影响，下限偏乐观或偏悲观都有可能；相对排序（序言 > 脚本 > 载入 > context）在各次测量里一致。
- 推算历史（约 23 ms）是线性外推，不是实测旧构建；没有旧构建，机器上也无法在不构建的前提下复现。
