# 每日审查：develop 在 11-28 18:51 到 11-29 19:15 之间合入的代码

范围：`aef14dfa5a..a626986da7`，分三块审：核心（kernel、compile）、标准库、工具。下面只列决策者逐条核过、成立的。

## 交给车道的

1. **按名字的特例**：`src/kernel/execute/pass.cpp#pipelineAsksKernelTiming` 按字面判断遍名是不是 `std::profile`，再自己拆 `opstats=` 这个参数词。参数是遍的声明决定怎么读的，这里等于又读了一份，而且是按名字认遍。改法：由遍的声明回答"这一次要不要计时"（例如计时始终记录、`std::profile` 只读），内核不认任何遍名。
2. **越层与第二份真相**：`src/compile/src/gir/builder_resources.cpp` 按类型改编名的前缀 `graph.Draft` 把草稿并成图，又用常量 `kDraftResourceName = "graph::draft"` 抄了 graph 模块里的资源名。编译层不该认某个模块的资源名与类型名。这件与 edit 块草稿的资源身份是同一件事，方向已定：访问的资源由实参那个值决定，不由形参类型或名字前缀推（D-1128-322），截稿后与那一格一起改，这两处到时删掉。
3. **能当函数调用的遍是一份手写清单**：`src/stdlib/std/builtin/executors/std_pass_call.cpp` 的 `kPassCallUris` 列了七个 URI，另有各自的包装函数。遍的实现已经记在算子表的条目上（`Entry::passKernel`），声明也在 `std.cml`；"这个遍能当函数调用"应当是条目自己的性质，由它派生，不另列名字。
4. **后端各自判断"有没有循环"**：`src/stdlib/std/prl/handoff.cpp#hasLoopNode` 只认 `NodeKind::Loop`，而执行计划已把 `EACH` 也登记为循环。含 `EACH` 的图在这里被当成没有循环，到了 taskflow 又因为计划里有循环而报不匹配。改法：问执行计划，不在后端扫描节点。
5. **区域种类的名字有好几份表**：`src/stdlib/graph/regionkind.cpp` 是唯一的表，而 `std/gir/json/gir.cpp`、`std/gir/dot/graphviz.cpp`（两处）、`std/cml/cml.cpp`、`std/gir/json/gir_canonical.cpp` 各自写了一份 switch，拼写还不一致。加 `EachCond` 时要改五处，已经因此崩过一次。改法：都读那一张表。
6. **代码注释里的过程痕迹**：
   - 用计划步骤当理由：`each-node cut, step N`（kernel 与 compile 十余处、`std/exec`、`loop_frame.h`、`inline/engine.cpp`、`test/each.cpp`）、`std_pass_call.h` 的"plan step 3"、`builder_data.cpp` 的"step 5 of the"。
   - 引设计原则的行号：`builder_helpers.h` 与 `facts/arrangeable.h` 写的是 `design-principles.cn.md` 的"149""750"。引文档按章节号与原句，不写行号。
   - 已过期的注释：`std_pass_call.h` 说"each kernel reports that and throws"，代码已经真的跑遍；`test/each.cpp` 说"尚无程序构造 EACH"，推导式已经会造。
   - 工具里的：`scripts/collect-out.js` 的"the reading that named this work"；`scripts/backlog-open-rows.mjs` 文件头写了当天的行数与字节数，另有一处 `\t` 被写成了真的制表符（原意是 taken）。
   - 注释只写做什么与技术上为什么。
7. **第二份规则**：`scripts/negative-tests-without-a-diagnostic.mjs` 自己抄了一份旧层名到 fast 的映射，而注释说"见 run-tests.mjs#TIERS"。改法：从 `run-tests.mjs` 导入 `selectTier`/`testTier`，不另抄；并补测试。

## 决策者自己修的（元层）

8. **读数被带到它没读过的提交上**（已修，`c67f52a3cd`）：推送被拒、integration 前移后，合并位把批次合到新尖端时，只问了新到的改动有没有碰构建与工具，没问用例、计划、页面；带过去的读数会被晋级当成那个提交的整层读数。现在与晋级问同样的三类。
9. **缺检查器时默默合入**（已修，同一笔）：座位上没有过程痕迹检查器时，合并位不说一声就合。现在照"检查器读不了"一样报出"未检查就合入"。
10. **运行名的格式写了两份**：`camel-remote.ps1` 里清理取回目录用的正则抄了 `camel-remote-fetch.ps1#New-CamelRunName` 的格式。改成那个文件里再给一个判定函数，两边都用它。
11. **gpu 观测按摘要文字判断"没拿到令牌"**：`camel-remote.ps1` 用 grep 找摘要里的 `, no token: N`。措辞一改就失效。改成读运行器的 summary.json 里那个计数，或运行器的退出码。

## 记下、不算缺陷的

- `scripts/headers.mjs` 按目录豁免 `benchmarks/classic`：那是外部参照代码，保留原许可，这是有意的。
- `opt.cml` 与 C++ 引擎各有一份同样的谓词：Camel 写的遍与 C++ 写的遍本来就成对存在，RQ3 比的正是它们；不算第二份真相。
