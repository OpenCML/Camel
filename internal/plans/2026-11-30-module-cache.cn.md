# 模块缓存（`.cmc`）：现状调查与两个方案（2026-11-30）

只读调查，没有改源码、没有构建、没有提交。所有 file:line 是 2026-11-29 工作树上的行号。耗时数字取自委托书（prelude 解析 23 ms、gct 27 ms、declare 17 ms，整个编译 98 ms，空程序约 50 ms），我没有可执行文件，未复测。

**负责人 2026-11-29 定**：先不做图缓存（方案 A）；先优化一轮其他开销，尤其是解析；解析器缓存（方案 B1）可以考虑做。顺序：启动剖析（`internal/reports/2026-11-30-startup-profile.cn.md`）找出热点 → 直接压解析与启动路径上的开销 → 压完若解析仍占得多，再做 B1。"每个模块编成自己的图"作为方案 A 的前提，排进截稿后的重构。

## 0. 结论

1. 设计原则 10.3 描述的"以模块为根的一张图"今天**无法直接做**：编译器里没有"一个模块编译好的图"这种东西。库函数的函数体**按程序、按需**从 GCT 建出（`program.cpp:~470 ensureFunctionBuilt`），泛型实例从 GCT 建，整程序分析（`program.cpp:747`、`program.cpp:867`、`builder_when.cpp:1173`）直接遍历每个模块的 GCT。图缓存绕不开 GCT。
2. **图的读回今天不存在。** `std::jgir`（`src/stdlib/std/gir/json/gir.cpp:586`）、`std::cml`（打印成源码）、`fact_persist.cpp`（只存事实）都是单向的；没有任何代码把文档读回成能执行的 `GCGraph`。`graph-store/README.cn.md:306` 把"冻结图块的写出与读回"列为未做的第 4 条。
3. 测到的耗时（parse 23 + gct 27 + declare 17）发生在 AST、GCT、声明三层，**不在图层**。所以即使做出方案 A，被省掉的是图的构造，而 prelude 的主要开销（前端三层）要靠 A 同时替掉 GCT 才省得掉。
4. 建议：三天内做**方案 B1（缓存 AST）**，只拿 parse 一项（约 23 ms，占 98 ms 的四分之一），并用已有的 AST 哈希闸门做逐节点等价验证。B2（缓存 GCT）是后续，约再加 10–14 天，能再拿 gct 一项。A 是 35–50 天量级的工程，三天内不可能，也不建议先于 GCT 缓存做。

## 1. 一个编译好的模块今天在内存里是什么

加载由内核的阶段机驱动（`src/kernel/core/module/userdef.cpp:100-190`，`UserDefinedModule::compile`，阶段 None → AST → GCT → Declared → Done），每一步经 `SourceModuleLoader` 进入编译器（`src/compile/src/module_source.cpp`）。

