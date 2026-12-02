# 问题页三分类（`D-1201-047` ⑤）

> 逐页读正文（不是读页首状态）后分类。**47 个问题页**，`internal/questions/README.md` 是索引、不计入。
> 结论先说：**绝大多数已经在通道里答过**——40 页的答复正文都写在页末，真正还开着的只有 7 页（6 页卡着活、1 页可以冻结后再说）。
> **另有 11 页页首写着"待裁 / 等负责人"、页末却已有答复**，只读抬头会误判；这 11 页的页首已在这一轮改成"已答"。

## a 类：已在通道里答过、答复原文已在页内（40 页）

**处置**：这 40 页**整页挪进 `internal/questions/reviews/`**，并在页首标"已答"；`internal/questions/README.md` 由
`node scripts/check-doc-links.mjs --questions-index --write` 重新生成（手改会被下一次生成覆盖）。
**答复原文**：40 页**全部**有正文，没有只写"见 `D-xxxx`"的页，因此不需要补抄。

### 带编号裁决（9 页）

| 页 | 裁决 | 答复要点 |
| --- | --- | --- |
| `2026-12-01-two-rulings-on-numbers-we-cannot-own` | `D-1201-044` | coverage-table 的红现在就修，派给 misc |
| `2026-11-29-may-a-canonical-document-compare-type-numbers` | `D-1129-007` | canonical 文档不比类型号 |
| `2026-11-27-who-erases-what-a-rule-dropped` | `D-1127-18` | 被丢操作数的链位随它的替身走 |
| `2026-11-27-does-a-pure-function-see-its-reads` | `D-1127-1` ⑨ | `pure` 允许读 |
| `2026-11-27-does-a-type-table-belong-to-a-context` | `D-1127-1` ④ | 同意甲，不改身份口径 |
| `2026-11-27-does-an-edit-blocks-root-need-a-module` | `D-1127-1` ③ | 按 A |
| `2026-11-27-how-does-a-handle-type-name-become-visible-in-a-block` | `D-1127-1` ③ | 已裁定，按 A |
| `2026-11-27-where-a-block-root-handle-comes-from` | `D-1127-1` ③ | 按 A |
| `2026-11-27-where-a-blocks-root-gets-the-module-that-declares-its-operator` | `D-1127-1` ③ | 按 A |

### 无编号裁决 / 负责人答复（31 页，按答复日期）

- **2026-11-24（1 页）**：`deleting-known-fail-ends-when-would-unmake-11-marks`（"不删"，承 11-21 裁定）。
- **2026-11-25（6 页）**：`can-a-native-declaration-carry-a-constas`（选默认 (b)）、`not-a-constant-and-out-of-range-are-one-answer`、`an-identity-entry-for-a-reader-the-view-cannot-serve`（按默认 A，维持现状）、`does-importing-a-module-add-graphs-to-the-entry-program`、`range-methods-outside-prelude`（另引 `D-1124-60`）、`what-a-compiler-written-conversion-does-when-the-pair-is-not-safe`（3 与 1 结合）。
- **2026-11-26（1 页）**：`oper-uri-readings`（算子按编号认缺件，不是语义）。
- **2026-11-27（6 页）**：`does-a-call-on-a-copy-count-as-the-same-instance`（甲）、`does-a-range-enter-a-type-variable-as-an-array`（甲）、`may-a-value-specialization-specialize-a-copy`（不允许嵌套）、`should-a-forwarded-element-function-still-be-reported`（该报）、`should-a-module-renames-graph-identity-be-one-digest`（不重录摘要）、`should-opt-say-that-it-skipped-an-optimization`（保持现状）。
- **2026-11-29（14 页）**：`a-law-cannot-pass-the-shape-of-its-answer`、`is-a-borrowed-frame-a-root-of-the-thread-that-mutates-it`、`is-a-transpose-member-only-for-homogeneous-bodies`（㈡）、`is-an-undetermined-exit-a-void-exit`、`is-inline-three-parameters-or-two`（A）、`is-the-entry-value-visible`（写出）、`must-a-loop-over-a-constant-range-be-refused-under-jvp`（不该拒绝）、`must-a-transform-read-the-canonical-order-or-a-drafts`（都不取）、`must-lift-keep-an-operator-s-angle-parameters`（甲；实测推翻了前提，页内有更正）、`should-a-busy-device-be-a-pass-internal-error`（不该）、`should-available-mean-the-device-is-missing-or-the-device-is-busy`（保持两态）、`two-entries-and-one-discarded-value`（两问都由现行规则定；**§3 注释出处未结案，页内明写不替它结案**）、`fsh-dev-remote-script-line`（这一节已经全解，是复核不是裁决）。
- **2026-11-30（3 页）**：`should-a-variant-carry-a-function-type`（选 (i)）、`what-is-the-text-of-a-function-value`（打签名）、`where-the-wait-goes-after-the-splice`（选 (c)，删除时照 (b)）。

