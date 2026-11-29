# 重构进度核查（只读）：五条路线与六个缺口的完成标志读数，及下一步排序

读数点：`fsh-dev` 头 `c771c5a589`（2026-11-29），工作树干净，未编译、未改源码、未提交。命令都在仓库根目录跑，`git grep` 只扫已跟踪文件。口径写在每条旁边；估计与猜测标明"猜测"。

**两处前提要先说**

- 任务书点名的交接页 `internal/reports/2026-11-29-refactor-handover.cn.md` **不存在**（`ls internal/reports | grep -i handover` 只有 11-03、11-26 两页旧的）。`task-6/23/33/225/229/238` 与 3b 的 `task-194..197` 我是从 `internal/backlog.md`（D-1127-48、D-1127-79/84/85/86）、`internal/plans/2026-11-27-cc-before-deadline.cn.md`、`internal/collab/branch-queue-2026-11-28.md` 拼的。`task-196`、`task-197` 与 3a 残留六格按该计划第 47 行"排在截稿之后"，没有开工。
- 架构第 7 节列的机械检查，脚本都有，但**没有一条接进门**：`scripts/gates.mjs` 与 `scripts/release-gate.mjs` 里的 `check-*.mjs` 清单不含 `check-edge-kind-layer`、`check-effect-facts`、`check-operator-uri-literals`、`check-references`（`grep -o -E "check-[a-z0-9-]+\.mjs" scripts/gates.mjs .github/workflows/*.yml scripts/promote.mjs scripts/release-gate.mjs | sort -u`）。而且其中两条已经读不出东西（见下）。

## 0. 规模（`node scripts/code-size.mjs`，11-26 读数 → 现在）

| 部分 | 区间 | 11-26 | 现在 |
|---|---|---|---|
| 解析 | 8–12 | 12.7 | 12.9 |
| 编译 | 15–20 | 50.8 | 52.6 |
| 内核 | 30–40 | 86.7 | 89.5 |
| 后端 | 30–35 | 49.9 | 51.3 |
| 变换骨架 | 6–8 | 13.8 | 15.3 |
| 库 | 30–35 | 52.7 | 54.9 |
| **核心合计** | 120–150 | 266.6 | **276.5** |
| `src` 里的测试遍 | 0 | 12.6 | 13.6 |

三天里六块全涨，没有一块往区间里走。代码量在增，瘦身还没有开始见效（读数事实；原因不在本页判断范围）。

## 1. 路线一：执行语义（缺口 1）

**标志**：只有语义层列举边的种类；四个后端与宏求值器不再各自解释节点；差分测试为绿。

