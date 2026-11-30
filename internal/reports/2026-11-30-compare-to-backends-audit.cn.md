# `compare_to` 与后端的审计（2026-11-30）

> 取于 `origin/integration = c3f2a3d435`；用运行器自己的加载器核过（`loadPlanTests` + `limitBackends(['fvm'])`），
> 不是看后缀猜的：**判据是"目标在这次读数里到底起没起"**。整个 `test/plans` 里 `compare_to` 共 **52 条、15 个计划**。

## 结论

- **4 条**指向默认读不到的后端（`feat/mm/writings:210`、`feat/opt/fault_preservation:115/135/162`）⇒ 已修：在被引用的那一侧加一条**不展开的 nvm 参照条**（参照条与差分条的断言逐字相同），差分条 `compare_to` 改指它。
- **48 条、12 个计划**不要补，逐条理由见下表：被比较的那一份要么本来就无 `backends`（默认必跑），要么名字无后端后缀。
- 机制依据：默认 `--backends fvm` 只保留被点名的副本（`run-tests.mjs#expandBackends`），而 `compare_to` 的同伴是**过滤之后**按名字拉的 ⇒ 给被引用条目**补** `backends` 无效；按 `docs/test-plans.md`（"Which Back Ends A Run Reads"）"一个后端都没被点名的条目**照写跑**"，参照条只能写成**不写 `backends`** 的那一种形状才会真跑。

## 不补的 12 个计划（每条一句理由）

| 计划 | 条数（行） | 被比较的那一份 | 为什么不补 |
|---|---|---|---|
| `feat/compile/rulesets` | 2（227, 260） | 无后缀 | 两侧都无 `backends`，不展开，默认读数必跑 |
| `feat/compile/transforms` | 1（900） | 无后缀 | 同上 |
| `feat/compile/var` | 2（168, 208） | 无后缀 | 同上 |
| `feat/modules/graph` | 3（322, 520, 582） | 无后缀 | 同上 |
| `feat/modules/nn` | 9（163, 232, 834 各 3） | 无后缀（`autoencoder`/`tiny_rnn`/`siamese_shared_encoder`） | 被引用条不展开，没有"另一份副本" |
| `feat/modules/threads` | 3（146） | 无后缀（`values.cli_one`） | 同上 |
| `feat/opt/algebra_rules` | 4（131, 157, 248, 283） | 无后缀 | 同上 |
| `feat/opt/camel_passes` | 11（65…406） | 无后缀 | 同上；两侧都是同一后端上的两条不同命令 |
| `feat/opt/cxx_isolation` | 12（271…647） | 无后缀 | 同上 |
| `feat/opt/figure1_pipeline` | 1（96） | 无后缀 | 同上 |
| `gpu/tiles` | 2（1513, 1647） | 无后缀 | 同上（该层不在 fast 跑，形状也不受影响） |
| `smoke/core` | 2（67） | `runtime.nvm_runtime` | 被引用条**没有** `backends`，是单跑，默认必跑 |

## 修掉的 4 条（同一病）

| 计划:行 | 改前 | 改后 | 用例数 |
|---|---|---|---|
| `feat/mm/writings.plan.toml:210` | `compare_to = "saturate.deterministic.nvm"`（被引用条 `backends = ["nvm","fvm"]` ⇒ 默认只起 `.fvm`，红：`compare_to target not found`） | `compare_to = "saturate.deterministic.first_run"` + 新增不展开的 `saturate.deterministic.first_run` | 25 → 26 |
| `feat/opt/fault_preservation.plan.toml:115` | `compare_to = "dce_chained_division.dce.nvm"`（默认只起 `.fvm`） | `compare_to = "dce_chained_division.dce_reference"` + 新增 `backends = false` 的参照条 | +1 |
| `feat/opt/fault_preservation.plan.toml:135` | `chained_cast.dce.nvm` | `chained_cast.dce_reference` | +1 |
| `feat/opt/fault_preservation.plan.toml:162` | `one_hot_oob.dce.nvm` | `one_hot_oob.dce_reference` | +1 |

`fault_preservation` 这三条今天在 fast 层看不见（差分条 `tier = "slow"`），只有点名跑该计划文件才会红。
参照条只改形状（不写 `backends` / 写 `backends = false`）、不改断言、不改 case、不改 golden；
运行器默认（`run-tests.mjs:1344` 的 `backends: ['fvm']`）与 `expandBackends` 一字未动。