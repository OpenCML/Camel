# 图的内存形状

## 1. 为什么有这一篇

语言只有一种程序表示：图（原则 2.3）。遍、规则、后端、导出器、调试器读写的是同一份东西，所以它的形状必须只在一处规定。这一篇写那一处：一个节点在内存里是什么、输入存在哪里、各种节点有哪些端口组、区域怎样记、读图的人经由什么读。图由什么组成的语言层规定在 `docs/design/release/graph-model/`（`model.cn.md`），这里写它在内核里的落点。

读者要关心的有两件事：

- **改一种节点或一个端口组**：只改节点种类表这一处，读者按组名取输入，不数位置。
- **加一个读图的谓词**：写在 `GraphView` 上一次，冻结图与草稿两种形态共用，不在两边各写一份。

## 2. 冻结图的布局

`GCGraph`（`src/kernel/include/camel/runtime/graph.h#GCGraph`）是提交后的版本：不可变，放在图空间里。

**节点按块存放。** 节点编号 `NodeId`（`gc_node_ref_t`，32 位）就是位置：第 `ref >> kNodeChunkShift` 块的第 `ref & (kNodeChunkNodes - 1)` 个。一块 `kNodeChunkNodes`（256）个节点，块是 `GCNodeChunk`，自带引用计数 `shares`；一个图版本是块的目录，两个版本共享没有改过的块。块里是：

- 定长的节点记录 `GCNode`：种类、标志、值的类型编号、数据槽位 `dataIndex`、输入表里的起点与各组分界、负载位置；
- 几列与节点平行的数据：源码位置 `origins`、所在区域 `regions`、数值许可 `permissions`、标签集合 `attrs`。一列在整张图里都取默认值时不存，图上的 `hasRegions`、`hasPermissions`、`hasAttrs` 说明有没有；
- 输入表 `edges`：每个节点一段；
- 负载区 `payload`：按 8 字节的字为单位。

**输入表里一个节点的输入是一整段，切成四组**（`GCNode::inBegin` 与 `withOff`、`syncOff`、`orderOff`）：普通角色的数据端口、上下文角色（`with`）的数据端口、同步前驱、顺序前驱。同步前驱包括资源上的读到它之前最近一次写之间的同步边（结构规则见 `docs/design/release/graph-model/model.cn.md` 第 5.2 节）。读法是 `normInputsOf`、`withInputsOf`、`syncInputsOf`、`orderInputsOf`。每条边只存一次，存在读它的一方；谁读了一个节点是使用索引的事：它由输入表推出，是事实层的派生数据（`facts.cn.md` 第 4 节），不是图版本的成员，按同样四组给出 `norm`、`with`、`sync`、`order`。

**负载**按种类解释，都是平凡可复制的小记录：

- `FUNC`、`BIND`：`GCFuncRef`，被调图在图的引用表里的下标；
- `OPER`：`GCOperBody`，算子编号 `OperId` 与选中的签名类型；算子的实现由执行计划解析，不写在节点上；
- `PICK`：`GCPickBody`，臂数；
- `LOOP`：`GCLoopRef`，循环的形式、可迭代对象的形式、收集槽数；
- `EACH`：`GCEachRef`，各轮结果的汇合方式 `EachJoin`（`collect` 按位置、`keep` 留下条件成立的轮、`arrived` 按到达编号）、迭代空间的形式（数组，或按下标迭代的范围），写了 `do atomic` 时还有它锁的资源集合：外部资源按名字记在负载里，句柄是 `EACH` 的一组输入；
- `CALL`：`GCCallBody`。

`DATA`、`PORT`、`GATE`、`JOIN` 没有负载。`JOIN` 也没有自己的输入：各段读什么由段里的节点记着，各段是它拥有的区域。种类是否带负载、带多大，由种类表回答（`kindFactsOf(kind).bodyBytes`），封印检查据此要求带负载的种类必须有负载。

**图一级的数组**在 `GCGraphNativePayload`：区域表 `regionTable` 与各区域的形参 `regionPorts`、三组端口（`normPorts`、`withPorts`、闭包 `closure`）、写法日志 `writings`、入口、出口、输出与返回节点。另有引用表（`refs()`，按角色标记被调、嵌套、静态函数值、规则、派生来源）、静态数据区与帧布局（`FrameLayout`）。`GCGraph::flags()` 的位记录三件事：有多种写法、是 `#impl` 函数的语义体、出口遇到故障时怎样处理（`GraphExitBehavior`，两位）。

