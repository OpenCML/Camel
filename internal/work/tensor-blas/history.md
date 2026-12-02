# OpenBLAS 运行时打开：tensor 的 GEMM 可选加速，零编译期依赖、找不到回落内置内核

## 2026-12-02T18:56+08:00 协调者：阶段

立项，当前阶段：开发。

## 2026-12-02 19:20（协调者）立项与第一笔：删掉一段从未生效的编译期配置

- **立项来由**：负责人定用 OpenBLAS，并追问能否做成外挂、不随核心重编 ⇒ 定为**运行时打开**（照 ONNX Runtime 与 tiles 的 CUDA 驱动那套）。六条判据见 `item.toml`。
- **开工前发现的第一件事（改变了这件事的性质）**：`CAMEL_TENSOR_BLAS` 默认 ON、`find_package(BLAS)` 在 Linux 构建机上**真的找到了** `/usr/lib/x86_64-linux-gnu/libopenblas.so`，但产物里**从未引用过它**：
  ```
  ldd / readelf -d bin/camel  → 无 blas NEEDED
  nm -D --undefined-only | grep -i cblas → 无
  strings -a bin/camel | grep -i 'cblas_\|openblas' → 无
  ```
  ⇒ `CAMEL_TENSOR_USE_CBLAS` 分支根本没编进来，**一直是内置内核**（Windows 侧本来 `NOTFOUND`，两边同口径）。所以判据①"零编译期依赖"在当前树上**不成立**（配置真在跑），但它**从未影响过任何读数**。
- **第一笔 `85652c1189`**（基当尖 `2e5350a36b`）：`Options.cmake` −7、`options.json` −6、`tensor/CMakeLists.txt` −41/+4 —— 整段 `find_package(BLAS)/find_library/find_path/target_link_libraries/compile_definitions/message` 删净，换成三行"运行时打开、构建期不找不链"的说明。**分两笔的理由**：第一笔零行为变化、可独立回滚；`gemm.cpp` 的 6 处死分支与 `#include <cblas.h>` 留到第二笔随"替换成运行时 `CblasApi`"一起删，避免"宏没了、分支还在"的中间态。
- **两处裁定**：① `CAMEL_TENSOR_BLAS` **整个删掉**（不是改成默认 OFF——留开关就永远有两个构建配置、读数 meta 说不清），② 强制内置的旋钮是**调度 pass 的 `gemm=auto|builtin`**（挂 `std::nvm/fvm/jit/prl`，`setGemmImpl` 与 `setGemmThreads` 同层），不挂 `tensor:fuse`/`tensor:echo`。
- **第二笔要改的一处设计**（判据③）：现在的 `sgemmLibrary` 在 `libraryPays`（`M*N*K ≥ 2^30`）为真时把行块分给张量池、库侧单线程——那是为单线程 cblas 设计的。运行时 OpenBLAS 来了再设 `-t` 就会**两套池叠加**，所以用运行时 OpenBLAS 时**不做行块切分**（整块一次调用、OpenBLAS 线程数 = `-t`），行块切分只留给"库不在、落内置"那条。
- **读数档案补注已落**（`internal/reports/2026-12-02-mlp-five-segments.cn.md`）：该选项已删；历史读数里的 `ON` 指当时配置；**本页所有读数都是内置内核算的、两平台同口径**。

## 2026-12-02 19:30（协调者）第一笔的证据 A 与一处更正

- **第一笔 amend 为 `338623714d`**（同树，只改正文）：正文尾部落定"两个事实 + 机制待那一跑钉死"，不预设"配置陈旧"还是"定义没到那个翻译单元"。**机制句不给推测**，因为两条都还不能证。
- **证据 A（Windows 工作站，本来就没有 `cblas.h`）三条全过**：
  ```
  npm run build            → [DONE] Release build completed，错误 0
  日志 CAMEL_TENSOR_BLAS 命中 = 0        （删选项后 configure 不再打印它）
  dumpbin /DEPENDENTS out\latest\bin\camel.exe        → 无 blas/lapack
  dumpbin /DEPENDENTS out\latest\stdlib\tensor.cmo    → 无 blas/lapack
  ```
  **第二条 `dumpbin` 才是关键的**：GEMM 代码在 `tensor.cmo` 模块里，不在 `camel.exe`。
