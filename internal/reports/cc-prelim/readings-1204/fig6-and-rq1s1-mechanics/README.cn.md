# 图 6 与 RQ1 §1 的机制底稿：效应只在前向一半跑一次，标记算子按声明调用

**一句话**：两个判据各自落在一条机制上。图 6（带效应（`println`）的循环体求导）落在“效应算子被当作语句拷贝、只在 forward half 跑一次、不为它产生方向”这条规则，加上循环提升与 split 的 cut **都用同一组 `waits` 在 pair 上重建 `gate`**；RQ1 §1（宏体里跑 `opt::cse` / `opt::inline` 这类真改写的遍）落在“算子对宏执行可用”只有一条判据——**有 executor 答复这个 URI，或算子表声明了它怎么调用收到的函数值**——而 `:mark/isolate` 的隔离边界必须开在 `try` 之外。

**口径（写正文时照这几句，不要写成别的意思）**：

1. 效应**只在前向一半执行一次**；提升只作用于**数据状态**，效应不进 tangent、也不进 tape。
2. 反向的答案与“同一个循环去掉 print”**逐位相同**——不是容差相等。所以“打印一次”不是实现细节，是设计：导函数不许取决于程序有没有打印。
3. 语句（`println`）之所以活得下来，是因为 lift 与 cut 两侧都用**同样的 `waits`** 在 pair 上重建了 `gate`：少带一条等于少跑一条语句，多带一条等于在没人写的地方跑一条语句，把语句放进反向半等于按 tape 步数重复。
4. 宏的可用性**没有白名单**：判据只有上面那一条。按它扫描，被旧判据挡住、被新判据放行的算子**是且仅是 `:mark/isolate`**。

## 1. effect 规则只看 record：三条推论

改的是 `src/stdlib/transforms/jvp.cpp` 里 forward lift 的 effect 分支。旧读法是“算子有副作用**且**它读的值在动 ⇒ 零导数、按语句拷贝”，于是**导数取决于程序有没有打印**：同一段算术加一行 `println(p)`，`jvp` 就从“能算”变成“拒绝”。新读法只问 record 的 `effectOf(uri)`。

> 旧判据：`(Effectful || Undeclared) && !readsAMovingValue` ⇒ 拷贝 + 零 tangent。
> 新判据：`(Effectful && !callsAHandedFunction) || (Undeclared && !readsAMovingValue)` ⇒ 拷贝 + 零 tangent。

三条推论（这三句是图 6 的正文骨架）：

1. **效应算子没有导数，无论它的操作数动不动。** `Effectful` 是“伸到程序之外”，与操作数有没有方向无关；一个 `println(p)` 读的是会动的值，但它仍然没有方向。
2. **它的拷贝就是语句本身，跑一次，只在 forward half。** forward half 读的是**值**——算子的输入本来就用 `valueOf` 取（`inputs.push_back(valueOf[input] != kInvalid ? valueOf[input] : copyOf[input])`），不取 pair——所以效应看到的永远是数据状态，而不是 `(值, 切向)`。
3. **不为它产生 tangent，也不进 tape。** 反向半走 tape，tape 里没有它，所以反向的答案与无 print 版逐位相同（读数见 §2.4）。

仍然保守的两条读法（record **没有**说“伸到程序之外”的两种）：

- **未声明 effect（`Undeclared`）**：只在它读的东西都不动时才给零导数；否则按规则求导、没规则就按名字拒绝（`:mark/reduce_arr` 曾经这样就答出过一串零）。
- **调用“被递进来的函数值”的算子**（`callsAHandedFunction`）：不能按语句拷贝——拷贝会把**没提升的**被调函数再跑一遍，效应会跑两次；必须走规则或按名字拒绝。这一条与上一条一起，保证“零导数”只出现在真的没有方向的地方。

## 2. 循环 lift 与 split 的 cut 各自怎么用同样的 `waits` 在 pair 上重建 `gate`

### 2.1 事实：带语句的循环体，body 的 result 是 `gate`，不是值

`loop p = x while p < 2.0 do { println(p); p * p }` 的循环体里，`println(p)` 是**语句**：它挂在“把这一轮状态交出去”的那个 `gate` 的 order/sync 上。于是 body 的 result 是 `gate`，值在 gate 后面。

