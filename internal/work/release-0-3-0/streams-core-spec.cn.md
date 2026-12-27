# 流的核心：施工规格

供施工车道照着做。仓库 `Camel-fsh-dev`（develop 6b93e49c1a 之后）。本页不改设计，只把设计落成施工。设计有分歧或没写到的地方已裁定（第 8 节），正文已按裁定写好，施工照正文做；还要定的集中在第 8 节末。

**依据（按先后，冲突时以前者为准）**：`docs/design/release/reference/streams.cn.md`（流的规范性参考）；`docs/design/release/structures/delivery.cn.md`（重复的值）；`docs/design-principles-log.cn.md` 966–968、970 行（重复的值只有一种形式、`loop` 的值即 `scan` 且不含初始状态、`each` 的值即 `map`、挑一轮是对序列取 `->first`、按到达写 `each arrived for …`）与 912–925 行（流的图原生设计、效应属于还没执行的计算、资源是函数类型与流类型的一部分、取消、调试观察被动、序列函数输出跟着输入走、范围按数组算）；`docs/design/release/reference/repetition.cn.md`；`docs/design/release/principles.cn.md` 2.1、3.1（效应不静默消失、按依赖执行）、3.3（读与写、取消即不再被用到）、3.4（可自由安排的计算）、3.6、3.9（故障是值、`try` 的块值是流时逐个位置转换）、3.10（循环与收集输出）、5.4（流各条）——其中 2.1 表里流与 `find`/`race` 两行、2.2 "出口可以是局部资源"一句、3.6 `find`/`race` 两条、5.4 "生成器"一句与前面几项不一致，以前面为准；`docs/design/release/streams/streams.cn.md` 第 3、6 节（语义与执行）；`docs/design/release/graph-model/model.cn.md` 第 4–6、9 节；`internal/plans/2026-12-07-release-0-3-0.cn.md`。

**用词**：*生产者*是以流交付的 `LOOP`/`EACH`——迭代空间是流、没有终点的范围，或只有 `while` 没有 `for` 的 `LOOP`；*流*是它的序列输出端口，类型 `T..`；*消费者*是迭代空间为流的 `LOOP`/`EACH`；*配方*是流在运行时的值（还没执行的计算）；*活动*是一次消费对配方的一次执行；*拉取*是消费者要下一个位置，也就是推进生产者到下一轮的值。

---

## 0. 今天的实现

本节读数取自 6b93e49c1a，0.11 取自 e548e310d8。其后 S0（0.4 的线性检查、0.5 的 `tee`）与 S1（`NodeWalk`、活动帧、`StreamRuntime`）已合入；0.2 的前端状态机、`yield` 文法与 0.11 的局部资源端口按 S2 删除（第 5 节）。

### 0.1 类型 `T..`

- `StreamType` 的值就是步进函数 `() => (T, T..)?`：`src/kernel/include/camel/core/type/composite/stream.h:13-41`（类注释写明"流是值、只消费一次、靠 `tee` 共享"），`stepType()` 在 `stream.h:56-59`、`stream.cpp:45-50`。
- 流与它的步进函数互相可赋值：`stream.cpp:85-95`（`castEntersFrom`）、`101-106`（`castSafetyFrom`）、`108-128`（`assignableFrom` 收任何能被 `stepType()` 接受的函数）；反方向 `src/kernel/core/type/composite/func.cpp:529-535`（函数类型收流）。
- 数组进入流的位置：没有，`assignableFrom` 拒绝。流进入值的位置：没有检查，泛型的裸 `T` 可以绑定到流（`src/kernel/core/type/typevar.cpp:1088-1102` 的 `bindTypeVars` 不排除）。
- 解析：`src/parse/src/syntax/parser_type.cpp:58-76, 93-128`；GCT 里流不能作数组、映射、集合的元素：`src/compile/src/gct/builder_type.cpp:278-283, 1218-1222, 1254-1261`（`StreamInContainer`）。
- 其余只按结构递归、不涉及编码的：`tuple.cpp:538-544`、`base.cpp:101,168`、`retype.cpp:137-140`、`builder_refs.cpp:119,286`、`builder_handles.cpp:73`、`builder_generics.cpp:184`、`gct/types.cpp:132`。

### 0.2 生成器：前端里的状态机（S2 删）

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

- 用 `race` 写的 `merge`：仓库里没有实现，无可删。
- `stream.cml` 全部建在步进函数上：`unfold` 31、`empty` 42、`from_array` 50、`iterate` 59、`advance` 71、`map` 83、`next_where` 93、`filter` 103、`take` 113、`scan` 126、`no_elements`/`pull_chunk`/`chunks` 139–162、`zip` 165、`collect` 181。没有 `stream`、`repeat`、`merge`、`segments`、`fold`。
- 数组版 `map`/`filter` 是推导式：`prelude.cml:1358-1368`；范围版 `prelude.cml:1151-1192`。

### 0.7 图模型：区域、出口、EACH、出口的故障行为

- 节点十种、编号不复用：`src/kernel/graph/include/camel/graph/stored_kinds.h:27-82`；区域种类 `stored_kinds.h:94-105`（`Root`…`Atomic`，9–254 空着）；视图的 `RegionKind`、`PortGroup{Normal, Context, Capture}`：`src/kernel/graph/graph_view.h:199-235`；端口组声明表 `src/kernel/graph/node_kind_table.h:50-81, 173-232`。
- 区域记录 `GCRegion`（56 字节、按字节哈希）：`src/kernel/include/camel/runtime/graph.h:550-575`，出口是 `result`；函数体的出口是图的 `exitNode`（`graph.h:627-630`，`src/kernel/runtime/region_roots.cpp:93-297`）。区域欠写时出口是 `GATE`，由 `layRegionWriteEdges` 一次铺好（`src/compile/src/gir/builder_diagnostics.cpp:427-470`）。欠下的写接成 `GATE` 的普通输入（`layRegionGate`，`src/kernel/include/camel/runtime/region_roots.h:62-69`）；以代码为准，`docs/design/release/graph-model/model.cn.md:129,138` 与原则 3.1 里"同步前驱"的说法另行改文档；本规格里生产者一轮欠下的写照代码的接法挂在体区域的出口上（2.3 的分界）。
- `LOOP`：`GCLoopRef`（`graph.h:383-391`，形式、`iterableForm`、收集槽数，`reserved1` 空着）；读法 `src/kernel/include/camel/runtime/loop.h:1-62`（体区形参 `(x,) s1…sk`，值是最终状态，后接收集槽各自的数组；收集槽只有遍造的图会用）。`iterableForm` 只有 `Array`/`Interval`（`src/kernel/include/camel/core/loop_kind.h:50-53`）。
- `EACH`：`EachJoin{Collect, Keep, First, Fastest}`（`graph.h:404-444`），`GCEachRef`（`graph.h:450-469`，`reserved2` 空着）；建图 `builder_control.cpp:2543-2621`。`atomic` 在图上是 `GCRegionKind::Atomic` 区域作 `EACH` 的体（`src/compile/src/gir/builder.cpp:1993-2007`，`src/kernel/include/camel/runtime/atomic_region.h:9-22`），语义是 `EACH` 的属性，两者等价；以流交付的 `EACH` 写了 `do atomic` 时照常，锁集合只含体访问的资源。
- 区域局部资源：图上没有任何表示（`sync` 的时间线只是同步边；`edit` 的草稿是 `open` 算子交出的句柄，`src/compile/src/gct/builder_expr.cpp:300-355`）。
- 出口的故障行为：`GraphExitBehavior{PassOn, Terminate, FaultsBecomeErrors}` 存在图标志的 4–5 位（`graph.h:238-271`，读 `graph.h:838-843`），唯一写入 `src/compile/src/gir/builder.cpp:1201`（`try` 块）；还没有执行器读它，隔离仍走 `:mark/isolate` 与 C++ 异常（`src/stdlib/std/nvm/nodevm.cpp:1055-1100`）。读取由"故障是值"车道接上，本规格不碰它的实现，只用 2.8 列的接口。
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
- 验行为的：`generators_*.cml`（25 个，含 `generators_early_stop.cml`，它钉住"拉取之后的语句等下一次拉取"）与 `yield_*` 用 `yield` 写成，S2 按第 7 节 S2 的处理原则改写或删；`interval*`、`range_*`、`composition*`、`type_alias*`、`type_as`、`type_function_of_typeof*`、`type_impl_signature`、`operator_for_user_type`、`prelude_*`、`comp_*` 里不用 `yield` 的，换实现后应原样通过。
- 钉住步进函数编码或"只消费一次"的（第 5 节逐个处理）：`arm_error_keeps_its_diagnosis`、`arms_consume_once`、`capture_stream`、`consumed_in_loop`、`consumed_twice`、`for_consumes`、`for_loop`、`generic_stream`、`loop_state_consumes`、`map_three_owners`、`operator_for_needs_a_stream`、`operator_for_not_a_plain_function`、`probe_pull_type`、`pull_order`、`step_value`、`step_value_signature`、`tee_*`（8 个）、`tuple_stream`、`two_loops_consume`、`type_signature`、`while_effects`、`unfold`、`generators_shapes_consumed`、`range_step_consumed`、`type_in_container`、`type_in_collection`、`generators_loop_body_without_next_state`，以及 `opt/defun/stream_pull.cml`。其中 `unfold`、`while_effects`、`pull_order` 验的是行为（条件先于拉取判定、拉取的先后），换写法保留；`type_in_container`、`type_in_collection` 保留、只改诊断理由。
- `probe_unwrap_nullable`、`probe_var_null` 是设计状态机时量的语言探针，与流无关，交测试整理车道移出本目录。
- 文档（第 9 区，随各步改）：`docs/language/{04_execution_model,06_expressions,07_statements,08_top_level_and_grammar}.md` 与 `en/` 同名、`docs/stdlib-reference.md`、`docs/reference/camel-for-ai*.md`、`docs/diagnostics.md`、`docs/design/io-concurrency-streams/plan.cn.md`（旧计划，归档）。文法块由 `scripts/check-grammar.mjs` 从解析器生成，不手改。

### 0.11 局部资源端口（S2 删）

按"区域出口是局部资源、`yield` 是对它的写"写下的一组代码；没有任何图带这个端口，检查都空跑：

