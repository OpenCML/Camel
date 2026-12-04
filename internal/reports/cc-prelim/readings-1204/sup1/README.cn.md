# `SUP-1`：读一次这件事取到了；三段耗时未取（两条检查挡着，原文在下面）

**一句话**：`SUP-1` 的"`#macro` 在宏这一趟里把配置文件读**一次**、造出处理运行期输入的那段代码，且输出与不加宏相同"这一条**已经取到**（`macro-reads-config.txt`，树 `9e62d629`、装 `ccbf60ecc5642fa4…`、`RelWithDebInfo`、`no_timing: true`）；**缺的只是"三段耗时"**：两枚装、各被一条检查挡在不同节点上，**照实记未取**。

## 已取到的（`macro-reads-config.txt` 原文要点）

| 跑法 | 结果 |
|---|---|
| `camel macro-reads-config.cml std::run` | `reading …txt` 出现 **两次**（`5.7`、`10.8`）——运行期读两次 |
| `camel … std::macro std::nop` | `reading …txt` 出现 **一次** —— 宏这一趟读一次，之后不再读 |
| `camel … std::macro std::run` | `5.7`、`10.8`，**输出与 G1 相同** |
| `camel … std::macro std::opt std::run` | 同上，输出不变 |
| `GRAPH_STATS` 三档 | `graphs=15 nodes=164/164/307`、`direct_calls` **12 → 11 → 0**；`edges 181 → 180`（被求值的那个调用没了） |

⇒ "宏读一次、输出等价"有原文；`direct_calls 12 → 11` 与 `edges 181 → 180` 是"宏把那次调用求值掉了"的计数证据。

## 未取的：三段耗时（两枚装各被一条检查挡）

**尖上的装**（`3088b5adeb` 那一枚，Release）——`std::macro` 就过不去：

```
error[RuntimeDiag::PassEffectContainment]: Pass 'std::macro' returned a program whose call site
reaches past the type it declares: node 11 of graph 'str::split' …
```

**旧装**（`f555af72e1`，F_0800 那一枚）——宏过了，`std::opt` 过不去：

```
error[RuntimeDiag::PassBoundaryResources]: … before console (write), fs (read), after console (…
```

- 两条检查都**不归本车道改**（一条在读效应包含性、一条在读边界资源），**所以三段耗时这一项本版不取**；页里不拿别的程序的耗时冒充。
- 要取它需要：`PassEffectContainment` 放行 `str::split` 那个节点（尖上），或 `PassBoundaryResources` 放行宏读掉 `fs`/`opt` 那条（旧装）。任一修好后同一支 `macro-reads-config.cml` 直接用 `std::timeit`/`time::timed` 取三段即可。

## 装与窗口

- 已取那部分：树 `9e62d629edce7de00bf42f24d55a80955921abed`、装 `RelWithDebInfo`、`bin/camel.exe` sha256 `ccbf60ecc5642fa4c0e55957bdfad3941033b4319cf82abd6ea9d716d39211ae`、机器 `KOGLER-WORKSTAT win32-x64 cores=28`、工作目录 `D:\Temp\sup1`；两支文件从该提交逐字节取（`program_blob 564dc4d4…`、`config_blob 4016cca5…`）。
- 本页**不含时间数**（`no_timing: true`）——三段耗时那项未取，见上。