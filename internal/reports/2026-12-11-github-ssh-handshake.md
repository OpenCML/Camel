# 工作站到 GitHub 的 SSH 握手：十趟读数

只读排查（不改 `~/.ssh/*`、不改 git config、不改代理、不写 `known_hosts`），采集机 `kogler-workstat\zhenjie`，`OpenSSH_for_Windows_9.5p2`，PS 7.7.0，2026-12-11T11:47~11:58+08:00。原始文件在 `D:\Temp\sshdiag\`（`REPORT.md` 为完整版）。

## 结论先写

**"22 不稳"不是握手问题，也不是 TCP/路由问题，是一次确定的失败：主机密钥校验。**

十趟里每一趟都 `Connection established`、互发 `SSH2_MSG_KEXINIT`、协商 `curve25519-sha256`、收到 `SSH2_MSG_KEX_ECDH_REPLY`、拿到 `Server host key: ssh-ed25519 SHA256:+DiY3wvvV6TuJJhbpZisF/zLDA0zPMSvHdkr4UvCOqU=`，耗时 1.2–4.4 s，**没有一次超时、没有一次 KEX 卡点**。22 那 5 趟全部停在 KEX 之后的**主机密钥校验**；443 那 5 趟每次都走完到 `Authenticated` / `Hi Kogler7!`。

## 为什么 22 会停在主机密钥校验

`~/.ssh/config` 有一块 `Host github.com`：`HostName ssh.github.com`、`Port 443`、`User git`、`IdentityFile C:\Users\魏振杰\.ssh\id_rsa`（无 `ProxyCommand`、无 `ProxyJump`）。`ssh -G github.com` 的生效值是 `hostname ssh.github.com` `port 443`。

于是 `ssh -T -p 22 git@github.com` **实际连的是 `ssh.github.com:22`**——`-p` 只覆盖 `Port`，`HostName` 仍被改写成 `ssh.github.com`。而 `known_hosts` 里：第 1/2/3 行是 `github.com`（rsa/ecdsa/ed25519），第 48 行是 `[ssh.github.com]:443`（ed25519），**没有 22 端口那种 `ssh.github.com` 形式的条目**（非标准端口要有 `[ssh.github.com]:22` 才算匹配）。

⇒ `BatchMode=yes` 下无法交互接受，直接 `Host key verification failed.`（exit 255）。按规则只做了一次临时重试（`-o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL`，不落盘）：**22 端口一样能完整握手并认证**——`Authenticated to ssh.github.com ([20.205.243.160]:22) using "publickey"`、`Hi Kogler7!`。所以 22 端口本身是通的，拦路的只有那一环校验。

交互式会话里同样的情形表现成"要输 yes 或指纹对不上"，读起来就像"22 时好时坏"；`443` 有 `[ssh.github.com]:443` 条目，所以从来不问。

## 十趟表

| # | 端口 | 开始时刻 | 耗时 | 退出码 | 结果 |
|---|---|---|---|---|---|
| 1 | 22 | 11:48:02.5628 | 1.25 s | 255 | 需要交互接受主机密钥（`Host key verification failed`，此前 TCP/KEX/host key 都已完成） |
| 2 | 443 | 11:49:03.8601 | 3.49 s | 1 | 成功（`Authenticated` + `Hi Kogler7!`；exit 1 是 GitHub 无 shell 的常规退出码） |
| 3 | 22 | 11:50:07.3738 | 2.37 s | 255 | 同 1 |
| 4 | 443 | 11:51:09.8083 | 4.36 s | 1 | 成功 |
| 5 | 22 | 11:52:14.2054 | 1.47 s | 255 | 同 1 |
| 6 | 443 | 11:53:15.6930 | 3.11 s | 1 | 成功 |
| 7 | 22 | 11:54:18.8327 | 1.26 s | 255 | 同 1 |
| 8 | 443 | 11:55:20.1005 | 3.52 s | 1 | 成功 |
| 9 | 22 | 11:56:23.6409 | 1.45 s | 255 | 同 1 |
| 10 | 443 | 11:57:25.1039 | 3.31 s | 1 | 成功 |

相邻间隔实测 61/63/62/64/61/63/61/63/61 秒。五趟失败的主机密钥校验收到的是同一把 `ssh-ed25519` 键（`SHA256:+DiY3wvvV6TuJJhbpZisF/zLDA0zPMSvHdkr4UvCOqU=`），**不是"对不上的另一把键"**。

## 其余四项

**DNS**：`ssh.github.com` 三轮都是 `20.205.243.160`（TTL 108→77→46，同一份缓存记录在倒数）；`github.com` 同一路径三轮都是 `57.155.223.240`。但换路径答案就变：`Resolve-DnsName -DnsOnly` 给 `20.205.243.166`，问路由器 DNS（`192.168.66.1`，名 `nradio.in`）给 `20.247.166.64`，`.NET`/`Test-NetConnection` 给 `20.205.243.166`。**同一个名字同时存在 3 个不同的 A 记录**；`nslookup` 不带服务器时对两个名字全部 5×2 s 超时（默认服务器 `202.112.144.236` 不通），一个地址也没拿到。`hosts` 只有一行注释掉的 `#140.82.112.3 github.com`。

**配置**：`git config --global --get-regexp '^(url\.|core\.sshCommand)'` 一行——`core.sshcommand C:/Users/魏振杰/.ssh/git-ssh.cmd`（wrapper 内容为 `@echo off` / `set "SHELL="` / `"C:\Windows\System32\OpenSSH\ssh.exe" %*`）；`--system` 无；**没有任何 `url.*.insteadOf`**。`C:\Users\魏振杰` 是指向 `C:\Users\Zhenjie` 的 Junction。

**网络**：`HTTP_PROXY`/`HTTPS_PROXY`/`ALL_PROXY`/`NO_PROXY` 及小写同名全部未设置；WinINET `ProxyEnable=1`、`ProxyServer=127.0.0.1:7890`，但 config 无 `ProxyCommand`，7890 未参与这十趟。tailscale 在位（`100.88.252.72`），`ExitNodeStatus=null`（**无出口节点**），`netcheck` 的 `MappingVariesByDestIP=true`、最近 DERP Tokyo 86.6 ms。MTU：WLAN/以太网 1500、Tailscale 1280、vEthernet(TS-NET)/WSL/VMnet 1500。`tracert -h 5` 两条路径第 1 跳都是 `192.168.66.1`（1–2 ms），第 2–5 跳 ICMP 无回包；`Test-NetConnection` 对 `github.com:22`、`ssh.github.com:443`、`57.155.223.240:22/443`、`20.205.243.166:22` **全部 True**。

**KEX 对照**：**未做**——没有出现"发 KEXINIT 后等 `SSH2_MSG_KEX_ECDH_REPLY` 一直不来"的卡点，十趟都在 1–5 秒内收到回包并拿到主机键，按口径不补对照。

## 与仓库这边的关系

插件（`camel-oversight`）每一拍 `fetch origin`，而 `origin` 原是 `git@github.com:...`；**它拿到的正是上面这条确定的失败**（`BatchMode` ⇒ 主机密钥校验直接失败），于是远端引用不刷新、告警里的位置偏旧——这就是 `D-1207-773` 那晚"插件读到旧 develop、与 HTTPS 差一次晋级"的机制侧解释：**不是网络抖，是每次都失败**。`origin` 已按负责人同意切到 HTTPS，那条失败路径不再在推拉链路上。