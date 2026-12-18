# 杂项

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `misc`：杂项）

立项，当前阶段：开发。不值得单独立项的小事各追加一条，办完写一句结果。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `devices-warning`：不写 --devices 且落到主机时报一次警告）

立项，当前阶段：开发。负责人 2026-11-30 定，设计原则 13.4 放置一条。

## 2026-11-30T14:18+08:00 协调者：枝与远端的清理

（原事项 `misc`：杂项）

13 条 `ahead 0` 的枝逐个「打 `archive/lane/<名>-2026-11-30` 标签 → 核树（status 0、树 HEAD=枝尖、无未跟踪）→ `worktree remove`（未用 force）→ `branch -D` → 复核」，释放 10 棵树、跳过 0 条；判断「无活会话」用 `panel.running` + 宿主 `/proc/<pid>/cwd` 三证。远端非 `dm/`、非 `*-dev` 只剩 `main`/`develop`/`integration`（删 27 条，晋级不再往远端推 `record/*`）。

## 2026-11-30T14:18+08:00 协调者：原则 13.4 已改，落码与文档同步派给 misc

（原事项 `devices-warning`：不写 --devices 且落到主机时报一次警告）

不写 `--devices` 时首选 0 号卡、无可用卡由主机跑、**第一次落主机警告一次并写明原因**（没有设备 / 驱动或运行时编译库加载失败），不悄悄回退；写了 `--devices` 是要求、缺了是错误。整枝（含文档）已随 `78c3799d09` 进尖。落码位置：`ProbeOutcome == Unavailable` 且 `#gpu` 作用域、每轮一次；两条用例（无卡机器上的警告原文 + `--devices cpu` 下不报）；同步 `docs/cli.md`、`cli.cn.md`、tiles README；不改 `capability.cpp` 默认逻辑。

## 2026-11-30T14:36+08:00 协调者：`traces-prose` 换手（上下文耗尽交回）

（原事项 `misc`：杂项）

`lane/traces-prose`（9 笔、落后 122）原经手人 `lane-editview-commit` 因上下文耗尽交回，枝上无未提交改动（`status` 0）；改派 `lane-parked-rebase`（换底机器）换底 + 收尾：`!` 按机械判据（差异只在 `@@` 头/行号 ⇒ 同义重放），枝上跑 `check-process-traces --range` 与 `check-doc-links --citations`（检查器不动），注释行数变化导致 `line/column` 上移就单独一笔、不许改断言数值。
同时让 `lane-editview-commit` 把 `inline-use-gate` 树切到 detached，释放它占着的 `lane/docs-examples-self-contained`（那条枝已由 `cap-probe` 做换底），并交一件单一判据的小活（`node scripts/work.mjs` 核 43 个事项解析 + 我改的 9 项 `stage`/`hands` 有无矛盾）后退场。

## 2026-11-30T14:42+08:00 协调者：`iv-draft-identity` 判「留着」

（原事项 `misc`：杂项）

`lane/iv-draft-identity@fa5ee61c20`（14 笔）与 `lane/exit-path-crash` 比：**前者有 14 笔不在后者里**（`rev-list --count lane/exit-path-crash..lane/iv-draft-identity` = 14，反向 337）⇒ **不是被取代的枝，内容仍独有**，暂不存档删。判法：等 `lane/exit-path-crash` 落地后，再问一轮「它的 14 笔是不是都已被别的枝覆盖」，是则打 `archive/lane/iv-draft-identity-2026-11-30` 后删；不在它落地前删（删了就没有对照物）。

## 2026-11-30T15:05+08:00 协调者：已合并的文档枝回收

（原事项 `misc`：杂项）

`docsgen/*` 里**已完全合进 integration 的 19 条**，删了 15 条（内容都在尖上，删枝不丢东西）；**4 条删不掉、留着**，因为它们还被工作树检出着：`docsgen/test-time-breakdown`（`Camel-wt/effect-audit`）、`docsgen/w11-quant-timing`（`Camel-wt/jgir-accesses`）、`docsgen/iv-record-refresh`（`Temp/lane-each-collect`）、`docsgen/w4-take-and-run`（`Temp/docsgen-w5`，那条是提速车道在用）。等这些树释放再删；**不去动不是自己的树**（铁律 11/12）。

## 2026-11-30T15:46+08:00 决策者：阶段

（原事项 `lang-docs-sync`：语言文档跟上裁定）

立项，当前阶段：开发。

## 2026-11-30T15:46+08:00 决策者：读数

（原事项 `lang-docs-sync`：语言文档跟上裁定）

核对 28 条 11-16 以后的语言层裁定，缺口 8 处（函数值文本、println 交回 void、fail 种类是普通实参、each/find/race、atomic 与 sync、循环头状态可省、Range、NaN 负载位），另加负责人 11-30 定的模板字符串一处。dm/lang-docs 两笔（d59338620d 中文、cb0a53a13f 英文）补齐九处并对齐中英分歧。续做：count_words 改 loop、两个新示例登记待实现、var 与闭包捕获一组按 11-15 的裁定重写。关键字表与文法等 each 写法那条分支合入后统一改。

## 2026-11-30T16:43+08:00 三平台 `frontend.ast_record_changed` 新红查因（`lane-block-hash` 交回，我摘要）

（原事项 `misc`：杂项）

**结论**：不是记录不一致，也不是 `missing`/`mismatch`/`gone` —— 是**CI 的检出里没有基**（无 `origin/develop`、无 `develop`、浅克隆无 `HEAD~1`），`scripts/check-ast-hashes.mjs --changed` 按纪律**拒绝跑**（exit 2，"a run that did not read the tree has no stale count to report"），计划期望 `exit 0` + 一句 `0 stale` ⇒ 三平台同形红。

**证据**：run `46377849828`（workflow `CI`、`release/0.2.49`、push、failure、10m32s、`2026-11-30T07:58:39Z`、sha `9ea375b2bc`）；三平台 `[FAIL] frontend.ast_record_changed` —— linux job `141709534245` @ `08:02:32Z`（161.93 ms）、win `141709534236` @ `08:06:11Z`（1.17 s）、macos `141709534280` @ `08:06:40Z`（269.60 ms），四行 stdout 三平台逐字相同（`no ref origin/develop` → `what this checkout can resolve: FETCH_HEAD 9ea375b2b` → `name the commit your branch was cut from` → `refusing: …`）。

**记录内容一致的对照**：`origin/integration` 语料内 `.cml` 4457 / 记录行 4927 / **缺行 0**；`origin/main` 与 `origin/develop` 4454 / 4924 / **0**（记录行 = 语料 `.cml` + 227 条 probe 行；`internal/` 下 168 个 draft 不在语料）。旁证：构建机宽跑 `-Check ast-hashes` = `ast hashes: 4926 file(s) checked, 0 stale`（尖 `21eb0fb424`）。

**为什么构建机晋级 98 没红**：晋级 97 记录 `tier: fast`、`scope: test/plans（整棵计划树）` ⇒ 这条**在**晋级面上；差别在**检出**——构建机是完整仓库，`resolveBase` 的回落（`develop` 或 `HEAD~1`）能解析、读 0 个 changed 就 exit 0。

**修法（决策者 `D-1130-272` 定为 (甲)，元层归他）**：`--changed` 的基改用 `scripts/lib/changed-base.mjs`（`CAMEL_TEST_BASE` → 与 `origin/integration` 的合并基 → `origin/develop`），三者都解析不了时**退回整份读取并在 stdout 明说**；那条明说的行命中现有 `expect_stdout_matches`，计划期望不必改（最多补 `desc` 一句）。具体三处：`check-ast-hashes.mjs` 的 `resolveBase()`（`:375-421`）末尾 `refuse` → 三行打印 + 整份哨兵；`:442` 让哨兵落成 `null`；`:361-374` 补回落语义注释。代价：无基的机器上从"读 diff"变"读整份"（闸主机实测 1.09 s、load 32；`timeout_ms=30000` 够）。

**教训**：`--changed` 写死默认基 `origin/develop` 这件事，本身就是"改动基"的**第二份定义** —— 与 `dm/promote-absent` 带来的 `changed-base.mjs` 重复，两处定义必然漂移。

## 2026-11-30T16:55+08:00 读数：`devices-warning` 交回；(a) 裁决给格 5 读数

（原事项 `misc`：杂项）

`lane/devices-warning@061edbdd3b`（原 `docsgen/devices-warning`，只改名）：警告挂在 probe 答 `BackendUnavailable` 的那一处、每进程一次、只在"这轮想要设备"时报；`tiles.plan` `90 / 84 pass / 0 fail / 6 skip`（`devices.fallback_warns_once`、`devices.cpu_selection_is_silent` PASS），`--changed` `3169 / 3158 / 2`（pg96 那对）无新增红，`docs_links` 27/27。`device_startup.one_device_named_missing` 因构建机 8 卡全被占而 SKIP，等空卡补读数、`skip_unless` 不动。另：格 5 的基线读数走"按名核对"（基线树上 `--changed` 是空差分、按设计取不到），两条 `probe.ssa_path_write.*` 是新加的计划 ⇒ 判为新增红，按决策 (a) 改成断言现状的 PASS 用例并在注释里指缺陷。

- 2026-11-30: `lane/commit-walk` and `lane/struct-keyed-access` are registered here because no
  work item's name appears in theirs and no item's title decides them; **归属待判** -- move each
  into its own item's `branches` once someone can say which item it served.

- 2026-11-30: 两条登记在此的枝已各自立项，不再挂在本事项下：
  `lane/commit-walk`（`one commit walks the graphs it can change`，`src/kernel/runtime/draft_session.cpp`，ahead 1 / 落后 96）
  立项为 `commit-walk`，"一次提交只走它能改到的图，而不是整个闭包"；
  `lane/struct-keyed-access`（`Refuse a by-place read of a struct at the commit`，5 个文件、含一条 opt 计划，ahead 1 / 落后 96）
  立项为 `struct-keyed-access`，"结构体的按位读取在提交处被拒绝"。两条都不在 integration 里，也没有被别的落地取代
  （`git grep struct_keyed_access origin/integration` 空），所以是两件待做的活，不是两条可删的旧枝。

## 2026-11-30T18:40+08:00 卡片两张（`lane-oper-shape-guard` 报，不修）

（原事项 `misc`：杂项）

1. **`npm run fetch-ort` 的 `fetch()` 没有超时/重试**：今天在构建机上挂住 >10 分钟没下来（轮子落在 `/tmp/ort.whl`、SHA 对得上），最后靠另一棵树里那次 fetch 的产物把 `.cache/onnxruntime/1.30.0/linux-x64/` 播好，build 才拿到钉住那份（成员 `sha256 c902c70b…` = 钉子成员）。**属工具面**，已报决策者。
2. **`benchmarks/tools/probe_ort_capabilities.py` 在 `test/plan-selection.json` 里没有规则**：这次因为别的文件同批才被选中 11 个 plan。记一行卡片，等有空车道补一条选型规则（`plan-selection.json` 属测试计划选型，归决策者那边定规则；车道只报现象）。

## 2026-11-30T19:40+08:00 读数：`devices-warning` 换底完成（新尖 `12e772f788`）

（原事项 `devices-warning`：不写 --devices 且落到主机时报一次警告）

起枝基底跟到 `origin/integration`（`40486930f6` → `8830edaa0a` → `2a3ae8004f`），`git rebase origin/integration` 无冲突；旧尖 `061edbdd3b` 打 `tmp-dw-pre-rebase` 防丢。
4 笔：`gate: a run without --devices that falls back says so once, and says why`、`docs, tests: the device is named by its ordinal…`、`gate: account for CAMEL_TIME in the environment-switch ledger`、`docs, stdlib: the @example machinery reads the lines under a tag…`（9 笔 `@example` 中间态压成 1 笔，压前后树一致）。
自查：`diff --stat origin/integration..HEAD` = **23 个文件、全是自己那组**；区间**无别人的路径**；`status` 0；**无 `record:`/`gen:` 提交**。
```
tiles 计划（-Tier fast, jobs 16）: total 90, pass 84, fail 0, skip 6, wall 4.0 s
  [PASS] devices.fallback_warns_once / [PASS] devices.cpu_selection_is_silent
--changed（-ChangedBase 尖, -Tier fast）: total 3208, pass 3196, fail 3, skip 8, known 1
  红 1/2: transpose_loop_escape.two_values_of_two_kinds.nvm / .int_is_a_zero_tangent_space.nvm   ← pg96 逐字同名
  红 3:   frontend.ast_record_changed   ← 工具拒绝，不是红
```
**裁定（我）：`frontend.ast_record_changed` 按环境限制记账，不算新增红、不重跑。** 原文两行：
```
[check-ast-hashes] --base 2a3ae8004f…: this checkout has no ref 2a3ae8004f… (git rev-parse --verify --quiet answered nothing)
[check-ast-hashes] refusing: a run that did not read the tree has no stale count to report      exit 2
```
根因：宿主车道 checkout 只有 `FETCH_HEAD 40486930f` 与 `HEAD~1 203620cb6`，解不出基底；本枝未改 `scripts/check-ast-hashes.mjs`（`git log origin/integration..HEAD -- scripts/check-ast-hashes.mjs` 空）。**正确读数在合并位/晋级那边取（那里有完整 ref）**；装车时 `ast_record` 若红，那才按新红处理。
⇒ **新增红 0**；`one_device_named_missing` 仍 SKIP（构建机 8 卡全占）。新尖已记队列（排 `exit-fork-handoff`、`prl-stats-param` 之后）。

## 2026-11-30T19:40+08:00 决策者：已合入

（原事项 `lang-docs-sync`：语言文档跟上裁定）

`docs/language` 按近期裁定改过一轮，随工具车合入（92e3d6e6db）并进 develop。以后某条裁定要改语言文档，归那条裁定所在的事项，不再挂在这里。

## 2026-11-30T19:55+08:00 决策者：合并

不值得单独立项的小事，每件追加一条、办完写一句结果。

由 `misc`、`devices-warning`、`lang-docs-sync` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：读数

`devices-warning` 交回：枝 `lane/devices-warning@f9227995dd`（一笔、11 文件 363+/10−，旧 4 笔形态留 tag `archive/devices-warning-4commits-20261130`）。判据一/二：`[PASS] devices.ordinal_this_machine_lacks_is_an_error 445.19 ms`、`[PASS] devices.fallback_warns_once 641.31 ms`（断言前缀 `warning: tiles: no device for a #gpu scope, so the host runs it`，`warn-once`/`cpu-silent` 两形状同文件）；判据三：`docs/cli.md`/`cli.cn.md`/`src/stdlib/tiles/README.md` 同步在 diff 里。`-AsMerge` = `total 199 / pass 192 / fail 0 / skip 7`、`TREE_STATE=clean`、`merge_exit=0`、`--changed` 新增红 0。
**但缺两行不能当免读单车**：没有 `[INFO] --as-merge: N plan(s) read whole against <sha>`、没有 `.lane` 记录路径+字节（给的 `CAMEL_RUN 13625a1cf` 是运行编号）⇒ 已让它补；补不齐按普通车排（合并位重读）。
不属于本事项、已单列未并：`5aba2d6cad`（CAMEL_TIME 进 environment-switch ledger）、`814f002c45`（`@example` 机制读标签下的行）——两笔在 tag 里可取。

## 2026-11-30T19:53+08:00 协调者：devices-warning 的第二读（只读）

