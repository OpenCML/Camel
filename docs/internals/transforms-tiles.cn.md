# 变换、求导与目标库：程序变换、求导库、tiles、ONNX 导出、`std::cpp`

这一篇回答：把函数变成函数的变换（`jvp`、`vmap`、`split`、`transpose`）怎样共用一份走图；求导库怎样由它们组合；tiles、ONNX 导出、`std::cpp` 三个目标库各读图的哪里、哪些事在翻译时定下。读者是改变换规则集、求导库，或加一个新目标的人。它们都是遍或库，建在图与遍框架（[passes-rewrite.cn.md](passes-rewrite.cn.md)）之上，不是内核；语义以图为准，三个目标库都不把执行计划当作必须遵循的中间层（原则 2.3）。

## 1. 职责

- **程序变换**：难处在结构（调用、分支、循环、闭包、效应），不在原语的数学。原语的含义由规则集给出，结构由少数通用图算子各处理一次（原则 12.1）。
- **求导库**：`vjp`、`grad`、`with_grad` 是 Camel 写的组合，建在 `reinterp`、`split`、`transpose` 上。加一个原语只写它的规则；换求导风格只改组合。
- **目标库**：tiles 把被认领的计算子图编成设备内核；ONNX 导出把函数翻译成模型；`std::cpp` 把程序翻译成一份 C++。三者读图与图上的事实，决定图怎样在目标上表达，不改语义。

## 2. 边界与接口

- **变换**（`src/stdlib/transforms/`，声明 `src/stdlib/transforms.cml`）：导出 `reinterp<H>`、`split`、`transpose`、`first_with_as_param`；`jvp`、`vmap` 是各一行 `reinterp<规则集>(f)` 的 Camel 定义。规则集是模块 `src/stdlib/rulesets/{jvp,transpose,vmap}.cml`，算术部分在 `src/stdlib/laws.cml`。每个算子两半：类型解析器与建图内核，结果类型由 C++ 的 `jvpSignature`、`vmapSignature`、`transposeSignature`、`splitOperatorSignature` 算（记在 `signatures/transforms.cml`），类型函数写在 `src/stdlib/types.cml`，两处用同一个函数。共用走图 `reinterp_walk.h#ReinterpWalk`，宿主登记在 `reinterp_operator.cpp`（`registerReinterpHost`）。规则索引与切空间在内核：`src/kernel/include/camel/core/rule_index.h#RuleObject`、`derivative.h`、`src/kernel/core/tangent_space.cpp`。
- **求导库**：`src/stdlib/vjp.cml`（对用户以模块 `autodiff` 导出）、`types.cml`、`laws.cml`、`prelude.cml`（规则标签 `#jvp`、`#transpose`、`#vjp`、`#vmap`）；对照用的 C++ 引擎在 `src/stdlib/autodiff/`。
- **tiles**（`src/stdlib/tiles/`）：遍 `tiles:compile`（`src/stdlib/tiles/src/region_pass.cpp`）、运行入口 `src/stdlib/tiles/src/module.cpp`、可执行计划 `src/stdlib/tiles/include/tiles/program.h#Program`、降低配方清单 `src/stdlib/tiles/include/tiles/internal/lowering.h`。设计见 [GPU](../design/targets/gpu/README.cn.md)。
- **ONNX**（`src/stdlib/onnx/`，签名出处 `src/stdlib/onnx.cml`，遍 `onnx/passes/export.cpp`）：`exporter.cpp`、`lowering.cpp`、`lowering_grad.cpp`、`emitter.cpp`、`capability.cpp`、`proto/`。
- **`std::cpp`**（`src/stdlib/std/cpp/`）：`cpp_export.cpp` 登记三个遍，`program_emitter.cpp`、`function_emitter.cpp`、`cpp_types.cpp`、`operator_rules.cpp`、`fault_sites.cpp`。设计见 [C++ 目标](../design/targets/cpp.cn.md)。

## 3. 不变式

变换与求导：

