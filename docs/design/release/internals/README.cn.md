# 实现说明（internals）

这一组写给改编译器、运行时与标准库的人：按代码模块每个模块一篇，说清它解决什么问题、数据怎样放、流程怎样走、哪些不变量不能破、和相邻模块的接口在哪里。设计的规则与取舍在设计组（上一级目录的 `principles.cn.md` 与各主题组），这里只引用，不重复。

改变模块行为或不变量的提交，同一笔改对应的那篇。

| 文档 | 模块 | 内容 |
|---|---|---|
| [graph-model.cn.md](graph-model.cn.md) | `src/kernel/graph/`、`src/kernel/runtime/graph*` | 图的内存形状：节点记录与输入表、节点种类表与端口组、区域表、`GraphView` 这一个读面、内容与拼写 |
| [graph-store.cn.md](graph-store.cn.md) | `src/kernel/runtime/draft*`、`graph.cpp` | 冻结图与草稿两种形态、版本线与编号、编码、编辑记录与撤销、图空间 |
| [facts.cn.md](facts.cn.md) | `src/kernel/facts/`、`src/kernel/runtime/facts.cpp` | 事实框架：种类、锚点、读记录与失效、执行计划与规范顺序等派生数据放在哪里 |
| [rewrite.cn.md](rewrite.cn.md) | `src/kernel/runtime/writings*`、`rules.cpp`、`src/stdlib/rewrite/` | 带多种写法的值、规则的编译与引擎、饱和与提取、`graph` 模块的句柄与编辑算子 |
| [commit.cn.md](commit.cn.md) | `src/kernel/runtime/draft_session.cpp`、`graph_edges.cpp`、`resources.cpp`、`src/kernel/execute/pass.cpp` | 提交：会话怎样收口、封印检查查什么、按编辑种类分档的两项检查、遍的驱动在遍前遍后查什么 |
