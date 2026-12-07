# 环境变量台账（0.3.0 第 1 周）

这份台账只做一件事：**把「一个进程会读哪些环境变量、读在哪一行、没设时它是怎么活的」写成可以逐行核对的一页**，不改任何语义、不改任何代码。

写作口径取自 `docs/technical/47_command_line_over_environment.md` 第 1 节：**环境只决定一个 run「是什么」（安装在哪儿、工具链在哪儿），不决定它「做什么」**；决定「做什么」的必须是命令行、pass 参数或构建选项。因此本页把每一行标出它属于哪一面 —— **运行时 / 构建期 / 测试台** —— 凡是「运行时为了改变行为而读」的，就是设计原则 9.3 要收掉的那一类，列在此处备查。

**判定「读不到时的行为」只认代码里写的那条路**（默认值、回落到哪儿、以及那个回落值会不会刚好看起来对 —— 设计原则 13：一个值若不是用户给的那个，就不要把它当成用户给的那个）。

## 1. 数（判据先行）

| 面 | 行数 | 说明 |
|---|---|---|
| 运行时（产品面：`camel`、生成的程序、内嵌 Python、tiles） | **24** | 其中 1 行是「名字由调用方给」的运行时接口 `env.get_env` |
| 构建期（CMake / 打包） | **8** | 只影响产物怎么编，不影响一个已编好的程序怎么跑 |
| 脚本与测试台（`scripts/`、`internal/tools/`、`test/`） | **120 个名字**（其中 `CAMEL_*` 61 个） | 不进本台账正文：它们随脚本一起死，不是产品面；只在第 6 节留名 |
| **同名两处读、取值或回落不一致** | **5 条**（S1–S5；其中 S1 已由实测驳回，第 4 节留痕） | 缺陷类，原文照贴，**本页不修** |

**S1 已由实测更正如上（判据先量后改）**：第 4 节 S1 的首版记录「两个加载器找 `lib/`，安装里没有」被实测驳回 —— `lib/` 是第三方运行时目录，安装器照 `ort_library.h` 把 `onnxruntime.dll` 放进去；原句不删，正文写成「原记录为 X，实测为 Y」。

守卫读数（`test/tools/check-env-switches.mjs`，第 72 行 `LEDGER`）：

```
PASS no environment switch outside the ledger: 6 CAMEL_ reading(s) accounted for, 6 line(s),
     2 reading(s) of CAMEL_HOME, 3 reading(s) of someone else's variable ignored
```

这条守卫的账是「`getenv` 的调用点」，不是变量名：6 行允许的读点之外，一个新 `CAMEL_*` 读点会让它红；一行允许的读点消失了也会让它红。所以本页第 2 节与它的关系是：**守卫管「还允许读哪些点」，本页管「每个点读了什么、没设时怎么办」**。

## 2. 运行时读的（产品面）

「默认值」一栏写的是**变量没设时那个参数的取值**，不是「变量默认等于多少」。

