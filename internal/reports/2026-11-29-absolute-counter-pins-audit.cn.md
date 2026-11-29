# 绝对计数器 pin 审计：三根里 6 类，未豁免的还剩 4 处

工作树 `D:\Temp\each-fannkuch`，分支 `lane/each-fannkuch-payload`，父提交 `50a9389976`
（`origin/develop` = `d01c5769b8`，本枝 13 笔未合）。这一页只读：`git grep` 清点 + 一个按 plan 解析 golden
的脚本，按判据说清“哪些钉住了分配次序、哪些不会漂、哪些已经豁免”。**这一页之前，`graph_outline` 的长跑
读数（`2026-11-28-refactor-2-one-effect-fact.cn.md` 332 行）与今天的两次复现（81 vs 82）已经把这一类红的
样子给过一次；这一页把同样的问法铺到全树。**

**一句话结论**：`test/plans`、`test/cases`、`src` 三处里，会随“分配次序”漂的 pin **只剩 4 处没被豁免**
（下 §3 的第 2–5 行）；另有 2 处已豁免（`new_id=81` 按 11-28 判词，`08_structured_control_flow` 按
`known_fail`）。其余 6 类共 400 多行的绝对数都**免疫**，理由逐条在下 §2——多数不是“没钉”，而是被比较器或
规范化器一致重编号了。

## 1 清点（命令可以重跑）

| 记号 | 命中 | 在哪 | 说明 |
| --- | --- | --- | --- |
| `new_id=` | 4 | `test/plans` 2（`graph_outline.plan.toml:33`、`:43`）· `test/cases` 2（`outline.cml:105`、`:127` 是打印端） | 钉的是图创建计数器的绝对值 |
| `creation_id` | 30 | `test/plans` 4 · `test/cases` 12 · `src` 14（`src/stdlib/graph.cml` 8、`graph/module.cpp` 3、`graph/read.cpp` 2、`view_types.cpp` 1） | 多数只做关系或匹配词，见 §2 |
| `idNotIn` | 4 | 全在 `outline.cml:84`、`:86`、`:104`、`:126` | 定义就是“在 after 不在 before”，关系式 |
| `::node#<id>` | 119 | `test/plans` 118（全部在 `golden/*.dot` 与三处解析代码）· `test/cases` 0 · `src` 1（`gir_metadata.cpp:107` 是生产端） | DOT 里的 tooltip |
| `origin=<n>` | 151 | `test/plans` 151（全部在 `golden/*.dot`）· 另两根 0 | DOT 的源位置 id |
| `__g_<n>__` | 41 | `test/plans` 26 · `test/cases` 7 · `src` 8（命名端 `cml.cpp` 等）· 另有 `internal/exemplars` 10 | 匿名图的图名 |

命令：`git grep -rn '<记号>' -- test/plans test/cases src | Measure-Object`（逐记号一次）；golden 那一栏另用
脚本按 `[[tests]]` 切块读 `golden` / `snapshot_compare` / `normalizers`（见 §5）。

## 2 免疫的一栏：为什么这些不算 pin

