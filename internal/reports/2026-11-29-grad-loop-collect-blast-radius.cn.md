# (a) 的爆炸半径：仓库里有多少"区间形状的循环"

**类型**：只读判断。**本轮只判不修**：`src/`、`test/cases/`、`test/plans/` **一字未改**，不选路、不写代码。
前情：A（`8000c58038`）已量出对本用例无效；接入方案 (a)（在 `buildStreamLoop` 里接上在点判据）判过、
**未实现**；这一页只数"接上之后会被波及的循环"。

## ⓪ 口径（先说仪器，再说数）

- 文件集：`git ls-files -- test/cases`（同理 `src/stdlib`）筛 `*.cml`。
- 行匹配：`for\s+(\w+)\s+in\s+(.+?)(?:\s+do\b|\])`；跳过 trim 后以 `//` 或 `#` 开头的行（注释）。
- 分组：迭代式文本里含 `..` 记为 **range（区间）**，否则记为 **other**。
- "会 append"：该 `for` 所在行起的 **±8 行窗口**内出现 `->append`（文本启发式，不是类型推断）。
- 走哪条路径（代码读数）：迭代对象是 Stream，或迭代一个"答出 Stream"的值，就进 `buildStreamLoop`
  （`builder_control.cpp:3514-3519`、`:3521-3526`）；区间 `a..b` 经 `Range.__iter__` 变成 Stream
  （`:3501-3504`，注释原文"There is no loop form of an interval"）。数组迭代（`for x in xs`）不走这条
  （`:3523` `streamed == nullptr`）⇒ 只有**区间或 stream** 的循环会被 (a) 波及。

## ① `test/cases/**`（262 个 `.cml`，共 495 处 `for`）

| 组 | 处数 | 文件数 | 其中"±8 行内有 `->append`" |
|---|---|---|---|
| range（区间） | **86** | **51** | **4 处 / 3 文件** |
| other（数组/stream/字面量…） | **409** | **222** | 17 处 / 13 文件 |

区间 · 抽 5 例（逐字）：
```
test/cases/loops/grad_loop_collect.cml:13              let losses: float[] = loop acc = [] for i in 0 .. n do acc->append<float(i) * w>
test/cases/compile/static_expansion/static_loop_sequence.cml:12   return static loop acc = 0 for i in 0 .. 5 do acc + i
test/cases/compile/transforms/softmax_axis_after_layout.cml:47    let xs = reshape<[8, 16]>([0.0 for i in 0 .. 128] as float[])
test/cases/compile/transforms/rules_angle_args_reshape_shape.cml:31  let (value, tangent) = jvp(loss_reshape_shape)(xs as float[], [0.5 for i in 0 .. 128] as float[])
test/cases/compile/literals/comprehension_in_position.cml:19      let pair: (f32[], int) = ([f32(i) for i in 0 .. n], 7)
```
other · 抽 5 例（逐字）：
```
test/cases/modules/tiles/loop_multi_device.cml:7      return loop x = a, y = b for k in [1, 2, 3] do (y, x)
test/cases/trans/cml/loop.cml:4                       return loop acc = 0 for x in xs do acc + x
test/cases/compile/stream/generators_error_element.cml:30   loop acc = 0 for v in literal() do sync {
test/cases/compile/stream/arm_error_keeps_its_diagnosis.cml:21   println(loop acc = 0 for x in s do acc + x)
test/cases/modules/tiles/loop_device.cml:13           return loop s = a for k in empty do s * b + a
```

**"区间 + append"的 4 处（(a) 直接波及的用例循环）**：
```
test/cases/compile/literals/empty_array_context.cml:17   loop acc = [] for i in 0 .. n do acc->append<i * i>
test/cases/compile/literals/empty_array_context.cml:27   let squares: int[] = loop acc = [] for i in 0 .. n do acc->append<i * i>
test/cases/loops/edges.cml:5                             let squares = loop acc = none for x in 1 .. 6 do acc->append<x * x>
test/cases/loops/grad_loop_collect.cml:13                （本用例，红）
```

## ② `src/stdlib/**`（8 个 `.cml`，共 21 处 `for`）

| 组 | 处数 | 文件数 | 其中"±8 行内有 `->append`" |
|---|---|---|---|
| range（区间） | **9** | **4** | **0** |
| other | **12** | **6** | **2 处 / 2 文件** |

