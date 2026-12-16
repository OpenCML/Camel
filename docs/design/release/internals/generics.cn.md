# 泛型与类型函数的实例化

本篇写泛型函数与类型函数在编译期怎样落到图上：类型变量与类型函数在类型层怎样表示，GCT 怎样声明与解析它们，GIR 建图器怎样在调用处解出类型实参、建出实例、让同一组类型只有一张图，以及泛型函数怎样作为值而不先实例化。读它的人是要改泛型的推断、实例的键、实例化的边界或相关诊断的人。语言侧的规则与取舍见 `principles.cn.md` 的原则 5.5、5.6、5.7、5.9 与设计组 `docs/design/release/types/generics.cn.md`、`types/structure.cn.md`，本篇不重复。

一切发生在编译期：图上只有具体类型，没有任何遍、后端或运行时结构知道泛型函数或类型函数。

| 构造 | 在图上 |
|---|---|
| 泛型函数 `func first::<T>(xs: T[]) => T` | 本身什么也没有：是一张子图的模板 |
| 调用 `first([1, 2])` | 对子图 `first<int>` 的调用，对 `T = int` 只建一次 |
| 类型函数 `type Pair<T> = (T, T)` | 什么也没有：在写类型的地方应用 |

`std::gir` 里每组类型对应一张子图，名为 `name<类型>`，类型按源码的写法命名（`first<int>`，原则 5.1）；这只是显示名，类型的修饰名（`Type::mangle`）与找回实例用的结构比较不用它。

## 1. 类型层的表示

`src/kernel/include/camel/core/type/typevar.h` 定义两种只在编译期存在的类型，都是辅助类型，永远到不了图：

- `TypeVarType`（`TypeCode::TypeVar`）：一个有名字的洞。函数头声明的出现与签名里指向它的出现是"绑定出现"（`binder()` 为真）；一个名字若没有任何函数头声明，根本不是 `TypeVarType`。同一个名字的各次出现彼此 `equals`。
- `TypeFunctionType`（`TypeCode::TypeFunc`）：参数名（哪些取编译期的值而不是类型，如 `type Buf<T, constas n: int> = T[n]`）与一个函数体，函数体是以参数为 `TypeVarType` 的普通类型表达式。

类型层的全部运算是几个自由函数：

| 函数 | 含义 |
|---|---|
| `containsTypeVar(type)` | `type` 里是否出现类型变量 |
| `substituteTypeVars(type, bindings)` | 替换被绑定的变量；没有要换的就返回同一个对象 |
| `instantiateFunctionType(type, bindings)` | 对函数类型做同样的事，总得到一个新的开放签名（`OpenFunctionType`）：函数体可能还要定下结果类型 |
| `bindTypeVars(pattern, actual, bindings)` | 在 `actual` 的相同位置，按函数头声明的变量绑定 `pattern` 里的变量 |
| `unifyTypeVars(pattern, actual, bindings)` | 不限于第一次出现的合一 |
| `collectBindableTypeVars(pattern, names)` | `bindTypeVars` 够得着的变量 |
| `TypeFunctionType::apply(arguments)` | 把参数代入函数体 |

绑定与代入穿过数组、元组、结构体与函数类型，代入还会重建联合。模块类型（例如 `tiles` 的内部驻留形式）是不透明的：实参的含义由该类型的 C++ 代码定，它只看具体类型，所以实参里出现类型变量在写处就被拒绝。例外是声明自己的实参就是普通类型的类型（`OtherType::typeArguments()`，内建的 `Map<K, V>` 与 `Set<T>`）：绑定与代入像穿过数组的元素类型一样穿过它们的实参。

`substituteTypeVars` 在没有要换的时候返回原对象，这一点要保持：建图器在若干处按指针比较类型，没有类型变量的代码不能看到新对象。

## 2. GCT 一侧：只解析名字，不定类型

