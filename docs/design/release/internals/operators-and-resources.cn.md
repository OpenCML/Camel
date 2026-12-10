# 算子、登记与资源

## 为什么

一个算子的含义有许多面：签名、碰什么资源、会不会故障、数值上算什么、能不能重排、怎样执行。任何一面若有两处说法，两处迟早不一致，也没人知道该信哪一处；任何一面若没有可查的地方，编译器里就长出"如果是 `div` 就……"的特例。所以实现上一个算子只有一条记录，所有消费者读同一条（原则 9.3、10.5；设计见 `operators/record.cn.md`）。资源同理：函数碰什么资源，由一种表示、一份分析、一份记录给出，编译期排序、提交检查与事实读的是同一个答案（原则 3.3；设计见 `evaluation/resources.cn.md`）。

这页写这些在代码里的形状：记录与登记表、URI 与执行器的分派、内建算子与模块算子的登记、定义图，以及资源的表示、分析与检查。

## 1. 算子记录与登记表

记录在内核的 `ops` 层（`camel/ops/operator_record.h`），按算子编号 `OperId` 索引。编号只在进程内有效：一个算子的记录在第一次被提到时创建（一份声明、一次 C++ 登记，或一张正在建的图），此后不删除、不重编号。离开进程的东西（模块缓存）存算子的 URI 与语义版本，装载时经 `Registry::bind` 绑成本进程的编号。

`Record` 的项：签名（含 `T!` 是否可失败）、资源（`uses`，`pure` 是空清单）、`panic`、相对代价、类型解析器与折叠器、原地形式、转换、调用形式、数值语义与代数律、归约律、下标语义、逐元素元素调用的形状、定义图，以及几个结构性的位（逐元素、调用图、读图、`macro`、可折叠）。

**两个入口落在同一个合并点**：编译器把模块里无体的 Camel 声明编成一份陈述（`#op('模块:路径')`，`uses`、`pure`、`panic`、`constas` 等），C++ 经 `CppRegistration` 产生另一份，`Registry::declare` 与 `registerOperator` 合并它们。每一项记着是谁说的（`Stated<T>`：`byCamel`、`byCpp`），"没人说过"与"有人说了保守的那个答案"是两个答案——`panic == false` 是"没有一次调用会失败"的承诺，不是没写。两边都说了同一项而不相等，加载失败，点名算子、项目与两个值（`ShapeConflict`）。`Registry::complete` 在模块加载完成时把记录发布；已发布的记录不再改，替换是发布新的一版，读者手里的旧版仍然自洽。

- 读记录无锁，读者可以保存指针。
- 一项只在一处陈述。四件可能被写在多处的事只读记录：效应（`uses` 与它唯一的读法 `effect()`）、宏事实、类型规则（一组重载 `OperatorGroup` 只是名字与各重载的 URI，规则在记录里）、逐元素的位。
- 标签不是记录的成员：`#jvp`、数值许可、目标的提示、库给自己算子的概念都在图的节点上，说的是遍可以拿节点做什么，不是算子是什么。变换的规则集是显式交给变换的编译期值，导入模块不改变任何变换的结果；内核替规则存的索引，键也是 `OperId`，不是 URI 文本。

查询的门面是 `OperatorTable`（`camel/core/operator_table.h`）：`intern`、`lookup`、`recordOf`，以及"是否纯""有效应""结果是否是新值""是否宏""写进哪个原地形式"等问题，各一个读法。编译器自己降级构造时用到的算子（复制数组、追加、枚举构造等）有固定编号（`camel/core/operator_table.h` 的 `oper::` 常量与 `constructedOperators()`），不按 URI 文本查。

## 2. URI 与执行器

算子 URI 是 `协议:后缀`。核心内建算子的协议是 `std`（`std:op/add_i`、`std:enum/make`，`kCoreOperatorProtocol`）；其余协议就是提供实现的模块名（`array`、`tensor`、`python`……）。

执行函数的签名是：

```cpp
using operator_t = slot_t (*)(ArgsView &with, ArgsView &norm, context::Context &ctx);
```

`Executor`（`camel/execute/executor.h`）持有 `opsMap_`：后缀到 `operator_t` 的表，**键是后缀，不是完整 URI**。`ExecutorManager::find(uri)`（`src/kernel/execute/executor.cpp`）：

