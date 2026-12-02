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
