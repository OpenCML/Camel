# 合并计划（2026-11-25 夜，演练之后的修订版）

这份文件回答一个问题：**下一次有合并位的时候，按什么顺序合、每一步的判据是什么、哪几条不能合。**
它不是推送清单 —— 推送由集成步骤做，这里是「合成与过闸」。

> 上一版（25 步、按层分三段）在演练里被实测改了四处。**改动的地方都标了 `⟵ 实测`，理由写在同一行**，
> 因为「顺序为什么是这样」比「顺序是什么」更容易失传。

## 0. 现在的状态

```
develop              d6503a197c
origin/integration   22aa42ad27   （陈旧快照：整机断网，读数建在未刷新的引用上）
演练分支             seat/merge-rehearsal
第 1 层              c1f68eca3ee1   已验：NEW=0，三条新红转 [XFAIL]，known 27→30，retention 仍 PASS
第 2/3 层+17 修复    adbf4c62a7     12 条中的 41 条清掉（onnx 0/23、tiles 0/1 全清），
                                    剩下 48 条**整族归 C-1124-281**（Camel pass 跑完后程序多出模块图）
第 4 笔（made 随图）  f15fa88860     **当前恢复点**。整层 9547/8622/874/21/30 + signal 4
                                    比 48d221306e（9545/8561/933）：**新增 1、转绿 60**
                                    比 3 笔树 3e2152c2a8（9547/8278/1217）：**新增 0、转绿 343**
```

**恢复点 `adbf4c62a7` 的四件事（下一次合并就从这里接着走）：**

1. `⑯ op-overload-merge`、`㉑ gir-opertarget` 仍未并：**以 front-facts 为基 rebase 后重新合成**，不是解冲突。`㉓` 仍跳过。
2. 48 条（图比对族 488/43 + `*.program_still_runs.fvm` 的 `requires a value return node` 族）**是一个根因**，
   不要按两族拆给两位 —— 拆开会让同一个根因变成两条各修一半的账。
3. 1 条新红 `declaration.every_declaration_lists`：未知 pass 名的诊断丢掉了「有哪些可用的」那半句。
   **补回名单、用例不动。** 它转绿 + `C-1124-281` 有结论，才轮到整层读数。
4. SIGSEGV 表**保留六列**（B / 14 / 15 / 17 / 22 / 17-fix），不缩成一行：
   `host_resident_parallel` FAIL→139→139→139→139→PASS、`native_parallel.scheduler` FAIL→PASS→139→PASS→139→PASS、
   `native_parallel.linear` FAIL→139→PASS→139→139→139。三次 PASS↔SIGSEGV 跳动 = 布局相关的未初始化/悬垂，不挂第 17 步。
5. **合并队列的下一条：`lane/std-nop` 要叠 4 笔**（量过的，不是推的：`adbf4c62a7` 里有 `44dc6c721e`，
   没有 `8482e2ec25` / `1af97ebe7d` / `eb1f45d433` / `41e2c25743`）：
   `8482e2ec25` 声明检查器通过常量读遍名 → `1af97ebe7d` 遍边界的表检查 → `eb1f45d433` 判据补成 `given ∪ made`
   → `41e2c25743` **`made` 身份随图走**（`Program::bindOwn` 记、`bindTaken`/`adoptMissing` 沿链传、
   session 的 `adoptProgram` 只并入 `work_` 确实持有且源自对方 made 的 id）。
   `feat/opt` fast 在 `41e2c25743` 上：`total 1366, pass 1276, fail 90`；相对 `eb1f45d433` 的 145 红
   **`after ⊆ before`、`before − after = 55`、新增 0**（名字集判定，不是减法）。
   **诊断层 55 → 0，plan 层 145 → 90**；`algebra` 是 4 → 2（余下 `tensor.rules_simplify_execution.fvm/.jit` 与本机制无关）。
   反证：真 adoption（定义图以 FUNC 调用进入交回程序）**仍被拒并点名** `tensor_definitions::softmax`。
   `smoke.core/gir.rgir_snapshot` 是**陈旧 golden**（旧/今二进制 output.txt 哈希相同），不算新红。

**第 1 层是唯一一份「零新红」的读数，它是后面所有比较的基线。** 与它比要用 `plan_id + 用例名`，
不要比 `fail` 总数：`test-refactor-2` 把约 390 例移出快层（9919 → 9529），**移层的 `removed` 不记 `fixed`**。

## 1. 第 1 层：已验，可按原序重放

```
① retention-transcript      c3f32a4244
② parity-third-column       a65d859afd
③ remote-failure-log        9904a90094
④ plan-target-truth         45a3e1875e
⑤ runner-unknown-option     bc3b7a9637
⑥ red-table-context         0e23e69e43
⑦ merge-readings-cache      11566b36e0
⑧ merge-tooling             e1257e13c2
⑨ merge-tooling-2           e579cec744
⑫ test-refactor-2           ba7ef0b4f5 → 修复 ce87d3f645（必须带上，否则三条 xfail 变红）
⑬ misc                      6ae7563435
```

- `⑫` 与它的修复是**一对**：只合 `ba7ef0b4f5` 会得到 3 条新红（`ort_loop_values_dynamic`、
  `stated_mean_axis_gradient.nvm`、`stated_mean_axis_element_gradient.nvm`），因为
  `known_fail` 的 `prints` 条件读了 runner 自己的判词（`output does not contain '…'` 引用了要找的那行）。
  ⟵ 实测
- `⑬` 里 `scripts/hooks/pre-push` 取集成侧：`D-1124-78` 保留，`lane/misc` 的 `docs_only` 单亲豁免**不采纳**。
- `⑬` 里 `merge-lane.ps1` 的第二块**只留一份**（`Resolve-SeatPath`）：车道的载入期 worktree 块硬写
  `camel-gate.local.json`、无视 `-LocalConfig`，两份都留时 `merge-lane-checkout.test.ps1` 从 50/50 掉到 5 失败。⟵ 实测

## 2. 第 2 层：按这个顺序，但 `⑰` 要挪到最后

```
⑭ front-facts               3124a4efe2   → 合并后 470b424a80
⑮ graph-gc-sweep            b399e7bf78   → fbea2d7df4（零冲突，它下自 ⑭，顺序不能换）
⑱ 3a-transforms-autodiff    1746f3dbd8   → 23e3e29a0e
⑲ route5-one-autodiff       fa3f699772   → ea85a2ff0f
⑳ route5-nn-laws            ef30244e30   → 39bb92988a
⑰ std-nop                   ef6e6e8eda   ⟵ **移到最后**（见 §3）
㉒ oper-target-honest        62d26d3af6   → 48d221306e（纯重构，嫌疑最低）
```

