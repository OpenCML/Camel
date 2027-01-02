# 图存储与提交

这一篇回答：图在内核里怎样存、怎样读、怎样改、怎样成为新版本、怎样被回收，提交时查什么，改写后怎样追溯值。读者是改节点种类或端口组、加读图谓词、写会改图的遍、加提交检查的人。语言层规定见 [../graph-model/model.cn.md](../design/graph-model/model.cn.md)、[../graph-model/storage.cn.md](../design/graph-model/storage.cn.md)。

## 1. 职责

图是唯一的程序表示，也是不可变的值（原则 2.3、10.1）：改一张图得到新版本，旧版本对持有者不变。所以版本必须便宜（没改的部分共享）；图一经分配地址不变（字节码、JIT 代码、导出的 C++ 直接写它的地址，原则 3.5）；提交后的版本能原样写进模块缓存再读回；编辑有可随便改、能回退的形态，且读它与读冻结图用同一个接口；从图推出的数据（使用索引、执行计划、算子实现）放在事实层，不进版本。交出的图必须是任何后端都能执行的图，且没有破坏语言给程序的保证（原则 3.1、3.3、10.1），这些检查只在提交与遍后的边界检查两处做。

两种形态：**冻结图** `GCGraph`（不可变，在图空间）与**草稿** `GraphDraft`（可写，属于一次事务）；读者都用 `GraphView`。

## 2. 边界与接口

- 冻结图：`src/kernel/include/camel/runtime/graph.h#GCGraph`、`GCNodeChunk`、`GCRegion`、`GCGraphDebugRecord`；管理器 `graph_manager.h#GCGraphManager`（`setGraphCollectionFloorBytes`）；`freed_graph_watch.h#FreedGraphWatch`；`program_hold.h#ProgramHold`、`ProgramRunScope`。
- 种类与端口组：`src/kernel/graph/include/camel/graph/stored_kinds.h#GCNodeKind`、`GCRegionKind`；`src/kernel/graph/node_kind_table.h#kStoredKinds`、`kindInfo`。
- 读面：`src/kernel/graph/include/camel/graph/graph_view.h#GraphView`、`NodeKind`；`graph.h#Graph`；适配器 `gc_graph_view.h#FrozenGraphAdapter`、`draft_view.h#DraftGraphAdapter`（均在 `src/kernel/graph/include/camel/graph/`）；链位与提交规范化的共用读数在 `src/kernel/facts/include/camel/facts/chain_place.h`、`src/kernel/facts/chain_place.cpp`。
- 草稿：`src/kernel/include/camel/runtime/graph_txn.h#GraphTransaction`；`draft.h#GraphDraft`、`EditNote`、`EditKind`、`EditListener`、`ValueMove`；`draft_session.h#RuntimeGraphDraftSession`、`GraphDraftGroup`（均在 `src/kernel/include/camel/runtime/`）。
- 提交：`src/kernel/runtime/draft_session.cpp#runCommit`；封印 `src/kernel/runtime/graph.cpp#validateRuntimeGraphPayload`、`branch_arms.cpp#validateRuntimeBranchArms`、`graph_edges.cpp`；分档检查 `src/kernel/include/camel/runtime/resources.h#commitViolation`；遍边界 `src/kernel/execute/pass.cpp#passBoundaryViolation`。
- 调用方：前端经 `GraphTransaction` 建图；遍、规则、`edit` 块经会话改图；后端、导出器、事实、调试器只读 `GraphView`。

## 3. 不变式

读面与布局：

