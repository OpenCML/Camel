> 本页并入旧页 `value-repr-spec.cn.md`、`value-repr-sized-release.cn.md`、`value-repr-readings.cn.md`、`2026-12-10-value-repr-allocation.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/value-repr-spec.cn.md`（468 行，其中正文 467 行） + `work/release-0-3-0/value-repr-sized-release.cn.md`（79 行，其中正文 78 行） + `work/release-0-3-0/value-repr-readings.cn.md`（60 行，其中正文 59 行） + `reports/2026-12-10-value-repr-allocation.cn.md`（71 行，其中正文 70 行） = 678 行；本页 696 行 = 各旧页正文照搬 674 行 + 结构 22 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 值表示统一：规格、尺寸释放与读数

## 值表示统一：施工规格 —— 旧页 `work/release-0-3-0/value-repr-spec.cn.md`（468 行，下文原文照搬）
施工规格：值表示统一要做成什么，依据与程序集写在这一节。


本稿写给协调者的车道施工，决策者先审。依据是原则 10.5"内存管理的方式不进入语言的语义""原地更新是性能承诺""不可变的值靠计数回收""数据块"四条与 10.6 `std::cpp`；设计页是 `docs/design/release/values/memory.cn.md`（下称 memory 第 N 节）、`docs/design/release/targets/cpp.cn.md`（下称 cpp 第 N 节）、`docs/design/release/graph-model/storage.cn.md`（下称 storage 第 N 节）；拆库设计稿 `internal/work/release-0-3-0/libcamel-split-design.cn.md`（下称拆库第 N 节）第 5.2 节要本稿交出四样东西并回答一个问题，第 3.2 节逐条回答。冲突时以原则为准。行号取自 fsh-dev `f2892e644b`；行数是 `wc -l` 的原始行数。

---

## 为什么

原则 10.5 定下：程序的值不成环，所以靠计数回收，计数归零立即释放；值不移动；数据块不含引用、地址固定、带计数；原地更新由内存规划或"计数为 1"证明。今天的实现是另一套：值在会移动的分代堆上，靠追踪回收。差别带来三件实在的代价：

- **会移动，就处处要护着指针。** C++ 代码握着值跨过任何一个可能回收的点，都要先登记成根（`RootHandle` 116 处、29 个文件），回收只能在安全点发生（提到安全点的 413 处、77 个文件），老年代写年轻代要过写屏障（38 处、13 个文件），对象搬家后要改指针（`onMoved`）。JIT 的无帧代码只能靠"原生代码里不许回收"撑着（`nativeCodeDepth`）。这些全是机制，与 Camel 的语义无关，却压在每个写算子的人身上。
- **释放晚，峰值高。** 数据块本来带计数，却要等持有它的数组被追踪回收、跑过终结器才减一（`camel/core/mm/block.h:92-94`）；AI 负载里大量很大、短命的数组，峰值内存由回收的节奏决定，而不是由最后一次使用决定（memory 第 3.1 节）。
- **两份运行时。** `std::cpp` 生成的程序握不住会移动的值（它没有根、没有安全点），所以 `standalone` 另写了一份计数的值（23 个头、6050 行，拆库第 2.2 节）。拆库要删掉它，生成的程序就得直接用运行时库的值，这要求运行时库的值本来就是"计数、不移动、握着就行"。

值表示统一要做到：每种值一种布局，计数，不移动；解释器、JIT、并行调度器与生成的程序握着同一种句柄，不登记根、不经安全点；原地更新与回收用同一个计数。拆库 S6–S8 要的四样东西与那一个问题是它的直接产物（第 3 节）。

---

## 0. 今天的实现

### 0.1 槽与对象头

- 槽 `slot_t` 是 `uint64_t`，`NullSlot = 0`（`src/kernel/include/camel/core/slot.h:5-7`）。没有标签位：标量按位存、指针转成整数存（`camel/core/rtdata/base.h:136-196`），一个槽装的是什么只由静态类型决定（`camel/core/type/base.h` 的 `isGCTraced`）。半精度放低 16 位；复数装箱（`rtdata/complex.h:26`）。
- 值对象的基类 `rtdata::Object`（`rtdata/base.h:70`）只有虚表指针，虚函数是 `equals`、`clone`、`print`、`onMoved`、`updateRefs`、`finalize`、`heldBlock`；没有类型指针、没有计数。**分配器不在对象前面放任何东西**：值对象本身就是块，块长由 `totalFor(载荷尺寸)` 求（见"约定"一节），对象的头（`rc`/`kind`/`flags`/`aux`）与虚表指针都在对象自己的开头。
- 对象不知道自己的类型：追踪时由引用它的一方把类型传下来（`updateRefs(relocate, type)`，例如元组按 `TupleType` 的槽码找引用，`rtdata/tuple.h:377-389`）。相等、打印、转换先按 `TypeCode` 分派，再调对象的虚函数（`core/rtdata/equality.cpp:35`、`print.cpp:103`、`conv.cpp:65`）。

### 0.2 值的种类与布局

| 值 | 今天的类（头文件:行） | 布局要点 |
|---|---|---|
| 字符串 | `String`（`rtdata/string.h:13`） | `u32` 长度、`u32` 散列缓存、字节内联，末尾带 `\0` |
| 字节 | `BytesObject`（`rtdata/bytes.h:20`） | 长度、`Block*`；不超过 256 字节时内联 |
| 数组 | `Array`（`rtdata/array.h:280`，字段 870-896） | 元素类型、秩、形状、步长、偏移；`Compact`（纯数据）：不超过 256 字节内联在对象里（`inlineData_`，`:874`），否则一个 `mm::Block`；`Slots`（其余元素）：内联或 `FixedArray`（`:66`） |
| 元组、结构体 | `Tuple`（`rtdata/tuple.h:76`）、`Struct`（`rtdata/struct.h:19`） | `u32` 个数（最高位是视图标志）+ 槽；视图指向数据块里的字节（`rtdata/view.h`） |
| `enum` | `Variant`（`rtdata/variant.h:27`） | 标签、字段数、槽 |
| `T?`、`T!` | 没有单独的类（`rtdata/tagged.h:7-21`） | `T?`：空槽或 `Tuple(1){值}`；`T!`：`Tuple(2){值, 空}` 或 `Tuple(2){零, Error*}`；错误是结构体 |
| 函数值 | `Function`（`rtdata/func.h:21`，字段 `:108-114`） | `Program*`、`GraphId`、捕获值另放一个 `Tuple*`、捕获的类型 |
| `Ref` | 没有内核的类：`state` 模块把盒子包成计数的外部资源（`src/stdlib/state/module.cpp:65-117`，名字 `state::Ref`，`:210`） | 外部资源对象 + 带原子计数的控制块 |
| 映射、集合 | `Table`（`rtdata/collection.h:58`） | B 树节点，按键有序，映射与集合共用 |
| 外部对象 | `ForeignResourceObject`（`rtdata/foreign.h:137`）+ 控制块（`:65`） | 控制块里有原子的 `refCount_`、`holderCount_` 与互斥量：一个值两份计数 |
| 复数 | `Complex`（`rtdata/complex.h:26`） | 实部、虚部，装箱 |
| 模块自定义的值 | `graph` 的 `Handle`、`json` 的 `JsonValue`、`rewrite` 的 `RuleObject` 与 `ProofObject`、`nn` 的 `OptimizerStateObject` 与 `ModelValue` | 各自继承 `Object` |

继承 `Object` 而不是程序的值的：帧 `Frame`（`camel/core/context/frame.h:35`）、图 `GCGraph`、`Program`、`StaticFunction`。它们继承 `Object` 只是为了让同一个标记过程走到。

### 0.3 分配与空间

- 入口在 `camel/core/mm.h:29-40`：`autoSpace()` 是分代堆（年轻代复制、会移动；老年代标记清除；另有大对象区，`camel/core/mm/gen.h:504-523`）；`graphSpace()`、`metaSpace()` 是不移动的空闲链表，`permSpace()` 是只分配不释放的线性分配（类型在这里），`blockSpace()` 放数据块。`--gc kind=mark-sweep` 时值全程不移动（`mm.h:76-79`，`core/mm/mm.cpp:199`）。
- `autoSpace()` 的调用 493 处，按目录：`std/builtin` 68、`kernel/core` 55、`rewrite` 50、`tiles` 40、`graph` 32、`transforms` 31、`compile/src` 25、`kernel/runtime` 13、`std/exec` 12、`nn` 12，其余各在 11 以下。按种类抽样：数组约 70、字符串约 50、元组约 45、结构体约 30、`graph` 的 `Handle` 约 15、字节约 8、`enum` 与函数值各约 5、复数约 3；还有一批调用只是为了取 `RootHandle` 或登记根。
- 其中不是程序的值的：`graph` 的 `Handle`（句柄在 `edit`/`view` 块里流动，是块里的值，但指向草稿）、`compile/src` 里编译期的常量与状态元组（如 `builder_control.cpp:779`）、`draft_session` 的克隆。
- 数据块 `mm::Block`（`camel/core/mm/block.h:61`，`core/mm/block.cpp`）已经存在：不含引用、不移动、64 字节对齐、可包外部内存并带释放回调、原子计数（`block.h:128`）。用户：数组的 `Compact` 存放、`BytesObject`、DLPack（`core/array/dlpack.cpp`）、`bytes`、`fs`、`python`、`tiles`（`resident_block.cpp`）。它的计数在持有者被追踪回收、跑终结器时才减（`block.h:92-94`）。

### 0.4 分代堆、根、安全点、写屏障、转发

