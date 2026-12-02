# var 实参与路径：写回、同根诊断、剩余写法

## 2026-11-30T16:29+08:00 立项（`lane-stdlib-reds` 交回 + 我的裁定）

（原事项 `var-arg-same-root`：同一次调用里两个 var 实参同根：具名语义诊断）

原则 198（`docs/design-principles.cn.md`）：`var` 形参是"传入值、传回新值"，`f(a[i])` 写回 `a[i]`；**"同一次调用里两个 `var` 实参以同一个名字开头，是编译错误（重复的写回目标；下标运行期才知道，所以按根判）"**。此前**没有实现**：`f(a, a)` 今天编译通过并运行（`lane-stdlib-reds` 手动跑原文，`std::fvm` 打印 `2`）。

**实现**（`builder_call.cpp`，`isVar` 分支，`passArgument` 之前一个集合）：
- 判定键 = **实参路径的根名**：`rootOf` 取路径里第一个程序写的名字（`DREF` 名字截到 `[` 或 `.` 之前），跳过 `__idx__` 这类算子名；
- 重复 ⇒ 报 `SemanticDiag::VarArgumentSameRoot`（`0x000222`、severity **error**、正文照原则 198）+ `throw BuildAbortException()`；
- 诊断条目由 `node scripts/diagnostics-catalog.mjs --write` 生成（手改会被构建判"与 registry 不一致"）；`docs/cli.cn.md` 不改（那张表是效应/流水线的**警告**表）。

**真跑原文**：`combine(xs[0], xs[1])` → `error[SemanticDiag::VarArgumentSameRoot]: This call writes back into 'xs' twice.`；`combine(a, a)` → `… into 'a' twice.`；`combine(a, b)` → 无输出 rc 0。字段路径 `f(v.a, v.b)` 无可靠结构体语法，未实测，按同一根判定覆盖。

**与既有用例的第一次正面冲突**：`test/cases/linear/byref/var_param_reference.cml:119` 的 `both(e, e)` 期望 exit 0 ⇒ 新红 `var_param.default`/`var_param.fvm`。**裁定：改用例、不收窄检查**（原则优先；那行只是顺带用到 `var` 位置）——改成 `both(e, f)` 并在上方注明理由，期望文本一字不动。

**顺带确认**：`test/plans/feat/compile/var.plan.toml:270-291` 的 `var.unused_assigned_value_is_a_dropped_value` 已是"没人读的 `var` 赋值不报 `IgnoredSideEffect`"那条（`expect_output_not_contains`），不需要新写；`IgnoredSideEffect` 的"真触发形状"未找到，记一笔不造。

## 2026-11-30T16:37+08:00 立项（`lane-stdlib-reds` 实测撞出来的）

（原事项 `var-record-field-arg`：var 记录的字段作实参被判 immutable：判定没穿过路径）

`lane-stdlib-reds` 按 `D-1130-266` 去实测字段路径 `f(p.a, p.b)`（`var p = { a: 1, b: 2 }`），两种形状都在**更早**的检查上被拦：

```
=== fieldref: var p = { a: 1, b: 2 }; combine(p.a, p.b) ===
error[SemanticDiag::ImmutablePassedToVarParam]: 'p' is immutable and cannot be passed to a var parameter of 'combine'.
=== fieldok: var p = { a: 1 }; var q = { a: 2 }; combine(p.a, q.a) ===
error[SemanticDiag::ImmutablePassedToVarParam]: 'p' is immutable and cannot be passed to a var parameter of 'combine'.
```

**这是缺陷，不是"不可达"**：`docs/design-principles.cn.md:198` 明写"实参必须是 `var` 名字，**或以它开头的路径**（`f(a[i])` 写回 `a[i]`）"——`p.a` 以 `var p` 开头，本来就是合法可写实参。而同一个 `p` 的 `p.x = 9` 赋值**能过**（`test/cases/linear/byref/field_assigned.cml` 就是这条），⇒ 赋值侧的"根是否可变"判定与实参侧的判定**不一致**（第二份真相）。

**现状**：`VarArgumentSameRoot` 的字段路径实测**挂起**，等本项修好后由 `var-arg-same-root` 接着做；本项先只读定位（谁判 immutable、为什么不看路径根），不给改法也不动别的枝。

**口径**：与原则冲突以原则为准（`AGENTS.md`）；不为了让用例变绿改语义。

## 2026-11-30T17:00+08:00 立项（`lane-stdlib-reds` 修 `var-record-field-arg` 时实测撞出来的第二层缺陷）

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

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

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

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

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

决策者裁定 **(甲) 且他来修**：`dm/path-writeback`（不占分支闸）。理由：字段实参准入与路径实参写回**是同一机制**——实参侧另写了一份"根是不是 var"的判定且写错，写回也没接到路径赋值上。修法：写回＝调用后对那条路径做一次赋值，复用原则 210 的路径赋值降级与赋值侧的根判定，**不另写一套**。

本项并入 `var-record-field-arg`（后者 history 记一句），两件事一份交付：① 判定复用（`Builder::isWritableNameRoot`，`lane/exit-path-crash` 上已验证，可 cherry-pick 给 `dm/path-writeback` 当起点）；② 写回接线（`argumentMayWriteBack` 已知"会不会写回"却无人据此发赋值）。② 的用例（`14 / p.a=2 / q.a=12`）随修一起录，不单独提交。

