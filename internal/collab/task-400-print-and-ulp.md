# 浮点打印一致性 + 超越函数 ulp：表与可复跑口径（`task-400` ②③）

枝 `docs/notes6`，树 `D:\Projects\Camel-wt\docs`。**纯测量，无任何语义/实现改动。**

```
[provenance] tip 3fc4a30c09db8dba82c94558bd228bb0508a9814 | binary built 2026-11-28T08:59:21+08:00
             tree /home/zjwei/camel-work/docs [TREE] clean | host 88zjwei | mode direct CLI probes
```

探针源码**不在仓库里**，放在工作树外的 `D:\Projects\Camel-wt\`（`docs` 是其下的 worktree）：

| 文件 | 用途 |
|---|---|
| `probe_print.cml` | ② 解释器入口：`println` / `string()` / `format<...>("{}")` / `f32` / 最小 subnormal，一次跑完 |
| `probe_v1.cml` … `probe_v7.cml` | ② main 边界：7 个 `func main() => float { return <值> }`，各跑一次 |
| `probe_gir2.cml` | ② gir/dot：`println(1.0+0.1, -0.0, 1e300*1.0, 5e-324)`，看常量标签 |
| `probe_ulps.py` | ② 的参考对照与 ③ 的整张表：自己生成 `/tmp/probe_print2.cml`、`/tmp/probe_ulp.cml`，跑 camel，算 ulp |

## ① 入口普查：这条路上只有一个格式化函数

| 入口 | 位置 | 最终函数 |
|---|---|---|
| `println` / `print(x)` | `src/stdlib/std/builtin/operators/io.cpp:82,136` → `printSlot` | `src/kernel/core/rtdata/print.cpp:134,137` → `floatText` |
| `string(x)` / 值的文本 | `str.cpp:418`、`cast.cpp:128,134` | `floatText` |
| `format("{}")` 裸占位 | `float_format.h:57,61` | `floatText`；**带 spec**（`{:.3}`）走 fmt，是按 spec 的另一条规则，不是默认文本 |
| 数组/元组/结构/集合/variant 元素 | 同一 `printSlot`（`print.cpp:181` `printSlotCapped`、`:404`） | `floatText` |
| 帧/debugger 转储 | `base.h:215` `printSlotSafe`、`frame.h:276` `printSlotsTo` | `printSlot` |
| **驱动在 main 边界的那次输出** | `src/kernel/execute/entry_args.cpp:590` 装 handler、`:631` `rtdata::printSlot(text, value, resultType)` | `floatText`（与 `println` 同一个函数） |
| `--dump` / gir / dot 数值 | `builder_tags.cpp:341,344`（`floatText`）、`gir_metadata.cpp:49`、`gir_canonical.cpp:897`（`printSlot`）、`node_attrs.cpp:229`（`floatText`） | `floatText` |
| standalone 生成的 C++ | `src/stdlib/std/cpp/include/camel/standalone/format.h:81,406,595,605`（`num.h:228`），该头 `#include "camel/utils/number_text.h"` | **同一个 header 函数**，无第二份实现 |

唯一实现：`camel::utils::floatText`（`src/kernel/include/camel/utils/number_text.h:662`）；库交接前
`withoutNaNSign`（`:704`）把 NaN 的符号去掉。全树没有第二个浮点文本实现。

## ② 打印一致性表

| 值 | println | string() | format("{}") | main 边界 | gir 常量标签 | Python `repr` | C `%g` |
|---|---|---|---|---|---|---|---|
| 1.0 | 1.0 | 1.0 | 1.0 | 1.0 | —（未测） | 1.0 | `1` |
| 0.1 | 0.1 | 0.1 | 0.1 | 0.1 | —（未测） | 0.1 | 0.1 |
| 1e300 | 1e+300 | 1e+300 | 1e+300 | 1e+300 | 1e+300 | 1e+300 | 1e+300 |
| -0.0 | -0.0 | -0.0 | -0.0 | -0.0 | -0.0 | -0.0 | `-0` |
| nan | nan | nan | 写不出¹ | nan | 写不出² | nan | nan |
| inf | inf | inf | 写不出¹ | inf | 写不出² | inf | inf |
| 5e-324（最小 subnormal） | 5e-324 | 5e-324 | 5e-324 | 5e-324 | 5e-324 | 5e-324 | `4.94066e-324` |
| 1.0+ulp | 1.0000000000000002 | 同左 | 同左 | 同左 | —（未测） | 1.0000000000000002 | `1` |
| f32(0.1) | 0.1 | 0.1 | —（未测） | —（未测） | —（未测） | f32 自身舍入的最短 | 0.1 |

