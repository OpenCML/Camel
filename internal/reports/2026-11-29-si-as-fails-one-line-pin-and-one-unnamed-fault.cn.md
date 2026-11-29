# `si_as_fails` 四条：一行错位的钉，与一条没有名字的故障

> **规格页，不是实现页。** 这一页只写"要改成什么样"：没有改 `src/`、没有改
> `src/kernel/diagnostics/registry.tsv`、没有改任何 plan；工作树 `git status --porcelain -uall` 为空。
>
> 派工的五节都在（§1 现状读数、§2 该在哪报、§3 诊断长什么样、§4 代价与风险、§5 不实现）。
> 但这一页要先交一处**读数更正**：四条红的**成因**不是"缺一条具名诊断"，而是 plan 钉的位置比真位置
> 少一行；具名诊断那条缺位是真的，可四条里没有一条 needle 在问它——只补它，四条仍然是红的。

## 0. 两句话

| 问题 | 实测原文 | 结论 |
| --- | --- | --- |
| 四条为什么红 | `[INFO] output does not contain 'as_fails.cml:8:15'`；同一行下面就是 `[stderr] …/as_fails.cml:9:15: [Error]: An error has occurred: conversion to 'f32[4]' failed: the array has shape [6]. …` | **钉少了一行**：`8:15` 应为 `9:15`。句子在，位置在，`[Error]` 也在 |
| 为什么"缺一条具名诊断" | 那句子走的是 `runtime.RuntimeError`，模板 `An error has occurred: {0}.`，help 是 `The runtime has no diagnostic of its own for this fault: …` | 确有一条具名诊断缺位；但它是**另一件事**，四条红不是它造成的 |

两处都不是"没有实现"，差别在**谁该动**：前者是 `test/plans/` 里四个字符，后者是
`src/` + registry + 生成物。本车道两边都不动。

## 1. 现状读数

### 1.1 两次 run 的原文

尖端 `7f6c8afd21`（`[provenance] tip 7f6c8afd21cc29fa99ed4e24e5854474e9db78cf | binary built
2026-11-29T08:25:09+08:00 | tree /home/zjwei/camel-work/each-ports-tree | tier fast | jobs 8`）。
单跑本 plan 文件（run `20261129_102442_65120_in2r`）：

```
[FAIL] si_as_fails                                           95.23 ms
    [INFO] full output: test/results/log/20261129_102442_65120_in2r/fail/modules.tensor.shape_inference/si_as_fails/ (stdout.txt, stderr.txt, output.txt, meta.json)
    [INFO] output does not contain 'as_fails.cml:8:15'
    [stdout] ran
    [stderr] (as_fails)/home/zjwei/camel-work/each-ports-tree/test/cases/modules/tensor/shape_inference/as_fails.cml:9:15: [Error]: An error has occurred: conversion to 'f32[4]' failed: the array has shape [6]. The runtime has no diagnostic of its own f...
```

`si_as_fails_fvm` / `si_as_fails_jit` / `si_as_fails_prl` 三条逐字相同（同一条 stderr、同一条
`[INFO]`），只有耗时不同。整个 plan 文件：

```
[SUMMARY] total: 26, pass: 22, fail: 4
```

同一天把整个 `test/plans/feat/modules/tensor` 目录跑一遍（run `20261129_102514_73240_wxwf`）：

```
[SUMMARY] total: 188, pass: 182, fail: 6
```

六条红是这四条加 `slice_runtime`、`npy_generic_wrapper_mismatch`——都在别的机制上，与本族无关。

### 1.2 与 plan `:280` 要的三段对照

`test/plans/feat/modules/tensor/shape_inference.plan.toml:274-282`（fvm/jit/prl 三条在
`:285`/`:296`/`:307`，只差 `args` 里的 pass 名）：

```toml
name = "si_as_fails"
kind = "behavior"
case = "../../../../cases/modules/tensor/shape_inference/as_fails.cml"
args = ["${case}"]
expect_exit = 1
expect_output_contains = ["ran", "conversion to 'f32[4]' failed: the array has shape [6]", "as_fails.cml:8:15"]
```

| 段 | 实测 | 判定 |
| --- | --- | --- |
| `"ran"` | `[stdout] ran` | 在 |
| `"conversion to 'f32[4]' failed: the array has shape [6]"` | stderr 里有，逐字相同 | 在 |
| `"as_fails.cml:8:15"` | 输出是 `as_fails.cml:9:15` | **不在：行号差一** |

