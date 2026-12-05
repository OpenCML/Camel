# types/ 审计（给决策者，不进仓库）

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `9dd1bb473f`）。行号是该检出的行号。路径相对 `src/`，另注明的除外。

## 一、与实现的差距（实现欠账）

### 泛型与实例

1. **泛型函数值、泛型函数类型都没有实现**（generics 第 5 节，原则 5.5 后半）。解析器的函数类型 `funcType : angledParams? parentParams '=>' typeExpr resourceClause?`（`parse/src/syntax/parser_type.cpp:399-416`）不收类型参数，也不收 `when`，`<…>` 只读作 `with` 参数表；`type Pass = <F>(f: F) => F! when …` 写不出。位置定不下类型变量时一律报 `GenericFunctionAsValue`（`compile/src/gir/builder_generics.cpp:430-436`，消息 `kernel/core/error/diagnostics/messages/semantic.cpp:297-301`）。调用方特化、接收函数对模板隐式泛型、逐字相同实例的合并都没有。
2. **实例查找是线性扫描**：`for (const GenericInstance &instance : tmpl->instances)` 逐个比 `sameBindings`/`sameConstas`（`compile/src/gir/builder_generics.cpp:2533-2598`）；目标是散列表（原则 10.3，架构 abstractions 第 8 节）。
3. **装载时按键合并、同键内容一致性检查没有**：实例已按请求单位记账（`builder_generics.cpp:2802-2814`，`rootSubGraphOwners_`），但全程序仍在一个进程里建，"同键只留一份"靠进程内的同一张模板实例表，而不是装载时的合并；模块缓存未落地（`docs/design/module-cache/README.cn.md:18`）。归 `modules/` 施工，本组只定键。
4. **按计数截断**：`kMaxOpenInstancesOfOne = 8` 对一个函数同时打开的实例按个数截断（`compile/src/gir/builder.h:1537`，`builder_generics.cpp:2657-2672`），与原则 5.11"不设按计数截断的上限"不符。增长检测本身已实现（`GenericTypeArgumentGrows`，`builder_generics.cpp:2632-2655`）。
5. **上限不可调**：`kMaxInstantiationDepth = 128`（`builder.h:1538`）、`kMaxStaticMatchDepth = 256`（`builder.h:3379`）是编译期常量；原则 5.5 要可调。
6. **"导出的非泛型函数必须写返回类型"没有诊断**：GCT 只对无体声明查返回类型（`NativeDeclarationIncomplete`，`compile/src/gct/builder_func.cpp:216-221`），`SemanticDiag` 里没有对应条目（`kernel/include/camel/core/error/diagnostics/messages/semantic.h`）。
7. **按函数体能否编过来挑候选**：一个位置从几个泛型候选里挑时，候选的函数体在这组类型上编不过就被当作"不是这个位置要的"，换下一个（`builder.h:1768-1789` 的 `SpeculativeInstantiation` 注释）。这是按函数体的 SFINAE；本稿 generics 第 6 节写成"候选只按签名与 `when` 判断"（据原则 4.4、5.5 推出），与实现不同，请确认。
8. **声明处的 `when` 重叠检查**：同签名的两个泛型声明在声明处按枚举类型判条件是否互斥，重叠即报 `WhenDeclarationOverlap`（`compile/src/gir/builder.cpp:469-510`，另一处 `:596`）。原则 4.4 写的是调用处报歧义、"调用处的判断是权威的"；声明处的检查是额外的、而且靠枚举登记类型，覆盖不全。见第三部分第 6 条。

### 按结构展开