| 项 | 读数 | 命令 |
|---|---|---|
| "执行前的前驱"共用函数 | **有**：`execute::executionPredecessorsOf`（`src/stdlib/std/exec/graph_runtime_support.cpp:153`），四种边一处列举。用户：`exec_plan.cpp` 4 处、`taskflow.cpp` 3 处（1116、2576、2690）、`tfdump.cpp`、测试 1 处。taskflow 漏顺序边的缺陷已修 | `git grep -n -w executionPredecessorsOf -- src` |
| 但函数放在 `execute`（`src/stdlib/std/exec`），不在架构写的 `runtime` | 内核里的 `rules.cpp`、`camel_pass.cpp`、`context.cpp` 反过来要引用它（见路线四的环） | |
| 边访问器仍散在各后端 | `ctrl/norm/with/sync/order/waitInputsOf` 调用数：nvm 9、**taskflow 26**、macro 24+2、exec 61、fvm 0、cpp 1。taskflow 有 15 处是 `normInputsOf(..).front()`/`withInputsOf(..).front()` 的"数组、函数"位置约定（2916–3187 的 map 族处理函数） | `git grep -c -E "ctrlInputsOf\|normInputsOf\|withInputsOf\|syncPredsOf\|orderPredsOf\|waitInputsOf" -- src/stdlib/std/<后端>` |
| `orderPredsOf`/`syncPredsOf` 在语义层以外 | 66 处 / 21 个文件（内核 `canonical.cpp` 6、`graph_edges.cpp` 5、`exec/graph_runtime_support.cpp` 8、`cml.cpp` 3、`pass.cpp` 3、`jvp.cpp`、`onnx/exporter.cpp`、`split_internal.h` 等；测试遍 `edges.cpp` 14） | `node scripts/check-edge-kind-layer.mjs`（报告模式，未进门） |
| 后端解释节点种类 | `GCNodeKind::` 引用数：**taskflow 54**（`case` 35）、cpp 44、exec 40、macro 29（`case` 15）、nvm 13、fvm 13、jit 0（jit 读字节码，不读图）。`Fill`/`Accs` 在后端已 0（已成算子） | `git grep -c "GCNodeKind::" -- src/stdlib/std/<目录>` |
| 分派循环 | 两个：`fvm/fastvm.cpp` 1921 行 + `fvm/gotovm.cpp` 1088 行；另 nvm 1320、taskflow 3303、macro 1091、cpp function_emitter 2588 | `wc -l` |
| 尾调用判定 | 3 份：`ExecPlan::tailCalls/tailJoins`（`exec_plan.cpp:2286-2301`，fvm、taskflow 读它）；`ExecPlan::directCallTailEligible/FeedsTailJoin`（nvm 读，同文件另算一遍）；cpp 代码生成器自己判（`function_emitter.cpp:538` 的 `isTailResult`，`tailCallees_`）。宏求值器没有尾调用。与文档的"三份"同数 | `git grep -n -E "tailCalls\|tailJoins\|directCallTailEligible\|isTailResult" -- src` |
| 类型转换/复制节点的执行副本 | 节点种类已删（`:op/cast`、`:op/copy` 成算子），执行落在 `builtin/operators/cast.cpp`；"6–7 份节点执行"不再成立。**但 map 族还是 5 份**：`mark_map_arr|filter_arr|reduce_arr|foreach_arr` 共 93 处 / 15 个文件（nodevm 12、fastvm 8+4、taskflow 12+6、builtin 12、builtin_semantics 13、`cpp/hof.h` 4、cml.cpp 2、prelude.cml 5）；`:mark/*_arr` 字面量 32 处。每轮各算各的 `EACH` 计划第 6 步（删内置算子与各后端内核）没做 | `git grep -c -E "map_arr\|filter_arr\|reduce_arr\|foreach_arr" -- src` |
| 区域/循环的结束规则 | 已有共用的 `loop_driver.h`（303 行）+ `loop_frame.h`（539 行），nvm、fastvm、gotovm、jit 蹦床、macro、taskflow 都包含它；**cpp 代码生成与 ONNX 导出器没用**（各自走）。`ExecLoop::Join` 只有 Position/Keep/Loop 三种，没有"提前结束/取最先命中/取最小下标"这类停止规则；find/any/all/race 的停止规则要每个消费者自己写 | `git grep -l -E "loop_driver.h\|loop_frame.h" -- src` |
| 差分测试 | 有（`test/plans/feat/para/exec_pred.plan.toml`），本次不跑 | |

判断：路线一的**第一步已完成**（共用前驱函数），但标志离得远：taskflow 与 macro 仍按节点种类与位置约定解释图，map 族 5 份没删，停止规则没进执行关系。

## 2. 路线二：事实（缺口 2、4）

| 项 | 读数 | 命令 |
|---|---|---|
| `isPure(...) \|\| hasExternalEffect(...)` 在事实层之外 | **0**：两个符号已不存在（全仓 0 命中）。`check-effect-facts.mjs` 因此**读不到家，直接 exit 2 拒绝**（"no file declares or defines 'isPure'"）——这条守护已经是空转，且文件头还在讲旧名 | `git grep -n -w -E "isPure\|hasExternalEffect" -- src`；`node scripts/check-effect-facts.mjs` |
| `nodeHasEffect`（`pass.cpp:998`） | 已改读事实 `nodeEffects(...).pure()`，注释写明"唯一判断" | |
| `nodeMayFault` 与 `effects.cpp` | `nodeMayFault` 现在被 `facts.cpp:1456`（`cannotFault` 项）读，另有 `writings_deletion.cpp:68`、`graph/read.cpp:660,663` 直接调；`effects.cpp` 仅 167 行（汇总）。节点级与图级基本同源，但"可自由安排"的 `cannotFault` 项仍经 `runtime::nodeMayFault` 而非事实自己算 | `git grep -n -E "\bnodeMayFault\(" -- src` |
| `builder_resources.cpp` 与 `runtime/resources.cpp` | **仍是两套走法**：前者 1673 行（`BodyReach`、`reachOfOper/Func/Call`、`measureInferredResources`、`orderEffectsOnOneResource`），后者 2686 行（`FootprintWalk`、`forEachUnorderedPair`、`orderIncomplete`）。已共用的只有 `core::sem::conservativeResources` 与 11-29 新合的 `sem::accessesConflict`（4 个调用点）。`resource_transition.h` 注明两处遮蔽"实现了两遍"，用一个仅测试用的桥接盯着不让它们漂开，"R3 落地时一并删" | `wc -l`；`sed -n 1,30p src/compile/include/camel/compile/gir/resource_transition.h` |
| 两套事实存储 | **仍并存**：`runtime::fact::FactStore` 100 处 / 26 文件（11-27：97 / 23）；`camel::facts::Store` 152 处 / 26 文件（11-27：17 / 8）。`Context` 同时持有两个（`context.h:161,164`）。新种类都往 `camel::facts` 里登，旧的一边没缩（净增而非迁移） | `git grep -n -E "fact::FactStore\|runtime::fact::" -- src`；`git grep -n -E "camel::facts::\|facts::Store" -- src` |
| `KindSpec<` | 31 处（`test/facts.cpp` 18、`core_facts.cpp` 10、`runtime/facts.h` 2、`rewrite/fact.cpp` 1）；内核的 `camel::facts` 核心种类在 `core_kinds.cpp`（311 行）另有登记方式——登记口径有两种 | `git grep -n "KindSpec<" -- src` |
| 四套派生缓存 | 全在：事实存储；`GCUseIndex`（`graph.h:658`，`GCGraph::uses_` 原子指针，13 处/4 文件）；`ExecPlan`（`GCGraph::execPlan()`）；资源足迹缓存（`resources.cpp:139` 的进程级静态 `FootprintCache`，按闭包修订号为键）。没有并入事实存储 | |