- 端口组 `PortGroup::Local = 3`：`src/kernel/graph/include/camel/graph/graph_view.h:218`；视图 `src/kernel/graph/draft_view.cpp:154-157`、`src/kernel/graph/gc_graph_view.cpp:109-113`，头注释 `draft_view.h:49`、`gc_graph_view.h:56`。
- 草稿与冻结图上的端口：`src/kernel/include/camel/runtime/draft.h:687-697, 1770-1773`（`localPort`、`setLocalPort`）；`src/kernel/include/camel/runtime/graph.h:636-652, 1174-1177`（`localPorts`、`localPortCount`）；`src/kernel/runtime/graph_build.h:59-60, 107-119`；`src/kernel/runtime/graph.cpp:426-486`（布局）、`1229-1230`、`1505-1510`、`2359-2409`、`3854-3859`；`src/kernel/runtime/draft.cpp:1016-1019, 2078-2082`；`src/kernel/include/camel/runtime/draft_clone.h:29-32`、`src/kernel/runtime/draft_clone.cpp:445-476, 631-639`；`src/kernel/runtime/draft_session.cpp:835, 878`；`src/kernel/runtime/canonical.cpp:240`；`src/kernel/runtime/block_form.cpp:69`。
- 算子名 `kYieldOperatorUri = "std:op/yield"`：`graph.h:295-301`。
- 良构：`validateRuntimeLocalPorts`（`graph.cpp:597-716`，调用在 801–807）。
- 读者：`src/kernel/runtime/resources.cpp:457-461`、`src/stdlib/std/gir/gir_metadata.cpp:79-81`；nvm 的 `yieldOperatorId`（`src/stdlib/std/nvm/nodevm.cpp:344-353`）与遇到它就停下交出元素的一支（`nodevm.cpp:881-896`）；`WalkAnswer::Yielded`（`src/stdlib/std/nvm/nodevm.h:30-43`）。
- 测试：测试遍 `test/passes/test/local_port.cpp`、`test/passes/test/include/camel/passes/test/local_port.h` 与 `pass_kernels.test.generated.{h,cpp}` 里的登记行；计划 `test/plans/feat/opt/commit_refusal.plan.toml` 的 `commit_refusal.local_port`（451 行起）；用例 `test/cases/opt/commit_checks/local_port.cml` 与 `ast_hashes.txt:4902`。

---

## 1. 图上

原则：不新增节点种类、边的种类、端口组。流就是 `LOOP`/`EACH` 已有的序列输出，按迭代空间以数组或流交付（1.1）；第 1.4、1.5 条是同一个 `LOOP`/`EACH` 上已有端口组与区域的推广（第 8 节 D1、D8）。

### 1.1 序列输出与交付方式

- **每一轮只有一个值，就是体区域的结果**；重复的值是各轮的值按位置排成的序列（`docs/design/release/structures/delivery.cn.md` 第 3、6 节）：
  - `LOOP` 的序列是原则 3.10 的收集输出（`GCLoopRef` 的收集槽，`loop.h` 的 collection slots）：有状态时第 k 项是第 k 轮之后的状态，不含初始状态；没有状态时第 k 项是第 k 轮体的值。写了 `if` 的轮条件不成立时不占位置。最终状态不作节点的值交出，要它就对序列取 `->last` 或用 `fold`。
  - `EACH` 的序列按位置收集（`Collect`，写了 `if` 是 `Keep`），写成 `each arrived` 时按完成收集（`Arrived`，S3）。
  - 体的值是 `void` 时没有序列输出，节点的值是 `void`：为效应遍历，靠原则 3.1"效应不静默消失"执行（所在区域出口的同步前驱）。
- **交付跟着迭代空间走**：迭代空间的类型是流、迭代空间是没有终点的范围（区间对缺上界），或 `LOOP` 是只有 `while` 没有 `for` 的形式，序列输出的类型是 `T..`；迭代空间是数组、有限范围、字符串、映射，是数组。元组迭代空间见第 8 节 Q5。节点是不是以流交付，由迭代空间端口的类型与 `LOOP` 的形式读出（结构上看得见，不另存标志，原则 2.3）。
- **流是普通的数据边**：连着 `T..` 输出的边与别的数据边同一种，区别只在执行（值逐个到来）。消费者的第 k 轮读第 k 个位置，就是对生产者第 k 轮的值的依赖，与数组按下标取第 k 个相同；生产者的第 k+1 轮要等第 k 个位置被消费，这就是背压（`docs/design/release/reference/streams.cn.md` 第 8 节）。
- **可以带状态**：`loop acc = 0 for x in xs->stream do acc + x` 交出前缀和的流；状态只在轮间传递，`n` 轮 `n` 项。

### 1.2 一轮的值与位置

- 第 k 个位置：`LOOP` 是第 k 轮之后的状态（没有状态时是第 k 轮体的值）；按位置的 `EACH` 是第 k 个元素对应的轮的值；`each arrived` 是第 k 个完成的轮的值（`docs/design/release/reference/streams.cn.md` 第 3 节第 4 条）。
- 交出第 k 个位置时，第 k 轮已经整个做完：体区域的结果算好，欠下的写都已挂在体区域出口的 `GATE` 上做完（`layRegionWriteEdges` 不改规则）。一轮里的先后照普通块的规则（同一资源按书写顺序、`sync` 照常），不加任何算子或边（第 8 节 D2）。
- 重复交出的值只来自它自己这一层：内层构造的值是内层的值，经普通数据边给外层用；体里的 `return` 给出这个块的值（循环体里就是下一轮的状态），不结束流（第 8 节 D4、D5）。
- 流在迭代空间走完、或 `while` 条件不成立时结束；每一轮先判条件、再取元素。

### 1.3 迭代空间是流（消费者）

- `LOOP`、`EACH` 的迭代空间端口照旧，类型可以是 `T..`；不加节点，不加负载字段：迭代空间是不是流从输入的类型读出（`iterableForm` 仍只区分数组与区间对，流不进这个枚举）。
- 删掉 `buildStreamLoop` 那种"`while` 加机器状态"的建法：`for x in s` 就是迭代空间为 `s` 的 `for` 形式 `LOOP`，与遍历数组同形；`for … while c` 照旧"每轮先判断条件、再取下一个元素"。
- `EACH` 的迭代空间可以是流：元素每到一个开一轮，下标是元素在流里的位置（原则 3.6）；按位置与 `each arrived` 同。
- 消费者自己的序列输出照 1.1 交付：迭代空间是流，它也以流交付，所以 `s->map<f>->filter<p>` 一路是流。

### 1.4 元组作迭代空间（zip）

- `loop for (x, y) in (a, b)`、`each for (x, y) in (a, b)`：迭代空间端口组从"一个"推广成"一个或几个按位置配对的序列"（`EACH` 今天已经是这样声明的，`stored_kinds.h:62-64`；`LOOP` 的 `Iterable` 组从 1 个改成 1 个以上，`node_kind_table.h:209-218`）。每个分量按它自己的类型取元素（数组、范围按下标，流拉取），**任一边结束就结束**（原则 5.4）。
- 元组字面量作迭代空间时，各分量直接接到端口组；迭代空间是一个元组类型的值（`let p = (a, b); loop for (x, y) in p`）时，前端用取成员的算子拆成分量再接。
- 今天 `each for x in xs, y in ys` 先物化 `zip(xs, ys)` 的做法删掉（连同逗号写法一起删，第 8 节 D8）。

### 1.5 `each … by`

- **键区域**：新增区域种类 `EachKey`（`GCRegionKind` 取 9，视图 `RegionKind` 取 7），属于 `EACH`；形参是这一份元素（按模式拆好的名字），结果是键。几条序列关联时（元组加 `by`），每条序列一个键区域，`index` 是第几条（与 `Arm` 的 `index` 同用法）。
- **体区域的形参**：键，然后每条序列一个子流端口（类型 `E_i..`，按原来的先后）。模式里除键以外的名字是子流上的投影：前端在体里建成 `loop for e in sub do e.field` 一类没有状态的 `loop`（迭代空间是子流，以流交付；融合遍会消掉），所以 `each for (u, amount) in events by u` 的体里 `amount: int..`。
- **一组一轮**：体的值就是这一组的值。各组的值怎样汇成 `each … by` 的值（体的值不是流时、是流时）见第 8 节 Q6；汇合方式仍是 `Collect`，由有没有键区域区分，不加 `EachJoin` 的值。
- `by` 只跟 `each`（原则 5.4）；`loop` 写 `by` 是编译错误 `ByOnlyWithEach`。

### 1.6 良构与编码

提交检查（`docs/design/release/graph-model/model.cn.md` 第 9 节）加三条，在现有检查的同一处实现（提交的校验入口 `src/kernel/runtime/graph.cpp` 的 `validateRuntimeGraphPayloadImpl`；第 2 周"五套校验合成一个入口"的车道若先合，就加在合成后的入口）：

1. `LOOP`/`EACH` 的值类型与迭代空间一致：值类型是流，当且仅当迭代空间的类型是流、迭代空间是缺上界的区间对，或 `LOOP` 是 `while` 形式（元组迭代空间按 Q5 的结论）；元素类型是收集的值的类型（`LOOP` 有状态时是状态类型）。体区域结果是 `void` 的节点值类型是 `void`。
2. 流类型的值不作数组、映射、集合的元素，不作 `BIND` 绑定的实参（捕获），只出现在第 3 节"能放流的位置"。
3. `EachKey` 区域只属于 `EACH`，个数等于迭代空间的序列数，结果类型在几条序列之间相同。

编码：`graph_encode.cpp`（草稿到冻结图）、冻结图读回草稿、`draft_clone.cpp`、内容哈希（`block_form.cpp`、`GCGraph::nodeContentHash`）都要带上 `EachKey`；0.11 的 `localPort` 从这四处删掉。没有落盘格式，不涉及版本号（0.7 末条）。

### 1.7 建图规则（前端）

