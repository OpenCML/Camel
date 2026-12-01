# `W6`（RQ3 表）：冻结夜照抄就能跑完的命令清单

冻结夜 2026-12-03 20:00 起，`W6` 在**构建机 `88zjwei`** 上跑，**只判对错与条数，不量时间**。
本页是那条线的"照抄执行"版本：每一条命令的**原文**、它的**来源**（仓库里 `git grep` 找得到的
那一行）、**跑在哪台机器**、**留下什么产物**、**哪个数跟什么比**。
配套的量具是 `internal/tools/w6-freeze-night-dry-run.ps1`：它把本页的命令逐条 dry-run
（命令在不在、脚本在不在、输入在不在、输出目录可写不可写），**缺输入 `exit 2` 且不写任何文件**，
`-SelfTest` 离线跑得通。

树：`origin/integration` @ `c8da6e22b9`（本页写于这棵树；跑之前先确认你要跑的那棵树）。

---

## 0. `W6` 是哪一行

- **审计页** `internal/reports/2026-12-01-paper-numbers-audit.cn.md:44`：`W6 | RQ3 表（Lang 遍 vs C++ 版、
  阶段错误发现、库规模）`，判定 `缺脚本或不可重跑`；缺的是**跑出它的驱动脚本**与**定版读数**。
- **冻结页** `internal/reports/2026-12-03-freeze-night-plan.cn.md:11`：构建机"**判对错与条数**；W6 全量"，
  同页 `:39-40`：驱动先合进尖、**先 20 个程序自测**、自测通过才全量。
- **读数页**（已合入尖）`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md`：`4433` 个程序的逐桶计数，
  自称"初步版，不是定版读数"。
- **驱动**：`internal/tools/w6-bucket-count.ps1`（已合进尖，355 行；`-SelfTest` / `-Limit` /
  `-Records` / `-RecordsOut` / `-Nodes` / `-CodeLines` / `-Remote*`）。**这是"W6 全量"那条命令的来源。**

---

## 1. 清单（按这个顺序抄）

> 约定：`<user@host>` = `88zjwei`；`<tree>` = 那一晚要跑的树（构建机上是 Linux 路径，例如
> `/home/zjwei/camel-work/pools-red`）；`<out>` = 那一夜的产物目录（**先 `New-Item -ItemType Directory`**，
> 本清单不建目录）；`<stamp>` = `yyyyMMdd_HHmm`。

### 0. 读这张表之前（`task-647` 的整份干跑，2026-12-01）

- **cwd 一律 = `<tree>` 根**：下面所有相对路径（`internal/tools/…`、`test\plans\…`、
  `internal/reports/red-baseline.tsv`）都按树根算，旧版两页都没写这句。
- **四个闸门必须写 `node scripts/` 前缀**，且 `--verify-ops` 属于 `stdlib-reference.mjs`、**不属于**
  `diagnostics-catalog.mjs`（挂错工具 = 打 usage + exit 2）。
- **`-Generate` 重生成页必须先于这些门**，`coverage-table --check` 在重生成之后。
- **干跑 `w6-freeze-night-dry-run.ps1 -Root <tree>` 查的是 `<tree>/out`**，不是本页的 `<out>`
  ⇒ 一棵没有本地构建的工作站树会报 `4 missing`，**这不代表清单不能跑**。
- **`reports-index.mjs --help` 不是预览**：它会执行生成器并写 `internal/reports/README.md`
  （索引本来就最新时看不出差异，索引旧时会落盘）。`diagnostics-catalog`/`stdlib-reference` 的 `--help` 安全。

### 第 1 步 W6 驱动离线自检（不起 `camel`）

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -SelfTest
```
- **来源**：`internal/tools/w6-bucket-count.ps1:77`（`[switch]$SelfTest`）；`cc-eval-w6/2026-11-30/SUMMARY.cn.md:46`
  （"`-SelfTest` 用六条已知记录校验这套算术"）。
- **机器**：工作站（`pwsh`；构建机没有 `pwsh`）。
- **产物**：stdout 两行。
- **判据**：两行都在 —— `SELFTEST PASS: 6 records -- 1 identical, 1 different, 1 refused the same way, 1 timeout, 2 other`
  与 `SELFTEST PASS: 3 measured records -- nodes 195 / 240, code lines 425 / 379, 2 of 3 compiled`；exit 0。
  它证的是**桶的算术**，不是语料。

### 第 2 步 二十个程序的冒烟（冻结页要求"先 20 个程序自测"）

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote 88zjwei `
    -RemoteTree <tree> -RemoteCamel <tree>/out/latest/bin/camel `
    -Limit 20 -Nodes -CodeLines -RecordsOut <out>/w6-records-20.tsv
```
- **来源**：**驱动自己的用法块 `internal/tools/w6-bucket-count.ps1:42`**——
  `pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Limit 20 -Nodes -CodeLines`（逐字）；
  参数 `:59-65`（`-Remote` / `-RemoteTree` / `-RemoteCamel` / `[int]$Limit`："`0` reads the whole
  corpus; a number keeps the first n programs (a smoke run)"）与 `:72`（`-RecordsOut`，本行是我加的落盘）；
  `SUMMARY.cn.md:42` 是同一条命令的远程形态（不带 `-Limit`）。
