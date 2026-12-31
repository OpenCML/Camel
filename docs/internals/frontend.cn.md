# 前端：从源码到图

本篇回答：源码怎样变成一张图，前端各阶段各管哪一件事、交给下一阶段什么、哪些不变式必须成立。读者是要改文法、名字规则、重载与泛型、建图翻译、诊断，或给前端新增一种语法结构的人。前端的目标形状是：阶段各管一件事；类型在检查阶段定下；建图只做机械的翻译；效应不在建图器里算；每条诊断唯一归属一层。语言侧规则见 [原则](../design-principles.cn.md) 的 3.5、6.1、6.2、7.1、7.5、7.7、14.1、14.2 与 `docs/design/types/generics.cn.md`。

## 1. 职责

编译只有一件事：把源码变成图（原则 9.8、10.1）。源码保留书写形态（链式管道、复合赋值、推导式、`&&`、`||`、格式化字符串），图只有少数几种节点；中间隔着名字、类型、重载、泛型实例与捕获这些决定。前端分五个阶段，每个决定只在一处做：

```
源码 ─词法、语法→ CST ─AST 构建→ AST ─GCT 降低→ GCT ─名字阶段→ 名字表 ─类型检查→ 树＋旁表 ─建图→ 草稿图 ─链接、全程序分析→ 冻结的图
```

- **解析**：文本到树，回答"写了什么"。
- **名字解析**：名字到声明；优先级规则只写一份，值与类型读同一张表。
- **类型检查**：表达式类型、每次使用选中的声明、每次调用要的泛型实例、捕获的合法性，写在树旁的记录里。
- **建图**：按记录逐节点机械翻译成草稿图，不推类型、不选重载、不查名字含义、不测效应。
- **全程序分析**：链接捕获，测量效应与资源，跨函数的性质写成事实、求不动点。

编译器是黑盒，只要求交出合乎图模型的图；类型函数、`when` 条件、静态循环界这类决定"建什么图"的计算是编译器内部的事。`std::macro`、`std::opt` 是用户写进流水线的普通遍，与编译无关。

## 2. 边界与接口

- `src/parse/include/camel/parse/parse.h#CamelParser`：把全文登记进 `SourceContext`，做词法、语法、AST 构建；`tree()` 在任何结果下留着最后一次的树，供语言服务器读有语法错误的文件。
- `src/kernel/include/camel/core/module/source_loader.h`：内核定义的装载接口；内核不读源码也不编译，每一步交给编译器注册的 `src/compile/src/module_source.cpp#SourceModuleFrontEnd`。
- `src/compile/include/camel/compile/gir/encode.h#encodeToRuntimeProgram`：草稿编码成冻结图，前端交给图存储的唯一出口。
- `src/compile/include/camel/compile/semantic_recorder.h#SemanticRecorder`：可选观察口，语言服务器经它得到按位置的语义模型。

前端向下用内核的类型、算子表、模块与导出表、`SourceContext`，向上只交出图与各模块的导出。遍只看图，不读语法树、不调解析或编译（[overview.cn.md](overview.cn.md)）；编译器不引用执行器与遍。规则、遍声明、遍参数需要解析器与 AST，由解析层实现、装载时登记给执行层，执行层不引用解析器（原则 14.4）。

模块的装载是一台按阶段推进的状态机（`src/kernel/core/module/userdef.cpp#UserDefinedModule::compile`，`CompileStage { None, AST, GCT, Declared, Done }`）：`AST` 解析；`GCT` 建 GCT、读名字表、类型检查；`Declared` 声明；`Done` 建图并链接。只有入口模块驱动最后一步，别的模块停在 `Declared`，由入口模块连同整个导入闭包一次建出。

## 3. 不变式

1. 每个决定只在一个阶段做：重载选择只有一个解析器，名字优先级只写一处，实例键只有一个产生函数，`var` 只降成 SSA。
2. 建图器读到的类型与选中的声明都来自检查器的记录；检查器不建图、不调建图器，名字含义全部来自名字表。
3. 建出的图里只有具体类型，没有名字查找、未实例化的泛型与 `var` 的单元；遍与后续阶段只看图。
4. 一个函数体与一个顶层值各只建一次，建图次序不影响结果；同一个实例键在整个程序里只有一张图。
5. 一个模块的 GCT 与模块同寿，任何从 GCT 重新降低的路径（泛型实例）都从同一棵树出发。

## 4. 解析