9. **`static error "…"` 没有实现**：解析器、GCT、GIR 里都找不到。
10. **含 `match type`/`static for` 的实例自动内联：没找到实现**。只有 rest 函数按每次调用展开进调用者（`compile/src/gir/builder_call.cpp:1532`，`builder.h:1900-1904` `inlineRestCall`）；不带 rest 参数的 `tree_paths(t)` 这类实例是否内联，建图器里没有看到对应代码（未实测，按"未找到"报）。
11. **推导式写法与原则不同**：实现是 `{static for n, F in fields T do e}`，字段名隐式取循环的 `n`（`test/cases/compile/static_expansion/comprehensions.cml:9`），全仓库没有 `[n]: e` 的写法，字段名不能由编译期值另算。同形推导式 `T { … do e }` 已实现（`stdlib/tree.cml:32`）。本稿按原则写成 `{ … do [n]: e }`。
12. **`#leaf` 只是"不是结构体也不是内部元组"**：`typeCaseMatches` 里 `Leaf` 位等于 `!isStruct && !isTuple`（`compile/src/gir/builder_static.cpp:514`），解析器只认字面的 `#leaf`（`parse/src/syntax/parser_expr.cpp:1419-1424`），全仓库没有 `tag leaf` 的声明，贴了 `#leaf` 的类型不会被当作叶子；`case #别的标签` 写不了。
13. **`tree_leaves` 仍是建图器按 URI 认出的内建**：`expandTreeCall` 认 `ckpt:tree_leaves` 并手工展开（`compile/src/gir/tree.cpp:30-40`）。注释说语言没法把元组的成员拼进正在构造的元组；按原则 5.5 的展开调用，`func tuple_of(...xs) { xs }` 配 `tuple_of(...a, ...b)` 似乎就能拼接——要么实现不支持一次调用里两个展开实参，要么注释过时，需实测。
14. **检查点内核运行时按静态类型走树**：`snapshot(norm.type(0), …)` 逐层读 `StructType`/`TupleType` 的字段（`stdlib/ckpt/src/checkpoint.cpp:108-130`、`:320`），违反原则 5.5"原生内核不在运行时读取调用的静态类型"。

### 类型函数

15. **高阶类型函数没有实现**：类型函数名不带实参出现即报 `TypeFunctionArguments`（"used without any"，`compile/src/gct/builder_type.cpp:127-135`），只有作 `F<…>` 的基名时放行（`:64`）。`MapLeaves<Device, Params>` 写不出。
16. **类型函数不收编译期值实参**：给类型函数传常量报"its parameters are types, and a constant was given"（`compile/src/gct/builder_type.cpp:1147-1154`）。原则 5.6 说尖括号里有"类型与编译期的值"，`omit` 这类要传字段名的写不出。
17. **`merge`、`omit` 类型函数没有**；`stdlib/prelude.cml:1529` 的 `merge::<K, V>` 是映射合并。
18. **C++ 原语超出原则 5.6 的清单**：核心的固定名单 `PayloadOf, KeyOf, ValueOf, HeadOf, RestOf, ParamsOf, WithOf, ResultOf, Tangent, AuxOf`（`kernel/core/type/typecall.cpp:34-44`）；`transforms` 模块另以裸名登记 `Jvp`、`Vmap`（`stdlib/transforms/reinterp_operator.cpp:143-160`）。多出的：
    - `Tangent`、`AuxOf`：按原则 9.9 能用 `match type` 加推导式写成 Camel；
    - `HeadOf`、`RestOf`：与 Camel 写的 `FirstOf` 重复，是为了绕开"写进泛型函数结果类型的 `match type` 把绑定的名字留成那次调用的类型变量、没有实参能绑定它们"（`stdlib/types.cml:134-141` 的注释，`grad` 的签名因此调不了）——这是实现缺陷，修好后两条原语可删；
    - `Jvp`、`Vmap`：由变换模块在 C++ 里算，原则 9.3 允许 C++ 入口，但与 5.6"C++ 只留原子"有张力（见第三部分第 8 条）。
19. **类型函数登记表以裸名为键**：`registry()` 是 `std::map<std::string, …>`，按名字查（`typecall.cpp:78-95`），不带模块；两个模块登记同名类型函数会互相覆盖。架构要求按"模块 + 名字"。
20. **类型函数的结果没有缓存**：`TypeFunctionType::apply` 每次代入（`kernel/core/type/typevar.cpp:116-124`）。谓词有缓存（`compile/src/gir/builder_when.cpp:1614-1633`，键是模板地址加类型的文本）。
21. **`Device<T>` 是 tiles 的无右边类型**（`stdlib/tiles.cml:33`，实现在 `stdlib/tiles/src/module.cpp`），不是按字段分配的类型函数。归 `gpu/`。
22. **类型装饰器 `@D type T = E` 没有实现**：解析器在类型声明前读了前置部分（`parse/src/syntax/parser.cpp:760-779`），但 AST 的类型声明只取标签（`parse/src/ast/builder.cpp:833-859`，`addTagUses`），不读装饰器；写了装饰器的类型声明是被静默丢掉还是报错，需实测。

