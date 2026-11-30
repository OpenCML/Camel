# 子代理 → 事项 → 任务卡 对照（2026-11-30 16:20）

按 `D-1130-244`：绑定的 `item` 字段要等 DSH 重启才生效，在那之前以本表与各事项的 `branches` 为准。
分支归属：插件按名字只认 `lane/<编号>` 与 `lane/<编号>-<数字>`；其余写在事项的 `branches` 里。

| 子代理 | 状态 | 事项编号 | 它在做的事 | 任务板上那张卡（标题是否以事项编号开头） |
|---|---|---|---|---|
| `seat-merge-1` | 跑 | `merge-throughput` | 成批合并、分因车（A/B）、`case-threads` 卡钩子 | 无；板上有 `task-93`/`task-132`（旧题，标题不以编号开头） |
| `seat-merge-2` | 跑 | `merge-throughput` | 晋级 97/98、新红二分 | `task-13`（标题 "Merge seat 2: promote…"，**不以编号开头**） |
| `lane-misc` | 跑 | `misc` + `devices-warning` | `devices-warning` 交回；接着 242② 四件杂活 | 无；名下 10 张 `in_progress` 全是旧题（task-43/84/120/147/185/188/190/234/246/305），**都不以编号开头** |
| `lane-kinds-oper` | 跑 | `module-ref`（+`pass-as-function`） | 遍声明成为导出的函数值、删跳过分支、接线旧注册 | 无；名下 `task-243`/`295`/`302` 是旧题 |
| `lane-ssa-residue` | 跑 | `ssa-default-path` | W8 两个缩小型、`extract` 坏图 | 无；名下 10 张旧题（task-23/55/83/134/159/179/187/285/298/326） |
| `lane-arrangeable` | 跑 | `ssa-default-path`（具名拒绝那半） | `refusedAcross` 补 `LoopCarried` 具名拒绝 | 无（`task-331` 已完成） |
| `lane-backend-speed` | 跑 | `iv-block-commit` | `lane/iv-block-commit` 合体、压六条红 | 无；名下 7 张旧题（task-124/261/270/292/294/304/332） |
| `lane-enter-shape` | 跑 | `editview-inline` | 变参 `inline` 已绿；`edit` 块值类型取期望 | 无；名下 `task-269`/`319`/`321` 旧题 |
| `lane-editview-a` | 跑 | `prl-handoff` + `prl-overhead` | `stats=true` 已提交；`gave_up` 读数与 `-t 1` 剖析 | `task-205`/`251`（旧题，C2） |
| `lane-oper-shape-guard` | 跑 | `ort-bundle`（+`test-kinds`） | `ort-capabilities-truth` 钉版本对齐；`plan-fields-kind` 已交回 | `task-52`/`212`/`218` 旧题 |
| `lane-block-hash` | 跑 | `export-one-road`（+`block-identity`） | `mrf-width-reduction` 换底 | `task-192`/`207`/`264`/`288`/`324` 旧题 |
| `lane-witness` | 跑 | `misc`（格 5 同基读数） | 基线侧读数判新增红 | `task-21`/`97`/`250`/`260`/`299` 旧题 |
| `lane-parked-rebase` | 跑 | `traces-tools` + `traces-prose` | 元层 7 笔逐笔表；散文枝 `--changed` | `task-144`/`195`/`231`/`239`/`244`/`252`/`272`/`280` 旧题 |
| `cap-probe` | 跑 | `case-threads`（+`misc` 的 `docs-examples-self-contained`） | 先改 `run-tests.mjs` 注释解钩子；再回示例自足 | `task-229`/`238` 旧题（四样 kind 迁移） |
| `lane-stdlib-reds` | 停 | `iv-block-commit` | 已交回（上下文耗尽） | — |
| `lane-editview-commit` | 停 | `iv-block-commit`（原 `pass-as-function`） | 已退场 | 名下 10 张 `in_progress` 是**孤儿卡**，可回收改写 |

## 结论

- **事项这一半切过去了**：16 个在跑子代理全部对上了事项编号，没有"对不上任何事项"的。
- **没切过去的是任务卡标题**：板上 256 张卡（达到上限，新建被拒），其中没有一张以事项编号开头；在跑子代理名下的卡 90% 是前几天留下的旧题。**下一步**：把 `lane-editview-commit` 名下 10 张孤儿 `in_progress` 卡改写为事项卡（`edit` 改标题+正文，再 `reassign` 给对应子代理），逐个消耗，不再新建。
- 事项的 `branches` 已按上表补齐（`misc`/`devices-warning`/`editview-inline`/`ssa-default-path`/`iv-block-commit`/`ort-bundle`/`test-kinds`/`export-one-road`/`prl-handoff`/`prl-overhead`/`traces-tools`/`w5-rq2-ablation`/`jit-invoke`/`w2-e8-commit`/`block-identity`/`fvm-speed`），插件的 `branch-orphan` 提醒应随之安静。