| 阶段 | 产物 | 位置 | 备注 |
| --- | --- | --- | --- |
| 读源码与解析（`parse` 阶段，`module_source.cpp:149`） | `CamelParser`：AST、CST、token 位置、该文件的诊断 | `UserDefinedModuleFrontEnd::parser`（`module_source.cpp:67-72`），随模块存活 | AST 节点是 `Load` 的约 65 个子类（`src/parse/include/camel/parse/ast/*.h`，共约 2200 行），每个带 `tokenRange` 与 `origin` 编号。origin 指向 `SourceContext` 里的记录（`kernel/include/camel/core/source/manager.h:261`），`SourceContext` 还收 AST/GCT 语义束（`registerAstSemantic`、`registerGctSemantic`） |
| GCT（`gct` 阶段，`module_source.cpp:176`，`GCT::Builder::visitModule`，`gct/builder.cpp:146`） | `GCT::Tree`（`unique_ptr`，`frontEnd->tree`，`module_source.cpp:73-76`） | 整个模块生命期都保留：泛型函数从它再建（注释原文），整程序扫描读它 | 节点里有 `Type *`（上下文内驻留的类型）、`data_ptr_t` 常量（`gct/tree.h:409`）、`Module` 共享指针（`blockHeadModule`，`tree.h:422`）、`nativeValues_`（`tree.h:429`）、`usings_`、origin 编号 |
| GCT 的副作用 | 都落在 `Module` 与 `Context` 上 | `module_->exportType`（`gct/builder_type.cpp:1795`）、`addDeclaredTag`、`declareResource`/`setResourceExported`、`noteImport`/`noteNamedImport`/`importDefaultRefsFromMod`、`getImportedType`、`context_->importModule`、`compileImportedModules`（`gct/builder.cpp:595`，**GCT 阶段里递归把被导入模块编到 Declared**） | 所以 `gct` 阶段的计时里含被导入模块的 declare，委托书里的三个数可能有重叠，先读 `--time-phases` 的自耗时 |
| 声明（`declare` 阶段，`userdef.cpp:149` → `module_source.cpp:~192` → `Builder::declareModule`，`gir/program.cpp:252`） | `ModuleUnit`（`gir/builder.h:169`）：节点/图/装饰器/模板四个作用域、无函数体的函数图（`DraftGraphBuilder`）、顶层值声明、导出值、原生算子表 | **属于程序的建图器**，不属于模块（`program.cpp:252` `units_[module.get()]`；`module_source.cpp:~297` 注释：同一模块在另一个程序里要再声明一遍） | 另有全局副作用：`OperatorTable::declareCallForm`（`gir/builder_modules.cpp:~470`）、`Context::claimBuiltinSignature` → `graftDeclaredSignature` 写进规则对象（`context.cpp:803-864`，`resolver.h:119`） |
| 建图（`gir`/`library` 阶段，`program.cpp:588 buildProgram`、`:601 buildLibrary`） | 函数体与顶层值的图 | 全部挂在**程序的**根图下（`rootGraph_`）。只建被需要的（`ensureFunctionBuilt`、`buildTopLevelValue`），然后链接捕获（最小不动点）与效应摘要（另一个不动点） | 模块没有"自己的图"：`setProgramGraph`（`userdef.cpp:~245`）只对入口模块有意义 |
| 导出表 | `Module` 里的类型表、标签、声明标签、字段标签（`module.h:~385-500`）；函数/泛型/值/重载集在 `ProgramExports`（`module.h:~505`），载荷是 `DraftGraphBuilder` 共享指针与 `GenericTemplate` | 前者随模块，后者随程序 | `Entity` 变体见 `module.h:65-110` |
| 泛型模板 | `GenericTemplate`（`gir/builder_types.h:126`）：持 `GCT::node_ptr_t func`、已解析的 `funcType`、`ownerGraph`（活的图）、四个作用域、`attrs`、`usingFrames`（指向 GCT 里 `usings_` 的指针）、已建的 `instances` | 实例化永远**从 GCT** 建（`builder.cpp:1209` 注释；`registerGenericTemplates`，`builder.cpp:2019`、`program.cpp:~275`） | 实例全程序共用，属于声明泛型的模块 |
| 诊断 | 每模块一个 `Diagnostics`，随解析器建立（`module_source.cpp:~100-130`） | 警告在解析/GCT/建图各阶段产生；10.3 规定命中缓存不重放警告 | |
| prelude | `Context::checkPreludeDeclarations`（`context.cpp:826`）在首个模块编译前读 `prelude.cml`（1510 行，241 处 `#op`）及其导入（`types.cml` 455 行），编到 Declared | 其 `#op` 声明改动全局算子表、内置规则的签名（`builder_modules.cpp:480-520`） | 这是每次运行必付的那份 |

## 2. 已有的可序列化设施，以及读回的缺口

