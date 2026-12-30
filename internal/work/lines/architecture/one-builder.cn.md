# 一个单位一个建图器，两条编译路合一：施工方案

代码基线：`Camel-fsh-dev` 的 `7e080cdff1`。只读调研，没有编译、没有跑测试。
标记：**[读]**＝读代码或文档确认；**[推]**＝由读到的内容推断，动手前要验。
路径缩写：`gir/`＝`src/compile/src/gir/`，`ms`＝`src/compile/src/module_source.cpp`，`ud`＝`src/kernel/core/module/userdef.cpp`，`defs`＝`src/kernel/runtime/definitions.cpp`。

## 1. 两条路（实为三条）

函数没有改名：`UserDefinedModule::compileAsLibrary`（ud:214）、`compileAsProgram`（ud:268）。还有第三条 `resolveHostCall`（ud:296）。

### 1.1 逐步并排 [读]

- 重入
  - 库路：已 `Done` 直接真；`compiling_` 为假（ud:215-220）。
  - 程序路：`compiling_` 为 `Failed`（ud:271）；每次调用都重做。
- 前端（读源码、GCT、名字表、类型检查）：两路相同，`compileForLoad(GCT)`，经上下文建图器 `Builder::of`（ms:457、491），每模块一次。
- 用哪个建图器
  - 库路：上下文建图器及上下文导出表（program.cpp:300-308）。
  - 程序路：新建 `Builder`，自带 `ProgramExports`，压进 `programBuildSessions`（ms:155-165、256）。
- 声明
  - 库路：只声明本模块一次（ud:232-237）。
  - 程序路：把前奏＋导入闭包＋本模块**全部重新声明一遍**，并打 `buildingAProgramOfItsOwn_`（ms:180-255）。
- 入口检查
  - 库路：无。
  - 程序路：要求导出、非泛型单函数，或带 `expected` 的泛型（ms:553-596）。
- 建图
  - 库路：`buildLibrary`（ms:510 → program.cpp:2057）：`cacheReadEnabled_=false`，`buildUnits(callEntry=false)`。
  - 程序路：`buildLibraryEntry`（program.cpp:2070）：同样关缓存读，`buildUnits(callEntry=true)`，出口调用指定函数（builder.cpp:127-320）。
  - 二者进同一个 `buildUnits`（program.cpp:2926）：导入序 DFS → 逐单位 `buildFrom` → 链接捕获、`linkUnits` → 全局效应处理 → 清单 → 删导入模块的根子图。`freezeProgram` 只在 `callEntry` 时做。
- 模块状态
  - 库路：`setProgramGraph` 置 `Done`。
  - 程序路：`setProgramGraph` 直接返回（ud:250-263）。
- 编码
  - 库路：用到才编。定义图 `definitionGraph` → `encodeProgram(fresh)`（defs:740-753）。
  - 程序路：`reserveProgram` → `encodeProgram(fresh)` → `attachModuleTable` → pin（defs:440-455、650-665）→ `owningBuilderOf` → `encodeOwnProgramRoots` → `buildEnvTables`（ms:782-846）。
- 缓存：两路都不写；程序路也不读（`cacheAppliesToThisBuilder`，builder_cache.cpp:544）。库路 `cacheReadEnabled_=false`。

第三条（宿主调用）：新建一个建图器只做声明，在上面跑 `resolveHostEntry`（ms:619-700），定下实例类型后 `defs:630` 再走一遍 `compileAsProgram`。即一次新实例，导入闭包声明两次。[读]

对照第四个入口（入口程序）：`compile` → `buildProgram`（ms:503，program.cpp:1855）→ `encodeProgram(false)`：`pruneToTheProgram`、`unitGraphsToEncode`、`loadCachedUnitBodies`、`buildEnvTables`、`writeUnitsToCache`（ms:848-915）。

### 1.2 差别是有意还是遗留

