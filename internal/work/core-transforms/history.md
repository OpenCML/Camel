# 求导与程序变换按设计做成 reinterp 之上的库

## 2026-12-02T12:24+08:00 决策者：阶段

立项，当前阶段：讨论。
## 2026-12-02 12:30（协调者）

- 决策者立项：`jvp` = `reinterp<jvp 规则集>`、`vmap` = `reinterp<vmap 规则集>`，求导只留 `vjp.cml`；C++ 引擎 `src/stdlib/autodiff/` 在新路全过后删除。开发在决策者子代理（`dm/core-transforms`），协调者做机械的一半。
- 机械的一半已完成：`verify/core-transforms-vjp @ a6c9c51903`（已推 GitHub、**不合入**）——`test/cases`、`benchmarks`、`showcase` 共 403 个 `.cml` / 405 条 import 从 `autodiff` 改到 `vjp`；刻意保留 56 个（49 个 engine↔library 对照、7 个用旧 `has_aux:`），后者单独列了"改成什么"的映射表。
- 读数（树 `a6c9c51903`，二进制 `739242c2c5cd`）：三个 parity 工具 exit 0；autodiff 五个计划 479 次执行 `pass 191 / fail 145`；`feat/trans` 124 次 `pass 122 / fail 2`。归因：缺规则 13、缺形状 74（调用 36 / 递归 20 / split 正向半边 9 / 调用体 8 / 循环 1）、数值 7、断言不符 45(+2)、环境 6。红全落在被改导入的用例上，保留 engine 的 56 个文件 0 红 ⇒ 是"库比引擎窄"。
- 决策者拍板：47 条断言不符原则上批重钉（逐条给旧/新/理由，在子代理的枝上做，不在验证枝）；5 条编译器内部错误按缺陷修；`GRAPH_STATS graphs 1→149` 单独查是否每次调用多建图。页面已提进 `internal/reports/2026-12-02-vjp-migration-failures.cn.md`（`b4f000b706`）。
- 派工与回执：`D-1202-069`（立项、机械一半归协调者）、`D-1202-074`（页面推 integration、验证枝推 GitHub、47 条重钉的条件、新缺陷开票）。

## 2026-12-02 19:30（协调者）那 8+2 条的复核：不是缺 lowering，是库路缺"导出前的静态展开"

- **复核用的开关**：`scripts/autodiff-parity.mjs` + `scripts/lib/autodiff-cases.mjs#rewriteImports`（把 `import … from autodiff` 改 `from vjp`；`with_grad(f, has_aux: true)` 写成 `has_aux(f)`），引擎跑原文件、库跑用例旁的 probe。在当尖 `5f3d1d7d20` 上逐条跑，**probe 与临时计划用完即删、树 `status` 0 行**。
- **10/10 同一个形状**：库路图里 `transforms:first_with_as_param / jvp / split / transpose` 各 1 个 —— 库的 `with_grad` 就是 `transpose(split(jvp(f)))(seed)`，三个**运行期变换节点**原样留在图里。7 条停在 `transforms:transpose`；`export_grad_mean` 与 `ort_core_slice_grad`、`ort_slice_grad_stride` 停在 `transforms:reinterp` 的**属性 `macro`**（`exporter.cpp:885-935` 的 `not classified`，`node_attrs.h` 命运表里没有这一行），**不是缺 stride/axis 属性**。
- **为什么"按 id 补 lowering"不成立**：`exporter.cpp:4800-4818` 有一段专门分支与注释——`transforms:jvp/split/transpose` 不是张量算子，它的**入参与回值都是函数**（反向是运行期机制），"no entry in the table can express one of these"。⇒ 名单不是"算子→补条目"。
- **真正的缺口两条**：① 库路缺**导出前的静态重写/展开**（把 `transpose(split(jvp(f)))` 在编译期按 `#transpose`/`#vjp` 的规则集展开成张量图再交给 lowering；引擎路之所以绿正因它直接造张量图）；② `macro` 在命运表里没有行，`reinterp` 那 3 条要补行、或随 ① 一起消失。**已报决策者，等他定要不要立"库路静态展开"这件事。**
- **`lane/core-transforms-onnx-uri @ 5f3d1d7d20`**（8 处 uri 的账）读数：`total 3102 / pass 3089 / fail 5 (known 5, new 0)`、`[TREE] clean`、`check-operator-uri-literals` **440 → 432**，已派合并位。

