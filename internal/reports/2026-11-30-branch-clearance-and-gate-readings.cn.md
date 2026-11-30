# 分支清账与闸门读数（2026-11-30 11:10）

尖 `e826d39b3e`（`integration`），`develop` `a3a41263b4`（等晋级 job `20261130-025415-d4b34581` 读完自推）。
读数都在 `Camel-wt\docs` 的 `tmp` 检出上取，时点 11:00–11:08。

## 1. 清账：`lane/` 61 → 41，未合 41 → 32

1 号位只读普查（`git for-each-ref` + `merge-base --is-ancestor` + `cherry` 原文），分类与动作：

| 类 | 条数 | 判词 | 动作 |
|---|---|---|---|
| A 已进、枝名没删 | 20 | `merge-base` 真 | **真删 11**；**9 条被活工作树挡**（`git branch -D` 报 `used by worktree at …`），列了路径由车主 `worktree remove` |
| B 内容已进/被取代 | 3 | 逐条附证 | `opt-order-footprint` 打 tag 后删；`block-identity-by-content`、`prl3-readings` 被活树挡 |
| C 交回过、未合 | 9 | 真队列 | 一条没装，只报 `facts-portable-face`/`enter-shape` 现状 |
| D 在做 | 16 | 不动 | `export-model-one-road` 改派车队续用 |
| E 判死候选 | 14 | 落后 ≥ 280 + 无交回 + 无读数 | **8 条打 `archive/lane-<name>@<sha>` 后删**；4 条被活树挡；**1 条判“留”** |

**判“留”的那条**：`jit-exec-onto-invoke`（`ca91e9f8fc`）`cherry` = `+26 / −13`；`range-diff` 里 30 笔标题全在 autodiff 一线（13 笔已以别的 sha 进尖，26 笔是同一批工作的另一种实现），再 `cherry origin/dm/autodiff-a7` 又 85 笔未进 ⇒ 既不在尖也不在 a7 线，**内容大、判据未清，不整批杀**。

**口径一句**：删 A 组**不降低“未合 41”**（它们本来就是 `integration` 的祖先）；把闸线压下去的是 **B 的 3 条 + E 的 14 条**。删完 `lane/` 41 条 = 未合 32 + 已进 9（9 条被工作树挡住的 A 组）。

## 2. 闸门之后开的枝

未合 32 < 40 ⇒ 闸开。此后起的枝：`lane/commit-walk`（提交路径 A 段收窄）、`lane/multi-exit-join`（`var` 按 k 元组承载）、`lane/docs-examples-self-contained`（30 个示例自足）、`lane/ort-capabilities-truth`（能力表从实库生成）、`fix/env-switch-ledger`（台账一行）。

## 3. 尖上一条新红：`registry.no_env_switches`

```
FAIL src/stdlib/std/cpp/include/camel/standalone/core.h:242: reads 'CAMEL_TIME' from the environment and no ledger line allows it
FAIL environment switches: 1 problem(s)   rc=1
```

来源是提交 `4a1ca4db76`（`std::cpp programs report their own execution time with CAMEL_TIME`）：功能是故意的（设定时把生成程序自己 `main` 的墙钟写到 stderr，一行 `camel-time exec_ns=<n>`，默认关），**台账漏了一行**。修法只加台账（`at: 'src/stdlib/std/cpp/include/camel/standalone/core.h:run'`、`reads: 'CAMEL_TIME'`），复跑：

```
PASS no environment switch outside the ledger: 7 CAMEL_ reading(s) accounted for, 7 line(s),
     1 reading(s) of CAMEL_HOME, 2 reading(s) of someone else's variable ignored   rc=0
```

`CAMEL_TIME_PHASES` 未补也未报 finding（`getEnvIfSet` 那条已以 `reads: null` 覆盖）。**没有为绿去改 `core.h`，也没有改判定逻辑。**

这条红的形状值得记：**功能提交把环境变量读点加进产品代码，检查器按台账拦，台账漏行 ⇒ 红的对象是台账，不是功能**。它若留到晋级才炸，develop 会被再挡一轮。

