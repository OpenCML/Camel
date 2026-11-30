# SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 1 格。fannkuch 根因（keepCell 把下标里的变量标成 cell）已修在 dm/fannkuch-stale，由决策者合。

## 2026-11-30T14:18+08:00 协调者：extract 的两处守卫只挡住部分形状，W8 缩小件仍红

`eb8cb87fc8` + `ae6d5c0f11` 落码后 `svm` 的流水线输出与直接 `std::fvm` 逐字节相同；但 W8 对齐口径下 `spectral_norm`/`svm` 仍 `PassInternalError`，最小复现 **4 行**（`sync` 里两次 closure 物化）与 **25 行**（函数级 sync + 嵌套 + 张量物化），`cost=rules::default` 也复现。已让 extract 车道把两条钉成 `regress/` 用例，判据是提取后 stdout 与直接 `std::fvm` 逐字节相同；`checkSyncEdges` 不放宽。另：`fannkuch` 在 `--lowering ssa` 下由「具名拒绝」变成 `Unresolved reference`（`:47:1` 声明行），归 `lane-arrangeable` 用最小复现定位是漏绑还是入口该更新。
