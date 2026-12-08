# 资源效应系统重建规格

本稿是资源效应系统从底层重建的施工规格。语义以 `docs/design/release/principles.cn.md` 3.3、5.2 为准，修订面见 `resources-revision.cn.md`，专题见 `docs/design/release/evaluation/resources.cn.md`、`effect-facts.cn.md`。现状的读数在第 1 节。**锚点是符号名，行号只作参考**：本稿行号读自 `integration` 的 `d7302325ab`；2026-12-09 对着 `a2e95f0eba` 重读时有 12 处漂移，逐条记在下面（**按符号名读，不按行号读**）。

## 0.0 重读记录（2026-12-09，对着 `a2e95f0eba`）

仍然成立的：`core/resource_semantics.h` 的 `ResourceModifiers`/`ResourceSpec`/`ResourceSignature`/`Mode`（文件在公开层 `src/kernel/include/camel/core/`）；`builder_resources.cpp` 的 `measureInferredResources`/`orderEffectsOnOneResource`/`checkInferredResources`/`readUnknownValue`；`gct/builder.cpp` 的 `resourceSignatureOf`；`builder_modules.cpp` 的 `NativeResourceMismatch`；§0 的删除目标（`exclusive`、`graph::draft`、`graph.Draft`、`standardResourceNames`、`isWriteOfProgramState`、`resource_transition.h` 的“implemented twice”注释）都还在，没被谁提前删；§3 的前提已满足（`camel/runtime/node_operator_view.h` 在，`src/stdlib/transforms/node_operator.h` 已不在，四个视图头已在 `src/kernel/graph/include/camel/graph/`）。

漂移的 12 处（页上写法 → 现尖）：
1. `reachOfCall`：页 `:1175` → `builder_resources.cpp:571`。
2. `"$resources:"` 隐藏绑定：页 `builder_generics.cpp:2130-2155` → 现 `:1551`。
3. `type/composite/func.h:399` **不存在**（该头现 387 行）；`func.h` 的 `resources_`、`func.cpp` 的相等比较要按符号重新定位。
4. 行数：`gir/builder_resources.cpp` 页 2009 → 1947；`runtime/resources.cpp` 页 3419 → 3253（后者页上“六项提交检查”未给符号名，R1/R2 要重新点名）。
5. `test/cases/effects` 页 79 例 → 现 **81 例**。
6. 页“约 340 个含 `uses`/`pure`/`resource` 的用例”：按关键字在 `test/cases/**/*.cml` 数到 **312**，口径不同，R0 要重数，不拿 340 当基线。
7. `parser.cpp:1313` → 文件已拆，现 `src/parse/src/syntax/parser.cpp`（`parser_type.cpp` 同目录）。
8. `resource_transition.h` 实际路径 = `src/compile/include/camel/compile/gir/resource_transition.h`（编译层公开头），不是“内核 `gir/` 旁”。
9. 页首原写“行号取自 `d7302325ab`”，尖已到 `a2e95f0eba` ⇒ 本页改为**锚点写符号名**。
10. `ResourceClass` 现 **6 档**（`Unknown`/`Variable`/`Object`/`Foreign`/`Ambient`/`Handle`），页 §0 只提 `Variable`/`Object`；“`Ref` 归句柄”要对着 `Handle` 与 `Object` 两档判，不是删一个枚举值。
11. 诊断条数：`registry.tsv` 里资源/原子相关现有 **44 条**（页按 11+4+6+8=29 拆），R1 的“新诊断登记”按现表重数。
12. 迁移面：`ResourceSignature` 的读者 **42 个文件**、`declareResources` **38**、`ResourceModifiers` **13**，比页上“约 45 处构造点”要按现尖重数。

## 0. 为什么重建，而不是在现有机制上改

新语义要的东西，现有机制里没有落脚处，硬加会把现有的毛病一起保留下来：

