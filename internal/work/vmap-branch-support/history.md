# vmap 过分支：共享走查器开分支、区域 API 与两臂重新解释

## 2026-12-03T02:01+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-03T03:30+08:00 协调者：走查器半交回（栈车）

枝 `lane/vmap-branch-support-walk` = `07e2ab5982`，基 `1c5e5e74e8`（`dm/core-transforms` 线尖；`reinterp_walk.*` 在 `origin/integration` 上不存在，所以这是**栈车**：线先落、这车紧随）。两笔：`c78561dfe6` 走查器接分支（`branch_draft` 区域表的共享版本 + `WalkHost::liftBranch`/`closeBranch` 钩子 + 五口 + 默认 `closeBranch` 修好 + 每支一丢）、`07e2ab5982` `jvp` 改用同一张表。`4 files +531/−136`。

读数：`-Plan feat/compile/transforms,rulesets -Tier fast` 得 `337/249/0/88`、空红集，与基逐名相同；五条探针（体内常量条件、两条默认、混合接管、嵌套、带批条件具名拒绝）全绿。默认 `closeBranch` 原先两条缺陷（带批条件建真分支、体内常量拿源图节点号当选择子）都已修：前者具名停，后者取"值"。

换基冲突两处，都是机械并集：`reinterp_walk.h`（线尖把 `acceptsAnswer` 折成两行，我加两个钩子）、`jvp.cpp`（`JvpLift::liftBrch` 处，取 `branch->brch()` + `addMemberReadNode`）。`range-diff` 只吸收线带来的两处改名：`NodeCase::Accs` → `NodeCase::Access`、`addAccsNode` → `addMemberReadNode`。

### 分支的值不能被同一函数体内的节点读（冻结前第一优先，在做）

> 决策者改判：这不是"冻结后"的事——`let y = if …; return y * 2.0` 是最常见的写法，vmap 过不了它，分支支持就等于没做。冻结前做，排在 `vmap-branch-support` 第一。<br>协调者同时撤回自己先前加的"超过 1 小时不进冻结前"那条红线：规矩里没有它。

**症状**（`-Tier fast`，2026-12-03T03:00）：`func f(x: float) => float { let y = if a then x * 2.0 else x * 3.0; return y * 2.0 }` 这类"分支值再被算子读一次"的函数，不在分支上拒，而在算子上拒：

```
[stderr] READING_REFUSAL {"transform":"vmap","function":"two_branches","cause":"body","uri":":op/mul_d"}
         vmap has no rule for `:op/mul_d` (an operand was not lifted …)
```

同一次运行里"分支值直接交给出口"是绿的、嵌套分支也绿，所以不是"分支不支持"，而是**分支值被节点读**这条路径没有 lift。

**原因**：关支是两段式（节点循环走完后再统一关），而臂在节点循环里被走查。循环走到 `y * 2.0` 时 `y` 那条分支还没关、`lift_[y 的支节点]` 还是空的，取操作数的口按"操作数未 lift"具名拒绝。嵌套能过，是因为臂内的支在依赖序里排在父支之前。

**改法**（不动 `dependencyOrderOf` 的排法）：改 `ReinterpWalk::run()` 的节点循环——按现成依赖序走但输入未 lift 的节点先挂起（用 `hasLift` 查 `normInputs`/`withInputs`）；一条支的臂全部就绪时立刻在循环内关它（`takenBranches` 退役）；挂起需要把 `stop` 的"操作数未 lift"标成可重试，与真拒绝区分开，否则挂起会吞掉真拒绝、把首个拒绝的位置挪错。风险面：草稿的 one-writing 约束、以及"首个拒绝挪位"会让 `feat/compile/transforms`/`rulesets` 的红绿名按名移动，必须逐名比。

**工时估计**：3–5 小时（挂起与就绪判断 ≈1h、关支移进循环 ≈1h、`stop` 可重试区分 ≈1h、红绿名梳理 ≈1–2h）。超过冻结前的 1 小时红线，冻结后做。

