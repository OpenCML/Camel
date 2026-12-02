# 审计页：图模型、效应与重写三组对代码（graph-effects-rewrite）

审计对象：`audit-tree`（integration 91b8cfe146），只读。范围：graph-model、graph-editing、graph-store（含 plan、plan-roundtrip）、effects、state、repetition、graph-native-optimizer、rewrite、program-transforms、incremental、defunctionalization。
方法：每份文档一张表，格式照方法页；证据是亲眼读到的代码行或 grep 计数。本树没有 `out/`，没有二进制可跑，所以凡要执行才知道的读数（语料数、测试是否通过、性能数字）一律写"未核"。论文只对 `Camel-Archive/CC2027/paper/sections/` 与 `ECOOP2027/paper/sections/` 的 `.tex` 做了 grep。
分工说明：G 表（graph-model）由我亲自核；A 表（graph-editing、graph-store）、B 表（effects、state、repetition）、C 表（优化器、重写、变换、增量、去函数化）由三个只读子代理核，我复核了它们的"与规定相反/有两套/未实现且论文陈述了"各行与总览数字，抽查了其中几处证据行（`pullback.cpp` 与 `jvp.cpp` 行数、`forward.cpp:165-167`、`transforms/module.cpp:7-12`、`std.cml` 的 `opt` 无体、`protect_faults` 计数、`DraftEdgeKind::Ctrl` 写者），没有发现与代码不符的；其余证据行我没有逐条重读。三个子代理在各自表里写的"其他""未核"行我没有逐条重核。

## 最要紧的差距（现状为"与规定相反/有两套/未实现"，且论文陈述了；按严重程度排）

严重程度的排法：先看论文正文的主张与实现是否直接矛盾（审稿人读到的是主张，复现看到的是实现），再看牵涉的面。

1. **`var` 化成 SSA 只是选项，默认仍建单元（有两套）。** 默认 `LoweringMode::Legacy`，每个 `var` 建一个 cell（`src/compile/src/gir/lowering_mode.h:7-23`；`:var/new` 在 `src` 40 处）；SSA 只是 `--lowering ssa`，且仍点名拒绝若干写法。论文：CC `03-design.tex` §3.2 "a `var` binding names a sequence of values … represents in static single assignment form"，并断言"别名不可观察、普通变量不需要别名分析"；`05-evaluation.tex:83` 自己写了"主要的性能降级不是目标 SSA 设计"。论文的论证建立在没有单元之上。涉及前端约 10 个文件（G 表 GM-32，B 表 B8）。
2. **控制边仍在，活性仍沿它走（有两套）。** 草稿边种类有第四种 `Ctrl`（`kernel/include/camel/runtime/draft.h:60-70` 自述"不是设计的三种之一……必须去掉"）；前端对每条同步语句同时写同步边与控制边（`compile/src/gir/builder_helpers.h:941-950`）；`ctrlInputsOf` 60 个文件 198 处；活性遍历把控制输入也当"被用到"（B 表 B4 第 3 行）。论文：CC `03-design.tex` §3.3 "Three edge kinds express dependence and order"、"Demand follows data and sync edges"，EC `a-proofs.tex:652`。动冻结块格式（控制输入组）与各后端（G 表 GM-8、GM-10）。
3. **句柄不能逃出 `edit`/`view` 块，没有实现（未实现）。** 作用域标签 β 没有：`graph.cml:45-58` 的句柄类型无标签；`test/cases/probe/editview_b/escapes_accepted.cml:1-6` 自述"类型检查器今天接受所有这些形状"；`test/plans/probe/editview.plan.toml:169` 的逃逸用例只验"退出码 1，无论什么原因"。论文：ECOOP `rewriting.tex:35-39` 陈述"标签像 runST，类型保证句柄出不了块"。同时 B3 第 3 行（草稿既是块内隐式传递、又是库里可逃出的值）佐证。A 表 GE-2、GE-3、GE-4。
4. **图操作的新写法与旧接口两套并存（有两套）。** 设计要求图操作只写在规则、`view`、`edit` 三处，`graph_of/graphs_of/open/commit/abort/add_constant` 删除；实际 `graph.cml:78/83/511/653/669/674` 仍导出，`opt.cml:32` 导入 `open,commit,abort,graphs_of` 并在 289/365/474 行使用，`test/cases` 里 53 个文件用 `open(`/`commit(`；块语法只有 `analysis.cml:232` 一处。论文：CC `04-implementation.tex:33` 与 `figures/fig-cse-full.tex:6` 声称标准库的 cse 是 edit/view 块形。A 表 GE-1；`outline` 还返回草稿句柄而不是函数值（GE-24，CC `05-libraries.tex:18`、`04:32` 点名 `outline`）。
5. **`std::opt` 仍是 C++ 流水线，不是 Camel 函数（相反+有两套）。** `std.cml:210` 无体，`std/cxx/opt/opt/opt.cpp:41-57`、`generic.cpp` 约 2140-2225；Camel 的 `opt::optimize`（`opt.cml:725-727`）只是五步一轮，无 specialize/devirtualize/defun；`std::opt` 无 `rules` 参数。论文：CC `05-libraries.tex` §5.1 首段"`std::opt` is a Lang library. It specializes functions … inlines …"。C 表 A1、A18。
6. **`reinterp` 不是通用算子（部分实现，论文陈述了）。** `src/stdlib/transforms/module.cpp:7-22` 自述 `Reinterp`/`is_rule_set` 不存在；`jvp`/`vmap` 是 C++ 专用算子（`jvp.cpp` 约 5363 行）；vmap 只做直线体（`transforms/signatures/transforms.cml:112-115`）。论文：CC §5.2 "`jvp(f)=reinterp<jvp>(f)`"、"Batching is reinterp with batching rules"，EC `rewriting.tex:84-86`。C 表 A4、T5、T12。
7. **自动微分两套引擎并存（有两套）。** `src/stdlib/autodiff/pullback.cpp` 约 5791 行仍在，`autodiff/operators.cpp:216-221` 仍注册 `autodiff:grad/with_grad`；`from autodiff` 在 `test/` 408 个文件、`benchmarks/` 39、`showcase/` 20；`vjp-parity` 今天 23 键中库只有前向规则、引擎独有 17 键；二阶（`grad(grad f)`）在 `nested.plan.toml`、`compositions.plan.toml` 各 7/10 条 `known_fail`，只有引擎能做。论文：CC `03/06` 提到嵌套，EC `motivation.tex:172` 有 NESTED-GRAD 占位而 `scope.tex:32` 承认不处理函数值调用。C 表 T、N 各行。
8. **规则语言的表达力缺口集中在 `kernel/runtime/rules.cpp`（未实现，实现拒绝）。** 模式只允许"算子/常量/形参"的树（`:51-60,101-106,142-144,156-157`）；v2 的算子变量、多根模式、调用/绑定模式、区域模式、右边调函数、`#fused{}`、访问锚点全部没有（`rules.cml:322-327` 自述）。论文：EC `rewriting.tex:67-76` 写规则两侧可带访问、有锚点。C 表 R8、V 各行。
9. **没有单独的"程序"层，实现里有（相反）。** `class Program`（`kernel/include/camel/runtime/program.h:39`）是核心：`Program` 在 `src/kernel` 74 个文件，函数值持有 `Program`+`GraphId`（`program.h:5-7`）；`GraphId` 107 个文件 755 处。设计文档两处互相矛盾（graph-model §2.2/3.2 说不设，graph-store §9.2 说程序表）。论文：CC `03-design.tex` §3.1 "the function value of the entry point represents the whole program without a separate program-level representation"。G 表 GM-12、GM-37；A 表 GS-3、GS-14。
10. **带效应的 `each` 实际顺序执行，"不定先后"声明写进图却不起作用（相反）。** 设计：`each` 的各轮没有顺序，体里带写的 `each` 保持 `EACH` 且提交检查拒绝交错访问；实现：声明不被消费，带效应的 each 顺序跑，体值为 `void` 时报错，`reduce` 是 left fold 而不是平衡树，`EACH` 无反向（B 表 B7 第 5、6、11、14、17 行）。论文：CC `03-design.tex:19` 只说 `EACH` 节点存在，不涉及这些语义，所以不算"论文陈述了"，但这是 EC 演算里"各轮无序"的实现对应物，列在此处因为它决定 prl 的加速验收（B7 第 21 行）能不能做。
11. **图的编辑是整张解码，不是基版本+覆盖层（未实现）。** `GraphDraft::decode(program, graph)`（`kernel/include/camel/runtime/draft.h:452`）整张解码；节点编号在提交时压实（A 表 GS-4），"事实/标签按节点迁移"的前提不成立；提交代价按图而非按改动（GS-2）。论文：CC `04-implementation.tex:45-47` 陈述"选择性提交、未改图共享"，该句成立到图的粒度，不到节点粒度。

### 论文没有陈述、但与"按设计完整实现"直接相关的核心缺口（供排冻结前施工参考）

- 存储仍是 16 种节点（含 `Fill/Accs/Join/Each/Dref/Bind`），视图里是九种加 `EACH`；`JOIN` 没并入 `BRCH`，分支带出多个值仍拼元组过一个槽；新 `BIND` 整件没做（G 表 GM-1、3、6）。节点记录 28 字节（设计 16），四个锚点没收成 exit/result，图头无 `role/entity/owner`（GM-13、34）。
- 实体表、模块表没有（`EntityId`/`ModuleId` 零命中）；接口指纹、模块缓存整件没做（GM-38、41、42）。
- 效应分析"唯一一份"没做：设计列的七种算法一种都没并掉，另多了 `core.arrangeable`（B 表 B3 第 1 行）；`nodeMayFault`、"是不是语句"、`isEffectful` 各自另写（B3 第 2-6 行）。`observed` 语义层、`debug` 命名空间整套未实现（B1 第 15-24 行）。
- 规则集按模块名认族而非显式交值：`kernel/core/forward.cpp:165-167` 写死 `rulesets.jvp/transpose/vmap`（C 表 T2）。
- `fact` 的 `meet/widen/narrow` 只存不用；程序级事实（0-CFA）整块没做；去虚化仍在 C++（C 表 §5.1）。
- `protect_faults` 删除保护开关仍在 4 个文件 8 处（本树实数；A 表原写 8 个文件，已更正）（A 表 GE-37，设计说没有）。
- 往返打印：优化后的图一律打不了（A 表 PL-13、RT-4），打印器按"点名拒绝"拒块区域、节点标签、宏图、规则声明（PL-10）。
- 增量计算（`std::incremental`）整块未实现，页首自述暂不施工（C 表 IN）。

### 各类现状条数

| 表 | 已实现 | 部分实现 | 未实现 | 与规定相反 | 有两套 | 未核/其他 |
|---|---|---|---|---|---|---|
| G graph-model（我） | 22 | 25 | 5 | 6（其中 3 条是文档要订正） | 4 | 2 |
| A graph-editing / graph-store（子代理） | 45 | 41 | 19 | 8 | 2 | 8 |
| B effects / state / repetition（子代理） | 71 | 40 | 20 | 9 | 8 | 6（未核 3、作废 2、仍未决 1） |
| C 优化器 / 重写 / 变换 / 增量 / 去函数化（子代理） | 35 | 46 | 27 | 3 | 5 | 13（数据记录/未核/待定） |

A、B 的数字是我按各表"现状"列手数的（A 的 `已实现（…）`、`已遵守` 并入已实现）；C 的数字用它自己汇总表的合计（它的"相反/有两套"与"部分/未实现"两栏对少数行兼记）。

---

## G. `docs/design/graph-model/README.cn.md`

代码证据均在 `audit-tree`（integration 91b8cfe146）的 `src/` 下实读或 grep 计数；"论文"列只写 CC（`Camel-Archive/CC2027/paper/sections/`）与 ECOOP 里实际 grep 到的位置。本页头部自己写着"第 1 节已过时，4、5、9、11 步由 graph-store 第二版取代"，所以凡与 graph-store/graph-editing 冲突的行，注明"文档内部冲突"，现状按代码对**较新**的那份算。

**对决策者核心表的复核**：九种节点、BRCH/JOIN、控制边、整张解码、`GraphId`/`Program`、`var` 默认降级，六条我都重新读了代码，结论一致；差别和补充如下。
(1) 控制边不只是"还在"：草稿边种类枚举里 `Ctrl` 是第四种（`kernel/include/camel/runtime/draft.h:60-70` 自述"不是设计的三种之一……必须去掉"），前端对每条同步语句**同时写同步边与控制边**（`compile/src/gir/builder_helpers.h:941-950` `writeSyncStatement`），三处生成器还直接写（`builder_generator.cpp:456/512/555`）；冻结图里同步边与顺序边已是侧表（`graph.h:299-323`），控制输入组仍是节点记录的第三段（`graph.h:346`、`:1148` `ctrlInputsOf`）。
(2) "BRCH 的臂有子图与区域两种形态"今天已不成立：前端直接建区域形态（`builder_control.cpp:988-1010` `buildArm` 调 `draft.addRegion(GCRegionKind::Arm…)`），`GCRegion` 里 `callSite` 的注释说"臂是一张图时的调用，直到内联"只是旧形态的遗迹。仍然独立的是 `JOIN`（`graph.h:556-566` `GCBrchBody{join}`、`GCJoinBody{brch}`），分支带出多个值仍靠 `branchArmTuple` 拼元组过 JOIN 的一个槽（`builder_control.cpp:798-815`）。
(3) 节点记录不是 16 字节而是 28 字节（`graph.h:365` `static_assert(sizeof(GCNode)==28)`），节点序号是 32 位（`node_kind.h:21` `gc_node_ref_t=uint32_t`），按 256 节点一块分块存储（`graph.h:595-600`）；"每图 65,535 节点"的容量已撤（graph-store 第二版）。
(4) 存储种类实际是 16 个值 + `Dead`：多出 `Each`（16，`node_kind.h:66`）——目标九种里没有 `EACH`，视图层另加了 `EACH`（所以视图是"九种 + EACH"）。

| # | 规定（原文摘一句 + 小节） | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|---|
| GM-1 | 节点收为九种：`DATA PORT OPER FUNC CALL BIND BRCH LOOP GATE`；`CAST/FILL/ACCS` 并入 `OPER`，`JOIN` 并入 `BRCH`（§3.4.1） | 有两套 | 存储 `GCNodeKind`（`node_kind.h:40-90`）仍有 `Fill/Accs/Join/Dref/Bind/Each`；`GCNodeKind::Join` 55 个文件 144 处，`Fill` 32/61，`Accs` 27/42，`Dref` 25/59，`Each` 23/31（grep `src`）；视图 `NodeKind` 另有一套（`kernel/graph/gc_graph_view.cpp:95-125` 适配） | 存储层种类没收；每种消费者（四个后端、导出器、遍）读存储种类 | CC `03-design.tex` §3.1 只说"每种源构造有稳定的图像，FUNC/CALL/EACH 节点"，不陈述九种；否 | 约 170 个文件；动冻结块格式与各后端 |
| GM-2 | `CAST`、`COPY`、`SYNC` 删除；转换是 `:op/cast` 调用，拷贝由内存规划后期插入，语义图上没有（§3.4.1、§5.1 注） | 部分实现 | 三种枚举值已删（`node_kind.h:50-52,73-75`）；但前端仍造/读 `:op/copy`：`builder_helpers.h:365-385` `isCopyNode`、`builder_variables.cpp:855-866`（默认 Legacy `var` 降级用）；`:op/copy` 在 26 个文件出现 | 设计要求"建图期不造拷贝节点"，默认降级仍造 | 否 | 随 `var`→SSA（B8）；`compile/src/gir` 约 5 个文件 |
| GM-3 | `BIND` 节点：绑定上下文参数得到函数值，取代 `FILL` 的闭包构造；与 `FUNC` 对称（§3.4.1） | 未实现 | `Bind=9` 仍是"保留、没人创建"（`node_kind.h:44`）；12 处死分支（`GCNodeKind::Bind` 在 11 个文件）；闭包仍由 `FILL`（`GCFillKind` 的 Closure）构造；`std/cpp/function_emitter.cpp:748` 对 `Bind` 只会拒绝 | 新 `BIND` 整件没做；闭包与部分应用仍是 `FILL`+`DATA` 函数常量 | CC §3.1 "Closures created from one source function share its graph and differ in their captured values"（说的是现状形态，不涉及 BIND） | 前端 `builder_call*.cpp`、冻结格式、四后端、cml/cpp 导出 |
| GM-4 | `DREF` 移出图模型，只作建图器内部占位（§3.4.1、Q1） | 部分实现 | 冻结图不含 `Dref`（`node_kind.h:44-45` 注释，`graph_encode` 遇到即报错）；但 `GCNodeKind::Dref` 仍在 25 个文件 59 处（`compile/src/gir/builder_call.cpp` 11、`builder_calls.cpp` 10 等） | 枚举值与建图器占位仍用同一个存储种类 | 否 | 前端 `compile/src/gir` 约 12 个文件 |
| GM-5 | `DEAD` 保留为内部墓碑（§3.4.1） | 已实现 | `Dead=255`（`node_kind.h`）；58 处 | — | 否 | — |
| GM-6 | 结构节点拥有区域；`BRCH` 吸收 `JOIN`，值是被选中那条臂的结果，与 `LOOP` 同形（§3.4.1、RVSDG γ） | 有两套 | `JOIN` 仍独立：`graph.h:556-566`；分支带出多个值仍拼元组过 JOIN 的一个槽（`builder_control.cpp:798-815`）；区域归属已是 `GCRegionKind::Arm`（`graph.h:607`） | JOIN 没并入；多值汇合没有端口组 | CC §3.1 "arms … remain nested graph structure"（成立）；JOIN 并入否 | `kernel/runtime/branch_*`、`draft_*`、前端 `builder_control.cpp`、四后端；动冻结格式 |
| GM-7 | 臂有两种合法形态（子图形态=前端产出；区域形态=内联后），模型都定义（§3.5 BRCH 卡片、Q2 建议甲） | 与规定相反（文档已过时） | 前端直接产区域形态（`builder_control.cpp:988-1010`）；仅留 `GCRegion::callSite` 的"臂是图时"注释 | 文档说前端产子图形态，代码已是设计里的丙（Q2 建议甲） | CC §3.1 说"建好嵌套图结构，不经 CFG"（与代码一致） | 文档改，不动代码 |
| GM-8 | 边只有三种：数据、同步、顺序；"控制边"删除（§1.3、§3.4 与 effects/edges §1） | 有两套 | `DraftEdgeKind{Data,Sync,Order,Ctrl}`（`draft.h:60-70`，自述"Ctrl 是第四种，必须去掉"）；`ctrlInputsOf` 60 个文件 198 处；同步语句双写（`builder_helpers.h:941-950`）；`LinkType::Ctrl` 6 处 | 种类仍在，活性仍沿它走（见 B-edges 第 3 行） | CC §3.3 "Three edge kinds express dependence and order"、"Demand follows data and sync edges"；EC `a-proofs.tex:652` ——陈述了，实现多一种 | 60 个文件；动冻结块格式（控制输入组）与各后端 |
| GM-9 | 每个节点至多一个输出值（§3.4） | 已实现 | 节点记录一个 `typeId`/`dataIndex`（`graph.h:339-341`）；`LOOP` 多状态用元组 | — | 否 | — |
| GM-10 | E1 求值规则：活节点从 `exit` 沿输入可达；位于 BRCH 与 JOIN 之间的节点只在所属臂被选中时执行（§3.4） | 部分实现 | 可达性遍历 `runtime/reachable.cpp`；但"沿输入可达"的输入含控制输入组（`graph_edges.cpp:63-77` `FrozenCycleEdges` 四种边含 `Ctrl`） | 活性仍把控制输入当"被用到"（B-edges 第 3 行） | 同 GM-8 | 同 GM-8 |
| GM-11 | 端口三类（普通/`with`/捕获），都是 `PORT` 节点，区别在图的端口表（§3.4） | 已实现 | `GCGraph::normPorts/withPorts/closureNodes`（`graph.h:1267-1269`）；`GCNativePayload` 三个端口表（`graph.h:698-701`） | — | CC §3.1 "parameters and closure captures enter through ports" | — |
| GM-12 | 标识：`NodeId` 16 位；`TypeId/SymId/OperId/EntityId/OriginId` 32 位；`ModuleId` 16 位；不设 `GraphId`（§3.2） | 部分实现 / 文档内部冲突 | `NodeId` 32 位（`node_kind.h:21`）；`TypeId` 32 位（`core/type/base.h:187`）、`SymId`（`core/symbol.h:40`）、`OperId`（`core/oper_id.h:15`）、`origin_id_t` 64 位（`core/source/ids.h:12`）已有；`EntityId`、`ModuleId` **不存在**（grep `src` 的 `EntityId` 只有无关的 `toEntityId` 字符串函数）；`GraphId`（`runtime/graph_id.h:21` `enum class GraphId:uint32_t`）存在且 107 个文件 755 处在用，与本节"不设"相反，与 graph-store 第二版 4.4"图编号稳定"一致 | 实体表、模块表整件没有；`GraphId` 与 §3.2 相反（graph-store 与 graph-model §2.3 互相矛盾，见 A 表 GS-3/GS-14） | 否 | 实体/模块 id：§3.9 的建图器与链接步；`GraphId` 是文档冲突待裁 |
| GM-13 | 图的字段：`role`（Root/Function/Lambda/Arm/LoopCond/LoopBody/Forwarder/Synthetic）、`entity`、`owner`、`lineage`、`signature`、`ports`、`exit/result` 两个锚点（§3.3） | 部分实现 | 图头无 `role`、`entity`、`owner` 字段（`graph.h:775-1000` 无）；有 `GCGraphDerivation`（`graph.h:754` 声明，派生来历）；四个锚点 `entryNode/exitNode/outputNode/returnNode`+`GCReturnKind{None,Self,LastDataInput,LastCtrlInput}` 仍在（`graph.h:109-114,715-719`）；`outerGraphId_` 仍存（`graph.h:917,1389`），而设计说"outerGraph 不进模型" | 角色/所有者/实体三个字段没有；四锚点没收成 exit/result；`outerGraph` 没删 | 否 | 冻结格式（图头）与各后端；第 7 节步 1 自己把"四锚点收成 exit/result"放到步 3，至今未做 |
| GM-14 | 图的名字三个字符串/调试记录与热数据分开（§3.8、R12） | 部分实现 | `GCGraphDebugRecord{mangledName,name,implKernelUri,declarationFacts,captureNames,…}`（`runtime/graph_build.h:29-44`）：名字仍是两个 `std::string` | 名字没收成 `SymId`；`stableId` 已去掉 | 否 | 小 |
| GM-15 | 名字、类型、算子、位置驻留成编号：类型结构驻留，类型编号相等⇔相同；函数类型不可变（§3.8） | 部分实现 | 类型驻留已做（`TypeId=uint32_t`，节点存 `typeId`：`graph.h:341`）；`OpenFunctionType` 仍在 8 个文件 36 处（建图中函数的可变签名，状态页自述）；形参名仍在函数类型里，只差名字的两个类型相容但编号不同（状态页第 2 步"与设计不同"） | "编号相等⇔类型相同"只有一个方向；函数类型的开放签名仍可变 | 否 | `core/type`、前端；中 |
| GM-16 | 算子表：`OperId`，节点不再内嵌 URI；表项声明 `mayFault`、`callsGraphs`、`elementwise`；认算子靠编号（§3.8、Q1(3)） | 已实现（有保留） | `GCOperBody{op,oper(OperId),…}`（`graph.h:571-576`）；`mayFault` 62 处、`callsGraphs` 55 处；`kernel/facts/facts.cpp:1339` 读 `mayFault`；状态页自述"调度器与遍按 URI 查实现"仍存，`GCOperBody::op` 仍是实现指针缓存 | 实现指针仍缓存在冻结节点负载里（NodeVM 回写，见 GM-33） | 否 | — |
| GM-17 | 位置表：位置编号收成 32 位、按模块连续；节点→位置是与节点平行的一列（§3.8） | 部分实现 | 平行列已做（`GCNodeChunk::origins`，`graph.h:660`）；`origin_id_t` 仍是 64 位全进程编号（`core/source/ids.h:12`）；状态页 3d 自述按模块连续分配"是第 9 步缓存的事" | 位置按模块连续没做 | 否 | 随缓存 |
| GM-18 | `outerGraph` 不进模型（§3.3） | 与规定相反 | `outerGraphId_`（`graph.h:917,1389,1378`）；`outerGraph` 14 个文件 39 处 | 词法外层图仍存于每张图 | 否 | 小 |
| GM-19 | `DATA`：常量；`slot` 为负；函数常量的图在图引用表里（§3.5） | 已实现 | `GCFuncRef`/`refs()`（`graph.h:388`，`:1378` `GraphId *refs, uint8_t *refRoles`）；`staticFunctionGraphOf`（`graph.h:761`）；`DATA` 的 Ctrl 输入"只在改写后出现"此条未核 | `refs` 现为全程序 `GraphId`（步 5 已做，状态页 3c 过时） | 否 | — |
| GM-20 | `PORT`：恰好在端口表一段里，捕获端口有绑定（§3.5、I9） | 部分实现 | 捕获端口有"来源节点"绑定，没有 `Local/Entity(e)` 两种（状态页第 6 步自述；`compile/src/gir/captures.cpp:30` `topLevelValues_`） | `Entity(e)` 绑定没有，因为没有实体表 | 否 | 随实体表 |
| GM-21 | `OPER`：`Norm` 普通实参、`With` 实参；`mayFault` 声明；没声明的按"有效应、可能故障"（§3.5） | 已实现 | `GCOperBody`（`graph.h:571`）；`OperatorTable` 的 `mayFault` 缺省真（状态页第 2 步） | 只有"完全无故障路径"的内建算子声明了不故障；没有遍读它（状态页原话）——`kernel/facts/facts.cpp:1339` 已读 | 只读到一处 | 否 | — |
| GM-22 | `FUNC`：负载是图引用表下标；`With` = 声明的 with 实参 + 被调图各捕获端口的值（§3.5） | 已实现 | `GCFuncRef{ref}`（`graph.h:388`） | — | 否 | — |
| GM-23 | `CALL`：`With` 第 0 条是被调函数值；`GCCallBody` 只有保留字段（§3.5、1.11 包袱） | 部分实现 | `GCCallBody`/`GCCallKind{Indirect}` 仍在（`graph.h:500,106`） | 包袱 1.11 里"保留字段"没清 | 否 | 小 |
| GM-24 | `FILL`：模板 + 填入值；元组/数组/结构体/闭包（§3.5） | 已实现（按现状） | `GCFillBody`、`GCFillKind`（`graph.h:526`）；设计目标是并入 `OPER`/`BIND`，见 GM-1/GM-3 | 同 GM-1 | 否 | — |
| GM-25 | `ACCS`：下标或 `SymId` 字段名（最高位区分）（§3.5） | 已实现 | `GCAccsBody`、`GCAccsKind{TupleIndex,StructKey}`（`graph.h:510,115`） | — | 否 | — |
| GM-26 | `BRCH`/`JOIN` 配对、`With` 比较值、臂表（臂头、臂尾）（§3.5） | 部分实现 | `GCBrchBody{join,armCount}`、`GCJoinBody{brch,armCount}`（`graph.h:556-566`）；臂由 `GCRegion{kind=Arm,owner,index,result}` 表示，不再是"臂头/臂尾"对（`graph.h:607-640`）；`BRCH` 的 `Ctrl` 输入"臂捕获的外部值先于分支就绪"的写法 B-edges 第 10 行记为两套 | 臂表的形态与卡片不同；控制输入仍在 | 否 | 同 GM-6 |
| GM-27 | `LOOP`：两张子图，`role=LoopCond/LoopBody`，条件与体各一张图；子图在图引用表（§3.5 卡片与 §3.6 表） | 与规定相反（文档自相矛盾） | 实现是区域：`GCRegionKind::LoopCond/LoopBody`（`graph.h:609-610`），`GCLoopRef` 注释"the node names no graph at all"（`graph.h:400-409`）；状态页自己说"两张图的循环形式已整条删除" | 卡片、示例图、I13 与 §3.7 表还写两张图；代码按状态页走区域 | 论文 CC §3.1 "condition and body of loop remain nested graph structure"（与代码一致） | 文档订正 |
| GM-28 | `GATE`：Norm 依次是值、区域的写；Ctrl 要等的节点；"什么都不等的 GATE 在提交时消去"（§3.5、I5） | 部分实现 | `GCNodeKind::Gate` 52 个文件 138 处；`GATE` 的 Ctrl 输入仍是控制输入组（GM-8）；提交时消去未核 | 同 GM-8；消去未核 | CC §3.3 "the first data input of a region's exit gate is the region's value" 成立 | 同 GM-8 |
| GM-29 | `SYNC` 汇合点节点（§3.5 卡片） | 与规定相反（文档过时） | `node_kind.h:72-75` 注释"12 was the SYNC node, deleted" | 本节卡片应删；§3.4.1 已写删除 | 否 | 文档订正 |
| GM-30 | 3.6 表：`&&`、`或` 两个短路运算符是分支，右边只在需要时求值（§3.6） | 已实现 | `builder_control.cpp:1992/2021/2029` `buildBranch(origin,value,&two)`；grep 不到 `:op/and`、`:op/or` 在前端的使用 | — | 否 | — |
| GM-31 | 3.6 表：可空收窄 `if x != null then A else B`（§3.6） | 部分实现 | 未单独核到收窄实现；`builder_control.cpp:1142-1166`（`??`/`!!`）为同类分支 | 未核 | 否 | — |
| GM-32 | 3.6 表：`var x = v`、读、赋值是 `:var/new`/`:var/get`/赋值算子三种 `OPER`，`x` 绑定单元（§3.6 建议写入） | 与规定相反（后被设计原则 3.5 的 11-15 裁定取代） | 默认 `LoweringMode::Legacy`（`compile/src/gir/lowering_mode.h:7-23`）：每个 `var` 建 `cell`；`:var/new` 在 `src` 40 处；`--lowering ssa` 仅为选项 | 裁定是 `var` 化成 SSA、无单元；默认仍建单元 | CC `03-design.tex` §3.2 "var … names a sequence of values … in static single assignment form"；CC `05-evaluation.tex:83` 自述"The main performance lowering is not the target SSA design"——论文陈述了 | 前端 `compile/src/gir` 约 10 个文件；各后端不动（无 cell 后更简单） |
| GM-33 | NodeVM 对冻结图 `const_cast` 写算子指针要消失；执行计划由 `ExecPlan` 共用（§4.1、§5.1(2)、步 3） | 部分实现 | `ExecPlan` 已是 `std.execPlan` 事实种类（`runtime/exec_plan.h`，`execPlanOf` 17 处）；`GCOperBody::op` 仍作为"调度器解析后的实现缓存"在冻结负载里（`graph.h:571-574`）；NodeVM 只对**入口图**做一次 `const_cast`（`std/nvm/nodevm.cpp:974`，`applyFrom`），不再回写算子指针 | `GCOperBody::op` 字段本身没删；入口 `const_cast` 是另一件事 | 否 | 小 |
| GM-34 | 冻结块：节点 16 字节定长、输入表 2 字节、负载 4 字节字、图头 64 字节、`uses` 不存（§4.1） | 部分实现 | 节点 28 字节（`graph.h:365`），32 位偏移与序号；负载按 8 字节字（`graph.h:347`）；`uses()` 按需建（`GCUseIndex`，`graph.h:728`）已做；每条边只存一份已做 | 字节数与设计不同（28 对 16；容量上限已被 graph-store 取消） | 否 | 状态页 3b 自述 |
| GM-35 | 一个草稿类型，前端与遍共用；堆分配次数与节点数无关；冷信息不再以节点指针为键的哈希表（§4.2、步 4） | 部分实现 | 前端已建在 `GraphDraft` 事务里（`graph_txn.h`、`currGraph_->transaction().edit()` 在 `builder_control.cpp:757+`）；建图器的哈希表（`topLevelValues_` 等，`builder.h:443`）仍在；"每节点 67 次 malloc → 个位数"的验收数字未核（无二进制） | 步 4 验收数字没有读数 | 否 | 未核 |
| GM-36 | 快照与局部提交：`Program` 不可变、`commit()` 只重新冻结 `edit()` 过的图、图编号不变；删 `GraphDraftGroup` 与全闭包重编码（§4.3、§5.1(3)、步 5） | 部分实现 | `Program` 是 `GraphId→版本` 表（`program.h:1-18`）；`GraphDraftGroup` 仍在 20 个文件 52 处（`draft_session.h:446`）；`GraphDraft::decode` 整张解码（见 A 表 GS-*） | 没有按需 `edit()` 的覆盖层；`GraphDraftGroup` 没删 | CC `04-implementation.tex:45-47` "选择性提交、未改图共享"（粒度为图，成立） | 见 A 表 |
| GM-37 | 没有单独的"程序"层，程序就是 `main` 函数值（§2.2/§3.1 题注、设计原则 2.3、负责人 11-18） | 与规定相反 | `class Program`（`program.h:39`）；`Program` 在 `src/kernel` 74 个文件；函数值持有 `Program`+`GraphId`（`program.h:5-7`） | 设计两处矛盾（graph-store §9.2 走程序表） | CC `03-design.tex` §3.1 "the function value of the entry point represents the whole program without a separate program-level representation"——论文陈述了，实现有程序层 | 全内核；动冻结块与各后端 |
| GM-38 | 模块表、实体表：每个实体"模块+限定名+重载判别"；值是 root 上的节点（§3.9.1） | 未实现 | 无 `EntityId`/`ModuleId`；实体=root 节点，`topLevelValues_` 记所属模块与名字（`builder.h:443`、`builder_expr.cpp:616`）；状态页第 6 步自述"没有单独做成表" | 缺实体表；缓存、诊断显示名、ONNX 初始化器名都要它 | 否 | 前端 + 模块；中 |
| GM-39 | 三步加载：声明、建图、链接；顶层声明与书写顺序无关；`ModuleValueCycle` 带整条链（§3.9.4、步 8） | 已实现 | `CompileStage{None,AST,GCT,Declared,Done}`（`core/module/userdef.h:33`）；`ModuleValueCycle`（`compile/src/gir/builder.h:319,382,392`）；`ClosureCaptureAfterSelfCall`/`ImportCycle` 已无命中，递归余下情形为 `CaptureAfterRecursiveCall`（`captures.cpp:136`） | 递归中"调用自己之后才第一次用到变量"仍报错而不在链接步补（状态页自述） | 否 | — |
| GM-40 | 捕获接线挪到链接步，写入追踪也成为链接步不动点（§3.9.4 第 1–3 步、§10 第 2 条） | 部分实现 | 状态页第 8 步自述 `recordWrite` 仍在建图时做 | 效应摘要不动点在链接步，写入追踪仍在建图步 | 否 | 中 |
| GM-41 | 接口与接口指纹（§3.9.3、Q4） | 未实现 | `src` 内无指纹实现；`fact_persist.h:5` 写"There is no module cache" | 整件没做（依赖缓存） | 否 | 随缓存 |
| GM-42 | 模块缓存 `.cmc`：文件格式、失效条件、装载（§4.5–4.8、步 9、Q5） | 未实现 | 全树 grep `__cmo__|moduleCache|\.cmc` 只命中文档与注释（`operator_table.h:43`、`fact_persist.h:5`）；`docs/cli.md` 仍写 `--no-cache` 选项（含义为"模块缓存"，指进程内缓存，`tiles/README.md:132`） | 整件没做 | 否 | 新代码约 1,900 行（设计估计）；不动现有后端 |
| GM-43 | 不变量 I1–I9、I11（单图结构）（§3.10） | 部分实现 | `validateRuntimeGraphPayload`（`runtime/graph.cpp:3072`）、`validateRuntimeRegions`（`:653`）；I3 无环、I10 边两端类型相容已查（`runtime/graph_edges.cpp:1-20` 文件头、`typesCompatible` `:1100`）；I2"各段条数符合种类"、I9"端口表三段互不相交"未逐条核 | I2、I9 未核 | 否 | — |
| GM-44 | I10 类型：每条数据边源类型可赋给目标期望类型，默认只对前端产出查一次 | 已实现（且更严） | `graph_edges.cpp`（提交时查，文件头"checked at every commit"） | 设计的"调试构建/--verify-graphs 分级"未采用，每次提交都查 | 否 | — |
| GM-45 | I14 效应不超出声明 | 未核 | 没找到提交时"节点算出的效应 vs 声明"的比对（grep `exceeds` 只命中槽位范围） | 未核 | 否 | — |
| GM-46 | I15 C1：有 `Entity(e)` 捕获的图，被直接调用处传了它；I16 root 无环、所有者列覆盖每个节点 | 部分实现 | 捕获传递在链接步取不动点（状态页第 6、8 步）；root 所有者列无（无实体表） | I16 的所有者列没有 | 否 | 随实体表 |
| GM-47 | I17 图上的类型已确定，不带 `Auxiliary` 标志 | 已实现 | `validateRuntimeGraphTypes`（`runtime/graph_types.cpp:136`） | — | 否 | — |
| GM-48 | 加载新节点种类等的兼容规则：不认识的种类报错或当黑盒（§3.11） | 未核 | 未找到版本号 `主.次` 写在 `Program` 上的代码（grep 未做深查） | 未核 | 否 | — |
| GM-49 | 5.1(1) 只读视图 `ProgramView`/`GraphView`/`NodeRef`，冻结图与草稿都实现（§5.1） | 已实现（适配器形式） | `kernel/graph/graph_view.h`；`NodeKind::` 2348 处（`src`，169 个文件） | 底下仍两种表示，视图是门面 | 否 | — |
| GM-50 | 5.1(2) `ExecPlan` 每图一份、共用（§5.1） | 已实现 | `exec_plan.h`（事实种类 `std.execPlan`，`execPlanOf` 17 处） | — | 否 | — |
| GM-51 | 5.1(3) `Rewrite tx`：`edit()` 取草稿、`create()`、`commit()` 只重冻结被改图（§5.1） | 部分实现 | `GraphTransaction`（`graph_txn.h`）、`Program` 提交；整张解码见 A 表 | 同 GM-36 | CC `04-implementation.tex:43-47` | 见 A 表 |
| GM-52 | 5.2 Camel 一侧 `graph` 模块：`Program/Graph/Node/Edit/Term` 值、`graph::apply`、`graph::rule(lhs,rhs)`、`graph::with_graph`、`graph::rewrite`（§5.2，本稿 2026-10-19 起被取代） | 有两套（接口形态不同） | 实际 `src/stdlib/graph.cml` 导出 `Graph/Draft<F>/Node<T>/Region/…`、`open/replace/erase/commit/abort`、`inputs/users/kind/callee…`（`graph.cml:45-712`），无 `Program`、`Edit`、`Term`、`apply`、`with_graph`；规则由 `rules.cml` 与 `rule` 声明承担 | §5.2 是已被取代的方向草案，现行接口见 graph-editing | CC §4（view/edit） | 文档标注 |
| GM-53 | 第 7 节步 1：删 `validate.cpp`、`looped_`、`BIND/DREF` 死分支；四锚点收成 `exit/result` | 部分实现 | `validate.cpp`/`looped_` 零命中（已删）；`debug_json.cpp` 保留（`compile/src/gir/debug_json.cpp`，有调用点）；`Bind` 死分支仍 12 处；四锚点未收（GM-13） | `BIND`/`DREF` 死分支没清；锚点没收 | 否 | 小 |
| GM-54 | 步 2 驻留表（符号、类型、算子） | 部分实现 | 见 GM-15/16；符号表 `core/symbol.h`；类型驻留 `core/type/intern.h`；状态页的验收数字（每图 200 字节以内）未达（自述 281） | 数字未核（无二进制），自述未达 | 否 | — |
| GM-55 | 步 3：冻结块新排布 + `ExecPlan` | 部分实现 | 见 GM-34、GM-50；3a 帧布局进图块（`TupleType::constructFrameLayout`，`tuple.cpp:143`）但仍是 `TupleType` 对象不是 `TypeId` 数组；状态页自述 | 帧布局不是 `TypeId` 数组 | 否 | — |
| GM-56 | 步 5：`GraphId` 稳定、图表、`Program` 快照 | 已实现（部分） | `graph_id.h`、`program.h` | 局部提交的覆盖层未做（GM-36） | 否 | — |
| GM-57 | 步 6–8：实体与公共 root、导入值、三步加载 | 已实现（实体表除外） | 见 GM-38/39；`export let` 导出 root 节点；`ModuleValueCycle` | 实体表没做成表 | 否 | — |
| GM-58 | 步 10：`LOOP`（节点、校验、转储、降级）；短路运算符转分支；可空收窄 | 已实现 | `GCNodeKind::Loop` 64 个文件 124 处；`runtime/loop.h`；GM-30 | 收窄未核（GM-31） | CC §3.1 | — |
| GM-59 | 步 11：Camel 一侧 `graph` 模块 | 已实现（形态不同） | `src/stdlib/graph.cml`、`src/stdlib/graph/*.cpp` | 与 5.2 草案不同，见 GM-52 | CC §4 | — |
| GM-60 | 步 9：缓存 | 未实现 | 见 GM-42 | 整件 | 否 | — |
| GM-61 | 第 8 节命名空间 N1（块内不带前缀查找）、N2（`using` 在块内生效；歧义在使用处报）、N3（优先级一条规则）、N4（`import a from m` 引入名字；`import m as x` 别名）、N5（命名空间内 `let`）、N6（退 `use`）、N7（模块自称）、N8（显示全名） | 已实现 | `test/plans/feat/compile/namespace_rules.plan.toml`：p08 值在命名空间内、p09 `ImportNameNotExported`、p10 `import lib as L`、p11 `import {a as b}`、p12 `use` 是语法错误、p14 `SemanticDiag::AmbiguousName`；`src/compile/src/gct/builder_type.cpp:1700` AmbiguousName；`test/cases/compile/namespace_rules/` 有 p01–p33 | N8（显示全名）只核到图名一项，未逐项核；再次打开的同名命名空间块不共享 `using`（状态页自述） | 否 | 小 |
| GM-62 | 第 9 节 Q1：`BIND`/`DREF` 移出；高阶算子保持为 `OPER`+`callsGraphs`；加 `mayFault` | 部分实现 | `DREF/BIND` 仍在存储枚举（GM-1）；`callsGraphs`/`mayFault` 已加 | 同 GM-1 | 否 | — |
| GM-63 | Q9：`var` 上下文参数的部分应用是编译错误（`VarContextParameterCannotBeBound` 0x03000216） | 已实现 | `compile/src/gir/builder_calls.cpp:539` 报该诊断；`messages/semantic.cpp:1889` 定义 | 无 | 否 | — |
| GM-64 | 附录 B 的缺陷：D1 `using` 同名静默取先写的；D2 `import sqrt from math`；D3 函数体里的 `using` 漏到整个模块；D4 带类型标注的结构体字面量；D5 死代码 | 已实现（D1–D3、D5） / D4 未核 | D1–D3 见 GM-61；D5 见 GM-53 | D4 未核 | 否 | — |

