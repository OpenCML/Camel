# 12-11 凌晨报点（05:45 北京时间）

本页汇总 12-10 22:00 至 12-11 06:00 之间 integration 的到达、各车道交回、以及本夜定下的工具口径。读数一律贴原文，口径一律贴出处。

## 一、integration 到达

```
a56b72dedb  C2b：835（算子键按元数登记）+ 846（static-slot 读去重）  merged 2 / skipped 0 / builds 1, 256.2 s
11de940118  文档批：internal/backlog.md +19 行、internal/collab/rules.md +48 行（合并形状推）
```

晋级：`03149d030e`（185）之后第一趟（186）在 `11de940118` 上起跑；`develop` 停在 185，186 出账后快进。

## 二、本夜进队列的枝

| 枝 | sha | 规模 | 位置 |
|---|---|---|---|
| `lane/C-1210-844-kernel-builtin` | `8ae14be20d` | 49 个 rename 对 | C3 |
| `lane/C-1210-833-rule-key-one-source` | `3378c5ff89` | 8 文件、2 行 `ast_hashes` 重录 | C4a |
| `lane/C-1210-707-stream-activity` | `9920640684` | 13 文件 `+258/−63` | C4a |
| `lane/C-1210-852-index-predicate` | `4c4612743b` | 8 文件 `+61/−32` | C4b（基是 `3378c5ff89`，必须后合） |
| `lane/module-cache-cmc-readback` | `fdaeb1a2f1` | 6 文件 `+300/−33` | C4c |
| `lane/C-1210-855-857-misc-literals` | `2c57fee21e` | 26 文件 `+179/−81` | C4d |

`fsh-dev @ 3b863d379`（`headers.mjs` 的成员规则放宽到 `^test/passes/`）随 C4a 进。

## 三、交回与判据

### `707` 流活动：从 `.cml` 今天不可达

`src/compile/src/gir/builder_control.cpp:3471-3476` 把"`for x in s` 且 `s` 是流"一律送 `buildStreamLoop`，生成的是 `while` + 步进函数条件 + 无 iterable ⇒ **不产生 LOOP + 流空间**，于是 `exec_plan.cpp` 的计划侧 `cursorSlot` 今天写不下来。⇒ **注入打不红不是结构托着，是入口不存在**。三条读数（三后端全元素、两并行帧互不串位、注入必红）的缺因记为"今天没有生产者"，判据保留，卡不结案。

产品侧自测 pass 撤出：`-Entry` 报 `Unrecognized graph rewriting/scheduling/translation pass 'std::streamactivity'`。精确原因：`std::` 的 pass 名字走生成表 `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp`（由 `scripts/generate-pass-kernel-registry.mjs` 从 `CAMEL_PASS_KERNEL` 宏生成），宏加了而生成器没跑 ⇒ 清单列得出、解析不到。自测体可从 `git show 8f37489b54:src/kernel/core/exec/stream_activity_selftest.cpp` 取回，形态改为 `test/passes/` 测试侧模块（`C-1210-858`）。

### `852` `__idx__` 判定：反向红在"该拒的没拒"

编译器侧代码里的 `__idx__` 一处不剩（只剩 4 处注释与 `operator_names.cpp` 表的那一行）。反向读数（判定恒答 false）红在 `index_axis.axis_one_too_far`：`expected exit 1, got exit 0` —— 越界读被放过，正是该判定失效的样子；`x[i]` 仍 PASS 是必然。覆盖面缺口另开 `C-1210-867`（写侧 `v[i] = e` 无用例）。

### `855/856/857` misc 三件

- `855`：`std::profile` 遍名与 `opstats` 收成常量与一个取全名函数；读数 `[PASS] error.wrong_type_read_before_the_pass_builds 31.05 ms`（该条先认遍名、再从声明读参数类型，任一处写错即红）。
- `856`：覆盖记录改"记名单不记数"。脚本算出 **5**，手写曾是 **10** ⇒ 原闸 `missing.length > 10` 实际不设防。改后两向红并点名到码：`pinned coverage: 0x04000033  RuntimeDiag::FieldNotFound has no case asserting it and no line in the record: …`。
- `857`：`guard-count:` 收成 `scripts/lib/guard-count.mjs` 的写/印/读三个函数；18 个脚本改前改后 stdout **17/18 逐字相同**（差的一个只是扫描文件数 361→362），`guards.mjs` 报 `0/0/0/0`。`autodiff-parity` 那一行未当堂量（车道树无可读安装），批后在宿主上取。

### `cmc-readback`：仍必要

