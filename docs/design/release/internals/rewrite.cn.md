# 改写：带多种写法的值、规则引擎与 `graph` 模块

## 1. 为什么有这一篇

改图有三条路：C++ 的遍直接用内核的草稿接口；规则声明由引擎应用；用 Camel 写的遍经 `graph` 模块的读图函数与 `edit` 块里的编辑算子。三条路写到同一处：一张草稿，最后经同一个提交收口（[commit.cn.md](commit.cn.md)）。这一篇写改写这一侧的三块内核与库：

- **带多种写法的值**：一个值可以同时有几种写法，饱和只加不删，提取再选（设计见 [writings.cn.md](../graph-editing/writings.cn.md)）；
- **规则**：一条规则怎样编译成引擎吃的 `Rule`，引擎怎样匹配、应用、记因果；
- **`graph` 模块**：Camel 看到的句柄、读图函数与编辑算子，怎样落到草稿上。

语言一侧的规则、事实、`edit` 与带多种写法的函数的设计在 [graph-editing/](../graph-editing/README.cn.md)（规则的效应见 [rule-effects.cn.md](../graph-editing/rule-effects.cn.md)、施加见 [application.cn.md](../graph-editing/application.cn.md)），这里只写代码怎样做。提取用的代价见 [cost-model.cn.md](cost-model.cn.md)。

## 2. 带多种写法的值

**模型**：节点本来就是值，节点的输入指向节点。几种写法就是几个被声明为等价的节点；节点记录、输入表、块都不变。图上只多存一样东西：**等价的日志**，`src/kernel/include/camel/runtime/graph.h#GCGraph::writings`，每条 `WritingUnion` 记两个节点、这条等价成立所需的数值许可 `perms`（0 表示逐位相等）、是否是同余闭包找到的（`kWritingDerived`）、断言它的规则号。有日志的图置 `kGraphFlagHasWritings`，不是可执行状态，没有执行计划，后端与导出器拒收它（`GCGraph::executable()` 为假）。没有等价的图只多一次标志位判断。

类、同余索引等都是从日志派生的，草稿用到时才算（`src/kernel/include/camel/runtime/writings.h`）：

- **类 `WritingStore`**：按**许可上下文**分层的并查集；一个上下文 `S` 的层并起所有许可包含在 `S` 内的等价。节点的上下文是数值策略的缺省授予加节点自己的许可（`src/kernel/include/camel/core/operator_semantics.h#NumericPolicy::effective`）。至多 4 层（`kMaxLayers`）。类的根是类里最小的节点，成员升序，不遍历哈希表，所以结果与合并的先后无关。
- **同余 `DraftWritings`**：同键（种类、自己的许可、区域、类型、算子或常量位、各输入的类）的纯节点是同一个值；合并两个值后修补较小一边的使用者，直到不再有可合并的（egg 的 `rebuild`）。只有纯函数参加：常量（逐位，`0.0` 与 `-0.0` 不同）、转换、访问、纯算子；原地写的节点、读变量的节点各自一类。许可或区域不同的节点永不合并。节点前面的同步与顺序前驱（等待）不影响"这是同一个值"，所以等着别的东西的纯节点照样与别的写法同类。
- **规则不改输入，只加节点**，所以节点一级的图保持无环，只有类可以成环（`x == x * 1`）。提取不会选一个读自己的值的写法。
- 草稿里有等价时，改节点或删节点的成员一律拒绝（`std::logic_error`），除非在 `GraphDraft::WritingScope` 里（`src/kernel/include/camel/runtime/draft.h`），那是引擎自己开的；加节点不受限。
- 日志是内容：`sameContent`（`src/kernel/include/camel/runtime/committed_graphs.h`）比它，验证器逐条核对（节点存在、同类型、同区域、没有顺序前驱）。只加写法的提交是一个新版本，除最后一块外共享所有节点块。

**饱和** `DraftWritings::saturate(rules, Budget)`：一轮里先找全所有匹配、再应用；匹配以节点为根，根之下读值的任一写法；规则只用于节点上下文含 `needs` 的节点，且只用于许可与根相同的子节点；右边用 `lookupOrAdd` 造（已有的写法找到不重复造）再与被匹配节点在 `needs` 下合并；一轮没有新东西或某一个**计数**预算（轮数、新写法数、并数，`Budget`）用完就停。预算只计数，不按时间截断（[writings.cn.md](../graph-editing/writings.cn.md)），同样的规则、图与预算给同样的写法。每一轮是草稿的一个存档段：被预算截断的一轮整个收回并报告截断前应用了多少（`SaturateStats::appliedThisRound`、`stoppedMidRound`），可以从截断后的草稿接着跑，到达与没截断的运行相同的不动点。