| 名字 | 读的位置（`path:line` + 符号） | 默认值 | 读不到时的行为 | 面 |
|---|---|---|---|---|
| `CAMEL_HOME` | `src/kernel/include/camel/utils/install_layout.h:176`（`camelHomeProblem`）、`:211`（`resolveInstallRoot`）；经 `getEnv` 读，`src/kernel/include/camel/utils/env.h:58` | 未设 | 安装根改为从「`libcamel` 所在目录」推：所在目录名为 `libs`/`bin` 时取它的父目录；否则取可执行文件目录（名为 `bin` 时取其父目录）；两者都拿不到 ⇒ **抛错并退出**（`install_layout.h:236-238`），不拿当前目录顶替（`:202-205` 明确写了这一点）。设了但不合法 ⇒ `camelHomeProblem` 报错并退出（`:182-195`） | 运行时 |
| `CAMEL_HOME`（加载器一侧，另一处读法） | `src/stdlib/onnx/ort_library.h:276`（`candidates`）、`src/stdlib/tensor/kernels/openblas_library.cpp:165`（同名函数） | 未设 | 只查系统加载器（Windows `PATH`、Linux `LD_LIBRARY_PATH`）；设了 ⇒ 先查 `$CAMEL_HOME/lib`（Windows 另查 `$CAMEL_HOME/bin`）——`lib` 是**第三方运行时目录**，安装器把 `onnxruntime.dll` 放在这里（S1 已更正；原记录称它与 `libs` 冲突） | 运行时 |
| `CAMEL_PACKAGES` | `src/kernel/include/camel/utils/install_layout.h:270`（`appendEnvList`，`:263-267`） | 未设 | 不追加任何模块根；设了 ⇒ 按 `;`（Windows）/`:`（其它）切分，逐条追加，相对路径按入口目录解析 | 运行时 |
| `CAMEL_STD_LIB` | `src/kernel/include/camel/utils/install_layout.h:274`（`buildModuleSearchPaths`） | 未设（命令行 `-I` 优先于它） | 用安装根的 `stdlib`；设了 ⇒ 追加该目录。**不查存在性**（`:93-109` 的 `pushUniquePath` 只做去重），指向错的目录时模块根就指向空气，直到 import 才报「找不到」 | 运行时 |
| `CAMEL_TIME` | `src/stdlib/std/cpp/include/camel/standalone/core.h:241`（`run`） | 关 | 不打印；设了（任何非空值，含 `0`）⇒ 程序退出时向 stderr 写一行 `camel-time exec_ns=<n>`。**只对 `std::cpp` 生成的程序生效，`camel` 自己不看它** | 运行时（生成的程序） |
| `CAMEL_TIME_PHASES` | `src/kernel/utils/phase_timer.cpp:219`（`enableFromEnvironment`） | 关 | 不记录任何 phase；设了 ⇒ 按该路径写 JSON 报告；写不出 ⇒ 向 stderr 说一句 `camel: cannot write the phase report to <path>`（`:336-339`），退出码不变 | 运行时 |
| `CAMEL_STARTUP_PROFILE` | `src/tools/camel-cli/config.cpp:733`（`parseArgs` 附近） | 关 | 不打印 `ARGS <stage> <us>`；设了（任何非空值，含 `0`）⇒ 每个启动阶段向 stderr 打一行微秒数 | 运行时（CLI） |
| `CAMEL_CPU_REPORT_FD` | `src/tools/camel-cli/cpu_report.cpp:49`（`installCpuReport`），仅非 Windows | 关 | 不装 `atexit` 报告；设了 ⇒ 读成十进制 fd，**读完立刻 `unsetenv` 自己**（`:55`），非数字或 fd 不在 3..1023 ⇒ 什么都不做、不报错（`:56-58`）；fd 合法但没人读那一端 ⇒ 同样无声 | 运行时（CLI） |
| `CAMEL_DB_WORKER_PORT` | `src/tools/debugger/src/worker.cpp:191`（worker 入口）、`src/tools/debugger/src/core/debug_core.cpp:116`（`emitEvent` 的标记分支） | 无 | worker：空或 `atoi<=0` ⇒ stderr `CAMEL_DB_WORKER_PORT not set or invalid.` 后 `return 1`；网关：该变量非空时才向 stdout 写任务日志标记 | 运行时（调试器） |
| `CAMEL_TILES_NVRTC` | `src/stdlib/tiles/src/cuda_backend.cpp:84`（`nvrtcPaths`） | 编译期常量 `CAMEL_TILES_CUDA_NVRTC` | 只用编译进去的那条路径 + （Windows）`CUDA_PATH` 扫 `bin/x64`、`bin`；设了 ⇒ 它排第一 | 运行时（tiles） |
| `CAMEL_TILES_TEST_INVALIDATION` | `src/stdlib/tiles/src/region_test_pass.cpp:472`（`RegionOutlineTestPass`） | 关 | 测试 pass 不做那组不变量检查；设了 ⇒ 每轮做 `checkBindingKinds`/`checkInvocationTemplate`/`checkIntegerArrayBindings`/`checkNestedBindings` | 运行时（测试 pass，随 tiles 发货） |
| `CAMEL_TILES_TEST_I64` | `src/stdlib/tiles/src/region_test_pass.cpp:530`（同上） | 关 | 不打印 `TILES_I64 ...`；设了 ⇒ 打印一次 `i64LeafReport()` | 运行时（测试 pass） |
| `CAMEL_PYTHONPATH` | `src/stdlib/python/embed.h:279`（`ensure_extra_python_paths_in_path`） | 空 | 不往 `sys.path` 前插任何东西；设了 ⇒ 逐条前插（缺的补在最前） | 运行时（内嵌 Python） |
| `CAMEL_PYTHON_INHERIT_HOST_PYTHONPATH` | `src/stdlib/python/embed.h:282`、`:303` | 关 | `PYTHONPATH` 被**清空**（`ScopedEnvVar("PYTHONPATH", nullopt)`），宿主包不进来；设为 `1/true/yes/on`（大小写不敏感，`:62-68`）⇒ 保留并接上宿主 `PYTHONPATH` | 运行时（内嵌 Python） |
| `CAMEL_PYTHON_INHERIT_HOST_ENV` | `src/stdlib/python/embed.h:300`、`:371` | 关 | `PYTHONHOME` 被清空；设真 ⇒ 整个宿主 Python 环境原样继承（连 `PYTHONPATH` 是否清空也一起跳过） | 运行时（内嵌 Python） |
| `VIRTUAL_ENV` | `src/kernel/core/module/dynamic.cpp:113`（`collectPythonCandidateDirs`）、`:205`（`detectActivePythonVersionTag`）、`src/stdlib/python/embed.h:97`（`activeVenvPath`）、`src/stdlib/python/module.cpp:68`（日志） | 无 | 退回 `CONDA_PREFIX`；两者都没有 ⇒ 不追加 venv 目录、版本标签无从判定（`nullopt`），日志记 `env=none` | 运行时（Python 模块解析） |
| `CONDA_PREFIX` | 同上四处（`dynamic.cpp:115`、`:221`、`embed.h:100`、`module.cpp:69`） | 无 | 只在 `VIRTUAL_ENV` 为空时被采用；两处顺序一致（S5 讲「采用的集合」不同） | 运行时 |
| `PYTHONPATH` | `src/stdlib/python/embed.h:283`（仅当上一个开关为真才读） | 空 | 默认**不读、而是清空**（`:303`）；只有 `CAMEL_PYTHON_INHERIT_HOST_PYTHONPATH` 为真时才接上 | 运行时 |
| `PYTHONHOME` | 不读；只在 `src/stdlib/python/embed.h:302` 被 `ScopedEnvVar` 清空 | 无 | 默认对宿主不可见（`CAMEL_PYTHON_INHERIT_HOST_ENV` 为真除外） | 运行时（写而不读） |
| `NO_COLOR` | `src/kernel/core/error/diagnostics/render.cpp:77`（`autoColorFor`） | 未设 | 按 fd 是否是终端决定上不上色；设成任何非空值 ⇒ 不上色（`NO_COLOR=` 空串等于没设，`render.cpp:78-80`） | 运行时（诊断渲染） |
| `OPENBLAS_NUM_THREADS` / `MKL_NUM_THREADS` | `src/kernel/include/camel/init.h:61-63`（`initialize` 的 `call_once`） | 未设 ⇒ **由 Camel 写成 `1`** | 未设时被写成 `1`（保证进程只有一个线程池）；用户自己设了 ⇒ 不覆盖，于是 BLAS 又有一个池、`-t 1` 也挡不住 —— 这就是「用户设了一个看起来对的值，程序反而换了一个行为」的那类 | 运行时（启动期） |
| `CUDA_PATH` | `src/stdlib/tiles/src/cuda_backend.cpp:89`（`nvrtcPaths`）、`src/stdlib/tiles/src/mixed_gemm.cpp:36`（`openLibraries`） | 无 | 不扫 CUDA 安装；设了 ⇒ Windows 上扫 `bin/x64` 与 `bin` 找 `nvrtc64_*`/`cublas64_(13|12)` | 运行时（tiles） |
| `CXX` | `src/tools/camel-cpp/main.cpp:49`（`compiler`） | Windows `clang++`、其它 `c++`（`:52-56`） | 用上面的默认；设了（非空）⇒ 原样作为编译器 | 运行时（`camel-cpp` 工具） |
| **任意名字**（`env.get_env`） | `src/stdlib/env/operators.cpp:31`（`__env_get_env__`，经 `getEnvIfSet`） | `null` | 变量未设 ⇒ `null`（`Nullable[String]`）；设成空串 ⇒ 空串（不是 `null`） | 运行时（程序自己的接口） |

