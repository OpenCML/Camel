# 接收端闸：装之前先问谁还在推，装之后必须造一次前进

> 两条规矩，都出自 2026-12-11 装了宿主裸库 `pre-receive` 又被摘下的那一小时。前一条是**顺序**，后一条是**自测**；
> 顺序错会当场压停全队读数，自测错会让人以为已经验过。

## 一、装"接收端"闸之前，先问"现在还有谁会往这里推"

**现象**（当晚原文）：宿主裸库 `/home/zjwei/camel-work/Camel.git` 的 `pre-receive` 在 18:00 生效，而
`scripts/merge-batch.mjs:333` 仍是 `push <where> ${sha}:refs/heads/integration`，
`internal/tools/camel-remote.ps1:2930` 仍是 `push <where> ${truthSha}:refs/heads/integration` ⇒ 凡镜像需要前进的批全被拒：
座位 1 的 B1+B1b、B2 两批报 `the host staging could not be brought to …`，C 批 `exit 2`。
摘钩子、把两支对回 `c8e44d2fd0` 之后才恢复。

**规矩**：闸拦的是"谁在推"，而推的人**不止你要改的那两处**。`camel-remote.ps1` 是**每棵树自己的一份副本**，
谁的工作树没换底，谁就是旧写法 ⇒ **闸的生效范围大于改动的覆盖范围**。所以接收端闸的安装顺序固定为：
① 改动进 `integration`；② 换底广播并**抽树核过**（不是听谁说换完了）；③ 装；④ **当轮**让所有在跑的车道各起一趟最小运行验收。
例外只有一个：闸能装在改动之前，仅当**此刻没有任何在跑的推送者**——而这句话当晚就不成立。

**判别命令**（贴进交回）：
```
grep -n 'refs/heads/integration' scripts/merge-batch.mjs internal/tools/camel-remote.ps1
git -C <任一车道树> log --oneline -1 -- internal/tools/camel-remote.ps1     # 是不是新三步那一版
```

**出处**：`internal/tools/host-bare-guard/pre-receive.sh`、`camel-remote.ps1#Sync-StagingIntegration`、
`merge-batch.mjs#mirrorIntegration`；宿主 `tangshan88` 上 `hooks/pre-receive.disabled`（1588 B，18:00）。

## 二、"相等时不出错"不能当闸的自测

**现象**（同一晚）：钩子生效之后，一次 `camel-remote -NoBuild` 跑**没有任何报错**——因为那一刻
`staging = GitHub = 1c97f309a2`，同步步走的是"相等、不推"的分支，**根本没有推送动作**，屏障自然不显形。
同一棵树上换成"镜像落后一格"（空 scratch 裸库 + 同一个钩子）再跑，才走到搬镜那一步：
```
[camel-remote] the staging's integration is not the repository's: origin has c8e44d2fd014…, the staging has nothing (the ref does not exist); bringing the mirror forward before the push
[camel-remote] the staging now has c8e44d2fd0149ab752ac8e9bfec83c8f485f338d at refs/heads/integration (it had nothing (the ref does not exist)).
```
反证也一并取到（同一钩子、快进推 `refs/heads/integration`）：
```
remote: this is the staging mirror: integration and develop follow GitHub, push to origin
 ! [remote rejected]       HEAD -> integration (pre-receive hook declined)      exit=1
```

**规矩**：闸只在**它拦的那个动作发生**时才起作用，而"相等"恰好不产生那个动作 ⇒ **自测必须制造一次前进**：
镜像落后一格，让它真走搬镜那一步；同时取一次"该被拒的推"的原文。两条缺一条，"验过了"就是没验。

**判别命令**：
```
# 造一次前进（测试裸库，别用真的 integration）
git init -q --bare /tmp/probe.git && cp <bare>/hooks/pre-receive /tmp/probe.git/hooks/ && chmod 0755 /tmp/probe.git/hooks/pre-receive
git push <host>:/tmp/probe.git <sha>:refs/camel-mirror/integration     # 临时引用应放行
ssh <host> "git -C /tmp/probe.git update-ref refs/heads/integration <sha> && git -C /tmp/probe.git update-ref -d refs/camel-mirror/integration"
git ls-remote <host>:/tmp/probe.git refs/heads/integration            # 应等于 <sha>
```

**出处**：`internal/tools/camel-remote.ps1#Sync-StagingIntegration` 的"相等即返回"分支；上面两段回执；
`camel-remote` run `20261211_180429_62252_exxg`（`[SUMMARY] total: 4, pass: 4, fail: 0`，1 次编译）。

## 三、顺带一条：两处写同一形状，真代价不是代码

