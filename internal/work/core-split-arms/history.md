# core-split-arms


## 22:45 事项建立

- 由 `dm/core-split-arms@52b65e481b` 派生：按臂拆图（split arms）要在求导与解释执行上等价。
- 判据：`scripts/autodiff-parity.mjs` 全 **144 例 `different` 必须为 0**；快层全后端 + `feat/linear`、`feat/para`；读数头写 `reading tree = merge of 52b65e481b onto <尖>`；落地后由晋级整层核对，新红二分到那一笔，两小时修不好 `revert -m 1`。

## 23:45 并入 `core-transforms`，不单独落

- 决策者 `D-1202-311`：`dm/core-split-arms` 已**整枝并进 `dm/core-transforms`**（作者 `dev-transforms-2` 在 `08b5591e12` 合入，现尖 `75cef4a996`）⇒ **不再单独读、不单独解冲突、不单独落**，改**随 `core-transforms` 一起落**。
- 判据合并读：`core-transforms` 自己的判据 + 本事项的按臂拆分判据（**parity 144 例 `different` 必须 0**、快层全后端、`feat/linear`、`feat/para`）。
- 单独读那条已停：`52b65e481b` 与当尖 `ac2c7bdaf5` 有 18 个冲突（与 `brch` 那 16 个同源，kinds 那车动过 `node_kind_table.h` 等）；已得快层 `total 7493 / pass 7466 / fail 6`（`boundaries.agir`、`boundaries.argir`、`frontend.ast_record_changed`、`b4_sieve`、`node_ports.branch_and_gate` 在基 `a9978eae94` 上就红 ⇒ 尖面；`benchmarks.rq3.refusal_nested_if_recursion` 待合并后那趟判）只作**并入前旁证**，不出判词。
- 状态：**随 `core-transforms` 落地**。