### G 表自己的小结

行数 64；现状计数：已实现 22，部分实现 25，未实现 5（GM-3、38、41、42、60），与规定相反 6（GM-7 文档过时、18、27 文档矛盾、29 文档过时、32、37），有两套 4（GM-1、6、8、52），未核 2（GM-45、48）。其中"文档过时/文档矛盾"的几条（GM-7、27、29）是文档要订正，不是代码要改。

### 仍未决的规定（graph-model 自己标为待定/建议）

- §3.6 表里标"建议写入"的 15 行（Q10：补进设计原则 2.1 对应表）：原则文档是否已补，未核。
- §5.2 整节"是方向性的草案"，已被 graph-store 第二版取代，不计差距。
- §9 Q1–Q10、N1–N4、N6 页首自述"已按本稿建议定下"，Q11 已按 (a) 实施；Q9 最后一项"`x != null` 在任何位置都有定义"为建议，未裁。
- §10 "最不放心的地方"七条是风险记录，不是规定。

---

# A 表：graph-editing / graph-store


审计基线：`audit-tree` @ integration 91b8cfe146，只读。没有二进制可跑，故凡要执行才能知道的读数（扫描语料的数、测试是否通过）一律写"未核"，只引文档自报值并标明。

约定：证据里 `文件:行` 都是亲眼读到的；"grep 无"指我在 `src test examples` 下实际 grep 过且零命中。规模列的"冻结块"指 `GCNodeChunk`/`GCGraph` 的落盘/驻留格式；"后端"指 nvm/fvm/jit/prl/cpp 各执行后端。

现状取值：已实现 / 部分实现 / 未实现 / 与规定相反 / 有两套 / 未核。

---

## 表 1：`docs/design/graph-editing/README.cn.md`

| # | 规定（原文摘一句 + 小节） | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|---|
| GE-1 | 图操作只写在三处：规则、`view`、`edit`；`graph_of/graphs_of/Txn/open/commit/abort/add_constant` 删除（§1、§11） | 有两套 | 块语法在：`parser_expr.cpp:89-93`、`builder_expr.cpp:208`。旧接口仍公开且在用：`graph.cml:78/83/511/653/669/674` 仍导出 `graph_of/graphs_of/open/add_constant/commit/abort`；`opt.cml:32` 导入 `open,commit,abort,graphs_of`，`opt.cml:289/365/474` 用 `open(f)`/`commit::<F,F>`/`abort(d)`；`examples/*.cml` 3 处、`test/cases/**/*.cml` 53 个文件用 `open(`/`commit(`；块语法只有 `src/stdlib/analysis.cml:232`（1 处 view）、`test/cases/modules/graph_pass/read_edit_read.cml`、`test/cases/probe/**` 40 个文件。`Txn<F>` 已删（`graph.cml` 无）| 块语法已有，但全部库遍与例子还在走 `open…commit`，`graph_of/graphs_of` 编译器降级也要用（`builder_expr.cpp:426`）| CC：`04-implementation.tex:33` 说 view/edit 是程序读写图的方式，`figures/fig-cse-full.tex:6` 声称 stdlib/opt.cml 的 cse 是 edit/view 块形——**实际 opt.cml 的 cse 不是**，不符；ECOOP：`rewriting.tex:35-37` | 迁移 `opt.cml`（≈7 个入口）、`examples/case-study`、53 个测试 .cml 到块写法；删 5 个公开名并让降级不再发 `graph_of`；`graph.cml`、`builder_expr.cpp`、`txn.cpp`；不动冻结块，不动后端 |
| GE-2 | 句柄出不了块：作用域标签 β，块值/块外 Ref/逃逸闭包/帮助函数泛型四条（§1、§4） | 未实现 | 无标签：`graph.cml:45-58` 的 `Graph/Node/...` 是无标签类型；`builder_expr.cpp` 无任何逃逸判断；`test/cases/probe/editview_b/escapes_accepted.cml:1-6` 自述"类型检查器今天接受所有这些形状"；`test/plans/probe/editview.plan.toml:169` 的 sec12_escape 自述"Unverified…期望 exit 1 无论什么原因都成立"；`graph-editing/README.cn.md:213` §11 自己也写"句柄类型带上块标签：本轮不标" | 整节没有实现；§11 与 §4 互相矛盾（§4 说已定）| ECOOP：`rewriting.tex:35-39` **陈述了**（标签像 runST，类型保证句柄出不了块，运行期印戳）——实现无；CC 无 | 类型检查新增块作用域标签，`gct/builder*.cpp`、`builder_type.cpp`、类型系统；不动冻结块与后端 |
| GE-3 | 图算子（签名提到句柄类型的函数）只能在块里调用；用户帮助函数自动归位（§3） | 未实现 | `opt.cml:32` 在任何块外导入 `Node,Graph,Draft`，`opt.cml:39-81` 块外写 `func op_text(n: Node)`；`builder_type.cpp:1674-1678` 只是"在块体里额外可见块头模块导出的类型"，块外照常可经 import 命名 | 句柄类型在块外照样可用，没有"只能在块里调"的检查 | 否（ECOOP 只陈述句柄不外逃，不陈述此条）| 同 GE-2 |
| GE-4 | 改图算子只收 `edit` 块句柄；`view` 节点给 `replace` 报"`replace` 需要 `edit` 块里的节点"（§3） | 未实现 | `graph.cml:519` `replace(old: Node, new: Node)` 不分块种；运行期只拒"已发布程序的节点"：`txn.cpp:195-198`、`txn.cpp:164-168` 的 InvalidArgument | 无编译期区分，只有运行期故障 | 否 | 随 GE-2（句柄类型要带块种）|
| GE-5 | 关键字只用在块边界：`view`、`edit` 加已有 `rule`（§3、§15） | 已实现 | `parser_expr.cpp:89-93`（`edit`/`view` + 标识符 + `=` 才触发）| — | 否 | — |
| GE-6 | 两种块是表达式，能嵌套；`edit` 值是新函数 `G!`，`view` 值是体的值（§2、§15.1） | 已实现 | `parser_expr.cpp:1724-1738`；`builder_expr.cpp:208-466`；`test/plans/feat/compile/edit_view.plan.toml:7-41`（edit 值是函数、view 是自己的语句）| — | CC：`04-implementation.tex:33` | — |
| GE-7 | 块体里不写 `return`，是编译错误，诊断原文"块走到尾才结束；不想改就不写编辑"（§2） | 已实现 | `builder_expr.cpp:216-221`；`semantic.cpp:1961-1965` | `builder_expr.cpp:265-270` 的注释仍写"体里写 return 会结束体而提交仍然运行"，与上面相反，是过期注释 | 否 | 改注释，1 文件 |
| GE-8 | `edit` 值类型 `G!`，`G` 来自块外期望类型，无期望时取 `f` 的类型；期望不是函数类型就报错（§2） | 已实现 | `builder_expr.cpp:304-325`（`EditBlockTypeNotAFunction`，`semantic.cpp:1969`）| — | 否 | — |
| GE-9 | 块头可以写 `=> 类型`：`edit g = f => Step { … }`（负责人 11-23，§2、§15.1）| 未实现 | `parser_expr.cpp:1727-1738`：块头只解析 `ident = logicalOr` 再 `{`；grep `(edit\|view) x = … =>` 仅 `test/cases/probe/editview/p_replace_after_the_fix.cml:3` 的 lambda，不是块头类型 | 语法缺 | 否 | 解析器 + AST + GCT 各 1 处；不动冻结块与后端 |
| GE-10 | `edit` 对外是纯的：草稿在块边界按效应遮蔽；体内外部访问才让整个表达式有效应；单独成句且值没人用报"结果没人用"（§2、§5）| 部分实现 | 遮蔽与足迹在：`graph/module.cpp:306-318`（`open` 只 allocates draft）、`test/plans/feat/probe/block_footprint.plan.toml:13-24`；"结果没人用"没有块专用诊断，只有通用 `UnusedPureResult`（`semantic.h:111`）是否覆盖块值未核 | 块值被丢弃的诊断未核 | 否 | — |
| GE-11 | 块编译成普通闭包的一次调用；`edit` 套 `attempt(closure)()`，闭包体内 `open(f)`、块体、末尾 `commit`（§5）| 已实现 | `builder_expr.cpp:278-282`（open/commit 按算子 id）、`:349-353`（体=open、块体、commit）、`:440-447`（`kFaultIsolationName`）| — | CC：`04-implementation.tex:33` 同；ECOOP：`rewriting.tex:29`、`:46` 说"块编成**一个新算子**"，与现实现（普通闭包 + open/commit 调用）不同 | 改 ECOOP 稿措辞，不动代码 |
| GE-12 | 块体对遍透明；编辑与查询算子按读写的资源排序（`graph`、`spelling`、草稿）（§5）| 部分实现 | 按草稿资源排序在：`graph/module.cpp:296-330`；`spelling` 在：`graph.cml:72`、`:396`；查询算子本身没有声明 `uses graph`（`graph.cml` 全文无 `uses`）| 读图资源 `graph` 只声明、未见查询算子带它 | 否 | 声明表 + 推断，小 |
| GE-13 | 中途失败不需回滚：草稿是 `f` 的写时复制，故障沿顺序边到隔离边界变错误值（§5、§6.4）| 已实现 | `builder_expr.cpp:262-272,440-447`；`draft.cpp:938-1075`（decode 拷贝）| — | 否 | — |
| GE-14 | 对已关闭草稿的任何操作带位置产生故障 `DraftClosed`（§4）| 部分实现 | 操作被拒：`txn.cpp:170-175`、`:196-198`；但抛的是 `RuntimeDiag::InvalidArgument`。`FaultKind::DraftClosed` 只有名字（`operator_semantics.h:340`、`operator_semantics.cpp:347`），grep 无任何抛出点 | 故障类名不是 DraftClosed | 否 | 1 处换诊断码 |
| GE-15 | 规则应用走同一套：`rewrite/run/saturate` 内部是一次 `edit`，共用草稿与提交（§5）| 部分实现 | C++ 引擎经 `GraphDraftSession`+commit：`std/macro/rewrite.cpp:80`、`draft.h:363-373` 的 `EditKind`；不经块降级 | "同一套"在内核层成立，语言层不是 `edit` 块 | CC：`04-implementation.tex:43`「Every graph transformation uses a draft」已陈述且成立 | — |
| GE-16 | 执行时机不归块管，早期阶段要做就标 `#macro`（§5）| 未核 | 无 | — | 否 | — |
| GE-17 | 没有"程序"这一层：`edit d = f` 的草稿是 `f` 加可达全部图，块尾一次提交，全成或全不成（§6.5）| 部分实现 | 语言面成立：`graph.cml:511` `open(f)`、`graphs(d)`（`:117`）；内核里 `Program` 仍是核心类：`runtime/program.h:39`，`Program` 在 `src` 出现 1145 处/247 文件 | 内核仍有程序层（同 GS-14）| ECOOP/CC 无此陈述 | 见 GS-14 |
| GE-18 | `nodes/graphs` 按规范顺序；读拼写的查询需 `uses spelling`，两种块都不放宽（§6.6）| 已实现 | `graph.cml:101-111`、`:396-403`、`:72` | — | ECOOP：`rewriting.tex:28`「canonical numbering…notation」已陈述 | — |
| GE-19 | 草稿上的 `nodes` 答"造出来的顺序"，用 `nodes_before_edits` 才能和发布图对上（§6 末）| 已实现 | `graph.cml:111` | — | 否 | — |
| GE-20 | `replace(old,new)`：类型相容、不成环、`new` 对读者可见；锚点只改接不删（§7、§8）| 部分实现 | 不成环/同图：`txn.cpp:282-285`；锚点改接：`txn.cpp:293-320`；**类型相容与"`new` 在读者看得见的区域"** 在 `replaceKernel` 里没读到，是否在 `replaceNode` 未核 | 当场检查两项未核 | 否 | — |
| GE-21 | `erase(n)`：值没人读、不是锚点；效应节点照样能删（§7）| 部分实现 | 没人读/锚点：`txn.cpp:326-345`；"效应节点连同出口 GATE 上的用处一起删"未读 | 效应节点删除路径未核 | 否 | — |
| GE-22 | `eval(n)` 就地算成常量（§7）| 已实现 | `graph.cml:549`（返回 `Node?`，设计写"交出常量节点"）| 返回可空 | 否 | — |
| GE-23 | `inline(at, fn, args…)`：拼入 `at` 的区域，链上语句接过位置；体带写时挂到区域出口 GATE（§7）| 已实现 | `graph.cml:585`、`:599`（另有设计没有的 `inline_call`）；`draft_inline.cpp:2413` | — | CC：`04-implementation.tex:33` 点名 `inline` | — |
| GE-24 | `outline(nodes)`：交出**函数值**，不带草稿句柄，可交出块；类型由期望类型推出，含访问时按⑥检查（§7、§15.3、§8.1）| 与规定相反 | `graph.cml:628` 返回 `Node`（调用节点）；文档 `graph.cml:620-626`：段内"无访问、无顺序、无链位置"否则拒绝 | 返回类型不对；带访问的段被拒（设计要放行并按⑥检查）| CC：`05-libraries.tex:18`、`04:32` 点名 `outline` | `graph.cml` + `draft_outline.cpp`；不动冻结块 |
| GE-25 | `order(a,b)`：不成环；两端不同区域先各自提升到公共区域代表（§7）| 已实现 | `txn.cpp:683-723`（`commonRegionOf/representativeIn`）| — | CC：同上 | — |
| GE-26 | `add_param(d)` / `add_param(d, at: k)`，类型从期望类型推出，签名由块头声明（§7、§15.3）| 部分实现 | `graph.cml:647`：`add_param(like: Node)`；无 `at:`；无期望类型推导；`graph.cml:635-645` 自述签名要调用者另写，因块头类型未实现 | 形参形状与位置、块头联动缺 | 否 | 依赖 GE-9 |
| GE-27 | `replace(exit(d), v)` 换出口值，可以是另一种类型（§7、§15.3）| 已实现 | `txn.cpp:293-320`；`EditKind::ExitValue`（`draft.h:371`）| — | 否 | — |
| GE-28 | 新节点只能由已类型检查的 Camel 代码产生，不提供"按算子名造节点"（§7）| 部分实现 | `graph.cml` 无按名造节点；但 `add_constant(g, value)`（`:653`）直接造常量节点 | `add_constant` 仍是造节点入口（GE-1 要删）| 否 | — |
| GE-29 | 写分析的两样查询：以节点为键、规范顺序遍历的映射；从调用节点取被调函数的**函数值**（§7）| 未实现 | `callee(n)=>Graph?`（`graph.cml:348`）不是函数值；节点作键的映射无：`opt.cml:113` `Map<int,int>` 用 `id(n)` 的整数；`graph.cml:447-452` 草稿节点 `id` 被拒 | 两样都缺 | 否 | `graph.cml` + 比较/哈希进类型系统 |
| GE-30 | 提交检查：结构、作用域、类型、无环、区域与锚点；签名与声明一致；效应包含；顺序完整（§8）| 已实现 | `graph.cml:660-668` 文档；`draft_session.cpp:2150-2175,2262-2330`（`commitViolation`）| — | CC：`04-implementation.tex:45` 已陈述 | — |
| GE-31 | 错误值指回发起改动的那条语句的源码位置（§8）| 已实现 | `draft.h:385-389` `EditNote.origin`；`draft_session.cpp:2271-2272` | — | CC：`04-implementation.tex:49` 图例 | — |
| GE-32 | 分档：只用不新增访问的算子的块，发行构建不查效应/顺序；调试构建一律全查；**不设**跳过检查的"可信"模式（§8、§8.1）| 已实现 | `draft_session.cpp:2278-2293`（NDEBUG 分支）；`draft_edit.cpp:159` `editTier` | — | CC：`04-implementation.tex:45` | — |
| GE-33 | 每种编辑可能破坏哪几项、提交按并集查（§8.1 表）| 已实现 | `draft.h:363-373`、`:391-396`；`draft_edit.cpp:159-233` | — | CC：同上 | — |
| GE-34 | 块内每一步当场检查（inline 实参类型/可见、outline 边界、order 不成环）并指出源码位置（§8）| 部分实现 | `outline` 边界/`order` 成环：`graph.cml:620-626`、`txn.cpp:683-723`；`inline` 实参类型/可见性未逐项读 | 未核 | 否 | — |
| GE-35 | 读图是对只读资源 `graph` 的访问，记在 `view/edit` 的类型里，不影响 `pure`（§9、§15.5）| 部分实现 | 资源声明：`graph.cml:69`、`:72`；`ReadonlyResourceWritten`（`semantic.h:257`）；块类型是否带 `graph` 读、`pure` 不受影响未核 | 块类型带读未证 | 否 | — |
| GE-36 | 用证明过的规则做的 `rewrite` 不带 `graph`、近似规则带；`grad` 等取决于写法的变换带（§9、§13 "具体名单待定"）| 未核 | 无 | — | 否 | — |
| GE-37 | 规则没有删除保护的开关（原则 9.7；§13、§14.3 待定 5）| 与规定相反 | `rewrite.cml:112/130/162` 的 `with` 仍有 `protect_order, protect_faults`；`protect_order|protect_faults` 出现在 8 个文件（`rewrite.cml`、`writings_deletion.cpp:42-43`、`writings_diag.cpp:277`、`rewrite/proof.cpp:86-88` 等）| 两个开关都还在 | CC 无；设计原则 9.7 同句 | `rewrite.cml` + `writings_*.cpp` + `rewrite/*.cpp` + 测试；不动冻结块与后端 |
| GE-38 | 整函数变换先用 C++ 只经内核接口写成三个骨架，再写成 Camel，C++ 版留作对照（§10）| 部分实现 | `src/stdlib/transforms/*.cpp`（`jvp.cpp/split*.cpp/transpose/vmap.cpp`）都是 C++；`transforms.cml:31` 只声明 `reinterp` | 只有 C++ 版，无 Camel 版 | CC：`05-libraries.tex:25` 说三种整函数操作，不说用 Camel 写 | 大，三个变换重写；不动冻结块 |
| GE-39 | `edit` 可以改签名，改了块头必须写新类型；新增删形参端口、换出口值（§10、§13）| 部分实现 | 提交对照声明的类型/资源：`graph.cml:660-668`；块头类型未实现（GE-9）；增形参见 GE-26 | 同 GE-9/GE-26 | 否 | — |
| GE-40 | `lib/graph/graph.cml` 新增 `inline/outline/order/exit` 一类锚点查询（§11）| 已实现 | `graph.cml:132`、`:561`、`:585`、`:628` | — | 否 | — |
| GE-41 | `probe_handle`、`check_pass_boundary` 改成 `view` 块里的查询（§11）| 未实现 | `graph.cml:701`、`:711` 仍是 `(f: F) => F!` 函数 | 未改 | 否 | `graph.cml` + C++ 实现，小 |
| GE-42 | 测试：另加反例，各报具名诊断：句柄作块值/存块外 Ref/被闭包带走/图算子写块外/`view` 节点交 `replace`（§11）| 未实现 | 5 条里 0 条：`test/cases/probe/editview_b/escapes_accepted.cml` 正是"接受"的读数；具名诊断只有 `BlockBodyExitSkipsTheCommit`、`EditBlockTypeNotAFunction`（`semantic.h:507-508`）| 随 GE-2/3/4 | 否 | — |
| GE-43 | 单步失败的报错形如 `error[EditStepRefused]: replace at line 2: … (would form a cycle)`（§12）| 与规定相反 | grep `EditStepRefused` 无；实际是运行期故障 `InvalidArgument`，文本"the replacement is the node itself or is computed from it"（`txn.cpp:282-285`）| 诊断名与文案不同 | 否 | 小 |
| GE-45 | 规则/事实也有表达式写法 `rule (x: int) { x * 1 => x }`、`fact (v: int): int …`，可直接写进 `rewrite<[…]>`；只能捕获编译期常量（§15.4）| 未实现 | `parser_rule.cpp:20-36` 的 `atRuleDecl` 要求 `rule <名字>(`，只认声明；grep `(let\|=) (rule\|fact)\s*(::<…>)?\(` 无 | 缺表达式形式 | 否 | 解析器 + AST + 规则编译，中；不动冻结块与后端 |
| GE-46 | 规则两侧可写语句块，`let` 起名，同名语句是锚点（§15.4，原则 9.11）| 未核 | 无 | — | 否 | — |
| GE-47 | 动作规则：右侧写 `edit { … }`，块的值就是新写法；一次应用是小 `edit`，全成或全不成（§16.1）| 未实现 | grep `=> *edit *\{` 在 `test src examples` 零命中；无 `ActionRule` | 整节未做 | 否 | 解析 + 引擎调用 + 草稿保存点联动，大 |
| GE-48 | 饱和里每个编辑操作规定在饱和状态上的含义，不兼容的当场失败、这次应用作废；`saturate` 报告每条规则作废次数与原因（§16.2）| 未实现 | 同 GE-47（无动作规则）；`rewrite.cml:130-162` 无作废统计字段 | 随 GE-47 | 否 | 同 GE-47 |
| GE-49 | 保存点与撤销日志：`rewrite` 里每次改动记撤销，作废倒着走；饱和里新造的节点放临时区（§16.4）| 部分实现 | 撤销快照/日志类在：`draft.h:408-432`（`UndoClass`、`UndoSnapshot`）；"饱和临时区、不登记反向表"未核 | 临时区未核 | 否 | — |
| GE-50 | 施工先后 1：提交分档按用过的编辑种类 → 2：保存点 → 3：动作规则 → 4：用动作规则重写常量折叠，C++ 折叠遍保留对照（§16.5）| 部分实现 | 1 已实现（GE-33）；2 部分（GE-49）；3 未实现（GE-47）；4 未实现：`opt.cml` 的 `fold` 仍是 `open/commit` | 3、4 未做 | 否 | 同 GE-47 |
| GE-51 | `export resource graph readonly` / `spelling readonly`；`uses var graph` 是类型错误；只读资源不与任何访问冲突（§15.5）| 已实现 | `graph.cml:69`、`:72`；`semantic.h:257` `ReadonlyResourceWritten` | — | 否 | — |