1. 读图只经 `GraphView`，不碰 `GCGraph` 与 `GraphDraft` 的字段；视图不缓存、不判断（"能不能出故障""是不是语句"等是事实），负载字节不出视图。
2. 每个谓词只对视图写一份，冻结图与草稿共用；两者对同一张图的答案必须相同，由 `src/kernel/graph/consistency.cpp` 比较（编码时与测试遍 `test::graph_faces` 都问它），接口有意不回答的项（槽位、标志位、负载字节、源码位置、草稿死位）明写排除。
3. 节点种类与端口组只在种类表声明一次，读者按组名取输入不数位置；按种类分支的 `switch` 由 `scripts/check-node-kind-switch.mjs` 守，按种类读输入由 `scripts/check-edge-kind-layer.mjs` 守。
4. 存下来的种类数值是图格式的一个字节，不改号不复用；带负载的种类必须有负载。
5. 每条边只存一次、存在读它的一方；谁读了一个节点是由输入表推出的派生数据，不是版本的成员。
6. 节点可读自己所在区域及外层区域的节点与端口；区域拥有者只可读该区域的出口 `result`。`GCRegion` 无填充字节，按字节比较与散列。
7. 内容比较（`sameContent`）、节点内容散列、规范顺序只看内容，不看源码位置与名字。

版本与存放：

8. 冻结图不可变；版本是节点块的目录，没改的块在版本间共享。图里不留进程地址，缓存写与读的是冻结图本身，只有一种格式。
9. 同一版本线上没改的节点保持编号，新节点追加，被删节点留 `Dead` 记录、编号不复用；死位过半时重新密排并附新旧对照。草稿里的编号同样稳定。
10. 一个节点属于一个草稿，边的两端同在一个草稿；跨图的值只经形参端口进入。草稿没有规范顺序，对草稿节点问规范编号是错误。
11. 图地址一经分配有效到回收；图只因不可达被回收，可成环，靠追踪不靠引用计数。以图地址为键的缓存必须各持 `FreedGraphWatch` 并在图释放后丢项，且只承担"要这个版本对象"，不承担身份。

提交：

12. 每次提交、每个构建都对编码出的图做封印，不合法的图不被交出，任何草稿不能豁免；缓存装回的单位体同样过封印（`src/compile/src/cache/unit_body_load.cpp`）。
13. 效应包含与顺序完整两项是否检查，由草稿记下的编辑种类决定，不由构建决定；调试构建一律全查，拿不出编辑记录的调用者按保守档全查。
14. 编辑记录由写图的原语层自己做，谁改图都绕不过。提交检查读事实层关于足迹的答案，不另算一套。
15. 遍的边界检查报告的阶段名是遍名；遍交出错误值使流水线在这一遍停下。
16. 每个被替换、合并、内联、删除的值，其新旧对应由编辑接口记下，遍不自己写。
17. 守卫：`test/plans/feat/opt/edges.plan.toml` 钉封印；`test::drop_call_argument`、`test::leak_branch_arm`、`test::arm_loop_regions` 造坏图做故障注入；`test::undo_selfcheck` 钉撤销日志完整。

## 4. 关键数据结构

**冻结图 `GCGraph`**。节点按块存放，编号 `NodeId`（32 位）即位置，一块 256 个，块自带引用计数 `shares`；块里是定长记录 `GCNode`、与节点平行的列（源码位置、区域、数值许可、标签；整图为默认值时不存）、输入表、负载区。一个节点的输入是一整段，切成四组：普通数据端口、上下文（`with`）端口、同步前驱、顺序前驱（`normInputsOf`、`withInputsOf`、`syncInputsOf`、`orderInputsOf`）。每个非 `GATE` 节点还在记录里记它在块的链上的前驱（`chainPrev`，无则 `kInvalidNodeRef`；`GATE` 不记，它的同步前驱是等待），链位不从同步边推断；该前驱进节点内容散列与规范形，图块版本 3.8 起随节点写出。负载按种类解释，是平凡可复制的小记录（`FUNC`/`BIND` 的被调图引用、`OPER` 的算子编号与签名、`PICK` 的臂数、`LOOP`、`EACH`、`CALL`）；`DATA`、`PORT`、`GATE`、`JOIN` 无负载。图一级数组在 `GCGraphNativePayload`（区域表、端口、写法日志、入口出口）；引用表按角色记被调、嵌套、静态函数值、规则、派生来源。数据槽位 `dataIndex`：正为帧槽，0 为无，负为静态区下标的相反数；槽位怎样分配属于执行计划。

