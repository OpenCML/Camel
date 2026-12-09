# 第 3 章 · 函数与管道

第 1 章说过：函数是一张子图，调用是图上的一个节点。这一章把函数写全：名字、参数、返回类型、递归、没有名字的函数，以及给函数做配置的 `with` 参数。要带走的一句话是：`a->f->g` 这样的链是数据流，它在图上就是一条路径。

## 用名字代替重复

```camel
func square(x: int) => int {
    return x * x
}

func fib(n: int) => int {
    return if n <= 1 then n else fib(n - 1) + fib(n - 2)
}

// 尾递归的求和：递归是写重复计算的一种方式
func sum_to(n: int, acc: int) => int {
    return if n == 0 then acc else sum_to(n - 1, acc + n)
}

func main() sync {
    println(square(7))
    println(fib(20))
    println(sum_to(100000, 0))
}
```

```text
49
6765
5000050000
```

- 返回类型写在参数表后面，用 `=> 类型` 引出，读作"交出"。`square` 的类型就是 `(x: int) => int`，它是一个值。
- 函数体的值就是最后一个表达式的值，所以最后一行写 `x * x` 与写 `return x * x` 意思一样。
- 重复的计算有三种写法：递归（这里）、`loop` 与 `each` 表达式（第 6 章）、`map` 这样的库函数（第 5 章）。
- 尾位置的调用不占栈，所以 `sum_to(100000, 0)` 递归十万层也没有问题。非尾递归（`fib`）同时打开的调用有一个可配置的上限，超过时程序带位置终止。
- 递归函数和被别的模块导入的函数必须写返回类型；其余的可以省略。

## 默认值与具名实参

形参可以有默认值，调用时可以按名字给实参：

```camel
func scale(x: float, by: float = 1.0) => float {
    return x * by
}

func main() sync {
    println(scale(3.0))              // 3.0
    println(scale(3.0, by: 2.0))     // 6.0
}
```

按名字给的实参写在按位置给的之后；有默认值的形参之后的形参也必须有默认值。

## 管道把数据写成一条链

`x->f` 就是 `f(x)`：左边的值成为右边函数的第一个实参。一串 `->` 读作"先算这个，再交给那个"：

```camel
func twice_of(x: int) => int { return x * 2 }

func main() sync {
    println(5->square->twice_of)       // twice_of(square(5)) = 50
    println(5->square->twice_of->string)
}
```

后面的函数还要别的实参时，写在括号里：`x->f(a, b)` 就是 `f(x, a, b)`。

管道不是语法糖。图上的一条路径本来就是"谁要谁的结果"，链条把这句话直接写在了源码里。

写法上还有一条小规矩：紧贴的绑得比留空格的紧，所以 `a + b->f` 是 `a + (b->f)`。看到的分组就是真实的分组。

## 函数是值，lambda 是没有名字的函数

函数可以放进名字里、传给别的函数。没有名字的函数写成 `func (参数) { 函数体 }`，花括号里最后一个表达式就是它的值：

```camel
func main() sync {
    let twice = func (x: int) => int { x * 2 }
    println(twice(21))                                  // 42

    println([1, 2, 3]->map<func (x) { x + 10 }>)        // [11, 12, 13]
    println([1, 2, 3, 4]->filter<func (x) { x % 2 == 0 }>)   // [2, 4]
}
```

lambda 出现在期望某个函数类型的位置时，参数类型可以省略，由上下文推出；推不出时才要写。函数还可以用 `<>` 组合：`f <> g` 先 `f` 后 `g`，与管道同向。

lambda 捕获的是创建那一刻的值，不能给外面的名字赋值。

## `with` 参数：函数的配置

尖括号里的参数叫 `with` 参数。普通参数（圆括号）是函数要处理的数据，`with` 参数是配置函数本身的东西：

```camel
with <factor: int>
func scale(x: int) => int {
    return x * factor
}

func main() sync {
    println(scale<3>(5))              // 15
    println(5->square->scale<2>)      // scale<2>(square(5)) = 50
}
```

`scale<3>` 是已经配好 `factor` 的那个函数，再作用到数据 `5` 上。`xs->map<f>` 里的 `f` 也是这样：映射函数是配置，数组是数据。`with` 参数也可以有默认值，也可以按名字给：`f<rounds: 16>`。

经验是：流过函数的数据写普通参数；权重、形状、开关、超参数、函数要调用的别的函数写 `with` 参数。后面讲求导时你会看到这个区分很有用。

尖括号必须紧贴前面的记号：`f<a>` 是带配置的 `f`，`f < a` 是比较。

## 在图上

- 一次调用是一个 `CALL` 节点；被调用的函数是它自己的子图，形参在子图入口是端口节点。
- `5->square->twice_of` 在图上就是常量 `5`，到 `square` 的调用，到 `twice_of` 的调用，由两条数据边接成一条路径。
- 递归没有特殊节点：`fib` 的调用点就在 `fib` 自己的子图里。
- 函数的行为由它自己决定：调用只是把这个子图放进更大的图里，不改变它自己的结构。

## 练习

写 `max_of(a: int, b: int)`，用一个 `if` 表达式返回较大的那个，打印 `max_of(3, 7)`。再用第 5 章的 `fold` 和它一起求 `[3, 9, 4]` 里的最大值。
