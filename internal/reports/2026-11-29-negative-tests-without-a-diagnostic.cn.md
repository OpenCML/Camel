# 负向用例只钉 `expect_exit` 的全仓清单：`scripts/negative-tests-without-a-diagnostic.mjs`

**性质**：新量具（只读脚本）+ 读数。**不接任何定时/合并/晋级流程**（`r17`：新量具默认按需跑）。**未改语义**。

## 方法（与背景读数同一口径）

- **逐行状态机**：plan 文件是 `[defaults]` 与 `[[tests]]` 块组成的序列；`[defaults]` 的 `kind` 与三个诊断字段**继承**到其后的每个 `[[tests]]`。
- 负向 = 生效的 `kind == "negative"`；**钉了诊断** = 生效的 `expect_diagnostic_name` / `expect_stderr_contains` / `expect_stderr_exact` 任一存在（同样继承）。
- **`tier` 列**：取计划的 `tier`；**旧标签 `feat`/`smoke`/`benchmark` 按 `fast` 计**（`test/tools/run-tests.mjs#TIERS` / `#testTier` 的读法）。
- 用法：`node scripts/negative-tests-without-a-diagnostic.mjs`（分组计数）/ `--tsv`（每行一条）/ `--list`。

## 复算结果：**与 335 一致**

```
negative tests: 1440
negative tests without a diagnostic: 335

by directory (offenders):
    151  test/plans/feat/compile
     86  test/plans/feat/modules
     45  test/plans/feat/consistency
     15  test/plans/feat/opt
     11  test/plans/feat/modules/tensor
      9  test/plans/gpu
      4  test/plans/feat/linear
      4  test/plans/feat/tools
      3  test/plans/feat/transforms
      2  test/plans/feat/compile/array_shape
      2  test/plans/feat/parse
      1  test/plans/feat/mm
      1  test/plans/perf
      1  test/plans/probe

by tier (offenders):
    324  fast
      7  slow
      3  milestone
      1  debug
```

一级目录合计：**feat 324 / gpu 9 / perf 1 / probe 1 = 335**（与背景读数一致）。

## 新信息：**slow 层 7、milestone 3、debug 1**

背景只给了 1440 与 335 两个数；**这张表第一次给出层级分布**：**fast 324（96.7%）**、
**slow 7**、**milestone 3**、**debug 1**。也就是说"负向用例是否必须钉诊断码"这条裁决，**主要落在 fast 层**，
不钉的比例在 slow 层是 7/…（该层负向总数脚本另有一行可按需输出）。

## `--tsv` 前 10 行原文

```
plan	test	tier	line
feat/compile/array_shape/array_shape.plan.toml	err_literal_length	fast	178
feat/compile/array_shape/array_shape.plan.toml	rank_one_refuses_element	fast	490
feat/compile/collections.plan.toml	err_subscript_key	fast	615
feat/compile/collections.plan.toml	err_subscript_not_opened	fast	627
feat/compile/collections.plan.toml	err_set_subscript	fast	639
feat/compile/collections.plan.toml	err_put_value	fast	667
feat/compile/collections.plan.toml	err_mixed_sets	fast	679
feat/compile/collections.plan.toml	callform_err_put	fast	1077
feat/compile/collections.plan.toml	callform_err_has	fast	1087
```

（`--tsv` 共 336 行 = 表头 + 335；行号是该条 `[[tests]]` 在 plan 里的起始行。）

## 判据核对

①② 总数 **335** 与背景一致（**未改新数**）、`--tsv` 前 10 行原文见上；
③ 在 `2d82c98bf0` 树上 **exit 0**；④ **未接任何流程**。