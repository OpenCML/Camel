# 一个数站在内容的位置上：`test/tools/` 下比较类量具的编号键普查

> 只读盘点，不改任何量具（`test/tools/writing-freedom.mjs` 的四处已在 `c58f86e874` 堵上，本页只登记它）。
> 起点是两笔今晚的账：`nodeContentKey` 曾把 `inputs[].source` 的**裸编号**算进内容（造过一次**假红**），
> 也曾把 `type`（类型表下标）整个丢掉（造过一次**假绿**）。两件事形状同一：**一个数站在内容的位置上**。
> 这一页把同一个问题问遍 `test/tools/` 下的比较类量具，并给一张"逐个、不抽样"的表。

## 0. 一句话判据（写新量具时十分钟内用完）

> **拿那份量具比两份文档：先只换编号（`n0/n1`、`type` 下标、`g0/g1`、`__g_7__`、`cluster_F02` 一律按下标重排一次），
> 判决必须**不变**；再换一处**内容**（一个常量、一个 op 名、一个类型 `k`），判决必须**变**。
> 两个方向都过，才没有这个洞；只做一个方向，你只能堵住两个方向中的一个。**

不必写桩：`std::jgir canonical=true` 的两份文档（或 `std::gir` 的两段 DOT）手上都有，
把 `test/tools/writing-freedom.mjs` 的三个组（`chainpure` / `chainpure_edges` / `region_write`）当夹具用，
它们恰好一个"编号不同，内容同"、一个"编号同，内容不同"。

## 1. 形状：编号被当成内容，两个方向

| 方向 | 症状 | 今晚的实例 | 编号在哪 |
| --- | --- | --- | --- |
| 编号**进了**键 | **假红**：两张同一张图读成两张 | `writing-freedom.mjs` 的 `inputs[].source`（节点按写入次序编号，GATE 的 `inputs` 是 `n1:normal,n3:normal`） | 键里的值 |
| 编号**没进**键，而内容也**跟着没进** | **假绿**：内容不同读成同一张 | `writing-freedom.mjs` 的 `type` 被丢弃；`region_roots` 的 `GATE` 是 `void` 而另一份是 `string` | 键里缺字段 |
| 编号**恰好相同** | **报告里隐身**：真差异在报告里看不见 | 入口图两个 `CALL` 的 `type` 下标同为 `1`（`void`/`string` 各自首次出现，落到同一个位置），改前 `shape:` 行只印了图 1，把图 0 的差异挡掉 | 报告的比较方式 |

第三行是这一页最有用的收获：**编号不只在"进不进键"时危险，在"按 id 比整份 JSON"的报告里同样危险** ——
按 id 逐字节比两份文档时，编号相同的两侧会短路掉内容差异，于是报告说不出"`GATE` 的类型不同"。
"两份文档逐字节比"会漏，"按内容比"才抓得住，原因就在这里。

## 2. 逐份表（`test/tools/` 下比较类量具）

档：**已堵** / **未爆但有洞** / **干净**。`假判决` 一栏问的是"今天之前有没有真的造出过错误判决"。

