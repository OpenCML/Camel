# 2026-12-02 夜班记录：四辆车上尖、五处翻案、一整簇 JIT 崩溃

本页记这一班**发生了什么、以什么读数收尾、哪些还不能引用**。逐项证据页在
`internal/reports/2026-12-02-*.cn.md`（本页给判词与指针）。

**上一版（00:00 版）整篇存档**：`internal/reports/2026-12-02-overnight-0000.cn.md`
（冻结前十项缺陷、SSA、21:00–23:50 的批次记录都在那里）。

## 0. 一句话

**尖从 `61b20a1880` 走到 `8f124a6a84`**（文档合并；代码尖 `2d002bbb7a`），**车 12、13、10、14 落地**，
车 15–19 在队里；**整层读数（`tier all`、`b2659bd964`）出现 28 条新增红，其中 25 条是 JIT 的
`SIGSEGV`**——本班头号问题，已定性到**一笔**（`2b789d691c`）；**五处此前的判断被读数推翻**
（`fold` 的 worklist 假设、`each` 的尾调用假设、`nvm` 列的 2.1×、`cpp` 列"后端不支持"、`startup-reading.mjs` 的量具）；
一处我的操作失误（文档提交落到残留 `tmp` 枝上，已复原、无内容丢失）。

## 1. 合进 integration 的车

| # | 枝 | 内容 | 合并提交 / 尖 |
|---|---|---|---|
| 12 | `builder-call-comment`（`-v2`，压成一笔） | 调用的两个问题保两个名字；去掉带日期的评审页引用 | `5cf05a7172` |
| 13 | `concurrency-race-fastest` | 纯递归臂的足迹 = 空集 ⇒ `fib` 的 race 保住 `EACH[fastest]`；函数值调用回退并具名告警 | `1f5dba42f4` / `1f9ee79121` |
| 10 | `cc-eval-startup-parsefix` | 启动量具的模板能解析（`loop` 计数循环）；金表行由 `no` 改为 `ok` | `1a7fd14ab9` / `53adf1758d` |
| 14 | `each-body-void-diag` | 体内无返回值成为具名诊断，不再中止编译器 | `0093cfd6ff` / `2d002bbb7a` |

**队列**：15 `fold-worklist` → 16 `cc-eqsat-b1`（`cf5030733c`）→ 17 `cc-runtime-cost`（`df8e7cd817`）
→ 18 `loop-without-state`（`6e59a5c4c4`）→ 19 `cc-eval-readings-startup-definition`（`a4c8e15dcf`）。

## 2. 整层读数：25 条 JIT `SIGSEGV` 已定性到一笔

`tier all` / `-Backends all` / `-Jobs 8` / 尖 `b2659bd964`：

```
[SUMMARY] total: 16575, pass: 16327, fail: 45, skip: 166, known failures: 37, killed by a signal: 26
[load] 16.02 → 23.32 (1m) ⇒ 时长不可引
```

- **甲 新增 28**：**JIT 崩溃簇 14**（`compile.generics` 的 `pipeline.{jit,inline_jit}` +
  `linear.jit_framed` 的 `framed.faults.{isolated,index,rem,div}.{jit,inline_jit}`、`depth.jit`、`compiled`，
  **全部 `expected exit 0, got signal SIGSEGV (rc=139)`**）+ **poison 镜像 11**（`gc_poison_sweep` 下同一批）
  + **目录册 2** + **账本 1**。
- **乙 转绿 10**：`ref.foreach_gives_back.*` 4、`closure_capture_gives_its_box_back.*` 4、
  `plan_refs.closure_holder`、`ref_handle_capture.runs`。**丙 仍在 17**。
- **定性三条证据**：① 串行 `-Jobs 1` 同二进制仍 `rc=139`（`stderr` 0 字节）⇒ 不是并发/环境；
  ② `git bisect` 6 步 ⇒ **`2b789d691c` first bad**；③ **单笔 revert 后三条代表例全 `PASS`**
  （`pipeline.jit 31.83 ms`、`pipeline.inline_jit 31.35 ms`、`framed.faults.compiled 74.35 ms`）。
- **根因**：该笔把 `:struct/len_arr` 提成 **LEN 指令**（8 文件 +100/−21），**JIT 侧没接住新指令的
  寄存器/栈形状** ⇒ 任何走到数组 `len` 的 JIT 程序崩。**与 loop 无关**（独立证据一致）。
- **处置**：给修 90 分钟时间盒（修 JIT 侧、不撤优化），**07:20 修不好就 `revert -m 1 88949010c6`**。

## 3. 五处翻案（读数推翻了判断）

1. **`fold` 的 worklist 不会赢**：四条假设全被否掉——`users()` 单次 0.23 s（0.17%）、轮数四档恒 2、
   `is_written_slot` 已在尖、`flatten`/`unique` 0.11 s（对 131.6 s 差 ~1200×）。剩唯一自洽解释是
   **读写交替的交互项**（`replace` 让草稿读者视图失效）。**3.14× 为最终读数、2.5× 压不过**；
   worklist 版不进合并队列。
