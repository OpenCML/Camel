> 本页并入旧页 `2026-12-07-release-0-3-0.cn.md`、`2026-12-05-to-0-3-0.cn.md`（旧名保留，供检索）。

**原文页与行数**：`plans/2026-12-07-release-0-3-0.cn.md`（78 行，其中正文 77 行） + `plans/2026-12-05-to-0-3-0.cn.md`（75 行，其中正文 74 行） = 153 行；本页 165 行 = 各旧页正文照搬 151 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 0.3.0 的排期与收尾清单

## 0.3.0 发布排期（12-31） —— 旧页 `plans/2026-12-07-release-0-3-0.cn.md`（78 行，下文原文照搬）
活排期：12-31 的发布排期，以这一节为准。


负责人 12-06 深夜定：12-31 发布 0.3.0；12-05 计划的十一条主线、12-06 定下的全部设计（`2026-12-06-design-backlog.cn.md`）、编译前端按阶段重写、`libcamel` 拆分与去掉 `standalone`、驻留执行、`std::opt` 用 Camel 写，以及重构瘦身、文档整理、测试整理，**全部在 0.3.0 做完**，不移到 0.4.0。"怎样算干净"八条仍是发版判据（`2026-12-05-to-0-3-0.cn.md`）。

## 产能与分工

- **施工全部由协调者的车道做**（负责人 12-06 深夜："都安排协调者做，你负责监督和偶尔必要的亲自处理即可"），包括核心层按设计换实现、规则引擎、流的核心、`libcamel` 拆分、编译前端重写、重构瘦身、测试与文档的施工。车道按产能开满。
- **决策者**：写施工规格与设计稿、审查合入的代码与读数、定口径、盯进度与瓶颈；元层工具与必要时的亲手处理。规格先行的几件：流的核心（施工规格）、图编辑最终方案、`libcamel` 拆分设计、覆盖层草稿。
- **核心层现状**见 `internal/work/release-0-3-0/core-status-survey.cn.md`（12-07 调查：主体已落、只剩尾巴的与完全没做的四件、旧枝核对）。
- **按区划分、同区不并行**：同一组文件上的改动排成先后，不同区并行。区：①内核图与存储；②执行器（nvm/fvm/prl/jit）与故障；③前端（解析、建图、类型检查）；④标准库 `.cml`；⑤`tiles`；⑥变换与求导；⑦规则引擎与优化器；⑧构建、链接与 `std::cpp`；⑨文档；⑩测试与工具。
- **节奏**：合批每 2–3 小时一批；晋级每天两次，已认领的用例口径红可带着发布，新增崩溃不行（D-1206-131）；develop 一天至少前进一次。每条设计枝交回时带验收读数。

## 重构瘦身（贯穿三周的一条主线）

核心现约 30.2 万行，参照 12–15 万（负责人 11-26：行数只是信号）。每条重构与删除枝附 `node scripts/code-size.mjs` 的增减，每轮记录写当天的总行数与当周的减量。

- **第 1 周：删已被设计取代的。** 旧的流编码（步进函数、线性检查、`tee`、`race` 写的 `merge`）、`attempt`/`:mark/isolate` 与 `FaultIsolationScope`、`Device<T>`、`#reads` 与 `readBy`、属性装饰器登记、`cancellable`、死代码与零引用声明；去重（成对谓词、重复辅助函数并到 `GraphView`）。
- **第 2 周：内核整理（12-18 审计对账）。** 拆 `runCommit`（已落 `60a3700476`）、五套校验合成一个入口（已落 `1bf319262d`，一个入口非删重）、头文件内联体挪回 `.cpp`（`C-1210-982` 已落 `759a0ef577`；剩 3 个卡在 `camel-cpp` 不链 `libcamel`，`D-1218-40`：停）、搬出内核（selftest/utils 已搬；`gc_debug` 与诊断消息按 `C-1210-983` 留内核；一套优化器已否 `D-1207-927`）、onnx 单入口（`D-1218-40`：留遍 `onnx::export_model`、删算子入口；`lane-moved-witness` 在 step 3 前空档做）、JIT 死代码（已落 `13455a7ad5`）与慢路径（未动）、图打印器共用遍历骨架（已落 `a9561f6b28`）、层环 29→22 处/18 文件（`layer-includes=0` 是定版后收尾，不是 0.3.0 缺口）。
- **第 3 周：大删（12-18 审计对账；`D-1218-40` 口径）。** `standalone` 去除：S4 在跑、S5 待 S4，S6–S8 被值表示 V2/V3 与 `.cmc`/`#instances` 卡住，0.3.0 不宣称完成；C++ 优化遍与 C++ 求导是冻结对照（不在 core，不删；默认仍走 C++ `std::opt`，`std::opt` 切 Lang 版按三门槛）；`nn/optim` 保留（`D-1207-927`）；**未开工的都在 0.3.0 发版前要做**——`item.toml` 的"冻结前不做/不提前"所指 12-04 CC 冻结已过（`D-1218-40`）：prl 只留一条执行路径、编译期求值器收成一套、函数值不绑 `Program`、泛型函数值（设计组先写再实施）、编译前端按阶段重写（换完一段删一段；审计未见施工，留计划排后）；移出本版只有负责人能说。
- 测试整理不等到最后：第 2 周起一条车道常驻，合并重复与手写后端展开、钉实现细节的改验语义、流程测试移出语言测试集；最后三天只收尾。

## 逐周

### 第 1 周（12-07 至 12-13）：稳定，小项清空，三条大线开工

- 稳定：develop 前进（崩溃族、消失用例）；令牌池切到重写版；过时卡清账开一条常驻车道。
- 在做的落地：`try` 两枝（语法、故障是值）、时钟到达。
- 小项成批（按区分到 4–5 条车道）：块修饰符与 `atomic` 的位置检查、`constas` 写在任何参数上与 `has_aux`、编译期值的封闭集合、循环状态的类型与标注、整数细则与 `floor_div`/`floor_mod`、广播的编译期错误、`race` 按 `null` 不算赢、`each` 遍历字符串与映射、定长数组 `append`、轴不收负数、`#leaf` 改标签模式、`#impl` 重叠检查、`#nondeterministic` 标签、删 `#reads`、只留 `#kernel`、核心算子 URI 改 `std:op/`、规则判决"已抽样"、环境变量台账、秩零规则收进一处、`fold`/`scan`/`pairwise_fold`/`pairwise_scan` 改名。
- 中项开工：资源纳入类型（区③）；计时改库函数与"调用的资源按所经位置算"（依赖资源纳入类型，周末接上）；被动的调试观察。
- 核心层：SSA 尾巴；图视图读者迁移前半（内核、标准库两区，先于流的核心）。规则引擎地基：按根算子建索引与工作表、先收齐匹配再施加、`matches`、挑选参数、`apply`、`rewrite<…, at: …>`。流的核心按施工规格开工。`.cmc` 读回与两处链接层上行依赖（`execPlanOf`、`graphCaller`）。决策者交图编辑最终方案与 `libcamel` 拆分设计给负责人审。
- 周末判据：小项全部落地；`try` 与故障是值全后端；develop 每天前进。

