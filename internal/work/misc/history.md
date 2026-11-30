# 杂项

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。不值得单独立项的小事各追加一条，办完写一句结果。

## 2026-11-30T14:18+08:00 协调者：枝与远端的清理

13 条 `ahead 0` 的枝逐个「打 `archive/lane/<名>-2026-11-30` 标签 → 核树（status 0、树 HEAD=枝尖、无未跟踪）→ `worktree remove`（未用 force）→ `branch -D` → 复核」，释放 10 棵树、跳过 0 条；判断「无活会话」用 `panel.running` + 宿主 `/proc/<pid>/cwd` 三证。远端非 `dm/`、非 `*-dev` 只剩 `main`/`develop`/`integration`（删 27 条，晋级不再往远端推 `record/*`）。

## 2026-11-30T14:36+08:00 协调者：`traces-prose` 换手（上下文耗尽交回）

`lane/traces-prose`（9 笔、落后 122）原经手人 `lane-editview-commit` 因上下文耗尽交回，枝上无未提交改动（`status` 0）；改派 `lane-parked-rebase`（换底机器）换底 + 收尾：`!` 按机械判据（差异只在 `@@` 头/行号 ⇒ 同义重放），枝上跑 `check-process-traces --range` 与 `check-doc-links --citations`（检查器不动），注释行数变化导致 `line/column` 上移就单独一笔、不许改断言数值。
同时让 `lane-editview-commit` 把 `inline-use-gate` 树切到 detached，释放它占着的 `lane/docs-examples-self-contained`（那条枝已由 `cap-probe` 做换底），并交一件单一判据的小活（`node scripts/work.mjs` 核 43 个事项解析 + 我改的 9 项 `stage`/`hands` 有无矛盾）后退场。

## 2026-11-30T14:42+08:00 协调者：`iv-draft-identity` 判「留着」

`lane/iv-draft-identity@fa5ee61c20`（14 笔）与 `lane/exit-path-crash` 比：**前者有 14 笔不在后者里**（`rev-list --count lane/exit-path-crash..lane/iv-draft-identity` = 14，反向 337）⇒ **不是被取代的枝，内容仍独有**，暂不存档删。判法：等 `lane/exit-path-crash` 落地后，再问一轮「它的 14 笔是不是都已被别的枝覆盖」，是则打 `archive/lane/iv-draft-identity-2026-11-30` 后删；不在它落地前删（删了就没有对照物）。

## 2026-11-30T15:05+08:00 协调者：已合并的文档枝回收

`docsgen/*` 里**已完全合进 integration 的 19 条**，删了 15 条（内容都在尖上，删枝不丢东西）；**4 条删不掉、留着**，因为它们还被工作树检出着：`docsgen/test-time-breakdown`（`Camel-wt/effect-audit`）、`docsgen/w11-quant-timing`（`Camel-wt/jgir-accesses`）、`docsgen/iv-record-refresh`（`Temp/lane-each-collect`）、`docsgen/w4-take-and-run`（`Temp/docsgen-w5`，那条是提速车道在用）。等这些树释放再删；**不去动不是自己的树**（铁律 11/12）。


## 2026-11-30T16:55+08:00 读数：`devices-warning` 交回；(a) 裁决给格 5 读数

`lane/devices-warning@061edbdd3b`（原 `docsgen/devices-warning`，只改名）：警告挂在 probe 答 `BackendUnavailable` 的那一处、每进程一次、只在"这轮想要设备"时报；`tiles.plan` `90 / 84 pass / 0 fail / 6 skip`（`devices.fallback_warns_once`、`devices.cpu_selection_is_silent` PASS），`--changed` `3169 / 3158 / 2`（pg96 那对）无新增红，`docs_links` 27/27。`device_startup.one_device_named_missing` 因构建机 8 卡全被占而 SKIP，等空卡补读数、`skip_unless` 不动。另：格 5 的基线读数走"按名核对"（基线树上 `--changed` 是空差分、按设计取不到），两条 `probe.ssa_path_write.*` 是新加的计划 ⇒ 判为新增红，按决策 (a) 改成断言现状的 PASS 用例并在注释里指缺陷。

- 2026-11-30: `lane/commit-walk` and `lane/struct-keyed-access` are registered here because no
  work item's name appears in theirs and no item's title decides them; **归属待判** -- move each
  into its own item's `branches` once someone can say which item it served.

