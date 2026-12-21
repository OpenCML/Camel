# 规则

规则是声明式的图改写：一句"改前 => 改后"说出意图，引擎负责找、查对错、跑得快（原则 11.2）。本篇写规则怎么声明、两边各是什么、`static` 与体、与函数有关的三种匹配，以及算子性质与标签这两种比规则更省事的声明。规则对效应的约束见 `rule-effects.cn.md`，怎样施加见 `application.cn.md`。

## 1. 声明

声明的文法见 [参考：图](../reference/graph.cn.md) 第 3.1 节。

<!-- camel-snippet: fragment: a rule declaration; is_real is a type predicate from the standard library -->

```camel
rule square::<T>(e: T) when is_real::<T>() { e * e => sqr(e) }
```

- `rule` 声明一个类型为 `Rule` 的值，规则集是 `Rule[]`，一律显式交给遍；规则也可以匿名；`#requires` 与 `rule_name` 一类读取函数的写法见 [参考：图](../reference/graph.cn.md) 第 3.1、3.2 节。
- **`<=>`** 表示两个方向都可以用；每个实例两个方向都只改写法，不是的实例作废（`writings.cn.md` 第 7 节）。

`(a + b) * (a + b)` 与 `let t = a + b; t * t` 编出同一张图，`square` 两处都改成 `sqr(a + b)`。

## 2. 形参

形参有四种：值形参（类型是节点身份 `Node<T>`）、常量形参、函数形参、体形参，另有类型形参与 `with` 形参；写法、含义与`when` 条件的规则见 [参考：图](../reference/graph.cn.md) 第 3.1、3.6 节。

设计上的要点：改写只看得到图，所以值形参是节点，右边只用这个值、不搬动算它的代码；要搬动代码，用体形参。三种来源不同的参数（类型形参由匹配到的类型决定、`const` 形参由程序里的常量决定、`with` 形参由选用规则的人决定），实例的键是"规则 + 类型实参 + `with` 值"，所以同一条规则在不同参数下是不同的实例，各自编一次。

## 3. 左边与右边

左边与右边的匹配规则、`static` 在右边的含义、失败时怎样处理见 [参考：图](../reference/graph.cn.md) 第 3.5 节。

两边用同一个前端编，所以写法差异在建图时就消掉（原则 2.5）：`(a + b) * (a + b)` 与 `let t = a + b; t * t` 编出同一张图，同一条规则两处都改。右边每匹配到一处实例化一次，与泛型在匹配处实例化是同一件事。`static` 在规则里与在普通代码、泛型里是同一个意思，造图时的求值只有一个求值器，设计见 [`static` 与 `constas`](../staging/static.cn.md)；被 `static` 标住的那一步做不了时这次应用作废，规则不因此出错。

## 4. 体

体变量写法、入口与 `where`、体能读什么、搬抄丢的区别见 [参考：图](../reference/graph.cn.md) 第 3.6 节。

体在**含义上就是函数**：它的足迹、能不能与别的代码交换、交给 `vmap` 一类变换时怎样处理，全部照函数的规则，不另立一套；它与外层共用帧、不设捕获表，只是存放上的不同（原则 4.3）。写法上不伪装成调用，是因为入口按名字接到放置处的绑定上，而不是按位置传实参。`hoist` 外提循环不变量一类的例子见参考。挪到循环外之后，循环一轮都不跑时它也会被算，这是"多执行"，引擎要求它可自由安排（[rule-effects.cn.md](rule-effects.cn.md) 第 2 节），不满足这一处就不改。

## 5. 与函数有关的三种匹配

三种匹配（函数形参匹配一次调用、对函数值 `match`、规则里写出的具体函数名）见 [参考：图](../reference/graph.cn.md) 第 3.7 节。

