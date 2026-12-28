# 算子定义：记录、登记、资源、下标语义、代价与张量栈

回答：一个算子的全部含义在代码里放在哪、谁读、怎样登记、怎样挂实现。读者是加算子或改算子语义的人、写后端实现的人、写读算子信息的遍的人。事实层怎样用它见 [facts.cn.md](facts.cn.md)，执行器怎样调用实现见 [exec-relation.cn.md](exec-relation.cn.md)。

## 1. 职责

算子有许多面：签名、资源、故障、数值语义、能否重排、下标读写、代价、执行。任何一面有两处说法，迟早不一致；无处可查，编译器里就长出"如果是 `div` 就……"。所以一个算子只有一条完整记录，所有消费者读同一条（原则 8.8；设计组 `operators/record.cn.md`）。资源同理：一种表示、一份分析（原则 3.3；设计组 `evaluation/resources.cn.md`）。

记录含：签名；效应与资源（带读写方式）；故障（`panic`）；属性（原地追加、切片类、区间类、逐元素等，用数据表达，不按名字特判）；数值语义与下标语义；代价；定义图。求导、转置、批处理的规则不挂记录：规则集是显式交给变换的编译期值（原则 12.1、11.2；[transforms-tiles.cn.md](transforms-tiles.cn.md)）。

## 2. 边界与接口

- 记录与登记：`src/kernel/ops/include/camel/ops/operator_record.h#Record`、`CppRegistration`、`Stated`；`src/kernel/ops/operator_registry.cpp`。
- 查询门面：`src/kernel/include/camel/core/operator_table.h#OperatorTable`（`intern`、`lookup`、`recordOf` 与各问题各一个读法）。核心算子名：`src/kernel/include/camel/core/operator_names.h`（`isCoreOperatorUri`、`coreOperatorUri`、`kCoreOperatorProtocol`）。
- 执行器：`src/kernel/include/camel/execute/executor.h#Executor`、`src/kernel/execute/executor.cpp#ExecutorManager`。内建算子：`src/kernel/builtin/`（内核分层最上，`src/kernel/builtin/install.cpp#camel_install_builtin` 是安装入口）。
- 定义图：`src/kernel/include/camel/runtime/definitions.h#DefinitionStore`。资源表示：`src/kernel/include/camel/core/resource_set.h`；子句解析与打印：`src/parse/include/camel/parse/resource_clause.h`。
- 下标语义：`src/kernel/include/camel/core/index_semantics.h`；语义记录：`src/kernel/include/camel/core/operator_semantics.h#OperatorSemantics`。
- 张量栈：`src/stdlib/tensor/ops/op_def.h#OpDef`、`src/stdlib/tensor/ops/registry.h`。

消费者（建图器、事实层、遍、后端、导出器、`tiles`）问记录，不按算子名分支，不自存算子信息。

## 3. 记录、登记与实现

**身份**：记录按 `OperId` 索引，身份是 `OperatorKey`（`协议:名字@主.次`，语义变了就提高版本）。编号只在进程内有效，记录首次被提到时创建，不删除、不重编号；存盘的是 URI 与语义版本，装载时经 `Registry::bind` 绑成本进程编号。

**两个平等入口，一个合并点**：Camel 声明（无体的 `native func … from 'URI'`，写 `uses`、`pure`、`panic` 等）与 C++ 的 `CppRegistration` 各给一份陈述，由 `Registry::declare`、`registerOperator` 合并。每项记着是谁说的（`Stated<T>`），"没人说"与"说了保守答案"是两个答案（`panic == false` 是承诺）。两边说了同一项而不等，加载失败并点名（`ShapeConflict`）。`Registry::complete` 在模块加载完成时发布；已发布的不再改，替换是发布新版；读记录无锁。

