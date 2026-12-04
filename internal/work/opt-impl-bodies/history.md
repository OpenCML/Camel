# std::opt 交回的程序不带 #impl 体，按需展开在优化之后拿不到体

## 2026-12-04T20:57+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 20:57（协调者） **来源**：`lane/cc-eval-readings-sup1-fs-read`（`377ef60730`）在写“收回不许动程序持有的 `#impl` 体”的用例时，顺手量到一条与那笔改动无关的现象：**`std::opt` 交回的是它自己闭包的程序，里面一个 `#impl` 体都没有**。同一枚装、同一台机、同一组命令，两棵树（改前 `d34eb13fd0` 与改后 `377ef60730`）读数逐字相同：
  ```
  test::impl                     -> IMPL bodies 4   held graphs 23
  std::macro test::impl          -> IMPL bodies 4   held graphs 19     ← 收回修好之后保住的
  std::opt   test::impl          -> IMPL bodies 0   held graphs 4
  std::macro std::opt test::impl -> IMPL bodies 0   held graphs 1
  ```
- 2026-12-04 20:57（协调者） **为什么它不是那条车的活**：那笔改的是 `runCommit` 的收回集合（`claimed \ reached`，`reached` 从现持有者各自走来），而这里是 **`std::opt` 的交回语义**——优化 pass 交回的图里不含 `#impl` 体，跟收回规则无关（改前改后都是 0）。
- 2026-12-04 20:57（协调者） **为什么要紧**：设计原则 10.4 说 `#impl` 函数的语义体不在普通程序里，但“取该函数值的图仍到达它（static 或 callee 入口）”，普通调用走的是 kernel operator。若优化之后体是 0，**`jvp`/`pullback` 这类按需展开的消费者在 `std::opt` 之后拿不到体**；`feat/modules.autodiff` 的既有红看着像这一条，但要按判词逐条归因（见判据 3）。
- 2026-12-04 20:57（协调者） **待决策者定**：这条是记为缺陷（本事项即卡）还是并进 autodiff 那条线；默认按“记缺陷、不并”立卡，尚未派车道——分支闸未合 47 条（上限 40），等闸位下来再派。
- 2026-12-04 21:00（协调者） **决策者裁定（`D-1204-283` ②）：记缺陷、另开卡、不并进 autodiff 线，优先级高。** 理由原话：“它让‘遍可以接着组合’在 `std::opt` 之后断掉（之后的 `jvp`/`pullback` 按需展开拿不到体），正是论文主张的那件事”。修法定在：**`std::opt` 交回程序时保留程序持有的 `#impl` 体**——与 SUP-1 收回同一条“持有者”规则（`what the program holds is not this commit's to take`）。本卡要写清三样：复现（`std::opt test::impl` → `IMPL bodies 0` 对 `std::macro test::impl` → 4）、受影响的计划（逐条核 `feat/modules.autodiff` 那几条红是不是它）、修点（`std::opt` 的交回程序）。
- 2026-12-04 21:20（协调者） **只读探针在现尖（`46dcdfacd9`）复核，两处要更正、一处是硬结论**（装 `camel.exe` sha256 `4B75A47B1ABDC4C5…`，Release、`dirty=false`）：
  · `test::impl` → `IMPL bodies 4`、`IMPL graph` **23** 行（`body=yes` 四条：`add`、`str::index_of`、`str::repeat`、`str::split`）；
  · `std::macro test::impl` → `IMPL bodies 4`、`IMPL graph` **23** 行、**与上一条同名同集合**（macro 把 `weights` 读折成 `DATA [1.5, 2.0]`、`score` 边数 24→23，**一张图都没收回**）——**卡片早前记的 `held graphs 19` 在现尖复现不出来，作废**；
  · `std::opt test::impl` → `IMPL bodies 0`、`IMPL graph` **4** 行（只剩 `__g_87__`/`__g_88__`/`__g_89__`/`__root__`），**被丢 19 张、四条 `body=yes` 全在其中** ← 本卡的复现就是它；
  · `std::macro std::opt test::impl` → **rc=1，取不到读数**：`error[RuntimeDiag::PassBoundaryResources]: Pass 'std::opt' changed the ambient resources the program touches: before console (write), fs (read), after console (write).`（`std::opt` 自己的边界检查在交回前拒收）⇒ 这一行**不作判据**。
