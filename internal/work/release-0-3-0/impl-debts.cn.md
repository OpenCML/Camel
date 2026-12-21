# 0.3.0 文档整理后的实现欠账与裁定带出的代码改动

用途：0.3.0 的文档（原则、参考、设计组、internals）已按目标设计写定，本页列出代码与它们不一致、要施工的地方，供排进本周计划第 3、4 档。每条转成一张 backlog 卡（或并进已有的卡），按"挡别的活／用户可见／内部整理"排先后；判据只要钉住新语义的最少用例。依据一律以 `docs/design/release/` 为准，原则节号是 16 节的新号（对照见 `docs/design-principles-log.cn.md` 末几条）。

## 一、裁定带出的代码改动（依据：`docs/design-principles-log.cn.md` 中 2026-12-21 各条）

1. **遍按类型认**（原则 10.1）：原生实现一律 `native func … from 'uri'`；流水线按类型 `(f: F) => F!` 认遍，不查算子表、不另设语法；无体又无 `from` 是编译错误。`std.cml` 里的遍声明改成这一种写法。
2. **`Ref<T>` 退役，引用一律 `T&`**（3.3、3.5）：命名的引用类型 `type X& = T`、`type X&`、`type X& of P`，用到处只写名字（`c: Counter`，写 `Counter&` 是错误）；匿名 `T&` 按结构比较。
3. **引用的状态里不放引用**（3.3）：`type X& = T` 的 `T` 不得含引用（含捕获引用的闭包），在声明与写入处静态检查。
4. **读图只交出事实**（11.3）：块外读图的函数收函数值、交回普通值（带 `uses graph`），不交出节点身份；节点与匹配只活在规则与 `edit` 块里；`Node<T>` 与 `Node of Graph` 是同一种节点身份类型（11.2）。
5. **`edit` 块按草稿是什么来写**（3.5、11.3）：值用 `=` 与路径赋值，句柄用调用；`:=` 是句柄上一句的 `edit`，根必须是句柄；块体在 `try` 里调用，对已关闭的草稿操作是故障。
6. **赋值是语句，没有值**（3.5）：`x = e`、`x.f = e`、`r := v`、`a op= b` 嵌在表达式里是编译错误。
7. **字面量数组的长度进类型，常量下标越界是编译错误**（7.1）。
8. **`static for` 可以按 `enum` 的变体展开**（7.6）；`fields T` 作用于 `enum` 给出变体表。
9. **尖括号里的值实参写 `const <表达式>`**（6.4、7.6），不带 `const` 的一律按类型读。
10. **`...` 表示"把一串东西放进这个位置"**（4.4）：类型参数列表是包，实参列表是展开，字面量或一轮的值是摊开（`JOIN`）。
11. **推导式总交出数组，`collect` 是体为 `[x for x in s]` 的普通库函数**（4.2、5.4）；`s as T[]` 只是给期望类型，不另成机制；重复交出什么由位置的期望类型决定，没有时跟着迭代空间走。
12. **`each` 的故障与轮的开始**（4.2）：报结果序列里编号最小位置的故障；结局还可能影响被要求结果的轮都算被要求；结果确定后不再开新轮，被放弃的轮停在节点。
13. **`LOOP` 改写成 `EACH` 的条件加上故障**（4.2）：各轮互不冲突，并且各轮不写资源，或不会故障且已知终止。
14. **语句位置交出带效应的流而无人消费是带位置的诊断**（3.1、5.3）；读过就没的来源被消费不止一处时编译期警告。
15. **无体的类型函数没有模块回答时，在用到处报 `TypeFunctionNotApplicable`**（7.6）。
16. **`map`、`filter` 是用 `each` 写的库函数**，元素函数可以带效应（4.2）；`xs->map<f>` 的 `f` 是 `with` 参数（6.4）。
17. **类型装饰器三种形式**（9.1）：已在 C-1216-343 施工（D-1221-64），此处只记。
18. **变换遇到 `each arrived`、`->first`、流点名拒绝**；调用代码未知的函数值先按候选去函数化，候选也未知才拒绝（12.1）。
19. **资源与效应细则**（3.3、3.4）：经调用进入另一个 `atomic` 块，编译期可知时是编译错误、经函数值时是故障；资源推断按编译单位求不动点；导出函数推出的资源与记下的接口不同由工具报告。
20. **代码与测试里的原则节号**：0.3.0 切换那一笔里按 16 节新号一次换掉（对照表由决策者给出，脚本替换），此前不动。

