# 2026-11-30 SSA `LoopCarried`：先记这一笔为什么不能单独落

本页记 `LoopCarried` 那一件的第一段：把「循环体里读外层值」当作值交进去，读数、判词、以及它为什么必须
与「JOIN 把外层值导成 PORT / 循环头与臂的区域输入」一起落。工作树 `D:\Projects\Camel-wt\ssa-residue2`，
分支 `lane/ssa-path`，基点 `66d8ee67dd`。

**最后的落法不是那句话，而是「按名拒绝」**：切到最小之后，缺的那一块被定位成「臂里写一个名字、同一臂里
内嵌的循环又写它」，它属于块身份（`lane/block-identity-by-content`）那一件，不在这把。于是这一笔落地成
两条：`LoopCarried` 真的跑通（`rebinding_loop` 四行逐字节同），fannkuch 从**内部错误**变成**按名拒绝**。
下面 §二–§六 是当时（`66d8ee67dd` + 16 行 / 78 行两个补丁）的读数与判词原文，保留不动；§七 起是后来的
三次作废、六次切分、锁定与落地。

## 一、这一笔是什么

`slice` 的起点是 `scanBodyForSsa` 里 `SsaRegion::Other` 那一支：一条 `use` 穿过一个「不能携带值」的
区域时，声明一律被否（`asValue = false`，拒因按开区节点的种类命名成 `Arm` / `LoopCarried` /
`Captured`）。改法是：当穿过的是 `BRCH` / `CASE` / `TCASE` / `LOOP` 打开的 `Other` 区、且这一次是
**读**而不是写时，放行（`continue`），于是冻结在「循环体读外层值」上的 `var` 可以继续当值。

判词（决策者 `D-1130-…`，原话）：

> 这一笔单独落 = 一个绿（`rebinding_loop` 四行逐字节相同）**+ 一个编译器内部错误（fannkuch 的
> branch-arm invariant）**；而 `internal error: … This is a defect of the compiler` 这种输出**无论哪种
> 形状都不许被交付**。所以它必须与「JOIN 把外层值导成 PORT / 循环头臂的区域输入」一起落。

## 二、读数一：`rebinding_loop` 真的被取到了

`-Plan test/plans/feat/compile/ssa_lowering.plan.toml -Jobs 4 -AllowStale`，树 = `66d8ee67dd` + 那 16 行，
二进制 `built from: 66d8ee67dd (dirty: 1 file) at 2026-11-30T00:11:19`，host `[load] 67.31 73.97 67.24`：

```
[FAIL] ssa_lowering.rebinding_loop.loop_carried              92.37 ms
[INFO] expected exit 1, got exit 0
[INFO] output does not contain '--lowering ssa does not handle a loop-carried `var` yet: the `var` acc'
[INFO] expected diagnostic SemanticDiag::LoweringNotImplemented, line 40, column 9 in test/cases/consistency/new_values/rebinding_loop.cml
[stdout] 200 0 39601
[stdout] 51 51 100 49
[stdout] [[0], [0, 1, 2, 3], [0, 1, 2, 3, 4, 5, 6], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]]
[stdout] 120 b119 [119, 120] [0, 1]
```

那四行与格路径的期望（`test/plans/feat/consistency/new_values.plan.toml` 的 `new_values.rebinding_loop`，
`expect_stdout`）**逐字节相同**。所以这一笔方向是对的：它把 `acc` 这一格的「按名拒绝」取成了真的跑通，
`--lowering ssa` 这一次的输出可以拿去做正例。

## 三、读数二：fannkuch 撞运行期不变式

同一次运行：

```
[FAIL] ssa_lowering.fannkuch.not_lowered                    126.89 ms
[stderr] camel: internal error: Runtime graph 'fannkuch' breaks the branch-arm invariant: OPER 145 (:op/access) runs in the body of LOOP 173 (region 2) and reads JOIN 109, which lies in the body of LOOP 150 (region 12): a node reads only the values ...
[stderr] This is a defect of the compiler, not an error of the program. No shape the program can write reaches it.
```