- 没有 `yield` 语句，也没有生成器语法：`retStmt` 只剩 `return`，`yield` 是普通的名字（`docs/design/release/reference/lexical.cn.md`）。流由重复产生，生成器写成 `loop`（`let nats = loop i = 0 while true do i + 1`）。
- **交付方式在建图时定**：前端按迭代空间的静态类型与循环的形式（1.1）给 `LOOP`/`EACH` 定值类型——`T..` 或数组；体的值是 `void` 时值是 `void`。元素类型：`LOOP` 有状态时是状态的类型（几个状态时是元组），没有状态时是体的类型；`EACH` 是体的类型。
- **惰性处理数组**写 `->stream`：迭代空间上的 `xs->stream` 是装入节点（第 3 节），于是重复以流交付；`->collect` 把有限的流收成数组。
- **交出流的函数**：头部写流类型，函数体的值是流（通常就是一个以流交付的重复）：`func nat() => int.. { loop i = 0 while true do i + 1 }`。它是普通函数，见 2.4 与第 8 节 Q3。
- `return` 在任何位置都与别处同义（原则 3.9：给出它所在的块的值，不从更外层退出；第 8 节 D5）。
- `by` 写在 `loop` 上：`ByOnlyWithEach`。`each arrived for …` 的解析在 S3。

---

## 2. 执行

nvm 是参考实现，先做；其余后端见 2.10。

### 2.1 运行时的流值：配方

流的值是**配方**（还没执行的计算，与函数值同类，原则 5.4"效应属于还没执行的计算"）。新增一种运行时对象 `Stream`（`src/kernel/core/rtdata/stream.{h,cpp}`，受 GC 追踪），两种形态：

- `RegionStream`：生产者的一份配方——图（版本）、构造（图里某个以流交付的 `LOOP`/`EACH` 在执行计划里的下标）、所在程序、捕获的值（见 2.4）。配方不记激活：活动的父激活是拉取它的那次激活（2.8）。
- `SequenceStream`：数组或范围进入流的位置时的值（第 3 节"数组可进入流的位置"）——持有那个数组或范围本身。
- 原生来源不另设形态：`time::ticks` 写成只有 `while` 的 `loop`（体里等到下一刻、读时钟），`fs` 的逐行读写成以读算子作体、只有 `while` 的 `loop`，都是 `RegionStream`。

**定义一个流不执行任何东西**：创建配方只复制捕获的值。

### 2.2 活动与拉取协议

- 一次消费（一个消费者 `LOOP`/`EACH` 开始遍历）从配方开出一个**活动**；扇出时各开各的（2.6）。
- 值只是配方（`Stream`，`Sequence` 与 `Region` 两种形，`src/kernel/include/camel/core/rtdata/stream.h`），不持任何"已经开始"的状态；这一次消费走到哪里由活动（`StreamActivity`，`src/stdlib/std/exec/include/camel/execute/stream_runtime.h`）持有。同一个值被两个消费者各消费一次，就是两个活动、各从头走一遍。
- 拉取是活动上的一次"接着走"，回答三种之一：一个元素、结束（`End`）、`Pending`（这次拿不到但流没完，只在 `each … by` 的路由（2.9）用到）。故障是值落地之前的事，就是今天那样抛 C++ 异常，不另设回答。
- 共享代码放在 `src/stdlib/std/exec/`（`stream_runtime.h` 与 `stream_runtime.cpp`）：活动的开关与 `Sequence` 形的活动（持下标，拉取即下标加一、读出那个元素）；`Region` 形的活动调用后端提供的"恢复"（2.3），后端不提供时用 nvm 安装的参考实现（与 `graphCaller` 同一种安装方式，`nodevm.cpp:1173-1202`）。
- 消费者一侧放进 `loop_frame.h`：`loopBegin` 对流迭代空间开活动、存到 `ExecLoop` 新增的游标槽；`loopTest` 拉取，`End` 就结束循环，`Element` 绑到这一轮的元素端口；循环结束、出故障或被放弃时关掉活动（`giveBackOpenLoopsOfEveryFrame` 一并关）。nvm、prl、fvm 都经 `stepLoops`/`LBEG-LTST-LEND` 读同一份 `ExecLoop`，所以消费者一侧三个后端一次就有。

### 2.3 可暂停的区域帧（nvm）

- **把走法变成对象**（第 7 节 S1）：`NodeVMSchedPass::call()` 里一次走一张图的全部局部状态——计划、帧、当前位置 `i`、`tillPos/skipPos/mergePos/enclosingArms`、`resumedLoop`、`groupDeferred`、尾调用帧——收进一个 `NodeWalk` 结构；主循环改成 `run(NodeWalk&)`，返回 `Done(value)`、`Delivered(value)` 或 `Blocked`。普通调用就是"建一个走法、跑到 `Done`"，行为不变。
- **活动 = 自己的帧 + 自己的走法**：图里以流交付的 `LOOP`/`EACH`：建一个与这张图同布局的新帧，把配方捕获的槽位抄进去，走法只覆盖这个构造在计划里的那一段（`ExecLoop` 的 `begin` 到 `position`），带着它自己的循环事件。活动的帧不能来自 `FramePool`：池是后进先出的（`frame.h:410-570`），而暂停的生产者比之后开的帧活得长。活动帧单独分配、由 `Stream`/活动对象持有、GC 经它追踪（第 8 节 R2）。
- **交出一个位置**：走法走到生产者一轮的结束事件（体区域的结果已算好、出口 `GATE` 已过），在以数组交付时那里是把这一轮的值追加进收集数组；以流交付时改成：记下这一轮的值，位置推进到下一轮的开始（判条件、取元素），`run` 返回 `Delivered`。下一次拉取从这里接着走，分支与循环的状态都在走法对象里。
- **走到构造的末尾**（迭代空间走完、`while` 不成立）返回 `End`。
- **一轮是生产者里效应的分界（第 8 节 D2）**：第 k 轮的效应在第 k 个位置交出之前全部做完，第 k+1 轮在消费者要第 k+1 个位置时才开始；消费者不再要，后面的轮不开始（不再被用到）。这只由"一轮结束才交出"与"拉取才开下一轮"给出，不铺额外的边；`sync` 与否结果相同。于是消费者在第 k 个位置后停下时，执行了哪些效应只由轮次决定，与计划怎么排无关，暂停执行与融合后的循环（第 4 节）一致。
- **递归**：每次拉取在原生栈上嵌套一层（消费者的 `loopTest` 调到生产者的 `run`），计入与调用同一个递归上限（`requireRecursionRoom`，`nodevm.cpp:283-292`）；生产者的一轮里再消费另一条流就是活动套活动。

### 2.4 外层遇到以流交付的构造

- 外层的走法走到以流交付的 `LOOP`/`EACH` 时不执行它：从 `begin` 直接跳到 `position`，在节点的槽里放一份 `RegionStream` 配方。计划为每个这样的构造预先算好"捕获的槽位"：构造里（含嵌套区域）的节点从构造外读到的全部数据输入的槽位（原则 3.1"循环作为一个整体用到循环体从外面读的所有值"）。拓扑序保证它们在 `position` 之前都已算好。
- 交出流的函数是普通函数：`FUNC`/`CALL` 照常调用，函数体里以流交付的构造按上一条造配方，函数的值就是这份配方（与函数交出一个函数值相同），计划不为它设特例（第 8 节 Q3）。
- 配方持有它捕获的值：对按引用计数的原地更新而言，这是一次额外的持有——`exec_plan.cpp:920-955` 的 `packsItsInputs` 今天对返回步进闭包的 `FUNC` 这样算，改成对以流交付的 `LOOP`/`EACH` 这样算。

### 2.5 只有可自由安排的轮次可以先跑

- nvm、fvm、jit **严格按需**：只在拉取时往前走，不预取、不缓冲。这就是参考语义。
- 先跑（预取、流水、缓冲）只在 prl 的驻留执行里做（第 3 周），条件是生产者的一轮可自由安排：纯、不读本程序里被写的资源、不出故障、已知终止（原则 3.4）。判据用现有的谓词（`src/kernel/facts/include/camel/facts/arrangeable.h`），对生产者的体区域整体问一次。来源的读取是读，可自由安排时可以预取。带效应的轮次只在被要求时跑。本规格只定接口：驻留执行读配方、按 `ExecLoop` 的流标志决定哪些段可以先跑；不在第 1、2 周做。

### 2.6 扇出

- 一条流被几处消费，每处开自己的活动、各驱动一遍生产者，效应各在各的位置（原则 5.4）。实现上什么都不用加：配方是值，几个消费者各自 `loopBegin`。
- 纯的流**可以**共享一次执行：nvm 不做；合并公共子表达式把两份相同的配方合成一份是允许的（定义是纯的），但两个消费者照样各执行一遍。真正的共享（一个活动、带缓冲地喂两个消费者）留给 prl 的驻留执行，条件同 2.5。
- 带效应的流要只执行一次，程序显式 `->collect` 或用库函数共享（今天没有这样的库函数，不在本规格）。

### 2.7 效应在消费处

- 生产者的效应发生在消费处：配方创建时什么都不做；消费者每次拉取驱动生产者，生产者这一轮里的写在那一刻发生。
- 在图上：以流交付的构造在它所在的函数体里不是写，也不是所在区域出口的同步前驱（定义一个流不执行效应；第 8 节 Q2）；消费者节点（迭代空间是流的 `LOOP`/`EACH`）按流类型上的资源算作对那些资源的访问，在函数体里与别的效应按书写顺序排（原则 3.3）。
- 流类型上的资源（`T.. uses fs`）由"资源纳入类型"车道给 `StreamType` 加上（第 7 节 S5）。在那之前的过渡：消费者按写"全局"资源对待（原则 3.3"没写资源的原生算子按写全局对待，最多少优化，不会算错"），生产者的效应不记在定义处。

### 2.8 故障