判断：路线二的**文字标志已满足**（原子 0），但守护脚本失效；真正未做的是"建图器与运行时是同一个资源分析"（task-197 ①，D-1127-84 已判走 `GraphView` 一套）与存储合一（task-195，B1）。

## 3. 路线三：算子定义（缺口 3）

| 项 | 读数 | 命令 |
|---|---|---|
| 编译器按算子名字的特例 | 编译器目录里按**算子 URI** 字面量的只剩造节点的 3 处（`builder_control.cpp:143,209,312`：`:op/enter|cast|copy`）；内核 `forward.cpp` 5 处（`:op/idx_arr|idx_take|slice_sub` 的前向表）、`loop.cpp:517` `:struct/append_arr`、`storage_reuse.cpp`。按**源码里的名字**判的另有：`builder_call.cpp:591`（`"slice"`）、`1828-1843`（`__rule_generic|__rule|__fact`）、`builder_control.cpp:1575,3233,4908`（`__not__`、`__idx__`、`"append"`）、`builder_static.cpp:1153`（`"range"`）、`gct/builder_func.cpp:1109`（`"len"`）、`builder_when.cpp:188-199,625-669`（一整组运算符名） | `git grep -n -E '"(:op\|:struct\|:mark)/' -- src/compile src/kernel/runtime src/kernel/core/forward.cpp`；`git grep -n -E 'name\(\) *== *"' -- src/compile` |
| URI 字面量集中度 | 全仓 725 行 / 55 个文件（不含 `.tsv`），前三：`globals.cpp` 142、`builtin_semantics.cpp` 133、`cpp/operator_rules.cpp` 115；`derivative.cpp` 41、`builtin.cpp` 33、`tiles/compiler.cpp` 21、`fvm/compile.cpp` 19、`onnx/lowering.cpp` 17、`transpose/walk.cpp` 14、`verify/translate.cpp` 13。`check-operator-uri-literals.mjs` **读数无效**：报 5631 处，因为它把任何带 `/` 的字符串（`#include "camel/..."`）都当 URI | `node scripts/check-operator-uri-literals.mjs` |
| 签名写两遍 | **仍是**：`prelude.cml` 241 个 `#op(...)`；`globals.cpp` 里每个算子再写一遍 `StaticFuncTypeResolver`（例：`:op/div_l` 在 `prelude.cml:218` 与 `globals.cpp:1821`）。`:op/div_l` 的实现点：`builtin.cpp` 3、`builtin_semantics.cpp` 2、`fvm/compile.cpp`、`verify/translate.cpp` 2，加 jit/cpp 规则表 | `git grep -c div_l -- src` |
| 纯度/故障 | `kNeverFaults` **已没有**（全仓 0 命中）；故障集中到 `builtin_semantics.cpp`（764 行）的一张表。但 `.cml` 里的 `panic` 关键字是第二份声明，`check-operator-panic.mjs`（已在 `gates.mjs`）仍在报"`:op/access_key` 抛 FieldNotFound/IndexOutOfRange 而声明没写 `panic`""`:op/fill`"等不一致 | `node scripts/check-operator-panic.mjs` |
| 一致性测试（每后端同一故障） | 没有统一的；只有按用例的差分 | |
| 求导的两套 | C++ 引擎 `src/stdlib/autodiff` 6045 行（`pullback.cpp`、`rules.cpp`）；Camel 规则集 `rulesets/jvp.cml` 2155、`transpose.cml` 1676、`vmap.cml` 664 | |