文法由写在解析器里的规则决定，不由对剩余输入的预测决定（原则 6.1）。每条产生式是一个解析函数，上方注释就是产生式本身，语言参考的文法块与记号表由 `scripts/check-grammar.mjs` 对着注释生成与核对。

**记号与两条版面规则。** `src/parse/include/camel/parse/syntax/lexer.h#Lexer` 给每个记号两位标志：`SpaceBefore`、`NewlineBefore`，版面规则只看这两位；注释是缓冲里的记号，由解析器跳过，记号缓冲加源文本无损。`token_kinds.def` 是唯一拼写关键字与运算符的地方。`>` 总是单独的记号。词法错误记在 `TokenBuffer::errors`，出错文本保留为 `Error` 记号，有词法错误的文件不再报语法错误。

- **尖括号紧贴**：`with` 实参与类型实参的 `<` 紧贴前一个记号。词法分析器据此把 `<` 分成 `LAngle`（`lexer.cpp#endsAngleHost`）与比较的 `Lt`；比较要在 `<` 前留空格，否则报 `SyntaxDiag::ComparisonNeedsSpace`。闭合方向由解析器按位置判定（`parser_impl.h#ParserImpl::angle_` 记当前直接所处的 `<`，进入括号或块时清空），`f<a, b >` 报 `SyntaxDiag::AngleCloseAfterSpace`。
- **换行结束语句**：文法要求下一个成分时不论换行都照取；只有各层二元运算符的循环才看换行（`parser_impl.h#lineBreak`）。括号与结构体字面量之内换行无意义；行尾是运算符、`,`、`=>` 等的续行；下一行以能开始语句的记号开头是新语句；以 `else`、`then`、`catch`、`case`、`from`、`)` 等开头的续行；行首的 `+` 报 `SyntaxDiag::LineStartsWithOperator`。

**产生式与前瞻。** 解析器分在 `src/parse/src/syntax/parser.cpp`（程序、声明、语句）、`parser_expr.cpp`（表达式，文件头有优先级表）、`parser_type.cpp`（类型）。一元负号自成一级，比 `->` 紧、比 `^` 松（原则 6.2）；`&&`、`||` 保留给分支。解析不回溯：定不下读法时只向后看有限个记号（`peek`），嵌套超过 `ParserImpl::kMaxDepth`（400）层时报错。

**恢复。** 解析器总是交出一棵覆盖全部记号的树：遇错记一条 `SyntaxError`，展开到最近的语句循环重新同步，被跳过的部分成为 `Error` 节点，每处独立的错误报一条（`src/parse/src/syntax/report.cpp#reportSyntaxErrors`）。

**CST 与 AST。** CST（`src/parse/include/camel/parse/syntax/cst.h#Tree`）持有记号缓冲与三个向量，节点定长，子树是连续区间，没有每节点一个对象。保留具象树的理由：格式化器与语言服务器要每个记号与每条注释在原位，有错误的文件也一样，而 AST 丢掉两者且只从正确的文件建出。AST（`src/parse/include/camel/parse/ast/builder.h#Builder`，形式描述 `docs/Camel.asdl`）一个产生式一个 `visit`，并做这些脱糖：

- 命名空间限定：顶层声明按外围路径限定名字（`qualifyRef`，原则 14.2），之后所有阶段只面对完整名字。
- 规则与事实：`rule`、`fact` 补出导入与制造函数的调用（`src/parse/src/ast/builder_rule.cpp#visitRuleDecl`），之后是普通声明与调用。
- 标签与权限：`#` 标签挂在声明或块上作为 `TagUse` 孩子；许可组先于声明收集（`collectProgramPermissionGroups`）。
- 作废写法与负字面量：装饰器在这里被拒绝（`rejectDecorator`）；作用于数字字面量的一元负号折成负字面量。

**与解析器共用文法的两处读取**：资源子句（`src/parse/include/camel/parse/resource_clause.h`）读成唯一的表示（`camel/core/resource_set.h`）并能写回文本，解析器、格式化器、代码生成、遍声明都调这一处；遍声明与遍参数（`src/parse/src/pass_declarations.cpp`、`pass_spec_reader.cpp`）供流水线知道哪些无体声明是遍、把命令行 `key=value` 按声明类型读成常量（原则 10.3）。

**新增一种语法形式**要改的地方是固定的。先在 `token_kinds.def` 加关键字、在 `node_kinds.def` 加节点；再写解析函数，在分派处加一支，能开头一条语句的还要加进 `ParserImpl::startsStmt`；然后是 AST 构建器（`src/parse/src/ast/`）、格式化器（`src/tools/format/fmt.cpp`）、语法索引（`src/compile/semantic/syntax_index.cpp`）各加一支；最后把产生式写进语言参考的文法块，补齐之前 `scripts/check-grammar.mjs` 不通过。解析器是手写的，没有要重新生成的表。

