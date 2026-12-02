# 模块图缓存：交接页

> 状态：草稿。三项格式重构（节点种类已落、分支区域与边在途）全部落进 integration 后定稿；定稿前第 1 节"三枝落地后"一列与第 2 节以落地后的代码为准重核。扩展名按设计第 7 节第 9 步用 `.cmc`，与 C++ 模块的 `.cmo` 分开，不改 `.cmo` 的解析与 dlopen。

## 0. 定下的方案（负责人 12-02 晚）

设计正本：`docs/design/module-cache/README.cn.md`（初心、方案、失效、读写、调试与测试）。下面是摘要。

取代设计稿 4.5–4.8 的"按模块切段、装载后再接线"：

1. **缓存单位是一个模块连同它导入的全部模块的链接后整图**（整闭包快照），就是编译实际产出的那份，装载回来即可执行，不需要从公共 `__root__` 里切出单个模块，也不需要装载后再链接。
2. **改了自己的模块时，以它所导入模块的快照为底子**，只从源码编译这个模块并在底子上增量链接（被导入的模块不依赖导入方，追加一个模块只需算它自己的那部分；互相导入的一组本来就在同一份快照里）。第一版：导入多份快照时取闭包最大的一份作底子，其余从源码编译；多份快照的合并（同模块同源码散列只留一份）以后再做。
3. **失效键**：闭包里每个源文件的散列、编译器构建标识与图格式版本（放进魔数，格式一变整体作废）、影响前端的选项、C++ 模块的算子签名与语义键。**检查学 Python 的默认做法**：先比修改时间与大小，变了才算内容散列；每个文件微秒级。
4. **写缓存只在未命中时发生，放到后台线程**：快照与冻结图不可变，写时不加锁；写的期间持有这批图不让回收器收走（与"值要有根"同一类事，开头就设计好）；先写临时文件再原子改名，写不进去就静默放弃；程序很快结束时退出前最多等一个很短的上限，超了就放弃、删临时文件。
5. **一个命令行开关同时关掉读和写**（不新设环境变量）；失效键里的编译器标识用二进制本身的构建指纹（build-info 的修订号、未提交改动、源码指纹、选项散列），开发编译器时每次重编都让旧快照作废；命中时重放编译期警告；`--time-phases` 写明命中与否；测试默认不用共享缓存；论文读数在缓存已热的状态下量，meta 记缓存状态，冷启动列分有无缓存两种。
6. **第一步是原型量收益**：解析加分析被导入模块占一次运行的多少（今天导入 `opt` 多约 120 ms，前端三项优化做完后会变小），按这个数决定做多细。

下面第 1–5 节是三项格式重构前的现状与设计稿差异的核对，仍然有用（文件里各表的编码、类型按"模块 + 限定名"、对象常量编码、往返判据）；其中关于按模块切段与接线的风险，在上面的方案下不再适用。

读者：要在三项格式重构之后实现模块图缓存的施工 AI。先读本页，再读 `docs/design/graph-model/README.cn.md` 的 4.1、4.5–4.8、第 7 节第 9 步与 R7/R11/R13。

依据：只读 git，未构建、未运行。`integration` 取自 `ac2c7bdaf5`；`dm/core-node-kinds` 已在 integration（合并提交 `7e0451f7c4`）；`dm/core-brch-regions`、`dm/core-edges-s3` 取自各自远端头。`dm/core-edges-storage` 不在 GitHub 上，下文关于它的描述来自派工说明，**没有对照代码**。标【不确定】的是我没能核实的。设计稿写于 10-14，格式此后变过。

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

## 2. 设计稿 4.5–4.8 里已过时的地方

