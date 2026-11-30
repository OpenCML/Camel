# 2026-11-29 「SSA 7/7 超时」的七格重建

**这一页不是七条读数，是一条。** 那七个超时是**一个探针计划的七格**（三个程序 × 降法 × 后端），
不是七个程序；它们的归因是**主机负载**，不是 SSA 改动——同一棵树十分钟前同样七格还有 **4 过 3 败**，
每条都带诊断、都在 125 ms 内回来。真读数只有 run 2 那三条 `breaks the branch-arm invariant`。

## 一、七个超时是哪七格

计划：`test/plans/probe/ssa-path-write/arm_in_loop.plan.toml`（`tier = "fast"`，四个 `[[tests]]`，
按 `backends` 展开成七格）。计划与用例都在**未合枝** `lane/ssa-path-write @ d36a4a5954`（基 `65e5af6fc4`）。

| # | 用例名 | 程序 | 命令行 |
|---|---|---|---|
| 1 | `ssa_path_write.arm_in_loop.legacy.nvm` | `test/cases/probe/ssa-path-write/arm_in_loop.cml` | `camel --lowering legacy arm_in_loop.cml nvm` |
| 2 | `ssa_path_write.arm_in_loop.legacy.fvm` | 同上 | `camel --lowering legacy arm_in_loop.cml fvm` |
| 3 | `ssa_path_write.arm_in_loop.ssa.nvm` | 同上 | `camel --lowering ssa arm_in_loop.cml nvm` |
| 4 | `ssa_path_write.arm_in_loop.ssa.fvm` | 同上 | `camel --lowering ssa arm_in_loop.cml fvm` |
| 5 | `ssa_path_write.arm_in_loop_plain.legacy.nvm` | `test/cases/probe/ssa-path-write/arm_in_loop_plain.cml` | `camel --lowering legacy arm_in_loop_plain.cml nvm` |
| 6 | `ssa_path_write.arm_in_loop_plain.legacy.fvm` | 同上 | `camel --lowering legacy arm_in_loop_plain.cml fvm` |
| 7 | `ssa_path_write.arm_in_loop_plain.ssa.nvm` | 同上 | `camel --lowering ssa arm_in_loop_plain.cml nvm` |

命令行按计划的 `args` 原样写：`["--lowering", "<legacy\|ssa>", "${case}", "${backend}"]` ——
`--lowering` 在目标文件**之前**（与日志开关同一位置规则）。每格 `timeout_ms = 20000`；
超时后 runner 复跑一趟，复跑给 40 s。

## 二、四次跑的读数（同一计划、同一棵树）

| run | 起跑 | provenance（尖 / 二进制） | load 前 → 后（1m） | SUMMARY |
|---|---|---|---|---|
| 1 | 19:04:47 | — | 22.48 → 21.19 | `total: 4, pass: 2, fail: 2` |
| 2 | 19:06:08 | `tip (dirty: 3 files)` / `binary built 19:05:51` | 21.38 → 24.50 | `total: 7, pass: 4, fail: 3` |
| 3 | 19:16:53 | `tip (dirty: 1 files)` / `binary built 19:09:44` | 30.71 → 32.18 | `total: 7, pass: 0, fail: 7, timed out: 7, re-run: 7, re-run passed: 0` |
| 4 | 19:24:33 | — | 30.88 → 69.68 | 同上 |
| 6 | 20:21:23 | `d36a4a5954` / `binary built 19:09:44`（`-NoBuild`，二进制早于尖） | 35.61 → 60.21 | 同上 |

run 1 只有四格，是因为那时计划里还没有 `arm_in_loop_plain` 两个用例（第二个提交 19:06 才加）——
四格是 `arm_in_loop` 的两个降法 × 两个后端。

**分界线在 19:06 与 19:16 之间，而那十分钟里没有改 SSA。** load 1m 从 21.38 升到 30.71，中间还叠着
四笔别人的 plan（run 6 的 `HOST_OVERLAP` 列了 `38644`、`65640`、`20616`、`63444` 等）。七格的 wall
是 `420.6 s`，正好是 `7 × (20 s 第一趟 + 40 s 复跑)`，且 `[CPU] 0/7 case(s) carry the CPU time`——
每格都把两趟超时烧满，没有一格给出部分输出。

## 三、七格的读数原文（run 6，`20261129_202123_41432_5lk0`）

七格逐条都是这两行形状（只列首格，其余六格的差别只有用例名、程序与预期 stdout）：