- 程序路另开建图器、重声明整个闭包：**遗留**。units.cn.md §6（:124）原文："没有'程序'这一层……所以也没有'为另一个程序再编一遍这个模块'：命令行上写的模块的遍、用 Camel 写的遍、算子的定义图、宿主调用的 `export func`，都是已装载单位里的函数值。" §9（:143）："不存在服务于全程序的建图器，也不存在按程序分的导出表。" 代码注释给的理由（ms:200-236、context.h:755）是"每个程序一张导出表"，正是文档说不该存在的东西。
- 库路与程序路不读写缓存：**遗留**。cache.cn.md 只排除入口单位与读源码的工具（:55、:66）。internals/modules-units.cn.md:68 记的是现状。
- 出口调用哪个函数不同：**本质差别**，但它属于"拼程序"（units §6 第 5 步），不属于编单位。
- "从程序之外取函数值要先求它捕获的顶层值"：有意（:124）。"一个顶层值在一个进程里只求一次"现在不满足（每个工具程序各算一遍）[推]。

### 1.3 调用者 [读]

- `compileAsLibrary`：只有 `DefinitionStore::library`（defs:323），供算子定义图（defs:679 起；`stdlib/tiles/src/compiler.cpp:2867` 经 `definitionOf`）。
- `compileAsProgram`：
  - `DefinitionStore::libraryFunction`（defs:397），上游是 `registerCamelPass`（`src/kernel/execute/camel_pass.cpp:55`，入口 pass.cpp:1188）、pass.cpp:687、`camel_pass_applier.cpp:156`、Python 绑定。
  - `hostFunction`（defs:630）。
  - 测试：`test/passes/test/block_body.cpp:401`、`rule_two_programs.cpp:112`、`test/tools/unitcache/main.cpp:1959,1978`。

已出过实际缺陷：库程序重编号导致图创建记录对不上（`internal/work/lines/function-value/history.md:392`）。[读]

## 2. 建图器现状与差额

- **一个模块一个建图器**，不是一个单位一个：`builderFor(ModuleUnit&)`（program.cpp:239），`ModuleUnit` 按模块建键（builder.h `ProgramState::units_`，结构在 builder.h:6354 起）。建图器存在 `unitBuilders_`，活到上下文结束，不丢弃。[读]
- 跨模块共享：全部在 `ProgramState`。使用次数靠前的有 `rootGraph_`(119)、`rootSubGraphOwners_`(45)、`units_`、`exports_`(各 42)、`cacheUnits_`(35)、`unitOrder_`、`rootNodeOwners_`、`topLevelFunctions_`、`genericInstances_`、`nameTable_`；另有 `effects_`（整个效应分析器，builder.h:6873）、`buildStack_`、`generics_`、`templateStore_`、`impl*`、`captureCheckerOrigins*`、`loadedUnits_`。[读]
- 互相导入：**没有 SCC**。`buildUnits` 的 DFS 在环上随便先进一个（program.cpp:2945 起的注释），另一个的函数与顶层值按需建：`ensureFunctionBuilt`（program.cpp:1676）、`buildTopLevelValueNamed` 切到对方建图器并用 `UnitContext`（program.cpp:73-135）保存恢复现场。[读]
- 前奏函数也按需建（buildUnits 的 prelude 段，"Its functions stay on demand"）。[读]

与设计页的差额（units.cn.md §2、§3、§8、§9）：

1. 单位应是 SCC，现在是模块（impl-debts.cn.md 第 65 条同）。
2. 建图器应交出产出就丢，现在常驻。
3. 不应有按程序分的导出表。
4. 图应归单位、编号在单位内；现在全部是一张 `__root__` 的子图，编号来自 `context.graphIds()`。
5. 导入方应只读接口；现在直接读别的单位的图（见 §3）。
6. 泛型实例归请求单位（已记 owner）；装载时"同键内容不同则拒绝"没有（第 66 条）。
7. internals/frontend.cn.md:109-115 与 modules-units.cn.md §5 写的是两套说法（"每单位一个建图器，共享名字表/导出表/实例表"与"交出产出就丢掉"），后者现状不成立，合入时要同步改。