**不变式**：

6. 树的叶子恰好是全部记号；格式化后的文本与原文有相同的 AST（`frontend.fuzz_lossless_tree`、`frontend.format_keeps_ast`，`test/plans/feat/parse/frontend.plan.toml`）。
7. 产生式注释、语言参考文法块、记号表与节点种类彼此一致（`grammar.reference_in_step`）；解析器对任何输入不抛、不无界回溯。

## 5. 名字解析

命名空间没有对象：`namespace A { namespace B { … } }` 里的 `f` 就是名字 `A::B::f`，限定在 AST 构建时完成，解析的规则只回答"一个写下的名字指哪条路径"。

**一条优先级规则，只写在一处。** 原则 14.2：局部 > 本模块 > 按名字导入 > `using namespace` > 内建。它只在 `src/compile/src/name_layers.h#nameRows` 写一次，一个按顺序列出的行数组：`Local`、`Module`、`BlockHead`（带头的块的头所指模块的导出）、`ImportedByName`（含经导入前缀 `m::f` 够得到的名字）、`UsingNamespace`、`EveryImport`（一个步骤而非一层：运算符重载来自每一层）、`AmbientImport`、`Prelude`。取第一个持有这个名字的行（`firstRowHolding`）；一行说"有但给不出东西"时查找停在这行，由调用者报告。**值与类型的名字读同一张行表**：两条链都经 `src/compile/src/name_resolver.h#NameResolver::resolve`，各用自己那类的表回答。同一行内同名函数合成重载集，行与行之间先到先得；运算符例外，重载来自各层并包括命名类型声明模块导出的重载（原则 7.7）。

**名字表。** 名字阶段（`src/compile/src/name_table.cpp#Builder::declareNames`，由 `SourceModuleFrontEnd::buildConstructionTree` 调用）在 GCT 建好之后、类型检查之前，把每个模块的顶层读进程序的名字表（`src/compile/src/name_table.h#NameTable`，每个模块一份 `ModuleNames`），使"一个名字指什么"一次定下，后两个阶段只问表。`ModuleNames` 记声明（`Declaration`：种类、模块、GCT 节点、写下的签名、`when`、默认值，泛型另带 `src/compile/include/camel/compile/template.h#Template`）与导出集（`ExportEntry`，只在 `ModuleNames::readExports` 决定）。导入的各行向表问（`importedRow`、`headAnswer`、`exportAnswer`），答案区分"没有"、"有并给出声明"、"有但导入的模块没导出"（`RowResult`）；C++ 模块由它自己的实体回答。每次查找留一条观察记录（`NameResolution`），不改变解析。

**导入与 `using namespace`。** 导入由内核的模块对象保存（`src/kernel/include/camel/core/module/module.h#Module`，`ImportLayer` 分 `Named` 与 `Ambient`），只绑定名字，不执行也不建节点；同名同签名的导入冲突在建函数体前报 `ImportNameConflict`。`using namespace` 只在所在的块里生效（旁表 `Tree::usingsOf`，构建器的栈 `usingFrames_`），重开同一命名空间块不带过前一块的 `using`；同一东西经几条路径到达只算一个，剩多个时参数类型两两不同的函数合成重载集，否则 `AmbiguousName`，措辞与动作只写在 `name_layers.h#reportAmbiguousName`。

**模块的身份与查找。** 模块的身份是它解析到的文件，所以一个程序里可有两个同名模块；查找顺序（`src/kernel/include/camel/core/context/context.h#Context::resolveModulePath`）：导入方所在目录、模块根（`-I`，再 `CAMEL_PACKAGES`）、随安装的标准库。找不到报 `ModuleNotFound` 并列出试过的目录，找到但加载失败不再试别处。身份的拼法（`@entry/`、`@stdlib/`、`@<root>/`、`@file/`、`@builtin/`）在模块登记装载时算一次、存在模块上（`Module::identity`，`Context::moduleIdentity` 读同一处），不以旁表记，也不在调用处各自算：上下文固定的部分（入口目录、根与标准库根）第一次算身份时归一化一次，每个模块只归一化自己的路径一次。

**不变式**：

