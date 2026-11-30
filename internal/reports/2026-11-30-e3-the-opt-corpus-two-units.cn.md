# E3 逐函数一致比例（`test/cases/opt` 全量）：两套单位、六个根因桶，和一个做不完的差（2026-11-30）

> 读数尖 **`16983cd4dc`**（`origin/integration`，"Merge seat/batch113 into integration"）。本页写在它之后 21 笔的 **`65f9785242`** 上；`16983cd4dc` 是它的祖先（`git merge-base --is-ancestor 16983cd4dc 65f9785242` 退出 0）。
> 三句原话先放在前面，后面每一节都要回到它们：**「这是测量口径，不是修法」**；**「两者既不能互相印证，也不能互相替代」**；**「这一项做不完，缺在第一步」**。

## 结论

- **①（一致比例 + 分母）有**，两套单位都给得出：**函数级 `4635/5110 = 90.70%`**，**文档级按内容 `1089/1463 = 74.44%`**（字节 `1088/1463 = 74.37%`）。两套都成立，但**进论文必须选定其中一个**，并把分母拆法一起写（247 → 209 → 1463 → 5110）。
- **②（按根因分组）有**：格级 6 个桶 + 函数级 3 类，每组一句白话和一个具体程序。桶名与定义照 `e3_pairs.py` 的 docstring 抄在下面。**不能拿旧四桶的 24 条与新桶相减**——旧探针不在仓库里，单位也不同。
- **③（运行时间比）只有半句能进**：**同遍全程墙（过 pass、不执行程序）`4.07×`（中位，59 格）**可分辨；**"只量 canonical 那一遍"仍分辨不出**——这一轮把埋点做出来了，它给出的答案是"落在噪声里"（**104 格里有 45 格算出负差**），缺的是**进程内计时**，缺在第一步。
- **与上一轮 `750/1085 = 69.12%` 的差：这一项做不完，缺在第一步**——缺的是那支探针本身（`git log --all` 无记录、主机 `/tmp` 与 `D:\Temp` 均无）。三项替代分解照贴在第六节；**单位不同不能相减**。

## 一、口径三条

1. **语料**：`test/cases/opt` **全量**，本尖 **247** 个 `*.cml`。其中 **209** 个的基础运行（`camel f.cml std::gir`）返回 0；**38** 个非零并**单列**、不进分母：故意的故障用例（如 `camel_passes/fold_fault.cml` 的 `DivisionByZero`、`effects/fold_keeps_inner_fault.cml`）、缺数据文件的（`load_npy` 一类）、以及两个真实诊断（`SemanticDiag::ClosureAssignsCapturedName`、`SemanticDiag::EntryModuleMissingMain`）。**`too_large`（dump > 8 MB）0 个**。
2. **比的对**：Camel 写的 pass 对它的 C++ 同遍 —— `opt::fold|cse|dce|inline` 对 `std::cxx::fold|cse|dce values_only=true|inline`，与 E3 原名一致。**7 格** = fold/cse/dce × {`plain`, `after_inline`} + inline/plain（`after_inline` 已经内联过一次，再叠 inline 会内联两遍，不做）。
3. **比较器按内容读**：`test/tools/cml_roundtrip.py`（本树、未改一行）。`signature` 与节点的 `type` 是文档自己表里的下标，检查器按结构解析——一个类型是"从节点走到的一个顶点、按它是什么比"，一个 `g<i>` 是"走到那张图顶点的一条边"，所以**编号不同而内容相同的两份文档判等**。

> **这是测量口径，不是修法。** 第五节 `numbers_only` 那个桶不是"被修好了几条"，是"按内容读的比较器不再把它算成差异"；把它读成修复记录，就把一次口径变更记成了内容变更。

## 二、① 一致比例与分母

分母拆法（缺一节就对不上数）：**247** 个程序 − **38** 个基础运行非零 = **209** 个能比 · 209 × **7 格** = **1463** 个格 · 1463 格展开成 **5110 个函数对**。

### 函数级（一个 `subgraph cluster_F..` 算一个函数）

比较器 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（测试套件自带的那个，未改，由 `e3_compare.mjs` 逐对调用）。

**合计 `4635 / 5110 = 90.70%`**。逐格：

