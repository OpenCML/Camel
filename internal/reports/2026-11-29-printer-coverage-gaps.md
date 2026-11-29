# `std::cml` 今天印不出来的构造：缺口清单（2026-11-29）

只出账：不修、不改 plan、不改用例。这份清单是「缺功能」那一类的账，与往返保真缺陷分开。

## 一、清单怎么来的

- 拒绝只有**一个**抛出点：`src/stdlib/std/cml/cml.cpp#fail`（`class CmlPrinter` 的私有方法），
  `SemanticDiag::CmlUnsupportedConstruct` 由 `src/stdlib/std/cml/cml.cpp#CmlDumpPass::apply` 在捕获 `Refusal` 后创建，
  整个程序打印完成前不写一个字节。`SemanticDiag::CmlBigConstant` 是另一条（常量体积超 `max_literal_bytes`），不在本清单。
- `git grep -n 'fail(' src/stdlib/std/cml/cml.cpp` 命中 **119** 行，去掉定义行与两处字符串里的同形文字，剩 **114 处拒绝调用**。
  下表按**构造**归并（一处构造常有多处守卫），符号取**它所在的方法**。
- **语料命中数**取自 `test/tools/cml-sweep.mjs` 在**代理口径**上的整语料读数
  （`SWEEP files=4232 printed=776 refused=780 frontend=2676`，`REFUSALS families=45`）。代理口径 = 用另一棵树的二进制，
  它的 `src/stdlib/std/cml/cml.cpp` 与枝尖端**只差三处与本清单无关的改动**（`fail` 的拼写、空结构字面量的写法、内核名 `std::cml` → `std:cml`）；
  它的 `frontend=2676` 被那棵树自己的编译问题抬高，**只有 `refused` 这一列与族名可读**，`printed`/`frontend` 不作数。
- **「是否已有 case 覆盖」的判据**：`git grep -n 'CmlUnsupportedConstruct' -- test/plans` 命中 **2 处**，都在
  `test/plans/feat/compile/stream.plan.toml`（`:462` 区间值的打印、`:485` 区间循环的 `T..` 类型）。
  其余各族**没有任何断言** —— 这一条是整个清单最要紧的数，写在第五节。

## 二、构造缺口（能写、印不回来 —— 可派活）