注：GE-44 空缺（编号跳过，无此行）。

---

## 表 2：`docs/design/graph-store/README.cn.md`

| # | 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|---|
| GS-1 | 只有一种图：可编辑与冻结不是两种格式（§2.1、§3.7、§8 第 2 条）| 有两套 | 冻结 `GCGraph`（`runtime/graph.h`，`src` 内 1991 处/226 文件）与可编辑 `GraphDraft`（`draft.h:442`，575 处/73 文件）并存；`GraphDraft` 是 `camel::graph::Graph` 的子类；`kernel/graph/graph_view.h`、`gc_graph_view.cpp`、`draft_view.cpp` 用两个适配器抹平；`graph_view.h` 自述"this stage has two representations"| 两种表示靠 `GraphView` 门面共存 | ECOOP/CC 无此陈述 | 极大；冻结块格式、前端、改写、全部后端都碰 |
| GS-2 | 改写的代价与改动成正比（§2.2）| 部分实现 | 只重编码改过的图：`draft_session.cpp:1809-1814,2245`（`edited_`）；块级共享：`graph.cpp:2665-2700`（未变块 `shares++`）；但被改的图整张解码：`draft.cpp:938-1075`（逐节点 `createDecodedNode` + 逐节点用户表）、整张 staging 再比块 | 代价按"被改的图的大小"而非"改动大小" | CC：`04-implementation.tex:45-47` 陈述"选择性提交、未改图共享"，成立到图粒度 | 中；`draft.cpp`、`graph.cpp`；动冻结块构造但不动格式；不动后端 |
| GS-3 | 图的身份就是值本身，不另设编号；进程内身份是值（§2.3、§4.4）| 与规定相反 | 身份是 `GraphId` 数：`src` 内 `\bGraphId\b` 573 处/98 文件；`Function` 持 `(Program*, GraphId)`：`core/rtdata/func.h:111-112`；值形式 `camel::graph::Graph` 只有前置声明，"When `Graph` gets members…"（`graph_view.h` 约 100 行）| 图值没有成员，所有人仍以 GraphId 指图 | 否 | 极大；各后端、事实库、调试器都用 GraphId |
| GS-4 | 节点编号在同一版本线上不随改写变化：新节点取新号，删除留墓碑编号不复用，只在显式整理时重编号并出旧到新对应表（§2.3、§4.4）| 与规定相反 | 每次提交只编码活节点：`compile/src/gir/graph_encode.cpp:443` `liveNodesOf`；`GCNodeKind::Dead=255` 只是占位（`node_kind.h:88`）；grep 无"旧到新对应表"；`facts.h:49-52` 自述"被提交挪动或重编号的节点读作已变" | 提交即压实编号，事实/标签按节点迁移的前提不成立 | 否 | 大；改编码、`draft`、事实库、调试器；动冻结块（需墓碑）；动后端的节点号读取 |
| GS-5 | 任何"谁引用了 X"都由按版本维护或缓存的索引回答，没有扫描式引用查找（§2.5、§4.5）| 部分实现 | 每图使用者索引按需建缓存：`graph.h:726` `GCUseIndex`、`:1234 uses()`；草稿里用户表：`draft.cpp:2003-2033`；程序级引用索引没有（grep `callersOf/referrers/ReferenceIndex` 无）；`visitDraftGraphs` 仍从节点重推：`draft_session.cpp:368,1602`；内联器注释仍写"每次成功内联后重扫可达闭包"：`std/cxx/opt/inline/engine.cpp:1271`（虽有 `callBook`）| 程序级引用索引缺；内联仍重扫 | 否 | 中；`draft_session.cpp`、`inline/engine.cpp`；不动冻结块与后端 |
| GS-6 | 值可有多种写法：第一种是节点，其余是附加表里的紧凑条目（算子+输入值），不是完整节点；节点输入指向值不指向节点（§3.1）| 与规定相反 | 写法是完整节点，用 `WritingUnion{a,b,perms,flags,rule}` 日志把两个节点并成一类：`graph.h:278-286`；`draft.cpp:1067-1071`；`GCNode` 输入是 `gc_node_ref_t`（`node_kind.h:22`）| 附加表是"节点间等价日志"，不是紧凑写法条目；输入指向节点 | 否 | 极大（模型）；动冻结块格式与后端读法 |
| GS-7 | 顺序用同步边与顺序边表达，不改成状态值（§3.2、§8 第 8 条）| 已实现 | `gir_canonical.cpp:1332-1333`；`graph.h` `GCGraphOrderEdge/SyncEdge`；`draft.cpp:1040-1062` | 旧 `Ctrl` 输入与 `Gate` 仍并存：`ctrlInputsOf/ctrlOutputsOf` 205 处，`GCNodeKind::Brch/Join/Gate` 390 处（effects 组另审）| 否 | — |
| GS-8 | 区域是同一图里标出的一组节点，不建帧；整体一棵树；每节点记最内层区域；有区域表（§3.3）| 已实现 | `graph.h:606-616` `GCRegionKind`；`draft.cpp:1078-1090` 区域表 | — | CC：`03-design.tex:19` 控制流保持嵌套结构 | — |
| GS-9 | 分支：`if` 是带若干控制区域的节点，**取代** BRCH/JOIN/推算范围（§3.3）| 部分实现 | 臂是 `Arm` 区域（`graph.h:608`）；但 `GCNodeKind::Brch=6`、`Join=7` 仍在（`node_kind.h:49-50`），全树 390 处引用 | 区域有了，BRCH/JOIN 没取代 | 否 | 大；冻结块格式 + 各后端 |
| GS-10 | 循环：LOOP 带两个控制区域，共帧，原生"跳回开头"，不降成尾递归；收集槽 `collectionCount`（§3.3）| 已实现 | `node_kind.h:59-68`；`graph.h:609-610` `LoopCond/LoopBody`；`loop.h` `LoopView` | — | CC：`03-design.tex:19` | — |
| GS-11 | 内联把函数体放进标注区域，记录（被内联的函数，调用处），嵌套内联即嵌套区域（§3.3）| 部分实现 | `draft_inline.cpp:2413` `addInlineRegion(…, inlineSource, kInvalidNodeRef)`：函数记了，**调用处传的是 kInvalidNodeRef**，另设 `setRegionOrigin` | 调用处没记 | 否 | 小 |
| GS-12 | 带标签/装饰器的块是标注区域；影响结果的标签留在节点上（§3.3）| 已实现 | `compile/src/gir/builder.cpp:2027-2029`（建 `Block` 区域、`setRegionAttrs`）；节点 `attrs` 列 | — | 否 | — |
| GS-13 | 带许可的等价：加入写法合法当且仅当在许可集合内；`#requires`、`#strict`；规则新造节点继承标签（§3.4）| 已实现 | `graph.h:281` `perms`；`parser_rule.cpp:42-50` `#requires`；`rewrite.cml` 规则 `ordered/strict`；`test/plans/feat/modules/rules.plan.toml:89` | 继承标签合并规则细节未核 | 否 | — |
| GS-14 | 没有程序快照：程序就是 `main` 这个函数值；函数值 = 图 + 捕获的值 + 一张环境表（§4.2、§4.4、§8 第 6 条）| 与规定相反 | `Program` 仍是核心：`runtime/program.h:39`，1145 处/247 文件；`Function` 持 `program_`+`graphId_`（`func.h:111-112`），无环境表（环境表只在 `graph_view.h:67/288/296` 的注释里）；**本文 §9.2 自己写"程序快照 `Program`…已落地"，与 §4.2 自相矛盾** | 设计两处互相矛盾；代码走 §9.2 | ECOOP/CC 无 | 极大；全部后端、事实库、GC |
| GS-15 | 一次提交只为改过的图生成新版本；没改的块、图共享（§4.2）| 已实现 | `draft_session.cpp:1662,1809-1814,1942`；`graph.cpp:2665-2700` | — | CC：`04-implementation.tex:47` 已陈述 | — |
| GS-16 | 图版本由垃圾回收管理（不用引用计数），图放不移动的图空间，标记清除；不再把每张图登记为根（§4.2、§8 第 12 条）| 部分实现 | GC 在：`graph.h:1519-1531` `GCGraphManager`、`mm::graphSpace()`（`graph.cpp:2700`）；但管理器仍登记每张图：`graph.h:1659-1662` `graphs_`、`unbound_` | 根与登记表仍在（§9.3 自己放行为"要版本对象"的容器）| CC：`04-implementation.tex:47` 已陈述（"reclaimed like other values"）| 小 |
| GS-17 | 提交：按编辑种类分档，只在碰过的区域及其祖先里校验，签名变化时另查受影响调用者；通过则交出新函数值，否则错误值，原函数值不变；事务提交后消失（§4.3）| 已实现 | `draft_session.cpp:2150-2175,2262-2330`；`commit` 返回 `G!`（`graph.cml:669`）| "事务不是图的一种形态"与 `GraphDraft` 是 `Graph` 子类（GS-1）不一致 | CC：`04-implementation.tex:45` | — |
| GS-18 | 会话之间没有提交冲突，图与函数值不可变，不需要乐观并发与重试（§4.3.1、§8 第 10 条）| 与规定相反 | 根发布用比较交换：`graph.h:1543-1547` `replaceRootIfCurrent`；`graph.cml:667` 的 `commit` 文档仍写 `GraphConflict`（"图在打开后变了"）——该错误值**代码里无抛出点**（grep 仅 `graph.cml:667`）| 有 CAS 语义和一个悬空的错误名 | 否 | 小到中 |
| GS-19 | 并行组合子（如 `par_map<t>(fs)`）的结果按列表位置排列，与调度无关（§4.3.1、§8 第 10 条）| 未实现 | grep `par_map` 在 `src` 无；只有 `unordered_reduce`（`para.cml:34-37`）| 组合子缺（原文用"如"）| 否 | 小（库）|
| GS-20 | 共享结构并发安全：编号原子分配、驻留表分片加锁或无锁、事实可并行且不重复计算（§4.3.1）| 部分实现 | `facts.h` 头注"every member may be called from any thread"（约 66 行）；驻留表分片未核 | 驻留表未核 | 否 | — |
| GS-21 | 字符串 `stableId`、`lineage/serial` 退役（§4.4、§9.2）| 已实现 | `src/**/*.h *.cpp` grep `stableId` 无；`lineage` 只在注释（`specializations.h:155`）| — | 否 | — |
| GS-22 | 每个图有版本号；节点版本是它内容的哈希，不逐节点存标记（§4.4）| 已实现 | `facts.h:41-44` `GCGraph::revision()`；`facts.h:49-52` `nodeContentHash` | — | 否 | — |
| GS-23 | 事实按需增量重算：记录依据的输入事实及版本，输入变了才重算，结果相同则依赖它的事实不重算（提前截断）；`fact` 声明的依赖由引擎自动记录（§4.4）| 部分实现 | 戳与依赖种类：`facts.h:31-52`、`:96-97`（`Anchors/Cone/Node`，Cone 重哈希后相等就继续有效）；依赖是**每个事实种类自己声明**，没有"依据的其他事实"的自动记录；节点被重编号读作变了（GS-4）| 事实间依赖与自动记录缺 | 否 | 中 |
| GS-24 | 节点 32 位编号，各列按固定大小分块，不再有单图容量上限（§4.1、§8 第 1 条）| 已实现 | `node_kind.h:22-23`（`uint32_t`）；`graph.h:365` `sizeof(GCNode)==28`（与文档"16+12"吻合）；`GCNodeChunk`；`src` 内 65534/32766 上限常量 grep 无 | — | 否 | — |
| GS-25 | 多种写法放在附加表中，只有真有多种写法时才存在（§4.1）| 已实现 | `graph.h:256` `kGraphFlagHasWritings`；`graph.h:930 executable()`；`draft.cpp:1067-1071` | 形态见 GS-6 | 否 | — |
| GS-26 | 每个值的使用者索引（CSR）按需建一次缓存在版本上；删除节点打墓碑 O(1)（§4.5）| 部分实现 | `graph.h:726,1234`；草稿删除：`draft.cpp:2003-2033`（改用户表）；"墓碑"见 GS-4 | 墓碑无 | 否 | 同 GS-4 |
| GS-27 | 执行序、分支区间、调用槽位、链接好的被调图地址由可执行状态的版本一次算出，所有后端共用，缓存在版本上，后端不再各自计算，不再使用扩展槽（§4.6、§8 第 6 条）| 已实现 | `runtime/exec_plan.h:1-20`（事实 `std.execPlan`，`std/exec/exec_plan.cpp`）；用户：`fvm/compile.cpp:163`、`nvm/nodevm.cpp`、`prl/taskflow.cpp`、`cpp/program_emitter.cpp`、`cml/cml.cpp:1174`、`tns/topo_node_seq.cpp:73`；`src` grep 扩展槽相关名无 | `exec_plan.h` 头注说"调用链接"，直接地址是否写进计划未核 | CC：`03-design.tex:32` 只提到存储复用 | — |
| GS-28 | 声明标签：函数（图头）、类型声明、字段、参数各有一个标签集合；节点标签驻留集合；内联来源标注区域；源码位置；`let` 名字作为一列，只在有名字时存在（§4.7）| 部分实现 | 节点标签/位置 ✓（`node_attrs.h`、`graph.h:365`）；名字在冷数据：`runtime/graph_build.h:51-54` `nodeNames`；声明标签只有一个 `uint32_t declarationFacts`（`graph.h:910`），内容限"实参是函数的标签"（`graph.cml:355-365` `declaration_tags`）；字段标签只在前端 `Module`（`module.h:250,482`），不在冻结图；类型/参数标签没有 | 类型/字段/参数声明标签无存放处 | 否 | 中；动冻结块（新增声明标签列）；不动后端 |
| GS-29 | 导出为源码所需信息：命名类型声明与模块归属、函数签名、`let` 名、同步与顺序、声明与节点标签、常量（大常量引用旁边的数据文件）（§4.8、2.5）| 部分实现 | 见 PL/RT 表；声明标签、大常量数据文件两项无 | 同 GS-28 | 否 | 见 GS-28 |
| GS-30 | 三层图 API：函数到函数（`view/edit`）、规则、底层节点 API（§5.1）| 部分实现 | 见表 1（GE-1～GE-4）；`rewrite/saturate/extract`：`rewrite.cml:130,144-146`；底层 API：`graph.cml` | 块层迁移未完（GE-1）| CC：`04-implementation.tex:33-37` | — |
| GS-31 | `rule` 声明：`=>` 单向 `<=>` 双向，`when`，`#requires`；规则可导出导入，规则集是 `Rule[]`（§5.2）| 已实现 | `parser_rule.cpp:20-60`；`rewrite.cml`；`test/plans/feat/modules/rules.plan.toml` | — | CC：`04-implementation.tex:37` | — |
| GS-32 | 入库前的随机检验是强制的：测试工具枚举全部 `rule` 声明，按声明的许可运行两边并比较；标准规则库不通过不能合并（§5.2、§5.4）| 已实现 | `test/cases/modules/rules/check_every_rule.cml`；`test/plans/feat/modules/rules.plan.toml:89,149`；`rewrite.cml:162+` `check` | 是否在合并闸门的快层上由计划选择未核 | CC：`04-implementation.tex:37` 「Before a rule enters a library, check…」 | — |
| GS-33 | 不用字符串：节点种类 `enum`；算子用声明来指、比较身份不比较 URI；常量用泛型取；被分析的类型是 `TypeRef` 值，`type_of::<T>()` 取得；节点/值/图可比较、可作映射键（§5.3）| 部分实现 | `NodeKind` 枚举在（`opt.cml:81` `NodeKind::Oper`）；`constant::<T>`（`graph.cml:408`）；`==` 各句柄类型（`graph.cml:680-691`）。**反例**：算子仍按 URI 字符串：`op_name(` 在 `src examples test` 70 处，`opt.cml:39-43,168` 的 `op_text`；`type_name(` 3 处；`type_of::<T>()` 不存在（`graph.cml:333` 只有 `type_of(n)`，`:640` 自述"nothing in the language turns one into a TypeRef"）；节点作键见 GE-29 | 算子按字符串比、无 `type_of::<T>()`、节点不可作键 | 否 | 中；`graph.cml` + 类型系统 |
| GS-34 | 提交校验 Camel 程序造不出坏图；可执行状态由后端入口检查；规则入库前随机检验（§5.4 三条红线）| 已实现 | GE-30；`kernel/execute/pass.cpp:3002` `PassNeedsExtraction`；GS-32 | — | CC/ECOOP：commit 检查已陈述 | — |
| GS-35 | 可执行状态：每个值恰好一种写法、无环、类型正确；后端与导出遍在入口检查，不满足就报错（§3.7）| 已实现 | `kernel/execute/pass.cpp:3002`；`graph.h:930` | — | CC：`04-implementation.tex:37`（"extracts a form by cost"）| — |
| GS-36 | 饱和：并查集合并，同余闭包；预算按轮数与节点数、不计时间（§3.5）| 部分实现 | 同余闭包/并类：`graph.h:273`（`kWritingDerived`）；预算：`rewrite.cml:130` 只有 `rounds`，无节点数上限；时间只量不截（`writings_driver.cpp:482-623`、`rewrite/module.cpp:1171-1190`）| 节点数预算缺 | CC：`04-implementation.tex:37` 「bounded number of rounds」成立 | 小 |
| GS-37 | 抽取：代价函数可替换；标准库提供**贪心与整数规划两种**；整数规划按迭代/节点数设上限；结果无环；保留边界（§3.6）| 部分实现 | 代价函数可替换：`rewrite.cml:144-146` `extract<cost>`、`writings.h:557` `choiceByCost`；无环：`writings_extract.cpp:241-260`；**整数规划没有**（`writings*.cpp`、`rewrite/*` grep `ilp/solver` 无）| 只有一种按代价抽取 | CC：`04-implementation.tex:37` 只说"extracts by cost" | 中（库）|
| GS-38 | 重写消费者迁移：前端建图器在事务中直接建图，删旁路表与第二份草稿（§6）| 部分实现 | 第二份草稿已无（前端与改写共用 `GraphDraft`，§9.1）；旁路表还剩 4 张：`compile/include/camel/compile/gir/draft_graph_builder.h:344-347`；前端建的是 `GraphDraft` 而非事务（§9.4 自己把它排到"之后"）| 4 张旁路表在，前端不在事务里建图 | 否 | 大；前端 + 内联 + 自动微分 + 后端 |
| GS-39 | 自动微分：用底层 API 建新图，**不再直接解码草稿**；`#vjp` 读声明标签（§6）| 未实现 | `stdlib/autodiff/pullback.cpp:4807,4820,5341` 直接 `GraphTransaction::decode(...)` | 仍直接解码 | 否 | 中；`pullback.cpp` |
| GS-40 | 内联、折叠、CSE、DCE：事务中局部改写，只提交改过的图；内联用调用索引维护工作列表；CSE 与算式优化逐步改写成规则（§6）| 部分实现 | C++ 内联有 `callBook`（`inline/engine.cpp:1271`）；Camel 版 `opt::*` 走 `open/commit`（`opt.cml:289,365`）；算式有规则（`opt::algebra`）；CSE 仍是遍，不是规则 | CSE 未规则化；内联仍重扫 | 否 | 中 |
| GS-41 | 事实库键为（图，`NodeId`），按节点版本判断有效性（§6）| 部分实现 | `facts.h:49-52`、`:96-97` | `NodeId` 不稳定（GS-4）使节点版本失效 | 否 | 随 GS-4 |
| GS-42 | 调试器：位置与名字列、内联来源；图按名字路径与源码位置指认（§6）| 未核 | 无 | — | 否 | — |
| GS-43 | Tiles、ONNX：读可执行状态的图与标签；Tiles 的代价函数接入 `extract`（§6）| 未核 | `src/stdlib/tiles` 内 grep `choiceByCost/extract` 仅 `IMPLEMENTATION.md`、`graph_values.h`，没见 `extract<cost>` 接入 | Tiles 代价接 extract 未见 | 否 | 中 |
| GS-44 | 实施顺序 1–9 每步结束全部测试通过，性能用 `test/plans/perf` 对比（§7）| 未核 | 无二进制 | — | 否 | — |
| GS-45 | §9.1：冻结图构造点 1 处（`constructInPlace`）；编码入口 1 个 `encodeToRuntimeProgram`（6 个调用点）；编辑图共用 `GraphDraft`；旁路表 4 张；`runtimeGraphOrigins_` 本轮删除 | 部分实现 | 构造点：`graph.cpp:2850` 一个函数，调用在 `graph.cpp:2812`、`graph_encode.cpp:851`、`draft_session.cpp:591`；编码入口 1 个，**调用点实为 4 处**（`rule_templates.cpp:101,104,112`、`module_source.cpp:469`），文档计数过期；旁路表 4 张 ✓；`runtimeGraphOrigins_` 已删（grep 无）| 文档计数过期 | 否 | — |
| GS-46 | §9.3：删 `registerRuntimeGraphDebugInfo`/`registerRuntimeGraphOrigin`/`runtimeGraphOrigin`；故障路径不再查图级源位置，`makeGraphExecutionSite` 与 `resolveOriginFromSite` 的图级兜底一并删（§9.3）| 部分实现 | 三个名字已删（grep 无）；`makeGraphExecutionSite` 不再查表：`kernel/core/error/runtime.cpp:202-210`；**`resolveOriginFromSite` 仍有图级兜底** `runtime.cpp:73-78`（`debugMap.graphOrigin(site.runtimeGraph->id())`）| 一处兜底该删未删 | 否 | 1 文件，小 |
| GS-47 | §9.3 判据 1：`include/src/modules` 里不再有以地址为图身份的容器（仅限"要版本对象"的容器）（§9.3）| 部分实现 | 仍有 `GCGraph*` 为键的 `unordered_map/set` 约 40 处（`canonical.h:144`、`fact_persist.h:55`、`block_form.cpp:421`、`resources.cpp:234`、`pullback.cpp:1582-1599`、`onnx/exporter.cpp` 多处等）；是否都是"版本对象"而非"哪张图"未逐个核 | 逐个判定未做 | 否 | 小到中 |
| GS-48 | 稳定的"图的值身份"：图值 `Graph` 有成员，调试器用名字路径指认（§4.4、§2.3）| 未实现 | 见 GS-3 | 同 GS-3 | 否 | 同 GS-3 |

