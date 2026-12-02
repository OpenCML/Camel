# 按模块编译与模块缓存：交接页

> 状态：草稿。SSA 与三项格式重构（节点种类已落、分支区域与边在途）落进 integration 后定稿；定稿前第 1 节"三枝落地后"一列与第 2 节以落地后的代码为准重核。缓存扩展名用 `.cmc`，与 C++ 模块的 `.cmo` 分开，不改 `.cmo` 的解析与 dlopen。

## 0. 定下的方案

设计正本：`docs/design/module-cache/README.cn.md`（初心、编译单位、缓存、调试与测试）与原则 10.3。摘要如下。

1. **编译单位是模块**，互相导入的一组模块（导入图的一个强连通分量）算一个单位。语言里没有必须跨模块交叉依赖的东西：编一个单位只依赖它自己的源码与它导入的单位，从不依赖谁导入了它。
2. **单位的产出**：自己的顶层段、函数图、它请求的泛型实例（键是模板实体加类型参数，装载时按键合成一份）、一份接口（导出函数签名含推断的返回类型、效应摘要、函数传递地用到的模块级值、泛型函数体）。对别的单位只按"模块 + 限定名"引用；编号（图、类型、名字、算子）只在单位内有效，装载时查表换成全程序编号。链接与不动点按单位做，只读导入单位的接口。
3. **缓存**：一个单位一份 `.cmc`，放在源文件旁的 `__cmc__/`。**入口模块默认不缓存**：它改得最勤、体量小，重编代价低于导入的库。
4. **失效**：本单位源文件（先比修改时间与大小，变了再算内容散列）、所导入各单位的接口指纹、编译器构建指纹、图格式版本（放进魔数）、影响前端的选项、用到的 C++ 模块的算子语义键与特征位，任一变化即失效（见第 3 节）。
5. **只在未命中时写**，放后台线程；先写临时文件再原子改名，写不进去静默放弃。一个命令行开关同时关掉读与写，`--time-phases` 标明每个单位是装载还是重编。
6. **施工顺序**：冻结后先按单位编译（第 6 节），再做缓存，再做并行编译。
7. **待定两项**，见设计稿"待定"：缓存是否默认开；命中时是否重放编译期警告。第 3 节第 17 行按这两项的结论定。

读者：要在 SSA 与三项格式重构之后实现按单位编译与缓存的施工 AI。先读本页，再读 `docs/design/graph-model/README.cn.md` 的 4.1、4.5–4.8 与 R7/R11/R13。

依据：只读 git，未构建、未运行。`integration` 取自 `ac2c7bdaf5`；`dm/core-node-kinds` 已在 integration（合并提交 `7e0451f7c4`）；`dm/core-brch-regions`、`dm/core-edges-s3` 取自各自远端头。`dm/core-edges-storage` 不在 GitHub 上，下文关于它的描述来自派工说明，**没有对照代码**。标【不确定】的是没能核实的。图模型设计稿写成之后格式变过，以代码为准。

## 1. 现行冻结块格式（integration）

引用都是 `src/kernel/include/camel/runtime/graph.h`，除非另注。

