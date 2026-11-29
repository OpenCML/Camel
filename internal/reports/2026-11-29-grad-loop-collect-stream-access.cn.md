# 把在点判据接进 stream 路径：两条接入路线与探针读数

**类型**：只读判断（**不改 `src/`、不改用例、不改 plan**）。前两页：
`2026-11-29-grad-loop-collect-alloc.cn.md`（`bcc94c11a6`，分配数随轮数线性）、
`2026-11-29-grad-loop-collect-ir.cn.md`（`03cac6914b`/`bbac2e082c`，落点是每条 state 上一次复制 append）。
A（`8000c58038`）已量出**对本用例无效**：判据根本没接上区间 `for` 的路径。这一页只答"能不能接、接哪条路"。

## ① 两条接入路线（各自要动哪几处、动的是接入点还是收集语义）

**路线 (a)：在 `buildStreamLoop` 里也调一次 `markLoopStateInPlace`。**
`buildStreamLoop`（`builder_control.cpp:4225-4557`）内部**确实建了 body arm**（`:4405-4556` 的
`bodyPart = buildArm(...)`），机器的口固定为 `$stream`、`$done`、`state_0…`（`:4330`、`:4358-4362`），
所以"再调一次"在结构上有落点。但判据现在假设**只有一个额外口**：
`markLoopStateInPlaceOne` 取 `portAt = index + (loopHasIterable(loop->loopKind()) ? 1 : 0)`（`:5052`），
而 stream 机器有两个额外口（stream、done）⇒ 这个下标会落在 `$done` 上（探针读数见 ②），
判据会在"state 是数组"那一步（`:5048-5051`）**静默返回**；同时 body 的值是机器 tuple
FILL（`stream'、done'、states…`，`:4306 machineStateOf`、`:4511-4513`），逐状态解包也要加同样的偏移
（对照 `:5000-5030` 已有的 k>1 解包）。
**要动**：一处新调用（`buildStreamLoop` 内、`:4557` 之后）+ 判据的两个索引假设（port 基准 2、component 槽基准 2）。
**动的是判据的接入点与其索引假设；不动收集语义。**

**路线 (b)：把收集/原地两条机制提前到 `:4226` 之前。**
`visitLoopNode` 在 `:3519` / `:3526` 就 `return buildStreamLoop(...)`，而程序写的那个 round body
是在 `buildStreamLoop` 内部 `:4405` 才建的（`bodyPart` 在 stream 路上**不存在**）。"提前"因此等于
**先建一遍 body**（或在 `:4226` 前重构出 arm 再传进去）；并且 `collectLoopAppends`（`:4839-4957`）
会改 body 的 output/type 与 loop 的值类型（收集槽语义，`:4114-4120`、`:4124`），
而 stream 机器的 tuple 布局与 driver 的 `collectionCount` 读法都要跟着改。
**要动**：`visitLoopNode` 的早返回分支 + `buildStreamLoop` 的 body 构造（重复构建或接受预建 arm）
+ 收集槽语义一致性。
**动的是收集语义与构建顺序，不是接入点。**

## ② 探针读数（区间 `for` 的形状，打点在 `buildStreamLoop` 里）

临时编译期打点（`buildStreamLoop` 内、建完 body 之后；**跑完已从树里删掉**）：

```
[probe-stream] k=1 stateCount=1 ports=3 iterable=1 portAt=1
[probe-stream] port[0] users=2 data=0 fill=0 oper=0 port=1     // $stream
[probe-stream] port[1] users=0 data=0 fill=0 oper=0 port=1     // $done  ← 判据现在的 portAt 落在这里
[probe-stream] port[2] users=2 data=0 fill=0 oper=0 port=1     // acc（program 的 state）
[probe-stream] value fill=0 oper=0 join=1; arms=2              // body 的值是 JOIN，2 个 arm
```

- state 口 **用户数 = 2**，body 是 **2 个 arm 的 JOIN** ⇒ 与"A 判据要求用者数 ≤ 臂数"对齐（2 ≤ 2）。
- 判据现在算出来的 `portAt = 1` 指向 `$done`（bool，用户 0）⇒ 接不对下标就什么都读不到，且**没有诊断**
  （`markLoopStateInPlaceOne` 一路 `return;`，`:5046-5058`）。
- 对照读数（上一页）：数组迭代形状进判据时 `nexts=1 portUsers=1`，判据通过、append 变
  `:struct/append_arr_owned`，1000 轮分配 **2**。

