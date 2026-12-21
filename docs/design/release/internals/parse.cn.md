# 解析：记号、语法树与 AST

本篇写源码文本怎样变成编译器能用的树：词法分析、手写的递归下降解析器、具象语法树（CST）、从 CST 建出的抽象语法树（AST），以及两条换行与空格规则落在哪里。读它的人是要改文法、加一种写法、改错误报告或改格式化与语言服务器所依赖的树的人。语言侧的规则见 `principles.cn.md` 的原则 4.1、4.2 与 `operators/syntax.cn.md`。

```
文本 ─Lexer→ TokenBuffer ─Parser→ Tree (CST) ─ast::Builder→ AST ─→ GCT（见 compile.cn.md）
              每个记号 12 字节       每个节点 24 字节
```

入口是 `src/parse/include/camel/parse/parse.h#CamelParser`：它把全文登记进 `SourceContext`（位置的来历见 `diagnostics.cn.md`），依次做词法、语法与 AST 构建，各步的诊断写进同一个 `Diagnostics`。`parseCST` 只到 CST，`lex` 只到记号，`CamelParser::tree()` 在任何结果下都留着最后一次解析得到的树，语言服务器靠它读有语法错误的文件。

| 部分 | 位置 |
|---|---|
| 记号种类与关键字表 | `src/parse/include/camel/parse/syntax/token_kinds.def`、`token.h` |
| 词法分析器 | `src/parse/include/camel/parse/syntax/lexer.h`、`src/parse/src/syntax/lexer.cpp` |
| 节点种类、树与访问 | `src/parse/include/camel/parse/syntax/node_kinds.def`、`src/parse/include/camel/parse/syntax/cst.h` |
| 解析器 | `src/parse/include/camel/parse/syntax/parser.h`、`src/parse/src/syntax/parser*.cpp`、`src/parse/src/syntax/parser_impl.h` |
| 错误转诊断 | `src/parse/include/camel/parse/syntax/report.h`、`src/parse/src/syntax/report.cpp` |
| AST 节点 | `src/parse/include/camel/parse/ast/` |
| AST 构建器 | `src/parse/include/camel/parse/ast/builder.h`、`src/parse/src/ast/builder*.cpp` |
| 资源子句的统一读法 | `src/parse/include/camel/parse/resource_clause.h`、`src/parse/src/resource_clause.cpp` |
| 遍声明与遍参数的读取 | `src/parse/src/pass_declarations.cpp`、`pass_spec_reader.cpp` |

## 1. 为什么手写

文法由写在解析器里的规则决定，不由对剩余输入的预测决定：同一段文本怎样读，只看已写下的规则，读者与工具可以只看当前几个记号推出结果（原则 4.1）。换行参与分隔语句、尖括号要不要紧贴记号，这两条规则靠逐记号的"前面有没有空白、有没有换行"才能判定，递归下降里直接读这两位就够。另一个理由是一份文法只写一处：每条产生式是解析器里的一个函数，它上面的注释就是产生式本身，语言参考里的文法块与记号表由 `scripts/check-grammar.mjs` 对着这些注释生成与核对。

## 2. 记号与词法分析

`Lexer::tokenize` 一遍扫过字节，按首字节查 256 项的类表分流，不为单个记号分配内存，也不回溯到当前记号之外。记号是

```cpp
struct Token { uint32_t begin, end; TokenKind kind; uint8_t flags; };   // 12 字节
```

`flags` 记着这个记号与前一个记号之间有什么：`SpaceBefore`（有空白或注释）与 `NewlineBefore`（有换行，注释里的换行也算）。解析器的两条版面规则只看这两位。注释（`//`、`/* */`、文档注释）也是缓冲里的记号，由解析器跳过；空白是两个记号之间的文本。所以记号缓冲加源文本是无损的：每个字节要么属于一个记号，要么在两个记号之间。

`token_kinds.def` 是唯一拼写关键字与运算符的地方：枚举、显示文字、词法分析器的关键字散列表、语言参考的关键字表、编辑器语法的检查都由它生成或对着它核对。