判断：纯度表和 `kNeverFaults` 已收；**签名两份、实现六七份、按名字的内建特例**是三个剩下的口子。后端实现登记（按定义标识登记）还没做，`operator_rules.cpp` 115 行 URI 就是 cpp 后端的私有登记。

## 4. 路线四：分层与内核接口（缺口 5）

| 项 | 读数 | 命令/脚本 |
|---|---|---|
| 引用检查 | **没有**。构建里有分块的 include 根（`cmake/layout-blocks.cmake`），但 `CAMEL_LAYOUT_TRANSITIONAL` 缺省 **ON**：每块拿到所有包含根的并集，"半搬的树也能编"；`scripts/` 里没有层间引用检查；`stage0-layout-violations` 那页是 11-22 的演练读数（226 行），不是现状 | `sed -n 20,26p cmake/layout-blocks.cmake`；`ls scripts | grep -i layer` 只有 `check-edge-kind-layer` |
| 层间引用现状（自写脚本，按路径粗分层，`scratchpad/layers.mjs`，只数 `#include "..."`） | 6409 条中 240 条未解析（系统/第三方）。**内核→更高层**：`kernel/execute/{entry_args,pass_spec}` → `camel/parse/ast.h`、`parse.h`、`ast/base.h`（3 文件，4 条）；`kernel/execute/camel_pass.cpp`、`kernel/runtime/rules.cpp`、`kernel/core/context/context.cpp` → `camel/execute/{executor,graph_runtime_support}.h`（`src/stdlib/std/exec` 里的头；3 文件，4 条）。**编译→库**：`compile/src/gir/builder_{call,composition,operators,operator_writes,modules}.cpp`、`gct/builder_expr.cpp` → `execute/{fault_isolation,executor}.h`（6 文件）。**库→工具**：`std/builtin/{modules,operators}/profiler.cpp`、`fvm/gotovm.cpp` → `src/tools/profiler/*`（3 文件，9 条）。核心层内部：`kernel/core/**` → `runtime/*`、`profile/*`（22 文件，31 条；Context 与 `Func` 数据持图，属路线四第一步"Context 上移"的内容） | `node scratchpad/layers.mjs .`（口径是我定的，层序见脚本；数字是下限，宽松了 `kernel/include/camel/core` 里的头） |
| 内核接口目录 `include/camel/kernel/` | 不存在；`include/` 顶层也已不存在，头文件在各块 `include/` 下。模块包含内核内部头文件的数量没有读数 | |
| `src` 里的测试遍 | 13.6k 行代码（`src/stdlib/test`，69 个文件，16399 行含注释）。**但已不属于 libcamel**：`CMakeLists.txt:346-360` 把它建成独立 `test.cmo`。所以"移出 libcamel"已做，"移出 `src`"没做，规模表仍把它记在 `src` | `node scripts/code-size.mjs`；`sed -n 344,361p CMakeLists.txt` |
| 引用/路径检查 | `check-references.mjs`：8946 条解析、**355 条悬空**；未进门 | `node scripts/check-references.mjs` |

判断：路线四**还没开始强制**。内核向上有两处真环（parse、execute 头），都落在 5–6 个文件里，修起来小；分块 include 根在"过渡"模式下什么都拦不住。

## 5. 路线五：两套实现（缺口 3 的求导部分）

| 项 | 读数 |
|---|---|
| C++ 求导引擎是否冻结 | **没冻**：`git log --since=2026-11-20 -- src/stdlib/autodiff` 50 笔；11-26 之后 20 笔（`pullback.cpp` 的 loop 磁带、分支节点、`signatures` 命名、离散结果的零余切）。这与记录一致——11-27 裁定"with_grad 走的引擎可按需补规则"，但与架构 2.4 "冻结、不再加东西"的文字不一致，文档还没改 |
| `std::cxx::*` 与 Camel 版 | Camel 版 `fold/cse/dce/inline` 在 `src/stdlib/opt.cml`（579 行，197/269/374/575 行起）；C++ 版 `std/cxx/opt/**` 7684 行。`git log --since=2026-11-26 -- src/stdlib/std/cxx` 35 笔，多为随图 API 改的跟改，并非加功能。`std::cxx::` 在 `src test docs/*.md` 里 1649 处引用 |
| 冻结参照的规模 | `code-size`：11.2k 行代码（求导引擎 + C++ 优化遍），与 11-26 的 10.9k 相比 +0.3k |