所以：**程序没有跑过转换，它停在转换处**。stdout 只有 `ran`，第二行
`println(h(concat<0>(t, t) as f32[4]))` 一次也没执行；`expect_exit = 1` 也满足。转换跑了、失败了、
按 plan 的说法报出了类型与形状、还带了位置——唯独位置的行号是 9 不是 8。

### 1.3 这条错位是怎么来的（git 三段）

| commit | 日期 | 做了什么 |
| --- | --- | --- |
| `97df7f2d33` `fix(taskflow): report a failed checked conversion at the conversion` | 2026-10-07 | 这个 case 与这四条一起建立；当时钉的是 **`as_fails.cml:9:15`**（case 里 `as` 在 L9，正确） |
| `acba31dac3` `The pins follow the lines the sweep left, …` | 2026-10-26 | 按"case 上方少了行、钉跟着移"的机械规则改成 **`8:15`**；**当时是对的**——那个版本 case 里 `as` 在 L8 |
| `eb20efab7b` `notation: the corpus writes a return type after `=>` …` | 2026-11-23 | 在 `import` 后插了一个**空行**（`func h` 前），把 `as` 从 L8 顶到 L9；这一条 plan 没被重扫 |

`eb20efab7b` 之后 plan 被 `e8f23d0f9c`（"the module plans pin the diagnostic positions the run
reports"）动过，但没碰这四行。今天 case 是 10 行：

```
L1: import { concat, reshape, sum, load_npy } from tensor
L2:
L3: func h(a: f32[4]) => float {
L4:     return float(sum(a))
L5: }
L6: func main() sync {
L7:     println('ran')
L8:     let t = reshape<[-1]>(load_npy::<f32>('test/cases/modules/tensor/shape_types/x3.npy'))
L9:     println(h(concat<0>(t, t) as f32[4]))
L10: }
```

列也是对的：L9 第 15 列是 `concat`，即整个 `as` 表达式的起点；L8 第 15 列是 `reshape` 里的一个 `s`，
没有任何东西从那里报。所以错的是**行**，不是列，也不是机制。

### 1.4 那"没有名字"具体长什么样

stderr 的整句是（**runner 的显示在 `for f...` 处截断**，`…fault: every fault falls back to this
code, so the message is all there is.` 的后半句是照 registry 的 help 列补全的，不是 runner 印出来的原文）：

```
<case>:9:15: [Error]: An error has occurred: conversion to 'f32[4]' failed: the array has shape [6]. The runtime has no diagnostic of its own for this fault: every fault falls back to this code, so the message is all there is.
```

前半段来自 `registry.tsv` 的 `runtime / RuntimeError / 0x000000`：

```
runtime	RuntimeError	0x000000	error	An error has occurred: {0}.	The runtime has no diagnostic of its own for this fault: every fault falls back to this code, so the message is all there is.	none: runtime: the catch-all fault; which code it should have is not known here
```

`The runtime has no diagnostic of its own for this fault` 这一句就是**这条缺位的自述**：故障没有名字，
所以套了 catch-all 的壳，help 也只能说"我也不知道这是什么故障"。这一句是真的缺口，值得一条具名诊断；
但它与四条红是两回事——把名字补上，`8:15` 这个 needle 仍然不匹配。

## 2. 该在哪报

### 2.1 触发链（从程序的 `as` 到故障）

| 环节 | 位置 | 事实 |
| --- | --- | --- |
| 程序里的 `as` | `as_fails.cml:9` | `concat<0>(t, t) as f32[4]`，值形状 `[6]`，目标声明 `[4]` |
| 转换作为 kernel 跑 | `src/stdlib/std/builtin/operators/cast.cpp:314` `__cast_value__` | `:336`：`return target->castSlotFrom(norm.slot(0), source);`，注释在 `:307-313` 说明 `as` 就是"它是程序写的值检查" |
| 判定失败 | `src/kernel/core/type/composite/array.cpp:573` `ArrayType::castSlotFrom` | 形状不符的分支 `:618-627`；`f32[4] ← f32[6]` 走 `:625` 的 `refuse("the array has shape " + actual)`（rank 1 与 `extents_` 长度 1 相符，只是 `extent(0) = 6 ≠ 4`） |
| 拼句子并抛出 | `array.cpp:600-604` 的 `refuse` lambda | `throwRuntimeFault(RuntimeDiag::RuntimeError, "conversion to '" + toString() + "' failed: " + what)` |

另有一条平行的入口，落在同一个 `castSlotFrom` 上：节点形态的 CAST 由
`src/stdlib/std/exec/shaped_operators.cpp:50` 的 `runConversion` 执行（`:58`
`tgtType->castSlotFrom(value, srcType)`，`:139` 是它的调用点）。operator 形态走
`__cast_value__`（`cast.cpp:336`），节点形态走 `runConversion`，两条都到类型的 `castSlotFrom`——
**所以落点不在"哪条调度路径"，而在类型层与拼句处**。

