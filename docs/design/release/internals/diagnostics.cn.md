# 位置映射与诊断

本篇写两件互相依赖的事：一个源码位置怎样从解析一路带到图、字节码与运行时（位置映射），以及一个诊断怎样构造、显示、编入目录，一次编译怎样报告多个错误而不报告它们的后果。读它的人是要新增一条诊断、给新的节点接上位置、改诊断的显示或排查"这条错误为什么指向那里 / 为什么没有报"的人。语言侧的规则见 `principles.cn.md` 的原则 3.9（错误与故障）与 12（工具）；命令行选项见 `docs/cli.md` 的 Diagnostics 一节，每条码的说明由 `docs/diagnostics.md` 生成。

## 1. 位置映射

### 1.1 为什么单独一套

位置若只停在前端——记号带行列、AST 节点带记号范围、诊断出口再把范围转回行列——就只能覆盖解析与一部分语义诊断。一旦进入 GCT、图、字节码与运行时，位置就丢了，调试器也只能说"某张图的某个节点"。所以位置系统是独立的 `SourceContext`（`src/kernel/include/camel/core/source/manager.h`），编译与运行共用，是全系统唯一的入口：文件、span、origin、调试映射与当前执行点都在它里面。

### 1.2 对象

- **`SourceManager`**：登记源文件，保存全文与每行起点（`lineStarts`）。位置在内部一律先是字节偏移，要给用户看时才换成行列。
- **`SpanArena`**：只表达"源码里的哪一段"：`SpanId → { 文件, 起点偏移, 终点偏移 }`（半开区间）。它不管这一段在编译链里代表什么。
- **`OriginTable`**：表达"这个实体是从哪段源码、哪个上游实体派生来的"：`OriginRecord { primarySpan, parent, stage, kind, synthetic, label, inputs }`。`primarySpan` 是对外显示的主区间；`parent` 是主派生链；`inputs` 记多源输入，对外显示仍取 `primarySpan`。`stage` 取 `Parser`、`AST`、`GCT`、`GIR`、`Bytecode`、`Runtime`、`Synthetic`。
- **语义旁表**：在主区间之外，按 `SemanticRole`（`Operator`、`Callee`、`Argument`、`BranchCondition`、`BindingName`、`FuncName`……）记命名的语义部件与多源输入（`SemanticBundle`），分三层：AST 语义锚点（按 origin）、GCT 语义来源（按 origin）、GIR 的图与节点（按图与实体）。名字、运算符、被调者这类语义锚点放在旁表，不放进 AST 或 GCT 的主结构。
- **`DebugMap`**：调试器与运行时的快速索引，不存区间，只存 `图 → origin`（编译单位里还没有程序编号的图按"单位序号加单位内编号"）、`节点实体 → origin`、`（图，字节码 pc）→ origin`，另外记入口 `main` 写在哪里（入口图会被遍改写与改名，"main 在哪"这个问题要比它活得久）。运行时与调试器先定位到执行实体，再反查 `origin → primarySpan → 行列`。
- **当前运行时 origin**：fastvm 执行时把当前 pc 的 origin 写进 `SourceContext`（`setCurrentRuntimeOrigin`），诊断提交时若没有显式指定位置就回落到它，所以运行时错误自动落在当前执行点的源码上。

### 1.3 各阶段怎样建立映射

1. **解析与 AST**：`CamelParser` 先把全文注册进 `SourceContext`（`readAndRegister`），AST 构建器为每个节点用对应 CST 节点的记号范围换成字节偏移，建一个 span，再建 `OriginKind::AstNode` 的 origin 挂在 AST 的 `Load::origin_` 上。AST 阶段拥有最贴近源码的精确主区间。节点上另保留一份记号范围，只给解析阶段的诊断按记号定位（`TokenPositions`），跨阶段传播一律用 origin。
2. **AST → GCT**：每个 GCT 节点从产生它的 AST 节点派生 origin（`SourceContext::deriveOrigin`，`gct/builder_internal.h` 里的 `setOriginFromAst`），不显式给新 span 时继承父的 `primarySpan`。
3. **GCT → GIR**：图节点与图从产生它的 GCT 节点派生（`gir/builder_helpers.h#deriveGirOrigin`），同样默认继承；草稿节点的 origin 由草稿自己持有（`runtime/draft.h#setBoundNodeOrigin`，按节点编号记），封存后按稳定实体 id 查询（`girNodeSemantic`）；记录是草稿的，草稿死亡时它一起消失，所以复用同一节点编号的后来者读不到前一个草稿写下的 origin。
4. **GIR → 字节码与运行时**：fastvm 编译字节码时把 `节点 → origin` 转成这张图的 `pc → origin`，整表发布（`DebugMap::setPcOrigins`；重编译的版本发布新表，不在旧表上加行），所以问一个 pc 要连同它属于哪张图；fastvm 执行时（含 JIT 的蹦床）把当前 pc 的 origin 写成当前运行时 origin。

