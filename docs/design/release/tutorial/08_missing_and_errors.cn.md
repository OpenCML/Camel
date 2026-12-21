# 第 8 章 · 缺失、错误与故障

查一个键、解析一段文本、除一个数，这些都可能不成功，而写这类代码最容易犯的错，是忘掉那一次不成功。Camel 把"可能为空"和"可能出错"写进类型：`T?` 与 `T!`。这一章讲怎么造出它们、怎么拆开它们，以及为什么"除数为零"不属于它们：那叫故障，是另一回事。

## 可能为空：`T?`

```camel
func find_index(xs: int[], target: int, i: int) => int? {
    return if i >= len(xs) then null
        else if xs[i] == target then i
        else find_index(xs, target, i + 1)
}

func show(x: int?) => string {
    return match x {
        case null => 'not found'
        case v => 'at ' + string(v)
    }
}

func main() {
    let xs = [10, 20, 30]
    println(find_index(xs, 20, 0) ?? -1)      // 1
    println(find_index(xs, 99, 0) ?? -1)      // -1
    println(show(find_index(xs, 30, 0)))      // at 2
}
```

- `int?` 的值要么是 `null`，要么是一个 `int`。找不到时给 `null`，找到时给下标。
- 拆开 `T?` 的写法有：`a ?? b`（是 `null` 就取 `b`，可以连写 `a ?? b ?? 9`），`match` 的固定模式 `case null` 加 `case v` 或 `case _`，以及下面要讲的后缀 `!`。没有别的路：`int?` 不能当 `int` 用，`x + 1` 编译不过。
- 值进入 `T?` 的位置时自动装入：写 `let m: int? = 5` 即可。反方向永远不自动。
- 在 `if x != null then ... else ...` 的非空那条臂里，`x` 已经是 `T`：

  ```camel
  func describe(x: int?) => string {
      return if x != null then 'has ' + string(x) else 'empty'
  }
  ```

第 7 章里读映射得到的 `V?`，就是这个类型。

## 可能出错：`T!`

`T?` 说"可能没有值"，`T!` 说"可能有值，也可能带着一个错误"。错误是一个值，不是控制流。它有种类名、消息和发生处的位置：

```camel
func safe_div(a: int, b: int) => int! {
    return if b == 0 then error('DivByZero', 'the divisor is zero') else a / b
}

func inc(x: int) => int { return x + 1 }

func describe(r: int!) => string {
    return match r {
        case error e => e.kind + ': ' + e.message
        case v => 'ok ' + string(v)
    }
}

func main() {
    println(safe_div(9, 3) !! -1)              // 3
    println(safe_div(9, 0) !! -1)              // -1，出错时取替代值
    println(describe(safe_div(8, 2)->inc))     // ok 5
    println(describe(safe_div(8, 0)->inc))     // DivByZero: the divisor is zero
    println(parse_int('12') !! 0, parse_int('twelve') !! 0)   // 12 0
}
```

- `error('Kind', 'message')` 造一个错误值，`return` 把它交出。
- 拆开 `T!` 的三种写法：`a !! b`（出错取 `b`）；`match` 的 `case error e` 与 `case v`；管道 `->`。
- **管道自动传递缺失与错误**：`x->f` 中 `x` 是 `T?` 或 `T!`、而 `f` 只接受 `T` 时，`x` 为空就得到空、出错就把错误原样带下去，否则才调用 `f`。所以管道只写正常的路径，失败沿旁路走到末尾，在那里用 `??` 或 `!!` 处理一次：

  ```camel
  let n = path->read_text->parse_config->validate !! default_config
  ```

- 一个 `T!` 被丢掉（没有任何东西读它）时，里面的错误就没了，编译器会给警告。有意丢弃写 `let _ = ...`。
- `int?!` 是允许的（先看错误、再看有没有值），`int??` 与 `int!!` 不允许。

## 故障不是错误值

整数除以零、下标越界、递归过深是故障：程序带位置终止，`!!` 接不住。（浮点除以零不是故障，按 IEEE 得无穷或 NaN。）

```camel
func main() sync {
    let xs = [1, 2, 3]
    let i = len(xs) + 2
    println('before')
    println(xs[i])        // 故障：下标 5 超出长度 3 的数组
    println('after')
}
```

