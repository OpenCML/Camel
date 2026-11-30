# RQ3 · W6 与 W9 的读数（构建机，不量时间）— 初步版

`tip 248bcdc728`（`lane/commit-walk`；源码与 `origin/integration fcd31fa9c4` 相同，本枝只多 9 行 `draft_session.cpp`，与本次读数无关）· 构建机 `zjwei@camel-work` `[load]` 30–50（1m，含约 3 核非 Camel）· 2026-11-30 · **初步版，不是定版读数**。

口径出处：`internal/plans/2026-11-30-12-to-24.cn.md:26`（W6）、`D-1130-199`（W9）；行的意思照 `CC2027/eval/DESIGN.md` 第十一节与 `2026-11-28-cc-eval-preliminary.cn.md` 里 RQ3 三行的原文，**不换口径**。

## W6-1 · Lang 写的优化遍对 C++ 版，全语料

语料 = `test/cases` + `benchmarks` + `examples` + `exemplars` 里全部 `.cml`，**4433 个程序，不是抽样**。每个程序两边各跑一条流水线，跑到 `std::nvm` 的终稿输出：

- Lang 侧：`opt::fold opt::cse opt::dce opt::inline`（`src/stdlib/opt.cml`）
- C++ 侧：`std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline`
- 节点数：`std::stats` 的 `GRAPH_STATS.nodes`；代码行数：`std::cpp` 输出的行数

**逐字节相同数必须拆开读，4373 这个数不单独出现**（前一次交回把它写成一行，会让人以为那 1694 个比过字节）：

| 桶 | 程序数 |
|---|---|
| 两边都跑到（exit 0） | 2471 |
| └ 其中逐字节相同 | **2444** |
| └ 其中逐字节不同 | **27** |
| 两边都被前端拒（诊断相同，未比字节） | 1694 |
| 一边超时（20 s） | 14 |
| 一边非零、另一边不是同一形态 | 254 |
| 合计 | 4433 |

节点与行数（全语料合计，含未跑到的程序各自的 0）：

| 量 | Lang 侧 | C++ 侧 |
|---|---|---|
| 节点数合计 | 360,597 | 412,341 |
| `std::cpp` 代码行合计 | 233,807 | 222,644 |

**27 个不同者逐名归因**（`w6-1-divergent.csv`）：`test/cases/linear/nvm/{acc,fib1,fib2}.cml`、`test/cases/perf/fib_recursive.cml`、`test/cases/smoke/core/fib10_pipeline.cml`、`test/cases/para/core/*`（4 个）、`test/cases/modules/**`（8 个）、`test/cases/loops/grad_*.cml`（2 个）、`test/cases/compile/var/unused_assigned_value_both_bodies.cml`、`test/cases/opt/e9/{rc07_seed140,rc29_seed311}.cml`、`test/cases/linear/runtime/var_read_before_{region,write}.cml`。
**归因状态：27 条分歧已逐条给出第一处分歧的原文（CSV 的 `evidence` 列）**，其中 16 条仍记 `not attributed`——理由逐条写在 `w6-1-divergent.csv` 的 `evidence` 里：3 处非语义（打印的图 id、两处空行）、1 条浮点末位级差、1 条成比例差、其余 11 条"两侧都 exit 0、只差打印内容"缺一条"应有读数"的裁定。**这一列现在有内容，但仍不足以判谁错。**

### W6-1 的重算：怎么算、稳不稳、语料漂了多少

**这一节的桶不是拷来的，是能重算的**：`internal/tools/w6-bucket-count.ps1` 在构建机上把语料跑两遍（Lang 侧一遍、C++ 侧一遍），只按**退出码与输出字节**归类，**不读、不打印、不比较时间**：

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> `
    -RemoteTree <tree on that host> -RemoteCamel <tree>/out/latest/bin/camel
```

桶的定义就是脚本里那五行：两边 exit 0 且 stdout 字节相同 = **相同**；两边 exit 0 而字节不同 = **不同**；两边都非零且 stderr 字节相同 = **都拒**；任一边 124 = **超时**；其余 = **另一种形态**。`-Records <tsv>` 只重算不重跑，`-SelfTest` 用六条已知记录校验这套算术。

