# `--time-phases` 报告里两种行怎么读：`module-load` 与 `pass-commit`

`--time-phases`（或 `CAMEL_TIME_PHASES=<file>`）把一个 JSON 对象写到标准错误：每行一个相位，带 `name`、`detail`、`depth`、`wall_ns`、`cpu_ns`。父子关系只由 `depth` 决定——报告里父行先出现，所以从任一行往回找第一条 `depth-1` 的行就是它的父相位。

## `module-load <模块名>`

运行时加载并编译一个库模块的那一段。开口在 `src/kernel/runtime/definitions.cpp:294-298`（`DefinitionStore::libraryFunction`，`functions_` 缓存未命中、`importLibrary` 之前），每个**真正加载**的模块一行，`detail` 是模块名；它嵌在"打开它的那个相位"下面。

## `pass-commit <遍名>#<序号>`

一次提交（session 校验事务里那些图的草稿、编码成字节）的那一段。开口在 `src/kernel/runtime/draft_session.cpp:1776-1790`（`RuntimeGraphDraftSession::runCommit` 开头），这是**所有提交的唯一漏斗**，所以 `graph::commit`、`rewrite`、`saturate` 以及 C++ pass 的提交都从这里过、各记一次；`detail` 是遍名加遍内序号（`std::opt#1` … `std::opt#33`），一个 pass 一次改写提交一次就会有多行。

## 读一条运行的三段

① `module-load`（编译这个 pass 自己的库花了多少）② `pass <遍名>` 自己那一行 ③ 它下面那些 `pass-commit` 行。三条命令：

```powershell
node scripts/test.js test/tools/phase-entries/measure.plan.toml --jobs 1                 # 79 项检查（嵌对、子不超父、三段、对账）
node test/tools/phase-entries/measure.mjs --camel <install>/bin/camel                   # 判读并打印原始行
<install>/bin/camel --time-phases <case>.cml std::opt                                   # 一条命令自己看
```

远端跑并把判读带回来：`pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <worktree> -Plan test/tools/phase-entries/measure.plan.toml -Jobs 1 -FetchFile pass/tools.phase_entries/phase_entries.reading/stdout.txt -FromThisRun`。

工具打的标：`[raw rows]` 两个新条目的原始 JSON／`[kinds]` 每种行的条数・总墙・最深深度／`[children]` 每个 `module-load` 里装了什么／`[counts]` 提交的遍分布／`[segments]` 逐 pass 三段／`[audit]` 与运行自己的计数器对账／`[overhead]` 带报告与不带的十次样本。

## 几条读数时容易读错的地方

（实测，`test/cases/linear/jit/perf_fib_smoke.cml`）

- 按名字单独跑一个 pass（`camel <case> opt::fold`），`module-load opt` 出现在 **depth 0、父行为空**：库是在**解析到这个 pass 名**的时候载入的，那时 `pass` 相位还没开。跑 `std::opt` 时 `module-load rules` 才落在 `pass std::opt` 下面。
- 同一档 `opt::fold` 单独跑，提交 **0 次**（这程序上没有它要改的东西），所以它这一跑只有 ① 与 ② 两段；③ 的提交行要在 `std::opt` 那一跑读（`std::opt` 33 行、`std::defunctionalize` 1 行，全局 34）。一遍最多提交 33 次。
- `std::cxx::fold` 单独跑同样 0 提交、0 条 `module-load` 行。这是 **C++ 那侧的实测差异，不是过滤出来的**：C++ pass 也走同一个 `session.commit`，只是这一档它没改东西——`pass-commit` 行不区分语言，区分语言的只有 `module-load`。
- **前端载荷由 `module-load` 读**：`module-load rules` 里装的就是 `resolve / parse / gct / (counting) / library`，不用另加 `front-end` 条目，`parse` 这个相位名也不要改或删。
- **对账**：同一次运行同时要 `--time-phases` 与 `std::profile commit_check_counts=true`（`commit_check_counts` 要在优化器之前设），报告里的 `pass-commit` 行数等于 stderr 上 `[commit-check-count]` 的行数（实测 34 = 34）；两样是同一次运行的，所以"提交行测到每一次提交、没多没少"。
- 开销是**读数、不是门**：十次取最小，最小值只是下界（邻居只会让一次跑变慢），中位数和区间要一起看。在扰动大的宿主上最小差会翻号（实测 `std::opt` −2.78%、`std::nop` −3.11%，也见过 +12%、+34%），那种条件下是"判不了"，不是"超了"。要一个能用的数字只能在静宿主上做，或去量进程内 CPU。