- **没有"资源变量"。** 今天的 `ResourceSignature::Mode::Generic` 是"类型什么都没说"，`anyOf` 是"说不出名字的兜底"，`readUnknownValue` 把没写子句的函数值读成"全局"。新语义里"不写子句"是一个按实参填的变量，"至少 S""只许所列""引用形参"是三种不同的东西。往 `Mode` 里加一档或加一个布尔，五六处读者各自决定变量参不参与，漏读的地方静默通过。
- **足迹算了三遍。** 编译期 `gir/builder_resources.cpp`（2009 行，草稿上）、内核 `runtime/resources.cpp`（3419 行，冻结图上，给提交检查）、`runtime/effects.cpp` 的 `EffectSummary`（核心事实）。`resource_transition.h` 自己写明"implemented twice"，靠一个只在测试里用的对照遍防漂移；合并规则（`uniteReach` 与 `merge`）、句柄别名规则（按类型作键与按来源 `mayAlias`）都是两份。
- **算子记录有两份真相。** `.cml` 的无体声明与 C++ 的 `declareResources` 各写一遍，靠文本比较报 `NativeResourceMismatch`；纯度另有 `OperatorTraits.pure` 一条通道；`isWriteOfProgramState` 不读资源记录。
- **修饰词挂错了地方，而且没人用。** 规律挂在资源上，新语义要挂在写操作上；`equalitiesOf`/`commute` 造好了，没有一个遍读。
- **与原则不符的分类。** `var` 单元是 `Variable` 类资源（原则：`var` 不是资源），`Ref` 是 `Object` 类（原则：`Ref` 是句柄）；`"graph::draft"`、`graph.Draft`、`standardResourceNames()` 是按名字的特例。
- **子句的语法知识散在六处**：解析器、AST builder、格式化、代码生成、`std::cml` 打印、`pass_spec_reader`。

所以按目标形态重建：新的表示、一份分析、一份记录，换上之后旧的整块删掉。不留长期并存的适配层。

## 1. 现状（只列重建要动的）

- 表示：`core/resource_semantics.h:354-420` `ResourceSignature`（`Mode`、`params`、`captures`、`ambient`、`anyOf`、`result`、`allocates`、`external`、`spelling`）；`:298` `ResourceSpec`（算子记录）；`:154` `ResourceModifiers`（六个布尔）；函数类型的 `resources_`（`type/composite/func.h:154/399`，相等比较含资源 `func.cpp:493`）；构造与改写点约 45 处，含各变换（求导、`split`、`transpose`、去函数化、`tiles` 的区域提取、故障隔离）。
- 前端：`parser_type.cpp:439-460` `parseResourceClause`（逗号列表）；`parser.cpp:1313` 资源声明；`gct/builder.cpp:1035-1205` 资源声明与分组；`:1207-1470` `resourceSignatureOf`。
- 推断与检查：`gir/builder.cpp:1860-1900`（逐体临时测量）、`builder_resources.cpp:1378-1465` `measureInferredResources`（全局不动点，不是按强连通分量）、`:1880-1982` `checkInferredResources`（`UsesPromiseViolated`）。
- 排序：`builder_resources.cpp:1544-1857` `orderEffectsOnOneResource`；经函数值的调用 `reachOfCall:1175`、`readUnknownValue:632`。
- 按资源实例化：`builder_generics.cpp:2130-2155`，只对上下文参数，用隐藏绑定 `"$resources:"+名`。
- 内核侧：`runtime/resources.cpp`（`FootprintWalk`、`Resolver`、提交检查六项）、`runtime/effects.cpp` 与 `effect_walk*`、`core_facts.cpp`、`atomic_region.cpp`、`execute/atomic_locks.cpp`。
- 算子记录：`OperatorTable::declareResources`（约 20 个模块）、`.cml` 无体声明（约 40 个文件）、`builder_modules.cpp:600-700` 比对。
- 诊断：前端 11 个、推断后 4 个、原子 6 个、提交期 8 个（码与位置见 `registry.tsv`）。
- 测试：`test/cases/effects` 79 例；含 `uses`/`pure`/`resource` 的用例约 340 个；C++ 测试遍 `resources.cpp`、`atomic.cpp`、`region_effects.cpp`、`resource_transition.cpp`。

## 2. 目标形态

### 2.1 一套表示（内核 `core`）

- **访问** `Access`：资源键、读或写、写的规律（只对写有意义）。
- **资源键** `ResourceKey`，只有三种：
  - 外部资源（声明的限定名）；
  - 句柄（`Ref` 与 `#resource` 类型的值，按来源区分）；
  - 形参引用（"第 i 个函数形参带的资源"，即资源变量）。

  没有 `Variable` 类、没有 `Object` 类、没有"说不出名字"的类。`var` 不是资源：`var` 形参是多交出一个值，不进资源集。
- **资源集** `ResourceSet`：一组访问，加一个"全局"标记。"全局"只用于宿主传入、没有声明资源的函数值，和没有记录的原生算子。
- **资源子句** `ResourceClause`，挂在函数类型上，四种之一：
  - 开放（不写）；
  - 至少 S；
  - 只许（选择项列表）；
  - `pure`，即"只许 `*`"的简写，表示里就是"只许"。

  子句里可以出现形参引用。
