# 规则的施加

规则只说"什么换成什么"；在哪里施加、施加几次、同一处有几条规则都能改时选哪条，是施加的事。本篇写 `rewrite`、`saturate`、`extract`、`apply`、`matches` 这组函数，挑选参数，同一处撞上的处理，动作规则，以及全局决策的三条路。声明在 `rules.cn.md`，带多种写法的函数上的含义在 `writings.cn.md`。

## 1. 一览

规则集是普通的 `Rule[]`，调度是普通的函数，都是遍（原则 11.2）：

`rewrite`、`saturate`、`extract`、`run`、`check`、`matches` 与策略组合子的含义见 [参考：图](../../reference/graph.cn.md) 第 3.2 节（`ordered: bool = false` 参数亦见该节）。另有 `apply<r>(n)`：以写法 `n` 为根试规则 `r` 一次（第 3 节）。`rewrite`/`run`、`saturate`/`extract` 与 C++ 写的优化遍共用一个重写核心，动作规则也建在它上面；`matches` 见第 4 节，策略组合子见第 8 节。

`f->rewrite<[mul_one]>` 是函数调用，写进流水线是命令行上的遍，参数写法同一套（原则 10.3）：`f->std::opt<rules: [negate]>` 与 `std::opt rules=[mylaws::negate]`。

## 2. `rewrite`

一轮的含义（按规范顺序找匹配、施加前重新核对、到不动点或预算花完结束、每次施加是"被匹配的写法换成右边"、全成或全不成）见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。结果确定，是因为引擎按规范顺序与规则顺序进行，匹配顺序与平局都按规范编号（原则 10.4）决定。

## 3. `apply<r>(n)`：命令式挑哪里，规则管怎么改

`apply<r>(n)` 的含义（试一次、交回是否施加、失败只落在这次应用上）见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。它让"挑哪里"由命令式的代码决定，"怎么改"仍由规则管：匹配、条件、执行账、实例化都由引擎做，施加的这一步按"规则改写"那一档提交（[edit.cn.md](edit.cn.md) 第 4 节）。

<!-- camel-snippet: fragment: expanding only the hot call sites; hot and profile are the surrounding program's -->

```camel
// 按剖析数据挑出热的调用点，只展开它们
let g = edit d from f {
    nodes(d)->filter<func (n: Node) => bool { hot(n, profile) }>
            ->foreach<func (n: Node) { let _ = apply<unfold>(n) }>
}
```

`f` 带多种写法时，被调者不带访问的热调用展开后换进去；被调者带访问的，展开要往骨架上加访问，那次 `apply` 作废、交回 `false`，块照常完成。

## 4. `matches` 与 `at:`

`matches<r>(d)`、`Match<r>` 与 `rewrite<r, at: picks>` 的含义见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。匹配与节点一样是图内部的身份，只活在 `edit` 块与规则里，类型检查保证它离不开作用域（原则 11.2、11.3）；匹配出不了块，所以不会把一版上取出的匹配用到另一版上，不需要记版本。

**语义与实现分开。** `rewrite<r, at: ms>` 在语义上定义成按规范顺序对每个挑出的匹配的根各 `apply<r>` 一次；实现走原生的批量路径：一份草稿、一次提交、原生匹配，不经 Camel 层的循环。这样两种写法只有一套含义，而性能不取决于写法；性能热点在匹配器（按根算子建索引、只看改动过的节点），不在 `edit` 与 `rewrite` 之分。

## 5. 全局决策

内联预算、特化配额这类决定，单个匹配看不出该不该改。三条路都有，按需要选。

**甲、`rewrite` 的挑选参数**：常见的"按收益排、预算内取、同一键只计一次"，写成参数，引擎原生做。

<!-- camel-snippet: fragment: the selection parameters of rewrite -->

```camel
f->rewrite<rules, by: std::cost, score: s, charge: c, budget: b, key: k>
```