## 2026-11-30T17:07+08:00 并入 `path-argument-writeback`（决策者 `D-1130-278`）

（原事项 `var-record-field-arg`：var 记录的字段作实参被判 immutable：判定没穿过路径）

本项与 `path-argument-writeback` 是**同一机制**：实参侧另写了一份"根是不是 var"的判定（`immutableNameOf`，`builder_with.cpp:49` L57-63）且写错，同时"写回"没有接到路径赋值上。决策者裁定合成一件，由他那边子代理在 `dm/path-writeback` 上做（不占分支闸），负责方记为 decision-maker。本项不再单独派工；字段用例（`combine(p.a,p.b)` 应报同根、`combine(p.a,q.a)` 应干净并写回 `p.a=2 / q.a=12`、`combine(p.a,p.a)` 应报）随它一起录。

## 2026-11-30T17:10+08:00 前置判据：捕获的名字算不算可写根（8 条用例的界线）

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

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

## 2026-11-30T17:35+08:00 口径定案：`exit-path-crash` 的 20 笔里 18 笔不是本事项的活（选 A）

（原事项 `var-arg-same-root`：同一次调用里两个 var 实参同根：具名语义诊断）

`lane-stdlib-reds` 交回前自查发现：枝 `lane/exit-path-crash@fd5ed3a8bd` 相对 `86bf37b860` 的 **20 笔里只有 2 笔属于本事项**（`e082f91707` 判定复用、`fd5ed3a8bd` 页面重做），其余 18 笔是**"图编辑 / exit-path"那件事**（`src/kernel`、`src/stdlib`、`test/cases`、`docs/design`、`internal/reports`）。

**我按 subject 逐条核过**：18 笔里 **17 笔的 subject 与 `lane/iv-block-commit@68178d9c7c` 上的完全相同**（`graph: commit_of is gone…`、`graph: exit hands out a node…`、`inline(at, fn, args…) binds an argument list by position` 等），第 18 笔 `50ba6dc15f` 整笔只改 `internal/reports/`，内容已由 `6c377c28fc` 随文档批落进尖。⇒ **18 笔是同一件事的另一份拷贝**，且带记录页提交本来也会被 `merge-batch` 新规①整枝跳。

**定案 A**：`git rebase --onto aaad474430 86bf37b860 lane/exit-path-crash` 只留 2 笔；18 笔落掉不算丢东西。**代价**：`efcfe319b8`（宽 AST 记录）随 18 笔落掉 ⇒ `ast_hashes.txt` 会对被落掉的用例留陈旧行，换底后跑一次 `-Check ast-hashes`（解析层轻量检查，**冻结期允许**）重录到 `0 stale`，只录 `test/` 下的用例。

**同轮只读结论**：`aaad474430` 没动 `src/compile/src/gir`、没动 `src/stdlib/std.cml`，也没动 `var_reference.plan.toml`/`var_param_reference.cml` ⇒ 换底不会动那 30 条派生期望；换底后若 `--changed` 变红，按"别的原因"查，不先怀疑期望。

**教训（r31 的真实样本）**：一条枝上出现"同一件事的另一份拷贝"时，先按 subject/补丁比**另一条枝是否已交付**，再决定"rebase 落掉"还是"压合"——压合会把两件事的说明搅在一起，B 方案就是这么坏的。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

 dm/path-writeback 已合入 integration 06b816a026：f(a[i]) 与 f(p.a) 写回、下标在调用前只求值一次（括号实参、with 实参、管道接收者三种形式共用 argumentPlaceOf）、闭包捕获的名字不是可写根；var_path_argument 33/33、相关 12 计划 288/288。后续：C++ 算子的 var 输入、rest 展开、具名实参位置。

## 2026-11-30T18:25+08:00 协调者：两条交接发现（都不改代码，记事实）

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

**① `isWritableNameRoot` 已经在尖上，本事项的"实现"降成"验证"。**
`lane-editview-commit` 在解 `lane/exit-path-crash` 的换底冲突时现查（尖 `ef38147064`）：
```
src/compile/src/gir/builder.h:3365                    bool isWritableNameRoot(const std::string &name);
src/compile/src/gir/builder_operator_writes.cpp:321   bool Builder::isWritableNameRoot(...)     ← 定义
src/compile/src/gir/builder_operator_writes.cpp:387   if (!isWritableNameRoot(name)) { … }      ← pathAssignmentOf 已调
src/compile/src/gir/builder_with.cpp:60               … || isWritableNameRoot(name) …           ← immutableNameOf 已调
src/compile/src/gir/builder_call.cpp:3149             isWritableNameRoot(moduleLevelName(root->name()))   ← 路径写回也用
```
落的正是当初诊断建议的形状与位置（很可能是 `autodiff-a7`/`opt-budget` 那批带进来的）。⇒ 这格剩下的只是两条读数：正例 `var p = {a: 1, b: 2}` 之后 `f(p.a)` 能否过；负例同一棵变量上 `p.x = 9` 是否仍报。已派 `lane-witness` 只读跑这两个最小程序。

**② "同一个根"有两份定义：`rootOf` 与 `placeRootOf`。**
同一处逻辑里，同名根判定用局部闭包 `rootOf(arg.expr)`（`builder_call.cpp` 约 3019），路径写回的根用 `placeRootOf(arg.expr)`（约 3149）。两者对"根"的定义可能不同（如 `a[0].f`、元组下标这类形状）。**这是既有语义、不是换底引入的**，`lane/editview-commit` 没有改动它、只报出来——**这是"同一概念两份真相"的形状**，交决策者判：要么证明两者对允许的形状等价（那就该合一），要么说明它们问的不是同一个问题（那就该把名字改到不撞）。本轮不派工。