## 23:45 `core-split-arms` 整枝并进来，判据合并

- `dm/core-split-arms` 已在 `08b5591e12` 合入、现尖 `75cef4a996`（决策者 `D-1202-311`）；**它不再单独读、不单独落**。
- 本事项的读数要**带两条判据一起**：`core-transforms` 自己的 + 按臂拆分的（**parity 144 例 `different` 必须 0**、快层全后端、`feat/linear`、`feat/para`）。
- 单独读那条已停（`52b65e481b` 与当尖 18 冲突，同源于 kinds 那车；已得快层 6 条红里 5 条在基上就红、`refusal_nested_if_recursion` 留待合并后判）。
- 等 `dev-transforms-2` 合过当尖推新尖后当轮读。

## 00:35 `dm/core-branch-library` 并进本事项

- 决策者 `D-1202-315`：`dm/core-branch-library` **归本事项**——以 `core-transforms` 为底，是**库求导里分支类拒绝**的修复（标量 `max`/`min`/`abs`/`relu`、`grad_struct_all_discrete`），**随 `core-transforms` 之后落**；作者 `dev-brch`，`dev-transforms-2` 把它并进 `core-transforms`。
- 读数口径：**不单独读、不单独落**；随 `core-transforms` 新尖一起判，判据里点名"库求导的分支类拒绝（标量 `max`/`min`/`abs`/`relu`、`grad_struct_all_discrete`）"。
- 与 `dm/core-split-arms`（`D-1202-311`，同样随本事项落）一并说明：本事项现在是"`core-transforms` 自己 + 按臂拆分 + 库求导分支类拒绝"三条判据合并读。

## 00:30 `dm/import-transforms-refusals` 定为"取用来源枝"（`D-1202-323`）

- 决策者定：**不送测、不落**。它只是那 7 笔旧提交的取用来源，由 `dev-transforms-2` 挑着并进 `dm/core-transforms`，**随 `core-transforms` 一起读**。已从合并队列撤掉。
- 停之前那份读数（枝 `09e8c2732aa7`、rebase 到 `ac2c7bdaf5`；同口径基线 = 枝主 run 自己的 309 份计划、在尖 `b0d4ceb884` 上跑）：
  - 基线：`PASS 4975 / FAIL 10 / wall 343.5 s`；10 条红里 `registry.docs_complete`、`native_state_checkpoints` 是基线新出现的尖面红（已记，非本枝）。
  - 枝上：失败 265 个用例名、`new ≈ 255`，集中 `autodiff/grad/export/gpu`。
  - **抽样 10 条诊断，7/8 是缺件型**：`Unresolved reference: 'vjp'`、`transforms: jvp has no forward transform`、`ExportUnsupported`、`jvp cannot differentiate through :op/idx_take` ⇒ **不是坏改，是依赖未落**；当尖 `b0d4ceb884` 不含 `dm/core-transforms`（含 `branch-library`）。
  - 两处口径标注：枝读数落在别人 `read-attempt` 的窗口内、**无 `[TREE] clean`**（记"读数环境不完整"；红白比较不受负载影响）；基线在 `b0d4ceb884`、枝 rebase 到 `ac2c7bdaf5`（之间只有 docs/merge，不换基重跑）。
- 判词：**不可落（依赖未落）；应在 `core-transforms` 之后落，单独读不成立**。以后这类"取用来源枝"不送测。