forward lift 的 walk 读 `gate` 的方式是“只转发，读它带的东西”（`reinterp_walk`：*a gate only forwards; the walk reaches what it carries through the exit*），所以 `tangentOf[gate]` **不存在**。旧代码在这里直接放弃，拒绝原因退化成 `the walk stopped inside the loop`（这也是为什么这次一并修了 fallback 覆盖问题：真实原因不再被“the next round's state has no lifted form”吞掉）。

### 2.2 lift 侧（`jvp.cpp` 的循环 lift）

- 用 `rt::valueBehindGates(function, exit)` 取到 gate 后面的值；
- `pair = liftedPair(copyOf[value], tangentOf[value])`（原逻辑不变，只是作用在值上，不再作用在 gate 上）；
- 用 `addCopiedGate(exit, pairType, pair)` 在 pair 上**重建**这个 gate：waits 逐条拷（`copiedGate` 用 `store.copied/chain`，某个 wait 没有拷贝就整份拒绝，而不是悄悄丢一条语句），gate 的类型取 pair 类型；
- 循环节点 `with 0` 拿的是重建后的 gate，所以“这一轮交出去的状态”仍然是一个**带同样顺序**的 gate。

### 2.3 cut 侧（`split_loop_cut.cpp`）

- 读 body result 时**穿过 gate**（`valueBehindGates`）拿到 pair 构造，cut 需要的是值/切向两半，不是 gate；
- forward loop 的 body 里用**同一组 waits** 重建一个 gate 包住 value 半的 tuple：`statementPredsOf(*function, cut.bodyGate)` 拿 order/sync，逐条 `forward.copyHalf` 拷进 forward body，`setOrderInputs` / `setSyncInputs` 照原样写回，作为 forward body 的 result 与 loop 的 `with 0`；
- 反向半走 tape，**不带任何一条 waits**——所以语句不会按 tape 步数重复。

两侧都必须是“同样的 waits”，这就是 §1 口径 3 的机制来源：gate 的**顺序就是效应本身**。

### 2.4 读数（这个机制的可观测后果）

`test/cases/compile/transforms/loop_with_effect_gradient.cml`（plan 条目 `loop_gradient.body_effect_runs_once_per_round` 钉死 stdout 全文）：

```
1.2
1.44
quiet value=2.07359999999999989 slope=6.91199999999999992
loud  value=2.07359999999999989 slope=6.91199999999999992
same_value=true same_slope=true
```

- 1.2 起跑两轮（1.2 < 2.0，再 1.44 < 2.0）⇒ 打印 `1.2`、`1.44` 各**一次**，不多不少；
- 值 `2.0736`（= 1.44²）、斜率 `6.912`（= 4x³）；
- `same_value` / `same_slope` 是 **float 相等**（`==`，不是容差），quiet 与 loud 两版逐位相同；nvm 与 fvm 同；
- 单跑 `jvp(f)(1.2)`（`transforms` 的 `jvp`）也打印 `1.2`、`1.44`，答 `(2.0736, 6.912)`。

## 3. `:mark/isolate` 的边界为什么必须开在 `try` 之外

宏求值里 marked call 的读法（`src/stdlib/std/macro/eval.cpp`）：**边界包住整次调用**，只有程序自身的 fault 才转成失败值，结果落进节点的 `T!`。

C++ 语义是关键：**`try` 块内声明的对象在 unwinding 时、进入 handler 之前就析构**。如果把 `FaultIsolationScope` 声明在 `try` 里，handler 读 fault 时边界已经关了 ⇒ `reportRuntimeFault` 走“**记录**”分支而不是“**描述**”分支 ⇒ 诊断 `persisted=1`、`isIsolatedFault(diagnostic)` 为假 ⇒ fault 以 `RuntimeDiag::DivisionByZero` 泄漏出去，外面再包一层 `MacroEvaluationFailed`，程序打印不出 `-1` / `25`。

所以：

```cpp
FaultIsolationScope boundary;      // 在 try 之外，作用域覆盖 handler
try { value = executeFunction(callee, fillNormPorts, false); }
catch (const RuntimeFault &raised) { /* 边界还开着，report 会 describe */ }
```

补充一句以免读错：nodevm 里同名代码看起来把边界放在 `try` 里却没问题，是因为调度器的转换发生在**解释器自己的帧**里——转换发生时边界还开着。宏求值器没有那一层帧，handler 就是转换点，所以边界必须写在 `try` 外。

### 3.1 一条规则，不是一个名单