## 4. `nested` 期望车（插到最前）

`fcd31fa9c4 → d4b3458189`，`merged 1 / skipped 0 / builds 1 (21.8 s) / total 76.0 s / reading 1 plan, 0 red, 0 new / pushed true / newReds []`；`--numstat` 单文件 `test/plans/feat/transforms/nested.plan.toml` `10+/9−`；`nested` 计划 `10 / pass 3 / fail 0 / known 7`（改前 `10/1/2`）。

插队的代价是先把一个十枝一批**收掉**（用记录的 `pid 51972`，`ending pid 1704172 and everything it started`、`the checkout is free`）。

## 5. 文档批的落地尖重算

`d4b3458189` 改了 `nested.plan.toml` ⇒ `coverage-table --check` 在落地尖**过期**（`inputs` 变）。按“检查 → 重生成 → 再检查”：`2154 row(s), 9234 file(s), 7486 case(s)`，`--check` 变 `identical sha256:74d4e4f2d0cd…`。两次被 pre-push 拒也照章解：单亲提交不行（`every arrival is a merge`）⇒ 把重算提交放回文档枝再 `merge --no-ff`；缺尾注 ⇒ 补 `Lane-Reading: docs-only`。**没有 `--no-verify`、没有强推。**

## 6. 11:30 补记：晋级之后的落地与队列

尖走到 `94b94ae405`（`develop` 停在 `d4b3458189`，即 11:20 那次晋级 95 的尖）。11:20–11:35 落进 integration 的：

| 落地 | 形状 | 读数 |
|---|---|---|
| `c78a1027ab` | records-only 合并（`record/promotion-95-…`） | `Lane-Reading: docs-only` |
| `8482188bf6` | `fsh-dev` + `fix/env-switch-ledger` | `merged 2 / skipped 0 / pushed true / MB_EXIT=0 / newReds 0`；`18 case(s) read, 0 red`；`no_env_switches` `[PASS] … 181.41 ms` |
| `3821f71c8e`、`9ae28011a4` | 生成物重算（后者是合并，不是直推） | — |
| 四次 docs-only 合并 | 分支清账页 / backlog 11:30 批 / 两张收口卡 | `coverage-table --check` 与 `reports-index --check` 每次重算后为 0；`doc-links` 1694 篇全绿 |

**“到达分档”第一次真被触发**：`re-merging over 5 commit(s) that touch no build input (6 file(s)), pushing without reading again`。此前几十次都是“一次推成、重合 0 次”，这次有真读数。

**`fsh-dev@0e927aede5` 是空操作**：`merge-batch` 原文 `the merge changes nothing: its content is already in the tip`——它不是尖的祖先（merge commit），但**两个父都已在尖**（`48be80b526`、`d4b3458189`）⇒ 合它不产生内容。**空操作要读成空操作，不是失败。**

**队列（11:35）**：批 C `lane/nullable-not-implicit@289005754f` + `fix/assert-guard@c6f977f70b`（两条 `merge-tree` 都 clean）→ `lane/oper-selection@fd5d1e9629`（换底完、`3693/3686/2/4/known 1`，红仅 `transpose_loop_escape` 两条）→ `lane/struct-keyed-access@91d588697f`。**`lane/c2-pass-call` 排在“3b 完”之后**（`cap-probe` 正一笔一交）。

**在装的两条大车**：`dm/autodiff-a7-next@46b52a2285`（2 号位，宿主 load 90+ 下慢，树尖在推进 `63fd05edac → 20ff593b77`，未卡）；C2 第 4 步的 3b（钩子形从 `PassFactory` 改成 `PassDescriptor` 查询，因为 `PassFactory` 只收 `ctx` 而 `ReferenceCamelPass` 必须有 `params`+`args`；`declareReads` 正被搬进 `detail/camel_pass_tools.h` 做 `inline`，为“回调能指过去”铺路）。