- **实例化**：资源变量由使用处实参的静态类型填上。填好的资源集作为实例键的一部分，与类型实参同等地位：上下文参数与普通参数一样，删去 `"$resources:"` 隐藏绑定。
- **方向与规律分开**：
  - 资源声明带方向（可读写、`readonly`、`observed`）与写操作的默认规律；
  - 写操作的记录带自己的规律（`unordered`、`idempotent`、`overwriting`），蕴含关系在一处定义（`overwriting` ⇒ `idempotent`；`observed` 资源的写满足全部）。
- **标签**：资源声明可带库定义的标签。
- **选择项** `Selector`：`[var]` 加一个对象。对象是资源名或分组、`*`、`handle`，或一组性质（方向、规律、标签）。匹配按"至少具备"，规律按蕴含算。

`ResourceSignature`、`ResourceSpec`、`ResourceModifiers`、`Mode`、`anyOf`、`external` 布尔整体由上面替换，不保留旧名作别名。

#### 2.1.1 旧字段在新表示里的对应

R1 一次把读者迁完，旧类型同步删除；下面每一项都有去处，不留临时映射。

- `ResourceClass` 六类：
  - `Variable` 删（`var` 不是资源）；
  - `Object` 归句柄（`Ref` 是句柄）；
  - `Foreign` 与 `Ambient` 归外部资源；
  - `Handle` 归句柄；
  - `Unknown` 由资源集的"全局"标记表示。
- `anyOf`（可能碰到、却说不出是哪一个）：能说出是哪个的，落成具体的键；说不出的，落成本类里的通配键——"某个句柄"是来源未知的句柄键，与每个句柄键冲突；"某个外部资源"是外部资源的通配键，与每个外部资源键冲突。只有连类别都说不出时，才用资源集的"全局"标记。不拿"全局"代替"某个句柄"：那会把精确的答案换成最保守的答案，冲突就不再被单独报出来。
- `captures`（闭包握着的句柄）：握着的句柄就是句柄键，来源记"第 i 个捕获"。句柄键的来源有四种：形参、捕获、新建、调用结果。闭包类型提到它握着的全部句柄（原则 3.3"握着什么，类型就提到什么"）。
- `result`（结果与某个形参是同一个句柄）：记在句柄键的来源上，结果的来源是"第 i 个形参"。
- `allocates`（新建句柄）：来源记"新建"。
- 访问方式 `ReadModifyWrite` 记成一次读加一次写，两次可以被别的访问隔开。`AtomicUpdate`（`fetch_add`、`set_if_null`、`compare_and_set` 这类只收值的原子操作）是第三种访问"更新"：读与写不可分，中间不插入别的访问。它的等式照常由操作的规律给：`fetch_add` 是 `unordered`，`set_if_null` 是 `idempotent`，`compare_and_set` 没有。所以 `AccessKind` 是读、写、更新三种；"更新"不用规律位冒充，否则 `compare_and_set` 就被误当成可交换的写。
- `external`：不单独存，资源集里有外部资源键即是。
- `spelling`：是一个只读的外部资源（原则 3.3"只读的资源（`graph`、`spelling`）"），声明成 `readonly` 资源，记成对它的读，不单独存字段。
- `readonly`、`observed`：是资源声明上的方向，读者经资源键查声明，不随每次访问复制。
- 写的规律是一个集合：一次写可以同时满足几条（如 `unordered` 加 `idempotent`），蕴含按集合算；空集是最常见的情形，即这次写不满足任何等式，照常排序。
- `ResourceRegion`（访问资源的哪一部分）：资源效应只到资源一级（图编辑裁定"循环变换合法性只到资源一级，不做下标一级的事实"），所以它不进语言层的 `Access`。R1 期间留在算子记录上、只给现有的冲突判定与排序读；R2 统一分析接手时从共享分析里拿掉，`tiles` 等需要分块信息的，在自己的编译里求，不经资源集。
- 写的规律：在写操作的记录上，资源声明给默认值；访问上存的是这次写所用操作的规律。

### 2.2 一份分析（内核 `facts` 层，读图视图）

- **足迹只算一次。** 一个分析在图视图上算节点与函数体的足迹，草稿与冻结图都经视图读。编译期建图、排序、推断，提交检查，核心事实，都调它。
- **删掉的重复实现：** `builder_resources.cpp` 的足迹走查、`resource_transition.h` 与它的对照测试遍、`runtime/effects.cpp` 的 `EffectSummary` 自己的一套（由分析的结果派生）、两份合并规则、两份句柄别名规则。
- **遮蔽**（自己的 `var`、不逃出调用的闭包）只在这个分析里实现一次。
- **推断按调用图的强连通分量自下而上求最小不动点**，与原则一致。推出的资源集总能写成子句：形参引用就是变量，不再有写不出的部分。