- 2026-11-30: 两条登记在此的枝已各自立项，不再挂在本事项下：
  `lane/commit-walk`（`one commit walks the graphs it can change`，`src/kernel/runtime/draft_session.cpp`，ahead 1 / 落后 96）
  立项为 `commit-walk`，"一次提交只走它能改到的图，而不是整个闭包"；
  `lane/struct-keyed-access`（`Refuse a by-place read of a struct at the commit`，5 个文件、含一条 opt 计划，ahead 1 / 落后 96）
  立项为 `struct-keyed-access`，"结构体的按位读取在提交处被拒绝"。两条都不在 integration 里，也没有被别的落地取代
  （`git grep struct_keyed_access origin/integration` 空），所以是两件待做的活，不是两条可删的旧枝。

## 2026-11-30T18:40+08:00 卡片两张（`lane-oper-shape-guard` 报，不修）

1. **`npm run fetch-ort` 的 `fetch()` 没有超时/重试**：今天在构建机上挂住 >10 分钟没下来（轮子落在 `/tmp/ort.whl`、SHA 对得上），最后靠另一棵树里那次 fetch 的产物把 `.cache/onnxruntime/1.30.0/linux-x64/` 播好，build 才拿到钉住那份（成员 `sha256 c902c70b…` = 钉子成员）。**属工具面**，已报决策者。
2. **`benchmarks/tools/probe_ort_capabilities.py` 在 `test/plan-selection.json` 里没有规则**：这次因为别的文件同批才被选中 11 个 plan。记一行卡片，等有空车道补一条选型规则（`plan-selection.json` 属测试计划选型，归决策者那边定规则；车道只报现象）。

## 2026-11-30T16:43+08:00 三平台 `frontend.ast_record_changed` 新红查因（`lane-block-hash` 交回，我摘要）

**结论**：不是记录不一致，也不是 `missing`/`mismatch`/`gone` —— 是**CI 的检出里没有基**（无 `origin/develop`、无 `develop`、浅克隆无 `HEAD~1`），`scripts/check-ast-hashes.mjs --changed` 按纪律**拒绝跑**（exit 2，"a run that did not read the tree has no stale count to report"），计划期望 `exit 0` + 一句 `0 stale` ⇒ 三平台同形红。

**证据**：run `46377849828`（workflow `CI`、`release/0.2.49`、push、failure、10m32s、`2026-11-30T07:58:39Z`、sha `9ea375b2bc`）；三平台 `[FAIL] frontend.ast_record_changed` —— linux job `141709534245` @ `08:02:32Z`（161.93 ms）、win `141709534236` @ `08:06:11Z`（1.17 s）、macos `141709534280` @ `08:06:40Z`（269.60 ms），四行 stdout 三平台逐字相同（`no ref origin/develop` → `what this checkout can resolve: FETCH_HEAD 9ea375b2b` → `name the commit your branch was cut from` → `refusing: …`）。

**记录内容一致的对照**：`origin/integration` 语料内 `.cml` 4457 / 记录行 4927 / **缺行 0**；`origin/main` 与 `origin/develop` 4454 / 4924 / **0**（记录行 = 语料 `.cml` + 227 条 probe 行；`internal/` 下 168 个 draft 不在语料）。旁证：构建机宽跑 `-Check ast-hashes` = `ast hashes: 4926 file(s) checked, 0 stale`（尖 `21eb0fb424`）。

**为什么构建机晋级 98 没红**：晋级 97 记录 `tier: fast`、`scope: test/plans（整棵计划树）` ⇒ 这条**在**晋级面上；差别在**检出**——构建机是完整仓库，`resolveBase` 的回落（`develop` 或 `HEAD~1`）能解析、读 0 个 changed 就 exit 0。

**修法（决策者 `D-1130-272` 定为 (甲)，元层归他）**：`--changed` 的基改用 `scripts/lib/changed-base.mjs`（`CAMEL_TEST_BASE` → 与 `origin/integration` 的合并基 → `origin/develop`），三者都解析不了时**退回整份读取并在 stdout 明说**；那条明说的行命中现有 `expect_stdout_matches`，计划期望不必改（最多补 `desc` 一句）。具体三处：`check-ast-hashes.mjs` 的 `resolveBase()`（`:375-421`）末尾 `refuse` → 三行打印 + 整份哨兵；`:442` 让哨兵落成 `null`；`:361-374` 补回落语义注释。代价：无基的机器上从"读 diff"变"读整份"（闸主机实测 1.09 s、load 32；`timeout_ms=30000` 够）。

**教训**：`--changed` 写死默认基 `origin/develop` 这件事，本身就是"改动基"的**第二份定义** —— 与 `dm/promote-absent` 带来的 `changed-base.mjs` 重复，两处定义必然漂移。
