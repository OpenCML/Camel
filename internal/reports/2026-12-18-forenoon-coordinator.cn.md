# 2026-12-18 上午协调者报点（北京时间 10:00 落笔；覆盖 06:00 之后的这一段）

上一页是 06:00 落笔的 `2026-12-18-morning-coordinator.cn.md`（已随落批更新到 277 拒）。本页从 06:00 之后记到 10:00：**276 已发**（07:41:48）→ **180 落**（08:00:44）→ **175 落**（08:08:24）→ **184 落**（08:23:15）→ **277 拒（new crash）**（08:37:04，未发布）→ 定点归因三读（单例/gdb/`taskset -c 0` 500/500 均不复现）→ **D-1218-26 崩溃自报栈在办**；10:00 时无批、无晋级在跑。

## 一、位置（10:00 落笔时）

```
develop        9c3177d2a5730fc8848c1e9aef0439862b7dfeb5（**276 发布 07:41:48**；tag promotion/276；含 182/176/185）
integration    84e015be12dc…（**09:37 崩溃自报栈落点**；此前 7fb61d33a8 08:59 文档批、990dfe6962 08:41、7e91dff06b 08:25 277 起尖、472be90143 08:23 184 落）
queue          无批、无晋级在跑；**277 拒（new crash）未发布**；在办：lane-loop-delivery（277 新崩所有权修，D-1218-27，树 @ 5f9854f7bd）
publish 树     Camel-wt\publish @ 3cd8293b66（276 记录）；merge-seat-1 @ 84e015be12、merge-seat-2 @ cf916eecfb（均空闲）
```

## 二、晋级：276 发、277 拒

- **276 发**（07:30:42–07:41:48；job `20261217-233042-9c3177d2`，tip `9c3177d2a573` = 182+176+185）：all 后端、479 plans；8900 例 / 8648 pass / **181 红** / 66 skip / 5 known；**0 新红 / 0 新崩 / vanished 1（`native.rewrite_wrong_arity`）/ unread 0**；基线回落 274 all 表；卡表 250 条。发布：develop `9c3177d2a5`、tag `promotion/276`、记录 `2026-12-18-promotion-276`（`d169c4fd84`）合并落 integration `3cd8293b66`（p1 `9c3177d2a5` + p2 `d169c4fd84`；R056/R084；retention 丢 273 留 274/275/276）。
- **277 拒**（08:25:42 起、08:37:04 done；job `20261218-002541-7e91dff0`，起尖 `7e91dff06b`，run `20261218_082545_50692_97i6`；**all 后端**：`generic.cpp` (cxx) + `runtime.cpp` (shared)）：479 plans、**8900 例 / 8647 pass / 182 红 / 66 skip / 5 known / crashed 1**；`new_reds 0`、**`new_crashes 1`**、`vanished 0`、`unread 0`、`attributed 0`、`unattributed []`；判词原文 `verdict: new crash`；`new crash: linear.loops loops.fault.fvm`；`1 red(s) turned red this reading under an existing card: linear.loops loops.fault.fvm (C-1216-63)`。**未发布**（工具未重跑、没动锁；develop 仍 `9c3177d2a5`、无 tag `promotion/277`、无 record 枝）。
  - 崩溃原文：`[crashed] linear.loops/loops.fault.fvm: a signal ended it (signal=SIGSEGV) -- a red of its own, not a timeout`；`expected exit 1, got signal SIGSEGV (rc=139, 529.55 ms)`、`differs from loops.fault.nvm: exit_code`；stderr 先打印 `RuntimeDiag::DivisionByZero 0x04000001`（`test/cases/linear/loops/fault.cml:3:61`）后崩；`core_pattern` 走 apport 无 backtrace；`0/0 re-run timeouts green`。该例在 274/275/276 与 12-16 daily-all 表均绿，首次红；旧卡 `C-1216-63` 只覆盖已修的旧空流缺陷。

## 三、落批：180、175、184

