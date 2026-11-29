# 零链折叠：训练步导出的 ONNX 图 6205 → 1251 节点，输出逐字节不变

**性质**：代码改动 + 读数（载体枝 `lane/order-bearing-terms`，构建主机 `88zjwei`，`Jobs 1`）。改的是 `src/stdlib/onnx/`，未改语义规则、未改 `rules.cml`、未动 `pullback`。
**一句话**：训练步导出里每个参数的更新是一条「`+0.0` 加数 × 80 + 一个真加数」的折链，本页记下把它折成 `Add(+0.0, 真加数)` 之后的前后读数，以及"输出逐字节相同"的证据。

## 一、改在哪一层，为什么

导出的 ONNX 图在 10-24 是 1125 个节点，现在是 6205 个。多出来的部分是 `tensor:zeros_like` 的落地：`lowering_grad.cpp#fillLike` 把标量 `0.0` `Expand` 到参数形状，`grad` 的累加把它和真加数一层层加起来。`x + 0.0` 在浮点上**不是**恒等式（`-0.0 + 0.0` 是 `+0.0`，`rules.cml#array_add_neg_zero` 写着这一条），所以不能笼统地删 `Add`。

折叠放在 **emitter 层**（`Emitter::node`），不是 IR 层：判据是「整条数据流链只有一个非零加数」，这是整条链的性质，重写模式表达不了；IR 层要动 draft/GC 那套机制，量级在 600–1000 行。emitter 层只需要在发射时记住每个值的三态：

| 状态 | 含义 | 怎么得到 |
|---|---|---|
| `KZero` | 值是结构性的 `+0.0` | `Expand`，且它的 data 操作数是 rank-0、全部字节为 0 的初始化器（`-0.0` 有符号位，字节不全为零，天然排除） |
| `KNotNegZero` | 可证不是 `-0.0` | `x + +0.0`（对任何 `x`）；以及任何有一个 `KZero`/`KNotNegZero` 操作数的和（和的符号位只在两个操作数都是 `-0.0` 时才为 `-0.0`） |
| `KUnknown` | 可能是 `-0.0` | 其余 |

只折三种：`Z+Z`（`+0.0 + +0.0` 是 `+0.0`，取任一操作数）、`S+Z`、`Z+S`（`x + +0.0` 在 `x ≠ -0.0` 时逐位等于 `x`）。`Z+U`/`U+Z` **保留**——它把 `-0.0` 归一成 `+0.0`，删了会改值；≥2 个非零加数的链一律不动。

> 判据今天等价于 `tensor:zeros_like` 的落地，但**不是定义性等价**：`fillLike` 目前只有 `zeros_like` 这一个来源；若它有了第二个来源，这条判据要重审。注释里写着这一句。

## 二、三组前后数

| | 折前 | 折后 |
|---|---|---|
| 节点 | 6205 | **1251** |
| `Add` | 5153 | **202** |
| `Expand` | 24 | 24（不变） |
| 初始化器 | 47 | 47（不变） |
| 图输入 / 输出 | 123 / 123 | 123 / 123 |
| `Add` 链最长 | 81 | **2** |
| 长度≥2 的 `Add` 链 | 47 | 8 |
| 文件字节 | 323935 | **83141**（3.9 倍小） |

折前那份是折前树（`7214ba8caa`，只有探针打印、无折叠）用同一条命令导出的 `/tmp/p_operands.onnx`；折后是 `1c39b9b0c0` 树的 `/tmp/p_fold.onnx` 与 `/tmp/p_fold3.onnx`。

**仪器命令**（构建主机上）：

