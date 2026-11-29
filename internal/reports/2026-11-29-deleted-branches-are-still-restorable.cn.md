# 删掉的枝还能不能取回：27 条删枝的还原读数

## 一句结论

今晚删掉的 27 条枝，**尖端提交全都还在、全都被某个存活 ref 含着**（`git cat-file -e <sha>^{commit}` 逐条 exit=0，`for-each-ref --contains` 逐条有命中）⇒ **每一条都能用一句 `git branch <名> <sha>` 还原**，没有一条需要 reflog、`fsck` 或"希望 gc 还没跑"。**没有报警项**。

## 为什么不能靠 reflog 找"删了什么"

```
$ git reflog --date=iso --all | Select-String 'branch: Deleted'
（0 行）
```

`git branch -d` 不往 `HEAD` 的 reflog 写删除记录，而被删枝自己的 reflog 文件随 ref 一起消失。所以**删枝的时刻 git 不留痕**：下表"删的时刻"一列是本会话命令日志里的批次先后，**不是 git 读数**；尖端 sha 才是读数，并且它逐条可验。

## 逐条读数

| 枝 | 删的时刻（批次，非 git 读数） | 删除前尖端 sha | `cat-file -e` exit | 存档标签 | 最后落在哪 | 判定 |
|---|---|---|---|---|---|---|
| `doc/each-opt-payload` | A（约 09:2x） | `0afc0f1ad5` | **0** | `archive/each-tails-red` | origin/develop（最先含它的 ref：`backup/blocks-scope-13`） | 可还原 |
| `doc/each-push-rules` | A（约 09:2x） | `8deaa17dd6` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `land/docs-cli-and-r4` | A（约 09:2x） | `4b52a2fbf8` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `merge/docs-each-opt` | A（约 09:2x） | `ef168443d3` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `merge/docs-each-push` | A（约 09:2x） | `738ecd4bfd` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch87` | A（约 09:2x） | `c4939fd9b2` | **0** | `archive/each-tails-red`、`archive/var-param-writeback-2026-11-29` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch88` | A（约 09:2x） | `779888ce85` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch89` | A（约 09:2x） | `9575f3f7b1` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch90` | A（约 09:2x） | `4404e5efb4` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/asptr-guard` | B（约 09:3x） | `13f3d6356a` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/fvm-fastpath` | B（约 09:3x） | `5c4edcddab` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/graph-kind-each` | B（约 09:3x） | `5a0cde2b92` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/misc-docs-2` | B（约 09:3x） | `a4e449c6bc` | **0** | `archive/each-tails-red` | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/r18-citation` | B（约 09:3x） | `7c068a47e6` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/speed-timing` | B（约 09:3x） | `e44b6d86f5` | **0** | `archive/each-tails-red` 等 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/ssa-residue-inventory` | B（约 09:3x） | `2861dbfebf` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch91` | B（约 09:3x） | `6bf530f4bd` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `seat/batch92` | B（约 09:3x） | `34cfee7a05` | **0** | 无 | origin/develop（`doc/red-triage-26959749`） | 可还原 |
| `seat/batch93` | B（约 09:3x） | `8a9236f55d` | **0** | 无 | origin/develop（`doc/red-triage-26959749`） | 可还原 |
| `lane/parallel-tasks` | C（约 09:4x） | `915b45985f` | **0** | 无 | origin/develop（`lane/docs-gates-and-goldens`） | 可还原 |
| `lane/xfail-onnx-markers` | C（约 09:4x） | `44182d9899` | **0** | `archive/2026-11-28-*` 等 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/onnx-run-squashed` | C（约 09:4x） | `4a27fd1a57` | **0** | 无 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/draft-key` | C（约 09:4x） | `e1d87a6e6c` | **0** | `archive/2026-11-28-*` 等 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/comment-hygiene` | C（约 09:4x） | `483b81e030` | **0** | `archive/2026-11-28-*` 等 | origin/develop（`backup/blocks-scope-13`） | 可还原 |
| `lane/prl-idle-wake-report` | D（约 10:1x） | `3784d7ae17` | **0** | 无 | origin/develop（`lane/backlog-receipts`） | 可还原 |
| `lane/jgir-accesses` | 合并位那批（不是我删的） | `15b731b45b` | **0** | 无 | origin/develop（`lane/docs-gates-and-goldens`） | 可还原 |
| `merge/docs-red-triage` | 合并位那批（不是我删的） | `413349b0ef` | **0** | 无 | origin/develop（`doc/red-triage-26959749`） | 可还原 |

## 判据与还原方式

- **可还原的意思**是两句读数，不是一句"标签在"：`git cat-file -e <sha>^{commit}` = 0（对象在库里），且 `git for-each-ref --contains <sha>` 有命中（**它还被某个存活 ref 含着，不是 dangling**，所以连 gc 都不怕）。
- **谁能还原**：任何有本地克隆的人，一句 `git branch <枝名> <sha>`，不需要 reflog、不需要 `git fsck --lost-found`、不需要原始工作树。**存档标签只对"有人记得标签名"有用；sha 才对所有人有用**。
- 27 条里有 19 条早在 `origin/develop` 里（reachability 合并），其余 8 条也都被 `backup/blocks-scope-13`、`doc/red-triage-26959749`、`lane/docs-gates-and-goldens`、`lane/backlog-receipts`、`backup/blocks-scope-pre-rebase-814178173f` 这些存活 ref 含着。

## 报警段

**无。** 没有任何一条"删了且内容只存在于已消失的 ref 里"的枝：27/27 对象在、27/27 被存活 ref 含。

## 一条口径（写在这里，下次先看这句）

**`-d` 结构上删不了"内容不丢但不是 reachability-合并"的枝**：`git branch -d` 只看后一个条件，内容等价不使它放行 ⇒ 它必然拒绝，能删的只有 `-D`。而 `-D` 是不可回退的语义动作，只给"自己这次创建并有创建记录"的东西用。所以当 `-D` 被禁时，"要不要删"这个问题是自答的：**不删，留枝 + 存档标签**；标签记的是 sha，而 sha 才是还原的钥匙。