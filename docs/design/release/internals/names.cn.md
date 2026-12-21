# 命名空间与名字解析

本篇写一个写下的名字在编译期怎样落到一个声明上：命名空间在实现里是什么、名字的优先级在代码里写在哪、名字阶段怎样把每个模块的声明与导出读成程序的名字表、值的名字与类型的名字怎样读同一张表、`using namespace` 与导入怎样进入这张表、重名与歧义怎样报告，最后是核心库自己的 C++ 命名空间约定。读它的人是要加一个名字层、改导入或 `using` 的行为、或排查"为什么这个名字指向那里"的人。语言侧的规则见 `principles.cn.md` 的原则 10.2 与设计组 `docs/design/release/modules/modules.cn.md` 第 2、3 节，本篇不重复。名字之后的类型检查怎样使用这些答案见 `typecheck.cn.md`。

## 1. 命名空间不是对象

命名空间在实现里是名字里的路径，没有"命名空间对象"。声明在 `namespace A { namespace B { … } }` 里的 `f` 就是名字 `A::B::f`；同一个命名空间写成几块，就是几组带同一前缀的名字。这一步在 AST 构建器里完成：命名空间块里的顶层声明按外围命名空间的路径限定名字（`src/parse/include/camel/parse/ast/builder.h#qualifyRef`、`pushNamespace`），局部声明不限定。之后的所有阶段只面对完整的名字，不需要命名空间的数据结构；解析的规则只回答"一个写下的名字指哪条路径"。

两个构建器各自知道"当前处在哪条命名空间路径"：GCT 的 `namespacePath_`（解析类型名）与 GIR 的 `namespacePath_`（解析值名）。块里不带前缀的名字依次在所在的命名空间、外层的命名空间、模块顶层里找，类型与值一样。模块可以用自己的名字限定自己的东西（`shapes::area` 在模块 `shapes` 里就是 `area`）；这一步是 `moduleLevelName` 与 `lookupType` 里剥掉自己的模块名前缀。

## 2. 一条优先级规则，只写在一处

原则 10.2：局部 > 本模块 > 按名字导入的 > `using namespace` 带来的 > 内建。它在代码里**只写一次**，在 `src/compile/src/name_layers.h#nameRows`，是一个按顺序列出的数组，每一行有一句话说它是什么：

| 行 | 含义 |
|---|---|
| `Local` | 写下名字处有效的名字：参数、函数体里的 `let`、外层函数捕获的名字 |
| `Module` | 本模块自己的名字，从最内层命名空间到顶层，以及与声明文件并列的 C++ 模块所导出的东西 |
| `BlockHead` | 带头的块（`view`/`edit`）的函数体读头所指的模块：只在这个函数体里，把那个模块的导出当作自己的名字读 |
| `ImportedByName` | 按名字导入带来的名字，以及经导入的模块或命名空间的前缀（`m::f`）够得到的名字 |
| `UsingNamespace` | 当前有效的 `using namespace` 带来的名字 |
| `EveryImport` | 一个**步骤**而不是一层：运算符的重载来自每一层，经导入前缀够得到的名字从全部导入绑定一起读 |
| `AmbientImport` | 本模块的导入不请自来带来的名字 |
| `Prelude` | 前奏导出的名字，随每个模块而来 |

取第一个有这个名字的行（`firstRowHolding`）；一行说"有但给不出东西"（比如导入了一个模块没有导出的名字）时，查找就停在这一行，由调用者报告，不往下一行找。

**值的名字与类型的名字读同一张表**：值的链在 `src/compile/src/name_resolver.cpp#resolveValueName`（`gir::Builder` 的成员：值、实体、泛型），类型的链在 `src/compile/src/name_resolver.cpp#lookupTypeByRows`（`gct::Builder` 的成员）；两条链都经 `name_resolver.h#NameResolver::resolve` 走同一份行表，各自用自己那一类的表回答每一行，不适用的行回答"不是这一行的"。类型名没有 `Local` 行（参数与 `let` 是值），也没有运算符行。加一层、挪一层，对所有名字同时生效，没有哪条链会改到一半。`Local` 与 `Module` 两行由各构建器在自己的作用域里先回答（值的链读图作用域、模板作用域与装饰作用域；类型的链读类型作用域），所以值的查找从 `rowsFrom(NameRow::BlockHead)` 起，类型的查找从 `rowsFrom(NameRow::Module)` 起。