| 部分 | 现状 | 三枝落地后 |
|---|---|---|
| 节点记录 `GCNode`（327–366） | **28 字节**（`static_assert` 365）：`kind` u8、`flags` u8（macro、constant、staticHold，141–152）、`tangentArgs` u16、`dataIndex` i32、`typeId` u32、`inBegin/withBegin/ctrlBegin/payload` 各 u32 | edges-s3：去掉 `ctrlBegin`，记录仍 28 字节（该枝 365 行）；storage 枝改成 [norm][with][sync][order] 与 16 位组偏移，**记录布局以那一枝为准**；`tangentArgs` 属派生量，按说明会删 |
| 分块 | 每 256 个节点一个 `GCNodeChunk`（552–553、618–634），记录内的偏移是**块内**偏移；节点号是图内 u32。不是设计稿的一整段 | 不变 |
| 种类（`runtime/node_kind.h:33–90`） | Data 0、Port 1、Brch 6、Join 7、Call 8、Bind 9、Func 10、Oper 11、Gate 13、Loop 15、Each 16、Dead 255；2/3/4/5/12/14 退役不复用 | brch-regions：Join 7 退役；node-kinds 已落地：FILL、ACCS 并入 OPER，闭包为 BIND，DREF 出图 |
| 输入表（chunk `edges`，u32 项） | 每节点一段：Norm、With、Ctrl，三个起点（`normInputsOf` 1074、`ctrlInputsOf` 1082）。**sync 与 order 边不在其中**，各是图上按（user, pred）排序的旁路数组（`GCGraphSyncEdge` 318、`GCGraphOrderEdge` 305，`nativePayload_` 653–660）。输入的分组含义由 `src/kernel/graph/node_kind_table.h` 的端口组表给出（按名取组） | edges-s3：控制边种类取消，等待变成 GATE 上的 sync 边或别处的 order 边，`GCUseIndex` 由 5 组变 4 组；storage 枝：sync、order 并进输入表，旁路数组应当消失【按说明，未核对】 |
| 负载区 | 8 字节一字（370–371），按偏移取（`nodeBodyAs` 1038）。见下表 | Join 负载消失；`GCBrchBody` 只剩 `armCount`；FILL/ACCS 负载已无 |
| 端口与出入口 | 图级：`normPorts`、`withPorts`、`closure`（636–674）、entry/exit/output/return 与 `returnKind` | 不变 |
| 图引用表 | `refs()` 896 与 `refRoles`（374–380：callee、nested、static、rule、liftedFrom）；FUNC/BIND 负载存表内下标 | `liftedFrom` 是派生量，按说明会删 |
| 槽位类型 | 帧布局是 `runtimeDataType()` 返回的 `TupleType`（831），常量布局是 `staticDataType()`（832），都是驻留的类型对象，不是设计稿说的 `TypeId` 数组 | 不变 |
| 常量池 | `staticArea()`（892）：一个运行时 `Tuple`，`dataIndex < 0` 的 DATA 节点取 `-dataIndex` 号槽（`fact_persist.cpp:48`）。槽里标量是位、对象是堆指针；函数常量经 `kGraphRefStatic` 指向别的图 | 不变 |
| 位置列 | 每块 `origins`（u32，623；`nodeOrigin` 737 返回 u64） | 不变 |
| 其他列 | 每块可选的 `permissions`、`attrs`（**进程内驻留编号**）、`regions`（624–626） | 不变 |
| 区域 | `GCRegion` 56 字节（591–616），含指针 `params`（`FunctionType*`）；`regionPorts`；分支臂、循环条件与体、each 体与条件都是**同一张图里的区域**，不是子图 | brch-regions：BRCH 拥有臂区域，端口组加 `ArmResults` |
| 冷数据 | 图名、节点名、`captureNames`（829）、`declarationFacts`、`outerGraphId`、`implKernelUri` 等在调试记录里；`writings`（648）非空即不可执行态 | 不变 |

负载按种类：FUNC 与 BIND 用 `GCFuncRef{ref, reserved}`（388；**`reserved` 现存的是写捕获掩码**，`funcWriteMaskOf` 1424 与 `graph.cpp:3214`；BIND 的负载类型是否同一个【不确定】）；OPER 用 `GCOperBody{op 指针, OperId, signature TypeId}`（523，指针是运行时缓存，写出时必须清零）；CALL `GCCallBody`（500）；BRCH `{join, armCount}`（508）；JOIN（514）；LOOP `GCLoopRef` 一字（400，**不含图引用**）；EACH `GCEachRef` 一字（467）；GATE、DATA、PORT 无负载。

冻结块的建造入口：`runtime/graph.cpp:2602 buildNodeChunks`（暂存数组切成块，`chunkHolds` 2570 做块共享）与 `GCGraphBuildAccess::create`（约 2762）。装载器可以直接填块，不必经草稿。

## 2. 图模型设计稿 4.5–4.8 与现状的差别

4.5–4.8 现在是"单位产出的编码与装载"。下表"仍成立"指在按单位编译下照用；"要改"指要按本表右列处理。

