# 优化器：用 Camel 写的 `opt::` 与 C++ 的 `std::cxx::`

优化遍是作用在图上的函数。若它们都用 C++ 写，用户就看不见、换不掉、也组合不了，"图原生"只停在语法表面；而且规则、代数律、副作用与故障的判断在声明里写一遍、C++ 遍里再写一遍，两份会漂。所以优化遍用 Camel 自己写，写成模块 `opt`；默认流水线 `std::opt` 是这些遍的 Camel 组合（原则 9.1："组合遍是由底层遍组成的函数，包含哪些步骤由它自己的定义写明"）；同名的 C++ 实现放在 `std::cxx::` 下，作表达力与性能的对照。本篇写两套各是什么结构、怎样互相对照。遍是函数、规则集显式交给遍、去函数化的设计在 [optimizer/](../optimizer/README.cn.md)（`std::opt` 见 [std-opt.cn.md](../optimizer/std-opt.cn.md)）与 [graph-editing/](../graph-editing/README.cn.md)，流水线与遍参数见 [passes.cn.md](../pipeline/passes.cn.md)，这里只写实现。

## 1. 遍是什么

一个遍是 `(f: F) => F!` 的函数，作用在一个函数上：`loss->opt::fold->opt::cse`；写进流水线是 `camel prog.cml opt::fold std::nvm`。标 `#macro`，在 `std::macro` 阶段或运行时求值时都交出同一张图。遍里读图是带 `uses graph` 的普通函数调用，改图用 `edit` 块：读出的节点是值，块里 `replace` 换一个节点、`erase` 删一个没人读的节点、对常量上的算子 `eval`；块的值是改过的函数，下一轮从它读起。一个遍这一轮有没有事可做，先读图问出一个普通值，没有就原样交回传入的函数。

`src/stdlib/opt.cml` 用到的图读写都来自模块 `graph`：节点与图的列举（`graphs`、`nodes`）、读边（`inputs`、`with_inputs`、`users`）、事实（`may_fault`、`may_be_rearranged`、`may_be_recomputed`、`is_anchor`、`is_written_slot`、`reads_written_slot`、`control_regions`、`permissions`、`attributes_merge`）、事务内的 `replace`、`erase`、`eval`、`inline_call`、`fuse`。优化遍不另有读图的内核入口。

## 2. Camel 写的遍（`src/stdlib/opt.cml`）

