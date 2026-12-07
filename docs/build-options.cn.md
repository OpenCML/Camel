# CMake 编译选项

[English](build-options.en.md) | 中文简体

Camel 将可配置的 CMake 选项集中在 `cmake/Options.cmake`，并在配置阶段打印 **`============ Build options: ============`** 区块，便于对照 CI 与本地构建。

## 选项来源

| 机制 | 说明 |
|------|------|
| **`cmake/options.json`** | 选项清单与默认值（供脚本与 `npm run config` 使用） |
| **`.camel-opts.json`** | 用户持久化覆盖；首次运行 `npm run config` 或构建脚本时会从 `options.json` 生成 |
| **`npm run config`** | 交互式切换 `ON`/`OFF` 并写入 `.camel-opts.json` |
| **`npm run build` / `debug` / `profile`** | 通过 `scripts/cmake-opts.js` 读取上述文件，向 CMake 传入 `-D<选项名>=ON` 或 `OFF` |

直接调用 CMake 时，也可手动传入 `-DENABLE_FASTVM_JIT=OFF` 等；未传的选项使用 `Options.cmake` 中的 `option()` 默认值。

## 当前选项一览

配置输出中的名称与下列一致（布尔值为 CMake 的 `ON` / `OFF`）。

### `ENABLE_FASTVM_JIT`

- **含义**：是否为 x64 目标启用 FastVM 的 JIT（机器码生成）。
- **注意**：非 x64 或选项为 `OFF` 时，配置日志会标明 `OFF`（含平台原因时另有说明）。
- **实现**：通过 `add_platform_option` 同时设置编译宏（如 `ENABLE_FASTVM_JIT`、`JIT_TARGET_X64`）。

### `CAMEL_ENABLE_PYTHON`

- **含义**：是否构建 Python 嵌入相关产物：`python.cmo`、`pyplot.cmo`、`py_bridge*` 等（需要本机具备 Python **开发**布局：头文件与导入库；详见 `lib/python/` 的探测逻辑）。
- **实现**：普通 `option()`，**不**通过 `add_bool_option` 注入全局 `CAMEL_ENABLE_PYTHON=0|1` 编译宏；仅控制是否 `add_subdirectory(lib/python/)` 与（在开发环境可用时）`lib/pyplot/`。
- **环境覆盖**：若设置 **`CAMEL_SKIP_PYTHON`** 为 `1`、`ON`、`YES`、`TRUE`（不区分大小写匹配规则以 `Options.cmake` 为准），配置阶段会将 **`CAMEL_ENABLE_PYTHON` 强制为 `OFF`**（写入缓存，优先级高于此前缓存值）；用于 CI 或无需 Python 模块的构建。
- **运行时的另一个开关**：`CAMEL_PYTHON_INHERIT_HOST_PYTHONPATH=1`（`1`/`true`/`yes`/`on`，不分大小写，判据在 `src/stdlib/python/embed.h` 的 `envFlagEnabled`）让内嵌解释器**保留并继承宿主的 `PYTHONPATH`**；不设时那个值不进入内嵌解释器。它与上面的构建选项无关，是运行时读的。

### `CAMEL_TARGET_ARCH`

- **含义**：`libcamel` 面向的指令集。取值是字符串而非布尔值，因此不在 `cmake/options.json` / `npm run config` 中。
  - `native`（默认）：`-march=native`（x86-64 上另加 `-mfma`，即历来的本地构建参数）。在构建机上最快；换到缺少某项特性的 CPU 上可能触发非法指令。
  - `baseline`：不加 `-march`，使用编译器对该目标的默认基线（x86-64 上只有 SSE2）。
  - 其他取值原样作为 `-march=<取值>` 传入，例如 `x86-64-v2`、`x86-64-v3`、`haswell`。
- **设置方式**：直接调用 CMake 时传 `-DCAMEL_TARGET_ARCH=<取值>`；经 `npm run build` / `debug` / `profile` / `pypi:rollup` 构建时设置**环境变量 `CAMEL_TARGET_ARCH`**。环境变量只在当次配置中优先于缓存，不写回缓存，取消后即回到缓存值（默认 `native`）。
- **作用范围**：只影响 `libcamel`。各模块（`*.cmo`）与工具不带 `-march`；tensor 模块把 AVX2/AVX-512 内核编译成独立单元，运行时经 CPUID 检测后选用。FastVM JIT 只生成 SSE2 标量指令。
- **发布包**不得使用 `native`；`.github/workflows/build-pypi.yml` 中固定了取值。
- **舍入不随它变化。** 全部代码以 `-ffp-contract=off` 编译：无论 `-march` 允许什么，`a * b + c` 都不合并为一次乘加，于是程序在各平台上打印相同的数（`docs/design-principles.cn.md` 11.5；arm64 总有 FMA，Clang 默认会合并）。只有 tensor 的 GEMM 与一元运算单元重新打开合并（`lib/tensor/CMakeLists.txt`）；它们在有 FMA 的处理器上都合并，因此 x86-64 的 AVX2/AVX-512 单元与 arm64 的可移植单元算出相同的位。

