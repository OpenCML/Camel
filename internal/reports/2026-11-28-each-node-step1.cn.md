# EACH 第 1 步：节点与体区域（交回）

计划页：`internal/plans/2026-11-28-each-node.cn.md`。这一步按计划页**第 1 步**做：节点 + 体区域 +
`nvm` 之外的编码/提交检查，只 `map`/`filter` 的汇合方式，`reduce` 不碰；换底用的 integration 已经
把计划页本身收了进来，所以页按仓库里的正式文件引用（不再引 `origin/fsh-dev`）。

树/枝：`D:\Projects\Camel-wt\perf`，`lane/each-node`。

## 判据与原文

**① 三份文档各含 EACH 节点。** 单测 `test::each_node`（`src/stdlib/test/each.cpp`）用 Draft 造
EACH + `EachBody` 体区域，先提交（体里只读），再从**提交后**的图上读三份文档，各自截出行文：

```
EACH_JGIR           "kind": "EACH", |           "label": "EACH", |           "kind": "each_body",
EACH_CANONICAL           "kind": "EACH", |           "kind": "each_body",
EACH_DOT     N0E [label="EACH", type="EACH", value_type="i32"];
```

**② 提交拒绝，且带位置。** 同一单测第二个 draft 在体区域里放一个写共享资源的 OPER
（`:io/println`，写 `console`），提交被拒：

```
EACH_REFUSED node 6 of graph '__root__' (:io/println), in the body of an EACH of graph '__root__', writes (write console): the rounds of an EACH have no order against each other, so this one access is the same access in every round and no data edge, sync edge, order edge or region's GATE input could make one round wait for another -- the body may read a shared resource but not write it position=1 at=test/cases/smoke/core/prl_scheduler.cml:8:0 code=
EACH_RESULT documents=ok refused=yes position=yes diag=no
```

拒绝走的是**既有的"冲突访问必须有先后"规则**，没有另加一条：`resources.cpp` 把 `EachBody` 判成
自己的区域（`judgedRegionOf`），并在配对读之前先问"体里的写"——因为 EACH 的轮与轮之间没有先后，
要配的是这次访问和它自己，配对读问不了（它跳过 `stands` 相同的对）。理由写在拒绝里（"各轮无先后"），
位置来自写节点自己的 origin，解析成案子里的一处（`prl_scheduler.cml:8:0`）。

`diag=no` 是事实：这条拒绝从 `commitChecked()` 抛出的异常文本里拿到，`rtmDiags()->count()` 在提交前后
没变（这一步没有把拒绝塞进诊断容器）；位置靠在 origin 上断言，不靠容器里的 range，所以"带位置"这条
是成立的，容器那一路留给需要它的那一步（第 2 步的执行路径会先要求诊断可读）。

**③ `feat/trans` 对基线 0 新增红。**

基线：`origin/integration:internal/reports/2026-11-28-promotion-90-reds.tsv`（129 行）。这一跑 16 个
plan 文件、105 条用例、4 条 FAIL，四条**逐名都在** 129 行里：

```
trans.pass_dump	dump_after_each_pass
trans.effect_trace	macro_body_effect_stage
trans.source_spelling	every_generator_writes_source_the_parser_reads
trans.spelling	canonical_pairing
```

结论：0 新增红，0 变绿（四条原本红）。这一跑 `perf exit 1`（因为有既有红），按口径原样报。

**④ 构建与树。** `BUILD_EXIT=0`（`BUILD_SECONDS=435.6`，换底后的整棵树），`dirty 0`。
两行 `rev-parse`：

```
HEAD                = fce7d3c4be65b183bd990d7d4bb3084e0be37760
lane/each-node      = fce7d3c4be65b183bd990d7d4bb3084e0be37760
origin/integration  = 02612ac786b41d0cb3c5b9a87733ba60522891f8   (换底时的尖)
```

换底完成后 integration 又前进到 `02c97c4f4cf54bf8796899935c6ad91d10a34736`（别的车道并入），要不要再换
一次由负责人定；这条车道只接了 integration，没有把别的分支合进来。

`git diff --numstat origin/integration...HEAD`（21 个文件，582+/37-）：