**行内与行间**：同一行里同名的函数合成一个重载集，签名相同是错误；行与行之间不合并，先到先得。运算符（`__add__` 之类，`isOperatorName`）例外：它的重载来自各层（`EveryImport`），对命名类型的值做运算时还在该类型声明模块导出的重载里找（原则 5.7）。

## 3. 名字阶段与名字表

一个模块的 GCT 建好之后、类型检查与声明之前，名字阶段（`src/compile/src/name_table.cpp#Builder::declareNames`，在 `src/compile/src/module_source.cpp#SourceModuleFrontEnd::buildConstructionTree` 里调用）把它的顶层读进程序的名字表（`src/compile/src/name_table.h#NameTable`）。表是整个程序一张，每个模块一份 `ModuleNames`；已有表的模块不重读。目的是让"一个名字指什么"在类型检查与建图之前一次定下，后两个阶段只问表，不各自再分类一遍。

一个模块的 `ModuleNames` 记着：

- **声明**（`Declaration`）：顶层的每个值、函数、泛型函数、运算符重载、遍、类型，各带种类（`NameKind`）、所在模块、GCT 节点、函数的写下的签名、参数默认值与 `when`，泛型函数另带声明模板（`src/compile/include/camel/compile/template.h#Template`）；按名字分成 `values`、`functions`、`generics`、`operators`、`passes`、`types` 几张表，同名的函数在 `functions` 里是一个重载集；
- **导出集**（`ExportEntry`）：导出名单里的每个名字属于哪种形式（`ExportForm`：一组函数、泛型、值、标签、类型、遍、只有原生实体、资源、可重载的运算符组、并入内建运算符组、或名单写了而模块没声明的未解析名字）。导出集只在 `ModuleNames::readExports` 一处决定；声明模块时只按它造实体。

导入的各行向它问：`NameTable::importedRow` 回答不需要块内 `using` 状态的几行（`ImportedByName`、`EveryImport`、`AmbientImport`、`Prelude`），答案是"这一行没有这个名字""这一行有、并给出这些声明""这一行有，但导入的模块没有导出它"（`RowResult`）；`headAnswer` 回答带头块的头所指的模块导出什么；`exportAnswer` 回答一个模块在某个名字下导出什么（只有标签、有实体、没有）。用 C++ 写的模块没有 `ModuleNames`，由它自己的实体回答。

每次查找的结果还作为一条记录留下（`name_resolver.h#NameResolution`）：解析到的声明或重载集的每个候选（带签名、默认值、`when`）、哪一行答的、种类，以及查找停在"能说出这个名字、还说不出声明"的哪个缺口（形参或 `let`、`var` 的当前值、按需建的图、重新读的命名空间、导入了却没导出、没有这个名字）。记录按使用点（origin）存，一个使用点一条（`NameResolver::latestAt`）。记录是观察，不改变解析。

## 4. 导入与 `using namespace`

导入由内核的模块对象保存（`src/kernel/include/camel/core/module/module.h#Module`），分两层（`ImportLayer`）：

- `Named`：本模块的 `import` 带来的名字，按名字引入、改名引入（`import { find as str_find }`）或经模块、命名空间的前缀（`m::f`）；
- `Ambient`：不请自来的，如内建模块与算子模块带来的算子组。

`All` 把两者合并，运算符就用它。导入只绑定名字，不执行也不建节点；被导入的 Camel 模块在 GCT 阶段已编译到 `Declared`，建图器按名字取它的导出实体（`importedEntity`）。导入的名字冲突（两条按名字导入带来同名、同签名的函数，或同名的值与函数）在建函数体之前报 `ImportNameConflict`（`reportImportNameConflicts`）。

`using namespace` 只在它所在的块里生效：模块顶层、命名空间块（记成声明的 `scopeUsings`）、函数体里的块，GCT 树的旁表 `Tree::usingsOf` 记着每个块与顶层声明的 `using`。构建器维护一个 `using` 的栈（`usingFrames_`），进块压入、出块弹出；重开同一个命名空间块，前一块里的 `using` 不带到后一块。`using` 的对象可以是导入的模块或其中的命名空间，也可以是本模块的命名空间（`usableNamespace`）。查找时 `throughUsing` 把每一个有效的 `using` 与写下的名字拼成路径，先在本模块的命名空间里找，再在导入里找，同一个东西经几条路径到达只算一个。若还剩多个：它们都是函数且参数类型两两不同，合成一个重载集；否则是 `AmbiguousName`。

