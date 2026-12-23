# 4. 执行模型

[English](en/04_execution_model.md) | 中文

> 本章的规则来自 [设计原则](../design-principles.cn.md) 第 2–4 节，冲突时以它为准。

Camel 的程序是一张图。本章说明这张图怎样被求值：按依赖求值、`sync`、`var`、`macro`、故障与退出、遍。

| 语言元素 | 在图上是什么 |
|---|---|
| 表达式、算子调用 | 节点与数据边；只有从函数出口沿边可达的节点才会执行 |
| 函数 | 属于它自己的一张子图；调用处是外层图里指向该子图的一个节点 |
| `sync { ... }` 块 | 它直接写着的相邻语句之间的控制边 |
| `var x = v`、读、赋值 | 不建节点：名字绑定到一个值，赋值让名字改指新值，读接到最近一次绑定的值（化成 SSA） |
| `var` 形参 | 被调函数多交回一个值（形参的最终值），由调用处写回 |
| `if`、`match`、`??`、`!!`、作用在 `T?` / `T!` 上的 `->` | 分支节点，每个臂是一张子图 |
| `try { ... }` | 块成为它自己的子图，外层对它是一次普通的调用；这张子图的出口把起源在块里的故障变成错误值 |
| `#macro` 函数 | 普通子图；`std::macro` 遍可以提前求值，把结果物化为图中的常量 |

---

## 4.1 程序与入口

