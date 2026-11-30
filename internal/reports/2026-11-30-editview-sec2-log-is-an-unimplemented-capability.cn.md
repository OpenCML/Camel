# `probe.editview/editview.sec2_log` 是一条"页先写了、代码还没做"的红

## 判词

pg94 第三行 `probe.editview / editview.sec2_log` **红了是对的**，它**不是探针抄错**：设计页要求的是**带实参的内联**，今天标准库里的 `inline` 只有零参数形态。性质记作 **能力未实现**（不是用例问题）。

## 设计页要求什么

- `docs/design/graph-editing/README.cn.md:35`（§2 例 2，`log_result`）：
  `let w = inline(out, func (y: float) sync { println(\`result = ${y}\`); y }, out)`
- `docs/design/graph-editing/README.cn.md:119`（算子表，`inline` 一行）：
  "`inline(at, fn, args...)`｜把函数值 `fn` 的体以 `args` 为实参拼进 `at` 所在的区域，交出结果节点｜**新增**。"
- `docs/design/graph-editing/README.cn.md:320`（同一张表的另一处表述）：
  "`inline(at, g, args…)`｜把函数值 `g` 以 `args` 为实参展开进 `at` 的区域；…"

⇒ 页面把"带实参的内联"明确标为**新增能力**，例 2 用的正是它。

## 今天 `inline` 的契约（原文）

`src/stdlib/graph.cml:476` 上方的注释：

> "Splices the body of the function value `fn` into the region `at` is in and gives the node that holds the body's value. … `fn` takes no arguments, and only a function value that captures no variable can be expanded."

声明本身：`export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()` —— 两个形参，`fn` 必须**零参数、不捕获**。

## 两次手工读数（`camel check`，宿主直跑）

- **两参数**（`inline(out, func (y: float) sync { println(…); y })`）：
  `rc=1`，`error[SemanticDiag::NoMatchingFunction]: No matching function found for argument types: <> (Node?, (y: float) => float uses var console).`，`help: … Available overloads: <graph:inline>: (at: Node, fn: G) => Node uses var at`
- **原三参数**（今天的用例）：
  `NoMatchingFunction … (Node?, (y: float) => float uses var console, Node?)`

⇒ 两参数只是把"实参个数不对"换成"函数形状不对"：例子要内联的是一个**收一个参数、且写 console** 的函数，两种调用都不在今天的契约内。

## 这一格要做什么才算实现

给 `inline` 加上**带实参的内联**：把 `fn` 的体以 `args` 为实参拼进 `at` 所在的区域，交出结果节点（页面 `:119` 的表述照抄）。它要同时解决两件事：`fn` 可以收参数（实参在 `at` 处求值并按序交给体的形参），以及 `fn` 可以写资源（写序要在拼进来之后仍然成立）。做成之后，`sec2_log` 不改一个字就该转绿——这正是这条探针存在的意义。

## 候选 B / C 为什么不做

- **B（把例子改成零参数）**：能绿，但探针就不再记录设计页要的能力——**把缺口从记录里抹掉**。以后谁想实现"带实参的内联"就再没有一条红等着他。
- **拿 `inline_call(at)` 顶替**：不等价。`inline_call` 要求图里**已经有一次调用**并把那次调用就地展开；例 2 是"边读 exit、边内联、边 replace"，图里没有一次现成的调用可展开。
- **C（`known_fail`）**：本车道不许加，且它会把这行从红表里消失，与 B 同病。

## 边界

这条红不进 CC 范围：它不阻塞任何 CC 判据，只作为"能力未实现"的记录留在红表里，按 backlog 排。