- **冻结页面上"20 个程序自测"只有一句描述、没有命令原文**（`:39`）——但**仓库里的驱动头已经把这条命令
  写死在用法块里**（`:42`），所以这里抄的是仓库里的那一行，不是编的。
- **机器**：驱动在工作站（`pwsh`），语料在构建机上（一次 `ssh` 调用里跑完两遍流水线）。
- **产物**：桶计数到 stdout；`<out>/w6-records-20.tsv`（20 行，记录宽 9 列：
  `程序<TAB>rc1<TAB>rc2<TAB>same-bytes<TAB>same-diagnostic<TAB>lang-nodes<TAB>cxx-nodes<TAB>lang-code-lines<TAB>cxx-code-lines`）。
- **判据**：exit 0（`0` = 桶数出来了；`2` = 语料或二进制读不到）；`corpus:` 与 `enumerated:` 两行都出现；
  records 文件 20 行；**两尺寸这两列与读数页逐行相等**（页 `:27-32`，页里写的是"reproduces the stored
  per-program table line for line"）。只要有一条落进 `timeout` 或 `other`，先把程序名找出来再决定要不要
  继续整语料——这两桶在整语料里也是"要看名字"的那两桶。

### 第 3 步 W6 全量（这一夜的那条读数）

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote 88zjwei `
    -RemoteTree <tree> -RemoteCamel <tree>/out/latest/bin/camel `
    -RecordsOut <out>/w6-records-<stamp>.tsv
```
- **来源**：`SUMMARY.cn.md:42`（命令原文，逐字）；冻结页 `:39-40`。
- **机器**：同第 2 步（驱动在工作站、语料在构建机）。
- **产物**：五个桶的计数到 stdout + `<out>/w6-records-<stamp>.tsv`（一程序一行）。
- **判据**：**exit 0**。驱动自己守着这条：`corpus:`（枚举到的程序数）与"取了记录的程序数"不等时，它
  会打印 `enumerated: … -- N more than the run took a record for` 并 **`exit 2`**（脚本 `:347-352`），
  所以 exit 0 就意味着 **五个桶之和 = `corpus:` 那个数 = records 的行数**。这份读数和它的树写在一起
  （`build-info.json` 同日期，冻结页 四.1 / `D-1201-065` ⑤）；**不写秒数**——脚本不读、不打印、不比较时间。
  引用时写清"树 = `<sha>`，语料 N 个程序"。

### 第 4 步 从 records 重算桶（不重跑任何程序）

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Records <out>/w6-records-<stamp>.tsv
```
- **来源**：脚本 `:72`（`-Records`，"only recounts; runs nothing"）。
- **机器**：工作站（不碰 camel、不碰构建机）。
- **产物**：stdout 同一组桶计数。
- **判据**：与第 3 步**逐桶相同，并且 `corpus:` 与 `total` 也相同**。
- **为什么要把 `corpus:`/`total` 也写进判据**（2026-12-01 实测）：`-Records` **不枚举语料**（它数的是文件里的行，`$corpusCount` 恒为 0），脚本里那条"记录数 ≠ 枚举数就 `exit 2`"的守卫**只在跑的模式里生效**。把 records 文件删掉一行再重算，结果只是 `corpus:` 3→2、`total` 3→2，**退出码仍是 0、它自己不点名**。⇒ 只看"五个桶逐桶相同"会漏掉"文件被截短"这一种坏；**必须两处都相同**。若不同：先查 records 文件的行数与第 3 步那次运行是否对得上，**别改数**。
- 同一次实测的另一半（正面）：改一行 `rc1` 使 `identical 3` 变 `identical 2 + other 1`、改 `rc2 139→0` 使 `different` 桶出现 ⇒ **它确实在按 records 算，不是照抄**；把 `-Camel` 指向不存在的文件、`-Remote` 指向不可达宿主，输出一字不差 ⇒ **这条路真的不启动 `camel`**。

