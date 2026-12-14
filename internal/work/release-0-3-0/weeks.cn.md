> 本页并入旧页 `week1.cn.md`、`handoff-coordinator.cn.md`、`week2.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/week1.cn.md`（179 行，其中正文 178 行） + `work/release-0-3-0/handoff-coordinator.cn.md`（90 行，其中正文 89 行） + `work/release-0-3-0/week2.cn.md`（53 行，其中正文 52 行） = 322 行；本页 337 行 = 各旧页正文照搬 319 行 + 结构 18 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 0.3.0 的周进度与清空前的交接

## 第 1 周（12-07 至 12-13）进度表 —— 旧页 `work/release-0-3-0/week1.cn.md`（179 行，下文原文照搬）
第 1 周的一行一项进度表：每个合批之后更新状态、交回 sha 与验收读数三列。


一行一项。每个合批之后更新“状态”“交回 sha”“验收读数”三列；到 12-13 按排期页的“周末判据”对表验收。

状态取值：未开 / 在做 / 交回待合 / 已落尖 / 顺延 / 不适用。

## 稳定

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| develop 前进（崩溃族清零） | seat-merge-2 | 在做 | — | 147：`new red` 51，崩溃 10 条；revert 落尖后点名 10→8 待出。12-07 复核：`origin/develop` = `8b58decd5f`，落后 `origin/integration` 5 笔 |
| 令牌池切重写版 | seat-merge-1 | 在做 | — | 尖已含重写版，install 与 `show` 首两行待报 |
| 过时卡清账（常驻） | lane-misc | 在做 | — | AST 重录 `0 stale`（`dc9eee2ba4` 已落尖）；小残留三项待开 |
| `Data::equals` 四类恒真（数组/元组/函数/null） | 待派（区①） | 在做 | `f4b86bbeb8` | 按“编译期值是否同一个值”改对：类型相同才可能相等、标量按位、数组/元组逐个、函数同一图同版本且实参与捕获逐个、null 只等于 null；哈希必须一致；改前改后差异逐条列出。12-07 复核：枝 `lane/release-0-3-0-value-equality`（领先 2、落后 139）未合 |

## 12-08 回填：按尖逐条核过（`8c17e4878d`）

**口径**：这四节原先把"车道状态"当读数；本节把**树的状态**当读数——**树里有就是已落尖，只有一半就是部分，树里没有就是未落**，每条给 `文件:行` 或探针读数。**两者不一致时以本节为准**；已知三处旧表写错（`each` 遍历字符串与映射、环境变量台账、`#nondeterministic` 登表都写着未开/在做，树里已有）。

### 已落尖（14 项）

| 项 | 读数 |
|---|---|
| `Data::equals` 四类恒真 | `src/kernel/include/camel/core/data/base.h:40` `virtual bool equals(const data_ptr_t &other) const = 0;`，覆盖 `data/array.cpp:222`、`data/struct.cpp:113` |
| `try` 语法 | `src/parse/include/camel/parse/syntax/token_kinds.def:58` `CAMEL_KEYWORD(KwTry, "try", Control)`；`node_kinds.def:104` `CAMEL_NODE(TryExpr, Expr)` |
| 故障是值（四后端） | `test/plans/feat/consistency/attempt.plan.toml:18` `backends = ["nvm", "fvm", "jit", "prl"]`；:7 "a fault … becomes, at the `attempt`, an error value" |
| `atomic` 位置检查 | `src/kernel/runtime/resources.cpp:2981` `optional<CommitViolation> atomicPlacementViolation(`；`test/tools/atomic-cml-roundtrip.mjs` 检查打印出的位置（**不在 `scripts/`**，旧卡的搜索提示写错了地方） |
| 循环状态的类型与标注 / 整数细则 / 轴不收负数 | 三条都是"小项 b 批"（`229a2c6946`）；**没有单独的 `check-loop*` 脚本**（`ls-tree` 0 命中），判据只能靠用例 |
| `each` 遍历字符串与映射 | `src/compile/src/gir/builder_control.cpp:2567` `Type *Builder::iterableElements(`，:2570 "A string and a map give theirs through the `__iter__`"；`test/cases/.../each_over_string.cml:1` |
| `#impl` 重叠 | `src/compile/src/gir/builder_modules.cpp:805` `if (separation == ConditionSeparation::Overlapping)` → `WhenDeclarationOverlap` + `BuildAbort` |
| 删 `#reads`（残注释已清） | `tags.h:167/211/332`、`params.h:170`、`registration.h:100`、`parser.cpp:833`、`fmt.cpp:467/472`、`config.cpp:926` **都只剩说明性注释**；`readBy` 标识符 0 命中；`builder_tags.cpp` 0 命中 |
| `Rule[]` 形参 | `src/stdlib/opt.cml:747` `with <growth_budget: int = 4096, …, rules: Rule[] = []>`（**在 `opt.cml`，不在 `prelude.cml`**） |
| 环境变量台账 | `test/tools/check-env-switches.mjs:22` "A `CAMEL_*` site is allowed only by a line of `LEDGER`" ⇒ **台账已在**（旧表"未开"是错的） |
| 秩零规则收进一处 | `type/composite/array.h:270` `inline bool isRankZeroEdge(Type *target, Type *source)`；`rtdata/array.cpp:121` `Array::createRankZero` |
| 资源纳入类型（区③） | `type/composite/struct.h:148` "The declaration is written `#resource` … a value of the type is a handle"；`func.h:64` `setResources(const sem::ResourceSignature &)` |
| SSA 尾巴（结构在，目标集已定） | `src/compile/src/gir/builder_ssa.cpp` 与 `ssa_env.h` 都在；**目标集不是"四块"（旧说法），是 `scripts/home-ownership.json` 的 `knownOutside` 里 `migration` 为 "moves into the home with the SSA tail" 的 6 行（卡 `C-1210-988` 原文）：六行逐行退休、每批 `guard-count-changed` 只减不增；"home 外 0 处"降为历史口径、不进批** |
| 只留 `#kernel`（决策者 `D-1207-320` 撤回原条目） | **源码侧已完成、无需改动**：`@kernel` 全仓 7 处、**`src/` 与 `scripts/` 各 0**；两处测试是**负例**（`test/cases/compile/tags/err_old_annotation.cml:2` 配 `old_annotation_form`，`expect_exit=1` + `SemanticDiag::InvalidAnnotation` 定到 2:1）；机制也已不在（`attr_decorator.*` 文件已删、`attr_decorator` 在 `src` 0 处、`NodeTagSpec` 只剩 `kind/combine/merge`、`declareGrant` 只剩 `node_attrs.h:39` 的说明），`#kernel` 仍由 `tags.cpp:131` 的 `impl.params = {{"kernel","string"}}` 登记生效。**`#op` 与它无关、照旧**（`prelude.cml` 236 处 `#op` 一行不动） |

