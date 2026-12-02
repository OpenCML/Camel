# 哪些算子会让 `std::cpp` 回调运行时桥（cpp-standalone 修补清单）

读数日期：2026-12-02。**只查未改**：仓库零改动（探针文件已删）。

## 0. 怎么量的（两条路互相印证）

**路一 · 源码（可能碰到）**：`std::cpp` 的翻译表 `src/stdlib/std/cpp/operator_rules.cpp`（`infix` :70、`runtimeFunction` :93、`cmath` :269 三个工厂；107 条 `r["…"]`，其中 64 条是 `std::format` 按类型后缀展开的一族）。表里查不到规则的算子，`function_emitter.cpp:1167-1190` 走 `bridgeOperator(...)` → `bridge.h` 的 `rt::bridge::Operator::call<…>`；`program_emitter.cpp:747` 用 `RuntimeDiag::TranslationLinksRuntime` 报出算子名，生成的 C++ 顶部改写成链接 `libcamel` 的命令行。

**路二 · 实测（实际碰到）**：在构建机上用 `camel <prog> std::cpp std::nop`（翻译后丢图，**不执行**）扫三个根，抓 `no standalone translation of` 与 `has no translation in std::cpp yet` 两类行：

| 根 | 程序数 | 桥接 | 拒绝翻译 | 其它错误 | 干净 |
|---|---|---|---|---|---|
| `benchmarks/` | 128 | 2 | 37 | 50 | 39 |
| `test/cases/trans/cpp/` | 79 | 1 | 0 | 2 | 76 |
| `test/cases/compile/` | 1820 | 8 | 316 | 784 | 712 |
| 合计 | 2027 | **11 个程序** | | | |

（`test/cases/compile/` 里大量是诊断/负向用例，本来就不该翻译成功，`其它错误` 多数是它们的正常结局。）

**互印证**：11 个算子全部在规则表里**查不到**（`grep` 命中数 0）；反过来规则表里有规则的算子，实测里没有一个回落到桥。

## 1. 表：会让 `std::cpp` 回调运行时桥的算子（11 个，按影响面排序）

| # | 算子 | 碰到它的程序 | 程序数 | 程序类别 | 规则表里有吗 | 照哪个补（同族形状） |
|---|---|---|---|---|---|---|
| 1 | `math:bit_xor_l` | `benchmarks/rq1/matrix/b1_mandelbrot.cml`、`benchmarks/rq1/matrix/c2_mandelbrot_rows.cml` | **2** | **benchmark（论文数）** | 无 | **整族都缺**（`bit_and_*`/`bit_or_*`/`bit_xor_*`/`shl_*`/`shr_*` 一条都没有）⇒ 用 `infix("^")`/`infix("<<")` 起一族，整数型 `_i`/`_l`；运行时对照 `src/stdlib/math/numeric.cpp`、声明在 `src/stdlib/math.cml` |
| 2 | `re:test` | `test/cases/compile/diag_render/runtime_regex.cml`、`test/cases/compile/native/re_declaration_import.cml` | 2 | 诊断渲染 + 声明探针 | 无 | 无同族可照；**standalone 侧也没有正则运行时**（`camel/standalone/` 无 regex 头）⇒ 要么内联 `std::regex`，要么留桥并说明 |
| 3 | `math:log_d` | `test/cases/compile/modules_213/values_cpp.cml` | 1 | cpp 值形态用例 | 无 | 照 `math:exp_{t}`（`operator_rules.cpp:1628`，`cmath("exp")`）写 `cmath("log")`，`log2/log10/log1p` 同理 |
| 4 | `math:shl_l` | `test/cases/compile/native/math_declaration_import.cml` | 1 | 声明探针 | 无 | 同 #1 的 bit 族（`infix("<<")`） |
| 5 | `math:shr_l` | 同上 | 1 | 声明探针 | 无 | 同 #1（`infix(">>")`） |
| 6 | `str:to_upper` | `test/cases/trans/cpp/runtime_bridge.cml` | 1 | **计划自己的例子**（`trans.cpp/links_runtime_warning` 断言的就是它） | 无 | 照 `str:split`/`str:find`（`:964`/`:973`，`runtimeFunction(...)`）；运行时 `src/stdlib/str/operators.cpp`、`case_tables.h` |
| 7 | `time:strftime` | `test/cases/compile/diag_render/runtime_time_format.cml` | 1 | 诊断渲染 | 无 | 照 `time:now`（`:1588`，`runtimeFunction("now", false)`）；时间格式化要 standalone 侧新函数或内联 |
| 8 | `test_support:rendezvous` | `test/cases/compile/native/para_declaration_import.cml` | 1 | 声明探针 | 无 | **不建议补**：测试同步原语，独立部署里没有意义 |
| 9 | `sim:asian_call_price` | `test/cases/compile/native/sim_declaration_import.cml` | 1 | 声明探针 | 无 | 可补（纯数值内核），但只有探针碰到，优先级最低 |
| 10 | `sim:pi_hits` | 同上 | 1 | 声明探针 | 无 | 同上 |
| 11 | `this:zen` | `test/cases/compile/native/this_declaration_import.cml` | 1 | 声明探针 | 无 | **不建议补**：玩具模块，打印固定文本，无独立语义 |