### 2.2 同一句话的另外两处（**落点是三处，不是一处**）

`grep "conversion to '"` 在 `src/` 下命中的**拼装处**共三处，全都抛 `RuntimeDiag::RuntimeError`：

1. `src/kernel/core/type/composite/array.cpp:600-604`——数组自己的检查（`the value is null` /
   `the array has element type …` / `the array has shape …`），**今天这条走的就是它**；
2. `src/kernel/core/type/base.cpp:346-348`——`Type::castSlotFrom` 里 `T[..] → T` 读元素那一支
   （`the array has shape …`）。派工点的就是这一行；它不是本 case 的现场，但是同一句话的另一个产地；
3. `src/stdlib/std/cpp/include/camel/standalone/array.h:551-561`——程序翻译成 standalone C++ 之后
   同一个检查的镜像：`fault(site, {std::string("conversion to '") + typeText + "' failed: the array has shape " + actual})`。

另有两处引用同一句原文但不拼它：`src/kernel/core/type/array_type_selftest.cpp:297/309/318/333/505`
（selftest 用 `find("conversion to '…'")` 断言它），`src/stdlib/onnx/exporter.cpp:1007`（注释，引它）。
还有一处是**静态**拒绝、不是这条：`src/kernel/include/camel/core/array_convert.h:49`
（`the language has no array conversion to '…'`）。

**所以"落点"要给到名字的话是**：`Type::castSlotFrom` 的两处运行时体（`ArrayType::castSlotFrom`
与 base 的 `Type::castSlotFrom`）＋ standalone 镜像 `array.h` 的 `fault(site, …)`；具名诊断必须三处一起换，
否则一句话有两种拼法。

### 2.3 `9:15` 这个位置是从哪带出来的（**已经是自动的**）

位置不是调用点传进来的，`castSlotFrom` 的签名里没有位置参数（`base.h:293`
`virtual slot_t castSlotFrom(slot_t value, Type *sourceType) const;`）。链条：

```
throwRuntimeFault(diag, args…)                 src/kernel/include/camel/core/error/runtime.h:283
  → RuntimeFault::make(diag, args…)            （runtime.h:134-183，`make` 在 :143，带 ExecutionSiteHint）
  → reportRuntimeFault(ctx, fault, site)       runtime.h:228
  → RuntimeErrorReporter::report / describe    runtime.h:204 / :207
  → RuntimeLocationResolver::resolve(site)     runtime.h:190
```

`ExecutionSite`（`runtime.h:39-68`）记的是跑着的那一帧：kind（Node/BytecodePc/…）、`runtimeGraph`、
`pc`、`cachedOrigin`。源代码域由它解出，所以 `file:line:col` 是**报告侧统一加的**，故障本身不带位置。
实测的 `9:15` = CAST 节点 origin = 整个 `as` 表达式起点（列 15 的 `concat`），1-based；
`named_dims.plan.toml:79` 钉的 `unknown_extent_mismatch.cml:10:17`（第 10 行第 17 列是实参 `t`）是同一套规则。

**结论**：③ 里"`8:15` 的定位怎么带出来"的答案是"不用带，已经在带"；要动的只有 plan 那一行的数字。

## 3. 诊断长什么样

### 3.1 候选 registry 行（**候选、需决策者定名**）

`src/kernel/diagnostics/registry.tsv` 是 7 列 `scope, Name, code, severity, message, help, action`；
号列**留空**即可，`--write` 按"该 section 该 severity 的最后一个号之后第一个空位"发号
（`scripts/diagnostics-catalog.mjs:49-53`；`test/cases/diagnostics/registry_proof.mjs:10-12` 把这条
机制钉成证明："one appended line takes the next free number at the end of its section, and `--write`
changes exactly four files"）。**命名与文案都是候选**，本页不替决策者定：

```
runtime<TAB>ConversionFailed<TAB><TAB>error<TAB>conversion to '{0}' failed: {1}<TAB>The conversion names the type the program wrote and the shape the value has: change the target type, or the value, so that the shapes agree.<TAB>edit
```

要点：

- **消息模板必须逐字保留小写的 `conversion to '{0}' failed: {1}`**，因为树里已经钉着这句话的字面：
  `test/plans` 下 **13 个 plan 文件、28 处**（`onnx` 6、`named_dims` 5、`shape_inference` 4、
  `fault_preservation` 3、`cpp` 2，`array_alias`/`array_shape`/`entering`/`faults`/`faults_optimized`/
  `generic`/`shape_types`/`type_array` 各 1），外加 `array_type_selftest.cpp` 的 5 处 `find`。
