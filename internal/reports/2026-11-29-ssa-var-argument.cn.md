# 2026-11-29 SSA 切口第二类：`var` 实参（写回当返回值）

本页记 SSA 切口三件中第二件（`var` 递给会写它的 `var` 形参）的实现与读数。判据只认一件事：
`fannkuch_v1_original --arg n=7 --lowering ssa` 里 `:49:9` 那句「`does not handle a `var` handed to a
call that writes it through its `var` parameter yet`」不再出现，程序继续走到 `:53/:54/:55` 的
`LoopCarried` 三条（那三条仍应在，属下一件）。

## 一、取到的形状

设计原则 3.5（`docs/design-principles.cn.md:196`）说 `var` 形参是「传入值、传回新值」：`f(x)` 而
形参是 `var y`，等于 `x = f'(x)`，`f'` 多返回 `y` 的最终值；`:163` 说 `var` 形参的最终值就是一个
返回值。按这句话，名字不必有格：

- 调用点把名字当前的值放进**只为这一次调用造的格**（`newVariable`，`:var/new`），把这格交给
  被调用方（`Builder::varArgumentCellOf`）；
- 名字下一次被用（读、写、路径写）时，从这格里读回（`readVariable`，`:var/get`），把那值登记成
  名字的下一版（`Builder::flushVarArgumentWriteBack`：`ssa_.rebind`，不在分支臂里时
  `noteLoopStateWrite`）。

这不给声明造格，也不动 `materializeCell`：`ssa_lowering.h` 说 SSA 降级「一个格都不造」，边界上
造的格是调用边界的装置（与图自己的 `var` 形参、捕获、`:var/take` 同类）。

五处改动：

- `builder.h`：`VarArgumentWriteBack`、`varArgumentWriteBack_`（按声明记未取回的写回）、
  `varArgumentCells_`（为调用造的格）、`varArgumentCellOf`、`flushVarArgumentWriteBack`；
  `argumentMayWriteBack` 多一个 `definite` 出参，回答「这个位置的 `var` 是签名读得出来的」。
- `builder_ssa.cpp`：两个新函数；扫描里 `:218` 那段原先一律拒绝的分支改成「签名说得出是 `var`
  且本次降级是 SSA」时不拒绝（`definite && lowering_ == LoweringMode::Ssa`）。**这一条是必须
  的**：扫描的答案同时给格路径的「第一刀」用，无条件放开会把格路径上的 `var` 也变成值，
  于是 `let` 才该得的 `ImmutablePassedToVarParam` 会打在 `var` 上（本轮踩到过，见第四节）。
- `builder_call.cpp`：参数循环里，`takesVariable && !isAssignment && 实参是 DREF` 且名字在
  `ssa_` 里时，把交给调用的节点换成 `varArgumentCellOf(entry, ssa_.valueOf(entry))`；随后
  `passArgument` 对这类实参跳过「不可变」与 `requireMutableArgument` 两条检查（格是调用的，
  不是声明的，规则问的是名字的绑定）。
- `builder_expr.cpp`：读的收口处（`nodeAt(name)` 之后）先 flush，再**重取**绑定（flush 改的正是
  这条绑定）。
- `builder_operator_writes.cpp`：`ssaAssignmentOf` 取绑定之后、`pathAssignmentOf` 取 `ssaTarget`
  之后各 flush 一次，写从被调用方留下的版本起算。

## 二、读数原文

探针 `test/plans/probe/ssa-path-write/path_write_check.plan.toml`（`-Jobs 4 -NoBuild
-AllowStale`，tip 含本轮改动）：

```
[PASS] ssa_path_write.arr_rmw.legacy.nvm                     95.38 ms
[PASS] ssa_path_write.arr_rmw.ssa.nvm                        96.83 ms
[FAIL] ssa_path_write.fannkuch.ssa.nvm                       81.64 ms
[PASS] ssa_path_write.two_writes_in_arm.nvm                  86.77 ms
[PASS] ssa_path_write.var_argument.legacy.nvm                65.32 ms
[PASS] ssa_path_write.var_argument.ssa.nvm                   65.68 ms

[SUMMARY] total: 6, pass: 5, fail: 1
```

`fannkuch.ssa` 那一格是「本件要做成什么」的预期格（第二件做完也不该绿，墙在 `LoopCarried`），
它的读数就是下面第三节的墙。

新用例 `test/cases/probe/ssa-path-write/var_argument.cml`：

```
func bump(var c: int) => int sync {
    c = c + 1
    return c
}

func main() sync {
    var a = 1
    println(bump(a))
    println(a)
}
```

两条降级都印 `2` 和 `2`：被调用方印出它拿到的返回值，调用方读回自己的名字。

## 三、墙：`LoopCarried`

`fannkuch_v1_original --arg n=7 --lowering ssa` 现在的诊断原文（`ssa_lowering.plan.toml` 的
`fannkuch.not_lowered` 已按此重钉：行 53、列 9）：

```
fannkuch_v1_original.cml:53:9: [Error]: --lowering ssa does not handle a loop-carried `var` yet: the `var` nperm
fannkuch_v1_original.cml:54:9: [Error]: --lowering ssa does not handle a loop-carried `var` yet: the `var` flips
fannkuch_v1_original.cml:55:9: [Error]: --lowering ssa does not handle a loop-carried `var` yet: the `var` checksum
```

（上面三行是运行器打印的原文，日志在这里按宽度截断，句子后面还有总则那半句。）

`:49` 的实参那句没有了，`perm` 也不再出现在 `Unresolved reference` 里（它现在整条是值：声明、路径写、
递给 `count_flips` 并取回）。下一件是 `LoopCarried` 的三个名字：`nperm`/`flips`/`checksum`。

## 四、两条记录

1. **PowerShell 会吃掉提交信息里的反引号**。用 here-string 写 `var` 这类带反引号的词，提交主题里
   会落下一个垂直制表符（本轮发生过一次：`probe: a branch whose arms write two <VT>ars…`）。
   之后一律 `-F <file>` 从文件读提交信息写字，或写主题时干脆避开反引号。
2. **早先三条 cherry-pick 的主题里带括号的那句话已过期**：`ecabc122ba`（arm 交给 JOIN）、
   `a11e54aa1b`（`the arm's account inside a loop body is recorded as a red, not fixed`）、
   `91e8a99853`（`a loop head carries the arm's JOIN, not the arm's own value (unverified reading)`）。
   那两句括号写的是当时那一刻的读数状态；后来的读取（`8d6ab90029` 的 JOIN 元组、
   `f6dc8596cd` 的臂内两写探针）已经把它们都坐实了。**旧主题不改写**（历史不动），
   **以这些后续提交和本页的读数为准**。

## 五、为什么不是「给声明造格」

最省事的做法是调用点 `materializeCell(version)`：名字从此走格路径，被调用方写的就是它。但那等于
在 SSA 降级里**偷偷把程序的一段降回格路径**，且名字一旦有了格就不再是值，后面 `LoopCarried` 那
一类要的「值在循环头上转」正好被它挡死。本件的做法让名字始终是值，格只在调用边界上存在一次、读回
后即弃。