**在此之前的口径**：vmap 的分支支持适用于"分支值直接接到出口"与"嵌套分支"两种形状；`select` 一类宿主用例走嵌套形状（探针 `mixed_take_and_default`/`nested` 已绿），顺序 `if` 且后者读前者暂不支持。

### 读数规矩（协调者定）

这是栈车，`-AsMerge` 会把未落的 `dm/core-transforms` 整条线拉进合并树，那份读数就不是"一枝一车"。终判改为：**`transforms` 线落地后由合并位在合并树上读一次**（`reading tree = merge of 07e2ab5982 onto <新尖>`）。排车顺序：`transforms` 线 → 这车紧随。
## 2026-12-03 04:5x（协调者）gap 修好：把"关支"提前到臂就绪的那一刻（枝 `lane/vmap-branch-support-walk @ 5520db7f0c`）

`lane-witness` 第三笔（`4 files`）把 `run()` 由"一趟依赖序遍历 + 循环后统一关支"改成**扫掠**：每个节点先查它的 norm 输入是否都有 lift，没有就**挂起**；每 lift 完一个节点立刻 `closeReadyBranches(true)`，臂全就绪的支**当场关**；扫掠有进展就再扫，`pass 2` 什么都不挂起（所以"这层 lift 不了的身体"仍停在**原来那个节点、原来那句话**上），循环后 `closeReadyBranches(false)` 兜底报 `an arm of the branch was not lifted`。

**偏离派工的一处，我认**：原四步里第 3 步（把 `stop` 的"操作数没 lift"标成可重试、与真拒绝分开）**没做**——就绪检查放在调用 lift 之前，根本不会产生那种 stop，`WalkState::stop` 一字未动。好处是**既有拒绝的原文与位置一个没动**，正好消掉"首个拒绝挪位"的风险；证据是判据 `337/249/0/88` 空红集、逐名相同。

**读数（`-Plan feat/compile/transforms.plan.toml, feat/compile/rulesets.plan.toml -Tier fast -Jobs 8`，`TREE clean`）**：`[SUMMARY] total 337 / pass 249 / fail 0 / skip 88`；探针 **7/7**，新增两条并拿到确定值（`xs = [5.0, 6.0, 7.0]`）：`value_read_by_an_operator` = `[20.0, 24.0, 28.0]`（`y = if flag then x*2.0 else x*3.0; return y*2.0`）、`second_branch_reads_the_first` = `[100.0, 120.0, 140.0]`（两个顺序 `if`，后者读前者）。改前同形状是 `READING_REFUSAL … ":op/mul_d"` + `an operand was not lifted`。**one-writing 没破**：节点 lift 成功即打标、扫掠跳已打标者；337 条 plan + 7 条探针里 `requireOneWriting` 一次 abort 都没有。

**两条钉值用例暂不进车**：共享走查器只有 `vmap` 一个客户，`VmapHost::liftBranch` 是兄弟车道 `lane-stdlib-reds` 那一半（`select` 通路），`jvp` 不走共享走查器所以测不到这笔。用例文本（`.cml` 与 plan 条目）已转给该车道，并进它那一车；落地后由 `lane-witness` **终判**"钉的是这一笔、不是 `select`"。

**兄弟车道的两个卡点与结论**：① `select` 的"按类型拿函数实例"没有公开口（库函数在 C++ 侧是"按程序 + 入口图"调用的，`camel_pass_applier.cpp` 注释写死了这条），已要求限时查 `instantiateGenericAs` / `genericRuleInstance` 同族 / `StaticProgramFunction`，找不到就报候选签名、由决策者定要不要给走查器加一个 `callNamed` 口；② "臂里有副作用"的具名拒绝预扫不到节点——正解是**别预扫**：臂在源图里是一个 call 节点（`GCRegion::callSite` 注释："Arm: the call of the graph that is the arm, until it is inlined"），且 `nodeRegion(at) == 臂区域号` 是**相等**判据而臂里的块带 tags 时会再开一个 `Block` 注释区域（必漏），应在 lift 那一刻用 `isAncestorOf(armRegion, nodeRegion(ref))` 判断。
## 2026-12-03 04:30–04:50 带批条件选两臂：从"造库函数调用"改判为"规则集里的规则"（A2 → A3）