- `⑭` 的 stdlib 冲突取车道侧：它同时带来编译器侧的 `72db33d786` 与 stdlib 的 `for i in 0 .. n`，
  依赖在同一个 merge 里到达。
- `⑱` 的 `internal/questions/README.md`、`⑲` 的 `docs/reference/camel-ai-*.md` 是**生成物**：
  取一侧后交给生成器重写（`node scripts/check-doc-links.mjs --questions-index --write`、
  `node scripts/camel-for-ai.mjs`），不手合。
- `⑳` 的 `rulesets/jvp.cml` / `transpose.cml` 是**相邻 import 行**：取并集，两侧定律一条不丢。

## 3. `std-nop`（原 ⑰）为什么移到最后

它在自己的基上就红，不是合并造成的：

```
8 个 test/cases 脚本里有 7 个今天红着，原因是 dump 之后 fallback 把程序跑了，
程序的 exit code 与输出混进脚本读数（补 std::nop 后 linear.cml 给纯 JSON，exit 0）
约 54 处 subprocess.run/invoke，一行修不完 ⇒ 需要一次按脚本的扫
```

**已经修好的部分（都不改语义，可以合）：**

- 一处判据：`NopPass::kName` + `NopPass::executesTheProgram() → false`；driver 的参数检查与 observer
  都读它，早检查 `passListEndsWithoutExecuting` 读同一个名字常量（它在任何 pass 构造之前跑）。
- **`std::nop` 不再被要求入口参数**：`main(x)` + 末位 `std::nop` 不报「参数没有值」，
  `+std::nvm` 仍报（正反各一条自测）。onnx 的 13 条同形红因此消失。
- 扫描器只认双引号 ⇒ 单引号/裸词/逗号连写/`test/cases` 都读得到；`--audit` 用**独立**的引号正则做集合差，
  非空 exit 3。落地 42 条 plan pipeline + 2 条 onnx 脚本常量。

**还没解决、不能靠补名单修的：**

- `passListTranslatesProgram → passListEndsWithoutExecuting` 之后，Camel 写的 pass 跑完，
  程序里多出该模块的图（`cse.by_camel` 节点 43→488，`srcfile` 指向 `stdlib/opt.cml`）。
  「模块装载晚了」这个假设**被实验否掉了**（在 build 前显式装载，888/43 不变）。
  下一个假设指向 `installRuntimeProgramIfCurrent` 装进来的 produced 程序带着工具程序的图 —— 未验证。
  **核于 `ddb4fb24db`（2026-11-29，只读）**：两个名字都还在（`installRuntimeProgramIfCurrent` 在
  `src/kernel/core/context/context.cpp:1155`，调用点在 `src/kernel/execute/camel_pass.cpp:334` 与
  `src/kernel/runtime/draft_session.cpp:2181`；`passListEndsWithoutExecuting` 在
  `src/kernel/execute/pass.cpp:2466`），而**这个假设今天仍未验证**——本卡没有跑它。要判它：在 88 主机上
  跑一次 `passListTranslatesProgram → passListEndsWithoutExecuting`，读 `cse.by_camel` 的节点数与
  `srcfile` 指向（`43` / `stdlib/opt.cml` 是上一轮的那组读数，别当成今天）。
- `json.loads` 的 `Extra data` **不是**「这条用例靠程序被执行才成立」的证据，恰恰是「程序在 dump 之后被跑了」
  的症状。⟵ 实测：一处 16 条的理由按这个写错了定性，已改为「实测红、需按脚本扫」。

## 4. 不能合：需要 rebase 后重新合成，不是解冲突

```
16 op-overload-merge     cfbc2220c3
21 gir-opertarget        d25c7fcda2
```

两条车道的编译器改动（6 个文件、`name_layers.h` 重构）与 `⑭ front-facts` 的五个提交
（`72db33d786`、`8e32566f18`、`d80fcd54d2`、`7b51098916`、`80c9c10a9d`）在回答同一批问题，
**且都不含 front-facts 的任何提交** ⇒ 取哪一侧都是替另一侧决定「哪个重载被选中」。

`op-overload-merge` 还改了用户可见诊断：`comprehension.err_not_an_array` 的期望被换成
`SemanticDiag::GenericFunctionAsValue`，HEAD 的 `ComprehensionSourceRefused` + `"has type 'int'"` 被替换。
它自己那条用例是绿的（**不是带红交回**），但仍要一次语义裁决。

## 5. 跳过（保持跳过）

```
⑩ revert-batch-merge   f6c2240088   取消 D-1124-58 ③（改用 merge-batch.ps1），待裁定
⑪ plan-set             cbd5274b30   （按令）
㉓ view-graph-identity  26a06f7a6b   17 条新红 = 已挂起的 C-1124-136
```

## 6. 闸门与推送（不要混在一起）

- **合并后必须重跑第 1 层**（`-Jobs 8 -NoGpuWatch -Plan all -Tier fast`），比 `plan_id + 用例名`。
- **一次过闸的产物不止是读数，还有「这次过闸发生过」那条记录**（`C-1124-270`）。
  根因不是「ssh 慢」：`exit $code` 结束的是远端 shell，**不是所有进程继承的 fd 1**；对端只要还有一个进程握着它，
  ssh 的读循环就等不到 EOF，永远不返回（实测 `sleep 45 &` 挂 >12 s，`>/dev/null 2>&1 &` 0.7 s 返回）。
  修法：run.sh 最后一行打印 `__CAMEL_REMOTE_EXIT__=$code`，本地 `Start-Process` + 轮询 + 有界截止并 kill。
  ⟵ 实测
- **退出码 7 = 读数完整、退出码未取到：既不是通过，也不是失败。** 记录里 `exit` 字段 `"0"` 或 `"unknown"`，
  **缺省视为 `"0"`**（老记录不迁移）；`merge-record` 的 verify 对非 `"0"` 一律拒，修复方式是「再测同一个 merge commit」。
  ⟵ 实测