| 设计稿说 | 现状 / 三枝之后 | 在新方案下 |
|---|---|---|
| 节点 16 字节，一整段数组，不存偏移（4.1、4.4） | 28 字节，256 节点一块，块内偏移。4.4 的字节数估算整体失效 | 要改：按现行块格式估 |
| 输入表项 2 字节，16 位寻址，上限 65,535（R4） | 输入表项 u32，节点号 u32。`graph-store/README.cn.md` 已写"编号一律 32 位" | 要改：文件里节点号该用几位先定 |
| 负载区 4 字节字；FILL、ACCS、JOIN、LOOP 的引用表下标负载 | 8 字节字；FILL、ACCS、JOIN 没有了；LOOP 不引用图；新增 EACH、BIND、GATE | 要改 |
| 三组输入 norm/with/ctrl | 现在 norm/with/ctrl 加旁路 sync/order；edges-s3 后无 ctrl；storage 后四组并进一张表 | 要改：以 edges 两枝落地后的表为准 |
| BRCH 与 JOIN 配对，臂是（臂头，臂尾） | 臂是区域；JOIN 退役 | 要改 |
| DREF | 已不在图里，是建图器自己的标记（`compile/gir/draft_graph_builder.h`） | 要改：去掉 |
| 分支臂、循环子图是独立图块（4.6 第一行） | 臂与循环体是区域，缓存里是区域表，不是图块 | 要改 |
| 4.6：缓存里是"已做完捕获接线"的形态，装载后不做分析 | 今天捕获接线与效应摘要的不动点是全程序一次（`captures.cpp:350–404`、`program.cpp:1150–1165`、`builder_resources.cpp:1270–1330`、`builder_diagnostics.cpp:1029–1040`） | 仍成立，前提是第 6 节第 3 步：链接按单位做，单位产出就是链接后的形态，导入方只读接口 |
| ENTS/ROOT：每模块一段顶层 root | 今天所有模块建在同一张 `__root__` 上，归属由 `rootNodeOwners_`/`rootSubGraphOwners_` 记（`builder.h:244、317`；`program.cpp:238–247`） | 仍成立，前提是第 6 节第 1 步 |
| 4.7 第 4 条：互相导入的一组一起失效 | 导入图的强连通分量 | 仍成立，且这一组本来就是一个单位 |
| 4.7 第 3 条：同名模块解析到别的文件则失效 | 解析时 `.cmo` 优先于 `.cml`（`context.cpp:205–208`） | 仍成立 |
| 4.7 第 5 条：算子存在且签名相同 | 算子另有语义键 `protocol:name@主.次` 与特征位（`OperatorTable::key`、`operatorTraitBits`），进了 `portableGraphHash`（`fact_persist.cpp:93–98`） | 要改：键与特征位都进失效键 |
| 缓存扩展名：4.5 靠魔数区分 `.cmo` | `isCmo` 一律走 `dlopen`（`context.cpp:1059`、`dynamic.cpp:386`），`.cml` 与 `.cmo` 同名并列表示声明模块（`context.cpp:1067–1097`） | 定为 `.cmc`，解析表加一种，不碰 `.cmo` |
| 派生量是否进缓存 | `liftedFrom`、`tangentArgs` 前端产物里不写（`graph_encode.cpp:481`）；写掩码由前端写（`builder_calls.cpp:194`），今天存在 `GCFuncRef::reserved` | 要改：写掩码若按说明删为派生量，装载后在本单位链接步重算；否则它依赖被调函数体，必须进被调单位的接口 |
| TYPS：每项是构造子加操作数 | `TypeId` 进程内、不复用；具名结构体的键含声明序号，组件不在表里时键用地址（`core/type/intern.h` 文件注释）；函数类型的键含形参名；另有类型变量、类型函数、枚举实例、Map/Set 实例 | 要改：用"模块 + 限定名"而不是序号，先让所有组件驻留 |
| 4.8 第 4 步"全程序的实例表" | 实例由建图器在使用处实例化（`builder_generics.cpp:2485–2510、2688–2696`），归声明它的模块 | 要改：实例归请求它的单位，见第 6 节第 4 步 |

