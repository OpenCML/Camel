# SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 1 格。fannkuch 根因（keepCell 把下标里的变量标成 cell）已修在 dm/fannkuch-stale，由决策者合。

## 2026-11-30T14:18+08:00 协调者：extract 的两处守卫只挡住部分形状，W8 缩小件仍红

`eb8cb87fc8` + `ae6d5c0f11` 落码后 `svm` 的流水线输出与直接 `std::fvm` 逐字节相同；但 W8 对齐口径下 `spectral_norm`/`svm` 仍 `PassInternalError`，最小复现 **4 行**（`sync` 里两次 closure 物化）与 **25 行**（函数级 sync + 嵌套 + 张量物化），`cost=rules::default` 也复现。已让 extract 车道把两条钉成 `regress/` 用例，判据是提取后 stdout 与直接 `std::fvm` 逐字节相同；`checkSyncEdges` 不放宽。另：`fannkuch` 在 `--lowering ssa` 下由「具名拒绝」变成 `Unresolved reference`（`:47:1` 声明行），归 `lane-arrangeable` 用最小复现定位是漏绑还是入口该更新。


## 2026-11-30T16:55+08:00 读数：两条缩小型钉住，`extract` 在枝上已不坏

`lane/ssa-residue@ae6d5c0f11` + 一笔用例：`test/cases/probe/ssa-residue/extract_sync_fork_{map,nested}.cml` 与 `test/plans/feat/probe/ssa-residue/extract_sync_fork.plan.toml`（id `regress.extract_sync_fork`），5/5 PASS，nested 三路 stdout 同为 `895DCB97…F8F167`（与 plain `std::fvm` 逐字节相同），`cost=rules::default` 同结论。**更正**：原先"`extract` 还坏着"的读数是守卫之前 `04bb6db2cc` 的二进制。`--changed` 对尖 7 红中 `probe.max/avg_reverse` 两条是换底偏差（`pools.plan.toml` 的 `248d0595a9` 不在其祖先里）；对 merge-base `fc7fec05d7` 是 5 红 / 新增 0。已批准换底到现尖，换底后重算 coverage 与 AST 并单独一笔。