```
30	27	src/compile/include/camel/compile/gct/types.h
2	0	src/compile/src/gct/types.cpp
5	0	src/kernel/graph/draft_view.cpp
5	0	src/kernel/graph/gc_graph_view.cpp
9	5	src/kernel/graph/graph_view.h
7	0	src/kernel/include/camel/runtime/draft.h
37	1	src/kernel/include/camel/runtime/graph.h
13	0	src/kernel/include/camel/runtime/node_kind.h
2	0	src/kernel/include/camel/runtime/oper_shape.h
13	0	src/kernel/runtime/draft.cpp
15	0	src/kernel/runtime/draft_construct.cpp
19	3	src/kernel/runtime/graph.cpp
62	0	src/kernel/runtime/resources.cpp
1	0	src/stdlib/graph/regionkind.cpp
6	0	src/stdlib/std/gir/dot/graphviz.cpp
8	0	src/stdlib/std/gir/gir_metadata.cpp
1	1	src/stdlib/std/gir/json/gir.cpp
2	0	src/stdlib/std/gir/json/gir_canonical.cpp
283	0	src/stdlib/test/each.cpp
32	0	src/stdlib/test/include/camel/passes/test/each.h
30	0	test/plans/feat/opt/each_node.plan.toml
```

## 做了什么

- **两种 kind 面**：`GCNodeKind::Each = 16`（`runtime/node_kind.h`，编号不重排：格式按字节）与 GCT
  `NodeKind::EACH`（`compile/gct/types.h`，`to_string` 同步）；视图面 `NodeKind::Each = 9` 与
  `RegionKind::EachBody = 4`（`graph/graph_view.h`）。
- **体区域**：`GCRegionKind::EachBody = 6`（`runtime/graph.h`）；`GCRegion::owner` 的注改成"BRCH、LOOP 或
  EACH 节点"；`graph.cpp` 的区域校验把 `EachBody` 算作有 owner 的控制区域（否则第 1 次提交就报
  "owner does not fit its kind"）；`branch_arms` / `gc_graph_view` / `draft_view` 的区域映射各加一条。
- **载荷**：`EachJoin{Position, Keep}` + `GCEachRef`（8 字节，与 `GCLoopRef` 同形）+ `GCEachBody`；
  `graph.cpp` 的载荷字节数与拷贝各一条；`GraphDraft::addEachNode` / `eachBodyOf`，冻结图侧
  `GCGraph::eachBodyOf`。
- **名字表**：`oper_shape.h` 的 `nodeKindName` 加 `EACH`；区域名 4 处（`gir_canonical.cpp`、
  `gir.cpp` 的数组、`graphviz.cpp` 两处、`graphmod/regionkind.cpp`）加 `each_body` / `each body`；
  GIR 元数据（`gir_metadata.cpp`）的 kind 字与 label 字各加 `EACH`——三份文档就是从这里读的（原来会
  落到 `NODE`，三份文档里看不见这个节点）。
- **提交检查**：见判据 ②。
- **单测**：`test::each_node`（`src/stdlib/test/each.cpp` + 头），plan 条目
  `test/plans/feat/opt/each_node.plan.toml`（两条：文档里各有节点；体里写被拒且带位置）。跑在
  `test/cases/smoke/core/prl_scheduler.cml` 上——pass 要一个带 call 的案子（新的 println 要接一个同步边
  才和案子自己的 console 写有先后，这是既有规则，不是我加的）。

## 没做（红线）

第 2–6 步都没碰：`nvm` 执行、字节码循环、`prl`、`loop` 头状态可选、库与推导式、`:mark/*_arr` 与
`unordered_` 一族、求导与融合。`prelude.cml` 没动，`reduce` 没动，`map`/`filter` 没动，没 push。

`internal/plans/...` 的引用现在能在 integration 上解析（`node scripts/check-doc-links.mjs --citations`
在换底后的树上：`1259 of 1259 symbol citation(s) verified, 2710 path citation(s) across 7317 file(s)`，
exit 0）。

## 留给下一步的话

- **EACH 今天的产生者仍是 0**：这一步只有模型（节点、体区域、载荷、编码、提交检查）和一个测试用的
  产生者。第 2 步才有执行路径（`nvm`），第 3 步才是推导式降成 EACH，第 5 步（`prl`，范围以新版计划页
  为准）才有库构造。
- 计划页新版是 **9 步**，`EACH` 只剩**两种**汇合方式（按位置收集、按位置保留）；这一步的 `EachJoin`
  就按这两条留的，`find`/`any`/`all`/`reduce` 不是汇合方式。
- 第 5 步 = `prl`，范围以新版计划页为准（负责人改完 3.6 与计划页之后再定，这里不钉数字）。
- 第 9 步的性能验收（`benchmarks/parallel/cases/merge_sort.cml` 改成纯 Camel、`prl` 相对 `nvm` 有加速）
  **不在本步**；负责人另派的"新增 `benchmarks/parallel/cases/merge_sort_pure.cml`"由 `cap-probe` 写文本、
  这条车道落仓库，文本还没到，未落。
- 证据一条（不是缺陷）：今天 `[f(x) for x in 0..3]` 里放 `println` **不会被拒**——它走
  `:mark/map_arr`，没有"各轮无先后"的区域可言。这正是第 1 步需要 C++ 单测的原因：模型先有，拒绝才有
  地方发生。