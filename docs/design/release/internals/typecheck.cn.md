# 类型检查：前端检查器

本篇写前端的类型检查阶段：它读什么、写什么、重载怎样选、泛型实例怎样由它发起并按唯一的键存放、闭包的捕获怎样在这里检查，以及它与 GIR 建图器、GCT 的接口。读它的人是要改类型的推断、重载选择、实例的键、捕获的规则，或要让建图器少做一件决定的人。目标架构里前端分五个阶段（`docs/design/architecture/abstractions.cn.md` 第 8 节）：解析、名字解析、类型检查、建图、全程序分析；本篇是第三个阶段。语言侧的规则见 `principles.cn.md` 的原则 3.5、4.4、5.1、5.5、5.7、5.9、5.11 与设计组 `docs/design/release/types/generics.cn.md`、`docs/design/release/types/functions.cn.md`。

## 1. 为什么单独一个阶段

检查器把"这个表达式是什么类型、这次使用选中了哪个声明、这次调用要哪个实例"这几个决定收到一处，先于建图做完，结果写在语法树旁边的记录里；建图只按记录机械地翻译，不推类型、不选重载、不查名字。函数的类型也在这里一次定下，建图器不必带着"开放类型"边建边改。这样分阶段有三个好处：

- **一件事只在一处决定**：重载选择只有一个解析器，实例的键只有一份实现，名字的含义只问名字表；
- **一条诊断只在一个阶段报**：类型错误归检查器，建图器只报它自己的内部错误；
- **检查器不碰图**：它只读 GCT 的形状、写下的类型和名字表，不建图、不问建图器要答案，所以它可以在没有图的时候被单独测、单独比对。

本篇写检查器应当承担的一整份，以及它与建图器、GCT 怎样接。

## 2. 位置、输入与输出

```
GCT 树 ─名字阶段→ 名字表 ─TypeChecker::check→ 同一棵树 + 旁表（TypedTree）─→ gir::Builder
```

一个 `TypeChecker`（`src/compile/include/camel/compile/typecheck/type_checker.h#TypeChecker`）对应一个模块的一棵 GCT。它在 `src/compile/src/module_source.cpp#SourceModuleFrontEnd::buildConstructionTree` 里被造出并运行：GCT 建好、没有诊断错误、模块的名字阶段（`gir::Builder::declareNames`）已把它的声明与导出集读进程序的名字表之后，建图器声明这个模块之前。构造时给它：树、诊断、模块、程序的名字表，以及两个可选的程序级对象（候选来源 `OverloadCandidateSource` 与泛型状态 `GenericsState`）。检查器在模块的前端状态里与树同寿，因为建图器之后还会向它要泛型实例的函数体副本。

**输出是旁表，不是新树。** 记录在 `src/compile/include/camel/compile/gct/typed_tree.h#TypedTree`，以节点在树里的编号（`Tree::idOf`）为键。一个节点保持 32 字节，记录不会夹在节点与图之间。一条记录（`TypedNode`）有：

| 字段 | 含义 |
|---|---|
| `type` | 这个表达式的值的类型 |
| `expected` | 它所在的位置期望的类型（来自转换的目标类型、声明的标注、函数体的声明返回类型、分支的臂、条件、`case` 的守卫等位置）；位置不期望什么时为空 |
| `selected`（`SelectedDecl`） | 这次使用选中的声明：普通函数、泛型模板、算子规则或规则；带算子规则的身份与解出的签名（`ResolvedOperator`）、原生实现的 URI。选的是源码声明，从不是图或图节点 |
| `binding` | 名字的使用解析到的局部声明（`let`、`var`、形参、`match` 绑定、循环状态名、循环元素名）、能否被普通写入写穿、是否在内层函数体里被捕获 |
| `loop`、`each`、`unpack`、`narrowing` | 循环的各个状态与每轮元素的类型、`each` 与推导式每轮的元素与是否按流交付、解构的目标与各槽的类型、空值检验的收窄（每个臂里名字的载荷类型与重开的主语） |
| `pending` | 只有泛型候选的记录可以在等实例；其余表达式要么记录完整，要么没有记录 |

