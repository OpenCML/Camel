# 规则

规则是声明式的图改写：一句"改前 => 改后"说出意图，引擎负责找、查对错、跑得快（原则 9.11）。本篇写规则怎么声明、两边各是什么、`static` 与体、与函数有关的三种匹配，以及算子性质与标签这两种比规则更省事的声明。规则对效应的约束见 `rule-effects.cn.md`，怎样施加见 `application.cn.md`。

## 1. 声明

```
rule 名字::<类型形参>(形参, …) when 条件 { 左边 => 右边 }      // 双向写 <=>
with <参数: 类型> rule …          // 由选用规则的人绑定一次
#requires(许可, …) rule …        // 只在授予了这些数值许可的代码上用
```

<!-- camel-snippet: fragment: a rule declaration; is_real is a type predicate from the standard library -->

```camel
rule square::<T>(e: T) when is_real::<T>() { e * e => sqr(e) }
```

- **`rule` 声明一个类型为 `Rule` 的值**：规则集是 `Rule[]`，调度是普通的函数（`f->rewrite<rules>`）。规则的内容是编译器编好的规则对象——模式的匹配结构、`when` 条件、右侧——在图上是一个常量，只在编译期编一次，重写时执行编好的对象。
- **规则集一律显式交给遍**：写下一条规则、导入一个模块，都不改变任何遍做什么。
- **表达式写法**：规则也可以匿名，是声明去掉名字（`rule (x: int) { x * 1 => x }`），只能捕获编译期常量。
- **`<=>`** 表示两个方向都可以用；每个实例两个方向都只改写法，不是的实例作废（`writings.cn.md` 第 7 节）。
- **`#requires(许可, …)`**：规则只在匹配到的节点所在的代码授予了这些许可时才应用（原则 7.5）。
- 规则带名字与要求：`rule_name`、`rule_two_way`、`rule_needs`、`rule_consts` 读一个 `Rule` 值。

`(a + b) * (a + b)` 与 `let t = a + b; t * t` 编出同一张图，`square` 两处都改成 `sqr(a + b)`。

## 2. 形参

规则的形参有四种：

- **值形参** `x: T`：匹配图上一个类型为 `T` 的值。改写只看得到图，所以它的类型是 `Node<T>`（与 `edit` 里的 `Node of Graph` 是同一个作用域内的节点身份类型，`T` 是它交出的值的类型，出不了规则与 `edit` 块）：在 `when` 与右边的 `static` 部分里能查事实（`facts.cn.md`）；在右边其余部分是那个值本身。`Node<T>` 是可以写的类型，不带实参的 `Node` 是值类型未知的节点。右边只用这个值，不搬动算它的代码，所以右边每一处用到它的地方都要看得见它，看不见时这一处不适用。要搬动代码，用体形参。
- **常量形参** `const c: T`：匹配一个类型为 `T` 的常量，条件与右边里拿到的是它的值。每个 `const` 形参另带一个隐藏的节点形参，`node_of(c)` 取它；左边没有给某个 `const` 形参绑定节点的规则在定义处被拒。它与函数的编译期值参数不是一回事。
- **函数形参** `h: (p: P) => R`：写在被调者的位置上，匹配一次真实的调用（第 5 节）。
- **体形参**（体变量）`body e(入口: 类型, …) => T`：一段代码（第 4 节）。

**类型形参**写在名字后，由匹配到的节点的类型解出，规则可以有多个；泛型规则在匹配处实例化，类型元组做不出实例（条件为假，或模式在该类型上没有算子）是安静的，`why_not` 报告原因。**`with` 形参**写在声明之前，由选用这条规则的人绑定一次（`tile_matmul<64>`，与部分应用同一种写法），之后在整个程序上反复使用；实参必须是编译期的值，没有绑定且无默认值的规则放进规则集是 `RuleWithParameterUnbound`。三者来源不同：类型形参由匹配到的类型决定，`const` 形参由匹配到的常量决定，`with` 形参由选用规则的人决定。实例的键是"规则 + 类型实参 + `with` 值"。