各参数（`by`、`score`、`charge`、`key`、`budget`）的含义与一轮怎样选见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。`charge` 记的是改这一处花掉多少预算（像背包问题里的重量），不是程序的运行代价；"代价"只指 `extract` 与 `by:` 收的代价函数。`by:` 回答"这一处换成哪一种写法"，`charge`、`score`、`budget`、`key` 回答"改哪些地方"。挑选不影响正确性：每个候选都是一条检查过的规则的实例，排序与取舍只影响快慢。

<!-- camel-snippet: fragment: the inlining budget and the specialization quota as the standard library writes them -->

```camel
// 内联预算：小的先展开，贴了 #inline 的不计预算，总增长不超过 growth
with <growth: int = 4096>
export func inline::<F>(f: F) => F! when is_function::<F>() {
    return f->rewrite<[unfold],
        score: func (m: Match<unfold>) => int { 0 - size(m.h) },
        charge: func (m: Match<unfold>) => int { if tagged::<inline>(m.h) then 0 else size(m.h) },
        budget: growth>
}

// 特化配额：被调得多的先选；同一个（被调者，常量）只在第一次被选时用掉一份配额
with <quota: int = 16>
export func specialize_calls::<F>(f: F) => F! when is_function::<F>() {
    return f->rewrite<[specialize],
        score: func (m: Match<specialize>) => int { calls(m.h) },
        key:   func (m: Match<specialize>) { (m.h, m.k) },
        budget: quota>
}
```

"值不值得"的门槛是单个匹配的事，写在规则的条件里；"按收益排、预算内取"是全局的事，由参数交给引擎。

**乙、取出全部匹配，用普通代码挑**：要看全体候选才能定的取舍（背包、按剖析数据、按设备切分），挑选写成普通 Camel 代码，改动仍经规则与检查。

<!-- camel-snippet: fragment: choosing matches with ordinary code; knapsack is a library function -->

```camel
func specialize_some::<F>(f: F) => F! when is_function::<F>() {
    return edit d from f {
        let ms = matches<specialize>(d)                  // 原生匹配器，匹配只活在这个块里
        let picks = knapsack(ms, func (m: Match<specialize>) => int { calls(m.h) },
                                 func (m: Match<specialize>) => int { size(m.h) }, 2048)
        rewrite<[specialize], at: picks>(d)              // 只在挑出的这些地方改
    }
}
```

**丙、饱和加按代价提取**：要全局最优时，`f->saturate<rules>->extract<cost>`。饱和只加等价写法，提取为每个值挑一种，被多处读的同一个值只算一次代价（`optimizer/saturation.cn.md`）。

## 6. 同一处几条规则

撞上的处理（按根算、三步挑法、歧义与代价）见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。胜出的只取决于写明的代价与结果的内容，与"是否更具体"、规则在数组里的位置无关，规则也不带优先级：这样同一组规则在任何次序下结果相同。

**结果的规范形式**是新写法连同为它新建的节点按原则 10.4 走出的序列，外面已有的值按它们在当前函数规范顺序里的编号出现，与 `std::jgir canonical=true` 打印的是同一种；"靠前"是它的字典序。

候选要实例化才知道结果与类别。声明式候选在临时区建出右边。动作规则候选**试跑**：各自在本轮开始时的草稿上、在自己的临时区里跑，新节点与块里的 `equate` 记在各自的账上（饱和的候选里 `equate` 按名拒，见第 7 节），彼此看不见，先跑谁不影响结果；碰到第一个只改写法以外的操作就停，它是改写型候选；块中途失败就当没匹配上；挑出胜者后，其余的临时区整块丢掉；胜者施加前重新核对根、绑定与它读到的值都还在。只有一个候选时不试跑，直接施加。

<!-- camel-snippet: fragment: two additive rules colliding at one place -->