判据：**算子对宏执行可用 ⟺ 有 executor 答复这个 URI，或算子表声明了它怎么调用收到的函数值**（`OperatorTable::elementCalls` / `ElementCalls.shape`），声明里的 shape 按调度器同样的读法执行。

按这条判据扫一遍表里声明了 element-call shape 的算子（共 8 个）：

| 算子 | 声明 shape | executor 有 kernel？ | 旧判据 | 新判据 |
|---|---|---|---|---|
| `:mark/map_arr` | Map | 有（`mark/*` 六个之一） | 可用 | 可用（不变） |
| `:mark/filter_arr` | Filter | 有 | 可用 | 可用（不变） |
| `:mark/reduce_arr` | Fold | 有 | 可用 | 可用（不变） |
| `:mark/foreach_arr` | Foreach | 有 | 可用 | 可用（不变） |
| `:mark/unordered_reduce_arr` | Fold | 有 | 可用 | 可用（不变） |
| `:mark/unordered_foreach_arr` | Foreach | 有 | 可用 | 可用（不变） |
| `:time/timed` | Isolate | 有（`time` 模块的 `timed`） | 可用 | 可用（不变） |
| `:mark/isolate` | Isolate | **没有**（无 kernel、无 factory） | **不可用** | **可用** |

**被旧判据挡住、被新判据放行的算子，是且仅是 `:mark/isolate`** —— 而这正是改写遍的编辑块 lowering 所依赖的那个节点（`opt::cse` / `opt::inline` 真改写时就会碰到它）。`macro body` 里 `map`/`filter`/`reduce` 本来就走 kernel（实测 `mapped=9.000000`），行为不变。

### 3.2 读数

| 用例 | 程序 | 结果 |
|---|---|---|
| `test/cases/compile/pass_call/cse_in_a_macro_body.cml` | `#macro` 里 `repeated->opt::cse !! repeated`，再 `optimized(2.0)` | `cse_value=16.00000000000000000` |
| `test/cases/compile/pass_call/inline_in_a_macro_body.cml` | `#macro` 里 `outer->opt::inline !! outer`，再 `outer(3.0)` | `inline_value=18.00000000000000000` |
| `test/cases/consistency/attempt/in_macro.cml` | `attempt(func (d: int) => int { … / d })(0)` 的 `!!` 臂 | 打印 `-1`、`25`（原先泄漏 `DivisionByZero` + `MacroEvaluationFailed`） |

`attempt.plan.toml` 里这一条的 `known_fail*` 行已全部删除，条目 `attempt.macro.marked_call` 实跑 PASS——这是随语义改，不是放宽断言。

## 4. 这两条机制各自被哪些 plan 条目钉住

| plan 条目 | 钉的是 |
|---|---|
| `loop_gradient.body_effect_runs_once_per_round` | stdout 全文：两行 print + quiet/loud 的逐位相等（§2.4） |
| `pass_call.cse_in_a_macro_body` | 宏体里 `opt::cse` 真改写后的值 16 |
| `pass_call.inline_in_a_macro_body` | 宏体里 `opt::inline` 真改写后的值 18 |
| `attempt.macro.marked_call`（原 known_fail） | marked call 在宏体里隔离成 `T!`：`-1` / `25` |

回归读数（定向 plan 文件级，`-Build release`，jobs 4；不是整层、没有 full/slow）：`feat/compile/pass_call` 9 total / 5 pass / 0 fail；`feat/consistency/attempt` 115 / 11 / 0；`feat/transforms/loop_gradient` 48 / 25 / 0；`feat/transforms/split` 30 / 23 / 0；`feat/transforms`（目录级）109 / 60 / 0（另有 2 条既有 known failure，与本页无关）；`feat/modules/autodiff` 215 / 159 / 0。

## 5. 讲的时候不要说什么

- 不要说“`println` 的导数按零处理所以才能求导”——零导数不是重点，**效应只在前向一半跑一次、且不进反向**才是重点；重点错了，反例就是“打印两次”或“反向再打一次”。
- 不要说“宏执行器放行了某个算子清单”——判据只有一条（§3.1）；说成清单就等于说成白名单。
- 不要把 `same_value` / `same_slope` 说成“误差范围内相同”——它们是 float 的 `==`。
- 不要把 `:mark/isolate` 的修复说成“给宏执行器加了个算子”——加的是**判据**：从“executor 答复”改成“executor 答复**或**表声明了怎么调用”，执行的是后者那条声明。