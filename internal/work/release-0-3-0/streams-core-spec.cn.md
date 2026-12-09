# 流的核心：施工规格

2026-12-06 深夜写、12-07 决策者裁定，供施工车道照着做。仓库 `Camel-fsh-dev`（develop 6b93e49c1a 之后）。本页不改设计，只把设计落成施工。设计有分歧或没写到的十一处由决策者裁定（第 8 节），正文已按裁定写好，施工照正文做。

**依据（冲突时以它们为准）**：`docs/design/release/streams/README.cn.md`；`docs/design/release/principles.cn.md` 2.1（流一行）、2.2（区域的出口可以是局部资源）、3.1（效应不静默消失、按依赖执行）、3.3（读与写、取消即不再被用到）、3.4（可自由安排的计算）、3.6（重复、`each` 遍历一切、`map`/`filter` 是 `loop` 加 `yield`）、3.9（故障是值、`try` 的块值是流时逐个位置转换）、3.10、5.4（流各条）；`docs/design-principles-log.cn.md` 912–925 行（12-06：流的图原生设计、效应属于还没执行的计算、资源是函数类型与流类型的一部分、取消、调试观察被动、序列函数输出跟着输入走、范围按数组算）；`docs/design/release/graph-model/model.cn.md` 第 4–6、9 节；`internal/plans/2026-12-07-release-0-3-0.cn.md`。

**用词**：*生产者*是出口为流的构造（生成器函数、体里写了 `yield` 的 `loop`/`each`）；*消费者*是迭代空间为流的 `LOOP`/`EACH`；*配方*是流在运行时的值（还没执行的计算）；*活动*是一次消费对配方的一次执行；*拉取*是消费者要下一个位置。

---

## 0. 今天的实现

### 0.1 类型 `T..`

- `StreamType` 的值就是步进函数 `() => (T, T..)?`：`src/kernel/include/camel/core/type/composite/stream.h:13-41`（类注释写明"流是值、只消费一次、靠 `tee` 共享"），`stepType()` 在 `stream.h:56-59`、`stream.cpp:45-50`。
- 流与它的步进函数互相可赋值：`stream.cpp:85-95`（`castEntersFrom`）、`101-106`（`castSafetyFrom`）、`108-128`（`assignableFrom` 收任何能被 `stepType()` 接受的函数）；反方向 `src/kernel/core/type/composite/func.cpp:529-535`（函数类型收流）。
- 数组进入流的位置：没有，`assignableFrom` 拒绝。流进入值的位置：没有检查，泛型的裸 `T` 可以绑定到流（`src/kernel/core/type/typevar.cpp:1088-1102` 的 `bindTypeVars` 不排除）。
- 解析：`src/parse/src/syntax/parser_type.cpp:58-76, 93-128`；GCT 里流不能作数组、映射、集合的元素：`src/compile/src/gct/builder_type.cpp:278-283, 1218-1222, 1254-1261`（`StreamInContainer`）。
- 其余只按结构递归、不涉及编码的：`tuple.cpp:538-544`、`base.cpp:101,168`、`retype.cpp:137-140`、`builder_refs.cpp:119,286`、`builder_handles.cpp:73`、`builder_generics.cpp:184`、`gct/types.cpp:132`。

### 0.2 生成器：前端里的状态机

- `yield` 是语句，不是表达式：文法 `retStmt : ('return' | 'yield') dataList`（`src/parse/src/syntax/parser.cpp:1317`，`src/parse/src/ast/builder.cpp:865-873`），`ExitType::Yield`（`src/parse/include/camel/parse/ast/stmt.h:32`）；GCT 里是 `makeExit(Yield)`（`src/compile/src/gct/builder_expr.cpp:77`）。
- 函数体里有自己的 `yield` 就整个改写成状态机：分派在 `src/compile/src/gct/builder_func.cpp:324`（`writesOwnYield` 374–395、`firstOwnYield` 497–520），机器是 `visitGeneratorBody`（`builder_func.cpp:524-1685`，约 1160 行）：`__gen_pc__` 记下次拉取从哪个点开始，跨 `yield` 的局部变量变成体的单元，`__gen_step__` 是一个按 `pc` 分支的 `loop`，交回 `(元素, 余下的流)?`；头部没写流类型报 `YieldRequiresStreamHead`（`builder_func.cpp:570-577`）。
- 只支持语句级、`if`、`match`、块、恰有一个状态的 `loop`（`builder_func.cpp:1055-1135`）；`each`/`find`/`race`/推导式里的 `yield` 不支持（`builder_func.cpp:1080-1088` 的内部守卫）；非生成器函数里写 `loop … do yield` 不是流（会按生成器处理并报头部错误）；漏网的 `yield` 在 GIR 报内部错误（`src/compile/src/gir/builder_control.cpp:4415-4424`）。
- 机器在 GIR 侧的配合：`__gen_step__` 的槽位 `src/compile/src/gir/builder.cpp:1189-1190, 2302-2330`、`builder.h:3117-3126`；`__gen_zero_`、`__slot_raw__` 在 `src/compile/src/gir/builder_expr.cpp:508, 521, 773-775`；`ssa_env.cpp:62`、`ssa_env.h:78, 131`；`builder_operator_writes.cpp:444`；捕获规则对 `__gen_` 闭包的豁免 `captures.cpp:259-263, 272`；`noteMachinePortOrigin`（`captures.cpp:174`，调用在 `builder_control.cpp:3356-3358, 4136-4143, 4383`）。

### 0.3 消费：`for x in s`、`operator for` 与范围

- `for x in s`（`s` 是流且循环有状态）建成一个 `while` 的 `LOOP`，状态是 `(余下的流, 是否已完, 程序的状态…)`，每轮调用一次步进函数：分派 `builder_control.cpp:3286-3301`，实现 `buildStreamLoop`（`builder_control.cpp:4002-4405`，拉取在 4205）。
- 对流调用 `s()` 就是一次拉取：`src/compile/src/gir/builder_call.cpp:2861-2870`。
- 非数组的迭代对象走 `__iter__`（`operator for`），交回流就走上面那条路：`builder_control.cpp:3168-3271`；`__iter__` 的签名检查 `builder_operators.cpp:540-555`。`Range` 的 `operator for` 是 prelude 里手写的步进闭包：`src/stdlib/prelude.cml:1207-1271`。
- `each`/`find`/`race` 的迭代空间只收数组与范围，其余报 `ComprehensionSourceRefused`：`builder_control.cpp:2599-2621`。几个 `for` 子句（`each for x in xs, y in ys`）在 GCT 里写成对内建 `zip` 的调用、先物化成元组数组：`src/compile/src/gct/builder_expr.cpp:1909-1945`；内建 `zip` 长度不等是故障（`prelude.cml:1328-1334`）。

### 0.4 "只消费一次"：线性检查、捕获、容器

- 线性检查整个文件 `src/compile/src/gir/builder_linearity.cpp`（649 行）：`readOnce` 49–62、`streamReadOnce` 120、`settleStreamLinearity` 124–615、`reportStreamLinearity` 617–648；接线 `src/compile/src/gir/program.cpp:1376-1380, 1389-1391`；违例记录 `StreamViolation`（`builder.h:1261-1287`）；`registerBuiltBody` 的去重理由 `builder.cpp:196-205`。
- 闭包捕获流：`captures.cpp:150-172` 记 `StreamCaptured`，依赖 `streamReadOnce`（`builder_types.h:233-239`）。
- 诊断：`StreamInContainer` 0x1E3、`StreamConsumedTwice` 0x1E5、`StreamConsumedInLoop` 0x1ED、`TeeHintNotPositive` 0x1EF、`StreamCaptured` 0x1FA（`src/kernel/include/camel/core/error/diagnostics/messages/semantic.h:423-440`；`src/kernel/diagnostics/registry.tsv:632-649`；`examples.tsv:258-261`；`src/kernel/core/error/diagnostics/messages/semantic.cpp:1633-1670`）；`YieldRequiresStreamHead` 0x206（`semantic.h:486`，`registry.tsv:695`）。
- "流不参与合并"：代码里没有单独的特例。今天的流来自 `FUNC`/`BIND`，合并只碰 `OPER`（`src/stdlib/opt.cml:82-84`），所以不必删代码，只需在新实现里不加特例。

### 0.5 `tee`

- `src/stdlib/stream.cml:187-273`（`tee_hint_cap`、`tee`，用 `state::ref` 盒子做缓冲）；记账算子 `tee_note`：`prelude.cml:1564-1576`、`src/stdlib/std/builtin/operators/stream.cpp` 与 `stream.h`（整两个文件）、`src/stdlib/std/builtin/executors/builtin.cpp:403`、`builtin_semantics.cpp:657-660`、`src/stdlib/std/builtin/modules/globals.cpp:2166-2194`；画像 `src/kernel/include/camel/profile/profile.h:122-140`、`src/kernel/profile/profile.cpp:214-217, 642-645, 676-684, 1334-1352`（`STREAM_TEE` 行）；宽度检查 `builder_call.cpp:3038-3062`；线性检查里认 `tee_note` 的一段 `builder_linearity.cpp:251`。

### 0.6 `merge`、`zip` 与库

- 用 `race` 写的 `merge`：仓库里没有实现（只在 12-05 的裁定里），无可删。
- `stream.cml` 全部建在步进函数上：`unfold` 31、`empty` 42、`from_array` 50、`iterate` 59、`advance` 71、`map` 83、`next_where` 93、`filter` 103、`take` 113、`scan` 126、`no_elements`/`pull_chunk`/`chunks` 139–162、`zip` 165、`collect` 181。没有 `stream`、`repeat`、`merge`、`segments`、`fold`。
- 数组版 `map`/`filter` 是推导式：`prelude.cml:1358-1368`；范围版 `prelude.cml:1151-1192`。

### 0.7 图模型：区域、出口、EACH、出口的故障行为