8. 名字落到哪里只由 `nameRows` 的次序与各行内容决定，次序不在别处再写；名字含义只由名字表与行表回答，导出集只在 `readExports` 决定。
9. 解析只看定义处的词法环境与定义处模块的导入，不看调用者导入了什么（原则 7.7、14.3）；模块的身份是文件，名字只用来显示。

## 6. 类型检查

一个 `src/compile/include/camel/compile/typecheck/type_checker.h#TypeChecker` 对应一个模块的一棵 GCT，在名字表读完之后、建图器声明该模块之前运行，与树同寿（建图器之后还向它要泛型实例的函数体副本）。

**输出是旁表，不是新树**：`src/compile/include/camel/compile/gct/typed_tree.h#TypedTree`，以节点编号为键。一条记录（`TypedNode`）有：`type`（值的类型）、`expected`（所在位置期望的类型，位置不期望什么时为空）、`selected`（选中的声明，选的是源码声明，从不是图节点；算子规则带身份与解出的签名 `ResolvedOperator`）、`binding`（名字解析到的局部声明、能否被写穿、是否被捕获）、`loop`、`each`、`unpack`、`narrowing`，以及只属于泛型候选的 `pending`。没有记录的节点是检查器没有下结论的节点；"没有记录"与"记了错误的结论"是两回事，后者是缺陷。`Tree::clone` 不复制记录，副本是另一个上下文里的节点；按需检查的函数体（推导没写返回类型的函数、`when` 条件、静态展开的体）写检查器私有的覆盖层，所以树里的记录只来自正常的一遍与实例副本。函数的类型在这里一次定下，建图器不带着开放类型边建边改。

**重载解析。** 所有使用点（调用、运算符、把名字当值读、显式类型实参、`when` 与 `match type` 守卫里的谓词调用）经唯一的 `src/compile/src/typecheck/overload_resolver.h#resolveOverload`：输入 `UseSite`，输出 `Resolution`，结论 `Status` 是 `Selected`、`Ambiguous`、`NoMatch`、`UnmetCondition` 或 `Undecided`；有任何一个候选未决，这个使用点就什么也不选。两个候选对同一次调用都适用就是歧义，不按书写次序取舍、不设优先级（原则 6.4）；候选只按签名与 `when` 判断，选定之后函数体编不过是这个调用的错误，不是换下一个候选的理由。候选（`Candidate`）是声明级的，不是图；收集不去重也不预先按层遮蔽，由"适用"决定。绑定在整个候选集上做一次（`overload_binding.h#planBinding`），适配分三段：按写下的类型精确适配并判条件；实参进入形参位置（`gct/argument_entering.h#enteringArgumentType`，字面量取形参类型）；流的入口；原则 7.1 的"先精确，再让字面量取类型"就是前两段的先后。"进入"的规则放在 `compile/gct/` 的共用头里，检查器与建图器读同一份。`when` 与守卫由 `ConditionOracle`、`ConstOracle`、`TypeOracle` 回答"成立、不成立、不知道"，"不知道"让候选未决而不是猜。

**泛型：由检查器发起实例化。** 泛型函数在调用给出类型之前不检查、不建图（原则 7.5），给出之后函数体按类型绑定检查一份并建成普通的图；图上没有泛型。类型层的表示在 `src/kernel/include/camel/core/type/typevar.h`（`TypeVarType`、`TypeFunctionType` 与 `substituteTypeVars`、`bindTypeVars`、`unifyTypeVars` 等；没有要换的变量时必须返回同一对象，建图器按指针比较类型）。声明模板 `Template` 由名字阶段读出，建图器另配图模板 `src/compile/src/gir/builder_types.h#GenericTemplate`。一个使用点选中泛型候选且绑定、`constas` 值与函数类型都已具体时，`TypeChecker::Impl::requestInstanceAtUse` 向实例表要实例：绑定取自解析器对泛型候选的整套拟合，`instanceKeyOf` 造键，键已有检查过的副本就复用，否则 `TypeChecker::instanceFunction` 克隆模板函数节点并在绑定下检查，记录写在声明所在树的副本节点编号上。不满足发起条件的使用点由建图器在建图时要同一个键的实例；两边用同一个键与同一张表（`src/compile/src/typecheck/generics.h#InstanceTable`，值 `InstanceRecord`），不会造出两份。实例的键只有 `src/compile/src/typecheck/instantiation.h#instanceKeyOf` 一个产生函数：声明模块的身份、限定名、声明签名、重载序号、类型实参（含接收者传入模板的 `$template:<形参>`）、`constas` 值与种类标记；类型实参按声明次序列出：头的 `::<...>` 参数，再是只在签名里出现的类型变量，再是参数命名的 `$template:`/`$resources:` 绑定（按参数次第），实例名与键一样按这个次序读写，不按调用绑定它们的次序；声明里未定的 extent、命名维度、`with` 实参的值不进键。类型实参无界增长、实例嵌套过深或实例化成环由原则 7.11 的诊断报（`GenericTypeArgumentGrows`、`GenericInstantiationTooDeep`、`GenericInstantiationCycle`），上限在 `src/compile/src/gir/builder.h#Builder::kMaxOpenInstancesOfOne`、`kMaxInstantiationDepth`，检查器的遍历用同样两个数，越过时把请求留给建图器去报。泛型函数可以出现在任何期望函数的位置，也可以作为泛型函数值保留类型变量：直接绑定（`let g = id`、`let p = choose<pick: false>`）、写在泛型函数类型上（`type Id = <T>(x: T) => T`）、或交给参数类型是泛型函数类型的泛型接收者（`p: Pass`，接收者的类型实参把 `p` 特化成具体函数类型，隐藏绑定 `$template:<形参>` 进同一个实例键）。值在应用它的位置才实例化（原则 7.5），`when` 在应用处检查而不在绑定处；没有位置定下类型时报 `GenericFunctionAsValue`（`println(id)`、运行期下标从容器取出的值）。内建高阶算子在建实例**之前**先把候选函数类型交给算子问，被拒绝的实例的函数体不被建出。

