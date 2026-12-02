# 两条 plan 抢同一输出路径：`backend_differential` 的 `--report`

**性质**：元层记录（只读材料 + 修法方向），未跟踪、未提交；不改任何 plan、不改断言。
**写于**：2026-12-02。**读数取自**：`D:\Projects\Camel`（`develop` 检出）上的文件原文；未运行任何东西。

## 一、哪两条 plan 抢哪条路径

| plan | id | 层/序 | 那个位置 |
| --- | --- | --- | --- |
| `test/plans/feat/linear/backend_differential.plan.toml:46` | `linear.backend_differential` | `tier = "slow"`, `order = 364` | `--report test/results/backend-differential/report.json` |
| `test/plans/perf/linear/backend_differential.plan.toml:15` | `perf.linear.backend_differential` | `tier = "slow"`, `order = 364` | `--report test/results/backend-differential/report.json` |

两条的 `[[tests]]` 同名 `backend_differential.tree`，同一 `case = "../../../tools/backend-differential.mjs"`、同一 `--camel ${camel} --self-test`，**只差 `--report` 之外没有别的差别**（perf 版第 7 行自述 "Moved from the functional plan unchanged"，另加 `cpu_budget_ms`/`timeout_ms`）。

工具侧：`test/tools/backend-differential.mjs:582 reportPath()` 把跑次 stamp 插在扩展名前（`report.json` → `report-<stamp>.json`），`:846-849` 再 `mkdirSync(dirname, {recursive:true})` + `writeFileSync`。所以两次运行**文件名**通常不同，但**目录与基名是同一个**，且 `[report]` 那行断言只钉前缀 `test/results/backend-differential/report-`。

## 二、判词原文

- `load_class.tree`：`[INFO] expected exit 0, got exit 1`（`internal/reports/2026-11-24-the-37-cases-that-exit-1-without-saying-why.cn.md:62`；同表 `...-the-base-fast-layer-reds.tsv:1301`）。
- `backend_differential.tree`：`expected exit 0, got exit 1 | stdout does not contain '[differential] '`（`internal/reports/2026-11-29-slow-layer-reds-feat.tsv:86`）。
- 同一件事的元层判词（11-30 那页量具读数）：
  > 判词：**单写固定路径今天是没问题的，但它依赖"只有一个测试写它"——这正是量具要留的余地。**
  > 它们都在忽略目录里（`tmp/`、`test/results/`），所以不脏树；但"同一台机器上的同一个位置"这件事没有变，一个早先运行留下的文件仍然可以替这一次作答。
  （`internal/reports/2026-11-30-load-class-what-the-classifier-can-and-cannot-see.cn.md:79-81`；同页 `:73` 就登记了 `test/plans/feat/linear/backend_differential.plan.toml:46 → test/results/backend-differential/report.json`。）

## 三、为什么这是"跑序决定通过"

1. 两条 plan 的条目**判定只看本条进程的 exit 与 stdout**（`expect_exit = 0`、`expect_stdout_contains` / `not_contains`），不比对文件；而它们**写的是同一个目录、同一个基名**。
2. 两条都在 `slow` 层、`order` 都是 `364`，`run-tests.mjs` 并行跑到这一族时**谁先启动由调度决定**：先到的一条建目录、落记录；后到的一条与之**共享基名**（同秒 stamp 会直接重名，不同秒也落在同一目录的同一族文件名里）。
3. 于是"绿"取决于**谁先跑**，不取决于代码：同一条 plan，先跑绿、后跑红；同一棵树上重复跑会换人红。这正是"**跑序决定通过**"——它让读数不可复现，比一条稳定的红更贵。
4. `${test_tmp}` 是 `run-tests.mjs` 给每个测试的**独立临时目录**，本来就是为了这种"两条测试要用同一个位置"的情形存在的。两条 plan 各写 `${test_tmp}/…`，路径就天然分开，跑序无关。

## 四、至少从 12-01 就在（不是某枝引入）