**一项只在一处陈述**：效应（`uses` 与唯一读法 `effect()`）、宏事实、类型规则（`OperatorGroup` 只是名字与各重载 URI）、逐元素位，只读记录；纯度不按名字推断，"可能故障"不另立表。标签不是记录的成员：`#jvp`、数值许可、目标提示在图的节点上。

**URI 与分派**：URI 是 `协议:后缀`，核心协议是 `std`，其余是提供实现的模块名，模块不替别的模块定义算子。执行器的表键是后缀；一个协议一个执行器，工厂是进程级登记（`setInstalledExecutorFactory`、`CAMEL_EXECUTOR_FACTORY`），不同属主重复登记即终止进程并点名；实例每个上下文一份、首次被问才造。`ExecutorManager::find` 在协议无工厂时以协议名为模块名导入，由模块 `load()` 登记工厂；找不到实现返回空，调度器报 `PassInternalError`（图里有无实现的算子是编译器缺陷）。模块的遍也是其协议下的算子，故程序里按值写出的 `模块::遍` 可解析；`std` 协议执行器是内建表加遍调用算子（`src/stdlib/std/exec/pass_call_operator.cpp#installPassCallOperator`），内建算子不引用 `std`。声明模块里 `export func` 的 URI 必须被某已加载模块实现，否则 `NativeDeclarationNotLoaded`；`--verify-ops` 对账。`ArgsView::resultType()` 给出本次单态调用的静态结果布局，各执行器与自构造 `ArgsView` 的宿主在调用前必须设置。

**内建算子**：实现表 `src/kernel/builtin/executors/builtin.cpp#getOpsImplMap`；纯度、资源、原地形式、数值语义、`panic` 登记在同目录；登记在安装入口而非库加载时，登记宏由 `scripts/gen-registrations.mjs` 收成表，封闭程序不调安装入口。

**模块原生算子**：`load()` 只做让声明成立的事（执行器工厂、实现事实、类型导出）；`import` 不执行代码（原则 14.1），进程级资源在首次用到的算子里取。`.cmo` 只导出 `camel_module_abi_version()` 与 `camel_module_create`；加载器 `src/kernel/core/module/dynamic.cpp#loadCmoModule` 先比 ABI 版本，跨边界布局变了就提高版本。

**调用函数值的 C++ 算子**：算子收到函数值又要调用它，就在特性里声明 `callsGraphs`，并只经 `src/kernel/include/camel/execute/function_call.h#invokeFunction` 调用。真正执行被调图的是当前后端：它在算子调用外装一个 `FunctionCallScope`，把自己的调用方式交进去，所以算子不认识后端。没有声明的算子得到空作用域，去调用就按故障拒绝。实参是借来的，调用期间由算子保证它们活着；被调入口自己给需要计数的形参各取一份，算子手里的仍归算子。

**实现挂在记录上**：执行器内核、字节码、JIT、C++ 代码生成、ONNX 降低、`tiles` 降低按算子编号登记，只提供实现，不另定语义；故障行为由记录给出，各后端照做并由一致性测试逐个比对（整数除零同一故障，浮点除零按 IEEE）。没实现的算子怎么办由各消费者自己定，自带后端拒绝并报错。

**发布前检查语义声明自身是否一致**（`src/kernel/core/operator_table.cpp#checkSemantics`），不过就拒绝并点名算子。键里的协议与名字和 URI 一致；同一 URI 不以更低的版本替换；声明"从不故障"的不能同时列出故障。数值部分按类别查：未声明的（`Opaque`）对每项许可都敏感；精确类没有 ulp 上界，只可能受 `finite_math` 的假设影响；正确舍入类没有 ulp 上界，写明各步在哪个浮点类型里舍入；有界类的 ulp 上界为正，对 `approx_math` 敏感，写明在哪个浮点类型里算。每条归约律通过 `checkLaw`。纯算子不声明写、分配、外部效应或函数操作数，读不影响纯；不纯的算子至少声明其中一项或一次访问。定义项写明库模块、函数与每个形参绑哪个操作数；定义的签名、效应与自递归在库编译时查。