- 节点十种、编号不复用：`src/kernel/graph/include/camel/graph/stored_kinds.h:27-82`；区域种类 `stored_kinds.h:94-105`（`Root`…`Atomic`，9–254 空着）；视图的 `RegionKind`、`PortGroup{Normal, Context, Capture}`：`src/kernel/graph/graph_view.h:199-235`；端口组声明表 `src/kernel/graph/node_kind_table.h:50-81, 173-232`。
- 区域记录 `GCRegion`（56 字节、按字节哈希）：`src/kernel/include/camel/runtime/graph.h:550-575`，出口是 `result`；函数体的出口是图的 `exitNode`（`graph.h:627-630`，`src/kernel/runtime/region_roots.cpp:93-297`）。区域欠写时出口是 `GATE`，由 `layRegionWriteEdges` 一次铺好（`src/compile/src/gir/builder_diagnostics.cpp:427-470`）。欠下的写接成 `GATE` 的普通输入（`layRegionGate`，`src/kernel/include/camel/runtime/region_roots.h:62-69`）；决策者已定以代码为准，`model.cn.md:129,138` 与原则 3.1 里"同步前驱"的说法另行改文档，本规格的 `yield` 照代码的接法挂上去。
- `LOOP`：`GCLoopRef`（`graph.h:383-391`，形式、`iterableForm`、收集槽数，`reserved1` 空着）；读法 `src/kernel/include/camel/runtime/loop.h:1-62`（体区形参 `(x,) s1…sk`，值是最终状态）。`iterableForm` 只有 `Array`/`Interval`（`src/kernel/include/camel/core/loop_kind.h:50-53`）。
- `EACH`：`EachJoin{Collect, Keep, First, Fastest}`（`graph.h:404-444`），`GCEachRef`（`graph.h:450-469`，`reserved2` 空着）；建图 `builder_control.cpp:2543-2621`。`atomic` 在图上是 `GCRegionKind::Atomic` 区域作 `EACH` 的体（`src/compile/src/gir/builder.cpp:1993-2007`，`src/kernel/include/camel/runtime/atomic_region.h:9-22`），语义是 `EACH` 的属性，两者等价（决策者已定）；出口为流的 `EACH` 写了 `do atomic` 时，`Local` 端口照样在体区域里，`yield` 对局部资源的写不进锁集合（局部资源不在任何资源列表里）。
- 区域局部资源：图上没有任何表示（`sync` 的时间线只是同步边；`edit` 的草稿是 `open` 算子交出的句柄，`src/compile/src/gct/builder_expr.cpp:300-355`）。
- 出口的故障行为：`GraphExitBehavior{PassOn, Terminate, FaultsBecomeErrors}` 存在图标志的 4–5 位（`graph.h:238-271`，读 `graph.h:838-843`），唯一写入 `src/compile/src/gir/builder.cpp:1201`（`try` 块）；还没有执行器读它，隔离仍走 `:mark/isolate` 与 C++ 异常（`src/stdlib/std/nvm/nodevm.cpp:1055-1100`）。读取由"故障是值"车道接上（决策者已定），本规格不碰它的实现，只用 2.8 列的接口。
- 没有落盘格式：`graph_encode.cpp` 是草稿到 `GCGraph` 的内存编码，`.cmc` 只在设计里；改图的记录不必升格式版本，但要改编码、解码、复制、内容哈希四处。

### 0.8 执行器

- **nvm**：一张图一次 `call()`，按执行计划的拓扑序平铺地走（`nodevm.cpp:330-470`），分支靠 `tillPos/skipPos/mergePos/enclosingArms` 跳过，`LOOP`/`EACH` 是平铺序列上的三种事件（开始、判定、结束），由 `stepLoops` 往回跳（`src/stdlib/std/exec/include/camel/execute/loop_frame.h:559-616`），`EACH` 在 nvm 上逐轮顺序执行（`nodevm.cpp:801-814`，`startEachValue` 197、`joinEachRound` 246）。区域与外层共用一个帧；每次 Camel 调用在原生栈上递归一层（`CALL` 610–637、`FUNC` 638–713）。帧来自 `FramePool`，是后进先出的栈式分配（`src/kernel/include/camel/core/context/frame.h:410-570`）。**今天不能在区域中途暂停、以后再接着走**：走法的状态全是 `call()` 的局部变量，帧随 `call()` 返回而归还。
- **prl**：走法与 nvm 同形（同样的 `tillPos` 与 `stepLoops`，`src/stdlib/std/prl/taskflow.cpp:2395-2440`），可并行的 `EACH` 分块跑（`runEachInBlocks` 2570）。驻留执行未实现（第 3 周随"prl 只留一条路径"做）。
- **fvm**（默认后端，`test/vars.toml:3`）：按图编字节码，循环是 `LBEG/LTST/LEND`（`src/stdlib/std/fvm/bytecode.h:48-55`），也读同一个 `ExecPlan` 的循环记录；同样没有中途暂停。
- **jit**：`std::jit` 在 fvm 上把热图编成本机码（`src/stdlib/std/fvm/jit/`），不能暂停。
- 执行计划：`ExecLoop`（`src/kernel/include/camel/runtime/exec_plan.h:103-201`，`Join{Loop, Position, Keep, First, Fastest}`）；流相关的只有"返回流或闭包的 `FUNC` 打包了它的输入"（`src/stdlib/std/exec/exec_plan.cpp:920-955, 1044-1050`）。

### 0.9 其他读到步进函数编码的地方

- 去函数化：`src/stdlib/std/cxx/opt/defun/defunctionalize.cpp:818-829, 877-955, 1201, 1394-1401`。
- 求导：`src/stdlib/transforms/jvp.cpp:1839-1843, 3375-3382, 5451-5455`；`src/stdlib/transforms/transpose/members/loop.cpp:70-90, 174-380`（反向循环认 `buildStreamLoop` 的机器端口）。
- `std::cpp`：`src/stdlib/std/cpp/cpp_types.cpp:269, 312-325, 933-941`（把流写成步进函数）、`function_emitter.cpp:1472-1475`（注释，循环只有数组与区间两种）。
- 不涉及流：onnx、tiles、调试器打印、Python 绑定、fs/io/time/random。

### 0.10 测试、计划与文档

- 用例：`test/cases/compile/stream/` 96 个、`test/cases/modules/stream/` 3 个、`test/cases/opt/defun/stream_pull.cml`、`test/cases/compile/var_closure/ok_generator_body_is_not_a_program_closure.cml`；计划 `test/plans/feat/compile/stream.plan.toml`（118 条）、`feat/modules/stream_library.plan.toml`、`feat/opt/defun.plan.toml`、`feat/opt/splice_place.plan.toml:80-110`（用 `tee_result_is_tuple`）、`feat/trans/jgir.plan.toml:82-108`（用 `stream_pull`）、`perf/compile/stream.plan.toml`、`feat/parse/golden/ast_hashes.txt`。
- 只验行为、换实现后应原样通过的：`generators_*.cml`（25 个，含 `generators_early_stop.cml`，它正好钉住"拉取之后的语句等下一次拉取"）、`yield_*`、`interval*`、`range_*`、`composition*`、`type_alias*`、`type_as`、`type_function_of_typeof*`、`type_impl_signature`、`operator_for_user_type`、`prelude_*`、`comp_*`。
- 钉住步进函数编码或"只消费一次"的（第 5 节逐个处理）：`arm_error_keeps_its_diagnosis`、`arms_consume_once`、`capture_stream`、`consumed_in_loop`、`consumed_twice`、`for_consumes`、`for_loop`、`generic_stream`、`loop_state_consumes`、`map_three_owners`、`operator_for_needs_a_stream`、`operator_for_not_a_plain_function`、`probe_pull_type`、`pull_order`、`step_value`、`step_value_signature`、`tee_*`（8 个）、`tuple_stream`、`two_loops_consume`、`type_signature`、`while_effects`、`unfold`、`generators_shapes_consumed`、`range_step_consumed`、`type_in_container`、`type_in_collection`、`generators_loop_body_without_next_state`，以及 `opt/defun/stream_pull.cml`。其中 `unfold`、`while_effects`、`pull_order` 验的是行为（条件先于拉取判定、拉取的先后），换写法保留；`type_in_container`、`type_in_collection` 保留、只改诊断理由。
- `probe_unwrap_nullable`、`probe_var_null` 是设计状态机时量的语言探针，与流无关，交测试整理车道移出本目录。
- 文档（第 9 区，随各步改）：`docs/language/{04_execution_model,06_expressions,07_statements,08_top_level_and_grammar}.md` 与 `en/` 同名、`docs/stdlib-reference.md`、`docs/reference/camel-for-ai*.md`、`docs/diagnostics.md`、`docs/design/io-concurrency-streams/plan.cn.md`（旧计划，归档）。文法块由 `scripts/check-grammar.mjs` 从解析器生成，不手改。

---

## 1. 图上

原则：不新增节点种类、不新增边的种类。对图的改动只有第 1.1 条（区域的局部资源可以作出口）；第 1.4、1.5 条是同一个 `LOOP`/`EACH` 上已有端口组与区域的推广，列出来请决策者一并过目（第 8 节 D1、D8）。

### 1.1 局部资源端口与出口

- **每个出口为流的构造恰有一个局部资源端口**：新增端口组 `Local`（`PortGroup::Local = 3`，与 `Normal`、`Context`、`Capture` 并列），组里恰一个 `PORT` 节点，类型就是出口的流类型 `T..`。它就是原则 2.2 说的"区域自带的局部资源"。
  - 生成器函数（以及值是流的 `try` 块、lambda）：端口在区域 0，是图的一个端口（`GCGraphNativePayload` 加一项 `localPort`，`graph.h:598-632`；视图上 `ports(PortGroup::Local)`，`graph_view.h:363`）。函数签名不变（`(n: int) => int..`），这个端口不是形参，调用处不给实参。
  - 出口为流的 `LOOP`：端口在循环体区域，排在该区域现有形参（元素、状态、轮次）之后；条件区域没有。各轮的体区域读到的是同一个资源。
  - 出口为流的 `EACH`：端口在体区域，排在元素、下标之后；各轮读到的是同一个资源。
