# graph-model 组的核对记录（给决策者，不进仓库）

基于 `Camel-fsh-dev` 9dd1bb473（只读）。行号是这一版的。

## 一、与实现的差距（实现欠账）

按"离原则多远"排，前面的是原则或本组的核心设计没有做到，后面的是存法上的偏差。

### 1. 程序层与图编号仍在（原则 2.3；model 第 1、2 节，storage 第 3、4 节）

1. 函数值是 `{Program*, GraphId, 闭包}`：`src/kernel/include/camel/core/rtdata/func.h:111-113`；取图经 `program_->graph(graphId_)`：`src/kernel/core/rtdata/func.cpp:10`。设计是"图 + 捕获 + 环境表"，没有环境表。
2. `Program` 作为可变槽：`Context::installRuntimeProgram`/`installRuntimeProgramIfCurrent`/`currentRuntimeProgram`（`src/kernel/include/camel/core/context/context.h:359-364`）、`Program::adoptMissing`（`src/kernel/include/camel/runtime/program.h:307`）、`retargetFunctions`（同文件 436）、`GCGraphManager::adoptRoot`/`replaceRootIfCurrent`（`src/kernel/include/camel/runtime/graph.h:1446-1452`）。设计里会话之间没有冲突、不需要比较并交换（storage 第 4 节）。
3. `GraphId`（`src/kernel/include/camel/runtime/graph_id.h:22-44`）仍是图的身份：本树 `git grep` 计 117 个文件、832 处；`Program` 在 74 个内核文件。
4. 没有按名字的引用：`CalleeRef` 的注释写明两种表示都只答"按值"（`src/kernel/graph/graph_view.h:284-330`）；冻结图的引用表存的是 `GraphId`（`graph.h:1275-1277`）。
5. 执行计划按图版本缓存（`src/kernel/include/camel/runtime/exec_plan.h:4-19`），不是按"图 + 用到的绑定"；事实的戳按 `GraphId` 加整个闭包的修订号（`src/kernel/include/camel/runtime/facts.h:38-50`），不是按依赖记录与环境表项。
6. 图的回收以 `Program` 为根（`GCGraphManager`，`graph.h:1436` 起），不是以函数值、会话、正在执行的调用为根。

这一组就是 `internal/work/release-0-3-0/item.toml` 里"函数值不再绑定 Program"那一行加"语义层那一半冻结前删"那一行。

### 2. 图上存了来历与能推出的东西（原则 2.3；model 第 3、7 节）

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

### 3. `GATE` 与区域出口（原则 3.1、2.2；model 第 5.2、5.3 节）

1. 区域出口的写是 `GATE` 的**普通数据输入**，不是同步边：端口组 `RegionWrites` 在普通角色里（`src/kernel/graph/node_kind_table.h:180-183`）；建图处注释写明"exit receives the writes as normal inputs"，理由是草稿的 `setSyncInputs` 拒绝一个节点有两个同步前驱（`src/compile/src/gir/builder_diagnostics.cpp:375-395`；`src/kernel/runtime/draft.cpp:2248`）。设计是 `GATE` 恰有一个数据输入、写都是同步前驱。原则本身两处写法不一，见第三部分第 1 条。
2. `BIND` 有上下文输入（`src/kernel/include/camel/runtime/node_kind.h:50-53`），节点种类表却说它"没有输入、没有端口组"（`node_kind_table.h:145、184-187`）：按组名取 `BIND` 的输入得到空。
3. `LOOP` 的轮次端口作为 `LOOP` 的一个上下文输入挂上（`node_kind_table.h:175`；`src/compile/src/gir/builder_control.cpp:2463`），即所属节点"读"自己区域的一个非结果端口，与"所属节点只读区域的结果"（model 5.4）不合。设计里轮次是区域的形参，由所属节点供给。
4. `node_kind.h:62-86`、`src/kernel/include/camel/runtime/loop.h:13` 的注释仍说 `LOOP`/`EACH` 有 `Ctrl` 输入；`EACH` 的注释还说"体里写共享资源会被提交拒绝"，与 12-05 的 `each` 裁定不符。冻结图里已没有 `Ctrl`（`draft.h:61-77` 只有三种边），是注释没跟上。

### 4. 没有回调函数值的算子（原则 2.2；model 第 4.1 节）

`attempt` 的带标记调用是一个会调用实参里函数值的 `OPER`（`:mark/isolate`，`src/stdlib/std/exec/include/camel/execute/fault_isolation.h:36-46`；`src/stdlib/std/builtin/executors/builtin_semantics.cpp:184`）。另有几个 `callsGraphs` 算子：`time:timed`（`src/stdlib/time/module.cpp:76`）、`builtin.cpp:854`、tiles 的四个（`src/stdlib/tiles/src/module.cpp:1042-1089`）。设计里调用函数值一律是 `CALL`/`FUNC`，`attempt` 的边界是调用节点上的隔离标记。这一条依赖原则 2.2 的读法（第三部分第 4 条），请先定读法。

### 5. 存储与版本（storage 第 2、3、5 节）