| 设计稿说 | 现状 / 三枝之后 |
|---|---|
| 节点 16 字节，一整段数组，不存偏移（4.1、4.4） | 28 字节，256 节点一块，块内偏移。4.4 的字节数估算整体失效 |
| 输入表项 2 字节，16 位寻址，上限 65,535（R4） | 输入表项 u32，节点号 u32。`graph-store/README.cn.md` 已写"编号一律 32 位"。文件里节点号该用几位要先定 |
| 负载区 4 字节字；FILL、ACCS、JOIN、LOOP 的引用表下标负载 | 8 字节字；FILL、ACCS、JOIN 没有了；LOOP 不引用图；新增 EACH、BIND、GATE |
| 三组输入 norm/with/ctrl | 现在 norm/with/ctrl 加旁路 sync/order；edges-s3 后无 ctrl；storage 后四组并进一张表 |
| BRCH 与 JOIN 配对，臂是（臂头，臂尾） | 臂是区域；JOIN 退役 |
| DREF | 已不在图里，是建图器自己的标记（`compile/gir/draft_graph_builder.h`） |
| 分支臂、循环子图是独立图块（4.6 第一行） | 臂与循环体是区域，缓存里是区域表，不是图块 |
| 4.6：缓存里是"已做完捕获接线"的形态 | 与第 7 节第 8 步的状态不符：捕获接线挪到了链接步，是全程序不动点（`compile/src/gir/captures.cpp`），效应摘要的不动点也在链接步。缓存只能存**链接前**的形态，装载后仍要链接。"不做分析"打折扣【按状态表与 `builder_calls.cpp:193` 判断，未跑】 |
| ENTS/ROOT：每模块一段顶层 root | 实际所有模块建在同一张 `__root__` 上，实体就是 root 上的节点（`topLevelValues_` 记归属），跨模块按需建。没有可直接取出的"模块段"，要自己划出 |
| 同一缓存扩展名：4.5 靠魔数区分 `.cmo`；第 7 节第 9 步写 `.cmc` | **设计稿自相矛盾，先定。** 解析时 `.cmo` 优先于 `.cml`（`context.cpp:205–208`），`isCmo` 一律走 `dlopen`（`context.cpp:1059`、`dynamic.cpp:386`），且 `.cml` 与 `.cmo` 同名并列表示声明模块（`context.cpp:1067–1097`）。缓存若叫 `.cmo`，这三处都要改；叫 `.cmc` 则解析表要加一种 |
| 派生量是否进缓存 | `liftedFrom`：只有运行时的 lift 会写，前端编码明确不写（`graph_encode.cpp:481`），不会进缓存。`tangentArgs`：只有规则展开写，前端产物恒为 0。写掩码：**前端写**（`builder_calls.cpp:194`），今天存在 `GCFuncRef::reserved`；若按说明作为派生量删掉，装载后在链接步重算，否则它依赖被调函数体，必须进接口指纹（见 3 的第 5 行）。"门已溶解"标志：在 integration、两枝与 node-kinds 的 `graph.h` 里都找不到，【不确定指的是哪个字段】 |
| 4.7 第 5 条：算子存在且签名相同 | 今天算子还有语义键 `protocol:name@主.次` 与特征位（`OperatorTable::key`、`operatorTraitBits`），进了 `portableGraphHash`（`fact_persist.cpp:93–98`）。4.7 没写 |
| TYPS：每项是构造子加操作数 | `TypeId` 进程内、不复用；具名结构体的键含声明序号，一个组件不在表里时键用地址（`core/type/intern.h` 文件注释）；函数类型的键含形参名；另有类型变量、类型函数、枚举实例、Map/Set 实例。TYPS 必须用"模块 + 限定名"而不是序号，并先让所有组件驻留 |
| 4.8 第 4 步"全程序的实例表" | 实例由建图器在使用处实例化（`builder.cpp` 的 `instantiateGeneric*`），每组类型一张图、挂在声明它的图下（第 6 步状态）；没有独立的实例表，要新建或从 root 上读出 |

## 3. 失效条件与测试表

"必须"指缓存必须失效，"不得"指必须命中。测试都用三模块链 K ← N ← M（M 导入 N，N 导入 K）。