## 二、文档整理中查出的实现欠账（94 条，按组）


设计已定、代码没跟上。按模块分组，已去重；路径给要紧的几处，细节见各组报告。

### 图模型、存储、事实、提交（内核）

1. 函数值仍是 `{Program*, GraphId, 闭包}`，没有环境表与按名字的引用；计划按图版本缓存、事实戳按 `GraphId`；单位装载时仍重新分配 `GraphId`（`src/compile/src/module_source.cpp`、`gir/graph_encode.cpp`）。
2. 图上存了来历：引用表角色 `kGraphRefNested`/`kGraphRefLineage`、`typeSpecializationRoot_`、`outerGraphId_`、节点 `tangentArgs`、标志 `macro`/`constant`/`staticHold`。
3. 区域出口 `GATE` 的数据输入与同步前驱两种写法不一致，实现按"数据输入"取。
4. 捕获端口绑定来源节点而非"模块 + 名字"；全程序一个建图器、一张 `__root__`，不是各单位顶层段拼接（`src/compile/src/gir/builder.h`、`program.cpp`）。
5. `graph::tags(n)` 交出拼好的文本，应是值；`std::cml` 按名字拒绝 `EACH`。
6. 读与它之前最近一次写之间只有顺序边，应为同步边（12-06）；顺序边不传故障，后果是写出故障后之后的读照样执行。
7. 节点值类型不是重复节点交付形式的唯一来源（12-13）；`collect` 按"值类型为数组的 `EACH`"落成（`s as T[]`）也没有。
8. `GCNode` 的 `withOff`/`syncOff`/`orderOff` 为 16 位，单节点至多 65535 个输入（`src/kernel/include/camel/runtime/graph.h`）。
9. 效应与资源分析不止一套：`src/compile/src/gir/effect_analysis.cpp`、`builder_resources.cpp`、`src/kernel/runtime/effects.cpp`、`effect_walk_detail.h`、`core_facts.cpp`、`resources.cpp`（`FootprintWalk`、`bodySignature`、`CommitCheckWalks`）、`std::cml` 的不动点、`nodeHasEffect`、`effectStandingOf`；守卫 `check-effect-facts.mjs` 基线 0 看不见这些并行走图。
10. "是不是语句"现有四处（`graph_placement.h`、`runtime/graph.cpp#is_chain_statement`、`facts.cpp#nodeIsStatement`、`draft.h#occupiesChainPlace`、`draft_inline.cpp#isValueOnly`），"可能出故障"也有多处（`nodeMayFault`、`castMayFault`、`read.cpp#mayFaultKernel`、`cuda.cpp#programMayFault`），没收口为事实层一个答案。
11. `GraphView` 不是唯一读面（内核约 49、`src/stdlib` 约 159、`src/compile` 约 20 个文件直接读 `GCGraph`/`GraphDraft`），`check-edge-kind-layer.mjs` 基线 49 未清零。
12. 草稿不是"基版本加覆盖层"：`GraphDraft::decode` 整张解码、提交整图重编码；`draft_graph_builder.h` 另一条路径。
13. 版本对象里还有派生数据：`GCOperBody::op`、`GCUseIndex`、`canonical.cpp` 与 `writings.cpp` 自带缓存。
14. 溯源只做一半：记录不带"哪个遍"，没有沿版本链读回的函数，调试器与后端回映未接（`src/kernel/execute/pass.cpp`）。
15. 提交里 `normalizeChainPlaces`、`dissolveUnorderedGates`、`rehomeOrderEdges` 不在事实层，依赖第 10 条收口。
16. 一致性检查不覆盖源码位置与草稿死位（仅记）。

### 重复、流、并行调度（`repetition/`、`streams/`、`std::prl`）

