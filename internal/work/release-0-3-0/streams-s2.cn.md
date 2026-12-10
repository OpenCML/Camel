> 本页并入旧页 `streams-s2-handover.cn.md`、`streams-s2-locus.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/streams-s2-handover.cn.md`（78 行，其中正文 77 行） + `work/release-0-3-0/streams-s2-locus.cn.md`（100 行，其中正文 99 行） = 178 行；本页 190 行 = 各旧页正文照搬 176 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 流 S2：交接口与落点对照

## 流 S2 的交接口（落笔前停在干净的树上） —— 旧页 `work/release-0-3-0/streams-s2-handover.cn.md`（78 行，下文原文照搬）
交接口：落笔前停在干净树上，接手的人不用重新读树。


本页是**可交接的起点**：接手的人不用重新读树。读数取自尖 `ebf1f26ea8`，枝
`lane/release-0-3-0-streams-s2` 由它起，**0 笔、`porcelain 0`、未推**。

## 一、为什么派工前先核树（三个先例，同一个形状）

| 项 | 规格说的 | 树上的实况 |
|---|---|---|
| 流 S0（删线性检查与 `tee`） | 未落 | **已落**：`0cf0730995`（12-07，57 files `+914/−2520`，`is-ancestor` exit 0） |
| 流 S1（`NodeWalk` + 活动帧） | 要做 | **已落**：`f37ea400b9`、`c5c83faa09`（`NodeWalk`/`run`/`ActiveFrameStore`/`StreamRuntime` 全在；`frame.h:672-674` 自陈"Nothing creates one yet"） |
| 值表示第一刀的 `Ref` 盒子 | 最小件 | **`rtdata` 里没有这个类**；真身是标准库 `state::Ref`（外部资源对象，本来就在计数） |

⇒ **规格页是计划，树可能已经把它做完了。** 判工前第一条命令是"它现在还在不在"。

## 二、S2 八条的现状（能验 / 不能验）

**能验**（有确定判据，可逐条 PASS/FAIL）

- `yield` 表达式与文法（不在，仍是语句：`parser.cpp:1348`、`ast/builder.cpp:879` 的 `ExitType::Yield`）
- 生产者判定与三种反例（不在；只有 `YieldRequiresStreamHead`，`gct/builder_func.cpp:523`）
- `StreamInValuePosition` 等新诊断（`git grep` 逐条 = 0）
- `stream.cml` 重写（不在，仍是 15 条声明、184 行的老步进闭包库）——**要等编码落地才编得过**

**不能验（骨架，判据只能是"构建过 + 现值计划 `fail: 0`"）**

- `loop_frame.h` 的消费者一侧（238 行，`eachIterableArray` 遇非数组直接 `RuntimeFault`）
- 拉取协议 `PullResult next(Activation&)`（不在）
- `Frame` 上的迭代表（不在；`exec_plan.h:137 cursorSlot` 有字段、**0 个读者**）
- `std:op/yield` 算子登记（不在：`nodevm.cpp:344-352` 自陈 "not registered"）
- 后端 2.4/2.6/2.8

## 三、卡点与处置

`exec_plan.h:132-137` 的注释写「活动表在**帧上**、收集器跟帧走」，而 `Frame`（`frame.h`）里没有这张表。
在 `Frame` 上加表＝改值/帧布局，与值表示那条线同区 ⇒ **不做**。本枝先做可验的前端一片。

## 四、笔 1（文法）的 9 个落点

`git grep -n 'RetStmt' -- src test scripts` = 15 处 ⇒ 9 需要、2 不用、4 随改。

```
1  src/parse/include/camel/parse/syntax/node_kinds.def:53   加 CAMEL_NODE(YieldExpr, Expr)（类别列落现有 Expr）；RetStmt 注释改 'return' dataList
2  src/parse/src/syntax/parser.cpp:461-463                  语句分派：KwYield 改走表达式入口（只留 KwReturn → parseRetStmt）
3  src/parse/src/syntax/parser.cpp:1348                     parseRetStmt 只留 'return'；新增 'yield' dataExpr 规则
4  src/parse/src/syntax/parser_impl.h:283                   加 parseYieldExpr() 声明
5  src/parse/include/camel/parse/ast/builder.h:163          加 visitYieldExpr 声明
6  src/parse/src/ast/builder.cpp:243-244 + :879             分派加 case；yield 分支拆出为 visitYieldExpr（仍产 ExitStmtLoad(ExitType::Yield) ⇒ 下游一行不改）
7  src/tools/format/fmt.h:708 + fmt.cpp:1048                加 visitYieldExpr 实现
8  src/tools/format/fmt.cpp:2358                            加 CAMEL_FORMAT(YieldExpr)
9  test/plans/smoke/golden/cst.txt:33                       CST 金标，与文法改动同一笔重录
```

