# `camel-remote.ps1 -RunCamel '<words...>'`: one read-only `camel` invocation on the host.
#
# What is read here, with no host and no build:
#
#   * the request: words split on white space; a word shaped like a path (a `/` or `\`, or ending in
#     `.cml`) must be a relative path inside the repository, and an absolute path, a drive, `~` or a `..`
#     part is refused wherever the word stands; any other word (a subcommand, `--flag`, `key=value`, a
#     pass name) is kept as it was written;
#   * the words reach `camel` as data: they travel in a file, one per line, the host script reads them
#     into an array and starts `camel` with `"${argv[@]}"`, and none of them is written into the script
#     (with Git for Windows' bash the script is run against a stand-in `camel` that prints what it got);
#   * the host script and the stage block carry the invocation, its clock (`timeout`) and the markers
#     the local side reads, and `bash -n` accepts both;
#   * the tool uses the run it already makes: one run script, the stage after the plan stage and before
#     the tree probe, the same admission (`$CAMEL_RUN plan`), no second connection, no verdict of its own;
#   * the refusals it makes before anything travels are run, not only read: `-Clean`/`-Cancel` beside
#     another action answer exit 2 with the sentence that says the switch is an action of its own,
#     `-CancelCheckout` answers with the sentence naming what `-Cancel` acts on, and the refusal stands
#     before the `-Clean` branch -- a check on the text alone stays green while the branch goes.
#
#   powershell -NoProfile -File internal/tools/camel-remote-run.test.ps1

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$helper = Join-Path $PSScriptRoot 'camel-remote-run.ps1'
. (Join-Path $PSScriptRoot 'git-bash.ps1')
if (Test-Path -LiteralPath $helper) { . $helper }

$script:failed = 0
$script:checked = 0
$script:skipped = 0

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { foreach ($line in ($Detail -split "`n")) { Write-Host "        $line" } }
    }
}

function Skip {
    param([string]$Name, [string]$Why)
    $script:skipped++
    Write-Host "  SKIP  $Name -- $Why"
}

function Test-Refused {
    param([string]$Text)
    try { [void](Resolve-CamelRunRequest -Text $Text); return $false } catch { return $true }
}

# --- the request ----------------------------------------------------------------------------
$req = Resolve-CamelRunRequest -Text 'test/cases/a.cml std::jgir canonical=true'
Check 'a path inside the repository and its words are accepted' `
    (($req.Paths -join '|') -eq 'test/cases/a.cml' -and ($req.Argv -join '|') -eq 'test/cases/a.cml|std::jgir|canonical=true') `
    ($req | Out-String)
Check 'a path alone is a request of one word' ((Resolve-CamelRunRequest -Text 'a.cml').Argv.Count -eq 1)
Check 'a leading ./ and backslashes are written as the repository writes a path' `
    ((Resolve-CamelRunRequest -Text '.\test\a.cml std::gir').Argv[0] -eq 'test/a.cml')
Check 'words are split on any white space, runs of it are one split' `
    (((Resolve-CamelRunRequest -Text "a.cml   std::gir`t canonical=true  ").Argv -join '|') -eq 'a.cml|std::gir|canonical=true')
foreach ($bad in @(
        '/etc/x.cml', '\x.cml', 'C:/x.cml', 'C:\x.cml', '\\srv\share\x.cml', '~/x.cml',
        '../x.cml', 'a/../x.cml', 'a/..', 'a//x.cml', './', '', '   ',
        'inspect /etc/passwd', 'inspect ../x.cml', 'inspect C:\x', 'inspect ~/x', 'a.cml out=a/../b', 'a.cml ../y',
        'a.cml out=/tmp/x', 'a.cml out=../x', 'a.cml out=C:\x', 'a.cml out=~/x')) {
    Check "refused: '$bad'" (Test-Refused -Text $bad)
}
$sub = Resolve-CamelRunRequest -Text 'inspect --facts'
Check 'a subcommand form is accepted: words not shaped like paths go through as written, with no path' `
    (($sub.Argv -join '|') -eq 'inspect|--facts' -and $sub.Paths.Count -eq 0)
Check 'a path among other words is checked and written with forward slashes, the other words are kept' `
    (((Resolve-CamelRunRequest -Text 'inspect .\src\a.cml key=v std::jgir').Argv -join '|') -eq 'inspect|src/a.cml|key=v|std::jgir')
