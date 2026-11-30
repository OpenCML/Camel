# iv 那 14 笔：编辑块的提交层

## 2026-11-30T15:20+08:00 协调者：从 `exit-path-crash` 的归因里挖出来的「未做完的枝」

`lane/exit-path-crash` 在 `compile/tagged` + `modules/fusion_group` + `parse/frontend` 上 `92/86/6`，六条红（`ast_record_changed`、`ast_record`、`ast_snapshot`、`nullable_argument_not_plain`、`nullable_argument_not_generic`、`fusion_group.profile.none`）。它在 `HEAD~4 = 60790cb590`（即本枝 14 笔之上）用同选择集同 tier 跑，**同样 `92/86/6`、同样六条** ⇒ **六条属本枝，不是修复枝引入**；`fusion_group.profile.none` 相对晋级 96 是**真回归**。

判定：本枝（`lane/iv-draft-identity@fa5ee61c20`，14 笔，与 `exit-path-crash` 比有 14 笔独有内容）是**未做完的车道**，**不删、不推、不硬塞进现有车道**（分支闸 29 条未合，不开新车道）。`exit-path-crash` 的四笔用 `rebase --onto origin/integration 60790cb590` 摘出来单独进车，本枝的 14 笔不进车。
复活条件：有空格时按事项重开，先修 AST 的三条（用工具 wide 重录，`-UpdateAstHashes` 上次 `exit 4` 是同轮计划占锁，不是工具错），再判 `nullable_argument_*`（`D-1130-234` 的守卫，一条不许改）与 `fusion_group`（真回归，期望不许动）是谁的语义面。
## 2026-11-30T15:30+08:00 协调者：走 (A) 整枝一起进——先压平六条红

`rebase --onto` 失败已按纪律 abort（`lane/exit-path-crash` 回到 `efcfe319b8`、status 0、未推）。失败原因不是文本冲突而是**真依赖**：`GraphDraft::refreshOperRecord`／`refreshOperRecords` 整段是 iv 那 14 笔带进来的（`git grep refreshOperRecord origin/integration -- src` 无命中），`exit-path-crash` 的 runtime 修**长在这套机制上**，离开 iv 无处落；它的 test 用例依赖 iv 新增的 `.cml`，`ast_hashes` 重录在尖上也无所指。

⇒ **裁定 (A)：`iv` 的 14 笔 + `exit-path-crash` 的 4 笔当一个整体进车**，进车前必须把六条红压平：
- `frontend.ast_record` 一族三条：**只许用工具 wide 重录**（`-UpdateAstHashes`；上次 `exit 4` 是同轮占锁、不是工具错），不许手改记录；
- `nullable_argument_not_plain`／`nullable_argument_not_generic`：查 iv 哪一笔动了 nullable 判定（`D-1130-234` 定了这两条是**隐式收窄**的守卫，**一条不许改**）；
- `fusion_group.profile.none`：相对晋级 96 是**真回归**，查 iv 哪一笔改了分配/耗时记录，**期望不许动**。
经手人：`lane-backend-speed`（原经手人 `lane-stdlib-reds` 上下文耗尽交回，枝上无未提交改动）。


## 2026-11-30T16:55+08:00 读数：合体枝 `lane/iv-block-commit` 已建，六条红压到三条

`lane/iv-block-commit@bbd4ace0e4`（从 `fa5ee61c20` cherry-pick 四笔、`rebase origin/integration` 18 笔干净重放），宿主三计划 `92 total / 89 pass / 3 fail`：**AST 三条已绿**（`-UpdateAstHashes` wide 重录那一笔修掉），剩 `nullable_argument_not_plain`、`nullable_argument_not_generic`、`fusion_group.profile.none`。`nullable` 两条的因是 iv 把 `exit` 从 `=> Node?` 改成 `=> Node`（没有可拒的值），守卫完好（探针实测仍报 `NoMatchingFunction`）；已在用例加类型标注并需补一条隐式来源用例。`fusion_group` 只差一行：`allocations 68→75`、`inside 54→61`、`autodiff:with_grad` 的 `alloc_calls 9→16`，与"freeze 时写记录"同源，等决策者点头后单独一笔重录。