| `file:line` | 比较什么 | 键里有哪些字段 | 哪些是内容 | 哪些是编号 | 今天的假判决 | 档 |
| --- | --- | --- | --- | --- | --- | --- |
| `writing-freedom.mjs:484` `nodeContentKey`；`:414` `typeContentKey`；`:461` `renumberGraphReferences`；`:502` `renumberedShape`；`:516` `sameGraphReading` | 两份 canonical 文档（`identical` / `same-graph` / `differs`） | 节点除 `id`、`inputs` 外的全部字段；`type` 经类型表解码；`callee`、`value.graph` 解成**图的位置**；边 = 两端内容键 + `kind` | `kind`、`payload`（含 `op`）、`value`、`type` 的条目内容（含 `exit`）、`callee` 指向哪张图、边 | `id`、`inputs[].source`、`type` 下标、`callee`、`value.graph`（四处，全部已解码） | **有，一次假绿**（`region_roots` 白读 `same_graph`） | **已堵** `c58f86e874`（前身 `c9ece8b9c4` 造、`81bc608241` 撤） |
| `same_graph.py:337` | 两份 canonical 文档 | **无键**：判决 = canonical 字节逐字节 | 全部（字节里就是内容） | 无（不构造键；解释用 `cml_roundtrip` 的颜色，`:227` `relation`） | 无 | 干净 |
| `cml_roundtrip.py:236` `_node`；`:137` `_type`；`:330` `refine`；`:450` `equivalent` | 两份 canonical 文档的结构等价 | 顶点名 `N:<gid>:<id>` 只是身份；标签 `{k, node_kind, perms}`；类型/区域/图/图引用各是**独立顶点**，按内容标；边 `in:<kind>:<slot>`、`in:ordering`（`control`/`sync`/`order` 合成一条） | 全部内容；`callee` 与 `value.graph` 是到 `G:<gid>` 的边（`:260`、`:283-300`） | 只在顶点名里，**不进颜色** | 无 | 干净（**范例**：`callee`/`value.graph` 早就是边，不是标签） |
| `gir-dot.mjs:82` `nodeSignature`；`:95` `compareGirDotIsomorphic` | 两段 GIR DOT 的签名多重集 | `type|shape|style|in|out`；边 `fromSig=>toSig|linkType|label` | 类型/形状/度/连接方式 | 无（节点 id 不进签名） | 无 | 干净，但**粗**：节点 `label` 等属性不进签名 ⇒ 会漏内容，不会假红（见 §4） |
| `diff-compare.mjs:90-91`（引 `gir-dot.mjs` + `normalizers.mjs`），文本路径按块自己的 `normalizers` | 同一次运行的两种读法：输出文本 + 图 | DOT 交 `gir-dot`（无编号）；文本按行、数值按声明 ulp 界 | 文本、图 | 文本里可能有 dump 的编号，工具**不自动**重编号 | 无（今天没有哪条用例踩到） | **未爆但有洞**（§4 第 1 条） |
| `backend-differential.mjs:154` 起（plan 树 → 程序 → 两后端） | `std::nvm` 与其它后端的同一程序 | `rc` + `stdout` + `stderr` 文本 | 文本 | 无 | 无 | 干净 |
| `roundtrip-compare.mjs:1` 起 | 打印前后的**行为**（`rc` + `stdout`） | 文本字节（打印源不比对） | 文本 | 无 | 无 | 干净 |
| `print-diff-sweep.mjs:1` 起 | `std::nvm` 与 `std::opt std::nvm` 的 stdout | 行数/文本 | 文本 | 无 | 无 | 干净 |
| `cml-sweep.mjs:39` | 打印前后的 canonical 文档 | **委托** `cml_roundtrip.py` | 同 `cml_roundtrip` | 同 `cml_roundtrip` | 无 | 干净（委托） |
| `normalizers.mjs:73` `applyNormalizers`；`:101` `normalize_node_ids`；`:129` `normalize_graph_ids` | 改写到一致双射的文本 | 名字/路径/地址/时长/行尾；节点与图的编号**按首次出现重编号，全文所有出现一起换**（含边引用） | 其余全部保留 | 被换名，不删除 | 无 | 干净（正确手法之二：一致改名） |
| `reading-normal.mjs:48` `normalizeReading`；`:34-42` 六条模式 | 两次运行的同一条失败读数 | 先抹路径/时长/hex/uuid/`seed|id|pid|tid|port|token|attempt=N` | 句子、读到的值、文件行号 | **有意整段删掉**（两个方向都有测试 `reading-normal.test.mjs`；`READING_NORMAL_VERSION` 跟规则走） | 无 | 干净（手法之三：删除；代价是可能抹掉内容，已由测试盯住） |
| `transcript.mjs:124` `judgeTranscript` | 用例行条数 vs `[SUMMARY] total` | 两个**计数** | 计数 | 计数不是分配编号 | 无 | 干净 |
| `check-vjp-parity.mjs:44` | 两张导数表（与豁免表） | 算子**名字** | 名字 | 无 | 无 | 干净 |
| `check-plan-fields.mjs:176`（基线 `plan-fields-baseline.json`）、`:720` `ratchet` | 树的计划字段 vs 基线 | plan 路径 + 字段名 + 计数 | 路径/字段名 | 无（计数是量，不是编号） | 无 | 干净 |
| `check-doc-pass-forms.mjs:678` `commandLines`、`:1032` `decideOne` | 文档里写的调用 vs 命令行接受的形式 | 遍名 + `key=value` 参数名 | 名字 | 无 | 无 | 干净 |
| `check-pass-declarations.mjs:168` `passNameConstants` | 声明（`.cml`）vs 注册 | 遍名 + 参数名 | 名字 | 无 | 无 | 干净 |
| `check-plan-normalizers.mjs:48-56` | 计划里"跑 Python 子进程 + 比文本"的条目 | 条目字段 + 子进程语言 | 字段名 | 只问**换行符**，不问编号 | 无 | **未爆但有洞**（§4 第 2 条） |