排队中的 \lane/devices-warning@f9227995dd\ 做了独立第二读，判词**可以上**：
- 记录 \D:\Projects\Camel\.git\camel-read\f9227995dd12….lane\（650 B）：\ase=6bc484a2e4\、\dirty=0\、12 个 target、\	otal 199 / pass 192 / fail 0\（7 跳过，5 份 \gpu/*\ 计划是最可能来源），与 19:34 的交回逐数一致。
- 交付 1 笔 11 文件 \363+/10−\，无 \internal/reports/**\、无 \
ecord:\/\gen:\ 独立笔（\st_hashes.txt\ 随因）。
- 基落后于当尖 ⇒ 合并位换底重读，常规路径。

## 2026-11-30T20:04+08:00 协调者：RQ3 求导比读数（工作站单组，不与 88 主机相比）

lane-witness 在**工作站**跑完 RQ3 三个程序的 grad/fwd（	iming.json：
ounds 300、warmup 20、processes 7、	hreads 1、核 2–5、掩码 0x3C、High、高性能计划；[load] 37→50 ⇒ **非独占单组**）。页首钉的提交是 **52f47b6df0**（取脚本与构建时的尖，enchmarks/rq3/autodiff 16 文件、	iming.py 7929 B；edb834871 是之后才到的尖），config Release、dirty false。

`
grad/fwd（每进程 300 轮中位数之中位数；方括号为七进程极差）
rnn_varlen        camel 13.33 [13.29, 13.37]   jax_eager 18.06 [17.81, 18.18]   jax_scan 3.11 [3.01, 4.06]
adaptive_ode      camel 34.52 [33.76, 34.91]   jax_eager 20.32 [20.12, 20.37]   jax_scan 2.86 [2.75, 2.91]
early_stop_train  camel  8.01 [ 7.95,  8.12]   jax_eager 14.30 [14.18, 14.32]   jax_scan 1.39 [1.39, 1.40]
`
环境：jax 0.12.1 / jaxlib 0.12.1 / 
umpy 2.4.3 / Python 3.12.1（ffinity: null 是 Windows 无 os.sched_getaffinity；绑核由 PowerShell 做，核号记在页里）。

归档：D:\Temp\e3-archive\CC2027\eval\results\rq3-autodiff\rq3-autodiff-timing.cn.md（2244 B）、	iming.json（125445 B）。同目录"对错与残差"部分**引用未重跑**。

结论（页上一句）：**"梯度比前向慢 N 倍"在三个程序上都成立，但 N 差一个量级**（Camel 13.3×／34.5×／8.0×；同机 JAX eager 18.1／20.3／14.3，jit+scan 3.1／2.9／1.4）⇒ 只能支撑"每个程序与每个系统各自的 N"，**不能给一个笼统倍数**，也**不与 88 主机读数相比**。

## 2026-11-30T20:15+08:00 协调者：这一条已落，读数补记

上面"修法（D-1130-272 甲）"那段是**修法落地前一分钟**写的，读起来像待办，实际**已落**：scripts/check-ast-hashes.mjs 现在走 
esolveChangedBase()（:309-321）——基解析不了时打印 [check-ast-hashes] --changed: base unresolvable (…), read the whole record 并**整份读取**（scripts/lib/changed-base.mjs 见 5966ba5b52、0e8aaf9943 落了 --changed 那段）。

**现场读数（本轮核）**：宿主上 -Plan test/plans/feat/parse/frontend.plan.toml -Tier fast → [PASS] frontend.ast_record_changed、	otal 7 / pass 7 / fail 0、RUN_EXIT=0；--base nosuchref 仍 xit 2（手给错名照旧拒跑，没松）。

**另一半没修、也不归我们**：internal/tools/camel-remote.ps1:396 的 -ChangedBase 默认 origin/develop、:622-634 把它以 --base <sha> 交给检查器 ⇒ 车道检出里没有该 ref 时照旧 xit 2（19:40 devices-warning 那条红出自这里）。要改它、或让它改问 changed-base.mjs，**属元层（决策者那层）**，已报。

## 2026-11-30T20:29+08:00 协调者：erify 是源码目录形态的一格（不补 .cml、不删清单项），并记一条 CMake 子集构建缺陷

**判定**：CMakeLists.txt:286 的 CAMEL_ALL_MODULES 里的 erify **不是旧账、也没有任何程序 import 它**——它以"源码目录形态"存在：src/stdlib/verify/ 只有 CMakeLists.txt、	ranslate.cpp、	ranslate.h，目录自己的 CMakeLists.txt:4-8 写明"It is not a Camel module … not a .cmo, the one place it is called from is modules/rewrite"。

**机制**：CMakeLists.txt:316-318 的 oreach(_module IN LISTS _camel_modules) add_subdirectory(src/stdlib/) **同时是"要 dd_subdirectory 的目录名表"**；erify/CMakeLists.txt 用 PARENT_SCOPE 交出 CAMEL_VERIFY_SOURCES，src/stdlib/rewrite/CMakeLists.txt:10 消费它，清单里 erify 排在 
ewrite **之前**正是为了让变量先设好。唯一真实调用方是 src/stdlib/rewrite/module.cpp（:64 include，:4004/:4493/:4634/:4847 四处 camel::verify::）。

**⇒ 结论**：删这一格 = 
ewrite 缺 	ranslate.cpp、四个调用点链接失败；不补 .cml（它不是语言模块，不注册算子）。**清单保留。**

**顺带记一条缺陷（CMake 元层，报决策者）**：CMakeLists.txt:304-313 的 -DCAMEL_MODULES=<子集> 只 dd_subdirectory 被点名的模块 ⇒ -DCAMEL_MODULES=rewrite 时 erify 不进去、CAMEL_VERIFY_SOURCES 未设、
ewrite 缺 	ranslate.cpp、链接失败；完整构建不受影响。

**另一条记录**：lane/graph-inline-args（7545c099dc，3 笔）**作废**——尖上已有 inline(t, at, fn, args)（rgs 为单节点或节点数组，src/stdlib/graph/txn.cpp:947 起 givenArgs），枝上是另一种"变长实参"形状；同一特性两种对外形状属语义选择，不排车。标签 rchive/graph-inline-args-1130，枝暂留（等离开工作树后删）；枝上剩两笔用例/文档另行判价值。
## 2026-11-30T21:20+08:00 协调者：交接
两辆小车交回：①lane/misc-tensor-when-import@455cab34e0（	ensor.cml:25 加 is_function）已落尖 6d9f3f8ecc；②lane/module-ref@3827a1325d——模块把自己的 pass 当值，按模块名 + pass 名解析，只 3 个文件（	ake_module_pass.cml 23+、pass_as_value.plan.toml 15+1−、st_hashes.txt 1+），计划 eat.modules.pass_as_value 13/13、-AsMerge 119/119、.lane 337 B、新增红 0。交回自报了一处**期望错**：xpect_stdout_exact = "taken: f" 漏尾部换行（程序输出是 	aken: f\n），改成 "taken: f\n" 并入同一笔未推的提交，程序输出逐字节未变、不是放宽判据。

同一天同一形状的另一例：CustomRule 的 ExitTypeMismatch 与 opt::inline 的 PassInternalError 都要按"正常工作"修，不用具名拒绝收场。
## 2026-11-30T23:05+08:00 协调者：
module-ref 车换底重读，E8 车换底只留基准笔
- `lane/module-ref@48c771fa1d`（基 `6c973be4d8`）：三件套 `A take_module_pass.cml` / `M pass_as_value.plan.toml` / `M ast_hashes.txt`，+38/−1；`.lane` 337 B、`commit` 与枝尖一致、`119/119`、新增红 0；`[INFO] --as-merge: 3 plan(s) read whole against 6c973be4d83a` 与基一致。`ast_hashes` 那一行是**新用例必须有的记录**，不是"改了 `.cml` 没重录"那类缺口的重复。
- `lane/e8-heldgraph` 换底撞两处冲突，根因不是"别人改了我改的文件"而是**实现已整批在 integration 上且更新**（`36d7ce2f7f` 与 `d4ad815798` 同题；36 文件里 27 个逐字节相同、9 个是 integration 多 27 行含 `carriesSeveralWritings()` 守卫）。按 `rebase --onto` 只保留 `benchmarks/e8-commit/` 一笔（`36a3aa5c4f`，2 文件 +235）。它的 `-AsMerge` 构建绿、doc-links 绿，但**计划选择面为空（exit 2）**：`test/plan-selection.json` 没有规则覆盖 `benchmarks/**`；按决策者口径认这个读数、判"免读车"，不生 reading。
- 建枝上游隐患：`git checkout -b X origin/integration` 会把上游设成 integration，一条裸 `git push` 就直推集成 ⇒ 建枝给裸 sha 或立刻 `--unset-upstream`，交回前 `@{upstream}` 应报 `no upstream configured`。（`camel-lane` 里已有这条，是派工没写"先读 skill"。）

## 2026-12-01T01:20+08:00 枝审计交回、陈旧名清理、主检出产物按决策者指令删除
**① 枝审计**（`lane-misc`，页在 `D:\Temp\branch-audit.md`，755 行，命令可复跑；取数时 `origin/integration @ c06817d29626`）：90 个名字来自 `internal/work/**` 的 `branches=` ——**48 陈旧名**（`git rev-parse --verify <名>^{commit}` 不通过）、**23 在办**、**15 已落地**（枝尖是线的祖先或 `git cherry` 全 `-`）、**4 合后笔被改写**（线上有以该枝名为**完整词**的 merge）。四个信号都要看：`+` 不等于"在办"（`dm/test-kinds` 的 `+` 两笔线上有命名 merge）；`git cherry` 只比补丁、看不出"合后改写"。**假阳性**：`lane/block-identity` 曾被 `Merge lane/block-identity-case` 误判落地 ⇒ 信号 4 要求名字是完整词。
**② 清理**：`branches=` 里 **49 个陈旧名已删**（11 个 `item.toml` 各改 1 行，`git diff --check` 干净）；**已落地枝删 6 条**（`commit-walk`、`docs-examples-self-contained`、`iv-block-commit`、`pass-as-function-jit-with-arguments`、`rq2-four-stage`、`struct-keyed-access`、`tools-work-items-merged-state`）+ **带命名 merge 的旧枝 3 条**（`dm/autodiff-a7`、`dm/autodiff-a7-fwd`、`dm/test-kinds`）；**11 条被工作树占着删不掉**（`autodiff-else-if-chain`、`case-threads`、`function-value-signature`、`jit-exec-onto-invoke`、`onnx-append-reverse`、`pass-as-function-3b`、`pass-as-function-step4`、`perf-w-readings`、`w11-ptq`、`editview-commit` 等）——**树不空就不删**（铁律 12）。
**③ 主检出 17 个未跟踪产物按决策者指令删除**（`D-1201-031`：负责人原话"我的主检出随时保持干净即可，有东西可以删"）：15 个 `*.onnx` + `子 目录/嵌套 文件.txt` + `数据 文件 🐪.txt`，连空的 `子 目录` 一并删；删前核过**全是未跟踪、无已跟踪改动**，删后 `git -C D:\Projects\Camel status --porcelain -uall` = **0 行**。**常规检查已加**：每轮报告批看一次该检出的 `status --porcelain -uall`，未跟踪产物直接删；**已跟踪文件被改动则先列改动与来源，不直接 `checkout` 掉**。
**④ 产生它们的测试要修，不只删**（`D-1201-030`+`D-1201-031`）：找出写进当前目录的那几条 ONNX 导出与路径用例，**改成写各自的临时目录并在结束时清掉**；读数三条——点名（计划名+用例名+`file:line` 写文件那句）、**改后跑完当前目录清单与跑前一字不差**、**构建机同核**不再往检出根写。
## 2026-12-01T03:30+08:00 CWD 产物修好并配上"防再犯"自测（`D-1201-030/031/035`）
**17 个产物的三处来源点名完毕**：12 个 `.onnx` = `test/cases/modules/onnx/ort_*.cml` 的 `export_model<out: '名字.onnx'>`（`ort_const_under_as.cml:68-70`、`ort_duplicate_outputs.cml:68/71/74/77`、`ort_struct_casts.cml:92…104`）；2 个路径文件 = `env_paths.cml:18/25`（`cwd + '/...'`，`cwd = get_cwd()`）；3 个 cc 模型 = `trained_mlp.cml:67`、`cc/save_matches_export.cml:21` 的 `get_env('MODEL_DIR') ?? '.'`——**这两份 `.cml` 在当前基线上编译不过**、且两个宿主都给了目录，属**残留**。
**为什么 12 个 `.onnx` 不能改成相对的 `format<dir>`**：翻译趟原文拒绝——`translation pass 'onnx::export_model' refused the graph: the output path … is a value computed by ':str/format', not a constant of the graph; name the model file` ⇒ **只能由宿主给每个用例单独目录**（python 驱动 `cwd=tmp`；sweep 每用例一目录，`scripts/check-plan-refs.mjs#worker`）。**`D-1201-035` ②：导出路径必须是图里的常量这条不改。**
**修法与读数**：`env_paths.cml` 写文件的基目录改成 `get_env('CAMEL_TEST_TMPDIR') ?? cwd`（打印的 `cwd=` 与读回仍同一条路径）；构建机修前从检出根启动 ⇒ `0 → 14` 条，修后 ⇒ **0**；真跑 4,436 用例时 `[TREE] clean … 0 before, 0 after, 1050 directories watched`。
**防再犯（`D-1201-035` ②）**：`test/tools/case-writes-stay-out-of-the-checkout.test.mjs`——**自测进程的 CWD 就是检出**，把 ONNX 用例起在**自己的 `mkdtemp` 目录**里，断言 8 条：camel 在/用例在/**用例 exit 0**/**三个模型确实写进那个目录**（否则"检出里没有"对"没跑的用例"也成立）/检出里没这三个名字/检出 `git status --porcelain -uall` **跑前跑后一字不差**；**反向验证**（把宿主目录那层去掉）⇒ 8 checks / 3 failed（`+ ?? affine.onnx` 等原文）⇒ 它不是空断言。注册进 `test/plans/feat/tools/selfchecks.plan.toml` 一条、`tier = "fast"`（`plan-inventory` 的账本要求：每个 `*.test.mjs` 都要由 `feat/tools/selfchecks` 起；**不跑的自测不算测试**，且这个缺陷对用例自己的判据隐形，只有合并门读得到）。
**两处红都是按门给的路径修的、判据一次没动**：`frontend.ast_record_changed`（改 `env_paths.cml` ⇒ AST 快照变，只重录 `83679309b7a972ef → 3379bdaac64cc643` 一行）；`check-doc-links`（引用要 `文件#符号`，不能写行号 ⇒ 改成 `check-plan-refs.mjs#worker`、`ort_const_under_as.py#main`）。
**`plan_refs_sweep` 的 CPU 预算（`D-1201-035` ①）**：`cpu_ms 359520` vs `cpu_limit_ms 350000`（= `timeout/4`）、`meta.json exit_code: 0`、判据三项全绿 ⇒ **跑完但超预算 2.7%**；**不改计划、不改 runner**，记读数；真要动归决策者。
## 2026-12-01T02:45+08:00 闭包读盒那条用例：四路显式复读全绿；并查出一条**量具口径**——门的默认只读 `fvm` 一路

**① 用例本身（结论：不改任何东西）**：`test/cases/effects/value_made_after_a_call_captures_its_version.cml` 显式点名四路（`-Backends 'nvm,fvm,jit,prl'`）跑 `feat/compile/effects_syntax`：
```
[PASS] callback.value_made_after_a_call_captures_its_version.nvm 44.17 ms
[PASS] callback.value_made_after_a_call_captures_its_version.fvm 38.21 ms
[PASS] callback.value_made_after_a_call_captures_its_version.jit 50.28 ms
[PASS] callback.value_made_after_a_call_captures_its_version.prl 44.77 ms
[SUMMARY] total: 103, pass: 103, fail: 0   RUN_EXIT=0
[provenance] tip a106fa02d6d2… | binary built 2026-12-01T01:07:50+08:00
```
它的断言是**字符串精确**的（`assert(out === '5')`）+ `backends_agree = ["exit_code","stdout_normalized"]` ⇒ 四路每一路打出的都是 `5`。**程序、期望、`backends_agree` 一律没动**；树 0 行、未提交。

**② 这条查出来的量具口径（重要，报决策者）**：`test/tools/run-tests.mjs:1315` 的 `--backends` **默认是 `fvm`**——
```
--backends <list>|all  (comma-separated; default fvm: of the cases that expand over back ends,
only these back ends run, and `all` runs every one)
```
⇒ **多后端条目在默认门里只跑 `fvm` 一路**（`nvm/jit/prl` 根本没启动）。所以：
- `.lane` 里 `callback.value_made_after_a_call_captures_its_version` 只有一行 `.fvm`，这**不是"另外三路也绿"，是"另外三路没跑"**；
- 任何"四路一致"的说法，**只有在显式 `-Backends nvm,fvm,jit,prl` 或 `--backends all` 的读数下才成立**；
- 这与"读不到 ≠ 没变化"（铁律 13）同族：**默认过滤导致"没跑"看起来像"通过"**。
**处置**：不改门的默认（改判据归决策者，铁律 18）；凡是需要在多后端上成立的结论，读数里必须写明 `-Backends` 用了什么。
## 2026-12-01T03:00+08:00 b 类两件的核对结果：b-6 的对象**已被删掉**；树上还有 **77 处顶层 `var`**

**b 类 6（`0,2,2,2,2` 那条断言）**：**没有可改的对象**——那条断言读的是图文档的 `flags` 备忘字，而**备忘位与读它的机制**由 `72da642438`（2026-11-28 18:17，已在 `origin/integration`）一起删掉：`graph.h` 4 行（`kGraphFlagGatesDissolved`）、`draft_session.cpp` 8 行、`gir_canonical.cpp` 1 行、两个测试脚本各 1 行，并从 `cxx_isolation.plan.toml` 删 70 行、`camel_passes.plan.toml` 删 4 行（`git show --stat` = 7 files, 13+/77−）。现在全仓 grep `0,2,2,2,2` / `0,0,2,2,2` / `2,2,2,2,2` **无输出**；`cse.by_cpp` / `.by_camel`（`fold` 同）**断言文字已逐字一致**，唯一差别是报错前缀 `std::cxx::cse: ` / `opt::cse: `——那是**指名哪份实现**，不是两种期望。现状读数：`cxx_isolation + camel_inline`、`-Tier all` ⇒ `37/37/0`、`RUN_EXIT=0`。
**判**：**什么都不加、不提交**（车道建议 (b)，我采纳）——注释里指一个已删的机制会变成幽灵引用；"11-28 删了什么"属于历史，历史在提交信息里。