- **出口就是这个资源**：
  - 函数图：区域 0 的出口 `GATE` 的数据输入是局部资源端口，欠下的写（含各个 `yield`，下一条）照旧挂在这个 `GATE` 上（`layRegionWriteEdges` 不改规则，只多认一种资源）。图的出口类型是 `T..`。
  - `LOOP`/`EACH`：节点的值就是它体区域局部资源上依次写入的那一串，节点的值类型是 `T..`。节点是不是出口为流，由体区域有没有 `Local` 端口决定（结构上看得见，不另存标志，原则 2.3）。体区域自己的结果不变：`LOOP` 仍是下一轮的状态，`EACH` 的体值是 `void`。
- **可以带状态**：出口为流的 `LOOP` 照常有循环状态（`loop acc = init for x in xs do { let a = f(acc, x); yield a; a }`），状态只在轮间传递，循环结束时的最终状态不交出（要它就由另一个消费者从流算出来）。

### 1.2 `yield`

- `yield e` 建成一个普通的 `OPER`：算子 `std:op/yield`（URI 前缀跟随第 1 周"核心算子 URI 改 `std:op/`"那一项的结果），签名 `func yield::<T>(out: T.., x: T) => void`，声明为写它的第一个输入（与句柄形参上的写同一种声明，原则 3.3"句柄类型"一条）；第一个输入接局部资源端口，值是 `void`。
- 它是写，所以现有规则直接给出全部先后：同一端口上的两次 `yield` 按书写顺序连顺序边（`orderEffectsOnOneResource`，`program.cpp:1385`）；在 `sync` 块里照常上同步链；写在分支臂里就是有条件的交出；作为欠下的写挂到所在区域的出口 `GATE`，所以有 `yield` 的臂、内层循环本身也是对这个资源的写，层层挂到构造的出口。
- 局部资源只活在构造里：它不进函数的资源集（与 `sync` 的时间线相同，原则 3.4），推断资源时把 `Local` 端口上的访问剔掉。出口为流的 `LOOP`/`EACH` 节点从外面看不写这个资源。
- **`yield` 交给谁**：最内层"出口是流"的构造——出口类型写成流的函数，或被当作流使用的 `loop`/`each` 表达式（值被用在一个位置上，而不是只作语句）；只作语句的内层循环不截住它，`yield` 的第一个输入就接外层构造的端口（内层读祖先，`model.cn.md` 5.4）。见 1.7 的建图规则。

### 1.3 迭代空间是流（消费者）

- `LOOP`、`EACH` 的迭代空间端口照旧，类型可以是 `T..`；不加节点，不加负载字段：迭代空间是不是流从输入的类型读出（`iterableForm` 仍只区分数组与区间对，流不进这个枚举）。
- 删掉 `buildStreamLoop` 那种"`while` 加机器状态"的建法：`for x in s` 就是迭代空间为 `s` 的 `for` 形式 `LOOP`，与遍历数组同形；`for … while c` 照旧"每轮先判断条件、再取下一个元素"。
- `EACH` 的迭代空间可以是流：元素每到一个开一轮，下标是元素在流里的位置（原则 3.6）；`find`、`race` 同。

### 1.4 元组作迭代空间（zip）

- `loop for (x, y) in (a, b)`、`each for (x, y) in (a, b)`：迭代空间端口组从"一个"推广成"一个或几个按位置配对的序列"（`EACH` 今天已经是这样声明的，`stored_kinds.h:62-64`；`LOOP` 的 `Iterable` 组从 1 个改成 1 个以上，`node_kind_table.h:209-218`）。每个分量按它自己的类型取元素（数组、范围按下标，流拉取），**任一边结束就结束**（原则 5.4）。
- 元组字面量作迭代空间时，各分量直接接到端口组；迭代空间是一个元组类型的值（`let p = (a, b); loop for (x, y) in p`）时，前端用取成员的算子拆成分量再接。
- 今天 `each for x in xs, y in ys` 先物化 `zip(xs, ys)` 的做法删掉（连同逗号写法一起删，第 8 节 D8）。

### 1.5 `each … by`

- **键区域**：新增区域种类 `EachKey`（`GCRegionKind` 取 9，视图 `RegionKind` 取 7），属于 `EACH`；形参是这一份元素（按模式拆好的名字），结果是键。几条序列关联时（元组加 `by`），每条序列一个键区域，`index` 是第几条（与 `Arm` 的 `index` 同用法）。
- **体区域的形参**：键，然后每条序列一个子流端口（类型 `E_i..`，按原来的先后）。模式里除键以外的名字是子流上的投影：前端在体里建成 `loop for e in sub do yield e.field` 一类的投影流（融合遍会消掉），所以 `each for (u, amount) in events by u` 的体里 `amount: int..`。
- **汇合**：体里写了 `yield`，`EACH` 出口为流（1.1），各键之间按到达交错；没写，按键收成映射 `Map<K, V>`——汇合方式仍是 `Collect`，"按下标收成数组"在分组上的对应就是"按键收成映射"，由有没有键区域决定，不加 `EachJoin` 的值。
- `by` 只跟 `each`（原则 5.4）；`loop`、`find`、`race` 写 `by` 是编译错误 `ByOnlyWithEach`。

### 1.6 良构与编码

提交检查（`model.cn.md` 第 9 节）加四条，在现有检查的同一处实现（`src/kernel/graph/consistency.cpp` 及提交的校验入口；第 2 周"五套校验合成一个入口"的车道若先合，就加在合成后的入口）：

1. `Local` 端口只出现在：出口类型为流的图的区域 0；值类型为流的 `LOOP`/`EACH` 的体区域。每处恰一个。
2. `Local` 端口的读者只有：`std:op/yield` 的第一个输入；区域 0 的出口 `GATE` 的数据输入。它不能被传给别的节点、不能被捕获、不能离开它的构造。
3. `std:op/yield` 的第一个输入必须是它所在区域或某个祖先区域的 `Local` 端口，且两者之间不隔着另一张图（图之间本来就没有节点引用，原则 2.2，这条由此自动成立）。
4. `EachKey` 区域只属于 `EACH`，个数等于迭代空间的序列数，结果类型在几条序列之间相同。

编码：`graph_encode.cpp`（草稿到冻结图）、冻结图读回草稿、`draft_clone.cpp`、内容哈希（`block_form.cpp`、`GCGraph::nodeContentHash`）都要带上 `localPort` 与 `EachKey`。没有落盘格式，不涉及版本号（0.7 末条）。

### 1.7 建图规则（前端）

- `yield e` 改成表达式（值 `void`），可以写在 `do`、`then`、`else`、`=>` 之后与块里任何语句位置（`loop for x in xs do yield f(x)`、`if p(x) then yield x`）。文法：`yieldExpr : 'yield' expr`，从 `retStmt` 里拿掉；`return` 只剩一种。
- 哪个构造是生产者：
  - 函数（含 lambda）：头部写了流类型且函数体（不含其中的 lambda 与 `try` 块）里有交给它的 `yield`。头部写流类型而体里没有 `yield`，函数就是普通的、交出一个流值的函数（`func pass(s: int..) => int.. { s }`）。体里有交给它的 `yield` 而头部不是流：`YieldRequiresStreamHead`（保留）。
  - `loop`/`each` 表达式：体里有交给它的 `yield`，且它的值被用在一个位置上（绑定、实参、返回值、块的值、另一个构造的迭代空间、元组的分量）。
  - `yield` 往外找的路上遇到图的边界（lambda、`try` 块、`view`/`edit` 块）而那个块本身不是生产者：编译错误（第 8 节 D4）。
  - 只作语句的 `loop`/`each` 不截住 `yield`；外面也没有生产者：`YieldOutsideStream`。
  - `yield` 写在 `while` 条件、`each … if` 条件、`by` 的键表达式里：编译错误 `YieldInCondition`。
- 生产者的元素类型：头部写了就是头部的；`loop`/`each` 表达式没有期望类型时，取各 `yield` 操作数类型的公共类型（`StreamType::unify` 的元素规则），有期望类型（`let s: f32.. = …`、实参位置）时按期望类型检查。
- `return` 在生产者里与别处同义（原则 3.9：给出它所在的块的值，不从更外层退出；第 8 节 D5）。生产者函数体的值是 `void`，所以函数体最外层的 `return` 不带值，带值是编译错误（`ReturnValueInStream`）；写在循环体或臂里的 `return` 照常给出那个块的值（如循环的下一轮状态），不结束流。流在体走完时结束；要提前结束，写在循环头的 `while` 里。
- 局部资源端口与 `yield` 的连线由前端在建图时一次铺好（与 `try` 的出口行为一样，图上是事实，遍不再推导）。

---

## 2. 执行

nvm 是参考实现，先做；其余后端见 2.10。

### 2.1 运行时的流值：配方

流的值是**配方**（还没执行的计算，与函数值同类，原则 5.4"效应属于还没执行的计算"）。新增一种运行时对象 `Stream`（`src/kernel/core/rtdata/stream.{h,cpp}`，受 GC 追踪），三种形态：

- `RegionStream`：生产者的一份配方——图（版本）、构造（整张图，或图里某个出口为流的 `LOOP`/`EACH` 在执行计划里的下标）、所在程序、捕获的值（见 2.3）。配方不记激活：活动的父激活是拉取它的那次激活（2.8）。
- `SequenceStream`：数组或范围进入流的位置时的值（1.4、第 3 节"数组可进入流的位置"）——持有那个数组或范围本身。
- 原生来源不另设形态：`time::ticks` 用 `until` 加 `yield` 写成生成器，`fs` 的逐行读用读算子加 `yield` 写成生成器，都是 `RegionStream`。

**定义一个流不执行任何东西**：创建配方只复制捕获的值。

### 2.2 活动与拉取协议

