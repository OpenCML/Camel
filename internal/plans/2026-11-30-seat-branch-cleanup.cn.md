# seat 枝清理处置页（2026-11-30 起草，未执行）

本页只写处置口径、四类清单与动作、执行顺序与验证；一支枝都还没删，一个标签都还没打。
取数时间 2026-11-30 08:00–08:10，取数在 `D:\Projects\Camel` 上做（只读）；
区间 `origin/integration` = `4f665ceda1`。

## 一、口径

1. **闸门只看 `lane/*`**：`--no-merged origin/integration` 在合并闸门那里是一条针对 `lane/*` 的规矩；
   `seat/*` 不进那道闸门，它多一支少一支不改变闸门读数。
2. **清理时机是 12-03 交付冻结之后**：交付前删座位枝等于在交付窗口里动历史，谁在等合并都读不到它了。
   本页可以现在写好，动作等 12-03。
3. **"内容已被覆盖"与"注释钩子干净"是两把尺子**：前者用 `git cherry`（patch-id）或
   `git diff <枝> origin/integration -- <枝改过的路径>` 判，后者用
   `node scripts/check-process-traces.mjs --root . --range "$(git merge-base origin/integration <枝>)..<枝>"` 判。
   两把尺子会打架，实测有三支 `seat/*` 属于"内容已被覆盖"而注释钩子仍红：
   `seat/batch118`（3 处，都在 `internal/tools/**`）、`seat/golden18`（1 处）、`seat/merge-vgi`（1 处）。

分类判据（逐支跑，命令见 §三末）：

| 类 | 判据 | 支数 |
|---|---|---|
| (a) 尖端是 integration 的祖先或同点 | `git merge-base --is-ancestor <枝> origin/integration` 为真 | 0 |
| (a0) 独有提交但零文件改动 | `git diff --name-only $(git merge-base origin/integration <枝>)..<枝>` 为空 | 4 |
| (b) 独有提交但内容已被覆盖 | 上面那组路径上 `git diff <枝> origin/integration` 无差，或 `git cherry` 无 `+` 行 | 26 |
| (c) 独有提交且未见覆盖 | 其余 | 63 |
| 合计 | | 93 |

(a) 严格口径是 0 支：`--no-merged` 已经把它排除了，逐支 `--is-ancestor` 复核也全为假。
真正"没有内容"的是 (a0) 那几支——它们有提交，但没有一个文件因此改变。

## 二、四类清单与动作

### (a0) 4 支：直接删

动作：`git branch -D <枝>`，不打标签（没有内容可留档）。

| 枝 | tip | ahead |
|---|---|---|
| `seat/batch62` | `71d0bd4570` | 1 |
| `seat/batch65` | `f6b1939f64` | 1 |
| `seat/editview-tmp` | `ee6916ae40` | 1 |
| `seat/revert-merged` | `43b672be7d` | 1 |

### (b) 26 支：先打 `archive/<枝名>-<sha8>`，再删

动作：`git tag archive/<枝名>-<tip8> <枝>` → 确认标签指向正确 → `git branch -D <枝>`。
标签是本地的（不推），删枝之后仍能从标签翻回那笔提交。