---

## 表 3：`docs/design/graph-store/plan.cn.md`（`std::cml` 第一份计划）

| # | 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|---|
| PL-1 | `std::cml` 是翻译遍：读 `Program`，打印**当前图**为可重编译的模块，**返回 `nullptr`**（消费程序，与 `std::jgir` 同类）（§0.1、§3.1）| 部分实现 | `src/stdlib/std/cml/cml.cpp:4999` `return program;`；`std.cml:79` 文档"Prints the graph as Camel source and **hands it on**" | 返回值与计划相反（交还程序）| 否（CC/ECOOP 均无 `std::cml`）| 小 |
| PL-2 | 参数 `out`、`data_dir`、`comments`、`max_literal_bytes`（§3.1）| 部分实现 | 只有 `max_literal_bytes`：`std.cml:79-83`、`cml.cpp:4957`；`std.cml:80-82` 文档写"超过就写成重建它的调用"，与代码"超限整条拒绝"（`cml.cpp:4977-4995`）不符 | 三个参数缺；文档与行为不符 | 否 | 小 |
| PL-3 | `acceptsWritings()` 为假，带写法的图在抽取前被驱动拒绝，遍自己也拒绝（§3.1、§5.11）| 已实现 | `kernel/execute/pass.cpp:3002` | — | 否 | — |
| PL-4 | 拒绝用诊断、进程非零；整段在内存里打完，失败时流上不留半个程序（§3.1、S1）| 已实现 | `cml.cpp:4962-5000`（`CmlUnsupportedConstruct`、`CmlBigConstant`，先渲染后输出）| 计划写 `RuntimeDiag::TranslationRefused`，实为 `SemanticDiag::Cml*`（§2.4 已按后者）| 否 | — |
| PL-5 | 等价判定器：`std::jgir canonical=true` + 独立检查器 `cml_roundtrip.py`，预算用尽不报等价（§2、S0）| 已实现 | `std.cml:70`（`canonical` 参数）；`gir_canonical.cpp`；`test/tools/cml_roundtrip.py`；规格字段逐项未核 | — | 否 | — |
| PL-6 | 第二轮文本稳定：`print(compile(print(P))) == print(P)`（§2.3 第 3 条、S5）| 未实现 | `test/cases/trans/cml_contract.py:244` 只比"同一程序打印两次相同"；没有"把打印结果重编译后再打印"| 判据弱一级 | 否 | 小 |
| PL-7 | 名字保留单独检查：v1 的每个图节点名必须出现在重编译图与打印文本中（§2.3 第 5 条）| 已实现 | `cml_contract.py:190-218` `check_names` | 仅覆盖契约语料 | 否 | — |
| PL-8 | 执行对照：`std::fvm`、`std::nvm` stdout/退出码相等（§2.5）| 已实现 | `cml_contract.py:269-296` | 仅契约语料（≈20 个程序）| 否 | — |
| PL-9 | 前端为每个 `#tag { }` 建 `Block` 区域，`region.attrs` 放块标签（§5.3、§7 问题 3）| 已实现（前端侧）| `compile/src/gir/builder.cpp:2027-2029` | 打印机一侧不接（PL-10）| 否 | — |
| PL-10 | 打印机按 `Block` 区域打印 `#[…] { }`；节点标签/声明标签/`#strict`/`#macro`/`#vjp`/`rule`/`#requires` 要能打印（§4.2、S4）| 未实现 | `cml.cpp:791`（`Block`、`Inline` 区域落 `default` → 拒绝）；`:864` `hasNodeAttrs()` → 拒绝；`:767` 宏图 → 拒绝；`rewrite:rule` 构造无打印支持（grep `cml.cpp` 无）| 点名拒绝，类别：块区域、节点标签/权限、宏图、规则声明 | 否 | 大；`cml.cpp` + 依赖 GS-28（声明标签存储）|
| PL-11 | 命名类型：收集可达的命名 struct/enum，打印具体实例声明；泛型参数丢失（§4.2、§5.4）| 部分实现 | `cml.cpp:1965` 泛型声明拒绝；struct 声明写出（`plan-roundtrip.cn.md` 第 28 刀 + `test/cases/trans/cml/named_type.cml`）；enum 声明与决策树重建（§5.8）未核 | enum 未核 | 否 | — |
| PL-12 | 循环按区域模型打印 `for/while/for-while`；`collectionCount>0` 拒绝；共享闭包拒绝；大常量超限拒绝（§4.4、§5.5、§5.9、§5.10）| 已实现（点名拒绝）| `cml.cpp:3566-3567`、`:860`、`:4977-4995` | 拒绝类别：收集槽循环、同一 lambda 多闭包、超阈常量 | 否 | — |
| PL-13 | 入口 `main` 被内联进根时（`std::opt` 之后）仍能打印并提升虚拟 `main`；`std::opt std::cml` 可往返（§2.2 第 3 条、§4.1）| 未实现 | `cml.cpp:791`：`Inline` 区域拒绝；`test/cases/trans/cml/refuse/inline_region.cml:1`；`plan-roundtrip.cn.md:902` 自己标"红" | 优化后的图一律打不了 | 否 | 大；`cml.cpp` + `gir_canonical.cpp`（虚拟 main） |
| PL-14 | S5：全用例 sweep + 随机程序往返 + 拒绝类别 allowlist（新增类别失败）+ `plan-selection.json` 规则（§6 S5）| 部分实现 | `test/tools/cml-sweep.mjs`、`test/plans/feat/trans/cml_sweep.plan.toml`（slow 层，头注"as a reading rather than a pin"，无 allowlist）；随机程序：`test/tools/progen/*` 不含 `std::cml`（grep 无）；`plan-selection.json` 无 cml 规则（grep 无）| 无闸门、无随机往返、无选择规则 | 否 | 中；测试基础设施 |
| PL-15 | 缺口须补而不是"拒绝即可"：声明标签、`Block`、收集槽源码形式、大常量数据文件形式（§0.3）| 部分实现 | `Block` 前端侧 ✓（PL-9）；声明标签 ✗（GS-28）；收集槽/大常量源码形式 ✗（语言无写法）| 3/4 项缺 | 否 | 语言 + 存储 |

---

## 表 4：`docs/design/graph-store/plan-roundtrip.cn.md`（`std::cml` 续篇）

本文件多数是 2026-11-02 的施工日志，其"规定"是少数几条；下表只列规定与可核的断言。

| # | 规定/断言 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|---|
| RT-1 | 打印机读声明表，不自带 URI 拼名表；调用形状进声明表 `CallForm{name,minArgs,withCount,declaredByModule,exported}`（§0 第二、四、二十九刀）| 已实现 | `kernel/include/camel/core/operator_table.h:756-800` | — | 否 | — |
| RT-2 | 视图层：加只读 `PrintedGraph`，打印器其余部分只调视图，不再直接碰 `normInputsOf/withInputsOf/ctrlInputsOf/Gate/Sync`；过渡期两个实现（§5、S3a）| 未实现 | grep `PrintedGraph` 无；`cml.cpp` 直接读：`:670,1227,1326,1389,1416`（13 处 `ctrlInputsOf/Gate/Sync`）；`GraphView`（`kernel/graph`）在 `cml.cpp` 里 0 处使用 | 视图层没建 | 否 | 中（`cml.cpp` ~13 处 + 新文件）|
| RT-3 | canonical v2 增加 `syncPreds/orderPreds`，检查器比较它们（S3a、缺口 D）| 已实现 | `gir_canonical.cpp:1332-1333`；`cml_roundtrip.py:45`；`cml_canon_contract.py:355` | "删一条顺序边检查器必须报不等价"的负例未核 | 否 | — |
| RT-4 | S3b：摊平 `Inline` 区域，`camel x.cml std::opt std::cml` 必须能跑（§6）| 未实现 | `cml.cpp:791`、`refuse/inline_region.cml` | 同 PL-13 | 否 | 同 PL-13 |
| RT-5 | S4：命名类型与 enum、类型参数、程序级声明表、`Block`/标签、非标识符图名、带标签/可空元组（§6）| 部分实现 | struct ✓；泛型实例名（`<…>`/`::`）拒绝（文档自报 291/293 为"语言事实"，等作者裁，见 §8）；标签/声明表 ✗（PL-10、GS-28）| 多项缺 | 否 | 见 PL-10 |
| RT-6 | 整语料验收：每个能编译的用例要么往返等价、要么在允许拒绝清单里（§7 末行）| 未实现 | 无 allowlist；`cml_sweep.plan.toml` 头注自述"a reading rather than a pin" | 无闸门 | 否 | 同 PL-14 |
| RT-7 | 文档自报最近读数（§7 第二十九刀）：3379 文件，printed 707，refused 1664，equivalent 649，not_equivalent 51，unfaithful 7 | 未核 | 需构建跑 `node test/tools/cml-sweep.mjs --jobs 16`，本次不构建 | — | 否 | — |
| RT-8 | 拒绝文本必须点名缺哪一半、不把"明拒"换成"打出来编译不过"（§0 第二十八刀）| 已实现（代码侧）| `cml.cpp:1965`、`:3566`、`:860`、`:4977`（拒绝文本含具体理由）；不等价率见 RT-7 | 非等价 51 条仍是"打出来但回不来" | 否 | — |
| RT-9 | 本计划不做：不把源码/文本存进图，不为打印在图上加"源形状"字段，不因打印不出就改语言语义（§9）| 已遵守 | `graph.h`/`graph_build.h` 无源文本字段（`nodeNames` 是冷数据，`graph_build.h:51-54`）| — | 否 | — |
| RT-10 | 解析器待办：`let back: (float, float) => float = …` 应能编过，打印器的"函数类型写空标注"规则才可退场（§0 第六刀末）| 未核 | 需编译 | — | 否 | 解析器，小 |

---

## 仍未决的规定（文档自己标了待定/待续/未决，或自相矛盾待裁）

graph-editing：
1. §14 全节（14.1 规则/事实/编辑写法统一；14.2 等价饱和与命令式；14.3 规则、变换与效应的待定 1–5）——标题写"尚未裁定，施工不按本节做"，但各节首行注"11-18 已定/已解决"（指向 §15、§16、原则 9.9/9.11/9.7）。须一次性裁定"哪些仍有效"。
2. §9"哪些操作带 `graph` 读效应，具体名单第 13 节待定"——但 §13 说"待定项全部了结"。名单未见，GE-36 因此无法核。
3. §16.4 验收读数只有三个比较项，无阈值（噪声内/每次应用耗时/平均作废开销）。
4. §4 与 §11 对"句柄类型带块标签"的矛盾：§4 作为已定规定，§11 写"随 task-389 定案，本轮不标"。需明确是"设计未变、施工推迟"还是"设计放弃"。

graph-store/README：
5. §4.2 的"没有程序快照"与 §9.2 的"程序快照 `Program` 已落地"互相矛盾（GS-14）。
6. §3.6 整数规划提取"按迭代或节点数设上限"——上限数值与接口未定（GS-37）。
7. §9.4 四项明确"不在本轮"：前端在事务中直接建图并删旁路表；程序级引用索引；内联来源标注区域；冻结图块写出与读回。
8. §4.3.1 `par_map<t>(fs)` 只是举例，没有定下具体组合子（GS-19）。

plan.cn.md / plan-roundtrip.cn.md：
9. plan.cn.md §7 七问已由 plan-roundtrip 开头"已批复"；其中 §5.6 模块边界（v1 摊平，是否第二版每模块一文件）仍标"第二版再做"。
10. plan-roundtrip.cn.md §8 五问：canonical v2 直接加字段还是升 v3（实际已直接加，RT-3）；`Block` 留在 canonical、`Inline` 抹掉；大常量数据文件的形状；哪些 URI 判为"编译期/内部算子"而永久拒绝；9.7 与边重构合流后"同源码前后执行不同"是否要语言侧说明。
11. plan-roundtrip.cn.md §0 第十刀：泛型实例图名与 `namespace` 区域是否要有源码写法（"两条各带代价，默认两条都不做"，等作者裁）。
12. plan-roundtrip.cn.md §0 第六刀"解析器待办"：函数类型标注位置（RT-10）。

---

## 统计与最要紧的差距（见回报）

状态计数见回报正文（按本文件各表的"现状"列手数）。

---

# B 表：effects / state / repetition


审计对象：`audit-tree`（integration 91b8cfe146）。只读静态审计：没有构建、没有运行二进制（该树没有 `out/`），所以"证据"都是亲眼读到的代码行或 grep 计数；"用例存在"只表示文件在、未运行。路径省略 `audit-tree/` 前缀。

现状取值：已实现 / 部分实现 / 未实现 / 与规定相反 / 有两套。规模列写目录或文件数，并标"动冻结块"（冻结图二进制格式）与"各后端"（nvm/fvm/jit/prl/cpp/onnx/gpu）。论文列：CC = `Camel-Archive/CC2027/paper/sections/*.tex`，EC = `Camel-Archive/ECOOP2027/paper/sections/*.tex`（只 grep 判断）。

文档自身的几处互相冲突（审计时按"代码对哪份"记录）：
- `effects/README.cn.md` 调试观察说 `print`/`println` 交回 `void`；`effects/edges.cn.md` §3 说 `println(x)` 返回 `x`；代码返回 `x`（`src/stdlib/prelude.cml:857`）。
- `effects/analysis.cn.md` §5.3 与原则 3.6（`docs/design-principles.cn.md:218`）要求 `map`/`filter` 声明 `pure`、传带效应函数是编译错误；代码与测试接受带效应的回调（B3-30）。
- `effects/analysis.cn.md` §5.6 要删 `protect_effects`、`protect_faults`；`graph-editing/README.cn.md:290` 说删 `protect_order`、留 `protect_faults`；代码现状见 B3-27。
- `effects/plan.cn.md` 头部写"计划，未实现"，实际 1.1 表大半已落地（B6），状态行已过时。
- `analysis.cn.md` 开头 11-15 更新注明"变量的足迹、效应遮蔽、单元与别名部分作废"；`state/README.cn.md` 第 2、3、5 节与单元有关各条同样作废。这些条目只记"作废"，不计入差距。

---

## B1. `effects/README.cn.md`

| # | 规定（原文摘一句，文件§） | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | "把'哪些变换成立'写进资源的声明，遍就不必认识具体的算子"：丢弃/复制/交换/擦除四条等式由声明读出（README 初心、四条等式） | 部分实现 | `src/kernel/core/resource_semantics.cpp:377-396` `equalitiesOf` 算出四项；全树对它的调用只有同文件 `commute`（:405）/`accessesConflict`（:417），后者被 `src/compile/src/gir/builder_resources.cpp:1585`、`src/kernel/runtime/resources.cpp:2274` 用；`grep ResourceEqualities` 在 core 之外 0 处，即 discard/copy/erase 三项无消费者 | 只有"交换"被消费；删/合并仍读算子级 pure/arrangeable 事实 | CC 03-design.tex §3.3 只讲"冲突=至少一写""可自由挪动=纯、不故障、会结束"，未讲四条等式；EC 仅 a-proofs.tex:1221 用"交换"，其余否 | kernel/core、facts、`stdlib/std/cxx/opt` 约 6 文件；不动冻结块；不动后端 |
| 2 | 读总满足丢弃；两次读之间没有写时满足复制；读与读交换（README 读与写） | 已实现 | `resource_semantics.cpp:381-387`（读：discard/copy/commute 全真）；`:405-415` 读写永不交换 | 无 | 否 | — |
| 3 | 改变资源的"读"（读标准输入、读时钟）按写算（README 读与写；原则 3.3） | 已实现（用例存在，未运行） | `test/cases/effects/clock_clause_is_a_write.cml`、`clock_clause_read_is_refused.cml` | 无 | CC 03-design.tex §3.3 "a read that can change the resource counts as a write" | — |
| 4 | 写默认什么都不满足（README 读与写） | 已实现 | `resource_semantics.cpp:388-395`：erase/discard/copy/commute 仅由修饰词置真 | 无 | 否 | — |
| 5 | 五个修饰词 `unordered`、`idempotent`、`overwriting`、`readonly`、`observed` 可写在资源声明上 | 已实现 | `src/parse/include/camel/parse/ast/resource_modifiers.h:25-31`；`src/kernel/include/camel/core/resource_semantics.h:146-152`；`test/cases/effects/resource_modifier_words.cml` | 无 | 否 | — |
| 6 | `unordered`：写与写交换，遍可"不排序、并行"（README 修饰词表） | 已实现（建图侧） | `builder_resources.cpp:1583-1587`：只有 `accessesConflict` 为真才连边；`src/stdlib/test_support.cml:17` `resource rendezvous_point unordered` | 无 | 否 | — |
| 7 | `idempotent`：同样的写复制，"合并重复的写；中断后重做、推测执行"（README 修饰词表、编译期与运行时·调度） | 未实现 | `equalities.copy`（`resource_semantics.cpp:394`）无任何读者；`grep -w idempotent src` 在遍与调度器里 0 处（命中全是 `init.h:23` 一类"幂等"字样） | 无合并重复写的遍，无重做/推测执行 | 否 | 1 个 opt 遍 + `std::prl` 调度；不动冻结块；动 prl |
| 8 | `overwriting`：后写覆盖先写，死存储消除删被覆盖的写（README 修饰词表、编译期与运行时·遍） | 未实现 | `grep "dead store\|deadStore\|死存储" src` 只命中无关的 `src/kernel/facts/facts.cpp:485` 注释与 `jit/mir/mir_optimize.h`；没有任何遍读 `overwriting` | 无死存储消除遍 | 否 | 新增 1 个遍（Camel 写）；不动冻结块与后端 |
| 9 | `overwriting` 蕴含 `idempotent`，两个都写不报错（README 组合） | 已实现 | `resource_semantics.cpp:394` `copy = idempotent \|\| overwriting`；`resource_semantics.h:166-168` 注释 | 无 | 否 | — |
| 10 | `unordered`+`idempotent` = 向半格做并，任何并行调度下结果确定（README 组合） | 部分实现 | 组合被接受（`resource_semantics.cpp:277-285` 不拒绝）；但 idempotent 无消费者（B1-7），无"确定性并行"的检查或调度使用 | 只是被接受的声明 | 否（EC a-proofs.tex:177 讲无序写的不确定，不讲半格） | 同 B1-7 |
| 11 | `unordered`+`overwriting` 矛盾，声明处拒绝 | 已实现 | `resource_semantics.cpp:277-278`；`UnorderedOverwritingResource` 0x21B（`src/kernel/diagnostics/registry.tsv:705`）；`err_resource_unordered_overwriting.cml` | 无 | 否 | — |
| 12 | `readonly` 与任何写修饰词矛盾，拒绝 | 已实现 | `resource_semantics.cpp:280-283`；`ReadonlyWriteModifier` 0x21C（registry.tsv:706）；`err_resource_readonly_write_word.cml`；写只读资源 `ReadonlyResourceWritten` 0x217（registry.tsv:285，`src/compile/src/gct/builder.cpp:1376`） | 无 | 否 | — |
| 13 | `observed` 与 `readonly` 矛盾，拒绝 | 已实现 | `resource_semantics.cpp:284-285`；`ObservedReadonlyResource` 0x21D（registry.tsv:707）；`err_resource_observed_readonly.cml` | 无 | 否 | — |
| 14 | `observed`：只有写、写在语义里满足擦除（README 修饰词表） | 部分实现 | `resource_semantics.cpp:392-393` 置 erase/discard；`grep "\.observed"` 全树只 4 处（:284、373、392、393），无消费者 | 词在、等式算出来了，但没有遍/推断读它 | 否 | — |
| 15 | "`observed` 不能被读"：编译器拒绝任何读 `observed` 资源的操作（README 由框架推出的规则） | 未实现 | 同上 grep：没有"读 observed"检查；registry.tsv 无对应诊断（只有 0x21D） | 缺调用处检查与诊断 | 否 | 1 个检查（resource_semantics + 建图）；不动冻结块与后端 |
| 16 | `observed` 语义层不进函数资源集、不影响 `pure`、不产生排序、差分比对不比它；剥离是显式遍 `std::strip_debug`，导出遍当恒等 | 未实现 | `grep "strip_debug\|stripDebug" src` 0 处（仅 docs 命中）；`observed` 不参与资源集/排序（B1-14） | 整条语义层与剥离遍都没有 | 否 | 新遍 1 个 + 推断/建图/导出各 1 处；onnx、cpp 导出要当恒等 |
| 17 | `unordered` 只让写与写交换，读与写照常排序 | 已实现 | `resource_semantics.cpp:405-415` `commute`：`writes(left) != writes(right)` 返回 false | 无 | 否 | — |
| 18 | 标准库提供命名空间 `debug`：`debug::channel`（observed）、`debug::print(x)` 写标准错误带 `[文件:行]`、交回 `x`；求导恒等；批处理打印整批（README 调试观察） | 未实现 | `grep -n debug src/stdlib/prelude.cml` 只有 :1316 一句无关注释；`grep "debug::" src/stdlib/*.cml` 0 处 | 整个 `debug` 命名空间不存在 | 否 | 标准库 + 求导/批处理各 1 处；不动冻结块 |
| 19 | `print`/`println` 写 `console`、参与排序、交回 `void`；"打印函数不再交回参数"（README 调试观察） | 与规定相反（与 edges §3 冲突） | `src/stdlib/prelude.cml:844-861`：`print`/`println` 返回 `T`；edges.cn.md §3 恰说 `println(x)` 返回 `x` | 两份设计互相冲突；代码跟 edges | 否 | 若按 README 改：prelude + 所有 `x->println->f` 用法（未量） |
| 20 | 推断：资源推断按访问种类累加，`observed` 的访问不计入 | 未实现 | 同 B1-14 | 随 B1-16 | 否 | 同 B1-16 |
| 21 | 建图：冲突且不满足交换的访问间加顺序边；同步块按书写顺序加同步边；`observed` 访问不加边、节点带"必须保留" | 部分实现 | 顺序边 `builder_resources.cpp:1545-1600`（按资源维护"开放访问"前沿，非逐对）；同步边 `src/kernel/runtime/graph_edges.cpp:469-480`；observed 半条无 | observed 半条缺 | CC 03-design.tex §3.3 "The compiler adds order edges between conflicting accesses…"；EC a-proofs.tex:163-166 | — |
| 22 | 遍：DCE 只删满足丢弃的访问、合并只合并满足复制的访问、重排只调换满足交换的访问；"遍问的是资源声明里的等式，不认识具体算子" | 部分实现 | 删/合并/挪动读的是算子级 `core.arrangeable`（`src/kernel/facts/include/camel/facts/arrangeable.h:63-76`；`src/stdlib/std/cxx/opt/generic/rewrite.cpp:84` `isPureOper` → `operator_table.cpp:366` `mayBeRecomputed`），不读 `ResourceEqualities` | 判定依据是算子纯度，不是修饰词等式 | 否 | 同 B1-1 |
| 23 | 声明检查：修饰词矛盾组合在声明处报错；读 `observed` 资源的操作在调用处报错 | 部分实现 | 声明处三条见 B1-11/12/13；调用处半条见 B1-15 未实现 | 缺调用处半条 | 否 | 同 B1-15 |
| 24 | 运行时：`observed` 输出与 `console` 输出之间没有先后保证 | 未实现 | `observed` 无实现（B1-18） | 随 B1-18 | 否 | — |

---

## B2. `effects/derived-properties.cn.md`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | "算子只有一份声明"：`.cml` 里的 `pure`/`uses`/`panic`；C++ 一侧读这份声明，不另立纯度表或访问表（足迹从哪里来） | 有两套 | (a) 内建算子的访问表在 C++：`src/stdlib/std/builtin/executors/builtin.cpp:532-` `registerBuiltinOperatorTraits` 的 `kAccessFree` 名单与 `builtin_semantics.cpp`；`src/stdlib/prelude.cml:857` `println` 只写 `panic` 不写 `uses`；`src/stdlib/*.cml` 里含 `uses` 的只 17 个文件。(b) 算子效应有两个并行记录类型，各有 `external()`/`effect()`：`ops::Record`（`src/kernel/ops/operator_registry.cpp:88-118`）与 `core::sem::OperatorSemantics`（`src/kernel/core/operator_semantics.cpp:229-308`）；`grep sem::OperatorSemantics` 79 处 | 声明一半在 `.cml`、一半在 C++；记录类型两份 | 否 | kernel/core + ops + builtin 约 10 文件；标准库 `.cml` 17+ 文件；不动冻结块；各后端不动 |
| 2 | 没有声明的算子按有效应对待（足迹从哪里来；原则 3.3） | 已实现 | `operator_registry.cpp:89-93`；内建缺声明报 `OperatorAccessesUndeclared`（`builtin.cpp:526-528`，registry.tsv:702）；第三方只一条日志 `src/kernel/core/module/introspect.cpp:307-332` | 第三方漏声明只是日志（B6-9） | 否 | — |
| 3 | Camel 函数的足迹由编译器从函数体推出，调用的足迹是被调函数类型里的资源集 | 已实现（推断落在两条遍历上，见 B3-1） | `UsesPromiseViolated` 0x1F1（registry.tsv:662）；`src/kernel/core/type/composite/func.cpp:338` `setResources`；`test/cases/effects/inferred_recursive_is_empty.cml` | 推断有两套实现 | CC 03-design.tex §3.3 "The compiler infers a function's resources from its body and includes them in its type" | — |
| 4 | 读是依赖，不是效应；`pure` 只承诺不写，读什么都可以 | 已实现 | `test/cases/effects/pure_reads_a_ref.cml`、`pure_reads_an_external_resource.cml`、`err_pure_body.cml`；`resource_semantics.h:391-398` `isPure` | 无 | CC 03-design.tex §3.3 "A pure declaration promises that a function does not write, although it may read" | — |
| 5 | 资源取键：外部资源键=名；句柄键=句柄本身；草稿键=所属草稿；只读资源（`graph`、`spelling`）无写者、读不冲突 | 已实现 | `builder_resources.cpp:177,728-734` `draftKeyOf`；`src/stdlib/graph.cml:69,72` `resource graph readonly` / `spelling readonly`；`resource_semantics.cpp:769-784` `isHandleType` | 无 | CC 03-design.tex §3.3（外部资源与句柄）；草稿键否 | — |
| 6 | 冲突条件：同键、至少一方写、且不满足交换；冲突访问间建顺序边，提交检查要求有先后 | 已实现 | `accessesConflict`（`resource_semantics.cpp:417-424`）被建图与提交检查共用（`builder_resources.cpp:1585`、`resources.cpp:2274`）；`PassEffectOrder` 0x1B1 | 无 | CC 03-design.tex §3.3；CC 04-implementation.tex "it cannot leave them unordered"；EC a-proofs.tex:163-179 | — |
| 7 | `EACH` 各轮之间没有先后，体内与另一轮冲突的写被拒绝（指向 repetition） | 部分实现（过严，见 B7-5/6） | `src/kernel/runtime/resources.cpp:2431-2500` `eachBodyWrite`：EACH 体/条件里**任何**写一律拒绝，不看"不定先后"声明 | 规定对"程序自己写的 each"放行 | 否 | 见 B7-5 |
| 8 | "纯吗"= 足迹里没有写 | 已实现 | 同 B2-4 | 无 | 同 B2-4 | — |
| 9 | "会故障吗"= 声明有 `panic`，或体内有会故障的节点 | 部分实现（入口多） | `nodeMayFault` 三个重载（`src/kernel/runtime/graph.cpp:152`、`:401`、`:2077`），13 个文件 32 处引用；`facts.cpp:1469` 经它读 | 一条规则三个入口 | CC 03-design.tex §3.3 "the graph determines whether it can fault" | — |
| 10 | "可摆吗"五项同时成立：纯、不对外、不会故障、会结束、不读会被写的资源 | 已实现 | `arrangeable.h:63-76`：`pure`、`noExternalEffect`、`cannotFault`、`terminates`、`noAccessToWrittenResource` 与 `all()` | 无 | CC 03-design.tex §3.3 "Only computations that are pure, cannot fault and are known to terminate can be moved freely"（四项，未述第五项）；EC 否 | — |
| 11 | 带区域的节点（分支、循环、`EACH`）取区域内各项合取；调用节点取被调函数类型里的资源集，不展开函数体 | 部分实现 | arrangeable.h:107-115 注释：分支与循环取区域合取、`Call`/`Func` 一律"decline"（四项全假）；`EACH` 是否取合取：未核 | EACH 一项未核 | 否 | — |
| 12 | "能在遍里先算出来"= 可摆且输入已知；"不另立一张不可先算的表" | 部分实现（另有一张表） | `foldable` 标志另立：`src/kernel/include/camel/core/operator_semantics.h:514`；`declareUnfoldable`（`operator_table.cpp:317-320`）；`.foldable=false` 共 9 处：`stdlib/onnx/module.cpp:739`、`tiles/src/module.cpp:932`、`transforms/{first_with_as_param,jvp,vmap,split,remat}_operator.cpp`（6）、`rewrite/module.cpp:5031` | 折叠仍靠一张"不可折叠"名单 | 否 | 约 9 文件 + 1 个内核字段；不动冻结块与后端 |
| 13 | "能放到设备上跑吗"= 足迹为空 | 已实现 | `src/stdlib/tiles/src/graph_regions.cpp:340-347` `touchesNothing`：`!record->external() && record->uses.value.none()`；`region_outline.cpp:167` 读 `nodeIsFreelyArrangeable` | 无 | CC 03-design.tex §3.3 "A device is an execution choice rather than a resource" | — |
| 14 | "能写在规则条件里吗"= 不写；读草稿与读图都可以 | 未核 | 未读规则条件检查的实现位置 | — | 否 | — |
| 15 | `state::get` 只读 `Ref`、纯、声明读；`set`/`update` 写 | 已实现 | `src/stdlib/state.cml:48` `get … uses r`；`:55` `set … uses var r`；`:90` `update` | 无 | CC 03-design.tex §3.2/§3.3（`Ref`） | — |
| 16 | 读 `Ref` 没有故障路径，`get` 不声明 `panic` | 已实现 | `state.cml:48` 无 `panic`（`set` 有，:55） | 无 | 否 | — |
| 17 | 草稿上的查询：随编辑而变的声明对草稿的读；句柄相等、`creation_id` 不声明 | 未核 | 未逐个核 `graph.cml` 的 `uses` | — | 否 | — |
| 18 | "判定问图，不问缓存"：事实库里没有这张图时不能落成"合法"或"可摆"的默认值 | 已实现 | `arrangeable.h:121-124` "False for a graph no store holds"；`src/kernel/runtime/core_facts.cpp:442,453,470,480` `rejectMissing` | 无 | 否 | — |

