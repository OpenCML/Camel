# 0.3.0 主题文档重写：各组审计（给决策者）

每组一节：与实现的差距（施工欠账）、旧文档里丢掉的、原则里的问题、执笔者自行补定待认可的设计。原则问题的分拣见 `principles-open.cn.md`。

## graph-model/

基于 `Camel-fsh-dev` 9dd1bb473（只读）。行号是这一版的。

### 一、与实现的差距（实现欠账）

按"离原则多远"排，前面的是原则或本组的核心设计没有做到，后面的是存法上的偏差。

#### 1. 程序层与图编号仍在（原则 2.3；model 第 1、2 节，storage 第 3、4 节）

1. 函数值是 `{Program*, GraphId, 闭包}`：`src/kernel/include/camel/core/rtdata/func.h:111-113`；取图经 `program_->graph(graphId_)`：`src/kernel/core/rtdata/func.cpp:10`。设计是"图 + 捕获 + 环境表"，没有环境表。
2. `Program` 作为可变槽：`Context::installRuntimeProgram`/`installRuntimeProgramIfCurrent`/`currentRuntimeProgram`（`src/kernel/include/camel/core/context/context.h:359-364`）、`Program::adoptMissing`（`src/kernel/include/camel/runtime/program.h:307`）、`retargetFunctions`（同文件 436）、`GCGraphManager::adoptRoot`/`replaceRootIfCurrent`（`src/kernel/include/camel/runtime/graph.h:1446-1452`）。设计里会话之间没有冲突、不需要比较并交换（storage 第 4 节）。
3. `GraphId`（`src/kernel/include/camel/runtime/graph_id.h:22-44`）仍是图的身份：本树 `git grep` 计 117 个文件、832 处；`Program` 在 74 个内核文件。
4. 没有按名字的引用：`CalleeRef` 的注释写明两种表示都只答"按值"（`src/kernel/graph/graph_view.h:284-330`）；冻结图的引用表存的是 `GraphId`（`graph.h:1275-1277`）。
5. 执行计划按图版本缓存（`src/kernel/include/camel/runtime/exec_plan.h:4-19`），不是按"图 + 用到的绑定"；事实的戳按 `GraphId` 加整个闭包的修订号（`src/kernel/include/camel/runtime/facts.h:38-50`），不是按依赖记录与环境表项。
6. 图的回收以 `Program` 为根（`GCGraphManager`，`graph.h:1436` 起），不是以函数值、会话、正在执行的调用为根。

这一组就是 `internal/work/release-0-3-0/item.toml` 里"函数值不再绑定 Program"那一行加"语义层那一半冻结前删"那一行。

#### 2. 图上存了来历与能推出的东西（原则 2.3；model 第 3、7 节）

1. 引用表的角色里有 `kGraphRefNested`（词法外层）与 `kGraphRefLineage`（"由哪张图派生，如 `jvp` 的提升"）：`graph.h:349-355`。设计里引用表不带角色，来历不在图上。
2. `GCGraph::typeSpecializationRoot_`（"它是哪个函数的类型特化，`std::opt` 的递归上限数它"）：`graph.h:848-851、1265`；`outerGraphId_`：`graph.h:1273`。
3. 节点上的 `tangentArgs`（哪些实参是切向量）：`graph.h:294-302`、`src/kernel/include/camel/runtime/draft.h:136`。目标架构第 1 节点名要拿掉。
4. 节点标志 `macro`、`constant`、`staticHold`：`graph.h:142-152`。前两个能从被调者的声明标签与节点种类推出，第三个是内存规划的事实。
5. 图标志 `kGraphFlagRecomputeBackward`：`remat` 复制一张图再置这一位（`graph.h:252-260`）。原则 9.9 说 `#recompute` 是标签、不产生新函数、不复制图。
6. 图标志 `kGraphFlagImplBody` 与调试记录里的 `implKernelUri`、`declarationFacts`（`graph.h:247-251`；`src/kernel/runtime/graph_build.h:29-49`）：声明标签与 `#impl` 的链接这类**内容**放在"调试记录"里，与名字这类拼写放在一起。设计里声明标签是图的内容，拼写另放。
7. `OPER` 的负载缓存解析好的实现指针（`graph.h:490-493`，"a scheduler has resolved it"）：派生数据写进了冻结的版本，也让版本里有进程地址（storage 第 6、8 节）。
8. 帧槽位与帧布局在图上：节点的 `dataIndex`（`graph.h:303`），图的 `runtimeDataType_`/`staticDataType_`/`closureType_`/`frameLayout_`（`graph.h:1268-1271、1290`）。设计里它们是执行计划的内容。
9. 使用索引挂在图对象上（`graph.h:1292` 的 `uses_`），不经事实存储；目标架构 README 2.1 要并入事实存储。
10. 四个锚点 `entry`/`exit`/`output`/`return` 加 `returnKind`（`graph.h:925-933`；`draft.h:654-658`）。设计只有一个出口。

#### 3. `GATE` 与区域出口（原则 3.1、2.2；model 第 5.2、5.3 节）

1. 区域出口的写是 `GATE` 的**普通数据输入**，不是同步边：端口组 `RegionWrites` 在普通角色里（`src/kernel/graph/node_kind_table.h:180-183`）；建图处注释写明"exit receives the writes as normal inputs"，理由是草稿的 `setSyncInputs` 拒绝一个节点有两个同步前驱（`src/compile/src/gir/builder_diagnostics.cpp:375-395`；`src/kernel/runtime/draft.cpp:2248`）。设计是 `GATE` 恰有一个数据输入、写都是同步前驱。原则本身两处写法不一，见第三部分第 1 条。
2. `BIND` 有上下文输入（`src/kernel/include/camel/runtime/node_kind.h:50-53`），节点种类表却说它"没有输入、没有端口组"（`node_kind_table.h:145、184-187`）：按组名取 `BIND` 的输入得到空。
3. `LOOP` 的轮次端口作为 `LOOP` 的一个上下文输入挂上（`node_kind_table.h:175`；`src/compile/src/gir/builder_control.cpp:2463`），即所属节点"读"自己区域的一个非结果端口，与"所属节点只读区域的结果"（model 5.4）不合。设计里轮次是区域的形参，由所属节点供给。
4. `node_kind.h:62-86`、`src/kernel/include/camel/runtime/loop.h:13` 的注释仍说 `LOOP`/`EACH` 有 `Ctrl` 输入；`EACH` 的注释还说"体里写共享资源会被提交拒绝"，与 12-05 的 `each` 裁定不符。冻结图里已没有 `Ctrl`（`draft.h:61-77` 只有三种边），是注释没跟上。

#### 4. 没有回调函数值的算子（原则 2.2；model 第 4.1 节）

`attempt` 的带标记调用是一个会调用实参里函数值的 `OPER`（`:mark/isolate`，`src/stdlib/std/exec/include/camel/execute/fault_isolation.h:36-46`；`src/stdlib/std/builtin/executors/builtin_semantics.cpp:184`）。另有几个 `callsGraphs` 算子：`time:timed`（`src/stdlib/time/module.cpp:76`）、`builtin.cpp:854`、tiles 的四个（`src/stdlib/tiles/src/module.cpp:1042-1089`）。设计里调用函数值一律是 `CALL`/`FUNC`，`attempt` 的边界是调用节点上的隔离标记。这一条依赖原则 2.2 的读法（第三部分第 4 条），请先定读法。

#### 5. 存储与版本（storage 第 2、3、5 节）

1. 编辑会话是整张解码，不是"基版本 + 覆盖层"：`GraphDraft` 每节点一个头、六张邻接表（`draft.h:4-23`），`GraphDraft::decode`（`draft.h:432`）。
2. 写法附加表是"节点对的等价日志"，每种写法都是完整节点（`graph.h:268-277`；`src/kernel/include/camel/runtime/writings.h:7-10`），不是紧凑条目。
3. 单个节点的输入不超过 65535 个：组的分界是 16 位偏移（`graph.h:311-315`），超出时报错（`src/kernel/runtime/graph.cpp:1292-1297`）。原则 2.4 没有容量上限。
4. 节点编号不复用、墓碑在（`node_kind.h:87-91`），但没有"整理 + 新旧编号对照表"。
5. 没有"调用者"索引（谁按名字引用了某个名字）。
6. `GCGraph::onMoved` 的注释说"回收可能把图在代之间移动"（`graph.h:1217-1225`、`graph.cpp:2733`），而图分配在不移动的图空间（`graph.cpp:2513`）。请核实图对象到底会不会移动；会移动就违反原则 10.5。

#### 6. 区域（model 第 6 节）

1. `atomic` 块是"只作记录、执行看不见"的区域（`src/kernel/include/camel/runtime/atomic_region.h:7-10`），按记录区域的规矩遍可以把它消掉；而它的锁集合是语义（原则 3.3）。设计里它不能被消掉。
2. 内联来源区域只记被内联函数的 `GraphId`、名字与调用处（`graph.h:574-583`），不记它的声明标签；原则 9.4 的"标签没有生效，因为函数已在本遍之前被内联"在诊断登记表里找不到。

#### 7. 模块顶层与捕获（model 第 2.3、2.4 节）

1. 捕获端口绑定到"来源节点"（顶层值就是 root 上的节点），名字只用于显示（`src/compile/src/gir/captures.cpp:4-14、22-34`），不是"模块 + 名字"。
2. 全程序一个建图器、一张 `__root__`（`src/compile/src/gir/program.cpp:4-23`；module-cache README"编译单位"一节自己也这样记），不是各单位一段顶层段再拼接。属 `modules/` 的施工，这里只记接口没到位。

#### 8. Camel 一侧（model 第 10 节）

`graph::tags(n)` 交出拼好的文本（`src/stdlib/graph.cml:344-347`）。设计里标签是值。

#### 9. 往返（model 第 11 节）

`std::cml` 按名拒绝 `EACH`（`src/stdlib/std/cml/cml.cpp:4-11`）。原则 2.5 允许写不出就报，但 `map`/`filter` 现在都是 `EACH`，多数程序因此写不出。不是图模型的欠账，记在这里供 `testing/` 与 `backends/` 参考。

### 二、旧文档里丢掉的

**`graph-model/README.cn.md`**

- 第 0、1 节的现状调查、普查数字、分配次数、历史包袱清单、附录 A：过程记录。
- 第 2 节 R4"单图容量 65,535 不放宽"、3.2 的 16 位 `NodeId`/`SlotId`、4.1 的 16 字节节点与 64 字节图头、4.4 的字节估算：被原则 2.4 与 32 位编号取代。
- `GraphId`、`Program` 快照、`ProgramView`、`Rewrite` 事务、遍是 `(Program) => Program!`：被原则 2.3、9.1 取代。
- 节点种类 `FILL`、`ACCS`、`CAST`、`COPY`、`JOIN`、`SYNC`、`DREF` 及其卡片，`BIND` 的旧占位义：已并入或删除（原则 2.2）。`COPY` 的理由（值语义的实现属于内存规划）保留在 model 4.1 一句里。
- `Ctrl` 边及其四个来源（同步链、`wait`/变量写入的排序、`BRCH` 指向臂、臂捕获的值先于 `BRCH`）：三种边取代（原则 3.1）；`wait` 不在语言里；`var` 是 SSA（原则 3.5）。
- 变量单元 `:var/new`/`:var/get`：`var` 是 SSA（原则 3.5）。
- 臂的两种形态（子图形态、区域形态）与 Q2：只有区域一种（原则 2.2）。
- `LOOP` 引用条件图与循环体图两张子图、子图角色 `LoopCond`/`LoopBody`、共用捕获表、Q3：改为同一张图的两个区域（原则 3.10）。
- 图头字段 `role`（Root/Function/Lambda/Arm/LoopCond/LoopBody/Forwarder/Synthetic）、`lineage`、`entity`、`owner`：来历与分类不在图上（原则 2.3）；按名字的引用由环境表的键给出模块。
- 实体表、`EntityId`、"模块 + 限定名 + 重载判别"三元组：三元组保留为按名字引用的键（model 2.1）；实体表作为程序级的一张表不再有，名字到图归环境表，其余归模块接口（`modules/`）。
- 捕获绑定 `Local`/`Entity(e)` 与规则 C1：概念保留（model 2.3），措辞改成"局部捕获 / 绑定到模块 + 名字"。
- 3.9.2–3.9.5 三步加载、模块单元、接口指纹的内容、互相导入的两种环、`ModuleValueCycle`：仍成立，但属于 `modules/`，本组只留接口（顶层图、捕获绑定、内容指纹）。
- 3.10 不变量 I1–I17：实质并入良构条件（model 第 9 节）；I6/I7 的 `BRCH`/`JOIN` 配对与臂不变量改为区域归属，I8 保留种类、I13 `LOOP` 子图计数、I16 root 的所有者列随相应结构消失。
- 3.11 版本与演进（`主.次` 模型版本、加种类时的降级改写、遇到未知种类时拒绝或当黑盒）：1.0 之前不做前向兼容（原则 1）；格式版本只用于缓存整体失效，归 `modules/`。
- 4.3 三块空间里"类型从不释放"：目标架构第 17 节改为类型也参与回收（`types/`）。
- 4.5–4.8 `.cmc` 文件头、节区、失效条件、装载九步：归 `modules/`；本组只留"版本就是落盘形状、装载是改写编号"（storage 第 8 节）。
- 第 5.1 节 C++ 接口的名字（除 `GraphView` 外）、第 5.2 节 Camel 一侧草案（`graph::apply`、`graph::rule(lhs, rhs)` 一对函数作规则、字符串种类）：被原则 9.11、9.12 的 `rule`、`view`/`edit` 取代，归 `graph-editing/`。
- 第 6 节消费者迁移表、第 7 节迁移计划与实施状态、第 10 节"最不放心的地方"：过程记录。
- 第 8 节命名空间 N1–N8、Q7：已写进原则 10.2，属 `modules/`。
- 第 9 节 Q1–Q11：都已裁定；Q11（`as` 到自身类型）在原则 5.1。
- 附录 B 缺陷 D1–D6：D1–D3 随命名空间施工处理（本次未逐条复核），D4 与图模型无关，D5 已清理，D6（NodeVM 往冻结图写算子指针）对应第一部分 2.7 的 `OPER` 负载缓存。

**`graph-store/README.cn.md`**

- 第 1 节现状、第 6 节迁移、第 7 节实施顺序、第 9 节开工计划：过程记录。
- 3.3 表里"带装饰器的代码块是标注区域"：装饰的代码块等于立即调用的无参函数（原则 6.1），不是区域；标签块保留。
- 3.5、3.6 饱和与提取的做法（并查集、贪心与整数规划两种提取、自环排除、保留边界）：数据模型的部分留在 storage 第 5 节，算法归 `optimizer/`、`graph-editing/`。
- 4.1"每节点约增 40%、相对张量可以忽略"：估算，不写。
- 4.4"一个节点的版本是它内容的哈希"：保留为"节点有内容散列"（storage 第 3 节）。
- 4.5 "内联的工作列表用调用索引维护"：归 `graph-editing/`。
- 4.7 "`let` 名字作为一列"：改为名字是拼写，存在拼写表，不是内容的一列（model 第 8 节）。
- 第 5 节 Camel 图 API 的三个层次、`rule` 声明、`#requires`、入库前随机检验：归 `graph-editing/`（原则 9.11、9.12）；5.3"不用字符串"保留在 model 第 10 节。
- 第 8 节已确认的十二条：全部并入或被原则吸收（第 6 条已按原则 2.3 改写为环境表）。

**`graph-store/plan.cn.md`、`plan-roundtrip.cn.md`**

- `std::cml` 的实施步骤 S0–S6、探针、扫描读数、拒绝家族、`canon(P)` 的颜色细化算法、`PrintedGraph` 视图、`cml_roundtrip.py`：实施计划与测试工具，归 `testing/`。
- 第一份计划第 7 节七问的答案：`let` 名字取拼写（保留）、声明标签要有存处（原则 2.5 已定在图上与类型上）、`#tag { }` 建标签块（保留）、泛型实例写成具体函数（原则 2.5）、v1 摊平成一个文件（实现选择，不写）、大常量超限拒绝（原则 2.5 已改为旁边的数据文件，源码引用数据文件的写法不归本组）、打印提取后的可执行图（保留：消费程序的遍要可执行状态）。
- 续篇第 8 节五问：canonical 文档字段归 `testing/`；"标签块留在比较里、内联来源抹掉"——本组只定了内联来源是记录、比较时透过它（model 第 11 节），标签块的边界算不算内容没有写，见第四部分第 5 条。

### 三、原则里的问题

1. **3.1 里 `GATE` 的写法前后不一。**"效应不静默消失"一条写"第一个输入是区域交出的值，其余输入是区域里……写的节点"，读起来是数据输入；同节"同步边"一条写区域出口 `GATE` 与区域欠下的写之间是同步边；2.2 与 3.4 的 `GATE` 是"一个数据端口、同步前驱"。实现取了前一种。本组按后一种写（model 5.2、5.3），请在原则里改成一种说法。
2. **9.1"整个程序就是它的根函数 `main`"与顶层值。** 有顶层值时，根函数是顶层图（各单位顶层段 + 对 `main` 的调用），不是 `main` 本身；否则 `std::nop` 之前就要求出顶层值。本组写成 model 2.4 的样子；建议 9.1 改为"根函数（没有顶层值时就是 `main`）"，2.3"程序就是 `main` 这个函数值"同。
3. **10.3"编号在单位内有效，装载时换成全程序编号"** 与 2.3"图没有另设的编号身份"相抵：对图，装载后没有全程序编号，按名字或按值引用。建议改为"类型、符号、算子的编号换成进程内的编号"。
4. **2.2"没有回调子图的算子"的范围。** 这句挨着"重复只经 `LOOP`、`EACH` 与递归"，读成"只限重复"还是"一切调用函数值都是调用节点"，结论不同：实现有 `:mark/isolate`、`time:timed` 等调用函数值的算子。本组按后一种读（model 4.1），并把 `attempt` 的边界写成调用节点上的隔离标记。请定读法；若取前一种，model 4.1 与第一部分第 4 条要改。
5. **2.1、3.6 的 `EACH`"三样"漏了条件区域。** `each for x in xs if c do e` 与 `find … if p(x)` 的条件在实现里是 `EACH` 拥有的第二个区域；原则只列迭代空间、体区域、汇合方式。建议加"写了 `if` 时另有条件区域"。
6. **`atomic` 块能不能被遍消掉，原则没说。** 2.1 说它是"带着要锁的资源集合的区域"，没有所属节点；而"没有所属节点的区域只是记录、遍可以溶解"是旧设计稿的规矩，实现照此办。本组定为不能消掉（model 第 6 节）。
7. **9.4"内联器把被内联函数的身份……记在节点的内联来源上"**：图没有编号身份，这里能记的是名字（拼写）与声明标签（内容）。建议把"身份"改成"名字与声明标签"。
8. **2.1 对应表"泛型函数作为值：一个元组，每个成员是一个具体实例的函数值"** 与 5.5"泛型函数值……在应用处实例化，由应用处所在的单位产出实例；接收泛型函数值的函数隐式地对模板泛型"不像同一个模型：前者在值里枚举实例，后者把实例推迟到应用处、按调用方特化接收者。请核对两处说的是不是一回事。

### 四、本组替尚未写定的事项定下的（请审）

1. **环境表的待定项**（`docs/design/module-cache/environment-table.cn.md` 第 5 节 D1–D12）按以下写进了文档：
   - D1 表项绑图的值（进程内），跨运行用内容指纹（model 8、storage 8）；
   - D2 只写判据（换一项不随表线性、只差一项的表共享其余），形式留给实现（storage 4）；
   - D3 按原则 10.3 现行文字：实例归请求的单位、装载时按键合并（model 2.2）；
   - D4 顶层值不进环境表，经捕获端口按"模块 + 名字"绑定，值由顶层图给出（model 2.3、2.4）；
   - D6 表只放名字到图，类型、标签、模板、算子归模块接口（model 2.2）；
   - D7 表在图空间里、被追踪（storage 7）；
   - D9 `GraphId` 从模型里去掉，单位内的图下标只在落盘文件里（storage 8）；
   - D10 沿持有链往上造新值，到按名字引用的那层为止（storage 4）；
   - D11 运行时造出的图按值持有（model 2.1）；
   - D12 执行计划是"图 + 用到的绑定"上的事实，绑定相同即共用（storage 6.2）；
   - D5、D8 是装载与对象布局的实现问题，没写。
2. **根函数的形状**（model 2.4）：顶层图的端口是 `main` 的参数，出口是对 `main` 的调用。见第三部分第 2 条。
3. **区域的形参**（model 第 6 节表）：臂没有形参；循环体是"当前元素、状态、轮次"，条件只有状态；`EACH` 的体与条件是"元素、下标"。轮次端口在原则里没有出现，是从实现与求导（`xs[t]` 的反向）需要来的。
4. **`attempt` 的隔离标记放在调用节点上**（model 4.1），取决于第三部分第 4 条。
5. **记录区域在比较里的地位**：只写了内联来源区域透过（model 11）。标签块的边界算不算内容没有定——它的作用已经累积到节点的标签上，按"记录区域"的规矩应透过；若要让 `std::cml` 写回 `#[...] { }` 时块的边界也算数，就要把标签块的边界算作内容。
6. **良构条件里加了两条结构规则**（model 5.2）：同步边只连四种；只有区域出口 `GATE` 可以有多个同步前驱。来自 `docs/design/effects/edges.cn.md` 4.6 与原则 3.1、9.7，原则正文里没有逐条写。

## evaluation/

核对的树：`Camel-fsh-dev`，HEAD `9dd1bb473f`。行号以这棵树为准。

### 一、与实现的差距（实现欠账）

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

### 二、旧文档里没写进新文档的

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

### 三、原则里的问题（只报，不改）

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

### 四、本组文档里我补的设计（原则没写，需要决策者认可）

1. 导出函数推出的资源变化时的警告，基线是模块缓存里这个单位上一次的接口（`resources.cn.md` 第 5 节）。
2. "可自由安排"的第四项（见第三部分第 1 条），按"这个程序值里有没有写者"判（`evaluation.cn.md` 第 5 节、`effect-facts.cn.md` 第 2 节）。
3. 经调用进入另一个 `atomic` 块：编译期已知的报编译错误，经函数值的在进入时是故障（`concurrency.cn.md` 第 4 节）。
4. 资源推断按编译单位求不动点，别的单位读接口里的效应摘要（`resources.cn.md` 第 5 节）。
5. `observed` 的写也挂在区域出口的 `GATE` 上（`evaluation.cn.md` 第 3 节）：原则只说"遍不能删除或合并它"，不挂就会因没人用而不执行。
6. 原子更新作为第三种访问方式：同一函数里照常排序，`each` 的不同轮之间不与自己冲突（`concurrency.cn.md` 第 3 节；实现已是这样，`resources.cpp:2923-2936`）。

## types/

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `9dd1bb473f`）。行号是该检出的行号。路径相对 `src/`，另注明的除外。

### 一、与实现的差距（实现欠账）

#### 泛型与实例

1. **泛型函数值、泛型函数类型都没有实现**（generics 第 5 节，原则 5.5 后半）。解析器的函数类型 `funcType : angledParams? parentParams '=>' typeExpr resourceClause?`（`parse/src/syntax/parser_type.cpp:399-416`）不收类型参数，也不收 `when`，`<…>` 只读作 `with` 参数表；`type Pass = <F>(f: F) => F! when …` 写不出。位置定不下类型变量时一律报 `GenericFunctionAsValue`（`compile/src/gir/builder_generics.cpp:430-436`，消息 `kernel/core/error/diagnostics/messages/semantic.cpp:297-301`）。调用方特化、接收函数对模板隐式泛型、逐字相同实例的合并都没有。
2. **实例查找是线性扫描**：`for (const GenericInstance &instance : tmpl->instances)` 逐个比 `sameBindings`/`sameConstas`（`compile/src/gir/builder_generics.cpp:2533-2598`）；目标是散列表（原则 10.3，架构 abstractions 第 8 节）。
3. **装载时按键合并、同键内容一致性检查没有**：实例已按请求单位记账（`builder_generics.cpp:2802-2814`，`rootSubGraphOwners_`），但全程序仍在一个进程里建，"同键只留一份"靠进程内的同一张模板实例表，而不是装载时的合并；模块缓存未落地（`docs/design/module-cache/README.cn.md:18`）。归 `modules/` 施工，本组只定键。
4. **按计数截断**：`kMaxOpenInstancesOfOne = 8` 对一个函数同时打开的实例按个数截断（`compile/src/gir/builder.h:1537`，`builder_generics.cpp:2657-2672`），与原则 5.11"不设按计数截断的上限"不符。增长检测本身已实现（`GenericTypeArgumentGrows`，`builder_generics.cpp:2632-2655`）。
5. **上限不可调**：`kMaxInstantiationDepth = 128`（`builder.h:1538`）、`kMaxStaticMatchDepth = 256`（`builder.h:3379`）是编译期常量；原则 5.5 要可调。
6. **"导出的非泛型函数必须写返回类型"没有诊断**：GCT 只对无体声明查返回类型（`NativeDeclarationIncomplete`，`compile/src/gct/builder_func.cpp:216-221`），`SemanticDiag` 里没有对应条目（`kernel/include/camel/core/error/diagnostics/messages/semantic.h`）。
7. **按函数体能否编过来挑候选**：一个位置从几个泛型候选里挑时，候选的函数体在这组类型上编不过就被当作"不是这个位置要的"，换下一个（`builder.h:1768-1789` 的 `SpeculativeInstantiation` 注释）。这是按函数体的 SFINAE；本稿 generics 第 6 节写成"候选只按签名与 `when` 判断"（据原则 4.4、5.5 推出），与实现不同，请确认。
8. **声明处的 `when` 重叠检查**：同签名的两个泛型声明在声明处按枚举类型判条件是否互斥，重叠即报 `WhenDeclarationOverlap`（`compile/src/gir/builder.cpp:469-510`，另一处 `:596`）。原则 4.4 写的是调用处报歧义、"调用处的判断是权威的"；声明处的检查是额外的、而且靠枚举登记类型，覆盖不全。见第三部分第 6 条。

#### 按结构展开

9. **`static error "…"` 没有实现**：解析器、GCT、GIR 里都找不到。
10. **含 `match type`/`static for` 的实例自动内联：没找到实现**。只有 rest 函数按每次调用展开进调用者（`compile/src/gir/builder_call.cpp:1532`，`builder.h:1900-1904` `inlineRestCall`）；不带 rest 参数的 `tree_paths(t)` 这类实例是否内联，建图器里没有看到对应代码（未实测，按"未找到"报）。
11. **推导式写法与原则不同**：实现是 `{static for n, F in fields T do e}`，字段名隐式取循环的 `n`（`test/cases/compile/static_expansion/comprehensions.cml:9`），全仓库没有 `[n]: e` 的写法，字段名不能由编译期值另算。同形推导式 `T { … do e }` 已实现（`stdlib/tree.cml:32`）。本稿按原则写成 `{ … do [n]: e }`。
12. **`#leaf` 只是"不是结构体也不是内部元组"**：`typeCaseMatches` 里 `Leaf` 位等于 `!isStruct && !isTuple`（`compile/src/gir/builder_static.cpp:514`），解析器只认字面的 `#leaf`（`parse/src/syntax/parser_expr.cpp:1419-1424`），全仓库没有 `tag leaf` 的声明，贴了 `#leaf` 的类型不会被当作叶子；`case #别的标签` 写不了。
13. **`tree_leaves` 仍是建图器按 URI 认出的内建**：`expandTreeCall` 认 `ckpt:tree_leaves` 并手工展开（`compile/src/gir/tree.cpp:30-40`）。注释说语言没法把元组的成员拼进正在构造的元组；按原则 5.5 的展开调用，`func tuple_of(...xs) { xs }` 配 `tuple_of(...a, ...b)` 似乎就能拼接——要么实现不支持一次调用里两个展开实参，要么注释过时，需实测。
14. **检查点内核运行时按静态类型走树**：`snapshot(norm.type(0), …)` 逐层读 `StructType`/`TupleType` 的字段（`stdlib/ckpt/src/checkpoint.cpp:108-130`、`:320`），违反原则 5.5"原生内核不在运行时读取调用的静态类型"。

#### 类型函数

15. **高阶类型函数没有实现**：类型函数名不带实参出现即报 `TypeFunctionArguments`（"used without any"，`compile/src/gct/builder_type.cpp:127-135`），只有作 `F<…>` 的基名时放行（`:64`）。`MapLeaves<Device, Params>` 写不出。
16. **类型函数不收编译期值实参**：给类型函数传常量报"its parameters are types, and a constant was given"（`compile/src/gct/builder_type.cpp:1147-1154`）。原则 5.6 说尖括号里有"类型与编译期的值"，`omit` 这类要传字段名的写不出。
17. **`merge`、`omit` 类型函数没有**；`stdlib/prelude.cml:1529` 的 `merge::<K, V>` 是映射合并。
18. **C++ 原语超出原则 5.6 的清单**：核心的固定名单 `PayloadOf, KeyOf, ValueOf, HeadOf, RestOf, ParamsOf, WithOf, ResultOf, Tangent, AuxOf`（`kernel/core/type/typecall.cpp:34-44`）；`transforms` 模块另以裸名登记 `Jvp`、`Vmap`（`stdlib/transforms/reinterp_operator.cpp:143-160`）。多出的：
    - `Tangent`、`AuxOf`：按原则 9.9 能用 `match type` 加推导式写成 Camel；
    - `HeadOf`、`RestOf`：与 Camel 写的 `FirstOf` 重复，是为了绕开"写进泛型函数结果类型的 `match type` 把绑定的名字留成那次调用的类型变量、没有实参能绑定它们"（`stdlib/types.cml:134-141` 的注释，`grad` 的签名因此调不了）——这是实现缺陷，修好后两条原语可删；
    - `Jvp`、`Vmap`：由变换模块在 C++ 里算，原则 9.3 允许 C++ 入口，但与 5.6"C++ 只留原子"有张力（见第三部分第 8 条）。
19. **类型函数登记表以裸名为键**：`registry()` 是 `std::map<std::string, …>`，按名字查（`typecall.cpp:78-95`），不带模块；两个模块登记同名类型函数会互相覆盖。架构要求按"模块 + 名字"。
20. **类型函数的结果没有缓存**：`TypeFunctionType::apply` 每次代入（`kernel/core/type/typevar.cpp:116-124`）。谓词有缓存（`compile/src/gir/builder_when.cpp:1614-1633`，键是模板地址加类型的文本）。
21. **`Device<T>` 是 tiles 的无右边类型**（`stdlib/tiles.cml:33`，实现在 `stdlib/tiles/src/module.cpp`），不是按字段分配的类型函数。归 `gpu/`。
22. **类型装饰器 `@D type T = E` 没有实现**：解析器在类型声明前读了前置部分（`parse/src/syntax/parser.cpp:760-779`），但 AST 的类型声明只取标签（`parse/src/ast/builder.cpp:833-859`，`addTagUses`），不读装饰器；写了装饰器的类型声明是被静默丢掉还是报错，需实测。