### 部分（7 项）

| 项 | 已落的一半 | 未落的一半 |
|---|---|---|
| `constas` 与 `has_aux` | 普通参数的 `constas`：`prelude.cml:1042` `with <constas at: int>`、`token_kinds.def:36` `KwConstas`、错误文本 `gct/builder.cpp:1721` | **类型函数收编译期值参数**：`typevalue.h:15` 只在注释里提到 `GradShape<F, const has_aux>`，实现未落 |
| `#nondeterministic` | 登表：`src/kernel/core/tags.cpp:82` `add("nondeterministic", sem::kNonDeterministic, on);` | **无确定版即诊断**：调用点缺确定版时今天不报（`task-167` 在做） |
| 时钟到达 | `now()`：`src/stdlib/time.cml:18` `export func now() => float uses var clock`（资源表 `resources.plan.toml:324` `'time:now': 'write ambient clock; external'`） | **`until` 原语与运行时定时表**未做：`until` 今天只是 `src/stdlib/rules.cml:572` 的重写定点**函数** `export func until::<F>(f: F) => Run<F>!`，不是等待原语；`src` 里 `timer` 只有 `profile/allocation.h:8` 一句注释，`src/kernel` 只有性能剖析的 `phase_timer.h`。**目标语言已写全在 `docs/language/04_execution_model.md:238-245`**（`until(t)` 不早于 t、等待由运行时持有不占执行单元、`sleep`/`ticks`/`with_timeout`、未用等待给警告、虚拟时钟），代码一件没有 —— 这件事是**实现一份已定稿的规格**，不是发明语义 |
| 流的核心 S1 | `nvm/nodevm.cpp:492` `run(NodeWalk &walk)`、`:890` `WalkAnswer::Yielded` | **FramePool 与 GC 骨架未验**：`stream_runtime.h:44` 自己写着 "no front end builds a producer … no scheduler reads it"；**没有 GC 痕迹钩子** ⇒ 结构在、行为未跑到 |
| `.cmc` 读回 | `src/compile/src/cache/unit_cache.cpp:203` `UnitCacheReading readUnitCache(`、`:200` `__cmc__/<stem>.cmc` | **只到骨架**；两处链接层上行依赖（`execPlanOf`、`graphCaller`）未做 |
| 库拆分 S1 | 只到 profile 头 | `CMakeLists.txt:109` **仍是单个 `add_library(libcamel SHARED …)`**；`builtin` 仍在 `std/builtin/*`；`fault_isolation.h` 仍在 `std/exec/include`；`src/tools/profiler` 只剩 2 个文件 |
| 图视图读者迁移 | 只有"边种类"那一批（守护脚本 `scripts/check-edge-kind-layer.mjs`，基线 147，**本次未重数**） | `git grep 'view_reader\|ViewReaders' -- src` **0 命中** ⇒ 内核区的读者迁移**没有开始**（旧表"在做"无树证据） |

### 未落（8 项）

| 项 | 今天的原文 |
|---|---|
| `reduce` → `pairwise_fold` 等改名 | `prelude.cml:1417` `export func reduce::<T>(xs: T[], op: (a: T, b: T) => T, unit: T) => T when is_array::<T[]>()` |
| `#leaf` 通用标签模式 | `src/parse/src/syntax/parser_expr.cpp:1400` 只是语法注释里的一个词：`/// typeCasePattern : 'struct' \| 'tuple' \| 'func' \| '#' 'leaf' \| '_' \| typeExpr` |

| 核心算子 URI 改 `std:op/` | `prelude.cml:84` `#op(':op/add_f')` ——**仍是 `:op/`**；全核心面 **2027 行 / 322 文件**（`:op/` 之外还有 `:io/`123、`:struct/`67、`:tangent/`33…） |
| 编译期值的封闭集合 | 只有 `typevalue.h:31` `enum class Kind : uint8_t { Int, Bool, Param };`，**没有"哪些算编译期值"的封闭集合**（`task-165` 在做） |
| `fastvm_stats` 写失败 | `fastvm_stats.cpp:228` `std::ofstream file(…, std::ios::app);` :229 `file << out;`，**无 `is_open()`/`fail()`** |
| 计时改库函数 | `time.cml:56` `#op('time:timed')`（仍是算子）；`perf.cml:14` "reads no clock" |
| 被动的调试观察 | `grep passive` 只有 `tiles/src/compiler.cpp:1894`（无关）；无任何计划件 |
| 值表示 V0 / V1 | `src` 下 `ValueRepr\|value_repr\|TaggedValue` 只命中 `TaggedValueNotOpened` 诊断 ⇒ **V0/V1 只在本页 96–97 行与 `libcamel-split-design.cn.md:283` 的计划文字里，代码里没有任何 V0/V1 产物** |

### 三条大线（12-07 表里其余各行，按树复核）

| 项 | 树的状态 |
|---|---|
| 规则引擎地基 | **未开**：`rewrite/rule_index.h:24` 只按"规则左式 head + 操作数个数"建键；`worklist` 只是图遍历；**没有 `matches` 匹配器**（`task-168` 今晚已派 `lane-rules-engine`） |
| 流的核心 S0（删线性检查与 tee） | **已落尖**：`0cf0730995`（12-07，57 files `+914/−2520`，`is-ancestor` exit 0）；`builder_linearity.cpp`、`StreamViolation`/`settleStreamLinearity`/`reportStreamLinearity`、三条诊断、`tee` 全为 0；`streamReadOnce` 在 `captures.cpp:35`。**仅剩一处文字**与新说法矛盾：`src/stdlib/stream.cml:13-16` 第一条 bullet 仍写 "second use is a compile-time error"（在改）；`type/composite/stream.h:20` 的类注释重写归 S2（规格 `:292`） |
| 重构瘦身 | 12-07 记"删无用定义那一笔已落尖"，**本次未重核**（探针未覆盖） |
| `C-1206-518` / `C-1206-520` | **本次未核**（探针未覆盖；`520` 的秩零半见"秩零规则收进一处"） |