---

## B3. `effects/analysis.cn.md`（11-15 更新：变量部分作废）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | §3.1 "唯一的效应分析"：新文件 `effect_analysis.{h,cpp}`，`effectOf`/`footprintOf`，节点级与图级是同一规则的两个粒度 | 有两套（实为多套） | `find src -name "effect_analysis*"` 无；`grep "struct NodeEffect"` 0。仍并存：(a) `runtime::footprintOf`/`FootprintWalk`（`src/kernel/runtime/resources.cpp:1132-1160`，该文件 2985 行）；(b) `Builder::footprintOf`（`src/compile/src/gir/builder_resources.cpp:1124`，1879 行），`src/kernel/include/camel/core/resource_semantics.h:470-481` 明写"The second walk is not a leftover to be merged away"；(c) `effectwalk::ofGraph/ofNode`（`src/kernel/runtime/effects.cpp:46-112`，登记为 `core.effects` 等事实 `core_facts.cpp:322-349`）；(d) `nodeMayFault` 三重载；(e) `src/stdlib/std/cml/cml.cpp:1297-1340` `isEffectful`（自带不动点）+ `:1368` `isPureOper` + `:1442` `nodeEffect`；(f) `core.arrangeable`（`facts.cpp:1338-1469`）；(g) tiles `touchesNothing`；(h) opt 的 `isPureOper`（rewrite.cpp:84） | 文档 §1 列的"七种算法"一种都没并掉，另多了 core.arrangeable | CC 03-design.tex §3.3 述"推断并进类型"，未述"唯一分析"；EC a-proofs.tex:1184 "Proof of S-footprints" 是演算层，不涉实现 | kernel/runtime 4 文件、compile/gir 3 文件、std/cml、tiles、opt 约 12 文件；不动冻结块；各后端不动 |
| 2 | §6 表：`builder_resources.cpp` 遍历删掉改调 `effectOf`/`footprintOf`；`settleEffectfulGraphs` 改用其不动点 | 未实现 | `builder_resources.cpp` 仍自带 `footprintOf`（:1124）、`reachOfOper`；`settleEffectfulGraphs` 在 `builder_diagnostics.cpp`、`program.cpp:1183` | 同 B3-1(b) | 否 | 同 B3-1 |
| 3 | §6 表：`kernel/runtime/effects.cpp`、`resources.cpp` 由新分析取代，旧接口无调用者后删除 | 未实现 | `resources.cpp` 2985 行仍是主体；`resourcesOf` 18 处引用/8 文件；`effectSummaryOf` 仅 `builder_diagnostics.cpp:389` 一处注释引用（旧名已改为 `effectwalk::of*`） | 旧面未退役 | 否 | 同 B3-1 |
| 4 | §6 表：`nodeMayFault`、"是不是语句"三处合一，读 `NodeEffect` | 未实现 | `graph.cpp:152,401,2077` 三重载；`is_chain_statement`（`graph_edges.cpp:445`）与 `isUnanchoredPure`（`graph.cpp:1300`）各自读边 | 未合一 | 否 | 同 B3-1 |
| 5 | §6 表：`pass.cpp` 的 `nodeHasEffect` 与边界检查读分析 | 已实现 | `src/kernel/execute/pass.cpp:1193-1202`：`!nodeEffects(facts, program, graph, ref).pure()`，注释"the tree's one judgement" | 无 | 否 | — |
| 6 | §6 表：`cml.cpp` 的 `isEffectful`、`isPureOper` 读分析，URI 前缀特例删掉 | 未实现 | `cml.cpp:1297-1340` 仍自带不动点；`:1368-1371` `isPureOper` 读 `OperatorTable::effectOf`（前缀特例已无，但不读分析） | 另写一套 | 否 | cml.cpp 1 文件 |
| 7 | §6 表：tiles 三处、`jvp.cpp` 的 `hasExternalEffect` 读分析 | 部分实现 | `grep hasExternalEffect src` 0 处（已删）；tiles 现为 `graph_regions.cpp:346` 读记录 + `region_outline.cpp:167` 读 `nodeIsFreelyArrangeable`，已不是"同一表达式抄三处"，但不经 `effectOf` | 读的是记录/事实，非"唯一分析" | 否 | tiles 2 文件 |
| 8 | §2 算子定义里的效应：访问列表（资源，读/写）、故障表；纯/对外/可能出故障由此推出 | 已实现（记录层，但两份记录类型，见 B2-1） | `operator_registry.cpp:82-118`；`builtin.cpp:532-548` 注释"purity is derived from it -- never from the shape of a name" | 见 B2-1(b) | 否 | — |
| 9 | §2 按名字前缀推断纯度的规则删掉；`kNeverFaults` 并进故障表 | 已实现 | `grep kNeverFaults src` 0；`builtin.cpp:532-548` 明写旧前缀规则已删 | 无 | 否 | — |
| 10 | §2 没写 `panic` 的算子承诺不会故障；没声明资源的按写全局 | 已实现 | `src/kernel/runtime/definitions.cpp:475-477`；`operator_registry.cpp:89-93` | 无 | 否 | — |
| 11 | §2 `scripts/stdlib-reference.mjs --verify-ops` 逐项比对访问列表 | 部分实现 | `scripts/stdlib-reference.mjs:8,44,61` 有 `--verify-ops`；是否逐项比对访问列表未读脚本体 | 比对粒度未核 | 否 | — |
| 12 | §3.1 冻结图上的结果作为事实按闭包版本失效；**资源足迹缓存并进事实存储，不再单独存在** | 部分实现 | 事实已登记：`core_facts.cpp:322`（core.effects）、:333、:341、:349、:366（core.resources）；但 `resources.cpp:139-146` 仍有独立静态 `FootprintCache`（按 `closureRevision`），建图侧另有 `measuredReaches()`（`builder_resources.cpp:1869`，4 处引用） | 缓存仍 3 处存储 | 否 | 同 B3-1 |
| 13 | §3.2 经资源泛型形参的调用按实例化特化，特化键带读写方式；闭包足迹含捕获物类型里提到的变量 | 部分实现（未核） | 资源分量进特化键的例子见 plan.cn.md §2.3（`visit$tspec2`）；闭包捕获 var 部分已作废；未逐项核特化键 | 未核 | 否 | — |
| 14 | §3.3 效应遮蔽（局部变量不逃出则不进足迹） | 作废 | 文首 11-15 更新 | — | — | — |
| 15 | §3.4 区域的根：对外部资源与句柄的写，由前端在建图时兑现一次——每个区域出口放 `GATE`，这些写是它的输入；此后执行、清理与各后端只沿边走 | 已实现 | `Builder::layRegionWriteEdges`（`builder_diagnostics.cpp:496`，`program.cpp:1188` 调用）；`src/kernel/runtime/region_roots.cpp:9`；`std/exec/graph_runtime_support.cpp:226-232`、`exec_plan.cpp:1383` | 无 | CC 03-design.tex §3.3 "writes to external resources and handles are additional data inputs [of the exit gate]"；EC a-proofs.tex:523-524 | — |
| 16 | §4 顺序边按冲突生成（至少一方写；读读不连） | 已实现 | `builder_resources.cpp:1545-1600`：每资源维护开放访问前沿，冲突才加边 | 无 | CC 03-design.tex §3.3 | — |
| 17 | §4 同步链只连外部访问、句柄写、可能出故障的计算；另加点名语句 `a;` 把名字绑定的值接上链 | 部分实现 | 同步链 `graph_edges.cpp:469-480`；点名语句：在 compile/parse 里 grep 不到对应实现 | 点名语句未找到 | CC 03-design.tex §3.3 "The chain includes effects and computations that can fault or may not terminate" | — |
| 18 | §4 `GATE` 用于区域出口、链位与块的值、钉住可能出故障的计算 | 已实现 | `src/kernel/runtime/graph.cpp:951-962`；`graph_edges.cpp:469-480`；`test/plans/feat/gate` | 无 | CC 03-design.tex §3.3 | — |
| 19 | §4 删 `EffectNotExecuted`、`IgnoredSideEffect` | 已实现 | `grep -rn "EffectNotExecuted\|IgnoredSideEffect" src` 0 处 | 无 | 否 | — |
| 20 | §4.1 提交时检查·效应包含（被调函数值足迹不超出调用处类型），诊断点出调用节点与多出的访问 | 已实现 | `PassEffectContainment` 0x1AF、`PassEffectBeyondType` 0x1B0（registry.tsv:500-501）；`resources.cpp:1479-1650` | 无 | CC 04-implementation.tex "Declared types and effects are authoritative"；EC a-proofs.tex:179（M-thm:commit） | — |
| 21 | §4.1 提交时检查·顺序完整 | 已实现 | `PassEffectOrder` 0x1B1（registry.tsv:502）；`resources.cpp:2431-2500` | 无 | CC 04-implementation.tex、fig:cse 例 | — |
| 22 | §4.1 说不出资源的访问（`Unknown` 类）同样拒绝，诊断点名体内节点与原因 | 已实现 | `resources.cpp:1536-1606` `unnamedReasonOf`，`:1739-1743` | 无 | 否 | — |
| 23 | §4.1 编辑前的图越界 → 内部错误 `PassInternalError`，并在其自己的程序版本里量（`beforeProgram`） | 已实现 | `src/kernel/include/camel/runtime/resources.h:488,529,585`；`draft_session.cpp:2319` | 无 | 否 | — |
| 24 | §4.1 顺序完整按资源做一次前向数据流，不逐对比较，接近线性 | 未核 | 建图侧前沿见 B3-16；提交检查侧未逐行读 | — | CC 04 "Selective commit … costs"（RQ1） | — |
| 25 | §4.1 发行构建跳过两项检查、调试构建与测试一律照查；Camel 写的遍答"只用 graph 模块" | 已实现 | `src/kernel/execute/pass.cpp:2410-2415`；`pass/base.h:68,292`；`camel_pass_applier.cpp:226` | 无 | CC 04-implementation.tex "Selective commit"；EC 否 | — |
| 26 | §4.1 只查改动（按编辑种类、碰过的区域及其祖先） | 已实现 | `src/tools/camel-cli/config.h:95` `--commit-check tiered\|all` | 无 | CC 04-implementation.tex "Selective commit examines the regions touched…" | — |
| 27 | §5.6 规则引擎的删除保护开关（`protect_effects`、`protect_faults`）删掉 | 部分实现 | `protect_effects` 已无；`protect_faults`、`protect_order` 仍是 `src/stdlib/rewrite.cml:112,130,162` 的 `with` 参数，`src/kernel/runtime/writings_deletion.cpp:43`、`writings_diag.cpp:277`、`src/stdlib/rewrite/proof.cpp:88` 仍读 | 删了一半；且与 graph-editing:290 冲突 | 否 | rewrite.cml + writings 4 文件；不动冻结块与后端 |
| 28 | §5.1 `uses` 只列外部资源与句柄形参，写变量报新诊断 | 已实现 | `VariableInUses` 0x20D（registry.tsv:289）；`test/cases/effects/err_variable_in_clause.cml` | 无 | 否 | — |
| 29 | §5.2 `pure` 按新定义检查（不写；读什么都可以），`UsesPromiseViolated` 点出第一个写 | 已实现 | `test/cases/effects/err_pure_*.cml`、`pure_reads_a_ref.cml`；registry.tsv:662 | 无 | CC 03-design.tex §3.3 | — |
| 30 | §5.3 `map`、`filter` 声明为 `pure`；传带效应函数时诊断说出它写了什么；新增 `para::unordered_map`（原则 3.6，`design-principles.cn.md:218`） | 与规定相反 | `src/stdlib/prelude.cml:1335-1344`：`map`/`filter` 是 `#op(':mark/map_arr')`/`':mark/filter_arr'` 内建算子，声明无 `pure`；`test/cases/effects/hof_map_effect.cml` 头注"`map` over a function that prints is an effect, and it says so"（作者 11-19）且被接受；`src/stdlib/para.cml` 只有 `unordered_foreach`（:15）、`unordered_reduce`（:35），无 `unordered_map` | 设计说拒绝，代码接受并携带效应；`unordered_map` 不存在 | 否 | 是裁定问题，需先定哪份为准；prelude + builtin_semantics + 用例 |
| 31 | §5.4 `console`：`stdout`/`stderr`/`stdin` 合成一个资源；写 stderr、读 stdin 前刷出 stdout，在运行时 I/O 一处做 | 已实现 | `resource_semantics.cpp:757-761` `standardResourceNames`；`src/stdlib/std/builtin/operators/io.cpp:54-65` `flushStdout` | 无 | 否 | — |
| 32 | §5.5 同步块当值：`let r = sync { … }`；点名语句 | 部分实现 | 用例 `test/cases/compile/unused_values/effect_let_sync_is_not_a_program.cml`、`linear/backend_agree/ordered_effects.cml` 含 `= sync {`；点名语句未找到（B3-17） | 点名语句缺 | 否 | — |
| 33 | §8 验收：`isPure(...) \|\| hasExternalEffect(...)` 只在分析里出现；`effectOf.mayFault` 与 `footprintOf` 的随机程序性质测试 | 未实现 | 无 `effectOf`；`grep hasExternalEffect` 0；未见该性质测试 | 随 B3-1 | 否 | — |

---

## B4. `effects/edges.cn.md`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | §1 "'控制边'这个种类不再存在"；图的原生边只有数据、同步、顺序三种 | 有两套 | 控制边仍是图的一种：冻结图输入表第三段 `GCNode::ctrlBegin`（`src/kernel/include/camel/runtime/graph.h:1148-1160` `ctrlInputsOf`），草稿 `DraftEdgeKind::Ctrl`（`runtime/draft.h:66-71`），`EdgeKind::Wait` 合并读控制输入与同步前驱（`src/kernel/graph/graph_view.h:164-170`）。**建图器仍在写**：`writeControlLink` 共 18 处调用（`compile/src/gir/builder_call.cpp:3347,3639,3669`、`builder_control.cpp:860,2803,2825,4017,4041,4309,4788,4790,4807,5789`、`builder_expr.cpp:715,955`、`builder_variables.cpp:303,332`、`builder_helpers.h:948`），`builder_helpers.h:930-945` 注释"while it is being retired"；`LinkType::Ctrl` 另 `builder_generator.cpp:456,512,555`。**读者**：`ctrlInputsOf` 195 行/60 文件、`ctrlUsersOf` 57 行/22 文件（`kernel/runtime/graph.cpp` 19、`draft.cpp` 15、`control.cpp` 14、`std/exec/graph_runtime_support.cpp` 12、`draft_inline.cpp` 11） | 种类仍在，写者 18 处、读者 60 文件 | CC 03-design.tex §3.3 "Three edge kinds express dependence and order" 与实现不符（实现是三种+控制）；EC 否 | 动冻结块（输入表第三段）；kernel/runtime、compile/gir、std/exec、opt、autodiff、graph 库、cml 打印器约 60 文件；各后端读边处（nvm/fvm plan、prl `taskflow.cpp:1219` `addWait`） |
| 2 | §1 纯计算没有顺序边；可自由安排的节点上没有顺序边 | 已实现 | `graph.cpp:1908-1916`；`graph_edges.cpp:615-635` `checkOrderEdges` | 无 | CC 03-design.tex §3.3 | — |
| 3 | §2 执行规则：节点执行当且仅当从结果出发沿**数据边或同步边**可达；顺序边不参与 | 与规定相反（有两套） | `src/stdlib/std/exec/graph_runtime_support.cpp:211-214` `reachBack` 同时沿 `ctrlInputsOf`、`normInputsOf`、`withInputsOf` 并加 `syncPredsOf` | 活性遍历把控制输入也当"被用到" | CC 03-design.tex §3.3 "Demand follows data and sync edges"；EC a-proofs.tex:652 | graph_runtime_support 1 文件 + 随 B4-1 |
| 4 | §2 外部访问与对句柄的写由区域出口 `GATE` 用到，照样执行；同步块里语句都执行，按书写顺序 | 已实现 | B3-15 | 无 | CC 03-design.tex §3.3 | — |
| 5 | §3 `println(x)` 返回 `x` | 已实现 | `prelude.cml:857` | 与 README 冲突见 B1-19 | 否 | — |
| 6 | §4 删死代码沿数据/同步边判断，删节点时接上穿过它的顺序边（A→B→C 删 B 保留 A→C） | 部分实现 | 同步侧 `src/stdlib/std/cxx/opt/generic/generic.cpp:251` 注释"P→F→S 变 P→S"；顺序边接续未核 | 顺序边接续未核 | 否 | — |
| 7 | §5.4 `std::opt::ctrl` 改为只做顺序边传递约简，改名 `std::cxx::order` | 已实现 | `generic.cpp:2064,2117` 注册 `std::cxx::order`；`grep "std::opt::ctrl"` 0 | 无 | 否 | — |
| 8 | §1.5 数据边只有一种，端口带角色；同步边与顺序边不进输入端口列表、单独存放 | 部分实现 | 角色：`kernel/graph/graph_view.h:196-215` `PortGroup::{Normal,Context,Capture}`、`graph.h:1176-1186` `dataPortsOf`；同步/顺序为侧数组（`graph.cpp:3666`）；**但**控制输入仍占输入表第三段（B4-1） | 同 B4-1 | 否 | 同 B4-1 |
| 9 | §5.1 端口角色由节点种类给出；`JOIN` 第 0 端口是 `BRCH` 的值，其后是各臂结果 | 已实现 | `graph_edges.cpp:1269-1306`（"its join is node {}, which is not a join"、"says its branch is"） | 无 | 否 | — |
| 10 | §5.2 `BRCH` 与臂之间没有边，只靠区域归属；属于某臂区域的节点只在该臂被选中时执行 | 与规定相反（有两套） | `src/compile/src/gir/builder_control.cpp:2767-2803` `linkArmEntries`：对臂内没有臂内输入的节点 `writeControlLink(brchNode, node)`；`:2489-2505` `brchCtrlInputs`；同时 `region_roots.cpp:24-37` 按区域归属决定 | 臂入口既有控制边又有区域归属 | 否 | builder_control 1 文件 + 读 ctrl 的执行侧（`graph_runtime_support.cpp:197-199` 注释已点出） |
| 11 | §5.3 `SYNC` 节点删除；`GATE` 保留、只在需要时生成 | 已实现 | `src/kernel/include/camel/runtime/node_kind.h:55` "12 was the SYNC node, deleted"；`graph_view.h:150-161` `NodeKind` 无 `Sync` | 无 | 否 | — |
| 12 | §5.3 `GATE` 不能删除、也不能被输入替换（除非同步前驱已不存在） | 已实现 | `arrangeable.h:56-61`（GATE 一律不可摆）；`src/stdlib/std/cxx/opt/generic/gates.cpp` `bypassValueGate` | 无 | 否 | — |
| 13 | §5.3.1 链位 `GATE` 必有后继，块值 `GATE` 无后继；无前驱的 `GATE` 封存检查拒绝 | 已实现 | `graph.cpp:951-962` "GATE node {} without a wait" | 无 | 否 | — |
| 14 | §5.3.2 有人在等的节点占着链上一个位置；"是不是一个位置"只有一处回答（`facts/arrangeable.h`） | 部分实现 | 读 `nodeIsFreelyArrangeable` 的：`graph.cpp`、`draft_inline.cpp`、`graph_edges.cpp`、`rewrite.cpp`（4）、`engine.cpp`（2）、`graph/read.cpp`、`graph/txn.cpp`、tiles；另有独立的 `isUnanchoredPure`（`graph.cpp:1300-1319` 直读 6 组边）、`graph::is_chain_statement`（`graph_edges.cpp:445`） | 回答并非"只有一处" | 否 | graph.cpp、graph_edges.cpp 2 文件 |
| 15 | §5.4.5 "用到"按节点种类定义（`JOIN` 用第 0 端口与被选臂；`LOOP` 用初始状态并按轮次用区域结果） | 部分实现（未核） | 执行侧 `graph_runtime_support.cpp:184-300` 以区域所属节点为准；未逐种核端口 | 未核 | 否 | — |
| 16 | §5.4.6 封存检查：纯节点无顺序边；顺序边两端是效应或可能故障；同步边只连同块相邻语句；同步链是一条链（分叉内部错误）；`JOIN` 第 0 端口来自同区域 `BRCH` | 已实现 | `graph_edges.cpp:469-480`、`:609-612`（"sync chain forks at node"）、`:615-635`、`:1269-1306` | 无 | EC a-proofs.tex:524 | — |
| 17 | §5.5 规则不新造、不复制、不挪动访问，只删除自己点名的访问 | 部分实现 | 提交检查 `PassEffectContainment` 兜底（B3-20）；规则引擎里"不挪动"无单独强制；删除保护开关见 B3-27 | 无专门强制 | CC 04-implementation.tex（规则）；EC a-proofs.tex:1159 | — |
| 18 | §5.6 `var` 一律化成 SSA，不建单元、不产生节点；`var` 之间没有顺序边 | 有两套 | 见 B8-1…B8-3：默认 `LoweringMode::Legacy`（`compile/src/gir/lowering_mode.h:23`、`kernel/include/camel/core/context/context.h:107-112`），SSA 只在 `--lowering ssa` | 同 B8 | CC 03-design.tex §3.2 "represents in static single assignment form"；CC 05-evaluation.tex:83 自述"The main performance lowering is not the target SSA design" | 见 B8 |
| 19 | §5.7 内联与同步链不需要 `BLOCK`：向函数体内每个效应/可能故障节点连顺序边，纯计算不受约束 | 已实现 | `src/kernel/runtime/draft_inline.cpp:1929,2559,2953,2991` | 无 | 否 | — |
| 20 | §5.8 区域自身没有语义，语义来自所属节点 | 已实现 | `graph_view.h` `RegionKind`；`region_roots.cpp:24-37` `isDeciding` | 无 | CC 03-design.tex §3.1 | — |
| 21 | §6 区域端口只能被区域内、嵌套外层区域内及其所属节点（只读出口）读；违反在封存时报内部错误 | 已实现 | `src/kernel/include/camel/runtime/graph_ref_check.h:48` `checkGraphCrossReferences`；`graph_edges.cpp:1383` | 无 | 否 | — |
| 22 | 更正块：登记表按"保守的写者集合"登记（建图前整个程序扫一遍），看不见的写不再存在 | 部分实现 | `effect_liveness.h:63-68` 注释同此说；`isWriterWithLaterRead` 字段仍无人填充（B5-1） | 判定字段空 | 否 | — |

---

## B5. `effects/liveness-fills.cn.md`（数表；这里只记其中的判据与"之后改了什么"）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | "永远 false 的字段不是保守，是没人写的一份名单" | 与规定相反 | `src/kernel/include/camel/runtime/effect_liveness.h:60` `isWriterWithLaterRead` 仍只有声明；`effects.cpp:121` 读它；`grep isWriterWithLaterRead src` 无任何赋值处 | 第三条凭据字段仍无填充 | 否 | effect_liveness + 1 处填充；不动冻结块 |
| 2 | §7 字段集 5→3：删 `hasWaitEdge`、`isWaitedOn`，4 处各写自己的 `bool` | 已实现 | `effect_liveness.h:49-60` 三个字段；`grep hasWaitEdge\|isWaitedOn` 0 | 无 | 否 | — |
| 3 | §7 `FusionGroupView::isPrivateTo` 调单点 `effectStandingOf` | 已实现 | `src/stdlib/std/exec/fusion_group.cpp:98-109` | 无 | 否 | — |
| 4 | §5 `effectStandingOf`、`keepsEffectAlive` 是判定本身 | 部分实现 | `effectStandingOf` 唯一调用者 `fusion_group.cpp:109`；`keepsEffectAlive` 定义 `effects.cpp:132`，调用者 0 | 单点判定只服务一处 | 否 | — |
| 5 | §1 "被用到"这条判定落在六处 | 有两套 | 现仍并存：`graph.cpp:936-959`、`fusion_group.cpp:98-109`、`gates.cpp`、`draft_inline.cpp`、`writings_extract.cpp`、`graph.cpp:1300-1319` `isUnanchoredPure`；`graph_runtime_support.cpp:211-214` 活性遍历第七种 | 同一件事多处各读各的 | 否 | 6–7 文件 |
| 6 | §10 重起第一笔：活着的执行区域，结果节点必须在 `live` 集合里，`NDEBUG` 下也守 | 已实现 | `graph_runtime_support.cpp:295`（"Region {} yields node {} and its owner {} is in the execution, but that node is not…"）；用例 `test/plans/feat/compile/branch_exit.plan.toml` | 无 | 否 | — |
| 7 | §8 五组用户集在冻结前后读同一；§9 洞：经被调函数的写者表判定不应是 `HasNoCredential` | 部分实现 | §8 用例 `test/passes/test/include/camel/passes/test/edges.h:23` `test:edge_users`（`test/plans/feat/opt/edges.plan.toml`，未运行）；§9 最小程序 `test/cases/effects/writer_table_through_callee.cml` 在；洞未补（B5-1） | 洞仍在 | 否 | — |

---

