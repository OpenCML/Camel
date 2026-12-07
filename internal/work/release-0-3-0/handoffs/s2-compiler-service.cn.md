# S2 第 3 条：编译器服务（两个槽合成一个接口）交接

① 已收：`camel::runtime::install()` 现在登记运行时库的全部装载期东西，五处静态对象不再有——执行器层的 store 与 lookup、内建模块工厂、图调用槽、遍调用算子，各自成 `install…()` 由安装入口按序调，七个宿主在入口点调它。落在 `docsgen/libcamel-pass-kernels`（12 文件，未推）。

② 本页是交接：用例挂在第 3 条，不在 ① 那张卡里扩语义面。下面三条前提已逐条核过，是这张卡的验收清单；「同码、同措辞」那一半的锚点在最后。

## 验收清单（三条前提）

### 1. 两个槽仍是装载期对象，全树没有 `camel::compiler::install()`

- 源码模块装载器：`src/compile/src/module_source.cpp:117`，`SourceModuleFrontEnd` 的构造里 `registerSourceModuleLoader(this)`；槽位定义在 `src/kernel/core/module/userdef.cpp:345-347`。
- 遍声明读取器：`src/parse/src/pass_declarations.cpp:257`，`ReaderInstalled` 的构造里 `setPassSourceReader({&readDeclarations, &parseSpec})`，对象在 `:260`；槽位定义在 `src/kernel/execute/pass_declarations.cpp:284`。
- `git grep 'compiler::install' -- src` 为空：没有这个入口。
- **收法**：两处各改成一个 `install…()`，由新增的 `camel::compiler::install()` 调（它先调 `runtime::install()`），宿主启动改调它；两个入口都可重入。

### 2. 树里不存在「不带编译器」的宿主，也造不出来

- `CMakeLists.txt:109`：一个 `libcamel` 收全部 layout 对象（`CAMEL_LAYOUT_ALL_OBJECTS`），任何链它的进程都带编译器。
- 七个宿主里只有 `camel-cli` 走流水线，而它必须调安装入口且带编译器：`camel-cli/main.cpp:1225`、`codegen/main.cpp:41`、`debugger/main.cpp:91`、`debugger/src/worker.cpp:190`、`lang-server/main.cpp:60`、`bindings/python/module.cpp:203`、`stdlib/std/cpp/standalone_bridge.cpp:153`。
- **收法**：显式 `compiler::install()` 让「只调 `runtime::install()`」在单库下也能构造（宿主开关）；S3 两库切法再给运行时库单链接的宿主。

### 3. 流水线入口只吃 `.cml`，没有「宿主拿已编译程序 + 点名遍」的库级入口

- `src/tools/camel-cli/main.cpp` 只接受 `.cml` 入口，没有 `.cmo` 入口；库级也没有对外暴露「编好的程序 + 遍列表」这一口。
- 没有编译器的宿主连入口程序都编译不了，所以两条用例的宿主必须先有这一口。
- **收法**：先给库级入口（程序 + 遍列表），再写宿主；它同时服务下面两条用例。

## 既有诊断：全树只有一处，没有用例断言过

- `src/kernel/core/module/userdef.cpp:85-97` 的 `reportWithoutLoader()`：码 `InternalDiag::UnknownInternalError`，措辞 `the module '{}' is written in Camel and this build has no compiler for it: no source module loader is registered, so only modules written in C++ can be loaded here (the file is '{}')`。
- 触发点：`userdef.cpp:110`、`:209`、`:266`。
- `git grep 'has no compiler for it'` 全树只命中源码这一处；`test/` 与 `docs/` 里没有断言它的用例。
- ⇒ 「同码、同措辞」只能锚在这段源码上。**第 3 条落地时先把它变成可断言的出口**（一个码、一条诊断，六条路径共用），用例再写。

## 用例（两条，同一个宿主，A/B）

落点 `test/plans/feat/modules/pass_not_found.plan.toml`（或新建 `compiler_service.plan.toml`）；`tool =` 只调 `runtime::install()` 的宿主。

1. 源码模块里的 Camel 遍：`args = ["${case}", "camel_pass_mod::run", "std::nvm"]`，`expect_exit = 1`，`expect_output_contains` 是上面那段码与措辞，`expect_output_not_contains = ["terminate", "Assertion", "Segmentation"]`——没走通，也没崩。
2. `.cmo` 提供的遍：同一宿主、同一条流水线，`expect_exit = 0` 加 `expect_stdout_exact`。证据链：`.cmo` 的遍由它自己的装载入口登记（`test/passes` 那 126 个 `const PassKernel` 就是 `.cmo` 自己的入口），动态 `registerCamelPass` 只从 `src/kernel/execute/pass.cpp:1217` 进，`camel_pass.cpp:50,100` 是点名时的那一段。

## 不在这张卡

- 守护 `check-pass-kernel-registrations` 的加宽（把装载期静态对象全数进去）属 `task-27`。
- 漏调 `install()` 的宿主：`userdef.cpp:73` 把 `ctx->importModule("")` 的 nullptr 交给 `importAllRefsFromMod`，`src/kernel/core/module/module.cpp:177` 直接解引用——是崩溃不是诊断，属对外宿主的契约缺口，单独一张卡。
- `docsgen/libcamel-pass-kernels` 的对照页（两张表、生成三部分、四处生成登记、只读审计）不在本页范围。

## 交回

解冻后由构建宿主给读数：`runtime table: 1 kernel(s)`、`std module table: 61 kernel(s)`、两条用例的 `[SUMMARY]`、`BUILD_EXIT`、`rev-list origin/integration..HEAD`、`porcelain`；不 push。