没有记录的节点就是检查器没有对它下结论的节点；"没有记录"与"记录了错误的结论"是两回事，前者留给建图器自己的读法，后者是缺陷。`Tree::clone` 不复制记录：副本是另一个上下文里的另一个节点（泛型实例、静态展开、降低出来的形式），它的类型是那个上下文的；只有同一个上下文里同一个表达式的语法副本才用 `TypedTree::adopt` 拿到原记录。

**私有的覆盖层。** 按需检查的函数体（为得到一个没写返回类型的函数的返回类型而走一遍它的体、`when` 条件、静态展开的体）把记录写进检查器私有的覆盖层，不写进树的旁表，所以树里的记录只由正常的一遍与实例副本写。泛型实例副本的记录就在声明所在的树里、副本节点的编号上；副本里静态展开形式的节点记在覆盖层里。读的人通过实例表的访问器（`typecheck/generics.h#instanceTyped`）取，不自己判断在哪。

## 3. 名字：只问名字表

检查器不决定一个写下的名字指什么。名字阶段（`names.cn.md` 第 2、3 节）已把每个模块顶层的声明、导出集与导入各行读成程序的名字表（`src/compile/src/name_table.h#NameTable`），检查器按同一条优先级（`src/compile/src/name_layers.h#nameRows`）逐行问它：局部的由检查器自己的作用域答（它记着当前位置绑定了哪些名字、各是什么类型），模块自己的、带头块的头、按名字导入的、`using namespace`、每个导入、不请自来的导入、前奏各行问名字表（`NameTable::importedRow`、`NameTable::headAnswer`、`ModuleNames`）。一个名字的第一个持有它的行，就是使用点候选的来源（`RowView`）。检查器的作用域只镜像"这个位置绑定了什么"，一个类型它说不出的名字也在作用域里留一个空类型的条目，使查找停在这里，而不是落到另一行去。

## 4. 重载解析

### 4.1 一个解析器

所有使用点——普通调用 `f(a)`、运算符（含下标读与复合写）、把名字当值读（函数值、算子组、谓词）、显式类型实参 `f::<T>(a)`、`when` 条件或 `match type` 守卫里的谓词调用——都经 `src/compile/src/typecheck/overload_resolver.h#resolveOverload`。它的输入是 `UseSite`（`overload.h`）：使用点的种类、写下的名字、第一个持有该名字的行、`with` 实参与普通实参（每个带类型、是否字面量、有没有名字、是否左侧留空的部分应用位）、位置期望的类型。输出是 `Resolution`：按收集次序列出的候选，和一个结论（`Status`）：

- `Selected`：恰有一个候选适用，记 `selected`；
- `Ambiguous`：不止一个适用，记下适用的候选；
- `NoMatch`：没有候选适用；
- `UnmetCondition`：候选按类型都适用，但每个的 `when` 都不成立；
- `Undecided`：有候选需要检查器此刻判不了的东西（编译期的值、尚无记录的实参类型），有任何一个未决的候选，这个使用点就什么也不选。

两个候选对同一次调用都适用就是歧义，不按书写次序取舍、不设优先级（原则 4.4 的 `when` 一条）。候选只按签名与 `when` 判断；选定之后函数体编不过是这个调用的错误，不是换下一个候选的理由。

### 4.2 候选

候选（`Candidate`）是声明级的：它指一个源码声明（函数、泛型模板、原生声明、算子组或组里的一条规则），带写下的签名、`when`、参数默认值、所在模块与来自哪一层；不是图。来源有三处：名字表的行里写成声明的（`ModuleNames::functions`、`generics`、`operators` 等）、使用点所在块里没有进名字表的局部函数、以及行里没有写成声明的——本模块自己的原生实体、导入带来的实体、内建层与前奏的函数与规则，这些由 `OverloadCandidateSource` 回答（`candidate_source.h`）。泛型函数的候选读自声明模板（`src/compile/include/camel/compile/template.h#Template`，名字阶段造的、按函数节点存在 `TemplateStore` 里）：`typecheck/declaration_candidates.h#DeclarationCandidates` 按名字表把每个模板与它的声明配对，所以从行里读到的候选与从实体载荷里读到的是同一个。其余候选由建图器一侧的适配器 `src/compile/src/gir/overload_candidates.h#OverloadCandidates` 补，适配器读图只为说出"这个图是从哪个声明做的"，从不让检查器去建图。