## 5. 歧义的报告

一行把同一个名字持有多次、而这一行自己的规则分不清时是 `AmbiguousName`。报告的措辞与结束建图的动作只写在 `src/compile/src/name_layers.h#reportAmbiguousName`：诊断的位置由调用者给（写这个名字的记号），候选以各自的完整名字（所在模块里的限定名，不论导入时起了什么别名）按读到的次序列出。一行持有哪些候选是这一行的事（类型靠它指向的类型区分，实体靠它合并的重载区分），"有多个、读者看到什么"只在这里决定。这样值与类型的链用同样的话报同一类歧义。

## 6. 模块的身份与导入的查找

名字解析需要知道"导入的是哪个模块"。模块名就是文件名，模块的身份是它解析到的文件（规范化后的绝对路径，`.cml` 加 `.cmo` 的以 `.cmo` 为准），所以一个程序里可以有两个同名的模块（设计组 `docs/design/release/modules/modules.cn.md` 第 1.1 节）。查找顺序（`Context::resolveModulePath`）：导入方自己所在的目录，然后是模块根（`-I` 给出的目录按给出的顺序，再是 `CAMEL_PACKAGES`），最后是随安装的标准库。入口程序与库模块同一条规则，一次导入只试一个名字。找不到报 `ModuleNotFound` 并列出试过的每个目录，找到但加载失败是那个模块自己的错误，不再试别的位置。

显示用的名字（诊断、调试器、语言服务器、图名）是 `模块::路径::名字`，不引起歧义时省略模块名；入口模块的函数不带模块前缀（`src/compile/src/gir/program.cpp#qualifiedName`）。两个同名模块同时出现时，点名其中一个的诊断附上它的文件路径。

## 7. 失败的声明与"中毒"的名字

一个声明失败，它本该绑定的名字被记下（建图器的 `poisonedNames_`、`failedBodies_`，GCT 的 `poisonedTypes_`），之后对这个名字的引用静默失败，不再报告，所以只报告独立的错误（`diagnostics.cn.md` 第 3 节）。中毒按作用域记：内层作用域里遮蔽它的新声明照常声明。整个模块的导入失败时，它会带来哪些类型名未知，之后该模块的任何未解析类型都不再报告。

## 8. C++ 的命名空间约定

核心库（`src/` 下的编译器、内核、运行时）以 `camel` 为根命名空间，命名空间与头文件路径一一对应：

| 路径 | 命名空间 |
|---|---|
| `camel/parse/` | `camel::parse`；`camel/parse/ast/` 是 `camel::parse::ast`，别名 `AST`；`camel/parse/syntax/` 是 `camel::parse::syntax` |
| `camel/compile/gct/` | `camel::compile::gct`，别名 `GCT` |
| `camel/compile/gir/` | `camel::compile::gir`，别名 `GIR` |
| `camel/compile/typecheck/` | `camel::compile::typecheck` |
| 名字表与名字解析（`src/compile/src/name_table.h`、`name_layers.h`、`name_resolver.h`） | `camel::compile::name` 与 `camel::compile`（行表与解析记录） |
| `camel/core/…` | `camel::core::…`（`error`、`module`、`context`、`type`、`data`） |
| `camel/core/source/` | `camel::source` |

别名在 `ast.h`、`gct.h`、`gir.h` 里各定义一次；实现文件里可以 `using namespace GIR`，头文件里不可。新增头文件必须在以 `camel` 为根、与路径一致的命名空间里；不在全局作用域加类型，不加不带 `camel` 的新根命名空间。工具与应用（`tools/` 下的命令行、调试器、语言服务器）保持各自的命名空间，不归入 `camel::`。

## 9. 不变量

- 一个名字落到哪里，只由 `nameRows` 的次序与各行的内容决定；不得在别处再写一遍次序。
- 一个名字的含义只由名字表与行表回答，类型检查与建图都只问它们（`typecheck.cn.md` 第 3 节）；导出集只在 `ModuleNames::readExports` 一处决定。
- 解析只看定义处的词法环境与定义处模块的导入，不看调用者导入了什么（原则 5.7、10.3）。
- 模块的身份是文件，名字只用来显示和写。