### 类型的身份与签名

23. **函数类型的驻留键含参数名**，`equals` 却不看（`kernel/core/type/composite/func.cpp:193-207` 注释明说），结构相同的类型有几份（架构 abstractions 第 17 节）。"开放签名"仍在（`func.cpp:96`），架构要求随前端重构消失。
24. **效应限定进了 `equals`**：`typeEquals` 用 `sameResources` 比资源子句（`kernel/core/type/text.cpp:823`），另有 `typeEqualsIgnoringResources`（`:825`）与 `sameTypeWithUnwrittenResources`（`:829`）。原则 5.2 说 `(x: int) => int` 与 `... pure` 是同一个类型；实现里它们 `equals` 为假、只是可赋值。实例键用 `equals`（`builder_generics.cpp:2533-2544`），所以资源分量进键（合原则 3.3）；但"同一性"该用哪一种比较，各处没有统一说法，需逐处核。
25. **97 条计算签名仍在 C++**：tensor 55、nn 24、tiles 7、transforms 6、autodiff 4、ckpt 1；`stdlib/*/signatures/*.cml` 只作参考、不编译（`stdlib/tensor/signatures/tensor.cml:4-10`："The C++ operators … are the one source of these types; this file is for reference only (it is not compiled)"）。违反原则 9.3"签名只来自声明"，是架构 abstractions 第 17 节的验收清单。
26. **前端没有类型检查阶段**：实例化、静态展开、`when` 都在 GIR 建图器里（`builder_generics.cpp` 3214 行、`builder_static.cpp` 1821 行、`builder_when.cpp` 2626 行），建图途中就地改函数类型。属于架构路线（abstractions 第 8 节），本组只写目标形态。

### 已核对、与设计一致的（不是欠账，供参考）

`::<T>` 函数头声明、无自动绑定（`test/plans/feat/compile/generic_head.plan.toml`）；按名的显式类型实参（`test/cases/compile/generic_explicit_named.cml:13`）；`match type` 九个形状词（`kernel/core/type/typecall.cpp:375-386`，`parse/src/ast/data.cpp:70-93`）与身份模式（`builder_static.cpp:516-525`）；守卫、`case E[...Dims]`（`match_type_guard`、`match_type_array` 用例）；`fields`/`static for`/`static loop`/`t.[n]`/同形推导式/`indices`/字段标签（`static_expansion`、`static_field_tags`、`type_packs` 用例）；`typeof` 的两条诊断；增长检测；实例按请求单位记账；5.7 的名字查找（`builder_operators.cpp:479-500`，`builder_call.cpp:1387-1390`）；命名类型身份按声明（`composite/struct.cpp:91-100`）、无名结构体字段顺序进类型（`:205-215`）、两个命名类型不互相赋值（`:577-590`）；类型成环诊断 `ModuleTypeCycle`；没有 `any`；`tree_map`/`tree_paths`/`tree_reduce`/`tree_unzip` 已是 Camel（`stdlib/tree.cml`）；`types` 的谓词与 `ShapeOf`/`ElementOf`/`FirstOf`/`Gradient` 等已是 Camel；`#impl` 在泛型函数上按实例选内核（`builder_generics.cpp:2820` `adoptImplKernel`）。

### 未核实

- `typeof 3` 是否得 `int`：没找到钉住它的用例。
- 5.8 不变（`Array<int>` 不当 `Array<int?>`）：装入不穿透元组与结构体的可赋值判断（`composite/tuple.cpp:415-440`、`composite/struct.cpp:446-505`），但没找到专门钉住 5.8 的用例。
- 实例化链里是否带 `static for` 的字段绑定（`n = 'w'`）：实例标签带类型绑定与常量实参（`builder_generics.cpp:2673-2690`），字段名是否进链未核。

### 顺带发现、归别的主题

- `is_integer` 只认 `int | i32`（`stdlib/types.cml:315-320`），类型系统里也没有 `i8`、`i16`、`u8`–`u64`（原则 5.1 列了）：归 `operators/`。

