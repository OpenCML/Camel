# 通用图算子与换表示

规则写局部的等式，`edit` 逐节点地改；有些大动作两者都不合适：内联、特化、整程序换类型、求导的提升、转置。它们在内核里一遍走完，用户给的是规格（每个原语怎么换），结构由内核走。本篇写这些通用算子的门槛与清单，以及换表示的两种机制。求导、批处理等程序变换在 `transforms/`。

## 1. 门槛与清单

**加通用算子的门槛**：语言写不出，或写出来绕而慢；并且被至少两种变换共用。不为单个需求加，尤其在已有的语法语义能表达时。按这个门槛，内核里有：

- **规则引擎本身**（匹配、实例化、策略、挑选参数）：所有声明式写法共用；用 Camel 写，每条规则都会被解释执行，第一层就退成第三层（`docs/design/release/optimizer/README.cn.md` 第 2 节）。
- **事实求解，含程序级事实**：条件、挑选、读图共用。
- **内联、提出、特化、去虚化、克隆原语**：右边的 `static` 调用、函数字面量的去重、`edit` 里的 `inline` 与 `outline`、去函数化的分派共用。
- **整程序换类型**：`represent` 的类型那一半，列存与去函数化共用。
- **`reinterp`**：`jvp`、`vmap`、ONNX 导出、`represent` 共用。
- **`split`**：`vjp`、`grad`、`with_grad`、`#recompute` 共用。
- **`transpose`**：`vjp`、`grad`、`with_grad` 共用。
- **饱和与提取**：公共子表达式、布局、代数择优、放置共用。
- **规范化与可达清理**：每次提交、公共子表达式、去重共用。

各种循环变换、常量折叠、作为遍的内联是规则；公共子表达式是饱和里的同余合并；删死代码是提交时的清理。

## 2. `reinterp`：改变每一个值的含义

`reinterp<H>` 用于求导、批处理这类"换一套语义重新运行程序"的变换。`H` 是规则集：`Lift` 类型函数定每种类型换成什么，加每个原语的规则（`#jvp`、批处理规则）。

- 必须覆盖每个运算，缺规则就拒绝并点名那个运算（原则 12.1）。
- 结构（调用、分支、循环、递归）由内核一遍走完。
- **规则集可以覆盖结构**：走图遇到结构节点（分支、循环）时，先问规则集里有没有这种结构的规则，没有才照抄。例如批处理遇到条件随批次变化的分支，两臂都算，再逐位选：

<!-- camel-snippet: fragment: a rule over a branch for vmap; batched is a fact -->

```camel
rule vmap_if::<T>(c: bool, body a => T, body b => T) when batched(c) { if c then a else b => select(c, a, b) }
```

两条臂挪出分支，引擎要求它们可自由安排；臂里有写入时匹配不成，`vmap` 按"缺规则"点名拒绝这个分支，效应不会被悄悄算两遍。

**规格**：求导、批处理是 `reinterp<规则集>`，`vjp` 是 `split(reinterp<jvp_rules>(f))` 再转置，`grad`、`with_grad` 写在它们上面（原则 12.1）。用户写的是每个原语的 `#jvp`、`#transpose`、批处理规则；一个函数的这类规则写在它自己的声明上，标准规则集里一条通用规则在调用处读被调函数声明上的标签。

## 3. `represent`：保持含义，只换选中的值的存法

列存、去函数化保持含义，只换选中的值的存法。`represent<decode, encode, rules>` 是库函数：

1. 每个被选中的值，在它产生的地方改成 `decode(encode(x))`，这一步保持含义。哪些值被选中，由 `encode` 的形参类型连同它的 `when` 条件决定。
2. 引擎把纯的 `decode` 顺数据流推向读者：穿过分支汇合、循环状态、元组、结构体、数组的成员、调用的实参与返回值；被调函数按新表示另造一份，相同的只造一份。
3. 读者处用 `rules` 改写。它们是普通规则：左边是 `decode(y)` 的某种用法，或产生处 `encode(…)` 的某种写法；`check` 照常检验。
4. `encode(decode(y))` 消去。
5. 没有规则覆盖的读者前面留一个 `decode`：程序照样对，只是在那里转换回去。部分覆盖是常态。

底层复用 `reinterp` 的走图：只换选中的类型，无规则处插 `decode`，类型那一半用内核的整程序换类型。正确条件是 worker/wrapper 的两条（转过去再转回来等于原值；规则造出的新表示的值都在 `encode` 的值域里），在声明处由 `check` 采样。