- **图存储设计**（`docs/design/graph-store/README.cn.md`、`plan.cn.md`、`plan-roundtrip.cn.md`）：`plan-roundtrip` 是 `std::cml` 往返（图 → 源码文本 → 重新编译），不是图块往返。实测最新读数里 3358 个文件只有约 550 个能打印、约 495 个等价；拒绝最多的是"算子没有源码形式""图名不是源码标识符"（泛型实例没有写法，291/293 是语言事实）。**它不能当缓存格式**。
- **`graph-model/README.cn.md` 第 4 节**（`:1060-1268`）：冻结块、`.cmc` 文件格式草案（`:1171`）、各样东西怎样进缓存（`:1219`）、失效条件（`:1237`）、装载并拼入公共 root（`:1249`）。第 6 节估计"写出约 600 行、装载约 600 行、接口指纹约 300 行、对象常量编码约 400 行"（`:1495`），第 9 步"约 1,900 行"（`:1525`）。**这份估计的前提是模块有自己的冻结图块，而今天没有**（见第 1 节）。
- **`std::jgir`**（`gir.cpp`，608 行）只写：`dumpJsonRuntimeGraph`（`:145`），没有读。
- **`fact_persist.cpp`**：事实的文本形式（`kind\tversion\tanchors\thashes\tvalue`），锚点按"图名#节点"，含图内容哈希（`ownContentHash`，`:55`）。是"只存不重建"的先例，可借用哈希与锚点思路，不能借用图重建。
- **类型**：有结构驻留（`kernel/core/type/intern.cpp`）与 `mangle()`，**没有文本到类型的读回**（grep `fromMangle`、`parseMangle` 无结果）。任何缓存 GCT 或图的方案都要自己写类型编解码（命名类型按"模块 + 名字"引用，匿名类型按驻留字序列）。
- **数据常量**：`data_ptr_t`（`kernel/core/data/`）没有序列化。
- **节点种类与图读回**：`GraphDraft`（`kernel/include/camel/runtime/draft.h`）有 32 位编号的块式存储，但没有"从字节流装载"的入口。
- 已有的哈希工具：`src/kernel/utils/sha256.cpp`、`src/kernel/runtime/fnv.h`。

**读回成可执行 `GCGraph` 的缺口，按重要性：** (1) 无装载器；(2) 类型与数据常量无编解码；(3) 图里的算子是 `OperId`（进程内编号），需按 `protocol:name@版本` 重新驻留（`op-semantics/README.cn.md:182`）；(4) 图之间、图与模板之间的指针要改成稳定标识（`generic-structure/README.cn.md:400` 自己写着依赖"图存储第 5 步的稳定图标识"）；(5) 源位置要重放到 `SourceContext`；(6) 效应摘要、捕获链接要么存要么重算。

## 3. 导入方需要模块提供什么，其中多少在图里

导入方（`Builder` 里的 `declareModule`、`reportImportNameConflicts`、调用解析、泛型实例化）需要：

1. 导出名字表：函数（可有重载集、装饰过的函数）、泛型模板、顶层值、标签、类型、算子组。**在图里或能从图推出的**：函数签名与返回类型、效应摘要、顶层值的类型。
2. **不在图里**：
   - **泛型模板**：函数体以 GCT 子树存在（`GenericTemplate::func`），实例化再走一遍建图器。要缓存必须缓存 GCT 子树或把它换成别的模板表示，而后者是新设计。
   - **`when` 条件、`#impl`、`#macro`、装饰器**：条件文本与 GCT 节点（`builder_when.cpp`），`ImplKernel`（`builder.h:~245`）。
   - **编译期值**（`constas`、`with` 参数）：实例键里的值。
   - **整程序扫描要的 GCT**：`scanProgramWriters`（`program.cpp:747`）与 `program.cpp:867` 一处、`whenPredicateElsewhere`（`builder_when.cpp:1173`）遍历 `units_` 里每个模块的 GCT 根。图缓存必须同时提供等价信息，否则改写判断会变。
   - **模块标签、字段标签、资源声明、类型声明的来源位置**（`module.h` 里的 `declarationTags_`、`fieldTags_`、`typeDeclarationOrigin`）：都不是图。
   - **全局副作用**：`declareCallForm`、`claimBuiltinSignature`、算子组/规则的登记。命中缓存时必须重放，等于缓存里要带一份"声明副作用清单"。
   - **诊断**：10.3 说不重放，但"缓存命中时少了警告"本身就是行为差异，要有明确的开关与测试。

结论：图能装下的只是 1 的一半；GCT、模板、副作用清单都要另带。