- 规模：`core/mm/*.cpp` 4626 行（`gen.cpp` 1772、`gc_debug.cpp` 652、`mm.cpp` 479、`profiler.cpp` 436、`growable.cpp` 393、`block.cpp` 299、`foreign_handle.cpp` 175、`poison.cpp` 127、其余七个共 359）；`camel/core/mm/` 的头 3141 行（`gen.h` 816、`alloc/free_list.h` 559、`alloc/bump_ptr.h` 359、`alloc/growable.h` 232、`alloc/large_obj.h` 190、`block.h` 176、`alloc/header.h` 165、`alloc/allocator.h` 125 等）。
- 搬迁：小回收 `gen.cpp:~965`，`forward()` `:1304`，转发指针 `:1387`，拷贝后调 `onMoved()` `:1369`；大回收 `:1086`：小回收 → `markPhase`（`:1483`）→ 图的清扫 → 老年代清扫 → 大对象清扫。分配只发请求，回收在下一个安全点做（`gen.h:387`、`gen.cpp:387`）。
- 根：`RootHandle`（`camel/core/mm/root_handle.h:20-68`，RAII，链进分配器的链表，创建与销毁各取一次锁），分布 `kernel/core` 31、`rewrite` 27、`kernel/include` 25、`std` 19、`compile/src` 8、调试器 6、`execute` 4、`python` 3；根集登记 `registerObjectRootSet`（`gen.cpp:165`，用户 `core/context/context.cpp:528` 的 `runtimeGraphRoots`）；外部根追踪器 `registerExternalRootTracer`（`gen.cpp:225`），用户是帧池（`frame.h:435`，`traceActiveFrames` 在 `:672`，按帧布局的槽码判断哪个槽是指针，`:295`）、`std/prl/taskflow_frame_pool.cpp:67`、`std/macro/eval.cpp:422`、`rewrite/module.cpp:734`、`kernel/runtime/draft_session.cpp:1347`、`writings_driver.cpp:60`；外部句柄 `camel/core/mm/foreign_handle.h` 分借用、根、钉住三种。
- 安全点：`safepoint()`（`gen.h:800`），慢路径开关 `autoSpaceSafepointSlowPath`（`gen.h:183`，只在压力模式或有回收请求时为真）。放在 `nvm` 的图边界（`std/nvm/nodevm.cpp:348`）、`fvm` 的调用与尾调用（`std/fvm/hosted.cpp:35`、`fastvm.h:59`）、`prl` 的任务边界（`taskflow.cpp:477,1865,2182`、`handoff.cpp:84`）、宏求值器（`macro/eval.cpp:971,1198,1393,1418`）、遍的前后（`kernel/execute/pass.cpp:2972,3143`）、循环每轮末（`std/exec/include/camel/execute/loop_frame.h:549`）。分布：`stdlib/std` 148、`kernel/core` 123、`kernel/include` 87、`kernel/runtime` 17、`rewrite` 13。
- 多线程停世界：`TaskflowGcGate`（`std/prl/taskflow.h:141`，等其他线程最多 500 毫秒，不到就退避重试）；阻塞等待与长内核经 `BlockingWaitScope`、`native_kernel.h` 声明自己"在安全点"。
- 写屏障：`gen.cpp:~296-362`，记忆集 `unordered_map<ObjectHeader*, RememberedSetEntry>`（`gen.h:614`）；调用在数组（`core/rtdata/array.cpp:695,977,992,1001,1061,1420-1435`、`array.h:117,193,201`）、`struct.h:177,318`、`tuple.h:211,333`、`func.cpp:100`、`func.h:85`、`collection_tree.cpp:95-107`、`json/value.cpp:91`、`nn/state.cpp:73,75`。
- JIT：带帧的代码有安全点轮询（`std/fvm/jit/backend/x64/x64_backend.cpp:1629,1773`），没有栈映射（`:467`）；无帧代码靠 `nativeCodeDepth`（`gen.h:187`，`fastvm.cpp:1140,1621` 加减，大于 0 时到安全点直接报错 `gen.cpp:404`）保证期间不回收；对象常量因为会搬家，每次都从图的静态区重读（`x64_backend.cpp:~786`）。
- 依赖"会移动"的地方：`onMoved`（`base.h:82`，实现在 `array.cpp:362`、`bytes.cpp:74`、`collection.cpp:166`、`foreign.cpp:436`）；小数组的数据内联在对象里随对象移动，取视图或导出时才升成数据块（`array.h:15-25`）；`GCGraph::onMoved` 改写帧里的图指针（`core/context/frame.cpp:49`）；JIT 的常量重读；`NoCollectionScope`（`gen.h:785`）。防护：`--gc-check poison`（`core/mm/poison.cpp`）、压力模式（`gen.h:232-233`）、回收前后校验（`gc_debug.cpp:39,98`）；规则文档 `docs/technical/36_gc_handle_rules.md`（418 行）、`23_gc_runtime_lifetime.md`（438 行）、`24_gc_verification_guide.md`（353 行）。

### 0.5 图与类型的回收搭在值的标记上

- 图与 `Program` 在 `graphSpace()`（`mm.cpp:381`），不移动；`Context` 把它们登记成值堆的根集（`context.cpp:528-535`），大回收的 `markPhase` 从堆里的函数值追到 `Program` 与图，再由 `GCGraphManager::sweepMarked`（`kernel/runtime/program.cpp:615`）释放没标记到的；遍与遍之间另有 `collectGraphSpace()`（`gen.cpp:211`）。图的常量在图的静态区，是一个堆上的 `Tuple`（`camel/runtime/graph.h:851`），作为根追踪（`gen.cpp:990`）。
- 类型在 `permSpace()`（`mm.cpp:417`），只分配不释放。
- 所以今天"图什么时候能回收"的答案来自值的追踪：值改成计数回收以后，图空间需要自己的回收（第 1.7 节）。

### 0.6 执行器、槽接口、算子

- 算子的执行函数 `slot_t (*)(ArgsView &with, ArgsView &norm, Context &ctx)`（`camel/core/operator.h:94`）；`ArgsView`（`:33`）按下标取槽、取类型。全仓约 313 个执行函数，含 `ArgsView` 的文件 103 个。新值不经 `ctx`，直接 `mm::autoSpace()` 分配（如 `std/builtin/operators/ops.cpp:61`）。
- 四个执行器调算子都经 `callOperator`（`std/exec/include/camel/execute/operator_call.h:208`），算子跑完立即执行计划在这个位置的计数行。
- 帧：`FramePool` 是后进先出的栈式分配（`frame.h:410`）；`nvm` 在 `nodevm.cpp:201-215`，故障展开在 `:867-940`；`fvm` 的帧在 `fastvm.cpp:900,968,1082,1155,1295` 取放，字节码（`bytecode.h:30-60`）没有释放、最后使用、加减计数的指令；`prl` 的帧池按图分区加互斥（`taskflow_frame_pool.cpp:168-300`），放回时把引用槽清成空槽（`:292`）。
- 并发：所有线程共用一个分代堆分配器，`gen.cpp` 各函数取同一把锁（`:105-501`），不是线程局部的。

### 0.7 执行计划里已有的计数与原地

- **原地的决定**：`StorageReuse`（`camel/runtime/exec_plan.h:215-232`）有 `None`、`Input`、`ByArrayCount`、`Copy`；`planStorageReuse`（`std/exec/exec_plan.cpp:752`）在值是本图所造（`valueMadeHere`，`:646`）且没有别的读者时写 `Input`，否则什么都不写（`None`）。运行时由原地形式的算子问 `Array::writableInPlace()`（`core/rtdata/array.cpp:1123`）：视图或偏移非零为假；槽数组为真；内联为真；数据块则要 `unique() && camelOwned()`。
- **`C-1202-95` 做到哪**：`ByArrayCount` 只有定义（`exec_plan.h:225`）与比较（`storage_reuse.cpp:63,190`、`exec_plan.cpp:1995`），没有赋值点——`a9b4d825b7` 删掉了 `cellEscapes` 与全部赋值，`4505097e6c` 让 `var` 形参的返回值不算本图所造（`internal/backlog.md:3275,3954-3958`）。12-06 `D-1206-123` 把它排进 0.3.0 第 2 周；远端没有在做它的分支。今天"数组的计数"是数据块上的原子 `refCount_`，不在数组对象上；槽数组没有计数，第二个名字一律复制（`Array::shareForSecondName`，`array.cpp:1163`，由 `ops.cpp:53-61` 的变量读写调用）。
- **计数行**：计划里已有一整套"加一与交还"的行：`lastUseAt`（`exec_plan.h:492`）、`refHoldsAt`、`refGiveBacks`、`refEntries`（`RefEntryKind::Retain`/`GiveBack`，`packed` 标出"随打包它的值死去才交还"）、`refActions`、按槽找行的 `refRowNodeBySlot`（`exec_plan.h:338-560`）；`planRefRows`（`exec_plan.cpp:1427`）生成，`applyRefEntriesForNode`（`:1849`）与 `applyRefEntriesForLoopExit`（`:1862`）执行，唯一的调用者是 `callOperator`；平衡式 `produced + retains == giveBacks + kept` 由 `refEntriesBalance` 查。它今天只对 `state::Ref` 一种句柄生效（`valueIsCounted`，`exec_plan.cpp:1415`；`retainCountNow`/`giveBackCountNow`，`core/rtdata/foreign.cpp:300,309`），对别的值是空行。

**这是本稿最大的可复用件**：计数要的"谁在哪里多持有一份、在哪里交还"，计划已经会算，四个执行器已经经同一个入口执行；推广到全部堆上的值，不另起一套。

### 0.8 `standalone` 的值与内核的值

| 值 | `standalone`（`src/stdlib/std/cpp/include/camel/standalone/`） | 内核 |
|---|---|---|
| 字符串 | `Str`（`str.h:46`）：指针指向 {计数, 长度, 容量, 字节}，侵入式非原子计数，空串是空指针；`+` 的左操作数计数为 1 且容量够时原地追加（`:77-93`） | `String`，追踪回收，`u32` 长度，带 `\0` |
| 字节 | `Array<uint8_t>` | `BytesObject` |
| 数组 | `Array<T>`（`array.h:41`）：{计数, 长度, 容量, 秩, 最多 8 维的形状, 元素}（`:382-393`），非原子计数，没有步长；`push`/`set`/`reserve` 计数为 1 时原地 | `Array`，两种存放，有步长与视图 |
| `T?`/`T!` | `Opt<T>`/`Fallible<T>`（`opt.h:42,60`），值加标记，不计数 | 空槽或元组 |
| 函数值 | `Fn<R(A...)>`（`fn.h:30`）：{计数, 调用, 析构, 文字} + 捕获；另有计数的盒子 `Cell<T>`（`fn.h:94`） | `Function` + 捕获元组 |
| 记录、`enum` | 生成的按值 `struct`（`cpp/cpp_types.cpp:493-573,666-688`） | `Struct`、`Tuple`、`Variant` |
| 递归类型 | 字段是 `std::shared_ptr`（原子计数），`recursive.h` 有线程局部的析构栈 | 堆上的对象 |
| 外部对象 | `Foreign`（`foreign.h:28`），实为 `RootHandle`（`cpp/standalone_foreign.cpp:8-44`） | `ForeignResourceObject` |
| `Ref`、映射、集合 | 没有 | 有 |

生成的代码：元组与结构体是按值的 `struct`；参数一律按值（`cpp/function_emitter.cpp:309-314`）；只在尾调用与循环实参改写处 `std::move`（`:106-124`）；不读执行计划的原地决定，原地全靠运行时"计数为 1"。转译器里没有栈分配、区域、逃逸分析——cpp 第 4 节要求的静态规划一项也没有。桥（`cpp/standalone_bridge.cpp`）去程把字符串拷成 `std::string`、数组逐元素拷成 `vector`，回程再逐个 `push`（`:236,261-295`），只带标量、字符串、数组与外部对象。

### 0.9 读数工具与基准

- `std::mem::blocks()`（`std/builtin/operators/mem.cpp:28`）：数据块的分配、释放、存活个数与字节。`camel inspect --copies`（`src/tools/camel-cli/main.cpp:783`）按计划列原地的决定。profile 构建的 `AllocationScope`（`camel/profile/allocation.h`，峰值字段在 `profile.h:120-130`）。峰值常驻内存：`benchmarks/common/memory.py`。
- 程序：`test/cases/perf/fib_recursive.cml`、`benchmarks/cc/hot/a{3_queens,4_permute,5_collatz}_timed.cml`；`test/cases/perf/gc/{alloc_small,build_tree,map_chain,jit_const}.cml`、`benchmarks/classic/binary_trees/main.cml`；`test/cases/perf/{dependency_chain,mlp_step,transformer_step}.cml`、`benchmarks/classic/nbody/main.cml`、`benchmarks/parallel/cases/merge_sort_pure.cml`；`test/cases/para/core/monte_carlo_pi.cml`（`perf/para_speedup.plan.toml`）、`benchmarks/parallel/cases/map_heavy.cml`；`collections_fuzz`（`test/plans/perf/collections_fuzz.plan.toml`）。生成程序的计时程序列在 `test/tools/cppexec/census.sh:40-52`。`fib.plan.toml` 头注释说各机读数波动大，只能同机同构建对照。

---

## 1. 目标形态

### 1.1 总的规则