| 格 | 本尖（`16983cd4dc`） | 上一轮同口径（`7f6a7c7c13`） |
| --- | --- | --- |
| fold / plain | 637/726 = 87.74% | 630/717 = 87.87% |
| fold / after_inline | 567/733 = 77.35% | 531/687 = 77.29% |
| cse / plain | 697/726 = 96.01% | 688/717 = 95.96% |
| cse / after_inline | 654/733 = 89.22% | 609/687 = 88.65% |
| dce / plain | 726/726 = 100.00% | 721/721 = 100.00% |
| dce / after_inline | 729/733 = 99.45% | 726/728 = 99.73% |
| inline / plain | 625/733 = 85.27% | 614/719 = 85.40% |
| **合计** | **4635/5110 = 90.70%** | **4519/4976 = 90.82%** |

上一轮那一列是同一套函数级口径的旧读数，可相减：**−0.12 pp**，分母多了 134 个函数对（多 2 个程序），逐格漂移在 ±0.6 pp 内（最大 cse/after_inline +0.57 pp，dce/after_inline −0.28 pp）。这一列**不受**比较器口径影响——DOT 比较器本来就按结构读，编号从不参与。

### 文档级（整篇 canonical 文档）

- **字节相等 `1088/1463 = 74.37%`**；
- **按内容相等 `1089/1463 = 74.44%`**（多出来的那 1 格就是第五节的 `numbers_only`）。

> 两套单位都成立。**进论文必须选定一个**：函数级回答"逐函数的图一样不一样"，文档级回答"整份规范文档一样不一样"，它们的分母（5110 对 vs 1463 格）差 3.5 倍，混着引必然对不上。

## 三、② 按根因分组

桶名与定义照 `D:\Temp\e3-probe\scripts\e3_pairs.py` 的 docstring 抄（那是这次读数的脚本）：

```
Root causes, one bucket per cell (everything but the first and the last line is a difference)
    equal            bytes equal
    numbers_only     bytes differ, content equal (the ruling's bucket; see above)
    graph_changed    content unequal and the DOT node bag differs: the two stages produced graphs
                     with different nodes/operators/values
    wiring_changed   content unequal, the DOT node bag is the same, the inputs/edges differ
    missing_function a function is on one side only
    content_only     content unequal but the DOT per-function checker sees no difference at all: the two
                     comparators disagree, and this reading does not say which of them is right
    too_large / budget / compile_failed / pass_failed
                     no comparison was possible; named separately, never counted as agreement
```

格级 1463 格的分布：**`equal 1088` / `graph_changed 347` / `wiring_changed 14` / `missing_function 6` / `content_only 7` / `numbers_only 1`**（另有 38 个 `compile_failed` 程序单列）。

| 桶 | 白话 | 一个例子 |
| --- | --- | --- |
| `graph_changed` 347 | 两边对同一处做了不同的变换，产出的节点/算子就不一样——不是排版差异。 | `adb67e081/rc00_seed27.cml` `inline/plain` 的 `main`：`camel+1 FUNC:k21` 对 `native+1 DATA:Function(graph=__g_65__…)`；`rc03_seed30.cml` `fold/plain` 是 `camel+1 JOIN` 对 `native+1 BRCH`。 |
| `wiring_changed` 14（全在 inline/plain） | 算子集一样，接线不同。 | `e9/rc07_seed140.cml` `inline/plain` 的 `main`：`edge count mismatch: actual=61, expected=70`。 |
| `missing_function` 6 | 一个函数在一侧整份没有。 | `adb67e081/rc04_seed72_within_call.cml` `inline/plain`：`__g_63__$lift0` 报 `missing on the camel side`。 |
| `content_only` 7 | 内容不等价，而 DOT 的函数级比较器两侧都判 iso：两个比较器严格程度不同。 | 见第四节（单列，建议交写侧看）。 |
| `numbers_only` 1 | 同一张图，只是表格编号/顺序边不同。 | `camel_inline/order_edge.cml` `fold/after_inline`：文档级 `EQUAL: … (56 vertices, 202 edges)`，而 DOT 侧同格 `main` 是 `edge count mismatch: actual=56, expected=60`。 |

`numbers_only` 这一条把"口径差"落到了具体机制上：**规范形把 `sync`/`order` 边按有序对折成一条**（`test/tools/cml_roundtrip.py` 开头那段自己的说明），所以 DOT 里能看到的 4 条顺序边，在规范文档里没有差别。

