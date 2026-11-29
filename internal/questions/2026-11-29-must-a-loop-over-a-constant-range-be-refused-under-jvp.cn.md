# 常量范围的 `for` 在 `jvp` 下该被拒绝吗？

**状态**：待裁；我方默认见第 5 节（**㈠ 按 9.9 的原话条件：只在可迭代值依赖被求导参数、且没有切片通道时拒绝；`0 .. 3` 这种常量范围应当 lift**）。

写这页的直接原因：`transpose_loop_escape.int_is_a_zero_tangent_space` 在尖上红，红的原因是**它的可迭代值**，
而不是它想钉的那条整数规则。同一个拒绝，树里另有**一条绿用例把"拒绝"当作期望**（第 6 节）——所以这棵树
自己同时持有两种期望，这正是一句裁定该结束的事。

## 1. 读数（原文，只读，未改代码、未改 pin）

取自尖 `0c46e32704`（`Merge seat/batch99 into integration`）、run `20261129_132549_77224_8sqh`，
原文抄自 `internal/reports/2026-11-29-two-reds-two-walls.cn.md` §3：

```
[FAIL] transpose_loop_escape.int_is_a_zero_tangent_space.nvm 206.87 ms
    [INFO] expected exit 0, got exit 1
    [stdout] 10.0
    [stderr] READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}
    [stderr] (transpose_loop_escape_int)…/transpose_loop_escape_int.cml:59:28: [Error]: An error has occurred: transforms: jvp has no forward transform for this function. The runtime has no diagnos…
```

被求导的函数（`test/cases/compile/transforms/transpose_loop_escape_int.cml:42-45`）：

```
func int_escape(x: float) => float {
    let n = int(3.0 * x)
    return loop s = x for i in 0 .. 3 do s + float(n)
}
```

**读数里缺的那一半**：这条拒绝**没有位置、也没有句子**。原因在 `src/stdlib/transforms/jvp.cpp`：
`fail(refusal)`（`:490-493`）把 `refusal` 整个清空，而 `jvp_operator.cpp:227-230` 只在
`refusedOrigin` 有效时才写"点名构造"的那句话——于是诊断退回裸的 fallback，位置落在 `jvp` 调用处
（`…cml:59:28`）而不是发出拒绝的地方。

## 2. 产生 `cause="loop"` 的那一处，与它判「可迭代没有切空间」的依据

- **发出点**：`src/stdlib/transforms/jvp.cpp:3461-3465`（循环分支，`complete` 为假之后的统一拒绝；
  记录写在 `:3463`）。同一文件另有 `:3363` 也发 `cause=loop`，但它只用于 `while` 的**条件**读了成对端口，
  本例没有 `while`，不是它。
- **依据那一句**：`jvp.cpp:584-592`——给"没有前向 lift 自己的图"写下的拒绝：

  > `refusedConstruct = "a function whose result has no tangent space";`
  > `refusedWhy = "\`{}\` answers a value with no tangent space, so it has no forward transform of its own"`

  主语是 `prelude` 的 `for`（`Range → T..`）；注释 `:568-575` 点名 `prelude::__iter__`：
  > The shape that first needed this is the loop operator `prelude::__iter__`, whose answer is a stream: a
  > function with no lift of its own sat in the body of a function that has one…

- **同一文件里相反的读法**（这正是问题所在）：`jvp.cpp:2638-2664` 对着**同一种值**写的是"照抄"：

  > A callee whose answer has no tangent space is copied as it stands, the same reading the pre-pass takes
  > for the same reason: the call's contribution to the derivative is nothing, and the value it answers is
  > what the body reads.

  而可迭代值这一支（`:3400-3424`）只拒绝**带切线**的可迭代值，注释 `:3410-3411` 逐字：
  > a loop over a value with a tangent is refused, and a loop over a sequence stays exactly as it was.

  `0 .. 3` 是 `Range`（设计原则 `docs/design-principles.cn.md:427`：三个 `int` 的命名类型），
  按 `:730` 它有切空间（`int` 的切空间是它自己，离散值的梯度为零）。**它不是"没有切空间的值"**，
  把它变成 stream 的是 `__iter__` 那一步；把这三条读法放一起，"该拒绝"不是显然的。

## 3. 设计页有没有裁定

**有半句，且只判到"流没有切向量"。**

- `docs/design-principles.cn.md:729`（权威）：
  > 数组的切向量是"元素的切向量组成的数组"……循环遍历或捕获的数组**依赖被求导的参数**、而它**没有切向量**
  > 时拒绝，带位置的诊断点名 `loop` 与那个数组……**离散的值**（整数、布尔）对参数的导数按定义为零：由参数
  > 算出的整数或布尔再转回浮点，梯度为零而不是拒绝（与 JAX 相同）。
- `docs/design-principles.cn.md:730`：切空间按类型逐个定：数字与布尔有；`string`、函数没有；结构体与元组当且仅当每个字段都有。
- `docs/design-principles.cn.md:731`：
  > 数组上的 `for` 可以求导（逐轮读 `xs[t]` 的反向是按 `t` 的散射加）……每个不能求导的调用各报一条诊断，
  > 位置就在那个调用上。
- `docs/design/io-concurrency-streams/README.cn.md:149`（设计页 §7「定稿时补上的闭环（2026-10-20）」）：
  > **求导**：流与数组一样没有切向量，按 9.9 拒绝。