判断：路线五的第一步（Camel 版 `fold/cse/dce` 原语）有了；"求导以库为准、用户都走库"没到——`with_grad` 仍走 C++ 引擎。

## 6. 缺口 6：建图器

- `gir::Builder`：`src/compile/src/gir/builder.h` 4487 行，类体 4460 行（26–4485）；`Builder::` 成员**定义** 486 个，分在 26 个 `builder_*.cpp`（`git grep -h -c -E "^[A-Za-z_:<>,\*& ]*\bBuilder::\w+\(" -- src/compile/src/gir`）。文档的"约 86 个成员、25 个文件"口径不同，**不可比**；能比的是文件数 25→26 与行数（`builder_control.cpp` 5389、`builder_call.cpp` 3518、`builder_diagnostics.cpp` 3155、`builder_generics.cpp` 3116、`builder_when.cpp` 2626）。整个 `gir/` 51.5k 行。`visitFuncData` 之类大函数没有重新量。
- 近五天（11-25 起）的改动频次：`builder.h` **47 次**（全仓第 1）、`builder_call.cpp` 27、`builder.cpp` 21、`builder_control.cpp` 19、`gct/builder_expr.cpp` 18。命令：`git log --since=2026-11-25 --no-merges --name-only --format= -- src | sort | uniq -c | sort -rn | head`。
- 两层各报一遍的诊断：`SemanticDiag::` 枚举值在 `gct/` 与 `gir/` 两个目录都出现的 **23 个**（文档说 21；口径是"同名枚举值两处都有出现"，**不等于**同一条件在两层都查；猜测其中有若干是不同条件共用一个诊断，需逐个看）：`AmbiguousName CapturedVarWrittenAfterTheClosure CollectionKeyNotAllowed DeclaredTypeMismatch DimensionMismatch DuplicateParameter DynamicCastForbidden ImportedModuleHasErrors InvalidTypeArgument LambdaParameterWithoutType LiteralNotRepresentable OperatorOverloadInvalid PackExpansionNeedsOnePack Redeclaration RestArgumentNotLast StaticMatchPatternCannotMatch StaticMatchUnreachableCase TaggedTypeNesting TupleUnpackingCountMismatch TypeFunctionNotApplicable UnresolvedReference UsesPromiseViolated YieldRequiresStreamHead`。
- 效应与资源仍在建图器里算：见路线二。

## 7. 3a/3b 卡的当前读数（对 11-27 的基线）

| 项 | 11-27 | 现在 | 命令 |
|---|---|---|---|
| `GCGraph` 引用 | 252 文件 / 1972 | 246 文件 / 1983 | `git grep -n -w GCGraph -- src` |
| `GraphDraft` 引用 | 84 / 582 | 86 / 608 | |
| `GraphView` 引用 | — | 81 文件 / 247 | |
| `EditSession\|EditKind` | 5 / 49 | 9 / 60 | `task-194` 的编辑会话入口：有进展，未立起来 |

3a 的完成标志（`GCGraph`/`GraphDraft` 引用清到 0）没有动。

## 8. 对近期特征开发的拖累：按证据排序

证据来自你列的近几天事故，加上我读到的代码状态。**排序依据是"今天还在拖慢多少"，不是"离目标多远"。**

### 第 1：区域/循环的执行关系（路线一的剩余部分）

- **症状**：each/find/race 各自在 nvm、fvm、jit、taskflow、macro、cpp 里要写一遍停止规则；map 族 5 份内核没删；prl 漏顺序边是同一类问题的上一轮。
- **根**：`ExecLoop`（`exec_plan.h`）只记 Position/Keep/Loop 三种汇合；停止规则、故障选择、结果组装在 `loop_frame.h` 里一半、在 taskflow 里（`GCNodeKind` 54 处、位置约定 15 处）一半。cpp 与 ONNX 不用 `loop_driver`。
- **改什么**：
  1. 把"哪一轮之后不再往下、取哪一个故障、结果怎么拼"写进 `ExecLoop`（`src/kernel/include/camel/runtime/exec_plan.h`，计划构造在 `src/stdlib/std/exec/exec_plan.cpp:260-420`）与 `loop_driver.h`；taskflow 的 `selectRuntime…`/map 族处理函数（`taskflow.cpp:2916-3187`）、宏求值器（`macro/eval.cpp`）、cpp 发射器（`cpp/function_emitter.cpp`，`lowerLoop`）读它，不再按节点种类判。
  2. 做 each-node 计划第 6 步：删 `:mark/*_arr` 六个内置算子与各后端内核（93 处 / 15 文件），库函数用 Camel 写（`internal/plans/2026-11-28-each-node.cn.md` 已写好）。
