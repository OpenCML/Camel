# 事实：从图推出的东西放在哪里

回答：图上推出来的东西（效应与资源、故障、可自由安排、形状、执行计划）存在哪里、怎样失效、怎样登记；标签与节点属性在事实层的位置。读者是写遍与分析的人、改事实框架的人、要往节点上挂标签或属性的库作者。图版本与提交见 [graph-store.cn.md](graph-store.cn.md)，执行计划缓存的计算见 [exec-relation.cn.md](exec-relation.cn.md)。

## 1. 职责

读者各算各的、各留各的缓存，缓存会在边角上不一致，也没人知道何时作废。所以派生数据只放事实存储一处，执行计划也是一种事实；图的版本里不写派生数据。

四类判定在事实层只得出一次，节点级与图级是同一规则在两个粒度上的结果：

- 效应与资源：算子记录声明的访问并上函数实参类型里的效应，沿调用求并；
- 可能出故障：记录的 `panic`；转换按两端类型（`runtime::castMayFault`）；区域与被调里不在 `try` 内的可能故障节点；
- 可自由安排（`core.arrangeable`）：纯、无外部效应、不出故障、已知会终止，外加"本值内不读写同一资源"（第五项按足迹判：节点自己的读与这个值里每个写者写到同一资源才受限），五项合取；
- 占不占同步链位：带效应、可能出故障，或是块里点名的值。

建图器、提交、遍、打印器、`tiles`、规则引擎与后端一律经事实框架查，不自己走图，也不自己再组合判定原子。起点只有算子记录（[operators.cn.md](operators.cn.md)）。

## 2. 边界与接口

- 框架 `src/kernel/facts/include/camel/facts/facts.h`（`KindInfo`、`registerKind`、`Store`、`Anchor`、`Reads`、`GraphAccess`）；内核种类 `src/kernel/facts/include/camel/facts/core_kinds.h`；可自由安排 `src/kernel/facts/include/camel/facts/arrangeable.h`。
- 存储每个上下文一个：`src/kernel/include/camel/core/context/context.h#Context::factsStore`。入口：`obtainValue`、`getValue`、`probe`（`Absent`、`Valid`、`Revalidated`、`Stale`）、`putValue`、`invalidate`、`verify`。
- 执行计划：读者问 `src/kernel/include/camel/runtime/exec_plan.h#execPlanOf`；种类编号由 `std::exec` 经 `src/kernel/include/camel/runtime/exec_plan_store.h#setExecPlanKind` 交给内核。
- 事实层读图经 `GraphAccess` 与视图，读算子记录经 `OperatorTable`；不调遍、不调后端。
- 草稿的 `GraphAccess`：建图器开建时开一个不持久的事实存储（`Builder::openDraftFacts`，`src/compile/src/gir/effect_analysis.cpp`），每张草稿在构造函数里由 `holdGraph` 告知它（`src/compile/src/gir/draft_graph_builder.cpp`），`storeHolding` 先认这个存储；其 `callee` 与 `functionTarget` 由 `DraftOwners::find` 与 `funcTarget` 在一处解析（`src/compile/include/camel/compile/gir/draft_graph_builder.h`），`bodyAbsent` 经 `ProgramState::draftBodyReady` 答体未建好（顶层函数看 `BuildState::Built`，其余看 `bodyStates_`，无条目算就绪）；未建好的被调仍返目标图，闭包记修订号，建完重算；`runtime::Program` 上没有钩子，也没有字段。没有被 `holdGraph` 告知的草稿（规则侧等）仍由 `storeHolding` 从草稿自身经 `draftGraphsFor` 建存储：视图、身份与修订号来自草稿；发布图与草稿共用同一算法与同一存储。
- 检查期间的事实：提交、变换图组的编码与编译器的检查读的事实，其名字解析走被检查的那个程序（`programOfRuntimeGraphForFacts` 先问 `GCGraphManager::programForFacts`；`ScopedFactsProgram`，`src/kernel/include/camel/core/context/context_runtime_facts.h`，`src/kernel/runtime/program.cpp`），按它持有的图回答，不按被它换掉的已发布版本回答。该解析只在检查的作用域内可见：失败或中止随作用域撤回，不发布、不改全局可见性，也不给 `runtime::Program` 加钩子或字段。编码器在建表前的一致性检查问过一次（直接调用按名字的绑定还没有表），表与函数值就位后再问一次（`src/compile/src/gir/graph_encode.cpp#reaskOrderReadings`）：操作数形状随体生成，表后 `nodeTakesNoOrder` 会把以其操作数为类型的节点跳过，所以重问的是事实 `nodeIsFreelyArrangeable`，且按运行时节点编号问每个活节点；表后的答案覆盖表前的，打印、统计与建图读同一份。
- 记录里的 `freelyArranged` 写与验都问 `facts::graphIsFreelyArranged`（`src/kernel/facts/chain_place.cpp`），解析器与链位同一（未建好的被调答 null，即占链位）；体未建好或为命中占位时答不自由（`ProgramState::draftBodyReady` 与 `runtime::graphIsCachedPlaceholder`，经 `Builder::draftBodyAbsent`；`Builder::calleeIsFreelyArranged`，`src/compile/src/gir/effect_analysis.cpp`）：命中无体的部分按保守答，待记录把被调事实写进存储后，命中与现编同图同边。
- 记录答得上的事实（事实层机械，记录由单元缓存写）：`GraphAccess::recordedFacts`（`camel/facts/facts.h`）由持有记录的所有者供给，回 `RecordedGraphFacts`（效应四项、`freelyArranged`、被调体的 `Arrangeable`）。命中占位（`bodyAbsent`）且有记录时：效应走 `EffectWalkT::of` 的记录四项（`RecordedEffectTerms`，`src/kernel/runtime/effect_walk_detail.h`）；`core.arrangeable` 在被调体上直接用记录的 `Arrangeable`，再照旧加调用点的声明项与第五项（`src/kernel/facts/facts.cpp` ArrangeWalk Func 分支）；链位由调用者把记录的 `freelyArranged` 作 `facts::RecordedFreeOf` 传入（`src/kernel/facts/include/camel/facts/chain_place.h`，`recordedFree`）。写侧 `facts::calleeArrangeable(const graph::Graph &body)` 算的就是 `ArrangeWalk::calleeTerms` 那一份（种类 `core.calleeArrangeable`）：与读侧同一函数、同一答案，不另立规则。无记录一律旧保守答案：效应 `unknownSummary`、可安排 `Arrangeable{}`、链位占链；记录不覆盖存储持有的体；`GraphAccess::recordedFacts` 的供给（`Builder::recordedGraphFactsOf`）归单元缓存的供给那一步。
- 守卫：`scripts/check-effect-facts.mjs`（同一语句组合两项以上判定原子又不在事实层与算子定义内即违例）；`scripts/check-arrangeable.mjs` 汇总 `core.arrangeable` 的答案。

