# 导出遍的入口

本页写把程序翻译成别的格式（ONNX 等）的导出遍与后端的关系：入口条件相同、翻译怎样做、导出的是什么。后端共同守的规则见 [执行](../execution/execution.cn.md)。

导出遍的规则（转译遍、能翻译就翻译、导出的是 `main` 表达的计算）见 [参考：宿主边界、部署与导出](../reference/host.cn.md) 第 4 节。实现同样按算子编号登记在记录上（[执行](../execution/execution.cn.md) 第 4.5 节）；程序同时兼顾计时这类别的意图时，由程序在代码里把要导出的函数翻译成模型值并写出（`model(fn, example)->save<out: ...>`）。
- ONNX 的翻译是一个规则集上的 `reinterp`（`transforms/` skeleton 第 3 节）。