**决策者裁 A2**（`D-1202-386`）：带批条件选两臂写成 **vmap 规则集里的一条规则**，规则体里普通地调 `select`——程序变换本来就是"三个图算子之上的库、规则集用 Camel 写"这个形状，不需要变换在运行期把库函数实例降进程序。四条要求：一条泛型规则覆盖所有元素类型；走查器遇带批条件**只问规则集**；规则集没接住时 `closeBranch` 默认**仍具名拒绝**；`A1`（变换在运行期把库函数实例降进程序）记冻结后的设计卡。

**A1 为什么不成**（车道查清的地形，留着给设计卡）：实体查找 `Builder::preludeEntity`、模板列表 `genericTemplatesOfEntity` / `detail::EntityAccess::genericTemplates`、实例化 `instantiateGenericAs(tmpl, expected, tmpl->func, why)` 都有口；但实例化给的是**编译期** `DraftGraphBuilder`，走查器手里只有**运行期** `GraphDraftGroup`（`reserve`/`transaction`/`encode`/`program()`）⇒ "编译期实例图 → 运行期 `GraphId`"这条降图通道不存在，那是 `graph_encode.cpp` 在编译流程里整批做的事。**A2′（按名造 call）也不成**：只是把同一堵墙挪到"造 call 节点"。

**A3 落地形态（机制已端到端证实）**：规则集按 **head + 元数**归档，`lookupRule`/`vmapRuleByHead` 这条键**不依赖节点**，所以分支处可以直接查规则：
- `vmap.cml` 先声明 `export func select_choice::<T>(c: bool[], a: T[], b: T[]) => T[] { select(c, a, b) }`，再写 `export rule vmap_rule_select::<T>(…) { select_choice(c, a, b) => func (bc, ba, bb) { select(bc, ba, bb) } }`——规则左式会**绑定**这个名字，右式再写 `select` 会报 `'select' is a name its left side binds`，所以那行 `func` 声明是必需的；
- `closeBranch` 带批条件 ⇒ `vmapRuleByHead("select_choice", 3)`，取源图 `Arm` 区（按 `index` 排序）各臂 `lifted(arm->result).chain` 作实参，走 `batchThroughRule` 那条既有 `genericRuleInstance` + `calleeGraphOf` + `::Function::create` 路径，只把"从端口取实参"换成"给实参"。

**证据**：规则被查到、`select` 真被调到；基线那句 `vmap does not batch a branch yet …` **整段消失**。

**又露两处缺口（新判据）**：
1. `reinterp_walk.cpp:525-527` 参数批化时**丢了常量标记**（对照 `:570-571` 常量那条有 `constant = true`）⇒ `scaled(x, true)` 的一行掩码被当成批送进 `select`，`zip` 报 "1 vs 3"。walker 的缺陷，改法只准"从实参 lift 拷 `constant`"、单列一笔（与栈车同文件，walk 车先落、这笔随后）。
2. `rulesets/vmap.cml` **没有任何比较规则**（`gt/lt/ge/le/eq` 全无），`vmap` 又只收一元函数 ⇒ "条件是一批"今天**写不出来**（`if x > 0.0` 报 `vmap has no rule for ':op/gt_d'`）。按既有元素级形状补 `gt/lt/ge/le/eq`；右式 `bx > by` 必须真解析到既有算子，解析不到就报缺、不许在规则里自己 `zip` 一份。