1. 按第一个 `:` 拆出协议与后缀；
2. 协议的执行器已实例化，就在其中查后缀；
3. 协议还没有登记执行器工厂，就以协议名为模块名调用 `Context::importModule`，由模块的 `load()` 登记工厂（全局的 `sleep`、`exit` 由此装上 `process`，程序不必导入它）；
4. 首次使用时调工厂实例化执行器，再查。

执行器按需懒实例化，并行调度器的几个工作线程可能同时查，`ExecutorManager` 内部加锁。找不到实现时 `find` 返回空，各调度器报 `PassInternalError`：图里有一个没有实现的操作符是编译器的缺陷，不是程序的错误。非空协议必须等于提供实现的模块名：没登记过的协议会被当成模块名去导入。

一个声明模块里的 `export func` 点名的 URI 必须被某个已加载的模块实现，否则声明模块自己报 `NativeDeclarationNotLoaded`，导入它的每个程序都编译不过。所以删一个执行臂之前先跑 `--verify-ops`，它把声明与登记的算子对账。

`ArgsView::resultType()` 给出本次单态调用的静态结果布局，供仅凭输入类型定不下返回布局的原生算子用（如 `ckpt::load_tree::<T>`）。它不是运行时的类型值。各执行器、字节码与 JIT、并行调度器与原生常量求值入口在调用前设置它，自己构造 `ArgsView` 的宿主也必须设置。

## 3. 内建算子

内建算子在内核里单独一块（`src/kernel/builtin`），放在内核分层的最上面，机制的各层不包含它：

- `operators/` 按主题放实现：`ops`、`cast`、`str`、`struct`、`collection`、`array`、`tagged`、`io`、`macro` 等。
- `executors/builtin.cpp` 的 `getOpsImplMap()` 是空协议的实现表，键形如 `op/add_i`、`str/format`、`struct/len_arr`。
- `modules/globals.cpp` 里的全局内建模块声明算子组，`load()` 以空协议名登记执行器工厂。它导出的每个用户模块默认可见。
- `array` 是用 Camel 写的库（`array.cml`），它的原生算子（排序族、`argsort`、`flatten`、`unique`）的内核也编在内建算子里，由全局内建模块以协议 `array` 登记，原地形式用 `OperatorTable::setInPlaceForm` 登记；`array.cml` 里无体的 `export func` 就是它们的声明。
- 调试构建另有内建模块 `profiler`。

内建算子不引用 `std`。登记归 `camel_install_builtin`；封闭的程序不调它，生成的代码直接调内建算子的执行函数。

复合赋值在解析算子之前就被改写成 `a = a op b`，所以 `+=` 走普通算子那一臂，组里窄的 `assn_*` 臂在语言层面不可达，是组的形状要求的兜底臂，不是死代码。

## 4. 模块的 C++ 算子

一个模块的原生部分（以 `str` 为例）：

- `module.cpp`：构造 `BuiltinModule("str")`；`CAMEL_EXECUTOR_FACTORY(str, "str", factory)` 给出协议与工厂，`load()` 调 `installExecutorFactories(context_)` 走本模块的登记表，并登记本模块算子的实现事实。签名不在这里：它们在声明模块 `str.cml`，那里写 `#op`、`uses`/`pure`、`panic`。
- `operators.cpp`：`getStrOpsMap()` 返回后缀到 `operator_t` 的表。
- `executor.cpp`：`createStrExecutor()` 用它构造执行器。

`load()` 只做让声明成立的事：执行器工厂、实现事实、类型导出；工厂只注册一次，`load()` 用 `loaded_` 判重。`import` 不执行代码（原则 10.1），所以进程级资源（嵌入的 CPython 解释器、设备运行时）不在 `load()` 里取，在第一次真正用到它的算子里取。

`.cmo` 导出的 C 接口只有两个：`camel_module_abi_version()` 返回 `CAMEL_MODULE_ABI_VERSION`，加载器（`loadCmoModule`）先比对，不一致拒绝加载；`camel_module_create` 建模块，所有权交给运行时。`add_camel_module` 把 `src/kernel/abi/camel_module_abi.cpp` 自动编进去。改变 `ArgsView` 这类跨边界的布局要提高 ABI 版本，旧模块须与内核一起重建。模块可以导出值：`Module::exportValue` 导出能作图中常量的数据（标量、字符串与它们组成的值），用到的地方就是一个 `DATA` 节点；同一个名字只能导出一样东西。