> **不能拿旧四桶的 24 条与新桶相减。** 旧四桶（`graph_changed 222 / kinds_changed 19 / carried_changed 70 / order_or_numbers_only 24`）出自 `lane-misc` 自建的探针，那支探针**没有进仓库**（第六节），分母 `1085` 与桶的判据都无从复算；本页的桶是另定的，名字相近不代表同一个判据。

### 函数级（同一个 DOT 比较器，475 个不一致对）

`5110 − 4635 = 475` 个不一致对，按原因分三类：**节点集不同 449 / 只有接线或顺序不同 19 / 一侧缺函数 7**。

## 四、`content_only` 7 格：建议交写侧看，本读数不断言是缺陷

- 7 格**全部来自同一个程序** `test/cases/opt/generic/specialize_dim_name_recursion.cml`（该程序的 7 格全中）。
- 文档级读数：`DIFFERENT: the two canonical documents are not equivalent`，检查器给的第一处差异原文是 `a structural class has 1 vertex/vertices on the left and 0 on the right`，左边是节点 `n17`（带 4 个输入）在右侧没有等价物；两侧各 3 张图、30 个节点。
- 同一格 DOT 侧：三个函数（`main` 与两个被调函数）**全部 iso**。
- 不是抖动：该程序两侧**各连跑 3 次 md5 不变**（camel 侧 `5975b9b97791fda5520292e7437146eb`、native 侧 `1651439b274bf591bac52d47812a2288`），且各自自比 `EQUAL: … (46 vertices, 156 edges)`。

读数就到这里。**两个比较器不同源（一个读 DOT、一个读规范文档），哪一个对，本页不判**——判它需要写侧看 `n17` 这个节点为什么在规范文档里没有等价物。**建议交写侧看，本读数不断言是缺陷。**

## 五、③ 运行时间比

两件事分开说，因为它们回答的问题不同。

**(a) 同遍全程墙（过 pass、不执行程序）——能进论文的那半句。**
31 个抽样程序（stride 8）、26 个能跑、**104 格**（4 stage × 26），每格三面交错各 3 轮取中位：**`camel/native` 中位 `4.07×`**，IQR [4.07, 4.73]，范围 1.31–5.93；逐 stage 中位 fold 4.12 / cse 4.14 / dce 4.15 / inline 4.05；绝对墙中位 native **0.042 s** / camel **0.182 s**。这个数远在噪声之外，**可分辨**。

**(b) 只量 canonical 那一遍——仍分辨不出。**
做法（这一轮新加的埋点）：同一格跑两种形式，`A` = `f <passes> std::nop`（只过 pass），`B` = `f <passes> std::jgir canonical=true std::nop`（再过规范编号 + 写文档），`B − A` 就是 canonical 那一遍；同样三面交错各 3 轮。结果：camel 侧 Δ 中位 **+0.80 ms**、native 侧 Δ 中位 **+0.70 ms**，而 **104 格里有 45 格算出负差**（带规范那一遍反而更快）⇒ 差值小于这台仪器的分辨力。

> 缺的那一处埋点：**进程内计时**——进 `CanonicalWalk` 前后、写文档前后各取一次 CPU 时间。命令行的墙钟给不出这个数，这需要改测点；**缺在第一步**，不是多跑几轮能挤出来的。

**(c) 与上一轮 `13.29 s vs 13.33 s = 0.997` 的关系。**
那一次量的是"整程序跑一遍"（13 秒里 pass 是零头，多半是 VM 执行），这一次量的是"过 pass、不执行"。**两者既不能互相印证，也不能互相替代**——论文里引用必须分开写，否则会拿"整跑没变慢"去替"这一遍没变慢"。

## 六、⑤ 与上一轮 `750/1085 = 69.12%` 的差：这一项做不完

**缺的是那支探针本身。** 找过的四处都是空的：

- `git log --all -- 'test/cases/probe/e3_*'`：无任何记录；
- 主机 `/tmp` 全量 grep `order_or_numbers_only`：无命中；
- `D:\Temp`（`e3-run`、`e3-archive`、`cc2027-rq2`、`misc`）：无副本；
- `D:\Projects` 各树：无。

`lane-misc` 的 E3 探针**没有进仓库、也不在主机上**，所以分母 `1085` 与旧四桶（`222/19/70/24`）都无法逐单位重算。**这一项做不完，缺在第一步**——要有差，得先把那支探针补进仓库再重跑；**在那之前本页不用估算填这一格。**