- 区间 9 处：`array.cml:214`、`array.cml:226`、`rules.cml:551/564/576`、`random.cml:115/148`、
  `str.cml:121/145` —— **没有一处 append**（都是比较、调用、推导式）。
- other 里那 2 处 append：
  - `src/stdlib/array.cml:91` `loop kept = none for x in xs do … kept->append<x>` —— 数组迭代，走正常路径；
  - **`src/stdlib/stream.cml:183`** `return loop out = none for x in s do out->append<x>` ——
    **stream 迭代 + append**，这就是 `collect::<T>`（`:181-184`），是 stdlib 里唯一会被 (a) 改到的那一个，
    改后 `collect` 从"每轮复制"变成摊销追加。

## ③ 有没有绿用例钉了"分配次数 / 块数 / `copy_arr` 次数"

有，**6 条**（前 4 条是硬数字，第 5 条只断言关系，第 6 条是红的那条）：

| # | 用例 / 计划位置 | 钉的期望（片段） | 循环形状 |
|---|---|---|---|
| 1 | `loops.state_in_place` — `test/plans/feat/linear/loops.plan.toml:647`，期望 `:655` | `"200 200 1 199\n0 7 0 7 3 0 7\n6 1 0 5\n…"`（nvm/fvm/jit/prl 四后端一致） | `while` + **数组** `for`（`state_in_place.cml:28 for x in xs`） |
| 2 | `loops.state_in_place.multi` — 同文件 `:659`，期望 `:667` | `"200 0 0 198 199 false 199\n…"` | `while` |
| 3 | `loops.hof_compact_element_view` — 同文件 `:671`，期望 `:679` | `"10000 1 5000 1\n100000000 0 0\n"` | `while`/高阶算子 |
| 4 | `path_assigned.allocs` — `test/plans/feat/linear/var_reference.plan.toml:1407`，期望 `:1415` | `"1 0 0\n10 11 39 3\n1\n10 100\n10\n9 19\n"` | 循环里的路径赋值（非区间收集） |
| 5 | `feat/mm` 的块计数断言 — `test/plans/feat/mm/gc_pacing.plan.toml:142-150`、`:176-184` | 读 `base/peak/low/dropped/released/total` 但**只断言关系**，不钉定值 | GC 压测 |
| 6 | `loops.grad_loop_collect` — `test/plans/feat/linear/loops.plan.toml:696`，期望 `:702` | `"6.0\n3.0\n1998.0\n1\n"`（**红**） | **区间** `for` |

**交叉核对（这条最关键）**：全仓库调 `std::mem::blocks()` 的用例共 **14 个**
（`feat/mm` 的 6 个 gc 用例、`feat/mm/mem_blocks.cml`、`linear/byref/path_assigned_allocs.cml`、
`loops/{grad_loop_collect,hof_block_alloc,state_in_place,state_in_place_block,state_in_place_multi}.cml`、
`probe/gc_pacing_probe2.cml`）；其中含"**区间 for + append**"的只有 **1 个**：
`test/cases/loops/grad_loop_collect.cml:13` —— **正是红着的那一个**。含"`for x in <标识符>` + append"的
也只有 1 个 `state_in_place.cml:28`，而那是**数组**迭代（走正常路径、今天就已经 in-place）。

## ④ 结论（一句）

**(a) 的影响面 = 4 处用例循环（3 个文件）+ 1 个 stdlib 循环（`stream.cml:183` 的 `collect`）；
其中钉了分配量的 K = 1，且那 1 个就是红着的 `grad_loop_collect` ⇒ 风险等级：低**。
绿用例里没有任何一个钉了"区间形状"的分配量；(a) 只改区间/stream 路径，既有绿钉子在 `while` 与数组形状上。

## 未测与边界

- 未测：`other` 那 17 处 append 里哪些迭代的是 **stream**（文本看不出类型；若其中有 stream 迭代的收集循环，
  (a) 会一并改到它们，**未逐个确认**）。这是本页唯一的上界不清处。
- 未测：`src/stdlib` 之外的 `.cml`（`benchmarks/`、`demos/`、`internal/` 下的程序）未普查。
- 本页所有计数都由 ⓪ 的口径算出，**不是**"跑一遍全部用例"的读数；`copy_arr` 的文本出现次数未单独统计
  （计划里没有以它作为断言的）。
- 只读确认：`git status --porcelain=v1 -uall` 为空（除本页与本页的索引行）。