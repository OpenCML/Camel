# 窗口读数 · 段 4：`e8-commit-cost` —— 一次小编辑的提交代价（`100..100000`，两 tier，`reps=5`）

> ## 零、未核的先决条件（读这张表之前必须先读这一节）
> **这 8 行是原始数，不是结论文。** 决策者明确要求"先核 `--commit-check all` 真生效、再出这组数"，而**"生效"今天尚未核实**：
>
> 1. **`tiered` 与 `all` 在 10²–10⁵ 上无分离**（差值 −0.7 % ~ −2.8 %、无单调趋势）⇒ **今天不能说"`all` 更贵"**，也不能说"`all` 没用"。
> 2. **`cost` 本身也不随规模涨**（0.299–0.313 ms 平线），而 `a_median` 涨 14 %、`b_median` 从 37 µs 涨到 76–83 µs ⇒ **`cost = A − B` 把两侧共同的开销减掉了、只留下常数**。
> 3. **`all` 是否真的检查了"程序里所有已提交的图"，尚未核实**——需要一个"**每次提交实际检查了几张图**"的计数，且**程序内的 `commit` 也要核**。在这个计数到手之前：**"`all` 不涨" ≠ "`all` 没生效"**，这是两个结论，一个要读数、一个要探针。
>
> **本页不做的事**：① 不自加打印去核那个计数（那是 `lane-editview-a` 的 D-1202-010 ②，属 `cc-eval-readings`）；② 不把"`all` 不涨"写成"`all` 没生效"；③ 不把下面任何一行推广成"提交代价与程序规模无关"。

**读数先说（照实记，不替它圆）**：**`tiered` 与 `all` 这四个规模上没有分离**（差值 −0.7 % ~ −2.8 %、无单调趋势）；**`cost` 本身也不随规模涨**，0.299–0.313 ms 一条平线。而**整段墙钟确实随规模涨**（0.06 → 4.39 s）：涨在 `A`/`B` 两侧共同的"开草稿 + 做编辑"上，不在"提交自己多出来的那一份"上。决策者曾指出"`all` 应当随规模涨"，**读数不涨就是这两条路径在 e8 上没有分离**——这一句进论文，不写成"量具正常"；**是否"没生效"要探针，见 §零**。

- 执行：`lane-editview-commit`；窗口：**2026-12-02 06:24:23 → 06:24:37**（40 run，14 秒 + 生成，全程唯一 `camel.exe`）
- 起跑三核：`camel 0`、`_Total 12.3 %`、`tree 0e32202727`、`status 0 行`；收工 `camel 0`；收工后 `_Total` 三采样 25.0 / 16.7 / 8.9 %
- **provenance**
  - `# tree 0e32202727057cc1a68fc3a601f3895aa87c06b3 | worktree head at start 0e32202727057cc1a68fc3a601f3895aa87c06b3 | status 0 line(s)`
  - `# binary artefact snapshot camel.exe sha256_16 243c52618bbb34f8 | builtAt 2026/12/1 18:22:18 | revision 0e3220272705… | dirty False`
  - `# mirror: e8-commit-cost.mjs from origin/integration blob 926120f75b56947f6c399592851a2ed45fedda4f, patched in the mirror with the load gauge left blank (mirror sha256_16 75d6ad0def805057); e8-commit-gen.mjs blob d51b8a1cf0915397b13fd599bef8d7511ce470a6 unmodified (sha256_16 8dfd77429442d980); the tree files are untouched`
  - `# tree version of the same files: the load gauge is unified to an empty column on branch lane/cc-eval-readings-load-gauge @ cfe9b2d5a9 (build-host smoke already green, not a timing reading); the readings below are the patched mirror`
  - `# the driver passes --nodes / --reps / --out to the generator and no --per-fn; the generator defaults to perFn 500, so 100000 spreads over 200 functions (the shape its own header says works); the 10^5 single-function abort is not reachable this way`
- 命令（原样）：
  ```
  node D:\Temp\2026-12-02-window\commit\benchmarks\cc\paper-data\e8-commit-cost.mjs \
    --sizes 100,1000,10000,100000 --reps 5 \
    --camel D:\Temp\2026-12-02-window\camel-home\bin\camel.exe \
    --out D:\Temp\2026-12-02-window\commit\e8-cost-batch1.csv
  ```
