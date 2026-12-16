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

## 07:58 每单位分配器这一车 + 闸接计划（两条车道，成对证据齐）

- **`lane/module-cache-unit-alloc` @ 7 笔（父 `dade83cc1c`）**（`lane-block-hash`）：每单位分配器 + `programGraphIds()` 显式 + `graphIds()` 单位外 GUARD（`context.h/.cpp` + 13 个调用点）、`UnitContext` 成员声明最后、`__root__` 归程序级（`builder.cpp:50` 一行）、**入口程序也换号**（`module_source.cpp:471`，`Program::contains` 互认消失）、`std::stats` 的 `units`/`program_ids` 读数；判据唯一来源 `criteria.mjs` + 宿主入口 `gate.mjs` + 快层计划。
  - 闸：J1–J5 全 PASS、**TARGET 由红转绿**（每单位 base 1；`prelude 1`、`types 14` 为程序级内建库由 J5 守），`GATE_EXIT=0`；`[TREE] clean`；测量树已删；`check-doc-links` 中途因**行号引用**被拒（`graph_id.h:22` → `graph_id.h#GraphId`，改后 `1279 of 1279`）。
  - reword 证法：`99e37d175d → f538dc234b`，`git show <sha> --format= | git hash-object --stdin` 前后同为 `e6acaaca2f…`——**内容一字未动，只改标题**。
  - 老实说的缺口：`std::jgir` 的 `id` 是文档自己的图序号、**不是 `GraphId`**，给不出"换号前后 GraphId 表"；运行期 id 诊断属新活，**不顺手加**。
- **`lane/679-module-cache-units @ 676906573f`**（`lane-enter-shape`，2 笔，第二父 `20314b1261`）：`gate.ps1` 壳化（判据只从 `criteria.mjs` 来）+ **沉默判红**（四份读数全空 ⇒ TARGET RED、exit 1；判据模块缺失也判红）+ 目标文字"each unit numbers its own graphs from 1"；压平用 `commit-tree`（**不动会移动的引用**），`git diff --stat backup/679-before-squash HEAD` = **0 行**。
  - 成对证据：合法树（本地合入分配器枝后自建二进制）`J1–J5 PASS + TARGET PASS`、exit 0；坏树（`4a0b63318e` 留档）**12 行红**（`order_a/order_b/main_ab` base 60/61/62），`prelude/types` **不再被误判**、只由 J5 守——**上一轮那个判据冲突就此闭合**。
  - 留档二进制：`D:\Temp\perfbin\camel-4a0b63318e.exe`（改前，跑分用）、`camel-676906573f-allocator.exe`，各带 `.json`（sha256 + build-info）。
- **队列**：两车**按 `679` 先、`unit-alloc` 后**进（679 以它为第二父）；位置在 `merge-batch-coverage` 之后、闸车 `89a08dd30f` 之前。

## 13:55 协调者：C 格（缓存帧/四张表/节点列与区域/草图/装载适配器）交回

- **`lane/module-cache-stage23 @ 81c94350aa`**（`lane-oper-shape-guard`，压枝后 2 笔 + 1 merge、merge 不进压缩；备份 `backup/pre-squash` = `2d6ef259de`）：缓存帧、四张表、开关、警告、节点列、区域、草图、装载适配器；我方 34 files / +7270，全在 `src/kernel/{include/camel/utils,utils,graph}/cache_*`、`src/compile/*/cache_load.*`、`test/tools/cacheframe/*`。
  - 等价自证：`git diff 2d6ef259de HEAD --stat` 空、`git diff d95cf8b993 9154326077 --stat` 空；探针 **310 checks / 0 failures**。
  - 读数：`feat/compile` total 2618 / pass 1969 / fail 3（`sync.ctrl_dedup_snapshot`、`jgir_canonical_from_a_call`、`jgir_canonical_from_the_word`）；`feat/modules` total 1937 / pass 1283 / fail 9（`autodiff.open_input.opt`、`json.decode_as.opt`、`loop_collect_forward_main.export`、`reject_effect`、`selected_branch_effect`、`gpu_scope.a_function_the_device_refuses_names_the_operator`、`stdlib.stats_quantiles.inline_opt`、`rename.env_graph_identity`、`rename.process_graph_identity`）。两趟 `[TREE] clean`。
  - 这 12 条红**不在 `known-reds` 表、在当前尖上同样红**，同属控制边/效应边一族（可见 `Runtime graph '__root__' breaks its edge invariants`），**与本车无关**；`check-doc-links` 6 处（`graph.h#GCGraphOrderEdge`、`GCGraph::orderPredsOf`、`GCGraph::orderEdges`、`gates.cpp#bypassValueGate` 等）来自尖的 `docs/design/graph-store/plan-roundtrip.cn.md`，由协调者文档侧收。
  - 板：原板无此卡（交接页 `internal/plans/2026-12-03-graph-cache-handoff.cn.md` 块 C 直接派出）；板满 256，复用 `task-698` 补记并 `complete`。