- `internal/collab/references/baseline-reds.md:105-109`：`feat/linear` 两条基线红，`[provenance] tip 41e5fcb805`，**2026-12-01 实测**，其中就有 `backend_differential.tree`（同尖对跑、`0.7–0.9 s` 两次），并注明"尖上就有、不是任何一枝引入的"。
- 更早：`load_class.tree` 在 11-24 的红表里已登记（`internal/reports/2026-11-24-promotion-2-reds.tsv:980`、`...promotion-3-reds.tsv:1025`、`...the-base-fast-layer-reds.tsv:1301`、`...2026-11-28-daily-all-reds.tsv:245`）。
- 结论：**≥ 12-01 就在**；这条不是这轮哪一枝带来的。

## 五、影响面

同一处根因（一条固定输出路径被两条 plan 写）解释 `load_class.tree` 这条量具红：

| 红 | 载体 | 说明 |
| --- | --- | --- |
| `load_class.tree` | `test/plans/feat/tools/load_class.plan.toml`（`check-load-class.mjs`） | 量具量到"固定位置被多重写"，`exit 1` |
| ~~`backend_differential.tree`~~ | 见下面的更正 | **不是**本页根因；12-02 复核后撤回 |

**更正（2026-12-02 09:15）**：本页初稿把 `backend_differential.tree` 也记成"两条同名条目共享 `--report` ⇒ 跑序决定绿"。**这个归属是错的**，据此撤回。复核读数：
`test/tools/backend-differential.mjs` 假定每条 test 都有 `test.case`，而 `test/plans/perf/merge_sort_pure.plan.toml`
（11-28 起就在尖上）的两条把程序写在 `args[0]`、**没有 `case`** ⇒ 工具在 `path.resolve(dir, undefined)` 抛
`TypeError [ERR_INVALID_ARG_TYPE]: The "paths[1]" argument must be of type string`，`[report]` 永远写不出来。
证据：**不跑任何 build** 的 `node test/tools/backend-differential.mjs --list` 在 `origin/integration` 尖
（`c086f55dbb`、`0f80fdc1ba` 两处）与那条枝上**同样崩**；两条计划各单跑都是 0.7–0.9 s 内 FAIL
（与 `internal/collab/references/baseline-reds.md:105-109` 记的"0.7–0.9 s 两次"一致）⇒ 它是**确定性崩溃**，
不是跑序。**§三 关于"跑序决定通过"的推理仍然成立**，但适用的对象是 `load_class.tree` 那条量具红，不是这条。
本页 §六 的修法方向（给 `perf` 计划自己的 `--report` 路径）仍然要做——它消掉的是 `load_class.tree`；
`backend_differential.tree` 的修法属于元层工具缺陷，另记。

（`var_pipelines` 那条红是另一处问题，不在本页范围。）

## 六、修法方向（只列方向，不动手，不指派人）

1. **每条 plan 写自己 `${test_tmp}` 下**：`--report ${test_tmp}/backend-differential/report.json`（两条各改一行 `args`，工具的 `reportPath()` 不动）。最小改动、语义不变，且与 `run-tests.mjs` 的"每测试独立临时目录"口径一致。
2. **或按计划名分子目录**：`--report test/results/backend-differential/<plan-id>/report.json`（`<plan-id>` 用 `linear.backend_differential` / `perf.linear.backend_differential`）。保留"跑完后能 `-FetchFile` 取回"的用法，但两条的目录天然分开。
3. 工具侧可选加固（不改也行）：`reportPath()` 已用 stamp 保证**文件不重名**，但**目录与基名共享**；若希望"同一条 plan 的两次跑也不互相代表"，可把 `--report` 的字面路径当作"目录 + 基名"两段分别显式化，或让工具拒绝覆盖已存在的目标文件（今天是 `writeFileSync` 直接写）。
4. **不要**用 known_fail / 放宽 `expect_*` 让这两条安静下来：判词本身说明它们量的是真问题（共享位置），压掉就把量具关了。

## 七、边界

- 本页只登记事实与修法方向；**没有**改 plan、没有改断言、没有跑任何测试、没有指定由谁修。
- 未跟踪、未提交（`git status` 里是 `??`）：入库与否由决策者定；若要入库，建议连同"哪一条红先消失"的复读一起入。
- 顺带记录：`internal/reports/2026-11-30-load-class-...cn.md:85-86` 已声明`check-load-class.mjs` 属元层、其 A/B 合并需决策者点头——本页与那条口径一致，不越过它。