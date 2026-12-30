# 内联、特化与去虚化

这三件事都改调用：内联把被调函数的体拼进调用处，特化为"被调者加已知的常量实参"另造一份，去虚化把经函数值的调用改成直接调用。它们是同一类"在建图时做掉已知的部分"，所以写成规则，落到内核的几个原语；哪些调用点值得改，由挑选参数与程序级事实决定。规则的写法见 `graph-editing/rules.cn.md`，挑选参数见 `graph-editing/application.cn.md` 第 5 节。

## 1. 内核原语

规则右边的 `static` 调用、函数字面量的去重、`edit` 里的 `inline` 与 `outline`、去函数化的分派共用这组内核原语：

- 内联一次调用（含捕获、效应、同步链、出口 `GATE` 的接线）；
- 把一组纯节点提成新函数；
- 按调用处特化（一份一键）；
- 把经值的调用改成直接调用；
- 整图与跨图克隆。

内联不改变哪些效应执行、同一资源上的先后；`try` 块是它自己的子图，内联不把它溶进外层（原则 3.6）。

## 2. 内联

内联写成一条规则，右边是一次 `static` 调用：

<!-- camel-snippet: fragment: the unfold rule; recursive and tagged are facts -->

```camel
rule unfold::<...P, R>(...xs: ...P, h: (...P) => R) when !recursive(h) && !tagged::<noinline>(h) && !tagged::<jvp>(h) && !tagged::<vjp>(h)
        && !tagged::<transpose>(h) && !tagged::<vmap>(h) {
    h(...xs) => static h(...xs)
}
```

- 一条规则管所有的调用：实参是一个包（[规则](../graph-editing/rules.cn.md) 第 2 节），所以有几个实参都展开，挑选参数里的 `score`、`charge` 也只写一次。
- 被调函数已知时，把它的体拼在调用处，实参接到形参上，再把已知的部分算掉；实参全是常量、被调者可自由安排时，结果就是一个常量。
- 递归的函数不展开：`recursive(h)` 回答"会不会经调用回到自己"。
- 带规则标签（`#jvp`、`#vjp`、`#transpose`、`#vmap`）的函数不展开：标签给的规则是这个函数的导数或批处理形式，变换要在调用处读到它（原则 12.1），展开就把它读不到的函数体拼进了调用处。
- 用户对自己函数的意图是 `#inline`、`#noinline`：前者的调用都展开、不计预算，后者都不展开。它们由 `std::opt` 的内联读。

**内联预算**：展开是代码增长，不能无限。标准库的 `opt::inline` 把这条规则交给挑选参数：

<!-- camel-snippet: fragment: the inlining pass as the standard library writes it -->

```camel
with <growth: int = 4096>
export func inline::<F>(f: F) => F! when is_function::<F>() {
    return f->rewrite<[unfold],
        score: func (m: Match<unfold>) => int { 0 - size(m.h) },
        charge: func (m: Match<unfold>) => int { if tagged::<inline>(m.h) then 0 else size(m.h) },
        budget: growth>
}
```

小的先展开，贴了 `#inline` 的不计预算，总增长不超过 `growth`。"值不值得"的门槛（`size(h)`、是否递归）是单个匹配的事，写在规则的条件里；"按收益排、预算内取"是全局的事，由参数交给引擎。

**别的取舍**：要看全体候选才能定的取舍（背包、按剖析数据、按设备切分），先 `matches<unfold>(f)` 取出匹配、用普通代码挑，再 `rewrite<[unfold], at: picks>`；逐处的写在 `edit` 里用 `apply<unfold>(n)`（`graph-editing/application.cn.md` 第 3、4 节）。

## 3. 特化

特化写成右边一个新函数字面量，里面 `static` 展开被调者：

<!-- camel-snippet: fragment: the specialize rule -->

```camel
rule specialize::<A, B, R>(const k: A, y: B, h: (p: A, q: B) => R) when size(h) <= 64 {
    h(k, y)  =>  (func (q: B) => R { static h(k, q) })(y)
}
```

`power(x, 3) + power(y, 3)` 的两处调用得到同一个新函数：它的体是 `power` 的体、`n` 定成 3、已知的部分已经算掉。新函数按结构去重，两处造出的是同一个；引擎认出"函数字面量里 `static` 展开被调者、部分实参是常量"这个形状，直接落到内核的特化原语。

**特化配额**：被调得多的先选；同一个（被调者，常量）只在第一次被选时用掉一份配额：

<!-- camel-snippet: fragment: the specialization quota -->

```camel
with <quota: int = 16>
export func specialize_calls::<F>(f: F) => F! when is_function::<F>() {
    return f->rewrite<[specialize],
        score: func (m: Match<specialize>) => int { calls(m.h) },
        key:   func (m: Match<specialize>) { (m.h, m.k) },
        budget: quota>
}
```

条件里的 `calls(h)`、`same_const(h, i)` 是程序级事实：被调用的处数，第 `i` 个形参在各调用处是否同一个常量（`docs/design/graph-editing/facts.cn.md` 第 4 节）。

## 4. 去虚化

经函数值的调用 `h(x)`，若"这个函数值可能是哪几个函数"的程序级事实说它只可能是一个函数，就改成对那个函数的直接调用。它是规则加事实：事实在条件里查，开火时改成直接调用，不是一个专门的遍。去虚化之后，内联与特化才能看到被调者的体。

程序级事实的范围是交给遍的函数与从它能到达的函数；它自己的形参、`export func` 的形参来自看不见的调用者，一律未知；函数值交给看不见内部的原生算子、运行时才造出的函数同样未知。"未知"的地方去虚化不改，留给去函数化（`defunctionalization.cn.md`）。

## 5. 与别的步骤的次序

- 内联发生在 `split` 之前时，`#recompute` 的标记可能随之丢失，变换给警告（`transforms/`）。
- 带多种写法的函数上，`unfold`、`specialize` 展开一个已饱和的纯函数时，被调者的写法一并进来；被调者带访问的，展开要往骨架上加访问，是改写型，在多写法的函数上作废（`graph-editing/writings.cn.md` 第 7 节）。
