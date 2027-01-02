> 本页并入旧页 `2026-12-07-daily-review.cn.md`、`2026-12-08-daily-review.cn.md`、`2026-12-09-daily-review.cn.md`、`2026-12-10-daily-review.cn.md`（旧名保留，供检索）。

**原文页与行数**：`plans/2026-12-07-daily-review.cn.md`（31 行，其中正文 30 行） + `plans/2026-12-08-daily-review.cn.md`（56 行，其中正文 55 行） + `plans/2026-12-09-daily-review.cn.md`（47 行，其中正文 46 行） + `plans/2026-12-10-daily-review.cn.md`（37 行，其中正文 36 行） = 171 行；本页 189 行 = 各旧页正文照搬 167 行 + 结构 22 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 每日代码审查

## 12-07 每日代码审查 —— 旧页 `plans/2026-12-07-daily-review.cn.md`（31 行，下文原文照搬）
12-07 的一轮：尖与过去 24 小时的范围写在这一节里。


范围：integration 过去 24 小时的非合并提交（`src/` 下 67 笔，另含 `scripts/`、`internal/tools/` 的工具改动），行号在 integration `22c43cce0e` 上。三个只读子代理分审内核与编译器、`std` 执行器、各库与工具，只给标准不给结论；下面每条标明"已核"（决策者读到代码行确认）或"车道先核"（审查报告可信，但要施工车道先复现或比对再改）。底稿在审查子代理的报告里，不进仓库。

## 交协调者：代码

| 编号 | 状态 | 位置 | 问题 | 改法 |
|---|---|---|---|---|
| R1 | 已核 | `src/kernel/graph/region_kind_table.h:39`；读者 `src/kernel/graph/chain_place.h:29`、`:55` | 合成一张表时把 `GCRegionKind::Inline` 映成 `RegionKind::Root`，旧的两个适配器都映成 `Inline`。`chain_place.h` 两处按 `RegionKind::Inline` 判"内联进来的代码"，现在恒假，同步链在内联代码周围的放置变了 | 表里 `Inline` 映 `Inline`；表的每一行加编译期断言；补一条用例钉住"内联进来的代码里的同步链位置" |
| R2 | 已核 | `src/compile/src/gir/builder_control.cpp:2545-2550`（推导式建成 `EACH`）；被删的回退在 `aee19a69e4` | 原则 5.x（`principles.cn.md:222-223`）：推导式是按下标顺序的 `LOOP`，把各轮不冲突的 `LOOP` 改写成 `EACH` 是遍里的一条优化。今天前端仍把推导式建成 `EACH`，原先"各轮有写就降回有序循环"的回退随无序标志一起删了，带写的推导式现在各轮无序 | 前端把推导式建成 `LOOP`；`LOOP` 改写成 `EACH` 只在 `std::opt` 的一个遍里做（各轮足迹不冲突时）。这样 `EACH` 只来自 `each`/`find`/`race` 与遍，与 `aee19a69e4`"EACH 只说各轮无序"一致。随之核 `buildCollectedLoop`、`eachRoundsConflict` 还有没有调用（`builder_control.cpp#buildCollectedLoop` 今天仍被 EACH 那条路调用一处，是否可达是另一张卡），改正 `graph.h` 里 `GCEachRef::reserved1`、`node_kind.h`、`eachJoinOf` 周围已不实的注释。用例：推导式体里打印，输出按下标顺序 |
| R3 | 车道先核 | `src/kernel/runtime/graph.cpp:2093-2128`（`3449ce3549` 之后的 `carriesOrdering`） | 合进表后 `Gate` 由"有同步输入才算"变成恒真，`Each` 由"按事实层判"变成恒假；提交说是纯重构 | 列出每种节点改前改后的答案；两个读者若确实要不同答案，表里显式写两列；否则说明新答案为什么对并配用例。`Each` 的答案随 R2 一起定 |
| R4 | 已核 | `src/kernel/core/error/runtime.cpp:252-275`，`:265` | 可隔离故障的名单里有 `MaxRecursionDepthExceeded`；原则 3.9（`principles.cn.md:281`）"资源极限不转换"。名单按诊断码逐个列，新增诊断默认不可隔离 | 去掉递归过深；"能否在 `try` 出口变成错误值"改成诊断声明上的一个性质，不在这里列名单。并入"故障是值"那条车道的设计说明（D-1207-16） |
| R5 | 已核 | `src/stdlib/std/cml/cml.cpp:3929` | `if (false)` 包着一整段旧逻辑 | 删掉这一段 |
| R6 | 已核 | `src/stdlib/std/cpp/include/camel/standalone/format.h:239`、`:246`、`:766` | 解释器的 `print`/`println` 已是 `=> void`（`prelude.cml:845`），转译出的程序仍 `return first`；`debug::print`（`debug.cml:32`，`=> T`）在 `std::cpp` 里没有对应规则 | 转译一侧与 `prelude` 同一签名；补 `debug::print` 的转译规则；cppexec 加一条 |
| R7 | 车道先核 | `std/prl` 的 `eachIteratedArray` 类型检查；`loop_frame.h`、`loop_driver.h` | 同一项检查只有 `prl` 有 | 挪到执行计划或共用的循环驱动里，四个执行器同一处 |
| R8 | 车道先核 | 步长为 0 的判定与消息（审查报告列了四处），故障名误写成 `to_array` | 第二份真相 | 收成一个判定与一条消息，故障名改对 |
| R9 | 车道先核 | 资源签名参数的排序比较器（七份）；`runtime/node_kind.h` 与 `graph/node_kind_table.h` 两张种类表各写一遍"拥有哪些区域" | 第二份真相 | 比较器收成一个；两张种类表随图视图迁移合成一张 |

`faultAmongInputs` 把错误值当故障、`try` 出口标志无人读取，已在 D-1207-16 处理；秩零修复只认 `f32`/`f64`，已在 D-1207-27 处理。

## 交协调者：工具

| 编号 | 状态 | 位置 | 问题 | 改法 |
|---|---|---|---|---|
| T1 | 已核 | `internal/tools/token-pool/pool.mjs:57`、`internal/tools/camel-remote.ps1:5062`、`:5354`，以及 `camel-run.sh` 一处 | 票池大小"核数减 2"四份实现，下限与回退不同 | 只在 `pool.mjs` 算一次，其余处读它的结果 |
| T2 | 车道先核 | `internal/tools/camel-remote.ps1:4013`、`:4036` | GPU 观察段在运行器之外用 `awk` 按缩进读 `meta.json`，并按几句英文和子串名单判时序失败与拒绝，等于第二次解析运行器输出 | 改读运行器的结构化判决 |
| T3 | 车道先核 | `known-reds.mjs` | 读不到计划文件时返回 `null`，整张红表都可豁免；另有死分支，发现逻辑与 `merge-batch` 重复 | 读不到就报错退非零；发现逻辑共用一份 |
| T4 | 车道先核 | `check-node-kinds`、`check-diagnostic-ownership` | 两个新检查没接进任何门禁 | 接进快层门禁，或删掉 |
| T5 | 车道先核 | `merge-batch.mjs` 的 `stagingRemote` | 配置 JSON 写坏时被吞掉，推送照发而镜像不动 | 读坏就失败 |
| T6 | 车道先核 | `camel-remote.ps1:6857`、`camel-run.sh:132`、`:313`、`perf-gate.mjs:92` | 注释里有日期与派工号 | 只写做什么、为什么 |
| T7 | 车道先核 | `scripts/check-doc-snippets.mjs` 的 PENDING | `try` 示例仍标"尚未解析"，`try` 已落地 | 去掉这条豁免，示例照常检查 |

## 每日代码审查（12-08） —— 旧页 `plans/2026-12-08-daily-review.cn.md`（56 行，下文原文照搬）
12-08 的一轮，同日同口径。


范围：`integration` 尖 `4840606351` 之前 24 小时的非合并提交，共 136 笔，按三个领域分审：内核与编译器（46 笔）、`std` 执行器（25 笔）、各库与工具（65 笔）。三个只读子代理只拿到审查标准，没有拿到结论。下面每一条都读到了尖上的代码行。"已核"是决策者读码确认的；"车道先核"是读码看到了形状，但改不改、怎么改要车道先量一次。

## 一、要改的（已核）