$out = Resolve-CamelRunRequest -Text 'a.cml onnx::export out=build/m.onnx'
Check 'a key=value word with a path-shaped value is passed as written and need not exist: only a standalone path must' `
    (($out.Argv -join '|') -eq 'a.cml|onnx::export|out=build/m.onnx' -and ($out.Paths -join '|') -eq 'a.cml')
Check 'no name is special: any first word is passed' `
    (((Resolve-CamelRunRequest -Text 'frobnicate x.txt').Argv -join '|') -eq 'frobnicate|x.txt')

# --- the words are data -----------------------------------------------------------------------
$hostile = @('std::jgir', '$(id)', ';rm', '-rf', "a'b", '"q"', '`x`', '&&', '|cat', '>f', '*', '$HOME', 'x=${R}')
$hostileReq = Resolve-CamelRunRequest -Text ('t/a.cml ' + ($hostile -join ' '))
$argvText = Get-CamelRunArgvText -Request $hostileReq
Check 'the words file has one word per line, in order, ending with a newline' `
    (($argvText -split "`n")[0..($hostile.Count)] -join '|' -eq ('t/a.cml|' + ($hostile -join '|')) -and $argvText.EndsWith("`n") -and -not $argvText.Contains("`r"))
$scratchHost = '/tmp/camel-remote-test-1'
$script1 = Get-CamelRunHostScript -VerifyTag 'latest' -RemoteScratch $scratchHost -TimeoutSeconds 77
Check 'the host script reads the words from the file into an array' `
    ($script1.Contains("done < '$scratchHost/run-argv.txt'") -and $script1.Contains('argv+=("$word")'))
Check 'camel is started with the array, inside the install this run read, with a clock' `
    ($script1.Contains('timeout -k 5 77 "$camel" "${argv[@]}"') -and $script1.Contains('camel="out/latest/bin/camel"'))
Check 'camel gets no standard input and its two streams go to files of the scratch directory' `
    ($script1.Contains("</dev/null >'$scratchHost/run.stdout' 2>'$scratchHost/run.stderr'"))
Check 'the exit code is written last, after the timeout mark' `
    ($script1.IndexOf('run.timeout') -lt $script1.IndexOf("run.exit' `n") -or $script1.LastIndexOf('run.exit') -gt $script1.IndexOf('run.timeout'))
$noWord = $true
foreach ($w in @('$(id)', ';rm', '${R}', "a'b")) {
    if ($script1.Contains($w)) { $noWord = $false }
}
Check 'no word of the request is written into the script text' $noWord
$block1 = Get-CamelRunStageBlock -Request $hostileReq -VerifyTag 'latest' -RemoteScratch $scratchHost -TimeoutSeconds 77
Check 'the stage goes through the admission every plan, checker and probe on the host goes through' `
    ($block1.Contains('"$CAMEL_RUN" plan --lane "${CAMEL_LANE:-}" --branch "${CAMEL_BRANCH:-}" -- bash ''/tmp/camel-remote-test-1/run-camel.sh'''))
Check 'the stage does not give the lock descriptor to the invocation' ($block1.Contains(') 6>&-'))
Check 'the stage never sets the run''s exit code' (-not ($block1 -match '(?m)^\s*code=') -and -not ($block1 -match '\bexit\s+\d'))
Check 'the stage prints the limit it ran under' ($block1.Contains('(limit 77 s)'))
Check 'the stage sends back the exit code, the clock''s mark and the two streams, each with a marker' `
    ($block1.Contains('__CAMEL_REMOTE_RUN_EXIT__') -and $block1.Contains('__CAMEL_REMOTE_RUN_TIMEOUT__ 77') -and
        $block1.Contains('__CAMEL_REMOTE_RUN_${run_stream}_BEGIN__') -and $block1.Contains('__CAMEL_REMOTE_RUN_${run_stream}_END__') -and
        $block1.Contains('__CAMEL_REMOTE_RUN_NOTRUN__'))