1. **一种值一种布局**，由类型决定，不由值从哪个模块、哪个后端来（cpp 第 3 节）。布局定义在运行时库的公开头里，解释器、JIT、并行调度器、C++ 算子与生成的程序用同一份。
2. **堆上的值带计数，不移动。** 地址一经分配就有效到释放为止；计数归零立即释放（原则 10.5）。值之间不成环（`Ref` 里不能有 `Ref`，闭包的类型提到它握着的每个句柄，递归是图引用图），所以计数能回收一切。
3. **握着句柄就够了。** 谁持有一个值，谁就持有它的一份计数；不需要告诉谁"我还在用"，也不需要在某个点上停下来让谁看一遍。所以没有根、没有安全点、没有写屏障、没有转发。
4. **计数如实。** 每个持有者恰好一份：帧槽、容器的字段与槽、常量池、模块顶层、宿主、交出去的 DLPack 胶囊。原地更新靠"计数为 1"证明，少数一份就是让别人看见原地写（memory 第 2.2 节）。
5. **数据块是唯一放大块纯数据的地方**：纯数据元素的数组、`Bytes`、从数据块来的长字符串、外部内存、显存。不含引用，所以释放它从不需要看进它里面，交给外部也不会把 Camel 的对象带出去。
6. **不计数的对象**只有三类，它们的计数字段是 0，加减都是空操作：生成程序里的字面量（静态存储，永不释放）、区域里的对象（随区域整块释放，第 3.3 节）、图空间与类型空间里的东西（图与类型不是值，第 1.7 节）。

### 1.2 对象头

```
class Object {                 // 虚表指针 8 字节
    int32_t  rc;               // >0 本线程计数；<0 共享计数，|rc| 是持有者数，加减用原子操作；0 不计数
    uint8_t  kind;             // 值的种类（1.3 节的表），释放、复制、比较可以不经虚函数分派
    uint8_t  flags;            // 区域对象、常量池持有的函数值、核对模式下"计数已归零"等
    uint16_t aux;              // 各种类自用的小字段（秩、标签……）
};                             // 共 16 字节
```

- 与今天一样大：今天是虚表指针加分配器前置的 8 字节头（大小、年龄、标记、转发、区号），这些都随搬迁与分代一起去掉；标记位在追踪还在的过渡期放进 `flags`（第 5 节 V2），V7 删去。
- **区号不按对象存**（12-14 决策者裁定）：对象在哪一段，由**空间按地址自答**——段知道自己属哪个区，问地址即可，对象头里不设这一位，过渡期也不另找地方放。这也就是"空间自己声明装什么"的意思：声明的是"我这一段属于谁"，不是"我这个对象有多大"。
- **三态计数**（Lean 4 用的编码）：新对象 `rc = 1`，属于造它的线程，加减是普通的内存操作；值要交给别的线程之前，由持有它的线程把它"标为共享"（`rc = -rc`，沿它持有的对象往下标，遇到已共享或不计数的停；数据块只标它自己），此后加减用原子操作；`rc = 0` 不计数。内联的加一是"`rc > 0` 则加一，`rc < 0` 则原子减一，否则什么都不做"，一次比较外加一次加法。为什么不一律用原子：一次无竞争的原子加减比普通加减贵一个数量级，而绝大多数值从生到死只在一个线程里；为什么不一律不用：并行调度器上一个值确实会被几个线程同时持有（memory 第 3.1 节"并行调度器上计数是原子的"）。三态让"别的线程可能碰到的计数"都是原子的，其余的不付这个代价。
- **"计数为 1"**：`rc == 1 || rc == -1`。共享对象读到 `-1` 时持有者只有自己，可以原地写。
- 调试构建另加 8 字节：分配点（`std::source_location` 的编号）与所属线程，供核对模式与"本线程计数只能由本线程加减"的断言用。**`isValid()` 不再读前置头的那三个字段**（12-14 决策者裁定）：改为"`kind` 在登记表里 **且** 这 8 字节的分配标记非零"。
- 容器对象自己带类型指针（第 1.3 节）。释放一个元组要知道哪些槽是引用；今天这个类型由追踪的一方传下来，计数回收时减到 0 的地方不一定知道类型。类型在 `permSpace()` 里永不释放，值指向类型不计数。

### 1.3 各种值

| 种类 | 头之后的布局 | 持有（释放时交还） | 说明 |
|---|---|---|---|
| 字符串 | `u32` 字节数、`u32` 散列缓存；字节内联，或（数据块指针、偏移） | 数据块（若有） | 不可变 UTF-8。由造它的算子选：从 `Bytes`、文件、内存映射来的长字符串指向数据块，不复制；其余内联。生成程序里的字面量是不计数的静态对象 |
| `Bytes` | 字节数、数据块指针；不超过 256 字节时内联 | 数据块 | 布局同今天 |
| 数据块 | 计数（同一种三态编码）、设备、字节数、数据指针、外部所有者与释放回调 | 无引用 | 就是今天的 `mm::Block`，计数改成三态；持有者释放时立即减一，不再经终结器 |
| 数组，纯数据元素 | 元素类型、秩、元素个数、偏移、形状与步长；数据不超过 256 字节内联在对象里，否则一个数据块 | 数据块 | 兼容 DLPack（memory 第 5.1 节）。不再移动，所以内联的数据地址也固定；取视图、交给外部时才移进数据块（memory 第 4.3 节"小数组的数据可以直接放在数组对象里"）。纯数据的结构体元素按字段的自然对齐紧凑排列（memory 第 4.2 节） |
| 数组，其余元素 | 同上的形状部分；元素在一个槽存储对象里 | 槽存储 | 槽存储（今天的 `FixedArray`）：元素类型、容量、个数、槽；每个槽持有它的元素一份计数。非纯数据的结构体元素每个是一个结构体对象 |
| 元组、结构体 | 类型指针、字段数、槽 | 引用字段 | 比今天多一个类型指针。视图（字段指向数据块里的字节）持有数据块 |
| `enum` | 类型指针、标签、字段数、槽 | 引用字段 | |
| `T?` | 空槽表示空；有值是 `Tuple(1){值}` | 值 | 编码同今天（`tagged.h:7-21`） |
| `T!` | `Tuple(2){值, 空}` 或 `Tuple(2){零, 错误}` | 值或错误 | 编码同今天 |
| 错误 | 固定的结构体：种类名、消息、位置 | 三个字符串 | |
| 函数值 | 目标（一个指针）、捕获的类型、捕获的值内联 | 捕获里的引用；对目标的图持有（第 1.7 节） | 目标有三种：图（解释器执行）、JIT 代码、原生函数（生成的程序、C++ 算子造的函数）。捕获内联，造一个闭包只分配一次（今天两次）。没有捕获的函数值在常量池里，由池持有 |
| `Ref` 盒子 | 内容的类型、一个槽 | 内容 | 新的内核种类，取代 `state` 模块的外部资源包装。`Ref<T>` 的句柄就是指向盒子的指针；写盒子先加新值、再减旧值。盒子是共享的时候，写进去的值先标为共享 |
| 映射、集合 | 根节点、个数；节点是 B 树节点对象 | 键、值、子节点 | 持久化：更新复制从根到叶的一条路径，路径上计数为 1 的节点原地改（与数组同一条"计数为 1 时原地"） |
| 复数 | 实部、虚部 | 无 | 装箱同今天 |
| 外部对象 | 描述符、负载 | 由描述符定 | 外部资源、Python 对象。今天的控制块并进对象，一个值一份计数。描述符给出终结与（对 Python 对象）"交给持有 GIL 的线程去释放" |
| 模块自定义的值 | 模块的 `Object` 子类 | 由子类的 `release` 定 | `JsonValue`、`OptimizerStateObject`、`ModelValue`、`RuleObject`、`ProofObject`、`graph` 的 `Handle`。指向图空间的经图持有（第 1.7 节） |

帧、`GCGraph`、`Program`、`StaticFunction` 不再继承 `Object`：帧是帧池里的普通内存，图在图空间里由图空间的回收管（第 1.7 节）。

### 1.4 谁持有、谁交还

- 新造的值计数为 1，这一份归造它的人。
- **算子的实参是借来的**：执行器保证调用期间它们活着，算子不加不减。**算子的结果是自有的**：交回的槽里已经含有交给执行器的那一份；把某个实参原样放进结果、或原样交回，要加一。容器的构造与写入接口自己加一，算子用接口就不会错。
- **原地形式**：被更新的那个实参由执行器移交（不加一），算子在计数为 1 时写进它，否则复制。计划写了 `Input` 的地方，计数必然是 1（计数如实，而计划证明了没有别的持有者），调试构建断言它。
- **调用**：实参在调用者最后一次用到它的地方移交，否则加一；被调者持有形参，在最后一次用到之后交还。循环状态逐轮移交。
- **帧**：帧槽持有它的值。最后一次使用之后交还（计划的 `lastUseAt`）；帧退出、故障展开时，交还仍持有的槽，哪些槽是计数的由帧布局的槽码给出（今天 `traceActiveFrames` 读的就是这张表，`frame.h:295`）；交还后槽清成空槽，展开时不重复交还。
- **常量**：图的常量池持有每个堆上常量一份，图被回收时交还；从常量池读出的值是借来的。模块顶层的值由模块持有，`Context` 销毁时交还。
- **宿主与外部**：Python 持有的 Camel 值各一份（先标为共享）；交出的 DLPack 胶囊持有数据块一份（先标为共享），胶囊销毁时减一。

这些规则由执行计划落实到每个位置：计划已经在算"值多出一个仍然活着的持有者时加一、在最后一次使用之后交还"（第 0.7 节），推广到全部堆上的值。只有一处改变：今天 `Ref` 的行用 `packed` 表示"打包进另一个值的引用，随那个值死去再交还"，这件事改由容器自己持有它的字段，打包就是一次加一，容器释放时交还，计划不再为它写行。

### 1.5 释放

- 减到 0 时调运行时库里非内联的 `release`：用一个显式的工作表，按种类交还子对象，减到 0 的子对象进表，所以很长的链（递归的 `enum`、长链表）不递归、不撑栈。
- 外部对象释放时跑描述符的终结；Python 对象的释放放进队列，由持有 GIL 的线程集中执行（今天 `core/mm/deferred.cpp` 的队列，memory 第 5.2 节）。原则 3.9 的"终结在程序退出之前做完"：带终结的对象链在一张表里，退出时把还没终结的做完。
- 终结的时机因此变早：计数归零当场终结，而不是等下一次回收。时机不可观察（原则 10.5），但今天随回收频率变化的读数（`ref_boxes_*` 的终结计数 9 或 11，讨论记录 2026-11-26 一条）会变成确定的。

### 1.6 分配

- 值的分配器：按大小分级、每线程一份缓存、别的线程释放的对象经延迟队列回到所属线程，不移动、不扫描。推荐直接用 mimalloc（第 6.2 节第 5 条）。
- 分配与释放是运行时库导出的两个非内联函数，公开头里只内联计数的加减。Windows 上每个 DLL 各有自己的线程局部变量，分配器的缓存若内联进模块，同一个对象会在两个缓存里进出。
- 数据块照旧 64 字节对齐，可以来自同一个分配器的对齐分配。
- 区域（第 3.3 节）是另一个入口：一串线性分配的块，对象计数为 0，整块复位或释放。

### 1.7 为什么不需要根与安全点；图空间是唯一的例外

**值这一边**：值不移动，握着的指针永远有效；值靠计数释放，不需要找出"谁还活着"。所以生成的代码、C++ 算子、JIT 代码握着句柄就行，不登记根，不经安全点；并行调度器的线程各干各的，没有停世界。

**图空间这一边**要单独回答，因为今天图的回收搭在值的标记上（第 0.5 节）。图之间会成环：环境表持有图，图的常量池持有按名字引用的函数值，函数值指向环境表（storage 第 7 节）。所以图空间按原则 10.5 继续用追踪回收（标记清除、不移动、不压缩），但从此是它自己的标记过程，不再从值的堆出发：