**验收（两条并存）**：体内比较条件走规则（float `x > 0.0` 钉 `[2.0, 4.0, 6.0]`、int `x < 8` 钉 `[7, 0]`）+ 体内常量条件/常量实参走老路；外加负例"规则集没有 `select_choice` 时具名拒绝"。
- 2026-12-03 05:50（协调者） **换底发现：这条枝的活当尖已经吸收了大半**（判据：`merge-base(lane,tip)=78874dce01`，枝相对它改 81 个文件 ⇒ **52 个文件在当尖上逐字节相同**、27 个不同，含 3 个枝末尾删掉、当尖也没有的用例）。枝确有当尖没有的东西、且正是本事项：`src/stdlib/transforms/branch_walk.h`（当尖没有，188 行，"分支的臂住在同一张图的 region 里，先建臂再建 Brch"那张表）+ `reinterp_walk.cpp:537` 当尖仍是 `stopAt(ref, "a branch", …)` 遇到分支就停 + 读分支的节点等分支那段。
- 决策者 `D-1202-413` 批 **(b)**：**只搬当尖没有的那块**，新枝 `lane/vmap-branch-support-branch-arms`，**旧枝不留逐笔历史**、新枝落地后删旧枝。车道交：`aaafeef9c6`（基 `0f107e8fa3`，4 files +991/−510，`branch_walk.h` 新 188 行 + `reinterp_walk.h/.cpp` 的分支支持 + `jvp.cpp` 读共享 region 表；`git cherry` 自证当尖不存在）；**不带**那两份 `internal/reports/…engine-vs-library-baseline.*`（读数页不进枝）；`-AsMerge` 读数待出。
- 旧枝 `lane/vmap-branch-support-walk`（`5520db7f0c`）与 `lane/vmap-branch-support-arms`（已核 `walk..arms` = 0 笔、完全包含）**在新枝落进尖之后**存档标签→删（在那之前它们是搬 hunk 的来源）。

- 2026-12-03 06:05（协调者） **搬运车交回：`lane/vmap-branch-support-branch-arms @ 8bf3c07093`（两笔）**：`aaafeef9c6` 地基（新文件 `branch_walk.h` 188 行 + `jvp.cpp` +80/−129 + `reinterp_walk.cpp` +595/−378 + `reinterp_walk.h` +128/−3，合计 4 文件 +991/−510）、`8bf3c07093` negative 用例（`vmap_over_a_branch.cml` 23 行 + plan 12 行 + AST 一行）。
  **读数**：新枝 `[SUMMARY] total 5589, pass 4241, fail 10 (known 3, new 7), skip 1332, back end not selected 1325`、`[TREE] clean`；基线（detach `0f107e8fa3`、同命令同层）`5588 / 4240 / 10 (3/7) / 1332` ⇒ **10 个红逐名完全相同（`registry.purity_declared`、`ort_core_slice`、`export_loop_for`、`agree_with_fvm`、`every_expect_program_links_no_runtime`、`canonical_document_and_equivalence`、`print_and_recompile`、`print_then_run_agrees_with_the_origin`、`native_state_checkpoints`、`declared_resources`）、新增红 0**；行数 +1 就是新用例。"new: 7" 是那对基线表过期，基线同样 7。另：`transforms+rulesets` 快层 `341/251/0`，单 `transforms` `266/215/0`，`vmap_over_a_branch.fvm` PASS。
  **实情（要按这个口径记住）**：搬过来的是**地基与边界，不是能力**——`WalkHost::liftBranch` 默认实现"按名拒绝"，batching 侧 host（vmap 的规则集 walk）没有覆盖它。实测两个拒绝点：`let k: f32 = 1.0; if k > 0.0 …` 更早拒在 `:op/gt_f`；捕获 bool `let up: bool = true; if up …` 走到分支才拒，原文 `READING_REFUSAL {"transform":"vmap","function":"__g_534__","cause":"body","construct":"a branch"}` / `transforms: vmap does not batch a branch yet (the elementwise tier lifts straight-line bodies)`。所以用例写成 **`kind = "negative"` + `expect_stderr_contains = ["vmap does not batch a branch yet"]`**，兑现"钩子在、host 还没人答"，哪天 host 答了自然转绿。
  **判 (甲)**：按"地基"落，排 `dm/core-transforms-2` 之后——`liftBranch`/`closeBranch` 是 `lane-stdlib-reds` 那四笔换底的起点。**vmap 过分支的 host**（`VmapHost::liftBranch` 逐臂 lift + `closeBranch` 按条件建逐元素 select，`where` 规则族已有）归 `task-685`、冻结后做。
  **吸收对照（以后不做重做的依据）**：旧枝 `…-walk @ 5520db7f0c` 相对 merge-base `78874dce01` = 56 笔 / 81 文件；**52 个文件在当尖逐字节相同（已吸收）**、27 个不同（多为 reshape 版本 + 当尖自己前进）、**1 个只在旧枝**（`branch_walk.h`，本枝搬了）、3 个用例两边都删、2 份 `internal/reports/2026-12-02-engine-vs-library-baseline.*` 只在旧枝（按令不带）。**`git cherry` 对这 56 笔会全报 `+`（按 patch-id 判），不可信**——那些补丁在当尖是以 reshape 后的形态落地的。

