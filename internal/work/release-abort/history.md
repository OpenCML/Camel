# release-abort

## 2026-12-01 立项（冻结前只立账面，冻结后做）

**读数（`D:\Temp\task658-baseline.log`，tip `8195ade7b2`，`-Tier all -Backends all -Jobs 6`）**：`modules.autodiff/grad_captured_var_written.macro.opt` → `SIGABRT (rc=134)`，`meta.json signal=SIGABRT`；判词原文 `Camel Invariant Violation: Location ../src/stdlib/state/module.cpp(106), function boxOf(ArgsView &, size_t)`。

**为什么单独立项**：它不是"Debug 断言被编掉、Release 静默继续"那一类（那种是**静默**），也不是"OOM 报错之后崩"（`capacity.fold_clone_limit` 那种）——它是 **Release 里真的 abort**，第三种形态。它**在旧基线里**（不是今天新增），但形状值得单列，冻结夜读数里要单列一行。

**不做的事**：冻结前不派修（不占格子）；不许把它当成"Debug 专项"的一部分——它是 Release 层的不变量违约。

## 2026-12-01 决策者 `D-1201-082 ②`：立项同意，冻结后做；**并写明这层关系**

**它不是一个孤立的 Release abort：它是"闭包读盒修复"带出来的那一条**——用例 `modules.autodiff/grad_captured_var_written`，即求导用例里"捕获的 `var` 被写"那个形状。事项里必须写清这层关系：读盒（reading box）修好之后，这条路径才走到 `state/module.cpp(106)` 的 `boxOf(ArgsView &, size_t)` 并违约。
⇒ 冻结后开工时，先读读盒修复那一笔，再判 `boxOf` 的前提是被调用方给错 `ArgsView`，还是 `boxOf` 自己的形状检查漏了。