不进这张表的（逐个见 §3）：单份结果的断言、树对规则的门/审计、只报数不判决的度量、前置条件、基础设施、量具自己的测试。
其中 `probe-facts-readers.mjs` 值得点名一句：它比的是**同一份文档**里两种读法（`core.arrangeable` vs
`runtime::nodeIsFreelySchedulable`）在同一套编号上的配对，不是两份文档 —— 编号不跨文档，所以没有这个洞。

## 3. 全量清单：`test/tools/` 下每一个文件（78 个，逐个归类；17 + 6 + 14 + 8 + 11 + 5 + 17 = 78）

**A. 比较类（上表，17 个）**：`writing-freedom.mjs`、`same_graph.py`、`cml_roundtrip.py`、`gir-dot.mjs`、
`diff-compare.mjs`、`backend-differential.mjs`、`roundtrip-compare.mjs`、`print-diff-sweep.mjs`、`cml-sweep.mjs`、
`normalizers.mjs`、`reading-normal.mjs`、`transcript.mjs`、`check-vjp-parity.mjs`、`check-plan-fields.mjs`、
`check-doc-pass-forms.mjs`、`check-pass-declarations.mjs`、`check-plan-normalizers.mjs`。

**B. 断言单份结果，不做两份比较（6 个）**（没有"另一侧"，因此没有这个洞）：
`reading-refusal.mjs`（读一次拒绝的机器可读那一半）、`cli-arg-domains.mjs`（运行选项的取值域两侧是否还一致——比的是**规则与解析器**，键是选项名）、
`option_spelling.py`（命令行对逗号后空格的约定）、`import-audit.mjs`（逐模块的 `import` 行为，一行一判）、
`cuda-visibility.mjs`（一个用例能看到哪几张卡，两侧读者：runner 与门）、`check-diagnostic-form-readers.mjs`（读诊断的工具 vs 它启动的运行，键是工具名）。

**C. 树对规则的门/审计（14 个）**（键是名字/路径/计数，不是编号）：
`check-cuda-visibility.mjs`、`check-env-switches.mjs`、`check-load-class.mjs`、`check-no-algo.mjs`、
`check-transforms-closure.mjs`、`check-tuple-trace.mjs`、`check-vjp-ruleset.mjs`、`tree-guard.mjs`、
`runner-output.mjs`、`provenance.mjs`、`tier-accounting.mjs`、`native_check.py`、`camel-arg.mjs`、`camel_arg.py`。

**D. 只报数/时长，不判决（8 个）**：`benchmark-tiles.py`、`facts-cost.py`、`header-weight.mjs`、`startup-cost.mjs`、
`child-cpu.mjs`、`emit-transform-matrix.mjs`、`para-speedup.mjs`（对**一次运行**断言性质，不是两份文档）、
`probe-facts-readers.mjs`（同一份文档的两种读法在**同一套编号**上配对，编号不跨文档）。

**E. 前置条件（有/无某设备或能力，11 个）**：`have-child-cpu.mjs`、`have-cuda-build.mjs`、`have-cuda-device.mjs`、
`have-editors-tree.mjs`、`have-native-jit.mjs`、`have-posix-signals.mjs`、`have-vector-tensor-unit.mjs`、`have-windows.mjs`、
`have-binding-headroom.py`、`on-windows.mjs`、`free-device.mjs`。

**F. 基础设施/小工具（5 个）**：`run-tests.mjs`（运行器本体）、`toml-lite.mjs`、`argv-echo.mjs`、`kill-tree.mjs`、
`pwsh-selfcheck.mjs`。

**G. 量具自己的测试（17 个 `*.test.mjs`）**：`backend-arg.test.mjs`、`build-report.test.mjs`、`built-sources.test.mjs`、
`entry-without-case.test.mjs`、`golden-scope.test.mjs`、`hook-checker-contract.test.mjs`、`integration-readings.test.mjs`、
`merge-batch.test.mjs`、`oversight-binding.test.mjs`、`plan-launch.test.mjs`、`promote.test.mjs`、
`promotion-record.test.mjs`、`push-trace-range.test.mjs`、`push-working-branches.test.mjs`、
`selection-docs-only.test.mjs`、`tool-exit.test.mjs`、`reading-normal.test.mjs`。