#### 类型的身份与签名

23. **函数类型的驻留键含参数名**，`equals` 却不看（`kernel/core/type/composite/func.cpp:193-207` 注释明说），结构相同的类型有几份（架构 abstractions 第 17 节）。"开放签名"仍在（`func.cpp:96`），架构要求随前端重构消失。
24. **效应限定进了 `equals`**：`typeEquals` 用 `sameResources` 比资源子句（`kernel/core/type/text.cpp:823`），另有 `typeEqualsIgnoringResources`（`:825`）与 `sameTypeWithUnwrittenResources`（`:829`）。原则 5.2 说 `(x: int) => int` 与 `... pure` 是同一个类型；实现里它们 `equals` 为假、只是可赋值。实例键用 `equals`（`builder_generics.cpp:2533-2544`），所以资源分量进键（合原则 3.3）；但"同一性"该用哪一种比较，各处没有统一说法，需逐处核。
25. **97 条计算签名仍在 C++**：tensor 55、nn 24、tiles 7、transforms 6、autodiff 4、ckpt 1；`stdlib/*/signatures/*.cml` 只作参考、不编译（`stdlib/tensor/signatures/tensor.cml:4-10`："The C++ operators … are the one source of these types; this file is for reference only (it is not compiled)"）。违反原则 9.3"签名只来自声明"，是架构 abstractions 第 17 节的验收清单。
26. **前端没有类型检查阶段**：实例化、静态展开、`when` 都在 GIR 建图器里（`builder_generics.cpp` 3214 行、`builder_static.cpp` 1821 行、`builder_when.cpp` 2626 行），建图途中就地改函数类型。属于架构路线（abstractions 第 8 节），本组只写目标形态。

#### 已核对、与设计一致的（不是欠账，供参考）

`::<T>` 函数头声明、无自动绑定（`test/plans/feat/compile/generic_head.plan.toml`）；按名的显式类型实参（`test/cases/compile/generic_explicit_named.cml:13`）；`match type` 九个形状词（`kernel/core/type/typecall.cpp:375-386`，`parse/src/ast/data.cpp:70-93`）与身份模式（`builder_static.cpp:516-525`）；守卫、`case E[...Dims]`（`match_type_guard`、`match_type_array` 用例）；`fields`/`static for`/`static loop`/`t.[n]`/同形推导式/`indices`/字段标签（`static_expansion`、`static_field_tags`、`type_packs` 用例）；`typeof` 的两条诊断；增长检测；实例按请求单位记账；5.7 的名字查找（`builder_operators.cpp:479-500`，`builder_call.cpp:1387-1390`）；命名类型身份按声明（`composite/struct.cpp:91-100`）、无名结构体字段顺序进类型（`:205-215`）、两个命名类型不互相赋值（`:577-590`）；类型成环诊断 `ModuleTypeCycle`；没有 `any`；`tree_map`/`tree_paths`/`tree_reduce`/`tree_unzip` 已是 Camel（`stdlib/tree.cml`）；`types` 的谓词与 `ShapeOf`/`ElementOf`/`FirstOf`/`Gradient` 等已是 Camel；`#impl` 在泛型函数上按实例选内核（`builder_generics.cpp:2820` `adoptImplKernel`）。

#### 未核实

- `typeof 3` 是否得 `int`：没找到钉住它的用例。
- 5.8 不变（`Array<int>` 不当 `Array<int?>`）：装入不穿透元组与结构体的可赋值判断（`composite/tuple.cpp:415-440`、`composite/struct.cpp:446-505`），但没找到专门钉住 5.8 的用例。
- 实例化链里是否带 `static for` 的字段绑定（`n = 'w'`）：实例标签带类型绑定与常量实参（`builder_generics.cpp:2673-2690`），字段名是否进链未核。

#### 顺带发现、归别的主题

- `is_integer` 只认 `int | i32`（`stdlib/types.cml:315-320`），类型系统里也没有 `i8`、`i16`、`u8`–`u64`（原则 5.1 列了）：归 `operators/`。

### 二、旧文档里丢掉的

`generic-structure`：

- 第 1 节"现状"（`tree.cpp` 236 行、五个操作按字符串认、各处叶子定义不一致、`save_tree` 运行时读类型）：过程记录；仍成立的两件（`tree_leaves`、检查点内核）进了欠账第 13、14 条。
- R1–R8 需求表：内容化进 structure 第 2 节（叶子定义、路径、多棵树、空树、全在实例化时解决），表本身不留。
- 方案 B、C 的展开与比较表：只留 structure 第 1 节一段取舍理由。
- 3.1.3 的检查点逐叶内核设计（`ckpt_begin/put/commit/open/get`、`type_spec::<T>` 结构说明串、`load_tree` 打开时一次校验）：属于检查点库的设计，不进本组；原则层面的约束（内核不读静态类型）保留。决策者看是否要转给 `transforms/`（训练）。
- 3.1.4 的编译器做法与 4"编译器代价"（行数估计）、5"分期"：施工过程。
- "实例缓存键加入 `with` 参数里的函数值身份"（3.1.4、第 6 节已定项）：**与现行原则不符，丢掉**——原则 4.4"`with` 参数不是泛型参数""函数作为实参且编译期已知时特化是优化不是语义"；实现的键也不含函数身份，`tree_map::<T, F>` 以函数类型 `F` 作类型参数。
- "带静态构造的泛型函数可以省略返回类型"：被原则 5.5 更宽的规则取代（泛型函数一律可省、导出的非泛型函数必须写）。
- 3.5"`T?`、`T!` 本稿不为它加模式""将来 `case array`"：已被 `nullable`、`fallible`、`array` 形状词取代。
- 3.5"`fields` 作用于 `enum` 得到变体表、再生成各臂"：原则没有，丢掉。
- 3.5"`tree_unzip` 在空参照树上推不出元数，可用显式类型实参"：细节，丢掉。
- 7.6"编译期的值是一个封闭集合：类型、整数、字符串、布尔、`enum` 成员、函数身份及其元组"：原则里没有，丢掉；见第三部分第 7 条。
- 7.9(2)"`camel inspect` 报告实例的数量与大小"、(4)"展开大参数树时保持按子树分图，由内联遍按需合并"：前者是工具需求（原则 12 没写），后者与"含静态构造的实例自动内联"相抵，都丢掉。若仍要实例数量的报告，请决策者另立。
- 7.10"`match type` 只按形状分支，不按具体类型名分支"：被原则 5.5 的身份模式（`case int`）推翻。
- 7.12"语言服务器在定义处检查泛型函数体里不依赖类型变量的部分""调试器在展开的代码里显示静态绑定"：原则 12.2 只写了悬停；这两条丢掉，若要保留应进 `pipeline/` 或工具文档。
- 7.1–7.5、7.7、7.8、7.11：已进原则（第 1 节、4.4、5.7、5.2、5.8、5.5、3.3），本组按节号引用。

`generic-values`：

- 2.4"编译器全程序收集每个泛型函数类型的应用类型，值在运行时是一组具体实例；按类型的上近似"与 2.5"值是 `BIND` 构造的元组，应用是 `access` 加 `CALL`"：被原则 5.5"由调用方特化"取代，丢掉。
- 第 3 节"`jvp(p)` 对泛型函数值按实例逐个变换，结果仍是实例表"：原则没有；在调用方特化下对泛型函数值做变换怎么写，原则也没说，丢掉。
- 第 4 节四个待定项：原则 5.5 已收口。

### 三、原则里的问题

1. **2.1 表"泛型函数作为值"一行与 5.5 冲突**：表里写"一个元组，每个成员是一个具体实例的函数值；应用是取成员再调用"，这是 generic-values 旧方案（全程序按类型收集）。5.5 现在是"由调用方特化、接收函数对模板隐式泛型"，模板在编译期已知，图上不需要实例的元组。本稿 generics 5.5 按 5.5 写成"值只携带已绑定的 `with` 实参，应用是对具体实例的调用"，这是我从 5.5 推的，请确认后改 2.1 表。
2. **5.5 推导式的写法用 `=>`**（"推导式写 `{ … => [n]: e }`、`( … => e )`"）与 4.4 冲突：4.4 说 `=>` 只有"交出类型"与"对应到"两种意思，编译期循环与普通循环一样用 `do` 引出循环体（`static for x in fields T do …`）。实现用 `do`。本稿用 `do`。
3. **5.9"按位置时，顺序是类型变量在签名中首次出现的顺序"** 是自动绑定类型变量时期的说法；5.5 改成在函数头声明类型参数之后，按位置的顺序应是函数头的声明顺序（实现即如此，`builder_generics.cpp:370-380`）。本稿按函数头顺序写。
4. **5.6 的 `merge::<A, B>`、`omit::<T, "k">`**：`::<>` 是函数（`func`）的类型实参写法；按 5.6 自己的规则，结果是类型的用 `type` 定义、在类型位置以 `F<…>` 调用，并且类型函数大写（6.1）。另外 `merge` 已是映射合并（11.4 的 `merge(m1, m2)`，`prelude.cml:1529`）与按到达顺序合并流（3.2、5.4）的名字，三个意思。本稿没有替它定名，只写"原则 5.6 的 `merge`、`omit`"。
5. **`#leaf` 归谁、`case #leaf` 选什么，没有定清**：5.5 把 `#leaf` 列为 `match type` 的九个形状词之一；6.3 说 `match type T { case #leaf => … }` 读的是标签；6.6 的标准标签清单里没有 `#leaf`；13.5 说叶子边界由树实参的类型决定。由此有三个问题：(a) `#leaf` 是核心的标准标签还是 `tree` 库的标签；(b) `case #leaf` 选"非内部节点"、"贴了 `#leaf` 的类型"还是两者之并；(c) `case #别的标签` 能不能写（6.3 的读法像是能，5.5"形状词就是这九个"像是不能）。本稿按 5.5 与 6.3 合读写成"两者之并"，并让树操作把 `case #leaf` 写在 `case struct | tuple` 前，请确认。
6. **`when` 重叠在哪里判**：4.4 说两个候选对同一次调用都适用时在调用处报歧义、"调用处的判断是权威的"；10.4 说 `#impl` 内核"各带 `when` 分臂（臂重叠是错误）"，像是声明处的规则；实现对所有同签名泛型声明都在声明处查重叠（欠账第 8 条）。原则应说明：声明处的重叠检查是不是规则（是错误、警告，还是不做）。
7. **编译期的值有哪些，原则没有一处写全**：`constas` 能取什么类型、类型函数尖括号里"编译期的值"能是什么、实例键里的常量实参怎样比较（字符串、浮点、`enum` 成员、元组、函数值？），5.4、5.5、5.6 各提一点。旧稿 7.6 曾建议一个封闭集合，没进原则。
8. **类型函数的 C++ 入口能做什么**：9.3 说类型函数与算子一样有两个平等的入口，第三方可以在 C++ 里定义；5.6 说原语只用于主体语言写不出的事、"C++ 只留 `match type` 与结构查询这些原子"。`Jvp<F>`、`Vmap<F>` 由变换模块在 C++ 里算（欠账第 18 条），按 9.3 合法、按 5.6 不合。需要说清 C++ 入口是只给原语，还是任何模块都可以用 C++ 定义自己的类型函数。
9. **10.3 的实例键没写全**：10.3 写"模板的身份 + 类型实参 + 常量实参"；3.3 要求资源分量进特化键，而 5.2 说效应限定不参与函数类型的同一性——两者合起来，"类型实参"按什么比较（带不带资源分量）在 10.3 没交代。5.5 的"接收泛型函数值的函数对传入的模板隐式泛型"又给键加了一项"传入的模板"。建议 10.3 把键写全，或注明"类型实参连同资源分量比较、传入的模板算一个实参"。本稿 generics 3.2 按这个合读写了。
10. **5.5"展开失败给出带静态绑定的实例化链……库可写 `static error`"与 9.6/第 8 节**：无冲突，只提示 5.5 说"实例化深度上限可调"而没说在哪里调（命令行选项、`.opencmlrc`、遍参数？）；9.3 说全局选项只留进程级的事，这项算不算，原则没交代。

## repetition/

核对基于仓库 `Camel-fsh-dev` 当前检出，只读代码，未跑构建与测试。行号是读到时的位置。

### 一、与实现的差距（实现欠账）

#### 前端与图

1. **推导式仍可建成 `EACH`**。`src/compile/src/gct/builder_data.cpp:363-401` 把 `[e for x in xs if c]` 建成 COMPREHENSION 节点；`src/compile/src/gir/builder_control.cpp:2536-2553`（`eachJoinOf`）给它一个不带 `unordered` 的 `EACH`，只在 `eachRoundsConflict` 判出冲突时（`builder_control.cpp:2762-2795`）降成 `LOOP`。设计：前端一律建 `LOOP`，并行由优化遍的改写得到（repetition 第 5、7 节）。
2. **程序写的 `each`/`find`/`race`，轮里有写就被降成有序 `LOOP`**。`builder_control.cpp:2740-2795` 与 `buildCollectedLoop`（`builder_control.cpp#buildCollectedLoop`）；足迹说不出名字时还报警告 `EachFallbackToOrderedLoop`（`src/kernel/diagnostics/registry.tsv:442`）。设计：不降级，节点带"不定先后"。
3. **提交检查一律拒绝 `EACH` 体与条件里的写，不看 `unordered` 位**。`src/kernel/runtime/resources.cpp:2771-2830`（`eachBodyWrite`），在 `resources.cpp:3311` 调用。设计：带这一位的不要求轮间先后；不带的才要求轮间不冲突（现行做法对不带这一位的 `EACH` 方向是对的，`roundConflictsWithItself` 也看了修饰词）。`exclusive` 的检查已按这一位区分（`resources.cpp:3003-3017`，`nodeInUnorderedEachBody`）。另：设计里"给冲突的 `EACH` 置位、或新造带位而冲突的 `EACH` 被拒、照搬不算"这条，代码里只有"只查本次提交造的与改的"与派生来源两条近似机制（`resources.cpp:2636-2705`），没有针对这一位的检查。
4. **体的值是 `void` 的 `each` 被拒**。`builder_control.cpp:2729-2738` 报 `EachBodyGivesNoValue`（`registry.tsv:125`），说明文字把 `each` 叫作 list comprehension，并建议改写成有序的 `loop for`。设计：值是 `void`（repetition 第 2 节）。`src/stdlib/para.cml:17-23` 的 `call_for_effect` 每轮造一个 0 就是绕这一条。
5. **几个迭代空间被建成一次 `zip` 调用、物化成元组数组**（`src/compile/src/gct/builder_expr.cpp:1880-1893`），区间作空间时也就被物化。设计：几个空间是 `EACH` 的几个输入，区间按下标迭代。节点种类表允许多个空间（`src/kernel/graph/node_kind_table.h:176-179`），前端没用。
6. **有序降级时区间被物化**：`buildCollectedLoop` 把区间换成 `to_array`（`builder_control.cpp#buildCollectedLoop`）。随第 1、2 条一起消失；新的推导式 `LOOP` 要用 `LOOP` 自己的区间形式（`src/kernel/include/camel/runtime/graph.h:383-389`，`iterableForm`）。
7. **体里给外面的 `var` 赋值**：没找到 `each` 一族专用的诊断（`src/kernel/include/camel/core/error/diagnostics/messages/semantic.h` 里只有闭包的 `ClosureAssignsCapturedName`）；现在的行为未核实（未跑）。
8. **过时的注释与诊断文字**：`builder_control.cpp:2803-2806` 说 `find`/`race` 还没有前端（解析器已有，`src/parse/src/ast/builder_expr.cpp:1596-1640`）；`registry.tsv:124` 的 `ComprehensionSourceRefused` 说明仍写"推导式就是 `filter` 再 `map`"。

已对上的：`EACH` 负载有汇合方式、空间形式与 `unordered` 位（`graph.h:395-406`、`441-461`）；四种汇合方式的名字与"是否停"只有一处（`graph.h:411-435`）；规范 JSON 含汇合方式与这一位（`src/stdlib/std/gir/json/gir_canonical.cpp:1360-1370`）；`std::gir` 画成 `EACH[collect]`，带位时加 `!`（`src/stdlib/std/gir/gir_metadata.cpp:152-162`）；省掉 `do` 与两个变量时必须写 `do`（`builder_expr.cpp:1618-1636`，用例 `test/cases/consistency/comprehension/err_each_do_omitted_two.cml`）；空间长度不等是故障（用例 `each_zip_unequal.cml`）。

#### 标准库

9. **`map`、`filter` 写成推导式**：`src/stdlib/prelude.cml:1355-1366`；范围版 `prelude.cml:1148-1160`。设计：`each for`。
10. **`find`/`any`/`all` 用有序的 `loop … while`**（`src/stdlib/array.cml:100-136`）；范围版 `find` 先 `filter` 再取第一个（`prelude.cml:1178-1184`），没有早停。设计：`find for`。
11. **`reduce` 是二分递归**（`prelude.cml:1401-1418`，`reduce_between`），而且 `op`、`unit` 是普通参数（`reduce(xs, op, unit)`）。设计：`loop` 套 `each` 逐层两两合并，`xs->reduce<op, unit>`（原则 11.4）。
12. **数组的 `scan` 不存在**（只有流的 `scan`，`src/stdlib/stream.cml:126`）。
13. **`first_of` 不存在；流的 `merge` 不存在**（`stream.cml` 只有 `unfold`、`map`、`filter`、`take`、`scan`、`chunks`、`zip`、`collect`、`tee` 等）。
14. **`para.cml` 仍有 `unordered_foreach`、`unordered_reduce`**（`src/stdlib/para.cml:24-46`）。设计：删；`unordered_reduce` 的"可以重排"本来就与 `reduce` 的固定合并树相抵。
15. **`LOOP` 改写成 `EACH` 的优化不存在**：`src/stdlib/opt.cml`、`src/stdlib/std/cxx/opt/`、`src/stdlib/transforms/` 都没有。`vmap` 遇到 `LOOP` 直接拒绝（`src/stdlib/transforms/vmap.cpp:946-960`），不先试改写。
16. **求导不认 `EACH`**：库一侧的变换（`src/stdlib/transforms/` 下的 `reinterp`、`split`、`transpose`）没有 `EACH` 分支；C++ 引擎明说没有梯度经过 `EACH`（`src/stdlib/autodiff/pullback.cpp:1880-1890`）。`map` 的反向、`reduce`/`scan` 按两种重复求导都依赖它（`transforms/` 的欠账，接口在本组）。

#### 后端与 `std::prl`

17. **共用执行计划已对上**：`EACH` 与 `LOOP` 的轮次、汇合、早停在 `src/stdlib/std/exec/exec_plan.cpp:270-340` 与 `include/camel/execute/loop_frame.h:197-260` 写一份；`std::fvm` 把它降成字节码循环（`src/stdlib/std/fvm/compile.cpp:631-643`）；`std::cpp` 翻成循环（`src/stdlib/std/cpp/function_emitter.cpp:1380` 起）。
18. **两层分工只做到图一级**：整张图"串行"才交字节码（规则在 `src/stdlib/std/prl/taskflow.h:677-724`），其余的图由调度器逐节点走；带 `LOOP` 又有可分叉之处的图整张逐节点（`src/stdlib/std/prl/handoff.cpp:34-45`、`taskflow.cpp:866-874` 的 "evaluated node by node"），带 `atomic` 块的图整张不交字节码（`taskflow.cpp:589`、`1085`）。`EACH` 的块也由调度器逐节点执行（`taskflow.cpp:2660`、`2666`，`runNodesInRange`），不是字节码循环。设计：没有逐节点解释器，`atomic` 块也编进字节码。`std::prl` 的 `bytecode=false`、`linear=true` 两个参数（`taskflow.h:721-723`）在设计下没有意义。
19. **粒度有好几条规则，不是按并行容量一条**：按算子 URI 与函数值调用定的轻重（`taskflow.h:609-634`，`graphIsHeavy`）；分治两半拿到 `slice` 的特例（同处）；字节码侧按在飞数、深度上限 `forkDepthCeiling` 与 `costIsUnbounded`（`handoff.cpp:256-290`）；整次运行的任务图预算（`taskflow.h:666-675`）；关掉规则的环境变量 `CAMEL_TF_FANOUT_ALL`（`taskflow.h:634`，按原则 9.3 也不该走环境变量）。设计：记号 + 空闲线程拿最早的一个，一条规则管深度与宽度。
20. **`EACH` 的切法是一次性固定块数**：`blocks = min(rounds, workers * 4)`（`taskflow.cpp:2518`），一次建好 `tf::Taskflow::for_each_index`（`taskflow.cpp:2726`）。设计：惰性二分拆分。
21. **含别的重复或尾调用的 `EACH` 整个线性执行**（`taskflow.cpp:878-916`），嵌套的 `EACH` 内层不并行。设计：嵌套不另定规则。
22. **`collect`/`keep` 出故障后不停止开新轮**：只有 `first` 在故障时更新停止下标（`taskflow.cpp:2712-2718`）。报下标最小的故障已对上（`taskflow.cpp:2750-2758`）。
23. **`race` 里下标更小的故障压过已有的赢家**：`fault && (!haveHit || faultAt < hitAt)`（`taskflow.cpp:2789`）对 `fastest` 也成立。设计：出故障的轮不算赢，有赢家就是赢家。顺序执行在 `race` 的第一个故障处终止，这在设计下是合法结果（故障后不开新轮、当时还没有赢家）。
24. **没有取消**：全仓没有 `cancellable` 修饰词；`race` 有了赢家后，正在跑的块跑完（`taskflow.cpp:2668-2700`）。
25. **执行计划在运行中按需建**：`std::prl` 的图计划在第一次碰到时建，共享表加锁、每线程有缓存（`taskflow.cpp:681-712`）。设计：执行计划是开跑前算好的事实，执行时只读。
26. **驻留执行没有实现**（全仓无相应代码；`internal/work/release-0-3-0/language-features.cn.md` 第 63 项）。
27. **ONNX 导出**：`EACH` 只接受 `collect` 与数组空间（`src/stdlib/onnx/exporter.cpp:3347-3376`）；长度已知时逐轮展开再 `Concat`（`exporter.cpp:3474` 附近），长度未知才用 `Loop`（`exporter.cpp:3505` 附近），没有按批处理规则提升成张量运算。归 `backends/`，记在这里备查。
28. **过时的注释**：`taskflow.h:612-617`、`688-690` 仍以 `:mark/...` 的 `map`、`filter`、`reduce`、`foreach` 为"高阶算子"讲粒度与串行判据，这些算子已删。

### 二、旧文档里没写进新文档的

`docs/design/repetition/README.cn.md`：

- "推导式是 `each` 的糖，各轮不冲突时降成 `EACH`，否则降成 `LOOP`"，以及表里 `map(xs, f)` = `[f(x) for x in xs]`、`filter` = 推导式：被 12-05 两条裁定推翻（推导式是 `LOOP`；`map`、`filter` 用 `each` 写）。
- `reduce` 是二分递归、"递归树是语义的一部分"、"调用开销：递归版 `reduce` 约 n 次调用，叶子展开成循环且保持同一棵树"：被 12-05 裁定推翻（`loop` 套 `each`）。
- `scan` 用于"并行的 `filter` 先对保留与否做前缀和"：新设计里 `keep` 各段各存数组再按顺序拼，不需要它；没写。`scan` 的另两种用途保留。
- "原来的 `unordered_foreach` 就是 `each`……和 `:mark/*_arr` 一起删掉"：是迁移说明；结论（没有 `unordered_` 变体）写进了第 1、8 节。
- "对优化的要求"三条里的递归粒度与调用开销：前者并入 scheduling 第 3 节，后者随二分递归一起作废；"循环的降低"写进 scheduling 第 1 节。
- 验收用例（`merge_sort.cml` 改纯 Camel 归并排序证明 `prl` 相对 `nvm` 的加速）：是验收安排，不是设计；没写。
- 日期、署名（"负责人 2026-11-29"）、空的"待定"一节。

`docs/design/parallel-scheduling/README.cn.md`：

- "现状"一节（探针原文、0 tasks、58 ns/次调用、`map_heavy` 3.37× 的来源）与"施工顺序"五步、"前提：fvm 调用路径的回归先修好"：过程与读数，没写。
- **静态下限**（`relative_cost` 估代价、低于阈值直接顺序执行）：原则 3.6 现在只留"按并行容量"一条、"不靠时间阈值"，我也没留静态代价阈值，改成"空闲线程拿最早的记号"让大块先被交出去。请确认去掉静态下限合意。
- "若 Taskflow 的接口仍然太重，再换成自己的工作窃取队列"：实现选择，没写（设计只说记号放在线程自己的队列里）。
- 工作开销的目标数"≤ 1.1"：没写具体数，只写"接近 1"及理由。
- 嵌套 `EACH`"先只并行外层"：被原则 3.6"深度与宽度由同一条规则管住"取代。

`docs/design/io-concurrency-streams/README.cn.md` 第 3.4、3.5 节（驻留执行部分）：

- "要定的"四项里，跨元素状态、跨元素效应顺序、缓冲与背压已在 scheduling 第 6 节定下；"按时间的窗口"归 0.4.0（窗口函数随 `language-features` 第 5 项移出），没写。
- 生成器预取的条件（只预取纯且不出故障的部分，来源不预取）写进了第 6 节第 3、4 条。

### 三、原则里的问题（只报，不改）

1. **"不定先后"这一位原则里没有**。9.12 与 3.6 说 `each`、`find`、`race` 的体里不同轮之间不算冲突无序，红线第 4 条说遍不能让冲突的访问变成无序，但都没说提交时怎样分出程序写的 `EACH` 与遍改来的 `EACH`。图不记来历（2.3），不在节点上放这一位，红线第 4 条对"把冲突的 `LOOP` 改成 `EACH`"就没有检查机制。我按代码已有的 `unordered` 位写成节点内容。相应地：2.1 表里 `EACH` 一行、2.2 的节点说明、`graph-model/model.cn.md` 第 4 节（负载"汇合方式与迭代空间的形式"，101、111 行）、`evaluation/effect-facts.cn.md` 第 4 节（55 行"`each`、`find`、`race` 的不同轮之间不要求先后"）都要补这一位。"照搬程序已有的 `EACH` 不算替程序声明"这条边界也要原则或 graph-editing 认一下。
2. **`race` 的"出错的轮不算赢"含义不全**。"出错"指故障还是错误值 `T!` 没说；体交出 `U!` 时，错误值是非空的值，按"非空即命中"会赢。也没说没有赢家而有轮出了故障时结果是什么。我按"出错 = 故障；没有赢家时有故障报下标最小的、否则 `null`"写（与旧文档"都出错时报下标最小的那个"一致）。
3. **`each` 的体是 `void` 时值是什么，原则没写**（旧文档 11-29 的表写了"值是 `void`"；5.1 说 `void` 不是元素类型）。我写成 `void`；这也是删 `unordered_foreach` 之后"无序地只为效应遍历"的唯一写法。
4. **`each` 的迭代空间只有数组与范围**（3.6），而 `loop for` 还能遍历字符串与映射（3.10）。两者不对称，是否有意没写；我照 3.6 写。
5. **2.2 说"`EACH` 拥有体区域"**，没提 `if` 的条件区域；`graph-model` 与代码都有 `EachCond`。
6. **`scan` 同名两义**：数组的 `scan` 按树分组、`op: (T, T) => T`（3.6）；流的 `scan`（5.4 列为纯变换，`stream.cml:126`）是带初值的从左到右折叠、`f: (A, T) => A`。原则没说这两个是同一个名字下的两种分组。
7. **`reduce` 的"先分块再两两配对"**：12-05 裁定说"等有了大数组读数再定"，但它会改变合并树、即改变语义（3.6"合并树只由元素个数决定"），而第 15 节写"没有未决问题"。若以后要改，是原则的改动，不是实现选择；也可以明确写成"改分组只经 `reassociate` 的遍"（我是这样写的）。
8. **9.10 的说法比两层分工弱**："把没有可并行之处的子图交给字节码解释器执行"读起来允许并行的部分仍由调度器自己解释。若采纳"`std::prl` 没有逐节点解释器"，9.10 宜改成"并行调度器只决定并发，顺序的部分一律由字节码执行"。
9. **驻留执行在 5.4 只给了 Kahn 条件**，没说带效应或可能出故障的段怎样重叠。Kahn 条件只保证纯数据流的确定性；我补了"效应按元素的先后、只有可自由安排的计算能提前、来源只在被拉取时读"三条，都是从 3.1、3.4、3.9 推出的，建议在 5.4 点一句。
10. **主题分组**：`release/README.cn.md` 把"驻留执行"列在 `streams/`，但 `language-features` 的 12-05 决定是"随 `prl` 做"，派工也把它给了本组。我写了调度一侧，流的语义留给 `streams/`；分组表宜改成两边各写一半，或明确归哪边。
11. **目标架构的旧说法**（不是原则，顺带记）：`docs/design/architecture/README.cn.md:48` 仍把 `map`/`filter`/`reduce`/`foreach` 的语义（含"纯度要求"）列为 `execute` 里共用的节点语义；`abstractions.cn.md:249` 仍举"`foreach` 一类在并行调度器里的实现"。两者都与 3.6（库函数用 Camel 写、元素函数不要求纯）不符。

## arrays/

核对基线：`Camel-fsh-dev` 工作树（HEAD `935dd6795b`）。路径相对 `src/`，另注明的除外。核对由三个只读子代理完成（原始报告 `_helper-A.md`、`_helper-B.md`、`_helper-C.md`，同目录），我复核了其中几处要紧的（GC、前端插复制、循环状态改写、`Range`、`is_plain`）；未复核的照报告转录，标"未逐行复核"的按报告原话。

### 一、与实现的差距（实现欠账）

#### 回收与原地（最大的两项）