17. `find`/`race` 关键字退役，改 `each arrived`、`->first`；`yield` 语句与关键字、生成器语法退役；`each`、`each arrived` 作关键字构造、`each … by`、`merge`、`segments`、`followed_by`、流终值、`iterate`、`flatten`、`last_or`、`first_of`、数组 `scan` 都没有；`reduce` 换成 `fold`/`pairwise_fold`；`para.cml` 还有 `unordered_foreach`、`unordered_reduce`。
18. `LOOP` 的值要改成各轮之后状态的序列（不含初始状态）；`fold` 数组重载写成 `loop … for x in xs`，应按流遍历、`->collect->last_or<init>`；库 `find`/`any`/`all` 重复声明于 `array.cml` 与前奏。
19. 程序写的 `each` 一律是 `EACH` 但轮间不带先后（应去掉 `unordered` 位，显式 `each` 保持 `EACH`）；`EACH` 体里的写被提交检查拒绝；体的值是 `void` 的 `each` 被拒；几个迭代空间被建成 `zip` 物化；区间被物化。
20. 12-21 新裁定：推导式要建成 `LOOP`（现仍可建成 `EACH`）；`LOOP` 改写成 `EACH` 的优化要加故障条件（且这条优化现在不存在，`vmap` 遇 `LOOP` 直接拒绝，求导不认 `EACH`）；`each` 的轮按"被要求"开始、结果确定后不再开新轮、放弃停在节点、故障报编号最小位置；`map`、`filter` 的元素函数不再要求 `pure`（`map`/`filter` 现用推导式写，应用 `each`）。
21. 12-21 诊断：带效应的流在语句位置无人消费的带位置诊断；`TypeFunctionNotApplicable`（无体类型函数用到处报）。
22. 流的值仍是步进函数加线性检查，设计是出口为流的区域；`attempt` 对流不逐位置隔离，设计是 `try` 得 `T!..`；读文件、标准输入的来源与"读即取走"警告没有。
23. `each … by`：计划里没有路由表示（`fork_points.h` 头注称待做），`StreamAnswer` 无 `Pending`，按键子流的活动与"读空的子流暂停那一轮"未实现。
24. `...` 的解析与类型规则、`JOIN` 节点、区域出口摊开标记、拉取协议子活动与最后一段活动替换、`concat` 算子、融合与尾展开两个遍；本构建对还不能摊开的操作数报 `ArrayLiteralSpreadNotSequence`，范围、字符串、开区间都要接上。
25. `std::prl`：P>1 走 Taskflow 节点遍历加字节码交接，不是设计的"一份镜像、每线程一个解释器、记号与工作窃取"（`taskflow.cpp`、`handoff.cpp`、`work_pool.cpp` 无使用者、`gotovm.cpp` 里 `FORK`/`JOINCHAIN`/`ENDCHAIN`/`ATOMICLOCK` 未写）；仍有逐节点求值器与回调函数值的算子（`:mark/isolate`、`time:timed`、`taskflow.h`）、`bytecode=false`、`linear=true` 及 `diag`、`segments`、`gc_stats`、`wait_stats`、`blocking_leaves`、`clock` 等多余参数。
26. `std::prl` 粒度与调度：多条规则与环境变量 `CAMEL_TF_FANOUT_ALL`、`EACH` 一次性固定块数而非惰性二分、含别的重复或尾调用的 `EACH` 整个线性执行、`collect`/`keep` 出故障后不停止开新轮、没有取消、执行计划运行中按需建；记号带故障域与已开调用数、`jit` 参数未做。
27. 驻留执行没有实现（先跑记号、原子"正在执行"标记、扇出共享缓冲与读位置、流水）；`std::nvm` 里 `WalkAnswer`、`loop_frame.h#throwEachOverStream` 的注释与文案已过时。
28. `ExecLoop::Join::First`/`Fastest` 枚举与 `loop_frame.h`、`taskflow.cpp` 里的对应分支无生产者，应删。
29. ONNX 导出的 `EACH` 只接受 `collect` 与数组空间；`onnx/exporter.cpp` 自带一份依赖遍历。

### 故障、值与内存、执行关系与各后端

