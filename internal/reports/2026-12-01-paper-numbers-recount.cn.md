# 论文三行补成可重跑：§3-1 预算悬崖、§3-3 fannkuch `n=2/3/4`、§3-4 SSA 行数与 residue

**一句**：`internal/reports/2026-12-01-paper-numbers-audit.cn.md` 里 §3-1、§3-3 判 `缺脚本或不可重跑`、
§3-4 判 `缺定义`，三行现在**命令与计划条目都在尖上，且各自跑过一次**——本页给命令原文、读数，以及
**每个数是在哪个提交上量的**。判定格不在本页改（`lane-kinds-oper` 改）。

本页只补脚本与计划：不改语义、不改审计页、不改任何判定格。

---

## 0 三行原来缺什么、现在落在哪

| 行 | 原来缺的 | 现在落在哪 | 本页读数（各自点名的树） |
|---|---|---|---|
| §3-4 | 词边界 64 行的**命令行原文**；`residue=0` 的出处页（只在提交 `a6836edee1`，未合） | 脚本 `internal/tools/ssa-residue-recount.ps1`：三条读数一次给出，`residue` 的定义写在脚本头与 §1.3 | `8e76dad555`：**64 / 1295 / residue 0**；`f75a33d86`：**59 / 1282 / residue 0** |
| §3-3 | `n=2/3/4` 的探针条目与 240 s 阈值只在 `review-1127` 树上 | 计划 `test/plans/regress/nested_loop_stale_read.plan.toml:58/69/80`（`fannkuch_n2/n3/n4`） | 基 `97873c1a7` + 这三条：`total: 7, pass: 7, fail: 0`，n=2/3/4 各 29–37 ms |
| §3-1 | 「那次读数的树与计时方式（谁掐的表）」 | 命令 = §3.1 的 `-Plan … -Backends fvm`；表 = 运行器的条目耗时列 | 节点 **467 / 1477 / 4043**，条目 **~0.21 / ~0.37 / ~1.9 s** |

**这三个数随树漂，所以每个都在下面点名它量在哪棵树上；只留一个数就是把它当现值了。**

---

## 1 §3-4：`src/**` 里 `ssa` 的行数，与 residue

### 1.1 命令（原文，可照抄）

```powershell
pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev 8e76dad555
pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev f75a33d86
```

脚本里的两条 `git grep` 就是审计页要的原文，逐字如下（`<rev>` 换成树名）：

```powershell
# 词边界：passa* / neces* 不算
git grep -cE '\b[Ss][Ss][Aa]\b' <rev> -- src |
  Where-Object { $_ -match ':([0-9]+)$' } |
  ForEach-Object { [int](($_ -split ':')[-1]) } | Measure-Object -Sum

# 无边界：对照用，不是另一条读数
git grep -ci 'ssa' <rev> -- src |
  Where-Object { $_ -match ':([0-9]+)$' } |
  ForEach-Object { [int](($_ -split ':')[-1]) } | Measure-Object -Sum
```

`git grep -c` 每个文件给一行 `file:count`，总数是求和；不匹配的文件不列出，所以不用滤 0。

### 1.2 读数：两种「数随树漂」的事实（都写在这里，不许只留一个数）

| 树 | 词边界 | 无边界 | residue | 有命中的文件数 |
|---|---|---|---|---|
| `8e76dad555f1bff74c6e764cf0c8b3447f9b38a7`（审计页那两个数的那棵） | **64** | **1295** | **0** | 20 |
| `f75a33d86487aa451d69f5f152a0fe6235ef7863`（2026-12-01 04:05 的 `origin/integration`） | **59** | **1282** | **0** | 19 |

- 审计页的 64 / 1295 **在 `8e76dad555` 上逐字复现** ⇒ 页里的数没有错；
- 同一命令在 `f75a33d86` 上是 59 / 1282 ⇒ **数随树漂**（少 5 行 / 13 行），所以那两个数
  **不可当现值**。写论文时要么点名提交，要么用今天的树重跑一次——两个数都在本页，读者自己选。