**`when` 条件**是对匹配到的那一处的查询：条件里的事实查询找不到结果时条件为假（规则在此不适用），不是遍失败；可交换的算子上，部件查询不看操作数的顺序；`when` 里的名字按声明处解析。条件不能有效应，在定义处检查，有则 `EffectInRuleCondition`（泛型规则检查模板体和它直接调用的非泛型函数，依赖类型实参的效应在实例化处检查）。

## 3. 左边与右边

两边都是用同一个前端编的 Camel 代码，区别在编出来做什么。

**左边是要找的样子。**

- 编成图再比，写法差异自动消掉。
- 纯计算按值认：同一个形参在左边出现两次，两处要是同一个值，在不在同一个区域都行。访问按节点认；两条互斥的臂里各写一遍的同一段代码，按值认。
- 左边的循环头、`each` 的变量、`case` 绑定的名字、函数字面量的形参、`let` 绑的名字，是图上端口的标签，体变量的入口按这些名字接上（第 4 节）。左边的 `let k = v` 不要求原程序里真有这一行，说的是"这里有这样一个值，先叫它 `k`"。
- 语句块 `{ s1; s2; e }` 匹配所在区域里连续的一整段；两边都出现的同一条语句是锚点，原样保留（`rule-effects.cn.md` 第 3 节）。
- 浮点字面常量逐位匹配（`0.0` 不匹配 `-0.0`）。

**右边是要换成的代码，每匹配到一处实例化一次**，与泛型在匹配处实例化是同一件事。

- 默认照普通代码建成节点，放在匹配到的位置：同一资源上的访问按书写顺序，写由区域出口的 `GATE` 用到（原则 3.1、3.3）。
- **`static` 标出"现在就算"**。含义是"在建这段图的时候做掉"：普通代码的图在编译时建，规则右边的图在改写时建，含义相同（原则 6.5）。改写时已知的有：常量形参的值、函数形参、类型形参、`with` 形参、标签的实参、`where` 代入的值，以及值形参在 `Node<T>` 上查得到的事实。`static` 做两件事：展开结构（`static loop`、`static for`、`match type`，以及调用，见下条）；把输入都已知、不碰任何资源的可自由安排的计算（原则 3.4）算成常量。它不执行访问：带效应的部分展开之后仍是代码，标在一次访问上是错误。被 `static` 标住的那一步做不了（要的值改写时不知道、算的时候出故障），这次应用作废，`why_not` 说明；展开调用时实参未知不算做不了，展开后体里算不掉的部分留成代码。它是遍在运行，与 `#macro` 无关；造图时求值只有一个求值器（原则 6.5），结果与运行时相同。
- **写在调用前的 `static` 是展开这次调用**：被调函数已知时，把它的体拼在这里，实参接到形参上，再把已知的部分算掉；实参全是常量、被调者可自由安排时，结果就是一个常量（常量折叠）；被调者看不见体（原生算子）而实参不全已知时，这一步做不了，这次应用作废。这一步落到内核的内联原语：捕获、效应、同步链、出口 `GATE` 由原语接好。
- **右边的函数字面量按结构去重**：同样的新函数只造一个。它与 `static` 合起来就是特化（第 5 节）。
- **失败**：左边匹配不上、`when` 为假、右边实例化不出来（类型实参建不出实例、用到的值在新位置看不见），这一处都不适用，`why_not` 说出原因。

三个例子。常量折叠，两边只差一个 `static`：

<!-- camel-snippet: fragment: rules as the standard rules library writes them; foldable is a fact on the operator record -->

```camel
rule fold(op: (a: int, b: int) => int, const x: int, const y: int) when foldable(op) {
    op(x, y) => static op(x, y)
}
```

`2 * 3` 改成 `6`。`foldable` 要求 `op` 可自由安排、交出的不是新造的值；算出故障（如 `1 / 0`）时调用原样留下，与原则 3.9"折叠遍不折叠必然出故障的常量表达式"一致。

按常数展开，同样只差一个 `static`：

<!-- camel-snippet: fragment: a rule with a body variable; e is the loop body -->

```camel
rule unroll::<S>(a: S, const k: int, body e(s: S, i: int) => S) when k <= 8 {
    loop s = a for i in 0 .. k do e  =>  static loop s = a for i in 0 .. k do e
}
```