| 落点 | 枝 | 读数与账 |
|---|---|---|
| `00e5f2d2aa` → seal `9ca43189d3` → `51533254cc` 08:00:44 | `lane/rule-engine-180-diag-fail-kinds@fce7216216`（1 笔，基 `0daa10743a`；5 文件 +200/−1） | builds 1、454.2 s、total 683.3 s；host regen 87.3 s；base→tip 6 文件 +202/−2；guards 300/300、84695/85000；trace 4/2/2；读数 180：2 点名 plan all 48/0/24（`catalog.coverage_zero`、`rulings.open_interval_counted` 均 PASS）；树/枝清 + archive |
| `5e3eadce72` → seal `0ee9ce68de` → `ee5865d606` 08:08:24 | `lane/release-0-3-0-stream-case-migration@07fcb49fff`（2 笔，基 `2ff815290a`；5 文件 +17/−13） | builds 0（arrival=read）、total 231.3 s、coverage-table 34.4 s、host regen 49.2 s；base→tip 6 文件 +18/−14；guards 300/300、84624/85000；trace 5/2/3；读数 175：feat `compile.stream` all 121 声明/119 pass/2 fail（旧红）、target pass；perf 1/1 pass；树/枝清 + archive |
| `472be90143` 08:23:15 | `lane/rule-engine-184-cxx-fold-cleanup@1dcddfa7a9`（1 笔，基 `3cd8293b66`；5 文件 +106/−174） | builds 1（profile）、81.8 s、total 296.3 s；host regen 77.0 s（生成物已当前，无额外提交）；base→tip 5 文件 +106/−174；guards 300/300、84626/85000、edge 49/49、layer 22/22、uri 133/133；trace 2/1/1；读数 184：5 A 全 PASS（fvm + all 后端）、`camel_passes` all 57/52/5/0、`feat/opt` fast 四后端 14 红全在 276 表、0 新红 0 崩；树/枝清 + archive |

三笔的枝已删、树已清、存档标签：`archive/rule-engine-180-diag-fail-kinds-fce7216216`、`archive/release-0-3-0-stream-case-migration-07fcb49fff`、`archive/rule-engine-184-cxx-fold-cleanup-1dcddfa7a9`。

## 四、277 新崩的定点归因（D-1218-23/24/25/26）

