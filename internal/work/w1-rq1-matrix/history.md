# w1-rq1-matrix

## 2026-11-30T16:26+08:00 初步版（`lane-ssa-residue` 交）

页：`internal/reports/2026-11-30-rq1-camel-column.cn.md`（原稿在 `D:\Temp\w1-rq1\`，已原样搬入）。

- 提交 `ae852e3c0b`（工作站 Release，`build-info.json` 1505 源文件、clean）；窗口 **16:03:31–16:25:28** 一次跑完三列；**绑核 `2,3`**、High、高性能电源计划（`8c5e7fda…`）、28 逻辑核；`[load]` 72 样本，queue 0–2、cpu 3.6–35.4%（均值 13.3%）。
- 12 程序 × (`std::fvm` / `std::jit` / `std::cpp`) × 3 次，**全部 `same`**；尺寸取 `benchmarks/rq1/matrix/programs.tsv` 的 bench 列；`std::cpp` = `std::cpp std::nop` 后 `clang++ -std=c++20 -O2 -ffp-contract=off`。
- **四条形状（初步，不下结论）**：① cpp 在 11/12 个程序上最快；② `b4 sieve` 是唯一 cpp 更慢的（968.6 → 1,882.1 ms，≈1.9×），jit 与 fvm 几乎同速；③ `c4 pfib 43/25`：fvm **52.9 s** vs jit **1.58 s**（≈33×），本轮最刺眼；④ queens/nbody 三列差距最小（jit 仅快 7–13%）。
- **缺口**：无 `std::prl` 列、无 `std::opt`（opt=1）列；外部参照属 W7。定版要等 12-03 20:00 冻结后按 W1–W11 口径重跑。

**下一步**：`std::prl` 列我批了（5–8 分钟一列，等格 1 的 `ssa-path` 两红转绿之后补）；`opt=1` 列暂不做（它改的是优化流水线，不是"哪个后端跑"，与本文表格的问题不同）。