1. **程序的值由会移动的分代追踪 GC 回收，不是计数**（memory 第 3.1 节，原则 10.5）。数组、结构体、元组、闭包都在分代堆里，会搬家（`kernel/core/mm/gen.cpp:828` 注释、`:1108`、`:1286`、`:1327`）；只有 `Ref` 盒子按计数（`kernel/core/rtdata/foreign.cpp:99`）。数据块的最后一份引用要等 `Array` 被 GC 终结、经延迟队列才放（`kernel/core/mm/block.cpp:168-176`、`kernel/core/mm/deferred.cpp:52`、`kernel/core/rtdata/array.cpp:1186` 起），所以"张量在最后一次使用后立即释放"不成立。已经对上的：图在不移动的图空间里标记清除（`gen.cpp:1101-1108`）；块字节计入 GC 压力与 `--gc heap_limit_mb`（`gen.cpp:46`、`:662-664`、`:678`）。
2. **前端在建图时插复制、改写原地**，与"复制不是图上的计算""原地只在内存规划决定"冲突（memory 第 2.2 节，arrays 第 8 节）：
   - `Builder::secondNameOf` 给每个绑定到数组的第二个名字插 `:struct/copy_arr`（`compile/src/gir/builder_variables.cpp:123-137`）：`let kept = xs` 当场复制，是"起名即复制"，不是"有人要改而旧值还有持有者时才复制"。
   - 循环状态由前端判定并改写成原地形式：`markLoopStateInPlace`/`One`（`compile/src/gir/builder_control.cpp:5004-5180`，`:5094`、`:5129` 直接读 `inPlaceForm`），产出 `:struct/append_arr_owned`（`:4405`、`:5360`），循环入口的非新建首值先复制一次。
   - 运行时 `shareForSecondName` 对内联与槽位数组也是复制（`kernel/core/rtdata/array.cpp:1165-1192`）。
3. **计数不如实**：对数组没有"由内存规划插入加一、最后一次使用后减一"（memory 第 2.2 节）。计划插计数的只有 `Ref` 盒子等（`kernel/include/camel/runtime/exec_plan.h:343-495`）；数组靠上一条的"第二个名字就复制"代替计数。
4. **执行计划的存储复用已有，覆盖不全**：`StorageReuse{None, Input, ByArrayCount, Copy}`（`exec_plan.h:215-229`），`planStorageReuse`（`stdlib/std/exec/exec_plan.cpp:752` 起），`operatorUriFor` 按计划为节点选执行方式（`exec_plan.cpp:1948-1998`），`std::fvm`、`std::nvm`、`std::macro`、`std::prl` 读它（`stdlib/std/fvm/compile.cpp:547`、`stdlib/std/nvm/nodevm.cpp:717`、`stdlib/std/macro/eval.cpp:86`）。`std::cpp` 不读计划。原地形式今天只有 `set_index`、`append`、`array:sort_*`（`stdlib/std/builtin/executors/builtin.cpp:868-873`、`stdlib/std/builtin/operators/array.cpp:336-341`、`:489`）；`filter` 压缩、逐元素运算没有。
5. **`nn:sgd`、`nn:adam` 是"声明复用操作数"，不经计划证明**（`stdlib/nn/module.cpp:94`，`kernel/include/camel/runtime/storage_reuse.h` 注释自承 `declared` 只是算子的声明、没人验证）。本稿的规则是原地只由计划按证明定；算子只声明"能写进哪个操作数"，不声明"一定原地"。
6. **`std::cpp` 没有静态规划**：只有计数（`stdlib/std/cpp/include/camel/standalone/array.h:384`、`stdlib/std/cpp/cpp_types.cpp:655`）与循环参数的 `move`（`stdlib/std/cpp/function_emitter.cpp:874-880`），没有栈上定长值、按作用域整块释放的区域（memory 第 3.2 节，原则 10.5）。`docs/design/cpp-standalone/README.cn.md:31`、`:241-250` 写了静态规划。
7. 过时的名字留在注释里：已删的 `inPlaceRebindingOf`（`kernel/include/camel/core/operator_table.h:595`、`stdlib/std/builtin/operators/array.cpp:358`、`:476`、`compile/src/gir/builder_call.cpp:433`）；`canWriteInPlace`（实为 `Array::writableInPlace`，`exec_plan.h:223`、`kernel/include/camel/profile/profile.h:148`、`operator_table.h:628`）。

#### 数据块与交换

8. **纯数据判据有两份**（memory 第 4.2 节，原则 10.4）：块分配与数组布局用 C++ 的 `isPureDataType`/`pureDataLayout`（`kernel/include/camel/core/type/pure.h:66-69`，`kernel/core/type/composite/array.cpp:40`）；DLPack 用标量半边 `isCompactElementType`；Camel 的 `is_plain`（`stdlib/types.cml:469`）只出现在 `to_bytes`、`from_bytes` 的 `when` 里（`stdlib/array.cml:323`、`stdlib/tensor/signatures/tensor.cml:449`）。文字定义相同，没有机制保证是同一份。
9. **数据块的使用者不全**（memory 第 4.1 节）：数组、`Bytes`、读文件、DLPack 导入、`std::python` 的 bytes、tiles 设备块用了（`kernel/core/rtdata/bytes.cpp:34`、`stdlib/fs/operators.cpp:318`、`kernel/core/array/dlpack.cpp:316`、`stdlib/python/operators.cpp:456`、`stdlib/tiles/src/resident_block.cpp:165`）；长字符串、表格的列、内存映射文件、Python 缓冲区协议没有（`kernel/include/camel/core/mm/block.h:14-15` 自注待落地）。
10. **DLPack 只收七种元素、只 CPU、只连续**（memory 第 5.1 节）：`f32/f64/i32/i64/bool/c64/c128`（`dlpack.cpp:56-76`），没有 `i8/i16/u8…u64/f16/bf16`；设备只 CPU（`:167`、`:261`）；只收紧凑连续布局（`:279`），带步长的视图交换不了。已对上的：零拷贝进出、外部块永不原地写（`array.cpp:1138`、`:1193`）、导出带只读标志（`dlpack.cpp:221`）、释放回调恰好一次（`block.cpp:178`）。
11. **Python 宿主边界大半没做**（memory 第 5.2 节，原则 10.7）：执行 Camel 时不释放 GIL；没有 Camel 回调 Python 的路径，也就没有持 GIL 线程执行释放的队列（`std::python` 直接取 GIL，`stdlib/python/operators.cpp:52-63`）；泛型 `export func` 不实例化（`bindings/python/module.cpp:41` 明写只收非泛型）。已对上的：DLPack 零拷贝传数组、标量按形参类型转换、`FaultError`（`bindings/python/module.cpp:99`、`:163`、`:303-395`、`:1000`）。
12. **原生代码不存裸指针的规则只在旧文档里**，代码没有检查（memory 第 5.3 节）；`camel check-module` 不存在。`Block::retain()` 公开（`block.h:88`），`NativeKernelScope`/`RootHandle` 约束内核只碰块字节（`kernel/include/camel/core/mm/native_kernel.h`）。
13. **tiles 另有按块索引的私有侧表 `Owner`**（`stdlib/tiles/src/resident_block.cpp:25-45`），与"设备上的数组就是数据块在显存里的普通数组值、没有私有存放"不完全一致（memory 第 5.4 节）。
14. 转置、改形状作视图（共用数据块、改步长）没找到实现，是否复制未核实（memory 第 4.3 节）。切片、取行、循环元素已是视图（`stdlib/std/builtin/operators/struct.cpp:560`、`array_axis.cpp:314`、`stdlib/std/exec/include/camel/execute/loop_driver.h:169`），视图永不原地写（`array.cpp:1127`）。

#### 类型与形状

15. **常量下标、常量切片端点越界没有编译期错误**，只在运行时故障（`stdlib/std/builtin/operators/struct.cpp:384`）（arrays 第 3.1 节，原则 3.9、5.4）。步长为常量 0 已报 `SliceStepZero`（`compile/src/gir/builder_call.cpp:2483-2515`）。
16. **单状态循环的空初值 `loop acc = []` 不报错**，延后由 `append` 定型（`compile/src/gir/builder_control.cpp:2958-2965`）；`[]` 作泛型形参 `T[...]` 的实参没有专门诊断（arrays 第 3.1 节，原则 5.1）。`let` 与多状态循环已报（`EmptyArrayWithoutType`、`LoopStateWithoutType`）。
17. **维度名与运行时变量同名没有检查**（arrays 第 2.3 节）。
18. 命名维度与未定的维长不进实例的键（arrays 第 2.4 节，原则 5.11）：`shapeMangle` 不带维度名（`kernel/core/type/composite/array.cpp:327-352`），但"实参长度不同仍是同一个实例"只在注释里看到（`compile/src/gir/builder_call.cpp:1210-1275`），没有核实实例键。维度表达式：形参处折叠出负数是否报错、维度里调用的函数是否查了纯，也未验证（`compile/src/gct/builder_type.cpp:1395-1530`、`compile/src/gir/builder_call.cpp:220-229`、`:3315-3327`）。
19. **旧写法的残留（在办：枝 `lane/release-0-3-0-legacy-syntax` @ `7ab221948bc3`，未落尖）**：**尖上仍有**：`const [` 3 处（`kernel/include/camel/core/type/other.h`、`parse/src/syntax/parser_expr.cpp`、`stdlib/onnx/exporter.cpp`）、`Tensor<` 1 处、`TensorDimensionMismatch` 4 处（`runtime.cpp`×3、`examples.tsv`×1）。**该枝已做、待落尖的读数**：① 探针 `f32[const 3]`（数组维）被拒为 `Unexpected 'const'`（`SyntaxDiag::UnexpectedToken`，负例 `err_const_shape.cml` 钉着）；② `Tensor<` 在该枝 `src/`、`test/` 中 0 处、`<...>` 只出现在调用与索引上 ⇒ **类型实参表不可达**，`parser.cpp` 那处 `allowConst` 是调用实参表的解析器；③ 三处文字残留改写（导出建议消息、`other.h` 注释）；④ `TensorDimensionMismatch` → `DimensionMismatch`（40 文件，registry 允许跨 section 同名）。`stdlib/tensor/type.h` 的 `kernelExtents` 仍用 `-1`、谓词 `isTensorType` 未改，不在该枝范围。
20. 已对上的（不是欠账，列出备查）：`ArrayType` 带维度、`T[]` 与 `T[?]` 同一对象（`kernel/core/type/composite/array.cpp:205-210`）；`?`、`...s`、裸 `...` 与 `DimensionAfterAnyRank`；自动绑定、`DimensionNameNotBound`、`DimensionNameUsedOnce`；未知维插 `:op/refine_extent` 运行时检查；秩 0 即元素、空包折叠；`var` 同秩放宽；`ElementOf`/`ShapeOf` 在 `stdlib/types.cml:70-115`。

#### 下标、范围与语义

21. **下标按写法分派，不按类型**（arrays 第 4.1 节，原则 5.4）：解析器把含 `..` 或 `range(…)` 的维读成切片（`parse/src/syntax/parser_expr.cpp:881-918`），GCT 对切片维建 `__slice__`、其余建 `__idx__`（`compile/src/gct/builder_expr.cpp:911-1066`）；`[]` 没有 `Range` 重载（`stdlib/prelude.cml:286`、`:300`），所以 `let r = 2 .. 5; t[r]` 不是切片。
22. **`Range` 只落了一半**（arrays 第 5 节）：`a .. b` 已造 `Range` 值（`to_range`，`compile/src/gir/builder_composition.cpp:~277`），`for` 不物化（`prelude.cml:1265`），`map` 与按期望类型转数组已有。没有的：`range(a, b, s)` 仍造 `int[]`（`prelude.cml:1057`）；开放的 `a..`、`..b`、`..` 只在下标里能写（`parser_expr.cpp:258-270`）；缺终点只有运行时故障 `RangeWithoutEnd`、没有编译期错误（`prelude.cml:1100`、`:1112`）；没有 `while` 的 `loop for` 遇缺终点会一直数（`prelude.cml:1203-1207`）；`len`、`is_empty` 先 `to_array` 物化（`prelude.cml:1128`、`:1196`），与"在任何位置都不建数组"不符。
23. **沿第一维的语义没落地**（arrays 第 6.2 节）：`map`/`filter`/`foreach`/`fold` 的声明只收 `T[]`，注释写着"the rank-n meaning is P5 work"（`prelude.cml:1349`，也是一处过程痕迹）；秩 ≥ 2 时结果是数组的数组、不堆叠（`compile/src/gir/builder_control.cpp:2810`），形状不一致不是故障；`sort` 要求 `is_ordered::<T>`、不收数组元素，没有按行字典序（`stdlib/array.cml:353`、`stdlib/types.cml:366`）。另：`map`、`filter` 用推导式写（`prelude.cml:1357`、`:1364`），推导式是 `LOOP`，原则 3.6 要 `each for`——归 `repetition/`。
24. **多维路径赋值 `v[i, j] = e` 没处理**（arrays 第 4.4 节）；一维的 `v[i].f = e`、`+=` 已降成 `__set_index__`/`__set_field__`（`compile/src/gir/builder_operator_writes.cpp:~189-330`）。
25. `===`、`!==` 由 `tensor` 模块导出（`stdlib/tensor/ops/elementwise_ops.cpp:756`），不在核心；`int[]` 的逐元素 `+` 是否可用未核实（`builder_operator_writes.cpp:~60` 的注释说 `int[]` 没有 `+`）。
26. 冒号切片 `a:b` 留在注释里：`compile/src/gct/builder_expr.cpp:904-909`、`:939-1058`，`stdlib/std/builtin/operators/struct.cpp:529`、`:570`、`:644`、`:686`，`stdlib/onnx/lowering.cpp:446`；`kernel/core/forward.cpp:86` 写 `t[a..b..s]`，解析器没有第三个 `..`。
27. 稀疏、量化等库类型没有样板（arrays 第 7 节）。0.3.0 的目标是语言特性，库归 0.4.0，列出备查。

### 二、旧文档里丢掉的

旧组是 `docs/design/arrays-memory/README.cn.md` 与 `plan.cn.md`。

- 内存"三层"里的第 3 层"分代追踪回收管结构体、闭包、字符串、元素为引用的数组"及"分代回收器不变、保留它对小型逻辑计算的优势"：被原则 10.5 取代（程序的值一律计数，追踪只管图）。
- `Tensor` 保留为 `Tensor<f32, [n, m]>` 的别名、裸 `Tensor` 是"数值、元素类型未定"的过渡类型、`Tensor<float>` 是 f64：被推翻（原则 5.4 不另有类型名；裁定 10-21 不设裸 `Tensor`）。
- "暂不支持秩 0、`Tensor<*, []>` 报错并建议写 `[1]`"（plan Q8）：被推翻，秩 0 就是元素本身。
- `map` 在秩 ≥ 2 上结果是秩 1 的 `U[d0]`（plan Q3）：被裁定 10-21 改为堆叠成 `E[d0, ...dims]`，本稿按后者。
- 编译期峰值内存估计 `camel inspect --memory`（README 4.1）：原则没有，代码没有，未写。若仍要，宜进 `pipeline/` 的工具或本组第 6.3 节。
- "跨函数按参数推断消费或借用（参照 Lean 4）"：是内存规划的一种做法，本稿只写"由规划或计数证明"，不定做法。
- 原地规则要逐项核对的冲突清单（视图、`std::prl` 的并行读者、GC 移动、字节码槽位复用、GPU 驻留、闭包捕获、循环收集槽、`tee` 的共享缓冲、`#macro` 冻结的常量）：过程清单，未写。其中两条已被规则本身覆盖：视图与外部块不原地写（memory 第 4.3、5.1 节）；图里的常量还被图持有，更新它按规则复制。其余随回收改成计数后多半消失（GC 移动），剩下的（并行读者、`tee` 缓冲）请施工时对照。
- "要求原地的标签以后视需要再加"：未写，没有这样的标签。
- 稀疏样板里的 `#shard` 切分描述：原则里已没有 `#shard`，只写"每卡一块核心数组加切分描述"。
- "按需加入 fp8、int4 等格式，加一种格式就是补一条定义"：数值类型的集合归 `operators/`，未写。
- "结构体数组留给 Arrow 一项"：原则没有 Arrow，只写"结构体数组不经 DLPack"。
- 文件读取直接读进数据块、Python `bytes` 以外部块借用：归为"外部内存"一句，细节未写。
- 跨语言的环"第一期不回收，以后接入 Python 的循环回收"：改写成"不回收"，去掉了"第一期/以后"；见第三部分第 8 条。
- 红线表里的"小型逻辑计算不因新的内存管理变慢；张量程序的时间与峰值内存下降"与 plan 的 P7 基线方法：是验收要求，不是设计，未写；回收改成计数时这条验收仍然要做，建议进 `testing/` 或施工事项。
- plan 的 P1–P7 实施步骤、文件清单、破坏面、`rowView`/`rowCopy`/`appendRow` 等运行时辅助、"每个返回数组的算子要么有原地形式要么在例外清单"的结构测试、分配计数用例的写法：过程与实现细节，未写。分配计数测试的接口 `std::mem::blocks()` 留在 memory 第 6.3 节。
- plan Q9"`sort_by`、`flat_map`、`zip`、`flatten` 保持秩 1"：与"一套语义"相反，未写；按本稿，它们同样沿第一维。
- 裁定 10-21"只收 f32 的算子在元素类型已知时编译期拒绝"：属于算子的签名（`when is_float` 一类），归 `operators/`，未写。
- 日志"DLPack 往返的重复计数接受保守近似"：报告内存的细节，未写。

### 三、原则里的问题（只报，不改）

1. **循环状态的类型前后两说**：3.5"循环状态……没有标注时按各轮值的类型之并"与 3.10"状态的类型取初值的类型，数组形状不自动放宽"。本稿按 3.10 写（arrays 第 3.3 节）。另：`var` 不写标注时"同秩放宽"来自裁定 10-21，原则里没有；本稿写进了 arrays 第 3.3 节，请定是补进 3.5 还是删去。
2. **`append` 的写法两说**：3.10 写 `losses->append(l)`，11.3 写 `xs->append<5>`；代码是 `append<v>`（`stdlib/prelude.cml:1341`）。日志 10-20（续三）定过"值是普通参数 `append(xs, v)`"、说 H19 改，没有改。本稿按 11.3 与代码写 `append<x>`。
3. **维度里能出现哪些已有名字**：5.4 一面说"已有的名字是引用"，一面说"维度里的名字是维度名或 `constas` 参数"，所以模块顶层的常量不能写进形状（旧设计的 `const IN = 784; f32[b, IN]` 不再成立），"已有的名字"实际只指同一签名里已绑定的维度名与 `constas` 参数；"维度名不能与运行时的变量同名"的范围（形参？函数体里的局部？模块顶层？）也没写。代码只认 `constas`（`compile/src/gct/builder_type.cpp:447-458`）。本稿按"同签名的维度名与 `constas` 参数"写。
4. **5.4 L403 的类型写错**：没有注解时 `[[1.0, 2.0], [3.0, 4.0]]` 应是 `float[][]`（5.1 小数字面量默认 `float`），原文写 `f32[][]`。
5. **`f32[3]` 不可追加的含义不清**：5.4"`f32[3]` 不可追加，要可追加写 `f32[]`"。`f32[3]` 可以赋给形参 `T[]`（未知维接受任何长度），所以 `append` 对它照样能调用、交出 `f32[]`；真正不行的是把结果绑回 `f32[3]` 的名字。本稿按后者写（arrays 第 1.1 节）。若本意是"调用都不行"，`append` 的签名要能表达"只收未知长度"，这在现有类型规则里写不出。
6. **每轮交出数组时 `each` 的结果是什么**：3.6 只说"各轮的值按下标排成的数组"。堆叠成 `E[d0, ...dims]`（裁定 10-21）与数组的数组是两种结果；秩 ≥ 2 上 `map` 按行、`sort` 按行字典序也只在日志里。本稿按裁定写（arrays 第 6.2 节），建议补进 3.6 或 5.4。
7. **10.5 与目标架构冲突**：`docs/design/architecture/abstractions.cn.md` 第 2 节"普通的值（张量、元组、闭包对象）照旧在会移动的分代堆里"、第 14 节"小对象在会移动的分代堆里"，与 10.5"程序的值靠计数回收"相反。按原则为准，本稿 README 第 3 节已注明；架构重写时改。连带：10.5"从图出发的引用不指向会移动的对象"在程序的值都按计数、不移动之后，指的是什么会移动，宜写明（若允许某个后端仍移动值，说一句）。
8. **跨语言的环与释放线程**：10.7 没说 Python 对象与 Camel 闭包互相持有成环时怎样，也没说释放 Python 对象的回调在哪个线程执行。本稿写成"不回收，只多占内存，绑定文档写明"与"回调进队列、由持 GIL 的线程执行"（memory 第 5.2 节），请确认是否就这样定。
9. **负数轴**：5.4"不支持负数下标"；而 4.4 的例子写 `softmax(x: T[n, m], axis: int = -1)`，代码的归约 `axis` 也收 `-1`（`stdlib/std/builtin/operators/struct.cpp:391-400`、`:428-438`）。轴是形状里的下标，负数轴与"不支持负数下标"是不是同一类事，原则没说。

## operators/

基线：`Camel-fsh-dev` 工作树，`3d5bf09508`。路径相对仓库根。只读核对，未构建、未运行。"未查"指没有找到或没有追到。

### 一、与实现的差距（实现欠账）

#### A. 算子记录（record.cn.md）

1. **两套登记并存，不是一个合并点。** 旧的 `OperatorTable` 仍有十几个按项分开的入口（`src/kernel/include/camel/core/operator_table.h:469-943`：`set`、`declare`、`setInPlaceForm:600`、`declareConversion:686`、`declareShape:706`、`declareCallForm:831`、`declareSemantics:901`、`declareResources:907`、`declareDefinition:915`、`declareFaults:943`……），再转发进新的 `ops::Registry`（`src/kernel/core/operator_table.cpp:197-241`）。引用 `OperatorTable::instance()` 的文件约 140 个，引用 `Registry` 的约 34 个。`operator_record.h:66` 自己写着"until the table is gone"。
2. **Camel 声明里写的 `panic` 没有进记录。** 解析器认它（`src/parse/include/camel/parse/ast/type.h:263`），前端唯一的读者是 `src/compile/src/gct/builder.cpp:1225`（只用来判断子句是否对资源有承诺）。内建算子的 `panic` 由 C++ 表陈述（`src/stdlib/std/builtin/executors/builtin_semantics.cpp:195-370`）。`scripts/check-operator-panic.mjs:24-29` 自报 378 个算子里 44 个声明了它。
3. **有函数体的函数写 `panic` 不报错**：`src/kernel/core/error/diagnostics/messages/semantic.cpp` 里没有对应诊断（原则 3.9 要求编译错误）。
4. **"会不会故障"有两份说法**：记录上另有故障种类表 `faults`（`operator_semantics.h:328-352`、`:487-493`），内建算子同时陈述 `panic` 与 `{DivisionByZero, 1}` 一类表项（`builtin_semantics.cpp:474-505`），再在 `:361-370` 核对两者一致。文档按原则 3.9 只留 `panic`，种类在故障发生处报。
5. **纯度仍写在注释里**：`src/stdlib/*.cml` 有 116 处 `/// @pure`、`/// @effect`（如 `bytes.cml:15`、`env.cml:12`、`prelude.cml:958`、`:975`），`operator_semantics.h:438-442` 还提到一个核对它们的检查器。原则 3.3：不用注释。
6. **URI 语法不同**：内建算子的模块部分是空的（`:op/add_l`，`prelude.cml` 全篇，如 `:206-235`；`operator_table.h:11`、`:34`），不是 `std:op/add`；模块可以用不是自己名字的"协议"登记（`src/compile/src/gir/builder_modules.cpp:690-705`，`random` 用 `rand:`），文档要求冒号前就是正在登记的模块。
7. **默认的图打印与诊断显示 URI**：`test/plans/feat/compile/golden/sync_ctrl_dedup.dot`（`label=":op/\nadd_l"`）、`test/plans/feat/compile/golden/diag_render/sem_generic_instance.txt`（`<:op/add_l>: (int, int) => int`）。原则 9.3：显示 Camel 名字与类型。
8. **签名在 C++ 里还有一份**：`src/stdlib/std/builtin/modules/globals.cpp` 有 151 处 `StaticFuncTypeResolver::create` 一类（如 `:op/div_l` 在 `:1653-1680`），`prelude.cml` 的声明是去认领这些"核心算出的规则"（`builder_modules.cpp:539-560`）；`src/stdlib/tiles/src/module.cpp` 7 处。张量算子的签名由 C++ 算，`src/stdlib/tensor/signatures/tensor.cml:4-9` 自称"仅供参考、不编译"，里面写着语言没有的并类型 `float[...] | number` 与"元素类型取两边较宽者"（`:40-56`）——后者也是元素类型之间的隐式转换（原则 5.1 不许）。
9. **实现按名字建表**：解释器 `src/stdlib/std/builtin/executors/builtin.cpp:283`、`:308`（`{"op/add_l", …}`）；字节码 `src/stdlib/std/fvm/inline_operators_registry.cpp:30-45`（URI → 指令）；`std::cpp` `src/stdlib/std/cpp/operator_rules.cpp:317-363`（`format(":op/div_{}")`）；张量与 `nn` 按模块名取内核表（`src/stdlib/tensor/module.cpp:187`、`src/stdlib/nn/executor.cpp:21`）。原则 9.10：按算子编号挂在记录上。
10. **softmax 一类仍是"C++ 原子 + 另登记的定义图"**：`softmax`、`log_softmax`、`mean`、`relu`、`sigmoid` 是 `tensor:` 原子，各自用 `declareDefinition` 指向 `tensor_definitions.cml` 里的函数（`src/stdlib/tensor/ops/catalog.cpp:70-84`；定义库在第一次被问到时另行编译）。原则 10.4 要的是反过来：Camel 函数是语义，`#impl` 挂内核。`#impl` 本身已实现（`src/compile/src/gir/builder_call.cpp:1581-1590`、`builder_expr.cpp:928-934`；`src/stdlib/array.cml:169-180`、`:449-470` 是按元素类型分臂的样板），所以这是迁移欠账，`declareDefinition` 这套机制随之退役。
11. **算子契约的检查缺项**：没有 `camel check-module`（`src/tools` 下无此命令）；第 2 条"返回时比一次类型标识"未查到；第 7 条"加载完成后拒绝登记"：新记录有完成与发布（`src/kernel/ops/operator_registry.cpp:869-900`，`operator_record.h:625-657`），旧表的入口没有关闭状态。第 1 条有静态脚本 `scripts/check-operator-uses.mjs`，运行时的调试构建比对未查到。
12. **转换是一个对外可见的 `cast`、且一律 `panic`**：`prelude.cml:963-978` 导出 `cast::<T, U>`（原则 5.1"没有另外的 `cast`"），并因为"一个算子代表所有类型对"而声明 `panic`，于是 `float(i)` 这种不会失败的转换也被当作可能故障，不能自由安排。文档要求按类型对声明。
13. **数值语义只有一份 f32 的**：一个算子跨几种元素类型时，记录只按"float 的情形"写一个计算类型（`operator_semantics.h:169-173`；`src/stdlib/tensor/ops/semantics.cpp:100-103`"f32 when either side is f32"），f64 数组上的同一个算子声明成在 f32 里舍入。比较"在两边的公共元素类型上比"（`semantics.cpp:122-131`），又是元素类型的隐式转换。
14. **记录上有相对代价**：`builtin_semantics.cpp:372-390`（`kCppCostStatements`，除法 8、乘法 3）。原则 9.11 说代价是目标库给的函数值、内核不判断贵贱；这里是 CPU 的知识写进了算子记录。见第三部分第 11 条。
15. **建图期求值是否都走记录上的内核**：C++ 折叠调执行器的内核（`src/stdlib/std/cxx/opt/generic/generic.cpp:1834-1835`），`when` 条件按常量折叠（`src/compile/src/gir/builder_when.cpp:13-16`）；静态循环界、维度表达式的折叠是否同样走内核，未查。

#### B. 浮点（floating.cn.md、permissions.cn.md）

16. **浮点除以零仍是故障**（原则 7.1"浮点一律按 IEEE，标量与数组同一条规则"）：
    - 声明：`prelude.cml:206-235` 的 `div_f`、`div_d`、`div_f6`、`div_bf`、`div_c`、`div_z` 都写着 `panic`；`builtin_semantics.cpp:491-495` 的数值说明写"b = +0 or -0 is a fault"并挂 `zeroDivisor`。
    - 解释器：`src/stdlib/std/builtin/operators/ops.cpp:637-650`（`__builtin__div__` 的 f32、f64 分支）、`:372-399`（`/=`）、`:95-98`（复数）；`half_ops.cpp:55-59`（`bf16`、`f16`）。
    - 字节码：`src/stdlib/std/fvm/gotovm.cpp:1112-1113`（`FDIV`、`DDIV` 用带零检查的 `DEF_BIN_DIV_LABEL`，`:151-162`）。JIT 未查。
    - `std::cpp`：`src/stdlib/std/cpp/include/camel/standalone/num.h:107-121`（注释写明"for floats too"）、`complex.h:13`、`:46`；`operator_rules.cpp:327-363`。
    - 过时的注释：`src/stdlib/math.cml:37-38`。
    - 张量的 `divide` 已按 IEEE（`src/stdlib/tensor/ops/semantics.cpp:104-111`）。
17. **复数除以零是故障**（`ops.cpp:95-98`、`complex.h:46`）。文档按"浮点运算一律按 IEEE"写成不故障，见第三部分第 4 条。
18. **epsilon 的定义与名字**：`elementEpsilon`（`src/kernel/include/camel/core/operator_semantics.h:256-280`、`src/kernel/core/operator_semantics.cpp:131-146`）给 bf16 `2^-8`、f32 `2^-24`、f64 `2^-53`——是一次舍入的误差界 `2^-p`，不是原则 7.2 的机器 epsilon `2^(1−p)`；f16 却给 `2^-10`（f16 的机器 epsilon，不是 `2^-11`），同一张表里两种量混着。
19. **库实现的矩阵乘取决于运行时能否找到 OpenBLAS**：先找可执行文件所在目录，再按 `PATH`/`LD_LIBRARY_PATH`（`src/stdlib/tensor/kernels/openblas_library.h:13-25`、`gemm.cpp:10-19`）。同一程序、同样命令行，在有无这个库的机器上走不同的内核、得不同的位；运行记录说明了用的是哪一个。是否算原则 7.6 的"同样配置"，需要定。
20. **后端没有 `safe_fp` 参数**（`src/stdlib/std.cml:198` jit、`:274` nvm、`:291` fvm、`:347` prl）；有它的是 `std::opt`（`std.cml:205`、`opt.cml:741`）、`tensor::fuse`（`tensor.cml:432-434`）、`tiles`（`tiles.cml:79`）。这与文档的设计一致（数值选择在遍里、执行器照图执行），差的是原则 7.4 的措辞，见第三部分第 1 条。
21. 过时的构建注释：`CMakeLists.txt:96-97`"The tensor unary kernels opt back in"，与 `src/stdlib/tensor/CMakeLists.txt:54-70`（已不再打开收缩）相反。