1. **"哪些节点拥有控制区"有七份抄本。** 内核的结点种类表已有这个事实（`src/kernel/graph/node_kind_table.h:127` 的 `ownsRegions`），另外还手列了六处：`src/kernel/include/camel/runtime/graph.h:557` 的 `ownsControlRegions`、`src/kernel/runtime/draft_inline.cpp:1934` 的 `nodeOwnsRegions`、`src/compile/src/gir/builder_helpers.h:739` 与 `src/kernel/runtime/graph_edges.cpp:1229` 两份 `nodeStandsForItsRegion`、`src/stdlib/std/cxx/opt/generic/generic.cpp:1515`（另加 `Gate`）、`src/stdlib/tiles/src/recursive_residency.cpp:43` 与 `resident_capture.cpp:63`。`EACH` 进来时每一处都要补一次，`530ab2e3e5` 与 `e0fb92d729` 就是这样逐处补的。改法：`ownsControlRegions` 从种类表读 `ownsRegions`，其余各处调它；`nodeStandsForItsRegion` 只留内核一份，编译器调内核的。
2. **原子区的放置规则写了但不问，而且有两种"在 each 体内"的走法。** `src/kernel/include/camel/runtime/resources.h:700-714` 自己写明：内联遍复制一个轮体时把区树压平了，`Atomic` 区落到 each 体外，所以提交不问 `atomicPlacementViolation`，"内联遍的缺陷，在这里点名"。另有 `src/kernel/runtime/atomic_region.cpp:98` 与 `resources.cpp` 的 `nodeInEachFamilyBody` 两种走法，对条件区的回答不同。改法：内联遍复制时保住区树（`Atomic` 区仍是复制出来的 each 体的子区），然后提交问这条规则；两种走法并成一种。**车道先核**：`std::prl` 上 `atomic.block_runs_the_same` 的崩溃（已由 `7b99b8d7f1` 收口，崩溃的差别"只剩原子区这一个变量"），先查它与这处压平有没有关系。
3. **读不到当成通过。** `test/tools/unit-cache-readback.test.mjs:33-35` 找不到二进制就打印"nothing measured"并以 0 退出；`test/tools/e9diff/e9diff.py:657-664` 没有基线可比时同样返回 0，只在一个字段里说"not read"。改法：读不到就非零退出，或者报明确的"未读"状态，调用方不靠读字段才知道没判。
4. **一条永远不会失败的自检。** `internal/tools/clean-readings.mjs:324` 的断言是 `plan.keep ? … : true`，而计划对象里没有 `keep`，这一条恒为真。改成读 `plan.kept`。同一工具判"正在写"只看目录自身的修改时间，嵌在 `late/`、`plan/` 里的写入不会动它；按"先判活再删"的规矩补上。
5. **层的次序两份。** `scripts/check-layer-symbols.mjs:30` 自己写了一份 `LAYERS`，`scripts/check-layer-includes.mjs:65` 已经导出了同一份。改成导入。
6. **存储种类的名字表还在 `std` 一侧。** `scripts/home-ownership.json` 把 `src/stdlib/graph/nodekind.cpp` 列为"已知在外、迁移待定"，理由写的就是"名字表是枚举旁边的第二份真相"。内核的种类表已经有名字，删掉 `std` 这份、改读内核的。另：守卫在构建机上取到真数、按新量法重取基线以后，`check-node-kind-switch.mjs:323` 那个只为对上旧基线而留的"可比组"去掉，只报全体。
7. **"重复的区"手列四种。** `src/stdlib/std/exec/graph_runtime_support.cpp:394` 手列 `LoopBody/LoopCond/EachBody/EachCond`。在 `graph.h` 的 `isControlRegionKind` 旁边加一个 `isRepetitionRegionKind`，这里调它。
8. **过程痕迹。**
   - `src/compile/src/gir/builder_control.cpp:2755-2760` 写着"负责人的裁定……未定清单第 27 条"和"今天""到那时"；
   - `src/stdlib/std/exec/include/camel/execute/stream_runtime.h:20-23` 与 `src/stdlib/std/nvm/nodevm.cpp:344-350`、`:879` 写"today""yet"、引用 `streams-core-spec 180` 与 `D6`；
   - `internal/tools/camel-oversight/rules.js:710` 的提醒正文带派工号；
   - `src/stdlib/rewrite/fact.h:42` 写"outside this change's pen"；
   - `src/stdlib/autodiff/pullback.cpp:279`、`:4251` 写"used to be"；
   - `test/tools/e9diff/e9diff.py` 带日期；
   - `scripts/lib/child-process.mjs:5` 带角色词，是决策者自己写的，这一笔已改。

   改法：注释只写代码是什么，删去裁定出处、计划与历史。**车道先核**：这些行为什么没有被过程痕迹检查拦下（`owners'`、单独的 `D6`、"today"），补进检查的词表。
9. **开发槽数写了两份，页面还是旧数。** `internal/tools/camel-oversight/client.js:180` 是 `lanes.devSlots || 15`，规则里的上限是另一份，`README.md:25` 还写着 8。改成只读上限那一份，页面一并改。归决策者（插件）。
10. **令牌池删了，字段还在。** `scripts/lib/run-limited.mjs:82-85` 把 `tokenWaitSeconds` 等留成常量"给还在读的调用方"。字段与读它的地方一起删。

## 二、车道先核

- `src/kernel/runtime/draft_inline.cpp:1415`：区表走了 64 步或找不到主人，都答"无出口"，内联于是静默放弃。区表坏了是不变量被破坏，先查它该不该是故障而不是"不能内联"。
- `src/stdlib/std/builtin/operators/struct.cpp:289` 与 `src/stdlib/std/cpp/include/camel/standalone/record.h:33` 各有一份 `requireMovingStep`；`std::cpp` 的 `operator_rules.cpp:329` 与 `standalone/format.h` 另写了一份 `debug::print` 的格式。拆库设计里生成的程序用内核的值；先查独立运行时能不能直接调那一份实现，能就删抄本。
- `src/stdlib/tiles/src/placement.cpp:72` 按事实的写法与字符串 `"gpu"` 比来判"在不在设备上"。先查别的设备词是否会落到主机一侧。
- `7f2a4a0fe8` 撤回了派生形式的 `each` 下降，原因（草稿让循环的结点不连续）没修。先查有没有卡在跟，没有就开。
- `yield` 目前只有 `std::nvm` 认。前端开始建生产者时，其余执行器要明确拒绝，不能各按各的跑（流的 S2）。

## 三、决策者自己的（插件与钩子）

- `internal/tools/camel-oversight/measure.js:114`、`:137`：读卡表时手列了要复制的两个模块，"哪些是后端"又用正则重读了一遍 `test/vars.toml`，与 `run-tests.mjs` 的 `isBackEndName` 是两份。改成共用一个函数。
- "规矩测试只改导入不算改规矩"在推送钩子（shell）与插件（JS）里各判一次。改成一个脚本判，两边都调它。

## 四、看过、不算缺陷

- `33bc5fdc5a` 删掉了"each 体里写共享资源就拒"：原则 3.3"竞争只出现在程序声明的地方……只有 `each`、`find`、`race` 放弃了不同轮之间的先后"，这是照原则办。
- GPU 观测行用例外表管、晋级比较跳过 `gpu` 类（`a7dab6f905`、`cc3a8695e6`）：照 `standing-rulings.cn.md` 第 24 条。
- 批带来的新守卫按它自带的基线行量（`1ff9a67291`）：同一次推送就把基线降到读数，不留余量。
- 合并工具的 `--records-branch` 与按到达类别重合（`aeb3eec173`、`ef86aab301`）：按设计。
- `std::prl` 遇到原子区不走块并行（`7b99b8d7f1`）：已知的过渡收口，正式修法是单一路径那张卡。
- `camel_pass_applier.cpp:156` 的断言：守的是不变量，不是用户能触发的错误。

## 五、两样每日读数

- **存储种类 switch 的棘轮：今天读不出。** 工作站缺第三方头文件，读不全；构建机上改用编译器自己的语法树导出，还在做；"读不全就报读不到"和"进守卫名单"两笔也还没进尖。基线表里旧量法留下的那一行（333）没有守卫在读，已由换底的一条车道删掉；新读法落地后，守卫进名单的同一笔带上构建机上取的第一份真数作基线行，此后才有逐日可比。
- **认领红是否合成一处：已合成一处。** 晋级工具里已没有 `--reds` 登记通道（`--accept-missing` 是"有意删掉的用例"，是另一件事）；记录里旧的"接受红"字段已无代码写入；晋级与插件都只读卡表。

