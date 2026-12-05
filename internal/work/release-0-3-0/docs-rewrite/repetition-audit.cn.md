# repetition/ 审读附记（给决策者，不进仓库）

核对基于仓库 `Camel-fsh-dev` 当前检出，只读代码，未跑构建与测试。行号是读到时的位置。

## 一、与实现的差距（实现欠账）

### 前端与图

1. **推导式仍可建成 `EACH`**。`src/compile/src/gct/builder_data.cpp:363-401` 把 `[e for x in xs if c]` 建成 COMPREHENSION 节点；`src/compile/src/gir/builder_control.cpp:2536-2553`（`eachJoinOf`）给它一个不带 `unordered` 的 `EACH`，只在 `eachRoundsConflict` 判出冲突时（`builder_control.cpp:2762-2795`）降成 `LOOP`。设计：前端一律建 `LOOP`，并行由优化遍的改写得到（repetition 第 5、7 节）。
2. **程序写的 `each`/`find`/`race`，轮里有写就被降成有序 `LOOP`**。`builder_control.cpp:2740-2795` 与 `buildCollectedLoop`（`builder_control.cpp:4653` 起）；足迹说不出名字时还报警告 `EachFallbackToOrderedLoop`（`src/kernel/diagnostics/registry.tsv:442`）。设计：不降级，节点带"不定先后"。
3. **提交检查一律拒绝 `EACH` 体与条件里的写，不看 `unordered` 位**。`src/kernel/runtime/resources.cpp:2771-2830`（`eachBodyWrite`），在 `resources.cpp:3311` 调用。设计：带这一位的不要求轮间先后；不带的才要求轮间不冲突（现行做法对不带这一位的 `EACH` 方向是对的，`roundConflictsWithItself` 也看了修饰词）。`exclusive` 的检查已按这一位区分（`resources.cpp:3003-3017`，`nodeInUnorderedEachBody`）。另：设计里"给冲突的 `EACH` 置位、或新造带位而冲突的 `EACH` 被拒、照搬不算"这条，代码里只有"只查本次提交造的与改的"与派生来源两条近似机制（`resources.cpp:2636-2705`），没有针对这一位的检查。
4. **体的值是 `void` 的 `each` 被拒**。`builder_control.cpp:2729-2738` 报 `EachBodyGivesNoValue`（`registry.tsv:125`），说明文字把 `each` 叫作 list comprehension，并建议改写成有序的 `loop for`。设计：值是 `void`（repetition 第 2 节）。`src/stdlib/para.cml:17-23` 的 `call_for_effect` 每轮造一个 0 就是绕这一条。
5. **几个迭代空间被建成一次 `zip` 调用、物化成元组数组**（`src/compile/src/gct/builder_expr.cpp:1880-1893`），区间作空间时也就被物化。设计：几个空间是 `EACH` 的几个输入，区间按下标迭代。节点种类表允许多个空间（`src/kernel/graph/node_kind_table.h:176-179`），前端没用。
6. **有序降级时区间被物化**：`buildCollectedLoop` 把区间换成 `to_array`（`builder_control.cpp:4676-4684`）。随第 1、2 条一起消失；新的推导式 `LOOP` 要用 `LOOP` 自己的区间形式（`src/kernel/include/camel/runtime/graph.h:383-389`，`iterableForm`）。
7. **体里给外面的 `var` 赋值**：没找到 `each` 一族专用的诊断（`src/kernel/include/camel/core/error/diagnostics/messages/semantic.h` 里只有闭包的 `ClosureAssignsCapturedName`）；现在的行为未核实（未跑）。
8. **过时的注释与诊断文字**：`builder_control.cpp:2803-2806` 说 `find`/`race` 还没有前端（解析器已有，`src/parse/src/ast/builder_expr.cpp:1596-1640`）；`registry.tsv:124` 的 `ComprehensionSourceRefused` 说明仍写"推导式就是 `filter` 再 `map`"。

已对上的：`EACH` 负载有汇合方式、空间形式与 `unordered` 位（`graph.h:395-406`、`441-461`）；四种汇合方式的名字与"是否停"只有一处（`graph.h:411-435`）；规范 JSON 含汇合方式与这一位（`src/stdlib/std/gir/json/gir_canonical.cpp:1360-1370`）；`std::gir` 画成 `EACH[collect]`，带位时加 `!`（`src/stdlib/std/gir/gir_metadata.cpp:152-162`）；省掉 `do` 与两个变量时必须写 `do`（`builder_expr.cpp:1618-1636`，用例 `test/cases/consistency/comprehension/err_each_do_omitted_two.cml`）；空间长度不等是故障（用例 `each_zip_unequal.cml`）。

### 标准库

9. **`map`、`filter` 写成推导式**：`src/stdlib/prelude.cml:1355-1366`；范围版 `prelude.cml:1148-1160`。设计：`each for`。
10. **`find`/`any`/`all` 用有序的 `loop … while`**（`src/stdlib/array.cml:100-136`）；范围版 `find` 先 `filter` 再取第一个（`prelude.cml:1178-1184`），没有早停。设计：`find for`。
11. **`reduce` 是二分递归**（`prelude.cml:1401-1418`，`reduce_between`），而且 `op`、`unit` 是普通参数（`reduce(xs, op, unit)`）。设计：`loop` 套 `each` 逐层两两合并，`xs->reduce<op, unit>`（原则 11.4）。
12. **数组的 `scan` 不存在**（只有流的 `scan`，`src/stdlib/stream.cml:126`）。
13. **`first_of` 不存在；流的 `merge` 不存在**（`stream.cml` 只有 `unfold`、`map`、`filter`、`take`、`scan`、`chunks`、`zip`、`collect`、`tee` 等）。
14. **`para.cml` 仍有 `unordered_foreach`、`unordered_reduce`**（`src/stdlib/para.cml:24-46`）。设计：删；`unordered_reduce` 的"可以重排"本来就与 `reduce` 的固定合并树相抵。
15. **`LOOP` 改写成 `EACH` 的优化不存在**：`src/stdlib/opt.cml`、`src/stdlib/std/cxx/opt/`、`src/stdlib/transforms/` 都没有。`vmap` 遇到 `LOOP` 直接拒绝（`src/stdlib/transforms/vmap.cpp:946-960`），不先试改写。
16. **求导不认 `EACH`**：库一侧的变换（`src/stdlib/transforms/` 下的 `reinterp`、`split`、`transpose`）没有 `EACH` 分支；C++ 引擎明说没有梯度经过 `EACH`（`src/stdlib/autodiff/pullback.cpp:1880-1890`）。`map` 的反向、`reduce`/`scan` 按两种重复求导都依赖它（`transforms/` 的欠账，接口在本组）。

### 后端与 `std::prl`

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

## 二、旧文档里没写进新文档的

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

## 三、原则里的问题（只报，不改）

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
