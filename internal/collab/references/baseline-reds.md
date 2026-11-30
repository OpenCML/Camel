# 基线红清单：没人认领的缺陷，不是"已知可接受"

口径（协调者 2026-11-27 定，`lane-editview-commit` 交回时写入）：
- 基线红 = 在某个尖端上**已经红着**的用例。它们是**没人认领的缺陷**，不是"已接受的现状"。
- 任何"新增红 0"的读数，都只在**同一个尖端**上才成立（见 `pitfalls.md`「同一个绿还必须在同一个尖端上」）。
- 本页只做分组登记，供派卡时挑；分组来自各车道的逐名读数，附 `[provenance] tip`。

## `feat/opt` 9 条（`[provenance] tip d41b67101f` 内容对照，`371f202832` 上逐名相同）

| 组 | 用例 |
|---|---|
| 该做而拒了（3） | `loop_wait_after_inline.non_contiguous_loop.refused`、`loop_wait_after_inline.two_loops_interleaved.refused`、`commit_refusal.loop_body_read` |
| 顺序/纯度（1） | `order_edge_on_a_pure_node_is_refused` |
| 常量折叠诊断（1） | `fold_cast.failing_fails_at_run_time` |
| writing/fusion（2） | `opt.writings.greedy_fusion_reads_no_writing`、`opt.writings.two_effects_wall_clock` |
| 环境/数据（2） | `progen_seed_4`、`nn.mnist` —— **这两条要单独确认原因，不许默认忽略** |

## `feat/compile` 16 条（同上两个尖端，逐名相同，`known failures: 3`）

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