## 5. 算子的契约

原生算子守原则 10.5 的七条，三档落实：接口层保证（内核接口不提供全局注册表，函数值只能经内核接口构造，登记在模块加载完成后被拒）；运行时检查（返回时核对一次类型标识，出故障时查声明里有没有 `panic`；调试构建记录经句柄碰了什么，与声明比对）；测试时检查（各后端一致性、重复运行、顺序与并行对比、冷热缓存对比，见 `testing/` 一组）。原理上查不了的写成契约，保证只对守契约的算子成立。算子的字面 URI 只许出现在定义与登记处，有故障路径的算子必须声明 `panic`，两条由检查脚本守。

## 6. 定义图

一个算子可以带一份定义：库模块里用 Camel 写的函数，说明它的语义（`OperatorTable::declareDefinition`，`tensor` 模块给 `softmax`、`log_softmax`、`mean`、`relu`、`sigmoid` 声明了定义）。`Context::definitions().definitionOf(oper)` 第一次被问到时建：

1. 把库导入上下文（程序没导入就按库单独编译，`compileAsLibrary`），把"每个声明形参一个普通参数"的那个重载编成图；图与它调用的一切在图管理器里钉住，与上下文同寿，不属于程序。
2. 检查，每项失败都点名原因：签名恰好是声明的形参、没有 `with`、没有捕获、不泛型；效应（纯算子的定义没有外部效应、不写 `var`；从不出故障的算子的定义也不能出）；递归（没有定义经它用到的算子及其定义到达自己）。
3. 记下算子的键与图的可移植内容散列，供展开的缓存与对着定义核对内核时作键。

拒绝会被记住，再问不再花代价。`expandDefinition` 把一个 `OPER` 节点改写成定义图的 `FUNC` 并内联；默认没有遍与后端展开，测试遍 `test::expand_definitions` 展开全部，用来逐元素比较内核与定义（特殊值、各形状与轴、空张量）。定义是规范，内核按它改。宿主入口 `libraryFunction` 也走这条路：从库里取一个非泛型的 `export func` 的图。

## 7. 资源

### 7.1 表示

一份表示，在内核的 `core` 层（`camel/core/resource_set.h`，命名空间 `camel::core::sem::resource`；与 `camel::core::sem` 里算子操作数的下标访问 `Access`、`AccessKind` 是两个概念，所以分了子命名空间）：

- **访问** `Access`：资源键、读或写（`AccessKind`）、写的规律 `Decorum`（`Unordered`、`Idempotent`、`Overwriting`，蕴含关系在 `decorumSatisfies` 一处定义：`overwriting` 蕴含 `idempotent`，`observed` 资源的写满足全部）。"更新"（`fetch_add` 一类读与写不可分的原子操作）是第三种访问，等式照操作的规律给，不用规律位冒充。
- **资源键** `ResourceKey`，只有三种（`ResourceKeyKind`）：外部资源（声明的限定名）、句柄（`Ref` 与 `#resource` 类型的值，按来源区分：形参、捕获、新建、调用结果）、形参引用（第 i 个函数形参带的资源，即资源变量）。没有 `var` 类，也没有对象类：`var` 形参是多交出一个值，不进资源集。
- **资源集** `ResourceSet`：一组访问加一个"全局"标记。"全局"只用于两件事：宿主传入、没有声明资源的函数值，与没有记录的原生算子。说不出具体是哪个的访问用本类的通配键（"某个句柄""某个外部资源"）表示，不退回"全局"，以免把精确的答案换成最保守的。
- **资源子句** `ResourceClause`（`ClauseForm`）：开放（不写）、至少 S、只许（选择项列表）；`pure` 是"只许 `*`"，表示里就是"只许"。子句里可以出现形参引用。
- **选择项** `Selector`（`SelectorKind`）：`[var]` 加一个对象——资源名或分组、`*`、`handle`，或一组性质（方向、规律、标签）。匹配按"至少具备"，规律按蕴含算。
- **资源声明**带方向（`Direction`：可读写、`readonly`、`observed`）、写操作的默认规律与标签（`ResourceFacts`）；方向与默认规律属于声明，读者经资源键查它，不随每次访问复制；写的规律属于写操作，访问上存的是这次写所用操作的规律。

