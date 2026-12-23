# C-1216-464 方案页：tensor 分配返回的所有权与站点归因

- 性质：决策已裁、只做计划；本页 **0 构建、0 工程文件改动**。实施按裁定拆枝（归因先一枝，其后 A/B/C/D 各一枝，不混）。
- 题目：分配并返回 `Array*` 的 kernel 改为返回 owner 类型；四目录剩余 changed sites；Debug counts 的 unknown-site 124/64 与 `tensor/kernels` max 218 的归因。
- 不含：C-463 的 ref-entry/count 修复。C-471 已裁定并卡 C-463（gpu_scope 为第 12 条实例），其红不作为本页验收，也不拿它做 C-464 的对照。

## 0. 基线读数

同一棵树，不跨树相加：枝尖 `ca88f2074c`（C-450 证据尖）；Debug counts、20 条选中、571 份报告，run `20261223_013928_5780_yeod`，`[provenance]` tip `ca88f2074c`、binary built `2026-12-23T01:55:00+08:00`、tier all、jobs 4；`reports=571 clean=145 nonzero=426`，`site-truncated-reports=32`。

| 目录 | max_leak | 可见 site 行（file:line kind max） |
|---|---:|---|
| `src/stdlib/tensor/kernels` | **218** | elementwise 640 k3 3、704 k3 64、787 k3 8；gemm 422 k3 4；gradient 210 k3 4、726 k3 11；layout 109 k3 1、242 k3 2；reduce 193 k3 2（9 行，合计 99） |
| `src/stdlib/tiles/src` | 200 | graph_values 86 k6 1；region_outline 1116 k9 5；tree_transfer 104 k13 64、166 k3 2（4 行，合计 72） |
| `src/stdlib/nn` | 99 | optim 80 k7 2（1 行） |
| `src/stdlib/tensor` | 17 | interop 227 k3 15、242 k3 2（2 行） |
| `src/stdlib/tensor/ops` | 16 | 0 行 |
| `unknown-directory` | 124 | `unknown-site` = 64 |

`onnx` 目录没有报告行。**可见 site 行不是完整清单**：site 行每报告只印前 64 个，目录汇总不截断；`kernels` 可见合计 99 而目录 max 218，`tiles` 72/200、`nn` 2/99、`tensor/ops` 0/16，正是截断。因此“剩余 changed sites”目前只能报**可见的 7 处**（`nn/optim.cpp:80`、`tiles/src/graph_values.cpp:86`、`region_outline.cpp:1116`、`tree_transfer.cpp:104`、`:166`、`tensor/interop.cpp:227`、`:242`），不能当全集。

## 1. unknown-site 124/64 已查明（不是目录归因丢失）

`src/kernel/core/mm/gen.cpp#reportCountMismatchesUnlocked` 每份报告只印前 `kPrintLimit = 64` 个 mismatch 的 `site=` 行，而 `GC counts directory <d>: premature= leak=` 汇总遍历全部对象、不截断。因此：`unknown-site` 的 64 是“每报告最多印 64 条 `site=unknown`”的上限；`unknown-directory` 的 124 是未截断的真实总数；`site-truncated-reports=32` 是截断发生的报告数。**60 的差额不是别的目录**；这些对象的 `siteId` 为 0 或 `file` 为空，`directoryOf` 从同一 site 取目录，目录本身就是 unknown，报告无法再拆目录。

四目录里已找到的 site-less 分配路径：`src/kernel/core/rtdata/array.cpp#Array::view` 传 `std::source_location{}`，`src/stdlib/tensor/tensor.cpp#viewTensor` 用它造 view，`src/stdlib/tensor/kernels/layout.cpp#reshape` 每调一次就产生一个无 site 的 view；`createTensor` 走调用点 site，不在此列。**动作**：先修 site 记录（上述 view 传调用点 site）并把 site 汇总改为不截断；重跑 Debug counts 后再给全表与 unknown 的来源；残余 unknown 若来自四目录外（kernel builtin 等），单列，不猜目录。

## 2. 所有权与交接（C-464 主改）