- 改动后这 28 处**仍然会绿**：它们钉的是句子的子串（`expect_output_contains` / `expect_stderr_contains`），
  新模板把同一句原样印出来，只是不再套 `An error has occurred: ` 的壳。壳消失、help 换成上面那句，
  是**收益**（不再说"我也不知道这是什么故障"）。
- `action` 列要写 `edit`，就要求 help 说出"改什么"（`registry_proof.mjs:13-15` 的规则：
  "a declaration that … promises an edit without the help that tells the reader what it does" 是失败）。
- 候选文案的**两种取向**，代价不同，也是决策者的：
  - **A（保字面）**：模板以 `conversion` 小写开头——28 处 pin 一处不动；代价是目录里唯一一条不以大写
    开头的 message。
  - **B（顺目录）**：`Conversion to '{0}' failed: {1}`——顺了目录的写法；代价是 13 个 plan 文件、
    28 处 pin 与 5 处 selftest 的 `find` 同时改，且都在 `test/`+`src/` 里，超出本车道。

### 3.2 `--write` 会碰哪些文件（实现面，不是本页做的）

| 文件 | 由谁生成 |
| --- | --- |
| `src/kernel/diagnostics/registry.tsv` | `--write` 把号写回那一行（发布后不再移动） |
| `src/kernel/include/camel/core/error/diagnostics/messages/runtime.h` | 同上（`enum class RuntimeDiag`） |
| `src/kernel/core/error/diagnostics/messages/runtime.cpp` | 同上（消息表） |
| `docs/diagnostics.md` | 同上（参考页） |
| `src/kernel/diagnostics/examples.tsv` | `--pin-examples` 填新诊断的示例 |

`--check` 在三处跑，所以手改号到不了树里：`npm run build` 两次（`scripts/common.js` 配置前、`CMakeLists.txt`
把它做成 `libcamel_objects` 的依赖）与 `compile.diag_catalog` 计划（还跑 `registry_proof.mjs` 的失败路径）。

### 3.3 覆盖门（这条决定了"要动 plan"）

`--coverage-check` 要求**每个已声明的号都被测试提到**（按整词读名字 `ConversionFailed` 或
`0x……`；`diagnostics-catalog.mjs:976-991`）。现成的写法是
`expect_diagnostic_name = "RuntimeDiag::…"`（例：`camel_pass_commit_checks.plan.toml:41`、
`examples.plan.toml:225`）。所以一个新码至少要在一条测试里被点名；最自然的落点是 `si_as_fails` 那四条之一
加一行 `expect_diagnostic_name = "RuntimeDiag::ConversionFailed"`——**又是 `test/plans/` 的改动**。
另有 `--no-producer-check`（注册的号必须被代码构造，三处落点用上即满足）、
`--text-coverage-check`（section 里"有 case 读其句子"的号不许低于底线）。

## 4. 代价与风险

### 4.1 两条路，两条代价

| 路 | 改动 | 结果 |
| --- | --- | --- |
| 甲：只让四条绿 | `shape_inference.plan.toml` 四个 needle `8:15` → `9:15`（四处各一个字符） | 四条全绿，`src/` 一行不动 |
| 乙：补具名诊断 | 1 行 registry + `--write`（registry 号 / 头 / 表 / 参考页）+ `--pin-examples` + 三处调用点换号 + `isIsolatableFault` 一行判断 + 一条测试点名 | 四条**仍然红**（甲不做的话），但输出里不再有"这条故障没有名字" |

**甲不是"放宽断言"**：它把钉改成程序真正报出的位置（`9:15` 是正确位置，`8:15` 是空行造成的错位）；
且本车道今晚不许改 plan，所以只写在这里。

### 4.2 会不会影响现有的红

- 我实测的口径只有两个：**单 plan 文件 26/22/4**，**`feat/modules/tensor` 目录 188/182/6**。
  本族在任何口径里都是这 4 条，且都只错一个 needle；乙路不改变它们的红绿（模板保字面的话）。
- 派工里"现有 55 条红"这个口径我这边无法复现（我没有那次 run 的记录，也不冒充读数）；能说的是：
  本族的 4 条在里面，目录里另两条 `slice_runtime`、`npy_generic_wrapper_mismatch` 与本诊断无关。
- 乙路真正会碰到的**绿**是钉同一句话的那些：`test/plans` 13 文件 28 处 + `array_type_selftest.cpp`
  5 处 `find`。保字面（A）则零风险；改字面（B）则 28+5 处同时改。