| # | 变化 | 结果 | 测试思路 |
|---|---|---|---|
| 1 | M 源文件只改注释或空白 | 必须（按内容散列） | 改注释后第二次运行未命中；位置表更新 |
| 2 | M 只改修改时间 | 不得 | `touch` 后命中，且不重算解析 |
| 3 | N 改函数体，导出签名、捕获、效应均不变 | M 不得 | N 改后 M 命中，N 未命中；程序结果随 N 改变 |
| 4 | N 的导出签名或导出类型变 | M 必须；K 不得 | 逐一试：改形参类型、加删导出、改结构体字段 |
| 5 | N 的函数改成写一个捕获变量，或新增效应 | M 必须（写掩码与效应摘要依赖被调体） | 与 3 只差一行写入；同时校验 M 的 CALL 值类型（`callValueTypeOf`）变了 |
| 6 | N 新增一个导出，M 用了 `using namespace` 或按名导入 | M 必须（可能产生 `AmbiguousName`） | 新导出与 M 内局部名同名；保守做法是接口指纹含全部导出名 |
| 7 | 互相导入组内任一成员源码变 | 全组必须 | A↔B，改 B 的函数体，A 也失效（4.7 第 4 条） |
| 8 | 编译器构建标识、模型版本、选项摘要变 | 全部必须 | 改版本号；列出影响前端的选项并逐个试【选项清单我没核】 |
| 9 | 算子语义键版本或特征位变（设计稿没有） | 必须 | 测试用 C++ 模块把某算子 `@1.0` 改成 `@1.1`，或改 `mayFault` |
| 10 | C++ 模块 `.cmo` 被替换，或其旁的 `.cml` 声明变 | 导入它的模块必须 | 换 `.cmo` 但 ABI 同；`.cml` 里改一个签名 |
| 11 | 类型驻留布局变（设计稿没有） | 编译器构建标识要覆盖；**运行时**要保证文件里没有 `TypeId`、地址、`attrs` 编号 | 同一缓存在两个进程里以不同类型创建顺序装载（先驻留无关类型再装载），结果与规范 JGIR 一致 |
| 12 | 导出签名里的结构体，其字段引用的另一结构体改了字段 | M 必须 | 接口指纹要含可达类型的完整定义，不只含名字 |
| 13 | 泛型模板体改 | 它的所有实例必须失效，各使用方必须失效 | N 的 `f<T>` 被 M 与另一模块各用一次 |
| 14 | M 新要了 N 缓存里没有的实例 | N 的缓存按设计要被改写（实例归声明模块） | 看 N 缓存的内容散列是否随使用方变；并发写与加载顺序无关（两个使用方互换顺序，结果同） |
| 15 | 同名模块今天解析到别的文件（新增更靠前的根、`.cmo` 出现） | 必须（4.7 第 3 条） | 在更前的搜索根放同名文件 |
| 16 | 文件被截断、校验和不符、写到一半被杀、两个进程同时写 | 必须回退到源码，不得崩溃 | 截断到每个节区边界；先写临时文件再改名的原子性 |
| 17 | 有编译错误的模块 | 不得写缓存；警告不重放 | M 带一个警告，第二次运行没有它（设计问题 Q5）【是否接受要问】 |
| 18 | 同一内容的源文件换了路径 | 设计稿没说；路径在 `ORIG` 与 `IMPT` 里 | 先定"路径是否进键"，再测 |

## 4. 入口代码（integration）