三项替代分解，都在本尖同一棵树上量，分开写：

- **(a) 比较器口径变了**：函数级 **0**（DOT 本来就按结构读，编号不参与）；文档级 **+1 格 / 1463（+0.07 pp）**，就是 `numbers_only` 那一格。
- **(b) 崩溃修好了**：上一轮 15 个 `camel_fail` 格（fold/plain 1、fold/after_inline 5、cse/plain 1、cse/after_inline 5、inline/plain 3），这一轮 **0**；4 个原崩溃程序（`generic/fold_constant_loop.cml`、`fold_constant_loop_effect.cml`、`interval_bounds_computed.cml`、`interval_bounds_constant.cml`）**各出 7 格 = 5 `equal` + 2 `graph_changed`**。第 5 个 `generic/hang_branch_00017.cml` 这一轮落 `compile_failed`，原文 `load_npy: npy 'test/cases/opt/generic/hang_branch_00017_par_0.npy': cannot open file`——数据文件按 cwd 相对路径找不到，**不是崩溃**。
- **(c) 内容变了**：函数级 90.82% → 90.70%（**−0.12 pp**），分母 +134 个函数对（+2 个程序），逐格漂移在 ±0.6 pp 内。

> **单位不同不能相减**：旧页的 `750/1085` 单位是"程序 × 变体 × 函数"，本页的格是"程序 × stage × 变体"，函数对是第三套；把 `750/1085` 减 `1089/1463` 得到的数没有意义。

## 七、provenance 与负载

- **`[provenance]`** tip `16983cd4dc`（`origin/integration`）；主机 checkout `/home/zjwei/camel-work/e3int`（`git status --porcelain` = 0 行）；install `/home/zjwei/camel-work/e3int/out/latest`，`bin/camel` md5 `922473ae8d59b942b385bc3a95236687`，**04:13 构建**，`BUILD_EXIT=0`，build 30.9 s；`tier`：**无**（不经计划运行器，直接调 `bin/camel`，所以 `[SUMMARY]`/`RUN_EXIT` 不适用；这是读数类运行，不是用例类运行）；`jobs`：扫语料 8、计时 2；`dirty`：0。
- **`[load]`** 扫语料时 1 分钟负载 `48.71 / 51.36 / 56.68`（04:19）；计时期间每轮都记了负载，范围 **28.41–47.84**（原文在 `e3_canon_time.jsonl` 的 `rounds[].load`）。比较类读数与负载无关（同一台机上两个进程的确定性比较），只有时间读数受影响——所以 (a)(b) 两栏按"负载高、不可与安静机读数比"处理。
- **脚本改动**：**仓库内 0 个文件**（本页所在提交只加这一页 + 重生成的索引）。探针是新文件，在 `D:\Temp\e3-probe\scripts\`：`e3_pairs.py` 12539 B、`e3_canon_time.py` 5791 B、`common.py` 4808 B、`e3_compare.mjs` 3761 B；归档 `D:\Temp\e3-archive`（`git status --porcelain` = 0 行）**原件未动**，读数是副本。写页时给 `e3_pairs.py` 的 docstring 补了 `content_only` 一条定义（第三节所抄的那段），**脚本代码未改一行，故读数不变**。
- **结果在哪**：`D:\Temp\e3-probe\results\16983cd4dc\` —— `e3_pairs.jsonl` 1501 行（1463 格 + 38 条 `compile_failed`）、`e3_pairs_functions.jsonl` 5110 行、`e3_pairs_summary.json`、`e3_canon_time.jsonl` 109 行、`e3_canon_time_summary.json`；主机同路径 `/tmp/e3-probe-16983cd4dc/results/16983cd4dc/`。临时树已 `worktree remove --force` 摘除。

## 八、这一页里哪句是读数、哪句是推断

- **读数**（可复算）：第二、三、五、六节的每一个数、每一段检查器原文、每一个 md5、每一条 `[provenance]`/`[load]`。
- **口径**（本页选定的读法，不是读数本身）：第一节第 3 条（按内容读）、第二节"必须选定一个单位"、第三节的桶名与定义。
- **推断/建议**（未验证，不许当事实引）：第四节的"两个比较器不同源"是**观察**，"哪一个对"是**未判**；第六节 (a)(b)(c) 是**在本尖上的分解**，不是与上一轮的同单位差。