**与发单清单不一致的三处**（以树为准，已在上表各归其位）：① **流 S0 已落尖**（`0cf0730995`，12-07）——本页原先按旧尖把它记成"不算已落尖"，那是过期读数；现只剩 `src/stdlib/stream.cml:13-16` 一条 bullet 与新说法自相矛盾（在改），`stream.h` 类注释归 S2；② **值表示 V0 在代码里没有产物**，只有计划文字，不能记"已落尖"；③ **SSA 尾巴只核到"文件在"**，四块尾巴的行为读数仍缺。


## 周末判据（12-13）

- 小项全部落地：上表“小项成批”一栏没有“未开/在做”。
- `try` 与故障是值全后端。
- develop 每天前进一次。

## S2 的前提（第 2 周开头开 S2 之前，这四条必须在 12-13 前合并）

S2（流的核心最大一步、横跨区①②③④）的前提是下面四件在第 1 周末前合并：

- `try` 两枝（`try` 语法与 `try` 的语义两半）；
- 故障是值（`lane-witness`，枝 `lane/release-0-3-0-fault-as-value`，已交回 `9a62a9f4b8`）；
- 资源纳入类型（`lane-oper-shape-guard`，区③）；
- 图视图迁移前半（`lane-ssa-residue`，内核区）。

S2 的区①部分（`Local` 端口组、`localPort`、良构三条、编码与哈希）先单独合一小枝；`core-edges`/`core-node-kinds`/校验合一接在它后面（D11）。

## 值表示与 libcamel 拆分（`D-1207-17` 的三行）

- 值表示 V0：本周开，不阻塞任何其它车道。
- 值表示 V1：第 1 周末交回。
- libcamel 拆分 S1：第 1 周末交回。

另：S4 融合用图内核原语 `graph::fuse` 加 Camel 驱动，不先写 C++ 遍；“序列函数两个重载”车道**必须排在 S4 之后**，S4 的链式读数超 10% 它就不能合；穿过流求导在 S4 里做（求导前先融合），不是 0.4.0。

## 本周预估计不完（周初已向决策者报过）

规则引擎地基多半只到“索引 + 收齐匹配 + `matches` + 选参”；`.cmc` 读回只到骨架；图视图迁移只能完成内核区半；计时改库函数顺延到第 2 周初；`循环状态类型`/`整数细则`/`广播编译期错误`/`轴不收负数` 四项大概率顺延。

## 每日审查

- 12-07：`internal/plans/2026-12-07-daily-review.cn.md`（代码 R1–R9、工具 T1–T7）；R1（同步链在内联代码周围放错）与 R2（带写的推导式变成无序）是语义回归，排在本周小项前。

## `has_aux` 三行（决策者 D-1207-15 定，三块都在 0.3.0 做）

- 原则 5.6 已定“类型函数的尖括号里只有类型与编译期的值”，因此②③是落实已定设计、不是扩张；③不新造“类型层按值分支”——类型函数今天已能写多条带 `when` 的声明（`types.cml:225 Gradient<F>` 即 `when is_integer::<T>()`），按值分支即 `when has_aux = GradientAndAux<F>` 与 `when !has_aux = Gradient<F>`，重叠按 `when` 的统一规则判。
- 只剩两件：①普通参数的 `constas` 默认值（小卡，已派前端车道原地换活）；②类型函数收编译期值参数（名字在类型体与 `when` 里可见，按（函数，类型实参，值实参）缓存，值按实例键的相等比；中卡，接在①后，同一条车道）。
- 两件合并后，才把 `grad`/`with_grad` 合成一个声明；在那之前 `signatures/autodiff.cml` 一行不动。
- 卡 ① 交接（树 `front-end-small-b @ 9556c43ecd`，枝 `lane/release-0-3-0-frontend-small-b`，树干净未提交）：①`src/parse/src/syntax/parser.cpp:1497-1500` 去掉 `angled &&`（普通参数列表 `angled == false`），并改 `:1437` 语法注释与 `:1442`“written first”一句；②`src/compile/src/gct/builder_type.cpp:638` 已为每个参数压了 `defaults.norm` 空槽，`:639-665` 的普通参数 `constas` 分支照 `with` 侧 `:594-610`/`:616-617` 补“求默认表达式填进 `defaults.norm.back()` + `:627-630` 的次序检查”；③`src/compile/src/gir/builder_generics.cpp:1162`/`:1747` 的 `ConstasArgumentMissing` 要让“声明里有默认值”豁免，并确认普通参数的默认值填充路径是否覆盖 `constas` 形参（下一轮先读这段 60 行）；④`builder_type.cpp` 的默认值登记牵连 `defaults.norm` 索引语义（`:637` 注释），必须整段读完再改。
## 并行底座读数（`D-1207-42` 的规格基线，12-07）

现尖 `4ac4b9fe4f` 上同一构建、同一窗口，每档 1 热 + 2 轮取 min、三数同源（工作机非净场，`[load]` 2–30%，绝对值标注“不可比”，比值照报；两轮比值差 ≤ 2%）：

| 程序 | `fvm` | `prl -t1` | `prl -t16` | `T_1/T_S` | `T_S/T_P` |
|---|---|---|---|---|---|
| `merge_sort`（叶子为 `array::sort`） | 1,919 | 9,555 | 8,405 | 4.98 | 0.23 |
| `fib(30)` | 146 | 1,074 | 1,305 | 7.33 | 0.11 |
| `map_heavy` | 254 | 2,088 | 1,636 | 8.21 | 0.16 |

- 回归前同一套量具（不同窗口，不混算）：`T_1/T_S` = 1.03 / 1.02 / 1.03。
- 取不到的：每任务成本、锁等待——需 profile 构建，留空不编数。
- 观察：任务今天已建起（`fib`/`merge_sort`/`range_count` 各 3/5/12 个），速度不变；`-t16` 时 CPU 膨胀而墙钟不降，收益被单节点成本吃掉。
- 判据（规格验收用）：`prl -t1` 对 `fvm` 不超过 1.1 倍；`fib(30)`、`map_heavy` 在 `-t16` 上有可报的加速。
- **A/B 验证（同构建 `4ac4b9fe4f`、同窗口、1 热 + 2 轮取 min）**：`fib(30)`/`map_heavy` 今天走**任务图**（各 3 个任务）⇒ `prl -t1` 1,087 / 2,160 ms（**7.17× / 8.30× fvm**）、`-t16` 0.82× / 1.26×；开关拿不到旧路：`linear=true` 反而更慢（1,283 / 2,497 ms、0 任务，判词 `bytecode hand-off is off: … asks for the node-by-node evaluator`）、`bytecode=false` 不动任务图（仍 3 任务）。
- **决定性对照**：今天仍判 `is serial: runs as bytecode` 的程序 —— `mc_pi` fvm 156 ｜ `prl -t1` 159（**1.02×**）｜ `-t16` 70（**2.23×**）；`asian_mc` fvm 448 ｜ 437（**0.97×**）｜ 111（**4.05×**）。⇒ **判据在“字节码交接”这条路上已经满足**，卡的是“走哪条路”：今天三条走法（①字节码交接 ②任务图 ③逐节点解释），`fib`/`map_heavy` 被从 ① 换到了 ②（11-28 那窗口 `fib` 判词仍是 `is serial: runs as bytecode`）。
- 规格要用的追问：`fib`/`map_heavy` 为什么不再被判为字节码交接（判据/阈值/建图变化），查出后并入本栏。