设计上的要点：函数形参让直接调用、经函数值的调用、算子的应用一视同仁（原则 10.4"拼写不算结构"）；特化写成右边的一个新函数字面量，新函数按结构去重（图没有编号身份，两张图是否相同只看内容，原则 2.3），引擎认出"函数字面量里 `static` 展开被调者、部分实参是常量"这个形状，直接落到内核的特化原语。哪些调用点值得特化，由挑选参数决定（[application.cn.md](application.cn.md) 第 5 节）。改一个函数自己的形状不是"这段换那段"的等式，所以写成对函数值的 `match`；规则在改写时不读名字，要按"是哪一个函数"挑改写的对象，把函数值交给变换，或在声明上贴标签由条件读。

## 6. 算子性质声明

交换、结合、单位元、分配、逐元素是算子的性质，记在算子记录上（原则 8.8），不写成规则（读法与函数名见 [参考：图](../reference/graph.cn.md) 第 3.8 节）。一条性质顶一族规则；匹配器按多重集匹配交换、结合的算子，饱和不会因为交换、结合规则来回生成写法而爆炸。其余的等式与窥孔写规则。

## 7. 调度与意图标签

规则是全程序的"见到这个形状就改"，说不出"只改这一个循环"；按名字挑又违反原则 10.4。用户对自己某段代码的意图，最直观的是在那里写一句要什么，这就是调度、意图与表示三类标签（写法见 [参考：图](../reference/graph.cn.md) 第 3.8 节）。

它们都不是核心的标准标签，各归读它的库（原则 9.2：标签的含义由声明它的库定义）：`#inline`、`#noinline` 归 `std::opt` 的内联，`#columns` 归列存库，调度标签归标准库里的调度模块，用时从声明它的库导入。调度模块声明 `#unroll`、`#tile`、`#fuse` 并给出读它们的遍，这个遍是 `std::opt` 的一步（`optimizer/std-opt.cn.md`）。`tiles` 是 AI 领域库，是这组标签的另一个读者：它导入调度模块的标签声明来读；调度模块与 `std::opt` 都不认识 `tiles`，依赖只从领域库指向标准库，`std::opt` 不包含 `tiles::compile`。

**读法只有两种**，引擎不为标签加能力：规则的 `when` 条件与挑选参数里的 `charge`（`#inline` 的调用在内联预算里记为零，[application.cn.md](application.cn.md) 第 5 节）。

调度库按标签展开的规则，份数从标签的实参取：

<!-- camel-snippet: fragment: the schedule library's rule for #unroll; range and tag_arg are library functions -->

```camel
export tag unroll(n: int) on nodes

rule unroll_tagged::<S>(a: S, n: int, body e(s: S, i: int) => S) when tagged::<unroll>(e) {
    loop s = a for i in 0 .. n do e  =>  {
        let k = static tag_arg::<unroll>(e)
        let m = n / k * k
        let h = loop s = a for j in range(0, m, k) do
                    static loop u = s for d in 0 .. k do (e where s = u, i = j + d)
        loop s = h for i in m .. n do e
    }
}
```

主循环每轮展开 `k` 份（`e where s = u, i = j + d` 把入口换成这一份的状态与下标），余下的 `n - m` 轮留给后面的循环。

- 读标签的遍按标签改一次，用完去掉标签（原则 9.6），展开出来的循环不会再被展开。
- 规则自己的条件（执行账、`commute`）照查，条件不成立就不改；读标签的遍可以给出它自己的诊断，说出是哪个条件。带数组写入的有序 `loop` 上贴了 `#tile`，读标签的遍提示改写成 `each`（`docs/design/release/optimizer/loops.cn.md` 第 1 节）。
- 贴了标签而流水线里没有读它的遍，标签不起作用：用不用某个遍是用户的选择，标签不声明读它的遍，遍也不声明读哪些标签。
- 改写之后标签按取交集留在新节点上（`rule-effects.cn.md` 第 5 节）。
- 标签的实参（份数、块长）就是自动调优的搜索空间。
