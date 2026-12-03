# GEMM 门槛扫描：这台机器上**没有交叉点**，`kLibraryMinProducts` 不该动

**一句话结论。** 在 KOGLER-WORKSTATION 上把 `m×k×n` 从 `2^16` 扫到 `2^30`（另加三档更大的），
**OpenBLAS 0.3.20 在每一档都比 canonical 内核慢**——`-t 1` 下 1.06×～2.47×、`-t 20` 下 1.20×～6.18×；
M13 那三行里最大的一种乘积（`1.34e8`，即 `512^3`）在 `-t 20` 下库比 canonical 慢 **1.48×**。
**没有"库开始更快"的那一档可做新门槛**，所以本页不改 `kLibraryMinProducts`、也不开 `dm/gemm-threshold` 代码提交。
另有一条更要紧的：**现行构建根本没链上 CBLAS**，configure 原文是
`CAMEL_TENSOR_BLAS: no CBLAS found (library=CAMEL_CBLAS_LIBRARY-NOTFOUND, cblas.h=CAMEL_CBLAS_INCLUDE_DIR-NOTFOUND); the builtin GEMM is the library path`
——所以在论文的 D 类三行上，"用不到 OpenBLAS"的第一位原因是**这个构建里没有 BLAS**，不是门槛高。

**prelim —— 一次扫描读数，不改任何实现、不改断言。** 表里的比值都是**同一台机器、同一个二进制、同一窗口内逐 rep 交错**测出来的；绝对毫秒不是"静机数"，窗口的 load 在 meta 里。

## 1. 每档两种内核（中位，ms；`ratio = openblas / canonical`）

`-t 1`（20 物理核掩码 `0x0FFF5555`，只给一个线程）：

| m=k=n | 乘积 | canonical | openblas | ratio |
|---|---|---|---|---|
| 40 | 6.4e4 | 0.015 | 0.016 | 1.06 |
| 64 | 2.6e5 | 0.023 | 0.031 | 1.34 |
| 101 | 1.0e6 | 0.049 | 0.068 | 1.38 |
| 161 | 4.2e6 | 0.110 | 0.195 | 1.77 |
| 256 | 1.7e7 | 0.303 | 0.655 | 2.16 |
| 406 | 6.7e7 | 1.069 | 2.443 | 2.28 |
| **512** | **1.34e8** | **1.977** | **4.764** | **2.41** |
| 645 | 2.7e8 | 3.933 | 9.437 | 2.40 |
| 800 | 5.1e8 | 7.321 | 17.609 | 2.41 |
| 1024 | 1.07e9 | 14.819 | 36.651 | 2.47 |
| 1536 | 3.6e9 | 51.273 | 120.874 | 2.36 |

`-t 20`（论文 D 类的线程配置）：

| m=k=n | 乘积 | canonical | openblas | ratio |
|---|---|---|---|---|
| 40 | 6.4e4 | 0.015 | 0.090 | 6.18 |
| 64 | 2.6e5 | 0.024 | 0.129 | 5.45 |
| 101 | 1.0e6 | 0.050 | 0.195 | 3.87 |
| 161 | 4.2e6 | 0.209 | 0.261 | 1.25 |
| 256 | 1.7e7 | 0.357 | 0.429 | 1.20 |
| 406 | 6.7e7 | 0.607 | 0.952 | 1.57 |
| **512** | **1.34e8** | **0.949** | **1.408** | **1.48** |
| 645 | 2.7e8 | 1.453 | 2.313 | 1.59 |
| 800 | 5.1e8 | 2.198 | 3.414 | 1.55 |
| 1024 | 1.07e9 | 3.242 | 5.964 | 1.84 |
| 1536 | 3.6e9 | 9.035 | 16.367 | 1.81 |

**答案**：交叉点**不在** `[2^16, 2^30]` 里，也不在 `2^30` 之上扫到的 3.6e9 处；最接近持平的是
`40^3`（`-t 1`，1.06×）和 `256^3`（`-t 20`，1.20×），两处也都是库更慢。把门槛降到任何一档都只会让 D 类更慢。

## 1b. 两条自检（为什么 14.8 ms 这个数不是测量事故）

- **随 reps 线性**：`1024^3`、`-t 1`、canonical，`reps=1/2/5` 分别 `15.18 / 29.77 / 74.17 ms`
  （每乘积 15.2 / 14.9 / 14.8 ms）⇒ 循环体里的乘积没有被提出循环、也没有被消掉。
- **与同一台机器的参考实现对照**：numpy（同一份 OpenBLAS，`OPENBLAS_NUM_THREADS=1`）`1024^3` f32
  是 **38.2 ms**，与本页库臂的 36.651 ms 相差 4% ⇒ 库臂量到的就是这份 OpenBLAS 的真实速度，
  canonical 内核在这台机器上确实单线程快它约 2.5×。