版本线与修订：`GCGraph::id()` 是同一张图历次改写间不变的标签，只标识版本线，不是内容；`revision()` 在内容变了时给新号，一张图引用的图变没变看 `closureRevision`（`src/kernel/include/camel/runtime/reachable.h`）。节点输入偏移 16 位，单节点输入至多 65535 个，超出按资源极限报告。

**种类与端口组**。读者见十一种 `NodeKind`：`Data`、`Port`；`Oper`、`Func`、`Call`、`Bind`；`Pick`、`Loop`、`Each`、`Join`；`Gate`；存储另有 `Dead`。对应在 `kStoredKinds`，端口组在 `kindInfo`：每个种类按普通、上下文两段列出组（组名、个数、是否带条件），如 `CALL` 有 `Args`、`Callee`、`ContextArgs`，`PICK` 有 `Selector`、`ArmResults`、`CaseValues`，用 `portsOf(view, node, PortGroupId::Callee)` 取。定数的组排在"其余全部"的组之前，使组的起点是常数偏移。表里还写每个种类拥有的区域（`ownsRegions`），节点离开时带走它们。加种类或组，所有按种类分支的 `switch` 编译处停下。

**区域**。同一张图里与外层共用帧的一块，记 `kind`、`parent`（0 是函数体）、`exit`（交出一个值 `Value` 或一串 `Spread`）、控制区域的 `owner` 与 `index`、`result`、形参端口与 `params`、`attrs`、`origin`，内联区域另记来源名 `inlineName`、版本线 `inlineOf` 与调用点。控制区域（`Arm`、`LoopCond`、`LoopFilter`、`LoopBody`、`EachBody`、`EachCond`、`JoinSegment`）随拥有它的节点整体执行或不执行；`Inline`、`Block`、`Atomic` 只记来历，读者看穿；`Dead` 是被删区域的位置。视图里 `Block`、`Dead` 读成 `Root`。`JOIN` 的各段按 `index` 依次交出。

**`GraphView` 与规范顺序**。`GraphView` 回答种类、类型、常量、各组输入与使用者、同步与顺序前后继、区域及成员、分支汇合、被调者 `CalleeRef`（按名字或按值）、算子编号、循环形式、标签与数值许可；类型化接口 `calleeOf`、`operatorOf`、`loopFormOf`、`constantOf`。图的值 `camel::graph::Graph` 只有一个取视图的虚函数，被调者与事实的锚点用 `const Graph *`，区分问 `graphIsDraft`。读拼写要写 `uses spelling`，读结构写 `uses graph`（原则 10.4、11.3）；名字在冷的 `GCGraphDebugRecord`，热路径不碰。默认顺序是规范顺序（`src/kernel/runtime/canonical.cpp#CanonicalProgram`）：沿数据、同步、顺序边逆向深搜、取使编号表最小的排法、按整个程序一起做，调换无关语句不改变它；并列部分由 `ties()` 报告，不用建图次序破并列。

**草稿与事务**。`GraphTransaction` 是编辑与前端建图的句柄（`open` 新图、`decode` 已有版本），图内容只在一处构造。草稿是基版本加覆盖层：读先看覆盖层、没改的直接读基版本、不整张解码；新节点追加、删的留墓碑；使用与区域归属索引是基版本索引加补丁、用到才算。覆盖层节点是 `DraftNodeHeader`（头地址在草稿生命期内不变）加按大小分档的尾（`DraftNodePool`）；使用者列表 `DraftUserLists` 与节点分开存放；区域成员关系写在节点头的 `region` 上；`DraftNodeRef` 以（草稿代号、地址）命名节点，销毁后不会误指新草稿。`mutations()` 数非 const 调用，没变过的草稿提交时沿用原版本。草稿上的事实读改过的样子，随会话丢掉。