## 4. 两个方案

### 4.1 方案 A：设计原则 10.3 的每模块图缓存

**形式：** `__cmc__/<模块>.cmc`，文件头（魔数 `89 43 4D 4F`，`graph-model:1213`）+ 接口 + 图块 + 模块内编号表 + 类型/常量/算子/事实各节区。命中时直接装载图并拼进程序根图，不解析、不建 GCT、不声明、不建函数体。

**要做的事（顺序即依赖）：**

1. **模块自成一体的建图**（最大的一块，无现成基础）。今天函数体按程序按需建，捕获与效应用整程序不动点。要让"一个模块一份图"成立，需要：
   - 库模块以"全部导出函数都建出来、效应与捕获按模块内闭合"的方式编译一次（`program.cpp:601 buildLibrary` 是最近的入口，但它建的是入口所需的闭包，且图挂在程序根下）；
   - 模块对其它模块的引用从"指针"变成"实体标识 = 模块 + 限定名"（`graph-model` 4 号决策，`:30`）；
   - 导入方对库函数的调用从"建出库函数图并链接"变成"装载并链接"。涉及 `builder_call.cpp`、`builder_calls.cpp`、`builder_modules.cpp`、`program.cpp` 的 `linkCaptureSites`。
2. **类型编解码**：驻留结构的写出与读回（`kernel/core/type/intern.cpp`、`composite/*.cpp`、`enum.cpp`、`typevar.cpp`、`typecall.cpp`）。命名类型引用其所属模块的缓存。
3. **数据常量编码**（`kernel/core/data/*`、`rtdata/*`，约 400 行，见 `graph-model:1495`）。
4. **冻结图块读写**：`GraphDraft`（`runtime/draft.h`）加"从字节装载"，`GraphId` 重编号，`payloadGraphs`（`:844`）改写。
5. **算子表**：算子按 `protocol:name@主.次` 记（`op-semantics:182`），装载时重新驻留，版本不符整份失效；`declareCallForm` 等声明副作用重放。
6. **泛型**：模板必须带 GCT 子树（等于要做 B2 的 GCT 编解码）或定义新的模板形式；实例键加进缓存（`generic-structure:400`）。
7. **整程序扫描**：`scanProgramWriters` 等读 GCT 的分析，要么改为读缓存里的摘要，要么命中缓存的模块仍需 GCT。
8. **源位置与语义束**：重放 origin 到 `SourceContext`，`registerGirGraphSemantic`（`manager.h:299`）等。
9. **接口指纹**（`graph-model:1779 Q4`）与失效条件、原子写出、损坏检测。
10. CLI 开关、`--verify-ops` 仍读源码、`camel inspect`/LSP/调试器要源码的工具不走缓存。

**需序列化的内容：** 图块、类型、常量、算子引用、模板（含 GCT 子树）、导出表（含标签、重载集、装饰器）、声明副作用清单、整程序扫描摘要、源位置、接口指纹。

**失效键：** `H(本模块源文件字节) ‖ 各导入模块缓存的指纹 ‖ 编译器构建标识 ‖ 缓存格式版本 ‖ 用到的算子 key 与版本`。10.3 另列了精确的失效条件（导出签名含推断返回类型、间接用到的模块值、效应、泛型函数体），那是**接口指纹**的内容，做对了可以让"只改函数体不改接口"时不重编下游；做错会静默用旧结果。第一版建议用保守键（导入方缓存的键里放导入模块缓存的完整内容哈希，不做接口指纹），可靠且简单。

**构建标识：** 仓库里没有现成的（grep `CAMEL_BUILD_ID`、`GIT_HASH` 无结果）。要么加一个由 CMake 生成的 git 哈希常量，要么取 `libcamel` 二进制的大小与修改时间，要么对二进制取 sha256（`utils/sha256.cpp`，几毫秒）。选第三种最保险。

**失效或损坏的识别：** 文件头魔数与格式版本；每个节区带长度与 sha256；整文件尾哈希；任何一项不符 → 当作未命中，从源码编译，再覆盖写（写临时文件、`rename`）。读取过程中任何异常都落到未命中，不报错、不改变结果。