## 六、交负责人的

无。这一轮没有语义、阶段、语言限制或原则上的改动需要负责人定。

## 每日代码审查（integration 过去 24 小时，尖 `da7742ef95`） —— 旧页 `plans/2026-12-09-daily-review.cn.md`（47 行，下文原文照搬）
12-09 的一轮，尖换成当天那一笔。


范围：340 个非合并提交，按领域三路只读审查（内核与编译器 37、`std` 执行器 22、各库与工具约 100）。标准：第二份真相、按名字的特例、后端各自推导语义、内核加字段、为让检查变绿改语义、短视与绕过、错误值与故障混淆、过程痕迹。

每条标"已核"（读到了所列代码行）或"车道先核"（审查给的是线索，车道修之前先确认）。资源效应系统三处文件在重建期间单写者，凡落在那里的，并进重建对应的步骤，不单独修。

## 一、行为与结构

1. **已核：用户可见的诊断仍叫用户调用已拆掉的入口。** `semantic.cpp:2060` 与 `registry.tsv:725` 的 `RuntimeNotInstalled` 写着 `camel::runtime::install()`；该入口已拆成 `camel::boot()`、`camel_install_kernel()`、`camel_install_std()`。`executor.h:83` 的注释同样。文案改成现在的入口；这条文案在 `registry.tsv` 与 `semantic.cpp` 各存一份，确认后者是由前者生成的，不是手抄。
2. **已核：内核头文件声明了 `std` 的入口。** `src/kernel/include/camel/runtime/install.h:39` 声明 `camel_install_std()`、`:57` 声明 `installStdModuleFactories()`，同一头的注释却说内核不点名 `std`。按拆库设计，这两个声明进 `std` 的公开头，内核的头只留内核自己的入口。
3. **已核：节点种类的名字表仍不止一张。** `src/kernel/graph/include/camel/graph/nodekind.cpp:17` 的 `kNodeKinds` 与 `src/kernel/graph/node_kind_table.h:244` 的 `kStoredKinds` 是两张表；审查还指出 `stored_kind_name.h:34` 有第三张，车道核。另外两张由 `kStoredKinds` 派生，新增种类只改一处。另外，一个 `.cpp` 放在 `include/` 目录下，顺手挪到源文件目录。
4. **已核：构建范围判定在读不到时偏向"不用构建"。** `scripts/lib/build-scope.mjs:83` 读文件失败 `catch { continue }`，`:136` 解析生成物清单失败时 `list = []`。读不到就当没有依赖，会把本该构建的批判成不构建，这是危险的方向。读不到要明说并按"需要构建"处理。
5. **已核：并行调度器仍直接读存储的节点种类。** `src/stdlib/std/prl/taskflow.cpp` 第 974、1152、2671、3131、3143、3209、3227、3484、3591 行读 `->kind ==`，没有改问图视图；其中 2671 行是这一天新写的。对照节点种类 switch 的普查，把这些归到视图读者迁移里。
6. **已核：`exclusive` 的判定范围在一处被收窄。** `src/kernel/runtime/resources.cpp:2940-2969` 的 `eachFamilyPlacement` 遇到臂或循环体就停（`break`），`nodeInEachFamilyBody` 共用它，`:3280` 的 `exclusiveUse` 拿它当判据，于是 `each` 体里 `if` 臂或嵌套循环中对 `exclusive` 资源的访问不再被查。`exclusive` 随资源重建 R3 整体删除，这里不单独修，在 R3 的删除清单里点名。
7. **已核：核心的属性表点名了一个库的专有键。** `src/kernel/core/node_attrs.cpp:540-556` 为 `tangent.pairs`（`transforms` 的键）写了一行，四列都填 `carried`，注释自承"这两条守卫今天都走不到"。属性的去留按"拥有它的模块登记自己那一行"做成一个机制，内核表不点名库的键；注释里的"today"去掉。
8. **车道先核：一条保留规则落在两处。** `98248c09c3`：`program.h` 的 `holders()` 与 `draft_session.cpp:512` 的 `collectDraftSubGraphs(keepDeclarations)` 各自表达"声明是模块根的保留根"，`draftGraphBytes` 的 `keepDeclarations` 默认 `false`，而头文件说预算与发布列表必须同一个值。去掉默认值，由草稿自己回答"我是模块根"。这一笔的标题讲的是 `para` 的两种拼法，混入了无关改动。
9. **车道先核：重写的两个驱动各维护一份候选表。** `writings_driver.cpp` 里贪心驱动的 `candidates` 与饱和驱动的 `byOper` 各自维护跨轮候选，正确性只靠注释里的不变量。由草稿维护一份，两个驱动共用。
10. **车道先核：`nondeterministic` 被拷进两个内核字段。** 已经由模块的 `declarationPermissions` 回答，又拷进 `ImplKernel`、`ImplTemplateKernel` 两个字段并在三处各自计算。不存字段，直接问模块。
11. **车道先核：`#leaf` 改成标签后，泛型绑定被忽略。** `builder_tags.cpp:338` 的 `caseTagAnswer` 里 `(void)bindings;`；静态求值用进程级全局 `typeCaseTagEvaluator()` 加作用域对象。标签模式是负责人定的语义，不动；求值器改成显式传参，绑定要用上。
12. **车道先核：晋级记录的注释前后矛盾。** `c5eb3e77df` 的 `scripts/promote.mjs` 文件头一处说"被信号结束的用例是红、挡发布"，另一处讲超时重跑免责；发布闸是"新增崩溃为 0、新红都有卡"，已有卡的旧崩溃随卡带着发。注释照这一句改，免得读的人以为任何崩溃都挡发布。
13. **车道先核：一个守卫按正则判断 `case` 体里"出现过"某几个调用。** `scripts/check-prl-item-disposition.mjs`：注释里的同样字样或走不到的分支都算"已回答"。改成读结构，或至少剥掉注释再判。
14. **车道先核：自动求导两个变体的名字在同一文件里手写五遍。** `src/stdlib/autodiff/operators.cpp:45、258-335`：`grad_noaux`、`with_grad_noaux` 在算子组、内核表、`declare`、特性循环、资源声明里各写一遍。这一处随 `has_aux` 第三块（一条声明、由编译期值选执行器）一起收掉，`stdlib-reference.mjs` 里为它加的四条免责同时删除。
15. **车道先核：导出器先读存储列再问视图。** `src/stdlib/onnx/exporter.cpp:890-896` 用存储列判"十种存活种类"，再用视图分派，注释还硬写了不存活的编号。改成只问视图。

## 二、过程痕迹（都已核到行，同一笔清掉）

- `src/stdlib/std/prl/taskflow.cpp:2105`："`Call` was the one kind that neither left nor polled"。
- `src/stdlib/std/install.cpp:7`、`src/kernel/include/camel/runtime/install.h:6-7`："S2 of the split design"：施工步骤编号。注释写这个入口装什么、按什么顺序，不写它属于哪一步。
- `scripts/merge-batch.mjs:680、1349、1701`、`test/tools/run-tests.mjs:92、108` 等处的 "used to"；工具审查还列了 `internal/tools/camel-remote.ps1:3644、4792、5192`、`src/stdlib/para.cml:5、14、17`、`src/stdlib/para/module.cpp:5、9、11`、`src/stdlib/onnx/exporter.cpp:2095`、`test/tools/e9diff/e9diff.py`、`scripts/check-e9-full.mjs:22`、`test/tools/selftest/selection-cases.mjs:578`，以及 "iron rule 17" 出现在 `camel-remote.ps1` 与 `check-source-artifacts.mjs` 的注释里。
- 内核侧：`stored_kind_name.h` 与 `oper_shape.h` 的历史叙述、`draft_inline.cpp:2058` 的 "(EACH did)" 与 `:1962` 悬空的注释、`core_facts.cpp:322`、`builder_call.cpp:1604`、`draft_session.cpp:478` 与 `program.h:256` 写入用例名并叙述缺陷经过、`init.h` 约 74 行的测量叙述。
- 注释残骸：`builder_tags.cpp:867`、`tags.h:108/167/211`（`read_by` 已删，说明还在），`context.h:443` 的空分节标题。
- `test/plan-selection.json` 第 2 行的日期与 "It used to widen"。

这么多 "used to" 进了树而过程痕迹检查没拦，说明检查的词表或扫描范围有缺口：查清是哪一条让它们通过，补上，配一例。

