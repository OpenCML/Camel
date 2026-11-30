# SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 1 格。fannkuch 根因（keepCell 把下标里的变量标成 cell）已修在 dm/fannkuch-stale，由决策者合。

## 2026-11-30T14:18+08:00 协调者：extract 的两处守卫只挡住部分形状，W8 缩小件仍红

`eb8cb87fc8` + `ae6d5c0f11` 落码后 `svm` 的流水线输出与直接 `std::fvm` 逐字节相同；但 W8 对齐口径下 `spectral_norm`/`svm` 仍 `PassInternalError`，最小复现 **4 行**（`sync` 里两次 closure 物化）与 **25 行**（函数级 sync + 嵌套 + 张量物化），`cost=rules::default` 也复现。已让 extract 车道把两条钉成 `regress/` 用例，判据是提取后 stdout 与直接 `std::fvm` 逐字节相同；`checkSyncEdges` 不放宽。另：`fannkuch` 在 `--lowering ssa` 下由「具名拒绝」变成 `Unresolved reference`（`:47:1` 声明行），归 `lane-arrangeable` 用最小复现定位是漏绑还是入口该更新。


## 2026-11-30T16:55+08:00 读数：两条缩小型钉住，`extract` 在枝上已不坏

`lane/ssa-residue@ae6d5c0f11` + 一笔用例：`test/cases/probe/ssa-residue/extract_sync_fork_{map,nested}.cml` 与 `test/plans/feat/probe/ssa-residue/extract_sync_fork.plan.toml`（id `regress.extract_sync_fork`），5/5 PASS，nested 三路 stdout 同为 `895DCB97…F8F167`（与 plain `std::fvm` 逐字节相同），`cost=rules::default` 同结论。**更正**：原先"`extract` 还坏着"的读数是守卫之前 `04bb6db2cc` 的二进制。`--changed` 对尖 7 红中 `probe.max/avg_reverse` 两条是换底偏差（`pools.plan.toml` 的 `248d0595a9` 不在其祖先里）；对 merge-base `fc7fec05d7` 是 5 红 / 新增 0。已批准换底到现尖，换底后重算 coverage 与 AST 并单独一笔。

## 2026-11-30T17:30+08:00 读数：两条 fannkuch 探针改成断言今天的拒绝（`bcf0906fb8`）

`lane/find-race-lowering@bcf0906fb8`（只含两个计划文件，19+/9−，无代码）：两条探针 `expect_exit=1` + **从宿主 `fail/` 原文抄下的子串**——`fannkuch_v1_original.cml:53:9: [Error]: --lowering ssa does not handle a loop-carried \`var\` yet: the \`var\` nperm.`、`:54:9: … the \`var\` flips.`；**只断言这一句**（后面的 `checksum` 与三行 `Unresolved reference` 故意不入断言），所以降低法只修一半时这条不会继续绿。三条注释齐：这是缺陷／条目待登记／修好后改回 `expect_exit=0` + 参考输出两行。
单跑 `-Plan test/plans/probe/ssa-path-write`：两条 `[PASS]`（40.26 / 40.80 ms），`17 / 16 / 1(timed out)`，`TREE_STATE=clean` 两段，`wall 369.2 s`。**那 1 条红是 `ssa_path_write.fannkuch_n7.legacy` 在 `1m load 46` 下 240 s 超时**（`both empty`），推断负载而非行为变化，需在 `load ≤ 8` 时重跑该条坐实。缺陷条目已登记为 backlog `C-1130-247`。

## 2026-11-30T17:45+08:00 读数：换底到 `06efcd24d7` 收口，进合并队列

`lane/ssa-residue@637a5eb30c`（38 笔）。换底冲突只出现在生成面（`internal/reports/README.md`、`test/selection/coverage-table.json` 各三次），一律取基底版本在尖上重算，没有手工合并任何生成文件；`range-diff fc7fec05d7..ce2de47ef7` vs `06efcd24d7..HEAD` **`!` 条目 0、正文 ± 行 0**。
生成面**单独一笔** `637a5eb30c`：reports index 553 页（414 `.cn.md`：411 索引 + 3 格式段；139 其它）、coverage 2182 行（728 dir / 965 file / 489 none，9381 文件、7604 用例）、AST 106/106、4944 行、0 added / 0 removed。
判据：① 两条 repro `5/5`，stdout 22 字节、sha256 `895DCB97…F8F167`（与换底前逐字节相同，`cost=rules::default` 同结论）；② `regress.extract_sync_fork` 5/5；③ `--changed -ChangedBase origin/integration`（365 计划、5064 条）只有 pg96 那五条（`var_read_before_region`×2、poison 记号、`transpose_loop_escape`×2）⇒ **新增红 0**，且 `probe.max/avg_reverse` 换底后消失（证实是换底偏差）；④ 91 文件全是本枝自己的、生成面只有那三个；⑤ `status` 0、`_tmp*` 0、未推、无 `--no-verify`、`checkSyncEdges` 未动。
⇒ **已进 1 号位队列**（排在 `graph-inline-args` 之后、`docs-examples` 之前）。