候选收集不去重也不预先按层遮蔽：每一层的候选都进来，由"适用"这一关决定，所以前面一层里一个不适用的候选不会遮住后面一层里适用的那个。运算符的候选来自各层（原则 10.2 的 `EveryImport` 一步），对命名类型的值做运算时还包括该类型声明模块导出的重载（原则 5.7）。

### 4.3 先绑定，再适配

绑定在整个候选集上做一次（`overload_binding.h#planBinding`）：具名实参选定位置、默认值能补哪些位置、剩余参数把多出的实参收成一包；每个候选再按自己的声明补它的默认值（`completeForCandidate`）。放不下的名字、次序或空缺不报诊断，记为未决。这样名字不会被每个候选各决定一遍。

适配分三段，前一段一旦选中、歧义或未决就不再往后：

1. **第 0 段**：按实参写下的类型精确适配，条件在这里判。
2. **第 1 段**：实参进入形参的位置（`src/compile/include/camel/compile/gct/argument_entering.h#enteringArgumentType`，字面量取形参的类型、组合字面量进入形参的形状、区间进入它的库声明的数组、数组进入流的位置）；原则 5.1 的"先精确，再让字面量取类型"就是这两段的先后。
3. **第 2 段**：流的入口（只有调用的数组实参走这一段）。

运算符另有两步：二元运算的两个字面量实参先按"字面量取另一个操作数的类型"调整一次（`adaptOperatorOperands`），失败时带着另一个操作数的类型再整个解析一遍；`!=` 记作取反的 `==`（`ResolvedOperator::negated`），选中的是相等运算符。"进入"的规则放在 `compile/gct/` 下的共用头里（`argument_entering.h`、`literal_entering.h`、`stream_read.h`、`value_type_functions.h`）：检查器与建图器读同一份规则，不各写一遍。

### 4.4 条件、常量与类型的问法

`when` 与 `match type` 守卫由三个小接口回答，每个返回"成立/不成立/不知道"，"不知道"让候选未决而不是猜：

- `condition_oracle.h#ConditionOracle`：已知常量、调用已固定的 `constas` 值、选中的内建逻辑运算符身份（读 `ResolvedOperator`，不读写下的运算符名）能判的条件；谓词调用、比较、需要折叠一次调用的条件都不知道；
- `const_oracle.h#ConstOracle`：声明要一个编译期值（`constas`）时，表达式代表的值，目前只读字面量；
- `type_oracle.h#TypeOracle`：`typeof e` 的类型（取检查器为操作数记的类型）与可以纯类型层求值的类型函数应用（`evaluateTypeLayer`）。

## 5. 泛型实例化：由检查器发起

泛型函数在调用给出类型之前一概不检查（原则 5.5）；给出类型之后，函数体按类型绑定检查一份。这件事在目标架构里归类型检查阶段，实例放在散列表里（`abstractions.cn.md` 第 8 节）。

### 5.1 触发

一个使用点选中泛型候选、实例的绑定与 `constas` 值都已固定、实例的函数类型全部具体时（`TypeChecker::Impl::requestInstanceAtUse`），检查器向实例表要这个实例：

1. 由选中的候选取声明模板，由解析器的整套拟合取类型绑定与 `constas` 的值（实例的绑定来自解析器，检查器不另拟合）；只出现在返回类型里的类型参数由位置期望的类型代入；
2. 用 `instantiateFunctionType` 造出具体的函数类型；
3. 用 `instanceKeyOf` 造键（第 6 节）；
4. 实例表里这个键已有检查过的副本就复用，否则 `TypeChecker::instanceFunction` 把模板的函数节点克隆一份，在这些绑定下走一遍函数体，副本节点的记录写在副本节点的编号上；
5. 剩余参数或 `with` 剩余的声明在调用处展开进调用者，没有副本：`TypeChecker::checkRestCall` 在调用处的类型下走一遍原函数体，只为检查捕获，它的其余记录留在私有覆盖层。

检查器发起实例要同时满足：实例所需的 `constas` 都是字面量、绑定里没有资源变量、选中的候选有声明模板、这个键没有失败或正在检查、遍历没有越过 5.3 的兜底；剩余参数的展开另要求调用不是管道形式、不在 `when` 里、不是第 1 或第 2 段进入的调用。不满足的使用点不发起实例，由建图器在建图时自己要同一个键的实例；两边用同一个键与同一张实例表，所以不会造出两份。

### 5.2 实例表与副本