- **单例不复现**：`loops.fault.fvm` 单 entry 在尖 `7e91dff06b` 3× 全 PASS（runs `20261218_084017_57404_4bmp` / `20261218_084120_3496_vgil` / `20261218_084220_52268_sdt6`；33.7/31.9/37.9 ms；`RUN_EXIT=0`）；276 尖 `9c3177d2a5` 1× PASS（run `20261218_084509_47556_i89q`；34.2 ms；首轮被 stale-tool 拒、`-AllowStaleTool` 按 276 自带工具读）。
- **gdb 无栈**（host `tangshan88`）：用 277 同一二进制 `a968001fdb11`（slot build-0，HEAD `7e91dff06b`）与同一命令 `camel --diag-format short -t 4 test/cases/linear/loops/fault.cml std::fvm`（`-t 4` 来自 runner：nproc 32 / jobs 8）：直跑 3× + gdb 1× 全 `exit code 01`、期望的 DivisionByZero 已打印、无 signal、`No stack.`；276 尖同命令 gdb 同样 exit 1、无栈。
- **单核争抢时序也不复现**（D-1218-25）：`taskset -c 0` + `-t 4` + `gdb -batch`（`bt full`/`info threads`/`thread apply all bt`/`info registers`）循环 500 次，**500/500 无崩溃**（279 s，≈0.56 s/次）；`Cpus_allowed_list: 0` 已核；循环时 load 10.65→8.52，串行单进程。
- **277 那次的环境**：`-Kind promote -Reserved` 整快层 all 后端、jobs 8、**load 15.24**；该例 `child_ms 525.6 / slot_ms 537.8`（单例 ~32 ms 的 ~16×；同 plan `.nvm 31.8 / .jit 48.2 / .prl 52.9` 正常）；host_fate 判 `crashed`。
- **区间改动排除**：180 的 `RangeWithoutEnd` 显式码 `0x00022A`、无挪位（D-1218-24 撤该嫌疑）；184 只动 opt 路径（该例只跑 fvm）；175 是 case/test；余 docs。→ 定性为**潜伏/负载相关或宿主/runner 环境**。
- **D-1218-25/26 口径**：等静态车道交回、不再加定点读；不起压力层、不重起 277、host_fate/工具不改（负载下的崩溃仍是我们的崩溃）。当时给静态车道的首要假设（故障报完后 fvm worker 线程仍在跑、读到析构对象）**已被交回推翻**：`std::fvm` 无 worker pool，`-t 4` 只填 `Context::maxThreads`、只有 tensor/`std::prl` 消费（gdb `No threads.` 与代码一致）；gdb 默认关 ASLR、500 次串行不能排除布局敏感 UAF；529 ms 是负载下墙钟，不是因果证据。
- **静态车道交回（`lane-loop-delivery`，只读；树 clean、未提交）**：主候选（高信心、代码确定；栈未证）——CLI runtime sink 的 `Error` 限 0（`src/tools/camel-cli/main.cpp:307-311`）→ 首条 runtime fault 经 `RuntimeErrorReporter::report()` → `checkLimits()` 抛 `DiagnosticsLimitExceededException`（不是 `Diagnostic`）；`pass.cpp:2932-2937` 的 `Diagnostic` catch 才 `FrameActivities::clear()`，`2939` 的 limit catch 只 `throw;` 不清 → loop 未关闭的 activity/悬挂 frame 活到静态退出；main 打印诊断后 `return 1`，`Context`/`GCGraph` 已析构，`ClearActivitiesAtExit`（`frame_activities.cpp:30-45,59`）才清表 → `ActiveFrameStore` → `Frame::releaseHeldCounts`（`exec_plan_store.cpp:257-299`）读已销毁 layout/execPlan 或给已 finalize 对象还计数 → SIGSEGV。历史上 `420a138ac8`/`fc8c1d58eb`/`1700997bd1` 均为“某条退出路径没清 activities”，`fc8c1d58eb` 的 `catch(Diagnostic)` 在 CLI Error=0 下收不到；1/8900 的地址布局敏感 UAF 与“8 并发时出现”不矛盾。
- **D-1218-27（决策者，改口径）**：不做 catch 补行（同族第四次）→ 改所有权：pass 入口作用域守卫析构即 `FrameActivities::clear()`，覆盖正常/各类异常/limit 等所有退出路径；收掉 `2932`/`2939` 等手写 clear；`ClearActivitiesAtExit` 调试构建对残留表项断言（又有寿命越界持有者）、Release 不再析构它们；判别读 ① 无 gdb 串行 200–500 次（默认 ASLR）② valgrind/ASan 或 `MALLOC_PERTURB` ③ 探针（exit/limit catch 表项数）；证据与修一起交回；落后下一趟正常晋级。
- **根因确证（seat-1 判别读 ①②，D-1218-26）**：无 gdb/默认 ASLR 串行 300 次 **0/300 崩**（全 rc=1，9 s）；**`MALLOC_PERTURB_=165` 串行 300 次 300/300 rc=139**，每次先印 Diagnostic 再崩（71 s）；valgrind 未装；gdb 逐帧栈（单线程）：`#0 Frame::releaseHeldCounts(bool)+79`（`rax=0xa5a5a5a5a5a5a5a5` 释放填充）← `#1 ActiveFrameStore::~` ← `#2 InterpreterRegionActivity::~` ← `#3 _Sp_counted_ptr_inplace<…vector<unique_ptr<StreamActivity>>>::_M_dispose` ← `#4 FrameActivities::clear()` ← `#5 ClearActivitiesAtExit::~` ← `#6 __run_exit_handlers` ← `#7 __GI_exit(status=1)` ← libc start。276 尖 `809c06681f8b` 同探针 **3/3 崩、逐帧同栈同 `rax`** → 退出期 UAF、276 已存在（非 180/184 引入）。无 perturb 时内存未被毒化，故单例/500 次/整层偶发都“看起来干净”；探针 `MALLOC_PERTURB_=165 ./camel --diag-format short -t 4 test/cases/linear/loops/fault.cml std::fvm` 当前 100% rc=139、修后应 rc=1。日志 `D:\Temp\diag26-*.log`。
- **D-1218-28（决策者）**：验收判据加一条——修后 `MALLOC_PERTURB_=165` 串行 **300 次 0 崩**（276 尖对照照旧崩）；每日整树（已批的那趟）加 `MALLOC_PERTURB_=165` 环境跑，**只归因开卡、不进晋级闸、不改晋级读数环境**（卡 **C-1216-189**）；run-tests 该环境变量改动归决策者工具侧（车道顺手做则交 diff 给决策者看，不入车道提交）。
- **所有权修已交回（`lane/release-0-3-0-fvm-fault-crash @ 5f9854f7bd`，树 `fvm-fault-crash` clean，1 笔、父 `990dfe6962`、未推/未换底；3 文件 +135/−33：`pass.cpp`、`frame_activities.cpp`、`frame_activities.h`）**：两处 pass 入口（`applyRegisteredPass` 的 `pass->apply/applyFrom`、`applyPassesDetailed` 每遍）加 `PassExecutionScope`（`constructPass` 之后构造、先于 pass 析构）；进程级深度守卫，只有最外层离开清 `FrameActivities`；删 `reportPassFailure`/Diagnostic catch 手写 clear（limit/Diagnostic 只重抛）；`FrameActivitiesAtExit` Debug 按残留表项/未完成 activity 计数断言、Release 弃置非空表（不跑 activity/`ActiveFrameStore` 析构）、空表静默；`FrameActivities::clear()` 仅守卫调用。**探针**：修前 `totalEntries=1 totalActivities=1`；修后 Debug fault/正常均 `entries=0 activities=0` 无断言。**判据**：修后 Release `MALLOC_PERTURB_=165` 串行 **300 次：300/300 rc=1、0 SIGSEGV、0 其他退出、300/300 印 DivisionByZero（46 s）**（修前 300/300 rc=139）。**点名读**（Release `-NoBuild` 读 `5f9854f7bd` 安装）：`linear.loops` 173 条 168 过/5 红（全 276 表已有）、`faults`+`entry`+`diag_options` 89 条 85 过/4 红（`entry.error_json.*`，276 表已有）、`loops.collect.oom` 4/4、`runtime.pass_call_in_program` 5/5 → **0 新红、0 新崩**。风险：Release 弃置分支/Debug 断言未用强制残留用例触发；守卫深度与表仍进程级（同进程并发多 Context 未覆盖，超出本卡）；按令未整树/未重跑 276/未重启 277。**已起 1 条合并批（seat-1）**；落点后叫 seat-2 起 `promote.mjs start --publish`。
- **D-1218-30（决策者）**：所有权修收下（判据达标、手写 clear 已收）。自报的进程级风险记卡 **C-1216-190**（不挡）：**`FrameActivities` 表归 `Context` 所有（随 Context 析构），守卫只管它自己那次执行；进程级静态与 `AtExit` 清理整个删掉**。

