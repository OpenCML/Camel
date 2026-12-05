# evaluation/ 核对记录（给决策者，不进仓库）

核对的树：`Camel-fsh-dev`，HEAD `9dd1bb473f`。行号以这棵树为准。

## 一、与实现的差距（实现欠账）

按严重程度排列。

1. **显式 `each` 的写被降成有序 `LOOP`，提交又一律拒绝 `EACH` 体里的写。** 前端 `eachRoundsConflict` 判出各轮写资源就改建有序循环，不报告（`src/compile/src/gir/builder_control.cpp:2738-2794`，判定在 `src/compile/src/gir/builder_resources.cpp` 的 `Builder::eachRoundsConflict`，1558-1610 行）；提交检查 `eachBodyWrite` 不看 `GCEachRef::unordered`，凡写非 `unordered` 资源一律拒绝（`src/kernel/runtime/resources.cpp:2771-2846`，调用在 3311）。与原则 3.6、红线 4 的例外与裁定日志 12-05"显式 `each` 的轮不再因写资源被降成有序 LOOP"冲突。连带：`atomic`、`exclusive`、原子操作的用武之地（`each` 体里写共享资源）在今天的前端上到不了；`builder_control.cpp:2803-2806` 的注释还说 `find`/`race` 尚未到达这个建图器。
2. **读与它之前最近一次写之间只有顺序边，没有数据依赖。** `orderEffectsOnOneResourceIn` 只铺 `LinkType::Order`（`src/compile/src/gir/builder_resources.cpp:1753`、`1772`）。原则 3.3"读用到它之前最近的一次写（数据边）"；后果之一：顺序边不传故障，写出故障后同一资源上之后的读照样执行（原则 3.9 的传播走数据边与同步边）。原则 9.11"两次读之间没有写 = 两次读接同一次写"这个局部模式也因此无从匹配。另见第三部分第 2 条（端口问题）。
3. **效应分析不止一套**（目标架构 2.3）。至少还有：内核事实层的效应摘要（`src/kernel/runtime/effect_walk.h`，`core_facts.cpp` 注册）；内核 `FootprintWalk`/`Resolver`/`NodeAccessTable`（`src/kernel/runtime/resources.cpp`）；建图器自己的 `BodyReach` 走法（`src/compile/src/gir/builder_resources.cpp:184-526`）；`std::cml` 的 `isEffectful`/`isPureOper` 不动点（`src/stdlib/std/cml/cml.cpp:1653-1801`）；遍边界的 `nodeHasEffect`（`src/kernel/execute/pass.cpp:1217`）；`graph.cpp` 的 `nodeMayFault`。另有一份"凭据"式的活性判定 `effectStandingOf`（`src/kernel/runtime/effects.cpp:118`，`effect_liveness.h`）仍被 `src/stdlib/std/exec/fusion_group.cpp:93-104` 读：区域出口 `GATE` 之后，"写为什么执行"应只沿边读出，这是第二份答案。
4. **`var` 形参仍被当作资源。** 签名里为每个 `var` 形参加一条 `ResourceClass::Variable` 的读写访问（`src/compile/src/gct/builder.cpp:1443-1458`），`pure` 加 `var` 形参报 `UsesPromiseViolated`（同文件 1233-1287）；`ResourceClass::Variable` 还有 18 处使用（如 `src/compile/src/gir/builder_resources.cpp:64`、`643`、`1039`，`src/kernel/core/resource_semantics.cpp:28`、`184`、`701`）。原则 3.3、3.5：`var` 不是资源，带 `var` 形参的函数照样可以是纯的。
5. **资源修饰词的等式没有遍在读。** `equalitiesOf`（`src/kernel/core/resource_semantics.cpp:391-411`）只被 `commute`（413）读；删死代码、合并、死存储消除、调度都不问 `idempotent`/`overwriting`/`observed` 的等式。`observed` 没有"不进资源集、不排序、不能被读"的任何落地：`.observed` 在冲突检查与声明解析之外没有读者。`unordered` 只用在冲突判定（建图排序与提交）。
6. **`cancellable` 不存在**：解析器的修饰词表只有六个（`src/parse/include/camel/parse/ast/resource_modifiers.h:22-29`），内核记录同样（`src/kernel/include/camel/core/resource_semantics.h:154-160`）；全树没有取消机制。
7. **`print`/`println`/`eprintln` 交回第一个实参 `T`，不是 `void`**（`src/stdlib/prelude.cml:841-874`，文档注释也写"gives back the first one"）。**`debug::print` 与 `debug::channel` 不存在**（全树零命中）。裁定日志 11-26。
8. **提交的"冲突有序"是逐对比较**：按区域里的成员两两判、每对做一次可达查询（`src/kernel/runtime/resources.cpp:2560-2628`，`orderIncomplete` 2685），不是按资源的一次前向数据流；另有"编辑前已经无序的对不拒绝"的豁免（2682-2689、`sourceLeftPairUnordered` 2650）。
9. **规则引擎还有删除保护开关** `protect_order`、`protect_faults`（`src/stdlib/rewrite.cml:97-162`，`src/kernel/runtime/writings_deletion.cpp:43`，`src/stdlib/rewrite/proof.cpp:88`）。原则 9.7"规则没有删除保护的开关"。
10. **`panic` 写在有函数体的函数上不报错**：诊断表里没有对应条目；只有 `panic` 的子句被读成"不承诺资源"（`src/compile/src/gct/builder.cpp:1225`）。`panic` 还会被打印进函数类型（`src/parse/src/ast/type.cpp:102`、`130`），原则 3.9"`panic` 也不进函数类型"。
11. **`exclusive` 在 `each` 体里、不在 `atomic` 里**：没有建图时的编译错误，只有提交检查 `exclusiveUse`（`src/kernel/runtime/resources.cpp:2850-2880`）报 `PassExclusiveOutsideAtomic`。原则 3.3 要编译错误。（第 1 条使今天的前端到不了这种形状。）
12. **`atomic` 写在 `each` 一族之外不给警告**：`atomic` 的诊断只有 `AtomicNested`、`AtomicUnlistedExclusive`、`AtomicUnknownFootprint`、`AtomicEntryNotAResource`、`AtomicListedUntouched`（`src/kernel/core/error/diagnostics/messages/semantic.cpp:2033-2187`）。
13. **退役的诊断还在**：`CapturedVarWrittenAfterTheClosure`、`CapturedVarHandedToVarParameter`（`semantic.cpp:1873-1890`）。裁定日志 12-05 删去"闭包提到的 `var` 不得再赋值"。
14. **资源推断是全程序轮转求不动点**（`src/compile/src/gir/builder_resources.cpp` 的 `measureInferredResources`，1378-1400 行），不按强连通分量、不按编译单位。结果相同，但与"编译单位是模块、单位独立编译与缓存"（原则 10.3）不合。
15. **导出函数推出的资源变化时的警告没有实现**（诊断表无此条）。悬停显示推出的资源未核实。
16. **第三方漏声明的提示是一行 WARN 日志**（`src/kernel/core/module/introspect.cpp:307-330`），默认日志阈值下用户看不到；也不是诊断，不能按诊断过滤与 `explain`。
17. **`bench::timeit` 在 `perf` 模块里**（`src/stdlib/perf.cml:40`）；`src/stdlib/time.cml:41` 的注释写"module `bench`"。
18. **"可自由安排"第四项按算子表判，不按程序值判**：`arrangeable.h` 的 `noAccessToWrittenResource` 注释写"a read of a resource some operator writes ... does not"（`src/kernel/facts/include/camel/facts/arrangeable.h:69-75`）；本组文档按"这个程序值里有没有写者"判。
19. **"握着什么，类型就提到什么"在造闭包的节点上的检查没有找到**（足迹里有捕获绑定 `Capture`，`src/kernel/include/camel/core/resource_semantics.h:94`；未找到在 `BIND` 处核对类型提到所握句柄的代码）。置信度中等。
20. **`each` 体里给外面的 `var` 赋值**：没有找到专门的诊断（`semantic.cpp` 里 `Each*` 只有 `EachBodyGivesNoValue`、`EachFallbackToOrderedLoop`）。置信度中等。
21. **过时的注释**：`src/compile/src/gir/builder_diagnostics.cpp:378-386`、`703-705` 说区域 `GATE` 把写当作普通输入收下，实际是同步前驱（`src/kernel/runtime/region_roots.cpp:241-249`，`setSyncInputs(gate, carried)`）；`src/compile/src/gir/builder_resources.cpp:1541-1544` 还在讲 `var` 单元与 `recordWrite`、`collapseNonEscapingVariableReads`（均已不存在）。
22. **经调用进入另一个 `atomic` 块**只在运行时拒绝（`src/kernel/include/camel/execute/atomic_locks.h:15-17`）；文档写成"编译期已知的被调函数报编译错误"，前端没有这一条。

