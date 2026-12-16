# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入杂项。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-142

- 原日期：2026-12-05
- 原状态：`todo`
- 原车道：`misc`
- 现状态：`待做`

**来源**

**onnx 路径上还有 10 处 `--comprehension each` 旧措辞**（`D-014` 改名遗留，该开关在 `src` 里已零命中；`each` 现在是库里的 `foreach`/EACH）

**内容与判据**

清单：`benchmarks/cc/paper-data/onnx-cases.json:124,146,193,216,239`（**交稿冻结包，随解冻再改**）；`test/cases/modules/onnx/export_each_map.cml:2`、`export_each_map_dynamic.cml:5`、`ort_each_map.py:4`、`ort_each_map_dynamic.py:3`、`test/cases/modules/onnx/export_each_if.cml（旧「拒绝」用例改成导出后测量）`（**这 5 行由 misc 车道一遍扫清**）。判据 = `git grep -n -- '--comprehension' HEAD -- test src docs scripts` 在 `test/cases` 与 `docs` 下零命中（`benchmarks/` 保留到解冻）。`test/plans/feat/modules/onnx.plan.toml:193` 的 `desc` 已随 `C-1204-140` 那车改。

**原备注**

（无）
