# 语句

本篇定义语句与块：表达式语句、`let` 与 `var`、赋值与路径赋值、`if` 与 `match`、块与 `return`、`sync` 块。表达式本身见 [expressions.cn.md](expressions.cn.md)；重复（`loop`、`each`）与高阶函数、错误与故障、标签与图操作各有专篇。换行怎样分隔语句见 [lexical.cn.md](lexical.cn.md) 第 1 节。

## 1. 表达式语句

任何表达式都可以作语句。在同步块里它按书写顺序执行；在同步块之外，值没有被使用的表达式不执行（原则 3.1）：求值由依赖驱动，只有被用到的节点才执行，对外部资源与句柄的写由所在区域用到，不论有没有人读它的值。

- **被求值了却没有使用的 `T!` 是警告** `UnusedFallibleValue`：同步块里的语句无论有没有东西取它的值都会执行，这个值带着的错误会无声无息地丢掉。使用它指用 `!!`、`->`、`match` 拆开、传下去，或返回它。有意丢弃写 `let _ = …`：

  ```camel
  func main() sync {
      save('a.txt')              // 警告：这个 int! 没有被使用
      let _ = save('c.txt')      // 有意丢弃：不警告
      save('d.txt') !! -1        // 被使用
  }
  ```

- **纯运算的结果没有被使用是错误** `UnusedPureResult`：一条语句是一个声明为纯的算子的调用（`xs->append<5>`、`sort(xs)`、`a + b`），而它的值没有被使用时（它不是块的最后一条语句，或块的值被丢弃），它什么也不做，因为这样的算子返回新值。诊断提示改写为重新绑定（`xs = xs->append<5>`），或使用结果、或写 `let _ = …`。没有 `else` 的 `if`，其臂给出的值也同样。

## 2. `let` 与 `var`

```
(let | var) 名字 (: 类型)? = 表达式
```

```camel
let n = 42
let ratio: float = 0.75
let names: string[] = []

func bump(start: int) => int {
    var count = start
    count = count + 1
    return count
}
```

- **必须有初值**。类型可以省略，由初值推出；写出类型时初值必须是这个类型：字面量按所写的类型解释（`let a: i32 = 3`、`let b: f32 = 1`），其他表达式必须本来就是这个类型或它接受的类型（含自动装入 `T?`、`T!`，[types.cn.md](types.cn.md) 第 6 节）。不符是 `DeclaredTypeMismatch`。
- **`let` 标记不能重新绑定的名字，`var` 标记会被重新绑定的名字，值本身不可变**（原则 3.5）。`var` 在图上不建节点：名字绑定到一个值，赋值让名字改指新值，读接到最近一次绑定的值（SSA）。所以 `let a = xs` 之后再改 `xs`，`a` 不变；语言里没有可变单元。真正可变、可共享的状态只有引用 `T&` 与外部资源。
- **`var` 的类型标注是上界**：`var xs: f32[] = [1.0, 2.0]` 之后可以绑定任何长度的 `f32` 一维数组；不写标注时名字的类型就是初值的类型，以后绑定的值都必须放得进去，所以 `var xs = [1, 2]` 之后 `xs = xs->append<3>` 是类型错误，要写 `var xs: int[] = [1, 2]`。
- **作用域**是所在的块；模块顶层也是 `let` 的作用域。`var` 只在其所在的块内；模块顶层写 `var` 是 `TopLevelVarMutable`。同一作用域里不能重复声明同一个名字（`Redeclaration`）；内层的块与 lambda 可以遮蔽外层的名字。
- **函数要改调用者的名字，形参写 `var`**，语义是"传入值、传回新值"，由调用处写回；对 `let` 的名字写回，或把 `let` 传给 `var` 形参，是编译期错误 `ImmutablePassedToVarParam`；同一次调用里两个 `var` 实参以同一个名字开头是编译错误，所以没有别名。
- **解构**：元组可以解构，也可以一次声明多个名字：

  ```camel
  let (q, r) = (7 / 2, 7 % 2)
  let a, b = 1, 'x'
  ```

  名字个数与元组成员个数不同是 `TupleUnpackingCountMismatch`。结构体解构 `let { x, y } = p` 与数组解构 `let [a, b] = xs` 不在语言里：名字位置上的 `{` 或 `[` 是语法错误，用 `p.x`、`xs[0]`。