| # | 站点（file:line） | 判 | 理由 |
| --- | --- | --- | --- |
| 1 | `test/plans/**/golden/*.dot` 里的 `origin=<n>`（151 行，分布在 16 个带 golden 的条目） | 免疫 | 16 个条目**全部**声明 `snapshot_compare = "gir_dot_isomorphic"`（如 `compile/gir.plan.toml:14`、`consistency/comprehension.plan.toml:85`）；该比较器只比 `type\|shape\|style\|in\|out` 与边的 `type`/`label`（`test/tools/gir-dot.mjs:82-131`），**属性全不参与**。 |
| 2 | 同批 `.dot` 里的 `tooltip="<graph>::node#<n>"`（118 行） | 免疫 | 同上不进签名；文本快照一侧另有 `normalize_node_ids`（`test/tools/normalizers.mjs:101-128`：按“图内首次出现”重编号成 `n0/n1/…`），`trans/annotated_dump.plan.toml:34` 用它、`:58-61` 先取出再重编号。`modules/nn.plan.toml:107`、`:353` 等 7 处只把它当分隔符（`indexOf('::node#')`）。 |
| 3 | `consistency/golden/{comprehension,partial_application}_graph.dot:5,21,33,35` 的 `label="__g_<n>__"` | 免疫 | label 不在 `nodeSignature` 里（`gir-dot.mjs:82-89`）；`test/tools/writing-freedom.mjs:379` 另有一份“按对应关系重编号”的实现。 |
| 4 | `compile/transforms.plan.toml` 的 `REINTERP … graph=<n>`（7 处） | 免疫 | plan 在 `:29`、`:43` 声明 `normalize_graph_ids`；该规范化器把 `REINTERP` 行上的 `graph=<n>` 换成 `graph=<GRAPH>`（`test/tools/normalizers.mjs:129-143`）。 |
| 5 | `opt/defun.plan.toml:66,67,251,285` 的 `__g_\d+__` | 免疫 | 是**正则通配**，匹配任意号；同一文件里只有 `:428` 钉了具体值（见 §3）。 |
| 6 | `modules/graph.plan.toml:34-41` 的 `__g_N__` | 免疫 | plan 自己在 `verify_script` 里按首次出现重编号（`seen` 映射成 `__g_1__…`），再比 `[pick, total, kinds, main, __g_1__, …]`。 |
| 7 | `test/cases/trans/cml_contract.py:29`、`:89` | 免疫 | 匿名图的号只在**类**上比较（`ANONYMOUS_GRAPH = ^__g_\d+__$`，按名类全局比），从不比数值。 |
| 8 | `modules/resources.plan.toml:111-118`（注释）、`:125`（匹配） | 免疫 | 该用例**明写不钉号**：“it was `__g_5__` while the `array` module was smaller and is `__g_125__` … A pin on the number would fail on any change to any module compiled before the closure”，于是按 `RESOURCES footprint \S+ .*handle.*` 结构比。`para/exec_pred.plan.toml:264`、`:332` 的 `__g_62__` 只在注释里。 |
| 9 | `test/cases/modules/graph_types.cml:18` | 免疫 | 打印的是 `creation_id(graph_of(later)) > creation_id(graph_of(p))` 的**布尔**；`greedy.cml:114-118` 用它排序；`canonical_pairing.py:216-230` 比两种拼写的规范形；`graph_draft_id.py:125` 与 `modules/graph.plan.toml:1032` 匹配的是**这个词**（诊断文字里的 `creation_id`），不是数。 |
| 10 | `outline.cml:84-86` 的 `idNotIn`/`holdsId` | 免疫 | 关系式（“在 after 里、不在 before 里”），打印的是它的结果与 `in_committed=true`。 |
| 11 | `opt/graph_identity.plan.toml:38`、`:55` 的 `[VT] graph 0/3`、`graph=3` | 免疫 | `i` 是 `graphs_of` **列表下标**（`src/stdlib/test/view_types.cpp:121`、`program_identity.cpp:116/150`），而 `graphs_of` 按 id 排序（`src/stdlib/graph/read.cpp:144-163`）⇒ 一致重编号下顺序不变；同行的 `nodes=`/`static=`/`graphs=`/`shared=` 都是计数，是程序性质。 |
| 12 | `test/cases/modules/tensor/fusion_group_none.profile.golden.json` 的 `origin` | 免疫 | 比较前 `normalize_doc` 把 `origin` 按首次出现重编号成 `L0/L1…`（`test/cases/modules/tensor/fusion_group_profile.py:228-249`），理由写在那段注释里。 |

## 3 会漂的一栏：一处实测漂过、四处没豁免