- 每个源文件是一个模块，由声明组成（[8.1](08_top_level_and_grammar.md#81-程序)）。
- 入口是名为 `main` 的函数。它与别的函数一样是一张子图，可以带参数、有返回值：

  - 参数是程序的输入，在命令行上用 `--arg 名字=值` 给出；缺少时是带位置的错误 `RuntimeDiag::EntryArgumentMissing`，不会用零或默认值代替。值按参数声明的类型读取，整数与浮点按声明的**宽度**读取：`i32` 是 int32、`f32` 是 float，装不下的值被拒绝并说明是哪种类型及其范围（`i32`、`f32`），能装下的值在那个宽度上只转换一次。复数写成语言里的复数文字（`1+2i`、`0.5-0.25i`，或只有虚部的 `-2i`），实数就是实部、虚部为 0 的复数（`1.5` 是 `1.5+0i`，与 `let z: c128 = 1.5` 相同：字面量按上下文取类型，设计原则 5.1）。
  - **`main` 是普通函数：程序本身没有结果，只产出效应**（[设计原则 9.8](../design-principles.cn.md#98-入口与导出)）。**退出码只由标准库的 `process::exit(code)` 给出**；不调用就是 0，没被处理的错误值与故障照常给非零。
  - `main` 的返回值就是这个函数的值，不论什么类型都是同一个意思，导出、求导、被调用时也是这个意思。驱动程序只在被要求时，在边界上接在 `main` 后面加一次输出效应：`-o <文件>` 写出这个值。标准输出上只打印非状态类的值（`int`、`bool`、`byte` 不打印），所以把状态当作 `main` 返回值的程序，输出与以前一样。
  - 返回 `void` 时什么都不写。不写返回类型的 `main` 函数体仍然有值（[7.4.1](07_statements.md#741-声明)），但驱动程序不把它写到任何地方；以 `println('a')` 结尾的函数体的值是 `void`，因为 `println` 交回 `void`（4.2）。
  - 返回类型是 `T!` 时：返回的是成功值，就按 `T` 处理；返回的是**没有被处理的错误值**，它作为诊断 `RuntimeDiag::UnhandledError` 打印到**标准错误**，位置是错误值里记录的产生处，退出码为 1（见 [4.6](#46-故障退出与资源上限)）。

```cml
// camel greet.cml --arg name=Camel --arg times=2
func main(name: string, times: int) sync {
    println(`Hello, ${name}! x${times}`)
}
```

```text
Hello, Camel! x2
```

详细规则见 [../cli.cn.md](../cli.cn.md)“`main` 带参数或有返回值的程序”。

## 4.2 按依赖求值

求值由依赖驱动，没有固定的执行顺序：一个表达式被求值，当且仅当它的结果被需要，即经数据边或控制边到达函数的返回。互不依赖的表达式之间没有先后，可以乱序或并行。

**读按需，写按区域。** 一个读——变量的读、外部资源的读——被执行，当且仅当它的结果被需要。而**对外部资源的写由所在的区域用到**（[设计原则 3.1](../design-principles.cn.md#31-按依赖求值)）：区域运行时，区域里对外部资源的写都执行，不论结果有没有人用，也不需要写成同步块。`main` 的函数体就是一个区域，所以一个不写 `sync` 的函数体里的裸 `println(x)` 照样执行：

```cml
func main() {
    println('alpha')
    println('beta')
}
```

```text
alpha
beta
```

会写的语句随它所在的区域运行：循环的值没人要，循环照样运行，循环体里的写照常执行；分支写成语句时，它取的那条臂同样运行，没被选中的臂是一个不运行的区域，臂里的写随它一起不执行。编译器不为"值没人要"这件事报任何诊断——一句没被执行的语句不是一件可报告的事，值没人要是关于值的事实，不是关于效应的：

```cml
func main() {
    loop s = 0 for i in [0, 1] do { println('round'); s + i }   // 值没人用，循环体里的写照常执行
}
```

```text
round
round
```

真正不执行的是**没人要的读**：读外部资源的结果没人用时它就不执行，和读一个变量没人用一样，这条语句同样不报任何东西。`sync` 改变的不是"写要不要执行"，而是区域里相邻语句的先后（4.3）。

```cml
func greet() => int {
    println('hello from greet')     // 写外部资源：greet 的函数体运行，这行就执行
    return 1
}

func main() sync {
    println(greet())
}
```

```text
hello from greet
1
```

**取消就是不再被用到。** 节点执行是因为它的结果被用到；`each arrived` 取到要的那一轮之后输的各轮、`each` 的结果被取走第一个之后下标更大的轮、消费者不再要的流的后续轮次（[7.3.2](07_statements.md#732-流)），都不再被用到，于是不再开始。图上的一个节点是原子的：正在执行的那个节点跑完，结果没人要；要能中途停下的长计算，写成循环，在轮与轮之间停。等待外部事件（时钟、网络）是输入还没到达，不再被用到时这次等待直接丢掉。已经发生的效应不回滚。

**程序输出与调试观察分开。** `print`、`println` 写 `console`，是程序的输出，交回 `void`。要在数据流里看一个中间值，用 `debug::print(x)`：它交回 `x`，所以可以写成 `x->debug::print->f`。它写在纯函数里也不改变函数的类型：它写的资源 `debug::channel` 是 `observed` 的，只有写，在语义里等于什么都没做，不进函数的资源集、不排序，但遍不能删除或合并它，程序也不能读它。

警告输出到标准错误，程序照常运行。用 `-Wno-unused-assigned-value` 关闭某个警告、`-Wnone` 全部关闭，用 `-Werror` 把警告当作错误（见 [../cli.cn.md](../cli.cn.md)“诊断”）。

## 4.3 `sync`

`sync` 出现在两个位置，含义不同。

### 4.3.1 同步块（块修饰符）

写在块前的 `sync` 表示同步块：**块一旦执行，它直接写着的语句里的效应一定发生，并且按书写顺序发生**。块本身执不执行，和任何表达式一样，看它是否被需要。纯计算没有任何可观察的先后，编译器可以自由安排它们。这与 C、Java 的 as-if 规则相同：程序能观察到的，都按书写顺序发生。

**故障也是可观察的。** 可能出故障的计算（整数除法、下标、可能失败的转换等，按算子表的保守分类）与效应一样留在书写的位置，所以 `check(0)` 不打印 `after`（与 Java 的精确异常同理）：

```cml
func check(z: int) sync {
    let r = 5 / z
    println('after')        // z 为零时不打印：除法在这一句之前出了故障
}
```

只有**纯、不会出故障、并且已知会终止**的计算由编译器自由安排。可能不终止与可能出故障同样对待：把一个可能永不结束的计算挪进只用到它的那一臂，"永不结束"就会变成"正常结束"，可观察的行为就变了。调用按被调函数判：函数体里有可能出故障的计算，调用就可能出故障；递归的函数不算已知会终止。同步链只连带效应或可能出故障的语句（以及含它们的臂、循环），纯计算的语句不在链上。

- 作函数体：`func f(...): T sync { ... }`（`sync` 在返回类型之后）。
- 作分支臂或 lambda 体：`if c then sync { ... }`、`(x: int) => sync { ... }`。
- 单独的块语句 `sync { ... }`。注意它本身也是一个表达式，值可以没人用；但块**不是**一个可以选着运行或不运行的区域，所以块里对外部资源的写照样执行（4.2，设计原则 3.1：写是所在区域的根）。
- **同步块不向内继承**（[设计原则 3.4](../design-principles.cn.md#34-sync-块)）：同步块只管它自己直接写着的语句，写在里面的分支臂、循环体与嵌套块按它们自己的写法执行，要同步就在那里写 `sync`——一个块的含义不随它写在哪里而变。下面这个 `if` 本身在同步链上，它的值是 `println(2)`；臂被选中时两句都执行（外部访问由所在区域用到，4.2），它们写的是同一个资源 `console`，所以按书写顺序。臂里不同资源上的效应也要按书写顺序时，写 `if c then sync { ... }`：

```cml
func f(c: bool) => int sync {
    if c then { println(1); println(2) }   // 臂被选中时两句都执行，同一资源上按书写顺序
    return 0
}
```

```cml
func greet() => int sync {
    println('hello from greet')     // 同步块：执行，并且先于 return
    return 1
}
```

### 4.3.2 函数的行为由它自己决定

函数编译成它自己的子图。调用只是把这个子图节点放进更大的图里，不改变它的结构。所以从同步块里调用一个函数体不是同步块的函数，函数体仍然是**一个区域**，里面的写照样执行：

```cml
func log(x: int) => int {
    println(x)          // 结果没人用，但它是写：函数体这个区域运行它，它就执行
    return x + 1
}

func main() sync {
    let a = log(1)
    let b = log(a)
    println(b)
}
```

```text
1
2
3
```

`main` 的函数体是同步块，两次 `log` 调用按顺序执行，各自先把参数打印出来（`1`、`2`），最后 `main` 打印 `3`。`println(x)` 属于 `log` 自己的函数体，而那个函数体是一个区域，所以它执行——不需要 `sync`，也不需要警告（4.2：读按需，写按区域）。

### 4.3.3 函数体的 `sync`（函数修饰符）

`sync` 是函数唯一的修饰符（[7.4.4](07_statements.md#744-修饰符)），写在**函数体位置**，使这个函数体成为同步块（4.3.1）：块里直接写着的语句按书写顺序执行，函数交出结果时它们都已经完成。它不改变函数的值语义，只增加顺序约束；调用方不需要任何配合（`var` 形参是资源参数，设计原则 3.3，不需要声明）。

```cml
func f() => int {
    println('f')        // 执行：函数体是一个区域
    return 1
}

func g() => int sync {
    println('g')        // 执行，而且与相邻语句有先后
    return 2
}

func main() sync {
    println(f() + g())
}
```

```text
f
g
3
```

`f` 和 `g` 都打印：函数体不写 `sync` 只意味着块里各语句之间没有 `sync` 给的顺序，不意味着里面的写不执行。

要按顺序执行一个函数体，就把 `sync` 写在函数体位置；lambda 的函数体是块，`sync` 写在块前：`(x: int) => sync { ... }`。lambda 头上没有修饰符（`sync (x: int) => ...` 是语法错误），函数类型也没有：`sync` 是块的性质，不是类型的性质。

### 4.3.4 `do atomic`

普通代码里没有数据竞争：对同一资源的冲突访问由资源系统排好先后（[设计原则 3.3](../design-principles.cn.md#33-资源uses-与-pure)）。竞争只出现在程序自己声明的地方，也就是 `each`（包括 `each arrived`，[6.8.7](06_expressions.md#687-each-与-each-arrived)）：它放弃了不同轮之间的先后，对同一资源的访问可以交错。那里的一致性工具由弱到强：

- **每一次访问是原子的**，总是成立：一次 `println` 打出完整的一行，一次 `get` 读到一个完整的值。
- **写与写可交换的资源**：声明为 `unordered` 的资源，写的先后无所谓（汇总日志、计数器）。
- **只收值的原子操作** `fetch_add`、`set_if_null`、`compare_and_set`：在一次访问里完成读与写。它们只收值，不收函数：收一个函数在原子区里执行它，就是让运行时替程序执行函数。
- **`do atomic`**：好几次访问必须连成一个整体时，把 `each` 的体写成 `do atomic`：在体碰到的资源上各轮不交错，表现得像按某个顺序逐轮执行。

<!-- camel-snippet: fragment: xs, orders and account are the surrounding program's values -->

```cml
let count = ref(0)
each for x in xs do set(count, get(count) + 1)    // 会丢：两轮可能都读到 0，各写回 1
each for x in xs do fetch_add(count, 1)           // 不会丢：读与写是一次访问

each for order in orders do atomic {
    let balance = get(account)
    if balance >= order.amount then set(account, balance - order.amount)
}
```

- **锁哪些资源**：不写列表时管体的整个足迹，也就是体里碰到的所有资源；写列表（`do atomic (account) { ... }`）时只管列出的那几个，用来缩小锁的范围。
- **不会死锁**：这一轮执行期间不能再进 `do atomic`——体里写的、经调用进入的，编译期看得出时是编译错误，经函数值进入的在进入时是故障。运行时怎样做到（按规范顺序一次拿全、冲突时重试）是实现的事。
- **出故障也释放，不回滚**：这一轮出了故障，锁照样放掉，已经做过的访问不撤销。
- **`exclusive` 资源**：资源用修饰词 `exclusive` 声明它不能在不同轮之间交错地用（TCP 连接这类会话）；这样的资源在这一族的体里必须在 `do atomic` 的资源里。
- 没有锁对象，也没有 `lock()`、`unlock()`：`atomic` 是 `each` 的一个属性，说的是各轮之间的关系（不交错）；只有 `each` 有并发的轮，所以只有它需要它。

### 4.3.5 计时与等待

时间是外部资源 `clock`。`now()` 读时钟；按外部资源的规则，读时钟与读标准输入一样算写（[设计原则 3.3](../design-principles.cn.md#33-资源uses-与-pure)），所以两次 `now()` 不会被合并，同一个函数体里按书写顺序发生。

**计时。** 按 as-if 规则，纯计算没有时间：用两次 `now()` 夹着一次纯调用测不准，编译器可以把这次纯计算提前算掉、挪走或与别处合并。要量一次计算花了多久，这次求值本身就要是时钟上的一次访问。`time::timed` 是普通的库函数：

<!-- camel-snippet: fragment: the declaration of time::timed, quoted from the standard library -->

```cml
func timed::<T, R>(f: (x: T) => R uses var clock, x: T) => (R, float) {
    let t0 = now()
    let r = f(x)
    let t1 = now()
    (r, t1 - t0)
}
```

形参 `f` 的类型写了 `uses var clock`。**一次经函数值的调用，资源按它所经位置的类型算**：位置写明了资源子句，这次调用就是那些资源；没写的才按实例化填上。所以即使传进来的是纯函数，经这个形参的调用也是时钟上的一次写，与前后两次读时钟在同一个资源上，按书写顺序发生。它是效应，所以不被提前算掉、不被挪走、不与别处合并、不被折叠；这次访问完成，就是计算真正做完，在设备上也一样。遍把被调者换成已知函数或内联时，保留这次调用的资源。重复测量与统计用建在它之上的 `perf::timeit`。

**等待是时钟的到达。** 等待的函数都在 `time` 模块里。原语 `until(t)` 的值在时钟到 `t` 时到达：只保证不早于 `t`，晚多少看调度。等待由运行时持有，不占执行单元；这次访问只发生在到达的那一刻，所以不同轮里的等待可以重叠。`sleep(d)` 就是 `until(now() + d)`，`ticks(d)` 是时钟流，`with_timeout` 用 `each arrived` 写成，它们都是 `time` 模块里的库函数。今天 `src/stdlib/time.cml` 里只有 `now`、`until`、`sleep`、`ticks`、`strftime`、`strptime`、`timed`；`ticks` 与 `with_timeout` 还没写，写进程序会报 `Unresolved reference`。

- 等待之后的事靠已有的依赖排在它之后：用到达的值，写在 `sync` 块里（`sync { sleep(0.5); println('later') }`），或者对时钟流写 `loop`（周期性的事）。
- 一次没有被任何东西用到的等待不执行，编译器给警告。
- 测试时运行时可以用虚拟时钟持有这些到达：带等待的测试不花真实时间，结果确定。

## 4.4 `var` 与写入的顺序

`var` 不是一个可变的实体，是值上的写法（[设计原则 3.5](../design-principles.cn.md#35-引用var-与-let)）：`var x = v` 绑定一个名字，`x = e` 让 `x` 改指一个新值，读接到它最近一次绑定的值。编译器把这些化成值之间的连线（SSA），图上不为它们建节点；值本身都不可变，语言里没有可变单元。真正可变、可共享的状态只有 `Ref<T>` 与外部资源（[3.3](../design-principles.cn.md#33-资源uses-与-pure)）。Camel 崇尚数据流：`var` 写起来方便，语义上与用 `let` 写成的数据流相同。

- **给 `var` 赋值不是效应。** 赋值得到一个新值，之后的读接到它；没人读的赋值就是没人用的值，不计算：`x = 1; x = 2; return x` 里第一次赋值的值没人用。`var` 不是资源，它的写之间没有顺序边，读者看到的先后就是数据依赖。
- **可变性在声明处写明。** 函数要改调用者的名字，形参写 `var`；C++ 算子要就地改输入，同样在声明里把那个输入标为 `var`。没有 `var` 形参的函数改不了调用者的任何名字。把 `let` 传给 `var` 形参、在函数体内给非 `var` 的形参赋值，都是编译期错误（`SemanticDiag::ImmutablePassedToVarParam`）；这是编译期的校验，不是对内存上锁。
- **`var` 形参是"传入值、传回新值"**：形参是 `var y` 时，`f(x)` 等于 `x = f'(x)`，`f'` 多返回 `y` 的最终值，由调用处写回；函数体里 `y` 是函数自己的名字。这与 Swift 的 `inout` 相同。实参必须是 `var` 名字，或以它开头的路径（`f(a[i])` 写回 `a[i]`）；同一次调用里两个 `var` 实参以同一个名字开头是编译错误（写回的目标重复；下标运行期才知道，所以按根判），于是没有别名。形参的最终值只是一个返回值，所以带 `var` 形参的函数照样可以是纯的，也不必是同步的：

```cml
func bump(var counter: int) => int {
    counter += 1
    return counter
}

func twice() => int {
    var c = 0
    bump(c)
    bump(c)
    return c
}

func main() sync {
    println(twice())
}
```

```text
2
```

- `var` 上下文参数（`with <var t: T>`）同样是传入、传回，由调用处写回；所以它不能部分应用（[6.4](06_expressions.md#64-调用)）。
- **分支与循环里的赋值**：分支里给外面的 `var` 赋值，是分支的一个结果（`if c then { x = 1 }` 即 `x = if c then 1 else x`）；循环体里给外面的 `var` 赋值，自动成为循环携带的状态。
- **闭包捕获的是值**：闭包拿到的是它创建时那个名字的值，不能给外面的名字赋值（`SemanticDiag::ClosureAssignsCapturedName`，[6.9](06_expressions.md#69-lambda-与函数类型)）。
- **要共享就用 `Ref`**：跨调用累积的状态首选作为值流动——循环携带、函数接收旧状态并返回新状态、`with` 上下文参数在调用处注入。真正需要共享的可变状态（外部框架掌控事件循环时回调之间的状态、两个消费者共用的缓冲等）用显式的可变引用 `Ref<T>`：`ref(v)` 创建，`get` 读，`set`、`update` 写；句柄本身不可变，它指向的内容可变，闭包可以捕获它。
- **模块顶层没有 `var`**：顶层只有声明，只求值一次，没有可以重新绑定名字的地方，所以顶层的 `var` 是编译错误，提示用 `let`；也不能导出 `var`，导出读写它的函数。

## 4.5 `#macro` 函数

`#macro` 是标准标签（[6.2](../design-principles.cn.md)、[8](../design-principles.cn.md)），写在函数声明前面，不用导入：

```cml
#macro func cube(x: int) => int { return x * x * x }

func main() sync {
    println(cube(3))
}
```

`camel m.cml` 与 `camel m.cml std::macro std::nvm` 都打印 `27`；后者的图里 `cube(3)` 已经是常量 `27`（用 `camel m.cml std::macro std::rgir std::nop` 可以看到）。

`#macro` 只是声明上的标记，不是函数类型的一部分：函数类型仍然和普通函数一样。它只能写在函数声明上；写在类型、字段、参数或块上是标签位置错误，写成 `#macro<...>` 是标签参数个数错误。lambda 没有声明可附，不能写 `#macro`。

- 标签本身不定义阶段，也不是必需的：流水线里没有 `std::macro` 时，macro 函数就是普通函数。
- 只有实参全是常量（或另一个 macro 调用的结果）的调用才被提前求值；否则调用留到运行时。常量指值在运行前就确定的东西：字面量、绑在常量上的名字、具名函数，以及一个图的捕获——只要这个图在每一处被创建或调用时，这个捕获绑的都是同一个常量。所以以具名函数为实参的 macro 调用会被提前求值：`with_grad(loss)` 是一次；`loss->opt::cse->with_grad` 是两次——`opt::cse` 与 `with_grad` 都是 macro 函数，先求出 `loss->opt::cse`，它的结果再作为 `with_grad` 的实参。没有标 `#macro` 的调用点不会被提前求值，判断不了的一律留到运行时。
- macro 函数体可以调用普通函数：它们作为这次求值的一部分照常执行，效应在求值时发生（与第 8 节原则同一规则）。`#macro` 标的是可以提前求值的调用入口，不要求函数体里调到的每个函数都标。
- macro 函数体里的副作用与普通函数一样处理：在求值的时候发生。
- 求值按轮进行：一轮的结果成为下一轮的常量，直到没有调用可以再提前求值；因此一轮中得到的新的 macro 函数值可以继续被展开。
- 提前求值失败（算子报错、超过求值深度上限，默认 64 层，`--max-macro-depth` 可调）是运行时故障，与任何遍运行中的故障相同：阶段是 `pass:std::macro`，位置在调用处，程序不运行，求值已经产生的副作用照常留下。求值中的循环至多 1000000 轮（`--max-macro-rounds` 可调），超过同样是这个故障。
- 自动微分的 `grad` 等是 macro 算子，这是算子声明的事实，不是 `#macro` 标签；使用它们需要流水线里有 `std::macro`（教程第 16 节）。这是该库的前提，不是语言的约束。

## 4.6 故障、退出与资源上限

**故障**是程序无法继续的情形：除数为零、下标越界、`match` 没有分支匹配、递归过深、数字文本无法转换等。故障使程序带源码位置终止，退出码为 1；它之前已经产生的输出照常写出。故障不是错误值，`!!` 接不住它；写在 `try` 块里的故障到了块的出口变成错误值（见下）。

故障沿依赖传播：出故障的计算交不出值，依赖它的计算都不执行，不依赖它的照常执行，包括外部访问，所以执行了哪些效应是确定的，与调度方式无关。同时有几个故障时报规范顺序里的第一个；各轮之间不定先后的重复（`each`）报下标最小的那个（[4.8](#48-高阶算子的顺序)）。

<!-- camel-snippet: counter-example: the index is deliberately past the end and the program is written to stop there; a wrong program like this is not a program a graph pass can finish -->

```cml
func main() sync {
    let xs = [1, 2, 3]
    println('before')
    println(xs[5])
    println('after')
}
```

```text
before
error[RuntimeDiag::IndexOutOfRange]: Index 5 is out of range for an array of length 3.
  --> fault.cml:4:15
   |
 4 |     println(xs[5])
   |               ^
help: Ensure the index is within the valid range of the collection.
```

位置行里的路径就是你写在命令行上的那个写法：`camel fault.cml` 打印 `fault.cml:4:15`，写成 `.\fault.cml` 就打印 `.\fault.cml:4:15`，给绝对路径就打印绝对路径。编译器不把它改写成别的形式，所以同一份源码在哪台机器上都给出同一段诊断。

**`try` 块把故障变成错误值**（见 [6.6.1](06_expressions.md#661-try-块)）：`try { … }` 的块在建图时成为它自己的子图，外层对它是一次调用；块里产生的故障到了这张子图的出口变成错误值，值的类型是 `T!`。子图的出口对故障只有三种行为：普通函数与普通的块把故障交给外层，整个程序的根函数带位置终止，`try` 块的子图把起源在块里的故障变成错误值。递归过深、内存耗尽这样的资源极限不转换，照样终止程序。

**`exit(n)`** 立即结束程序，退出码为 `n`；此前的输出照常写出。

**递归深度。** 尾位置的调用不占用栈帧，尾递归可以任意深。非尾递归同时打开的调用数有上限，默认 1000，超过是故障 `RuntimeDiag::MaxRecursionDepthExceeded`；用 `--max-recursion-depth <n>` 调整。计数包括通过函数值的调用和高阶算子对每个元素的调用。默认值在各执行后端上相同，并行调度器同样计数。

<!-- camel-snippet: counter-example: the last call is chosen to go past the limit and the program is written to stop there; a wrong program like this is not a program a graph pass can finish -->

```cml
func depth(n: int) => int {
    return if n == 0 then 0 else 1 + depth(n - 1)     // 非尾递归
}

func count(n: int, acc: int) => int {
    return if n == 0 then acc else count(n - 1, acc + 1)   // 尾递归
}

func main() sync {
    println(count(1000000, 0))
    println(depth(200))
    println(depth(1200))
}
```

```text
1000000
200
error[RuntimeDiag::MaxRecursionDepthExceeded]: Maximum recursion depth (1000) exceeded when evaluating graph '__g_7__'.
```

（其后是位置与建议。）

**其他上限**：单张图的节点、块与边表项各不超过 65,535；图空间、永久空间、元空间三块内存各 256 MB，分别由 `--spaces graph_mb=`、`--spaces perm_mb=`、`--spaces meta_mb=` 调整，耗尽时是 `RuntimeDiag::MemoryExhausted`。完整的表见 [../cli.cn.md](../cli.cn.md) “资源上限”。

## 4.7 遍与流水线

程序由命令行上的遍序列处理：`camel file.cml pass1 pass2 ...`。每个遍变换图、执行图（调度遍）或把图翻译成别的东西（转译遍）。

| 遍 | 作用 |
|---|---|
| （不写） | `std::run`，即 `std::fvm` |
| `std::nvm` | 节点虚拟机：直接在图上解释执行 |
| `std::fvm` | 字节码虚拟机 |
| `std::jit` | 带即时编译的字节码虚拟机；不能编译的图由解释器执行 |
| `std::prl` | 并行调度：互不依赖的节点可以并发执行 |
| `std::macro` | 提前求值 macro 调用 |
| `std::opt`（默认流水线的名字）、`std::cxx::inline`、`std::cxx::fold`、`std::cxx::cse`、`std::cxx::dce` | 优化 |
| `std::rgir`、`std::gir` | 打印图（DOT 格式），把图原样交下去 |
| `std::stats` | 打印图的统计数字，图原样传下去 |
| `onnx::export_model`、`std::cpp` | 转译为 ONNX 模型、C++ 源码 |

- **语言不限制遍的顺序，顺序可以影响结果。** 遍会修改图，可以有副作用；“任意遍序列下行为相同”不是语言的性质。
- 调度遍执行程序，交回剩下的图或空图；交回空图的调度遍之后写的遍不会运行（有警告 `RuntimeDiag::PassesNeverRun`）。重写遍与转译遍都把图交下去，写在它们后面的遍照常运行。`std::nop` 是不产生任何效应的调度遍：只想看、不想执行，就在末尾写它。写下的遍跑完、图还在时，接着运行默认遍。
- 源码层的规则（`var`/`let`、`sync`）约束的是编译器怎样构造图；图一旦得到，这些规则不再约束后续的遍。标准库的优化遍以不改变程序结果为目标，这是对这些遍的质量要求，由测试保证。
- 命令行上写某个模块的遍（如 `onnx::export_model`）时，编译器自动加载该模块。

## 4.8 高阶算子的顺序

重复有两种：每一轮用上一轮的结果、或产生按顺序的效应的，是 `loop`（[6.8.6](06_expressions.md#686-loop)）；不同轮之间不定先后的，是 `each`（[6.8.7](06_expressions.md#687-each-与-each-arrived)）。库里的高阶算子都用这两种写法加普通的递归写成。能否乱序、能否并行由性质决定——元素函数纯、各轮的效应不冲突、合并树固定——或由程序用 `each` 明写，不由函数的名字决定，所以库里没有 `unordered_` 一类的名字。

- `map`、`filter` 是 `each` 写成的库函数：`xs->map<f>` 是 `each for x in xs do f(x)`，`xs->filter<p>` 是 `each for x in xs if p(x) do x`；一轮的值就是交出的元素。输出跟着输入走：库里每个名字只有一份定义——数组进数组出、流进流出；传数组时结果就是数组，链式调用融合成一个循环，中间数组被消掉（[6.10](06_expressions.md#610-高阶算子)）。元素函数可以带效应：`each` 是程序对“各轮不定先后”的声明，各轮的效应可以交错，每次访问原子，结果仍按位置排列；效应要按元素的先后发生，用 `foreach`。
- `fold(xs, f, init)` 是 `(loop acc = init for x in xs->stream do f(acc, x))->last`：从左到右，每一步用上一步的结果，交出最终状态，零轮时是 `init`；内部把输入当流遍历，全程只有一个状态在流动，不存序列。`scan(xs, f, init)` 是同一个循环的值（与 JAX 的 `lax.scan` 同义），第 k 位是第 k 轮之后的状态、不含 `init`。两者数组与流都能用。对满足结合律的数值运算（如加法）写 `fold` 就能并行：默认授予的 `reassociate` 许可让优化遍把累加重新分组成树，并行地算，也得到两两求和的精度；`#strict` 收回许可，就严格从左到右（[3.2.1](03_data_model.md#321-浮点的数值契约)）。
- `foreach(xs, f)` 是 `loop for x in xs do f(x)`，按下标顺序执行效应。各轮足迹互不冲突时顺序看不出来，优化遍可以把它改写成 `EACH`；有冲突时不能改，冲突访问之间的先后只有程序自己用 `each` 才能放弃。
- `pairwise_fold(xs, op)` 是逐层两两合并，不带初值，`op` 的类型是 `(a: T, b: T) => T`：`loop` 一层一层往上，每层用 `each` 把相邻的两个合并成一个，个数为奇数时最后一个留到下一层，只剩一个时停；空数组没有结果，是故障 `InvalidArgument`。合并树由这段代码给出，只由元素个数决定，所以结果在所有后端上逐位相同，浮点也是；`op` 不满足结合律时结果照样确定，只是不再等于从左到右折叠。同一层的各对互不依赖，并行调度器照常并发执行。`pairwise_scan(xs, op)` 在同一棵树上交出前缀结果：第 k 位是前 k+1 个元素合并的结果。两者用于数组。用户自己定义的可结合运算（合并统计结果、矩阵连乘），优化遍看不出能不能重新分组，写 `pairwise_fold` 就是表明可以两两合并；数值运算写 `fold` 就够了（本节 `fold` 一条）。
- **竞争只会出现在程序声明的地方。** 普通代码里对同一资源的冲突访问由资源系统排好先后，没有数据竞争；只有 `each` 放弃了不同轮之间的先后。写下它们，就接受由此而来的不确定；要在不同轮之间保持一致，用原子操作或 `do atomic`（[4.3.4](#434-do-atomic)）。
- **故障**：`each` 中一轮出了故障时，结果确定后不再开新轮；被放弃的轮不再往下走，正在执行的节点跑完（[设计原则](../design/release/principles.cn.md#42-重复与并行) 176、[repetition](../design/release/reference/repetition.cn.md#8-执行) 174）；下标大于已知最小故障、还没开始的轮可以不开始，下标更小的仍会开始；报下标最小的故障。对 `each` 的结果取 `->first` 是下标最小的命中，以及在它之前碰到的故障。`map`、`filter` 是 `each` 写的：第 k 个元素出了故障，流版交出的流在第 k 个位置以这个故障结束（[7.3.2](07_statements.md#732-流)），数组版的结果就是这个故障。