### 1.4 有损转换下区间怎样定

从源码到图的转换本来有损：一个 AST 表达式拆成多个节点，一个语法糖改写成更底层的调用与控制流，一个图节点只是某个 AST 节点语义的一部分。实现采用**"主责任区间继承"**，不重建精确的逆映射：

- AST 节点有精确的主区间；GCT、GIR 节点从生成它的上游节点派生，除非显式给了新 span，一律继承；
- 因此一个 AST 节点展开出的多个节点通常共享同一个区间，一个运行时的 pc 回到某个"主责任 AST 区间"。`a + b` 拆成取运算符、两个实参与调用后，这些节点都回到整段 `a + b`，不会自动细分成只覆盖 `a`、只覆盖 `+` 的区间。

这保证诊断与调试器总能稳定地回到"最该负责的那段源码"，不必在每一步降低里重建脆弱的多源映射；代价是它给出主责任区间，不是最细的逆变换区间。多源节点用 `primarySpan` 表示主责任区间，用 `inputs` 与语义旁表保留附加来源；`resolveOrigin` 只返回主区间。

### 1.5 行与列

行列在编译器内部与 JSON 里从 0 起，在文本里从 1 起；列按码点数，不按字节（span 存 UTF-8 的字节偏移，显示时才从行首数）。语言服务器按协议用 UTF-16 的列，由 `service/semantic/model.h#LineIndex` 与编译器的码点列互换。

## 2. 一条诊断带什么

`Diagnostic`（`src/kernel/include/camel/core/error/diagnostics.h`）：

| 字段 | 含义 |
|---|---|
| `type`、`specific`、`severity` | 32 位码：类型 8 位、严重度 4 位、编号 20 位。类型有内部、词法、语法、语义、运行时与遍 |
| `name` | `<类型>::<名字>`，目录条目的名字 |
| `message`、`suggestion` | 目录条目的模板，填入本次报告的值 |
| `fixes` | 报告请求的、工具可以不经询问就执行的修改（`DiagFix`） |
| `range` | 主位置：行列范围，或在显示时才解析的 span 与 origin |
| `related` | 次要位置（`DiagLabel`）：一个范围加一个关于它的句子 |
| `cause` | 这条诊断由哪条诊断引起：报告包着另一条诊断时（例如遍造不出来背后的库失败），原因是一条完整的诊断，名字、码与位置在每种输出里都读得到，逐层报告 |
| `notes` | 没有位置的备注 |
| `stage` | `parse`、`typecheck`、`pass:<名字>`、`run`、`internal`，由流水线正在跑的阶段填 |
| `promoted`、`suppressed` | 由警告策略置位（第 5 节） |

次要位置在提交前附上（`DiagnosticBuilder::relatedOrigin`、`relatedSpan`、`related`、`note`），或事后附给某个标记点之后记录的所有错误（`Diagnostics::addRelatedToErrorsFrom`），用于只有请求失败工作的地方才知道的上下文：请求泛型函数实例的调用，附给实例函数体里的错误。`Diagnostics::locateByOriginFrom` 把从某点起记录的诊断改定位到它的 origin 所在的文件，因为导入来的泛型函数体由导入它的模块编译，错误却在另一个文件里。

**`fixes` 与 `suggestion`。** 一个码若有恰好一种可机器执行的写法，就带 `DiagFix`，在报告处用 `DiagnosticBuilder::fix`（要同时改两处的用 `alsoFix`）附上；范围由编译器知道的位置给，不事后从消息里推。一个修复的各条编辑指向诊断所在文件里互不相交的范围，且替换的是源码原文而不是前一条编辑的结果，工具因此可以不询问就应用。编译器写不出要写的文本时没有修复，`suggestion` 里是文字建议；带范围与替换的猜测比一句话更糟，因为工具会照做。每个码带不带修复，在 `registry.tsv` 的最后一列声明：`edit`，或 `none: <原因>`（原因是 `runtime`、`choice`、`context`、`internal` 之一，`--check` 拒绝别的）。

