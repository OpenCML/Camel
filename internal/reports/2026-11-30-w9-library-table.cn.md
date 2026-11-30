# W9：五个库一张表（代码量 / 规则条数 / 用到的通用算子 / 契约怎么检验）

十二小时表（`internal/plans/2026-11-30-12-to-24.cn.md` 第 8 格）要"一张表，五行进表"；设计转述在 `internal/plans/2026-11-30-cc-data-gaps.cn.md:33`：**每个库一行——求导、量化、ONNX 导出、等价饱和优化器、批处理（`vmap`）——列为代码量、规则条数、用到的通用算子、契约怎么检验**。

## 口径来源（先说清，免得读成"与设计逐字核对过"）

本机**查不到**两处前提，已按 `camel-lane` §1 先核后报，不编靶子：

- **`CC2027/eval/DESIGN.md` 不是本机文件**。`D:\Projects` 与 `C:\Users\Zhenjie` 下递归找不到 `CC2027` 目录；`D:\Projects\Camel`、`Camel-wt\docs`、`D:\Temp\cap542` 三条树的 `git log --all -- CC2027` 都是 0 笔。它只在 `internal/work/cc-eval-readings/item.toml` 的 `links` 与计划页 `2026-11-30-12-to-24.cn.md:40`（"读数放进**归档仓库** `CC2027/eval/results/<定版提交>/`"）里被引用 ⇒ **是另一个归档仓库**。
- **旧表也不在本机**：`Camel-wt\**` 与 `D:\Temp\**` 里命中"库规模表 / w9-library-table"的 118 个文件**全是计划页**，没有旧表本身；`internal/work/cc-eval-readings/` 里 W9 只有一行判据，无读数。

因此本表的口径来源是**本机能查到的两处权威转述**：

1. `internal/plans/2026-11-30-cc-data-gaps.cn.md:33`（五行四列的行列定义）；
2. `internal/plans/2026-11-30-12-to-24.cn.md:30`（十二小时表第 8 格"一张表，五行进表"）。

准确说法是：**按转述的行列重出**。行列的核对已由决策者完成——`D-1130-363`：**决策者已对照 `DESIGN` §8.2 第 2 问**（每库一行——求导、量化、ONNX 导出、等价饱和优化器、批处理；列为代码量、规则条数、用到哪些通用算子、契约如何检验），原文在决策者手里，本机不需要也不应该再找 `CC2027`：**凡要"与设计逐字核对"的，以 `internal/plans/` 里他转写的判据为准，核原文归他**。

## 表（五行 × 四列）

计数树 `D:\Temp\cap542` @ `3d2cd2625a`（`status` 0 行，主检出泄漏检测 0 行）。

| 库 | 代码量（文件 / 行；cml 与 C++ 分列） | 规则条数（哪个文件/表） | 用到的通用算子 | 契约怎么检验 |
|---|---|---|---|---|
| **求导** | **39 文件 / 35 785 行**（cml 5 / 4 985，C++ 34 / 30 800） | `rulesets/jvp.cml` **126** 条 `export rule` + `rulesets/transpose.cml` **77** 条 ⇒ **203 条**（两个规则表，不是一个库里的同质条目）；C++ 引擎 `autodiff/rules.cpp` 42 行（冻结对照，不删） | 源里点名的内核算子 URI **41 个**（`:op/add_d`、`add_f`、`add_l`、`mul_d`、`pow_d`、`pow_f`、`sub`、`sub_l`、`cast`、`copy`、`where`、`fill`、`at`、`idx_arr`、`idx_take`、`len_arr`、`slice_sub`、`access` 等；`:struct/append_arr_owned`、`concat_arr`、`copy_arr`、`len_arr`、`range`、`zip`）；规则左端算子名 **55 个** | `feat/modules/autodiff.plan.toml`、`autodiff_library_forward`、`autodiff_library_reverse`、`autodiff_value_with`、`autodiff_inspection`、`feat/transforms/compositions`（`grad_vmap_f` / `vmap_grad_f`） |
| **量化** | **1 文件 / 72 行**（cml 1 / 72，无 C++） | `rulesets/int8.cml` **1** 条 `rule`（`matmul_int8`，左端算子 `matmul`） | 内核 URI **0**；用 tensor 模块算子 `abs`、`matmul`、`max`、`minimum`、`where` + `graph:is_constant` | `feat/modules/rules_quant.plan.toml`（3 条：`rules.quant_int8_weight_round_trip`、`rules.quant_int8_tolerance_is_compared`、`rules.quant_int8_needs_the_precision_permission`） |
| **ONNX 导出** | **22 文件 / 15 164 行**（cml 1 / 117，C++ 21 / 15 047） | `onnx/lowering.cpp` 的 `add("<uri>", …)` 注册表 **67 条**（`tensor:` 52 / `nn:` 6 / `:op/` 6 / `:tangent/` 2 / `math:` 1） | 源里点名的 URI **30 个**（`:op/add_`、`sub_`、`mul_`、`div_`、`neg_`、`eq_`、`lt_`、`le_`、`gt_`、`ge_`、`and`、`or`、`not`、`atod`、`atof`、`atoi`、`atol`、`atobf`、`idx_arr`、`idx_take` 等；`:struct/append_arr`、`concat_arr`、`append_arr_in_place`） | `feat/modules/onnx.plan.toml`、`onnx_c7_in_program`、`onnx_cc_backward`、`onnx_loop_collect`、`onnx_with_forms` |
| **等价饱和优化器** | **19 文件 / 8 526 行**（cml 4 / 1 607，C++ 15 / 6 919） | `rules.cml` **37** 条 `rule`（规则书）；`opt.cml` **6 个遍**：`opt::fold`、`cse`、`inline`、`dce`、`algebra`、`saturate` | 源里点名的 URI **23 个**（`add_bf`、`add_d`、`add_f`、`add_f6`、`div_*`、`mul_*`、`neg_*`、`sub_*` 全族） | `feat/opt/algebra.plan.toml`、`algebra_rules`、`cxx_isolation`（Lang 遍对 C++ 遍逐字节）、`internal/reports/2026-11-30-w8-saturation-vs-greedy.cn.md` |
| **vmap（批处理）** | **5 文件 / 1 847 行**（cml 1 / 664，C++ 4 / 1 183） | `rulesets/vmap.cml` **27** 条 `rule` | 内核 URI **2 个**（`:op/idx_arr`、`:op/mul_d`）＋规则左端算子名 **26 个**（`vmap_add`、`div`、`mul`、`matmul`、`concat`、`dim`、`max`、`min`、`mean`、`argmax`、`argmin` 及其 `_axis` 变体、`vmap_where` 等） | `feat/compile/rulesets.plan.toml`（38 条，其中 vmap 用例去重 17 个）、`feat/modules/jax_alignment.plan.toml`（`batching.vmap`、`batching.tensor`、`absent.in_axes`）、`feat/transforms/compositions`（`compositions.*`） |