Check 'a word that spells a placeholder is not substituted into the stage text' `
    ((Get-CamelRunStageBlock -Request (Resolve-CamelRunRequest -Text 'a.cml SCRATCH LIMIT CAP TAGWORD') -VerifyTag 'latest' -RemoteScratch $scratchHost -TimeoutSeconds 9).Contains('SCRATCH LIMIT CAP TAGWORD (limit 9 s)'))

# --- run under bash -----------------------------------------------------------------------------
$bash = $null
try { $bash = Get-GitBash } catch { $bash = $null }
$work = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-remote-run-test-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $work -Force | Out-Null
try {
    $fixed = @{ tree = (Join-Path $work 'tree'); scratch = (Join-Path $work 'scratch') }
    foreach ($d in $fixed.Values) { New-Item -ItemType Directory -Path $d -Force | Out-Null }
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    function ToBashPath([string]$p) { return ($p -replace '\\', '/') }
    $treeB = ToBashPath $fixed.tree
    $scratchB = ToBashPath $fixed.scratch

    $localScript = Get-CamelRunHostScript -VerifyTag 'latest' -RemoteScratch $scratchB -TimeoutSeconds 2
    $localBlock = Get-CamelRunStageBlock -Request $hostileReq -VerifyTag 'latest' -RemoteScratch $scratchB -TimeoutSeconds 2
    [System.IO.File]::WriteAllText((Join-Path $fixed.scratch 'run-camel.sh'), ($localScript -replace "`r`n", "`n"), $utf8)
    [System.IO.File]::WriteAllText((Join-Path $fixed.scratch 'stage.sh'), ($localBlock -replace "`r`n", "`n"), $utf8)
    [System.IO.File]::WriteAllText((Join-Path $fixed.scratch 'run-argv.txt'), (Get-CamelRunArgvText -Request $hostileReq), $utf8)

    if (-not $bash) {
        Skip 'bash -n accepts the host script and the stage block' 'no Git for Windows bash on this machine'
        Skip 'the words reach a stand-in camel as the words they are' 'no Git for Windows bash on this machine'
    } else {
        foreach ($f in @('run-camel.sh', 'stage.sh')) {
            $err = @(& $bash -n (Join-Path $fixed.scratch $f) 2>&1)
            Check "bash -n accepts $f" ($LASTEXITCODE -eq 0) ($err -join "`n")
        }
        # A stand-in install: `camel` prints each word it got on a line of its own, a word on stderr, and
        # exits 3. A second one sleeps, to meet the clock.
        $binDir = Join-Path $fixed.tree 'out/latest/bin'
        New-Item -ItemType Directory -Path $binDir -Force | Out-Null
        $standIn = "#!/bin/bash`nfor a in `"`$@`"; do printf '<%s>\n' `"`$a`"; done`necho 'to-stderr' >&2`nexit 3`n"
        [System.IO.File]::WriteAllText((Join-Path $binDir 'camel'), $standIn, $utf8)
        $hostScriptPath = "$scratchB/run-camel.sh"
        $env:R = $treeB
        try {
            $runOut = @(& $bash $hostScriptPath 2>&1)
        } finally { Remove-Item Env:\R -ErrorAction SilentlyContinue }
        $gotOut = if (Test-Path (Join-Path $fixed.scratch 'run.stdout')) { [System.IO.File]::ReadAllText((Join-Path $fixed.scratch 'run.stdout')) } else { '' }
        $expectOut = (@('t/a.cml') + $hostile | ForEach-Object { "<$_>" }) -join "`n"
        Check 'the words reach a stand-in camel as the words they are, one argument each' `
            ($gotOut.Replace("`r", '').TrimEnd("`n") -eq $expectOut) ("got:`n$gotOut`nexpected:`n$expectOut`nscript output: $($runOut -join ' / ')")
        Check 'stderr is kept apart from stdout' (([System.IO.File]::ReadAllText((Join-Path $fixed.scratch 'run.stderr'))).Trim() -eq 'to-stderr')
        Check 'the exit code is the invocation''s own' (([System.IO.File]::ReadAllText((Join-Path $fixed.scratch 'run.exit'))).Trim() -eq '3')
        Check 'no clock mark when the invocation ended by itself' (-not (Test-Path (Join-Path $fixed.scratch 'run.timeout')))
        Check 'the tree is as it was: the invocation wrote nothing in it but what the install holds' `
            (@(Get-ChildItem -LiteralPath $fixed.tree -Recurse -File | ForEach-Object { $_.FullName.Substring($fixed.tree.Length + 1) }) -join '|' -eq 'out\latest\bin\camel')

        # The clock.
        $sleeper = "#!/bin/bash`nsleep 30`n"
        [System.IO.File]::WriteAllText((Join-Path $binDir 'camel'), $sleeper, $utf8)
        $env:R = $treeB
        $clock = [System.Diagnostics.Stopwatch]::StartNew()
        try { [void](& $bash $hostScriptPath 2>&1) } finally { Remove-Item Env:\R -ErrorAction SilentlyContinue }
        $clock.Stop()
        $codeFile = (Join-Path $fixed.scratch 'run.exit')
        Check 'an invocation that runs past its limit is ended and says so' `
            ((Test-Path (Join-Path $fixed.scratch 'run.timeout')) -and (([System.IO.File]::ReadAllText($codeFile)).Trim() -eq '124') -and $clock.Elapsed.TotalSeconds -lt 20) `
            ("elapsed $($clock.Elapsed.TotalSeconds) s")

        # The stage, with a stand-in admission: it runs what follows `--`, as `camel-run plan` does.
        [System.IO.File]::WriteAllText((Join-Path $binDir 'camel'), $standIn, $utf8)
        $fakeRun = Join-Path $fixed.scratch 'fake-camel-run'
        [System.IO.File]::WriteAllText($fakeRun, "#!/bin/bash`nwhile [ `"`$1`" != -- ]; do shift; done; shift; exec `"`$@`"`n", $utf8)
        $stageOut = @(& $bash -c "cd '$treeB' && R='$treeB' CAMEL_RUN='$scratchB/fake-camel-run' bash '$scratchB/stage.sh'" 2>&1)
        $stageText = ($stageOut -join "`n")
        $m = Get-CamelRunMarkers
        Check 'the stage prints the exit marker, the streams between their markers, and nothing else of its own' `
            (($stageOut | Where-Object { $_ -match $m.Exit }).Count -eq 1 -and ($stageOut | Where-Object { $_ -match $m.StdoutBegin }).Count -eq 1 -and
                ($stageOut | Where-Object { $_ -match $m.StdoutEnd }).Count -eq 1 -and ($stageOut | Where-Object { $_ -match $m.StderrBegin }).Count -eq 1 -and
                ($stageOut | Where-Object { $_ -match $m.StderrEnd }).Count -eq 1 -and ($stageOut | Where-Object { $_ -match $m.NotRun }).Count -eq 0) $stageText
        $i0 = [array]::FindIndex($stageOut, [Predicate[object]] { param($l) "$l" -match $m.StdoutBegin })
        $i1 = [array]::FindIndex($stageOut, [Predicate[object]] { param($l) "$l" -match $m.StdoutEnd })
        $decoded = if ($i0 -ge 0 -and $i1 -gt $i0) { [System.Text.Encoding]::UTF8.GetString([Convert]::FromBase64String((($stageOut[($i0 + 1)..($i1 - 1)] -join '') -replace '\s', ''))) } else { '' }
        Check 'the stdout the stage sends back is what the invocation wrote' ($decoded.Replace("`r", '').TrimEnd("`n") -eq $expectOut) $decoded
        $exitLine = @($stageOut | Where-Object { $_ -match $m.Exit })[0]
        Check 'the exit marker carries the invocation''s code' ("$exitLine" -match $m.Exit -and $Matches[1] -eq '3') "$exitLine"
        Check 'the header line shows the words with their quotes intact' ($stageText.Contains("a'b")) $stageText

        # An admission that never ran the script.
        [System.IO.File]::WriteAllText($fakeRun, "#!/bin/bash`nexit 2`n", $utf8)
        $noRun = @(& $bash -c "cd '$treeB' && R='$treeB' CAMEL_RUN='$scratchB/fake-camel-run' bash '$scratchB/stage.sh'" 2>&1)
        Check 'an admission that did not start the script is reported as not run, with its code' `
            (@($noRun | Where-Object { "$_" -match $m.NotRun }).Count -eq 1 -and @($noRun | Where-Object { "$_" -match $m.Exit }).Count -eq 0) ($noRun -join "`n")
    }

    # --- the reading is written where the other fetched readings are ---------------------------
    $root = Join-Path $work 'root'
    New-Item -ItemType Directory -Path $root -Force | Out-Null
    $dir = Write-CamelRunReading -Root $root -RunName '20260101_000000_1_abcd' -Stdout ([byte[]](104, 105, 10)) -Stderr ([byte[]]@()) -ExitCode 124
    Check 'the reading is run.stdout, run.stderr and run.exit under test/results/fetched/<run>' `
        (($dir -replace '\\', '/').EndsWith('test/results/fetched/20260101_000000_1_abcd') -and
            ([System.IO.File]::ReadAllBytes((Join-Path $dir 'run.stdout')) -join ',') -eq '104,105,10' -and
            (Get-Item (Join-Path $dir 'run.stderr')).Length -eq 0 -and
            ([System.IO.File]::ReadAllText((Join-Path $dir 'run.exit'))) -eq "124`n")
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