两个镜像步（`merge-batch.mjs` 与 `camel-remote.ps1`）各写了一次"推临时引用 → 裸库内 `update-ref` → 删临时引用"。
今晚的漂移**不是"没共用"**，而是**两处都不知道对方改了钩子的语义**（一处改了推法，另一处照旧推 `refs/heads/integration`）。
⇒ 共用的真价值是**"钩子的名字、临时引用的形状只有一处定义"**，省代码只是附带。要不要共用由工具面的负责人拍，
但**这条取舍连同它的理由要写在卡面上**，将来谁拍都有依据。
## 四、安装的判据里"两次前进"不是两次 `-NoBuild`

真宿主裸库上的**"前进"读数由批记提供**，不由 `-NoBuild` 提供：批每趟自己搬镜并留下三行
（`the host staging's integration was <a>; it is <b> now` / `staging push phases: …` / `staging refs: N, removed 0, kept N commit-named`）。
一条 `-NoBuild` 只有在**两支不相等**时才会前进；相等时它走"相等即返回"，**打印的是"不假装动"**——那是另一条分支的读数，不是前进。

⇒ **安装前后各跑的那一次 `-NoBuild` 对齐的是"同一条命令、两种分支各一次"**：装前那次通常落到"相等"（证明没有可移动的东西时它不假装动），
装后那次才是"有新东西时它真的动"。**把两次都说成"前进"是记串**。

**装后那一趟的命令与六行回执**：

```powershell
internal/tools/camel-remote.ps1 -NoBuild -Path <树> -Plan <一个小计划>
```

回执照这六行贴，任一条不成立就写"没走成"，不补话：
`waited N s for the staging sync`、`bringing the mirror forward…`（或"相等、不推"）、
`the staging now has <sha> at refs/heads/integration (it had <sha>)`、`state=`、`exit`、`hostname`。

**安装的时点**：**先让一趟带发布的晋级用今天这套跑通、拿到它的镜像三行**，再装。
装早了的风险是固定的：晋级自己那次搬镜若被"老三步的树副本"推成的形状拒掉，
"第一次真晋级读数"就变成"护栏第一次误拒"。

## 五、这份自检没有覆盖的一个形状（已知缺口，不在本页修）

三条新检查只探 `refs/heads/integration`、`refs/heads/develop` 与一个临时引用 `refs/camel-mirror/probe`。
若有人把钩子改成**额外拦 `refs/camel-scratch/*`**（`camel-remote` 推的是这个前缀），这份自检**仍是绿的**——
那条只有真裸库上跑一次 `camel-remote` 才看得见。

- **今天不补这条检查**：加检查是工具行为，归决策者；
- **装后若某趟 `camel-remote` 在推 `refs/camel-scratch/*` 时被拒**，先读拒的原话：不是"只拦 integration/develop"那句，就说明钩子被放宽了——那是新事实，不是这个缺口；
- 要堵就加一条与现有一模一样的放行检查（`refs/camel-scratch/probe`），**加的时候连同本页这五行一起改**。
## 六、晋级那侧的"三行"与批那侧不是同一句（195 实测）

批（`merge-batch` 的 `mirrorIntegration`）打的是 **`the host staging's integration was <a>; it is <b> now`**；**晋级（`promote.mjs` 走 `camel-remote` 的 `Sync-StagingIntegration`）不打这一句**。晋级侧能用来判"搬镜走成了"的是这五行：

```text
[camel-remote] staging push phases: gate=… ssh=… receive-pack=… advertisement=… pack-start=… end=… (+8.1 s)
[camel-remote] staging refs: 2570, removed 0, kept 2569 commit-named
[camel-remote] waiting for the host checkout's git fetch (<宿主树>, remote origin = the staging repository, ref refs/camel-scratch/<id>)
[SUMMARY] total: … / pass: … / fail: … / known …
[known] N case(s) taken in as known: …
```

**两条口径**：
- **"三行"是批的说法，晋级的说法是上面这五行**；把批的句子当成晋级也一定有，会在一次真晋级上误判成"搬镜没走成"。
- **`[SKIP] selfchecks.camel_staging_push_phases` 不是红**：晋级路径上这一项自检被跳过（它自己要推一次裸库，晋级不推）。代价是**"push phases 的读数有没有被正确产出"这件事，在晋级路径上没有自检守着**——所以判它只能靠**原文五行里的 `(+8.1 s)` 与 `end=`** 这种形状，以及"`staging refs:` 那行的三个数"。

## 七、`hostname` 不在晋级日志里（195 实测）

`worker.log` 里 `hostname` **0 行** ⇒ "这趟在哪台宿主上跑的"在晋级日志里**取不到**。报读数时照实写"取不到"，不要用 `tree` 路径反推机器名（路径里有 `.slots/build-N` 但那是槽位，不是主机）。归决策者：这是量具缺口，不是某条车道的错。