- **`let _ = e` 有意丢弃 `e` 的值**：`_` 不绑定任何东西，同一个块里可以写任意多次，也不能读它；元组解构的名字表里也可以写 `_`（`let (x, _) = t`）。表达式与任何 `let` 的初值一样求值。
- **模块顶层只有声明**：顶层的 `let` 是全局常量，与书写顺序无关，只看依赖，成环是编译期错误（[modules.cn.md](modules.cn.md) 第 5 节）。
- 状态作为值流动是首选写法：循环携带的状态、函数接收旧状态并返回新状态、`with` 上下文参数在调用处注入。

## 3. 赋值

```
目标 = 表达式
目标 op= 表达式
```

### 3.1 `=` 与复合赋值

- **目标**是 `var` 变量（或 `var` 形参）本身，或从它出发的一条**路径**：字段、下标、任意组合——`p.x = e`、`xs[0] = e`、`m[i].f = e`、`v[i, j] = e`、`xs[0].values[1].n = e`。对 `let` 赋值是编译期错误。
- **目标不是 `var` 变量，也不是从它出发的路径**（如 `{ x: 1 }.x = 5`）是编译期错误 `AssignmentTargetNotVariable`。
- **路径赋值是对整个变量的重新绑定**：`xs[i].f = e` 给 `xs` 一个只在 `[i].f` 上不同的新值，用改好的新值整体替换 `xs`，值语义不变；图上它是一个 `put` 节点（基值、若干条编译期的路径与对应的新值，构造是基值为空的特例），同一名字上连续的路径赋值、中间无读者时合成一个节点，原地与否只由执行计划决定；`let a = xs` 之后再改 `xs`，`a` 不变。路径中的下标越界是故障。写一个 `var` 数组的一个元素不复制：它与 `xs = xs->sort` 同一套原地更新判据——值没有别的持有者时在原处进行，否则复制（原则 3.5）。
- **赋值是语句，没有值**：`x = e`、路径赋值 `x.f = e`、`r := v` 都只能单独成句，不能嵌在表达式里；要用那个值就用名字。`=` 只让名字改指新值、图上不产生节点，没有可交出的值（原则 3.5）。
- **复合赋值 `a op= b` 就是 `a = a op b`**：先算新值，再重新绑定；只要 `a = a op b` 合法，`a op= b` 就合法，不论类型是谁定义的。路径形式（`xs[0] += 1`）把新值写回那个位置。可用的类型：

  | 运算符 | 类型 |
  |---|---|
  | `+=` | 数值类型、复数、`string`（连接） |
  | `-=` `*=` `/=` `^=` | 数值类型、复数 |
  | `%=` | 整数 |
  | `&=` `\|=` | `bool`（右侧总是求值）；用户类型随 `&`、`\|` 的重载 |
  | `@=` | 由库定义 |

- **分支与循环里给外面的 `var` 赋值**，分别成为分支的结果与循环携带的状态（原则 3.5、4.3）：循环里被重新赋值的 `var` 在图上就是 `LOOP` 的一个状态，类型就是初值的类型（写了标注就按标注）；`each` 的体里给外面的 `var` 赋值是编译错误，要共享就用引用 `T&`。
- **闭包不能给外面的名字赋值**（`ClosureAssignsCapturedName`，[expressions.cn.md](expressions.cn.md) 第 6.4 节）。
- 被求导的函数里可以用 `var`，梯度需要经过一个资源时被拒绝（原则 12.1）。
- **`=` 不重载**，不随目标的类型改变含义：它只给名字一个新值，本身不产生节点、不是效应。

### 3.2 写引用：`:=` 与 `edit`

起名字、写资源、改一段再放回是三件事，各有一种写法（原则 3.5）：`=` 起名字；写资源是链上的一次访问，写成调用（`set(r, v)`）；对一份资源"读一次、改好、写一次"写 `edit` 块（块头见 [graph.cn.md](graph.cn.md) 第 5.1 节），块头 `edit d from 来源` 的来源可以是函数值、引用 `T&` 或库交出的可写句柄；块里按草稿是什么来写：草稿是值时（结构、数组、引用里的状态）改它用 `=` 与路径赋值，块尾冻结写回；草稿是句柄时（数据库事务、图草稿里的节点）对句柄调用操作（`t.set(k, v)`、`replace(n, e)`），不写成 `=`——`=` 只表示名字指向这个值，句柄不是值（图草稿的 `d.exit`、`d.ports` 是草稿自己的字段，用字段访问与路径赋值读写，见 [graph.cn.md](graph.cn.md) 第 5.2 节）。