### 第 2 周（12-14 至 12-20）：大线落地

- 流的核心落地；序列函数的流版本与 `stream`/`collect`、流进入值位置的报错。
- 放置 `#on(place)`、删 `Device<T>`；取消即不再被用到。
- 规则引擎的必需部分：两边写结构、按根算子建索引、工作表、`matches`、挑选参数、`apply`、`rewrite<…, at: …>`；`represent` 与去函数化；规则产出节点取标签交集。
- `tiles` 以 `each` 与按下标定义为主路；变换骨架第 4、5 步、二阶反向、`#recompute`；`Jvp`/`Vmap`/`Transpose` 用 Camel 写；按引用计数的原地更新（`C-1202-95`）。
- 执行语义统一（尾调用、宏求值器并入）；`std::prl` 一条路径的前三步（量具、分叉点进执行计划、工作窃取池，见 `prl-single-path-spec.cn.md`）。
- 模块缓存的装载一半（事项 `module-cache`）：①单元内的图编号接上，一个不依赖别人的模块能从缓存装回；②跨单元引用、泛型实例与按接口指纹失效，改一个模块只重编它与依赖它的。每步判据：装回的图与从源码编出的图规范形式逐字节相同；第二次编译同一程序时被导入模块不再重建。
- 流类型带资源（排在流的 S2 一枝落地之后，同一片代码）：今天流类型没有资源子句，消费流的节点足迹落到"说不出"的顶元（保守、无排序洞，但说不准）。做法：`StreamType` 带资源、类型上的 `uses` 语法（`T.. uses fs`）、足迹在拉取与 `EACH` 处并上流的资源（设计见 `docs/design/release/evaluation/effect-facts.cn.md` 足迹一节"消费一条流"）。判据：逐节点足迹里消费节点从 `unknown (any)` 变成流的资源；不在同步块里时，消费与同一资源上的写之间由足迹冲突给出顺序边（先量今天这条造边实现在不在）。
- 标准库 fold 族的命名与契约（卡 `C-1210-948` 剩下的一半，排在流编码一枝之后）：先由决策者定名字与契约——`reduce` 今天带初值、空数组交初值，`pairwise_fold` 无初值、空数组是错误，两者契约相反；`scan` 已有流上的一个、`fold` 已有管道式的一族，同词不同义。定完再派实现，判据是新名字各自一份实现、旧名字全树 0 命中。
- 核心层：语义层半边（先于拆库）、视图迁移后半与边的尾巴、覆盖层草稿（增量编辑）。规则引擎补写法：两边写结构、语句段模式、`body`/`where`、右边当场调用 Camel 函数、程序级事实、动作规则。`libcamel` 拆成两库、生成程序改链接运行时库（值表示统一）。
- 周末判据：上列全部落地并有用例；规则引擎能跑图编辑方案里的例子。

### 第 3 周（12-21 至 12-28）：重写与收口
- 摊开与 `JOIN`（设计 `docs/design/release/structures/join.cn.md`，排在流的 S2 落地之后）：①`...` 的解析与类型、区域出口的摊开标记、`JOIN` 节点、拉取时的子活动与最后一段的替换；②`BRCH` 改名 `PICK`，字节码跟着图按需重新设计，代码、图的打印、期望输出、文档一并改；③融合遍与尾展开改写两个遍。判据：`inorder`、`dfs`、`fibs`、`[...read_lines(f1), ...read_lines(f2)]` 四个例子在各后端结果一致，`fibs` 取前 10^6 个元素深度不涨；融合后的 `inorder(t)->fold` 图上没有 `JOIN` 与活动。

- 编译前端按阶段重写（新旧前端比对规范形的图，换完一段删一段，语言特性随之带过去）；`Program`/`GraphId` 退场与环境表（先于前端重写）。
- `prl` 只留一条执行路径与驻留执行；`std::opt` 用 Camel 写成默认；`std::cpp` 默认封闭部署、去掉 `standalone`。
- `core-editblocks`、`core-no-publish`、`Program`/`GraphId` 退场；分层守护改硬门槛；内核整理与瘦身（每枝附 `code-size.mjs` 增减）。
- C++ 求导引擎与库版本集中对照，读数交负责人定删。
- 语言特性清单逐项核过。
- 12-28 冻结功能。

### 最后三天（12-29 至 12-31）：零红、文档、测试收尾，发布

- 零红：快层、全层在一次晋级边界上无未登记红。
- 测试整理收尾（常驻车道从第 2 周做起）。
- 文档：设计文档整组替换旧文档；英文版；教程、README、语言参考与原则一致；过时设计稿与施工计划归档。
- "怎样算干净"八条逐条核过，负责人 12-31 切 0.3.0。

## 定版前约定"定版后收尾"的各项（12-02 至 12-04 记下，并入本排期）

出处：`internal/plans/2026-12-04-freeze-acceptance.cn.md` 第四节、`2026-12-04-by-ten.cn.md`"放到定版后"、事项 `release-0-3-0` 的 history。已在上面各周里的不重复；下面是原先没列明、现在补进的：

- **按模块编译与模块缓存**（事项 `module-cache`，设计 `docs/design/module-cache/`，交接页 `2026-12-03-graph-cache-handoff.cn.md`）：第 1 周 `.cmc` 读回起步，第 2 周整套落地（与 `libcamel` 拆分共用读回）。
- **并行编译**（12-02 负责人同意，排在模块缓存之后）：先并行解析与并行冻结校验，再并行建函数体（共享表线程安全、编号按固定顺序分配保证结果确定），链接的并行最后；复用 `prl` 的任务调度，小程序设规模门槛。第 2–3 周。
- **编译期求值器收成一套**（12-02 负责人：编译器是黑盒，但求值器不能分散）：随前端重写，第 3 周。
- **头文件按角色拆、层次去环**，按 12-03 定的验收：量具（`ninja -t deps` 牵连数 × 近两周改动次数）、前十名牵连减半或写明理由、`layer-includes` 为 0、改 `graph.h` 一处的增量构建至少快一倍、热路径 `fvm` 不变慢。第 2 周（瘦身主线）。
- **`prl` 深入优化与对 fib 的并行加速**（定版前要求修回的那一项）：随 `prl` 只留一条路径，第 3 周，附加速比读数。
- **遍的形参认 `Rule[]`**，`opt::optimize` 加 `rules` 参数（原则 9.3 的 `std::opt<rules: [...]>`）：第 1 周小项。
- **循环里对结构体字段做路径写的原地更新**（`g.rows[1][0] = …`；循环状态的拆分把 `set_field` 当成对一部分的写、下一轮状态改成各部分的元组）：第 2 周，随按计数原地更新（`C-1202-95`）。
- **小残留**：死入口 `collect()` 等、内部编号清理、`std::macro` 的常量判定改按性质：第 1 周小项。
- 已被 12-06 的设计取代、不再单列的：`Device` 切向量（放置改成 `#on`，标签取交集）、原子块旧枝 `dm/access-atomic`（`atomic` 改为 `each` 的属性）、显式不确定性 `first_of` 与流的 `merge`（随 `race` 与流的核心）、规则两侧带访问与锚点（随规则引擎的语句段模式）。