## 3. 资源与效应推断的范围

现状 [读]：

- 每单位：`buildFrom` 末尾 `publishInferredResources(unit)`（program.cpp 的 buildFrom 尾部；effect_analysis.cpp:1092），把推出的签名写回本单位图的 `funcType`。
- 全程序、在链接里：`layRegionWriteEdges`（builder_diagnostics.cpp:51，遍历各单位 `builtBodies`）、`settleEffects`（effect_analysis.cpp:1219）、`orderEffectsOnOneResource`（builder_resources.cpp:142，遍历 `unitOrder_`），然后逐单位做报告与 `checkInferredResources`、`checkAtomicBlocks`（program.cpp 3080-3120）。
- `settleEffects` 用的 `bodies_` 只在 `publishInferredResources` 里清空重填（effect_analysis.cpp:1103），所以链接时它只剩**最后发布的那个单位（入口）**。导入单位的效应靠签名子句兜底（:1318-1335）。**[推]** 这让名字叫全程序的不动点实际已是单单位的；导入单位的"丢弃效应"警告可能与单位内算的不同，改之前先写用例钉住。
- 跨模块取签名：读对方编译图的 `funcType()->resources()`，并且**走进对方函数体**取结果别名与分配：`resources.cpp` Func 分支约 :905-926 的 `footprint_(callee)`；`resource_owner.cpp` 没有设 `cachedFootprint`，所以足迹遍历递归穿过全部单位。
- 缓存命中的单位：没有函数体，靠记录里的 `UnitGraphEffect`（unit_cache.h:138：签名、出口类型、可自由排布）套到声明图上（builder_cache.cpp:405-480）。
- **[推，重要]** `UnitGraphEffect` 不含结果别名与分配；命中时声明图是空的，足迹遍历对空图给 `Fresh`（resources.cpp:740-744）。调用方对 `first(a) { a }` 这类函数的别名判断，冷编与热编可能不同。S5 前先写用例验。

改成按单位要动：

1. 单位摘要类型＝`UnitGraphEffect` ＋ `result` ＋ `allocates`；源码单位与缓存单位同样发布。
2. `resourceOwner()` 设 `cachedFootprint`：图属于别的单位就答摘要，不进函数体。
3. `layRegionWriteEdges`、`settleEffects`、`orderEffectsOnOneResource`、各项 check 移到 `buildUnit` 末尾，只遍历本单位（SCC 全体）。链接只剩捕获端口接线和入口调用。
4. `EffectAnalysis` 从 `ProgramState` 挪到单位状态。

捕获不动点 `linkCaptureSites`（captures.cpp:268）同理收进单位；跨单位只读接口里的"用到的顶层值"（units §4.1）。

## 4. 模块缓存的读写点

读 [读]：

- 解析前按记录声明：`declareUnitBeforeParse`（builder_cache.cpp:3917），`readCatalogueDeclarations`（:2496），由 `ms::readSource` 调。
- 建图处判命中：`readUnitFromTheCache`（:5846），由 `buildFrom` 调。
- 装函数体，两份实现：入口编码后 `loadCachedUnitBodies`（:7190，约 512 行，按声明号）；另开程序 `loadHitUnitBodiesForProgram`（:6589，约 417 行，按新号），经 `encodeOwnProgramRoots`（:7006）。

写 [读]：

- 取事实：`finishUnitCache`（:6278），`buildFrom` 末尾调。
- 落盘：`writeUnitsToCache(program)`（:7702），**只在入口编码分支**（ms:915 附近）。

开关：`cacheReadEnabled_`、`cacheProgram_`、`cacheEntryCompiling_`、`cacheAppliesToThisBuilder()`。另有 `adoptCatalogueDeclarations`（:2456）专门给另开的建图器抄目录事实。

合一后：读点不变（声明处、`buildUnit` 处）；装体只有一个函数，编号策略作参数；写放在一个"编码完成"函数里，两种编码都调（记录用单位内编号，工具程序编出来的也能写 [推]）；三个开关和 `cacheApplies…`、`adopt…` 删掉，剩"入口单位不缓存"和总开关两条。

