# 两条红、两堵墙：`transpose_loop_escape` 的最后两条在尖上卡在哪

**类型**：只读判断（**不改 `src/`、不改用例、不改 plan 的 pin、不改 registry、不推**）。读数取自
尖 `0c46e32704`（`Merge seat/batch99 into integration`）的树，run `20261129_132549_77224_8sqh`。
前页 `2026-11-29-position-drift-across-promotion-91.cn.md`（55 行红表）把这两条列在 32→20 的最后两行。

## 0 一句话

这两条红**不是一堵墙**：~~`two_values_of_two_kinds` 停在**反向 `transpose` 的一条规则**（`skip=law-reads-a-value`，
主语是"成员的规则读了一个调用方没有携带的值"）~~ **（更正于 2026-11-29，见本节末）**，`int_is_a_zero_tangent_space` 停在**前向 `jvp` 的切空间**
（`cause=loop`，`for` 算子答一个 stream、stream 没有切空间）。**两处只有最粗那层相同，没有共同的那一步；
把它们并成一条，会得出"改一处两条都绿"的错判。** 另外 `two_values` 的 plan pin 本身**三处不符**（见 §2.2），
所以它同时是"pin 旧账"和"真墙"两条红叠在一起。

**更正（2026-11-29，尖 `0aff8048d4`，run `20261129_173544_48992_p7qh`）**：上面"停在 `skip=law-reads-a-value`"
是**更早尖**的话，留着不删。律墙已被 `13a2d5a7f2`（2026-11-29，"transpose: a member carries a parameter's own
value, and the operator names the promise it cannot write"）推掉——成员现在能把参数自身的值造成端口——**今天停在
承诺墙**：

```
TRANSPOSE function=read_outer graph=322 type=(float, float) => (float,) nodes=39 arms=0 rhs=add_t,mul_t
TRANSPOSE function=read_outer ports=2 promised=1 cause=parameter-value-not-promised param=0 param-type=float
```

`ports=2 promised=1`：**成员**已是两个端口，**承诺**（`transpose(f)` 的签名）还是一个——签名从 `f` 的类型重算、
不读 body（`src/stdlib/transforms/transpose/entry.cpp:76-79`），所以调用点没有实参去填第二个端口。故"两处不同"
这条结论**不变**（另一处仍是 `jvp` 的切空间），变的只是第一处的名字：**律 → 承诺**；这也是
`internal/reports/the-promise-is-not-the-alias.md` 那页的读数。（同一 run 的 `meta.json` 里 `verification` 跑了、
`failures` 只有 exit 与 contains 两条 ⇒ §2.2 那三处 pin 不符也已还清，pin 按尖重取见
`test/plans/feat/compile/transforms.plan.toml:1179-1197`；§2 原文不动。）

## 1 命令与总读数

```
internal/tools/camel-remote.ps1 -Path <tree> -Plan test/plans/feat/compile/transforms.plan.toml -Tier fast -Jobs 1 -QueueOnTreeLock
```

```
[camel-remote] run name: 20261129_132549_77224_8sqh
[provenance] tip 0c46e32704177dc0055bd5d342d66cbd8ca53d5f | binary built 2026-11-29T13:26:32+08:00 | tree /home/zjwei/camel-work/tree | tier fast | jobs 1
[SUMMARY] total: 229, pass: 225, fail: 3, known failures: 1
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after, 978 directories watched)
```

`-Jobs 1` 用时 126.6 s。`fail: 3` 里第三条是 `cml_var_holding_a_lambda`（73.60 ms），是记录红、不在本页范围。

## 2 `transpose_loop_escape.two_values_of_two_kinds`

### 2.1 原文

```
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm    212.70 ms
    [INFO] expected exit 0, got exit 1
    [INFO] output does not contain '29.0'
    [INFO] verification exited 1
    [INFO] verification output: Error: expected exactly one line like 'ESCAPE target=<> from=<> kindOfFrom=11 kindOfTarget=1 typeOfTarget=float norm=[<>,<>,] with=[<>,<>,]', found 0
    [stdout] (empty)
    [stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add_d"}
    [stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"}
    [stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add_d"}
    [stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"}
    [stderr] TRANSPOSE function=read_outer carried=2 node=35 origin=0 captures=2 answer=per-target
    [stderr] ESCAPE target=0 from=29 kindOfFrom=11 kindOfTarget=1 typeOfTarget=float norm=[6,7,0,] with=[33,13,36,] inside=[15,16,17,18,19,22,23,25,27,28,29,32,33,34,]
    [stderr] ESCAPE target=1 from=28 kindOfFrom=11 kindOfTarget=11 typeOfTarget=float norm=[6,7,0,] with=[33,13,36,] inside=[15,16,17,18,19,22,23,25,27,28,29,32,33,34,]
    [stderr] TRANSPOSE function=read_outer skip=law-reads-a-value uri=:op/mul_d position=0 operand-types=float,float reason=the rule's right side reads a value the caller does not carry
    [stderr] (transpose_loop_escape_reads_outer)…/transpose_loop_escape_reads_outer.cml:24:16: [Error]: An error has occurred: transforms: transpose has no transpose for this function: the rule's r…
```