- 原始产物：`D:\Temp\2026-12-02-window\commit\{e8-cost-batch1.csv, e8-cost-batch1.log}`

## 一、读数（9 列，`reps=5`，**全部 `ok`**）
| size | tier | `a_median_ns` | `b_median_ns` | `cost_ns` | `wall_s` | `load_pct` |
|---|---|---|---|---|---|---|
| 100 | tiered | 339,100 | 36,950 | 302,150 | 0.06 | 空 |
| 100 | all | 336,500 | 37,550 | 298,950 | 0.05 | 空 |
| 1,000 | tiered | 353,850 | 40,850 | 313,000 | 0.08 | 空 |
| 1,000 | all | 343,100 | 38,750 | 304,350 | 0.08 | 空 |
| 10,000 | tiered | 345,450 | 40,650 | 304,800 | 0.33 | 空 |
| 10,000 | all | 343,050 | 40,400 | 302,650 | 0.32 | 空 |
| 100,000 | tiered | 387,150 | 76,100 | 311,050 | 4.39 | 空 |
| 100,000 | all | 385,750 | 83,150 | 302,600 | 4.33 | 空 |

- `A` = open → edit → commit 的 span；`B` = open → edit → abandon 的 span；`cost = A − B`（两者的中位数之差）；`reps=5` 是 span 条数，中位数按**去掉首次**后的 4 条算（首次付代码与缓存）。
- `load_pct` 空：镜像按裁定删掉 WMI 量具（每 run 一次 `powershell` + `Get-CimInstance`，正是把干净窗口量成 66 %/94 % 的那个），**由 gate 记录**（见页头三采样）。

## 二、两 tier 与规模：四个规模都没有分离
- `tiered` 的 `cost`：302,150 / 313,000 / 304,800 / 311,050 ns；`all`：298,950 / 304,350 / 302,650 / 302,600 ns。
- **差**：−1.1 % / −2.8 % / −0.7 % / −2.7 %（`all` 略低，方向不一致、无单调趋势）。
- **`cost` 不随规模涨**：100 → 10⁵ 之间最大/最小 ≈ 1.05×。
- 同时 `a_median` 从 339 µs 涨到 387 µs（+14 %）、`b_median` 从 37 µs 涨到 76–83 µs（**+106 %**），`wall_s` 0.06 → 4.39 s。
- ⇒ **`cost = A − B` 减掉了"随规模涨的那部分"**：开草稿、做编辑在两个 span 里都有，差额只留下"检查 + 编码提交"这一份**常数**（≈0.30 ms）。**这条是 e8 上的事实，不推广成"提交代价与程序规模无关"的普遍结论。**

## 三、这一段怎么引
1. **可引**：`cost` 在这四个规模上是一条 ≈0.30 ms 的平线；`tiered` 与 `all` 未分离；整段墙钟随规模涨（0.06 → 4.39 s）。
2. **不可引**：不作"提交代价与规模无关"的普遍结论（只有一个程序、四个规模）；不与绑核段的读数相除（本驱动**不绑核、不设 `-t`**）；`all` 与 `tiered` 的"差"不作"多检查更贵"的证据（差值是负的且无趋势）。
3. **未测**：`1000000` 单排、**本批不含**（`100..100000` 四档；10⁶ 按负责人裁定另找窗）。**不把 10⁶ 的估算值填进表。**
4. **树版 smoke**（构建机、`cfe9b2d5a9`、驱动能否跑）**不是计时读数**，不与本页数字混排。

## 四、驱动与量具的事实（本段相关）
| # | 事实 | 状态 |
|---|---|---|
| 1 | `e8-commit-cost.mjs` 的 `load_pct` 用 `Win32_Processor` WMI 口径（每 run 一次 PowerShell） | **镜像已留空**（`return ''`，与树 `cfe9b2d5a9` 同口径）；树版已统一，**本页是镜像版读数** |
| 2 | 驱动不传 `--per-fn`，生成器默认 500 ⇒ 10⁵ 摊 200 个函数（不会撞单函数 abort） | 读原文确认，页头写下 |
| 3 | 驱动非 `ok` 时会把 stderr 最后两行打到 console（比 `size-sweep` 原版好） | 本批 0 个非 `ok`，未触发 |
| 4 | `cost` 列是"A 中位 − B 中位"，不是逐次配对差 | 读数口径，勿与"每次的差再取中位"混用 |