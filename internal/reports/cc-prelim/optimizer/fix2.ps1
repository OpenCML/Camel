$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)

# 论文主张原句：仓库里没有 `CC2027/eval/DESIGN.md`（`git grep -ln CC2027` 只落在
# benchmarks/cc/paper-data/* 与 internal/*），最接近的一条逐字在 reread-plan.cn.md:12。
$claimN3 = 'E3 isomorphism 的函数级份额（plain 行）就是 87.7 / 95.2 / 99.8（reread-plan.cn.md:12，引 e3-summary-29ea0a011.md）'
$claimL4 = '改写本身不在前两列里。改写遍在 `main` 之前就跑完了，程序里的 `time::timed` 框不住它（rewrite-eqsat.cn.md:16）'

# ---- (7)② 规则重装的逐阶段原始行 -------------------------------------------------------------
$raw = Join-Path $dir 'L4-rules-reload-raw.csv'
[IO.File]::WriteAllText($raw, 'claim,program,side,run,phase,detail,depth,wall_ms' + "`n", $enc)
$sides = [ordered]@{
    'cpp'  = @('std::opt')
    'lang' = @('opt::inline', 'opt::fold', 'opt::cse', 'opt::algebra', 'opt::dce')
}
foreach ($progName in @('p1_fib.cml', 'p2_expr.cml', 'p3_call.cml')) {
    $prog = Join-Path $dir $progName
    foreach ($side in $sides.Keys) {
        for ($run = 0; $run -lt 3; $run++) {
            $tmp = Join-Path $dir ('tp_' + [guid]::NewGuid().ToString('N') + '.json')
            $args = @($prog) + $sides[$side] + @('std::nop', "--time-phases=$tmp")
            $null = & $camel @args 2>&1
            if (-not (Test-Path $tmp)) { continue }
            $j = Get-Content $tmp -Raw | ConvertFrom-Json
            Remove-Item $tmp -Force
            foreach ($ph in $j.phases) {
                $line = ('"{0}",{1},{2},{3},{4},"{5}",{6},{7}' -f ($claimL4 -replace '"', "'"), $progName, $side, $run, $ph.name, ($ph.detail -replace '"', "'"), $ph.depth, [math]::Round($ph.wall_ns / 1e6, 4))
                [IO.File]::AppendAllText($raw, ($line -replace "`r`n", "`n") + "`n", $enc)
            }
        }
        Write-Host ("[raw] {0} {1} done" -f $progName, $side)
    }
}

# ---- 反例对照：fold 与 cse 的同一函数应当不同构 ------------------------------------------------
function Sha256Text($t) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    return ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($t))) -replace '-', '').ToLower()
}
$prog = Join-Path $dir 'n3_many.cml'
$fold = ((& $camel $prog 'std::cxx::fold' 'std::gir' 'std::nop' 2>&1) -join "`n")
$cse = ((& $camel $prog 'std::cxx::cse' 'std::gir' 'std::nop' 2>&1) -join "`n")
[IO.File]::WriteAllText((Join-Path $dir 'neg_fold.dot'), $fold, $enc)
[IO.File]::WriteAllText((Join-Path $dir 'neg_cse.dot'), $cse, $enc)
$neg = (& node (Join-Path $dir 'isomorphic.mjs') (Join-Path $dir 'neg_fold.dot') (Join-Path $dir 'neg_cse.dot') 2>&1) -join "`n"
$negObj = ($neg | ConvertFrom-Json).result

$meta = [ordered]@{
    claim = $claimN3
    claim_note = 'CC2027/eval/DESIGN.md is not in this repository; the verbatim sentence above is the closest recorded form of the same claim'
    programs = 'D:\Temp\cc-eval\optimizer\n3_many.cml (14 functions), p3_call.cml'
    measurement = 'per function: GIR DOT cluster text, sha256 of that text, and test/tools/gir-dot.mjs#compareGirDotIsomorphic on the two clusters'
    sides = 'std::cxx::fold|std::cxx::cse|std::cxx::dce (C++ implementations, the ones the CLI runs) vs opt::fold|opt::cse|opt::dce (the same passes written in Camel)'
    negative_control = @{ what = 'std::cxx::fold vs std::cxx::cse, whole program'; result = $negObj }
    in_program_probe = @{
        what = 'a program that calls the pass itself: import { inline } from std::cxx; let h = g->inline'
        status = 'the pass is importable and callable, but every unwrap/print form tried was rejected by the parser; see errors in the report'
        error1 = "error[SyntaxDiag::UnexpectedToken]: Unexpected 'let'; expected an expression. (after `let h = g->inline!!`)"
        error2 = "error[SyntaxDiag::UnexpectedToken]: Unexpected '!!'; expected an expression. (prefix form `!!(g->inline)`)"
    }
    binary_sha256 = (Get-FileHash $camel -Algorithm SHA256).Hash.ToLower()
    install = Get-Content (Join-Path $home_ 'build-info.json') -Raw | ConvertFrom-Json | Select-Object tag, revision, builtAt, config
    host = $env:COMPUTERNAME
    load = (Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average
    taken = (Get-Date).ToString('s')
    discipline = 'prelim-not-quiet; 1+10 where times are reported'
}
[IO.File]::WriteAllText((Join-Path $dir 'meta-n3b.json'), ($meta | ConvertTo-Json -Depth 6), $enc)
Write-Host 'N3B DONE'
$negObj | ConvertTo-Json -Depth 4