已核对一致、不是欠账的：全项目 `-ffp-contract=off`（`CMakeLists.txt:98`），矩阵乘规范内核是按 k 递增、从 +0 起的显式 FMA 链（`src/stdlib/tensor/kernels/gemm_blocked.inl:11-14`、`:120`）；`max`/`min`/`relu`/`argmax` 按 IEEE 754-2019（`src/stdlib/tensor/kernels/minmax.h:5-26`，共用 `camel/core/math/minmax.h`）；`exp`、`log` 声明 2 ulp（`src/stdlib/math/semantics.cpp:198-227`、`src/stdlib/tensor/ops/semantics.cpp:148-162`）；浮点数组归约在 f64 中累加、`mean` 的规范形、空数组的故障种类（`src/stdlib/array.cml:147-226`）；浮点转文字最短往返、NaN 写 `nan`（`src/kernel/include/camel/utils/number_text.h:10`、`:614`）；半精度在 f32 里算、舍入一次（`src/kernel/include/camel/core/type/base.h:87-95`、`half_ops.cpp:68-80`）。

#### C. 整数（integers.cn.md）

22. **没有 `i8`、`i16`、`u8`、`u16`、`u32`、`u64`**：类型编码只有 `Int32`、`Int64`（`src/kernel/include/camel/core/type/base.h:56-107`）；`prelude.cml` 的标量运算只覆盖 `i32`、`int`、`f16`、`bf16`、`f32`、`float`、`c64`、`c128`（如 `:150-235`）；这些名字只在标签参数的类型文本里出现（`src/compile/src/gir/builder_tags.cpp:100`）。原则 5.1 列了它们。
23. **整数加减乘依赖 C++ 的有符号溢出**（未定义行为）：解释器 `ops.cpp:517-527`（`left + right`），字节码 `gotovm.cpp:132-139`、`:1095-1096`；构建没有 `-fwrapv`（`CMakeLists.txt` 只有 `:98` 的 `-ffp-contract=off`）。`std::cpp` 用显式的回绕函数（`num.h:51-94`），商与余数有共用的 `src/kernel/include/camel/utils/int_div.h:15-29`。JIT 未查。
24. **整数的 `^` 经 `double` 的 `std::pow` 再转回整数**（`ops.cpp:701-714`）：超过 2^53 不精确，超出范围的转换是未定义行为，负指数的结果取决于 `pow` 的舍入；声明没有 `panic`（`prelude.cml:541-546`）。文档：精确的重复乘法、回绕，负指数取截断商，`0 ^ -n` 是 `DivisionByZero`。
25. **`shl`、`shr` 文档写了 `@fails InvalidArgument`，声明却没写 `panic`**（`src/stdlib/math.cml:638-657`）：第 2 条欠账里的一例，优化器会按"不会故障"对待它们。

已核对一致的：转换的故障与种类（`src/kernel/include/camel/core/numeric_convert.h:5-20`，`T(x)` 与 `as` 共用）；字面量的任意精度有理数运算与 `LiteralNotRepresentable`（`src/compile/include/camel/compile/literal.h:4-19`），除数为零不折合、留到运行时（`src/compile/src/literal.cpp:451-455`）；折叠遇到必然的故障不折叠并警告 `ConstantExpressionFaults`、`fail` 除外（`generic.cpp:1836-1849`、`src/stdlib/graph/txn.cpp:534`）；最小整数除以 -1 回绕、对 -1 取余得 0（`int_div.h:11-29`）。

#### D. 许可（permissions.cn.md）

26. **`nondeterministic` 没有算子一侧**：记录上没有"这个实现是不确定的"一项（`operator_semantics.h:444-530`），没有"只能在授予了许可的代码里使用"的检查，也没有"没授予就选确定实现、没有就拒绝"的选择。现在只有标签（`src/kernel/core/tags.cpp:107`）与规则检验里的"无法检验"（`operator_semantics.cpp:187`、`src/stdlib/rewrite/module.cpp:4281`）。
27. **算子替调用者授予许可**：归约律有 `LawOrder::Unordered`，读作"自带 `reassociate`"（`src/kernel/include/camel/core/index_semantics.h:383`、`:434`），对应 `para.cml:44` 的 `unordered_reduce`。原则 7.2"模块不能替调用者扩大许可"、3.6"不另设 `unordered_` 一类的变体"。也是 `repetition/` 的欠账。
28. 与本组相邻、不在本组正文的：标准标签 `#independent`（`tags.cpp:183`，`src/kernel/core/node_attrs.cpp:508-516` 称作"a scheduling permission"）不在原则里，归 `repetition/` 核。

已核对一致的：许可标签由核心声明、`finite_math` 是别名组、`#strict` 可贴函数与块（`tags.cpp:87-131`）；每节点的许可列（`src/kernel/include/camel/runtime/graph.h:716-718`）；建图时按词法作用、lambda 取写它处的许可（`src/compile/src/gir/builder.cpp:1571-1583`、`:1952-1957`）；有效许可只有一处实现（`tags.cpp:638-660`）；`#requires` 的解析、诊断与匹配时的过滤（`src/parse/src/ast/builder_rule.cpp:183-267`、`src/kernel/runtime/writings_driver.cpp:210-214`、`:487-489`）；规则检验按许可分命题（`rewrite/module.cpp:995-1016`）；公共子表达式合并把许可放进键（`src/stdlib/opt.cml:162-170`）；展开定义时加上被展开节点的许可（`src/kernel/runtime/definitions.cpp:590-600`）；克隆保留许可（`src/kernel/runtime/draft_clone.cpp:411`、`:602`、`:710`）；库实现的选择记在节点属性上，`#strict` 与 `safe_fp=true` 下写规范实现（`src/kernel/core/node_attrs.cpp:535-554`）。

### 二、旧文档里丢掉的（`docs/design/op-semantics/README.cn.md`）

- 开头的实施状态、各阶段车道、基线提交、【实测】【读码】标注、提出者与分工说明：过程记录。
- 第 0 节摘要的"七个决定"：仍成立的已拆进各页；其中"`OperatorTraits` 五个位作热路径、`OperatorSemantics` 作富信息"的两层结构是实现形态，按"一条记录"收进 record 第 7 节，不再写两层。
- 第 1 节与 IC 稿的对照与 D1–D7：IC 稿不是规范。D1 被原则第 7 节取代；D2（准仿射表达式为主、子图只作退路）、D3（顺序维）、D4（重新分组与置换分开）、D5（实例是事实、许可是图的内容）保留进 properties；D6（调度、降级、代价不进核心）保留为"代价不在记录上"；D7（资源）归 `evaluation/`。
- 第 2 节现状（Tiles 自己写死的东西、CPU 内核的审计）：现状调查。其中 `max`/`min` 的位置相关规则、GEMM 的收缩、softmax 的倒数乘法已改；"标量浮点除零是故障、张量按 IEEE"已被裁定取代。
- 第 3、4 节的 C++ 结构体与 API（`OperatorKey` 的 `major.minor`、`declareSemantics`、`bind`、`declarationEpoch`、登记时的五条检查）：实现细节；跨进程按 URI 加语义版本绑定一句留在 record 第 1 节，细节归 `modules/`；登记检查收成 record 第 2 节"填完时核对自身一致"。
- 4.2 的 `FaultSpec`（故障种类与触发它的操作数）：按原则 3.9 去掉，记录只有 `panic`。Tiles 用它决定"何时插零检查"的需要，改由各后端按算子的定义实现故障路径。
- 第 5 节的五个例子、`substitute`/`splitDims`、`rowMajorView`、`sem::einsum` 简写：只留窗口（填充与排除）、分块尾部两个例子与"逻辑映射与存储映射复合"一句；API 归 `gpu/`。
- 5.4 保守情形表：收成 properties 第 6 节。
- 6.1 关于 `std::cxx::algebra` 默认放宽的段落、`NumericPolicy` 三个取值的来历：被原则 7.3 的默认值取代；三种策略留在 permissions 第 8 节。
- 6.3"每节点一个字节"：现为每节点一列位集（16 位，含 `nondeterministic`、`refine_accuracy`）；存放细节归 `graph-model/`。
- 6.5 `@numeric(...)` 的写法：被标签取代。
- 6.6 `unordered_reduce` 等同于节点上的 `reassociate`：与原则 3.6、7.2 冲突，不写；记为第一部分第 27 条欠账。
- 6.7 `max`/`min` 的候选 B、C，6.9 的 Tiles 与核心审计项：已裁定或已修；仍成立的 Tiles 项（NVRTC 精度选项显式给出并进缓存键、`expf`/`logf` 对照声明上界、正确舍入类改为逐位比较）留在 floating 第 9 节一句，细节归 `gpu/`。
- 第 8 节资源的声明（`Binding`、`Region::Mapped`、`ResultAlias`、`Ambient` 类、`writesOperand`/`touchesClass` 等）：归 `evaluation/`（资源效应系统）与 `arrays/`（原地形式、视图）。
- 第 9 节定义图的登记、延迟编译定义库、`expandDefinition` 的接口与版本：改由 `#impl` 承担（函数体就是定义），"定义图是规范"保留；`declareDefinition` 记为欠账第 10 条。
- 第 10 节图事实（种类登记、印记、`lineage`/`serial`、保守失效与锥散列、持久化三类信息）：归 `graph-model/`（存储与派生数据）与 `graph-editing/`（事实）。本组只用"实例与重排自由度是按版本缓存的事实"一句。
- 第 11 节 `LOOP` 的消费接口与收集输出：归 `graph-model/`、`repetition/`、`transforms/`。
- 第 12–14 节分阶段计划、Tiles 迁移表、给 Tiles 的待办：过程记录。
- 第 15 节 Q1–Q11：都已裁定并写进原则（Q1 选拆成四项、Q2 词法范围含 lambda、Q3 无模块级许可、Q4 逐个声明上界与 `exp`/`log` 2 ulp、Q5 IEEE 754-2019、Q6 `maximum(x, +0)`、Q7 FMA 链、Q8 提高精度也算、Q9 无实例、Q10 定义是规范、Q11 入口不接受许可），按结论写进各页，不留问答。
- 第 16 节最不放心的地方、附录 A 复现：过程记录；第 1 条"声明是代码，靠声明求值器与穷举测试守住"保留在 properties 第 5 节末。

### 三、原则里的问题（只报，不改）

1. **7.4"`std::opt safe_fp=true` 与各后端的同名参数"**，与 3.6"后端照图执行，不改运算的分组"、9.6"换用库实现记在节点属性上"不协调：执行器没有数值选择可收紧。数值选择都在遍里（`std::opt` 的代数阶段、`tensor::fuse`、`tiles::compile`），安全模式应是"做数值选择的遍的同名参数"。文档按后者写。
2. **10.4"每个原子声明它的语义事实（纯度、资源、下标映射、定律、导数规则）"**，与 9.9"规则集……不在导入时挂到算子记录上"、9.11 及架构 2.4 冲突。建议把"导数规则"从这一列表里拿掉，或写成"导数规则写进规则集"。
3. **5.1"值放不进目标类型的转换是故障"**没有区分浮点变窄：`f64` → `f32` 超出范围按 IEEE 得 ±inf（7.1"浮点一律按 IEEE"），实现也是如此（`numeric_convert.h:18-19`）。建议在 5.1 写明这条只管目标为整数（及字符串到数）的转换。
4. **复数除以零** 与对应的裁定只说"浮点除以零"。复数的分量是 IEEE 浮点，文档按"不故障、分量按 IEEE"写；需要确认。
5. **整数的细则原则没写**：除法向零截断与余数的符号、无符号整数的回绕与移位、一元负号对最小整数、整数 `^` 的负指数。文档写了实现现在的截断规则，并为 `^` 选了"截断商、`0 ^ -n` 是 `DivisionByZero`"（实现现在是 `std::pow`，不能作数）。按原则开头"没有覆盖的问题不自行选定"，这几条需要裁定或确认。
6. **11.5"程序的输出……在各平台上是相同的字节"**与 7.1、7.6（超越函数只承诺上界，默认的 `reassociate`/`contract` 下不同设备不逐位相同）在数值输出上相抵：`println(exp(x))` 在两个平台上可以打印不同的字节。建议 11.5 限定为文字的规则（换行、浮点转文字的规则本身），或写明数值内容按第 7 节。
7. **7.1"NaN 的负载位与信号位不属于值"与 7.7"`max`、`min`、`relu` 得出的 NaN 一律是标准的安静 NaN"**：前者说负载位不可观察、不保证，后者对它作了承诺。不冲突到要改实现，但读起来相抵；建议 7.7 这句说成实现的性质，或删去。
8. **7.3 表里 `change_precision` 写"以较低精度（TF32、BF16 等）计算"**，7.2 的定义是"降低与提高都算"。表的说明窄于定义。
9. **10.5 第 6 条"算子声明 `nondeterministic`"**没有给出声明的写法（像 `panic` 一样的关键字，还是只经 C++ 入口的记录项）。文档写成记录上数值语义的一项，由陈述数值语义的那个入口写。
10. **广播规则原则里没有**：4.2 说 `===`"形状规则与其他逐元素运算相同"，7.1 说"维度可能为 1 的广播在形状确定之前不给出索引映射"，但尾部对齐、长度 1 拉伸的规则本身没写；7.1 这句也是下标语义的事，放在"规范算法"一节里不顺。文档在 properties 第 5 节写了尾部对齐的规则（与实现一致）。
11. **架构 2.4 把"代价，供提取与调度使用"列为算子定义的一项**，与原则 9.11"提取的代价是一个显式的函数值，由目标库提供……内核不判断谁贵谁贱"不一致；实现里记录上有 CPU 的相对代价（第一部分第 14 条）。文档按原则写：记录只给性质，代价函数归目标库。
12. **缺省读法不对称**（观察，不是矛盾）：没写 `uses` 是保守的"写全局资源"，没写 `panic` 却是乐观的"不会故障"承诺。仓库内靠检查脚本、第三方靠运行时检查（契约第 5 条）兜底；原则里两句分在 3.3 与 3.9，读者容易以为两者都保守。
13. **4.2"位运算用函数（`bit_and` 等）"**，而 4.1、5.1 又有一元的按位取反 `~`。小的措辞不一致。

## transforms/

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `375a283ba1`）。行号是该检出的行号。路径相对 `src/`，另注明的除外。只读核对，没跑构建与测试；"已知失败"读自计划文件的标记，不是实跑。

### 一、与实现的差距（实现欠账）

#### 用户面与模块

1. **用户的 `grad` 今天走 C++ 引擎**：`autodiff` 模块登记 `autodiff:grad`、`grad_aux`、`with_grad`、`with_grad_aux`（`stdlib/autodiff/operators.cpp:216-221`），不在 `std::cxx::` 下（`stdlib/std.cml:370` 的 `namespace cxx` 只有优化遍）。仓库里 `import … grad/with_grad … from autodiff` 的文件 518 个，`from vjp`（库）172 个（`test`、`examples`、`showcase`、`benchmarks`，`git grep -l` 计数）；训练用例 `test/cases/modules/optim/training.cml:20` 也走引擎。原则 9.9 与 12-05 裁定要求指向库、引擎进 `std::cxx::`。
2. **模块布局与本稿不同**：库的求导在模块 `vjp`（`stdlib/vjp.cml:116-243`），`jvp`、`vmap` 在 `transforms`（`stdlib/transforms.cml:24-35`），`stop_gradient` 在 `laws`（`stdlib/laws.cml:23-25`）。本稿定为 `autodiff`（求导库）+ `transforms`（三个算子与 `vmap`），见第三部分第 1 条。
3. **库覆盖不到引擎的全部算子**：据 `docs/design/program-transforms/route5-one-derivative-census.cn.md` §6 的读数（未重测），引擎能求导、规则集没有规则的 15 个：`nn` 的 `conv2d`、`batch_norm_train`、`max_pool2d`、`avg_pool2d`、`embedding`、`softmax_cross_entropy`、`softmax_cross_entropy_labels`，`math` 的 `erf_f`、`erf_d`、`erfc_f`、`erfc_d`、`sqrt_d`，以及 `pow`、`slice_sub`、`idx_take`。用户切到库之前要补齐（本稿 library 第 6 节"库能求导的算子不得少于引擎"）。
4. **规则右侧带不出匹配节点的 `with` 实参**：卷积、池化的律只能钉一个窗口（`stdlib/transforms/rule_expand.cpp` 拒绝右侧传上下文实参，同一份 census §6"窗口"一段）。属于规则语言的缺口，归 `graph-editing/`，但挡住第 3 条的 `nn` 部分。
5. **`has_aux` 两套写法不一**：库是另一个名字 `has_aux(f)`（`stdlib/vjp.cml:226`）加 `grad(f, has_aux: bool)`（`:243`）；引擎是 `grad`/`with_grad` 的第二个参数，只收常量 `true`（`stdlib/autodiff/operators.cpp:55`、`:81`）。本稿写成 `grad(f, has_aux: true)`、`with_grad(f, has_aux: true)`，机制见第三部分第 2 条。

#### 骨架

6. **`reinterp` 不是一份走图**：`reinterp` 只是按规则集类型所在模块查宿主的表（`stdlib/transforms/reinterp_operator.cpp:43-60`，`registerReinterpHost` 在 `:143`）；`vmap` 用共享的 `ReinterpWalk`（`stdlib/transforms/vmap.cpp:997`），`jvp` 有自己的一整套走图（`stdlib/transforms/jvp.cpp` 5483 行，入口 `liftGraph` `:5317`，宿主登记 `jvp_operator.cpp:364-378`）。架构第 6 节要求一份走图。
7. **规则集不是带规则的值**：规则集值是空结构体 `export let rules: RuleSet = {}`（`stdlib/rulesets/jvp.cml:49-53`、`rulesets/vmap.cml:60-64`），族按 `RuleSet` 类型声明所在的模块名认（`reinterp_operator.cpp:48-57`）；规则查的是内核里按"族名 + 左边头的文本 + 元数"建的全局索引，头由前端从声明的语法读出（`kernel/include/camel/core/rule_index.h:105-139`，`collectRuleHead`）。没导入规则集模块时报 "no ruleset module is loaded (import rulesets.jvp)"（`stdlib/transforms/jvp.cpp:272-273`）；`transpose` 靠 `vjp.cml` 导入 `rulesets.transpose` 才找得到规则（`stdlib/vjp.cml:62-63` 与文件头注释）。这与原则 9.9、9.11"导入一个模块不改变任何遍"、架构"按算子编号取、不读规则头、不按名字查族"都不符。
8. **用户函数的 `#jvp`、`#transpose` 标签不被库读**：库的 `jvp` 遇到贴了 `#jvp` 或 `#transpose` 的被调函数按名拒绝（`stdlib/transforms/jvp.cpp:1796-1811`，"a rule tag this transform does not read"）；只读 `#vjp`（`jvp.cpp:809`、`:955`，`transforms/transpose/reverse_rule.cpp:4-11`）。原则 9.9 三种标签都是规则来源。
9. **`EACH` 没有处理**：`stdlib/transforms/` 里没有一处引用 `GCNodeKind::Each`；`reinterp`、`split`、`transpose` 遇到 `EACH` 怎样（拒绝还是走错路）未实测。本稿写了 `EACH` 在三个算子里的规则（skeleton 第 3、4、5 节）。
10. **图上仍有变量单元，梯度不经过它们**：`jvp` 遇到装着可导值的变量单元（`TupleType::isCell`，`kernel/include/camel/core/type/composite/tuple.h:258-266`）拒绝，消息 "Gradients do not flow through variables"（`stdlib/transforms/jvp.cpp:4702-4752`）。原则 3.5 说 `var` 一律化成 SSA、梯度照常经过。根子在建图（`evaluation/` 的欠账），这里是它在变换上的后果。
11. **`var` 形参被拒**：`jvp.cpp:5320-5333`。本稿按原则 3.5 写成"多交出的值，提升后同样多交出"。
12. **函数内部 `Ref` 的提升没找到**：原则 9.9 要求 `Ref<T>` 提升为装着值与切向的 `Ref`、反向化成按值的状态；`stdlib/transforms/` 里没有找到对应代码（只找到第 10 条的变量单元拒绝），未实测。
13. **递归**：尾递归改写成循环已有（`stdlib/transforms/tail_loop.cpp`）；树形递归 `jvp` 按名拒绝（`jvp.cpp:5418`，与原则一致）。但 `split` 还拒绝非尾的线性递归与互相递归（`stdlib/transforms/split_recursion.cpp:178-203`），本稿按分支残差的规则写成可以求导，见第三部分第 4 条。
14. **`vmap` 没有任何循环**：三种循环一律拒绝（`stdlib/transforms/vmap.cpp:940-990`，注释自认 12-02 的带掩码循环"not built yet"）；也没有先试 `LOOP` 改写成 `EACH`（12-05 裁定）。带批条件的分支：有效应拒绝已有（`vmap.cpp:440`）。
15. **`split` 的声明只写了 `float` 的形状**，另有合并算子 `split_transpose`（`stdlib/transforms/signatures/transforms.cml:82`、`:87`；该文件"for reference only, not compiled"）。本稿把"拆分时就把后一半转置好"写成实现可以做的融合，不作为用户可见的名字。
16. **后一半的类型带着原函数的资源**：`split.cpp:1895-1902` 给后一半声明 `function->resources()`，注释说"each half publishes the source's effects"。原则 9.9 说后一半只有纯的线性计算。是只多声明了资源还是效应节点真的进了后一半，未核实。
17. **重算是函数 `remat(f)` 加图上的标志位**：`remat` 复制函数体并置 `kGraphFlagRecomputeBackward`（`stdlib/transforms/remat_operator.cpp:1-14`，声明 `signatures/transforms.cml:135`），`split` 读这个位、整段只存形参（`stdlib/transforms/split.cpp:1446-1460`）。12-05 裁定改为标签 `#recompute`、删掉 `remat`；前奏里没有 `#recompute`（`stdlib/prelude.cml:64-75` 只有 `jvp`、`transpose`、`vjp` 三个标签）；没有块上的写法、没有策略参数。标志位本身也违反原则 2.3（图上存用户看不见的标记）。`ckpt.cml:15-18`、`autodiff.cml:42-47` 的注释仍以 `remat` 为名。
18. **转置的值端口与声明的类型不一致**：`transpose/signature.cpp:86-103` 为规则读了值的参数造值端口（11-25 裁定），注释自认 `Transpose<F>` 写不出这个形状；而 `stdlib/types.cml:297` 的文档说这种函数会被按名拒绝（`parameter-value-not-promised`）。两处代码文档互相矛盾，类型问题见第三部分第 3 条。
19. **遇到代码未知的函数值时不调用去函数化**：外层 `jvp` 遇到运行时才算出的被调函数直接拒绝，"jvp has no forward transform for this function"，没有原因、没有位置（`stdlib/transforms/jvp_operator.cpp:188`，`test/plans/feat/transforms/nested.plan.toml:69`）。本稿写成先按候选分派、候选未知才拒绝。

#### 类型

20. **`Jvp<F>`、`Vmap<F>` 是无右边的声明，由 C++ 算**（`stdlib/types.cml:268`、`:275`，宿主的 `typeFunction` 在 `jvp_operator.cpp:367`）；没有 `Lift<F>` 这个名字。原则 5.6、9.9 要求写在库里、`jvp(f)` 的类型是库的别名 `Lift<F>`。
21. **`Tangent`、`AuxOf` 是 C++ 原语**（`kernel/core/type/typecall.cpp:34-44`）；按原则 5.6 能用 `match type` 写成 Camel。同 `types/` 审计第 18 条。
22. **离散值的切空间与原则相反**：`kernel/core/tangent_space.cpp:107-111` 让整数、布尔"没有切空间"，带一个离散成员的结构体随之也没有（`:55-66`）；另有一套"给用户的切向"`gradientTypeOf` 让它们取自己的类型、值为零（`stdlib/transforms/jvp.cpp:385-393`）。原则 9.9：数字与布尔有切空间，就是它自己的类型。两种说法并存，应收成一种。
23. **图上存的来历与孪生算子仍在**：`asLift` 出现在 4 个文件、`tangentArgs` 在 11 个文件（`kernel`、`compile`、`stdlib` 下）；`*_stated` 一族 16 个算子仍在（`add_stated`、`concat_stated`、`div_stated`、`matmul_stated`、`max_axis_stated`、`mean_axis_stated`、`mean_stated`、`min_axis_stated`、`mul_stated`、`reshape_stated`、`slice_stated`、`subtract_stated`、`sum_axis_stated`、`sum_stated`、`sum_to_stated`、`take_stated`，规则在 `stdlib/rulesets/*.cml`）。架构第 5 节要求形状作为标准残差、删掉它们。

#### 诊断

24. **库的拒绝是运行期故障加自由文本**：`refusal_text.cpp` 用 `RuntimeDiag::RuntimeError`（`stdlib/transforms/refusal_text.cpp:446-491`），每次走图只记一个停点就抛出（`refusal_text.h` 的 `raiseRefusal`）；`std::macro` 阶段没有收集全部拒绝；注册过的 `NotDifferentiable`（`kernel/diagnostics/registry.tsv:185`，`0x000150`）只有引擎用。"函数值是在哪里选出来的"关联位置没找到。原则 9.9 两条都要求。

#### 嵌套

25. **库的二阶导与组合多数还不出数**：`test/plans/feat/transforms/nested.plan.toml` 10 条里 7 条标 `known_fail`（`nest_square`、`nest_cube` 停在 `transpose_operator.cpp#refusalSentence`"parameter at position 3 reads a value this call does not carry"；`nest_named`、`nest_lambda`、`hessian` 停在 `jvp_operator.cpp:188`；另有 `confusion`、`nest_quartic`）；`compositions.plan.toml` 11 条里 7 条标 `known_fail`（`grad_vmap_f`、`vmap_grad_f`、`grad_vjp_g_zero`、`nested_grad_min`、`nested_grad_through_a_binding`、`hessian_of_a_quadratic`、`grad_of_grad_quartic`）。`jvp_vjp_f` 不在已知失败里。闭包规则（skeleton 第 6.1 节）没有做全。12-05 裁定二阶反向进 0.3.0 主线。

#### 实现形态

26. **三个算子只有 C++，没有 Camel 定义**：`transforms:transpose` 是 `#op` 无体声明（`stdlib/transforms.cml:41-43`），`reinterp`、`split` 也只在不编译的签名文件里（`signatures/transforms.cml:60`、`:82`）。本稿按原则 10.4 写成"Camel 定义为语义 + `#impl` 原生内核"，见第三部分第 5 条。
27. **ONNX 导出是 C++ 导出器**（`stdlib/onnx/` 约 10,880 行，`exporter.cpp`、`lowering.cpp`），不是规则集上的 `reinterp`（原则 9.9）。归 `backends/` 施工。
28. **树与检查点**：`tree_leaves` 仍是建图器按 URI 认的内建（`compile/src/gir/tree.cpp:36`）；检查点内核运行时按静态类型走树。两条已在 `types/` 审计第 13、14 条，这里只引用。

#### 已核对、与设计一致的（不是欠账）

循环的残差是 `LOOP` 的收集输出、每轮一个元组，后一半按轮读（`stdlib/transforms/split_loop_cut.cpp:14-35`）；分支的残差是每个分支一个 `enum`、每臂一个变体（`split.cpp:610-644`）；残差是 `lin` 的捕获、不进类型（`split.h` 头注释，`SplitHalves`）；变换在 `vjp(f)`/`grad(f)` 求值时做一次（`stdlib/vjp.cml:116-122`、`:184-190`）；转置为读值的参数留值端口（`transpose/signature.cpp:86-96`）；转置结果按图版本只建一次（`signatures/transforms.cml` 的 `transpose` 文档）；效应照抄、同步链保留、提升后的类型声明原资源（`jvp.cpp:417-420`、`:2961-2975`）；`jvp`、`transpose` 登记为纯、读图（`jvp_operator.cpp:383-390`）；树形递归按名拒绝（`jvp.cpp:5418`）；`first_with_as_param` 拒绝参数包、`var`、`constas`（`signatures/transforms.cml:150-171`）；`jvp` 参数表先原值后切向（`jvp.cpp:381-393`）；`#impl` 函数按 Camel 函数体求导（`jvp.cpp:4415-4432` 只在内核与函数体端口数不合时拒绝）；`random` 的键、`fold`、`split`、`uniform`、`normal`、`randint` 是纯函数、Philox 是 `#op`，全局流 `seed`/`next_key` 写资源 `rng`（`stdlib/random.cml:30-226`）；`ckpt` 的整体替换、清单、编译期叶子检查（`stdlib/ckpt.cml:22-68`）；`optim` 的 `init`/`update` 对参数树通用、用 Camel 写（`stdlib/optim.cml:96-170`）；`tree_map`、`tree_reduce`、`tree_unzip`、`tree_paths` 是 Camel（`stdlib/tree.cml:28-94`）；精度转换有前向规则（`stdlib/rulesets/jvp.cml:1809-1820`）。

### 二、旧文档里丢掉的

#### `docs/design/program-transforms/README.cn.md`

- §1 的行数、"7 个闭包"读数：过程证据，不写。
- §2 `zip` 作为类型拆拼的第一条验收：归 `types/`。
- §3 规则文件路径、示例规则的写法（`x + w => func (dx, dw) { … }`）：规则写法另行设计，本稿只留接口。
- §3"线性原语只有十几个"的清单：规则库的内容，不写。
- §4.1 `Signature<F, h>`/`Lifted<F>` 的命名，"两条链"的拆箱表示：实现细节；类型改称 `Lift<F>`。
- §4.1 作者 10-31 的几段语录（分支先建区域、哨兵值、效应照抄三样）：过程记录；实质（切向逐轮累积、效应连同同步链与资源照抄）已写进 skeleton 第 3、6.3 节。
- §4.1"缺规则的诊断载体仍是运行期故障"：被原则 9.9（`std::macro` 阶段收集全部、注册诊断）取代。
- §4.2 循环"能测但分辨不出走序"的状态说明：现状，不写。
- §4.3"转置没有值参数、没有 `with` 列表"：被 11-25"转置要读的值有端口"取代。
- §5 `operandAsCompiled`（C++ 引擎展开前不许改写操作数）：对照引擎的实现约束，引擎冻结后不进设计。
- §5 验收对照 ADBench 的 GMM、BA、LSTM：归 `testing/`。
- §6 施工顺序：不是设计。
- §7 待定"转置规则头怎样标线性实参"：被值端口裁定取代；"元层读图的写法"：归 `graph-editing/`；"规则集作为运行时的值"：原则定为编译期值。
- §7 已定"规则集是空结构体 `RuleSet`、按声明认族、取值不取类型参数"：被原则 9.9/9.11 的"规则集是带规则与 `Lift` 的编译期值"取代；具体写法归 `graph-editing/`。
- §7 `vmap` 遇到分支、遇到带批条件的循环（12-02）：保留，写进 library 第 4 节。

#### `nested-transforms.cn.md`