**b 类 1（顶层 `var`）**：全量扫描 `test/cases/**` + `benchmarks/**` 的全部 `.cml`（行首 `^(export\s+)?var\s+[A-Za-z_]`）⇒ **77 处、65 个文件**：`test/cases` 70（`linear` 23、`modules` 16、`effects` 15、`compile` 10、`opt` 4、`consistency` 1、`tools` 1）+ `benchmarks` 7（`rq3/autodiff` 6、`parallel/cases` 1）。
⇒ `D-1201-023` 的转换**在树上还没落地**（这是事实记录，不是缺陷）；**谁都不许顺手改**，含 `var-paths` 正在改的那 16 条。

**连着决策者 `D-1201-049①` 的判词**：`effects/value_made_after_a_call_captures_its_version.cml` 的盒是**模块顶层 `var counter = 1`** ⇒ 按他的口径，这是"正在删的'顶层 var = 模块资源'残留，`var-paths` 落地后程序本身就被拒" ⇒ **这条不改形状、不标 `known_fail`、不动期望**（四路显式读已全绿）；真正要修的是另一条 `effects/handle_read_after_a_call_in_a_closure.cml`（盒是 `state::Ref`，已在修）。
## 2026-12-01T03:20+08:00 闭包读盒（`state::Ref`）静默错：根因落在一处**只对 `var` 有的规则、对 `Ref` 盒缺一维**

**同源读数（当尖 `a160d8b60eb7` 重建后，与决策者的读数逐字一致）**：
```
原程序 handle_read_after_a_call_in_a_closure.cml
  std::nvm [5 | 1]   std::fvm [5 | 1]   std::jit [5 | 1]   std::prl [5 | 5]
判别实验（闭包造在 call 之前）probe_order.cml
  std::nvm [1]       std::fvm [1]       std::jit [1]       std::prl [5]
```
⇒ 上一版"prl 也是 1"是**旧二进制**，记账消掉；**判别实验把"创建时快照盒内容"这个假设排除**：造在写之前也读 `1`（这次是对的）⇒ 真正的问题是**读被排到写之前**（无冲突边）。

**根因（`src/compile/src/gir/builder_call.cpp`）**：
```
:3258-3263  "A function called directly brings its captured variables with it: the call uses each of
             them, and writes those the function writes, exactly as if they were `var` arguments."
            captured = capturedUsesOf(targetGraph)
:3264-3269  "…a read written before the call was not ordered before it, and a read written after it
             did not take the version the call made."      ← 这段注释已经描述过同一类缺陷
:3271-3300  addArgumentCaptures(...)   把"实参函数值所捕获的名字"并进本次调用的 captured 集
:3288-3290  captures_.find(value.get()); if (end) return;     ← 只并登记过的
:3292       for (origin : summary->second.variables)          ← 只遍历 variables
```
⇒ **`Ref` 盒的捕获既不在 `variables` 里、也没有"读了/写了哪个盒"这一维**：`through_a_closure` 里 `read()` 这次调用**不被记为读 `second`** ⇒ 与 `f()` 那次写之间没有冲突边 ⇒ 读排在写之前 ⇒ 印 `1`；而 `straight` 里的 `state::get` 直接写在函数体里，走普通节点依赖 ⇒ 印 `5`。**同一个程序两种写法、两个答案，正是"值/形状不该决定答案"的又一例。**

**窄版改法（已派）**：`captures.cpp` 的 `capSummary` 为**盒捕获**加一维（这个闭包读/写了哪些 `Ref` 根），在 `:3292` 与 `variables` **并列**并入；**只在 `state::get`/`state::set` 这类盒操作上生效**。验收四条：原程序四路全 `5`、判别实验四路全 `5`、`effects_syntax` 全绿、`-AsMerge` 对最新红表逐名 `newReds=0`；**期望与实现同车**改成 `5\n5`、`backends` 补 `prl`、去掉 "A defect record" 措辞。通用版（所有捕获名都进足迹）影响调度面广，**冻结前不许升**，要决策者裁。
## 2026-12-01T02:34:00+08:00 口径：事项记录里的时刻一律取"提交时刻"，不再手写

**发现**：`internal/work/*/history.md` 里 12-01 之前那些手写的时刻**不可靠**——今天这一轮我连写了五个 `T03:55 / T04:05 / T04:15 / T04:20 / T04:40`，而对应提交的真实时刻是 `02:28:46 / 02:29:33 / 02:31:14 / 02:31:36 / 02:32:48`（相差约一个半小时）。已把这五处改回**提交时刻**。更早的条目里还有 `T04:45`、`T08:45`、`T09:10` 这类晚于当前时刻的值，来源已不可考，**不逐个改**（没有依据的判断不如留原样）。
**规矩**：写事项记录时，标题里的时刻取**这笔提交的 `git log` 时刻**，不凭记忆手写；手写时刻只有在"那一刻有别的证据"（读数文件、`.lane` 的 `created`、宿主日志）时才用。
**另**：`0d90ce5191` 的提交标题写"the round from 01:30 to 03:40"，那个区间也是手写的、不准（实际这一轮约 `02:20–02:35`）；它已推上 integration，**不重写已推提交**，记在这里更正。
## 2026-12-01T02:42:00+08:00 `dm/` 四辆：一辆落尖、一辆已在尖上、两辆撞冲突退给决策者

尖 `4265ebebe0 → 356b08e9a9`。逐辆：
- **`dm/startup-2` 已装**（`merged 1` / `pushed yes`；免读 `31 plan(s), 1 red, 0 new`；换底 `2cb5798b60` 7 笔零冲突；trace `scanned 25 files, 102 comment lines, no trace`；`.lane` `mode=merge` / `base=4265ebebe0` / `dirty=0` / `total=4951 pass=4930 fail=1`）；
- **`dm/cc-supplements @67982547f3` 已在 integration 上**（`merge-base == 枝尖`、own=0）⇒ 无内容可装，跳过；
- **`dm/access-atomic @879873f857`（8 笔、behind 192）装不了**：换底后 `--diff-filter=U` 有 10 个文件，直并 `merge-tree --write-tree` 也 `exit 1` ⇒ 不是手法问题。冲突面：`docs/reference/camel-for-ai-diagnostics.md`、`gct/builder_expr.cpp`、`gir/builder.h`、`runtime/error/diagnostics/messages/runtime.cpp/.h`、`runtime/resources.h`、`runtime/resources.cpp`、`test/passes/test/atomic.cpp/.h`、`parse/golden/ast_hashes.txt`（最后一个是生成物）；
- **`dm/each-syntax @e76313c803`（7 笔）只差一个文档页**：唯一冲突 `docs/diagnostics.md`（另一条同题枝 `varpaths-m1` 也撞它）。
**处置**：合并位不碰 `dm/` 内容；已退给决策者重基——`each-syntax` 那页**取上游 + 重生成**（`docs/diagnostics.md` 是生成物，手工挑两段代码块必红）；`access-atomic` 的 `ast_hashes.txt` 同样换底后重生成。
**教训**：`docs/diagnostics.md` 一条生成物在同一天里撞了**两条枝**（`dm/each-syntax` 与 `lane/varpaths-m1`）⇒ 凡是枝上带这一页的，交回前都要按"落地前那一刻重生成"的口径走（口径已在 `docsgen/` 绿有保质期那条里，这次是它在普通枝上的同一形状）。
## 2026-12-01T02:57:00+08:00 一次差点丢文档的操作（记下来当规矩）

**发生了什么**：我把两个 `docsgen/` 页（论文数字审计、未合枝清点表）并进文档枝时，**HEAD 还停在 `tmp` 上**（上一轮推完忘了切回 `docs/notes6`），两笔合并与一次重生成全落在了 `tmp`；下一轮我又用 `git checkout -B tmp origin/integration` 把 `tmp` **重置**回当尖 ⇒ 那三笔（`64e6c5c11f` 合并、`38dc21a9be` 合并、`d804e3f3c6` 重出索引）**从所有引用上掉下来**，只在 reflog 里。
**怎么救回来的**：`git reflog show tmp` 找到 `d804e3f3c6`，确认对象还在（`git cat-file -t` = commit）；然后在 `docs/notes6` 上**重新做**那两笔 `merge --no-ff docsgen/…` + `node scripts/reports-index.mjs --write`，再把被落在 `tmp` 上的那条事项记录 `cherry-pick` 回来；最后从 `origin/integration` 重建 `tmp`、合并 `docs/notes6`、推。**结果核过**：尖 `cfe907a613` 上两页都在（`git ls-tree --name-only origin/integration internal/reports/`），`pending=0`。
**规矩（三条）**：
1. **提交前先看 `git rev-parse --abbrev-ref HEAD`**：文档提交只允许落在 `docs/notes6`；`tmp` 只用于"推之前那一刻"的合并，**推完立刻切回**。
2. **`git checkout -B <同名>` 会吞掉该引用上不在别处的提交**——`tmp` 这种短命枝上永远不要攒东西，攒了就要先 `merge` 进 `docs/notes6` 再重置。
3. 掉下来的提交**先 `git reflog` + `git cat-file -t` 确认对象还在**，再决定"重做"还是"捡回来"；这次重做比捡回来干净（捡回来会把 integration 的合并带进文档枝）。
## 2026-12-01T03:12:00+08:00 闸开了：未合 26 → 19，删枝 6 条（含一次"活已落地"的判重）

**降下来的路**：批二 4 辆 + `module-ref` 落尖（未合 26 → 22），再按清点判据**存档删枝**到 19。

**删枝 6 条（都先打 `archive/<名字>` 标签再删）**：
| 枝 | 判据 |
|---|---|
| `lane/editview-commit`、`lane/pass-as-function-step4`、`lane/prl-map-fault-order` | `git cherry` **+0**（内容全在尖上，标题逐字对上游的 `*-m1` 合并） |
| `lane/e8-heldgraph` | `ahead=0`，已被批二吃掉 |
| `lane/cc-capture-table` | 9 个文件**逐字**都在 `lane/cc-coverage-table` 的 14 个里，超集已落尖 |
| `lane/edit-block-g` | **活 12-01 02:00 已整体落地**：src 在 `689d7e6fec`、四个 probe 名在 `68b4a5601e`；枝上 3 笔是旧版；红的归属——`editview.sec2_log` 早于枝基（晋级红表 99/102/103 连续有），`sec2_log_effect_exceeds_declared` 是枝自带的新名字没绿 |

**一条判重的方法（这次真正管用的）**：**先问"它的活是不是已经以更完整的形式落地"**——`git log -S'<新符号>' --oneline origin/integration -- <目录>` 指到的提交若改的是同一批文件且更全，就判重/判弃；`git cherry` 只能判"同一 patch 已合"，**判不出"旧版被新版取代"**。
**一条合并位的教训**：`merge-tree` 测到 clean **不等于能并**——测完之后尖又动了（`module-ref` 刚落），3-way 就撞 ⇒ **测完立刻装，装前重新 fetch**；否则让 `merge-batch` 自己重做 3-way。

## 2026-12-01T03:12:00+08:00 闸开后开的两条枝（按 `D-1201-051` ② 的授权）

1. **`lane/opt-fixpoint`**（W10 修法）：`fold_rounds`/`cse` 改"一轮内不动点 + 工作列"，提交点不动，两份实现同步改，`budget` 按轮累计；判据含**新增 4k 档必须返回**。硬边界：**"效应保持说不清就停、报我"**——这一条比绿更重要。
2. **`lane/cc-readings-repro`**（"读数在、程序没了"）：只碰 `benchmarks/`；`benchmarks/w10/` 三个文件**逐字**从 `70fbbaa9d9` 取回并重跑、与尖上 `w10-counts.csv` **逐列比**（不一致即停）；W1 只核 `run_cell.sh` 缺什么、试跑一格，**不发明新驱动**。
## 2026-12-01T05:45:00+08:00 主检出 16 项未跟踪残留：派了判定（未删）
主检出 git status --porcelain -uall 长期显示 16 项未跟踪（ffine.onnx、walk.onnx、子 目录/、数据 文件 🐪.txt 等），车道们"未动它们"但没人判过来源。已派一条车道做只读判定（列清单 + git log -S/grep 判来源 + 三分类建议：删 / 入库 / 加 .gitignore），**不删任何东西**；.gitignore 的改动要先经协调者批。
**风险（判据）**：若测试把产物掉在仓库根 ⇒ 某个测试没在临时目录里跑（缺陷）；若用例输入没入库 ⇒ 别人跑不出来。"未动"不等于"没问题"。

## 2026-12-01T05:35:00+08:00 16 项测试残留判完并删除；🐫/🐪 名字错误改正
**残留位置更正**：那 16 项**不在主检出**（主检出 status -uall 0 行），在池子槽 Camel-wt\console-res；全部 mtime **11-30 23:12**，早于修复提交 3c56fa89bb（11-30 23:49:42）37 分钟 ⇒ **修前遗留债**。判：**删 16/16**（已 git clean -f -- <16 个名字>，删后 status -uall 0 行，未碰那行已跟踪改动 internal/tools/prl-width.ps1）；**入库 0 项**（git grep 证明这些名字只出现在 <out: 写侧）；**.gitignore 不加**（?? 行本身就是警报，因已修且有防再犯自测）。
**名字错误（一字符）**：文档与内部记录把文件名写成 🐫（双峰），而 nv_paths.cml:21 写的是 🐪（单峰）⇒ 按 🐫 grep 现场一无所获。已改：docs/test-plans.md:2396、internal/archive/pending-work.cn.md:449、internal/work/misc/history.md:194（协调者）+ scripts/check-plan-refs.mjs:44、	est/tools/tree-guard.mjs:12-13、	est/cases/tools/tree_guard.mjs:146（车道，lane/misc-emoji-name-mismatch @ e0eb659883，4 处）。自测 	ree_guard 改前改后 rc=0（那条自测在 **slow** 层，-Tier fast 选不中）。
**一个自己踩的坑**：用 PowerShell [char]0x1F42B 做替换时把三个文件写成**空文件**（ConvertFromUtf32 的长度与 WriteAllText 的承接没核），已 git checkout -- 恢复并改用 node 重做，逐个核「替换 1 处、字节数不变」。

## 2026-12-01T06:10:00+08:00 诊断覆盖两条红：补 3 条名钉、删 2 条假码，两门转绿
枝 `lane/diag-coverage-pins @ 0a4985ded9`，只改 3 个**计划文件**（`scripts/` 一个没动，`PINNED_COVERAGE_RECORDED` 仍 16），`+8/−5`。
**两门**：`diagnostics-catalog --coverage-check` rc=1（`4 problem(s)`：2 条"声明了没有用例提及" + 2 条"钉了不存在的码"）→ **rc=0**；`--pinned-coverage-check` `318 of 340 (3 named exception(s), 19 with no assertion)` → **`321 of 340 (… 16 …)` rc=0**。
**19→16 是哪三个**（按引入笔查，不是随手挑）：`689d7e6fec` 带进的 `DeclaredSignatureMismatch`、`DeclaredEffectExceeded`，与 `a6d4f48234`/`96792bbb7f` 的 `JitExecHasNoKernel`；三条都用 `expect_diagnostic_name` 钉在已有用例上（`probe/editview.plan.toml` 两条、`feat/opt/jit_compile.plan.toml` 一条）。**没有调门槛**。
**两条假码**：`RuntimeDiag::First`/`Late` 全仓只出现在那四行计划里，`registry.tsv` 从没有过、也不是改名（用例里是用户 kind `fail('First', …)`）⇒ 删掉"钉不存在码"那半句，保留消息断言与"不出现 a later round"。
**唯一剩红是先在的**：`catalog.doc_is_generated` ⇒ `--verify-doc` rc=1（`docs/diagnostics.md` 落后于 `registry.tsv`，命令只读 registry 与 doc、不读计划），跟着 `17059b116b` 来；处置归合并位：每批装完跑 `--write` 再核 `--verify-doc`，变了随批提交。

## 2026-12-01T08:0x 两条整层红暂时没有车道（按 owner 记在基线页，冻结后第一条）

`internal/reports/red-baseline.tsv` 里 `modules.checkpoints/native_state_checkpoints` 与 `mm.capacity/capacity.fold_clone_limit` 两行写的是"unassigned (first item after the freeze)"：盘上**没有**这两片的在办车道，而按铁律 6（`lane/` 未合 22 > 20）现在**不开新车道**，所以它们**只记归属、不派人**。冻结后第一条活按这两片开。

## 2026-12-01T08:1x 三条真缺陷记在案（两条慢层、一条 SIGABRT），冻结前不修的两条写清理由