**诊断位置**：`transpose_loop_escape_reads_outer.cml:24:16`，即 `let back = transpose(read_outer)` 里
`read_outer` 那一段（第 24 行第 16 列）。取原文的命令是：

```
grep -n '^\[FAIL\]\|\[stderr\] TRANSPOSE function=read_outer\|\[stderr\].*reads_outer.cml' <run log>
```

### 2.2 pin 三处不符（尖上 `:1198-1199` 一对旧钉）

实体（上行原文）：

| 项 | pin（`transforms.plan.toml:1198-1199`） | 实体 |
|---|---|---|
| `norm` 项数 | `norm=[<>,<>,]`（2） | `norm=[6,7,0,]`（3） |
| `with` 项数 | `with=[<>,<>,]`（2） | `with=[33,13,36,]`（3） |
| 行尾字段 | 到 `with=[…]` 结束 | 后面还有 ` inside=[15,…,34,]` |

三处各自就足以让锚定的 `^…$` 匹配失败，所以报 `found 0`。`:1054`/`:1091` 那两处（`names_the_value_one_read`、
`one_value_read_twice_is_one_capture`）已随 `295f85b614` 那一车的 repin 转绿，**尖上只剩这一对旧钉**。

**一处旧读数要作废**：先前有一条交接写着实体是 `norm=[7,8,0,0,]`（4 项）。在 `0c46e32704` 的树上实体是
**3 项**；4 项那个数来自更早的一棵树，本页不复核它，只标明它不能再用。复核命令：上一条 `grep` 的第三条输出。

### 2.3 墙在哪

`TRANSPOSE function=read_outer skip=law-reads-a-value uri=:op/mul_d position=0
reason=the rule's right side reads a value the caller does not carry`。

主语是「`k = x*x` 这个乘积**不是成员携带的值**」：它既不是参数端口，也不是环状态，而 `:op/mul_d` 的规则右侧要读
另一个操作数。这是「**成员要不要为参数值开端口**」那一类，`internal/reviews/2026-11-04-does-a-transposed-member-get-a-port-for-a-parameter-value.cn.md`
挂着这条；不是本页能判的语义问题。

注意顺序：**读数是先印出来的**（`carried=2 … answer=per-target` 与两条 `ESCAPE`），拒绝在读数**之后**。所以
"读数没印出来"的任何推测都不成立。

## 3 `transpose_loop_escape.int_is_a_zero_tangent_space`

### 3.1 原文

```
[FAIL] transpose_loop_escape.int_is_a_zero_tangent_space.nvm 206.87 ms
    [INFO] expected exit 0, got exit 1
    [INFO] output does not contain '(1.0)'
    [INFO] output does not contain '(5.0)'
    [INFO] output does not contain '(1.0)'
    [INFO] output does not contain '(3.0)'
    [INFO] output does not contain '(2.0)'
    [INFO] output does not contain '(4.0)'
    [stdout] 10.0
    [stderr] READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}
    [stderr] (transpose_loop_escape_int)…/transpose_loop_escape_int.cml:59:28: [Error]: An error has occurred: transforms: jvp has no forward transform for this function. The runtime has no diagnos…
```

**诊断位置**：`transpose_loop_escape_int.cml:59:28`，即 `let (_, backI) = split(jvp(int_escape))(1.0)` 里
`int_escape` 那一段（第 59 行第 28 列）。

### 3.2 墙在哪

`cause=loop`：`for i in 0 .. 3` 的 `for` 算子（`stdlib/prelude.cml`）答一个 **stream**，stream 没有切空间；前向提升
没有"结果无切空间的被调用者"的读法，于是整条函数在 `jvp` 处被拒。这条与 `split` 的秩零收窄**同族**
（都在"切空间/形状"上判），与 §2 的端口问题**不同族**。

## 4 为什么这两条不能并成一条

| | §2 `two_values` | §3 `int_is_a_zero` |
|---|---|---|
| 方向 | 反向（`transpose`） | 前向（`jvp`，经 `split`） |
| 拒绝的字段 | `skip=law-reads-a-value uri=:op/mul_d position=0` | `READING_REFUSAL … "cause":"loop"` |
| 主语 | **一条规则**读了调用方没有携带的值（要不要开端口） | **一个结果类型**没有切空间（stream） |
| 位置 | `:24:16`（`transpose(read_outer)`） | `:59:28`（`jvp(int_escape)`） |
| 边界 | 语义裁定（review 已挂） | 前向缺 iterable 的读法 |

共同之处只有最粗那层——"可微子集到此为止"。**没有共同的那一步**，所以不存在"改一处两条都绿"的一笔。

## 5 最小判据（各一条，读得出来，不提修法）

- §2：`TRANSPOSE function=read_outer skip=law-reads-a-value uri=:op/mul_d position=0` 这一行出现（且读数行在它**之前**
  已出现）；数值旁证：`norm`/`with` 各 **3** 项、`from=29`/`28` 都在同一行的 `inside` 里。
- §3：**stdout 恰为 `10.0`、而 `(1.0)` 不出现**（前向答了、反向一次没跑），配
  `READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}`。

两条判据的命令就是 §1 的那一条；原文用 §2.1 的 `grep` 取回。