- **根**：
  1. 编译器一侧：流水线手里的函数值、进行中的会话、模块与环境表（今天 `runtimeGraphRoots` 登记的那一组）。
  2. 正在执行的调用：各线程帧池里活着的帧所执行的图。
  3. 值对图的持有：每个函数值对象（以及指向图空间的模块自定义的值）造出时对它的目标做一次"图持有"（目标上的原子计数），释放时交还；持有数大于 0 的目标是根。
  4. 逃出来的常量函数值：常量池里的函数值由池持有，不做图持有；它的计数大于 1 说明有池以外的持有者，它的目标也是根。
- **为什么池里的函数值不做图持有**：它们正是图与图之间成环的那条边；若它们也算根，环上的每张图都永远是根。它们由所在的图被标记时一路追踪到。
- **图被回收时**：交还常量池对常量的持有；池里某个函数值此刻计数仍大于 1（已经逃出），先对它的目标做一次图持有、清掉"池持有"标记，再交还池的那一份。
- **什么时候回收**：遍与遍之间照旧（`collectGraphSpace()`）；运行中图空间涨过阈值时发请求，各执行线程在下一次调用入口——递归计数的检查本来就在那里——停下；阻塞在等待里或在长内核里的线程算作已停（沿用 `BlockingWaitScope` 与 `native_kernel.h` 的声明）；等不齐就推迟到下一次请求，不阻塞执行。停下的线程只交出"帧在执行哪张图"，不交出任何值。
- **生成的程序**：封闭的程序里没有图空间，这些都不存在。开放的程序里图空间属于编译器库，运行时造的函数由 `std::run` 指向的执行器执行，同一条规则。

类型照旧在 `permSpace()`，不回收，值指向类型不计数。

---

## 2. 与执行器、算子、JIT、`prl` 的接口

### 2.1 槽接口不变

执行函数的签名照旧是 `slot_t (*)(ArgsView &with, ArgsView &norm, Context &ctx)`，槽里照旧是标量或指向对象的指针。变的是三条约定（第 1.4 节）：实参借用、结果自有、原地形式移交被更新的实参。分配从 `mm::autoSpace()` 改成运行时库的值分配入口（`rt::make<种类>(…)` 一类的工厂，交回计数为 1 的对象）。这三条写进算子记录与契约的设计页 `docs/design/release/operators/record.cn.md`（`modules/libraries.cn.md` 第 5 节"它守算子的契约"指向那里），与原则 10.5 算子契约第 4 条"函数值只能经内核接口构造"放在一起。

### 2.2 执行计划与四个执行器

- **计划**：`valueIsCounted`（`exec_plan.cpp:1415`）从"`state::Ref` 一种句柄"改成"帧布局里标为计数的全部类型"（今天 `isGCTraced` 的那一组）；`countedHandleCode` 这个特例删去；`packed` 行不再产生（第 1.4 节）。平衡式与"造出的盒子必须是计划计数的值"那条锚点检查照旧，范围随之扩大到全部堆上的值。行仍只经 `applyRefEntriesForNode` 一个入口执行。
- **`nvm` 与宏求值器**：经 `callOperator` 执行行；帧退出与故障展开（`nodevm.cpp:867-940`）交还帧里仍持有的槽。
- **`fvm`**：字节码按 `refRowNodeBySlot` 带上行（这张表本来就是为字节码后端准备的，`exec_plan.h:528-545`）。
- **JIT**：机器码内联加减的快路径（读 `rc`、比较、加减、写回），减到 0 或遇到共享时调慢路径；带帧代码的帧由帧池管，故障展开时交还；对象常量直接写地址（常量不移动）。安全点轮询与 `nativeCodeDepth` 删去。
- **流的核心**：暂停的活动持有它的帧（`streams-core-spec.cn.md` 第 2.3 节），帧里的槽持有计数，活动释放时交还；不需要"回收经它追踪"（那份规格风险 R2 的追踪骨架改成这样）。

### 2.3 `prl` 与计数的原子性

- 一个值在一个任务里造、在另一个任务里读，就要在交出之前标为共享。交出的地方（`handoff.cpp`）是：链被压进记号时（`markSharedValues`）把这一段要读的、本线程造的值标为共享；拿走的线程写回结果后，读到它的下一段在压记号时把它标为共享；重复被切时（`runEach`）轮帧带走的循环外值与结果数组标为共享。计划知道哪些边跨任务，就在那里标。写进共享的 `Ref` 盒子的值、交给宿主的值同样标。
- 代价：标记沿新共享的对象走一遍，每个对象一次写；数据块只标它自己；已共享的不再走。此后这个值的加减是原子的。任务内部造、任务内部死的值从不付原子的代价。
- 数据块与对象用同一套计数编码：块被标为共享时，它的计数同样翻成负数（`Block::markSharedAcrossTasks`），此后块的加减走原子的那一支。只置一个"跨任务"的位而让计数留在"一个线程的持有者"那一态，两个任务对同一块的加减就是拆开的读与写，会互相吃掉一次更新。
- 交出的对象不做结构性改动：追加、扩容、换数据块、改长度或容量，都先问 `appendableInPlace`，答否就造一个新值，旧对象与旧块原封留给另一侧。在已有长度之内、按计划分好的位置写各自的元素不算结构性改动：并行 `each` 按位置收集时，各块写的是同一个预先定好大小的输出里各自那一格（计划保证各轮的位置不相交），这一支原地写，不复制——复制了，块写进的就是各自的副本，输出里那几格永远是初值。
- 调试构建的头里有所属线程，本线程计数的加减若来自别的线程，断言失败；`prl` 的用例另在 TSan 下跑一组。

### 2.4 与原地更新（`C-1202-95`）对齐

- **决定在计划里**：`Input`（计划证明了）、`ByArrayCount`（运行时看计数）、`Copy`。`ByArrayCount` 改名 `ByCount`：映射、集合、结构体有了计数以后，"运行时看计数"不只对数组成立（排期第 69 行"循环里对结构体字段做路径写的原地更新"正是它）。
- **运行时只经一个问法**：原地形式的算子问 `writableInPlace()`。统一之后它答"对象计数为 1，并且数据内联、或数据块计数为 1 且是 Camel 自己的、没有偏移、不是视图"；槽数组与内联数组也看计数，`shareForSecondName`（`array.cpp:1163`）里"第二个名字一律复制"改成加一。
- **分工**：`C-1202-95` 只改计划——在 `planStorageReuse`（`exec_plan.cpp:752`）为 `var` 形参与被捕获的值恢复 `ByArrayCount` 的赋值——运行时照旧问 `writableInPlace()`，不加第二份计数。它先合：今天放在数据块里的数组靠数据块计数，槽数组与内联数组靠"第二个名字一律复制"（`array.cpp:1123-1139,1163`），`writableInPlace()` 的回答已经是对的，它的验收（整量 fast+slow）不依赖本稿。本稿在 V7 把 `writableInPlace()` 背后的计数换成统一的计数；V7 之前统一的计数只供核对，不参与任何原地决定。
- **双向核对**：计划写 `Input` 的位置计数必须是 1（调试断言）；`camel inspect --copies` 的读数在 V7 前后对照，`by-count` 一栏由 0 变成非 0，`copied` 只减不增。

### 2.5 观察与核对

- `std::mem::blocks()` 的含义不变（数据块的分配、释放、存活、字节）。profile 构建的分配统计按种类分栏。
- **核对模式**（迁移期用，V7 删去）：`--gc-check` 加一个词 `counts`（已有的 `moves,poison,verify,config,mark` 同一个开关）。计数照常加减，减到 0 时不释放，只毒化负载、在 `flags` 里记"计数已归零"；不移动的标记清除照常追踪，标记完之后报两种错：被标记到却已"计数归零"的（过早释放），没被标记到却计数大于 0 的（多计，即泄漏）。每条报告带分配点，按目录汇总。追踪在这里是计数的核对器：两者对同一个堆给出同一个答案，计数才算对。

---

## 3. `std::cpp` 一侧

### 3.1 生成的程序用的句柄（拆库第 5.2 节第 1、2 样）

运行时库的公开头 `camel/core/rtdata/handle.h` 定义句柄，门面头 `camel/rt.h`（拆库 S5）转发：

- `rt::Str`、`rt::Bytes`、`rt::Array<T>`、`rt::Fn<R(A...)>`、`rt::RefBox<T>`、`rt::Map<K, V>`、`rt::Set<K>`、`rt::Error`、`rt::Foreign`：一个指针大小，拷贝加一、析构减一、移动不改计数，加减内联（第 1.2 节的三态）。解释器与 C++ 算子用同一组句柄写 C++，不另有一套。
- 下标与带位置的边界检查：`rt::at(a, i, site)` 内联比较，越界时调非内联的故障入口，用 S5 交出的故障位置类型填占位，报告与解释器逐字相同（cpp 第 6 节）。
- 更新照"返回新值"写：`a = rt::set(std::move(a), i, v, site)`；计数为 1 时原地，否则复制。
- 原生函数目标：生成的函数另有一个槽接口的入口，函数值对象的目标指向它，运行时库里的算子（如 `map`）经统一的"调用函数值"调用它；生成的代码调自己的函数仍直接调用，不经槽接口。
- 句柄与区域（第 3.3 节）放在同一个头里；头的包含闭包计入 S5 的读数。

### 3.2 元组与结构体按值，交给算子时装箱

生成的程序里元组、结构体、`enum`、`T?`、`T!` 是按值的 `struct`（cpp 第 3 节）：不可变，按值拷贝与共享分辨不出来，放在寄存器与栈上不分配。它们经槽接口交给运行时库（调模块的算子、写进槽数组或映射或 `Ref` 盒子、被运行时库里的函数值捕获、交给宿主）时，**装箱**成运行时库的元组、结构体、`Variant` 或 `T?`/`T!` 元组：分配一个对象，逐字段浅拷贝，字段里的句柄各加一。算子交回这类值时**拆箱**：逐字段取出，盒子计数为 1 时直接拿走字段、不加不减，再释放盒子。每个生成的聚合类型配一对 `rt::box`/`rt::unbox` 特化，由转译器生成。

这不算 cpp 第 8 节说的"边界上转换"。那里排除的是表示的改变——桥把数组逐元素拷进另一种容器，代价随数据的大小增长。装箱不改任何字段的表示：句柄还是那个句柄（只加一），标量还是同宽的标量，代价只随字段个数，不复制任何数组、字符串或数据块。它就是解释器表示一个元组的方式。纯数据的结构体放进纯数据元素的数组时不装箱：数据块里按字段自然对齐紧凑排列，与生成的 `struct` 的内存布局相同（转译器生成 `static_assert` 核对大小与偏移），直接拷进拷出。

建议 cpp 第 3 节表里"元组、结构体"一行的说明加一句："经槽接口交给运行时库时装箱成运行时库的对象：逐字段浅拷贝，句柄加一，不复制数据"；第 8 节"值不在边界上转换"不改。

### 3.3 静态规划与区域（拆库第 5.2 节第 4 样）

运行时库给的支持：

- `rt::Region`：一串线性分配的块。在区域里造的对象计数为 0（加减都是空操作），`flags` 标为区域对象；`reset()` 整块复位（每轮的区域），析构时整块释放（每次调用的区域）。栈上的区域是 C++ 帧里一块对齐的缓冲，满了接到堆上的块。
- 构造入口都有带区域的版本：`rt::Array<f32>::make(region, n)`、`rt::Str::concat(region, a, b)` 等。生成的代码显式传区域；没传的照常计数。
- 调试构建：区域释放时毒化内存；把区域对象写进计数的容器（区域外的对象）时断言失败。AddressSanitizer 构建里区域用 `asan_region.h` 的标注。

转译器（cpp 第 4 节）在这之上做的：

