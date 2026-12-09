# 编译：从 AST 到 GCT 与 GIR

本篇写 AST 怎样变成程序的图：先降成图构造树（GCT），再由 GIR 建图器逐模块声明、建函数体与顶层值、链接，交出一张可冻结的图。读它的人是要改名字与类型的解析、重载选择、`var` 的降低、捕获、静态展开，或要新增一种语法结构的人。泛型的实例化见 `generics.cn.md`，名字的优先级见 `names.cn.md`，位置与诊断见 `diagnostics.cn.md`，前面的解析见 `parse.cn.md`。语言侧的规则见 `principles.cn.md` 的原则 2.1、3.5、10.1，以及设计组 `modules/` 的 `docs/design/release/modules/modules.cn.md` 与 `units.cn.md`。

## 1. 为什么分成 GCT 与 GIR 两步

编译只有一件事：把源码变成图（原则 8、9.1）。AST 离图很远：它保留书写的形态（链式管道、复合赋值、推导式、`&&`、`||`、格式化字符串），而图只有少数几种节点。分两步，让每一步只做一类决定：

- **GCT 管"这是什么"**：把书写形态降成三十种以内的节点，把类型表达式解析成 `Type`，把名字所属的模块与命名空间定下来。它不给表达式定类型，不选重载，不做任何依赖实参类型的事。
- **GIR 建图器管"建什么图"**：沿 GCT 逐节点给每个值定类型、选重载、实例化泛型、展开 `match type` 与 `static for`、把 `var` 降成 SSA、把顶层值的使用接成捕获，产出的节点直接写进图的草稿。

```
AST ─gct::Builder→ gct::Tree ─gir::Builder→ DraftGraphBuilder ─graph_encode→ GCGraph（冻结的图）
         每个模块一棵        整个程序一个建图器                    见 graph-model/
```

## 2. GCT

### 2.1 节点

GCT 的节点种类在 `src/compile/include/camel/compile/gct/types.h#NodeKind`：

| 类别 | 种类 |
|---|---|
| 声明与名字 | `DECL`（先于使用声明的函数或类型）、`FUNC`、`NREF`（把名字绑到孩子的值）、`DREF`（读一个名字）、`VARI`（`var`）、`EXPT`（导出名单）、`ANNO` |
| 值与类型 | `DATA`（常量）、`TYPE`、`CAST`、`TAPP`（显式类型实参，无运行时的值） |
| 调用与存取 | `LINK`（调用）、`WITH`（把 `with` 实参绑给被调者）、`ACCS`、`ASSIGN`（写；`AssignmentForm` 区分 `Plain`、`Compound`、`Rebuilt`）、`SPRD`（`..e`） |
| 控制 | `EXEC`（块）、`BRCH` 与 `CASE`（分支；`BranchKind` 区分 `if`/`match`、`??`、`!!`、`&&`、`||`、`x!`）、`EXIT`、`LOOP`、`EACH`、`COMPREHENSION` |
| 编译期展开 | `TMTCH` 与 `TCASE`（`match type`）、`SFOR`、`SLOOP`、`SACC`、`SCOMP` |

二元与一元运算降成对运算符的调用：`LINK` 以 `DREF __add__` 之类为被调者（运算符名字规则见 `names.cn.md`）。`&&`、`||` 不是运算符调用，是 `BranchKind::LogicalAnd/LogicalOr` 的分支（原则 4.2）。这些节点只记录写了什么，该怎样建图由 GIR 决定。

### 2.2 树与内存

一个模块的 GCT 由一个 `gct::Tree`（`gct/tree.h`）持有。节点只能由树的 `make*` 函数创建，读取一律经过 `gct::Node`（`gct/node.h`）的访问器，每个访问器在调试构建里断言节点种类。