**"不同"那个数是"这一轮的不同"，不是"恰好这么多个程序会分歧"。** 两轮同一条命令（先 4572 个程序、后 4603 个）对照：`test/cases/modules/io/roundtrip.cml` 一轮不同、一轮相同；`test/cases/para/core/block_sort_merge.cml` 一轮相同、一轮不同；`test/cases/para/core/bootstrap_medians.cml` 两轮都不同，但它读线程数与时钟。**读时钟、读路径、按线程顺序打印的用例不能当优化分歧引用**——同类的还有 `test/cases/perf/fib_recursive.cml`、`test/cases/modules/std/time/basic.cml`、`test/cases/linear/jit/perf_fib_smoke.cml`。论文里要写成"某一轮观察到的 N 条"，不能写成"有 N 个程序会分歧"。

**两轮一模一样、可以引用的 5 条**（两侧行为不同且可重复，不是时间也不是路径）：

| 程序 | Lang / C++ 退出码 | 形态 |
|---|---|---|
| `test/cases/modules/dup_protocol.cml` | 134 / 134 | 两侧都 abort |
| `test/cases/modules/autodiff/library_vjp_rule_constant.cml` | 139 / 0 | Lang 侧段错误 |
| `test/cases/modules/autodiff/library_loop_branch_in_machine.cml` | 0 / 139 | C++ 侧段错误 |
| `test/cases/compile/transforms/jvp_range_loop_is_lifted.cml` | 0 / 139 | C++ 侧段错误 |
| `test/cases/compile/transforms/transpose_loop_escape_int.cml` | 0 / 139 | C++ 侧段错误 |

**"都拒"这一桶是松的**：它按"两边退出码都非零且 stderr 字节相同"归类，所以**含 abort（134）与程序自己 `exit(3|4|5|7|9)` 的用例**，不等于"同一条前端诊断"的严格定义。本页 W6-1 表里的 1694 也是这个口径，引用时要写清。

**语料漂移（只报，不改本页的数）**：本页的 `4433` = 页内 tip 上 `test/cases` 4330 + `benchmarks` 68 + `examples` 35，与 `w6-lang-vs-cxx.csv` 的 4433 行逐条相同；`exemplars` 在任何 tip 上都不存在（贡献 0 行），本页口径里那个名字应去掉。
上面那张桶表跑的那棵树是 `test/cases` 4468 + `benchmarks` 100 + `examples` 35 = **4603**（较本页 **+170 = 新增 171 个 `.cml` − 删去 1 个**）；今日 `origin/integration` 尖是 4444 + 100 + 35 = **4579**（**+146 = 新增 175 − 删去 29**，29 个是别的车道删掉的用例）。多出来的是新增用例（`test/cases/modules` +67、`benchmarks/cc` +15、`benchmarks/rq3` +15 最多），不是本页漏了目录。
**上面桶表的 `2458/19/1953/14/159` 与"合计 4603"只属于那一棵树**（工具枝 `acc3d386fb`、底 `3f0e2bd2f4`）；**当尖不是 4603**，引用这些数必须同时写树。本页原有的数保持原样，等按某一棵树重数后再改。

**一次全量的桶**（树 = `lane/paper-numbers-scripts-b1-tool` @ `acc3d386fb`，底 `3f0e2bd2f4`；构建机 1m load 14–17）：

| 桶 | 程序数 |
|---|---|
| 两边都跑到、逐字节相同 | 2458 |
| 两边都跑到、逐字节不同 | 19 |
| 两边都拒（stderr 同字节） | 1953 |
| 一边超时（20 s） | 14 |
| 另一种形态 | 159 |
| 合计 | 4603 |

同一支脚本早一轮跑出 `4572 / 2438 / 19 / 1945 / 14 / 156`。两次差的是**被枚举到的程序数 +31**，**不是分类器改了**：第一版的 `find … | while read` 让被跑程序继承了清单管道作 stdin，读 stdin 的用例吃掉了清单里后面的路径；改成清单落文件、重定向喂循环、两次都 `< /dev/null` 之后，枚举数等于记录数。`-Records` 复算旧记录仍是 `4572 / 2438 / 19 / 1945 / 14 / 156`，可见变的是跑到了多少程序，不是归类规则。

## W6-2 · 写错的阶段能否被发现

