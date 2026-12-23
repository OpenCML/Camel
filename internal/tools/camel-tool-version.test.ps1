# The tool's own version: `camel-remote.ps1` names the commit its script comes from and refuses to run
# when that checkout is behind origin/integration in a tool file (camel-tool-version.ps1).
#
#   powershell.exe -NoProfile -File internal/tools/camel-tool-version.test.ps1
#
# Everything here is local: scratch git repositories, no host, no build.

$ErrorActionPreference = 'Stop'
$script:failed = 0
$script:checked = 0
function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) { Write-Host "ok   $Name" } else { $script:failed++; Write-Host "FAIL $Name $Detail" }
}

. (Join-Path $PSScriptRoot 'camel-tool-version.ps1')

function New-Scratch {
    param([string]$Changed)
    $dir = Join-Path ([IO.Path]::GetTempPath()) ("tool-version-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path (Join-Path $dir 'internal/tools') -Force | Out-Null
    $g = @('-C', $dir, '-c', 'user.name=t', '-c', 'user.email=t@t')
    & git @g init -q
    Set-Content -Path (Join-Path $dir 'internal/tools/tool.ps1') -Value 'one'
    & git @g add -A
    & git @g commit -q -m first
    $head = (& git @g rev-parse HEAD).Trim()
    $origin = $null
    if ($Changed) {
        $file = Join-Path $dir $Changed
        New-Item -ItemType Directory -Path (Split-Path $file) -Force | Out-Null
        Set-Content -Path $file -Value 'two'
        & git @g add -A
        & git @g commit -q -m second
        $origin = (& git @g rev-parse HEAD).Trim()
        & git @g update-ref refs/remotes/origin/integration $origin
        & git @g checkout -q --detach $head
    }
    return [pscustomobject]@{ Dir = $dir; Head = $head; Origin = $origin }
}

$made = @()
try {
    $stale = New-Scratch 'internal/tools/other.ps1'; $made += $stale.Dir
    $r = Read-ToolVersion -ScriptDir (Join-Path $stale.Dir 'internal/tools')
    Check 'a tool file differs: refused' (-not $r.Ok)
    Check 'the refusal names both commits, the count and the fix' ($r.Refusal -like "*$($stale.Head)*" -and $r.Refusal -like "*$($stale.Origin)*" -and $r.Refusal -like '*1 tool file differ*' -and $r.Refusal -like '*run the tool from a checkout at the integration tip*')
    Check 'the version line names the tool HEAD' ($r.Lines[0] -eq "tool version: $($stale.Head)")
    $a = Read-ToolVersion -ScriptDir (Join-Path $stale.Dir 'internal/tools') -Allow
    Check 'the override proceeds with a warning' ($a.Ok -and ($a.Lines -join "`n") -like '*WARNING: this tool is stale*-AllowStaleTool was given*')

    $docs = New-Scratch 'docs/page.md'; $made += $docs.Dir
    $d = Read-ToolVersion -ScriptDir (Join-Path $docs.Dir 'internal/tools')
    Check 'only a non-tool file differs: proceeds, no warning' ($d.Ok -and $d.Lines.Count -eq 1)

    # the checkout's own commit adds a tool file: not counted, whether or not origin/integration
    # changed another one
    foreach ($case in @(@('docs/page.md', $true), @('internal/tools/other.ps1', $false))) {
        $own = New-Scratch $case[0]; $made += $own.Dir
        Set-Content -Path (Join-Path $own.Dir 'internal/tools/own.ps1') -Value 'own'
        & git -C $own.Dir add -A
        & git -C $own.Dir -c user.name=t -c user.email=t@t commit -q -m own
        $o = Read-ToolVersion -ScriptDir (Join-Path $own.Dir 'internal/tools')
        Check "own tool file, origin changed $($case[0])" ($o.Ok -eq $case[1] -and ($o.Ok -or $o.Refusal -like '*1 tool file differ*')) "$($o.Refusal)"
    }

    # a stale checkout with no tool change of its own runs integration's copy, on the same arguments
    $old = New-Scratch 'internal/tools/other.ps1'; $made += $old.Dir
    $tools = Join-Path $old.Dir 'internal/tools'
    $g = @('-C', $old.Dir, '-c', 'user.name=t', '-c', 'user.email=t@t')
    & git @g checkout -q --detach $old.Origin
    Set-Content -Path (Join-Path $tools 'tool.ps1') -Value 'param([string]$Path, [string[]]$Plan, [switch]$NoBuild) "new $Path $($Plan -join "+") $NoBuild"; exit 7'
    foreach ($dir in @('scripts', 'test/tools')) { New-Item -ItemType Directory -Path (Join-Path $old.Dir $dir) -Force | Out-Null; Set-Content -Path (Join-Path $old.Dir "$dir/one.mjs") -Value '1' }
    Set-Content -Path (Join-Path $old.Dir 'package.json') -Value '{}'
    & git @g add -A
    & git @g commit -q -m third
    & git @g update-ref refs/remotes/origin/integration HEAD
    & git @g checkout -q --detach $old.Head
    Set-Content -Path (Join-Path $tools 'camel-gate.local.json') -Value 'here'
    $copies = Join-Path ([IO.Path]::GetTempPath()) ("tool-copies-" + [Guid]::NewGuid().ToString('N').Substring(0, 8)); $made += $copies
    $copy = Get-CurrentToolCopy -ScriptDir $tools -CopyRoot $copies
    Check 'a stale checkout is given a copy of integration''s tools' ($copy -and (Test-Path (Join-Path $copy 'other.ps1'))) "$copy"
    $bound = @{ Path = 'a b'; Plan = @('x', 'y'); NoBuild = $true }
    $said = & (Join-Path $copy 'tool.ps1') @bound
    Check 'the copy runs on the same arguments and gives its own exit code' ($said -eq 'new a b x+y True' -and $LASTEXITCODE -eq 7) "$said / $LASTEXITCODE"
    Check 'the copy has this machine''s settings' ((Get-Content (Join-Path $copy 'camel-gate.local.json')) -eq 'here')
    Check 'the copy itself is not stale' ((Read-ToolVersion -ScriptDir $copy).Ok)
    Check 'a second run uses the same copy' ((Get-CurrentToolCopy -ScriptDir $tools -CopyRoot $copies) -eq $copy -and @(Get-ChildItem $copies).Count -eq 1)
    Check 'the override runs this version' ($null -eq (Get-CurrentToolCopy -ScriptDir $tools -CopyRoot $copies -Allow))
    Set-Content -Path (Join-Path $tools 'tool.ps1') -Value 'mine'
    Check 'a checkout with a tool change of its own is not handed over' ($null -eq (Get-CurrentToolCopy -ScriptDir $tools -CopyRoot $copies))
    Check 'a current checkout is not handed over' ($null -eq (Get-CurrentToolCopy -ScriptDir (Join-Path $docs.Dir 'internal/tools') -CopyRoot $copies))

    $none = New-Scratch ''; $made += $none.Dir
    $n = Read-ToolVersion -ScriptDir (Join-Path $none.Dir 'internal/tools')
    Check 'no origin/integration: proceeds with a warning' ($n.Ok -and ($n.Lines -join "`n") -like '*warning: this checkout has no origin/integration*')

    $plain = Join-Path ([IO.Path]::GetTempPath()) ("tool-version-nogit-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $plain | Out-Null; $made += $plain
    $p = Read-ToolVersion -ScriptDir $plain
    Check 'not a git checkout: proceeds with a warning' ($p.Ok -and ($p.Lines -join "`n") -like '*not run from a git checkout*')

    # the rule text is the same as the node module's
    $node = Get-Content (Join-Path $PSScriptRoot '../../scripts/lib/tool-self-version.mjs') -Raw
    $m = [regex]::Match($node, 'run the tool from a checkout at the integration tip \(override on purpose with')
    Check 'the refusal text matches the node tools' ($m.Success)

    # source order in camel-remote.ps1: the guard is the first statement after the error preference
    $src = Get-Content (Join-Path $PSScriptRoot 'camel-remote.ps1') -Raw
    $pref = $src.IndexOf("`$ErrorActionPreference = 'Stop'")
    $guard = $src.IndexOf('if (-not (Test-ToolVersion -ScriptDir $PSScriptRoot -Allow:$AllowStaleTool)) { exit 2 }')
    $firstExit = $src.IndexOf('exit 2', $pref)
    $firstDot = $src.IndexOf("`n. (Join-Path `$PSScriptRoot 'camel-gate-config.ps1')")
    Check 'the guard runs before any other statement of the script' ($pref -ge 0 -and $guard -gt $pref -and $guard -lt $firstExit -and $guard -lt $firstDot)
    Check 'the override is a declared switch' ($src -match '\[switch\]\$AllowStaleTool')
} finally {
    foreach ($d in $made) { Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue }
}
Write-Host ("camel-tool-version: {0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
