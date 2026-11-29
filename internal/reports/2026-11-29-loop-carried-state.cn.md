# 循环的携带值：`Loop` 交出的不是体写下的那个值

一句话：`arm.value` 要的是"这一臂最后写进去的那个值"；`Loop` 交出的是**头携带的状态**（头自己那个变量也在里面），所以把它当 `arm.value`，`lb(3)` 打出的是 `i` 的终值 `3`，而程序文本是 `2`。今天它连 `3` 都不打（打 `-1`）：携带扫描显式排除了 `Loop`，回落到"把写者当写节点、取第二个 norm 输入"，而 `Loop` 只有一个（`src/compile/src/gir/builder_control.cpp:2501-2504`、`:2508-2515`）。

本页只记这件**没有动**的事：现象、为什么不能照 `Join` 办、走这条路必须先答的三个问题（三条候选，**不选**）、以及什么样的程序会踩到。读数在 `tip f0bcfbca15`，探针用例用完即删（`[provenance]` 里的 `dirty` 就是那两份临时文件）。

## ① 现象

最小程序：一个 `var` 在循环体里被写，循环是分支臂的最后一句，臂外读它。

```cml
func lb(n: int) => int {
    var r = -1
    if n < 0 then {
        r = 0
    } else {
        loop i = 0 while i < n do {
            if i % 2 == 0 then { r = i } else { r = i }
            i + 1
        }
    }
    r
}
```

程序文本的答案：`lb(-5) = 0`、`lb(3) = 2`（三轮写 0、1、2）。

同一程序在两条降级上跑 `std::nvm` 的读数：

| 路径 | `lb(-5) lb(3)` | 说明 |
| --- | --- | --- |
| 程序文本 | `0 2` | 判据只有这一行 |
| cell 降级（`--lowering legacy`，默认） | `0 -1` | **答不出**：臂交出的是分支前的值 |
| SSA 降级（`--lowering ssa`） | `0 3` | **答错了**：拿到的是 `i` 的终值 |

`-1` 的机制：扫描先看写者的**种类**，`Loop` 被排除（`src/compile/src/gir/builder_control.cpp:2501-2504`），于是走"写节点"那条分支取 `operands[1]`（`src/compile/src/gir/builder_control.cpp:2508-2515`），而 `Loop` 只有一个 norm 输入（`src/compile/src/gir/builder_control.cpp:2509-2513` 里 `operands.size() >= 2` 不成立）⇒ 这一臂被判成"没写"⇒ 分支交出分支前的值（`src/compile/src/gir/builder_control.cpp:2574`）⇒ 循环没有任何读者、被擦掉。

`3` 的机制（曾经这样改过、被否掉）：把 `writerKind == Loop` 也算成值，臂的值就是那颗 LOOP，而它的值里装的是头的状态（`src/compile/src/gir/builder_control.cpp:4179-4185` 只把**头声明的**状态做成程序看得见的循环值）。

## ② 为什么不能照 `Join` 办

`Join` 与 `Loop` 在"这是不是一次写"上都答"是"，在"**谁是那个值**"上答案不同：

- `Join` 不存东西，交出的是臂的值 —— 写节点把值放在第二个 norm 输入里，`Join` 没有（`src/compile/src/gir/builder_control.cpp:2477-2485`）。
- `Loop` 被当成写者，是因为循环那条区域语句就挂在 `loopNode` 上（`src/compile/src/gir/builder_control.cpp:2822`；`versionOf` 一栏**空着**——分支把它的 JOIN 传进去，循环传不了：它一次携带好几个变量，见 `:2661-2669` 与 `src/compile/src/gir/builder.h:3662-3665` 的 `versionOf`）；写由 `mergeArmVariables` 按臂记成 `recordWrite(variable, loopNode, true)`（`src/compile/src/gir/builder_control.cpp:2746`、`:2734`）⇒ 这颗 LOOP 就是那个变量的版本；臂结束时 `touched.writerAfter` 便是它（`src/compile/src/gir/builder_control.cpp:1051-1058` 用 `modifierOf` 填，记录的形状在 `src/compile/src/gir/builder.h:1385-1390`）。
- 但它的值里装的是**头的状态**，不是体写下的那个值：程序看得见的循环值只含头声明的状态（`src/compile/src/gir/builder_control.cpp:4179-4185`），循环体写下的 `var` 是"循环自己的状态、不是程序的值"（`src/compile/src/gir/builder_control.cpp:4179-4181`）。所以两状态的循环其 LOOP 值类型是 `(int, int)`（读数：`last` 那颗 LOOP 的 `outputType=(int, int)`），单状态的 `lb` 就是头那个 `int`——`i` 的终值。
- `nodeKindOf` 只回答"这是哪一类节点"（`src/compile/src/gir/builder_control.cpp:2496`），不回答"它是不是那个值"。这两个问题在 `Join` 上恰好同解，在 `Loop` 上不同解；这就是 `writerIsTheValue` 那一行要把 `Loop` 单独排除的原因（`src/compile/src/gir/builder_control.cpp:2501-2504`）。

## ③ 走这条路必须先答的三个问题（三条候选，不选）

**问题一：携带状态在分支内外怎么表示。** 分支里一个变量只有**一个值**（`src/compile/src/gir/builder.h:1385-1390` 每变量一条记录，`src/compile/src/gir/builder_control.cpp:2505-2507` 写 `arm.value`）；循环那条路是**一张版本表**（`carriedVersions_[variable] = joinNode` 在 `src/compile/src/gir/builder_control.cpp:2622`，`carriedVersions_[carried[j].cell] = value` 在 `:2893`）。循环携带的是**每个被写的 `var` 各一个状态**（`src/compile/src/gir/builder.h:1209-1220`），一个节点的值装不下"多个变量各一个值"。