不用动：`src/compile/semantic/syntax_index.cpp:288`（`:367` 是 `default: return walkChildren(node)`，子节点本就会被遍历）、
图层 `node_kind_table.h`。

**这三处是静默的**：`ast/builder.cpp:234`（表达式分派 `default` 会把新种类吞成 `Value()`）、
`fmt.cpp:2358`（格式化落 `default:2509`）、`parser.cpp:461`（语句分派不改则 `yield` 永远进不了表达式位置）。
**它们都不会红。** 找法不是回忆，是**用旧种类当真值扫一遍**。

## 五、下一步的命令顺序

1. 改完 1–8 → `node scripts/check-grammar.mjs --write`，贴自检 rc=0
2. `camel-remote.ps1 -Plan test/plans/smoke -UpdateGolden -Entry <cst 那条>`：**重录那趟 FAIL 是正常的**（它就是"快照过期就红"）
3. 只读再跑同一份 → 期望 PASS
4. AST：`-Plan test/plans/feat/parse -UpdateAstHashes`
5. 点名 `parse` + `fmt` + `smoke` → 三份 `[SUMMARY]`，`fail: 0`
6. 新增 `test/cases/tools/grammar/yield_expression.cml` + 计划登记
7. `169` 红表逐名比：新红 0

## 六、四笔拆法与理由

1. **文法**（本页第四节）——单列因为 `NK` 是新节点种类，`ast_hashes` 会全量跳一次，与语义改动混一笔就读不出是谁变的
2. **生产者判定**（头写流类型且体里有交给它的 `yield`；`loop`/`each` 表达式体里有 `yield` 且值被用）+ 三种反例
3. **`StreamInValuePosition`**（`println(s)`、运算符操作数、`==`、`constas`、`#macro` 编译期值）
4. **余下新诊断**（`YieldOutsideStream`/`YieldInCondition`/`YieldCrossesGraphBoundary`/`ReturnValueInStream`/`ByOnlyWithEach`/`IterationSpaceNotSequence`）+ 计划登记

`stream.cml` 重写不在本枝：它一开工会改三个 `test/plans/feat/compile/stream*` 计划的用例面，**单独一张卡**。

## S2 落点对照（只读） —— 旧页 `work/release-0-3-0/streams-s2-locus.cn.md`（100 行，下文原文照搬）
落点对照：只读，读数基准与前提写在节内。


读数基准：枝 `lane/release-0-3-0-streams-s0` @ `149d7b1970`（`origin/integration` `4eeced5db0` + S0/S1 三笔），2026-12-07 17:0x +0800。**没有构建、没有跑计划**：下面只有 `git grep`、`git log` 与文件读取。行号都是本枝的；spec 的行号是 `6b93e49c1a` 上的，树已前进（抽查：`visitGeneratorBody` 524→552，`prelude.cml` 的 `operator for` 1207→1266，`stream.cml` 的 `tee` 段已随 S0 删净、文件 273→184 行）。

本页的目的：把 `streams-core-spec.cn.md` 第 7 节 S2 那一张卡，落到**本树实际存在**的文件上，并指出哪几块可以在构建机冻结期间先写。不改规格、不定语义。

## 0. 判断

