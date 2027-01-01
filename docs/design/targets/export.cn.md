# 导出遍的入口

本页写把程序翻译成别的格式（ONNX 等）的导出遍与后端的关系：入口条件相同、翻译怎样做、导出的是什么。后端共同守的规则见 [执行](../execution/execution.cn.md)。

导出遍的规则（转译遍、能翻译就翻译、导出的是 `main` 表达的计算）见 [参考：宿主边界、部署与导出](../../reference/host.cn.md) 第 4 节。实现同样按算子编号登记在记录上（[执行](../execution/execution.cn.md) 第 4.5 节）；程序同时兼顾计时这类别的意图时，由程序在代码里把要导出的函数翻译成模型值并写出（`model(fn, example)->save<out: ...>`）。
- ONNX 的翻译是一个规则集上的 `reinterp`（`transforms/` skeleton 第 3 节）。
- **目标没有的算子，先换成等价写法再导出**：在导出之前写饱和，再用目标的代价函数提取，它给目标不支持的写法无穷大的代价（`optimizer/saturation.cn.md` 第 3 节）。导出遍自己不饱和、不提取，遇到翻译不了的算子就拒绝并点名。
- **只被 `last` 读的循环序列导出为末态**：循环的值是各轮之后状态的序列（`docs/reference/repetition.cn.md` 2.1）；程序只用 `last`、`last_or` 或 `is_empty` 读这条序列时，导出不为它造逐轮的状态序列，而是把循环导出到末态（状态由 `Loop` 携带；只增的数组仍是 `scan` 输出），`for`、`while` 与 `for ... while` 走同一条路。`last_or` 的空序列默认值由 `is_empty` 选出来（模型里的 `If`）。
- **已知差异（零轮）**：轮数为零时，Camel 对空序列的 `last` 是故障；ONNX `Loop` 跑零轮则交回初始状态，模型里没有故障值可以交回。因此只被 `last` 读的循环在零轮时，导出模型返回初始状态而 Camel 程序故障（`test/cases/modules/onnx/loop_collect/for_while_collect.cml` 是这一形状的用例，那里跑非零轮数，两者一致）。`last_or` 没有这个差异：`is_empty` 在零轮为真，选出默认值。