- **验收读数**：`git grep -c -E "map_arr|filter_arr|reduce_arr|foreach_arr" -- src` → 0；`GCNodeKind::` 在 `std/prl`、`std/macro` 的引用降到只剩区域入口；find 带"命中后元素会故障"用例，nvm/fvm/jit/prl 四后端输出逐字节相同；`node scripts/check-edge-kind-layer.mjs` 的 `exec/`、`prl`、`macro` 计数不增。
- **规模**：大（数周级，猜测）；第一步"停止规则进 `ExecLoop` + nvm/fvm 切过去"为中。
- **与在途工作的文件冲突**：整块与 CC 车道重叠——`std/prl/taskflow.cpp`、`std/fvm/*`、`std/nvm/nodevm.cpp`、`std/macro/eval.cpp`、`std/builtin/executors/builtin*.cpp`、解析器的 each/find/race。**不要另开车道抢这些文件**：让现在做 each/find/race 的车道把"停止规则进计划"当成自己的验收，删除内核那一步排在它们合入之后。

### 第 2：建图器与运行时是一个资源/顺序分析（路线二剩余）

- **症状**：`std::opt` 在 var 数组程序上丢效应顺序（`p2.cml`，`PassEffectOrder 0x040001B1`，`opt::inline` 一遍就坏，11-29 22:00 记在 backlog）；冲突谓词要读两种表示（11-29 刚合 `sem::accessesConflict` 才收成一处）；`appendOrderDependency` 在建图器侧"零调用者"的缺陷卡（backlog 2653）；`state/module.cpp:189` 的注释也在说同一件事。
- **根**：`builder_resources.cpp`（1673 行）与 `runtime/resources.cpp`（2686 行）各走一遍；`resource_transition.h` 的测试桥接就是为了盯这个分叉。
- **改什么**：按 D-1127-84 让建图器在草稿上调用运行时的分析（走 `GraphView`，`graph_view.h` 已有冻结/草稿两个适配器）：删 `BodyReach`/`reachOfOper|Func|Call`（`builder_resources.cpp:758-950`）与 `measureInferredResources`（`:1111`），`orderEffectsOnOneResource(In)`（`:1259-1450`）改成调 `forEachUnorderedPair`；同一笔删 `resource_transition.h` 与测试遍 `test::resource_transition`。
- **验收读数**：`builder_resources.cpp` 净减 ≥1000 行；全仓只剩一处遍历资源（`git grep -c "FootprintWalk\|BodyReach" -- src` → 仅 `resources.cpp`）；`p2.cml`/`var_pipelines` 的 16 格在 `std::opt` 下 `exit 0` 且输出等于优化前；`std::gir` 的 canonical 逐类边数（data/sync/order）在"两个 commit 夹一次 draft query"程序上，改前改后各打印一次、逐字节比（backlog 2653 里写的判据）。
- **规模**：大。
- **文件冲突**：`compile/src/gir/builder.h`（47 次/5 天）、`builder_resources.cpp`、`kernel/runtime/resources.cpp`、`kernel/runtime/draft.cpp`；`stdlib/opt.cml`（PassEffectOrder 的修法在这里，CC 的遍即函数车道也在改）。**与第 6 格（SSA 补全，`lane/ssa-path`）动同一批建图器文件**（`builder_ssa.cpp`、`builder_variables.cpp`，也读写资源），不能并行。截稿（12-03）后做。
- **PassEffectOrder 的当下修法**不属于本页：它是 `opt.cml` 一条规则（backlog 已派最小化与定位）。本步是它的结构性出路。

### 第 3：把已写好的守护修好并接进门，同时切掉三处真环（路线四起步）

