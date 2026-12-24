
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
