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