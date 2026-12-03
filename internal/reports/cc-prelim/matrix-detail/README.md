# 矩阵逐次明细与 std::cpp 列的中位

这一目录补的是「中位表漏了 `std::cpp` 列」那件事（`D-1202-670`）。归档里的 `raw.jsonl` 只有进程墙钟（`wall_ms_until_stopped`），没有每次的 `exec_ms` 与编译时间，所以把**算中位用的原始明细**一并放进来，谁都可以复算。

## 文件

| 文件 | 是什么 |
|---|---|
| `cells.csv` | 480 行逐次明细：`program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail`。15 个程序 × 5 后端 × 2 种优化 × 各 3 次重复；`d1` 的 30 行经修订，见下一行 |
| `cells-fix.csv` | `d1` 的修订明细（30 行），**算中位时 `d1` 用这份、不用 `cells.csv` 里的那份** |
| `cells.meta.jsonl` | 每次运行的环境（树、二进制、负载、绑定核等） |
| `perf-matrix-published-max.csv` | 原先发布的那张表（每格取三次重复的 **max**），保留作历史 |
| `../perf-matrix-median.csv` | 每格取三次重复的**中位**（126 格），原 max 收进 `burst_max_ms` 单列 |
| `../perf-matrix-cpp-median.csv` | `std::cpp` 各格的中位/最小/最大/次数 + `compile_plain`/`compile_opt` 的编译时间中位（16 行，算自上面两份明细） |

## 复算方法（两步）

1. **`std::cpp` 列**（`perf-matrix-cpp-median.csv`）：取 `backend == cpp`、按 `program` × `opt` 分组，对每次的 `exec_ms` 取**中位**，同时给最小、最大、次数 `n`；`cpp_compile_*_median_ms` 是对同一组 `compile_ms` 取中位（`n` 一并给出）。
2. **其余各后端**（`perf-matrix-median.csv`）：同样的分组与中位，取值口径相同。

## 口径与已知限制

- 中位一律是**三次重复的中位**（`n=3`），最小/最大是这三次的极值——**不是置信区间**。
- 全部读数取自**工作站**（绑核、进程高优先级、电源计划高性能），不在构建宿主。
- 明细里的 `exec_ms` 是**整执行遍**的墙钟（旧口径）；`D-1202-653` 要求的「驱动程序工作段」口径是另一套读数，见 `matrix-resized-prelim-b<N>` 系列，两者不可混用。
- 原先发布表取 max 造成的偏高：`c4/prl/plain` 中位 `450.9`（发布 `13471.6`，×29.9）、`a1/prl/plain` 中位 `8496.3`（发布 `19270.5`）、`b3/prl/plain` 中位 `15.5`（发布 `23.8`）；其余 123 格发布/中位比为 1.01–1.03。