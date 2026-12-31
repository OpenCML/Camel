# 并行与循环变换

融合、拆分、交换、分块、外提、强度削减、分支转选择——循环与分支的重组怎样写、什么时候合法。本篇先讲并行与调度的主路：计算写成按下标定义，变换的合法性就只看到资源一级；再给标准库里的循环规则。规则、体变量、`where` 的写法见 `graph-editing/rules.cn.md`，规则对效应的约束见 `graph-editing/rule-effects.cn.md`。

## 1. 主路：`each` 与按下标定义

**能否并行由程序写出。** `each` 是程序对"各轮不定先后"的声明（原则 4.2）。计算写成按下标定义，即 `each` 或推导式，每一轮只交出自己那个元素，那么分块、交换、融合永远合法，调度标签作用其上不需要额外的分析。这是 Camel 不是命令式语言带来的优势：并行不靠分析推出，靠写出。

其余几种计算各有原生写法：

- **归约与可结合的递推**：`fold`、`pairwise_fold`、`pairwise_scan`；`reassociate` 默认允许及其含义见 [参考：重复](../../reference/repetition.cn.md) 第 10.1 节。
- **不可结合的递推**：本质串行，写 `loop`。
- **二维波前**：外层 `loop` 沿反对角线走，内层 `each`；或由库给 `wavefront`。

带数组写入的有序 `loop` 仍然合法，按写法执行，但不被分块或交换；在它上面贴 `#tile`，读标签的遍提示改写成 `each`。`tiles` 的内核写法也走按下标定义，原地更新交给存储复用（原则 3.5）。

**合法性只到资源一级**：两段代码能否交换，看它们在资源上的足迹（`commute`），足迹在类型里。按下标定义时各轮本来就互不冲突，所以资源一级就够了；不做下标一级的访问事实与多面体分析。

**图盲**：`EACH` 不论是程序写的还是遍造的，都表示各轮之间不定先后，图上不记来历（原则 2.3、4.2）。把 `loop` 改成 `each` 是优化器的一条规则（第 2 节的 `unorder` 一类），条件是各轮互不冲突，并且各轮不写，或不会故障且已知终止：有写又会故障时，`loop` 停在故障那一轮，`each` 里别的轮可能已经写过，这不是保持含义的精化（原则 10.5），遍造出的 `EACH` 与程序写的一样对待。

## 2. 标准循环规则

下面是标准库里的循环规则（节选），都写成规则加体变量。区间两端都写时留空格（原则 6.1）。

**改成无序**：各轮互不冲突、并且各轮不写或不会故障且已知终止的有序推导式改成 `each`。规则只写交换这一个条件；写与故障、终止的先后由引擎在匹配处统一查（`docs/design/graph-editing/rule-effects.cn.md` 第 4 节），把一轮的写移到另一轮可能的故障之前时，这一次不施加。

<!-- camel-snippet: fragment: the unorder rule; commute(e, e) asks whether two rounds of e can be exchanged -->

```camel
rule unorder::<X, R>(xs: X[], body e(x: X) => R) when commute(e, e) {
    [e for x in xs] => each for x in xs do e
}
```

标准库里的这一条对迭代空间是泛型的，数组与范围共用它：形参写成 `xs: S`，体的入口类型由 `S` 算出（与 `fold` 的元素类型同一个类型函数），不为范围另写一条。

`commute` 只答资源上的访问。变量不必另问：轮里改外层的 `var`，在图上就是循环的状态，左边写的是没有状态的循环，这样的循环匹配不上。

**生产者与消费者融合**：中间数组消掉。

<!-- camel-snippet: fragment: producer-consumer fusion -->

```camel
rule fuse::<X, A, B>(xs: X[], body f(x: X) => A, body g(y: A) => B) when commute(f, g) {
    each for y in (each for x in xs do f) do g  =>  each for x in xs do { let y = f; g }
}
```