30. 故障：`std::prl`（`taskflow.cpp`）与 `std::macro`（`eval.cpp`）仍以 `RuntimeFault` 异常处理，没有 `FaultState`、"依赖者跳过、独立工作照常"；JIT 靠退回解释器续；有帧 JIT 代码遇故障以异常向外展开，独立节点不执行，与 `std::nvm` 在有效应程序上可能不同（需用带效应有帧 JIT 用例差分，`trampoline.cpp`、`gotovm.cpp#handTailJitFaultToCaller`）。
31. `try` 块"边界内启动的段汇合前已做完"依赖第 25 条；`PassNeedsExtraction` 的注释（`base.h#GraphIRPass::acceptsWritings`）与行为不符。
32. 环境表失效是进程级代数（`environmentTableEpoch`），设计要求只重链读过被换绑定的部分（`exec_plan_store.cpp`）。
33. 前驱列举（`graph_runtime_support.h`）在 `std` 块，内核 `draft_outline.cpp` 与编译器 `builder_diagnostics.cpp` 向上引用，需核引用守卫基线，必要时下移到内核。
34. 值与内存仍是迁移中间态：默认 MarkSweep 追踪，设计是全面计数、值不移动（`mm.h#CollectorMode`、`gen.cpp`、`Object::updateRefs`）；值的分配器仍返回追踪堆（`make.cpp#valueAllocator`）；帧与图类对象仍继承 `Object`；数组第二个名字仍复制（`Array::shareForSecondName`）；"按种类标共享"只有 prl 一处借用 `updateRefs`；句柄命名与形态（`rt::`、`Fn<R(A...)>`）；外部对象释放仍走收集器延迟队列；分配器头仍记总大小。
35. JIT：`jit` 与 `#jit` 目标事实的关系见二第 35 条；经函数值的尾调用不是尾调用（`exec_plan.h`、字节码 `TAIL`、节点虚拟机）；浮点除零在解释器与生成程序里仍是故障。
36. 生成的 C++ 程序仍包含 `camel/standalone/heap.h`；`std::cpp` 转译遍读到的计划对"遍后图版本"是否总是新的，需确认；`std::cpp` 的封闭程序与运行时实例化是否都按"另链编译器"处理，未逐项核。
37. `std::macro`：递归计数与每次调用的原生栈嵌套、自己的一份求值器、`JOIN` 被拒、变换在 `std::macro` 阶段收集全部拒绝且拒绝是注册的诊断。
38. tiles：设备程序应是段图版本上的目标事实，由计划在链接时选用，现缓存在进程内 `codegen_cache`（`module.cpp`、`codegen_cache.cpp`）；`--devices cpu` 或无卡时"链接到段图本身"现由运行内核判断。
39. 张量：`signatures/tensor.cml` 与 `tensor.cml` 两处签名需对齐；`catalog.cpp` 中"登记次序即重载次序"需测试钉住；`test::test_index_eval` 登记时无检查。

### 资源与效应系统（`evaluation/`）

40. `var` 形参仍被当作资源（`ResourceClass::Variable`），`pure` 加 `var` 形参报错；`exclusive` 仍在，应取消，几次访问连在一起写 `do atomic`（12-08）。
41. 修饰词的等式只有 `commute` 读；`observed` 没有"不能被读、不进资源集"的落地且要改成被动语义（12-06）；`cancellable` 一类已无；资源效应系统按 12-08 从底层重构（四种写法、资源泛型处处成立、`uses only`、规律属于写操作）。
42. 提交的冲突有序是逐对比较并有豁免，不是按资源的一次前向数据流；规则引擎有删除保护开关 `protect_order`、`protect_faults`。
43. `panic` 写在有函数体的函数上不报错且被打印进函数类型；退役诊断 `CapturedVarWrittenAfterTheClosure`、`CapturedVarHandedToVarParameter` 还在；`HandleTypeNotNominal` 随 `#resource` 一起改。
44. 资源推断是全程序轮转求不动点，不按单位；导出函数资源变化的工具报告没有；第三方漏声明只是一行 WARN 日志；资源表示 `resource_set.h` 只被一处用，其余用旧 `resource_semantics.h`。
45. 引用类型相关（12-09、12-11）都未落地：`type X&`、`of`、`ref(v)`、`resource type` 取代 `#resource`、读即取走、不逃逸引用由 `std::opt` 一个遍改写成值的连线、`edit d from f` 与 `put`、`:=`。
46. `bench::timeit` 在 `perf` 模块、注释写 `bench`；`print` 之外的调试观察与 `time::timed` 的关系；`debug::print`、`debug::channel` 的声明与资源（`print` 交回第一个实参而非 `void`）。
47. 过时注释：`builder_diagnostics.cpp` 里区域 `GATE` 当普通输入、`builder_resources.cpp` 里的 `var` 单元与 `recordWrite`。