### 更正（18:28）：`isWritableNameRoot` 存在 ≠ 这条路径已修好

上面 ① 说"本事项的实现降成验证"，**读数推翻了它**：`isWritableNameRoot` 在、`immutableNameOf` 里也调了它，但**"字段实参传给 `var` 形参"这一路没有走到那处判定**，正例仍红：

```
func take(var n: int) sync { n = n + 1; println(n) }
func main() sync { var p = {a: 1, b: 2}; take(p.a) }
→ error[SemanticDiag::ImmutablePassedToVarParam]: 'p' is immutable and cannot be passed to a
  var parameter of 'take'.   --> 8:10        （点名根名 'p'，不是 p.a）
```

同一二进制的对照 `var p = {a: 1, b: 2}; p.a = 9; println(p.a)` → 打印 `9`、无诊断 ⇒ **记录字面量 + `var` 根 + 直接字段写能过，只有"字段路径作 `var` 实参"这一路被拒**。负例（`let` 上的 `p.a = 9`）仍报 `ImmutablePassedToVarParam` ⇒ **没被放宽**，是"漏了这一路"，不是"松了"。

**诊断位置**：在**调用处**发，点名根名 `'p'`。这与 `lane-editview-commit` 报的另一条（`rootOf` 与 `placeRootOf` 是两份根定义）很可能是同一根因族。

**处置**：等决策者工具车落地后开 `lane/var-arg-field-path`（本事项下，一件一笔）：把调用处的 `ImmutablePassedToVarParam` 判定改成**按路径根判可写**（走 `isWritableNameRoot(rootOf(...))`，与 `pathAssignmentOf` 用同一份根的定义）。判据：上述正例通过、`let` 侧负例仍报、`var-arg-same-root` 那组三条（`distinct_roots_accepted` / `duplicate_root_refused` / `subscripted_root_refused`）逐条 PASS、`--changed` 新增红 0。

### 窄化（18:30）：被拒的只有"模块层 `var` 局部变量作根名"这一侧

四条形状并排（宿主、尖 `44926dfcda`、`std::nvm`）：

| 形状 | 读数 |
|---|---|
| A `outer(var q: {a:int,b:int}) { take(q.a) }`，`main` 里 `var p = {a:1,b:2}; outer(p)` | 打印 `2`、`exit=0`、**无诊断 → 通过** |
| B `main` 里 `var p = {a:1,b:2}; take(p.a)` | `ImmutablePassedToVarParam: 'p' is immutable …`（`8:10`）→ **红** |
| C `var p = {a:1,b:2}; p.a = 9; println(p.a)` | 打印 `9`、无诊断 → 通过 |
| D `let p = {a:1,b:2}; p.a = 9` | `ImmutablePassedToVarParam`（`3:5`）→ 红（应红） |

**同一个 `take`、同一个 `take(p.a)` 形状**：走 `var` 形参（A）通过、走**顶层/模块层 `var` 局部变量**（B）被拒；直接写字段（C）两种都能过。

⇒ **拒绝点只落在"模块层 `var` 局部变量作为根名"这一侧**：`isWritableNameRoot` 的判定在**形参根**上生效，在**模块层局部根**上没被走到（或走到了但另有判据先发诊断）。这把"`rootOf` / `placeRootOf` 两份定义"的可能范围也缩到了"模块层名字根与实参根的匹配"。

**`lane/var-arg-field-path` 的判据据此收窄**：除原先四条（正例过、`let` 负例仍报、`var-arg-same-root` 三条 PASS、新增红 0），**再加一条 A 形状的对照**——修完 A 仍要通过（不许为了修 B 把 A 弄坏）。

## 2026-11-30T19:10+08:00 协调者：收口——B 在当尖上已绿，本事项没有待修的东西

（原事项 `path-argument-writeback`：路径作 var 实参时写回不生效：值进得去、回不来）

上面 18:28 那条"正例仍红"与 18:30 那条"窄化"**都是过期读数**：它们量的是 `44926dfcda`，在决策者 `dm/path-writeback` 落尖（`06b816a026`）**之前**。在当尖上重测（宿主 `promo2`、二进制 `2026-11-30 18:26`、`std::nvm`）：

| 探针 | exit | stdout | stderr |
|---|---|---|---|
| A `outer(p)` → `take(q.a)` | 0 | `2` | 空 |
| **B `take(p.a)`** | **0** | **`2`** | **空** |
| C `var p; p.a = 9` | 0 | `9` | 空 |
| D `let p; p.a = 9` | 1 | — | `ImmutablePassedToVarParam … '<__assn__>'`（`1:42`，`^^^` 指 `p.a`）|

⇒ **B 打印 `2`**：`var` 形参拿到 `n = n + 1` 的写回值并写回 `p.a`；A 同绿（两层都写得回）；D 仍报且**应当报**（`let` 绑定写字段是真错，不是缺陷）。

**处置**：`task-586`（新建 `lane/var-arg-field-path` 修这条）**撤销**，没有派任何人写 `src/compile`。