# --- the tool: read as text, no host ------------------------------------------------------------
$toolPath = Join-Path $PSScriptRoot 'camel-remote.ps1'
$toolText = [System.IO.File]::ReadAllText($toolPath)
$tokens = $null
$parseErrors = $null
$toolAst = [System.Management.Automation.Language.Parser]::ParseFile($toolPath, [ref]$tokens, [ref]$parseErrors)
$params = @{}
foreach ($p in $toolAst.ParamBlock.Parameters) { $params[$p.Name.VariablePath.UserPath] = $p }
Check 'the tool has -RunCamel (a string) and -RunCamelTimeoutSeconds (an int with a range)' `
    ($params.ContainsKey('RunCamel') -and $params['RunCamel'].StaticType -eq [string] -and
        $params.ContainsKey('RunCamelTimeoutSeconds') -and $params['RunCamelTimeoutSeconds'].StaticType -eq [int] -and
        ($params['RunCamelTimeoutSeconds'].Attributes | Where-Object { $_.TypeName.Name -eq 'ValidateRange' }))
Check 'the parameter is not named Run: PowerShell variables are case-insensitive and the tool''s run record is $run' (-not $params.ContainsKey('Run'))
Check 'the tool reads the helper and decides the request before anything is pushed' `
    ($toolText.Contains("'camel-remote-run.ps1'") -and $toolText.IndexOf('Resolve-CamelRunRequest -Text') -gt 0 -and
        $toolText.IndexOf('Resolve-CamelRunRequest -Text') -lt $toolText.IndexOf('$scratch = Join-Path $env:TEMP'))