**判据说明**：`test/cases/compile/native/*_declaration_import.cml` 是"导入一个模块并点一个名字"的声明覆盖探针，不是真程序；`diag_render/runtime_*.cml` 是渲染诊断消息的用例。所以**真正被程序用到的只有一个**：`math:bit_xor_l`，而且是 benchmark（`rq1` 矩阵的两个 mandelbrot 程序）。

**一句结论**：cpp-standalone 要修的"桥"里，**唯一影响真实工作负载的是 `math:bit_xor_l`**（顺带把 `bit_and/bit_or/bit_xor/shl/shr` 的 `_i`/`_l` 整族补齐最省事，现在一条都没有）；`math:log_d`、`str:to_upper`、`time:strftime` 是"翻常见模块就一定会碰到"的，建议同批补；`re:test` 缺 standalone 正则运行时，属方案选择（内联 vs 留桥）；`this:zen`/`test_support:rendezvous` 建议明确不补并记一笔。

## 2. 另一类缺口：**不能桥、直接拒绝翻译**的算子（比桥更硬）

这些不是"回调运行时"，而是 `std::cpp` 连桥都不给（`bridgeCarries` 不收这个类型），程序在翻译期就失败 —— 补法不同（要的是独立翻译或类型支持，不是 bridge 条目）。实测前 12（按程序数）：

| 算子 | 程序数 | 结果类型举例 |
|---|---|---|
| `transforms:jvp` | 93 | `(x: float) => float pure`、`(m: float[2,3]) => float[...] pure`、`<w: float> (x: float) => float pure` |
| `autodiff:grad` | 51 | `<w: float> () => float pure`、`<x: float[2]> () => float pure` |
| `transforms:transpose` | 45 | `(x: float) => float pure`、`(x: float[2,3]) => float pure` |
| `autodiff:with_grad` | 37 | `<w: float> () => float pure` 等 |
| （无算子名，仅类型） | 25 | `int?`、`var int`、`var Option`、`f32[...]`、`f32[n - w + 1]` 等 |
| `transforms:first_with_as_param` | 17 | `<w: float> () => float pure` |
| `transforms:vmap` | 16 | `(r: f32[3]) => f32[3] pure` |
| `time:timed` | 14 | `(n: int) => (int, int)` |
| `tensor:matmul` | 7 | `float[2,2]`、`f32[...]` |
| `tensor:dim` | 5 | `f32[2,3]` |
| `tensor:multiply` / `nn:save_params` / `onnx:export_model` | 3 各 | `f32[784,256]`、`Mlp`、`(m: Mlp, x: float[...]) => float pure` |

`transforms:*`/`autodiff:*` 是**函数值算子**（`(x) => y` 这种类型出现在结果里），是 cpp-standalone 更大的那块缺口；它不在本清单的"桥"范围里，但排期时应当知道：**benchmarks 里 37/128 是被这一类挡住的**（150 个程序里有 39 个干净翻译，2 个桥，37 个拒，50 个其它错误）。

## 3. 源码里还可能有、但程序没碰到的

