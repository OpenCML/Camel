# refusal-scope

## 2026-11-30T15:42+08:00 立项（`lane-arrangeable` 的读数，我裁 (C)）

`297f59bec6`「a write inside a loop whose own value is used keeps its refusal」的判据是"**写**点跨过表达式位置的 `LOOP` 就拒"，**范围过宽**：靠"循环体里写、头顶端口带回"正常工作的形状也被拒。

`--changed` 读数（tip `accd7a299e`，基 `origin/integration`）：
```
[SUMMARY] total: 4959, pass: 4946, fail: 5, skip: 7, known failures: 1
[FAIL] var.loop_carry_nested                                   39.05 ms   ← 新
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm      116.13 ms   ← 既有
[FAIL] transpose_loop_escape.int_is_a_zero_tangent_space.nvm  220.62 ms   ← 既有
[FAIL] probe.max_reverse.nvm                                  197.13 ms   ← 新
[FAIL] probe.avg_reverse.nvm                                  195.33 ms   ← 新
```
上一轮（`7141395ac8`，基 `3220b4c92c`）是 `2532 / 3 红`，只有 fannkuch + 两条 transpose ⇒ 这三条是 `297f59bec6` 新引入的。

**裁定 (C)**：不 revert、不再猜一版——把枝 `reset` 到起枝点 `3220b4c92c` 后**只保留 `d8fe710e07` 一笔**（multi-exit 的 `join` 承载主体，判据绿），摘掉 `297f59bec6`（过宽）、`accd7a299e`（紧随的期望更新）、`7141395ac8`（AST 快照——铁律 31 明禁的生成物快照，归车尾记录枝）。fannkuch 四条期望若依赖被摘那笔，退回原样（回到 `Unresolved reference` 已知红）。

**本事项要做**：把条件收窄成"仅当该名字在**外层**还要被读/写"一类更窄的形状；判据见 `item.toml`。