词法上的几条规定：

- 数字不带符号。`REAL` 是 `digits . digits exponent?`，能匹配时取最长（`007.5`）；`1.` 与 `1..2` 把点留给后面。整数有十进制、`0x`、`0b`、`0o`，十进制数后可接指数。以 `0` 开头又有后续数字的十进制串（`09`）与缺了本进制数字的前缀形式（`0x`、`0o8`）整串拒绝，报 `LexicalDiag::InvalidNumberFormat`，定位在整串上。
- 字符串 `'…'`、`"…"`、`` `…` `` 在第一个未转义的引号处结束，可以跨行；三引号形式不处理转义。找不到收尾引号的字符串到文件末尾为止，报未闭合。
- 标识符只含 ASCII：`[A-Za-z_][A-Za-z_0-9]*`，单个 `_` 是通配记号。
- 运算符取最长匹配（`===`、`!==`、`->`、`?..`、`...` 先于两字符与单字符）。没有 `>>`：`>` 总是单独一个记号，所以 `a<b<c>>` 能连闭两层尖括号。

词法错误记在缓冲里（`TokenBuffer::errors`），出错的文本保留为 `Error` 记号，解析器像跳过注释一样跳过它。有词法错误的文件不再报语法错误：解析器看到的是少了出错文本的记号流，它再发现的问题多半是后果（`CamelParser::buildCST`）。

## 3. 两条版面规则

### 3.1 尖括号紧贴（原则 4.1）

`with` 实参与类型实参的 `<` 紧贴前一个记号。词法分析器据此把单独的 `<` 分成两种：

- `LAngle`：前面没有空白，且前一个记号是操作数能结尾的记号——名字、数字、字符串、`true`、`false`、`null`、`)`、`]`、`}`、`>`、`!`（`lexer.cpp#endsAngleHost`）。它只能被它紧贴的操作数的后缀循环、类型的实参列表与标签的实参取走，不会是比较。
- `Lt`：其余的 `<`。它是比较，也出现在不会混淆的位置——没有表达式在前的参数列表（`with <T: type>`、lambda `<k: int>(x: int) => …`、`type Pair <T>`）。`<=` 永远是比较。

所以比较要在 `<` 前留空格；`i<n` 被读成实参列表，几个记号后解析失败，报 `SyntaxDiag::ComparisonNeedsSpace`，定位在那个 `<`（失败发生在 `<` 所在行时）。

闭合方向由解析器按位置判定：直接处于一个尖括号列表之内（不在其中嵌套的括号或块里），完整表达式之后的 `>` 若紧贴前一个记号或是行首第一个记号就闭合列表，若前面有空格且在同一行就是比较。`xs->filter<(x: int): bool => x > 1>` 因此按书写读：第一个 `>` 前有空格，第二个紧贴 `1`。类型或没有默认值的参数之后没有表达式可续，`>` 在哪里都闭合。`f<a, b >` 留下未闭合的列表，随后的失败报 `SyntaxDiag::AngleCloseAfterSpace`，定位在那个 `>`。列表之外的 `>` 一律是比较。解析器为每层括号记着当前直接所处的那个 `<`（`ParserImpl::angle_`），进入 `(`、`[`、`{` 或块时清空，离开时恢复。

调用 `f(x)`、下标 `xs[i]` 与后缀 `!` 同样要求紧贴它前面的表达式。

### 3.2 换行结束语句（原则 4.1）

递归下降里，文法要求下一个成分时，不论它在本行还是下一行都照取；只有文法提供"继续还是停止"两种选择的地方才看换行，也就是各层二元运算符的循环（`parser_impl.h#lineBreak`，只在 `nl_` 为真时认换行）：