**输出。** 文本格式由 `kernel/core/error/diagnostics/render.cpp` 渲染：行宽超过 120 列时截成保留范围起点的窗口并在被截的一侧写 `...`；带修复时像 rustc 一样打一行 `help:` 与修复后的源码行（`+` 标写入、`-` 标删除）；没有位置时只打头部；诊断没有文件文本时从磁盘读。`short` 格式是一行，测试运行器解析它，所以不改。JSON（`--output-format json`）由 `Diagnostic::toJson` 在一处产生，每个码同一个外壳：渲染后的 `message` 加一个 `data` 对象，含 `stage`、`name`、`moduleName`、`modulePath`，非空时含 `suggestion`、`fixes`、`notes`，为真时含 `relatedElided`、`promotedFromWarning`；不允许某个码自加键，所以没有按码增长的 schema。`moduleName` 与 `modulePath` 描述诊断**自己所在**的文件，不是消息碰巧提到的模块；命令行自己抛的诊断（未知的遍名、遍不存在）没有文件，二者都是空，主题在 `stage` 里。语言服务器自己从语义模型构造 `data`，只带 `name`（非空时加 `suggestion`、`notes`），同一个 `DiagFix` 以协议的 `{range, newText}` 送到编辑器，`codeAction` 把每个修复作为快速修复交出。

**快照只记码与位置。** `Diagnostics::dumpIdentity` 每条诊断写一行：码、主范围与每个次要范围，不含文字。`camel-parsecheck hashes` 散列的是它而不是 JSON，所以改一条消息、一句帮助或一条备注不会移动解析快照（`test/plans/feat/parse/golden/ast_hashes.txt`）。

## 3. 一次编译报告多个错误

命令行一次收集至多 `--max-errors` 个错误（默认 `kDefaultMaxErrors` = 20，编译源码的各个工具用同一个数，同一个程序在两个工具里报告不会不同）。要防止的是只由前一个错误引起的后果。

- **语法**：一个文件里每个独立的语法错误都报；解析器报一次，到下一条语句重新同步前什么也不说（`parse.cn.md` 第 6 节）。词法错误互相独立，全部报；有词法错误的文件不再报语法错误。
- **阶段**：有语法错误的文件不再往下编译；GCT 有错误的模块不建图，所以建图器的错误（未解析的名字、对不上的调用）在 GCT 错误修好后才出现；每个阶段之内，独立的错误都报。
- **语句（GIR 建图器）**：`visitExecNode` 逐条建一个块的语句。一条失败就跳过，建图器的状态（当前图、作用域、类型绑定、`sync` 标志）退回到这条语句之前，再建下一条；块建完时，只要有语句失败，块整体失败。所以一条语句至多报它遇到的第一个错误；作为值使用的块（分支的臂、函数字面量）里有语句失败，使外围语句失败而不再报第二次；函数体失败的函数不再做进一步分析，没有"效应未执行"的警告，入口模块缺 `main` 也不在别的错误之上再报。
- **中毒的名字**：失败的声明本该绑定的名字被记下（按作用域，`poisonedNames_`），之后对它的引用静默失败，不再报告：

  ```camel
  let r = add(nope, 2)     // 报：未解析的引用 'nope'
  let s = add(r, r)        // 不报：r 中毒，s 随之中毒
  println(s)               // 不报
  println(other_missing)   // 报：独立的错误
  ```

  同样处理：没有声明返回类型而函数体失败的函数（对它的调用不当作对"不完整函数"的调用报，`failedBodies_`）；失败的类型声明与失败的导入名字（GCT 的 `poisonedTypes_`；整个模块的导入失败时，它会带来哪些类型名未知，该模块之后的未解析类型一概不报）；导入有错误的模块：被导入模块的错误先显示，导入方在 `import` 处得一条 `ImportedModuleHasErrors`，使用处不报。
- **重复**：与已记录的某条的码、位置与文字都相同的错误不再记录（`Diagnostics::add`）。泛型函数体每个实例检查一次，不依赖类型变量的错误在每个实例里都相同。
- **运行时**：一次故障在第一个处结束运行。

已知的少报与多压：一个语句内的第二个错误（`add(nope1, nope2)`）要等第一个修好才见；GCT 阶段有错的模块的 GIR 阶段错误被隐藏；中毒的名字会隐藏牵涉它的真实错误（`let x = nope` 之后的 `x.no_such_field`）；对与中毒的外层名字同名的另一个名字的拼错使用也不报。以上都不会让有错误的程序通过编译：压制只在已经记录了错误之后发生，有错误的模块从不被运行。

## 4. 运行时故障

故障用 `throwRuntimeFault(code, args...)` 抛出，报在正在执行的节点上（第 1.2 节的当前运行时 origin）。兜底的 `RuntimeDiag::RuntimeError` 只说"发生了错误"；内建算子与各标准库模块的故障各有自己的码与涉及的值（`InvalidNumberText`、`FieldNotFound`、`FileSystemError`……）。什么是故障、什么是错误值由原则 3.9 决定，故障码与消息的改变不改变这一点。