## B6. `effects/plan.cn.md`（头部"计划，未实现"已过时；按 1.1 规则表与第 7 节步骤核）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | §2.1 `resource`/`export resource` 声明、分组、导入；`console`/`fs`/`clock`/`env` 由核心预声明 | 部分实现 | 声明/导出/导入已有（`src/stdlib/graph.cml:69`、`process.cml:20`、`tiles.cml:37`）；分组环 `ResourceGroupCycle` 0x1A2；标准资源仍 C++ 写死：`resource_semantics.cpp:760` `names{"console","clock","env","fs"}` | 标准资源非语言声明 | 否 | 标准库 + resource_semantics 2–3 文件 |
| 2 | §2.2 函数类型带 `ResourceSignature`（`Generic`/`Concrete`），`pure` 是空的 Concrete，进驻留键与 mangle | 已实现 | `resource_semantics.h:339-340`；`func.cpp:338`；`resolver.cpp:183,216` | 无 | CC 03-design.tex §3.3 "includes them in its type" | — |
| 3 | §2.1 `uses`/`pure` 语法、`UnknownResource`/`PureAndUses` 等诊断 | 已实现 | registry.tsv:272-289（0x1A0-0x1A4、0x20D）；`test/cases/effects/err_unknown_resource.cml`、`err_pure_and_uses.cml`、`err_group_cycle.cml` | 无 | CC 03-design.tex §3.3 | — |
| 4 | §7 步骤 4：标准库无体声明逐个写 `uses`/`pure`，`--verify-ops` 双向核对 | 部分实现 | `.cml` 含 `uses` 的 17 个文件；内建算子（prelude 的 print/map 等）访问表在 C++（B2-1） | 一半在 C++ | 否 | 同 B2-1 |
| 5 | §3.1 `#resource` 标准标签、`isHandleType`，只许名词性类型 | 已实现 | `resource_semantics.cpp:769-784`；`HandleTypeNotNominal` 0x1A3（registry.tsv:281，`gct/builder.cpp:1764`）；`err_handle_not_nominal.cml` | 无 | CC 03-design.tex §3.3 "each \#resource value denotes a resource" | — |
| 6 | §5.5 步骤 6：同资源冲突在建图时连顺序边 | 已实现 | B3-16 | 无 | 同 | — |
| 7 | §7 步骤 8：无序资源 `resource … unordered`，冲突不连边 | 已实现 | `test_support.cml:17`；`accessesConflict` | 无 | 否 | — |
| 8 | §7 步骤 9 / §9 判据 6：`wait`、前缀 `sync func`、旧三条警告从树与文档里干净删除 | 已实现（wait 与旧警告） | `grep "KwWait\|\"wait\"" src/parse src/compile` 0；`grep "VarParamInAsyncFunction\|CapturedWriteInAsyncFunction" src` 0；`sync` 仍作块/函数修饰（`parse/src/syntax/parser.cpp:480,542,563`），属 3.4 保留 | 无 | 否 | — |
| 9 | §4.4 / 步骤 10 第三方漏声明给一条可过滤 Hint `UndeclaredOperatorEffect`（0x3001A0） | 未实现 | registry.tsv 无该码；仍是日志 `introspect.cpp:307-332`（`CAMEL_LOG_WARN_S`） | 诊断未立 | 否 | registry + introspect 2 文件 |
| 10 | §6 `ExportedResourcesChanged` 警告（取决于 Q2） | 未实现（Q2 未决） | registry.tsv 无该码 | 随 Q2 | 否 | — |
| 11 | §1.1 取消只对 `cancellable` 资源/算子 | 未实现 | `grep cancellable src` 0 | 计划自己列在"不做"（§9） | 否 | — |
| 12 | §1.3 第 4 项 `requiredOrderings` 变成建图判据与验收 | 部分实现 | `resources.cpp:1274` 仍在，用途为 `test::resources`；无门禁 | 未成门禁 | 否 | — |

---

## B7. `repetition/README.cn.md`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | 图上两种重复 `EACH` 与 `LOOP`；库里的函数式算子"全部用这两种写法加普通递归写成，没有内置的重复算子" | 有两套 | `NodeKind::Each` 在（`graph_view.h:150-161`）；但 `map`/`filter`/`reduce`/`foreach` 仍是内建算子 `#op(':mark/map_arr')` 等（`src/stdlib/prelude.cml:1335,1341,1347,1353`），另 `:mark/unordered_foreach_arr`、`:mark/unordered_reduce_arr`（`para.cml:15,35`）；`grep ":mark/[a-z_]*_arr" src` 共 6 种算子，散在 `builtin_semantics.cpp`（13 处）、`builtin.cpp`（6）、`std/cpp/include/.../hof.h`（4）、`cml.cpp`、`transforms/reduce_loop.*`、`jvp.cpp` | 内置重复算子全在 | CC 03-design.tex:19 仅称 `EACH` 节点存在；其余否 | prelude + builtin 执行器 + cpp 后端 hof.h + autodiff 约 12 文件；不动冻结块；各后端（nvm/fvm/cpp）要换 |
| 2 | `each for … if … do …` 值是 `T[]`，几个迭代空间按位置配对、长度不等是故障 | 已实现 | 解析 `src/parse/src/ast/builder_expr.cpp:1596`、`syntax/parser_expr.cpp:97`；构建 `compile/src/gir/builder_control.cpp:2979-3205`；用例 `test/cases/consistency/comprehension/each_forms.cml`、`each_zip_unequal.cml` | 无 | 否 | — |
| 3 | `find`/`race` 早停，值是 `T?`；`find` 取下标最小命中，`race` 取最先成功 | 已实现 | `builder_control.cpp:2986-2994`（`EachJoin::First`/`Fastest`）；`exec_plan.cpp:307-314` 读 join；用例 `find_for_one_or_none.cml`、`race_fastest_takes_the_fast_arm.cml` | 无 | 否 | — |
| 4 | 四种汇合方式 `collect`/`keep`/`first`/`fastest` | 已实现 | `builder_control.cpp:2984-2994`；`std/gir/gir_metadata.cpp:174` 打印 `EACH[join]` | 无 | 否 | — |
| 5 | "不定先后"声明只由程序写出的 `each`/`find`/`race` 设置；它决定提交检查是否放行不同轮之间的冲突访问 | 与规定相反 | 标志存在并进规范形：`graph.h:477-483` `GCEachRef::unordered`、`gir_canonical.cpp:1416-1421`、`tns/topo_node_seq.cpp:187`；**没有任何决策读它**：`eachBodyWrite`（`resources.cpp:2431-2500`）对体/条件里任何写一律拒绝，`builder_control.cpp:3136-3140` 注释明写"the commit refuses one … whatever the repetition declared" | 声明写进了图却不起作用 | 否 | resources.cpp 1 处 + builder 回退逻辑；不动冻结块（字节已在） |
| 6 | 程序写 `each` 就接受不确定：体里带写的 `each` 保持 `EACH`，各轮访问可交错、每次访问原子 | 与规定相反 | 写资源的 `each`/`find`/`race` 被降成按序 `LOOP`：`builder_control.cpp:3136-3180` `eachRoundsConflict`→`buildCollectedLoop`；用例 `each_effect_joins.cml`、`conflicting_rounds.cml` 头注"the repetition is lowered as the LOOP that walks the rounds in order"；仅"说不出资源"时给 `EachFallbackToOrderedLoop` 警告（registry.tsv:442） | 带效应的 each 实际顺序执行 | 否 | 同 B7-5 |
| 7 | 推导式是糖：各轮访问互不冲突降成 `EACH`，否则按序 `LOOP` | 部分实现 | 默认降成两个内建算子：`src/tools/camel-cli/config.cpp:836-840` "calls is the two built-in operators filter and map … (default: calls until the back ends without EACH learn it)"；`context.h:107` `comprehensionLowering = Calls`；`--comprehension each` 才造 `EACH` | 默认不走 `EACH` | 否 | 默认值切换 + 后端补齐（B7-15） |
| 8 | `unordered_foreach` 就是 `each`，它和 `:mark/*_arr` 一起删掉 | 未实现 | `src/stdlib/para.cml:15,28` 仍在；`:mark/unordered_foreach_arr` 4 处 | 未删 | 否 | para.cml + builtin 执行器 |
| 9 | 体里给外面的 `var` 赋值是编译错误（`each`/`find`/`race`） | 未实现 | registry.tsv 无对应诊断；`builder_control.cpp:3000-3120` `buildEach` 无 `var` 写检查；按代码推断，写外层 `var` 会落成 cell 写并触发 B7-6 的回退（未运行） | 无诊断，静默回退 | 否 | 1 个检查（builder） |
| 10 | 故障：报下标最小的那个；别的轮效应不回滚 | 部分实现（未核） | 执行侧 `std/exec/exec_plan.cpp:289-314` 按 join；未逐后端核 | 未核 | 否 | — |
| 11 | 体的值是 `void` 时 `each` 的值是 `void` | 与规定相反 | `EachBodyGivesNoValue` 0x0B5（registry.tsv:125）：体不给值是编译错误；`builder_control.cpp:3125-3132` 诊断建议改写成 `loop for … do` | 规定"值是 void"，实现报错 | 否 | builder 1 处 + 诊断 |
| 12 | 值就是循环变量本身时省 `do`；只有一个循环变量 | 已实现 | `parser_expr.cpp:1656-1670`；`err_each_do_omitted_two.cml` | 无 | 否 | — |
| 13 | 库函数写法表：`map`=推导式、`filter`、`fold`、`foreach`、`find`、`any`/`all` 用 `find` 写、`first_of`=`race`、`reduce` 二分递归、`scan` 两遍算法 | 部分实现（多项缺失/不符） | `fold` 不存在（`grep "func fold" src/stdlib` 只命中 opt.cml 无关名字）；`first_of`、`unzip` 不存在；`scan` 仅 `stream.cml:126`（流版）；`find`/`any`/`all` 用顺序 `loop` 写（`array.cml:100-136`），不是 `find for`；`reduce` 是从左到右内建（`prelude.cml:1344-1349`） | `map/filter/foreach/reduce` 仍内建、`find/any/all` 非 EACH、`fold/first_of/unzip/scan(数组)` 缺 | 否 | `array.cml`、prelude 约 5 文件；不动冻结块；各后端 |
| 14 | `reduce` 合并树由元素个数唯一决定的平衡二叉树，结果各后端逐位相同；`op` 不必结合 | 与规定相反 | 同 B7-13：`reduce` 为从左到右内建 `:mark/reduce_arr`；另 `unordered_reduce`（`para.cml:35`） | 实现是 left fold | 否 | 同 B7-13 |
| 15 | 各后端调度同一个 `EACH`：nvm 按下标、fvm 降成字节码循环体内联、jit 编译同一循环、prl 切块并发、cpp 翻成 `for`、GPU/ONNX 借批处理或 `Loop` | 部分实现 | nvm/fvm：`src/stdlib/std/nvm/nodevm.cpp:821-831`、`std/fvm/compile.cpp:659-665`、`std/exec/exec_plan.cpp:269-314`；prl：`std/prl/taskflow.cpp:844,2110-2116` `runEachInBlocks`、`handoff.cpp:622`；**cpp**：`std/cpp/function_emitter.cpp` 只处理 `GCNodeKind::Loop`（:472,534），`grep Each` 仅命中注释，拒绝点未核；**onnx**：`stdlib/onnx/exporter.cpp` 只有 Loop 无 Each；`std::cml` 打印器 `cml.cpp:3444-3453` 明确 `fail(ref, "a comprehension …")`；jit 无 Each 专门处理（随 fvm 计划，未核） | cpp/onnx/gpu/cml 不支持 EACH | 否 | `std/cpp`、`onnx`、`tiles`、`cml.cpp` 各 1+ 文件；各后端；不动冻结块 |
| 16 | 批处理与融合只对收集、保留做；两种取首对选中的一轮求导，梯度为零 | 部分实现 | 求导：`src/stdlib/autodiff/pullback.cpp:1958-1969` 明写"no gradient reaches an EACH"，EACH 不可微；批处理规则集 `rulesets/vmap.cml` 无 EACH | EACH 不可微、不批处理 | 否 | autodiff + vmap 规则 |
| 17 | 求导：`map` 的反向是对体求反向的 `EACH`；`filter` 的反向把梯度散回保留位置 | 未实现 | 同 B7-16（pullback.cpp:1959-1967）；`:mark/map_arr` 仍内建 | EACH 无反向 | 否 | autodiff 1–2 文件 |
| 18 | 优化遍 `cse/fold/dce/inline` 都认得 `EACH` 的体（C++ 与 Camel 两套）；新机会：每轮相同的计算提到体外、`LOOP→EACH`、推导式接推导式融合 | 部分实现 | C++ inline 认得：`std/cxx/opt/inline/engine.cpp:260-266`；Camel 版 `opt.cml` 无 EACH 处理（grep 无命中）；循环不变量外提/`LOOP→EACH`/`EACH` 融合：grep 无任何实现 | 新机会 3 项均无，Camel 版缺 | 否 | opt.cml + std/cxx/opt 各数文件 |
| 19 | `std::gir` 画 `EACH[collect]`，汇合方式与"不定先后"进规范形；调试器单步按 0..n−1 | 部分实现 | 打印与规范形：`gir_metadata.cpp:174`、`gir_canonical.cpp:1416-1421`；调试器单步未核 | 调试器未核 | 否 | — |
| 20 | `EACH` 只用于长度已知的有限集合，范围直接按下标迭代不先转数组 | 已实现 | `graph.h:470-475` `spaceForm`；`LoopSequenceNotIterable`（registry.tsv:162）、流单独 | 无 | 否 | — |
| 21 | 验收：用纯 Camel 写的归并排序证明 `prl` 相对 `nvm` 的加速（`benchmarks/parallel/cases/merge_sort.cml`） | 未实现 | `merge_sort.cml:5,11` 仍 `import { sort, merge_sorted } from array`，叶子与合并交给内置 | 验收基准未换 | 否 | 1 个基准 + 依赖 B7-13/15 |
| 22 | 共享累加用 `fetch_add`、`unordered` 计数器、`atomic` 块 | 部分实现 | `src/stdlib/state.cml:63` `fetch_add`；`grep '"atomic"' src/parse src/compile` 无关键字 | `atomic` 块不存在（归 concurrency 组，此处仅记） | 否 | 归 concurrency 组 |
| 23 | "被放弃的轮"：纯的直接放弃；带效应的，声明可取消的才取消 | 未实现 | `grep cancellable src` 0 | 无取消 | 否 | 归 concurrency 组 |

---

## B8. `state/README.cn.md`（11-15 更新：与单元有关的条目作废，"var 只是写法，没有可变单元"）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | 11-15 起：`var` 只是会被重新绑定的名字，语言里没有可变单元；`var` 形参是"传入值、传回新值"（头部更新；edges §5.6） | 有两套 | 默认降级 `LoweringMode::Legacy`（`compile/src/gir/lowering_mode.h:23`；`kernel/.../context.h:107-112` 默认 `ssaLowering=false`；`compile/src/gir/program.cpp:233`）仍建 `:var/new` 单元：`Builder::materializeCell`（`builder.cpp:668`）、`newVariable(` 6 处、`:var/(new\|get\|peek\|take\|after)` 共 192 行/37 文件、`ResourceClass::Variable`（`resource_semantics.h:63`）21 处/11 文件；`--lowering ssa` 才不建单元（`config.cpp:798`） | 单元模型是默认，SSA 是可选开关 | CC 03-design.tex §3.2 "A var binding names a sequence of values rather than a storage cell… static single assignment form" 与默认实现不符；CC 05-evaluation.tex:83 自述"not the target SSA design"；EC 否 | `compile/src/gir` 约 12 文件、`kernel`（resource_semantics、operator_table）、`std/builtin` 执行器 `:var/*` 10+ 处、`std/cpp` 11 处、`std/exec` 9 处、`onnx` 导出器 7 处；动冻结块否（算子 id）；各后端要删 `:var/*` 算子 |
| 2 | 默认降级下，不逃出的 `var` 事后折成 SSA，逃出的保留单元 | 部分实现 | `builder.cpp:621-624` `collapseNonEscapingVariableReads` + `dropCarriedVariableUnits`；`builder.h:1155-1170`：被闭包捕获、作为 `var` 实参交出、`var` 形参的保留单元 | 三类仍是单元 | 同上 | 同 B8-1 |
| 3 | `--lowering ssa` 对 `var` 的覆盖：点名拒绝的类 | 部分实现（点名拒绝） | `src/compile/src/gir/ssa_lowering.cpp:7-35` 列 9 类，`builder_expr.cpp:512-548`、`builder_control.cpp:2333-2368,2454-2464` 以 `LoweringNotImplemented` 0x21F 拒绝：分支臂内写（Arm）、循环携带（LoopCarried）、被捕获（Captured）、模块顶层导出值（ExportedValue，已与 B8-4 重复）、路径写即元素/字段（PathWrite）、`var` 实参交给写它的调用（VarArgument）、臂值类型与 JOIN 不符（ArmValueType）、臂读另一臂建的值（ArmCrossingValue）；另有"只声明类型的 `var`"与"持有计数句柄的 `var`"。语料里各类出现次数：未核（树无二进制，未运行） | 8 类写法在 SSA 下不可用，默认仍走旧路 | 同 B8-1；SSA 测试仅 `test/cases/compile/ssa_lowering/`（4 例）、`probe/ssa-path-write/`（3）、`probe/ssa-residue/`（3） | 同 B8-1 |
| 4 | 模块顶层 `var` 改为编译错误，诊断指向 `let`/`Ref` | 已实现 | `TopLevelVarMutable` 0x224（registry.tsv:714；`compile/src/gct/builder.cpp:236-251` 带修复） | 无（残留一个已不可达的 SSA 拒绝类） | 否 | — |
| 5 | 显式可变单元 `Ref<T>`：`get` 读、`set`/`update` 写，`Ref` 里不能再放 `Ref` | 已实现 | `state.cml:41-90`；`RefContentHoldsRef` 0x211（registry.tsv:696） | 无 | CC 03-design.tex §3.2 | — |
| 6 | 闭包捕获的是值；离开的闭包捕获 `var` 的处理（11-15 后改为"按值"） | 部分实现 | `CapturedVarWrittenAfterTheClosure` 0x214、`CapturedVarHandedToVarParameter` 0x215（registry.tsv:699-700）按"闭包持有它读到的值"报错；实现仍是捕获单元（B8-2） | 语义按值、实现按单元 | 否 | 同 B8-1 |
| 7 | 规则一：状态作为值流动（循环携带状态、函数返回新状态） | 已实现（写法层） | `TopLevelVarMutable` 迫使如此；文档称标准库 28 处 `loop acc = …`（文档数，未复核） | 无 | CC 03-design.tex §3.2 | — |
| 8 | §4 标准写法表：缓存、记忆化用库函数变换 `memo(f)` | 未实现 | `grep -rn "memo" src/stdlib/*.cml` 无 `memo` 函数（只命中 remat 的注释） | 推荐写法里的库函数不存在 | 否 | 1 个变换（transforms） |
| 9 | §5.1 `var` 单元帧内分配、不进 GC 堆；§5.3 不可变值不成环 | 作废/未核 | 单元随 SSA 作废；"不成环"实现核实未读 | — | CC 03-design.tex §3.2（存储复用） | — |
| 10 | §8.5 复制提示：`camel inspect --copies` 列出本可原地却因还有读者而复制的地方 | 已实现 | `src/tools/camel-cli/config.cpp:981` `--copies`；`main.cpp:728-729` | 无 | 否 | — |
| 11 | §8.5 误拒诊断：闭包交给 `f` 而 `f` 能把它带走，给两种改法 | 部分实现（未核） | 单元捕获诊断见 B8-6；"看不到 `f` 所以拒绝"的专门文案未找到 | 未核 | 否 | — |

---

## B9. `state/local-resources.cn.md`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | §2 模式：身份变成资源、顺序代替传值、作用域给出纯（解冻—局部资源—冻结） | 已实现（`edit` 块） | `src/stdlib/graph.cml:50,511,669`（`Draft<F>`、`open`、`commit`）；用例 `test/cases/probe/editview/` 约 40 例、`editview_b/` | 无 | CC 04-implementation.tex "An edit block changes a local draft, and commit returns a new function" | — |
| 2 | §3 `sync` 块的匿名时间线、`edit` 的草稿，在出口遮蔽，对外是纯的 | 已实现 | `test/cases/probe/editview/block_footprint_ok.cml`、`block_footprint_exceeds.cml`；`DeclaredEffectExceeded` 0x1CB（registry.tsv:504） | 无 | 否 | — |
| 3 | §5 `edit` 的草稿靠块藏起来、不以值出现；拿一张图的节点去改另一张图在编译期报错 | 有两套 | 块头是句柄类型唯一来源（`compile/src/gct/builder.h:100-103`）；`Draft<F>` 以类型形式存在（`probe/editview_b/draft_of_one_type_is_not_another.cml`）；但 `graph` 库公开 `open`/`commit` 把草稿当值交出（`graph.cml:511,669`），逃出块的句柄只在运行时由 `draftOf` 检查（`probe/editview_b/draft_handle_leaves.cml` 头注"The type checker accepts it… the runtime check in draftOf"，`stdlib/graph/txn.cpp:193`） | 草稿既是块内隐式传递、又是库里可逃出的值；跨图节点的编译期拒绝未核到 | EC a-proofs.tex:668 "no value that the caller can reach holds a handle of that invocation"（形式化保证）；CC 否 | `stdlib/graph` 库 + 块编译 3–4 文件；不动冻结块与后端 |
| 4 | §5 编辑一步失败报成故障，沿草稿顺序边传播，到块体外那层变成块的错误值 | 已实现（用例存在，未运行） | `test/cases/probe/editview/body_fault_keeps_function.cml` 头注"the block's value is the error that fault became. The function the head was given is untouched" | 无 | 否 | — |
| 5 | §5 待定：是否推广成通用构造并写进原则 | 仍未决 | — | — | — | — |

---

## 仍未决的规定（文档自己标了待定/建议/未决，不计入差距）

1. `effects/plan.cn.md` §8 作者问题 Q1–Q5：Q1 `#resource` 范围（建议"只许名词性类型"，代码已按此做）、Q2 导出资源变化警告的基线（建议相对写出的 `uses`；代码未做警告，B6-10）、Q3 函数类型对资源泛型的表示（建议 `Generic`，代码已是）、Q4 返回的句柄是 Fresh 还是推断（建议推断）、Q5 `uses` 是约束还是发布值（与 Q2 绑定）。文档没有标"已定"；代码在 Q1/Q3 上与建议一致，Q2/Q4/Q5 未核。
2. `state/local-resources.cn.md` §5 待定：是否把"解冻、局部资源、冻结"推广成通用构造并写进原则。
3. `state/README.cn.md` §8：全部已划掉（已定），无未决项。
4. `repetition/README.cn.md` 末尾"待定"一节为空，无未决项。
5. `effects/liveness-fills.cn.md`：无待定项；§9 洞的修法"不在这张表里"，等于未裁定（B5-1、B5-7）。
6. 文档间冲突待裁定（本次审计发现，非文档自标）：B1-19（`print` 返回值）、B3-30（`map`/`filter` 是否要求 `pure`）、B3-27（删哪个保护开关）。

---

# C 表：优化器、重写、变换、增量、去函数化


审计对象：`audit-tree`（integration 91b8cfe146）。只读；证据行号均为本树实读。路径约定：设计文档写的 `lib/...`、`modules/...` 今天都在 `src/stdlib/...`（`src/stdlib/opt.cml`、`rules.cml`、`rewrite.cml`、`rulesets/`、`transforms/`、`autodiff/`、`std/cxx/opt/`）与 `src/kernel/runtime/`。
论文缩写：CC = `Camel-Archive/CC2027/paper/sections/`；EC = `Camel-Archive/ECOOP2027/paper/sections/`。
规模列：目录/文件数；"冻结块/后端"一栏默认"不动"，凡动才写。

现状计数（每行一条规定，按 [已实现/部分/未实现/相反/两套/数据记录] 归类，汇总见文末）。

---