左边是引用时，只有一句的 `edit` 可以简写为 `:=`：`r := v` 就是 `edit d from r { d = v }`。

```camel
let c = ref({ x: 1, y: 2 })
c := { x: 5, y: 6 }      // 整个写掉
c.x := 3                 // 读出、改 x、写回：一句的 edit
```

- `:=` 的根必须是引用；对普通名字写 `:=`、对引用的路径写 `=` 都是编译错误。
- 每个 `:=` 是一次访问，连着几个不合并；要几处一起改，写 `edit`。
- `:=` 是语句，没有值。
- 引用类型要支持 `edit` 与 `:=`，由它的库声明 `operator edit` 与 `operator commit`（[expressions.cn.md](expressions.cn.md) 第 9 节）。

## 4. `if` 与 `match`

### 4.1 `if`

```
if 条件 then 臂 (else 臂)?
```

`if` 是表达式，条件的类型是 `bool`，没有"真值"转换。臂可以是一个表达式，也可以是一个块（`{ … }` 或 `sync { … }`）。

```camel
func sign(x: int) => string {
    return if x > 0 then 'positive' else if x < 0 then 'negative' else 'zero'
}
```

- **两臂的类型必须相同**，或者一条臂能进入另一条的形式：一条臂是 `T`、另一条是 `null` 或没有值时，分支是 `T?`（原则 4.1）。臂的值是有期望类型的位置：整个 `if` 有期望类型时，臂里的字面量取那个类型（`let x: float = if c then 1 else 2` 的两条臂都是 `float`）。
- **没有 `else` 的 `if` 本身没有值**，只能作语句；它的臂可以是任何类型，臂给出的值被丢弃：`if debug then println('checking')` 合法。把它用作值（`let x = if debug then 1`、作实参、作 `return` 的操作数）是 `IfWithoutElseAsValue`。图上不变：一个分支加两条臂，没写的 `else` 是一条空臂。
- **收窄**：在 `if x != null then A else B` 里，`x` 在 `A` 中是 `T`；`if x == null then B else A` 同理。它与 `match x { case null => B  case v => A }` 是同一张图（原则 3.7）：

  ```camel
  func len_or_zero(s: string?) => int {
      return if s != null then len(s) else 0
  }
  ```

  规则有意做得很小：
  - 只收窄 `let` 绑定与参数，不收窄 `var`（它可能在判断与使用之间被改写，先用 `let` 绑定它的值）；
  - 只认直接的写法，两边顺序不限（`x != null`、`null != x`）：判断是整个条件，或是 `&&` 连起来的一项时，收窄 then 臂；else 臂只在整个条件是 `x == null` 时收窄；`||` 或 `!` 之下的判断不收窄；
  - 只在臂内：`if` 之后 `x` 又是 `T?`；在臂内再写 `let x = …` 是重复声明；
  - 收窄之后，臂内对 `x` 仍可写 `??` 与带 `case null` 的 `match`，它们作用于重新装回 `T?` 的值，只是空值那条臂不会走到，给警告 `KnownNotNull`。

  `a && b` 就是 `if a then b else false`，所以 `x != null && …` 的右侧、`x == null || …` 的右侧同样是这样一条臂。判断了一个名字、又在不收窄的地方把它当 `T` 用时，错误带一条说明讲明为什么没有收窄。

### 4.2 `match`

```
match 表达式 {
    case 模式 (| 模式)* (when 条件)? => 臂
    …
}
```

```camel
func kind(c: string) => string {
    return match c {
        case 'a' | 'e' | 'i' | 'o' | 'u' => 'vowel'
        case ' '                         => 'space'
        case _                           => 'other'
    }
}
```