| 情形 | 读法 | 机制 |
|---|---|---|
| 在 `( )`、`[ ]`、`< >`、结构体字面量与结构类型的 `{ }`、模式之内 | 换行无意义 | `nl_` 关闭（`Scope`） |
| 行尾是运算符、`,`、`=`、`=>`、`->`、`:`、`then`、`else`、`return` 等 | 续行 | 文法要求下一个成分 |
| 下一行以只能作二元运算符的记号开头 | 续行 | 运算符循环看到换行就停，该记号不能开始语句时回到续行 |
| 下一行以能开始语句的记号开头：名字、字面量、`(`、`[`、`{`、`!`、`~`、`-`、`@`、开始语句的关键字 | 新语句 | 运算符循环在换行处停下 |
| 下一行以 `else`、`then`、`catch`、`finally`、`case`、`from`、`,`、`=>`、`)` 开头 | 续行 | 它们不能开始语句，且是所在结构要找的 |

有两种身份的符号出现在行首，取开始新东西的那种：`-` 是语句的开头（一元负号），`@` 是注解的开头；`+` 在行首不能开始语句，报 `SyntaxDiag::LineStartsWithOperator`，说明续行的写法是把运算符留在上一行末尾。矩阵乘 `@` 续行因此写在行尾。`<` 在行首按比较续行。一行里两条语句之间可以不写 `;`，第一条在它的表达式走不下去处结束；`;` 在作者想明说时分隔。

## 4. 解析器

每个产生式一个函数，命名同它（`parseFuncDecl`、`parseRelational`），产生式写在函数上方的注释里。文件分三处：`parser.cpp`（程序、声明、语句）、`parser_expr.cpp`（表达式，文件头有优先级表）、`parser_type.cpp`（类型），`parser_rule.cpp` 读规则与事实的头。表达式逐级一个循环，级别与文法一致，包括其特有之处：`??` 与 `!!` 的右操作数是完整的数据表达式；一元负号永远是运算符，自成一级（`negExpr`），比 `->` 与其他二元运算符紧，比 `^` 松，所以 `-2 ^ 2` 是 `-(2 ^ 2)`、`-2->f` 是 `(-2)->f`（原则 4.2）；`|`、`&` 是普通二元运算符，位于 `&&`、`||` 与比较之间，`&&`、`||` 单独保留给分支。

**不回溯。** 一个记号定不下读法时，只向后看有限个记号（`peek`），从不扫完整个括号：

| 决定 | 看多远 | 规则 |
|---|---|---|
| `(`：lambda 还是元组 / 括号表达式 | ≤ 4 个记号 | `(name:`、`(var`、`()`、`(,)` 之后跟 `=>` 或 `:` 才是 lambda |
| 类型里的 `(` | ≤ 4 个记号 | 同形再跟 `=>` 是函数类型；`(T)` 是括号类型，其余是元组类型 |
| `{`：结构体字面量还是块 | 3 个记号 | `{ name :` 或 `{ ...` 是结构体 |
| 语句首的修饰词（`sync`） | 修饰词加一个 | 后面是 `func` 为声明，`{` 为块，否则 lambda |
| `export` | ≤ 3 个记号 | `export let/var/type/{` 是导出，否则是函数 |
| `import x …` | 2 个记号 | `x from` 是导入名字，否则是模块路径 |
| 实参：位置还是具名 | 2 个记号 | `name :` 起，其后都是具名 |
| `[e for …]` | 第一个元素之后 | `for` 使它成为推导式（没有状态、可写 `if` 的 `loop`） |

任何一个决定的最坏情形是连续修饰词的个数加一个常数。表达式、类型与块的嵌套超过 400 层（`ParserImpl::kMaxDepth`）时报错而不耗尽栈。

**加一种写法的步骤**（以一条新语句 `while cond { body }` 为例）：在 `token_kinds.def` 加关键字（词法、转储、编辑器关键字检查与参考的关键字表随之更新）；在 `node_kinds.def` 加节点并在注释里写产生式；在 `parser.cpp` 写 `parseWhile` 并在 `parseStmt` 与 `startsStmt` 各加一个分支；在 `ast/builder.cpp` 加对应的 `visit` 与分派分支；格式化器与语法索引（`src/compile/semantic/syntax_index.cpp`）各加一个分支；把产生式补进语言参考。`scripts/check-grammar.mjs --check` 在其中任何一步漏掉时失败。