## 一、graph-native-optimizer/README.cn.md

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| A1 | §4"`std::opt` 本身变成一个 Camel 函数：用策略组合子把规则集和遍串起来，不再是 C++ 里写死的流水线" | 相反+有两套 | `src/stdlib/std.cml:210` 声明 `opt` 无体，内核是 C++：`src/stdlib/std/cxx/opt/opt/opt.cpp:41-57`（`PassKernel optimizeKernel("std:opt"…)`），轮次循环在 `src/stdlib/std/cxx/opt/generic/generic.cpp` 约 2140-2225（C++ inline→`foldDraft`→`cseDraft`→算术→`dceDraft`）。Camel 侧只有 `opt::optimize`（`src/stdlib/opt.cml:725-727`：`inline->fold->cse->algebra->dce` 一轮，无 specialize、devirtualize、defun，无组合子） | 默认流水线仍是 C++；Camel 的 `optimize` 只是五步一轮、不是 `std::opt` 的替身 | **CC 05-libraries.tex §5.1 首段："`std::opt` is a Lang library. It specializes functions…inlines…"**（陈述了，实现不符）；CC 05-evaluation.tex:67 同时承认 C++ 为 fast path | `std/cxx/opt/` 约 4 目录 12 个 cpp；改成 Camel 函数需补 specialize/devirtualize/defun 的 Camel 版；不动后端 |
| A2 | §2"设计目标：工作尽量落在第一层，第三层压到最薄"；反例 `cse` 平方扫描要改成饱和（相等值合并=同余闭包） | 部分 | `opt.cml:200-223`（`merge_plan` 已改成按键哈希 `Map<string,int>`，不再平方）、`:304-306 cse`；仍是第三层的 Camel 循环 + 文本键（`merge_key`），不是饱和引擎的同余闭包；README 6 节"cse 同时改成饱和的写法"未做 | 平方问题已除，但不是"声明相等、交给引擎" | 否 | `opt.cml` 1 文件 |
| A3 | §3 内核清单；"不在清单里的都属于 Camel：每一个优化遍…" | 部分 | 仍在 C++（行数本树实数）：`std/cxx/opt/inline/` 1808、`defun/` 2051、`generic/` 3888（generic.cpp 2304 含 fold/cse/dce 本体）、`specialize/` 71 + 共用 inline engine、`devirtualize/` 42、`tensor/passes/fuse.cpp`、`std/macro/` 1438；`std::cxx::order` 仅 C++（`generic.cpp:2302`），`opt.cml` 无 `order` 导出 | 去虚化、特化、融合分组、去函数化分析、`order`、内联的拼接策略仍在 C++ | 否（CC 不陈述内核划分） | `std/cxx/opt/` 全部 + `tensor/passes/` + `std/macro/` 约 6 目录 |
| A4 | §3.3 通用图算子：`reinterp` 一族、`split`、`transpose`、复制图改端口分类、区域拼接/拆出；"每加一个，要说明被至少两种变换共用" | 部分 | `transforms::reinterp` 只是占位遍，不是 `reinterp<H>(f)`：`src/stdlib/transforms/module.cpp:7-22` 自述"签名今天写不出（`Reinterp`、`is_rule_set` 不存在）"，只数节点并建空图；`src/stdlib/transforms.cml:1-31`。`jvp`/`vmap`/`split`/`transpose`/`remat`/`first_with_as_param` 各是专用算子（`transforms/signatures/transforms.cml:48,70,99,116,133,169`）。拼入有 `inline_call`、外提有 `outline`（`graph.cml` 导出表）；循环合并/拆分、链上调序（除 `order`）无 | 通用 `reinterp` 不存在；jvp/vmap 不是它的实例 | **CC §5.2 "reinterp replaces the meaning of each operator…" 与 "jvp(f)=reinterp<jvp>(f)"、"Batching is reinterp with batching rules"**（陈述了，实现不符）；EC rewriting.tex:84-86 把 `reinterp` 作内核操作；EC scope.tex:32 承认不处理函数值调用 | `src/stdlib/transforms/` 约 35 文件 |
| A5 | §4 四种写法表：规则+事实→`opt::algebra`/`fold`/`order`/去虚化；饱和+提取→`cse`/`saturate`/`extract`；图函数→内联、特化、去函数化分析、融合分组；库组合→求导、vmap、remat | 部分（逐项） | algebra：`opt.cml:509-511`＝`rules::simplify` 已实现；`opt::fold` 是 Camel 命令式循环 + `eval`（`opt.cml:387-498`），非规则+事实；`order` 无 Camel 版（`std.cml:435-436` 仅 C++）；去虚化 C++（`devirtualize.cpp` 42 行转调 inline engine）；内联 Camel 版存在但自述 4 处与 C++ 不齐（`opt.cml:527-543` unaligned 1-4）；求导/vmap/remat 是库+C++ 算子（A4） | 规则+事实的覆盖面只到 algebra；其余为命令式 Camel 或 C++ | CC §5.1 称"algebraic laws are rules; structural transformations use edit blocks"（与 algebra/inline 的 Camel 版相符） | 同 A3 |
| A6 | §4.1 造图靠求值：写解释器，`std::macro`+内联+特化+折叠把"沿图走、查规则"算掉，残余就是新图 | 部分 | `#macro` 与 `std::macro` 存在（`std.cml:30`，`std/macro/` 1438 行）；但前向求导不是 Camel 解释器，而是 C++ `src/stdlib/transforms/jvp.cpp`（5363 行）；`vmap.cpp` 854 行；README "先做小样"（解释器版 jvp 对比图/耗时/行数）未见 | 小样未做；变换仍是 C++ 造图 | 否 | `transforms/jvp.cpp`、`vmap.cpp` 2 文件 |
| A7 | §4.1 风险对策：残余不留闭包；消不干净指名报出；展开设上限 | 部分 | 去函数化拒绝时按族发警告并计数（`std.cml:32-47`；`std/cxx/opt/defun/defunctionalize.cpp:30-48` 列 5 类拒绝；`test/plans/feat/opt/defun.plan.toml:133-145` 一例：高阶算子 `map`/`zip` 持有函数值→整族拒绝、闭包留下）；展开上限：`growth_budget` 4096（`std.cml:196`） | 残余闭包可存在（见 §七 D4） | 否 | — |
| A8 | §4.2 工具表：规则、事实、饱和+提取、策略组合子、通用图算子、类型层计算"已有" | 已实现 | 规则 `rules.cml`（37 条）、事实 `rewrite/fact.cpp`、`rewrite.cml:111-163`、组合子 `rules.cml` 的 `seq/first/repeat/until/alternate`（约 454-560 行）、类型层 `types.cml:113-151,181,225,248,262,291` | — | CC §4.2、§5.1 | — |
| A9 | §4.2 覆盖表"还要补的"：区域算子（拼入/外提/循环合并拆分/链上调序）、程序级事实、生成新声明、按代价决策 | 部分/未实现 | 拼入 `inline_call`、外提 `outline`、`order`、`relative_cost`、`extract` 代价函数均有（`graph.cml` 导出表，`rewrite.cml:144-146`）；循环融合/拆分、"生成新声明"无；"融合分组/内联与否"的代价模型无（Camel 内联用大小规则 `opt.cml:557-650`） | 缺循环合并拆分、生成声明、融合代价 | 否 | — |
| A10 | §5.1 程序级事实：引擎内置 `targets`（0-CFA）分析、调用图、未知兜底、集合型事实、差分检查 | 未实现 | `grep targets|0-CFA` 在 `src/stdlib/*.cml`、`src/stdlib/rewrite/` 无命中；`rewrite/fact.cpp:401-412` 事实只沿节点数据依赖求值，端口/循环回路取 `initial` | 整块未做；去虚化因此仍在 C++ | 否 | 新增引擎分析，`src/stdlib/rewrite/` + `kernel/runtime/` 数文件；不动后端 |
| A11 | §5 #2 批量查询：按模式/事实批量选节点 | 未实现 | `graph.cml` 导出表只有逐节点读（`nodes/inputs/users/kind…`），无模式查询 | — | 否 | `graph.cml` + `src/stdlib/graph/` |
| A12 | §5 #3 成组原子改写：事务跨图、整组失败整组拒绝 | 部分 | 草稿覆盖整个函数的全部图（`graphs(d)`/`commit::<F,G>`，`graph.cml`）、提交整体校验；但没有 Camel 侧"改一族调用点签名"的成组写法，去函数化仍 C++ | 能力有，缺面向去函数化的成组 API | EC 提交检查（`rewriting.tex:60-62`）陈述草稿整体提交 | `src/stdlib/graph/` |
| A13 | §5 #4 由事实生成类型与函数（每族一个 `enum`） | 未实现 | 无该 API（`graph.cml`、`types.cml` 均无）；`enum` 由 C++ defun 直接造（`defunctionalize.cpp:100+`） | — | 否 | — |
| A14 | §5 #5 规则应用控制：终止（燃料/轮数）与代价显式写出 | 部分 | `rounds` 是 `with` 参数（`rewrite.cml:130`）；代价是 Camel 函数参数（`rewrite.cml:144-146`）；但引擎的 `newWritings`/`unions` 上限只在 C++ `Budget`（`kernel/include/camel/runtime/writings.h:308-312`），Camel 侧不可设（`rewrite/module.cpp:1751-1752` 只读 rounds） | 节点预算不暴露 | 否 | `rewrite/module.cpp`、`rewrite.cml` |
| A15 | §5 #6 分层度量：每遍报告时间在引擎/第二层/第三层各多少 | 未实现 | 无对应读数；`writings.h:377` 仅"Where the time went, for measuring (nothing in the engine reads them)" | — | 否 | 构建期开关 `CAMEL_PROFILE`，数文件 |
| A16 | §5 #7 图 API 能新建节点、区域、函数 | 部分 | 有 `add_param`、`add_constant`、`outline`、`inline_call`（`graph.cml`）；无"新建算子节点/区域" | `split`/`transpose` 因此无法用 Camel 重写 | 否 | `src/stdlib/graph/` |
| A17 | §5 #8 代码里与流水线里调用遍写法一致：`f->std::opt<rules:[…]>` = `std::opt rules=[…]` | 部分 | 代码调遍已通：`test/cases/compile/pass_call/cse_on_a_function.cml:8`（`f->std::cxx::cse`）；但 `std::opt` 声明里无 `rules` 参数（`std.cml:190-210`：safe_fp/growth_budget/constant_budget/check_screens/settle_runs），`docs/language/09_rules_and_facts.md` §9.4/§9.8 自认"尚未实现"（该文称"源码里解析不到 `std::opt`"，今天 `std.cml:210` 已声明，名字解析未核） | 无 `rules` 参数 | 否 | `std.cml`、`std/cxx/opt/opt/opt.cpp`、`rewrite` 规则传入通路 |
| A18 | §6/§7 "fold/cse/dce 两套并存，C++ 保留作对照；Camel 版先做到在全量用例上与 C++ 版相同的图、性能同量级" | 有两套 | Camel：`opt::fold/cse/dce/algebra/saturate/inline`（`opt.cml` 7 个导出）；C++：`std::cxx::fold/cse/dce/algebra/saturate/inline/small/arm/hybrid/devirtualize/specialize/order`（`std.cml:358-437`）；对照只在小语料：`test/plans/feat/opt/cxx_isolation.plan.toml`（27 条）、`camel_passes.plan.toml`（43 条，tier=fast）；"全量用例"相同图未见；谁走旧路：`std::opt` 默认、固定步 `std::defunctionalize`（`kernel/execute/pass.cpp:2531`）、`std::cxx::saturate` 反过来转调 Camel `opt::saturate`（`opt.cpp:18-36`）、C++ 算术步转调 `rules::simplify`（`algebra.cpp:295-311`、`generic.cpp:2175-2181`） | 对照覆盖面是语料不是全量；规则库只有一份（rules.cml） | CC 05-evaluation.tex:67："same graph on **94%** of functions（prelim），4.7× fewer lines，4.1–7.4× slower（mock）"——数字占位，实测未核 | — |
| A19 | §7 "不再新增 C++ 遍" | 部分（未发现违反） | `git log --since=2026-11-27 --diff-filter=A` 新增 .cpp 中无优化遍（有 `jit/src/compile_pass.cpp`、`transforms/split_recursion.cpp`、`tail_loop.cpp` 属变换内部）；`std::cxx::order` 在 11-22 之前已在 | 无新增，但也无迁移 | 否 | — |
| A20 | §7.1–4 迁移规矩：规范形比对、`camel_passes` 整层、编译时间分层、默认换 Camel 版的前提 | 部分 | 1 规范形比对 ✓（`cxx_isolation.plan.toml` 用 `std::jgir canonical=true`）；2 `camel_passes` 为 fast 层（plan 头部 tier="fast"）；3 分层编译时间 ✗（见 A15）；4 默认仍 C++ ✓（与规定一致，`std.cml:351-356`） | 第 3 条缺 | CC 05-evaluation.tex:67 | — |
| A21 | §6 "已在：图事务、查询、规则与事实、饱和与提取、策略组合子、规则校验（`lib/verify/`）、程序变换三算子" | 已实现 | `src/stdlib/verify/translate.cpp`（489 行，整数标量翻译层）、`graph.cml`、`rewrite.cml`、`rules.cml` | — | CC §4.2 | — |

---

## 二、rewrite/README.cn.md（规则/策略/分析 v1；16 条已确认）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| R1 | §1 语言只增 `rule` 与 `fact`(原 analysis) 两种声明，策略与合法性检查是标准库普通函数 | 部分 | `rule`/`fact` 声明 ✓（`parse/src/ast/builder_rule.cpp`）；策略 ✓；`legal<pred>`（§5）无：`grep "func legal"` 全 `src/stdlib/*.cml` 无命中 | 缺 `legal` | CC §4.2 | `rules.cml`/`rewrite.cml` 1-2 文件 |
| R2 | §2.1 `rule 名<ctx>(形参) { 左 => 右 }`、`<=>`、`when`、`#requires`；`rule` 是 `Rule` 值、可导出导入、规则集是 `Rule[]` | 已实现 | `rewrite.cml:29` 类型 `Rule`；`rules.cml` 37 条 `export rule`（`grep -c "^export rule"` = 37）；`docs/language/09` §9.1-9.2 | — | CC §4.2 | — |
| R3 | §2.2 字面常量逐位相等（`0.0` 不匹配 `-0.0`） | 已实现 | `kernel/runtime/writings.cpp:179-183` `sameConstantValue` 比规范位；`rules.cml` `float_add_neg_zero`（`+0.0` 非单位元） | — | 否 | — |
| R4 | §2.2 可交换算子：单向先按书写顺序、不行再对调；双向不替它交换；未声明交换律的永不对调 | 已实现 | `writings_match.cpp:267,316`、`writings.cpp:200-224`（`declaredCommutative` 读算子语义）、`rewrite` 的 `ordered` 参数（`docs/language/09` 末段） | — | 否 | — |
| R5 | §2.2 同一模式变量多次出现=同一值（饱和中同一等价类） | 已实现 | `writings_match.cpp:210-221`（`store_.same(context, …)`，`const` 例外按值比） | — | 否 | — |
| R6 | §2.2 `const` 形参只匹配常量；类型相同才匹配 | 已实现 | `kernel/runtime/rules.cpp:125-126`（`patConst`/`patVar(…,dataType)`）；诊断 `RuleConstParamNotMatched`（`builder_rule.cpp:171`） | — | 否 | — |
| R7 | §2.2 `_` 开头形参匹配任意值（命名约定） | 未核（约定，无机制） | 在 `builder_rule.cpp`、`rules.cpp` 未见对 `_` 的特判 | — | 否 | — |
| R8 | §2.2 访问、分支、循环可作为整体出现在模式里；§2.4 访问锚点（两侧都有的语句保留） | 未实现（点名拒绝） | `kernel/runtime/rules.cpp:101-106`（常量判定拒绝带 ctrl/sync 边）、`:142-144`（"has an operator with a context argument or an order dependency"）、`:156-157`（"a term that is not an operator, a constant or a parameter"）；`rules.cpp:9-14` 头注：branch/loop/用户函数调用被拒；`rules.cml:322-327` 自述"gaps in the engine"；`test/cases` 无带访问的规则两侧 | 模式只能是算子/常量/形参的树 | **EC rewriting.tex:67-76 陈述：规则两侧可带访问，两侧都有的语句是锚点**（陈述了，实现拒绝——属保守侧）；EC supplement 命题 Rule-commit | `kernel/runtime/rules.cpp`、`writings_match.cpp`、`writings_driver.cpp`（约 4 文件，写法解析还在 `parse/src/ast/builder_rule.cpp`、`compile/src/gir/rule_templates.cpp`） |
| R9 | §2.2 调用用户函数的模式（按身份匹配） | 未实现 | `rules.cpp:156-157`（调用节点非算子→拒绝） | — | 否 | 同 R8 |
| R10 | §2.2 多出口元组模式 `(e1,e2)=>(r1,r2)` | 未实现 | `rules.cpp:51-56`（单个 result）；`rules.cml:322-327` 点名"QKV multi-root fusion…multi-root patterns" | — | 否 | 同 R8，并要改匹配引擎 |
| R11 | §2.3 右边只用左边变量与常量；全常量子表达式改写时求值，不用许可 | 已实现 | `rules.cpp:151-153,162-176`（`computed`/`patCompute`）、`:212-216`（右边用了左边没有的参数→`RuleCompileError`） | — | 否 | — |
| R12 | §2.3 新节点继承被匹配节点的标签（按登记的合并规则；合并不了规则不生效）；块上 `#fused{…}` 给新节点加标签；"由哪条规则产生"来源标签 | 部分/未实现 | 继承标签：`writings_driver.cpp` 仅拷贝 origin（`:280`、`:566` `base.origin = draft_.nodeOrigin(...)`），未见标签合并；`#fused{}` 无（`rules.cml:322-327`："a fusion region marked by an attribute…gaps in the engine"）；来源：仅 `run<explain:true>` 的记录（`writings.h` Budget 后 `RewriteStep` 日志；`rewrite/module.cpp:1149-1206`），不是节点标签 | 标签继承与块标签未做 | 否 | `writings_driver.cpp`、`rules.cpp`、`builder_rule.cpp` |
| R13 | §2.4 被匹配的内部节点（根以外）没有模式外使用者，否则不匹配 | 与规定有出入 | `writings_driver.cpp:392-405`：有外部读者的内部项照样匹配，只是不被擦除（`readOutside` 则 `continue`） | 不拒绝匹配，只保留；结果语义等价但不是"不匹配" | 否 | — |
| R14 | §2.5 泛型规则（`rule r::<T>`，约束写在 `when`） | 已实现 | `rules.cml` 35 条 `::<T>`；`test/cases/modules/rules/generic_*.cml` | — | 否 | — |
| R15 | §2.6 `when` 在匹配后、替换前执行，无效应，可读类型/标签/事实/纯度 | 已实现（标签读未核） | 诊断 `EffectInRuleCondition`（`docs/language/09` §9.2 反例）；`test/cases/modules/rules/condition_*.cml` | — | 否 | — |
| R16 | §2.7/#13 `<=>` 用于贪心引擎是**编译期**错误 | 部分（运行期错误值） | `rewrite/module.cpp:1134`、`:1217` 返回错误值 `RuleTwoWay`（`rewrite` 是运行时的遍，非编译期） | 时机不同 | 否 | — |
| R17 | §2.8 强制检验：测试工具枚举全部 `rule`，随机检验；标准库不通过不能合并 | 部分 | `check`（`rewrite.cml:175-193`）；`test/cases/modules/rules/check_every_rule.cml` 交全部导出规则；`scripts/release-gate.mjs:162` 把 `rule-proofs.mjs --require-solver` 放进发布闸门；合并闸门含 `rules.plan.toml`（`test/plan-selection.json:363` 的触发路径）；证明未在合并闸门强制（本机无 z3：`node scripts/rule-proofs.mjs` 输出 `SKIPPED: no SMT solver was found`） | 合并闸门只到采样 | CC §4.2 "Before a rule enters a library, check samples" ✓ | — |
| R18 | §3 策略组合子 `rewrite/saturate/extract/seq/fixpoint/try/first/within` | 部分/文档冲突 | 有：`rewrite/saturate/extract`（`rewrite.cml:111-146`）、`seq/first/repeat/until/alternate`（`rules.cml` 组合子节）；无：`fixpoint`、`try`、`within`（`grep` 无命中）。v2 §8.5 已把集合改成 `repeat/seq/until/alternate`，v1 README 未同步 | README 写的 3 个组合子不存在；以 v2 为准 | 否 | — |
| R19 | §3/#16 预算只计轮数与节点数，不计时间；耗尽返回已达状态不报错 | 部分 | 引擎 `Budget{rounds,newWritings,unions}`（`writings.h:308-312`，注释"The run stops, without an error"）✓；Camel 只暴露 `rounds`（`rewrite.cml:130`） | 节点预算不可设（同 A14） | 否 | — |
| R20 | §3 结果确定（规范顺序、并查集合并顺序、提取平局按规范编号） | 已实现（注释级核） | `writings.h:20` "nothing here depends on the order of a hash table"；`WritingStore` 并查集 `writings_store.cpp:36-80` | — | 否 | — |
| R21 | §3 提取：不裁剪访问资源的节点；纯节点只按可达性保留 | 已实现（未逐行核提取代码） | `src/kernel/runtime/writings_extract.cpp` 546 行；用例 `test/cases/modules/rules/extract_boundary.cml` | — | 否 | — |
| R22 | §4/§4.2 分析声明与求值：沿数据依赖传播，汇合 `join`，循环 `widen` 求不动点；多写法各算事实用 join 合并；按节点版本判有效、沿使用者索引增量重算 | 部分/未实现 | `join` 汇合 ✓（`fact.cpp:395-398`）；**循环回路直接返回 `initial`**（`fact.cpp:405-412` "the first version has no widening"，头注 `:11-13` 同）；`meet/widen/narrow` 只被存入描述（`fact.cpp:124-130,658-660`），全文件无调用；多写法合并：`classFact`（`writings.h:655-666`）全树无调用方；增量重算：`rewrite/fact_persist`/`kernel/runtime/fact_persist.cpp` 未核 | widen/narrow/meet 不执行；饱和中事实不随写法合并 | 否 | `rewrite/fact.cpp`、`writings.h` 约 3 文件 |
| R23 | §4.1 带参数的事实（参数是节点，`pair(x,y)`） | 已实现 | `fact.cpp:15-21`；`docs/language/09` §9.6 | — | 否 | — |
| R24 | §4.3 事实的强制检验：枚举 `fact`，检验 `join` 交换/结合/幂等、`on` 单调、随机程序检验正确性 | 未实现 | `check` 只收 `Rule[]`（`rewrite.cml:175-193`）；全树无 fact 检验入口 | 整块缺 | 否 | 新工具，`rewrite/` + 测试 |
| R25 | §4.4 内建分析（常量、类型、形状、纯度、效应）尽量也用 `fact` 写 | 未实现（原生实现） | 原生事实 `src/kernel/runtime/core_facts.cpp`、`kernel/facts/core_kinds.cpp` | 未用 `fact` 写 | 否 | — |
| R26 | §5 `legal<pred>` 合法性检查 | 未实现 | 同 R1 | — | 否 | — |
| R27 | §6 十六条裁定 | 部分 | #1-5,9-12(部分),14,15 实现；#6、#7、#8(区域/循环模式) 未实现（R8-R10）；#10 未实现（R12）；#13 运行期（R16）；#16 部分（R19） | 见各行 | — | — |

---

## 三、rewrite/v2.cn.md（规则语言第二版）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| V1 | §1 类型泛型；`const c` 在 `when`/右边是值；形参类型由匹配器检查；规则可带 `with` 参数 | 已实现 | `docs/language/09` §9.3；`rules.cpp:122-126`；用例 `with_rules.cml`、`err_rule_with_unbound.cml`、`const_type.cml` | — | 否 | — |
| V2 | §2 算子变量：形参是函数类型匹配任意二元算子；`commutative(op)/associative(op)/identity::<T>(op)/distributes(mul,add)` | 未实现 | `rules.cpp:138-154` 模式只接具体算子 `patOp(body->oper,…)`；`grep "identity::<\|distributes"` 在 `src/stdlib/*.cml` 无命中 | — | 否 | 匹配器与规则头解析，约 4 文件 |
| V3 | §3 多根模式（左边元组=同一图同时存在的几个值） | 未实现 | `rules.cpp:51-56`；`rules.cml:322-327` 自述 | 验收用例 QKV/divmod 无 | 否 | 同 R10 |
| V4 | §4 `when` 与右边可调任意纯 Camel 函数，读 `shape(x)`、`attr(x)` | 部分 | `when` 能调函数 ✓（`rules.cml` 的 `combine_same_sign` 等守卫）；右边调函数/`shape`/`attr` ✗（`rules.cpp:156-157` 非算子节点拒绝；全树无 `shape(` 条件用例） | 右边不能调函数 | 否 | `rules.cpp`、`builder_rule.cpp` |
| V5 | §5 代价是 Camel 函数；`rules::nodes`、`rules::flops`；字符串形式删除 | 部分 | `rewrite.cml:144-146`（`cost: (n: Node, inputs: float[]) => float`）；`rules.cml` 的 `nodes`、`default`；`flops` 无；字符串形式已无 | 缺 `flops` | 否 | `rules.cml` |
| V6 | §6 结合交换多重集匹配；交换/结合不再写成规则 | 已实现 | `writings_match.cpp:316-346,575`、`writings.cpp:488-503`；`rules.cml:104` 与 `algebra` 头注 | — | 否 | — |
| V7 | §6.5 调用模式 `f(x)`（FUNC+CALL 统一）、绑定模式 `f<w>`、统一项视图 | 未实现 | `rules.cpp:156-157` | — | 否 | 同 R8 |
| V8 | §7 控制区域上的模式（分支、循环）；高阶模式（lambda 绑定）；丢掉与移出用同一谓词"纯且不会出故障" | 部分 | 区域/高阶模式 ✗（R8）；"丢掉"：删除保护 `protect_order/protect_faults` 默认真（`writings.h:316-322`，`writings_deletion.cpp:43-68`）✓；"移出"无对象（无区域模式） | 区域模式整块缺 | 否 | 同 R8 |
| V9 | §7.5 `fact` 取代 `analysis`：头/`match`/`case`/`join meet widen narrow`；旧写法删除 | 部分 | 语法、诊断 `FactCaseDefaultMissing`、`FactJoinRequired`（`builder_rule.cpp:791,821`）✓；`meet/widen/narrow` 解析但不执行（R22）；`grep "analysis"` 在 `src/parse` 无关键字命中 | 三个子句形同虚设 | 否 | `rewrite/fact.cpp` |
| V10 | §7.5 带类型参数的事实（一项声明、每个类型实参一项事实）；`with` 参数事实 | 已实现 | `fact.h:19-31`；`test/cases/modules/rules/fact_at_type_argument.cml`、`fact_with_*.cml` 有绿用例（`docs/language/09` §9.8 称"尚未实现"——文档过时） | 文档过时 | 否 | — |
| V11 | §8 `check` 覆盖：带 `when` 规则也采样；多根/算子变量/多重集分别对照；丢弃的部分必须纯 | 部分 | 带 `when` 采样 ✓（`check_when.cml`）；多根/算子变量无对象；丢弃必须纯 ✓（删除保护）；explain/why_not 报"会丢掉效应"未核 | — | CC §4.2 | — |
| V12 | §8.1 形式化验证：SMT（Z3）证明规则；许可=前提；覆盖 f64/f32/f16/bf16 与 int/i32；报告 `proved/refuted/sampled`；`refuted` 不得入库；Z3 作可选构建依赖 | 部分 | 报告词表 ✓（`rewrite.cml:55` `Verdict = enum {Proved, Refuted, Sampled}`）；证明走**仓库外 z3 可执行 + `scripts/rule-proofs.mjs`**，不是构建依赖（`grep CAMEL_Z3_VERIFY cmake CMakeLists.txt` 无命中）；f16/bf16：`rule-proofs.mjs:905` 仅 bf16 相对误差说明，实例集只有 int/i32/float/f32（`rule-inventory.cn.md` §4.2）；`refuted` 闸门在发布闸门（`release-gate.mjs:162`）；本机无 z3，读数 31 proved/6 unknown **未核** | 四个浮点宽度未覆盖；构建依赖方式与设计不同 | CC 06-related.tex 只提 Ruler/Alive2 作相关工作，未称 Camel 已证明；CC §4.2 称 `check` 采样（相符） | `scripts/rule-proofs.mjs`、`src/stdlib/verify/` 2 文件 |
| V13 | §8.5 规则是 `Rule` 值、规则集是数组、调度是普通函数、组合子 `repeat/seq/until/alternate`；预算作参数 `budget:{rounds,nodes}` | 部分 | 值/数组/组合子 ✓（`rules.cml` 组合子节）；预算只有 `rounds`（`rewrite.cml:130`），无 `nodes` | 同 A14 | CC §4.2 | — |
| V14 | §8.6 关系：无体 `fact` 是由规则填写的关系表；规则右边可断言事实；半朴素求值 | 未实现 | `fact` 必须有 `match` 体（`test/plans/feat/modules/rules.plan.toml:1830-1836`：无 case 报 `SyntaxDiag::UnexpectedToken`）；`grep semi-naive` 无命中 | 整块缺 | 否 | 语法+引擎，约 5 文件 |
| V15 | §8.7 解释：`explain`/`explain_all`/`why_not`；调试器命令；`explain:true` 才记录；未打开报 `NoAttribution` | 已实现（"哪个事实还不知道"类未核） | `rewrite.cml:227-262`；`rewrite/module.cpp:1400-1421`（`NoAttribution`）；调试器 `src/tools/debugger/src/core/explain.cpp` | — | 否 | — |
| V16 | §8.8 速度：规则集编译为匹配自动机并进缓存；增量 e-matching；合并后批量重建；AC 匹配消爆炸 | 部分 | 批量重建 `rebuild()`（`writings.cpp:614`、`writings.h:508`）✓；AC ✓（V6）；自动机、增量 e-matching：`grep -i "automaton\|frontier\|incremental"` 在 `writings*.cpp` 无命中 → 未实现；"不慢于旧 C++ 定律表/与 egg 同量级"未核 | 缺自动机与增量匹配 | 否 | `kernel/runtime/writings_match.cpp`、`writings_driver.cpp` |
| V17 | §8.8.1 紧凑写法：类上存按值信息、写法存连续区、hashcons 先查后建、只在需要时落回图、原图节点即初始写法 | 部分（hashcons 有，紧凑区无） | 同余索引 `writings.h:528,406`、`writings.cpp:488-503`（键=算子+输入类）≈ hashcons；写法仍是草稿图节点，`WritingStore` 只存节点引用的并查集（`writings_store.cpp:36-66`） | 没有"不经草稿图的连续内存区" | 否 | `kernel/runtime/writings*.cpp` 约 5 文件 |
| V18 | §8.9 按目标支持抽取 `extract<supported_by<onnx>>`；ONNX 导出与 `#gpu` 先饱和再抽取 | 未实现 | `grep supported_by` 无命中（仅 `state.cml` 的无关函数）；`onnx/exporter.cpp` 6471 行 C++ 降级，无 rewrite 调用 | — | 否 | `src/stdlib/onnx/` 约 15 文件 |
| V19 | §8.10 精度规则库 `rules::accuracy`（`log1p`、`expm1`、`hypot`）、`refine_accuracy` 许可、`extract<rules::error>` | 部分 | `rules.cml` 的 `accuracy`/`accuracy_laws`（3 条：`array_log_softmax_of_softmax`、`float_log1p`、`float_expm1`）✓；`hypot` 规则无（`rules.cml:291` 注释说明刻意不写）；`rules::error` 无 | 缺 `hypot` 与误差代价 | 否 | `rules.cml` |
| V20 | §8.11 转译即降低（目标算子无体声明+降低规则+饱和+抽取）；执行即改写到范式（`semantics` 规则库） | 未实现 | `grep onnx::Add` 无；ONNX 导出为 C++ `onnx/lowering.cpp`、`exporter.cpp`（6471 行）；无 `semantics` 规则库 | — | 否 | `onnx/` + 新规则库 |
| V21 | §9 实施顺序 12 步（验收：重写 `rules.cml`；QKV；以 Camel 重写 ONNX 导出；四后端差分） | 部分 | 步 1、5(部分)、8 完成；2(算子变量)、3(右边调函数)、4(多根)、6、7、10、12 未做；9、11 部分 | 见各行 | — | — |

---

## 四、rewrite/rule-inventory.cn.md（快照；数据记录，仅摘规定性句子）

