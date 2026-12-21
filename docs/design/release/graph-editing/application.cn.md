# 规则的施加

规则只说"什么换成什么"；在哪里施加、施加几次、同一处有几条规则都能改时选哪条，是施加的事。本篇写 `rewrite`、`saturate`、`extract`、`apply`、`matches` 这组函数，挑选参数，同一处撞上的处理，动作规则，以及全局决策的三条路。声明在 `rules.cn.md`，带多种写法的函数上的含义在 `writings.cn.md`。

## 1. 一览

规则集是普通的 `Rule[]`，调度是普通的函数，都是遍（原则 9.11）：

| 函数 | 含义 |
|---|---|
| `f->rewrite<rules>` | 单向应用到不动点，被匹配的写法换成右边 |
| `f->saturate<rules, rounds: 8>` | 连重排的规则一起用，等价写法存进写法附加表；只添写法与并类（`writings.cn.md`） |
| `f->extract<cost>` | 按给定的代价为每个值挑一种写法（`optimizer/saturation.cn.md`） |
| `f->run<rules>` | 把轮数与代价显式带出来，`explain`、`why_not` 读它 |
| `rules->check<samples, seed>` | 抽样检验规则（`rule-effects.cn.md` 第 6 节） |
| `matches<r>(d)` | 在 `edit` 块的草稿 `d` 上取出规则 `r` 的全部匹配，用普通代码挑选（第 4 节） |
| `seq`、`fixpoint`、`try`、`first`、`within` | 策略组合子：把遍组合成遍（第 8 节） |
| `apply<r>(n)` | 以写法 `n` 为根试规则 `r` 一次（第 3 节） |

`rewrite`、`run`、`saturate` 接受 `ordered: bool = false`：开启时嵌套模式节点都保持位置，条件失败也不触发操作数交换。`rewrite`/`run`、`saturate`/`extract` 与 C++ 写的优化遍共用一个重写核心，动作规则也建在它上面。

`f->rewrite<[mul_one]>` 是函数调用，写进流水线是命令行上的遍，参数写法同一套（原则 9.3）：`f->std::opt<rules: [negate]>` 与 `std::opt rules=[mylaws::negate]`。

## 2. `rewrite`

一轮：在当前的图上按规范顺序找出全部匹配，选出要施加的，依次施加，施加前重新核对它仍然匹配，不匹配就跳过、下一轮再找；到不动点、预算花完或到了 `rounds` 结束。每次施加的含义只有一个：**被匹配的写法换成右边**，在单写法与多写法的函数上一样（`writings.cn.md` 第 7 节）。一次 `rewrite` 全成或全不成：交出的图过提交检查，不过则这个遍失败。

结果确定：引擎按规范顺序与规则顺序进行，匹配顺序与平局都按规范编号（原则 9.5）决定；同样的输入、同样的规则与预算，结果每次相同。

## 3. `apply<r>(n)`：命令式挑哪里，规则管怎么改

`apply<r>(n)` 是 `graph` 模块的普通函数，只在 `edit` 块里用：以写法 `n` 为根试规则 `r` 一次，交回是否施加了；也可以给一组规则与代价，`apply<rules, by: c>(n)`。匹配、条件、执行账、实例化都由引擎做，施加的这一步按"规则改写"那一档提交（`edit.cn.md` 第 4 节）。

- 不同规则在 `n` 上撞上时按第 6 节挑；同一条规则在 `n` 上的几种绑定按规范顺序取第一种。
- 交回 `false` 表示这次应用没有发生：没有匹配、条件不成立、施加前的核对不通过、动作块失败，或执行到当前状态不允许的操作而作废；原因由 `why_not` 说明。失败只落在这次应用上，`edit` 块接着跑。要在一个值的每种写法上都试，写 `writings(n)->foreach<…>`。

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

`matches<r>(d)` 在 `edit` 块的草稿上取出规则 `r` 的全部匹配。匹配与节点一样是图内部的身份，只活在 `edit` 块与规则里，类型检查保证它离不开作用域（原则 9.11、9.12）；块外读图交出的是事实，不是匹配。匹配可以像普通的值一样在块里存进数组、排序、过滤：

