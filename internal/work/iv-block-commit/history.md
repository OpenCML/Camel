# iv 那 14 笔：编辑块的提交层

## 2026-11-30T15:20+08:00 协调者：从 `exit-path-crash` 的归因里挖出来的「未做完的枝」

`lane/exit-path-crash` 在 `compile/tagged` + `modules/fusion_group` + `parse/frontend` 上 `92/86/6`，六条红（`ast_record_changed`、`ast_record`、`ast_snapshot`、`nullable_argument_not_plain`、`nullable_argument_not_generic`、`fusion_group.profile.none`）。它在 `HEAD~4 = 60790cb590`（即本枝 14 笔之上）用同选择集同 tier 跑，**同样 `92/86/6`、同样六条** ⇒ **六条属本枝，不是修复枝引入**；`fusion_group.profile.none` 相对晋级 96 是**真回归**。

判定：本枝（`lane/iv-draft-identity@fa5ee61c20`，14 笔，与 `exit-path-crash` 比有 14 笔独有内容）是**未做完的车道**，**不删、不推、不硬塞进现有车道**（分支闸 29 条未合，不开新车道）。`exit-path-crash` 的四笔用 `rebase --onto origin/integration 60790cb590` 摘出来单独进车，本枝的 14 笔不进车。
复活条件：有空格时按事项重开，先修 AST 的三条（用工具 wide 重录，`-UpdateAstHashes` 上次 `exit 4` 是同轮计划占锁，不是工具错），再判 `nullable_argument_*`（`D-1130-234` 的守卫，一条不许改）与 `fusion_group`（真回归，期望不许动）是谁的语义面。