- **节点**：32 字节，没有虚函数与析构：种类、种类专用的标志与小枚举、孩子数、`origin`、孩子指针数组与一个载荷字（常量、类型、名字、数字或导出名单之一）。
- **内存**：节点、孩子数组与导出名单从树的竞技场顺序分配（16 KiB 的块，按块大小对齐，块头记着所属的树，所以 `*parent << child` 不必传入树）；名字在树内驻留一次；`DATA` 节点指向树保存的 `shared_ptr` 常量。树销毁时整块释放。
- **不变量**：一个节点至多是一个节点的孩子（`<<` 断言），同一子树要用两处时用 `Tree::clone`；孩子只追加；孩子数组增长会搬动，所以不能持有 `begin()` 跨过追加，孩子节点本身不动。
- **旁表**：不属于每个节点的编译器事实放在树的旁表里而不放进节点：`#` 标签用法（`addTagUses`）、`atomic` 的锁列表、各块的 `using namespace`（`usingsOf`）、带头的块所读的模块。
- **生命周期**：树与模块同寿。泛型函数在每次实例化时从它的树重新降低，也在导入它的模块里，所以被导入模块的树必须活到使用者之后；模块由上下文持有到上下文结束。

### 2.3 构建器

`gct::Builder`（`src/compile/src/gct/builder.h`）把一个模块的 AST 建成树。它做的事：

- **类型名解析**：`lookupType`（`builder_type.cpp`）按唯一的层次表（`src/compile/src/name_layers.h`）解析写下的类型名，细则在 `names.cn.md`。类型表达式在这里变成 `Type`，类型函数的应用在这里求值（`visitSpecType`），函数头的类型参数在这里声明进类型作用域（`visitFuncType`）。
- **声明先于函数体**：先声明本模块的类型（导出的类型立即导出），再把被导入的 Camel 模块编译到 `CompileStage::Declared`（`compileImportedModules`），之后才降低其余部分。互相导入的类型成环报 `ModuleTypeCycle`，列出整条环（原则 10.1）。
- **脱糖**：格式化字符串降成 `format` 调用；推导式降成 `COMPREHENSION`；`a ?? b`、`a !! b`、`x!`、`&&`、`||` 降成 `BRCH`；复合赋值与路径写入降成带 `AssignmentForm` 的 `ASSIGN`；写在带类型变量的类型上的字面量转换留作 `CAST`，实例化时再算。
- **常量**：字面量按写下的值保存，类型到 GIR 才定（原则 5.1）；能在 GCT 阶段就确定的字面量转换在此完成，失败报语义错误。
- **作废语法的拒绝**与**重复诊断的归属**见 `diagnostics.cn.md`。

## 3. 模块的装载阶段

一个用 Camel 写的模块是内核里的 `UserDefinedModule`，它的装载是一台按阶段推进的状态机（`src/kernel/core/module/userdef.cpp#UserDefinedModule::compile`，阶段 `CompileStage { None, AST, GCT, Declared, Done }`）。内核不读源码也不编译：每一步都经内核定义的装载接口（`camel/core/module/source_loader.h`）交给编译器注册的实现（`src/compile/src/module_source.cpp#SourceModuleFrontEnd`），模块只持有一个不透明的前端状态句柄。

| 阶段 | 做什么 | 实现 |
|---|---|---|
| `AST` | 读文本、解析、建 AST | `readSource` → `CamelParser::parse` |
| `GCT` | 建 GCT | `buildConstructionTree` → `gct::Builder::build` |
| `Declared` | 声明：建没有函数体的函数图，登记泛型模板、顶层值与类型，填导出表 | `declare` → `gir::Builder::declareModule` |
| `Done` | 建图并链接 | `buildProgram`（入口模块）→ `gir::Builder::buildProgram` |

只有入口模块驱动最后一步：别的模块停在 `Declared`，由入口模块的 `buildProgram` 连同整个导入闭包一次建出。一个模块在编译自己的过程中被它导入的模块反过来导入时，拿到它到那一刻为止声明的东西（`compiling_`），函数体都在任何一个函数体被建之前就位（原则 10.1 允许互相导入）。库（算子定义库）与用 Camel 写的遍另开自己的建图器，走 `buildLibrary` 与 `buildLibraryEntry`，不带 `main` 的调用。

## 4. GIR 建图器

`gir::Builder`（`src/compile/src/gir/builder.h`）为一个程序建图：全部模块的函数各是自己的图，所有模块的顶层值是同一张根图 `__root__` 上的节点，根图的出口是对入口模块 `main` 的调用（原则 10.1）。它按模块拆成许多源文件，职责如下：

