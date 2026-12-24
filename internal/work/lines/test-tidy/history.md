
## 2026-12-24T17:50+08:00 C-1216-606 只读复核（lane-stream-s3-fuse；未改文件）
- 625 计划 / 9162 raw / 13461 expanded；引擎尾名 696（nvm 276、fvm 200、jit 148、prl 72），673 无 backends、23 单引擎 backends；318=696−378 基名，是全部多例组合并的上界。
- 安全口径（同计划、同 effective tier、除 name/desc 外全字段相同、args \\\/\std::\\ 归一）：40 计划 / 158 组 / raw −205；37 计划 / 146 组 / −193 可先做；让行 3 份：compile/transforms、linear/var_reference（C-557）、para/core（C-588）。
- 完全重复：全字段+同 tier 11 组/16 项；11 项故意留（确定性/并发/probe）；建议删 4（ssa_lowering、var、mm.blocks、opt.inline），其中 mm.blocks desc 说短别名而源码只注册 std::gc::views_escape → 开出 C-1216-612 不删。
- linear/fvm_nvm_diff：仅 44/102 case 在别处四引擎并集齐全（58 缺）；30/102 有 nvm+fvm agreement、28/102 四引擎+agreement ⇒ 整份保留。
- known_fail raw 21/展开 34（与 31 口径差）；--trace raw 136/展开 192（与 ~140 口径差）。
- 裁定（默认）：先做 37 份合并 + 删 ssa_lowering/var/opt.inline 3 项（var 的 desc 引用改保留名，规则 29 单列）；fvm_nvm_diff 不删；mm.blocks 不删（C-1216-612）；3 份让行待落尖补。

## 2026-12-24T18:05+08:00 C-1216-606 口径（D-1224-123 六）
- stress 2 份（stress/mm/gc、stress/mm/gc_soak）不跑：合并后 `-Backends all` 展开用 `--list-cases` 比对展开前后用例名、参数、期望逐条相同即关账，不等批号。606 现做 38 份（35 跑读数合并 + 2 stress 只合并 + var 删项）；3 让行落尖后补。
## 2026-12-24T18:10+08:00 开 C-1216-613（known_fail 行为改变）
- C-482 删旧 accepts-any 后 `modules.graph :: view_node_count_builds` 变编译期 `GenericArgumentsMismatch`；用例 `test/cases/modules/graph_view_node_count.cml:11` 的 `nodes(d)->count()` 缺 `with <pred>`；按新语义改调用或改期望，规则 29 单列。C-482 交回在 `fb8fbdbc68`。
## 2026-12-24T18:13+08:00 不做 C-1216-613：卡面按 D-1224-126 二改一行：用例补 pred、随 C-482 枝进，由 C-1216-618 承接。

### 2026-12-24T20:20 C-606 交回（s3-fuse，`lane/C-1216-606-backends` @ `f10e7f9792`，基 88b4dc5f31）
- 36 plan files +514/−3549；对 8250 merge-tree clean。
- `-Changed` run `20261224_194253_6728_z17i`（树 128e14d，base 130c；host plan 37.8 s 跑完、摘要 seat-1 拷回）：`[SUMMARY] total: 938, pass: 917, fail: 21`；`[NEW] 0 new red(s) against promotion 345, 0 more owned by a standing card`；21 红全为 345 表内同名行；128e14d→f10e7f 只多 8250 的 4 个 internal 文件（vmap 16 行卡表+记录），test/plans 与源码无差异。
- staging 来源告警原文（启动时 GH 短断）：`the staging's integration was not compared with the repository's: git ls-remote origin failed ...` / `this run still measures the tree it was given; it does not claim the staging is the repository tip.`
- 展开：raw 1481→1289（−192，142 合并组+删 3）；expanded 1767→1764；合 1224-25 后对 848：1482→1290、1768→1765。
- 点名/基线：36 计划基 88b4 run `20261224_185153_…03i7` 1729/1675/48/5；后 81d run `…pklf` 1726/1671/49/5（49=48+瞬态 `linear.faults::modulo_by_zero.prl`，点名复跑 45/45 pass）。
- 规则 29：expect_*/verify_script 改动 0；desc 84 组（83 合并说明 + 1 组 `var.append_in_arm_copies_verdict` 引用更新），清单 `D:\Temp\c1216_606_rule29_desc.md`。
- guards 0/0/0/0（internal 80102/85000）；AST/doc-links run `20261224_201539_45084_8srm` exit 0；traces 7 commits 0 traces。
- 卡待落点后关。