⇒ **没有一条回答本例**：可迭代值**不依赖**被求导参数（`0 .. 3` 是常量），它只是在图上**经过**一个 stream。
9.9 的拒绝条件是"**依赖** + 没有切向量"，前半在这里不成立；而它同一段的另一句正好相反（离散值不得拒绝）。
`io-concurrency-streams:149` 说"按 9.9 拒绝"，但 9.9 的条件不成立时那句话没有结论。**⇒ 未裁定。**

## 4. 问题

**㈠** "流没有切向量"是否足以让 `jvp` 拒绝**任何**含 `for` 的被求导函数，还是只在可迭代值**依赖被求导参数**时才拒绝（9.9 的原话条件）？

**㈡** 若只在"依赖"时拒绝：常量范围的循环应当**照抄**（把 `__iter__` 那一步按 `jvp.cpp:2638-2664` 已有的
"结果无切空间的调用照抄"读法处理，循环体照常 lift），还是需要一个新的读法（stream 的结果值当常量，不参与 lift）？

**㈢** 拒绝时的位置：现在 `fail(refusal)` 把内层已经算出来的 `refusedConstruct` / `refusedOrigin` 清掉了，
诊断退回裸 fallback 并落在 `jvp` 调用处。9.9 要求"带位置的诊断点名 `loop` 与那个数组"——本例该点名谁：
`prelude` 的 `operator for`、这个 `for` 的 `0 .. 3`、还是 `jvp` 调用处？

## 5. 我方默认（若无人裁）

1. **语义不动**：拒绝保留。这是前向路径的核心语义，**改错比不改贵**。
2. 若必须选一个落点：按 9.9 的原话条件（依赖 + 无通道）读 ⇒ `0 .. 3` 不该红；那时缺的是
   "可迭代值的照抄读法"，不是一条新规则。
3. 在此之前**只做可读性**：`fail(refusal)` 不再清空，让裸 fallback 带上
   `a function whose result has no tangent space` 与 `prelude` 的位置——这是"诊断语义都对、只是位置丢了"那一类，
   不碰 lift。
4. 不重录 pin、不写 `known_fail`、不改用例。

## 6. 为什么这需要作者一句话，而不是"再修一条红"

**同一个拒绝，plan 里有两条相反的期望，而且都在尖上：**

- `transforms.jvp_range_loop_names_its_iterable`（尖上**绿**）把"拒绝"钉成期望，它的 desc 自己说明
  这不是在祝福现状："this entry pins where the refusal stops today rather than blessing the sentence --
  the case says a refusal is not an answer"；
- `transpose_loop_escape.int_is_a_zero_tangent_space`（**红**）要的是 lift 之后的 `10.0` 与 `(1.0)…(4.0)`。

两条用例的被求导函数都含 `for`，可迭代值都是常量范围。**哪一条代表意图，是语言层的判断**：
流在求导里的地位（路过即零 / 不可求导的构造），决定的是"这棵树里哪条用例是对的"，
不是"哪一层少了一个分支"。

## 7. 这条红仍红（本枝只改了它能不能被读出来）

本枝有两笔，都在问句之外、都在第 5 节说的"语义不动"之内：

- `beb5eada8f`：`fail(JvpGraph &)` 不再丢已经写下的话（丢图不丢话）；
- `3023325f80`：循环的放弃点**开始写话**（`loopGiveUp`），内核把这句话接到裸 fallback 后面。

**改后的读数（原文，运行器在 200 字处截断）：**

```
[stderr] READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}
[stderr] (transpose_loop_escape_int)…/transpose_loop_escape_int.cml:59:28: [Error]: An error has occurred: transforms: jvp has no forward transform for this function (a loop the forward lif...
```

接在后面的是 `a loop the forward lift could not rebuild: the next round's state has no lifted form`。
它说的是**停在哪一层**：循环的重建。

**停下那一层的定位**（一次性探针，读数进这里，探针已撤、`src/` 里不留）：两处都是
`newState == rt::kInvalidNodeRef`（`jvp.cpp:3339`、`:3426`）——循环体的结果没有可抬的形式、
凑不出下一轮的状态。所以这条红**不是"句子被清掉"，是"从来没有写过"**；第 4 节 ㈠ 的问句因此
更具体：常量范围的循环**该不该被重建**，与它**该怎么重建**，是两件事。

**语义、pin、用例都没有动**，因此：

- 这条红仍红：`compile/transforms` 229/225 过/3 红（`two_values_of_two_kinds`、
  `int_is_a_zero_tangent_space`、`cml_var_holding_a_lambda`），`feat/transforms` 72/45 过/2 红
  （`compositions.grad_vmap_f` 那对）；
- 位置仍是 `…cml:59:28`：循环内部没有这个变换自己的节点可指，位置本来就在 `jvp` 调用处，
  而这一处有两条 plan 用例钉着；
- 第 4 节的三个问句**一条都没被回答**。本枝交付的不是"它变绿了"，是"它现在说得出自己停在
  循环的重建上"。作者裁下来之前，这条红与那条绿仍然是同一个拒绝的两种期望。

## 答复（决策者，2026-11-29）

不该拒绝，本页默认第 1 条与原则相反。设计原则（9.9 一节）：只有循环遍历的值**依赖**被求导参数、又没有切向量时才拒绝；离散值的梯度为零，常量由提升得到零切向量。`0 .. 3` 是常量范围，循环照常提升。真要拒绝时，位置落在循环和那个可迭代值上，不落在 `jvp` 的调用处。

修法：补常量可迭代值的循环重建；`transforms.jvp_range_loop_names_its_iterable` 钉的是错的期望，改成期望求导值；新增一条"循环遍历依赖 x 的流"的用例，要在循环处被拒。验收：`int_is_a_zero_tangent_space` 转绿。