## 并行底座：一条执行路径的排法（`D-1207-46`，规格 `prl-single-path-spec.cn.md`）

- **裁定（规格第 6.3 节，十一条照推荐）**：一份字节码；分叉指令只进 `prl` 镜像；自写工作窃取池替 Taskflow；分叉几段出故障都执行到底；不回退 `8095650245`；速度目标 `T_1/T_S ≤ 1.10`，`-t16` 上 `fib ≥ 6`、`map_heavy ≥ 8`、`merge_sort ≥ 2`。
- **排法**：P0（量具）**现在可开**；P1（分叉点进执行计划，`exec_plan.cpp`，接在 `C-1202-95` → V3 之后）、P2（工作窃取池，只加新文件）第 2 周；P3 起第 3 周、全在区②，与值表示统一的 V5/V7 排先后。
- **车道约束**：**P3 之前不动 `prl` 的执行路径**——本文件所记三条走法（①字节码交接 ②任务图 ③逐节点）今天就是规格第 0 节的现状，任何车道都不许先改它。

| 步 | 做什么 | 窗口 | 区 / 文件组 | 状态 |
|---|---|---|---|---|
| P0 | 量具：合并 `prl_bench.py`、`run.sh`、`prl-timing.ps1`、`prl-window.ps1` 的重复部分，出 `T_S`/`T_1`/`T_P` 与三个比；用它在同一构建上重读五个程序作规格基线 | 现在 | ⑩（`benchmarks/parallel/`） | 在做（读数线） |
| P1 | 分叉点进执行计划 | 第 2 周后半 | ②（`std/exec`） | 未开 |
| P2 | 工作窃取池（只加新文件） | 第 2 周 | ②（`std/exec`） | 未开 |
| P3 | 一份镜像、分叉指令、单线程走字节码 | 第 2 周末—第 3 周初 | ②（`std/fvm`，少量 `std/prl`） | 未开 |
| P4 | 分叉在多线程上被拿走 | 第 3 周 | ②（`std/prl`，少量 `std/fvm`） | 未开 |
| P5 | 重复的惰性二分 | 第 3 周 | ②（`std/prl` + `std/fvm`） | 未开 |
| P6 | 删（逐节点那条路退役） | 第 3 周 | ②、另碰 ⑧⑨⑩ | 未开 |
| P7 | `std::prl` 上的 JIT | 第 3 周 | ②（`std/fvm/jit`） | 未开 |
| P8 | 驻留执行（流的先跑与共享） | 第 3 周 | ②（`std/prl` + `std/exec/stream_runtime`） | 未开 |

- P0 的验收：脚本在构建机跑通；基线表进本页或上面“并行底座读数”一节。上面那张读数表就是 P0 之前的量法（同一窗口三数同源），P0 的表要能与它逐项对得上，对不上要说明量具差在哪。

## 规则引擎地基：第 2 周一笔（`D-1207-47`）

- **现状（合并不挡，先合）**：`with <… rules: Rule[] = []>` 的默认值在 `pass_spec_reader.cpp:590-598` 被读成“要调用的那个函数”（`param.defaultValue = qualified + "()"`），`pass.cpp:876` 的 `bindRuleSetValues` 再用 `libraryFunction`/`graphCaller` 调它一次、扎根、`args.setRuleSet(...)`；`no_rules()`（`rules.cml:402-411`）就是这条路上被调的那一步。
- **要做的一笔（第 2 周，规则引擎地基车道）**：`Rule[]` 的默认值是**声明里的编译期常量**，与其余 `with` 形参的默认值同一性质 ⇒ **`pass_spec_reader` 直接读那个常量**，**删掉 `qualified + "()"` 这条取值路与 `no_rules()`**，`bindRuleSetValues` 只处理**调用处显式给的**规则集。
- **不是**“内核另造空数组”：去掉的是一条只有 `Rule[]` 形参走的特殊路；用户在 `opt.cml` 里照旧写 `rules: Rule[] = []`（`D-1207-19`）。
- 验收：`[]` 与省略默认值两条读数不变（逐字相同）、`[negate]`/`optimizer_rules()` 作默认值仍拒且消息不变、`[int_distribute]` 标准集与额外规则都生效；`camel_optimize` 那一批全绿。

## 12-08 晚间：闸开后这五天的排法

**闸的条件**：未合枝 ≤ 20 才能开新车道的项；12-08 22:00 前判掉两条老枝（`core-operator-uri-kernel` 存档 `wip/` 标签、`tool-reviews` 存档 `wip/` 标签）后为 **20**，闸开。