- 生产者第 k 轮出了故障，流在**第 k 个位置**以这个故障结束：活动的 `next` 回答 `Fault`，之后不再拉取。消费者读这个位置的那一轮照依赖得到故障值（原则 3.9），之后照常沿依赖传。之前已经交出的位置不受影响；生产者在交出第一个位置之前出了故障，第一个位置就是这个故障。
- `try` 块的值是流：`try` 块的图出口类型是 `T..`、出口行为是 `FaultsBecomeErrors`。调用这张图得到的配方外面套一层：拉取时，起源在块里的故障变成这个位置上的错误元素，然后 `End`；值的类型 `T!..`（原则 3.9"块的值是流时逐个位置转换"）。
- "起源在块里"按激活判定（第 8 节 D6）：活动是**拉取它的那次激活**衍生出来的，与调用函数值时被调者的激活是调用处的子激活同一条规则（流是还没执行的计算，消费就是调用）。所以 `try { sum(s) }` 收住 `s` 的生产者在求和时出的故障；块的值是流时，块替它的消费者拉取（逐个位置转换就发生在这里），所以 `let s = gen(x); try { s }` 与 `try { gen(x) }` 同义。配方捕获的值本身已经是故障的（例如 `x` 在块外就出了故障），故障照旧起源在外面、往外传。这样定义一条流（纯、什么也不执行）放在块里还是块外不改变含义，遍可以随意移动它。
- 故障是值落地之前：拉取里的故障照今天抛异常；落地之后改成 `Fault` 回答（第 7 节 S6）。
- **与"故障是值"车道的接口**（出口故障行为的读取归那条车道，本规格只用不写）：
  1. 故障值的表示与"沿依赖传"——活动的 `next` 回答 `Fault` 时交出的就是它，消费者把它绑到这一轮的元素端口；
  2. 子图出口按 `GraphExitBehavior` 处理故障的那一处（执行器里"一张图的一次激活结束"的位置）——活动走到 `try` 块图的出口、或在途中带着故障停下时，同样经过这一处，由它决定"变成错误元素"还是"往外交"；流这边只负责把结果放到流的这个位置、随后 `End`；
  3. 激活的父子关系——活动开出时登记它的父激活是拉取它的那次激活（消费者所在的激活；块的值是流时是这个块的激活），与调用函数值时被调者挂在调用处同一条规则（第 8 节 D6）。
  三项都由那条车道提供；流这边不另判出口行为，也不另记故障的起源。

### 2.9 以流交付的 `EACH`、`each … by`

- **以流交付的 `EACH`**（迭代空间是流或没有终点的范围）：nvm 上逐轮顺序执行。拉第 k 个位置时从迭代空间取第 k 个元素、跑第 k 轮、交出它的值（写了 `if` 时条件不成立的轮跳过、接着跑下一轮）；迭代空间完了就 `End`。按位置与 `each arrived` 在 nvm 上都交出下标顺序，后者是 `each arrived` 的一个合法结果（`docs/design/release/reference/repetition.cn.md` 第 6.2 节）。按位置交出流时各轮可以先跑、放进按轮次编号的槽位，那是 prl 驻留执行的事（`docs/design/release/reference/streams.cn.md` 第 3 节末段），条件同 2.5。
- **迭代空间是流、体的值是 `void` 的 `EACH`**：为效应遍历，nvm 上逐个拉取、逐轮顺序执行。
- **对流取 `->first`**：只拉第一个位置，生产者只推进到第一个命中的那一轮，命中即停由按需推进给出，不需要专门的汇合方式（第 8 节 Q8）。
- **`each … by`**：活动里有路由与各键的队列。拉取时：先恢复有输入可读的组活动（每组一个走法与帧，帧是 `EACH` 活动帧的拷贝再绑上这一组的键与子流），交出就返回；某一组的子流读空了（`Pending`）就记为等待；所有组都在等，就从源头拉一个元素、算键（运行键区域）、放进这个键的队列（新键开一组）；源头 `End`，各队列关上、把等待的组跑完。各组的值怎样汇合按 Q6 的结论。几条序列关联（co-group）：各源轮流拉，键区域按 `index` 选；某一边没有这个键时它的子流为空。
- 子流的"读空就暂停"是走法的第二种暂停：组的走法停在消费子流的那个 `LOOP` 的判定位置，返回 `Blocked`，下次从同一位置再判定（2.3 的 `run` 已经留了这个回答）。

### 2.10 其他后端

- **prl**（第 2 周）：消费者一侧经 `stepLoops` 已经有了；生产者用 nvm 的参考恢复在调用线程上走（单线程、协作式，与 nvm 同语义）；可并行的 `EACH` 分块（`runEachInBlocks`）不对以流交付的 `EACH` 用。驻留执行、按需与先跑、真正的共享在第 3 周的单一路径里做，读 2.5、2.6 的接口。
- **fvm**（默认后端）：第 2 周先用参考恢复跑生产者（生产者的节点由 nvm 的走法解释，消费者与其余代码仍是字节码），保证默认后端上所有流程序能跑；外层的字节码要能"跳过构造、造配方"（`compile.cpp` 加一条造配方的指令）。之后（第 7 节 S8）做字节码自己的暂停：以流交付的循环在一轮结束处交出这一轮的值、保存 `pc` 并返回，活动持有帧与 `pc`。
- **jit**：含生产者或流迭代空间的图不编本机码，留给 fvm 解释（`jit` 现有的不编条件处加一条）；读数里报告有多少图因此不编。
- **`std::cpp`**、**onnx 导出**、**tiles/GPU**：0.3.0 拒绝没融合掉的流（以流交付的构造、流迭代空间、流类型的值），诊断点名图里的构造（原则 9.1"处理不了的构造，拒绝并点名"）；`cpp_types.cpp` 里把流写成步进函数的两处改成拒绝。融合掉的流是普通循环，照常导出。
- **求导**（`jvp`、`transpose`）：0.3.0 只处理融合掉的流（普通循环）；以流交付的构造与流迭代空间拒绝并点名。穿过流求导（原则 5.4 末条）不在本规格（第 8 节 R7）。

---

## 3. 类型

- **`T..` 不再是函数**：删 `stepType()` 与流和步进函数之间的一切可赋值、可转换（`stream.cpp:85-128`、`func.cpp:529-535`）。`T..` 只接受 `T..`（元素类型相同，不做元素上的协变），以及下面"可进入流的位置"的两种。
- **资源**（S5，与"资源纳入类型"车道接口）：`StreamType` 像 `FunctionType` 一样带资源签名（`src/kernel/include/camel/core/type/composite/func.h:64-65, 184-187` 的同一套 `sem::ResourceSignature`）；类型同一性包括资源；不写子句即资源变量，按实例化填上；资源少的可用在资源多的地方。写法 `T.. uses fs`；推断：以流交付的构造的体区域与条件区域访问的资源，就是它交出的流类型的资源。
- **数组与范围可进入流的位置**：`E[n, …]` 可以放在要 `E'..` 的位置（`E'` 是沿第一维取出的元素，与 `for` 遍历数组同一规则），`Range` 可以放在要 `int..` 的位置；前端在那里插一个装入节点，就是显式写 `->stream` 得到的那个节点：库函数 `stream` 声明为核心算子 `std:op/stream`（纯、不会故障，值是 `SequenceStream`），隐式进入与显式 `->stream` 是同一个节点、同一条规则，与值进入 `T?` 的装入同一种做法（原则 2.1"每进入一层一个装入节点"；第 8 节 D3）。没有终点的范围进入流的位置是一条无尽的流（第 8 节 D9）。迭代空间上的 `->stream` 让重复以流交付（1.7）。
- **流不能进入值的位置**（新诊断 `StreamInValuePosition`，错误）：凡是期望类型已知、又不是"含流的类型"的位置——值类型的形参、类型参数 `T` 本身（`bindTypeVars` 把类型变量直接绑到流类型时拒绝，`typevar.cpp:1088-1102`；变量作为 `T..` 的元素不受影响）、运算符的操作数、`==`、打印、`constas`、`#macro` 的编译期值。消息点出位置，提示 `->collect` 或写 `loop`。所以 `println(s)` 是编译错误。
- **能放流的位置**：形参与返回值（`func pass(s: int..) => int..`）、`let`/`var` 名字、元组与结构体的字段、循环状态、分支的两臂、`T..?`、迭代空间。数组、映射、集合的元素不能（`StreamInContainer` 保留，理由改成"个数是动态的，需要动态个数时用按键分组"）。
- **lambda 不能捕获流**（`StreamCaptured` 保留，理由改成"流是区域的输入，要用就作为参数传入"）；连带：部分应用 `f<s>` 把流放进上下文实参也是捕获，同样拒绝。以流交付的 `LOOP`/`EACH` 读外层的流不是捕获（区域直接读外层值），照常可以。
- **诊断**：删 `YieldRequiresStreamHead`（号码不复用）。新诊断：`ByOnlyWithEach`、`ByKeyNotInPattern`、`ByKeyReadsOutsidePattern`（键表达式只能用模式里的名字）、`CoGroupKeyNotShared`（元组加 `by` 时键名要在每一边的模式里出现）、`IterationSpaceNotSequence`（元组迭代空间的分量不是序列）。编号接在 `registry.tsv` 现有最大号之后，`semantic.h`、`semantic.cpp`、`examples.tsv` 同步，每条配一个用例。
- 删除的诊断：`StreamConsumedTwice`、`StreamConsumedInLoop`、`TeeHintNotPositive`（号码不复用）。
- `try` 的值：块值是 `T..` 时 `try` 的值是 `T!..`（S6）。

---

## 4. 融合遍

含义本来就按融合后的循环定义，所以融合是保持含义的改写，遍只需说明它认得哪些形状；认不得的留着，由暂停帧执行。

- **位置**：`std::opt` 的一步（`std::opt` 是多个底层优化遍的调度集合），排在内联之后（交出流的函数内联之后，生产者与消费者在同一张图里）、合并公共子表达式与删死代码之前；遍的前提只是图的性质，执行器不插它。用什么写见第 8 节 D7（图内核原语 `graph::fuse(consumer: Node) => Node?` 放在 `graph.cml`，与 `inline`、`outline` 同类；找候选、决定融不融的驱动用 Camel 写进 `opt.cml`）。
- **候选**：消费者是 `for` 形式的 `LOOP`（含以流交付的 `LOOP`，即链的中间一节），迭代空间来自：
  1. 同一张图里以流交付的 `LOOP`；交出流的函数是普通函数，内联遍照常内联它，之后就是这一种；
  2. 装入节点 `stream(xs)`：改成直接遍历 `xs` 的数组或区间循环。消费者的序列输出因此从流变成数组，只在这一变化看不出来时做：消费者没有序列输出（值是 `void`），或它的读者把序列走完（`last`、`collect`、另一个被融进来的消费者）；
  3. 以上组成的链：从靠近源头的一节往后逐节融，每融一节得到一个新的生产者，再与下一节融。
  `EACH` 作生产者或消费者、`each … by`：0.3.0 不融（`EACH` 的先后不定，融合会替它选一个顺序，留给以后）。
