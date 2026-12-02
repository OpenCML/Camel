# 构建机上的构建环境（88）

[主机本身](host-88.md) 记的是这台机器是什么、怎么连。这一页记**在这台机器上构建**要什么：一组
`PATH` 与 `LD_LIBRARY_PATH`、一条把它摆好的命令、缺了它会以什么样子失败，以及**这台机器的现状读数**
——2026-12-02 量：它在任何检出上都能从零 configure + 构建，栽的时候是那个检出的 `build/` 状态坏了，
不是机器缺件。

```bash
eval "$(bash internal/tools/host-build-env.sh --print)"   # 把这个环境放进当前 shell
bash internal/tools/host-build-env.sh --check             # 说出这次构建会解析到什么，每行以 [env] 开头
bash internal/tools/host-build-env.sh --rebuild           # 检查 + 移开 build/ + node scripts/build.js
```

`--check` 是默认动作，不满足时在对应行写 `MISSING` / `too old` 并以非零退出。`camel-remote.ps1`
每次运行导出的就是这一套（`camel-remote.ps1:3726` 的 `PATH`、`:3738` 的 `CC`/`CXX`、`:3739` 的
`LD_LIBRARY_PATH`），所以闸门跑得起来、手跑的 `npm run build` 起不来。本页让第二种情形有一处可读的答案。

## 现状读数（2026-12-02，两个不同的检出、各自从空 `build/` 起）

| 检出 | commit | 做了什么 | 结果 |
|---|---|---|---|
| `/home/zjwei/camel-work/prl-call-loop-host`（**既有**车道检出） | `516c5c2807`（当尖） | 把 `build/`（2.5 GB，105 项、4 个 `*-config.cmake`、无 `build/generators`）**移开**到 `/tmp/tc-build-moved-20261202-130034` 留证据，再跑一次完整 configure + build | `BUILD_EXIT=0`；`-- Configuring done (3.1s)`、`-- Generating done (0.9s)`、`[822/823] Linking`；`Bundled libstdc++.so.6 from …/16.2.0`；`out/latest/bin/camel` mtime `2026-12-02 13:06:40.018 +0800`；`camel --help` rc=0、358 行；墙钟 6m06s |
| `/home/zjwei/camel-work/toolchain-check`（为对照新建的检出，**已删**） | `91b8cfe146`，然后 `516c5c2807` | 每轮 `rm -rf build out` 后 `--rebuild` | 两轮都 `[DONE] Release build completed`：4m03s / mtime 12:55:18.773 / sha256 `5deac1529105b8d6…`；4m12s / mtime 12:59:36.253 / sha256 `e072e56b4c5efafa…`；两次 `--help` rc=0 358 行，`fib10_pipeline.cml std::nvm` rc=0，第二次 `std::fvm` rc=0 |

**结论**：不需要另建检出。任何检出上把 `build/` 移开（或删掉）再构建就够；`--rebuild` 做的就是这件事。

## 四件东西（量在这台主机上）

| 用途 | 路径 | 版本 | 不设它会怎样 |
|---|---|---|---|
| CMake | `~/camel-eval/venv-build/bin/cmake` | **4.4.3** | 落到 `/usr/bin/cmake` = **3.22.1**，顶层 `CMakeLists.txt` 第一行就要 3.25 |
| Ninja | `~/camel-eval/venv-build/bin/ninja` | 1.13.2 | CMake 找不到生成器 |
| Conan | `~/camel-eval/venv-build/bin/conan` | **2.33.0** | 系统 `PATH` 上**没有 conan**，构建第一步就死 |
| clang / clang++ | `~/camel-work/bin/clang` → `~/camel-eval/conda/envs/clang/bin/clang-23` | **23.1.2** | 落到 `/usr/bin/clang++` = **14**：configure 过，编译死在 `<format>` |
| libstdc++ | `~/camel-eval/conda/envs/clang/lib/libstdc++.so.6` | 最高 `GLIBCXX_3.4.36` | 发行版 `/usr/lib/x86_64-linux-gnu` 只有 3.4.30 |

两处容易踩的细节：

- **`~/camel-work/bin` 必须在 PATH 上**。conda 那个环境里只有 `clang-23`、`clang++-23`、
  `x86_64-conda-linux-gnu-clang++` 这些名字，**没有 `clang`/`clang++`**；两个朴素名字只以
  `~/camel-work/bin/` 下的软链存在。少了这个目录，`CC=clang CXX=clang++` 安静地解析成系统的 14。