**捕获分析。** 闭包捕获的是值，不能给外面的名字赋值（原则 3.5）；流不能被捕获去多次读（原则第 5 节）。这两条在 `src/compile/src/typecheck/capture_analysis.h#CaptureAnalysis` 里查（`StreamCaptured`、`ClosureAssignsCapturedName`）。检查器与建图器报的位置可能不同，`typecheck/capture_coverage.h#CaptureCoverage` 记着检查器已报的每一条，建图器遇到同一条只挂自己的位置作次要位置，不再报一条。

**不变式**：

10. 记录只由检查器写；一个节点的记录只描述它所在的上下文；没有结论的节点没有记录，不用占位或猜的类型填记录。
11. 一个使用点只有恰有一个候选适用、没有任何未决候选时才记 `selected`。
12. 同一个实例键只有一份检查过的副本，键由 `instanceKeyOf` 唯一产生。
13. 检查器不测效应，不改函数类型里的资源分量；一条捕获只报一次。

## 7. 建图

**GCT。** GCT 管"这是什么"：把书写形态降成三十种以内的节点（`src/compile/include/camel/compile/gct/types.h#NodeKind`），把类型表达式解析成 `Type`，定下名字所属的模块与命名空间；它不定表达式类型，不选重载。二元与一元运算降成对运算符的调用，`&&`、`||` 是 `BranchKind::LogicalAnd/LogicalOr` 的分支（原则 6.2）。一个模块的 GCT 由 `src/compile/include/camel/compile/gct/tree.h#Tree` 持有：节点定长、无虚函数、从树的竞技场分配；一个节点至多是一个节点的孩子，要用两处时 `Tree::clone`；不属于每个节点的事实放旁表（标签用法、`do atomic` 的资源列表、`using`、带头块所读的模块），类型检查的记录 `Tree::typed()` 是另一张。构建器（`src/compile/src/gct/builder.h#Builder`）：先声明本模块的类型，再把被导入的 Camel 模块编译到 `Declared`，之后降低其余部分，互相导入的类型成环报 `ModuleTypeCycle`（原则 14.1）；脱糖：格式化字符串、推导式（建图时是没有状态的 `LOOP`，原则 4.2）、`??`、`!!`、`x!`、`&&`、`||`（降成 `PICK`）、复合赋值与路径写入；字面量按写下的值保存，类型到建图才定（原则 7.1）。