**一、`grad_captured_var_written.macro.opt` SIGABRT（`module.cpp:106` `!handle->disposed()`）**
· 二分（`--first-parent`，7 步）：第一个坏的合并是 `65ca2583a8`，它只带进一笔 `b59dcd8fea`（var-paths：顶层 `var` 被拒 + 把 handle 访问键并进资源记账）。
· 一次修复尝试（只改 `placeCalleeCapture` 的判类：`nodeGraphOf(at) == graph`）**无害但不治病**：`.macro.opt` 照崩，而 `handle.read_after_a_call_through_a_closure` 四后端 × 3 次仍全绿（12/12）⇒ 该收窄与崩点无关，已撤销。
· 根因（交回原话）：give-back 的行被摆在**调用点**，而"这个盒子要活到闭包的**最后一次调用**"计划看不见；`loopRepeatingAlong`… 准确说 `loopRepeatingOver`（`exec_plan.cpp:1559`）只回答"位置在循环里重复、值在循环外卖"，回答不了"最后一次读包在一个**被反复调用的闭包**里"。释放点本体在 `applyRefEntriesForLoopExit`（`exec_plan.cpp:2089-2103`），触发在 `applyRefEntriesOfOpenLoops`（`:2126`）。
· 判定：**冻结前不修**（无证据的改动在资源记账上风险大于收益），**留红、不挂 `known_fail`**；论文"求导正确性"一段必须如实写这一条；**冻结后第一条**修。

**二、`trans.cpp/agree_with_fvm` 两侧印两种文本（真缺陷）**
· 178 个程序里 4 个不一致：解释器印签名 `(x: int) => int pure`，生成的 C++ 印 identity `Function(graph=inc, tupleSlots=0)`。
· 候选笔 `4741f73119`（11-30 13:44）把解释器侧 `print.cpp` 改成签名口径，并同笔加了三个 `function_value_text_*.cml` 用例，但**没碰生成侧**：`function_emitter.cpp:1663` 仍硬写 identity，`standalone/format.h:201` 照抄 `f.text()`。
· 只在 `tier = "slow"` 检查（`cpp.plan.toml:53`）⇒ **快层从未看见**。已派生成侧的修复。

**三、`trans.print_determinism/gir_prints_one_hash` 指向已删程序（真缺陷，改用例即可）**
· 74 ms 就红：`Cannot open file test/cases/linear/byref/captured_write_graph.cml`，一个进程都没起来。
· 根因：`b59dcd8fea`（今天 06:30）删了该程序（连 `captured_write_order`/`captured_write_value` 三个、308 行，无改名），而用例脚本第 27 行仍指向它（那一行最近一次改动是 11-19 的 `41977e25de`）。
· 修法在**测试用例**（换一个仍在的 byref 程序，或整条删），属元层，已报决策者等一句。

**三条的共同教训**：两条慢层红的"唯一检查在慢层"，而合并门只读快层 ⇒ **快层全绿不等于这些事是对的**（`D-1201-065` ③ 的又一次例证）。

## 2026-12-01 `rules.every_exported_rule_enters_the_check` 的 4 倍余量（`task-640`，`D-1201-074 ⑦`）

- 红的是它的**毒化副本**：`test/plans/feat/mm/gc_poison_sweep.plan.toml` 的 `[[sweeps]]` `timeout_scale = 20`，副本超时 = 20 × 源条目 `timeout_ms`。
- 判据原文：`run-tests.mjs#timeoutMarginVerdict`，`cpuMs * TIMEOUT_MARGIN > timeoutMs` 即红，`TIMEOUT_MARGIN = 4`。
- 算式：实测 `312,687 ms` ⇒ ×4 = `1,250,748` > 旧副本超时 `1,200,000`（3.84×，差 50,748 ms）；源需 ≥ 62,537.4 ⇒ 取 **75,000** ⇒ 副本 **1,500,000 = 4.80×**（cpuMs 长到 375,000 仍守 4×）。
- 改动：**只**把该条目 `timeout_ms` 60000 → 75000（`expect_*`/`case`/`args` 未动），注释写同一段算式；`git diff --stat` 1 文件 +6/−1。
- 读数：源条目 `[PASS] 2.81 s`（⇒ 75 s 是真界不是放水）；`[SUMMARY] total: 60, pass: 44, fail: 0, skip: 16`；毒化副本 `[PASS] poison:modules.rules:rules.every_exported_rule_enters_the_check 364.95 s`，`total: 165, pass: 149, fail: 0` ⇒ 整个 `rules` 计划在毒化下全绿，没有第二条撞 4× 线。`RUN_EXIT=0` 两次；`check-plan-fields` `findings=0`。
- 一支为读**单条**毒化副本而做的**选择性收窄**（临时把 sweep 的 `plans` 收成 `["../modules/rules.plan.toml"]`，跑完 `git checkout --`、`status=0`、提交里没有它）：改的是**选择**不是输入，副本仍由 sweep 自己生成（`timeout_scale` 照旧）。**以后同类做法必须写清、不许默认发生。**
- 枝 `lane/rules-timeout-margin`（内容 `2503d7ca59`）；**待补 `-AsMerge` 枝面读数后排车**。

## 2026-12-01 整层命令里 `-Backends` 的全面审计（`task-642`，只读）

机制（都可自查）：`test/tools/run-tests.mjs:1242` 默认 `backends: ['fvm']`；`internal/tools/camel-remote.ps1:2532` 不给 `-Backends` 就一个字都不传，`:2540` 只在给了才打印 ⇒ **整层漏写时工具不吭声**，唯一线索是 `[SUMMARY]` 里的 `back end not selected: N`。两个参数都是 **2026-11-29 `95054b67a7`** 一起落地的 ⇒ 11-29 之前的报告缺它**不等于当年漏跑**（当年默认全后端），但今天照抄会无声退化成 fvm。

审计结果（`git grep` 命中 43 行）：
- **要照抄的命令 10 处：7 缺 3 有**。缺的七处已由协调者改（加 `-Backends all` / `--backends all`）：`2026-12-01-paper-submission-checklist.cn.md:29/63`、`2026-12-01-paper-numbers-copyable.cn.md:38/99/125`、`2026-12-02-paper-number-provenance.cn.md:84/108`，并在三页各加一段"口径更正"说明**旧读数（`5053 / 5048 / 8520` 那一族）是 fvm-only 层**、与基线 `16276` 不可直接比。有的是 `2026-12-01-w6-freeze-night-commands.cn.md:118`、`internal/tools/w6-freeze-night-dry-run.ps1:110`、`2026-12-01-daily-all-126f9065f2.cn.md:17`。
- **历史读数 28 行全缺**（11-29 前 25 行当年无此参数，读数有效、命令今天照抄才退化）；其中 `2026-11-29-the-whole-tree-in-one-reading.cn.md:3`（`-Tier all`、`total: 16336`）与 `2026-11-02-a-lambdas-rest-parameter.cn.md:580` 最像整层。唯一合格的历史引用是 `internal/work/prl-parallel/history.md:73`。
- `internal/tools/*.ps1` 里**没有任何一处**用 `-Plan test/plans`/`all` 真跑整层（`gpu`、`--changed` 的 `smoke+feat` 兜底不算）。
- 一条结构性问题：冻结页 `:43/:60` 的判据句是**对的**，但它 `:41-42` 让人"照 copyable 页的命令逐条跑"，而 copyable 页那 3 条正是缺的 ⇒ **判据对、被它指过去的命令错**。这类"判据页指着命令页、命令页与判据不一致"的接缝，改写时要把命令**内联在判据旁边**。

## 2026-12-01T11:00:00+08:00 本地 Debug 构建今天不可用（缺 Debug 版 CPython 导入库），用 `-Config Debug` 绕

**现象**（车道树 `Camel-wt\editview-block-type`，`npm run debug`）：
```
FAILED: python/Debug/_camel.pyd
lld-link: error: could not open 'python312_d.lib': no such file or directory
clang++: error: linker command failed with exit code 1
ninja: build stopped: subcommand failed.
```
**根因**：缺 **Debug 版 CPython 导入库**（全树 `python312*.lib` 0 个、`src/stdlib/sdks/` 是空目录）；`camel.exe` 本身**链接成功**，只倒在 python 扩展这一步，`npm run debug` 因此没走到 collect、`out/` 不存在。
**试过无效的**：`$env:CAMEL_SKIP_PYTHON='1'`——`build/` 已按"python 打开"配置缓存，环境变量只在**首次 configure** 时读；要绕过去得重新 configure（`-DCAMEL_ENABLE_PYTHON=OFF`），那属于动构建配置，**不做**。
**可用替代（记住这条，别再踩）**：`camel-remote.ps1` **本来就有 `-Config Debug`**（`internal/tools/camel-remote.ps1:340`），宿主上的 `out/debug` 由它负责 ⇒ **要 Debug 读数就走 `-Config Debug`**，别在本地建 Debug。
**顺带**：`src/stdlib/sdks/` 空 ⇒ 任何要建 Debug 的人都会撞同一面墙；这不是代码问题，是工作站缺 SDK 归档（归负责人/环境，不由我们装）。

## 2026-12-01T12:10:00+08:00 决策者 `D-1201-077 ⑪`：主检出只做 `--ff-only`，任何写都不在那里

**我的过失**：今天有一次把 docs/history 的一笔提交落进了负责人主检出 `D:\Projects\Camel` 的 `develop` 上（`0df9b5263f`），随即 `git reset --hard origin/develop` 收回。收回本身没造成残留（status 0 行），但**动作本身是错的**。
**决策者裁定（照办）**："以后主检出只做 `--ff-only`，任何写都不在那里。"
⇒ 我的操作口径改成：主检出**只**用于 `git -C D:\Projects\Camel fetch` 与 `merge --ff-only`（晋级之后快进时），**一切提交、分支操作、工作树改动都在 `Camel-wt\<lane>` 或 `Camel-wt\docs` 里做**；`git reset --hard` 在主检出一律不用。

## 2026-12-01T12:25:00+08:00 清理：已合进 integration 的本地分支一次删掉 32 条

**起因**：插件提醒"已合进 develop 却没删的本地分支 39 条（上限 20）"。
**做法（照铁律 12 的口径，只删"已合并且没被工作树占着"的）**：
1. `git branch --merged origin/integration`，只取 `lane/` `docsgen/` `record/` `seat/` `fix/` 前缀；
2. 用 `git worktree list --porcelain` 把被工作树占着的排除（**被占着的一条都没删**，本轮排除数 0）；
3. 逐条 `git branch -d`（**`-d` 不是 `-D`**：git 自己会拒未合并的；`git branch -d` 拒绝的一条都没出现，即这 32 条确实都已合）。
**结果**：`merged candidates = 32 → deleted = 32, refused = 0`；本地分支总数 331（其中大部分是 `docsgen/` 与旧 `lane/` 未合/存档枝，未动）。
**未动**：未合的四条（`dm/each-syntax-2`、`lane/fvm-signature-probe`、`lane/opt-inline-vjp-tag`、`lane/ssa-loop-carried`）与它们的存档标签；主检出 `D:\Projects\Camel`（决策者 `D-1201-077 ⑪`：只做 `--ff-only`，删分支也在 `Camel-wt\docs` 里做）。

## 2026-12-01 rq3 采集样本与小车的两条记账

**交付**：`lane/misc-rq3-capture-lang @ d7872a5726`（2 笔）：`benchmarks/rq3/capture/lang/mingpt_generate.cml`（`vocab=32 / block_size=16 / dim=16 / max_new_tokens=16 / temperature=1`）、`fairseq_beam.cml`（`bsz=1 / beam_size=2 / vocab=8 / max_len=16 / eos=0`），规模参数与 JAX 孪生写在同一 `file:line`；两例 `-t 1` 跑通（33 ms / 27 ms）。`ast_hashes.txt +2` 是**新增 `.cml` 的必然产物**（`5038 lines recorded, 2 added, 0 removed`），用门自己的 `-UpdateAstHashes -AstOnly <两文件>` 重录。

**教训（铁律 27 的注脚）**：**压提交不能对"已换过底的树"做 `reset --soft`** —— 它按 HEAD 的父提交重排，会把换底带上来的别人文件算成自己的删除。本轮一度把刚合进来的 `src/stdlib/std/prl/taskflow.{cpp,h}` 记成 **−476 行**；正确做法是**从当尖重放**（先 `checkout` 自己要的文件，再重记快照）。车道自查发现并从当尖重放修好，`diff --stat` 删除侧回到 0。

**W3 运行时代价**：口径页由决策者 18:00 前给；在它之前 W3 不出数。已备七个候选探针（启动固定开销、解释器执行、JIT 预热/热态、首次编译、单步延迟、内存峰值、GC 次数/字节）。

## 2026-12-01 合并前怎么判"有没有东西要合"

今晚一条枝（决策者的 `fsh-dev`）被排进车序，理由是我用 `git diff --stat origin/integration...origin/fsh-dev`（**三点**）看到 `merge-batch.mjs +148`、`opt.cml +73` 等一大票"缺的"。合并位列里一核，**全是假象**：

- **三点 diff 算的是"相对 merge base 的净差"**，不是"尖上缺什么"；`fsh-dev` 里那些车本来就已经在尖上（`git merge-base --is-ancestor` 对它们为真），三点 diff 又把它们算了一遍；
- 真正的判据是二选一：**两点 diff**（`origin/integration..<枝>`，看尖到枝的差）或**内容相等**——`git merge-tree --write-tree origin/integration <枝>` 的结果树**逐字节等于尖端树** ⇒ 合进来什么也不改（`merge-batch` 原文：`the merge changes nothing: its content is already in the tip`）；
- **`git cherry` 的 `+` 是假信号**：分支落后时 patch-id 对不上，会报"这两笔还没进来"，而内容其实已在；它判的是"补丁等不等价"，不是"内容在不在"；
- **祖先关系也不等于内容**：`is-ancestor` 为 1（不是祖先）完全可能"内容全在"（以别的提交或别的方式进尖）。

⇒ 三条分开用：**"有没有东西要合"看内容（merge-tree 结果树 / 两点 diff）；"历史怎么走"看祖先；`cherry` 两者都不能替。** 排在车序之前先核这一条，能省一整车的构建与读数（今晚那车 8.1 s 就结束了，没烧构建）。

## 2026-12-01 `0x000223`（`PassDeclarationStatesResources`）退役

**我这条报错过一次**：我报给决策者的前提是"`builder_expr.cpp:1405` 还在发 `0x000223` 的拒绝，所以只能改措辞"。决策者的答复是：**那一行是旧树**；当尖（`gh/integration`）那里发的是 `ImportNameNotExported`，上面的注释写明"声明了资源的遍是值、这里不拒绝"，`src/` 里只剩定义（`semantic.h:509`、`messages/semantic.cpp:1977`、`registry.tsv:712`、`examples.tsv:201`），`examples.tsv:201` 指的 `take_pass_that_states_resources.cml` 现在**编译通过**。

⇒ 处置：**整个退役**（删枚举、消息、两表各一行，生成器重生成两份文档，一笔，`--check` 绿），不再选"只改措辞"。派工第一步是**在当尖复核"有没有发射点"**，有就退回措辞版。

**教训**：引用 `file:line` 之前先在**要报的那棵树**上 `git grep` 一次——我引的是一份已经前进过的树里的行号，等于把旧事实当现行事实；这跟"注释不能当机制"是同一类错。

## 2026-12-01 `0x000223` 退役落地读数