```bash
T=/home/zjwei/camel-work/jgir-accesses; W=/home/zjwei/camel-work/merge-seat-1/benchmarks/artifacts/resnetbn
export CAMEL_HOME=$T/out/latest PATH=$T/out/latest/bin:$PATH CAMEL_PACKAGES=$T/benchmarks/common
export CAMEL_BENCH_WEIGHTS=$W/weights CAMEL_BENCH_INPUT=$W/input.npy CAMEL_BENCH_THREADS=4
export CAMEL_BENCH_WORKLOAD=train_export CAMEL_BENCH_EXPORT=/tmp/p_fold.onnx
./out/latest/bin/camel --spaces graph_mb=512 benchmarks/resnetbn/model.cml

# 计数（onnx 1.23.1）
/home/zjwei/camel-eval/venv-bench/bin/python - <<'PY'
import onnx, collections
m = onnx.load("/tmp/p_fold.onnx"); g = m.graph
ops = collections.Counter(n.op_type for n in g.node)
print(len(g.node), ops["Add"], ops["Expand"], len(g.initializer), len(g.input))
PY
```

`--spaces graph_mb=512` 是必须的：默认 256 MB 下这个训练步在 `std::run` 编码 `grad(loss)` 时就内存耗尽（见 §六）。

## 三、输出逐字节相同（折前 vs 折后，各导一次再用 ORT 比）

两个模型各 123 个输入、123 个输出，用同一份输入跑：

- seed 7，标准正态输入：**123/123 个输出 `tobytes()` 完全相同**，`differing 0`，`worst_abs_diff 0.0`。
- seed 11，并把输入里 `> 0.9` 的元素改成 `-0.0`（把最可能翻车的地方先压住）：**123/123 仍完全相同**，`differing 0`。

ORT 设置：onnxruntime 1.23.2，`SessionOptions.graph_optimization_level = ORT_DISABLE_ALL`（不让 ORT 自己再做一遍图优化，比的才是图本身），`providers=["CPUExecutionProvider"]`，比较方式是 `np.asarray(a).tobytes() == np.asarray(b).tobytes()`（逐位，能看见 `-0.0` 与 `+0.0` 的差别）。

**这是"不需要 `safe_fp`"的唯一证据**：折叠后的图在符号零上与原图逐位相同，所以这条规则不需要一个浮点宽松开关。

## 四、幂等：三次导出同一个 sha

同一调用导出三次（`1c39b9b0c0` 树上两次、`98c53a03a9` 树上一次）：

```
sha256  a357a6265459c80b7621…   /tmp/p_fold.onnx    83141 B
sha256  a357a6265459c80b7621…   /tmp/p_fold2.onnx   83141 B
sha256  a357a6265459c80b7621…   /tmp/p_fold3.onnx   83141 B
```

## 五、没有零链的图不动

`test/cases/modules/onnx/export_fused_linear.cml`（没有 `with_grad`）在两棵树上各导一次：折前树 `7214ba8caa`、折后树 `98c53a03a9`。

```
cmp -s /tmp/plain_old.onnx /tmp/plain_new.onnx && echo IDENTICAL
→ IDENTICAL
sha256  6d86cad48bcaa5bd…  两边相同，282 B
```

## 六、计数（⑧）

| 计数 | 读数 | 怎么数的 |
|---|---|---|
| `adds_removed` | **4951** | 5153 − 202，两份 ONNX 直接数 |
| `chains_folded` | 39 条被零消费的链 → 折后长度≥2 的链 8 条 | 按模型数 |
| `chains_with_two_or_more_nonzero` | **8** | 折后模型里长度≥2 的链（`M`/`U` 链，全部原样保留） |
| `unused_zero_initializers` | **0** | 折后 47 个初始化器全部仍被引用；零标量 `const_6` 仍被 24 个 `Expand` 读 |

代码里另有一组自报计数（`ONNX_ZERO_CHAIN adds_removed=… chains_folded=… adds_left_unknown=… unused_zero_initializers=…`）。它们只在这条路上可读：**`onnx::export` pass 配 `prep_stats=true`**；`export_model` 的 `with` 参数只有 `out`/`dynamic_axes`/`target`，不转发 `prep_stats`，所以本页的四个数是按模型数的，不是计数器自报的。

## 七、判词

> 折的是**链**，只折 `Z+Z`/`S+Z`/`Z+S`；`Z+U`/`U+Z` 保留（它把 `-0.0` 归一成 `+0.0`），≥2 个非零加数一律不动 ⇒ **不需要 `safe_fp`**；**不能写成 `rules.cml` 的规则**（判据是整条数据流链只有一个非零加数，重写模式表达不了）。