- **`CXX` 必须指向 conda 的 `clang++`**，不只是为了编译：`scripts/collect-out.js:241` 按
  `CXX`、`CC`、`c++`、`clang++` 的顺序问驱动 `--print-file-name=libstdc++.so.6`，答案落在发行版
  目录里就不再往 `libs/` 带一份运行时。不设 `CXX` 时 `c++`（系统的）先答，于是"不带"，而二进制
  要的是 `GLIBCXX_3.4.36`。

## 三种失败形态（原文，都是手跑时的样子）

**① 手跑、什么都没设**（`node scripts/build.js`；这条日志的措辞在 `D-1202-085` 之后变成
`build/ is missing <缺的那几样> of the 14 files conan install writes, running conan install...`）：

```
[STEP] build/ or conan_toolchain.cmake missing, running conan install...      # D-1202-085 之前的措辞
[STEP] Running: conan install . --output-folder=build --build=missing
/bin/sh: 1: conan: not found
[FAIL] Error executing command: conan install . --output-folder=build --build=missing
```

**② 只把 venv-build 放前面**（cmake 4.4.3、conan 2.33 都在，但 `clang++` 是系统的 14）：configure
通过，编译在第一个包含 `<format>` 的翻译单元上死：

```
/home/zjwei/camel-work/toolchain-repro/src/kernel/include/camel/core/rtdata/base.h:15:10: fatal error: 'format' file not found
   15 | #include <format>
/home/zjwei/camel-work/toolchain-repro/src/kernel/include/camel/utils/assert.h:71:72: error: no member named 'source_location' in namespace 'std'
ninja: build stopped: subcommand failed.
[FAIL] Error executing command: cmake --build . --config Release
```

**③ 编译链接都过了、最后一步判错**（没设 `CXX`）：`collect-out` 决定不带走运行时，随后安装里
的二进制起不来，整次构建以失败结束：

```
[STEP] Not bundling libstdc++.so.6: the link resolved it in /usr/lib/x86_64-linux-gnu, a directory of the distribution (SYSTEM_LIBRARY_DIRS)
[WARN] camel: cannot start: this install needs the C++ runtime GLIBCXX_3.4.36, and /usr/lib/x86_64-linux-gnu/libstdc++.so.6.0.30 has at most GLIBCXX_3.4.30.
Error: Command failed: node scripts/collect-out.js build
```

## 两条曾怀疑的机制：实测结论

1. **`conan install` 不带 `-pr`，用 default 档**（`scripts/common.js:148-151`）。实测**成立但无害**：
   这台机器的 default 档是 `compiler=gcc`、`cppstd=gnu17`（`~/.conan2/profiles/default`），日志里
   `Profile host: [settings] … compiler=gcc`，**六条依赖仍全部命中本地缓存**（`fmt/11.2.0 - Cache`
   等），没有触发任何依赖编译；构建照常完成——标准的 23 由树的 `CMakeLists.txt` 自己定，不被工具的
   17 拖住。所以**不需要为它加 `-pr`**（要加也只是整洁，不修任何失败）。
2. **`build/conan_toolchain.cmake` 存在就不再跑 `conan install`**（`scripts/common.js` 里那段，
   `D-1202-085` 之前是 `:453-456`）。**这条旧判据已经改掉了**，见下一节；它当时实测成立：`build/`
   已有 toolchain 的那次 `Running: conan install` 出现 **0** 次，空 `build/` 的那次出现 **3** 次
   （Release 一次、`--settings=build_type=Debug` 等），所以"只丢一份依赖的 `*-config.cmake`"那种
   `build/` 会永远停在 `find_package()` 上、不会自愈。
3. 另一条读法上的坑：`conan install` 成功时会打印一列
   `find_package(httplib) / find_package(fmt) / …`，那是 **CMakeDeps 在声明它写下了哪些
   `find_package`**，**不是失败**；真正的失败在它下面（`Error:` 或 configure 的 `CMake Error`）。

## 自愈（`D-1202-085`）：判据是"产出齐全"，不是"toolchain 在"