## 3. 构建期读的

| 名字 | 读的位置 | 默认值 | 读不到时的行为 | 面 |
|---|---|---|---|---|
| `CAMEL_SKIP_PYTHON` | `cmake/Options.cmake:70` | 不跳 | 正常找 Python 开发布局；值匹配 `^(1\|ON\|YES\|TRUE)$` 才关掉 Python 嵌入。**`on`/`yes`/`true` 不匹配（CMake 的 `MATCHES` 区分大小写）** —— 见 S4 | 构建 |
| `CAMEL_TARGET_ARCH` | `cmake/Options.cmake:122` | 用缓存值 `native` | 用 `CAMEL_TARGET_ARCH` 缓存项；设了非空 ⇒ 只覆盖本次配置，不写回缓存 | 构建 |
| `CUDAToolkit_ROOT` | `cmake/TilesCuda.cmake:76` | 未设 | 退回 `CAMEL_TILES_NVRTC`/`CUDA_PATH`；再退回 `nvcc` 在 `PATH` 上推根、`ProgramFiles` 下的 `NVIDIA GPU Computing Toolkit/CUDA/v*`（`:79-95`） | 构建 |
| `CUDA_PATH` | `cmake/TilesCuda.cmake:79` | 未设 | 同上（不扫 CUDA 安装）；设了 ⇒ 作为工具根候选 | 构建 |
| `ProgramFiles` | `cmake/TilesCuda.cmake:89` | 未设 | 不扫 `Program Files` 下的 CUDA 版本目录 | 构建（Windows） |
| `CAMEL_PYPI_SINGLE_SDK_MM` | `cmake/camel_module.cmake:109` | 未设 | 正常构建：扫 `src/stdlib/python/sdks` 全部 SDK；设了 ⇒ 只用 `python<mm>` 那一套（PyPI rollup，由 `scripts/build.js` 设） | 构建（打包） |
| `CAMEL_PYPI_SDK_ROOT` / `CAMEL_PYPI_PYTHON_EXECUTABLE` | `cmake/camel_module.cmake:147`、`:149` | 未设 | 退回 `VIRTUAL_ENV`→`CONDA_PREFIX`→PATH 上找解释器（`:158-170`） | 构建（打包） |
| `VIRTUAL_ENV` / `CONDA_PREFIX`（CMake 侧） | `src/stdlib/python/CMakeLists.txt:69`、`:78`；`cmake/camel_module.cmake:158`、`:166` | 无 | 不按 venv/conda 找解释器；两处顺序一致：先 `VIRTUAL_ENV`，再 `CONDA_PREFIX` | 构建 |

