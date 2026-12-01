# 更正：RQ1 矩阵那 6 个 `cpp` 格——有两句话错了，格本身能测

2026-12-01 · 尖 `9509017878` · 更正对象：`internal/reports/2026-12-01-prl-w1-window-readings.cn.md`

**一句话**：上一页 `:78-81` 的那两句要改。①"编译成功、可执行也生成了"只对 `b1`/`c2` 成立（12-01 那次确实编出了 exe，然后死在加载器上）；`a2`/`b2`/`b3`/`c0` 的 `prog.cpp` 是 **0 字节**，目录里那个 exe 与 `out/err` 是 **11-30 的残留**，12-01 那次根本没编到 C++。②"6 个格并列成 cpp 的问题"不成立：`b1`/`c2` 是 **Windows runner 没把 `libs` 放进子进程 `PATH`**（程序导入 `libcamel.dll`，加载失败 `0xC0000135`，stdout/stderr 因此都是 0 字节）；`a2`/`b2`/`b3`/`c0` 是**矩阵被复制到 `D:\Temp\w1-matrix`**、`programs.tsv` 的相对程序路径失效——上一页 §5 已经把这个原因写给了 `fvm`/`jit`，只是没认出 `cpp` 那 4 格是同一场事故。补上 runner 的两处之后，重跑的 **14 个格全部 `same`**：`b1` 129.6 ms、`c2` 128.4 ms。

## 1 上一页的两句错在哪

上一页 `:78-81` 原文：

> 1. **6 个 `cpp` 格全部 `refused`**：`a2 / b1 / b2 / b3 / c0 / c2`。现象是**编译成功、可执行也生成了，
>    但跑起来 stdout 为空**（`out-N.txt` 0 字节，stderr 无诊断）……

还有 `:93` 的一句"`refused` 的 6 个 `cpp` 格两段结果一致"——第二段的副本已经按相对深度放好，`a2`/`b2`/`b3`/`c0` 的 `fvm`/`jit` 在第二段就恢复了，**只有 `cpp` 那 4 格仍报 `refused`，因为 `cpp` 分支在前端就失败，与段无关**。两段"一致"是同一个原因一致，不是"格坏了"一致。

### 1.1 "exe 生成了"：`a2`/`b2`/`b3`/`c0` 是残留，不是这次编的

`$WorkRoot` 目录名只带 `Id-Backend-Size-Reps`（`run_cell.ps1` 旧 `:37`，无时间戳、不清空），同一格重跑会复用上一次的目录。`a2-cpp-bench-3` 的 mtime 对照（12-01 那次与 11-30 那次混在一个目录里）：

| 文件 | 大小 | mtime | 属于哪一次 |
|---|---|---|---|
| `prog-1.cpp` | **0 B** | 12-01 04:54:45 | 12-01：camel 前端就拒绝了，没写出 C++ |
| `build-1.log` | 68 B | 12-01 04:54:45 | 12-01：`Error: Cannot open file D:\Temp\w1-matrix\..\binary-trees\model.cml` |
| `prog-1.exe` | 483 328 B | **11-30 16:23:09** | 11-30 的残留 |
| `out-1.txt` | 357 B | **11-30 16:23:10** | 11-30 的残留（所以"stdout 为空"的判词是读错了文件） |
| `err-1.txt` | 31 B | **11-30 16:23:10** | 同上 |
| `clang-1.err` | 2 922 B | **11-30 16:23:09** | 同上 |

`b2`/`b3`/`c0` 同形。而 `b1`/`c2` 的目录里 `prog-1.cpp`（14 587 / 22 518 B）、`prog-1.exe`、`out-1.txt` **全是 12-01 05:0x**，`out`/`err` 都是 0 字节——那两格是真的"编出来了，跑起来什么都不打印"。两类被同一句话概括，就是上一页的错。

### 1.2 "6 格并列成 cpp 的问题"：两类，不同机制

| 格 | 12-01 那次发生了什么 | 机制 |
|---|---|---|
| `a2` `b2` `b3` `c0` | camel 前端 exit ≠ 0，`prog.cpp` 0 字节 | `programs.tsv` 写的是 `../binary-trees/model.cml`、`../nbody/model.cml`、`../spectral-norm/model.cml`、`../../parallel/cases/markov_chain.cml`；矩阵被复制到 `D:\Temp\w1-matrix`（平铺，没有兄弟目录）⇒ 程序文件找不到。同批 `fvm`/`jit` 各 12 行同样报错（上一页 §5 已记） |
| `b1` `c2` | camel exit 0、`prog.cpp` 非空、clang exit 0、exe 生成、**运行 exit = -1073741515** | 生成源自述"operators of runtime modules that std::cpp has no standalone translation for (`math:bit_xor_l`), so it links the Camel runtime"，`llvm-objdump -p` 显示 exe 导入 `libcamel.dll`；runner 只给了 `-L libs -llibcamel`（链接期），没把 `libs` 加进运行期 `PATH` ⇒ Windows 加载器失败 `0xC0000135`，stdout/stderr 都 0 字节 |