子句的解析与打印收成一个组件（`parse/resource_clause.h`）：方括号多项、`only`、`*`、`handle`、性质、形参名。解析器、AST、格式化、代码生成、`std::cml` 的打印与遍声明的读取都用它。

### 7.2 一份分析

足迹只算一次，在内核的 `facts` 层，读图视图：草稿与冻结的图经同一个视图读，编译期建图、排序、推断，提交检查，核心事实都调它。遮蔽（自己的 `var`、不逃出调用的闭包）只在这个分析里实现一次。推断按调用图的强连通分量自下而上求最小不动点；资源集取值于程序里声明过的有限个资源与形参引用，环上总有解，不退回保守读法，也不报错。资源集是"可能访问"的上界：`find`、`race` 早停时体里的访问只是可能发生，排序与冲突判定照上界算。

分析给出的东西：

- 节点与函数体的足迹（访问了什么、读写方式、结果与哪个形参是同一个句柄）；
- 句柄的来源与别名（`originOf`、`mayAlias`）：同一次激活里一个值是某节点的新分配、收到的形参，或未知；两个不同节点的新分配、或新分配与收到的值，永远不是同一个资源；
- 冲突判定 `resourceConflict`：两者都有外部效应（外部世界按书写顺序），或碰同一资源的重叠部分而其中一个写；
- 必须的排序 `requiredOrderings`：一张图里每一对冲突的节点（不同分支臂里的除外），以及图是否已按数据或顺序边排了它们。

事实种类 `core.resources` 是节点的资源读数，`camel inspect --facts` 打印它；分析还有一个可打印的口，列出每个函数的资源实例与填好的资源集，评估读实例数用它。

### 7.3 一份算子记录

原生算子的资源、规律、纯度与 `panic` 只写在 `.cml` 的无体声明上，C++ 只登记执行器；标准资源（`console`、`clock`、`env`、`fs`）也在 `.cml` 里声明。没有函数体的声明访问的就是子句列出的，`pure` 就是什么都不列。没有任何声明的原生算子按保守读法：读写每个操作数。

### 7.4 实例化与检查

- **按实参填**：不写子句是开放的资源变量，由使用处实参的静态类型填上；填好的资源集是实例键的一部分，与类型实参同等地位，上下文参数与普通参数没有区别。函数自己推出的类型是带形参引用的开放子句，从不因调用者回写；每个调用点用实参的静态类型填变量，填出相同资源集的调用点共用一个实例。`each` 的体与条件不另立实例，是外层函数体的一部分，区域效应由同一个分析给出。
- **函数类型的同一性含子句**：类型统一时资源变量按实例化填，不按子类型放宽；模板的类型打印带形参引用的子句，实例的类型打印填好的资源集。
- **检查**：`uses S` 写在声明上，函数体自己直接的访问必须在 S 之内，否则 `UsesPromiseViolated`，经函数形参带进来的不算超出；`uses only` 与 `pure` 在实例化处比填好的资源集，诊断点名哪个资源、缺哪一项，不改变计数；只读资源被写、方向矛盾、规律矛盾在声明处报。原子块（`do atomic`）的检查是 `AtomicNested`、`AtomicUnknownFootprint`、`AtomicListedUntouched`、`AtomicEntryNotAResource`：块要锁的就是分析给出的这个块的足迹（写了资源列表就只是所列）；并发要求是块的属性，资源声明上没有表达它的写法。
- **提交检查**读同一份分析：内核在冻结的图上核对图的资源声明与它实际的足迹。
- **排序与规律**：同一资源上两次写能否交换，看这两次写各自操作的规律，都是 `unordered` 才可交换。规律有消费者：被后续 `overwriting` 写覆盖、其间无人读的写可以删；相邻的同样 `idempotent` 写合并；`std::prl` 可以交换 `unordered` 的写。
- **变换派生的函数类型**（求导、`split`、`transpose`、去函数化、区域提取、故障隔离）拷贝或改写子句时用这一套表示与形参引用，不各自拼签名。
