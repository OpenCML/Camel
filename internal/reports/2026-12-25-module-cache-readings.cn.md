# 模块缓存效果读数：52 个单位 24 冷命中、28 冷不中五类、prelude 被一道门挡住

> 用途：C-1216-736（模块缓存效果）的读数页。计数在构建机 tangshan88 上取；本页的毫秒也是构建机读数（工作站没有 `free-recorded` 的安装，车道不在工作站构建），**只作参考**：关缓存与热命中的中位差在本机波动之内（load 38–42），本页不据此下结论——结论在计数和原因上。
> 来源：C-1216-736 / C-739 交回（`lane/C-1216-739-module-cache`，2026-12-25）。原始 JSON、脚本和留下的安装都在主机 `/tmp/c739h/`（`survey-final/`、`offhot-c736/`、`after-clean-final/`），本机 `D:\Temp\c736\` 是日志。

## 读数所在的一棵树

- 读数树 `72f07f3bca`（当时的 C-739 枝尖，基 `76e27e97c3` = promotion 357 尖）。同一内容换底到 `ed7ada5a16` 后为 `816567cc29`；`-Changed` 重跑（run `20261225_164649_41128_4ulm`，基 `5062b13209`）：395 个计划文件、5699 条，`[NEW] 0 new red(s) against promotion 357`，40 红逐名都在 357 表里。
- 二进制：built `2026-12-25T16:32:09+08:00`，sha256 `6af1f07be1ec`（安装 `/tmp/c739h/after-clean-final`）。测量机 tangshan88，取计时时 load 38.23 / 42.20 / 51.85。
- 标准库单位 53 个，`rulesets.probe_batch` 不参与（分母 52）。
  - **2026-12-31 注**：`para` 已删（`c9733715dc2`），现为 52 = 46 flat + 6 rulesets（int8/jvp/transpose/vmap/probe_missing/probe_batch）；排除 `probe_batch` 后**分母 51**。此后同类读数（如 C-1216-1339 的 ④）按 51 报。

## 口径与命令

- 计数：每个单位一个探针 `u_<unit>.cml` = `import <unit>` + 空 `main`，各自一个 `--cache-dir`；冷跑一次（空目录），热跑一次（同一目录再跑）；`std::nvm`，`--time-phases` 出 JSON。`counts.py` 数该单位自己的 `parse` / `declare` / `gir` 行和 `cache.hit` 行（未命中计 miss）。时间取 `compile` 行 `cpu_ns` 之和。
- 五程序：`p_empty`、`p_opt`、`p_rules`、`p_autodiff`、`p_multi`（`/tmp/c739h/progs`）；off = `--no-cache`，热命中 = 暖目录；各 5 次取中位。
- 命令原文：

```
bash /tmp/c739h/survey.sh /tmp/c739h/after-clean-final/bin/camel /tmp/c739h/after-clean-final final
python3 /tmp/c739h/timing-off-hot.py /tmp/c739h/after-clean-final/bin/camel /tmp/c739h/after-clean-final c736
python3 /tmp/c739h/five.py /tmp/c739h/after-clean-final/bin/camel /tmp/c739h/after-clean-final final
```

## 计数（52 个单位）

| 档 | parsed | typechecked | graph-built | 命中 |
| --- | --- | --- | --- | --- |
| 冷（空 cache 目录） | 52/52 | 52/52 | 28/52 | 24/52 |
| 热（同目录再跑） | 52/52 | 52/52 | 26/52 | 26/52 |

冷跑写回、热跑命中的是 `array`、`tensor` 两个；其余 24 个冷命中热跑仍命中。

## 28 个冷不中：为什么

| 原因 | 数 | 单位 | 依据 |
| --- | --- | --- | --- |
| 门：读路径没有问（声明了 resource-generic 模板） | 3 | optim、re、prelude | 冷热报告里都没有它自己的 `cache.*` 行 |
| 读拒绝：声明了规则（`ruleHeads` 非空） | 7 | opt、rules、rulesets.int8、rulesets.jvp、rulesets.probe_missing、rulesets.transpose、rulesets.vmap | `cache.miss <u> (the unit declares rules, whose indexing this slice does not replay)` |
| 读 miss，写拒绝：图不连续 | 10 | analysis、fs、hot、math、perf、random、statistics、str、test_support、time | 读行 `(no cache file in the cache directory or beside the source)`；写行 `its graphs are not its declared function graphs in one stretch (it owns [...], its declarations name [...])` |
| 读 miss，写拒绝：对象常量 | 6 | graph、io、json、tensor_definitions、tiles、tree | 写行 `graph N: an object constant in the static area is not part of this block format` |
| 读 miss，写通过，热命中 | 2 | array、tensor | 热行 `cache.hit` |

28 = 3 + 7 + 10 + 6 + 2。

- 先前把 optim、re 记成"导入接口未知"是错的：它们和 prelude 一样被那道门挡住（没有自己的 `cache.*` 行），`an imported unit's interface is not known yet` 只是读路径没跑、`declaredReady` 没置位时 prelude 的写回行。删门后这三个单位读路径才跑起来，读/写原因见 C-748 交回。