- **结果类型**：`KernelArray`，move-only（禁拷贝），持有 `Array*`；`adopt(Array*)` 接手一份计数，`take()` 移交，析构 `releaseCount()` 一次；只读参仍是 `const Array*` 原样借用。分配并返回 `Array*` 的 kernel 逐步改为返回 `KernelArray`，让“忘记释放”和“重复释放”在签名上暴露。
- **原值或 cast 副本**：只留一个共享 helper，例如 `ownOrRetain(const Array* original, Array* fresh)`：`fresh` 非空则 adopt，否则 retain `original`；用于 `gemm.cpp#matmul` 的 `wideLhs/wideRhs`/`out`（原 dtype 时借用、转换时新分配）和 `gradient.cpp#sumTo`（等形时返回入参）；各处不再手写 `if (converted) ... else ...`。
- **RootHandle / ValueHandle 复用结论**：`ValueHandle`（`rtdata/handle.h`）已实现“构造 adopt、move 转移、拷贝 retain、析构 release”，语义可复用；但它在 `detail`、且拷贝=retain，不适合作为 kernel 结果（会掩盖一次性转移、多出计数）。`RootHandle` 是 GC root/钉住，不可 move、无 count，不能用。**采用**：Array 用 move-only `KernelArray`（计数规则可委托给同一实现，不造第二套规则）；四个非 Array 剩余点（`Function`、`ForeignResourceObject`、Struct/Tuple 临时）用现成 `ValueHandle` 规则或把它提升为公开的通用计数句柄，不新造第二份通用 owner。
- **执行器交接唯一形态**：`src/stdlib/tensor/ops/support.cpp#wrap` 改为只接 `KernelArray`（`wrap(type::Type*, KernelArray)`）；数组路径 `take()` 后入 slot，executor 接手这一份计数；`wrap` 的 rank-0 element 路径在取元素后由 owner 释放 tensor（当前该路径是把 tensor 丢下）。`tensor/ops/*` 与 `nn/tensor_ops.cpp` 不再直接 `toSlot(Array*)`；`wrap` 的调用点约 58 处（`tensor/ops` 约 43、`nn/tensor_ops` 15）一起迁。
- **kernel 调 kernel**：`gemm.cpp#linear` 的 `matmul` 结果、`gradient.cpp#matmulGradLhs/#matmulGradRhs` 的 `transposeLast2`/`reshape`/`sumTo`、`matrixView` 的 reshape、`fusion_group.cpp#runLinear/#runChain/#runPair` 的中间结果都改为 RAII 局部 owner；调用返回唯一 owner，不再靠“记得 release”。

## 3. 受影响面（估算，按切片）

| 切片 | 文件/符号 | 现量 |
|---|---|---|
| A 结果分配 | `kernels/` 的 conv、elementwise、gemm、gradient、layout、reduce；42 个导出 `Array*` kernel | 10 个可见结果 site；目录 max 218；kernel 内部调用 64 处 |
| B 中间结果 | `gemm.cpp#matmul/#linear`、`gradient.cpp#sumTo/#matmulGradLhs/#matmulGradRhs/#matrixView`、`layout.cpp#reshape`、`fusion_group.cpp#runLinear/#runChain/#runPair` | 见上；`sumTo` 等形返回原值；`matmul` wide 操作数原值或 cast；`asFloat` 当前只校验/返回入参，不产生副本 |
| C 适配/交接 | `ops/support.cpp#wrap`、`tensor/ops/*`、`nn/tensor_ops.cpp` | 约 63 处 `k::` 调用（tensor 52、nn 11）＋约 58 处 `wrap` |
| D 四目录剩余 | Array：`tensor/interop.cpp#makeShapeArray/#tensorFromArray`、`tiles/src/tree_transfer.cpp:166`；非 Array：`nn/optim.cpp#newAggregate`、`tiles/src/graph_values.cpp:86`、`tiles/src/region_outline.cpp:1116`、`tiles/src/tree_transfer.cpp:104` | 可见 7 处，全集待归因前置 |
| E 归因 | `gen.cpp#reportCountMismatchesUnlocked`、`array.cpp#Array::view`/`tensor.cpp#viewTensor` | 截断＋无 site |

## 4. 顺序与验收