- **`opt::cse`**：相等的值合成一个节点。每张图一次扫描、按节点顺序读，给每个可合并的节点算一个键：常量按"类型加值"（只合并 Camel 能按值比较的类型）；运算按（算子、结果类型、许可、所在的控制区域、读的值、`with` 读的值），读的值用它们现在代表的节点号。第一个答出这个键的节点是留下的，后来的并到它上面。许可在键里：两个被授予不同许可的运算可能算出不同的位，不能合成一个。属性不在键里，由 `attributes_merge` 判是否能合、`merge_attributes` 取合并后的属性。不合并：图的锚点（事务不替换它）、就地写的值、读变量或必须在原位运行的运算、Camel 无法比较的常量；也不把一个节点放到它自己算出来的节点的位置上（`reaches`）。按"本轮合并了几个"的计数停（计数与映射分开存，因为映射的长度不可作停止判据）。
- **`opt::dce`**：删去没人读的值，直到没有。"值"指常量、闭包，或同时能任意安排（纯而不会故障，`may_be_rearranged`）又能提前算（`may_be_recomputed`）的运算；两个问题不是一个：纯而不会故障、但结果不许重算的调用必须在写的位置运行，删掉它就是删掉那次运行。可能故障的节点若是它被读的最后一处，保留。与 `std::cxx::dce` 的 `values_only` 是同一半。
- **`opt::fold`**：操作数全是常量的纯运算换成它算出的值。每轮按节点顺序扫，一个节点在扫到时才问，所以同一轮里前面折掉的会让后面的可折，节点顺序是拓扑序时一次扫描就到不动点；顺序不是拓扑序的图（重写可能把用户放在输入之前）再扫一遍。数值是 `eval` 的，按运算的内核算：整数精确、浮点是双精度；这里不另算任何数。只会故障的常量表达式留在原处并警告。图的出口所返回的常量表达式、就地写的值（换成常量会让各次运行共享一个对象）也留下。`constant_budget` 限制可以物化的常量字节数，与 `std::cxx::fold` 同一个量与默认值（`constant_bytes`），超过的留作造它的计算，0 一个也不物化。
- **`opt::algebra`**：规则库里的代数律单向做到不动点，就是 `rules::simplify`（`src/stdlib/rules.cml`），与 `std::cxx::algebra` 跑的是同一个遍，律只写在 `src/stdlib/rules.cml` 一处。`strict` 只用不需要数值许可的律，对应 `safe_fp=true`。
- **`opt::saturate`**：规则库的律双向应用到至多 `rounds` 轮，不提取，函数保留饱和找到的全部写法；从中选哪一种由 `extract` 决定（[rewrite.cn.md](rewrite.cn.md)、[cost-model.cn.md](cost-model.cn.md)）。
- **`opt::inline`**：在调用处展开被调函数。写成一组规则 `unfold`、`unfold_2` 到 `unfold_8`（按实参个数各一条，模式点名一份实参表），右边把调用写成 `static` 调用，由引擎在应用处展开。条件：被调者是自己的图（不是算子）、不递归、声明上不带规则标签（`#vjp`、`#jvp`、`#transpose`：规则是这个函数的导数，展开后调用者没有地方再读它，答出来的数不同）。选择由规则的选择参数给：按被调图的大小从小到大（`score`），每次展开按被调图带进调用者的节点数（不含常量与参数）花增长预算（`charge`）；`growth_budget` 默认 4096，0 什么也不展开。
- **`opt::fuse`**：循环融合。迭代空间是另一个循环的 `for` 循环（流的消费者）与它的生产者合成一个循环，逐轮到不再有可融合的。哪些能合、哪些值保留、生产者的别的读者怎么办，是编辑算子 `graph::fuse` 的契约；遍只找候选（消费者的第一个输入是循环）。它只有库里这一个实现，C++ 驱动经它做融合这一步。
- **`opt::optimize`**：一轮按 inline、fuse、fold、cse、algebra、dce 的顺序，重复到一轮把函数原样交回，或到 `max_rounds`（默认 16）。算子一步用 `by: std::cost`：标准律里几条律在同一处都只是加写法而撞车时，取代价最小的写法，不取先写的。调用者交来的 `rules` 与标准律一起跑：标准律在前、额外的在后；只要自己的律写 `f->rewrite<rules>`。一轮是否改变看"交回的是不是同一个函数"（图相同），不比较文本。
- **`std::opt`**：先对程序做去函数化（`std::defunctionalize`，第 3 节），再是 `opt::optimize` 的各轮；参数是 `safe_fp`、`growth_budget`、`constant_budget`、额外的 `rules`。去函数化作为它自己定义的一步写进去，驱动不替任何遍补插步骤。

## 3. C++ 的遍（`src/stdlib/std/cxx/opt/`）

