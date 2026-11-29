# 待裁索引

> 一页一问。作者把读过的页整体挪进 `reviews/`；这里只放**还在等回答**的页。
>
> 这一页由 `node scripts/check-doc-links.mjs --questions-index --write` 从目录生成，不要手改：
> 规矩在 `internal/reviews/` 的裁定里，落没落地看代码和提交，不看这张表。

## 现在在等作者：46 页

| 页 | 问什么 |
| --- | --- |
| [`2026-11-23-can-a-native-declaration-carry-a-constas`](2026-11-23-can-a-native-declaration-carry-a-constas.cn.md) | 一个 native 声明能不能带编译期参数 |
| [`2026-11-23-does-a-graph-view-name-the-graph`](2026-11-23-does-a-graph-view-name-the-graph.cn.md) | 图的名字要不要在视图上，以及一份草稿答它的什么 |
| [`2026-11-23-does-the-view-answer-the-kernels-argument-order`](2026-11-23-does-the-view-answer-the-kernels-argument-order.cn.md) | 视图要不要直接答「算子的实参次序」（`kernelArgumentsOf`） |
| [`2026-11-23-is-this-node-a-real-oper-record`](2026-11-23-is-this-node-a-real-oper-record.cn.md) | 「这是不是一个真正的 OPER 记录」该由视图答，还是每个读者自己拼两步 |
| [`2026-11-23-not-a-constant-and-out-of-range-are-one-answer`](2026-11-23-not-a-constant-and-out-of-range-are-one-answer.cn.md) | 「不是常量」与「越界」现在是同一个答案 |
| [`2026-11-24-an-identity-entry-for-a-reader-the-view-cannot-serve`](2026-11-24-an-identity-entry-for-a-reader-the-view-cannot-serve.cn.md) | 给不出读取的读者，该不该有身份入口？—— `collectReachableRuntimeGraphs` 的 20 处调用点 |
| [`2026-11-24-deleting-known-fail-ends-when-would-unmake-11-marks`](2026-11-24-deleting-known-fail-ends-when-would-unmake-11-marks.cn.md) | `known_fail_ends_when` 不删：改成可判的两种形状，跑测工具每次评估 |
| [`2026-11-24-what-transforms-and-autodiff-cannot-read-on-the-view`](2026-11-24-what-transforms-and-autodiff-cannot-read-on-the-view.cn.md) | 视图答不出什么：`transforms` 与 `autodiff` 停下来的 28 处 |
| [`2026-11-25-does-importing-a-module-add-graphs-to-the-entry-program`](2026-11-25-does-importing-a-module-add-graphs-to-the-entry-program.cn.md) | 把模块的遍名写进流水线，为什么要把它的 205 张库图挂到用户程序上？ |
| [`2026-11-25-range-methods-outside-prelude`](2026-11-25-range-methods-outside-prelude.cn.md) | 问作者：Range 上的方法在 prelude 之外不可用，这是缺口还是写法错 |
| [`2026-11-25-what-a-compiler-written-conversion-does-when-the-pair-is-not-safe`](2026-11-25-what-a-compiler-written-conversion-does-when-the-pair-is-not-safe.cn.md) | 编译器自动插的转换遇到非 Safe 配对，应该是什么：编译期拒绝、运行时 fault、不插这个转换，还是别的 |
| [`2026-11-26-a-block-name-need-not-sort-its-statements`](2026-11-26-a-block-name-need-not-sort-its-statements.cn.md) | 块的名字不必先给语句定序 |
| [`2026-11-26-oper-uri-readings`](2026-11-26-oper-uri-readings.cn.md) | 算子「按编号认」还差两件事，缺哪一件由你定 |
| [`2026-11-27-does-a-call-on-a-copy-count-as-the-same-instance`](2026-11-27-does-a-call-on-a-copy-count-as-the-same-instance.cn.md) | 一个值的副本上的调用，再被特化一次，算不算“同一个实例”？ |
| [`2026-11-27-does-a-pure-function-see-its-reads`](2026-11-27-does-a-pure-function-see-its-reads.cn.md) | 一个 `pure` 函数读资源，算不算“没有写”？两处口径需要作者裁 |
| [`2026-11-27-does-a-range-enter-a-type-variable-as-an-array`](2026-11-27-does-a-range-enter-a-type-variable-as-an-array.cn.md) | 一个范围能进入**类型变量**并绑成数组吗？ |
| [`2026-11-27-does-a-type-table-belong-to-a-context`](2026-11-27-does-a-type-table-belong-to-a-context.cn.md) | 类型表归谁：一个程序一份，还是进程一份？ |
| [`2026-11-27-does-an-edit-blocks-root-need-a-module`](2026-11-27-does-an-edit-blocks-root-need-a-module.cn.md) | 一个 `edit`/`view` 块的根，要不要一个模块（它的组与模板从哪来） |
| [`2026-11-27-fsh-dev-remote-script-line`](2026-11-27-fsh-dev-remote-script-line.cn.md) | 元层一行：`fsh-dev` 的 `camel-remote.ps1:2999` 让整批无法合入 |
| [`2026-11-27-how-does-a-handle-type-name-become-visible-in-a-block`](2026-11-27-how-does-a-handle-type-name-become-visible-in-a-block.cn.md) | 块体里写 `Node` 这样的句柄类型名，要谁把它带进作用域 |
| [`2026-11-27-is-a-rewrite-transaction-per-graph-or-per-program`](2026-11-27-is-a-rewrite-transaction-per-graph-or-per-program.cn.md) | 重写事务的作用域：一张图，还是整个程序 |
| [`2026-11-27-is-a-top-level-var-a-compile-error`](2026-11-27-is-a-top-level-var-a-compile-error.cn.md) | 模块顶层的 `var` 是编译错误，还是模块的资源？ |
| [`2026-11-27-may-a-value-specialization-specialize-a-copy`](2026-11-27-may-a-value-specialization-specialize-a-copy.cn.md) | 值特化能不能专门化一张副本（“副本的副本”） |
| [`2026-11-27-should-a-forwarded-element-function-still-be-reported`](2026-11-27-should-a-forwarded-element-function-still-be-reported.cn.md) | 库里的包装转发元素函数之后，原地写的那个函数体还该不该报“丢弃了值” |
| [`2026-11-27-should-a-module-renames-graph-identity-be-one-digest`](2026-11-27-should-a-module-renames-graph-identity-be-one-digest.cn.md) | 模块改名的“图身份”，该不该钉成整张图的摘要 |
| [`2026-11-27-should-opt-say-that-it-skipped-an-optimization`](2026-11-27-should-opt-say-that-it-skipped-an-optimization.cn.md) | 经 `std::opt` 跑的程序“少优化了一次”，要不要告诉它 |
| [`2026-11-27-where-a-block-root-handle-comes-from`](2026-11-27-where-a-block-root-handle-comes-from.cn.md) | 块根那个句柄，编译器从哪拿它的类型与算子 |
| [`2026-11-27-where-a-blocks-root-gets-the-module-that-declares-its-operator`](2026-11-27-where-a-blocks-root-gets-the-module-that-declares-its-operator.cn.md) | 块的根从哪里拿到「声明它那个算子的模块」 |
| [`2026-11-27-who-erases-what-a-rule-dropped`](2026-11-27-who-erases-what-a-rule-dropped.cn.md) | 规则丢掉的操作数，谁把它从链上摘下来 |
| [`2026-11-29-a-law-cannot-pass-the-shape-of-its-answer`](2026-11-29-a-law-cannot-pass-the-shape-of-its-answer.cn.md) | 律能不能把答案的形状交给算子 |
| [`2026-11-29-is-a-borrowed-frame-a-root-of-the-thread-that-mutates-it`](2026-11-29-is-a-borrowed-frame-a-root-of-the-thread-that-mutates-it.cn.md) | 问作者：一个被借给别的线程运行的帧，是"池所属那个线程的根"还是"正在改它的那个线程的根" |
| [`2026-11-29-is-a-transpose-member-only-for-homogeneous-bodies`](2026-11-29-is-a-transpose-member-only-for-homogeneous-bodies.cn.md) | 转置成员只对「对所读参数齐次」的体函数存在吗？ |
| [`2026-11-29-is-an-undetermined-exit-a-void-exit`](2026-11-29-is-an-undetermined-exit-a-void-exit.cn.md) | 「exit 尚未确定」该不该按 void 读？——同一个助手 15 处调用里，判「丢弃了值」的两处口径不同 |
| [`2026-11-29-is-inline-three-parameters-or-two`](2026-11-29-is-inline-three-parameters-or-two.md) | `inline` 是三个参数还是两个？—— 用例逐字照抄设计页的三参写法，引擎只有两参 |
| [`2026-11-29-is-the-entry-value-visible`](2026-11-29-is-the-entry-value-visible.cn.md) | 入口值该写出来，还是该丢掉 |
| [`2026-11-29-may-a-canonical-document-compare-type-numbers`](2026-11-29-may-a-canonical-document-compare-type-numbers.cn.md) | canonical 文档里该不该比「类型号」 |
| [`2026-11-29-must-a-loop-over-a-constant-range-be-refused-under-jvp`](2026-11-29-must-a-loop-over-a-constant-range-be-refused-under-jvp.cn.md) | 常量范围的 `for` 在 `jvp` 下该被拒绝吗？ |
| [`2026-11-29-must-a-transform-read-the-canonical-order-or-a-drafts`](2026-11-29-must-a-transform-read-the-canonical-order-or-a-drafts.cn.md) | 遍该读 canonical 顺序，还是 draft 的写法顺序 |
| [`2026-11-29-must-lift-keep-an-operator-s-angle-parameters`](2026-11-29-must-lift-keep-an-operator-s-angle-parameters.cn.md) | `lift` 该不该保留算子的角度参数（`mean<0,false>` 的 `0` 与 `false`） |
| [`2026-11-29-should-a-busy-device-be-a-pass-internal-error`](2026-11-29-should-a-busy-device-be-a-pass-internal-error.cn.md) | 「卡被别人的进程占着」该不该报成 `PassInternalError` |
| [`2026-11-29-should-a-variant-carry-a-function-type`](2026-11-29-should-a-variant-carry-a-function-type.cn.md) | 一个 `Variant` 该不该携带函数类型 |
| [`2026-11-29-should-available-mean-the-device-is-missing-or-the-device-is-busy`](2026-11-29-should-available-mean-the-device-is-missing-or-the-device-is-busy.cn.md) | `available()` 该回答「这台机器没有设备」，还是该回答「这张卡被占着」 |
| [`2026-11-29-two-entries-and-one-discarded-value`](2026-11-29-two-entries-and-one-discarded-value.cn.md) | 两条 fault 用例少一行输出，与一条「自称 3.9 却查不到」的注释 |
| [`2026-11-29-what-is-the-text-of-a-function-value`](2026-11-29-what-is-the-text-of-a-function-value.cn.md) | 一个函数值的文本是什么 |
| [`2026-11-29-when-does-a-family-variants-payload-type-follow-the-substitution`](2026-11-29-when-does-a-family-variants-payload-type-follow-the-substitution.cn.md) | 家族变体的载荷类型，为什么还写着替换前的签名 |
| [`2026-11-29-where-the-wait-goes-after-the-splice`](2026-11-29-where-the-wait-goes-after-the-splice.cn.md) | 内联之后，等待被搬到了哪里：卡 5 的假说被三次测量清掉，真凶在提交那一步 |