**声明、建图、链接。** `src/compile/src/gir/builder.h#Builder`（上下文一个，不按程序分）为上下文里的每个程序建图：每个模块的函数各是自己的图；每个编译单位（`ModuleUnit`）——入口、被当作入口的库、被导入的模块与前奏——的顶层值在自己的顶层图里；`assembleProgram(entryUnit, entryFunction)` 按单位次序把导入的单位、前奏与入口的顶层段并进根图 `__root__`（入口最后），接上这些节点要的捕获，建对 `main` 的调用（被当作入口的库是它的入口函数），返回根图（原则 14.1）。程序里有哪些图按入口单位的闭包连同前奏选，不再冻结或裁剪根图。每个编译单位一个建图器，共享上下文的名字表、导出表、实例表；入口程序与工具程序（遍、算子定义、宿主调用）都走同一条 `buildClosure`→`assembleProgram`，各拿自己的 `ProgramAssembly`。声明阶段建的根图属于正在编译的程序：程序自己的声明在一个作用域里，根图建在它自己的 `ProgramAssembly`（由调用者持有）；不在任何程序作用域里声明的（入口程序及其库的声明）属于入口程序，那个 `ProgramAssembly` 由上下文持有。声明、建图与编码各由一个作用域对象把该程序的 `ProgramAssembly` 设为当前，供期间读它的深辅助函数使用，离开即恢复；规则模板的实例化与发布、规则实例的编码取当前程序的 `ProgramAssembly`（当前有程序作用域时是它，否则是入口程序），并把它设为当前。

1. **声明**（`declareModule`）：把根下的 `DECL` 建成没有函数体的函数图，登记泛型模板、顶层值与类型，按导出集造导出实体；这一步不看别的模块的任何东西，所以模块可以互相导入。
2. **建图**（`buildClosure` → `buildUnits`）：函数体与顶层值在第一次被用到时才建，谁先用到谁建（跨模块也一样），所以顶层与书写顺序无关；正在建的值又被用到是 `ModuleValueCycle`（原则 14.1）；导入的模块有错误时导入方不建，只在 `import` 处报 `ImportedModuleHasErrors`；一个单位命中模块缓存时函数体从缓存读回（见 [模块、单位与缓存](modules-units.cn.md)）。
3. **链接**：按端口次序给直接调用接上还欠的捕获、把图后来才取到的捕获补到函数值上（`linkCaptureSites`，最小不动点），由 `assembleProgram` 把各单位的顶层段并进根图、接上捕获并建对 `main` 的调用，再做全程序分析。各单位的图在建立时就从程序共用的计数器（`context.graphIds()`）取号，没有事后再把各单位编号并成一套的一步。

建图器在模块之间切换时整个保存再恢复"当前在哪里"（`program.cpp#UnitContext`）。用 Camel 写的遍自成一个程序，由上下文的同一个建图器建（`SourceModuleFrontEnd::compileProgram`）：`buildClosure` 建单位、`assembleProgram` 拼出它自己的根图，它自己的 `ProgramAssembly` 由调用者拿着，交给 `encodeProgram(freshIds=true)` 编码。宿主调用泛型导出函数的解析也在同一个建图器上：它把模块的闭包声明进去（`Builder::declaresModule` 认已声明的模块，`declareClosure` 汇编前奏与导入），再用 `Builder::inModule` 在模块的状态里读模板、把诊断记进调用自己的 sink（`SourceModuleFrontEnd::resolveHostCall`）。

**翻译的规则。**

- **按记录翻译**：类型与位置期望的类型读检查器的记录（`src/compile/src/gir/builder_literal.cpp#typedTypeOf`、`typedExpectedOf`），选中的声明读 `selected`，泛型实例取检查过的副本（`builder_generics.cpp#typedInstanceFunction`）。
- **字面量**保留写下的精确值直到上下文定出类型（原则 7.1），只含字面量的表达式精确折叠。建图时的编译期求值（类型函数、`when`、静态循环界、`static` 调用）只有一个求值器 `src/compile/src/const_eval.h`，规则与执行器一致，不一致按缺陷处理。
- **捕获按值绑定**：函数用到外层图的值经捕获端口取得（`src/compile/src/gir/captures.cpp`）；端口记着它代表的节点即"来源"，调用者按同一个来源取值（`captureInto`），不按名字重找，捕获沿调用链向上传到计算这个值的图。
- **`var` 与 SSA**：`var` 没有单元，每次写是一个新值，名字重新绑定到它（原则 3.5）。`src/compile/src/gir/ssa_env.h#SsaEnv` 的信息单位是声明不是名字，`rebind` 是写动绑定的唯一地方；分支的臂各记自己的写、臂结束时还原再按写入合流，循环头把声明作为端口携带。
- **编译期展开**：`match type` 只建被形状选中的分支，`static for`、`static loop` 按字段展开，`static` 调用与带 `..ts` 的调用就地展开，图里不留下它们（`src/compile/src/gir/builder_static.cpp#Builder::visitTypeMatchNode`、`src/compile/include/camel/compile/gir/static_expand.h`）。
- **`for` 取元素**：数组按第一维取，是核心规则，不经任何模块。若改成调模块的算子，取元素的位置就成了算子节点，常量数组的长度对事实 `core.loopDomain` 就看不见了。字符串与映射先经 `__iter__` 算子（`struct/iter_str`、`coll/map_items`，按类型决议）换成数组，所以各后端只有一套取元素的驱动。程序为自己的类型写的 `func operator for` 落进同一个算子组，可以交回流：`for` 每轮拉取一次，`each` 没有这种形式，由调用者拒绝。入口是 `src/compile/src/gir/builder_control.cpp#Builder::iterableElements`。
- **只追加的循环状态**：初值是 `[]`、循环体只往后追加的状态，逐轮传整个数组没有必要。建图器认出它（`Builder::collectLoopAppends`），给 `LOOP` 一个收集槽，循环体每轮只交出追加的那个值；按数组交付时，有声明状态的 `loop`（收集各轮之后的状态）、无状态而体交出值的 `loop`（推导式属于这一种）与体尾 `...` 摊开的 `loop`（收集各轮的 run）同样各有一个收集槽，`each` 建的是 `EACH` 节点、值就是收好的数组，没有这个槽。循环的值与体的每轮结果都是"先状态、后收集槽"，哪个分量在哪里一律问 `src/kernel/include/camel/runtime/loop.h#LoopLayout`，读者不自己加偏移。
- **标签与装饰块**：`#` 标签在这里解析一次，作用于节点的标签变成节点属性，随块的区域累加，块的标签成为只标注、不改顺序的 `Block` 区域（`builder_tags.cpp`）。