## 4. 同名两处读、取值或回落不一致（原文照贴，本页不修；**S1 已被实测驳回**，留痕在该节）

### S1 `CAMEL_HOME` + `lib` 对 `libs` —— 原记录「两个加载器找的目录，安装里没有」；实测不是（已更正，留痕）

**原记录（首版）**：`lib` 与 `libs` 是同一个变量下的两种写法，标准安装里只有 `libs`，所以这两个加载器先查一个不存在的目录。

**实测（判据先量后改，同一棵树）**，三件事：

1. **标准安装里有 `lib/`，而且是安装器故意造的**：`out/latest` 为 `bin include lib libs python stdlib`；`lib/` 只有一个文件 `onnxruntime.dll`（19,288,928 B），`libs/` 是 `libcamel.dll` 等 8 个自家与运行时 dll。安装器自己写着它的来由：

```
scripts/collect-out.js:289-290
    // and it opens it by the name and in the directories `src/stdlib/onnx/ort_library.h` names --
    // `$CAMEL_HOME/lib/libonnxruntime.so.1` (`onnxruntime.dll` on Windows).
scripts/collect-out.js:367-374
    // `$CAMEL_HOME/lib` is one of the two directories ort_library.h names; ...
    const libDir = path.join(outRoot, 'lib')
    ensureDir(libDir)
    const destination = path.join(libDir, ONNXRUNTIME_LIBRARY)
    fs.copyFileSync(source, destination)
```