- `visitFuncData` 在函数的签名与函数体外开一层类型作用域，`visitFuncType` 先把函数头 `::<…>` 的每个名字声明进去（重名报 `TypeVariableRedeclared`），其后签名与函数体里这些名字像任何类型名一样经作用域解析；它们只在签名与函数体里可见，且优先于同名的类型。
- 参数类型里一个函数头没有声明的名字，按普通类型名解析，指不到东西就是 `UnresolvedTypeReference`，不会自动成为类型变量。维度名例外：形状里的维度名在原地绑定（原则 5.4）。
- 签名建好后，函数头声明了却没在签名里写到的名字报 `TypeVariableUnused`（警告，声明仍可用）；`bindTypeVars` 够不着的（只出现在联合里，或是丢掉自己参数的类型函数的实参）报 `TypeVariableNotBindable`。
- 带参数的 `visitTypeDecl` 建一个 `TypeFunctionType`；`visitSpecType` 应用它（`Name<args>`），检查实参个数且都是类型或编译期的值；不是应用之底的类型函数出现在类型位置被 `visitType` 拒绝。`typeof e` 在类型层以占位变量出现（`gct/types.h#kTypeOfPlaceholderPrefix`），由前端在使用处解析，类型层不认识它。
- 转成带变量的类型的字面量（`let z: T = 0`、`0 as T`）GCT 不能转，变成 `CAST` 节点，到实例化时按同一条规则转。

类型仍含变量的函数作为普通 `FUNC` 节点（加模块层的 `DECL`）离开 GCT。

## 3. GIR 一侧：模板、调用与实例

建图器给每个节点建出时就定类型并立刻选重载，函数体含类型变量时没法建；与其把建图改成惰性，不如让泛型函数在调用给出类型之前一概不建，给出后按它的 GCT 像普通函数一样建一份。所以建图的逐节点类型化原样不动，实例是一张普通的图。

### 3.1 模板

`registerGenericTemplates`（`builder_generics.cpp`）在一个块里建任何东西之前调用：块里每个类型在当前绑定下仍是泛型的 `FUNC` 子节点（`isGenericHere`）成为一个 `GenericTemplate`（`builder_types.h`）：GCT 节点、声明的类型、`::<…>` 的参数名、声明处的各作用域与模块、命名空间路径与 `using` 栈、声明处的类型绑定（`outerBindings`）、所属图（`ownerGraph`）与实例表。所以调用可以在声明之前。同名的泛型函数按参数类型区分，成为一个组（`GenericGroup`），像普通重载一样由调用取参数能接受实参的那个。

带 `..ts` 剩余参数或带 `with <..ws>` 包的有函数体的声明按同一个理由成为模板：它没有运行时的元数，不给它图，每次直接调用把函数体展开进调用者（`builder_rest.cpp#inlineRestCall`）。没有函数体的声明是 C++ 实现的算子，不是模板。

### 3.2 调用点的求解

指向模板的 `DREF` 产生一个标记节点（记在 `genericDrefs_`），无论它在哪里。作为被调者时，`resolveGenericCall` 汇集所有实参对类型变量说的话，只在这个调用处求解：

1. 检查实参个数；
2. 每个变量取签名第一次写到它的位置上实参的类型（`bindTypeVars`；对 `T?`、`T!` 形的形参，实参是它的载荷类型时进入装入再绑定）；
3. 那个位置没定下的变量，取别处出现时找到的类型（`unifyTypeVars`）：`or_zero(null, 4)` 的 `T` 来自第二个实参；
4. 自身也是泛型函数名的实参先等：对每个这样的实参，它所传给的形参类型加上已知的一切，就是它必须是的那个函数（`instantiateGenericAs`），它的实例再说出这个形参里还没定的部分（它的返回类型），可能放开下一个；有进展就重复；
5. 剩下未定的变量或实参是错误，点名这些变量（`GenericArgumentsMismatch`）；
6. 每个实参对着代入了变量的形参核对（`entersImplicitly`），然后向 `instantiateGeneric` 要实例。

