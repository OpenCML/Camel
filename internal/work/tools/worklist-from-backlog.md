# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入工具、读数与宿主。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-150

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`tools`
- 现状态：`待做`

**来源**

**同一个用例名在两份计划里各有一条，参数不同（`projected_closures`）**

**内容与判据**

`test/plans/feat/modules/tiles.plan.toml` 与 `test/plans/gpu/tiles.plan.toml` **各有一条 `projected_closures`**，一条 `--devices cpu`、一条 `--devices gpu`（`tiles` 车交回时指出，两条在本轮同因红、都归 `C-1204-97`）。**问题**：红表与归因按“用例名 + 改动文件”配对时，同名两条无法区分；`own-reading`/`[SUMMARY]` 里也只给名字。**改法两选一（归元层/计划面）**：① 改名（如 `projected_closures.cpu` / `.gpu`），或 ② 让计划校验**拒绝同名条目**（`check-plan-fields` 或 `plan-inventory` 加一条判据），以后按目录自动取样也不会撞。**判据**：`node scripts/plan-inventory.mjs` 或新检查在尖上零重名；改名那几条读数逐名对得上。

**原备注**

协调者

## C-1204-152

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`tools`
- 现状态：`待做`

**来源**

**`camel-remote -FetchFile … -FromThisRun` 在没有 `-Plan` 时会先起一次整层快层**

**内容与判据**

`lane-stdlib-reds` 交回时误触：以为 `-FetchFile … -FromThisRun` 只取上一次 run 的文件，结果**无 `-Plan` 时按默认选法起了一次整层快层**（`plan jobs=16`、`RUN_EXIT=0`、`total 384 s`、`checks: 1 run, 1 failed (check-doc-links)`）。**后果**：本该先批的整层被误起、占机 6 分钟，且读者会把那次的 `[SUMMARY]` 当成“本次读数”。**修法**：`-FetchFile` 在**不传 `-Plan`/`-Selection`** 时**先拒绝**（“只取文件请给出它属于哪次 run，或加 `-OnlyFetch`”），或把它做成**纯取文件、永不起 run**；另在说明里写清它与“起一次读数”的边界。**判据**：① 无 `-Plan` 的 `-FetchFile -FromThisRun` 直接报错、不落 run（贴 rc 与原文）；② 有 `-Plan` 的仍在跑完后可取；③ 既有调用方一处不改。

**原备注**

协调者

## C-1204-155

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`tools`
- 现状态：`待做`

**来源**

**“租约过期 ≠ 没人在用”：车道按过期租约接管座位后，座位所属的 promotion/批任务仍把该路径当自己的树用，把车道 HEAD 摘成 detached（提交落在无枝 HEAD 上）**

**内容与判据**

**取证更正（`lane-parked-rebase` 只读扫描 54 棵工作树）**：**`-Reuse` 本身无问题**——它走 `Switch-Slot $slotPath @('-C',$Branch,$reuseSha)`（`git switch -C`，建枝并切过去，失败 `Write-Stop`；`new-worktree.ps1:243-253/525-547`）。那棵树自己的 reflog：`23:24:25` 挂枝成功 → **`23:32:53` 被另一进程 `--detach` 到 `450ff1e90c`** → `23:37:49` 提交落在 detached HEAD（`[detached HEAD 4f8d095c8f]`）→ `23:38:07` `switch -C` 挂回。**时间对上**：137 重起 job `153256` 起于 `23:32:56`、`--tip 450ff1e90c`、当时 `origin/integration` 正是 `450ff1e90c` ⇒ 摘树的是**该座位所属的 promotion/批任务**（把 `Camel-wt/merge-seat-2` 当 `--seat`/`-Path`）。**后果**：车道以为“已提交”，合并位按枝名取**取不到**，`git branch -d` 清理时也看不到这些提交。**池内现状**：`Camel-wt` 21 棵只有 `publish` detached（保留树，设计如此），20 棵车道树全在枝上；`D:\Temp\camel-gate-state\promotion\*` 17 棵为测量树、detached 属设计；`G:\Camel-validation\tiles-postfreeze-lane` detached 且 8 笔只在树上（12-04），但同题提交在 `codex/tiles-postfreeze-owner` 上补丁等价（`git cherry` 多回 `-`）⇒ 验证副本、非独有工作，未动。**要三条**：① 池的 free 判据加一条——detached **且** `rev-list --count HEAD --not --branches --remotes == 0` 才算 free，否则标 `lost-work`；② **测量树与座位树分开**：promotion/批只用专用测量树，绝不把 `Camel-wt` 内的车道座位树当自己的树；③ 车道交回与合并位取活前 `git -C <树> rev-parse --abbrev-ref HEAD` **必须等于枝名**（等于 `HEAD` 即事故），并把“`git commit` 回显出现 `[detached HEAD <sha>]` = 必须停下核对”写进 `camel-lane`；**取车一律认枝名，不认树的 HEAD**（枝 ref 稳、树的 HEAD 不稳）。