- **改写**（生产者 `P = loop s = s0 [for y in Q] [while d(s)] do g(s, y)`，它的第 k 个位置是第 k 轮之后的 `s`；没有状态的生产者把 `g` 的值当作这一轮的值。消费者 `loop a = a0 for x in P [while c(a)] do body(a, x)`）：
  1. 改写成一个 `LOOP`：状态 `(s, a)`，初值 `(s0, a0)`，迭代空间 `Q`，条件 `c(a) && d(s)`（消费者的条件先判：消费者先决定要不要下一个位置，再由生产者判它这一轮），体 `{ let s1 = g(s, y); (s1, body(a, s1)) }`。
  2. 序列输出只收集 `a`：新 `LOOP` 的状态是 `(s, a)`，收集槽收这一轮之后的 `a`（原则 3.10 的收集输出可以不是整个状态，`loop.h` 的 collection slots），所以节点的值与消费者原来的值逐项相同，交付方式也相同（`Q` 是流时仍是流）。
  3. 效应一致：暂停执行时，第 k 轮生产者的效应先于消费者的第 k 轮（2.3 的分界）；融合后的体先算 `g` 再算 `body`，同一资源上按书写顺序，结果相同。消费者的条件变假时生产者下一轮不开始，与"消费者不再要、后面的轮不开始"一致（`generators_early_stop.cml` 钉的那件事）。生产者的形状不受限制。
- **扇出**：一个生产者有几个消费者，每个消费者融一份复制（"激活几次执行几次"，复制保持含义，带效应也一样）；只有部分消费者可融时，可融的各融一份，原生产者留给其余的。
- **`collect` 与 `fold`**：`collect` 是 `(loop out: T[] = [] for x in s do out->append<x>)->last`，`fold` 是 `(loop acc = init for x in xs->stream do f(acc, x))->last`（`docs/design/release/structures/delivery.cn.md` 第 5 节）；融合后是"每轮更新状态、只取最后一项"，原地更新与"只被取最后一项的序列不整个存下"（同页 3.7）保证不复制、不存序列。序列函数库依赖这一条（第 7 节接口）。
- **验收**：同一程序 `std::nvm`（不跑 `std::opt`）与 `std::opt std::nvm` 输出与效应次序相同（差分测试，见 S4）；融合后 `std::gir` 里链上不再有 `T..` 的边。

---

## 5. 删除清单

逐个文件；行号是 6b93e49c1a 上的，0.11 的与标了"今天"的取自 e548e310d8。删与换在同一次合并里，不留别名、不留兼容（规则"不考虑兼容成本"）。

**S0 就能删的（不依赖新实现）**

- `src/compile/src/gir/builder_linearity.cpp` 整个文件；`builder.h:1261-1287`（`StreamViolation`、`settleStreamLinearity`、`reportStreamLinearity`）；`program.cpp:1376-1380, 1389-1391` 两处调用；`builder.cpp:196-205` 里只为线性检查写的去重理由（去重本身留着，改注释）。`streamReadOnce`（声明 `builder_types.h:233-239`，定义在要删的 `builder_linearity.cpp:120`）挪到 `captures.cpp`，S0 里照旧只给捕获检查用（步进函数的形状也算，因为 S2 之前流还是那样写的）；S2 改成只看类型里有没有流，并改名。`captures.cpp:150-172` 记下的捕获违例改由捕获处直接报（原来由 `reportStreamLinearity` 统一报）。
- 诊断 `StreamConsumedTwice`、`StreamConsumedInLoop`、`TeeHintNotPositive`：`semantic.h:429-438`、`registry.tsv:638-648`、`semantic.cpp` 对应三段、`examples.tsv:260` 及同类行。
- `tee`：`src/stdlib/stream.cml:187-273`；`prelude.cml:1564-1576`（`tee_note`）；`src/stdlib/std/builtin/operators/stream.cpp`、`stream.h` 两个文件；`builtin.cpp:403`；`builtin_semantics.cpp:657-660`；`globals.cpp:2166-2194`；`profile.h:122-140`；`profile.cpp:214-217, 642-645, 676-684, 1334-1352`；`builder_call.cpp:3038-3062`（`tee` 宽度检查）。
- 用例：`tee_*.cml`（8 个）删；`consumed_twice`、`two_loops_consume`、`consumed_in_loop`、`loop_state_consumes`、`for_consumes`、`arms_consume_once`、`generators_shapes_consumed`、`range_step_consumed` 改写成验"扇出：消费几次执行几次"（两次消费打印两遍、值相同）；`splice_place.plan.toml:80-110` 换一个不用 `tee` 的用例。

**S2 随换编码删的**

- `yield` 文法与关键字：`src/parse/include/camel/parse/syntax/token_kinds.def:51`（`KwYield`）；`src/parse/src/syntax/parser.cpp:330, 462` 的两处分派与 `retStmt` 里 `yield` 的一支（0.2 列的位置）；`src/parse/src/ast/builder.cpp:885`（今天）；`ExitType::Yield`（`src/parse/include/camel/parse/ast/stmt.h:32`，`src/parse/src/ast/stmt.cpp:136, 270-271`；GCT 侧 `src/kernel/include/camel/core/func.h:43-52` 的 `to_string` 一支与 `src/compile/src/gct/builder_expr.cpp:77`）。`retStmt` 只剩 `return`，`yield` 成为普通名字；`test/plans/smoke/golden/cst.txt` 与 `ast_hashes.txt` 的金标随改重录。
- 前端生成器状态机：`src/compile/src/gct/builder_func.cpp:524-1685`（`visitGeneratorBody` 与上方注释），`builder_func.cpp:324` 的分派改成普通建体；`writesOwnYield`、`firstOwnYield`（374–395、497–520）连同它们在机器里的调用一并删；`src/compile/src/gct/builder.h:356`、`builder_internal.h:380-390`（生成器槽的零值）。
- 诊断 `YieldRequiresStreamHead` 0x206：`semantic.h:486`、`registry.tsv:695`、`semantic.cpp` 对应一段、`examples.tsv` 一行，用例 `test/cases/compile/stream/yield_head_no_stream.cml`；`builder_func.cpp:570-577` 的报出处随机器删。
- GIR 侧的机器配合：`src/compile/src/gir/builder.cpp:1189-1190, 2302-2330`；`builder.h:3117-3126`（`GeneratorSlot`、`generatorSlots_`、`activeSlots_`、`withGeneratorSlots`）；`builder_expr.cpp:508, 521, 773-775`；`ssa_env.cpp:62` 与 `ssa_env.h:78, 131` 的生成器局部变量；`builder_operator_writes.cpp:444` 一段；`captures.cpp:259-263, 272` 的 `__gen_` 豁免；`noteMachinePortOrigin`（`captures.cpp:174` 与 `builder.h:882`）若只剩机器在用就删，`builder_control.cpp:3356-3358` 的普通循环用法另看（只为线性检查记来源的话一并删）。
- 消费的机器：`builder_control.cpp:4002-4405`（`buildStreamLoop`）、3286-3301 的两处分派改成普通 `for`；`builder_call.cpp:2861-2870`（对流调用即拉取）；`builder_control.cpp:4415-4424` 的内部错误随 `yield` 一并删。
- 局部资源端口：0.11 列的全部（端口组、草稿与冻结图上的端口、算子名、`validateRuntimeLocalPorts`、读者、测试遍与计划条目、用例）。nvm 里遇到 `std:op/yield` 停下的一支删掉，`WalkAnswer::Yielded` 改名 `Delivered`，触发点改成以流交付的构造一轮结束（2.3）。
- 类型：`stream.h:13-41` 的类注释重写，`stepType` 声明（56–59）；`stream.cpp:45-50, 85-128` 改成 3 节的规则；`func.cpp:529-535`。
- 读编码的下游：`defunctionalize.cpp:818-829, 877-955, 1201 附近, 1394-1401`（流不再是函数族）；`jvp.cpp:1839-1843, 3375-3382, 5451-5455`；`transpose/members/loop.cpp:70-90, 174-380` 的流机器分支；`cpp_types.cpp:312-325, 933-941` 改成拒绝；`function_emitter.cpp:1472-1475` 的注释。
- 库：`stream.cml` 按 S2 的清单重写（下面第 7 节）；`prelude.cml:1207-1271`（`Range` 的步进闭包与 `operator for`）删，`LOOP` 遍历 `Range` 值按下标走，与 `EACH` 已有的 `runtimeRange` 同一条路（`builder_control.cpp:2627-2680`）。
- 用例：`step_value`、`step_value_signature`、`probe_pull_type`、`probe_unwrap_nullable`、`probe_var_null`、`pull_order`、`for_loop`、`unfold`、`generic_stream`、`map_three_owners`、`operator_for_needs_a_stream`、`operator_for_not_a_plain_function`、`while_effects`、`tuple_stream`、`type_signature`、`arm_error_keeps_its_diagnosis`、`capture_stream`、`type_in_container`、`type_in_collection`、`generators_loop_body_without_next_state`、`test/cases/compile/var_closure/ok_generator_body_is_not_a_program_closure.cml`、`opt/defun/stream_pull.cml`：逐个判断"验的是语义还是编码"，验语义的改写成不经 `s()`、步进函数类型与 `yield` 的写法，验编码的删；`jgir.plan.toml:82-108` 换用例。`generators_*`、`yield_*` 按第 7 节 S2 的处理原则。保留与新增的清单进 S2 的交回说明。

**S3 删的**

- `src/compile/src/gct/builder_expr.cpp:1909-1945` 里几个 `for` 子句物化 `zip` 的一段，解析器的 `eachFor (',' eachFor)*` 一并删（`src/parse/src/syntax/parser_expr.cpp:1668-1690`；第 8 节 D8）。
- `find`、`race` 的文法与建图：`src/parse/src/syntax/parser_expr.cpp:97` 的 `find`/`race` 两词、`src/parse/src/ast/builder_expr.cpp:1607-1608` 与 `RepetitionForm::Find`/`Race`、`builder_control.cpp:2543-2621` 里它们的建法；`EachJoin::First`/`Fastest`（`graph.h:404-456`）与执行计划的同名汇合按 Q8 的结论处理；今天用 `find`/`race` 写的库函数与用例改成对 `each` 的序列取 `->first`。

**文档**：0.10 列的文档随各步改；`docs/design/io-concurrency-streams/plan.cn.md` 归档。

---

## 6. 不做的

