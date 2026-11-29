# 一台多写了一个词的打印机

2026-11-29，`lane-editview-commit`（代码车 `lane/printer-never-and-payload`，修复 `1f50337446`，pin 更正 `31282d5e26`；
这页本身是纯文档车 `lane/printer-never-page`，从 `origin/integration` 尖 `65e5af6f` 起）。

**一句话**：`std::cml` 给 `main` 写了一个源码没写的 `=> T`。`Context::entryResultDeclared()` 这面旗决定 driver
要不要把入口的值写出来（设计原则 9.8），打印件声明了、原程序没有 ⇒ **打印出的程序比原程序多打一行 `println`
的返回值**。这一处缺陷让 `feat/trans/cml` 的两条红在 slow 层躺了一整周，闸门一次都没看见。

## ① 缺陷：一个多写出来的 `=> T`

落点是打印机拼签名的那一句（`src/stdlib/std/cml/cml.cpp`，`CmlPrinter::printFunction`；读数取自尖 `65e5af6f`，
`L4879`–`L4885`）：

```cpp
if (type->hasExitType()) {
    // The result type is written after `=>` and nowhere else: ...
    signature += " => " + writtenTypeText(type->exitType());
}
```

**只要图有 exit type 就写箭头，不问源码写没写。** `func main() sync { … println(…) }` 的图有 exit type
（末句是一个值，类型 = 那个值），于是打印件变成 `func main() => string sync { … return println(…) }`。

修法（`1f50337446`，`+14/−1`，只改这一处）：

```cpp
const bool entryUndeclared =
    type->hasExitType() && graph->name() == "main" && context_ != nullptr &&
    !context_->entryResultDeclared();
if (type->hasExitType() && !entryUndeclared) { signature += " => " + writtenTypeText(type->exitType()); }
```

**判据不是从图里推出来的，是问前端。** 旗在 `Context::entryResultDeclared()`（`src/kernel/include/camel/core/context/context.h:536-542`，原文
"Whether the entry function declares its return type. The value of `main` is a function's value either way; the
declaration decides only whether the driver may write it out"），由 CLI 在解析源码时置位。

**两个后端读同一面旗**：`src/stdlib/std/cpp/program_emitter.cpp:508-509` 是

```cpp
const Type *type    = entry.main->view().funcType()->exitType();
const bool declared = context_->entryResultDeclared();
```

⇒ 这不是打印机自己发明的判据，是 §9.8 落地时就在 C++ 后端立好的那一条。**打印机的职责是照抄声明，不是替源码声明。**
若改用"从图反推"（见 `2026-11-29-cml-return-type-three-shapes.cn.md` §④ 提的两条规则）：能省箭头的情形与"源码没声明"
**不是同一个集合**，而且 §9.8 说的"声明"是**源事实**，图里根本没有 —— 只能问前端。

**为什么它能潜伏**：规范化 `std::jgir` 文档两边**完全一样**（见文末判据一），所以按图比对的往返检查一直绿；
只有"把程序跑起来比 stdout"才看得见。这也是为什么这条红只能出现在 `print_and_recompile` 与
`print_then_run_agrees_with_the_origin` 这两条按行为读的条目里。

## ② §9.8 让它显形

`src/kernel/include/camel/core/context/context.h:523-526` 原文：

> Every scheduling pass reports the value the entry graph returned here. That value is `main`'s own and gives no
> exit code (design principles 9.8); the one exception is an unhandled error value, which ends the program non-zero.

在 §9.8 之前，"打印件声明了 `main` 的值"**没有可观测后果**：driver 不写它，那一行被静默丢掉，所以这两条红是绿的。
§9.8 说"声明过的值由 driver 写出来"之后，打印件里多出来的那个声明立刻变成**多出来的一行**。

**多出来的那行永远是 `println` 的返回值**，因为 `println` 声明返回第一个实参的类型：

```
src/stdlib/prelude.cml:857   export func println::<T>(x: T, ...rest) => T panic
```

逐例点名（`ROUNDTRIP` 那七条里差掉的五条，全部同一形状）：