- 2026-12-03 05:50（协调者） **`discrete_loop_state` 两堵墙（`lane-block-hash` 止损交回，决策者 `D-1202-418` 判归本线）**：
  - 第一堵：`jvp` 的 Access 用 `liftedShapeOf`（**签名口径**，问 `gradientTypeOf`）判"聚合是否按两半承载"，对 `(float, int[])` 答"是 pair"，而填充侧（`mixedMemberTypeOf`/`liftedLoopValueType`）按**成员逐个**写 ⇒ 投影拿不到切线、出口 `skip=tangent`；改按机器口径 `pairOf` 即可过。**未提交**，补丁 `D:\Temp\nkf2-car1-jvp-plus-diag.patch`（含诊断，接手第一步剥掉）。
  - 第二堵（止损）：`transforms: split does not build this function (… the half would have to copy a body region)`（`out/latest/stdlib/vjp.cml:199:19`）——`split` 要**复制 loop 的 body region**（`split_internal.h:758-767`），是 split 的 loop 切口结构、设计层。
  - 决策者判：jvp 那半与 split 的 loop 切口**都归本事项（他的子代理）**，不进协调者 backlog；**不做**独立的"签名口径 vs 机器口径"普查——修法是"聚合是否按两半承载"**收成一个定义、两侧都调它**，普查随之完成。⇒ 全册 `80→78`（两例 onnx 已 same；`discrete_loop_state` 仍 `library-refuses`、`cause=tangent`）。

- 2026-12-03 06:00（协调者） **screen 侧 A 方案落地（`lane/node-kinds-folds-2 @ 19a28f2d32`，一笔 3 文件，fold 行为一字未改）**：`rewrite.h` 收出唯一字段表 `MergeKey = std::tuple<std::string, Type*, normKey, withKey, region, uint8_t>` 与 `mergeKeyOf(graph,id,region,permissions)`（draft/冻结图两个适配器共用一份字段表），`generic.cpp` 的 `mergeIntoEarlier` 改调它，`screen.cpp` 只加一条承认（`mergeKeyOf(graph, ref, {}, permissionsOf(graph, ref))`、区域传空 ⇒ 只放宽不漏判）。**准入三条全绿**：① `mnist.cml` 的 `std::jgir canonical=true` 与基准 `cmp` 通过（37404 行、`:op/ltod` 28、`control` 227 三数全回原值），且**这一面 127 个程序全一致**（`CANON_127_DIFF=0`）；② parity `library-refuses=78 / different=2 / same=199`（改前同机同树 80/2/197，两例 refuses→same、其余类别不动）；③ 三计划 fast `total 388, pass 291, fail 0, skip 97`、守卫 `checks: 2 run, 0 failed`。fold 侧收窄那笔（`7fe2ef72d4`）已 `reset --soft` 撤回，只作记录。
- 2026-12-03 06:00（协调者） **`discrete_loop_state` 仍差 1（①）**：jvp 的 `NodeCase::Access` 用 `liftedShapeOf`（签名口径）答"聚合按两半承载"、填充侧 `mixedMemberTypeOf`/`liftedLoopValueType` 是机器口径（`Tangent<int>` 零切线、按成员写）⇒ 改按 `pairOf` 判即可过；第二堵墙是 `split` 的 loop 切口要复制 body region（`split_internal.h:758-767`，原文 `transforms: split does not build this function (…)` @ `vjp.cml:199:19`），属设计层。jvp 那半未提交，补丁 `D:\Temp\nkf2-car1-jvp-plus-diag.patch`（含诊断，接手第一步剥）。

- 2026-12-03 06:05（协调者） **送测 `dm/core-transforms-2@f6fe3a0b3b`**（一笔，基 `0905736a4f`、对当尖 merge-tree 干净、AST 0 stale、过程痕迹 0）：'答值里数与可微值混合的调用整体提升、出口按成员读、经值的调用余切按成员槽拼'——修 `loop_residual_grad`/`loop_grad_struct_state` 一族的切线丢失，新例 `mixed_loop_answer_gradient`。作者读数：compile 2244、transforms 79（2 已知 XFAIL）、modules 1543 全过；**parity `different` 3 / 库拒 64 / same 214**；守卫 0 超基线。**落车前要核的一处**：`different` 2→3、库拒 78→64（多 14 例能跑）⇒ 必须点名第 3 个 `different` 用例并 `--show` 判它是"库拒放开后暴露的老差异"还是新差异；说不清退作者。只认 `-2`（推到已删的 `dm/core-transforms` 名下的副本不算）。