`typecheck/generics.h#InstanceTable` 是整个程序一张的散列表，键是实例的规范文本，值是 `InstanceRecord`：声明模板、键、绑定、具体的函数类型、检查过的副本的根与它在声明树里的节点编号范围、状态（待检、检查中、已检、失败）。同一个键的副本只造一次，再要就返回已有的；失败的键记下，再要直接失败，不重复诊断。表由 `GenericsState`（一并持有程序的模板存放与捕获覆盖表）持有，由程序的建图器造出、检查器与建图器共用。

副本的所有节点是一段连续的编号（克隆从根往下做），所以"这个节点是不是某个实例的副本"一次区间比较就能答（`InstanceRecord::covers`）；建图器建一个实例时用 `InstanceScope` 声明"我现在读的是这个实例"，它读副本节点的记录就经 `currentInstanceRecordOf` 到这个实例的记录。

### 5.3 边界

检查器发起的实例遍历有自己的兜底，与建图器的限制同值：同一个键已在这条线程的遍历里打开则不再进入；同一个模板打开的实例至多 8 个；遍历至多 128 层（`typecheck/instantiation.h#canWalkInstance`、`InstanceWalkScope`）。越过兜底的请求不是错误，只是留给建图器，由它报原则 5.11 的诊断（`GenericTypeArgumentGrows`、`GenericInstantiationTooDeep`）。`InstanceRequestScope` 标出一次请求是检查器发的还是建图器发的，两边的统计据此分开。

## 6. 实例的键：`instanceKeyOf`

实例的内容只由模板、类型实参与常量实参决定，与谁请求无关（`types/generics.cn.md` 第 3.2 节），所以键只有一份实现：`src/compile/src/typecheck/instantiation.h#instanceKeyOf`。检查器问实例时用它，建图器造实例的图、写程序的实例清单（`src/compile/src/gir/program.cpp` 里的 manifest 行，经 `encodeInstanceKey`）时用同一个函数，检查器的表与建图器的表因此对同一个实例有同一个键。键的字段，按次序，每个字段带长度前缀拼成文本（`generics.h#encodeInstanceKey`）：

- 声明模块的身份（`Context::moduleIdentity`，不是模块名）；
- 模板在模块里的限定名；
- 声明的函数签名的文本；
- 重载序号（同名同签名的模板按声明次序）；
- 类型实参：实例自己的绑定的文本，不含按值依赖的隐藏绑定（`$value:`、`$valuekey:` 前缀）；局部泛型函数的键另含它所在的外层实例的绑定，使外层 `f<int>` 与 `f<float>` 里同名同签名的局部模板不撞键；
- 常量实参：模板里 `constas` 参数的值，按声明次序，字符串带引号（`constasTextOf`，实例名显示为 `f<"w">`）；
- 末尾的种类标记 `instance`。

`instanceKeyOf` 同时返回键的文本与各实参的文本（`InstanceKey`），清单行与键从同一处拼出，二者不会分家。不进键的：声明里未定的 extent、命名维度、`with` 实参的值（原则 5.4、5.11）。

## 7. 捕获分析

闭包捕获的是值，不能给外面的名字赋值（原则 3.5）；流不能被函数体捕获去多次读（原则 5.4）。这两条在检查器里查（`typecheck/capture_analysis.h#CaptureAnalysis`）：

- **谁在哪层**：函数体的栈（`pushFunction`、`popFunction`）；每个声明（绑定、形参、循环名、`case` 名）声明时记下所属的函数体、是否可写、类型与值的来源（`declare`），`var` 的普通写把当前值的来源移到写入的值上（`updateValue`），内层函数体里的写不动它。
- **一次使用是不是捕获**（`isCaptured`）：使用点在声明所在函数体之内更深的函数体里，且声明在当前函数体的栈上。使用的记录因此带 `captured`。
- **捕获的值是流或"一读即用尽"的函数**（`src/compile/include/camel/compile/gct/stream_read.h#streamReadOnce`）：每一层捕获报一次 `StreamCaptured`（`recordUse`）。空值检验收窄之后，名字的当前值是收窄后的那个视图，类型与来源取视图的。
- **闭包写捕获来的可写名字**：报 `ClosureAssignsCapturedName`（`noteWrite`，写的形式分 `Direct`、`Compound`、`Path`、`VarArg`）；顶层的值、装饰块里直接的写、已按流捕获报过的名字不在此列。
- **报告点与建图器的位置**：捕获在检查器里报在形参声明或闭包的写处；建图器接捕获端口时到的是被捕获的值或那次写，位置可能不同。`typecheck/capture_coverage.h#CaptureCoverage` 记着检查器已报的每一条（诊断容器与序号），建图器遇到同一条捕获只把自己的位置挂成次要位置，不再报一条。参数的来源取与建图器相同的读法（`capture_origin.h#parameterOrigins`），调用表达式的来源取整个调用的区间（`callExpressionOrigin`）。
- **实例体与展开体**：泛型实例体由检查器走的那一遍就是它的正常一遍；`CaptureAnalysis::Isolation` 让实例体成为自己的词法根，调用它的函数不会站在它下面当外层函数。建图器自己请求的实例，捕获的报告留在私有诊断里、不进用户的诊断，因为同一个体在检查器那一遍已经报过。剩余参数与 `with` 剩余的体在调用处按调用处的类型走一遍，只收捕获。

