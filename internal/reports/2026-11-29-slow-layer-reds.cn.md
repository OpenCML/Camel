# slow 层红表：`ff9271069d` 上今天实测的 5 条（只读记录）

**层 = slow。** 这张表与快速层那张 55 行红表**分开记、不掺**：那份表的 55 条全部来自 `tier=fast` 的读数
（`camel-read/ff9271069d….summary.json` 的 `test_timings` 是一万条量级、**每一条都是 `fast`**，`summary.fail=55`），
而 slow 级测试在计划里写着 `tier = "slow"`，快速层**结构上**不会选中它们 —— 所以它们从来没进过任何红表，
也就从来没人修。**这不是"表漏记"，是"层不在"。**

## 读数

| 项 | 值 |
|---|---|
| 层 | slow（`exemplars.plan.toml:19`、`modules/onnx.plan.toml:915`、`:1747`、`:1953`） |
| 读数时刻 | 2026-11-29 11:33–11:55（+08:00） |
| run id | `20261129_113352_66276_cj19`（尖端） |
| 复跑 run id | `20261129_115008_3532_5nfx`、`20261129_115458_3532_jyby`（同一棵树，逐名对称差 **0**） |
| tip / binary | `ff9271069d19f88b1f073691cbde61c73b6b69f8`，binary built `2026-11-29T10:39:23+08:00`，树 `merge-seat-2` |
| 复跑 tip / binary | `713e26b61d9e845bc7cd063f95d81f2a3f168ae4`，binary built `2026-11-29T11:32:41+08:00`，树 `bang-suffix` |
| 读法 | `-Plan 'test/plans/feat/modules/onnx.plan.toml,test/plans/feat/exemplars.plan.toml'`（点名计划文件 ⇒ 计划跑全，含 slow 级）；`-NoBuild`，**没有构建** |
| `[SUMMARY]` | `total: 162, pass: 150, fail: 9, known failures: 3`；`[TREE] clean: … 0 before, 0 after` |
| 抖动 | 同树两次逐名对称差 **0**；与尖端那次对称差也是 **0** ⇒ 不抖 |

一行一条的机器可读副本：[2026-11-29-slow-layer-reds.tsv](2026-11-29-slow-layer-reds.tsv)。

## 今天的 5 条

4 条内容红在前，1 条负载单列在后（`budget` —— 它不是代码红，别与内容红混）。

| 计划 / 测试 | 失败原文第一句 | 归类 | 年龄（从哪一笔起） | 谁该修 |
|---|---|---|---|---|
| `modules.onnx` / `export_loop_for` | `[Error]: An error value reached the exit of 'main' without being handled: ExportUnsupported: operator ':range/to_range' has no ONNX lowering at opset 17 but receives a value that depends on the model input.` | **真红**（引擎缺口） | `44daab0065`（11-29 06:16，C7 `Model<F>` 迁移）；更早不可知 —— 没有 slow 层读数 | ONNX 导出车道（lowering / 拒绝路径） |
| `modules.onnx` / `pass_export_equals_export_model` | `(export_fold)test/cases/modules/onnx/export_fold.cml:24:1: [Error]: No value was given for the parameter 'input' of 'main'.` | **真红**（跑不到：导出路径现在要执行程序，而用例 helper 没给参数） | `44daab0065`（同上）；更早不可知 | ONNX 导出车道：先定"导出是否本该执行程序"；若该执行，用例 helper 补 `--arg input=…` |
| `modules.onnx` / `ort_core_slice` | `negAll: export failed: has failed must be opened before the program ends: … (name=RuntimeDiag::UnhandledError, code=0x04000051)`；末行 `ort core slice: 5 failing` | **真红**（诊断面变化：负例按未处理错误值被拒，5 例全掉） | `44daab0065`（同上）；更早不可知 | ONNX 导出车道（负例的拒绝路径与错误值处理） |
| `exemplars` / `01_scalar_boundary` | `FAIL 01_scalar_boundary/dump` → `stdout differs from expected/dump.agir.dot at line 46`：got 多出 `accesses="write ambient console"`，golden 没有 | **记录红**（金标过期，引擎行为是对的） | `8ee0b4d78d`（11-29 07:10，`agir` 开始在 role 旁写 `accesses=`）；golden 最后动于 `245d4f938e`（11-23） | 记录侧：与 fast 表内 `02_branch_shape_contract`、`05_effect_order` 一起 `-UpdateGolden` 重采三份 golden |
| `modules.onnx` / `resnetbn_train_step_export` | `resnetbn_train_step_export timed out on the first pass, failed again on re-run`（`load 23.11 25.30 24.18`） | **负载**（`budget`：199 s 预算，实测 267 s，load ~26） | 仅今天三次读数；无对应提交 | 测试运行器 / 合并位：预算与负载窗口；不是代码红 |

`02_branch_shape_contract`、`05_effect_order`（`dump` 金标同族，05 是图簇编号 `__g_49__ → __g_62__`）、
`as_refusal.constant_fails.pass` / `.operator` 今天同样红，但它们**已在 fast 层那张表里**，故本表不重复记。

## 边界

- **fast 层那张 55 行表一行未动**，口径保住：`55 = fast 层`。本表只补 slow 层，两者不合并、不相加。
- 只读记录：未改 `src/`、plan、用例、任何红表；未构建。
- 本页不主张任何一条该"修成绿"的方向 —— 归类和"谁该修"只是把责任落到面，修法与判据由各面自己定。

## 表尾

**slow 层没有整层读数表 ⇒ 这四条红了很久没人修；`88f8cf74db` 上同一对计划已再长出 3 条（`export_impure_op`、`export_unsupported_op`、`pass_export_refusal_located.request_in_arm_json`）⇒ 不记就是持续盲区。**

**"没有读数的层"和"没有检查的生成物"是同一件事**（`--verify-doc`、`coverage-table`、现在这张表）：
今晚数了一整夜的 fast 层红，slow 层 5 条红了不知道多久、还又长出 3 条 —— 它们不缺修法，缺的是有人知道它们在。