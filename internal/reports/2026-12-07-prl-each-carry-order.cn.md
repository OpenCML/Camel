# prl-each：EACH 携带顺序，写下的词不再回退（交回）

枝 `lane/prl-each-no-fallback`，基点 `4eeced5db0`（= `origin/integration` 尖）。**整枝合，不许只合前一笔**：

| 提交 | 内容 | 读数 |
|---|---|---|
| `c26715fd15` | 写下的 `each`/`find`/`race` 不再回退成有序 LOOP；删 `EachFallbackToOrderedLoop`、`eachBodyWrite`、`EachRef/EachBody::unordered` 及其全部读者；`std::cml` 一律印词形 | 25 文件 `+130 −349` |
| `bb93caef54` | EACH 改判"替它的区域站着"（`CarriesOrder::WithRegion`）：`is_chain_statement`、`nodeStandsForItsRegion` 两处、`takesNoOrder`、`writings_deletion` 同一答案；新增"写不被 DCE 拿走"的用例 | 8 文件 `+94 −51` |

**为什么不能拆**：第一笔撤掉了 commit 对 EACH body 里写的拒绝，第二笔才有意义——中间态里 pass 能看到"带身体写的 EACH"，而图模型仍把它当值（DCE/重排可能丢写），那是个真窗口。第二笔的提交消息里逐条写了"为什么这样就丢不了写"。

本车道**未构建、未起 `camel-remote`、未推**；全部结论来自静态检查（grep 每个读者、`diagnostics-catalog --check/--verify-doc`、`scripts/format.js` 只格式化改动行、`toml-lite` 解析）。

## 下一批要跑的

- 新用例三条（`test/cases/opt/effects/each_round_effect_kept.cml`）：`opt.effects_kept` 的 `each_round_effect_kept.reference` / `.opt` / `.shape`
- `opt/each_node`、`opt/each_find_value_slot`
- `feat/linear` 的 `order_edges`、`order_edges_regions`、`sync_order`、`effects_model_edges`
- `opt/edges`、`opt/sync_chain`

## 同问题未动

两处问的是同一个问题（"这个节点在顺序里有没有位置"），都只认 BRCH/LOOP，本笔没改，**因为答错的后果是"拒一条合法边"，不是丢写**：

- `src/stdlib/std/cxx/opt/generic/generic.cpp` `:1567`（跳过 LOOP 作为不能接 wait 的端）与 `:1580`（不该等的一端列了 Brch/Loop/Gate）
- `src/stdlib/tiles/src/region_outline.cpp` `:183`（outline 编码器保区域所有者的 order）

**不在前端直出的图里跑**：两处都只在某个 pass 自己改写过的草稿上被问到，前端直接产出的图不经过；要动它们应跟对应 pass 的用例一起改。

## 已转给别的车道

`test/plans/feat/consistency/comprehension.plan.toml` 的 `:306-316 each.effect_joins_follow_the_word`、`:322-332 each.range_rounds_are_walked`，以及用例 `each_effect_joins.cml`、`range_rounds.cml` 的 doc 注释，钉的是"写下的词回退成 LOOP、按轮序打印"这条已废行为；文件属 `task-20` 车道，已由负责人转给它按"期望过期"处理。

## 合并位注意

- `test/selection/coverage-table.json`：它的 `plans` 摘要覆盖本笔改过的 plan，须在**合并后的树**上重生成；本车道没烘（本树重生成会连带丢掉只存在于主树的 `internal/tools/token-pool/SPEC.cn.md`，files 9430→9429，属无关漂移）。
- `docs/reference/camel-for-ai-diagnostics.md`：由 `scripts/camel-for-ai.mjs` 在宿主连构建重生成，仍列着已删的 `EachFallbackToOrderedLoop`。

## 其他

- `benchmarks/parallel/cases/each_vs_map_timed.cml:8-11` 的 `call` 形读数失效（写下的 `each` 不再回退成有序循环），要整宽票重测；本车道按令未改 benchmark。
- `scripts/diagnostics-catalog.mjs:1576-1578` 是历史叙述（那晚 19 码），按令保留。