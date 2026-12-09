# 语言参考

规范性的 Camel 语言参考，给查语言规则的人：每条规则写清语法、含义、边界情况与诊断；规则的来由在设计组（`../principles.cn.md` 与各主题文档组）。

| 文件 | 内容 |
|---|---|
| [`evaluation.cn.md`](evaluation.cn.md) | 按依赖求值、三种边、效应不静默消失、`sync` 块、资源与 `uses`/`pure`/`uses only`、`Ref`、`each` 的竞争与 `do atomic`、取消、时钟与等待 |
| [`repetition.cn.md`](repetition.cn.md) | `loop` 与 `each`：重复的值、交付、`by arrival`、`->first`、推导式、`if`/`while` 子句、库里的重复 |
| [`streams.cn.md`](streams.cn.md) | 流类型 `T..`、`->stream`/`->collect`、按需推进与背压、取消、效应与扇出、流上的故障 |
| [`errors.cn.md`](errors.cn.md) | 分支与 `match`、可空 `T?`、错误值 `T!`、`?`/`!`/`??`/`!!`/`->`、`fail`、故障、`try`、`panic` |
| [`tags.cn.md`](tags.cn.md) | 装饰器 `@`、标签 `#`、标准标签、数值许可 |
| [`graph.cn.md`](graph.cn.md) | 遍与流水线、`#macro`、`view`/`edit`、规则与事实、提交检查 |