```
[FAIL] ssa_path_write.arm_in_loop.legacy.nvm timed out on the first pass and again on re-run (load 48.59 38.96 38.02 (1m/5m/15m))
    [INFO] expected exit 0, got timeout after 40000 ms
    [INFO] expect_stdout differs: first difference at offset 0 (expected 14 chars, got 0 chars): expected "a = 20 21 2 3\n", got ""
    [stdout] (empty)
    [stderr] (arm_in_loop)/home/zjwei/camel-work/bang-suffix/test/cases/probe/ssa-path-write/arm_in_loop.cml:15:11: [Warn]: The value this assignment stores is never read. An assignment stores a value for whatever reads the variable afterwards, and noth...
```

`arm_in_loop_plain` 三格预期 `40\n`（`expected 3 chars, got 0 chars`），其余相同。
stderr 那一行是**编译期的警告**，不是错误：进程把警告打出来之后没有下文——两趟都被超时杀掉。

## 四、这七格的真读数在 run 2（19:06，全部 <125 ms）

`legacy` 四格全过；`ssa` 三格是**同一条**内部错误，两处节点号不同：

```
[FAIL] ssa_path_write.arm_in_loop.ssa.nvm                   123.62 ms
    [INFO] expected exit 0, got exit 1
    [stderr] camel: internal error: Runtime graph 'main' breaks the branch-arm invariant: OPER 30 (:op/set_index) runs between BRCH 24 and its JOIN 23 and belongs to two arms, 0 and 1: it would run only when arm 0 is taken, and arm 1 reads it (see docs/...
    [stderr] This is a defect of the compiler, not an error of the program. No shape the program can write reaches it.
[FAIL] ssa_path_write.arm_in_loop_plain.ssa.nvm              84.39 ms
    [INFO] expected exit 0, got exit 1
    [stderr] camel: internal error: Runtime graph 'main' breaks the branch-arm invariant: OPER 18 (:op/add_l) runs between BRCH 16 and its JOIN 15 and belongs to two arms, 0 and 1: it would run ...
```

（日志的 `[stderr]` 行按宽度截断，上面的 `...` 是日志里的，不是我删的。）
这两条正是 `lane/ssa-path-write` 的第二个提交记下的那条红：**臂的值在分支的 JOIN 之后才建出来，
于是它站在 BRCH 与 JOIN 之间、被另一个臂读到**——与「经路径写」无关（plain 变体同症）。

## 五、两个程序的原文

`test/cases/probe/ssa-path-write/arm_in_loop.cml`（`a = 20 21 2 3`：`t=0`、`2` 走 then 臂，
所以 `a[0]` 加十两次；`t=1` 走 else 臂，`a[1]` 加二十一次）：

```camel
func main() sync {
    var a: int[] = 0 .. 4
    var t = 0
    loop tick = 0 while t < 3 do {
        if t % 2 == 0 then {
            a[0] = a[0] + 10
        } else {
            a[1] = a[1] + 20
        }
        t = t + 1
        tick + 1
    }
    'a = {} {} {} {}'->format<a[0], a[1], a[2], a[3]>->println
}
```

`test/cases/probe/ssa-path-write/arm_in_loop_plain.cml`（同形状，写的是整个 `var`，预期 `40`）：

```camel
func main() sync {
    var s = 0
    var t = 0
    loop tick = 0 while t < 3 do {
        if t % 2 == 0 then {
            s = s + 10
        } else {
            s = s + 20
        }
        t = t + 1
        tick + 1
    }
    println(s)
}
```

## 六、复跑要什么

- **树**：`lane/ssa-path-write @ d36a4a5954`（未合，基 `65e5af6fc4`）。计划与用例只在这条枝上。
- **必须构建**：`d36a4a5954` 从未被一个由它构建的二进制量过——run 6 是 `-NoBuild`，二进制
  `19:09:44` 早于那个提交（提交时间 `19:24`）。所以那次「7/7 超时」**没有覆盖最后一笔改动**。
- **命令**：`camel --lowering legacy|ssa <case>.cml nvm|fvm`，`timeout 20 s`；容器里请给每格至少
  40 s（runner 复跑一趟是 40 s），或直接用计划 `node scripts/test.js test/plans/probe/ssa-path-write/arm_in_loop.plan.toml`。
- **期望**：`legacy` 四格 `a = 20 21 2 3` / `40`；`ssa` 四格今天应复现第四节那条 branch-arm 内部错误
  （若超时，先看 load——19:16 之后的三次全超时都是 load 30 以上）。

## 七、判词

**「7/7 超时」这一列不能当七条读数用。** 它把「主机忙」记成了「SSA 七格都坏」，
而其中四格属于 `legacy` 降法——那条路这个提交碰不到。这一条红真正的读数是 run 2 的三条
`breaks the branch-arm invariant`；超时那三次只是把同一条红埋进了 420 s 的 wall 里。