- **症状**：守护脚本一半读不出东西（`check-effect-facts` exit 2，`check-operator-uri-literals` 5631 条噪声），一半（`check-edge-kind-layer`、`check-references`）只报告不拦；每一次 CC 车道新加的访问都可能再长一份——这是 prl 漏顺序边类事故的预防措施，成本最低。
- **改什么**：
  1. `scripts/check-effect-facts.mjs`：符号清单换成事实层的真名（`nodeEffects`、`arrangeableKind` 周围的判断，如 `nodeEffects(...).pure()` 与 `nodeMayFault` 的组合），否则删脚本；`check-operator-uri-literals.mjs`：只认 `":op/|":struct/|":mark/` 前缀（我的 grep 用的就是这个口径，725 行）。
  2. 把 `check-edge-kind-layer`（基线 66 处）与修好的两条以"不许增加"的基线模式接进 `scripts/gates.mjs`；`check-references` 的 355 条悬空先清再接。
  3. 切环：`kernel/execute/pass_spec.{h,cpp}`、`entry_args.cpp` 对 `parse` 的 3 文件；`kernel/execute/camel_pass.cpp`、`runtime/rules.cpp`、`core/context/context.cpp` 对 `camel/execute/*` 的 3 文件（把 `executor.h`、`graph_runtime_support.h` 中被内核用到的部分下移到 `src/kernel/execute`）；`compile` 6 个文件对 `fault_isolation.h`/`executor.h`。
- **验收读数**：`node scripts/layers.mjs` 类的脚本（要正式写一个，进 `scripts/`）报 内核→parse 0、内核→stdlib 0、compile→stdlib 0；四个脚本在 `gates.mjs` 里；`CAMEL_LAYOUT_TRANSITIONAL` 缺省改 OFF 后全量构建通过（后一条要构建，本页没做）。
- **规模**：小到中（脚本小；切环中，约 12 个文件）。
- **文件冲突**：很少——`scripts/*`、`kernel/execute/*`、`kernel/core/context/context.cpp`、`kernel/runtime/rules.cpp`；compile 那 6 个文件只改 `#include` 行，但它们是热文件（`builder_call.cpp` 27 次/5 天），与 SSA 车道同动时要在同一笔里改完。**可以现在做，几乎不与 CC 车道冲突。**

### 第 4：事实存储合一，缓存并进事实（B1 / task-195、task-196）

- **症状**：每个新事实种类要选一个存储，二选一各有读者；11-27 到现在 `camel::facts` 读者 17→152 处，旧 `FactStore` 97→100（没缩）；`pass.cpp` 28 次、`facts.cpp` 24 次改动的一部分来自这里（猜测：只看到改动频次，没逐笔读）。
- **改什么**：按 D-1127-86 的口径"一个种类的迁移 = 新登记 + 读者全改问新 store + 旧登记删，三件同一笔"，先迁 `core.nodeEffects` 一条链（`pass.cpp`、`tiles/compiler.cpp`、`graph/read.cpp`、`cml.cpp`），再迁其余；`GCUseIndex` 与足迹缓存（`resources.cpp:139`）随后并入。
- **验收读数**：`git grep -c -E "fact::FactStore|runtime::fact::" -- src` → 0；`Context` 只持一个存储；`runtime/facts.cpp`（663 行）与 `runtime/core_facts.cpp`（656 行）净减；`KindSpec<` 登记口径一种。
- **规模**：大（猜测：数周）；每个种类一笔，可拆小。
- **文件冲突**：`kernel/execute/pass.cpp`（遍即函数车道在改）、`tiles/*`、`graph/read.cpp`、`std/cml/cml.cpp`、`rewrite/fact.cpp`。截稿后。

### 第 5：算子定义一份（路线三）

- **症状**：每加一个算子要改 `prelude.cml`、`globals.cpp`、`builtin_semantics.cpp`、`builtin.cpp`、`fvm/compile.cpp`、`cpp/operator_rules.cpp`、`verify/translate.cpp`、onnx 降级；`.cml` 的 `panic` 与 C++ 故障表还在互相不一致（`check-operator-panic` 正在报）。
- **改什么**：第一步只做签名——`globals.cpp` 的 `StaticFuncTypeResolver` 表（142 行 URI）改由 `prelude.cml` 的声明生成；第二步删 `.cml` 的 `panic` 或 C++ 表其一；第三步让 `fvm/compile.cpp:95`、`cpp/operator_rules.cpp`、`verify/translate.cpp` 的 URI→实现表走登记。
- **验收读数**：`git grep -c -E '":(op|struct|mark)/' -- src/stdlib/std/builtin/modules/globals.cpp` → 0；`node scripts/check-operator-panic.mjs` 的"声明没写 panic"清单为空；`check-operator-uri-literals`（修好后）计数逐步下降。
- **规模**：中到大。
- **文件冲突**：`std/builtin/**`（each-node 第 6 步也删这里的内核）、`std/cpp/operator_rules.cpp`、`prelude.cml`（18 次/5 天）。**要排在第 1 项删内核之后**，否则两边改同一批表。