### 页首与页末矛盾的 11 页（这一轮已改页首）

`edit-blocks-root`、`value-specialization`、`forwarded-element`、`module-renames`、`opt-skipped`、`transpose-member`、
`undetermined-exit`、`loop-constant-range`、`busy-device`、`available-mean`、`family-variants`
—— 页首原文都是"待裁 / 等负责人回答"，页末已有答复。**判过一次：这不只是文字问题**——只读页首会把已答的页当成还开着，反复派活。

## b 类：卡着在跑的车道或读数（6 页，按挡住的活多少排）

| # | 页 | 卡在哪 | 一句 |
| --- | --- | --- | --- |
| 1 | `2026-11-27-is-a-top-level-var-a-compile-error` | 47 个 `.cml` 用例 + `feat/parse` 的 `ast_hashes` 金标 + `feat/effects`/`feat/compile` 的期望；计划页里的 S8；车道已按页内那句"我停在这里不动代码"停手 | 顶层 `var` 是编译错误还是模块资源 |
| 2 | `2026-11-24-what-transforms-and-autodiff-cannot-read-on-the-view` | `lane/3a-transforms-autodiff` 的剩余迁移与 **112 / 40** 两个判据数；页内点名的两笔最大可回收（`Program` 侧 13 行、ctrl/order 边 + 含 JOIN 的记录查询）都还没做 | 视图答不出的 28 处 |
| 3 | `2026-11-23-does-the-view-answer-the-kernels-argument-order` | 11 个文件、19 处调用点的签名钉在 `GCGraph` / `GraphDraft`；是 `fact.cpp#Source` 去掉最后一个三目的前提 | 视图要不要直接答算子的实参次序 |
| 4 | `2026-11-23-is-this-node-a-real-oper-record` | `C-1123-55` 阶段 3a 的 `stepsOf` / `Source`；缺了会静默改"数不数 CAST"的读数 | 真 OPER 记录由视图答还是读者拼两步 |
| 5 | `2026-11-23-does-a-graph-view-name-the-graph` | `isRuleSide` 三处调用点改收视图 + `input-views` 那一格 | 图的名字在不在视图上 |
| 6 | `2026-11-27-is-a-rewrite-transaction-per-graph-or-per-program` | `feat/opt/cxx_isolation` 的 `cse.by_camel`、`fold.by_camel` 两条红与"事务作用域"那句断言；页内自己写**不阻塞 develop** | 事务按图还是按程序 |

## c 类：冻结后再答（1 页）

`2026-11-26-a-block-name-need-not-sort-its-statements` —— 页内已写"待定，不立项""按不急处理"。

## 这一轮实际做了什么（可核）

- `git mv` **40 页** → `internal/questions/reviews/`（30 纯改名 + 10 改名并改页首状态）；
- **11 页页首**从"待裁 / 等负责人"改成"**已答**（答复原文见末节；本页已归档到 `internal/questions/reviews/`）"；
- `internal/questions/README.md` 由 `check-doc-links.mjs --questions-index --write` 重新生成（现目录里剩 7 页待答）；
- 分类是**逐页读正文**得来的，不是读页首：否则那 11 页会被误判成待答。