# `onnx::export_model` 当遍点名时拒自己：**入口图是 `__root__`，它调着 `main`**

**性质**：只读诊断，读在 `f2c1ec914d`（枝 `lane/onnx-inline-refusal` 的基点）。**未改任何 case、未改任何计划、未改 pass**。一句话结论：**拒绝是真的，但它只出现在"把 `onnx::export_model` 当遍点名"的用法里；这两个用例在计划里的正式用法（库调用式）是绿的**，所以这条红的层是**前置条件和遍的位置不匹配**，不是"该 inline 没 inline"。

## 1. 复现（三条命令，逐条原文）

同一棵树、同一二进制，`export_loop.cml`：

```
camel test/cases/modules/onnx/export_loop.cml std::macro
  → rc=0，onnx=True（文件真的写出来了）

camel test/cases/modules/onnx/export_loop.cml std::macro std::opt onnx::export_model out=/tmp/m.onnx
  → rc=1，onnx=False
  (export_loop)…/export_loop.cml:26:1: [Error]: Translation pass 'onnx::export_model' refused the graph:
    the entry graph still contains a call to 'main' that was not inlined, …

camel … export_loop.cml std::macro onnx::export_model out=/tmp/m.onnx
  → rc=1，同一句（**不经过 `std::opt` 也拒**）

camel … export_loop.cml std::macro std::opt onnx::export_model target=none out=/tmp/m.onnx
  → rc=1，同一句
```

`export_slice_loop.cml` 三条同样：`std::macro` 绿（`rc=0`、onnx 写出），三种点名遍的写法全拒，原文在 `export_slice_loop.cml:23:1`。

⇒ **`target=none` 也拒** ⇒ 与 target/能力无关（与派工给的读数一致）；**`std::opt` 加不加都拒** ⇒ 也与"opt 有没有 inline"无关。

## 2. 入口图里到底有什么（`std::jgir` 快照）

`camel export_loop.cml std::macro std::jgir std::nop`（rc=0，`stdout` 60891 字节）里，提到 main/call 的行共 10 条，关键几条：

```
"label": "Function(graph=main, tupleSlots=0)",
"kind": "CALL",
"label": "CALL",
"name": "main",
"callee": "g1",
```

节点计数：`CALL=1`、`FUNC=6`；名字表 `['__g_65__', '__root__', 'h', 'halve', 'i', 'iterate', 'main', 'model', 'n', 'r', 'steps', 'v']`。
`export_slice_loop.cml`：`CALL=1`、`FUNC=4`，名字表含 `__root__`、`forward`、`scan`、`main`。

⇒ **那唯一一条 `CALL` 就在 `__root__` 里，它的 callee 是 `g1` = `Function(graph=main)`**：入口图 `__root__` 的全部内容就是"调一次 `main`"。而 `export_model` 的请求写在 `main` 的图里（`export_loop.cml:32` 的 `export_model<…>` / `export_slice_loop.cml` 同形）。

## 3. 判层：**前置条件与遍的位置不匹配**（不是"该 inline 没 inline"）

拒绝点是 `src/stdlib/onnx/passes/export.cpp:650-661`（`collectRequests`）：

```cpp
if (firstCall && requestIsReachable(programOfGraph(ctx, root), root)) {
    const gc_node_ref_t call = callLeadingToRequest(program, root).value_or(*firstCall);
    const std::string callee = calleeNameOf(program, root, call);
    throw Refusal{ originNear(root->view(), call),
        std::format("the entry graph still contains a call{} that was not inlined, so no "
                    "onnx.export_model(fn, example, path) request is visible in it; {}", …) };
}
```

- 它要求的"入口图"是**图里没有调用**；而**当一条遍被点名时，它拿到的入口图是 `__root__`**，`__root__` 的唯一内容就是调 `main` ⇒ **前置条件对任何"请求写在 `main` 里"的程序都不可满足**。
- 能让它满足的唯一办法是**把 `main` inline 进 `__root__`**——那是把入口本身折进根图，没有任何遍该做这件事；`std::opt` 不做（做了也不该），`std::cxx::inline` 的目标也不是入口。
- 反证"该 inline 没 inline"：**加不加 `std::opt` 都被拒**（上面第三条命令），若真是 inline 缺口，`std::opt` 里的 inline 至少应改变读数；它没有。
- 那正式用法为什么绿：计划里的 `export_loop`/`export_slice_loop` 是 **`args = ["${case}", "std::macro"]`**（`test/plans/feat/modules/onnx.plan.toml:1571`、`:1651`），走的是**库调用式**（程序里写 `export_model<…>(…)`，由 `std::macro` 展开成图改写），**不是把 `onnx::export_model` 当遍点名** ⇒ 不经过 `collectRequests` 的那条拒绝路径。

## 4. 结论与产出点

- **结论**：判"**前置条件过严 / 与遍的位置错配**"。`onnx::export_model` 作为**遍**运行时，`collectRequests` 把"入口图里没有调用"当成先决条件，而它收到的入口图是"调 `main` 的根图"——于是凡是把请求写在 `main` 里的程序都会得到"有一条未 inline 的 `main` 调用"这句拒绝语，而那句拒绝语把原因指向 inline，指错了地方。
- **产出点**：`src/stdlib/onnx/passes/export.cpp:650-661`（条件 `:650`、构造拒绝 `:655-661`；`explainCallLeft` 是给用户的那段解释）。
- **不修**：按派工，改判据要作者或决策者点头；**本轮只报读数与这一句判断**。

## 5. 一条读数的边界

派工里那条红来自另一条车道的读数；**在这棵树上我复现到的形状是"遍式用法被拒、库式用法绿"**。若那条车道的红是**计划跑出来的**（即 `args` 里点了 `onnx::export_model`），那它的红与我这里复现的是同一句、同一个产出点；若它只是探针式调用，则**它不构成计划里的红**——两种情形的读数都在上面，不需要重跑。