| 枝 | tip | ahead | 末笔 | 归属 |
|---|---|---|---|---|
| `seat/batch66` | `1bb07a85fe` | 8 | 11-29 00:21 Merge lane/program-pass-call: a pass is a call… | 未判 |
| `seat/batch68` | `cd3238bf74` | 8 | 11-29 01:14 Merge lane/program-pass-call: a pass is a call… | 未判 |
| `seat/cov-2` | `41311155ee` | 7 | 11-27 11:42 Merge the regenerated coverage table: the plan… | coverage table 重生成 |
| `seat/cov-3` | `d8cd5f67a2` | 7 | 11-27 11:44 Merge the regenerated coverage table: the plan… | coverage table 重生成 |
| `seat/cov-4` | `c54675ac1e` | 7 | 11-27 11:45 Merge the regenerated coverage table: the plan… | coverage table 重生成 |
| `seat/golden18` | `f85f5a3752` | 6 | 11-28 02:13 golden: the record follows the pair lift and t… | 未判 |
| `seat/rec-ah` | `aeadbdc843` | 4 | 11-27 17:28 The ast record and the census follow the take-… | 未判 |
| `seat/cov4` | `c71c532e20` | 3 | 11-27 05:57 coverage table: regenerated on the tree these … | coverage table 重生成 |
| `seat/cov5` | `20e86eb2bb` | 3 | 11-27 05:58 coverage table: regenerated on the tree these … | coverage table 重生成 |
| `seat/promote` | `4e24187f7a` | 3 | 11-24 20:58 reports: the promotion's first full-fast-layer… | 未判 |
| `seat/batch52` | `3e469752e0` | 2 | 11-28 21:44 Merge lane/draft-read-cut: the material page f… | 未判 |
| `seat/batch57` | `f67ec55137` | 2 | 11-28 22:11 ast: the two new law cases are recorded | 未判 |
| `seat/ic` | `c80efae34c` | 2 | 11-28 08:54 Merge lane/index-axis into integration | 未判 |
| `seat/merge-5` | `ebc3dace51` | 2 | 11-26 05:46 Lane branch: lane/overload-guard at 4ba455f192… | 合并车（末笔 subject 未说明归属） |
| `seat/onnx-tryrevert` | `bd9ab735ca` | 2 | 11-27 17:08 Revert "Merge lane/onnx-model: a model is a va… | 未判 |
| `seat/rec-defun` | `d8319356a3` | 2 | 11-27 11:55 The ast record and the coverage table describe… | 未判 |
| `seat/batch118` | `2f5a36fc28` | 1 | 11-30 04:37 Merge lane/remote-keep-script into seat/batch1… | 未判 |
| `seat/batch50` | `817e79c362` | 1 | 11-28 21:01 Merge lane/map-as-loop: a map is a loop, and t… | 未判 |
| `seat/batch70` | `1197815f3a` | 1 | 11-29 01:49 Merge fsh-dev: the publish refuses a measured … | 未判 |
| `seat/batch74` | `84ecc2f681` | 1 | 11-29 02:40 Merge lane/fvm-fastpath: the borrow rests on w… | 未判 |
| `seat/batch75` | `2504dad704` | 1 | 11-29 03:20 Merge lane/parallel-tasks step 2: a task that … | 未判 |
| `seat/carrier-dtail` | `0070c131b0` | 1 | 11-28 10:06 forward: give `:op/idx_take` the forward law t… | 未判 |
| `seat/merge-vgi` | `dc505b6a53` | 1 | 11-24 22:52 merge view-graph-identity: a conversion and a … | 合并车（末笔 subject 未说明归属） |
| `seat/rec-p` | `50ad435b19` | 1 | 11-27 13:15 The coverage table describes the tree the five… | 未判 |
| `seat/rec-revert-ast` | `1a9b2e9d5e` | 1 | 11-27 13:05 The ast record drops the row of the case the r… | 未判 |
| `seat/revert-abort-fix` | `cc5d36a256` | 1 | 11-27 19:49 Revert "Merge lane/abort-fix: a compiler-made … | 未判 |

### (c) 63 支：不删

动作：什么都不做。这一列"归属"只写能从句末提交信息或今夜读数里直接读到的；读不出来的一律 `未判`，
留给 12-03 之后按当时的读数重判。