## 三、不算缺陷

- `fastvm_stats.cpp:231` 写统计文件失败只在 stderr 打一行、程序退出码不变：这是定好的做法，统计文件不是程序的结果。
- `ExecLoop::bodyPortsOffset` 在执行计划里算一次并存成具名字段：这是四种布局之一，不是第二份真相。
- `declareStdPassCallTraits()` 留在 `globals.cpp`：设计页 S1-7 已写明原因。
- 删掉"没有遍读的标签给警告"：与"不设 `#reads`、遍不声明自己读的标签"的裁定一致。
- `#leaf` 从形状词变成标签：负责人定的语义。

## 四、两样每日读数

- **认领红合成一处：** 成立。卡表 `internal/reports/2026-12-06-promotion-reds-cards.tsv` 是唯一登记处，由 `scripts/lib/known-reds.mjs` 读；晋级命令的 `--reds` 参数已取消，`test/tools/promote.test.mjs:569-572` 断言它被拒。
- **节点种类 switch 的棘轮：** 守卫基线里那一行已删，普查只在构建机上跑。请协调者在当前尖上跑一次，和前一次读数比；涨了按涨的那几处派。第一节第 5 条的 `taskflow.cpp` 读法就在这个普查的范围里。

## 每日代码审查（integration 尖 `76c4d230a1`，过去 24 小时非合并提交中触及 src/scripts/工具的约 185 笔） —— 旧页 `plans/2026-12-10-daily-review.cn.md`（37 行，下文原文照搬）
12-10 的一轮，范围是过去 24 小时的非合并提交。


三路只读审查（内核与编译器 49 笔、`std` 执行器 26 笔、各库与工具约 110 笔），标准同前。"已核"＝读到了尖上所列代码行；"车道先核"＝审查给的是线索，车道修之前先确认。按"在产出处修"处理，每条一张卡，可并入在飞车道。

## A. 要修的（已核）

1. **一次改名提交把检查的加固整块退回**（为让检查变绿改语义）：`15fa0660c5`（核心算子协议改名）对 `scripts/check-prl-item-disposition.mjs` +31/−202，退回了 `07c5eac6d0`"只在代码里认答案、不数注释"的加固并删了它的测试；尖上已无 `codeOnly`。修：恢复 `07c5eac6d0` 的加固与测试（与改名正交），改名需要的那几处在恢复后的版本上重做。
2. **负轴统一没有统一完**（第二份真相）：所有轴参数应过同一个检查函数，尖上仍有各自按"从末尾数"换算的地方：`onnx/lowering.cpp:399、490、647、923`、`onnx/exporter.cpp:5586`，审查另列 `onnx/lowering_grad.cpp:260`、`tiles/compiler.cpp:2427`、`rewrite/module.cpp:2716`；C++ 独立运行时 `standalone/array.h` 有四份 `axisArg < 0` 检查；`cpp/operator_rules.cpp:1295、1372、1485` 按轴的文字 `"0"`/`"-1"` 决定能否翻译。修：库与导出器读轴走内核 `rtdata/axis.h` 的那一个函数；独立运行时（不能链接内核）在 `array.h` 内收成一个函数；规则表不按轴的文字特判，`-1` 那条分支随负轴被拒而删。判据：`git grep -nE "< *0 *\? *[a-zA-Z]+ *\+ *rank" -- src` 只剩那一个函数。
3. **`softmax`/`log_softmax` 用 `axis == -1` 表示"没写轴"**（`tensor_definitions.cml:32、45`）：写出的 `-1` 与省略分不开，而负轴已一律拒绝。修：省略用语言里表达"没有"的方式（`axis: int?` 默认 `null`，或分成两个重载），显式写 `-1` 照全局规则被拒。
4. **核心算子协议判断仍认空协议**（短视与绕过）：`operator_names.h:61-77` 的 `isCoreOperatorUri` 同时接受 `std:` 与 `:`，注释说转换族还写空协议；审查称 `src` 下已无 `":op/` 字面量。车道先 grep 全部空协议写法（含 `":enum/` 与转换族的登记键），改完后删掉 `:` 那一支与"迁移到一半"的注释。
5. **过程痕迹**：`scripts/v1-assert-table.mjs:186、254、265` 含角色词与派工号（它是生成 V1 改写清单的一次性工具：已用完就整个删掉，仍要用就去掉这些字样）；`gen.h:291`、`gen.cpp:519` 的"C24, MG/R8"编号；`program.cpp:1132` 注释里的测量值"measured: 61 of 61"；std 下十几处注释仍写旧拼写 `:op/...`（`standalone/array.h:247、433、628`、`complex.h:46`、`format.h`）。审查报告里其余"原来…/不再…"式措辞（`check-doc-links.mjs`、`pre-push`、`check-operator-uri-literals.mjs`、`generated-files.json`、`x64_backend.cpp:476`、`prl/taskflow.cpp:2905`、`taskflow_frame_pool.cpp:239`）车道逐处判，叙述过程的改成陈述现状。

## B. 要修的（车道先核）

6. **核心协议名字面量约 480 处**（第二份真相）：std 下直接写 `"std:op/..."`，内核已有 `kCoreOperatorProtocol`。先核这些是登记键还是拼接逻辑：登记键就是完整 URI，保持字面量（能被 grep 到）；只有拼接处改用常量。不要为凑一致把键改成运行时拼接。
7. **prl 的 each 分块自己重推"一轮绑定哪些槽"**（`prl/taskflow.cpp` `runEachInBlocks` 的 `boundByRound`，约 2685–2720）：应读 `ExecLoop`/`bindEachRound` 给出的事实，不按槽表布局再推一遍。
8. **`scripts/vjp-parity.mjs` 抄了编译器的规则键表**（6 行对 `forward.cpp` 的 10 行）并写死 `'std:op/'`：改为向编译器要（与参考手册读标签表同一做法），或删掉这个脚本。
9. **`cml.cpp:88` 自造节点种类哨兵 `0xff`**：直接按 `kindOfNode` 的 `optional` 分支，不造哨兵。
10. **`run-tests.mjs` 按输出句子与 `stdlib/<X>.cml` 路径把红记成 `notrun`、`known-reds.mjs` 按 `env-` 前缀认环境条目**（按名字的特例）：先核两处判据各读什么；"库编不过"应由运行器的结构化结果给出，不从输出文本里认。
11. **内核 `bindFunctionCall` 新增只有 onnx 用的 `closureAlreadyBound` 参数**（`67e8cc9420`）：先核是否别的调用者也需要；只有一处用就在 onnx 一侧表达，不给内核接口加单用户的开关。
12. **`GraphDraft` 新增 `moduleRoot_` 标志**（`draft.h:456、1583`，`ebf69f6b1c`，内核加字段）与 **`unit_cache.h:148` 的 `RecordOnly` 恒走路径**（`0fba17cedb`）：先核标志是否可由已有事实推出、`RecordOnly` 是否是留给后续阶段的桥；是桥就在卡上写清何时拆。

## C. 不改（核过，记录）

- `camel_install_builtin()` 是空函数：按 D-1207-499 先建入口，内容随 S1 迁入，卡上有待办。`camel_install_kernel_analysis()` 不是空函数——它经 `detail::installKernelAnalysis()`（`src/kernel/runtime/install.cpp:45-54`）走 `registrations::kernel::installFactKinds()`，已装 6 个框架侧事实种类（`src/kernel/include/camel/registrations.kernel.generated.h:47` `factKindCount() == 6`、`:53-61`）。内核自己定义的那批种类仍在建 store 时才登记（`src/kernel/core/context/context.cpp:375`），`C-1210-794` 要把它们一并挪进安装入口。
- `check-moved-entries` 只报告、exit 0（`4999744999`）：负责人 12-09 定的口径。
- fvm 统计文件写不成的退出码来回两次（`006c97fbf2`→`d3c41fe55b`）：最终按 D-1207-497（观测不改变结果）定稿。
- `time::timed` 的 C++ 翻译改由库函数体生成：随"计时是库函数"那项改的，行为正确；判据数 `rt::now()` 出现次数偏弱，不单独开卡。

## D. 给负责人（不自定）

- **函数类型位置上的 `uses S` 读作"至少 S"**（`func.cpp:588-612`）：一个写 `fs` 的函数值可以传给类型为 `uses var clock` 的形参，经这个形参的调用在类型上只记 `clock`。实现与原则 3.3 的字面一致；经形参的调用是否因此少记资源、排序是否还完整，归资源效应系统整理时一起谈（`internal/work/release-0-3-0/resources-reorg.cn.md`）。