**教训（已进协调者口径）**：判"某缺陷还在不在"之前，**必须先核读数树的尖是否早于修复那一车**——同一件事我今天在这个事项上错了两次（18:25 说"已修好"、18:28 又说"仍红"），两次都是拿旧尖当现状。

## 2026-11-30T19:40+08:00 决策者：已修好

（原事项 `var-record-field-arg`：var 记录的字段作实参被判 immutable：判定没穿过路径）

并入 `path-argument-writeback`：实参侧判定改成与路径赋值同一份根判定，随 06b816a026 合入。协调者在宿主上重测 `take(p.a)` 通过，`let` 侧仍拒。

## 2026-11-30T19:55+08:00 决策者：合并

原则 198/203/210：路径实参调用后写回，同根的两个 var 实参点名诊断；余下 C++ 算子的 var 输入、剩余参数展开、具名实参。

由 `path-argument-writeback`、`var-arg-same-root`、`var-record-field-arg` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：读数

`exit-path-crash` 换底：`ea04b2168d` → **`fd1dab7567`**（基 `240bbda13b` 换底到当尖，零冲突，两笔：`compile: a call whose two var arguments name the same place is refused` + `tests: the byref page no longer passes one variable twice`）。
`-AsMerge` 首次被工具**拒跑**（`exit 2`）：`-AsMerge reads what a merge reads; it excludes -Plan and -Changed` ⇒ 正确形状是 `-AsMerge` **单独**给选择器，不带 `-Changed`/`-ChangedBase`/`-Plan`。已按正确形状重跑。
判据里 `array_alias` 三条（`distinct_roots_accepted`/`duplicate_root_refused`/`subscripted_root_refused`）要逐条 PASS 原文，`ast hashes: … 0 stale` 要贴原句。
## 2026-11-30T21:20+08:00 协调者：交接
ar 实参的格由"位置的根"造（gir: the cell a `var` argument stands in is made from the root of the place），枝 lane/var-paths-field-root@d5c8b3d1d2，1 笔、只 uilder_call.cpp（+11/−3）。

读数：计划 eat.linear.var_path_argument 11/11（ield.fvm 的断言原文 xpect_stdout_exact = "2\n2 2\n"，即 ump(p.a) 后 p.a 1→2、p.b 不动 ⇒ 写回可见由断言证明，不是只 exit 0）；eat.linear 321/319/0（2 skip），let_to_var_param（SemanticDiag::ImmutablePassedToVarParam）、let_captured_to_var_param、ar_alias_captured、captured_write_* 全 PASS；-AsMerge 5 份计划整读、2438/2437/1，唯一红是基线族 	ranspose_loop_escape.two_values_of_two_kinds.nvm ⇒ 新增红 0；.lane 520 B。

过程中的一次误删已按纪律单列并恢复：	est/plans/probe/ 在 HEAD 与 origin/integration 各 23 份计划，diff --stat 只有 uilder_call.cpp，status 0 行。

## 2026-12-01T05:10+08:00 顶层 `var` 影响面读数（`D-1201-023`）+ 捕获 `var` 并入（`D-1201-026`）
**① `benchmarks` 里真有其事：7 个文件 7 条，其中 4 条在 fast 层**
| 文件 | 是什么 | 谁跑 | 处置 |
|---|---|---|---|
| `benchmarks/parallel/cases/merge_sort_pure.cml:23` `var blockSize: int = 16` | 值来自 `main` 参数（`:71` 赋值、`:61` 递归里读） | `perf/merge_sort_pure`（不在 fast） | **真需要模块级可变**：优先"把 `blockSize` 作参数穿过递归"，次选 `Ref<int>` |
| `benchmarks/rq3/autodiff/rnn_varlen.cml:28` `var writes: int = 0` | 函数体 `writes = writes + 1`（`:54`），前后读数打 `EFFECT library_writes=1 engine_writes=1`（`:84`） | **`feat/benchmarks/smoke`（fast）** | 改 `Ref<int>`/`#resource`，**读数必须仍是 1/1**（被 pin 的输出，不许改断言） |
| `benchmarks/rq3/autodiff/adaptive_ode.cml:24`、`early_stop_train.cml:26`、`refusals/tuple_state_while_loop.cml:11` | 同上计数器 | **fast smoke** | 同上 |
| `benchmarks/rq3/autodiff/known_defects/{effect_dropped_with_loop,effect_in_callee_of_looped_body}.cml` | 同上 | `feat/modules/autodiff_library_reverse`（fast） | 同上 |
`src/stdlib` **0 处**、rq1/rq2 其它程序 / `examples/` / `showcase/` / `promo/` **0 处**（全仓 `*.cml` 里不在 `test/cases` 的顶层 `var` 只有这 7 个）；文档片段里也没有 `^var ` 的 cml 块。
**② `test/cases` 侧：56 文件 / 68 条声明 / 150 条计划条目（29 份计划）**
```
35 linear/toplevel_var（整计划就是"模块 var = 资源"的语义）
25 linear/captured_writes（捕获名字的写，原则 203 那一侧）
13 compile/effects_syntax    9 linear/fvm_nvm_diff（跨计划复读）  7 modules/autodiff
 7 modules/autodiff_library_reverse  7 linear/var_in_sync  6 opt/generic  5 opt/effects_kept
 5 modules/selected_protection  4 compile/inferred_resources  3 effects/masking_transition
 3 compile/function_values  3 modules/resources  2 各：opt/camel_inline、compile/module_imports、opt/defun
 1 各：compile/generics, compile/var, compile/when, compile/nullable_assign, compile/module_load,
        compile/module_root, consistency/attempt, consistency/partial_application,
        linear/recursion_and_calls, linear/loops, opt/screens, tools/grammar
```
没有计划引用的 1 个：`test/cases/compile/module_imports/mi_values.cml`。
**③ 三类候选**（逐行表 `D:\Temp\var-paths-table.md`，58 行）：**A 机械改 `let` 3 个**；**C 需模块级可变但本意能靠 `Ref`/`#resource` 活下来 14 个**（共同形状：顶层 `var` 是计数器，观察"写了几次/顺序对不对"）；**B 测"模块 `var` = 资源"这个特性本身 39 个**（其中能改成 `#resource` 的约一半；只能删的是 `err_*` 系列、`linear/toplevel_var` 里描述模块 var 语义本身的、`tools/grammar/keywords` 的 `mutable`）。
**④ 裁决 `D-1201-026`（捕获 `var`）**：**不记"已知分歧"**——原则 203 已定"闭包不能给外面的名字赋值（编译错误，诊断给三种改法：返回新值、写成循环状态或 fold、用 `Ref`）"，默认路径今天接受这种写法是**旧"按引用捕获"模型的残留**，与顶层 `var` 同一类。
 · **具名诊断 `0x000215` `CapturedValueWrittenAfterCreation`**（类 `error`、`title` 不动、消息 `a capture by value cannot be written: the closure holds the value, not a writable root`）**放前端公共路径、在选 lowering 之前**——`gir→fvm` 与 `--lowering ssa` **两条路都经过**；
 · 码名沿用 `0x000215` 的依据：旧枝那段注释原文"It comes back with the value capture port, and that port brings the producer with it"——**本格就是那个 port**；`pinned_coverage` 要挂"能触发"的正反两条，不许再变成"永不触发"（旧枝退役的理由就是 `coverage_zero`）；
 · 10 例按三改法逐个改写/删（累加⇒循环状态或 fold；真共享⇒`Ref`；讲不通⇒删并写清为什么）。
