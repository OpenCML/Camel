# 一次 prune 到底在花什么：106 个目录、1036 ms 的解析，与一个 2 ms 的替代

车道 `lane-backend-speed`，工作树 `D:\Projects\Camel-wt\backend-speed`，宿主 `88zjwei`，树尖
`2d0af04d0a`，量于 2026-11-29 18:05–18:15（`[load]` 23–55 且从不静）。**只读**：没有改
`test/tools/runner-output.mjs`、没有改 `RUN_DIRS_KEPT`、没有删任何结果目录。

上一页（[`2026-11-29-the-cost-that-grows-by-itself.cn.md`](2026-11-29-the-cost-that-grows-by-itself.cn.md)）
量的是**这条成本曲线有多陡**（76 ms/目录、+2.8 s/天）。这一页量的是**它由哪一步构成，以及那一步
能不能换掉**：结论是**能**，换法把 **1036 ms 压到 2 ms，并且保留判定逐位不变**。

## 一、现状：保留判定读什么、按什么次序

`test/tools/runner-output.mjs` 的 `pruneRunnerOutput`，先 `readdir(logRoot)` 收全部目录，每个取
`runPidOf`（名字 `^\d{8}_\d{6}_(\d+)$` 里的 pid，否则读 `run.json` 的 pid）与 `modifiedMs`
（目录 mtime；`:178` 的注释明确"newest"指**最近写入**而非最近启动），然后
`candidates.sort((lhs, rhs) => rhs.modified - lhs.modified)` 从新到旧扫。

判定按这个次序**短路**（`:263-286`，原文行号）：

```
index < keep (RUN_DIRS_KEPT = 20)        → 保留
candidate.pid === null（不是运行器写的）  → 保留（记 foreign，不删别人的目录）
isAlive(candidate.pid)                   → 保留（记 live，正在跑的那次不删）
failuresRecorded(candidate.full) > 0     → 保留（记 failed）   ← 今天 88 个走这里
否则 remove(full)                        → 删（先 treeCost 走一遍整棵子树记 entries/bytes，再 rm）
```

`failuresRecorded`（`:213-222`）就是那一步：

```js
const summary = JSON.parse(fs.readFileSync(path.join(runDir, 'summary.json'), 'utf8'))
const count = summary?.summary?.fail
return Number.isFinite(count) ? count : 0
```

**它读整份文件，只为了取一个整数。** 而且它只对"超出最新 20 个、且不 live、不 foreign"的目录调用
——今天 106 个目录里有 88 个走到它。

## 二、成本的分母：为什么 88 个目录要 1 秒

```
test/results/log：**106 个目录**（绿 18 / 红 88）
文件与目录：      **770,924 个文件 / 177,002 个目录**
du -sb（表观）：  **1741 MB**      du -sh（占块）：**3.4 GB**
                    （差在块开销：77 万个文件 × 4 KB ≈ 3 GB，所以这棵树"数文件"比"数字节"更能说明大小）
红目录平均：      **12 MB**       绿目录平均：**0 MB**（绿的是嵌套小运行，几个文件）
今天一天：        41 个目录，**212 MB**
```

红目录平均 12 MB，是因为它们大多是整层 `smoke + feat` 的 gate 跑（一次 200 MB 的那种），而这
88 个红目录合计约 **1 GB 的 `summary.json` 骨架**——`failuresRecorded` 每个都要 `JSON.parse`
一遍。**这就是"只对 88 个目录调用，却仍要 1 s"的全部原因。**

## 三、关键对照：红不红，目录结构里已经写着

每测一条记录写进 `<run>/<status>/<plan>/<test>/`（`run-tests.mjs#logPathOf`），所以**红运行必有
`fail/` 子目录**。对今天的 106 个目录逐个验：

```
绿 18 个：**0/18 有 fail/ 子目录**（顶层只有 pass, run.json, summary.json, transcript.txt）
红 88 个：**88/88 有 fail/**（fail, pass, run.json, summary.json, transcript.txt, xfail）
```

**两种判法在这 106 个目录上给出同一个答案 88，代价差三个数量级：**

```
读 <dir>/fail 下条目数      →     2 ms
JSON.parse(<dir>/summary.json) → 1036 ms
```

⇒ **"这条运行红过"不需要读文件，问目录就行。** 这就是方案 2a 的地基：它不是"差不多一样"，
而是**在这棵树上的每一次判定都相同**。

（唯一的语义差异在**被 kill 的运行**：有 `summary.json` 才可能 `fail > 0`，而状态目录是与记录
同时写的；崩溃的运行两者都没有，旧判法给"不保留"，新判法也因没有 `fail/` 而给"不保留"。若一个
运行写了 `fail/` 却死在写 summary 之前，新判法会**更保守地保留**它——这方向是对的。）

## 四、三方案表

