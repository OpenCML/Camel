# ② 运行期读数：开了几个 task graph、handoff 有没有发生、天花板是规则不是缺陷

本页只有读数与出处，不写方案。所有数字都要么来自**静窗**的工作站（`main/`、`diag/` 两次窗口），
要么来自**构建机的计数**（计数不是 timing 读数，可以在构建机上读；绝对秒数与 cpu/wall 一律不引）。

## 最要紧的一条（先读这句）

**把分裂开到最大（`std::prl fanout_all=true`），`[prl] offered/taken` 仍然是 `0/0`。**
⇒ `offered=0` 这个停顿**不是深度或天花板造成的**，是 handoff 那条路本身不启动；
⇒ "5× 要动归并本身能不能并行"这条结论**更硬**，放宽深度上限救不了它。

## 0. 出处

| 项 | 值 |
|---|---|
| 读数所用提交 | `b2659bd964acb14a166dffc9c163993ab5fe5da6`（当尖） |
| 工作站静窗二进制 | `out/latest/bin/camel.exe`，sha256(16) `40bd5a557f061c47`，built 2026-12-02T04:57:22，build-info `revision b2659bd964… dirty False` |
| 构建机计数用构建 | 同一提交自建：`out/latest/build-info.json: b2659bd964 (dirty: 2 file(s)), 1412 source files, fingerprint d8b53631a7a1`（dirty 2 = 两条未跟踪的探针计划） |
| 程序 | `test/cases/para/core/merge_sort.cml`（n=1e8/叶 1e6 写死）与 `benchmarks/parallel/cases/merge_sort_blocks_timed.cml` 的计时变体（8e6/叶 1e4，排序区间由程序自己 `now()` 框住，打乱在区间外） |
| 诊断开关 | `std::prl gc_stats=1 stats=true diag=true segments=true`（本页引的全部行都来自这一组开关的 stderr） |

## 1. 默认宽度：task graph 与 handoff 的三个计数

8e6（叶 1e4）与 1e8（叶 1e6）**逐字相同**，只有宽度改这些数：

| 宽度 | `run: task_graphs=` | `fork: calls/unbounded/idle/taken/busy` | `run: fork_ceiling= / task_graph_budget_left=` | `[prl] offered/taken/inlined` |
|---|---|---|---|---|
| 28 | 63 | 0/0/0/0/0 | 6 / 128 | 0/0/0 |
| 8 | 15 | 0/0/0/0/0 | 4 / 48 | 0/0/0 |
| 1 | 0 | 0/0/0/0/0 | 0 / 0 | 0/0/0 |

同一份 stderr 里还有：`[taskflow] bytecode: graphs=1 bytecodes=57 calls=1 interpreters=1`（三个宽度、两个尺寸都一样）。

**能站住的三条**：

1. `task_graph_budget_left` 打的是**满额**：128 / 48 / 0 = `workers×4+16`（`taskflow.cpp:1385` 写入），
   而 `takeTaskGraphBudget()`（`:637`）在全树**只有 `:1636` 一个消费者** ⇒ **fork 闸门的预算一次没被扣**。
2. `fork: calls=0 … taken=0 busy=0` 与 `[prl] offered=0` ⇒ **handoff 一次没发生**：不是"worker 闲着等不到活"，
   是**从来没有一次调用被交给别的线程的 fork**（`offered` 是 `[prl]` 自己那行的计数，`fork` 是 taskflow 那行的计数，两行同时为 0）。
3. 两个尺寸的计数完全相同 ⇒ 这些数**不随 n 变**。

**不能站住的一条（撤回）**：`task_graphs` **不是层数计数器**。它有两个递增点——
`taskflow.cpp:1693`（一个 scope 拆成一个 flow 时）与 `taskflow.cpp:3517`（操作者内部把元素切成 chunks 时提交的
`ELEMENT` helper flow）。63/15/0 恰好等于 2⁶−1/2⁴−1/2⁰−1，与 `fork_ceiling` 6/4/0 吻合得很好，但**这是相关，不是同一件事**：
本页**不**据此声明"嵌套层数 = 6/4/0"。层数在任何一行诊断里都没有打印。

## 2. `fanout_all=true`：把"深度上限"这件事关掉之后

`std::prl` 的 `fanout_all` 是**为读数而设的开关**，它旁路掉整个 fork 闸门（`runScope()` 里的
`(!fanOutAll_ && (forkLevel >= forkDepthCeiling_ || !takeTaskGraphBudget()))`）。8e6、构建机、只取计数：

