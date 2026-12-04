# RQ3-L2 重读：8 个通用批处理程序，在常量臂广播修好之后的尖上

**表 4 只用 `transforms::vmap`（= `reinterp<vmap_rules>`）那 8 个程序**（`benchmarks/rq3/n2/`），
`array::vmap`（逐样本一遍）是**被比的一侧**，不单独进表；元素级提速探针 `batch_vmap.cml` 不用。

## 装与机（逐字）

```
revision      d2f9dd54fb7851feb04c84b3c591c4c47b2008b1（当时的 origin/integration 尖）
hostname      tangshan88
host 检出     /home/zjwei/camel-work/l2-reread
构建          internal/tools/camel-remote.ps1 -Path D:\Temp\l2-reread -Kind lane
              -Plan test/plans/probe/cml_printable.plan.toml -Tier fast -Jobs 2
              → Profile build 60.5 s，BUILD_EXIT=0，[provenance] tip d2f9dd54fb
binary        /home/zjwei/camel-work/l2-reread/out/latest/bin/camel
sha256        658df854102a23366fdd0239d26dda17d7c5c15ce96204d1a19d6b6a2f45e85c（前 16：658df854102a2336）
命令          camel benchmarks/rq3/n2/<program>.cml std::fvm   与   … std::nvm
窗口          2026-12-04 12:45–12:47（工作站时间）；**不计时**，读的是数值，与机器负载无关
              （当时构建机 load1 ≈ 113，只说明机在忙，不进任何数）
```

## 表：8 行，旧读与新读并排

旧读 = `internal/reports/cc-prelim/readings-1204/rq3l2/n2.csv`（`9e62d629`，`D:\Temp\rq12-release-9e62d629\bin\camel.exe`）；
新读 = 上面那一枚。逐程序给两侧数值与原文：**`batched`**（`transforms::vmap` 整批）对 **`looped`**（`array::vmap` 逐条），
**`maxdiff`** 是程序自己算的最大逐元素差。

| # | 程序 | 旧读 | 新读 | 结论 | 原文 |
|---|---|---|---|---|---|
| 1 | `n2_elementwise.cml`<br>无分支无循环 | accepted，max_abs_error 0.0 | accepted | **同** | `batched [-3.0, 0.0, 1.0, 4.0, 7.0]` / `looped [-3.0, 0.0, 1.0, 4.0, 7.0]` / `maxdiff 0.0` |
| 2 | `n2_branch_arms_differ.cml`<br>逐行条件、两臂都依赖该行 | accepted，0.0 | accepted | **同** | `batched [-3.5, 1.0, -0.75, 4.0, -0.5, -2.0, 8.0]` / `looped` 同 / `maxdiff 0.0` |
| 3 | `n2_branch_constant_arm.cml`<br>逐行条件、一臂是常量 0.0 | **failed**：`error[RuntimeDiag::InvalidArgument]: Invalid argument of 'zip': sequences 1 and 3 have 4 and 1 elements, and all must have the same number.` | **accepted** | **同**（旧态是形状错） | `batched [0.0, 0.0, 2.5, 0.0]` / `looped [0.0, 0.0, 2.5, 0.0]` / `maxdiff 0.0`；`std::fvm` 与 `std::nvm` 同答 |
| 4 | `n2_relu_constant_else.cml`<br>同一形状、常量写成 `x*0.0` | accepted，0.0 | accepted | **同** | `batched [-0.0, 0.0, 2.5, -0.0]` / `looped` 同 / `maxdiff 0.0` |
| 5 | `n2_function_value.cml`<br>体内造函数值、调两次 | accepted，0.0 | accepted | **同** | `batched [10.0, 18.0, 34.0]` / `looped` 同 / `maxdiff 0.0` |
| 6 | `n2_row_reduction.cml`<br>行内 `max` 归约 | accepted，0.0 | accepted | **同** | `batched [5.0, 9.0]` / `looped` 同 / `maxdiff 0.0` |
| 7 | `n2_loop_count_from_row.cml`<br>轮数由样本决定 | rejected：`{'transform':'vmap','function':'work','cause':'body','uri':':op/dtof'}` + `transforms: vmap has no rule for `:op/dtof` (the ruleset holds no rule for this operator and operand count).` | rejected | **拒绝** | `READING_REFUSAL {"transform":"vmap","function":"work","cause":"body","uri":":op/dtof"}` + `error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: vmap has no rule for `:op/dtof` (the ruleset holds no rule for this operator and operand count).`，位置 `n2_loop_count_from_row.cml:8:24`（`let r = loop acc = f32(0.0), i = 0 while i < int(x) do {` 的 `int(x)`），`note: raised here` 指向 `stdlib/transforms.cml:32:20` `return reinterp<vmap_rules>(f)` |
| 8 | `n2_loop_constant_count.cml`<br>常量轮数、int 计数器 | rejected：`{'transform':'vmap','function':'work','cause':'body','uri':'a port','construct':'a port'}` + `transforms: vmap has no batching for this function.` | rejected | **拒绝** | `READING_REFUSAL {"transform":"vmap","function":"work","cause":"body","uri":"a port","construct":"a port"}` + `error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: vmap has no batching for this function.`，位置 `stdlib/transforms.cml:32:20` |

`std::fvm` 与 `std::nvm` **每一行都同答**（同一 `batched`、同一 `maxdiff`，`rc` 也相同），故表里不另分列；
逐条的机端原文（含每条 refusal 的完整诊断与源码位置）在 `rq3-l2-reread-raw.txt`。

## 从旧态变成新态的，是哪几条

**只有第 3 条 `n2_branch_constant_arm.cml`**：
旧态 `failed`，原文 `Invalid argument of 'zip': sequences 1 and 3 have 4 and 1 elements, and all must have the same number.`
（4 个样本的批答与 1 个元素的常量臂拼在一处）；
新态 **accepted**，`batched [0.0, 0.0, 2.5, 0.0]` 与 `looped` 逐位相同、`maxdiff 0.0`。
其余 7 条旧态与新态**同**（5 条 accepted 数值一致，2 条拒绝且**诊断原文不变**，只是多了源码位置与 `note: raised here`）。

## 计数（表 4 要的两格）

| 态 | 一致 | 形状错 | 拒绝 | 合计 |
|---|---|---|---|---|
| 旧（`9e62d629`） | 5 | 1 | 2 | 8 |
| 新（`d2f9dd54fb`） | **6** | **0** | **2** | 8 |

拒绝的两条**留在分母里**，不当成通过；`max_abs_error` 对 6 条一致的全部是 **0.0**（`maxdiff` 由程序自己打印）。

## 页里不写的（判据）

1. 不写因果结论：只写读到的、与原文；常量臂那条**从形状错变成一致**是读数，为什么变不在本页。
2. `array::vmap` 是**被比的一侧**，不是第二行；`batch_vmap.cml` 不用。
3. 拒绝的格写**原文诊断**，不写成通过、不留空、不借别的后端。
4. 本页**不计时**，没有任何时间读数；旧读不改，两态各自带自己的 revision 并排。