## 风险与对策

- 合并与晋级是瓶颈：合批工具已能归因；晋级定时两次，不为单条口径红停发布。
- 前端重写与语言特性抢同一批文件：特性先在现前端落地，重写放第 3 周，以规范形的图比对保证不丢。
- 同区并行冲突：按区排队，一区一条设计枝。
- 构建机被外部负载占满：令牌池新版按有效容量发放，计时读数用整宽票。

## 0.3.0：收尾清理，发布一个干净的版本 —— 旧页 `plans/2026-12-05-to-0-3-0.cn.md`（75 行，下文原文照搬）
背景：12-05 的收尾清理清单，是这份排期的前一步。


负责人 12-05 定：下一步的目标就是发布 0.3.0，主要是解决遗留问题和架构问题，为 0.4.0 的开发打下基础；代码屎山问题突出，集中重构解决。两轮盘点找出的问题，就是这次收尾清理要做的地方——只有清掉它们，才能发布干净的 0.3.0，后续的迭代才有好的地基。

负责人同日又定：讨论过的所有语言特性都要在 0.3.0 发布时落地并整理干净；0.4.0 的研发主题是标准库与 AI 技术栈全栈领域库的适配，所以语言内核的核心改动都在 3.0 时代落地。

盘点记录：
- 第一轮（结构与遗留）：`internal/work/release-0-3-0/audit-structure.cn.md`；
- 第二轮（设计原则、实现对原则、测试、文档）：`internal/work/release-0-3-0/audit-principles.cn.md`。

这一页只定做什么、按什么顺序、怎样算完；各项的代码位置、拆法与风险看两份记录，不在这里重复。版本号、合回 `main` 与发版由负责人自己做，这一页不排。

## 怎样算"干净"

发版前每条都要成立，靠机械检查或读数验收，不靠描述：

1. 目标架构五条路线各自"完成的标志"成立（`docs/design/architecture/README.cn.md` 第 5 节），守护脚本改成硬门槛、基线为 0 或写明理由的白名单。
2. 设计原则自洽、是最终版：没有互相矛盾的条目，没有日期与过程记录，第 15 节只剩真未决的问题，英文版与中文版一致。
3. 实现遵循原则：第二轮第二节列出的违背逐条改掉，或经负责人裁定改原则；没有用例把违背原则的行为钉成期望。
4. 零红：在一次晋级的边界上快层与全层都没有未登记的红。
5. 遗留卡清账：过时的关掉，真问题修掉或由负责人定为 0.3.0 之后。
6. 文档只写现行：过时设计稿与施工计划归档，教程、README、语言参考与原则一致。
7. 测试集精简：重复与手写后端展开合并，钉实现细节的改成验语义，流程测试移出语言测试集。
8. 讨论过的语言特性全部落地：清单里每一项都有实现、有用例、文档写成现行，或经负责人明确移出语言（清单由决策者整理，见第十一条主线）。

行数只是信号（负责人 11-26）：核心现 30.2 万行，参照 12–15 万。去重能收约 2.5–3.4 万，其余要靠按设计换实现与前端按阶段重写；每条重构枝附 `node scripts/code-size.mjs` 的增减。

## 十一条主线

1. **核心层按设计换实现。** `internal/work/core-*` 搁置的八件（`core-node-kinds`、`core-edges`、`core-brch-regions`、`core-ssa`、`core-split-arms`、`core-editblocks`、`core-no-publish`、`core-transforms`），加覆盖层草稿与 `GraphView` 唯一读面、`Program`/`GraphId` 退场与模块环境表（原则 2.3）。远端八条旧 `dm/core-*` 枝落后 1700–2200 笔，先逐条判复用还是重做。第一轮"内核"与"核心层八件"两节。
2. **一件事一套。** 执行语义（尾调用一个口径、`isolate` 一份、fastvm 间接调用走共用绑定、taskflow 读计划的区域结构、宏求值器并入 nodevm 骨架并进差分、语义层归位）；事实（故障同源、纯度判定经事实层、建图器资源走查与运行时合并、缓存并入事实存储）；算子定义（纯度、故障、签名各只一个入口，`Entry` 并入 `Record`，名字特例改属性，按算子覆盖的故障一致性）。第一轮路线一至三。
3. **变换骨架。** 六步：拒绝载体合一、转置按节点种类拆开、名字特例改元数据（以上三步已派，D-1205-029）、jvp 迁到公共遍历器（先写设计）、循环与分支只处理一次、形状读取收到一处；二阶反向随第 4、5 步。
    - 重算换内存的标签 `#recompute`（负责人 12-05，取代函数 `remat(f)`）：`split` 在带这个事实的调用上不存残差、反向时重算，与二阶反向一起做；删掉 `remat_operator` 与函数写法。
    - 用户调用的 `grad`、`with_grad`、`vjp`、`jvp` 在 0.3.0 一律指向库版本（负责人 12-05）；C++ 求导引擎移到 `std::cxx::` 只作对照；收口阶段做"集中测试优化一轮"——库版本与 C++ 引擎在同一批用例上比结果与速度，读数交负责人，删不删由他定。前提是本条的骨架重构与二阶反向先完成。
