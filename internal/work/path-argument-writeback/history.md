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

## 2026-11-30T18:25+08:00 协调者：两条交接发现（都不改代码，记事实）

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