| 文件 | 管什么 |
|---|---|
| `program.cpp` | 程序一侧：声明、按需建、链接三步的驱动 |
| `builder.cpp` | `visit` 分派、`visitExecNode`、`visitFuncNode`、`visitDeclNode` |
| `builder_expr.cpp`、`builder_literal*.cpp` | 名字的读取、常量与转换；字面量取类型的上下文 |
| `builder_call.cpp`、`builder_calls.cpp`、`builder_operators.cpp` | 调用、实参、部分应用、重载选择 |
| `builder_control.cpp`、`builder_when.cpp` | 分支、`match`、循环、`each`；`when` 条件 |
| `builder_generics.cpp`、`builder_static.cpp`、`builder_rest.cpp` | 泛型实例化；`match type`、`static for`、`static loop`；`..ts` 的展开 |
| `builder_variables.cpp`、`builder_ssa.cpp`、`ssa_env.cpp`、`builder_operator_writes.cpp` | `var`、SSA、写 |
| `captures.cpp` | 捕获端口与绑定 |
| `builder_resources.cpp`、`builder_atomic.cpp`、`builder_diagnostics.cpp` | 函数体触碰的资源的测量与检查；`atomic` 块；效应相关的诊断 |
| `builder_tags.cpp`、`builder_decorators.cpp`、`builder_handles.cpp` | `#` 标签的解析；装饰块；`view`/`edit` 块里句柄的使用范围 |
| `graph_encode.cpp` | 草稿编码成冻结的图 |

### 4.1 三步：声明、建图、链接

1. **声明**（`Builder::declareModule`）：模块的 GCT 一建好就声明。把根下的 `DECL` 节点逐个建成没有函数体的函数图，登记泛型函数为模板（`GenericTemplate`，见 `generics.cn.md`）、顶层值与类型，填导出表；没有函数体的声明按名字合成算子组导出。这一步不看别的模块的任何东西，所以模块可以互相导入。
2. **建图**（`buildProgram`、`buildModuleBody`）：按导入的次序逐个模块，每个顶层声明按书写次序；但函数体与顶层值在第一次被用到时才建，谁先用到谁建（`ensureFunctionBuilt`、`buildTopLevelValue`，跨模块也一样），所以顶层与书写顺序无关，函数的返回类型与捕获在使用处已知。一个正在建的值又被用到是 `ModuleValueCycle`，诊断列出整条链（原则 10.1）。导入的模块有错误时，导入它的模块不建，只在 `import` 处报 `ImportedModuleHasErrors`。
3. **链接**：按函数图的端口次序给直接调用接上还欠的捕获（`linkCaptureSites`，求最小不动点），建对 `main` 的调用，测量各函数体触碰的资源并求效应摘要的不动点（`measureInferredResources`、`settleEffectfulGraphs`），然后逐模块做依赖这些摘要的检查与警告（被丢弃的效应、未接收的可失败值、`atomic` 块、`Ref` 的内容规则、句柄的范围）。

建图器在模块之间切换时，把"当前在哪里"（所在模块的树、诊断、作用域、当前图、类型绑定、命名空间路径、`using` 的栈、`sync` 状态）整个保存再恢复（`program.cpp#UnitContext`）。每个模块在建图器里是一个 `ModuleUnit`：它的树、诊断、顶层作用域与导出的值。

### 4.2 作用域与名字

建图器按名字取值，作用域有四张：`nodeScope_`（名字到节点）、`graphScope_`（名字到函数图的重载集）、`templateScope_`（名字到泛型模板）、`decoratedScope_`（被装饰的函数）。块与函数各开一层。名字解析的优先级是 `names.cn.md` 的一条规则；同层里同名的函数是一个重载集，签名相同是错误。

### 4.3 捕获：按值绑定

函数用到外层图的值，经捕获端口取得（`captures.cpp`）。端口记着它代表的节点，也就是它的"来源"；模块顶层的值是根图的节点，所以每个模块的每个函数都能捕获它。直接调用处与函数值处，调用者都按同一个来源取它自己看到的值（`captureInto`），不在调用处按名字重找，所以同名的局部量或导入方自己的同名值不会顶替它。捕获沿调用链向上传：调用者没有这个值时自己多出一个端口，一直到计算这个值的图，顶层值就到根图。

### 4.4 类型与字面量

