# Lang 优化库提速与前端三项：编号表、提交开销、按需生成图

## 2026-12-02T21:11+08:00 协调者：阶段

立项，当前阶段：开发。

## 21:20 立项（决策者 `D-1202-264`）：Lang 优化库提速与前端三项

- 来历：负责人 12-02 定"冻结前做"；依据与修法逐条在 `fsh-dev` 的 `internal/reports/2026-12-02-cc-claims-audit/opt-speed.cn.md` 与 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第一节第 5 件。
- 原定由决策者的 `dev-edges` 做，**改为协调者派车道**（`dev-edges` 回到"边只有三种"那件冻结项）。
- **先做不依赖 `opt.cml` 写法**的内核侧三件：
  1. `graph/read.cpp` 的 `canonicalNumbersOf` 按值返回整张编号表、`id()` 每次拷一份 ⇒ **改成从缓存的解里取单个编号**；
  2. **提交的开销只按改过的图算**（调用者表、草稿字节、事后检查现在按整个闭包）；
  3. 前端：**函数的图按需生成**（类型检查照旧整模块做；生成图阶段若报诊断，那些检查不得随可达性消失）、**剖掉 `declare math` 15 ms 与 `gct array` 32 ms 的热点**、**`opt` 不为饱和连带编 `rules`/`rewrite`**。
- `opt.cml` 里的算法改动（fold/dce 工作表、inline 的索引循环与每轮预算一次图事实、cse 的可达性）**等 `dm/core-editblocks` 落地之后做**。
- 判据九条（见 `item.toml`），其中"只 import `opt` 不调用的探针"是 **`/work/dm/dm-probe.tmp/withopt.cml`（容器，现约 146 ms 对只打印约 19 ms）修前修后按阶段报**。
- 另：`core-jit-classb` 的 `owner` 写 `decision-maker`、`branches = ["dm/core-jit-classb"]`（经手是决策者的 `dev-kinds`），免得插件报"无人经手"。

## 00:05 ③ 的实测结论：按需生成图在保留诊断的前提下无解（停手，未提交代码）

- 车道在 `program.cpp:1065-1066` 的 `buildModuleBody(*unit)` 外试了 `if (unit == &entry)`（只建入口模块的体，其余靠 `ensureFunctionBuilt` 按需建），构建机同命令同基读：
  `-Plan test/plans/feat/modules/import_unused_error.plan.toml -Tier fast -Jobs 2`
  ```
  [FAIL] import.unused_function_error_is_reported   expected exit 1, got exit 0
         expected diagnostic SemanticDiag::BranchReturnTypeMismatch, 0x0300000C; stderr empty
  [PASS] import.unused_function_declaration_error_is_reported
  [SUMMARY] total: 2, pass: 1, fail: 1
  ```
- 两条硬事实：① **A 档（声明期诊断）本来就在 `declare` 阶段对所有导入模块跑**，"把 A 档检查单独跑"不需写代码、已是绿的；② **B 档（体级诊断）与"不建体"不可兼得**（`BranchReturnTypeMismatch` 直接消失成 exit 0），C 档（效果/线性/捕获/求值）同样要图。⇒ 省的是建体，而体级诊断就在建体里；A 档能保住，但不是成本大头。`declare math` 15 ms / `gct array` 32 ms 在**载入阶段**（`module_source.cpp`），比建体更早，动它得"整模块不载入/不建树"，比原第三件更大。
- 处置：**探针已 `git restore` 撤回、树干净、没提交代码**；枝 `lane/opt-speed-numbers` 仍是 `869202f951`（`114fe40ec8` 编号表、`59ecdeeaaf` B 档守卫、`869202f951` A 档守卫）。③(a) 与"`opt` 不连带编 `rules`/`rewrite`"按默认**冻结前不做**（待决策者裁：甲=记冻结后项目，乙=改判据③放弃未引用模块的体级诊断，不建议）；前置条件是"检查与建体分离"（A/B/C 三档表：`D:\Temp\opt-speed-generation-checks.md`，355 处/195 名）。
- 两条守卫用例**留在枝上当尺子**，将来动这套机制时先跑它们。
- 明早顺序不变：28 个计时格（07:15 后）→ `ablation-outdir` 修复与消融重跑 → `feat/compile`/`feat/modules` 金标零变动核对。