编辑记录 `EditNote`（`EditKind`：`Replace`、`Erase`、`Eval`、`Inline`、`Outline`、`Order`、`ParamPort`、`ExitValue`、`Fuse`、底层 `LowLevel`）通知监听者 `EditListener`（重写队列、会话事实、提交检查），草稿据此给出提交要查的两项 `EditTier` 与原地改过的节点 `lowLevelEdits`。撤销用存档点 `Savepoint` 加一份记录"追加了什么、原地改前的值"的日志，按反序回放；调试构建与 `test::undo_selfcheck` 在存档点复制整个草稿比对。

**编码与版本**。`GraphDraft::encode` 是草稿变成冻结图的唯一入口，互相引用的新图用 `GraphDraftGroup::encode`，事务收口是 `RuntimeGraphDraftSession::commit`。编码先规划（`planDraftPayload`：定编号、负载位置，死位不超过一半时保留编号）再写出（`emitDraftPayload`，引用表由实际引用重建）。一次提交只为改过的图造新版本：内容变了的、新出现的（特化、`outline`）、以及持有指向新版本的静态函数值的图；其余原样共享。持有旧版本的调用不受影响（原则 10.1）；事实按各自的读记录重新判断，执行计划随版本对象释放。

**图空间**。版本的块、图一级数组与静态区由 `GCGraphManager` 管，标记清除、不压缩。根是装在上下文里的程序、后端在跑的程序、流水线刚造出的程序、正在执行的调用、会话里开着的草稿；追踪经函数值到图、静态值到图。遍与遍之间 `collect()` 只标记，程序运行时随运行时值的回收器一起清扫。释放通知是一条记录由缓存 `take()` 取走，不回调缓存（清扫时会撞别的线程持有的锁）。草稿里的静态值由 `RootScope` 登记，调试构建在安全点检查每个开着的草稿被某个根盖住。起点与上限由 `--gc`、`--spaces` 的 `graph_mb` 定。

**提交**。`runCommit` 依次：端口检查（`validateDraftPorts`，指着草稿里没有的节点则先拒绝，使报告带遍名）；收口（整理链位 `normalizeChainPlaces`、消去等不到任何东西的门 `dissolveUnorderedGates`、把跨控制区域的顺序边挪到较深一端所在区域的节点上，这是对边做的最后一件事）；编码；封印并核对编码结果与草稿逐边一致（`verifyDeliveredGraphs`）；分档检查，违反抛 `GraphCommitRefused`，带哪一项、哪张图、哪两个节点与造出它的编辑位置；最后撤回无人到达的图并交出新程序，未改动的会话不改程序。`prepared()` 做到编码为止，供先看见身体再写类型的遍用。

封印检查被发布的图本身：区域表自洽；入口、出口、输出、返回、端口与闭包的编号有效；出口等落在随函数体一定运行的位置（祖先不含 `Arm`、`LoopCond`、`LoopBody`）；流作为值的位置合法（流不作集合元素、不被闭包带过调用）；输入段与负载在范围内；按种类的最小结构（`GATE` 恰一个数据输入与至少一个同步前驱，`PICK` 的普通输入是选择子加每臂一个结果等）；每个 `PICK` 的臂区域与结果对应、臂里无节点等待它、节点只读同一或包住它的控制区域里的节点；沿全部输入边无环（给出环上路径）；边上类型相容；块里语句成一条链；`FUNC` 的实参数等于被调图端口数；图端口就是自己签名声明的参数；引用表自洽（`checkGraphCrossReferences`）。违规一次收集、带图名与节点号报告；新加检查先写成只收集的测试遍清完已有违规再强制。