Check 'the usage text at the top of the tool names -RunCamel, its limit and what it takes no part in' `
    ($toolText.Substring(0, $toolText.IndexOf('[CmdletBinding(')).Contains("-RunCamel 'test/cases/foo.cml std::jgir canonical=true'") -and
        $toolText.Substring(0, $toolText.IndexOf('[CmdletBinding(')).Contains('-RunCamelTimeoutSeconds') -and
        $toolText.Substring(0, $toolText.IndexOf('[CmdletBinding(')).Contains('takes no part in the verdict'))
$stageAt = $toolText.IndexOf("`n`$runStage`n")
$planAt = $toolText.IndexOf("`n`$planRunStage`n")
$exitAt = $toolText.IndexOf('echo "RUN_EXIT=')
Check 'the stage stands in the run script after the plan stage and before RUN_EXIT and the tree probe' `
    ($planAt -gt 0 -and $stageAt -gt $planAt -and $exitAt -gt $stageAt -and
        $toolText.IndexOf('tree_probe after-plan', $stageAt) -gt $stageAt)
Check 'the stage is built once, from the run''s own install tag and scratch directory' `
    (([regex]::Matches($toolText, 'Get-CamelRunStageBlock')).Count -eq 1 -and $toolText -match 'Get-CamelRunStageBlock -Request \$runRequest -VerifyTag \$verifyTag -RemoteScratch \$remoteScratch')
Check 'there is one run script and one scp of the scratch directory: the invocation has no connection of its own' `
    (([regex]::Matches($toolText, '(?m)^\s*\$remoteScript\s*=')).Count -eq 1 -and
        -not ((Get-Content -LiteralPath $helper -Raw) -match '\b(ssh|scp)\b\s*(\$|-|"|\x27)|git\s+push|Invoke-Expression|\biex\b'))
Check 'the words file and the script travel in the scratch directory, beside plan.sh and run.sh' `
    ($toolText.Contains("(Join-Path `$scratch 'run-argv.txt')") -and $toolText.Contains("(Join-Path `$scratch 'run-camel.sh')") -and
        $toolText.IndexOf("'run-argv.txt'") -lt $toolText.IndexOf("`$scriptFile = Join-Path `$scratch 'run.sh'"))