建图器给每个节点建出时就定类型，并在期望类型存在的位置把它往下传（`expectedValueType_`，`visitInPosition`）。字面量保留写下的精确值直到上下文定出类型（原则 5.1）：只含字面量的表达式（`1 + 2`、`2 ^ 10`）精确折叠，没有中间溢出，也不在目标类型确定之前取整；字面量操作数取另一个操作数的类型。与 GCT 并行的编译期求值（类型函数、`when`、静态循环界）在这里一并发生，规则与执行器一致，不一致按缺陷处理（编译器是黑盒，见 `docs/design/release/types/README.cn.md` 与原则 9.1）。

### 4.5 `var` 与 SSA

`var` 在图里没有单元：每次写是一个新值，名字重新绑定到它（原则 3.5）。`SsaEnv`（`ssa_env.h`）记录这件事：信息的单位是**声明**，不是名字，同名的两个 `var` 是两条事实；一个声明现在的值就是它所在区域给这个名字的绑定，`rebind` 是写动它的唯一地方，没有第二张表要保持同步。分支的臂记下各自写了什么，臂结束时把被移动的绑定还原，再按写入合流；循环头把声明作为端口携带，体内的写是下一轮的状态（`ArmWrites`、`Entry::port`）。

### 4.6 编译期展开

依赖类型结构的构造在建图时展开，图里不留下它们：`match type` 只建被形状选中的那一个分支，函数体是当前图里的直线代码（`builder_static.cpp#visitTypeMatchNode`）；`static for` 与 `static loop` 按字段展开；带 `..ts` 的函数没有运行时的元数，不给它图，每次直接调用把函数体展开进调用者的图（`builder_rest.cpp#inlineRestCall`）。含它们的实例因此自动内联进调用者（原则 5.5）。

### 4.7 标签与装饰块

`#` 标签在这里解析一次：它指哪个标签、能不能写在这里、实参算出什么值、事实记到哪里（`builder_tags.cpp`）。作用于节点的标签变成节点属性，随块的区域累加，内层同名带参数的标签胜出；块的标签成为一个 `Block` 区域，只做标注，不改变顺序（`visitExecNode`）。

### 4.8 输出

建图器的产物是 `DraftGraphBuilder`（`gir/draft_graph_builder.h`）上的草稿：编译期的 GIR 完全住在建图器与草稿上，没有第二套图层。冻结时 `graph_encode.cpp` 从草稿一次编码出不可变的图：收集可达的图，取每个草稿的活节点与它们构成的载荷形状，预先分配全部图内存使自引用与环有稳定地址，把编译期的静态函数换成运行时的函数值，再一遍写出。图的存储与编码细节见 `graph-model/`；本模块只保证交出的图合乎图模型。

## 5. 与相邻模块的接口

- **向前**：从 `parse` 只拿 AST（`CamelParser::ast()`）与诊断；不读 CST。
- **向下**：用 `core` 的类型、算子表、模块与导出表（`ProgramExports`）、`SourceContext`；写 `graph` 的草稿；不引用执行器与遍。
- **向上**：交出冻结的图与各模块的导出；遍只看图，不读语法树、不调解析或编译（`docs/design/architecture/abstractions.cn.md` 第 9 节"遍只能看图"）。
- **向工具**：`SemanticRecorder`（`camel/compile/semantic_recorder.h`）是可选的观察口：上下文挂着一个时，GCT 与 GIR 建图器把"一个类型表达式代表什么类型""一个名字绑了什么类型""一个名字引用解析到什么""一次调用选了哪个重载或实例""一个函数体建了一次"报给它，每条事实以语法节点的 origin 为键。没有记录器时每个报告点只是一次空指针判断，报告不改变所建的东西。语言服务器经它得到按位置的语义模型（`src/compile/semantic/`）。

## 6. 不变量

- 建出的图里只有具体类型；图里没有名字查找、没有未实例化的泛型、没有 `var` 的单元。
- 一个函数体与一个顶层值各只建一次，建图次序不影响结果。
- 一条语句出错，建图器退回到这条语句之前的状态，继续建后面的语句，块整体失败（见 `diagnostics.cn.md`）。
- 一个模块的 GCT 与它的模块同寿；任何从 GCT 重新降低的路径（泛型实例）都从同一棵树出发。