**输出。** 产物是 `src/compile/include/camel/compile/gir/draft_graph_builder.h#DraftGraphBuilder` 上的草稿，编译期的图只住在它上面；编码时 `src/compile/src/gir/graph_encode.cpp` 一次编码出不可变的图（见 [图存储与提交](graph-store.cn.md)）。

**不变式**：

14. 建图器不推类型、不选重载、不查名字的含义，只按检查器与名字表的记录翻译。
15. 捕获端口的来源唯一，调用者按来源取值；交出的图合乎图模型，由 `encodeToRuntimeProgram` 一处编码。

## 8. 全程序分析

跨函数的性质（捕获的不动点、效应与资源）写成事实，用工作队列推进，不按轮重扫整个程序。函数的资源由函数体推出（原则 3.3），资源又是函数类型的一部分（原则 7.2），所以前端按调用图的强连通分量自下而上逐个推进各阶段。链接时求捕获的不动点；测量各函数体触碰的资源、求效应摘要的不动点，再做依赖摘要的检查与警告（被丢弃的效应、`do atomic`、引用的状态规则、句柄的范围）。判定归事实层（[事实](facts.cn.md)），不在建图的翻译里；分析的结果是函数类型里的资源分量与警告，不是建图的输入，建图的翻译不因效应而改变形状。

## 9. 位置映射与诊断

**位置的一套入口。** 位置只停在前端就只能覆盖解析与一部分语义诊断，所以位置系统是独立的 `src/kernel/include/camel/core/source/manager.h` 的 `SourceContext`，编译与运行共用：`SourceManager` 登记源文件（位置内部一律是字节偏移）；`SpanArena` 表达"源码里的哪一段"；`OriginTable` 的 `OriginRecord { primarySpan, parent, stage, … , inputs }` 表达"这个实体从哪段源码、哪个上游实体派生"；语义旁表按 `SemanticRole` 记名字、运算符、被调者这类语义锚点，不放进 AST 或 GCT 的主结构；`DebugMap` 存 `图 → origin`、`节点 → origin`、代码映像下的 `（图，范围）→ pc → origin` 与入口 `main` 写在哪里；fastvm 执行时把当前 pc 的 origin 写成当前运行时 origin（`setCurrentRuntimeOrigin`），诊断没有显式位置时回落到它。AST 构建器给每个节点建 span 与 origin，GCT 节点与图节点从上游节点派生，字节码的 `pc → origin` 由 fastvm 编译时按代码映像发布（`DebugMap::setPcOrigins`）：映像释放整组删，版本归还的区间删该范围的行，查询先定映像再查行（该映像在这一 pc 没有行就答没有，不落到旧映像的行）。

**主责任区间继承。** 源码到图有损（一个表达式拆成多个节点，语法糖改写成更底层的调用与控制流），实现不重建精确的逆映射：AST 节点有精确主区间，GCT 与 GIR 节点除非显式给了新 span，一律继承上游的；一个 AST 节点展开出的多个节点共享同一个区间，`resolveOrigin` 只返回主区间。

