# 第二周（12-14 起）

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