已核对、与文档一致的（供参照）：控制边已删净（`ctrlInputsOf` 等零处，边种类 `Norm/With/Order/Sync`，`src/compile/include/camel/compile/gir/types.h:24-33`）；区域出口 `GATE` 一个数据输入加同步前驱（`region_roots.cpp:90-260`，建图处 `builder_diagnostics.cpp:375-738`，`graph.inline` 共用 `src/stdlib/graph/txn.cpp:779-853`）；执行集合只沿数据边与同步边（`src/stdlib/std/exec/graph_runtime_support.cpp:180-240`）；执行前驱只有 `executionPredecessorsOf` 一处列举、`std::prl` 读它（`src/stdlib/std/prl/taskflow.cpp:1278-1330`）；`core.arrangeable` 单点（`arrangeable.h`）；修饰词矛盾组合在声明处报错（`resource_semantics.cpp:275-295`，`src/compile/src/gct/builder.cpp:1046-1065`）；冲突判定单点 `accessesConflict`（`resource_semantics.cpp:424-432`），读写不交换、`unordered` 只换写与写；`console` 一个资源三条通道、写标准错误与读标准输入前刷标准输出（`src/kernel/utils/console.cpp:33-38`，`src/stdlib/io/operators.cpp:215-228`）；四个标准资源（`resource_semantics.cpp:767-774`）；`#resource` 标准标签（`src/kernel/core/tags.cpp:202-215`）与 `HandleTypeNotNominal`；`Ref` 与三个原子操作（`src/stdlib/state.cml:40-95`），`RefContentHoldsRef`；`atomic` 的锁集合存为区域端口与参数类型（`src/kernel/runtime/atomic_region.cpp`），`std::prl` 按规范顺序一次拿全、出故障释放、顺序后端不拿锁（`atomic_locks.h`，`taskflow.cpp:2291`）；`VarArgumentSameRoot`、`VarContextParameterCannotBeBound`、`ClosureAssignsCapturedName`（三种改法）、`TopLevelVarMutable`；内联给被拼进来的效应连顺序边（`src/kernel/runtime/draft_inline.cpp:1903-2354`）；`time::timed`（`src/stdlib/time.cml:45`）；`graph::check_pass_boundary`（`src/stdlib/graph/module.cpp:108`）；`camel inspect --copies`（`src/tools/camel-cli/config.cpp:991`）；提交检查按"草稿是否加了访问"分档（`commitAddsAccess`，`resources.cpp:3323`），遍边界检查按构建开关（`resources.cpp:3396-3410`）。