**⑤ 推进顺序（四段）**：1 代码与诊断（今天）→ 2 `benchmarks` 7 个 + A 类 3 + C 类 14 → 3 B 类 39 逐条落判 → 4 捕获 `var`（`0x000215`）；**`--changed` 新增红 0 的硬时点是 12-02 20:00**，做不到则在 12-02 08:00 交"已完成 / 剩余 / 风险"三行，B 类可整体后推，**代码与 benchmarks 不许推**。
**⑥ 分工**：本事项**一格一枝**（`lane/var-paths-top-level-var`，车道 `lane-stdlib-reds`，**唯一写者**）；`lane-arrangeable` 只做**只读交付**（真集 + 逐例改写建议 `D:\Temp\capture-rewrites\`），其旧枝 `lane/var-paths-captured-value` 冻结待清理。

## 2026-12-01T01:10+08:00 更正：`D-1201-026` 的前提不成立（捕获 `var` 的写今天已被拒）
**决策者撤回**（`D-1201-030`）：本页上一条"`D-1201-026` 裁决"作废，原文保留在上、此处更正。核对读数：
- **默认路径今天已经拒**：`SemanticDiag::ClosureAssignsCapturedName` = `0x03000213`，在 `src/compile/src/gir/captures.cpp:457` 的 `requireCapturedNameWritable` 里，emit 就在**默认**降级路上；
- **消息已给三条改法**（返回新值 / 写成循环状态或 fold / 用 `Ref`），与原则 203 一致；
- **用例锁着**：`test/plans/feat/compile/var_closure.plan.toml :: err.a_closure_assigns_a_captured_var`；
- **`0x000215` 已被占用**：`CapturedVarHandedToVarParameter`，所以"新造 `0x000215`"这一步取消。
**⇒ 不新增诊断、不新增代码**。真正的分歧只有一处：`--lowering ssa` **在语义检查之前**就用 `LoweringNotImplemented 0x0300021F`（"does not handle a captured `var` yet"）挡住，后面跟两条 `UnresolvedReference` 噪声。
**那 26 行归 `ssa`**（`D-1201-030`）：**让 `ssa` 把按值捕获的 `var` 降下来，不改用例绕开**。本事项只剩顶层 `var`（`D-1201-023`）。
## 2026-12-01T02:32:48+08:00 闭包读 `Ref` 盒的静默错：根因追到底，判"冻结后修 + 先记缺陷"

**三次落点，前两次都被实验否掉（这也是证据链的一部分）**：
1. "捕获表 `CaptureSummary` 加一维" ⇒ 撤回：`variables` 只装"持有 cell 的捕获口"，`Ref` 是**值**不是 cell（`builder.h:1596-1606`）；
2. "`handleKeyOf` 捕获口分支回 origin" ⇒ 实验否掉：加临时日志实测，读（`where=capture`）与写（`where=param`）**拿到同一个 key `Hstate.Ref_i`、`isHandle=1`** ⇒ 这个改法**落地也不会有任何行为变化**。
3. **真正的根因（成立）**：**顺序边只在同一张图内连**，而闭包体是**另一个图**。
```
src/compile/src/gir/builder_resources.cpp:899-900   valueKeys 的设计口径："They are not part of the signature …
                                                     and only the ordering of the effects on one resource reads them"