### 第 5 步 两个尺寸：图节点数与 `std::cpp` 生成的行数

```
pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote 88zjwei `
    -RemoteTree <tree> -RemoteCamel <tree>/out/latest/bin/camel `
    -Nodes -CodeLines -RecordsOut <out>/w6-sizes-<stamp>.tsv
```
- **来源**：脚本 `:12-24`（`-Nodes` / `-CodeLines` 的头注释写死了两条命令：
  `camel <prog> <pipeline> std::stats std::cpp std::nop`，并说明 `std::nop` 不能省——不然后备 pass
  会把程序自己的输出算进源码行数）与 `:67-69`；`SUMMARY.cn.md:27-32` 是那两个合计（节点数 360,597 /
  412,341、代码行 233,807 / 222,644）。
- **机器**：同第 2 步。
- **产物**：records 里每侧多两列（`nodes` / `code lines`）+ 两个合计到 stdout。
- **判据**：**二十个程序那一遍已经在第 2 步做了**（同一个 `-Nodes -CodeLines`，与读数页逐行相等，页 `:31-32`）；
  这一遍是全语料，是**新读数**，不与旧页比。两侧合计数与 `SUMMARY.cn.md:31-32` 的差只能当"语料漂了"的
  证据，不能当错。**`std::cpp` 会拒绝它翻不出来的图**：节点数照读、行数记 0（"a program with nodes and no
  source is a real reading"，脚本 `:30-34`），所以两列的合计数不能拿来互相校验。

### 第 6 步 整层读数（`-Plan test/plans -Tier all -Backends all`，发布格式）

```
cd <tree>   # 本清单所有相对路径都相对树根
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <tree> `
    -Plan test/plans -Tier all -Backends all -Jobs 8 `
    -QueueOnTreeLock -FetchFile summary.json -FromThisRun `
    | Tee-Object -FilePath <out>\whole-layer-<stamp>.log
```
- **来源**：冻结页 `:43`（`-Plan test/plans -Tier all -Backends all`，发布格式）；可用形状
  `internal/backlog.md:3596`；同一条命令带 `-FetchFile` 的实例 `internal/reports/2026-12-01-daily-all-126f9065f2.cn.md:17`。
- **机器**：工作站（`camel-remote.ps1` 是 `pwsh`），把树推到构建机再跑。
- **产物**：`[SUMMARY] total: N, pass: N, fail: N`、`[TREE]`、`[provenance]`、取回的 `summary.json`（落
  **`<tree>/test/results/fetched/<runName>/summary.json`**，`<runName>` 每次现生成 ⇒ 当场用 `ls -t` 找最新那个），
  以及**上面 `Tee-Object` 落下的整份日志**（第 7 步读的就是它）。
- **判据**：**`[SUMMARY]` 必须在**。`fail` 的数与第 7 步的红名清单一起写。
  （旧页写过"只有 `-Tier all` 没有 `-Plan` 时计划阶段退化成 `:`、只剩 build、`RUN_EXIT=0`"——**当尖已改**：
  `camel-remote.ps1:2518-2521` 在碰宿主之前就 `exit 2` 拒绝，原文「`-Tier` names the layer a plan runs at;
  with no `-Plan` … there is no plan」。以后再遇到"没有 `[SUMMARY]`"**不能**按这条旧解释归因。）

### 第 7 步 与红表逐名比：哪些红是新的

**在 pwsh 会话里粘这两行**（不是一条 `pwsh -Command`——那样要套两层引号，抄错一个引号就得到一份空名单）：

**先看这条陷阱（`task-647` 实测，2026-12-01）**：日志里的 `[FAIL]` 打的是**裸条目名**（`run-tests.mjs:5582`），
而 `red-baseline.tsv` 第一列是 **`<plan id>/<entry>`**（表头 `plan/test`，如 `compile.diag_catalog/catalog.coverage_zero`）。
**两者不是同一命名空间**，只裁 tsv 键去比 ⇒ 43 条基线红会**全部**被印成"新红"，下面的判据永远不成立。
条目名又只在**单个计划内**唯一（`run-tests.mjs:2174` 注释），**不能只按裸名比**。

**可靠的做法**：用第 6 步取回的 `summary.json`（它逐条带计划与条目名），按 `<plan>/<entry>` 与 tsv 第一列比：

```
$red  = @{}
Get-Content internal/reports/red-baseline.tsv | Where-Object { $_ -notmatch '^#' } |
    ForEach-Object { $red[($_ -split "`t")[0].Trim()] = $true }