## 每日读数

- 节点种类 switch 的棘轮：检查已改为只读每批改动波及的单元（`--changed-since`），基线文件里没有全树数；合并位把今天每批的 `guard-count-changed` 原文报来，有涨的当轮派。
- 认领红合成一处：成立。`promote.mjs` 的 `--reds` 已删（测试断言它被拒），认领只记在卡表。


## 每日代码审查（integration 尖 `291dbaf77e`，过去 24 小时非合并提交：`src/kernel`、`src/compile` 33 笔，`src/stdlib/std` 36 笔，其余库与工具 113 笔）

三个只读子代理分审，下面每条都读到了尖上的行。"已核"是我读到行确认的，"车道先核"是要车道读一遍再动手的。

### A. 要修的（已核）

1. **故障边界在每个执行器里各写一遍。** `exitBehavior() == FaultsBecomeErrors` 在 `src/` 下约二十处：`src/stdlib/std/nvm/nodevm.cpp:853`、`:967`，`src/stdlib/std/fvm/fastvm.cpp:1326`、`:1428`、`:1737`、`:1747`、`:1795`，`src/stdlib/std/fvm/gotovm.cpp:632`、`:718`、`:770`，`src/stdlib/std/prl/taskflow.cpp:3618`，`src/stdlib/std/macro/eval.cpp:1142`，`src/stdlib/std/exec/exec_plan.cpp:2185`、`:2194`，`src/stdlib/std/fvm/jit/backend/x64/x64_backend.cpp:1486`，`src/stdlib/onnx/exporter.cpp:787`，`src/stdlib/std/cxx/opt/inline/engine.cpp:1198`，`src/kernel/runtime/draft_inline.cpp:2362`，`src/kernel/runtime/graph_edges.cpp:415`、`:1161`。nvm 的 CALL 与 FUNC 两臂（`nodevm.cpp:851-880`、`:964-990`）各自写"立隔离底、开作用域、调用、装箱或把故障变错误值"，其余执行器又各写一遍，细节已经不一致（nvm 只在 `dataIndex != 0` 时装箱）。改法：内核 `src/kernel/execute/fault_isolation.cpp` 已有 `exitValueType`、`wrapExitResult`、`faultToExitError` 三块，再加一个"跨边界调用"的函数，把立底、作用域、调用、装箱这一整段收进去，每个执行器的调用臂只调它；"这次调用是否跨边界"由执行计划算一次记在调用项上，执行器读那一位，不再各自问 `exitBehavior()`。`graph_edges.cpp` 两处类型豁免改问同一个"出口交出的类型"。
2. **切片"界限为空"在四五处各判一遍。** `src/stdlib/std/builtin/operators/struct.cpp:393`（运行时）、`src/stdlib/std/builtin/modules/globals.cpp:379`（类型规则）与 `:600`、`src/stdlib/std/cpp/operator_rules.cpp`（`slice_sub` 的 `bound`）、`src/stdlib/onnx/lowering.cpp:454`（`boundLeftOut`）。改法：一个由类型回答"这个界限是不是空"的函数（静态与运行时同一条），读者都调它。
3. **`__idx__` 按内部名字判，散在编译器六处。** `src/compile/src/gir/builder_call.cpp:1459`，`src/compile/src/gir/builder_control.cpp:2735`、`:3269`、`:3320`，`src/compile/src/gir/builder_operator_writes.cpp:224`，`src/compile/src/gir/builder_helpers.h:137`。改法：一个"这是不是取下标"的判定，按算子组的身份问（`src/kernel/core/operator_names.cpp:39` 那张表是名字的唯一来源），其余五处调它。
4. **帧字节数的式子有第三份。** `src/kernel/include/camel/core/context/frame.h:752` 的 `frameBytesOf` 与 `src/kernel/runtime/graph.cpp:3042` 的 `GCGraph::frameSize()`、`src/kernel/include/camel/runtime/draft.h:547` 的 `GraphDraft::frameSize()` 是同一个式子，注释自己说"answer this same expression"。改法：留一处，另两处调它。
5. **一个没人能写的变换还占着注册，注释说"等以后删"。** `src/stdlib/std/builtin/executors/builtin.cpp:858-863` 与 `src/stdlib/std/builtin/operators/tagged.cpp:287-296`（`kAttemptTransformUri`、`resolveAttemptTransformType`、`attemptFunctionType`）。改法：现在连同类型规则一起删。
6. **`wrapExitResult` 对"不会发生"的情形静默放行。** `src/kernel/execute/fault_isolation.cpp:98-103`：`valueType == nullptr` 时原样返回，注释说这种情形不会出现。改法：写成 `GUARD`，不变量破了就停。
7. **合并工具按原因字符串过滤。** `scripts/merge-batch.mjs:1883` 写入 `'already in the tip'`，`:1960` 按这句话过滤。改法：跳过项带一个种类字段，按种类过滤。工具归决策者，我来改。
8. **慢层红表工具又写了第二份。** `scripts/slow-reds.mjs:291` 仍自己推 class（`redClass` 成了死导入），`:112` 的文件名正则与 `scripts/lib/known-reds.mjs:127-129` 各一份，`:88` 起按计划名写死族清单，另写死机器路径。工具归决策者，已在改。

### B. 要修的（车道先核）

1. `src/kernel/runtime/resources.cpp:3312` 返回 `PassExclusiveOutsideAtomic`，而为它加的断言和例子被撤回、理由是"这条路径不记录诊断"：核清它到底记不记；不记就让它记，或连诊断一起删，不留一条摸不到的诊断。
2. `src/compile/src/gir/builder_atomic.cpp:203` 新加 `!nodeIsCurrent(value)`：块的值表里留着遍已放掉的节点句柄。核清句柄为什么会过期，修在表的维护处，而不是读处跳过。
3. `src/kernel/include/camel/runtime/graph_id.h:44` 的 `isGeneratedGraphName` 按名字里的 `__g_<数字>__` 判图是不是编译器起的名：这应是图的一个性质，不是名字的形状。
4. `src/stdlib/std/profile/profile.cpp:105`、`:111`、`:119` 与 `:329`：遍名 `"std::profile"` 与参数名 `"opstats"` 写成字面量，三处各写一遍。
5. 两条 prl 用例的期望放宽为"块路径或线性路径二选一"（`c6768b39ec`）：核清哪一条路是该走的，期望只认那一条。
6. 执行计划的 `valueReadAt` 以 0 为哨兵、旧式子作回退并存（`c10273195c`）：核清回退还走不走得到，走不到就删。
7. `entryResultType` 把"图丢了类型"答成"无输出"（`9c55f790b7`）：核清成因。
8. `scripts/diagnostics-catalog.mjs:1767` 的 `PINNED_COVERAGE_RECORDED` 手写钉死、一天里在 10 与 11 之间改过几次：改成脚本算出来。
9. `guard-count:` 那一行在十余个脚本里各自拼、读方另有解析正则：收成一个打印函数一个读函数。

### C. 看过，不改或已在办

- 规则键的例外表与拼写兜底（`src/kernel/core/forward.cpp:32-60`、`:129`）：833 第二笔在做。
- `camel_install_builtin()` 是空的（`src/kernel/runtime/install.cpp:87`）：844 正在把内建搬进去。
- `src/compile/src/cache/unit_body.cpp:283` 的 `unitBodyLoadable()` 恒为假：模块缓存读函数体那一支还没接上，按 737 那张卡接，不另立。
- `fault_isolation` 那几个函数"没有调用方"：不成立，`src/stdlib/std/builtin/operators/tagged.cpp:291-296` 在用（随 A5 一起删）。
- 一批守卫登记为只报告：与"现阶段不到处加关卡"一致，不改；只是理由那句写成了过程话，随手改成现在的规则。
- 超时余量"只记录不判"：与"构建机上不取计时读数、不按负载判"一致，不改。

### D. 过程痕迹（同一笔清掉）

`src/kernel/include/camel/core/operator_names.h:64`（"during the move / retired with the move"），`src/compile/include/camel/compile/cache/unit_cache.h:195`、`:232`，`src/kernel/runtime/graph.cpp:676`、`:2381`，`src/stdlib/std/builtin/executors/builtin.cpp:858-861`，`src/stdlib/std/builtin/operators/tagged.cpp:287`，以及注释里的一次性测量数据与"铁律"编号。