- `exit=1` **分不出**「跑死了」与「跑完了且有用例失败」；分得出的是有没有 `[SUMMARY]` 那一行。⟵ 实测
- SIGSEGV 单独一张表：`host_resident_parallel` 从 `⑭` 起稳定 rc=139，`native_parallel.scheduler`/`.linear`
  在测点之间 PASS↔SIGSEGV 来回跳 ⇒ **布局相关的未初始化/悬垂**，不挂在任何一步名下。⟵ 实测
- **陷阱：**`2fa4e56c1e`（存在于 `develop`、`merge2`、`merge1b`）把 plan 写成 `exec "$CAMEL_RUN" plan …`，
  替换掉 run.sh 的 shell ⇒ 尾部（`RUN_EXIT`、after-plan tree probe、goldens、checkers、`rm -rf`）全部不可达，
  上面那个 marker 也不可达。在那几份拷贝上闸门退化为「等截止时间后报 `exit=unknown`」，不再永挂。
  主机上成堆的 `/tmp/camel-remote-*` 就是它的签名。

## 7. 队列规则（2026-11-29 夜，决策者定）

- **（已退役：`--from-batch` 已删，见 `owner-rules.md` 的 `merge-compile-only`；下面是当时的实测记录）`--from-batch` 的读数只在“读数范围覆盖这次合并”时可用**：批头的读数范围一旦包含**构构建或计划读到的路径**（`scripts/hooks/pre-push`、`test/tools/*`、计划文件等），复用就被工具自己拒（原文：`the tip moves back to …; a later change reaches the build or the plans (…)`，随后 `origin/develop (…) is not an ancestor of …`，exit 2）。**这个拒绝保留为默认**（`D-1129-053`）——它是安全网。遇到它就走 **`promote.mjs start --tip origin/integration --publish`**，在尖上真读一层，读完自写记录并发布。⟵ 实测
- **每批落完即判“够不够条件晋”，不等下一批厚车**（`D-1129-051`）。22:11 那批早够条件、被我排到厚车之后，是排程错。
- **两个合并位都要在跑**：每次收到合并位的回执或任一车道交回，当轮先看两个合位是否在跑，空着就起批；不要靠 `merge-stalled`（它等 12 小时才响，太晚）。⟵ `D-1129-046`
- **交回前车道自己跑 `check-process-traces`**：注释不写日期、不写提交哈希、不写问题页锚点。2026-11-29 夜合并位替 5 条枝擦了 10 处、花了 10 分钟。⟵ 实测
- **逐枝痕迹扫描要用自身提交口径** `<merge-base>..<tip>`：两点 `origin/integration..<tip>` 会把 integration **自己删掉的行**算成“新增”（那一夜 18 条枝各报 4 处假阳性）。两点数字只作参考。⟵ 实测
- **`--check` 类生成物检查放在“最后一次改动之后”**：改一行注释也会让 `coverage-table` 变，先查后改等于验旧树。⟵ 实测
- **`coverage-table --check` 因为“加了文件”而红，按“已知判据问题”记、不挡合并**（`D-1129-055`）：它的 `inputs.files` 是 `git ls-files` **路径清单**的哈希（与内容无关），所以任何新增文件（包括 `internal/reports/` 报告页）都会让它红。修法归测试减负枝：输入清单只取可能选中计划的文件、排除 `internal/**`。在那一枝合进来之前，这种红**不挡合并**，但**重生成仍必须放在本批最终尖上做最后一步**。⟵ 实测
- **慢层归属**（`D-1129-055`，负责人定）：`--gc-stress` / `--gc-check` 复跑的那 155 例**不进快层、挪慢层**；一般只跑 `fvm`，其余后端作为针对性测试。这两条在决策者的测试清理与减负两枝里落，车道不需要在快层里给它们留位置。
- **`--changed` 比的是“工作树 vs `CAMEL_TEST_BASE`”，不是“车道 vs 它的 merge-base”**：同一条命令在两棵树里跑出两个答案——在 `integration` 尖上是 37 个文件 / 13 个计划，在同一条车道的尖上是 251 个文件 / 207 个计划，**差异只来自你站在哪棵树里**。报“这次改动选中几个计划”必须同时报三样：**在哪棵树、`CAMEL_TEST_BASE` 是什么、几个文件**。⟵ 实测（`dm/test-audit`：`--changed --list` 在两棵树上是 13 与 207）
- **数“整层”用例数要直接调运行器，不能用 `scripts/test.js --list-cases`**：`node scripts/test.js --tier fast --list-cases` 先跑**变更选择**（首行 `selection: base=… files=261 plans=213 … widened=false tier=fast`），给的是“被改动选中的 213 个计划”的用例，某条枝上只有 **6,792** 例；整层要用 `node test/tools/run-tests.mjs --tier fast --list-cases test/plans`（同一尖 **7,342** 行、`--tier slow` **3,459** 行）。两者差约 550 例，**报“落地尖实测”时一律用后者，并写明“行数 − 表头行数”**。⟵ 实测
- **（已退役，同上记录保留）`--from-batch` 只认 `camel-read/<尖>`**（落在 `<git common dir>/camel-read/<sha>` 与同目录 `…<sha>.summary.json`）：合并位那批读的是**它自己的尖**，合并提交或文档提交本身没有读数，所以“刚推进 integration 的 N 笔”在有人读之前 `--from-batch` 只能往回走，并在 `develop` 已是其祖先时以 `publish would not be a fast-forward` 拒绝（exit 2）。查法：`ls <git common dir>/camel-read | tail`，看 `origin/integration` 的 sha 在不在；不在就 `promote.mjs start --tip origin/integration --publish --jobs 8`。⟵ 实测（`c2d999a498`）
- **`--lane <branch>@<pin>` 有两个坑**：① `pin` 必须**全 40 位**，短 sha 解析不出来；② **本地没有同名分支时**报 `<pin> is not on the branch`——**像数据错，其实是解析错**。规矩：先 `git branch -f <name> origin/<name>` 再 `--lane`。工具侧建议把两种失败拆成 `could not resolve <pin>` 与 `no local branch <name>`。⟵ 实测（三次尝试，前两次都踩这个）
- **整层层的“止损”不看输出停没停**（`D-1129-058`）：带 `skip_unless` 的用例要先跑探针、回来才进并发队列，其余几千例开跑时就排好（先进先出）⇒ 它排到队尾，而运行器按顺序打印 ⇒ **看着停在 1141/1169 例，其实后面的都在跑**。判据是：**运行目录里结果文件是否还在增加**（相隔 60 s 两次 `ls`，比文件数与最新 mtime）+ **子进程是否在换**；两者都不动才判停并取消。⟵ 实测（`pass=1141` 停约四分钟后自愈并跑完 10030 例、`wall 426 s`）- **判据本身不稳定时不许上 `git bisect`**：先用同一提交连跑三次证明判据可重复，再用二分；内层命令还要先单独跑通一次（反斜杠转义写坏会让每次都被判 bad）。2026-11-30 夜合并位在 `runtime.block_body.the_body_is_a_program_of_its_own` 上踩到：该用例同一提交跨运行会换 URI 对子（`cf1f84d7…/47b7e012…` vs `a0bc0a8b…/70054ff4…`），二分给出假阳性 `0aff8048d4`。⟵ 实测
- **revert 一个“稳定剂”会立刻暴露被它掩盖的缺陷**：同一夜同一用例——`66fb3a1a71`（W1+W2 载荷）在时 2/2 绿，把它 revert 掉后 FAIL 且每次 URI 对子都不同 ⇒ **真缺陷是“块体规范形式依赖遍历序”，W1+W2 只是让它稳定**。因此**不许为了二分去 revert 它**；这类“靠别人让它稳定”的既有缺陷按“已掩盖的既有缺陷”记，挂 canonical/块身份线。⟵ 实测
- **`git cherry` 干净 ≠ 内容没进 develop**：2026-11-30 夜判三条落后枝时，`git cherry` 对三条都是 0 笔“已在上游”，但其中两条的内容其实**已由别的枝以不同路径落地**（patch-id 对不上），只有按“它改的文件在 integration 的历史”才看得出来。判一条枝的死活要三样：`log origin/integration..<枝>`、`log <枝>..origin/integration`、**它改的文件在 integration 上的最近历史**。⟵ 实测
- **落后笔数是会过期的读数**：同一晚插件报 139/104/127，一个多小时后实测 **392/290/356**。判枝前先 `git fetch` 再量，且把量到的时刻写进表里。⟵ 实测
- **revert 一条枝 ≠ 只去掉那一条的行为**：2026-11-30 夜 1 号为清一条红整车 revert `741bf4b7f5`，`params.h` 的 `scheduling` 字段随之消失，而树上其它枝的 `registration.cpp` 已按新 API 调用 ⇒ **成片 281 红**（`compile.refwrite.*` / `defun.*` / `opt.jit_compile.*` / `modules.op_record.*`），不是单点编译错。处置顺序：**先看这条枝有没有被别的枝按新 API 依赖 → 有，就只下车致红的那一笔**（`0c835bf893` 那次就是对的）。同族必须整体取一方：`params.h`/`registration.h`/`registration.cpp`/`operator_table.h`/`operator_table.cpp`/`execute/pass.cpp`。⟵ 实测
- **合并工具会静默吞掉新文件**：同一车合 `jit-compile` 新尖时，`src/kernel/include/camel/runtime/graph_edit.h` 等 **8 个新文件**被“我们删过、他们没改”那条规则吃掉，没有报错（后用车 `49f2dbd869` 补回）。⇒ 合并位**合完要 `git diff --stat` 核一遍文件数**；根治在合并工具（已报决策者）。⟵ 实测
- **文档推送会让在跑的批读作废**：`merge-batch` 判定 integration 上的文档改动“动了阅读依赖的路径”，于是整批要从新尖重读（2026-11-30 夜我推 §7 两笔时整层车被作废一次）。纪律：**合并位在跑/在推时不推 docs**；要么等这批推完再推，要么预期重读一轮；谁推的谁记账。⟵ 实测
- **“慢”和“卡”要分开判**：2026-11-30 夜 1 号那车基上改了 `version_state.cpp`（fvm 一棵），宿主 `load 54.9`、`run-tests` 进程 2 个，构建+快层 20–30 分钟属正常量级。**“卡”的判据只有两条**：读层宽度掉到 1，或同一条线上十几分钟没有新的 `[PASS]`。构建阶段慢不构成 `-Cancel` 的理由。⟵ 实测
- **本地 job runner 崩掉时，宿主 run 会活下来**：同一夜本地报 `Windows Job runner exited with exit code 4294967295 before proving its managed range empty`，而宿主那台还在读层（pid 活在）⇒ 这个“结束”是假的。处置：`-Cancel -CancelCheckout` 清线（回执会写 `-Cancel: ending pid … ; the checkout is free`），再从新尖重起，并把这件事写进车说明。⟵ 实测
- **`--theirs`/rerere 旧解 ≠ 对的解**：一条**只改注释**的提交在换基后把 `src/stdlib/state/module.cpp` 整段写回旧内容（`fetch_add`/`set_if_null`/`compare_and_set` 三个 kernel 消失），症状是 35 条 `feat/opt` 红，报 `The declaration 'fetch_add' names the operator 'state:fetch_add', which no loaded module implements`。⇒ ① rerere 自动解出的结果要**逐文件核非注释行为 0**；② 只改注释的提交，合/换基后要 `git diff <基> -- <文件>` 看到 0 行；③ 修法是**把该文件恢复成基的内容再 `--amend`**，然后重放其后各笔（diffstat `+1291/−128` → `+1233/−74` 就是这么降下来的）。⟵ 实测
- **生成物不坐车道枝**：`test/selection/coverage-table.json` 是 `coverage-table.mjs` **写出来的表**，每枝按自己那棵树重生成 ⇒ 两枝带它必然逐行冲突，而 `merge-batch` 的闸是“任何文本冲突即跳过整枝”，**没有“生成物按后方重生成”的通道**：`dm/test-load` 与 `lane/onnx-positives` 两个车都卡死在这上面（`merged 0 / skipped 1 / pushed "nothing to push"`）。规矩：**生成物只在落地那一刻于集成尖上重生成**（`--check` 在集成尖上本来就可能是红的——2026-11-30 夜实测 `selection`/`files` 两个输入哈希都已变，`rc=1`）。工具侧“生成物名单”已报决策者。⟵ 实测
- **管道里的 `exit code` 可能是下游 cmdlet 的**：同一夜一条等待脚本把日志路径拼成含 `/` 的名字，`Tee-Object` 一开文件就断管，`exit=0` 是 Tee 的、不是 `merge-batch` 的，node 成了孤儿。判“起车成功/失败”只认两样：工具自己那行（`MERGE_BATCH_RESULT … "pushed":true`）与 `git rev-parse origin/integration`；`"nothing to push"`/`skipped`/脚本自己打的 `PUSHED` 都算**未验**。⟵ 实测
- **生成器必须在自己的树里跑**：`node scripts/coverage-table.mjs` 的 cwd 落在主检出时，会改负责人的 `coverage-table.json`（当晚真发生过，已 `checkout --` 复原）。跑生成物前先 `pwd`，并在提交前核主检出 `dirty=0`。⟵ 实测
- **`-NoBuild` 的读数没有归属**：沿用 `built from: <旧尖> (dirty: 1 file)` 的二进制跑出来的层读数，是“那一棵脏树”的读数，不是尖的。同一夜一次 `feat/compile` 报 5 红，其中 2 红属当时树上的试验改动、3 红是基线 ⇒ 这种读数只能当方向，**不能当判据**；要判据就干净重建。⟵ 实测
- **新增诊断必须有一条能走到它的路**：`SemanticDiag::EachAssignsOuterVar` 的条件是“EACH body 自己写回外层名”，而当日 EACH 唯一来源是推导式（body 是表达式，表达式里唯一的写入途径要经 `var` 形参调用）⇒ 必先被 `ClosureAssignsCapturedName` 报掉，**诊断不可达**。处置：把诊断+用例+条目一起从枝上撤掉（`rebase -i` drop）、记卡等语法落地，**不改断言迁就、不调诊断先后**（后者是语义改动）。判词：**诊断不是文字，是一条能走到的路；走不到就别先声明。** ⟵ 实测
- **`.ps1` 里的 here-string 中，注释里的反引号仍然是转义**：2026-11-30 夜 `dm/test-load-2` 给 `internal/tools/camel-remote.ps1` 的内嵌 bash 加注释，用了 markdown 式反引号（``` `ulimit -c 0` ```），那一段落在**可展开 here-string** 里 ⇒ `` `u `` 被 PowerShell 当成 Unicode 转义，**整文件 `ParserError`**（`3573`），`merge-batch` 报 `the build fails with it (found by building prefixes of the batch)`、`build (1 merge(s)) exit 1 in 0.6 s`，而自检 `build (the integration tip itself)` **通过** ⇒ 缺陷是这枝带进来的。修法只有一种：注释里改单引号或去掉。**判“是这枝还是基线”的现成办法就是闸自己那次自检**——它替我们分清了。⟵ 实测
- **层归属看计划自己声明的 `tier`，不看目录名**：我曾据 `test/plans/probe/editview.plan.toml` 的路径断言“`editview.sec2_log` 属探针层、不该出现在快层读数里”，合位用**运行日志**纠正了我——它是 `[FAIL] editview.sec2_log 313.09 ms`，`test/plans/probe/*` 在 `test/plans` 树下按 fast 层跑。**判断某条用例属哪层，只有两个来源：计划里的 `tier` 字段与运行日志里那一行**；目录名不是证据。⟵ 实测
- **“有提交”不等于“落地”**：2026-11-30 夜 1 号的树上有 `6a231097db Merge seat/batch102 into integration`、`status` 空，但这一笔**不是 `origin/integration` 的祖先**、`origin/develop` 也还是旧尖 ⇒ 读“落地”只认远端 sha 前进（`git rev-parse origin/integration`）与工具自己那行 `"pushed":true`；本地有提交、脚本打了 `PUSHED`、`nothing to push` 都不算。⟵ 实测
- **一个入口答两个问题，等于没有答案**：`draft.cpp` 里“这个节点是不是一个位置”今天有三份回答（`hasWaiters` 一份 + `eraseOrphanedChainGates` 两处 inline `syncUsersOf(id).empty()`），而 fact 层 `arrangeable.h` 一份也没有。合并时**只合并“同一个问题”**：`normalizeChainPlaces` 里留下的那处 `syncUsersOf(id).empty()` 问的是“在不在同步链上”，**不是**“有没有人等它”，不许为了把 grep 数做成 0 而合并——那是把两个问题塞进一个入口。⟵ 实测
- **语义变宽要写进页**：把三处 `syncUsersOf` 换成含 `ctrlUsersOf` 的 fact，判据从“同步等待者”变成“控制或同步等待者”——**改前删得掉、改后删不掉的节点是真实存在的**。凡“单点化”伴随着判据集合变化，页里必须分开写“结构读数”和“行为差异”，并各留一行读数。⟵ 实测
- **量具自己也会自我指涉**：读数页写“本文最后修订于本笔 sha”永远对不上（amend 会改 sha）。可核的写法是**“读数所取的 sha + 其后只有文档改动”**，并把每个引用到的 sha 是否在历史里逐个核过。⟵ 实测
- **期望是量具的一部分**：同一夜 `cut_two_state_if_tail` 报“状态没往下带（expect 3 got 1）”是假的——`rr` 初值就是 `n`，第一轮条件即真，`got 1` 是正确答案。**量具错了，读数会把正确行为报成缺陷**；报红前先自己算一遍最小输入。⟵ 实测
- **“机制闭合”不是“原因闭合”**：`opt::cse` 丢 `pure` 一晚被闭合过两次机制（“替换层冻结”“命中复用未定稿实例”），都被下一处读数否掉：`sameTypeWith` 把同一个比较器一路传进递归、`typeEquals` 用精确 `sameResources` ⇒ `Generic` 与 `pure` 的绑定**不相等**、不会命中旧实例。**先证那条路径真的被走到，再改那条路径。** ⟵ 实测
- **整层读的可用性由一个数决定：宽度，不是时间**：2026-11-30 夜 1 号的批读层拿到 `HOST_TOKENS mine=2 inuse=21 size=24` ⇒ 14 分钟 64 例（`[PASS]` 在增、`[FAIL]`=0、mtime 在动 ⇒ **不是卡死**），按此推完 10,034 例要 **≈3 小时**；同层 8 宽只要 **7–10 分钟**。判据因此要加一条：**宽度 <4 的整层读数不算读数**，发现宽度只有 2 就 `-Cancel` 重起，别“让它慢慢跑”。⟵ 实测
- **一条注释里的行号引用能让一整轮 5,062 例的读数作废**：`check-doc-links --citations` 排在批次末尾，`test/plans/feat/modules/rename_identity.plan.toml:23` 写了 `…gir.cpp:257`（该写符号）⇒ 检查红 ⇒ 车 `exit 2`“没跑到读数” ⇒ 已读完的 `total 5062 / pass 5034 / fail 4` 作废。**检查放在读数之后是个放大器**：先修检查、再读数；修法只有一行（删 `:257`），且这种“一行注释”的修按 r18 由协调者授权、座位枝上单独一笔随车合并。⟵ 实测
- **“二次方没了”与“判据成立”是两件事**：`D-1129-070` 的四档实测为 `mean after the first` = **60.6 / 69.2 / 113.6 / 144.3 µs**（n=500…4000），4× n 恶化 **+138%（2.38×）**。2.38× 而不是 64× ⇒ 二次方那层确实被 `5a29fd0e7b` 修掉了；但“4× n 内 ≤20% 持平”这条**不成立**，且四档单调上升、不是抖动。同一次读数里 `exec:plan` 一列 10.0/7.9/9.9/9.0 µs **是平的** ⇒ 涨在 `fvm:bytecode`、不在执行规划——**“涨在哪一列”比“涨了多少”更有用**。⟵ 实测
- **非净窗里的绝对值不能用，趋势可以用**：同一夜 `prl` 三档在 `load 51→52` 下量到 `T_S 2590 ms`，而基线页（CONTENDED）是 `1119.6 ms` —— 慢 2.3 倍，比值也一并失真。⇒ 非净窗读数只作方向，**判据要净窗复量**；页里必须把每个点的 `[load]` 照抄在数旁边。⟵ 实测
- **读数属于尖，不属于意图**：2026-11-30 夜 1 号的 `batch102`（基 `26f1136d5b`）**读完了、`0 新红`**（`total: 10034, pass: 9963, fail: 4, skip: 30, known 37`），但推送被拒——**不是钩子，是 non-fast-forward**：`integration` 在它读的 14 分钟里被 2 号从 `26f1136d5b` 推到 `7735afdf42`。⇒ 那份读数对 `6a231097db` 有效、对 `7735afdf42` 无效，**按规矩作废、不重试、不手推**；重起时把新尖上该带的两笔一起带上（`5a29fd0e7b` + 那笔一行注释修复），并证明 `git diff origin/integration --stat` **恰好是那两个文件**——**“恰好两文件”比“我合对了”硬**。⟵ 实测
- **宽度争夺只能由协调者仲裁**：同一时刻 `free=0 held=24` 被三条车道（`each-fannkuch` 9、`export-exit-code` 13、`export-model-one-road` 2）占满，合并批要 8 宽才起得来 ⇒ 车道看不见彼此、只会各自“再跑一点”，**只有一次仲裁（按 owner 名字逐个 `-Cancel`）能把它解开**。裁决依据只有一条：**合并批是总闸**。⟵ 实测
- **本地包装死了，远端 run 会活下来（今晚第二次）**：`export-exit-code`（13 个 token）与 `cap-probe` 的 `gc_soak`（3 个）在本地 `job_kill` + `-Cancel` 之后仍出现在面板 `running` 里 ⇒ 池子 `free=0` 却“不知道谁在占”。判据：**`-Cancel` 报 “no run in progress” 不等于远端已停**，要拿面板 `running[]` 的 `worktree/jobs/startedAt` 与宿主进程核；清理只按核出来的 PID 整棵结束，**不按名字通配**。收台前先确认 owner——**上一次收台能动手，是因为两条 run 同属一条车道**；owner 不明的 run 先问 owner，再清。⟵ 实测
- **`checkout -B tmp` 之后，提交会落到 `tmp` 上，不在你的文档枝上**：我在 `Camel-wt\docs` 里 `checkout -B tmp origin/integration` 之后又提交了五笔（backlog 三批 + 页合并），它们全落在 `tmp`，下一次 `checkout -B tmp` 把它们从分支上抹掉（只在 reflog 里）。**判据**：每批提交后 `git rev-parse --abbrev-ref HEAD` 必须是 `docs/notes6`；要推的时候再 `checkout -B tmp`，**推完立刻切回**。⟵ 实测（本次靠 `git branch -f docs/notes6 <reflog 里的尖>` 复原）
- **元层的一行级转义错误，合并位可以按 r18 代改，但必须留三样**：`Parser::ParseFile` 改前 1 错 / 改后 0 错、五道检查全绿、车说明里 `under r18 … no behaviour change … authorized by lead`。实例：`dm/merge-generated` 的 `camel-remote.ps1:3573` 把 `` `ulimit -c 0` `` 写在 `@"…"@` 可展开 here-string 里，pwsh 把 `` `u `` 当 Unicode 转义 ⇒ 整份脚本解析失败、`merge-batch` 判“build fails with it”。⟵ 实测
- **“编不过”与“测试红”要分开记**：前者是工具/脚本坏了（尺子），后者是被测物坏了（东西）；`merge-batch` 的判词 `the build fails with it (found by building prefixes of the batch)` 属于前者。⟵ 实测
- **补推 ≠ 过门禁：手工合成的合并推不进 `integration`**。`merge-batch` 的产物带 `camel-read/<sha>`，钩子放行；而“把本地 hand-merge 出来的合并提交直接 `git push`”会被 `pre-push` 拒——`81d727a927` 动了 `src/tools/camel-cli/CMakeLists.txt`（**构建读的路径**）却没有读数，钩子原文：`a lane's own reading does not stand for the merged tip. Run scripts/merge-batch.mjs, which runs the plans the batch touched on the built tip, compares their reds with the newest promotion and records camel-read/<sha> when none is new; then push.` ⟵ **实测（`batch106`）** 正路：把那一笔**当一条车道**交给 `merge-batch`（它是 `integration` 的后代 ⇒ 快进，不重做合成、不 rebase），让它构建、读、记 `camel-read`、再推。**伪造 `camel-read` = 伪造读数，不做。**
- **`merge-batch` 的“推成功”只有一个判据**：`MERGE_BATCH_RESULT."pushed"` 与 `origin/integration` 的新尖；`exit 0`、本地有合并提交、`ls-remote` 能读，三样都不算。⟵ 实测（今晚两次）
- **`--amend` 之后要立刻重报交回尖**：枝主 amend 了最后一笔（同一笔的新版本），但交回里报的是旧 sha ⇒ 核对者 `merge-base --is-ancestor` 得 rc=1、判“声明尖不在枝上”，白查一轮。**判据：任何 amend（哪怕只在本地、没 push）都改变“读数属于哪个尖”，交回前 `git log -1` 重读一遍。**⟵ 实测（`lane/arrangeable-one-answer`）
- **`camel-read` 门禁的确切形状**：`<git common dir>/camel-read/<sha>`（末尾一行 `new=0` + `.summary.json`）。`pre-push` 在“该 range 动了构建读取的路径”时，**从远端尖往后逐笔找这条记录**，找到即放行；`new=` 非 0 直接拒。⇒ **“没有读数”与“读数有红”是两种拒因，原文不同**（`no commit … has a reading` vs `the reading of … has reds`）。⟵ 读钩子（`scripts/hooks/pre-push:233-290`）

## 8. 凌晨三点的队列（2026-11-30 02:0x，`integration = 13a77a13a1`）

按顺序，先解锁链、再语义、再收尾。**`dm/` 枝自带覆盖表的，都排在 `dm/merge-generated` 之后**（否则必撞 `textual conflict in test/selection/coverage-table.json`）。已核每条的尖端在其中：

| 顺序 | 枝 | 尖 | 领先 | 为什么在这个位置 |
|---|---|---|---|---|
| 0 | `seat/batch106`（在飞） | `81d727a927` | 9 | **解锁链**：`dm/merge-generated` 让 `merge-batch` 按清单取 integration 一侧、批尾重生成 |
| 1 | `dm/each-syntax` | `92cf4a0893` | 7 | W4 前端（`each`/`find`/`race` 语法、多迭代空间）；`lane-ssa-residue` 的 C/D 用例的前提 |
| 2 | `dm/test-load-2` | `29788c94b5` | 6 | 运行名前缀契约的修复；它落地后 `test-load-2` 的读数才可信 |
| 3 | `dm/startup` | `214ba3c11d` | 4 | CC 启动开销那格的前提 |
| 4 | `dm/refactor-testpasses` | `b147d0a8c7` | 4 | 触及覆盖表；必须排在 0 之后 |
| 5 | `dm/merge-added-files-2` | `56eff93953` | 5 | 合并工具的第二道保险（缺文件即停） |
| 6 | `dm/gc-out-of-fast` | `6d40866235` | 1 | 压力测试出快层（7363→7091）；覆盖表走生成物通道 |
| 7 | `lane/canonical-walk-termination` | `642f09d683` | 4 | 页与 trace 扫描的收尾 |
| 8 | `refactor-guards` → `refactor-testpasses` → `c19fea9317` → `of-newest-first` → `scheduler-pass-diagnostic` → `merge-generated` 之外的其余 `dm/` | — | — | 按它们各自的交回顺序 |

**判定规则（三条，都是今晚付过学费的）**：① 成功只认 `MERGE_BATCH_RESULT."pushed"` 与 `origin/integration` 的新尖；② 车被 `skipped` 要看因（覆盖表 = 通道问题，不是代码问题）；③ 没有 `camel-read/<sha>` 的合并推不进 integration——读数只能由一次真的整层读生成。

## 10. 队列（`integration = 60a8942595`，pg91 记录已进来）

```
1  dm/test-load-2 @ ce79c8d7e9      serve 被覆盖时不拿令牌（读验证中）
2  seat/batch106 重合成              在 test-load-2 之后，从新尖重合成
3  lane/scheduler-pass-diagnostic @ 32cb4ab9db   19 笔；是 parked-rebase 的前置（ensureJitCodeFor/JitRefusal/invoke）
4  dm/each-syntax @ 92cf4a0893       W4 前端；ssa-residue 已本地合过（31540227e1）
5  lane/ast-hashes @ bd16aced5a      11 行 AST 记录（只增不删）
6  dm/startup @ 214ba3c11d
7  dm/refactor-testpasses @ b147d0a8c7
8  merge-added-files-2
9  gc-out-of-fast
10 dm/atomic-block
11 dm/access-atomic @ f9e374ae00     带两行 ast_hashes；冲突时以重录为准再补
```

**入队时两条硬规矩**：换底到当时的 `origin/integration`；`scheduler-pass-diagnostic` 与 `parked-rebase` 都动 `fastvm.*`，**先合前置、再让后者 `--onto`**，不许反过来。

**新读数**：`feat/opt` 整层在 `b6009eec4b` 上 **1511/1511/0**；pg90 表里 `plan ∈ feat/opt` 的 6 行基线红**现在全是绿的**（`opt.edges/order_edge_on_a_pure_node_is_refused`、`opt.generic/fold_cast.failing_fails_at_run_time`、`opt.inline/loop_wait_after_inline.{non_contiguous_loop,two_loops_interleaved}.refused`、`opt.writings/opt.writings.{greedy_fusion_reads_no_writing,two_effects_wall_clock}`）⇒ **“基线红”也会变绿，比对要按当次读的尖，不是按表**。

## 11. 队列（03:40 实况，尖以 `rev-parse` 为准，不以记忆为准）

`origin/integration = d54eb39f7a`。预判来自 `lane-witness` 的 `merge-tree` 实测（只读）。

| 序 | 枝 | 实际尖 | merge-tree | 冲突 | behind/ahead | 处置 |
|---|---|---|---|---|---|---|
| 1 | `dm/test-load-2` + 通道 | `ce79c8d7e9` | 1 | **只有 `test/selection/coverage-table.json`** | 66/7 | 与 `seat/batch106` 合成 `batch107`，覆盖表取 integration 侧由 `merge-batch` 重生成 |
| 2 | `lane/scheduler-pass-diagnostic` | `47a461cde5` | 0 | — | 5/17 | 干净合；**其 `2230d42a2e` 已 revert**，别再把那 8 红当归宿 |
| 3 | `dm/each-syntax` | `92cf4a0893` | 0 | — | 66/7 | 干净合 |
| 4 | `lane/ast-hashes` | `bd16aced5a` | 0 | — | 7/1 | 干净合（11 行只增） |
| 5 | `dm/startup` | `214ba3c11d` | 0 | — | **203**/4 | **先换底**再入队 |
| 6 | `dm/refactor-testpasses` | `b147d0a8c7` | 1 | 只有覆盖表 | 54/4 | 同 1 的处置 |
| 7 | `lane/d1130-main-reverse` | **`e1efd39192`** | 0 | — | **161**/6 | 先换底；`d8a46d9bdf` 的读数已过时 |
| 8 | `lane/ssa-residue` | `8e76dad555` | 0 | — | 7/29 | 干净合（含 SSA 结案页） |
| 9 | `dm/access-atomic` | **`6a69a1856a`** | 0 | — | 47/4 | 尖已前移，`f9e374ae00` 是旧读数尖 |
| — | `dm/atomic-block` | **枝不存在** | — | — | — | 从队列下掉 |