## 3. 失效条件与测试表

"必须"指缓存必须失效，"不得"指必须命中。测试用三模块链 K ← N ← M（M 导入 N，N 导入 K），M 与 N 都是被导入方时才有缓存；入口模块不缓存（第 19 行）。

| # | 变化 | 结果 | 测试思路 |
|---|---|---|---|
| 1 | N 源文件只改注释或空白 | N 必须（按内容散列）；M 不得（接口指纹没变） | 改后 N 未命中、M 命中；N 的位置表更新 |
| 2 | N 只改修改时间 | 不得 | `touch` 后命中，且不重算解析 |
| 3 | N 改函数体，导出签名、效应、用到的模块级值均不变 | N 必须；M、K 不得 | 库函数体改而接口不变，导入方仍命中；程序结果随 N 改变 |
| 4 | N 的导出签名或导出类型变 | N、M 必须；K 不得 | 逐一试：改形参类型、加删导出、改结构体字段 |
| 5 | N 的函数改成写一个捕获变量，或新增效应 | M 必须（写掩码与效应摘要在 N 的接口里） | 与 3 只差一行写入；同时校验 M 的 CALL 值类型（`callValueTypeOf`）变了 |
| 6 | N 新增一个导出，M 用了 `using namespace` 或按名导入 | M 必须（可能产生 `AmbiguousName`） | 新导出与 M 内局部名同名；接口指纹含全部导出名 |
| 7 | 互相导入的一组内任一成员源码变 | 全组必须 | A↔B，改 B 的函数体，A 也失效（一个单位） |
| 8 | 编译器构建指纹、图格式版本、影响前端的选项变 | 全部必须 | 改版本号；列出影响前端的选项并逐个试【选项清单未核】 |
| 9 | 算子语义键版本或特征位变 | 用到它的单位必须 | 测试用 C++ 模块把某算子 `@1.0` 改成 `@1.1`，或改 `mayFault` |
| 10 | C++ 模块 `.cmo` 被替换，或其旁的 `.cml` 声明变 | 导入它的单位必须 | 换 `.cmo` 但 ABI 同；`.cml` 里改一个签名 |
| 11 | 类型驻留布局变 | 编译器构建指纹要覆盖；**文件里不得有** `TypeId`、地址、`attrs` 编号 | 同一缓存在两个进程里以不同类型创建顺序装载，结果与规范 JGIR 一致 |
| 12 | 导出签名里的结构体，其字段引用的另一结构体改了字段 | M 必须 | 接口指纹含可达类型的完整定义，不只含名字 |
| 13 | 泛型模板体改 | N 的接口指纹变，所有请求过它实例的单位必须 | N 的 `f<T>` 被 M 与另一单位各用一次 |
| 14 | M 新要了 N 里的一个泛型实例 | 只改 M 的缓存，N 的缓存不变 | N 的缓存内容散列不随使用方变；两个使用方互换加载顺序，结果同，同键实例装载后只有一份 |
| 15 | 同名模块今天解析到别的文件（新增更靠前的根、`.cmo` 出现） | 必须 | 在更前的搜索根放同名文件 |
| 16 | 文件被截断、校验和不符、写到一半被杀、两个进程同时写 | 必须回退到源码，不得崩溃 | 截断到每个节区边界；先写临时文件再改名的原子性 |
| 17 | 有编译错误的单位 | 不得写缓存；有警告的单位命中时是否重放，**待定** | 待定项见设计稿"待定" |
| 18 | 同一内容的源文件换了路径 | **待定** | 路径在 `ORIG` 与 `IMPT` 里；先定"路径是否进键"再测 |
| 19 | 入口模块 | 不缓存；不读也不写 | 入口改前改后每次从源码编；它的诊断每次都在 |

## 4. 入口代码（integration）