src/compile/src/gir/builder_resources.cpp:1605-1619 footprintOf(graph,id,&valueKeys) → ResourceKeys.keys → sem::commute
                                                     ⇒ 边只在本图内、用本图的 key 连
src/compile/src/gir/builder_resources.cpp:693-711   handleAccessKey → walk.valueKeys.push_back(key)（本图内）
```
⇒ 闭包体图内的 `value-key` **传不到外层图里那个闭包节点**（`valueKeys` 明确不进签名，外层节点的 footprint 只带 `ambient/captures`）。两张 key 表同名同值、**没有通道** ⇒ "闭包体的读"与"调用方的写"之间没有边 ⇒ 读被排到写之前 ⇒ `nvm/fvm/jit` 印 `1`、`prl` 印 `5`。**这是"两条签名各自对、却没有一条边把两者串起来"的形状。**

**为什么冻结前不修**：修法是"让闭包节点的 footprint 带上体内 handle key"，即**破掉"valueKeys 只在图内"这条设计口径**；一旦跨体，所有闭包/回调节点的排序面都**更保守**（更多边、更多不得重排），正撞"冻结前不许升通用版"的红线，且可能改变调度面。窄版（只渡 handle 类 key）约 10–20 行、动 1–2 个函数，但仍是开这个口子。**判：冻结后修（12-03 20:00 后）+ 先记缺陷**；论文不得把它当已修。

**另两条口径**：
- `state.cml` 那句"A reference is a handle type（3.3）"**与实现一致**（实测 `sem::isHandleType(Ref<int>) = true`、mangle `state.Ref_i`），**没有设计级缺陷**；标记来源未追到（已否定 `@resource` 标签与 `gct/builder.cpp:1748-1774` 那条路，可信来自 C++ 侧 `OtherType::isResourceHandle`，未证）。
- 架构页 `docs/design/architecture/*` 里**没有** `valueKeys`/`ResourceKeys`/`footprint` 的记载 ⇒ 没有"这机制将被替换"的证据，但也没被写成"保留"；**冻结后动它之前先补这一句定性**。
## 2026-12-01T03:40:00+08:00 `D-1201-052` ① 裁定：闭包读盒**冻结前修，窄版**（我先前的"冻结后"处置作废）

**决策者原话要点**：原则 158 已写"握着什么，类型就提到什么……握着句柄在闭包的类型里记为读……经闭包夹带句柄也逃不过足迹" ⇒ **调用一个握着 `Ref` 的闭包，就是对那个句柄的一次读，必须与之前对同一句柄的写排序**。所以"只让句柄类 key 越过闭包体"**不是放宽设计，是补上原则早已要求的那一半**；只影响握着句柄的闭包，不会让所有闭包都变保守。`valueKeys`（架构 2.3 那唯一一次效应分析）**留、不换**。
**判据**：那条用例改成正确期望 **`5\n5\n`**、四路显式 `-Backends nvm,fvm,jit,prl` 全绿、晋级无新红、**与实现同车**。
**处置反转**：上一轮"把缺陷用例移出车 + 留 patch 页"**作废**——用例留在车里、期望改成 `5\n5\n`，实现只改"句柄类 key 能否越过闭包体"这一处。我另加的硬边界：**要动 `valueKeys` 或要让非句柄 key 也越界，就是"不是窄版"，停下报我**。
**另三条裁定**：② 合并门保持 `fvm`、**晋级对声明多后端的条目一律 `--backends all`**、晋级读数写明用了哪些后端（派 tools）；③ 块头 `=>` 类型（原则 9.12 为准）**冻结后做**，`graph-editing §15.1` 由决策者改成与原则一致；④ `export_var_append` **撤回认可**，`pass-as-function-tangent-arr` 四笔先落、期望与实现同车，`ssa-branch-carry-tuple-d` 随后装。

## 2026-12-01T03:40:00+08:00 `lane/cc-coverage-table` 判重删枝（连红都不是它的）

**4 条 `benchmarks.rq3.refusal_*` 红的归属**：枝基（`94b0ad237e`，12-01 00:15:27）上这 4 条**还在**，指向 `benchmarks/rq3/autodiff/refusals/*.cml`、`expect_exit = 1`；尖上 **00:49:43** 由 `af440a2ba1` 把它们**改名并改成按值断言**（`refusal_*` → 无前缀、`expect_exit 1 → 0` + `expect_stdout_contains`），**该笔 10 个文件无一 `src`** ⇒ 让它们变红的行为变化早于枝基 ⇒ **基上本来就红，不属这枝**。晋级红表 `-102/-103/-104` 里 `benchmarks|refusal_` **零命中**。
**判重**：`benchmarks/rq3/capture` 与 `test/plans/feat/capture` 的 **tree sha 与尖逐字节相同**（`816e55631f…`、`ed857ce675…`），ast 两条 capture 行哈希也一致；尖上已有 `fc293b50b0` + `31608b70dc` 落完 ⇒ 存档 `archive/cc-coverage-table` 后删枝。
**方法再记一次**：「枝上有红」≠「枝要修」——先问**这红的名字在枝基上是什么形状**（`git cat-file -p <枝基>:<计划文件>`），再看**谁在枝的笔之后改过它**（`git log -S'<名字>'`），最后判"变红的行为变化"是否早于枝基（`git merge-base --is-ancestor`）。
## 2026-12-01T05:00:00+08:00 闭包读盒：根因是**效应测量在 capture 处放弃**；"三路绿"作废

**根因（`src/compile/src/gir/builder_resources.cpp:884-893`）**：`ResourceSignature` 的 access 解析里，`access.binding.kind == Kind::Capture` 时**直接 `return false`**（注释：捕获口的序号与 footprint 的序号不对应，"the use cannot be placed from here"）⇒ `footprintOf` 返回 `nullopt`（`:1123-1125`）⇒ `mergeKnownClosureReach` **根本没被调用** ⇒ 那次 `read()` **没有被声明成对盒子的读**，排序边不生成。
**由此**：`nvm`/`jit` 印 `5 1` 是**照图执行的正确结果**；`prl` 三次里两次 `5 5` 是**并行调度器碰巧先跑了写** ⇒ **读数不可复现**。
**裁定**：03:21 那次"nvm/jit/prl 三绿"**正式作废**，不得作为"效应面已修对"的证据；论文这一格**不写已修**。
**窄版下一步（我批的）**：`capture` 分支把 **capture port 换成它的 cell 的 key**（`captures_`/`summary.variables` 拿到 cell 节点、`handleKeyOf` 一 key 一盒子），让 access 记进 `walk.valueKeys` 而不是 `return false`；**不碰调度器、不碰 `valueKeys` 结构**；**映射拿不到必须 fail-closed**（往"可能有读、必须排序"方向），不许退回"什么都不声明"。
**判据**：该用例 **4 路 × 每路 3 次 = 12 次全部 `5\n5\n`**；同一二进制上修复前 3 次 `5\n1`、修复后 3 次 `5\n5`；`effects_syntax` 全绿；整层 `-AsMerge`；**任一路 3 次不一致即停报**。
> **时间戳更正（2026-12-01 03:38 记）**：本页 2026-12-01 有若干条记录的时间戳写成了  4:22– 5:35，**实际发生在 03:2x–03:3x**（我读错了时钟，多写了一到两个小时）。条目内容与读数不受影响；以 git log 的时间为准。

## 2026-12-01T03:46:00+08:00 `D-1201-054`：捕获口与捕获操作数的对应是**设计保证**，对不上就是 builder 没守住

**决策者原话要点**："闭包值带着的东西恰好对应它的捕获口"是**设计保证**（`docs/design-principles.cn.md` 10 节第 (4) 条：函数值只能经内核接口构造，接口保证带着的东西恰好对应捕获口）⇒ **两本台账对不上就是 builder 没守住这条对应，修 builder 让它按构造顺序记下，不是设计侧问题、不用等裁。**
**据此定的修法**：`ResourceSignature` 的 capture 分支不再 `return false`；用 `access.binding.index` 取**外层那串捕获操作数**（造闭包那个节点的捕获操作数，按构造顺序）里对应的那个，**key 取它的 `handleKeyOf`**，记进 `walk.valueKeys`。**不许**用"闭包可能碰任何盒子"的保守答案。`valueKeys` 结构与 `measured.ambient` 不动。
**判据**：四路 × 3 次 = **12 次全 `5\n5\n`**，每次写明 `-Backends nvm,fvm,jit,prl`。
**落地方式**：`b233253722` 那笔窄版**不许单独进 integration，与真修法同车**。
## 2026-12-01T04:38:00+08:00 `lane/var-paths-field-root` 判"已被取代"、存档退场

**枝**：`lane/var-paths-field-root @ d5c8b3d1d2`（1 笔，`src/compile/src/gir/builder_call.cpp` `11+/3−`，**无任何用例/计划条目**），parent `6d50e38e47` 已在尖上，**落后 419 笔**。
**它想做什么**：把 `visitLinkNode` 里"`var` 实参的格子"从 `arg.expr->type() == GCT::NodeKind::DREF`（只认裸名）换成 `placeRootOf(arg.expr)` 的**根**判据 ⇒ 让 `f(p.a)`、`xs[i]` 这类**路径**实参也造根的格子。
**为什么判"已被取代"（依据只有一条：还有没有尖上没有的成立事实）**
 1. 那 12 行在尖上**原样未动**（`builder_call.cpp:3102` 仍 DREF-only；`git log -S'materializeCell(bound)'` 只有本枝的基底 `fef3d2b8a6`）——**文字上没人做过**；
 2. **但行为已被另一套做法覆盖**：`3695ad8cc2 compile: a path handed to a `var` parameter is written back`（**早于本枝的基底**）落了"路径按值进自己的格子 + 调用后 `writeBackPath` 写回"，并有用例钉成绿——`test/cases/linear/byref/path_arg_field.cml`（`var p = {a:1,b:2}; bump(p.a)` ⇒ `2 / 2 2`）加同族 11 例（`path_arg_field_of_element`、`path_arg_nested_index`、`path_arg_index_evaluated_once`、`path_arg_distinct_roots`、`path_arg_written_many_times` …），`promotion-104` 红表里**没有**任何一条它们；
 3. **尖上的设计口径说的是反面**：`src/compile/src/gir/builder_calls.cpp:1017-1019`「The whole name is handed to the callee as a resource: the cell is shared with it… **A path is handed in as its value, in a cell of its own, and the name's cell stays here.**」⇒ 本枝改的是**设计选择**，而尖上已把选择写成相反的一句。
**处置**：本地 tag `archive/var-paths-field-root-superseded`（指向 `d5c8b3d1d2`）→ 删本地 ref（无工作树占用）。**未合任何内容。**
**若将来要复用**：`merge-tree` 干净（tree `3864e860e7`，机械代价小）；但**真正的代价在设计口径**——必须同时改 `builder_calls.cpp:1017-1019` 那句，并补一条**能区分两种做法**的用例（现有 `path_arg_field` 两种做法都绿，区分不出来）。
**通用判据（本日两次判"已被取代"共用）**：① 行为有没有被另一种做法覆盖；② 尖上的设计口径说的是哪一面；③ 有没有一条**在尖上会失败**的用例——没有就**先给用例，再谈补丁**。
**边界**：`placeCalleeCapture` 在 `src/compile/src/gir/builder_resources.cpp:342`，与本枝**不同文件、不同事项**；`lane/varpaths-m1` 的闭包读盒与它不会互撞。
## 2026-12-01T05:45:00+08:00 捕获修法归 m1 承运；诊断改号  x000223 → 0x000224
**修法**：placeCalleeCapture 里 classify 进门 if (sem::isHandleType(nodeTypeOf(at))) handleAccessKey(...)（+11/−3，两个调用点传 {} / capturedValues_[callee][position].name）。车道 lane-stdlib-reds 做出并验过：12 格 × 四后端全 5\n5\n、ffects_syntax 101/101、整层 7913/4795/1（唯一红=基线）、[provenance] binary built 04:58:58 sha256 4b98a03ce17f。
**承运人变更**：lane/varpaths-m1 由 lane-oper-shape-guard 整理（换底、压 1–2 笔、重读），其第 1 笔 4f43e1a02c 之外的整理包含另一车道提交 → 出活车道**停手、不抢、不 amend**（铁律 28）。
**诊断改号**：新尖 PassDeclarationStatesResources 占了  x000223，--write 把 TopLevelVarMutable 分到 ** x000224**，--check 341 codes 无问题。
**不建备用枝的判据（留下）**：当尖 uilder_resources.cpp 与 233253722^ **逐字相同** ⇒ 当尖不含窄修法 ⇒ 单放本修法"编得过、用例仍红"，**是假交付**。
**两条教训**：构建失败会被吞（元层已修）；**探针写错也会吞掉整轮读数**（static_cast<const void*>(shared_ptr) 编不过却报 build 成功）。

## 2026-12-01T07:3x 结项：这条也已交付，内容在尖上

`lane/varpaths-m1 @ 561aefdeda`（behind 128 / ahead 2）换底到 `ec6893f897`：7 处冲突**全部取当尖**——当尖已经写着同一件事（`src/compile/src/gct/builder.cpp` 两处：顶层 `var` 不再声明为 resource、改由 `visitTopLevel` 拒绝，表达式与 `.external = true` 与分支侧逐字等价），两个 `.cml` 当尖是**已修好的回归用例**（`5\n5\n`、四后端），三份 plan 与 `docs/diagnostics.md` 也已是新说法；第二笔 `561aefdeda` 换底后**变空被丢弃**。

换底后 `git diff --stat origin/integration..HEAD` = 2 files / 2+/2−，但 `git diff -w` 的增删行数 = **0**（两侧 `}` 与 `expect_stdout = "5\n5\n"` 逐字相同，只差行尾空白；CR 计数两侧同为 34/906）⇒ **没有内容可交**。

**处置**：`archive/lane-varpaths-m1 @ 561aefdeda` 归档，枝删、工作树移除；不跑 `-AsMerge`（无实质改动，跑了只会得到当尖的读数）。

## 2026-12-01 收口（协调者摘要）

这张卡的前提在当尖上不成立，而实测把真空白补上了，事项关。

- `f(p.a)`（`var p = {a:1,b:2}`）已被接受，打印 `2 2`（写回落在 `p.a`，`p.b` 不动）；`p.a = 9` ⇒ `9 2`；`combine(p.a, p.b)` ⇒ `This call writes back into 'p' twice.`（`VarArgumentSameRoot`）；`combine(p.a, q.a)` ⇒ `2 12`；`let p; bump(p.a)` 仍 `ImmutablePassedToVarParam`；顶层 `var p` ⇒ `TopLevelVarMutable`。
- 两处判定点已经是同一个：实参侧 `builder_call.cpp:3120 → requireWritableRoot`（`builder_with.cpp:49-71`）与赋值侧 `pathAssignmentOf`（`builder_operator_writes.cpp:337`）都问 `isWritableNameRoot`；统一它们是 `f3d50be5d8`，路径写回是 `3695ad8cc2`。"两份真相"这条不存在。
- 落的用例 `761470c306`：`test/cases/linear/byref/path_arg_field_same_root.cml` + `var_path_argument.plan.toml` 的 `field_same_root`（只加用例，`src` 未动）。读数：`[SUMMARY] total: 36, pass: 12, fail: 0, skip: 24`、`[PASS] field_same_root.fvm`；`array_alias` 9/9/0；`gate.case_ledger` / `gate.plan_inventory` PASS。
- 教训：卡是旧的——派工前先在基上跑判据，这条算一次正例。

## 2026-12-01 落地

- 批 A 进尖，tip `60a9c775eccc3c3822c4526ea87f889a930c1616`；`lane/var-paths-field-arg @ dc852e9002` 落地为 `c9cc8a04061b`。
- 批读数 `reading 25 plan(s), 1 red, 0 new`（1 红是基线）。