## 五、崩溃自报栈（D-1218-26，lane-misc）

- 让崩溃自己报栈、不靠 apport：camel 主程序装 `SIGSEGV`/`SIGBUS`/`SIGABRT` 处理器，`backtrace()` + `backtrace_symbols_fd` 直写 fd 2（只用异步信号安全调用、静态缓冲、首行标记）、写完恢复 `SIG_DFL` 再 `raise`（退出码照旧 139/135/134）；**所有构建都在、不挂 `CAMEL_PROFILE`、正常路径零开销**；`test/tools/run-tests.mjs` 的 `[crash backtrace]` 直接读 stderr 这段（决策者本条授权）。
- 派 `lane-misc`（`lane/misc-crash-stack-handler`，树 `crash-stack-handler`，基 `990dfe6962`，事项 misc）；卡 **C-1216-188**；不跑整层/压力、不重起 277。目的：下一趟正常晋级（带静态车道的修或这件）若再撞上就有栈——不是重跑碰运气，是带着取证手段的下一趟。
- **lane-misc 交回（`lane/misc-crash-stack-handler @ 7349b0d6b7`，基 `990dfe6962`，7 文件 +167/−10，树净、未推）**：`crash_report.{cpp,h}`（Linux 下 SIGSEGV/SIGBUS/SIGABRT → `write()` 写 `[crash backtrace] signal=<name>` + `backtrace()`/`backtrace_symbols_fd` 到 fd 2；64 帧静态数组 + 主线程 64 KiB `sigaltstack`；`sigaction(SIG_DFL)`+`raise(signo)`；非 Linux 编译期 no-op；无 `CAMEL_PROFILE`；启动时三条信号任一已被其他运行时接管则三条都留给原处理器）；`main.cpp +2`（在 `camelHomeProblem()`/`initialize()` 之前装）；`CMakeLists.txt +1/−1`；`crash-backtrace.mjs` 加块提取、`run-tests.mjs` 有块即跳过 core/gdb helper（无块保留 fallback）、5 条断言。Release 构建 30.2 s；**真实 SIGABRT**（`runtime.invariants.node_body_of_a_node_without_one_is_refused`，run `20261218_091141_47736_jc33`）：handler 块+符号帧进 stderr、无 apport/gdb 追加；`-RunCamel` 仍走 core fallback（exit 134）；正常 `loops.fault.cml std::fvm` rc=1、stderr 327 B、无 handler 标记；`loops.fault` 四后端 pass（run `20261218_091431_748_uxdt`，5.5 s）。风险：只实测 SIGABRT 134（139/135 同路径未单独触发）；`sigaltstack` 仅主线程；sanitizer 接管的构建跳过自报；`backtrace()` 首调可能分配；`-RunCamel`/`host-core-backtrace.sh` 旧注释未动。`run-tests`/`crash-backtrace` diff 已发决策者过目。
- **D-1218-29（决策者，落前补两处）**：① `installCrashReport` 里先调一次 `backtrace()` 预热（首调加载 libgcc/分配，放信号里不安全）；② `MALLOC_PERTURB_=165` 跑 `loops.fault.fvm` 实测 SIGSEGV 路径（枝基 `990dfe6962` 的退出期 UAF 还在），确认 stderr 出 `[crash backtrace] signal=SIGSEGV` 块 + `Frame::releaseHeldCounts` 帧、附原文。为此**批停在落前**：`camel-remote -Cancel`（run `42532-20261218092240` exit 10，未推、无落点、seat 复位 `7fb61d33a8`；**白编 build 22.4 s / total 69 s 记协调者**）；lane-misc 补两处给新 sha 后重起批。`camel-remote-install-and-crash.test.mjs:106` 既有失败归决策者开卡，不挡这批。
- **已补并实测（lane-misc `b529a91c1c`，仅 `crash_report.cpp` +4；父 `7349b0d6b7`、基 `990dfe6962`、`990dfe..HEAD` 7 文件 +171/−10；树净未推）**：`MALLOC_PERTURB_=165` run `20261218_092508_16172_h94y` exit 139，stderr 先 DivisionByZero 后出 `[crash backtrace] signal=SIGSEGV` 块（`Frame::releaseHeldCounts`、`ActiveFrameStore::~`、`FrameActivities::clear` 具名；`+0xee3088`/`+0x3a3c46` 按栈位对应 `InterpreterRegionActivity::~`/`ClearActivitiesAtExit`）；无 perturb 对照 run `20261218_092638_44280_pmtp` rc=1、0 标记；SIGABRT 仍报（run `20261218_092822_38528_tr9w`，1 pass）；SIGBUS 未单独实测。批 09:31 重起（`lane/misc-crash-stack-handler@b529a91c1c`，seat-1）。
- **落点 09:37:03（seat-1；批 09:32:02 起，total 300.5 s）**：`84e015be12dc6f031bb7ac5bb2f514769d6ca7ee` = merge `753ead3502`（p1 `7fb61d33a8`、p2 `b529a91c1c`）+ seal `f80aee3071`（coverage-table +3/−3）；**builds 1 = 61.9 s**（含 camel-cli 链接；tool version `753ead3502ae`）、host regen 83.4 s；guards 300/300、84640/85000，其余 49/49、133/133、22/22、1/1；trace 5 commit / 3 read / 2 merge 未读、0 traces；base→tip 8 文件 +174/−13（7 lane + coverage）；moved 8575→8575（0 增删移）；seat-1 按序清树 `crash-stack-handler` → `archive/misc-crash-stack-handler-b529a91c1c` → 删本地枝 `lane/misc-crash-stack-handler`。

