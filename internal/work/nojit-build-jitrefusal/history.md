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
