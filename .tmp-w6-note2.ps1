$ErrorActionPreference = 'Stop'
Set-Location 'D:\Projects\Camel-wt\docs'
$enc = New-Object System.Text.UTF8Encoding($false)
$p = Join-Path (Get-Location) 'internal\backlog.md'
$t = [System.IO.File]::ReadAllText($p)
if ($t.Contains('| NOTE-w6-cells |')) {
    Write-Output '已有 NOTE-w6-cells 行，跳过'
    exit 0
}
$anchor = '原句的 100×7×4=2800 是错的'
$lines = $t -split "`r`n"
$idx = -1
for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i].Contains($anchor)) { $idx = $i; break } }
if ($idx -lt 0) { Write-Output '!! 找不到锚行'; exit 1 }
$note = '| NOTE-w6-cells | 21:10 | done | **W6 的格数是 3300，不是 2800**（`lane-stdlib-reds` 只读复算，`task-600`）：`test/tools/progen/runner.py` 的 `BACKENDS` 4 个（`:53`）、`QUICK` **8** 个前缀（`:82`）、矩阵先放 1 个 `default` 格（`:96`）⇒ 每程序 `1 + 8×4 = 33`，100 × 33 = **3300**。CSV 对账：`w6-2-prefix-matrix.csv` 101 行 = 1 表头 + 100 数据行、`cells` 列全为 33、求和 3300；`w6-2-prefix-summary.csv` 给 `cells=3300`，outcome 3182+12+40+66 也正好 3300。原句 100 × 7 前缀 × 4 = 2800 错两步：前缀写成 7（实际 8，每程序少 4 格）+ 漏掉 default（每程序少 1 格）= 每程序少 5 格 ⇒ 少 500。**漏掉的 default 恰是最要紧那格**（`SUMMARY.cn.md:43`：6 个坏程序在 default/none 档就坏，据此判是不是某优化阶段的错）。已改 `internal/plans/2026-11-29-next-12h.cn.md` 的格数与 `D-1128-170` 那条；W6 页本身口径正确、不改。 |'
$out = New-Object System.Collections.Generic.List[string]
for ($i = 0; $i -le $idx; $i++) { $out.Add($lines[$i]) }
$out.Add($note)
for ($i = $idx + 1; $i -lt $lines.Count; $i++) { $out.Add($lines[$i]) }
[System.IO.File]::WriteAllText($p, ($out -join "`r`n"), $enc)
Write-Output ('已插入 NOTE-w6-cells（第 ' + ($idx + 2) + ' 行）')
git add -A
git commit -q -m 'work: the row that corrects the cell count also carries the arithmetic

The number is 3300: eight prefixes and a default cell per program, which the csv agrees with row for
row. The note names the two steps the old 2800 skipped and the cell the arithmetic dropped.

Lane-Reading: docs-only;'
Write-Output ('提交: ' + (git rev-parse --short HEAD))
git fetch -q origin
git checkout -q -B tmpdocs origin/integration
git merge -q --no-ff docs/notes6 -m 'Merge the coordinator notes: the W6 cell count, its arithmetic, and the branch lists

Lane-Reading: docs-only;'
$bad = git diff --name-only origin/integration..HEAD | Where-Object { $_ -notmatch '^(internal/|docs/|docsgen/)' }
if ($bad) { Write-Output '有非文档文件:'; $bad | ForEach-Object { Write-Output ('  ' + $_) } } else { Write-Output '  只有 internal/ docs/ docsgen/' }
$res = git push origin tmpdocs:integration 2>&1
$res | ForEach-Object { Write-Output ('  ' + $_) }
git -C D:\Projects\Camel fetch -q origin
$tip = git -C D:\Projects\Camel rev-parse --short origin/integration
Write-Output ('推后尖: ' + $tip)