**风险：** 命中改变程序含义的位置有：(a) 效应与捕获摘要沿用旧值而下游已变；(b) 泛型实例与整程序分析读的信息不全；(c) 声明副作用漏重放（算子组、规则签名）；(d) 标签与资源声明丢失导致检查少报；(e) 警告不重放。证明没有改变含义的检查见 4.4。

**成本估计：35–50 个工程日。** 依据：`graph-model:1525` 第 9 步估 1,900 行，但那是在"模块自成一体的冻结块"已经存在之后；今天上面的第 1、6、7 项是**设计加重构**，不是编码，且与 `docs/design/architecture` 目标架构的收敛路线（四个唯一）交叠，需要先对齐。仅第 1 项我估 12–18 天，类型/常量/图块读写 8–10 天，泛型与扫描 6–10 天，指纹、失效、测试 6–8 天。

### 4.2 方案 B：更小的第一步（分两级）

**B1：缓存 AST（对应 `parse` 阶段，23 ms）。**

只缓存"同一份源文件字节、同一个解析器会产生的 AST"，不碰 GCT、声明、建图，因此**与导入、泛型、类型、算子表无关**，key 只含源文件字节、解析器构建标识、格式版本。不存在 A 里的整类风险。

要做：

1. **AST 编解码**：`src/parse/include/camel/parse/ast/*.h` 约 65 个 `Load` 子类，每个写出自己的字段（`ast/base.h:56`、`data.h` 26 个、`stmt.h` 11 个、`type.h` 15 个等），加节点树结构、`tokenRange`、`origin`。新文件 `src/parse/src/ast/codec.cpp`，注册表按 `LoadType` 分派。读回时生成与原来逐字段相等的 `Node` 树。
2. **origin 与源位置重放**：缓存里存该模块 AST 用到的 origin 记录（主 span 的起止偏移、`origin` 的种类与父子关系），命中时先 `SourceContext::registerFile(path, content)`（`manager.h:263`，文本仍要读，因为诊断与调试要用），再按原顺序 `createSpan` 和建 origin 记录，使编号与冷启动一致。**需要先读 `parse.cpp` 里 origin 的建立顺序**，确认它只依赖本文件。
3. **解析诊断**：只在"解析没有产生任何诊断（含警告）"时才写缓存；命中时诊断为空，与冷启动相同，所以**不存在警告重放问题**。
4. **接入点**：`module_source.cpp:148` 的 `if (!frontEnd->parser->ast())` 里，在 `parse` 作用域内先查缓存；命中则 `frontEnd->parser->setAst(...)`（需要给 `CamelParser` 加一个装入 AST 的入口，`src/parse/src/parse.cpp`）。CST 与 token 位置不装（见下面"不走缓存的工具"）。
5. **缓存位置与开关**：`__cmc__/<文件名>.ast.cmc` 在源文件旁；默认关；开启：`--module-cache` 与环境变量 `CAMEL_MODULE_CACHE=1`（解析在 `src/tools/camel-cli/config.cpp:321` 附近，沿用 `--time-phases` 的取出方式）。目录不可写（标准库在只读安装目录）时：落到 `CAMEL_CACHE_DIR` 或用户缓存目录，并在 `10.3` 里写明这条补充。
6. **不走缓存的工具**：`camel inspect`、语言服务器、`--verify-ops`、`--timeit`、调试器读 CST 与 token 位置，一律直接解析。
7. **预热**：`camel --module-cache --warm`（或构建后一步）写出 stdlib 的缓存。

**需序列化：** AST 树（节点种类、字段、`tokenRange`、`origin`）、origin 表的该模块部分、头部（魔数、格式版本、解析器标识、源文件 sha256、长度）。

**失效键：** `sha256(源文件字节) ‖ 解析器构建标识 ‖ AST 格式版本`。注意源文件字节已经包括编码与换行；路径不进键（同一内容在不同目录同一份 AST，但 origin 的 file 编号命中时重新登记）。