改之前 `loop acc = 0 for i in 0 .. 3 do { println(i); acc + w[i] }`，改之后：

<!-- camel-snippet: fragment: the unrolled statements -->

```camel
println(0); let a1 = 0 + w[0]
println(1); let a2 = a1 + w[1]
println(2); let acc = a2 + w[2]
```

打印仍是 0、1、2：展开出的各份按轮次写出，同一资源上的访问照书写顺序排（原则 3.3）。

展开调用，右边是一次 `static` 调用：

<!-- camel-snippet: fragment: a rule over a function parameter; recursive and tagged are facts -->

```camel
rule unfold::<P, R>(x: P, h: (p: P) => R) when !recursive(h) && !tagged::<noinline>(h) {
    h(x) => static h(x)
}
```

## 4. 体

体是一段代码。体变量写在区域的位置上（循环体、`each` 的体、分支的一条臂、函数体），拿住整个区域，或者左边 `let` 挑走一个值之后剩下的部分；写在区域里某个值的位置上（`let k = inv` 的 `inv`、`op(acc, e)` 的 `e`），拿住算出这个值的那部分代码。

**含义上它就是函数**：从入口到它的值，类型是函数类型，资源记在类型里（原则 3.3）；形参里没写资源子句时，资源是类型里的资源变量，按匹配到的代码填上。它的足迹、它能不能与别的代码交换、它交给 `vmap` 一类变换时怎样处理，全部照函数的规则。它与外层共用帧、不设捕获表，只是存放上的不同（原则 3.10）。

**写法上不伪装成调用**：

- 在形参表里声明：`body e(s: S, x: X) => S`；没有入口写 `body inv => V`。
- 两边都只写名字 `e`。入口按名字接上：放在哪里，入口 `s`、`x` 就接那里同名的绑定（循环头、`each` 的变量、函数字面量的形参、`let`）。左右两边每一处放置，每个入口都要有同名的绑定，缺了在定义处报错并提示写 `where`。
- 要把某个入口换成别的值，写 `e where s = first, i = 2 * j`（代入）。`where` 只跟在体变量后，只出现在规则与对函数值的 `match` 里；入口要接到新的值上时用 `where`，所以规则里每个名字只绑定一次。

**体能读什么**分两种：

- 匹配范围以外的值随便读。放到同一张图的别处，照样看得见；放进右边新造的函数，就成了这个函数的捕获。
- 模式在里面引入的名字（循环头、`each` 的变量、左边的 `let`），只能经入口读。入口是声明出来的，依赖一眼可见：`body e(s: S, i: int) => S` 写在 `loop s = a for i in xs do e` 里，只匹配"只经 `s`、`i` 读循环里东西"的循环体。

外提循环不变量：

<!-- camel-snippet: fragment: hoisting a loop invariant; inv has no entry points, so it matches only code that does not read s or x -->

```camel
rule hoist::<S, X, K>(a: S, xs: X[], body inv => K, body e(s: S, x: X, k: K) => S) {
    loop s = a for x in xs do { let k = inv; e }  =>  { let k = inv; loop s = a for x in xs do e }
}
```

- 改之前：`loop acc = 0.0 for x in xs do acc + x * sqrt(scale)`
- 改之后：`let k = sqrt(scale); loop acc = 0.0 for x in xs do acc + x * k`

`inv` 没有入口，所以只匹配循环体里不依赖 `s`、`x` 的部分；`e` 的入口 `k` 在左边接循环体里的 `let k`，在右边接循环外的 `let k`。挪到循环外之后，循环一轮都不跑时它也会被算，这是"多执行"，引擎要求它可自由安排（`rule-effects.cn.md` 第 2 节），不满足这一处就不改。

**右边放了几次，图上做的事不同**：

- 放一次，同一张图里，左边那个区域随这次改写消失：搬，改节点所属的区域与端口，不复制。
- 放进右边新造的函数：复制（节点编号只在一张图里有效）。
- 放几次，或左边的区域还留着：抄，每次复制一份。
- 不放：丢。

带访问的体搬、抄、丢，都按 `rule-effects.cn.md` 第 2 节的条件查。