**前缀差分**（仓内 `test/tools/progen/progen.py diff`，DESIGN 第 20 条要的生成器与差分脚本；参考输出由 `model.py` 计算）：

- `--matrix quick`，`--seeds 1-100`：**100 个程序 × 33 格 = 3300 格**（每格 = 一个前缀 × 一个后端；前缀为 `default, none, inline, fold, cse, dce, simplify, opt, macro+opt`，后端为 `nvm, fvm, jit, prl`）。
- 结果：**OK 3182，REFUSED 12，REFUSED_UNLOCATED 40，RUN_ERROR 66；有坏格的程序 6 个**。
- **"第一处分歧前缀 = 出错阶段"的表**：`w6-2-prefix-matrix.csv`，逐 seed 一行（`first_diverging_prefix` 与那一格的原始 outcome）。**注意这 6 个程序的坏格目前在 `default`/`none` 档就有（生成器或前端的差异），不是某个优化阶段的错**——判到阶段要先排除"不带任何遍就坏"的程序。
- `--matrix full` 每程序 101 格（3 个 seed 试跑 303 格全 OK），**未跑 100 个**：`full` 一档约 1 万格，超过 24:00 前的时间窗，记为缺项（原因是时间，不是失败）。

**故障注入**（`w6-2-faults.csv`）：

| 类 | 形状 | 由哪一层发现 | 读数 |
|---|---|---|---|
| 1 非法图 | 13 个形状（`commit_order`、`commit_effect`、`commit_cycle`、`commit_exit_region`、`commit_ancestor_region`、`commit_sibling_arm`、`commit_loop_body_read`、`commit_port_type`、`commit_made_graph_order`、`commit_made_graph_port_type`、`commit_value_retype_twice`、`commit_dangling_input`、`commit_inline_region_root_unordered`） | **提交校验** | `test/plans/feat/opt/commit_refusal.plan.toml` 尖端 **`total 16, pass 16, fail 0`**（含 3 条不注入的对照） |
| 2 图合法而语义变 | `a<b` 改成 `a>b`；`a*2` 改成 `a+3` | **提交校验拦不住；只有前缀差分能发现** | `internal/reports/cc-eval-prelim/2026-11-28/C-semantic-faults2.cml` 在尖端跑：输出 `true / 10 / false / 8`，**exit 0、无诊断**（比较被翻转、常量被错折，两条都静默） |
| 2 图合法而语义变 | 其余三种（漏顺序边等） | — | **缺项：未在尖端构造。** 原因：`DESIGN.md` 第 530 行已把"漏一条效应顺序边"从第一类划到第二类，构造它要改写的库本身支持顺序边注入，本枝没有这个工具 |

## W6-3 与 W9 · 库的规模表（同一张表的续表，一行一个库）

口径逐列声明（与 `tab:libraries` 的 L1 同）：**代码量 = `wc -l` 物理行**（含空行与注释，`git ls-files` 的文件集）；**规则条数 = `^export rule` 行数**；`^export func` 另记一列，因为 `int8.cml` 是 1 规则/0 函数，合成一列就看不见它。

| 库 | 文件 | 代码量（`wc -l`） | 规则 | `export func` |
|---|---|---|---|---|
| 求导 · `rulesets/jvp.cml` | 1 | 2292 | 113 | 16 |
| 求导 · `rulesets/transpose.cml` | 1 | 1867 | 71 | 1 |
| 量化 · `rulesets/int8.cml` | 1 | 71 | 1 | 0 |
| ONNX 导出 · `src/stdlib/onnx/**` | 21 | 15044 | 0 | 0 |
| 等价饱和代数优化器 · `src/stdlib/rewrite/**` | 10 | 6758 | 0 | 0 |
| 批处理 · `rulesets/vmap.cml` | 1 | 664 | 27 | 28 |
| Lang 优化遍 · `opt.cml`（对照行） | 1 | 598 | 0 | 7 |
| 其 C++ 版 · `std/std/cxx/opt/**`（对照行） | 27 | 8816 | 0 | 0 |
| **共用机制（W6 一行）** | **160** | **76,383** | — | — |

共用机制 = `src/kernel/runtime` 49 文件 32,570 行 + `src/kernel/core` 98 文件 37,634 行 + `src/kernel/execute` 13 文件 6,179 行（`.cpp`/`.h`，`git ls-files` 的集合）。原生算子实现 `src/kernel/core/operator_*.cpp` 4 文件 1,920 行，已含在 `core` 里，不重复计。