## 8. 其他记录

- **函数的返回类型**：写了具体返回类型的直接用；没写的，由函数体的记录推出（`exitTypeOfFunction`，每个函数的事实 `FunctionFacts` 为未检、检查中、已检或失败；检查中再被问到是递归，不下结论）。函数体按需走，进私有覆盖层，不改树里的记录。故障块 `try` 的出口是"失败可能"的包装（`tryBlockExitType`）。
- **循环**：状态的类型取声明的（写了的）或位置期望的（空数组状态取位置数组的元素类型），序列的元素类型由 `typecheck/loop_types.h` 回答（数组的元素、字符串的码点、流的元素、区间的整数位置；区间按类型的形状认，不按写法）；静态循环的每一轮类型按操作数的类型记。
- **解构与收窄**：解构的槽数与目标、各槽的类型，槽数不符报 `TupleUnpackingCountMismatch`；空值检验记每个臂里名字的载荷类型与之后的收窄，检查器只记录，不报"已知非空"。
- **`typeof` 与类型函数**：占位的类型变量（`gct/types.h#kTypeOfPlaceholderPrefix`）在这里由操作数的记录换成具体类型。

## 9. 与相邻模块的接口

- **向 GCT**：读树的形状、写下的类型、旁表（参数默认值、`when`、`using`、字面量元素）；写 `Tree::typed()`；`Tree::setTypedBodySource` 把检查器登记为这棵树的"检查过的函数体副本"的来源（`gct::TypedBodySource`），建图器经树取它，不直接依赖检查器类。
- **向名字阶段**：只问名字表与名字解析的记录（`names.cn.md`）。
- **向建图器**：建图器读记录里的 `type` 与 `expected`（`src/compile/src/gir/builder_literal.cpp#typedTypeOf`、`typedExpectedOf`，位置的期望类型优先取记录）与泛型实例的副本（`src/compile/src/gir/builder_generics.cpp#typedInstanceFunction`，向 `TypedBodySource::instanceFunction` 要，要不到就用模板自己的节点）；建图器给检查器两样东西：候选的适配器 `OverloadCandidates`，与程序的 `GenericsState`；两边共用 `instanceKeyOf` 与 `gct/` 下的共用规则头。
- **向诊断**：检查器自己报三种（`TupleUnpackingCountMismatch`、`StreamCaptured`、`ClosureAssignsCapturedName`），其余结论只记录；它的诊断写进模块自己的诊断容器；走泛型实例体时，捕获的报告写进声明模块的容器，体里其余的诊断留在私有的容器里（`diagnostics.cn.md`）。
- **向全程序分析**：检查器不测效应；函数类型里的资源分量由建图器的量测与效应分析定（`compile.cn.md` 第 4.1 节），检查器不改函数类型。

## 10. 不变量

- 检查器不建图、不调建图器；它读的名字含义全部来自名字表。
- 记录只由检查器写；一个节点的记录只描述它所在的那个上下文；树里的记录只来自正常的一遍与实例副本，按需检查的体写覆盖层。
- 同一个实例键只有一份检查过的副本；键由 `instanceKeyOf` 唯一产生。
- 一个使用点只有在恰有一个候选适用、没有任何未决的候选时才记 `selected`。
- 检查器没有结论的节点没有记录；它不用占位或猜的类型填记录。
- 一条捕获只报一次。