4. **编译前端。** 一诊断一层、名字解析一份、编译期求值器一套、名字特例查表、效应测量移出 `Builder`，接着按阶段重写（`abstractions.cn.md` 第 8 节：解析、名字解析、类型检查、建图、全程序分析；新旧前端比对规范形的图，换完一段删一段）。负责人 12-05 定进 0.3.0。
5. **内核整理。** 清零引用声明与死码、成对谓词与重复辅助函数合并到 `GraphView`、拆 `runCommit` 并把五套校验合成一个入口、头文件内联体挪回 .cpp、搬出内核（selftest、`gc_debug`、诊断消息文本、utils；重写匹配与提取搬到 rewrite 等负责人定）。
6. **分层与头文件。** `fault_isolation.h` 回内核、facts/graph/ops 小环、`Context` 的向上依赖、割断 stdlib→tools、模块只引内核接口、公开头收缩、层表拆细后改硬门槛；按角色拆中心头（基线 `scripts/header-coupling-baseline.txt`）。
7. **库与后端。** 测试遍移出库、C++ VJP 与 `derivative.cpp` 归冻结对照、一套优化器、onnx 单入口并复用 `fold_loop`/`isTailCall`、算子实现按 OperId 挂到定义上、tiles 瘦身、JIT 死代码与慢路径重复、图打印器共用遍历骨架、小重复收口；`code-size.mjs` 的口径（语义层归内核、打印导出另列、可选库另列）等负责人定。
    - 图原生优化器的七项语言扩展都进 0.3.0（负责人 12-05）：程序级事实、批量查询、成组的原子改写、由事实生成类型和函数、规则应用的控制显式写出、分层的耗时报告、图接口能新建；它们是 `std::opt`、去函数化与通用图算子用 Camel 写的前提。每项先逐条展开讨论定稿，写进 `release/` 的图与优化器主题文档，再施工。
    - `std::opt` 用 Camel 写成（负责人 12-05）：它是多个底层遍的组合、优化到不动点，组合本身与各个底层遍都用 Camel 写；还不是 Camel 实现的部分迁移过去，并做性能优化，使 Camel 版就是默认的 `std::opt`。C++ 版只留在 `std::cxx::` 作对照，删不删等集中对照后定。
8. **设计原则与文档。** 负责人 12-05 定：在 `docs/design/release/` 下按 0.3.0 最终目标从头重写设计原则与各主题文档，审定一份即成为施工依据（`AGENTS.md` 已指向），全部核对并与实现对齐后整组替换旧文档；不涉及规范内容的过程件现在就清。原则重写：日期与来历移进日志并补齐 11-27 以来的断档，冗余合并，过时删除，示例改 `=>`、节点九种改十种，第 15 节只留真未决项，英文版整篇重译；第二轮第五节的冲突按负责人裁定写进去。文档：graph-model 等过时大稿与约 8500 行施工计划归档，`docs/handover/` 空目录删，roadmap 只留现行，旧版教程删，教程与 README 与语言参考的旧写法改掉。
9. **原则欠账。** 第二轮第二节的违背逐条改：`println` 交回 `void` 与 `debug::print`；模块顶层不许外部写；故障沿依赖传播（执行层）；显式 `each` 按声明不定先后、每次访问原子；`std::opt` 的 `rules: Rule[]`；按 `#op` 而不是类型形状认遍；不隐式插遍；只属于一个遍的设置进它的 `with`、环境变量开关收口；`unordered_` 名字删掉，`find`/`any`/`all` 用 `find for`/`race for` 写，标准库提供 `first_of`；纯度在签名里声明，`/// @pure` 注释退场；整数回绕不靠未定义行为；`===` 可重载；命名空间块可贴标签、删残留的模块位置；`range` 返回 `Range`；第 11 节约定不合的库函数；用户走的 `grad`/`with_grad` 是库版本。钉住违背行为的 8 个用例随之改。
10. **遗留与测试。** 约 250 张过时卡逐张核后关；内存安全的崩溃先修（C-1202-29、C-1202-31、C-1204-106、C-1123-24、C-1202-17、C-1201-07、C-1124-56），再修第一轮列出的其余要紧卡；零红（23 条加晋级 134 的新红与尖上红，按 `owner-rules.md` 两小时规矩向前修）；测试精简五步（手写后端展开合并、删重复与纯重跑、钉细节改验语义、批量项收缩与流程测试移出、失效路径与 known_fail 设期限）。
11. **语言特性落地。** 清单见 `internal/work/release-0-3-0/language-features.cn.md`（68 项：已实现 24、部分 20、未实现 15、待定 8、未核实 1），未落地的按清单末的依赖顺序全部做完并整理干净；清单末"要负责人确认是否纳入"的十项先定。
    - 驻留执行（流的函数让图常驻、元素流水线式流过，语义与逐元素执行相同）在第四阶段随 `prl` 只留一条执行路径的重构一起做（负责人 12-05）；增量计算 `std::incremental` 归 0.4.0。
    - `reduce`/`scan` 改用 `loop` 逐层、`each` 做层内各对（负责人 12-05），连同让它跑得快的几件一起在 0.3.0 做：① 上一层的数组算完下一层就没人用，内存规划按原地更新（原则 10.5）复用它，不每层新开；② 层很小时不开任务，由开任务粒度规则管（`prl-element-grain`）；③ `EACH`/`LOOP` 在字节码里降成真正的循环、体内联，层内各对能向量化；④ tiles 把每层的 `EACH` 编成一次全线程合并，相邻几层能融合时融合；⑤ 大数组在 CPU 上按"先算完一棵子树再算下一棵"的顺序执行同一棵树（跨层的循环分块），不改分组；⑥ 量大数组（CPU 与 GPU）的读数，据此定要不要改成"先按固定大小分块顺序累加、再逐层两两合并"。用例里钉着浮点具体数值的随新树重录一次。

## 顺序

日期等负责人定，先定先后。排序的依据：别的事都要等它的先做；同一批文件上的重构排成先后，不并行抢同一处；新旧表示不得长期并存。

- **第一阶段：清账与不改行为的第一步。** 关过时卡；修内存安全崩溃；守护扩到能数出真实违例、基线如实；各主线不改行为的第一步并行开（变换 1–3、执行语义的尾调用与 isolate、事实的注释与守卫、算子 `Entry` 并 `Record`、分层的小环与 `fault_isolation.h`、库的测试遍归位与小重复、前端的一诊断一层与名字解析、内核的零引用与重复辅助函数）；原则与文档的清理（不涉及待裁定的条目）；判旧 `dm/core-*` 枝。
- **第二阶段：中等步骤与核心层前半。** `core-ssa` → `core-node-kinds`、`core-edges`、`core-brch-regions`；变换第 4 步；算子定义归一；求值器合一；故障同源与纯度收口；执行语义的帧绑定与语义层归位；库的优化器与 onnx；原则欠账中不依赖核心层的各项。
- **第三阶段：大步骤。** 覆盖层草稿与 `core-editblocks`；`Program` 退场与环境表（`core-no-publish`、模块缓存）；建图器资源走查合并；taskflow 读计划；`Context` 下沉与模块只引内核接口；变换第 5 步；故障传播执行层；`each` 的不定先后。
- **第四阶段：收口。** 前端按阶段重写；语言特性清单逐项核过；守护全部改硬门槛；零红；全层读一次；"怎样算干净"七条逐条核过，负责人切 0.3.0。