### 前端与类型检查

48. 建图器没有改成只读检查器记录：`selected`、`binding`、`loop`、`each`、`unpack`、`narrowing`、`pending` 在 `src/compile/src/gir` 里没有读者，建图器仍自己选重载、查名字、推类型，`expectedValueType_` 通道仍在。
49. 检查器只报三条诊断，其余类型错误、重载不适用/歧义、实例化失败仍在建图器报，两层都报的没各留一处。
50. 泛型：实例在建图器里按结构扫描找（`builder_generics.cpp#instantiateGeneric`）而不走 `InstanceTable`；实例表线性扫描；装载时按键合并与同键一致性检查没有；泛型求解一部分仍在建图器；检查器发起实例的覆盖不全；实例按计数截断（`kMaxOpenInstancesOfOne = 8`）；泛型函数值与泛型函数类型整套没有。
51. 捕获检查未覆盖 norm 形参、`constas`、`with` 头、开放秩的体；名字阶段之后建图器与 GCT 仍各走自己的作用域链，检查器还镜像一份；函数类型的唯一主人仍不是检查器（`OpenFunctionType`）；全程序分析仍由建图器驱动，未成独立阶段。
52. 候选按函数体能否编过来挑（SFINAE），设计是只按签名与 `when`；声明处 `when` 重叠检查靠枚举；`static error`、含 `match type`/`static for` 实例的自动内联、字段名由编译期值另算的推导式 `[n]: e` 没有；"导出的非泛型函数必须写返回类型"没有诊断；前端没有独立类型检查阶段。
53. 类型层：`tree_leaves` 仍是建图器按 URI 识别的内建、`#leaf` 不是 `tree` 库的普通标签；高阶类型函数、类型函数收编译期值实参、`merge`/`omit` 类型函数没有；C++ 多出原语 `Tangent`、`AuxOf`、`HeadOf`、`RestOf`、`Jvp`、`Vmap`；类型函数登记表以裸名为键、结果不缓存；函数类型驻留键含参数名、"开放签名"仍在、97 条计算签名仍在 C++。
54. 过程痕迹与过时头注：`typecheck/type_checker.cpp` 文件头、`overload.h`/`*_oracle.h` 的阶段代号 `S2`/`S4`、迁移期探针 `instance_probe.h`、`typecheck.instance.*` 计数、`builder.h` 类注释；`typecheck`、`name` 命名空间未在别名头登记。
55. 构建强制不到包含路径（并集根 `CAMEL_LAYOUT_TRANSITIONAL_ROOTS`），基线内仍有三类债务；`src/stdlib` 十多个文件包含 `camel/compile/…` 头，`.cmo` 的二进制接口仍是 C++ 对象。

### 算子、数组、数值