1. 变换的结构（读体顺序、端口与闭包、元组、函数值、调用、分支、循环、门与同步链）只在共用走图里写一份；规则集只回答 `WalkHost` 的问题。节点按"每个节点在它读的节点之后"的次序读（`node_order.h`），不按编号。
2. 四个算子入口先调 `requireSingleWriting`：多写法的函数在入口失败并提示先 `rewrite::extract`；变换不隐式提取（原则 11.3）。
3. 产物是新函数，原图不动，产物图在变换自己的草稿组（`GraphDraftGroup`）里建，由 `ProgramHold` 持有到函数值造好；读直接调用经 `Program::calleeOf`、`GraphDraft::calleeGraphOf` 问环境表。
4. 缺规则必须拒绝：原语在规则集里没有规则，变换在这个节点按名停下，不猜。拒绝是停点记录（`walk_stop.h#WalkStop`），变成句子只有一处（`refusal_text.cpp`），抛出的都是注册的运行期诊断 `RuntimeDiag::TransformRefused`（转置的形态规则另用 `TransposeNeedsParameterShape`）；它不在 `isIsolatableFault` 的白名单里，所以不可隔离，运行在产生处停下，不把拒绝记成一次程序故障再接着跑（原则 12.1；`exec-relation` 第 10 条）。机器可读记录（`READING_REFUSAL`、`LAW_APPLIED`）供测试读，读数只在 `--trace transforms` 时写标准错误。
5. 类型解析器与内核用同一个键（规则集类型所属的模块）查同一个宿主；"族"由类型上的标记 `ruleset` 判定（`src/compile/include/camel/compile/gir/ruleset_tag.h#moduleDeclaresRuleSet`），不读名字或形状；族内同一算子同一参数类型清单写两条规则是 `DuplicateRuleForOperator`。规则按元素类型实例化，`jvp` 与 `vmap` 同经 `rule_types.h#ruleElementTypeOf`。
6. 变换只造一次：`vjp`、`grad` 把变换写在函数体里而不是交出的闭包里；`transpose` 的结果按源图缓存（`TransposeMemo`）。
7. 图上不存来历：哪个实参是切向由 `Lift` 的参数表约定；唯一标记是 `jvp` 在提升的循环上写的 `tangent.pairs`（`loop_pairs.h#kTangentPairsKey`）。
8. `split` 的残差读自图不读自类型；前向半的值越过缝，后一半不重算；`#recompute` 只改跨缝的个数，值逐位相同，只重算纯节点。
9. 线性不进类型系统：`transpose` 拒绝没有转置规则的算子，因此只有线性函数被转置。规则标签只能贴在声明处，事实是规则函数的图引用（`kGraphRefRule`）；参考表里这个引用按名写（规则是环境表命名的声明时），`Program::ruleGraphs` 按图读名解析，事实本身仍存图号。贴了标签的函数用标签给的规则，优化器内联不展开它。
10. 求导库带着自己的规则集（`vjp.cml` 导入 `rulesets.jvp`、`rulesets.transpose`，`test/cases/compile/transforms/vjp_carries_its_ruleset.cml` 守）；C++ 引擎只作对照，库能求导的算子不得少于引擎，两者答数不同以库为准。

tiles：

11. `tiles:compile` 不执行程序也不初始化设备，有卡与无卡的机器上经过它得到同一张图；设备代码在段第一次执行时才编。
12. 放置查询只有一个入口（`placement.cpp`）：节点自己的放置事实，其次最近外围区域的，其次函数体的，都没有则主机。
13. 段是依赖凸的区域，合并后商图无环，不跨控制区域，效应夹在两个成员之间时合并被拒。
14. 驻留结论是读数，传输节点依它写；传输是对环境资源 `tiles:driver` 的读写，是普通节点，每个叶子一次，元组与结构体保持结构。
15. 设备上算出的位与主机执行同一张图的位一致；代码生成显式给出精度选项，无裸源码语句的逃生口。
16. 能力缺失是调度决定不是故障；点名的设备不存在是 `DeviceUnavailable`，不退回主机也不换设备，`--devices cpu` 永远通过；不支持的计算在编译处拒绝。
17. 缓存键是精确的结构键，不含输入数据、GC 指针与设备持有者；`Program` 自己拥有数据；设备程序记在段图的版本上、按目标，随图的版本失效。

导出：

18. 导出是转译，不执行程序；译不了在源码那一处以 `ExportError` 说出（经 `ExportUnsupported` 或 `TranslationRefused`），不等运行时才失败；被拒绝的请求不写文件。
19. 导出遍不展开宏、不去虚化、不特化、不内联：图里留着调用或宏算子就在那个节点拒绝并点名该先跑的遍；它自己只做需要示例输入才能做的那一步。
20. 降低表属于目标，不属于算子定义；"合法的 ONNX 而目标运行时加载不了"在产生它的源构造处被拒（能力数据 `capabilities/onnxruntime-cpu.json` 守）。模型里不存在长度由运行时的值决定的数组，可达的非纯算子被拒绝。

