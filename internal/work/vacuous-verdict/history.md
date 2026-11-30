# vacuous-verdict

## 2026-11-30T16:05+08:00 立项（`lane-parked-rebase` 顺手发现）

`test/plans/feat/compile/var.plan.toml` 里既有的 `var.loop_carry_append_copies_verdict`，正则 `^COPIES .* updates … copied 0$` **会被 `__root__` 那行满足**（`updates 0 … copied 0`）⇒ **一个什么都不改的程序也能过**。这是"断言空过"（假绿），比缺用例更危险：它让一条本该守着"确实是循环态形式"的检查失去意义。

`lane-parked-rebase` 新加的两条按 `main` 图整行钉死（`^COPIES main updates 1 … copied 1$` / `… by-count 1 … copied 0$`），本事项把既有那条也改成同样形状，并补"改坏会红"的反面读数。

**同类风险**：凡是 `.*` 跨到别的图行的正则、或只钉"某行里有某词"的期望，都要问一句"有没有另一行天然满足它"。