## 已在做的

prl 开任务粒度按并行容量（`prl-element-grain`，原则 3.6 已改）；用例目录重排（`cases-layout`）；模块缓存设计页（`dm/review-module-cache`，待决策者读）；头文件牵连量具已落；变换骨架第 1–3 步；读数门已退役、合并只编译（`owner-rules.md:11`）；晋级 134 已发布，其新红在向前修；负责人批准的全层读数在跑。

## 不在 0.3.0

0.4.0 的主题是标准库与 AI 技术栈全栈领域库的适配，属于它的不在这里：`#shard`、`net`/`http`/`Frame`/`schema`、各领域库、`re:test` 的 standalone 正则（它们的设计从原则移到 0.4.0 的设计文档）。语言内核的改动一律在 0.3.0。`std::cpp` 发射函数值与性能调优（负责人 11-23：重构完、构建机空闲时统一做）归哪一版待定；增量计算 `std::incremental` 归 0.4.0（负责人 12-05）。

## 等负责人定

（12-05 已定、移出本节的：第二轮第五节的 15 处原则冲突逐处裁定，见 `docs/design-principles-log.cn.md`；`std::cpp` 接住运行时改图与宿主用 `std::run` 的执行器，见原则 10.6。12-06 负责人："清理性质的可以做，0.3.0 用不到的都可以清理"——过时卡逐张核后关、搁置事项与无用分支、宿主上的旧树与临时引用都按此清；0.4.0 要用的设计与规划不在清理之列。）

- 0.3.0 的目标日期（语言特性清单整理出来后再估）。
- 两套实现（C++ 求导引擎、C++ 优化遍、`nn/optim`）在 0.3.0 做集中对照后删。
- 内核搬出的边界（重写匹配与提取是否搬到 rewrite）；`code-size.mjs` 的口径调整。
- 原则初稿里要负责人定的 32 条：`internal/work/release-0-3-0/docs-rewrite/principles-open.cn.md` 的乙（13–15 要紧）；决策者按已有规则推出、待过目的九处见裁定日志 12-06 条。
- 图编辑设计续谈：`internal/work/graph-editing-design/history.md` 末条记着停在"全局决策"，其后依次是表示的改变、`edit` 与规则的连接、调度标签、去函数化的 `Foreign`、故障的身份、循环合法性的精度。

每个阶段开始前我按这一页派工；阶段内的先后与人手按当周读数调，调了在这一页改，不另开页。


## 第 1 周进度（12-11 12:10 现尖 `34e440a366` 读数，协调者整理）

> 读数头：`origin/integration` = `34e440a366`（12-11 12:05 取），`origin/develop` = `47969f4f8e`；`node scripts/code-size.mjs` 同一次运行。**判据只用现尖树上的 `文件:行` 与点名读数**，不引车道自述。逐项核对的基线是 `work/release-0-3-0/weeks.cn.md` 的 12-08 回填（尖 `8c17e4878d`），本节是它在今天尖上的复核与增量。
>
> **12-18 对尖 `5ddc602a11ac` 的重核见 `internal/work/release-0-3-0/weeks.cn.md` §「12-18 重核：0.3.0 的未落项」**（本页 §第 1 周进度各表是 12-11 的读数快照，不重写；已过期的行——计时改库函数、被动的调试观察、SSA 尾巴、图视图读者迁移、规则引擎地基、流的核心、`.cmc` 读回、`#leaf`、编译期值封闭集合、`fold`/`scan` 改名——以该节为准）。

### 稳定

| 项 | 状态 | 今天的读数 |
|---|---|---|
| develop 前进 | **已做到的每一天** | 按提交日统计 develop：12-07 `526` 笔、12-08 `610`、12-09 `739`、12-10 `812`、12-11 `396`（至 12:10）。五天每天都有前进 |
| 令牌池切重写版 | **已落尖** | 尖上 `pool.mjs`、`lease.mjs`、`host-tokens.sh` **0 文件**；`internal/tools/camel-remote.ps1` 有 **329** 处固定槽位代码（`build-0..2`/`test-0..2` 的 `flock` 形态） |
| 过时卡清账（常驻） | **在做** | 没有一条专门车道；由常驻 misc 位（`lane-misc`）顺带按 `collab/dead-tree-criteria.md` 做，今天它交回了 `926`/`928` 两张目录卡并把 `scripts/` 与 `internal/tools/` 的未点名条目清到 0（`62 → 50`、`62 → 53`）。**"成批清过时卡"本身没有读数**，这一项按"在做、无验收"报 |

### 在做的落地

| 项 | 状态 | 今天的读数 |
|---|---|---|
| `try` 语法 | **已落尖** | `src/parse/include/camel/parse/syntax/token_kinds.def:58` `CAMEL_KEYWORD(KwTry, "try", Control)`；`node_kinds.def:104` `CAMEL_NODE(TryExpr, Expr)` |
| 故障是值 | **已落尖** | `test/plans/feat/consistency/attempt.plan.toml:18` `backends = ["nvm", "fvm", "jit", "prl"]`（四后端齐） |
| 时钟到达 | **部分** | 已有：`src/stdlib/time.cml` 的 `now()` 与 `sleep(d) = until(now() + d)`；**未做**：`until` 原语与运行时定时表（今天 `until` 仍是 `rules.cml` 的重写定点函数）。规格 `docs/language/04_execution_model.md:238-245` 已定稿，这是"实现一份已定稿的规格" |

### 小项成批（20 项）

