# 求导库：`vjp`、`grad`、`with_grad` 与作对照的 C++ 引擎

求导不在语言核心里：它是建在 `reinterp`、`split`、`transpose` 三个图算子上的库（原则 9.9）。用户写的 `grad(loss)<m>(x, y)` 是下面几行 Camel 组合的结果，不是一个特殊的编译器功能。本篇写这个库的各部分在哪里、怎样拼，切空间与求导的类型怎样落到代码，自定义规则的标签怎样被读，以及冻结的 C++ 引擎处在什么位置。三个算子本身见 [transforms.cn.md](transforms.cn.md)；求导的语义、类型表、嵌套变换的理由见设计组 [library.cn.md](../transforms/library.cn.md)。

## 1. 为什么是库

求导里写起来最长的是结构：调用、分支、循环、闭包与效应。这些在三个图算子里各处理一次，原语只需要局部规则。库于是只剩组合：前向求导是 `reinterp<jvp 规则集>`，反向是"先拆开再转置"，`grad` 是反向读在种子上的第一个余切。加一个原语只写它的规则；换一种求导风格只改组合，不碰走图。

## 2. 组合

求导库的 Camel 源是 `src/stdlib/vjp.cml`，对用户以模块 `autodiff` 导出：

```camel
export func vjp::<F>(f: F) => Vjp<F> when is_function::<F>() {
    let forward = split_transpose(jvp(f))      // 变换在这里做，只做一次
    return func <...ws>(...xs) { forward<...ws>(...xs) }
}

export func grad::<F>(f: F) => Gradient<F> when is_function::<F>() {
    let forward = split_transpose(jvp(first_with_as_param(f)))
    return func <w, ...ws>(...xs) {
        let (value, lin_t) = forward<...ws>(w, ...xs)
        lin_t(seed_of(value)).0
    }
}
```

- **`vjp(f) = transpose(split(jvp(f)))`**；`split_transpose`（`src/stdlib/transforms/split_operator.cpp`）把拆分与转置后一半并成一次建图，产出的图与先 `split` 再 `transpose(lin)` 相同：前向半答 `(y, pullback)`，`pullback` 是捕获了这次调用残差的、已转置好的后一半。`with` 值是残差，在 `lin` 的捕获里，所以回传函数只接余切。
- **变换发生在库函数求值的那一次**：`split_transpose(jvp(f))` 写在 `vjp`、`grad` 的函数体里，不在它们交出的闭包里；闭包每次调用只执行建好的图。这也是嵌套变换成立的第一条：外层变换看到内层交出的是代码静态、捕获着值的闭包，内层的变换早已做完。
- **`grad`、`with_grad`**：先用 `first_with_as_param` 把第一个 `with` 参数（权重）挪成第一个普通参数——只改这个端口属于哪一组，函数体原样不动——再按反向的组合读第一个余切。交出的函数按 `f` 原来的写法接 `with` 列表。种子由 `seed_of` 按结果类型给：浮点标量是 1，离散值是零；结果是数组或结构体时用 `vjp` 自己给余切。
- **`has_aux`**：`grad`、`with_grad` 的 `constas has_aux: bool` 参数决定结果类型。结果是 `(值, aux)` 的函数，种子是 `(1, 零)`，只对第一个成员求导，`aux` 原样带回。
- **拒绝**（在建图时）：函数没有 `with` 参数，第一个 `with` 参数是 `var`、参数包或 `constas`，没有切空间。这些由 `first_with_as_param`（`src/stdlib/transforms/first_with_as_param_operator.cpp`）与类型函数 `Gradient<F>` 的实例化各报各的。
- **库带着自己的规则集**：`src/stdlib/vjp.cml` 导入 `rulesets.jvp` 与 `rulesets.transpose`。导入是库定义的一部分，调用 `grad` 的程序不必知道；去掉其中一个，库自己的那一行就报缺规则（`test/cases/compile/transforms/vjp_carries_its_ruleset.cml`）。

## 3. 类型

求导的类型是一组类型函数（`src/stdlib/types.cml`）：`Tangent<T>`、`Jvp<F>`（提升后的签名，由 `jvpSignature` 同一个函数算出）、`Pullback<F>`、`Vjp<F>`、`Gradient<F>`、`ValueAndGradient<F>`、`GradientAndAux<F>`、`Transpose<F>`，函数类型用 `ParamsOf`、`WithOf`、`ResultOf` 拆开、用包展开拼回。它们是类型别名，图上不记"由谁提升而来"。图与声明的类型靠同一个计算保持一致：解析器与建图都问 `jvpSignature`/`transposeSignature`，不各自再写一遍。