### 2026-12-24T20:46 C-608 范围收窄、C-625 开卡
- **C-608 本次交回**：① 14 个非重叠计划 `--trace` 133 条改验语义（去 `graph=`、nodes/regions/计数、内部图名/布局；逐条旧/新/依据；`tiles.plan.toml` 3 条不动，C-606 重叠）；② 诊断口径定稿（`expect_diagnostic_name/code/line/column`，文件需时 `expect_diagnostic_file`、cause 用 `expect_cause_name`；只留诊断名+行列、删整句）先代表计划验证；③ 图结构/整段文字只交分层清单。exact 1666 / out=== 595 / 图 596 转换不做 → 开 **C-1216-625**（after C-608）。
- s3-fuse 盘点（尖 f966，625 plans/9176 entries）：`--trace` 136 条/15 plans（14 非重叠=133）；`expect_stdout_exact` 1666/232；verify_script `out==='…'` 595；verify_script 2395；已有诊断字段 1482。

### 2026-12-24T21:06 C-608 读数与换底重跑；C-1216-625 已开
- s3-fuse `s1r6`（f966 + 9 文件未提交；14 计划 952/879/72；literal_context 91/4、42 条改动全过；72 红中 22 不在 345 表＝退枝前红）→ 换底 `09e8616000` 重跑 15 计划（showcase_s2 slow 单跑）+ `-Check ast-hashes` → 纯测试改动走快车道；分层清单 `D:\Temp\c1216_608_layers.md`、规则 29 表 `c1216_608_rules29.tsv`（175 行=133+42）。**C-1216-625**（after C-608）已开。

## 2026-12-24T21:19+08:00 关卡 C-1216-618（895a389ec8）：随 C-1216-482 同枝落 177ab30b5a；读数为 [NEW] 0

## 2026-12-24T21:19+08:00 关卡 C-1216-606（412b4f1ca5）：1224-26 批落 177ab30b5a；读数为 [NEW] 0

### 2026-12-24T21:18 1224-26 批落 177ab30b5a
- C-606（412b4f1ca5a7）、C-618（895a389ec88c）、C-611 同批落（078a7c015e46）；C-606/618 已关。C-608：新尖 34192 读数 15 计划 952/901/50/1，50 红全在 346 表（not-in-346=0）、旧 22 红已随退枝转绿；slow r2 跑中，完后最终交回→1224-27。

### 2026-12-24T21:34 C-608 交回收下；C-567 派 s3-fuse；C-624 换底
- C-608 枝 lane/C-1216-608-semantic-assertions @310e136615（基 34192a3a46；9 计划 +159/−322）：fast 952/901/50/1（50 红全在 346、not-in-346=0、旧 22 红转绿）、slow r2 showcase_s2 10/10、AST 6277/0 stale、plan-fields 0、guards 0、traces 1/0；133 trace（93 changed/40 unchanged）+42 literal 表收下 → **快车道**（seat-2 排 C-533 后）。C-567（S5f 闭包入口）派 s3-fuse 就地切枝（s3-4-capture 树）。C-624 换底 a9359fccdf 单笔 on 1cef094868（kernel-tidy 读数中）。

## 2026-12-24T21:36+08:00 关卡 C-1216-608（520f2949ea）：快车道落 520f2949eaef（21:36：merge 枝 310e136615→93195c49f9a9；9 计划文件 +159/−322，0 编译 0 计划读）；fast 952/901/50/1 全在 346、slow r2 10/10、AST 6277/0；卡关 --commit 520f2949eaef

### 2026-12-24T21:50 C-608 关（520f2949eaef，快车道）；C-630 开；C-609 派 s3-fuse（630 后）
- C-608 已落 520f2949eaef（merge 93195c49f9a9；0 编译 0 计划读）。C-630（快层瘦身 + cores 声明按实测，D-149 一/二）s3-fuse 先做；C-609 随后。

## 2026-12-25T00:44+08:00 关卡 C-1216-630（1949e243cd）：快车道落 1949e243cd：快层瘦身；race 11 条缩到 ≤1s 验同一语义且改坏仍红；改前/后 CPU 秒与仍超 1s 名单在 history；-Changed 对 346 无新红；guards/AST/traces 0

## 2026-12-25T05:13+08:00 关卡 C-1216-609（c1c58870fa）：handback e02385db96: no compile (42 files); named 136/136 PASS; -Changed 1354/1032/15/305 = 14 old reds all in 348 table + NEW=1 node_kinds (C-698 base drift, cleared once C-698 landed); compile/rulesets+smoke 125/73/0/52; known_fail 3->2; 126 assertions unchanged; rules 29/30 evidenced
