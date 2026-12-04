# 放大后的四行：Lang 八格（`nvm`/`fvm`/`jit`/`cpp` × `±opt`）

表 2 上半组放大之后的行，在**新规模**下把 Lang 四档、`std::opt` 两态跑齐。
一格 = 一个程序 × 一个后端 × 有/无 `std::opt`，在 `benchmarks/rq1/matrix/programs.tsv` 给的 `bench` 规模上跑。

## 跑法（一字不改的 matrix-run）

```
set CAMEL_HOME=D:\Projects\Camel-wt\backend-speed\out\latest      # da01878ebe, Release, clean
node benchmarks/cc/paper-data/matrix-run.mjs --ids <row> \
     --backends nvm,fvm,jit,cpp --opt 0,1 --reps 6 --size bench --out <dir>
```

- 核 **`0x1500`**（核 8,10,12）、**High**；`--jobs 1`，起点到终点记 `load`（见下表与 `matrix-runs.csv`）。
- `--reps 6`，**第一次丢弃**（付 loader 与首次分配），其余 5 次给中位与 percentile bootstrap 区间。
- `nvm` 单次 10–24 s，取 `--timeit` 的 `exec`（计时段），**没有**为了好看改小规模。

## 四行的数（`exec` 中位，ms）

| 行 | `nvm` −opt / +opt | `fvm` −opt / +opt | `jit` −opt / +opt | `cpp` −opt / +opt | `load` |
|---|---|---|---|---|---|
| `A1 n=35` | 11527.0 / 11582.9 | 1135.3 / 1127.4 | 34.8 / 35.1 | 20.2 / 21.2 | 4–26 % |
| `A3 n=12` | 14895.4 / 14850.8 | 6415.5 / 6453.4 | 4900.6 / 4900.0 | 397.8 / 380.9 | 2–36 % |
| `A4 n=9` | 24189.0 / 6487.7 | 4935.4 / 3550.2 | 3903.5 / 3067.4 | 654.9 / 640.3 | 9–16 % |
| `B2 steps=240000` | 9968.4 / 9368.0 | 5371.9 / 5365.9 | 3035.8 / 3134.1 | 1830.3 / 1790.8 | 2–53 % |

（`B2` 的规模定在 `steps=240000`：`D-253` 先把整行抬到 `220000`，那一版 Node 只有 `9.9994 ms`（比 10 ms 门槛低 0.6 µs），于是再抬到 `240000` 留出余量；`220000` 与 `33300` 两版都在 git 历史里，`b2-matrix.csv` 是 `240000`。）

## 文件

- `matrix.csv` —— 32 格（4 行 × 8 格）的中位与区间：`median_exec_ms`/`lo`/`hi`，以及 `startup`、`wall` 同口径的中位与区间。
- `matrix-runs.csv` —— **逐次原文**：每格 6 次，第一次保留在表里但 `used` 只算 5 次。
- `a1-matrix.csv` / `a3-…` / `a4-…` / `b2-…` —— 每行单独一份，便于只读一行的人。
- `floor-check.txt` —— `internal/reports/cc-prelim/tools/floor-check.mjs` 对**本目录与 `peers-scale/`** 两张表的机器核：
  `240000` 这一版：**32 格全部达门槛**（八格 Lang 全 ≥10 ms，对端三列也够：Node `11.5616 ≥ 10`、clang `7.0515 ≥ 1`）。**24 格 Lang 里最紧的是 `A1 cpp −opt 20.2 ms`**，仍有 2 倍余量。

## 一个已经踩过的坑（别重踩）

`run_cell.sh` 的期望输出按**尺寸词的字符串**取名（`benchmarks/rq1/matrix/expected/<id>-bench.txt`），
**只在文件不存在时**才用 `reference.py` 生成。所以行放大之后那份参考输出是旧的，八格会全部判 `different`、`used=0`、没有中位。
放大一行时**必须**同时重生成 `expected/<id>-bench.txt`（本批四份已重生成：`a1`→9227465、`a3`→14200、`a4`→6235301、`b2`→`-0.169075164/-0.169077793`）。