# Nine names: the parameter, its word in the switch line (twice), the two refusals of its limit and of
# a bare -Env, the request it resolves, the branch that decides it, the refusal beside -CompileCheck,
# and the refusal to run in the fast lane's checkout. None of them is the sync, the
# build or the -NoBuild guard.
Check 'the sync, the build and the -NoBuild guard are not asked about -RunCamel: no branch of them names it' `
    (@([regex]::Matches($toolText, '\$RunCamel\b')).Count -le 9 -and -not ($toolText -match 'if \(\$NoBuild[^\n]*RunCamel'))
Check 'the reading is not a test record: nothing that writes a run record or a read record names -RunCamel' `
    (-not ($toolText -match '(Write-CamelReadRecord|Add-CamelRegistry|Write-RunRegistry)[^\n]*(RunCamel|runRequest)'))
Check 'the tool refuses -RunCamel beside the other ways to name work, and -Clean/-Cancel beside it' `
    ($toolText.Contains("'ListKnown', 'FetchFileArg', 'FromThisRunArg', 'Backends', 'ApprovedBy'") -and
        $toolText.Contains("'ApprovedBy', 'Backends', 'RunCamel', 'RunCamelTimeoutSeconds'"))
Check 'a named plan reads every back end unless the caller names some; -Changed and -UpdateGolden keep the runner''s choice' `
    ($toolText.Contains('$planBackends = if ($planRunNamed -and -not $Changed -and -not $Backends -and -not $UpdateGolden) { ''all'' } else { $Backends }') -and
        $toolText.Contains('" --backends ''$planBackends''"'))
Check 'a reading that did not arrive is exit 2 and an arrived one leaves the code alone' `
    ($toolText -match '(?s)-RunCamel: no reading came back.{0,200}if \(\$code -eq 0\) \{ \$code = 2 \}' -and
        -not ($toolText -match '\$code\s*=\s*\$runExit'))
Check 'the run script test''s rule holds for the new stage variable: it is assigned in the tool' `
    ($toolText -match '(?m)^\$runStage = if \(\$runRequest\)')

# --- the refusal, run: a check on the text stays green when the branch it describes goes ----------
# The two lists above are a reading of the file. What the file does with them is refused before
# anything is sent -- `-Clean` removes the checkout and exits, so a second action given beside it is
# answered with exit 2 instead of being dropped in silence -- and that is what runs here, against
# this checkout: no build, and nothing that travels. The settings file is the test's own: it names no
# host, and the one reading the tool takes before it decides (`the host's load`) is pointed at a
# program that answers with no load, so the check does not wait for a machine.
$toolRoot = (git -C $PSScriptRoot rev-parse --show-toplevel 2>$null | Select-Object -First 1)
if (-not $toolRoot) { $toolRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }
$cfgDir = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-run-check-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $cfgDir -Force | Out-Null
$noHostConfig = Join-Path $cfgDir 'gate.json'
[System.IO.File]::WriteAllText($noHostConfig, (@{
            sshHost  = 'no-host-in-this-check'
            sshExe   = (Join-Path $env:SystemRoot 'System32\hostname.exe')
            scpExe   = 'scp'
            stateDir = $cfgDir
        } | ConvertTo-Json), (New-Object System.Text.UTF8Encoding($false)))