56. 登记仍有按项分开的多张表（`OperatorTable` 十几个入口转发进 `ops::Registry`），`panic` 未进记录，故障种类表仍在记录上，记录上有 `relativeCost`；纯度仍写在 116 处 `/// @pure` 注释里；URI 语法不一致；默认打印显示 URI；签名在 C++ 里另有一份（`StaticFuncTypeResolver`）。
57. 原语声明仍是约 235 处 `#op` 加无体声明，未迁到 `native func … from`；加速内核改为私有 `native func` 加 `#impl(f)`；`cast` 仍对外可见且一律 `panic`；`softmax` 等 `tensor:` 原子的定义来源仍是旧的一套；没有 `camel check-module`，"返回时比一次类型标识"没找到，旧表入口没有"加载完成后拒绝登记"。
58. 浮点与复数除零仍是故障（应按 IEEE）；整数加减乘依赖有符号溢出、整数 `^` 经 `double`；`shl`/`shr` 缺 `panic`；整数类型只有 `i32`/`i64`（缺 `i8`、`i16`、`u8` 至 `u64`）；`epsilon` 定义与名字不统一；矩阵乘依赖运行时能否找到 OpenBLAS；后端有无 `safe_fp` 参数与设计不一致；数值语义按 f32 写一份。
59. `nondeterministic` 没有算子一侧；归约律的 `Unordered` 读作"自带 reassociate"，违反"模块不替调用者扩大许可"。
60. 数组：程序的值仍由会移动的分代 GC 回收，设计是计数；前端建图时插复制与原地形式，设计是内存规划在执行计划里决定；路径赋值未落成 `put`，多维路径赋值 `v[i, j] = e` 未处理。
61. 下标按写法分派而非按值的类型；`Range` 只落一半（`range(a, b, s)` 仍造数组，开放区间只在下标里能写，缺终点只有运行时故障）；`map`、`filter`、`sort` 沿第一维的语义没落地。
62. 常量下标越界没有编译期错误；空数组字面量作循环初值不报错；维度名与变量同名没有检查；`TensorDimensionMismatch` 等旧名残留。
63. DLPack 只收七种元素类型、只 CPU、只连续；GIL 释放、Python 回调队列与泛型 `export func` 实例化没做；纯数据判据有多份实现。

### 标签、模块、缓存、流水线、命令行、测试、宿主

64. `#op`、`#resource` 要换成 `native func … from 'uri'` 与引用类型；`#accelerated` 若已有要改 `#impl`；`#nondeterministic` 作声明标签；`#vmap` 声明缺（见二第 36 条）；从 Camel 读声明标签（`match type`、`fields`）未实现，`Position::Param` 未写。
65. 模块缓存只能缓存"只有函数的单位"：没有顶层段与泛型实例，有顶层值或编译规则的单位不读不写，带 `#impl` 函数体或宏的单位不写缓存；带警告的单位读不回；`importsFingerprint` 只含直接导入；互相导入的模块不合成一个单位；没有"接口"对象，指纹只覆盖导出函数图。
66. 同一程序里两个同名单位不写缓存；模块的名字取导入时的写法而非文件名；导入候选名仍有回退；装载时的实例合并与"同键内容不同则拒绝装载"没有。
67. 标准库预生成缓存没有；"一个单位一个建图器、按单位求不动点、一个进程一个单位只编一次"没做（`compileAsProgram` 与 `compileAsLibrary` 另编，图号全程序一个计数器）；缓存的失效测试表要含"排布事实变了"一行。
68. 命令行与流水线：`.opencmlrc`、`--arg`、`--result`、环境变量、`inspect` 等（audits `pipeline` 第一部分第 1 至 30 条）；`CAMEL_TIME`、`CAMEL_TIME_PHASES` 两处环境变量遗留；`std::run` 目标跑完图仍不空应为错误。
69. 测试体系欠账（audits `testing` 第一部分第 1 至 34 条：`check-module` 缺、手写清单、flaky、perf 三套判法）；gpu 组欠账（audits `gpu` 第一部分）；变换"只读单写法函数"的入口检查在三个算子、`vmap`、导出上是否都有，未核。
70. 宿主与安装：写安装之前"防读者撞车"依赖发起方；`internal/tools` 若搬动，`host-and-install` 第 7 节引用要同步。
71. `camel-format -m N` 接受却忽略（`src/tools/format/main.cpp`）；`TraceEvent` 有两份（`profile/core/event.h`、`trace.h`）；断言处理器可能每个共享对象一份（`assert.h#get_assert_handler_ref`）；`GlobalConfig` 标志经普通 extern 导出；调试器设计问题仍以 `DESIGN-QUESTION(...)` 留在代码里；`params.h` 注释提到的 `installPassKernelRegistry` 实际是 `installExecutorLayer`；fvm 为挂钩子保留第二份解释器实例。

### 图编辑、规则引擎、优化器、变换