1. **S2 的"改"列要按本树核对，不能直接当路径用**：三个"新文件"里只有 `src/kernel/core/rtdata/stream.{h,cpp}` 真的不存在，`graph_encode.cpp` 与 `region_roots.cpp` 都在、但在别的目录（`src/compile/src/gir/graph_encode.cpp`、`src/kernel/runtime/region_roots.cpp`）；`graph_view.h`、`node_kind_table.h` 在 `src/kernel/graph/` 而不是 `src/kernel/include/camel/runtime/`。本树落点见第 1 节。
2. **D11 点名的区① 小枝是净新增，可以现在写**：`PortGroup` 只有三个值（`Normal = 0`、`Context = 1`、`Capture = 2`，`src/kernel/graph/graph_view.h:199`），`localPort` 全树 **0 处**。加 `Local` 与出口端口声明不碰任何既有语义。
3. **执行侧可以不带 `yield` 先跑通一条线**：`SequenceStream`（数组或范围进流的位置）只是"持有那个值 + 下标加一"，不暂停、不要帧、不要生成器改写；配上一个能消费 `SequenceStream` 的 `loopTest`，就是"流是值、拉取协议、消费者"三件事的完整闭环。这是**排序建议**（第 4 节 S2b），不改语义，需要决策者点头。
4. **S1 留的接口够 S2 接，不必再动 `NodeWalk` 的形状**（第 3 节四个接点）。
5. 这一枝最大的单项工作量是 R5 的用例判读（`compile/stream/` 96 例、计划 118 条），现在写不了：新语法与 `StreamType` 都还没有。
6. **`each` 收流是目标，"`each` 不接受流"是还没实现的现状**：负责人的原则待定清单第 27 条已经裁定"凡是 `for` 能遍历的，`each` 都能遍历——数组、范围、字符串与映射、流（元素到一个开一轮）；`find`、`race` 同头"，记进 `docs/design-principles-log.cn.md` 的负责人裁定即时生效（同处取代了"流不行"）。所以本页与 `streams-core-spec.cn.md` 第 1 节的排期按"`each` 收流"写：验收条目随 S2b/S2c 落地，在那之前标"等流的核心"，**不写成期望被拒**；`ComprehensionSourceRefused` 对流的措辞也据此不改（流的核心落地后，这条诊断对流不再出现）。推而广之：判断"某形状被拒是既定策略"之前，先查那份日志有没有相反的裁定。

## 1. 条款 → 本树落点

区① **图与编码**

| 条款 | spec 写的 | 本树落点 | 现状读数 |
|---|---|---|---|
| §1.1 `Local` 端口组（D1） | `graph_view.h`、`node_kind_table.h` | `src/kernel/graph/graph_view.h:199` 的 `enum class PortGroup`；`src/kernel/graph/node_kind_table.h` 的端口组表 | 值 0/1/2 已用，`Local` 是第 4 个 |
| §1.1 出口端口声明 `localPort` | `graph.h`、`graph_view.h` | `src/kernel/include/camel/runtime/graph.h`（图的声明）+ `graph_view.h`（视图读它）+ `src/kernel/include/camel/runtime/graph_exit_type.h`（`GraphExitBehavior`，现 61 行） | 全树 0 处，净新增 |
| §1.6 良构三条 | `consistency.cpp` | **不是** `src/kernel/graph/consistency.cpp`（那是"同一张图读两遍——草稿与冻结图——两边答案必须相同"的对照检查）；提交检查的入口是 `src/kernel/runtime/graph.cpp` 的 `validateRuntimeGraphPayloadImpl`（每次提交与每次编码都跑的那道印，同文件 597 行起；旁有 `validateRuntimeRegions`、`validateRuntimeBranchArms`、`validateRuntimeGraphTypes`、`validateRuntimeLoopInterface` 可照抄形状）。三条落在 `validateRuntimeLocalPorts`，在端口 `validateRef` 之后调用 | 已写（第 6 笔 `c03a078db6`，+142）；今天没有图带 `Local`，三条空跑 |
| §1.6 编码与哈希 | `graph_encode.cpp`、`draft_clone.cpp`、`block_form.cpp` | `src/compile/src/gir/graph_encode.cpp`（草稿到冻结图）、`src/kernel/runtime/draft_clone.cpp`、`src/kernel/runtime/canonical.cpp`（"canonical order and numbering of a frozen graph"）+ `src/kernel/runtime/block_form.cpp`（内容哈希） | `localPort` 要过这四处的编码、克隆、编号与哈希 |
| `loop.h` 体区形参多一个 | `loop.h` | `src/kernel/include/camel/runtime/loop.h` | — |
| 良构检查的负例车 | — | `test/passes/test/` 的 C++ 测试遍（`test/passes/test/commit_checks.cpp` 与 `commit_checks.h` 就是"一个遍留下拒绝的东西、计划读它的输出"这种形状），计划条目用测试遍跑 | 负例**不需要流程序**，但需要构建 |

区③ **前端**