- 一次消费（一个消费者 `LOOP`/`EACH` 开始遍历）从配方开出一个**活动**；扇出时各开各的（2.6）。
- 拉取：`PullResult next(Activation&)`，三种回答：`Element(slot)`、`End`、`Fault(…)`（故障是值落地之前，`Fault` 就是今天那样抛 C++ 异常）；另有 `Pending`（这次拿不到，但流没完），只在 `each … by` 的路由（2.9）用到。
- 共享代码放在 `src/stdlib/std/exec/`（`include/camel/execute/stream_runtime.h` 与 `stream_runtime.cpp`）：配方的创建、活动的开关、`SequenceStream` 的拉取（下标加一）；`RegionStream` 的拉取调用后端提供的"恢复"（2.3），后端不提供时用 nvm 安装的参考实现（与 `graphCaller` 同一种安装方式，`nodevm.cpp:1173-1202`）。
- 消费者一侧放进 `loop_frame.h`：`loopBegin` 对流迭代空间开活动、存到 `ExecLoop` 新增的游标槽；`loopTest` 拉取，`End` 就结束循环，`Element` 绑到这一轮的元素端口；循环结束、出故障或被放弃时关掉活动（`giveBackOpenLoopsOfEveryFrame` 一并关）。nvm、prl、fvm 都经 `stepLoops`/`LBEG-LTST-LEND` 读同一份 `ExecLoop`，所以消费者一侧三个后端一次就有。

### 2.3 可暂停的区域帧（nvm）

- **把走法变成对象**（第 7 节 S1）：`NodeVMSchedPass::call()` 里一次走一张图的全部局部状态——计划、帧、当前位置 `i`、`tillPos/skipPos/mergePos/enclosingArms`、`resumedLoop`、`groupDeferred`、尾调用帧——收进一个 `NodeWalk` 结构；主循环改成 `run(NodeWalk&)`，返回 `Done(value)`、`Yielded(value)` 或 `Blocked`。普通调用就是"建一个走法、跑到 `Done`"，行为不变。
- **活动 = 自己的帧 + 自己的走法**：
  - 整张图的生产者（生成器调用）：从配方里的实参、上下文实参、闭包建一个新帧，走法覆盖整张图的拓扑序。
  - 图里的 `LOOP`/`EACH` 生产者：建一个与这张图同布局的新帧，把配方捕获的槽位抄进去，走法只覆盖这个构造在计划里的那一段（`ExecLoop` 的 `begin` 到 `position`），带着它自己的循环事件。
  - 活动的帧不能来自 `FramePool`：池是后进先出的（`frame.h:410-570`），而暂停的生产者比之后开的帧活得长。活动帧单独分配、由 `Stream`/活动对象持有、GC 经它追踪（第 8 节 R2）。
- **`yield`**：nvm 把 `std:op/yield` 当作解释器自己处理的算子（在 nvm 解释节点的主循环里与其它由解释器自己处理的算子同一处判别）：记下值，位置推进到下一个节点，`run` 返回 `Yielded`。下一次拉取从这里接着走，分支与循环的状态都在走法对象里。
- **走到构造的末尾**（`LOOP` 结束、图的出口）返回 `End`。区域 0 出口 `GATE` 的值（局部资源端口）不交给任何人。
- **`yield` 是生产者里效应的分界（第 8 节 D2）**：按书写顺序，写在一个 `yield` 之前的写在这个元素交出之前都做完，写在它之后的写等下一次拉取才做；消费者不再拉取，它们就不执行（不再被用到）。图上由前端铺顺序边：每个 `yield` 排在生产者里书写在它之前的写之后、书写在它之后的写之前（与同一资源上的写按书写顺序相连是同一种边）；纯计算不受约束，可以随意安排。`sync` 与否结果相同。于是消费者在第 k 个元素后停下时，执行了哪些效应只由书写决定，与计划怎么排无关；这也正是原则 5.4"`yield` 之后的语句在消费者处理完这个元素之后才执行"。
- **生产者里不做尾调用**：出口为流的区域没有"尾位置"（出口不是值），计划不给它标尾调用。
- **递归**：每次拉取在原生栈上嵌套一层（消费者的 `loopTest` 调到生产者的 `run`），计入与调用同一个递归上限（`requireRecursionRoom`，`nodevm.cpp:283-292`）；递归的生成器（`loop for x in walk(t.left) do yield x`）就是活动套活动。

### 2.4 外层遇到出口为流的构造

- 外层的走法走到出口为流的 `LOOP`/`EACH` 时不执行它：从 `begin` 直接跳到 `position`，在节点的槽里放一份 `RegionStream` 配方。计划为每个这样的构造预先算好"捕获的槽位"：构造里（含嵌套区域）的节点从构造外读到的全部数据输入的槽位（原则 3.1"循环作为一个整体用到循环体从外面读的所有值"）。拓扑序保证它们在 `position` 之前都已算好。
- `FUNC`/`CALL` 的被调图出口为流（计划上的标志，从图的 `localPort` 读出）时不调用：在调用节点的槽里放配方（被调图、实参、上下文实参、闭包）。`CALL` 在运行时看函数值的图。
- 配方持有它捕获的值：对"按引用计数的原地更新"（`C-1202-95`）而言，这是一次额外的持有——`exec_plan.cpp:920-955` 的 `packsItsInputs` 对返回流的 `FUNC` 已经这样算，推广到出口为流的 `LOOP`/`EACH`。

### 2.5 只有可自由安排的轮次可以先跑

- nvm、fvm、jit **严格按需**：只在拉取时往前走，不预取、不缓冲。这就是参考语义。
- 先跑（预取、流水、缓冲）只在 prl 的驻留执行里做（第 3 周），条件是生产者的一轮可自由安排：纯、不读本程序里被写的资源、不出故障、已知终止（原则 3.4）。判据用现有的谓词（`src/kernel/facts/include/camel/facts/arrangeable.h`），对生产者的体区域整体问一次。来源的读取是读，可自由安排时可以预取。带效应的轮次只在被要求时跑。本规格只定接口：驻留执行读配方、按 `ExecLoop` 的流标志决定哪些段可以先跑；不在第 1、2 周做。

### 2.6 扇出

- 一条流被几处消费，每处开自己的活动、各驱动一遍生产者，效应各在各的位置（原则 5.4）。实现上什么都不用加：配方是值，几个消费者各自 `loopBegin`。
- 纯的流**可以**共享一次执行：nvm 不做；合并公共子表达式把两份相同的配方合成一份是允许的（定义是纯的），但两个消费者照样各执行一遍。真正的共享（一个活动、带缓冲地喂两个消费者）留给 prl 的驻留执行，条件同 2.5。
- 带效应的流要只执行一次，程序显式 `->collect` 或用库函数共享（今天没有这样的库函数，不在本规格）。

### 2.7 效应在消费处

- 生产者的效应发生在消费处：配方创建时什么都不做；消费者每次拉取驱动生产者，生产者里的写在那一刻发生。
- 在图上：出口为流的构造与调用生成器的节点，在它所在的函数体里不是写（定义一个流不执行效应）；消费者节点（迭代空间是流的 `LOOP`/`EACH`）按流类型上的资源算作对那些资源的访问，在函数体里与别的效应按书写顺序排（原则 3.3）。
- 流类型上的资源（`T.. uses fs`）由"资源纳入类型"车道给 `StreamType` 加上（第 7 节 S5）。在那之前的过渡：消费者按写"全局"资源对待（原则 3.3"没写资源的原生算子按写全局对待，最多少优化，不会算错"），生产者的效应不记在定义处。

### 2.8 故障

- 生产者出了故障，流在**还没交出的第一个位置**以这个故障结束：活动的 `next` 回答 `Fault`，之后不再拉取。消费者读这个位置的那一轮照依赖得到故障值（原则 3.9），之后照常沿依赖传。一轮里已经交出的元素不受影响（`yield` 不依赖这次故障时它的元素已经交出）。
- `try` 块的值是流：`try` 块的图出口类型是 `T..`、出口行为是 `FaultsBecomeErrors`。调用这张图得到的配方外面套一层：拉取时，起源在块里的故障变成这个位置上的错误元素，然后 `End`；值的类型 `T!..`（原则 3.9"块的值是流时逐个位置转换"）。
- "起源在块里"按激活判定（第 8 节 D6）：活动是**拉取它的那次激活**衍生出来的，与调用函数值时被调者的激活是调用处的子激活同一条规则（流是还没执行的计算，消费就是调用）。所以 `try { sum(s) }` 收住 `s` 的生产者在求和时出的故障；块的值是流时，块替它的消费者拉取（逐个位置转换就发生在这里），所以 `let s = gen(x); try { s }` 与 `try { gen(x) }` 同义。配方捕获的值本身已经是故障的（例如 `x` 在块外就出了故障），故障照旧起源在外面、往外传。这样定义一条流（纯、什么也不执行）放在块里还是块外不改变含义，遍可以随意移动它。
- 故障是值落地之前：拉取里的故障照今天抛异常；落地之后改成 `Fault` 回答（第 7 节 S6）。
- **与"故障是值"车道的接口**（出口故障行为的读取归那条车道，本规格只用不写）：
  1. 故障值的表示与"沿依赖传"——活动的 `next` 回答 `Fault` 时交出的就是它，消费者把它绑到这一轮的元素端口；
  2. 子图出口按 `GraphExitBehavior` 处理故障的那一处（执行器里"一张图的一次激活结束"的位置）——活动走到 `try` 块图的出口、或在途中带着故障停下时，同样经过这一处，由它决定"变成错误元素"还是"往外交"；流这边只负责把结果放到流的这个位置、随后 `End`；
  3. 激活的父子关系——活动开出时登记它的父激活是拉取它的那次激活（消费者所在的激活；块的值是流时是这个块的激活），与调用函数值时被调者挂在调用处同一条规则（第 8 节 D6）。
  三项都由那条车道提供；流这边不另判出口行为，也不另记故障的起源。

### 2.9 出口为流的 `EACH`、`each … by`