## 5. 与函数有关的三种匹配

**① 函数形参匹配一次真实的调用。** `h: (p: P) => R` 写在被调者的位置上，左边 `h(x)` 匹配一次调用；直接写的调用、经函数值的调用、算子的应用一视同仁（原则 9.5"拼写不算结构"）。`h` 拿到被调的函数值：被调者已知时（直接调用、函数常量，或程序级事实说它只可能是一个函数），改写时就是那个函数值；否则是产生函数值的那个节点，要用到它定义的部分（展开、特化）在这里不适用。`h` 可以：

- 在条件里查事实：`recursive(h)`、`size(h)`、`tagged::<noinline>(h)`；
- 在右边调用：`h(x)` 建一次调用；
- 在右边 `static` 调用：展开。

特化写成右边一个新函数字面量，里面 `static` 展开被调者：

<!-- camel-snippet: fragment: specialization as a rule; size is a fact on code -->

```camel
rule specialize::<A, B, R>(const k: A, y: B, h: (p: A, q: B) => R) when size(h) <= 64 {
    h(k, y)  =>  (func (q: B) => R { static h(k, q) })(y)
}
```

- 改之前：`power(x, 3) + power(y, 3)`
- 改之后：两处调用同一个新函数，它的体是 `power` 的体、`n` 定成 3、已知的部分已经算掉。

新函数按结构去重，两处造出的是同一个（图没有编号身份，两张图是否相同只看内容，原则 2.3）。引擎认出"函数字面量里 `static` 展开被调者、部分实参是常量"这个形状，直接落到内核的特化原语，它本来就是一份一键。哪些调用点值得特化，由挑选参数决定（`application.cn.md` 第 5 节）。

**② 对函数值 `match`，拆开整个函数的定义。** 改一个函数自己的形状（删形参、加形参、改签名）不是"这段换那段"的等式，写成对函数值的 `match`：

<!-- camel-snippet: fragment: adding a parameter by matching on a function value; Model and Batch are the surrounding program's types -->

```camel
func lift_lr(f: (m: Model, d: Batch) => Model) => ((m: Model, d: Batch, lr: float) => Model)! {
    return match f {
        case func (m: Model, d: Batch) { let k = 0.01; body e(m: Model, d: Batch, k: float) => Model }
            => func (m: Model, d: Batch, lr: float) => Model { e where k = lr }
        case _ => error('NoLearningRate')
    }
}
let train2 = lift_lr(train)      // train2(m, d, 0.001)
```

- `case` 里的函数体用 `let` 与 `body` 挑出部分：`let k = 0.01` 说"体里有个值 `0.01`，叫它 `k`"；`body e(…)` 是其余部分，就地声明（`case` 没有形参表）。
- 臂里用到体变量的代码与规则的右边一样，在匹配时建图；`e where k = lr` 把入口 `k` 换成新形参。
- 读函数的图是对只读资源 `graph` 的访问，记在类型里（原则 9.12）。
- 常量按值认：体里所有的 `0.01` 会被一起换掉。要分开，在源码里用标签写出意图。
- 要改程序里所有贴了某个标签的函数，在调用处写一条规则，右边用 `static` 调用这个变换：`h(m, d) => (static lift_lr(h)!)(m, d, 0.01)`，条件 `when tagged::<tunable>(h)`；`lift_lr` 交回错误时 `!` 在改写时出故障，这一处不适用。

**③ 规则里写出的具体函数名指那一个函数值。**

<!-- camel-snippet: fragment: a rule naming a function; my_relu is a function in scope -->

```camel
rule relu_to_max(x: float) { my_relu(x) => max(x, 0.0) }
```

`my_relu` 在编译规则时解析成那个函数值（原则 5.7 的名字查找），匹配被调者是这个值的调用，直接写的、经函数值调的都算。比的是值，不是拼写：规则在改写时不读名字（原则 9.5）。要按"是哪一个函数"挑改写的对象，把函数值交给变换（②），或在声明上贴标签由条件读（第 7 节）。

## 6. 算子性质声明

