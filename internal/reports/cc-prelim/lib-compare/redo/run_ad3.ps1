# Runs ad_three.cml three times on the shared reading install; -Write records the csv.
param(
    [Parameter(Mandatory = $true)][string]$Install,
    [switch]$Write,
    [string]$Tag = ''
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

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $cpu)
}

$rows = New-Object System.Collections.Generic.List[object]
$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('install=' + $Install)
[void]$log.Add('binary=' + $exe + ' sha256=' + $binSha + ' libcamel=' + $dllSha)
[void]$log.Add('load_before=' + (Load-Now))
[void]$log.Add('window_start=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))

for ($k = 1; $k -le 3; $k++) {
    $prefix = if ($Tag) { $Tag + '-' } else { '' }
    $so = Join-Path $raw ($prefix + 'ad3-run' + $k + '.stdout.txt')
    $se = Join-Path $raw ($prefix + 'ad3-run' + $k + '.stderr.txt')
    $ph = Join-Path $raw ($prefix + 'ad3-run' + $k + '.time-phases.txt')
    $p = Start-Process -FilePath $exe -ArgumentList @("--time-phases=$ph", (Join-Path $out 'ad_three.cml'), 'std::fvm') -PassThru -NoNewWindow `
        -RedirectStandardOutput $so -RedirectStandardError $se
    $p.WaitForExit()
    foreach ($line in (Get-Content $so)) {
        if ($line -match '^(P\d)_(FWD|GRD)_NS (\d+) (\d+)$') {
            $rows.Add([pscustomobject]@{ program = $Matches[1]; leg = $(if ($Matches[2] -eq 'FWD') { 'forward' } else { 'gradient' }); run = $k; sample = [int]$Matches[3]; ns = [int]$Matches[4] })
        }
        elseif ($line -match '^P\d ') { [void]$log.Add(('run{0}: {1}' -f $k, $line)) }
    }
    [void]$log.Add(('run{0}: exit={1}' -f $k, $p.ExitCode))
}
[void]$log.Add('window_end=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
[void]$log.Add('load_after=' + (Load-Now))
$suffix = if ($Tag) { '-' + $Tag } else { '' }
if ($Write) { $rows | Export-Csv -Path (Join-Path $out ('lib-compare-autodiff-redo' + $suffix + '.csv')) -Encoding utf8 }
$log | Set-Content -Path (Join-Path $out ('lib-compare-autodiff-redo' + $suffix + '.runlog.txt')) -Encoding utf8

'  === 汇总:'
$rows | Group-Object program, leg | ForEach-Object {
    $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
    $med = $ns[[int][math]::Floor($ns.Count / 2)]
    '   {0,-24} n={1} median_ns={2} min={3} max={4}' -f $_.Name, $ns.Count, $med, $ns[0], $ns[$ns.Count - 1]
}
'  === 值/负载:'
$log | ForEach-Object { '   '+$_ }