| 用例 | `main` 的末句 | 多出来的那一行 |
| --- | --- | --- |
| `trans/cml/linear.cml` | `println(name, px, first, ok, text)` | `two`（= `name`） |
| `consistency/values/float_special.cml` | `println<'{:+}'>(negativeNaN)` | `nan` |
| `compile/escapes/raw_roundtrip.cml` | `println(len(mixed))` | `6` |
| `parse/rulings/power.cml` | 末句 `println` 的值 | `0.5` |
| `trans/cpp/exec/print_formats.cml` | 末句 `println` 的值 | `0.5` |
| `linear/runtime/var_read_before_write.cml` | 末句 `println` 的值 | `0` |

**顺带**：同一裁定下还有另一处旧读数 —— `print_then_run_agrees_with_the_origin` 把
`case=linear/runtime/order_edges_regions rc=56` 钉在 `expect_stdout_contains` 里。那个程序的 `main` 返回 56，
56 曾经是进程退出码；§9.8 之后 `main` 的值不给退出码（上引原文），实际 `rc=0`。这一行由 `31282d5e26` 更正，
**与打印器无关**，是同一裁定扫到的第二处旧字。

## ③ 两条 slow 层红能红一整周

`test/plans/feat/trans/cml.plan.toml` 的两条条目都是 `tier = "slow"` ⇒ **fast 层闸门永远看不到它们**。而
`print_and_recompile` 的语料是 17 条程序，它在**第一条 `linear.cml`** 上就断言失败：

```
AssertionError: ('linear.cml', 'the printed program does not run like the original',
  ('bonus = 24\ntwo 23 23 true 24 points\n', 0),
  ('bonus = 24\ntwo 23 23 true 24 points\ntwo\n', 0))
```

⇒ **后面 16 条往返一条都没被量过**：不是"它们也红"，是**它们没跑**。第一条不绿，语料余下的部分等于不存在。

读数（`-Jobs 1`，整份计划；两份分别是"集成形 4 条"与我这条枝上的"5 条"）：

```
改前（集成形，@ 444ad2d849）   [FAIL] print_and_recompile 574.22 ms  [FAIL] print_then_run…  1.31 s
                              [SUMMARY] total: 4, pass: 2, fail: 2
改前（这枝 5 条，@ 0f3993a218）[FAIL] print_and_recompile 574.89 ms  [FAIL] print_then_run…  1.32 s
                              [SUMMARY] total: 5, pass: 3, fail: 2

改后（这枝 5 条，@ 31282d5e26）
  [PASS] print_and_recompile                              7.48 s     ← 整份语料走完
  [PASS] print_then_run_agrees_with_the_origin          976.32 ms
  [SUMMARY] total: 5, pass: 5, fail: 0        （集成形 4 条时是 4 / 4 / 0）
```

往返工具自己那一行：

```
改前  ROUNDTRIP cases=7 identical=2 differs=5
改后  ROUNDTRIP cases=7 identical=7 differs=0
```

**不是负载假象**（`meta.json`，改前那次）：

```
print_and_recompile                  cpu 430 ms  / wall 484.4 ms  = 0.89
print_then_run_agrees_with_the_origin cpu 940 ms / wall 1162.6 ms = 0.81
```

两个比值都接近 1：这两条是**确定性**红，与主机负载无关，重跑一百次也一样。

## ④ 针与散文一起过时

`test/plans/probe/cml_printable.plan.toml` 有三条针把打印器的**旧行为**钉成事实（`L13`、`L24`、`L35`）：

```
expect_stdout_contains = ["func picked(c: bool) => int sync", "func main() => int sync"]
expect_stdout_contains = ["func picked_sync(c: bool) => int sync", "func main() => int sync"]
expect_stdout_contains = ["func through_arm() => int", "func main() => int sync"]
```

三个用例的源里 `main` 都是 `func main() sync`（无返回声明），所以改后打印的是 `func main() sync`；
每行前半段那三个函数**本来就声明了** `=> int`，一字不用动。

**另有五处散文也在断言旧行为**（`L4` 的 plan `desc` 两句、`L8`/`L19`/`L30` 三条 entry `desc` 各一句
"prints `main` with a result type"）⇒ A 方案 8 行（3 条针 + 5 句散文）。散文这一半不是装饰：**当年正是它把
bug 记成了"今天的形状"**，后来的人照它读，就照着旧地图走。