- **被匹配的可以是任意表达式**。`case` 按书写顺序试，取第一个模式匹配且守卫为真的分支；各臂类型的统一与 `if` 相同。整个 `match` 有期望类型时，臂的值取那个类型。
- **模式**有：字面量（整数、浮点数、字符串、`true`/`false`），通配 `_`，`enum` 变体，`null`，绑定名，`error`。一个 `case` 可以用 `|` 列出多个模式，任一匹配即进入；`|` 备选里的守卫只能用每个备选里都绑定了的名字。**模式里的字面量取被匹配值的类型**（`x: f32` 时 `case 3` 的 `3` 是 `f32`；`x: int` 时 `case 5000000000` 是 `LiteralNotRepresentable`）。
- **字面量模式必须是被匹配的类型能接受的值**：对 `string` 写 `case 1` 是 `MatchCaseTypeMismatch`。
- **走不到的 `case` 给警告**：写在 `case _` 之后的是 `MatchCaseAfterWildcard`；`enum` 的变体已经列全又写 `case _`，是 `MatchWildcardRedundant`。
- **守卫 `when`**（原则 4.1）：`case p when c =>` 守卫为假就试下一个 `case`；守卫在该 `case` 的作用域里求值，可以读模式绑定的名字；守卫可能出故障时它是那条 `case` 的一部分；带守卫的 `case` 不计入穷尽性检查。`when` 写在 `=>` 之前。
- **`match` 必须有默认分支**：没有 `case _` 是 `MatchWithoutDefault`。三种情形不必写：对 `bool` 写全了 `case true` 与 `case false`；对 `T?`、`T!` 用固定模式；对 `enum` 列全了所有变体。编译器不追加程序里没有写的分支臂，图上的臂与源码里的 `case` 一一对应。
- **对 `T?` 与 `T!` 的固定模式**：被匹配的值是 `T?` 或 `T!` 时，两侧各恰好一条不带守卫的 `case`，带守卫的同侧 `case` 写在它前面；同侧开口之后的 `case` 永远走不到，是警告。
  - `T?`：`case null`，加上 `case v`（把取出的值绑定为 `v`，类型 `T`）或 `case _`；
  - `T!`：`case error`（只接错误，不绑定）或 `case error e`（把错误绑定为 `e`，有 `e.kind`、`e.message`、`e.location`），加上 `case v` 或 `case _`。模式开头的 `error` 是关键字，不作绑定名。

  缺分支、多分支或混入字面量分支是 `TaggedMatchCases`。
- **对 `enum` 的模式**：`case Shape::Circle(r)`、`case Shape::Rect { w, h }`、`case Shape::Empty`、`case _`，规则见 [types.cn.md](types.cn.md) 第 4 节。
- **元组模式与结构体模式不在语言里**：`case (…)`、`case {…}` 是语法错误。对普通类型的值的标识符模式（`case n => …`），以及配普通类型的 `error e`，是 `IdentifierPatternNeedsNullableOrErrorType`：能拆开的只有 `T?` 与 `T!` 这两个标记，要读值或接住错误就写 `??`、`!!`，或 `match`。

```camel
func report(r: int!) => string {
    return match r {
        case error e => e.kind + ': ' + e.message
        case v       => 'ok ' + string(v)
    }
}
```

## 5. 块与 `return`

```
{ 语句 … }
sync { 语句 … }
try { 语句 … }
```

- **块是表达式**，引入一个作用域；块可以用作函数体、分支臂、lambda 体，也可以单独作语句。**块的值是它最后一条语句的值**，那是一个有值的表达式时就是它的值，否则是 `void`。花括号永远是函数体或块，没有 `x => e` 的写法。
- **`return e` 给出所在的块的值**，不是离开函数：函数体是一个块，所以写在函数体顶层的 `return` 给出函数的返回值；写在分支臂的块里的 `return` 给出的是这个分支的值，`match` 同理。不带值的 `return`、`return null` 用于没有值的块。
- **没有"提前返回"**：分支的每个臂是它自己的一张子图。`if` 只是一条值没有人用的语句时，臂里的 `return` 什么都没做，函数继续执行后面的语句，编译器给警告 `ExitInUnusedBranch`：

  ```camel
  // 错误的写法：两个 return 都没有效果
  func wrong(x: int) => string {
      if x < 0 then { return 'negative' } else { return 'not negative' }
      return 'reached the end'
  }
  // 正确的写法：if 的值就是函数的返回值
  func right(x: int) => string {
      return if x < 0 then { return 'negative' } else { return 'not negative' }
  }
  ```

  多个条件依次判断时，把 `if … else if … else …` 连成一个表达式。`return null` 与不带值的 `return` 在臂里同样会报：臂不需要靠它来凑类型。