- **一处必须记的更正（方法上的错）**：先前那三条反证（`nm`/`strings`/`readelf`）量的对象是 **`bin/camel`**，而 `cblas_sgemm` 本来就不该出现在可执行文件里——**对象选错，那三条不能作为"从未生效"的依据**。改用模块产物重读，并把这条写进交回。
- **另一件附带事实**：`gcpac` 那棵树的 `out/latest` **缺 `tensor.cmo`、`lib/*.so` 也为空** ⇒ 那不是一个可信安装，此前从它得出的任何"模块级"结论都要打问号。
- **下一步（今晚）**：① Linux 侧 `camel-remote` 编一次，对 `stdlib/tensor.cmo` 做 `readelf -d`/`nm -D`/`strings`（既是钉死机制的那一跑、也是判据①的证据 B）；② 趁 20:00 bounds 窗之前的空档，用现成二进制把**效率基线八组**（`n=1024/2048` × `-t 1/8/16/20`）量出来，复现决策者给的基准 `cpu/wall 5.47`（`-t 16`、`n=1024`），判据是修到 **≥12**；③ 之后才是运行时打开那笔。

## 19:15-19:27 效率基线八组，与 §4 那格对不上
- 产物 `D:\Temp\tblas\out\latest`（`revision 338623714d`，删选项那一笔的 Windows 产物）、`benchmarks/cc/paper-data/mlp-e-size.cml`、整进程 `TotalProcessorTime` 除以墙钟、3 rep 取中位、未静窗标 prelim。
- `-t 16`：n=1024 得 wall 14 687 / cpu 100 469 / 比值 **6.71**；n=2048 得 42 458 / 261 500 / **6.17**。`-t 1` 的两格是 0.95 与 0.97（sanity 通过）。
- 与 §4 那格逐项比：§4 是 wall 18 255 / cpu 99 922 / 5.47，即 cpu 几乎相同、wall 快了 20%，所以 5.47 的差来自 wall，`5.47 是当前事实`不成立。
- 三个结构性读数：并行度饱和（`-t 16` 与 `-t 20` 墙钟 14.7 vs 14.1 s、cpu 100k 到 110k）；总 CPU 随线程数涨 274%（26.9k 到 100.5k）；n=2048 也卡在 6.2 到 6.7。
- 机制假设（有行号）：`workers = clamp(flops/kFlopsPerWorker, 1, numThreads())`，n=1024 的 67.1 MFLOP 让 workers=16，`-t 20` 也只有 16 个有活；每线程约 42 微秒的活；墙钟从 `-t 8` 到 `-t 20` 不降而 cpu 线性涨，排除串行段，指向每个 chunk 各自 packB 同一份 B 面板（`gemm_blocked.inl:311-331`）。
- 判据随之改（`D-1202-230`）：不看 cpu 除以 wall，看墙钟加速比——同一枚二进制、`-t 16` 相对 `-t 1`，n=1024 至少 8 倍、n=2048 至少 10 倍；当前分别是 1.86 与 2.59。理论地板是 cpu(t1) 除以 16：1.63 s 与 7.1 s。重复 packB 无论判据如何都要修。
- **探针的第一次结果反而否掉了上面的机制**：`test/tools/gemmprobe` 的相位表写死的是 m=512 那一族形状（`gemm_probe.cpp:520-524`），不含 MLP 的 `32 x n x n`；在这些大 M 形状上 chunk 从 8 到 16，cpu 与 wall 都下降（`512x256x512` 的 wall 0.64 到 0.58、cpu 0.64 到 0.28），只有小形状 `256x64x256`（chunks 不变）两者都涨，那是线程唤醒开销。⇒ **重复打包不是这批形状的瓶颈，MLP 的 M=32 形状仍未验证**。下一步是按决策者令给探针加 MLP 形状（`m=32,n=1024,k=1024` 与 `n x 32 x n`）再在工作站静窗量。该跑误在构建机上做（`load=125.4`），时间读数按铁律 22 作废，只用其相位结构。

