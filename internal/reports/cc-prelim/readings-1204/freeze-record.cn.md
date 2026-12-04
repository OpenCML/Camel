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

## 5 已知限制与定版后第一件

**这一节记的是“定版时已知、但不在这一版里”的东西**，每条写明证据在哪、定版后第一件做什么。它们**不是红的解释**（红见第 2 节），是范围的边界。

- **A3（把派生图静态化）不在这一版里**。`ResidualsOf<F>` 由作者 2026-11-01 撤回（`docs/design/program-transforms/README.cn.md:132`），所以实做只有两档：(a) 需要作者先定、(b) 以“`split` 时把转置图建好”为最小改动。**当前 `vjp` 库路径每步重做转置**（`src/stdlib/vjp.cml:111-113` 的注释说“a loop that pays for one transposition rather than one per step”，读数与之相反并已记缺陷），`split` 的转置图尚未静态化。**定版后第一件**：按 (b) 做。
- **`std::prl` 的 4 线程浅递归**（`pfib` 一类）：`fork_ceiling = 2 + floor(log2(workers-1))`（`taskflow.cpp:1628`）在 `t=4` 时让 hook 在整棵递归上每次调用都被问一遍——`offered`/`busy` 约 1845 万次、`taken` 仅 7、`taken == inline_runs == 7`、`threads: count=1`，于是这一格**既没有并行、又背上全套 fork 探针开销**；对照 `t=2`（offer 1）与 `t=8`（offer 25、3 线程真分担、`join_wait` 384 ms）。**定版后修**。
- **N3 的资源承诺卡在 `graph::draft` 上**：`graph::draft` 是 Handle 类资源、源语言里没有名字可写，`src/stdlib/opt.cml` 的 `expand_one` / `expand_graph` 因此仍是“Generic 不承诺”（它们经 `inline_call` 改一个从 `edit` 块传进来的 draft 句柄）。**把“本次激活自己的 draft”认作新值、或给该类一个可写名字，是设计问题**，定版后由决策者裁。
- **“新鲜度”判据只对“平铺数组 + 本图构造”生效**：`Builder::valueIsFreshInGraph`（`builder_resources.cpp:717`，两处调用：`builder_variables.cpp:136` 的名字拷贝、`builder_control.cpp:5374` 的循环入口拷贝）在 `var a: int[] = [x, x+1, x+2]` 这种形状上把 `:struct/copy_arr` 从 1 降到 0（`nodes 42→41`、`std::fvm` 仍打印 `36`）；但**`b4` 与 `a4` 一个拷贝都没省**——`b4` 的循环状态初值是 `var flags` 这个 cell 的 **Port**（插桩 `kind=1 fresh=0 users=1 holders=1`），`a4` 的 `swap` 形参 `v` 也是 **Port**（`set_index copied` / `swap … copied 1`，改前改后逐字相同）。Port 之后可能还有别的写者，“只被这次拷贝读”不等于“值是本图新做的”，按设计原则 10.5 保留拷贝。**论文 a4/b4 两行按现有读数，不等这条**；**定版后**连同“调用点实参全是新鲜值时形参可视为新鲜”一起做，且先取形参 port 的 `users`/`withUsers`/`holders` 读数再立判据。枝 `lane/d1204-152-fresh-copies @ 79f4582171` 保留。
- **导出的图把输入形状锁成导出批，单行推理不成立**：`onnx::export` 把模型输入钉成导出时喂的那一批（`f32[60000,784]`），随后 `onnx::run` 喂一行（`f32[1,784]`）被拒——`{ kind: ExportUnsupported, message: onnx: model input 'input' is f32[60000,784], the argument is f32[1,784] }`；训练程序在 `case error e => zw` 把这个拒绝**静默换成整集结果**，痕迹是 `onnx_sum 136240.12` 恰为整集 `68120.0625` 的两倍。⇒ **“单行固定开销”那一项在本装这份导出上取不到**（档位 60 000 仍按算式定、不改）。**这是两层**：导出不允许按调用实参定形状（语言侧），程序用兜底掩盖错误（程序侧）。**定版后修**：先定“导出能否按调用实参定形状或允许批维可变”，再定程序的兜底该不该报错；**今晚不动**（改导出等于改被测面）。页见 `readings-1204/mnist-training` §6.2。
- **匿名导出工具的两处口径不一致**：文本里的 `cml` 改成 `lang_src` 而目录名没跟（`test/cases/trans/cml/` 仍在）、ASCII 折叠只做在注册表一侧（`…`、全角 `；`）。匿名树因此 `--verify-doc` 与 `--text-coverage-check` 各多 1 条红；**构建与可执行文件名正常**（`lang.exe`、`Lang v0.2.50 (Build anonymous)`）。**定版后修**。
- **对端材料的目标副本不在仓里**：19 份 external 副本只在暂存目录，补丁是以两个钉点的原文件为目标的 unified diff。复验必须抽 LF 副本（`git -c core.autocrlf=false -c core.eol=lf archive`）再 `apply --check`——照 `D:\Temp\refs\*` 的 CRLF 工作树直接跑会 16 份全报 `patch does not apply`。**定版后第一件**：把副本收进 `benchmarks/rq1/crosslang/peers/` 并把行尾口径写清。
- **分支闸仍在破线**：未合的 `lane/` 分支多于上限，今晚按单枝合入自然下降；**不为了凑数去合与定版无关的枝**（`lane/rq1-runner-bridge-path` 一类 297 笔自提交、落后数百笔的枝定版后按“四问”判）。