| | 方案 1：验龄不验色 | **方案 2a：验目录不验文件** | 方案 2b：旁挂 `verdict.json` | 方案 2c：给 `summary.json` 减肥 | 方案 3：分层归档 |
|---|---|---|---|---|---|
| 做法 | 最新 20 个不分红绿；红要留就按天数 | `failuresRecorded` 改看 `<dir>/fail` 是否非空 | 写 run 时写 `{"fail":N}`，prune 读它 | `test_timings` 移出 `summary.json` | 超 N 天的目录**移动**到 `test/results/log-archive/` |
| 每次启动 | 1036 → ~2 ms | **1036 → 2 ms（实测）** | 1036 → ~10 ms | 244 MB → 几 MB | 1036 → ~2 ms（不扫归档） |
| 整条用例（6 次启动） | ~10 s → ~3 s | **~10 s → ~3 s（省 6.2–7.6 s）** | 同上，但**旧目录要先回退全读**（今天 106 个全回退 ⇒ 第一次不省） | 同量级，且所有读 summary 的人受益 | 同量级 |
| 代价 | **删掉被文档引用的红目录**：**13 个 run id** 被入库页引用（`20261124_044813_2404244`、`20261112_145724_34504` 等），**全都比最新 20 个老，今天只靠"红"活着**；也推翻 `:184` 那条 2026-11-02 立的规则 | **改 1 个函数 + `retention.mjs` fixture 补一个 `fail/` 目录**（今天它只写 `summary.json`）；把不变量写进注释 | 改两处写侧 + 旧目录回退 + 迁移策略 | 改 `scripts/promote.mjs`、`scripts/merge-batch.mjs` 的取数路径（都靠 `summary.json` 的 `test_timings`，`-FetchFile summary.json`）⇒ 风险最大 | **断 13 处引用**；归档**本身无界**（`scripts/clean.js` 只清 `LOG_DIR`）；成本只是被挪到磁盘 |

**明确不该做的三条**：

1. **直接删失败目录**（或把 `keep` 调到低于 20）：那就是 `:184` 要防的 2026-11-02 事故，且 13 处
   入库引用会失去证据。
2. **只抬 `timeout_ms`**：把一条单调上升的曲线当常数（+2.8 s/天、磁盘 +212 MB/天）。
3. **清空 `test/results/log` "看看就好"**：今晚有几个人正引用那几个 run。

## 五、每个方案怎么验

- **2a**：①`tools.retention` 那一组绿；②真实结果根下整条 `plan_launch.probe_and_selection`
  **≤ 3 s**（下界 = 空结果根 2.53 / 2.75 s，今天 10.06 / 10.41 s）；③**见第七节**——收据里的
  数字必须不变。
- **1**：收据里 `failed` 应从 88 变 0（或按天数），**同时**用 `git grep -c 'test/results/log/2'`
  那 13 处当反证：它们会失去落点 ⇒ 这是代价，不是收益。
- **2b**：同上，外加"旧目录第一次运行不省"的读数（今天 106 个目录全走回退）。
- **2c**：`merge-batch` / `promote` 的取数用例绿，且 `summary.json` 从 244 MB 降到个位数 MB。
- **3**：整条用例 ≤3 s，但拿 13 处引用当反证——归档后那些路径打不开。

## 六、推荐顺序

**2a → 1（按天保留红目录）→ 2c（缓做）；3 不做。**

2a 先做，因为它是三者里唯一**"收益最大、语义偏差为零、改动面最小"**的：一个函数 + 两行 fixture。
而且它**顺手解掉 1 的前提**——颜色判定变免费之后，"失败目录按天数保留"（1 的本意，也是这条曲线的
磁盘界）就不再需要读任何文件。**2c 是减肥，不是止血**：它让所有读 `summary.json` 的人受益，但
要动取数路径，放在 2a 之后。

## 七、"只换了读法"的判据（比"更快了"有力）

`formatRetention`（`runner-output.mjs:320-332`）会打这一行：

```
run dirs: N scanned, M removed (X MB, Y entries), K kept of the newest 20,
          … , ${runs.failed} kept because they recorded failures …
```

⇒ **改前 `failed = 88`、改后仍 `failed = 88`，且 `removed` 与 `entries_removed` 都不变，才叫
"只换了读法"。** 只看"变快了"不算数：一个把红目录误删的实现也会变快。

## 八、什么会反驳这一页

- **若红目录不一定有 `fail/`**：2a 的判据会漏。实测 **88/88 有**、绿 **0/18 有**，两种判法答案
  同为 88。
- **若读 `fail/` 很贵**（红目录的 `fail/` 下上万文件）：那是**一次** `readdir`、不是递归。实测 106
  个目录 **2 ms**。若要求"非空"精确，用 `readdir(...).length > 0`，**不要**用 `treeCost`。
- **若改后仍回不到 3 s**：说明剩余成本不在 prune 里——空结果根 2.53 s 就是这条用例的下界读数，
  那时要另找。

## 九、什么时候重读这一页

- 有人提议**抬 `timeout_ms`**：先看上一页的斜率（76 ms/目录）与这一页的下界（2.53 s）。
- 有人动手改 prune：这一页第七节就是验收口径。
- `test/results/log` 的目录数再上一个量级（例如 300）：第三、四节的相对量会变，但结论不会——
  `fail/` 的判定仍是 O(1) 每次，而解析仍是 O(文件大小) 每次。