- 2026-12-03 06:50（协调者） **能力笔落枝（`62c80864c1`，第三笔）**：`vmap.cpp` +187/−0（`VmapHost::liftBranch` 返回 true；`closeBranch` 在 `chosen.valid() && !chosen.constant` 时按名字+元数问 `select_choice/3`、把"条件 + 各臂 lift 值"当实参走 `batchChoiceRule`——与 `batchThroughRule` 同一条 `ruleIdOf → genericRuleInstance → genericRuleEntry → calleeGraphOf → Function::create → staticValue → draft.call` 路径，只是实参是给的；条件非批则回落 `WalkHost::closeBranch`，老路一字未改；臂实参回 `walk.source()` 找 `kind == Arm && owner == ref` 的源区、按 `forceGCRegion::index` 排序取 `walk.lifted(arm->result).chain`）。另加 `liftPrimitive` 里"臂区内遇非纯算子按名拒绝"（`a branch whose arm has an effect`）——逐元素选择会让两臂都在整批上跑，未选中的行也会跑效应，这条语义洞不能留。
  **依赖链（必须按序）**：`select_choice/3`、`vmap_rule_select`、prelude 的 `select` 都**不在当尖**，而在孤儿栈的 `12a5ed7e33`（prelude `+9/−0`）与 `e82a917c06`（规则集）里 ⇒ **clean 车必须先落尖**，否则 `branch-arms` 单独就是红的（`the rule set holds no rule for 'select_choice' with three arguments`）。
  **用例形状（一处纠错）**：witness 早先"`if k > 0.0` 先拒在 `:op/gt_f`"是因为**在还没进尖的树上跑的**——规则侧静态可证是全的（`types.cml:352/359/327`：`is_numeric = is_real || is_complex`、`is_real = is_integer || is_float`、`is_float` 覆盖 `f32`；`ruleKeyOf(":op/gt_f") → operationOf("gt_f") = "gt"` 命中 `{gt,>,2}`）。**但捕获标量作条件进不了 `select`**（常量 ⇒ `chosen.constant` ⇒ 老路；且无广播，`zip` 报 `sequences 1 and 3 have 2 and 1 elements`）⇒ **条件必须由行算出、两臂都依赖行**。分工：**float 归 `vmap_over_a_branch`（witness）**、**int 归 `8f6cf55a7b`（stdlib-reds）**；"捕获标量条件"记 `C-1202-86` 冻结后做。