2. **`each` 不分块不是"尾调用"**：`taskflow.cpp:781-783`、`:807-813` 的限制确实存在，但对
   `each for x in xs do f(x)` **不触发**（四种形状全 `blocks=1`，真分了 32 块）。真因是 `obstacleOf`：
   图里有 EACH ⇒ `buildStructuredPlan` 抛 `it has a loop` ⇒ `structured=false` ⇒ 作用域检查整段跳过
   ⇒ `obstacle` 空 ⇒ `runs as bytecode` ⇒ EACH 到不了 `runEachInBlocks`。修法已批（最小改动，
   不是"每轮自己的帧"）。
3. **`nvm` 列的 2.1× 不存在**：A 类八格 `nvm_s/nvm_opt` = 0.944 / 1.195 / 0.983 / **1.444**；
   且 opt 格是**预算受限的 opt**（`OptimizationStoppedShort`、`growth_budget 4096`、非不动点）
   ⇒ 这个比值**不是"opt 的收益"**。
4. **`cpp` 列一直空不是"后端不支持"**：`size-sweep.mjs` 三处驱动 bug（缺 `-I include`、链接库名不分平台、
   `size` 没在运行期传）修好后 cpp 四格全 `ok`、输出随 size 从 15 变 239。
5. **`startup-reading.mjs` 量出物理上不可能的数**：`b1/fvm/opt=1` 报 1381.2 ms，而同一程序 size=500 的
   **整进程墙钟只有 1289–1294 ms**（段比进程长）：相位递归求和 + 把 `pass/std::run`（执行）算进启动。已派修。

## 4. 窗口读数

- **merge_sort（`b2659bd964`，23 min）**：8e6 `T_S/T_1` = **0.321×（并行净亏 3.1×）**、1e8 = **3.478×**；
  `[prl] offered=0 taken=0 inlined=0` + `5 tasks`（两档逐字相同）⇒ **卡在归并本身串行，不是 ceiling**；
  `data_digest` 每档唯一。**决策者口径：不接受改写成 3.478× 了事**，三路已派。
- **`nvm` 单格**：`std::nvm` = **99.995%**（`a1 n=42` 260.3 s）⇒ **程序规模、非量具** ⇒ 降档
  （`a1 n=32`、`a3 n=12`）；`a3 n=12` probe 通过（11.95 s、`stdout 14200`、99.77%）。
- **段 5 A 类八格**（`reps=1`，2 min 02 s，integrity 全 ok、`rc` 全 0、stdout 全对）：见 §3 第 3 条；
  后两格线程 17.6/18.3 ⇒ **不是理想净窗**。
- **段 5 `b/c` 类八格：决定不做**（论文不必需；估时 b2 227 s、c4 429 s 等都要降档，降档后与 A 类
  不同批、不可比，**多一批不可比的行不如少一批**），标 `not_measured`。
- **`perf-e-size`**：三后端在 `n=64/1024` 上**分不开**（最小差 <1%）⇒ 不作"谁更快"的引用；
  PyTorch 慢约 7× **待同工作量核对**。

## 5. 不能引用的数

- 任何 `load > 8` 时的绝对秒数（整层读数、车 16 的 `-AsMerge` 都在构建机负载 16–34 上）。
- `fold` 的 423 与"423→456"（456 是函数口径，423 是块级含脚手架；**只能写 407→456**）。
- `nvm` 列与段 1 任何后端列的比值（降档行）；`nvm_s/nvm_opt` 当"opt 的收益"（预算受限）。
- merge_sort 的"5×"（未达）；`prl` 8e6 的并行收益（净亏）。
- 手写探针的叶子/合并两段（该探针在 `prl` 下完全不并行 ⇒ 分段不可比）。

## 6. 流程事故（都当场处理）

- **共用工作树**：一条车道把另一条的窗口树切到自己的枝并提交（已复原、枝保留）；另一次外来
  `camel.exe` 打断窗口 25 分钟。**工作树是资源，越界写一次就可能毁掉别人的一整个窗口。**
- **`pre-push` 逐笔扫新增行**：`jit-array-inline`、`pass-as-function`、`builder-call-comment` 三辆都是
  "先加带日期的句子、后一笔删" ⇒ **首笔永远过不去**。处置：`reset --soft` 压成一笔、树不变。
- **生成物缺口**：`merge-batch` 的 generated-files 那步**不含 `docs/diagnostics.md`**
  （`scripts/generated-files.json` 没列它）⇒ 改 `registry.tsv` 的车合批后它会红。已写进合并位步骤。
- **`paper-data` 清单是说明书**：车 16 查出四处"记录与现实不一致"；已形成**四查清单**
  （`must_be_written` 路径 / `status` 与驱动一致 / `notes`·`commands` 不描述旧方法 / 列与契约），
  记入 `cc-eval-readings`：**改完代码要回读清单**。

## 7. 这一班还欠什么

- **JIT 的修或撤**（07:20 时间盒）。
- **merge_sort 的修回**（三路读数未回）。
- **`each` 分块的修**（`obstacleOf` 一处；判据 = `fib` `-t 8` 取快臂 `987`）。
- **段 6 size-sweep / 段 4 commit cost / 段 7 rewrite-eqsat 计数列**：等窗；段 6 优先（论文要）。
- **`startup-reading.mjs` 的修** 与 `perf-startup` 两行同口径。