**两条硬规矩**：入队前按当时的 `origin/integration` 换底；`behind > 100` 的两条（`dm/startup` 203、`lane/d1130-main-reverse` 161）必须先换底——**跨尖数字不可比，`total` 会变**（`feat/linear` 例子：33 个 plan、795 条 `[[tests]]`，`-Tier fast` 目录形式只跑 447）。

**更正（03:55，`D-1130-037`）**：`dm/access-atomic` 已前进到 **`6a69a1856a`**（排队位置不变，仍在 `atomic-block` 之后）。它的反向对照补上了，写法值得抄：
原用例去锁后**五次都不红**（每行本来就是一次写，判据抓不到）；改成**400 路并行各把同一文件整体换成 40 万字节的单字母文本再读回，读到混合内容算撕裂** ⇒ **去锁后每次 200–285 次撕裂、带锁三次全绿**。
⇒ 判词：**先证旧判据抓不到，再补一条能抓的**——这是「改完之后要证明守卫会响」的正面样本；`atomic-block` 那条枝**在本地与 origin 都不存在**，所以 `access-atomic` 实际就接这一位。

**更正（04:10，`D-1130-039`，两处）**：
1. **`dm/startup` 不用换底**。落后 207 笔 ≠ 冲突：决策者用 `git merge-tree` 实测它在当前 integration 上**干净无冲突**；`merge-batch` 本来就是**合并**而不是变基 ⇒ **照原位置合**。上一节“behind > 100 必须先换底”对**决策者的枝**不再作为合并前提；**换底纪律只约束车道枝**（交回前/落后过百/暂停/恢复四处），不约束合批。**判据改为：以 `merge-tree` 的 exit 为准——exit 0 就按原位合，exit≠0 才看冲突文件。**
2. **`dm/atomic-block` 不是不存在**，是在决策者的子代理手上**未推**；`dm/access-atomic`（`6a69a1856a`）**继续排在它后面**，位置不动。等它推出来再合。

