$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)
$prog = Join-Path $dir 'n3_many.cml'

function Sha256Text($t) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    return ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($t))) -replace '-', '').ToLower()
}

# 取 per-function 的 DOT 文本：按 cluster 归属，把每个**有 label 的簇**整段取出来（嵌套一并带走）。
function Get-ClusterBlocks($text) {
    $lines = $text -split "`n"
    $blocks = @{}
    $stack = New-Object System.Collections.Stack
    $current = $null; $depth = 0; $start = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $l = $lines[$i]
        if ($l -match 'subgraph\s+cluster_\w+\s*\{') {
            $stack.Push(@{ name = $null; start = $i; depth = $depth })
        }
        elseif ($l -match '^\s*label="([^"]+)";') {
            if ($stack.Count -gt 0) { $top = $stack.Peek(); if (-not $top.name) { $top.name = $matches[1] } }
        }
        elseif ($l -match '^\s*\}') {
            if ($stack.Count -gt 0) {
                $top = $stack.Pop()
                if ($top.name) {
                    $body = ($lines[$top.start..$i]) -join "`n"
                    if (-not $blocks.ContainsKey($top.name)) { $blocks[$top.name] = $body }
                }
            }
        }
        $depth += ([regex]::Matches($l, '\{')).Count - ([regex]::Matches($l, '\}')).Count
    }
    return $blocks
}

function GirText($pipe) {
    $args = @($prog) + $pipe + @('std::gir', 'std::nop')
    return ((& $camel @args 2>&1) -join "`n")
}

$rows = @()
$sides = [ordered]@{
    'cli-cxx'  = @()                       # 命令行用 C++ 侧（std::opt 的同族遍）
    'lang-opt' = @()                       # 程序里那条 Lang 侧的同一个遍
}
$passPairs = @(
    @{ name = 'fold'; cli = 'std::cxx::fold'; lang = 'opt::fold' },
    @{ name = 'cse'; cli = 'std::cxx::cse'; lang = 'opt::cse' },
    @{ name = 'dce'; cli = 'std::cxx::dce'; lang = 'opt::dce' }
)

foreach ($pp in $passPairs) {
    $cliText = GirText @($pp.cli)
    $langText = GirText @($pp.lang)
    $cliBlocks = Get-ClusterBlocks $cliText
    $langBlocks = Get-ClusterBlocks $langText
    $names = @($cliBlocks.Keys | Sort-Object)
    foreach ($n in $names) {
        if ($n -eq 'main' -or $n -eq '__root__') { continue }
        $a = $cliBlocks[$n]
        $b = if ($langBlocks.ContainsKey($n)) { $langBlocks[$n] } else { $null }
        $shaA = Sha256Text $a
        $shaB = if ($b) { Sha256Text $b } else { 'ABSENT' }
        $iso = 'no'
        $diff = ''
        if ($b) {
            $fa = Join-Path $dir ('tmpA_' + [guid]::NewGuid().ToString('N') + '.dot')
            $fb = Join-Path $dir ('tmpB_' + [guid]::NewGuid().ToString('N') + '.dot')
            [IO.File]::WriteAllText($fa, "digraph G {`n$($a.Replace('subgraph cluster_', 'subgraph '))`n}`n", $enc)
            [IO.File]::WriteAllText($fb, "digraph G {`n$($b.Replace('subgraph cluster_', 'subgraph '))`n}`n", $enc)
            $r = & node (Join-Path $dir 'isomorphic.mjs') $fa $fb 2>&1
            Remove-Item $fa, $fb -Force -ErrorAction SilentlyContinue
            try { $j = (($r -join "`n") | ConvertFrom-Json).result } catch { $j = @{ ok = $false; message = 'compare failed' } }
            if ($j.ok -eq $true) { $iso = 'yes' }
            else { $diff = [string]$j.message }
        }
        else { $diff = 'function absent on the Lang side' }
        $rows += [pscustomobject]@{
            program   = 'n3_many.cml'
            pass      = $pp.name
            function  = $n
            sha_cli   = $shaA
            sha_lang  = $shaB
            isomorphic = $iso
            diff      = $diff
        }
    }
    Write-Host ("[n3b] {0} done" -f $pp.name)
}

$csv = Join-Path $dir 'n3-cli-vs-lang-isomorphism.csv'
$lines = @('program,pass,function,sha_cli,sha_lang,isomorphic,diff')
foreach ($r in $rows) { $lines += ('{0},{1},{2},{3},{4},{5},"{6}"' -f $r.program, $r.pass, $r.function, $r.sha_cli, $r.sha_lang, $r.isomorphic, ($r.diff -replace '"', "'")) }
[IO.File]::WriteAllText($csv, (($lines -join "`n") + "`n"), $enc)
''
'== 汇总:'
$rows | Group-Object pass | ForEach-Object {
    $yes = @($_.Group | Where-Object isomorphic -eq 'yes').Count
    '  {0,-6} {1}/{2} 同构' -f $_.Name, $yes, $_.Count
}
'  CSV: ' + $csv