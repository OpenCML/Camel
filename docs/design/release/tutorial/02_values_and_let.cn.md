# 第 2 章 · 值、类型与 `let`

写下的每个值，编译器都要知道它是什么类型。多数时候它自己推得出来；偶尔推不出，或者推出来不是你想要的，你就把类型写下来。这一章回答：写下一个值，编译器怎么看它？最后落到一条会一直影响你的规矩上：数值之间不做隐式转换。

## 值的各种写法

```camel
type Point = { x: int, y: int }

func main() sync {
    let n = 42                      // int，64 位整数
    let ratio = 0.75                // float，64 位浮点
    let ok = true                   // bool
    let name = 'camel'              // string
    let xs = [1, 2, 3]              // int[]
    let pair = (1, 'one')           // (int, string)
    let p: Point = { x: 3, y: 4 }   // 一个结构体

    println(n, ratio, ok, name)
    println(xs, xs[0], len(xs))
    println(pair, pair.0, pair.1)
    println(p, p.x + p.y)
}
```

```text
42 0.75 true camel
[1, 2, 3] 1 3
(1, one) 1 one
{ x: 3, y: 4 } 7
```

- `42` 是 `int`（`i64` 的另一种写法），`0.75` 是 `float`（`f64`），`true` 与 `false` 是 `bool`，`'camel'` 是 `string`；字符串用单引号或双引号都可以。
- 其他宽度的数值类型也有：`i8` 到 `i64`，`u8` 到 `u64`，`f16`、`f32`、`f64` 等。
- `[1, 2, 3]` 是数组，类型写 `int[]`；`(1, 'one')` 是元组，类型写 `(int, string)`，按位置取分量：`pair.0`、`pair.1`。
- `{ x: 3, y: 4 }` 是结构体。给类型起个名字：`type Point = { x: int, y: int }`。结构体与数组、元组在第 5、7 章细讲。
- `let` 后面的类型几乎总可以省略，编译器从初值推出来。需要的时候再写，比如要让一个结构体字面量是那个叫 `Point` 的类型。

## 数值之间不做隐式转换

```camel
func main() sync {
    let n = 42
    let ratio = 0.75
    println(float(n) * ratio)      // 31.5
    println(int(3.99))             // 3，向零取整
    println(string(n) + '!')       // 42!
}
```

要把一个 `int` 当 `float` 用，写 `float(n)`；转成别的类型同理：类型名就是转换函数，`i32(x)`、`f32(x)`、`string(n)`。把转换写出来，图上就多一个明确的节点，谁把什么变成什么都在明面上。

把 `int` 变量直接乘上 `float`，编译器不会替你转：

```camel
func scale(x: int) => float {
    return x * 1.5          // 错误：int 与 float 之间没有隐式转换
}
```

文本也不是数：`let x: int = '42'` 同样是类型错误，要写 `int('42')`，或者用能报告失败的 `parse_int('42')`（第 8 章）。

## 字面量跟着上下文走

唯一会随上下文变动的是字面量。字面量没有自己固定的类型，它依次取：期望的类型，二元运算中另一个操作数的类型，最后才是默认类型。

```camel
func main() sync {
    let a: float = 1 + 2.0     // 声明的类型是 float，两个字面量都按 float 读
    let b: f32 = 1             // 这个 1 是 f32 的 1
    println(a, b, 1.0 + 2)     // 3.0 1.0 3.0
}
```

变量不一样：变量有自己的类型，不跟着上下文变。所以字面量乘变量没有问题，变量乘另一种类型的变量要写转换。

字面量之间的运算在编译期按精确值计算，放不进目标类型是编译错误。

## `let` 与 `var`

```camel
let a = 1
a = 2                    // 错误：let 绑定的名字不能再赋值

var count = 0
count = count + 1
count += 10              // count += 10 就是 count = count + 10
```

`let` 的名字不能重新绑定；`var` 的名字可以。但要注意 `var` 在 Camel 里只是"会被重新绑定的名字"，值本身永远不可变：`count = count + 1` 是造了一个新值，让名字指向它。编译器把它化成值与值之间的连线，图上不为 `var` 建任何节点。

所以绝大多数程序用不到 `var`：要"改过的值"时，直接造一个新值（`{ x: 5, y: p.y }`、`concat(xs, [4])`）往往更好读。`var` 真正需要小心的是顺序，读到的是哪一次写的值，第 10 章回答。

## 字符串模板

用反引号写模板字符串，`${...}` 里放表达式，冒号后面可以写格式：

```camel
func main() sync {
    let c = 36.6
    println(`temperature: ${c:.1f}`)       // temperature: 36.6
    println(`${1 + 2} items`)              // 3 items
}
```

## 在图上

- 每个字面量在图上是一个常量节点：`42` 是一个节点，`[1, 2, 3]` 是一个节点，`{ x: 3, y: 4 }` 也是一个节点。
- `let` 不产生节点，只是给节点起个名字。`var` 也不产生节点，重新绑定就是把后面的读者接到新的值上。
- 类型转换是一个普通的算子节点。

## 练习

写 `to_fahrenheit(c: float)`，返回 `c * 9.0 / 5.0 + 32.0`，打印 `to_fahrenheit(100.0)`，再用模板字符串只保留一位小数打印 `to_fahrenheit(37.0)`。最后写 `let n = 3`、`let ratio = 1.5`，把两者相乘打印出来，想清楚要写什么才能通过编译。
