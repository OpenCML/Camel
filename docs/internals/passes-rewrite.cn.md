# 遍与改写：遍的框架、规则引擎、`graph` 模块与优化器

这一篇回答：流水线上的名字怎样变成对程序施加的遍；改图的三条路（C++ 遍、规则、Camel 写的遍）怎样落到同一个草稿与提交；带多种写法的值、规则引擎、`graph` 模块、优化器各自的边界。读者是改遍驱动、规则引擎、`graph` 模块或 `opt` 模块的人。设计见 [遍与流水线](../design/passes/README.cn.md)、[图编辑](../design/graph-editing/README.cn.md)、[优化器](../design/optimizer/README.cn.md)。

## 1. 职责

整个运行是用户写出的遍序列对图做的多阶段重写（原则 10.1、10.2）；遍的名字、文档、参数只在标准库的一条 `native func … from 'uri'` 声明里写一次（原则 8.8），C++ 只贡献实现。本组件管：

- **遍的框架**：名字到声明与实现、按声明类型绑参数、对程序施加、与调试器和命令行之间的钩子。它不改图（归提交），不执行程序（归后端）。
- **改写**：带多种写法的值（饱和只加、提取再选）、规则编成引擎对象并应用、`graph` 模块给 Camel 的句柄与编辑算子。三条路写到同一处：一张草稿，经同一个提交收口。
- **优化器**：优化遍是 Camel 写的函数（模块 `opt`），`std::opt` 是它们的 Camel 组合；同名 C++ 实现在 `std::cxx::` 下，作表达力与性能的对照。

## 2. 边界与接口

- 遍的基类与三类：`src/kernel/include/camel/execute/pass/base.h#GraphIRPass`（`apply(program, os)`，消费了程序返回 `nullptr`）、`src/kernel/include/camel/execute/pass/opt.h#RuntimeGraphRewritePass`、`pass/trans.h#GraphTranslatePass`、`pass/sched.h#GraphSchedulePass`（另有 `applyFrom`、`executesTheProgram`，答"否"的是 `NopPass`）。能力声明：`acceptsWritings`、`parameterGraphIds`。
- 解析与施加：`src/kernel/execute/pass.cpp` 的 `resolvePass`、`operatorUriOf`、`requireKnownPasses`、`applyPassesDetailed`、`applyRegisteredPass`、`checkPassBoundary`；执行器层接线 `src/kernel/execute/executor.cpp#installExecutorLayer`；读文本的接口 `pass_declarations.h#PassSourceReader`（实现 `src/parse/src/pass_declarations.cpp`）。
- Camel 遍：`src/kernel/execute/camel_pass_applier.cpp#makeCamelPassApplier`、`camel_pass_tools.h#CamelParam`。
- 写法与规则：`src/kernel/include/camel/runtime/writings.h`（`WritingStore`、`DraftWritings`、`CostModel`、`RewriteLog`）、`runtime/rules.h#compileRule`、`runtime/draft.h`、`src/stdlib/rewrite/`（声明 `src/stdlib/rewrite.cml`）。
- `graph` 模块：`src/stdlib/graph.cml`、`src/stdlib/graph/handle.h#HandleKind`。优化器：`src/stdlib/opt.cml`、`src/stdlib/rules.cml`、`src/stdlib/std/cxx/opt/`，C++ 遍的声明只在 `src/stdlib/std.cml` 的 `namespace cxx`。
- 遍调草稿与提交（[graph-store.cn.md](graph-store.cn.md)）、读事实（[facts.cn.md](facts.cn.md)）；调度遍调后端（[nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)、[prl.cn.md](prl.cn.md)）。

## 3. 不变式

遍的框架：

