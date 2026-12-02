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

- 2026-12-03 06:45（协调者） **§6 第 2 步的可执行清单已写好（`lane-enter-shape`，只读代码、未动实现；全文 `D:\Temp\module-cache-step2-worklist.cn.md`，已转决策者批）**。要点：
  - **换号那一半不用新写**：`graph_encode.cpp:398`（`prepared.runtimeId = freshIds_ ? freshIds_->allocate() : graph->graphId()`）+ `preparedById_` 重映射 + `module_source.cpp:469` 入口就是"装载时加基址"。
  - **以图号为键的表实际是 11 张（不是 6 张）**：增量来自把 `git grep 'graphId()' -- src/compile/src` 的 55 处与容器声明全扫过。1–3 `droppedGraphs_`(`builder.h:598`)/`inferredExitGraphs_`(`:3892`)/`tagFunctionGraphs_`(`:2017`) 键改 `UnitGraphKey{unit,localId}`；4 `measuredReaches()`（TEST-ONLY）换图指针、不需号；5 `bodyValueStatement_`/`BodyKey{arm,id}` → `{arm,unit,localId}`；**6–8 `DebugMap::graphOrigins_`(`core/source/manager.h:210`)、`girGraphSemantic`、`SemanticRecorder::functionBuilt` 三处跨 Context，用 `unitIndex` 不用指针**（装载后单位可能重编、指针会变；同进程装两个程序时 `unitIndex` 按程序分配）；9 `preparedById_` 推荐"每单位一次编码会话"⇒ 不改键；10 `attr::graphRef(id)` 存 `(unitIndex,localId)` 或图指针；11 草稿引用表 `addRuleGraphRef` 不变（以 9 为前提）。
  - **55 处分类**：A 37 处随表变、B 15 处只读来打印/报错（改读装载后程序号）、C 3 处不动（换号点、已是程序号、读数口）。
  - **验收**：夹具已在 `test/cases/probe/module-cache-order/`；五条判据（每单位 `base==0`；段内 `rel` digest 与今天完全相同、不许重排；装载后无两图共用同一程序号；两顺序产出单位段逐字节相同；`owned==graphs`、`nested==0` 不退化）；**撞号见证**：两单位各一处同号图诊断、出处取自 `graphOrigins_`，今天共用键 `GraphId 1` ⇒ 后写覆盖、第二个单位诊断指到第一个单位 `file:line`，改后各指自己——**这一格需补夹具（清单里唯一新写用例）**。

- 2026-12-03 06:52（协调者） **第 2 步清单批了（`D-1202-442`），带一处改、一条补**：
  - **改（第 10 项与所有同性质处）**：`attr::graphRef(id)` 及**任何写进单位产出**（编码后的图、attrs、静态槽、未来的 `.cmc`）的**跨单位引用**，**不许存 `unitIndex`、不许存程序号**——`unitIndex` 由**装载顺序**决定，同一单位缓存后装进另一个程序下标就变。单位产出里只存"**本单位 `localId`**"与"**他单位的稳定身份（模块键）+ `localId`**"，**装载时链接成程序号**。`unitIndex` 只用于内存里的表（6–8 项可以）。
  - **补验收**：**同一单位的产出装进"两个导入顺序不同"的程序，它对他单位的引用都解析到正确的图**（缓存成立的前提，不只是不撞号）。
  - 其余照清单：11 张表、55 处 A/B/C、每单位一次编码会话、`base==0`、`rel` digest 不变、撞号红/绿一对。实现已开工；交付节奏"实现一部分报一部分"，先看第 6–8 项与第 10 项"模块键"的表示形状。
