# 同一个缺口，两条车道各补了一次：`ast_hashes.txt` 的 11 行撞车

**“两条车道补同一个洞，说明缺的是一个指派的补洞人。”**

## 一、洞是怎么来的：11 个用例进了树，记录没跟上

`test/plans/feat/parse/golden/ast_hashes.txt` 里没有这 11 个**已跟踪**用例的行：

```
test/cases/compile/transforms/loop_{for_while,struct_weight,two_states,two_tangent_states,while}_gradient.cml
test/cases/compile/transforms/recursion_refused_{mutual,not_in_tail_position,two_calls}.cml
test/cases/compile/transforms/tail_recursion_{branch,scalar,tensor}_gradient.cml
```

它们是求导那批枝（A5 批）带进来的用例：文件在、用例在跑、记录里没有行。
只读检查把它们逐条报出来，形态是**一行一条**：

```
missing  test/cases/compile/transforms/loop_struct_weight_gradient.cml   recorded -   now dae5312dd8965776 ok
missing  test/cases/compile/transforms/recursion_refused_mutual.cml      recorded -   now 45e8d0633946deed ok
```

**为什么一直没暴露**：`frontend.ast_record` 这条用例在
`test/plans/feat/parse/frontend.plan.toml` 里写着 `tier = "slow"`，而 `npm run test` / 快层只跑 fast 层
⇒ **快层干净不等于全层干净**——整层读数（`-Tier all`）才会读到它。这是同一个族里的第二个实例
（第一个是 `promote.mjs:805`）。

## 二、撞车：两条车道补了**同一批 11 行**

| 车道 | 提交 | 补法 | 结果 |
|---|---|---|---|
| `lane/ast-hashes` | `bd16aced5a`（已随 `batch109` 在合并车里） | `-UpdateAstHashes` | 11 行 |
| `lane/nullable-not-implicit`（本页作者，为 `frontend.ast_record` 的读数） | `b2551260f4` | `-UpdateAstHashes -AstOnly` 点名同一批 11 个路径 | 11 行 |

**逐字节相同**：同一批 `transforms/*.cml`、同一批哈希（记录是**派生**产物，同一棵树同一批输入，工具产出就是同一份文本）。取证读数是那 11 行在两侧的 numstat 都是 `+11/−0`，且记录内容相等。

⇒ **处置：只留一份。** `lane/nullable-not-implicit` 若将来进合并车，**先 rebase 到含 `bd16aced5a` 的尖**；冲突时取**已有一侧**（同内容）。**不许为了让合并干净去删那 11 行**——删了就退回到“文件在、记录无”的第一个洞。

## 三、教训：同一缺口的补法要指定一条路

两件事值得分开记：

1. **记录面是树的函数，不是人的函数**。谁都能用工具 `-UpdateAstHashes` 重录，产出必然一致
   ⇒ 撞车**无害**，但**无意义地多出一笔**；合并时按“同内容取一侧”处理即可，不要发明第三份写法。
2. **“缺一个指派的补洞人”**。这次两条车道并行发现同一个洞（都因为跑到了 `frontend.ast_record` 红），
   各自都按规矩补了。要避免的**不是**补，而是**没人被指派**：
   - 加 `.cml` 的枝**自带记录**（决策者已被告知：后续加用例时自己带上记录）；
   - 快层绿**不作为**“记录是新的”证据（`tier = "slow"` 的那条谁都读不到）；
   - 合并车上做一次全层读数，撞车的两份记录在合并时收成一份。

## 复现命令（不改树，只读）

```powershell
# 哪 11 个文件缺记录（本树口径）
pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path . -Plan test\plans\feat\parse\frontend.plan.toml -Tier fast -NoBuild
# 期望：ast hashes: 4813 file(s) checked, 0 stale
```

记录面唯一来源仍是 `frontend.ast_snapshot`（`-UpdateAstHashes` 只是提前用同一仪器写），
本页不新增任何判据、不改 `ast_hashes.txt`。