## 5. 并行编译还差什么

已经安全 [读]：`SymbolTable`（shared_mutex）、类型驻留表（recursive_mutex）、`OperatorTable`（shared_mutex）、属性表 node_attrs.cpp:30、标签表 runtime/tags.cpp:46、rule_index、`GraphIdAllocator`（原子）、守卫求值器与资源冲突 sink（thread_local，typevar.cpp:33-47）。

要改：

- `ProgramState` 整个无锁：`rootGraph_` 子图表、`genericInstances_`、`rootSubGraphOwners_`、`nameTable_`、`exports_`、`buildStack_`、`effects_`、`cacheUnits_`。[读]
- `Context`：`modulesByPath_`、`loadedModules_`、`typeDeclarations_`（正在建的类型声明**栈**，context.h:162）、`typeCycleMembers_`、`loadingModuleName_`、`programExports()`（context.cpp:359 注释明说单线程）、`programBuildSessions_`。[读]
- 图编号全上下文一个计数器，并行后编号随调度变，违反 units §8。需单位内编号。[读]
- `SourceContext`/`DebugMap`：只有运行期来源有锁（source/manager.h:395），`registerGraphOrigin`、`unitGraphOrigin` 表无锁。[读]
- `draftOwners`：当前注册表指针是 thread_local（draft_graph_builder.cpp:52），由建图器构造时装上；工作线程要显式装。[读]
- `phase_timer` 只记主线程。[读]
- `ProgramExports` 的未命中钩子会在查名时回头读源码、建声明（modules-units.cn.md §6"待解析的行"），即读别人单位时改别人单位。需按单位加锁或 once。[读]
- `DefinitionStore` 一把 recursive_mutex 下编库（definitions.h:230），并行后会串行化。[读]
- 模块状态机 `compiling_`/`stage_` 是裸字段。[读]
- 诊断输出顺序要按单位次序归并。[推]

## 6. 分段

次序原则：先删重复，再收口，最后加新东西。行数均为**估计**。每段独立可合。

### S1 两个缓存装体器合一

- 做：`loadHitUnitBodiesForProgram` 与 `loadCachedUnitBodies` 合成一个，参数是"图号怎么给"（沿用声明号 / 另分新号）。
- 文件：`gir/builder_cache.cpp`、`builder.h`、`ms`（encodeProgram）。
- 删：`loadHitUnitBodiesForProgram`。
- 行数：-350 至 -250 [推：两个函数体我只看过调用结构（同走 placements → materializeOrigins → resolveUnitBody/link），没逐行比对]。
- 验收：`test/plans/feat/compile/module_cache_readback`、`module_cache_nested_graphs`、`module_cache_rule_instances`、`module_cache_definition_expansion`、`module_cache_output_closure`、`test/plans/feat/tools/unitcache`。
- 风险：两份在"已持有的实例"处理上可能有真差别（`placement.held`）。

### S2 宿主调用解析与定义库走同一入口

- 做：`resolveHostCall` 改在上下文建图器上 `inModule(…resolveHostEntry)`，不再另建只做声明的建图器；诊断 sink 作参数传入。`buildLibrary` 与 `buildProgram` 合成 `buildClosure(entryUnit, entryFunction 可空)`；`compileAsLibrary` 变成"声明＋建闭包"的薄壳。
- 文件：`ms`、`ud`、`userdef.h`、`source_loader.h`、`gir/program.cpp`。
- 删：`SourceModuleLoader::buildLibrary` 与 ms:510-536、`Builder::buildLibrary`（program.cpp:2057-2068）、ms:619-700 里的 `OwnProgramStart` 分支。
- 行数：-120。
- 验收：`test/plans/feat/bindings/python_binding`、`modules/definitions`、`compile/generics`、`compile/generic_instance_key`、`modules/install_diag`。
- 风险：宿主实例请求进了全程序实例表且 owner 是模板模块；入口程序编码须不带上它（现在靠 `pruneToTheProgram`，仍在）。