| 枝 | tip | ahead | 末笔（时间 + subject 摘要） | 它在等谁 / 属于哪件活 |
|---|---|---|---|---|
| `seat/batch100` | `252a47e59e` | 70 | 11-30 00:23 registration: the pass descriptor, its kernel … | pass 即函数那件活：pass descriptor 与内核注册（末笔 subject 说的是它） |
| `seat/car127` | `3e7c3b93c0` | 60 | 11-30 06:14 Merge the autodiff line and the cc backward pa… | autodiff 线与 cc backward pass 的合并车（等 CC 12-03 交付） |
| `seat/batch126` | `f871c6a819` | 59 | 11-30 05:59 record: the pages and the selection table with… | 记录车：同上 |
| `seat/batch127` | `f05bc4a36a` | 59 | 11-30 06:12 record: the pages and the selection table with… | 记录车：同上 |
| `seat/batch125` | `f153d891fb` | 48 | 11-30 05:36 record: the pages and the selection table with… | 记录车：pages 与 selection table 跟随 autodiff 线与 cc backward |
| `seat/batch6` | `86e61cb009` | 32 | 11-28 10:49 parse: the AST record is re-read whole after t… | AST 记录重读（cap probe 落定后整份重读） |
| `seat/instrument` | `9afc71882a` | 32 | 11-24 19:37 docs: which scope this host's gh is missing, a… | host 上 gh 缺什么、跑 Act 的命令（11-24 写的文档） |
| `seat/batch99` | `6bd153256d` | 27 | 11-29 22:17 record: the selection table after the comment … | 记录车：注释修复后的 selection table |
| `seat/batch63` | `ce55c71979` | 23 | 11-28 23:51 Merge lane/onnx-run-squashed: the onnx model r… | 合并车：onnx-run-squashed（模型跑起来，dynamic_axes 退休） |
| `seat/batch73` | `d28bbccdb6` | 22 | 11-29 02:31 The two new cases say what the defect is, not … | 两个新用例：说缺陷是什么，不说哪张卡要的注释 |
| `seat/batch124` | `410b3c803a` | 21 | 11-30 05:16 record: the pages and the selection table with… | 记录车：pages 与 selection table 跟随 autodiff 第三批 |
| `seat/batch7` | `fb01ea95ca` | 21 | 11-28 10:58 parse: the AST record is re-read for the four … | AST 记录重读（四个标准库文件） |
| `seat/batch61` | `50dc2b8432` | 19 | 11-28 23:05 The comment on the save door says what it is, … | 保存门的注释指它是什么，不指哪条裁定留的它 |
| `seat/t1` | `1dd7e26c8c` | 17 | 11-28 11:05 p t1 | 探针，末笔 subject 只有 "p t1" |
| `seat/batch78` | `c0fa3eae58` | 16 | 11-29 04:01 The each node's comments name the step, not th… | each 节点的注释指名步骤 |
| `seat/ast-row4` | `b46c3c067f` | 14 | 11-27 04:28 ast hashes: the rows of the eight cases the ba… | ast hashes 记录（批量改写的八个用例） |
| `seat/batch109-probe` | `7310c4ead4` | 14 | 11-30 07:55 comments: a comment says what the code does, n… | 今夜的注释补丁已打在这一枝上（7310c4ead4）；内容仍待合并闸门 |
| `seat/batch40` | `91a90f0cdf` | 14 | 11-28 18:06 builder: the comments on a draft handle and on… | builder 注释：draft handle 与自检 |
| `seat/merge` | `9cc2eeaa4b` | 14 | 11-24 17:18 op-overload: the operator overloads resolve by… | op-overload 合并车（运算符重载按元数与类型解析） |
| `seat/ast-row3` | `4d4150c3e6` | 12 | 11-27 04:26 ast hashes: the pooling window case and the tr… | ast hashes 记录（pooling 窗口与 transpose 规则集） |
| `seat/batch85` | `35177f6b7f` | 12 | 11-29 05:17 Merge lane/progen-cut: a top-level value's ide… | 合并车：progen-cut（顶层值的身份随版本） |
| `seat/batch86` | `a5d23815ff` | 12 | 11-29 05:53 Merge lane/progen-cut: a `var` is bound to a v… | 合并车：progen-cut（`var` 绑到版本） |
| `seat/probe-argp` | `9a0fb5fc57` | 12 | 11-28 11:39 p argp | 探针，末笔 subject 只有 "p argp" |
| `seat/carrier-argp2` | `d3287fd4f4` | 11 | 11-28 09:50 transforms: the forward derivative of `one_hot… | transforms：`one_hot` 的前向导数是结果类型的零 |
| `seat/carrier-argp` | `60d35fa3a4` | 10 | 11-28 09:16 transforms: the forward derivative of `zeros_l… | transforms：`zeros_like` 的前向导数是零 |
| `seat/batch21` | `7a03db25d8` | 9 | 11-28 16:03 Merge lane/c4-round-source: a round value name… | 合并车：c4-round-source（round 值指名它读的来源） |
| `seat/batch12` | `f95983a23e` | 8 | 11-28 14:27 Merge fsh-dev: the collaboration pages, the pr… | fsh-dev 合并车（协作页、promotion 记录、runner） |
| `seat/batch80` | `e1744f7de2` | 8 | 11-29 04:17 Merge lane/efc2-ppc: the effect facts of a sec… | 合并车：efc2-ppc（二阶值的效果事实） |
| `seat/batch81` | `b12fa68595` | 8 | 11-29 04:23 Merge lane/onnx-run-squashed: the export pass … | 合并车：onnx-run-squashed（导出遍先找到请求） |
| `seat/rec-ag` | `b3fc86f904` | 8 | 11-27 17:19 The ast record and the census follow the take-… | ast 记录与 census 跟随 take-back |
| `seat/batch109` | `d9c6dbe47e` | 7 | 11-30 02:56 record: the pages and the selection table with… | 记录车：pages 与 selection table 跟随六条 lane |
| `seat/cov-table` | `ffad6f81b4` | 7 | 11-27 05:35 coverage table: regenerated on the tree the me… | coverage table 在合并产出的树上重生成 |
| `seat/batch39` | `d63cd15c42` | 6 | 11-28 18:04 tests: the comments and plan entries say why a… | 测试注释与计划条目：没有结果的 body 为什么继续不通过 |
| `seat/batch64` | `d8ef3ec991` | 6 | 11-29 00:06 The comment on a loop node's accesses says wha… | 循环节点访问的注释指代码做什么 |
| `seat/ast-batch8` | `94b44ce50b` | 5 | 11-27 05:35 ast hashes: the rows of the cases the last mer… | ast hashes 记录（最后一轮合并改写的用例） |
| `seat/carrier-ccl` | `224aeff25b` | 5 | 11-28 06:41 test: the gradient type a call site reads prin… | 梯度类型打印签名里的名字那件活 |
| `seat/doc3` | `407c7831dd` | 5 | 11-27 21:38 merge-seat: the green a batch answers to must … | merge-seat：一批所答的绿也要在同一尖上读 |
| `seat/rec-x` | `ce78b98196` | 5 | 11-27 15:13 The records follow the two rewritten parse cas… | 记录跟随两个被改写的 parse 用例 |
| `seat/batch29` | `4125395530` | 4 | 11-28 16:53 Merge lane/progen: the generator's VERSION and… | 合并车：progen（生成器的 VERSION 与两个仍写错的程序） |
| `seat/rec-ac` | `3f713f172e` | 4 | 11-27 16:52 The table follows the case the C2 shape brings | ast 记录与 census 跟随 C2 形状带来的用例 |
| `seat/rec-af` | `863a2c2916` | 4 | 11-27 17:18 The census counts the two cases the pass spell… | census 数 pass 拼写带来的两个用例 |
| `seat/batch96` | `d32db5dff1` | 3 | 11-29 10:51 record: the ast hashes follow the tree | ast hashes 跟随树 |
| `seat/cov10` | `e133cb8592` | 3 | 11-27 07:45 coverage table: regenerated on the tree these … | coverage table 重生成 |
| `seat/cov3` | `eaa30c377b` | 3 | 11-27 05:56 coverage table: regenerated on the tree these … | coverage table 重生成 |
| `seat/cov9` | `7130117a16` | 3 | 11-27 07:45 coverage table: regenerated on the tree these … | coverage table 重生成 |
| `seat/doc2` | `f040803c04` | 3 | 11-27 21:37 merge-seat: a batch is read on the plans it to… | merge-seat 文档：批次在它触到的计划上读，不在别的树上读 |
| `seat/batch101` | `5012a942a3` | 2 | 11-30 00:34 record: the selection table on the single card… | 记录车：单张卡的树上的 selection table |
| `seat/batch102` | `f3decbc6b6` | 2 | 11-30 01:10 record: the selection table and the pages on t… | 记录车：卡上的树上的 selection table 与 pages |
| `seat/batch105` | `c76af02129` | 2 | 11-30 01:51 record: the pages and the selection table afte… | 记录车：生成物通道之后的 pages 与 selection table |
| `seat/batch108b` | `7d6cbb131f` | 2 | 11-30 02:39 record: the pages and the selection table with… | 记录车：带 promote 工具的 pages 与 selection table |
| `seat/batch111` | `5f2f139b3b` | 2 | 11-30 03:17 record: the pages and the selection table with… | 记录车：带 cost probes 的 pages 与 selection table |
| `seat/batch114` | `46427e45e5` | 2 | 11-30 03:53 record: the pages and the selection table with… | 记录车：带 autodiff 枝的 pages 与 selection table |
| `seat/batch122` | `9c30ecd99d` | 2 | 11-30 04:51 Merge fix/phases-mean-column into seat/batch12… | 修 phases 段（fix/phases-mean-column 已合进它） |
| `seat/gen-artifacts` | `a248ce3716` | 2 | 11-27 05:37 coverage table: regenerated on the merged tree… | coverage table 在合并树上重生成 |
| `seat/rec-ae` | `2263c24f47` | 2 | 11-27 17:17 The ast record and the census follow the two c… | ast 记录与 census 跟随 pass 拼写带来的两个用例 |
| `seat/doc` | `9a2e44c82c` | 1 | 11-27 21:23 merge-seat: the four steps a batch with new .c… | merge-seat 流程文档（带新 .cml 的批次四步） |
| `seat/fix-2-1-reds2` | `54805b308a` | 1 | 11-26 16:22 docs(ai-reference): the stdlib-signatures regi… | stdlib-signatures 区段在快照后重生成 |
| `seat/fshdev-tier` | `904d78b98e` | 1 | 11-28 03:19 tmp: the tier-aware batch tool from fsh-dev a2… | tmp：fsh-dev 的 tier 工具，为 host 验证临时建的（12-03 后确认是否还要） |
| `seat/fshdev-tier4` | `eee4934328` | 1 | 11-28 04:16 tmp: the tier-aware batch tool and the tier-na… | tmp：tier 工具与 tier 命名的 runner，为 host 验证临时建的 |
| `seat/m3-ps2` | `e840db7ccb` | 1 | 11-24 21:40 merge precise-select: a run's record is comput… | 合并车：precise-select（一次运行的记录按它自己的目标算） |
| `seat/merge-seat-doc` | `9a2e44c82c` | 1 | 11-27 21:23 merge-seat: the four steps a batch with new .c… | merge-seat 流程文档（与 seat/doc 同一提交） |
| `seat/merge-tran` | `b36e90e907` | 1 | 11-25 01:05 report: two channels on one run, three seeds o… | 合并车：report 两个通道、9279 的三个种子 |
| `seat/opt-inline-net` | `79cf0fb1e0` | 1 | 11-28 08:45 opt-inline: the net change taken onto the curr… | opt-inline 的净改动被取到当时的尖上 |

