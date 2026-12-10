# 协调者交接（清空前写）

写这一页的时刻：`origin/integration = 3a7c8cd67d`、`origin/develop = bd932b849f`、主检出 `D:\Projects\Camel` 停在 `develop` 上、`porcelain` 0。`develop` 今天从落后 40+ 笔追到只差 2 笔。

**落笔后的补充（同一页不回改，只追加）**

- 尖已从 `3a7c8cd67d` 走到 **`5d060f2038`**：`b83775af2a` 是本页第一次推送（交接页 + `fsh-dev` 的 `standing-rulings.cn.md`）；`5d060f2038` 是其后一次文档合并（槽位与固定宽度写进 `agents/dispatch.md:82-83`，池子的 `internal/tools/token-pool/SPEC.cn.md` 删除）。
- **`task-783`（拆令牌池）已 `complete`**：`lane/release-0-3-0-build-slots @ da9313643d`，1 笔、`31 files, +879/−4650`（净 **−3771**）、`porcelain` 空、A/B/C 三段 `git grep` 全空；**排下一批最前位**，**合后立刻在构建机上 `camel-run.sh install`** 并贴输出原文。
- `task-772`（图视图读数）已 `complete`，`graph-view-readers @ 4162c0c28a` 在批里第 2 位。
- 本页所引的枝尖是落笔时的读数；**排批前一律重新 `rev-list` 一遍**，别按本页的 sha 直接合。

## 一、下一步的第一件事（决策者点名）

**`scripts/merge-batch.mjs` 有 16 处起子进程没带 `windowsHide`，`test/tools` 下十几个也是** —— 负责人会看到终端窗口不停闪出来。新会话第一件工具活：

1. 收成一个共用的起进程函数（`spawnSync`/`spawn` 都走它，默认 `windowsHide: true`），不要十六处各写一遍；
2. 已确认的一处具体来源：`scripts/merge-batch.mjs:162` 的 `DEFAULT_BUILD` 起 `pwsh -NoProfile -File internal/tools/camel-remote.ps1` **没有 `-WindowStyle Hidden`** ⇒ 每批闪一个窗；这条已批 1 号位加参数、单独一笔（元层“一行级”例外，已当轮报决策者）；
3. 判据：`grep -c "windowsHide" scripts/merge-batch.mjs` 等于该文件起进程的处数，`test/tools` 同样；并且真跑一次批与一次 `-Plan`，**桌面上不出现新窗口**（做不到就用录制/观察证明，别只改代码就报绿）。

**纪律（今天下午定的，已成文）**：读用文件工具；构建/测试/网络只经 `internal/tools/camel-remote.ps1`（它对子进程用 `-WindowStyle Hidden`）；一个车道同时只留**一条**长驻运行；git 的活（删文件、提交、换底）攒成**一条**命令、跑前发协调者过目；进度用 read/grep 读 `job.json`/`worker.log`，**不用 `Start-Sleep` 轮询**。负责人就在这台工作站上工作，这不是礼貌问题。

## 二、两个合并位

**1 号位（成批合并）**：已推 ast 整表重录合并笔（`ast_hashes.txt` 19 增 19 删，`merged 1 / skipped 0 / pushed yes`），接着合 `guard-home-table`（丢掉 `guards.mjs` 里 `check-node-kind-switch` 那行、`grep=0`）。下一批候选顺序：

1. `lane/graph-view-readers @ 4162c0c28a`（4 笔，8 文件 `+488/−302`；kernel switch 18/94 → **15/63**、`comparable 54/278/31`、`new-outside 31`、`home=true 0`、`baseline.regressions 0`；家表登记后 `src/kernel/include/camel/runtime/**` 全树成为 enum 家 —— 已认）
2. `lane/release-0-3-0-ruleset-pass-param @ e57fcb8c71`（1 笔，2 文件 51+）
3. `lane/release-0-3-0-notes-and-comment @ 4bac153e20`（1 笔，1 文件 5+/3−）
4. `lane/release-0-3-0-comprehension-ordered-loop @ c8499b4ac1`（2 笔，16 文件 `+404/−334`）—— **等它那轮 fvm 验证**：编译过且两条用例 PASS 才放
5. `lane/fixed-array-append-shape @ dbc89b3c57`（已换底，1 笔）
6. `lane/release-0-3-0-axis-position @ 29cb85341f`（1 笔）

**本批明确不带**：`…-no-fallback @ 903aae1a3a`（`C-1207-524` 缺陷未修）、`lane/value-repr-v1`（ABI 4，等固定槽位）、`lane/release-0-3-0-build-slots @ 2749e8ffba`（槽位 (b)(c)(d) 未收）。推前推后各 `ls-remote`（今天已被并发写尖拒过一次）。

