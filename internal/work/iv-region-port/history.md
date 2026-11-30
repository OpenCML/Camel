# iv-region-port

## 2026-11-30T15:38+08:00 立项（`lane-backend-speed` 的理由，我采纳）

`lane/mrf-width-reduction` 第二笔里混进来的「`draft:` 区域参数端口 + `test/plans/debug/regions_ensure_refused.plan.toml`（判据 4，SIGABRT）」**单开一枝**，不并入 `iv-block-commit`：
1. 铁律 31：一条枝一个事项的一份干净交付；`iv-block-commit` 的判据已定死（六条红 + 三计划绿），塞进来会让判据再长一条、换底更贵；
2. 它自带独立判据（`regions_ensure_refused` 的 `--tier debug`），本来就是能单独验收的一格；
3. 它要 Debug 产物（`-Config Debug`），与 Release 快层跑法不同，混一枝两份读数互相污染。

出活的那条枝是 `lane/mrf-width-reduction`（交回后归档），新枝 `lane/iv-region-port` 从 integration 换底开；**那条枝第二笔不拆**（按 31 在交回里列"不属于本事项"）。
时点：`iv-block-commit` 的 golden 与七次分配两笔落定、三计划转绿之后再接。