| 构造 | 抛出点 | 拒绝原文（摘要） | 语料命中 |
| --- | --- | --- | --- |
| 名称不是源码标识符的图（含 macro 图、`{}` 区域、派生出的名字） | `src/stdlib/std/cml/cml.cpp#validateGraph` | `it is a macro graph` / `the graph name '{}' is not a source identifier` / `a '{}' region, which is not a branch or loop region` | 177 + 33 + 23 |
| 打印族（`print`/`println`/`format`）的调用配置不是格式串 | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `a call whose configuration is not a format string: the printer writes \`name<fmt>(...)\` for the print family, and this operator's configuration is not a string, so its call has no spelling here` | 128 |
| 没有打印规则的算子（`#operatorExpression` 的兜底） | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `the operator '{}'` | 69 |
| 调用一个没有源码名字的函数（lambda 的图） | `src/stdlib/std/cml/cml.cpp#callExpression` | `a call of a function whose graph has no source name (a lambda)` | 64 |
| 类型印不出来：函数类型、tagged/cell tuple、`std::cml` 没有写法的类型（返回类型、参数、值、数组元素、元组元素分别各有一处） | `src/stdlib/std/cml/cml.cpp#checkType` | `the return type has the type '{}', which std::cml does not print` / `the return type is a tagged or a cell tuple` / `a parameter has the type '{}'…` / `a value has the type '{}'…` | 62 + 50 + 24 + 9 + 9 + 9 + 2 + 2 |
| 闭包：从外层函数捕获了一个值 | `src/stdlib/std/cml/cml.cpp#validateGraph` | `it captures '{}' from an enclosing function (a closure)` | 32 |
| 图上的节点属性或 tag | `src/stdlib/std/cml/cml.cpp#validateGraph` | `it has node attributes or tags` | 16 |
| 捕获没有源名字（端口名不是源码名字） | `src/stdlib/std/cml/cml.cpp#prepareGraph`、`#validateGraph` | `a closure capture '{}' without a source name` / `a captured module value without a name` | 10 |
| 无体 kernel 声明的算子没有可写的名字 | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `the operator '{}' without a printable name: '{}' is a body-less kernel declaration, and no program writes that name` | 9 |
| 读到的名字不是顶层名字（局部/帧里的值） | `src/stdlib/std/cml/cml.cpp#validateGraph` | `it reads '{}', which is not a top-level name` | 7 |
| lambda 带 `with` 参数或可变参数 | `src/stdlib/std/cml/cml.cpp#validateGraph`、`#lambdaExpression` | `a lambda with 'with' parameters` / `a lambda with a variadic parameter` | 4 |
| 命名类型的声明印不出来：名字不是源码标识符 / 泛型声明没有类型参数写法 / tag 读不出 | `src/stdlib/std/cml/cml.cpp#checkType` | `…whose declaration cannot be printed: a name that is not a source identifier` / `a generic declaration, and the printer writes no type parameters` / `a \`{}\` declaration, and the tag is not readable from the type` | 4 + 2 + 1 |
| 一个块里两个同名绑定（`static for` 展开的副本、`var` 与旁边的绑定） | `src/stdlib/std/cml/cml.cpp#processNode`、`#emitVariable`、`#emitValueDeclaration` | `two bindings of the name '{}' in one block: one expansion of a \`static for\` keeps the source name on every copy, and a block cannot declare one name twice` | 4 |
| 少于两条臂的分支 | `src/stdlib/std/cml/cml.cpp#branchExpression` | `a branch with fewer than two arms` | 3 |
| 把值收集进数组的循环 | `src/stdlib/std/cml/cml.cpp#loopExpression` | `a loop that collects values into arrays` | 3 |
| 构造的槽位不在其类型内 | `src/stdlib/std/cml/cml.cpp#fillExpression` | `a construction slot outside its type` | 2 |
| struct 上的下标（`[]` 只会解析到内建） | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `a subscript on a struct: the '[]' of the language takes an array or a string…` | 2 |
| 构造的模板值没有结构（类型有字段、字面量是空的） | `src/stdlib/std/cml/cml.cpp#constantText` | `a template value of '{}' that holds no struct: the literal written from it would be an empty struct where the type has {} field(s)` | 1 |
| 顶层 `var` / 顶层赋值 | `src/stdlib/std/cml/cml.cpp#emitVariable`、`#emitAssignment` | `a top-level 'var'` / `a top-level assignment` | 0（今天语料无样本） |
| `var` 没有初值 / 没有 cell 类型 / 没有值类型 | `src/stdlib/std/cml/cml.cpp#emitVariable`、`#emitValueDeclaration` | `'var' without an initial value` / `'var' without a cell type` / `'var' cell without a value type` | 0 |
| 赋值给 `var` 参数 / 赋值给没见过的 cell | `src/stdlib/std/cml/cml.cpp#emitAssignment` | `an assignment to a \`var\` parameter` / `an assignment to a cell the printer has not seen` | 0 |
| 通过引用读（`Ref`）与把函数绑到 `with` 参数 | `src/stdlib/std/cml/cml.cpp#validateGraph`、`#expression` | `a read through a reference` / `a function bound to its 'with' arguments` | 0 |
| `fail` 的 kind 不是常量 | `src/stdlib/std/cml/cml.cpp#emitFail` | ``a 'fail' whose kind is not a constant string: the statement is written `fail('Kind', message)`…`` | 0 |
| `match` 的模式不是常量（enum / tag / type 模式） | `src/stdlib/std/cml/cml.cpp#branchExpression` | `a match pattern that is not a constant (an enum, tag or type pattern)` | 0 |
| 无限或 NaN 常量、null 字符串常量 | `src/stdlib/std/cml/cml.cpp#constantText`、`#complexText` | `an infinite or NaN constant` / `a null string constant` / `an infinite or NaN complex constant` | 0 |
| `constas` 参数、可变参数、带 `with` 参数的 lambda 值 | `src/stdlib/std/cml/cml.cpp#validateGraph` | `a 'constas' parameter` / `a variadic parameter` | 0 |
| 成员读的名字不是源码标识符 / 字段名是空的 | `src/stdlib/std/cml/cml.cpp#memberReadExpression`、`#accessExpression` | `a member read whose name is not a constant string` / `a member read of a name that is not a source identifier ('{}')` / `a member read whose field name is empty, which is not a name the source can write` | 0 |
| 下标维度不是常量；区间没有边界 | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `an index on a dimension that is not a constant` / `a range without its bounds` | 0 |
| 构造字段的类型与类型声明不同（字面量没有那种转换的写法） | `src/stdlib/std/cml/cml.cpp#fillExpression` | `the field '{}' is written with a value of type '{}', which is not '{}'…` | 0 |
| 槽位常量没有朴素字面量写法（前端会把字面量折成常量数组，写回去建的是另一张图） | `src/stdlib/std/cml/cml.cpp#fillExpression` | `a construction whose slots are constants with no plain literal spelling has no faithful spelling…` | 0 |
| `struct` 转命名类型的转换（两边字段不同） | `src/stdlib/std/cml/cml.cpp#castExpression` | `a conversion of '{}' to the named type '{}': the two do not have the same fields, and the language has no spelling for the conversion itself` | 0 |
| printf/print 族里配置不是字符串以外的其它算子形状（两值/单值缺失） | `src/stdlib/std/cml/cml.cpp#infix`、`#prefix`、`#operatorExpression` | `the operator '{}' without two values` / `the operator '{}' without one value` / `the operator '{}' without one or two values` | 0 |
| 间接调用没有函数值 / 调用没有 callee / 调用带配置的函数丢了配置 | `src/stdlib/std/cml/cml.cpp#callExpression` | `an indirect call without one function value` / `a call without a callee` / `a call of a configured function without its configuration` | 0 |
| 内建算子名与本程序里的同名函数相撞 | `src/stdlib/std/cml/cml.cpp#operatorExpression` | `the operator '{}' is written by the name '{}', and this program declares a function of that name too: the printed file would call the program's one` | 0 |
| 嵌套位置上的函数常量 / 类型 `{}` 的常量 | `src/stdlib/std/cml/cml.cpp#constantText` | `a function constant in a nested position` / `a constant of type '{}'` | 0 + 2 |