### 第 6：`gir::Builder` 拆分与诊断归属

- **症状**：`builder.h` 5 天 47 次改动，每个特征（each、find、race、atomic、SSA）都要进它；全仓重编。23 个双层诊断每次改语义都要改两处（猜测，需逐个读）。
- **改什么**：先做诊断归属（"每条诊断唯一归属层"，删另一层）——小、可逐条；再按 `builder_*.cpp` 的主题把类体拆成有接口的部件（泛型实例化、静态展开、重载、诊断）。
- **验收读数**：双层诊断枚举值交集 23 → 0（命令见第 6 节）；`builder.h` 行数、`Builder::` 定义数下降；`graph.h`（359 个单元间接包含）的头文件拆分读数按架构第 9 节。
- **规模**：诊断归属小（逐条）；类体拆分大。
- **文件冲突**：`compile/src/gir/*`、`compile/src/gct/*`——与 SSA 车道、解析器 each/find/race 车道**正面冲突**。截稿后、SSA 翻默认之后做；诊断归属可以夹在中间一条一条合。

### 第 7：低优先（目前不拖慢特征）

- **路线五文字对齐**：架构 2.4 与第 5 节写"冻结，不再加东西"，实际 11-26 以来 `src/stdlib/autodiff` 20 笔；先把文档改成与 11-27 裁定一致（只许补 `with_grad` 路径要的规则），免得每次审查重新争。小，只改文档。
- **测试遍移出 `src`**：已不在 libcamel，剩下是目录搬迁（13.6k 行）；搬 `src/stdlib/test` 会碰所有加测试遍的车道，等没有在途车道时一次做。小，但冲突面大。
- **3a 的 `GCGraph` 引用清零**：1983 处 / 246 文件，无变化；`task-199..204` 排在截稿后，按目录一格一格做。

### 未列入排序、但被点名的症状：我没有读数的两条

- **`std::opt` 带绑定实参时指数膨胀**、**`std::cpp` 在 `std::opt` 之后找不到 `main`**：本次没有复现，也没找到对应的 backlog 条目（`git grep -i "exponential|blows up|bound argument" -- internal/plans internal/backlog.md` 只命中一条无关记录；`std::cpp` 找 `main` 的旧页是 `internal/reviews/questions-2026-10-29.md:1639`，当时修的是 `devirtualize` 后的调用写法）。猜测：指数膨胀与"遍对同一张图重复算派生数据"有关（第 4 项的缓存归并有助于此），但**没有测量支持**，不要据此排期。

## 9. 按文件冲突排的窗口（现在到 12-03 之后）

| 窗口 | 可以做 | 理由 |
|---|---|---|
| 现在（CC 在飞） | 第 3 项（守护修复、接门、切环）；第 6 项里的诊断归属逐条；路线五的文字对齐 | 只碰 `scripts/`、`kernel/execute`、`kernel/core/context`、`kernel/runtime/rules.cpp` 与几行 `#include` |
| 现在，由各自 CC 车道顺带 | 第 1 项第一步（停止规则进 `ExecLoop`）当作 each/find/race 车道的验收 | 文件本来就在它们手里 |
| 12-03 之后、SSA 翻默认之后 | 第 1 项第二步（删 map 族内核）；第 2 项；第 4 项；第 5 项 | 都动 `builder*`、`pass.cpp`、`std/builtin/**`、`opt.cml` |
| 最后 | 第 6 项类体拆分；测试遍搬迁；3a 清零 | 面最大 |

## 附：本页用到的临时脚本

`C:\Users\f1370\AppData\Local\Temp\claude\6f530af4f5e1150b\461f0972-e115-4b5a-9017-7621faab2ff2\scratchpad\layers.mjs`：只读脚本，按路径把 `src` 分成 10 层，数 `#include "..."` 的向上引用。层序是我定的近似（utils < core < ops < graph < facts < runtime/execute < parse < compile < stdlib < tools），没有读 `layout-map.cn.md` 的完整映射表，所以"核心层→runtime"31 条是宽口径的上界，"内核→parse/stdlib"与"compile→stdlib"的 12 个文件是确切的。要进 `scripts/` 的话，层序应改读 `docs/design/architecture/layout-map.cn.md`。