### 1.3 `residue` 指什么、怎么数（定义原文 + 命令）

原页 `2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md` 只在提交 `a6836edee1` 上，
未进尖（审计页 §3-4 的 ③ 已写）。它当时的筛子是**人读 64 行**判两件事：这句注释 (a) 描述的是不是
已经不存在的结构、(b) 删掉后有没有读者损失信息；结论是 11 条 `builder.h` 行全部「留」、实际改 0 处。

能重算的版本（脚本里就是这条，**定义原文**）：

> **residue := 词边界命中行里，所在文件的非注释行一处也没提到 `ssa` 的行数。**

怎么数（脚本 `internal/tools/ssa-residue-recount.ps1` 的步骤，逐条可做）：

1. `git grep -nE '\b[Ss][Ss][Aa]\b' <rev> -- src` 取词边界命中的每一条（文件 + 行号）；
2. 按文件分组，逐文件 `git show <rev>:<file>`；
3. 去掉注释行（`//`、`/*`、行首 `*` 开头的行），看剩下的行里有没有任何一处（不区分大小写）提到
   `ssa`；一处也没有的文件，它的词边界命中行就整段算 residue；
4. residue = 这些行的条数。

- 为什么等于是同一件事：一个注释提到的名字，如果**代码里还有人在用**（`SsaEnv`、`ssa_env.*`、
  `--lowering ssa` 这套现行机制），它说的东西就还在；只有「名字只在注释里活着」才是残余的形状。
- **读数：两棵树都是 0。** `8e76dad555` 的 20 个文件、`f75a33d86` 的 19 个文件，每个都有非注释行
  提到 `ssa`（今天的 19 个文件里最少 1 处、最多 42 处，`builder_ssa.cpp`）⇒ 64 行（今天 59 行）全是
  描述现存机制的注释，没有一行是残余。
- 边界：这条口径**不判**「这句注释措辞对不对」，只判「它说的东西在不在」；原页的逐行判定表仍按
  原文，本页不重判。

---

## 2 §3-3：fannkuch 在默认降低上的 `n=2/3/4`

### 2.1 计划条目（尖上原文）

`test/plans/regress/nested_loop_stale_read.plan.toml` 原本只有 `fannkuch_n5/n6/n7`（`:19/30/41`），
**`n2`、`n3` 一条也没有**，所以三条一起补（只补 `n4` 补不齐这一行）：

```toml
[[tests]]
name = "fannkuch_n2"
desc = "fannkuch-redux at n = 2 on the default lowering terminates and prints the same order's answer: checksum -1 and 1 flip at most."
kind = "behavior"
case = "../../cases/consistency/new_values/fannkuch_v1_original.cml"
args = ["${case}", "--arg", "n=2", "std::nvm"]
expect_exit = 0
expect_stdout_exact = "-1\nPfannkuchen(2) = 1\n"
normalizers = ["strip_ansi", "normalize_newlines", "trim_trailing_space"]
timeout_ms = 20000
```

（`fannkuch_n3`、`fannkuch_n4` 同形，分别断 `2` / `Pfannkuchen(3) = 2` 与 `4` / `Pfannkuchen(4) = 4`，
`timeout_ms` 20000 / 60000。）

- **期望是「现在就终止」的值**，不是修前读数：三条断的是程序今天给出的两行（与 `n5/n6/n7` 的
  `11/49/228` 同一条路径、同一个顺序）。240 s 只写进计划注释（`:51-55`）当对照，**没有**任何条目
  以超时为期望——超时不是值，钉不住。
- `n=2` 的 checksum 是 `-1`（这个程序按 CLBG 自己的增量顺序、按排列下标的奇偶加减），不是笔误。

### 2.2 命令（原文，可照抄）

