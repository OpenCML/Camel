# ONNX export coverage and error

**它是什么**：库比较一节那两行所说的四个数——**收到的程序数、导出的模型数、能与 ONNX Runtime 对上的模型数、
最大误差**——在同一套仪器上读一遍。口径是"套件自己的判据"，不是本页新造的比较：导出由计划里写好的
`onnx::export` / `onnx::export_model` 命令完成，模型由计划自己的校验脚本判定，数值比较由套件里
`ort_*.py` 那批脚本自己跑 ONNX Runtime 并打印差值。

## 1. 覆盖：计划里写了多少导出、跑通多少

| 数 | 值 | 来源 |
|---|---|---|
| 读的计划 | 5 | `test/plans/feat/modules/onnx*.plan.toml`：`onnx`、`onnx_c7_in_program`、`onnx_cc_backward`、`onnx_loop_collect`、`onnx_with_forms` |
| **收到的程序** | **148** | 五个计划携带的用例条目 |
| 其中命令导出的条目 | 157 条命令 | 计划行里出现 `onnx::export`／`onnx::export_model` 的次数（一个条目可以导两次） |
| **导出并通过计划校验** | **148 / 148** | 五个计划**串行**跑（`--jobs 1`，fast 层）：132 + 5 + 2 + 7 + 2 |

**一条必须写明的界限**：同一批计划在**共享工作树里并行**跑时，报过 `110/132`、`119/132`，且两次失败的集合不同；
**串行是 132/132**。模板目录 `tmp/test/...` 是共用的，并行的失败是那块临时目录的相撞，不是 ONNX 的结论。
本页只用串行的数；并行那几个数不当作读数。

## 2. 与 ONNX Runtime 的数值比较

`ort_*.py` 共 31 个脚本；其中两个要一个 arm 词（`ort_run.py branch|dynamic`、`ort_loop_node.py for|cond`），
按 arm 各跑一次，**共 33 次运行**。

| 判 | 次数 | 说明 |
|---|---|---|
| **通过** | **29** | 其中 5 次报出浮点差值，24 次比的是结构、形状或计数，没有浮点差 |
| 导出阶段被拒 | 2 | 原文：`in 'arm4.1.pb': the dtype or shape of a value changes from one call of a recursion to the next; this exporter does ...`（`ort_loop_loaded_weights`、`ort_loop_values_dynamic`） |
| 跑不起来 | 2 | `ort_adam` 需要 `torch`，本解释器没有；`ort_loop_node.py for` 跑的那个程序**编译不过**（见 §4） |

### 最大误差

| 比较 | 最大绝对差 |
|---|---|
| **全部 33 次里最大的一个** | **5.06e-07**（`grad_loop_values`：循环上的梯度，Camel 对 ONNX Runtime、对 NumPy） |
| `ort_loop_values` | 1.99e-07 |
| `ort_grad_loop` | 1.67e-07 |
| `ort_struct_loop` | 1.19e-07 |
| `ort_gated_gru_step` | 7.38e-08 |

**这就是"最大误差"那个数**：**5.06e-07**，量级是 f32 的舍入（约 2⁻²¹），不是语义差。
另外有一处不是浮点比较而是形状限制的读数：`ort_loop_values` 的 steps per input 为 `[0,1,2,3,5,6,6,0]`，
上限 6 在两个输入上取到，其余输入提前停。

## 3. 它不说的事

- **不评测导出的快慢**：本页只有覆盖与差值，没有导出耗时。
- **不评测 ONNX Runtime 的性能**：`ort_*.py` 比的是结果，不是时间。
- **不把"通过"当成"所有算子都覆盖"**：24 次结构比较说的是那一个模型的结构对，不是算子集合的完备性。
- **两个被拒的导出不算"缺陷"**：拒绝是导出器的既有判据，原文照抄；本页不判它对不对。
- **`ort_loop_node.py for` 那一个是缺陷，不是读数**：它跑的程序在入口处就报
  `A value of type T! that has failed must be opened before the program ends`，同一个脚本的 `cond` arm 通过。
  这是程序侧的问题，读数里只能记"跑不起来"，等修好再读。

## 4. 仪器与读法

- **装**：`out/latest`，`bin/camel.exe` sha256 前 16 `8df31f87b8d2325e`，revision `f555af72e1`（Release，dirty=false）。
- **树**：`c48ad48716`（`fix/peer-node-driver`，基于 `origin/integration` 的 `4a085c544a`）。这两个提交只动
  `benchmarks/cc/paper-data/` 下两个计时脚本，ONNX 模块、用例与计划一个字节未变，所以本页的覆盖与差值在这个树上是有效的；
  要严格按"尖上"复读时，用 `origin/integration` 的尖即可，预期同值。
- **计划怎么跑**：`node scripts/test.js test/plans/feat/modules/<plan>.plan.toml --jobs 1`，
  `CAMEL_HOME` 指向上面那个装。
- **`ort_*.py` 怎么跑**：`python test/cases/modules/onnx/ort_<name>.py`（两个带 arm 的按 arm 跑），
  工作目录不影响结果；脚本自己找 `out/latest/bin/camel.exe`，用 `numpy` + `onnxruntime` 比对。
- **环境**：`onnx` 1.23.2、`onnxruntime` 1.31.0、Python 3.12.1；工作站（28 逻辑核）上跑；
  计划跑的时候另一条车道也在用同一棵树（这正是并行数不可用的原因）。
- **原始输出**：`onnx-export-coverage.csv`、`onnx-runtime-compare.csv`。