| 条款 | 本树落点 | 现状读数 |
|---|---|---|
| §1.7 全部（`yield` 表达式与文法、生产者判定、端口与连线、新诊断） | `src/parse/src/syntax/parser*.cpp`、`src/compile/src/gct/builder_func.cpp`（`visitGeneratorBody` 现 552 起，spec 的 524–1685 已偏移）、`builder_control.cpp`、`builder_call.cpp`、`captures.cpp` | 生成器机器就是这 1000 余行，S2 删它 |
| §3 类型（`T..` 不再是函数、可进入流的位置、`StreamInValuePosition`、捕获、诊断编号） | `src/kernel/core/type/composite/stream.{h,cpp}`（`stepType` 现 `stream.cpp:45`）、`func.cpp:530-534`、`typevar.cpp`、`src/kernel/diagnostics/registry.tsv` + `messages/semantic.h`（S0 已删三条，新号接最大号之后） | `stream.cpp` 现 133 行 |

区② **执行**

| 条款 | 本树落点 | 现状读数 |
|---|---|---|
| §2.1 流的值：配方（`RegionStream`/`SequenceStream`） | `src/kernel/core/rtdata/stream.{h,cpp}`（新）+ `src/kernel/include/camel/core/rtdata/stream.h`（新）；样板是同目录的 `func.h`/`array.h` 与 `func.cpp` | 两个文件都不存在 |
| §2.2 配方、活动、`SequenceStream` 拉取、后端恢复的安装 | `src/stdlib/std/exec/stream_runtime.{h,cpp}`（新，落 `src/stdlib/std/exec/include/camel/execute/stream_runtime.h`）；安装方式照 `src/kernel/include/camel/execute/pass/detail/graph_caller.h:44` + `nodevm.cpp:1210-1239` 的 `GraphCallerInstalled` | 同目录已有 `exec_plan.cpp`、`graph_runtime_support.cpp`、`fault_isolation.cpp` |
| §2.2 消费者一侧（`loopBegin` 开活动、游标槽、`loopTest` 拉取、关活动） | `src/stdlib/std/exec/include/camel/execute/loop_frame.h`（`loopBegin` 现 326 行；`loopTest`/`loopEnd`/`giveBackOpenLoopsOfEveryFrame` 同文件）+ `ExecLoop`（`src/kernel/include/camel/runtime/exec_plan.h:103` 加游标槽） | 三个后端都经 `stepLoops`/`LBEG-LTST-LEND` 读同一份 `ExecLoop`，改一处三后端同时生效 |
| §2.4 外层遇到出口为流的构造（跳过 + 造配方） | `src/stdlib/std/exec/exec_plan.cpp`（`packsItsInputs` 现 941，spec 说 920-955 的那处引用计数推广点就在这）+ `nodevm.cpp` 的 `run()` | — |
| §2.3 `yield` 由解释器自己处理、返回 `Yielded` | `nodevm.cpp` 现有"解释器自己处理一个算子"的位置是故障隔离节点（`nodevm.cpp:1092-1131`）；新版按 D2 在 `run()` 里返回 `Yielded` | S1 已把 `run()` 的形状与位置备好 |
| §2.3 递归上限 | `nodevm.cpp:283` `requireRecursionRoom`（调用点 743、816、1111） | 拉取共用它，不另开 |
| §2.10 fvm/prl 走参考恢复、jit 不编含流的图 | `src/stdlib/std/fvm/compile.cpp`、`src/stdlib/std/prl/taskflow.cpp`、`src/stdlib/std/fvm/jit/` | S8 才给 fvm 自己的暂停 |

区④ **库**：`src/stdlib/stream.cml`（现 184 行，`tee` 已随 S0 删净）、`src/stdlib/prelude.cml`（`Range` 的 `operator for` 现 1266、步进闭包段在它之前）、`src/stdlib/std/builtin/operators/stream.{h,cpp}` 与 `builtin.cpp` 的注册点、`src/kernel/core/operator_table.h`（`std:op/stream` 的声明）。

## 2. 区① 小枝（D11 先合的那一枝）