### 2.3 一份算子记录

- 原生算子的资源、规律、纯度、`panic` 只写在 `.cml` 的无体声明上；C++ 只登记执行器，不再登记资源。删去 `declareResources` 的资源部分、`NativeResourceMismatch` 的比对、`OperatorTraits.pure` 通道。
- `isWriteOfProgramState` 一类判断改读记录。
- 标准资源（`console`、`clock`、`env`、`fs`）在 `.cml` 里声明，删去 `standardResourceNames()`。
- 没有函数体的声明，访问的就是子句列出的；`pure` 就是什么都不列。

### 2.4 一份子句语法

子句的解析与打印收成一个组件：方括号多项、`only`、`*`、`handle`、性质、形参名。解析器、AST、格式化、代码生成、`std::cml` 打印、`pass_spec_reader` 都用它，不各写一份。

### 2.5 检查

- `uses S` 写在声明上：函数体自己直接的访问在 S 之内，否则报 `UsesPromiseViolated`。经函数形参带进来的不算超出。
- `uses only`：在实例化处检查填好的资源集是否落在选择项里，新诊断点名哪个资源、缺哪一项；它不改变计数。
- 只读资源被写、方向矛盾、规律矛盾：在声明处报。
- 原子块的检查保留 `AtomicNested`、`AtomicUnknownFootprint`、`AtomicListedUntouched`、`AtomicEntryNotAResource`；`exclusive` 及其诊断全部删去。并发要求是块的属性，不是资源的属性：写着 `do atomic` 的块就是不交错的范围，锁的就是统一分析给出的这个块的足迹（写了资源列表就只是所列）；资源声明上没有表达并发要求的写法。各轮与自身是否冲突（`roundConflictsWithItself` 一类判定）读体里各次写的操作规律。

### 2.6 排序与规律的消费者

- 排序按实例进行，读统一分析的键。两次写能否交换，看这两次写各自操作的规律：都是 `unordered` 才可交换。
- 规律必须有消费者，不能只是写在记录上。这一步让优化遍读它：
  - 被后续 `overwriting` 写覆盖、其间无人读的写可以删；
  - 相邻的同样 `idempotent` 写合并；
  - 调度器可以交换 `unordered` 的写。

### 2.7 几处要写死的边界

- **区间与没有函数值的容器不带资源变量。** `for x in lo .. hi` 的区间是迭代空间（原则 3.6），元素是整数；只有元素类型是函数类型时，容器的元素类型才带资源变量，取放进去的函数的并集。
- **`each` 的体与条件不另立实例。** 它们是外层函数体的一部分，随外层函数的实例按具体资源排序。区域效应（`RegionEffects` 的 `body`/`cond`）由同一个分析给出。
- **实例的边界**：一个函数自己推出的类型是带形参引用的开放子句，从不因调用者回写。每个调用点用实参的静态类型填变量，填出的资源集相同的调用点共用一个实例；不同就是不同实例。所以"资源不同就是不同的实例"与"删掉一个不可达的调用不改变别的函数的资源"同时成立。
- **环上的求解**：资源集取值于程序里声明过的有限个资源与形参引用，递归与自应用在这个有限格上求最小不动点，总有解；不退回保守读法，也不报错。
- **资源集是"可能访问"的上界。** `find`、`race` 早停时体里的访问只是可能发生，排序与冲突判定照上界算，不另立"保证发生"的集合。
- **声明上的检查对谁比**：`UsesPromiseViolated` 比的是函数体自己直接的访问与声明的 S；`pure`（即 `uses only *`）是限制，在实例化处比填好的资源集。所以 `func applyPure(f: (x: int) => int) => int pure { f(1) }` 的声明成立，`applyPure(twice)` 在 `twice` 纯时通过，传有写的函数时在调用处报错。
- **函数类型的相容与打印**：函数类型的同一性含子句（种类与资源集）。`uses only` 与 `pure` 的位置按选择项匹配实参，其余位置收任何实参；类型统一时资源变量按实例化填，不按子类型放宽。模板的类型打印带形参引用的子句（`uses [var clock, f]`），实例的类型打印填好的资源集。
- **具名函数作为值**：它的类型就是它声明或推出的类型；经一个位置调用它时，它自己的形参引用按这次调用传给它的实参再填。
- **`each`、`by`、`yield` 的体**：都是外层函数体的一部分，由同一个分析给出，资源语义只有一份。
- **变换生成的派生函数类型**（求导、`split`、`transpose`、去函数化、区域提取、故障隔离）拷贝或改写子句时，用 2.1 的表示与形参引用，不各自拼签名。