```powershell
pwsh -NoProfile -File internal/tools/camel-remote.ps1 `
  -Path <树> -Plan test/plans/regress/nested_loop_stale_read.plan.toml -Backends fvm
```

取某一条的 stdout 原文：

```powershell
pwsh -NoProfile -File internal/tools/camel-remote.ps1 `
  -Path <树> -Plan test/plans/regress/nested_loop_stale_read.plan.toml -Backends fvm -NoBuild `
  -FetchFile pass/regress.nested_loop_stale_read/fannkuch_n2/stdout.txt -FromThisRun
```

### 2.3 读数（基 `97873c1a7` + 这三条条目；构建机；四次跑，2026-12-01 03:59–04:01）

| 条目 | 毫秒（四次跑） | 断的值 |
|---|---|---|
| `nested_loop_counter_in_index` | 31.33 / 31.13 / 27.02 / 27.60 | 既有条目，对照 |
| `fannkuch_n5` | 34.28 / 37.90 / 35.80 / 33.96 | `11` / `7` |
| `fannkuch_n6` | 52.67 / 51.41 / 45.94 / 49.89 | `49` / `10` |
| `fannkuch_n7` | 166.41 / 157.00 / 154.38 / 157.37 | `228` / `16` |
| `fannkuch_n2` | **36.55 / 33.99 / 28.88 / 33.31** | `-1` / `1` |
| `fannkuch_n3` | **34.52 / 31.87 / 31.55 / 32.22** | `2` / `2` |
| `fannkuch_n4` | **35.85 / 35.88 / 31.52 / 31.79** | `4` / `4` |

- 四次跑都是 `[SUMMARY] total: 7, pass: 7, fail: 0`、`RUN_EXIT=0`；两次显式打印
  `TREE_STATE=clean stage=after-plan`。
- **毫秒是整进程含启动**（运行器的 `[PASS] <entry> <ms>` 列），不是进程内 pass 计时；且读到的那几次
  `[load]` 1m 为 11.74 / 12.3 / 15.13（都 > 8，脚本自己打 `WARNING`）⇒ **构建机墙钟不可比、只在工作站量**。
- 与 240 s 对照：`n=2/3/4` 现在 29–37 ms，比那次阈值低四个数量级 ⇒ 修前那三个超时读数
  **不可当现值**（审计页 §3-3 的 ③ 已自标）。

---

## 3 §3-1：`growth_budget=B` 的节点数与墙钟

### 3.1 命令（原文，可照抄）

```powershell
pwsh -NoProfile -File internal/tools/camel-remote.ps1 `
  -Path <树> -Plan test/plans/feat/opt/budget_bound.plan.toml -Backends fvm
```

三条条目 `budget_bound.1024/2048/4096`（`test/plans/feat/opt/budget_bound.plan.toml:14/32/50`）跑的就是
审计页给的那条配方：

```
camel test/cases/opt/generic/budget_bound.cml "std::opt growth_budget=B" std::stats std::fvm
```

取节点数：`-FetchFile pass/opt.budget_bound/budget_bound.1024/stdout.txt -FromThisRun`，读
`GRAPH_STATS` 里的 `"nodes"`；`verify_script` 另外断 `nodes <= B + 200` 与 stdout 以 `8660` 结尾。

### 3.2 读数（基 `97873c1a7` 的树；构建机；2026-12-01 04:02 与 04:05 两跑）

| `B` | `GRAPH_STATS.nodes`（三份 stdout 同一值） | 条目断的界 `B+200` | 条目耗时（两跑） |
|---|---|---|---|
| 1024 | **467** | 1,224 | 205.89 / 210.99 ms |
| 2048 | **1477** | 2,248 | 357.33 / 368.50 ms |
| 4096 | **4043** | 4,296 | 1.89 / 1.92 s |