- **出口为流的 `EACH`（`merge`）**：活动里有一组"轮活动"（每轮一个走法与帧，帧是 `EACH` 活动帧的拷贝再绑上这一轮的元素与下标）。拉取时轮转地恢复活着的轮：交出元素就返回它（这一轮排到队尾）；一轮走完就丢掉；没有活着的轮就从迭代空间再开一轮；迭代空间也完了就 `End`。活着的轮数不超过窗口 `W`（nvm 取 64，常量写在实现里，不是语义）。于是 `merge(a, b)` 在 nvm 上是 a、b 交替，无限流上也公平。
- **迭代空间是流、出口不是流的 `EACH`**：nvm 上逐个拉取、逐轮顺序执行，按汇合方式收（`Collect` 下标即位置；`First` 命中即停；`Fastest` 在顺序执行里就是第一个交出非空的轮）。
- **`each … by`**：活动里有路由与各键的队列。拉取时：先恢复有输入可读的轮活动，交出就返回；某一轮的子流读空了（`Pending`）就记为等待；所有轮都在等，就从源头拉一个元素、算键（运行键区域）、放进这个键的队列（新键开一轮）；源头 `End`，各队列关上、把等待的轮跑完。体里没写 `yield`：跑到源头结束，按键收成映射（键按首次出现的先后插入）。几条序列关联（co-group）：各源轮流拉，键区域按 `index` 选；某一边没有这个键时它的子流为空。
- 子流的"读空就暂停"是走法的第二种暂停：轮的走法停在消费子流的那个 `LOOP` 的判定位置，返回 `Blocked`，下次从同一位置再判定（2.3 的 `run` 已经留了这个回答）。

### 2.10 其他后端

- **prl**（第 2 周）：消费者一侧经 `stepLoops` 已经有了；生产者用 nvm 的参考恢复在调用线程上走（单线程、协作式，与 nvm 同语义）；可并行的 `EACH` 分块（`runEachInBlocks`）不对出口为流的 `EACH` 用。驻留执行、按需与先跑、真正的共享在第 3 周的单一路径里做，读 2.5、2.6 的接口。
- **fvm**（默认后端）：第 2 周先用参考恢复跑生产者（生产者的节点由 nvm 的走法解释，消费者与其余代码仍是字节码），保证默认后端上所有流程序能跑；外层的字节码要能"跳过构造、造配方"（`compile.cpp` 加一条造配方的指令）、调用出口为流的图时造配方。之后（第 7 节 S8）做字节码自己的暂停：`YIELD` 指令保存 `pc` 并返回，活动持有帧与 `pc`。
- **jit**：含生产者或流迭代空间的图不编本机码，留给 fvm 解释（`jit` 现有的不编条件处加一条）；读数里报告有多少图因此不编。
- **`std::cpp`**、**onnx 导出**、**tiles/GPU**：0.3.0 拒绝没融合掉的流（出口为流的构造、流迭代空间、流类型的值），诊断点名图里的构造（原则 9.1"处理不了的构造，拒绝并点名"）；`cpp_types.cpp` 里把流写成步进函数的两处改成拒绝。融合掉的流是普通循环，照常导出。
- **求导**（`jvp`、`transpose`）：0.3.0 只处理融合掉的流（普通循环）；出口为流的构造与流迭代空间拒绝并点名。穿过流求导（原则 5.4 末条）不在本规格（第 8 节 R7）。

---

## 3. 类型

- **`T..` 不再是函数**：删 `stepType()` 与流和步进函数之间的一切可赋值、可转换（`stream.cpp:85-128`、`func.cpp:529-535`）。`T..` 只接受 `T..`（元素类型相同，不做元素上的协变），以及下面"可进入流的位置"的两种。
- **资源**（S5，与"资源纳入类型"车道接口）：`StreamType` 像 `FunctionType` 一样带资源签名（`src/kernel/include/camel/core/type/composite/func.h:64-65, 184-187` 的同一套 `sem::ResourceSignature`）；类型同一性包括资源；不写子句即资源变量，按实例化填上；资源少的可用在资源多的地方。写法 `T.. uses fs`；推断：生产者的资源（剔掉局部资源）就是它交出的流类型的资源。
- **数组与范围可进入流的位置**：`E[n, …]` 可以放在要 `E'..` 的位置（`E'` 是沿第一维取出的元素，与 `for` 遍历数组同一规则），`Range` 可以放在要 `int..` 的位置；前端在那里插一个装入节点，就是显式写 `->stream` 得到的那个节点：库函数 `stream` 声明为核心算子 `std:op/stream`（纯、不会故障，值是 `SequenceStream`），隐式进入与显式 `->stream` 是同一个节点、同一条规则，与值进入 `T?` 的装入同一种做法（原则 2.1"每进入一层一个装入节点"；第 8 节 D3）。没有终点的范围进入流的位置是一条无尽的流（第 8 节 D9）。重载选择：数组实参优先选数组形参的重载，装入是比精确匹配弱一级的转换——"序列函数两个重载"车道靠这一条选版本。
- **流不能进入值的位置**（新诊断 `StreamInValuePosition`，错误）：凡是期望类型已知、又不是"含流的类型"的位置——值类型的形参、类型参数 `T` 本身（`bindTypeVars` 把类型变量直接绑到流类型时拒绝，`typevar.cpp:1088-1102`；变量作为 `T..` 的元素不受影响）、运算符的操作数、`==`、打印、`constas`、`#macro` 的编译期值。消息点出位置，提示 `->collect` 或写 `loop`。所以 `println(s)` 是编译错误。
- **能放流的位置**：形参与返回值（`func pass(s: int..) => int..`）、`let`/`var` 名字、元组与结构体的字段、循环状态、分支的两臂、`T..?`、迭代空间。数组、映射、集合的元素不能（`StreamInContainer` 保留，理由改成"个数是动态的，需要动态个数时用按键分组"）。
- **lambda 不能捕获流**（`StreamCaptured` 保留，理由改成"流是区域的输入，要用就作为参数传入"）；连带：部分应用 `f<s>` 把流放进上下文实参也是捕获，同样拒绝。出口为流的 `LOOP`/`EACH` 读外层的流不是捕获（区域直接读外层值），照常可以。
- **生成器头部**：`YieldRequiresStreamHead` 保留。新诊断：`YieldOutsideStream`、`YieldInCondition`、`YieldCrossesGraphBoundary`、`ReturnValueInStream`、`ByOnlyWithEach`、`ByKeyNotInPattern`、`ByKeyReadsOutsidePattern`（键表达式只能用模式里的名字）、`CoGroupKeyNotShared`（元组加 `by` 时键名要在每一边的模式里出现）、`IterationSpaceNotSequence`（元组迭代空间的分量不是序列）。编号接在 `registry.tsv` 现有最大号之后，`semantic.h`、`semantic.cpp`、`examples.tsv` 同步，每条配一个用例。
- 删除的诊断：`StreamConsumedTwice`、`StreamConsumedInLoop`、`TeeHintNotPositive`（号码不复用）。
- `try` 的值：块值是 `T..` 时 `try` 的值是 `T!..`（S6）。

---

## 4. 融合遍

含义本来就按融合后的循环定义，所以融合是保持含义的改写，遍只需说明它认得哪些形状；认不得的留着，由暂停帧执行。

- **位置**：`std::opt` 的一步（12-05 裁定"`std::opt` 是多个底层优化遍的调度集合"），排在内联之后（生成器调用要先看得见）、合并公共子表达式与删死代码之前；遍的前提只是图的性质，执行器不插它。用什么写见第 8 节 D7（图内核原语 `graph::fuse(consumer: Node) => Node?` 放在 `graph.cml`，与 `inline`、`outline` 同类；找候选、决定融不融的驱动用 Camel 写进 `opt.cml`）。
- **候选**：消费者是 `for` 形式的 `LOOP`（含出口为流的 `LOOP`，即链的中间一节），迭代空间来自：
  1. 同一张图里出口为流的 `LOOP`；
  2. 调用生成器图的 `FUNC`：融合把被调图的体（实参就地绑上）拼到消费者的位置再改写。普通内联不碰出口为流的图——它的区域 0 拼进调用者之后没有所属节点来承载流出口——两个内联遍（`std::cxx::inline`、`opt::inline`）各加这一条拒绝；生成器体是直线时（`{ yield 1; yield 2 }`）融合结果不是循环，是几段顺序的消费者体；
  3. 装入节点 `stream(xs)`：直接改成遍历 `xs` 的数组或区间循环（最常见，`->stream` 链的头）；
  4. 以上组成的链：从靠近源头的一节往后逐节融，每融一节得到一个新的生产者，再与下一节融。
  `EACH` 作生产者或消费者、出口为流的 `EACH`、`each … by`：0.3.0 不融（`EACH` 的先后不定，融合会替它选一个顺序，留给以后）。
- **改写**（消费者 `loop a = a0 for x in P while c(a) do body(a, x)`，生产者 `P` 的体里有 `yield`）：
  1. 把 `a` 加进 `P` 的循环状态（`P` 的每一层包着 `yield` 的循环都加；分支两臂都交出 `a`）。
  2. 每个 `yield(out, e)` 换成 `a = body(a, e)`。消费者写了 `while c` 时再加一个状态 `going`，初值 `c(a0)`（第一个元素之前就判，与"先判断条件、再取下一个元素"一致，`c(a0)` 为假时生产者一步都不走）；每个 `yield` 处写成 `if going then { a = body(a, e); going = c(a) }`，书写在这个 `yield` 之后、下一个 `yield` 之前的语句（跨过循环的回边，直到下一轮的那个 `yield`）用 `if going` 包住，`P` 的每层循环条件加 `&& going`（`for` 形式改成 `for … while going`）。这就是 2.3 的分界：条件变假时生产者不再往下走，`yield` 之后的写不再执行（`generators_early_stop.cml` 钉的那件事）。
  3. 因为 2.3 的分界在图上是顺序边，融合前后效应完全一致，生产者的形状不受限制：`LOOP` 与直线生成器都能融。
  4. 消费者原来的值（最终状态 `a`）就是改写后循环最终状态里的那一项；消费者本身出口为流时，`body` 里的 `yield` 写的是消费者的 `Local` 端口，改写后这个端口挪到新循环的体区域，新循环出口为流。