## 5. 警告策略

`WarningPolicy`（由 `-Wno-<名字>`、`-Wnone`、`-Werror`、`-Werror=<名字>`、`-Wno-error=<名字>` 设置）在诊断入库时（`Diagnostics::add`）应用；不进容器的警告（命令行关于从不运行的遍的警告）由 `applyWarningPolicy` 应用。

- 被关掉的警告不入库，交回的副本标 `suppressed`；
- 被升为错误的警告严重度成为 `Error` 并标 `promoted`，码仍保留警告的严重度位，所以还是同一个目录条目；它是错误，像任何错误一样结束编译，遍里的则在这个遍之后结束流水线；
- `-N`/`--max-warning` 限制打印的警告个数，其余只计数。

源文件里没有关掉警告的写法，只有命令行上的策略。

## 6. 目录

每个诊断先在 `src/kernel/diagnostics/registry.tsv` 里声明，一行一条：段（`internal`、`lexical`、`syntax`、`semantic`、运行时与遍）、名字、编号、严重度、消息、帮助、有无修复（第 2 节）、产生它的阶段。`scripts/diagnostics-catalog.mjs` 从它生成枚举头文件、消息表与 `docs/diagnostics.md`：

- `--check`：每个枚举有同名的表项与消息、帮助字段；同一类型内编号不重复；严重度位合法；警告名跨类型唯一（命令行不带类型前缀地引用它）；修复列合法且 `edit` 的条目有帮助；
- `--write`：给还没有编号的声明分配该段与严重度下一个空闲号，生成头文件、表与参考页；每个码的示例取自 `examples.tsv` 所固定的负面测试；
- `--verify-doc`：参考页是 `--write` 会产生的；
- `--coverage`：列出没有任何计划、金样或脚本用例提到的码，只是报告，从不失败。

`--check`、`--verify-doc` 与 `--coverage` 在构建里与测试计划 `compile.diag_catalog` 里运行，所以手改的编号进不了构建。`camel explain <名字或码>` 打印编进二进制的一条。

**新增一条码**：在 `registry.tsv` 加一行（编号留空），运行 `--write`，在报告处用 `Diagnostics::of(枚举)` 取得构建器并 `commit` 值。**删一条码**：当一条裁定使它的前提不再成立，同一笔改动里删掉声明、报告它的位置，并把钉着它的用例改指向普通路径现在报的诊断；用例不删，它们是"普通路径回答了"这件事的唯一读数。**合并时撞号**：两条分支各取"下一个空闲号"会得到相同的值，各自都过 `--check`，撞号只在合并里出现；`scripts/diagnostics-renumber.mjs` 默认只报告，`--write` 才改，只移动**新**声明（已发布的号不动）并按段与值比较，改完重新运行目录的 `--write`。码的类型字节是段，一个值在两段里不算撞号。

## 7. 按位置问编译器

语言服务器等工具要问"这个名字是什么、它的类型、在哪里声明、哪里用到"。一次编译把这些全都解出来再忘掉，编辑中的文本又常常根本建不出来，所以按位置的语义查询由两个来源合起来：

1. **语法索引**（`camel/service/semantic/syntax_index.h`）：对一个文件的解析树走一遍（含有语法错误的文件恢复出的树，`CamelParser::tree()`），记每个声明名字的精确范围、词法作用域、每个引用、点后的成员名、结构字面量与类型的键、记号与声明上方的注释；引用按作用域规则尽可能解析。
2. **建图器的事实**（`SemanticRecorder`，`compile.cn.md` 第 5 节）：类型表达式代表什么、每个绑定名的类型、每个表达式的类型、每个名字引用解析到什么、每次调用选了哪个重载或实例、每个函数体（每个实例一次）。事实以 AST 或 GCT 节点的 origin 为键。

`analyze()`（`service/semantic/model.h`）像 `camel check` 一样编译文本并挂上记录器，为入口文件与每个从源码编译的模块建语法索引，再把每条事实按范围接到同范围的声明或引用上；对不上任何东西的事实被丢掉，所以模型只会说得少，不会说错。结果 `SemanticModel` 只含文本、范围与字符串，`analyze()` 返回时编译已经消失。编译器没说话的地方由作用域规则回答，并标为非编译器所定（`RefFacts::resolved` 为假）；重命名不允许猜，靠这个差别拒绝。这一层在 `libcamel` 里，不认识语言服务器协议，作为库被调用。