| 宽度 | `task_graphs=` | `fork_ceiling=`（被旁路） | `task_graph_budget_left=` | `offered/taken` | exit |
|---|---|---|---|---|---|
| `-t 28` | **384** | 6 | 128 | **0/0** | 0 |
| `-t 8` | **384** | 4 | 48 | **0/0** | 0 |
| `-t 1` | **384** | 0 | 0 | **0/0** | 0 |

三条读数：

- **形状判据成立（仅 8e6 这一档；1e8 未测）**：384 > 默认的 63/15/0；而且**8e6 的三个宽度完全相等** ⇒ 这一档的计数从"机器决定"变成"程序决定"。**1e8 的 `fanout_all` 形状没测，不能替它说同样的话。**
- `budget_left` 仍是满额，因为 `!fanOutAll_ &&` 让闸门在 fanout_all 下**根本不去扣预算**——这是旁路，不是"没发生"。
- **`offered/taken` 在把分裂开到最大时仍然是 0/0** ⇒ **`offered=0` 不是深度或天花板造成的**，是 handoff 那条路本身不启动。
  （推论：放宽深度上限**不会**把 `offered` 从 0 抬起来。）

## 3. 天花板是**规则**，不是缺陷

`runScope()` 闸门上方的原文（`src/stdlib/std/prl/taskflow.cpp:1620-1631`）：

> A scope splits into task graphs only while its activation is still near the top of the split:
> deeper than the ceiling a task per level costs more than the level's own work, and a
> recursion that forked at every level of its own tree would run one task graph per node of it
> (design principles 3.6 and 9.10: a shape with nothing coarse left to split runs inline, and
> the same call is one activation on one thread, not a thread of its own). The run's budget is
> the same rule for the whole program: it is what keeps the count of task graphs a function of
> the machine rather than of n. `fanout_all` turns the rule off on purpose -- a reading that
> has to come from the program rather than from the rule -- so it splits at every level as it
> always did.

天花板由 `forkDepthCeiling_`（`taskflow.cpp:1365-1379`：`ceiling=2`，`for (lanes=2; lanes<workers; lanes<<=1) ++ceiling`）
给出 ⇒ 28→6、8→4、1→0；预算 `workers*4+16` ⇒ 128/48/0。

**冲突登记**（本车道不改规则）：判据要的"≥5× 吃满线程"与设计原则 **3.6 / 9.10**（"没有粗粒度的形状就地跑"、
"同一次调用是一个线程上的一次激活"）**互相顶**。要不要放宽是语言作者的规则问题；在作者定之前，唯一合法的实验形态
就是 `fanout_all=true` 这个为读数而设的开关。

## 4. 代价的量化（若作者允许放宽）

8e6 有 800 个叶子（叶 1e4）：

- 默认：提交 **63** 个 flow（机器决定，`-t 28` 时）；
- `fanout_all`：**384** 个 flow，**8e6 这一档三个宽度相等**——连 `-t 1` 也是 384 个，单线程也要建 384 个 flow 再一个个跑。（1e8 未见测。）

⇒ 放宽到"每层都分"的代价是**flow 数变成 n 的函数**（8e6 已 6.1×，1e8 会更大），单线程要多付全部构造成本。
是否值得，要在窗口里看 timing；本页只报形状。

## 5. 本页**没有**的读数（缺什么，为什么）

| 缺的读数 | 原因 | 补它要什么 |
|---|---|---|
| 嵌套层数（每层 fork 的深度） | 全树没有任何一行打印 `forkLevel`/`parentForkLevel`；`task_graphs` 是混合计数器（见 §1） | 加一处 `forkLevel` 直方图打印（本轮说好不动 `taskflow.cpp`） |
| 每个 worker 的忙/闲时间 | 全树没有 per-worker 行；`fork: idle=/busy=` 是 handoff 的聚合 | 加 per-worker 计数（同上），并**在工作站窗口**读 |
| cpu/wall | 构建机上读 cpu/wall 是 timing 读数（铁律 22 不许）；静窗那两次没采 | 工作站窗口 |
| 8e6 `-t 8` vs `-t 1`、1e8 `T_S/T_1 ≥ 5×`、`prl` 不慢于 `fvm` | 同上是 timing | 工作站窗口 |

## 6. 一句话

**默认宽度下 handoff 一次没发生、fork 记账一次没被扣、两个尺寸逐字相同；把深度上限关掉（`fanout_all=true`）
只让 flow 数从 63 变成与宽度无关的 384，`offered` 仍是 0 —— 深度不是停顿的原因，归并本身能不能并行才是。**