## 八、闸的读数

| plan | 读数 | 树 |
|---|---|---|
| `feat/opt/defun` | `total: 23, pass: 23, fail: 0`，`[TREE] clean`，`RUN_EXIT=0` | `1c39b9b0c0` |
| `feat/compile/stream` | `total: 160, pass: 159, fail: 1`，`[TREE] clean` | `1c39b9b0c0` |
| `feat/modules/onnx` | `total: 154, pass: 148, fail: 4, known: 2` | `98c53a03a9` |

`feat/modules/onnx` 的**逐名对照**（同一 plan 在父提交 `fac5363e08` 上再跑一遍）：

| | 父提交 `fac5363e08` | 本枝 `98c53a03a9` |
|---|---|---|
| 聚合 | 154 / 148 pass / 4 fail / 2 known | 154 / 148 pass / 4 fail / 2 known |
| 红名 | `resnetbn_train_step_export`、`pass_export_equals_export_model`、`ort_core_slice`、`export_loop_for` | 同左，四名相同 |

**逐名差 = 0**：没有"一条红转绿、另一条绿转红"。聚合相同不能排除这件事，所以这一步单独跑。

## 九、不可引用

- **耗时不能当提速证据**。四次导出读数：折前 user 399.05 s / wall 409.90 s；折后 377.39 / 387.87、387.75 / 417.18、408.66 / 439.42（maxrss 1686500 KB）。四次全都取在 **load 32–49** 的机器上，散布 387–439 s。折叠省的是**图的规模**（文件 3.9 倍小、节点 4.96 倍少），不是这次的墙钟。
- **`stream.interval_loop_not_materialised` 那条红与折叠无关**。它在 `1c39b9b0c0` 的 `feat/compile/stream` 上是唯一红，meta.json 的 `failures` 只有一句 CPU 预算说明；`exit_code: 0`、`timed_out: false`、stdout `2000000`、stderr 空。在 **load 55.17** 下手工复跑同一条命令：`2000000` / `EXIT=0` / `user 5.99 s`。它的路径不经过 ONNX emitter。

## 十、"训练步导出会内存耗尽"是另一件事

`feat/modules/onnx/resnetbn_train_step_export` 在父提交与本枝上**都红**，报的是同一句：

```
(model)benchmarks/resnetbn/model.cml:255:7: [Error]: Out of memory in pass 'std::run':
The graph space (runtime graphs) is exhausted while encoding graph 'grad(loss)':
an allocation of 33.0 MB does not fit, 172.7 MB of the limit of 256.0 MB are in use
```

这是在**执行图编码**处失败的，发生在导出之前，emitter 层的折叠救不了它。诊断读数（详见同一批的报告，未在此修）：

- 上限：`kDefaultGraphSpaceLimitBytes = 256 * MB`（`src/kernel/include/camel/core/mm.h:25`），graph 空间的配置在 `src/kernel/core/mm/mm.cpp:345-353`（首段 64 MB）。
- 需要多少：同一条命令加 `--spaces graph_mb=512` 跑通，退出时的空间读数 `graph_peak_kb=428638`（**418.6 MB** 峰值）、`graph_segments=4`、`graph_reserved_mb=512`；默认 256 MB 下死在 172.7 MB 用、33.0 MB 请求不进。
- 判词：**这条要修在生成端**（`pullback` 的 `mergeInto` 让每个参数的更新不是 80 个零加数的折链），不是运行期编码端；把 `graph_mb` 提到 512 只是遮住症状。**先判不修**，另开卡。

## 来源

- 代码：`lane/order-bearing-terms`（`fac5363e08` 之后 5 个提交：折叠、`std::byte`、按符号引用注释、计数语义、计数可读处说明）。
- 读数命令与产物：见 §二、§三；provenance `tip 1c39b9b0c0… | binary built 2026-11-29T16:17:32+08:00 | tree /home/zjwei/camel-work/jgir-accesses | tier fast | jobs 1`。
- 未量的：`feat/compile/stream` 那条红在父提交上的对照（本页只给"与折叠无关"的两条证据：路径不经过 emitter、手工复跑正确）。