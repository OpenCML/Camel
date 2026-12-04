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

**今晚这一轮读数实际用到的装**（16:40 补齐 `RQ1-M0` 与其他，逐一写清档位与出处；**读数页引哪一枚，以它自己 meta 里的 sha 为准**）：

| 用途 | 档位与 sha | 树 / 路径 / 宿主 |
|---|---|---|
| `RQ3-L6` 探针 20 行 | `Release`，`bin/camel` sha256 前 16 `2d11c35f77e0` | 树 `ffc3aab38a`（`readings/rq3-l6-orig`，相对 `372e87fdb7` 只改 32 行 `from libwg` → `from vjp`）；`~/camel-work/moved-gap/out/latest`；`tangshan88` |
| `RQ3-L2` 重读 | `Release`，`bin/camel` sha256 前 16 `658df854102a2336` | 树 `d2f9dd54fb`；`tangshan88` |
| `RQ3-C1-COST`、梯度对 JAX 差 | `Release`，rev `05e5a36a90`（12/03 17:18 建、干净） | `D:\Temp\m45-tip\out\latest`；**用 12/03 的装是因为 12/04 的构建上 `rnn_varlen` 长循环回归崩溃，见第 5 节** |
| 编辑块 A1+A2（图 5 §6(a) 的读数） | `Release`，`bin/camel` sha256 前 16 `e9ded420324f301b` | 宿主 `-Build release`、只编译；树 `1037be6bc8`（A1+A2 落地那笔，`footprint …_g1037be6bc8`）；读数头写 `build configuration: Release` |
| `RQ1-M0` 整表 | `Release`，`camel.exe` sha256 前 16 `56FDC04323B1051B`、`libcamel` 前 16 `18D303867D96E849` | 工作站本机构建（`npm run build`，`CAMEL_HOME=…\out\latest`，结束行 `Release build completed`），树 `372e87fdb7`、`dirty=false`；`D:\Temp\m0-reread\out\latest`；**未经 `camel-remote.ps1`，故不适用它的 `-Build` 缺省** |
| 编辑块 A4（回调按它点的体量，图 5 §7.2） | `Release`，`bin/camel` sha256 前 16 `bb2a02d9569ff0fa` | 宿主 `-Build release`、只编译；树 `f86ba77245`（A4 落地那笔，`footprint …_gf86ba77245`）；合并树上 `graph_function.plan.toml` `[SUMMARY] total: 18, pass: 18, fail: 0` |
| 驱动补丁 `fix/peer-node-driver` | 不是构建车（只动 `benchmarks/cc/paper-data/` 两个计时脚本） | 落地在尖上（`c48ad48716`，远端同名枝同 sha）；**三格按“发布件原样”重测在它之后**，页与旧 `not measured` 页并列 |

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
- **`rnn_varlen` 长循环在 12/04 的构建上回归崩溃**：`camel.exe benchmarks/rq3/autodiff/rnn_varlen.cml std::fvm --arg mode=1 --arg reps=300` 打出 **244 行 `TIME`** 后 `exit 0xC0000005`（`-1073741819`），stderr 0 字节；`reps=5`/`reps=20` 不崩；与绑核、进程优先级无关。崩的三枚：`50bea0f16d`、`6b26e53c13`、`fb810466c8`；跑满 300 的三枚都在 12/03：`9131c7e707`、`9e62d629ed`、`05e5a36a90` ⇒ **回归窗口 `(05e5a36a90, 50bea0f16d]`**。该程序文件自 `50bea0f16d` 起未改，跨构建比的是同一份。**影响**：`RQ3-C1-COST` 的计时改用 12/03 的 `05e5a36a90` 那枚装（第 3 节已写）。**定版后第一件**：修掉栈上的那条（`Frame` 槽里挂着一个被搬走/释放的值对象）。**栈已取到**（带符号 profile 构建，宿主 `tangshan88`）：`#0 FastVMSchedPass::callBorrowed … gotovm.cpp:614` ← `CONSTRUCT` 的 `sourceObj->clone(mm::autoSpace(), srcType, false)`，**`sourceObj` 指向的对象头 16 字节全 0（vtable 被清）**、`srcType=TypeCode::Struct` 可读；`#1..#9` 是 `call`→`callBorrowed` 嵌套（`time::timed` → `invokeFunction` → `callElement`），`#26 apply` 收尾。**只默认 generational 收集器崩**：`--gc kind=mark-sweep`（300 行、exit 0）、`--gc nursery_mb=1,promotion_age=1`、`--gc-stress kind=both,safepoint=1` 都不崩；`reps=245` 也在第 244 轮崩（不必跑满 300）。
- **`camel-remote.ps1` 的 `-Build` 缺省是 `profile`**（`internal/tools/camel-remote.ps1:398`，`[ValidateSet('release','debug','profile')][string]$Build = 'profile'`）：profile 档在**每次图空间回收**时往 `std::cerr` 多打一行 `[camel] live-version-holders: …`（`src/kernel/runtime/program.cpp:641-643`，`kProfile` 才编），**凡比对完整输出或要求“恰好一条诊断”的用例一律红**（判词 `Error: no diagnostic: [camel] live-version-holders: …`）。今晚一次读数因此作废（197 条 fail 里 155 条带这一行），那一组数不作为任何结论。`src/kernel/include/camel/profile/build_mode.h` 的头注写着“profile 与它所替代的 Release 行为完全一致，只多带能回答问题的代码”，**现在不成立**，是缺陷不是调用纪律。**定版后修**（三选一：由 pass 参数/环境开关决定、走 `std::profile` 或文件通道、或测试的“恰好一条诊断”比对显式忽略该计数行）。今晚的纪律：**读数与交回一律显式 `-Build release`，并在读数里带 `build configuration:` 行与 `sha256`**。
- **图 5 在真训练程序上还做不出来，只有最小版**：A 支（纯节点锚 + head 声明 `uses var console` + 区域里已有写）确实被 `RuntimeDiag::PassEffectOrder` 拒（点名两条写、`no data edge, no sync edge, no order edge and no region's GATE input`），但**同一个块只把锚点换成链上语句就不拒**（`edited = 7; original = 7`），所以图 5 只能写成“这两种锚点之别”，不能写成“插入必被拒”。**搬到真 MNIST 程序上需要四件能力**：`nodes(d)` 覆盖区域内部（现在够不到 `sync { }` 里的节点，块交出 `IndexOutOfRange`/长度 0）、含 `sync { }` 的函数能如实声明 `uses var console`（现在报 `UsesPromiseViolated`）、块尾提交被拒时块的值是错误值、以及把插入点的值交进插入体。**四件里两件已在本版**（A1「提交被拒 ⇒ 块的值是错误值」、A2「`inline` 的 Node 实参取该处的值」已合入 `1037be6bc8`，装 `e9ded420324f301b`；A1 的判词与 `RuntimeDiag::PassEffectOrder` 逐字相同、`before=4 after=4`、后续照跑 `EXIT=0`）；**另两件没进定版**：A4（`sync` 函数声明 `uses var console` 报 `UsesPromiseViolated`，根因在 `builder_resources.cpp:942-956` 的 function-operand 读法 → 同文件 `631-656` 把 `anyOf` 写成全部五类，修法是 resource-generic 的 `ParamUse{index, Unknown}` + 调用点代入）与 A3（`nodes(d)` 只走根 `GraphDraft`，`read.cpp:216-247`；根因与修法都已定位，未修完）。**判据不绿不进定版**是一条硬门槛。页见 `readings-1204/fig5-rejected-commit/`。
- **`inline` 的插入不把写挂到所选区域的出口 `GATE`（块契约缺陷）**：设计页 §7（`docs/design/graph-editing/README.cn.md:125`，2026-11-20 那条）明写「这个“用到”是 `inline` 自己挂上去的，体带写时它把那些写加进所选区域出口 `GATE` 的等待里，**哪怕该区域此前一个写也没有**」。实测（A2 那一支）：`at` 是纯节点、所选区域此前没有写、体里是 `:io/println`，块**提交通过**、运行期**没打印**（静态 `prints=1`，运行期只有 `[call] 9.0` / `[untouched] 9.0`，`result = 9.0` 没出现）⇒ 块没兑现这条契约。**`println` 写 `console` 是外部资源**（设计原则 §3.1：「区域里对外部资源的写都被用到」、裸语句 `println(x)` 照样执行），**不受“按需执行”保护**；唯一“按设计可以不执行”的是 `debug::print` 写的 `observed`。**责任在块/遍**（§3.1 同段：承诺由前端建图时兑现一次，此后“遍改图时改得对不对归遍自己（9.5）”，提交也不重连）；§3.1 那一段的兄弟条款（`:937` 的误读清单）把“以为不执行”列为**已经发生过的误读**。**已派 A 组第二批（A5，与 A3/A4 同批）**：编辑 API 在提交前把它接进所在区域出口 `GATE` 的等待（与编译时建图同一条规则，**不靠插桩者手接**）；接进后它与已有输出之间**不加先后**，**缺先后时提交按顺序检查拒绝**——这正是图 5 要的。判据：**提交成功时插入的 `println` 每次执行**；**缺先后时提交被拒**（点名两条写、`no data edge, no sync edge, no order edge and no region's GATE input`）。图 5 页 `§6(d)`/`§8` 第 7 条记的就是这一条。
- **分支闸仍在破线**：未合的 `lane/` 分支多于上限，今晚按单枝合入自然下降；**不为了凑数去合与定版无关的枝**（`lane/rq1-runner-bridge-path` 一类 297 笔自提交、落后数百笔的枝定版后按“四问”判）。