**原备注**

协调者

## C-1204-187

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`—`
- 现状态：`待做`

**来源**

`seat-merge-2` 实测（12-06 04:20）

**内容与判据**

**点名读数的整趟退出码被后置阶段决定**：一次 `-Entry` 点名几条的读数，用例本身全 `[PASS]`，但随后自动跑的 `check-doc-links`（exit 1）与 `gpu-plans`（exit 1、11~19 条 gpu 红，如 `softmax_operators`/`gelu_operators`/`explicit_device_synchronization`）把**整趟** `rc` 拉到 2。其中 `explicit_device_synchronization` 的原文是 `CUDA device 0 was named by --devices but is not available` ⇒ **宿主无 GPU 的环境红，不是代码红**。⇒ 点名读数应当让“点名的那几条”决定成败，后置检查各自单独记；至少要在输出里**分开写**“点名条目全 PASS”与“整趟 rc=2 的原因”。**不许**用 `--no-verify` 或整链跳过绕过（`D-1205-092`）。判据：① 一次点名读数里给出“条目级 PASS 数”与“整趟 rc”两行；② 后置检查的红各自带原因（环境/代码）；③ 宿主无 GPU 时 `gpu-plans` 的红被标成环境红而不是拉整趟失败。

**原备注**

（无）

## C-1204-195

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`—`
- 现状态：`待做`

**来源**

晋级位（12-06 05:30）

**内容与判据**

**后置阶段顶掉层的读数目录与回传文件**：`-Clean`/后置 run 换掉 `test/results` 下的 run 目录，回传按“最后一个 run”取 ⇒ 本趟 `summary.json` 取不到，报 `[error] the layer left no readable summary.json … test/results/fetched/`；层那批 `[FAIL]` 行也从 `.remote-runs/*.out` 消失（`grep -al "FAIL. compile.diag_json/…" .remote-runs/*.out` 无命中）。⇒ 回传要按 run id 取、后置阶段另开目录。判据：一次带后置检查的 run 之后，该 run 的 `summary.json` 与 `.out` 仍可按 id 取回。

**原备注**

（无）

## C-1204-227

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`tools`
- 现状态：`待做`

**来源**

**JSON 形态下 stderr 必须是一份可解析报告：把绕过诊断系统的直接打印收进诊断（渲染侧，`D-1206-49`）**

**内容与判据**

现象：`--diag-format json` 时 `Pass <nosuchmodule::export> not found, available passes are: …` 是**直接写 stderr 的纯文本**，与 JSON 数组混排 ⇒ `JSON.parse(stderr)` 抛 `SyntaxError: Unexpected token 'P'`；`lane-ssa-residue` 三次返工都因此只能回到 `lastIndexOf('[\n{')` 切片。决策者裁定："json 形态 = stderr 是一份可解析的报告"是 `D-1206-8` ④ 那件的**完成条件**，现在不成立就是那件没做完。**要**：① 这类文字改成**登记过的诊断**（有 name/severity/stage/位置），"可选遍清单"放进**诊断的附注**；② JSON 形态下 stderr **只有那一个数组**（文本形态仍可读）；③ **grep 一遍 `camel-cli` 与驱动**里其余直接写 stderr/stdout 的诊断性文字（`std::cerr`/`fprintf(stderr`/`std::cout` 打印错误或警告的地方），一并收进诊断系统；④ 判据：`diag_json` 计划**加一条**"对每条会出错的命令，`JSON.parse(stderr)` 成功"（不是切片后再 parse），并把现有三处 `lastIndexOf('[\n{')` 的定位方式改为整份 parse（那条断言本身成为回归）。**边界**：不改诊断的**内容与措辞**、不改选择规则；只改"谁打印、打印到哪、是否可解析"。**排序**：排在 `task-751` 落尖之后（同一条车道 `lane-ssa-residue`）。

**原备注**

派 `lane-ssa-residue`（751 之后）
