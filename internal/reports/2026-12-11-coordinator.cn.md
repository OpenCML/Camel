# 2026-12-11 协调者报点（五份并一页）

本页合并了 12-11 当天五份报点（05:45 / 09:00 / 10:00 / 14:00 / 22:00）。合并只为守住 internal/ 的文件数上限，**正文逐字保留**，各段内容与各自原文相同；原先各自成页时的小节标题整体下沉一级。

## 目录

- 05:45 报点（12-11 凌晨）
- 09:00 报点（188 落定后）
- 10:00 报点
- 14:00 报点（release-0-3-0 收尾）
- 22:00 报点（release-0-3-0）

## 05:45 报点（12-11 凌晨）

## 12-11 凌晨报点（05:45 北京时间）

本页汇总 12-10 22:00 至 12-11 06:00 之间 integration 的到达、各车道交回、以及本夜定下的工具口径。读数一律贴原文，口径一律贴出处。

### 一、integration 到达

```
a56b72dedb  C2b：835（算子键按元数登记）+ 846（static-slot 读去重）  merged 2 / skipped 0 / builds 1, 256.2 s
11de940118  文档批：internal/backlog.md +19 行、internal/collab/rules.md +48 行（合并形状推）
```

晋级：`03149d030e`（185）之后第一趟（186）在 `11de940118` 上起跑；`develop` 停在 185，186 出账后快进。

### 二、本夜进队列的枝

| 枝 | sha | 规模 | 位置 |
|---|---|---|---|
| `lane/C-1210-844-kernel-builtin` | `8ae14be20d` | 49 个 rename 对 | C3 |
| `lane/C-1210-833-rule-key-one-source` | `3378c5ff89` | 8 文件、2 行 `ast_hashes` 重录 | C4a |
| `lane/C-1210-707-stream-activity` | `9920640684` | 13 文件 `+258/−63` | C4a |
| `lane/C-1210-852-index-predicate` | `4c4612743b` | 8 文件 `+61/−32` | C4b（基是 `3378c5ff89`，必须后合） |
| `lane/module-cache-cmc-readback` | `fdaeb1a2f1` | 6 文件 `+300/−33` | C4c |
| `lane/C-1210-855-857-misc-literals` | `2c57fee21e` | 26 文件 `+179/−81` | C4d |

`fsh-dev @ 3b863d379`（`headers.mjs` 的成员规则放宽到 `^test/passes/`）随 C4a 进。

### 三、交回与判据

#### `707` 流活动：从 `.cml` 今天不可达

`src/compile/src/gir/builder_control.cpp:3471-3476` 把"`for x in s` 且 `s` 是流"一律送 `buildStreamLoop`，生成的是 `while` + 步进函数条件 + 无 iterable ⇒ **不产生 LOOP + 流空间**，于是 `exec_plan.cpp` 的计划侧 `cursorSlot` 今天写不下来。⇒ **注入打不红不是结构托着，是入口不存在**。三条读数（三后端全元素、两并行帧互不串位、注入必红）的缺因记为"今天没有生产者"，判据保留，卡不结案。

产品侧自测 pass 撤出：`-Entry` 报 `Unrecognized graph rewriting/scheduling/translation pass 'std::streamactivity'`。精确原因：`std::` 的 pass 名字走生成表 `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp`（由 `scripts/generate-pass-kernel-registry.mjs` 从 `CAMEL_PASS_KERNEL` 宏生成），宏加了而生成器没跑 ⇒ 清单列得出、解析不到。自测体可从 `git show 8f37489b54:src/kernel/core/exec/stream_activity_selftest.cpp` 取回，形态改为 `test/passes/` 测试侧模块（`C-1210-858`）。

#### `852` `__idx__` 判定：反向红在"该拒的没拒"

编译器侧代码里的 `__idx__` 一处不剩（只剩 4 处注释与 `operator_names.cpp` 表的那一行）。反向读数（判定恒答 false）红在 `index_axis.axis_one_too_far`：`expected exit 1, got exit 0` —— 越界读被放过，正是该判定失效的样子；`x[i]` 仍 PASS 是必然。覆盖面缺口另开 `C-1210-867`（写侧 `v[i] = e` 无用例）。

#### `855/856/857` misc 三件

- `855`：`std::profile` 遍名与 `opstats` 收成常量与一个取全名函数；读数 `[PASS] error.wrong_type_read_before_the_pass_builds 31.05 ms`（该条先认遍名、再从声明读参数类型，任一处写错即红）。
- `856`：覆盖记录改"记名单不记数"。脚本算出 **5**，手写曾是 **10** ⇒ 原闸 `missing.length > 10` 实际不设防。改后两向红并点名到码：`pinned coverage: 0x04000033  RuntimeDiag::FieldNotFound has no case asserting it and no line in the record: …`。
- `857`：`guard-count:` 收成 `scripts/lib/guard-count.mjs` 的写/印/读三个函数；18 个脚本改前改后 stdout **17/18 逐字相同**（差的一个只是扫描文件数 361→362），`guards.mjs` 报 `0/0/0/0`。`autodiff-parity` 那一行未当堂量（车道树无可读安装），批后在宿主上取。

#### `cmc-readback`：仍必要

那 6 个文件在它原基与当尖之间逐字节没变（`git diff --stat` 空）⇒ 零冲突换底到 `fdaeb1a2f1`；尖上 `containerWouldBeReadBack`/`readBackUnit`/`rememberUnitInTheCache` 全树 0 命中、`writeUnitCache` 在 `src/` 无调用者 ⇒ 整笔都还欠着。读数 6/6 与探针 7/7，`headers --check` 的红因是基早于规则落地。

#### `851` 未写界限：四处抄件收成一处

`camel::core::rtdata::isUnwrittenBound(type, word)` 落在 `src/kernel/include/camel/core/rtdata/tagged.h:40`（`isNullValue` 旁边；该头本来就 include 了 `tuple.h`，`asNullable` 可见 ⇒ 零新 include、`check-layer-includes` 逐字 49）。四个读者各留自己的回答形状（`optional<int64_t>`／双层 optional／`ConstArg`／`bool`），那段被抄四遍的解释文字从 4 份收成 1 份：`git grep -l 'the null slot is the zero slot' -- src` 改前 4 个文件、改后 1 个。

读数：改前/改后同一 harness 两绿，`test/plans/feat/compile/generics.plan.toml` 的 `std_like`（`xs[1..]`，`verify_script` 逐字含 `[4, 5]`）两次都 PASS；反向（谓词 `void` 支答 false）2 红：`end left out: []`（应 `[20, 30, 40]`）与 `std_like` 的 `[4, 5]` 变 `[]`。**红在"算出来的值变空"上**，与 `852` 的"该拒没拒"互补，两侧判据都有读数。预算 3 次构建（改前/改后/注入），余下靠本地 `clang++ -fsyntax-only` 过四个 TU。

