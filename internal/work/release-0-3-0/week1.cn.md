# 第 1 周（12-07 至 12-13）进度表

一行一项。每个合批之后更新“状态”“交回 sha”“验收读数”三列；到 12-13 按排期页的“周末判据”对表验收。

状态取值：未开 / 在做 / 交回待合 / 已落尖 / 顺延 / 不适用。

## 稳定

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| develop 前进（崩溃族清零） | seat-merge-2 | 在做 | — | 147：`new red` 51，崩溃 10 条；revert 落尖后点名 10→8 待出。12-07 复核：`origin/develop` = `8b58decd5f`，落后 `origin/integration` 5 笔 |
| 令牌池切重写版 | seat-merge-1 | 在做 | — | 尖已含重写版，install 与 `show` 首两行待报 |
| 过时卡清账（常驻） | lane-misc | 在做 | — | AST 重录 `0 stale`（`dc9eee2ba4` 已落尖）；小残留三项待开 |
| `Data::equals` 四类恒真（数组/元组/函数/null） | 待派（区①） | 在做 | `f4b86bbeb8` | 按“编译期值是否同一个值”改对：类型相同才可能相等、标量按位、数组/元组逐个、函数同一图同版本且实参与捕获逐个、null 只等于 null；哈希必须一致；改前改后差异逐条列出。12-07 复核：枝 `lane/release-0-3-0-value-equality`（领先 2、落后 139）未合 |

## 落地

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| `try` 语法 | — | 已落尖 | `f6b5e2f546` | 随 `try-syntax` 车进尖 |
| 故障是值 | lane-witness | 已落尖 | `10505116a3` | `attempt.kinds/nested` 2/2；`lowest_index` 四后端 4/4；交回 `9a62a9f4b8` 已在尖 |
| 时钟到达 | lane-kinds-oper | 在做 | `dfa7404584` | 只落了第一步（`now() => float uses var clock`，随 `clock-arrival@f1413af728` 进 `8b633677007f`，合并 `dfa7404584` 已在尖）；`until` 原语与运行时定时表未做 |

## 小项成批

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| 块修饰符与 `atomic` 的位置检查 | lane-enter-shape（**中项，见下**） | 在做 | `1cf6374d84` | 解析器位置检查已可编（`BUILD_EXIT=0`）；9 个用例与 18 条条目要按“每轮语境”重写，非小项。12-07 复核：枝 `lane/release-0-3-0-front-end-small-items`（领先 1、落后 13）`atomic` 写在 each 族的 `do` 之后 |
| `constas` 写在任何参数上与 `has_aux` | lane-enter-shape | 未开 | — | — |
| 编译期值的封闭集合 | lane-enter-shape | 未开 | — | — |
| 循环状态的类型与标注 | lane-kinds-oper（改派） | 已落尖 | `229a2c6946` | 小项 b 批（`small-items-b`）四项之一，随该批进尖 |
| 整数细则与 `floor_div`/`floor_mod` | lane-kinds-oper（改派） | 已落尖 | `229a2c6946` | 同上；`f2ff95f020` 整对与负整数指数是故障 |
| 广播的编译期错误 | lane-kinds-oper（改派） | 已落尖 | `229a2c6946` | 同上 |
| 轴不收负数 | lane-kinds-oper（改派） | 已落尖 | `229a2c6946` | 同上；`1ceae3db8a` 负数轴在写它的程序处被拒 |
| `race` 按 `null` 不算赢 | lane-editview-a | 在做 | — | — |
| `each` 遍历字符串与映射 | lane-editview-a | 未开 | — | — |
| 定长数组 `append` | lane-editview-a | 未开 | — | — |
| `fold`/`scan`/`pairwise_*` 改名 | lane-editview-a | 未开 | — | — |
| `#leaf` 改标签模式 | lane-block-hash | 在做 | — | 按 `D-144`：通用标签模式 + `tree.cml` 三臂 |
| `#impl` 重叠检查 | lane-block-hash | 在做 | — | `builder_modules.cpp:775-817` + 三条用例，读数待出 |
| `#nondeterministic` 标签 | lane-block-hash | 在做 | — | 按 `D-144`：登表 + 按授予选实现 + 无确定版即诊断 |
| 删 `#reads` | lane-block-hash | 在做 | `2c97ed4fe7` | 按 L930 一笔做全三样（形态 + `read_by` + 警告）。12-07 复核：枝 `lane/release-0-3-0-tags-one-language`（领先 1、落后 128）三样已在枝上，尖上 `read_by` 仍在 |
| 只留 `#kernel` | lane-block-hash | 未开 | — | — |
| 核心算子 URI 改 `std:op/` | lane-block-hash | 未开 | — | 最宽，动手前报字面面 |
| 规则判决“已抽样” | lane-parked-rebase | 未开 | — | — |
| 环境变量台账 | lane-parked-rebase | 未开 | — | — |
| 秩零规则收进一处 | lane-stdlib-reds | 已落尖 | `d6ff4bc73f` | 判据按 `D-142`：`T[...]` 进 `T` 一律真取元素 + 端口类型检查 |
| 遍形参认 `Rule[]` 与 `opt::optimize` 的 `rules` 参数 | lane-witness | 已落尖 | `da9a233457` | 排在规则引擎地基之前；随 `ruleset-pass-param` 合（`a880746733`），`[]` 即空集 |
| 小残留（`collect()`、内部编号、`std::macro` 常量按性质） | lane-misc | 未开 | — | 排在 AST 收尾之后；`collect()` 记“已接上、不删” |
| `fastvm_stats.cpp:228-229` 写统计文件失败仍静默退 0 | lane-misc | 未开 | — | 照 `phase_timer` 的形改成一行 stderr、保留程序退出码；配一个写到不可写路径的用例 |