`src/kernel/runtime/branch_arms.cpp` 那句话的全文是「a node reads only the values that run whenever it
runs」：`LOOP 173` 体里的 `:op/access` 读的是 `LOOP 150` 体里的 `JOIN 109`，而那个 JOIN 只在 150 那一轮
跑——不是 173 的每一轮都跑。**把外层值当值交进去，只做了「值」的一半，没做「把它作为区域输入导进来」的
那一半。**

## 四、整层读数（这一笔的代价）

同一次 `feat/compile`（`-NoBuild`，沿用上面那具二进制；`total` 比尖上的 2779 大 17，因为探针用例也在
这一层里）：

```
[SUMMARY] total: 2796, pass: 2788, fail: 5, known failures: 3
```

五条红 = 两格被这一笔改变了读数（`ssa_lowering.rebinding_loop.loop_carried`、`ssa_lowering.fannkuch.not_lowered`）
+ 三格已知红（`stated_mean_axis_answered_by_the_engine.nvm`、`transpose_loop_escape.two_values_of_two_kinds.nvm`、
`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`）。**没有第三个新红**——也就是说这一笔除了那两格
之外不动别的东西，问题完全集中在「跨进嵌套区域的读」。

## 五、第二步：把外层值做成「只读状态」也没有消掉那个内部错误

按上一节的推断试了一次完整改法（78 行，3 文件，补丁存 `D:\Temp\ssa2-readonly-loop-state.patch`）：
`visitLoopNode` 在算状态之前，把体与条件里**读**到的、外层声明为**值**的每个名字收成一条只读状态
（`bodyPart->ports` 加端口、`setRegionPorts` 登记、下一轮的值就是该端口自己、`handCarriedStatesOut`
不为它交回）；`scanBodyForSsa` 那支放开到全量（不再按 `depth` 窄化）。读数：

```
[FAIL] ssa_lowering.rebinding_loop.loop_carried              85.43 ms
[INFO] expected exit 1, got exit 0
[INFO] output does not contain '--lowering ssa does not handle a loop-carried `var` yet: the `var` acc'
[stdout] 200 0 39601
[stdout] 51 51 100 49
[FAIL] ssa_lowering.fannkuch.not_lowered                     82.47 ms
[stderr] camel: internal error: Runtime graph 'fannkuch' breaks the branch-arm invariant: OPER 147 (:op/access) runs in the body of LOOP 175 (region 2) and reads JOIN 111, which lies in the body of LOOP 152 (region 12): a node reads only the values ...
[SUMMARY] total: 28, pass: 26, fail: 2
```

`rebinding_loop` 仍然绿（四行同上），**fannkuch 的内部错误一点没动**（只是节点号从 145/173/109 挪到
147/175/111）。所以「循环头把外层值当状态带进来」这一条不是缺的那一块：出问题的读是 **JOIN**——
臂交出来的那个值——而 JOIN 是臂这一层的东西，不是循环头的东西。

## 六、判词（原样，写进页）

> 这一笔单独落 = 一个绿（`rebinding_loop` 四行逐字节相同）**+ 一个编译器内部错误（fannkuch 的
> branch-arm invariant）**；而 `internal error: … This is a defect of the compiler` 这种输出**无论哪种
> 形状都不许被交付**。所以它必须与「JOIN 把外层值导成 PORT / 循环头臂的区域输入」一起落。

判词的后半句（与 JOIN 那一件一起落）没有做到，做法换成了**按名拒绝**：内部错误不许交付这一条守住了，
而「fannkuch 不许内部错误」的另一半是「按名拒绝也算」。§七 起记换了之后发生了什么。

## 七、先落定三条作废与更正（它们决定后面哪一格还能当证据）

1. **`cut_two_state_if_tail`「两个声明状态、体尾是 `if` 时状态没往下带」——作废。** 那一格是
   `loop rr = n, more = true while more do { if rr >= n then (rr, false) else (rr + 1, true) }`，我拿
   `two(1)` 去测、期望 `3`。但 `rr` 的初值就是 `n`，**第一轮 `rr >= n` 立刻成立**，循环只跑一轮，
   `inc.0 = 1`。**`got 1` 是正确答案**；错的是期望（把「从 n 开始往上走」想成了「从 0 开始」）。
   改法：初值从 0 起、`two(2)`、期望 `2`，形状不动；改后**绿**。所以「状态不带下去」这个结论**不存在**。