**契约**（原则 8.8）：接口层保证（无全局注册表，函数值只经内核接口构造，加载完成后的登记被拒）、运行时检查（类型标识；出故障查有无 `panic`）、测试时检查（后端一致性、顺序对并行、冷对热）。字面 URI 只出现在定义与登记处，有故障路径必须声明 `panic`，两条由检查脚本守。

**建图期求值用同一套内核**：常量折叠、`when`、静态循环界都调记录上的内核。

## 4. 定义图

算子语义来自原子算子的规范算法，或用 Camel 写的定义（原则 8.8）。定义是库里的 Camel 函数，函数体即定义图，可用 `#impl(内核)` 指明原生内核（前端记在图上，`implKernelUri`）；执行器用内核，需要看内部的遍与测试展开函数体，两者逐元素差分，定义是规范。记录上的定义项（`OperatorTable::declareDefinition`）指向该函数。

`DefinitionStore`（每个上下文一个）在 `definitionOf(oper)` 首次被问时编出"每个声明形参一个普通参数"的重载，图钉住、与上下文同寿，并检查：签名恰为声明形参、无 `with`、无捕获、不泛型；纯算子的定义无外部效应、从不出故障的算子的定义也不出；定义不经调用到达自己。失败点名原因并被记住。`expandDefinition` 把 `OPER` 节点改写成定义图的 `FUNC` 并内联；默认无遍与后端展开，测试遍 `test::expand_definitions` 展开全部以比较内核与定义。

## 5. 资源、下标语义与代价

### 5.1 资源

一份表示（`camel::core::sem::resource`）：

- 访问 `Access`：资源键、读或写、写的规律 `Decorum`（`Unordered`、`Idempotent`、`Overwriting`，蕴含关系在 `decorumSatisfies` 一处）；"更新"（读写不可分的原子操作）是第三种访问。
- 资源键 `ResourceKey` 只有三种：外部资源、句柄（按来源区分）、形参引用（资源变量）。
- 资源集 `ResourceSet`：一组访问加"全局"标记；"全局"只给无声明资源的宿主函数值与无记录的原生算子，说不出具体是哪个的访问用通配键，不退回"全局"。
- 资源子句 `ResourceClause`：开放、至少 S、只许；`pure` 是"只许 `*`"。方向与默认规律属于资源声明，写的规律属于写操作。

**一份分析**：足迹只算一次，登记为 `core.resources`，草稿与冻结图经同一视图读；建图、排序、推断、提交检查、核心事实都调它。遮蔽只实现一次；推断按调用图强连通分量求最小不动点；资源集是可能访问的上界。它给出足迹、句柄来源与别名（`originOf`、`mayAlias`）、冲突判定 `resourceConflict`、冲突有序的读法 `unorderedOrderPairsIn`（一次前向数据流，读作用域节点所在的区域；`src/kernel/include/camel/runtime/resources.h`）。

资源、规律、纯度与 `panic` 只写在 `.cml` 的无体声明上，C++ 只登记执行器；标准资源（`console`、`clock`、`env`、`fs`、`heap`）也在 `.cml` 声明；没有声明的原生算子按保守读法读写每个操作数。

**实例化与检查**：不写子句是开放的资源变量，由使用处实参的静态类型填，填好的资源集是实例键的一部分，填出相同集的调用点共用一个实例；`each` 的体是外层函数体的一部分。函数类型的同一性含子句，不按子类型放宽。`uses S` 要求函数体直接访问在 S 内（`UsesPromiseViolated`），`uses only` 与 `pure` 在实例化处比较，方向与规律矛盾在声明处报，原子块有 `AtomicNested` 等四项检查。同一资源上两写能否交换看各自规律；被 `overwriting` 覆盖且其间无人读的写可删，相邻 `idempotent` 写可合并。变换派生的函数类型用同一套表示改写子句，不各自拼签名。