```camel
rule double_add(x: int) { x * 2 => x + x }
rule double_shift(x: int) { x * 2 => x << 1 }
let g = f->rewrite<[double_add, double_shift], by: std::cost>    // 按 CPU 的代价取 x << 1
let h = f->rewrite<[double_add, double_shift]>                   // 同一处撞上，没写代价：报错
let k = f->rewrite<[hoist]>    // 循环体里有两个不变的子式：按规范顺序先提一个，下一轮再提另一个
```

## 7. 动作规则

动作规则的右边是 `edit { … }`：规则找位置，块里用节点级的算子做声明式写不出的事。匹配到的值要在块里用，就在左边用 `let` 起名；块里还能用规则的形参。块的值就是匹配到的值的新写法；一次应用全成或全不成；它的地位同遍，`check` 不给"已证明"，采样检验。

动作规则的应用（保存点、全成或全不成、块里的查询、只能写自己的草稿）见 [参考：图](../../reference/graph.cn.md) 第 3.9 节。

- **三处的含义**：`rewrite` 与 `apply` 里，块在一个保存点之后跑；`saturate` 里块在临时区跑，只添被匹配值的写法（右边是已有的值时由引擎并类），执行到别的操作这次应用作废、临时区丢掉：`equate` 与 `erase`、`replace`、`replace_input`、`order` 一样按名拒——`equate` 是作者的断言，不是规则右边的一种写法，饱和里的等价要有规则的命题兜着。`rewrite`、`apply` 的块里先 `equate` 再 `order`：`equate` 之后函数已带多种写法，`order` 让这次应用作废，连同 `equate` 一起撤销。
- **块看得见自己做过的**：在临时区跑的块（饱和里、`rewrite` 试跑时），新节点与块里的 `equate` 记在自己的账上，查询读草稿加上这本账，块成功才登记、才并类；饱和里 `equate` 在临时区也先按名拒；在保存点之后跑的块直接做，失败按保存点撤销。每次应用当场只做局部检查（匹配、条件、执行账、并类的前提），六项提交检查在最外层的块尾做一次。
- **块只能写它自己的草稿**的理由：块跑几次由引擎决定（同一处撞上时先试跑），与"`when` 条件不能有效应"同一个理由；块外的效应也撤不回，有它就做不到全成或全不成。

<!-- camel-snippet: fragment: an action rule that inserts a log line before every save and orders it; save and inline come from the graph module -->

```camel
// 每次保存之前插一条日志并排在保存前面：改变行为、要与已有访问排先后，加了访问与顺序，是改写型
rule log_saves(m: Model, p: string) {
    { let s = save(m, p); s } => edit {
        let note = inline(s, func (q: string) => void sync { println(`saving ${q}`) }, p)
        order(note, s)
        s
    }
}
```

**分工**：逐处的、右边写不成代码的动作，写动作规则；右边写得成代码的（折叠、展开、特化、展开循环、融合），写声明式的右边，它能在定义处检查，引擎能编成模板。

## 8. 策略组合子

策略就是遍，遍就是函数 `(f: F) => F!`（原则 10.1），所以策略组合子是标准库里的普通高阶函数，语言不增加任何东西（声明在 `reference/stdlib-system.cn.md` 第 13 节）：

<!-- camel-snippet: fragment: combinators over passes; algebra_rules and gpu_cost are the surrounding program's -->

```camel
func simplify::<F>(f: F) => F! when is_function::<F>() {
    return f->rewrite<[mul_one, sub_self, fold_mul]>
}

func optimize::<F>(f: F) => F! when is_function::<F>() {
    // 反复化简直到不变，至多 20 轮，再饱和规则并挑代价最小的一种写法
    return f->fixpoint<simplify, 20>->saturate<algebra_rules>->extract<gpu_cost>
}
```

各组合子（`fixpoint`、`optional`、`first`、`within`）的含义见 [参考：标准库（二）](../../reference/stdlib-system.cn.md) 第 13.3.1 节；`seq` 不是遍的组合子，它是 `rules` 里按 `Rule[][]` 阶段调度的函数。组合出来的仍是一个遍，结果确定，规则与预算的含义同前，可以写进流水线（原则 10.2）。