未逐行核实的：故障传播在三个后端上的一致性与"报规范顺序里第一个故障"；终止前清理与终结；点名语句 `a;` 上链的具体实现位置（链位 `GATE` 的机制在 `src/kernel/graph/chain_place.h`、`builder_helpers.h`）；"块里按求值顺序排、同一语句里不同资源的效应也排"。

## 二、旧文档里没写进新文档的

effects/README.cn.md：
- `std::strip_debug` 显式剥离 `observed` 写的遍、"导出遍把 `observed` 当恒等"：原则没有，属于具体遍的选择，删。
- "调度：其余的写只执行一次"：与原则一致但无需单列，并入修饰词表。

effects/edges.cn.md：
- `println(x)` 返回 `x`（第 3 节）：被 11-26 裁定推翻。
- 第 2 节的"更正"与"保守的写者集合登记表"：`var` 单元取消后无对象。
- 第 4 条 `std::opt::ctrl` 改名 `std::cxx::order`（顺序边的传递约简）：属于 `optimizer/`。
- 第 5.1 条 `JOIN` 的端口布局、4.5 条"`JOIN` 用到第 0 个端口"：原则 2.2 已无 `JOIN`，端口组属 `graph-model/`；新文档只写"分支用到条件与被选中臂的值"。
- 第 5.5 条"规则不新造、不复制、不挪动访问"：被 12-06 的 9.11 修订取代。
- 第 6 节区域端口能被谁读：属 `graph-model/`。
- 第 5.8 条"没有所属节点的区域只是分组标记、遍可以溶解"：对 `atomic` 区域不成立，新文档改写为"`atomic` 区域没有所属节点但不可溶解"。
- 4.6 条"顺序边两端都是效应节点或可能出故障的节点"：改成"访问资源的节点或可能出故障的节点"，因为读与之后的写之间有顺序边（原则 3.3）。