## 二、旧文档里丢掉的

`generic-structure`：

- 第 1 节"现状"（`tree.cpp` 236 行、五个操作按字符串认、各处叶子定义不一致、`save_tree` 运行时读类型）：过程记录；仍成立的两件（`tree_leaves`、检查点内核）进了欠账第 13、14 条。
- R1–R8 需求表：内容化进 structure 第 2 节（叶子定义、路径、多棵树、空树、全在实例化时解决），表本身不留。
- 方案 B、C 的展开与比较表：只留 structure 第 1 节一段取舍理由。
- 3.1.3 的检查点逐叶内核设计（`ckpt_begin/put/commit/open/get`、`type_spec::<T>` 结构说明串、`load_tree` 打开时一次校验）：属于检查点库的设计，不进本组；原则层面的约束（内核不读静态类型）保留。决策者看是否要转给 `transforms/`（训练）。
- 3.1.4 的编译器做法与 4"编译器代价"（行数估计）、5"分期"：施工过程。
- "实例缓存键加入 `with` 参数里的函数值身份"（3.1.4、第 6 节已定项）：**与现行原则不符，丢掉**——原则 4.4"`with` 参数不是泛型参数""函数作为实参且编译期已知时特化是优化不是语义"；实现的键也不含函数身份，`tree_map::<T, F>` 以函数类型 `F` 作类型参数。
- "带静态构造的泛型函数可以省略返回类型"：被原则 5.5 更宽的规则取代（泛型函数一律可省、导出的非泛型函数必须写）。
- 3.5"`T?`、`T!` 本稿不为它加模式""将来 `case array`"：已被 `nullable`、`fallible`、`array` 形状词取代。
- 3.5"`fields` 作用于 `enum` 得到变体表、再生成各臂"：原则没有，丢掉。
- 3.5"`tree_unzip` 在空参照树上推不出元数，可用显式类型实参"：细节，丢掉。
- 7.6"编译期的值是一个封闭集合：类型、整数、字符串、布尔、`enum` 成员、函数身份及其元组"：原则里没有，丢掉；见第三部分第 7 条。
- 7.9(2)"`camel inspect` 报告实例的数量与大小"、(4)"展开大参数树时保持按子树分图，由内联遍按需合并"：前者是工具需求（原则 12 没写），后者与"含静态构造的实例自动内联"相抵，都丢掉。若仍要实例数量的报告，请决策者另立。
- 7.10"`match type` 只按形状分支，不按具体类型名分支"：被原则 5.5 的身份模式（`case int`）推翻。
- 7.12"语言服务器在定义处检查泛型函数体里不依赖类型变量的部分""调试器在展开的代码里显示静态绑定"：原则 12.2 只写了悬停；这两条丢掉，若要保留应进 `pipeline/` 或工具文档。
- 7.1–7.5、7.7、7.8、7.11：已进原则（第 1 节、4.4、5.7、5.2、5.8、5.5、3.3），本组按节号引用。

`generic-values`：

- 2.4"编译器全程序收集每个泛型函数类型的应用类型，值在运行时是一组具体实例；按类型的上近似"与 2.5"值是 `BIND` 构造的元组，应用是 `access` 加 `CALL`"：被原则 5.5"由调用方特化"取代，丢掉。
- 第 3 节"`jvp(p)` 对泛型函数值按实例逐个变换，结果仍是实例表"：原则没有；在调用方特化下对泛型函数值做变换怎么写，原则也没说，丢掉。
- 第 4 节四个待定项：原则 5.5 已收口。

## 三、原则里的问题