**匹配**：规则按头算子建索引，每轮只在以该算子为头的节点上试。二元项先按程序写的次序读，只在这个次序没有被接受的匹配时才交换两个输入试，且只对声明了交换律的算子与元素类型（`src/kernel/include/camel/core/operator_semantics.h#OperatorSemantics` 的 `binary`，`BinaryLaw.commutative`）交换；右边按规则写的次序造，匹配只决定哪个输入绑到哪个变量，不重排它造出的东西。声明过结合交换的算子，左边按项的多重集匹配（`MatchRemainder`）：没点名的项由一个变量接住，右边把它们用同一个算子接回去，所以规则不会丢项。匹配到的等待（同步与顺序前驱）由规则收集：定律不再读的每个算子项的等待，新写法都要带上；右边是一个已有写法而不是新算子的规则，遇到带等待的匹配不应用，因为没处挂等待。

**就地改写** `DraftWritings::rewrite(rules, maxRounds, log)`：在每个值只有一种写法的草稿上，一轮里节点按序、每个节点按规则列表序取第一条匹配且条件成立的，用右边替换这个节点的值，没人读的节点擦除；到一轮什么都没应用或到 `maxRounds`。双向规则在这里被拒绝。几条规则在同一个根上都只是加写法而撞车时，按 `by` 给的代价函数比较各候选结果的总价，价相同取规范顺序在前的；没有 `by` 就是错误。一次调用是一次编辑：中途出错（规则条件抛了异常、引擎出错）草稿回到调用前的样子，靠草稿的日志（[graph-store.cn.md](graph-store.cn.md) 第 3 节）；一次规则应用的 `ApplicationMark` 同时记草稿的存档点与写法日志的位置，回滚两边一起放回。

**提取** `DraftWritings::extract(const CostModel &)`：为每个有多种写法的值挑一种，被多处读的值只算一次代价；代价怎样记账、怎样改进见 [cost-model.cn.md](cost-model.cn.md)。提取之后：保留的节点读所选的写法，入口、出口、输出、返回与区域的结果取所选写法，其余擦除，等价丢弃。`CostModel`（`src/kernel/include/camel/runtime/writings.h#CostModel`）是内核定义而不填的接口：代价是流水线给的函数值（`rewrite::extract cost=…`，一个 Camel 函数 `(n: Node) => float`，答这个节点自己一次的价），内核不按名字登记代价模型，也不判断哪种写法贵。

**提取留下什么**：提取不决定哪些副作用发生。写在原地的值（`writtenInPlace`）与带着程序的顺序的节点（`carriesOrdering`：非纯算子、跑图的函数或调用节点、分支、汇合、同步、循环、带等待的门）一律保留；一个纯节点只在从图点名的东西（端口、入口、出口、返回、区域结果）可达时保留；带等待的纯节点仍是纯节点，只在有保留的东西读它（作值或作等待）时保留。

**流水线**：后端与导出器只收可执行状态的图。遍驱动在运行每一遍之前先问它收不收（`src/kernel/include/camel/execute/pass/base.h#GraphIRPass::acceptsWritings`），不收的得到诊断 `PassNeedsExtraction`；驱动不替程序提取，因为写法的代价是目标库的判断。收的遍（几种图的转储、`std::nop`、产生等价的 `std::cxx::saturate`）拿到的就是这个状态；要让下一遍看到一个值一种写法，流水线写 `rewrite::extract cost=…`。转储里每个有多种写法的值是一个虚线簇，边指向值（类节点）不指向写法，不标哪个被选，因为那是代价的事。

**单写法的读者**：按节点重写结构的程序变换（`jvp`、`vmap`、`split`、`transpose`、导出）只读每个值一种写法的图，在入口检查并拒绝，见 [transforms.cn.md](transforms.cn.md) 第 1 节；内联、特化、克隆只是复制，连同类一起复制。

## 3. 规则

**一条规则是一个值**（类型 `Rule`，由 `rewrite` 模块登记，`src/stdlib/rewrite/rule.h#RuleType`）。声明

```camel
rule mul_one(x: int) { x * 1 => x }
```