字面量数组的长度在类型里（`[1, 2, 3]` 是 `int[3]`），所以直接写 `xs[5]` 这样的常量下标，编译时就报错，程序根本不会开始跑；这里下标是算出来的，要到运行时才知道越界，才成为故障。

`before` 打印出来，`after` 永远不会，错误信息写到标准错误并带着位置。这里 `main` 写了 `sync`：同步块里可能出故障的计算与效应一样占书写的位置，所以故障之后的语句不再执行（第 10 章）。没有 `sync` 时，不依赖故障的计算照常执行。

为什么要分两种？错误值是程序要处理的正常情况（键不在、文本不是数字），所以它是值的一部分，类型逼着你去看它；故障是程序写错了（下标算错、递归没有出口），所以它带着位置停下来，让你去修。要是每个除法和下标都返回错误值，程序就没法读了。

自己的函数里要在违反前提时终止，写 `fail('InvalidArgument', 'q must be at most 1')`；它的类型是 `never`，可以写在任何位置，比如 `if q <= 1.0 then q else fail('InvalidArgument', 'q > 1')`。

故障是一个值，沿依赖传播：出故障的计算交出一个故障，依赖它的计算都不执行；不依赖它的计算照常执行。所以执行了哪些效应是确定的。

## 在这里必须成功：`x!`

有些地方失败了没有别的路可走：读训练数据、解析配置文件。要的不是替代值，而是"就在这里停下"。后缀 `!` 做这件事：

```camel
func main() {
    let n = parse_int('40')!
    println(n + 2)        // 42
}
```

`x` 是 `T!` 时，有值就交出值，是错误就把这个错误原样变成故障，种类与消息都保留，位置指向写 `!` 的地方；`x` 是 `T?` 时，`null` 变成故障 `NullValue`。`!` 后缀紧贴，与 `.`、`[ ]` 同级：`read(p)!.rows` 是先取值再取字段。

## `try`：把故障变成错误值

反过来，`try { ... }` 把块里产生的故障变成错误值：

```camel
func main() {
    let xs = [1, 2, 3]
    let i = len(xs) + 2
    let r = try { xs[i] }
    println(r !! -1)      // -1
}
```

块的值是 `T` 时，`try` 的值是 `T!`。用 `try` 把"一次可能出故障的调用"变成可以处理的值，再用 `!!`、`match` 或 `->` 处理：

```camel
let rows = lines->map<func (l) { try { parse_row(l) } }>      // 每一行各自一个块
```

几条边界：

- 边界是块本身。块里写的计算在里面，故障被收住；在块外算好、再流进块里的值，它的故障产生在外面，照常往外传。所以 `try { parse_row(rows[i]) }` 收得住 `rows[i]` 的越界，而 `let x = rows[i]; try { parse_row(x) }` 收不住。
- 效应不回滚：不依赖故障的效应照常发生，已经发生的不撤销。
- 递归过深、内存耗尽这类资源极限不转换，因为它们取决于机器与配置，不取决于程序。
- 块里也可以写 `!`：错误在写 `!` 处变成故障，到了块的出口又变回错误值。这样同时也把块里的 bug（越界、除零）收成了错误；要让错误与 bug 分开，块里就用 `->` 与 `match`。

没有被处理的错误值到达 `main` 的出口时，打印到标准错误，退出码非零。

## 在图上

- `int`、`int?`、`int!` 在图上是同一种值：那个"可能为空、可能带着错误"是一位标记，附在值上。
- `??`、`!!`、`->`、`match` 拆开它时，图上都是一个分支节点：条件是那一位，一条臂走"有值"，另一条走"没有值或有错误"。所以"处理失败"不是控制流的魔法，就是普通的分支。
- `try` 块在图上是它自己的一张子图，出口把起源在块里的故障变成错误值；遍不会拆掉这条边界。

## 练习

把 `['12', 'x', '7']` 里能读成数的加起来，读不出的当 `0`（答案 19）。再写一个 `safe_sqrt(x: float)`，负数时返回错误值，并用 `match` 把两种结果打印出来。