- §1 为什么嵌套曾经做不到：过程。§2.1–2.5 的实质（求值时做完、闭包规则、规则互相覆盖、提升转置出的闭包、闭包三条规则）保留在 library 第 5 节与 skeleton 第 6.1 节。
- §4 对 GNC 定义的改动：ECOOP 一侧，不写。
- §5 迁移代价（`split` 输出形状改动波及金标）：过程；2^k 的增长保留。
- §6 待负责人定的三项：2.1–2.3 已在做；两套收口由 12-05 裁定取代；附录 A.2 运行时分派**未见裁定**，本稿写成"先去函数化、候选未知则拒绝"，见第三部分第 6 条。
- 附录 A.1（`#macro` 提前做）：保留（skeleton 第 1 节）。A.3（不透明算子、块算子要声明规则）：保留。A.4 与 JAX 的对照：只留一句（library 第 5 节）。

#### `m6-combination-numbers.cn.md`

- 三组组合的期望值、有限差分的步长与误差界：归 `testing/`。
- `remat` 的"残差数下降"读数与"今天没有那个数"：`remat` 已改为 `#recompute`；残差个数就是前一半多交出的值，读数归 `testing/`。

#### `vjp-parity-baseline.cn.md`、`route5-one-derivative-census.cn.md`

- 两份求导表的键级对照（`scripts/vjp-parity.mjs`、豁免清单、分组 A–F）、用例计数、车道安排：过程与读数，不写；"两边各能对哪些算子求导"作为对照的一层写进 library 第 6 节。
- 引擎独有、库要补的 15 条律与"一条律只钉一个窗口"：作为欠账列在第一部分第 3、4 条。
- 机器算子（`:tangent/*`、`:struct/*`）不搬：引擎冻结后无需设计。

#### `docs/design/training/`

- README §1 的 DDPM 证据：过程。
- §2 原则第 3 条"放宽只在 `@numeric(...)` 授予时"：写法已改为标签（12-05 `#requires` 那条一并改掉 `@numeric`），数值许可归 `operators/`。
- §3.4 `Device<T>` 按字段分配、§4.2 数据一次上传加 `gather`、§4.3 `#gpu` 的 `train_step`、§4.4 搬运是普通效应：归 `gpu/`（原则 13.3）；本稿只留接口。
- §3.6"展开在类型确定之后、自动微分之前"：归 `types/`（原则 5.5 实例化时展开）。
- §4.1 Philox 的位运算细节（`(bits >> 8) * 2^-24`、无偏拒绝、Box–Muller）：库的实现文档，不进设计。
- §5 算子支持矩阵（`camel inspect --ops --support`、CI 比较）：工具，归 `testing/` 或 `pipeline/`；"由定义图推出反向"保留为"有函数体的函数，变换进入函数体"（skeleton 第 2 节）。
- §6 混合精度的规范语义（bf16 的二次舍入定理、矩阵乘在 f32 中累加）：归 `operators/`；本稿只留"转换的导数是反向转换"与 `change_precision` 的分界。
- §7 显存分析 `camel inspect --memory`：原则里没有，归 `pipeline/` 工具或删。
- §7"重计算区域里用带状态的 `randn` 拒绝"：被原则 9.9"重算只动纯节点"取代（效应的值总是残差，不必拒绝）。
- §8.1 `Bytes` 与文件接口：原则 11.1，归 `modules/`（标准库）或 `arrays/`（数据块）。
- §8.2 检查点：保留（training 第 6 节）；`.ckpt-previous` 等具体名字与平台原语留在库文档。
- §8.3 分片读取与预取：归 `streams/`。§8.4 百万步耐久测试：归 `testing/`。
- §9 多卡：归 `gpu/`（原则 7.6、13.4）。
- §10 分工表、§11 阶段与验收、§12 待定 T1–T5：过程。T1（数组不作树的内部节点）保留；T2（重复用键给提示）丢掉；T3 由 `#recompute` 收口；T4 归 `streams/`；T5 已做。
- `bytes.cn.md`、`checkpoints.cn.md`、`implementation.cn.md`、`tree.cn.md`、`type-arguments.cn.md`：实现与实测记录；`type-arguments` 的内容归 `types/`（原则 5.9）。

### 三、原则里的问题（只报，不改）

1. **求导库的模块名原则没说**。9.9 只说"`grad`、`with_grad`、`vjp`、`jvp`、`vmap` 都在库里"，12-05 说用户的求导指向库。本稿选 `autodiff`（求导）+ `transforms`（三个算子与 `vmap`）+ `rulesets.*`，`stop_gradient` 从 `laws` 移进 `autodiff`；理由是 `autodiff` 已是用户写惯的名字，引擎进 `std::cxx::` 后这个名字空出来。请确认。
2. **`has_aux` 原则没有**，而两套实现都用"普通 `bool` 参数、只收常量 `true`、它决定结果类型"的写法，与 5.4"值进入类型只经 `constas` 参数"相抵，`has_aux: false` 被拒也是一条特例。候选：`constas has_aux: bool`（`false` 即普通形式）；或换成两个名字。本稿只写了调用形式，没定机制。
3. **转置的类型取决于函数体**。9.9"转置要读的值有端口"让 `transpose(f)` 的签名随"规则右侧读了哪个参数的值"而变，这是图的事实，不是类型的；而 5.6 说由参数算出的函数类型（`Vjp<F>` 等）都写成库里的类型函数。`vjp` 的路径上不会出现值端口（`lin` 只接切向），只有用户直接 `transpose` 一个读了参数值的函数时才有。需要一句话说明这个类型怎样给出（像残差一样"按图填"，或限定 `transpose` 只收不读参数值的函数）。代码里两处文档也互相矛盾（第一部分第 18 条）。
4. **递归只说了树形**。9.9 拒绝树形递归，理由是"反向只能是一条线"；非尾的线性递归与互相递归没说。本稿按"分支的残差是和类型"加 5.2"递归经过 `enum` 允许"推出它们能求导（残差是带递归的 `enum`），代码今天拒绝。请确认这条推论。
5. **调用代码未知的函数值**（nested-transforms 附录 A.2 运行时分派）没有裁定。本稿写成：先调用共用的去函数化按候选分派（9.1 的"调用共用的实现自己处理"），候选未知才拒绝——这是推论，不是裁定。另一条路是让外层变换在运行时对那个值做变换（9.1 允许运行时做变换），代价是导数函数带读图访问、缺规则成为运行时故障。
6. **`find`、`race`、流在变换下怎样，原则没说**。本稿只写了按位置收集、按位置保留的 `EACH`（与 `evaluation/concurrency` 初稿"共享输入的余切按确定的合并树相加"一致），没写早停的 `EACH` 与流。
7. **规则产出的节点带什么数值许可**，7.5 只说"内联、展开定义图时许可随节点保留"。本稿推为"带被替换的原语节点上的许可"。请确认。
8. **"输出图里没有回传闭包"的读法**。9.9 这句与架构第 5 节"残差仍是闭包的捕获"字面上相抵。本稿的读法：不以闭包链作残差，被调函数的残差是值；`vjp` 交出的回传函数是一个代码静态、捕获残差的闭包。建议原则改成这种说法。
9. **两个 `Lift`**。9.9 同时说"规则连同它的 `Lift` 类型函数由规则集模块导出"（作用在值的类型上）与"`jvp(f)` 的类型 `Lift<F>` 是求导库定义的类型别名"（作用在函数类型上）。本稿把两者写成同一个规则集类型函数的两种用法，库的 `Lift<F>` 是它在前向规则集上的别名。措辞可再明确。
10. **三个算子的实现形态**。原则第 1 节要求全程序变换用 Camel 写、C++ 只留最小内核；10.4 把 Camel 定义 + `#impl` 原生内核定为"常用而热"的形态；架构第 6 节写"先用 C++ 做对、再写成 Camel"。本稿取 10.4 的形态。用 Camel 写 `reinterp` 需要在 `edit` 块里按规则右侧造节点，依赖 `graph-editing/` 的设计；若 0.3.0 做不到，请决策者定 0.3.0 的落点。
11. **`#recompute` 的策略参数**原则只说"可以带"，没有词汇。本稿只写了含义（哪些中间结果仍存），名字与取值留给求导库。
12. **`#vjp` 只给反向**时前向模式怎样，原则没说。本稿写成与 JAX `custom_vjp` 相同：前向与以它为内层的嵌套前向在它处拒绝（与实现的"线性桩"做法一致）。

## modules/

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `375a283ba1`）。行号是该检出的行号，路径相对 `src/`，另注明的除外。只读代码，没有跑构建与用例；"没有"指在代码里找不到。

### 一、与实现的差距（实现欠账）

#### 编译单位与装载

1. **全程序一个建图器、一张 `__root__`，不是按单位编译。** `compile/src/gir/builder.h:19-25` 写明"one builder serves every module ... ONE root graph"；根图在 `compile/src/gir/builder.cpp:46-53` 建。`compile/src/gir/program.cpp:4-27`：函数或顶层值"由第一个需要它的模块"按需建，捕获（`linkCaptureSites`，`program.cpp:1492-1495`）与资源（`measureInferredResources`，`:1521`）的不动点对全程序求。新文档 units 第 2、6、8 节要求每单位一段顶层段、按单位求不动点、单位之间只读接口。
2. **单位是单个模块，不是导入的强连通分量。** `ModuleUnit`（`builder.h:165-185`）一个模块一个；互相导入的模块没有合成一个单位。
3. **没有"接口"这个对象。** 导出的名字按程序记在 `ProgramExports` 里（`kernel/include/camel/core/module/module.h:500-562`，注释写明"一个程序一张导出表"）；泛型模板以建图器内部对象的不透明指针导出（`module.h:76-87` 的 `graph_payload_t = shared_ptr<DraftGraphBuilder>`、`generic_payload_t`），不能落盘，也不是名字解析之后的声明（units 4.3）。接口指纹不存在。
4. **一个模块在一个进程里被编不止一次。** Camel 写的遍与工具函数经 `compileAsProgram` 用自己的建图器把模块"编成一个自己的程序"（`kernel/include/camel/core/module/userdef.h:141-161`，调用处 `kernel/runtime/definitions.cpp:300-308`，`kernel/execute/camel_pass.cpp:111` 的注释）；算子的定义库经 `compileAsLibrary` 另编（`userdef.h:128-139`，`definitions.cpp:242`）。新文档 units 第 6 节：一个单位一个进程只编一次，遍是已装载单位里的函数值。
5. **图号是全程序一个计数器。** `context_->graphIds().allocate()` 在 `builder.cpp:50,354,379`、`builder_generics.cpp:2794,2926`；`program.cpp:1021-1026` 的注释自己写明"后编的单位从更高的基数开始"。每单位的分配器在未合入的枝上（`internal/work/module-cache/history.md` 的 `lane/module-cache-unit-alloc`、`lane/679-module-cache-units`），事项已标"等第三阶段"。
6. **装载 = 重新编码并换号。** `compile/src/module_source.cpp:453-470` 按 `freshIds` 调 `encodeToRuntimeProgram`，`compile/src/gir/graph_encode.cpp:398` 给每张图重新分配 `GraphId`。目标是按类型已知的位置改写编号、图没有进程级编号（units 第 5 节，`graph-model/` storage 第 8 节）。
7. **环境表不存在**：函数值仍是 `{Program*, GraphId, 闭包}`（`kernel/include/camel/core/rtdata/func.h:35-36`），名字到图经程序的表解析。属 `graph-model/` 的同一条欠账，本组的"装载时每模块建一张环境表"（units 第 6 节第 4 步）依赖它。

#### 泛型实例

8. **实例表是每个模板一个列表、线性查找，全程序一份；没有装载时的合并与一致性检查。** `builder_generics.cpp:2569-2600` 逐个比 `sameBindings`/`extents`/`sameConstas`；实例已按请求单位记账（`:2803-2813` 的 `rootSubGraphOwners_`），但"同键只留一份"靠的是同一进程里同一张模板实例表，不是装载时按键合并，同键内容不同的检查没有（裁定日志第 865 行写明"随模块缓存一并做"）。
9. **命名维度的取值进了实例的键。** 比较条件里有 `instance.extents == extents`（`builder_generics.cpp:2577`），`ExtentValues` 是"维度名 → 长度"（`kernel/include/camel/core/type/extent.h:38-39`）。原则 5.4、5.11：命名维度与未定的 extent 不产生新实例。键的内容归 `types/`，这里只记它影响合并。

#### 缓存

10. **模块缓存没有实现。** 树上没有 `.cmc` 的读写；缓存帧、四张表、装载适配器在未合入的 `lane/module-cache-stage23`（history.md 13:55 一条）。
11. **`--no-cache` 是个死开关。** 声明在 `tools/camel-cli/config.cpp:388`、`:883`（帮助文字"do not use cache"），`config.h:81` 导出，没有任何地方读它；`docs/cli.md:84` 写的是"Disable cache modules"。
12. **前奏按特例编译**：`Context::checkPreludeDeclarations`（`kernel/core/context/context.cpp:848` 起）每个上下文读一次 `prelude.cml` 并特殊登记；`stdlib/prelude.cml:10` 写明"These declarations are compiled with every program"。目标是普通的、可缓存的单位（libraries 6.2）。

#### 模块、导入与顶层

13. **顶层的外部写没有被拒绝。** `SemanticDiag` 里没有对应的诊断（`kernel/include/camel/core/error/diagnostics/messages/semantic.h`，模块相关的只有 `ModuleNotFound`、`ImportNameConflict`、`ModuleValueCycle`、`ModuleTypeCycle`、`TopLevelVarMutable` 等）；语言参考 `docs/language/05_modules.md:158` 仍写"初始化表达式里有效应也不执行"。原则 10.1 要编译错误。（顶层的 `var` 已拒绝：`compile/src/gct/builder.cpp:246-252`。）
14. **"导出的非泛型函数必须写返回类型"没有诊断**（裁定日志第 876 行"加一条诊断"）；`types/` 审计第 6 条同。它是接口稳定的前提（units 4.2）。
15. **导入的候选名多一条规则。** 非相对导入除了写的名字，还按导入方自己的点分名字逐层造候选（`context.cpp:996-1006`：`a.b` 里的 `import x` 依次试 `x`、`a.b.x`、`a.x`、`x`）。原则 10.2 只有按目录找一条；新文档 modules 第 2 节写成"一次导入只试一个名字"。这条回退让一个库的导入结果随它自己被导入时用的名字而变，请定删还是写进原则。
16. **模块的名字取导入时的写法。** `loadModuleFrom(moduleName, …)`（`context.cpp:1077-1083`）用的是解析出的候选名（`nn.layers`），`Module::qualifiedName` 用它显示（`kernel/core/module/module.cpp:534-540`）；同一个文件先以 `layers`（自己目录）、后以 `nn.layers`（模块根）被导入，按路径缓存（`context.cpp:928-933`）取到同一个对象，名字是先到的那个。新文档 modules 1.1 定为：名字是文件名，身份是文件。
17. **名字的优先级在实现里还写了两份**：`compile/src/name_layers.h:11-13` 自己写明 `builder_type.cpp` 的 `lookupType` 是"还没并进来的那一份"。
18. **语言参考与原则不符**（文档欠账）：`docs/language/05_modules.md:134`、`:158`、`:246` 仍写"全程序一张 `__root__`"；`:160` 写"模块顶层的 `var` 是本模块的一个资源"，与原则 10.1 和 `TopLevelVarMutable` 相反；`:226` 说参考页由 `stdlib/signatures/*.cml` 生成。

#### 库的边界

19. **`.cmo` 的二进制接口是 C++ 对象，不是 C 接口。** `camel_module_create` 返回 `Module*`（`kernel/core/module/dynamic.cpp:437-448`），模块直接继承内核的 C++ 类；版本核对已有（`dynamic.cpp:410-434`，`kernel/include/camel/core/module/dynamic.h:15` 的 `CAMEL_MODULE_ABI_VERSION 3`）。`abstractions.cn.md` 第 15 节要 C 接口加 C++ 包装。
20. **C++ 模块引用编译器的头文件**：`stdlib/` 下 13 个文件 `#include "camel/compile/..."`，如 `stdlib/math/operators.cpp:5`、`stdlib/rewrite/module.cpp:28`、`stdlib/transforms/module.cpp:22-23`、`stdlib/transforms/vmap.cpp:17-18`、`stdlib/std/fvm/compile.cpp:5`。违反"模块只看得见内核接口"与"遍只看图"（libraries 第 5 节，原则 9.1、10.5）。
21. **没有内核接口目录**：`kernel/include/camel/` 下是 `common`、`core`、`execute`、`profile`、`runtime`、`utils`，没有 `kernel/` 这一组公开头文件（架构路线四）。
22. **"只作参考"的签名文件还在**：`stdlib/{autodiff,ckpt,nn,tensor,tiles,transforms}/signatures/*.cml`；`stdlib/prelude.cml:18-22` 写明调用匹配仍由 C++ 规则决定、声明与 C++ 两边要保持相等。原则 9.3：签名只来自声明。
23. **测试设施在标准库里**：`stdlib/dup_probe/`（`module.cpp:4-11`：只为一次读数存在，故意重复登记一个协议）、`stdlib/test_support.cml`（`:4-7`："Facilities for tests of the runtime, not for programs"）、`stdlib/sim.cml`。
24. （不属本组，转 `pipeline/`）**在办（枝 `lane/release-0-3-0-driver-defun` @ `ec108654a8`，未落尖；尖上 `src/kernel/execute/pass.cpp` 仍有 `expandFixedLoweringSteps` 两处）**：`stdlib/std.cml` 里那句 *The pipeline runs it ahead of `std::opt` whether or not the program names it* 已在该枝删掉，改写为"降级是 `std::opt` 自己的第一步"；驱动侧 `FixedLoweringStep`/`fixedLoweringSteps[]`/`expandFixedLoweringSteps()` 三个符号连同那句注释一起删掉（`src/kernel/execute/pass.cpp`，`git grep -in 'defunction\|fixedLowering' -- src/kernel/execute` 现为空）。

### 二、旧文档里丢掉的

取代的旧组：`docs/design/module-cache/`（README、environment-table）、`docs/design/stdlib/README`；另有 `graph-model/` 审计转来的旧 `docs/design/graph-model/README.cn.md` 3.9、4.5–4.8、Q4、Q5、第 8 节。

**module-cache/README**
- 初心里的读数（只打印一个数约 19 ms、加 `import opt` 约 146 ms；空程序约一半时间在前奏）：读数不是设计，只留"为什么"。
- "语义上往上流的只有两处"（按名字扫全程序的写集合与被当成值用的函数名；泛型实例的归属）：前者是 SSA 落地前的历史，后者已由 12-05 裁定定下；新文档只留"信息只沿导入方向流、违反即缺陷"（units 第 1 节）。
- 失效条件里的"影响前端的命令行选项""算子的特征位"：改写为"命令行选项只经导入解析起作用"与"C++ 模块是一个单位，接口是它的算子记录"（cache 第 4 节）；没有找到别的会改变建图结果的选项，若有请补进第 4 条。
- "与其他部分的关系"里的依赖与先后（SSA、三项格式重构、先按单位编译再缓存再并行）：施工次序，不写。
- 待定两条：第一条（先量）是施工步骤，丢；第二条（换了路径算不算同一份）已定：身份是文件，挪了就重编（modules 1.1）。
- 论文读数"冷启动分有无缓存两列"：只留"性能读数写明缓存状态"。

**module-cache/environment-table**
- §1 现状、§2 `Program` 四件事的去向表、§4 与语义层删除的先后、§6 迁移步骤 S0–S3 与判据、规模读数：现状与施工次序，不写；函数值不绑 `Program` 归 `graph-model/`。
- §3.1"表要能回答 模块 + 名字 → 那一张 root 图"（顶层 `let` 进环境表）：不再成立。环境表只有顶层函数与实例（`graph-model/` model 2.2），顶层值经捕获绑定、链接时接到顶层段的节点（units 第 6 节）。
- D1–D12：D3 由 12-05 裁定定为"用到它的单位产出、装载时合并"（units 第 7 节）；D4 由同一裁定定为每单位一段顶层段（units 第 6 节）；D5 落成"单位内先登记全部声明，环境表在装载时建"（units 第 2、6 节）；D6 落成"接口"（units 第 4 节）；D1、D2、D7–D12 属 `graph-model/`（storage 第 3–7 节）或实现选择，本组不写。

**stdlib/README**
- §1 现状问题清单（98% 是 C++、重复、约定不一、资源名、三处写事实、残留、缺口）：盘点，不是设计；仍成立的几条进了第一部分（签名文件、测试设施）。
- §2 第 3 条约定里的资源名 `stdout`、`stderr`、`stdin`、`net`、`rng`、`process`：已被原则 3.3 的 `console`（三条通道）等取代，不写；约定细则留在 `docs/stdlib-conventions.cn.md`（它的第 1 节表格仍列旧资源名，属那页的欠账）。
- §2 第 6 条类型对齐（`Stream<T>`）：流是 `T..`（原则 5.4），类型对齐归各类型主题，不写。
- "目标：按函数数 Camel 写的占多数"：是指标不是规则，不写。
- §3 布局表（各模块内容、前奏清单、工具类模块）：模块目录与内容归 0.4.0；新文档只留分层与放置规则（libraries 6.2），前奏清单以 `stdlib-conventions` 第 6 节为准（旧表里的 `exit`、`assert` 等已挪动或不再成立）。
- §4 待作者决定的问题：已裁（裁定日志第 696 行），不写。
- §5 官方扩展库与表格的列结构：0.4.0 的领域库，不写。注意其中 `schema_of<'sales.csv'>` 在编译时读文件，与 cache 第 2 节"编译不读外部资源"冲突，0.4.0 做它时要么改成 `std::macro` 阶段的事，要么把读到的文件算进缓存的有效性记录。

**旧 graph-model 3.9、4.5–4.8、Q4、Q5、第 8 节**
- 3.9.1 实体三元组里的"模块名"：改为模块的身份（文件）加限定名（modules 1.1）。"C++ 模块的值是 root 上一个无输入的 `OPER`"：已被"用到处就是常量"取代（`module.h:374-380`）。
- 3.9.2"全程序一张 `__root__` + 所有者列"：被 12-05 裁定的每单位一段取代。
- 3.9.3 接口指纹"含推断出来的返回类型"：导出的非泛型函数必须写返回类型之后不再需要；"128 位、混入模型版本"：位数是实现细节，格式版本进了文件头。
- 3.9.4"泛型实例全程序每组类型一张"：被"用到它的单位产出、装载时合并"取代。
- 4.5 字节级格式（96 字节头、各节区偏移、魔数 `\x89CMO…`、按魔数区分 `.cmo` 与缓存）：缓存改名 `.cmc`、放在 `__cmc__/` 之后不必靠魔数区分；字节布局交实现，新文档只列各部分（cache 第 3 节）。
- 4.6 `TMPL` 存"声明的源码切片与位置基数"：改为名字解析之后的声明、位置相对声明记（units 4.3），理由见那一节。"实例归声明模板的模块、谁先要到就存在谁的缓存里"、"编译期警告不重放"：均被取代。
- 4.7"每次都算散列，不依赖修改时间"：改用 module-cache 较新的"先比修改时间与大小"。
- 4.8 九步装载里"给每张图分配 `GraphId`"：图没有编号了；其余压缩进 units 第 6 节，"按需装载图块"保留为"图可以按需解码"。
- Q5（2）"先默认关"、（3）"不重放"：被 12-02 的负责人裁定取代；（4）"只有缓存没有源文件不支持"保留（cache 第 3 节）。
- 第 8 节命名空间 N1–N8：已进原则 10.2，写在 modules 第 3 节；8.1 的现状表不写。

**旧原则 10.1–10.3 的文字**
- "不能导出 `var`"：顶层已没有 `var`，不写。
- "导入方的缓存在下列任一项变化时失效：导出函数的签名（含推断出的返回类型）、它间接用到的模块级值、它的效应、泛型函数的函数体"：改写为接口指纹（units 4.2），内容相同，去掉了"推断出的返回类型"。

**另：派工消息里写的"`.cmo` 缓存"与裁定不符**：缓存文件是 `.cmc`（裁定日志第 393、418 行），`.cmo` 是 C++ 原生模块（原则 10.4）。新文档按裁定写；发布版原则 10.3 没有写文件名与目录，新文档写成 `__cmc__/<模块名>.cmc`。

### 三、原则里的问题（只报，不改）

1. **"模块 + 限定名"里的"模块"没有定义，而同名模块可以同时存在。** 原则 10.2 自己的例子（入口目录的 `graph` 与标准库的 `graph`）就是两个同名模块在一个程序里；2.1、2.2、5.2（命名类型的身份）、10.1（捕获绑定）、10.3（实例键）都以"模块 + …"作键，10.2"完整的名字 `模块::路径::名字`"在这时也有歧义。新文档定为"身份是解析到的文件，名字是文件名，同名时诊断附路径"（modules 1.1），请审定并考虑写进 10.2。
2. **子目录里的模块叫什么，原则没写。** 语法与语言参考有点分路径与以点开头的相对写法（`parse/src/syntax/parser.cpp:584-606`，`docs/language/05_modules.md` 5.2），10.2 只说"模块名就是文件名"。新文档写成"名字仍是文件名，点分路径只用于导入"；相对写法按导入方的点分路径解析，那这个"点分路径"对同一个文件可能有两种（第一部分第 16 条）。
3. **10.3 的有效条件少了一条、窄了一条。**
   - 少了"导入解析到的文件不变"：改 `-I`、或在更靠前的位置新放一个同名文件，源码、各接口、编译器都没变，导入却解析到了别处（cache 第 4 节第 2 条）。
   - "它导入的各单位的接口"要按"编译时读过的各单位"理解：对命名类型做运算要读类型声明模块导出的重载（原则 5.7），实例化导入的模板要读模板所在模块够到的东西，这些模块不一定被直接导入（经再导出拿到的类型）。新文档写成记"读过的接口"（cache 第 4 节第 3 条）。
4. **10.4"库函数按实例编译、优化一次，结果进模块缓存"与 9.1、9.2、10.3 不合。** 编译期只有源码到图（9.1），`std::opt` 是用户写进流水线的遍；10.3 的缓存内容是单位的产出，不含任何遍的结果；遍可以有效应、可以带参数与规则集，跨次运行缓存遍的结果没有定义（键要含遍的身份与版本、参数、规则集、读过的绑定，且只对没有效应的遍成立）。新文档写成"跨次运行只缓存到源码到图，一个进程内变换的结果按事实缓存"（cache 第 2 节、libraries 第 4 节末），请定 10.4 那句是删去、改成进程内，还是要另立一项跨运行的遍结果缓存。
5. **3.3"导出函数推出的资源发生变化时给出警告"需要跨次运行的基线，与 10.3"用不用缓存，程序的输出与诊断完全一样"相抵。** `evaluation/` 把基线定为缓存里上一次的接口（resources 第 5 节）；缓存关掉、第一次编译、入口模块（不缓存）都没有基线，同一个程序开不开缓存诊断就不同。要么把这条警告定义成不进编译诊断的工具报告（语言服务器、`camel check`），要么给基线另找一个不依赖缓存的来源。
6. **10.3"入口模块默认不缓存"的"默认"暗示还有第二个开关**，而同一条说"一个命令行开关同时关掉读与写"。新文档写成"入口模块不缓存"，没有打开它的开关；请定去掉"默认"二字，还是要那个开关。
7. **10.1 只说"顶层不能有外部写"，它的理由同样覆盖对句柄的写**：3.1 把对外部资源与句柄的写都由所在区域用到，顶层的句柄写同样会在导入时执行。新文档写成两者都不能写在顶层（modules 4.1），请确认，或在 10.1 写明。
8. **10.1"各单位的顶层段按导入顺序组合"的"导入顺序"在导入关系是有向无环图时不唯一。** 新文档定为"从入口按 `import` 的书写顺序深度优先、被导入的在前、强连通分量整体一位"（units 第 2 节）。
9. **10.2 的查找顺序没写 `CAMEL_PACKAGES`**：实现与语言参考都在 `-I` 之后、标准库之前查它（`docs/cli.md:85`）；9.3 允许环境变量给出位置。补一句即可。
10. **10.3"编号在单位内有效，装载时换成全程序编号"与 2.3"图没有另设的编号身份"相抵**：对图，装载后没有全程序编号。同 `graph-model/` 审计第三部分第 3 条。
11. **运行时实例化需要编译器在场**：12-05 裁定"运行时才定类型的实例也进这张表"、10.7 宿主按实参类型实例化，都要求进程里带着编译器与模板；10.6 说 `std::cpp` 生成"可以脱离运行时独立部署的程序"。部署出去的程序被宿主以新类型调用泛型 `export func` 时怎么办，原则没写（只能链接运行时与编译器，或在转译时把要的实例列全）。10.7"实例化并缓存实例"的"缓存"指进程内的实例表还是模块缓存，也没写清；新文档按进程内的实例表写。

## backends/

核对基于 `Camel-fsh-dev` 的 `a7794af4b7`，只读代码，没有构建或运行。路径相对 `src/`，除非写明。

### 一、与实现的差距（实现欠账）

#### 宿主与 `std::run`

1. **Python 宿主不跟随 `std::run`**：执行 `export func` 固定用节点虚拟机（`bindings/python/module.cpp:12-16` 的说明，`module.cpp:889-890` 的 `NodeVMSchedPass vm(context); vm.callGraph(...)`）。设计（backends 第 7 节，原则 10.6、10.7）是用 `std::run` 的目标，默认 `std::fvm`。
2. **Python 宿主的另两条**（归 `arrays/`、`modules/`，这里只记）：执行期间不释放 GIL（`module.cpp` 里没有 `PyEval_SaveThread` 一类的调用）；泛型 `export func` 拒绝调用（`module.cpp:41-42`），原则 10.7 要求按实参类型实例化。
3. **`std::cpp` 没有 `run` 参数**：`stdlib/std.cml:156-157` 的 `cpp::<F>` 没有 `with` 参数；生成的程序也没有"执行运行时产生的函数"这条路（见下面第 9 条），所以"转译时取 `std::run` 的目标写进程序"无处落地。

#### 执行计划与后端共同守的

