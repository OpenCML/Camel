# 新用例咬得住真改动，闸上却没人给它基：`--changed` 两读

**“两层同时不设防”：`frontend.ast_record` 因 `-Tier fast` 不跑，`frontend.ast_record_changed` 跑了却没有基。**

## 一、结论先说

`task-518` 加的 `frontend.ast_record_changed` 在**车道里**能咬住真改动：改一处注释 ⇒ `[FAIL] … 197.43 ms`，
原文 `ast hashes: 1 file(s) read, 1 stale (1 mismatch, 0 missing, 0 gone)`；改回 ⇒ 绿。

但它的范围来自 `CAMEL_TEST_BASE`（未设时 `origin/develop`），而这个变量在**合并闸**的路径上**到不了宿主**：
闸跑的是 `-Plan … -Tier fast`，而 `internal/tools/camel-remote.ps1` 只在自己的 `-Changed` 分支给远端命令加前缀。
于是闸上这条用例落到 `HEAD~1`——读的是“最后一笔”。而且闸是 `-Tier fast`，慢层那条整表读数也不跑。

**红的消失不是因为修好了，而是因为没人问。**

## 二、两读：设基 / 不设基

读数在宿主复制品上取（只读，不经构建；树内容 = 作者枝 `769403b9e3`，`git status` 空），基取 `96e909770c`。

### 设基 `CAMEL_TEST_BASE=96e909770c` ⇒ exit 0

```
[check-ast-hashes] golden test/plans/feat/parse/golden/ast_hashes.txt: 4821 recorded line(s)
[check-ast-hashes] install out/latest/bin/camel-parsecheck, built 2026-11-29 19:38:22
[check-ast-hashes] scope 2 of the 2 .cml file(s) this tree changed against 96e909770c, and no probe (a probe moves with the parser, not with a .cml); read in 0.0 s (2 process(es))
[check-ast-hashes] not read: 4819 of the 4821 recorded line(s) -- a diff run compares the rows its diff can have moved; the wide run is the whole record
ast hashes: 2 file(s) read, 0 stale; 4819 of the 4821 recorded line(s) were not read (a diff run against 96e909770c)
```

范围的两条就是这枝改过的 `.cml`（`git diff --name-only 96e909770c...HEAD -- '*.cml'`，
merge-base = `4bca2a6b1c`）：

```
test/cases/compile/tagged/err_nullable_argument_generic.cml
test/cases/compile/tagged/err_nullable_argument_shaped.cml
```

**“读出的 stale 数”必须与“没读的行数”同时写。** 上面那句 `0 stale` 只说“读的这两行是旧的”；
`4819 of the 4821 … were not read` 才说“这一遍没读全表”。两句同写，读者才不会把
“diff 跑一遍”读成“全表读过”——那是两种绿里的第二种，而这里要的是第一种。

### 不设 `CAMEL_TEST_BASE` ⇒ exit 0，落到 fallback

```
[check-ast-hashes] --base origin/develop: this checkout has no origin/develop (`git rev-parse --verify --quiet origin/develop^{commit}` answered nothing)
[check-ast-hashes]   using HEAD~1 (346afa081) as the diff base -- the scope below is against HEAD~1, which holds the last commit only, not the branch this one was cut from
[check-ast-hashes]   to narrow against origin/develop itself: `git fetch origin` so the name exists here, or name the fork point by sha: `--base <sha>`
[check-ast-hashes] 0 .cml file(s) changed against HEAD~1, 0 of them in the snapshot's corpus (0 out of it, e.g. the drafts)
[check-ast-hashes] nothing for this gate to read: a merge that changes no .cml of the corpus cannot leave the record stale, and no line of it was compared
```

fallback 会被**明说**，不静默：这是这个脚本自己的一条纪律（“读错基”要成为可发现的事故，而不是可原谅的失误）。
但“说明了”不等于“读到了”。

## 三、盲点的实体：`HEAD~1` 那次一条 `.cml` 都没碰

```
$ git diff --name-only 346afa081 HEAD
scripts/check-ast-hashes.mjs
test/plans/feat/parse/frontend.plan.toml
```

⇒ 车道落到 `HEAD~1` 时，`0 .cml file(s) changed against HEAD~1`，脚本按设计打印
“nothing for this gate to read”并 exit 0。**这不是“可能读不到”的风险，是可指名的**：
那一笔改的是生成器与计划，不是记录的对象。于是多笔车道里只要最后一笔没碰 `.cml`，
快层对这枝自己改过的 `.cml` 一无所知。

## 四、链条三行

1. `scripts/merge-batch.mjs:122-123` —— 合并闸的命令：
   `-Plan "{plans}" -Backends "{backends}" -Tier fast -Jobs 16 -TokenClass funnel -NoGpuWatch -FetchFile summary.json -FromThisRun`。
   **没有 `-ChangedBase`，也没有任何基的环境变量。**
2. `internal/tools/camel-remote.ps1:2377` 与 `:2383` —— 前者（`-Changed` 分支）
   `CAMEL_TEST_BASE='$changedBaseRef' node scripts/test.js --changed …`；后者（`-Plan` 分支）
   `cd $R/ && node scripts/test.js $planArgs --jobs …`，**不导出任何基**。整个文件里
   `CAMEL_TEST_BASE` 只出现在 `:2375`（注释）与 `:2377`。
3. `scripts/merge-batch.mjs:504`、`:531` ——
   `env: { …process.env, CAMEL_TEST_BASE: baseSha }`，只喂它**自己这一侧**的
   `test.js --changed --list`（选计划、选后端），**不跨 ssh**。

> 作者先前据第 3 行断言“合并位跑 gate 时会设 `CAMEL_TEST_BASE`”，实测不成立，
> 交回时已撤回。记在这里，因为“读到了一处设置，就以为它覆盖了另一条路”正是本页要说的事。

## 五、判词

**新用例能咬住真改动，但闸上没人给它基。**

两层同时不设防：慢层那条（`frontend.ast_record`）在 `-Tier fast` 的闸上根本不跑；
快层这条跑了，读到的是“最后一笔没碰 `.cml` ⇒ 0 changed ⇒ 绿”。

一行改法（**只报不实现**，归元层）：`camel-remote.ps1:2383` 的命令前加同一个前缀，值用**本侧算好的
merge-base sha**（宿主上有提交对象、没有分支名：`git cat-file -e 96e909770c` 通过，
`origin/develop`/`develop`/`origin/integration` 全不存在）。先例在同一个文件里：
`:2645-2647` 对 `--changed` 类 checker 已经这么做，注释写着
“the base the host sees is useless for the question … the question is asked here, on the caller's checkout”。

## 六、复现（只读，不改树）

```bash
# 设基：范围是这枝改过的 .cml，exit 0
ssh <build-host> 'cd <host tree>; CAMEL_TEST_BASE=96e909770c node scripts/check-ast-hashes.mjs --changed'

# 不设基：落到 HEAD~1，exit 0，打印 "nothing for this gate to read"
ssh <build-host> 'cd <host tree>; env -u CAMEL_TEST_BASE node scripts/check-ast-hashes.mjs --changed'
```

附记：读数时基取 `96e909770c`；此后 integration 尖移到 `16983cd4dc`（`96e909770c` 是它的祖先），
同一棵树用新尖做基，范围仍是上面那两条 `.cml`（`git diff --name-only 16983cd4dc...HEAD -- '*.cml'`）。

本页不改任何实现、不动 `ast_hashes.txt`、不新增判据；两条读数都是 `exit 0`，
差别只在**它读了哪些行**。