交换、结合、单位元、分配、逐元素是算子的性质，记在算子记录上（原则 9.3），不写成规则。一条性质顶一族规则：`x + 0` 与 `0 + x`、`(a + b) + c` 与 `a + (b + c)` 不必各写一条。

- 匹配器按多重集匹配交换、结合的算子，饱和不会因为交换、结合规则来回生成写法而爆炸。
- 规则与条件用 `commutative(op)`、`associative(op)`、`identity::<T>(op)`、`distributes(mul, add)`、`elementwise(op)` 读。
- 浮点上的重新结合由 `reassociate` 许可放开（默认允许，`#strict` 收回，原则 7.3）。
- 用 Camel 写的函数，能由定义推出的性质由引擎推出；用户自己的可结合运算，写 `pairwise_fold` 表明可以两两合并（原则 3.6）。

其余的等式与窥孔写规则：

<!-- camel-snippet: fragment: peephole rules; the third rewrites a block of statements -->

```camel
rule mul_one::<T>(x: T) when is_real::<T>() { x * 1 => x }
#requires(contract)
rule fma_of(a: f32, b: f32, c: f32) { a * b + c => fma(a, b, c) }
rule forward(r: int&, v: int) { { set(r, v); get(r) } => { set(r, v); v } }
```

## 7. 调度与意图标签

规则是全程序的"见到这个形状就改"，说不出"只改这一个循环"；按名字挑又违反原则 9.5。用户对自己某段代码的意图，最直观的是在那里写一句要什么。这些标签：

- **调度标签** `#unroll(n)`、`#tile(n)`、`#fuse`：贴在包着循环的代码块上（原则 6.2：调度一类的信息贴在调用处的代码块上，块里的节点都带这条事实）。
- **意图标签** `#inline`、`#noinline`：贴在函数声明上。`#inline` 是这个函数的调用都展开、不计预算；`#noinline` 是都不展开。
- **表示标签** `#columns`：贴在结构体类型上，只回答"换哪些类型"；怎样换由列存库经 `represent` 做（`general-operators.cn.md` 第 3 节）。

<!-- camel-snippet: fragment: the three kinds of intent tags -->

```camel
#unroll(4)
{ loop acc = 0.0 for i in 0 .. n do acc + w[i] * x[i] }

#noinline
func checkpoint(m: Model) => Model { … }

#columns
type Particle = { x: float, v: float }
```

它们都不是核心的标准标签，各归读它的库（原则 6.2：标签的含义由声明它的库定义）：`#inline`、`#noinline` 归 `std::opt` 的内联，`#columns` 归列存库，调度标签归标准库里的调度模块，用时从声明它的库导入。调度模块声明 `#unroll`、`#tile`、`#fuse` 并给出读它们的遍，这个遍是 `std::opt` 的一步（`optimizer/std-opt.cn.md`）。`tiles` 是 AI 领域库，是这组标签的另一个读者：它导入调度模块的标签声明来读；调度模块与 `std::opt` 都不认识 `tiles`，依赖只从领域库指向标准库，`std::opt` 不包含 `tiles::compile`。

**读法只有两种**，引擎不为标签加能力：

- 规则的 `when` 条件：`unfold` 写 `when !tagged::<noinline>(h)`；调度库的规则写 `when tagged::<unroll>(e)`。
- 挑选参数里的 `charge`：`#inline` 的调用在内联预算里记为零（`application.cn.md` 第 5 节）。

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

- 读标签的遍按标签改一次，用完去掉标签（原则 9.4），展开出来的循环不会再被展开。
- 规则自己的条件（执行账、`commute`）照查，条件不成立就不改；读标签的遍可以给出它自己的诊断，说出是哪个条件。带数组写入的有序 `loop` 上贴了 `#tile`，读标签的遍提示改写成 `each`（`docs/design/release/optimizer/loops.cn.md` 第 1 节）。
- 贴了标签而流水线里没有读它的遍，标签不起作用：用不用某个遍是用户的选择，标签不声明读它的遍，遍也不声明读哪些标签。
- 改写之后标签按取交集留在新节点上（`rule-effects.cn.md` 第 5 节）。
- 标签的实参（份数、块长）就是自动调优的搜索空间。