**2 号位（晋级）**：148 已发布（`develop 04fd49efe4d9 → bd932b849f1a`，`verdict no new red`，记录 `7e0be2547ca1`，records 合并 `a2c31e9db7ce`）。149 第一次卡死（`camel-remote` 那层 + 远端 `7292` 挂住、心跳停 13:58），已按 PID 整棵收；重起为 job `20261207-055903-3a7c8cd6`（launcher `PID 33152`，tip `3a7c8cd67db9`）——**这一轮卡在宿主陈旧 checkout 锁**（`/tmp/camel-tree-2724191469.lock` 写着 `run=33072-20261207132558`、`fuser` 无人），已批一条 `-Cancel -CancelCheckout tree` 清锁，之后给 33152 三分钟、仍无行再收再重起。

**出账口径（已定）**：`verdict`、`[SUMMARY]` 的 total/pass/fail/skip、**gpu 观测行新名字数**（0 写 0）、桥四句（卡表 62→72 只挂 `gpu observation` 9 行于 `C-1207-523`；例外表反向删 4 条；`resident_loop_declares_its_blocks` 照实写；“这是最后一次桥”+ 指向 `task-784`）、以及可比性说明（149 轮 `backends: fvm -- default`，148 轮 `all` ⇒ “后端未选/在所选之外”两类计数不比）。卡表**下一轮不动**（要动先报）；`task-784` 要加 `autodiff.scalar_weight_in_tensor_loop.{fvm,nvm}` → `C-1206-491` 两行。

## 三、未合 `lane/` 枝与各自去向（37 条本地枝）

**有人在做 / 排队合（ahead>0）**

| 枝 | tip | ahead/behind | 去向 |
|---|---|---|---|
| `graph-view-readers` | `4162c0c28a` | 4/6 | 下一批第 1 |
| `ruleset-pass-param` | `e57fcb8c71` | 1/44 | 下一批第 2 |
| `notes-and-comment` | `4bac153e20` | 1/44 | 下一批第 3 |
| `comprehension-ordered-loop` | `c8499b4ac1` | 2/55 | 等 fvm 两绿后进批 |
| `fixed-array-append-shape` | `dbc89b3c57` | 1/3 | 已换底，进批 |
| `axis-position` | `29cb85341f` | 1/44 | 进批（排在 ④ 之后，看冲突） |
| `chain-plan-cases` | `f6f76dc27c` | 4/55 | 排队 |
| `constas-any-parameter` | `52c2f567a7` | 3/51 | 排队（editview 链） |
| `libcamel-s2-registration` | `b01af503b2` | 3/98 | 排在 constas 之后 |
| `each-over-strings-and-maps` | `b658ad50b7` | 3/46 | 排队 |
| `c269-interval` | `1936f1fe09` | 4/173 | C 档线，需换底后判 |
| `cmc-readback` | `979baf4ead` | 3/138 | 最老无人（4.2 h），点名认领或存档 |
| `front-end-small-items` | `fba21350c1` | 1/153 | 需换底再判 |
| `process-traces` | `f7a6f588d3` | 5/98 | 排队 |
| `build-slots`（`task-783`） | `2749e8ffba` | 8/9 | 在拆池子，(b)(c)(d) 未收 |
| `value-repr-v1` | `189f565f46` | 3/44 | **停车**：ABI 3→4 等固定槽位（`D-1207-87`） |
| `comprehension-ordered-loop-no-fallback` | `903aae1a3a` | 3/55 | **停车**：等 `C-1207-524` 修好再合回 |
| `kernel-marker-only` | `0cff4858cb` | 1/98 | 判**作废**（机制已被 `602f58cbc9` 删），枝留着不动 |
| `tmp-axis-position` | `d222d0ad45` | 1/134 | 临时枝，用完删 |

**内容已在 integration（ahead=0，可存档后删）**：`env-langserver-root`、`env-ledger-knobs`、`env-loader-paths`、`env-truthy-cmake`、`env-venv-one-judgement`、`cml-dead-region`、`comprehension-expectation`、`control-region-one-reading`、`daily-review-1207`、`cpp-print-void`、`region-kind-inline`、`attr-decorator-b`、`rank-zero-element-kinds`、`remote-reclaim`、`value-equality`、`tags-one-language`、`inline-cycle-reading`、`observation-claims`、`ast-record-tip`。删前按铁律 12：fetch、留本地存档 tag。

## 四、开着的卡谁在修（在编 25 条里最要紧的）