1. 遍的名字、文档、参数只有标准库声明一个来源；C++ 只按算子 URI 登记实现，一个 URI 一个内核，第二次登记被忽略；登记只在库加载时发生，`import` 不执行代码。
2. 整张遍表在任何东西运行前整体解析与检查；未知名字、不合法参数不会让半条流水线跑起来；找不到声明时不退回无声明的内核。
3. 遍的失败只有抛异常（转成带遍名的内部错误）与错误值（`failWithErrorValue`）两种；错误值由驱动报告一次，之后的遍不运行；编译期可判定的失败是诊断。
4. 编译在遍之前结束，流动的只有运行时程序；遍的前提只能是图的性质，驱动不补插步骤。
5. 内核不依赖解析层与执行器层的实现：接口在内核声明，实现在装载时装入；装上之前问内核是接线错误，不给默认。
6. 遍后快照同步调用，图指针只在调用期间有效；同一警告在同一位置在一条流水线里只发一次。
7. 遍边界在每种构建里对每个遍都问效应包含（`passBoundaryViolation` 的效应包含一项）：Camel 遍与原生遍一样被问，没有构建档位豁免。Camel 遍只经 `graph` 模块改图，但 `inline` 能拼进带访问的节点，且交回的图未必经过提交，所以"样样都不用问"不成立。边界只问闭环内容变过的图：边界记下上一次答过的每张图版本与它引用、调用到的图版本，一张图的版本变了、引用的图换了另一张或另一版、或它可达的图里有这样的图，就重问它；其余图沿用已答结果与足迹。遍一张图没改（拿到的图版本与表都没变）就一步不算；改过的图每张问一次、其调用者随它一起问，足迹每张只走一次。

写法与规则：

8. 带多种写法的图不是可执行状态（`GCGraph::executable()` 为假）；遍驱动在每遍之前问 `acceptsWritings`，不收的得 `PassNeedsExtraction`，驱动不替程序提取。
9. 写法日志是内容，`sameContent` 比较它，验证器逐条核对；类按许可上下文分层，类根是类内最小节点，结果与合并先后无关，许可或区域不同的节点永不合并。
10. 规则只加节点、不改输入，节点一级无环，提取不选读自己的写法；草稿里有写法时改或删节点成员一律拒绝，除非在引擎自己开的 `WritingScope` 里。
11. 饱和预算只计数、不按时间；同样的规则、图、预算给同样的写法；被预算截断的一轮整个收回，可从截断处接着跑到同一不动点。
12. 一次 `rewrite` 调用是一次编辑，中途出错草稿回到调用前（`ApplicationMark` 同时记草稿存档点与写法日志位置）；规则条件没有效应。
13. 规则成为值时编译一次，引擎执行编译好的 `Rule`；模式里只能有算子、常量与形参，否则 `RuleCompileError`。
14. 提取之后图回到可执行状态，只保留带副作用或顺序的节点，以及从图点名的东西可达的纯节点。
15. `RewriteLog` 为空指针时不记、不分配；`explain` 为假时答 `NoAttribution`。

`graph` 模块：

16. 句柄是种类加图内编号并持有读出它的那一版；草稿里的句柄随会话结束失效，之后读或编辑是错误（`src/stdlib/graph/read.cpp#requireOpenDraft`）。
17. 块外读图是带 `uses graph` 的普通调用，交回事实、不带节点身份；节点与匹配只活在 `edit` 块与规则里，块恰好冻结一次，块体失败则不冻结。
18. 带多种写法的草稿上，除加写法与并类外的编辑当场失败并指出源码位置。

优化器：

19. `opt::` 与 `std::cxx::` 同名遍对同一程序产出规范文档逐字节相等的图（`test/plans/feat/opt/cxx_isolation.plan.toml` 守）；代数律只写在 `src/stdlib/rules.cml` 一处。
20. `std::opt` 把去函数化写成自己定义里的一步；调用者交来的规则与标准律一起跑，标准律在前。
21. C++ 遍的屏幕必须是遍所读事实的超集（`check_screens` 守）。

## 4. 关键数据结构

**登记与参数**：登记的键是算子 URI（`std:opt`），不是流水线写的名字（`std::opt`）；`#op('module:name')` 是二者相遇的唯一处。`params.h#PassDescriptor` 含 `make`、`params`（仅无 `.cml` 声明的遍用）、`readsTags`、`checkParams`（类型放行而遍自己拒绝的值）。参数按声明类型读：`bool`、`int`、`float` 取同类型常量，`string` 取词里文字，`int[]` 取数组常量，`T?` 可取 `null`，函数类型取 `<模块>::<函数>`（无默认值）。`<模块>::<遍>` 会先导入该模块。`std::run` 指向的调度遍由 `.opencmlrc` 的 `passes.run` 定，缺省 `std::fvm`，目标不是调度遍则整次运行被拒。