由前端（`src/parse/src/ast/builder_rule.cpp#Builder::visitRuleDecl`）展开成两个函数（左 `mul_one__lhs`、右 `mul_one__rhs`，有条件时再加 `mul_one__when`）和一个模块级的值，值由 `rewrite` 模块的算子 `rule`、`rule_when`、`rule_generic` 造。规则集就是普通的 `Rule[]`，规则可以放进变量、传给函数、从函数返回。写 `#requires(…)` 的规则把许可记成 `needs`；`const` 形参只匹配常量，且常量的类型要与形参声明的类型相容；条件函数按 `const` 形参追加隐藏的节点形参，构建期把 `node_of(c)` 换成它。有类型形参或 `with` 形参的规则不持有函数值，持有登记的模板号（`src/compile/include/camel/compile/gir/rule_templates.h#GenericRuleEntry`），在匹配处按类型元组与 `with` 值各造一个实例。

**从规则到引擎的 `Rule`**：`src/kernel/include/camel/runtime/rules.h#compileRule` 读两个函数：左函数的结果是模式，它的形参是模式变量；模式里的节点只能是算子、常量与形参，别的（分支、循环、调用用户函数）一律拒绝（`RuleCompileError`）；右边可以是语句块（模式的 `Segment`），语句的访问由规则按 [rule-effects.cn.md](../graph-editing/rule-effects.cn.md) 的条件负责。右边只由常量与 `const` 形参构成的项在应用时由算子自己算出来（同样会出故障，常量运算出故障时这条规则在该匹配处不应用，`RuleSkipped`）。被拒绝的还有：右边用了左边没有的形参、左边只是一个形参（会匹配一切）。`<=>` 给出两个 `Rule`。规则的条件不许有效应：条件在引擎持有会话时求值，改写或提交会换掉正在改的程序。

**引擎算子**（`rewrite` 模块，声明 `src/stdlib/rewrite.cml`，内核 `src/stdlib/rewrite/module.cpp`）：

- `rewrite<规则集>`：单向、就地、到不动点；`by` 给撞车时比较候选的代价，`at` 只在 `matches` 取出的那些匹配处应用，`score`、`charge`、`key`、`budget` 选择与限制应用哪些匹配；
- `matches<规则集>(d)`：取出草稿里全部匹配（根与绑定，规范顺序）；匹配是图内部的身份，只活在 `edit` 块里，类型检查保证它离不开块，交给同一个块里的 `rewrite<…, at: …>`，所以不需要记版本；`apply<规则集>(n)`：在 `edit` 块里的一个节点上应用一次；
- `saturate<规则集, 轮数>`：两个方向都用，结果带多种写法；
- `extract<代价>`：选一种；
- `run<规则集, rounds, strict, explain>`：带轮数预算的 `rewrite`，答一个 `Run`（`result`、`rewrites`、`rounds`、`visited`、`erased`、`fixpoint`、`seconds`、`proof`），策略组合子（`seq`、`fixpoint`、`try`、`first`、`within`）是 `src/stdlib/rules.cml` 里的普通 Camel 函数；
- `explain`、`explain_all`、`why_not`：因果；
- `check`、`check_over`、`check_text`：规则的验证，判决只有三个词，`proved`、`refuted`、`sampled`（`src/stdlib/rewrite/checkreport.h`）；证明路径经 `src/stdlib/rewrite/verify/translate.h` 把规则翻译成整数标量片段的逻辑项，翻译不了的规则一律标 `sampled` 并写原因，不猜；
- `fact`：事实声明的内核（`src/stdlib/rewrite/fact.h`）；一个事实声明由前端编成函数与一次 `__fact` 调用，登记为种类 `user.fact.<键>`（[facts.cn.md](facts.cn.md) 第 4 节）。

遍的形状是 `(f: F) => F!`，`rewrite` 与 `saturate` 不碰作为规则两边的函数（`__lhs`、`__rhs`、`__when`）。错误值：`RuleInvalid`、`RuleTwoWay`。`extract` 的代价是调用处给的函数值（`extract<cost>`，遍里写 `rewrite::extract cost=<模块>::<函数>`）；代价函数按值调用，一次运行从那张函数图开始、只检查它沿调用边能到的图，代价函数自己出错就报它自己的诊断。

**因果**：`rewrite` 带 `RewriteLog *`（`src/kernel/include/camel/runtime/writings.h#RewriteLog`），空则不记也不分配、匹配的热路径没有分支；有则每次改写记一条 `RewriteStep`：规则名与编号、所在的图与轮、被匹配的节点与各变量绑的节点（记录那一刻的文本 `%id kind [operator] : type`）、右边造出的节点、没人读而擦除的节点。文本在记录时取，因为被擦除或重编号的节点事后没有文本可读。`run` 的 `explain` 为真时内核由日志造一个 `Proof`（`src/stdlib/rewrite/proof.h#ProofObject`）存进 `Run`；为假则 `explain` 一律答 `NoAttribution`，不用一个空链冒充。`explain<a, b>` 把记录当图读，一步是从被匹配的值到右边值的边，在一张图内沿边（正反都可）广度优先找最短链，不连续的中间值也照打；`why_not<规则, 值>` 回答不触发的原因：左边第一个没匹配上的项与程序在那里有什么、缺的许可、条件为假及它读到的值，或"其实触发过"。