72. `edit d from f`：解冻/冻结通用块（`operator edit`、`operator commit`）、有版本的草稿值、派生句柄 `Node of Graph`、`alive`、`replace_input`、出口与形参端口作草稿字段（去掉"换出口值""增删形参端口"算子）、`view` 退役改读图函数带 `uses graph`；`add_param` 的新签名由块头带；`equate` 缺（`src/stdlib/graph.cml`、`graph/txn.cpp`、`draft.h`）。
73. 规则引擎：语句块模式与锚点、体变量与 `where`、入口依赖位图、定义处效应检查与 `check` 探针、右边 `static`（`static loop`/`static for` 模板、函数字面量按结构去重、一次 VM 计算、做不了则作废加 `why_not`）、`Match<rules>[]` 的依赖类型解析与单规则 `matches`/`apply` 重载、对函数值 `match`。
74. 挑选参数 `cost:` 改名 `charge:` 的收尾（`rewrite.cml`、`opt.cml`、引擎读名处、stdlib 参考与 AI 签名页）；`by:` 局部提取、同一处撞上的候选实例化与动作规则试跑、同规则多绑定按规范顺序依次施加；`rewrite` 的 `score`/`charge`/`key`/`budget`/`by`/`at` 在 `reference/graph.cn.md` 里没有。
75. 带多种写法的函数全套（`final.cn.md` 8.2 第 11 项）：同步/顺序边与 `GATE` 改指节点、句柄指写法、`writings`/`same`、`equate`、精化记号、去写法、规范顺序推广、提交"无环"推广为带骨架的不动点、`SeveralWritings` 故障与入口诊断、程序变换在入口拒绝多写法输入。
76. 程序级事实（0-CFA 一类、调用图、调用处常量）一次变换开始时算一次、按调用结构失效、差分检查；动作规则的保存点嵌套、失败撤销、临时区、作废统计；编译期求值器收成一套（原则 6.5）；`check` 的判决只有 `proved`/`refuted`/`sampled`，检验不了写"未检验（原因）"不得入库，带访问规则的探针。
77. `represent` 宿主与去函数化改成 Camel 库（由元组推出 `enum` 的类型函数、`static for` 按 `enum` 变体展开、外来变体），覆盖后撤下 C++ 版；调度模块与读标签的遍并入 `std::opt`；`#inline`/`#noinline`/`#unroll`/`#tile`/`#fuse`/`#columns` 的读法；`tiles` 导入同一组标签；不逃逸引用消除遍；循环改 `each` 的规则。
78. 标准库迁移：`opt::inline` 写成规则加挑选参数（现规则实现只覆盖 1 至 8 个实参，零实参的调用留着；`opt.cml` 里旧的按调用逐个展开代码已无调用方，应删；C++ 版的小被调者优先、调用者上限、重复预算没有对应物）、`opt::cse` 写成 `saturate<[]>->extract<nodes>`、`opt::fold` 写成规则；`std::opt` 改成 Camel 组合遍并显式写明提取用 `std::cost`（现是原生声明加 C++ 驱动 `OptimizeRewritePass`，`opt::optimize` 没有去函数化这一步）。
79. 代价模型：调用单价应是被调函数总代价、循环是体乘轮数，现每个调用与循环都按 1 计（`writings_extract.cpp`、`writings.h`、`read.cpp#relativeCostKernel`、`std.cml#cost`）；单价校准脚本未写（现 22 个标量数是旧模型搬来的，`kDefaultExtent` 为 64 且标"未校准"）；`tiles::cost` 不存在。
80. 变换：`jvp` 宿主未建在 `ReinterpWalk` 上（`transforms/jvp.cpp` 约 6300 行自带逐节点复制，只有 `VmapHost` 建在其上）；求导库模块名仍是 `vjp`、`autodiff` 仍是 C++ 引擎、`has_aux` 是单独函数、`vjp` 是合并算子且 `transforms.cml` 未导出 `reinterp`、`split`，大量测试 `import { grad } from autodiff`；变换对 `each arrived`、流的拒绝没有。

### 标准库与语言参考