2. **`arm_in_loop_plain` 的期望 30 → 40、`arm_in_loop` 的期望 → `a = 20 21 2 3`。** 两处都是手算错
   （三轮是 `s = 10, 30, 40`；数组是 `a[0] = 10 → 20`、`a[1] = 1 → 21`）。改后**绿**。
3. **由第 1 条推出的「`cut_two_state_if_tail` 与 fannkuch 同根」——一并作废**：它建立在同一个错前提上，
   不构成任何读数。

一句判据，写在这里是因为它今晚出现了三次：**「期望是量具的一部分；量具错了，读数会把正确行为报成
缺陷。」** 报红之前，先拿最小输入自己算一遍。

## 八、六次切分：把范围锁到一处

每次只切一半，每格贴形状与红绿（全部 `--lowering ssa`，`std::nvm`，`-Jobs 1`/`-Jobs 2`，诊断用，
`dirty:` 见每跑）：

| 格 | 形状（与上一格的差别） | 读数 |
| --- | --- | --- |
| `cut_f_only` | fannkuch 的 `f`，`n = 3` 写进 `main`，其余一字不动（3 函数、无参数） | **红**：`internal error`，`OPER 147 / LOOP 175 (region 2) / JOIN 111 / LOOP 152 (region 12)` |
| `cut_f_no_call` | 去掉 `let f = count_flips(perm, n)`，改成 `perm[0]` | **红**：同一不变式 ⇒ 那句调用**不是**因 |
| `cut_f_call_only` | 只留那句调用（循环体里 `touch(var a, n)` 写外层数组） | 红，但**按名拒绝**（`captured \`var\`: a / sum`），不是不变式 ⇒ 这条形状被拒，不是因 |
| `cut_f_no_arm_expr` | 再去掉 `flips = (if …)` / `checksum = (if …)` 两句（表达式位分支） | **红**：`OPER 138 / LOOP 166 (region 2) / JOIN 102` ⇒ 表达式位分支**不是**因 |
| `cut_f_arm_expr_only` | 只留「表达式位分支写外层 `var`」 | 绿（40） |
| `cut_f_no_inc` | 去掉嵌套的 `inc` 两状态循环（`r = r + 1`） | **绿** ⇒ `inc` 这个嵌套两状态循环是**必要条件** |
| `cut_inc_in_loop` | 只留「外层循环体里的两状态循环 + `inc.0`」 | 绿（4）⇒ 单独不炸 |
| `cut_cond_reads_written` | 只留「循环条件读一个体里写的 `var`」 | 绿（2） |
| `cut_cond_plus_nested` | 条件读体写 + 同体里一个嵌套循环 | 绿（2） |
| `cut_f_inc_no_reset` | 去掉计数器复位循环，`inc` 循环留着 | **红**：`OPER 114 / LOOP 142 (region 2) / JOIN 78` ⇒ 复位循环**不是**因 |
| `cut_f_inc_plain_arm` | `inc` 循环全留，只把臂里的**数组元素写**拿掉 | **绿** ⇒ 最后一个候选是臂里的元素写 |
| `cut_inc_array_arm` | 只留「两状态循环 + 臂里写数组元素」（20 行） | **红**：`OPER 47 / LOOP 71 (region 2) / JOIN 29 / LOOP 52 (region 4)` ⇒ **单独即可复现** |

**节点号随程序变，形状不变**：赤字的形状永远是「某个循环体里的 `:op/access` 读一个**外层区域**的
JOIN」。拿节点号当指纹会走错门。

## 九、锁定的最小复现器

`test/cases/probe/ssa-path-write/cut_inc_array_arm.cml`（20 行，留在树里）：

```cml
func f(n: int) => int {
    var a: int[] = 0 .. n
    var r = 0
    var total = 0
    loop tick = 0 while tick < 2 do {
        let inc = loop rr = r, more = true while more do {
            if rr >= n then (rr, false)
            else {
                let p0 = a[0]
                loop i = 0 while i < rr do {
                    a[i] = a[i + 1]
                    i + 1
                }
                a[rr] = p0
                if rr + 1 >= n then (rr + 1, false) else (rr + 1, true)
            }
        }
        r = inc.0
        total = total + a[0]
        tick + 1
    }
    return total
}
```