- 2026-12-03 06:38（协调者） **插件点名四条"比 integration 多 8 笔以上"的枝，逐条判**（铁律 31 是"交回前整理"，不是"现在删"）：
  - `lane/core-transforms-vmap-batch`（59 笔）：**不整理、不交回**——它是孤儿栈，只有四笔要过河（`12a5ed7e33` prelude `select` → `aa732e07a9` → `e82a917c06` → `04a23837b0`），已在 `lane/vmap-rules-only` 上重建成干净车；其余笔（含 `df4e7c44cc`/`4560891561` 不搬）留在孤儿栈，**落尖确认后存档删**。
  - `lane/vmap-branch-support-walk`（49 笔）、`lane/vmap-branch-support-arms`（43 笔）：**不整理**——吸收对照已做完（52 同 / 27 异 / 1 只在旧枝 / 3 用例两边都删 / 2 份 baseline 不带），`branch-arms` 车（四笔）已从当尖重起；旧枝等 `branch-arms` 落尖后**存档标签 + 删**（`C-1202-74`）。
  - `lane/core-jit-classb-rebase`（9 笔）：**退回负责方整理**——已问 `lane-parked-rebase`：是"同一件事的中间态"（压成一两笔）还是"栈"（逐件拆车）；若是停在原地的旧栈，记"存档/弃"。
  **判据**：插件这条是提醒、不挡新车道；四条都在"已定处置"里，唯一要动作的是最后一条。

  口径更正（06:48，`lane-witness`）：插件报的"49 笔 / 43 笔"是**相对 integration** 的数；按 merge-base `78874dce011acf05b29b8ae65ebb889df16b5f5f` 数是 **56 笔 / 49 笔**（`git rev-list --count 78874dce01..<枝>`）。两个数都对、只是基不同，处置结论不变（不整理、落尖后存档删）。

## 07:44 vmap 四笔车 1 红 ⇒ 判"搬"两笔成六笔车（`lane-stdlib-reds`）

- 读数：`[SUMMARY] total: 341, pass: 250, fail: 1, skip: 90`、`[TREE] clean`、tip `1ce3922b07`、`binary sha256 b52696492056`、`RUN_EXIT=1`。
- 唯一红 `vmap_transform_refuses_a_primitive_of_a_callee.fvm`：`LAW_APPLIED {"law":"vmap_rule_gt","uri":":op/gt_d"}`、`asked=2 found=2 missing=0`，改为拒在 `construct=a branch`。**因果**：四笔让 `:op/gt_d` 有了 `vmap_rule_gt` ⇒ 旧负例（期望 `uri=:op/gt_d asked=1 found=0`）钉的"比较没有规则"这件事已不成立。
- **协调者判：搬 `df4e7c44cc` + `4560891561`**（负例换成无规则原语 `sin(x)+1.0`，期望 `uri=math:sin_d asked=1 found=0 missing=1`；后一笔是改名后的 `ast_hashes` 跟随）。判词口径：**不是放宽，是换一条还成立的事实来钉**（"没有法则的原语被拒"比"比较没有规则"更强）。
- 后续：六笔车重跑 `rulesets`+`transforms` 要 `fail 0`，再 `-AsMerge` 只给 `rulesets`；车排在 `D-1202-465` 的 `dm/core-transforms-2@a94484009a` 之后。另：prl 打印点 `368d6126b8` 只编不测已批（走 `-QueueOnTreeLock`）。

## 2026-12-03T19:58+08:00 `lane-witness`：缺陷记录（冻后，`D-1202-728`⑤ 裁定）

**标题**：捕获值在 `vmap` 下被当一行批提升，分支闭合死在 `zip` 形状检查、无具名拒绝。

**现象**：`with <k: f32> func scaled(x: f32) => f32 { if k > 0.0 then x*2.0 else x-1.0 }`，`let g = scaled<1.0>`，`vmap(g)(xs)` 且 `xs: f32[3]` ⇒ 变换**建成了图**（`asked=3 found=3 missing=0 rules=vmap_rule_gt,vmap_rule_mul,vmap_rule_sub`），运行期死在 `prelude.cml:1351:12 [Error]: Invalid argument of 'zip': sequences 1 and 2 have 1 and 3 elements`（`RuntimeDiag::InvalidArgument, 0x04000034`）。**不是按名拒绝**，读者拿不到"这个形状不支持"。