| # | 规定/断言 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| I1 | "37 条 `rule` 全部 `export`；`std::opt` 规则库唯一来源；C++ 侧不再注册规则" | 已实现 | `grep -c "^export rule" src/stdlib/rules.cml` = 37；`algebra.cpp:295-311` 转调 `rules::simplify`；`neutral_only` 参考模式 `algebra.cpp:325` | — | 否 | — |
| I2 | "标准库另有 10 条 rule 求导（5 jvp+5 transpose）" | 数据已过时 | 今天 `rulesets/jvp.cml` 126 条、`transpose.cml` 77 条、`vmap.cml` 27 条（`grep -c "^export rule"` + 缩进匹配） | 文档数据过时 | — | 文档更新 |
| I3 | "默认一步跑 34 条（algebra 31 + accuracy 3），饱和 33 条（algebra + distribution）" | 已实现 | `rules.cml:346-388`：algebra 31 项、`distribution` 2、`accuracy_laws` 3、`fusion_laws` 1；`simplify`（`rules.cml` 约 392-395）与 `saturate_all` | — | 否 | — |
| I4 | 许可分组 23/5/2/4/3；`#requires` 共 14 条 | 已实现（总数核；分组未逐条核） | `grep -c "^#requires" src/stdlib/rules.cml` = 14 = 5+2+4+3 | — | 否 | — |
| I5 | "31 proved / 0 refuted / 6 unknown；差分执行覆盖 34 条" | 数据记录，未核 | 本机无 z3（`node scripts/rule-proofs.mjs` → `SKIPPED: no SMT solver was found`）；差分计划 `test/plans/feat/modules/rules_differential.plan.toml` 存在 | — | 否 | — |
| I6 | "没有求解器打印 SKIPPED 并退出 0，静默通过不允许；`--require-solver` 把无求解器变失败" | 已实现 | 本机实跑如上；`release-gate.mjs:162` 带 `--require-solver`；`rules_proofs.plan.toml` 存在；`plan-selection.json:363` | — | 否 | — |

---

## 五、rewrite/plan-verification.cn.md（实施计划+2026-10 快照；只摘规定性句子）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| PV1 | §4.1 Z3 为可选构建依赖，开关 `CAMEL_Z3_VERIFY` 默认 OFF，不进运行时 | 与规定不同（页首自述"没有做"） | `grep CAMEL_Z3_VERIFY` 在 `cmake/`、根 `CMakeLists.txt` 无命中；`scripts/rule-proofs.mjs:93-97` 找外部 `z3` | 取用方式改为外部可执行 | 否 | — |
| PV2 | §4.2 缺求解器须如实降级：配置期一行、编译期无符号、运行期每条 `sampled` 且回显开关 | 部分 | 脚本侧 `SKIPPED` 横幅 ✓；"每条 `sampled`+`solver unavailable`" 在 `check`（采样）侧天然成立；无编译期开关故无对应项 | — | 否 | — |
| PV3 | §4.2 求解器返回 `unknown`/超时→`sampled`+原因，不许当 `proved` | 已实现（脚本级） | `rule-proofs.mjs:1291`（`CAMEL_Z3_TIMEOUT_MS`，默认 40000）；inventory 记 `unknown` 6 条 | — | 否 | — |
| PV4 | §3/§5 张量规则标 `sampled`+out of coverage；f16/bf16 留位但可晚做 | 部分 | `verify/translate.cpp` 只译整数标量；浮点由脚本侧 SMT 译；f16/bf16 无规则用 | 同 V12 | 否 | — |
| PV5 | §1.9 "`check` 的输入覆盖 `rules.cml` 每一条规则（69/69 → 今 37/37）" | 已实现 | `test/cases/modules/rules/check_every_rule.cml` | — | 否 | — |
| PV6 | §4.3 快速层不依赖求解器；求解器计划走可选 job + `tier="milestone"` | 部分 | 证明已放进发布闸门静态项（`release-gate.mjs:162`），不是 milestone；快速层未含证明 | 与计划不同但更强 | 否 | — |
| PV7 | §6 作者问题 4：`refuted` 的规则怎样退出标准库 | 仍未决 | 页内自认无自动化入/出库流程；`release-gate` 只让闸门红 | — | — | — |

---

## 六、program-transforms/README.cn.md

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| T1 | §2 三个类型函数 `ParamsOf/WithOf/ResultOf`，包展开 `..`，`when ..pred::<A>()`；`zip` 声明替代 C++ 签名 | 已实现 | `src/stdlib/types.cml:113-151`；`Pullback/Vjp/Gradient/Jvp/Transpose` 在 `:181,225,248,262,291`；`prelude.cml:1311-1312` `zip::<...A>(…) when ...is_array::<A>()` | `Tangent<T>` 等按类型逐个定（`types.cml:166`）已有 | CC §5.2 | — |
| T2 | §3 规则集是显式交给变换的编译期值（含 `Lift`），**不按模块路径认定，不在导入时挂到算子记录上** | 与规定相反（有两套） | 内核硬编码三族模块名：`kernel/core/forward.cpp:165-167`（`"rulesets.jvp"/"rulesets.transpose"/"rulesets.vmap"`）；规则在导入模块时按族归档 `compile/src/gir/program.cpp:1137`、`kernel/core/rule_index.cpp:97-129`；`vjp.cml` 靠 `import rulesets.jvp/transpose` 带入规则（头注自述：去掉 import 则 pullback 报缺规则）。另一套是 `rewrite` 的 `Rule[]` 值（`rules.cml`）。两套规则体系：Rule 值（rewrite 引擎）与 rulesets 族（transforms） | 规定要"显式交值"，实现按模块名认族 | CC §5.2 "A domain library supplies local operator rules"（泛述，未陈述交付方式） | `kernel/core/forward.cpp`、`rule_index.*`、`program.cpp`、`transforms/` 约 8 文件 |
| T3 | §3 规则的键是"左边运算符+元数"；同键两条规则编译错误 | 已实现 | `rule_index.cpp:97-129`、`program.cpp:1137-1141`（`SemanticDiag::DuplicateRuleForOperator`，`kernel/diagnostics/examples.tsv:97`）；用例 `test/cases/compile/rulesets/rulesets.err_duplicate_head.cml` | — | 否 | — |
| T4 | §3 用户函数既有 `#jvp` 标签又有规则集头规则时以标签为准；`#vjp(rule)` 由库读 | 部分（未核优先级） | `transforms/jvp.cpp:2267` 读 `ruleGraphs()`；`first_with_as_param_operator.cpp:322`；引擎侧 `autodiff/rules.cpp`（42 行）读 `#vjp`；库侧 `#vjp` 读者 `route5…census.cn.md` §3.8 称无 | 库路线是否读 `#vjp(rule)` 未核 | 否 | — |
| T4b | §3 缺规则必须拒绝：在原语处报编译期诊断，点名原语与缺的规则种类 | 部分 | 文本为运行时错误（`RuntimeFault`），README 自述载体如此：`transforms/jvp_operator.cpp:253`（"jvp has no forward rule for `{}`"）、`split_operator.cpp:145-152`、`transpose_operator.cpp`（"transpose has no transpose for this function"）；引擎侧另有注册诊断 `SemanticDiag::NotDifferentiable`（`autodiff/operators.cpp`）——两条路给不同文本 | 两套拒绝文本；非编译期通道 | CC §5.2 "reports an error at that operator" ✓ | — |
| T5 | §4.1 `reinterp::<F,H>`：任意规则集 H 带 `Lift<T>`；调用/分支/循环/尾递归/效应处理；前向求导=`reinterp<jvp>` | 部分（无通用 `reinterp`） | 见 A4；前向求导是专用算子 `jvp`（`jvp.cpp` 5363 行）。其中：调用递归 ✓、分支 ✓、循环逐轮累积 ✓（`test/plans/feat/transforms/loop_gradient.plan.toml` 13 条无 known_fail，含"状态不可交换"判别用例）、尾递归→`while`（`transforms/tail_loop.cpp` 347 行）、非尾递归按名拒绝（`split_recursion.cpp:187`）、效应照抄 | `Reinterp<F,H>`/`is_rule_set`/`Lift` 类型函数不存在（`transforms/module.cpp:7-10`）；`H` 不是值 | CC §5.2、EC rewriting.tex:84-86 | `transforms/` + 类型系统约 10 文件 |
| T6 | §4.2 `split`：残差由图决定、不在类型里；循环逐轮残差作为收集输出；分支残差是和类型；调用嵌套 | 已实现（签名文件仍有 stand-in） | `transforms/split.cpp`（3946 行）、`split_loop_cut.cpp`（2048）；`transforms/signatures/transforms.cml:70` 的 `split` 声明仍是 `(v: float, d: float)` 的 float 替身，`Split<F>` 类型无（`types.cml` 无 `Split`）；`test/plans/feat/transforms/split.plan.toml` 23 条 0 known_fail | `Split<F>` 类型未声明（`vjp.cml` 靠宏直接用） | CC §5.2 | — |
| T7 | §4.3 `transpose`：声明即契约，形状"一个实参、每参数一份余切"；缺 `#transpose` 规则则拒绝；循环倒走、分支同条件 | 已实现 | `transforms/transpose/signature.cpp`（`transposeSignature`）、`transpose/walk.cpp`（6024 行）；`types.cml:291` | — | CC §5.2 | — |
| T8 | §4.4 求导是库：`vjp=transpose(split(jvp(f)))`；`grad`、`with_grad`、`has_aux` 写在其上 | 已实现 | `src/stdlib/vjp.cml:130-136,198-205,218,240` | — | CC §5.2 `vjp(f)=transpose(split(jvp(f)))` ✓ | — |
| T9 | §4.4/§5/§6 步 5："自动微分全部计划转到新路线，全过后删除 `pullback.cpp`，不留兼容层"（求导只剩一套） | **有两套** | 引擎仍在：`src/stdlib/autodiff/pullback.cpp` 5791 行，`autodiff/operators.cpp:216-221` 注册 `autodiff:grad/grad_aux/with_grad/with_grad_aux`；谁走旧路（本树实数）：`from autodiff` 在 `test/` 408 文件、`showcase/` 20、`benchmarks/` 39、`examples/` 2、`docs/` 9、`src/` 1（`vjp.cml` 注释）；走库 `from vjp`：`test/` 239、`benchmarks/` 14、`showcase/` 13、`examples/` 5。`node scripts/vjp-parity.mjs` 输出：236 律/104 键，引擎 136 注册/119 键，两边都答 63，**仅正向 23**，库有引擎无 14（其中 7 键为新增待登记 `[NEW]`），引擎有库无 17 | 引擎未删；表对齐未完（23 键只有前向规则无反向；17 键引擎独有） | CC 05-evaluation.tex:83 自述"N1…its gradient uses a C++ engine"（承认）；CC §5.2 把 `vjp` 说成库（对库侧成立） | `src/stdlib/autodiff/`（9 文件 6.3k 行）+ 注册散在 `tensor/ops/`、`nn/`、`math/`、`std/builtin/operators/derivative.cpp` 共 10 文件；约 520 个测试/示例文件改入口；不动后端 |
| T10 | §5 三算子"先 C++ 对，再写成 Camel；C++ 版保留作对照"；步 6 Camel 参考实现 `#impl` 挂载 | 未实现（步 6） | `grep` 无 Camel 版 `split/transpose/jvp`；`transforms/` 全 C++ | — | 否 | — |
| T11 | §6 步 7：ONNX 导出改写为规则集上的 `reinterp` | 未实现 | `onnx/exporter.cpp` 6471 行 + `lowering.cpp`；无 reinterp 调用 | — | CC §5.2 只称"native ONNX export module"（相符，未称 reinterp） | `src/stdlib/onnx/` 约 15 文件 |
| T12 | §4.1 "批处理=`reinterp` 一族" / `vmap` 覆盖调用、分支、循环 | 部分（点名拒绝） | `transforms/signatures/transforms.cml:112-115`："a call, a branch or a loop in the body is refused…the elementwise tier batches straight-line bodies"；常量无律：`vmap.cpp#liftConstant`→"vmap has no rule for a constant"（`compositions.plan.toml:70`） | vmap 只做直线体 | CC §5.2"Batching is reinterp with batching rules…" | `transforms/vmap*.cpp` 2 文件 |
| T13 | §4.1 效应只正向执行、照抄三样（算子+输入、发布资源、`sync` 链） | 已实现（未逐行核） | 用例 `test/plans/feat/transforms/split.plan.toml`、`autodiff` 效应用例；`jvp.cpp` 效应段 | — | CC §5.2 "Effects remain in the forward half…" | — |
| T14 | §7 待定三项（线性实参怎么标；元层读图写法；规则集 H 的类型与 `Lift` 声明） | 仍未决 | 见 §十 | — | — | — |

---

## 七、program-transforms/nested-transforms.cn.md（设计稿）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| N1 | §2.1 `grad(f)` 求值时做完变换，交出只调已知图的函数；`split` 在 `grad` 体里调用一次，不每次调用重做 | 已实现 | `vjp.cml:130-136`（`let forward = split(jvp(f))` 在 `return func` 外）、`:198-205`、`:218-225` | — | 否 | — |
| N2 | §2.2 变换递归进闭包捕获的函数；`grad(grad(f))`、Hessian、`jvp(vjp(f))`、元学习、`vmap(grad(f))` 各一条用例，四后端一致 | 未实现（库路线） | `test/plans/feat/transforms/nested.plan.toml` 10 条中 7 条 `known_fail`（nvm），原因"`transforms: transpose has no transpose for this function`，cause `the callee's transpose was built, but the parameter at position 3 reads a value this call does not carry`"（`:34`）与"`jvp has no forward transform for this function`（`jvp_operator.cpp:188`）"（`:70`）；`compositions.plan.toml` 10 条 7 条 `known_fail`（`:171-207`，nvm/fvm/jit/prl）；引擎的 `grad` 能做二阶（`second_order*.cml`） | 二阶以上只有引擎能做 | **EC rewriting.tex、scope.tex:32 承认不处理函数值调用；EC motivation.tex:172 有 NESTED-GRAD 占位**；CC 03/06 提及嵌套（`03-design.tex`/`06-related.tex` 各一处）——未称库已实现 | `transforms/jvp.cpp`、`transpose/walk.cpp` |
| N3 | §2.3 规则互相覆盖：`transpose.cml` 能产出的每个算子在 `jvp.cml` 里都有规则，写成自动检查 | 未核 | 未见该自动检查；`vjp-parity` 报 23 个键只有前向规则（反向缺），反方向覆盖检查未见 | — | 否 | `scripts/` + 测试 |
| N4 | §2.4 外层 `jvp` 穿过 `transpose(lin)`：提升转置出的闭包（代码已知，捕获连同切向） | 未实现 | 同 N2 的 `known_fail`：`compositions.jvp_vjp_f` 仍红（`compositions.plan.toml:93-95` 原因文字） | — | 否 | `transforms/jvp.cpp` |
| N5 | §3 不混淆扰动：`d/dx (x * d/dy(x+y)|y=1)|x=1 = 1` | 未实现（库路线） | `nested.plan.toml:110` 该判据用例在 known_fail 之列（`nested.plan.toml` 7 条红） | — | 否 | — |
| N6 | §5"两套求导收成一套；旧形状删除，不计兼容" | 有两套 | 同 T9 | — | — | — |
| N7 | 附录 A.2 运行时分派；A.3 不透明/块算子须声明规则否则拒绝 | A.2 暂不做（决定）；A.3 拒绝 部分 | A.3：缺规则拒绝（T4b）；A.2 页内"附录 A.2 暂不做"（负责人 2026-11-18） | — | — | — |

---

## 八、program-transforms/m6-combination-numbers.cn.md（准备件：数据记录，仅摘规定性句子）

| # | 规定/断言 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| M1 | §2 三组组合期望值：`grad(vmap f)`=`vmap(grad f)`（逐位相等）、`jvp(vjp f)`、`g` 的三组、`grad(vjp(g))` 全 0 | 未实现（库路线红） | `compositions.plan.toml`：`:37-39` 引擎 `grad(vmap)` known_fail（`pullback.cpp:4130` 拒绝）；`:68-70` `vmap(grad f)` known_fail（`vmap has no rule for a constant`）；`:93-95` `jvp(vjp f)` known_fail；7/10 条红 | 三组组合在两条路上都未全绿 | 否 | — |
| M2 | §3 有限差分判据 `|FD−解析|≤1e-9`，`h=1e-5` | 数据记录，无规定 | — | — | — | — |
| M3 | §4.1 "`remat` 的残差数读不到：今天没有计数" | 数据记录（过时可能） | 未核今天是否有残差计数；`transforms/remat_operator.cpp` 218 行存在 | — | — | — |
| M4 | §5 "三组期望值不依赖实现细节；实现若要换约定，先改这一页的数" | 流程规定，无代码 | — | — | — | — |

---

## 九、program-transforms/route5-one-derivative-census.cn.md 与 vjp-parity-baseline.cn.md（census：以实测数据记录为主）

两页是读数（2026-11-25 与 11-14），规定性句子很少；今天的读数以本树 `node scripts/vjp-parity.mjs` 为准（见 T9）。

| # | 规定/断言 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| C1 | census §4 路线五七步：步 1/1b/2 已做；步 3（15 条引擎独有律补 `jvp_*/*_t`）为硬前置；步 4（`#vjp(rule)` 读者）；步 5（127 个只走引擎入口的用例迁库）；步 6（库补 `has_aux` 通用声明、`with_grad` 库拼法、二阶）；步 7 删 `autodiff/` | 部分 | 步 1/1b：`src/stdlib/autodiff.cml` 61 行不再声明名字，`laws.cml` 158 行，`grep "from autodiff" src` 仅 `vjp.cml` 注释一处；步 3：今天引擎有库无 17 键中仍含 `idx_take`、`slice_sub`、`softmax_cross_entropy_labels`（`vjp-parity --tables`），其余 15 键（nn/math）已大半补齐（`conv2d`、`erf`、`pow` 不再出现在差表）；步 6：`with_grad`、`has_aux` 已在 `vjp.cml:218,240`；二阶仍红（N2）；步 5/7 未做 | 步 3 尾巴、步 4 未核、步 5 未做、步 7 未做 | 否 | 见 T9 |
| C2 | census §3 接口差 11 条（名字位数、返回形状、`has_aux` 位置、结果类型名、`vjp` 同名两义、微分对象、诊断文本、自定义律读者、二阶、运行时 vs 宏时、类型层名字） | 部分已收敛 | 第 1/2/3 条库已补（`with_grad`/`has_aux` 存在）；第 4 条已合并 `Gradient<F>`（`types.cml:225`）；第 7、8、9 条仍成立（T4b、T4、N2） | — | — | — |
| C3 | census §6 "窗口：一条律只钉一个窗口；匹配是否应当比较 `with` 待语义面定" | 仍未决 | 页内"这一条是待解释的记录，不是结论" | — | — | — |
| C4 | baseline §1 判据"一个键两边都答，或差在清单里有一行写着主人和理由，两者都没有就是欠账（exit 1）；`stale>0` 是硬判据" | 已实现 | 本机实跑：`PASS … 0 new, stale=0`（`scripts/vjp-parity.mjs`，`scripts/vjp-parity-exemptions.tsv`） | — | 否 | — |
| C5 | baseline §3 "B/C/D/E 四组永不搬运" | 已实现（分类逻辑） | `--tables` 单列"covered by the no-tangent step 10""handled by the transform before it looks a law up 2" | — | — | — |
| C6 | baseline/census 的数字（103 律/54 键…、58 键两边答…、517 条用例、57/58 红） | 数据记录，已过时 | 今天 236 律/104 键/63 两边答（见 T9） | 文档数字过时 | — | 文档更新 |

---

## 十、incremental/README.cn.md（方向已定，暂不施工）

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| IN1 | §2 增量计算是遍 `std::incremental`，用户主动用，不默认开 | 未实现 | `grep -iw incremental src` 仅命中 `lang-server/server.h` 的无关注释 | 页首"暂不施工" | 否 | — |
| IN2 | §2 语法不变语义不变；输入随时间变化用流 `T..`；剖析报告复用/重算 | 未实现 | 同上 | — | 否 | — |
| IN3 | §4 挑存档点、改写成"输入同则用上次结果"的分支、帧上两槽位、提前截断 | 未实现 | 同上 | — | 否（EC `supplement` 的 `cost-incremental` 是 commit 增量校验，另一件事） | 新遍 + 驻留执行，约 3 目录；动执行后端（帧槽位） |
| IN4 | §5 三阶段（单进程→集合级→磁盘缓存） | 未实现 | 同上 | — | — | — |

---

## 十一、defunctionalization/README.cn.md

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| D1 | §1 每个函数类型一个 `enum`，被取作值的函数是变体，数据=环境；构造=装标签，图上不增节点种类；标签在类型里 | 已实现 | `std/cxx/opt/defun/defunctionalize.cpp:4-60`（头注逐条）；`test/plans/feat/opt/defun.plan.toml` 23 条；"族=参数与结果相同、忽略效应修饰"（同文件 `:40-46`） | — | 否 | — |
| D2 | §1 闭包只在函数值离开程序边界处留下；程序内函数值都是该 `enum` 的值 | 部分（点名拒绝） | 拒绝的类别（`defunctionalize.cpp:30-48`）：① 值被非调用节点读（高阶算子 `map`/`zip`）；② 函数同时被直接调用；③ 等待别的东西的被调者、被调者非值非形参、传给另一函数类型的形参、入口参数类型、含另一族的类型；④ 无值的类型。用例 `defun.plan.toml:133-145`：1 条 `refused=1`、`closures===1` 闭包留下；另一类：一个提交会破坏不变式时整次放弃（头注自认缺陷：直接调用遇到有效应节点上的顺序边，`test/cases/modules/autodiff` 有 2 例） | 闭包可残留；有缺陷承认 | 否（CC 03-design.tex:21 说"Closures…share its graph and differ in their captured values"，是语言层表述，与此无冲突） | `defunctionalize.cpp` 1 文件（2051 行） |
| D3 | §2 调用三步（取标签、`match`、每臂直接调用，环境为尾部参数）；标签编译期已知 `match` 折叠，内联展平 | 已实现 | 头注 `:18-25`；固定步在 `std::opt` 前运行（`kernel/execute/pass.cpp:2519-2533`、`:2531`） | — | 否 | — |
| D4 | §2 一条调用点能到达的变体从类型得出，不靠猜 | 已实现 | 头注"A *family* is one value's type"（`:40-46`）；`defun.plan.toml:208-216` | — | 否 | — |
| D5 | §3 求导磁带里没有闭包：回传记录是"标签+残差"，反向按标签分派 | 未核 | 库路线 `lin` 是捕获残差的闭包（`vjp.cml:130-136` `transpose(lin)`）；去函数化后是否全部变 `enum` 未核（`program-transforms/README` §1 旧读数"7 个闭包"未复测） | 未实测残留闭包数 | 否 | — |
| D6 | §4.1 先定变体集合再编码；§4.2 整程序换类型；§4.3 换节点且不改变哪些效应执行；§4.4 标签做法不复制、是流水线固定一步 | 部分 | 类型替换与节点重写同一次提交（头注 `:62-77`）；固定步 ✓（`pass.cpp:2531`）；效应保持：头注自认两类程序会整体放弃（D2） | 效应保持有已知缺口 | 否 | — |
| D7 | GNO §4"去函数化的分析部分写成 Camel 函数作用在图上" | 未实现 | defun 全 C++（2051 行） | 见 A3 | 否 | 同 A3 |

---

## 汇总计数（按行数；口径：已实现/部分/未实现/相反/有两套/数据记录·未核·待定；两栏兼记的行如 A1、T2 在两栏各计一次）

| 文档 | 行数 | 已实现 | 部分 | 未实现 | 相反 | 有两套 | 数据记录/未核/待定 |
|---|---|---|---|---|---|---|---|
| graph-native-optimizer（A） | 21 | 2 | 13 | 4 | 1 (A1) | 2 (A1,A18) | 0 |
| rewrite/README（R） | 27 | 11 | 8 | 6 | 0 | 0 | 2 (R7 未核；R13 与规定有出入) |
| rewrite/v2（V） | 21 | 4 | 11 | 6 | 0 | 0 | 0 |
| rule-inventory（I） | 6 | 4 | 0 | 0 | 0 | 0 | 2 (I2 过时、I5 未核) |
| plan-verification（PV） | 7 | 2 | 3 | 0 | 1 (PV1 与规定不同) | 0 | 1 (PV7 未决) |
| program-transforms/README（T） | 15 | 6 | 4 | 2 | 1 (T2) | 2 (T2,T9) | 1 (T14 待定) |
| nested-transforms（N） | 7 | 1 | 1 (N7) | 3 | 0 | 1 (N6) | 1 (N3 未核) |
| m6 / census / baseline（M、C） | 10 | 2 (C4,C5) | 2 (C1,C2) | 1 (M1) | 0 | 0 | 5 (M2,M3,M4,C3,C6) |
| incremental（IN） | 4 | 0 | 0 | 4 | 0 | 0 | 0 |
| defunctionalization（D） | 7 | 3 | 2 | 1 (D7) | 0 | 0 | 1 (D5 未核) |
| **合计** | 125 | 35 | 46 | 27 | 3 | 5 | 13 |

## 最要紧的差距（带证据）

1. 求导两套并存：`src/stdlib/autodiff/pullback.cpp` 5791 行仍在、`autodiff/operators.cpp:216-221` 仍注册 `autodiff:grad/with_grad`；`from autodiff` 在 `test/` 408 文件、`benchmarks/` 39、`showcase/` 20；`vjp-parity` 今天 23 键只有前向规则、引擎独有 17 键；库的二阶（`grad(grad f)`）在 `nested.plan.toml`、`compositions.plan.toml` 各 7/10 条 `known_fail`，只有引擎能做二阶。
2. `reinterp` 不是通用算子：`src/stdlib/transforms/module.cpp:7-22` 自述 `Reinterp`/`is_rule_set` 不存在，`transforms::reinterp` 只是占位；`jvp`/`vmap` 是 C++ 专用算子（`jvp.cpp` 5363 行）；vmap 只做直线体（`transforms/signatures/transforms.cml:112-115`）。**CC §5.2 写 `jvp(f)=reinterp<jvp>(f)` 与"batching is reinterp"——论文陈述了、实现不符。**
3. `std::opt` 仍是 C++ 流水线：`std.cml:210` 无体、`std/cxx/opt/opt/opt.cpp:41-57`、`generic.cpp` 约 2140-2225；Camel 的 `opt::optimize`（`opt.cml:725-727`）只是五步一轮，无 specialize/devirtualize/defun。**CC §5.1 首段"`std::opt` is a Lang library. It specializes functions…"——陈述了、实现不符。** 且 `std::opt` 无 `rules` 参数（`std.cml:190-210`）。
4. 规则语言的表达力缺口集中在 `kernel/runtime/rules.cpp`：模式只允许"算子/常量/形参"的树（`:51-60,101-106,142-144,156-157`），所以 v2 的算子变量、多根模式、调用/绑定模式、区域模式、右边调函数、`#fused{}` 块标签、访问锚点全部未实现（`rules.cml:322-327` 自述）。**EC rewriting.tex:67-76 写规则两侧可带访问、有锚点——论文陈述了、实现拒绝。**
5. `fact` 的 `meet/widen/narrow` 只存不用（`rewrite/fact.cpp:405-412,124-130,658-660`；循环回路返回 `initial`），饱和中多写法事实合并无调用方（`writings.h:655-666` `classFact`）；§5.1 程序级事实（0-CFA `targets`）整块未做；去虚化仍在 C++。
6. 规则集按模块名认族而非显式交值：`kernel/core/forward.cpp:165-167` 写死 `rulesets.jvp/transpose/vmap`，与 README §3"不按模块路径认定，不在导入时挂到算子记录"相反。
7. 增量计算（`std::incremental`）整块未实现（页首自述暂不施工）；SMT 证明靠仓库外 z3 与脚本，f16/bf16 未覆盖，本机无 z3 故 31/0/6 读数未核。

## 仍未决的规定（文中标"待定/建议/未决"，不计入差距）

- graph-native-optimizer：§4.1 解释器版前向求导"小样"的排期（负责人定）；§5 三项语言扩展（程序级事实、由值生成类型、显式代价模型）"逐项拿给负责人定"；§5.1"集合型事实与用户事实跨调用"两步"数字出来再定"；§5.1 精度 1-CFA 是否需要"以实测为准"；§3 内核边界"逐个讨论"；"建议的先后"五项；§8 五条研究问题。
- rewrite/v2：§8.8.2 介于 `simplify` 与 `saturate` 之间的 aegraph 一档"待评估"；§8.9 抽取时一并决定放置"待评估"；§8.10 许可名 `refine_accuracy` "可推翻"。
- rewrite/plan-verification：§6 作者问题 1-4（许可到前提的三种读法；判定落在哪个面上；`approx_math` 的前提；`refuted` 规则怎样退出标准库）。
- program-transforms/README：§7 待定三项（转置规则里线性实参怎么标、元层读图的写法、规则集 H 作为值的类型与 `Lift` 声明）；§5"C++ 版何时删除另行决定"。
- nested-transforms：§6 要负责人定的三项（2.1-2.3 排期；附录 A.2 运行时分派做不做；两套求导收成一套的时间）。
- census：§6 窗口与 `with` 实参的匹配语义"要由语义面定"；步 2 后半 `ValueAndGradient*` 家族归谁"仍未决定"。
- incremental：整页为方向稿，实现细节（存档点策略、两槽位）为设想，未决。
