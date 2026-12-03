# 卡：ccache 的 20G 只活在闸门里，配置里是 5.0G

- 出处：查「64 分钟全量编里 ccache 命中率」时读到的两处数字（闸门脚本与主机配置），不是这条车道的代码缺陷。
- 位置：`internal/tools/camel-remote.ps1:4104-4111`（闸门导出）与主机 `~/.cache/ccache-camel/ccache.conf`（配置默认）。
- 归属：**决策者**（工具配置）。这条车道只写卡：`camel-remote.ps1` 与主机 `ccache.conf` 都没有动。

## 一句话

闸门里那串导出让 ccache 的上限是 20G，但那只是**一次运行的进程环境**；主机配置里 `max_size` 仍是 5.0G。于是任何不在闸门里发生的 ccache 写入都会按 5.0G 触发清理，把跨工作树的命中整批删掉——而那块缓存现在装着 17.87 GB，是 5.0G 的 357%。

## 读到的（主机，只读）

```
$ ccache -p
(max_size) max_size = 5.0G
(direct_mode) direct_mode = true
(compiler_check) compiler_check = mtime
(hash_dir = false 与 base_dir 来自环境，闸门导出的)

$ ccache -s
Hits:                 3901170 / 4583155 (85.12 %)
Direct:               3772697 / 4587388 (82.24 %)
Preprocessed:          128473 /  814582 (15.77 %)
Misses:                681985
Cache size (GB):        17.87 / 5.00 (357.3 %)
Cleanups:                 238
```

`ccache 4.5.1`；`CCACHE_DIR=$HOME/.cache/ccache-camel`。

## 机制：两套上限，只有一套带清理

`camel-remote.ps1:4104-4111` 在每个闸门运行的远端脚本里导出：

```sh
CAMEL_USE_CCACHE=1
CCACHE_DIR=$HOME/.cache/ccache-camel
CCACHE_BASEDIR=<树>
CCACHE_NOHASHDIR=true
CCACHE_MAXSIZE=20G
```

`CCACHE_MAXSIZE` 只在那个进程树里生效。第 5 行之外还有一条重要事实：`camel-remote.ps1` 里没有任何地方写 `CCACHE_DIRECT`——`direct_mode` 是主机配置给的 `true`，所以 82% 直读命中不是闸门挣来的，是配置里本来就有的。

不在闸门里的 ccache 写入包括：裸 ssh 手工编一次、手工 `camel-cpp`、别的工具或车道直接调编译器、以及任何 `ccache <...>` 手命令。它们看到的是 `max_size = 5.0G`，而缓存已经 17.87 GB ⇒ ccache 超上限就清理，默认清到上限的 80%（4 GiB 左右）。`Cleanups: 238` 就是它已经发生过的次数；每发生一次，下一个闸门运行要重新填回十几 GB，而"填"这件事看起来像"命中率掉了"。

## 建议（同一批改，归工具面）

| 改哪里 | 现值 | 建议 |
|---|---|---|
| 主机 `~/.cache/ccache-camel/ccache.conf` | `max_size = 5.0G`（配置默认） | `max_size = 40G` |
| `internal/tools/camel-remote.ps1:4109` | `CCACHE_MAXSIZE=20G` | `CCACHE_MAXSIZE=40G`（与配置同一口径，闸门不再比配置更宽松） |

40G 的依据只有两条：现在实际占用 17.87 GB（20 个留有 `build/` 的 checkout 名下），翻一倍留余量。要不要先看主机磁盘再定，可以读 `df -h ~/.cache`；这条卡不给数字。

改完之后值得读一次的是 `ccache -s` 的 `Cleanups`：它从 238 停住，说明"闸门外写入会清缓存"这条已经关掉；若还在涨，说明还有第三个地方在写这块缓存。

## 两条已撤回的说法（别用这张卡复活）

1. **"命中的单元每次仍要 4–5 s 预处理"** —— 作废。那是把追加式的 `.camel-build-ccache.log`（2364 行，跨多次运行 append）切错了起点（`--from-line`），读出的 `hits=773` 是别人的旧行。同一个日志里 764 条 `direct_cache_hit` 是直读命中，不做预处理。
2. **"按车道复用 footprint 目录"** —— 撤回。`BUILD_FOOTPRINT` 是 stamp 不是目录（`CMakeLists.txt:12-18`：`string(TIMESTAMP ...)` 兜底，由 camel-cli 传入），`compile_commands.json` 里 0 / 2331 条带 `-DBUILD_FOOTPRINT`，所以它进不了编译命令行，也就没有"按目录复用"这回事。

## 与"缓存太小"无关、但看数时要知道的两条

- 闸门主机的 `build_ask="${CAMEL_TOKENS:-24}"`（`camel-remote.ps1:4464-4468`）与本树拿到的 `buildJobs=3` 不是一回事：池子按 `-TokenClass build` 的额度给，读数里要写清拿到几个 job，否则"817 个单元用了 3852 s"会被误读成机器慢（`817 × 37 s / 8 ≈ 3776 s`，与实测相合）。
- 合并运行 `20261203-231104-1634687` 的 64 分钟是 **RelWithDebInfo 全量实编 817 个单元**（`BUILD_STEPS steps=817 compile_ms=30210713`，最长单元 266 s），不是缓存失灵：那一次 `BUILD_CCACHE hits=773 misses=5` 是**同一次运行里**的数字，命中率没有问题。