## 生成器不会删的行：260 行（页已不在 `questions/` 里）

> 这些行是从上一版的表里原样带过来的：**生成器只增不删**，页走了行也留着。
> 页搬进了 `reviews/` 的行指到那一页；树里已经没有这一页的行只留名字，不编一个指不到的目标。
> 要删哪一行是作者的编辑，删掉之后生成器不会再把它写回来。

| 页 | 问什么 | 页在哪 |
| --- | --- | --- |
| [`2026-11-02-is-a-chain-start-the-same-question-as-an-order-carrier`](../reviews/2026-11-02-is-a-chain-start-the-same-question-as-an-order-carrier.cn.md) | `nodeTakesAnOrder` 与 `isChainStatement`：一个问题还是两个？ | 在 `reviews/` |
| [`2026-11-02-the-gc-soak-step-is-not-the-eq-rewrite`](../reviews/2026-11-02-the-gc-soak-step-is-not-the-eq-rewrite.cn.md) | `gc_soak` 的那一跳不是 `!=` 改 `!(==)` 造成的 —— 作者 12:10 的机制假设被读数证伪，预算怎么办 | 在 `reviews/` |
| [`2026-11-02-what-carries-the-residuals`](../reviews/2026-11-02-what-carries-the-residuals.cn.md) | 残差用什么承载？ | 在 `reviews/` |
| [`2026-11-02-who-carries-the-chain-place-after-a-branch`](../reviews/2026-11-02-who-carries-the-chain-place-after-a-branch.cn.md) | 分支之后，链位由谁承接？ | 在 `reviews/` |
| [`2026-11-03-a-structural-nodes-chain-position-belongs-to-its-join`](../reviews/2026-11-03-a-structural-nodes-chain-position-belongs-to-its-join.cn.md) | 结构节点的链位在它的 JOIN 之后，不在它自己身上 | 在 `reviews/` |
| [`2026-11-03-does-a-mark-encode-shape-or-history`](../reviews/2026-11-03-does-a-mark-encode-shape-or-history.cn.md) | 一处标记编码的是"形状"还是"已发生过的事件"？ | 在 `reviews/` |
| [`2026-11-03-reversing-a-backward-can-only-be-pinned-when-a-loop-state-is-not-a-float`](../reviews/2026-11-03-reversing-a-backward-can-only-be-pinned-when-a-loop-state-is-not-a-float.cn.md) | 反传倒着走要能钉住，先要循环状态不是浮点标量 | 在 `reviews/` |
| [`2026-11-03-the-mean-axis-transpose-waits-for-two-upstreams`](../reviews/2026-11-03-the-mean-axis-transpose-waits-for-two-upstreams.cn.md) | `mean_axis` 的转置：一条律改不动这道墙，它等的是两个上游 | 在 `reviews/` |
| [`2026-11-03-whether-a-rank-one-rule-has-to-answer-an-open-rank-operand`](../reviews/2026-11-03-whether-a-rank-one-rule-has-to-answer-an-open-rank-operand.cn.md) | `T[]` 形参的规则要不要也覆盖 `T[..]` 的实参？ | 在 `reviews/` |
| [`2026-11-04-a-case-with-no-plan-entry-and-a-main`](../reviews/2026-11-04-a-case-with-no-plan-entry-and-a-main.cn.md) | 一个用例带着 `func main` 却没有任何计划条目：删掉，还是给它写一条？ | 在 `reviews/` |
| [`2026-11-04-a-draft-node-asked-of-the-source-graph`](../reviews/2026-11-04-a-draft-node-asked-of-the-source-graph.cn.md) | 余切类型问的是哪张图：造图节点被当成源图节点来问，回退值该不该继续静默说 `float`？ | 在 `reviews/` |
| [`2026-11-04-a-guarded-tangent-cannot-be-transposed-what-does-the-power-keep`](../reviews/2026-11-04-a-guarded-tangent-cannot-be-transposed-what-does-the-power-keep.cn.md) | `^` 的反向半读不了切向的值：那句守卫留不留，`(-3.0) ^ 2.0` 答 `-6.0` 还是 `NaN`？ | 在 `reviews/` |
| [`2026-11-04-a-member-read-is-not-a-parameter-read`](../reviews/2026-11-04-a-member-read-is-not-a-parameter-read.cn.md) | 读一个参数的成员，不是读这个参数：`transpose` 该跟到端口吗 | 在 `reviews/` |
| [`2026-11-04-a-parameter-holds-no-cotangent-on-a-two-operand-reduction`](../reviews/2026-11-04-a-parameter-holds-no-cotangent-on-a-two-operand-reduction.cn.md) | 为什么 `sqrt`/`log`/`divide` 的两腿用例停在“一个参数拿不到余切，因为没有东西用它” | 在 `reviews/` |
| [`2026-11-04-a-rank-zero-cotangent-is-read-as-a-pointer`](../reviews/2026-11-04-a-rank-zero-cotangent-is-read-as-a-pointer.cn.md) | 秩 0 的余切被当成指针读：`mean_axis_stated_t` 的端口写着 `float[..]` | 在 `reviews/` |
| [`2026-11-04-a-refusal-removed-is-a-defect-hidden`](../reviews/2026-11-04-a-refusal-removed-is-a-defect-hidden.cn.md) | 一个拒绝被拿掉之后，它挡住的缺陷就只剩读数了 | 在 `reviews/` |
| [`2026-11-04-a-struct-field-read-refused-or-copied-by-key`](../reviews/2026-11-04-a-struct-field-read-refused-or-copied-by-key.cn.md) | 一个 struct 字段读（`qq.a`）：切里按名字拒，还是把 key 抄过去 | 在 `reviews/` |
| [`2026-11-04-axis-reductions-state-their-extents`](../reviews/2026-11-04-axis-reductions-state-their-extents.cn.md) | 轴归约的结果类型：把声明退掉交给推导，还是留着声明另开一条路？ | 在 `reviews/` |
| [`2026-11-04-can-a-pass-build-the-graph-a-transform-hands-out`](../reviews/2026-11-04-can-a-pass-build-the-graph-a-transform-hands-out.cn.md) | `autodiff` 能不能在改写时自己把 `split` 造出来的那个值造出来？ | 在 `reviews/` |
| [`2026-11-04-does-a-build-gated-case-count-as-a-name-pin`](../reviews/2026-11-04-does-a-build-gated-case-count-as-a-name-pin.cn.md) | 只在 no-JIT / arm64 构建里才跑得到的用例，算不算把这条码按名字钉住了？ | 在 `reviews/` |
| [`2026-11-04-does-a-call-stand-on-its-callees-lin-or-on-its-body`](../reviews/2026-11-04-does-a-call-stand-on-its-callees-lin-or-on-its-body.cn.md) | 一条**静态具名**的调用，转置时站哪儿：被调函数的 body，还是它的 `lin`？ | 在 `reviews/` |
| [`2026-11-04-does-a-closure-members-cotangent-have-a-slot`](../reviews/2026-11-04-does-a-closure-members-cotangent-have-a-slot.cn.md) | 闭包成员的余切应不应该有一个槽？ | 在 `reviews/` |
| [`2026-11-04-does-a-graph-version-outside-the-roots-keep-its-static-values`](../reviews/2026-11-04-does-a-graph-version-outside-the-roots-keep-its-static-values.cn.md) | 不在根里的图版本，谁来更新它的静态区？ | 在 `reviews/` |
| [`2026-11-04-does-a-product-transpose-still-need-a-zero-carrier`](../reviews/2026-11-04-does-a-product-transpose-still-need-a-zero-carrier.cn.md) | 乘积的转置还要不要一个零载体？ | 在 `reviews/` |
| [`2026-11-04-does-a-transpose-law-count-when-the-first-order-walk-does-not-read-it`](../reviews/2026-11-04-does-a-transpose-law-count-when-the-first-order-walk-does-not-read-it.cn.md) | 一条转置律没被一阶走查读到，算不算"律已经补上"？ | 在 `reviews/` |
| [`2026-11-04-does-a-transposed-member-get-a-port-for-a-parameter-value`](../reviews/2026-11-04-does-a-transposed-member-get-a-port-for-a-parameter-value.cn.md) | 转置成员要不要给"一个参数自己的值"留一个端口？ | 在 `reviews/` |
| [`2026-11-04-does-a-with-value-get-a-tangent`](../reviews/2026-11-04-does-a-with-value-get-a-tangent.cn.md) | `with` 值该不该有自己的切向？ | 在 `reviews/` |
| [`2026-11-04-does-adopt-carry-what-it-adopted-or-does-a-cut-carry-its-own-chain`](../reviews/2026-11-04-does-adopt-carry-what-it-adopted-or-does-a-cut-carry-its-own-chain.cn.md) | 嵌套两级的 cut 丢掉自己的孙程序：把 `adopt` 改成传递，还是让每个 cut 自带一条链？ | 在 `reviews/` |
| [`2026-11-04-does-pick-at-need-a-forward-rule`](../reviews/2026-11-04-does-pick-at-need-a-forward-rule.cn.md) | 问题：`pick_at` 该补一条**前向**律吗？ | 在 `reviews/` |
| [`2026-11-04-does-the-engine-need-a-pick-at-rule`](../reviews/2026-11-04-does-the-engine-need-a-pick-at-rule.cn.md) | 问题：引擎的反向表要不要给 `pick_at` 补一条规则？ | 在 `reviews/` |
| [`2026-11-04-does-the-library-need-forward-rules-for-the-stated-spellings`](../reviews/2026-11-04-does-the-library-need-forward-rules-for-the-stated-spellings.cn.md) | 问题：`rulesets.jvp` 要不要给四个"stated"拼写补前向律？ | 在 `reviews/` |
| [`2026-11-04-does-the-poison-sweep-belong-in-the-milestone-layer`](../reviews/2026-11-04-does-the-poison-sweep-belong-in-the-milestone-layer.cn.md) | 扫描派生的 3272 条副本，该和其余 246 条一起被当作「一层」吗？ | 在 `reviews/` |
| [`2026-11-04-does-the-seal-check-judge-the-marker-or-the-statement`](../reviews/2026-11-04-does-the-seal-check-judge-the-marker-or-the-statement.cn.md) | 同步边的封口判据：问标记，还是问"这个节点是不是语句" | 在 `reviews/` |
| [`2026-11-04-does-the-transpose-walk-still-refuse-by-arity`](../reviews/2026-11-04-does-the-transpose-walk-still-refuse-by-arity.cn.md) | 问题：转置走图还按操作数个数拒一个算子吗？ | 在 `reviews/` |
| [`2026-11-04-how-does-a-tie-mask-travel-with-an-extremums-shape`](../reviews/2026-11-04-how-does-a-tie-mask-travel-with-an-extremums-shape.cn.md) | `max_axis` / `min_axis` 的孪生算子：并列极值的选择怎么随形状走？ | 在 `reviews/` |
| [`2026-11-04-how-does-a-type-pack-take-apart`](../reviews/2026-11-04-how-does-a-type-pack-take-apart.cn.md) | 类型层的包怎么拆：`match type` 的元组模式，还是声明处的拆包？ | 在 `reviews/` |
| [`2026-11-04-how-is-a-two-port-transposed-value-called`](../reviews/2026-11-04-how-is-a-two-port-transposed-value-called.cn.md) | 两端口（值 + 余切）的转置值，怎么被调用？ | 在 `reviews/` |
| [`2026-11-04-is-an-open-rank-zeros-answer-an-empty-array-or-a-refusal`](../reviews/2026-11-04-is-an-open-rank-zeros-answer-an-empty-array-or-a-refusal.cn.md) | 开秩数组的零，是空数组还是明确拒绝 | 在 `reviews/` |
| [`2026-11-04-should-a-multiplys-adjoint-need-its-operands-shape`](../reviews/2026-11-04-should-a-multiplys-adjoint-need-its-operands-shape.cn.md) | 乘法的伴随要不要读操作数自己的形状？ | 在 `reviews/` |
| [`2026-11-04-should-an-owner-name-be-checked-against-a-roster`](../reviews/2026-11-04-should-an-owner-name-be-checked-against-a-roster.cn.md) | 负责人这个名字，要不要对一张名册？ | 在 `reviews/` |
| [`2026-11-04-should-the-compiler-version-invalidate-an-install`](../reviews/2026-11-04-should-the-compiler-version-invalidate-an-install.cn.md) | 编译器的**版本**要不要进构建指纹？ | 在 `reviews/` |
| [`2026-11-04-should-the-library-grad-be-declared-per-arity`](../reviews/2026-11-04-should-the-library-grad-be-declared-per-arity.cn.md) | 库层 `grad` 要不要按 arity 铺开一族声明，还是等一个"pack 的第一个成员"类型函数？ | 在 `reviews/` |
| [`2026-11-04-should-the-library-grow-a-has-aux-form`](../reviews/2026-11-04-should-the-library-grow-a-has-aux-form.cn.md) | 库层要不要也有 `has_aux`，还是"配对在哪写就在哪拆"就够了？ | 在 `reviews/` |
| [`2026-11-04-should-the-library-with-grad-be-an-export-that-refuses`](../reviews/2026-11-04-should-the-library-with-grad-be-an-export-that-refuses.cn.md) | 库层 `with_grad` 今天就该挂一个一律拒绝的可调用导出，还是等 `jvp` 的 `with` 切向落地再挂？ | 在 `reviews/` |
| [`2026-11-04-the-two-tuple-cases-have-no-closure-member`](../reviews/2026-11-04-the-two-tuple-cases-have-no-closure-member.cn.md) | 那两条元组用例里没有闭包成员：19:55 那条裁决的前提，今天量不出来 | 在 `reviews/` |
| [`2026-11-04-two-f32-combination-cases-meet-their-own-call-text`](../reviews/2026-11-04-two-f32-combination-cases-meet-their-own-call-text.cn.md) | 两条 f32 组合用例撞上的是自己的调用写法（还有一处数字） | 在 `reviews/` |
| [`2026-11-04-what-answers-a-length-from-a-type-alone`](../reviews/2026-11-04-what-answers-a-length-from-a-type-alone.cn.md) | `extent_of` 到底答「形状」还是答「某一维的长度」？ | 在 `reviews/` |
| [`2026-11-04-what-does-a-call-of-a-value-that-is-not-a-function-say`](../reviews/2026-11-04-what-does-a-call-of-a-value-that-is-not-a-function-say.cn.md) | 调用一个类型不是函数的值，诊断该怎么写？ | 在 `reviews/` |
| [`2026-11-04-what-does-the-second-derivative-need`](../reviews/2026-11-04-what-does-the-second-derivative-need.cn.md) | 二阶自动微分卡在哪一层：一个"图叫得出名字"的函数值？ | 在 `reviews/` |
| [`2026-11-04-what-is-a-value-of-extent-of`](../reviews/2026-11-04-what-is-a-value-of-extent-of.cn.md) | `extent_of::<A>` 当一个值用：答，还是拒绝这个值？ | 在 `reviews/` |
| [`2026-11-04-what-shape-a-zero-with-no-stated-extent-has`](../reviews/2026-11-04-what-shape-a-zero-with-no-stated-extent-has.cn.md) | 类型没写宽度时，那个零的宽度是多少？ | 在 `reviews/` |
| [`2026-11-04-when-a-lookup-that-finds-nothing-should-refuse`](../reviews/2026-11-04-when-a-lookup-that-finds-nothing-should-refuse.cn.md) | 查不到的时候，什么时候该拒绝、什么时候该答默认？ | 在 `reviews/` |
| [`2026-11-04-when-the-lift-promotes-a-with-value-and-the-cut-cannot-take-the-port`](../reviews/2026-11-04-when-the-lift-promotes-a-with-value-and-the-cut-cannot-take-the-port.cn.md) | 抬起的 `with` 值进了值列表：已按甲收窄，切不动的形状按名字拒 | 在 `reviews/` |
| [`2026-11-04-where-a-laws-port-disagrees-with-the-value-it-is-handed`](../reviews/2026-11-04-where-a-laws-port-disagrees-with-the-value-it-is-handed.cn.md) | 律的端口和它收到的那个值不符时，该在哪一层拒绝？ | 在 `reviews/` |
| [`2026-11-04-where-the-seal-says-the-exit-type-is-wrong`](../reviews/2026-11-04-where-the-seal-says-the-exit-type-is-wrong.cn.md) | 出口类型对不上：已按 B 落到 `RuntimeDiag::ExitTypeMismatch`，请作者裁这个码与措辞 | 在 `reviews/` |
| [`2026-11-04-which-bracket-is-outer-in-an-array-of-arrays`](../reviews/2026-11-04-which-bracket-is-outer-in-an-array-of-arrays.cn.md) | 数组的数组，外层是哪一个方括号：`extent_of::<float[2][3]>()` 该答 `[3]` 还是 `[2]` | 在 `reviews/` |
| [`2026-11-04-which-shape-reads-can-become-extent-of`](../reviews/2026-11-04-which-shape-reads-can-become-extent-of.cn.md) | 律里那几处取形状的地方，哪些能换成 `extent_of`？ | 在 `reviews/` |
| [`2026-11-04-who-adopts-the-graphs-of-a-nested-cut`](../reviews/2026-11-04-who-adopts-the-graphs-of-a-nested-cut.cn.md) | 两级嵌套的切：谁来带第二层的图 | 在 `reviews/` |
| [`2026-11-04-who-carries-the-cxx-runtime-into-the-install`](../reviews/2026-11-04-who-carries-the-cxx-runtime-into-the-install.cn.md) | 安装自己带 C++ 运行时，还是继续要调用方补一条导出？ | 在 `reviews/` |
| [`2026-11-04-who-gives-a-shapeless-cotangent-its-rank`](../reviews/2026-11-04-who-gives-a-shapeless-cotangent-its-rank.cn.md) | 余切没有形状时，谁给它那个秩：`numel(ct)` 与 `mean_axis_stated_t` 的端口 | 在 `reviews/` |
| [`2026-11-04-who-reads-the-first-operand-as-a-callee`](../reviews/2026-11-04-who-reads-the-first-operand-as-a-callee.cn.md) | 被调值站在“第一个操作数”位置：该删掉那条读法，还是教调用转置把它写对？ | 在 `reviews/` |
| [`2026-11-04-who-runs-a-milestone-tier-plan-and-when`](../reviews/2026-11-04-who-runs-a-milestone-tier-plan-and-when.cn.md) | `tier = "milestone"` 的计划该由谁、在什么时候跑？ | 在 `reviews/` |
| [`2026-11-04-who-states-the-extents-a-product-law-reads`](../reviews/2026-11-04-who-states-the-extents-a-product-law-reads.cn.md) | 乘积律读的那个形状，该由谁写出来？ | 在 `reviews/` |
| [`2026-11-04-who-states-the-extents-of-a-stated-reduction`](../reviews/2026-11-04-who-states-the-extents-of-a-stated-reduction.cn.md) | 一个 stated 归约的 extents，由谁在编译期说出来 | 在 `reviews/` |
| [`2026-11-04-who-states-the-length-when-the-shape-is-open`](../reviews/2026-11-04-who-states-the-length-when-the-shape-is-open.cn.md) | 形状开放时，长度由谁陈述？ | 在 `reviews/` |
| [`2026-11-04-widening-the-float-guard-turns-ten-hardcoded-types-into-defects`](../reviews/2026-11-04-widening-the-float-guard-turns-ten-hardcoded-types-into-defects.cn.md) | 放宽 `Float64` 这道闸门时，十余处写死的类型会在同一刻变成缺陷 | 在 `reviews/` |
| [`2026-11-05-a-type-position-pattern-is-not-expressible-only-inside-match-type`](../reviews/2026-11-05-a-type-position-pattern-is-not-expressible-only-inside-match-type.cn.md) | 包模式只在一个位置有读法：类型位置的 `match type` 的 case | 在 `reviews/` |
| [`2026-11-05-does-the-transpose-of-a-tuple-construction-hand-each-member-its-cotangent`](../reviews/2026-11-05-does-the-transpose-of-a-tuple-construction-hand-each-member-its-cotangent.cn.md) | 构造元组（`FILL`）的转置，有没有把余切逐成员交给两个操作数 | 在 `reviews/` |
| [`2026-11-05-firstof-hands-over-the-head-and-the-rest-has-no-generic-spelling`](../reviews/2026-11-05-firstof-hands-over-the-head-and-the-rest-has-no-generic-spelling.cn.md) | `FirstOf` 交出一个成员，`(W, ...Rest)` 要交出两个：泛型里「其余」那半没有写法 | 在 `reviews/` |
| [`2026-11-05-should-a-match-type-case-take-a-guard-for-the-leaf-type`](../reviews/2026-11-05-should-a-match-type-case-take-a-guard-for-the-leaf-type.cn.md) | `match type` 的一条臂能不能带「这个叶子是不是数值」的守卫 | 在 `reviews/` |
| [`2026-11-05-the-reading-ruling-two-gives-is-green-before-the-deletion`](../reviews/2026-11-05-the-reading-ruling-two-gives-is-green-before-the-deletion.cn.md) | 第二条裁定给的那条读数，在删除前就是绿的 | 在 `reviews/` |
| [`2026-11-05-the-six-rewrites-the-ruling-bars-are-already-in-develop`](../reviews/2026-11-05-the-six-rewrites-the-ruling-bars-are-already-in-develop.cn.md) | 这六笔改写裁定说不进 develop，但它们已经在里面了 | 在 `reviews/` |
| [`2026-11-05-who-carries-the-value-that-mul-tensor-t-reads`](../reviews/2026-11-05-who-carries-the-value-that-mul-tensor-t-reads.cn.md) | `mul_tensor_t` 一族律要读的操作数值，由谁交过来 | 在 `reviews/` |
| [`2026-11-06-who-roots-a-program-a-pass-holds-while-a-call-runs`](../reviews/2026-11-06-who-roots-a-program-a-pass-holds-while-a-call-runs.cn.md) | 一个 pass 在运行期造出、只被 C++ 持有的 Program，谁给它 root？ | 在 `reviews/` |
| [`2026-11-14-a-gate-with-no-reader-cannot-end-a-sync-edge`](../reviews/2026-11-14-a-gate-with-no-reader-cannot-end-a-sync-edge.cn.md) | 一个既没有值读者、也没有同步后继的 `GATE`，怎么结束一条同步边？ | 在 `reviews/` |
| [`2026-11-14-a-type-layer-that-names-four-objects-and-one-of-them-is-a-node-its-build-owns`](../reviews/2026-11-14-a-type-layer-that-names-four-objects-and-one-of-them-is-a-node-its-build-owns.cn.md) | 类型层还按「对象地址」认四样东西：三样该留，一样是 `typeof` 的表达式节点 | 在 `reviews/` |
| [`2026-11-14-a-vmap-of-a-constant-body-answers-one-line`](../reviews/2026-11-14-a-vmap-of-a-constant-body-answers-one-line.cn.md) | 体的整体答案是一个常量时，`vmap` 该答几行？ | 在 `reviews/` |
| [`2026-11-14-an-untagged-gradient-program-is-no-longer-refused`](../reviews/2026-11-14-an-untagged-gradient-program-is-no-longer-refused.cn.md) | 一条不带 `#gpu` 的梯度程序不再被拒绝，这条入口现在读的是「有没有这条遍都一样」 | 在 `reviews/` |
| [`2026-11-14-delete-neutral-only`](../reviews/2026-11-14-delete-neutral-only.cn.md) | 作者要删 `algebra.cpp` 的 `neutral_only`，可它是活代码：删还是留？ | 在 `reviews/` |
| [`2026-11-14-how-does-a-plan-say-no-diagnostic-at-all`](../reviews/2026-11-14-how-does-a-plan-say-no-diagnostic-at-all.cn.md) | 一个计划怎么表达「这次运行一个诊断都不产生」？ | 在 `reviews/` |
| [`2026-11-14-should-a-structured-plan-obey-order-edges`](../reviews/2026-11-14-should-a-structured-plan-obey-order-edges.cn.md) | 结构化计划该不该遵守 order 边？ | 在 `reviews/` |
| [`2026-11-14-what-a-closure-may-be-handed-when-the-callee-says-nothing`](../reviews/2026-11-14-what-a-closure-may-be-handed-when-the-callee-says-nothing.cn.md) | 签名什么都不说的函数收到一个闭包时，规则该不该判不安全？ | 在 `reviews/` |
| [`2026-11-14-what-can-the-library-ref-hold`](../reviews/2026-11-14-what-can-the-library-ref-hold.cn.md) | 库里的 `Ref<T>` 只能装整数：`Ref<T>` 该由核心提供一个内建吗？ | 在 `reviews/` |
| [`2026-11-14-what-makes-a-reader-alive`](../reviews/2026-11-14-what-makes-a-reader-alive.cn.md) | 一个格子「有活着的读者」是怎么算出来的？ | 在 `reviews/` |
| [`2026-11-14-where-do-the-engines-still-keep-a-dead-write`](../reviews/2026-11-14-where-do-the-engines-still-keep-a-dead-write.cn.md) | 死写「可以删」之后，两个引擎分别卡在哪一处？ | 在 `reviews/` |
| [`2026-11-14-where-the-uses-boundary-sits`](../reviews/2026-11-14-where-the-uses-boundary-sits.cn.md) | `uses` 的边界落在哪一格：变量、句柄、还是不透明的值 | 在 `reviews/` |
| [`2026-11-14-who-holds-the-place-when-a-holding-node-is-folded`](../reviews/2026-11-14-who-holds-the-place-when-a-holding-node-is-folded.cn.md) | 折掉一个持位节点之后，它的位置归谁？ | 在 `reviews/` |
| [`2026-11-14-who-migrates-the-module-level-var`](../reviews/2026-11-14-who-migrates-the-module-level-var.cn.md) | 模块顶层的 `var` 与顶层外部写：谁来做那 35 个用例的迁移？ | 在 `reviews/` |
| [`2026-11-15-a-function-typed-slot-holds-a-tagged-variant`](../reviews/2026-11-15-a-function-typed-slot-holds-a-tagged-variant.cn.md) | 函数类型的槽里装着带 tag 的 Variant：任何一次运行中收集都会崩 | 在 `reviews/` |
| [`2026-11-15-can-a-commit-depend-on-unrelated-writes`](../reviews/2026-11-15-can-a-commit-depend-on-unrelated-writes.cn.md) | 同一个图的提交结果，能不能取决于同一事务里有没有别的写入？ | 在 `reviews/` |
| [`2026-11-15-does-a-returned-calls-slot-keep-a-box-alive`](../reviews/2026-11-15-does-a-returned-calls-slot-keep-a-box-alive.cn.md) | 调用返回之后，它留下的句柄槽还让盒子活着吗？ | 在 `reviews/` |
| [`2026-11-15-does-an-unused-external-read-report-effect-not-executed`](../reviews/2026-11-15-does-an-unused-external-read-report-effect-not-executed.cn.md) | 没人用的外部读，还要报 `EffectNotExecuted` 吗？ | 在 `reviews/` |
| [`2026-11-15-how-does-a-camel-pass-warn`](../reviews/2026-11-15-how-does-a-camel-pass-warn.cn.md) | 一个用 Camel 写的 pass，怎么报告一条不致命的诊断？ | 在 `reviews/` |
| [`2026-11-15-is-a-handles-count-the-slots-or-the-wrappers`](../reviews/2026-11-15-is-a-handles-count-the-slots-or-the-wrappers.cn.md) | 返回边界上清掉没人命名的盒子：清理点，还是「一个槽一个 wrapper」？ | 在 `reviews/` |
| [`2026-11-15-is-the-inline-splices-program-observable`](../reviews/2026-11-15-is-the-inline-splices-program-observable.cn.md) | 拼接进来的那段体，归属可观测吗 | 在 `reviews/` |
| [`2026-11-15-live-node-count-is-not-the-live-set`](../reviews/2026-11-15-live-node-count-is-not-the-live-set.cn.md) | `liveNodeCount()` 不是活集合 | 在 `reviews/` |
| [`2026-11-15-member-liveness-needs-slot-producers`](../reviews/2026-11-15-member-liveness-needs-slot-producers.cn.md) | 成员级活性需要的是「槽位 → 生产者」，不是「成员 = 输入」 | 在 `reviews/` |
| [`2026-11-15-the-acceptance-assumes-the-chain-starts-at-the-sweep`](../reviews/2026-11-15-the-acceptance-assumes-the-chain-starts-at-the-sweep.cn.md) | 验收的前提不成立：这条链不是从清扫开始的 | 在 `reviews/` |
| [`2026-11-15-the-premise-that-the-encoder-dropped-the-edge`](../reviews/2026-11-15-the-premise-that-the-encoder-dropped-the-edge.cn.md) | 裁定的前提被读数推翻：编码没有丢那条边 | 在 `reviews/` |
| [`2026-11-15-what-does-an-edit-promise`](../reviews/2026-11-15-what-does-an-edit-promise.cn.md) | 一个编辑算子，该保证「落地」，还是只保证「写进草稿」？ | 在 `reviews/` |
| [`2026-11-15-who-gives-back-the-reference-a-counted-value-is-made-with`](../reviews/2026-11-15-who-gives-back-the-reference-a-counted-value-is-made-with.cn.md) | 产出处的那一个减一由谁发：编译器，还是运行时？ | 在 `reviews/` |
| [`2026-11-15-who-takes-the-place-when-a-pass-removes-a-holder`](../reviews/2026-11-15-who-takes-the-place-when-a-pass-removes-a-holder.cn.md) | 一个 pass 取走持位节点之后，位置由谁接？ | 在 `reviews/` |
| [`2026-11-15-why-a-dead-write-is-refused-by-its-own-check`](../reviews/2026-11-15-why-a-dead-write-is-refused-by-its-own-check.cn.md) | 判据说死了，删除为什么不敢动 | 在 `reviews/` |
| [`2026-11-16-a-stream-values-type-does-not-mention-its-captures`](../reviews/2026-11-16-a-stream-values-type-does-not-mention-its-captures.cn.md) | 流值的类型说「我不捕获」，它的端口说「我捕获了三个」 | 在 `reviews/` |
| [`2026-11-16-camel-for-ai-diagnostics-doc-stale-on-develop`](../reviews/2026-11-16-camel-for-ai-diagnostics-doc-stale-on-develop.cn.md) | `camel-for-ai` 在 develop 上就是红的：这份生成物该由谁重生成、要不要每车道各修一遍？ | 在 `reviews/` |
| [`2026-11-16-casevm-does-not-compile-in-any-configuration`](../reviews/2026-11-16-casevm-does-not-compile-in-any-configuration.cn.md) | `casevm.cpp` 在任何配置下都编不出来：删掉还是连 20 处一起修？ | 在 `reviews/` |
| [`2026-11-16-develop-carries-21-known-reds-that-its-own-commit-forbade-merging`](../reviews/2026-11-16-develop-carries-21-known-reds-that-its-own-commit-forbade-merging.cn.md) | develop 上有 21 条红，而带它们进来的那笔提交自己写着「先别合」 | 在 `reviews/` |
| [`2026-11-16-does-a-closure-handed-to-a-var-parameter-capture-by-reference`](../reviews/2026-11-16-does-a-closure-handed-to-a-var-parameter-capture-by-reference.cn.md) | 实参位置上递出去的闭包，要不要按引用捕获？ | 在 `reviews/` |
| [`2026-11-16-does-a-closure-made-at-a-call-argument-see-the-write`](../reviews/2026-11-16-does-a-closure-made-at-a-call-argument-see-the-write.cn.md) | 在调用的实参位置造出来的闭包，该读到写之前的值还是写之后的值？ | 在 `reviews/` |
| [`2026-11-16-e9-wrong-values-already-green-on-head`](../reviews/2026-11-16-e9-wrong-values-already-green-on-head.cn.md) | E9 的错值在 HEAD 上已经全绿：那条催办的「第一个真正修好的错值」应该怎么算？ | 在 `reviews/` |
| [`2026-11-16-generators-keep-the-cell-when-the-closure-captures-a-var`](../reviews/2026-11-16-generators-keep-the-cell-when-the-closure-captures-a-var.cn.md) | 生成器体里的闭包捕获 `var`，为什么留格子？ | 在 `reviews/` |
| [`2026-11-16-how-many-units-does-a-direct-ssa-build-remove`](../reviews/2026-11-16-how-many-units-does-a-direct-ssa-build-remove.cn.md) | 直接构造 SSA 之后，348 个单元里消失的是 270 个吗？ | 在 `reviews/` |
| [`2026-11-16-what-counts-as-an-update-for-a-training-step`](../reviews/2026-11-16-what-counts-as-an-update-for-a-training-step.cn.md) | 案例训练步里，什么算一次更新？ | 在 `reviews/` |
| [`2026-11-16-what-holds-a-generator-local-that-is-not-written-yet`](../reviews/2026-11-16-what-holds-a-generator-local-that-is-not-written-yet.cn.md) | 生成器状态按值传递时，「还没写过的局部」用什么表示？ | 在 `reviews/` |
| [`2026-11-16-what-pins-the-break-rate-edit-once-the-case-study-runs-on-the-librarys-grad`](../reviews/2026-11-16-what-pins-the-break-rate-edit-once-the-case-study-runs-on-the-librarys-grad.cn.md) | 案例一旦改用库的 `grad`，`break_rate` 那个重写该怎么钉？ | 在 `reviews/` |
| [`2026-11-16-which-channel-takes-the-walkthrough-records`](../reviews/2026-11-16-which-channel-takes-the-walkthrough-records.cn.md) | 走查记录该进哪条通道：作者说「诊断通道」，而诊断通道按设计装不下它 | 在 `reviews/` |
| [`2026-11-17-does-an-effect-inside-a-binding-nobody-reads-still-happen`](../reviews/2026-11-17-does-an-effect-inside-a-binding-nobody-reads-still-happen.cn.md) | 写在一个没人读的绑定里的效应，还发生吗？ | 在 `reviews/` |
| [`2026-11-17-is-a-fixed-compile-error-one-defect-or-two`](../reviews/2026-11-17-is-a-fixed-compile-error-one-defect-or-two.cn.md) | 四个格从「编译错」变成「算错」之后，E9 该把它算一个缺陷还是两个 | 在 `reviews/` |
| `2026-11-17-who-owns-a-callee-argument-after-the-call-site` | 一个实参在调用之后还归谁：谁回答「这次是不是最后一次使用」？ | 页不在（`questions/` 与 `reviews/` 都没有） |
| [`2026-11-17-who-owns-the-argument-after-a-call`](../reviews/2026-11-17-who-owns-the-argument-after-a-call.cn.md) | 调用之后，那个实参归谁？ | 在 `reviews/` |
| [`2026-11-18-a-call-to-a-pure-function-has-no-place-on-the-chain`](../reviews/2026-11-18-a-call-to-a-pure-function-has-no-place-on-the-chain.cn.md) | A call to a pure function has no place on the chain, so two of the three rows read the same | 在 `reviews/` |
| [`2026-11-18-a-cell-holding-a-ref-is-neither-counted-nor-checked`](../reviews/2026-11-18-a-cell-holding-a-ref-is-neither-counted-nor-checked.cn.md) | 一个装着 Ref 的格子，计划期算持有者、运行期不算句柄 | 在 `reviews/` |
| [`2026-11-18-a-ref-has-no-unwritten-form-for-the-state-slot`](../reviews/2026-11-18-a-ref-has-no-unwritten-form-for-the-state-slot.cn.md) | 生成器状态槽要存一个 `Ref`，而 `Ref` 没有「未写」的形态 | 在 `reviews/` |
| [`2026-11-18-a-value-made-per-round-needs-a-version-per-round`](../reviews/2026-11-18-a-value-made-per-round-needs-a-version-per-round.cn.md) | 一轮造一个值、循环之后还要读它，计划该怎么数它？ | 在 `reviews/` |
| [`2026-11-18-an-in-place-call-now-builds-as-ssa-rebinding`](../reviews/2026-11-18-an-in-place-call-now-builds-as-ssa-rebinding.cn.md) | 一问：`v = v->sort` 现在被构造成 SSA 重新绑定，in-place 改写不再触发 | 在 `reviews/` |
| [`2026-11-18-commit-checks-which-pairs-a-commit-owns`](../reviews/2026-11-18-commit-checks-which-pairs-a-commit-owns.cn.md) | 一张被改过的图，提交该为哪些「访问对」负责？ | 在 `reviews/` |
| [`2026-11-18-generator-halt-has-no-reader`](../reviews/2026-11-18-generator-halt-has-no-reader.cn.md) | 生成器的 `halt` 位已经没有读者了：状态元组要不要从 2 元组收成 1 元组 | 在 `reviews/` |
| [`2026-11-18-lowering-generator-state-to-gir`](../reviews/2026-11-18-lowering-generator-state-to-gir.cn.md) | 生成器状态下移到 GIR：几百行、18 个文件的快照会动 | 在 `reviews/` |
| [`2026-11-18-outline-needs-a-graph-that-was-not-there`](../reviews/2026-11-18-outline-needs-a-graph-that-was-not-there.cn.md) | `outline`：草案已允许草稿新造图，差在「交付」这一条——答复已给（`e55cd6157`） | 在 `reviews/` |
| [`2026-11-18-retract-rc23-two-orders`](../reviews/2026-11-18-retract-rc23-two-orders.cn.md) | 撤回：`questions-2026-11-18-rc23-two-orders.cn.md`（2026-11-18 00:35） | 在 `reviews/` |
| [`2026-11-18-specialization-carries-its-ports-one-place-over`](../reviews/2026-11-18-specialization-carries-its-ports-one-place-over.cn.md) | Specialization publishes its ports one place over from its own signature | 在 `reviews/` |
| [`2026-11-18-the-at-of-inline-says-a-region-not-a-place`](../reviews/2026-11-18-the-at-of-inline-says-a-region-not-a-place.cn.md) | `inline` 的 `at`：语句上「占据位置」，纯节点上「只选区域」——答复已给（`e55cd6157`） | 在 `reviews/` |
| [`2026-11-18-the-citation-check-demands-a-page-that-lives-on-the-authors-branch`](../reviews/2026-11-18-the-citation-check-demands-a-page-that-lives-on-the-authors-branch.cn.md) | The citation check demands a design page that by design lives only on the author's branch | 在 `reviews/` |
| [`2026-11-18-the-exemption-list-accepts-a-reason-that-is-no-longer-why`](../reviews/2026-11-18-the-exemption-list-accepts-a-reason-that-is-no-longer-why.cn.md) | 一条豁免该不该连「它记的那条原因」一起校验——原因不再成立时，它还是豁免吗？ | 在 `reviews/` |
| [`2026-11-18-the-state-slot-is-a-ruling-with-no-code`](../reviews/2026-11-18-the-state-slot-is-a-ruling-with-no-code.cn.md) | `T?` 状态槽只有裁定、没有代码，而问题问低了一层 | 在 `reviews/` |
| [`2026-11-18-the-tiles-pass-publishes-a-body-before-its-type`](../reviews/2026-11-18-the-tiles-pass-publishes-a-body-before-its-type.cn.md) | 遍能不能在发布「体」的同一次 commit 里就把「型」补上，还是要一小块新 API？ | 在 `reviews/` |
| [`2026-11-18-the-witness-a-transpose-needs-has-no-channel`](../reviews/2026-11-18-the-witness-a-transpose-needs-has-no-channel.cn.md) | 转置要一条残差当「零的见证」：那条通道 11-04 被删了，而它今天必须回来 —— 但回哪一半？ | 在 `reviews/` |
| [`2026-11-18-the-zero-of-an-open-length-array-has-no-width`](../reviews/2026-11-18-the-zero-of-an-open-length-array-has-no-width.cn.md) | 开放长度数组的零没有宽度：是**拒绝**，还是**把前向实参交进来**？ | 在 `reviews/` |
| [`2026-11-18-typeof-of-machine-made-types`](../reviews/2026-11-18-typeof-of-machine-made-types.cn.md) | `typeof` 对「机器造的型」（tuple / `T?`）要不要放开，只限生成器那条路？ | 在 `reviews/` |
| [`2026-11-18-unwrapping-a-nullable-state-slot`](../reviews/2026-11-18-unwrapping-a-nullable-state-slot.cn.md) | 拆 `T?` 的算子在 null 时，发诊断还是返回零槽？ | 在 `reviews/` |
| [`2026-11-19-a-rules-angle-argument-is-a-port`](../reviews/2026-11-19-a-rules-angle-argument-is-a-port.cn.md) | A rule's `<>` argument is one of its operator's ports, and the value can be bound | 在 `reviews/` |
| [`2026-11-19-a-sync-body-takes-the-call-s-tuple-as-the-statement-s-value`](../reviews/2026-11-19-a-sync-body-takes-the-call-s-tuple-as-the-statement-s-value.cn.md) | `sync` 体里一个调用把元组当成了语句的值 | 在 `reviews/` |
| [`2026-11-19-a-tie-break-that-keeps-creation-order-when-fragments-are-equal`](../reviews/2026-11-19-a-tie-break-that-keeps-creation-order-when-fragments-are-equal.cn.md) | 一个未被触发的并列：`arrangeEqualKeyRun` 的 `stable_sort` 在片段相等时保留创建次序 | 在 `reviews/` |
| [`2026-11-19-a-tuple-flows-into-an-operator-s-arguments`](../reviews/2026-11-19-a-tuple-flows-into-an-operator-s-arguments.cn.md) | 元组当值流进了算子实参 | 在 `reviews/` |
| [`2026-11-19-a-var-parameter-cannot-hand-its-value-back`](../reviews/2026-11-19-a-var-parameter-cannot-hand-its-value-back.cn.md) | 一个 `var` 形参没有通道把新值交回来 | 在 `reviews/` |
| [`2026-11-19-a-var-parameter-recursion-loses-its-tail-call`](../reviews/2026-11-19-a-var-parameter-recursion-loses-its-tail-call.cn.md) | 一个 `var` 形参的递归调用丢了尾调用 | 在 `reviews/` |
| [`2026-11-19-a-write-then-read-through-a-call-has-no-printable-subject`](../reviews/2026-11-19-a-write-then-read-through-a-call-has-no-printable-subject.cn.md) | 「调用写入、其后读到该版本」这个读法今天没有可打印的题材 | 在 `reviews/` |
| [`2026-11-19-an-in-place-argument-has-to-be-one-this-graph-made`](../reviews/2026-11-19-an-in-place-argument-has-to-be-one-this-graph-made.cn.md) | 递给被调者的那个实参，得是一个「本图做出来的」值 | 在 `reviews/` |
| [`2026-11-19-an-order-edge-across-an-inline-region-is-ignored-by-the-effect-check`](../reviews/2026-11-19-an-order-edge-across-an-inline-region-is-ignored-by-the-effect-check.cn.md) | 跨 Inline 区的 order 边对效应序检查不生效：正向被拒，反向被接受但静默无效 | 在 `reviews/` |
| [`2026-11-19-devirtualize-names-a-differentiated-call-the-type-says-nothing-about`](../reviews/2026-11-19-devirtualize-names-a-differentiated-call-the-type-says-nothing-about.cn.md) | `devirtualize` 之后那两条梯度调用没有序——因为 `encode.pb` 的类型里一个子句都没有 | 在 `reviews/` |
| [`2026-11-19-in-place-the-two-orders-cannot-both-hold`](../reviews/2026-11-19-in-place-the-two-orders-cannot-both-hold.cn.md) | 就地更新：两条口谕不能同时成立 | 在 `reviews/` |
| [`2026-11-19-order-cannot-reach-a-node-that-inline-just-made`](../reviews/2026-11-19-order-cannot-reach-a-node-that-inline-just-made.cn.md) | `order` 写不到刚 `inline` 出来的节点上，而文档说它写得到 | 在 `reviews/` |
| [`2026-11-19-packing-the-entry-graph-four-steps-and-two-failed-attempts`](../reviews/2026-11-19-packing-the-entry-graph-four-steps-and-two-failed-attempts.cn.md) | 让入口图打包，并把呈现取第 0 份：方案定稿与两次失败的机制 | 在 `reviews/` |
| [`2026-11-19-removing-the-packing-bit-and-computing-from-the-declaration-presuppose-each-other`](../reviews/2026-11-19-removing-the-packing-bit-and-computing-from-the-declaration-presuppose-each-other.cn.md) | 去掉打包位与从声明算，互为前提 | 在 `reviews/` |
| [`2026-11-19-route-b-s-113-failures-split-into-two-classes`](../reviews/2026-11-19-route-b-s-113-failures-split-into-two-classes.cn.md) | 路 B 的 113 条红分成两类 | 在 `reviews/` |
| [`2026-11-19-rule-overlap-is-judged-by-value-or-by-writing`](../reviews/2026-11-19-rule-overlap-is-judged-by-value-or-by-writing.cn.md) | 问题：两条规则同时命中，算不算"结果不同"——按值还是按写法？ | 在 `reviews/` |
| [`2026-11-19-s1-1-names-a-program-that-is-not-legal`](../reviews/2026-11-19-s1-1-names-a-program-that-is-not-legal.cn.md) | S1-1 点名的那个程序并不合法：要收窄的是哪一边 | 在 `reviews/` |
| [`2026-11-19-the-call-construction-sites-and-the-three-sources-of-an-exit-type`](../reviews/2026-11-19-the-call-construction-sites-and-the-three-sources-of-an-exit-type.cn.md) | 调用构造的十个位置，与出口类型的三个来源 | 在 `reviews/` |
| [`2026-11-19-the-call-site-refresh-in-the-tiles-pass`](../reviews/2026-11-19-the-call-site-refresh-in-the-tiles-pass.cn.md) | 调用点刷新在 tiles 遍里为什么没落到发布程序上 | 在 `reviews/` |
| [`2026-11-19-the-card-quiets-signalling-nans`](../reviews/2026-11-19-the-card-quiets-signalling-nans.cn.md) | 设备写出的 f32 差在 NaN 负载位，而这四条判据不容忍它 | 在 `reviews/` |
| [`2026-11-19-the-declaration-the-first-order-needs-is-the-field-the-second-order-deletes`](../reviews/2026-11-19-the-declaration-the-first-order-needs-is-the-field-the-second-order-deletes.cn.md) | ① 要的那份声明，正是 ② 要删的那个字段 | 在 `reviews/` |
| [`2026-11-19-the-declared-type-slot-is-its-own-only-witness`](../reviews/2026-11-19-the-declared-type-slot-is-its-own-only-witness.cn.md) | 声明函数类型那一位：判据不冗余，但它唯一能判的是它自己 | 在 `reviews/` |
| [`2026-11-19-the-effect-of-a-call-through-a-function-value`](../reviews/2026-11-19-the-effect-of-a-call-through-a-function-value.cn.md) | 经函数值的调用，足迹取那个值的函数类型——而那个类型今天不写子句 | 在 `reviews/` |
| [`2026-11-19-the-entry-packs-nothing-and-the-five-reds-are-a-call-s-tuple`](../reviews/2026-11-19-the-entry-packs-nothing-and-the-five-reds-are-a-call-s-tuple.cn.md) | 入口没有 `var` 形参可打包，五条红是一次调用的元组 | 在 `reviews/` |
| [`2026-11-19-the-fifty-three-ask-the-language-for-what-it-never-promised`](../reviews/2026-11-19-the-fifty-three-ask-the-language-for-what-it-never-promised.cn.md) | 那 53 条在要求语言没承诺的东西 | 在 `reviews/` |
| [`2026-11-19-the-front-end-in-place-path-is-reachable-for-var-parameters`](../reviews/2026-11-19-the-front-end-in-place-path-is-reachable-for-var-parameters.cn.md) | 前端那条原地复用路径对 `var` 形参仍然可达 | 在 `reviews/` |
| [`2026-11-19-the-front-end-in-place-rewriting-is-unreachable-not-removed`](../reviews/2026-11-19-the-front-end-in-place-rewriting-is-unreachable-not-removed.cn.md) | 前端那条原地改写：它已经不可达，但还在 | 在 `reviews/` |
| [`2026-11-19-the-gate-value-has-five-readings`](../reviews/2026-11-19-the-gate-value-has-five-readings.cn.md) | `GATE` 的「值」有五个走法，而在空 gate 上它们并不一致：该统一成哪一种？ | 在 `reviews/` |
| [`2026-11-19-the-join-does-not-record-which-var-it-carries`](../reviews/2026-11-19-the-join-does-not-record-which-var-it-carries.cn.md) | JOIN 不记「自己是哪个 `var` 的版本」，打印器无法重述携带的分支 | 在 `reviews/` |
| [`2026-11-19-the-open-loop-give-back-is-12-call-sites`](../reviews/2026-11-19-the-open-loop-give-back-is-12-call-sites.cn.md) | 计数故障归还：12 个调用点 / 5 个后端文件，审查页记 16 —— 差额是 4 行注释，单点该落在哪一处？ | 在 `reviews/` |
| [`2026-11-19-the-packing-overwrites-what-the-declaration-said`](../reviews/2026-11-19-the-packing-overwrites-what-the-declaration-said.cn.md) | 打包把声明说的那一个盖掉了 | 在 `reviews/` |
| [`2026-11-19-the-packing-slot-came-back-under-another-name`](../reviews/2026-11-19-the-packing-slot-came-back-under-another-name.cn.md) | 打包位换了名字回来：删它拆掉一半功能，留它把作者撤掉的位放回 develop | 在 `reviews/` |
| [`2026-11-19-the-thirteen-expect-ten-and-the-mechanism-says-twelve`](../reviews/2026-11-19-the-thirteen-expect-ten-and-the-mechanism-says-twelve.cn.md) | 那 13 条期望的 `TILES_OUTLINED 10`，模型被实测推翻了 | 在 `reviews/` |
| [`2026-11-19-the-thirteen-expect-ten-and-the-mechanism-says-twelve-or-five`](../reviews/2026-11-19-the-thirteen-expect-ten-and-the-mechanism-says-twelve-or-five.cn.md) | 13 条 `TILES_OUTLINED` 红：期望 10，而机制给出 12 或 5，且树里已经自相矛盾 | 在 `reviews/` |
| [`2026-11-19-the-three-steps-target-code-exists-only-on-the-parked-branch`](../reviews/2026-11-19-the-three-steps-target-code-exists-only-on-the-parked-branch.cn.md) | 三步裁定的目标代码只在 lane-ssa 上；而 develop 上没有打包 | 在 `reviews/` |
| [`2026-11-19-the-writes-a-clause-refresh-adds-have-no-order`](../reviews/2026-11-19-the-writes-a-clause-refresh-adds-have-no-order.cn.md) | 刷新声明出的写没有序边（交给 effect order） | 在 `reviews/` |
| [`2026-11-19-three-attempts-at-projecting-a-calls-value-and-what-each-refuted`](../reviews/2026-11-19-three-attempts-at-projecting-a-calls-value-and-what-each-refuted.cn.md) | 对一次调用交出的值做投影：三次尝试各自否掉了什么 | 在 `reviews/` |
| [`2026-11-19-what-a-rollback-puts-back-the-pointer-or-the-content`](../reviews/2026-11-19-what-a-rollback-puts-back-the-pointer-or-the-content.cn.md) | 回滚要还原的是指针，还是内容？ | 在 `reviews/` |
| [`2026-11-19-what-the-user-sees-of-the-packing-the-entry-graph-makes`](../reviews/2026-11-19-what-the-user-sees-of-the-packing-the-entry-graph-makes.cn.md) | 入口图打的那个包，用户看见什么 | 在 `reviews/` |
| [`2026-11-20-a-law-that-states-its-angle-answers-only-that-angle`](../reviews/2026-11-20-a-law-that-states-its-angle-answers-only-that-angle.cn.md) | 写死一个轴的律只答那一个轴：`jvp_softmax<1>` 与 `jvp_log_softmax<0>` 要不要像 `jvp_reshape` 那样把轴当参数？ | 在 `reviews/` |
| [`2026-11-20-a-ledger-that-may-only-fall-meets-a-legal-merge`](../reviews/2026-11-20-a-ledger-that-may-only-fall-meets-a-legal-merge.cn.md) | 一本「只许降」的账本，遇到一次合法合并带进来的新住户：账本该涨吗？ | 在 `reviews/` |
| [`2026-11-20-a-marker-that-asks-for-a-var-the-compiler-folded-away`](../reviews/2026-11-20-a-marker-that-asks-for-a-var-the-compiler-folded-away.cn.md) | A marker that asks for a `var` the compiler folded away before the printer saw it | 在 `reviews/` |
| [`2026-11-20-a-stated-reduced-rank-is-the-backward-halves-declared-exit`](../reviews/2026-11-20-a-stated-reduced-rank-is-the-backward-halves-declared-exit.cn.md) | 写明降维结果秩的函数，为什么把 `vjp` 挡在「反向半边的出口类型」上 | 在 `reviews/` |
| [`2026-11-20-may-a-law-reduce-only-when-the-extents-are-readable`](../reviews/2026-11-20-may-a-law-reduce-only-when-the-extents-are-readable.cn.md) | 一条法则能不能只在 extents 读得出时才归约？ | 在 `reviews/` |
| [`2026-11-20-parked-means-paused-or-deleted`](../reviews/2026-11-20-parked-means-paused-or-deleted.cn.md) | `parked/` 指的是「暂停」还是「已删」？两种含义并存时，读者该按哪个行动？ | 在 `reviews/` |
| [`2026-11-20-the-before-edit-graph-beyond-its-type-costs-six-green-cases`](../reviews/2026-11-20-the-before-edit-graph-beyond-its-type-costs-six-green-cases.cn.md) | 编辑前的图越界报成内部错误之后，六条一直是绿的用例红了 | 在 `reviews/` |
| [`2026-11-20-the-ecoop-item-1-row-is-not-a-pure-call-misread`](../reviews/2026-11-20-the-ecoop-item-1-row-is-not-a-pure-call-misread.cn.md) | 条目（1）与三条打印判据：四条读数一字未动，挡住它们的是「没写子句」，不是读法 | 在 `reviews/` |
| [`2026-11-20-the-higher-order-footprint-has-a-place-and-a-reader`](../reviews/2026-11-20-the-higher-order-footprint-has-a-place-and-a-reader.cn.md) | The higher-order footprint has a place to be written and a reader; what is left is the two shapes it cannot place | 在 `reviews/` |
| [`2026-11-20-the-log-softmax-tangent-the-comment-sums-p-dx-the-code-scales-by-p`](../reviews/2026-11-20-the-log-softmax-tangent-the-comment-sums-p-dx-the-code-scales-by-p.cn.md) | 一次读错「哪棵树」的上报，以及它教会的两件事 | 在 `reviews/` |
| [`2026-11-20-the-optimizer-calls-a-spent-growth-budget-a-fixpoint`](../reviews/2026-11-20-the-optimizer-calls-a-spent-growth-budget-a-fixpoint.cn.md) | The optimizer calls a spent growth budget a fixpoint, and the budget is reset on every call | 在 `reviews/` |
| [`2026-11-20-the-outer-jvp-needs-split-to-hand-out-static-code`](../reviews/2026-11-20-the-outer-jvp-needs-split-to-hand-out-static-code.cn.md) | 外层 `jvp` 要 `split` 交出静态可读的答案代码，那一步在 0.2.45 的范围里吗 | 在 `reviews/` |
| [`2026-11-20-the-refusal-of-an-unnamed-access-waits-for-the-declarations`](../reviews/2026-11-20-the-refusal-of-an-unnamed-access-waits-for-the-declarations.cn.md) | A refused access no clause can name: the ruling stands, the corpus cannot take it yet | 在 `reviews/` |
| [`2026-11-20-the-tangent-argument-record-is-not-written-by-the-transform`](../reviews/2026-11-20-the-tangent-argument-record-is-not-written-by-the-transform.cn.md) | 「哪个实参是切向」这张位图，`jvp`/`vjp` 造的调用一张都没写 | 在 `reviews/` |
| [`2026-11-20-the-two-derivative-graphs-are-not-in-the-canonical-document`](../reviews/2026-11-20-the-two-derivative-graphs-are-not-in-the-canonical-document.cn.md) | 「两张导数图」这一项按 `std::jgir` 现在的读法比的不是导数图 —— 该改措辞，还是该换读法 | 在 `reviews/` |
| [`2026-11-20-the-v1-jgir-document-is-a-function-of-the-binary-not-of-the-program`](../reviews/2026-11-20-the-v1-jgir-document-is-a-function-of-the-binary-not-of-the-program.cn.md) | v1 的 `std::jgir` 是二进制的函数，不是程序的函数 | 在 `reviews/` |
| [`2026-11-20-what-a-lifted-graph-s-second-segment-means-in-the-next-cut`](../reviews/2026-11-20-what-a-lifted-graph-s-second-segment-means-in-the-next-cut.cn.md) | 一张提升图的第 2 段，在下一刀 `split` 里是切向还是值 | 在 `reviews/` |
| [`2026-11-20-what-transpose-reads-a-lifted-kernel-call-by`](../reviews/2026-11-20-what-transpose-reads-a-lifted-kernel-call-by.cn.md) | `transpose` 转置一个提升过的法则核调用时，实参按什么读 | 在 `reviews/` |
| [`2026-11-20-when-a-laws-doc-formula-and-its-right-side-disagree`](../reviews/2026-11-20-when-a-laws-doc-formula-and-its-right-side-disagree.cn.md) | 律的文档公式与右端表达式不一致时，以哪条为准则？ | 在 `reviews/` |
| [`2026-11-20-when-a-ruling-read-a-success-line-as-the-failure`](../reviews/2026-11-20-when-a-ruling-read-a-success-line-as-the-failure.cn.md) | 当一条裁定把成功行读成了失败原因？ | 在 `reviews/` |
| [`2026-11-20-where-is-the-rework-list-r3-through-r7`](../reviews/2026-11-20-where-is-the-rework-list-r3-through-r7.cn.md) | 返工表 R3 到 R7 在哪：在 `questions-2026-10-29.md` 的 `.md` 那一半里 | 在 `reviews/` |
| [`2026-11-20-whether-jvp-and-vjp-build-two-graphs-of-one-function`](../reviews/2026-11-20-whether-jvp-and-vjp-build-two-graphs-of-one-function.cn.md) | `jvp` 与 `vjp` 对同一个 `f` 各造一张图 —— 两张图的边集合是不是不一致？ | 在 `reviews/` |
| [`2026-11-20-whether-jvp-of-a-closure-answering-function-is-a-pair-or-a-lifted-closure`](../reviews/2026-11-20-whether-jvp-of-a-closure-answering-function-is-a-pair-or-a-lifted-closure.cn.md) | `Jvp<F>` 是「(value, tangent) 那对」，还是「一个提升后的闭包」 | 在 `reviews/` |
| [`2026-11-20-whether-splits-forward-half-takes-a-tangent-port`](../reviews/2026-11-20-whether-splits-forward-half-takes-a-tangent-port.cn.md) | `split` 割「结果含函数」的图时，前向半要不要收切向端口 | 在 `reviews/` |
| [`2026-11-20-whether-the-second-with-parameter-is-the-operand-the-cut-drops`](../reviews/2026-11-20-whether-the-second-with-parameter-is-the-operand-the-cut-drops.cn.md) | 割说「一个节点的操作数不在它这一半的出口可达集合里」—— 掉的是第二个 `with` 参数，还是切线端口那道墙的下游？ | 在 `reviews/` |
| [`2026-11-20-whether-the-value-half-takes-tangent-ports`](../reviews/2026-11-20-whether-the-value-half-takes-tangent-ports.cn.md) | 值半要不要收一个切向端口 —— 割「提升过的函数」时的那条缝 | 在 `reviews/` |
| [`2026-11-20-who-reads-the-two-graphs-of-a-refused-capture-on-windows`](../reviews/2026-11-20-who-reads-the-two-graphs-of-a-refused-capture-on-windows.cn.md) | Windows 上那次「捕获被拒」：三个图的名字，只有一台能构建 Windows 的机器读得到 | 在 `reviews/` |
| [`2026-11-20-why-the-split-point-is-type-computable`](../reviews/2026-11-20-why-the-split-point-is-type-computable.cn.md) | （A）不必要：割点对「结果含函数」也是**类型可算**的 | 在 `reviews/` |
| [`2026-11-21-does-an-end-condition-that-mirrors-the-case-count-as-an-early-warning`](../reviews/2026-11-21-does-an-end-condition-that-mirrors-the-case-count-as-an-early-warning.cn.md) | 结束条件与用例自身的通过条件同构，这是不是问题？ | 在 `reviews/` |
| [`2026-11-21-how-does-a-lift-know-it-is-a-lift-at-build-time`](../reviews/2026-11-21-how-does-a-lift-know-it-is-a-lift-at-build-time.cn.md) | 构建期怎么知道一张图已经是提升的结果 | 在 `reviews/` |
| [`2026-11-21-the-record-and-the-type-do-not-say-the-same-thing-about-a-kernels-arguments`](../reviews/2026-11-21-the-record-and-the-type-do-not-say-the-same-thing-about-a-kernels-arguments.cn.md) | 「规则把切向写在哪个实参上」这件事，被调方的类型说不出 | 在 `reviews/` |
| [`2026-11-21-what-do-the-three-rewrite-operators-reach`](../reviews/2026-11-21-what-do-the-three-rewrite-operators-reach.cn.md) | 三个改写算子各读写什么资源？ | 在 `reviews/` |
| [`2026-11-21-what-extract-declares-and-where-a-capture-class-comes-from`](../reviews/2026-11-21-what-extract-declares-and-where-a-capture-class-comes-from.cn.md) | 改写家族的另外两条：`extract` 声明什么，闭包捕获的类从哪来？ | 在 `reviews/` |
| [`2026-11-21-where-does-the-capture-tangent-get-its-value`](../reviews/2026-11-21-where-does-the-capture-tangent-get-its-value.cn.md) | 捕获的切向从哪里拿到它的值 | 在 `reviews/` |
| [`2026-11-21-where-is-a-fill-built-closures-layout-recorded`](../reviews/2026-11-21-where-is-a-fill-built-closures-layout-recorded.cn.md) | 一个由 Fill 造出的函数值，闭包布局记在哪里 | 在 `reviews/` |
| [`2026-11-21-whether-a-pinned-sentence-follows-the-wall-it-was-pinned-to`](../reviews/2026-11-21-whether-a-pinned-sentence-follows-the-wall-it-was-pinned-to.cn.md) | 一句被钉住的拒句，墙自己挪走之后，用例该跟着挪吗 | 在 `reviews/` |
| [`2026-11-21-whether-transpose-can-say-its-signature-is-lifted`](../reviews/2026-11-21-whether-transpose-can-say-its-signature-is-lifted.cn.md) | `Transpose<F>` 说不出「我的参数里有一半是提升出来的」 | 在 `reviews/` |
| [`2026-11-21-which-reader-may-fill-a-lifts-value-half`](../reviews/2026-11-21-which-reader-may-fill-a-lifts-value-half.cn.md) | `Transpose<F>` 的那一格写不进签名：提升签名的 value half 由谁填 | 在 `reviews/` |
| [`2026-11-21-who-lifts-the-members-of-a-closure-fill`](../reviews/2026-11-21-who-lifts-the-members-of-a-closure-fill.cn.md) | 闭包构造 Fill 的成员，在配对提升里由谁提升 | 在 `reviews/` |
| [`2026-11-21-who-pairs-the-captures-of-a-body-built-closure`](../reviews/2026-11-21-who-pairs-the-captures-of-a-body-built-closure.cn.md) | 体内造出的闭包，谁负责把它的捕获配成对 | 在 `reviews/` |
| [`2026-11-21-who-supplies-the-primal-to-a-transposed-lift`](../reviews/2026-11-21-who-supplies-the-primal-to-a-transposed-lift.cn.md) | 谁把原值交给「线性函数的提升」的转置 | 在 `reviews/` |
| [`2026-11-22-one-rule-value-or-two`](../reviews/2026-11-22-one-rule-value-or-two.md) | `RuleObject` 与重写模块的规则值，合成一个还是两个 | 在 `reviews/` |
| [`2026-11-22-paused-branches-and-the-drift-gate`](../reviews/2026-11-22-paused-branches-and-the-drift-gate.md) | 暂停中的分支撞上「落后 100」这条闸门，闸门该不该对它们生效 | 在 `reviews/` |
| [`2026-11-22-residual-mlp-margin-was-already-thin`](../reviews/2026-11-22-residual-mlp-margin-was-already-thin.md) | `residual_mlp_large_bytecode` 的时间余量在 0.2 之前就没有，现在要不要抬 | 在 `reviews/` |
| [`2026-11-22-where-the-rule-instantiation-happens`](../reviews/2026-11-22-where-the-rule-instantiation-happens.md) | 0.4 只把「编译一次」放在值上，实例仍按程序的类型组合预先展开——这算 0.4 还是匹配那一项 | 在 `reviews/` |
| [`2026-11-23-a-literal-and-the-position-it-sits-in-decide-a-type-variable`](../reviews/2026-11-23-a-literal-and-the-position-it-sits-in-decide-a-type-variable.cn.md) | 位置上的载荷与字面量，谁决定类型变量的取值 | 在 `reviews/` |
| [`2026-11-23-an-operand-identity-is-a-uri-or-a-table-lookup`](../reviews/2026-11-23-an-operand-identity-is-a-uri-or-a-table-lookup.cn.md) | 一个 Oper 的身份是 payload 里的 URI，还是算子表查出来的名字 | 在 `reviews/` |
| [`2026-11-23-an-operator-uri-has-one-syntax-and-a-migration-owner`](../reviews/2026-11-23-an-operator-uri-has-one-syntax-and-a-migration-owner.cn.md) | 一条算子 URI 只有一种写法，而把 2,677 处改成它归谁 | 在 `reviews/` |
| [`2026-11-23-fill-declares-its-fields-as-parameters-and-reads-them-from-with`](../reviews/2026-11-23-fill-declares-its-fields-as-parameters-and-reads-them-from-with.cn.md) | `fill` declares its fields as ordinary parameters and reads them from `with`, so neither side can call the other | 在 `reviews/` |
| [`2026-11-23-float-and-f32-name-one-type-or-two`](../reviews/2026-11-23-float-and-f32-name-one-type-or-two.cn.md) | 一个 f64 的卷积答什么：`float`，还是 `f32` —— 规则的答案从入参来，还是从注册表来 | 在 `reviews/` |
| [`2026-11-23-how-a-backward-slice-names-the-position-before-the-first`](../reviews/2026-11-23-how-a-backward-slice-names-the-position-before-the-first.cn.md) | 反向切片的末端怎么写：`-1` 是唯一能用的写法，而它现在是故障 | 在 `reviews/` |
| [`2026-11-23-how-a-named-type-says-it-converts-to-a-stream`](../reviews/2026-11-23-how-a-named-type-says-it-converts-to-a-stream.cn.md) | 命名类型怎么声明「我能变成流」，以及 `..` 换了结果类型之后 golden 算谁的 | 在 `reviews/` |
| [`2026-11-23-iter-cannot-be-declared-so-the-lookup-carries-it`](../reviews/2026-11-23-iter-cannot-be-declared-so-the-lookup-carries-it.cn.md) | `__iter__` 写不出来，于是那条查找要替它承担 | 在 `reviews/` |
| [`2026-11-23-the-dots-type-column-for-a-structural-operator`](../reviews/2026-11-23-the-dots-type-column-for-a-structural-operator.cn.md) | DOT 的 `type=` 对一个写成算子的成员读/构造写哪种名字：`OPER` 加 URI，还是 `ACCS`/`FILL` 加原来的标签 | 在 `reviews/` |
| [`2026-11-23-two-cases-read-one-record-file-in-opposite-directions`](../reviews/2026-11-23-two-cases-read-one-record-file-in-opposite-directions.cn.md) | 两个用例按相反方向读同一份记录文件 | 在 `reviews/` |
| [`2026-11-23-what-a-read-of-a-cell-costs`](../reviews/2026-11-23-what-a-read-of-a-cell-costs.cn.md) | 「读一个格子」算不算一个效应，以及算子记录的沉默在放置判断里值多少 | 在 `reviews/` |
| `2026-11-23-who-holds-the-facts-store` | 事实层在生产里没有商店：一个 Store 的形状该由谁定 | 页不在（`questions/` 与 `reviews/` 都没有） |
| [`2026-11-23-who-owns-a-store`](../reviews/2026-11-23-who-owns-a-store.cn.md) | 「一个 Store」由谁造、由谁结束、由谁证它对 | 在 `reviews/` |
| [`2026-11-23-who-owns-freely-arrangeable`](../reviews/2026-11-23-who-owns-freely-arrangeable.cn.md) | 「可自由调度」这句判断归谁：事实层给一个 kind，还是各处自己拼 | 在 `reviews/` |
| [`2026-11-24-a-conversion-loses-its-order-edge-before-the-seal-sees-it`](../reviews/2026-11-24-a-conversion-loses-its-order-edge-before-the-seal-sees-it.cn.md) | 转换节点上的顺序边在封存之前就没了：「能不能丢」这个判据缺「会不会出故障」一项，缺在哪几处、由谁补 | 在 `reviews/` |
| [`2026-11-24-is-a-guarded-comprehension-over-one-overload-or-two`](../reviews/2026-11-24-is-a-guarded-comprehension-over-one-overload-or-two.md) | 一个守卫过滤掉的推导，是「一个重载」还是「两个」？ | 在 `reviews/` |
| [`2026-11-24-prelude-functions-with-bodies-and-layer-5`](../reviews/2026-11-24-prelude-functions-with-bodies-and-layer-5.cn.md) | prelude 内建层对**标准库模块**是否也生效？ | 在 `reviews/` |
| [`2026-11-24-stream-range-value-map-no-instance`](../reviews/2026-11-24-stream-range-value-map-no-instance.cn.md) | `map(1..5)` 该拒绝还是该编译？ | 在 `reviews/` |
| [`2026-11-24-what-stops-cxx-opt-and-rewrite`](../reviews/2026-11-24-what-stops-cxx-opt-and-rewrite.cn.md) | 视图答不出什么：`cxx/opt` 与 `rewrite` 停下来的地方，按能力归类 | 在 `reviews/` |
| [`2026-11-24-what-the-graph-view-does-not-answer`](../reviews/2026-11-24-what-the-graph-view-does-not-answer.cn.md) | 视图答不出什么：`onnx` 与 `tiles` 停下来的地方，按能力归类 | 在 `reviews/` |
| [`cc-2026-11-15-can-a-flaky-cell-wear-a-known-fail-mark`](../reviews/cc-2026-11-15-can-a-flaky-cell-wear-a-known-fail-mark.cn.md) | 一格会抽签的红，能不能戴 `known_fail` 记成常驻红？ | 在 `reviews/` |
| [`cc-2026-11-15-who-paces-the-stress-collections`](../reviews/cc-2026-11-15-who-paces-the-stress-collections.cn.md) | 压测收集要不要按墙钟配速？ | 在 `reviews/` |
| [`decorators-and-macro`](../reviews/decorators-and-macro.cn.md) | 装饰器的声明要不要带 `#macro`？ | 在 `reviews/` |
| [`graph-is-a-base-or-a-rename`](../reviews/graph-is-a-base-or-a-rename.cn.md) | `Graph` 是 `GCGraph` 改名，还是两者共有的基类？ | 在 `reviews/` |
| [`q-2026-11-15-should-the-deletion-come-before-the-carrying`](../reviews/q-2026-11-15-should-the-deletion-come-before-the-carrying.cn.md) | 先删，还是先搬：`(c)` 与 `(d)` 的顺序 | 在 `reviews/` |
| [`q-2026-11-15-what-path-a-diagnostic-prints`](../reviews/q-2026-11-15-what-path-a-diagnostic-prints.cn.md) | 诊断的位置行打印哪个路径形式 | 在 `reviews/` |
| [`q-2026-11-15-what-the-side-effect-warning-says-now`](../reviews/q-2026-11-15-what-the-side-effect-warning-says-now.cn.md) | 那条「副作用没有执行」的警告，现在该怎么说话 | 在 `reviews/` |
| [`q-2026-11-16-can-tee-capture-by-reference`](../reviews/q-2026-11-16-can-tee-capture-by-reference.cn.md) | 闭包按值捕获落地了，`tee` 还在按引用：这条规则今天报不报？ | 在 `reviews/` |
| [`q-2026-11-16-may-a-ref-write-that-nobody-reads-be-dropped`](../reviews/q-2026-11-16-may-a-ref-write-that-nobody-reads-be-dropped.cn.md) | 没人读的 `Ref` 写，可以删掉吗？ | 在 `reviews/` |
| [`q-2026-11-16-who-reports-when-two-rules-are-broken-at-once`](../reviews/q-2026-11-16-who-reports-when-two-rules-are-broken-at-once.cn.md) | 一个程序同时违反两条规则时，谁该报？ | 在 `reviews/` |
| [`questions-2026-10-31-does-a-version-edge-order-two-writes`](../reviews/questions-2026-10-31-does-a-version-edge-order-two-writes.md) | 版本边算不算"两次写同一资源的调用之间的排序" | 在 `reviews/` |
| [`questions-2026-10-31-tag-import-rechecks-prelude`](../reviews/questions-2026-10-31-tag-import-rechecks-prelude.md) | 从 `prelude` 引入一个名字，会让 `prelude` 自己的 `#op` 声明在没有实现模块的上下文里求值 | 在 `reviews/` |
| [`questions-2026-10-31-what-executes-a-value-taken-by-a-position`](../reviews/questions-2026-10-31-what-executes-a-value-taken-by-a-position.md) | 被位置取走的值，怎么拿到执行的理由（不靠 ctrl）？ | 在 `reviews/` |
| [`questions-2026-11-17-two-rulings`](../reviews/questions-2026-11-17-two-rulings.cn.md) | 两个必须由作者裁定的口子（2026-11-17 23:40） | 在 `reviews/` |
| [`questions-2026-11-18-rc23-two-orders`](../reviews/questions-2026-11-18-rc23-two-orders.cn.md) | rc23：两条指令互相冲突，而它现在是合入的唯一闸门 | 在 `reviews/` |
| [`the-switch-that-reaches-no-target`](../reviews/the-switch-that-reaches-no-target.md) | The switch that reaches no target | 在 `reviews/` |