## 三、执行顺序与验证

现在不执行；12-03 之后按这个顺序做，每一步都可回退：

1. `git fetch` —— 先让 `origin/integration` 是当时的尖；本页所有 `ahead/behind` 都会变。
2. 逐支打标签：`git tag archive/<枝名>-<tip8> <枝>`。标签名取枝名去掉 `seat/` 的剩余部分，
   `<tip8>` 取 `git rev-parse --short=8 <枝>`；同名标签已存在时停下报，不覆盖。
3. 删：只对复核后仍是 (a0)/(b) 的枝 `git branch -D <枝>`。删之前再跑一次分类命令——
   (c) 里可能有人已经合进来，也可能有枝被推进（本页起草时 `lane/export-model-one-road`
   就在两小时内换过 tip），按当时的读数删。
4. 抽查：`git fsck --no-reflogs --unreachable` 看有没有该留的提交落成不可达；
   有标签的枝不该出现在那里（`archive/*` 标签会保住它们）。
5. 报数：删了 N 支、打了 M 个标签、(c) 类留下 K 支；三个数用
   `git branch --list 'seat/*' | wc -l`、`git tag --list 'archive/*' | wc -l`、
   `git branch --no-merged origin/integration --list 'seat/*' | wc -l` 复核。

分类用到的命令（cwd = 仓库根，只读）：

```
git branch --no-merged origin/integration --format='%(refname:short)' --list 'seat/*'
git merge-base --is-ancestor <枝> origin/integration                                  # (a)：真 ⇒ 祖先/同点
git diff --name-only $(git merge-base origin/integration <枝>)..<枝>                  # 空 ⇒ (a0)
git diff --quiet <枝> origin/integration -- <上一行列出的路径>                         # rc 0 ⇒ (b)
git cherry origin/integration <枝>                                                    # 无 '+' ⇒ (b)
node scripts/check-process-traces.mjs --root . --range "$(git merge-base origin/integration <枝>)..<枝>"
git rev-list --left-right --count origin/integration...<枝>
```

## 四、风险

`seat/batch109-probe` 的 upstream 是 `origin/integration`（`git rev-parse --abbrev-ref seat/batch109-probe@{upstream}`
⇒ `origin/integration`）：在这一枝上裸跑 `git push` 就是直推 integration。删它之前先确认没有人在用，
且谁在这枝上用 `push` 之前先 `git push origin HEAD:refs/heads/<别的枝>`。这一条是整个清理里唯一会伤到
集成线的地方。