对照：`a2` 的 exe 导入表只有 `KERNEL32.dll`（真·独立，不需要运行时）；`b1`/`c2` 导入 `libcamel.dll` + `KERNEL32.dll`。POSIX 侧 `run_cell.sh:40-44` 用 `-Wl,-rpath,"$CAMEL_HOME/libs"` 解决同一件事，Windows 侧的等价物就是 PATH。

## 2 修了 `benchmarks/rq1/matrix/run_cell.ps1` 哪里（43 增 8 删，只这一个文件）

| # | 改动 | 为什么 |
|---|---|---|
| 1 | `$here = $PSScriptRoot`；`$camelExe`/`$home_` 从 `-Camel` 或缺省 `<树>/out/latest/bin/camel.exe` 推出 | 旧 `:18-20` 写死 `review-1127` 池槽路径：在别的检出里跑会用到错树的构建；副本目录里跑又会误指 |
| 2 | 程序文件不存在时 `throw "program not found: … -- … not in a copy of benchmarks/rq1/matrix alone"` | 把"复制矩阵"这个错误变成一句说得清的话，而不是 `Cannot open file` |
| 3 | 工作目录带戳：`$WorkRoot\<id>-<backend>-<size>-<reps>-<yyyyMMdd-HHmmss>`，跑前 `Remove-Item -Recurse -Force` | 残留冒充读数这条必须从工具上堵掉（§1.1 的病根） |
| 4 | `Invoke-Pinned` 增 `-PrependPath`：把 `<home>\libs` 前置到子进程 `Path`；cpp 分支检测到 `TranslationLinksRuntime` 时同时给链接参数与运行 PATH | 等价 `run_cell.sh:44` 的 `-rpath`；生成文件自己的注释也写着 "add $CAMEL_HOME/libs to PATH" |
| 5 | `refused` 的 `detail` 把 `build-N.log`（camel 的 stderr）也算进去；仍为空时写 `exit code <n> (0x<8hex>)`，`0xC0000135` 附一句"程序没启动，缺 DLL" | 旧 `:130-133` 只读 `err-N.txt`/`out-N.txt`，前端拒绝时两者都是空 ⇒ "refused 但无诊断" |

**判据门槛没有动**：`refused` 仍是 `$rc.Exit -ne 0`（`:157-158`），`same` 仍要求 `Normalize(out) -eq Normalize(expected)`（`:171`），`timeout` 仍是 exit 124（`:156`）；只补 PATH、补 stderr、补清目录、补一句路径诊断。

**一处随之过期的地方**：上一页 `:104-105` 说"仓库里的那份没有改"——在它写下的那个窗口，仓库里那份的 `$here`/`$camelExe`/`$home_` 确实写死 `review-1127` 池槽路径。**现在改了**（`$here = $PSScriptRoot`，即上表第 1 行），所以合并之后在矩阵真实目录直接跑 `run_cell.ps1` 即可，**不再需要树副本**——上一页 §6 里那份 `D:\Temp\w1-tree\benchmarks\rq1\matrix\run_cell.ps1` 不必再维护。上一页那句话保持原样（它是 12-01 那个窗口的记录），由这一页指出它已过期。

## 3 重跑读数（工作站窗口内、离散样本、绑核 CPU 2）

窗口与仪式（本轮实采）：

```
window: 2026-12-01 05:25:37 – 05:32:33（14 格 × 3 跑，共 42 行）
power plan: 381b4222-f694-41f0-9685-ff5bb260df2e（平衡，全程未切换）
pinned cores (mask): 4（= CPU 2，run_cell.ps1 -Cores 4）   priority: HIGH_PRIORITY_CLASS
\System\Processor Queue Length（跑完后一次采样）: 0     other camel processes: 0
build: review-1127 的 out\latest（camel.exe，HEAD d373fbc7ff）——与上一页同一量具；
       src/stdlib/std/cpp 与 src/tools/camel-cpp 在 d373fbc7ff..9509017878 之间无差异（git diff 为空）
```

读数取 `exec_ms = camel-time exec_ns / 1e6`（`CAMEL_TIME=1`），3 跑。**这是一组离散样本，不是均值**；跨窗口不可与上一页的数逐格对比（同格不同窗口差个位数百分比是常态，例如 `c0 jit` 上一页 11 044.1、本轮 11 359.5）。