`std::cpp`：

21. 转译器写出的 C++ 与解释器说同一句话：同样的输出字节、逐字相同的故障报告、同一条递归上限规则、尾调用不使栈增长；不一致时错的是转译器（`test/tools/cppexec/` 逐字节对照守）。
22. 同一张图、同样的配置写出逐字节相同的文本，名字、类型、常量、故障位置按规范顺序；生成程序的构建关掉浮点收缩（`-ffp-contract=off`），收缩只能是遍在授予 `contract` 的节点上对图做的改变。
23. 每条算子译法做运行时同一个算子做的事，包括故障；无译法的算子走桥（`ProgramParts::bridgedOperators`），文件因此链接运行时并在报告里标出。

## 4. 关键数据结构

**规则的取用**：规则是规则集模块里的 `rule` 声明，右边是关于切向（余切、批）的函数。编译器把规则名、左边算子头、元数、右边调用的函数名、左边绑定名记成 `RuleObject`，按规则集模块与（算子头，元数）归档；一个键可有多条规则，由操作数类型选（`rule_expand.cpp#chooseRuleAmong`）。变换在调度器工作线程上跑，规则实例按被变换函数所在的程序要，同一规则在两个程序里各有一份实例；一个上下文同一时刻只造一个实例（`rule_templates.cpp#instanceAt` 的锁）：实例的边是模板给出的共享编译图，发布要把运行时被调图号写进这些图的草稿，两个发布同时在写会读到对方写了一半的边。变换只把右边展开一层：函数体复制进新图，左边绑定的值是捕获，切向是参数；结构上为零的切向让乘它的项在展开时省掉。`vmap` 规则右边是两层箭头，`vmap` 图里操作数不存在，所以读右边调用的函数名（`RuleObject::rhsCallee`）直接用批调用。规则的键由算子给出（`core/forward.h#ruleKeyOf`），推不出的在 `ruleKeyExceptions()` 点名并写明原因。

**共用走图**：`Lift` 是一个值的两条链（`chain` 提升后的值，`side` 规则的第二条链，`constant` 不随展开的东西变化）；`WalkState` 持草稿组、被调函数表（键是提升的完整内容 `calleeKey`：原图编号与变体编号，闭包另带它的父图、槽位、重建项与其函数成员的指纹全文，逐项写出、不截成短编号，两个提升同图当且仅当键逐项相等；每个被调函数只提升一份、先登记再写，自递归找得到自己）、读数与停点；`WalkStore` 按节点存 `chain`、`half`、`side`、`copied` 四列；`WalkHost` 回答提升后的类型与签名、常量、原语、按规则的调用、分支的合臂。分支的臂是同图里的区域、沿边走不到：先造区域副本与分支，逐节点写，臂写完关闭分支；区域出口的 `GATE` 连同它等待的写与同步前驱原样复制。宿主有 `VmapHost`（`vmap.cpp`）与 `jvp` 的宿主（`jvp.cpp#JvpLift`）；`vmap` 的宿主经 `ReinterpWalk` 走图，`jvp` 的走图自写节点循环（每个值带切向半、`with` 位置在动、闭包按半拆开，`Lift` 的一条 `side` 链放不下这些），两边共用 `WalkState` 与 `closureCalleeOnce`（`reinterp_walk.h` 头注）；尾递归与折叠各在一处读成循环（`tail_loop.cpp`、`fold_loop.cpp`）。

