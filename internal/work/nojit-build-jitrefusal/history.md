# nojit-build-jitrefusal

## 2026-11-30T16:54+08:00 立项（`lane-witness` 装无 JIT 检查时第一次跑就抓到）

`D-1130-267` ② 要求把"无 JIT 配置的只编译检查"装进**每日全量**闸门。`lane-witness` 写完 `scripts/check-nojit-compile.mjs` 与 `$checkers` 的 `namedOnly` 行后，按判据取两次读数：

- **(a) 探针在 ⇒ 红，成立**：在 `#if !ENABLE_FASTVM_JIT` 里放一条故意的类型错，`-Check nojit-compile` 抓住它（`build: exit 1 after 131.4 s`，`fastvm.cpp:2148:46: error: cannot initialize return object of type 'int' …`）⇒ 检查有效。
- **(b) 删掉探针 ⇒ 仍然红**（`158.7 s`）：
```
fastvm.h:595:64: error: unknown type name 'JitRefusal'
595 |     constexpr bool ensureJitCodeFor(camel::runtime::GCGraph *, JitRefusal * = nullptr) {
[nojit-compile] the no-JIT configuration does not compile
```

**根因**：`struct JitRefusal` 定义在 `src/stdlib/std/fvm/fastvm.h:381`，落在 `#if ENABLE_FASTVM_JIT`（:357）…`#else`（:413）的 **JIT 分支**里；而无 JIT 分支（`#else` :591–598）的 `ensureJitCodeFor(…, JitRefusal * = nullptr)` 仍引用它 ⇒ 关掉 JIT 时该类型不存在。

**为什么一直没被照到**：无 JIT 的构建**不在日常闸门、不加进合并/晋级/钩子**（`D-1130-267` 明令只进每日全量），所以这类"只在 x86-64 JIT 支路之外"的编译错误第二次、第三次漏过。这是同类第三次。

**影响**：`develop` 现状同样编不过（`9ea375b2bc` 在 develop 线上，"the refusal type exists in a build without the JIT" 只改了函数体、没挪类型）；第 1 车合 `develop@7f939acc3f` 会把这笔带进 integration。

**归属**：`fastvm.h` 在 `src/stdlib/std/fvm/`，修法两选一——把类型与其容器声明挪出 `#if`；或让回退重载不写这个类型。已报决策者（`D-1130-267` ② 的落地读数），等"他修"或"派给某条车道"的一句话。

**验收**：`cmake -DENABLE_FASTVM_JIT=OFF` + 整树 `cmake --build` exit 0；修后 `-Check nojit-compile` 出 `[PASS]`；`scripts/check-nojit-compile.mjs` 与 `$checkers` 那一行随 `lane/nojit-compile` 落地。

## 2026-11-30T16:58+08:00 更正：不是缺陷，第 1 车已带修（决策者 `D-1130-276`）

在尖 **`799a573ad7`**（第 1 车把 `develop@7f939acc3f` 带进 integration 之后）上核：`struct JitRefusal` 在 **`fastvm.h:363`**，`#if ENABLE_FASTVM_JIT` 在 **`:370`** ⇒ **类型在两种构建里都存在**；决策者用 `-DENABLE_FASTVM_JIT=0 -fsyntax-only` 单编 `fastvm.cpp`，**0 错误**。

⇒ `lane-witness` 那次 158.7 s 的红（`fastvm.h:595: error: unknown type name 'JitRefusal'`）是在**第 1 车落地前**的树（`HEAD` 为 `4059df14a1`）上跑的；`9ea375b2bc`（"the refusal type exists in a build without the JIT"）**确实做到了它名字承诺的事**。

**我的误判**：我 16:54 用 `git show origin/integration:src/stdlib/std/fvm/fastvm.h` 核的时候，尖还是 `3a5364c1ec`（第 1 车落地前），读到 `:381` 在 `#if :357…` 块内，就下了"尖编不过"的结论。**违反了自己立的"在含该提交的尖上核"**——两条读数差 22 分钟、差一车，就把"类型在块内"当成了现状。教训：占位的事实要靠"尖是否包含那个提交"来确认，不能靠"我刚刚 fetch 过"。

**剩下的验收**：在新尖上重跑 `-Check nojit-compile`（不带探针）拿"绿"那一格；绿了把本事项记完成，检查器两处改动随 `lane/nojit-compile` 落地。

## 2026-11-30T17:22+08:00 结案：不是缺陷，检查在含修复的尖上绿

`lane-witness` 在 **`799a573ad7`**（第 1 车带进 `7f939acc3f` 之后）上重跑，两处取证原文：

```
git show HEAD:src/stdlib/std/fvm/fastvm.h
L363:     struct JitRefusal {
L370: #if ENABLE_FASTVM_JIT          ← 类型在 #if 之外，两种构建里都存在
```

