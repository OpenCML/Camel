$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)
$prog = Join-Path $dir 'p3_call.cml'

function Sha256Text($t) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    return ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($t))) -replace '-', '').ToLower()
}
function Stats($pipe) {
    $args = @($prog) + $pipe + @('std::stats', 'std::nop')
    $o = & $camel @args 2>&1
    $line = ($o | Select-String 'GRAPH_STATS' | Select-Object -First 1).Line
    return ($line -replace '^.*GRAPH_STATS ', '')
}
function Canonical($pipe) {
    $args = @($prog) + $pipe + @('std::jgir', 'canonical=true', 'std::nop')
    $o = & $camel @args 2>&1
    return (($o -join "`n"))
}

$out = [ordered]@{}
$out.program = 'p3_call.cml'
$out.program_source = ((Get-Content $prog -Raw) -replace "`r`n", "`n")
$out.definition = 'f is called from g (twice) and from h (once); main loops calling g and h'

$beforeStats = Stats @()
$afterStats = Stats @('std::cxx::inline')
$out.stats_before = $beforeStats | ConvertFrom-Json
$out.stats_after_inline = $afterStats | ConvertFrom-Json
$out.delta = [ordered]@{
    nodes = $out.stats_after_inline.nodes - $out.stats_before.nodes
    edges = $out.stats_after_inline.edges - $out.stats_before.edges
    opers = $out.stats_after_inline.opers - $out.stats_before.opers
    direct_calls = $out.stats_after_inline.direct_calls - $out.stats_before.direct_calls
}

$jgBefore = Canonical @()
$jgAfter = Canonical @('std::cxx::inline')
$out.canonical_sha256_before = Sha256Text $jgBefore
$out.canonical_sha256_after_inline = Sha256Text $jgAfter
$out.canonical_identical = ($out.canonical_sha256_before -eq $out.canonical_sha256_after_inline)
[IO.File]::WriteAllText((Join-Path $dir 'n3_before.jgir.json'), $jgBefore, $enc)
[IO.File]::WriteAllText((Join-Path $dir 'n3_after_inline.jgir.json'), $jgAfter, $enc)

$girBefore = (& $camel $prog 'std::gir' 'std::nop' 2>&1) -join "`n"
$girAfter = (& $camel $prog 'std::cxx::inline' 'std::gir' 'std::nop' 2>&1) -join "`n"
[IO.File]::WriteAllText((Join-Path $dir 'n3_before.dot'), $girBefore, $enc)
[IO.File]::WriteAllText((Join-Path $dir 'n3_after_inline.dot'), $girAfter, $enc)

$iso = & node (Join-Path $dir 'isomorphic.mjs') (Join-Path $dir 'n3_before.dot') (Join-Path $dir 'n3_after_inline.dot') 2>&1
$out.isomorphic_before_vs_after = (($iso -join "`n") | ConvertFrom-Json).result
$out.isomorphism_meaning = 'false = the inlined graph is not the same shape as the graph before inlining (inlining is meant to change it); the question "are the two call sites the same shape" is answered by the balanced counts in canonical_sha256_before/after plus delta'

$out.binary_sha256 = (Get-FileHash $camel -Algorithm SHA256).Hash.ToLower()
$bi = Get-Content (Join-Path $home_ 'build-info.json') -Raw | ConvertFrom-Json
$out.install = @{ tag = $bi.tag; revision = $bi.revision; built_at = $bi.builtAt }
$out.load = (Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average
$out.taken = (Get-Date).ToString('s')
$out.discipline = 'prelim-not-quiet'

$json = $out | ConvertTo-Json -Depth 6
[IO.File]::WriteAllText((Join-Path $dir 'n3_isomorphism.json'), $json, $enc)
Write-Host $json