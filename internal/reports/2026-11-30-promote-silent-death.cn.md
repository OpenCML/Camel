# 晋级推送静默死亡：三次被读数推翻的假设，与最后那一次对照

- 日期：2026-11-30
- 范围：`scripts/lib/job.mjs`（后台作业的 spawn 形状）、`scripts/hooks/pre-push`（钩子本身无缺陷）、`scripts/promote.mjs`（晋级）
- 结论一句话：**后台子进程把 stdout/stderr 交给文件句柄时，sh 会在 node 退出的那一刻被带走** —— 于是 `pre-push` 钩子里 `promotion-record` 之后的三行（含 `allowed`）与后续逻辑全部不执行，作业以 `code=1` 静默结束。修法是把输出改成管道（或继承）再拷进 `worker.log`。
- 判定状态：**已根治并验证**（`develop = a3a41263b42f`，`promote` 自己推成功，见 §5）

## 1 症状

`promote --publish` 反复失败，形状每次都一样：

```
[promote] publishing a3a41263b42f…:refs/heads/develop
promotion-record: the tip a3a41263b4 has a promotion record (…)     ← worker.log 的最后一行
（此后什么都没有；无 pre-push: … allowed，无 process-traces:，无 push 结果）
退出码 1
```

三件事同时成立，且互相矛盾：

1. **同一个钩子手工跑成功**（`git push` 从 merge worktree 推 `develop`，`allowed` 正常打印）；
2. **同一个作业路径换个目标就恢复正常**（不推 `develop` 的作业没出过这个问题）；
3. **失败总发生在 `promotion-record` 之后** —— 而 `promotion-record` 是钩子里最后一个 `node` 调用。

第 3 条是关键：失败点不在钩子的**判断**上，而在钩子的**执行继续与否**上。

## 2 三次被推翻的假设（各自的反证）

假设按提出顺序，每个都附上推翻它的那条读数。

### 2.1 假设一：账号 / 权限（推 develop 的凭据不对）

- 反证：同一账号、同一 remote URL、同一 merge worktree，**手工 `git push` 成功**；`ls-remote` 前后 `develop` 未动，说明失败发生在**本地客户端**而不是服务端鉴权。
- 更硬的反证：把钩子按 git 的方式**直接喂 stdin**（`sh .husky/_/pre-push origin git@github.com:OpenCML/Camel.git`，stdin 给一行 refs）也能稳定复现 —— 根本没走到网络。

### 2.2 假设二：钩子把判据写到了 stdout（`allowed` 被吞）

- 反证：在临时副本里给钩子加 `trap 'echo "hook-exit $?" >&2' EXIT`，并在 `node …promotion-record.mjs` 那一行后加 `state=$?; echo "after-node state=$state" >&2`：
  - 作业路径下，**`hook-exit` 与 `after-node` 两行一行都没出现**；
  - 把 `node` 换成 `node --version`（不做任何事），**同样两行都不出现**。
- ⇒ 不是“写了但没进日志”，是**那之后的 shell 代码根本没有执行**。

### 2.3 假设三：node 版本 / 钩子里的 `set -u` / cwd

- 反证：`set -u` 之前在别的钩子（同样形状）里跑得好好的；cwd 与 `--show-toplevel` 一致；同一钩子手工跑（同一 cwd、同一 stdin）就正常。三个变量单独换，**失败形状不变**。

## 3 决定性的那一次对照：只改 stdio

到这一步剩下的唯一变量是**子进程的输出句柄**。同一个钩子、同一 stdin、同一 cwd、同一 node，只换 `spawn` 的 `stdio`：

| `stdio` | 结果 | worker.log 内容 |
|---|---|---|
| `['ignore', fd, fd]`（文件句柄，当时的写法） | **code=1** | 停在 `promotion-record:`，无 `allowed`、无 `process-traces:` |
| `['ignore', 'pipe', 'pipe']` | **code=0** | 三行齐全（`allowed`、`process-traces:`、push 结果） |
| `['ignore', 'inherit', 'inherit']` | **code=0** | 三行齐全，且临时副本的 `after-node state=0` / `hook-exit 0` 都打出来了 |

**这就是全部因果**：与 `detached` 无关（Windows 上它本来就是 false），与 `windowsHide` 无关，与钩子内容无关。

机制上可以这么理解（是本页的**解释**，不是读数）：钩子的 stdout/stderr 都是同一个文件句柄时，把该句柄写到底 / 关闭的时机与 sh 的退出检测互相影响，`node` 一退出，sh 就把整个脚本收掉了 —— 于是钩子里 `node` 之后的语句（`state=$?`、`allowed` 那行、`exit 0`）一行都不执行，git 看到的是钩子失败。

## 4 修法（决策者落，`fsh-dev`）

```
scripts/lib/job.mjs  run()  :
  -  spawn(program, args, { cwd, env, ..., stdio: ['ignore', fd, fd] })
  +  spawn(program, args, { cwd, env, ..., stdio: ['ignore', 'pipe', 'pipe'] })
     + 把两个流都拷进 worker.log
```

- 不碰钩子（钩子没有缺陷；`allowed` 打不出来是**宿主**没给它机会打印）。
- `fsh-dev @ 854b3fb503`（提交说明即“a child's output reaches the worker log through pipes, not the log's file handle”），合并提交 `83686d6831`。

## 5 验证（这一条是判据，不是叙述）

修法进 `integration` 后，在 `a3a41263b42f` 上起晋级：

```
promotion-record: the tip a3a41263b has a promotion record (internal/reports/2026-11-30-promotion-94.record.json): …
pre-push: refs/heads/develop from the merge worktree (D:/Projects/Camel-wt/publish): allowed
process-traces: a3a41263b42faa198275c9b5afed7945e4279fee adds no commit no remote holds; nothing judged
   45b5554511..a3a41263b4  a3a41263b42f… -> develop
```

- `origin/develop` 由 `45b5554511` 前进到 `a3a41263b42f`（`ls-remote` 独立核过）；
- 作业 `phase=done`、退出 0；
- **全程没有手推**（手推常设授权在这一刻收回）。

## 6 以后怎么查：“后台进程里静默失败”先查输出句柄

给下一次同类故障的检查顺序（顺序本身是这页的产出）：

1. **先看子进程的 stdout/stderr 是什么**（文件句柄？管道？继承？）——这是今天唯一有效的变量；
2. 在**被调用的脚本**里加 `trap … EXIT` 与“每个关键命令之后回显”的两行，**不要**只在外面看退出码；
3. 用**最小化对照**（同一钩子、同一 stdin、只换一处）复现，一次只换一个变量；
4. 把 `node` 换成 `node --version` 这类**几乎不做事**的命令 —— 若形状不变，问题一定在**执行环境**，不在脚本逻辑；
5. 只有当上面四步都指向脚本本身时，才去读判据。

> 一句话记住：**“它没打印”有两种，一种是没走到，一种是写进去了但没人看。先分辨是哪一种。**