**数据槽位**：`dataIndex` 为正是运行时帧里的槽位，为 0 表示没有，为负是静态区下标的相反数。槽位怎样分配属于执行计划（`facts.cn.md` 第 5 节），图只记静态的那一半。

**被删节点的位置**：一个节点被改写删掉后，编码默认保留它的位置，记录的种类是 `Dead`、没有输入，编号不复用；死位超过一半时整张图重新编号（见 `graph-store.cn.md` 第 4 节）。凡遍历节点的读者跳过 `Dead`（`GCGraph::nodes()` 就跳过）。

## 3. 节点种类表与端口组

存下来的种类是 `GCNodeKind`（`src/kernel/graph/include/camel/graph/stored_kinds.h`），数值是图格式的一个字节，从不改号，也不复用：已经删掉的种类留着空号并写明去处。读图的人看到的是十一种节点 `NodeKind`（`graph_view.h`：`Data`、`Port`、`Oper`、`Func`、`Call`、`Bind`、`Pick`、`Loop`、`Gate`、`Each`、`Join`），两者的对应在 `src/kernel/graph/node_kind_table.h#kStoredKinds` 写一次，`nodekind.cpp` 把它暴露成 Camel 的枚举 `NodeKind`。

端口组只在 `node_kind_table.h#kindInfo` 里声明一次。一个种类按"普通"与"上下文"两段输入各列出它的组：组名、个数（定数或"其余全部"）、是否带条件。例如 `CALL` 的普通段是 `Args`、上下文段先是被调的函数值 `Callee`（一个）再是 `ContextArgs`；`PICK` 的普通段是选择子 `Selector` 与每臂一个结果 `ArmResults`，上下文段是 `match` 各情形比较的值 `CaseValues`；`LOOP` 依循环形式有 `Iterable`、`InitialState`、`BodyResult`、`CondResult`、`RoundPort`；`EACH` 是 `Spaces` 与 `RoundResults`；`GATE` 是值 `Value` 与区域的写 `RegionWrites`。读者用组名取（`portsOf(view, node, PortGroupId::Callee)`），不数位置。两条规则让组的起点是常数偏移：定数的组排在"其余全部"的组之前；有条件的组由一个 `PortShape` 一次决定。表里还写每个种类拥有哪些区域（`ownsRegions`、`regions`），`GraphDraft::eraseNode` 等据此在节点离开时带走它的区域（`ownsControlRegions`）。加一个种类或端口组，编译会在所有按种类分支的 `switch` 处停下，那些 `switch` 就是要补的地方。

## 4. 区域

区域是同一张图里的一块，与外层共用帧。存的记录是 `GCRegion`（定长，无填充字节，按字节比较与散列），含：

- `kind`（`GCRegionKind`）与 `parent`；区域 0 是函数体；`exit`（`GCRegionExit`）说出口交出一个值（`Value`），还是交出一串、由交付逐个发出（`Spread`）；
- 控制区域有 `owner`（拥有它的 `PICK`、`LOOP`、`EACH`、`JOIN` 节点）与 `index`（第几条臂，或 `JOIN` 的第几段）；
- `result`：区域交出的值所在的节点；
- 形参端口的起点与个数（`regionPorts`），与形参的名字和类型 `params`；
- 标签集合 `attrs`、源码位置 `origin`；
- 内联区域另记被内联函数的名字（`inlineName`）、它所在版本线的标签（`inlineOf`）与调用点。

种类：`Arm`、`LoopCond`、`LoopFilter`（循环每轮的 `if` 筛选）、`LoopBody`、`EachBody`、`EachCond`、`JoinSegment` 是**控制区域**，随拥有它的节点整体执行或不执行（`isControlRegionKind`）；`Inline`（内联来的函数体）、`Block`（带标签或装饰器的块）只记来历，不改执行，读者看穿它们；`Dead` 是被删区域的位置。`JOIN` 的各段按 `index` 排：前一段交出完，下一段才开始。读图的人看到的 `RegionKind` 比存的少：`Block`、`Dead` 的种类在视图里读成 `Root`，它们的父区域、拥有者与出口照常回答（`region_kind_table.h`）。