**机制（三趟带插桩探针的实跑读数）**：
1. `closeBranch` 里 `ZZBRANCH valid=1 constant=0` —— 选臂的值提升有效但**不带常量标志**。
2. 在 `liftPrimitive` 打印 `gt` 的操作数：`ZZOP uri=:op/gt_f in=0 has=1 const=0`（`in=0` 是捕获的 `k`）、`ZZOP uri=:op/gt_f in=2 has=1 const=1`（字面量 `0.0`）。即**捕获被当"一行批"的端口提升，`constant` 没打上**：`src/stdlib/transforms/reinterp_walk.cpp:468`（`withPort` 那条）与 `:494-498`（`liftConstant` 那条，只有它置 `constant = true`）。
3. 于是 `gt(k, 0.0)` 经 `vmap_rule_gt` 得到**长度 1 的批**（`src/stdlib/transforms/vmap.cpp` `batchThroughRule` 的注释原话 "a constant becomes the batch of one row"），分支闭合时 `Brch` 用 `zip` 把 1 行条件与 3 行臂并起来 ⇒ 第 1 条的错误。算术规则（`mul`/`sub`）能广播一行所以没事，**分支不能**。

**试过、不成立的最小修**：`batchThroughRule` 之后"所有操作数都 constant ⇒ 结果 constant"，并在 `closeBranch` 加 `cause=shape` 的具名拒绝（`RefusalCause::Shape` + `"shape"`、`construct=a branch on a condition the batch does not vary with`）。**实测不触发**——传播链在源头断在捕获（第 2 条 `const=0`）。相关改动已全部回退，树回到 `1954e8665b`。

**建议修法（倾向第 1 条）**：
1. **共享走道**：`with` 捕获（以及被 `withPort` 读的捕获）在 `vmap` 下不是批，提升时置 `Lift::constant = true`；随后 `vmap` 侧 `closeBranch` 的具名拒绝自然触发。**拒绝体已写好、可直接复用**（改动只在 `vmap.cpp` 与 `refusal_readings.h`）。
2. 备选：`closeBranch` 认"条件链读的是捕获端口"就按名拒——能独立成立，但要在 draft 里辨认端口角色，比一句拒绝脏。
3. **不动** `prelude.cml` 的 `zip`，也不动运行期分支语义（决策者 `728`⑤ 已定）。

**论文口径**：这一格按"**不支持**"写（条件依赖捕获值的分支 `vmap` 不支持，且拒绝时无具名诊断——是缺陷），**不写"已修"**。
## 2026-12-04 夜：三条旧枝判删（协调者）

- 2026-12-04 21:15（协调者） 事项主人判删（`D-288` 认可），三条的补丁都已以孪生提交进尖（`git cherry` 全减号、`+` 笔为 0）：
  · **`lane/vmap-branch-support`** → 标签 **`archive/vmap-branch-support-43156470`**（尖端 `4315647068`，8 笔全在尖；`branch_walk.h`/`vmap.cpp` 尖上都有）
  · **`lane/vmap-branch-support-branch-arms`** → 标签 **`archive/vmap-branch-support-branch-arms-39f450fb`**（尖端 `39f450fb6f`，4 笔全在尖）
  · **`lane/vmap-rules-only`** → 标签 **`archive/vmap-rules-only-45edddad`**（尖端 `45edddad7a`，2 笔在尖，孪生 `87e9c9f651`/`201585a6b1`）
- 2026-12-04 21:15（协调者） **`seat/arms` 未动**：它与 `branch-arms` 指同一个提交，删的是 `refs/heads/lane/...` 那条引用，`seat/arms` 完好。