| 程序 | 后端 | 中位 (ms) | min | max | 离散 | 3 跑原始值 |
|---|---|---|---|---|---|---|
| a2 | cpp | 1 051.6 | 1 047.5 | 1 058.7 | 1.1% | 1051.6 1047.5 1058.7 |
| a2 | fvm | 3 299.6 | 3 269.5 | 3 308.0 | 1.2% | 3299.6 3269.5 3308.0 |
| a2 | jit | 2 475.6 | 2 431.3 | 2 523.2 | 3.7% | 2523.2 2431.3 2475.6 |
| b1 | cpp | **129.6** | 128.7 | 130.8 | 1.6% | 128.7 129.6 130.8 |
| b2 | cpp | 2 281.8 | 2 221.0 | 2 430.8 | 9.2% | 2221.0 2281.8 2430.8 |
| b2 | fvm | 26 838.5 | 26 482.5 | 26 979.0 | 1.8% | 26979.0 26838.5 26482.5 |
| b2 | jit | 26 450.0 | 26 430.2 | 26 547.0 | 0.4% | 26450.0 26547.0 26430.2 |
| b3 | cpp | 291.9 | 291.4 | 292.3 | 0.3% | 291.4 291.9 292.3 |
| b3 | fvm | 17 443.0 | 17 408.2 | 17 531.7 | 0.7% | 17443.0 17408.2 17531.7 |
| b3 | jit | 16 095.4 | 16 074.5 | 16 293.1 | 1.4% | 16095.4 16293.1 16074.5 |
| c0 | cpp | 1 731.8 | 1 718.9 | 1 740.6 | 1.3% | 1740.6 1718.9 1731.8 |
| c0 | fvm | 11 722.1 | 11 676.8 | 12 113.3 | 3.7% | 11676.8 12113.3 11722.1 |
| c0 | jit | 11 359.5 | 11 334.2 | 11 550.1 | 1.9% | 11334.2 11550.1 11359.5 |
| c2 | cpp | **128.4** | 127.7 | 130.6 | 2.3% | 130.6 127.7 128.4 |

**离散超 10% 的格：0 个**（最大 9.2%，`b2 cpp`，那格 3 跑里有两次编译相与一次不同批次，见原始 CSV 的 `compile_ms`）。

判据逐条（本轮）：

- **42 行全部 `status=same`**，无 `refused`、无 `timeout`；
- `b1`/`c2` 的 stdout 与 `expected/b1-bench.txt`、`expected/c2-bench.txt` **逐字节相同**（各 4 B：`101\n`），`exec_ms` 来自 `camel-time exec_ns`（不是墙钟倒推）；
- `a2`/`b2`/`b3`/`c0` 的 `cpp` 与 `fvm`/`jit` **都有数**，不再有 `NA`；
- `run_cell.ps1` 无 `-SelfTest`（该脚本没有这个开关，只有 `run_cell.sh`/`phases.mjs` 的对照检查走计划）。

## 4 对论文的口径

1. **6 个 `cpp` 格都可以进表**，数见上表；`b1`/`c2` 是"`std::cpp` 走运行时桥"的那两个格，`exec_ms` 里含桥调用，引用时要写明这一点（`docs/design/cpp-standalone/README.cn.md:21`、`docs/cpp_export_build.md:5`）。
2. 上一页说"论文的 `cpp` 列缺这 6 格"——**改成"已补齐"**；`fvm`/`jit` 那 12 行本来就已在上一页第二段恢复，本轮是复核（数略有出入，属不同窗口，见 §3 的提示）。
3. **上一页的 30 格读数仍然有效**（它们用的是树副本且路径保持相对深度），本页只更正 "refused 的 6 格" 那两句，不重测那 30 格。

## 5 原始数据（不进仓库）

```
D:\Temp\rq1-correction\readings.csv                       本轮 14 格 × 3 跑，42 行
D:\Temp\rq1-correction\work\<id>-<backend>-bench-3-<ts>\ 每格的 prog.cpp / build.log /
                                                          clang.err / out-N.txt / err-N.txt
```

上一页引用的旧目录仍在 `D:\Temp\w1-rq1\`（§1.1 的 mtime 对照就是从那里取的），它同时也是"残留冒充读数"的现场证据。
> **2026-12-01 注（决策者 `D-1201-075 ①`）**：本页 **prl 一列**的读数只作参考——prl 在**毒化 GC** 下有**已知缺陷**：读到已移动对象（20 次运行 13 次正确 `786497`、**4 次错值**、**1 次 SIGSEGV**）。⇒ 本页 prl 列的任何数字**不得用于结论**，结论级读数要等该缺陷修好后重取；引用时须写"毒化 GC 下有已知缺陷"。