增量与反馈（`std::incremental`，0.4.0）、多机（`#shard`，0.4.0）、驻留执行本身（第 3 周 prl 单一路径）、`debug::print` 的流版本与序列函数库的定稿（"序列函数库"那一项）、`time::ticks` 与 `fs` 逐行读（各自的库车道，用 S2 的以流交付的 `loop` 写）。本规格只给它们留接口。穿过流求导在 S4 里做（融合之后流就是循环，按循环求导）。

---

## 7. 分步

每步是一张交给协调车道的卡：一枝、各自合并、各自带验收用例与读数，交回时附验收读数与 `node scripts/code-size.mjs` 的增减；同区不并行。卡里的"改"列的是主要文件，不限于此。区号用排期里的：①内核图与存储 ②执行器与故障 ③前端 ④标准库 ⑦优化器 ⑨文档 ⑩测试。

### S0　删线性检查与 `tee`（第 1 周，区③④，另碰②的 `profile`）

- 内容：第 5 节"S0 就能删的"。今天的流是步进闭包、状态随值传递，消费两次应当就是从头再跑一遍，所以删掉检查之后立即就是"扇出：消费几次执行几次"的语义，不需要别的改动。用例要实测这一点；若发现某种生成器的局部状态不随值走（状态机注释里提到的"体的单元"），两次消费互相看得见，就在交回里报出，那几个用例留到 S2。
- 验收：快层、全层无新红；改写的 8 个用例验"两次消费各打印一遍、值相同"；新增 `fanout_effects.cml`（体里带 `println` 的流被两个 `for` 消费，打印两遍）。
- 读数：`node scripts/code-size.mjs` 的减量（预计 C++ 约 −900 行、`.cml` 约 −100 行）。
- 依赖：无。与 `try` 两枝、故障是值不碰同一组文件。

### S1　nvm 的走法变成可暂停的对象（第 1 周末，区②）

- 内容：2.3 第一条：`NodeWalk` 结构与 `run(NodeWalk&) → Done/Delivered/Blocked`；`call()` 改用它；只有 `Done` 会出现，行为不变。活动帧的分配（不走 `FramePool`）与 GC 追踪的骨架一起做好，先不接任何用户。
- 改：`src/stdlib/std/nvm/nodevm.{h,cpp}`；`src/kernel/core/context/frame.h`（活动帧的分配口）；GC 根的登记处。
- 验收：结构与断言——`run` 只交出 `Done`、`call()` 经 `NodeWalk` 走，活动帧的分配口与 GC 根登记的骨架在位并有断言；nvm 的快层、全层无变化。挂起与恢复要等 S2 有了能挂起的生产者才有读数，属于 S2 的验收，S1 不造只为测试开的入口。计时读数不在构建机上取，等工作站有正式安装时另量。
- 依赖：故障是值在 nvm 上落地之后（同在区②，且都改 `call()` 的异常与故障路径）。

### S2　序列输出按迭代空间定交付方式、配方与活动、拉取协议（第 2 周开头，区①②③④，最大的一步）

- 图（①）：删 0.11 的局部资源端口；`LOOP`/`EACH` 的序列输出按迭代空间以数组或流交付（1.1），缺上界的区间对作迭代空间；良构 1.6 的前两条；编码与哈希去掉 `localPort`。改：`graph.h`、`graph_view.h`、`node_kind_table.h`、`draft*.cpp`、`graph_encode.cpp`、`graph.cpp`、`loop.h`、`canonical.cpp`、`block_form.cpp`。不碰 `stored_kinds.h`（`EachKey` 在 S7 才加）。
- 前端（③）：1.7 全部（删 `yield` 文法与生成器状态机、按迭代空间定交付与值类型）；`for x in s` 建成普通 `for` 循环；`LOOP` 遍历 `Range` 值按下标；类型第 3 节除资源以外的全部（流不再是函数、装入节点 `stream`、`StreamInValuePosition`、重载排序、捕获与部分应用）。改：`token_kinds.def`、`parser.cpp`、`parser_expr.cpp`、`ast/builder.cpp`、`gct/builder_func.cpp`、`gct/builder_expr.cpp`、`gir/builder_control.cpp`、`builder_call.cpp`、`captures.cpp`、`stream.{h,cpp}`、`func.cpp`、`typevar.cpp`、`builder_generics.cpp`、诊断四件。
- 执行（②）：2.1–2.4、2.6、2.8 前两条（按今天的故障机制）；消费者一侧进 `loop_frame.h`；nvm 在以流交付的构造一轮结束处交出（`Delivered`）；fvm 外层造配方、生产者走参考恢复；prl 同；jit 不编含流的图。`EACH` 只做迭代空间是数组或范围的那些（以流交付的 `EACH` 在 S3）。改：`src/kernel/core/rtdata/stream.{h,cpp}`（新）、`src/stdlib/std/exec/stream_runtime.{h,cpp}`、`exec_plan.{h,cpp}`（以流交付的构造的标志、捕获槽位、游标槽）、`loop_frame.h`、`nodevm.{h,cpp}`、`fvm/compile.cpp` 与对应的指令处理、`prl/taskflow.cpp`、`fvm/jit` 的不编条件。
- 库（④）：`stream.cml` 重写成以流交付的 `loop`：`unfold`、`empty`、`iterate`（`x0, f(x0), …`，含初值）、`repeat`（新）、`stream`（`from_array` 改名，签名 `stream::<T>(xs: T[]) => T..`，另有 `Range` 一个重载；声明为核心算子 `std:op/stream`，不用 `loop` 写）、`map`、`filter`（先用没有状态的 `loop` 写：`loop for x in s do f(x)`、`loop for x in s if p(x) do x`；改成 `each` 的一份定义归序列函数库那一项）、`take`、`scan`、`chunks`、`collect`、`last`（Q4）；删 `advance`、`next_where`、`pull_chunk`、`from_array`、`zip`（`zip` 在 S3 用元组迭代空间回来）。模块仍叫 `stream`，并入 prelude 是序列函数库那一项的事。
- 删：第 5 节"S2 随换编码删的"全部。
- **今天用例的处理原则**：`generators_*`、`yield_*` 以及别处用 `yield` 写的用例，验行为的照新写法改成以流交付的 `loop`（输出不变，用例名可留），验 `yield` 编码或 `yield` 专有规则（头部、语句位置、交给哪个构造、`yield` 之后的语句）的删；钉步进函数编码的按第 5 节。不在本页逐个列，交回说明里逐个写去向。
- 验收用例（`test/cases/compile/stream/`，后端 nvm、fvm、prl、jit 各跑一遍）：
  - 原样通过：`interval*`、`range_*`、`operator_for_user_type`、`comp_*`、`type_alias*` 里不用 `yield` 的；按上一条改写过的 `generators_*`、`yield_*` 输出与改写前相同。
  - 新增：`delivery_by_space`（同一个体，迭代空间是数组得数组、`xs->stream` 得流、`while` 形式得流、没有终点的范围得流；体的值是 `void` 时值都是 `void`）、`loop_scan_values`（`loop acc = 0 for x in [1, 2, 3]->stream do acc + x` 收集后是 `[1, 3, 6]`，不含初始状态）、`definition_no_effect`（定义一个体里带 `println` 的以流交付的 `loop` 但不消费，什么也不打印；第 8 节 Q2）、`fanout_effects`（S0 已有，改用新写法）、`array_enters_stream`（`func total(s: int..) => int` 收 `[1, 2, 3]` 与 `0 .. 4`）、`stream_in_value_position`（`println(s)`、`id(s)`、`s == s` 三处报 `StreamInValuePosition`）、`stream_capture`（lambda 捕获与 `f<s>`）、`stream_in_tuple_and_state`（流放元组、作循环状态）、`nested_consumption`（生产者的一轮里消费另一条流：活动套活动）、`round_effects_boundary`（`let s = loop i = 0 while i < 3 do { println("round", i); i + 1 }` 被 `loop for x in s do println("got", x)` 消费：`round`、`got` 交替打印；被 `take<1>` 消费：只打印一次 `round`；体写成 `sync` 块结果相同——D2）、`function_returns_stream`（`func nat() => int.. { loop i = 0 while true do i + 1 }` 取前 5 个；第 8 节 Q3）、`stream_fault_position`（生产者第 3 轮除零：前两个位置被消费、故障报在第 3 个位置）。
  - 删改：第 5 节列的。
- 读数：
  - 每元素拉取的代价：`func nat() => int.. { loop i = 0 while true do i + 1 }` 取 10⁶ 个求和，nvm 与 fvm 上各 10 次中位数，与 S2 之前（步进闭包）比；预期不差于之前，差了要说明原因。
  - `perf` 计划全量 nvm、fvm 计时与基线比，非流程序不慢于 2%。
  - 代码量增减。
- 依赖：S0、S1；"重复的值"一卡（第 8 节 Q1）先合或同枝；图视图读者迁移前半（排期写明先于流的核心）。最好在故障是值全后端合并之后开，那样 2.8 直接按故障值写、S6 并入；否则先按异常写、S6 再改。与 `core-edges`、`core-node-kinds`（区①）的先后按第 8 节 D11。

### S3　元组迭代空间、`each` 遍历流、`EACH` 以流交付、`each arrived` 与 `->first`（第 2 周，区③②④）

- 内容：1.4；`each` 的迭代空间收流；以流交付的 `EACH`（2.9 第一、二条）；`each arrived for …` 的解析与 `EachJoin::Arrived`（按完成收集）；`find`、`race` 删去，挑一轮写成对序列取 `->first`（2.9 第三条），库里 `find` 是 `(each for x in xs->stream if p(x) do x)->first`，`any`、`all`、`first_of` 同理（`docs/design/release/structures/delivery.cn.md` 第 5 节）；库 `first`、`zip`（`loop for (x, y) in (a, b) do (x, y)`）、`merge`（第 8 节 Q7）；删第 5 节"S3 删的"。
- 验收：`zip_streams_unqualified`、`zip_arrays_prelude` 通过；今天用 `find`/`race` 写的用例改写成 `->first` 后输出不变；新增 `tuple_space_min_length`（数组与无限流 zip，按短的结束）、`each_over_stream`（`each for x in nat()->take<5> do x * 2` 交出流，`collect` 后比较）、`first_over_stream`（无限流上 `(each for x in nat() if p(x) do x)->first` 命中即停；值逐后端相同，体里的 `println` 次数只在 nvm 上断言）、`first_over_array`（对数组取 `->first`，体里的 `println` 打印全部 n 次）、`each_arrived`（结果排序后等于按位置的结果；nvm 上是下标顺序）、`merge_*`（按 Q7 的结论写）。
- 读数：`each` 遍历 10⁶ 元素数组的计时与 S3 之前比（逗号写法物化 `zip` 改成多端口，预期变快）。
- 依赖：S2。