### 每日读数

- 节点种类 switch 的棘轮：仍是每批只读改动波及的单元；请协调者贴出今天各批 `guard-count-changed` 的原文，有涨的当轮派。
- 认领红合成一处：成立，`promote.mjs` 不收 `--reds`，认领只在卡表。

## 每日代码审查（integration 尖 `a808653805`，过去 24 小时非合并提交约 90 笔）

### A. 要修的（已核到行）

1. **流的第二种编码又活了**：`src/stdlib/std/exec/include/camel/execute/loop_frame.h:352-381` 的 `loopBegin` 用 `dynamic_cast<::Stream *>` 加 `NullSlot` 判断，在配方与"函数值逐次调用"两种编码之间分派，`stream_value_pull.h:39` 新加 `CalledStreamActivity` 实现后者；`src/stdlib/std/install.cpp:63-70` 只由参考执行器装拉取者，快速虚拟机与 JIT 共用这一个全局槽。与 D-1207-947 裁定的方向 (A)"流只有配方一种编码"相反。改法：生产函数值编码的地方改交配方，删掉 `CalledStreamActivity`、`setStreamValuePull` 与这条分派；区域打开者那个每次循环事件都改写的静态槽（`nodevm.cpp:761`、`gotovm.cpp:420`、`trampoline.cpp:452`）一并改成按运行持有。
2. **范围空间的 `loop` 仍交最终状态**：`0f5385b3cc` 说明里写"范围空间交的是各轮结束时的状态"，于是把 `prelude.cml:1187,1205` 的 `count`、`fold` 去掉 `->last` 去迁就它。`loop` 的值无论什么空间都是序列（12-09 裁定），库不能迁就缺陷。改法：修范围空间交序列，再把两处 `->last` 加回（取代 D-1207-949 第③条的改法）。
3. **`each` 元组头的 `_` 让名字错位**：`src/parse/src/ast/builder_expr.cpp:1629-1633` 只给 `IdentRef` 推名字，`_` 不占位，而 GIR 按位置取元组字段，`each for (_, y) in (a, b)` 里 `y` 会拿到 `a` 的元素；上方注释说"`_` 留空它的位置"，与代码相反。`src/compile/semantic/syntax_index.cpp:746` 同形。补一条用例。
4. **`zip` 不再故障，声明仍写 `panic`**：`prelude.cml:1348`。去掉。
5. **数组、范围、流三份同名库函数**：`map`、`filter`、`fold`/`collect`、`take`、`chunks`、`zip`、`count` 各写了数组版、范围版、流版（`prelude.cml`、`stream.cml`）。目标是一份定义、交付随输入（重复参考页对实现清单第 8 条），S2 之后排上。其中 `chunks` 两版语义已分叉（数组版留下最后不足 k 的一段，流版丢掉），见 D。
6. **同一个空序列守卫贴了五遍**：`rules.cml:539,555,571,587,602`，每处 `start(f)` 算两次；`transpose.cml:1814`、`array.cml:108` 同形。收成一个函数。
7. **死代码与不可达分支**：`inOperandScope_` 只写不读（`builder.h:1604`、`builder.cpp:2283-2286`）；`attachVisibleLoopSequence` 的多状态分支在调用方要求 `declaredStates == 1` 时不可达（随 D-1207-949 第②条一起变活）；`mir_builder.h:682-725` 四个 `emitCallTrampoline*` 无人引用。
8. **注释与代码相反**：`install.cpp:63-69`、`loop_frame.h:364-365` 说打开者由标准库装（那次调用已删）；`growable.h:46` 把命令行选项叫环境变量；`fastvm.h:92` 新的文档注释落在错的字段上；`tensor.cml` 节注释说声明用数值替身，`neg`（:163）已是泛型。

### B. 要修的（车道先核）

- 内联拼接改了调用方自己节点的类型：`draft_inline.cpp:2915-2918` 对 `result.valueExit` 调 `setNodeDataType`，注释说它是"这次拼接做的副本"，而形参那条路可能交回调用方的实参节点；同一修法只在 `entryRoots.empty()` 时跑（:1556），门的回溯走 32 步就静默放弃（:1430）。
- `GraphDraft` 把节点起源存了两份（头部 `origin` 与新的 `boundNodeOrigins_`，`3e0a63fc42`）。
- fvm/JIT 编译遇到含交付循环的图就拒，注释却说"遇到时"；拒后返回空图，`compileAndLinkGraphs` 照链（`compile.cpp:112-131`）。
- `scripts/common.js:22` 的 `componentLibNames` 是手抄的核心库表，同一组改动已让别处改读 `cmake/components.json`。
- `stream.cml:141` 的 `collect` 没有空流守卫，同类都有；`stream.cml:41` 有一处占位的 `case null => head.0`。

### C. 过程痕迹（同一笔清掉）

- `scripts/check-builtin-operator-trait-coverage.mjs` 的数据与失败文案仍要求卡号（`C-YYYY-NNN`、"开卡"），`KNOWN_TWICE` 已空；`test/tools/oversight-items.test.mjs:296`"three batches today"；`collect-out.js:479`、`camel-remote.ps1:6320`、`install_layout.cpp:5-7`、`bytecode_semantics.h:9`、`draft_inline.cpp:2797`、`stream.cml:138-140`、`array.cml:101-106` 的历史叙述。

### D. 交负责人的

- **`chunks` 最后不足 k 的一段留不留**：数组版留、流版丢。流版丢是因为流结束时不能再交一个元素（流的核心规格 Q11，未定）。建议：留（与多数语言一致，也与数组版一致），这要求 Q11 定成"流结束时可以交出最后的状态"；Q11 定之前两版先都按"留"写数组版、流版标待定。

### E. 两样每日读数

- 存储种类 `switch` 棘轮：本机没有编译命令表，读不到；请构建机上跑 `node scripts/check-node-kind-switch.mjs --compile-commands <构建目录>/compile_commands.json`，报今天的数，以后每天记一行。
- 认领红合成一处：本轮未核，随下次。

## 每日代码审查（integration 尖 `690a98e4c1`，过去 24 小时非合并提交：`src/kernel`、`src/compile` 55 笔，`src/stdlib/std` 25 笔，其余库与工具 70 笔）

三个只读子代理分审，只给标准不给结论；下表每条都已在尖上读到行。

### 交协调者：代码