4. **经函数值的尾调用不是尾调用**：执行计划的尾调用只收 `FUNC`（`kernel/include/camel/runtime/exec_plan.h:290-291`"The FUNC nodes in tail position"）；字节码的 `TAIL` 只用于直接调用（`stdlib/std/fvm/bytecode.h:43,151`）；节点虚拟机的尾调用帧也只走直接调用（`stdlib/std/nvm/nodevm.cpp:198-260`）。设计（backends 第 4.3 节）按原则 3.9、9.6 要求直接调用与经函数值的调用一样不使栈增长、不计数。`std::cpp` 同样（旧稿 6.3 已记为"照普通调用处理"）。
5. **浮点除以零是故障**：解释器 `stdlib/std/builtin/operators/ops.cpp:637-652`（`f32`、`f64` 的零除数抛 `DivisionByZero`），生成程序的头文件 `stdlib/std/cpp/include/camel/standalone/num.h:107-121`（"dividing by zero is DivisionByZero at `site`, for floats too"，`bf16`、`f16` 同）。原则 7.1："浮点除以零得无穷或 NaN，不是故障"。两处要在同一笔里改（`operators/` 应当也记了解释器一侧）。
6. **后端里按名字的实现表**：`std::fvm` 的内联算子表按 URI 文字建（`stdlib/std/fvm/inline_operators_registry.cpp:24-30`），`std::cpp` 的译法表按 URI 查（`stdlib/std/cpp/operator_rules.cpp:1912-1916` 的 `findOperatorRule(uri)`），都不是挂在算子记录上的登记（原则 9.10，`operators/` record 第 4 节）。另：这些 URI 写作 `:op/add_i`，没有原则 9.3 要求的 `std:` 模块前缀（归 `operators/`）。
7. **遍的类别记在 C++ 类上，驱动按类分派**：`GraphSchedulePass`、`GraphTranslatePass`（`kernel/include/camel/execute/pass/sched.h:8`、`trans.h:8`），驱动以 `dynamic_cast<GraphSchedulePass *>` 判断（`kernel/execute/pass.cpp:2523,2701,2741,3030`）。原则 9.1 说"实现里都是函数，不设字段记录类别"。我在 backends 第 1 节写成"流水线只问这个遍执不执行程序，答案由遍自己给出"（`executesTheProgram()` 已经是这个形状），类层次本身是否要拆，见下面"原则里的问题"第 1 条。
8. **过时的注释**：`kernel/include/camel/execute/pass/base.h:47-52` 说"驱动在消费程序的遍之前每个值提取一种写法"，实际代码不做隐式提取、直接拒绝（`kernel/execute/pass.cpp:3070-3079`），代码是对的，注释要改。`stdlib/std/macro/eval.cpp:5` 自称"Macro compile-time evaluator"，与原则第 8 节"`std::macro` 不是编译期"相反。

#### `std::cpp`

9. **运行时改图的第三层没有**：桥只运载数、布尔、字符串、数组与外部对象（`stdlib/std/cpp/include/camel/standalone/bridge.h:53,86-161` 的 `Value::Kind`），没有"带着图的函数"；把函数值交给运行时算子在实参类型检查处拒绝（`stdlib/std/cpp/function_emitter.cpp:1013-1022`）。设计（cpp 第 9 节，原则 10.6）是函数带上它的图、改图的调用经桥交给运行时、新函数用 `std::run` 的目标执行。
10. **`std::cpp` 仍然拒绝程序**：拒绝走诊断 `TranslationRefused`（`stdlib/std/cpp/cpp_export.cpp:35-52`），拒绝点包括带收集输出的循环（`function_emitter.cpp:1481`）、若干函数值类型（`:1844`）、若干转换（`:2237`）、种类不是常量的 `fail`（`:2284`）、按算出的名字或位置取成员（`:1092,2018,2060`）、开秩的遍历（`:1288`）、`main` 的数组与结构体形参（`program_emitter.cpp:457-467`，而 `camel` 命令行能从文件读它们）、算出来的顶层值（`program_emitter.cpp:497-505`）。设计（cpp 第 1、10 节）是不拒绝：独立译法覆盖不到的经桥，`main` 能读的形参类型与 `camel` 相同，顶层值在 `main` 之前照常求。
11. **没有静态规划**：所有数组都是计数句柄 `rt::Array<T>`（`stdlib/std/cpp/cpp_types.cpp:473-477`），头文件里没有区域分配；转译器不读执行计划里的原地决定（`stdlib/std/cpp/` 下没有 `storageReuse` 的引用），移动只写在少数几处（`function_emitter.cpp:105-122`、`:904`）。设计见 cpp 第 4 节（原则 10.5）。
12. **`var` 仍有单元**：被闭包捕获的 `var` 与 `var` 形参译成共享的 `rt::Cell<T>`（`cpp_types.cpp:478-481`，`include/camel/standalone/fn.h:13-19`，`function_emitter.cpp:350-354`，`operator_rules.h` 的 `CppValue::Cell`）。原则 3.5：闭包捕获的是值，`var` 形参是传入值、传回新值，没有单元。根子在内核的类型里还有"单元"这种元组（`kernel/include/camel/core/type/composite/tuple.h:104-107`，打印成 `var T`），归 `types/`、`evaluation/`。
13. **模块形式没有标准类型的包装**：`CppEmitMode::Module` 只是不写 `main`（`program_emitter.cpp:680-814`），导出的函数签名仍是 `rt::` 类型。原则 10.6 要求对外的签名用标准 C++ 类型。另：声明名 `cpp::module_file`（`stdlib/std.cml:171-177`）与诊断里写的 `std::cpp::module`（`cpp_export.cpp:17-19`）不一致。
14. **桥上的数组逐元素拷贝**：`stdlib/std/cpp/standalone_bridge.cpp:8-12`（"an array ... as its elements copied out"）。设计（cpp 第 8 节）是按数据块交换。
15. **生成的程序读环境变量**：`CAMEL_ERROR_FORMAT`（`include/camel/standalone/core.h:204-208`）决定报告的格式，`CAMEL_TIME`（`core.h:242`）在退出时往标准错误写一行耗时。两者都在台账里（`test/tools/check-env-switches.mjs:75,81`）；是否算"改变输出的设置"，见下面"原则里的问题"第 7 条。
16. **注释与文档引用**：`include/camel/standalone/entry.h:21` 还说参数错误的报告"on standard output"，`core.h:249-256` 实际写到标准错误；`core.h:6`、`operator_rules.h:5` 等处引用 `docs/design/cpp-standalone`，替换时一并改。

#### JIT、`std::macro`、`std::prl`

17. **`jit:exec` 回调正在运行的后端**：`stdlib/jit/src/module.cpp:7-16`：算子"asks the backend that is running the program to run the callee's graph"，后端不是 fast VM 时拒绝。设计（backends 第 6 节，与 `gpu/` compile 第 3 节同一种写法，决策者已定）：对 `#jit` 函数的调用仍是普通调用，机器码是那张图上的目标事实，由执行计划在链接时选用；不设 `jit:exec` 这类回调后端的算子。`jit::compile` 因此不再改写调用，只编出代码、记成事实。
18. **`std::macro` 有自己的一份求值器**：`stdlib/std/macro/eval.cpp`（1451 行），读执行计划，但节点的求值不是与后端共用的那一套（目标架构 README 2.2"宏求值器也是一个后端，用同一套"）。
19. **`std::prl` 仍有逐节点的求值器与回调函数值的算子**：`stdlib/std/prl/taskflow.h:298-304`（`linear`）、`:495-515`（不合作用域模型的图"evaluated node by node"）、`:686-690`（`:mark/...` 的 map、apply、filter、reduce、foreach）。`repetition/` scheduling 第 2 节写的是"`std::prl` 没有自己的逐节点解释器"、只有 `EACH`/`LOOP`；这条应已记在 `repetition/` 的欠账里。

#### 对照与杂项

20. **对照的参考不是 `std::nvm`**：`test/tools/cppexec/run.py:5,620` 拿 `std::cpp` 与 `std::fvm` 比；`test/tools/backend-differential.mjs:5-9,39-40` 只比 `std::nvm` 与 `std::fvm`，`std::jit`、`std::prl` 排除在外。原则 9.2 定 `std::nvm` 为参考（归 `testing/`）。
21. **`std.cml` 里 `std::jit` 的声明放在"The allocator"一节下**（`stdlib/std.cml:179-198`），`:451-467` 留着一行没写完的文档注释与一串空行。
22. **顺带看到、归别组的（前半在办）**：流水线在 `std::opt` 前自动插入去函数化——**该枝上已改**：驱动不再插任何步骤，跑的就是程序写的 `passes`；`std::opt` 自己先跑 `std::defunctionalize report=false` 再简化（`stdlib/std/cxx/opt/opt/opt.cpp`），声明也这样写。原先的违反见原则 9.1、9.2"执行器不替任何遍补插步骤"已消；`.opencmlrc` 还读 `passes.prefix`、`passes.suffix`、`passes.fallback`（`tools/camel-cli/opencmlrc.cpp:154-162`），原则 9.2 说 `.opencmlrc` 关于流水线只记一条默认流水线（归 `pipeline/`）。

### 二、旧文档里丢掉的

旧组只有 `docs/design/cpp-standalone/README.cn.md` 与 `proto/` 下五个原型文件。

- 状态行、依据、基线提交、计时与负载说明，【实测】【读码】【未查】标注：过程记录。
- 第 0 节摘要里的实测表（`fib`、两百万字符串、编译时间）与第 5.1、7.4、12.3 节的计时表：读数，不是设计；只把结论留下（计数作形参最快，计数句柄比不回收更快更省）。
- 第 1.3 节后半那一串工作守则（"同一输入两种输出先停止加用例""把不稳定压成稳定地错""名单两个方向都查""故障句是语言的一部分""语言没有还是我们没有""grep 的口径"等）：过程教训。成立的检验规则收进 cpp 第 11 节与 backends 第 10 节（四个后端说同一句话、转译确定、名单两向、故障句逐字对照）。
- 第 2 节起点（覆盖率表、旧转译器的结构）、第 12 节分阶段、12.1 覆盖率表、12.2 缺陷 D1–D12、12.4 变基改动、12.5 落地守则、第 14 节"最不放心"、附录 A/B 与 `proto/*.cpp`、`proto/*.cml`：过程与历史。
- 第 4 节表里 `any` 的拒绝：语言已没有 `any`。
- 第 4、5.3 节的 `var` 单元写法（旧表的"`var` 名字与形参"一行本已是 SSA，但代码里还有 `rt::Cell`）：按原则 3.5 写成没有单元。
- 第 5.4 节"经 `Ref` 成环、计数不回收、10.5 允许不回收"：作废。现行原则 3.5、10.5 下 `Ref` 的内容里不能有 `Ref`、闭包类型提到握着的句柄，值不成环，计数能回收一切。
- 第 5.5 节"没有选的做法"（区域先被否、后被改选；`shared_ptr`、标准库值类型）：讨论过程；保留了"值类型只给元组等"的理由。
- 第 5.2 节"迁移之前两种后端结果不同"：过渡说明。
- 第 6.2 节"子图形态的臂（`FUNC` 臂图并入）"、第 6.3 节"`LOOP` 落地前降级为尾递归子图"、第 6.4 节的 `JOIN`、`SYNC`、`wait`：节点模型已改（臂只有区域一种形态，原则 2.2；排序靠 `GATE` 与三种边）。
- 第 6.3 节"经函数值的尾调用照普通调用处理、计数且用栈"：推翻（原则 3.9、9.6），改成经蹦床不使栈增长。
- 第 7.1 节"报告写在标准输出上，因为解释器写在那里"：推翻（原则 3.9 诊断一律写到标准错误；代码已改）。
- 第 7.1 节 `CAMEL_ERROR_FORMAT=short`"显示风格、不钉"：没写进新文档；诊断格式是全局选项（原则 9.3），生成的程序怎样取它见"原则里的问题"第 7 条。
- 第 7.2 节 `throw error(...)`：语言没有 `throw`（原则 3.9）。第 7.2 节"递归上限的故障能否被隔离【未查】"：没写，提为"原则里的问题"第 3 条。
- 第 7.3 节"只有显式声明了返回类型的 `main` 才输出返回值，没声明的不打印"：与原则 9.8 不符（返回值不论什么类型都是同一个意思，由驱动写出），新文档按 9.8 写。`exit(n)` 的旧算子名 `:exit` 改为 `process::exit`。
- 第 8 节的旧 URI 写法（`:op/lt_l`、`:mark/map_arr`、`:mark/isolate`）与"调用子图的算子"一类：按原则 3.6 没有回调子图的算子；URI 写法归 `operators/`。
- 第 8 节两处意外的打印（Q3）：解释器缺陷，已修。
- 第 9 节"张量过桥要拷贝，以后零拷贝是不改语义的优化"：改成设计（按数据块交换），现状记为欠账第 14 条。`tensor:zeros` 的元素类型清单、`c64`/`c128` 的签名不一致：归 `arrays/`、`operators/`。
- 第 10 节编译时间与预编译头、`docs/cpp_export_build.md` 的改写、"不提供 CMake"：前两项是读数与过程；CMake 只留一句"放进自己的构建只要一个目标与一个包含目录"。
- 第 11 节 `cppexec` 的命令、清单文件名、计划名：归 `testing/`。
- 第 13 节 Q1–Q8：Q1（报告逐字相同）、Q2（精确计数）、Q7（`--arg`）、Q8（秩 0 打印成元素）写成设计；Q3 已修；Q4、Q5（删 `std::cpp::bench`）已了结；Q6（`map` 先顺序）由 `EACH` 按下标的 `for` 取代。
- 第 14 节第 8 条"只在 Linux、clang 上实测"：过程；平台相关的只剩大栈线程，写进 cpp 第 5 节。

### 三、原则里的问题（只报，不改）

1. **遍的类别**：原则 9.1 说三类遍"实现里都是函数，不设字段记录类别"，但流水线必须知道一个遍执不执行程序（`main` 的参数是否必须到齐、`std::run` 的目标"不是调度遍就拒绝"——后者写在 `AGENTS.md`，原则 9.2 没写）。建议原则写明"遍自己回答它是否执行程序"，或把 `std::run` 对目标的要求写进 9.2。
2. **`std::macro` 属于哪一类**：原则 9.1 列调度遍时只举 `std::nvm`…`std::prl` 与 `std::nop`，第 8 节说 `std::macro` 执行程序的一部分、交回剩下的图——按 9.1 的定义它是调度遍（负责人 12-05 也这样说过），原文没有明说。
3. **`attempt` 隔不隔离资源极限**：原则 3.9 说故障源包括资源极限（递归过深、内存耗尽），`attempt` 把边界内的故障变成错误值，但没说资源极限算不算"边界内的故障"。后端与生成的程序要一致地实现，需要一句话定下。
4. **"调用加目标事实"不在原则里**：原则 13.3 只说 `tiles::compile` 的上传、区域执行、下载是纯计算，没说区域执行在图上是什么形态；`#jit` 原则里没有。决策者已定按 `gpu/` compile 第 3 节写（段是普通调用，编好的代码是目标事实，执行计划在链接时选用），backends 第 6 节已照此改。可以考虑在原则 13.2 或 10.4 补一句"编好的代码是图在某个目标上的实现，不是图上的节点或算子"，免得以后又加回调后端的执行算子。
5. **经函数值的尾调用**：原则 3.9 只说"尾递归不使栈增长"，9.6 说直接调用与经函数值的调用"数同一个数"。我据此写成两者都不使栈增长（backends 第 4.3 节、cpp 第 5 节的蹦床）。若负责人认为经函数值的尾调用可以用栈，要在 3.9 写明。
6. **C++ 模块接口的两处空白**（原则 10.6"生成的模块接口用标准 C++ 类型"）：没被处理的错误值与故障到了 C++ 调用方一侧是什么（我照 10.7 写成带种类名的一种异常）；泛型的 `export func` 怎么办（我写成不进模块形式的接口，因为实例化要编译器）。两处都请确认。
7. **诊断格式的来源**：原则 9.3 把诊断格式列为全局选项，又说改变输出的设置不进环境变量；`camel` 与生成的程序都读 `CAMEL_ERROR_FORMAT`（`docs/cli.md:131` 也这样写）。诊断写在标准错误上，算不算"输出"没有定。
8. **复数除以零**：原则 7.1 说浮点除以零得无穷或 NaN、不是故障，没提复数；生成的程序与解释器目前把复数的零除数当故障（旧稿第 4 节"复数的零是故障"）。按"浮点一律按 IEEE"推应当也不是故障，请在 7.1 或 5.1 写明。
9. **`main` 返回值的写法**：原则 9.8 说驱动在 `main` 之后把返回值"写出去"，没说写成什么样（照 `println` 的文字？`void` 什么也不写？）。我在 backends 第 8 节写成写到标准输出、`void` 不写，请确认。

## pipeline/

核对基于 `Camel-fsh-dev` 工作树（a7794af4b7）。行号是读到时的行号。

### 一、与实现的差距（实现欠账）

#### 流水线与 `.opencmlrc`

1. **`.opencmlrc` 的键不对**：实现读 `passes.prefix`、`passes.suffix`、`passes.fallback`、`passes.run`，流水线 = prefix + 命令行 + suffix，跑完没空再跑 fallback 列表（`src/tools/camel-cli/opencmlrc.cpp:34-40, 154-167, 213-246`；`main.cpp:977-998`）。设计：只有 `passes.default`（命令行一个遍都没写时用）与 `passes.run`；跑完没空交给的永远是 `std::run`。
2. **`.opencmlrc` 从哪里读**：实现先读当前目录，再读入口文件所在目录并逐键覆盖（`opencmlrc.cpp:182-207`），在哪个目录下敲命令会改变流水线。设计：从入口文件所在目录往上最近的一个，只读一个，不合并。
3. **`.opencmlrc` 写错被静默忽略**：读不了、不是 JSON、`passes` 不是对象都返回空配置（`opencmlrc.cpp:132-152`），列表里的非字符串被跳过（`opencmlrc.cpp:61-69`），不认识的键不报。设计：开跑前报错，位置指向文件里那一处。
4. **驱动程序往流水线里插遍（在办：枝 `lane/release-0-3-0-driver-defun` @ `ec108654a8`，未落尖）**：原来 `std::opt` 之前固定插入 `std::defunctionalize report=false`；现在驱动只跑程序写的遍，`std::opt` 的组合实现自己先跑那一步（`stdlib/std/cxx/opt/opt/opt.cpp:14-33`，与 `OptimizeSaturatePass` 跑 `opt::saturate` 同一写法），`src/stdlib/std.cml` 的声明与 `docs/cli.md` 的叙述同步改。拒绝文本里点的名也从被插入那一步改成程序自己写的 `std::opt`。判据：点名用例 `defun.fixed_before_opt` 改前改后都 PASS、`defun.*` 快层 21/21 与慢层 5/5 PASS。
5. **流水线按遍的类别做判断**：类别由 C++ 类表示（`GraphSchedulePass`/`GraphTranslatePass`，`src/kernel/include/camel/execute/pass/sched.h:8-37`、`trans.h`），读它的有：`firstConsumingPass`（`pass.cpp:2730-2746`）与开跑前的 `PassesNeverRun` 警告（`pass.cpp:2804-2818`，`main.cpp:805-811`）；`passListEndsWithoutExecuting` 按名字 `std::nop` 决定入口模块要不要有 `main`（`pass.cpp:2748-2761`，`main.cpp:402-405`）；`requireRunPassTarget` 用 `dynamic_cast` 查 `passes.run` 是不是调度遍（`pass.cpp:2688-2711`）；诊断的阶段名 `run` 与 `pass:<名字>` 按类别分（`pass.cpp:3037-3044`）；`executesTheProgram` 决定要不要查 `main` 的实参（`pass.cpp:3030-3069`）。设计：流水线只看遍交回的值；"图变空之后的遍不运行"的警告在图变空时给；`passes.run` 指向的遍跑完图没空时报错；实参与可执行状态由执行或消费程序的遍在自己的入口查。
6. **遍驱动认识具体的遍**：`std::profile opstats=true` 要在编译前读出（`pass.cpp:2763-2802`，`main.cpp:431-434`）；`std::nop` 按名字（上条）；`std::opt` 按名字（第 4 条）。违反目标架构核心抽象第 9 节"调遍的驱动不认识具体的遍"。`opstats` 的时机问题要换一种做法（例如内核计时的跳板改成运行时可开），不能靠驱动程序预读某个遍的参数。
7. **只在命令行流水线上查、源码调用里不查的条件**：可执行状态（写法附加表非空时拒绝，`pass.cpp:3070-3079`）与 `main` 的实参齐全（`pass.cpp:3045-3069`）只在 `applyPassesDetailed` 里查；源码调用走的 `applyRegisteredPass`（`pass.cpp:2495-2577`）不查。设计：这些是遍自己入口的检查，在哪里调用都一样（passes 第 5 节）。另外可执行状态的检查以遍上的标志 `acceptsWritings`（`base.h`）开关，是驱动程序替遍查。
8. **源码里调用 `std::fvm`、`std::jit` 被按名字封掉**：`src/stdlib/std/exec/pass_call_operator.cpp:136-146`（`PassCalledFromInsideItsOwnRun`）。组合遍 `f->std::macro->tiles::compile->std::fvm`（原则 9.2 的例子）今天写不成。
9. **源码里调用调度遍交回原函数的副本**：`pass_call_operator.cpp:176-191`，执行之后交回的函数再调用会把效应做第二遍。设计：交回只交出执行结果、不再带效应的函数（pipeline 3.1，这条是我按 `(f: F) => F!` 与原则 9.1"返回部分求值后剩下的子图"推出的，见第三部分第 6 条）。
10. **源码里施加遍是对整个程序施加再按图编号挑回来**：`pass_call_operator.cpp:107-123, 152-170`。原则 9.1 要"对单个函数施加遍就是普通的调用，不经包装"；实现里遍看到的是整个程序，结果取决于这个函数属于哪个程序。
11. **用 Camel 写的遍只认泛型签名**：`src/kernel/execute/camel_pass.cpp:84-135`，非泛型的 `(f: T) => T!` 报"不是遍"。设计：形参类型能收根函数的就是遍。另：注释说遍所在的模块"按自己的程序编译"（`camel_pass.cpp:110-117`），与 `modules/` units 第 6 节"一个进程里一个单位只编一次"不符。
12. **遍参数的类型不全**：只支持 `bool`、`int`、`float`、`string`、`int[]`、函数（`src/kernel/include/camel/execute/pass/params.h:45`）。原则 9.3 的 `std::opt rules=[mylaws::negate]` 要规则数组；`std::opt` 也没有 `rules` 参数（`std.cml:200-222`）；参数值里的限定名不会按需加载模块。
13. **`std::macro` 的上限是全局选项**：`--max-macro-depth`、`--max-macro-rounds`（`src/tools/camel-cli/config.cpp:839-843`，`src/kernel/include/camel/execute/limits.h:44-56`），`std.cml:23-30` 上 `std::macro` 只有 `report`。设计：轮数是参数 `max_rounds`；深度不单设，用进程级的 `--max-recursion-depth`。宏求值器每次调用都在原生栈上嵌套、不做尾调用（`limits.h:44-46` 的注释，`std/macro/eval.cpp:67-74` 的报错），与各后端的计数不同，要改成读同一份计划、同一个计数。
14. **"标签没有效果"只看流水线上的名字**：`tagsNeverReadWarnings`（`pass.cpp:2887-2982`）只比对流水线里写的遍名（含前缀匹配），组合遍在函数体里调用的读者、程序自己在源码里调用的读者都不算，会误报。
15. **`passes.run` 指向非调度遍要在开跑前查出**：今天靠类别（第 5 条）。按设计改成"`std::run` 跑完图没空就报错"之后，指向一个会打印的转译遍时，打印会先发生再报错；可以接受，记在这里供决策者知道代价。

#### 命令行

16. **还在的第二种写法**：`--passes`、`--input`（`config.cpp:887-893`，解析在 `config.cpp:1225-1253`）；`--timeit pass/N` 代替 `camel bench`（`config.cpp:890-891`，`timeit.cpp`），并借用诊断格式出 JSON。
17. **没人读的选项**：`-S/--scheduler` 解析了没人用（`config.cpp:368, 834`）；`check -c/--config`、`-e/--ignore` 没人读（`config.cpp:427-428, 937-939`）。
18. **第二个读数开关**：`-P/--profile` 与 `--profile-mode` 只在调试构建里起作用的追踪器（`config.cpp:831-833, 880-882`；`main.cpp:838-848, 1045-1049` 的 `EXEC_WHEN_DEBUG`）。设计：删，读数只归 `std::profile` 与 profile 构建。
19. **`--reuse`** 作为运行选项与 `inspect` 选项（`config.cpp:903-906, 995-1001`；`main.cpp:1025-1027`）：运行时的那一半是 `std::profile` 的读数，编译期的那一半与 `--copies` 重复。
20. **`-o/--output`** 代替 `--result`（`config.cpp:900-902`）。
21. **`main` 的值写不写看返回类型是否"写出来"**：`main.cpp:901-902` 用 `entryDeclaresReturnType` 读语法树（`src/parse/src/entry.cpp:44`）。设计：`void` 不写，其余都写，写出来的类型与推出来的类型同一个意思（原则 9.8）。驱动程序也因此读了语法树。
22. **`--gpu-info`** 是运行的选项（`config.cpp:918-919`），设计是子命令 `camel devices`。
23. **`check`**：`-i/-s` 两个互斥开关代替 `--stage`（`config.cpp:932-935`）；`-o/--output` 写报告（`config.cpp:940`）；只读第一个输入文件、不收目录（`config.cpp:1225-1231`）。
24. **`inspect`**：单字母 `-t -T -s -S -a -A -c -C -g -G`（`config.cpp:947-952`），其中 `-t` 与全局 `-t/--threads` 一词两义、`-s`/`-S` 在别处另有意思；长名是 `--tok/--token-stream` 等而不是 `--tokens`；`--gct`、`--gir`、`--tns`、`--instances`、`--tags`、`--facts`、`--fact`、`--attrs`、`--ties`、`--gen`、`-p/-P/--pass-until` 都还在（`config.cpp:953-1003`）。设计里图的转储都是遍，编译器内部的树不是接口；`--tags`、`--facts`、`--instances`、`--ties` 要变成遍（或进 `std::jgir` 的选项），`--attrs` 是测试用的自检，应归测试工具。
25. **未实现的子命令**：`camel docs` 打印 "Not implemented yet"（`config.cpp:1190-1192`）；`camel bench`、`camel check-module`（原则 10.5）、`camel devices` 不存在。
26. **改变输出的环境变量**：`CAMEL_ERROR_FORMAT`（`config.cpp:482-490`）、`CAMEL_STARTUP_PROFILE`（`config.cpp:780`）、`CAMEL_TIME_PHASES`（`src/kernel/utils/phase_timer.cpp:219`）。12-05 裁定已要求改成命令行选项。环境变量的检查脚本不看命令行程序（`test/tools/check-env-switches.mjs:53-54`："a tool's own switches are its command line"），与原则 9.3"读环境变量的地方都登记在台账里"不符。
27. **JSON 格式的诊断写到标准输出**：`main.cpp:225`（`diagOut = useJsonFormat ? os : std::cerr`），违反原则 3.9"诊断一律写到标准错误"。
28. **程序可以从标准输入读**：没给文件时读 `stdin`，模块名记成 `stdin`、导入从当前目录找（`main.cpp:184-187, 244`）。设计不收：模块名与导入的起点都来自文件（原则 10.2），合成来源的名字也该是 `<stdin>`。
29. **发布构建里要读数时打一行普通文字**：`src/kernel/profile/profile.cpp:547-561`，不是登记过的诊断（不能 `explain`、不进 JSON）。
30. **用户文档过时**：`docs/cli.cn.md:176` 说转译遍消耗图、`:251` 说 ONNX 导出之后不执行（实现已改为原样交下去，`src/stdlib/onnx/passes/export.cpp:865-866`）；`:180` 说 `autodiff` 要求先跑 `std::macro`（违反原则 9.9）；`:84, 126` 还写 `-E/--error-format` 与 `CAMEL_ERROR_FORMAT`；`:222` 写流水线在 `std::opt` 前插入去函数化。语言参考与用户文档最后从本组重写时一并换掉。

### 二、旧文档里丢掉的

旧组只有 `docs/design/cli/README.cn.md` 一页；另把 `docs/cli.cn.md` 与实现里出现、新文档没写的也列在这里。

- 旧组：`std::macro max_depth=…`（`cli/README.cn.md:42`）——不设，`std::macro` 与执行共用 `--max-recursion-depth`（原则 3.9、目标架构 README 2.2"宏求值器也是一个后端"）；轮数保留为 `max_rounds`。
- 旧组：`check --report <file>`（`:72`）——删，诊断写标准错误，要文件用重定向；`check -o` 也一并删。
- 旧组：`check --rules <file>`、`--no-rules`（`:73`）——删，背后没有任何功能（`-c`、`-e` 没人读）。
- 旧组：`inspect tokens|cst|ast|gct|ops` 不带横线的词（`:74-75`）——改成选项 `--tokens|--cst|--ast|--ops|--copies`，与原则 10.5 写的 `camel inspect --copies` 同一种形式；`gct` 删（编译器是黑盒，核心抽象第 8 节）。
- 旧组：`inspect --copies` 删、改成遍（`:76`）——保留在 `inspect`：原则 10.5 与 `arrays/`、`evaluation/` 两组的初稿都写 `camel inspect --copies`，且它看的是执行计划不是图。见第三部分第 1 条。
- 旧组：`camel bench` 的输出"不再借用诊断格式"（`:44`）——保留，并补 `--json`。
- 旧组其余各条（`--input`、`--passes`、`-S`、`-P`、`--timeit`→`bench`、`--diag-format`、`--max-warnings`、`--gc`/`--spaces` 键值化、`--no-cache`、子命令化、单字母一览）都写进了新文档，没有丢。
- `docs/cli.cn.md`、实现：`.opencmlrc` 的 `prefix`、`suffix`、`fallback`——删（原则 9.2 只记默认流水线与 `std::run` 的目标）。
- 实现：流水线以 `std::nop` 结尾时入口模块可以没有 `main`（`pass.cpp:2748-2761`）——删。它按遍名开例外；看一个库的图可以给它写一个小的 `main`，或用 `camel check` 查。若要保留"没有 `main` 的模块也能转储"，应定义没有 `main` 时根函数是什么，而不是按遍名放行。
- 实现：开跑前的 `PassesNeverRun` 警告——改成图变空时给（理由见第一部分第 5 条）。
- 实现：`--reuse`、`-P`、`--profile-mode`、`--gpu-info`、标准输入读程序、`inspect` 的图转储类选项——见第一部分第 16–28 条。
- `docs/cli.cn.md:221`：`std::opt` 之外的旧遍名"不是别名"——不必写，原则第 1 节已经说删掉的写法就是普通的未知名字。
- `docs/cli.cn.md:228-230`：`std::macro` 要写在内联遍之前、内联遍不往未展开的宏算子要变换的函数里内联——这是内联遍自己按图的性质做的选择，归 `optimizer/`，流水线不立顺序规则。

### 三、原则里的问题

