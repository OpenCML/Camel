# 两个 var 形参互不别名（resources.cpp 的 mayAlias）

## 2026-12-02T10:41+08:00 协调者：阶段

立项，当前阶段：开发。

## 2026-12-02 13:44（协调者，车道交回）

- 枝 `lane/var-param-alias @ f52c463054`（6 文件 +122/−3、落后 0、工作树干净）：`mayAlias` 在两个源都是 `var` **普通**形参且**非句柄**时答 false，其余仍 true；`resources.h` 注释同步；图结构未动。
- **判据① 红→绿有原文**：改前 `[FAIL] var_param_alias.two_cells_two_writes_unordered`、红原文 `Error: the two var parameters are still ordered against each other: RESOURCES order both 2 3 resource ordered by control`；改后同表 PASS，且两个名字仍是 `2 3`（写入照做，消掉的是它们之间的顺序）。
- **判据② 前提负例成立**：`both(x, x)` 编译期 `SemanticDiag::VarArgumentSameRoot`，改前改后都绿。
- **判据③ 句柄半边做不到可分辨用例 ⇒ 按"不留假绿"处理**：三次反证（删 `isHandleType` 步 / 窄化扩到所有端口 / 两侧都去掉）都 `3 pass / 0 fail`；原因是句柄形参的用处读成 `rmw handle (any)`、其 origin 不是 port，`mayAlias` 不参与那对顺序判定 ⇒ **删掉 `two_var_ports_handle.cml` 与表项**（`ast_hashes` 用宿主 `-UpdateAstHashes -AstDrop` 撤掉），`isHandleType` 保留为保守步，提交说明写明"没有 fixture 能作证"。
- **门**：`-AsMerge -Tier fast` 宿主 `total 5128 / pass 2809 / fail 1 / skip 2318`、`[TREE] clean`、`BUILD_EXIT=0`；唯一红为 `baseline-reds.md:39` 的 `transpose_loop_escape.two_values_of_two_kinds.nvm`；新加两条 `.cml` 的 `ast_hashes` 用宿主 `-UpdateAstHashes -AstOnly` 补（合规）。
- 已进合并队列（`seat-merge-1`）；`D:\Temp\jitreg` 已恢复原状。

## 2026-12-02 14:15（协调者）

- 合并位落车时 pre-push 钩子拒：两处注释带"带日期的裁定"（`resources.cpp:933`、`var_param_alias.plan.toml:1` 的 `the ruling of 2026-11-15`）⇒ 交原车主 `lane-oper-shape-guard` 改词（`commit --amend`，`design principles 3.5` 保留），改完报新尖再落。
- 事项仍是"完成"以外的状态：**待落车**（枝 `f52c463054` → 改词后的新尖）；经手人 = `lane-oper-shape-guard`（改词）+ `seat-merge-1`（落车）。