### S4　融合遍（第 2 周，区⑦，可与 S3 并行）

- 内容：第 4 节。
- 改：`src/stdlib/graph.cml` 与内核里 `fuse` 原语的实现（与 `inline`/`outline` 同处）、`src/stdlib/opt.cml` 的驱动、`std::opt` 的调度。
- 验收：差分测试计划（新 `test/plans/feat/opt/stream_fuse.plan.toml`）：`compile/stream/` 下全部有输出的用例，`std::nvm` 与 `std::opt std::nvm` 输出逐字节相同；另加 `fuse_chain`（**以流交付的 `loop` 作生产者、以 `for`/`loop` 消费作消费者**，融合后 `std::gir` 无 `T..` 边）、`fuse_take_effects`（同样的（流交付的 `loop` 生产者、循环消费者）里带 `println` 的体后 `take<3>`：只打印 3 次，融合前后相同）、`fuse_fanout`（一个生产者两个消费者，融两份，效应两遍）、`fuse_through_call`（交出流的函数内联后融合）、`fuse_not_applied`（以流交付的 `EACH` 作生产者不融，结果仍对；**prelude 的流 `map`/`filter`/`take` 是 EACH**，其链另加一条"不融、结果对"的用例归这里）。**按 §4：EACH 不融**（EACH 的先后不定，融了就替它选了顺序；prelude 的流 `map`/`filter` 保持 EACH，并行语义不为融合改成循环）——`D-1218-37`。
- 穿过流求导（原则 5.4 末条"流就是循环，按循环的规则求导"）：求导的入口**不替调用者跑融合**（与"不替用户提取"同一条，`graph.cn.md:324`）——融合掉的流就是普通循环，`jvp`、`transpose` 照常处理；未融合的流拒绝并点名构造（求导遍的前提写明"流已融合"），诊断说明 `opt::fuse` 只在融合把该构造整体拿掉时有用（效果消费的 loop），或改用 `->last`/`->collect` 读值后再求导。用例 `grad_through_stream`（未融合流的拒绝与 `->last`/`->collect` 两条正例）、`jvp_through_while_stream`（`while` 形式的 `loop` 交出的流，拒绝）。
- 读数：**以流交付的 `loop` 生产的链**（`loop … for x in xs do …` 交给 `loop`/`for` 消费）在 10⁶ 数组上，fvm 计时与今天的数组版 `map`/`filter`（推导式）比；目标相差 10% 以内，超了交回分析。prelude 的 `xs->stream->map<f>->filter<p>->collect`（EACH 链、不融）另记一条参考读数，不设门槛（`D-1218-37`）。
- 依赖：S2。

### S5　流类型带资源、效应在消费处（第 2 周，区③）

- 内容：第 3 节"资源"一条；2.7：以流交付的构造在定义处不是写、消费者按流类型的资源访问、函数形参 `s: T..` 不写子句即资源变量。
- 验收：`effects_at_consumption`（`let s = lines(p); println("before"); loop for l in s do println(l)`：先打印 `before`）、`effects_order_two_consumers`、`stream_type_resources`（`T.. uses fs` 传给要 `T..` 纯的形参报错，反向可以）、`timed_stream`（与"计时是时钟上的一次访问"不冲突）。
- 读数：无（语义项）。
- 依赖：S2；"资源纳入类型"车道合并之后（它定 `FunctionType` 的资源同一性，本步照抄给 `StreamType`）。

### S6　流上的故障与 `try`（第 2 周，区②③）

- 内容：2.8 全部按故障是值的机制落地：拉取回答 `Fault`、消费者那一轮得到故障值；`try` 块值是流时逐个位置转换、类型 `T!..`；活动挂在拉取它的激活下面（D6）。
- 验收：`stream_fault_position`（S2 已有，改验故障值的传播）、`try_stream`（`try { gen(x) }` 得 `int!..`，第 3 个位置是错误、之后结束）、`try_stream_outside`（`try { gen() }` 开流时故障：首步在配方构造时抛 → Failed 配方交一个错误元素后结束；`let s = gen(x); try { s }` 形因既有 `StreamCaptured`（流不可捕获）写不出，协调者 12-18 裁作废，D6 那句与此冲突时以本行为准；outside 传播由 `stream_fault_position` 覆盖）、`try_stream_effects`（故障之前的效应不回滚）。
- 依赖：S2；故障是值、`try` 语法两枝合并之后。若 S2 开工时两枝已合，S6 并入 S2。

### S7　`each … by` 与 `segments`（第 2 周末至第 3 周初，区③②④）

- 内容：1.5、2.9 第四、五条；解析器（`by name`、`by name = expr`、元组加 `by`）、`EachKey` 区域、路由执行、各组的值按 Q6 的结论汇合；库 `segments`（带状态的 `loop`：相邻且键相同的收成一段，交出 `(键, 数组)`）。
- 验收：`by_running_total`（有限输入，每组的体在金额子流上做 `loop` 累计）、`by_values`（体的值不是流时各组的值，按 Q6 的结论断言）、`by_infinite`（无限流上按键累计取前 10 个结果）、`cogroup`（订单与付款按键关联，一边缺键时子流为空）、`by_errors`（`ByOnlyWithEach`、`ByKeyNotInPattern`、`ByKeyReadsOutsidePattern`、`CoGroupKeyNotShared`）、`segments_window`。
- 依赖：S3（元组空间）；第 8 节 Q6 定下之后开工。

### S8　fvm 自己的暂停、jit 收口（第 2–3 周，区②）

- 内容：2.10 的 fvm 第二步：以流交付的循环在一轮结束处交出、活动持有帧与 `pc`、外层不再经参考恢复；jit：确认不编含流的图的数量，能编消费者的（迭代空间是流、生产者在别的图）就编，拉取经运行时调用。
- 验收：S2–S7 的全部用例在 fvm、jit 上通过，且 fvm 上不再进入参考恢复（加一个计数断言）。
- 读数：S2 的每元素拉取代价在 fvm 上再测一次，与 S2 时比。
- 依赖：S2；与 prl 单一路径（第 3 周）分开做，prl 仍用参考恢复直到驻留执行接手。

### 与其他车道的接口与先后

- **故障是值**（在做，区②）：先于 S1（同改 `call()` 的故障路径）；提供"激活的父子关系"，S6 用它把流的活动挂在拉取它的激活下面。
- **资源纳入类型**（第 1 周开工，区③）：先于 S5；它给 `FunctionType` 定的同一性、资源变量、子类型规则，S5 原样用于 `StreamType`。
- **重复的值**（第 8 节 Q1）：`loop` 的值改成各轮之后状态的序列、序列输出端口、`fold`/`->last` 与全部用例的迁移；S2 的流交付建在它给出的序列输出上。
- **序列函数库**（区④③）：在 S2、S3、S4 之后。它负责：prelude 里 `map`/`filter`/`scan`/`fold`/`find`/`any`/`all`/`first_of` 等各一份定义（`docs/design/release/structures/delivery.cn.md` 第 5 节，数组进数组出、流进流出由交付规则给出）、`->stream`/`->collect` 进 prelude、`stream.cml` 并入 prelude、`debug::print` 的流版本、诊断提示措辞。`fold`、`find` 等把输入当流遍历，未融合时每元素一次拉取，所以必须等 S4。本规格的 S2 只提供重载排序（数组实参优先选数组形参）与装入节点 `stream`。
- **图视图读者迁移**（区①）：前半先于 S2（排期已写）；S7 加的 `EachKey` 直接加在视图上，S2 删的 `PortGroup::Local` 同时从视图删。
- **`core-edges`、`core-node-kinds`、五套校验合成一个入口**（第 2 周，区①）：与 S2 抢 `graph.h`、`graph.cpp`、`node_kind_table.h`；见 D11。
- **编译前端按阶段重写**（第 3 周）：S2、S3、S7 先在现前端落地，重写按规范形的图比对带过去。
- **prl 单一路径与驻留执行**（第 3 周）：读 2.5、2.6 的接口（配方、`ExecLoop` 的流标志、可自由安排的判据、共享）。
- **`std::opt` 用 Camel 写**（第 3 周）：S4 的融合驱动已经是 Camel 写的，并进那时的 `opt.cml` 即可。

---

## 8. 风险、拿不准、需要决策者定的

### 裁定（正文已按此写好）