## 3. 施工步骤

每一步落尖时，旧机制里被它替换的部分一并删除；每一步都附验收读数。资源这一块在整个重建期间单写者：同一时刻只有一条车道改 `core/resource_semantics*`、`gir/builder_resources*`、`runtime/resources*`。

- **R0 基线（只读，不改产品）**：在当前尖上取四组读数，作为后面每一步的对照。
  1. 探针程序的顺序边（`std::gir` 里 `order`/`sync` 边的条数与两端）：`with_log` 分别传纯函数、打印函数、写文件函数，分为上下文参数与普通参数两种写法；`timed` 传纯函数、打印函数；从 `Map` 取出的函数值；宿主回调。
  2. `test/cases/effects` 79 例与约 340 个含资源的用例的结果。
  3. 编译 `prelude` 与标准库的时间、实例数。
  4. 一张清单：三套足迹在全部 `effects` 用例上的差异。用现成的对照遍跑一遍，删它之前先拿到它的最后一份读数。
- **R1 表示与语法**：2.1 的类型、2.4 的语法组件、新诊断的登记，以及统一分析的一个可打印的口（`std::stats` 或 `std::jgir` 的一节）：列出每个函数的资源实例与填好的资源集，R5 与评估读实例数用它。旧表示的读者在这一步全部改读新表示，旧类型删除。语义此时与 R0 一致（变量暂按"全局"填），R0 的四组读数不变。
- **R2 一份分析**：2.2。删 `builder_resources.cpp` 的走查、`resource_transition` 桥与对照遍、`EffectSummary` 的独立走查。验收：
  - `effects` 用例全同；
  - 提交检查在 R0 的全部用例上与 R0 一致；
  - 若与 R0 不同，逐条落到"旧的两份里哪一份错了"，记卡，不改测试换绿。
- **R3 一份记录**：2.3，以及方向与规律分开、规律挂到写操作、标准资源进 `.cml`、`Ref` 归句柄、`var` 出资源集、删 `exclusive`、删按名字的特例。验收：`NativeResourceMismatch`、`ExclusiveUnorderedResource`、`ExclusiveReadonlyResource`、`AtomicUnlistedExclusive`、`PassExclusiveOutsideAtomic` 在树里为零；全部原生算子的记录只有一处来源。
- **R4 四种写法**：2.5 的检查、方括号子句、`uses only` 与选择项、形参引用。`UsesPromiseViolated` 的帮助正文与 `docs/diagnostics.md`、教程按新口径重写；`err_promise_through_parameter.cml` 的期望改为"实参纯时接受、有写时在调用处拒绝"。
- **R5 处处实例化**：普通参数、字段、容器元素都按资源实例化，删 `readUnknownValue` 对程序内函数值的保守读法（"全局"只留给宿主与无记录算子）。验收即 R0 第 1 组的目标值：
  - 看 `with_log` 实例里 `f(x)` 这个调用节点自己的顺序边与同步边，不看全图边数（全图还含 `sync` 块与 `GATE` 的边）：传纯函数时它与两次打印之间没有边；传打印函数时它排在两次打印之间，前后各一条；传写文件函数时它与两次打印之间没有边。上下文参数与普通参数两种写法逐条相同；
  - `Map` 取出的函数值按并集排序；
  - 宿主回调按全局。

  另报实例数与编译时间相对 R0 的变化。
- **R6 规律的消费者**：2.6。每条变换各一个用例：覆盖写被删、幂等写被合并、`unordered` 写在 `std::prl` 上不排序；结果与 `std::nvm` 一致。
- **R7 收尾**：
  - `time::timed` 改成库函数，签名 `func timed::<T, R>(f: (x: T) => R uses var clock, x: T) => (R, float)`。验收：纯 `f` 测到真实耗时，不为 0；循环里每轮都测；带打印的 `f` 可以传进来，打印落在计时窗口里。
  - `perf::timeit`、内联文件用例、`tiles` 两例照常。
  - 用户文档（`docs/language/` 资源与函数类型两章、教程第 10 章、`docs/technical/41_resources_and_definitions.md`）改到新语义。
  - `docs/design/effects/` 旧文档组随发布版替换。

## 4. 与其他车道的关系

- 拆库 S1 与视图读者迁移也碰内核与 `gir/` 的文件。R1 与 R2 要在 `s1-moves` 与 `view-include-paths` 落尖后开工；R2 的分析读图视图，正好接在视图迁移之后。
- 计时库函数那条枝不合，R7 在新系统上重做。
- 资源相关的现有卡一律并进对应的步骤，不单独修。