```
[nojit-compile] configuring build-nojit with ENABLE_FASTVM_JIT=OFF
[nojit-compile] configure: exit 0 after 3.3 s
[nojit-compile] build: exit 0 after 606.5 s
[nojit-compile] removed build-nojit
[nojit-compile] the tree compiles with ENABLE_FASTVM_JIT=OFF
[camel-remote] --- nojit-compile: exit 0 ---
[camel-remote] checks: nojit-compile is a named-only check, not part of -Check all; it ran because it was named
```

**两格的树不同，如实记**：红格取自第 1 车**之前**的 `4059df14a1`（探针在 ⇒ 红 131.4 s；删探针 ⇒ 仍红 158.7 s，`fastvm.h:595: unknown type name 'JitRefusal'`）；绿格取自 `799a573ad7`。**没有在新尖上补跑"探针红⇒删⇒绿"**，理由是：灵敏度是**检查脚本的属性**、与树是否含修复无关（旧树上它两次都该红就红），而当时构建机有四条车道同时在跑（load 74–90），再压 10–12 分钟整树无 JIT 编译不值。

**另一条要写进检查脚本的理由**（它自己踩到）：无 JIT 的整树构建一开始用默认 `Debug` 配置，出现 `undefined reference to 'jitDebugTraceWrapper'`（314.3 s）——那是 **Debug 配置的链接**、不是无 JIT 的编译错 ⇒ 脚本固定 `--config Release`，与闸门构建同配置。

**收尾**：检查器的两处改动（`internal/tools/camel-remote.ps1` 的 `$checkers` 行 + `scripts/check-nojit-compile.mjs`）随 `lane/nojit-compile` 落地（闸 39<40，已放行建枝）。

## 2026-11-30T17:30+08:00 建枝交回：`lane/nojit-compile@931807f2c4`

从 `9049179dd7` 起，**一笔**，`git show --stat`：

```
931807f2c4 checker: the no-JIT configuration is compiled by a named-only check
 internal/tools/camel-remote.ps1 |  11 +++-
 scripts/check-nojit-compile.mjs | 116 ++++++++++++++++++++++++++++++++++++++++
 2 files changed, 126 insertions(+), 1 deletion(-)
```

提交正文写全了七条（都经我核准）：① `namedOnly = $true`、不进 `-Check all`（与 `plan-debt`、`e9-full` 同形）；② `test/tools/run-tests.mjs` 与 `scripts/hooks/pre-push` **零引用**（正文点名这两个文件）；③ **固定 `--config Release`**，并把理由写进去——不带它时构建的是默认 `Debug`，在 `Debug/libcamel.so` 上 `undefined reference to 'jitDebugTraceWrapper'`（314.3 s，**Debug 配置的链接问题、不是无 JIT 的编译错**），固定 Release 才与闸门同配置；④ 独立 `build-nojit/`、只到编译、成功即删（不 `collect`、不 install）；⑤ **不读不写 `.camel-opts.json`**——用 `getCmakeOptionFlags()` 取仓库自己的 `-D` 列表在内存里改 `ENABLE_FASTVM_JIT=OFF`；⑥ 本尖读数 configure 3.3 s + 编译 606.5 s、`exit 0`、打印 `named-only check, not part of -Check all`；⑦ **红绿两格取自不同尖**如实写明。

换枝做法（守"不 stash"）：两处先复制到 `D:\Temp\nojit-keep\` → `git checkout -- internal/tools/camel-remote.ps1` → `checkout -B lane/nojit-compile origin/integration` → 复制回来。**未用 `--no-verify`**（钩子只打印两行无害提示）。

**队列位置**：小车之后第一辆（1 笔、`merge-tree` 应干净、装上再跑一遍等于重复编译 10 分钟 ⇒ 只核编过、不核它自己）；装完由车道抽一次"表行能查到、`namedOnly` 认出来、`plan-debt`/`e9-full` 不受影响"的原文。

## 2026-11-30T18:15+08:00 协调者：0.2.49 发布的第二处构建阻断（同类第二次）

`0.2.49` 的发布闸门在 macOS 腿与两个 arm64 wheel 上编不动：`fastvm.h` 把 `JitRefusal` 声明在 `#if ENABLE_FASTVM_JIT` 里，而这个宏是 **x86-64 专属**（`cmake/Options.cmake` 在 Apple Silicon 与 arm64 Linux 上关掉），接口里的 stub 却在无 JIT 分支收一个 `JitRefusal *`。修法：无条件声明，理由写在声明处（`9ea375b2bc fvm: the refusal type exists in a build without the JIT`，已随 tag 与 develop/integration 落地）。

**这是同类问题的第二次**（昨天是 `JitMode::Off`）。根因不是某一次疏忽，而是**量具覆盖面**：集成闸门跑在 x64 构建机上，`ENABLE_FASTVM_JIT` 恒开的那条支路永远绿；**非 x64 分支只有四平台发布闸门会编到**。已作为元层问题报决策者（§18/§17：不自行往定时流程加量具）。

另一处阻断与本题无关，记在同一页 `internal/reports/2026-11-30-release-0-2-49.cn.md`：`benchmarks/rq1/matrix/phases.mjs` 与 `reference.py` 缺版权头，`scripts/headers.mjs --check` 在第一格就红。