## 12. 宿主工作树清场账（05:20，`lane-witness` 全量清点，93 棵）

**判法**：`git worktree list --porcelain` 取全集；对每个 `refs/heads/<br>` 跑 `merge-base --is-ancestor`；再对每棵树取 `status --porcelain -uall` 行数。**只给清单，未 remove、未删枝、未 prune。**
- **可摘 12**（枝已合 + 干净）：`baseline-reds`、`dap-entry-value`、`diag-recipe`、`effect-facts-cut-2`、`fact-value`、`gate-wait`、`kinds-oper`、`mean-axis-tangent`、`op-names`、`region-roots`、`stale-rows`、`timeit-iter`；另 `promo2` 挂 `integration` 本身，**特例，未动**。
- **不可摘**：带未提交 7 棵（`export-exit-code` 28、`ssa-residue2` 11、`dap-fusion` 6、`stdlib-reds` 4、`inline-use-gate` 2、`witness` 2、`coord` 1）+ 枝未合且干净 24 棵（等交回后摘）。
- **可疑 49**：`Camel-wt` 下 detached 17 棵（15 棵无枝名、须创建者说钉在哪个 sha；`merge-seat-1`/`merge-seat-2` **永远不可摘**）；`D:/Temp/**` 32 棵（含 `camel-gate-state/promotion/*`，**属晋级系统，问主人**）。
- 判词：**清场不是删东西，是先把“能删”变成一张能指名的表**；带未提交的树摘之前必须车道先交回。