## 每列的计数命令（都可复算，原文见交回）

```powershell
# 代码量（文件数 + 行数，按库的文件集；行用 Get-Content|Measure-Object）
$lib = @(git ls-files -- src/stdlib/autodiff) +
       @('src/stdlib/autodiff.cml','src/stdlib/vjp.cml',
         'src/stdlib/rulesets/jvp.cml','src/stdlib/rulesets/transpose.cml') +
       @(git ls-files -- src/stdlib/transforms | ? { $_ -match 'jvp|split|transpose' })
$lib.Count ; ($lib | % { (Get-Content $_ | Measure-Object).Count } | Measure-Object -Sum).Sum

# 规则条数
Get-Content src/stdlib/rulesets/{int8,jvp,transpose,vmap}.cml, src/stdlib/rules.cml |
  Select-String -Pattern '^\s*(export\s+)?rule\s'

# ONNX 注册表条数
Get-Content src/stdlib/onnx/lowering.cpp | Select-String -Pattern '^\s*add\("([^"]+)",'

# 通用算子：① 源里点名的内核 URI；② 规则左端算子名（rule … { 与配对 } 之间取行首标识符）
Select-String -Path <该库文件> -Pattern ':(op|struct|graph|module|cell|loop)/[a-zA-Z0-9_]+' -AllMatches
```

原文输出：

```
求导: 文件 39（cml 5 / 其它 34）    行 35785（cml 4985 / 其它 30800）
vmap: 文件 5（cml 1 / 其它 4）      行 1847（cml 664 / 其它 1183）
量化: 文件 1（cml 1 / 其它 0）      行 72（cml 72 / 其它 0）
ONNX导出: 文件 22（cml 1 / 其它 21） 行 15164（cml 117 / 其它 15047）
等价饱和: 文件 19（cml 4 / 其它 15） 行 8526（cml 1607 / 其它 6919）

int8=1  jvp=126  transpose=77  vmap=27  rules.cml=37
onnx lowering add(): 67（tensor=52 nn=6 :op=6 :tangent=2 math=1）
通用算子: 求导 41 / ONNX 30 / 等价饱和 23 / vmap 2＋26 / 量化 0（+tensor 5 个名字）
```

## 三处判断（表里照实写，不替设计选口径）

1. **量化这一行只有 72 行 / 1 条规则**——今天的"量化库"就是 `rulesets/int8.cml` 一个规则集（`#requires(change_precision)` 的 `matmul_int8`）。若设计认为"量化库"在别处（例如 tensor 的量化算子），那是本机没找到的第 6 个位置。
2. **"规则条数"对求导要分两块读**：126（前向 `jvp`）+ 77（反向 `transpose`）是两个规则表；本表按"两个表合计 203"写并注明文件。
3. **"通用算子"给了两种读法**：URI 字面量 / 规则左端算子名。vmap 这类库的规则是**调用形**（`vmap_matmul(...)`），只数 URI 会漏到 2 个，只数规则左端又漏掉它真调的 `:op/` ⇒ 两列都贴，避免选择性口径。

## 与旧表的关系

**旧表的位置已知**（`D-1130-363`）：它就是 `cc-eval-readings` 事项里 **20:15 那张按模块数的声明面计数表**，不必再找。两表的关系是**换轴**，不是改数：

- **行**：从"模块"变成"**五个库**"（求导、量化、ONNX 导出、等价饱和优化器、`vmap`）；
- **列**：从"模块 / 算子表"变成"**代码量 / 规则条数 / 用到的通用算子 / 契约怎么检验**"；
- 这正是 `2026-11-30-cc-data-gaps.cn.md:33` 记的方向（旧表"现在是按模块数的声明面"）。

**逐项数字"变了多少、为什么"本机填不了**：旧表的行数据不在本机（`Camel-wt\**` 与 `D:\Temp\**` 里 118 个"库规模表"命中全是计划页）。要填就由决策者把他那张的读数贴过来，本报告只负责"新表这一侧的数字与可复算命令"（每列的命令在上一节）。

## 量化一行的如实说明（决策者点名保留）

量化库**目前只有 `rulesets/int8.cml` 一条规则**（代码量 1 文件 / 72 行）。**照实留着，不替它凑**：决策者会给论文会话的读数里点明"量化库目前只有一条规则"（`D-1130-363`）。