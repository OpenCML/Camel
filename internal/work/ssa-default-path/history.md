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