`scripts/common.js` 现在按 `conanOutputsMissing()` 判：`conan install` 写进 `build/` 的 **14 个文件**
缺任何一个就重跑一次 `conan install`，齐全就一次都不跑。清单是 conan 2.33.0 在这棵树上**实际写出来的
文件名**（不是照包名猜的）：

```
conan_toolchain.cmake
fmt-config.cmake            fmtTargets.cmake
httplib-config.cmake        httplibTargets.cmake
GTestConfig.cmake           GTestTargets.cmake        FindGTest.cmake
nlohmann_json-config.cmake  nlohmann_jsonTargets.cmake
TaskflowConfig.cmake        TaskflowTargets.cmake
pybind11-config.cmake       pybind11Targets.cmake
```

（`GTest`、`Taskflow` 保留大写并写成 `<名>Config.cmake`，其余是小写加 `-config.cmake`；`GTest` 另有
模块模式的 `FindGTest.cmake`。）

2026-12-02 在既有检出 `prl-call-loop-host`（`516c5c2807`）上量，每次都跑一次 `node scripts/build.js`：

| # | 动手 | 读数 |
|---|---|---|
| 1 | 产出齐全，从零构建一次（先 `rm -rf build`） | `BUILD_EXIT=0`、`-- Configuring done (2.7s)`、`[DONE] Release build completed`、墙钟 4m26s、`--help` rc=0 / 358 行；`conan install` **3 次**（14 样全缺，消息把 14 个名字都列出来） |
| 4 | 紧接着再构建一次（产出齐全） | `BUILD_EXIT=0`、**`Running: conan install` 0 行**（不重复装，旧行为保住） |
| 2 | 删 `build/fmt-config.cmake`（备份到 `/tmp`，sha256 `780032be6399a694…`） | `[STEP] build/ is missing fmt-config.cmake of the 14 files conan install writes, running conan install...` ⇒ `Running: conan install` **3 行** ⇒ `BUILD_EXIT=0`、4.6 s，文件**自己补回来**且 sha256 与备份一致 |
| 3 | 删 `build/conan_toolchain.cmake`（sha256 `917e62984f38c23a…`） | 同样自愈：`build/ is missing conan_toolchain.cmake …`、`Running: conan install` 3 行、`BUILD_EXIT=0`、4.7 s，补回的 sha256 一致 |
| 3b | 删 `build/fmtTargets.cmake`（入口文件 include 的那份） | 同样自愈：`build/ is missing fmtTargets.cmake …`、3 行、`BUILD_EXIT=0`、4.4 s，sha256 一致 |

**覆盖哪几样**：`conan install` 的这 14 个入口/target/toolchain 文件。**不覆盖**：`build/` 里其余
conan 产出（各配置的 `*-<cfg>-x86_64-data.cmake`、`*-Target-<cfg>.cmake`、`CMakePresets.json`、
`conandeps_legacy.cmake`、`cmakeldeps_macros.cmake`）、`CMakeCache.txt` 与生成器的其余状态、
`CMakeLists.txt` 或依赖版本本身变了。这些状态仍然只能靠**移开整个 `build/`**（`--rebuild` 或手工
`mv build build.moved-<stamp>`）——**最后手段，不是第一步**；先看日志里有没有
`build/ is missing …`，有就什么都不用做，构建自己会补。

## "generators" 在哪

conan 2.33 把依赖的 `*-config.cmake` **直接写在 `build/`**，不写 `build/generators/`；
`build/conan_toolchain.cmake` 用 `list(PREPEND CMAKE_PREFIX_PATH ${CMAKE_CURRENT_LIST_DIR})`
（即 `build/`）再加一条 pybind11 的绝对路径指向它们。**全机没有 `build/generators/` 不是缺陷**，
按那个名字去找会一无所获（2026-12-02 在 29 个既有 `build/` 上逐个看过：都没有）。

## 边界

这一页与 `internal/tools/host-build-env.sh` 只描述并摆出环境：**不改 `CMakeLists.txt`、不改源码、
不动任何车道与合并位现有的 `build/` 目录**，也不改闸门跑的那条路径。同枝另有一处
`scripts/common.js` 的判据改动（就是上面"自愈"那节，`D-1202-085` 批的），它也只改"要不要重跑
`conan install`"这一件。`--rebuild` 只动它自己所在那棵树的 `build/`，且把旧目录**移开**而不是直接删
（`mv build /tmp/<tree>-build.moved-<stamp>`），证据留在原地。