- **逃出**：一个值流到出口、被写进 `Ref`、被会离开调用的闭包捕获、交给外部持有的接口，或作为实参交给一个"结果可能持有它"的算子而结果逃出，就是逃出了本次调用。值不成环，这个分析在一张图里局部做完。"结果可能持有哪些实参"是算子记录上新加的一项事实（与"能把结果写进哪个操作数的存储"同一类，memory 第 2.2 节），默认"全部实参"，算子逐个声明得更紧。
- **放哪里**：定长的值（标量、按值的聚合）在栈上；类型里写明形状、总字节不超过 256 的数组是栈上区域里的运行时库数组（是真正的运行时库对象，交给算子时借出去，不装箱、不复制）；长度运行时才知道、不逃出本次调用、由生成的代码自己造的值，进这次调用的区域；只活在一轮里的进这一轮的区域；循环状态里的数组按计划在最后一次使用处原地写，或两块缓冲轮换；其余计数。
- **算子交回的结果照常计数**：算子不知道区域，交回的对象在最后一次使用处由移动或减一释放。
- **原地在生成时决定**：读计划的 `StorageReuse`：`Input` 生成移交加原地形式的调用（调试构建断言计数为 1），`ByCount` 生成原地形式（运行时看计数），`Copy` 生成复制形式。最后一次使用处一律 `std::move`。
- **读数**：程序退出时报堆分配的次数与字节（cpp 第 4 节），由一个编译时宏打开，测试用它断言热循环第一轮之后不再分配。

### 3.4 单线程

生成的程序是单线程的（cpp 第 4 节），没有值会被标为共享，计数的加减永远走本线程的分支：一次比较加一次普通加减，没有原子操作。

---

## 4. 删除清单

### 4.1 内核的内存层

- 分代：年轻代、幸存区与晋升（`gen.h:504-523` 的 birth、haven、cache），`forward()` 与转发位（`header.h` 的 `forward`/`forwardedAddr`、`gen.cpp:1304,1387`），年龄，`CollectorMode::Generational` 与 `--gc kind=generational`（`mm.h:76-79`）。（V1）
- 写屏障与记忆集（`gen.cpp:~296-362`、`gen.h:614`）及第 0.4 节列的 38 处调用。（V1）
- `Object::onMoved`（`base.h:82`）与各实现，`GCGraph::onMoved` 改帧里图指针（`frame.cpp:49`）。（V1）
- 值的追踪：`Object::updateRefs` 与各实现、`markPhase` 里值的部分、老年代与大对象区的清扫；`gen.cpp`/`gen.h` 余下的部分由值的分配器取代。（V7）
- 根：`RootHandle`（`root_handle.{h,cpp}`，116 处、29 个文件，改成句柄）、`registerObjectRootSet` 与 `registerExternalRootTracer`（`gen.cpp:165,225`）及第 0.4 节列的六个使用者、`FramePool::traceActiveFrames`（`frame.h:672`）、`foreign_handle.{h,cpp}` 的根与钉住两种。（V7）
- 安全点：`safepoint()` 与慢路径开关（`gen.h:183,800`），第 0.4 节列的各处调用；图空间的回收只留调用入口的一次检查（第 1.7 节）。`nativeCodeDepth`（`gen.h:187`、`fastvm.cpp:1140,1621`）、`NoCollectionScope`（`gen.h:785`）。（V7）
- 停世界：`TaskflowGcGate`（`taskflow.h:141`、`taskflow.cpp:370-440`）改成图空间回收的握手，只等调用入口。`BlockingWaitScope`、`native_kernel.h` 留给这次握手。（V7）
- 调试：`gc_debug.cpp` 里值的部分（回收前后校验、压力模式）、`poison.cpp` 对值的毒化（改由 AddressSanitizer 与核对模式），核对模式本身在 V7 随追踪一起删去。
- 数据块经终结器减计数的路径（`block.h:92-94`）。（V7）
- 数组的 `shareForSecondName` 给第二个名字复制槽数组与内联数组（`array.cpp:1163`，`ops.cpp:53-61` 的调用），改成加一。（V7）
- 继承 `Object` 的非值：帧、`GCGraph`、`Program`、`StaticFunction` 改成各自空间里的普通对象。（V7）
- `state` 模块对 `Ref` 的外部资源包装（`state/module.cpp:65-117`）与计划里 `countedHandleCode` 的特例。（V2、V3）

`growable.{h,cpp}`（图、类型、元数据三个不移动的空间）、`free_list.h`、`large_obj.h`、`bump_ptr.h`（区域可用）、`deferred.cpp`（Python 释放的队列）、`profiler.cpp`（分配统计）留下。

### 4.2 执行器与 JIT

- JIT 的安全点轮询（`mir.h:165`，`x64_backend.cpp:1629,1773`）、对象常量的重读（`:~786`）、无帧代码"期间不回收"的约定（`:467,538`）。（V1、V7）
- `nvm`、`fvm`、`prl`、宏求值器、遍驱动、循环每轮末的安全点调用（第 0.4 节）。（V7）

### 4.3 `standalone`

值表示统一以后，`standalone` 里与堆上的值有关的头没有存在的理由；删除本身由拆库 S6 做（拆库第 4.4 节），这里列出它们为什么可以删：

- `array.h`（1582 行）、`str.h`、`bytes.h`：由 `rt::Array<T>`、`rt::Str`、`rt::Bytes` 取代，表示就是运行时库的表示；`text.h`、`case_tables.h` 的字符串操作归 `str` 模块。
- `opt.h`、`record.h`、`enum.h`：按值的聚合留在生成的代码里，装箱拆箱由转译器生成的 `rt::box`/`rt::unbox` 承担。
- `fn.h`、`hof.h`：函数值是运行时库的函数值对象，目标是原生函数；`Cell<T>` 没有用处（`var` 没有单元，原则 3.5）。
- `recursive.h`：递归类型的字段是运行时库对象的句柄，释放用运行时库的工作表，不再用 `std::shared_ptr` 与线程局部的析构栈。
- `foreign.h`、`bridge.h`、`standalone_bridge.cpp`、`standalone_foreign.cpp`：值不转换，模块的算子经模块表直接调。

### 4.4 文档与测试

- `docs/technical/23_gc_runtime_lifetime.md`、`24_gc_verification_guide.md`、`36_gc_handle_rules.md` 删去（共 1209 行）；引用它们的 `docs/cli.md`、`docs/technical/README.md`、`07_jit_architecture.md`、`31_map_and_set.md`、`docs/test-plans.md`、`scripts/check-program-holders.mjs` 随之改。
- 设计文档里"值在会移动的分代堆"与"回收在安全点暂停所有线程"的说法改成本稿的说法：storage 第 7 节（"普通的值……照旧在会移动的分代堆里""碎片真成问题时，在安全点整理"与"并发"一段）、`docs/design/release/execution/scheduling.cn.md:61`、`docs/design/release/values/README.cn.md:52`、memory 第 6.2 节 `std::prl` 一行（"原子计数"改成"跨线程的值计数是原子的"）、cpp 第 3 节（第 3.2 节的那一句）。`docs/design/architecture/abstractions.cn.md:257,275,277` 若仍在用，同改；已归档的不动。
- 钉分代或追踪行为的用例：`test/plans/feat/mm/{gc_pacing,gc_poison_sweep,graph_space}.plan.toml`、`test/plans/perf/{gc,gc_tools}.plan.toml`、`collections_fuzz` 的 `--matrix gc` 一组，改写成验计数、验"退出时存活为 0"、验图空间回收的用例；`mem_blocks`、`blocks` 照旧。

---

## 5. 施工分步

每张卡一条车道各自合并、各自验收。验收一律包括：三种构建（Release、Debug、profile）在构建机上通过；快层与基线比没有新红；附 `node scripts/code-size.mjs` 的增减。读数一律新旧交替排（各 9 次，取中位），同机同构建，不在两簇读数之间断成因。

**读数程序集**（第 0.9 节的路径）：
- 小型逻辑计算：`fib_recursive`、`queens`、`permute`、`collatz`。
- 小对象分配密集：`alloc_small`、`build_tree`、`map_chain`、`binary_trees`。
- 数组与原地：`dependency_chain`（训练步）、`mlp_step`、`transformer_step`、`nbody`、`merge_sort_pure`。
- 并行：`monte_carlo_pi`（加速比）、`map_heavy`。
- JIT 常量：`jit_const`。

各在 `nvm`、`fvm`、`jit`、`prl` 中适用的后端上读墙钟、指令数（构建机 `perf stat`）、峰值常驻内存（`memory.py`）、分配次数与字节（profile 构建）。

### V0 量具与基线（第 1 周 12-11 至 12-13，区⑩）

- **内容**：读数脚本 `benchmarks/value-repr/readings.mjs`，按上面的程序集与四种读数跑，输出一页表格；用它在当时的 develop 上读出基线，`--gc kind=generational` 与 `--gc kind=mark-sweep` 各一份，写进 `internal/work/release-0-3-0/value-repr-readings.cn.md`。之后每张卡的读数用同一个脚本、写进同一页。
- **判据**：脚本在仓库；同一提交读两遍，各程序中位差在 3% 以内（量具自身稳定）。
- **依赖**：无。

### V1 值不再移动（第 1 周末至第 2 周初，区①，JIT 两行在②）

- **为什么先做**：去掉"会移动"之后，后面每张卡都可以假定指针一直有效，核对模式（V2）也建在不移动的标记清除之上；而且它单独给出"不移动"本身的代价，与"计数"的代价分开读。
- **内容**：删第 4.1 节标 V1 的各项（年轻代、转发、年龄、写屏障与记忆集、`onMoved`）；值只在不移动的标记清除堆里；JIT 的对象常量直接写地址；`--gc kind=generational` 删去，钉分代行为的用例改写（第 4.4 节）；内核 ABI 版本加一。
- **判据与读数**：读数程序集与 V0 的两份基线对照，写进读数页。这是过渡态，小对象分配密集的程序可能变慢，记录不设门槛，作为 V7 选分配器的依据；其余程序与 `mark-sweep` 基线的差在噪声内。`check-layer-includes` 不变或下降。
- **依赖**：V0。

### V2 对象头、计数与核对模式（第 2 周 12-14 至 12-15，区①）

- **内容**：
  1. 对象头换成第 1.2 节的样子（`header.h`、`base.h`），三态计数的内联加减与非内联的 `release`（工作表）；调试构建的分配点与所属线程。
  2. 每种值照第 1.3 节：容器的构造、写入、复制、释放接口自己加减子对象；元组、结构体、`Variant` 加类型指针；函数值的捕获内联；外部对象并掉控制块；新的 `Ref` 盒子种类，`state` 模块改用它；数据块的计数改成三态。
  3. 运行时库的值分配入口（`rt::make` 一类的工厂），先接在 V1 留下的不移动的堆上；带终结的对象链表与退出时的终结。
  4. 核对模式 `--gc-check counts`（第 2.5 节）。
  5. `CollectorMode` 加 `Count`：只计数、不追踪，计数归零即释放。供后面各卡在自己的范围里试跑；`writableInPlace()` 照旧读今天的计数（第 2.4 节）。
  6. 内核 ABI 版本加一。
  7. 去掉分配器前置头的那一步（S1b）有三条口径（12-14 决策者裁定，明细见第 1.2 节与"约定"两处）：区号由**空间按地址自答**、不按对象存、过渡期也不另找地方放；`isValid()` 改为"`kind` 在登记表里 **且** Debug 那 8 字节的分配标记非零"，不再读前置头的三个字段；容器自行回收（析构、`reset()`）要尺寸就问 `sizeForKind(对象)`，与清扫侧同一个权威。
- **判据与读数**：对象层的 gtest：每种值的构造、写入、复制、释放前后计数；一条一百万节点的链释放不撑栈；三态的加减与标为共享。默认模式（追踪）快层无新红，读数与 V1 的差在噪声内（只多了加减）。核对模式能在快层的语言用例上跑完并出报告（此时报告不为空，帧还没持有计数）。
- **依赖**：V1。