**W9 的两列是缺项，写在这里不编**：`用到哪些通用算子` 与 `契约如何检验` 两列本页没有数——前者要解析每个库的规则体里出现的算子名（本枝没有这个工具），后者要逐库指出跑哪条计划、判定什么（`feat/modules/rules`、`feat/modules/rules_quant.plan.toml`、`feat/opt`、`onnx` 各计划都跑得通，但"每个库的契约在哪条计划上判、判的是哪一句"没有逐条对过）。**下一份读数补这两列**，本页只交已量到的四列。

## 附：文件

- `w6-lang-vs-cxx.csv` — 4433 行逐程序：`program,lang_exit,cxx_exit,bytes_equal,lang_nodes,cxx_nodes,lang_code_lines,cxx_code_lines,note`
- `w6-1-corpus-splits.csv` — 上一张表的桶
- `w6-1-divergent.csv` — 27 个不同者（`attribution` 全部 `not attributed`）
- `w6-2-prefix-matrix.csv` — 100 seed 的格与首歧前缀
- `w6-2-prefix-summary.csv` — 3300 格的 outcome 计数
- `w6-2-faults.csv` — 两类注入 × 层 × 是否发现 × 发现处
- `w6-shared-mechanism.csv` — W6-3/W9 那张表的机读版
## 27 个"逐字节不同"的归因（追加）

**方法**：每个程序每侧各跑**两遍**（Lang 侧 `opt::fold opt::cse opt::dce opt::inline std::nvm`，C++ 侧 `std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline std::nvm`，工作目录为仓库根），**同一侧的两遍逐字节相比**。某一侧两遍不同 ⇒ 输出里混进了时序/计数，归为 `temporal-output`（不同不构成"两遍实现不同"的证据）。

> **方法更正（2026-11-30，归因时发现）**：上面这条对比口径在**含 `grad` / `#vjp` 的程序上漏了一步**——这类程序的导数图要靠 `std::macro`（宏展开）才生成，两侧都必须带它。`lane-stdlib-reds` 对 `w6-1-divergent.csv` 里 16 条 "not attributed" 逐条归因时，`modules/autodiff/vjp_cross_module.cml` 在不加 `std::macro` 时 Lang ↔ C++ 差 `da=8.0 db=4.0` vs `20.0/10.0`，**加上 `std::macro` 后两侧都是 `20.0/10.0`（一致）** ⇒ 那一条是口径造成的**假分歧**，不是实现差异。凡是带宏变换的程序（`grad`、`#vjp`），两侧前缀应为 `std::macro opt::fold opt::cse opt::dce opt::inline std::nvm`（C++ 侧把 `opt::*` 换成 `std::cxx::*`）；这批程序需要按更正后的口径重跑。

| 归因 | 个数 |
|---|---|
| `temporal-output`（输出自带时序/计数，自比即变） | **11** |
| `not attributed`（两侧各自自比稳定，输出确实不同，但未归因） | **16** |
| 合计 | 27 |

`temporal-output` 的 11 个：`linear/jit/perf_fib_smoke`、`linear/nvm/{acc,fib1,fib2}`、`modules/std/time/basic`、`para/core/{block_sort_merge,bootstrap_medians,file_chunk_hash,unordered_foreach_timing}`、`perf/fib_recursive`、`smoke/core/fib10_pipeline`。其中 `fib2` 与 `fib10_pipeline` 的自比差异不落在固定行号上（两遍输出的差异行位置会动），已按"自比不一致"记，未写成某一行。

`not attributed` 的 16 个，**每条都写明已排除什么、首处不同的原文**（见 `w6-1-divergent.csv` 的 `evidence` 列）。已排除：两侧各自两遍输出一致（不是时序混入）。未排除、也**没有查**的是"差的是哪一个优化阶段的哪一步、最小复现是什么"——这一列现在是缺口。三个最像"非语义差异"的：`modules/graph_function/outline.cml` 只差打印出来的图 id（2633 / 82）、`opt/e9/rc07_seed140.cml` 与 `rc29_seed311.cml` 只差末尾有没有一个空行。**但"像"不是读数，未改判。**