1. 编辑会话是整张解码，不是"基版本 + 覆盖层"：`GraphDraft` 每节点一个头、六张邻接表（`draft.h:4-23`），`GraphDraft::decode`（`draft.h:432`）。
2. 写法附加表是"节点对的等价日志"，每种写法都是完整节点（`graph.h:268-277`；`src/kernel/include/camel/runtime/writings.h:7-10`），不是紧凑条目。
3. 单个节点的输入不超过 65535 个：组的分界是 16 位偏移（`graph.h:311-315`），超出时报错（`src/kernel/runtime/graph.cpp:1292-1297`）。原则 2.4 没有容量上限。
4. 节点编号不复用、墓碑在（`node_kind.h:87-91`），但没有"整理 + 新旧编号对照表"。
5. 没有"调用者"索引（谁按名字引用了某个名字）。
6. `GCGraph::onMoved` 的注释说"回收可能把图在代之间移动"（`graph.h:1217-1225`、`graph.cpp:2733`），而图分配在不移动的图空间（`graph.cpp:2513`）。请核实图对象到底会不会移动；会移动就违反原则 10.5。

### 6. 区域（model 第 6 节）

1. `atomic` 块是"只作记录、执行看不见"的区域（`src/kernel/include/camel/runtime/atomic_region.h:7-10`），按记录区域的规矩遍可以把它消掉；而它的锁集合是语义（原则 3.3）。设计里它不能被消掉。
2. 内联来源区域只记被内联函数的 `GraphId`、名字与调用处（`graph.h:574-583`），不记它的声明标签；原则 9.4 的"标签没有生效，因为函数已在本遍之前被内联"在诊断登记表里找不到。

### 7. 模块顶层与捕获（model 第 2.3、2.4 节）

1. 捕获端口绑定到"来源节点"（顶层值就是 root 上的节点），名字只用于显示（`src/compile/src/gir/captures.cpp:4-14、22-34`），不是"模块 + 名字"。
2. 全程序一个建图器、一张 `__root__`（`src/compile/src/gir/program.cpp:4-23`；module-cache README"编译单位"一节自己也这样记），不是各单位一段顶层段再拼接。属 `modules/` 的施工，这里只记接口没到位。

### 8. Camel 一侧（model 第 10 节）

`graph::tags(n)` 交出拼好的文本（`src/stdlib/graph.cml:344-347`）。设计里标签是值。

### 9. 往返（model 第 11 节）

`std::cml` 按名拒绝 `EACH`（`src/stdlib/std/cml/cml.cpp:4-11`）。原则 2.5 允许写不出就报，但 `map`/`filter` 现在都是 `EACH`，多数程序因此写不出。不是图模型的欠账，记在这里供 `testing/` 与 `backends/` 参考。

## 二、旧文档里丢掉的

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

## 三、原则里的问题

1. **3.1 里 `GATE` 的写法前后不一。**"效应不静默消失"一条写"第一个输入是区域交出的值，其余输入是区域里……写的节点"，读起来是数据输入；同节"同步边"一条写区域出口 `GATE` 与区域欠下的写之间是同步边；2.2 与 3.4 的 `GATE` 是"一个数据端口、同步前驱"。实现取了前一种。本组按后一种写（model 5.2、5.3），请在原则里改成一种说法。
2. **9.1"整个程序就是它的根函数 `main`"与顶层值。** 有顶层值时，根函数是顶层图（各单位顶层段 + 对 `main` 的调用），不是 `main` 本身；否则 `std::nop` 之前就要求出顶层值。本组写成 model 2.4 的样子；建议 9.1 改为"根函数（没有顶层值时就是 `main`）"，2.3"程序就是 `main` 这个函数值"同。
3. **10.3"编号在单位内有效，装载时换成全程序编号"** 与 2.3"图没有另设的编号身份"相抵：对图，装载后没有全程序编号，按名字或按值引用。建议改为"类型、符号、算子的编号换成进程内的编号"。
4. **2.2"没有回调子图的算子"的范围。** 这句挨着"重复只经 `LOOP`、`EACH` 与递归"，读成"只限重复"还是"一切调用函数值都是调用节点"，结论不同：实现有 `:mark/isolate`、`time:timed` 等调用函数值的算子。本组按后一种读（model 4.1），并把 `attempt` 的边界写成调用节点上的隔离标记。请定读法；若取前一种，model 4.1 与第一部分第 4 条要改。
5. **2.1、3.6 的 `EACH`"三样"漏了条件区域。** `each for x in xs if c do e` 与 `find … if p(x)` 的条件在实现里是 `EACH` 拥有的第二个区域；原则只列迭代空间、体区域、汇合方式。建议加"写了 `if` 时另有条件区域"。
6. **`atomic` 块能不能被遍消掉，原则没说。** 2.1 说它是"带着要锁的资源集合的区域"，没有所属节点；而"没有所属节点的区域只是记录、遍可以溶解"是旧设计稿的规矩，实现照此办。本组定为不能消掉（model 第 6 节）。
7. **9.4"内联器把被内联函数的身份……记在节点的内联来源上"**：图没有编号身份，这里能记的是名字（拼写）与声明标签（内容）。建议把"身份"改成"名字与声明标签"。
8. **2.1 对应表"泛型函数作为值：一个元组，每个成员是一个具体实例的函数值"** 与 5.5"泛型函数值……在应用处实例化，由应用处所在的单位产出实例；接收泛型函数值的函数隐式地对模板泛型"不像同一个模型：前者在值里枚举实例，后者把实例推迟到应用处、按调用方特化接收者。请核对两处说的是不是一回事。

## 四、本组替尚未写定的事项定下的（请审）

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