**施加**：`PassApplyResult{program, status, errorValue, errorCause}`，`status` 取 `Transformed`、`Consumed`、`Failed`、`Errored`。`applyRegisteredPass` 让一个遍内部施加另一个（`std::opt` 施加 `rules::simplify`），内层错误值交给外层遍以同一个值结束。遍交出的函数值带着一份引用，拿它的驱动（流水线或 `applyRegisteredPass` 的调用者）把这份引用与值一起拿着，换掉值、走到头或只取程序时交还（`PassRunResult::releaseFunction`，见 [values-memory.cn.md](values-memory.cn.md) 第 6 节）。第一个调度遍之后的遍永不运行，发 `PassesNeverRun` 警告。

**Camel 遍**：遍是 `(f: F) => F!`，模块被当作以该函数为入口的工具程序编译、跑在 `std::nvm` 上；参数是函数自己的 `with` 列表（流水线只能放 `bool`、`int`、`float`、`string`、函数，每个必须写值）；应用只有 `makeCamelPassApplier` 一处；内核登记在运行时决定。施加的调用按和其他执行器同一条调用边界（[nvm.cn.md](nvm.cn.md) 第 3 节第 8 条）给每个计数的形参一份引用：主体是流水线持有的函数值，函数值的 `with` 参数是流水线解析出的值，两者都是借来的，遍层在这里为它们取一份引用交给被调（字符串与数组等由遍层在调用前造出的值生来就带这份引用）；被调的进入行把这份引用在形参最后一次使用时交还，或随答案交出去，遍层不再另还。少了它，交出另一个函数值的遍会在主体最后一次使用时用掉流水线的那份持有，驱动换值时再还一次，同一个值被释放两次；计数模式下下一遍的主体可以在交给它之前就被释放。

**钩子**：遍后快照（`pass/snapshot.h`）、遍的警告（`pass/warnings.h`，与运行时错误通道分开）、执行观察者（`execute/observer.h#ExecutionObserver`：一个进程一个，钩子可阻塞或抛异常，不得执行 Camel 代码；`std::nvm`、`std::fvm` 调用它，机器码与并行调度器不调，使用见 [host-tools.cn.md](host-tools.cn.md)）。

**写法**：图上多一样东西，等价日志 `GCGraph::writings`（`runtime/graph.h`），每条 `WritingUnion` 记两个节点、所需数值许可 `perms`（0 为逐位相等）、是否由同余闭包找到、断言它的规则号；有日志的图置 `kGraphFlagHasWritings`。`WritingStore` 是按许可上下文分层的并查集；`DraftWritings` 做同余（同键的纯节点是同一个值，只有纯函数参加）、`saturate`（一轮先找全匹配再应用，右边 `lookupOrAdd` 造再合并）、`rewrite`（单写法草稿上就地改写，双向规则被拒，撞车按 `by` 的代价比较，无 `by` 是错误）、`extract(CostModel)`（被多处读的值只算一次）。规则按头算子建索引；交换只对声明了交换律的算子与元素类型，结合交换的算子按多重集匹配（`MatchRemainder`）。`CostModel` 是内核定义而不填的接口，代价是流水线给的函数值（`rewrite::extract cost=…`），内核不按名字登记代价模型。按节点重写结构的变换与导出只读单写法的图，入口调 `requireSingleWriting`。

**规则**：一条规则是一个值（`Rule`，`src/stdlib/rewrite/rule.h#RuleType`），`rule` 声明由前端（`src/parse/src/ast/builder_rule.cpp#Builder::visitRuleDecl`）展开成左、右（有条件再加 `when`）函数加一个由 `rule`、`rule_when`、`rule_generic` 造的模块级值；规则集是 `Rule[]`；有类型形参或 `with` 形参的规则持有模板号（`camel/runtime/rule_templates.h#GenericRuleEntry`），在匹配处按类型实例化；登记表与实例表的 API 属于内核运行时，编译器建表并造实例，变换经它读取，不包含编译器头。引擎算子：`rewrite`、`matches`、`apply`、`saturate`、`extract`、`run`、`explain`、`why_not`、`check`、`fact`；验证判决只有 `proved`、`refuted`、`sampled`，翻译不了的标 `sampled` 并写原因。`RewriteLog` 每次改写记一条 `RewriteStep`，被匹配节点按记录那一刻的文本存（被擦除或重编号的节点事后读不到）；`run` 的 `explain` 为真时造 `Proof`（`rewrite/proof.h#ProofObject`）。

