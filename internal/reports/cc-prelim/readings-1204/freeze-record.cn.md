# 定版记录（2026-12-04）

**这一页只记定版本身**：定版尖、`develop` 快进后的 sha、定版时间、整树红表与已知红的证据、读数轮用的安装版本。

**读数不在这里。** 唯一读数索引是 `internal/reports/cc-prelim/READINGS-LIST.md`（`READINGS-SPEC` + `readings-map.json` + 各目录 `*.meta.json` 生成，决策者维护）。本页**不转抄数、不写行号**；口径（哪两套不混算、谁与谁不可比、哪个已 `superseded`）写在各读数自己的页与 meta 里，清单会把它们带出来。

## 1 定版尖

| 项 | 值 |
|---|---|
| 定版尖 | `{{TIP_SHA}}`（16:40 填，取那一刻的 `origin/integration`，不猜） |
| `develop` 快进后的 sha | `{{DEVELOP_SHA}}`（16:50 晋级后填） |
| 定版时间 | `{{FREEZE_TIME}}`（17:00 填，`Asia/Shanghai`） |

## 2 整树红表

`{{RED_TABLE}}`（16:45 由协调者填：合并位在定版尖上跑 `-Tier fast` 的原始输出——`[provenance]` 行、`[SUMMARY]` 行、逐名红行与 `[KNOWN]` 段，照贴、不裁剪、不改写、不挑行）。

与红表同时记三类判定（是分类，不是数）：

- **带证据随定版的代码红**：逐条写测试名 + 判词首句 + 证据在哪（车道交回或事项 `history.md`）。今晚为 `camel_passes.dce.by_cpp`（golden 快照不同）与 `rounds.opt`（`std::opt` 未到不动点）；golden 不动，证据随定版。
- **构建配置 / 环境造成、不是代码红**：逐条写测试名 + 为什么归这一类（Release 编译掉计数器、GPU 环境缺设备、宿主负载偶发）。
- **`[KNOWN]`**：整段照贴（`known failures` 计数、`known_fail_ends_when` 是否齐全），不算红。

## 3 读数轮用的安装

| 用途 | 版本串 | 从哪棵树上建 |
|---|---|---|
| 读数轮 Release（对错与计数） | `Camel v0.2.50 (Build 257a01ced6cd_archive/bare_integration_20261128_7829_gf555af72e1)` | 树 `f555af72e1`，`dirty=false`、`dirtyCount=0`、`config=Release`；装 `~/camel-work/f0800/out/install-Release-f555a`，`bin/camel` sha256 `fce4ff099816fe485a25203b44dfdf15df4d284ffbf3ce478dc377c49dc4677e` |
| 读数轮 profile（相位与分段 span） | `Camel v0.2.50 (Build fcad783bbe20_archive/bare_integration_20261128_7829_gf555af72e1)` | 同上树，`dirty=false`、`config=RelWithDebInfo`；装 `~/camel-work/f0800/out/install-Profile-f555a`，`bin/camel` sha256 `e3986880c75b9751bbd30eca91e131c22e65341330c16d36c069c7f1a6af0458` |

两份的 `_g` 都是 `f555af72e1`：在构建机 `tangshan88` 的检出里，起构建前后各跑一次 `git status --porcelain -uall` 都是 0 行，`build-info.json` 记 `revision=f555af72e116656057da9d51fd55aca1002e489b`；Release 建在 23:30:33Z、profile 建在 23:29:49Z，首次构建 `373` 个 CXX 目标 / `419` 步 / `45` 次 link、`"no work to do"` 计 0。构建期宿主 load 62–82 ⇒ **构建时长不可比**（只解释“别拿编译时间说事”，与对错和计数无关）。

**这一轮为什么不是尖上的树**：`_g` 取起构建那一刻的尖 `f555af72e1`；此后到定版尖之间只有文档笔（读数页、清单、事项记录），`src/` 未动，所以这一轮读的就是这份装。**构建机只判对错、时间只在工作站**；分段与相位读数在工作站上取。

一个容易被误读的地方，写在这里免得再被当缺陷查一遍：这两份装的 `libs/libcamel.so` 与上一轮那份**逐字节相同**（`288a0ef3…`），而这不是“复用了旧构件”——`src/stdlib/**` 的 C++ 编成的是 stdlib 模块对象，不是核心库。本轮两处 `src/` 改动分别落在 `stdlib/transforms.cmo`（`transpose/walk.cpp`）与 `stdlib/autodiff.cmo`（`pullback.cpp`，+128 B）；把两枚 `.cmo` 与新装/旧装互换，诊断两边来回翻（新装+旧 `.cmo` → 旧的 `nn.sgd: gradient shape differs from its parameter.`；旧装+新 `.cmo` → 新的点名诊断），所以行为差异由这两枚模块对象承载，核心库不变是对的。

## 4 与读数清单的关系

- 本页与 `READINGS-LIST.md` **不重叠**：本页答“定的是哪一版、它红在哪、读数用哪个装”；清单答“每个数在哪、能不能引”。
- 两页互指：清单里每一行追到它自己的页/meta；本页不解释读数，只解释定版。
- 本页不出现“平均”“合计”这类跨源合并词，也不做任何二次计算。