### V3 计划的计数行推广、帧持有计数（12-15 至 12-17，区②）

- **内容**：第 2.2 节"计划"与"`nvm` 与宏求值器"两条：`valueIsCounted` 推广，去掉 `countedHandleCode` 与 `packed` 行；帧持有计数，退出与故障展开交还；`nvm`、宏求值器、流的核心的活动帧照此；第 1.4 节的约定写进 `operator_call.h` 的注释与模块作者文档。
- **判据与读数**：核对模式下用 `nvm` 跑快层：过早释放为 0；泄漏按分配点归到目录，`kernel/`、`std/exec`、`std/nvm`、`std/macro` 的为 0，其余目录的报告交给 V6 的各卡；所有计划 `refEntriesBalance` 成立。`Count` 模式下 `nvm` 跑小型逻辑计算与小对象分配密集两组，与 V1 对照。
- **依赖**：V2；`C-1202-95` 先合（同改 `exec_plan.cpp`，它只动 `planStorageReuse`）。与流的核心 S2 同改 `exec_plan.cpp` 的不同函数，谁先合谁后变基。

### V4 `fvm` 与 JIT（12-17 至 12-19，区②的 `std/fvm` 文件组）

- **内容**：第 2.2 节"`fvm`""JIT"两条。
- **判据与读数**：核对模式下 `fvm`、`jit` 跑快层，过早释放与这两个目录的泄漏为 0；`Count` 模式下读数程序集里 `fvm`、`jit` 两列与 V1 对照，小型逻辑计算一组在噪声内。
- **依赖**：V3。

### V5 `prl` 与共享计数（12-17 至 12-19，区②的 `std/prl` 文件组）

- **内容**：第 2.3 节：跨任务交出处标为共享，共享的 `Ref` 盒子与交给宿主的值同样标；`prl` 的帧池持有计数；所属线程断言。
- **判据与读数**：核对模式下 `prl` 跑快层，过早释放与 `std/prl` 的泄漏为 0；`para` 用例的一组在 TSan 下无报告；`monte_carlo_pi` 的加速比不低于 V1；`map_heavy` 墙钟对照。
- **依赖**：V3。

### V6 算子与模块按核对报告改（12-17 至 12-19，按区分四张卡并行）

每张卡：把所辖目录的算子改成第 2.1 节的约定、分配改走 `rt::make`、`RootHandle` 改成句柄、指向图空间的值改成图持有；判据是核对模式下快层与所辖模块的计划里，分配点在所辖目录的报告为 0，所辖模块的计划在 `Count` 模式下全绿。

- **V6a** `std/builtin` 的算子与内建模块（区②，只碰 `std/builtin`，与 V4、V5 的文件不重叠）。
- **V6b** `rewrite`、`transforms`、`autodiff`（区⑦⑥）：`RuleObject`、`ProofObject` 的图持有。
- **V6c** `tiles`、`tensor`、`nn`、`onnx`（区⑤）：显存数据块的计数；`OptimizerStateObject`、`ModelValue`；`:tiles/exec` 入口不再固定或拷出输入（`docs/design/tiles-route/README.cn.md:103` 那条纪律随之删去）。
- **V6d** `graph`、`json`、`python`、`fs`、`bytes`、`str`、`re`、`time`、`random`、`env`、`math`、`ckpt`、`process`、`io`、`state`，以及 `compile/src` 里编译期的常量（区①③④⑩）：`graph` 的 `Handle` 的图持有；Python 释放的队列。
- **V6e** `src/kernel/core` 内核自己的值：`rtdata`（`tagged`、`view` 等）与 `type/composite` 里的值分配改走 `rt::make`，判据与上面四张卡相同（核对模式下分配点在 `src/kernel/core` 的报告为 0）；不是分配的那些访问、释放、统计、比较随 V7 删追踪时一并处理。与 V1/V2 同在区①，排在内核整理之后。

**依赖**：V3（帧不持有计数时，泄漏报告全是帧的噪声）。

### V7 切到计数，删去值的追踪（12-19 至 12-21，区①②）

- **内容**：
  1. 默认 `Count`；删第 4.1、4.2 节标 V7 的各项。
  2. 值的分配器换成第 1.6 节的那一个（不再需要能被清扫）。
  3. `writableInPlace()` 读统一的计数；`ByArrayCount` 改名 `ByCount`，结构体、映射、集合的原地形式接上；`shareForSecondName` 改成加一。
  4. 图空间自己的回收（第 1.7 节）：根、图持有、常量池、调用入口的握手；`GCGraphManager::sweepMarked`（`program.cpp:615`）由它的标记驱动；`context.cpp:528-535` 的根集登记改成图空间的根。
  5. 文档（第 4.4 节）。
- **判据与读数**：
  - 整量 fast+slow 无新红（改的是全部内存，与 `C-1202-95` 同一个理由）。
  - 读数程序集与 V0 基线对照，门槛见第 6.2 节第 7 条。
  - AddressSanitizer 构建跑快层的语言用例一组，无报告。
  - 退出时存活的计数对象为 0（不计数的对象除外），快层全部用例；调试构建里计划 `Input` 处计数为 1 的断言全程成立。
  - `camel inspect --copies`：`by-count` 由 0 变成非 0，`copied` 只减不增，逐处列出变化。
  - 图空间：新用例"在循环里每轮造一个新函数并调用"跑一万轮，图空间的字节有上界；"暂停期间触发图回收"一条（流的核心的 `gc_during_pause` 改写）。
  - `code-size` 读数：第 4.1、4.2 节删去的行数。
- **依赖**：V4、V5、V6a–V6d。

### V8 公开头里的句柄与区域（12-15 至 12-18，区⑧）

- **内容**：第 3.1 节的句柄、第 3.3 节的 `rt::Region` 与带区域的构造入口、调试检查、退出时的分配读数；聚合类型装箱拆箱的约定（`rt::box`/`rt::unbox` 的主模板，特化由转译器生成）；原生函数目标与它的槽接口入口。
- **判据与读数**：句柄与区域的 gtest；测试目录里一个手写的小程序，照生成程序的样子用句柄与区域、静态链接运行时库、`Count` 模式，在 AddressSanitizer 下无报告、退出时存活为 0；`camel/rt.h` 包含闭包的行数（S5 读数的一部分）。
- **依赖**：V2。带位置的边界检查用 S5 交出的故障位置类型：S5 先合则一起做，否则句柄与区域先合，边界检查随 S5 之后补一枝。

### V9 转译器的静态规划（第 3 周 12-22 至 12-25，区⑧）

- **内容**：第 3.3 节"转译器在这之上做的"各条；算子记录加"结果可能持有哪些实参"的事实，先给数组、字符串、映射的算子声明。
- **判据与读数**：`cppexec` 的 174 个程序照旧与 `std::fvm` 一致；三个以上程序用退出时的分配读数断言热循环第一轮之后不再分配；`census.sh` 列的计时程序与 S6 之后对照；`dependency_chain`、`mlp_step` 的生成程序峰值内存对照。
- **依赖**：拆库 S6。

### 5.1 先后一览

- V0 → V1 → V2；V2 之后 V3 与 V8 并行。
- V3 之后 V4、V5、V6a–V6d 并行（V4、V5、V6a 都在区②，按文件组分开，见第 6.2 节第 6 条）。
- V7 等 V4、V5、V6a–V6d。
- **拆库 S6 等 V2、V3、V6a、V6d、V8**：生成的程序在 `Count` 模式下只用对象层、句柄、内建算子与 `str`、`bytes`、`time`、`random`、`env`、`math`、`re` 这些模块的算子，这些在 V6a、V6d 之后计数就是对的；它不等 V7 删追踪。V7 晚一两天不挡 S6。
- V9 等 S6。

### 5.2 与别的车道

- **`C-1202-95`**：先于 V3 合；分工见第 2.4 节。
- **流的核心**：活动帧持有计数（第 2.2 节）；它的 S1 若已立了"回收经它追踪"的骨架，V3 改成持有计数。
- **执行语义统一**（尾调用、宏求值器并入、`taskflow` 读计划）：与 V3、V5 同碰 `macro/eval.cpp`、`taskflow.cpp`，按区排队。
- **`Program`/`GraphId` 退场**（第 3 周）：改的是函数值的目标。本稿把目标定成函数值对象里的一个指针（第 1.3 节），退场只换这个指针指向什么（`Program` 加 `GraphId` 换成图与环境表），不动布局与计数；图持有挂在新的目标上。两份规格对这一点先对齐。
- **拆库 S5**：故障位置类型与门面头；V8 的边界检查用它。
- **内核整理**（第 2 周，区①）：与 V1、V2 同区，排在 V2 之后或之前整段，不交错。

---

## 6. 风险与需要决策者定的

### 6.1 风险

1. **小对象分配密集的程序变慢。** 年轻代是指针一推就分配、整代一起丢；改成按大小分级的空闲链表加计数加减，`binary_trees` 一类的程序最容易慢。讨论记录 2026-10-20 一条写过"小型逻辑计算不得变慢"。对策：V1 先单独读出"不移动"的代价，V3、V4 读出"计数"的代价，到 V7 前有两次机会调；计划在最后一次使用处移交而不加减、算子实参借用，大部分加减本来就省掉；分配器选成熟的那一个（第 6.2 节第 5 条）。
2. **计数错了。** 少计是释放后使用（崩溃，或原地写被别人看见）；多计是泄漏，还会让原地退化成复制。对策：核对模式拿追踪当核对器，逐目录清零之后才切；AddressSanitizer；退出时存活为 0；计划 `Input` 处计数为 1 的断言。
3. **跨线程漏标共享。** 两个线程同时用普通加减改同一个计数，计数就坏了，而且不稳定复现。对策：调试构建的所属线程断言、`prl` 用例在 TSan 下跑。
4. **图空间的回收改成独立的标记。** 漏一个根，执行中的图被收走；多一个根，运行时造的图永远不收。对策：调试构建里回收的图先毒化再释放；V7 的两条图空间用例；握手等不齐就推迟，不会让执行卡住。
5. **区②在第 2 周很挤**：流的核心落地、`C-1202-95`、执行语义统一、V3、V4、V5、V6a 都在这一区。按"同区不并行"排成一列排不下。见第 6.2 节第 6 条。
6. **模块的 ABI 变了。** 对象头、`Object` 的虚函数、分配入口都变，`.cmo` 要重编；仓库外的模块要按新约定改。对策：V1、V2 各把内核 ABI 版本加一，装载时核对，不匹配给明确的诊断；模块作者文档写清三条约定。
7. **终结变早。** 外部资源在最后一个持有者放手时当场终结，今天随回收频率变化的读数会变成确定的值，几条用例的期望要改（第 1.5 节）。这是对的方向，但改期望时要逐条确认是"变确定了"而不是"漏终结了"。
8. **第 3 周前半 S6 等 V2、V3、V6a、V6d、V8。** V6d 的模块多，它若拖后，S6 可以先做只用内建算子的程序，模块算子的那部分随 V6d 之后补。

### 6.2 需要决策者定的

