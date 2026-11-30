# path-argument-writeback

## 2026-11-30T17:00+08:00 立项（`lane-stdlib-reds` 修 `var-record-field-arg` 时实测撞出来的第二层缺陷）

修好"字面量记录的字段能不能传给 `var` 形参"（`var-record-field-arg`）之后，三条字段用例实跑，② 不符：

```
=== field_distinct_roots.cml（var p = { a: 1 }; var q = { a: 2 }; combine(p.a, q.a)）===
14          ← 返回值对：14 = 2 + 12，说明两个值都进去了
p.a=1       ← 应 2
q.a=2       ← 应 12
```

`combine` 体内是 `x = x + 1; y = y + 10; return x + y` ⇒ `var` 形参的"传回新值"没有回到调用方的**路径**上。原则 `docs/design-principles.cn.md:198` 明写「实参必须是 `var` 名字，**或以它开头的路径**（`f(a[i])` 写回 `a[i]`）」⇒ **路径实参的写回没有实现**（目前只对整变量实现）。

**与相邻两件的分工**：
- `var-record-field-arg`（已修）解决"`p.a` **能不能传**"——判定复用之后能传了；
- 本项解决"传了之后**写得回去吗**"——现在写不回去；
- `var-arg-same-root`（在 `lane/exit-path-crash`）解决"同根两次应报错"。

**为什么 ② 的用例暂不入计划**：按当前事实录 `14 / p.a=1 / q.a=2`，等于**用测试把缺陷固化成规范**（原则优先于读数，`AGENTS.md`）。② 留作本项的验收用例，修好后与 `14 / p.a=2 / q.a=12` 一起进 `feat/compile/array_alias`。

**待办**：只读定位"路径实参的写回"这条链（`__assn__`/`__set_field__` 一类在实参绑定处是否有对应生成），先给判定点与改法，再决定派谁做（`src/compile` 的语义面）。

## 2026-11-30T17:02+08:00 我独立复现（比 `lane-stdlib-reds` 报的更宽）

用主检出的二进制（`out/latest/bin/camel.exe`，`D:\Temp\wtprobe\`，只读探针，未进任何枝）跑了两份最小程序：

```
【一名 + 一下标】                    【两下标】
func bump(var x: int) => int {        func bump(var x: int) => int {
    x = x + 1; return x }                 x = x + 1; return x }
var a = 1                             var xs = [1, 2]
println(bump(a))    -> 2              println(bump(xs[0])) -> 2
println('a={}'->format<a>) -> a=2     println('xs[0]={}'->format<xs[0]>) -> xs[0]=1
var xs = [1, 2]
println(bump(xs[1])) -> 3
println('xs[1]={}'->format<xs[1]>) -> xs[1]=2
```

⇒ **整名字的写回有效**（`a=2`），**下标路径的写回无效**（`xs[0]` 仍是 1、`xs[1]` 仍是 2，而返回值 `2`/`3` 证明值进去了）。也就是说：

- `f(a)`：传进去、写回来 ✓
- `f(a[i])`：传进去、**写不回来** ✗（原则 `docs/design-principles.cn.md:198` 明写「`f(a[i])` 写回 `a[i]`」）
- `f(p.a)`：目前连传都传不进去（`ImmutablePassedToVarParam`，`var-record-field-arg` 在修）

**这解释了为什么 `var-arg-same-root` 那三条 `array_alias` 用例能绿**：它们只判"**报不报错**"（`f(xs[0], xs[1])` 应报同根），不判写回值——所以这条缺陷从未被任何用例钉到。

**影响面**：凡是"以下标/字段路径作 `var` 实参"的程序，写回都静默丢失（返回值对、副作用丢），这是**静默错**（不是编译错），比编译错更危险。**优先级**：高于本项原本的"字段路径写回"，因为它是同一机制、且影响所有下标实参。

## 2026-11-30T17:07+08:00 负责方改为决策者（`D-1130-278`），并入 `var-record-field-arg`

决策者裁定 **(甲) 且他来修**：`dm/path-writeback`（不占分支闸）。理由：字段实参准入与路径实参写回**是同一机制**——实参侧另写了一份"根是不是 var"的判定且写错，写回也没接到路径赋值上。修法：写回＝调用后对那条路径做一次赋值，复用原则 210 的路径赋值降级与赋值侧的根判定，**不另写一套**。

本项并入 `var-record-field-arg`（后者 history 记一句），两件事一份交付：① 判定复用（`Builder::isWritableNameRoot`，`lane/exit-path-crash` 上已验证，可 cherry-pick 给 `dm/path-writeback` 当起点）；② 写回接线（`argumentMayWriteBack` 已知"会不会写回"却无人据此发赋值）。② 的用例（`14 / p.a=2 / q.a=12`）随修一起录，不单独提交。

## 2026-11-30T17:10+08:00 前置判据：捕获的名字算不算可写根（8 条用例的界线）

`lane-stdlib-reds` 把 `isWritableNameRoot` 那笔（本地 `3e74f0be45`，未推）单跑 `--changed`（基 `3a5364c1ec`）：

```
[SUMMARY] total: 2429, pass: 2419, fail: 10
[FAIL] err.capture_escapes
[FAIL] compile.state_escape.escape_return / escape_field / escape_array / escape_stored_by_callee / escape_into_closure
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm / int_is_a_zero_tangent_space.nvm   ← 既存
[FAIL] err.a_closure_assigns_a_captured_var
[FAIL] err.a_captured_name_handed_to_a_var_parameter_inside_the_closure
```

⇒ **`immutableNameOf` 的判据一换，"闭包里捕获的 `var` 交给 `var` 形参"这一族 8 条从"拒"变"受"**。`requireCapturedNameWritable`（`builder_calls.cpp:1007`）是原则 3.5/197 的另一条规则，诊断原判"不在合并范围"，现在证明**它会与合并面相交**：可写根的三种表示（`isVariable`／`ssa_.find`／`loopStatePorts_`）里，捕获的名字落在哪一类，决定了这 8 条是拒还是受。

**这是 `dm/path-writeback` 必须先定的一句**（已报决策者 `D-1130-279` 的回执里）：捕获的名字算不算"可写根"。定了它，`isWritableNameRoot` 才能既修好字段/下标实参、又不动捕获面。

## 2026-11-30T18:13+08:00 决策者：阶段

 dm/path-writeback 已合入 integration 06b816a026：f(a[i]) 与 f(p.a) 写回、下标在调用前只求值一次（括号实参、with 实参、管道接收者三种形式共用 argumentPlaceOf）、闭包捕获的名字不是可写根；var_path_argument 33/33、相关 12 计划 288/288。后续：C++ 算子的 var 输入、rest 展开、具名实参位置。