effects/derived-properties.cn.md：
- `state` 模块里 `get` 不声明 `panic`、句柄检查是不变式断言：实现细节，删。
- 草稿查询哪些声明对草稿的读、句柄相等与 `creation_id` 不声明：属 `graph-editing/`。

effects/analysis.cn.md：
- 第 1 节"同一件事的七种算法"：现状，移入本记录第一部分第 3 条。
- 效应遮蔽、`:var/new` 单元的逃逸判定、"变量单元与 `any object`/`any handle` 不动"：`var` 不是资源后无对象。
- `para::unordered_map`、"`map`、`filter` 声明改为 `pure`"、`lib/opt/opt.cml` 里 `map` 改 `foreach`：被 12-05 裁定推翻。
- `EffectNotExecuted`、`IgnoredSideEffect` 的删除、`console` 合并、同步块当值：已落地或已进原则，不再单列。
- 声明里写 `any unknown` 覆盖说不出的访问：原则没有这个写法；新文档只说"声明写到了那一类的顶元"，具体写法未定（见第三部分第 7 条）。
- R3 的步骤、验收清单、ECOOP 证明文件的引用：过程。

effects/liveness-fills.cn.md：整份数表（六处填充点、字段计数、提交号）是现状测量，删；只保留"活着的区域的结果必在执行集合里"这条执行器不变式（写进 `evaluation.cn.md` 第 8 节）。`effectStandingOf`/`isWriterWithLaterRead` 的"洞"移入本记录第一部分第 3 条。

effects/plan.cn.md：
- 步骤表、风险、测试清单、诊断码的数值：过程。
- 用 `Stream` 当句柄的例子与"`Stream` 的第一个落地"：原则 5.4 定"流不是句柄，流是值"，例子改成 `Conn`。
- `wait`、前缀 `sync func`、`VarParamInAsyncFunction`、`CapturedWriteInAsyncFunction`：已退役。
- Q2（导出资源变化警告的基线）：新文档定为"模块缓存里单位上一次的接口"（见第四部分）。Q5（发布推断集还是子句）：原则 3.3 已定为子句。Q1、Q4 的答案写进新文档（`#resource` 只贴命名类型；交出句柄的来源由函数体推出）。
- `ResourceSignature` 的位集布局、`OpenFunctionType::setResources`：实现细节。
- "`pure` 加 `var` 形参是 `UsesPromiseViolated`"：被原则推翻。

state/README.cn.md：
- 规则二（可变单元活不过它的调用）、效应遮蔽恒成立、`var` 单元放调用帧：11-15 起作废。
- 标准写法表里的"缓存、记忆化：库里的函数变换 `memo(f)`"：原则与标准库都没有 `memo`，删；代价第 6 条改成"自定义缓存放进 `Ref`"。
- 代价第 5 条"保守判定的误拒"（闭包交给函数值时的逃逸误判）：随规则二作废。
- 第 8 节待审定列表：已定。

state/local-resources.cn.md：第 5 节"待定：是否推广成通用构造"已由 12-05 裁定关闭；"编辑一步失败报成故障"属 `graph-editing/`。

concurrency/README.cn.md：
- 第 5 层"事务（以后，由库提供）"与待定的事务形状：不属 0.3.0，删。
- 待定"`exclusive` 资源在 `each` 一族之外使用是否提示（倾向不提示）"：原则没有，删。
- "实现顺序：排在 CC 截稿之后"：过程。
- 例表里的 "HTTP 连接池、ORT 会话"：0.4.0 领域库，新文档泛化为"连接池"。

## 三、原则里的问题（只报，不改）

