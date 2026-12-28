# 第 4 章 · 分支与 `match`

到这一章为止，程序还只会一直往下算。真实程序要按情况走不同的路。Camel 与别的语言有一处不一样：分支是一个有值的表达式，不是一条语句。这一章讲 `if` 与 `match` 怎么写，以及为什么块里的 `return` 不会"提前离开函数"。

## `if` 是表达式

```camel
func sign(x: int) => string {
    return if x > 0 then 'positive' else if x < 0 then 'negative' else 'zero'
}

func main() {
    println(sign(5), sign(-2), sign(0))
}
```

```text
positive negative zero
```

`if 条件 then 值 else 值`：两条臂的类型必须相同，整个 `if` 的值就是被选中那条臂的值，可以放在任何需要值的地方。

没有 `else` 的 `if` 本身没有值，它的臂只为效应而写：

```camel
if debug then println('checking')
```

如果一条臂有值、另一条没有，整个分支是可空的 `T?`，没有值的那条臂给出 `null`（第 8 章）。

## `match`：拿一个值对照几种写法

```camel
func kind(c: string) => string {
    return match c {
        case 'a' | 'e' | 'i' | 'o' | 'u' => 'vowel'
        case ' ' => 'space'
        case _ => 'other'
    }
}

func grade(score: int) => string {
    let band = score / 10
    return match band {
        case 10 | 9 => 'A'
        case 8 => 'B'
        case 7 => 'C'
        case _ => 'D'
    }
}

func main() {
    println(kind('e'), kind(' '), kind('x'))     // vowel space other
    println(grade(95), grade(81), grade(42))     // A B D
}
```

- 模式是字面量，或者通配符 `_`；一个 `case` 可以用 `|` 列出几个。`case` 按书写顺序试，取第一个匹配的。
- `case _` 必须写。例外是你已经把所有可能都列全了：`bool` 的 `true` 与 `false`，`enum` 的全部变体（第 7 章），`T?` 与 `T!` 的固定模式（第 8 章）。编译器不会替你悄悄补一条用户看不见的臂。
- `=>` 在这里读作"对应到"。

`case` 后面可以加 `when` 守卫：模式匹配并且条件成立才取这一臂，否则接着试下一个 `case`：

```camel
func label(n: int) => string {
    return match n {
        case 1 when n > 0 => 'one, positive'
        case 1 => 'one'
        case _ => 'other'
    }
}
```

每个 `case` 的值必须能被 `match` 的类型接受；漏了 `case _`，编译器会拒绝，并告诉你"值不在列出的几种里时，这个表达式就没有值了"。

## 块里的 `return`

在图上，分支的每条臂是它自己的一张子图。所以臂的块里写的 `return`，给出的是这条臂的值，不是离开函数。想让分支的结果成为函数的结果，就把分支写成值：

```camel
// 错误的写法：这个 if 的值没人用，两个 return 对函数没有影响
func wrong(x: int) => string {
    if x < 0 then { return 'negative' } else { return 'not negative' }
    return 'reached the end'
}

// 正确的写法：函数返回的就是 if 的值
func right(x: int) => string {
    return if x < 0 then { return 'negative' } else { return 'not negative' }
}
```

`wrong(-1)` 得到 `'reached the end'`，编译器会对这两个 `return` 给出警告：它们给出的是那个没人用的 `if` 的值。同一个意思，`right` 里可以直接写成 `return if x < 0 then 'negative' else 'not negative'`。

要想"早点结束"，就把分支写成函数体最后那个表达式。读 `return` 时记住：它决定的是它所在的这个块的值。

## 在图上

- `if` 与 `match` 在图上是 `PICK` 节点（分支节点）：条件（或被匹配的值）是它的输入，每条臂是自己的一张子图，臂的值汇到分支的出口。
- 只有被选中的那条臂会执行，另一条根本不算。这是"按依赖求值"的直接结果。
- `when` 守卫进的是分支的条件，`&&` 与 `||` 同样是分支：`a && b` 就是 `if a then b else false`，右边只在需要时才求值。

## 练习

写 `describe(n: int)`：`0` 给 `'zero'`，负数给 `'negative'`，其余按奇偶给 `'even'` 或 `'odd'`。用 `if` 表达式串起前两种，用 `match` 收尾，想清楚哪里必须写 `case _`。