- 2026-12-04 21:20（协调者） **影响面：测试层面 0 条红。** `feat/modules.autodiff` 计划在现尖 **0 红**（`215` 条默认 / 全后端 `214/214`）；`feat/modules` 目录 15 条红里 `autodiff.*` 只 3 条、**全在另一个计划 `modules.autodiff_library_reverse`**，且逐条判“另有原因”：`autodiff.refuses_nested_grad`（`[INFO] stderr does not contain 'closure captures values that carry directions'`——args 是 `${case} std::nvm`、**不带 `std::opt`**，拒绝确实发生、缺的是第二句）；`autodiff.tuple_state_while_write.{nvm,fvm}`（实测 `value=0.8332879857347204` 对金标 `…7203`，**只差浮点末位**，金标由 `65c2054c1a` 带入）。
- 2026-12-04 21:20（协调者） **缺的那条用例**：`test/cases/modules/autodiff/` 下**没有任何 `.cml` 用 `#impl`**（全树 `#impl` 只在 `test/cases/compile/native/` 等处），42 条“`std::opt` 之后求导”的条目全绿 ⇒ **“opt 之后 `jvp`/`pullback` 拿不到体”目前没有行为层用例**。要证明影响真实存在，必须写一条 `#impl` + `std::opt` + `jvp`/`pullback` 的用例（改前红、改后绿）；这一条比“`IMPL bodies` 从 0 变 4”更能证明修得对，已写进判据。
- 2026-12-04 21:30（协调者） **决策者 `D-1204-289` ① 加一条判据**：`std::macro std::opt test::impl` 被 `PassBoundaryResources` 拒收**不能排除在判据外**——“它多半就是同一个缺陷在边界上露出来：`std::opt` 丢了程序持有的图，`fs(read)` 随之从资源集里消失，边界检查照规矩拒收。这是现成的、用户可见的组合失败，比新写的用例更直接”。判据加：**修后 `std::macro std::opt test::impl` 过边界检查、`IMPL bodies 4`；修后仍拒收就单独归因（哪张图带走了 `fs(read)`），不许为过检查放宽边界规则。**
- 2026-12-04 21:30（协调者） 判据序相应改为：一 复现（`std::opt` 0 体/4 图）→ 二 修点与持有者规则 → **三 边界（现尖红、修后绿）** → 四 行为层用例 → 五 影响面（0 红，不得拿“修好那几条红”当判据）→ 六 为什么高优先级 → 七 `std::macro` 那笔不改。

- 2026-12-05 00:55（协调者） **事项超停留上限（2h02m 无新提交）的处理**：现场核查——枝 `lane/opt-impl-bodies-keep-held-bodies @ 91995c6b87`（22:43）已有修（`src/kernel/runtime/draft_session.cpp +23`、新用例 `opt_keeps_the_body_for_a_later_lift.cml +43`、新计划 `feat/opt/impl_bodies_kept.plan.toml +42`、`ast_hashes.txt +1`），`porcelain` 0 行、`ahead=1`，但**没有 `-AsMerge` 读数、没有交回** ⇒ 卡在“修完了但没取读数”。经手人已停，按 `铁律 28` 超停留上限换手：转 `lane-editview-commit` 在同一工作树 `D:\Projects\Camel-wt\sup1-reclaim` 续做（rebase 到现尖 → 判据二/三/四/五/七读数 → `-AsMerge` → 交回），判据七条不改。