另一格 `cut_f_only.cml` 是整程序的复现器：fannkuch 的 `f` + `n = 3` 写进 `main`，三函数、无参数。

**假设（是假设，不是读数）**：数组 `a` 在**臂里**被路径写之后，臂交回把新旧版本并在一个 **JOIN**（外层
区域的节点）里；而臂里那个元素写循环又把 `a` 当自己**携带的状态**，状态起点/读写落在**元素循环的体
（region 2）**里，于是那个体里的 `:op/access` 直接读了外层区域的 JOIN。该读**应当取端口、或在外层区域读
之后再进体**——这句话是本节的假设，尚未被某次读数单独证实。

## 十、落法：按名拒绝（`SsaRefusal::LoopInArm`）

在 `scanBodyForSsa` 里加一条窄拒绝：**一个 `var` 被某个臂写过、又被写在那个臂内嵌的循环里 ⇒ 按名拒绝
它**。落点是扫过整个 body 之后按声明结账（写法两种顺序都算，臂里一次、臂内循环里一次就够），并且要求
声明在臂**之外**（臂自己声明的名字是臂自己的事，不是这个形状）。`SsaRefusal::LoopInArm` →
`LoweringClass::LoopInArm` → `--lowering ssa does not handle a `var` a loop in an arm of a branch writes
yet: the `var` <名字>`。这条字句指向真修：`lane/block-identity-by-content`（块身份按内容）。

读数（`test/plans/feat/compile/ssa_lowering.plan.toml`，`[provenance] tip (dirty: 28 files) | binary built
2026-11-30T02:21:12 | jobs 2`）：

```
[SUMMARY] total: 28, pass: 28, fail: 0
RUN_EXIT=0
```

其中 fannkuch 那格原样（`expect_output_contains` = 新句，`line 48 / column 9`）：

```
[stderr] (fannkuch_v1_original)…/fannkuch_v1_original.cml:48:9: [Error]: --lowering ssa does not handle a `var` a loop in an arm of a branch writes yet: the `var` perm1. A `var` at …
```

**内部错误不再出现**——红的是「按名拒绝」，不是「编译器坏了」。

## 十一、这一笔带走的与没带走的

**带走的**：`ssa_lowering.rebinding_loop.loop_carried` 这一格从「钉住拒绝」改成「钉住运行」——因为
`LoopCarried` 这一格现在真的跑：四行与格路径逐字节相同（`200 0 39601` / `51 51 100 49` /
`[[0], [0, 1, 2, 3], [0, 1, 2, 3, 4, 5, 6], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]]` / `120 b119 [119, 120] [0, 1]`），
条目改名 `ssa_lowering.rebinding_loop.runs`，期望就是这四行。

**没带走的**（都不在这把，记账）：

- **`nested_arm_reads_outer`**（12 行，删掉的诊断格之一）：外层循环体里 `var y = i * 10`，内层循环的臂
  `acc = acc + y`，`expected "10" got "0"`，**无 stderr、无拒绝**，SSA 与格路径不一致。这是**独立的语病**
  （值静悄悄算错），不在这把修，名字记在这里：

  ```cml
  func main() sync {
      var acc = 0
      loop i = 0 while i < 2 do {
          var y = i * 10
          loop j = 0 while j < 2 do {
              if j == 0 then { acc = acc + y }
              j + 1
          }
          i + 1
      }
      println(acc)
  }
  ```

- **真修**归 `lane/block-identity-by-content`：把名字**带进臂内嵌的循环**（块身份按内容），那时这条拒绝
  与两处 `scanBodyForSsa` 的放宽一起拆。

## 十二、探针的去留

留下的两格进 `test/plans/probe/ssa-path-write/arm_join_region.plan.toml`（`cut_inc_array_arm.refused`、
`cut_f_only.refused`），另外两格 `arm_in_loop` / `arm_in_loop_plain` 与它们同跑，说明这条拒绝**没有**
波及「臂里写、但臂里没有循环」的形状。其余 19 格诊断用例**已删**，形状与读数留在 §八 的表里——删的是
文件，不是读数。