- 2026-12-03 05:55（协调者） **vmap 比较规则与 select_choice 七笔交回**（`lane/core-transforms-vmap-batch @ 4560891561`，树干净）：`forward.cpp` 四行（`<=`/`<`/`>=`/`>` 进 `kWrittenOperations`）、`vmap.cml` 比较规则与 `select_choice` 档案名、`vmap.cpp` 批内分支择臂 +121/−12、`rulesets` 期望 5 行（`keys=21→26`、`looked=26`、`hit=25`）、`transforms` 三例、`ast_hashes` 一笔。
  **真因一条**：`ruleKeyOf(":op/gt_d")` → `operationOf("gt_d")` = `"gt"` 不在 `kWrittenOperations` 里 ⇒ 返回 `nullopt` ⇒ `vmapRulesOf` 空 ⇒ 打印 "no rule"，**尽管 `std::rulesets` 印着 `>/2 -> vmap_rule_gt`**。它属"写出的形式"这一拨（与 `add/sub/mul/div/neg/pow` 同列），修法是往那张表加四行，不动 `forward.h` 接口、不碰 `ruleKeyOf` 分支、不复制算子。
  **包装问题**：这七笔叠在孤儿批处理栈（对当尖 `ahead 66 / behind 229`，`merge-base 78874dce01`），按铁律 31 不算干净交付 ⇒ 已令其从当尖起新枝 `lane/vmap-rules-only` 只 `cherry-pick aa732e07a9^..4560891561`；若编不过是因为依赖孤儿栈的批处理机制，原样报回、不搬批处理代码（那是 `task-685`）。**七笔与 `task-685` 的关系：已含，不要重复搬。**
  未跑的读数：`rulesets` 0 红（改后未重跑）、`check-ast-hashes --base` rc 0（记录在宿主做过、文件已提交）。

- 2026-12-03 07:05（协调者） **`lane/core-transforms-refusals` 处置完（`D-1202-444`，作者确认取代）**：四笔（`d9cc99a5e6`/`860de3447c`/`b6a1380511`/`318564899c` 那批）已在 `dm/core-transforms-2` 线上、在尖上；其余"语料导入扫描"与"钉值"也被这条线取代。标签 `archive/core-transforms-refusals-dce6059365`（本就存在、指向 `dce6059365`）留着；工作树 `rules-transpose` 干净（`porcelain` 空、HEAD `dce6059365`「transforms: a product with batch axes transposes at each batch index」）、无进程占用 ⇒ `worktree remove` + `branch -D`（was `dce6059365`），复查枝已无、标签在。**教训记一条**：这条枝交回后等了 12.7 小时才判（上限 12），下次"交回即排队、排队即读"。
- 2026-12-03 07:05 **`run-flagged` 四次的判词（`D-1202-444` ③）**：**"验证运行，非读数"**——`backend-speed / lane/tools-gate-layers` 那四次 45 分钟截断（未跑 7378/234/238/239 项）是**验 `--budget-minutes 1` 能不能拦的自检运行**（3m31s、1m32s，05:32/05:34 两次同类），本来就不是 `tools-gate-layers` 的读数；它的读数是另一次 `--changed` 8 份、0 新红。判词**不写"作废"**。

## 07:40 loop cuts ① 在基上已成立（`lane-arrangeable`，`task-693`）