## 3. 不变式

1. 派生数据只在事实存储里，不进图版本对象；判据是计算经视图走、且说得出自己读了什么。
2. 每个判定一份规则；要合取就问合取。（`check-effect-facts.mjs`）
3. 种类键 `属主.名字`，前缀只归属主；同键同版本同类型同类别重复登记得同一编号，其余不同登记被拒。
4. 同一（种类，锚点，印记）只算一次，其他线程等着复用。
5. 印记是读记录；其中一项变了才失效，图在别处变了不动它。
6. 图结束时通知存储（`forgetGraph`），"图没了"与"以它为键的项没了"是一件事；带图对象指针的值（执行计划）随之丢弃，不迁移。
7. 草稿事实存在会话自己的存储里，随会话丢掉。
8. 事实槽（`src/kernel/include/camel/runtime/fact_slots.h`）只是存储的读缓存，不承载身份、不独立失效。
9. 核心不落盘事实的值；跨进程只用内容散列（第 6 节）。

## 4. 关键数据结构

**种类**：键、版本、值类型、类别、范围、依赖方式、钩子。`compute` 同时是校验器（`verify` 重算比较）；`merge` 使它成为"分析"而非缓存；穿过调用传播的种类另给 `join`、`meet`、`top`（可选 `widen`、`narrow`，与 `merge` 不并存）；`print`、成对的 `encode`/`decode`、`anchorsIn`。

**类别**：`Content`（图的内容本身，每次从视图读，不存）、`Derived`（带印记存着）、`Target`（依赖目标，存在进程里，后端另有编译缓存）。**范围**：`Node`、`Graph`、`CrossNode`、`CrossGraph`；带 `program` 标志的种类在 `ProgramScope` 里解不动点。**锚点**：（图的值，节点），是图本身不是视图。

**读记录 `Reads`** 与失效方式 `Dependence`：

- `Reported`：按读过的节点、区域成员、名字与绑定、别的图、算子记录判断。节点版本由属主经 `GraphAccess` 给出；属主没给的读，以及标 `uncovered` 的读，按保守规则随图失效。节点没变而修订号变了得 `Revalidated`。名字读记下读它的图的身份：那张图换成同内容的新对象后，按身份线取存活的图重问名字，不拿已结束的对象去问。
- `Anchors`：锚点图或它能到达的图有任何变化即失效。图身份用版本线标签与修订号，不用地址（[graph-store.cn.md](graph-store.cn.md)）。
- `CallStructure`：另加调用结构散列与被读函数的摘要版本。
- 问过算子记录的事实，印记里含算子登记簿世代。

**`GraphAccess`**：属主建存储时交出怎样得到视图、标签、版本、节点版本、被调者、环境表与名字绑定、事实槽怎样写；存储不知道图有几种形态。