| 何时 | 派什么（按决策者的次序） | 判据到手的样子 |
|---|---|---|
| **12-09 上午** | ① `reduce`→`pairwise_fold` 等改名（`prelude.cml:1417`，先列清单） | 旧名在 `src/`/`test/` 只剩 0 或 `moved-entries.json` 一条；点名用例 `[SUMMARY]` 逐条同 |
| **12-09 全天** | ② `#leaf` 从形状词退成标签（**一笔做全**：文法 + `TCASE` 扩 API + 匹配 + `tree.cml` 三臂 + 88 处迁移 + golden） | `case #leaf` 只接住真贴标签的类型；未声明标签名有带位置诊断；88 处逐条列 |
| **12-09 并行** | ③ `std:op/`（A 从 `execution-order-524`、B 从 `wip/core-operator-uri-kernel`，B 里守护器与加前缀**同一笔**） | 2027 行/322 文件面逐条；守护器在**旧形态**上仍读 380（不许归 0） |
| **12-09 并行** | ④ 编译期值封闭集合（`design-principles-log.cn.md:928` 的裁定） | 集合一处定义 + 正反两例 + 类型位折不出的 string/浮点**单列缺口** |
| **12-09 顺手** | ⑤ `fastvm_stats.cpp:228` 写失败不静默（misc，十几行） | 不可写路径：退出码不变 + stderr 多一行；正常路径无那一行 |
| **12-10** | ⑥ `#nondeterministic` 无确定版即诊断；⑦ `has_aux` ②（接 `#leaf` 之后） | 被拒消息点名算子与标签；类型函数值实参两个不同值 ⇒ 两个不同类型 |
| **12-10 起滚动** | ⑧ 规则引擎地基（工作表 → 两段式轮 → `matches`/`at:` → 选参） | 每步一条读数；`feat/opt` 全组比改前 |
| **12-11 起** | ⑨ 计时改库函数（六层联动，先测"纯函数能不能传给 `uses var clock`"） | 两条理由：单位 ns→秒、`steady_clock`→`system_clock`（可能被校时倒退） |
| **12-11 ~ 12-12** | 合并两批 + 按晋级出账把新红归到车道，车道向前修 | 新红 0 或每条都有卡 |
| **12-12 晚** | 对“周末判据”逐条核；没到的写进第 2 周开头 | 表里没有"未开"，或未开的每条都有理由与接手人 |
| **12-13** | 周末验收（本页顶部"周末判据"）+ `S2` 四条前提点名 | `try`（两枝）、故障是值、资源纳入类型、图视图迁移前半 |

**排法依据三条**：① 决策者 12-08 的次序（改名 → `#leaf` → 只留 `#kernel` → `std:op/` → 封闭集合 → `fastvm_stats` → 两个部分项），其中"只留 `#kernel`"**当天核出是读错条目、源码侧已完成**（`@kernel` 在 `src/` 0 处，两处测试是负例）⇒ **该项不再占车道**；② 一条车道一次只做一件，`#leaf` 与 `has_aux`② 同车道串行；③ 大件（`#leaf`、`std:op/`、地基）**不排进同一个上午**，避免 12-07 那种"三条大车同时到合并位"的堵点。

## 协调者交接（清空前写） —— 旧页 `work/release-0-3-0/handoff-coordinator.cn.md`（90 行，下文原文照搬）
清空前写下的协调者交接：写这一页的时刻、四个 sha、porcelain 0，是那一段的时间线。


写这一页的时刻：`origin/integration = 3a7c8cd67d`、`origin/develop = bd932b849f`、主检出 `D:\Projects\Camel` 停在 `develop` 上、`porcelain` 0。`develop` 今天从落后 40+ 笔追到只差 2 笔。

**落笔后的补充（同一页不回改，只追加）**

- 尖已从 `3a7c8cd67d` 走到 **`5d060f2038`**：`b83775af2a` 是本页第一次推送（交接页 + `fsh-dev` 的 `standing-rulings.cn.md`）；`5d060f2038` 是其后一次文档合并（槽位与固定宽度写进 `agents/dispatch.md:82-83`，池子的 `internal/tools/token-pool/SPEC.cn.md` 删除）。
- **`task-783`（拆令牌池）已 `complete`**：`lane/release-0-3-0-build-slots @ da9313643d`，1 笔、`31 files, +879/−4650`（净 **−3771**）、`porcelain` 空、A/B/C 三段 `git grep` 全空；**排下一批最前位**，**合后立刻在构建机上 `camel-run.sh install`** 并贴输出原文。
- `task-772`（图视图读数）已 `complete`，`graph-view-readers @ 4162c0c28a` 在批里第 2 位。
- 本页所引的枝尖是落笔时的读数；**排批前一律重新 `rev-list` 一遍**，别按本页的 sha 直接合。

## 一、下一步的第一件事（决策者点名）

**`scripts/merge-batch.mjs` 有 16 处起子进程没带 `windowsHide`，`test/tools` 下十几个也是** —— 负责人会看到终端窗口不停闪出来。新会话第一件工具活：

1. 收成一个共用的起进程函数（`spawnSync`/`spawn` 都走它，默认 `windowsHide: true`），不要十六处各写一遍；
2. 已确认的一处具体来源：`scripts/merge-batch.mjs:162` 的 `DEFAULT_BUILD` 起 `pwsh -NoProfile -File internal/tools/camel-remote.ps1` **没有 `-WindowStyle Hidden`** ⇒ 每批闪一个窗；这条已批 1 号位加参数、单独一笔（元层“一行级”例外，已当轮报决策者）；
3. 判据：`grep -c "windowsHide" scripts/merge-batch.mjs` 等于该文件起进程的处数，`test/tools` 同样；并且真跑一次批与一次 `-Plan`，**桌面上不出现新窗口**（做不到就用录制/观察证明，别只改代码就报绿）。

**纪律（今天下午定的，已成文）**：读用文件工具；构建/测试/网络只经 `internal/tools/camel-remote.ps1`（它对子进程用 `-WindowStyle Hidden`）；一个车道同时只留**一条**长驻运行；git 的活（删文件、提交、换底）攒成**一条**命令、跑前发协调者过目；进度用 read/grep 读 `job.json`/`worker.log`，**不用 `Start-Sleep` 轮询**。负责人就在这台工作站上工作，这不是礼貌问题。

## 二、两个合并位

**1 号位（成批合并）**：已推 ast 整表重录合并笔（`ast_hashes.txt` 19 增 19 删，`merged 1 / skipped 0 / pushed yes`），接着合 `guard-home-table`（丢掉 `guards.mjs` 里 `check-node-kind-switch` 那行、`grep=0`）。下一批候选顺序：

1. `lane/graph-view-readers @ 4162c0c28a`（4 笔，8 文件 `+488/−302`；kernel switch 18/94 → **15/63**、`comparable 54/278/31`、`new-outside 31`、`home=true 0`、`baseline.regressions 0`；家表登记后 `src/kernel/include/camel/runtime/**` 全树成为 enum 家 —— 已认）
2. `lane/release-0-3-0-ruleset-pass-param @ e57fcb8c71`（1 笔，2 文件 51+）
3. `lane/release-0-3-0-notes-and-comment @ 4bac153e20`（1 笔，1 文件 5+/3−）
4. `lane/release-0-3-0-comprehension-ordered-loop @ c8499b4ac1`（2 笔，16 文件 `+404/−334`）—— **等它那轮 fvm 验证**：编译过且两条用例 PASS 才放
5. `lane/fixed-array-append-shape @ dbc89b3c57`（已换底，1 笔）
6. `lane/release-0-3-0-axis-position @ 29cb85341f`（1 笔）