**四个变换**：
- `jvp`：`F` 的普通参数各跟它的切向，`with` 照旧，答 `(值, 切向)`；没有切空间的参数在切向一半占 `()` 槽，两半逐位置对齐，槽只在 `liftTangentOf` 定义一次（`split` 依赖）。三条 `Lift` 在 `lift.h`，是提升后形状的唯一出处。`with` 位置在动的被调函数按位集提升一次；循环状态各取一对，每个收集槽后追加切向数组槽；带 `#vjp` 规则的函数在调用处接 helper 变体，标签 `JvpTangent<F, T, m>` 声明值段与切向段位置。被提升的 `transpose`、`first_with_as_param`、`split_transpose` 与原算子的对照只有一张表（`lifted_operator.h`）：写提升的 `jvp` 与读回原算子的 `split` 都按算子表编号查，不比对 URI 文字。
- `vmap`：`Lift<T>` 对值是多一维的 `RowsOf<T>`，函数值是提升后的自己（`vmapMemberSignature`）；常量是一行批，规则的答案按两个操作数里那个非一行批的长度（相等或一边一行；`rulesets.vmap` 的 `batch_length`），多行对多行而长度不等点名两个长度故障，所以一行常量在哪个操作数位置都广播而长度不等不静默截断；元素级张量原语的规则另按总秩补秩，批维恒最前，低秩侧的 1 补在批维之后、它自己的轴之前（`rulesets.vmap` 的 `pad_batch_rank`），再由原语广播决定标量批/行批与常量数组/矩阵的相遇，`where` 的三个操作数同样补秩，多行批长不等是原语自己的维度故障；体内造的闭包提升代码与捕获（`liftedClosureCode`，skeleton 第 6.1 节）；对全部元素的归约没有批规则；条件不带批的分支各臂分别批处理，带批的由 `VmapHost` 合臂，两臂都纯才合；循环先按条件读什么分三类，判定在走图之前使拒绝落在循环上（`loop_to_each.cpp#loopCountSourceOf`），能提升的改写成 `EACH`（`loopToEachOf`：体、条件、迭代空间与汇合方式照写，轮值与条件结果进 `with`）；随后 `VmapHost` 对每个 `EACH`——用户写的与改写来的同一条路——把体与条件区域提升到提升后的重复上，元素与轮号经载体规则 `one_row_rule` 作一行批读，轮值提升后经 `swap_rounds_rows`（`rulesets.vmap`）把 `[轮,行,…]` 交换成 `[行,轮,…]`。
- `split`：沿"值与切向"的缝切开，答 `(前向, lin)`，`lin` 是前向半建出的 `BIND`，闭包槽是这次调用的残差。残差跟着控制结构：直线代码是元组，分支每支一个 `enum`、每臂一个变体，循环是 `LOOP` 的收集输出、后一半倒着读（`split_loop_cut.cpp#readLoopCut`）。非尾递归在调用处按名拒绝。`vjp` 把拆分与转置并成一次建图（`split_transpose`）。
- `transpose`：接结果的余切、答每个参数的余切（`transforms/transpose/`）；按节点种类各一处写一个成员的转置（`members/`），每个节点一个余切，一个值被用几次就累加几份；循环倒序，分支按前向半留下的同一个值选臂。`rules.cpp` 先于建图回答哪条规则答这一步；没有转置规则或读了非常量操作数的值的原语按名拒绝，原因进一张表（`walk.cpp#transposeRefusalWord`）。

**求导库**：`vjp(f) = transpose(split(jvp(f)))`；`grad`、`with_grad` 先用 `first_with_as_param` 把第一个 `with` 参数挪成第一个普通参数，再读反向的第一个余切，种子按结果类型给（浮点标量 1，离散值零），`has_aux` 时只对第一个成员求导；无 `with` 参数、第一个 `with` 是 `var`、参数包或 `constas`、无切空间时在建图时拒绝。求导的类型是类型别名，图上不记由谁提升而来。切空间一张表、两个问题（`derivative.cpp`）：按类型码登记切向类型、相加、零，内核不认识张量与 `nn`，它们加载时登记自己的；`gradientTypeOf` 答用户，`machineryTangentTypeOf` 答变换内部。`stop_gradient` 是恒等函数，规则说切向为零（`laws/operators.cpp`）。C++ 引擎（模块 `std.cxx.autodiff` 的 `grad`、`with_grad`）（`autodiff/pullback.cpp#buildGradientGraph`）的反向规则由算子所在模块登记进 `DerivativeRegistry`，不是规则集里的规则。规则知道数学、却没有算子能把某个输入的梯度写出来时，调 `src/stdlib/tensor/ops/vjp.h#refuseVjp` 按名拒绝，诊断落在那个算子上；不交回零，也不跳过（原则 12.1）。