- **查找与装载**：`kernel/core/context/context.cpp:196–215`（目录列表与 `.cmo`/`.cml` 优先）、`725–775`（按候选名循环、`moduleAtPath` 命中已装载模块）、`1056–1114` `loadModuleFrom(name, path, isCmo)`。缓存读取放在 `isCmo == false` 之前，或在 1059 之前先嗅探魔数。
- **模块的阶段**：`kernel/core/module/userdef.cpp:98–171` `compile(till)`，阶段 `None → AST → GCT → Declared → Done`（137–171）；`197` `compileAsLibrary`；`232` `setProgramGraph`；`250` `compileAsProgram`；`279` `exportedFunctions`（接口指纹最近的现成读取）。缓存命中等于跳过前端工作，把单位直接放到 Declared 或 Done。
- **前端接口**：`kernel/include/camel/core/module/source_loader.h:40–114`（`readSource`、`buildConstructionTree`、`declare`、`buildLibrary`、`encodeProgram` 等）；实现在 `compile/src/module_source.cpp:193`（declare）、`212`（buildLibrary）、`453`（encodeProgram）。缓存加载器可做成这个接口的另一个实现，或在 `UserDefinedModule` 前插一步。
- **写出**：目前没有按单位编码的路径，只有整程序的 `compile/src/gir/graph_encode.cpp:887 encodeToRuntimeProgram`（经 `Context::materializeRuntimeProgram`，`context.cpp:1120–1140`，且之前有 `pruneToTheProgram` 剪裁）。单位产出就绪后，写缓存读 `GraphView`（`kernel/graph/gc_graph_view.h`、`draft_view.h`）逐列写出。
- **C++ `.cmo`**：`kernel/core/module/dynamic.cpp:386 loadCmoModule`（`dlopen`、`camel_module_abi_version`）。
- **事实持久化钩子**：`kernel/include/camel/runtime/fact_persist.h:48 portableGraphHash`、`59 PortableFact`、`79 exportFacts`、`98 importFact`；实现 `runtime/fact_persist.cpp:63–145`。**不要把它当缓存的校验量**：它不含 sync 与 order 旁路边、区域结构（只含区域属性）、`writings`，且 `hashStatic`（38–62）对字符串、数组等非枚举对象常量哈希的是槽里的指针值，跨进程不稳定【按读码，未跑】。
- **对象常量编码**：`staticArea()` 的槽值，可编码的类型判断在 `graph_encode.cpp:83–109`，静态槽的规范化约 `758`；函数常量经 `kGraphRefStatic`。现成的"按值编码"范例是 `stdlib/std/gir/json/gir_canonical.cpp`（数字按位、字符串按字节、数组逐元素、函数常量按所指图）。
- **往返的判据**：`kernel/graph/consistency.h:77 firstDifference(GraphView, GraphView)` 与规范 JGIR（`gir_canonical.cpp` 文件头说明了保留与丢弃的内容），写出再装载后两者应相等；规范 JGIR 丢掉位置与名字，所以位置和名字要另测。
- **图编号**：`GraphId` 由 `module.context()->graphIds()` 分配（`module_source.cpp:470`），装载需要换号。

## 5. 风险与先后

顺序：**SSA 先落**（它删掉按名字扫全程序的两张表，按单位编译才成立）；**再三项格式重构**（冻结块格式定下来，缓存才有东西可编码）；**再按单位编译**（第 6 节）；**再缓存**；**最后并行编译**（以单位为粒度，编号在单位内分配，结果与线程调度无关）。

缓存阶段内部：
1. **量收益**：用原型量"解析加分析一个被导入单位"占总用时的比例（今天 `import opt` 多约 120 ms，前端三项优化后会变小），再决定格式做多细。
2. **文件框架与失效**：魔数、头、节区表、校验和、原子写、`IMPT`、接口指纹、第 3 节的失效表。
3. **符号、类型、算子、外部引用、对象常量**这些表的编码与装载映射，不涉及节点记录布局。类型用"模块 + 限定名"，这是最容易出错的一块。
4. **`GRPH` 与节点列、区域与 BRCH 负载**：记录、输入表、旁路边、负载字都在变。按列经 `GraphView` 写出，装载时填 `buildNodeChunks` 的暂存数组；若直接 `memcpy` 记录，必须把记录布局进图格式版本，并等 storage 与 brch-regions 落地后再冻结。