分档检查是图编辑六项里的后两项：**效应包含**（函数体足迹必须在自己类型声明的子句内，分析说不出名字的足迹也拒绝；起点版本本就超出自己类型的按编译器缺陷 `GraphBeforeEditBeyondType` 报告）与**顺序完整**（同一区域内同一资源上至少一个写的两个访问必须有路径相连；同一 `PICK` 的不同臂之间不要求有先后，循环内外经循环节点排序，`unordered` 资源不作承诺）。问不问由编辑决定（表见 [../design/graph-editing/README.cn.md](../design/graph-editing/README.cn.md) 8.1）：只用不新增访问的编辑（`replace`、`erase`、`eval`、`outline`）时两项是定理、发行构建不问，用了 `inline`、`order` 或底层原地改的照问；范围缩到这次碰过的区域及其外层。顺序完整没有豁免：程序里不出现无序的冲突对（前端给每个冲突对排先后，表里空着的格子是定理），提交碰到的区域里有没有序的对就是这次提交自己的事；特化与克隆也一样，它复制来的对在来源图里已经有序。命令行 `--commit-check all` 让每张图答每个问题。

**遍边界**（`src/kernel/execute/pass.cpp`）。遍前：整个程序的函数体效应不超出声明的实现体（`judgeImplBodyEffects`），带多种写法而遍不收则报 `PassNeedsExtraction`。遍后（`passBoundaryViolation`）：不出现遍没拿到的图；选了保序的遍，效应、顺序与资源须与遍前相配；算子端口按声明；根图入口出口合法；每个效应都站在一次读或链上的位置上（保留却无人读的效应是孤儿）；最后对闭环内容变过的图问效应包含：边界记下上一次答过的每张图版本与它引用、调用到的图版本，一张图的版本变了、引用的图换了另一张或另一版、或它可达的图里有这样的图，就重问它；其余图沿用已答结果与足迹。遍一张图没改（拿到的图版本与表都没变）就一步不算，改过的图每张问一次、其调用者随它一起问，足迹每张只走一次。保序比较只在被选中时做。

**改写记录**。节点的 `origin` 只有一个，改写后被替换、合并、内联溶掉的节点连同来源一起消失，所以"值现在在哪"另记：每次提交产出新旧节点的对应 `ValueMove`（旧节点，承载它的节点；承载者为空表示被删、不再计算），由编辑接口记下（`GraphDraft::noteValueMoved`，如 `replaceAllValueUses`、内联复制、合并），新增编辑操作须同时记下对应。一份记录只含做出这一版的那次提交，不跨版本累积；旧节点用做出这一版的草稿里的编号，从别的图复制来的用被复制图的编号，所在内联区域记来源图。记录挂在"旧版本到新版本"这一步上，存在冷数据 `GCGraphDebugRecord`，由 `recordDraftDebugData` 在编码时换成新图编号写入，执行路径不碰，可离线读。读法：沿各版本的记录从建图时的节点走到最新，得到零个（记录说不再计算则答"被优化掉"，与"还没算到"分开）、一个（读槽位）或多个（按当前调用处选）；链断了就答"读不到"并说明在哪个遍，不猜。值被折成常量时，承载者就是常量节点。

## 5. 与相邻组件

- [facts.cn.md](facts.cn.md)：读视图并判断，使用索引由输入表推出。
- [frontend.cn.md](frontend.cn.md)：经 `GraphTransaction` 建图；[modules-units.cn.md](modules-units.cn.md)：缓存读写冻结图。
- [passes-rewrite.cn.md](passes-rewrite.cn.md)：遍与重写引擎经会话改图，遍驱动与边界检查。
- [exec-relation.cn.md](exec-relation.cn.md)：执行计划按图版本缓存；[operators.cn.md](operators.cn.md)：算子记录；[values-memory.cn.md](values-memory.cn.md)：类型、常量、回收器；[overview.cn.md](overview.cn.md)：分层。
- 规则出处：[../design-principles.cn.md](../design-principles.cn.md)（2.3、3.1、10.1、10.4、11.3、14.4）；[../design/graph-model/README.cn.md](../design/graph-model/README.cn.md)；[../design/graph-editing/README.cn.md](../design/graph-editing/README.cn.md)。