## 4. 切空间

- **一张表，两个问题**（`src/kernel/include/camel/core/derivative.h`、`src/kernel/core/derivative.cpp`、`src/kernel/core/tangent_space.cpp`）：按类型码登记"切向的类型、两个切向怎样相加、零是什么"，内核不认识张量与 `nn`，它们加载时登记自己的。聚合（结构体、元组、数组）没有登记项，答案由成员推出。
  - `gradientTypeOf` 答用户：被求导参数的梯度类型。数与布尔是它自己的类型，值为零；`string` 与函数没有；结构体与元组每个成员都有时才有，成员的梯度顶替成员的位置，所以参数树与梯度树逐位对应；离散成员保留自己的类型，值是同形状同元素类型的零。
  - `machineryTangentTypeOf` 答变换内部：循环状态、捕获的元组、反向带的聚合里只留真正要梯度的成员。用户见不到，是实现的选择，不是语言规则（`src/kernel/core/derivative.cpp#keepsInTangent`）。
- **零的写法**由切空间自己答（`zeroTangentConstantOf`）：一个值的零是常量时写常量，由值造的零（数组的 `:tangent/zeros_arr`）是算子。提升器用它判断"结构上为零"的切向，让乘它的项在建图时省掉。

## 5. 自定义规则的标签

`#jvp(r)`、`#transpose(r)`、`#vjp(r)`、`#vmap(r)`（`src/stdlib/prelude.cml` 里声明；前向、转置、批量化各有自己的规则标签，彼此对称）贴在函数声明上，事实是规则函数的图引用，建图器把它放进被标函数的引用表（`kGraphRefRule`，`src/kernel/include/camel/runtime/graph.h`）。变换读标签：贴了标签的函数用标签给的规则，不进函数体；读回走 `graph::rule_of`。`#vjp` 这一个标签额外注册了一个 `Graph` 类型的属性键，供引擎读（`src/stdlib/autodiff/module.cpp`）。标签只能贴在声明处，要给别人的函数换规则，用自己的声明包一层。只贴了 `#vjp` 的函数只有反向，对它做前向模式或嵌套的前向，在它那里按名拒绝。优化器的内联不展开带规则标签的函数（[optimizer.cn.md](optimizer.cn.md) 第 2 节）。

## 6. `stop_gradient`

`stop_gradient(x)` 是恒等函数，规则说切向为零。它的函数体是一个内核（`src/stdlib/laws/operators.cpp`，算子 `laws:stop_gradient`），声明在 `src/stdlib/laws.cml`；算术性的规则函数（`mul_tangent`、`add_cotangent` 等）也在 `src/stdlib/laws.cml`，是不带算子的 Camel 函数体，任何模块里的规则都能点名它们。

## 7. 作对照的 C++ 引擎

- **位置**：`std::cxx::grad`、`std::cxx::with_grad`（及带辅助值的形式），实现在 `src/stdlib/autodiff/`。它是先于三个图算子写成的反向求导引擎：`src/stdlib/autodiff/pullback.cpp#buildGradientGraph` 把函数图改写成 `fwd`（答值与回传闭包）与 `pb`（接余切、在残差上闭包），分支的各臂当作子图调用、各自求导后在汇合处合并，递归是对正在建的 `.fwd` 的调用；闭包与残差就是它的带子，内联与化简遍在形状静态时把它们摊回直线代码。
- **规则表**：每个算子的反向规则（`VjpBuilder` 写成的向量—雅可比积）由算子所在的模块登记进内核的 `DerivativeRegistry`（内核算术在 `src/stdlib/autodiff/builtin_rules.cpp`，张量在 `src/stdlib/tensor/ops/vjp.cpp`，其余模块各登记自己的），不是规则集里的规则。
- **对照而不是来源**：它与 `std::cxx::` 下其他与 Camel 版同名的 C++ 实现一样，只作表达力与性能的对照。同一个程序两条路各答什么数（有限差分作第三方裁判），以及两边各能对哪些算子求导，库能求导的算子不得少于引擎。两者对同一程序答的数不同时以库为准，差异记为缺陷。新算子的规则只写进规则集；`with_grad` 走引擎时遇到它缺规则的算子可以按需补，补的规则不改变以库为准的次序（[目标架构](../../architecture/README.cn.md) 2.4）。
- **对用户不可见**：程序里的 `grad`、`with_grad`、`vjp`、`jvp` 都是库；引擎的名字在 `std::cxx::` 下，不会被误用。