| # | 站点（file:line） | 判 | 理由与现状 |
| --- | --- | --- | --- |
| 1 | `test/plans/feat/modules/graph_outline.plan.toml:33`、`:43` 的 `new_id=81` | 会漂，**已实测漂过**，**已豁免** | 期望 `81`、本树读 `82`（run `20261129_100734_55396_ylvh` 与 `20261129_100806_63560_qfc4`，两侧 633 字符、唯一差异 offset 194）。豁免依据：11-28 判词“id 计数器漂了一位：**不是交付缺陷，不修，也不改期望**”（`internal/reports/2026-11-28-refactor-2-one-effect-fact.cn.md:332`）。 |
| 2 | 同两行 `expect_stdout_exact` 里的 `[shape] …` 与 `subject after: …`：`0/10:! 1/0: 2/3: …` | **会漂，未豁免** | 每个 `id/creation_id` 对打印在 `outline.cml:67`（`${id(node)}/${creation_id(node)}`）：`id` 是规范序（程序性质），`creation_id` 是**节点创建次序**（lowering 的），而一个节点多一个临时/常量早物化就整体后移。两行 × 2 个条目 = **48 个 `creation_id`**。11-28 那句只点了 `new_id` 那一位，没点这 48 个。 |
| 3 | `test/plans/feat/consistency/new_values.plan.toml:386` | **会漂，未豁免** | `const closure = 'COPIES __g_248__ updates 1 …'` 后用 `lines.includes(closure)` 整串匹配（`:387`）——图名里的号是编译到那一刻的图计数器，与 `resources` 那边已被注释拒绝的是同一个东西。 |
| 4 | `test/plans/feat/opt/defun.plan.toml:428` | **会漂，未豁免** | `assert(lines.includes("DEFUNCTIONALIZE … variant='__g_64__' …"))`：同族里唯一钉具体号的一行（其余是 `\d+` 通配）。 |
| 5 | `internal/exemplars/05_effect_order/expected/simplified.agir.dot:5`、`:33`、`:95` | **会漂，未豁免** | `label="__g_49__"` 与 `value_type="FnValue___g_49___0"`（两处）。这份 expected 由 `internal/exemplars/check.mjs:52-74` 的规范化后**逐字**比较，而那里的规范化列表是 `normalize_paths`/`normalize_origins`/`normalize_node_ids` 等——**没有** `__g_` 的规范化，所以图名一位数就会整行红。 |
| 6 | `internal/exemplars/08_structured_control_flow/expected/dump.agir.dot:50`、`:84` | 同第 5 行，**已 `known_fail` 豁免** | `label="__g_49__"` 对今天的 `label="__g_59__"`；豁免写在 `test/plans/feat/exemplars.plan.toml:104-125`（`known_fail_msg` 钉住那一行、`ends_when = { passes = "08_structured_control_flow" }`，即重录）。**注意它是“记录过期”，不是“已修”**。 |

第 5、6 行的文件在 `internal/exemplars/` —— 三根之外，但读它的是 `test/plans/feat/exemplars.plan.toml`
的一个条目，所以列进来；两个文件都不在本枝的改动里。

## 4 生产端：`src/` 里造这些数的地方（不是 pin）

| 站点 | 造什么 |
| --- | --- |
| `src/stdlib/std/gir/gir_metadata.cpp:107` | `{}::node#{}`：DOT tooltip 里的 `<graph>::node#<dataIndex>` |
| `src/stdlib/graph.cml:74-107` | `graph_of`/`graphs_of`/`graphs` 的声明与文档（`graphs_of` 按 id 排序，是 §2 第 11 行“顺序不变”的依据） |
| `src/stdlib/graph/read.cpp:144-163` | `graphsOfKernel`：`collectReachableGraphs` 后按 `id()` 排序 |
| `src/stdlib/test/view_types.cpp:111`、`:121`、`program_identity.cpp:116`、`:150` | `[VT]`/`[PI]` 行里的图**下标**与计数 |

## 5 复核方法（别人可以重跑）

1. 记号清点：`git grep -rn '<记号>' -- test/plans test/cases src`（逐记号一次，本页 §1 的数就是它）。
2. golden 一侧：按 `[[tests]]` 切 plan 块，读 `name`/`golden`/`snapshot_compare`/`normalizers`，再看 golden 文件里
   有没有 `origin=<n>`、`::node#<n>`、`__g_<n>__`、`new_id=<n>`、`graph=<n>`；本页 §2 第 1 行的“16 个条目”就是
   “有命中且 `snapshot_compare` 全为 `gir_dot_isomorphic`”的那一批（其余 390 个带 golden 的条目里没有一个
   golden 带这些数）。
3. 判“会不会漂”的两条判据：① 这个数是不是**分配次序**的产物（`creation_id`、图计数器、dataIndex、静态槽号是；
   规范序 `id`、计数 `nodes=`、下标 `graphs[i]`——只要重编号一致——不是）；② 比较一侧有没有把它重编号/通配/
   只当关系（§2 每一行给了实现位置）。

**这一页留下的判据只有一句**：往后再看到“红在一位数字上”，先问它是不是分配计数器；若是，先查比较器有没有
归一化（§2），再看它是不是已被判词/`known_fail` 豁免（§3），最后才轮到“改期望”。`graph_outline` 那条就是照
这个次序走完的：81→82 是计数器，不是交付缺陷。