**损坏与过期：** 头部魔数、格式版本、各节长度、尾部整体 sha256；源文件 sha256 不符、解析器标识不符、任何读错 → 未命中，重新解析并原子覆盖（临时文件 + `rename`）。并发（多个测试进程同时写）靠原子重命名，读到半成品文件靠尾部哈希挡住。

**风险与证明：** 命中改变含义只可能因为"读回的 AST 与解析出的 AST 不同"。证明是**逐节点等价**，而且仓库里已经有现成的闸门：`scripts/check-ast-hashes.mjs` 与 `check.py snapshot`（`frontend.ast_record`，4,546 行，每个节点的 token 范围与 origin 都进哈希，见 `agents/test.md:154`）。做法：在缓存开启时跑同一条闸门，记录必须逐行相同。再加 4.4 的全层对比。

**成本：5–7 个工程日**（编解码 2–3 天，origin 重放与接入 1–2 天，写出/失效/损坏/并发 1 天，对比测试与计时 1 天）。收益：约 23 ms（占 98 ms 的 23%）。

**B2：缓存 GCT（对应 `gct` 阶段，27 ms，含子模块 declare 的重叠要先量）。**

B1 之上再加 GCT 编解码，使命中时 AST 也不必解析。GCT 要带：节点树、`Type *`、`data_ptr_t` 常量、`usings_`、`blockHeadModule`、`nativeValues_`、`literalElements`、origin；**以及一份 GCT 构建的副作用清单**（第 1 表"GCT 的副作用"：`exportType`、`addDeclaredTag`、`declareResource`、导入登记、`compileImportedModules`）在命中时按序重放。键要加上"各导入模块的缓存键"，因为 GCT 里的类型引用了导入模块的类型（`getImportedType`）。需要写类型与数据常量编码（A 的第 2、3 项），并确认类型驻留编号不进文件。成本再加 10–14 天。**declare 阶段（17 ms）不缓存**：它建出的是活的 `DraftGraphBuilder`、规则对象与全局算子表，没有轻便的读回路径，留给 A。

**B 的另一种更小形态（不建议）：** 只缓存"无泛型的模块"，意义不大：prelude 与 `types.cml` 都有泛型与 `when`，恰恰是要省的那一份。

### 4.3 为什么不是"只缓存 prelude 的 parse+gct+declare 后再映射回装载器"

这个形态在委托书里被点名，我查了：声明产物不是一个可映射的数据结构，而是对三处全局状态的写入（程序建图器的 `ModuleUnit`、`OperatorTable` 与规则对象、`Module` 的标签与类型表），其中包含活指针（`DraftGraphBuilder`、`GenericTemplate::ownerGraph`、`GCT::Node*`）。没有读回就不能"映射"。所以 prelude 的 declare（17 ms）只能通过 A，或者通过在源码层做优化（见第 6 节）来省。

### 4.4 验证：怎样证明命中缓存不改变程序含义

对 A 与 B 通用，按便宜到贵的顺序：

1. **往返等价**：对所有语料 `.cml`（stdlib、examples、test/cases）写出缓存、读回、与冷编译的产物比较。B1：`check-ast-hashes` 逐行相同。B2：GCT 打印（`GCT::Tree` 的 dump，`tree.cpp`）逐字相同。A：`std::jgir` 转储与金标（`test/` 里 gir 金标）逐字相同。
2. **全 fast 层开/关对照**：同一份二进制、同一棵树，先清缓存跑 `-Tier fast -Jobs 8` 得到 `off`；再开缓存跑两次，第一次写入（冷）、第二次命中（暖），得到 `cold`、`warm`。按**用例名**逐条比较结果（通过/失败、标准输出、诊断文本）：`off` 与 `warm` 必须逐条相同，`cold` 也必须相同。任何差异先当 bug。命令按 `agents/test.md`：`pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Plan <plan> -Jobs 8`，`-Plan` 用正斜杠。fast 层有约 7,756 条（`README.cn.md` 的读数），本机少跑重测试，交施工方或构建机。
3. **失效对照**：每一个失效条件一条"改了它，缓存必须失效"的用例；每一个"改了它，缓存不得失效"的用例（B1 只有一条：改注释也要失效，因为 origin 变了，见 `agents/test.md:154`）。构造：改源文件一个字节；改解析器标识；改 AST 格式版本；截断缓存文件；翻转一个字节；写入垃圾；缓存目录只读；两个进程并发写同一个模块。每一条的预期都是"结果与关闭缓存时逐字相同，最多多一次重新解析"。
4. **诊断相等**：带警告的模块不写缓存（B1），因此命中与冷启动诊断相同，用一条"警告在冷启动出现、在暖启动也出现"的用例固定住。
5. **A 的额外检查**：随机程序生成器（`test/tools/progen`）"有缓存/无缓存互为对照"（`graph-model:1480` 表中已有此条）；整程序扫描（writers、when、`#impl`）受影响的用例逐条列出。
6. **计时验收**：`camel <file> --time-phases std::nop` 暖启动里 `parse` 的 prelude 项降到 ≤ 3 ms，整个 `compile` 降 ≥ 18 ms，冷启动不变慢超过 5%（写缓存的开销）。