- 基 `dm/core-transforms-2 @ a94484009a`（`fingerprint e3688b07d0cd`），未改任何文件：`discrete_loop_state.cml` 在 **nvm/fvm/jit/prl 全给 `2.0`**；`refuse_loop_no_channel.cml` 仍按 `has no gradient channel` 具名拒绝（nvm 与 macro 两条都判）。
- 原因是基枝 `5a49d47438`（"one function says how a value is carried (pair, members, plain)…"）与 `f6fe3a0a3b`（"…the exit of a loop or construction of such a tuple reads the members apart…"）已做「有切线空间给 pair、没有给值本身」，`jvp.cpp:2550-2562` 注释即口径原文。
- **剩余工作 = 机制证据**：Release 下 `CAMEL_LOG_*` 被编掉（NDEBUG），读不到 `REINTERP split … skip=loop`；需 Debug 构建（本地约 7 分钟）判这两个 loop 是**被切口接住**还是**回退磁带**。交接住 ⇒ ① 完成；回退 ⇒ 报协调者（判"库拒数降"没有证据）。
- **卡面路径已更正**：`src/stdlib/std/split` 不存在；真身 `src/stdlib/transforms/split_loop_cut.cpp`（`readLoopStates`/`readLoopCut`/`cutLoopGraph`）、对切在 `jvp.cpp`、共用判定在 `split_internal.h`。
- 旁证两条（不改代码）：把两个状态合写成 tuple 状态那条探针类型写错（`append` 要 `T value = T[]` 的元素类型）；「离散状态被切线链读到」(`a * float(len(ns)+1)`) 当前给 `2.0`（当常量、不拒），与 `refuse_loop_no_channel`（int 状态乘进答案）口径不同——已报协调者判是否属缺陷。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项最后那一笔
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
枝 `lane/core-transforms-loop-cuts`（正在换底，决策者判换底）以及各 `dm/` 枝
；清单按实际存在的枝重写（保留 **2** 条
，移除 **5** 条已删/已被取代的（lane/core-transforms-onnx-uri、lane/core-transforms-refusals、dm/core-branch-library、dm/core-split-arms、lane/para-boundary-account）
）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ dce6059365）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/import-transforms-refusals archive/dm-import-transforms-refusals）。

- 2026-12-04 22:16（协调者） **`lane/core-transforms-loop-cuts` 的判定**（插件点名“交回后等 37.9 小时”）：它**已被取代**——`D-288` ⑤ 定的是把 `242a9e0c20`、`2f2d5695e9`、`f425fe1a18` 三笔换底到尖、推 `dm/review-transforms-loop-cuts` 给决策者读；那条 `dm/` 枝（现尖 `9774d09158`，检出在 `Camel-wt\cc-eval-readings`）就是这份内容的新去处。所以 `lane/` 这条**不进合并队列**，等决策者读完 `dm/` 枝再判“合入（用 `dm/` 枝）或删（打 `archive/` 标签）”。
- 2026-12-04 22:16（协调者） **另记一条全局事实**：本队共享仓库 `D:\Projects\Camel\.git` 是**浅克隆**（`.git/shallow` 43 行），今晚 `22:15` 已 `git fetch --unshallow` 修好（根数 43→1 = `b2cdbf68ee`，D: 63.43→63.27 GB）。**浅历史会让 `merge-base`/`branch -d`/`git cherry`/`--changed` 全部判偏**，今晚据此做过的“已合/未合”结论要按完整历史重核；删掉的枝都有 `archive/` 标签，可逆。

- 2026-12-05 00:2x（协调者） **`lane/core-transforms-loop-cuts`（`f425fe1a18`）按“四问”判为已由 `dm/review-transforms-loop-cuts` 取代，不再单列合并**：
  - **问一（它想做什么）**：FUNC 节点不再带写掩码、`exec` 的 direct-invoke bind 归位、`core` 的“这个值带不带梯度”改在 tangent space 声明处问、AST 记录相应两行——四件事。
  - **问二（谁做了同样的事）**：`dm/review-transforms-loop-cuts @ bfe2412139`（四笔 `a6cf7df063`/`9d7ceccfb6`/`9774d09158`/`bfe2412139`，第三笔的标题与 `f425fe1a18` 的标题逐字相同），且按其交回：相对 133 红表**新增 0**、唯一自引红 `frontend.ast_record_changed` 已修绿、⑧ 的 11 条经控制组验为既有（底 `410935132b69` 上同样红）、面 42 files +92/−639。
  - **问三（原枝还缺什么）**：原枝领先 integration 7 笔、**落后 581 笔**，两枝内容相差 2947 个文件——差异全在“落后”里，不是原枝独有的活；原枝四笔已按笔序重放进 `dm` 枝。
  - **问四（怎么处置）**：**不合并、不删**（工作树 `D:/Temp/loop-cuts` 仍占着它，决策者已定“那棵树的车用完再删”）；存档标签 `archive/core-transforms-loop-cuts -> f425fe1a18` 已打。**队列里这一条读作 `dm/review-transforms-loop-cuts`**，排在 `dm/split-reds` 之后。

## 2026-12-06 清理线：阶段由「搁置」改为「等第三阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；按变换骨架第 5 步（第三阶段）排。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。