**tiles**：遍依次做放置查询、分段（`regions.cpp`）、驻留结论（`residency.cpp` 等）、改写（`region_outline.cpp`：段换成类型化的调用，边界写叶子传输）、闭包目标、优化器分解（`adam_decomposition.cpp`）；两半的接口是被改写成的调用，被调者是段图，不增加节点种类。函数体自己带 `#on(tiles::gpu(0))` 是 `GpuRequired`。执行时没有卡或 `--devices cpu` 就链接到段图本身；否则 `compiler.cpp` 读段图连同词法数值许可产出 `Program`（节点表、各 `Launch`、`StoragePlan`），`schedule.cpp` 分启动组并验证拓扑、形状、依赖、启动合法性与存储不重叠，再按内核族降低到结构化内核表示。循环只降纯的、迭代域是静态数组的 `For` 递推。目标：`cuda_backend.cpp`、`cuda_submission.cpp`、`cuda_pool.cpp`、`host_jit.cpp`。缓存 `codegen_cache.cpp` 是有界 LRU。公开算子在 `module.cpp` 登记；设备与驱动是资源，除 `upload`、`download`（值上的恒等）与只读的 `regions` 外，其余算子每次调用保持写出的次序、不被折叠合并丢弃。

**ONNX**：入口两个，作为值（`model(fn, example)` 得 `Model<F>`，序列化后的字节，复制出自己的缓冲；`save`；`supported_operators()`）走 `exportFunction`（自带化简），作为遍（`onnx::export_model`，流水线最后一遍）走 `translateEntryGraph`（只做示例才能做的那一步）。部分求值器（`exporter.cpp#Evaluator`，值在 `value.h`）自己读图、从出口按依赖求值：每个节点求出常量或符号值（`Tensor`、`Scalar`、`IntArray`、`Aggregate`）；条件是符号值则分支成 `If`；`LOOP`、`EACH` 译成 `Loop`，折叠经 `fold_loop.h` 先读成循环；只被 `last`、`last_or` 或 `is_empty` 读的循环序列译成循环末态，不造逐轮的状态序列（`value.h` 的 `Terminal` 记下末态与是否零轮）；非尾递归等译不了的都带诊断拒绝。降低表（`lowering.cpp`、`lowering_grad.cpp`）把算子 URI 映射到 `LowerFn`，按目标不同的写法写在 `LoweringTarget`；发射器（`emitter.h`）持有正在造的模型图，写出器不依赖外部库；能力数据按算子与元素类型与 opset 给出，缺省 opset `kDefaultOpset`。

**`std::cpp`**：三个遍 `std::cpp`、`std::cpp::module_file`、`std::cpp::inspect` 共用 `CppDumpPass`，只在 `CppEmitMode` 上不同；不能翻译的构造抛 `Refusal`，报成 `TranslationRefused`。`program_emitter.cpp` 管布局与哪些图成为函数（入口、可达函数、尾位置互相调用的函数合成一个循环组）；`function_emitter.cpp` 的语句次序与 `std::fvm` 编同一张图的次序同一份（复用执行关系的计算，见 [exec-relation.cn.md](exec-relation.cn.md)）；每个函数的第一个形参是已打开的调用数，递归上限在转译时已知所以写进报告。一个 Camel 类型一个 C++ 类型，同布局的元组与结构体共用一个结构体声明，没有译法的类型（流类型、两维及以上或秩未定的数组）在含有它的构造处拒绝。故障位置的文字在转译时用编译器自己的渲染器写好，只有运行时才知道的值留成标记由运行时填。

## 5. 与相邻组件

- 遍框架、规则引擎、去函数化、`graph` 模块、写法见 [passes-rewrite.cn.md](passes-rewrite.cn.md)；变换遇到代码未知的函数值先调去函数化，`vmap` 遇到循环先问能否改成 `EACH`。
- 算子与下标语义、许可见 [operators.cn.md](operators.cn.md)；事实见 [facts.cn.md](facts.cn.md)；执行关系见 [exec-relation.cn.md](exec-relation.cn.md)；执行后端把段当普通调用（[nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)）。
- 草稿与提交见 [graph-store.cn.md](graph-store.cn.md)；生成程序的运行时与原生模块见 [values-memory.cn.md](values-memory.cn.md)、[modules-units.cn.md](modules-units.cn.md)；命令行与测试工具见 [host-tools.cn.md](host-tools.cn.md)。
- 设计出处：[原则](../design-principles.cn.md)（10.6、11.3、12.1）、[程序变换](../design/transforms/README.cn.md)（[骨架](../design/transforms/skeleton.cn.md)、[求导库](../design/transforms/library.cn.md)）、[GPU](../design/targets/gpu/README.cn.md)、[C++ 目标](../design/targets/cpp.cn.md)。