- 交回 `Match<r>[]`：每个匹配的位置加形参的绑定，与 `rewrite` 用同一个原生匹配器。
- `Match<r>` 是规则 `r` 的形参组成的记录：值形参与体变量是能查事实的句柄，常量形参是值，函数形参是函数值（函数按图的内容比，原则 2.3、9.5）。规则集上的 `Match<rules>` 是各条规则的 `Match` 组成的 `enum`，变体以规则名为名，用 `match` 分开；只有一条规则时就是那条规则的 `Match`。`matches<r>`、`apply<r>` 接受单个规则，视为一元集合。
- 带多种写法的函数上，`matches` 在每种写法上找：一个匹配是（根，绑定），根是被匹配的那种写法，同一个根上绑定相同的只出一个，次序先按根的规范顺序、再按绑定。

`rewrite<r, at: picks>(d)` 在同一个块里只在挑出的匹配上施加 `r`。匹配出不了块，所以不会把一版上取出的匹配用到另一版上，不需要记版本；带多种写法的函数上按根对回去，根还在、绑定仍匹配才施加。挑出的匹配里有两个在同一处的，按第 6 节挑。

**语义与实现分开。** `rewrite<r, at: ms>` 在语义上定义成：一个 `edit` 块里，按规范顺序对每个挑出的匹配的根各 `apply<r>` 一次；前面的施加改掉了后面某个匹配时，那一次 `apply` 交回 `false`，跳过。实现走原生的批量路径：一份草稿、一次提交、原生匹配，不经 Camel 层的循环。这样两种写法只有一套含义，而性能不取决于写法；性能热点在匹配器（按根算子建索引、只看改动过的节点），不在 `edit` 与 `rewrite` 之分。

## 5. 全局决策

内联预算、特化配额这类决定，单个匹配看不出该不该改。三条路都有，按需要选。

**甲、`rewrite` 的挑选参数**：常见的"按收益排、预算内取、同一键只计一次"，写成参数，引擎原生做。

<!-- camel-snippet: fragment: the selection parameters of rewrite -->

```camel
f->rewrite<rules, by: std::cost, score: s, charge: c, budget: b, key: k>
```

- `by:` 是代价函数，与 `extract` 收的同一种（由目标的库给出），只用来在不同规则于同一处撞上、全是添加型时挑（第 6 节）；缺省时撞上就报错。
- `score: (m: Match<rules>) => N`（`N` 是 `int` 或 `float`），缺省时各匹配同分；`charge: (m: Match<rules>) => int` 是每个匹配花掉的预算，缺省为 1；`key: (m: Match<rules>) => K`，缺省时每个匹配各计一次；`budget` 缺省为不限，`budget: 1` 就是"只改一处"。`by:` 回答"这一处换成哪一种写法"，`charge:`、`score`、`budget`、`key` 回答"改哪些地方"。
- `charge:` 记的是"改这一处花掉多少预算"（像背包问题里的重量），不是程序的运行代价；"代价"只指 `extract` 与 `by:` 收的代价函数（如 `std::cost`）。
- 一轮：按规范顺序找出全部匹配；让不同规则撞上的每一处只剩一个候选（第 6 节）；剩下的各算一次度量，按 `score` 从大到小排，同分按规范顺序；依次取，剩下的预算够 `charge` 就选，写了 `key` 时同一个键只在第一次选中时扣预算；选中的依次施加，施加前重新核对它仍然匹配，不匹配就跳过、下一轮再找。同一条规则在同一个根上的几种绑定不算撞上，照这里按规范顺序依次施加：前一种施加后根已换掉，后一种核对不通过，下一轮在新的写法上再找。预算跨轮扣减；一轮一个都没选、预算花完或到了 `rounds`，就结束。
- 挑选不影响正确性：每个候选都是一条检查过的规则的实例，排序与取舍只影响快慢；结果确定。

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

"同一处"按根算：根是一次施加换掉或去掉的写法，锚点不是根。一条规则自己的几次匹配，不论根是否相同，都按绑定在规范顺序里的先后依次施加、施加前重新核对，不算撞上。**不同规则**的匹配有共同的根，才在同一处撞上：

1. 撞上的候选先实例化，结果的规范形式相同的算一个；只剩一个就施加。
2. 剩下几个而其中有改写型：在这一处报歧义，点名这一处与几条规则；作者用 `when` 收窄其中一条，或拆成先后两次 `rewrite`。
3. 全是添加型：一次局部提取。`rewrite`、`apply` 写了 `by: c`，就把各候选的结果当作这个值的写法，用 `c` 按 `extract` 的算法只为这个值挑一种，其余的值保持现状，外面已有、别处仍读的值按共享计；代价相同时取结果的规范形式在规范顺序里靠前的。没写 `by:`，报错，点名这一处与撞上的规则。