## 5. 具象语法树

```cpp
struct NodeData { uint32_t firstChild, childCount, firstToken, lastToken, parent;
                  NodeKind kind; uint8_t flags; };                     // 24 字节
```

`Tree` 持有记号缓冲与三个向量：节点、孩子（每个 32 位字：节点下标，或最高位置位的记号下标）与错误。产生式关闭时才追加节点，孩子从暂存栈一次拷入，所以一个节点的孩子在孩子向量里连续，一棵子树是两个向量里的连续区间。没有每节点一个对象、没有虚调用、没有要修正的指针，释放一棵树就是释放三个向量。

`Node` 是（树，下标）的句柄。孩子按种类（`decl.get<cst::IdentRef>()`）、类别（`pair.expr()`、`pair.type()`）、记号种类（`decl.tok(TK::KwExport)`）或位置取；`cst::X` 类型句柄由 `node_kinds.def` 生成，只在函数签名里说明收哪种节点。

**只传递的层级不留节点。** `a + b` 是一个 `AdditiveExpr`，两个操作数是 `RefData`；`dataExpr` 到 `primaryData` 之间的十几级只在该级的运算符出现时才有节点，只做选择的规则（`decl`、`stmt`、`blockExpr`）同样不留。使用者按孩子的种类分派（`visitExpr`、`visitType`、`visitStmt`、`visitDecl`）。

**为什么保留一棵具象树，而不直接建 AST。** 格式化器与语言服务器要每个记号和每条注释都在原位，有错误的文件也一样；AST 丢掉两者，且只从正确的文件建出。一棵树供四个使用者（AST 构建器、格式化器、语法索引、`inspect --cst`），文法也只在一处实现。

## 6. 错误与恢复

解析器总是交出一棵树。遇到错误时记一条 `SyntaxError`（出错的记号、本来可以接什么、在做什么），置 `panic_` 并展开：各产生式不再检查，循环停止，节点以已有的孩子关闭。`panic_` 压住后续错误，直到最近的语句循环**重新同步**：跳到 `;`、所在块的 `}`、一个以能开始语句的记号（顶层是能开始声明的记号）开头的行，或声明关键字，成组的括号整个跨过。被跳过的部分成为 `Error` 节点，所以树仍盖住每个记号；版面规则 2 使"行"成为可靠的恢复点。一个文件因此每处独立的错误报一条，而不只是第一条。

`report.cpp#reportSyntaxErrors` 把每条 `SyntaxError` 按最具体的码转成诊断：多余分号、不配对的括号、缺少的收尾括号、缺 `then`、条件里的赋值、关键字当名字、缺逗号、缺初始化、缺一个确定的记号、意外的记号或文件结束，以及上面两条版面规则的专用码（`ComparisonNeedsSpace`、`AngleCloseAfterSpace`、`LineStartsWithOperator`）与 lambda 参数没有括号、函数类型缺参数名这类专用提示。码与号段的约定见 `diagnostics.cn.md`。

## 7. 从 CST 到 AST

`ast::Builder`（`src/parse/include/camel/parse/ast/builder.h`）一个产生式一个 `visit` 函数，沿 CST 建出 AST。AST 的节点是 `Node`（一个 `Load` 加有序孩子），`Load` 的种类在 `src/parse/include/camel/parse/ast/base.h#LoadType`：`Module`、`Import`、`Export`、`Stmt`、`Data`、`Type`、`NamedData`、`NamedType`、`NamedPair`、`TagUse`、`ResourceClause`，以及表示数量与可选槽的 `Repeated`、`Optional`。语句、数据与类型各有自己的子类（`stmt.h`、`data.h`、`type.h`），语义靠 `Load` 上的字段加孩子顺序约定，形式化的描述在 `docs/Camel.asdl`。节点与载荷从树的 `NodeArena` 分配，AST 和这个竞技场同寿。