**一条诊断带什么。** `src/kernel/include/camel/core/error/diagnostics.h#Diagnostic` 有 32 位码（类型、严重度、编号）与 `name`；`message`、`suggestion`；`fixes`（`DiagFix`：只在一个码有恰好一种可机器执行的写法时附上，范围由编译器知道的位置给；写不出要写的文本时只在 `suggestion` 给文字，因为带范围与替换的猜测会被工具照做）；`range`、`related`（次要位置）、`notes`、`cause`（引起它的另一条完整诊断）；`stage`；`promoted`、`suppressed`（由警告策略置位）。JSON 由 `Diagnostic::toJson` 在一处产生，每个码同一个外壳，不允许某个码自加键；快照只记码与位置（`Diagnostics::dumpIdentity`），改消息措辞不移动快照。

**每条诊断唯一归属一层。** 语法错误归解析；名字的未解析、歧义、导入冲突归名字解析；类型、重载、泛型、捕获的错误归检查器；建图器只报自己的翻译特有的错误（模块值成环、导入的模块有错误、静态展开的失败）；资源与效应的检查归全程序分析。同一个问题在两层各查一遍的，定下归属后删掉另一层的；另一层遇到同一条只记录或把自己的位置挂成次要位置（捕获的做法）。

**一次编译报告多个错误**，但不报告只由前一个错误引起的后果（`--max-errors`，默认 `kDefaultMaxErrors`，各工具同一个数）：

- **语法与阶段**：每个独立的语法错误都报；有词法或语法错误的文件不再往下编译；GCT 有错误的模块不建图；每个阶段之内独立的错误都报。
- **语句回退**：`visitExecNode` 逐条建语句，一条失败就退回到这条语句之前的状态再建下一条，块整体失败；所以一条语句至多报它遇到的第一个错误，作为值使用的块失败只让外围语句失败。
- **中毒**：失败声明本该绑定的名字被记下（`poisonedNames_`、`failedBodies_`、`poisonedTypes_`，按作用域），之后对它的引用静默失败，只报独立的错误。
- **重复**：与已记录的某条的码、位置与文字都相同的错误不再记录（`Diagnostics::add`）。

**警告与目录。** `WarningPolicy`（`-W…` 选项）在诊断入库时应用：被关掉的不入库，被升为错误的标 `promoted`，码仍保留警告的严重度位；源文件里没有关掉警告的写法。每个诊断先在 `src/kernel/diagnostics/registry.tsv` 声明，`scripts/diagnostics-catalog.mjs` 由它生成枚举头文件、消息表与 `docs/diagnostics.md`，`--check`、`--verify-doc` 在构建与测试计划 `compile.diag_catalog` 里运行，手改的编号进不了构建。新诊断的编号一栏留空，由 `--write` 分配。两条分支各自取到同一个编号，合并后会撞；这时运行 `node scripts/diagnostics-renumber.mjs --write`，它只给本树新增的声明重新分配，已发布的编号不动，因为测试、文档与用户手里的版本都可能提到它。

**按位置问编译器。** 语言服务器的位置查询由两个来源合起来：对解析树（含有语法错误的文件恢复出的树）的语法索引，与建图器经 `SemanticRecorder` 报告的事实（以 AST 或 GCT 节点的 origin 为键；没有记录器时报告点只是一次空指针判断，报告不改变所建的东西）。对不上任何声明或引用的事实被丢掉，所以模型只会说得少，不会说错；编译器没说话处由作用域规则回答并标为非编译器所定（`RefFacts::resolved` 为假），重命名靠这个差别拒绝猜。

**不变式**：

16. 每个诊断码在 `registry.tsv` 声明，且在编译器里恰有一层报它；只由前一个错误引起的后果不再报。
17. 位置只经 `SourceContext`；任何节点的 origin 都能回到源码的主责任区间；诊断的 JSON 外壳对所有码相同。

## 10. 与相邻组件

- 前端交出的图的结构与提交：[图存储与提交](graph-store.cn.md)；效应与资源的判定：[事实](facts.cn.md)。
- 算子定义与类型规则：[算子定义](operators.cn.md)；模块、单位与缓存：[模块、单位与缓存](modules-units.cn.md)。
- 规则与遍声明被谁用：[遍与改写](passes-rewrite.cn.md)；`pc → origin` 的消费者：[NVM](nvm.cn.md)；语言服务器与命令行：[宿主与工具](host-tools.cn.md)。
- 设计依据：[原则](../design-principles.cn.md)。
