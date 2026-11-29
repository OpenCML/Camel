# rq1 基准：读数怎么复现

本目录的五个程序（`binary-trees/`、`fannkuch-redux/`、`mandelbrot/`、`nbody/`、`spectral-norm/`）
各自是一份评估材料，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。每份材料都记着同一种读数——一条命令、三个后端、一份输出逐字节相同，
记成一个 sha256 与一个字节数——这一页说的是**这些数字怎么在另一台机器上重新拿到**，以及
哪些东西仍然拿不到。

## 一、读数怎么取

```
node benchmarks/rq1/tools/rq1_readings.mjs --camel out/latest/bin/camel
```

脚本跑五个程序 × 三个后端（`std::nvm`、`std::fvm`、`std::jit`）共 15 条 run，每条打印一行：

```
READING <program> std::<backend> --arg <param>=<value> exit=<n> bytes=<raw> trimmed=<n> sha256=<HEX> wall_ms=<n>
RQG1 15 run(s), 15 exit=0, 0 not
```

- `bytes` 是整份输出；`trimmed` 与 `sha256` 是**去掉末尾恰好一个换行**（`0x0A`）之后的输出——
  每页记数都按这个规则：对整份文件算哈希会多一个字节（例如 mandelbrot 的 500011 对 500010），
  与页上的数对不上。
- 一条 run 没以 `exit=0` 结束时脚本自己 `exit 1`，所以"15 条都跑了"这件事只有看最后一行才算。
- 脚本**不**内置任何期望值：期望写在页上，脚本里再存一份就成了第二个真相。
- 脚本用 `--only <名字,...>`、`--backend <后端,...>` 缩小范围，用 `--timeout-ms` 放宽单条上限
  （默认 900000 ms，`std::nvm` 的 mandelbrot 是最慢的一条）。

**闸门上的门面**是一次**点名**运行的计划：`node scripts/test.js benchmarks/rq1/readings.plan.toml`；
在构建主机上是一条 `internal/tools/camel-remote.ps1 -Path <树> -Plan benchmarks/rq1/readings.plan.toml -Tier fast -Jobs 1`。
这份计划**不在 `test/plans/` 下**，所以没有任何 tier 会自己选中它、`npm run test:all` 也不会每次
全量都付它——新的量具不进定时检查、合并、晋级、钩子这些频繁流程（`test/tools/opt-cost/measure.plan.toml`
是同一个规矩的先例，它开头也是这么写的）。计划断言的只有"15 条都 `exit=0`"，期望的 sha256 与
字节数只在本页与五页上。

**耗时那一列只在安静窗口里可比。** 本次读数期间主机 1 分钟负载 35–42，`wall_ms` 只说明"跑完了"，
不能与其他机器、其他窗口比较；五页上的计时结论仍以各自的安静窗口读数为准，本页不给计时表。

## 二、两次读数分开记

每页记着**两次**复核，一次用既有的 `out/latest@d054ae0a4b`，一次用 integration 尖的构建；
两次数值相同，但**它们是两次读数，不是一组**，谁也不许把两次数值混成一行：

| 日期 | 构建 | 用法 |
|---|---|---|
| 2026-11-28 | `out/latest`，revision `d054ae0a4b` | 页上最早的那批数字 |
| 2026-11-29 | integration 尖 `8f4f068885` 的源码；本笔在其上只改 `benchmarks/` 与 `.gitattributes`（`src/` 未改） | "尖构建复核"一段 |

尖构建这一次的 15 条读数与 `d054ae0a4b` 那次**逐条同值**（五个程序各自的 sha256、字节数、三个
后端一致），也就是说页上的数字在两个构建之间没有漂移。

## 三、参照侧资产：进仓了，34 KB

`mandelbrot` 的对拍要两份参照侧的 P4 文件和一个比较脚本，原先只在某个人的临时目录里
（`D:\Temp\...`），clone 下来复现不了。它们的体积小，所以**进仓**，不放"你自己去生成"：

| 文件 | 字节 | sha256 |
|---|---|---|
| `benchmarks/rq1/mandelbrot/reference/ref-mandelbrot-500.pbm` | 31513 | `F6F36A22007F66064358126A5169AD19607C616A1D57913F9FD8CA1776D2DCE3` |
| `benchmarks/rq1/mandelbrot/reference/ref-mb-8.pbm` | 17 | `1B86DCDFC9BC033F385F9EE3B3E9A30771BA65AABEC985D082BA37CE4F4FE7BD` |
| `benchmarks/rq1/tools/compare_mandelbrot.py` | 2555 | `02315FC94F2C85DC7687AB49C03EBC6FD012ED053BBBDBA2F207150412F4925F` |

合计 **34085 字节**（约 34 KB）。两个 `.pbm` 是**二进制**，已在 `.gitattributes` 里标 `*.pbm binary`——
不标的话 `* text=auto eol=lf` 会把它们的头改掉：参照程序在 Windows 上写出的头是
`P4<CR><LF>500 500<CR><LF>`（两个 CRLF），丢了 CR 就不是同一份文件，sha256 对不上。

**它们从哪来，重新生成必须是什么。** 两份 P4 是 CLBG 的 python3-8 程序在同一规模上写出的输出
（程序来源见 `mandelbrot/README.cn.md` 的"外部参照"表）：`500` 与 `8` 两个规模各一次，重定向到
文件即可。**可核条件**：重新生成的文件必须与上表的 sha256 **逐字节相同**；不同就是"参照程序版本、
平台换行或规模不一致"，不是"差不多能用"。比较脚本不必生成，它就在这里。

对拍命令（Camel 的 P1 输出与参照侧的 P4 逐像素比）：

```
python benchmarks/rq1/tools/compare_mandelbrot.py <camel 的 P1 输出文件> benchmarks/rq1/mandelbrot/reference/ref-mandelbrot-500.pbm
```

它打印两边规模、像素总数、不同像素数与集合内像素数，只有"不同像素数 0"才 `exit 0`。

## 四、仍不可复现的部分（留白）

- **外部三语言列**（python3 / gpp / node）不在仓库里：页上给了 benchmarksgame 的程序 URL 与
  sha256、以及工作站上的编译命令，但没有把那些源程序与读数 CSV 收进来，所以外部列的计时
  只能在同一下载源上重取。
- **计时结论**依赖安静窗口：本页与五页只保证"正确性层"（同一输出、同一 sha256）可复现，
  倍率与绝对耗时不是从 clone 就能重来的读数。
- `mandelbrot` 的 P1/P4 格式差是决策者 `D-1128-207` ② 的口径所致，仓库里没有"往 stdout 写裸字节"
  的面（`src/stdlib/fs.cml#write_bytes` 写的是文件路径），所以逐字节比对这一层只有解码后的位图。