| 项 | 状态 | 今天的读数 |
|---|---|---|
| 块修饰符与 `atomic` 的位置检查 | **已落尖** | `src/kernel/runtime/resources.cpp:2981` `optional<CommitViolation> atomicPlacementViolation(`；提交校验另核"`Atomic` 只出现在 `EACH` 体里"（`graph.cpp:714-748`） |
| `constas` 写在任何参数上 + `has_aux` | **部分** | 已有：`prelude.cml:1042` `with <constas at: int>`、`token_kinds.def:36` `KwConstas`；**未落**：类型函数收编译期值参数（`typevalue.h:15` 只在注释里提 `GradShape<F, const has_aux>`） |
| 编译期值的封闭集合 | **未落** | `typevalue.h:31` 只有 `enum class Kind : uint8_t { Int, Bool, Param };`，没有"哪些算编译期值"的封闭集合 |
| 循环状态的类型与标注 | **已落尖** | 小项 b 批 `229a2c6946`；无独立检查脚本（`ls-tree` 对 `check-loop*` 0 命中），判据只在用例里 |
| 整数细则与 `floor_div`/`floor_mod` | **已落尖** | 同一批 `229a2c6946`；尖上 `floor_div|floor_mod` 34 命中 / 6 文件 |
| 广播的编译期错误 | **未核** | `ShapeMismatch` 在 `operator_semantics.h:333`；**没有**专门的"广播不合法"编译期诊断名可核 ⇒ 本轮只读整理取不到判据 |
| `race` 按 `null` 不算赢 | **未核** | `race` 的语言面在 `race` 用例与 `taskflow.cpp` 里，本轮取的 grep 都是"trace"误命中 ⇒ 判据没拿到 |
| `each` 遍历字符串与映射 | **已落尖** | `src/compile/src/gir/builder_control.cpp:2567` `Type *Builder::iterableElements(`，:2570 "A string and a map give theirs through the `__iter__`"；用例 `each_over_string.cml` |
| 定长数组 `append` | **已落尖** | `prelude.cml:1345` `#op('std:struct/append_arr')`、`:1347` `export func append::<T>(xs: T[]) => T[]`，:1344 的用例写作 `[1, 2, 3]->append<4>` |
| 轴不收负数 | **已落尖** | 小项 b 批 `229a2c6946`；`axis` 相关 123 命中 / 38 文件 |
| `#leaf` 改标签模式 | **未落** | `#leaf` 仍只出现在 `parser_expr.cpp:1400` 的语法注释里；尖上其余 `Leaf` 命中全是 `LiteralLeaf`（同词不同物） |
| `#impl` 重叠检查 | **已落尖** | `src/compile/src/gir/builder_modules.cpp:805` `if (separation == ConditionSeparation::Overlapping)` → `WhenDeclarationOverlap` + `BuildAbort` |
| `#nondeterministic` 标签 | **部分** | 已有：`src/kernel/core/tags.cpp:82` `add("nondeterministic", sem::kNonDeterministic, on);`；**未落**：调用点缺确定版时的诊断 |
| 删 `#reads` | **已落尖** | `readBy` 标识符 0 命中；`#reads` 只剩 `tags.h:167/211/332`、`params.h:170` 等**说明性注释**，机制已删 |
| 只留 `#kernel` | **已落尖（源码侧无需改动）** | `@kernel` 在 `src/`、`scripts/` **各 0**；两处测试是负例（`expect_exit=1` + `InvalidAnnotation` 定到 2:1）；`#op` 与本项无关，照旧 |
| 核心算子 URI 改 `std:op/` | **本周已落尖（12-08 之后落）** | `prelude.cml` 已是 `#op('std:op/add_f')`；裸写 `:op/`（引号内不带 `std:`）在 `src` **0 命中**；守卫 `check-operator-uri-literals` 读数 `372/372` |
| 规则判决"已抽样" | **未核** | `sampled` 在尖上只命中 `builder.h:250` 一句注释（讲合取短路），取不到"判决已抽样"的判据 |
| 环境变量台账 | **已落尖** | `test/tools/check-env-switches.mjs:22` "A `CAMEL_*` site is allowed only by a line of `LEDGER`" ⇒ 台账在 |
| 秩零规则收进一处 | **已落尖** | `type/composite/array.h:270` `inline bool isRankZeroEdge(Type *target, Type *source)`；`rtdata/array.cpp:121` `Array::createRankZero` |
| `fold`/`scan`/`pairwise_fold`/`pairwise_scan` 改名 | **未落** | `prelude.cml:1417` 仍是 `export func reduce::<T>(xs: T[], op: (a: T, b: T) => T, unit: T) => T` ⇒ 改名未做 |

**小项合计（20 项）**：**已落尖 12**（块修饰符与 `atomic`、循环状态、整数细则、`each` 字符串与映射、定长 `append`、轴不收负数、`#impl` 重叠、删 `#reads`、只留 `#kernel`、URI 改 `std:op/`、环境变量台账、秩零一处）；**部分 2**（`constas`/`has_aux`、`#nondeterministic`）；**未落 3**（编译期值封闭集合、`#leaf`、`fold`/`scan` 改名）；**未核 3**（广播的编译期错误、`race` 按 `null`、判决"已抽样"）。⇒ **周末判据"小项全部落地"今天不成立**：还差 3 项未落、3 项没取到判据。

### 中项开工

| 项 | 状态 | 今天的读数 |
|---|---|---|
| 资源纳入类型（区③） | **已落尖** | `type/composite/struct.h:148` "The declaration is written `#resource` … a value of the type is a handle"；`func.h:64` `setResources(const sem::ResourceSignature &)` |
| 计时改库函数 | **未落** | `time.cml` 仍 `#op('time:timed')`（计时还是算子）；`sleep`/`until` 只是语言面的一半 |
| 被动的调试观察 | **未落** | `passive|Passive` 在 `src` 只命中 `tiles/src/compiler.cpp`（无关的 3 处），无任何计划件 |

### 核心层

| 项 | 状态 | 今天的读数 |
|---|---|---|
| SSA 尾巴 | **部分** | `src/compile/src/gir/builder_ssa.cpp` 与 `ssa_env.h` 都在；**四块尾巴的行为读数仍缺**（只核到"文件在"） |
| 图视图读者迁移前半 | **未开始** | `git grep 'view_reader|ViewReaders' -- src` = **0 命中**（`GraphView` 本身 258 命中，迁移面没有动） |
| 规则引擎地基：按根算子建索引与工作表 | **部分（索引这一半本周落了）** | 索引已改为"**键从声明的名字导出**"：`889` 的 `3378c5ff89` + `ab3835aaa6`（最后一条例外 `std:op/idx_arr` 退休）；`src/kernel/core/rule_index.cpp` 与 `camel/core/rule_index.h` 在尖上；表长由 `916` 的 `06dfcd32d3` 钉住。**工作表 / `matches` / 挑选参数 / `apply` / `rewrite<…, at: …>` 今天都还没有**：`worklist` 在 `src` 只是 `program.h:167` 的 GC 遍历 |
| 流的核心按施工规格开工 | **S0 与 S2a 已落尖，S1 部分** | `lane-streams` 核对：`builder_linearity.cpp`、三个 `StreamViolation*` 符号、三条诊断、`tee` 全套在 `src` 与 `test/plans` **0 命中**，`streamReadOnce` 在 `captures.cpp:35`；S2a 由 `205c7103ea` 落（24 文件 `+117/−489`）。读数：`20261211_115308_57092_ldwx` ⇒ `feat/compile/stream` **total 154 / pass 109 / fail 0 / skip 45 / 未选 45 (jit,nvm,prl)**；第 9 条单点 `20261211_120224_53000_mu5l` pass。S1 只有 `nvm/nodevm.cpp:492 run(NodeWalk&)`、`:890 WalkAnswer::Yielded`，FramePool 与 GC 骨架未验 |
| `.cmc` 读回 | **部分** | `src/compile/src/cache/unit_cache.cpp:203` `UnitCacheReading readUnitCache(`、`:200` `__cmc__/<stem>.cmc`；**两处链接层上行依赖（`execPlanOf`、`graphCaller`）未做**，今天仍在 `src/kernel/execute/` |
| 决策者交图编辑最终方案与 `libcamel` 拆分设计 | **设计稿在、待负责人审** | `work/release-0-3-0/libcamel-split-design.cn.md` 已写好（按三块加模块的口径）；`CMakeLists.txt` 今天仍是单个 `add_library(libcamel SHARED …)`，拆分未开工（S1/S2 都在第 2 周） |