## 4. 三档结论与两处未爆

**已堵（1 处，指得出是哪一笔）**
- `writing-freedom.mjs` 的四处编号：`id`、`inputs[].source`、`type`、`callee`/`value.graph`。
  `c58f86e874`（+ 撤掉的 `c9ece8b9c4`）之后，`region_roots` 读 `differs` 并指名
  `GATE type=void` 对 `GATE type=string`、`DATA {"graph":"g1","k":"func"} type=func(exit=void)` 对
  `type=func(exit=string)`；`chain/pure_call_{first,second}` 仍 `same=true nodes=10 edges=8 graphs=3`。
- 顺带一条纪律：`type` 解码"到能区分"还不够，**要解码到能与另一侧区分的深度** ——
  `func` 不带 `exit` 时两行一模一样，"only in" 就白写了（这是 `typeText` 多印一层的理由）。

**未爆但有洞（2 处）**
1. `diff-compare.mjs` 的**文本**路径：它把文本比较交给条目自己的 `normalizers`，工具本身不重编号。
   今天的条目钉的是"一次运行的一份 dump"，编号不跨文档，所以没爆；但只要有人用两条"同一程序的两种写法"
   去钉 `expect_stdout_exact`（`std::gir`/`std::jgir` 的文本），节点/图的编号就会把真差异变成**假红**，
   而"两份逐字节比"又会把编号相同的真差异变成**假绿**（§1 第三行）。已有的处置是手写的：
   `test/plans/feat/modules/graph.plan.toml:30-49` 用 `__g_<n>__` 按首次出现改名。
   手法现成（`normalizers.mjs:101` / `:129`），缺的是"谁来问"。
2. `check-plan-normalizers.mjs:48-56`：它只问"跑 Python 子进程 + 比文本 ⇒ 有没有 `normalize_newlines`"，
   **不问**"比的文本里有没有 dump 的编号 ⇒ 有没有 `normalize_node_ids`/`normalize_graph_ids`"。
   这是门的问题，不是量具的问题：门不开口，下一份计划照抄旧模板就会再造一次假红。

**干净（其余全部）**：`same_graph.py`（字节判决，不建键）、`cml_roundtrip.py`（编号只在顶点名、颜色只看内容，
`callee`/`value.graph` 早已走边）、`gir-dot.mjs`（无编号；但签名粗，见下）、`backend-differential.mjs`、
`roundtrip-compare.mjs`、`print-diff-sweep.mjs`、`cml-sweep.mjs`、`normalizers.mjs`、`reading-normal.mjs`、
`transcript.mjs`、`check-vjp-parity.mjs`、`check-plan-fields.mjs`、`check-doc-pass-forms.mjs`、`check-pass-declarations.mjs`。

**一处"干净但粗"（不是本页的病，记在表下）**：`gir-dot.mjs:82` 的签名是
`type|shape|style|in|out`，节点 `label` 与其他属性不进签名，所以两份"节点类型/度相同、op 不同"的图会读成同一张。
它只会**漏**（假绿方向），不会假红；`diff-compare` 的图那一侧因此是"粗绿"，文本那一侧才是名的所在。

## 5. 给下一轮的三个手法（按代价从低到高）

1. **一致改名**（`normalizers.mjs:101`/`:129`、`check-doc-snippets`、`modules/graph.plan.toml`）：全文把编号按首次出现
   重编号一次，所有出现一起换。便宜、不动语义，但只适合"比的是全文"。
2. **内容解码**（`writing-freedom.mjs` 的 `typeContentKey`）：把编号解成它指向的内容，递归到底、环用路径距离收口。
   适合"编号是索引"（`type`、`decl`）。
3. **编号只做身份，不做内容**（`cml_roundtrip.py` 的顶点名 + 1-WL 颜色）：编号进顶点名，标签只放内容；
   图引用走边。最结实，也最贵；`callee` 与 `value.graph` 这种"数就是身份"的字段只有这样才彻底。

三条都不是"把字段删掉"——`type` 曾经被删掉，代价是一次假绿。