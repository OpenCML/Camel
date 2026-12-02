# 按模块编译与模块缓存：单位解析与分析的代价，按单位编译、链接与缓存

## 2026-12-03T01:30+08:00 协调者：阶段

立项，当前阶段：开发。

## 2026-12-03T03:40+08:00 协调者：第 2、3 步读数（`gir` 侧收口）

枝 `lane/module-cache-measure`，两个读数点各一支：`579818ecf9`（draft 层，4 笔）、`5da5ff3297`（`freezeProgram()` 之后，5 笔，基 `62ac218f64`）。都只加探针与诊断读数，不改行为。

**第 2 步（draft 层）**：`main.cml` 段 3（`prelude,lib,main`）、段内图 61=61；`main_generic.cml` 段 4（`prelude,use_a,use_b,main_generic`）、62=62。两例的 `payloadGraphs()` 全空、`NodeKind::Call` 节点 0 个、全部图只有 2 个 FUNC/BIND 节点且 `calleeIdOf` 取不到有效 `GraphId`。⇒ 这一层**没有可数的图引用**；`0` 只说明"仪表看不见"，不说明"段自足"，断言因此写成"两路同时空就红"。

**第 3 步（`freezeProgram()` 之后）**：`main.cml` 得 `program graphs 1; segments 1 (main); graph references 0 (same 0, cross 0, not in program 0); funcs naming no callee 1`；`main_generic.cml` 同形、`nameless 2`。冻结程序只有 1 段 1 图，是因为 `buildFrom` 在冻结**之前**就把导入单位的图从根图上删掉了（"它们是调用方的"）——所以这一层的 `cross-segment 0` 只说明"程序里只有一段"。

**结论（按证据，不按 0）**：
- 全程序装得下的层是冻结前那一份：段 3/4、段内图 61=61/62=62、**61/62 张图的 reference table 全空**。
- 图指向别图只有一条通路：reference table 的 `GraphId`（`graph.h` 的注释写死）。
- `CalleeRef::Kind::Name` 全树只有 `consistency.cpp` 读；`DraftGraphAdapter::calleeOf` 与 `FrozenGraphAdapter::calleeOf` 都只产出 `Value`/`None`。⇒ "按名字把调用点解析到某张图"**不发生在图这一层**：调用在图里是"还没命名被调的 FUNC 节点"，被调是**运行期从函数值的环境里取出来的值**。
- ⇒ **对缓存的直接含义**：段边界**不需要带"图 id 引用表"**（全程序没有任何一条跨段图 id 引用），要带的是**函数值/环境的绑定**（运行期对象，不是图引用）。

**下一个可观察点**（冻结后，不在本条内做）：loader / 运行期建函数值的时刻——那是另一条车道的地盘。

**保留的断言**：`refs > 0 || namelessFuncs > 0`（两路同时空就红，不用恒真）、`segmentGraphs === graphs`（F5）、`unownedGraphs === 0`（F1）。

**押后未做**：swap 换号重构（等 SSA 与块格式稳定）；第 4 步副本，四条判据——两家副本内容相同、装载后图数=键数、`jgir canonical=true` 逐字节相同、F2 先于副本。
- 2026-12-03 06:02（协调者） **派工账目对齐**：`D-1202-344`、`D-1202-360`、`D-1202-407` 三条派工登记在本事项名下，回执由协作通道保存（铁律 2：派工不单独落行），本页只记它们各自产生的动作——① `lane/679-module-cache-units` 从 `0f107e8fa3` 起，做"单位边界与可重定位编号的改前读数"（读数仪器 `reportUnitNumbers()`，边界今天就是模块：`builder.h:164` 的 `ModuleUnit`、`builder.h:241` 的 `unitOrder_`；编号生成点 `context.graphIds().allocate()` 在 `builder.cpp:50/346/371`、`builder_generics.cpp:2680/2806`，另有 `draft_inline.cpp:739`、`draft_outline.cpp:256`、`module_source.cpp:470`）；② 该枝的二分登记补进 `branches`；③ 冻结前的读法一律按窗口纪律压到 07:15 之后。