1. **计数的编码用三态（本线程、共享、不计数），值交给别的线程之前标为共享。** 备选是一律原子。推荐三态：别的线程可能碰到的计数都是原子的，满足 memory 第 3.1 节"并行调度器上计数是原子的"，而单线程的部分（包括生成的程序、`nvm`、`fvm`、`jit` 的全部）一次原子操作也不付。代价是交出时多一步标记、多一类要查的错（风险第 3 条）。
2. **对象头留虚表指针，容器自带类型指针。** 备选是去掉虚表、全部按种类字节分派、模块自定义的值改成外部对象加描述符（每个对象省 8 字节）。推荐留：头与今天一样大，模块自定义的值（`JsonValue`、`RuleObject` 等六种）不必改写成描述符；种类字节已经让热路径（加减、相等、打印）不必经虚函数。
3. **迁移路线：先去掉移动（V1），再让计数与追踪并行、追踪当核对器（V2–V6），最后删追踪（V7）。** 备选是一次切换。推荐分步：每一步各自可验，核对模式把"计数对不对"变成一张按目录的报告，而不是一次崩溃。代价是 V1 到 V7 之间的一周里，小对象分配密集的程序可能比今天慢。
4. **图空间的回收：自己的标记，值经图持有作根，常量池里的函数值靠追踪，运行中在调用入口握手、等不齐就推迟。** 备选是只在没有任何 Camel 代码执行时回收图（遍与遍之间、宿主调用返回之后）：简单，但在一次运行里不断造新函数的程序（运行时对未知函数求导、循环里打开 `edit`），图要到运行结束才释放。推荐前者。
5. **值的分配器用 mimalloc**（经 conan 引入，包在运行时库导出的分配与释放两个函数后面，可以换）。备选是用仓库里的 `free_list.h` 自写按大小分级的线程缓存。推荐 mimalloc：线程缓存、跨线程释放、小对象的速度都是它的长处，正是风险第 1 条要的；新增一个第三方依赖，生成的程序静态链接运行时库时也带上它（许可证是 MIT）。
6. **区②在第 2 周按文件组分开。** V3 合进计划行与帧的约定之后，V4（`std/fvm`）、V5（`std/prl`）、V6a（`std/builtin`）文件不重叠，三条并行；`exec_plan.cpp` 上的先后是 `C-1202-95` → V3，流的核心 S2 与 V3 改的是不同函数，谁先合谁后变基。推荐照此，否则 V7 落不进第 2 周末，S6 顺延。
7. **V7 的读数门槛**：小型逻辑计算一组（`fib_recursive`、`queens`、`permute`、`collatz`），指令数与墙钟都在噪声内（±3%）；其余程序几何平均不慢于基线 3%，单个程序不慢于 10%；峰值内存每个程序不高于基线，数组一组应当下降，并写明降了多少。推荐照此；超了不合并，先按读数调分配器与加减的位置。
8. **元组与结构体装箱不算"边界上转换"，cpp 第 3 节加一句说明**（第 3.2 节）。推荐照此。
9. **函数值的捕获内联进函数值对象，目标是一个指针，留给 `Program`/`GraphId` 退场去换。** 推荐照此，并请那份规格按这个布局写。

### 6.3 决策者裁定（12-07）

第 6.2 节九条照推荐定，只有第 5 条加一个条件：

- 1、2、3、4、6、7、8、9：照推荐。第 8 条由决策者在 `docs/design/release/targets/cpp.cn.md` 第 3 节加那一句。第 9 条转告 `Program`/`GraphId` 退场那份规格。
- 5：分配器经运行时库导出的分配与释放两个函数，先用系统分配器做完 V1–V3；V3 的读数里并排量系统分配器与 mimalloc，mimalloc 让小对象一组回到门槛以内才引入，经 conan 进依赖，许可证写进发布说明；没有这个效果就不引入。

## 值表示 V2：每种值怎样算出自己的尺寸（（丁）按尺寸释放） —— 旧页 `work/release-0-3-0/value-repr-sized-release.cn.md`（79 行，下文原文照搬）
V2 的口径：（丁）按尺寸释放——每种值怎样算出自己的尺寸。


## 约定（表头，先写死）

- **释放者传"载荷尺寸"**：`free(void *payload, size_t payloadSize)`，`payload` 指向值对象本身。
- **`total` 只许有一个公式、一份代码**：头文件里一个 `inline size_t totalFor(size_t payloadSize)`，
  `total = alignUp(max(payloadSize, 1), alignof(slot_t))`——**只由载荷尺寸算，不加任何头的字节**。
  **alloc 用它、free 用它、走块（`iterateAllocated` / 校验扫描）也用它**——不许 alloc 里写一遍、free 里写一遍。
- 值对象本身就是块，**块长不记在任何前置字节里**（也没有前置字节）：对象的头只放 `rc`/`kind`/`flags`/`aux`，
  它在对象自己的开头；`sizeof(Object)` 由配置决定（Release 16、Debug 24，多出的 8 字节是哨兵），`totalFor` 里没有它的项。
- **空闲链空间的块不小于它的结**：`freeListBlockBytes(p) = max(totalFor(p), 2 * sizeof(slot_t))`，这是**空间自己的下限**（一个空出来的块要装得下空闲链的结），**不改值的占位、不改 `totalFor`**，别的空间种类不因此多付。
- `kind` 在头里 ⇒ `free` 之前仍属于这个块，**释放者读 `kind` 是安全的**；只有把 `kind` 放进载荷才有生命周期问题。
- **容器自己回收时也问 `kind`**（12-14 决策者裁定）：`LargeObjectAllocator` 的析构与 `reset()` 只握着块头、手里没有载荷尺寸 ⇒ 按 `sizeForKind(对象)` 求，**与清扫侧同一个尺寸权威**，不在集合里另记一份尺寸。
- **raw 块的长度由所属空间记**：meta、perm、graph 这些空间的块里没有值、没有 `kind` 可问，块长只在分配那一刻知道 ⇒ **由所属空间自己记一份**（`free_list` 的 `allocatedSizes_` 即这个形状；perm 的 bump 空间另记一份）。记录**只在空间里一处**，不放块旁边、也不让调用方另存。"尺寸只有一个权威"约束的是**值**：值的尺寸只从 `kind` 求，raw 块的长度只从所属空间求。

## 完整性：枚举逐条对行（`core/type/base.h#TypeCode` 全 22 条 + 4 个今天仍继承 `Object` 的类 + 数据块）

| 枚举条目 | 对应表行 / 去处 |
|---|---|
| `Int32` `Int64` `Float32` `Float64` `Bool` `Void` `BFloat16` `Float16` | **不进分配器**（值在一个 `slot_t` 里） |
| `String` | 行 1 |
| `Array` | 行 3（纯数据元素）、行 4（其余元素） |
| `Tuple` | 行 5 |
| `Struct` | 行 5（非纯数据元素各成一个结构体对象） |
| `Function` | 行 10 |
| `Ref` | 行 11（盒子） |
| `Complex64` `Complex128` | 行 13 |
| `Stream` | 行 16（**新增行**，原表没有） |
| `TypeVar` `TypeFunc` `EnumHole` `Never` `Other` | **不进分配器**（编译期/辅助/无值） |
| `StaticFunction`（`compile/gir/static_function.h`，今天 `public Object`） | **不属本步**：规格说它不再继承 `Object` |
| `StaticProgramFunction`（同上） | **不属本步**：同上 |
| `GCGraph`（`runtime/graph.h`，今天 `public Object`） | **不属本步**：图不是值，进图空间（§1.7） |
| `Program`（`runtime/program.h`，今天 `public Object`） | **不属本步**：同上 |
| `mm::Block`（数据块，不是 `Object`） | **不属本步**：它自己的 8 字节头里带字节数 |
| `BytesObject`（`rtdata/bytes.h`） | 行 2 |
| `Variant`（`rtdata/variant.h`，`enum` 的载荷） | 行 6 |
| `Table`（`rtdata/collection.h`，映射/集合） | 行 12 |
| `ForeignResourceObject`（`rtdata/foreign.h`） | 行 14 |
| 模块自定义值（`JsonValue`、`OptimizerStateObject`、`ModelValue`、`RuleObject`、`ProofObject`、`graph` 的 `Handle`） | 行 15 |
| `T?` / `T!`（`tagged.h`，编码不是独立类型码） | 行 7 / 行 8 |

**对账**：`TypeCode` 22 条全部有去处；此外表里多了 5 行不是 `TypeCode` 的东西（`BytesObject`、`Variant`、`Table`、
`ForeignResourceObject`、模块自定义值）+ 1 行数据块 + 4 行"今天继承 `Object`、本步之后不再是值"的类。
**原表 16 行漏了 `Stream` 一行，这次补上。**

## 表

| # | `kind` | 尺寸从哪来 | 释放点能算出？ | 释放点是谁 / 拿得到字段？ |
|---|---|---|---|---|
| 1 | 字符串 `String` | 载荷 `u32` 字节数 + 是否指向数据块（内联 / 块指针+偏移） | 能 | `release(Object*, size)` 可读载荷；`freeBulk` 见例外 A |
| 2 | `Bytes` | 载荷字节数 + 数据块指针；`≤256` 内联 | 能（定长 + 内联字节数） | 同上 |
| 3 | 数组（纯数据元素） | 元素类型 + 元素个数 + 秩 + 形状与步长；数据 `≤256` 内联 | 能，**要经类型指针取元素大小** | 可读类型指针；例外 B |
| 4 | 数组（其余元素） | 形状部分定长 + 槽存储指针（槽存储自己带容量/个数） | 能（定长头 + 槽存储自算） | 同 3 |
| 5 | 元组、结构体 | 载荷类型指针 → 字段数；槽内联 | 能（字段数 × 槽 + 定长） | 可读；例外 B |
| 6 | `enum`（`Variant`） | 载荷类型指针、标签、字段数、槽 | 能（字段数） | 可读；例外 B |
| 7 | `T?` | 空槽，或有值是 `Tuple(1)` | 能（走元组规则） | 同 5 |
| 8 | `T!` | `Tuple(2){值,空}` 或 `{零,错误}` | 能（走元组规则） | 同 5 |
| 9 | 错误 | 定长结构体（种类名、消息、位置三个字符串） | 能（定长 + 各字符串自算） | 可读 |
| 10 | 函数值 | 目标指针 + 捕获的类型指针 + 捕获内联 | **不一定**：捕获个数/大小是否在类型里可算，要看捕获类型的编码 | **例外 C**：算不出就让这一种值的载荷自带尺寸字段 |
| 11 | `Ref` 盒子 | 内容类型 + 一个槽 ⇒ 定长 | 能（定长） | 可读 |
| 12 | 映射、集合（`Table`） | 根节点指针 + 个数；节点是 B 树节点对象 | 能（节点按 kind 定长；根对象自算） | 可读 |
| 13 | 复数 | 实部、虚部 ⇒ 定长 | 能（`kind` 直接算，不读载荷） | 定长类 |
| 14 | 外部对象（`ForeignResourceObject`） | 描述符 + 负载；描述符定长，负载由描述符定 | 能（描述符给） | **例外 E**：见下 |
| 15 | 模块自定义值 | 由子类的 `Object` 子类定 | **算不出**（基类不知道子类 `sizeof`） | **例外 D**：子类 `release` 传自己的尺寸（虚调用） |
| 16 | 流（`Stream`） | 生产者指针 + 元素类型 + 迭代状态（定长 + 类型） | 能（定长 + 类型） | 可读；例外 B（元素类型经类型指针） |

## 例外

- **A `freeBulk`：改签名带尺寸**（`freeBulk(载荷指针, 尺寸)` 成对传，或传载荷指针 + 尺寸数组）。
  理由：只给"定长类"用会留下一条隐形的类型限制；"改传载荷"要动的事件结构更多。
  **若决策者另有取法，只影响这一处。**
- **B 依赖类型指针可读**（3、5、6、16）：尺寸要经类型算；类型在 `permSpace()` 永不释放，所以值死后仍可读。
- **C 函数值捕获布局**（10）：算不出就让这一种值的载荷自带尺寸字段——正是决策者原话"那是这一种值的事"。
- **D 模块自定义值**（15）：基类算不出子类 `sizeof`，由子类 `release` 传自己的尺寸。
- **E 跨线程释放**（14）：Python 外部对象的尺寸**在分配线程算好、随队列项带过去**；释放线程不读载荷（那时对象可能已被别人看过）。

