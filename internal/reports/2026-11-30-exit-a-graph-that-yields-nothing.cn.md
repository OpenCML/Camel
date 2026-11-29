# `exit` 收成 `Node`：void 图是有出口节点的，要按声明判

2026-11-30，`task-539`。`exit(d)` 原声明 `=> Node?`，那个 null 的唯一起因在设计注释里写作"交出 void
的图"。这次把它收成 `=> Node`，并让 void 图在 `exit` 处**具名故障**。落这一格时撞到一件必须记下来的
事，技术核心就一句：

> **void 图是有出口节点的。要按"声明的出口类型是不是 `Void`"判，不能按"有没有出口节点"判。**

## 为什么

第一版实现只在"出口节点不存在"时拒绝（`out == kInvalidNodeRef || !alive(out)`），与旧代码放 null 的
条件一致。实测 `exit(graph_of(nothing))` 照样返回一个 `Node`、程序一路跑到 `println('unreachable')`
—— 也就是说 `void` 函数 `nothing()` 的图**有**出口节点（一个不交值的 `RETURN`），`exitNodeRef()` 不是
空。旧的 null 从来不是"节点不存在"给的。

改判成的读法：`graph.funcType()->exitType()->code() == TypeCode::Void`。这与 `graph.cpp:3230` 判
"这张图交不交值"的读法**是同一句**（`const bool hasExit = exit != nullptr && exit->code() != TypeCode::Void;`），
所以"`exit` 有没有结果可读"与"图交不交值"从此是同一判定，不是两处各自猜一个。

## 故障的形状

`err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, "graph.exit", "the graph '<名字>' yields nothing, so there is no result to read")`
—— 内核既有的故障机制，不是跨 Camel 栈抛 C++ 异常；`edit` 的块边界把它变成 `!` 错误值。图名取
`graphOf(handle, "graph.exit").name()`，draft 与已发布图两条路径都走它。

## 读数

```
probe/editview               total: 24, pass: 23, fail: 1
  [PASS] p_inline_after_the_fix          （读出来直接 inline/replace，不解包）
  [PASS] p_replace_after_the_fix         （设计页 :123/:318 的拼法）
  [PASS] n_exit_of_a_void_graph          （今天 expect_exit 0，现 1；断言含图名与 "no result to read"）
  [FAIL] editview.sec2_log               （唯一红：Return type '((x: float) => float)!' does not match … 'uses var console'）
graph_function               8/8      graph_pass_function 6/6      feat/consistency 1095/1095
feat/compile                 2452, pass 2449, fail 3 —— 三条逐名都在 2026-11-30-promotion-93-reds.tsv，新增红 0
```

`sec2_log` 仍红，但真因不是这一格：它卡在**块的值类型要取期望类型**（`D-1130-049` 推迟的 ①），本卡不碰。

## 一句

`exit` 的读者只对交出值的图有意义，所以那一种是故障、不是可选值；而"交出值"只有在**声明**里写着。