## 2026-11-30T19:55+08:00 拆枝读数（铁律 31：一事项一枝、同一固定起枝点）

四条枝全部起自 **`06efcd24d7`**（同一固定点，只用 cherry-pick、不改历史），`status` 各 0 行、未推、无 `--no-verify`、**无 `record:` 提交**、**无生成面文件**（`internal/reports/**`、`coverage-table.json`、`ast_hashes.txt` 一条没进）、**`dm/each-syntax` 七笔 0 笔**（按 subject + author 双查）。旧枝 `lane/ssa-residue@637a5eb30c` 原样保留作读数基准。
```
lane/w8-saturation        143436910a   3 笔  4 文件 145+/2-
lane/opt-budget           36a6e92322   2 笔  2 文件
lane/find-race-lowering-1 44c0cff935   4 笔  7 文件 106+/12-
lane/ssa-default-path     04ca874834  11 笔 24 文件
```
`--changed -ChangedBase 06efcd24d7`（每枝各一次，`BUILD_EXIT=0`）：
```
w8-saturation        1020/1016/1(skip 3)  ← 唯一红 frontend.ast_record_changed
opt-budget            152/151/0 (known 1) ← 零红
find-race-lowering-1 4841/4831/2 (skip 7) ← 只有 pg96 两条 transpose
ssa-default-path     2451/2448/3          ← pg96 两条 + ast_record_changed
```
**裁定 ①（我）：`frontend.ast_record_changed` 按"合并时统一重生成"记账，不算新红、不进红表、不加 `known_fail`、不许每枝单独带快照重录。** 理由：铁律 31 明写生成物在合并时统一重生成，合并位车尾有一条 AST 记录枝（`-UpdateAstHashes -Check ast-hashes`），枝条上带快照正是 31 要禁的那一类。装车时若记录枝也拒绝（曾出现过），停下报。
**裁定 ②（我）：保留 `lane/find-race-lowering-1` 不改名。** 旧 `lane/find-race-lowering@bcf0906fb8`（witness 的拒绝见证两笔，只改两个 plan 文件）不是同一条交付，它测今天的拒绝，单独装车、落地后打 `archive/` 标签归档。
**放不下的提交**：`fd38296f7d`、`5fc5e9fa48`、`cd9904f8f4`、`faf3a4ca1a`、`8a06445d97`、`3ba114afa8`、`273e21e5ef`、`858f6df7eb`、`3a89cf585e`、`637a5eb30c` 均**只有记录页**，按 31 丢弃；**`a6836edee1`** 经核**没有代码/用例半**（只有 `internal/reports/2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md` 一页）⇒ 无处可放，不硬塞。

## 2026-11-30T17:26+08:00 换底交回（车道读数，原样记）

- 基底 `ef32a7981e` → 枝尖 **`6534569377`**；**13 笔全部无冲突重放**（`ast_hashes.txt` 按 +10 行干净落下，**没有**走"取尖版重录"那一步）；`git diff ef32a7981e..HEAD --shortstat` = `26 files changed, 853 insertions(+), 116 deletions(-)`（`src/compile/src/gir` 9 个文件、用例 10、计划 5、`internal/probes/fannkuch-default-n7/fannkuch.plan.toml` 1）。
- AST（新基底上跑、未重录即绿）：`[PASS] frontend.ast_record_changed 411.96 ms`、`[PASS] frontend.ast_record 3.77 s`；`ast_hashes.txt` 相对基底只有 +10 行，不丢行、不改旧行。
- `--changed -ChangedBase origin/integration`（实际基底 `ef32a7981e`）：`discovered plans: 169`、`[SUMMARY] total: 2552, pass: 2550, fail: 2`；逐名红只有 `transpose_loop_escape.two_values_of_two_kinds.nvm` 与 `.int_is_a_zero_tangent_space.nvm`（pg96 既有）⇒ **新增红 0**。上一轮同选择集 3612 条；这次 2552 条是基底前进后 `test/plan-selection.json` 选择面变了，不是少测。
- 单独再验两页：`feat/linear` = `total 310, pass 308, fail 0, skip 2`（`var_read_before_region.default 207.60 ms`、`.nvm 110.65 ms` —— 原来那两条红已绿）；`ssa_lowering` 在 `--changed` 选择集里逐名全绿。
- 两次 remote run 的 `EXIT=1` 都不是测试红：是尖上既有的 `check-doc-links` 失效引用（`docs/design/graph-store/plan-roundtrip.cn.md:751` 引 `operator_table.h#passKernelOf`）。**协调者 17:20 已修**（改为 `pass.cpp#passKernelOf`，复验 `no broken links in 62 document(s)`，提交 `7d0e4641d2`）。
- 构建机当时 `[load] 1m 32→90`、多个车道在跑 ⇒ 本轮**只取对错、无计时读数**进页。
- 状态：`lane/ssa-default-path@6534569377`、`status` 0 行、未推、无 `--no-verify`、未加 `known_fail`。**进车前再 fetch + rebase 到当时的尖**（`ast_hashes.txt` 会再撞一次）。

