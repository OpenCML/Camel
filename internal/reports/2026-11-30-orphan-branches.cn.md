# 孤儿枝归位（`D-1130-364`）：17 条按旧事项名起的枝，归到哪个流

## 一、已归位：写进各 `internal/work/<事项>/item.toml` 的 `branches`

| 事项 | 新增的枝（未合入、仍在用） | 依据 |
|---|---|---|
| `commit-check` | `lane/block-identity`、`lane/edit-block-g`、`lane/editview-commit` | 编辑块 / 块身份 / 提交检查都属 `commit-check` 流 |
| `prl-parallel` | `lane/exec-plan-counters`、`lane/prl-fork-lifetime`、`lane/prl-map-fault-order` | `exec-plan-counters` 与 `prl-fork-lifetime` 修的是 `prl` 下的 `planOf`/`Frame` 与计数器；`prl-map-fault-order` 是 map 故障按下标取最小 |
| `pass-as-function` | `lane/module-ref`、`lane/onnx-append-reverse`、`lane/opt-array-share`、`lane/opt-inline-effect-chain`、`lane/opt-inline-rule-tag`、`lane/opt-inline-vjp-tag`、`lane/pass-as-function-tangent-arr` | 优化器三笔（`fold`/`cse`/`inline`）与 ONNX 导出 / 模块引用都落在"函数值 + 遍"这条流 |
| `cc-eval-readings` | `lane/cc-capture-table`、`lane/rq2-four-stage`、`lane/w7-crosslang` | 捕获表、RQ2 四段、W7 跨语言都是论文读数 |
| `misc` | `lane/misc-cmake-verify-deps`、`lane/misc-comment-traces` | `misc-` 前缀按旧规矩归 `misc` |
| `ssa` | `lane/ssa-loop-carried` | SSA 流 |
| `tools` | `lane/tools-vacuous-verdict`、`lane/vacuous-verdict` | 空判/`vacuous` 判词属工具 |
| `var-paths` | `lane/var-paths-field-root` | 路径/字段根 |

其余未合入的枝（`lane/devices-warning`、`lane/export-model-one-road`、`lane/find-race-lowering`、`lane/jit-exec-onto-invoke`、`lane/multi-exit-join`、`lane/native-decl-unloaded-badalloc`、`lane/case-threads`、`lane/docs-examples-self-contained`、`lane/e8-heldgraph`、`lane/opt-budget`、`lane/plan-fields-kind`、`lane/orta-capabilities-truth` 等）**原来就在**对应事项的 `branches` 里，未动。

决策者自己的 `dm/test-throughput-2`、`dm/bench-smoke` 归 `tools`（`fsh-dev`），随他下一次文档合并进 integration，**本文件不重复登记**。

## 二、已合入 integration、按"存档后删"判的枝（本轮只登记，未删）

判定方法：`git branch --merged origin/integration`（尖 `a067b27f1c`）。

```
lane/case-threads            lane/commit-check-note      lane/commit-walk
lane/function-value-signature lane/iv-block-commit       lane/misc-tensor-when-import
lane/pass-as-function-3b      lane/pass-as-function-step4 lane/slot-encoding-one-rule
lane/struct-keyed-access      lane/w11-ptq
```

它们的提交都在 integration 里，删枝不丢活。**删的动作留到收工后的清理**（铁律 12：删分支要等车道交回或明说不要；这些都已合入，属"明说不要"那一类，但要一次做、并留删除记录）。

**`lane/prl-stats-kind` 例外**：它当前指向 `a067b27f1c` 本身（**尚无提交**），是今晚"闸门前置车"（`prl_stats.plan.toml` 两行 `kind = "behavior"`）的落点，**不是孤儿**。

## 三、规矩：以后新枝按 `lane/<事项编号>-<描述>` 起

本文登记的这些枝还是旧命名（`lane/<描述>`）。**从现在起**新开的枝以事项编号开头：`lane/commit-check-<描述>`、`lane/prl-parallel-<描述>`、`lane/pass-as-function-<描述>`、`lane/cc-eval-readings-<描述>`、`lane/tools-<描述>`、`lane/ssa-<描述>`。已存在的旧名枝不强制改名（改名会切断工作树与记录），只在 `item.toml` 的 `branches` 里登记归属。