- **查找与装载**：`kernel/core/context/context.cpp:196–215`（目录列表与 `.cmo`/`.cml` 优先）、`725–775`（按候选名循环、`moduleAtPath` 命中已装载模块）、`1056–1114` `loadModuleFrom(name, path, isCmo)`。缓存读取放在 `isCmo == false` 之前，或在 1059 之前先嗅探魔数。
- **模块的阶段**：`kernel/core/module/userdef.cpp:98–171` `compile(till)`，阶段 `None → AST → GCT → Declared → Done`（137–171）；`197` `compileAsLibrary`；`232` `setProgramGraph`；`250` `compileAsProgram`；`279` `exportedFunctions`（接口指纹最近的现成读取）。缓存命中等于跳过 AST、GCT、Declared、Done 的前端工作，把模块直接放到 Declared 或 Done。
- **前端接口**：`kernel/include/camel/core/module/source_loader.h:40–114`（`readSource`、`buildConstructionTree`、`declare`、`buildLibrary`、`encodeProgram` 等）；实现在 `compile/src/module_source.cpp:193`（declare）、`212`（buildLibrary）、`453`（encodeProgram）。**一个缓存加载器可以做成这个接口的另一个实现**，或在 `UserDefinedModule` 前插一步。
- **写出**：目前没有按模块编码的路径，只有整程序的 `compile/src/gir/graph_encode.cpp:887 encodeToRuntimeProgram`（经 `Context::materializeRuntimeProgram`，`context.cpp:1120–1140`，且之前有 `pruneToTheProgram` 剪裁）。写缓存要么按模块调用前端编码（需要新的 root 切分），要么读 `GraphView`（`kernel/graph/gc_graph_view.h`、`draft_view.h`）逐列写出。
- **C++ `.cmo`**：`kernel/core/module/dynamic.cpp:386 loadCmoModule`（`dlopen`、`camel_module_abi_version`）。
- **事实持久化钩子**：`kernel/include/camel/runtime/fact_persist.h:48 portableGraphHash`、`59 PortableFact`、`79 exportFacts`、`98 importFact`；实现 `runtime/fact_persist.cpp:63–145`。**不要把它当缓存的校验量**：它不含 sync 与 order 旁路边、区域结构（只含区域属性）、`writings`，且 `hashStatic`（38–62）对字符串、数组等非枚举对象常量哈希的是槽里的指针值，跨进程不稳定【按读码，未跑】。
- **对象常量编码**：`staticArea()` 的槽值，可编码的类型判断在 `graph_encode.cpp:83–109`，静态槽的规范化约 `758`；函数常量经 `kGraphRefStatic`。现成的"按值编码"范例是 `stdlib/std/gir/json/gir_canonical.cpp`（数字按位、字符串按字节、数组逐元素、函数常量按所指图）。
- **往返的判据**：`kernel/graph/consistency.h:77 firstDifference(GraphView, GraphView)` 与规范 JGIR（`gir_canonical.cpp` 文件头说明了保留与丢弃的内容），写出再装载后两者应相等；规范 JGIR 丢掉位置与名字，所以位置和名字要另测。
- **图编号**：`GraphId` 由 `module.context()->graphIds()` 分配（`module_source.cpp:470`），装载需要换号。

## 5. 风险与先后

先做、不依赖三项重构：
1. **量收益**（设计 9 节问题 7 要求第一件事）：用只做 4.8 第 1–5 小步的原型，量"解析加分析一个被导入模块"占总用时的比例，再决定格式做多细。
2. **文件框架与失效**：魔数、头、节区表、校验和、原子写、`IMPT`、接口指纹、失效表（上面第 3 节）。先定 `.cmc` 还是 `.cmo`。
3. **符号、类型、算子、外部引用、对象常量**这些表的编码与装载映射：不涉及节点记录布局。类型要用"模块 + 限定名"，这是最容易出错的一块（`TypeId` 与具名结构体的序号都是进程内的）。

等三项重构落地后做：
4. **`GRPH` 与节点列的编码**：记录、输入表、旁路边、负载字都在变。建议按列经 `GraphView` 写出，装载时填 `buildNodeChunks` 的暂存数组；若直接 `memcpy` 记录，必须把记录布局进模型版本，storage 枝落地后再冻结。
5. **区域与 BRCH 负载**：等 brch-regions 合入。

最大的结构风险：**没有"一个模块的图"这个现成对象。** 所有模块建在同一张 root 上、跨模块按需建、链接是全程序不动点、编码是整程序一次（见第 2 节后几行）。先做一个小实验：不跑链接，从一个已建完的两模块程序里把其中一个模块的函数图与 root 节点切出来，看能否闭合。切不干净时，4.8 第 7–8 步的"追加 root 再接线"要重写。

另几处要提前问：泛型实例缓存归谁（3 的第 14 行，会让 N 的缓存随使用方变化）；失败与警告是否重放；路径是否进键。