1. **10.5 写死了命令行的拼法 `camel inspect --copies`**。本组照写（cli 2.3），但它只能看到编译出来的程序的计划，看不到 `std::opt` 内联之后的；若负责人要的是"流水线改写之后哪里退化成复制"，它该是一个转译遍。建议 10.5 只说"复制提示工具"，拼法留给本组。
2. **9.2"别名由模块登记"** 与"同一件事只有一种写法"、第 1 节"不留别名"相抵，实现里也没有别名机制（`docs/cli.cn.md:208` 写"一个遍只有一个名字，没有短别名"）。本组写成"短名字就是模块导出的一个只有一步的组合遍"（passes 第 2 节）。建议删去这半句，或改成这个意思。
3. **9.8 的例子 `camel x.cml std::macro std::opt onnx::export_model`** 在现行规则下导出之后还会运行程序（转译遍原样交下去，9.1、9.2）。如果例子的本意是只导出，应在末尾加 `std::nop`；裁定记录第 193 行的同一个例子同理。
4. **9.4"流水线中没有这个遍时，编译器警告"** 在有组合遍与源码里调用遍之后不够准：读者可能在组合遍的函数体里，也可能是程序自己调用。本组写成"这次运行里可能调用读者的地方都没有"（passes 第 6 节），建议 9.4 改成这个说法。
5. **9.1 的调度遍举例没有 `std::macro`**，而它按定义（执行程序的一部分、可有效应、交出余图）正是调度遍；"把 `std::macro` 当编译期或当重写遍"是反复出现的误读。建议在 9.1 的调度遍里点出它。
6. **原则没有定义"空图"在函数值上是什么，也没说源码里调用调度遍交回什么**。按 `(f: F) => F!` 与 9.1"返回部分求值后剩下的子图或空图"，本组推出：执行过的计算换成结果、已发生的效应不再留下；`main` 的值由驱动程序作为输出效应写出，所以命令行上执行完是空图；源码里 `f->std::nvm` 交回只交出结果的同类型函数（pipeline 3.1）。请决策者确认，或交给 `graph-model/` 在模型里定义。
7. **递归上限与 `std::macro`**：3.9 说"各后端默认值相同、按同一规则计数"，没说 `std::macro`；第 8 节"`std::macro` 里的循环有轮数上限，与递归上限一样可调"读起来像 `std::macro` 另有一个递归上限。本组按目标架构 README 2.2"宏求值器也是一个后端"写成同一个上限，建议 3.9 或第 8 节明说。
8. **"诊断读数只有一个开关（profile 构建）"不在原则里**，只在负责人 12-01 的口头裁定里；原则第 1 节"检查机制"说运行时检查可以"只在调试构建开"，与"附加的诊断代码只挂在 profile 构建上"的边界没有写清（检查归调试构建，读数归 profile 构建，是本组的理解）。建议记进原则第 1 节或裁定记录。
9. **9.3 全局选项的括号列表**（回收器、内存上限、设备、模块搜索路径、诊断格式）读起来像全集，漏了日志、线程、递归上限、`--trace`、`--time-phases`、`--commit-check`。建议加"如"，或改成判据（"说的是整个进程而不是某一个遍"）。
10. **9.3 与别人的约定变量**：`NO_COLOR`（`src/kernel/core/error/diagnostics/render.cpp:77`）会改变诊断的输出字节，`CUDA_PATH` 决定去哪里找工具链。检查脚本把非 `CAMEL_*` 的名字当作"别人的约定"放过。原则没说这类变量算不算"改变输出的设置"；建议明说：业界通行的约定变量可以读，登记在台账里。
11. **9.2 没说 `.opencmlrc` 从哪里找**。本组定为"从入口文件所在目录往上最近的一个，与当前目录无关"，依据是 9.3"同一条命令行在哪台机器上都得到同样的结果"的精神；请决策者确认。
12. **9.8 没说推出来的 `main` 返回类型要不要写出**；实现按"写出来的才写出"。本组按"不论什么类型都是同一个意思"定为"非 `void` 都写出"，请确认。

## testing/

核对基于 `Camel-fsh-dev` 当前检出（HEAD `a7794af4b7`），只读代码与计划文件，没跑构建与测试。行号是读到时的位置。

### 一、与实现的差距

#### 检验入口与规则检验

1. **没有 `camel check-module`。** 命令表只有 `check`（前端的词法、语法检查，`src/tools/camel-cli/config.cpp:932-942`、`:1042`）与 `inspect`（`:1043-1047`）。原则 10.5 合进这个工具的四项契约检查，今天都没有统一入口。顺带：`camel check`（前端）、`rewrite::check`（规则）、`camel check-module`（模块）三个"check"同名不同事。
2. **`check` 吃手写清单，不按模块枚举。** `src/stdlib/rewrite.cml:175-177` 的输入是 `rules: Rule[]`；"库导出的规则都进了检验"由另一个用例拿名单对照断言（`test/cases/modules/rules/check_every_rule.cml:1-27` 与它的 verify 脚本），名单仍是手写的。
3. **`proved` 有两条翻译路。** 运行时的 `check` 永不给 `proved`（`src/stdlib/rewrite.cml:171`；`src/stdlib/rewrite/module.cpp:4169-4171`），它的翻译层只覆盖整数标量（`src/stdlib/verify/translate.h:14-18`）；`proved` 只出自 `scripts/rule-proofs.mjs`，它读 `src/stdlib/rules.cml` 的源文本（`:6-7`），是语言的第二个读者。设计要求证明器读编译好的规则值（checking 2.2）。
4. **带条件的规则不直接采样。** `src/stdlib/rewrite/module.cpp:4288-4291`：有 `when` 的规则跳过采样，只走引擎那条路。设计要求在条件成立的样本上比较（checking 2.4）。
5. **采样器只造标量与张量，没有资源。** `src/stdlib/rewrite/module.cpp:3297-3300`。两侧是语句块的规则、动作规则无从采样（原则 9.11 要求这两类采样检验）。
6. **采样流的身份不含 `with` 实参。** `src/stdlib/rewrite/module.cpp:1017-1028`：身份是"名字 + 类型元组"。设计按实例的键（含 `with` 值）派生（checking 2.3）。
7. **`nondeterministic` 的行与采样过的行没有分开列。** 判决与证据已经分开（`module.cpp:4280-4285` 写 `sampled` + `none` + 原因），报告的渲染没有单列"未检验"。小项。

#### 事实与原生实现

8. **事实的两条律没有按声明枚举的检验。** `src/kernel/facts/include/camel/facts/facts.h:38-44` 说"枚举规则与事实声明的测试工具检查它们"，这个工具不存在；`test/tools/facts/main.cpp:517-525` 只在自造的三节点视图上核对框架本身。登记的种类只有两个（`facts.h:55-56`），标准库里还没有 Camel 的 `fact` 声明。
9. **`#impl` 的对照逐个手写。** `test/cases/compile/native/impl_agreement.cml:1-12`、`test/plans/feat/compile/impl.plan.toml:146-151`：一个函数一个用例，没有按 `#impl` 枚举、按采样比较。
10. **声明求值器是张量模块里的测试专用遍。** `src/stdlib/tensor/passes/index_eval.h:4-9`（`tensor::test_index_eval`），只核张量算子，不在 `check-module` 里，也不随工具链给第三方用。
11. **契约的运行时检查与测试时检查多数缺。** 见 `operators/_audit` 第 11 条（第 2 条返回类型比对、第 1 条调试构建的访问记录都没有）；本组的"确定性""内部状态（冷热）""并行调用"三项对比今天没有工具。

#### 差分对照与比较的尺子

12. **后端的参考按列表位置定。** `docs/test-plans.md:1338-1341`（后面的副本与第一个比）；`--backends` 收窄后"第一个留下的"成参考（`:1062-1063`）。现有约 1308 个 `backends` 列表以 `nvm` 开头，另有约 70 个以 `fvm`、`prl`、`jit` 等开头，那些条目的"参考"不是 nvm。
13. **`std::cpp` 对照的是 `fvm`，且是单独的驱动。** `test/plans/feat/trans/cpp.plan.toml:38`（`agree_with_fvm`），不在 `backends` 副本里，参考也不是 nvm。
14. **没有多重集比较。** 规范化器清单（`docs/test-plans.md:1473-1540`，`test/tools/normalizers.mjs`）里没有不计先后的比较；带效应的 `each` 一族只能逐字节比或不比。条目也没有字段声明"这段按多重集比"。
15. **差分对照不认精化。** `test/tools/diff-compare.mjs:8-10` 退出状态总是比，原程序故障、优化后不故障报"不同"；一致性矩阵要求优化前后读数相同（`test/conformance/README.md:46-48`）。
16. **差分对照的数值界是固定的。** `test/tools/diff-compare.mjs:294-297`：默认 2 ulp、53 位；设计要求按元素类型与算子声明推出。
17. **"两张图相同"有三个定义。** `test/tools/same_graph.py:7-23`（规范 JSON 逐字节，与设计一致）；`test/tools/cml_roundtrip.py:5-20`（自写的双射同构，往返扫描 `test/tools/cml-sweep.mjs:19-21` 用它）；`test/tools/gir-dot.mjs:95`（DOT 同构，快照的 `gir_dot_isomorphic` `test/tools/run-tests.mjs:2982` 与 `diff-compare.mjs:17-20` 用它）。另外 `cml_roundtrip.py:45` 把 `control`、`sync`、`order` 并成一个关系比，一条同步边换成顺序边它看不出（原则 3.1 两者含义不同）。
18. **另起的格式。** `test/conformance/cases.json` + `scripts/check-conformance.mjs`；`test/exemplars/*/exemplar.toml` + `test/exemplars/check.mjs`。各有自己的"读数"与比较。一致性矩阵"读数从原则推出、写明节号"的做法是对的，应推广到计划条目，而不是留在旁边的格式里。

#### 计划、期望与读数

19. **构建种类有四种写法。** `tier = "debug"`、`debug_tier`、`profile_build`、`build`（`test/tools/run-tests.mjs:125-128`；调试层的选择 `:4778`）；`docs/test-plans.md:494-500` 自认是缺陷。调试构建只读标了的计划，不按目标与层选。`test/plans/debug/` 是为此单设的目录。
20. **`flaky`（失败重跑一次）还在。** `test/tools/run-tests.mjs:137`、`:315-326`、`:945`；计划里一处都没用。按设计删掉。
21. **种类不读的字段只是棘轮报告，不是装载错误。** `docs/test-plans.md:2324-2342`、`test/tools/check-plan-fields.mjs`、基线 `test/tools/plan-fields-baseline.json`。
22. **已知失败的"结束读数"不必填。** `docs/test-plans.md:1419-1424`：`known_fail_ends_when` 装载时不要求，`mark-without-end-trigger` 只是不许增长的计数；`known_fail_msg` 与它二选一（`:1445-1456`）。设计要求每个标记写出结束它的读数。
23. **种类目录之外还有 `test/plans/gpu/`。** `test/tools/plan-kinds.mjs:28` 只认四类，`gpu/` 是第五个顶层目录（`:116-120` 还让 `stress/` 镜像它）。设计里设备是宿主条件，GPU 计划按判什么归进 `feat/` 等。
24. **回归类几乎是空的。** `test/plans/regress/` 只有 `nested_loop_stale_read.plan.toml`；钉住修过缺陷的条目仍散在 `feat/`。
25. **默认后端写了两处。** `test/vars.toml:3`（`default_backend = "fvm"`）与 `std::run` 编进去的默认目标；没有检查核对二者（`test/tools/backends-default.test.mjs` 只核选择逻辑，不问二进制）。
26. **运行器不管模块缓存。** `test/tools/run-tests.mjs` 不传 `--no-cache`、不给临时缓存目录。缓存本身还没有（源码里没有 `__cmc__`，`--no-cache` 只是一个选项 `src/tools/camel-cli/config.cpp:883`），落地时一起做。
27. **没有整份语料的重复运行读数。** 运行器没有重复模式；红线 4、5 的比对散在个别用例里（如 `test/plans/feat/compile/*` 里的几处）。按不同回收频率重跑的副本只在 `--gc-stress` 计划里，不是对整份语料的确定性读数。

#### 性能

28. **性能有三套判法。** `scripts/perf-gate.mjs:5-23`（负载带内、绝对 CPU 中位数对 `test/perf-baseline.json`）；`scripts/perf-run.mjs:5-15`（比值）；计划里的 `cpu_budget_ms` 绝对预算由运行器判（`docs/test-plans.md:1244-1256`）。设计只留比值。比值闸门的基线表 `test/selection/perf-ratios.json` 不存在（目录里只有 `coverage-table.json`、`moved-entries.json`），两个阈值的实验没在测量机上做。
29. **同名计划分在两类。** `test/plans/feat/reduce_layout_counts.plan.toml` 与 `test/plans/perf/reduce_layout_counts.plan.toml` 并存（计数已回 `feat/`，`perf/` 那份待核是不是只剩时间）。小项。

#### 文档片段与设施

30. **设计文档的代码不检查。** `scripts/check-doc-snippets.mjs:155-157`：`docs/design/` 里没有 `func main` 的代码块一律当摘录。设计改为按读者页面检查（`release/` 各篇已经给片段写了标记）。
31. **测试设施在标准库与 `libcamel` 里。** `src/stdlib/std/selftest/`（`test::params`、`test::declared`，`test/README.md` 说它们必须登记在 libcamel 里）、`src/stdlib/test_support.cml:4-7`、`src/stdlib/tensor/passes/index_eval.h:4`；另见 `modules/_audit` 第 23 条（`dup_probe`、`sim`）。
32. **检查工具读 `.cml` 源文本。** `scripts/rule-proofs.mjs:6-7`；`test/tools/check-transforms-closure.mjs:7-9`（读 `transpose.cml`、`jvp.cml` 两个文件）。设计要求读编译好的声明（checking 第 1 节）。
33. **覆盖面的读出口缺。** `camel inspect --ops --support` 不存在（`src/tools/camel-cli/config.cpp:960` 只有 `--ops`）；求导库对引擎的覆盖对照在 `scripts/vjp-parity.mjs` 等脚本里，后端对算子的覆盖没有统一的清单差。
34. **往返语料的覆盖受 `std::cml` 限制。** `src/stdlib/std/cml/cml.cpp:4-11` 按名拒绝 `EACH`（注释还把推导式说成 `EACH`，与原则 3.6 不符，归 `graph-model/` 或 `backends/`），用 `map`、`filter` 的程序都落进"写不出"。不是本组的欠账，影响往返的读数。

### 二、旧文档里丢掉的

#### `docs/design/testing/README.cn.md`

- 三类加压力共四类、"判定里有时间的就是性能""整树不含性能""回归的说明写缺陷本身"、层与种类正交：保留（suite 第 5 节）。
- "构建机只跑判对错的、性能只在工作站量"：保留为"判对错的读数任何机器、判时间的只在安静的测量机"，去掉机器名与车道、负载的描述。
- 令牌池不为性能留位置：运维，不写。
- "论文里的每个时间数字出自工作站的测量线"：保留为"对外说的数只出自测量机"（suite 第 8 节），不点名哪篇稿件。
- 落地顺序（现在 / CC 截稿之后的迁移）：过程，不写；迁移没做完的记为差距第 24、28 条。
- 待定一"既验功能又是缺陷复现放哪"：定为"说明写的是缺陷就是回归"（原稿的暂定），写进 suite 第 5 节。
- 待定二"与 PyTorch、ONNX Runtime 的对照拆成功能与性能两条"：写成规则（suite 第 5 节）。

#### `docs/design/testing/stable-performance-metrics.cn.md`

- 确定性读数的来源表（`std::fvm stats=`、`std::profile gc_stats=1`、`GRAPH_STATS` 等的具体出口）：参考资料，不写；结论"计数是功能读数、与基线精确相等、基线按构建分、受调度影响的只在单线程后端上要求相等"保留（suite 2.2）。
- 共享容器上的实测表与读法（CPU 时间差 2.5 倍等）：证据，不写；结论"CPU 时间在共享机上同样不能当闸门"保留（suite 第 8 节）。
- 三层表（计数 / 比值 / 绝对时间）：保留；"用户态指令数作补充"一行：不进 0.3.0 设计（只是可选读数）。
- "计数测不到的"表：并行加速比的读法保留为 `repetition/` 的三个量；缓存命中、内存带宽、启动时间、GEMM 吞吐的读法：测量线的做法，不写。
- "需要工作站做的测量"三件、"对现有计划的影响"（48 条时间界、`gc_collections` 的 36 条）：过程，不写。
- 待定"提交检查的步数、遍的收敛轮数没有统一读出口"：不进 0.3.0 设计；若要，归 `pipeline/`（诊断出口）。
- 待定"并行后端的哪些计数可以断言相等要多核连跑 20 次再定"：保留为规则"受调度影响的计数只在单线程后端上要求相等，并行后端只断言上界或守恒式"，测定办法不写。
- PMU、`perf_event_paranoid`：运维，不写。

#### `docs/design/testing/ratio-gate-experiment.cn.md`

- 比值闸门的构成（固定原生基准、首尾各量一次、首尾差超限记不可比、无基线不判红、未跑与无读数单列）：保留（suite 第 8 节）。
- 基准程序的两种形态（计算型、扫 16 MB 访存型）、构建命令、`perf-run.mjs` 的命令行与退出码、基线表的 JSON 格式：实现细节，不写。
- 实验步骤、三种取法与三种基线、"阈值取实测离散的约三倍、不小于 1.2"：保留"约三倍、写进基线表"，步骤与下限不写。
- 开发机的参考读数：不写。

### 三、原则里的问题（只报，不改）

1. **9.11"检验的对象是模块导出的全部规则"漏了私有规则。** 模块自己的遍用到的私有规则同样改写用户程序，却不在"导出的"里。建议改为"模块声明的全部规则"。本组按"声明的"写（checking 第 1 节）。
2. **9.11 采样种子的"身份"与同节"实例的键"不一致。** 种子"由规则的身份（名字与类型元组）派生"；泛型实例化一条说实例的键是"规则 + 类型实参 + `with` 值"。带 `with` 参数的规则两种绑定会抽到同一条流。建议改为"由规则实例的键派生"。本组按键写（checking 2.3）。
3. **9.11"`nondeterministic` 的规则采样与'未检验（原因）'分开写"与"判决只有三种"读法有歧义。** `operators/` permissions 第 7 节写成像第四种判决。本组的读法：判决仍是 `sampled`，证据 `none`，原因写明，报告单列（checking 2.1）。建议原则写明这一读法。
4. **9.11 程序级事实的"开、关这个遍各跑一次，结果一致"没顾到 9.6 的精化。** 原程序出故障的输入上，开了遍的程序可以继续算下去；照字面"结果一致"会把合法的精化判成失败。建议改为"按 9.6 的保持含义比较"。
5. **红线 3"测试工具枚举 `rule`、`fact` 声明"与 10.4"差分测试保证两者结果一致"没有指名机制。** 第 1 节要求每条"必须"写明靠什么查、代价多大；10.5 只把 (1)(3)(5)(6) 合成 `camel check-module`。本组把规则、事实、`#impl` 与声明的核对并进同一个入口（checking 第 1 节）；原则若同意，可在红线 3 与 10.4 处写"由 `camel check-module` 检查"。
6. **D5 那句挪出之后，10.5 不再说何时跑 `check-module`。** 已写进 checking 第 1 节（仓库内每次合并都跑，第三方发布前自己跑）。只是提醒两边对得上。

### 四、相邻主题转来的项

- `graph-model/`：规范文档的字段写进 checking 第 9 节（内容清单）。`canon(P)` 的颜色细化算法、`PrintedGraph` 视图、`cml_roundtrip.py`、`std::cml` 的实施步骤 S0–S6、探针与扫描读数：实现与过程，不写；`cml_roundtrip.py` 的问题记为差距第 17 条。标签块的边界算不算内容：`graph-model/` 未定，本组只写"标签按声明与实参进规范文档"，没有替它定。
- `transforms/`：有限差分作第三方裁判写进 checking 第 5 节；标准规则集互相覆盖、库不少于引擎写进 checking 第 6 节；残差个数归确定性计数（suite 2.2）。有限差分的步长与误差界的具体数、三组嵌套组合的期望值、ADBench 的 GMM/BA/LSTM 验收：用例与验收项，不进设计。百万步耐久测试归压力类（suite 第 5 节"长时间训练的耐久"）。算子支持矩阵写成覆盖面检查，`inspect --ops --support` 不存在记为差距第 33 条。
- `arrays/`："小型逻辑计算不因新的内存管理变慢、张量程序的时间与峰值内存下降"：验收项，不进设计；做的时候按 suite 第 8 节的性能读数量。
- `modules/`：缓存的检验在 `modules/` cache 第 7 节；本组只接"运行器默认关缓存或用独立的临时目录""性能读数写明缓存状态"（suite 第 6、8 节）。
- `repetition/`、`evaluation/`、`operators/`、`types/`：各自表里的接口都已对上（README 第 4 节）。

### 五、本组自己定的取舍（请确认）

1. `camel check-module` 作一个模块全部测试时检查的唯一入口，规则、事实、`#impl` 与声明的核对都并进去（原则 10.5 只列了四项契约）。
2. 后端对照的参考按规则是 `std::nvm`，不按列表次序；`std::cpp` 也对 nvm。
3. `build` 不写时三种构建都有意义，取消"调试层"：调试构建上的读数与发布构建一样按目标与层选择。代价是调试构建上读一层要读全部条目；好处是"由构造成立"那一档提交检查能在整层上核对（`evaluation/` effect-facts 第 4 节）。
4. 删掉 `flaky`：时好时坏按缺陷处理，不重跑。
5. 设计文档按读者页面的规则检查片段（今天 `docs/design/` 一律当摘录）。
6. 性能只留比值闸门；`perf-gate.mjs` 的负载带判法与计划里的 `cpu_budget_ms` 绝对预算退掉。

## streams/

核对基于工作树 `Camel-fsh-dev`（提交 a7794af4b7）只读阅读代码，没有构建、没有运行；凡是只读代码推断、没有用例佐证的，标"未运行核实"。路径相对仓库根。

### 一、与实现的差距

已经实现、与文档一致的部分（不是欠账，列出来方便核对范围）：`T..` 的类型与后缀读法（`src/kernel/core/type/composite/stream.cpp`，`test/cases/parse/rulings/stream_type_marks.cml`）；流值即步进函数、`s()` 即拉取（`src/compile/src/gir/builder_call.cpp:2861-2870`）；`for x in s` 先判条件再拉（`src/compile/src/gir/builder_control.cpp:4052-4070` 起的 `buildStreamLoop`）；生成器（`src/compile/src/gct/builder_func.cpp:553` 起的 `visitGeneratorBody`，`YieldRequiresStreamHead` 在 571-579）；一次消费在建图后的检查与 `StreamConsumedTwice`/`StreamConsumedInLoop`/`StreamCaptured`（`src/compile/src/gir/builder_linearity.cpp`，`src/compile/src/gir/program.cpp:1530,1541`）；`StreamInContainer`；`tee` 用 `Ref` 写、`TeeHintNotPositive`、`STREAM_TEE` 报告（`src/stdlib/stream.cml:193-273`，`src/kernel/profile/profile.cpp:1352`）；`unfold`、`empty`、`from_array`、`iterate`、`map`、`filter`、`take`、`scan`、`chunks`、`zip`、`collect`（`src/stdlib/stream.cml`）；`Range` 的 `operator for` 交出流（`src/stdlib/prelude.cml:1265`）。

欠账：

1. **提交检查不核对一次消费**。原则 5.4 要"遍必须保持线性，提交检查核对"；今天只有建图后的 `settleStreamLinearity`（`src/compile/src/gir/program.cpp:1530`，`src/compile/src/gir/builder_linearity.cpp:124`），内核的提交路径里没有任何流的判定（`src/kernel/runtime` 下只有 `retype.cpp:137` 提到 `TypeCode::Stream`）。遍交出的图上流被读两次不会被拒。
2. **合并不排除流类型的节点**。`opt::cse` 的 `mergeable_operation`（`src/stdlib/opt.cml:82-84`）与 `std::cxx::cse` 的 `cseDraft`（`src/stdlib/std/cxx/opt/generic/generic.cpp:1910-1977`，判据 `isPureOper` 在 `src/stdlib/std/cxx/opt/generic/rewrite.cpp:86-94`）只看纯不纯、写没写，不看值类型；饱和与规则引擎里没有任何流的判定。今天的流值多半来自闭包与调用，平时碰不上；取元组成员（`p.1`，纯 `OPER`）交出流时会被合并成一个节点、两个消费者（未运行核实）。
3. **闭包捕获流的规则与原则不一致，且有漏洞**。实现只在闭包"读"它捕获的流时拒绝，只转交的不拒（`builder_linearity.cpp:305` 起的 `erase_if`；`test/plans/feat/compile/stream.plan.toml:862` 的 desc 写明"a closure that only hands a stream on is not refused"）；`readOnce`（`builder_linearity.cpp:49-62`）不追元组里的流，于是流的库靠"把流放进元组"绕过检查（`src/stdlib/stream.cml:66-79` 的 `advance`，注释直说 "a tuple can hold one"）。这也让一个能调用多次的普通闭包捕获装着流的元组、每次调用都拉一次（未运行核实）。文档按"闭包不能捕获流，本身就是流的步进函数除外"写（`streams.cn.md` 第 4 节），实现应改成按闭包自身的类型是否只消费一次来判，并去掉元组的绕法。
4. **流的消费者被量成"什么都碰"，流的变换链因此不纯**。经一个没写子句的函数值调用时，`readUnknownValue` 把它当成碰到全部资源类别与外部资源（`src/compile/src/gir/builder_resources.cpp:632-650`，入口 `reachOfCall` 在 1178-1205）。任何拿流作参数并拉取它的函数（`collect`、用户的 `total(s)`）都因此不是纯的，与别的效应按"全局"排序，挡住了重排与并行。原则 3.3 的"没写子句的函数类型对资源泛型、按实例化定、进特化键"没有落到流上；这本是 `evaluation/`、`types/` 的欠账，流是它最直接的受害者。
5. **`attempt` 不对流逐次隔离**。`isolatedResultType`（`src/stdlib/std/exec/fault_isolation.cpp:23-28`）与 `attemptFunctionType`（52-69）把结果包成 `(T..)!`，不是原则 3.9 的 `T!..`；拉取里的故障穿过边界。
6. **没有 `merge`**；`stream.cml` 的模块注释反而说按到达顺序合并"不在这里，属于拥有时钟的库"（`src/stdlib/stream.cml:20-21`），与原则 5.4、裁定日志 12-05 条相反。`each`、`find`、`race` 还不是关键字（`src/parse/include/camel/parse/syntax/token_kinds.def` 只有 `KwYield`:51、`KwSync`:55），`merge` 今天写不出来（另见第三部分第 3 条）。
7. **流的库缺件**：没有 `batch(s, k) => T[k]..`（只有 `chunks<k> => T[]..`，`src/stdlib/stream.cml:155-163`）、`drop`、`window`、流上的 `fold`/`foreach`。
8. **没有来源与去处**：`fs` 只有整文件读写与 `read_chunk`（`src/stdlib/fs.cml:26-43`），没有 `read_lines`/`read_chunks`/`write_lines`；`io` 没有标准输入的行流（`src/stdlib/io.cml:16-46`）。
9. **`std::prl` 不驻留执行流**：`src/stdlib/std/prl/taskflow.cpp` 里没有流的处理（"resident" 只出现在进程常驻内存的统计里，267-535）。这是 `repetition/scheduling.cn.md` 第 6 节的欠账，流的"两种调度结果相同"今天只有逐元素一种可比。
10. **`TeeHintNotPositive` 按库函数的名字查**：`builder_call.cpp:3042` 判 `baseGraphName(targetGraph->name()) == "stream::tee"`，是编译器里按名字的特例（目标架构 README 2.4 要取代的那一类）。应当有一个通用的"常量实参的前提"机制，或把这条检查挂在 `tee` 的声明上。
11. **`tee_note` 没有资源声明**：`src/stdlib/prelude.cml:1573-1580` 既不写 `pure` 也不写 `uses`，按原则 3.3 当作写"全局"资源，每次 `tee` 拉取都与一切效应排序。文档按只写、不被读的观察通道（`observed`，与 `debug::channel` 同类）写。
12. **生成器的状态装了全部局部变量**：`ssaSlots = true`（`src/compile/src/gct/builder_func.cpp:788-815`，800 行）让每个局部都进状态，原则 5.4 只要"活过某个 `yield` 的"。语义不受影响，状态偏大。另外生成器在 GCT 阶段（类型检查之前）降低，靠 `typeof` 占位、由 GIR 回填类型；目标架构核心抽象第 8 节要它在建图阶段降低一次。
13. **`unfold` 的 `step` 是普通参数**：`src/stdlib/stream.cml:31` 写 `unfold(state, step)`，按原则 11.4（`step` 是配置）应是 `state->unfold<step>`，文档按后者写。`scan` 的初值叫 `init`（`stream.cml:125`），`repetition/` 里数组的 `fold` 叫 `initial`；原则 4.4 要同名重载在含义相同的位置用同一个名字，文档统一写 `initial`。
14. **`StreamInContainer` 只查写出来的类型**：三处都在 GCT 的类型构造上（`src/compile/src/gct/builder_type.cpp:283,1222,1261`）。数组字面量里放流、泛型实例化出流的数组（`wrap::<T>(x: T) => T[]` 传流）有没有被拒，没看到对应检查（未运行核实）。
15. **融合没有证据**：没有专门把步进函数内联进消费者循环的遍；`for i in 0 .. n` 不造数组靠的是 `Range` 的 `operator for` 与 `buildStreamLoop`，不是融合。`opt::inline` 能不能把 `map<f>->filter<p>` 的两层步进闭包内联成一个循环，未运行核实。
16. **过时的注释与引用**（替换旧文档时要一起改）：`src/kernel/include/camel/core/type/composite/stream.h:16,19` 把开秩数组写成 `T[..]`（原则与测试是 `T[...]`）；`src/compile/src/gct/builder_func.cpp:531,1009`、`test/cases/compile/stream/yield_keyword.cml:4`、`test/cases/compile/stream/yield_statement.cml:8`、`test/plans/feat/compile/stream.plan.toml:553` 指向 `docs/design/io-concurrency-streams/plan.cn.md`；`docs/design/effects/plan.cn.md:200,404` 仍写"`Stream` 加 `#resource`、`next` 写 `uses s`"（已被推翻的句柄方案）；`docs/design/showcase/README.cn.md:41`、`docs/design/stdlib/README.cn.md:57`、`docs/design-principles.cn.md:927` 链到旧组。
17. **按块读文件的原语声明了 `panic`**：`fs::read_chunk`（`src/stdlib/fs.cml:43`）因负数偏移、大小是故障而写 `panic`，建在它上面的来源于是"可能出故障"，按原则 3.4 永远不是可自由安排的，`execution.cn.md` 第 3 节说的读文件预取落不了地。来源要有一个对合法参数不出故障的读块原语（或把参数检查挪到来源自己建流时）。
18. 下列文档写成设计、实现里没找到对应检查，未运行核实：流作 `with` 实参（`f<s>`）被拒；从同一元组两次取出同一个流成员被当成两次消费（`builder_linearity.cpp:46-48` 的注释只说取不同成员不算两次）。