## 收益分布

- **`kind` 直接算、不读载荷**：`Ref` 盒子、复数、`Variant`、`T?`/`T!`、错误、`Table` 节点、流——**收益最大的一类**。
- **读载荷一两个字段**：字符串、`Bytes`、槽存储数组、元组/结构体。
- **经类型算**：纯数据数组、字段数依赖类型的元组/结构体/`enum`。
- **例外 10/14/15 + A**：不由这一套统一处理。

## 值表示统一：读数页 —— 旧页 `work/release-0-3-0/value-repr-readings.cn.md`（60 行，下文原文照搬）
读数页：同一量具读整组程序，一条命令打一页表。


量具是 `benchmarks/value-repr/readings.mjs`，一条命令读整组程序（规格第 5 节的程序集）并打一页表：

```powershell
node benchmarks/value-repr/readings.mjs --bin out/latest/bin/camel --repeat 9 --twice
```

它读墙钟（每程序中位）与峰值常驻内存（`/usr/bin/time -f %M`），并把每一次运行散布、以及同一构建读两遍的中位差一并打出来。

## 判据：分配次数与字节数（唯一判据）

这一节写的是"为什么这个数够用、另两个为什么不在判据里"，后来人照它复算，不必再猜门槛是从哪来的。

**分配次数与字节数 —— 唯一判据，构建机上量。**
值的分配、复制、释放就是这一系列改动本身：V 系列的每一张卡都在改"一件事分配几次、复制几次、什么时候释放"。所以判据与改动面同轴——**分配次数涨了，就是这次改动真的多做了活**。分配计数是运行时自己数的（`gen.cpp` 的小对象分配计数、`growable.h` 的每空间分配计数，经 `[camel] spaces:` 行与 profile 的 JSON 读出），**确定、与机器无关、同一份输入两次跑必然相同**，所以它能在构建机上取，且任何人都能复算。

报法（纪律）：**报绝对数，不只报倍数**；**同一程序集、同一构建、同一配置下逐条比**，逐条列 `程序 | 后端 | 分配次数 基线→本卡 | 字节 基线→本卡`。倍数与几何平均只是表尾的合计，不能替代逐条。

**墙钟：未量。** 这一格**不是参考读数、不进判据、不带负载标注**。缺的原因：**构建机不跑计时读数（负责人的硬规矩），工作站没有这条线的 Windows 构建、且不许在工作站构建** ⇒ 墙钟等某个里程碑在**工作站有了正式安装**（晋级产物装到工作站那种）**再一次性补对照**。

**指令数：读不到。** 构建机上 `perf_event_paranoid` 拒绝非特权 CPU 事件；脚本打 `not read` 与原因，不写成 0。这是宿主策略，不归我们改，也不给它另编门槛。

## 怎么取

- 程序集照规格第 5 节：逻辑 `fib_recursive`、`queens`、`permute`、`collatz`；小对象 `alloc_small`、`build_tree`、`map_chain`、`binary_trees`；数组与原地 `dependency_chain`、`mlp_step`、`transformer_step`、`nbody`、`merge_sort_pure`；并行 `monte_carlo_pi`、`map_heavy`；JIT `jit_const`。各在适用的 `nvm`、`fvm`、`jit`、`prl` 后端上跑。
- 配置：Release、Debug、profile 各一份，**三份都取分配计数**（计数是运行时自己数的，三份应逐条相同；不同就是有一档的代码路径不一样，这本身是读数）。
- 命令：`node benchmarks/value-repr/readings.mjs --alloc --twice`（不写 `--bin` 时读 `CAMEL_HOME/bin/camel`；`--alloc` 只读分配、不读墙钟）。
- 同一提交读两遍（`--twice`）：分配计数两遍**必须逐字相同**，不同就是计数本身没读对，量具直接报错退出。

## 今天的读数状况

| 读数 | 状态 | 为什么 |
|---|---|---|
| 墙钟 | 未量 | 构建机不跑计时读数；工作站没有这条线的构建 ⇒ 等装机里程碑补（见上） |
| 峰值常驻内存 | 能读，但不进判据 | `/usr/bin/time` 的 `%M`，只作描述 |
| 分配次数（每空间） | 能读 | `[camel] spaces:` 行的 `*_allocs=`、`growable.h` 的每空间计数 |
| 分配字节总数 | 部分能读 | 各空间在用/高水位字节有；"一共分配过多少字节"要 V2 的对象层计数 |
| 值的移动次数 | 读不到 | 这一版构建里没有计数器；`--gc-check moves` 已随移动本身删去 |
| 指令数 | 读不到 | 构建机 `perf_event_paranoid` 拒绝非特权 CPU 事件 |

三栏写 `not read` 是有意的：一个 0 会被读成"什么都没发生"，而这里的真相是"还没有人在数"。

## V0 基线：范围与状态

- **不再有两份基线**（`--gc kind=generational` 与 `mark-sweep` 各一份）：V1 删掉了年轻代与 `--gc kind=`，只剩一个不移动的标记清除空间。基线是**这一个堆的一份**。
- 基线必须**读在一个指定的提交上**：读数属于那个构建，不引别的车道的构建。
- **状态：未取得**。缺的是**三配置（Release/Debug/profile）的分配计数**与**工作站墙钟（待装机）**这两项——不是安静窗口。

## 冒烟读数（不是基线）

只用来证明量具能跑，不是基线：构建机上用的是别的车道已有的构建，每个程序 3 次，主机同时在跑别的车道。

| 程序 | 类别 | 后端 | 墙钟中位 s | 散布 | 峰值 MB |
|---|---|---|---|---|---|
| fib_recursive | logic | fvm | 0.212 | 11.1% | 27.8 |
| queens | logic | fvm | 0.125 | 57.7% | 35.0 |
| nbody | arrays | fvm | 1.332 | 35.8% | 93.8 |

主机负载高、次数少，散布几十个百分点；它的用处只有"量具能跑、列能出"，任何判据都不拿它当基线。

## 值表示的分配计数（V1 前后并排） —— 旧页 `reports/2026-12-10-value-repr-allocation.cn.md`（71 行，下文原文照搬）
第二张读数表：V1 前后的分配计数并排，判断堆换区域有没有改变分配行为。


这份读数的用途只有一个：判断 V1（把值堆换成区域）有没有**改变分配行为**。判据是三样数——分配调用次数、数据块数、数据块字节数——**它们是运行时自己数的，不是量出来的时间**：同一次构建、同一个程序，在任何机器上数出来都一样，所以能当判据；墙钟不能。

## 读法（这一段本身就是结论的一半）

```
camel prog.cml 'std::profile json="/tmp/a.json"' std::fvm
```

`std::profile` **要写在程序之前**、目标指向调度 pass。旧的写法是写在调度之后（`camel prog.cml std::fvm std::profile …`）：调度 pass 把程序跑完、交回一张空图，写在它后面的 `std::profile` **不会运行** —— 管线当场报

```
warning[RuntimeDiag::PassesNeverRun]: Pass 'std::fvm' answered with an empty graph,
  so 'std::profile json="…"' written after it will not run.
```

**并且不写 json**。退出码仍是 0，stdout 是程序自己的输出：把"没有文件"当成"没有分配"，就会得到一张全零的表。

**一个 0（或者一份不存在的 json）和"真的没分配"分不开。** 这正是今晚反复出现的那件事：**"读数是 0"与"没读到"需要一个自己的名字**，否则报表里就是一个假的好消息 —— 而且这一次**工具其实说了**（它报了 `PassesNeverRun`，还给了怎么办的 help），**只是没人听**。

新跑法把 `std::profile` 写在程序之前、目标就是调度 pass，profile 看见完整的图，`.allocations` 才有 `calls/blocks/bytes`（同一个 `nbody`：旧跑法**没有文件**，新跑法 `3615268 / 140000 / 24000000`）。

读数程序在 `benchmarks/value-repr/readings.mjs`。`--twice` 不是取两次平均：两次的 `{calls, blocks, bytes}` **逐条相等**才打出 "the two passes agree"，任一条不等就报错退出。

## 两张表（同一程序集、同一台工作站、同一个跑法、各两遍）

| 程序（类别 = 它为什么在这张表上） | V1 之前 `54b0835336` | 当前 `06a0731d5e` |
|---|---|---|
| fib_recursive（logic） | 2 / 0 / 0 | 2 / 0 / 0 |
| queens（logic） | 49786 / 0 / 0 | 49786 / 0 / 0 |
| permute（logic） | 2596355 / 0 / 0 | 2596355 / 0 / 0 |
| collatz（logic） | 1000006 / 0 / 0 | 1000006 / 0 / 0 |
| alloc_small（small-objects） | 7000002 / 0 / 0 | 7000002 / 0 / 0 |
| build_tree（small-objects） | 1023921 / 0 / 0 | 1023921 / 0 / 0 |
| map_chain（small-objects） | 2073602 / 300 / 9600000 | 2073602 / 300 / 9600000 |
| jit_const（jit-const） | 0 / 0 / 0 | 0 / 0 / 0 |
| binary_trees（small-objects） | 1572878 / 0 / 0 | 1572878 / 0 / 0 |
| dependency_chain（arrays） | 4013 / 2004 / 32833536 | 4013 / 2004 / 32833536 |
| transformer_step（arrays） | 10737 / 758 / 388096 | 10737 / 758 / 388096 |
| nbody（arrays） | 4655268 / 370000 / 45000000 | 3615268 / 140000 / 24000000 |
| merge_sort_pure（arrays，n=50000） | 979260 / 116963 / 10021636032 | 879276 / 66978 / 22484552 |
| monte_carlo_pi（parallel） | 10 / 1 / 400 | 10 / 1 / 400 |
| map_heavy（parallel） | 5 / 1 / 512 | 5 / 1 / 512 |

（`mlp_step` 在两棵树上都在 `test/cases/perf/mlp_step.cml:57:24` 报 `NoMatchingFunction`，读不到 —— 既有问题，不是 V1 引起的。）
（`merge_sort_pure` 的 perf plan 默认 `n=8000000`；在有移动堆的树上前两档都在 30 分钟上限被掐，所以这一行按 `n=50000` 读，两棵树同尺寸。）

## 怎么读这两张表

16 个程序里 **14 个逐字相同**。标量类程序一个数据块都不分配（`blocks`/`bytes` 都是 0），数组类里 `dependency_chain`、`transformer_step` 与两个 parallel 程序完全一致。

改动只在两行，都是"数组不再先铺一层值堆再搬进块里"的结果：

- `nbody`：调用 −1,040,000 / 块 −230,000 / 字节 −21,000,000
- `merge_sort_pure`：调用 −99,984 / 块 −49,985 / **字节 10,021,636,032 → 22,484,552** —— V1 之前那棵树读到的是"每次合并都复制整段"的旧数组行为

## 未量（如实标，不掺）

- **Release / Debug 两个配置**：未量（本轮时间全在批枝的闸上；profile 两个 sha 各两遍齐全）
- **墙钟 / 指令数**：未量（工作站无此构建；`perf_event_paranoid` 挡住指令数）
- **其余三后端**：未量（本轮只读 fvm；`--backends` 已支持，扩表是同一个脚本再跑一遍）

## 静态读数（当前树 `cbf3588f1d`）

```
check-layer-includes   50 upward includes / 33 files；7348 project includes；58 unresolved；1566 files
check-edge-kind-layer  49 calls / 7 files
check-layer-symbols    863 objects / 14177 uses / 0 findings
code-size              core 309.0k lines
```