2. **文件名对得上那一半**：`ort_library.h:264-269` 只认 `onnxruntime.dll`（posix 认 `libonnxruntime.so.1`/`libonnxruntime.so`），实物正好是 `lib/onnxruntime.dll`。**openblas 那一半仍未证**：`kLibraryNames`（`openblas_library.cpp:50,52`）认 `openblas.dll`/`libopenblas.dll`，但 `out/latest` 整树零个 openblas 文件，构建期也不链 CBLAS（`src/stdlib/tensor/CMakeLists.txt`：`no CBLAS is found, included or linked at build time`）——没有实物可对，也没有任何安装步骤会放它进去，所以这一半**不算缺陷，记为未证**。

3. **今天怎么加载成功的**：第三方走绝对路径、自家走名字，两条路不混 —— `candidates()` 先造 `$CAMEL_HOME/lib/onnxruntime.dll` 的绝对路径（`ort_library.h:279-284`），`openOne` 用 `LoadLibraryW(path.wstring())` 打开（`:369`）；自家 dll 的搜索目录由 `install_layout.h:322-334` 给出（exeDir、安装根、根的 `libs`、根的 `bin`），**故意不含 `lib/`**。

**实测结论**：`lib` = 第三方运行时目录，`libs` = camel 自家目录；**两边不是同一个变量的两种写法，安装器照 `ort_library.h` 把 `onnxruntime.dll` 放进 `lib/`**。首版把它记成缺陷是错的，原文照旧留在这里，只把判据改成上面这条。

下面是首版引用的原文，仍有效（它们正是「第三方走绝对路径」那一侧）：

```
src/stdlib/onnx/ort_library.h:279-284
        for (const std::string &name : libraryFileNames()) {
            paths.push_back(root / "lib" / name);
#ifdef _WIN32
            paths.push_back(root / "bin" / name);
#endif
        }
```

```
src/stdlib/tensor/kernels/openblas_library.cpp:168-169
        for (const char *name : kLibraryNames) {
            paths.push_back((root / "lib" / name).string());
```

而安装布局与启动检查用的是复数 `libs`（自家目录，与上面的 `lib` 不冲突）：

```
src/kernel/include/camel/utils/install_layout.h:331
    dirs.push_back((installRoot / "libs").lexically_normal());
```