**`graph` 模块**：句柄种类 `Program`、`Graph`、`Node<T>`、`Region`、`TypeRef`、`Op`、`Tag`、`Draft<F>`。读经 `resolve.h#viewOf` 一次解析为图视图，已提交与草稿对读者无差别；`nodes` 给规范顺序，草稿只有创建顺序，对草稿节点问规范编号是错误。`graph` 与 `spelling` 是只读资源，读它们记进类型（`uses graph`），不产生顺序边。编辑算子（`replace`、`replace_input`、`erase`、`eval`、`order`、`inline`、`inline_call`、`outline`、`fuse`、`add_param`、`add_constant`、`merge_attributes`、`equate`）在块里当场检查，块尾提交；`equate` 与 `saturate` 同一契约。`edit d from f { … }` 对被编辑值的类型调 `operator edit` 解冻、块尾调 `operator commit` 冻结。

**优化器**：Camel 遍在 `src/stdlib/opt.cml`：`cse`、`dce`（只删"值"：常量、闭包、纯而不会故障且能提前算的运算）、`fold`（数值由 `eval` 按算子内核算，只会故障的常量表达式留在原处并警告，`constant_budget` 限常量字节数）、`algebra`、`saturate`、`inline`（规则 `unfold`…，被调者须是自己的图、不递归、不带 `#vjp`/`#jvp`/`#transpose`，花 `growth_budget`）、`fuse`、`optimize`（按 inline、fuse、fold、cse、algebra、dce 重复到交回同一函数或 `max_rounds`）。`std::opt` 先去函数化（每个函数值成为所属家族 `enum` 的一个变体，看不全的拒绝，实现 `std/cxx/opt/defun/defunctionalize.cpp`，求导、`std::cpp`、导出也调它）再跑 `optimize`。C++ 一侧：驱动 `std::cxx::opt`（`opt/opt.cpp#OptimizeRewritePass`）先去函数化再由 `generic/generic.cpp#simplifyGraph` 最多 16 轮，`growth_budget` 跨轮共用；各阶段另成独立遍。内联引擎对每个看过而没有内联的直接调用记一条 `InlineDeclined`：原因（枚举 `InlineDecline`，如预算、递归、复制代价、规则标签、故障边界）、节点数与调用的位置；改完的图上看不出一个调用为什么还在，只有这份记录说得清。整份 `InlineReport` 交回调用引擎的遍，也作为遍事实（`src/stdlib/std/cxx/opt/include/camel/passes/opt/config.h#kInlineReportFactKey`）留在上下文。新增一种拒绝条件就在枚举里点名，不静默跳过。Camel 一侧读不到而 C++ 引擎知道的四处差别（调用图强连通分量、分支臂头、内联历史、直接调用数）在 `src/stdlib/opt.cml` 点名。新的改写写在 Camel 一侧。

## 5. 与相邻组件

- 草稿、提交与检查分档见 [graph-store.cn.md](graph-store.cn.md)；事实与代价见 [facts.cn.md](facts.cn.md)；算子的算术与折叠见 [operators.cn.md](operators.cn.md)。
- 变换、求导、tiles、导出与 `std::cpp` 是遍或库，见 [transforms-tiles.cn.md](transforms-tiles.cn.md)；`std` 模块的遍如何装载见 [modules-units.cn.md](modules-units.cn.md)。
- 设计出处：[原则](../design-principles.cn.md)（10.1 至 10.3、11.2、11.3）、[遍与流水线](../design/passes/README.cn.md)、[图编辑](../design/graph-editing/README.cn.md)、[优化器](../design/optimizer/README.cn.md)。