## prelude：两道因，分两份单

- **门**（C-748）：prelude 顶层声明了 resource-generic 函数模板 `count`（`prelude.cml#count`，`with <pred: (item: int) => bool>`；`template.cpp#isResourceGenericTemplate` 判真、`unitHasResourceTemplate` 对 prelude 为真），于是 `builder_cache.cpp#readUnitFromTheCache` 之前那道 `!unitHasResourceTemplate(unit) && readUnitFromTheCache(unit)` 把读跳过。门在的干净树上只有写回行：`Module 'prelude' is not cached: an imported unit's interface is not known yet.`
- **图**（C-741）：把门临时去掉（随后回滚）后读路径跑起来：`cache.miss prelude (no cache file in the cache directory or beside the source)`；写拒绝：`Module 'prelude' is not cached: its graphs are not its declared function graphs in one stretch (it owns [2, 3, ..., 55], its declarations name [2, 3, 4, 5, 6, 7, 8, 9])`。54 个 owned 图 = 8 个声明函数图 + 46 个泛型实例。块里要分两段（声明图按声明次序 + 实例图各带实例键），是 C-741 的 13 个单位之一。

## 五程序：缓存关 / 热命中的编译 CPU 毫秒（各 5 次，构建机，load 38–42）

| 程序 | off 中位 | off 5 次 | 热命中中位 | 热 5 次 | 热命中单位数 |
| --- | --- | --- | --- | --- | --- |
| p_empty | 33.1 | 32.9 33.1 32.3 62.4 33.9 | 32.6 | 33.3 32.9 32.6 32.3 32.5 | 0 |
| p_opt | 249.9 | 302.2 249.9 239.0 243.7 285.9 | 278.9 | 287.9 282.7 272.9 269.3 278.9 | 6 |
| p_rules | 180.5 | 197.3 163.0 180.5 169.4 186.1 | 179.6 | 182.8 179.6 174.5 172.8 194.4 | 4 |
| p_autodiff | 37.8 | 37.1 58.0 36.0 45.8 37.8 | 39.5 | 38.9 39.5 39.4 41.7 39.5 | 1 |
| p_multi | 112.5 | 112.5 110.9 114.4 113.0 107.6 | 110.9 | 116.5 109.9 111.6 110.9 110.5 | 1 |

- 差都在波动内（`p_opt` 热命中甚至比关缓存慢 29 ms；`p_empty` 的 off 有一次 62.4 ms 的离群），**分不出**；不在构建机上下结论。
- 三档输出一致：`--no-cache`、冷跑、热跑的 stdout、stderr、退出码逐字节相同（`five.py`，五个程序都是）。
- 热命中的是：p_opt 6 个（types、tensor、array、rewrite、std、state），p_rules 4 个（types、std、rewrite、tensor），p_autodiff 1 个（autodiff），p_multi 1 个（types），p_empty 0 个。

## 离"库只编译一次"还差的最大项（按能省的毫秒排前三）

单位能省的毫秒 = 该单位探针的冷编译 CPU − 命中单位冷编译的中位 38.6 ms（探针 + 加载的地板）。**单次、构建机读数，只作排序**；探针是"只导入这一个单位"的程序，程序只付它自己导入的单位。

| 组 | 数 | 合计 ms | 单位（能省 ms） |
| --- | --- | --- | --- |
| 规则（C-740） | 7 | 972 | rulesets.jvp 292、rulesets.transpose 257、opt 213、rules 130、rulesets.vmap 47、rulesets.int8 22、rulesets.probe_missing 12 |
| 图不连续（C-741） | 10 | 958 | hot 265、perf 160、analysis 155、random 98、statistics 90、math 70、time 66、str 22、fs 21、test_support 11 |
| 门（C-748 与 C-741） | 3 | 96 | optim 87、re 8、prelude 1（prelude 的 ~30 ms 藏在每个探针的地板里：空程序编译 33 ms 几乎全是它） |
| 对象常量（C-742） | 6 | 8 | tensor_definitions 8、graph 4、tiles 4、json 0、io −2、tree −6 |

- 单单位前三：**rulesets.jvp 292 ms、hot 265 ms、rulesets.transpose 257 ms**；其后 opt 213、perf 160、analysis 155、rules 130、random 98、optim 87、math 70、time 66。
- 最大的一项是两组并列：规则组（7 单位，≈0.97 s）与图不连续组（10 单位，≈0.96 s），各约 1 秒；它们之下是门那 3 个单位（且 prelude 每个程序都付 ≈30 ms）和对象常量组（≈8 ms）。
- 换到"一个程序实际付多少"：空程序（p_empty）的编译 ≈ 33 ms 几乎全是 prelude 的 parse + 声明 + 顶层；导入规则的程序付规则组（p_opt 的 off 250 ms 里含 rules 与 opt 的拒绝）；对象常量组现行只有 6 个单位、合计 ≈8 ms，排在最后。
