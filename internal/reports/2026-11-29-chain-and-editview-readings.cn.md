# 读数批：`compile.chain` 一条、`probe.editview` 整 plan（**只有一条红**）

**性质**：只读读数（构建机上两次 run，`Jobs 1` / `Jobs 2`），未改 `src/`、未改 plan。探针与临时计划已删。

## 为什么挑这几条

按你的优先序：**① `compile.chain`**（一跑就知道"修在未合枝"还是"还没修"）；**② `probe.editview` 剩下没定性的**。
两条都能**一次运行定类**，所以直接跑，不报清单。

## 1. `compile.chain`：4 条里只有 1 条红

**整 plan 单跑原文**（`-Plan test/plans/feat/compile/chain.plan.toml -Jobs 1`）：

```
[PASS] sync.pure_call_is_arranged_freely                    154.93 ms
[FAIL] sync.pure_call_has_no_edge_to_the_statement_beside_it 149.71 ms
[INFO] expected exit 0, got exit 1
[PASS] sync.effect_call_stays_on_the_chain                  152.72 ms
[PASS] sync.faulting_call_stays_on_the_chain                146.39 ms
[SUMMARY] total: 4, pass: 3, fail: 1
```

- **plan**：`test/plans/feat/compile/chain.plan.toml:58`。
- **判类**：**缺功能（还没修，本树上）**——`expected exit 0, got exit 1` 说明它仍然被拒；不是"记录红"（同 plan 另外三条全绿，没有 pin 波动），也不是量具（150 ms 量级，远未触余量）。
- **在 develop 上也成立吗**：**未量**；本树上成立。
- **会不会自己消失**：**不会**——要等把 `b595645f4d`（`lane/each-region-live`）合入；`merge-base --is-ancestor b595645f4d d01c5769b8` 已判 **1**（不是祖先），所以本树没有它。
- **下一层取证**（若有人要修）：这一条具体的 stderr 诊断原文，需再跑一次取 `[stderr]`。

## 2. `probe.editview`：**21 条里只有 `sec2_log` 一条红**

**整 plan 单跑**：20 个 `[PASS]`，唯一 `[FAIL] editview.sec2_log 75.73 ms`
（含 `sec2_fold`、`sec2_count`、`sec12_step`、`sec12_escape`、`root_handle_in_gir` 等全部 PASS）。

⇒ **"挑 2 条 editview 剩下没定性的"这个前提不成立**：剩下**没有第二条红**，只有 `sec2_log` 一条，
而它已由 `lane-editview-a` 定过（`internal/reports/two-signatures-for-one-inline.md` 末节，`bc03f7caf8`：
产品侧 `src/stdlib/graph.cml#inline` 两处两形参 `(at: Node, fn: G) => Node`，设计页写三实参
`inline(at, fn, args...)` ⇒ **设计页与实现不一致**，且 `202db467e8` 曾把 `known_fail` 当"已修"删掉）。
**本页只引那一页，不另判。**

- **会不会自己消失**：**要等某笔改动**——要么设计页改成两形参，要么 `inline` 加上三实参形；`known_fail` 已被误删，所以它不会自己转绿。

## 3-4. 两个空位：候选蒸发，不硬凑

原计划的两条 editview 只剩一条（见上）。为避免"为凑 4 条去重复已定性的"（你的硬要求），**这两格留空**，
并给出**下一批两个可一次定死的候选**：

| 候选 | 一次运行定什么 | 备注 |
|---|---|---|
| `fusion_group.profile.none` | 它那条 `FAIL` 行的原文（是否同族 pin/量具） | 上一轮挂在合并位等读数 |
| `rename_identity`（`message` 文本那条） | `test/cases/modules/rename/identity.mjs:44` 的 `message` 是否与期望一字不差 | 同上 |

**没有这两条的读数，就不给判类**——不猜。

## 附：`stream` 那条的改判理由（按你的要求写进页）

`[INFO] used 5960 ms of CPU against a 20000 ms timeout, below the 4x margin` ⇒ **"时限余量口径"**，**改法在门（元层）**，不在 `src/`。