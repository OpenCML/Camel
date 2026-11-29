# 基线红清单：没人认领的缺陷，不是"已知可接受"

## 权威红表在哪（2026-11-30 补：这一句先看）

- **本目录没有红表**：`internal/collab/references/` 只有 md（本页、`pitfalls.md`、`workflows.md`、`dispatch.md`、`host-88.md`、`audit-by-content.md`），**没有 `promotion-90-reds.tsv` 这样的文件**。红表都在 **`internal/reports/`**，一行 `plan<TAB>case`（plan 写运行器原样的 id）。
- **一张表 = 一个尖 × 一层 × 一次运行**：文件名里带尖（如 `internal/reports/2026-11-29-full-layer-a8d6a3062994-reds.tsv`）；promotion 的那几张还配同名 `*.record.json`，里面写着它量的是哪个尖（`measured_tip` / `develop_after`）、表里有多少行（`red_table_rows`）、以及"下一次晋级对哪张表比"（`next_promotion_compares_against`）。**要今天的基线，打开今天那张表的 `record.json` 看它量的尖，别照文件名猜。**
- **树里现存的几张（都在 `internal/reports/`，行数按文件实际数）**：

| 表 | 行数 | 量的尖 / 性质 |
|---|---|---|
| `2026-11-29-full-layer-a8d6a3062994-reds.tsv` | 79 | 尖 `a8d6a3062994`，全层 |
| `2026-11-29-full-layer-9ac769731dc5-reds.tsv` | 68 | 尖 `9ac769731dc5`，全层 |
| `2026-11-29-position-drift-across-promotion-91.tsv` | 56 | promotion 91 前后**位移表**（不是某一尖的完整红表） |
| `2026-11-29-slow-layer-reds.tsv` / `-feat.tsv` | 13 / 138 | 慢层 |
| `2026-11-28-promotion-90-reds.tsv` | 129 个名字（表格 133 行） | 尖 `54039c1c0bf5`；其 `record.json` 的 `red_table_rows` 也是 129 |

- **一条还在口述、树里还没有表的（待落）**：协调者 2026-11-30 说的"今天快层 4 条红"是 `stated_mean_axis_answered_by_the_engine.nvm`、`transpose_loop_escape.two_values_of_two_kinds.nvm`、`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`editview.sec2_log`。**`internal/reports/` 里没有任何一张表与这四条一一对上**（这四条在最近两张全层表里都出现，但和很多别的名字一起），所以这里按口述记；等那一次运行的 `*-reds.tsv` 落进 `internal/reports/`，把这条换成指针。别把上面任何一张表当成"就这 4 条"。
- **下面两节是历史读数**：`feat/opt` 9 条与 `feat/compile` 16 条量在**尖 `d41b67101f`**（`371f202832` 上逐名相同）。**不要拿它当今天的基线**——它比今天的尖早得多，今天的红表是上表里最近的那一张。

## 判据：层基线是 (尖, 层) 的函数

同一个用例集在两个尖上条数不同，**是基线本身不同，不是回归**。今晚的实例：`feat/opt` 在三个尖上读出 **1501 / 1503 / 877** —— 三个尖三个数，跨尖比条数只会得出假红。

所以：
1. **按名字比**（差集），不比条数；
2. **同尖对跑**：要判"新增红"，得在同一个尖上跑两层再比（本枝合并后的尖跑一遍，与同尖的基线表比）；
3. 比之前先确认两张表各自量的是哪个尖（`record.json` 的 `measured_tip` / 文件名里的尖）。

口径（协调者 2026-11-27 定，`lane-editview-commit` 交回时写入）：
- 基线红 = 在某个尖端上**已经红着**的用例。它们是**没人认领的缺陷**，不是"已接受的现状"。
- 任何"新增红 0"的读数，都只在**同一个尖端**上才成立（见 `pitfalls.md`「同一个绿还必须在同一个尖端上」）。
- 本页只做分组登记，供派卡时挑；分组来自各车道的逐名读数，附 `[provenance] tip`。

## `feat/opt` 9 条 —— **历史读数，不是今天的基线**（`[provenance] tip d41b67101f` 内容对照，`371f202832` 上逐名相同）

| 组 | 用例 |
|---|---|
| 该做而拒了（3） | `loop_wait_after_inline.non_contiguous_loop.refused`、`loop_wait_after_inline.two_loops_interleaved.refused`、`commit_refusal.loop_body_read` |
| 顺序/纯度（1） | `order_edge_on_a_pure_node_is_refused` |
| 常量折叠诊断（1） | `fold_cast.failing_fails_at_run_time` |
| writing/fusion（2） | `opt.writings.greedy_fusion_reads_no_writing`、`opt.writings.two_effects_wall_clock` |
| 环境/数据（2） | `progen_seed_4`、`nn.mnist` —— **这两条要单独确认原因，不许默认忽略** |

## `feat/compile` 16 条 —— **历史读数，不是今天的基线**（同上两个尖端，逐名相同，`known failures: 3`）

| 组 | 用例 |
|---|---|
| `sync.*`（4） | 一组四条 |
| 单条（4） | `passes_never_run_json`、`stream.interval_loop_not_materialised`、`region_roots.writing_freedom_of_two_writes`、`cml_var_holding_a_lambda` |
| `transpose` 族（8，全 `.nvm`） | `transpose_loop_escape.*` 六条 + `transpose_runs_a_loop_rounds_backwards.nvm` + `stated_mean_axis_answered_by_the_engine.nvm` |

注：`transpose` 那 8 条即 `task-325`（C4 挡路的那条）要处理的对象。

## 命名口径

红表里写 `poison:<plan>:<case>`，磁盘上的用例名是 `poison_<plan>_<case>`。**条数对不上时先核这两套写法，别先怀疑回归。**
## 临时口径：`attempt.depth*.prl` / `attempt.compiled.prl` 的 SIGSEGV 间歇（2026-11-30 19:35，决策者 `D-1130-309` 定）

- **写法定死了：`SIGSEGV 间歇，归 prl-handoff`**。**不是** accepted、**不进**已接受现状。
- **到期**：`prl-handoff` 那一车落进 integration 起，**这条临时口径立刻撤销**；撤销后若再出现，按新红处理。
- 读数（`lane-backend-speed`，构建机 `-Plan test/plans/feat/consistency/attempt.plan.toml -Backends all -Tier all -Jobs 8`）：
  - `1ad9196154` **单独** 4 次：`attempt.depth.prl` SIGSEGV(rc=139)／绿／`attempt.depth.limit.prl` SIGSEGV／绿 ⇒ **1/4**
  - `1ad9196154` + `lane/iv-block-commit@68178d9c7c` 4 次：绿／绿／`attempt.depth.limit.prl` SIGSEGV／`attempt.compiled.prl` 红 ⇒ **2/4**（与单独档统计上分不开 ⇒ **`iv-block` 洗清**）
  - 崩点都在 128–135 ms、`stdout` 只到第 1 行；**诊断构建（`CAMEL_STACK_TRACE=ON`）4/4 全绿** ⇒ 时序一挪就不崩 ⇒ 判为**线程间数据竞争**，栈不可靠。
- **正在查**：`-fsanitize=thread` 独立构建（`lane-backend-speed`，决策者 `D-1130-309` ②）+ `ef38147064` 前后的二分（是否由 `16bf483346` 的 fork 记账三处修引入）。
- **处置**：出现即"记 flaky + 重跑那一页"（连崩两次才报），**不 revert、不判某辆车的新红**；晋级整层读到同样处理。