# The PowerShell this machine has: Windows alone comes with `powershell`, other systems with `pwsh`.
$psExe = if (Get-Command pwsh -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell.exe' }
function Invoke-CamelRemoteWords {
    param([string[]]$Words)
    # What a program writes to its error stream is output to read here, not a failure of this script.
    $ErrorActionPreference = 'Continue'
    $buf = @(& $psExe -NoProfile -File $toolPath -Path $toolRoot -LocalConfig $noHostConfig @Words 2>&1)
    $code = $LASTEXITCODE
    [pscustomobject]@{ Code = $code; Out = (($buf | ForEach-Object { "$_" }) -join "`n") }
}
$cleanBuild = Invoke-CamelRemoteWords @('-Clean', '-Build', 'release')
Check '-Clean beside -Build exits 2: a run that removes the checkout reports that, not success' `
    ($cleanBuild.Code -eq 2) "exit $($cleanBuild.Code)"
Check '-Clean beside -Build says the switch is an action of its own' `
    ($cleanBuild.Out.Contains('so it is an action of its own')) $cleanBuild.Out
Check '-Clean beside -Build names the two steps it needs' `
    ($cleanBuild.Out.Contains('Run -Clean first, then start a second run that asks for -Build.')) $cleanBuild.Out
$cleanPlan = Invoke-CamelRemoteWords @('-Clean', '-Plan', 'test/plans/smoke')
Check '-Clean beside -Plan answers with the same sentence and exit 2' `
    ($cleanPlan.Code -eq 2 -and $cleanPlan.Out.Contains('so it is an action of its own') -and
        $cleanPlan.Out.Contains('asks for -Plan.')) "exit $($cleanPlan.Code): $($cleanPlan.Out)"
$cancelCheck = Invoke-CamelRemoteWords @('-Cancel', '-Check', 'all')
Check '-Cancel beside -Check answers with the same sentence and exit 2' `
    ($cancelCheck.Code -eq 2 -and $cancelCheck.Out.Contains('so it is an action of its own') -and
        $cancelCheck.Out.Contains('asks for -Check.')) "exit $($cancelCheck.Code): $($cancelCheck.Out)"
# `-CancelCheckout` is refused for a reason of its own and must not be read as this one: it names the
# checkout `-Cancel` acts on, so the sentence about an action of its own never answers it.
foreach ($words in @(@('-CancelRun', '12-20260101000000'), @('-Cancel', '-CancelRun', 'a b;c'))) {
    $cancelRun = Invoke-CamelRemoteWords $words
    Check "$($words -join ' ') is refused" `
        ($cancelRun.Code -eq 2 -and $cancelRun.Out.Contains('-CancelRun takes the id of one run and goes with -Cancel')) `
        "exit $($cancelRun.Code) $($cancelRun.Out)"
}
$cancelCheckout = Invoke-CamelRemoteWords @('-CancelCheckout', 'other', '-Build', 'release')
Check '-CancelCheckout beside -Build exits 2' ($cancelCheckout.Code -eq 2) "exit $($cancelCheckout.Code)"
Check '-CancelCheckout is refused for naming what -Cancel acts on, not as a second action' `
    ($cancelCheckout.Out.Contains('-CancelCheckout names the checkout -Cancel acts on') -and
        -not $cancelCheckout.Out.Contains('action of its own')) $cancelCheckout.Out
Check 'the refusal stands before the -Clean branch: no route reaches the clean with a second action' `
    ($toolText.IndexOf('so it is an action of its own') -gt 0 -and
        $toolText.IndexOf('so it is an action of its own') -lt $toolText.IndexOf('exit $cleanExit'))
Remove-Item -LiteralPath $cfgDir -Recurse -Force -ErrorAction SilentlyContinue

# The scratch earlier runs left on this workstation: only a run's own directory, a day old, goes.
$sweepRoot = Join-Path ([IO.Path]::GetTempPath()) ('camel-sweep-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $sweepRoot | Out-Null
try {
    $old = (Get-Date).AddDays(-2)
    foreach ($entry in @(
            @('camel-remote-tree-999999999-20260101000000', $old), @("camel-remote-tree-$PID-20260101000000", $old),
            @('camel-remote-notes', $old), @('camel-remote-tree-999999998-20260101000000', (Get-Date)))) {
        $made = Join-Path $sweepRoot $entry[0]
        New-Item -ItemType Directory -Path $made | Out-Null
        [IO.File]::WriteAllText((Join-Path $made 'run.sh'), 'x')
        [IO.Directory]::SetLastWriteTime($made, $entry[1])
    }
    $gone = Clear-CamelLocalScratch -Root $sweepRoot
    $left = @(Get-ChildItem -LiteralPath $sweepRoot -Directory | ForEach-Object { $_.Name })
    Check 'an old run directory goes; a fresh one, a live run and any other name stay' `
        ($gone -eq 1 -and $left.Count -eq 3 -and $left -notcontains 'camel-remote-tree-999999999-20260101000000') ($left -join ', ')
} finally {
    Remove-Item -Recurse -Force $sweepRoot
}

if ($script:failed -gt 0) {
    Write-Host ("{0} checks, {1} failed, {2} skipped" -f $script:checked, $script:failed, $script:skipped)
    exit 1
}
Write-Host ("{0} checks, 0 failed, {1} skipped" -f $script:checked, $script:skipped)
exit 0