#### `854` 删 `attempt` 变换：四面上零命中，一处"活的消费者"同笔收掉

`kAttemptTransformUri` / `resolveAttemptTransformType` / `attemptFunctionType` 改前全树 4/4/5 → 改后 `src scripts test docs` **0/0/0**（其余 3 处是 `internal/` 的记录）；只为它存在的 `kFaultIsolationName`（`"attempt"`）一并删；`std:mark/attempt` 全树 0；6 文件 `+23/−100`。`docs/technical/33_fault_isolation.md` 一处悬空引用同笔改成"现在是什么"。

一处**活的消费者**按检查器自己的话收掉：`scripts/stdlib-reference.mjs` 的 `EXCEPTIONS` 对它留着两条，而 `exceptionProblems()` 两个方向都比对，成员消失时会报 `take it off the table and say in the commit what made it readable` ⇒ 同笔删两条、并在提交说明里写这句。读数：`gen-registrations --check` 末行 `every table in the tree is what the sources say`；点名 `consistency/attempt` + `compile/tagged` 两份计划 `total 165 / pass 61 / fail 0 / skip 104`（skip 全是后端未选）。`operator-uses` 的 `exit 3` 是 report-only、`guard-count: check-operator-uses 0`、54 条与本笔无关。

另报不改并另开卡：`docs/technical/33_fault_isolation.md` 全文 519 行仍把 `attempt(f)` 当可写算子描述 —— 那是 `fd9013f94d` 之前就有的过期页（`C-1210-868`）。

#### `861` 结卡：它记诊断、有读者、有用例，而"没记"的前提是旧承接方式的读数

`resources.cpp:3312` 落在 `commitViolationDiag` 里，是 `CommitCheck::Exclusive → PassExclusiveOutsideAtomic` 的映射。pass 路径**记**：`reportCommitViolation`（`:3337-3349`）把它记进 `rtmDiags()`，调用点 `pass.cpp:2965-2970`（捕获 `GraphCommitRefused`，抛出点 `draft_session.cpp:2574`/`:2942`），读者是运行器的 `expect_diagnostic_name`（`run-tests.mjs:4013`）。用例 `compile/atomic.plan.toml:294-300` 按名字 + `0x040001B3` 钉住，且整树读数里 `atomic.refused_commit_is_a_diagnostic tier=fast status=pass`。

`C-1210-655` 说这拒绝"一条诊断都没记"——那是**"拒绝被 pass 自己 catch 并打印"的旧承接方式**的读数；`5205ddb44b` 加了 `test::atomic_refusal` 让拒绝逃出 pass 之后才有记录与断言 ⇒ **655 的前提在今天的树上不成立**，处置是结卡，不是改代码。`graph::commit` 那条"不记"是 `resources.h:809-815` 写明的答值语义（`commitViolationMessage`，"No sink"），不是漏记。

### 四、本夜定下的工具口径（已进 `internal/collab/rules.md` 卅八–四十二）

1. **`node-kind-switch` 的 `guard-count-changed` 只在 `camel-remote` 的 checks 段落产出**（`reportOnly` + 要 `compile_commands`）⇒ 批不产这个数；要"逐批"只能逐批起趟，默认改"并集一趟"（`--changed-since <今天第一批之前的尖>`）。
2. **共享槽位每趟进场都恢复**：回执里 `[provenance]` 的 `restored … discarding N change(s)` 是别人的未提交改动被丢掉 —— 丢掉的是工作，不是读数；本夜两次。
3. **`merge-batch` 没有推前打断点**：要停在推之前只能 `-Cancel -CancelCheckout '<worktree>'`；不 kill 本地 node。
4. **自检条目分层不同**（`known_reds`/`slow_reds` 在 fast）：`-Entry` 混层被拒；`RUN_EXIT=2` 且无 `[SUMMARY]` 是"没跑"，不是"跑红"。
5. **"路走不到"要证明走不到**：产品侧 `std::` pass 走生成表；流循环走 `buildStreamLoop` ⇒ `cursorSlot` 不可达。

### 五、任务板

`completed` 50 条删掉 49 条（`task-530` 仍挡着一条 `pending`，删不掉；解依赖属元层）。`pending` 19、`in_progress` 187 一条未动。板子现 214。新派 8 张已指派：`task-610`–`task-617`。

### 六、卡

本夜新开：`848`（EACH 走流，前置=流空间有生产者）、`849`（`autodiff.loop_branch_in_machine.fvm` 已知红）、`850`–`857`（审查 A1–A6 与 misc 三件）、`858`（自测搬 `test/passes`）、`859`/`860`（`slice_sub` 输出文本、`isSliceBoundType`）、`861`–`866`（审查 B1/B2/B3/B5/B6/B7，待派——分支闸已关：未合 `lane/` 枝 30 条 > 20）、`867`（写侧下标用例）、`868`（`33_fault_isolation.md` 过期页）。

只读判词三条已出，都不是"改代码"能直接答的：

- **`861` 结卡**：那拒绝在 pass 路径上**记诊断且有读者**（`reportCommitViolation` → `rtmDiags()`；`atomic.plan.toml:294-300` 按名字 + 码钉住且绿），而 `655` 说的"一条诊断都没记"是**旧承接方式**的读数 ⇒ 处置是结卡，不是改代码。
- **`862` 判 (c)，比"走不到"更硬**：`builder_atomic.cpp:203` 的 `!nodeIsCurrent(value)` **按构造为假**——同一行更前的 `nodeGraphOf(value)` 内部已 `fromRef` + `GUARD`，前一项为假时它必然为真；句柄真过期时先中止的是那条 GUARD，所以挪位置也没收益；块记录自己持有 `shared_ptr<DraftGraphBuilder>`，句柄不可能比 draft 活得久。处置：删条件与那段注释，注释改成"这三项判空句柄 / 不是这张图 / 不是句柄类型"。
- **`863` 判 (b)**：`isGeneratedGraphName` 的两处调用**是判据不是措辞**（`program_emitter.cpp:662` 决定哪些图种成根、`:288` 决定产物里的标识符基名），而 `_` 可作标识符起始 ⇒ `func f__g_7__()` 合法且图名就是它 ⇒ **用户名的图被当成编译器起的**（`graph_id.h:42-43` 注释自己承认这一路）。改成图的性质；**口径按 (甲)**：性质叫 `nameComesFromSource()`，问"这个名字能不能追到一处源写法"——泛型实例 `mod::map<Int>` 由源声明名派生 ⇒ `true`（行为不变），只有 `__g_<id>__` 与它的派生名 ⇒ `false`。**创建时置的一位，不是扫描；派生名继承这一位。**
- **`864` 判 (a)**：`c6768b39ec` 放宽的是**三条**（提交说明只写 two），其中两条已被后代 `d952a87911` 收紧成"必须要块行"。仍带二选一的三条要收紧，**决定性的理由是**：放宽后"`freeWorkerSlots()` 恒返回 1"这种回归会**通过**（线性分支恰好断言 `free === 1`）——那不是容错，是把该验的读数量成了通过。