### S3 单位图与程序顶层图分开

- 做：每个单位（含入口、被当作入口的库）都有自己的顶层图；新增唯一的 `assembleProgram(entryUnit, entryFunction)`：按单位次序拼顶层段、接捕获、建出口调用，返回新根图。"程序里有哪些图"改为按入口单位闭包选取，替代 freeze/prune。
- 文件：`gir/program.cpp`、`builder.cpp`（buildEntryCall）、`builder_env.cpp`、`graph_encode.cpp`。
- 删：`freezeProgram`、`pruneToTheProgram`、`enterUnitTopLevel` 里 `unit.entry` 特判；`linkUnits`、`reportUnitLink`、`unitNumbers`、`reportUnitNumbers` 这组过渡读数（program.cpp:1932-2320，约 350 行）若决定删，连带改 `modules/module_cache_numbers`、`module_cache_ownership` 与 `test/tools/module-cache-load/order_numbers.mjs`。
- 行数：+150 / -450，净 -300。
- 验收：`modules/module_cache_ownership`、`module_cache_numbers`、`module_cache_unit_root`、`module_manifest`、`compile/modules_213`、`compile/module_imports`、`opt/graph_identity`、`trans/same_graph`、`trans/print_determinism`、`smoke/core`。
- 风险：图号与节点次序变，金样动（见问题一）。这是本项最险的一段。

### S4 工具程序改用同一个建图器

- 做：`compileAsProgram` = `buildClosure(module)` ＋ `assembleProgram(module, fn)` ＋ 编码。已编过的单位直接复用。
- 前置要验 [推]：遍的注册发生在入口程序建完、编码完之后还是之前（main.cpp:687 先 `compileForLoad(Done)`，流水线解析在后；`inspect`、`timeit`、Python 绑定各走一遍确认）。若可能在之前，S3 的"按闭包选图"已兜住。
- 文件：`ms`、`ud`、`userdef.h`、`source_loader.h`、`builder.h`、`context.h/.cpp`、`defs`、`rule_templates.cpp`、三个测试工具。
- 删：`OwnProgramStart`（ms:155-260）、`buildProgramOfItsOwn`（ms:538-617）、`buildLibraryEntry`、`buildingAProgramOfItsOwn_` 与 `setBuildingAProgramOfItsOwn`、`programBuildSessions`、`owningBuilderOf`、`ownsGraph`、`adoptCatalogueDeclarations`、`Builder` 的第一个构造函数与 `ownExports_`、`buildsLibraryProgram`/`libraryEntry*` 字段。
- 行数：-450。
- 验收：`opt/camel_passes`、`camel_optimize`、`camel_inline`、`pass_function`、`pass_params`、`modules/pass_not_found`、`pass_as_value`、`graph_pass_function`、`rules_libraries`、`runtime/block_body`、`tools/unitcache`（改 main.cpp:1959-1990 两程序断言）、`bindings/python_binding`。
- 风险：遍库的诊断与警告现在可能重复出一遍，合一后少一遍，金样跟着变；单位一旦 `failed` 全进程保持失败；规则登记的 owner 原来可有两个建图器，现只一个（`registerDeclaredRules`，program.cpp:920 附近）。

### S5 单位＝SCC，推断按单位

- 做：`buildUnits` 先对 `dependencyModules()` 做 Tarjan，`ModuleUnit` 变成"一组模块"或加 `UnitGroup`；按 §3 的 4 条改。`UnitContext` 只在组内使用。接口摘要加结果别名与分配。
- 文件：`gir/program.cpp`、`effect_analysis.cpp`、`resource_owner.cpp`、`builder_diagnostics.cpp`、`builder_resources.cpp`、`captures.cpp`、`cache/unit_cache.*`（记录版本加一）。
- 删：链接里的三段全局遍历与逐单位报告循环（program.cpp:3080-3130）。
- 行数：+350 / -150，净 +200。
- 先加验收用例：两个互相导入模块的效应互递归；导入函数返回其实参后原地写，冷/热/关缓存输出一致。
- 验收：`compile/inferred_resources`、`effects_syntax`、`region_effects_each`、`resource_rules`、`module_cache_invalidation`、`effects/` 全目录。
- 风险：前奏若整单位建，冷编时间上升（无预生成缓存时）。

