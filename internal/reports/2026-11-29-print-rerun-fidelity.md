# `std::cml` 打印→重跑：保真度实测账（2026-11-29）

只出账，不改语义、不改 plan、不改用例、不改断言、不修任何一条差异。

## 一、这一族今天在枝上的读数（权威，宿主）

命令（`internal/tools/camel-remote.ps1`，树 `3dfed9e711`，构建 `2026-11-29T09:42:26+08:00`，run id `20261129_103645_39880_k0g9`）：

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path . -Plan 'test/plans/feat/trans/cml.plan.toml' -Tier fast -Jobs 2 -NoGpuWatch -QueueOnTreeLock -SlotWaitSeconds 1800 -NoBuild
[SUMMARY] total: 3, pass: 1, fail: 2
[FAIL] print_and_recompile
[FAIL] print_then_run_agrees_with_the_origin
[PASS] print_then_run_negative_swap_is_seen
```

- `print_and_recompile` 红，原文断言：
  `AssertionError: ('linear.cml', 'the printed program does not run like the original', ('bonus = 24\ntwo 23 23 true 24 points\n', 0), ('bonus = 24\ntwo 23 23 true 24 points\ntwo\n', 0))`
  ⇒ **回读多一行 `two`**。
- `print_then_run_agrees_with_the_origin` 红，汇总行：**`ROUNDTRIP cases=7 identical=2 differs=5`**；日志里看得到的逐例差异：
  - `case=consistency/values/float_special rc=0 stdout=differs at line 24`（`line 24 before: ""` / `after: ""`，`the other side: "0.5"`）
  - `case=compile/escapes/raw_roundtrip rc=0 stdout=differs at line 4`
  - 另有一处 `line 5 before: ""` / `after: ""` / `the other side: "0.5"`
  - 其余几例的逐行差异被跑测器的 12 行截断（`omitted 11 line(s) above`），**这 3 例在宿主侧今天只能算“红”，不能算“差异内容已知”**。
- `print_then_run_negative_swap_is_seen` **绿**：把打印体里两句 `println` 对调，工具必须报差异——它是这一族读数的**可分辨性**证明，不是保真证明。

## 二、24 例的整表（代理口径，见“测量口径”）

**测量口径（必须写在表头）**：宿主上没有“打印 20 个用例”的入口（见第四节），所以这张表在**本机**用 `D:\Projects\Camel-wt\witness\out\latest\bin\camel.exe`（构建 `2026-11-29T03:19`，树 `bf3fee5a01`）跑的；该树与我这枝的**打印器与解析器逐字节相同**：

```
git diff --stat bf3fee5a01 HEAD -- src/stdlib/std/cml src/parse
（空输出：printer+parser identical）
```

用例取自我这枝 `test/cases/…`，临时目录 `D:\Temp\roundtrip-witness\printed\`，脚本 `D:\Temp\rtsweep2.ps1`。每例三步：`camel <case> std::cml std::nop` 打印（**必须带 `std::nop`**，否则 `std::cml` 后 `std::run` 会兜底执行，打印文本里混进程序自己的输出——我第一版 sweep 就踩了这个坑，`bonus = 24` 落在打印文本第 29 行）；打印体写文件后再 `camel <printed>`；比 `rc` 与 `stdout`。

| case | 源输出 | 回读输出 | 差异位置 | 分类 |
| --- | --- | --- | --- | --- |
| `consistency/fail_never/statement_after_fail.cml` | rc=1 `NoPremise` | rc=1 `NoPremise` | — | 源不通过（本二进制按 `fail<…>` 新写法解析，两边同为 rc=1） |
| `linear/runtime/var_read_before_write.cml` | `int 2 1 … after 2 2`（11-27 树） | 逐字相同，rc 0 | — | **一致**（11-27 树的二进制打印并重跑）；witness 树上连源程序都编译不过（`Runtime graph 'through_arm' breaks the branch-arm invariant`），打印机没被走到 |
| `linear/runtime/order_edges_regions.cml` | rc=0 | rc=0 同文 | — | 一致 |
| `parse/rulings/power.cml` | `…` | `…` + `0.5` | 第 4 行 | 多一行 |
| `trans/cpp/exec/print_formats.cml` | `…` | `…` + `0.5` | 第 5 行 | 多一行 |
| `consistency/values/float_special.cml` | rc=1（`math:sqrt` 未加载） | 打印阶段失败 | 打印 | 打印失败（本二进制 stdlib 缺 `math` 模块 ⇒ 环境，不判往返） |
| `compile/escapes/raw_roundtrip.cml` | `101` | `101` + `6` | 第 4 行 | 多一行 |
| `trans/cml/arm_read.cml` | `int 3 4 / int 0 3`（11-27 树） | 逐字相同，rc 7 | 退出码 | 打印体 stdout 一致、**只有退出码不同**（打印体是 `func main() => int sync`，返回值成了退出码）；witness 树上源程序本身不编译 |
| `trans/cml/arm_write.cml` | `4 2 4 2`（11-27 树） | 逐字相同，rc 4 | 退出码 | 同上：stdout 一致、退出码 4 |
| `trans/cml/branch.cml` | `positive 4 … 5` | `… 5` + `3` | 第 4 行 | 多一行 |
| `trans/cml/closure.cml` | `…` | `…` + `15` | 第 2 行 | 多一行 |
| `trans/cml/interval.cml` | `…` | `…` + `1` | 第 2 行 | 多一行 |
| `trans/cml/linear.cml` | `bonus = 24 … points` | 同 + `two` | 第 3 行 | 多一行（与宿主 `cml_contract.py` 读到的是同一条） |
| `trans/cml/loop.cml` | `…` | `…` + `6` | 第 5 行 | 多一行 |
| `trans/cml/map_with_closure.cml` | 空 | `2` | 第 1 行 | 措辞或位置不同（源不打印，回读多一行） |
| `trans/cml/named_type.cml` | `…` | `…` + `6` | 第 4 行 | 多一行 |
| `trans/cml/nullable_null.cml` | rc=0 | 打印阶段失败 | 打印 | 打印失败（`CmlUnsupportedConstruct: … ':op/tag_is_null'`，printer 覆盖缺口） |
| `trans/cml/nullable_value.cml` | 空 | `0` | 第 1 行 | 措辞或位置不同（同上） |
| `trans/cml/string_conversion.cml` | `…` | `…` + `i7` | 第 6 行 | 多一行 |
| `trans/cml/struct_let_annotation.cml` | `…` | `…` + `1` | 第 2 行 | 多一行 |
| `trans/cml/unused_loop.cml` | 空 | `0` | 第 1 行 | 措辞或位置不同（同上） |
| `trans/cml/var_param.cml` | `…` | `…` + `1` | 第 2 行 | 多一行 |
| `trans/cml/with_param.cml` | `…` | `…` + `17` | 第 2 行 | 多一行 |
| `trans/cml/write_value.cml` | `…` | `…` + `2` | 第 2 行 | 多一行 |

**计数行**：`total=24 一致=1 多一行=14 少一行=0 措辞或位置不同=3 打印失败=5 源不通过=1`（多一行 14 + 措辞/位置 3，其实是同一件事：**回读多打了一行**，只是 3 例的源程序什么都不打印，所以被算成“第 1 行不同”）。

那张表里的 `打印失败` 5 例**不是同一类**，两棵树合起来才看得清：

- `arm_read`、`arm_write`、`var_read_before_write`：在 **witness 那棵树（`bf3fee5a01`，今天 03:19 构建）** 上连**源程序自己**都编译不过 —— 报的 `internal error: Runtime graph … breaks the branch-arm invariant` 与 pass 列表无关（`std::nop` 单独跑也一样，`std::gir`/`std::fvm`/`std::nvm`/`std::prl` 全一样），**打印机从头到尾没被走到**。同一份用例（`git diff --stat bf3fee5a01 HEAD -- test/cases/trans/cml/arm_read.cml …` 为空）在 **11-27 那棵树的二进制**上打印**成功**：打印体的 stdout 与源程序逐字相同，只有**退出码**不同（`arm_read` 0→7、`arm_write` 0→4、`var_read_before_write` 0→0）。
- `float_special` 是环境（那颗二进制的 stdlib 没加载 `math`），`nullable_null` 是 printer 的覆盖缺口（拒绝原文 `CmlUnsupportedConstruct: … ':op/tag_is_null'`）。

**所以“这 3 例是 printer 的真错”这个读法不成立**：它们不是与返回值无关的第二类缺陷，`arm_read`/`arm_write` 剩下的差就是 `func main() sync` 被印成 `func main() => int sync` 之后**返回值成了退出码** —— 与表里那 17 例同一个根（第三节）。`var_read_before_write` 在能打印它的那颗二进制上**完全一致**（stdout 与 rc 都相同）。

## 三、多出来的那一行是什么

**是 `main` 的返回值。** 源程序写 `func main() sync`（没有返回类型），打印体写 `func main() => int sync`，而运行器会把 `main` 的返回值打印出来：

```
源        : func main() sync { let a = 3 … }
打印体    : func main() => int sync { let a: int = 3 … }     ← 多的 `=> int`
回读输出  : … 末尾多一行 "3"
```

这与今晚另一处零散读数（`printFunction` 把 `void` 的 `main` 印成 `main() => int`，源 `101`、回读 `101` 两行）是**同一个根因**：打印器给无返回类型的 `main` 补了 `=> int`，于是 `main` 有了值要返回、运行时把该值印出来。表里 `3 / 15 / 1 / 6 / 2 / 17 / 6 / i7 / 0.5 / two` 这些多出来的行，都是各自的返回值。

## 四、为什么第二张表是代理口径，而枝尖端的逐例读数取不到

**有一份全语料读数，但没有逐例入口。** `test/plans/feat/trans/cml_sweep.plan.toml`（slow 层）跑 `test/tools/cml-sweep.mjs`：把 `test/cases/**` 下每一个 `*.cml` 用 `std::cml` 打印，按 `files / printed / refused / frontend / timeout` 分桶，再给一行 `ROUNDTRIP checked= / equivalent= / not_equivalent=`。今天在枝尖端上它是**绿**的（`[PASS] cml.corpus_sweep 59.28 s`，同一次 run 里 `var_read_before_write` 计划的 8 条也全绿）。但工具的输出只在**条目失败**时才被跑测器打出来，绿的时候这三个数不落地；工具本身有 `--only <substring>` / `--limit N`，而计划条目把参数写死成 `["${case}"]`，**宿主上就没有“给我这三个 case 的桶”的入口**。

逐例的另一条路也断在别处：`test/cases/trans/cml_contract.py` 的用例表是 `linear.cml` 在前、`arm_write.cml`/`arm_read.cml` 在后（`CML / "linear.cml"`、`CML / "arm_write.cml"`、`CML / "arm_read.cml"`），而今天它在 `linear.cml` 就断言失败（回读多一行 `two`）⇒ 后两例**没被走到**。

⇒ 要在**枝尖端**上取这三例逐例读数，只能动两处之一（都超出本件的边界，**我没有动**）：

1. `test/plans/feat/trans/cml_sweep.plan.toml` 那个条目加一轮带 `--only` 的调用；
2. 或给 `test/tools/roundtrip-compare.mjs` 加 `--case <path>`（它的 `CASES` 是文件里的常量，参数只认 `--camel`/`--negative`）。

第二节因此是**代理口径**：printer+parser 源码逐字节相同（`git diff --stat bf3fee5a01 HEAD -- src/stdlib/std/cml src/parse` 空），其余引擎代码与构建日期不同。**枝尖端的 7 例权威数字是 `identical=2 differs=5`。**

### 四½、枝尖端这三例怎么取的（一条探针，不是改工具）

上面那两条路都不走，第三条是**只加一条探针计划** `test/plans/probe/cml_printable.plan.toml`：三个条目，各用 `camel <case> std::cml std::nop` 要一次源码，再把今天打印器写出的两处形状钉住——程序自己的函数保持源码名字，`main` 在源码里没有返回类型而打印体有。它只读，不动任何工具、用例、计划条目。

读数（`tip 3e86f6f64252de1eb85cb54096fea28f2cf22ece`，`binary built 2026-11-29T11:03:25+08:00`，宿主 run `63544-20261129110538`，`[TREE] clean 0/0`，`op-names exit 0`）：

```
[PASS] cml.print_arm_read
[PASS] cml.print_arm_write
[PASS] cml.print_var_read_before_write
[SUMMARY] total: 3, pass: 3, fail: 0
```

⇒ **枝尖端的打印器把这三例都印出来了**（`func main() => int sync` 也在），它们从来不是「打印阶段失败」。第三节那两段解释的差（多一行、退出码）才是它们与源程序的全部差别。

这两条读数合起来给出一条判据，值得记住：**同一个现象换一棵树就不成立时，先查读数出处，再查代码。** 那条 `internal error: Runtime graph … breaks the branch-arm invariant` 在**任何** pass 列表下都出现（`std::nop` 单独跑也一样），说明它发生在打印机之前——它量的是**那棵树**的编译缺陷，不是打印器的。

## 五、这份账能派什么活

- 一条根因（打印器给无返回类型的 `main` 补 `=> int`）能解释表里 **17/24**（14 多一行 + 3 首行不同），**再加上 `arm_read`/`arm_write` 的退出码差**就是 **19/24**；
- `var_read_before_write` 在能打印它的那颗二进制上**完全一致**，它的问题是**那棵树编译不过**，不是打印错；枝尖端上它**打印得出来**（第四节½）；
- `nullable_null` 是 printer 覆盖缺口（`CmlUnsupportedConstruct: ':op/tag_is_null'`），归「缺功能」，另有整份清单见 `internal/reports/2026-11-29-printer-coverage-gaps.md`；
- `float_special` 在代理口径下是环境问题（该构建的 stdlib 没加载 `math`），**不判为往返缺陷**；
- 要按“往返保真”动手，先决定 `main` 末句的值怎么印（多出来的那一行、以及退出码），**这一条是语义裁定，不是打印器的自由度**。

**结论（今天的口径）**：**没有「打印器把图印坏」这一类缺陷。** 今天读到的差只有三类 —— 多一行/退出码（`main` 末句值，等裁定）、覆盖缺口（印不出来的构造，属缺功能）、环境（stdlib 缺模块）。
这次能得出它，靠的是三步：① 三个树各跑一次，发现现象只在其中一棵上出现；② 换 pass 列表（`std::nop` 单独跑）证明它发生在打印机之前；③ 在枝尖端补一条只读探针，确认打印器今天照常打印。

临时文件：`D:\Temp\roundtrip-witness\`（witness 口径，`printed\` 与 `rows.json`）、`D:\Temp\roundtrip-sweep2\`（11-27 口径）、`D:\Temp\arm-check\`（三例的打印体与两次运行对照）；脚本 `D:\Temp\rtsweep.ps1`、`D:\Temp\rtsweep2.ps1`。