#### 夜末三件

**一、`850` 的第五到第七次构建买到"计划位在 `Call` 节点上恒为 0"。** 反向注入怎么改都绿，先查出"这个位今天只有 `nvm` 读"（`fvm`/`gotovm` 在字节码编译期问图），换成 nvm 探针后**两态都红**——排查到根因：`try` 块体是**经函数值的间接调用**（`Call` 节点），而计划位的填充走 `calleeOf`，`calleeOf` 只认 `Func` 节点 ⇒ 位恒为 0、边界不开、故障外泄。**这是这条活自己造成的回归**，基数对照（第 7 次）证明基上程序输出是对的。修法是"位 ∥ 问图"（位只省一次问图，不改变答案），**默认值绝不改成 1**。教训写进交回：**加一个计划位之前先问"这条路径上计划期有没有这个信息"**。

**二、`844` 的批卡在"搬了生成物、没搬生成物清单"。** 四趟批全失败（前两次的失败原文被管道吞掉，第四次用 `cmd /c … 1> … 2>` 才抓到）：`fatal: pathspec 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h' did not match any files`。`merge-batch` 的清单**从被合的那棵树读**（`readGeneratedList(ref)`，注释："a batch can itself change this file"）⇒ **工具没错，是枝漏一步**。枝主补一笔只改 `scripts/generated-files.json` L76/L82 两条 `file`，并给了一条直接证据：**按清单逐条 `existsSync` ⇒ `entries: 79`、`missing: 0`**。旧路径在 `internal/reports/` 的历史页里还剩 5 处，**保留**（记录页写的是当时那棵树）。

**三、`853` 的反向不红，是"没人守"而不是"判据无效"。** 帧字节数返回成 `real + 1` 后 `para/handoff` 仍 10/10 绿 ⇒ **这个数没有任何用例钉**；`adopt` 的等式 GUARD 只比"缓存与自己那份函数的答案"，也比不出两处写法分叉。处置是开卡 `871` 补一条**直接比较**的钉，不是"改到有人红"。

#### 夜末新口径（齐五条，已进 `collab/rules.md` 四十四–四十八）

判一条红"有没有卡"要**先剥后端副本后缀**（55 条里 8 条是 `.<back end>` 副本，逐字比会误报成无卡）；**文档批取尖要带显式 refspec**（`FETCH_HEAD` 第一行不是 `integration`，本夜因此切错基线撞了三个 `modify/delete`）；**共享槽位上 `-NoBuild` 不可靠**（别人一次进场就重编，探针构建不能隔趟复用）；**反向打不红分三种**（测不到 / 结构托着 / 没人守），处置各不相同；**"按构造为假"要写出蕴含链**，比"没用例走到"硬，处置是删条件而不是挪位置。
### 06:00 之后的补正（同一夜）

**一、C4b 推 6f397e22e（852 进尖），check-operator-uri-literals 仍 373/373、moved-entries 8126→8126；844 的 C3 正在跑，merge-tree rc=1 的唯一冲突是生成物 coverage-table.json，按"生成物照常进批"处理，不手动解。**