## 2. 办法（为什么可信、为什么没进仓库）

现行构建没有 CBLAS，`sgemmLibrary` 直接转发 canonical，两种内核根本不同时存在。为测本页：
在**仓库外**做了脚手架——极小的 `cblas.h`、用 `llvm-dlltool` 从 scipy 随带的 OpenBLAS 0.3.20 DLL
（`libopenblas_v0.3.20-571-g3dec11c6-gcc_10_3_0`）生成导入库、并在 `tensor/CMakeLists.txt` 里把两个
cache 变量预置成它，同时让 `libraryPays` 读 `CAMEL_GEMM_FORCE=canonical|library`——**一个二进制出两种内核**，
逐 rep 交错。为了走到库路径，程序要带 `tensor::fuse` pass（它写 `tensor.kernel="library"`），
否则 `@` 停在 canonical 算子、库路径永不被调用。

**这两处临时改动已全部撤除**：`git status` 空、`out/latest` 重新构建成不带 CBLAS 的 Release、`build-info.json` `dirty false`。
`gemm_library_threads()` 在库臂每一格报 1、canonical 臂每格报 0，这是两臂在数据里可区分的方式。

## 3. 与代码注释里那张表的关系

`src/stdlib/tensor/kernels/gemm.cpp` 自己的表（OpenBLAS 0.3.20、一个线程、1024³：库 20.2 ms 对 canonical 24.0 ms）
在本机**不复现**：本机是 36.651 对 14.819。两者不是同一个 OpenBLAS 构建（那张表是在别的机器上取的）。
决策者要的是"同一台机器的两种实现"，所以**以本页为准**；也正是因为这个差异，"照着注释里的线性插值定门槛"会定反。

## 4. 给决策者的判词

1. **不改 `kLibraryMinProducts`**：扫描里没有任何一档支持新门槛；改它只会让 D 类更慢。
   因此也没有 `dm/gemm-threshold` 的代码提交、没有"改后三行"的读数。
   产物的两条直接证据：`out/latest/stdlib/tensor.cmo` 的导入表里没有 `cblas`/`openblas`
   （只有 `libcamel.dll` 与系统 DLL），并且运行期 `gemm_library()` 自报 **`builtin-avx2`**。
2. **D 类用不到 BLAS 的真正原因是构建**：`CAMEL_TENSOR_BLAS=ON` 但 configure 找不到 CBLAS，
   产物里 `sgemmLibrary` 就是 `sgemm`。要让论文 D 类真用 OpenBLAS，得先给构建一个它能找到的 CBLAS
   （本页用的那个 DLL 就是一台机器上现成的候选），那是构建配置的活、另开一条卡。
3. **即使链上了**：本机这种 OpenBLAS 在 D 类尺寸上仍比 canonical 慢（1.48×），所以"链上 BLAS 后 D 类会自动变快"
   也不成立——论文 D 类按 canonical 写是当前实现下的正确描述。

## 5. 协议、机器、文件

- 程序：仓库外的探针 `zeros::<f32>([m,k]) @ zeros::<f32>([k,n])` 求和，`time::timed` 包 5 次乘积再除 5；
  `std::fvm` + `tensor::fuse`。
- 跑法：`camel <probe> tensor::fuse std::fvm -t {1,20} --arg m=… --arg k=… --arg n=… --arg reps=5`；
  每跑绑核 `0x0FFF5555` + `High`；每档 5 rep，rep 之间按 (线程, 内核) 交错。
- 机器：KOGLER-WORKSTATION（`KOGLER-WORKSTAT`），Intel i7-14700K，20 物理核 / 28 逻辑，63.7 GB。
- 二进制：本工作树（`fix-opt-variant`）的 `out/latest` **Release**，`camel --version` =
  `Camel v0.2.50 (Build 060b20f37a2b_promotion/130_605_g48277b03e0)`，即 `_g48277b03e0` 那棵
  （与该树的 `e71c4905f4` 只差 prl 页那三个文档文件）；扫描期间它是**临时带 CBLAS 的 Release**，
  扫完撤净脚手架后重建为干净的无 CBLAS Release。**不是** `F_c2` 那两枚；
  本页只比同一台机器上两种内核，**不作任何跨机结论**（页里也没有跨机单元格）。
  撤净后的干净构建上复核了 canonical 臂：`1024^3`、`-t 1`、`reps=1/2/5` 为
  15.18 / 29.77 / 74.17 ms，与扫描里的 14.819 ms/乘积一致。
- 窗口：`06:39:15 .. 06:42:10`（8 档）与 `06:43:00 .. 06:44:11`（另 3 档）；load 逐 rep 记在 CSV 里。
- 数据：本目录 `gemm-threshold.csv`（22 行 = 11 档 × 2 线程组）与 `gemm-threshold.meta.json`。