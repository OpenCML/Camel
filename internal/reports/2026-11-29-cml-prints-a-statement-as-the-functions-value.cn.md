# `std::cml` 把语句位上的 `println` 打成函数的返回值

2026-11-29，`lane/editview-block`。`feat/trans/cml` 的 `print_and_recompile`、`print_then_run_agrees_with_the_origin`
两条红（`cml_contract.py:265` 断言"打印出的程序运行起来和原程序一样"）：打印出的程序比原程序**多跑出一行 `two`**。

## ① 现象

```
AssertionError: ('linear.cml', 'the printed program does not run like the original',
  ('bonus = 24\ntwo 23 23 true 24 points\n', 0),
  ('bonus = 24\ntwo 23 23 true 24 points\ntwo\n', 0))
```

原程序末行是 `…points\n`，打印版是 `…points\ntwo\n`。多出的 `two` 是 `name`（`labels[2]`），也就是
**打印出的 `main` 把自己的返回值打了出来**——原程序根本没有返回值。

## ② 最小复现

`test/cases/trans/cml/linear.cml`，`camel <file> std::cml std::nop` 的输出（28 行，原文）：

```
let scale: int = 3

func shift(value: int, delta: int) => int {
    let base: int = value * scale
    return base + delta
}

func describe(score: int) => string sync {
    var bonus: int = 1
    let cml1: int = bonus + score
    println('bonus =', cml1)
    return string(cml1) + ' points'
}

func main() => string sync {
    let base: int = 7
    let shifted: int = shift(base, 2)
    let labels: string[] = ['zero', 'one', 'two']
    let point: { x: int, y: float } = { x: shifted, y: 1.5 }
    let pair: (int, float) = (shifted, 2.5)
    let name: string = labels[2]
    let px: int = point.x
    let first: int = pair.0
    let ok: bool = shifted > 5 & shifted < 100
    let text: string = describe(shifted)
    return println(name, px, first, ok, text)
}
```

- **第 15 行 `func main() => string sync {`**：原程序是 `func main() sync {`（无返回类型）；
- **第 26 行 `return println(name, px, first, ok, text)`**：原程序这一句是**语句**，值被丢弃。

## ③ 上游判据

`src/stdlib/prelude.cml`：**`println` 的声明返回 `T`**，而且全历史只有一笔、从未改过：

```
10c9d41558  2026-11-22  export func println::<T>(x: T, ...rest): T panic
```

（`git log -S'func println' -- src/stdlib/prelude.cml` 只命中这一笔。所以"声明在变"这个最像的解释被排掉了。）

于是：**语句位上的 `println(...)` 在图上是一个值**（类型 = 第一个实参的类型），而**入口函数保不保留末句的值**，
决定打印器写出 `func main() => T sync { … return println(...) }`。`linear.cml` 里第一个实参是 `name`（`string`），
所以打印出来是 `=> string`，程序运行时就把这个返回值打出来——多出的正是 `two`。

**这是语义问题，不是打印器**：语句位上的 `println` 该不该在图上留下值、入口该不该把它当返回值，
要由决策者定（`docs/design-principles.cn.md` 是判据）。

## ④ 基线绿（绿点上没有这个症状）

`e095299875`（`R-2026-11-26-24` 记的绿点），`git switch --detach` 后**用该尖自己的驱动、精简参数**
（`-Path … -Plan … -Tier fast -Jobs 1`，不带任何新旗——跨版本驱动会把驱动差异混进读数）：

```
BUILD_EXIT=0
[PASS] linear.print                                         129.79 ms
[SUMMARY] total: 1, pass: 1, fail: 0
```

## ⑤ 这不是哪一笔引入的

四个尖上同一份 `linear.cml` 的打印，`main` 的返回类型（非单调）：

```
35c811ebe1   func main() => int sync {      return println = False
6961888903   func main() => string sync {   return println = True
5a2aebd574   func main() => int sync {      return println = False
e4a6eeec9f   func main() => string sync {   return println = True
```

⇒ **摆动的是"入口保不保留末句的值"，不是打印器，也不是某一笔 gir 改动**。不要在这条上找"元凶那一笔"：
把它记成"由某笔引入"会指向错误的地方，下一轮会重走一遍。

## 怎么查的（下次照做，省一轮）

1. `git log -S'func println' -- src/stdlib/prelude.cml` —— **一次问到底**"声明有没有变过"（只有一笔、从未改）；
2. 基线那格**宁可 detach 重跑**，也不用新尖的驱动去跑旧尖（驱动差异会混进读数）；
3. 四个尖读数**非单调**时，**不要挑一格当元凶**——先问"变的是什么"，再问"哪笔"。