这次的数据面教训（该记在车道账上）：我交付时量了 `feat/trans/cml`、`ROUNDTRIP`、`cml_sweep`、`source_spelling`
四份，**唯独没跑钉住那句话的 `probe/cml_printable`** ⇒ **读数面没覆盖断言面**。今晚同一形状已经栽了三辆车：
**改了行为、没跑到钉住那行为的针**。

## ⑤ 今晚的账："修了行为，没修描述行为的字"

**今晚第三次**：

1. `internal/archive/pending-work-status.cn.md` 那张状态表里的一条过期行（`pending-work.cn.md` 的 36 个小节的逐节状态）；
2. `registry` 那套"诊断例子表 ≠ 可复现最小例"；
3. 这页 ④ —— `probe/cml_printable` 的三针 + 五句散文，钉的是刚被改掉的行为。

**共同形状**：修的是行为，没修"描述行为的字"。**共同后果**：不是再红一次，而是**后来的人按旧地图走** ——
今晚三次"某条红为什么没人看见"的问题，落到的答案是同一个：**它在 slow 层，或者它被一句过时的散文挡住了。**

## 两条可引判据

**判据一：规范化 jgir 不变。** 打印件与原程序 `std::jgir canonical=true` 的文档逐字节相同（`CANON same=True`，
三个用例各测一次）⇒ **往返的同构判据没被这笔动到**；缺陷只在"跑起来"的那一层可见。

**判据二：反证。** 把门控打回 `const bool entryUndeclared = false;`（行为回到改前），读数立刻回到红：

```
[SUMMARY] total: 5, pass: 3, fail: 2
AssertionError: ('linear.cml', 'the printed program does not run like the original',
  ('bonus = 24\ntwo 23 23 true 24 points\n', 0), ('bonus = 24\ntwo 23 23 true 24 points\ntwo\n', 0))
ROUNDTRIP cases=7 identical=2 differs=5
```

**改它、行为跟着变；改回去、行为跟着回。** 这条比"读代码读出来的结论"硬。

## 怎么重跑（省一轮）

```powershell
# 整份计划（slow 层两条会真跑）
pwsh -NoProfile -File <worktree>\internal\tools\camel-remote.ps1 -Path <worktree> `
  -Plan 'test/plans/feat/trans/cml.plan.toml' -Jobs 1 -QueueOnTreeLock -NoGpuWatch -SlotWaitSeconds 3600
# 期望：total: 5, pass: 5, fail: 0（集成形 4 条时 4 / 4 / 0）

# 往返工具自己那一行：它由 `print_then_run_agrees_with_the_origin` 那一条跑，PASS 时 stdout 不回显，
# 所以要看原文就 `-FetchFile` 一次（或写一个只跑 test/tools/roundtrip-compare.mjs 的探针）：
#     期望：ROUNDTRIP cases=7 identical=7 differs=0

# 索引页与目录一致
node scripts/reports-index.mjs --check
# 全树链接（页里的人名、路径都算）
node scripts/check-doc-links.mjs --all
```

## 相关页（同一族，别重复劳动）

- `2026-11-29-cml-prints-a-statement-as-the-functions-value.cn.md` —— **同一现象**，当时（`lane/editview-block`）的结论是
  "这是语义问题，不是打印器，要由决策者定"。今晚的修法说明：**不需要改语义**，改的是打印机替源码声明的那一个词。
  那页的读数（`linear.cml` 的打印原文、四个尖的非单调摆动）仍然有效，结论这一半被这页取代。
- `2026-11-29-cml-return-type-three-shapes.cn.md` §④ —— 已经做过同一个实验（删掉打印头里的 `=> T`，`std::jgir` 逐字节相同），
  并写下"能省 ≠ 能转绿"的界：那时越不过 `checkSignatureType`。今晚走的是另一条判据（问前端要"声明"这个源事实），
  越过去了，读数就是 ③ 的那两个数。
- `2026-11-29-cml-var-lambda.cn.md` —— 同一处症状的另一例（`func main() => (x: int) => int sync`），那页把它记在
  "printer 的签名推断"名下；本页的 `entryUndeclared` 门控正好覆盖 `main` 这一半。