- **扇出**：一个生产者有几个消费者，每个消费者融一份复制（"激活几次执行几次"，复制保持含义，带效应也一样）；只有部分消费者可融时，可融的各融一份，原生产者留给其余的。
- **`collect`**：`collect` 就是 `loop out = [] for x in s do out->append<x>`，融合后是"每轮往状态数组追加"，正是原则 3.10 认作收集输出、并由原地更新保证不复制的形状；所以数组版 `map`（`(loop for x in xs do yield f(x))->collect`）融合后回到今天推导式的代价。这是"序列函数两个重载"车道改 prelude 的前提（第 7 节接口）。
- **验收**：同一程序 `std::nvm`（不跑 `std::opt`）与 `std::opt std::nvm` 输出与效应次序相同（差分测试，见 S4）；融合后 `std::gir` 里链上不再有 `T..` 的边。

---

## 5. 删除清单

逐个文件；行号是 6b93e49c1a 上的。删与换在同一次合并里，不留别名、不留兼容（规则"不考虑兼容成本"）。

**S0 就能删的（不依赖新实现）**

- `src/compile/src/gir/builder_linearity.cpp` 整个文件；`builder.h:1261-1287`（`StreamViolation`、`settleStreamLinearity`、`reportStreamLinearity`）；`program.cpp:1376-1380, 1389-1391` 两处调用；`builder.cpp:196-205` 里只为线性检查写的去重理由（去重本身留着，改注释）。`streamReadOnce`（声明 `builder_types.h:233-239`，定义在要删的 `builder_linearity.cpp:120`）挪到 `captures.cpp`，S0 里照旧只给捕获检查用（步进函数的形状也算，因为 S2 之前流还是那样写的）；S2 改成只看类型里有没有流，并改名。`captures.cpp:150-172` 记下的捕获违例改由捕获处直接报（原来由 `reportStreamLinearity` 统一报）。
- 诊断 `StreamConsumedTwice`、`StreamConsumedInLoop`、`TeeHintNotPositive`：`semantic.h:429-438`、`registry.tsv:638-648`、`semantic.cpp` 对应三段、`examples.tsv:260` 及同类行。
- `tee`：`src/stdlib/stream.cml:187-273`；`prelude.cml:1564-1576`（`tee_note`）；`src/stdlib/std/builtin/operators/stream.cpp`、`stream.h` 两个文件；`builtin.cpp:403`；`builtin_semantics.cpp:657-660`；`globals.cpp:2166-2194`；`profile.h:122-140`；`profile.cpp:214-217, 642-645, 676-684, 1334-1352`；`builder_call.cpp:3038-3062`（`tee` 宽度检查）。
- 用例：`tee_*.cml`（8 个）删；`consumed_twice`、`two_loops_consume`、`consumed_in_loop`、`loop_state_consumes`、`for_consumes`、`arms_consume_once`、`generators_shapes_consumed`、`range_step_consumed` 改写成验"扇出：消费几次执行几次"（两次消费打印两遍、值相同）；`splice_place.plan.toml:80-110` 换一个不用 `tee` 的用例。

**S2 随换编码删的**

- 生成器机器：`src/compile/src/gct/builder_func.cpp:524-1685`（`visitGeneratorBody` 与上方注释），`builder_func.cpp:324` 的分派改成普通建体；`writesOwnYield`/`firstOwnYield`（374–395、497–520）留作"找交给这个构造的 `yield`"的工具，按 1.7 改。`src/compile/src/gct/builder.h:356`、`builder_internal.h:380-390`（生成器槽的零值）。
- GIR 侧的机器配合：`src/compile/src/gir/builder.cpp:1189-1190, 2302-2330`；`builder.h:3117-3126`（`GeneratorSlot`、`generatorSlots_`、`activeSlots_`、`withGeneratorSlots`）；`builder_expr.cpp:508, 521, 773-775`；`ssa_env.cpp:62` 与 `ssa_env.h:78, 131` 的生成器局部变量；`builder_operator_writes.cpp:444` 一段；`captures.cpp:259-263, 272` 的 `__gen_` 豁免；`noteMachinePortOrigin`（`captures.cpp:174` 与 `builder.h:882`）若只剩机器在用就删，`builder_control.cpp:3356-3358` 的普通循环用法另看（只为线性检查记来源的话一并删）。
- 消费的机器：`builder_control.cpp:4002-4405`（`buildStreamLoop`）、3286-3301 的两处分派改成普通 `for`；`builder_call.cpp:2861-2870`（对流调用即拉取）；`builder_control.cpp:4415-4424` 的内部错误改成 1.7 的用户诊断。
- 类型：`stream.h:13-41` 的类注释重写，`stepType` 声明（56–59）；`stream.cpp:45-50, 85-128` 改成 3 节的规则；`func.cpp:529-535`。
- 读编码的下游：`defunctionalize.cpp:818-829, 877-955, 1201 附近, 1394-1401`（流不再是函数族）；`jvp.cpp:1839-1843, 3375-3382, 5451-5455`；`transpose/members/loop.cpp:70-90, 174-380` 的流机器分支；`cpp_types.cpp:312-325, 933-941` 改成拒绝；`function_emitter.cpp:1472-1475` 的注释。
- 库：`stream.cml` 按 S2 的清单重写（下面第 7 节）；`prelude.cml:1207-1271`（`Range` 的步进闭包与 `operator for`）删，`LOOP` 遍历 `Range` 值按下标走，与 `EACH` 已有的 `runtimeRange` 同一条路（`builder_control.cpp:2627-2680`）。
- 用例：`step_value`、`step_value_signature`、`probe_pull_type`、`probe_unwrap_nullable`、`probe_var_null`、`pull_order`、`for_loop`、`unfold`、`generic_stream`、`map_three_owners`、`operator_for_needs_a_stream`、`operator_for_not_a_plain_function`、`while_effects`、`tuple_stream`、`type_signature`、`arm_error_keeps_its_diagnosis`、`capture_stream`、`type_in_container`、`type_in_collection`、`generators_loop_body_without_next_state`、`opt/defun/stream_pull.cml`：逐个判断"验的是语义还是编码"，验语义的改写成不经 `s()` 与步进函数类型的写法，验编码的删；`jgir.plan.toml:82-108` 换用例。保留与新增的清单进 S2 的交回说明。

**S3 删的**：`src/compile/src/gct/builder_expr.cpp:1909-1945` 里几个 `for` 子句物化 `zip` 的一段（若 D8 定为删逗号写法，解析器的 `eachFor (',' eachFor)*` 一并删，`src/parse/src/syntax/parser_expr.cpp:1668-1690`）。

**文档**：0.10 列的文档随各步改；`docs/design/io-concurrency-streams/plan.cn.md` 归档。

---

## 6. 不做的

增量与反馈（`std::incremental`，0.4.0）、多机（`#shard`，0.4.0）、驻留执行本身（第 3 周 prl 单一路径）、`debug::print` 的流版本与 `map`/`filter` 两个重载（"序列函数两个重载"车道）、`time::ticks` 与 `fs` 逐行读（各自的库车道，用 S2 的 `yield` 写）。本规格只给它们留接口。穿过流求导在 S4 里做（融合之后流就是循环，按循环求导）。

---

## 7. 分步

每步是一张交给协调者车道的卡：一枝、各自合并、各自带验收用例与读数，交回时附验收读数与 `node scripts/code-size.mjs` 的增减；同区不并行。卡里的"改"列的是主要文件，不限于此。区号用排期里的：①内核图与存储 ②执行器与故障 ③前端 ④标准库 ⑦优化器 ⑨文档 ⑩测试。

### S0　删线性检查与 `tee`（第 1 周，区③④，另碰②的 `profile`）

- 内容：第 5 节"S0 就能删的"。今天的流是步进闭包、状态随值传递，消费两次应当就是从头再跑一遍，所以删掉检查之后立即就是"扇出：消费几次执行几次"的语义，不需要别的改动。用例要实测这一点；若发现某种生成器的局部状态不随值走（状态机注释里提到的"体的单元"），两次消费互相看得见，就在交回里报出，那几个用例留到 S2。
- 验收：快层、全层无新红；改写的 8 个用例验"两次消费各打印一遍、值相同"；新增 `fanout_effects.cml`（带 `println` 的生成器被两个 `for` 消费，打印两遍）。
- 读数：`node scripts/code-size.mjs` 的减量（预计 C++ 约 −900 行、`.cml` 约 −100 行）。
- 依赖：无。与 `try` 两枝、故障是值不碰同一组文件。

### S1　nvm 的走法变成可暂停的对象（第 1 周末，区②）

- 内容：2.3 第一条：`NodeWalk` 结构与 `run(NodeWalk&) → Done/Yielded/Blocked`；`call()` 改用它；只有 `Done` 会出现，行为不变。活动帧的分配（不走 `FramePool`）与 GC 追踪的骨架一起做好，先不接任何用户。
- 改：`src/stdlib/std/nvm/nodevm.{h,cpp}`；`src/kernel/core/context/frame.h`（活动帧的分配口）；GC 根的登记处。
- 验收：结构与断言——`run` 只交出 `Done`、`call()` 经 `NodeWalk` 走，活动帧的分配口与 GC 根登记的骨架在位并有断言；nvm 的快层、全层无变化。挂起与恢复要等 S2 有了能挂起的生产者才有读数，属于 S2 的验收，S1 不造只为测试开的入口。计时读数不在构建机上取，等工作站有正式安装时另量。
- 依赖：故障是值在 nvm 上落地之后（同在区②，且都改 `call()` 的异常与故障路径）。

### S2　换编码：局部资源出口、`yield` 算子、流迭代空间、配方与活动（第 2 周开头，区①②③④，最大的一步）