## 六、文档批与记录

- 07:48 `42e6d8360c` → merge `d373c5956a`（180 落点记录 + 报告；**报告页曾每行重复两次**，08:01 重建修掉）；08:01 修 `a21b556b16` → merge `2ff815290a`；08:03 `070d2cbb07` → merge `13ea09baa1`（180 落点）；08:11 `1fd03bd135` → merge `4b3e233f4b`（175 落点）；08:25 `9c6f9a2d5a`（带 `2200ab8ad7`）→ merge `7e91dff06b`（C-1216-186 + 184 落点 + 队列）；08:41 `2bcc09443b` → merge `990dfe6962`（277 拒 + C-1216-187）；08:59 `fc17d6af0e` → merge `7fb61d33a8`（定点读 + C-1216-188 + 事项 stage/history）。全部纯 `internal/`、合并形状、trace 0。
- 文档枝临时名 `tmpdocspushNN`（`tmp` 因既有 `refs/heads/tmp/*` D/F 冲突不能用；本次用到 42–48，均已删）；docs 工作树 `tmp-docs-push` 单写者。
- 记录：卡 **C-1216-186**（D-1218-22，不挡，待派）、**C-1216-187**（277 新崩，含定点读）、**C-1216-188**（崩溃自报栈）、**C-1216-189**（每日整树加 `MALLOC_PERTURB`，只归因开卡）；事项 rule-engine/release-0-3-0 stage 与 history、misc branches/history 均已更新。
- 批账：崩溃自报栈 1 条批 09:22 起、09:23 被 `-Cancel` 终止（未推、无落点、白编 22.4 s，记协调者）；落前补 `backtrace()` 预热 + SIGSEGV perturb 实测后重起（09:31:5x）；**09:37:03 落点 `84e015be12`**（total 300.5 s、builds 1 = 61.9 s）。
- 留存清理：新增本页使 `internal/` 文件数 301/300；按「能更早就更早、无引用」退役 `2026-12-15-morning-coordinator.cn.md`（正文在提交历史），`reports-index.mjs` 重生成（含本页）；现 **300/300 文件、84863/85000 行**、`guards` 0 over。