### S6 缓存一处读写

- 做：按 §4 收口。
- 删：`cacheReadEnabled_`、`cacheProgram_`、`cacheEntryCompiling_`、`cacheAppliesToThisBuilder` 及 26 处引用；两个编码分支的公共部分合一。
- 行数：+40 / -140，净 -100。
- 验收：`test/plans/feat/compile/module_cache_*` 全部、`modules/module_cache_*`。
- 风险：遍库与定义库第一次走缓存，暴露"记录写不下/读不回"的缺陷。

### S7 拆类（只搬不改）与 S8 丢弃建图器、单位内编号、并行

S7 见 §8。S8 对应 units §5、§9 与 t4-builder-cut.cn.md 的换号步骤，另立卡；它是增代码的部分，不算进本项净行数。

**S1 至 S6 合计约 -1100 行**（-300、-120、-300、-450、+200、-100；估计）。

## 7. 已定

1. 合一后图号与节点次序变，金样可以更新，条件是规范形相等、四后端运行输出不变；S3 单独一批，更新金样单独一笔。`t4-builder-cut.cn.md` 第四节那句不适用于这里。
2. 函数结果是哪个形参、是不是新造的，进接口摘要与指纹，与排布事实同等对待。例子用引用：`func pick(a: Log&, b: Log&) => Log& { a }` 改成交回 `b`，签名没变，调用方要接的顺序边变了。
3. 单位交出产出后，宿主要的泛型实例由临时建图器当匿名单位编，不写缓存。不挡 S1 至 S6。

**先验一处疑似算错**（S0，不等别的段）：缓存记录 `UnitGraphEffect` 不含结果别名，命中时足迹遍历按"新造"算，冷编与热编接的顺序边可能不同。用上面的 `pick` 跨模块写一例，冷、热、关缓存三种输出对照；不同就在记录里补上这一项。

## 8. `builder.h` 能否顺带拆类

现状：`builder.h` 6974 行，约 563 个 `Builder::` 成员定义分布在 33 个文件 [读]。合一是拆分的前提（去掉两套程序形态后，边界才清楚），但**不要和行为改动同批**。可按下面次序拆，每个一笔纯搬移：

1. `ModuleCache`：`builder_cache.cpp`（8790 行）、`builder_declaration_facts.cpp`、`builder_template_facts.cpp`。自持 `cacheUnits_`、`catalogue*`、`pending*`、`cacheSourceWhys_`。对建图器只要一个窄接口（声明节点、稳定类型查找、导出表）。S6 之后做。
2. `ProgramAssembly`：`assembleProgram`、装体器、清单、`builder_env.cpp`。自持 `loadedUnits_`、manifest。S4 之后做。
3. `EffectAnalysis`：现在是嵌套类且回指 `host_`。改成独立类，输入是（本单位函数体、`ResourceOwner`、诊断 sink），按单位构造。并入 S5。连同 `builder_resources.cpp`、`layRegionWriteEdges`。
4. `UnitDeclarer`：`declareModule`、导入与导出、`builder_modules.cpp`。输出是单位的声明表。
5. 剩下的 `Builder`＝单个单位的函数体建造器（游标字段 `currGraph_`、各作用域、`synced_`、`varied_`…）。S5 之后跨单位按需建只剩组内，`UnitContext` 可缩成组内切模块。
6. 泛型实例化（`builder_generics.cpp` 5779 行）与函数体建造耦合最深，最后动，本项不建议碰。

`ProgramState` 同时拆成两层：`ProgramRegistry`（名字表、导出表、实例表，需加锁，S8）与 `UnitState`（其余）。