$run  = Get-Content <tree>\test\results\fetched\<runName>\summary.json -Raw | ConvertFrom-Json
$new  = @()
foreach ($e in $run.entries) {
    if ($e.status -ne 'fail') { continue }
    $key = "$($e.plan)/$($e.name)"          # 字段名以 summary.json 实际为准，先打印一条核对
    if (-not $red.ContainsKey($key)) { $new += $key }
}
$new
```

**若 `summary.json` 的字段名与上面不同**（先 `($run.entries[0] | Get-Member)` 看一眼）：退回到日志法——
把 `[PLAN] <dotted path>:` 行与紧随其后的 `[FAIL]` 行**配对**成 `<plan>/<name>` 再比，
**配对不上的按"未知"单独列出，不算新红**（宁可多列一行，也不要把基线红印成新红）。
- **来源**：`internal/reports/red-baseline.tsv:1-4`（表头：一行一红，`plan/test<TAB>tier<TAB>owner<TAB>note`）
  与冻结页 `:43-44`（"与 `red-baseline.tsv`（43 行，每行有 owner）逐名比；**新增的才是新红**"）。
  **页面上没有这条命令，只有那句话**——上面这两行是**本页的建议**（在 pwsh 会话里粘），不是仓库里的脚本；
  表头自己还写着"下一次比较必须用同一个 selection，否则点不出新红"。
- **机器**：工作站（读日志与 tsv，不启动任何东西）。
- **这条要读的日志从哪来**：第 6 步命令尾的 `| Tee-Object -FilePath <out>\whole-layer-<stamp>.log`
  （`task-647` 发现的原缺口：旧版第 7 步读 `<run log>`，而全清单没有任何一条命令产出它）。
- **产物**：新红的名单（stdout）。
- **判据**：名单为空，或名单里每个名字都有 owner、有页、在论文写下去之前有人认领。**红表里的红不是新红**。

---

## 2. 页上没有命令、只有一句描述的条目（如实列）

| 条目 | 页上原文 | 我建议的命令 | 为什么对应那句话 |
|---|---|---|---|
| 20 个程序自测 | 冻结页 `:39`"先 20 个程序自测，自测通过才全量" | 第 2 步 | 页上只有这句描述，**命令在驱动自己的用法块里**（`w6-bucket-count.ps1:42`：`-Limit 20 -Nodes -CodeLines`），`-Limit` 的参数注释就是"keep the first n programs (a smoke run)"——同一件量具、同一套桶算术 |
| 红表逐名比 | 冻结页 `:43-44`"与 `red-baseline.tsv` 逐名比；新增的才是新红" | 第 7 步那段会话片段（**已修正**：日志打裸名、tsv 是 `<plan>/<entry>`，必须按 `<plan>/<entry>` 比） | tsv 一行一红（`:1-4` 表头）；**旧版这里写的"同一命名"是错的**（`task-647` 实测），照抄会把 43 条基线红全印成新红 |
| 全量的"40–90 min" | 冻结页 `:40`"估计 40–90 min，**估计不是读数**" | 不抄成命令 | 页自己说了不是读数；本清单不量时间，也不把估计写成判据 |

---

## 3. 站点归属：每条命令在构建机上跑不跑得动（`D-1201-020` 的口径）

冻结页 `:11` 把构建机的边界写死了：**不量时间**、**没有 `pwsh`、没有 `dotnet`** ⇒ `pwsh -File …` 形式的
命令**在构建机上一条都跑不起来**。所以这张表要分两栏看："**命令**在哪跑"与"**负载**在哪跑"。

| 步 | 命令本身跑在哪 | 负载（camel）跑在哪 | 需要 GPU / 显示 / 工作站独有东西？ |
|---|---|---|---|
| 1 | 工作站（`pwsh`） | 不启动 | 否 |
| 2 | 工作站（`pwsh`）→ 一次 `ssh` | 构建机 | 否 |
| 3 | 同上 | 构建机 | 否（不读时间、不绑核、不挑后端） |
| 4 | 工作站（`pwsh`） | 不启动 | 否 |
| 5 | 同第 2 步 | 构建机 | 否 |
| 6 | 工作站（`camel-remote.ps1` 是 `pwsh`） | 构建机 | 否 |
| 7 | 工作站（`pwsh`，只读文件） | 不启动 | 否 |

**结论**：`W6` 这一线**没有一条需要 GPU、显示或工作站独有物**；它需要工作站的只有 `pwsh` 这个解释器。
构建机那侧需要的是：能 `ssh` 进来（`BatchMode` 可免密）、树在、`<tree>/out/latest/bin/camel` 在、
`bash` 里的 `head` / `wc` / `cmp` / `timeout` 在、语料在树里（`test/cases` + `benchmarks` + `examples`）。
**不需要**：`pwsh`、`dotnet`、GPU、`powercfg`、绑核。

**两条会在夜里咬人的共享资源**（本清单点出来，免得现场才发现）：

1. **第 3 / 5 步与第 6 步不能并行**：它们跑在**同一棵树**上。第 6 步走 `camel-remote.ps1` 的树锁
   （`-QueueOnTreeLock`），第 3 / 5 步是驱动自己 `ssh` 进去、**不拿那把锁**⇒ 两个一起跑会把彼此的
   语料/产物踩乱。**顺序：2 → 3 → 4 → 5 → 6 → 7；第 3 与第 5 之间也串行。**
2. **第 6 步要 8 个 job、第 3 步是单进程长跑**：构建机是共用机，`[load]` 本来就在 12–20；两条都不读
   时间，所以读数不受影响，但**墙钟会互相拖**。40–90 min 的估计是**独占时**的估计，别拿它排程表上的
   死线。

---

## 4. 来源核对（`git grep` 命中原文）

命令都在尖上（`origin/integration @ c8da6e22b9`）：

```
$ git grep -n 'w6-bucket-count' origin/integration -- internal/ test/
origin/integration:internal/tools/w6-bucket-count.ps1:41:#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -SelfTest
origin/integration:internal/tools/w6-bucket-count.ps1:42:#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Limit 20 -Nodes -CodeLines
origin/integration:internal/tools/w6-bucket-count.ps1:43:#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> `
origin/integration:internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md:39:**这一节的桶不是拷来的，是能重算的**：`internal/tools/w6-bucket-count.ps1` 在构建机上把语料跑两遍 …
origin/integration:internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md:42:pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> `
origin/integration:internal/reports/2026-12-02-paper-number-provenance.cn.md:13:…（`w6-bucket-count.ps1`）…

$ git grep -n -- '-Plan test/plans -Tier all -Backends all' origin/integration
origin/integration:internal/backlog.md:3596:- **`-Tier all` 的三个坑**：…可用形状：`-Path <树> -Plan test/plans -Tier all -Backends all`。
origin/integration:internal/reports/2026-12-01-daily-all-126f9065f2.cn.md:17:命令：`internal/tools/camel-remote.ps1 -Plan test/plans -Tier all -Backends all -Jobs 8 -QueueOnTreeLock -FetchFile summary.json -FromThisRun`。
origin/integration:internal/reports/2026-12-03-freeze-night-plan.cn.md:43:3. **整层读数**：`-Plan test/plans -Tier all -Backends all`（发布格式），与
origin/integration:internal/reports/red-baseline.tsv:1:# the red baseline, read at 09678ed8e8fa on 2026-12-01 (whole layer, -Plan test/plans -Tier all -Backends all)
```

