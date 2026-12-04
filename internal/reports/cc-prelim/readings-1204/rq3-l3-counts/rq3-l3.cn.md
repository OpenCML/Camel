# §5.3 训练程序的图计数（`_gf555af72e1`，profile 装）

计数与构建配置无关，但这一页说明读在哪：**profile 装 `_gf555af72e1`**
（`/home/zjwei/camel-work/f0800/out/install-Profile-f555a`，`Camel v0.2.50 (Build fcad783bbe20…gf555af72e1)`，
`dirty=false`），命令 `camel <program> std::macro [std::opt] std::stats std::jgir canonical=true std::nop`，
窗口 `09:48:07`–`09:48:08`，`load1` 14.26。

## 两行程序，别混

| 这份读数 | 程序 | sha256 | 是什么 |
|---|---|---|---|
| **§5.3 程序**（本页主角） | `benchmarks/cc/paper-data/training-chain-n4.cml` | `18c337b9a35934b10197440ec876a04d57c2ac3a0e7f2cf52520941dab83074c` | 完整 Lang 库链：`opt::cse` → `with_grad`（`vjp`）→ `onnx::model` → 程序内 `onnx::run`，**带 §5.3 列出的 ONNX 尾** |
| 小链（只作对照） | `benchmarks/cc/paper-data/training-residual-chain.cml` | `12b96efd00e3c7daf5617965564cbaae7f650b0422e24bf329a173a5a86c9408` | M10/M10-contrast 那页用的**派生小链**：同一训练环、50 步封顶、无 ONNX 尾 |

## `GRAPH_STATS` 原文

| 程序 | 流水线 | 图 | 节点 | 边 | 算子 | 直接调用 | 间接调用 | 闭包 | 分支 | 循环 | 字节 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| §5.3 程序 | `std::macro` | 12 | 199 | 211 | 99 | 6 | 7 | 3 | 3 | 0 | 8 152 |
| §5.3 程序 | `std::macro std::opt` | **4** | 182 | 215 | 105 | **0** | 4 | 2 | 2 | 0 | 7 700 |
| 小链 | `std::macro` | 15 | 359 | 413 | 175 | 5 | 6 | 5 | 3 | 1 | 14 664 |
| 小链 | `std::macro std::opt` | **3** | **139** | 177 | **67** | **0** | 2 | 2 | 1 | 1 | 5 720 |

**读法**：`std::opt` 在这两份程序上都把**图的数量压掉**（12 → 4、15 → 3）并**把直接调用清成 0**——被调函数体
被内联进少数大图，这正是"`std::opt` 处理了 `with_grad` 运行时看不到的那张图"的数量形态。小链上节点 359 → 139
（降 61%）、算子 175 → 67（降 62%）；§5.3 程序上节点 199 → 182、算子 99 → 105（几乎不变，增 6）——ONNX 尾那段
（`onnx::model`/`onnx::run`）不被 `std::opt` 改写，所以整程序的净变化比小链小得多。**这两行不能互换引用。**

## 与旧装旧页的差别（如实标）

`m10` 现页在 `_g550498a39c` 上记的是"`std::macro` 191 图 / 1278 节点 / 65 直接调用"。本页同一份小链在
`_gf555af72e1` 上读到 15 图 / 359 节点 / 5 直接调用。**两者差一个量级，本页不解释它**——可能是程序自身在那之后
改过（小链是派生物，`training-residual-chain.cml` 的 `main`/环形状与 M10 页描述不完全一致），也可能是 `stats`
的收集范围变了；要下结论必须拿同一份程序文件在两套装上各跑一次，本页没有做那件事，也不拿旧页的数改。

## 文件

- `rq3-l3-graph-counts.csv`：四行（两程序 × 两流水线），列 = 上表 + 程序路径与 sha256。
- `rq3-l3.meta.json`：装、命令、窗口、`load`、口径与"两份程序别混"的限定。