那 6 个文件在它原基与当尖之间逐字节没变（`git diff --stat` 空）⇒ 零冲突换底到 `fdaeb1a2f1`；尖上 `containerWouldBeReadBack`/`readBackUnit`/`rememberUnitInTheCache` 全树 0 命中、`writeUnitCache` 在 `src/` 无调用者 ⇒ 整笔都还欠着。读数 6/6 与探针 7/7，`headers --check` 的红因是基早于规则落地。

### `851` 未写界限：四处抄件收成一处

`camel::core::rtdata::isUnwrittenBound(type, word)` 落在 `src/kernel/include/camel/core/rtdata/tagged.h:40`（`isNullValue` 旁边；该头本来就 include 了 `tuple.h`，`asNullable` 可见 ⇒ 零新 include、`check-layer-includes` 逐字 49）。四个读者各留自己的回答形状（`optional<int64_t>`／双层 optional／`ConstArg`／`bool`），那段被抄四遍的解释文字从 4 份收成 1 份：`git grep -l 'the null slot is the zero slot' -- src` 改前 4 个文件、改后 1 个。

读数：改前/改后同一 harness 两绿，`test/plans/feat/compile/generics.plan.toml` 的 `std_like`（`xs[1..]`，`verify_script` 逐字含 `[4, 5]`）两次都 PASS；反向（谓词 `void` 支答 false）2 红：`end left out: []`（应 `[20, 30, 40]`）与 `std_like` 的 `[4, 5]` 变 `[]`。**红在"算出来的值变空"上**，与 `852` 的"该拒没拒"互补，两侧判据都有读数。预算 3 次构建（改前/改后/注入），余下靠本地 `clang++ -fsyntax-only` 过四个 TU。

### `854` 删 `attempt` 变换：四面上零命中，一处"活的消费者"同笔收掉

`kAttemptTransformUri` / `resolveAttemptTransformType` / `attemptFunctionType` 改前全树 4/4/5 → 改后 `src scripts test docs` **0/0/0**（其余 3 处是 `internal/` 的记录）；只为它存在的 `kFaultIsolationName`（`"attempt"`）一并删；`std:mark/attempt` 全树 0；6 文件 `+23/−100`。`docs/technical/33_fault_isolation.md` 一处悬空引用同笔改成"现在是什么"。

一处**活的消费者**按检查器自己的话收掉：`scripts/stdlib-reference.mjs` 的 `EXCEPTIONS` 对它留着两条，而 `exceptionProblems()` 两个方向都比对，成员消失时会报 `take it off the table and say in the commit what made it readable` ⇒ 同笔删两条、并在提交说明里写这句。读数：`gen-registrations --check` 末行 `every table in the tree is what the sources say`；点名 `consistency/attempt` + `compile/tagged` 两份计划 `total 165 / pass 61 / fail 0 / skip 104`（skip 全是后端未选）。`operator-uses` 的 `exit 3` 是 report-only、`guard-count: check-operator-uses 0`、54 条与本笔无关。

另报不改并另开卡：`docs/technical/33_fault_isolation.md` 全文 519 行仍把 `attempt(f)` 当可写算子描述 —— 那是 `fd9013f94d` 之前就有的过期页（`C-1210-868`）。

### `861` 结卡：它记诊断、有读者、有用例，而"没记"的前提是旧承接方式的读数

`resources.cpp:3312` 落在 `commitViolationDiag` 里，是 `CommitCheck::Exclusive → PassExclusiveOutsideAtomic` 的映射。pass 路径**记**：`reportCommitViolation`（`:3337-3349`）把它记进 `rtmDiags()`，调用点 `pass.cpp:2965-2970`（捕获 `GraphCommitRefused`，抛出点 `draft_session.cpp:2574`/`:2942`），读者是运行器的 `expect_diagnostic_name`（`run-tests.mjs:4013`）。用例 `compile/atomic.plan.toml:294-300` 按名字 + `0x040001B3` 钉住，且整树读数里 `atomic.refused_commit_is_a_diagnostic tier=fast status=pass`。

`C-1210-655` 说这拒绝"一条诊断都没记"——那是**"拒绝被 pass 自己 catch 并打印"的旧承接方式**的读数；`5205ddb44b` 加了 `test::atomic_refusal` 让拒绝逃出 pass 之后才有记录与断言 ⇒ **655 的前提在今天的树上不成立**，处置是结卡，不是改代码。`graph::commit` 那条"不记"是 `resources.h:809-815` 写明的答值语义（`commitViolationMessage`，"No sink"），不是漏记。