## 5. 工程量与建议

| 方案 | 工程日 | 能省 | 风险 |
| --- | --- | --- | --- |
| A（原则 10.3 的图缓存） | 35–50 | parse + gct + declare + 库函数体的建图，理论上最多（约 67 ms 加建图） | 高：先要模块自成一体的建图；与架构收敛路线交叠；GCT/模板/扫描都要同时解决 |
| B1（AST 缓存） | 5–7 | parse，约 23 ms（98 ms 的 23%） | 低：不与其它状态耦合；已有逐节点哈希闸门 |
| B2（B1 + GCT 缓存） | B1 再加 10–14 | 再加 gct，约 27 ms（可能含与 declare 重叠的部分） | 中：副作用重放与类型编码 |

**三天内建议交付：B1 的切片。** 具体到三天：

- 第 1 天：读 `parse.cpp` 的 origin 建立顺序；写 AST 编解码，对 stdlib 与 `test/cases/parse` 全部 `.cml` 做"写出—读回—`check-ast-hashes` 比较"。**这一天结束时闸门必须逐行相同，否则止损，改查 origin 与语义束（`registerAstSemantic`）是否漏掉。**
- 第 2 天：接入 `module_source.cpp:148`，写 key、头、尾哈希、原子写、损坏处理、`--module-cache`/环境变量；`--warm`。
- 第 3 天：4.4 的 1、3、4、6 项；交施工方跑第 2 项的全 fast 层对照。

诚实的风险：B1 的 5–7 天估计里，三天只覆盖到"能用、可验证"，**命中后 CST 与 token 位置缺失**要靠"需要它们的工具不开缓存"来绕开，这是 B1 的功能边界，不是缺陷；如果第 1 天的闸门因 origin 重放不过，三天做不完，要明说。三天内**不建议**碰 A 或 B2。

## 6. 更便宜的替代（顺便记下，不属于缓存）

prelude 的 parse 23 ms 约 2,000 行，每行 11 µs，对一个手写递归下降解析器偏慢（`src/parse/src/syntax/parser_impl.h` 是手写的，不是 ANTLR）。先用 `--time-phases` 的分配计数（`test/tools/allocshim`）看这一项有多少是分配。如果大头是 `shared_ptr` 节点与诊断的分配，解析器本身可能有 2× 以上的余地，而且不引入缓存的任何失效风险。这一项值得在 B1 开工前用半天量一下：**若解析器能降到 10 ms 以内，B1 的收益下降到 7 ms 以内，B1 就不值得做**，应直接去做 B2 或 A。

## 7. 未决项（要负责人定）

- 标准库在只读安装目录时，缓存放哪（10.3 只说了"源文件旁"）。
- 命中缓存的模块不重放警告（10.3 已定）：B1 通过"带警告的模块不写缓存"回避，A 与 B2 要正面回答。
- 默认是否开启：10.3 写"先默认关闭"；若要靠它拿论文里的启动延迟数字，需要决定论文数字报冷还是暖，以及两者都报。