81. `src/stdlib/array.cml` 重复声明 `find`、`any`、`all`，应删，保留前奏的；`vmap` 在 `array` 与 `transforms` 两处；`take`/`chunks` 两处。
82. 前奏没有声明默认可见资源 `console`、`fs`、`clock`、`env`，`print`/`println`/`eprintln` 没有 `uses var console`；`println` 等已交回 `void` 的核对。
83. `from_codepoints` 声明为 `string! panic`、`bytes.cml` 的 `decode` 同理应去掉 `panic`；`tree_unzip` 形参名应为 `(r, like)`；`tree_leaves` 在 `ckpt.cml` 应移到 `tree`。
84. `last` 空序列故障种类未核（二第 47 条）；`dim` 越界轴写 `RuntimeError`、`sample` 越界写法待统一（二第 50 条）。
85. `math.cml` 的 `inf`、`nan` 写成无初值的 `export let`；`min`/`max` 字符串"按码点"与"按字节"说法不一；`types.cml` 里变换相关类型函数位置待定；头注释里"design principles 13.5""waits for the sixth answer"等过程痕迹（`random.cml`、`array.cml#vmap`）。
86. `time.cml`、`fs.cml`、`io.cml`、`env.cml`、`process.cml`：多数 `export func` 没有 `uses`/`uses var` 子句，资源只在 `@effect` 注释里，应在签名上写；`debug.cml#print` 缺写资源 `debug::channel` 且无格式形式重复导出一次；`debug::print<fmt>` 的 `with` 参数写法需核对。
87. `json.cml` 访问器写成 `Json`、`Json?`、`Json!`、`Json!?`，设计（2026-10-26 更正）是 `Json?!` 与 `R?!`；`state.cml` 的 `compare_and_set` 类型限制写"supported yet"，需确认 0.3.0 范围；`state.cml#update` 的 `f` 要不要 `pure`（二第 56 条）；`graph.cml` 仍有私有 `graph_of`、`Draft<F>` 与 `Graph` 参数混用。
88. `autodiff.cml` 现只有注释没有导出；`vjp`、`grad`、`with_grad`、`has_aux` 在模块 `vjp`，`jvp`、`vmap` 在 `transforms`，`stop_gradient` 在 `laws`，与设计分工不同（见二第 37 条）。
89. 语言参考：`native func … from` 与 `#op`、无体声明（前端与标准库仍有旧写法，评审旧 `std.cml`/`prelude.cml`）；`operator edit/commit`、`:=`、`put` 节点、`edit … from`、引用类型 `&` 实现状态未核；`as T[]`、`last_or`、`fold` 经 `collect`；`static` 调用前缀与函数字面量特化、`static error`；流无消费者警告、读即取走来源的多消费警告；完整文法页（旧 08 的生成文法）未重建，待前端重写后由解析器生成放入 `reference/`。
90. 教程依赖的实现：字面量转换 `int(3.99)` 编译期报 `LiteralNotRepresentable`；两端区间的空格规则（`1 .. 11`）由格式化器与解析器是否强制；只收流的 `find`/`any` 对 `(1..)` 取流版命中即停；`std::opt<rules: [...]>` 源码形式传规则集，默认流水线来自 `.opencmlrc`；`main` 不写 `sync` 的多条 `println` 按控制台资源排序，不写 `sync` 时故障后的语句照常执行（教程第 8 章对照例）。

### 其余（文档与脚本的收尾）

91. 凡把执行计划写成各后端必须遵循的中间表示的实现注释与检查脚本措辞，改成"后端之间的代码复用，可直接从图算，不一致以图为准"（12-21）。
92. `BRCH` 全部改名 `PICK`（代码、图的打印、测试期望、文档）；字节码里分支头尾两条指令的名字不能再叫 `BRCH`/`JOIN`（`JOINCHAIN` 已不同名）。
93. 训练、gpu 等示例凡用 `loop` 的，实现里的 `loop` 值须是各轮之后状态的序列，示例已按序列改。
94. 过时注释与诊断文字：`builder_control.cpp` 里 `find`/`race` 无前端、`ComprehensionSourceRefused` 说明、`taskflow.h` 里 `:mark/...` 的高阶算子。

---