- 图（①）：1.1–1.3、1.6 的 `Local` 端口组与 `localPort`、`std:op/yield` 算子的声明（`prelude.cml` 的核心算子段与算子表）、良构四条里的前三条、编码与哈希。改：`graph.h`、`graph_view.h`（`PortGroup::Local`）、`node_kind_table.h`、`draft*.cpp`、`graph_encode.cpp`、`consistency.cpp`、`loop.h`（体区形参多一个）、`region_roots.cpp`。不碰 `stored_kinds.h`（`EachKey` 在 S7 才加）。
- 前端（③）：1.7 全部（`yield` 表达式与文法、生产者判定、端口与连线、新诊断）；`for x in s` 建成普通 `for` 循环；`LOOP` 遍历 `Range` 值按下标；类型第 3 节除资源以外的全部（流不再是函数、装入节点 `stream`、`StreamInValuePosition`、重载排序、捕获与部分应用）。改：`parser.cpp`、`parser_expr.cpp`、`ast/builder.cpp`、`gct/builder_func.cpp`、`gct/builder_expr.cpp`、`gir/builder_control.cpp`、`builder_call.cpp`、`captures.cpp`、`builder_resources.cpp`（局部资源不进函数资源集）、`stream.{h,cpp}`、`func.cpp`、`typevar.cpp`、`builder_generics.cpp`、诊断四件。
- 执行（②）：2.1–2.4、2.6、2.8 前两条（按今天的故障机制）；消费者一侧进 `loop_frame.h`；fvm 外层造配方、生产者走参考恢复；prl 同；jit 不编含流的图。改：`src/kernel/core/rtdata/stream.{h,cpp}`（新）、`src/stdlib/std/exec/stream_runtime.{h,cpp}`（新）、`exec_plan.{h,cpp}`（流构造的标志、捕获槽位、游标槽、`yield` 的排位）、`loop_frame.h`、`nodevm.cpp`、`fvm/compile.cpp` 与对应的指令处理、`prl/taskflow.cpp`、`fvm/jit` 的不编条件。
- 库（④）：`stream.cml` 重写成 `loop`/`each` 加 `yield`：`unfold`、`empty`、`iterate`、`repeat`（新）、`stream`（`from_array` 改名，签名 `stream::<T>(xs: T[]) => T..`，另有 `Range` 一个重载；声明为核心算子 `std:op/stream`，不用 `loop` 写）、`map`、`filter`、`take`、`scan`、`chunks`、`collect`；删 `advance`、`next_where`、`pull_chunk`、`from_array`、`zip`（`zip` 在 S3 用元组迭代空间回来）。模块仍叫 `stream`，并入 prelude 是"两个重载"车道的事。
- 删：第 5 节"S2 随换编码删的"全部。
- 验收用例（`test/cases/compile/stream/`，后端 nvm、fvm、prl、jit 各跑一遍）：
  - 原样通过：`generators_*.cml` 全部、`yield_*`、`interval*`、`range_*`、`operator_for_user_type`、`comp_*`、`type_alias*`。
  - 新增：`loop_yield_expression`（`let s = loop for x in xs do yield x * x` 再 `collect`）、`each_yield_array`（出口为流的 `each` 遍历数组，`collect` 后排序比较）、`definition_no_effect`（定义一个带 `println` 的流但不消费，什么也不打印）、`fanout_effects`（S0 已有，改用新写法）、`array_enters_stream`（`func total(s: int..) => int` 收 `[1, 2, 3]` 与 `0 .. 4`）、`stream_in_value_position`（`println(s)`、`id(s)`、`s == s` 三处报 `StreamInValuePosition`）、`stream_capture`（lambda 捕获与 `f<s>`）、`stream_in_tuple_and_state`（流放元组、作循环状态）、`recursive_generator`（树的中序遍历）、`yield_after_effects`（`loop for x in xs do { println("before", x); yield x; println("after", x) }` 被 `take<1>` 消费：只打印 `before` 第一个元素；被完整消费：`before`、`after` 交替打印全部；写成 `sync` 块结果相同——D2）、`yield_targets`（只作语句的内层循环里的 `yield` 交给外层、`YieldOutsideStream`、`YieldInCondition`、`YieldCrossesGraphBoundary`、`ReturnValueInStream`）、`stream_fault_position`（生成器第 3 个元素前除零：前两个元素被消费、故障报在第 3 个位置）。
  - 删改：第 5 节列的。
- 读数：
  - 每元素拉取的代价：`func nat() => int.. { loop i = 0 while true do { yield i; i + 1 } }` 取 10⁶ 个求和，nvm 与 fvm 上各 10 次中位数，与 S2 之前（步进闭包）比；预期不差于之前，差了要说明原因。
  - `perf` 计划全量 nvm、fvm 计时与基线比，非流程序不慢于 2%。
  - 代码量增减。
- 依赖：S0、S1；图视图读者迁移前半（排期写明先于流的核心）。最好在故障是值全后端合并之后开，那样 2.8 直接按故障值写、S6 并入；否则先按异常写、S6 再改。与 `core-edges`、`core-node-kinds`（区①）的先后由决策者排（第 8 节 D11）。

### S3　元组迭代空间、`each` 遍历流、出口为流的 `each`（第 2 周，区③②④）

- 内容：1.4；`each`/`find`/`race` 的迭代空间收流（2.9 第二条）；出口为流的 `EACH` 的轮转执行（2.9 第一条）；库：`zip`（`loop for (x, y) in (a, b) do yield (x, y)`）、`merge`（README 第 4 节的写法，文档与声明写明输出顺序随到达）；删第 5 节"S3 删的"。
- 验收：`zip_streams_unqualified`、`zip_arrays_prelude` 通过；新增 `tuple_space_min_length`（数组与无限流 zip，按短的结束）、`each_over_stream`（`each for x in nat()->take<5> do x * 2` 的数组）、`find_over_stream`（无限流上找到即停）、`merge_fair`（两条无限流 `merge` 后取 6 个，nvm 上 a、b 交替；断言只验"两边都出现"，不验交替，交替是 nvm 的实现）、`merge_finite`（两条有限流合并后排序等于两边之并）。
- 读数：`each` 遍历 10⁶ 元素数组的计时与 S3 之前比（逗号写法物化 `zip` 改成多端口，预期变快）。
- 依赖：S2。

### S4　融合遍（第 2 周，区⑦，可与 S3 并行）

- 内容：第 4 节。
- 改：`src/stdlib/graph.cml` 与内核里 `fuse` 原语的实现（与 `inline`/`outline` 同处）、`src/stdlib/opt.cml` 的驱动、`std::opt` 的调度。
- 验收：差分测试计划（新 `test/plans/feat/opt/stream_fuse.plan.toml`）：`compile/stream/` 下全部有输出的用例，`std::nvm` 与 `std::opt std::nvm` 输出逐字节相同；另加 `fuse_chain`（`xs->stream->map<f>->filter<p>->collect`，融合后 `std::gir` 无 `T..` 边）、`fuse_take_effects`（带 `println` 的 `map` 后 `take<3>`：只打印 3 次，融合前后相同）、`fuse_fanout`（一个生产者两个消费者，融两份，效应两遍）、`fuse_not_applied`（`yield` 之后还有效应的生成器不融，结果仍对）。
- 穿过流求导（原则 5.4 末条"流就是循环，按循环的规则求导"）：求导的入口先跑融合（求导遍的前提写明"流已融合"），融合掉的流就是普通循环，`jvp`、`transpose` 照常处理；融不掉的（出口为流的 `EACH`、`each … by`）拒绝并点名构造。用例 `grad_through_stream`（`grad` 穿过 `xs->stream->map<f>->fold`，与数组版的梯度逐位相同）、`jvp_through_generator`（手写生成器）。
- 读数：`xs->stream->map<f>->filter<p>->collect` 在 10⁶ 数组上，fvm 计时与今天的数组版 `map`/`filter`（推导式）比；目标相差 10% 以内，超了交回分析。
- 依赖：S2；内联对生成器调用不做普通内联（出口为流的图不能溶进调用者，只能由融合与消费者一起改写——内联遍加这一条拒绝）。

### S5　流类型带资源、效应在消费处（第 2 周，区③）

- 内容：第 3 节"资源"一条；2.7：定义处不是写、消费者按流类型的资源访问、函数形参 `s: T..` 不写子句即资源变量。
- 验收：`effects_at_consumption`（`let s = lines(p); println("before"); loop for l in s do println(l)`：先打印 `before`）、`effects_order_two_consumers`、`stream_type_resources`（`T.. uses fs` 传给要 `T..` 纯的形参报错，反向可以）、`timed_stream`（与"计时是时钟上的一次访问"不冲突）。
- 读数：无（语义项）。
- 依赖：S2；"资源纳入类型"车道合并之后（它定 `FunctionType` 的资源同一性，本步照抄给 `StreamType`）。

### S6　流上的故障与 `try`（第 2 周，区②③）

- 内容：2.8 全部按故障是值的机制落地：拉取回答 `Fault`、消费者那一轮得到故障值；`try` 块值是流时逐个位置转换、类型 `T!..`；活动挂在拉取它的激活下面（D6）。
- 验收：`stream_fault_position`（S2 已有，改验故障值的传播）、`try_stream`（`try { gen(x) }` 得 `int!..`，第 3 个位置是错误、之后结束）、`try_stream_outside`（`let s = gen(x); try { s }` 故障照常往外传）、`try_stream_effects`（故障之前的效应不回滚）。
- 依赖：S2；故障是值、`try` 语法两枝合并之后。若 S2 开工时两枝已合，S6 并入 S2。

### S7　`each … by` 与 `segments`（第 2 周末至第 3 周初，区③②④）

