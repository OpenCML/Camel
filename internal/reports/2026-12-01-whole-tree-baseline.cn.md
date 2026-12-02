# 全树基线（2026-12-01，冻结前的可信基线）

**读数**：`-Tier all -Backends all -Jobs 6`，tip `8195ade7b2`，`binary built 2026-12-01T12:03:46`，`dirty=0`。
```
[tier] all: 485 plan file(s), 16304 declared test entries, 16304 started
[SUMMARY] total: 16304, pass: 16107, fail: 24, skip: 136, known failures: 37, killed by a signal: 2
backEndsNotSelected=0 / backendsCovered=12 / [TREE] clean
```
**这是真基线形状**：`backEndsNotSelected=0`（不是 `-Tier all` 漏 `-Backends all` 那种 `14713 / 3437` 假读数），12 个后端全覆盖，树干净。

**与 23 行旧基线逐名比**：`new = 1`、`fixed = 0`、共同 23/23。
- 唯一新红 `mm.gc_poison_sweep/poison:para.handoff:shapes.prl`：`differs from …shapes.nvm: stdout_normalized`，第 10 行 **nvm 786497 vs prl 698085**（`test/cases/para/handoff/shapes.cml:91`）。**单跑三遍都是 786497**（与 nvm/fvm 同），整份计划复跑 `5715 / 3910 / fail 0` ⇒ **并发负载下的一次性错数值，不复现**。按"未复现的一次性读数"记，**不许写进"已修"**。

**两条信号红（单列，都在旧基线里）**
1. `modules.autodiff/grad_captured_var_written.macro.opt` — **SIGABRT (rc=134)，Release 里真的 abort**：`Camel Invariant Violation: Location ../src/stdlib/state/module.cpp(106), function boxOf(ArgsView &, size_t)`。这不是"Debug 断言被编掉后静默继续"，是**第三种**：Release 也炸 ⇒ 单独立项（冻结后）。
2. `mm.capacity/capacity.fold_clone_limit` — **SIGSEGV**，先报 `Out of memory in pass 'std::opt constant_budget=100000000': … an allocation of 15.3 MB does not fit` ⇒ **OOM 路径上报错之后崩**。

**能不能当冻结夜基线**：能，带一句限定——23/23 复现、12 后端、`backEndsNotSelected=0`、树干净；冻结夜出现这 24 条以外的红 = 真新红。**同一台构建机、同一 `-Jobs 6`**，否则 prl 那条的并发面不同、可比性打折。
**读数**：`D:\Temp\task658-summary.json`、`D:\Temp\task658-baseline.log`。