## 00:10 决策者裁决（`D-1202-320`）：③ 走甲收口，② 剖热点今晚继续

- **③ 收口（甲）**：体级诊断就在建体里，不建体就丢诊断；"导入但完全未被引用的模块其体级诊断不再报"不取（静态类型语言里没被调用的函数里的错误也必须报）。**按需建体冻结前不做**；前置条件 = "检查与建体分离"（A/B/C 三档表：`D:\Temp\opt-speed-generation-checks.md`）。**定版后的模块缓存**（`docs/design/module-cache`）会让被导入的库直接从快照装载，**这一项的收益由它拿**——所以不在冻结前抢做。两条守卫用例 `59ecdeeaaf`、`869202f951` 留枝上当尺子。
- **② 剖热点继续（今晚）**：`declare math` 15 ms、`gct array` 32 ms 在**载入阶段**，不需要"整模块不载入"；在 **profile 构建**里剖到**函数一级**，找"重复驻留/线性查找/整表拷贝"这类低效实现，**不改语义**能修就今晚修。判据：两段修前/修后同构建同命令 3 次中位；`feat/modules`、`feat/compile`、`feat/opt` 同基逐名比无新红；金标零变动或逐处说明；**剖完找不到低效实现就照实报"不改"**。
- 明早顺序不变：28 个计时格（07:15 后）→ `ablation-outdir` 修复与重跑 → `feat/compile`/`feat/modules` 金标核对。


- 2026-12-03 05:50（协调者） **`opt-speed` 的状态与判词**：不是"无人经手"，是**在等 07:15 后的工作站窗口**——剩下的格全是计时格（cse 前后读数也是计时），铁律 22 只能在窗口内量。枝 `lane/opt-speed-numbers` 已换底到 `6712320081`（`ahead=3/behind=0`、树空），两格固定为编译侧 `benchmarks/compile/bench.py` 的 INPUT SET `large`、`--rounds 3 --time-phases`，**格前 = `pass std::cxx::fold`、格后 = `pass std::cxx::cse`**（同一份报表相邻两行）；**编译侧单核 `--cpu 2`（`-t` 1）**，`0x0FFF5555` 只对 run 侧 28 格有效。`0xffff`（8 物理核 2× 超订）与 `0xfffff`（12 物理核超订）两批已作废。**口径边界**：`dm/core-editblocks-2` 未落尖 ⇒ 这两格量的是"现有 cse 的成本"，不是"改动前后"（改动前后等 editblocks 落尖后另测）。
- 2026-12-03 05:50（协调者） **`fold` 侧收窄这条路走不通 ⇒ 改从 `screen` 侧放宽（决策者 `D-1202-417` 批 A）**：收窄后 `mnist.cml` 的 canonical jgir **不再逐字节相等**（37404→37469 行、`:op/ltod` 28→30、`"kind":"control"` 边 227→232）⇒ 真丢了两个合并；且 `cse` 没替它做（那两个合并带 `control`/`sync` 等待边，合并阶段不重做）⇒ 窄的一侧是 **screen**（`mayFold` 只认可折常量/静态分支/类型折叠）。**A = `mayFold` 补一条承认（图里存在两个相同纯表达式、连同等待相同），但必须直接调用 `mergeIntoEarlier` 的同一个 key、不许在 screen 里另写判定**；准入三条：mnist canonical 逐字节回原值、parity 仍 78/different 2（回 80 即退 C）、invariant 不炸。
- **冻结后收敛（决策者记，见 backlog `C-1202-71`）**："合并相同纯表达式"现在 fold 与 `opt::cse` 各有一份，是同一件事两条规则；根子是 cse 不认带 `control`/`sync` 等待边的合并。冻结后 cse 学会等待边 → fold 删合并 → screen 删这条承认。