枝 `lane/misc-0x000223-retire @ bacf0efa75`（基 `10c6195f4f`）：**6 文件 / +6 / −62**（枚举 1 行、消息 8 行、两表各 1 行、两份生成器产出的文档）；`diagnostics-catalog --write` 得 **341 codes**，`camel-for-ai --write` 在有本树安装的构建机上生成；`-AsMerge` **`total 7799 / pass 4699 / fail 1`**，唯一红 = 基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`；`status` 0 行。

**留着的两处不动**：`pass_as_value.plan.toml:207` 的 `expect_output_not_contains`（负断言，名字失效后永远成立，改它等于动期望）；`internal/work/**` 与 `internal/plans/**` 里的历史记录。

## 2026-12-01 promotion 109

`develop 21ff1489bd36 → cdc6e22ad50e`，`verdict: no new red`，`new=0 / fixed=0`，`[SUMMARY] total 7494 / pass 7467 / fail 1 / skip 23 / known 3`，`[plans] 418/418`；`accepted_missing_cases` 恰好 1 条（`75adf89318` 把 `value.module_pass_that_states_resources_is_refused` 改名为 `…_keeps_its_uses` 并翻成正例，`moved-entries.json` 有记），**不是放过红**。前一车被完整性门拒（无记录、无发布、不持锁）。记录枝 `7637ba5c45` 已按 records-only 合并落地（`10c6195f4f`）。

## 2026-12-01 深夜：`len(Map)` 在 pass 里给 0（潜伏缺陷，`#5` 的另一半）

**程序里是对的、pass 里是错的。** `std::fvm` 下 `len` 对 1 条 map 给 1、空 map 给 0、`keys/values/items` 的 len 全对（四种形态：`main sync` 直接写、普通嵌套函数、`sync` 嵌套函数、`when is_function` 泛型实例化），加 `std::opt` 前缀也对。但在 `src/stdlib/opt.cml` 的 pass 函数体里建同一张 1 条 map，打印得 `PB 0 0 1 3 4 1` ⇒ **两个 Map 形态都是 0**，数组/字符串/`keys` 全对；把值改成依赖运行期数据后仍 `PQ 0 1` ⇒ **不是常量折叠**。执行器插桩显示 `:coll/len` 确实被调用过、拿到的表 `size=1`（与 `items` 一致）⇒ **返回值在到达 `string()` 之前丢了**（0 是默认槽值），问题在**编译期执行 pass 的帧/槽路径**，不在 `:coll/len`（它是 `norm.get<Table*>(0)->size()`，程序里全对）。

**为什么今晚不动**：唯一的调用点（cse 的 Map 版 `e9d4e4e5ad`）已随 `c4e0213974` 整体回退，尖上 `opt.cml` 一个 `Map<` 都没有 ⇒ **现场潜伏**；要改的那条路径正是 SSA 线接下来要动的地方，冻结前动它等于加风险。**归 findings，冻结后与 SSA 一起修**。`#5` 的"绿"只按**用例层面**（程序里的读法，由 `map_basic.cml` 与 `len_of_map_is_its_items.cml` 钉住）计。

**顺带证伪一句注释**：`len_of_map_is_its_items.cml` 头注释"As for a pass ... `:coll/len` is the same executor either way"**是假话**（上面第 4 条读数证伪）。授权车道只改这一句、只这一个文件，不碰语义与期望。

## 2026-12-01 深夜：`std::opt` 对合法程序报 `PassInternalError`（值特化后实参/形参错位）——已修

**现象**：`std::opt` 在合法程序上报 `RuntimeDiag::PassInternalError`（help 自称编译器缺陷），rc=1、stdout 空。15 行最小程序即可复现：`camel p4_min.cml std::opt std::fvm` → `graph '__root__' node 11 (10): passes a string as ordinary argument 0 of 'r1$spec10', which takes a int`，而同一程序 `std::fvm` 打对 `R 16`。seed 25 原程序 147 行缩到 15 行仍红；原程序上是 `w34$spec21` node 3 → `r1$spec47`（审计记的 `$spec19`/`$spec40` 是同缺陷的另一种编号）。

**症结**：常量实参触发值特化、把 `a2` 绑掉；**被绑掉的实参从调用节点删掉之后，剩余的实参与剩余的口错位**——第三个实参（string）滑到第 0 个 int 口上。位置 `specializeGraphWithBindings`（`src/kernel/runtime/draft_inline.cpp:1428 → :1079 → :1528-1544 删实参 → :754`）。

**修法**（枝 `lane/opt-spec-arg-pairing @ 2dfd2cf68a`，1 文件 `draft_inline.cpp` +39/−1，parent 当尖 `6b3f07a770`）：**建图前对一遍两条路的形参数目**——`root` + 合并集合 vs. 被调副本 − 本次调用自己的值绑定（`Norm`/`With`/`Closure` 各数一遍）；**不相等就不采用重建**，退回函数本来就有的"从被叫副本自己特化"那条退路（`rootIndex` 落空那一支）。⇒ 调用与副本永远逐口对应。**没有放松诊断、没有把 `string` 当 `int`、没有插转换、没动 `std::opt` 与类型细化。**

**验收读数（构建机，tier fast，二进制 sha256 `06acd7725536`）**：① 15 行程序 `std::opt std::fvm` 打 `R 16`、与 `std::fvm` **逐字节相同**；② seed 25 打出 `std::fvm` 那六行，**全矩阵里带 `std::opt` 的 16 格 16/16 绿**（`opt`/`macro+opt`/`opt+opt`/`inline+opt` × `nvm`/`fvm`/`jit`/`prl`；台账口径更正：原记 17 含 `default` 那格，那格在 tip 本就绿）；③ `feat/opt` total 1217 / pass 548 / fail 0，与 tip 同名同数、0 新红；④ `-AsMerge`（干净检出换底到 `6b3f07a770`）total 3038 / pass 745 / fail 0、`TREE clean`（0 before/0 after）、`status` 0 行；⑤ **反向读数**：把判据反过来（只在数目相等时回退）＝等于没修，两条探针立刻回到同一条 `PassInternalError` ⇒ **绿是这条判据给的，不是碰巧**。

**留一条独立缺陷（冻结后）**：`origin` entry 与它命名的副本不是同一组形参——`r1$spec4`（id 1050）口 ref `[0,1]`/类型 `[int@0,string@1]`，而 root `r1` 是 `[0,1,2]`/`[int,int,string]` ⇒ 它擦的是 ref 2，entry 却写 `{Norm, 0}`（value 3）。已排除 `keyFor` 取错（`sameIdEntries=1`、`keys={61:0:0:3}`）与 id 复用（`DBGSTALE` 整轮未打印）；把形参换成互不相同类型后同一段流程自洽 ⇒ 与形状有关。修法不依赖该原因，故不阻塞合并。
- **再收窄一手（19:xx，`len(Map)` 的"谁把它抹掉"）**：在 `generic.cpp:1500-1513` 的折叠循环入口打 `body->uri()`，**整场一次都没进入**（先只打含 `len` 的为 0 条，去掉过滤打所有 `Oper` 节点仍 0 条）——因为该探针的 pipeline 是 **`opt::cse`（Camel 版）+ `std::fvm`**，**C++ 的 `std::opt` 根本没被调用**，pass 库本身也不带 `std::opt` 构建 ⇒ **`generic.cpp` 的折叠与 `materializeStaticValue` 的折叠收尾全部与本案无关**；"静态区容器被当 `Table*` 读"那条也一并否掉（那条路一旦开跑必然响 LENOP）。
- **位置收窄到一处**：**pass 库被 `compileAsProgram` 编译成"它自己的程序"那一段**（`src/kernel/core/module/userdef.cpp:250-275` → `SourceModuleLoader::buildProgramOfItsOwn`，实现面 `src/compile/src/module_source.cpp`，`:83` 有"每个入口函数一棵自己的 builder"的注释）——`len(pv)` 那个节点**在那次构建里就不在**（或已换成常量 0），执行 pass 时读者拿到从没写过的默认槽。**下一手**：在 `buildProgramOfItsOwn` 建完入口图后打印该图所有 `Oper` 节点的 uri，看还有没有 `coll/len`；没有就顺着"建图时谁把纯调用换掉/抹掉"再找一层（`src/compile/src/gir/` 一侧）。**未做，留给冻结后。**
- **到底了（可点名一层）**：抹掉发生在 **GIR 建图器**（`src/compile/src/gir/`），不在任何 pass、不在执行。读数：在 `buildProgramOfItsOwn` 里 `builder->rootGraph()` 之后打全部 `Oper` 的 uri —— `BUILDPROG-SUMMARY[opt] oper=37 hasLen=0 hasColl=0 lenUris=-`，即 `opt` 模块被当独立程序构建完后，入口图 **37 个 Oper 节点里没有任何一个 uri 含 `len`，也没有任何一个含 `coll/`**（连 `pv->put<'k',1>` 的 `:coll/map_put` 也不在图里）⇒ **整条"常量 map 构建链（`[] as Map` → `put`）连同 `len(pv)` 在建图阶段就没了**，运行时自然没有 `__coll_len__` 可调（上一轮 LENOP 不响），读者拿到从没写过的槽 = 0。
- **另排掉两条**（省接手的人重走）：不是 `typeFolder`（全树只有一处 `setTypeFolder` 注册：`src/stdlib/tensor/ops/registry.cpp:298`，`:coll/len` 没有类型折叠器）；不是 `std::opt` 的 `generic.cpp` 折叠（实测该循环在 `opt::cse` 这条 pipeline 里一次都不进入）。
- **下一步该看的位置**（`src/compile/src/gir/builder_call.cpp`）：约 `:2039-2060`（判定实参"是常量"的三条路 `constantOfNode` / `staticArgOf` / `foldConstantCall`）、约 `:2765-2796`（算子调用的静态求值收尾 `resolutionInputs.statics` → `typeFoldedValues_[targetNode]`，以及谁消费 `typeFoldedValues_` 把它换成 Data 常量节点）。**要打的是"这个算子调用被折成了什么值、折的时候实参的静态表示是什么"**——即 Map 常量在建图器里的表示（是不是 note 22 那种"带类型的槽的容器"而非 `Table` 头，导致 `:coll/len` 的 `size()` 读到 0）。**一句话交接**：`len(Map)` 在 pass 里得 0 = 建图器把一个常量 Map 的 `:coll/len` 折成了 0（`builder_call.cpp` 的静态实参折叠路径），执行期根本看不到这个调用；`coll/map_put` 在同一处一起消失可作旁证。**修法仍排冻结后。**

## 2026-12-01 夜：`len(Map)` 注释改写的落地与"改注释要重录 AST 记录"这条固定代价

`lane/len-map-comment` 重做为一笔（`2571f508f1`，基 `e229d06ec6`），**3 个文件、+4/−6**：用例注释改成实测口径（"程序里长度是表的条目数；pass 里读到的是执行器自己的槽，今天没有 pass 取 `len(Map)`，所以那条读数不由这条用例钉住"）、计划 `desc` 同步、**`test/plans/feat/parse/golden/ast_hashes.txt` 一行重录**。落地：合并提交 `5a054f9e567a`，`builds 1（23.8 s）/ reading 3 plan(s), 0 red, 0 new`。

**为什么必须多这一个文件（值得记成规矩）**：AST 记录哈希的是 **`.cml` 文件本体、含注释** ⇒ **改注释必然让该文件的记录行 stale**，`frontend.ast_record_changed` 会红。上一版 `8d68dacd7fa1` 就是这么被**读数**拦下的（`new red parse.frontend frontend.ast_record_changed`、`pushed no (new reds)`）。**正规做法**：`-UpdateAstHashes -AstOnly <case>` 重录，并**还原工具顺带的排序改动**，让记录 diff 保持 1 行。⇒ **"只改注释"的车并不等于"只动一个文件"**；它与"注释车不用重读"是两件事。

**上一版被 pre-push 钩子拒的真因（我的措辞，不是车道）**：新增注释行里写了被回退的提交号与"曾经/原本"这类过程史。钩子**按每笔非合并提交**扫新增行，后来再补一笔删掉那句话**不解决问题**——枝必须从修好的基重建。⇒ 注释里只写**现在的口径**，不写过程。

## 2026-12-01 夜：`promote.mjs` 路径 A 备好但压在闸后；两条"交回判据"缺陷记在协调者账上

**① `promote.mjs` 路径 A（grown case 的登记与还原）——备料到"开枝即落"，未开枝**（闸 22→20 的一格给了 `#6`）。补丁页 `D:\Temp\promote-grown-arms-patch.cn.md`（300 行）、测试 diff `D:\Temp\promote-test-fixture.diff`（63 行），都在仓库外。
- **设计改过一次**：原先想"三处共用一份夹具"，实测 `promote: 99 checks, 11 failed`、其中 **8 条是既有检查被共享夹具弄红**（每场景读数只是 `BASE_ROWS` 子集）⇒ 改成**给这两条新检查自成一枝的上一轮读数**（夹具仓库里的 `growth-reports` 临时枝、`--tip` 指过去），得 `99 checks, 1 failed`。
- **红→绿只有一条锚点**：`a case whose entry grew back ends is not absent: done, and the record names the growth` 今天实测 `[done undefined undefined]`（`phase=done` 但没有 `grown_cases`，缺席被 `promote.mjs:1165` 的"离开本层"支吃掉）。
- **两条反例今天必然绿（结构性绿）**：A 未实现时"什么都不放行"，所以"不许放行"的断言是空转绿 ⇒ **它们是防实现写错的守卫，不是红→绿证据**。
- **行号**：当尖上**零漂移**，唯一修正 `if (lost.length)` 实为 `1157-1170`（旧页写 1156-1169）。**当尖基线** `node test/tools/promote.test.mjs` ⇒ `96 checks, 0 failed`、390.4 s（≈6.5 min）。**`growth-reports` 由 `2d` 块自己在 `%TEMP%` 夹具仓库里建**，外面不用给；构建机**没有单条目入口**（`-Entry` exit 2，`-Plan` 会跑该计划 48 条慢条目）⇒ 交回口径写"约 6.5 分钟"。`-AsMerge` 0 selected 是**结构性**（这两个文件不在 `test/plan-selection.json` 的任何 `paths` 里），不是红。

**② 判据缺陷（协调者的，不是车道的）——今天各撞三次，写进"动这两类东西的车上必须带"**：
- **改了注释 ⇒ 必须跑 `node scripts/check-doc-links.mjs --citations`，exit 0 才算交回。** 注释里写行号（`` `frame.h:154` ``、`e9.plan.toml:1461`）会被拒，而它红 ⇒ **任何整次运行 exit 1**（`pass 35/fail 0` 也一样）。今天两次，第二次是**落地之后**才发现，代价是全队每个整次运行 exit 1。
- **新增或改动用例 ⇒ 必须重录 AST 记录行**（`node scripts/check-ast-hashes.mjs --base <尖> --update`，闸门自己的命令、不手写行），否则 `frontend.ast_record_changed` 判红、`pushed no (new reds)`。今天三次（`len-map-comment`、`cse-float-bits`、`program-retention`）。
- **另立一条口径**：报"当尖读数"必须把 `HEAD = <sha>` 与 `origin/integration = <sha>` **并列**写出，只写一个不算（车道拿自己旧树的 `exit 0` 冒充当尖读数，今天栽过一次）。

## 2026-12-02（夜）：pre-push 是逐笔扫新增行的——"先加后删"的两笔枝永远过不去

- **现象（今晚第 4 次）**：lane/builder-call-comment 两笔——首笔把一个带日期的评审页引用**写进去**、次笔才**删掉**。pre-push 逐笔扫"该笔新增的行"，于是首笔永远报 process traces in comments: 1 in the lines added by c7e50cc9c3..f8aeac7cc2（uilder_call.cpp:2233），次笔删掉也不影响首笔的红。今晚 jit-array-inline、pass-as-function、uilder-call-comment 三辆都是这个形状。
- **处置（合并位已固化）**：
eset --soft <原基> 把两笔压成一笔，消息按两笔的意图重写（**不带日期/枝名/编号**），并核"树与原枝尖逐字节相同"（git diff 原枝尖 v2 = 0 行）⇒ 只改历史、不改内容。落地 d866edd142，合并提交 5cf05a7172。
- **派工要求**：派工时直接写"**不要在提交里先写带日期的句子再删**"；如果已经这么写了，**压成一笔再交**（树不变）。
- **教训的一般形**：钩子按**笔**判，不按**尖**判 ⇒ "整理历史"不能靠"后面再补一笔删掉"，只能靠"从基上重写"。

## 2026-12-02（报点 10:00 前）

- **分支清理**：`lane/*` 从 54 降到 47（动态数）。已合 develop 的枝里 24 条**全部仍被工作树检出**（`+` 行）⇒ 删枝会失败，**只能冻结后清**；清场规矩：先 `status --porcelain -uall` 0 行 → `worktree remove`（**不加 `--force`**）→ `git tag -a archive/<枝>-<短sha>` → `branch -d`。`archive/*` 已 428 个标签 ⇒ **清场一律用标签、不新建枝**；标签**只留本地**（`pre-push` 明确拒绝推 archive 标签）。
- **`-d` 的两种拒绝含义**：① `not fully merged` = 枝**没有 upstream** 时拿 HEAD 判造成的假拒绝（HEAD 落后于 `origin/develop` 时必现）；② `merged to 'refs/remotes/origin/integration', but not yet merged to HEAD` **exit 0** = 报了成功却删了未合 HEAD 的枝的陷阱。⇒ **存档 ref 永远先打**。
- **主检出** `D:\Projects\Camel` 已从 `fcbfb94b85` **只快进**到 `4cdf90d80f`（131 files、`+14480/−1250`），`status` 0 行、停在 `develop`。
- 逐条判删：`rq1-startup-definition`（内容已在尖上：`CPP_LIBS` 在 `run_cell.sh:3`、`README:112` 已写"wall 减程序内区间"、`README:117` 明写"定义变了别混" ⇒ `archive/rq1-startup-definition-9fc6f0c79dd4` + `-D`）；`ssa-var-param-call`（被车 26 取代 ⇒ 存档 + `-D`）；`taskflow-wait`（not-upstream 1 笔、无工作树、无经手人、闸门关 ⇒ 存档 + `-D`，标签里记那一笔主题，将来可 cherry-pick）；`diag-pin-assertions`（被 v2 取代 ⇒ 标签已打、删枝等 `D:/Temp/diagpin` 退位）；`loop-without-state`、`cc-runtime-cost`（均被取代 ⇒ 本地标签）。
- **"autodiff 事项 superrun"** 不记卡住：`boxof-static-hold` 落地后 `grad_captured_var_written.default` 与 `autodiff.effect_in_callee_of_looped_body.fvm` 在尖上**都是 PASS（不是 134）**，手跑 stdout 与 verify 期望逐字相同。- **`merge-batch` 现在会明说"将回退以下文件"**（决策者 `D-1202-022` ④ 的工具面，`task-664` 已 complete）：枝 `lane/tools-merge-revert-warning @ 6b4b3541f8`（`scripts/merge-batch.mjs` `+116/−4`、新 `test/tools/merge-batch-revert.test.mjs` `+241`）。判据三条同时成立才命中 `would revert:`：两侧都有该文件且内容不同、枝侧最后改动更早、把三份版本真做一次 `git merge-file` 后是**某一侧整份胜出**（"整份胜出"是为压误拒——只看时间戳会误判 `e2f77bdab162` 那种两侧合并的结果）。默认拒该枝、要 `--allow-revert` 才合；`changes nothing` 一字未改。读数：`17 checks, 0 failed`；大用例 `100 checks, 2 failed` 与 base `0484a6a6e2` **逐名相同**（既有两条）；空跑：最近一天 26 个合并 + 最近 120 个合并 **0 命中**，真实事故枝 `archive/cc-runtime-cost-df8e7cd817ee` 首行即 `would revert: benchmarks/e8-commit/run_e8_commit.ps1`、`merged 0 / skipped 1 / build 0`、exit 0。
- **`registry.migrations_stay_migrated` 不是"漏登记一个名字"**：`src/stdlib/jit.cml` 是**声明模块**（自述"surface is declared, not exported by C++；declaration 是签名唯一来源"）⇒ 该把它加进 `scripts/stdlib-reference.mjs` 的 `MODULES`；但只加名字会新红 4 条（`signatures_match`/`result_types_match`/`parameter_types_match`/`verify_ops`），原文 `the module 'jit' registers no operator (is it imported by test/cases/modules/stdlib/registry_all.cml?)` ⇒ 还要让探针 `import jit`。枝 `lane/stdlib-registry-jit-module`（两笔 `87772ca43e`/`4983b2f31c`，基 `b419b78331`），**收尾转手**：重跑确认回绿 + 重生成 `docs/stdlib-reference.md`（`--write` 要已构建的 install，本地 `-NoBuild` 会拒）+ `-AsMerge`。
- **`backend-differential.mjs` 对"程序写在 `args[0]`、没有 `case`"的条目抛 TypeError**（`path.resolve(dir, undefined)` ⇒ `ERR_INVALID_ARG_TYPE`；不跑 build 的 `--list` 在尖上同样崩）⇒ 决策者批修（`task-666`）：从 `args` 取程序、取不到**点名跳过**、不许抛；三条 fixture。
- **程序级提交代价夹具**（`D-1202-022` ⑥）转手给 `lane-editview-commit`：要"整份程序为一次提交对象"的计数与代价，**工作站静窗**计时、拿不到就只交夹具 + 计数、写"未测"；不许动 `run_e8_commit.ps1` 里 `Get-LoadPercent` 留空那条决定。
- **`box_of_a_round` 在 Debug 下 SIGABRT（rc=134）**：`probe/refleak` 计划 `total 32 / pass 7 / fail 1 / skip 24`，同族七条全 PASS ⇒ "闭包盒最后一次使用后归零"**未达**；且该用例在 `b59dcd8fea` 被从"模块静态区 `var`"改写成 `state::ref`（**顶层 `var` 现在是编译错误**）⇒ 四格绿钉的不是原形状。派 `lane/autodiff-box-release` **先只诊断**（盒泄漏还是重放）。
- **预冻结十项对账入库**：`internal/reports/2026-12-02-pre-freeze-ten-audit.cn.md`（88 行，尖 `d9f0fdecf9`），十行 × 八列；当天全绿且每段都有读数的只有 5 行；fold 行按决策者口径改正为 **3.14×（`83043adeea` 之后）+ 四条已排除原因**（扫描/轮数/草稿视图/索引），2.5× 保留到点按"判据未达"记。
- **手工落地的形状（合并位 12-02 学到的硬事实，已写进我们这边的口径）**：integration 上的落地头**必须是 merge**，而且 **"generated files" 那一笔不能是单亲提交**——第一次手工落地（`merge --no-ff` + 一个 `generated files` 单亲提交）被 `pre-push` 拒，原文 `refusing to push …: <sha> is a lane commit that went straight in` / `(it has one parent) every arrival is a merge`。正确形状（照 `merge-batch` 的产物反推）= **generated 内容先做成一条旁支提交，再用 `merge --no-ff` 合进 integration**（该 merge 自带 `Lane-Reading: generated files checked and regenerated on the merged tree; …`），车自己的 merge 叠在最上。**另**：`process-traces` 检查排在 `would revert` 检查**之前** ⇒ 用带日期注释的枝测不出 `would revert`（拿 `loop-without-state` 试时先被 traces 拒）。
- **`merge-batch` 的 `would revert` 检查已在真枝上验过两次**：合并位独立跑 `archive/cc-runtime-cost-df8e7cd817ee` ⇒ 首行 `would revert: benchmarks/e8-commit/run_e8_commit.ps1`、`merged 0 / skipped 1 / pushed nothing to push`、exit 0；干净支线（只加一页报告）⇒ `merged 1 / skipped 0`、**无 `would revert:`**。顺序：先本枝（`9536de60d794`）→ 第二笔（`570ee3705654`，`backend-differential` 从 `args` 取程序）→ ② `perf` 车（`6a0e6d5999ab`，门是 `check-load-class` exit 0，`15` 条 WARN 含它自己的 `report-perf.json`）。落地时顺带修好尖上一处陈旧生成物：`internal/reports/README.md` 索引少一页（`--check` 红）⇒ 重生成后 488 页。
- **`box_of_a_round` 归因（12-02 09:40，只读、零改动）**：Debug 装置上的 abort 原文 = `Camel Invariant Violation … state/module.cpp(106) … boxOf(ArgsView &, size_t) … Guarantee: !handle->disposed() … Reading: a Ref box that is still read has been released: the plan's release point is misplaced (exec_plan.cpp, the LOOP slot and applyRefEntriesForLoopExit)` ⇒ 分类**②"已释放的盒被再读"**（释放点太早），不是①漏释放：`state::get(last)` 在循环之后读，而 give-back 行铺在 LOOP 节点位置、离开循环就跑。**不是回归**：在自称"已绿"的 `266c431650` 自己的树上 Debug 重跑，同一 abort 原样出现（`total 8 / pass 7 / fail 1`），守卫 `88f8cf74db`（11-28）比那句注早两天 ⇒ 那句"已绿"从未被 Debug 证实。**不能局部修**：`exec_plan.cpp:1624-1634` 自述该形状 "cannot answer"、"Keeping the value is not the fix either: it trades the double release for a leak of every round's box"、要答它需要 "a per-round version of the value in the representation"，并写明该 probe "stays red until it is answered there"。**闸门事实**：该 plan 是 `tier="debug"` ⇒ Release 闸门永远看不到这条红，从 11-28 至今无闸门在守 ⇒ 记"已知缺口"，不记"回退"；`refleak.plan.toml` 顶注"已绿/是 guard"与同 plan 条目 `desc` 的 "RED on purpose" 口径不一，改注属元层、待裁。
- **两件 ready 卡关掉**：`task-621`（模块自己的 pass 当值）**内容早在尖**——用例逐字节相同、计划条目在 `pass_as_value.plan.toml:182`、落它的是 `48c771fa1d`（11-30），而 `lane/module-ref` 的**枝引用已丢失、只剩提交对象** ⇒ 重建临时引用核对后打 `archive/module-ref-3827a1325d6f`、删引用；据此把"可落/不可落"补成五条（④ 枝在本地存在、不看远端；⑤ **内容不在尖上要单独核**：逐字节 + 落过它的同主题提交 + 计划条目行号）。`task-645`（`--lowering ssa` 的"没有造 cell"读数）**判据在基上已成立**——`bd77167c0d` 已加两条 `cell_count` 用例（legacy `:var/new === 4`、ssa `=== 0`，按算子名判），页 §5 已写两列 **3168 / 0**、对照组 legacy 33 例、3073→3168（+95）的差额与来源 ⇒ 关掉；派工前没先核基是我的错，记此一条。
- **"门为空"的落地（12-02 10:45，一次性授权）**：`lane/probe-refleak-note @ a3fbb270d9f5`（1 文件 `+6/−8`，只把 `refleak.plan.toml` 三处说法统一成"在表示层给出每一轮的值之前保持红"）被 `merge-batch` 判 `plan run exit 2`——因为该 plan 的条目**全在 `tier=debug`**，快层结构上一条也选不到：`[FAIL] this run selected no test at all: 1 plan file(s) were read and none of their entries is in the 'fast' layer` → `[camel-remote] no [SUMMARY] … Treated as a failed run` ⇒ 工具把"选中了但该层为空"与"没东西可读"混成一类。**处置**：按手工落地（`merge --no-ff` + generated 旁支再合成），`Lane-Reading: text only, the gate is empty (this plan has debug tier entries only); the check is that the debug tier's red set is unchanged.`；落地尖 `6ef0e3cf2b75` 上 Debug 复核 **`total 32 / pass 7 / fail 1`、`[FAIL] probe.box_of_a_round.released.fvm … SIGABRT (rc=134)`、`Guarantee : !handle->disposed()` 逐项不变**；落前/落后 `check-doc-links` 各 exit 0。**只此一辆**，下一辆再遇空门停手报决策者。**工具洞记第五个**：`merge-batch` 不认"空门"、`camel-remote` 把 `no [SUMMARY]` 判 failed（工具代码一个字未动，归决策者）。
- **分支归属**（同一批）：`lane/prl-gc-defaults`、`lane/prl-poison-merge-window`、`lane/prl-outside-region-kernel` 记进 `prl-parallel` 的 `branches`；`lane/test-kinds-probe-plans`、`lane/probe-refleak-note`、`lane/tools-doclink-fixture` 记进 `tools` 的 `branches`（原 `test-kinds` 事项已并入 `tools`）。

## 21:55 交回：`lane/misc-crosslang` 七笔，`tensor-blas` 有主

- `lane/misc-crosslang @ 963816fe55`（7 笔；原 8 笔按插件提醒并成 7 笔，`--fixup` 而非 `--amend`、未换底）：CLBG 两格与来源记录（`clbg-pages.json` 四份上游 sha256、源码不进树）、crosslang 三数协议、tensor 窗口 `-Mode formal|prelim`、paper-data README 来源、C2 变体与 PyTorch 对照、提交信息可点名 `internal/` 页、读数工具与 C++ 列改名。校验：相对整理前 9 笔尖只有 `crosslang-timing.mjs` 13+/3− 一处（`refs` 记录），其余逐字不变；`node --check` 0；树 0 行；与尖无冲突。已进合并队列。
- `refs_dir` 与页面记录提前折进 CLBG 那笔：meta 里 `refs.path` 为绝对路径、`refs.clbg_pages_json.sha256 = eda421ff…`，外加 `refs_rule` 说明两级可追。
- 工具坑（记入本页）：`crosslang-timing.mjs --allow-absent-refs` 只免 "参照缺失" 的判词，**不阻止**已挂载参照仓里的程序被真跑；`--refs` 指向真实 checkout 时照样跑满 176 步，空跑必须配不存在的 `--refs`。该车道发现后立即终止并确认无残留进程。
- 事项 `tensor-blas` 由 `lane-misc` 自己绑定认领（`slot=misc`、`lane=lane/misc-crosslang`）；明早 PyTorch 对比接在它五件之后，按 "运行时开 OpenBLAS → MLP 剖析各段对照 → 只修剖析出的不改语义差距 → 才重量"，新枝 `lane/tensor-blas-pytorch`，占 GPU 前先报一行。

## 21:45 `main` 的返回值按设计原则 9.8 改引擎（`lane/misc-main-return-value`）

- 决策者 `D-1202-276` 裁定：`main` 的返回值就是这个函数的值，不论什么类型都是同一个意思；运行时写出去是驱动程序在边界上接在 `main` 后面的一次输出效应，与有没有写返回类型无关。现在 "只有声明了返回类型才写" 是被取代的旧规则残留。
- 改一处：`src/kernel/execute/entry_args.cpp`（1 文件 +14/−18，`6bcc59bdb0`），直接取入口图推断出的 `exitType()`，只有 `Void`/空元组不写；其它读 `entryResultDeclared` 的地方未动。
- 首轮读数：`var_pipelines` 176 → **16** wrong（未达 0）；同 plan slow 层红样是 "`main` 体最后一句的返回值被写出来"（9.8 要的样子）。后续：基线对照分 "多一行" 与 "本来红" 两类、只重录第一类并写明依据。

## 23:35 主检出的 tiles 改动不归我们清

- 主检出 `D:\Projects\Camel` 里的 `src/stdlib/tiles/**`、`test/cases/modules/tiles/**`、`test/plans/**/tiles*.plan.toml` 等改动，是**负责人专派的 tiles AI 在主检出上做**（任务书 `internal/plans/2026-12-02-tiles-ideal-state.cn.md`），**不是未跟踪产物**：不清、不碰、不杀它的进程。
- 它每隔几十秒起一个 `camel.exe`，会打断工作站读数窗（`perf-cores` 因此三次被闸停、判"不可比"）。处置口径（决策者 `D-1202-308`）：**读数车道开窗前先查有没有外来 `camel.exe`；撞上就停、判不可比、换窗重跑，不杀进程**；窗口冲突由负责人转告那条 AI。

## 00:40 孤儿 run：修法获准落、验证待做（`D-1202-328`）

- 枝 `lane/tools-nobuild-state-orphan@68c3695355`，基 `b0d4ceb884`，一笔、只动 `internal/tools/camel-remote.ps1`（`44+/10−`，语法 0 错）：① `-Cancel` 主机段"锁空闲但记录在"⇒ 清记录并打印是哪一轮留下的；② 记录 pid 已死而锁被占 ⇒ 列 holders、只在 `/proc/<p>/environ` 的 `CAMEL_TEST_RUN_NAME` 与记录一致时才结束（"第一个 fd 持有者"回落删除）；③ 看门狗结束 run 后按记录自身 `pid=` 清空记录；三处 `to end it:` 提示补 `-Path`。
- 复现（改前，同一棵树）：排队者被拒 `wait 30.5 s` → `exit 4 / build-not-made`（不是被误杀）；陈旧记录 `pid=338688` 已死却清不掉（提示缺 `-Path` 跑不起来；补 `-Path` 返回 0 不清记录）⇒ 当时只有手删锁文件一条路（经批准删过那一个）。
- 待补读数（落完之后，由验证车道做）：A 被杀 → 记录被清 → B 正常 `build`≠0 并出 `[SUMMARY]`；无 run 时 `-Cancel` 打印 nothing to end 且 exit 0。**验证必须 `taskkill /T /F` 后补 `ssh -O exit 88zjwei`**，或该轮 `-o ControlMaster=no -o ControlPath=none`。
- 队列位置：批 A 之后单独一车。

## 01:45 `lane/misc-registry-prose@63f874d34f` 交回：退休诊断码的过程痕迹删干净，`catalog.coverage_zero` 关掉

- 一笔、8 文件 `10+/77-`、`dirty 0`，基 `f102a399d2`。内容：6 段 verify 脚本整块删（注释段 + `const ignored` + 下游 `assert(ignored.length === 0)`）、`diag_json` 两条描述与 `diag_options:306` 注释只写现在检查什么、`unused_assigned_value.cml:8` 注释去掉码名（保持行数）、`effects_syntax:758` 与 `var.plan:257`/`tutorial_examples:175`/`:601` 四处 `expect_output_not_contains` 里的同一退休码一并删。
- 读数：`--check` exit 0；**`--coverage-check` exit 0**（双向关于码集成立）；`--verify-doc` 该树上基旧、按尖面记（`e36e0bc57d` 上 `verify-doc` exit 0、`--write` 写 0 文件）；`feat/linear -Tier fast` `611/300/0`、`var_read_before_write` 两条 `[PASS]`；`check-ast-hashes --changed` `1 file read, 0 stale`；`check-process-traces --root … --range f102a399d2..HEAD` exit 0（扫过 7 文件、5 行注释、1 条提交信息）。
- 行为零改动、`docs/` 未动、注册表未动。旧写法按"删除过程痕迹"处理，不写成"为什么不用某条规则"。


## 2026-12-04 07:16 协调者：杂项位在定版前只收不加

- 状态：开发一天无新提交。
- 处置：**定版前 `misc` 位只合已交回的小件、不开新题**；新题一律记进本节、定版后排队。
- 依据：插件 `item-overrun` 提醒；铁律 4 的 misc 位是“只动文档/脚本/工具或测试、不改语义”，不与定版争构建机。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：`lane/misc-crosslang` 判删（协调者）

- 2026-12-04 21:10（协调者） **判删**（事项主人=协调者，决策者口径 `D-286` ③ 下自判）：标签 **`archive/misc-crosslang-a13d55cc`**（尖端 `a13d55cc3d`，7 笔、落后 1744 笔、末次 12-03 06:53）。CLBG 两格那几个页面改动已由后续读数页覆盖；**要续从这个标签换底重开。**树 `D:\Projects\Camel-wt\ten-audit` 干净后摘除、`-D` 完成。

## 2026-12-04 夜：账目更正与搁置（协调者）

- 2026-12-04 21:30（协调者） 分支清单按实际存在的枝重写：保留 **0** 条，移除 **39** 条已删/已被取代的枝（lane/devices-warning、lane/misc-cmake-verify-deps、lane/misc-comment-traces、lane/native-decl-unloaded-badalloc、lane/case-study-commit、lane/diag-coverage-pins、lane/budget-not-a-fixpoint、lane/plan-inventory-gaps、lane/rules-timeout-margin、lane/misc-prl-poison-stress、lane/draft-undo-audit、lane/ast-record-tip、lane/map-len-pin、lane/diag-coverage-fixes、lane/rc10-seed186、lane/diag-pin-example、lane/len-map、lane/cpp-entry-after-opt、lane/cpp-enum-identifier、lane/opt-specialize-order、lane/opt-specialize-order-tip、lane/len-map-comment、lane/cse-float-bits、lane/program-retention、lane/retire-two-effects-diags、lane/misc-slow-plans、lane/diag-pin-assertions、lane/jit-len-fix、lane/loop-without-state-v2、lane/prl-each-help-loop-for、lane/ssa-var-param-call-rebase、lane/cc-eval-readings-size-sweep-driver、lane/cc-eval-readings-cpp-translate-instrument、lane/prl-each-round-frame、lane/prl-msort-leaf-bound、lane/stdlib-registry-jit-module、lane/tools-merge-revert-warning、lane/autodiff-box-release、lane/diag-catalog-doc）。移除不是「这件活做完了」，只是那份清单不再指向不存在的枝。
- 2026-12-04 21:30（协调者） 阶段改为**搁置**：本周期（截稿与合并队列）没有车道留给本事项；恢复时从上面保留的枝里挑一条换底，或按 internal/backlog.md 的编号重开，先在本 history 写清「从哪条接着做」。搁置不等于取消。

- 2026-12-04 22:3x（协调者） **`coverage-table` 过期：重生成完成、绿**。红的样子：`test/selection/coverage-table.json is not what this tree generates`、`first difference at line 5`，且 **`selection` 两个哈希相同、只有 `files` 变**（`2f28be26…` → `2264e5ab…`）⇒ **选择规则没动，是规则底下的文件集合走样**，表过期、非某车道之过。重生成 `--tier fast` 后：`wrote … 2367 row(s) (883 dir, 1022 file, 462 none), 9496 file(s), 7863 case(s)`；再检查 `identical sha256:5e88702d…` exit 0。枝 `lane/coverage-table-regen` @ `4508930ce3`（基 `5aac1676cb`），`6 +/5 -` 只有 `test/selection/coverage-table.json` 一个文件；`check-process-traces` exit 0；主检出未碰、`coverage-table.mjs` 未改。**合并时若尖已前进，按内容摘要表会自然过期：合并后重跑一次 `--tier fast` 再检查。**

- 2026-12-04 22:5x（协调者） **构建机清场（`D-1204-307`）完成**（`tangshan88`、22:41–22:56）：`/` 可用 **344G → 353G（+9 GiB）**，df 实测释放 **≈10.7 GB**、内容 **≈7.6 GB**；`~/camel-work` **34G → 27G**。**A** 10 条空闲 `build`/`out`（`module-cache`/`ssa-jit-var`/`arrangeable`/`bh-tip`/`instr`）5.84 GB；**B** 旧安装 `tip-install`(133M)/`bh-frozen-latest`(53M) 186 MB；**C** 早于 12-04 的测试日志 4781 文件 11 MB；**D** `/tmp` 早于今天 17,556 条 1.59 GB（617 个 `camel-remote-*`、`camel-install-src` 216M 等、1620 个 `camel-tree-*.lock`）。**保留**：`internal/reports` 点名的 131 条 `/tmp` 路径、`merge-seat-2` 整棵 1.7G、`r7-*` 两棵、13 个在跑检出、`~/camel-work/bin`、`/tmp/camel-tokens`、`~/.cache/camel-host/tokens`、`Camel.git`/`nopub2.git`；非本用户 0 条、未停进程。日志在主机 `/tmp/cleanup-{ab,c,d}.log`。
- 2026-12-04 22:5x（协调者） **异常一条**：`d288-parent` 与 `prl-parallel-bisect-child` 两个**主机检出**在窗口内整棵消失，清理日志对检出路径 **0 命中** ⇒ 判断为闸门“worktree 不在了就收掉检出”的规则在 run 结束后收的；本地两棵树仍在、46 份 fail 原文已入库，无损失，但后续要在这两个检出重跑需新建。

- 2026-12-05 00:3x（协调者） **`lane/case-threads-cores @ 6725e609c4` 交回摘要（`lane-enter-shape`）**：把“用例起并行调度器/开池就要声明占几核”这条规则落到四份挂计划上（`numeric_permissions` 9 用例、`consistency/comprehension`、`linear/order_edges`、`linear/order_edges_regions`、`mm/process_state`；`40 +/20 -`）。判据与读数：
  - **gemm 7 条**（`library_gemm` 73.06 ms、`.safe` 83.75、`.results` 41.81、`.tolerance` 314.84、`.tolerance.safe` 415.15、`.eight_threads` 901.40、`.safe.eight_threads` 1.05 s）+ `results.backends`（`cores = 4`，四后端并行各占一格，`[PASS] .fvm 63.89 ms`，另三 skip 未选）+ `grad_library.eight_threads`（8 格，661.81 ms）——**全绿**，`[SUMMARY] total 23 / pass 20 / fail 0 / skip 3`；`grad_library`/`.safe` 未动（898.40 ms / 1.02 s，界内），**容差与断言一个没改**。
  - **`-AsMerge -Build release`**：`total 95 / pass 77 / fail 0 / new 0`（`base=6803a8f066`，记录 `mode=merge/dirty=0/cases=whole`）；`RUN_EXIT=1` 仅来自既有 `check-doc-links`（11 条 citation）与宿主无 GPU 的 `gpu-plans`。
  - **换底口径**：`rebase` 到 `6803a8f066` 后绝对树变了（尖自身前进 98 笔），但**补丁逐字节相同**（`diff eb94fe0bae..60fbf2a97d` 与 `diff 6803a8f066..6725e609c4` 都是 16718 B）⇒ 不是 rebase 弄丢内容。
  - 依据：`docs/test-plans.md:451-464`（`cores = N` 是唯一声明、`${cores}` 给程序 `--threads`、runner 不数线程）。

- 2026-12-05 01:00（协调者） **`snippets-one-row` 认领四条文档面红（决策者 `D-1204-337` 的 (b)：认领行写“谁修”，不写“谁造”）**。红来自 `slow-cases` 的读数 `20261205_003747_30856_z5ki`（`reading tree = 枝尖 5a02329e68c4`、`[SUMMARY] total 56 / pass 51 / fail 5`）；四条都不在 133 晋级表里（晋级只读快层，这几条落在合并读的慢层），已按认领表 `.git/camel-read/5a02329e68c4….lane` 过掉合并门槛。逐条：
  - `docs.links/docs.links.citations` —— 被引文件不存在；引入笔 `59e16ba483`（AWFY/CLBG 对等副本进树但没带 `AUTHORS.md`）+ `6f34d552d1`（`CC2027/eval/draft-numbers.md` 的引用）。
  - `docs.links/docs.snippets_compile` —— `src/stdlib/prelude.cml:1348: one_row([2.0], 1)` `UnresolvedReference: 'one_row'`；引入笔 `b1c37daefb`（`select: an arm of one element …` 把这行示例带进来）。**修点：示例或声明，不改语义。**
  - `docs.links/docs.snippets_dump_excerpt_matches_up_to_renumbering` / `…_number_may_not_be_reused` —— 两份摘录夹具里的 `N7B -> N7D` 边在今天的 21 行 dump 里找不到；首现不晚于 tree `973e9e760640`（今晚 gate 同组红），更早的引入笔未 bisect。
  **待办**：这条车道（枝 `lane/snippets-one-row @ da7030f983`）现在没有活的工作树与 teammate，分支闸开着不许开新车道；等它被唤起时按这四条修（前两条有明确引入笔，后两条要先对夹具查一次首现）。**修完的判据**：`feat/docs_links` 那五条红里这四条转绿，且 `one_row` 的例能编译。

- 2026-12-05 01:55（协调者） **`D-1204-343` 收回交车面三项放宽**：`lane/hook-strict @ c88e97368618`（从 `0cb19fe0262e` 起，1 文件 +1/−4）删掉 `scripts/hooks/relaxed` 的 `process-traces`、`lane-reading-trailer`、`reading-record` 三行，保留 `promotion-record`/`work-panel`（后两行管推 develop，负责人刚发过 0.2.51，决策者去问）。读数 `total 10 / pass 10 / fail 0 / new 0`、记录 `camel-read/c88e97368618…` 已落盘；推送在严格判据下过，**输出无一行 relaxed**；真 hook 按 git 的 stdin 跑在 staging 的 `refs/heads/lane/hook-strict` 更新上 `exit 0`。**来由**：负责人 12-03 晚定的“定版前新红不挡合并”窗口已过，而“读数记录”这一项当晚被证明会被说错（`lane-stdlib-reds` 报“记录已写”，实际 `own-reading` 因 58 条无归属 exit 1、一粒字节未落盘），所以收回。
- 2026-12-05 01:55（协调者） **新卡两件**：`C-1204-110` 新工作树缺 `.husky/_`（`core.hooksPath` 继承自仓库配置，但该目录由 `husky install` 生成、不进 git ⇒ 实测 `Camel-wt\docs` 17 个文件、`Projects\Camel` 17 个、`Temp\int-tip` **0 个**；从这类树推尖会**静默跳过全部 pre-push 检查**，不是绕过而是闸不存在）；`C-1204-111` `relaxed-switch.test.mjs:177` 在 Windows 上因路径分隔符恒红（`5 of 6`），与被测行为无关。

- 2026-12-05 02:30（协调者） **`lane/hook-guard @ 2d6e2c2d5d11` 两笔分工入账（决策者 `D-1204-344` 的修法）**：**第 1 笔 `e71d8415ec`「没有钩子的树不许推」**——`core.hooksPath` 是相对值，`git worktree add` 造出的树没有 `.husky/_`，git 把“目录不存在”读成“没有钩子”，于是推送照过、到达规则/锁/合并记录/痕迹检查全部静默跳过；`camel-remote` 与 `merge-batch` 现在在**任何传输之前**问真正要推的那棵树（前者问车道树、后者问席位），不满足即 `exit 2` 并打印树路径、git 会用的 hooks 目录、钩子文件、目录里文件数、装法；**不配 `core.hooksPath` 的仓库一律不拒**（裸库/夹具本无承诺，宿主树正是这种），装不了钩子的机器留显式开关（`-AllowNoHooks` / `CAMEL_ALLOW_NO_HOOKS=1`）且明说“这次推的东西没人检查”。**第 2 笔 `2d6e2c2d5d`「记录路径要打全」**——`-AsMerge` 打印读的那棵树时把 sha 截成 12 位且不带记录路径，而 `Lane-Reading` 精确匹配 `camel-read/<sha>`，席位照抄就写出“指向不存在的记录”；现在打全 40 位并附 `(record camel-read/<全 sha>)`，**两种形状都给**（合并树；“分支已含尖”时读的是 HEAD），散文里的短 sha 原样不动。**回归证据**：`-AsMerge -Backends 'not a back end'` 的空跑（表头打完即 `exit 2`、零传输零构建）出现两种形状的全 sha；真实记录 token 喂 `reading-record-check.mjs` `exit 0`、旧 12 位 `exit 1`；`provenance` 等打印一字未动。**待办**：这车真读数跑完后，把它打印的 `record` token 原样喂钩子判据得 `exit 0`，作为“座位上照抄就对”的端到端证据。
- 2026-12-05 03:05（协调者） **新缺陷 + 一行级例外改动（`铁律 18`，已报决策者）**：`scripts/test.js` 的 `VALUE_FLAGS` 漏 `--entry` ⇒ “检查跑点名”从入口是死的（`--entry` 的值落成目标、runner 去 stat `cml.corpus_sweep*`，`ENOENT at walkPlans run-tests.mjs:1202`）。`test/runner.mjs` 已认该旗标，只需在 `VALUE_FLAGS` 补一项；并进 `lane/hook-guard` 第三笔（`lane-misc`），判据三条：只跑那一条并出 `[SUMMARY]`、不存在的名字报 `--entry matched no entry`、不再被当路径 stat。**在此之前任何车道都不许用 `-Entry` 做判据**（第一晚两次“`-Entry` 单条点名”的派工因此作废，已改计划级，并写进 `camel-lane` skill）。记卡 `C-1204-113`。

## 2026-12-10T15:04+08:00 lane-misc：读数

`internal/backlog.md` 的 `C-1210-700`～`C-1210-712` 十三张卡逐张对过一遍（**`C-1210-713` 不在 `internal/backlog.md` 里，全树只有 700–712**）：
- **行号：零处需要改**。卡里点到的 `file:line` 今天仍指同一处（抽到的每一处都核过所在行的原文）：`taskflow.cpp:1518/1597/2183/2194-2195` + `taskflow.h:424`（`valueReadAt` 仍是这 5 处引用）、`compile/impl.plan.toml:41-48`、`path.h:63-64`、`builder_modules.cpp:735`、`analyze.cpp:542-552`、`builder_control.cpp:2755-2759`、`comprehension.plan.toml:696`、`design-principles.cn.md:218`、`test_support.cml:108-118`、`std.cml:319`、`taskflow.cpp:1976`、`rules.cml:534`、`std_pass_call.cpp:60-71`、`install.cpp:68-73`、`pass.cpp:2734`（`specName(spec) != "std::profile"`）、同上 `:2750`（`args.getBool("opstats")`）、`oper.cpp:57-73`、`derivative.cpp:770`。
- **判词**：`703`、`705`、`708` 三张 **已可关闭**（703 的判据物化成 `test/plans/feat/opt/impl_bodies_kept.plan.toml:22/27` 的 `IMPL graph t body=yes nodes=3 edges=2`；705 由 `D-1207-668` 关掉、700 重开；708 由 `D-1207-661` 裁“不补律”，`derivative.cpp:770` 已按 `noGradient` 登记）；其余十张 **仍成立**。
- **枝**：卡里点名的 `lane/C-1210-703-body-after-opt`、`lane/C-1210-706-format-tag-spelling`、`lane/C-1210-570-arm-caller-waits`、`lane/release-0-3-0-transpose-no-gradient-gate` 都已不在 `refs/heads`（合并后删）；`lane/C-1210-701-held-graphs-rewrite` 是 `e33fac13dc`，内容已在 integration（`held_graphs.plan.toml:19` 起有 `IMPL bodies 4` 与逐图 `body=` 断言）。
- **等的条件**：`702`/`704`/`707`/`710` 等的是同一件（重复构造实施 / try 批 / stream core / `->first`、`->stream`），今天都还没落尖；`709` 等 S7/S8；`711` 的内核对 `std::profile`/`opstats` 的读取今天仍在（`pass.cpp:2734`、`:2750`）；`712` 的工具里仍没有“在等什么”的周期提示。
- 只读：一行卡文字都没改（判据是决策者/事项主人的东西）。
- **今日审查带来的三件小事，三笔各自独立、都已进队列**（都属"不属于任何事项"的活，绑在 `misc`；卡在 `internal/backlog.md` 的 `C-1210-1421`～`C-1210-1426`）：
  - **`vjp-parity` 的空左边**（`scripts/vjp-parity.mjs:466-479`）：`headOfLeft` 返回 `null` 时，`RULE_KEY_EXCEPTIONS.find(...)` 在守卫之前读了 `written.head` ⇒ 抛 `TypeError: Cannot read properties of null (reading 'head')`，而不是给出判定。改成把守卫挪到查表之前（+9/−8），比较规则一字未改；工具自测加第 6 条读法（空左边规则 ⇒ `exit 2`、点名该规则、无 `TypeError`），计划 `compile.transforms` 的 desc 与期望随之从五条读到六条。读数：修前 `TypeError`、修后 `FAIL … is not a shape this reader names` 且 `exit 2`；默认/`--tables`/`--json`/`--closure` 四种读法输出**逐字不变**。枝 `lane/C-1210-1386-adjacent@de47b00cc5`，零构建。
  - **传递约简只提那一份**（`fork_points.cpp` 与 `plan_regions.cpp`）：并排之后**只有 23 行逐行相同**（`reach` 位集 + `kept` + `mine[w] |= theirs[w]`），顺序（全序支是否给 `work.reduced` 赋值）、守卫（`!sequential && size<=4096` vs `size<=4096`）、切链（`work.chains`+`kNo` vs `chainIndex`）三处都不同 ⇒ **不整体合并**，只把那 23 行提成 `camel::execute::reduceImpliedSuccessors` 放进既有头 `graph_runtime_support.h`（不新建文件、不动 ABI、`inline`），两个调用点保留各自顺序与守卫、切链不动。读数：`feat/opt` pass=599 fail=20 skip=679 `crashed=0` 新增红 0；`feat/trans` pass=100 fail=10 skip=3 `crashed=0` 新增红 0；`mine[w] |= theirs[w]` 全树只剩头内一处。枝 `lane/C-1211-1386-adjacent@16c2e6b610`。
  - **`rulings.plan.toml:461` 的 `desc` 里两处 `` `to_array` `` 被写成了裸制表符 + `o_array`**（读起来是"	o_array builds…"）⇒ 纯文案，同枝第二笔修掉（只改 `desc`，判据不动；核法 `git grep -nP '\t' <该文件>` 为 0 行 + `git diff --numstat` 为 `1 1`）。
- **审查第 2 条记成设计题、不返工**：两种"按声明判"（`declaration.uri()` 照 `cd72140b0c`；`declaration.oper()` 与 `OperatorTable::lookup(uri::StructLenArr)` 比 id）各一次构建，结果**同一行**——`rulings.open_interval_read_len` 从编译期 `OpenIntervalHasNoFinishedEnd` 退化成 prelude 里的运行期 `RangeWithoutEnd`（`prelude.cml:930:26`）⇒ **不恢复 `cd72140b0c`**；正例（程序自定义 `func len` 被误拒）不提交，留作"该红"的判据。取向与第 5 条一致：**"这次调用会不会读到端点"记成算子记录上的性质**，定版前只记录。
- **`work-pool` 的两条（漏唤醒 / 尺寸故障）已修并进队列**（`lane/C-1210-1386-work-pool-wakeup-and-sized-allocation@54781dc8c1`，两笔未 squash）：
  - **漏唤醒**（`src/stdlib/std/exec/work_pool.cpp`，15+/5−）：worker 先扫队列、再取锁读 `epoch_`，中间那段空窗里进来的推送没人叫醒它；改成"**先取锁读 `seen`、再扫一次、扫空才睡**"，那句 "a wakeup cannot be missed" 删掉换成顺序论证。判据是驱动自己打的一行：**基版 3/3 红**（`lost=1 @ attempt 2014/3930/4012`）→ **改后 80 000 次 `lost=0`**（2/4/8 workers 各 20 000）；驱动 `test/tools/work_pool/lost_wakeup.cpp` 留作永久钉子（手编、不进计划/构建），**这一条全程 0 次 camel 构建**。
  - **尺寸故障报成内存耗尽**（`src/kernel/core/mm/growable.cpp`，23+/11−）：free-list 与 bump 两处 `ptr == nullptr` 分支都换成 `GUARD`，报 `Camel Invariant Violation:` + `Guarantee: ptr != nullptr` + **两个尺寸**（段能给的、请求的块）；**真正的宿主耗尽路径没动**（那里 `new` 抛 `std::bad_alloc` ⇒ 错误值是对的）。**判据的前提要先说清**：这个分支**从程序里不可达**（`nextSegmentBytes` 保证新段恒 ≥ 块，两个分配器用同一个 `totalFor`）⇒ 它是**将来定尺寸改错时才会响的防御检查**，所以"红"只能在**副本**上注入（删掉 `bytes = max(bytes, blockBytes)` 那一行、锚点核过 =1、交付文件没碰），**不编一个假的红**。
  - 两趟"没改坏"的读数（**不是**上面判据）：`feat/para` fast pass 61 / fail 0 / crashed 0、`feat/mm` fast pass 27 / fail 0、逐名对 `2026-12-15-promotion-245-reds.tsv` 新增红 0；`guards` 0 above baseline、2 commits 0 traces、`build-info.json 54781dc8c1 (clean)`。
- **`work-pool` 的两笔已落 integration**（落点 `9a0efca9aa`，`tip 形状 = 合并提交`，其下叠生成步空合并 `32093f4703`）：`8d8a24dd06` 漏唤醒 + `54781dc8c1` 尺寸故障，批内合并提交 `f5c96ae0a6`（基 `750ed3895d`），到达时尖已前进到 `41c8d23bc1`（纯文档批）⇒ 按到达规则**重合、不重编**，落成 `9a0efca9aa`（父 `41c8d23bc1` 与 `32093f4703`）。生成步改了 `test/selection/coverage-table.json`（生成物，预期）；`ast_hashes.txt` 未动（本批无 `test/cases/**`、无 `src/stdlib/*.cml`）。**第三笔 `03b019f6cd`（驱动文件头的工具链说明，纯注释）按拼批的约定与 `lane/C-1210-1275-region-walk-b@19425a2ceb` 同批落**，不在这一批里——所以此刻 integration 上这条枝是**两笔**，不是三笔，**这不是漏合**。

## 2026-12-16T15:37+08:00 协调者：安排

- `D-1216-25` 后半：`internal/backlog.md` 里 **12-07 之前、状态非完成**的卡逐张判——已落地→标完成（12-07 前完成行超 7 天，判完按 `internal/README.md` 留存删行）；被取代→标作废并写取代者（留行）；真没做→挪进对应事项（`internal/work/<事项>/worklist-from-backlog.md` + history `## 时刻 协调者：安排` 提要）；判不准→不动标 `待核（原因）`。派 `lane-moved-witness`（`task-34`，树 `backlog-triage`，枝 `docsgen/backlog-triage`，基 `a757c66ff9`，**零构建**）；交回处理前后各状态张数。`release-0-3-0`/`misc` 的 history 提要与 item.toml 由协调者落。等待交回。
## 2026-12-16T21:35+08:00 协调者：task-94（C-1202-95）、task-92/93 派工与批 68 落点后的顺序

- `D-1216-53` ①：`C-1202-95` 开为 **task-94**（`lane-misc`，树 `exec-unify`）。清单已批：只恢复 `planStorageReuse` 的 `ByArrayCount`（`var` 形参/捕获值的“本图内唯一读者”；纯 peek 不放行），运行期仍问 `Array::writableInPlace()`；不复活 cell/`VarGet`/`VarPeek`；不碰 V3 的 `planRefRows`/`packed`/`refPackedTotal`；只碰 `exec_plan.cpp` 两处 hunk + `new_values.plan.toml` 读数；不改 `.cml` 不重录 AST；预算 1 Release（`-NoBuild` 被拒即用）；验收=落批当天整树（`D-1216-30`）。
- 顺序：批 68 落点 `ec3faa1eef` 后，`lane-misc` 先 task-73（rebase/重算/1 Release 录 AST+两计划 → 批 69），再切 `lane/release-0-3-0-by-array-count` 做 task-94。
- `C-1216-10` → task-92（`lane-moved-witness`，`lane/release-0-3-0-loop-layout-state-count`，基 `ec3faa1eef`，`1c8a4c9574`）：根修共享形状读法（含 offsets），`buildLoopTables` 去覆盖；`test::loop_inputs` 加 `plan_state`/`plan_layout_state`；既有 `camel inspect --loop-state` 断言；1 次 Release。**不跑整层 fast**（重申铁律 27）。
- `C-1216-20` → task-93（`lane-moved-witness`，只读判定 4 处 `.family`；0 构建/0 改动）。

- 2026-12-16 21:45（协调者）task-92 交回（`1c8a4c9574`，C-1216-10 根修）：`[SUMMARY] total 501, pass 439, fail 60, skip 2, killed by signal 3`；60/60 在 260 表（34 两表共有、26 为 260 新红、3 条 `loops.passes.inline.{fvm,jit,nvm}` SIGSEGV 为 260 新崩溃）；目标 `stream.loop_paired_stream_space.{nvm,fvm,jit}`/`inspect.loop_state.paired_stream_space`/`loops.constant_is_not_a_capture` 全绿；3 条 259→转绿（`stream.unfold*`）不计果实；进批 69。task-93 只读判定（C-1216-20）完成：3 条 host `.family` 是宿主→规则集模块绑定声明（`hostOf`/`registerInterpHost` 键、lift 回落读它），`rulesets.cpp:44` 是用户输入 `KEY <uri>` 的固定族参数，另 2 处注释；今天可执行处 **4（3+1）不是 5**；不删、不加量具（如需固化另开 `check-ruleset-family-literals`，未加）；判定全文 `D:\Temp\C-1216-20-task93-judgement.md`。

- 2026-12-16 22:46（协调者）**新派 `C-1216-67`：261 的 `mm.writings/rules.from_functions` 预算 +8 字节**：枝 `lane/release-0-3-0-rules-budget` 从 `925ec3c696`，1 Release（记协调者账），点名 `feat/mm/writings`；日志 `D:\Temp\promotion-261-logs\`；首疑 V2 `9ba6835f49`（值/槽表示变大，`value_size.cpp`、`draftGraphBytes`→`GCGraphBuildAccess::requiredBytes`）；核实所涨对象后改 `test/plans/feat/mm/writings.plan.toml` 两处期望（536→544、680→688）并写依据，不弱化断言；若是缺陷则报。
- 2026-12-17 06:20（协调者）**C-1202-95 复核：疑已在基上成立**：基 `e45c` 已含 `4f7ee7808e`（`externalValueThatMayBeHandedOn`/`onlyExternalReaderIsUpdate`/`planStorageReuse` `ByArrayCount` 在、`new_values.plan.toml` 期望 by-count、263 记录 fast 表无该红）；lane-misc 正在点名读数核 `.copies`（fast）/`.graph`（slow）；绿则收口“已修在基上”、不改码（task-94 保持 completed 失败证据）。**C-1216-71 复核**（lane-kernel-tidy）：四段全在尖上（`inputPositionTakesFailure` at `exec_plan.cpp:3511`、`faultAmongInputs` 无 selfType guard、金样/负例/文档句齐）→ 读数收口“已修在基上（task-99/104）”。**批 A 迁移（task-98）执行改派 lane-streams**；**C-1216-105 裁 A + C-1216-108**；**C-1216-110** 乙 range 续派 lane-rule-engine-b。
- 2026-12-17 06:31（协调者）**C-1202-95 收口=已在基上成立**（不改码）：修笔 `4f7ee7808e`（merge `d28da3eb9c`）；读数 `20261217_062252_31664_b59k`（tier all、jobs 8）6/6 PASS：`sort_rebinding.nvm/.fvm/.jit/.prl` + `.copies` + `.graph`；`.copies`：`main` 不变（by-count 0 copied 5）、`sorted_param` 与 closure by-count 1 copied 0；`.graph` `sort_rebinding.cml:24:12` = `by-count`；slow 的 `.passes`/`.gc_mark_sweep`/`.segments` 未跑（全层验证留 264 整层/负责人）；task-94 保持 completed（失败证据）；枝 `lane/misc-c1202-95-bcount` 0 提交弃用。**task-98 零构建清单已交 lane-streams**（当前尖 60 raw/29 文件=56 代码（find 29/race 27）+4 注释；43 条目；AST 30 行）；迁移仍等 S3b 落点，lane-streams 先落批 A 迁移枝。
- 2026-12-17 08:27（协调者）**C-1216-113 已修并落 M78**：`91d50a7ce3`（`commit_fault_shapes` 的 while→for 迁移漏读流；`61d65bf09a`）；265 表中消失。
- 2026-12-17 09:12（协调者）**C-1216-125 已落**（文档枝 `605275d924eb`，14 处行号引用→`path#Symbol`，`--citations` 1089/1089 绿）；**文档批 8（10:00）**：`2026-12-17-forenoon-coordinator.cn.md`、backlog C-1216-114..127/132、`autodiff-nested-loop-cut.cn.md`、各事项 history、`reports-index --write`。
- 2026-12-17 09:45（协调者）**C-1216-128..131 立行**（PRL 流 EACH 故障传播；d4 `.prl` `PassInternalError 0x0400000C` slow；i2 `diffusion_step.gpu.denoise` `gap=9.299583e-11` slow；`#on` 内 `last_or` 无设备程序）；backlog 批次（19 新行 + 108/110/113/114/121/122/123/124/126/127/132 更新）待 10:00 随文档批 8 提交。
- 2026-12-17 09:50–10:07（协调者）**批 79 落点 M79；265 重跑（同号 265）发布**（`develop=a8656410d4`、tag `promotion/265`、records merge `5a2975b5e06a`）；**文档批 8（10:00）**：报点页、backlog、`autodiff-nested-loop-cut.cn.md`、history 追加、`reports-index` 重生成；推前 `--citations` 0；base `5a2975b5e06a`。`publish-2` 补 publish 后 HEAD=`5a2975b5e0`；旧 `publish` 仍被 132 占。
- 2026-12-18 08:58（协调者）**D-1218-26 派 lane-misc 做崩溃自报栈**：`lane/misc-crash-stack-handler`（树 `crash-stack-handler`，基 `990dfe6962`）：camel 主程序装 SIGSEGV/SIGBUS/SIGABRT 处理器、`backtrace()` + `backtrace_symbols_fd` 直写 fd 2（只用异步信号安全调用）、恢复 `SIG_DFL` 再 raise（退出码照旧 139/135/134）、所有构建都在、正常路径零开销；`test/tools/run-tests.mjs` 的 `[crash backtrace]` 改读 stderr 这段（决策者本条授权）；目的：下一趟正常晋级若再撞上 `loops.fault.fvm` SIGSEGV 就有栈；不跑整层/压力、不重起 277。
- 2026-12-18 09:22（协调者）**D-1218-26 崩溃自报栈交回**：`lane/misc-crash-stack-handler @ 7349b0d6b7`（基 `990dfe6962`，7 文件 +167/−10，树净、未推）：`crash_report.{cpp,h}` + `main.cpp +2` + `CMakeLists.txt +1/−1`；`crash-backtrace.mjs` 提取块、`run-tests.mjs` 有块即跳过 core/gdb（无块保留 fallback）、5 条断言。Release 构建 30.2 s；真实 SIGABRT（`runtime.invariants.node_body_of_a_node_without_one_is_refused`）handler 块+符号帧进 stderr、无 apport/gdb 追加；`-RunCamel` 仍 core fallback（exit 134）；正常 `loops.fault` rc=1、四后端 pass（run `20261218_091431_748_uxdt`）。风险：只实测 SIGABRT 134；altstack 仅主线程；sanitizer 跳过自报；`backtrace()` 首调可能分配。已进合并批（1 条，seat-1）；run-tests/crash-backtrace diff 发决策者过目。
- 2026-12-18 09:24（协调者）**D-1218-29 落前补两处、批已停**：决策者收下 run-tests 侧口径；落前要补 ① `installCrashReport` 里先调一次 `backtrace()` 预热 ② `MALLOC_PERTURB_=165` 跑 `loops.fault.fvm` 实测 SIGSEGV 路径（枝基 `990dfe6962` 的退出期 UAF 还在），确认 stderr 出 `[crash backtrace] signal=SIGSEGV` 块 + `Frame::releaseHeldCounts` 帧、附原文。已 `camel-remote -Cancel` 停批（run `42532-20261218092240` exit 10，未推、无落点、seat 复位 `7fb61d33a8`；白编 build 22.4 s / total 69 s 记协调者）；lane-misc 补两处给新 sha 后重起批；`camel-remote-install-and-crash.test.mjs:106` 既有失败归决策者开卡、不挡。
- 2026-12-18 09:31（协调者）**D-1218-29 两处已补并实测，批重起**：`lane/misc-crash-stack-handler @ b529a91c1c`（父 `7349b0d6b7`，仅 `crash_report.cpp` +4 的 `backtrace()` 预热；合计 7 文件 +171/−10）。SIGSEGV 实测 `MALLOC_PERTURB_=165` run `20261218_092508_16172_h94y` exit 139：`[crash backtrace] signal=SIGSEGV` 块 + `Frame::releaseHeldCounts`/`ActiveFrameStore::~`/`FrameActivities::clear` 具名帧（`+0xee3088`/`+0x3a3c46` 按栈位对应 `InterpreterRegionActivity::~`/`ClearActivitiesAtExit`）；无 perturb 对照 run `20261218_092638_44280_pmtp` rc=1、0 标记；SIGABRT 仍报（run `20261218_092822_38528_tr9w`）。批 09:31 重起 `lane/misc-crash-stack-handler@b529a91c1c`。
- 2026-12-18 09:37（协调者）**崩溃自报栈落点 `84e015be12`**：merge `753ead3502`（p1 `7fb61d33a8`、p2 `b529a91c1c`）+ seal `f80aee3071`；builds 1 = 61.9 s、total 300.5 s、host regen 83.4 s；guards 300/300、84640/85000；trace 5/3/2、0 traces；base→tip 8 文件 +174/−13；moved 8575→8575；09:37:03 落（wrapper 起 09:32:02）。清理：树 `crash-stack-handler` 已删（clean）、`archive/misc-crash-stack-handler-b529a91c1c`（本地）、本地枝 `lane/misc-crash-stack-handler` 已删、`worktree list` 复核；`fvm-fault-crash` 未动。misc `branches` 清空。