## 4. `graph` 模块

`src/stdlib/graph.cml` 声明、`src/stdlib/graph/*.cpp` 实现：Camel 程序读图与编辑图的唯一入口。

**句柄**（`src/stdlib/graph/handle.h#HandleKind`）：`Program`、`Graph`、`Node<T>`（规则形参的 `Node<T>` 与 `edit` 里的 `Node of Graph` 是同一个作用域内的节点身份类型，`T` 是它交出的值的类型）、`Region`、`TypeRef`、`Op`、`Tag`，还有 `Draft<F>`（开在函数类型 `F` 上的草稿，也是一个 `Graph` 句柄，`F` 是它的提交交出的类型）。一个句柄是种类加图内的编号，并持有读出它的那一版，所以经句柄读到的永远是它来自的那一版；两个句柄相等当且仅当它们指同一个东西。节点句柄在草稿里的则指向事务（`GraphTransaction`）并持有开这个草稿的值，句柄活着会话就活着；块尾提交或中途放弃结束会话，之后再读或编辑一个还指着它的句柄是错误（`src/stdlib/graph/read.cpp#requireOpenDraft`）。

**读**：`inputs`、`with_inputs`、`sync_inputs`、`order_inputs`、`users`、`kind`、`op`、`type_of`、`callee`、`region_of`、`tags` 与一批事实查询（`is_pure`、`may_fault`、`may_be_rearranged`、`is_anchor`、`reaches`、`shape_text`、`shape_dims`、`relative_cost`、`effects` 等）。所有读都经 `src/stdlib/graph/resolve.h#viewOf` 一次解析：一个节点句柄指向已提交图的节点还是草稿的节点，两种都得到一个图视图（`GraphView`），读者不关心。`nodes` 给规范顺序（[graph-model.cn.md](graph-model.cn.md) 第 6 节），草稿没有规范顺序，答它自己的创建顺序，所以对草稿里的节点问规范编号 `id` 是错误；`nodes_before_edits` 给打开时那张图的规范顺序，在第一次编辑前读就是全部。

**两个只读资源**：`graph`（读图的表示）与 `spelling`（名字、源码位置、创建编号）声明在 `src/stdlib/graph.cml`，读它们是对只读资源的访问：记进类型（读图的函数带 `uses graph`），多数调用处推出而不必写，不产生顺序边也不算效应（见 [edit.cn.md](../graph-editing/edit.cn.md)）。

**编辑**：`replace`、`replace_input`、`erase`、`eval`、`order`、`inline`、`inline_call`、`outline`、`fuse`、`add_param`、`add_constant`、`merge_attributes`、`equate`，每个在块里当场检查并在失败时指出这一步的源码位置（`src/kernel/include/camel/runtime/draft.h#NamedEdit`）；块尾提交。其中 `equate(a, b)` 把纯值 `b` 记为 `a` 的另一种写法，与 `saturate` 同一契约；带多种写法的草稿上，除加写法与并类外的编辑当场失败（第 2 节）。

**块怎样降低**：块外读图是带 `uses graph` 的普通函数调用，不需要块，交回的是事实（算子名、形状、个数、效应），不带节点身份；节点与匹配只活在 `edit` 块与规则里，类型检查保证它们离不开作用域；`edit d from f { … }` 对被编辑值的类型调 `operator edit` 解冻出草稿，块体里每次修改交出草稿的下一个版本、由编译器接上，块尾调 `operator commit` 冻结（`src/stdlib/graph.cml` 里 `open`、`commit` 无人能直接写出名字）。草稿与派生引用出不了块，冻结恰好一次，块体失败则不冻结。`edit` 交出的是新函数值：同一类型、捕获的值照旧、没改的图共享，原函数不变。

**与内核的边界**：句柄不暴露草稿的存放；一个 Camel 遍只经这些算子改图，所以它建不出带访问的新节点，"不新增访问、不丢顺序"对它是定理，提交时的效应与顺序检查按构建档位问或不问（[commit.cn.md](commit.cn.md) 第 4 节）。`check_pass_boundary` 比较一遍之前与之后的函数，是流水线边界检查的 Camel 入口。