**唯一一条没有直接命令来源的是第 7 步**（红表逐名比）：页上有规则、有 tsv、有表头，**没有命令**。
第 2 步（20 个程序自测）在冻结页上也只有一句描述，但**驱动的用法块里那条命令是现成的**（`:42`），
所以抄的是仓库里的那一行；第 2 步的 `-RecordsOut` 与第 3 步的 `-RecordsOut` 是我加的落盘参数
（`:72` 有它，页上没有写它）。

---

## 5. 这一夜怎么用本页

```
# 0) 先 dry-run（不跑任何东西、不写任何文件；缺东西 exit 2）
pwsh -NoProfile -File internal/tools/w6-freeze-night-dry-run.ps1 -Root <tree>
pwsh -NoProfile -File internal/tools/w6-freeze-night-dry-run.ps1 -SelfTest

# 1..7) 按第 1 节逐条抄；每条把命令原文、树 sha、退出码、那个数记进当夜的记录页
```

- dry-run 通过不等于能跑：它只证"命令在、脚本在、输入在、输出目录可写"。
- 每条命令旁边记三样：**命令原文 | 树 sha | 退出码 + 那个数**（冻结页 三.2 对论文数清单的要求，
  这里同样适用）。
- 这一线**没有任何一条能量时间**；构建机上的秒数不进论文（冻结页 四 / 审计页 B 类）。