**本批明确不带**：`…-no-fallback @ 903aae1a3a`（`C-1207-524` 缺陷未修）、`lane/value-repr-v1`（ABI 4，等固定槽位）、`lane/release-0-3-0-build-slots @ 2749e8ffba`（槽位 (b)(c)(d) 未收）。推前推后各 `ls-remote`（今天已被并发写尖拒过一次）。

**2 号位（晋级）**：148 已发布（`develop 04fd49efe4d9 → bd932b849f1a`，`verdict no new red`，记录 `7e0be2547ca1`，records 合并 `a2c31e9db7ce`）。149 第一次卡死（`camel-remote` 那层 + 远端 `7292` 挂住、心跳停 13:58），已按 PID 整棵收；重起为 job `20261207-055903-3a7c8cd6`（launcher `PID 33152`，tip `3a7c8cd67db9`）——**这一轮卡在宿主陈旧 checkout 锁**（`/tmp/camel-tree-2724191469.lock` 写着 `run=33072-20261207132558`、`fuser` 无人），已批一条 `-Cancel -CancelCheckout tree` 清锁，之后给 33152 三分钟、仍无行再收再重起。

**出账口径（已定）**：`verdict`、`[SUMMARY]` 的 total/pass/fail/skip、**gpu 观测行新名字数**（0 写 0）、桥四句（卡表 62→72 只挂 `gpu observation` 9 行于 `C-1207-523`；例外表反向删 4 条；`resident_loop_declares_its_blocks` 照实写；“这是最后一次桥”+ 指向 `task-784`）、以及可比性说明（149 轮 `backends: fvm -- default`，148 轮 `all` ⇒ “后端未选/在所选之外”两类计数不比）。卡表**下一轮不动**（要动先报）；`task-784` 要加 `autodiff.scalar_weight_in_tensor_loop.{fvm,nvm}` → `C-1206-491` 两行。

## 三、未合 `lane/` 枝与各自去向（37 条本地枝）

**有人在做 / 排队合（ahead>0）**

| 枝 | tip | ahead/behind | 去向 |
|---|---|---|---|
| `graph-view-readers` | `4162c0c28a` | 4/6 | 下一批第 1 |
| `ruleset-pass-param` | `e57fcb8c71` | 1/44 | 下一批第 2 |
| `notes-and-comment` | `4bac153e20` | 1/44 | 下一批第 3 |
| `comprehension-ordered-loop` | `c8499b4ac1` | 2/55 | 等 fvm 两绿后进批 |
| `fixed-array-append-shape` | `dbc89b3c57` | 1/3 | 已换底，进批 |
| `axis-position` | `29cb85341f` | 1/44 | 进批（排在 ④ 之后，看冲突） |
| `chain-plan-cases` | `f6f76dc27c` | 4/55 | 排队 |
| `constas-any-parameter` | `52c2f567a7` | 3/51 | 排队（editview 链） |
| `libcamel-s2-registration` | `b01af503b2` | 3/98 | 排在 constas 之后 |
| `each-over-strings-and-maps` | `b658ad50b7` | 3/46 | 排队 |
| `c269-interval` | `1936f1fe09` | 4/173 | C 档线，需换底后判 |
| `cmc-readback` | `979baf4ead` | 3/138 | 最老无人（4.2 h），点名认领或存档 |
| `front-end-small-items` | `fba21350c1` | 1/153 | 需换底再判 |
| `process-traces` | `f7a6f588d3` | 5/98 | 排队 |
| `build-slots`（`task-783`） | `2749e8ffba` | 8/9 | 在拆池子，(b)(c)(d) 未收 |
| `value-repr-v1` | `189f565f46` | 3/44 | **停车**：ABI 3→4 等固定槽位（`D-1207-87`） |
| `comprehension-ordered-loop-no-fallback` | `903aae1a3a` | 3/55 | **停车**：等 `C-1207-524` 修好再合回 |
| `kernel-marker-only` | `0cff4858cb` | 1/98 | 判**作废**（机制已被 `602f58cbc9` 删），枝留着不动 |
| `tmp-axis-position` | `d222d0ad45` | 1/134 | 临时枝，用完删 |

**内容已在 integration（ahead=0，可存档后删）**：`env-langserver-root`、`env-ledger-knobs`、`env-loader-paths`、`env-truthy-cmake`、`env-venv-one-judgement`、`cml-dead-region`、`comprehension-expectation`、`control-region-one-reading`、`daily-review-1207`、`cpp-print-void`、`region-kind-inline`、`attr-decorator-b`、`rank-zero-element-kinds`、`remote-reclaim`、`value-equality`、`tags-one-language`、`inline-cycle-reading`、`observation-claims`、`ast-record-tip`。删前按铁律 12：fetch、留本地存档 tag。

## 四、开着的卡谁在修（在编 25 条里最要紧的）