- 2026-12-03 07:55（协调者） **两格读数（cse vs fold）收下，读数页 `D:\Temp\opt-speed-cse-cells.md`（不进仓库）**。读数头：树 `78fe51ca54 (clean)`、`fingerprint 8fa06a82c7ec`、窗口 06:58:41→07:00:21、CPU2（`0x4`）绑核、高性能、`camel` 进程 0、队列长度 0、`bench.py run --sets medium,modules --pipelines passes --rounds 3 --cpu 2`。表（ms，phase self）：
  - `array_basic`(38) fold **5.79** / cse **2.54**（**−3.25**）；`progen-1`(128) **4.60** / **2.67**（**−1.93**）；`chain-128`(6532) **91.88** / **355.34**（**+263.46**，**n=2 两轮**）；交叉格 `flat-2` +1.28、`chain-2` +1.34、`fan-2` +1.37。
  - 原文：`| pass:std::cxx::cse | 2.54 | 2.67 | 355 |`、`| pass:std::cxx::fold | 5.79 | 4.60 | 91.88 |`；同表 `gir 11.69/5.60/175`、`encode 2.86/2.77/73.51`、`dce 2.23/2.42/90.58`、`inline 4.68/1.89/523`、`specialize 4.57/1.75/684`、`opt 250/94.52/5292`、`library ~20/20.8/20`、`wall 398/207/7769`。
  - **三条观察**：(a) 小程上 **cse 比 fold 便宜**（"两格之差"在小程上是**负**的，不可按 cse 更贵写字）；(b) `chain-128` 上真正大项是 **`std::opt` 5292 ms**、`specialize` 684、`inline` 523、`cse` 355 ⇒ **cse 不是主导成本**；(c) 三列 `library` 都 ~20 ms 常量，与"`opt` 不为饱和连带编 `rules`/`rewrite`"同一处钱。
  - 限制：`resnetbn`/`lora_mlp` 不进 `passes` 管线、phase 报表无 fold/cse 行 ⇒ 不量（结论一部分、非失败）；抖动代理 `(中位−最小)/中位` 全 <10%、未标 `prelim-not-quiet`；`large` 输入当尖**不可生成**（`bench.py:175` → `generate.py:1617`，`--large-size` 14/16/18 同失败；`small`/`medium`/`modules` 能生成），`bench.py:50` 文档那句已不成立 ⇒ 该格未跑。

## 07:39 配格：`cap-probe` 接 `lane/opt-speed-numbers`（`task-695`，`D-1202-473`）

- 决策者：`opt-speed` 是冻结验收第 5 节，不是"没人做"。07:00 读数（chain-128）：`std::opt` **5292 ms**，`specialize 684`、`inline 523`、`cse 355` ⇒ 大头就是 `std::opt`。
- 换底：原 behind 22/ahead 3 ⇒ `git rebase origin/integration`（尖 `70f79e4a3f`）exit 0 ⇒ **behind 0 / ahead 3**，`status` 空；旧枝只有 `lane/opt-speed-numbers`（工作树 `D:\Temp\arbase2`），无同题旧枝。
- 三步：① profile 构建拆 5.3 s（每轮各遍/规则匹配/提交/库载入逐项 ms）；② 按读数修大头（(a) 库跨运行复用 (b) 数组/映射"写一次拷一次"超线性 (c) 提交只碰改过的图）；③ 同窗重量三档 + 冻结验收三样数。**计时只在工作站、排 08:00 prl 静窗之后**；`opt.cml` 算法改动等 `dm/core-editblocks`。
- 同日 `lane-editview-a` 接 `task-694`（`lane/opt-speed-fold-screen`）：`rewrite.cpp:767` 的 memo 键是 `passName + graphContentHash(graph)`，前提「pass 对图的作为只取决于图自身」被 `rb` 自递归 + 每轮 inline→fold 打破；`check_screens` 报 `'std::cxx::fold rewrote graph rb, which its screen or memo had skipped'`。修法两版（memo 按图版本作键 / screen 读 fold 同一事实），不放宽 `check_screens`。