- **`return` 之后的语句不可达**：`return e` 给出所在块的值，同一个块里写在它之后的语句永不执行，是编译错误 `StatementAfterReturn`，只报第一处（原则 8.3）。函数体、`sync` 块、`if` 与 `match` 的臂都是块，同一条规则：

  <!-- camel-snippet: counter-example: the statements after the return are never reached and are refused -->
  ```camel
  // 错误的写法：println('b') 与第二个 return 写在 return 2 之后，永不执行
  func g() => int sync {
      println('a')
      return 2
      println('b')
      return 1
  }
  ```

  这个程序被拒绝，什么都不打印；把 `println('b')` 挪到 `return 2` 之前，或删掉它。
- **臂里的 `return` 按臂所在的位置取类型**：`let v: float = if c then { return 1 } else { 2.0 }` 里 `1` 是 `float`（位置是 `v` 的声明），`let v = if c then { return 1 } else { 2 }` 里它是 `int`。
- **交出错误值**就是 `return error('Kind', 'message')`：`error(…)` 构造的是一个普通的值，`return` 把它交出去，没有展开调用栈、没有"传播"与"捕获"；函数把返回类型声明为 `T!` 时，`error(…)` 进入这个位置就是失败那一臂。要让调用者自己接住错误或缺失，交给 `->`，或在调用处用 `??`、`!!`。要在函数体里产生故障写 `fail('Kind', '消息')`，类型是 `never`。
- **函数体里没有 `return`** 时，函数的值是函数体最后一条语句的值；`println` 交回 `void`，所以 `func main() sync { println('a') }` 的值是 `void`。
- `try` 块见 [expressions.cn.md](expressions.cn.md) 第 5.1 节。

## 6. `sync` 块

`sync` 出现在两个位置：块修饰符与函数体修饰符，含义相同（原则 3.4）。

```camel
func f(c: bool) => int sync {
    if c then { println(1); println(2) }
    return 0
}
```

- **同步块**：写在块前的 `sync` 表示块执行时，它**直接写着的语句**里的效应一定发生，并且按书写顺序发生。块本身执不执行，与任何表达式一样看它是否被需要。纯计算没有可观察的先后，编译器可以自由安排（as-if 规则）。`sync` 用于两件事：要块里的计算在这里发生，以及给不同资源上的效应定先后——不同资源上的效应之间默认没有顺序，同一个函数体内同一资源上的冲突访问本来就按书写顺序。
- **写法**：作函数体 `func f() => T sync { … }`（`sync` 在返回类型之后，函数体之前）；作分支臂或 lambda 体 `if c then sync { … }`、`func (s) sync { println(s) }`；作单独的块语句 `sync { … }`。
- **同步块是一条只在块内存在的时间线**：`sync` 声明了一个匿名的局部资源，块里直接写着的每个效应、每个可能出故障的运算、每个点名的值都在这条时间线上按书写顺序占一个位置；它在块出口消失，不进函数的效应。
- **同步块不向内继承**：只管它自己直接写着的语句；写在里面的分支臂、循环体与嵌套块按它们自己的写法执行，要同步就在那里写 `sync`。一个块的含义不随它写在哪里而变。上例的 `if` 本身在同步链上，但臂 `{ println(1); println(2) }` 不是同步块，臂里两句之间的先后只由它们访问同一资源（`console`）决定。
- **函数的行为由它自己决定**：从同步块里调用一个函数体不是同步块的函数，函数体仍是一个区域，里面的写照样执行，里面不同资源上的效应之间没有 `sync` 给的顺序。`main` 的同步不延伸进被调的函数。
- **故障是可观察的**：可能出故障的计算（整数除法、下标、可能失败的转换）与效应一样留在书写的位置上；可能不终止与可能出故障同样对待。`func check(z: int) sync { let r = 5 / z; println('after') }` 在 `z` 为零时不打印 `after`。
- **可自由安排的计算**是纯、不读本程序里被写的资源、不会出故障、并且已知会终止的计算：谓词处处同用，遍把一个计算提前只对它们成立。
- **同步块可以当值，块里点名算用到**：块里只写一个名字的语句（`a;`）算用到这个名字，它绑定的计算于是在这一位置之前算完；点名是程序的声明，保持含义的遍删不掉也挪不动它。
- **计时**：纯计算没有时间，要量一次计算花了多久，这次求值必须是能被观察的事件；`time::timed` 是普通库函数。