最大的风险：**单位产出与整程序产出必须逐字等价。** 今天没有"一个模块的图"这个现成对象，切分若漏掉一处跨单位的隐式依赖（全局表、构建顺序决定的编号），缓存装载出的程序会和从源码编的不同。所以第 6 节每一步都用同一个判据：按单位编译再装载的程序，与整程序编译的程序，规范 JGIR 的 `firstDifference` 为空，且输出一致。

两处要在做之前向负责人问清：缓存默认开还是关；命中时是否重放警告（第 3 节第 17 行）。路径是否进键也在设计稿的待定里。

## 6. 按单位编译的施工步骤

前提：SSA 已落，`programWriters_` 与 `programValueNames_`（`program.cpp:681–838`、`builder_call.cpp:3490–3516`、`captures.cpp:250–290`）已删；它们是仅有的两条往上的语义通道，不删则一个单位的结果取决于谁导入了它。

今天的结构：全程序一个构建器，`Builder::of(context)`（`program.cpp:224–235`）；`buildFrom`（`program.cpp:1001`）按导入顺序建闭包（`buildModuleBody` 1075），再对全程序链接一次。捕获只从被调往调用方传播；效应与资源的不动点虽是全程序的，但每个函数体只读它的被调；重载决议只往下（`builder_operators.cpp:69–155、361–369`）。所以这些都可以按单位做，结果相同。

1. **每单位一段顶层，不再共用 root。** 锚点：`rootGraph_`、`rootNodeOwners_`/`rootSubGraphOwners_`（`builder.h:244、317`；`program.cpp:238–247`），`buildFrom`/`buildModuleBody`（`program.cpp:1001、1075`）。读数：对一个两模块程序按单位各建一次，每个单位的顶层节点与子图只属于它自己的段，归属表里没有跨单位条目；合起来的程序与整程序编译的规范 JGIR `firstDifference` 为空。
2. **单位内编号，装载时换号。** 锚点：图编号来自每个上下文一个计数器（`builder.cpp:347、366`；`builder_generics.cpp:2681`），所以随构建顺序变。读数：两个互不导入的单位互换构建顺序，各自产出逐字节相同；装载后与整程序编译等价。
3. **按强连通分量链接与求不动点。** 锚点：`linkCaptureSites()`（`program.cpp:1150–1165`、`captures.cpp:350–404`）、`measureInferredResources`（`builder_resources.cpp:1270–1330`）、`settleEffectfulGraphs`（`builder_diagnostics.cpp:1029–1040`）。导入的单位已链接好，只读它们的接口；重载决议无需改。读数：同一个库被两个不同程序导入，库单位的产出逐字节相同；互相导入的一组在同一单位里收敛到与整程序相同的不动点。
4. **泛型实例归请求它的单位。** 锚点：今天归声明模块、全程序一份（`builder_generics.cpp:2485–2510、2688–2696`）。改为键 = 模板实体 + 类型参数，装载时同键合成一份。读数：两个单位各请求 `f<T>` 的同一实例，各自产出里都有，装载后只有一张图；改模板体则两个请求方都重编。
5. **类型、符号、算子表按单位。** 锚点：这些表今天全局共用，`TypeId` 进程内且不复用（`core/type/intern.h` 文件注释）。读数：单位产出里没有 `TypeId`、地址、`attrs` 编号；以不同驻留顺序装载，结果与规范 JGIR 一致（第 3 节第 11 行）。
6. **接口的提取与指纹。** 锚点：`userdef.cpp:279 exportedFunctions` 是现成读取。接口含导出签名（含推断返回类型）、效应摘要、函数传递地用到的模块级值、泛型函数体、导出名与可达类型的完整定义。读数：只改库函数体，指纹不变；改签名、效应、被传递使用的模块级值、泛型体、导出名之一，指纹变（对应第 3 节第 3–6、12、13 行）。

第 1 步到第 6 步全部完成、规范 JGIR 与输出都与整程序编译一致，才进入缓存阶段。