## 2026-11-30T17:55+08:00 协调者：`lane/ssa-residue` 38 笔的处置（裁 a 执行结果，本事项记这条枝）

`lane/ssa-residue`（基 `06efcd24d7`、尖 `637a5eb30c`）38 笔 = 21 笔代码/用例 + 17 笔记录/生成物（含 3 笔同一"rebase 后重生成"的反复重写）。处置：

**① `lane/rewrite-extract` 取消**：`rewrite::extract` 三笔与 `lane/w8-saturation` 里三笔是同一份改动——`06180ba36d`≡`50ce584cb7`（patch-id `92a9754191…`）、`11d68d4336`≡`a704f7746c`（`805c9d722c…`）、`ec21cd2185` 与 `143436910a` 正文三个文件 blob 全同（`4fb56988`/`1a76db6c`/`c133ff29`），patch-id 不同只因多带两行 `ast_hashes.txt`。⇒ 要落 extract 就落 `lane/w8-saturation@143436910a`。

**② `lane/each-family` 等 `lane/find-race-lowering-1` 落尖再建**：11 笔里 4 笔与该枝 patch-id 相同（`c31704d451`≡`cae47bbf3a`、`f0cf32e4ae`≡`2caee6d365`、`48d5f0bb7a`≡`44c0cff935`、`92dc36c798`≡`22cf01c933`），且 `3215397e62` 的父上下文带着它们引入的 `const runtime::EachJoin join = gct->eachKeeps() ? …`；实测 pick 到 `06efcd24d7` 在 `builder_control.cpp` **1 处冲突**就是那行。**没有编中间代码绕过**。⇒ `find-race-lowering-1` 提为进车候选；落尖后建 `lane/each-family`，6 笔压 2 笔（解析+语义 `3215397e62`+`f4e83b8bcd`；用例与 goldens `d82591e9e7`+`3f612201fc`+`7e1be65372`+`448b24bc98`），docs 那笔归文档批，生成物合并时重生成。

**③ 结论**：这条枝本身不再落地；真正还欠的只有 each-family 6 笔。

## 2026-11-30T18:13+08:00 决策者：阶段

dm/fannkuch-stale（keepCell 只标路径起点变量）已合入 integration 06b816a026。

## 2026-11-30T18:18+08:00 协调者：`aad39fe319` 的移植时机 = 等 `ssa-default-path` 落尖（`lane/ssa-path` 四笔分流）

`lane/ssa-path`（13 笔，落后 442）里只有一笔是真实现，其余是记录页与 2 行注释：

| 笔 | 内容 | 去向 |
|---|---|---|
| `036ca59cfb` | 只新增 `internal/reports/2026-11-30-ssa-loop-carried-reads.cn.md`（+108） | 记录页；**已救进文档批** |
| `aad39fe319` | 唯一真实现（11 files +396/−30，剥掉夹带报告页 +182 后）：`builder.h`+15、`builder_control.cpp`+59、`builder_expr.cpp`+3、`builder_ssa.cpp`+98、`ssa_lowering.cpp`+2、`ssa_lowering.h`+8、两个新 probe 用例、三个 plan | **等 `ssa-default-path` 落尖后，从尖建 `lane/ssa-readonly-carry`，一次干净 pick** |
| `fb124cdcc5` | 只改同一份记录页 | 记录页；**已救进文档批**（同页最终版 292 行） |
| `2d4ef5e38f` | 纯注释 2 行（`builder.h`、`builder_ssa.cpp`） | 丢（`archive/ssa-path-20261130` 里留着） |

**为什么不现在移植**：`git cherry-pick -n aad39fe319` 到当尖（`af910d3912`）有 4 个冲突文件，其中 `builder_ssa.cpp` 是**语义冲突**——冲突基段逐字就是 `6534569377:builder_ssa.cpp:470-472`（"分支臂写多个声明，join 当元组带过去"），而集成尖同一处是**具名拒绝**（`SsaRefusal::Arm`）。**同一处 `ssa_lowering.plan.toml` 上还留着四代期望句**（集成尖 `arm: perm1` / `036ca59cfb` `loop-carried: nperm` / `aad39fe319` `loop-in-arm: perm1` / `6534569377:190` `arm: nperm`）⇒ 这条语义**还在动**，现在移植等于替作者裁决两棵树的语义。等 `ssa-default-path@6534569377` 落尖，基段与它逐字相同，pick 应零冲突。

机械冲突的解（那时用，先记）：`path_write_check.plan.toml` 与 `arm_join_region.plan.toml` 的 `DU` 取**本笔版本**（尖上没有这两个文件）；报告页那段整段丢；`builder_ssa.cpp` 与 `ssa_lowering.plan.toml` 的语义冲突**不手解**。