胜出的只取决于写明的代价与结果的内容，与"是否更具体"、规则在数组里的位置无关，规则也不带优先级。饱和里几条都加写法，挑选留给提取。要按代价在同一条规则的几种绑定里挑，走 `saturate` 加 `extract`。

**结果的规范形式**是新写法连同为它新建的节点按原则 9.5 走出的序列，外面已有的值按它们在当前函数规范顺序里的编号出现，与 `std::jgir canonical=true` 打印的是同一种；"靠前"是它的字典序。

候选要实例化才知道结果与类别。声明式候选在临时区建出右边。动作规则候选**试跑**：各自在本轮开始时的草稿上、在自己的临时区里跑，新节点与块里的 `equate` 记在各自的账上，彼此看不见，先跑谁不影响结果；碰到第一个只改写法以外的操作就停，它是改写型候选；块中途失败就当没匹配上；挑出胜者后，其余的临时区整块丢掉；胜者施加前重新核对根、绑定与它读到的值都还在。只有一个候选时不试跑，直接施加。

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

- **不分类**：引擎不扫描块里调用了什么，判断的是实际执行到的操作。块执行到当前状态不允许的操作，这次应用作废。
- **三处的含义**：`rewrite` 与 `apply` 里，块在一个保存点之后跑，块的值换掉根那种写法（根不再是这个值的写法；根是写的，留在骨架上），块里别的操作照它们自己的含义；函数带多种写法时，执行到改骨架或改值的操作这次应用作废。`saturate` 里块在临时区跑，块的值并进根的类；执行到添写法、并类以外的操作这次应用作废，临时区丢掉。块里先 `equate` 再 `order`：`equate` 之后函数已带多种写法，`order` 让这次应用作废，连同 `equate` 一起撤销。
- **全成或全不成**：每次规则应用开始时记一个保存点。动作块失败（出故障、某一步的前提不成立、执行到不允许的操作），退回这次应用的保存点，连同它里面嵌套的应用已经做成的一起撤销，这一处当作没匹配上，`apply` 交回 `false`。`edit` 块里 `apply` 一条动作规则，动作块在同一份草稿里跑，保存点随嵌套而嵌套，失败落在离它最近的那次应用上；没有包在规则应用里的操作失败，整个 `edit` 块失败。动作块成功后外面的块失败，整份草稿放弃。每次应用当场只做局部检查（匹配、条件、执行账、并类的前提），六项提交检查在最外层的块尾做一次。
- **块看得见自己做过的**：块里的查询看得见块自己做过的编辑与并类。在临时区跑的块（饱和里、试跑时），新节点与 `equate` 记在自己的账上，查询读草稿加上这本账，块成功才登记、才并类；在保存点之后跑的块直接做，失败按保存点撤销。
- **块只能写它自己的草稿**（写 `observed` 资源除外），定义处按块的效应类型查：块跑几次由引擎决定（同一处撞上时先试跑），与"`when` 条件不能有效应"同一个理由；块外的效应也撤不回，有它就做不到全成或全不成。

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

策略就是遍，遍就是函数 `(f: F) => F!`（原则 9.1），所以策略组合子是标准库里的普通高阶函数，语言不增加任何东西（声明在 `reference/stdlib-system.cn.md` 第 13 节）：

<!-- camel-snippet: fragment: combinators over passes; algebra_rules and gpu_cost are the surrounding program's -->

```camel
let simplify = fixpoint<rewrite<[mul_one, sub_self, fold_mul]>, 20>   // 反复直到不变，至多 20 轮
let optimize = seq<simplify, saturate<algebra_rules>, extract<gpu_cost>>
```

| 组合子 | 含义 |
|---|---|
| `seq<t1, t2, ...>` | 依次执行，任一失败则整体失败 |
| `fixpoint<t, n>` | 反复执行直到图不再变化，至多 `n` 轮 |
| `try<t>` | 失败就当作没做 |
| `first<t1, t2>` | 先试 `t1`，失败再试 `t2` |
| `within<pred, t>` | 只作用于满足条件的节点所在的区域 |

结果确定，规则与预算的含义同前；组合出来的仍是一个遍，可以写进流水线（原则 9.2）。