| 编号 | 位置 | 问题 | 改法 |
|---|---|---|---|
| R1 | `src/stdlib/std/exec/include/camel/execute/loop_driver.h:268-282`；`src/stdlib/std/exec/exec_plan.cpp:486-495` | 注释说交出一段（`spreadExit`）的槽不标"只读末项"，但计划设掩码时不看 `spreadExit`，驱动又先走"只读末项"分支：一轮交出的整段数组被当成一格存下，`->last` 读到的是数组而不是末元素，静默错值 | 计划里 `spreadExit` 为真时不设该槽的 `lastOnly`；补一条用例：每轮交出一段、只被 `->last` 读的循环 |
| R2 | `src/stdlib/str.cml:103-108`（`cut`） | 改成对循环值取 `->last` 后，`s` 比 `sep` 短（含空串）时循环零轮，`->last` 抛 `IndexOutOfRange`；`split` 的文档写"空串得一个空片段" | 用 `->last_or<([] as string[], 0, 0)>`；补用例 `split('', ',')`、`split('a', '::')` |
| R3 | `src/stdlib/prelude.cml:1026`（`fold`） | 约束 `is_array::<T[]>()` 恒真，签名改成 `xs: T` 后约束没跟着改，接受任何类型 | 改为 `is_array::<T>() \|\| is_same::<T, Range>()` |
| R4 | `src/compile/src/gir/builder_call.cpp:263-271` | 缺终点区间的拒绝按被调者名字 `to_array`/`len` 判：用户自己的 `len` 也被拒，别名的 `to_array` 放过 | 按解析后的被调者判（读它声明的事实），或挪到算子读两端的那一处 |
| R5 | `src/stdlib/std/cml/cml.cpp:4872-4873` | 区间端点是否缺省按打印出的文本 `"null"` 判 | 判输入节点本身（void 类型的常量），再打印 |
| R6 | `src/kernel/builtin/operators/struct.cpp:304`（`rangeEndValue`）与 `:422`（`sliceBound`） | 逐行同一份读法，注释自己说"与切片边界同一个读者" | 删 `rangeEndValue`，调 `sliceBound` |
| R7 | `src/stdlib/std/nvm/nodevm.cpp:1350`、`fvm/gotovm.cpp:1317`、`prl/taskflow.cpp:1687` | 流配方的捕获放回在三个后端各写一遍，检查不一致：fvm 拒空 `captures`，nvm/prl 跳过检查、留空槽不报 | 收成 `stream_recipe.cpp` 里一个函数，三处调用，检查一致 |
| R8 | `src/kernel/include/camel/runtime/core_facts.h:202` | `switch` 已列全形状后的 `return false;` 走不到，新形状加入时不会被 `-Wswitch` 抓到、会静默答"要整串" | 删掉末尾的 `return` |
| R9 | `exec_plan.cpp:200-201` 与 `core_facts.h:182-202` | 两处各写"不读元素的读者形状"集合，差一个 `LengthOnly` | 在 `oper_shape.h` 给"只问末项或空不空"起一个名字，两处都用它；`readsOnlyTheEndOf` 在其上加 `LengthOnly` |
| R10 | `loop.h:76`（`LoopLayout::spreadExit`）、`exec_plan.cpp:479`、`runtime/loop.cpp:419` | 区域出口种类在区域记录里已有，布局又存一份，两处各读 | 驱动经 `LoopView` 读区域出口，删布局里的副本（定版后） |
| R11 | `exec_plan.cpp:169` 与 `loop_driver.h:257`、`:268`；`loop.h:84`、`:93` | 计划在槽数大于 8 时不出掩码，驱动的 `c < 64` 守卫永假，注释说的"第六十四个"不存在 | 删守卫、改注释，或把上限定成 64 并写在一处 |
| R12 | 注释里的历史叙述：`exec_plan.h:243`、`registry.tsv:36-39`、`:735`、`graph.cpp:680`、`node_roles.cpp:80`、`nodevm.cpp:1519`、`exec_plan.cpp:147-153`、`taskflow.cpp:2742`、`cml.cpp:700-715`；断句：`core_facts.h:165-166`、`registry.tsv:740-741`、`builder_control.cpp:2549-2556` | 写的是过去怎样、哪个读数，不是现在成立什么 | 改成现在成立的规则 |

车道先核（不确定，核清再定）：`prl/taskflow.cpp:2747` 每步都装一次区域开启器（nvm/fvm 每次运行装一次）；`prl/handoff.cpp:151` 与 `taskflow.cpp:923` 同两条事实各判一次；`loop_frame.h:333`、`:508` 由运行期元组类型判"一条流还是几条序列"；`ExecLoop::bodyPortCount`、`hasSpaceCap` 是否该是图的副本——若执行计划本意就是给执行器的无图副本，写一句注释即可。

### 工具（我自己改）

- `internal/tools/camel-remote.ps1:6398` 的构建输入目录清单是 `BUILD_INFO_ROOTS` 的手抄第二份。
- 崩溃信号在 `camel-remote-run.ps1:129` 与 `test/tools/crash-backtrace.mjs` 各一份；core 前缀在 `camel-remote.ps1` 三条命令里重复。
- `scripts/diagnostics-catalog.mjs:1907-1921` 注释说例子"此后保持"，同一笔却去掉了 `--write` 的固定，注释与行为不符。

### 两样每日读数（integration 尖 `3b79ce11a8`）

- 存储种类 `switch` 棘轮：本机仍没有编译命令表，读不到；交协调者在构建机上跑 `node scripts/check-node-kind-switch.mjs --compile-commands <构建目录>/compile_commands.json`，把 `guard-count` 那一行原样记在这里作为基线，之后每天比。
- 认领红已合成一处：卡只从按日期的卡表（`internal/reports/*-promotion-reds-cards.tsv`）读，读者是 `scripts/lib/known-reds.mjs` 与 `scripts/lib/promotion-cards.mjs`；`promote` 的 `--reds` 注册已不存在（`test/tools/promote.test.mjs` 断言它被拒为未知参数）。

## 每日代码审查（integration 尖 `f23f782cda`，过去 24 小时非合并提交：内核与编译器 59 笔，`src/stdlib` 19 笔，工具 27 笔）

三个只读子代理按领域审，只给标准；下面每条标"已核"（我读到了代码行）或"车道先核"。

### 交协调者：代码

1. **已核 —— 工作池会漏唤醒。** `src/stdlib/std/exec/work_pool.cpp:385-393`：工作线程扫队列落空后才加锁读 `epoch_`，推送方是"加锁、`++epoch_`、通知"。推送落在"最后一次扫"与"加锁"之间时，`seen` 已含这次推送，线程带着排队的任务睡下；原来的 500 微秒超时掩盖了它，现在的无条件 `wait` 可以让池停住。注释"a wakeup cannot be missed"不成立。改法：在最后一次扫之前取 `seen`（或加锁后再扫一次队列）。这条可能影响并行读数里的超时与停顿，先修。
2. **已核 —— 一处评审修正被改回了按名字判。** `src/compile/src/gir/builder_call.cpp:263-266`：`callee == "to_array" || callee == "len"`。上一轮评审指出过它（用户自己的 `len` 被拒、别名的 `to_array` 放过），`cd72140b0c` 已改成按解析到的声明判，`8aa7821f6d` 又改回按名字。请车道说明改回的理由；若没有新理由，恢复按声明判。
3. **已核 —— 分配器缺陷报成了可恢复的内存耗尽。** `src/kernel/core/mm/growable.cpp:217-221`：为这次请求定尺寸的段装不下这个块，注释自己说"定尺寸的数错了"，却调 `throwHostExhausted`。这是故障，不是错误值（原则 3.9）：应以内部不变量失败终止，并报出两个尺寸。
4. **已核 —— 链切法与传递约简抄成了两份。** `src/stdlib/std/exec/fork_points.cpp:120-140` 与 `src/stdlib/std/exec/plan_regions.cpp:540-556`：同一段"判全序、做传递约简、切链"逐行两份。提成一个函数，两处都调它。
5. **已核 —— 求导里按名字豁免。** `src/stdlib/autodiff/pullback.cpp:3798`、`:3822-3824`：`uri == "tensor:where"`、`"tensor:shape"`、`"tensor:rank"`、`"tensor:numel"`。改成算子记录上的性质（不可导／只读形状），两处读它。
6. **车道先核 —— 块上的"共享"有两种表示。** `src/kernel/include/camel/core/mm/block.h`：`refCount_` 的符号已是"跨线程共享"（注释引值表示 1.2），`sharedAcrossTasks_` 又是一个独立的布尔，`unique()`/`appendOnlyShared()` 两样都读。请车道核两者能否不一致；若交接处能直接把块置成符号共享态，就删掉布尔。V2 换头时一并定。
7. **车道先核 —— 视图在 `const` 读里改写缓存指针。** `src/kernel/include/camel/core/rtdata/array.h:474-489`：`dataAt() const` 每次都写 `mutable dataPtr_`，多个任务经同一视图读时是对同一字段的并发写；块被移动时还可能读到另一份地址。这与 1157 的形状（视图、`offset=640`、跨任务）相邻，转给 1157 那条车道作候选。
8. **车道先核 —— 计数判定建计划与运行各算一次。** `src/stdlib/std/exec/exec_plan.cpp:2210`（运行时按帧类型 `isCountedType`）与 `:1823`（建计划按节点类型 `valueIsCounted`）。核两者能否不一致；能则以一处为准。
9. **车道先核 —— C++ 翻译规则有名字、形状两条查法。** `src/stdlib/std/cpp/operator_rules.cpp:2109-2119`：先按 URI 查表，查不到再按算子形状查。方向是形状为主、名字表收缩；核同一算子两条路是否给出不同规则。
10. **车道先核 —— 其余：** `2198a057b0` 的 C++ 后端按打印出的 `"in-place"`/`"copied"`/`"undecided"` 分支，应读 `UpdateVerdict` 枚举；`83a288943a` 在 `sizeForFree` 重述各种类的尺寸公式（`sizeForKind` 才是唯一来源）；`062386aa01` 给 `BytesObject` 加的标志位重复了 `block_ != nullptr`；`45a3b17281` 循环驱动每轮从图上查出口种类，计划建表时已推过同一事实；`--loop-state` 的帮助文字（`src/tools/camel-cli/config.cpp:870`、`:978`，`src/tools/camel-cli/main.cpp:844`）还在说已删的机制；注释里的历史叙述：`src/kernel/include/camel/core/rtdata/base.h:40`、`:43`，`src/kernel/include/camel/core/mm/alloc/free_list.h:166`，`test/tools/work_pool/tsan_stress.cpp:6`（卡号）。