1. **2.1 表"泛型函数作为值"一行与 5.5 冲突**：表里写"一个元组，每个成员是一个具体实例的函数值；应用是取成员再调用"，这是 generic-values 旧方案（全程序按类型收集）。5.5 现在是"由调用方特化、接收函数对模板隐式泛型"，模板在编译期已知，图上不需要实例的元组。本稿 generics 5.5 按 5.5 写成"值只携带已绑定的 `with` 实参，应用是对具体实例的调用"，这是我从 5.5 推的，请确认后改 2.1 表。
2. **5.5 推导式的写法用 `=>`**（"推导式写 `{ … => [n]: e }`、`( … => e )`"）与 4.4 冲突：4.4 说 `=>` 只有"交出类型"与"对应到"两种意思，编译期循环与普通循环一样用 `do` 引出循环体（`static for x in fields T do …`）。实现用 `do`。本稿用 `do`。
3. **5.9"按位置时，顺序是类型变量在签名中首次出现的顺序"** 是自动绑定类型变量时期的说法；5.5 改成在函数头声明类型参数之后，按位置的顺序应是函数头的声明顺序（实现即如此，`builder_generics.cpp:370-380`）。本稿按函数头顺序写。
4. **5.6 的 `merge::<A, B>`、`omit::<T, "k">`**：`::<>` 是函数（`func`）的类型实参写法；按 5.6 自己的规则，结果是类型的用 `type` 定义、在类型位置以 `F<…>` 调用，并且类型函数大写（6.1）。另外 `merge` 已是映射合并（11.4 的 `merge(m1, m2)`，`prelude.cml:1529`）与按到达顺序合并流（3.2、5.4）的名字，三个意思。本稿没有替它定名，只写"原则 5.6 的 `merge`、`omit`"。
5. **`#leaf` 归谁、`case #leaf` 选什么，没有定清**：5.5 把 `#leaf` 列为 `match type` 的九个形状词之一；6.3 说 `match type T { case #leaf => … }` 读的是标签；6.6 的标准标签清单里没有 `#leaf`；13.5 说叶子边界由树实参的类型决定。由此有三个问题：(a) `#leaf` 是核心的标准标签还是 `tree` 库的标签；(b) `case #leaf` 选"非内部节点"、"贴了 `#leaf` 的类型"还是两者之并；(c) `case #别的标签` 能不能写（6.3 的读法像是能，5.5"形状词就是这九个"像是不能）。本稿按 5.5 与 6.3 合读写成"两者之并"，并让树操作把 `case #leaf` 写在 `case struct | tuple` 前，请确认。
6. **`when` 重叠在哪里判**：4.4 说两个候选对同一次调用都适用时在调用处报歧义、"调用处的判断是权威的"；10.4 说 `#impl` 内核"各带 `when` 分臂（臂重叠是错误）"，像是声明处的规则；实现对所有同签名泛型声明都在声明处查重叠（欠账第 8 条）。原则应说明：声明处的重叠检查是不是规则（是错误、警告，还是不做）。
7. **编译期的值有哪些，原则没有一处写全**：`constas` 能取什么类型、类型函数尖括号里"编译期的值"能是什么、实例键里的常量实参怎样比较（字符串、浮点、`enum` 成员、元组、函数值？），5.4、5.5、5.6 各提一点。旧稿 7.6 曾建议一个封闭集合，没进原则。
8. **类型函数的 C++ 入口能做什么**：9.3 说类型函数与算子一样有两个平等的入口，第三方可以在 C++ 里定义；5.6 说原语只用于主体语言写不出的事、"C++ 只留 `match type` 与结构查询这些原子"。`Jvp<F>`、`Vmap<F>` 由变换模块在 C++ 里算（欠账第 18 条），按 9.3 合法、按 5.6 不合。需要说清 C++ 入口是只给原语，还是任何模块都可以用 C++ 定义自己的类型函数。
9. **10.3 的实例键没写全**：10.3 写"模板的身份 + 类型实参 + 常量实参"；3.3 要求资源分量进特化键，而 5.2 说效应限定不参与函数类型的同一性——两者合起来，"类型实参"按什么比较（带不带资源分量）在 10.3 没交代。5.5 的"接收泛型函数值的函数对传入的模板隐式泛型"又给键加了一项"传入的模板"。建议 10.3 把键写全，或注明"类型实参连同资源分量比较、传入的模板算一个实参"。本稿 generics 3.2 按这个合读写了。
10. **5.5"展开失败给出带静态绑定的实例化链……库可写 `static error`"与 9.6/第 8 节**：无冲突，只提示 5.5 说"实例化深度上限可调"而没说在哪里调（命令行选项、`.opencmlrc`、遍参数？）；9.3 说全局选项只留进程级的事，这项算不算，原则没交代。