- **合树读数的坑**：`test/plans/feat/compile/module_cache_units.plan.toml:32` 的 `case = "../../../cases/probe/module-cache-order/main_ab.cml"` 引用的 7 个探针 case **只在 `679` 枝上** ⇒ 单枝合进尖后单跑必然缺文件红（`lane-block-hash` 实测 `3/4`）；**两枝（`unit-alloc` 与 `679`）必须同一批、按序、一次 push**，否则每次都要多读一趟。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（协调者）

- 2026-12-04 21:40（协调者） 阶段改**搁置**：本周期没有人在做（主人 `lane-enter-shape` 正在跑六个 plan 补 `cores`/`--threads` 那件），而分支闸未合枝远超上限（`D-286` ② 决策者定的规矩：除 `opt-impl-bodies` 那一条例外，其余新活等未合枝回落到 20 以下再开）。**不删不取消**；恢复时从 `lane/module-cache-measure` 或 `lane/679-module-cache-units` 换底接着做，先在本 history 写清从哪条起。

## 2026-12-06 清理线：阶段由「搁置」改为「等第三阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——顺序表第三阶段点名「`Program` 退场与环境表（`core-no-publish`、模块缓存）」。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。

## 2026-12-10T14:18+08:00 lane-misc：安排

无归属枝登记：branches 加上今天无归属清单里归本事项的 1 条 —— "lane/C-1210-682-cmc-readback-slots"。

## 2026-12-16T17:50+08:00 协调者：装载一半的缺口、切片 A 与 T4 前置

- **装载一半的 gap**（`lane-misc` 零构建自核，task-51）：`unitBodyLoadable()` 在 `unit_body.cpp:283` 恒 false；真装回路缺三件且不在树上：① 冻结图块编解码（`GCGraph` 只有内存块、`std::jgir canonical=true` 只有写侧，无 reader）；② `interfaceBytes` 无格式/生产者；③ 每单位 builder（T4 切法页已合、施工未落；入口 `declare` 依赖导入单位 GCT/接口）。`unit_cache.cpp:790-800` 的磁盘闸仍拒（`importsFingerprint` 未算、`graphFormatVersion==0`，原文 “no frozen graph format yet”）；旧 `archive/lane-module-cache-stage23` 不能复活。`readUnitCache`/`writeUnitCache` 不动。
- **裁：取 A（内存装回核心）**：不碰磁盘键、`unitBodyLoadable()` 保持 false；序列化/反序列化一个单位的冻结图并装进新 Program，`camel-unitcache --body` 判据=装回图与源码图 `jgir canonical=true` 逐字节相同；先交改动清单（按 `docs/design/graph-model` §4.5–4.8 的编码，版本 v1 为默认，已报决策者点头）；不含：磁盘键、T4 builder、interfaceBytes 生产者、真实 import 命中。
- **T4 第一步（每单位 builder + link 换号）另开施工**：task-60，`lane-stream-s3-fuse`，树 `stream-s3`，枝 `lane/module-cache-t4-builders`（依 `t4-builder-cut.cn.md`，先报开工清单）；不做缓存/命中/失效/并行/payload。
- **顺序**：(a) 图格式冻结 → (b) `importsFingerprint` → (c) 写体 → (d) 命中解码装载（`C-1210-914` 原顺序）；本轮先做 (a) 的内存编码与 A 的判据。

## 2026-12-16T18:07+08:00 协调者：A 的图格式默认（§4.5–4.8 的形 + current-column 列）、T4 的 gir 金样裁

- **A 图格式（`D-1216-43` 第 4 条）与实情**：决策者裁定"按 `docs/design/graph-model` §4.5–4.8 作 v1、只内存不落盘、`unitBodyLoadable()` false"。写码前实情：§4.1 目标排布（16 字节节点/三组/4 字节负载）是图模型**第 3 步**、未落（`graph-model/README.cn.md:1532`）；现 GCNode 28 字节（四输入组 Norm/With/Sync/Order + 载荷字 + 权限/属性/区域列）；A 无 `.cmc` 外层，§4.5–4.8 的 96 字节文件头与 TYPS/OPRS/SYMS 段字面做不了（类型/算符/符号是进程内 identity）。**默认（已报决策者，异议回退这一层）**：块 v1.0 = §4.5–4.8 的形（魔数、版本、flags、总长、节区表；显式 LE 字段；节区 META/NODE/INPT/PAYL/PORT/REGX/RGPT/REFS/SLOT/STAT/PERM/ATTR/RGNX；校验和归外层；identity 编号）+ **current-column 节点列**；只内存编解码、不落盘、`unitBodyLoadable()` 保持 false、不碰旧 `.cmc`；图模型第 3 步落地时升 v2。若决策者要字面 §4.5–4.8（含 §4.1 16 字节节点列）则 A 等第 3 步。
- **T4（task-60，`lane-stream-s3-fuse`）金样裁**：`feat/modules` 的 `fusion_group.profile.none` 逐字比 `fusion_group_none.profile.golden.txt`，含 `gir fusion_group_none <time>`（`std::profile` 的 phase 表）。**每单位 `gir` 行只在 `phase::counting()` 为真（`--time-phases` / `CAMEL_TIME_PHASES`）时开**；`std::profile`（只 `enableRecording()`、counting 假）不出每单位行，该金样一字不动；若 `std::profile` 也走 counting 或金样仍动就停报。第 1 笔照原裁定继续。