## 三、图形状守卫（不是功能缺口）

另有 **约 30 条**拒绝属于「这张图本身不是打印机认得的形状」，不是语言构造的缺口，派活前应排除：
`a missing node`、`a dead node`、`an unknown node kind`、`a port without a source name`、
`a branch without its join`、`a join without the branch it joins`、`a branch without a selector`、
`an \`if\` that does not have two arms`、`a \`match\` whose arm count does not match its patterns`、
`a match arm without a pattern`、`a loop without state`、`a loop condition with statements or a sync block`、
`a constant without a type`、`a constant outside the static area`、`a function constant without a function`、
`a cast without a type` / `without an input`、`a member read without a member and a value`、
`a construction without a template` / `whose template is not a constant`、`an array construction without a template value`、
`a variable read without a cell`、`an index without a value and an index`、`a lambda without a function type`、
`a closure whose function is not a constant` / `of an anonymous function (a lambda)` / `whose capture ports and values do not match`、
`it has no function type`、`it has writings (it is not executable)`、`a lambda used as more than one function value`、
`a lambda wrapped in more than one closure (a shared lambda)`、`a value read from the frame`、`<type> has no type`。
它们出现在 `#validateGraph`、`#checkType`、`#expression`、`#branchExpression`、`#fillExpression`、`#dataExpression`、
`#castExpression`、`#accessExpression`、`#memberReadExpression`、`#lambdaExpression`、`#loopExpression` 里，
语料里今天**没有一条**命中（`REFUSALS families` 里没有这些原文）。

## 四、计数行

`抛出点=114 | 构造缺口族=34 | 图形状守卫条=约30 | 语料里今天被拒的程序=780（45 族） | 被用例钉住的族=2（都在 stream 计划）`

派活的优先级建议按语料命中排：**前五族（名称不是源码标识符 177、打印族配置 128、无打印规则的算子 69、调用 lambda 64、类型印不出 62+）合计约 500 个程序，占被拒的 64%**；
其中「类型印不出」与「打印族配置」最像能靠补写法解决，「名称不是源码标识符」要先决定打印机要不要给派生图起名字（语义问题，不是写法问题）。

## 五、结论

- **四十五族拒绝里，被用例钉住的只有两条**（都在 `test/plans/feat/compile/stream.plan.toml`）。另外四十三族是
  **「量过但没断言」**：打印机今天对它们的原文会一直照旧出现，直到有一天它不再拒绝 —— 而那一天**不会有任何红**。
- 所以**「缺功能」与「坏门」是两件事**。缺功能是打印机明确拒绝、程序照常报错，看得见；
  **一个没人断言的行为变化，连红都不会有**，看不见。这份清单量的是前者，缺的正是后者的门。
- 这也是为什么「语料命中数」这一列只能当**派活优先级**读、不能当绿读：780 个被拒的程序是账，
  而那 43 族「拒绝变不拒绝」是账外。