### 5.2 下标语义

后端与遍常要问"结果的这个元素由哪些操作数的哪些元素算出"。算子**用数据说明自己的下标语义**（设计组 `docs/design/operators/README.cn.md`），消费者不认识名字也能读出；数据只写逻辑映射，不知存储，后端把它与自己的存储映射复合。

- 结构：拟仿射表达式池（`ExprPool`）；域 `Domain`（各维范围与角色 `Parallel`、`Reduction`、`Sequential`，符号参数，先决条件，守卫，点按字典序即规范次序）；每操作数的访问 `Access`（含失效处置 `OnInvalid`、间接访问）；写 `Write`；进入检查 `OperandCheck`；对一次调用的汇总 `IndexedInstance`。
- 算子声明实例化函数 `InstantiateFn`，在一次调用已知的事实 `InstanceContext` 上调用，返回实例或**什么也没有**（秩未知、广播某轴不定、常量实参非常量）；入口 `instantiate(oper, context)`。
- 归约律 `ReductionLaw`：运算、累加类型、起始值、空归约结果、规范次序、收尾与精确代数事实；浮点加乘从不宣称精确结合。能否重排由 `reorderFreedom(law, granted)` 依律的代数事实加节点自己的数值许可（原则 8.2，`#strict` 撤销全部）决定，不由算子名决定；`checkLaw` 查律自身健全。
- 变换 `splitDims`（分块与向量化的基础）、谓词求值 `holds`。
- 产生：语义记录存实例化函数与归约律，张量栈经 `src/stdlib/tensor/ops/indexing.h#instantiate` 产生。读：资源分析（`regionBounds`）、事实 `core.instance`、`src/stdlib/onnx/lowering.h`、`src/stdlib/tiles/include/tiles/internal/access.h`。

### 5.3 代价

多种等价写法时按代价挑一种。原则（11.2）：被多处读的值只算一次；代价是由各目标库提供的显式函数值；内核只提供"按给定代价提取"的机制。

- 库给单价，引擎记账：`price: (n: Node) => float` 只回答节点自己跑一次多贵，不含所读的值，必须为正（`src/kernel/include/camel/runtime/writings.h#CostModel::nodeCost`）。标准库 `std::cost`（`src/stdlib/std.cml#cost`）读记录上的单价（`src/stdlib/graph/read.cpp#relativeCostKernel`）；`tiles` 给设备目标一份。引擎总价是被选中且可达的节点单价之和、每节点一次（`src/kernel/runtime/writings_extract.cpp#DraftWritings::selectChoice`）。
- 提取（`choiceByCost`）确定有界：自底向上算树价作初值，再按规范顺序逐值换写法，总价下降才换，一轮无降即停，结果与机器快慢无关。精确提取由库提供。
- 单价是常数或公式（`operator_record.h#CostPrice`、`CostFormula`、`CostInputs`），由算子主人写在算子旁，输入是各普通操作数与结果的类型；形状读 `core.shape`；长度未知的维用目标库缺省长度（`src/stdlib/tensor/ops/cost.h#kDefaultExtent`）。没写单价的在 `relative_cost` 里按 1 计，记录自己答"未声明"（`Record::relativeCostAt`）。
- 调用的单价是被调函数提取后的总价；递归不展开，按缺省计；循环与 `each` 是体总价乘轮数（未知用目标库缺省轮数）。代价衡量总工作量，不是墙钟。单价表由仓库内校准脚本实测得出。

## 6. 张量栈

张量是数组：元素类型即 dtype，形状即各维长度，数据是紧凑的一块。一个张量算子牵涉类型规则、内核、反向规则、导出与融合性质，若各记一份只能人工保持一致，所以一个算子一份定义，其余派生；`nn` 用同一机制。