### 行数（`node scripts/code-size.mjs`，12-11 12:10）

- **core 310.5k 代码行**（参照 12–15 万），与决策者读到的一致。
- **本周增减：+8.5k**。排期页 12-07 记的基线是"核心现约 30.2 万行"（本页 :23 与 :115 两处同数），今天同一把尺子读 **310.5k** ⇒ **+8.5k（+2.8%）**。**方向与排期相反**：本周做的是稳定、清小项、开三条大线，删的那部分（流 S0 的 `−2520`、`teed`、线性检查、`#reads`、`@kernel` 机制等）**没有抵消新增**。
- 五个超参照的区（今天原文）：`compile 54.4k`（参照 15–20k）、`kernel 105.5k`（30–40k）、`backends 45.8k`（30–35k）、`transform 23.8k`（6–8k）、`libraries 66.7k`（30–35k）。
- **读数纪律**：这是一次快照，没有配对的 12-07 同尺读数，所以"本周 +8.5k"是"今天 vs 页上基线"两个数相减；要月内趋势得从明天起每天记一次。

### 本节没做到的地方

- 小项里 **3 处没取到判据**（广播的编译期错误、`race` 按 `null` 不算赢、规则判决"已抽样"）：不是"未落"，是"本轮只读整理没有一条能从现尖直接读出来的判据"，卡在"判据要找哪条用例"上。要定这三项，得点名它们各自的验收用例再读。
- **不派新活**：本节只整理，没有派工、没有开卡、没有动任何车道。

### 更正（12-11 12:40，逐项核对交回之后）

本节上面那张「小项成批（20 项）」表里**有 5 条判错、2 条判重**，逐项核对（只读、0 构建、在现尖 `bd262b4465` 上取 `文件:行`）给出的结论与我原先按关键词 grep 的结论不同。**以下为更正，与上表冲突时以本块为准；根因是我上一版靠"名字 grep 有没有命中"判状态，而这个仓里同一件事常有两种写法、旧名字也会留在注释里。**

| 项 | 我原先写的 | 更正为 | 证据 |
|---|---|---|---|
| 编译期值的封闭集合 | 未落 | **已落尖** | `7985386b11` 加 `src/compile/src/gct/const_value.h`（163 行），头注释原文 "This header is the one place the set is written down"；API `isConstValue` / `notConstValueReason` |
| `#leaf` 改标签模式 | 未落 | **已落尖** | `src/stdlib/tree.cml:31` `export tag leaf on type`；`gct/types.h:150` "The number 2 belonged to the retired shape word `#leaf`"（`d7fddb88ed`/`8462a337ab`） |
| `#nondeterministic` 标签 | 部分 | **已落尖** | `src/kernel/core/tags.cpp:91` 登表 + `NondeterministicImplementationNotGranted 0x000237`（`aa874c9ef1`） |
| `constas` 写任何参数 + `has_aux` | 部分 | **已落尖** | `parser.cpp:1473` "A `constas` parameter may stand at any position in that list"；`constas_argument_shape.cml:3` `func total(constas n: int, x: f32[n])`；`autodiff.cml:18` `has_aux: true`（`33173fd736`） |
| `race` 按 `null` 不算赢 | 未核 | **已落尖** | `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:1` 原话 "the result is the round that hands out a non-null"；另有 `race_early_stop_and_full_walk.cml`、`find_zero_is_a_value.cml:20` |
| 规则判决「已抽样」 | 未核 | **已落尖** | `checkreport.h:10` "The verdict vocabulary is closed and has three words -- `proved`, `refuted`, `sampled`"、`:45` `kVerdictSampled`（`0cc6ab9fa4`） |
| 定长数组 `append` | 已落尖（原写法可疑） | **已落尖**（另一笔证据） | `dbc89b3c57` "var: a written type is the bound its writes fit, kept for an array's shape"；负例 `err_let_fixed_append_result.cml` ⇒ **定长可 append，绑回定长名才是类型错误** |
| 循环状态的类型与标注 | 已落尖 | **未落尖**（**文档先落、语法未落**） | 文档已写 `loop acc: int[] = []`（`docs/language/06:642`、`arrays.cn.md:111`），而语法注释仍是 `loopState : identDef '=' logicalOrExpr`（`parser_expr.cpp:1602`）、`parseIdentDef` 只 `expectName`（`parser.cpp:1373`）、`git grep 'loop acc:' -- test` **0 命中** ⇒ 详见新卡 `C-1210-944` |
| `fold`/`scan`/`pairwise*` 改名 | 未落 | **未落（而且改过又撤回）** | `cc71d3f4d7` 曾改成 `pairwise_fold`，同一尖上 `15fa0660c5` 又改回 `export func reduce::<T>(xs, op, unit)`；现旧名在 `src`+`test` **0 命中**、`tree_reduce` 仍在 `tree.cml:69`；**只有文档（24 个文件）写新名** ⇒ 树与文档对着写，谁为准要负责人定，不是车道能裁的 |

**更正后的合计（20 项）**：已落尖 **17**（原写 12）；未落 **1**（`fold`/`scan` 改名，且是"改过又撤回"）；未落但文档先行 **1**（循环状态标注）；查不清 **1**（广播的编译期错误：`src` 里搜不到这条检查的任何符号，`DimensionMismatch` 在 `compile` 侧只有 3 处、都是字面量长度与命名维绑定；而 `properties.cn.md:101` 仍写"形状编译期已知时是编译错误" ⇒ 规格与树不一致，按"未落 + 规格待核"记）。另有「秩零规则收进一处」**查不清**（"一处"指哪一处没有规范句可对照：至少三个助手 `ArrayType::rankZeroType`、`rankZeroElementOf`、`isRankZeroEdge`）。