```
src/kernel/include/camel/init.h:69-74
        if (!fs::exists(installRoot / "bin") || !fs::exists(installRoot / "libs") ||
            !fs::exists(installRoot / "stdlib")) {
            std::cerr << "[camel] Warning: detected install root '"
                      << camel::utils::pathToUtf8(installRoot)
                      << "' misses one or more standard directories (bin/libs/stdlib)."
                      << " Set CAMEL_HOME to a valid SDK root if runtime loading fails.\n";
        }
```

**首版这一段的判断（留痕，不再成立）**：同一个变量、同一种「安装根下面放库」的假设，`install_layout.h:331` 与 `init.h:69` 用 `libs`，`ort_library.h:280` 与 `openblas_library.cpp:169` 用 `lib`；两个加载器的报错文本也照抄了 `lib`（`ort_library.h:303`、`openblas_library.cpp:191`）。在标准安装（`bin`/`libs`/`stdlib`）上，这两个加载器会先查一个不存在的目录，再落到系统加载器 —— 若系统加载器也找不到，报错点名的那个目录本身就不是安装里存在的目录。

**实测后改为**：上面的「先查一个不存在的目录」不成立 —— `lib/` 存在且由安装器创建（第 1 条证据）；两个加载器报错文本里的 `$CAMEL_HOME/lib` 与安装布局一致，不需要改。`libs` 与 `lib` 的分工是「自家 / 第三方」，不是同一变量的两种写法。

### S2 `CAMEL_HOME` 未设时的回落 —— 注释说当前目录，代码说可执行文件目录

```
src/kernel/include/camel/utils/dll_path.h:107-114
/// App-side setup: use CAMEL_HOME as the base directory for library search paths.
/// This is intended for camel-cpp-built executables that may be deployed
/// anywhere and locate the SDK via the CAMEL_HOME environment variable.
/// CAMEL_HOME should point to the SDK root (for example, out/latest), which
/// should contain bin/ and libs/ subdirectories.
/// If CAMEL_HOME is not set, fall back to current_path().
/// Search order: executable directory first, then CAMEL_HOME/libs,
/// CAMEL_HOME/bin, and CAMEL_HOME itself.
```

```
src/kernel/include/camel/utils/install_layout.h:202-205
/// Neither fallback is the current directory: when the executable's directory cannot be
/// read there is nothing to derive an installation from, and a run in whatever directory the shell
/// happened to be in would silently take that directory for the installation root. It throws
/// instead, and the caller reports the message.
```

**不一致在哪**：`dll_path.h:112` 的注释说「未设就回落到 `current_path()`」，而它调用的 `buildAppLibrarySearchDirs()`（`install_layout.h:322-334`）走 `resolveInstallRoot()`，回落到「库目录/可执行文件目录」，拿不到就抛错 —— 与注释相反，与 `install_layout.h:202-205` 的明文相反。注释是旧的（它上一行的文档已改成 `libs`，正文仍写 `current_path`）。

### S3 `CAMEL_HOME` 在 lang-server 里被当成「bin 的父」再拼 `/bin`

```
src/tools/lang-server/main.cpp:105-108
    if (executableDir.empty()) {
        if (const char *home = std::getenv("CAMEL_HOME")) {
            executableDir = (std::filesystem::path(home) / "bin").string();
        }
    }
```

**不一致在哪**：别处 `CAMEL_HOME` 就是安装根（`install_layout.h:198-214`、`init.h:74`），这里却把它再拼一层 `/bin` 当「可执行文件目录」；且它只在前一个来源（`argv[0]`）推不出时才看 `CAMEL_HOME`，也**不经过 `camelHomeProblem()`** —— 一个不存在的路径会被原样拼出来，lang-server 之后按这个目录找工具时才发现找不到。

### S4 「真值」的拼法，运行时与 CMake 不是一套

```
src/stdlib/python/embed.h:62-68
inline bool envFlagEnabled(const std::string &key) {
    std::string value = getEnv(key);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value == "1" || value == "true" || value == "yes" || value == "on";
}
```