## 四、本夜定下的工具口径（已进 `internal/collab/rules.md` 卅八–四十二）

1. **`node-kind-switch` 的 `guard-count-changed` 只在 `camel-remote` 的 checks 段落产出**（`reportOnly` + 要 `compile_commands`）⇒ 批不产这个数；要"逐批"只能逐批起趟，默认改"并集一趟"（`--changed-since <今天第一批之前的尖>`）。
2. **共享槽位每趟进场都恢复**：回执里 `[provenance]` 的 `restored … discarding N change(s)` 是别人的未提交改动被丢掉 —— 丢掉的是工作，不是读数；本夜两次。
3. **`merge-batch` 没有推前打断点**：要停在推之前只能 `-Cancel -CancelCheckout '<worktree>'`；不 kill 本地 node。
4. **自检条目分层不同**（`known_reds`/`slow_reds` 在 fast）：`-Entry` 混层被拒；`RUN_EXIT=2` 且无 `[SUMMARY]` 是"没跑"，不是"跑红"。
5. **"路走不到"要证明走不到**：产品侧 `std::` pass 走生成表；流循环走 `buildStreamLoop` ⇒ `cursorSlot` 不可达。

## 五、任务板

`completed` 50 条删掉 49 条（`task-530` 仍挡着一条 `pending`，删不掉；解依赖属元层）。`pending` 19、`in_progress` 187 一条未动。板子现 214。新派 8 张已指派：`task-610`–`task-617`。

## 六、卡

本夜新开：`848`（EACH 走流，前置=流空间有生产者）、`849`（`autodiff.loop_branch_in_machine.fvm` 已知红）、`850`–`857`（审查 A1–A6 与 misc 三件）、`858`（自测搬 `test/passes`）、`859`/`860`（`slice_sub` 输出文本、`isSliceBoundType`）、`861`–`866`（审查 B1/B2/B3/B5/B6/B7，待派——分支闸已关：未合 `lane/` 枝 30 条 > 20）、`867`（写侧下标用例）、`868`（`33_fault_isolation.md` 过期页）。

只读判词三条已出，都不是"改代码"能直接答的：

- **`861` 结卡**：那拒绝在 pass 路径上**记诊断且有读者**（`reportCommitViolation` → `rtmDiags()`；`atomic.plan.toml:294-300` 按名字 + 码钉住且绿），而 `655` 说的"一条诊断都没记"是**旧承接方式**的读数 ⇒ 处置是结卡，不是改代码。
- **`862` 判 (c)，比"走不到"更硬**：`builder_atomic.cpp:203` 的 `!nodeIsCurrent(value)` **按构造为假**——同一行更前的 `nodeGraphOf(value)` 内部已 `fromRef` + `GUARD`，前一项为假时它必然为真；句柄真过期时先中止的是那条 GUARD，所以挪位置也没收益；块记录自己持有 `shared_ptr<DraftGraphBuilder>`，句柄不可能比 draft 活得久。处置：删条件与那段注释，注释改成"这三项判空句柄 / 不是这张图 / 不是句柄类型"。
- **`863` 判 (b)**：`isGeneratedGraphName` 的两处调用**是判据不是措辞**（`program_emitter.cpp:662` 决定哪些图种成根、`:288` 决定产物里的标识符基名），而 `_` 可作标识符起始 ⇒ `func f__g_7__()` 合法且图名就是它 ⇒ **用户名的图被当成编译器起的**（`graph_id.h:42-43` 注释自己承认这一路）。改成图的性质；**口径按 (甲)**：性质叫 `nameComesFromSource()`，问"这个名字能不能追到一处源写法"——泛型实例 `mod::map<Int>` 由源声明名派生 ⇒ `true`（行为不变），只有 `__g_<id>__` 与它的派生名 ⇒ `false`。**创建时置的一位，不是扫描；派生名继承这一位。**
- **`864` 判 (a)**：`c6768b39ec` 放宽的是**三条**（提交说明只写 two），其中两条已被后代 `d952a87911` 收紧成"必须要块行"。仍带二选一的三条要收紧，**决定性的理由是**：放宽后"`freeWorkerSlots()` 恒返回 1"这种回归会**通过**（线性分支恰好断言 `free === 1`）——那不是容错，是把该验的读数量成了通过。

### 夜末三件