- **D1 流就是 `LOOP`/`EACH` 的序列输出。** 不加节点种类、边的种类、端口组：每一轮只有一个值，重复交出的序列就是收集输出（`LOOP`）或按位置、按到达收集的结果（`EACH`），以数组还是以流交付由迭代空间的类型与 `LOOP` 的形式定，结构上看得见，不另存标志。连着流的是普通数据边，区别只在执行。
- **D2 一轮是生产者里效应的分界。** 第 k 轮的效应在第 k 个位置交出之前全部做完（体区域出口的 `GATE` 等欠下的写），第 k+1 轮在消费者要第 k+1 个位置时才开始；消费者不再要，后面的轮不开始（不再被用到）。不另铺顺序边，暂停执行与融合后的循环结果相同，生产者形状不受限制（2.3、第 4 节）。
- **D3 数组与范围进入流的位置插装入节点。** 只有一个节点：隐式进入与显式 `->stream` 是同一个 `stream` 调用，`stream` 声明为核心算子（值是 `SequenceStream`），不另设 `as_stream`。同一件事一条规则。
- **D4 重复交出的值只来自它自己这一层。** 一轮的值是体区域的结果，没有越过内层构造或图边界交出的东西；块（`try`、lambda）的值是流，就是块里的值作块的出口，与函数交出流相同。
- **D5 `return` 与别处同义。** 按原则 3.9：`return` 给出它所在的块的值，不从更外层退出；在 `loop` 的体里给出下一轮的状态，也就是这一轮在序列里的值，不结束流；流在迭代空间走完或 `while` 不成立时结束，提前结束写在循环头的 `while`。
- **D6 流的活动归属拉取它的激活，不归属创建配方的激活。** 流是还没执行的计算，消费就是调用；调用函数值时被调者的激活是调用处的子激活，流同理。块的值是流时，块替它的消费者拉取，逐个位置转换就发生在这里。所以 `let s = gen(x); try { s }` 与 `try { gen(x) }` 同义，`try { sum(s) }` 收住 `s` 在求和时出的故障；配方捕获的值本身已是故障时照旧算外面。决定性的理由：定义一条流是纯的、什么也不执行，它写在块里还是块外、被遍挪到哪里，都不能改变含义；按创建处归属，挪动一个不会出故障的纯节点就会改变故障归属（2.8）。
- **D7 融合用图内核原语 `graph::fuse` 加 Camel 写的驱动。** 与 `inline`、`outline` 同类。不放行"先写 C++ 遍"的退路：原语赶不上，序列函数库就等它，不先合一份 C++ 遍再改写。
- **D8 删逗号写法 `each for x in xs, y in ys`。** 配对一律写元组迭代空间；同一件事两种写法是两条规则。语言参考随 S3 改。
- **D9 没有终点的范围可以进入流的位置。** 范围与数组一样是算好的值，遍历它不执行计算、没有效应，没有终点就是一条无尽的流；作迭代空间时重复以流交付。
- **D10 以流交付的 `EACH` 在 nvm 上逐轮顺序执行。** 每一轮交出一个值，按位置与 `each arrived` 在 nvm 上都交出下标顺序（后者的一个合法结果），不设轮转窗口；只写进 nvm 的说明，不进原则。`merge` 的交错按 Q7。
- **D11 区①先后。** S2 的区①部分（删 `Local` 端口组与 `localPort`、序列输出的交付、良构两条、编码与哈希）先单独合一小枝，`core-edges`、`core-node-kinds`、校验合一接在它后面；S2 其余部分不等它们。
- **补充：`ticks` 与逐行读不要原生来源。** `time::ticks` 与 `fs` 的逐行读都写成只有 `while` 的 `loop`；运行时只有 `RegionStream` 与 `SequenceStream` 两种形态（2.1）。
- **补充：穿过流求导在 0.3.0 做。** 原则 5.4 末条是已定的设计，不是倾向。入口不替调用者跑融合：融合掉的流就是循环；未融合的流拒绝并点名，诊断给出 `->last`/`->collect` 读值路线与 `opt::fuse` 的适用条件（S4 已加用例与判据）。

### 风险

- **R1 性能。** 没融合的流每个元素一次暂停与恢复（nvm 上是一次走法对象的进出，fvm 在 S8 之前更慢：生产者被 nvm 解释）。挡住它的是 S4 的融合与序列函数库只在 S4 之后改 prelude；S2、S4 的读数门槛见各步。若 S4 的链式读数超出 10%，序列函数库不能合并。
- **R2 帧的生命周期与 GC。** 活动帧不能用后进先出的 `FramePool`；暂停的活动持有帧，帧里的值要被 GC 找到，配方捕获的值要计入原地更新的引用计数（同期在改）。漏一处就是悬空或静默的原地修改。S1 先把分配与追踪的骨架立起来，S2 的用例里加一个"暂停期间触发回收"的压力用例（`gc_during_pause`，在消费者的循环体里分配大数组）。
- **R3 混合执行。** S2 到 S8 之间 fvm、prl 上的生产者由 nvm 的走法解释：递归计数、安全点、故障的位置与报法要与纯 nvm 一致。S2 的用例四个后端都跑，就是为了它。
- **R4 同区冲突。** S2 横跨①②③④，与在做的 `try` 两枝（③②）、故障是值（②）、资源纳入类型（③）、图视图迁移（①）、重复的值（③④）都有交集。按"同区不并行"，S2 实际只能在这些枝合并之后开。
- **R5 测试改写量。** `compile/stream/` 96 个用例、计划 118 条，要逐个判"验语义还是钉编码"；`generators_*`、`yield_*` 还要改写成 `loop`。S0、S2 的交回说明里列出每个用例的去向。
- **R6 原生栈深度。** 拉取在原生栈上嵌套；很深的流链会先撞原生栈。与调用共用一个上限与同一个诊断，不另开特例；`nested_consumption` 用例里放一条刚好超过上限深度的未融合链，验诊断。
- **R7 求导与导出只认融合掉的流。** 0.3.0 里自动微分、`std::cpp`、onnx、tiles 只认融合掉的流；入口不为调用者跑融合（`opt::fuse` 由程序显式写出，`graph.cn.md:324`）；融不掉的构造拒绝并点名。
- **R8 文档与代码的两处说法差异已定**：出口 `GATE` 欠写按代码（普通输入），改文档；`atomic` 的图表示按代码（`Atomic` 区域作 `EACH` 的体），与"`EACH` 的属性"等价。施工车道照代码现状接，不改这两处实现。

### 流语义细则的裁定

- **Q1 归属**：单列"重复的值"一卡（区③④⑩）：`loop` 的值改成各轮之后状态的序列、`while` 形式的 `loop` 交出流、库与用例迁到 `fold`/`->last`；它先于 S2 合并，S2 只在它给出的序列输出上加流交付。
- **Q2 以流交付、没人消费的重复**：不执行。效应属于还没执行的计算、在消费处发生（`docs/design/release/reference/streams.cn.md` 第 4 节）；`docs/design/release/structures/delivery.cn.md` 3.6"同步前驱"一条只对以数组交付与值为 `void` 的重复成立，那里补一句。定义了却没被消费、元素计算里有写的流，编译期给警告（负责人 2026-12-16）。"带效应的流被消费两次"待负责人定。
- **Q3 交出流的函数**：是普通函数，调用时照常执行函数体；流由体里以流交付的重复产生，函数只是把它交出来，不设"调用不执行、造配方"的特例。`docs/design/release/internals/streams.cn.md` 第 5 节那一句随之改。
- **Q4 `last`**：与 `stream` 一样是核心算子：数组取末项，流拉到 `End`、只留最后一个；`fold`、`collect` 建在它上面。
- **Q5 元组迭代空间**：任一分量是流或没有终点的范围，就交出流。
- **Q6 `each … by` 各组的值**（负责人 12-18 定）：体把一组归约成一个值时，结果按键收成映射 `Map<K, V>`（键按首次出现的先后插入），输入结束时得到——输入是无限流时永远不得到，要中途的结果就让体逐个产出；体逐个产出（体的值是流）时，结果是一条流，各组产出的元素按到达交错，无限输入上也一边来一边出。分组之后体里键以外的名字总是这一组的子流，与输入是数组还是流无关。S7 按此开工。
- **Q7 `merge`**：库函数，由运行时按到达交错几个活动（nvm 上轮转、无限流上公平）；`docs/design/release/structures/delivery.cn.md` 第 5 节那句改成这样说。
- **Q8 `EachJoin`**：图上只留 `Collect`、`Keep`，加 `Arrived`；`EACH` 唯一的读者是 `first` 时，由执行计划自己选按下标取首或按完成取首，不进图。
- **Q9 递归地交出流**：负责人 12-11 定：`...` 摊开与 `JOIN` 节点，见 `docs/design/release/structures/join.cn.md`；排在 S2 之后施工。
- **Q10 参考页**：以 D8 与 `each arrived for …` 为准，`docs/design/release/reference/repetition.cn.md` 第 3、6.2 节随 S3 改（去掉逗号写法与 `by arrival`）。
- **Q11 流结束时再交出一点**（12-11 S2 改写库时撞到；负责人 12-16 定，写入 `docs/design/release/reference/streams.cn.md` 第 3、7 节）：
  - **问题的根**：交出流的重复每轮只交出"这一轮之后的状态"，源流结束后没有下一轮，于是"攒够再交"的函数（`chunks`、`segments`）末尾没攒满的那一段没有出口。更一般地，流的结束只存在于执行器的拉取协议里（拉不到元素，循环就停），图上没有任何节点因它产出值，程序碰不到它；而交出数组的重复本来就有一次"结束时的到达"（收齐的数组），交出流的重复没有。
  - **语义**：`chunks` 交出最后不满的那一块（所有块连起来等于原序列），`segments` 交出最后一段。
  - **机制一：流以一个终值结束。** 每条流读到尽头时，除了元素还交出一个终值：交出流的 `loop` 的终值是它的最终状态；`each` 交出它迭代空间的终值（没有自己的状态，逐元素映射、筛选保留终值）；数组转来的流、字面量的终值是空；来源流由库规定。以故障结束的流，终值的位置就是那个故障（第 6 节已有"流在第 k 个位置以故障结束"，这里是它的正常一面）。
  - **终值属于一次消费，不属于流这个值**：扇出时每处消费各驱动一遍生产者（`streams.cn.md` 第 4 节），把终值做成流的属性（`s->end`）就要求再消费一遍；所以终值交给把这条流读到尽头的那个消费者，读它不另起消费。
  - **机制二：`followed_by` 把终值接成延长段。** `s->followed_by<f>` 先交出 `s` 的元素，`s` 结束时把终值交给 `f`，再交出 `f` 返回的元素；结果是流。终值是 `f` 的实参，不进作用域、不要新语法（`as` 只做类型转换，不拿来起名）。它是流代数的基本运算（重复走不了"一个空间走完换下一个"），与 `stream`、`last` 一样是核心算子；图上落成 `JOIN`：它对前一段的那次消费多一个输出端口交出终值，后一段的输入由一条数据边接到这个端口（不是段记录里的字段），带这条边的段不提前跑；不是新的节点种类，也不是第二次消费。
  - **`chunks` 写成**：`let full = loop st = (no_elements::<T>(), no_elements::<T>()) for x in s do { … }`（满块逐轮交出，终值是最终状态），`return (each for st in states if len(st.0) == k do st.0)->followed_by<func (st) { if len(st.1) > 0 then [st.1] else [] }>`（`states` 是逐轮交出状态的 `loop`，`each` 把它的终值带过来）。`segments` 同样。
  - **不加**：`finally` 一类的收尾子句（把"结束时执行一段代码"搬进语言，表达力反而更小）；把 `chunks`、`segments` 做成内核算子（把机制藏进算子）。
  - **待定**：终值的类型怎样写进流类型（跨函数边界要知道它；不写时是空）；"带效应的流被消费两次"。