调用的其余部分（实参传递、`var` 实参、捕获、`sync` 的次序）在实例上照常运行，因为实例就是普通的图。只出现在返回类型里的类型参数由期望类型推出（`expectedResult`，原则 5.9）；显式的 `f::<T>(x)` 按位置或按名字直接给出绑定。

`constas` 参数（原则 5.4）在调用处从实参里取出（`takeConstasValues`），它的值进实例的键、函数体里读作静态值，不是运行时实参，实例没有它的端口。

### 3.3 实例

`instantiateGeneric` 先在模板的实例表里按键找：类型绑定逐个结构相等（`Type::equals`）、范围绑定相等、`constas` 的值相等。一组键一张图，是整个程序一张，无论哪个模块调用。要建新实例时：

- 保存建图器的位置（当前图、各作用域、标志、绑定、命名空间路径、`using` 栈），移到函数**声明处**，所以函数体看到的是那里可见的名字，捕获的是声明它的模块的顶层值；
- 把 `typeBindings_` 设为声明处已有的绑定加上新的；
- 用代入后的函数类型建图，**先登记实例再建函数体**（同类型的递归调用据此找到它），然后运行 `buildFuncBody`；
- 恢复位置。

`typeBindings_` 有值时，类型从 GCT 进入图的三处都要代入（`boundType`）：`FUNC` 节点的类型（函数体里的 lambda 与局部函数）、`CAST` 的目标、`TYPE` 节点。实例内每个 `FUNC` 节点各得一个新的函数类型，因为图在原地补全自己的类型（返回类型、捕获），同一个 GCT 节点每个实例都要再建一次。声明在另一个函数里的泛型函数，在那个函数体建出时登记，带着声明处已有的绑定，所以也能用在实例里。

函数体在实例化时才检查，所以错误在那时出现。它们报在自己的位置，并附上请求这个实例的调用的位置，最多三层，之后以 `[...]` 省略（`Diagnostics::addRelatedToErrorsFrom`）；被另一个模块请求的实例，错误仍定位在声明它的模块的文件里（`Diagnostics::locateByOriginFrom`）。失败的实例被记下（`GenericInstance::failed`），同类型的后续调用直接失败，不重复诊断。

### 3.4 界限

- **类型实参长大**：新实例的某个类型实参结构上真包含环上已打开的实例的同一变量的绑定（`T` → `T[]` → `T[][]`…），在第一次出现增长的调用处报 `GenericTypeArgumentGrows`（原则 5.11）。命名维度不进键，不算增长。
- **兜底**：同一个模板在一个套一个地建的实例至多 8 个（`kMaxOpenInstancesOfOne`），全部嵌套的实例化至多 128 层（`kMaxInstantiationDepth`），超出报 `GenericInstantiationTooDeep`。同类型的递归调用不是新实例，不受限；实例化环而结果类型未定报 `GenericInstantiationCycle`。

### 3.5 导出的泛型函数

导出泛型函数导出的是它的 `GenericTemplate`，作为模块的一个独立种类的实体（`Entity::generic_payload_t`，在 GIR 建图器之外不透明；`EntityAccess`）。解析到它的 `DREF` 与本地模板的名字一样处理：一个标记节点，由调用或所处的位置实例化。建实例时移到模板的各作用域与它的模块（`module_`），所以函数体导入的名字在声明它的模块里找；函数体可以调用该模块的私有函数、别的泛型函数与导入，也可以用该模块的顶层值，它们是包着实例的根图上的节点，像任何外层值一样被捕获。

## 4. 泛型函数出现在期望函数的位置

原则 5.5：泛型函数可以出现在任何期望函数的位置，类型变量由位置定下后才实例化。延迟只存在于模块编译期间：名字的标记节点在它所属的调用建出之前就被某个实例的函数值替换，图里从来没有模板。