可见性规则写在 `GCGraph::regionIsVisibleFrom`：一个节点可以读它自己所在区域及外层区域里的节点与端口；区域的拥有者只可以读该区域的出口 `result`。分支与循环的区域不变量由提交检查（`commit.cn.md` 第 3 节）。

## 5. `GraphView`：唯一的读面

`GraphView`（`src/kernel/graph/include/camel/graph/graph_view.h`）是读图的唯一接口：节点的种类、类型、常量、各端口组的输入与使用者、同步与顺序前驱和后继、区域及其形参与成员、分支的汇合、被调者 `CalleeRef`（按名字或按值）、算子编号、循环的形式、标签与数值许可。遍、规则、后端、导出器、调试器、用 Camel 写的遍读图都经它，不碰 `GCGraph` 与 `GraphDraft` 的字段。冻结图经 `FrozenGraphAdapter`（`src/kernel/graph/include/camel/graph/gc_graph_view.h`）回答，草稿经 `DraftGraphAdapter`（`src/kernel/graph/include/camel/graph/draft_view.h`）回答，两边对同一张图的答案必须相同：`src/kernel/graph/consistency.cpp` 把同一张图读两遍比较（节点在不在、区域、种类、类型、常量、各组输入、同步与顺序前驱、被调者的种类、拥有的区域、循环的形式），前端编码每张图时与测试遍 `test::graph_faces`（`test/passes/test/graph_faces.cpp`）都问它。接口有意不回答的东西（槽位与静态区、节点的标志位、负载字节、源码位置、草稿里的死位）由比较明写排除，不是遗漏。

约束这个接口的几条规矩：

- **每个谓词只对视图写一份**：活节点、链位、分支的汇合、端口组的取法写在视图上，或写在只读视图的纯函数上（`src/kernel/graph/chain_place.h`），冻结图与草稿共用，不在两种形态上各写一份。
- **视图不是第二个图模型**：它不缓存、不判断；"能不能出故障""是不是语句""可不可以挪动""是不是常量"这类要判断的东西是事实（`facts.cn.md` 第 1、4 节），不是视图的成员。
- **负载的字节不出视图**：想知道负载里的东西，问类型化的接口（`calleeOf`、`operatorOf`、`loopFormOf`、`constantOf`）。
- **图的值是 `camel::graph::Graph`**（`src/kernel/graph/include/camel/graph/graph.h`）：它不含任何成员，只有一个取视图的虚函数；被调者与事实的锚点用 `const Graph *` 指一张图，不必知道它是冻结的还是草稿。要区分，问 `camel::runtime::graphIsDraft`（`src/kernel/include/camel/runtime/graph.h`）。

## 6. 内容与拼写

比较、指纹、规范顺序只看内容。拼写（节点的源码名 `nodeName`、源码位置 `nodeOrigin`、捕获的显示名 `captureNames`）放在旁边：位置是一列，名字在冷的调试记录里（`GCGraphDebugRecord`），热路径不碰。

- 节点的内容散列 `GCGraph::nodeContentHash` 取记录、它读的节点、负载，不取位置与名字；换了块的节点散列不变。
- 两个版本"内容是否相同"（`sameContent`）比记录、边、负载、端口、许可、帧与静态布局、静态值、引用的图，不比源码位置。
- 默认的节点顺序与编号是规范顺序（`src/kernel/runtime/canonical.cpp#CanonicalProgram`）：从出口与各区域的语句出发沿数据、同步、顺序边逆向深搜，端口按序访问；边不能定先后之处，取使编号表最小的排法，这一步按整个程序一起做，绑定处读被绑图的端口编号。`graph` 模块的 `nodes` 返回这个顺序，所以调换两条无关语句、改一个变量名不改变它。排不出唯一次序的并列部分用 `CanonicalProgram::ties()`（`camel inspect --ties`）报告，不用建图的次序破并列。
- 读拼写要在类型里写 `uses spelling`；读图的结构写 `uses graph`（原则 9.5、9.12）。