- 三份 stdout 都以 **`8660`** 结尾（`permute(6)` 的调用数不变），三条都 `[PASS]` ⇒ 节点**有界**：
  467 ≤ 1,224、1,477 ≤ 2,248、4,043 ≤ 4,296。
- 节点数**确定性**（三跑三份 `GRAPH_STATS` 一字不差）；条目耗时两跑差 ~2%。
- **条目耗时是整进程含启动**（运行器的 `[PASS] <entry> <ms>` 列）；`[load]` 1m 12.37–13.49（> 8，`WARNING`）
  ⇒ **构建机墙钟不可比、只在工作站量**。要报秒数，只能在空闲工作站、同一窗口内比。

### 3.3 口径：这次补的两件事

- **谁掐的表**：本页的墙钟 = `camel-remote` 打出的 `[PASS] <entry> <ms>`，即**运行器对整条 `camel`
  进程的计时（含启动）**，不是进程内 pass 计时。审计页 §3-1 的 `0.32 s → 51.3 s` 是另一只表、且是
  **修前缺陷读数**（记账按轮前尺寸），不是今天的有界值；要与它比，先换成同一只表、同一窗口。
- **同义的现值**在 `internal/reports/2026-12-01-promotion-104-durations.tsv`：`240.5 / 397.4 /
  1,888.7 ms`——与我这把 `205.9–211.0 / 357.3–368.5 / 1,890–1,920 ms` 同一只表、同一量级（差在负载）。

---

## 4 这三行现在能不能改判

| 行 | ② 命令/条目在尖上、能复跑 | 本页给过的读数 | 建议 |
|---|---|---|---|
| §3-4 | 是：`internal/tools/ssa-residue-recount.ps1`（词边界命令行原文在 §1.1） | 64/1295/0（`8e76dad555`）、59/1282/0（`f75a33d86`） | **可改判 `齐`** |
| §3-3 | 是：`test/plans/regress/nested_loop_stale_read.plan.toml:58/69/80` | 7/7 绿，n=2/3/4 29–37 ms | **可改判 `齐`** |
| §3-1 | 是：`-Plan test/plans/feat/opt/budget_bound.plan.toml -Backends fvm` + §3.3 的计时口径 | 467/1477/4043，~0.21/~0.37/~1.9 s | **可改判 `齐`**（墙钟照 §3.3 的边界读） |

判定格由 `lane-kinds-oper` 改；本页只给依据，不动审计页的那三格。

---

## 5 照实报的两处数字差异（不改页里的数）

1. **§3-4 的 64 / 1295 → 59 / 1282**：同一命令在 `8e76dad555` 上得到 64 / 1295（与页一致），在
   `f75a33d86` 上得到 59 / 1282。差的是树，不是命令口径；两个数都在 §1.2，论文里点名提交即可。
2. **§3-1 的 495 → 4204 与 0.32 s → 51.3 s**：那是**修前**的缺陷读数（预算记账按轮前尺寸），尖上
   同三条条目现在是**有界值** 467 / 1477 / 4043。页里那三个数作为历史读数留着，本页不替它改。

## 6 这一格动了什么（只有脚本与测试计划，页面自立一枝）

- 新增 `internal/tools/ssa-residue-recount.ps1`：§3-4 的三条读数与 `residue` 定义，一个命令给出
  （随 `lane/paper-numbers-recount` 交回，属 `misc` 事项）。
- 改 `test/plans/regress/nested_loop_stale_read.plan.toml`：加 `fannkuch_n2/n3/n4` 三条条目（`:58/69/80`），
  计划 `desc` 的「n = 5, 6 and 7」改成「n = 2, 3, 4, 5, 6 and 7」，另加一段注释说明 240 s 是修前阈值
  （同上，随 `lane/paper-numbers-recount` 交回）。
- 本页在 `docsgen/paper-numbers-recount` 枝上，单独一笔交回（读数/记录页不进车道枝）。
- 没有改源码、没有改语义、没有动审计页的判定格。