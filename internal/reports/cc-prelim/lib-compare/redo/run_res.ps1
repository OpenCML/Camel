# Residual bytes: the allocator's own live-block count at four trip counts, with a forward-only
# control. -Install is the shared reading install (its bin\camel.exe); -Write records the csv;
# -Tag names the outputs so the profile and Release runs stay apart.
param(
    [Parameter(Mandatory = $true)][string]$Install,
    [switch]$Write,
    [string]$Tag = 'release'
)
$out = 'D:\Temp\cc-eval\lib-compare\redo'
$raw = Join-Path $out 'raw'
New-Item -ItemType Directory -Force $raw | Out-Null
$exe = Join-Path $Install 'bin\camel.exe'
if (-not (Test-Path $exe)) { throw "no camel.exe under $Install" }
$env:CAMEL_HOME = $Install
$env:PATH = (Join-Path $Install 'bin') + ';' + $env:PATH
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$dll = Join-Path $Install 'libs\libcamel.dll'
$dllSha = if (Test-Path $dll) { (Get-FileHash $dll -Algorithm SHA256).Hash.ToLower() } else { 'absent' }
$binItem = Get-Item $exe
$rows = New-Object System.Collections.Generic.List[object]
$peaks = @{}

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $cpu)
}

$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('install=' + $Install)
[void]$log.Add('binary=' + $exe + ' sha256=' + $binSha + ' libcamel=' + $dllSha)
[void]$log.Add('load_before=' + (Load-Now))
[void]$log.Add('window_start=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))

foreach ($leg in 'tape', 'forward-only') {
    foreach ($r in 3, 6, 9, 12) {
        $name = if ($leg -eq 'tape') { "res_p3_r$r" } else { "resfwd_p3_r$r" }
        $prog = Join-Path $out ($name + '.cml')
        $so = Join-Path $raw ($Tag + '-' + $name + '.stdout.txt')
        $se = Join-Path $raw ($Tag + '-' + $name + '.stderr.txt')
        $p = Start-Process -FilePath $exe -PassThru -NoNewWindow -RedirectStandardOutput $so -RedirectStandardError $se `
            -ArgumentList @($prog, 'std::profile', 'gc_stats=1', 'block_trace=true', 'report=false', 'std::fvm')
        $p.WaitForExit()
        # The allocator report goes to stderr (mm.cpp:93 passes std::cerr); RES goes to stdout.
        $stdout = @(Get-Content $so -ErrorAction SilentlyContinue) + @(Get-Content $se -ErrorAction SilentlyContinue)
        $blocks = $stdout | Where-Object { $_ -match '^\[camel\] blocks: ' } | Select-Object -First 1
        $resLine = $stdout | Where-Object { $_ -like 'RES *' } | Select-Object -First 1
$resLine = $stdout | Where-Object { $_ -like 'RES *' } | Select-Object -First 1
        if (-not $blocks) { [void]$log.Add("${name}: NO BLOCKS LINE (exit=$($p.ExitCode))"); continue }
        $bytes = [int64]([regex]::Match($blocks, 'bytes=(\d+)').Groups[1].Value)
        $peak = [int64]([regex]::Match($blocks, 'peak=(\d+)').Groups[1].Value)
        $bcnt = [int64]([regex]::Match($blocks, 'live=(\d+)').Groups[1].Value)
        $rounds = [int]([regex]::Match($resLine, 'rounds=(\d+)').Groups[1].Value)
        $peaks[$name] = $peak
        $rows.Add([pscustomobject]@{ leg = $leg; rounds = $rounds; live_blocks = $bcnt; live_bytes = $bytes; peak_bytes = $peak; run = $name })
        [void]$log.Add("${name}: rounds=$rounds live_blocks=$bcnt live_bytes=$bytes peak=$peak exit=$($p.ExitCode)")
    }
}
[void]$log.Add('window_end=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
[void]$log.Add('load_after=' + (Load-Now))
if ($Write) { $rows | Export-Csv (Join-Path $out ('lib-compare-residual-redo-' + $Tag + '.csv')) -Encoding utf8 }
$log | Set-Content (Join-Path $out ('residual-' + $Tag + '.runlog.txt')) -Encoding utf8

'  === 存活块字节（allocator 自己的计数）:'
$rows | ForEach-Object { '   {0,-13} rounds={1,2} live_blocks={2,3} live_bytes={3,7} peak={4,7}' -f $_.leg, $_.rounds, $_.live_blocks, $_.live_bytes, $_.peak_bytes }
$tape = $rows | Where-Object { $_.leg -eq 'tape' } | Sort-Object rounds
if ($tape.Count -ge 2) {
    $first = $tape[0]; $last = $tape[$tape.Count - 1]
    $dRounds = $last.rounds - $first.rounds
    '  === 差分（tape 腿）:'
    '   每轮字节 = ({0} - {1}) / ({2} - {3}) = {4} B/轮' -f $last.live_bytes, $first.live_bytes, $last.rounds, $first.rounds, (($last.live_bytes - $first.live_bytes) / $dRounds)
    '   每轮块数 = ({0} - {1}) / ({2} - {3}) = {4} 块/轮' -f $last.live_blocks, $first.live_blocks, $last.rounds, $first.rounds, (($last.live_blocks - $first.live_blocks) / $dRounds)
    $fwd = $rows | Where-Object { $_.leg -eq 'forward-only' }
    '  === 前向对照的存活块字节: ' + (($fwd | ForEach-Object { "$($_.rounds)→$($_.live_bytes)" }) -join '  ')
}
'  === 二进制: ' + $binSha + ' mtime=' + $binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')