`g` 的入口 `y` 在左边接外层 `each` 的变量，在右边接 `let y`；按下标定义时 `f`、`g` 都纯，条件自然成立。`f`、`g` 有写又可能故障时由引擎挡住（`docs/design/graph-editing/rule-effects.cn.md` 第 4 节），规则里不用写。

**两个有序循环融合**：反着用就是拆分。

<!-- camel-snippet: fragment: fusing two ordered loops -->

```camel
rule fuse_loops::<X>(xs: X[], body f(x: X) => void, body g(x: X) => void) when commute(f, g) {
    { loop for x in xs do f; loop for x in xs do g }  =>  loop for x in xs do { f; g }
}
```

左边每一轮的 `f` 都在每一轮的 `g` 之前，右边交错；没写 `commute(f, g)` 时定义处报 `rule-effects.cn.md` 第 4 节的那条错。

**交换嵌套**：`js` 是值形参，右边放在 `i` 的循环外面，所以只匹配不依赖 `i` 的迭代空间。

<!-- camel-snippet: fragment: loop interchange; swap_axes is a library function -->

```camel
rule interchange::<I, J, R>(is: I[], js: J[], body e(i: I, j: J) => R) {
    each for i in is do each for j in js do e  =>  swap_axes(each for j in js do each for i in is do e)
}
```

**分块**：整块与余数分开，内层的长度固定，按下标定义的形状不变。

<!-- camel-snippet: fragment: tiling an each loop; flatten and concat are library functions -->

```camel
with <size: int>
rule tile_each::<R>(n: int, body e(i: int) => R) when size > 1 {
    each for i in 0 .. n do e
        =>  concat(flatten(each for b in 0 .. (n / size) do
                               each for j in 0 .. size do (e where i = b * size + j)),
                   each for i in (n / size * size) .. n do e)
}
```

**强度削减**：乘法换成每轮加一次。

<!-- camel-snippet: fragment: strength reduction -->

```camel
rule strength::<S>(a: S, n: int, const c: int, body e(s: S, i: int, m: int) => S) {
    (loop s = a for i in 0 .. n do { let m = i * c; e })->last_or<a>
        =>  { let (r, _) = (loop s = a, m = 0 for i in 0 .. n do (e, m + c))->last_or<(a, 0)>; r }
}
```

`e` 的入口 `m` 在左边接 `let m = i * c`，在右边接新的循环状态 `m`。

**有序累积改成两两合并**：

<!-- camel-snippet: fragment: regrouping an ordered accumulation; needs the reassociate permission -->

```camel
#requires(reassociate)
rule regroup::<X, T>(xs: X[], init: T, op: (a: T, b: T) => T, body e(x: X) => T)
    when is_float::<T>() && associative(op) && commute(e, e)
{
    loop acc = init for x in xs do op(acc, e)
        =>  if len(xs) == 0 then init else op(init, pairwise_fold(each for x in xs do e, op))
}
```

`pairwise_fold` 不带初值、空数组是故障，所以右边先判空。

**分支转选择**：两臂都算再选，引擎要求两臂可自由安排；值不值得由代价定。

<!-- camel-snippet: fragment: turning a branch into a select -->

```camel
rule to_select::<T>(c: bool, body a => T, body b => T) { if c then a else b => select(c, a, b) }
```

**两臂的公共前缀**：`v` 在左边出现两次，两臂里要是同一段代码。

<!-- camel-snippet: fragment: factoring a common prefix out of the two arms of a branch -->

```camel
rule common_prefix::<P, T>(c: bool, body v => P, body a(k: P) => T, body b(k: P) => T) {
    if c then { let k = v; a } else { let k = v; b }  =>  { let k = v; if c then a else b }
}
```

每条执行路径上 `v` 原来恰好执行一次、现在也恰好一次，只查先后。

**外提循环不变量**与**按常数展开**见 `graph-editing/rules.cn.md` 第 3、4 节；标签驱动的展开（`#unroll`）见同篇第 7 节。