- **整条流水线的 C++ 驱动**（名字是 `std::cxx::opt`，实现 `src/stdlib/std/cxx/opt/opt/opt.cpp#OptimizeRewritePass`）：第一步先对程序做去函数化（`src/stdlib/std/cxx/opt/defun/defunctionalize.cpp`，报告关掉），它写的各轮都要求程序里没有经函数值的调用和闭包；然后 `src/stdlib/std/cxx/opt/generic/generic.cpp#simplifyGraph` 最多 16 轮。每一轮：调用改写引擎（去虚化、特化、内联，`src/stdlib/std/cxx/opt/inline/engine.cpp`），融合（调用库里的 `opt::fuse`，只在程序含流构造时跑），常量折叠，公共子表达式，代数（调用已登记的 `std::cxx::algebra`，即规则库的 `rules::simplify`），删死代码；全部轮结束后做一遍 `std::cxx::order`（把次序边做传递约简）。增长预算 `growth_budget` 跨轮共用一份：每轮把带常量实参的递归多展开一层，每轮各给一份预算就要等 `maxRounds` 轮才用得完。到预算而停的轮不说"到不动点"，它们是两句不同的报告。
- **去函数化**：每个函数值变成它所属家族的 `enum` 的一个变体（家族是同参数同结果、不计效应限定的签名，效应限定是子类型关系）；变体的数据是闭包捕获的值；经函数值的调用在已知标签时直接成调用，运行时才知道标签时成对标签的 `match`。看不全的（被高阶算子读的值、直接调用的函数、候选未知的函数值）拒绝并说明家族数与原因，不留一半在旧类型上。这是共用的实现：求导遇到代码未知的函数值、`std::cpp`、导出，都调它。
- **屏幕**（`src/stdlib/std/cxx/opt/generic/screen.cpp`）：每个遍先在冻结图上读一个必要条件（"这张图里有没有东西可折/可合并/可删"），没有就不为它开草稿。屏幕必须是遍所读事实的超集；遍学会新的改写时，它的屏幕要放行那个改写适用的图，否则 `check_screens` 报内部错误。两个遍读同一个事实时一个屏幕问另一个的问题（`mayFold` 问 `mayMerge`）。
- **重写的共用部件**（`src/stdlib/std/cxx/opt/generic/rewrite.h`）：对每个可达的图开事务、改、提交，`RewriteMemo` 跨阶段记已读过的结果。语句链的位置不能丢：折掉一个在链里的语句后，它的后继要等的仍是前驱，由 `closeChainOver` 接起来，接不起来的重新给语句一个位置。图的出口、输出与返回值，在被换掉的节点上要跟着走（`replaceFoldResult`）。
- **独立的阶段**：同一套实现各自成遍，写在 `src/stdlib/std.cml` 的 `namespace cxx`：`inline`、`small`、`arm`、`hybrid`（内联的目标策略）、`devirtualize`、`specialize`、`fold`（`constant_budget`）、`algebra`（`safe_fp`、`neutral_only`）、`saturate`（`rounds`、`strict`）、`cse`、`dce`（`values_only`）、`order`。声明只在 `src/stdlib/std.cml` 一处，声明写成 `native func … from 'std:cxx::…'`，C++ 按这个 URI 登记内核。`std::cxx::saturate` 与 `std::cxx::algebra` 调用的是 `opt::saturate`、`rules::simplify`：规则由 Camel 一侧写，C++ 一侧只是入口。

## 4. 两套的对照

- 两套的名字对应：`opt::fold`、`opt::cse`、`opt::dce`、`opt::inline` 对 `std::cxx::fold`、`std::cxx::cse`、`std::cxx::dce`、`std::cxx::inline`。同一个程序各过一遍，用 `std::jgir canonical=true` 读出两张图，规范文档逐字节相等（`test/plans/feat/opt/cxx_isolation.plan.toml`）。这是运行，不是目读。`opt::optimize` 与 C++ 驱动整轮对照，两边按同一个阶段次序与同一组默认参数。
- Camel 一侧的读图能读到的与 C++ 引擎读的并不全等，`src/stdlib/opt.cml` 把四处差别点名：调用图的强连通分量（C++ 引擎知道环在哪里，并在环内内联）、一个调用是否是分支臂的头、内联的历史（一个调用是否处在从它自己的被调者内联出来的副本里）、每张图有多少个直接调用（复制预算按它算）。少内联的结果含义相同，只是更少内联；差别列在这里，不去近似。
- C++ 一侧的遍只作表达力与性能的对照；新的改写写在 Camel 一侧。删不删由集中对照之后定。

## 5. 与相邻模块的接口

- **图编辑**：读图、`edit`、规则、饱和与提取、事实的求解见 [rewrite.cn.md](rewrite.cn.md)（设计在 [graph-editing/](../graph-editing/README.cn.md)）；遍只是它们的用户。
- **变换**：求导、批处理遇到代码未知的函数值先调用去函数化；`vmap` 遇到循环先问能否改成 `EACH`（各轮互不冲突，并且各轮不写，或不会故障且已知终止；[transforms.cn.md](transforms.cn.md)）。
- **后端与导出**：执行后端与导出遍都要求优化后的图；导出器自带的预处理只做需要示例输入才能做的那一步（[onnx.cn.md](onnx.cn.md)）。
- **张量栈**：`tensor::fuse` 只在节点上记实现选择，不改算子（[tensor.cn.md](tensor.cn.md)）。