| 位置 | 什么定下类型 | 在哪里 |
|---|---|---|
| 只有一个签名的函数、函数值的实参 | 形参的函数类型 | `visitLinkNode` 里的 `genericValueFor` |
| 泛型函数的实参 | 上面的求解器 | `resolveGenericCall` |
| `let f: (x: int) => int = id`、`id as (x: int) => int` | 写下的类型 | GCT 为带函数类型的声明留 `CAST`，`visitCastNode` 解决它，不加节点 |
| `return id` | 声明的返回类型 | `visitExitNode` |
| 内建高阶算子（`map`、`filter`、`reduce`…）的实参 | 试探，见下 | `settleGenericOperatorArguments` |
| 其他（`let g = id`、数组元素） | 无：`GenericFunctionAsValue`，点名变量 | `rejectNameWithoutValue`、`visitNRefNode` |

`instantiateGenericAs(tmpl, expected)` 按期望函数类型的形参类型绑定模板的变量（`unifyTypeVars`），要求实例恰好有这些形参，建出实例，在期望的返回类型已知时再核对返回类型。

**内建算子。** 一个算子的类型规则是 C++ 代码（解析器），收到实参类型回答行不行，不能问它期望哪个函数。所以由其他实参提示的实例逐个试：形参的候选类型是那些实参的组成（数组或集合的元素类型、映射的键与值及它们的对）与它们自身的类型，每一种能与模板形参合一且定下全部变量的选择给出一个函数类型。**在建实例之前**把这个类型交给算子问（带上声明的返回类型，没声明时用元素函数通常的几种），所以算子会拒绝的实例的函数体不被建出，也就不会为程序并不想要的类型报错。取算子接受的第一个。建出后被拒绝的实例（结果类型不是算子要的）代表这个名字，让算子自己的诊断说哪里对不上。有多个普通函数的名字（`xs->map<abs>`）同样处理：就每个函数的类型问算子，恰有一个被接受就是实参；没有或多于一个则这个名字没有值（`FunctionNameAsValue`，列出候选）。一个有写出类型的 lambda 总能工作。

**在原位写的函数。** 类型里仍有变量、又没有名字的 `FUNC` 节点在它所在的位置登记为模板（`anonymousTemplateOf`），产生同样的标记。

## 5. 与相邻模块的接口

- **向 GCT**：只通过 `FUNC`/`DECL`/`TYPE`/`CAST` 节点与树的旁表；GIR 在实例化时从模块的 GCT 重新降低，所以树与模块同寿（`compile.cn.md`）。
- **向 `core`**：类型层的运算在 `typevar.h`，建图器只调它们；泛型函数的导出实体、模块的导出表在 `core/module`。
- **向诊断**：请求链附在错误上，错误在声明模块的文件里定位（`diagnostics.cn.md`）。
- **向名字解析**：模板里的名字在定义处按 `names.cn.md` 的一条规则解析；对依赖类型变量的值做运算时另在该值的类型的声明模块里找（原则 5.7）。

## 6. 限制与检验

- 函数头不写 `::<…>` 的函数不是泛型；一个名字下的几个泛型函数按参数类型区分，同普通重载。
- `f<w>` 对泛型 `f` 不是部分应用（`PartialApplicationRefused`）。
- 从不被调用的泛型函数从不被实例化，它的函数体也从不被检查。
- 类型函数只取类型与编译期的值，右边是普通的类型表达式，不能引用自己。
- 复合类型不是规范化的：同一个 `T[]` 的两次实例化是两个不同的对象，用 `equals` 比较。
- 检验：`test/plans/feat/compile/generics.plan.toml`（用例在 `test/cases/compile/generics/`）覆盖行为、四个后端与优化流水线、图的形状与每条诊断的位置；泛型函数作值见 `test/plans/feat/consistency/generic_values.plan.toml`。