**05:35 一件要记的**：`batch108` 在座 1 上停了 ~25 分钟没有读数。我按铁律 21 **先看树**：`HEAD = 0c803c268a`、`status` 空、**没有 `seat/batch108` 本地枝**、宿主上没有该树起的 `merge-batch`/`camel-remote` 进程，最后一次 run 是 23:32 ⇒ **不是“慢”，是“没在动”**。⇒ 改派座 2（它本来就要跑 pg92，且已主动给出“必须等 108”的证据与合成路线）。
· 判词：**“派工的次数不是进度”；一条活停住时，先读它的树与宿主上的进程，再决定加活还是换人。**
· 另：座 2 举证“现在跑 pg92 必白跑”的三行原文（`promote.mjs` 里 `pushed_develop_sha` 仍是老字段、`GIT_SSH_COMMAND` 仍硬编码、`red-table.mjs` 无 `withFileTypes`）也记一笔：**等得对，但要等对东西——等的是“108 落地”，不是“座 1 动”。**

**02:46 一条自纠：我这几轮的报点时钟标错过。** 我在盘面里写过 `04:xx`/`05:xx`/`06:xx`，本机 `Get-Date` 原文是 **`11-30 02:46`**——真实的夜里才两点多。原因是我按“轮次感觉”往后估，没有每次读钟。处置：**报点一律贴 `Get-Date -Format 'MM-dd HH:mm'` 原文**，不再写估出来的时刻。这与 backlog 里那条“时间列有未来时刻”是同一类错误：**估出来的时间会污染所有按时间做的判断**（包括“在做超 2 小时”的告警）。