- **规模**：`PortGroup::Local`（`graph_view.h:199` 加一个值）、`localPort`（新：`graph.h:600` 的 `GCGraphNativePayload` 加一项 + `graph_view.h:363` 的 `ports(PortGroup)` 读它 + `graph_exit_type.h` 的出口行为读它）、良构三条（`graph.cpp` 的 `validateRuntimeLocalPorts`，**不是** `graph/consistency.cpp`）、`Local` 进编码四件（`src/compile/src/gir/graph_encode.cpp`、`draft_clone.cpp`、`canonical.cpp`、`block_form.cpp` 的内容哈希）。都是加法。
- **不撞语义**：`Local` 是第 4 个端口组，不是新节点种类、不是新边种类（D1 已裁定）。
- **表示能力的边界（要报规格作者）**：`localPort` 按规格是**单数**（payload 0 或 1 项、draft 一个引用、clone 结果一个引用），所以良构第 1 条的"恰一个"只能问成"有／没有"；**"两个 `Local` 端口"由构造不可表达**。这不是实现的缺陷，是表示的边界：将来若要检查能拒绝"两个"，draft 与 payload 都要改成列表——那是**规格改动**，不是实现细节。
- **`PortGroup` 的穷尽性靠人审**：全树**没有 `switch(PortGroup)`**（`git grep 'switch.*[Pp]ortGroup'` 空），所以加第 4 个值编译器不会提醒漏改的地方。使用点 207 处、41 个文件；其中只枚举 `{Normal, Context}` 的 6 处是"一次调用的实参分段"（`chain_place.h:75`、`node_kind_table.h:284`、`loop.cpp:176`、`operator_instance.cpp:90/138`、`program_emitter.cpp:536`），`Local` 不是实参段，**一处未改**；`inputs`/`users` 的 `default:` 已覆盖 `Local`（返回空）。下一个加端口组的人同样要人审，别指望编译器兜底。
- **会撞文件的是谁**：`core-edges`、`core-node-kinds`、五套校验合一（同改 `graph.h`/`consistency.cpp`/`node_kind_table.h`）。D11 已定它们接在这一小枝后面，所以这一小枝自己先合、单独取读数。
- **验收不需要流程序**：良构三条的负例写在 `test/passes/test/` 的 C++ 测试遍里（`commit_checks.cpp` 那种"遍留下被拒绝的东西、计划读它的输出"的形状），`Local` 端口进编码用图比较（`canonical`/`jgir` 一类）验。仍需要构建，但放开后一趟读数就能验，不必等 S2b–S2d。这是冻结期间最值得先写的一块。

## 3. S1 留下的四个接点

| 接点 | 现在 | S2 要改的 |
|---|---|---|
| `nodevm.cpp:442` `run(NodeWalk&)` | 主循环 `for (walk.position = 0; ...)`，只返回 `Done` | `yield` 处返回 `Yielded(value)`；`each … by` 的子流读空处返回 `Blocked` |
| `nodevm.cpp:350-362` `call()` 的收帧 | `Done` 之外没有回答，所以无条件 `releaseTailFrames` + `framePool_.release` | `Yielded`/`Blocked` 时帧不收回，交给活动对象（注释里已写明这是 S2 的决定点） |
| `frame.h:742` `ActiveFrameStore` | 无创建者；`acquire`/`release`/自己的 GC 根登记都在 | 活动对象（`Stream` 的活动）持有它，帧在挂起期间被 GC 找到 |
| `frame.h:626` `FramePool::traceFrame` | 池的 tracer 与 store 的 tracer 共用这一处 | 不改：S2 的活动只借它 |

## 4. 建议的拆卡与顺序

S2 一张卡跨 ①②③④，第 2 周落地的前提是 R4 里那几枝先合。若决策者要把它拆开单独排，下面这个切法每一步都能独立合并、独立读数：

- **S2a（区①，D11 先合）**：第 2 节那一小枝。只验编码与良构，不碰执行。
- **S2b（②，不依赖 ③）**：`Stream` 值两种形态 + `stream_runtime` 的配方/活动/`SequenceStream` 拉取 + `ExecLoop` 游标槽 + `loopBegin`/`loopTest` 接上 + `std:op/stream` 声明 + 数组/范围进流的位置（隐式与显式同一个节点，D3）。用户是 `array_enters_stream` 与 `operator_for_user_type` 这一类**不需要生成器**的程序。
- **S2c（③）**：§1.7 与 §3 —— 生成器机器拆掉、`yield` 换成普通构造、类型规则、诊断。
- **S2d（②）**：`yield` 进 `run()`、暂停帧、参考恢复、`2.4` 的配方生成、`gc_during_pause`（R2）。