```
cmake/Options.cmake:70
    if(DEFINED ENV{CAMEL_SKIP_PYTHON} AND "$ENV{CAMEL_SKIP_PYTHON}" MATCHES "^(1|ON|YES|TRUE)$")
```

**不一致在哪**：同一族 `CAMEL_*` 开关，运行时接受 `1/true/yes/on`（大小写不敏感），构建期只接受**大写**的 `1/ON/YES/TRUE`。于是 `CAMEL_SKIP_PYTHON=on` 静默不生效（Python 照编），而 `CAMEL_PYTHON_INHERIT_HOST_ENV=on` 生效 —— 两个开关一个词，一个认、一个不认。

### S5 `VIRTUAL_ENV`+`CONDA_PREFIX` 这一对：一处只取第一个，一处两个都取

```
src/stdlib/python/embed.h:96-104
inline std::optional<std::string> activeVenvPath() {
    std::string venv = getEnv("VIRTUAL_ENV");
    if (!venv.empty())
        return venv;
    std::string conda = getEnv("CONDA_PREFIX");
```

```
src/stdlib/python/embed.h:164-178
inline std::vector<std::string> activeEnvSitePackagePaths() {
    std::vector<std::string> out;
    for (const char *variable : {"VIRTUAL_ENV", "CONDA_PREFIX"}) {
        const std::string env = getEnv(variable);
        if (env.empty() || !isVenvVersionCompatible(env))
            continue;
```

**不一致在哪**：优先级一致（都是 `VIRTUAL_ENV` 在前），但**采用的集合**不同：`activeVenvPath`/`dynamic.cpp:113-116` 只取第一个非空的，`activeEnvSitePackagePaths` 把两个都接进 `sys.path`。两个变量同时被设（嵌套 venv、conda 里开 venv）时，一个地方的「当前环境」是 venv，另一个地方的「包来源」是 venv + conda 两份。

## 5. 值「看起来对」却不生效（设计原则 13 的现场）

| 名字 | 写成的值 | 实际发生 | 依据 |
|---|---|---|---|
| `CAMEL_SKIP_PYTHON` | `on` / `yes` / `true` | 不生效，Python 照编（只有 `1/ON/YES/TRUE` 认） | `cmake/Options.cmake:70`（S4） |
| `CAMEL_STARTUP_PROFILE` | `0` / `false` | 生效：只要非空就逐阶段打印 | `src/tools/camel-cli/config.cpp:733` |
| `CAMEL_TIME` | `0` | 生效（对 `std::cpp` 生成的程序）；但对 `camel` 本身从来无效 | `standalone/core.h:241` |
| `CAMEL_CPU_REPORT_FD` | `2` / `abc` / 打开的普通文件 fd | 静默不做：范围 3..1023、必须全数字、读完即 `unsetenv` | `cpu_report.cpp:49-58` |
| `CAMEL_STD_LIB` | 一个不存在的目录 | 静默加入模块根，直到 import 才报「找不到」 | `install_layout.h:274` + `:93-109` |
| `CAMEL_HOME` | 一个存在但不是安装的目录 | `camelHomeProblem` 只在「一个安装目录都没有」时拒绝；`bin`/`stdlib`/`libs`/`include` 里只要有**一个**就放行，缺少其余只打一行 warning | `install_layout.h:188-195`、`init.h:69-74` |
| `CAMEL_DB_WORKER_PORT` | 非数字 / `0` | stderr 一句 `not set or invalid.` 后 worker 退出 1（不是静默） | `src/tools/debugger/src/worker.cpp:191-195` |

## 6. 不进正文的两类名字

**脚本与测试台**（`scripts/`、`internal/tools/`、`test/`）：120 个名字，`CAMEL_*` 61 个 ——