**一、`850` 的第五到第七次构建买到"计划位在 `Call` 节点上恒为 0"。** 反向注入怎么改都绿，先查出"这个位今天只有 `nvm` 读"（`fvm`/`gotovm` 在字节码编译期问图），换成 nvm 探针后**两态都红**——排查到根因：`try` 块体是**经函数值的间接调用**（`Call` 节点），而计划位的填充走 `calleeOf`，`calleeOf` 只认 `Func` 节点 ⇒ 位恒为 0、边界不开、故障外泄。**这是这条活自己造成的回归**，基数对照（第 7 次）证明基上程序输出是对的。修法是"位 ∥ 问图"（位只省一次问图，不改变答案），**默认值绝不改成 1**。教训写进交回：**加一个计划位之前先问"这条路径上计划期有没有这个信息"**。

**二、`844` 的批卡在"搬了生成物、没搬生成物清单"。** 四趟批全失败（前两次的失败原文被管道吞掉，第四次用 `cmd /c … 1> … 2>` 才抓到）：`fatal: pathspec 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h' did not match any files`。`merge-batch` 的清单**从被合的那棵树读**（`readGeneratedList(ref)`，注释："a batch can itself change this file"）⇒ **工具没错，是枝漏一步**。枝主补一笔只改 `scripts/generated-files.json` L76/L82 两条 `file`，并给了一条直接证据：**按清单逐条 `existsSync` ⇒ `entries: 79`、`missing: 0`**。旧路径在 `internal/reports/` 的历史页里还剩 5 处，**保留**（记录页写的是当时那棵树）。

**三、`853` 的反向不红，是"没人守"而不是"判据无效"。** 帧字节数返回成 `real + 1` 后 `para/handoff` 仍 10/10 绿 ⇒ **这个数没有任何用例钉**；`adopt` 的等式 GUARD 只比"缓存与自己那份函数的答案"，也比不出两处写法分叉。处置是开卡 `871` 补一条**直接比较**的钉，不是"改到有人红"。

### 夜末新口径（齐五条，已进 `collab/rules.md` 四十四–四十八）

判一条红"有没有卡"要**先剥后端副本后缀**（55 条里 8 条是 `.<back end>` 副本，逐字比会误报成无卡）；**文档批取尖要带显式 refspec**（`FETCH_HEAD` 第一行不是 `integration`，本夜因此切错基线撞了三个 `modify/delete`）；**共享槽位上 `-NoBuild` 不可靠**（别人一次进场就重编，探针构建不能隔趟复用）；**反向打不红分三种**（测不到 / 结构托着 / 没人守），处置各不相同；**"按构造为假"要写出蕴含链**，比"没用例走到"硬，处置是删条件而不是挪位置。
## 06:00 之后的补正（同一夜）

**一、C4b 推 6f397e22e（852 进尖），check-operator-uri-literals 仍 373/373、moved-entries 8126→8126；844 的 C3 正在跑，merge-tree rc=1 的唯一冲突是生成物 coverage-table.json，按"生成物照常进批"处理，不手动解。**

**二、844 是整夜唯一一处守卫计数上涨，根因是"搬家没把认为它在哪的清单一起改"。** 搬 47 个文件到 src/kernel/builtin/** 后 check-operator-uri-literals 从 373 涨到 812（+439）；守卫棘轮按"与它所合的尖"比，于是整批被拒、什么都没推。补笔两处共三件事：HOME_TREE 改到新根；jp-parity 的活读路径（不改则落尖后硬失败）；选中清单与覆盖表重生成，另加 6 处注释里的旧路径。**教训记作"搬家三问"：谁在生成它、谁在检查它、谁在按路径找它——两次漏的都是后两类。**

**三、分支闸短期压不下来：未合的枝条条有活。** 13 条"已合并且无工作树"的旧枝存档后删（打标 13、删 13、回读逐条合格），但剩下的未合枝用 git cherry 逐条判过，**全部带 +，没有一条的工作已进尖** ⇒ 删枝会丢活，"未合 25 条"这个数只能靠合并降。

**四、两处"卡面与枝上事实不一致"是读数债。** 其一是枝上有真改动、卡面却已结（LOOKUP 行从 
o rule 变成带计数，新调 lookupRules，而尖上同一组字符串全 0 命中）；其二是"状态格比正文旧"（正文写了交回、状态格还写待派）。判这一类要两处原文并列，不替对方裁决。

**五、两件方向已定**：名字"从源里来"这个性质放在图的**调试记录**里（名字与名字的来源同住、随源图整体抄、只有冷读者问），不放执行侧的每版本载荷；内核登记表按"一个入口一张表"拆成三张（事实种类 / 内建模块工厂 / 执行器工厂），执行器工厂今天挂在 context 上，按设计页字面走会改语义，因此本卡选"不改语义"那条，并把页与代码的出入报给决策方。