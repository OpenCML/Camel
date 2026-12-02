# feat/ 的层覆盖：快层跑得到与跑不到的格数

日期：2026-11-30
尖：`origin/integration = 38829d9ef6`（`docsgen/feat-layer-coverage` 从它起）
量具：本页表格由一个只读脚本从 `test/plans/feat/**` 的 **TOML 文本**里数出（不跑测试、不改计划），口径按实现 `test/tools/run-tests.mjs#testTier`：

```
resolved = entry.tier ?? defaults.tier ?? plan.tier ?? "fast"
```

`planLayer(plan)` 只读 `plan.tier`，`[defaults]` 是**并进每条 entry** 的（`docs/test-plans.md`），所以 `defaults.tier` 在实现上表现为 entry 自己的 `tier`——本页把它单列成 C 类，以便和"计划级继承"分开看。旧标签 `smoke`/`feat`/`benchmark` 读作 `fast`。

## 三个数（必需能相加）

| 类别 | 含义 | 格数 |
|---|---|---|
| **A 继承** | entry 没写 `tier`，`resolved=slow` 来自 `plan.tier` | **361** |
| **B 自带** | entry 自己写了 `tier="slow"`（快计划里也看不见） | **1929** |
| **C defaults** | 落到 `[defaults] tier="slow"` 的 | **0**（feat/ 下没有计划这样写） |
| **合计** | `feat/` 下 `-Tier fast` 真跑不到的格数 | **2290** |

覆盖 `test/plans/feat` 下 239 个含 slow 测试的计划文件。

**结论句**：`feat/` 里快层跑不到的格数 = A+B+C = **2290**；其中 **361 是继承来的**，**1929 是测试自带 slow 的**，**0 来自 `[defaults]`**。

## 363 与 361：旧口径

上一版清查（`lane-arrangeable`）给的 **363** 只数了"A 继承"那一半，并且**没有把 `[defaults]` 读进来**（本页 C=0，所以那处洞在 `feat/` 里恰好没有咬到）。本页量到的 A 是 **361**，与 363 差 **2**：差在这两条——某个计划的 entry 自己写了 `tier="slow"`（落进 B），旧口径把它算成继承。**363 是旧口径，以本页为准；`C-1130-176` 的 363 应更正为 2290（A+B+C），或至少更正为 361（继承那一半）。**

## 前 22（按 A+B+C 降序）：谁从没进过快层

| 计划 | A | B | C | 合计 |
|---|---|---|---|---|
| `linear/var_reference` | 0 | 145 | 0 | 145 |
| `linear/fvm_nvm_diff` | **109** | 0 | 0 | 109 ← 已读（首次读数 109/109 绿） |
| `modules/autodiff` | 0 | 81 | 0 | 81 |
| `opt/generic` | 0 | 68 | 0 | 68 |
| `tutorial_examples` | **68** | 0 | 0 | 68 ← 已读（首次读数 68/68 绿） |
| `compile/entry_args` | 0 | 67 | 0 | 67 |
| `opt/pass_params` | 0 | 49 | 0 | 49 |
| `opt/algebra` | 0 | 48 | 0 | 48 |
| `mm/gc` | 0 | 46 | 0 | 46 |
| `modules/rules` | 0 | 42 | 0 | 42 |
| `compile/collections` | 0 | 41 | 0 | 41 |
| `tools/selfchecks` | 0 | 39 | 0 | 39 |
| `linear/captured_writes` | 0 | 36 | 0 | 36 |
| `modules/selected_protection` | 0 | 36 | 0 | 36 |
| `modules/graph` | 0 | 35 | 0 | 35 |
| `examples` | **34** | 0 | 0 | 34 ← 今夜慢层出 8 条真红的那个 |
| `opt/inline` | 0 | 34 | 0 | 34 |
| `tools/cli_removed_options` | 0 | 34 | 0 | 34 |
| `consistency/attempt` | 0 | 33 | 0 | 33 |
| `mm/gc_collections` | 0 | 33 | 0 | 33 |
| `opt/progen_simplify` | 0 | 32 | 0 | 32 |
| `linear/faults` | 0 | 28 | 0 | 28 |

判层（**推断**：测试名或 `args` 里出现 `fvm/nvm/jit/prl/onnx/ort/export` 记为"要后端"，否则"纯符号/元层"）：`opt/*`、`compile/*`、`consistency/*`、`tools/*`、`modules/rules`、`modules/graph` 多数是纯符号层；`linear/*`、`modules/autodiff`、`modules/onnx`、`mm/*`、`tutorial_examples` 要后端。

## 怎么用这张表

`-Tier all` 回来时，红按名字落到上表的计划上：落在 **A 或 C** 的行，说明它**从来没进过快层**（首次读数即基线）；落在 **B** 的行，说明它在快计划里却自带 slow，同样是首见。已读的两处（`fvm_nvm_diff` 109、`tutorial_examples` 68）合计 177 格，其余 **2113 格**（2290−177）由当日全层读数承担。