- 类型（`src/stdlib/tensor/type.h`）：张量类型就是带元素类型的数组类型，命名维把线性形式留在类型里。写出的元素类型就是存的元素类型；`bf16`、`f16` 按 f32 算、存时舍入一次；只支持部分元素类型的内核对其余报 `OperandTypeUnsupported`，不静默转换。视图共享源块，不复制。
- 定义 `OpDef`：URI 后缀与导出名、参数、静态类型推断 `infer`（写一次，编译与导出共用；元素类型不取缺省）、内核、性质 `OpTraits`、反向规则 `vjp`（给 C++ 引擎）、`foldFromTypes`、算子语义与下标语义（经 `attachSemantics` 与 `ops/indexing.cpp` 填入记录）。规范定义图在 `src/stdlib/tensor_definitions.cml`，融合与手写内核须与之逐位一致。
- 登记 `OpRegistry`：模块按协议登记，派生模块导出的算子组（同名按登记次序组成重载，故 `catalog.cpp` 的次序是语义）、执行器表、记录里的性质；导出器与图遍按全 URI 查定义。
- 下标语义声明在事实不足时一律返回"无实例"；"长度跨度落在哪一轴"只写一处（`kernels/shape_rules.h`）；`test::test_index_eval` 把声明与 CPU 内核逐位比较并查映射健全。
- 内核（`kernels/`）按指令集分单元、运行时检测选择；矩阵乘有规范算法（k 递增的 FMA 链，各处理器同样的位）与库实现（顺序自定，不是规范算法）；唯一线程原语是 `parallelFor`，池忙时串行，块体不分配 GC 对象。
- 实现选择记在节点属性上，图保持程序的算子（原则 10.5）：`tensor.kernel`、`tensor.fusion`（`src/stdlib/tensor/attrs.h`）由 `tensor::fuse`（`src/stdlib/tensor/passes/fuse.cpp`）按节点有效数值许可写入，核心不认识。**一组不授予数值许可**：运行一组的后端产出的位必须是各算子在有效许可下产出的位，或逐个运行（`src/stdlib/std/exec/include/camel/execute/fusion_group.h`）。
- ONNX 导出按全 URI 查 `OpDef`，降低表在导出器一侧；`tiles` 从登记的语义编码，物理算子在 `tiles` 一侧另登记；前向与转置规则在 `rulesets/*.cml`。

## 7. 不变式

1. 一个算子一条记录；每项只来自一个入口，两边都写必须一致。（`ShapeConflict`）
2. 纯度、故障、资源只在定义里声明一次，不按名字推断；已发布记录不改。
3. 算子编号只在进程内有效，存盘的是 URI 与语义版本；一个协议只有一个执行器。
4. 字面 URI 只出现在定义与登记处，有故障路径必须声明 `panic`。（检查脚本）
5. 各后端只提供实现，故障行为由记录给出（后端一致性测试）；内核与定义图逐元素一致（`test::expand_definitions`）。
6. 资源足迹只有一份分析，资源集是可能访问的上界。
7. 无下标实例等于"什么都不知道"，消费者按最保守处理；实例只含逻辑坐标；律须通过 `checkLaw`。
8. 代价函数只给单价、共享由引擎记账；提取总价只降不增。
9. 融合与库实现的选择记在属性上，不改图里的算子，也不授予数值许可。

## 8. 与相邻组件

[facts.cn.md](facts.cn.md)（判定与形状从记录推出）、[exec-relation.cn.md](exec-relation.cn.md)、[nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)、[prl.cn.md](prl.cn.md)（后端挂实现）、[passes-rewrite.cn.md](passes-rewrite.cn.md)（提取用代价）、[transforms-tiles.cn.md](transforms-tiles.cn.md)、[modules-units.cn.md](modules-units.cn.md)；规则出处 [../design-principles.cn.md](../design-principles.cn.md)（3.3、8.2、8.8、10.5、11.2、14.1、14.4）。