## 中项

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| 资源纳入类型（区③） | lane-oper-shape-guard | 已落尖 | `341ed95217` | 枝 `lane/release-0-3-0-resource-in-type` 已合 |
| 计时改库函数（接资源纳入类型） | lane-oper-shape-guard | 未开 | — | 周末接上 |
| 被动的调试观察 | lane-misc | 未开 | — | 先交三五行计划 |
| 块修饰符与 `atomic` 的位置检查 | lane-enter-shape | 在做 | `1cf6374d84` | 解析器位置检查已可编（`BUILD_EXIT=0`、87 steps/18.5 s）；9 个用例按“每轮语境”`each … do atomic` 重写 + 18 条计划条目 + AST 重录，一次提交；**形态已定稿为“`EachBody` 区内套 `Atomic` 区”，与设计页一致（`model.cn.md` 第 4 节、`concurrency.cn.md:67`）；另加“`Atomic` 区域只出现在 EACH 体里”的提交检查 + 反面用例**。12-07 复核：枝 `lane/release-0-3-0-front-end-small-items`（领先 1、落后 13） |

## 三条大线

| 项 | 车道 | 状态 | 交回 sha | 验收读数 |
|---|---|---|---|---|
| 核心层：旧枝摘取 | lane-editview-commit | 在做 | — | 先报摘取清单（不动 `no-publish-2`/`program-tables`） |
| 核心层：SSA 尾巴 | lane-ssa-residue | 在做 | `180221231d` | 清单四块已报；先跑点名取今日真红集。12-07 复核：枝 `lane/core-ssa-tail`（领先 6、落后 94） |
| 核心层：图视图读者迁移（内核区） | lane-ssa-residue | 未开 | — | SSA 尾巴之后；终点：`check-node-kind-switch` 的**存储栏“在家之外为 0”**（第 3 周末），届时把棘轮换回“必须在家里”的硬门槛 |
| 规则引擎地基 | lane-witness | 未开 | — | 索引→收齐匹配→`matches`→选参→`apply`→`rewrite` |
| 流的核心 S0（删线性检查与 tee，"消费几次执行几次"） | lane-backend-speed | 在做 | `0cf0730995` | 施工规格第 7 节 S0 步；不依赖别的车道。12-07 复核：枝 `lane/release-0-3-0-streams-s0`（领先 1、落后 152）删掉线性检查与 tee |
| 流的核心 S1（nvm 走法成为可暂停对象） | lane-backend-speed | 未开 | — | **排在故障是值在 nvm 上合并之后**，同在区②。12-07 复核：故障是值已落尖（`10505116a3`），这条的排期条件已满足 |
| `.cmc` 读回与两处链接层上行依赖 | lane-editview-commit | 在做 | `189cdfb5fe` | 摘取之后。12-07 复核：枝 `lane/release-0-3-0-cmc-readback`（领先 3、落后 156），层方向只读检查 |
| 重构瘦身：删已被设计取代的 | lane-parked-rebase | 在做 | `5cec79c659` | `Device`/旧流编码本周不动（结论进风险清单）；做死代码与去重。12-07 复核：删无用定义那一笔已落尖，其余在做 |
| `C-1206-518`（stream 元组判据） | lane-backend-speed | 交回待合 | — | 9/9 绿（含 `k+carried=2` 加测）；待交回 |
| `C-1206-520`（秩零，walk 半） | lane-stdlib-reds | 在做 | — | `sum_stated` 插桩 + 类型织入 |
| `C-1206-520`（前端半 + 端口检查） | lane-enter-shape | 在做 | — | 先开关后拦截 |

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