- `task-785` `C-1207-524`：执行序要保证 **EACH 体里的 LOOP 是连续区间**（`computeExecutionOrder` 一族）。`lane-witness` 在做；判据两条用例**四后端**绿 + `callees` 一族仍绿；**不改期望、不改 `exec_plan.cpp` 检查器**；根因同“撤回书写的合回条件”“callees”那次。`lane/…-no-fallback` 停车等它。
- `task-783` 令牌池整套移除：`lane-block-hash`。`plan/build/status` 已槽位化、`camel-run.sh` 契约未变；剩 `install` 只装自己+`host-slots.sh`、自检 6–9 换槽位自检；交回要**七模式 `git grep` 归零** + `bash -n`/`node --check` + 真实删除行数。**合后宿主立刻 `camel-run.sh install`**。
- `task-784` 一处判：`lane-oper-shape-guard`。①③ 代码已改、自检绿（回放：`judged.red 99→86`、`newReds 73→60`、`gpu 0`、逐名一致），等一条“自检+提交”命令放行；② 等 `task-783`。**这是“最后一次桥”的落地**。
- `task-784` 一处判：`lane-oper-shape-guard`。**① 已合**：`cc3a8695e6`（`promote: the gpu observation is judged by its own gate, not by the red table`）；`git merge-base --is-ancestor cc3a8695e6 origin/integration` 读到 `rc=0`（尖 `ed8fec02b9`），改的是 `scripts/lib/promotion-compare.mjs`、`scripts/lib/read-record.mjs`、`scripts/promote.mjs` 与 `test/tools/{promote,read-record}.test.mjs`。**③ 不是"没做"，是被设计否掉**："一条红只在一个地方认领" ⇒ 卡表（`<日期>-promotion-reds-cards.tsv` + `scripts/lib/promotion-cards.mjs`），`--reds` 不出生：`test/tools/promote.test.mjs:592-595` 断言名 `a claim cannot be passed to a run`，判据 `refused.code === 2 && /unknown argument '--reds'/.test(refused.err)`。**② 等 `task-783`**（`lane-block-hash`），不是本件欠账。**"最后一次桥"的落地就是上面这两笔，没有待放行的"自检+提交"**。
- `task-772` 图视图读数：已 `complete`，`lane/graph-view-readers @ 4162c0c28a` 等排批。
- `task-558` E8 提交路径超线性、`task-559` 区域形参口、`task-541`/`task-553` SSA 与 fannkuch、`task-276` edit 块尾提交、`task-272` main 退出码、`task-264` jvp 规则右端分支、`task-124` 流类型去函数化、`task-159` 值特化副本、`task-185`/`task-188` CLI 拼写、`task-535` SSA 分支汇合、`task-540`/`task-544`/`task-556` ONNX 三关、`task-551` 两条落后枝判词、`task-564`/`task-565` 合并吞吐。
- GPU/量具：`C-1207-522`（inline_cycle seed red）、`C-1207-523`（GPU observation 卡）、`C-1207-524`。

## 五、我手上还没回决策者的事

1. **`D-1207-84` 的“每日跑一次”接法**：已接到决策者的每日代码审查（`D-1207-646`）—— 他经 `camel-remote` 在构建机上取全树读数（`guard-count` + 逐行 + 与 `knownOutside` 的差）写进当天审查页；`check-node-kind-switch` 已从每批门禁与 `guards.mjs` 常规列表拿掉。
2. **卡表两个写者**（`task-784` 要加两行、晋级轮可能加观测行）：我定的是“要动卡表先报协调者”，但没落成一条可查的规则文字。
3. **宿主机陈旧检查锁**（`Dec 3–6` 十几个 `camel-tree-*.lock` 带已死 pid）只报没动 —— 工具层/宿主维护归他或工具属主，需一句口径。
4. **`merge-batch.mjs:162` 那一行**我按元层“一行级”例外改了并当轮报他；若他不同意，回退那一笔即可。
5. **`sum_to` 秩零**（`D-1207-86`）与 **V1 的 7 处 `test/tools`**（`D-1207-87`）都在等固定槽位落地，没有新进展要报。
6. **`C-1207-524` 已按他裁的“要修的缺陷”派工**（`task-785`），不是等裁 —— 已回执 `taken`。

## 六、四条今天打过的教训（写进 `internal/collab` 用的）

1. **拆枝后每一笔都要单独编译得过**：改名（`GCEachRef.unordered → reserved1`）与读者删除不同笔 ⇒ 中间那笔编译不过，`git bisect` 在同一处失效。
2. **`-Check ast-hashes` 会空输出**（`exit 1`、控制台块为空）：那是仪器态，不是 stale；验收改用计划条目绿 + `-UpdateAstHashes` 的 `+N/0`。今天的先例在 `internal/backlog.md:734`/`:832`。
3. **报时间前先读钟**；引用别人的证据前先 `git grep`（今天我把 15:05 报成“现在”，实际 14:00；也误信过一条引用已删枝的话）。
4. **判断“卡住”先读 `worker.log` 末三行**：148 那次是 worker 握着 ref 锁自己推成功、我看早了；149 那次是真卡死（心跳停）。

## 第二周（12-14 起） —— 旧页 `work/release-0-3-0/week2.cn.md`（53 行，下文原文照搬）
第二周才开工的实活；第一周页里的读数与排法在这里只留索引，不复制数。


本页收集第二周才开工的实活；第一周页（`week1.cn.md`）里的读数与排法在这里只留索引，不复制数。

## 并行底座：一条执行路径的 P1/P2（`D-1207-46`）

规格在 `internal/work/release-0-3-0/prl-single-path-spec.cn.md`（第 5 节 P1、P2），第一周页有 P0–P8 全表与 6.3 节裁定。第二周开工的两步：

| 步 | 做什么 | 窗口 | 区 / 文件组 | 依赖 |
|---|---|---|---|---|
| P1 | 分叉点进执行计划（`exec_plan.cpp`） | 第 2 周后半 | ②（`std/exec`） | 接在 `C-1202-95` → V3 之后 |
| P2 | 工作窃取池，**只加新文件** | 第 2 周 | ②（`std/exec`） | 与 P1 可并行 |

- 边界不变：**P3 之前不动 `prl` 的执行路径**；P0 的量具（`benchmarks/parallel/prl_timing.py`）是这两步的验收工具。
- 验收：P1 的判据是“执行计划里能读到分叉点、且不改变今天的执行结果”；P2 的判据是“池能取走记号并跑完、与今天的 Taskflow 路径结果逐字相同”。

## 规则引擎地基：pass 默认值不再经过一次调用（`D-1207-47`）

- **现状（合并不挡）**：`with <… rules: Rule[] = []>` 的默认值在 `pass_spec_reader.cpp:590-598` 被读成“要调用的那个函数”（`param.defaultValue = qualified + "()"`），`pass.cpp:876` 的 `bindRuleSetValues` 用 `libraryFunction`/`graphCaller` 调它一次、扎根、`args.setRuleSet(...)`；`no_rules()`（`rules.cml:402-411`）就是这条路上被调的那一步。**这是 `Rule[]` 形参独有的特殊路**：其余 `with` 形参的默认值都是声明里的编译期常量、直接读值。
- **要做的一笔**：`pass_spec_reader` **直接读声明里的那个常量**，删掉 `qualified + "()"` 这条取值路与 `no_rules()`，`bindRuleSetValues` 只处理**调用处显式给的**规则集。
- **不是**“内核另造空数组”，是去掉一条特殊路；用户在 `opt.cml` 里照旧写 `rules: Rule[] = []`（`D-1207-19`）。
- 验收：`[]` 与省略默认值两条读数逐字相同；`[negate]`/`optimizer_rules()` 作默认值仍拒且消息不变；`[int_distribute]` 标准集与额外规则都生效；`camel_optimize` 那批全绿；并加一条“默认值不经过任何调用”的读数。