### 无 Python 开发环境时

- `lib/python/` 在检测到无法构建 `python.cmo` 时会跳过；`CAMEL_PYTHON_DEV_AVAILABLE` 为假时，根工程不会添加 `lib/pyplot/`，避免 `find_package(Python3 REQUIRED)` 失败。

## `onnx::run` 用的 ONNX Runtime（`npm run fetch-ort`）

`onnx::run` 把模型交给 ONNX Runtime 执行。构建既不编译也不链接它：`run` 在执行时才打开共享库（`src/stdlib/onnx/ort_library.h`）。所以它不是 CMake 选项；没有它的构建在任何平台都能成功，只是 `run` 返回它的错误值（"onnx: cannot load libonnxruntime.so; tried ..."），需要运行库的用例跳过。

- **取得**：`npm run fetch-ort` 从 PyPI（Microsoft 在那里发布）下载 `scripts/ort-release.json` 钉住的那一个版本（每个平台一条：版本、URL、SHA-256；支持 Linux x64/arm64、Windows x64/arm64），SHA-256 不符就拒收，然后把共享库解到 `.cache/onnxruntime/`。每次下载限时 5 分钟、最多试 3 次；都失败时报出 URL 并停下，可以换别的途径下载后用 `npm run fetch-ort -- --archive <文件>` 交给它，照样按钉住的 SHA-256 核对。这是唯一会下载的一步，且只在你要求时运行。不使用 Conan Center 的 `onnxruntime`：它的配方从源码构建静态库并带上 Boost、Protobuf，没有与本配置匹配的预编译包，而 `run` 加载的是共享库。
- **打进安装**：`collect-out`（`npm run build` 的最后一步）把取来的库拷到 `out/<tag>/lib`（Windows 为 `onnxruntime.dll`，Linux 为 `libonnxruntime.so.1`），`run` 最先找这里。没取过时，退到 `VIRTUAL_ENV`、`CONDA_PREFIX` 或 `PATH` 上 Python 解释器已装的 `onnxruntime` wheel；两者都没有就打印警告，安装里不带运行库。
- **关掉**：不运行 `fetch-ort`，也不在上述解释器里装 `onnxruntime`。`out/latest/bin/camel` 照旧运行。

## 与缓存的关系

CMake 会缓存布尔选项。若曾经关闭过 `CAMEL_ENABLE_PYTHON`，再次打开需要：

- 显式传入 `-DCAMEL_ENABLE_PYTHON=ON`，或  
- 在 `.camel-opts.json` 中改为 `"ON"`，或  
- 删除 `build/`（或相应构建目录）后重新配置。

仅设置 `CAMEL_SKIP_PYTHON` 为空或取消该环境变量**不会**自动把已缓存的 `OFF` 改回 `ON`；需按上一条之一刷新。

## 选项进了构建戳，`-NoBuild` 会因此拒绝复用

一次构建在 `out/<tag>/build-info.json` 里记两样东西：源码内容指纹（哪些字节被读进产物）和
**构建选项**（这些字节是以什么配置编译的，`scripts/common.js: buildOptions`）。选项值来自
`.camel-opts.json`，而那个文件是 git-ignored——任何指纹都覆盖不到它，所以只能单独记。

于是"同一棵树、只差 `ENABLE_FASTVM_JIT`"的两次构建是两个不同的安装：源码指纹相同，选项指纹不同。
`camel-remote.ps1 -NoBuild`（主机上跑 `scripts/build-info.js check`）两边都要相符才复用；只有选项动了
时它打印动的那一项并拒绝：

```
  build options that moved: 1
    ~ ENABLE_FASTVM_JIT: built OFF, a rebuild would use ON
```

记进去的只有**真会改变产物**的东西：`cmake/options.json` 各选项的生效值、`Options.cmake` 认的两个环境
覆盖（`CAMEL_TARGET_ARCH`、`CAMEL_SKIP_PYTHON`）、平台（`add_platform_option` 按处理器改宏）与编译器
选择。构建类型（`config`）也在戳里，但它不在选项指纹里：`check --tag debug --config Debug` 会比，
`out/debug` 由 `npm run debug` 独占，而 `out/latest` 同时放 Release 与 RelWithDebInfo，`-Tier debug
-NoBuild` 又是"只验不建"（默认 `-Config Release`）——在那里按配置判会拒绝一个正确的安装。时间戳、绝对
路径、用户名不进；ccache 不进（缓存交回的字节与它收到的一样）；clang 的**版本**也
不进——探版本会让 `-NoBuild` 依赖 `PATH`，换一次工具链就废掉每个安装（这条是否该改，尚无定论）。

## 相关文档

- 根目录 **`AGENTS.md`**：构建命令约定、运行时环境与日志等（与 `CMake` 选项互补）。
- **`docs/npm-scripts.md`**：`npm run config` 与构建脚本说明。
- **`docs/pypi-packaging.md`**：PyPI wheel 与 Python SDK 布局（与嵌入模块构建策略不同处见该文）。