## ③ "只要把 `:5105` 那条判据接上，1000 会不会变 2"

- **实测**：数组迭代形状接上后 **1000 → 2**（上一页的读数，`1998.0 / 2`）。
- **推断（标明是推断）**：区间形状若按路线 (a) 接对 `portAt` 与 component 槽基准，
  state 口 2 个用户对 2 个臂，"用者数 ≤ 臂数"会成立 ⇒ append 同样变 `_owned` ⇒
  **大概率也是 2 量级**（进入时一次 `copy_arr`，`:5176-5190`；之后按 `capacity_*3/2+1` 增长，
  `src/kernel/core/rtdata/array.cpp:1014-1015`）。**这条是推断，没有量**：量它必须改代码（本轮只读）。
- 推断成立的两个前提也写在这里：① 判据解包机器 tuple 时按 `2 + j` 取分量；② 收集槽与 in-place
  不冲突（在 stream 路上，`collectLoopAppends` 目前在早返回之后、根本不会跑）。

## ④ 值不值得做（一句，判断不是结论）

**值得做，且比 B 小**：路线 (a) 只动"判据的接入点 + 两处索引基准"，不碰收集槽语义、不碰 driver，
也不碰 autodiff 的取值索引；但它**到不了 `expected = 1`**（到 2 量级），要 1 仍然得走收集槽那条路。
两条路我都不选、都不改。

## 边界与 provenance

- 只读：`src/` **一字未改**（探针跑完用 `git checkout` 还原，见下）；用例与 plan 未改；前两页未改。
- 探针读数命令：宿主 `out/latest`（树 `lane/order-bearing-terms @ bbac2e082c` + 临时打点，重建后运行）
  `camel test/cases/loops/grad_loop_collect.cml std::macro`；打点在 `buildStreamLoop` 建完 body 之后，
  输出走 stderr，读数见 ②。**打点已删**，`git status --porcelain -uall` 为空。
- 分配数读数（1000 / 10 / 2 轮）见两张前页；本页没有新增分配数读数。
## ⑤ (a) 已实现并量过：`fcd7834c06`

**改动**（只这一个提交、只两个文件 `builder_control.cpp` + `builder.h`）：`markLoopStateInPlaceOne` 多一个
`portBase` 参数（`while` 头仍是 `loopHasIterable ? 1 : 0`，stream 机器传 `2`）；`buildStreamLoop` 里在 body
建完之后、建 LOOP 节点之前，按 `2 + j` 取每个 arm 的 state 分量并逐个 state 调判据；判据成立时把
`machineInitial[2 + j]` 换成它做的副本，并 `noteMachinePortOrigin` 重挂端口来源。收集槽、driver、autodiff
的取值索引都没动，`$done` 的语义也没动（判据不读它，只有 `portBase` 跳过它）。

**读数**（宿主 `out/latest`，`-Tier fast -Jobs 4 -NoGpuWatch`，命令见下）：

| 判据 | 读数 |
| --- | --- |
| ① `grad_loop_collect` 1000 轮分配 | **1**（前：1000）；输出四行 `6.0 / 3.0 / 1998.0 / 1`，与 plan 的 `expect_stdout_exact` 逐字相同 |
| ② 四条钉分配量的绿用例 | `loops.state_in_place`、`loops.state_in_place.multi`、`loops.hof_compact_element_view`、`path_assigned.allocs` 四后端（nvm/fvm/jit/prl）**逐字未变**（层跑全 PASS，且手跑四后端串逐字比对相同） |
| ③ 三层逐名差 | `feat/compile` 2763/2744/13（known 6）→ 同名 13 红，新增 0、消失 0；`feat/trans` 105/101/4 → 同名 4 红，新增 0、消失 0；`feat/linear` 884/875/5 → 884/876/4，**新增 0**，消失的是 `loops.grad_loop_collect` 本身 |
| ④ `stream.cml:183` `collect` | `stream::collect` 一千个元素：分配 **1000 → 1**，值四后端相同（`[3, 1, 4, 1, 5, 9, 2, 6]`、`[25, 16, 9, 4, 1]`）；`std::mem::blocks()` 前后差 `1000 → 1` |
| ⑤ 其余 8 条 blocks 用例 | `mem_blocks`、`probe/gc_pacing_probe2` 读数逐字未变；`feat/mm` 层 370/367/2 与基线同名同数（新增 0）；6 条 `tier = "slow"` 的 gc 用例**已补 A/B 读数**，见 ⑥ |