### 4.3 三个语义风险（乙路）

1. **故障隔离的语义会被悄悄改掉**。`isIsolatableFault`（`src/kernel/core/error/runtime.cpp:252-283`）
   是一张白名单，`RuntimeDiag::RuntimeError` 在其中；`attempt` / `?` 边界今天能把转换故障变成 error value。
   新码若不加进 `switch`，它就不再可隔离——这是**静默的语义变更**。我按字符串粗筛
   （`attempt(` 且含 `as f32[`／`conversion`）得到 4 个 case，逐个看过：`convert_fits.cml` 包的是
   数值转换的 `ConversionOutOfRange`，`number_text.cml` 包的是 `to_int`，
   `probe_avg_reverse.cml` / `probe_max_reverse.cml` 包的是 transform 的故障——**没有一条把数组转换
   放在隔离边界里**，也就是说这条语义今天没有 case 钉着；而那两个 probe 恰好说明 `RuntimeError` 的
   可隔离性对 transform 故障是承重的，所以 `switch` 只能"加一行"，不能动别人。转换故障该不该可隔离
   要决策（源码里已有 `DESIGN-QUESTION(attempt-fault-set)` 标记）。
2. **壳消失会动到按壳写的断言**。`An error has occurred: ` 这个前缀在 `test/` 里被提到两处：
   `collections.plan.toml:742`（`expect_output_contains = ["An error has occurred:", …]`，那是 Map/Set
   的另一个故障，不受影响）与 `entering.plan.toml:457`（`expect_output_not_contains`，也不受影响）。
   扫下来两处都安全，但要知道这是**唯一**的壳面。
3. **`--check` 在 build 里**：registry 与四个生成文件必须同一 commit；漏一个，本地 build 就红，
   与运行期行为无关。

## 5. 不实现、不改 `src/`

这一页到此为止：

- **没有**改 `src/`（含三处拼句、`isIsolatableFault`、standalone 镜像）；
- **没有**改 `src/kernel/diagnostics/registry.tsv`、`docs/diagnostics.md`、`examples.tsv`；
- **没有**改任何 `test/plans/`（含那四个 `8:15`）与任何 case；
- 工作树 `git status --porcelain -uall` 为空，本页是 `internal/reports/` 里的唯一新增。

交回决策者的两件事：

1. 四条红要不要用**甲**（一个字符 × 4）修——那是 `test/plans/` 的改动，本车道不做；
2. **乙**要不要做、叫什么名字、走 A 还是 B 文案、转换故障**该不该可隔离**——这四件定了，才有实现。

## 6. 后记（本页之后发生的事，2026-11-29 10:32）

上面 §1–§5 的读数是 `c125d7695c` 那一刻的；本节只追加，不改上文。

- **甲落地**：`1d6d619fda` `tests: the four si_as_fails pins point at the line the run reports`——
  四个 `as_fails.cml:8:15` → `9:15`，`git show --stat` 为 1 文件 4 行，`8:15` 改前 4 处、改后 0 处。
  实跑：单 plan `[SUMMARY] total: 26, pass: 26, fail: 0`（run `20261129_103239_60784_p7j2`，改前
  `26/22/4`）；`feat/modules/tensor` 目录 `[SUMMARY] total: 188, pass: 186, fail: 2`
  （run `20261129_103253_59812_rizx`，改前 `188/182/6`）。四条 `si_as_fails*` 全绿。
- **本页 §1.1 与 §4.2 对剩下两条红的归类要更正**：它们不是"别的机制"这种含糊说法，而是
  **已修未合**——`69e7f02483`（`test: five more expected positions refreshed, the same reading each`，
  2026-11-29 10:15）已把 `bounds.plan.toml:84` 钉成 `"slice_runtime.cml:7:"`、把
  `dtype.plan.toml:334` 钉成 `"npy_generic_wrapper_mismatch.cml:9:20"`，与今天的实报逐字相符
  （`:7:19` / `:9:20`）；`git merge-base --is-ancestor 69e7f02483 origin/integration` 退出 1，
  只在 `lane/effect-facts-cut-2` 上。⇒ 两条会随那条车道合进来自己变绿，**不开票、不碰**。
- **一条与本页无关的门红**已回报并在台账：`check-doc-links --citations` 在
  `benchmarks/rq1/mandelbrot/README.cn.md:22/23` 报两条"names a line; cite `…#Symbol`"，
  改前就红（不带 `--citations` 的本地跑是 exit 0），归元层文档引用、决策者。
- 乙（具名诊断）仍原样未动：`registry.tsv`、`messages/*`、`--pin-examples`、`src/` 一行未改。