## 2026-12-10T14:18+08:00 lane-misc：安排

无归属枝登记：branches 加上今天无归属清单里归本事项的 1 条 —— "lane/C-1210-687-lookup-counts-all-ports"。

## 2026-12-18T21:25+08:00 协调者：T1（jvp 走 ReinterpWalk 骨架）不做，memo 留作骨架接口参考

`D-1218-72`：T1 不做、不另开枝。`lane-streams` 的 `D:\Temp\slim-transforms-t1-design.md`（零构建，未入库）说清：`JvpLift` 逐节点方法 1,674 代码行、`JvpLift::run` 1,014 行（setup/预处理/停点/收尾 837 行）是切向/部分切向/闭包/动 with 变体/循环收集/终态/#impl/函数值调用这些 jvp 自己的语义，不是 vmap 通用处理的重复；真正可共用的节点循环 78 行。T1-S（安全接缝、语义等同）净约 −0.05～+0.20k（可能为增），T1-M（再收端口/区域/分支/收尾）约 −0.2～−0.5k 且触语义；为一个骨架形状搬语义不值。**留作本主线“骨架接口”参考**：lift* 返回 `Fallback|Handled|Refused`；`Refused` 必须立即返回（骨架直接 readStop/返回，不跑 closeReadyBranches、不重写 stop，析构按旧 DiscardOnExit 丢支）；`liftFunc/liftCall` 钩子先于通用路径、jvp 的规则查找/#impl/终态/变体顺序留在 jvp；T6 不等价、不合并（`pairTypeOf`/`carriageOf` 与 `liftedShapeOf` 两组答案都留）。T4（T4-A 只抽失败诊断块）与 T5（按名特例照删）照做，走变换瘦身（`C-1216-217`）。

## 2026-12-18T22:04+08:00 协调者：tangentArgs 零构建清单——不是残渣、不删；LastCtrlInput 照删；替代另卡 C-1216-222

`lane-prl-each` 清单（基尖 `37b9a96974`，未改码）：**per-call 切线实参位集不能从类型/规则集推出**（`jvp.cpp:4059-4064` 明写签名算术不够；规则侧只知规则本身、不知哪次展开把哪些实参当切线；规则核是普通函数如 `mul_tangent(float,float,float,float)`，签名区分不了值与切线）。硬点读者 4 处：`src/stdlib/transforms/transpose/walk.cpp:1429,1642-1674`（mask→answerAt/valueAt/tangent-args）、`transpose/members/call_func.cpp:343-375`（`tangentMask==0` 还作“不是规则核调用”的分支条件）、`split.cpp:1249-1256`（非 Lift 签名 rule-kernel 调用要知道哪些实参是切线；`:1213-1247` 的 `valuePortsOf` 是“类型能承载”的参照）、`split_loop_cut.cpp:993,1031`（只判 `!=0`，即有无切线，仍是存下来的事实）。写入者 `rule_expand.cpp:1380-1404`、`jvp.cpp:1068-1078` 与 `4059-4078`、`split_internal.h:1294-1299`。只搬运/哈希/比较/编码：`draft.cpp:896`、`draft_clone.cpp:401-403,594-595`、`draft_fuse.cpp:219,258`、`draft_undo.cpp:50`、`graph.cpp:1391`、`graph.cpp:3540`（node hash 含 mask）、`graph.cpp:3598-3608`、`graph.h:319-323,330-338,1003-1011`、`draft.h:134,1017-1027`、`draft_construct.cpp:360-391`、`graph_block.cpp:210,300,522,1109,1544`；说明注释 `transpose/signature.cpp:322-328,109-117`、`split_internal.h:562-569`。

**协调者裁（已报决策者，默认开工）**：`tangentArgs` **不删**（留字段与线格式，`core-transforms` 枝本件不动）；**`LastCtrlInput` 照删**（无写者/读者、`graph.h:114`、`graph_block.cpp:1426` 只查不读；编码枚举同删）；替代承载（类型里带 Lift/每参数切线标记，或规则集按 `call→规则/展开` 身份可查）另卡 `C-1216-222`。与 `D-1218-75` 的“残渣”前提不符，等决策者回执。
