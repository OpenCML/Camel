# Lang 写的优化库为什么比 C++ 版慢（读代码的结论）

对象：integration 当尖的 `opt` 模块（`opt::fold`/`cse`/`inline`/`dce`/`optimize`）与它用到的图接口、提交。只读代码、没有运行；倍数要等分段读数（`--time-phases` 的 `module-load`、`pass-commit` 条目）。`id()` 拷贝一条我按代码行核过。

按可能的影响从大到小：

1. **每次运行现编整个库**：没有模块缓存（`src/kernel/include/camel/runtime/fact_persist.h:5` 自述"还没有带图的 `.cmo`"）；`import opt` 会连带编译 `array`、`graph`、`rewrite`、`rules`、`types`，约 3300 行，其中 `rules` 与 `rewrite` 只有 `saturate` 用得到。一次性开销，程序越短占比越大。
2. **`id()` 每次调用整份拷贝编号表**：`src/stdlib/graph/read.cpp` 的 `canonicalNumbersOf` 按值返回整张图的编号数组，`id` 只取其中一个；`cse` 对每个节点的每个输入都调它，合起来是节点数的平方。
3. **每轮从头再来**：`fold_rounds`、`merge_rounds`、`inline_rounds` 每轮重开草稿、扫全部节点、把可达的图全部解码一遍，再提交；提交里调用者表、草稿字节、事后检查都按整个程序算，不只按改过的图；新版本发布后规范编号整程序重解。`dead_values` 每轮也全扫，死值链有多深就扫多少轮（C++ 版用工作表）。
4. **`inline` 的列表处理是平方的**：`expand_calls`/`expand_graphs` 用 `drop<1>` 递归；`expandable` 每个调用点每轮重算被调图的大小、是否递归、调用点数。
5. **`cse` 合并前的可达性检查**：`merge_plan` 对每个重复项走一遍上游，`replace` 内部又走一遍。
6. **每次查询都新分配句柄数组**：`cse` 每个节点约 12 次算子调用。是常数倍，是否显著要看剖析。

读不出来的：`fold` 在 2 万对 1 万节点耗时 3.14 倍的超线性从哪来（`fold` 本身没有平方的写法；嫌疑是每轮重解编号、句柄分配带来的回收压力和多出的轮次），要在 profile 构建里剖 1 万与 2 万两档。

修法与经手：第 2、3、5 条的内核侧和第 1 条的"按需导入"交 `dev-edges`（`dm/core-opt-speed`，排在热函数缺陷之后），`opt.cml` 里的算法改动（工作表、索引循环、每轮预算一次图的事实）在 `dm/core-editblocks` 之上做；带图的模块缓存是大件，等 `module-load` 的读数出来再定。验收：四个遍从 1e3 到 2e4 节点线性伸缩；稳态下对 `std::cxx::*` 的倍数修前修后各报一次；库载入单独报；`feat/opt` 的 C++/Lang 成对用例照旧全过。