## 七、值守与清理

- 主检出 `D:\Projects\Camel` 未动；docs 工作树单写者；`fsh-dev` 尖 `84c1776b6b1b` 未带（本段无批合它；纯 docs 不影响）。
- 在办树：`fvm-fault-crash`（lane-loop-delivery，基 `990dfe6962`，@`5f9854f7bd` “Give pass execution ownership of unfinished loop activities”，未交回）；`crash-stack-handler` 树与 `lane/misc-crash-stack-handler` 枝已随 09:37 落点清（archive `archive/misc-crash-stack-handler-b529a91c1c`）；`docs`（单写者）；`merge-seat-1`/`merge-seat-2`/`publish`（座位，空闲）；旧证据树 `clock-arrival`/`docsgen-axis`/`has-aux-third` 未动。
- 遗留：`Camel-wt\stream-type` 目录仍被锁（worktree 元数据已剪、枝已删），等解锁再清。

## 八、下一步

1. **lane-loop-delivery（D-1218-27）已交回 `5f9854f7bd`**：所有权修 + 探针 + perturb 300/300 rc=1、0 崩 + 点名读 0 新红 0 新崩；**1 条合并批在办（seat-1）** → 落点后 seat-2 起 `promote.mjs start --publish`（下一趟正常晋级，277 重起；崩溃自报栈已带）。
2. **lane-misc 已落**：崩溃自报栈 `84e015be12`（09:37；含 `backtrace()` 预热 + SIGSEGV 实测）；清树/枝 + archive 已做；下一趟正常晋级带着取证手段（若再撞上崩溃有栈）。
3. 277 保持未发布：develop `9c3177d2a5`、无 tag/record、integration 跟随文档批；**不重跑碰运气、不起压力层、不重起 277**（D-1218-25/26/27）；下一趟晋级按正常节奏起。
4. C-1216-186（D-1218-22）待排；C-1216-187/188/189 已落/随在办；C-1216-190（D-1218-30，表归 Context，不挡）待派；卡表旧行清理（181/183/71/185）归决策者时机。