0. **先补归因（不改语义，单独一枝先合）**：site 汇总不截断；`Array::view` 调用点带 site；同 20 条 Debug counts 重跑，冻结完整 site 表；`site-truncated-reports=0`，unknown 的每个来源可指名。若不做这步，无法证明第 3 节“7 处”之外没有 changed site，也无法给 124/64 收口。
1. **A/B/C 切片**：先叶 kernel 与 `wrap`，再 kernel 调 kernel，再 `interop`；每步小提交、同枝；`tensor/kernels` 与 `tensor/ops` 的 site 归零、`nn` 由 tensor 调用带出的那部分归零。
2. **D 切片**：Array 站点用 `KernelArray`；非 Array 四点按第 2 节用 `ValueHandle` 规则；若决定非 Array 另卡，C-464 只交 Array 与 tensor 部分，并在卡上写明剩余 4 点归属。
3. **验证**：Debug counts 同 20 条、同构型对比：changed sites 7→0、`tensor/kernels` 218→0、`tensor/ops` 16→0、`nn`/`tiles` 目录降到 0（或只剩非 Array 已另卡项）、unknown 只剩四目录外且逐条有名；`reports` 干净。计划：`--changed fast` 对 C-450 基线 `28 red` 逐名比，新增红 0；受影响层点名跑；`gpu_scope` 仍归 C-463（#12），不算 C-464 的绿/红。`guards.mjs` 不少、提交说明自查。
4. **单线程不拖慢**：owner 全在栈上、无堆分配、无逐元素计数；adopt 不加 count，借用参不加 count；只有 `ownOrRetain` 的“返回原值”路径多一对 retain/release（如 `sumTo` 等形）。验收以同树 A/B/A/B、`-Jobs 1` 的 tensor fast 子集测；构建机不量时间，计时需派工指定工作站。若 A/B 读出可测变慢，给 `sumTo` 加 `KernelArray` 消费型重载避免该计数对，而不是改判据。

## 5. 裁定（D-1223-58）

1. **归因算 C-464 前置**：`gen.cpp#reportCountMismatchesUnlocked` 的计数报告不再截断到 64；`Array::view` 调用点带上来处。归因先单独一枝先合，基为 fetch 到的 integration 尖；只在该枝改归因与报告。
2. **非数组四点同卡、用同一条 `ValueHandle` 规则**：不新造通用 owner；四点按 `ValueHandle` 的 adopt/move/release 规则处理。
3. **`sumTo` 等形消费型重载先不加**：先看 A/B 读数，再议。
## 6. 归因枝读数（`lane/C-1216-464-attribution` @ `91b65cdde4`，基 `T_docs` b2cb）

- changed（release，`--changed`，run `20261223_080637_54208_hovl`）：1698 total / 1653 pass / 37 fail / 8 skip，11 backends；37 红逐名对 330 表全在表内、0 新、0 崩、0 超时。
- 同 20 条 Debug counts（`-GcMode counts`，make: 4 plan、tier all、jobs 4；run `20261223_082145_40552_fq6k`）：20/20 pass；`[gc-attribution]` tests=20 reports=571 clean=142 nonzero=429 **site-truncated-reports=0**；目录 max_leak：`tensor/kernels 218`、`tensor/ops 16`、`tensor 2`、`nn 88`、`tiles/src 49`、`builtin/operators 9`、`rewrite 1`；unknown-directory/unknown-site=311。
- **unknown 311 是基线缺口，不是归因枝留下的**：integration 上 C-450 其余站点迁移未合——`nn/optim.cpp#newAggregate`（Struct/Tuple create，79/81）及 optim.cpp 的 Array/Tuple create、`tiles/src/graph_values.cpp:83-84`、`tiles/src/module.cpp` 多处 Tuple/Struct、`region_outline.cpp:1115`、`tree_transfer.cpp:102`、`compiler.cpp:759`、`tensor/interop.cpp:226`、`tensor/binary.cpp:198`、`tensor/ops/layout_ops.cpp:77` 等旧 `::create`。本页前文的 124（unknown）/64（截断）与 ca88 基线里的 `tensor/kernels 218`、`nn 99`、`tiles/src 200` 等是带 C-450 其它改动的读数，非同基 A/B。
- 归因效果：截断消除（`elementwise.cpp:704` 64→171、`:640` 3→11、`:787` 8→22、`gemm.cpp:422` 4→22、`gradient.cpp:210` 4→5、`:726` 11→14）；`Array::view`（`layout.cpp:86` 6 条）与 `createTensor` 调用点（`creation_ops.cpp:63` 16、`tree_transfer.cpp:164` 49、`optim.cpp:233` 88、`interop.cpp:238` 2）已从 unknown 落到调用点，tensor/kernels 全部可落到调用点。
- 检查：`git diff --check` 净；guards 0 above/0 over；ast-hashes exit 0；traces 1 commit/0 trace；规则 29 无既有期望改动。