**判据口径（`lead` 2026-11-28 定）**："`%g`-类"指 printf general 那一族**风格**，判据实体是
**最短可回读**（设计原则 7.7）；参考实现 = `repr` / Ryu / `std::to_chars` shortest，**不是字面 `%g`**。
上表 10/10 与 `repr` 逐字相同 = 达标；与字面 `%g` 的 4 处差异（`1.0→1`、`-0.0→-0`、`1.0+ulp→1`、
`5e-324→4.94066e-324`）**不是缺陷**——按字面 `%g` 会把 `1.0+ulp` 与 `1.0` 撞成同一串，破坏可回读。

¹ `nan`/`inf` 写不进 `format<...>("{}")`：实参必须是尖括号里的常量，而它们是 `math` 的 `let` 值。
² 同理，gir 里 `nan`/`inf` 不是字面常量节点（来自 `math` 模块的 `let`）。
这两条是**语法限制，不是文本差异**：它们与其余值走的是同一个 `floatText`。

## ③ 超越函数 ulp 表（34 例，全部 0 ulp）

参考 = glibc（host 上 Python `math.*` 即 libm）。每例把 Camel 印出的文本按 shortest-round-trip
回读成 double，与参考算位序差（`ordered(b) - ordered(a)` 的绝对值，同号；特殊值单列）。

| 函数 | 输入（贴边界点） | ulp 差 |
|---|---|---|
| exp | 1e-320（次正规）、1-ulp=0.9999999999999999、ln2、709.782712893384（溢出前）、-745.1332191019412（下溢到 0） | 5/5 → 0 |
| log | 5e-324（最小次正规）、1-ulp、1.0、1+ulp、DBL_MAX | 5/5 → 0 |
| sin | 1e-320、1.0、π、1e300（巨幅参数约简） | 4/4 → 0 |
| cos | 1e-320、1.0、π、1e300 | 4/4 → 0 |
| tan | 1e-320、1.0、π/2 最近值、1e300 | 4/4 → 0 |
| atan | 1e-320、1.0、1e300、-inf | 4/4 → 0 |
| pow | 0^0、(-0.0)^3、(-2)^3、2^0.5、2^-1074（下溢）、2^1024（→inf）、5e-324^2（→0）、0^-1（→inf） | 8/8 → 0 |

特殊值全部精确：`0^0 = 1.0`、`(-0.0)^3 = -0.0`、`2^1024 = inf`、`2^-1074 = 5e-324`、`0^-1 = inf`、
`log(0) = -inf`、`nan` 印作 `nan`（从不 `-nan`）。**没有一例超过 `math.cml:12-15` 声明的 2 ulp 界。**

### 限定一：同机比 glibc 测 0 ulp 是构造必然，不是跨设备证据

interpreter 的 f64 核**就是平台的 libm**：`src/stdlib/math/operators.cpp:127-129` 直接
`return toSlot(std::exp(...))`（`log`/`sin`/`cos`/`tan`/`atan`/`pow` 同形）。所以在同一台机上与
glibc 比得到 0 ulp 是**定义上必然**。这张表只否证了"Camel 自己这条路上有偏差"；**没有**测到别的
平台、别的 libm，也**不能**当作"2 ulp 承诺在跨设备上成立"的证据。

### 限定二：`std::cpp` 这一列要**手工链接行**才读得出来——四后端那一行读不出，原因是链接行的 stdlib 版本，不是导出、不是桥接代码

含超越函数的程序在 `std::cpp` 生成的代码里走 **bridge**（6 处 `rt::bridge::call`，名字
`math:{atan,cos,log,pow,sin,tan}_d`，`exp` 被常量折叠掉了）。四后端跑它时 `std::cpp` 构建失败：

```
[FAIL] std::cpp 1  clang: error: linker command failed with exit code 1
```