`camel inspect --ops test/cases/modules/stdlib/registry_all.cml` 在当尖列出 **474 个模块算子**；规则表 107 条（按类型后缀展开后覆盖更多）。也就是说：**除上面 11 个之外，还有一批注册算子同样没有规则，只是这 2027 个程序里没有一个摸到它们**。按模块与家族判断，最可能被下一个真实程序撞上的是：

- `math:` 的三角函数/指数/舍入族部分类型（`sin/cos/tan/atan/erf/expm1/hypot/sign/trunc/pow` 的 `_d/_f` 等），形状与 #3 相同（`cmath(...)` 一族）；
- `str:` 的 `to_lower`（与 `to_upper` 对称，探针只点了 `to_upper`）、`repeat`；
- `fs:`/`io:`/`json:`/`process:`/`env:` 的文件、终端、编码与进程族（`fs:read_bytes`、`json:encode`、`process:sleep` 等）—— 这些在独立部署里本来就存在"要不要给"的产品判断；
- `graph:`（71 个）与 `rewrite:`（18 个）基本是**编译器内部**用的算子，程序图里不该出现，撞不上属正常。

要一张**完整**的"规则表 vs 注册表"差集，可靠的做法是逐算子造一行最小程序跑一遍（474 个程序，构建机上约 1 分钟）；本次没做（不在委托范围），需要的话可以补。

## 4. 复核方式（可重跑）

临时探针（**已删，不进仓**）放在 `test/plans/probe/cpp-bridge-scan/`：一个计划条目 + 一个 `scan2.mjs`，参数 `--camel ${camel} --dirs benchmarks,test/cases/trans/cpp,test/cases/compile`，对每个 `.cml` 跑 `std::cpp std::nop`。当次读数（构建机，load ~50）：

```
[PASS] cpp_bridge_scan                                       168.73 s
vpali exit 0 (transfer 5.1 s, wait 0.0 s, build 15.3 s, plan 188.9 s; total 211 s)
scan.total programs=2027 bridged=11 operators=11
scan.per_root
benchmarks        {"programs":128,"bridged":2,"refused":37,"otherError":50,"clean":39}
test/cases/compile  {"programs":1820,"bridged":8,"refused":316,"otherError":784,"clean":712}
test/cases/trans/cpp {"programs":79,"bridged":1,"refused":0,"otherError":2,"clean":76}
```

算子清单原文（当次桥接行，逐行）：

```
benchmarks/rq1/matrix/b1_mandelbrot.cml      math:bit_xor_l
benchmarks/rq1/matrix/c2_mandelbrot_rows.cml math:bit_xor_l
test/cases/trans/cpp/runtime_bridge.cml      str:to_upper
test/cases/compile/diag_render/runtime_regex.cml      re:test
test/cases/compile/diag_render/runtime_time_format.cml time:strftime
test/cases/compile/modules_213/values_cpp.cml        math:log_d
test/cases/compile/native/math_declaration_import.cml math:shl_l math:shr_l
test/cases/compile/native/para_declaration_import.cml test_support:rendezvous
test/cases/compile/native/re_declaration_import.cml   re:test
test/cases/compile/native/sim_declaration_import.cml  sim:asian_call_price sim:pi_hits
test/cases/compile/native/this_declaration_import.cml this:zen
```
## 5. 决策：补哪些、不补哪些
- **补**：整数位运算整族（`bit_and`/`bit_or`/`bit_xor`/`shl`/`shr` 的 `_i`/`_l`）先做——它挡着 `b1`/`c2` 两格；`math:log_*`、`str:to_upper`/`to_lower`、`time:strftime` 同批。
- **不补**：`this:zen`、`test_support:rendezvous`。它们留着当 `trans.cpp/links_runtime_warning` 的桥接载体——那条用例断言"链接运行时并给出告警"，全补完它就没有载体了。
- **先不定**：`re:test`（`camel/standalone/` 没有正则头，内联 `std::regex` 还是留桥是方案选择）——冻结前不做，记进发版后的事项。
- **另立一笔**：`transforms:jvp`、`autodiff:grad`、`transforms:transpose`、`autodiff:with_grad` 是**结果是函数值、翻译期直接拒绝**，要的是"发射函数值"而不是补桥，归发版后；冻结前只把因此缺的 `cpp` 格标 `absent`（实测：三张表 0 格）。