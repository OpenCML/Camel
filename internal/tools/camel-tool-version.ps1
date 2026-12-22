# Which version of itself `camel-remote.ps1` is running.
#
# A tool run by a relative path from an old checkout runs that checkout's code, silently: fixes made
# since never take effect. So the tool compares the commit its own script file comes from -- the HEAD
# of the checkout that contains the script, found from the script's path and not from the working
# directory -- with `origin/integration` as that checkout last fetched it.
#
# The rule (the same text is in `scripts/lib/tool-self-version.mjs`):
#
#   - The checkout is behind when `origin/integration` is not an ancestor of its HEAD.
#   - A behind checkout is refused when it lacks a change `origin/integration` made to the tools: a
#     file under `scripts`, `internal/tools` or `test/tools` that `origin/integration` changed since
#     the two parted, and whose content still differs. A tool file only the checkout's own commits
#     changed is not counted: that is the work being built, not an old tool. The refusal names the
#     tool's HEAD, the `origin/integration` commit, the number of files it lacks and the fix.
#   - Every run prints one line naming the tool's own HEAD.
#   - The override flag lets a deliberate run proceed; it prints a warning.
#   - A checkout with no `origin/integration`, or that is not a git checkout, gets a warning and runs.

$script:ToolPaths = @('scripts', 'internal/tools', 'test/tools')

function Get-StaleToolMessage {
    param([string]$Head, [string]$Origin, [int]$Count, [string]$Flag)
    $plural = if ($Count -eq 1) { '' } else { 's' }
    return ("this tool is stale: its checkout is at {0} and origin/integration is {1}, {2} tool file{3} differ ({4}); run the tool from a checkout at the integration tip (override on purpose with {5})" -f `
        $Head, $Origin, $Count, $plural, ($script:ToolPaths -join ', '), $Flag)
}

function Invoke-ToolGit {
    param([string]$Dir, [string[]]$GitArgs)
    # Windows PowerShell turns a native command's stderr into an error under Stop; a failed git here is an answer.
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $text = & git -C $Dir @GitArgs 2>$null
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $previous }
    return [pscustomobject]@{ Code = $code; Out = (($text | Out-String).Trim()) }
}

# Returns @{ Ok; Lines; Refusal } like the node module; the caller prints and exits.
function Read-ToolVersion {
    param([Parameter(Mandatory = $true)][string]$ScriptDir, [switch]$Allow)
    $lines = @()
    $flag = '-AllowStaleTool'
    $head = Invoke-ToolGit $ScriptDir @('rev-parse', 'HEAD')
    if ($head.Code -ne 0 -or -not $head.Out) {
        $lines += 'warning: the tool is not run from a git checkout, so its version cannot be compared with origin/integration'
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    $rootRead = Invoke-ToolGit $ScriptDir @('rev-parse', '--show-toplevel')
    $root = if ($rootRead.Out) { $rootRead.Out } else { $ScriptDir }
    $lines += "tool version: $($head.Out)"
    $origin = Invoke-ToolGit $root @('rev-parse', '--verify', '--quiet', 'refs/remotes/origin/integration^{commit}')
    if ($origin.Code -ne 0 -or -not $origin.Out) {
        $lines += 'warning: this checkout has no origin/integration, so the tool version is not compared with it'
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    if ((Invoke-ToolGit $root @('merge-base', '--is-ancestor', $origin.Out, $head.Out)).Code -eq 0) {
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    $diff = Invoke-ToolGit $root (@('diff', '--name-only', $head.Out, $origin.Out, '--') + $script:ToolPaths)
    if ($diff.Code -ne 0) {
        $lines += 'warning: the tool files could not be compared with origin/integration'
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    $since = Invoke-ToolGit $root (@('diff', '--name-only', "$($head.Out)...$($origin.Out)", '--') + $script:ToolPaths)
    if ($since.Code -ne 0) {
        $lines += 'warning: the tool files could not be compared with origin/integration'
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    $differing = @($diff.Out -split '\r?\n')
    $count = @($since.Out -split '\r?\n' | Where-Object { $_ -and ($differing -contains $_) }).Count
    if ($count -eq 0) { return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null } }
    $message = Get-StaleToolMessage $head.Out $origin.Out $count $flag
    if ($Allow) {
        $lines += "WARNING: $message; $flag was given, so this stale version runs"
        return [pscustomobject]@{ Ok = $true; Lines = $lines; Refusal = $null }
    }
    return [pscustomobject]@{ Ok = $false; Lines = $lines; Refusal = $message }
}

# Prints the version line and returns $false for a stale tool that was not allowed (the caller exits 2).
function Test-ToolVersion {
    param([Parameter(Mandatory = $true)][string]$ScriptDir, [switch]$Allow)
    $result = Read-ToolVersion -ScriptDir $ScriptDir -Allow:$Allow
    foreach ($line in $result.Lines) { Write-Host "[camel-remote] $line" }
    if (-not $result.Ok) {
        Write-Host "[camel-remote] $($result.Refusal)" -ForegroundColor Red
        return $false
    }
    return $true
}
