# 7. 语句与声明

[English](en/07_statements.md) | 中文

块由语句组成，一行一条；一条语句在哪里结束见 [2.1](02_lexical.md#21-行空白与分隔)。语句是：表达式、`let`/`var` 声明、`return`、嵌套的块，以及函数与类型的声明。

---

## 7.1 表达式语句

任何表达式都可以作语句。在同步块里它按顺序执行；在同步块之外，值没有被使用的表达式不执行（[4.2](04_execution_model.md#42-按依赖求值)）。

**被求值了却没有使用的 `T!` 是警告。** 同步块里的语句无论有没有东西取它的值都会执行；这个值是 `T!`（[3.4](03_data_model.md#34-可能为空-t-与可能出错-t)）时，它带着的错误会无声无息地丢掉，编译器为此给出警告（`SemanticDiag::UnusedFallibleValue`）：

<!-- camel-snippet: fragment: the body of save is elided; the four uses of a fallible value are the subject -->

```cml
func save(path: string) => int! sync { ... }

func main() sync {
    save('a.txt')              // 警告：这个 int! 没有被使用
    let r = save('b.txt')      // 警告：r 从未被使用
    let _ = save('c.txt')      // 有意丢弃：不警告
    save('d.txt') !! -1 // 被使用
}
```

**纯运算的结果没有被使用是错误。** 一条语句是一个声明为纯的算子的调用（`xs->append<5>`、`sort(xs)`、`a + b`），而它的值没有被使用时（它不是块的最后一条语句，或者块的值被丢弃：声明为 `: void` 的函数体、写在 `foreach` 上的元素函数、没有 `else` 的 `if` 的臂、写成语句的块），它什么也不做：这样的算子返回新值、不修改参数（设计原则 11.3）。这是编译期错误 `SemanticDiag::UnusedPureResult`；`xs` 是变量时，诊断提示改写为重新绑定 `xs = xs->append<5>`（[3.7](03_data_model.md#37-letvar-与引用)）。

使用这个值指用 `!!`、`->` 或 `match` 拆开它、把它传下去，或者返回它。有意丢弃写 `let _ = ...`（[7.2](#72-let-与-var)）。没有 `else` 的 `if`，其臂给出的值也同样警告；**没有声明返回类型**的 `main` 以一个值结尾时也一样：只有声明了返回类型的 `main` 才有结果（[4.1](04_execution_model.md#41-程序与入口)），没有声明的 `main` 结尾处的错误值无处可去。同步块之外没有什么可警告的：没有人使用的值根本不求值。可以用 `-Wno-unused-fallible-value` 关掉这个警告。

## 7.2 `let` 与 `var`

```
(let | var) 名字 (: 类型)? = 表达式
```

```cml
let n = 42
let ratio: float = 0.75
let names: string[] = []

func bump(start: int) => int {
    var count = start
    count = count + 1
    return count
}
```

- 必须有初值。类型可以省略，由初值推出；写出类型时初值必须是这个类型（字面量按所写的类型解释：`let a: i32 = 3`、`let b: f32 = 1`、`let c: float = 0.1 + 0.2`；字面量之间的运算按精确值算完再放进去，见 [3.2](03_data_model.md#32-数值)）。其他表达式必须本来就是这个类型，或是它接受的类型：`var acc: V = p`（`p: V`）直接成立，途中不做任何转换（`let x: float = n`，`n: int`，是 `SemanticDiag::DeclaredTypeMismatch`，应写 `float(n)`）。**文本也不转换**：`let x: int = '42'` 是 `DeclaredTypeMismatch`（消息说 `string` 不能作为 `int`），取数应写 `int('42')` 或 `parse_int('42')`。写出的类型是 `T?`、`T!` 时，`T` 的值装入这个形式（[3.4](03_data_model.md#34-可能为空-t-与可能出错-t)）。
- 作用域是所在的块，模块顶层也是 `let` 的作用域；`var` 只在其所在的块内——模块顶层不是它的作用域，顶层写 `var` 是编译错误（`SemanticDiag::TopLevelVarMutable`）。同一作用域里不能重复声明同一个名字；内层的块、lambda 可以遮蔽外层的名字。
- **解构**：元组可以解构，也可以一次声明多个名字：

  ```cml
  let (q, r) = (7 / 2, 7 % 2)
  let a, b = 1, 'x'
  ```

  结构体解构 `let { x, y } = p` 与数组解构 `let [a, b] = xs` 不在语言里：名字位置上的 `{` 或 `[` 是普通语法错误。用 `p.x`、`xs[0]`。
- **`let _ = e` 有意丢弃 `e` 的值。** `_` 不是名字：它不绑定任何东西，所以同一个块里可以写任意多次，也不能读它。表达式与任何 `let` 的初值一样求值（在同步块里按顺序）。这是表明有意忽略一个 `T!` 的写法（[7.1](#71-表达式语句)）。单独写是这样；元组解构的名字表里也可以写 `_`（`let (x, _) = t`），表示丢掉对应位置的那个元素——名字的个数仍要与元组的元素个数相等，少了或多了都是 `SemanticDiag::TupleUnpackingCountMismatch`，报在 `let` 上。`var _` 仍不是写法。**这条迁移过**：以前名字少于元素个数是静默截断（只绑前几个，其余丢掉），现在是上面那条错误；外部程序里靠少写名字丢值的写法要补上 `_` 或补全名字。
- 模块顶层只能声明 `let`，它是全局常量；顶层的 `var` 没有可重绑的对象，是编译错误（`SemanticDiag::TopLevelVarMutable`）——要改的值写在函数体里的块中。顶层值的导出与 `uses` 见 [5.3](05_modules.md#53-导出)。**顶层的声明与书写顺序无关，只看依赖**：`let area = pi * r * r` 可以写在 `let pi` 之前；顶层的值之间成环是 `SemanticDiag::ModuleValueCycle`（[5.6](05_modules.md#56-模块的加载)）。函数体里的局部 `let` 仍是先声明后使用。

## 7.3 `return`

- `return e` 给出**所在的块**的值。函数体是一个块，所以写在函数体顶层的 `return` 给出函数的返回值；写在分支臂的块里的 `return` 给出的是那个分支的值，不是离开函数（[6.8.1](06_expressions.md#681-if)）。
- 不带值的 `return`、`return null` 用于没有值的块。
- 交出一个错误值就是 `return error('Kind', 'message')`：`error(...)` 构造的是一个普通的值，`return` 把它交出去，和交出别的值没有分别——它不展开调用栈，没有“传播”与“捕获”（设计原则 3.9）。函数把返回类型声明为 `T!` 时，`error(...)` 进入这个位置就是失败那一臂。
- 要让调用者自己接住错误或缺失、又不展开调用栈，交给 `->`（错误与缺失都传过去），或在调用处用 `??`、`!!` 取用。

```cml
func check_age(age: int) => int! {
    if age < 0 then {
        return error('InvalidAge', 'age is negative')
    } else {
        return age
    }
}

func main() sync {
    println(check_age(30) !! 0, check_age(-1) !! 0)
    println(check_age(-1))
}
```

```text
30 0
error InvalidAge: age is negative
```

### 7.3.1 流由重复产生

- **流由重复产生**：迭代空间是流、是没有终点的范围，或者循环头只有 `while` 没有 `for` 的 `loop`，这个构造交出的就是流；交出的元素是各轮放进去的东西按轮次的先后排成的，而一轮放进去零个、一个或摊开的一串都行（本节后面一条）。
- **一轮只有一个值**，就是体的值：这个值放进去零个、一个或摊开的一串元素交出去，交出的元素按轮次的先后排列，写在任意层嵌套里都一样，越层不交出（[6.8.6](06_expressions.md#686-loop)）。不做委托，内层的流由内层的重复产生，外层的流把它当作元素之外的输入来读。
- **生成器**是出口是流的普通函数，返回类型必须在函数头写成流类型（`func pairs(n: int) => (int, int).. { loop for i in 0..n do (i, i) }`，设计原则 5.4）。同一个生成器函数可以调用多次，每次得到一条流；体走完流就结束，一轮都不走是合法的空流。
- **体的值既是这一轮放进去的东西，也是下一轮的状态**（设计原则 3.10）：`loop i = 0 while i < n do i + 1` 每轮前进，放进去的是这一轮的 `i`；体若没有给出下一轮的状态，是 `SemanticDiag::LoopBodyNeedsNextState`。
- 生产者某一轮出了故障，流在它已经交出的元素之后以这个故障结束（故障占下一个元素位置），消费者读这个位置的那一轮照依赖得到故障；之前已经交出的元素不受影响。
- 那个 `loop` 的初始值**在循环所在的位置求值**，一次，在第一次判条件之前，所以它可以是字面量、可以是局部量里的值，也可以是一次调用的结果：`loop i = start while i < n do ...` 从走到循环时 `start` 持有的值开始。

- **一轮放进去零个、一个或摊开的一串**：没有状态的 `loop`、`each` 与字面量的一项都可以写 `...e`，把 `e` 的元素按顺序摊在这个位置（[6.2](06_expressions.md#62-字面量与构造)），交出的是各轮放进去的东西按位置首尾相接的序列，位置按交出的元素编号。摊开的是流时，交出的流就是各段首尾接起来的一条，图上是一个结构节点 `JOIN`，段走到才开始；带状态的 `loop` 每轮交出的是这一轮之后的状态，那里写 `...` 是编译错误。

### 7.3.2 流

`T..` 是流：一个 `T`，后面还有不定数量的元素随时间到来，可能无限长、按需产生。生成器是一个循环，只是它每一轮放进去的东西在循环还没结束时就一个个被外面拿走（一轮可以放进一个，也可以放进一串）；消费它的也是一个循环，每轮拿一个。同一串值，攒起来整个交出是数组，边算边交是流。

<!-- camel-snippet: fragment: a generator and two consumers; read_lines and f come from the surrounding program -->

```cml
func squares(n: int) => int.. { loop for i in 0..n do i * i }

let total = (loop acc = 0 for x in squares(4) do acc + x)->last   // 最终状态：0 + 1 + 4 + 9
let lines = loop n = 0 for line in read_lines(f) while n < 10 do n + 1   // 至多读 10 行；值是每轮之后的 n
```

**递归交出流。** 函数里把对自己递归调用的结果摊开（[6.2](06_expressions.md#62-字面量与构造)），得到的就是一条流；摊开在最后时执行是常数深度，与一个循环等价：

<!-- camel-snippet: fragment: Tree is the surrounding program's type, and Node's fields are l, v and r -->

```cml
func inorder(t: Tree) => int.. {
    match t {
        Leaf          => []
        Node(l, v, r) => [...inorder(l), v, ...inorder(r)]
    }
}

func fibs(a: int, b: int) => int.. { [a, ...fibs(b, a + b)] }
```

`fibs` 是无限流：`fibs(b, a + b)` 在消费者要第二个元素时才被调用；`inorder` 的消费者拉到 `v` 之前，左子树已经整个交出（走到才开始，[7.3.1](#731-流由重复产生)）。

- **流是区域的出口**：区域只有一个出口，它的类型可以是 `T..`。交出元素的是重复本身（[7.3.1](#731-流由重复产生)），连着流出口的边是类型为 `T..` 的普通数据边，与别的数据边的区别在执行（值逐个到来）。流读到尽头时交出终值，读尽这条流的消费者拿到它；交出流的 `loop` 之后读携带状态的名字就是读这个终值，也把流读到尽头。
- **消费**：`for x in s` 一轮读一个元素，流结束循环就结束；`loop`、`each` 的迭代空间都可以是流（[6.8.6](06_expressions.md#686-loop)）。消费者的第 k 轮读到生产者放进去的第 k 个元素（一轮可以放进零个、一个或一串，所以轮次与元素不逐一对应），生产者放下一个元素要等这次读完成，于是生产与消费按轮流走。每一轮**先判断条件、再取元素**，和数组同一个顺序：`for line in read_lines(f) while n < 10` 不会读第 11 行。空流一轮都不走，循环的值是空序列。
- **含义按融合后的循环定义**：把消费循环的体放到生产者交出值的位置、它的状态随生产者的循环传下去，得到一个普通的循环，流的含义就是这个循环的含义；结果确定（`each` 声明的不确定除外）。生产者只在消费者要下一个元素时才往下走；消费者不再要时，生产者后面的轮次从未被要求，不会发生，所以无限流合法。
- **执行可以更快，只在观察不到时**：执行器可以逐轮走，可以把生产者与消费者融合成一个循环，也可以让各段驻留、流水式地走。只有可自由安排的轮次（纯、不读本程序里被写的资源、不会出故障、已知会终止）可以先跑在前面、流水、缓冲；带效应的轮次只在被要求时跑。所以消费者提前停下时，多跑的轮次观察不到。
- **效应在消费处发生**：定义一条流（`let s = read_lines(p)`）不执行任何效应。流的资源记在类型上（`T.. uses fs`；不写子句就对资源泛型，按实例化确定），效应在消费处发生，与别的效应按书写顺序排先后——就像函数值的效应在调用处发生。
- **扇出：消费几次就执行几次**：一条流被几处消费，就像一个函数值被调用几次，每处各自驱动一遍生产者，效应各在各的位置。纯的流执行几次看不出区别，所以可以共享同一次执行；带效应的流要只执行一次、几处共用，就显式收成数组或用库函数共享。
- **类型的写法**：后缀从左到右读，`T?..` 是 `(T?)..`，`T!..` 是元素可错的流，`T[3]..` 是数组的流，`T..?` 是可能没有的流。元组、结构体里的位置是静态的，可以放流（如 zip 的 `(a, b)`）；数组、映射、集合的个数是动态的，不能以流为元素，需要动态个数时用按键分组（`each … by`，[6.8.7](06_expressions.md#687-each-与-each-arrived)）。
- **函数边界**：流可以写进签名、作参数、被返回（`func pass(s: int..) => int..`）；形参是流时，实参也可以是数组（下一条）。lambda 不能捕获流：流是区域的输入；要用就把流作为参数传入。
- **数组可以进入流的位置，流不能进入值的位置**：数组与范围放在要流的位置时自动接受：数组是算好的值，遍历它不执行计算、没有效应，遍历几次都只是读，流形参在图上只是迭代空间，接数组照样遍历。反方向不自动：流放在值的位置（包括泛型的类型参数 `T` 与各种值类型）是编译错误，诊断提示写 `->collect` 或用 `loop`。收集要显式写：每一处消费都驱动一遍生产者（上文"扇出"一条），收集写出来，消费、效应与重复执行才看得见。所以 `println(lines->map<f>)` 是编译错误，写 `println(lines->map<f>->collect)`。
- **库函数**：`map`、`filter` 等对序列的库函数输出跟着输入走，数组进数组出，流进流出（[6.10](06_expressions.md#610-高阶算子)）；`stream` 把数组变成流（`xs->stream` 之后一路是流版），`collect` 把有限的流收成数组，前 `stream`、后 `collect`；只收流的函数（如 `segments`）出现在链中间时，数组在那里被接受为流，之后是流。`segments` 把相邻且键相同的元素收成一段，交出 `(键, 数组)`；`merge` 按到达顺序合并几条流，是用 `each` 写的库函数，调用它就接受输出的顺序随到达而变。

## 7.4 函数

### 7.4.1 声明

```
标注* (with <with 形参>)? export? 修饰符* func 名字(形参) => 返回类型 sync? { 语句 }
```

返回类型写在 `=>` 之后（[4.4](../design-principles.cn.md)）：声明的类型正好是它上面写的那个函数类型 `(形参) => 返回类型`。`:` 只表示"是这个类型"或"取这个值"，不再引出返回类型；本页其余示例里的 `: 返回类型` 是旧写法，按语料统一改写时一并改掉。

```cml
func add(a: int, b: int) => int {
    return a + b
}

func hello(name: string) sync {      // 没有返回值；同步的函数体
    println('hello', name)
}
```

- 每个形参写 `名字: 类型`。前面加 `var` 的形参是"传入值、传回新值"，由调用处写回（[4.4](04_execution_model.md#44-var-与写入的顺序)）。
- 导出的非泛型函数必须写出返回类型：导入方读的是声明，不读函数体（[4.4](../design-principles.cn.md)）。其余函数可以省略，由函数体推出；泛型函数由每个实例的函数体推出。递归函数必须写出返回类型。函数体里没有 `return` 时，函数的值是函数体最后一条语句的值：那是一个有值的表达式时返回它的值，否则返回 `void`。`println` 是程序的输出，交回 `void`，所以 `func main() sync { println('a') }` 的值是 `void`。要在数据流里看一个中间值、再接着用它，写 `debug::print(x)`：它交回 `x`，可以写成 `x->debug::print->f`（[4.2](04_execution_model.md#42-按依赖求值)）。
- 函数体前的 `sync` 使函数体成为同步块；`func` 前的 `sync` 是函数修饰符。两者含义不同（[4.3](04_execution_model.md#43-sync)）。
- 函数可以声明在模块顶层、命名空间里，也可以声明在块里（局部函数）。函数之间可以相互递归，不要求先声明后使用。
- 普通形参可以写默认值，调用处可以按位置给，也可以按名字给。规则与 `with` 形参是同一条（[7.4.2](#742-with-形参)）：

```cml
func scale(x: int, by: int = 2, rounds: int = 1) => int {
    return x * by * rounds
}

func main() sync {
    println(scale(3))                    // 两个都用默认值：6
    println(scale(3, 4))                 // 按位置给 by：12
    println(scale(3, rounds: 5))         // 跳过 by，按名字给 rounds：10
    println(scale(3, by: 4, rounds: 5))  // 都按名字给：60
}
```

- **默认值是编译期常量表达式**，在声明处求值一次，调用处补进图里：不是每次调用重新求值。所以它不能读同一个声明的形参（`ParamDefaultNotConstant`），也不能是运行期才算出来的值；类型不合是 `ParamDefaultWrongType`。
- **有默认值的形参之后的形参也必须有默认值**（`ParamAfterDefault`），这样按位置给出时不会出现"后面有值、前面没有"的洞。
- **按名字的实参写在按位置的之后**，写法与结构体字面量一致：`scale(3, by: 4)`。名字不是该函数的形参是 `ParamArgumentUnknown`，同一个形参给两次是 `ParamArgumentDuplicate`，漏掉没有默认值的形参是 `ParamArgumentMissing`，按名字的实参之后又写按位置的实参是 `ParamArgumentPositionalAfterNamed`。名字在调用处解析：被调函数是一个已知声明时，名字就是它的形参；被调函数是若干个重载时，同一个位置的形参必须在每个重载里同名，名字才指到一个形参上，这样 `opt: …` 这样的实参对每个重载都成立——某个重载把那个位置的形参叫成别的名字，或者一个名字在不同重载里落在不同位置，都是 `OverloadParameterNames`。重载的调用不补默认值：默认值只属于一个声明。被调函数不是已知声明（函数值，或签名各不相同的算子组）时按名字给实参是 `ParamArgumentCallee`。
- **函数值不携带默认值**：`let g = scale` 之后，`g` 的每个形参都要自己给。默认值属于声明，不属于类型。

### 7.4.2 `with` 形参

Camel 区分两种参数：函数要处理的**输入**（普通形参，流过函数的数据）和函数被配置的**属性**（`with` 形参，即上下文参数）。别的语言里靠对象的成员持有的配置与状态，在 Camel 里是函数的 `with` 形参；模型的权重适合写成 `with` 形参。

```cml
with <lo: int, hi: int>
func clamp(x: int) => int {
    return if x < lo then lo else if x > hi then hi else x
}

func main() sync {
    println(clamp<0, 10>(42))
    println([-5, 3, 99]->map<func (x) { x->clamp<0, 10> }>)
}
```

```text
10
[0, 3, 10]
```

`with` 形参不是泛型参数，不能用来声明类型参数。

`with` 形参可以写默认值，调用处可以按位置给，也可以按名字给：

```cml
with <rounds: int = 8, strict: bool = false>
func repeat(x: int) => int {
    return if strict then x * rounds else x + rounds
}

func main() sync {
    println(repeat(10))                 // 两个都用默认值：18
    println(repeat<2, true>(10))        // 都按位置给出：20
    println(repeat<strict: true>(10))   // 跳过 rounds，按名字给 strict：80
    println(repeat<16>(10))             // rounds 按位置给：26
}
```

- **默认值是编译期常量表达式**，在声明处求值一次，调用处补进图里：不是每次调用重新求值。所以它不能读同一个声明的 `with` 形参（`WithDefaultNotConstant`），也不能是运行期才算出来的值；类型不合是 `WithDefaultWrongType`。
- **有默认值的形参之后的形参也必须有默认值**（`WithParameterAfterDefault`），这样按位置给出时不会出现"后面有值、前面没有"的洞。
- **按名字的实参写在按位置的之后**，写法与结构体字面量一致：`f<rounds: 16>`、`f<strict: true>`。名字不是该函数的 `with` 形参是 `WithArgumentUnknown`，同一个形参给两次是 `WithArgumentDuplicate`，漏掉没有默认值的形参是 `WithArgumentMissing`。按名字的实参只能用在调用里；`f<rounds: 8>` 作函数值时按顺序绑定它给出的实参，不应用默认值。
- **函数值不携带默认值**：`let g = repeat` 之后，`g` 的 `with` 形参都要自己给。默认值属于声明，不属于类型。

### 7.4.3 重载

同一个块里同名而形参类型不同的函数是重载，各有自己的子图。调用取形参接受实参、`when` 条件也成立的那一个；这样的候选不止一个时报 `SemanticDiag::AmbiguousCall`，按声明顺序取舍不是规则（设计原则 4.4、5.1）。

```cml
func show(x: int) => string { return 'int ' + string(x) }
func show(x: string) => string { return 'string ' + x }

func main() sync {
    println(show(1), show('a'))
}
```

```text
int 1 string a
```

- 形参类型完全相同的第二个同名函数是 `SemanticDiag::Redeclaration`（返回类型与形参名不参与区分），除非**两条声明都写了 `when` 且两条条件互斥**：那样它们是重载，各覆盖一族类型（设计原则 4.4：同名声明按 `when` 互斥分臂就是重载，`signaturesCanAgree` 忽略 `when` 是缺陷）。互斥是逐个类型求出来的：对编译器登记的类型（各种标量类型，以及数组、元组、函数、结构体各一个样本）分别把条件里的类型变量绑成该类型、各求两条条件，**有一个类型同时满足两条**就是重叠，报 `SemanticDiag::WhenDeclarationOverlap`，消息指出那个类型与两条声明（各连同自己的条件）。条件里有不能在编译期求值的部分（求不出）时按旧规则拒绝，不当成互斥。这条检查对所有带 `when` 的同名重载一视同仁，不是 `#impl` 声明的特例。
- 泛型函数不能与其他函数同名。
- 代表一组重载的名字不能当值用（[6.9](06_expressions.md#69-lambda-与函数类型)）。

### 7.4.4 修饰符

| 修饰符 | 含义 |
|---|---|
| `sync` | 函数体是同步块（[4.3.3](04_execution_model.md#433-函数体的-sync函数修饰符)） |

没有别的修饰符。C++ 实现的函数写成无函数体的 `export func` 声明（[6.4](../design-principles.cn.md)），C++ 提供的值是同一条规则，写成不带右边的 `export let inf: float`：它是 C++ 模块以 `inf` 为名登记的那个值，类型与登记的不一致是 `SemanticDiag::NativeValueMismatch`，没有这个名字的值是 `SemanticDiag::NativeValueNotLoaded`；只在模块内使用的辅助函数写成不导出的 `func`：`func` 本身就是模块私有。

`#macro` 不是修饰符，是写在函数声明前的标准标签（[4.5](04_execution_model.md#45-macro-函数)）。

### 7.4.5 运算符重载

```
func operator 运算符(形参) => 返回类型 { 语句 }
```

（写法暂定。）运算符是函数的调用（`a + b` 是 `__add__(a, b)`，[2.4](02_lexical.md#24-关键字)），程序可以为自己的类型添加这些函数的重载：

```cml
type Vec = { x: float, y: float }
type Mask = { bits: int }

func operator +(a: Vec, b: Vec) => Vec { return { x: a.x + b.x, y: a.y + b.y } }
func operator -(a: Vec) => Vec { return { x: 0.0 - a.x, y: 0.0 - a.y } }    // 一元
func operator *(k: float, v: Vec) => Vec { return { x: k * v.x, y: k * v.y } }
func operator [](v: Vec, i: int) => float { return if i == 0 then v.x else v.y }
func operator &(a: Mask, b: Mask) => Mask { return { bits: a.bits * b.bits } }

func main() sync {
    let v: Vec = { x: 1.0, y: 2.0 }
    var acc: Vec = { x: 0.0, y: 0.0 }
    acc += v                         // acc = acc + v
    let w = 2.0 * (v + acc)
    println(w.x, w[1], (-v).x, 1 + 2)
}
```

```text
4.0 8.0 -1.0 3
```

- **可以重载的**：二元的 `+` `-` `*` `/` `%` `^` `@` `==` `===` `<` `<=` `>` `>=` `&` `|`，下标 `[]`（被取下标的值与至少一个下标），遍历 `for`（被遍历的值，一个形参），一元的 `-` `!` `~`。`-` 有一个形参是取负，两个是减法。
- **重载 `==` 即得到 `!=`，重载 `===` 即得到 `!==`**（设计原则 4.2、4.3）：用到这些重载的 `a != b` 就是 `!(a == b)`，`a !== b` 就是 `!(a === b)`，两者不会不一致；`==` 的重载要返回 `bool`，否则在用到 `!=` 的地方是 `SemanticDiag::OperatorOverloadInvalid`。`!=`、`!==` 本身不能单独重载（`SemanticDiag::OperatorNotOverloadable`）。
- **不能重载的**：`&&`、`||`（分支）、`??`、`!!`（对空值与错误的分支）、`->`（把值交给函数，并传递空值与错误）、`..`、`as`、赋值、`!=`（跟随 `==`）、`!==`（跟随 `===`）。写了是 `SemanticDiag::OperatorNotOverloadable`，诊断给出原因。复合赋值没有自己的重载：`a += b` 就是 `a = a + b`，跟随 `+` 的重载。
- 运算符的形参个数不对、带 `with` 形参或 `var` 形参，是 `SemanticDiag::OperatorOverloadInvalid`。泛型的重载把类型参数写在运算符名字后的 `::<…>` 里（`func operator +::<T>(a: T[], b: T[]): T[]`），不写在形参类型里。
- **各层的重载合成一组。** 其他名字只取最近的一层（局部 > 本模块 > 导入的 > 内建），运算符例外（设计原则 10.2）：本模块的、导入的模块导出的、内建的与 C++ 模块的重载是同一组，一次调用取接受这些操作数的那一个。
- **更具体的重载优先**（设计原则 4.3）。“更具体”的定义：一个程序的重载，形参类型恰好就是操作数的类型（不经装入 `T?`、`T!`），而其他接受这些操作数的都只是把它们当作某一族类型中的一员——内建或 C++ 模块中按类型规则接受多种类型的算子（数组、元组、结构体的按内容比较，张量上的运算），或泛型的重载——这时调用取这个程序的重载。于是结构体可以有自己的相等：`func operator ==(a: V, b: V): bool` 让 `p == q`（`p`、`q` 是 `V`）调用它，而不是按内容比较；其他结构体类型仍按内容比较。内建算子中为恰好这些类型声明的（`int + int`、`float == float`）与之同样具体：声明这样的重载是 `SemanticDiag::OperatorOverloadConflict`。
- 除此之外有两个都接受时是 `SemanticDiag::AmbiguousCall`，诊断列出它们（两个泛型的重载、两个模块为同样的形参类型各给一个）；同一模块里形参类型相同的两个重载是 `SemanticDiag::Redeclaration`（两条都写了 `when` 且条件互斥时它们是分臂的重载，见 [7.4.3](#743-重载)）。普通调用与部分应用（`f<w>` 作值）遇到同一遍里有多个候选时也报这个诊断。
- **导出**：`export func operator +(...)`。导入一个模块（`import { V } from m`，或 `import m`）就带来它导出的全部运算符重载，与 C++ 模块的运算符一样，不必也不能按名字导入。
- **命名空间块里声明的运算符属于模块**（设计原则 4.3）：它的名字不带命名空间（运算符没有可以限定的名字），与写在模块顶层的一样导出、一样参与重载；它的签名与函数体在所在的块里查找名字，可以不带前缀使用同一块里的类型。
- **遍历是一个可重载的运算符**（设计原则 4.3）：`for x in c` 调用 `c` 的类型的 `for` 重载，落到算子组 `__iter__`，与 `c[i]` 落到 `__idx__` 是同一机制，因此写成 `func operator for(r: Range) => int..`。它的返回类型必须是流（`T..`），否则是 `SemanticDiag::OperatorOverloadInvalid`：`for` 一轮一轮读的就是它交出的值。`for` 是保留字，所以它是唯一一个以单词、而不是以标点写的运算符。
- 运算符的重载在图上就是一次普通的函数调用。`__x__` 形式的名字仍是保留的，程序不直接写。

## 7.5 泛型函数

泛型函数的类型参数在函数头声明，写在函数名后的 `::<…>` 里。函数名后有 `::<…>` 就是泛型，没有就不是。

```cml
func first::<T>(xs: T[]) => T {
    return xs[0]
}

func pick::<T>(c: bool, a: T, b: T) => T {
    return if c then a else b
}

func my_map::<T, U>(xs: T[], f: (x: T) => U) => U[] {
    return xs->map<f>
}

func main() sync {
    println(first([1, 2, 3]), first(['a', 'b']))
    println(pick(false, 1.5, 2.5))
    println(my_map([1, 2, 3], func (x: int) => string { string(x) + '!' }))
}
```

```text
1 a
2.5
[1!, 2!, 3!]
```

- 泛型函数是一张**子图模板**。每用一组具体类型调用，就实例化出一张类型全部具体的子图（同一组类型只实例化一次；`std::rgir` 里可以看到名为 `first<int>`、`first<string>` 的子图）。图上只有具体类型，运行时不需要类型信息。
- **类型变量从实参得到类型。** 每个实参按它所在形参的类型与形参统一；实参什么都没说时（是 `null`，或是一个自己还在等类型的泛型函数），取它在别处出现的位置上的类型。所有实参给出的约束收集完再检查：每个形参按代入后的类型检查，不做隐式转换（值进入 `T?`/`T!` 形参除外，见 [3.4](03_data_model.md)）。`pick(true, 1, 2.5)` 是错误（`T` 已绑定为 `int`）；定不下来的变量是编译期错误，诊断指出是哪一个。
- 函数头声明的名字可以在签名的任何类型位置上写：数组元素、元组元素、结构体字段、函数类型的形参与返回值、`T?`/`T!` 的内层、`Map`/`Set` 与类型函数的实参。不能作为模块类型的实参。
- 只有函数头声明的名字才是类型变量。形参类型里一个不指向任何类型、也没有在函数头声明的名字是未知类型错误（`SemanticDiag::UnresolvedTypeReference`），不会被自动绑定。同一个名字在函数头声明两次是 `SemanticDiag::TypeVariableRedeclared`；声明了却不在签名里写是警告 `SemanticDiag::TypeVariableUnused`，声明仍然可用。函数头声明的名字与已有类型同名时，在这个函数里它是类型参数：头部的声明优先。
- 只出现在返回类型中的变量由期望类型推出：`let xs: int[] = empty()`、已知形参类型的位置、声明的返回位置。没有足够上下文时写显式类型实参：`empty::<int>()`。类型实参按函数头里变量声明的顺序给出，也可以按名字给出，不依赖位置：`pair::<A: int, B: string>(...)`。同一处要么全按位置、要么全按名字，不能混写；按名字时每个类型变量都要给出，名字写错或重复是编译错误；内建算子（`tree`、`json::decode_as` 等）只接受按位置。类型实参只在编译期参与实例化；`f<w>` 继续表示值上下文参数，合用时为 `f::<T><w>(x)`。显式实例也可以作函数值：`let f = id::<int>`。
- **函数体在实例化时检查。** 函数体里的类型错误在实例化时报告，诊断给出错误在函数体里的位置，并指出是哪个实例、由哪一处调用实例化的。从未被调用的泛型函数不会被检查。
- 递归的泛型函数可以用（要写出返回类型）。每次递归都换成更大类型的函数无法终止实例化，嵌套到 8 层时报错。
- 函数体里可以用 `T`：lambda 的形参类型、`let z: T = 0`、`e as T`。
- **导出**：泛型函数可以 `export`，别的模块 `import` 之后照常调用（也可以写限定名 `lib::f(x)`）。导出的是模板；全程序每组类型只有一个实例，不论哪个模块调用它。函数体里的名字在声明它的模块里解析，所以可以使用那个模块里没有导出的函数、别的泛型函数、它自己的导入和它顶层的值。

`with` 形参的类型同样可以使用函数头声明的名字：

```cml
with <f: (acc: U, x: T) => U, init: U>
func my_fold::<T, U>(xs: T[]) => U {
    return xs->fold<f, init>
}

func main() sync {
    println(['a', 'bb']->my_fold<func (acc: int, s: string) { acc + len(s) }, 0>)
}
```

```text
3
```

**泛型函数可以出现在任何期望一个函数的位置**，包括传给另一个泛型函数。编译器把它的实例化延迟到类型变量能从上下文确定时；延迟只发生在编译期，图上只有具体的实例。

```cml
func apply::<T, U>(f: (x: T) => U, x: T) => U { return f(x) }
func id::<A>(x: A) => A { return x }
func pair::<A>(x: A) => (A, A) { return (x, x) }

func main() sync {
    println(apply(id, 3), apply(pair, 'a'))   // T 来自 3：id 实例化为 id<int>，于是 U = int
    println([[1, 2], [3, 4]]->map<pair>)      // 交给内建的高阶算子
    let f: (x: int) => int = id               // 写出的类型决定实例
    println(f(4))
}
```

```text
3 (a, a)
[([1, 2], [1, 2]), ([3, 4], [3, 4])]
4
```

- 一个泛型函数名本身也是值：`let g = id` 直接绑定它，不固定类型参数；`g(1)` 与 `g("a")` 分别在应用处取 `id<int>` 与 `id<string>`。泛型函数类型（`type Id = <T>(x: T) => T`；带条件的如 `type Pass = <F>(f: F) => F! when is_function::<F>()`）把类型参数留在类型里；绑定 `let h: Id = id` 或把值交给 `p: Pass` 的泛型接收者，等应用处的类型实参定下变量才实例化。`with` 实参可绑在值上（`let p = choose<pick: false>`）；没有默认值又没绑定的 `with` 形参不能作值。
- 应用处可以是：另一个函数的形参（函数类型）、泛型函数的其他实参、泛型函数类型（绑定的标注或接收者的形参类型）、声明的具体函数类型（`let f: (x: int) => int = id`）、声明的返回类型（`return id`）、内建的高阶算子（`map`、`filter`、`fold` 等）。内建算子的类型规则是 C++ 代码，说不出“期望哪个函数”，编译器用其余实参的元素类型去试，取算子接受的那个实例。`when` 在应用处检查，绑定泛型函数值时不检查。
- 确定不了是编译期错误 `SemanticDiag::GenericFunctionAsValue`（或作为实参时的 `SemanticDiag::GenericArgumentsMismatch`），指出哪个变量定不下来：`println(id)` 没有期望的函数类型；`apply(id, id)` 两个实参互相等对方。泛型函数值组成的数组是编译期的模板清单（`let passes = [opt::inline<growth_budget: 0>, opt::fold, opt::cse]`）：常量下标取出的（`passes[1]`）就是那个模板本身，连同它绑定的 `with` 实参，应用时按普通泛型调用定类型；`static for`/`static loop` 逐轮展开取出的也是同一个常量下标的取法（`for i in indices passes` 的 `passes[i]`）。从运行期才知道的下标取值，应用处不知道是哪个模板，是编译期错误 `SemanticDiag::GenericFunctionContainerAccess`：改写成按值的分支，每支的模板就确定了。这样的容器不是运行期的值：整体读出（`len(passes)`）、放进另一个容器、写进 `var` 或捕获进函数都在 `GenericFunctionContainerAccess` 里被拒绝（`docs/design/release/types/generics.cn.md` 5.4、5.5）。
- 导入的泛型函数同样可以作值（`xss->map<reverse>`，`reverse` 来自 `array` 模块）。

**剩余参数（rest parameter）**：函数声明的最后一个形参可以写 `...ts`，它没有类型，代表调用时剩下的全部实参。调用点写出的固定实参依次绑定到固定形参，其余实参按顺序成为 `ts` 的元素；`ts` 是编译期已知的元组，可以用 `indices ts`、`ts.[j]` 和 `...ts`。

```cml
func sum(...ts) => int {
    return (static loop acc = 0 for j in indices ts do acc + ts.[j])->last
}

func main() sync {
    println(sum(1, 2, 3))
    println(sum(...(4, 5)))
}
```

```text
6
9
```

- **调用在编译期展开。** 带剩余参数的函数没有运行时的参数个数，因此不为它建实例图，也不生成调用结点；每个直接调用都把函数体展开在调用者的图里，固定形参绑定到实参结点，`ts` 绑定到剩下的结点。`ts` 可以是 0 个元素。
- **`ts` 是编译期元组，不是值。** 它只有三种用法：`indices ts` 取位置表、`ts.[j]` 取一个元素、`...ts` 把元素展开成实参。三种用法都不为 `ts` 建 `FILL`，也不为元素建 `ACCS`。把 `ts` 本身放到需要运行期值的位置（打印、返回、赋给变量、作为普通实参）报 `SemanticDiag::StaticTupleEscapes`，不会悄悄物化成一个运行期元组；需要运行期元组时写元组字面量 `(a, b)`。
- **剩余实参**写作 `...e`，且必须是调用实参表的最后一项。`e` 必须是编译期元组：元组字面量、元组推导式，或外层剩余函数的 `...ts`。运行时的元组值没有固定个数，是 `SemanticDiag::RestArgumentNotTuple`；`...e` 后面还有实参是 `SemanticDiag::RestArgumentNotLast`。
- 剩余形参必须在最后（`SemanticDiag::RestParameterNotLast`），不能写类型（`SemanticDiag::RestParameterTypeNotSupported`），只能出现在函数声明和函数类型里（lambda 和规则里写 `...` 是语法错误）。
- **同一个写法也用在 `with` 参数和函数类型上。** `with <...args>` 表示 `with` 实参在固定的几个之后还可以再给任意多个、任意类型，写成 `with <...args: T>` 则每一个都是 `T`（类型写的是包自己的实参，普通形参的规则往外一层）；`(...A) => R` 是形参表不限的函数类型，任何结果类型合适的函数都能放进去。包对带函数体的函数与对没有函数体的声明是**同一条规则**（原则 4.4、5.6），`with <...args>` 两处都能写：没有函数体的那种声明一个由 C++ 实现的算子（`format`、`print` 就是这样在标准库的 `prelude.cml` 里声明自己的形状），带函数体的那种就是普通函数。固定形参少给实参是 `SemanticDiag::RestArgumentsMismatch`。带函数体的函数里，包和 `ts` 一样是编译期元组：`ws.[j]` 取一个、`indices ws` 取位置表、`...ws` 把元素展开成实参（`f<...ws>(...xs)` 就这样把包转给另一个函数的包）；固定形参写在包前面（`with <w: float, ...rest>`）时，`w` 拿前几个、`rest` 拿剩下的。**lambda 也一样写**：`<...ws> (...xs) => …`（原则 §5，作者裁定 2026-11-03 13:50），解析、GCT 与签名补全走 `func` 的同一条路。区别只在于 lambda 是一个**值**，签名里不留个数未知的包：它站在一个已知函数类型的位置上时，补全把这个包**绑成位置的那份 `with` 列表**（与 `...xs` 从期望类型补全是同一条规则），体里的 `ws` 就是那份值的编译期元组；不在有任何期望类型的位上写 `with` 包报 `SemanticDiag::LambdaParameterWithoutType`。
- 带剩余参数的函数**不是值**：不能赋给变量、作为实参或导出后当函数值用（`SemanticDiag::RestFunctionNeedsExpansion`），只能直接调用。调用可以跨模块：函数体仍然在声明它的模块里解析（和泛型实例一样），展开在调用者的图里；函数体里用到声明模块的顶层**值**时，那个值在调用者的图里没有结点，会报 `SemanticDiag::RestFunctionNeedsExpansion`，函数和它自己的实参不受影响。
- `with` 实参命名泛型函数或一组重载时（`tree_map<twice>`、`tree_map<bump>`），调用在被调函数里按每处调用的实参类型解析它；这要求被调函数带剩余参数（实例在调用点展开），普通的泛型函数仍按参数类型选定一个函数值。

**常量值参数（`constas`）**：任何形参都可以写成 `constas n: int`，普通形参与 `with` 形参一样（`with <constas k: int>`，调用写 `f<4>(x)`），它的值在编译期已知，是声明身份的一部分，而不是运行时的实参。形参能否进入类型只看它是不是 `constas`，与写在 `with` 还是普通参数里无关：`with` 只是调用时的写法（设计原则 4.4）。

```cml
func total(constas n: int, x: float[n]) => float {
    return loop acc = 0.0 for v in x do acc + v
}

func main() sync {
    println(total(3, [1.0, 2.0, 3.0]))
    println(total(5, [1.0, 2.0, 3.0, 4.0, 5.0]))
}
```

```text
6.0
15.0
```

- **值进入实例键。** 每个不同的常量值实例化出一张子图（`total<3>`、`total<5>`），同一组类型和值只实例化一次；值与类型合起来才是键，只差一个字符串也是两个实例（`label<"w">`、`label<"h">`）。
- **任意个、任意位置。** 一个声明可以有多个 `constas` 形参，位置在普通形参之间任意；调用把值写在它所在的位置（`place(1, 2)` 给 `x = 1`、`n = 2`），也可以按名字写（`place(x: 1, n: 2)`）：值形参有名字、有位置，命名实参到得了它。每个值各自进入实例键。
- **可以写默认值。** `constas` 形参和其他形参一样可以写默认值（`func f(x: int, constas n: int = 1)`、`with <constas k: int = 2>`）：调用不写这个位置，值就是声明里的那个常量，与普通形参的默认值同一条规则（设计原则 4.4）。默认值本身是编译期常量，所以它同样进入实例键。
- **类型不止 `int`。** `string`、`int`、`float`、`bool` 等有编译期常量的类型都可以；值必须与形参类型相容。类型要写出来（`SemanticDiag::ConstasTypeRequired`）。`enum` 成员目前还不能作为编译期值传递（`SemanticDiag::ConstasValueNotConstant`），要等 `enum` 值有了编译期表示。
- **值由函数体读取。** `n` 在实例体里是一个编译期常量：可以当类型里的具名维度（`f32[n]`），可以当字段名（`t.[n]`），也可以当普通值用于算术、条件、打印。它不需要被任何类型读到：只有函数体读它也是合法的。
- **不是运行时参数。** 调用点要给出常量，但它不进入调用结点：实例的形参表里没有 `n`，调用只传其余的实参（`total(3, xs)` 的调用只有一个实参 `xs`）。
- **值可以转手。** 一个 `constas` 值可以传给另一个 `constas` 参数，也可以来自 `static for` 绑定的字段名、`indices` 的位置这类编译期名字。`func columnOf(constas n: string, ...ts) { return column(n, ...ts) }` 合法：`tree_map` 正是这样把字段名和树一起交给 `column`。
- **和剩余参数一起用。** `func column(constas n: string, ...ts)` 合法：值在展开前绑定，`ts` 得到剩下的实参。设计稿 3.1.1 的 `column` 今天可以写成

  ```cml
  func column(constas n: string, ...ts) => (int, int) {
      return ( static for j in indices ts do ts.[j].[n] )
  }
  ```

  两个只差字符串的调用是两张图，各自取 `n` 命名的字段。
- **结果类型可以在调用点由值决定。** 一个声明的结果类型可以写它自己的值形参（`func make::<T>(value: T, constas pair: bool = true) => ShapeOf<T, const pair>`）：应用等调用给出值，`make(1.0, true)`、`make(1.0, false)` 与 `make(1.0)`（默认值）是结果类型不同的调用（设计原则 5.4、5.6）。值只能经 `constas` 形参进入类型，与类型声明里的值实参同一条规则；结果类型里写的名字就是这个声明的值形参，不是外层维度名。
- 带 `constas` 参数的声明**没有函数值**：常量必须在写调用时给出，不能赋给变量或作为实参传走（`SemanticDiag::ConstasFunctionNeedsCall`）。无体声明（C++ 算子的声明）同样可以带 `constas`：形状由参数在类型里算出，这些参数因此只能是编译期常量。
- 值必须是编译期常量（`SemanticDiag::ConstasValueNotConstant`）：运行期的值不行，因为它要选实例。目前常量可以是字面量、另一个 `constas` 值、`static for` 的 `n` 和 `indices` 的 `j` 这类编译期名字，以及一个纯函数在所有实参都是编译期常量时的调用（`label(first_field::<S>())`），编译期把它折叠成那个值；读不出来的调用按自己的名字拒绝（`SemanticDiag::FoldCallNotEvaluable`，其余 `FoldCall*` 诊断说明原因）。
- `n` 只在实例体里绑定。具名维度写在形参的声明类型里（`x: f32[n]`）；函数体里的类型位置按"维度名由形参类型里第一次出现的那个绑定"来读，`let z: f32[n]` 在那里没有把实例的 `n` 带进来（`SemanticDiag::DimensionNameNotBound`）。

**目前的限制**：泛型函数不能加标注；带上下文实参的泛型函数（`f<w>`）不能作值；带 `constas` 参数的函数不能作值，也不能和无体声明组合，`enum` 值还不能作为 `constas` 实参。设计稿 3.1.1 的 `column(constas n, ts)` 省写了类型，今天要写成 `column(constas n: string, ...ts)`。

## 7.6 标注

函数声明之前可以写 `@名字` 或 `@名字<with 实参>`。标注是一个接受函数、返回函数的函数；声明的名字绑定到标注返回的那个函数上。

```cml
with <n: int>
func times(f: (x: int) => int) => (x: int) => int {
    return func (x: int) => int { f(x) * n }
}

@times<3>
func inc(x: int) => int { return x + 1 }

func main() sync {
    println(inc(1))        // (1 + 1) * 3
}
```

```text
6
```

对带标注的函数的调用按标注返回的那个函数的形参检查。带标注的函数可以参与重载。

标注也可以写在块之前。这时块是一个没有形参的函数，交给标注，标注返回的函数就在写下块的地方被调用。除此之外，块的行为与不带标注时相同：块里的名字在块后不可见，块里的 `return` 给出块的值；块的值没有被使用时，其中的语句按不带标注的块那样执行（[7.8](#78-块)）。

```cml
func doubled(f: () => int) => () => int {
    return func () { f() * 2 }
}

func next_doubled(x: int) => int {
    @doubled
    {
        return x + 1
    }
}

func main() sync {
    println(next_doubled(4))    // (4 + 1) * 2
}
```

```text
10
```

### 7.6.1 类型装饰器

类型声明之前也可以写标注，不过这里它是**类型函数**：类型装饰器把声明定义的类型 T₀ 作为类型函数最后一个类型实参（设计原则 9.1）：

`@D type T = E` 即 `type T = D<T₀>`，其中 T₀ 是 `E` 声明的类型。

装饰器自己可以写实参，写在尖括号里，排在 T₀ 前面：`@D<a, b> type T = E` 即 `type T = D<a, b, T₀>`。尖括号里的实参按类型函数的普通实参读：类型实参照写，`const` 的值实参也照写；`@D` 只给 T₀。函数装饰器小写，类型装饰器大写。旧写法 `@D(...)` 仍在标注处拒绝，并指向 `@D<...>`。

泛型声明按实例装饰：`@D type T<X> = E` 即 `type T<X> = D<T₀<X>>`，其中 T₀<X> 是声明体 `E` 把参数当作类型变量得到的类型；`T<int>` 与 `T<string>` 各自得到自己的装饰结果。这里没有高阶类型函数：D 的实参是类型，不是类型构造器本身。

结构体和枚举声明右侧的 T₀ 是声明所声明的具名类型，身份是模块和名字。`@D type Point = { x: int, y: int }` 中，D 收到具名的 `Point` 类型；D 原样返回它时，`Point` 就是这个具名类型，字段仍属于它；D 返回别的类型时，`Point` 成为那个类型的别名（按类型结构比较），声明的字段或变体仍属于具名的 T₀。

```cml
type Pair<T> = (T, T)
type Triple<T> = (T, T, T)

@Triple
@Pair
type Nested = int

func main() sync {
    let n: Nested = ((1, 2), (3, 4), (5, 6))
    println(n.0.1)    // 2
}
```

```text
2
```

装饰器一行一个，自下而上依次作用：`@A @B type T = E` 即 `type T = A<B<T₀>>`；顺序有意义，是类型函数的组合。带实参的装饰器同样自下而上：`@A<a> @B<b> type T = E` 即 `type T = A<a, B<b, T₀>>`。

### 7.6.2 数值许可标签

数值许可是标签（设计原则 7.2、7.5）：写在函数声明或块之前的 `#reassociate`、`#contract` 等，授予那段代码改变浮点结果的许可。它们不是函数的标注：不改变函数的值，只放宽规范算法（[3.2.1](03_data_model.md#321-浮点的数值契约)）。

`reassociate` 与 `contract` 是 7.3 的默认许可，不写标签也允许，写出来只是把它写明；其余许可都要写标签才生效。`#strict`（7.4）相反：它让那段代码按规范算法逐位计算，不使用任何许可，默认许可也一并撤销。

| 标签 | 授予 | 默认 |
|---|---|---|
| `#reassociate` | 改变归约（一串加、乘，`sum`、矩阵乘的内积）的次序或结合方式 | 允许 |
| `#contract` | 把一次乘与一次加收缩为一次乘加融合 | 允许 |
| `#approx_math` | 使用近似的数学函数（包括近似的除法与开方） | 不允许，要写明 |
| `#change_precision` | 降低或提高输入或累加的精度（如 TF32、bf16，或用 f64 累加 f32） | 不允许，要写明 |
| `#finite_math` | 假设没有 NaN、没有无穷、不区分零的符号、次正规数可以当作零；四项也可以分开写：`#no_nans`、`#no_infs`、`#no_signed_zeros`、`#flush_subnormals` | 不允许，要写明 |
| `#nondeterministic` | 允许结果随调度变化的做法（如浮点原子加） | 不允许，要写明 |

```cml
import { sqrt } from math

#[reassociate, contract]
func dot(a: float, b: float, c: float, d: float) => float {
    return a * b + c * d          // 可以求值为 fma(a, b, c * d)
}

func norm(x: float, y: float) => float {
    let s = x * x
    #approx_math
    {
        return sqrt(s + y * y)    // 块里的代码可以用近似的开方
    }
}

#strict
func canonical(x: float, y: float) => float {
    return x * y + 1.0            // 规范算法：没有默认许可，也不使用任何许可
}
```

- **作用范围是写下它的那段代码**：函数体或块，以及词法上嵌在其中的分支臂、循环体与 lambda。块上的许可与外面函数上的合起来。
- **被调用的函数不继承**：`dot` 调用的函数仍按规范算法，除非它自己写了许可标签。内联之后各节点仍带各自的许可。
- **`#strict` 撤销一切**：它标记的函数或块（连同其中的分支臂、循环体与 lambda）的有效许可为空集——默认的 `reassociate`、`contract` 不再可用，内层写下的许可也不生效。外层与内层同时写着时，`#strict` 优先。
- **许可只是允许，不是要求**。CPU 后端（`std::nvm`、`std::fvm`、`std::jit`、`std::prl`、`std::cpp`）总是给出规范结果；以后的后端（如 Tiles）可以在有许可的节点上用别的算法。`std::opt` 默认使用 7.3 的默认许可，`std::opt safe_fp=true` 按 `#strict` 一样的策略工作。
- 没有模块级的默认许可，也没有命令行或流水线开关；后端的入口（如 `tiles::run`）不接受许可。
- 许可记在图的每个节点上，`std::rgir`、`std::gir` 在有许可的节点上显示 `numeric="..."`；`#strict` 是代码上的标签，出现在节点的 `attrs="strict"` 里。公共子表达式合并与张量的融合不把许可不同的节点合在一起。

### 7.6.3 标签：`#`

`#` 开始一个**标签**（设计原则 6.2）；文件第一行的 `#!` 到行末被忽略。标签保持源码里写的那个名字，并且**不进值的命名空间**（语言作者 2026-10-30）：同名的函数、类型或值与标签互不占用，`#名字` 只找标签；标签名写在值的位置上不是值（`SemanticDiag::TagNameAsValue`），要一个值就得自己声明一个。标签在本模块声明、按名字导入、或用 `模块::标签` 限定，与导入一个函数是同一种写法。

标签在模块顶层声明，`on` 之后是它可以写的位置：

```cml
export tag kernel on nodes                  // 写在块、函数或类型之前，属于其中的节点
export tag fast on func, nodes              // 也属于函数的声明
export tag width(w: int) on type, field     // 带参数，参数是编译期值
export tag vjp::<F>(rule: F) on func when is_function::<F>()   // 形参是函数：实参是一个函数，事实还原成那个函数
tag finite = [kernel, fast]                 // 标签组：成员一起生效
```

位置有 `func`（函数声明）、`type`（类型声明）、`field`（结构体字段）、`nodes`（区域内写下的节点）与 `param`（保留）。程序不得声明与核心许可（以及 `finite_math`、`strict`）同名的标签（如 `tag reassociate`）：那样的名字始终指核心的标签，声明永远读不到，`SemanticDiag::TagShadowsPermission` 在声明处拒绝。

语言核心自带一组**数值许可标签**（设计原则 7.2），不必导入，写在 `on nodes`：`reassociate`、`contract`、`approx_math`、`change_precision`、`no_nans`、`no_infs`、`no_signed_zeros`、`flush_subnormals`、`nondeterministic`（允许结果随调度变化，如浮点原子加），以及把它们前四项合在一起的组 `finite_math`；`strict`（7.4）也是核心的标签，写在 `on func, nodes`。`#contract` 落在节点的许可列上（dump 里的 `numeric="..."`），`#strict` 落在节点的属性集里（`attrs="strict"`），读者通过同一个查询（`camel/core/tags.h` 的 `permissionsOf` / `effectivePermissions`）取得许可：`effectivePermissions` 对 `#strict` 返回空集。默认值见 7.3：`reassociate` 与 `contract` 本来就允许，其余要写明才生效。

规则的声明之前可以写 `#requires(许可, ...)`：实参是许可名、核心的组 `finite_math`，或本模块用 `tag 名字 = [许可, ...]` 声明的组（成员递归展开，组名等于其中各许可的并集）。规则只在节点所在的数值策略满足这些许可时才被应用（[46 规则](../technical/46_rules.md)）。要求写成普通的标签、写成未声明的名字，或者在规则之外写 `#requires`，都是定位到该处的错误，不会静默放过。

`#` 有三种写法，可以写在函数、类型声明、结构体字段或块之前：

<!-- camel-snippet: fragment: the three tag forms are illustrative; width is a tag a module declares, and the bodies are elided -->

```cml
#kernel
func matmul(a: T, b: T) => T { ... }
```

<!-- camel-snippet: fragment: the tag forms are illustrative; width is a tag a module declares -->

```cml
#width(32)
type Packed = {
    #width(8) a: int,
    b: int,
}

func main() {
    #fast
    {
        // 块里的节点带着 fast
    }
}
```

`#name`、`#name(实参)` 与 `#[a, b(v)]`（标签组）。标签的参数是编译期值：字面量、顶层常量或函数名。实参必须是声明的形参类型所指的那种常量——`int`、`float`、`bool`、`string`，或者函数（形参写成满足 `is_function` 的类型参数，或具体的函数类型）；浮点实参按位记为 real 属性，`1.5` 就打印为 `1.5`。写到声明没有列出的位置是错误，位置在标签上。参数个数与声明的参数不符、实参不是编译期值、实参的种别与形参声明的类型不符（`SemanticDiag::TagArgumentType`）、形参的类型标签还载不了（`SemanticDiag::TagParameterType`），也都在标签上报告。实参写成一个**声明**而不是值（标签、类型、规则、无函数体的内核）是另一种报告（`SemanticDiag::TagArgumentNotValue`）：它点名那个名字是什么——标签不是值，类型不是值，规则与内核没有形参要的那张函数图——而不是拿形参声明的类型去比一个程序自己声明的名字。

`on nodes` 的标签是**节点的属性**（`camel/core/node_attrs.h`）：写在前面的标签对那个函数体或块里写下的节点生效，与外面同名的标签按属性的合并规则累积，内层带参数的标签取内层的值。`on func`、`on type`、`on field` 的标签属于声明本身，C++ 模块用 `tag::factsOf` 一处读取（标签、许可、读者；`tag::ofDeclaration` / `tag::ofField` 仍在）；在 Camel 代码里读它们要等泛型的第一阶段。

形参也可以是一个函数：声明成类型参数，加上条件 `when is_function::<F>()`，与遍的签名 `opt::<F>(f: F): F! when is_function::<F>()` 是同一种写法；签名固定时直接写具体的函数类型 `(x: T) => R`。实参是一个函数，标签的事实就是那个函数本身（还原成那个函数），不是它的名字，也不是任何内部记号；它的签名是否合用，由读这个标签的一方在贴的位置检查。自动微分模块就是这样声明 `export tag vjp::<F>(rule: F) on func when is_function::<F>()` 的：`#vjp(rule)` 写在函数声明之前，调用这个函数时用规则而不是函数体的导数（[26 自动微分](../technical/26_autodiff_as_graph_rewrite.md)）。

**`#impl(f)`：Camel 函数体是语义，原生内核是执行**（设计原则 10.4）。它写在带函数体的函数声明之前：

<!-- camel-snippet: fragment: an excerpt of a module that implements its kernel; a program of its own may not declare another module's operator as its kernel -->

```cml
func add_kernel(a: int, b: int) => int from 'std:op/add_l'   // 本模块的无体声明，内核

#impl(add_kernel)
export func add(a: int, b: int) => int {
    return a - (0 - b)                        // 语义（Camel 定义）
}
```

- 语法是 `#impl(内核名)`：一个参数，取名字而不是值，因为无体声明没有函数值可传。
- `f` 必须是**同一模块**的无体声明。按设计它是这个模块的私有声明（不导出：内核是实现细节，不是模块接口），写在函数同一个模块里。别的模块的声明（`SemanticDiag::ImplKernelForeign`）、没有声明的名字（`ImplKernelUnknown`）、带函数体的函数（`ImplKernelNotBodyless`）、以及写在无体声明自己身上的 `#impl`（`ImplOnBodylessDeclaration`）都被拒绝，`#impl` 也不能写在 lambda、类型、字段或块上（标签位置错误）。拥有 `.cmo` 的模块（`lib/tensor/tensor.cml` 之于 `tensor.cmo`）同样可以声明内核并写下定义：`.cml` 与同名 `.cmo` 是**同一个模块**，声明模块可以有函数体（设计原则 10.4：声明模块可以有函数体，`DeclarationModuleHasBody` 删除）。
- **泛型函数可以带 `#impl`**：内核是一条同样带类型参数的无体声明（`sum_kernel::<T>`），按「一个算子、按类型的执行器」在实例化时选执行器——声明里的固定规则按签名匹配，带类型参数的规则用该实例的类型求解。某个 `T` 没有执行器时，这个实例就执行函数体：函数体本来就是语义，结果相同；`std::profile` 标出它走的是哪条路（设计原则 10.4：泛型函数可以带 `#impl`）。
- **签名必须一致**：`with` 与普通参数的个数、类型和 `var` 标记相同，结果类型相同，内核没有 `constas` 参数；不一致报 `ImplSignatureMismatch`。
- **内核覆盖哪些类型，由内核声明自己的 `when` 说**（设计原则 4.4：`when` 在规则里就是「这条规则在此适用于……」；10.4）。一条带函数自身类型参数的内核声明对函数能实例化出的每个类型都求解得出，所以「它实现哪些实例」必须另外写下来：在无体声明上写 `when 条件`，条件在实例化时按该实例的实参类型求值（声明的类型参数由这些类型绑定，谓词在声明所在模块里解析）。条件为假时这条规则对这个实例不适用，重载选择去试这个内核的其他规则（固定规则仍是更具体的，设计原则 4.3）；没有一条适用时这个实例就没有执行器、执行函数体——与「某个 `T` 没有执行器」是同一条路，`std::profile` 同样标出走了哪条路。条件不能只按类型回答时（读了声明自己的 `with` 形参、不是编译期查询等）报 `WhenConditionNotConstant` 等既有诊断，不会静默当成适用。例：

  <!-- camel-snippet: fragment: the same module excerpt; the kernel names an operator of the module that implements it -->

  ```cml
  func is_armed::<T>() => bool {
      return match type T {
          case i32 => true
          case _ => false
      }
  }

  func add_kernel::<T>(a: T, b: T) => T when is_armed::<T>() from 'std:op/add_i'   // 只实现 i32 的实例

  #impl(add_kernel)
  func add::<T>(a: T, b: T) => T { return a - (0 - b) }        // int 的实例没有执行器，走函数体
  ```

  这条条件的读者就是 `#impl` 选执行器的这条路径（`Builder::declaredRuleApplies`）；无体声明在别处（普通调用解析、函数值）仍只按签名匹配，所以按 `when` 分臂的内核只有经 `#impl` 函数调用时才按臂选择：直接写内核名调用、或取它的函数值时，同名内核之间没有条件可依据。
- **同名内核声明按 `when` 分臂**：一个内核名字可以声明多次，条件互斥时它们是重载，各是一族类型的执行器（「同名声明按 `when` 互斥分臂就是重载……`array_reduce.cpp` 里的运行期 `switch (codeOf(norm))` 删除」）。按族的执行器各写一条声明即可，不必把两族写成一个并集条件，也不必在函数体里按类型分派：

  <!-- camel-snippet: fragment: the same module excerpt; the kernels name the operators of the module that implements them -->

  ```cml
  func is_armed::<T>() => bool {
      return match type T {
          case i32 => true
          case _ => false
      }
  }

  func is_f32::<T>() => bool {
      return match type T {
          case f32 => true
          case _ => false
      }
  }

  func add_kernel::<T>(a: T, b: T) => T when is_armed::<T>() from 'std:op/add_i'   // i32 的实例走 std:op/add_i

  func add_kernel::<T>(a: T, b: T) => T when is_f32::<T>() from 'std:op/add_f'   // f32 的实例走 std:op/add_f

  #impl(add_kernel)
  export func add::<T>(a: T, b: T) => T {
      return a + b                                           // 两族之外的实例走这里
  }
  ```

  按元素类型分族的数组归约写法相同：`sum_kernel::<T>(xs: T[])` 声明两条，一条 `when is_integer::<T>()`、一条 `when is_float::<T>()`，各自写本模块那个族的算子；执行器里那个运行期的元素类型 `switch` 因此删除。
  互斥检查在声明处做，规则与 [7.4.3](#743-重载) 一节所述相同：有一个类型同时满足两条是 `SemanticDiag::WhenDeclarationOverlap`，消息指出那个类型与两条声明；条件求不出时按旧规则拒绝（`SemanticDiag::NativeDeclarationOverlap`）。
- **默认不展开**：普通调用直接调用内核算子（图上是一个 `OPER`，标签是内核的 URI）。普通遍与执行器到不了函数体，函数体也不会内联进调用者；编译与执行的代价与直接调用一个原子算子相同。语义图照样建出来并保留着，只是不在普通程序可达的图里。
- **按需展开**：需要看内部的消费者取标签留下的语义图。函数值（`let g = add`、`grad(add)`）就是语义图；运行期还可以从 `Program::implBodies` 取到带 `kGraphFlagImplBody` 的图。目前还没有生产遍去展开 `#impl` 函数体，标签把这件事留给自动微分、融合、导出与规则按需去做；`test::impl` 测试遍是这条路径的演示：它从 `Program::implBodies` 读语义体、展开被标函数的体，并与去掉标签的同一段 Camel 体逐节点比较。差分测试保证内核路径与函数体路径的结果一致（有容差时在测试里写明）。

`@名字(实参)` 不是标签的写法：它按标注报告，并指出应写 `#名字`。

## 7.7 类型声明

```
export? type 名字 (<参数, ...>)? = 类型
```

```cml
type Point = { x: int, y: int }
type Signal = (int, int)
type Pred = (p: Point) => bool
```

`type` 给类型起名字；名字与它代表的类型可以互换使用。

**带参数的类型声明是类型函数。** 在类型位置上用尖括号“调用”它，得到右侧把参数替换成实参之后的类型。它在建图时求值，图上不留节点。

```cml
type Pair<T> = (T, T)
type Entry<K, V> = { key: K, value: V }
type PairList<T> = Pair<T>[]

func sum_pair(p: Pair<int>) => int { return p.0 + p.1 }

func swap::<T>(p: Pair<T>) => Pair<T> {          // 与函数头的类型参数组合
    return (p.1, p.0)
}

func key_of::<K, V>(e: Entry<K, V>) => K {
    return e.key
}

func main() sync {
    println(sum_pair((1, 2)), swap(('x', 'y')))
    println(key_of({ key: 'id', value: 7 }))
}
```

```text
3 (y, x)
id
```

- 实参按位置读：参数是类型的，实参只能是类型；参数写成 `constas n: int` 的，实参是一个编译期值，写 `const 数据`（`Buf<f32, const 4>`）。`constas` 位写成裸名字（`Buf<f32, n>`）报 `SemanticDiag::ValueWhereTypeRequired`，提示写 `const n`；类型位收到 `const` 实参报 `SemanticDiag::TypeFunctionArguments`。
- 右侧只能引用已经声明的类型，所以类型函数不能引用自身。
- 可以 `export`，在别的模块里以 `模块::Pair<int>` 使用。
- 模块类型的尖括号由该类型自己解释，实参可以是类型或 `const 数据`；数值数组的另一种拼写 `f32[2, 3]` 的尖括号由数组类型自己解释（形状实参不写 `const`：`f32[2, 3]` 报 `SemanticDiag::InvalidTypeArgument`）。

**带 `constas` 参数的类型函数**：值参数的名字在右侧出现在需要 extent 的位置，调用把值写在那一个位置上，可以写在类型参数之间的任何位置：

```cml
type Buf<T, constas n: int = 2> = T[n]
type Win<T, constas n: int, U> = (T[n], U)

func main() sync {
    let a: Buf<f32, const 4> = [1.0, 2.0, 3.0, 4.0]   // f32[4]
    let b: Buf<f32> = [1.0, 2.0]                       // 默认值：f32[2]
    let c: Win<int, const 2, f64> = ([1, 2], 0.5)      // (int[2], f64)
}
```

- 值进入类型身份，按常量相等比：`Buf<f32, const 1 + 1>` 与 `Buf<f32, const 2>` 是同一个类型，`Buf<f32, const 3>` 不是。
- 值参数可以写默认值（与普通形参同一条规则，设计原则 4.4），调用不写这个位置就用它；没有默认值的必须给（`SemanticDiag::TypeFunctionNotApplicable`），有默认值的后面不能再跟没默认值的（`SemanticDiag::ParamAfterDefault`）。
- 值是值，不是类型：`type Bad<T, constas n: int> = n` 报 `SemanticDiag::ValueWhereTypeRequired`。
- 值实参可以是外层 `constas` 参数的名字（`Buf<T, const m>`，外层声明里 `m` 是值参数）：这个名字代表的 extent 被代入类型，实例化时成为具体形状。目前值实参收字面量、它们的 `+ - * / %` 常量表达式，以及外层 `constas` 名字；值参数也只出现在右侧是类型表达式的声明里——`enum`、`struct` 与 C++ 提供的类型（声明时不写右边）没有可代入的右侧，写上值参数报 `SemanticDiag::TypeFunctionArguments`。

**C++ 模块提供的类型，声明时不写右边**，与 C++ 提供的函数不写函数体是同一条规则（设计原则 6.4、10.4）：

```text
export type Graph
export type Node<T>
```

类型是模块按这个名字登记的那一个；它的身份是模块加名字，所以别的模块里同名的类型是另一个类型，模块没有登记的名字是 `SemanticDiag::NativeTypeNotProvided`。尖括号里列出这个类型接受的实参，实参是任何类型表达式，泛型声明里的类型变量也可以：`func same::<T>(n: Node<T>): Node<T>`。类型不用字符串来命名：`type X = 'text'` 是语法错误。

类型表达式里没有类型运算：`A & B`、`A \ B`、`A + B`、`A ^ B` 这样的写法是普通的语法错误（`&`、`\`、`+`、`-`、`^` 在类型位置没有含义；它们是表达式里的运算符，所以 `x as T + U` 是 `(x as T) + U`）。`keyof` 与 `of` 不是关键字：`keyof T`、`名字 of T` 里的它们是普通的名字，写出来是语法错误。`typeof e` 是一个完整的类型，取表达式 `e` 的值的类型，在使用这个类型的位置由编译器展开；`typeof` 不能嵌在更大的类型里（`typeof(1)[]` 报 `SemanticDiag::TypeOfNotWholeType`），操作数没有值（`void`）时报 `SemanticDiag::TypeOfNotAValue`。

## 7.8 块

```
sync? { 语句 ... }
try { 语句 ... }
```

块是表达式：它的值由块里的 `return` 给出，没有 `return` 时没有值。块引入一个作用域。带 `sync` 的块按书写顺序执行**它自己直接写着的**语句（[4.3.1](04_execution_model.md#431-同步块块修饰符)）；里面的分支臂、循环体与嵌套块按它们自己的写法执行（同步块不向内继承，[设计原则 3.4](../design-principles.cn.md#34-sync-块)）。不带 `sync` 的块按依赖求值。写在块前的 `try` 让块成为它自己的子图，块里产生的故障到了块的出口变成错误值，块的值是 `T!`（[6.6.1](06_expressions.md#661-try-块)）。

块用作函数体、分支臂、lambda 体，也可以单独作语句。