**问题二：循环结束后谁读它。** 今天两条都只服务"读点在循环之后"：value 支路把名字重绑（`src/compile/src/gir/builder_control.cpp:2881-2882`），cell 支路把版本记进表并给 cell 记版本（`src/compile/src/gir/builder_control.cpp:2892-2893`）。而 `lb` 的 `r` **根本不是那个循环的携带状态**：体内那笔写经过一个分支，名字落进 `nestedWrites`，登记时被挡掉（`src/compile/src/gir/builder_control.cpp:3343-3346`）⇒ 一个"循环的值"都没算出来，唯一还站着的是那颗 LOOP 节点。

**问题三：两个降级一致不等于对。** 把 LOOP 当值时，SSA 降级与解释器（cell 降级跑出来的图）都打 `3`，而程序文本是 `2`——一致只是"两处共用同一个错"。今天 cell 降级打 `-1`，连那点一致都没有了（①的表）。

三条候选，各自要付什么（**本页不选**）：

| 候选 | 做什么 | 代价 |
| --- | --- | --- |
| A | 让区域节点按变量交出**一张版本表**，不再只交出单值：`attachRegionStatement` 的 `versionOf` 一栏（`src/compile/src/gir/builder_control.cpp:2741-2746`；分支在 `:2661-2669` 传 JOIN，循环在 `:2822` 空着）与 `mergeArmVariables` 的契约（`src/compile/src/gir/builder_control.cpp:2710-2739`）要同时容纳"一臂一值"（JOIN）与"一臂多值"（LOOP 的每个状态） | 这条契约是分支与循环**共用**的；`ArmBuild::Touched` 每变量只留一个 `writerAfter`（`src/compile/src/gir/builder.h:1385-1390`），要回答"某一轮没写时交出什么" |
| B | 在体内那笔写被并进外层的地方（`src/compile/src/gir/builder_control.cpp:2734` 现在记的是整颗 LOOP）改成按变量记状态 | 体臂 `touched` 的键是体里那个 **port**（`src/compile/src/gir/builder_operator_writes.cpp:673-680` 把名字解析到 port，`src/compile/src/gir/builder_control.cpp:2715-2729` 按 `touched` 记写），而 port→外层变量、状态序号都要等状态表收齐才知道（`src/compile/src/gir/builder_control.cpp:3357`、`:3399`）⇒ 建图次序要倒过来 |
| C | 在**读点**把"循环这个版本"解成它的状态分量（版本表 `src/compile/src/gir/builder_control.cpp:2622`、`:2893` 之外，再留一份"循环→状态"的索引） | 状态表今天只活在构建期（`src/compile/src/gir/builder.h:1209-1220`），留到构建之后就是**同一件事的第二份记录**；冲击面是"任何在循环里写过的 `var`" |

## ④ 什么样的程序会踩到（三条同时成立）

1. `var` 在循环体里被写 —— 那笔写走 `loopStateAssignmentOf`（`src/compile/src/gir/builder_operator_writes.cpp:649`），它只记 `loopStateWrites_`，不记版本（同函数体内没有 `setModifier`）。
2. 那个循环写在某个分支臂里 —— 臂结束时 `finish` 用 `modifierOf` 决定这一臂写了什么（`src/compile/src/gir/builder_control.cpp:1051-1058`）。
3. 臂外读这个 `var` —— 携带扫描决定那个读点拿到什么（`src/compile/src/gir/builder_control.cpp:2465-2515`）。

体内那笔写**直接**写时，`var` 会成循环的携带状态（`src/compile/src/gir/builder_control.cpp:3343-3346` 那道门）并交出值（`src/compile/src/gir/builder_control.cpp:2892-2893`）；体内那笔写**经过分支**时，名字进 `nestedWrites`、不登记状态（同一处 `:3343-3346`），于是只剩 LOOP 自己代表这次写。同一 tip 上四个形状的对照：

| 形状 | 体内怎么写 | 读数 | 文本 |
| --- | --- | --- | --- |
| 循环是臂最后一句（`last`） | 直接写 | `2` | `2` |
| 臂里循环之后再读（`read`） | 直接写 | `2` | `2` |
| 同一循环在函数顶层（`top`） | 直接写 | `2` | `2` |
| 体内那笔写经分支（`lb`） | 经分支 | `-1` | `2` |

## ⑤ 已经落地的两处与本卡的边界

- `Join` 是值本身：`writerKind == Join` 取节点自己（`src/compile/src/gir/builder_control.cpp:2501-2507`），形状是"臂里再写一个分支"（`arm_nested` 那两条：`test/plans/feat/compile/ssa_lowering.plan.toml:101`、`:112`）。
- 循环携带的值交给外层臂：cell 支路给 cell 记版本（`src/compile/src/gir/builder_control.cpp:2892-2893`），扫描读"类型就是 `var` 值类型的写者"（`:2497-2504`），`last` 于是答出 `2`。
- 本卡这条**没有动**：`Loop` 仍被排除（`src/compile/src/gir/builder_control.cpp:2501-2504`），所以 `lb` 答 `-1` 而不是 `3`——`-1` 是"已知的错"，`3` 是"新造的错"。

## 交接两句

1. 重犯的形状只有一个：把 `writerKind == Loop` 也放进 `writerIsTheValue`（`src/compile/src/gir/builder_control.cpp:2501-2504`）。读数会从 `-1` 变成 `3`，而文本是 `2`；两个降级都打 `3` 也不改变这一点。
2. 判这条修没修，只看程序文本那一行（`0 2`）与本页④那张对照表；`lb` 的 `-1` 与 `3` 都不是它的判据。