1. **3.4"可自由安排"的谓词缺一项。** 原文是"纯、不会出故障、并且已知会终止"；按 3.3，`pure` 允许读，于是一次 `get(r)` 满足三项，可按 3.4 在内联后不连顺序边、移出循环体——但 3.3 要求它与之后的 `set(r, …)` 之间有顺序边，挪过去就读到另一个版本。旧设计与实现（`arrangeable.h` 的 `noAccessToWrittenResource`）都有第四项"不读本程序里被写的资源"。新文档写了四项，作为三项在资源上的推论；建议原则补上。
2. **3.3"读用到它之前最近的一次写（数据边）"没有端口。** 3.1 说数据边的端口来自被调函数的签名并带角色；`get(r)` 的签名里没有"上一次写"这个端口，外部资源的读（读文件）更没有值从写流到读。要么在 3.1 的角色里加一种"版本"端口，要么把这条依赖说成别的边（例如一种传递"被用到"的同步边）。9.11 的"两次读接同一次写是局部模式"依赖这一条的落法。
3. **3.3 资源分量进特化键，5.2 说效应限定不参与函数类型的同一性，10.3 的实例键只写"模板身份 + 类型实参 + 常量实参"。** 两个只差资源子句的实参类型在 5.2 下是同一个类型，按 10.3 会被合成一个实例，与 3.3 冲突。需要在 10.3（与 5.5 的实例化）里写明资源分量进键。
4. **3.5 有两条同名的"闭包捕获的是值"**（第 195、196 行），内容部分重复，宜合并。
5. **9.7 与 9.11 的措辞不一致。** 9.7 第 2、3 条说规则"只能删除自己点名的访问"；9.11（修订后）允许规则删除、复制、挪动匹配到的访问，条件是每个资源上的访问序列（次数与先后）不变，删除一次写只在条件证明了没有别的读者时才对。9.7 的说法比 9.11 宽，宜照 9.11 改写。
6. **3.3"只有 `cancellable` 资源或算子上的效应可以被取消"**：资源用修饰词声明，"算子可取消"怎样声明没有写（签名里没有对应的词，9.3 的算子记录项也没列它）。
7. **"说不出资源"的声明写法**：3.3 说没写资源子句的原生算子按写"全局"资源对待，但没有给出一个函数类型怎样**显式**写"可能碰任何资源"（旧设计用 `any unknown`）。高阶函数的形参若要接受任意函数值、又要写子句，目前写不出来。
8. **2.1 与 2.2 对 `atomic` 的位置没说清**：2.1 说 `atomic` 块是"一个区域，带着它要锁的资源集合"，2.2 只说"结构节点拥有区域"、十种节点里没有 `atomic`。它是没有所属节点的区域，却有语义、不能溶解，这是区域里唯一的一种；宜在 2.2 写明（或交给 `graph-model/` 定）。
9. **3.1 的边定义没有说出口 `GATE` 的同步前驱不成链。** 同步块的语句之间是一条链（每条至多一个前驱、一个后继），而出口 `GATE` 有多个同步前驱、彼此不连边。原则只在"同步边"条下并列两种来源，没有说两者的形状不同；实现与本组文档都按"出口 `GATE` 可以有多个同步前驱"做。
10. **3.9（故障）没有分到任何主题组。** 主题分组表里没有错误与故障；本组只写了故障在求值中的传播、`attempt` 的边界与终止清理，`T?`/`T!` 的类型规则、各算子的故障留给 `types/` 与 `operators/`。建议在分组表里写明归属。

## 四、本组文档里我补的设计（原则没写，需要决策者认可）

1. 导出函数推出的资源变化时的警告，基线是模块缓存里这个单位上一次的接口（`resources.cn.md` 第 5 节）。
2. "可自由安排"的第四项（见第三部分第 1 条），按"这个程序值里有没有写者"判（`evaluation.cn.md` 第 5 节、`effect-facts.cn.md` 第 2 节）。
3. 经调用进入另一个 `atomic` 块：编译期已知的报编译错误，经函数值的在进入时是故障（`concurrency.cn.md` 第 4 节）。
4. 资源推断按编译单位求不动点，别的单位读接口里的效应摘要（`resources.cn.md` 第 5 节）。
5. `observed` 的写也挂在区域出口的 `GATE` 上（`evaluation.cn.md` 第 3 节）：原则只说"遍不能删除或合并它"，不挂就会因没人用而不执行。
6. 原子更新作为第三种访问方式：同一函数里照常排序，`each` 的不同轮之间不与自己冲突（`concurrency.cn.md` 第 3 节；实现已是这样，`resources.cpp:2923-2936`）。