判据核对（决策者三条）：

1. fannkuch **按名拒绝**，变量名在句子里（§十）——成立。
2. 拒绝只命中「臂 + 臂内嵌套循环写同一 `var`」：`arm_in_loop`、`arm_in_loop_plain`、
   `arm_in_loop_then_nested` 三格各跑一次，全绿（§十三 的 13/13）。
3. `ssa_lowering` 28/28（§十）。

## 十三、逐格读数（`[provenance] tip (dirty: 28 files) | binary built 2026-11-30T02:29:06 | jobs 2`）

```
[PASS] ssa_path_write.cut_inc_array_arm.refused.nvm         100.01 ms
[PASS] ssa_path_write.cut_f_only.refused.nvm                 91.81 ms
[PASS] ssa_path_write.arm_in_loop.ssa.nvm                    77.27 ms
[PASS] ssa_path_write.arm_in_loop_plain.ssa.nvm              80.34 ms
[PASS] ssa_path_write.arm_in_loop_then_nested.ssa.nvm        88.68 ms
[PASS] ssa_path_write.arm_then_loop.ssa.nvm                  86.21 ms
[PASS] ssa_path_write.arm_then_loop_path.ssa.nvm             88.87 ms
[PASS] diag.cut_f_inc_plain_arm.nvm                          99.48 ms
[PASS] diag.cut_f_arm_expr_only.nvm                          91.63 ms
[PASS] diag.cut_f_no_inc.nvm                                159.59 ms
[PASS] diag.cut_inc_in_loop.nvm                              86.78 ms
[PASS] diag.cut_cond_reads_written.nvm                       96.61 ms
[PASS] diag.cut_cond_plus_nested.nvm                         89.10 ms
[SUMMARY] total: 13, pass: 13, fail: 0
RUN_EXIT=0
```

`diag.*` 六格是删掉之前的最后一批读数（形状 = §八 表里那几行），跑完即删。

### 为什么这 13 格能证明「拒绝只命中该形状」

**只看命中格不够**：一条过宽的拒绝（「凡臂里写就拒绝」「凡臂里有循环就拒绝」）也会让命中格全绿。所以
这份判据要三类格一起看，每类各证一件事：

- **命中格（2 格）**：`cut_inc_array_arm.refused`、`cut_f_only.refused`。证**拒绝真的发生**，并且指名到
  变量（`a` / `perm1`）、位置在该 `var` 的声明处、输出里**没有 `internal error`**。拒绝没发生，这两格
  就是红（它们 `expect_exit = 1` 且钉了那句话）。
- **不命中格（3 格）**：`arm_in_loop`（臂里写元素，臂里**没有**循环）、`arm_in_loop_plain`（臂里写普通
  值，臂里没有循环）、`arm_in_loop_then_nested`（臂之后另有嵌套循环，但循环**不在**臂里）。证拒绝**没有**
  扩到「臂里写」这个大类。`arm_in_loop_then_nested` 是这三格里最关键的一格：它把「循环写在臂里」与
  「循环写在臂之后」分开——只要拒绝的判据稍微宽一点（比如按「臂里出现过 LOOP 节点」而不是按区域的
  嵌套关系），这一格就会红。
- **仍绿格（8 格）**：六次切分里的六格（`cut_f_inc_plain_arm`、`cut_f_arm_expr_only`、`cut_f_no_inc`、
  `cut_inc_in_loop`、`cut_cond_reads_written`、`cut_cond_plus_nested`），加上 `arm_then_loop`、
  `arm_then_loop_path`（分支在循环之外、循环体读它的值）。证拒绝**没有顺手把相邻形状一起拒掉**：循环读
  臂交出的值、循环条件读体里写的 `var`、臂的表达式位分支、普通的循环携带，这些是判据②的七绿格与
  `LoopCarried` 那一笔的成果，被误伤就会红。

一句话：**命中格证「真的拒」，不命中格证「没有多拒」，仍绿格证「没有连带拒」**。13 格里留下的只有前
两类共 4 格（§十二 的探针），其余 9 格的形状、期望与读数都在 §八 与本节里——删的是文件，不是判据。