列存：

<!-- camel-snippet: fragment: an excerpt of a column-store library; Soa, fields and len_of_columns are library definitions -->

```camel
// 列存库（节选）
export tag columns on type
func is_columns::<S>() => bool { match type S { case #columns => true; case _ => false } }
type Soa<S> = …                                               // 由 fields S 算出：每个字段一列
func to_soa::<S>(xs: S[]) => Soa<S> when is_columns::<S>() { … }
func from_soa::<S>(c: Soa<S>) => S[] { … }
rule soa_field::<S>(c: Soa<S>, i: int, const k: string) { from_soa(c)[i].[k] => c.[k][i] }
rule soa_len::<S>(c: Soa<S>) { len(from_soa(c)) => len_of_columns(c) }
// …产生处（each 造结构体）、遍历的规则同样写
export func apply::<F>(f: F) => F! when is_function::<F>() {
    return f->represent<from_soa, to_soa, [soa_field, soa_len, …]>
}
```

用户只在类型上贴 `#columns`：

<!-- camel-snippet: fragment: a struct type marked for column storage and the two loops over it -->

```camel
#columns
type Particle = { x: float, v: float }

// 改之前
let ps = each for i in 0 .. n do Particle { x: f(i), v: g(i) }
let e  = each for p in ps do p.v * p.v

// 改之后（x 那一列没人读，整列不算了）
let vs = each for i in 0 .. n do g(i)
let e  = each for v in vs do v * v
```

`sort_by`、`println` 这类列存库没写规则的用处，输入处留一次真的 `from_soa`，热循环照样是列存。

**张量布局**：同一形状的值有的该换、有的不该换，是逐个值的全局取舍，写成局部规则加饱和、按设备代价提取，不用 `represent`：

<!-- camel-snippet: fragment: layout rules for saturation; to_nchw, to_nhwc and conv_nhwc are library operators -->

```camel
rule conv_layout(x: f32[n, c, h, w], k: f32[o, c, kh, kw]) {
    conv(x, k) <=> to_nchw(conv_nhwc(to_nhwc(x), k->permute<[0, 2, 3, 1]>))
}
rule layout_cancel(x: f32[n, h, w, c]) { to_nhwc(to_nchw(x)) => x }
rule layout_elementwise::<T>(x: T, op: (a: T) => T) when elementwise(op) { to_nhwc(op(x)) <=> op(to_nhwc(x)) }
// f->saturate<layout_rules>->extract<tiles::cost>
```

去函数化是一次 `represent`，见 `optimizer/defunctionalization.cn.md`。

## 4. `split` 与 `transpose` 为什么留在内核

"一个值的余切是它所有用处的贡献之和"不是局部的事，规则的左边是局部的：写成规则要逐层剥、每剥一步造一张新图，节点复制是平方量；写成 `edit` 是一段沿图倒着走、按节点累加余切的代码，意思直接，但在第三层逐节点跑。内核算子一遍线性，被四种变换共用。它们的规格（每个原语的 `#transpose` 规则）用 Camel 写，这是"用 Camel 写"在这里的落点。`edit` 写的直线代码子集的转置，可以作差分对照与教学用。

## 5. 带多种写法的输入

按节点重写结构的程序变换——`reinterp` 以及建在它上面的 `jvp`、`vmap`、ONNX 导出，`represent`（列存、去函数化），`split`，`transpose`，`grad`、`vjp`、`with_grad`——只读单写法的函数。输入带多种写法时在入口失败，诊断说出有几个值带多种写法、第一处在哪里，提示先 `extract<代价>`；不隐式提取，也不逐写法各做一遍。

理由：结果取决于写法的变换逐写法做会把类拆坏（`relu(x)` 与 `max(x, 0.0)` 是同一个值，在 0 处按两者的原语规则求出的切向量可以不同）；沿用处累加的变换逐写法做会重复计数（一个用处的余切从每种写法各送一份）；只为 `vmap`、`represent` 开例外，就要逐个变换论证并改写走图。

内联、特化、克隆是复制，复制一个值不改变任何写法的含义，所以带多种写法的函数连同它的类照样复制；`unfold`、`specialize` 在 `saturate` 里展开一个已饱和的纯函数时，被调者的写法一并进来。

后果：饱和找到的等式不跨过这些变换，`f->saturate<layout>->grad` 写成 `f->saturate<layout>->extract<tiles::cost>->grad`，之后要的话再饱和。