**上一页 ③④ 的推断被读数修正**：当时估"到 2 量级、到不了 1"；实测是 **1**（进入时一次副本，之后
`_owned` 的 append 连增长都不计新块）。推断不是读数，这一条以本页读数为准。

**命令**：

```
pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\jgir-accesses
pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\jgir-accesses -Plan test/plans/feat/compile -Tier fast -Jobs 4 -NoGpuWatch -NoBuild
（同上，-Plan 分别换成 test/plans/feat/linear、test/plans/feat/trans、test/plans/feat/mm）
```

**边界**：用例与 plan 未改；`expected = 1` 这条嘴没动；探针（`D:\Temp\rq2`、宿主 `/tmp`）不在树里。

## ⑥ 6 条 slow gc 用例的 A/B（把 ⑤ 的洞补成读数）

五条判据交回时，6 条 gc 用例（`tier = "slow"`）我只用"`for` 计数全为 0"的源读排除、没跑。这一步补成读数：
同一棵树，**改后** = `ac373a8cba`；**改前** = 把 `builder_control.cpp`/`builder.h` 换回 `d23a9a8434`
版本重编。两侧跑 `test/plans/feat/mm/gc_pacing.plan.toml` 的 15 条（即那 6 个用例的全部入口），
并把每条按 plan 的 `args` 直接手跑一遍存原文。

**两侧 `[SUMMARY]` 原文**：

```
改后： [SUMMARY] total: 15, pass: 15, fail: 0
改前： [SUMMARY] total: 15, pass: 15, fail: 0
```

**逐条 stdout（两侧逐字相同；这里列改后那侧）**：

| 用例 | 入口 | stdout |
| --- | --- | --- |
| `gc/gc_block_pacing.cml` | `live_fvm` / `live_nvm` | `gc_block_pacing base=40000000 peak=44800000 low=40800000 released=194 total=20000000` |
| 同上 | `live_steps` | `... released=594 total=60000000` |
| `gc/gc_block_churn.cml` | `churn_fvm` / `churn_nvm` / `churn_prl` / `churn_mark_sweep` | `gc_block_churn base=0 peak=7200000 low=2400000 dropped=298 released=597 total=180000000` |
| 同上 | `churn_nursery8` | `... peak=12000000 ... dropped=149 released=595 ...` |
| `gc/gc_promoted_blocks.cml` | `promoted_fvm` / `promoted_steps` | `gc_promoted_blocks base=0 peak=33554432 low=1048576 released=272 / 578 total=39321600 / 78643200` |
| 同上 | `promoted_floor` | `... peak=41943040 ... released=275 total=39321600` |
| `gc/gc_block_views.cml` | `views_once` | `gc_block_views peak=6200016 total=4000000 keep=750000 750000` |
| `gc/gc_block_adopted.cml` | `adopted_block` | `gc_block_adopted len=450000 total=120000 bytes=8388608` |
| `gc/gc_training_peak.cml` | `training_400` / `training_800` | `gc_training_peak base=2117768 peak=5886088 low=2175112 released=2685 / 5553 loss=0.003465735902799656 / 0.001732867951399828` |

**判定**：15 条 stdout 逐字相同；15 条 `[camel] blocks: live=… bytes=… peak=… created=… freed=…`
逐字相同；15 条 `EXIT: 0` 相同。stderr 里只有四个挂钟字段（`minor_pause_ms`、`minor_pause_max_ms`、
`major_pause_ms`、`major_pause_max_ms`）在两跑之间不同（如 `0.19` vs `0.20`）；把这四个字段归一后，
**188 行原文的整体差异为 0 行**。gc 计数器（`major`/`requested`/`minor`/`moved`/`promoted`/
`elder_block_live_mb` 等）全部逐字相同。

**结论**：(a) 对那 6 条 slow gc 用例的读数**没有可观测影响**——这次是读数，不再是源读排除。
（此前"它们没有循环所以到不了"的判断与读数一致，但当时只有判断。）

**命令**：`camel-remote.ps1 -Path <树> -Plan test/plans/feat/mm/gc_pacing.plan.toml -Tier slow -Jobs 4 -NoGpuWatch -NoBuild`，
两侧各一次；手跑用 plan 里的 `args`，脚本与原文（`gc6-run.sh`、`gc6-after.txt`、`gc6-before.txt`）在
宿主 `/tmp` 与 `D:\Temp\rq2`，不在树里。