## 19:47 判据①的 Linux 半边成立；「那门选项从没生效」的说法撤回
- **证据 B**（`/home/zjwei/camel-work/tblas` 全量构建 137 s、exit 0，产物 `out/latest/stdlib/tensor.cmo` 2 345 904 B）：`readelf -d` 的 NEEDED 里无 blas/lapack、`nm -D --undefined-only` 无 `cblas`、`strings -a | grep -ic 'cblas|openblas'` = 0、configure 日志里 `CAMEL_TENSOR_BLAS` 出现 0 次。⇒ Linux 侧零编译期依赖成立。该跑 `1m` 负载 100.26，`camel-remote` 自己也提示读数不可比 ⇒ **只作「有没有依赖」的读数、不作时间读数**（铁律 22）。
- **机制判为 (b)**（旁证推断，非旧尖编译行原文）：`gemm.cpp` 的编译行里有 `-DCAMEL_TENSOR_HAS_AVX2_UNIT=1`，它与被删的 `-DCAMEL_TENSOR_USE_CBLAS=1` **同目标同挂法**（`src/stdlib/tensor/CMakeLists.txt:95` 与被删的 `:123`，都是 `target_compile_definitions(tensor_cmo_objects PRIVATE …)`）⇒ 该目标上的定义会到达 `gemm.cpp` 的 TU；configure 打印的 `library GEMM is …/libopenblas.so` 位于同一个 `if` 内。⇒ 宏到达了 TU，而产物无 cblas ⇒ **不是「定义没到 TU」，是「被测安装不是那次 configure 的产物」**。
- **撤回**：唯一被量过的 Linux 样本 `gcpac/out/latest` **不是构建树**（无 `cmake/`、无 `src/stdlib/tensor/CMakeLists.txt`、缺 `tensor.cmo`、`lib/*.so` 为空，只是散落的产物副本）⇒ 此前据它写下的「该选项从未生效」「两个平台同一口径」都是**假结论**，已撤。删除该选项的理由是**形态**（要零编译期依赖、运行时打开），**不是它失效**；它的有效性从未被一份可信产物质证过。
- 随之两处叙述已改：报告页 `internal/reports/2026-12-02-mlp-five-segments.cn.md` 的后记（§(b)）改成「Windows 那一列是工作站构建（`-- Could NOT find BLAS`）⇒ 内置内核；**Linux 构建机上的 GEMM 后端未经核实**」，并注明先前「从未生效」已撤；**凡在构建机上量的读数，meta 里 GEMM 后端一律写「未核实」**。
- OpenBLAS 的安装**: **不加持久 `PATH`**。主树里 `CAMEL_TENSOR_BLAS` 还在时，一旦 `PATH` 里有 openblas，任何新构建都会被 `find_package(BLAS)` 链上 cblas ⇒ `tensor.kernel=library` 第一次在 Windows 生效，读数口径无声改变。改为**每次读数在进程内给 `PATH`**（Linux 同理 `LD_LIBRARY_PATH`），「同一版本」由 `TENSOR_GEMM.version` 读数证明、不靠路径位置。工作站与构建机都是 `scipy-openblas32 0.3.34.481.6`（LP64，两枚 wheel 的 sha256 与 PyPI 逐位一致）；两处版本串相同、`MAX_THREADS` 24 与 64 不同（照实写）。容器一处为书面步骤（Docker 守护进程未就绪）。
- 判据 `cpu/wall ≥ 12` 已废（`D-1202-230`），改按墙钟加速比；探针 `test/tools/gemmprobe` 的 include 路径与「Never on the workstation」一句已修成一笔（`7ec658ca96`），并加了 MLP 四形状。