与既有裁定一致、不算缺陷：`storage_reuse.cpp:889`、`exec_plan.cpp:2384` 在没有计划条目时 Debug 抛、Release 退回复制——这是"没有条目"与"没有决定"分开、复制是安全答案的裁定本身。

### 交协调者：工具与脚本

- **已核 —— `scripts/vjp-parity.mjs:466-478` 会抛 TypeError。** `headOfLeft` 对空左边返回 null，新加的 `RULE_KEY_EXCEPTIONS.find(... written.head ...)` 在 `:479` 的 `key === null` 守卫之前就读了 `written.head`。把守卫挪到查表之前。
- **车道先核 —— 用例重组后测量程序可被 `--changed` 选中。** `6dcd886521` 删了 `except: test/cases/perf/`，原来那些测量程序搬进了各特性目录；`smoke` 也从目录规则换成了手写的三个文件名。测量程序该按计划种类排除，不按目录；手写名单要有检查钉住。

### 工具（我自己改）

- 三处注释里的历史叙述已改：`internal/tools/camel-remote.ps1:1053-1056`、`internal/tools/camel-oversight/measure.js:225-228`、`internal/tools/camel-remote-check-entries.test.ps1:185-187`。
- `internal/tools/camel-remote-run.test.ps1` 把 `$RunCamel` 出现次数上限从 6 调到 7：这是拒绝 `-Tier debug` 那句提示多提了它一次，是结构计数、不是闸，照实记。
- 待做：晋级被拒的一趟不入档（`scripts/promote.mjs` 只在发布时推 `record/` 枝、写 `internal/reports`），挡发布的那趟读数恰恰该留下；先写规格再改。

### 两样每日读数

- 存储种类 `switch` 棘轮：本机没有编译命令表，读不到；交协调者在构建机上跑 `node scripts/check-node-kind-switch.mjs --compile-commands <构建目录>/compile_commands.json`，把 `guard-count` 那一行原样记进本页，与前一次比，涨了按涨的那几处派。
- 认领红仍在一处：`scripts/promote.mjs` 不收 `--reds`（`test/tools/promote.test.mjs:696-699` 断言它被拒为未知参数），认领只在按日期的卡表。

## 代码审查（integration 尖 `48e6b0c848`，自 `d5ca5198df` 起 17 天，三路只读，结论逐条对过代码）

`src` 从 50.2 万行到 69.1 万行。增长最大的三块：模块缓存 1.9 万、检查器的遍历与重载决议 2.4 万、执行计划与槽位表 1.4 万。主因是判断搬进检查器或新表以后，旧的一份没有同笔删。

会算错的（已派）：返回借来的值不补计数（`exec_plan.cpp` 先读后填）；`execPlanAtVersion` 发布次序；`vmap` 按函数末段名字套库规则；`seed_of` 对非标量浮点结果给零种子；`sameFamily` 按下划线截 URI；图编码按同名顶替；两处 `catch (...)` 吞内部错；`holdsADifferentiable` 的深度上限；`matchTypes` 进程级表。

两份真相：重载决议与 `when` 求值在检查器、建图器各一套（等记录带实例标识后收）；`jvp` 自带一套走法，没用共用的 `ReinterpWalk`；`split` 的读集在直线、分支、循环各算一遍；槽位表与旧计数行并存（切换后删旧）。

直接可删：测试专用核对器约 800 行，`x64_encoder.h` 与 `mir_builder.h` 无调用的方法约 1270 行，两套无读者的图哈希约 760 行，零散约 300 行。

下次从 `48e6b0c848` 接着审。没细读的：parser 与 gct、effect_analysis、program.cpp、transpose/members、split_loop_cut、onnx lowering、tiles、tensor。

## 代码审查（integration 尖 `466a6a7544`，自 `48e6b0c848` 起非合并提交 125 笔，三路只读，要紧的逐条对过代码）

`src` +19300 −8383，净增 1.09 万行。分布：内核与标准库约 5900，编译器与解析器约 4900。其中旧的还没删约 970 行（计数规划的旧行表，等切换）；从 `std/cxx` 搬到内核约 1000 行，不是增长；其余多为新功能：图编辑的事务接口、槽位表与核对、效应总结、规则的 `where` 与包、按记录实例化。

会算错的：

- 换掉一条语句时不交接先后次序（`replaceNode` 与 `carryPlace`，使用者 `defunctionalize.cpp`、`loop_to_each.cpp`），先跑两个小程序证实。
- 效应总结丢掉对句柄形参与局部别名的写，结果还随问的先后而变（`effect_summary.h`）。
- 遍边界的效应包含缓存，足迹只按图号存、不带版本（`pass.cpp`）。
- 两个命名空间里的同名规则互相覆盖匹配形状（`rule_match_table.cpp`）。
- `jvp` 内部的拒绝中途丢掉，没写完的图留在表里（`jvp.cpp:8563`、`reinterp_walk.h`）；递归类型无限递归（`holdsAFunction`、`holdsADifferentiable`）。
- 缓存读回失败时只读一半，冷热编译可能不一致（`builder_cache.cpp:4355`）。

两份真相：交接效应链（`replaceNode` 与 `handEffectChainOver`）、分支写法（`pick` 与 `branch_draft.h`）、`BodyReader` 与效应总结、规则捕获在建图器另算、事务的前置判断在标准库重写一遍、缓存的导入加载与源文本读取各三份。

热路径：经函数值的每次调用都拿一把上下文的锁（`ClosureProgramCache::find`）。

下次从 `466a6a7544` 接着审。没细读的：槽位表与核对主体约 2000 行、`split.cpp` 与 `transpose/members`、记录解码主体、`unit_cache`、解析器、`rewrite/module.cpp`。

## 代码审查（integration 尖 `40a5eb842e`，自 `466a6a7544` 起非合并提交 53 笔，四路只读，派出的逐条对过代码，没有实跑）

`src` +11020 −3938，净增 7082 行，到 70.2 万行。最大三块：槽位行的执行 `slot_exec.cpp` 1763，循环驱动 `loop_frame.h` 961，检查器读函数体 `body_reader.h` 343。前两块新旧两套并存，旧的还没删。

会算错的：

- 槽位行合入后默认模式的循环变慢，且每轮耗时随轮数涨；表的大小由图定，解释不了后一样，成因待采样。一次运行里循环与行来自两份计划，会越界。
- 臂里读函数形参的成员时，余切写进 `residualBack`，这张表只写不读（`transpose/walkmachinery.cpp:1581`）；臂内隔两层读外层聚合也可能丢（`members/access.cpp:59` 与 `walk.cpp:1802` 两处各跳一次）。给出的梯度偏小，没有诊断。
- 转置与切分都不认循环的过滤区域（`members/loop.cpp:45`、`split_loop_cut.cpp:171`），直接对线性函数调用时错。
- `rewrite(at:)` 不比图，别的函数里同号节点一起改；对泛型规则与反向匹配不起作用（`rewrite/module.cpp:3042、3226`）。匹配记录按名字前缀定变体，取不到就用第 0 个（2153）。
- 内层函数按形参编号的写直接并进外层总结（`body_reader.h:413`）；被调体读不到时仍可能判读全（661）。
- 缓存读回失败，发布构建里一半用记录一半用源码（`builder_cache.cpp:5470`）。
- `uses only []` 读成不写子句（`parse/src/ast/builder.cpp:935`）；`from` 与函数体可以同写（`parser.cpp:1236`）。

两份真相：pair 调用的闭包值由 `residualsOf` 与 `buildSplitGraph` 各算一遍；资源实参在建图器缺记录时自己补（`builder_generics.cpp:4860`）；动作规则要不要 `WhenCall` 在三处判据不同。

进程级状态：分支残差的枚举表（`split.cpp:2507`）。

下次从 `40a5eb842e` 接着审。没细读的：`slot_rows.cpp` 与 `slot_check.cpp` 主体、`recordProblem` 中段与写缓存一段、`builder_rule.cpp`、`lexer.cpp`、`rewrite/fact.cpp` 与 `proof`、`jvp.cpp` 与 `vmap.cpp` 的其余部分。