## 5. 登记的种类与执行计划

- 判定类：`core.effects`、`core.nodeEffects`、`core.regionEffects`、`core.operatorEffects`、`core.resources`、`core.arrangeable`。
- 形状类：`core.shape`、`core.constant`、`core.permissions`、`core.instance`、`core.range`、`core.loopDomain`、`core.controlRegions`、`core.reorder`、`core.portNeedsWholeSequence`。
- 程序级：`core.targets`、`core.calls`、`core.sequenceUse`。
- 模块登记：`std.execPlan`（`src/stdlib/std/exec/exec_plan.cpp`）、`tiles.` 开头的目标类、`user.fact.<键>`（`src/stdlib/rewrite/fact.cpp`）。
- 使用索引、调用者、规范顺序与规范编号（`src/kernel/runtime/canonical.cpp`，见 [passes-rewrite.cn.md](passes-rewrite.cn.md)）同属事实，同一套印记。

"是不是语句"有两个答案不合并：占不占链位（`graph::is_chain_statement`），与是不是程序的语句（`camel::facts::nodeIsStatement`：写了什么、从外面看得见、或读了被写的资源；故障与可能不终止不算）。

**执行计划 `std.execPlan`**：范围是图，只对冻结图有，有多种写法的图没有计划（问它是错误）。内容是活节点执行序、各臂与循环入口、直接调用与实参槽位、算子实现、帧布局与存储复用、尾位置调用。它是后端之间的代码复用，不是后端必须遵循的中间层；语义只由图定义，不一致以图为准（原则 2.3）。字节码、JIT 中间表示、并行调度结构是后端从图算出的派生物，不进计划。计划是整体不可变的值。

## 6. 标签与节点属性

标签是语言给库的口子（原则 9.2）：语言不给含义，含义由声明它的库与读它的遍定义。核心只管：标签名与能写在哪（登记）；事实放在哪、重写时怎样保持、节点合并怎样处置（节点属性）。

**登记**（`src/kernel/include/camel/core/tags.h`，`src/kernel/runtime/tags.cpp`）：标签与函数、类型同命名空间，由 Camel 模块或 C++ 模块（`tag::declare`、`tag::declareNodeTag`）声明；记录含可写位置（`Func`、`Type`、`Field`、`Nodes`）、参数、`when` 条件、别名组、属性键、数值许可位、实参是名字还是值。在未列出的位置写标签由建图器报错，登记先于 `#` 的解析齐全。核心标签（`declareStandardTags`）含数值许可、`on`、`strict`、`independent`、`macro`、`impl`；数值许可由 `permissionsOf` 与 `effectivePermissions` 回答，`#strict` 的含义只有这一份实现。读标签事实的统一入口是 `factsOf`、`factsOfField`。`independent` 由编译器贴在图出口节点上随图保存（`markIndependentElements`）。

**节点属性**（`src/kernel/include/camel/core/node_attrs.h`，`src/kernel/core/node_attrs.cpp`）是图的内容，不是注释。键是库起的名字，名字是进程外的身份；值是被驻留的小值，节点的属性是被驻留的集合，条目按键名排序，没有属性的图不存储任何东西。库注册键时给两条规则（`KeySpec`）：`combine`（把值授予已有值的代码）与 `merge`（一个节点代表两个节点时保留哪个值或拒绝；拒绝则不合并）。核心不认识任何键。

每个消费者对每个属性只有三种态度 `Fate`：`Carried`、`Refused`（停下并点名）、`NotOnANode`。`fates()` 表对四个消费者（解释器、转储、ONNX 导出、`tiles`）各写一行；`camel inspect --attrs`（`dumpFates`）对照已驻留的键，有 `UNCLASSIFIED ATTRIBUTE` 或两行不一致即非零退出。

标签与属性的不变式：

1. 标签只在声明的位置有效；
2. 复制节点的重写保持属性，合并按键的规则，被拒则不合并；
3. 存盘、哈希、缓存的内容里没有 `AttrKey`、`AttrValueId`、`AttrSetId`，只有名字；
4. 每个能写出的属性对每个消费者都有明确态度。

## 7. 跨进程

`src/kernel/include/camel/runtime/graph_hash.h#portableGraphHash` 是图连同其下一切的内容散列，各进程相同（不含标签、修订号、类型编号、地址），模块缓存与算子定义的键用它（[modules-units.cn.md](modules-units.cn.md)）。

## 8. 与相邻组件

[operators.cn.md](operators.cn.md)（记录是判定的起点）、[graph-store.cn.md](graph-store.cn.md)、[exec-relation.cn.md](exec-relation.cn.md)、[passes-rewrite.cn.md](passes-rewrite.cn.md)；规则出处 [../design-principles.cn.md](../design-principles.cn.md)（2.3、6.2、7.2）。