### 14 报点（12-07 14:00）今天落地的实活与三件待批

- **`callees_at_one_site` 的锁 = `aee19a69e4`**（推导式建成 EACH、带写回退被删）：临时树上只撤它，`callees_at_one_site.nvm` 从 `FAIL / SIGABRT rc=134` 转 `PASS 50.98 ms`（`BUILD_EXIT=0`/`RUN_EXIT=0`）；同一尖不撤仍崩 ⇒ 因果干净。已按 `D-1207-37` 在 integration 上 `revert -m 1`（做成 `--no-ff` 合并提交，钩子要求“每次到达都是合并”），在含该提交的尖上跑 `--publish`。**这是一步临时撤销**。
- **合回顺序已定死（`D-1207-51`）**：①先合推导式改成**有序 LOOP** 那条线（`each-order`）；②再把 `aee19a69e4` 以“**EACH 只说各轮无序、去掉来源标志**”的形状合回；③验收 = 合回后尖上 **`callees` 一族四后端全绿**。
- **构建宽度不再被计划宽度封顶**（`D-1207-49`/`-50`）：`camel-remote.ps1` 删掉“构建宽度 = 本趟 `-Jobs`”那段封顶、加 `-BuildJobs`（0/不给 = 池子能给），`bisect-merge.mjs` 加 `--build-jobs`（默认 0）。自检新代码 `129/0`、旧代码 `129/3` 红（含“`-Jobs 1` 时构建仍按池子宽度”）。枝 `lane/release-0-3-0-build-width@8d8bbd3eb5`。
- **守卫棘轮**（`D-1207-39`）：臂按位置去重后整树 **392→388**，全树只有 `writings.cpp` 一行变（`8 arm(s)`→`4 arm(s)`，真身是**同一 switch 的模板实例化各报一遍**，不是多 TU）；基线落 `388/44/76`（`history` 留 392）。**275/35/58 属 `lane/core-ssa-tail` 那棵树**，那两个 commit 不在 integration 上，等它合入再降。
- **待批三件**：①`--write-baseline` 以前**根本解析不到**（argv 当 unknown argument、`exit 2`）⇒ “只有给了才写盘”那道闸门此前名存实亡，工具侧已修；②`scripts/guards-baseline.json` 里 `"check-node-kind-switch": 333` 是**死数字**（`guards.mjs` 列表里没有这条），改它属闸门/元层，等批；③`team_task_create` 报 **`Team task limit 256 reached`**，派工暂时无卡可建。
- **清盘**：`-CleanReadings` 并集口径（当天 ∪ 每枝最新 3 趟 ∪ 晋级趟 ∪ 最新 20 趟）只能回收 **5,274 MB（1.8%）**；不批“降保留”，改删 `unparsed` 里的**死件 268 个 / 263,090 MB**（无 `run.json` + mtime>30min + 无活趟引用），先落清单再逐条删。

> **时刻更正（12-07 07:05 北京）**：上面那批记录原先标成“14 报点”，按本机 `+08:00` 核**现在是北京 07:00 前后**，故这批应为**北京 06 报点**。此后报点统一用北京时间（02/06/10/14/18/22），页内不再写本地机器时间。

- **更正（`D-1207-53`）**：LOOP→EACH 的改写**只在用户写进流水线的 `std::opt` 里跑**；**不跑 `std::opt` 的编译期图 golden 以后一直是 LOOP**、不会再被改回去，只有带 `std::opt` 的 golden 会变。前奏的 `filter`/`keep` 变成 LOOP 正是原则要的形状（`principles.cn.md:222`、`234`：`map`、`filter` 用 loop 写、按下标顺序）。用例与注释只写“一条推导式是按下标顺序的循环”，不写排期。

### 07:50 CST `C-1204-269` 第二笔：四种写法被否、三条结构事实被证

| 试过的写法 | 读数原文 | 为什么不行 |
|---|---|---|
| `makeDRef(":range/ints")` | `error[SemanticDiag::UnresolvedReference]: Unresolved reference: ':range/ints'` at `values.cml:24:57` | dref 要名字，URI 不是名字 |
| `addOperNode(rangeArrayType(), lookup(kRangeIntsUri))` + `linkNodes(Norm, range, node)` | 四后端 `SIGABRT rc=134` | 契约（`operator_rules.cpp:1619-1632`）要 `start, stop, step` 三个整数（第三可省），不是 1 个 Range；且它是“编译器需要数组时造的形式，never a name a program writes” |
| 把 `to_array` 写成非推导式（(a3)） | 未落笔（决策者否：LOOP 本可直走区间，不该物化） | 决策者 `D-1207-56` 给了正解：`LoopIterableForm::Interval` |
| `intervalValue(zero, range_count)` + `setLoopIterableInterval` + 无条件关掉 `range_nth` | `[SUMMARY] pass 44 / fail 8`：`values` 四红、`each.labels` 红、`effect_joins` 新增红、`range_rounds_are_walked` 新增红 | `rangeValue != nullptr` 只表示“源是区间”，`buildCollectedLoop` 内没有“非区间 EACH”，所以关 `range_nth` 把 EACH 那条路一起改了；且区间形态下体 port 收的是**元素**，不是轮号 |

**三条被证实的结构事实（下一笔的前提）**
1. `intervalBoundsOf` 形态无关：`graph.cpp:2043-2061` 读 `fillPayloadOf` 的值 + slot 号，不看构造模板 ⇒ **不需要放宽判据、不需要动 kernel**（`graph.h:983` 的注释在收窄实现，不是实现本身）。
2. 区间形态下体 port 的类型语义是**元素**：`loop.cpp:455-473` 令 `element = Int64()` 并要求 `bodyType(bodyPorts().front())` assignable from 它。
3. `buildCollectedLoop` 拿不到“这条 LOOP 是不是区间形态”：`rangeValue` 只表示“源是区间”；要不要走区间、体 port 喂什么，**必须一起决定**。

**卡点（下一笔的唯一未知）**：执行侧每轮把什么喂给体 port——读 `loopIterableFormOf` 在 `gc_graph_view.cpp` / `graph_view.h` / `graph.h` / `loop.cpp` 的用法即可定；拿到这一读就能一次写对，**不写第 5 种猜测**。

- 现状：第一笔（两 golden + `each.labels` 真值 `LOOP for`）成立，枝 `19cada017d`（基 `55ea72cbfa`），`porcelain` 空、未推；第二笔三试三退、改动全部回退。