**选择 S2b 在 S2c 之前的理由**（这是本页唯一需要决策者确认的排序建议）：拉取协议与流的值形态不需要暂停，数组/范围是它们的最小用户；先把它跑通，S2c 的生成器改写与 S2d 的暂停帧就各有自己的读数，不必等一整张卡。风险是 S2b 改 `ExecLoop` 与 `loopTest`，而 S2c 也要动循环的建法——两卡同区②，按"同区不并行"要串行。若决策者认为拆开不划算，就按 spec 原样一张卡，本页第 1 节的落点仍然照用。

## 5. 放开后要取的读数（本页只读，一项没跑）

1. S2a：良构三条的负例 + `Local` 进编码的用例；`-Check` 里 `plan-fields`、`plan-dir-markers`、`ast-hashes`（图上用例是 `.cml` 则要记录行）。
2. S2b：`array_enters_stream`、`operator_for_user_type` 在 nvm/fvm 上逐字节一致；快层无新红。
3. S2c/S2d：spec §7 S2 那份"原样通过 / 新增 / 删改"清单，四后端各跑一遍；每元素拉取代价（10⁶）与 `perf` 非流程序不慢于 2%。
4. R5 的用例去向表（96 例 / 118 条）：施工时逐条判"验语义还是钉编码"，进交回说明。

## 6. 检查与用例的就位情况（第 6、7 笔）

**检查**：`src/kernel/runtime/graph.cpp` 的 `validateRuntimeLocalPorts`，从每次提交都跑的印 `validateRuntimeGraphPayloadImpl` 调用（**不是** `graph/consistency.cpp` —— 那一份是"同一张图读两遍、两边答案必须相同"的对照检查，页里原先指错了文件，第 6 笔已改）。

两条边界要下一个人先知道，否则会把"空跑"当"有效"：
1. **两条检查今天没有对象可查**：第 2 条（端口的读者只能是 `yield` 或出口 `Gate`）与第 3 条（`yield` 第一个输入在所在或祖先区域）按算子 URI `std:op/yield` 识别，而这个算子**今天全树不存在**（随前端那一块才加），所以两条对每张图都空跑。这是"检查已就位、没有对象可查"，**不是"检查有效"**；注释里也这么写。等 `std:op/yield` 出现那天要重看这两条的形状。
2. **第 1 条只问"至多一个"，不是漏问了"恰一个"的另一半**：§1.1 规定图出口是不是流**由局部端口本身表示**（"结构上看得见，不另存标志"），所以"该有而没有"在这层没有第二个凭据可比；而"两个"由构造不可表达（payload 0 或 1 项、draft 一个引用、clone 结果一个引用）。要能拒绝"两个"是**规格改动**，不是补一个 `if`。

**用例**（`test::local_port`，`test/passes/test/local_port.{h,cpp}`，用例 `test/cases/opt/commit_checks/local_port.cml`，条目 `test/plans/feat/opt/commit_refusal.plan.toml` 的 `commit_refusal.local_port`）：
- **已有**：① 负例——端口被既不是 `Gate` 也不是 `yield` 的 `OPER` 读（`lp_read`）；② 负例——把不是 `PORT` 的节点当局部端口（`lp_none` 无端口时退到出口节点）；③ 正例——`lp_ok` 的参数无人读，提交应发布（**它的结果由放开后第一趟读数定**：前端会不会把没被读的形参留成图上的端口，这由前端决定，不由检查决定；条目因此只断言"到达了 `lp_ok`"）。
- **还没有**，等前置到齐再补，不是 TODO 代码：④ 负例"出口是流却没有局部端口"——要前端先能造生产者（S2c）；⑤ 负例"`yield` 第一个输入指向链外端口"——要 `std:op/yield` 存在（S2c）。

**还不能证的（别当成绿）**：
- **到达 ≠ 绿**：`lp_ok` 那一支只钉"遍到达了这张图、提交给了答案"，**不是**"这一支通过"。前端是否把没人读的形参留成图上的端口，由前端决定；发布还是拒绝，由放开后第一趟读数决定。读到那一行之前，这一支是"还没问"，不是证据。
- 第 2、3 条检查（读者限制、`yield` 写哪儿）今天对每张图空跑，因为 `std:op/yield` 不存在；用例 ④⑤ 同理。**"检查在、用例在"不等于"验过"**——放开后要么读到拒绝/发布的原话，要么补用例，二者缺一都不算数。