**不是桥接代码或导出表的问题**（此处更正本页初稿的一条读数：初稿写"`libcamel.so` 不导出
`camel::standalone::bridge`"，那是 `nm -D` **漏了 `-C`** 去 grep mangled 名的测量错误）。改后读数：

```
nm -D -C --defined-only out/latest/libs/libcamel.so | grep -c "standalone::bridge"  => 5   （含 bridge::call）
```
真正的失败是**链接行把编译器的旧 libstdc++ 放在 install 自带的新版前面**：
`clang++ 14 / g++ 12.3` 的 `libstdc++.so.6` 没有 `GLIBCXX_3.4.36`，而 `libcamel.so` 需要用
`out/latest/libs/libstdc++.so.6`（16.2.0，install 自带）。逐字报错：

```
undefined reference to `std::__detail::__wait_impl(...)@GLIBCXX_3.4.35'
undefined reference to `std::__detail::__notify_impl(...)@GLIBCXX_3.4.35'
undefined reference to `std::ios_base_library_init()@GLIBCXX_3.4.32'
undefined reference to `std::basic_format_arg<...>::_M_handle_unrecognized() const@GLIBCXX_3.4.36'
undefined reference to `std::__cxx11::basic_string<...>::_M_replace_cold(...)@GLIBCXX_3.4.31'
```

**只影响 bridged 程序**（只有它们才 `-lcamel`）；纯 standalone 的打印探针（0 处 bridge）四后端 PASS。

#### 手工链接行：这一列读得出来，且与 `nvm` 逐字相同

四后端那一行把编译器的 stdlib 放在前面，所以链不上；**把 install 自带的 `libstdc++.so.6`
显式写在命令行上**就链得上（`-L` 只调顺序**不够**——`-lstdc++` 仍会挑到 gcc-12 那份，实测仍报
`GLIBCXX_3.4.35` 未定义）：

```bash
TREE=/home/zjwei/camel-work/docs; LIBSTD=$TREE/out/latest/libs
# 1) 生成（该命令的 stdout 里，C++ 正文之后还跟着程序自己的输出，按 `int main(int argc, char **argv)`
#    那一段截到它的 `}` 为止）
$TREE/out/latest/bin/camel /tmp/probe_ulp.cml std::cpp > /tmp/ulp_out.txt
n=$(grep -n "int main(int argc, char \*\*argv)" /tmp/ulp_out.txt | head -1 | cut -d: -f1)
head -n $((n+2)) /tmp/ulp_out.txt > /tmp/ulp.cpp          # 34 行 println 的探针
# 2) 手工链接行：install 自带的 libstdc++.so.6 显式在列，排在编译器默认的 gcc-12 之前
clang++ -std=c++20 -O2 -ffp-contract=off -w \
  -I$TREE/src/stdlib/std/cpp/include -I$TREE/src/kernel/include \
  /tmp/ulp.cpp -o /tmp/ulp_bin \
  -L$LIBSTD -lcamel $LIBSTD/libstdc++.so.6 -Wl,-rpath,$LIBSTD
# 3) 运行要有模块搜索根（程序旁边没有 stdlib 时）：否则运行期抛 camel::core::error::Diagnostic
CAMEL_HOME=$TREE/out/latest /tmp/ulp_bin > /tmp/cpp_out.txt
```

读数（tip `2143659574` 的树、`binary built 2026-11-28T08:59:21+08:00`、host `88zjwei`）：

```
link: exit 0
/tmp/cpp_out.txt  34 行   /tmp/nvm_out.txt (std::nvm) 34 行
diff /tmp/nvm_out.txt /tmp/cpp_out.txt   =>  SAME
```

⇒ ③ 的 cpp 列 **34/34 与 nvm 逐字相同**，既无文本差也无 ulp 差（文本相同 ⇒ 回读的 double 相同 ⇒
对 glibc 的 ulp 差同样 34/34 为 0）。**导出与桥接代码本身没有问题**，四后端那一行的问题纯粹是
链接行选 stdlib；`run.py` 属元层，不归本页改。

同一手工行跑对照用例 `test/cases/compile/diag_render/runtime_regex.cml`（唯一被允许桥接并链接运行时的
程序）：链接 exit 0，运行 exit 1（它就是一条诊断渲染用例），**输出与 `std::nvm` 逐字相同**：

```
error[RuntimeDiag::RegexInvalid]: 're.test': '(unclosed' is not a valid regular expression: Mismatched '(' and ')' in regular expression.
  --> test/cases/compile/diag_render/runtime_regex.cml:4:29
   |
 4 |     println('abc'->has_match<'(unclosed'>)
   |                             ^^^^^^^^^^^^^