- 内容：1.5、2.9 第三条；解析器（`by name`、`by name = expr`、元组加 `by`）、`EachKey` 区域、路由执行、映射汇合；库 `segments`（带状态的 `loop`：相邻且键相同的收成一段，交出 `(键, 数组)`）。
- 验收：`by_running_total`（README 第 5 节第一个例子，有限输入）、`by_map_result`（不写 `yield` 收成映射）、`by_infinite`（无限流上按键累计取前 10 个结果）、`cogroup`（订单与付款按键关联，一边缺键时子流为空）、`by_errors`（`ByOnlyWithEach`、`ByKeyNotInPattern`、`ByKeyReadsOutsidePattern`、`CoGroupKeyNotShared`）、`segments_window`。
- 依赖：S3（元组空间）。

### S8　fvm 自己的暂停、jit 收口（第 2–3 周，区②）

- 内容：2.10 的 fvm 第二步：`YIELD` 指令、活动持有帧与 `pc`、外层与调用处不再经参考恢复；jit：确认不编含流的图的数量，能编消费者的（迭代空间是流、生产者在别的图）就编，拉取经运行时调用。
- 验收：S2–S7 的全部用例在 fvm、jit 上通过，且 fvm 上不再进入参考恢复（加一个计数断言）。
- 读数：S2 的每元素拉取代价在 fvm 上再测一次，与 S2 时比。
- 依赖：S2；与 prl 单一路径（第 3 周）分开做，prl 仍用参考恢复直到驻留执行接手。

### 与其他车道的接口与先后

- **故障是值**（在做，区②）：先于 S1（同改 `call()` 的故障路径）；提供"激活的父子关系"，S6 用它把流的活动挂在拉取它的激活下面。
- **资源纳入类型**（第 1 周开工，区③）：先于 S5；它给 `FunctionType` 定的同一性、资源变量、子类型规则，S5 原样用于 `StreamType`。
- **序列函数两个重载**（D-1206-125，区④③）：在 S2、S4 之后。它负责：prelude 里 `map`/`filter`/`scan`/`fold` 等的数组版与流版两个重载（数组版体是 `loop` 加 `yield` 再 `->collect`，必须等 S4 的融合把它变回收集循环，否则数组 `map` 变慢）、`->stream`/`->collect` 进 prelude、`stream.cml` 并入 prelude、没有终点的范围走数组版时的警告、`debug::print` 的流版本、诊断提示措辞。本规格的 S2 只提供重载排序（数组实参优先选数组形参）与 `as_stream` 装入。
- **图视图读者迁移**（区①）：前半先于 S2（排期已写）；S2 加的 `PortGroup::Local`、`EachKey`（S7）直接加在视图上。
- **`core-edges`、`core-node-kinds`、五套校验合成一个入口**（第 2 周，区①）：与 S2 抢 `graph.h`、`consistency.cpp`、`node_kind_table.h`；见 D11。
- **编译前端按阶段重写**（第 3 周）：S2、S3、S7 先在现前端落地，重写按规范形的图比对带过去。
- **prl 单一路径与驻留执行**（第 3 周）：读 2.5、2.6 的接口（配方、`ExecLoop` 的流标志、可自由安排的判据、共享）。
- **`std::opt` 用 Camel 写**（第 3 周）：S4 的融合驱动已经是 Camel 写的，并进那时的 `opt.cml` 即可。

---

## 8. 风险、拿不准、需要决策者定的

### 裁定（决策者 12-07；正文已按此写好）

- **D1 局部资源用端口组 `Local`。** 同意。新增一个端口组不是新节点种类、也不是新边种类；它是原则 2.2"区域的出口可以是局部资源"在图上的唯一落点。`open` 算子交出句柄的做法不取，理由如本规格原稿：跨轮的资源放进体里就每轮一个，放到外面就要另一个 `GATE` 把循环与流拴起来。
- **D2 `yield` 是生产者里效应的分界。** 不按原稿的"不排在 `yield` 之后的写提前做完"：那样做，生产者里写在 `yield` 之后、与它不同资源的写会跑在消费者处理这个元素之前，违反原则 5.4"`yield` 之后的语句在消费者处理完这个元素之后才执行"，而且与融合后的循环对不上——消费者与生产者都打印时，融合后是消费者先、生产者后，暂停帧上会反过来，差分测试就会红。定为：按书写顺序，`yield` 之前的写在交出之前做完，之后的写等下一次拉取；消费者不再拉取就不执行（不再被用到）。图上是前端铺的顺序边，执行与融合都照它，生产者形状不再受限（2.3、第 4 节已改）。原则 5.4 补一句"消费者不再拉取，`yield` 之后的语句就不执行"。
- **D3 数组与范围进入流的位置插装入节点。** 同意插节点，但只有一个节点：隐式进入与显式 `->stream` 是同一个 `stream` 调用，`stream` 声明为核心算子（值是 `SequenceStream`），不另设 `as_stream`。同一件事一条规则。
- **D4 `yield` 不穿过图的边界。** 同意，由"块是自己的子图、图之间没有节点引用"直接推出。`YieldCrossesGraphBoundary` 的消息给出改法：把 `try` 写在要交出的值上（`yield try { f(x) }`），或把整条流放进 `try`（`try { 整个生成器 }`）。
- **D5 生成器里的 `return` 与别处同义。** 按原则 3.9：`return` 给出它所在的块的值，不从更外层退出。生产者函数体的值是 `void`，最外层的 `return` 不带值；循环体、臂里的 `return` 照常给出那个块的值，不结束流；流在体走完时结束，提前结束写在循环头的 `while`。原则 5.4 的"`return` 结束流、不带值……写 `yield error(...)` 然后 `return`"改成这样（1.7 已改）。
- **D6 流的活动归属拉取它的激活，不归属创建配方的激活。** 不按原稿。流是还没执行的计算，消费就是调用；调用函数值时被调者的激活是调用处的子激活，流同理。块的值是流时，块替它的消费者拉取，逐个位置转换就发生在这里。所以 `let s = gen(x); try { s }` 与 `try { gen(x) }` 同义，`try { sum(s) }` 收住 `s` 在求和时出的故障；配方捕获的值本身已是故障时照旧算外面。决定性的理由：定义一条流是纯的、什么也不执行，它写在块里还是块外、被遍挪到哪里，都不能改变含义；按创建处归属，挪动一个不会出故障的纯节点就会改变故障归属（2.8 已改）。
- **D7 融合用图内核原语 `graph::fuse` 加 Camel 写的驱动。** 同意，与 `inline`、`outline` 同类。不放行"先写 C++ 遍"的退路：原语赶不上，"序列函数两个重载"车道就等它，不先合一份 C++ 遍再改写。
- **D8 删逗号写法 `each for x in xs, y in ys`。** 同意，配对一律写元组迭代空间；同一件事两种写法是两条规则。语言参考随 S3 改。
- **D9 没有终点的范围可以进入流的位置。** 同意：范围与数组一样是算好的值，遍历它不执行计算、没有效应，没有终点就是一条无尽的流。原则 5.4 的"（与有限的范围）"改成"（与范围）"。走数组版重载时的警告不变（那里要的是数组）。
- **D10 出口为流的 `EACH` 在 nvm 上轮转、窗口 64。** 同意，只写进 nvm 的说明，不进原则。
- **D11 区①先后。** 同意：S2 的区①部分（`Local` 端口组、`localPort`、良构三条、编码与哈希）先单独合一小枝，`core-edges`、`core-node-kinds`、校验合一接在它后面；S2 其余部分不等它们。
- **补充：`ticks` 与逐行读不要原生来源。** `time::ticks` 用 `until` 加 `yield` 写，`fs` 的逐行读用读算子加 `yield` 写，都是普通生成器；运行时只有 `RegionStream` 与 `SequenceStream` 两种形态（2.1 已改）。
- **补充：穿过流求导在 0.3.0 做。** 原则 5.4 末条是已定的设计，不是倾向。做法是求导之前先融合，融合掉的流就是循环（S4 已加用例与判据）。

### 风险

- **R1 性能。** 没融合的流每个元素一次暂停与恢复（nvm 上是一次走法对象的进出，fvm 在 S8 之前更慢：生产者被 nvm 解释）。挡住它的是 S4 的融合与"两个重载"车道只在 S4 之后改 prelude；S2、S4 的读数门槛见各步。若 S4 的链式读数超出 10%，"两个重载"车道不能合并。
- **R2 帧的生命周期与 GC。** 活动帧不能用后进先出的 `FramePool`；暂停的活动持有帧，帧里的值要被 GC 找到，配方捕获的值要计入原地更新的引用计数（`C-1202-95` 同期在改）。漏一处就是悬空或静默的原地修改。S1 先把分配与追踪的骨架立起来，S2 的用例里加一个"暂停期间触发回收"的压力用例（`gc_during_pause`，在消费者的循环体里分配大数组）。
- **R3 混合执行。** S2 到 S8 之间 fvm、prl 上的生产者由 nvm 的走法解释：递归计数、安全点、故障的位置与报法要与纯 nvm 一致。S2 的用例四个后端都跑，就是为了它。
- **R4 同区冲突。** S2 横跨①②③④，与在做的 `try` 两枝（③②）、故障是值（②）、资源纳入类型（③）、图视图迁移（①）都有交集。按"同区不并行"，S2 实际只能在这些枝合并之后开；第 2 周落地的前提是它们在第 1 周末前合并。
- **R5 测试改写量。** `compile/stream/` 96 个用例、计划 118 条，要逐个判"验语义还是钉编码"。S0、S2 的交回说明里列出每个用例的去向。
- **R6 原生栈深度。** 拉取在原生栈上嵌套；很深的流链或深递归的生成器会先撞原生栈。与调用共用一个上限与同一个诊断，不另开特例；`recursive_generator` 用例里放一个刚好超过上限的深度，验诊断。
- **R7 求导与导出只认融合掉的流。** 0.3.0 里自动微分、`std::cpp`、onnx、tiles 只认融合掉的流（求导经 S4 先融合）；融不掉的构造拒绝并点名。
- **R8 文档与代码的两处说法差异已由决策者定**：出口 `GATE` 欠写按代码（普通输入），改文档；`atomic` 的图表示按代码（`Atomic` 区域作 `EACH` 的体），与"`EACH` 的属性"等价。施工车道照代码现状接，不改这两处实现。