### 二、旧文档里丢掉的

旧组 `docs/design/io-concurrency-streams/` 的 `README.cn.md` 与 `plan.cn.md`：

- README 第 1 节"目标与已有的基础"的三方向表（智能体、流式处理、大数据）：动机材料，新文档的"为什么"只留流本身。
- 第 2.1 节无序资源 `resource net unordered`：已是原则 3.3 的修饰词，归 `evaluation/`。
- 第 2.2 节 IOCP、io_uring、epoll 的 I/O 层：后端实现；"等待时执行别的就绪节点"归 `evaluation/concurrency.cn.md`，本组只引用。
- 第 2.3 节超时、2.4 节 `first_of` 与取消：已是原则 3.3、3.9，归 `evaluation/`、`repetition/`；本组只留"超时的拉取交出错误元素""`merge` 输掉的拉取按取消规则"。
- 第 2.5 节 `net`、`http` 模块（TCP/UDP、TLS、`Json` 正文）：标准库与领域库，归 0.4.0；本组只写"等待外界的来源照同一个形状"。
- 第 2.6 节智能体示例 D9：示例，不是设计。
- 第 3.1 节"`Stream<T>` 是句柄、`next(s)` 写 `uses s`"与第 6 节第 5 条：已被推翻；新文档第 2 节写了为什么不是句柄。
- 第 3.3 节"编译时融合成一个循环"：保留为"内联步进函数是普通优化"，不设专门的融合规则。
- 第 3.4 节"要定的"四件事：已由原则 5.4 与 `scheduling.cn.md` 第 6 节定下。
- 第 4 节表格与 Arrow C 数据接口：库，归 0.4.0。
- 第 5 节多机分布式运行时：长期方向，不属于 0.3.0。
- 第 6 节作者问题、第 7 节定稿闭环：已裁定，内容已进原则 3.3、5.4。
- 第 3.5 节生成器的驻留与预取条件：保留，进 `execution.cn.md` 第 1、3 节。
- `plan.cn.md` 全文是一份施工计划（探针、切片、验收、风险），大部分已落地；其中已被推翻的：`f..g` 组合（改为 `f <> g`）、`?..` 记号（已删）、`as T..` 两种读法（`as` 右边总是类型）、`range(start, end)`（改为 `a .. b` 与三参数 `range`）、`for` 走 `__iter__` 的新重载（改为展开成循环）、"流的驻留与 GPU 驻留共用一层执行器"（`scheduling.cn.md` 第 6 节按字节码段加有界队列另定）。没写进新文档、仍可能成立的：片 I 的 `map(map(s, f), g)` 融合规则——归 `optimizer/`（`repetition/` 的接口表已写数组上的这条）；4.3 节"`vmap` 与流是两件事"——留了一句在 `streams.cn.md` 第 8 节。

### 三、原则里的问题

1. **5.4 与 9.12 对不上**：5.4 说"遍必须保持线性，提交检查核对"，9.12 的提交六项检查里没有线性这一项。要么在 9.12 加一项（按碰过的区域查流值的出度），要么改 5.4 的说法。
2. **5.4"lambda 不能捕获流"写得过宽**：理由是"它可能被调用任意多次"，可流的变换本身就是一个握着上游流的步进闭包（`unfold` 交出的那个），它只被消费一次，不该被这条禁止；用 Camel 写流的库离不开它。今天的实现因此另立了"读才算"并开了元组的口子（第一部分第 3 条）。建议改成"能被调用多次的闭包不能捕获流；本身就是流的闭包可以"。
3. **`merge` 用 `race` 写，按现行规则写不出来**：（a）流不能作数组的元素，`race` 的迭代空间只有数组与范围，只能在体里按下标挑流；（b）`race` 的体是每轮一次的区域，在里面消费外面的流就是"在循环体里消费循环外定义的流"；（c）每轮输掉的拉取：不可取消的按 3.3 执行完、结果丢弃——元素丢了；可取消的被取消了，但那支流已经被这次拉取"消费"，下一轮不能再拉。三条都要裁定。候选：给 `race` 一种汇合方式，把输掉的轮的输入原样交回；或把来源的拉取拆成"等就绪"（可取消、不消费）与"取走"两步，只对前一步竞速；或让 `merge` 成为内核原语（与"库里的重复全部用 Camel 写"冲突）。文档只写了 `merge` 的契约与"用 `race` 写"，没写机制。
4. **`tee` 两侧的消费者之间有没有先后，原则没说**。按 3.5 用 `Ref` 写缓冲，两侧拉取都访问它，同一函数体里两个消费者按 3.3 按书写顺序排，`(sum(a), max(b))` 必然把整串留在缓冲里；5.4 的"执行器可以阻塞领先的一方"预设两侧能同时消费，在这种写法下永远用不上。文档按前一种（与实现一致）写了。若要两侧能并发，需要把缓冲声明成写可交换的资源，或把 `tee` 定为不经程序可见资源的原语，请裁定。另外 5.4 没说 `tee` 交出几支（"各个结果"），实现是两支。
5. **`T..` 的资源没有写法**：流的值是步进函数，按 3.3"没写子句的函数类型对资源泛型"它在签名里对资源泛型，这只能推出来，原则没写；也没有写法要求传进来的流是纯的（`f: (x: T) => U pure` 的对应物），或写出它握着哪个句柄（3.3"握着什么，类型就提到什么"对流无从落实）。
6. **`attempt` 作用于返回流的函数，`f` 在交出流之前出的故障怎样处理，3.9 没说**：只说"每一次拉取都在边界内"。文档没有替它选（候选：由第一次拉取交出这个错误，然后流结束）。
7. **2.1 的对应表里没有流**：`T..`、拉取、`for x in s`、`yield` 与生成器都没有一行，图上的形态散在 3.10 与 5.4。
8. **3.4 的"可自由安排"让训练的数据读取失去预取**：谓词要求"不读本程序里被写的资源"，训练程序写检查点（写 `fs`）就让所有读 `fs` 的拉取都不能预取，而 `transforms/training.cn.md:138` 写"由运行时预取"。要么把谓词细化到"同一资源上两次写之间"，要么让只读的数据集成为单独的资源；文档按现行谓词写了后果。
9. **5.4 的 `batch(s, k)` 与 11.4 的调用风格冲突**：11.4 说被处理的值之外都是 `with` 参数，可 `k` 要进类型只能是 `constas` 普通参数（5.4"值进入类型只经 constas 参数"）。凡是"配置进类型"的函数都会碰到。另外 `batch` 在流不满 `k` 的倍数时尾巴怎么办，原则没说（文档选了"不交出，要尾巴用 `chunks`"）。
10. **5.4"在循环体里消费循环外定义的流是错误"只说了循环**：`each`、`find`、`race` 的体同样每轮一次，应当同样适用，原则没写。
11. **5.4 只说流不能作数组、映射、集合的元素、元组可以**：结构体的字段能不能放流没说（文档没写）。
12. **13.3"流、事件、重叠执行是后端的实现"里的"流"指设备上的执行队列**，与 `T..` 同名，读者容易混；建议改称"设备的执行队列"。

### 四、文档里作的选择（原则未覆盖，请核）

- `batch(s, k)` 不交出不满 `k` 个的尾巴；滑动窗口 `window(s, k)`；流上的 `drop`、`fold`、`foreach`；`scan` 的初值统一叫 `initial`。
- 来源与去处的名字与形状：`fs::read_lines => string!..`、`fs::read_chunks<size, from> => Bytes!..`、`io::read_lines() => string..`、`fs::write_lines<path>`；打不开的文件在第一次拉取时交出一个错误元素再结束，读到一半出错同样交出错误元素再结束；来源的状态是值（路径加偏移），系统句柄是运行时的缓存。
- 续读的游标：循环状态里记消费的个数，续训时 `drop<k>`，能定位的来源收起点参数。
- `attempt` 对流：出故障的那次拉取交出错误后流结束（这是推论：故障的拉取没有剩下的流）。
- `tee` 的报告走 `observed` 一类的观察通道；两侧消费者按书写顺序（见第三部分第 4 条）。
- 流只作普通参数（由 2.1"`f<w>` 是捕获"与 5.4"闭包不能捕获流"推出）。
- 按时间的窗口与定时器归 `time` 模块，结果随时间变是效应、不是不确定。

### 五、与相邻主题文档的出入

- `repetition/scheduling.cn.md:77` 写"来源上的读取是效应……不预取来源"。按原则 3.3 读文件是读（依赖，不是效应），按 3.4 它可以是可自由安排的；本组 `execution.cn.md` 第 3 节按谓词逐类写了，请让两处一致。
- `transforms/training.cn.md:138` 的"由运行时预取"受第三部分第 8 条的限制。
- 其余接口（`evaluation/README.cn.md:53`、`repetition/README.cn.md:58`、`arrays/README.cn.md:64`、`operators/permissions.cn.md:117`）与本组一致。

## gpu/

核对基线：`Camel-fsh-dev` 工作树 `a7794af4b7`。路径相对仓库根。

### 一、与实现的差距

按设计文档的顺序。每条：文件:行号，差在哪。

**放置（placement）**

1. 放置标签的位置。`#gpu`/`#cpu` 的 `on` 含 `Module`（`src/kernel/core/tags.cpp:251`、`:263`；位置定义 `src/kernel/include/camel/core/tags.h:76`），设计是函数、块、命名空间块，模块不是位置（原则 6.2）。命名空间块上的标签在标签系统里整体没有实现（`tags.h` 没有命名空间位置，解析器与建图器没有传播），这是原则 6.2 的通用欠账，`#gpu` 只是其中一个用户。
2. 函数值调用的候选。tiles 用自己的 `ClosureTargets`（`src/stdlib/tiles/include/tiles/internal/closure_targets.h:28`，`src/stdlib/tiles/src/placement.cpp:457-512`）推候选；设计是读程序级事实、调用共用的去函数化（原则 9.1、9.11 与 12-05 两条裁定）。
3. 导数图的放置。设计是变换产出的节点带被替换节点的放置事实；`transforms/` skeleton 第 3 节只写了"带数值许可"，库版求导（12-05 裁定后的 `reinterp`/`split`/`transpose`）是否带放置事实没有规定，也没有用例。今天靠 `calleeGraphOf` 把持有函数常量的调用算进作用域（`src/stdlib/tiles/src/placement.cpp`，`placement.h:87-90`）兜住"从作用域里调用"这一种。
4. 编译结果随有没有设备而变。窄浮点（bf16/f16）的拒绝只在 `deviceInUse()` 时给（`src/stdlib/tiles/src/graph_regions.cpp:261-275`），没有卡时节点留在段外由主机算；设计是同一支持面、有没有卡编译结果一样（原则 13.3）。
5. 缺前置遍的措辞。`GpuScopeMacroNotExpanded` 的消息是"no pass has expanded … put the pass '{2}' before this one"（`src/kernel/core/error/diagnostics/messages/runtime.cpp:404`）：遍不知道哪些遍跑过（原则 9.1，12-05 裁定）；应点名图里未展开的宏算子，提示 `std::macro` 能消掉它。
6. `camel devices` 不存在（`src/tools/camel-cli` 里没有这个子命令）；它是 `pipeline/` 初稿提出的，本组只引用。

**设备上的值（values）**

7. 搬运与段的调用是效应。`upload`/`download` 声明 `uses var driver`（`src/stdlib/tiles/signatures/tiles.cml:32`、`:38`）；`tiles:retain_block`、`tiles:exec_block`、`tiles:download_block` 登记为 `.pure = false`（`src/stdlib/tiles/src/module.cpp:1047-1051`），资源表里都是 `externalEffect = true` 且读改写 `tiles:driver`（`module.cpp:1109-1135`）。设计：纯（原则 13.3 第三条）。后果：今天没人用的搬运不会被删、相同的段调用不能合并。
8. `tiles::compile` 有效应且改写类型。声明 `uses var driver`（`src/stdlib/tiles.cml:85`）；改写之后 `settleDeclarations` 把 `driver` 写进被编函数的类型（`src/stdlib/tiles/src/region_outline.cpp:1452`，调用在 `src/stdlib/tiles/src/region_pass.cpp:169`）。设计：重写遍没有效应（原则 9.1），被编函数的类型不变。
9. `Device<T>` 是另一种值。`Device<…>` 的叶子是 `ForeignResourceObject` 句柄（`src/stdlib/tiles/src/tree_transfer.cpp:97-108`）；`DeviceType::assignableFrom` 只接受另一个 `Device`（`src/stdlib/tiles/src/device.cpp:63-66`），普通值进不了 `Device<T>` 的形参。与此同时 `tiles:exec_block` 一路已经交回"数据块在显存里的普通数组"（`src/stdlib/tiles/src/resident_block.cpp:233`，`module.cpp:393`），两套表示并存。设计：一种表示，`T` 与 `Device<T>` 在叶子位置互相可赋值，遍插搬运。
10. `Device<T>` 的按字段分配写在 C++（`device.cpp:85-107` 的 `distributeDevice`/`cloneWithParams`）。设计：`tiles` 的类型函数，按字段那部分用 Camel 写（`types/` structure 第 4 节、原则 5.6）。
11. 主机读设备上的块是故障。`HostArrayAccess`（`src/kernel/core/rtdata/array.cpp:66-90`，消息"Download the array to the CPU before using its elements"）。设计：运行时下载、计一次同步（放置不可观察）。
12. DLPack 只收发主机数组：导出（`src/kernel/core/array/dlpack.cpp:167-168`）与导入（`:261-262`）都拒绝非 CPU 设备。设计：带设备字段零拷贝（原则 10.5）。
13. 异步只在一处。`executeRegionResident` 在段可能出故障时整段等完（`src/stdlib/tiles/src/cuda.cpp:1066`），只有 `exec_block` 一路不等；`run_preferred_resident`、`upload`、`download` 同步。设计：所有段提交即交回，可能出故障的段只让它的同步后继等。
14. 显存池上限固定：`PoolPolicy device{64 MiB, 32}`（`src/stdlib/tiles/include/tiles/internal/cuda_backend.h:141`）。设计：随工作集高水位。
15. 驻留报告写到标准输出且无条件：`TILES_PLACEMENT`、`TILES_RESIDENCY`（`region_pass.cpp:118`、`:124`），用例从 stdout 读（`test/plans/feat/modules/tiles.plan.toml:973`）。设计：`report=true` 时写到标准错误（原则 3.9）。
16. `synchronize()`（`src/stdlib/tiles.cml:59-63`）：设计里没有它（异步不进语义，计时由 `time::timed` 等设备完成）。建议删。

**`tiles::compile`（compile）**

17. 段的调用是回调算子。段换成 `tiles:exec_block`（`callsGraphs`），主机一侧经 `execute::invokeFunction` 回调正在运行的后端执行段图（`module.cpp:556`），作用域本身也被包成"一组 exec 调用的外壳"再回调。设计：段是对段图的普通 `CALL`，设备程序是段图上的目标事实、由执行计划链接；没有算子回调后端（原则 3.6）。这是本组除第 18 条外最大的结构欠账，牵动执行计划（`graph-model/`、`backends/`）。
18. 私有中间表示。`Program`（`src/stdlib/tiles/include/tiles/program.h:109`，节点的算子是字符串 `std::string op`，`:47`）与 `kernel_ir`（`include/tiles/internal/kernel_ir.h`），从段到 CUDA 源不是图到图；物理操作不是带语义声明的算子，没有 CPU 参考实现。设计：原则 13.2 的逐级图改写。
19. 设备实现按名字登记在 tiles 自己的表里：`compiler.cpp` 的 `add("tensor:…")`（`src/stdlib/tiles/src/compiler.cpp:96-133`）。设计：按算子编号挂在记录上（原则 9.10、架构 2.4）。
20. Adam 按名字拆：`decomposeAdam`（`region_pass.cpp:140`，名字在 `src/stdlib/tiles/src/adam_decomposition.cpp:35-38`）。设计：没有设备实现的 `#impl` 函数展开函数体，不按名字特殊处理。
21. 不碰未标记程序这条没守住：`foldTypedOperators` 对整个程序无条件运行（`region_pass.cpp:138`），`specializePlacementCalls`、`decomposeAdam` 同样在改写前对整个程序调用（`:139-140`）。设计：只在作用域里做（原则 13.3）。
22. 命名维度不编符号代码：每份设备程序是具体维度（`src/stdlib/tiles/README.md:38-39`）。设计：`n` 作内核参数编一次。
23. 编译单位是段不是作用域：模板挂在每个抽出的段图上（`include/tiles/internal/compiled_scope.h` 的 `compileRegionTemplate`）。设计：一个作用域一份产物。
24. 没有跨次运行的编译缓存：键明写"Process-local … not a persistent semantic fingerprint"（`src/stdlib/tiles/src/codegen_cache.cpp:169`）。
25. `EACH` 在设备上没有降低：只在放置查询里认它的区域（`placement.cpp:93-95`），分段与编译不处理。设计见 `repetition/` scheduling 第 1 节。
26. 归约除 `max` 外按输出串行、f64 累加（`src/stdlib/tiles/README.md:397-398`），没用默认授予的 `reassociate` 做树形归约；性能欠账，不影响正确。
27. 没有 `tiles::cost`（原则 9.11），也不在作用域里拒绝多种写法的值。
28. 观察工具的签名由 C++ 算：`signatures/tiles.cml` 七条（文件头 `:4-17`）。设计：泛型声明（架构核心抽象第 17 节的验收清单）。`regions` 读函数的图却不声明只读资源 `graph`（`module.cpp:1076`，原则 9.12）。
29. 测试遍在模块里：`tiles::test_outline_*`（`src/stdlib/tiles/src/region_test_pass.cpp:619-651`）、`test_outline_compiled`（`src/stdlib/tiles.cml:103-105`）。架构第 8 节：测试遍移出 `src`。

**调度与块级内核（kernels）**

30. `#kernel`、`Tile`、`tiles<…>`/`untile` 未实现（标签表里没有 `kernel`，全树没有 `Tile<`）；`src/stdlib/tiles/notes/block-kernel-proposal.md` 仍是讨论稿。
31. 调度文件、`schedule` 参数、调优记录未实现（`tiles.cml:83` 只有 `constant_budget`、`safe_fp`、`report_calls`；README `:587`、`:603` 写明是启发式、不是调优器）。

**已核对、与设计一致**（便于取舍时不必再查）：放置查询的四步顺序（`include/tiles/internal/placement.h:4-9`）；作用域覆盖被调函数并对两种放置各出一份（`placement.cpp:457-512`、`:453`）；一个作用域一条拒绝诊断列全（`region_outline.cpp:706` 起）；段不跨控制区域、调用写在成员所在区域（`include/tiles/internal/regions.h` 的 `RegionNode::control`）；作用域里的主机效应执行并接回顺序；`--devices` 的三种写法、启动校验、落到主机警告一次（`src/stdlib/std/exec/include/camel/execute/devices.h:13-29`、`module.cpp:117-123`、`:695`）；标签没有读者的警告（`src/kernel/execute/pass.cpp:2959`）；驻留结论（`include/tiles/internal/residency.h`）；设备块作为普通数组的写入者已经有（`resident_block.cpp:152-178` 的 `adoptExternal(…, placement)`）；NVRTC 精度选项固定并进缓存键（README `:149-151`）；`reassociate` 下用库矩阵乘、`#strict`/`safe_fp` 用规范 FMA 链（`compiler.cpp:189-197`）；池的分级与 OOM 回收重试一次。

### 二、旧文档里丢掉的

`gpu/README.cn.md`
- 第 1 节现状表、外部性能报告的读数（过程与现状）。
- 第 5 节"性能所需的能力"清单（支持面、融合、多张量优化器、CPU 路径提速）：是工作清单，不是设计；其中"融合""优化器"由 compile 第 5 节（用 Camel 定义的函数按函数体编）吸收。
- 第 6 节第 3 条"`@gpu`、`run`、`run_device` 删除"：已完成，新文档不提；"`run_preferred_resident` 保留为内部入口"不写——段的调用是普通 `CALL`，不再有这个入口。
- 第 7 节 G0–G7 实施顺序；第 5 节第 7 条多卡 `#shard` + NCCL（已移到 0.4.0）。
- 验收基准（与 PyTorch 对照的三个程序）：归 `testing/` 或评估，不是设计。

`gpu/plan.cn.md`
- S1–S10、G1-1…G3-4 的施工步骤、文件清单、门禁、验收脚本与命令、风险、"上一版在途"的合并顺序、读数与归因方法的段落。
- 第 10 节五问：都已由原则回答（主机效应不拒绝、`--devices cpu` 同支持面、空作用域不警告、`Device<T>` 保留为断言、模块位置改为命名空间块），新文档直接写答案。
- `autodiff::expand` 新遍（已撤回，`std::macro` 展开）。
- 实现细节：`NodeTagSpec.attrKey`、`tiles.placement` 键名、`GpuRequired`/`Gpu` 两种设备答案、`tiles.compiled_region`→`compiled_scope`、`DeviceCompletion`/`Submission` 等类型名、`std::profile` 的字段名。
- "公共 `upload`/`download`/`run_device` 保持同步"：被"搬运是纯的、异步不进语义"取代。
- "不把同一值多种写法提升为图上的写法等价"：结论保留（values 第 1 节"两种存放而不是两种值"），理由段落不写。
- 第 6.5 节支持面缺口表、"每个算子都在 GPU 上"的读数口径：前者是工作清单，后者以一句"用读数测"留在 values 第 8 节。

`gpu/plan-modules.cn.md`：全部是施工顺序、主机状态、归属与测量纪律。M0（字面量取另一操作数的元素类型）属于原则 5.1，归 `types/`、`operators/`。

`gpu/placement.cn.md`：C++ 查询签名；三个"S2 留给 S3 的决定"中，"全节点盖章、事实跟着节点走"保留（placement 第 2 节），"`#gpu`/`#cpu` 是核心标签"保留，"普通 `std::gir` 打印区域事实一行、不画簇"归 `graph-model/` 与工具，不写。

`gpu/perf-report-2026-10-21.md`：外部报告，过程材料。

`tiles-route/README.cn.md`
- 第 1 节现状、第 7 节 T1–T6、第 10、11 节评审事项（已吸收的结论：逐位测试取代容差、只读核心接口、清单由声明生成、`#gpu` 标签、插入的搬运是纯的、没有原生实现的算子降低定义图、故障读核心声明、许可的统一判定、遍名用 `tiles::` 前缀）。
- **第 4 节"结构化内核表示（Tiles 私有）"被原则 13.2 推翻**：新文档写逐级图改写。
- 第 5 节的数值细则里"默认不重排""`unordered_reduce` 授予重排""`@numeric(...)`"：被原则 7.3 的默认放宽与标签写法取代。
- 第 3.3 节 `:tiles/exec` 作为带 `callsGraphs` 的算子：改为普通 `CALL` 加执行计划链接（见下第四部分第 2 条）。
- 第 3.6 节 `run_preferred_resident` 作为交互入口：不写。
- 第 6.2 节例子里的 `Tensor<f32, const [constas n, 1024]>`、`TileRow`/`TileCol`、`a->block<k, BK>`：旧写法，改写成 `f32[n, 1024]`；矩阵乘的块级例子没有给出，只在文字里说跨块循环写成 `loop`。
- 第 6.3 节 Triton 式写法"以后作为低层逃生口"：新文档写"不提供"，不留"以后"。
- 第 9 节"最不放心"：两级缓存（符号形状一份 + 常见形状特化几份）没写进设计；需要时可以作为 compile 第 4 节的补充。
- 第 11.1 节参数树视图的迁移清单（实现）。
- 第 11 节第 8 条"遍参数是否也要有 `device`"：不设，卡只在 `--devices`（原则 13.4）。

`tiles-targets/README.md`
- "`#gpu` 之外不可用的 GPU 或不支持的计算可以在执行前选原 CPU 图"：原则 13.3 让 `tiles::compile` 不碰作用域之外，这条不再需要。
- 目标描述与能力报告：保留并简化（compile 第 8 节）。
- `DeviceStorage` 类型化、`retainHostValue`、x64 SSE 加法的细节（4096 条通道、选择条件、`TILES_HOST_KERNEL` 读数）、`outlineRegions` 的分工、`test_outline_*` 各条路径：实现细节，只留"主机目标对一部分段有编好的内核"。
- "不在主机上重放已经执行的段"：保留（values 第 6 节）。

`indexed-computation/README.md`
- 三种表示：计算图保留（就是 Camel 的图与记录上的下标语义）；**调度图**（带修订号句柄、可检验义务的调度程序）不写——0.3.0 的调度是遍参数、调度文件、Camel 写的变换与块级内核；**资源图**（能力、原子、屏障、持久队列、协作执行、跨设备集合通信）不写——不规则写入只经带律的散射，原子只在 `nondeterministic` 下。
- 模块定义的 `Domain`/`IndexMap`/`Predicate`/`SegmentDomain` 值，与 `tabulate`/`reindex`/`construct`/`contract`/`scatter_reduce`/`random_at` 一族算子：不设。它们由 `each`、库函数、`take`/散射、带键随机数表达，下标语义是记录上的事实（`operators/` properties 第 5 节）。
- 数值策略 `source`/`reproducible`/`relaxed`：被原则第 7 节的许可取代。
- 多输出 `construct` 的装配模式、按通道谓词的惰性子图：不写。
- MLIR/Triton 作下游基础设施：不写；原则 13.2 只在最后一步打印目标代码。
- 第 8 节的映射例子（注意力、embedding、直方图、紧缩）与第 12 节分阶段交付门槛：例子与过程。
- 已被推翻的前提："每张图的容量上限仍在"（原则 2.4：没有上限）；"运行时的节点枚举还没有 `LOOP`"（过时）；"`sync` 与 `wait` 保持原义"（`wait` 已不存在）；"求导不穿过有效梯度路径上的 `var`"（原则 3.5 末条：`var` 化成 SSA，照常求导）。
- 保留下来的：三种映射分开、掩码只管存储访问、尾部是"贡献不存在"、归约的次序与分组受律与许可约束、散射不等于原子、计数器式随机数、不投机会故障的计算、规模是域加体（indexed 第 2–7 节）。

### 三、原则里的问题

1. **13.3 内部不一致**：第一条"搬运是普通的有效应的操作"，第三条"`tiles::compile` 的上传、区域执行、下载是纯计算，设备内存是不可观察的分配"。10.5"值没有可观察的身份、内存管理不进语义"支持后者。本稿取"纯"（values 第 3 节）。`arrays/` memory 第 5.4 节照抄了第一条，需随之改。建议把 13.3 第一条改成"搬运是值上的恒等（纯），可以在代码中显式写，可以由变换插入，也可以由遍自动完成"。
2. **13.3 的 `Device<T>` 缺两件事**：普通值与 `Device<T>` 的可赋值方向，`Device` 叶子是否进实例的键。本稿定：叶子位置上互相可赋值（不穿透数组、映射的元素类型，与 5.8 一致），进实例的键（values 第 2 节）。需要审定。
3. **13.4 与 0.4.0 的边界**："用哪张卡、几张卡是运行时配置""需要时允许在源码里写具体设备（流水线并行的分段、为性能固定到某张卡）"、7.6 的"多卡数据并行中跨卡的梯度求和"，而 `#shard` 已移到 0.4.0（12-05 裁定）。本稿按"一次运行的设备计算落在列表的第一张卡"写，没有设计源码点名设备。若 0.3.0 要交付，建议写法 `#gpu(k)`，`k` 是 `--devices` 列表里的位置（不是物理序号），运行时配置因此能重排或替换。`transforms/` README 与 training 第 8 节写了"多卡梯度按固定顺序求和"指向 `gpu/`，本稿没有接住。
4. **7.5 的例子是已删的入口**："后端的入口（如 `tiles::run`）不接受许可"——`tiles::run` 已删除；`operators/` permissions 第 3 节同句。建议改成"段的调用不接受许可"。
5. **9.11 的"CPU、GPU、tiles 各给自己的"**：tiles 就是 GPU（及主机）目标的库，与"GPU"并列读来像两个目标。建议写"各目标库（如 `tiles`）给自己的"。
6. **13.3"`--devices cpu` 用同一支持面编译"与 9.10"按算子编号登记各目标的实现"的关系没写**：支持面本来随目标变。本稿的读法：`#gpu` 作用域的支持面按设备目标定，编译时不看机器上有没有卡，主机执行同一段图（placement 第 5 节）。需要确认。
7. **13.1 的 `Tile<T, [形状]>` 没说是独立类型还是数组别名**：本稿取 `tiles` 的命名类型（数组加有效长度），理由是尾块的有效长度要随值走，且 5.4 让库类型以命名类型建在核心数组上（kernels 第 3 节）。`src/stdlib/tiles/notes/block-kernel-proposal.md` 把它列为未决。需要审定。
8. **标签随变换的传递**：原则 7.5 只规定数值许可随节点保留，9.4 允许库的标签被读完即去；放置事实在变换产出的节点上是否保留没有规定。本稿要求 `transforms/` 的变换带上被替换节点的放置事实（placement 第 3 节），否则"对 `#gpu` 函数求导、在主机上调用导数函数"时反向会落回主机。建议在 7.5 或 9.4 补一句"变换产出的节点带被替换节点的标签集合"，数值许可是其中一项。
9. **13.2 与 9.6 的关系**：9.6 说新算子要有语义声明与定义图才可出现，13.2 说物理算子带语义声明、"能给出时"带 CPU 参考实现。本稿把降低的各级放在段图的目标事实里，程序的图上不出现物理算子，所以 9.6 不受影响；若以后允许物理算子出现在程序的图上（例如 `edit` 写出块级的图），需要定物理算子要不要定义图。

### 四、与相邻主题初稿的出入

1. `arrays/` memory 第 5.4 节"搬运是普通的有效应的操作"：与本稿 values 第 3 节相反（见第三部分第 1 条）。
2. `backends/`（初稿）第 6 节写"`tiles::compile` 把作用域里的计算换成上传、执行编好内核的区域、下载……改写出来的是普通的算子：它执行的是遍编好的代码，不回调正在运行的后端"。本稿把段写成**对段图的普通调用**，设备程序是段图上的目标事实，由执行计划链接（compile 第 3 节）。理由：段必须能在没有卡时由主机执行同一张图（原则 13.3），算子形态要么回调后端（违反 3.6），要么 tiles 为每段另编一份主机代码；普通调用两者都不需要，也与 `#impl`"函数体是语义、编好的代码是实现"同形。若采纳，`#jit`（backends 第 6 节）宜按同一条规则写（"规则统一"）；若不采纳，需要说清没有卡时段由谁执行。
3. `pipeline/`（初稿）引用的 `camel devices` 没有实现（第一部分第 6 条）。
4. `transforms/` skeleton 第 3 节"规则产出的节点带被替换节点上的数值许可"：需扩到放置事实（第三部分第 8 条）。