**根因（写给我自己）**：这一版原来用"名字在尖上有没有命中"判状态，于是——① 改了名字的（`#leaf`、`#nondeterministic`、`constas`）被当成没做；② 撤回了改名的（`reduce`）被当成没做（其实做了一半又撤回，是另一种状态）；③ 同一机制有两种写法的（`Device<T>` vs `#resource`）按一个词判会判错。**判状态的正确口径是"读实现与用例"，不是"数命中"。**


- **补（12-11 12:40 后）**：上块说“查不清 1”的那两条，现在只剩一条。第 19 项「秩零规则收进一处」经只读核查判 **已落**——“一处”就在类型层 `src/kernel/include/camel/core/type/composite/array.h`：`rankZeroType()`（`:148`）是唯一判定、`isRankZeroEdge()`（`:270`）是唯一拼法，`rankZeroElementOf` 与 `hasRankZeroPosition` 都只是读者；`builder_helpers.h:1391-1395` 的文档自己写着 “The rule itself is stated once, in the type layer”；引入这一处的是 `651901d2ac`，已在尖上；`src/stdlib` 里按 `rankZero` 与 `at.empty()` 两式扫，已 **0 命中**（`C-1206-491` 的症状源不在）。另：`weeks.cn.md:42` 把现状记成两处（`array.h:270` 与 `rtdata/array.cpp:121`），核过是**同一规则的两个层面**（编译期“哪条边插取元素”对运行期“值存成零维数组”，`createRankZero` 不重判形状）⇒ 记录页要把“两层”写清，不是记错。⇒ **剩下的“查不清”只有“广播的编译期错误”一条**（规格 `properties.cn.md:101` 说编译期该报，树里搜不到那条检查的任何符号）。

## 12-18 车道排期与依赖（`D-1218-36` 后）

- **until 格**：前半（单钟、Context 所有的 `ArrivalTable`、`WaitId`/`registerWait`/`forget`、D2 钩子、虚拟钟、nvm/prl `clock=virtual`、表 API 判据）在 `lane-exec-unify`。**PRL 的 Wait 不做另走法**，挂 **`lane-prl-each` 的 P3/P4** 之后（可恢复激活在单字节码走法上：状态是 pc+帧，Wait 让出、到点投回（帧, pc）；登记/forget/取消/根规则留用）；改法页 `internal/work/release-0-3-0/weeks.cn.md` §until`。
- **`ticks`**（`C-1216-191`）、**`with_timeout`**（`C-1216-192`）立卡，紧接 until 前半落点派；旧 ticks 枝不在，commit 已存档 tag `archive/release-0-3-0-clock-stream-planned-instants-831968a22c`，先摘可用；`with_timeout` 旧卡判据的 `race` 写法与 S3b 删 `race`（Q8：`(each arrived …)->first` 取完成首）冲突，默认用等价完成取首写法。
- **流的核心**：S6 在 `lane-streams`；S3b（删 `find`/`race`、`EachJoin::First/Fastest`）在 `lane-stream-s3-fuse`；S4 尾（`fuse_through_call` 真加；`fuse_chain`/`fuse_take_effects` 按 `D-1218-37` 以流交付的 `loop` 链写；`fuse_not_applied` 加 prelude EACH 链；读数同改）在 `lane-stream-type`；S8 JIT 收口（消费者图、计数断言、代价复测）在 `lane-loop-delivery`（另开一格）；S7 等 Q6；`ExecLoop::Join::First/Fastest` 进 P6 删除清单（`D-1218-37`）。
- **libcamel 拆分**：S1–S4 已落（S4 `504ed694f0`，12-18 22:55；310 复读 PASS）；S5a/S5b 在尖；S6 只读审计中；S7/S8 未开（旧注：S4 施工在 `lane-on-place`（模块静态库、静态登记入口与 `.cmo` 拒绝、小宿主与链接读数）。默认（`D-1218-38` 认前三条）：`camel_module_abi.cpp` 只进 `.cmo`（不进模块静态库）；静态库名 `camel-module-<name>-static`（Unix `libcamel-module-<name>.a`）；静态登记入口 `registerStaticModule` 复用 `Context::acceptModule`；同一次构建即 ABI 匹配；宿主调 `camel_install_kernel` + `camel_install_builtin` + 五模块入口（不调 `camel_install_std`；设计页 455 行随 S4 枝改准）；**静态/动态是本次运行的 Context 的属性**（宿主建 Context 时带"模块只来自静态登记"一项；`loadCmoModule`/`loadModuleFrom`/`importModule` 从 Context 读它、静态下拒 `.cmo` 给具名诊断；**不设进程级标记**，`D-1218-38` 推翻 `camel_mark_static_form` 默认）；`onnx`/`foldLoopOf` 先链接读数再定是否拆对象；≤4 次构建（Release/Debug/profile + 至多 1 次复核）；S5–S8 待 S4。S4–S8 只读审计交回（`lane-on-place`，13:20）：S4 未落、S5–S8 未开始；10 条设计与尖端冲突/陈旧句见 `history.md`；设计页 451/455/4.3 在 S4 枝改准。
- **`.cmc`**：A（链接核心）在 `lane-rule-engine-b`；后两刀依次为（B）体格式 v2 顶层段+接口字节、（C）读键+builder 跳过命中 → `unitBodyLoadable()` 为真；A 落接着派；D4 记已知缺口：带函数值/对象常量的单元不可缓存。
- **语言清单（`D-1218-39`）**：缺的 7 项全在 0.3.0，按依赖次第派：**#51 动作规则**（rule-engine 第 8 步；`lane-kernel-tidy`，树枝 `lane/rule-engine-action-rules`）→ **#5 流 `merge`**（接流核心）→ L 件 **#47→#10→#26→#22→#48**，随车道空出；摊开尾项（范围/字符串/开区间，等 #34）与 `pick-join` §6 两遍排对应前置之后；卡 C-1216-196..204。口径（`D-1218-39`）：#3 首轮 `null` 算（取最先完成轮；`first` 取第一个元素不按值特判）；#4/#3 文档收口小批（`lane-misc`）；#50 更宽 9.11 不在本轮；#48 陈旧注释随刀改、python 链 compiler 属 #48。已落 3（#3 `first_of`、#31 IEEE、#50 语句块）；#4 已取消。
- **图视图读者 (f)**：`C-1210-988` 的 6 行里 5 行早已迁、第 6 行 `graph_runtime_support.cpp` 批 1 `63b397b93a`；陈旧行删 6 条后 knownOutside 8→2；刀 2a = compile-gir 3 文件（33 臂）、刀 2b = stdlib 4 文件（84 臂，等 P1/until 落批）。
