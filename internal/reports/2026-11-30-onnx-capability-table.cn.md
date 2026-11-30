# ONNX 导出的能力现状（读数表）

- **读的尖**：`e871d115cf`（`origin/integration`，起手时 `git rev-parse --short` 即此值）
- **构建**：`camel-remote.ps1 -Tier fast -Jobs 4`，`BUILD_EXIT=0`，起于 2026-11-30 09:22:06
- **`lane/block-hash-cap` 未合入**：`idx_arr`→`Gather`、`zeros_arr`→`ConstantOfShape` 不在本尖

跑法：`node test/tools/run-tests.mjs --tier fast --jobs 4 test/plans/feat/modules/onnx.plan.toml`
读数：`[SUMMARY] total: 154, pass: 148, fail: 4, known failures: 2`（rc=1）

## 一、成立的能力（148 条 PASS，按计划条目的族归）

| 族 | 读数 |
|---|---|
| 算子直导 + ORT 数值比对 | 全绿（`ort_core_*` 除 `ort_core_slice` 外；`ort_struct_casts`、`ort_var_parameter`、`ort_const_under_as`、`ort_duplicate_outputs` 等） |
| 控制流（`Loop`/`While`，含依赖输入的行程数） | 大部分绿；`ort_loop_values_dynamic`、`ort_loop_loaded_weights` 是计划自带 `[XFAIL]` |
| 张量参数与动态轴 | 绿（`pass_export` 族内 `dynamic_axes` 条目通过） |
| 前向与反向（`grad` 导出） | 绿（`export_grad_*` 未出现在红列） |
| 保存/加载、外部数据（npy、外部权重） | 绿（`export_load_npy` 等未出现在红列） |
| 收集循环的反向（按名字拒绝） | 绿：`export_collect_reverse_refused_by_name` PASS |

## 二、仍不成立的条目（4 条）

| 条目 | 用例要的 | 今天实际第一句 | 差在哪 |
|---|---|---|---|
| `export_loop_for` | 导出成功（`onnx::loop node for: PASS`）；argv 无遍，靠运行期导出 | `ExportUnsupported: operator ':range/to_range' has no ONNX lowering at opset 17 but receives a value that depends on the model input`（`export_loop_node.cml:25` 的 `int(sum(x))`） | 本要成功却被拒 ⇒ **该降而未降** |
| `ort_core_slice` | 逐 step 导出成功（`ort core slice: 0 failing`） | `sweep: export failed`（同族拒绝；完整算子名未取到，测试器只留 `export failed`） | 同上 |
| `pass_export_equals_export_model` | 两个导出入口产出等价模型 | — | **计划自带 `known_fail`（owner：宿主 onnxruntime kernel 表）**，未取 stderr，非缺读数 |
| `resnetbn_train_step_export` | 正常完成 | `274.05 s cpu of 199.00 s budget, 284.38 s wall` | **预算超时**，非判决失败；该次日志未出现 `[load]` 行，负载区间**未记录** |

## 三、拒绝的性质

- **设计意图（设计文件明写的缺口）**：`does not yet lower a collecting loop's reverse into ONNX sequences`。按**名字**拒绝，本尖上仍成立（`export_collect_reverse_refused_by_name` PASS 即是证据）。
- **缺陷类信号**：泛化的 `has no ONNX lowering at opset 17`。本尖上它**实际出现**在 `export_loop_for`/`ort_core_slice` 上，而两条用例**本要成功** ⇒ 这是"该降而没有降"，**不是能力边界**。对外叙述不得把它写成能力说明。

## 四、`lane/block-hash-cap@2b5c2fab3b` 合入后预计上移的格子

**本节是预计，不是读数。**

| 计划条目 | 预计变化 | 依据 |
|---|---|---|
| `ort_core_slice` | 由红转绿，或墙前移到更靠后的算子 | `idx_arr`→`Gather` |
| 含 `zeros_arr` 的全零/初始化构造条目 | 构造类算子不再被拒 | `zeros_arr`→`ConstantOfShape` |
| `export_collect_reverse_refused_by_name` | 预计**保持绿**（名字拒绝仍是它要的那一句） | 与上两处不同路径 |

## 五、可供引用的结论

ONNX 导出的能力边界停在**收集循环的反向**与**少量张量下标算子**：设计明写的缺口按名字拒绝，而泛化的 `has no ONNX lowering at opset` 属**缺陷类信号**，不作为能力说明；`block-hash-cap` 合入后，下标与全零构造两族预计上移一档。