构建器除了照形状搬运，还做这些脱糖，使 GCT 只面对少数形态：

- **命名空间限定**：命名空间块里的顶层声明按外围命名空间的路径限定名字（`namespace Config { let limit = 10 }` 声明 `Config::limit`，原则 10.2）；局部声明不限定。
- **规则与事实**：`rule`、`fact` 声明与带条件的规则按需补出它们要用的导入与制造函数的调用（`visitRuleDecl`、`visitFactDecl`，`src/parse/src/ast/builder_rule.cpp`），之后它们是普通的函数声明与调用。规则的两侧可以是表达式也可以是语句块（动作规则的右侧是 `edit { … }`）；左侧读到的 `const` 形参名、右侧里 `static loop`/`static for` 取界的形参名在这里收集，形参的类型与条件这里不读（它们是类型，由编译后的两侧归档到规则索引，`src/compile/include/camel/compile/gir/rule_templates.h#compiledRuleTypes`）。
- **标签与权限**：`#` 标签用法挂在所写的声明或块上，作为 `TagUse` 孩子；`tag` 声明的许可组在读声明之前先收集（`collectProgramPermissionGroups`），因为规则的 `#requires` 在解析时就要读。
- **拒绝已取消的写法**：装饰器 `@name`、`@name(args)`、`@vjp<rule>` 在这里被拒绝并指向它们的替代写法（`rejectDecorator`）。
- **负字面量**：直接作用于数字字面量的一元负号折成负字面量，使 `-9223372036854775808` 与 `let b: i32 = -2147483648` 成立；`-(2)`、`-2 ^ 2` 仍是取负。
- **名字绑定的位置**：每个 AST 节点有一条 `origin`（见 `diagnostics.cn.md`，`OriginKind::AstNode`），名字、运算符、被调者这类语义锚点另外登记在 `SourceContext` 的 AST 语义表里，不放进 AST 主结构。

构建器对每个节点多记一对 span 与 origin，构建本身占前端时间的绝大部分；`build` 开头按树的节点数预留这两张表。

## 8. 遍声明与资源子句的读法

两件事与解析器共用语言自己的文法，所以放在解析层：

- **资源子句**（`resource_clause.h`）：函数类型或无体声明后面的 `uses`、`pure`、`panic`、`spelling` 子句在这里读成唯一的表示（`camel/core/resource_set.h`），并能把它写回文本。解析器、格式化器、代码生成与遍声明的读取都调这一处，不各自决定一个条目的意思：与参数同名的条目是资源变量，其他名字按所写的名字成为资源；带 `var` 的条目是写，不带的是读；`pure` 是"只有 `*`"；既无 `uses` 也无 `pure` 的子句是开放的。
- **遍声明与遍参数**（`pass_declarations.cpp`、`pass_spec_reader.cpp`）：流水线需要知道一个模块里哪些无体函数声明是遍、它们的 `with` 参数是什么，也需要把命令行上 `key=value` 的值按声明的类型读成常量（原则 9.3）。这些读取要用解析器与 AST，由解析层实现、装载时登记给执行层；执行层的文件不引用解析器，也不写任何一个遍的名字。

## 9. 不变量与检查

- 词法加解析之后，树的叶子恰好是全部记号，格式化后的文本与原文有相同的 AST（`test/plans/feat/parse/frontend.plan.toml` 的 `frontend.fuzz_lossless_tree`、`frontend.format_keeps_ast`）。
- 全仓库每个 `.cml` 文件的 AST 有一条记录的散列，被拒绝的文件记的是诊断的码与位置、不记措辞（`frontend.ast_snapshot`，工具 `camel-parsecheck`，记录在 `test/plans/feat/parse/golden/ast_hashes.txt`）；改写一条消息或一句帮助不移动这份快照。
- 解析器的产生式注释、语言参考的文法块、记号表与节点种类彼此一致（`grammar.reference_in_step`，`scripts/check-grammar.mjs`）。
- 只加一个记号种类或一种节点时，不需要重新生成任何表，也没有要重新核对的预测。
