# 2026-11-30 四条行为红在 `887ea7f867` 上的重测：三条还在、一条已随 a7 消失

本页记一次**只读**重测：四条在 `43c20d2701` 上是**行为红**（不是超时：墙 43–192 ms，`timeout_ms 20000`，
`timed_out False`，`exit_code 1`）的用例，在 `origin/integration = 887ea7f867` 上单跑一遍，逐条给
「还在 / 已消失 / 换了形态」以及各自卡在哪个判定上。**没有改任何代码、计划或用例**，结论只是读数。

## 一、这次读的是哪棵树、怎么读的

```
尖           887ea7f8676bf536a488e47c58a88720c5cc73fb
binary built 2026-11-30T05:04:39+08:00
tier         fast
树           /home/zjwei/camel-work/gate-parent2（detached 只读树，未改一行）
命令         camel-remote.ps1 -Plan 'feat/compile/stated_extents, probe/editview, feat/compile/transforms' -Jobs 2
```

三个计划文件共 258 条（计划文件是整份跑，`-Tier` 对它不裁剪）：

```
[SUMMARY] total: 258, pass: 255, fail: 3
RUN_EXIT=1
```

四条里 **_三_** 条仍在红里，**_一_** 条已转绿。转绿的那条不在下面的表里单独成节，因为它现在就是一行
`[PASS]`：

```
[PASS] stated_mean_axis_answered_by_the_engine.nvm          184.61 ms
```

## 二、四条逐条

### ① `transpose_loop_escape.two_values_of_two_kinds.nvm` —— 还在（形态未变：编译期拒绝）

```
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm    159.88 ms
[INFO] expected exit 0, got exit 1
[INFO] output does not contain '29.0'
[stdout] (empty)
```

**归类：还在。** 卡点在**转换交付**，原文：

```
[stderr] TRANSPOSE function=read_outer ports=2 promised=1 cause=parameter-value-not-promised param=0 param-type=float
[stderr] (transpose_loop_escape_reads_outer)/…/test/cases/compile/transforms/transpose_loop_escape_reads_outer.cml:24:16: [Error]: An error has occurred: transforms: transpose has no transpose for this function: the …
```

图声明的是 `(float, float) => (float,)`（同一份 stderr 里的 `TRANSPOSE function=read_outer graph=322
type=(float, float) => (float,)`），而端口 0 的值没有被 promise 成 tangent —— 声明与交付在**转换侧**
对不上，程序根本没跑起来，所以 stdout 是空的、`29.0` 无从出现。

### ② `transpose_loop_escape.int_is_a_zero_tangent_space.nvm` —— 还在（输出侧有值，失败仍是转换拒绝）

```
[FAIL] transpose_loop_escape.int_is_a_zero_tangent_space.nvm 519.69 ms
[INFO] expected exit 0, got exit 1
[INFO] output does not contain '(1.0)'
[INFO] output does not contain '(5.0)'
[INFO] output does not contain '(1.0)'
[INFO] output does not contain '(3.0)'
[INFO] output does not contain '(2.0)'
[INFO] output does not contain '(4.0)'
[stdout] 10.0
```

**归类：还在。** 卡点同样是**转换交付**（`split` 的 forward 侧），原文：

```
[stderr] READING_REFUSAL {"transform":"split","function":"jvp_of_int_escape","cause":"forward","construct":"a loop"}
[stderr] (transpose_loop_escape_int)/…/test/cases/compile/transforms/transpose_loop_escape_int.cml:59:22: [Error]: An error has occurred: transforms: split does not build this function (this loop is on the chain the …
```

### ③ `editview.sec2_log` —— 换了形态（退到编译期类型不匹配）

```
[FAIL] editview.sec2_log                                    107.59 ms
[INFO] expected exit 0, got exit 1
[stdout] (empty)
[stderr] (sec2_log)/…/test/cases/probe/editview/sec2_log.cml:6:23: [Error]: No matching function found for argument types: <> (Node?, (y: float) => float uses var …
[stderr]     <graph:inline>: (at: Node, fn: G) => Node uses var at
[stderr]  (name=SemanticDiag::NoMatchingFunction, code=0x0300000F)
```

**归类：换了形态。** 在 `43c20d2701` 上它卡在「声明 vs 交付的返回类型」；现在停在更前面的**类型交付**：
块内读句柄拿到的是 `Node?`（可空），调用点拿它当 `Node` 传进 `graph:inline`，**optional 没有在调用点解包**。
新形态是 `NoMatchingFunction`，不是运行期错值。

### ④ `stated_mean_axis_answered_by_the_engine.nvm` —— 已消失

```
[PASS] stated_mean_axis_answered_by_the_engine.nvm          184.61 ms
```

`stated_extents` 那 23 条本批全绿。这一条随 a7 一车（`draft_session.cpp` / `transforms` / 提交检查）落地而转绿。

## 三、为什么这三条不能靠改期望变绿

判据很清楚：**断言没机会成立**。① 和 ② 都停在**编译/转换拒绝**（`expected exit 0, got exit 1`，
且 stderr 里是 `transforms: transpose has no transpose for this function` / `transforms: split does not
build this function`）—— 程序没有跑起来（① stdout 为空）、或没有跑完（② 只印出第一行 `10.0` 就被拒），
所以 `expect_output_contains` 期待的串（`29.0`、`(1.0)`、`(5.0)`…）在**任何**期望写法下都不会出现；
把它们删掉或改成"允许失败"，等于把一条转换缺口从红表里抹掉，而不是修它。

以 ② 为例最直观：stdout 里确实有 `10.0`（前向算到了），但缺 `(1.0)`/`(5.0)` —— 差别不在期望串的拼法，
而在**那次 split 根本没被构建**，后面的输出永远不会产生。

③ 同理：`NoMatchingFunction` 是编译期判定，期望串改什么都不会让 `Node?` 变成 `Node`。

## 四、与晋级表 pg94 互证

`internal/reports/2026-11-30-promotion-94-reds.tsv`（在 `record/promotion-94-887ea7f8676b` 的
`d11e4cdfa1` 上；本树的 `origin/integration` 尖还没带上这张表）正好是这三行：

```
probe.editview	editview.sec2_log
transforms	transpose_loop_escape.int_is_a_zero_tangent_space.nvm
transforms	transpose_loop_escape.two_values_of_two_kinds.nvm
```

三行与我这次单跑的三条 `[FAIL]` 逐名相同；而 `stated_mean_axis_answered_by_the_engine` **不在**表里 ——
与我这批的 `[PASS]` 一致。**两边独立得到同一结论：这条已随 a7 落地消失，不再是红。**

## 五、口径（别写成"三条都是转置问题"）

按卡点分是两族、三处：

| 卡点族 | 条数 | 具体 |
|---|---|---|
| **转换交付**（transpose / split 的 forward 不支持该 loop / 端口值未被 promise） | 2 | ① `two_values_of_two_kinds`、② `int_is_a_zero_tangent_space` |
| **类型交付**（`Node?` 当 `Node` 用，调用点没解包） | 1 | ③ `editview.sec2_log` |

这四条仍留在红表里，本页不主张修法，只把"一堆红"拆成**三个具体卡点**。