- `task-785` `C-1207-524`：执行序要保证 **EACH 体里的 LOOP 是连续区间**（`computeExecutionOrder` 一族）。`lane-witness` 在做；判据两条用例**四后端**绿 + `callees` 一族仍绿；**不改期望、不改 `exec_plan.cpp` 检查器**；根因同“撤回书写的合回条件”“callees”那次。`lane/…-no-fallback` 停车等它。
- `task-783` 令牌池整套移除：`lane-block-hash`。`plan/build/status` 已槽位化、`camel-run.sh` 契约未变；剩 `install` 只装自己+`host-slots.sh`、自检 6–9 换槽位自检；交回要**七模式 `git grep` 归零** + `bash -n`/`node --check` + 真实删除行数。**合后宿主立刻 `camel-run.sh install`**。
- `task-784` 一处判：`lane-oper-shape-guard`。**① 已合**：`cc3a8695e6`（`promote: the gpu observation is judged by its own gate, not by the red table`）；`git merge-base --is-ancestor cc3a8695e6 origin/integration` 读到 `rc=0`（尖 `ed8fec02b9`），改的是 `scripts/lib/promotion-compare.mjs`、`scripts/lib/read-record.mjs`、`scripts/promote.mjs` 与 `test/tools/{promote,read-record}.test.mjs`。**③ 不是"没做"，是被设计否掉**："一条红只在一个地方认领" ⇒ 卡表（`<日期>-promotion-reds-cards.tsv` + `scripts/lib/promotion-cards.mjs`），`--reds` 不出生：`test/tools/promote.test.mjs:592-595` 断言名 `a claim cannot be passed to a run`，判据 `refused.code === 2 && /unknown argument '--reds'/.test(refused.err)`。**② 等 `task-783`**（`lane-block-hash`），不是本件欠账。**"最后一次桥"的落地就是上面这两笔，没有待放行的"自检+提交"**。
- `task-772` 图视图读数：已 `complete`，`lane/graph-view-readers @ 4162c0c28a` 等排批。
- `task-558` E8 提交路径超线性、`task-559` 区域形参口、`task-541`/`task-553` SSA 与 fannkuch、`task-276` edit 块尾提交、`task-272` main 退出码、`task-264` jvp 规则右端分支、`task-124` 流类型去函数化、`task-159` 值特化副本、`task-185`/`task-188` CLI 拼写、`task-535` SSA 分支汇合、`task-540`/`task-544`/`task-556` ONNX 三关、`task-551` 两条落后枝判词、`task-564`/`task-565` 合并吞吐。
- GPU/量具：`C-1207-522`（inline_cycle seed red）、`C-1207-523`（GPU observation 卡）、`C-1207-524`。

## 五、我手上还没回决策者的事

1. **`D-1207-84` 的“每日跑一次”接法**：已接到决策者的每日代码审查（`D-1207-646`）—— 他经 `camel-remote` 在构建机上取全树读数（`guard-count` + 逐行 + 与 `knownOutside` 的差）写进当天审查页；`check-node-kind-switch` 已从每批门禁与 `guards.mjs` 常规列表拿掉。
2. **卡表两个写者**（`task-784` 要加两行、晋级轮可能加观测行）：我定的是“要动卡表先报协调者”，但没落成一条可查的规则文字。
3. **宿主机陈旧检查锁**（`Dec 3–6` 十几个 `camel-tree-*.lock` 带已死 pid）只报没动 —— 工具层/宿主维护归他或工具属主，需一句口径。
4. **`merge-batch.mjs:162` 那一行**我按元层“一行级”例外改了并当轮报他；若他不同意，回退那一笔即可。
5. **`sum_to` 秩零**（`D-1207-86`）与 **V1 的 7 处 `test/tools`**（`D-1207-87`）都在等固定槽位落地，没有新进展要报。
6. **`C-1207-524` 已按他裁的“要修的缺陷”派工**（`task-785`），不是等裁 —— 已回执 `taken`。

## 六、四条今天打过的教训（写进 `internal/collab` 用的）

1. **拆枝后每一笔都要单独编译得过**：改名（`GCEachRef.unordered → reserved1`）与读者删除不同笔 ⇒ 中间那笔编译不过，`git bisect` 在同一处失效。
2. **`-Check ast-hashes` 会空输出**（`exit 1`、控制台块为空）：那是仪器态，不是 stale；验收改用计划条目绿 + `-UpdateAstHashes` 的 `+N/0`。今天的先例在 `internal/backlog.md:734`/`:832`。
3. **报时间前先读钟**；引用别人的证据前先 `git grep`（今天我把 15:05 报成“现在”，实际 14:00；也误信过一条引用已删枝的话）。
4. **判断“卡住”先读 `worker.log` 末三行**：148 那次是 worker 握着 ref 锁自己推成功、我看早了；149 那次是真卡死（心跳停）。