```
CAMEL_ALLOW_NO_HOOKS CAMEL_BIN CAMEL_BRANCH CAMEL_BUILD_KEEP_GOING CAMEL_CLANG_FORMAT CAMEL_CLANG_TIDY
CAMEL_COMPILE_TOKENS CAMEL_CONAN_BUILD_TYPES CAMEL_DOC_FORM_BATCH CAMEL_DOC_FORM_JOBS CAMEL_DOC_FORM_PLANT_PAGE
CAMEL_DOC_FORM_REPORT_ALL CAMEL_DOC_FORM_TIMEOUT_MS CAMEL_DOC_JOBS CAMEL_GATE_BUILD_SECONDS CAMEL_GATES_EXITS
CAMEL_GATES_TOOL CAMEL_HOME CAMEL_LANE CAMEL_MEMBER_INIT_BASE CAMEL_MEMBER_INIT_ROOT CAMEL_NINJA CAMEL_PATCH_SHA256
CAMEL_PUSH_RECORD CAMEL_PUSH_SCENARIO CAMEL_PWSH CAMEL_PYPI_ALL_SDKS CAMEL_PYPI_PLATFORM_TAG CAMEL_PYPI_PYTHON
CAMEL_PYPI_TAG CAMEL_PYTHON CAMEL_PYTHON_ARCHIVE_ROOT CAMEL_READING_BASE CAMEL_READING_MODE CAMEL_RUN CAMEL_RUN_HOME
CAMEL_SELFCHECK_TRACE CAMEL_SKIP_PYTHON CAMEL_SLOT_HOLDER CAMEL_SNIPPET_DEBUG CAMEL_SNIPPET_JOBS
CAMEL_SNIPPET_TIMEOUT_MS CAMEL_STAGING_REMOTE CAMEL_TARGET_ARCH CAMEL_TEST_BACKENDS_WHY CAMEL_TEST_BASE
CAMEL_TEST_BUILD CAMEL_TEST_EXTRA_LIB_DIRS CAMEL_TEST_NO_JIT CAMEL_TEST_RESULTS_ROOT CAMEL_TEST_RUN_DIRS_KEEP
CAMEL_TEST_RUN_NAME CAMEL_TEST_SHOW_OUTPUT CAMEL_TEST_TIMEOUT_SCALE CAMEL_TEST_TMPDIR CAMEL_TOKEN_DIR
CAMEL_TOKEN_WAIT_S CAMEL_TOKENS CAMEL_USE_CCACHE CAMEL_Z3 CAMEL_Z3_TIMEOUT_MS
```

其余 50 个是别人的名字或操作系统给的名字（`PATH`、`TEMP`、`GIT_*`、`CUDA_VISIBLE_DEVICES`、`CC`/`CXX`、`NINJA`、`COMSPEC`、`SYSTEMROOT` …）。它们只在脚本/构建台进程里读，一个已编好的 `camel` 不读它们，所以不列「读不到时的行为」：脚本自己就是那个行为的全部。

**`scripts/` 与 CMake 之间的交接**：`CAMEL_PYPI_SINGLE_SDK_MM`、`CAMEL_PYPI_SDK_ROOT`、`CAMEL_PYPI_PYTHON_EXECUTABLE` 由 `scripts/build.js` 设、CMake 读（`cmake/camel_module.cmake:109-156`）；这是构建期的一部分，已进第 3 节。

## 7. 复现

```
node test/tools/check-env-switches.mjs          # 守卫：6 行账、6 个 CAMEL_ 读点、2 个 CAMEL_HOME 读点
git grep -n -E 'getenv|_dupenv_s' -- src        # 18 个调用点
git grep -n -E 'getEnv\(|getEnvIfSet\(' -- src  # 经 env.h 的读点
git grep -n 'ENV{' -- cmake src                 # 构建期读点
git grep -hoE 'process\.env\.[A-Za-z0-9_]+' -- scripts test   # 脚本侧（88 个名字）
```

本页的行数（24 + 8）与 S1–S5 的 5 条，就是这张卡要的两个数。