**二、844 是整夜唯一一处守卫计数上涨，根因是"搬家没把认为它在哪的清单一起改"。** 搬 47 个文件到 src/kernel/builtin/** 后 check-operator-uri-literals 从 373 涨到 812（+439）；守卫棘轮按"与它所合的尖"比，于是整批被拒、什么都没推。补笔两处共三件事：HOME_TREE 改到新根；jp-parity 的活读路径（不改则落尖后硬失败）；选中清单与覆盖表重生成，另加 6 处注释里的旧路径。**教训记作"搬家三问"：谁在生成它、谁在检查它、谁在按路径找它——两次漏的都是后两类。**

**三、分支闸短期压不下来：未合的枝条条有活。** 13 条"已合并且无工作树"的旧枝存档后删（打标 13、删 13、回读逐条合格），但剩下的未合枝用 git cherry 逐条判过，**全部带 +，没有一条的工作已进尖** ⇒ 删枝会丢活，"未合 25 条"这个数只能靠合并降。

**四、两处"卡面与枝上事实不一致"是读数债。** 其一是枝上有真改动、卡面却已结（LOOKUP 行从 
o rule 变成带计数，新调 lookupRules，而尖上同一组字符串全 0 命中）；其二是"状态格比正文旧"（正文写了交回、状态格还写待派）。判这一类要两处原文并列，不替对方裁决。

**五、两件方向已定**：名字"从源里来"这个性质放在图的**调试记录**里（名字与名字的来源同住、随源图整体抄、只有冷读者问），不放执行侧的每版本载荷；内核登记表按"一个入口一张表"拆成三张（事实种类 / 内建模块工厂 / 执行器工厂），执行器工厂今天挂在 context 上，按设计页字面走会改语义，因此本卡选"不改语义"那条，并把页与代码的出入报给决策方。

## 09:00 报点（188 落定后）

## release-0-3-0 协调者报点（188 落定后，09:00）

基线：`integration 03743e4c01`（188 的记录页已进）、`develop 642d6051fc`。报点用北京时间。

### 〇、188 晋级：发布闸三项全过

- `job 20261210-235355-642d6051`，起跑 `07:53:53`，起跑尖 `642d6051fc10`，`elapsed 6m04s`，末行 `[done] no new red`。
- 读数：`total 8290 / pass 8157 / fail 53 / skip 75 / known 5`，红表标题 `# 58 failed in this layer; 5 taken in as known; 53 left in this table`；`backends: all`（全开十种）。
- **新红 0、未归属红 0、崩溃 0**；`vanished_reds 2`（旧红不再红，是好转）；`timeouts_rerun.count = 0`（没有超时重跑）。53 条留在表里的是 187 红表里的旧红（`consistency.entering 4`、`consistency.entry 4`、`opt.camel_optimize 4`…）。
- `develop` `a13b40da61 → 642d6051fc`，`tag promotion/188` 指同一 sha；记录页 `03743e4c01` 进 integration。
- 范围一句话：`a13b40da61..642d6051fc`，含 `557/867/871/833`、`850`、`619`、座位 2 的五条计划/测试、`776`、`864`（四卡）、`internal-numbers`、`882`。

### 一、这一段的尖

- **`642d6051fc`**（座位 1 的 C5d）：`base 976e322e13` ⇒ `merged 4 / skipped 0 / builds 1 / 245.6 s`，四条 lane 是 `776`（40bf0fc6b2）、`864`（6ff4345d43）、`internal-numbers`（b1514fee60）、`882`（8d60901162）。
  - **`882` 这趟真编过了**：它删的两个 API 是 `850` 在 `exec_plan.cpp:2247` 新加的调用点，文本不冲突、编译才暴露——"删 API 的枝要真编一次才算交回"这条兑现。
  - `moved-entries 8133 → 8134`：`consistency.comprehension/each.linear_way_on_one_worker`，是 `864` 卡面新增的条目，不是抖动。
- **我自己的两笔文档批**（`59580f8dde` 报点页 + `a2a18fec2a` 索引行）都被 `arrivalClass` 判为"不碰构建输入"⇒ 批自己重合、未重编。**但第一笔漏跑了 `reports-index`，把尖弄红过一次**（见第五节）。

### 二、交回与判定

| 卡 | 枝/提交 | 判定 |
|---|---|---|
| `878` 执行器工厂装进内核登记表 | `78bf216d11`（父 `a2a18fec2a`，1 笔） | **完成**。`--kernel-only` 下 `protocol ""` 与 `protocol array` 都 found、`protocol std: missing` 作对照；`12/12` 改前改后一致；`registerExecutorFactory` 在 `src` 0 命中；换底后第 3 次真编（926 步）绿。**关键读数：`""` 是新增登记、不是把 context 上的登记挪位置。** |
| `748` 写字判断收成一个函数 | `68e2c2c288`（基 `642d6051fc`，2 笔，`5 files +193/−57`） | **完成**。GCT 侧 `writtenNameOf` 只剩一处定义 + 两处调用；遮蔽最小例改前**不是误报而是七条 `SIGSEGV`**、改后三后端绿；真"体外写"仍报；计划 `160/159/0/1`；`moved-entries +2`。 |
| `854` 退掉 `attempt` 那层变换 | `96b44bd620`（换底到 `642d6051fc`） | **完成**。一处文档冲突按"以尖为准"解掉（保留尖的 `kFaultIsolationUri`/`__isolate__` 术语 + 它的事实"`attempt` 不再命名任何东西"），冲突标记 0；`6 files +21/−97`；文档侧旧术语 0 命中。 |
| `644` 833 第三笔（按组归档） | 未提交、`D:\Temp\833-third-wip.diff` | **停在决策点**。A 对照：带"读 body"三趟 `pass 8 / fail 31 / 29 SIGSEGV`，关掉它 `pass 36 / fail 3 / crashed 0`；根因是泛型律头在归档这一刻没有 body。决策者 `D-1207-815` 改按"单态头键=算子 URI、泛型头键=重载组+元数、按名字解析 `x[i]` 落到 `__idx__`"重做。 |
| `479` 边界体超声明（`PassEffectBeyondType`） | 只读方案 | **尖上已认领红**。决策者 `D-1207-819` 否掉我"不覆盖就不展开"的默认，改为先答事实（`time::timed<int, Net>` 被几个调用点共用、回调是否同一个），再分"共用/专门生成"两条修法；读侧盲点另开 `C-1210-897`；`verify_script` 补断言随修法同一笔。 |

### 三、派工

- `D-1207-816`：起 **188**（座位 1 起、已发布）；buffer 转开发六项各有去处：`883`→witness、`833` 第三笔→cmc-readback、S2→libcamel-s2、`892`→editview、`893`→slimming、`809` 切片界限→oper-shape-guard 的 `887`；`811②` 帧字节式子留一处已交（`871`，在队列里）。
- `D-1207-817`：设计页 `docs/design/release/internals/provenance.cn.md`（`fsh-dev`）⇒ 两张卡 `894`（编辑接口记改写，enter-shape）、`895`（调试器按链读回，blocked_by 892+893）。
- `D-1207-819`：`479` 的修法按其两分法走，读侧盲点开 `897`（已派 `prl-each`）。
- `883` 交回把 `macro` 单列 ⇒ 另立 `896`（`blocked_by` 883），并把"883 收 prl/macro"拆成两笔的理由报决策者。
- `748` 的 `task-558` 已被删，另立 `task-653` 承接交回与队列。

### 四、队列

188 已落定 ⇒ `757 @435151c8ba` → `775 @5879dc269d` → `886 @5de6321c41` → `871 @f749331378` → `878 @78bf216d11` → `854 @96b44bd62083` → `853 @a3b7ed96c6` → `748 @68e2c2c288`；`863` 换底中（与 `784` 在 `cpp.plan.toml` 文件尾撞车）；`644`/`889` 停在决策点。

### 五、债务与我的失误

- **我自己把尖弄红了一次**：给 `internal/reports/` 加页没跑 `node scripts/reports-index.mjs`，尖过不了合并批的 cheap check，把座位 2 的第六条挡在门外。处置：补推 `a2a18fec2a`、在合并树上 `--check` = `rc 0`；"加页必须同批跑生成器"定为纪律。
- **`lane/` 未合枝一度到 20 条（闸线）**：`892` 开枝后其余三条先做只读备料，`C5d` 落尖后回到 16 条再陆续放行。
- **派工撞车（一棵树两个写者）**：`854` 我先后发给了 `streams` 与 `slimming`，实际经手是 `rules-engine`，`ruleset-param` 那棵树一度两个写者（一读一写，未损坏）。**纪律：派换底前先用 `git worktree list` 对"枝→树→人"三列，不按枝名猜人。**
- **预算方法债**：`644` 第 3 次是编译错（`optional<shared_ptr<…>>` 解引用）、`878` 第 1 次漏 `passKernelOf` 最后一处。
- **工具债**：`reports-index.mjs:15` 注释说"没有门调用它"而实际有门（`D-1207-818` 已改，`-Check` 表也加了它）；`check-moved-entries.mjs` 恒 `return 0`（不加门，走车道纪律）。

### 六、新读数口径（已进 `internal/collab/reading-discipline.md` 第 7–14 条）

删 API 与新增调用 = 编译冲突而非文本冲突 / 折成一处式子要绝对钉子 / 零命中要有非空目标 / 先读层再读条目 / 过期期望要设计原句 + 为什么注入打不红 / 超时两次记未测量 / 卡面的"现状"是待核断言 / 绿时不吭声不算覆盖。

### 七、下一段方向

1. 批跑起来：`757`→`775`→`886`→`871`，第一批发顺带合 `fsh-dev` 的尖 `b8b89afe33`。
2. `863` 换底回来立刻补批；`854` 已就位，`853` 可以跟。
3. `883` 落四后端 + `fault_isolation.h`（`macro` 走 `896`）；`897` 修读侧盲点；`479` 等事实答案。
4. `894`/`895` 按前置排：`895` 在 `892`+`893` 之后。

## 10:00 报点

## release-0-3-0 协调者报点（10:00）

本页只记**读数与判定**，不记过程叙述。尖与 sha 一律是可 `git` 复核的字面值。

### 一、尖

- `integration`：`61a3c1fecb` → `4e2c8f0bba` → `2429f86b5f` → **`976e322e13`**（四次推进，全是合并提交）。
- `develop`：**`a13b40da61`**（`187` 晋级，今天未再动；`187` 的 55 条红全有卡，`new_reds 0`、新崩溃 0）。
- 两席并行：座位 1 走编译批，座位 2 走计划/测试批。今天两席各推 2 批，**没有互相抢尖**。

### 二、合并批账

| 批 | 推出的尖 | 合入 | 读数要点 |
|---|---|---|---|
| C4f | `61a3c1fecb` | `557` `867` `871` `833` | `merged 4 / builds 1, 43.7 s`；`moved-entries 8126→8128`（两条新增各有归属）；期间我推的文档批 `af81c12161` 按 `arrivalClass` 自己重合、未重编 |
| C4g | `4e2c8f0bba` | `850` | `builds 1, 106.3 s`；`callAcrossFaultBoundary` 枝上 6 = 合并树 6（定义 1 + 真调用 3 + 注释 2）；`isFaultBoundaryGraph` 仍在 `:50`/`:517`（归 `884`）；`prl`/`macro` 三名 11 处是 `883` 保留原样 |
| C5a | `2429f86b5f` | `619` | `builds 1, 68.6 s`；生成物步骤末行 `the tree that is pushed carries every generated file current`；`moved-entries 8128→8129`（`619` 新增的"只装内核"用例） |
| C4h | `976e322e13` | `778` `761` `716` `784` `two-names` | `merged 5 / builds 0`（纯计划与测试）；`784` 四后端 `total 53/pass 53/fail 0`、无 `differs from …` |
| 失败一次 | — | `882` 的批 | **编译失败、未推、座位已复位**：`850` 刚落尖在 `exec_plan.cpp:2247` 新增 `normUsersOf`/`withUsersOf` 调用点，而 `882` 删这两个 API 时那行还不存在。已重放交回 `07cafea830` |

守卫基线（每批末行原文）：`check-operator-uri-literals **373/373**`、`check-internal-lines **82669/85000**`、`check-internal-files 281/300`，其余 0/0 或 49/49。

### 三、交回与判定（按卡）

| 卡/枝 | sha | 判定 | 读数要点 |
|---|---|---|---|
| `C-1210-833`（`idx_arr` 例外行） | 只读，未提交 | **删不掉**（不是没做） | 删行后 `ruleKeyOf` 七条路径全不命中（尾词 `idx_arr` 也问不到元数）⇒ `nullopt`；实测 `rulesets` `pass 39 / fail 0` → `pass 37 / fail 2`，其中 `vmap_batches_the_element_of_a_row.fvm` 是**行为红**（`REINTERP … asked=1 found=0 missing=1`，落点 `vmap_row_element.cml:28`）；把律头改 3 元也不通（归档到 `…/3` 而节点问 2 元） |
| `C-1210-833` 第三笔 | 进行中（`cmc-readback`） | 机制步 | 决策者 `D-1207-813`：律头在 GIR 就绪后解析一次、键钉进 `RuleObject`；归档按键、`ruleKeyOf` 按 URI 直查、删尾词兜底、例外表 2→1 |
| `C-1210-871` | `f749331378` | **式子留一处** | 唯一算式 `frame.h:755-757`；`GCGraph::frameSize()`（`runtime/graph.cpp:3042`）与 `GraphDraft::frameSize()`（`runtime/draft.h:547`）各一行调它；删 `adopt` 互校 GUARD；`para/handoff` fast 改前/改后均 `total 32 / pass 11 / fail 0` |
| `C-1210-884` | `c70b7119c6` | **删死否决** | `compile.cpp` 8/13；改前/改后 opcode 逐行 IDENTICAL（`forms.cml` 186 行、`compiled.cml` 109 行）；"不可达"三步链（`FaultsBecomeErrors` 只在 `builder.cpp:1287`、try 体一律经间接调用、故 `isFaultBoundaryGraph(callee)` 恒 false） |
| `C-1210-886` | `5de6321c41` | **导出侧可 import/可调用** | `multiply(x, w)` 与 `x * w` 各印 `32.0`；不 import 时首错 `Unresolved reference: 'multiply'`（`9:17`）；判据③**只到编译解析**，不算"律被找到"；判据④改前就红 21 条、改后逐条相同（`delta 0`） |
| `C-1210-864`（+`855/856/857`） | `c103f115aa` | 四卡杂活同枝 | 计划层 `total 153 / pass 73 / fail 0`、`reds 0`；新条目 `each.linear_way_on_one_worker.prl` PASS |
| `C-1210-497` | 只读 | **4 条产品已修、1 条期望过期、0 条产品缺陷** | 四条 PASS（修它的是 `b4cc06730a`）；`defun.stream.pull_lowered` 的红是类型的**资源子句**（`pure`）现在该印出来，改期望不改产品 |
| `C-1210-882` | `07cafea830`（重放） | 可编 | `exec_plan.cpp:2247` 用 `graph.view().users(ref, PortGroup::Normal/Context)` 覆盖 `norm`/`with` 两路；`para.exec_pred` `total 31 / pass 28 / fail 3`，三条红是**尖上既有**（卡 `C-1210-828`） |
| `C-1210-878` | 进行中 | 前置已解除 | `619` 落尖后开工；判据含 `installcheck --kernel-only` 下 `""` 与 `array` 都可用 |
| `C-1210-748` | `d1e8431d58`（换底中） | 漏排已纠正 | 我漏排 12.7 小时；已让它换底、`ast_hashes.txt` 取整合侧由批重录 |

### 四、决策者派工回执（`D-1207-807` … `D-1207-813`）

- `807`：`883` = `runAcrossBoundary(exitType, run)` + 每后端激活；`850` 落尖后做。
- `808`：`833` 三笔 + `886` 范围 + "最后一行随表走、`RULEKEY-EXCEPTION` 输出一起退"。
- `809`：`860` 不算结；四处回答"同一个问题还是不同"；一个函数按类型与值回答。
- `810`：`187` 派工（taken，结果已报）。
- `811`：两处不算结——① `833` 的 `idx_arr` 行（**已回读数：删不掉**）；② `871` 的"式子留一处"（**已落地 `f749331378`**）。
- `812`：`891` **不开**——"对边界图的调用不作尾调用"不管边界体**内**的尾调用；要证据而不是推理。证据已取：`pick(1)` 那一臂 `risky(0)` 除零，`std::nvm` 与 `std::fvm` 各跑一次，输出**逐字相同** `-99 / 100 / still running`（`RUN_EXIT=0`、`TREE_STATE=clean stage=after-plan`）⇒ **错误值，不是终止**，按判据收工。
- `813`：`833` 第三笔的机制（"一次解析、存结果、两处用同一把键"）已派。

### 五、队列与在飞

- 座位 1：`776`+`864`+`internal-numbers`（重合中）→ `882 @07cafea830` → `757` → `863` → `775` → `886` → `854` → `853` → `871` → `644` → `889`。
- 座位 2：第六条 `macro-constant-judged-by-nature @e424fcf579`（探窗中）。
- 在飞：`cmc-readback`（`644`）、`libcamel-s2`（`878`）、`each-strings`（`479` → `497` 改期望）、`misc`（过时卡清账）、`prl-each`（`748` 换底复核）、`slimming`（等 `882` 落尖做 `890`）、`oper-shape-guard`（`884` 已交，等 `887`/`883` 点名）、`witness`（`871` 已交）。
- 闲（受分支闸约束）：`enter-shape`、`streams`、`ssa-tail`、`editview`、`prl-each-race`、`rules-engine`（`889` 待门）。未合 `lane/` 枝 **19 条**（闸是 20）。

### 六、今天新定的读数口径（要写进 `internal/collab/`）

1. **删 API 的枝与"新增调用点"的枝之间没有文本冲突，只有编译冲突。** `merge-tree rc=0` 对它们不构成证据；换底之后必须**真编一次**才算交回。实例：`882` 删 `normUsersOf`/`withUsersOf`，`850` 落尖时新增了 `exec_plan.cpp:2247` 的调用点。
2. **"式子留一处"之后，互比式判据按构造抓不住算式本身。** 注入 `+1` 时三个读数一起偏、两两相等恒成立（`871` 的 `checked=38 agree=yes` 全绿）。要抓算式错一位，只能靠**绝对读数**（`size == 40 + 8 * slots`）。这条推翻"留一处就更安全"的直觉：**留下的那一处必须有绝对钉子，不是相对钉子**。
3. **`node-kind-switch` 今天不可用**：整层 `2456 s` 与窄段 `2477 s` 两趟都 `exit 124`、checker 无输出 ⇒ 记"**未测量**（量具时限 `2400 s` < 改动面）"，**不是红、不是 0**，今天不再跑第三次。
4. **`check-doc-links` 的汇总行会把"本次运行退出码"当成检查器退出码**：同一趟内层两次 `--- check-doc-links: exit 0 ---`、`checks: 1 run, 0 failed`，汇总却写 `check-doc-links exit 1`。**汇总行的检查结论不可信，看内层那几行**（工具债，归元层）。
5. **"0 命中"先问"这个路径下有没有东西可命中"。** `test/cases/opt/progen/*.py` 不存在 ⇒ 那条 grep 的 0 是空读数；真证据是 `test/tools/progen/` 的 5 处 `README` 全为注释、且无一处以文件方式读它。
6. **slow 层的红要查 slow 红表，别拿快层 `187` 表对账。** `para.exec_pred` 的三条 `predecessors` 红有卡（`C-1210-828`），今天有人在快层表里找不到就以为无卡。
7. **"期望过期"改期望要给两条证据**：设计页原文（依据）+ 反向注入（证明这条钉钉的是新性质）。`497` 第 4 条的 `pure` 资源子句即此。
8. **决策者要 hostname 时只能给 ssh 别名**：`camel-remote` 的日志里没有 `uname -n`，`-RunCamel` 也做不到 ⇒ 报 `88zjwei`（构建树 `/home/zjwei/camel-work/.slots/build-2`、用户 `zjwei`）并明写"机器名未取到"。

### 七、债务与我的失误

- **`748` 漏排 12.7 小时**（交回后没进队列，插件点名）。已纠正，记在我名下。
- **写给 `rules-engine` 的 cwd 写错**（`Camel-wt\rules-engine`，实际是 `Camel-wt\fault-850`）；它按手册停手报我，没写主检出。
- **`864` 派工时没在板上立行**，事后补立 `task-643` 并结账。
- **构建预算**：`884` 5 次（第 5 次预算外，决策者认账）、`871` 3 次、`misc` 3 次（第三次是"改回 ⇒ 绿"必需的独立二进制）、`633`/`641` 2 次、`882` 3 次调用（1 全量 + 2 增量）。
- 未完成：`890`（等 `882` 落尖）、`889`（等 `644` + `886`）、`863`（45 文件最大批未合）、`test/` 内部编号第二类（等 `863` 的机制）、`748`（换底复核中）。

### 八、10:00–14:00 的方向

1. 先把 `882` 重放的批落尖（它挡着 `890`），再让 `890` 起。
2. `863` 那批（45 文件）单独排一个干净窗口，批后带"生成物步骤跑过 + 末行原文"。
3. `644` 与 `886` 落尖后立刻派 `889`（最后一行随表走）。
4. `node-kind-switch` 今天不跑；报"未测量"。
5. 合并批继续按"档位不同分席"走，纯计划/测试的批不编整树。
### 九、过时卡清账（只读清单，行改动在下一个报点一次落）

`lane-misc` 按只读方式核了 18 条，判据一律是可复核的命令。分组与建议如下，**本页只记清单，backlog 的行改写攒到 14:00 一次落**（避免与在飞的合并批抢同一份文件的写入窗口）。

- **A 组 7 条（最堵）**：行里的枝已经合进尖、行仍写"待合/在做"。判据 `git merge-base --is-ancestor <枝> origin/integration` 全部 `rc=0`：`C-1210-784`（正文那句 `rc=1 ⇒ 未进尖` 今天错）、`C-1210-810`、`C-1210-813`（第二笔 `035ab858dd` 也已进）、`C-1210-843`、`C-1210-871`（状态栏填的是日期不是状态词）、`C-1210-805`（状态栏不可解析）、`C-1210-795`（枝是 `657` 的，**保留**）。
- **B 组 6 条（工具面已成立、行仍写"在做"）**：`C-1204-144`（`from-batch`/`batch-reading`/`recordStands` 在 `scripts` 与 `test/tools` 各 **0 行 0 文件**）、`C-1204-167`（按 run id 取 `summary.json`，本趟 run 上有原文）、`C-1204-169`（每次 run 自己的 `.out`）、`C-1204-168`/`C-1204-183`（载体在树里，**各需跑一次**，未跑）、`C-1204-47`（只有 `6d8595e1f6` 落尖，broker 那半的载体不在树里）。
- **C 组 2 条（计划页小残留）**：`release-0-3-0-plan.cn.md:78` 的三项今日逐条核过（`collect()` 有活调用链 ⇒ 不成立；`test/` 剩 46 处已立卡；`std::macro` 已按性质 + 两例钉住），`2026-12-04.cn.md:79` 只改其中两项，另三项（头文件牵连、Device 切向量、原子块）**没核、不许一并划掉**。
- **D 组 3 条（保留）**：`C-1202-17`（故意冻结、只改更新时间）、`C-1204-184`（`host-tokens.sh` 不在树里，读数只能从宿主取）、`C-1210-797`（昨天开卡）。

## 14:00 报点（release-0-3-0 收尾）

## 14:00 报点（release-0-3-0 收尾）

### 位置

- `integration = 466a44f8ee`（本点前最后一笔是我的文档批）
- `develop = tag promotion/192 = 2d2ddad754`（192 已发布，`rc=0`）
- `develop..integration` 三笔可解释：文档批、晋级记录、`948` 批与 `C7c`。

### 这个点里落进尖的三件

| 批 | 枝 | 读数 |
|---|---|---|
| `38a3d1d41e..ac9f56961f` | `948`（fold 家族改名，两半） | `merged 1 / builds 1, 65.6 s`；`tree_reduce` 在 `src` = 0 |
| `ac9f56961f..4e74c78d3c` | `C7c`：`947` + `923` | `merged 2 / builds 0, 0.0 s`，窗口 5 分 13 秒；`moved-entries 8192 → 8193` |
| `4e74c78d3c..466a44f8ee` | 我的文档批 | `966` 改写（现象/原因/处置）、`967` 新卡（内核瘦身，判据=内核行数净减） |

### 队列

1. `(a) 957 + 936` —— 0 构建（各 1 文件、`src/` 0 命中），已点名座位 2，`--base 466a44f8ee`。
2. `(b) 944 + 897` —— 要编；`944` 的 `coverage-table.json` 冲突按 §十八.二 由批接住，不重基。
3. `937` —— 单独，12 文件全在 `src/`，要编，独占 20 分钟窗口。

### 六条开发车道（`D-1207-870` ①–⑥）

①②③⑤⑥ 各一条（`955` 流生产者、`894`+`962` 编辑接口记录、`897`→`479`、`943`/`956` 编译期广播、`967` 内核瘦身）；④ 的活已经做完并排在队列里（`944`），不另起。

### 这个点定的三条

1. **`897` 撤**：`Call` 节点的 `calleeOf` 按构造恒为 `nullptr`（`accessesOf` 只送 `NodeKind::Call`，`calleeIdOf` 只在 `Func`/`Bind` 回答）⇒ 队列枝 `d877e1826d` 的 `Resolver::call` 半边是死代码，另一半只是措辞 ⇒ 并入 `479`。
2. **`962` 并入 `894` 是对的**：同一个记录机制的两端（编辑接口不改写记录 / pass 链不产生记录），靶心是"新节点承载了哪些旧节点"，`NamedEdit` 与 `GCGraphDebugRecord` 两头都没有。
3. **`956` 走收窄的 (a)**：拒绝通道从"一个字符串"扩成"名字+参数"，只广播这一类用新形态，另两个使用者保持单参，`DimensionMismatch` 三参模板与运行期不动。

### 一条流程账（今晚四次"编完被尖移动拒"）

根因两条：① 两条批从同一个尖同时起；② `remerges` 只吸收**一次**到站，窗口越长越容易再撞。**处置**：integration 的推送权**一次只给一只手、由我点名**；0 构建批（约 5 分钟）插在长批之间的缝里；要编的批独占窗口。

## 22:00 报点（release-0-3-0）

## 22:00 报点（release-0-3-0）

尖 `6345cbab55`（座位 2 的 `header-install-layout` 落），`develop` 走 197 晋级中。今晚从 `d79b78bb72` 到现在，**七个合并批 + 八个文档批**，两条线没互相等过。

### 落地的合并批

| 批 | 落点 | `builds` | 备注 |
|---|---|---|---|
| `894` | `d765cda7bd` | **1, 76.4 s** | `HOST_NAME=tangshan88`；重合一趟（12 笔不碰构建 ⇒ 没重编） |
| `1011` | `9bcd37c750` | **0, 0.0 s** | 3 文件全在 `test/cases/**/rules/*.cml` 与 `ast_hashes` ⇒ 工具原话 `no compile: none of the batch's 3 file(s) is a path the build reads` |
| `1003` | `ab41a6387e` | **1, 60.0 s** | **一趟里连续重合两次**（`+9` 笔、`+2` 笔，都是我推的文档/卡表批），两次都没重编 |
| （清尾）`host-bare-guard` | `becd0c5f7e` | **0, 0.0 s** | 无构建段 ⇒ 不印 `HOST_NAME`，正确 |
| `header-layering` + `fsh-dev` | `a3bacc9fd4` | **1, 52.0 s** | 一趟里连续撞尖两次，两次都没重编 |
| `997` + `fsh-dev` | `70c0359098` | **1, 70.7 s** | `coverage-table.json` 批内自愈（`exit 1 → 重生成 → 通过`） |
| `header-install-layout` | `6345cbab55` | **1, 61.1 s** | **`1017` 修后第一次真验（见下）** |

**`C-1210-1017` 修后第一次在重合趟上验过**：尖 `6345cbab55` 那趟，日志整行 `merge-batch: pushed 6345cbab55… to integration`、同刻 `ls-remote`、`MERGE_BATCH_RESULT.tip`、`summary.tip` **四处逐字相同**，镜像行同值。此前六对夹具（`d42e312bed/d85303e1ad` … `f62b59cf0bd1/70c0359098`）都是旧形状："不重合 ⇒ 自报等于真推；重合 ⇒ 自报停在第一次建树的那一格"。今晚新增两条形状：**一趟里重合两次**、**`cannot lock ref` 不是批被拒而是尖在几秒里又动了**。修复由决策者给（`fsh-dev bd133efd33`），卡面已补"验收在重合趟上做"。

### 落地的文档批

- `1205b6acf0`：JIT 两页改成**编码器实际走的路**——自尾调用是"实参槽写回形参槽 + 跳"，不是一次 `call`（`x64_backend.cpp:1551-1560`，原注释 `no call instruction, no new frame`）；OPER/CAST 走 `MirOp::CallHelper`，helper 从 `slots[0]` 取 `Frame*`、**不接受 r9**；**所有字节偏移删掉只留形状**（这一批 0 构建，没有新的 `jit_asm` 输出可以引）。
- `64d1927e79`：按 `D-1207-928` 把 `internal/archive/board-items.md` **移出树**（−6722 行），三处引用一并改掉、不留指路句（`git grep board-items` 现在 0 命中）。`internal/` 余量从 **93 行回到 6815 行**、文件 289/300。
- `421a144e61` / `b0af973910`：卡表与事项记录（第四对夹具、双重重合、夹具口径）。

### 判据线的产出（今晚最值钱的部分）

- **头文件分层的尺子加到第零层**：`template`/`concept`/`constexpr` 的体**不是候选**（模板定义必须在头里，与调用者、与链接边无关）。今晚两条被判"可挪"的正是模板（`hasPayloadOf`/`uriOf`），抽取脚本只认 `^inline`、把 `template` 行留在原地 ⇒ `unknown type name 'Graph'`。
- **L4 的三个失败面各有实测名单**：跨产物边界（`camel-cpp` 只链 `-ldl`）、跨同树 target（`tiles/scalar_expr.cpp` 不链 kernel `rtdata` 对象）、跨 OBJECT 库（`tiles-*-check_objects` 只链第三方库）。
- **`half.h` 三个函数改判"不可挪"**，理由写进头里（现在时、无时间线）；`node_operator.h` 3 个里 2 个是模板、1 个（`fillKindOfType`）挪成，构建绿、三状态读数逐字相同。
- **死码四面扫**（0 构建）：10 条"有写点无读点/孤声明"，**面④ 一把推翻 61 条假死机器**（`camelRegisterPass_*` 各 2 处、实际由生成表调用）。七条能干净删的立 `task-746`；两条立卡：`C-1210-1020`（`Statistics` 三个容器**采了不输出**）、`C-1210-1021`（`girDraftNodeOrigins_` **只进不出**）。

### 预算

`lane-slimming` 批 2 次构建、用了 3（第 2 次是自己的脚本把命名空间写错），按"事实换构建、自伤记名下、不追"记账。此后三条活把预算压了下来：**死码 7 条 1 次**（纯删除，单侧读数合法）、**族的 facts 枝 2 次**（第 1 次是 `ModuleUnit` 是 private 嵌套类型、只能从调用点读）、**编译期值覆盖核查 0 次**（纯读数）、**onnx 闭包差 1 次**（探针只计数不改判定，省掉了本来要的第二趟）。**今晚没有把构建花在"再看一眼"上**；另有一次构建被允许但不花：一批纯删除的"改前侧"我不批，改成"结构证据 + 0 命中 + 一份同 TU 的 A/B"。

### 在飞与队列

- **座位 1**：正在跑 **197 晋级**（`start --publish` 返回 rc=0、detached worker；抓尖 `6345cbab55`、`develop` 是它的祖先 `9d63afb3b2` ⇒ 可快进、无"补 198"风险）。落定后起 `987-A2@7ffc5ff67a`（2 笔、26 文件、构建输入 24、`merged 2`）→ `1001@c461549dec`（7 笔，configure + 全量重编）→ `996@c25bd25dad` → `one-optimizer-entry@a19f5dad52`。
- **座位 2**：停手（"带发布的晋级在跑时不动 integration"）。队列 `header-loop-frame@3f9b4b9b62` → `jit-dead@89035a7052`（2 笔）→ `dead-writes@b41e8fa439`（11 文件 `+0/−45`）→ `jvp-comment@0b0de3e178`（2 笔，只改 `jvp.cpp` 两处注释）。
- **待合的新枝**：族的 facts 枝 `6525f1aa5cfc`（2 笔；`Reference("RuleSet")` 1 → 0）。**这条排在座位 2 队尾之后**。
- **六条车道在跑/待交回**：`lane-witness`（落后 106 笔的死码枝换底，第 3 次构建是最后一趟）、`lane-misc`（`41_resources` 那 38 个算子 URI 按 protocol+suffix 注册表判）、`lane-rules-engine`（规则引擎六项现状）、`lane-enter-shape`（`constas` 收任意参数到哪一步）、`lane-streams`（S0 线性检查与 `tee` 到哪一步）、`lane-oper-shape-guard`（onnx 闭包差，1 构建）。
- **三条新格都是"先报面、0 构建"**：今晚三次出现"要建的东西已在基上"（封闭集合、族的判据、打印器遍历），先量基上到哪一步能省掉一整轮。

### 三条要决策者看的

1. **族的判定不再按类型名认**：`program.cpp` 里 `tag::ofDeclaration(module, Reference("RuleSet"))`（1 行）改成在认族的**同一份声明 facts** 上读 `#calls_its_callee`，改后 `git grep 'Reference("RuleSet")' -- src` **0 命中**；同枝补了能证伪的用例——规则集类型改名 `MyRules` 后 vmap 那条"规则右边不得读模式变量"照样报，断言一字未改；反证是 `jvp.cml` 叫 `RuleSet` 但无该标记 ⇒ 不拒。延伸清单已扫完：这一类全树 **0 处**，只剩 `builder_expr.cpp:252` 的 `Reference("Graph")` 一处"改名会静默"，已开 `C-1210-1023`（按 `D-1207-930` 从 `operator edit` 的返回类型派生，等"值的组装与修改"讨论稿定完一起排）。
2. **"编译期值的封闭集合"本来就成立**：`gct/const_value.h` 一处枚举 + 一条判定，`builder_type.cpp:1228`（含 `visitSpecType` 里 `Buf<f32, const 4>` 那条值实参）与 `gir/builder_generics.cpp:1110` 两处调用；负例 8 处、正例 4 条都在基上 ⇒ 按"已成立"结，**0 构建**。副产物：`nonConstValueWords` 有定义、0 调用点，已开 `C-1210-1022`。
3. **`internal/` 行余 6,752，但文件只余 10**（78,248 行 / 290 文件）——按 `D-1207-928` ③ 我删自己过期的报点页；**文件先见底，要更多余量需要定"删哪一类"**（完成待办行 / 按日期的报告 / 晋级记录）。
4. 今晚我踩了两处并已改进规矩：**文档批不能携带 `src/` 改动**（钩子要求 `src/` 的每一笔都有构建记录）；**报点加页要同笔重生成 `internal/reports/README.md`**（否则"到达自己就让尖红"，座位 2 那趟 619.5 s 是我废掉的）。