help: Patterns use the ECMAScript syntax. A character with a special meaning is matched literally when it is written with a backslash.
diff /tmp/regex_nvm.txt /tmp/regex_cpp.txt  =>  SAME
```

**不要**为此改 `bridge::call`、`bridged.txt` 策略或把桥接调用改直调。

## 怎么重跑

前置：探针在 `D:\Projects\Camel-wt\`（工作树外）。上传并跑（host `88zjwei`，树 `/home/zjwei/camel-work/docs`）：

```powershell
# 上传（PowerShell 一侧；probe_v1..v7 与 probe_gir2 同法）
Get-Content -Raw D:\Projects\Camel-wt\probe_print.cml | ssh 88zjwei "cat > /tmp/probe_print.cml"
Get-Content -Raw D:\Projects\Camel-wt\probe_gir2.cml  | ssh 88zjwei "cat > /tmp/probe_gir2.cml"
1..7 | ForEach-Object { Get-Content -Raw "D:\Projects\Camel-wt\probe_v$_.cml" | ssh 88zjwei "cat > /tmp/probe_v$_.cml" }
# ②+③ 两张表：脚本自己生成两个探针并算参考
Get-Content -Raw D:\Projects\Camel-wt\probe_ulps.py  | ssh 88zjwei "mkdir -p /tmp/t400; cat > /tmp/t400/probe_ulps.py"
ssh 88zjwei "cd /home/zjwei/camel-work/docs; python3 /tmp/t400/probe_ulps.py"
```

期望（逐字，关键行）：

```
== (2) float print … ==            10 行，最后一列 match 全部为 repr
== (3) transcendental ulp … ==     34 行，ulp 列全部为 0
   cases with a nonzero ulp difference: 0 of 34
```

单点复跑（每条都是一次 CLI 调用）：

```bash
cd /home/zjwei/camel-work/docs
# ② 三个解释器入口 + f32 + 最小 subnormal：期望 30 行，含 1.0 / 0.1 / 1e+300 / -0.0 / nan / inf / 5e-324 各三遍
./out/latest/bin/camel /tmp/probe_print.cml std::nvm
# ② main 边界：每个只会印它返回的那一个 float
for f in v1 v2 v3 v4 v5 v6 v7; do ./out/latest/bin/camel /tmp/probe_$f.cml std::nvm; done
#   期望依次: 1.0  0.1  1e+300  -0.0  nan  inf  5e-324
# ② gir 常量标签：期望 5 行 DATA，其中常量四行 label="1.1" / label="-0.0" / label="1e+300" / label="5e-324"
#   （第五行是 label="Function(graph=main, …)"）
./out/latest/bin/camel /tmp/probe_gir2.cml std::gir | grep 'type="DATA"'
# ②/③ 四后端（只对无 bridge 的程序）：期望 PASS: 1 of 1 programs say the same thing on four back ends
export CAMEL_HOME=$PWD/out/latest
python3 test/tools/cppexec/run.py --four-backends /tmp/probe_print.cml
```

`probe_ulps.py` 自带参考实现：`repr`（最短可回读）与 `'%g'`（对照，不是判据）；ulp 差用
bit-pattern 的 ordered 映射算，`nan`/`inf` 单列。换树/换 tip 重跑时，只改脚本里的 `CAMEL`/`TREE`。

## 边界

- 不改打印格式、不改函数实现去凑 ulp、不放宽任何 ulp 界；读数不一致先报读数（本页全部是读数）。
- `f32`/`bf16`/`f16` 的文本走各自的舍入（`halfText`），本页只测了 `f32(0.1)` 一例，未普查窄类型。
- `format` 的 spec 路径（`{:.3}` 等）是 fmt 的规则，不在本页判据内。