**02:55 两处“已知将来冲突”，先记账，免得落地时当成意外：**
1. **`src/kernel/include/camel/runtime/frame_layout.h`**（`batch109` 内实测）：`lane/version-state-dies-with-version` 与 `lane/frame-plan-keepalive` 都要在 `FrameLayout` 尾部加“owner + 借用”一对成员，**取任一边就丢掉另一边**（`--theirs` 试过：`engineState`/`engineStateOwner` 整块消失）。**处置**：协调者给序——两个 owner 在前（`execPlanOwner`、`engineStateOwner`），两个借用在后（`execPlan`、`engineState`）；依据是**两条 RULE 同构**（借用指针必须在它的 owner 之前失效，成员逆序析构），**不是二选一**。合并位照序手解，并在交回里单列这句。
2. **`internal/reports/2026-11-30-tonight-readings-index.md`**：`lane/load-class-classifier`（6 笔，全集 + 第四/五节）与 `lane/canonical-walk-termination`（前 72 行原样）**各有一份** ⇒ 两条都落地时是 **add/add 冲突**，**以 `load-class-classifier` 的全集为准**（内容前 72 行一致、后者是前缀）。
· 判词：**“先记账、后落地”**——已知冲突写进页，落地时就是“照页执行”，不是“临场判断”。
