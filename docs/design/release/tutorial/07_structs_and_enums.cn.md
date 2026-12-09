# 第 7 章 · 结构体、元组、`enum`、映射与集合

到上一章为止，值大多是零散的：一个数、一段文字、一个数组。要给真实的东西建模，一条记录、一张键到值的表、几种可能之一，就要把几个值组成一个值。这一章讲这几种组合方式，以及让它们好用的一条规则：`==` 比的是内容。

## 结构体与元组

结构体用名字读字段，元组按位置读分量：

```camel
type Point = { x: int, y: int }

func main() sync {
    let a: Point = { x: 3, y: 4 }
    println(a, a.x + a.y)                 // { x: 3, y: 4 } 7

    let pair = (1, 'one')
    println(pair, pair.0, pair.1)         // (1, one) 1 one
}
```

- `type Point = { x: int, y: int }` 给结构体起了名字。有名字的结构体是一个新类型，身份是名字加声明它的模块：两个结构相同、名字不同的结构体之间要显式转换（`m as Seconds`）。没有名字的结构体值可以直接当成结构相同的命名类型用。
- 元组没有名字，适合"临时把两个值放在一起"。元组、数组、函数类型和 `type 名字 = 已有类型` 起的别名，按结构比较。
- 两种都可以嵌套，也可以放进数组和映射里：`[('bob', 31), ('alice', 28)]` 是一个元组的数组。
- 值不可变。要"改"一个字段，造一个新结构体：`{ x: 5, y: p.y }`。如果这个值是 `var` 名字，路径赋值 `p.x = 5` 的含义是"用改好的新值整体替换 `p`"，值语义不变。

## `enum`：几种可能之一

一个值可能是几种形状之一时，用 `enum`。每个变体有名字，可以带数据：

```camel
type Shape = enum {
    Circle(float),
    Rect { w: float, h: float },
    Empty,
}

func area(s: Shape) => float {
    return match s {
        case Shape::Circle(r)     => 3.14159 * r * r
        case Shape::Rect { w, h } => w * h
        case Shape::Empty         => 0.0
    }
}

func main() sync {
    println(area(Shape::Rect { w: 2.0, h: 3.0 }))     // 6.0
    println(area(Shape::Empty))                        // 0.0
}
```

用 `match` 拆开一个 `enum`：每个 `case` 写一个变体，并把它带的数据绑定成名字。列全所有变体，就不必写 `case _`；漏了一个，编译器会指出来。

`enum` 可以带类型参数，也可以递归：`type Tree<T> = enum { Leaf, Node(Tree<T>, T, Tree<T>) }`。Camel 没有在运行时判断"这个值是什么类型"的能力，也没有任意的联合类型：值可能是几种之一，就用带标签的 `enum`。

## 映射与集合

`Map<K, V>` 与 `Set<T>` 是内建类型，用 `as` 从数组造出来：

```camel
func main() sync {
    let ages = [('bob', 31), ('alice', 28)] as Map<string, int>
    println(ages)                                // {alice: 28, bob: 31}，按键排序
    println(ages['alice'] ?? 0, ages['carol'] ?? 0)   // 28 0

    let more = ages->put<'carol', 45>->remove<'bob'>
    println(more, len(more))                     // {alice: 28, carol: 45} 2
    println(ages)                                // 没变：每个操作都返回新值
    println(keys(more), values(more))            // [alice, carol] [28, 45]

    let seen = [3, 1, 2, 3, 1] as Set<int>
    println(seen, seen->contains<2>, seen->contains<9>)   // {1, 2, 3} true false
    println(union(seen, [9] as Set<int>), intersect(seen, [1, 9] as Set<int>))   // {1, 2, 3, 9} {1}
}
```

- 读一个键写 `m['alice']`，得到的是 `int?`：键可能不在。`?? 0` 给一个替代值，下一章讲这个 `?`。
- `put`、`remove`、`contains` 都返回新值，原来的映射不变。映射与集合没有就地修改的版本；值没人共享时，实现会在原处更新。
- 映射按键排序遍历与打印，`keys`、`values` 也按这个顺序给出：同一份数据每次打印都一样。能作键的是整数、布尔、字符串，以及由它们组成的元组；所有字段都可作键的 `enum` 也可以。
- 用 `Map` 数词频，就是在一个空映射上折叠 `put`：

  ```camel
  func tally(words: string[]) => Map<string, int> {
      return words->fold<func (acc: Map<string, int>, w: string) => Map<string, int> {
          acc->put<w, (acc[w] ?? 0) + 1>
      }, [] as Map<string, int>>
  }
  ```

## `==` 比内容

两个值相等，看的是内容一样，不是它们是不是同一块数据：

```camel
let a: Point = { x: 3, y: 4 }
let b: Point = { x: 3, y: 4 }
println(a == b)                    // true
println((1, 'one') == (1, 'one'))  // true
println([1, 2] == [1, 2])          // true
```

数组、元组、结构体都按内容逐个比较，元素类型本身要能比较。函数值没有身份，不能比较。浮点元素按浮点的规则，含 `nan` 的数组不等于它自己。

还有一个 `===`，它是逐元素的相等：对两个数组，结果是同形状的 `bool` 数组。`a == b` 就是"形状相同并且 `a === b` 处处为真"。

## 在图上

- 结构体与元组的构造在图上是一个节点，输入是各个字段的值；取字段（`a.x`）也是一个节点。所以"造一个结构体再取一个字段"在图上可以被看穿并化简。
- `enum` 的 `match` 是一个分支节点：每个变体一条臂，臂的入口接着变体带的数据。
- 映射与集合的构造、`put`、`contains` 各是一个节点；它们返回新值，所以图上没有"被改过的那个映射"，每一次改动都是一条新的路径。

## 练习

1. 数一数 `['fig', 'pear', 'fig', 'apple', 'fig']` 里每个词出现了几次，结果应是 `{apple: 1, fig: 3, pear: 1}`。
2. 定义 `type Expr = enum { Num(int), Add(Expr, Expr), Mul(Expr, Expr) }`，写 `eval(e: Expr)` 算出它的值。
