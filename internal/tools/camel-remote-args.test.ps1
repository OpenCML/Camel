# The lists `camel-remote.ps1` takes, and the two ways a list used to mean something else.
#
# `-AstOnly` selects which lines a `-UpdateAstHashes` recording rewrites. Given as a comma-separated
# array through `pwsh -File`, it arrived as one glob named `a,b`, selected none of the record's files,
# and a narrowing that selects nothing is the bulk re-record the flag exists to avoid -- 4252 files
# rewritten where two were named. Repeated as `-AstOnly a -AstOnly b` it was refused by the engine,
# which is loud, and the documentation taught the array form as the workaround.
#
# The fix is one rule and two guards: every list parameter splits on commas like `-Plan` already did,
# and a `-AstOnly` that names no `.cml` in this tree is refused here, by the flag's own name, instead
# of on the host as "--only selected none".
#
#   pwsh -NoProfile -File internal/tools/camel-remote-args.test.ps1
#
# Everything here is local: no host, no build, no checkout modified.

[CmdletBinding()]
param(
    # Keep the fixture tree for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'camel-remote-args.ps1')
. (Join-Path $PSScriptRoot 'camel-remote-checkers.ps1')

$script:failed = 0
$script:checked = 0

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { Write-Host "        $Detail" }
    }
}

# --- 1. the split ------------------------------------------------------------
# The three forms a caller can type, after `pwsh -File` has already decided how they split. The
# repeated form is the engine's refusal and is not reachable from here; what is reachable is that the
# two working forms give the same list.
$two = Split-CamelArgList -Values @('a,b')
Check 'a comma in one word is two globs' ($two.Count -eq 2 -and $two[0] -eq 'a' -and $two[1] -eq 'b') ($two -join '|')
$array = Split-CamelArgList -Values @('a', 'b')
Check 'the array form gives the same two globs' (($array -join '|') -eq ($two -join '|')) ($array -join '|')
$padded = Split-CamelArgList -Values @(' a , b ')
Check 'each glob is trimmed' (($padded -join '|') -eq 'a|b') ($padded -join '|')
$mixed = Split-CamelArgList -Values @('a', 'b,c')
Check 'a mixed word and list is three globs' (($mixed -join '|') -eq 'a|b|c') ($mixed -join '|')
$none = Split-CamelArgList -Values @('', ' ', ',')
Check 'empty words and bare commas name nothing' ($none.Count -eq 0) ($none -join '|')
# `pwsh -File script.ps1 -Plan 'a','b'` is one word on the command line, quotes included: the values
# arrive as `a','b`, and a split on the comma leaves one quote on each element. Both elements then
# name nothing, and a caller who typed two real targets is told both are missing.
$fileForm = Split-CamelArgList -Values @("a','b")
Check 'the quoted form of a list is the same two words' (($fileForm -join '|') -eq 'a|b') ($fileForm -join '|')
$fileQuoted = Split-CamelArgList -Values @('"a","b"')
Check 'the same for double quotes' (($fileQuoted -join '|') -eq 'a|b') ($fileQuoted -join '|')
$fileMixed = Split-CamelArgList -Values @("a','b,c","'d'")
Check 'the quoted form mixes with the plain forms' (($fileMixed -join '|') -eq 'a|b|c|d') ($fileMixed -join '|')

$onlyArgs = Get-AstOnlyArgs -AstOnly $two
Check 'each glob becomes its own --only' ($onlyArgs -eq " --only 'a' --only 'b'") $onlyArgs
Check 'no globs means no argument text' ((Get-AstOnlyArgs -AstOnly @()) -eq '') (Get-AstOnlyArgs -AstOnly @())
$dropArgs = Get-AstDropArgs -AstDrop @('test/cases/parse/gone.cml')
Check 'a dropped row becomes --drop' ($dropArgs -eq " --drop 'test/cases/parse/gone.cml'") $dropArgs
$entryArgs = Get-EntryArgs -Entry @('fold.constant_budget.*', 'plan/one')
Check 'each entry becomes its own --entry' ($entryArgs -eq " --entry 'fold.constant_budget.*' --entry 'plan/one'") $entryArgs
Check 'no entries means no argument text' ((Get-EntryArgs -Entry @()) -eq '') (Get-EntryArgs -Entry @())
# `-Entry` narrows a run of named plans, checking or recording, and never a `-Changed` reading.
Check 'a checking read of named plans takes -Entry' ((Get-CamelEntryRefusal -Entry @('one') -Plan @('p.plan.toml')) -eq '')
Check 'no -Entry is never refused' ((Get-CamelEntryRefusal -Entry @() -Changed $true) -eq '')
Check '-Changed is not narrowed' ((Get-CamelEntryRefusal -Entry @('one') -Plan @('p.plan.toml') -Changed $true) -match '-Changed reading is not narrowed')
Check '-Entry with no -Plan names nothing' ((Get-CamelEntryRefusal -Entry @('one')) -match 'name those plans with -Plan')

# --- 2. a narrowing that selects nothing -------------------------------------
$scratch = Join-Path ([System.IO.Path]::GetTempPath()) ("camel-args-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path (Join-Path $scratch 'test/cases/parse') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $scratch 'stdlib/nested') -Force | Out-Null
Set-Content -Path (Join-Path $scratch 'test/cases/parse/one.cml') -Value 'func main(): int { return 0 }'
Set-Content -Path (Join-Path $scratch 'test/cases/parse/two.cml') -Value 'func main(): int { return 0 }'
Set-Content -Path (Join-Path $scratch 'stdlib/nested/deep.cml') -Value 'func main(): int { return 0 }'

$problems = @(Get-CamelGlobProblems -Globs @('test/cases/parse/one.cml') -Flag '-AstOnly' -Root $scratch -Named)
Check 'a glob that names a .cml is accepted' ($problems.Count -eq 0) ($problems -join ' / ')

$problems = @(Get-CamelGlobProblems -Globs @('test/cases/parse/*.cml') -Flag '-AstOnly' -Root $scratch -Named)
Check 'a wildcard that selects both cases is accepted' ($problems.Count -eq 0) ($problems -join ' / ')

# `check.py` matches with `fnmatch.fnmatchcase`, where `*` crosses a `/`: a glob written for the
# record covers a nested case too, and refusing it here would block a call the host accepts.
$problems = @(Get-CamelGlobProblems -Globs @('stdlib/*.cml') -Flag '-AstOnly' -Root $scratch -Named)
Check 'a star crosses a directory the way fnmatch does' ($problems.Count -eq 0) ($problems -join ' / ')

$problems = @(Get-CamelGlobProblems -Globs @('nothing/**') -Flag '-AstOnly' -Root $scratch -Named)
Check 'a glob that names no .cml is refused' ($problems.Count -eq 1 -and $problems[0] -like "-AstOnly 'nothing/**' names none*") ($problems -join ' / ')
Check 'and the refusal counts what it searched' ($problems.Count -eq 1 -and $problems[0] -like '*3 .cml file(s)*') ($problems -join ' / ')

$problems = @(Get-CamelGlobProblems -Globs @() -Flag '-AstOnly' -Root $scratch -Named)
Check 'the flag given no glob is refused' ($problems.Count -eq 1 -and $problems[0] -like '-AstOnly was given no glob*') ($problems -join ' / ')

# Not given at all is not a problem: a bulk re-record is a legitimate call, and its own guard (the
# row-drop check in camel-remote.ps1) is what makes it safe.
$problems = @(Get-CamelGlobProblems -Globs @() -Flag '-AstOnly' -Root $scratch)
Check 'the flag not being given is not a problem' ($problems.Count -eq 0) ($problems -join ' / ')

$problems = @(Get-CamelGlobProblems -Globs @("test/cases/parse/it's.cml") -Flag '-AstOnly' -Root $scratch -Named)
Check 'a glob carrying a quote is refused' ($problems.Count -eq 1 -and $problems[0] -like "*contains a quote*") ($problems -join ' / ')

$problems = @(Get-CamelGlobProblems -Globs @('test/cases/parse/[o]ne.cml') -Flag '-AstOnly' -Root $scratch -Named)
Check 'a character class is left to the host' ($problems.Count -eq 0) ($problems -join ' / ')

# --- 3. the runner line of a -UpdateGolden run -------------------------------
# `-Entry a,b` reached the host as an empty pattern because a loop elsewhere in the script reused the
# name `$entry`, and PowerShell variable names ignore case: the loop assigned the `-Entry` parameter.
# Section 5 reads the script for that whole class; here is the line the host receives.
$one = Get-UpdateGoldenCommand -PlanArgs " 'p.plan.toml'" -Entry @('cse_written_variable.by_*') -TierArg '' -ListKnownArg ''
Check 'one entry reaches the runner line' ($one -eq 'cd $R/ && node test/tools/run-tests.mjs --update-golden  ''p.plan.toml'' --entry ''cse_written_variable.by_*'' --jobs $CAMEL_JOBS') $one
$both = Get-UpdateGoldenCommand -PlanArgs " 'p.plan.toml'" -Entry (Split-CamelArgList -Values @('cse_written_variable.by_cpp,cse_written_variable.by_camel')) -TierArg " --tier 'fast'" -ListKnownArg ''
Check 'two entries reach the runner line, each its own word' ($both -eq 'cd $R/ && node test/tools/run-tests.mjs --update-golden  ''p.plan.toml'' --entry ''cse_written_variable.by_cpp'' --entry ''cse_written_variable.by_camel'' --jobs $CAMEL_JOBS --tier ''fast''') $both
$none = Get-UpdateGoldenCommand -PlanArgs " 'p.plan.toml'" -Entry @()
Check 'no entry means no --entry word' ($none -notlike '*--entry*') $none

# --- 4. the checker blocks, from the real table ------------------------------
# The table is read out of the script itself, so the check is about the rows the gate runs and not a
# copy that can drift from them.
$scriptPath = Join-Path $PSScriptRoot 'camel-remote.ps1'
$parseTokens = $null
$parseErrors = $null
$scriptAst = [System.Management.Automation.Language.Parser]::ParseFile($scriptPath, [ref]$parseTokens, [ref]$parseErrors)
Check 'camel-remote.ps1 parses' ($parseErrors.Count -eq 0) (($parseErrors | ForEach-Object { $_.Message }) -join ' / ')
$tableAssignment = $scriptAst.Find({
        param($n)
        $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
        $n.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
        $n.Left.VariablePath.UserPath -eq 'checkers'
    }, $true)
Check 'the checkers table is found' ($null -ne $tableAssignment)
$checkers = & ([scriptblock]::Create($tableAssignment.Right.Extent.Text))
Check 'the table has rows' ($checkers.Count -gt 5) "$($checkers.Count)"

$block = Get-CamelCheckerBlock -Name 'check-doc-links' -Spec $checkers['check-doc-links'] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s'
Check 'the doc-links header names its script and argument' ($block.Contains("echo '[camel-remote] --- check check-doc-links: node scripts/check-doc-links.mjs --citations ---'")) $block
# The command is the script it names, run under `timeout` with standard input closed; `run-quiet`
# was the prefix of an arrangement this tool no longer has, and an assertion that keeps it names a
# shape no row can have. The block's own words are what these lines read: the header, the command,
# and the file the output is teed into.
Check 'the doc-links command is the script and not a bare interpreter' ($block -match 'timeout 2400 node scripts/check-doc-links\.mjs --citations < /dev/null > "\$out" 2>&1') $block
# The node-kind-switch cache lives in a host directory no run clears, written as a double-quoted
# `$HOME` path so the host shell expands it; no other row sets an environment.
$kindCommand = Get-CamelCheckerCommand -Name 'node-kind-switch' -Spec $checkers['node-kind-switch'] -VerifyTag 'latest' -Jobs 8
Check 'node-kind-switch carries its cache directory in the command' ($kindCommand.StartsWith('env CML_NODE_KIND_SWITCH_CACHE="$HOME/.cache/camel/check-node-kind-switch" node scripts/check-node-kind-switch.mjs')) $kindCommand
Check 'the node-kind-switch cache is not under tmp/' ($kindCommand -notmatch 'CML_NODE_KIND_SWITCH_CACHE="[^"]*tmp/') $kindCommand
# The gate reads the units the run's change touches: the base sha this side resolved is written where
# the row says `{base}`, and a run with no base leaves the word out for the checker to resolve itself.
$kindSince = Get-CamelCheckerCommand -Name 'node-kind-switch' -Spec $checkers['node-kind-switch'] -VerifyTag 'latest' -Jobs 8 -ChangedBase 'abc1234'
Check 'node-kind-switch reads the change since the run base' ($kindSince -like '*--changed-since abc1234*') $kindSince
Check 'node-kind-switch with no base names no ref of its own' ($kindCommand -match '--changed-since( |$)' -and $kindCommand -notmatch '{base}') $kindCommand
# The gate builds every report-only row's expression from the checker's own `guard-count:` line, so a
# row writes none down: an expression in the table is a second copy of a sentence the checker prints,
# and the two drift the first time the sentence moves. A row names the line only when the count does
# not carry the script's own name (one script that prints two counts names the second one).
$ownExpression = @($checkers.Keys | Where-Object { $checkers[$_].reportOnly -and $checkers[$_].findings })
Check 'no report-only row writes down how to read its checker' ($ownExpression.Count -eq 0) ($ownExpression -join ', ')
Check 'the one row whose count is not its script name says which line it is' ($checkers['effect-facts'].guard -eq 'check-effect-facts-readings') $checkers['effect-facts'].guard
Check 'a row whose count is its script name names no line' (-not $checkers['edge-kind-layer'].ContainsKey('guard'))
Check 'node-kind-switch stays report-only' ($checkers['node-kind-switch'].reportOnly -eq $true)
$kindBlock = Get-CamelCheckerBlock -Name 'node-kind-switch' -Spec $checkers['node-kind-switch'] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s'
Check 'the env sits after timeout in the block' ($kindBlock.Contains('timeout 600 env CML_NODE_KIND_SWITCH_CACHE=')) $kindBlock
$wallInSlot = Get-CamelCheckerBlock -Name 'clang-syntax' -Spec $checkers['clang-syntax'] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s'
Check 'a check that decides a run keeps its full time beside the build' ($wallInSlot.Contains('timeout 2400 ')) $wallInSlot
Check 'the derivative differential holds no build slot and is asked for by name' (-not $checkers['autodiff-parity'].buildTree -and $checkers['autodiff-parity'].namedOnly)
$withEnv = @($checkers.Keys | Where-Object { $_ -ne 'node-kind-switch' -and (Get-CamelCheckerCommand -Name $_ -Spec $checkers[$_] -VerifyTag 'latest' -Jobs 8) -like 'env *' })
Check 'no other row sets an environment' ($withEnv.Count -eq 0) ($withEnv -join ', ')

Check 'a wall checker feeds checkfail' ($block.Contains('checkfail=$c')) $block


$bare = @($checkers.Keys | Where-Object {
        $block = Get-CamelCheckerBlock -Name $_ -Spec $checkers[$_] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s'
        $block -notmatch 'timeout (2400|600) \S+ \S+.*< /dev/null > "\$out" 2>&1' -or $block -notmatch '< /dev/null'
    })
Check 'every row of the table gives a command with a script and no input' ($bare.Count -eq 0) ($bare -join ', ')

Check 'a name the table lacks is a problem naming it' ((Get-CamelCheckerProblem -Name 'no-such' -Spec $checkers['no-such']) -like "*'no-such'*") (Get-CamelCheckerProblem -Name 'no-such' -Spec $checkers['no-such'])
Check 'a row without a script is a problem naming it' ((Get-CamelCheckerProblem -Name 'bad' -Spec @{ args = @('--x') }) -like "*'bad'*no script*") (Get-CamelCheckerProblem -Name 'bad' -Spec @{ args = @('--x') })
Check 'a row with a script is not a problem' ($null -eq (Get-CamelCheckerProblem -Name 'check-doc-links' -Spec $checkers['check-doc-links']))
$thrown = ''
try { [void](Get-CamelCheckerBlock -Name 'no-such' -Spec $checkers['no-such'] -VerifyTag 'latest' -Jobs 8 -RemoteScratch '/tmp/s') } catch { $thrown = $_.Exception.Message }
Check 'the generator refuses a missing row instead of writing a bare interpreter' ($thrown -like "*'no-such'*") $thrown

# --- 5. no variable of the script may be a parameter by another spelling -----
# PowerShell variable names ignore case, so `$entry = ...` in the body assigns the `[string[]]$Entry`
# parameter: the value is converted to the parameter's type (a table row became the text
# "System.Collections.Hashtable"; its `.script` was empty) and the caller's own words were replaced by
# whatever the loop saw last. Only a script-scope assignment or loop variable can do it (a function has
# its own scope), and the one allowed form is a parameter normalising itself (`$Plan = @(... $Plan)`).
$paramNames = @($scriptAst.ParamBlock.Parameters | ForEach-Object { $_.Name.VariablePath.UserPath })
$insideFunction = {
    param($node)
    for ($p = $node.Parent; $null -ne $p; $p = $p.Parent) {
        if ($p -is [System.Management.Automation.Language.FunctionDefinitionAst]) { return $true }
    }
    return $false
}
$clashes = @($scriptAst.FindAll({
            param($n)
            $name = $null
            if ($n -is [System.Management.Automation.Language.ForEachStatementAst]) {
                $name = $n.Variable.VariablePath.UserPath
            } elseif ($n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
                $n.Left -is [System.Management.Automation.Language.VariableExpressionAst]) {
                $name = $n.Left.VariablePath.UserPath
                $mentionsItself = @($n.Right.FindAll({
                            param($m)
                            $m -is [System.Management.Automation.Language.VariableExpressionAst] -and
                            $m.VariablePath.UserPath -eq $name
                        }, $true)).Count -gt 0
                if ($mentionsItself) { return $false }
            }
            if ($null -eq $name -or $paramNames -notcontains $name) { return $false }
            return -not (& $insideFunction $n)
        }, $true) | ForEach-Object { "line $($_.Extent.StartLineNumber): $($_.Extent.Text.Split("`n")[0].Trim())" })
Check 'no script-scope assignment or loop variable shares a parameter name' ($clashes.Count -eq 0) ($clashes -join ' / ')
# --- 6. a change-scoped check inside a plan gets this side's base --------------
# The base branch exists here and not on the host, so a case whose check reads a diff falls back to
# `HEAD~1` there -- the last commit only -- and on a merge car, whose last commit usually touches no
# `.cml`, it then reads nothing and reports "nothing for this gate to read": a green that measured
# nothing. So the plan command carries the base as a sha computed here, as an assignment so it
# reaches the runner and nothing else.
$planStrings = @($scriptAst.FindAll({
            param($n)
            ($n -is [System.Management.Automation.Language.StringConstantExpressionAst] -or
                $n -is [System.Management.Automation.Language.ExpandableStringExpressionAst]) -and
            $n.Value -like '*node scripts/test.js $planArgs*'
        }, $true) | ForEach-Object { $_.Value })
Check 'the plan command carries the base' ($planStrings.Count -eq 1 -and $planStrings[0].Contains('$($planBaseArg)')) ($planStrings -join ' / ')
$baseAssignments = @($scriptAst.FindAll({
            param($n)
            ($n -is [System.Management.Automation.Language.StringConstantExpressionAst] -or
                $n -is [System.Management.Automation.Language.ExpandableStringExpressionAst]) -and
            $n.Value -eq "CAMEL_TEST_BASE='`$planBaseSha' "
        }, $true)).Count
Check 'the base travels as a sha in an assignment' ($baseAssignments -eq 1) "$baseAssignments"
$planSample = "cd `$R/ && CAMEL_TEST_RUN_NAME='r' CAMEL_TEST_BASE='abc' node scripts/test.js 'p' --jobs 8"
Check 'the run-name shape still reads an assignment before the runner' ($planSample -match "CAMEL_TEST_RUN_NAME='[^']*' (\w+='[^']*' )*node ") $planSample
$silentFallbacks = @($scriptAst.FindAll({
            param($n)
            $n -is [System.Management.Automation.Language.StringConstantExpressionAst] -and
            $n.Value -like '*no base for change-scoped checks*'
        }, $true)).Count
Check 'a missing base says so instead of falling back silently' ($silentFallbacks -eq 1) "$silentFallbacks"

# --- -Env: the names that reach the host, and how a value travels -----------------
$envOk = Get-CamelEnvAssignments -Values @('CAMEL_ALLOCSHIM_SITES=a.cpp:12,b.cpp:3', 'CAMEL_ALLOCSHIM_EVERY=7')
Check 'allowed names become assignments in the order given, values with commas whole' ($envOk.Problem -eq '' -and $envOk.Text -eq "CAMEL_ALLOCSHIM_SITES='a.cpp:12,b.cpp:3' CAMEL_ALLOCSHIM_EVERY='7' ") $envOk.Text
$envJoined = Get-CamelEnvAssignments -Values @('CAMEL_ALLOCSHIM_EVERY=7,CAMEL_ALLOCSHIM_SITES=x')
Check 'one word holding two assignments is split where a NAME= follows' ($envJoined.Text -eq "CAMEL_ALLOCSHIM_EVERY='7' CAMEL_ALLOCSHIM_SITES='x' ") $envJoined.Text
$envOther = Get-CamelEnvAssignments -Values @('CAMEL_GC_STRESS=1')
Check 'a name outside the list is refused with the reason, and nothing is sent' ($envOther.Problem -like '*not allowed*' -and $envOther.Text -eq '') $envOther.Problem
$envMixed = Get-CamelEnvAssignments -Values @('CAMEL_ALLOCSHIM_EVERY=7', 'PATH=/x')
Check 'one refused name refuses the whole list' ($envMixed.Problem -like '*PATH*' -and $envMixed.Text -eq '') $envMixed.Problem
$envScale = Get-CamelEnvAssignments -Values @('CAMEL_TEST_TIMEOUT_SCALE=2')
Check 'the timeout scale reaches the host by its exact name' ($envScale.Problem -eq '' -and $envScale.Text -eq "CAMEL_TEST_TIMEOUT_SCALE='2' ") $envScale.Text
$envScaleSuffix = Get-CamelEnvAssignments -Values @('CAMEL_TEST_TIMEOUT_SCALE_X=2')
Check 'a name that merely starts with the exact one is refused, so the list does not widen into a prefix' ($envScaleSuffix.Problem -like '*not allowed*' -and $envScaleSuffix.Text -eq '') $envScaleSuffix.Problem
$envTestOther = Get-CamelEnvAssignments -Values @('CAMEL_TEST_FOO=2')
Check 'another name under CAMEL_TEST_ is refused: only the exact name is on the list' ($envTestOther.Problem -like '*not allowed*' -and $envTestOther.Text -eq '') $envTestOther.Problem
$envRefusal = Get-CamelEnvAssignments -Values @('PATH=/x')
Check 'the refusal names both what it takes exactly and what it takes by prefix' ($envRefusal.Problem -like '*exact name CAMEL_TEST_TIMEOUT_SCALE*' -and $envRefusal.Problem -like '*starting with CAMEL_ALLOCSHIM_*') $envRefusal.Problem
$envQuote = Get-CamelEnvAssignments -Values @("CAMEL_ALLOCSHIM_SITES=a'b")
Check 'a value with a single quote is refused, not rewritten' ($envQuote.Problem -like '*single quote*') $envQuote.Problem
$envBare = Get-CamelEnvAssignments -Values @('CAMEL_ALLOCSHIM_EVERY')
Check 'a word without = is refused' ($envBare.Problem -like '*NAME=VALUE*') $envBare.Problem
$runShape = "cd `$R/ && CAMEL_TEST_RUN_NAME='r' " + $envOk.Text + "node scripts/test.js 'p' --jobs 8"
Check 'the run-name shape reads the assignments before the runner' ($runShape -match "CAMEL_TEST_RUN_NAME='[^']*' (\w+='[^']*' )*node ") $runShape

# --- -Sanitize: the two instrument settings, and the build it names -------------------
# `-Env` reaches the test, not the build, so the sanitizer's own settings are only usable in a run
# that built one: without `-Sanitize` there is no instrumented install for `TSAN_OPTIONS` to reach,
# and accepting the name there would be exactly the silent no-op the list exists to prevent. The
# other direction matters just as much: an unlisted name stays refused even with the switch.
$envNoSanitizer = Get-CamelEnvAssignments -Values @('TSAN_OPTIONS=halt_on_error=0')
Check 'TSAN_OPTIONS is refused without -Sanitize, and the refusal keeps its own words' ($envNoSanitizer.Problem -like '*not allowed*' -and $envNoSanitizer.Problem -notlike '*instrument this run built*' -and $envNoSanitizer.Text -eq '') $envNoSanitizer.Problem
$envSanitizer = Get-CamelEnvAssignments -Values @('TSAN_OPTIONS=halt_on_error=0') -Sanitizer
Check 'TSAN_OPTIONS reaches the host under -Sanitize, value whole' ($envSanitizer.Problem -eq '' -and $envSanitizer.Text -eq "TSAN_OPTIONS='halt_on_error=0' ") $envSanitizer.Text
$envAsan = Get-CamelEnvAssignments -Values @('ASAN_OPTIONS=detect_leaks=1') -Sanitizer
Check 'ASAN_OPTIONS reaches the host under -Sanitize' ($envAsan.Problem -eq '' -and $envAsan.Text -eq "ASAN_OPTIONS='detect_leaks=1' ") $envAsan.Text
$envSanitizerOther = Get-CamelEnvAssignments -Values @('PATH=/x') -Sanitizer
Check '-Sanitize does not widen the list to other names' ($envSanitizerOther.Problem -like '*PATH*' -and $envSanitizerOther.Text -eq '') $envSanitizerOther.Problem
$envSanitizerRefusal = Get-CamelEnvAssignments -Values @('CAMEL_TEST_FOO=2') -Sanitizer
Check 'and its refusal says the two instrument names are extra, not a prefix' ($envSanitizerRefusal.Problem -like '*TSAN_OPTIONS*' -and $envSanitizerRefusal.Problem -like '*ASAN_OPTIONS*' -and $envSanitizerRefusal.Problem -like '*starting with CAMEL_ALLOCSHIM_*') $envSanitizerRefusal.Problem
Check 'the sanitizer list exists once, beside the other two' (($script:CamelHostEnvSanitizer -join ',') -eq 'TSAN_OPTIONS,ASAN_OPTIONS') ($script:CamelHostEnvSanitizer -join ',')

# The switch and the places its name has to reach, read from the files themselves: a tool that
# accepted `-Sanitize` and built an ordinary tree would answer every reading with the wrong install.
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$remoteText = [System.IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1'))
Check 'camel-remote takes -Sanitize with the two sanitizers and no other value' ($remoteText -match "\[ValidateSet\('', 'thread', 'address'\)\]\[string\]\`$Sanitize") 'the -Sanitize parameter is not in camel-remote.ps1'
# Unquoted: the build command sits inside the host script's single-quoted `bash -c '...'`, where a
# quote of its own would end that string.
Check 'the build command carries --sanitize, unquoted' ($remoteText.Contains("--sanitize `$Sanitize`"") -and -not $remoteText.Contains("--sanitize '`$Sanitize'")) 'the build command does not pass --sanitize, or quotes it inside the single-quoted bash -c'
Check 'the install is out/sanitize-<value>, decided once' ($remoteText.Contains('$verifyTag = if ($Sanitize) { "sanitize-$Sanitize" }')) 'the verifyTag does not follow -Sanitize'
Check 'the host script exports the same value for the build and for the stamp check' ($remoteText.Contains("export CAMEL_SANITIZE='`$Sanitize'")) 'the host script does not export CAMEL_SANITIZE'
$commonText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'scripts/common.js'))
Check 'buildOptions records CAMEL_SANITIZE in the env section the hash covers' ($commonText.Contains('CAMEL_SANITIZE: sanitizerName(process.env.CAMEL_SANITIZE)')) 'buildOptions does not record CAMEL_SANITIZE'
$collectText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'scripts/collect-out.js'))
Check 'collect-out writes out/sanitize-<value> and never out/latest for it' ($collectText.Contains('return name === ''off'' ? base : `sanitize-${name}`')) 'collect-out does not name the instrumented install'
Check '-StackTrace now reaches the stamp too, so a diagnostic build is told apart' ($commonText.Contains('CAMEL_STACK_TRACE: envFlagOn(process.env.CAMEL_STACK_TRACE)')) 'buildOptions does not record CAMEL_STACK_TRACE'

# --- -CompileCheck: the profile compile check, its word, its export and its stamp ------
# The check builds the Release configuration with CAMEL_PROFILE_BUILD=1 for every target: Release's
# own flags and no debug information, so each command line is a Release build's but for the one
# definition. It collects no install: `scripts/profile.js` builds the Release configuration, reads
# the linked core for the profile reading, drops the Release outputs it compiled and returns before
# `collectOut`; a Release build reads the install it collected for the Release reading. The run
# script builds the check in the slot (no reuse, no install lock, no install recording/retention)
# and holds the slot to the end. The checks below read the wiring at its places: the switch, the
# build word, the host's export for the stamp guard, `buildOptions`' record, the CMake definition,
# the build scripts' branches, and the run script's conditionals.
Check 'camel-remote takes -CompileCheck as a switch' ($remoteText -match "\[switch\]\`$CompileCheck") 'the -CompileCheck parameter is not in camel-remote.ps1'
Check 'the switch reaches the build command as --compile-check, unquoted' ($remoteText.Contains("--compile-check'") -and -not $remoteText.Contains("--compile-check '")) 'the build command does not pass --compile-check, or quotes it inside the single-quoted bash -c'
Check 'the host script exports CAMEL_COMPILE_CHECK_ONLY for the build and the stamp check' ($remoteText.Contains("export CAMEL_COMPILE_CHECK_ONLY='`$compileCheckFlag'")) 'the host script does not export CAMEL_COMPILE_CHECK_ONLY'
Check 'buildOptions records CAMEL_COMPILE_CHECK_ONLY in the env section the hash covers' ($commonText.Contains('CAMEL_COMPILE_CHECK_ONLY: envFlagOn(process.env.CAMEL_COMPILE_CHECK_ONLY)')) 'buildOptions does not record CAMEL_COMPILE_CHECK_ONLY'
Check 'a compile check runs the profile build script, which is where the Release configuration and the drop are' ($remoteText.Contains('node scripts/profile.js$buildWords')) 'the build command does not run scripts/profile.js for the profile configuration'
$cmakeText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'CMakeLists.txt'))
Check 'the compile check sets CAMEL_PROFILE_BUILD=1 on the Release configuration, not a configuration of its own' ($cmakeText.Contains('if(_camel_compile_check)') -and $cmakeText.Contains('$<$<CONFIG:Release>:CAMEL_PROFILE_BUILD=1>')) 'CMakeLists.txt does not set the profile macro on Release under the compile check'
Check 'and rewrites no generator flags: the check is the Release configuration as Release defines it' (-not $cmakeText.Contains('CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELEASE}"') -and -not $cmakeText.Contains('CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELEASE}"') -and -not $cmakeText.Contains('-O0 -DNDEBUG')) 'CMakeLists.txt still rewrites flags for the check'
Check 'a normal Release build keeps CAMEL_PROFILE_BUILD=0 (the macro is the check''s only difference)' ($cmakeText.Contains('$<$<CONFIG:Release>:CAMEL_PROFILE_BUILD=0>')) 'the ordinary Release macro is gone from CMakeLists.txt'
Check 'the profile macro is still 1 for the profile configuration' ($cmakeText.Contains('$<$<CONFIG:RelWithDebInfo>:CAMEL_PROFILE_BUILD=1>')) 'the profile macro is no longer set for the profile configuration'
Check 'the profile configuration always carries -O3 -g3, with no branch for the check' ($cmakeText.Contains('set(_camel_profile_flags') -and $cmakeText.Contains('$<$<CONFIG:RelWithDebInfo>:-g3>') -and -not $cmakeText.Contains('set(_camel_profile_flags $<$<CONFIG:RelWithDebInfo>:-O3>)')) 'CMakeLists.txt branches the profile flags on the check'
$toolCmakeText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'src/tools/libcamel_tool.cmake'))
Check 'a tool has no compile-check branch: its Release -O3 is the check''s and its profile build keeps -O3 -g3' (-not $toolCmakeText.Contains('_camel_compile_check') -and $toolCmakeText.Contains('$<$<CONFIG:Release>:-O3>') -and $toolCmakeText.Contains('$<$<CONFIG:RelWithDebInfo>:-g3>') -and -not $toolCmakeText.Contains('$<$<CONFIG:RelWithDebInfo>:-O0>')) 'src/tools/libcamel_tool.cmake still gives the tools a flag of their own for the check'
$moduleCmakeText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'cmake/camel_module.cmake'))
Check 'a module has no compile-check branch and keeps its Release -O3 and no -O0' (-not $moduleCmakeText.Contains('_camel_compile_check') -and $moduleCmakeText.Contains('$<$<CONFIG:Release>:-O3>') -and -not $moduleCmakeText.Contains('-O0')) 'cmake/camel_module.cmake still gives the modules a flag of their own for the check'
$profileText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'scripts/profile.js'))
Check 'the build script builds the Release configuration for the check' ($profileText.Contains("const config = compileCheck ? 'Release' : 'RelWithDebInfo'")) 'scripts/profile.js does not build the Release configuration for the check'
Check 'after the build the check reads the core for the profile reading before it drops it' ($profileText.IndexOf('assertBuiltReading(config, true)') -ge 0 -and $profileText.IndexOf('dropReleaseOutputs()') -gt $profileText.IndexOf('assertBuiltReading(config, true)')) 'scripts/profile.js does not assert the profile reading before dropping the Release outputs'
Check 'the check returns before collectOut: no install is collected' ($profileText.IndexOf("collectOut('profile')") -gt $profileText.IndexOf('if (compileCheck)')) 'scripts/profile.js collects an install for the check'
$buildText = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'scripts/build.js'))
Check 'a Release build reads the install it collected for the Release reading' ($buildText.Contains("assertInstalledReading('latest', false)") -and $buildText.IndexOf("assertInstalledReading('latest', false)") -gt $buildText.IndexOf("collectOut('build')")) 'scripts/build.js does not assert the Release reading of what it installed'
Check 'the common helpers remove the Release output directories and the shared test-module .cmo files, and name both readings from the sources' ($commonText.Contains("entry.name === 'Release'") -and $commonText.Contains("path.join(buildDir, 'test-modules')") -and $commonText.Contains("'[commit-check-count]'") -and $commonText.Contains("profile not recorded: the session's counts")) 'scripts/common.js does not drop the Release outputs or hold both readings'
Check 'the run script never reuses an install for a compile check' ($remoteText.Contains("&& [ -z '`$slotCheckList' ] && [ '`$CompileCheck' != 'True' ]; then")) 'the reuse condition does not exclude -CompileCheck'
Check 'a compile check takes no install lock: it writes no install' ($remoteText.Contains("if [ '`$CompileCheck' != 'True' ]; then") -and $remoteText.Contains('A compile check collects no')) 'the install lock is still taken for a compile check'
Check 'a compile check records, keeps and reads no install: the run script branches before the artifact record and holds the slot to the end' ($remoteText.Contains("if [ '`$CompileCheck' = 'True' ]; then") -and $remoteText.Contains('collected no install, so nothing is recorded, kept or read') -and $remoteText.Contains('the slot goes back when this run ends')) 'the run script still records or reads an install after a compile check'

# --- -ChangedBase: asked of the runner's resolver, never decided here ------------------
$baseTool = Join-Path $PSScriptRoot '../../scripts/lib/changed-base.mjs'
$baseRepo = Join-Path $scratch 'changed-base-repo'
New-Item -ItemType Directory -Force -Path $baseRepo | Out-Null
function Invoke-BaseGit { git -C $baseRepo -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false @args | Out-Null }
Invoke-BaseGit init -q -b work
Invoke-BaseGit commit -q --allow-empty -m a
$baseNone = Get-CamelChangedBase -Path $baseRepo -Explicit $false -Tool $baseTool
Check 'no base resolves: none is passed on, and nothing is refused' ($baseNone.Ref -eq '' -and $baseNone.Problem -eq '') "$($baseNone.Ref) $($baseNone.Problem)"
$baseTip = (git -C $baseRepo rev-parse HEAD)
Invoke-BaseGit update-ref refs/remotes/origin/integration $baseTip
Invoke-BaseGit commit -q --allow-empty -m b
$baseGot = Get-CamelChangedBase -Path $baseRepo -Explicit $false -Tool $baseTool
Check 'not given: the merge base with the integration line, as the runner resolves it' ($baseGot.Ref -eq $baseTip -and $baseGot.Problem -eq '') "$($baseGot.Ref) $($baseGot.Problem)"
$env:CAMEL_TEST_BASE = 'origin/no-such-env-base'
try { $baseEnvBad = Get-CamelChangedBase -Path $baseRepo -Explicit $false -Tool $baseTool } finally { Remove-Item Env:CAMEL_TEST_BASE -ErrorAction SilentlyContinue }
Check 'a CAMEL_TEST_BASE that names nothing is refused by name, not answered with the default chain' ($baseEnvBad.Ref -eq '' -and $baseEnvBad.Problem -like '*CAMEL_TEST_BASE origin/no-such-env-base does not resolve*') "$($baseEnvBad.Problem)"
$baseGiven = Get-CamelChangedBase -Path $baseRepo -Explicit $true -Value 'origin/integration' -Tool $baseTool
Check 'given and resolving: taken as given' ($baseGiven.Ref -eq 'origin/integration' -and $baseGiven.Problem -eq '') "$($baseGiven.Ref) $($baseGiven.Problem)"
$baseWrong = Get-CamelChangedBase -Path $baseRepo -Explicit $true -Value 'origin/no-such' -Tool $baseTool
Check 'given and not resolving: refused by name, not replaced by another base' ($baseWrong.Ref -eq '' -and $baseWrong.Problem -like '*origin/no-such*') "$($baseWrong.Ref) $($baseWrong.Problem)"

# --- -Build / -Config: one configuration, named once --------------------------
# The two names a caller can use for the build (`-Build` by the build command's name, `-Config` by the
# CMake name) must not disagree, and the run must say which configuration it builds before it needs a
# host. The run is started against a scratch tree and a settings file with no host in it, so it stops
# at "no sshHost" -- after the configuration line, before anything leaves this machine.
$cfgTree = Join-Path $scratch 'config-tree'
$cfgSettings = Join-Path $scratch 'config-settings.json'
New-Item -ItemType Directory -Force -Path $cfgTree | Out-Null
git -C $cfgTree init -q # a worktree is a repository: the tool asks git about it
Set-Content -LiteralPath (Join-Path $cfgTree 'package.json') -Value '{}' -Encoding utf8 # so the tool reaches its own checks
git -C $cfgTree -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false add -A | Out-Null
git -C $cfgTree -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false commit -q --allow-empty -m init | Out-Null # and has a branch to name
Set-Content -LiteralPath $cfgSettings -Value '{}' -Encoding utf8
$script:psExe = if (Get-Command pwsh -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell.exe' }
function Invoke-ConfigRun {
    param([string[]]$Extra)
    # The child's stderr (git noting the scratch tree is no repository) is text here, not an error:
    # Windows PowerShell 5.1 turns it into one under `Stop`.
    $ErrorActionPreference = 'Continue'
    $lines = & $script:psExe -NoProfile -File (Join-Path $PSScriptRoot 'camel-remote.ps1') -Path $cfgTree -LocalConfig $cfgSettings @Extra 2>&1
    [pscustomobject]@{ Text = (@($lines) -join "`n"); Code = $LASTEXITCODE }
}
# The fast-lane watcher records its seat in `camel-fast-lane.json` in the common git dir. A checkout
# that is that seat must not take a plan or checker from a lane: the run would be recorded under the
# checkout's leaf name as lane `fast-lane`, and the watcher's checkout would be held for the run. A
# build-only run still belongs to the watcher and is not refused by this guard. The fixture is a
# committed scratch repository with the watcher state file, so the test reaches the guard and then
# stops at the settings with no host, before anything leaves this machine.
$seatTree = Join-Path $scratch 'fast-lane'
$seatSettings = Join-Path $scratch 'seat-settings.json'
New-Item -ItemType Directory -Force -Path $seatTree | Out-Null
Set-Content -LiteralPath (Join-Path $seatTree 'package.json') -Value '{}' -Encoding utf8
Set-Content -LiteralPath $seatSettings -Value (@{ sshHost = '127.0.0.1'; stateDir = $scratch; sshExe = (Join-Path $scratch 'no-ssh.exe'); scpExe = (Join-Path $scratch 'no-scp.exe') } | ConvertTo-Json -Compress) -Encoding utf8
function Invoke-SeatGit { git -C $seatTree -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false @args | Out-Null }
Invoke-SeatGit init -q
Invoke-SeatGit commit -q --allow-empty -m seat
Invoke-SeatGit update-ref refs/remotes/origin/integration HEAD
# After the seat guard lets a run through, the fixture must stop before any host is reached. The
# staging push goes to this host over git's own transport, so a rewrite turns it into a local path
# that does not exist: the run fails there, quickly, and no transfer leaves this machine.
Invoke-SeatGit config url.no-such-remote.insteadOf '127.0.0.1:'
Set-Content -LiteralPath (Join-Path $seatTree '.git/camel-fast-lane.json') -Value (@{ seat = (Resolve-Path $seatTree).Path } | ConvertTo-Json -Compress) -Encoding utf8
function Invoke-SeatRun {
    param([string[]]$Extra)
    $ErrorActionPreference = 'Continue'
    $lines = & $script:psExe -NoProfile -File (Join-Path $PSScriptRoot 'camel-remote.ps1') -Path $seatTree -LocalConfig $seatSettings @Extra 2>&1
    [pscustomobject]@{ Text = (@($lines) -join "`n"); Code = $LASTEXITCODE }
}
$cfgDefault = Invoke-ConfigRun @()
Check 'with neither named, the run says it builds the profile configuration' ($cfgDefault.Text -like '*build configuration: RelWithDebInfo (-Build profile)*') $cfgDefault.Text
Check 'and it stops before a host is needed, because the settings file names none' ($cfgDefault.Code -eq 2 -and $cfgDefault.Text -like '*sshHost*') "$($cfgDefault.Code) $($cfgDefault.Text)"
$cfgRelease = Invoke-ConfigRun @('-Build', 'release')
Check '-Build release names Release, and its own command name' ($cfgRelease.Text -like '*build configuration: Release (-Build release)*') $cfgRelease.Text
$cfgDebug = Invoke-ConfigRun @('-Config', 'Debug')
Check '-Config Debug alone derives the build name it belongs to' ($cfgDebug.Text -like '*build configuration: Debug (-Build debug)*') $cfgDebug.Text
$cfgConflict = Invoke-ConfigRun @('-Build', 'release', '-Config', 'Debug')
Check 'naming both and meaning two configurations is refused, before anything runs' ($cfgConflict.Code -eq 2 -and $cfgConflict.Text -like '*one build, two names for it*' -and $cfgConflict.Text -notlike '*build configuration:*') "$($cfgConflict.Code) $($cfgConflict.Text)"
# A run that reads a plan names its build: the promotion's readings are release, and the unnamed default
# (profile) skips the entries that only run on release. The refusal is exit 2 before a host is needed,
# so a refused run never reaches the host settings; the accepted ones print their configuration line.
$planNoBuild = Invoke-ConfigRun @('-Plan', 'smoke')
Check 'a plan run without -Build is refused with exit 2, naming the choice, the values and release' ($planNoBuild.Code -eq 2 -and $planNoBuild.Text -like '*must name its build with -Build (release, debug, profile)*' -and $planNoBuild.Text -like '*promotion''s readings are release*') "$($planNoBuild.Code) $($planNoBuild.Text)"
Check 'and the refusal does nothing else: no host settings read, nothing pushed or built' ($planNoBuild.Text -notlike '*sshHost*' -and $planNoBuild.Text -like '*Nothing was pushed or built*') $planNoBuild.Text
$planNoBuildNb = Invoke-ConfigRun @('-Plan', 'smoke', '-NoBuild')
Check 'a -NoBuild plan run without -Build is refused the same way' ($planNoBuildNb.Code -eq 2 -and $planNoBuildNb.Text -like '*must name its build with -Build*') "$($planNoBuildNb.Code) $($planNoBuildNb.Text)"
$changedNoBuild = Invoke-ConfigRun @('-Changed')
Check '-Changed without -Build is refused the same way' ($changedNoBuild.Code -eq 2 -and $changedNoBuild.Text -like '*must name its build with -Build*') "$($changedNoBuild.Code) $($changedNoBuild.Text)"
$planRelease = Invoke-ConfigRun @('-Plan', 'smoke', '-Build', 'release')
Check 'the same plan run with -Build release passes the argument stage' ($planRelease.Text -notlike '*must name its build*' -and $planRelease.Text -like '*build configuration: Release (-Build release)*')"$($planRelease.Code) $($planRelease.Text)"
$planReleaseNb = Invoke-ConfigRun @('-Plan', 'smoke', '-Build', 'release', '-NoBuild')
Check 'and so does a -NoBuild plan run that names -Build' ($planReleaseNb.Text -notlike '*must name its build*' -and $planReleaseNb.Text -like '*build configuration: Release (-Build release)*') "$($planReleaseNb.Code) $($planReleaseNb.Text)"
$seatPlan = Invoke-SeatRun @('-Plan', 'smoke', '-Build', 'release')
Check 'a plan run in the fast-lane watcher seat is refused before any host is read' ($seatPlan.Code -eq 2 -and $seatPlan.Text -like '*fast-lane watcher''s checkout*' -and $seatPlan.Text -notlike '*sshHost*') "$($seatPlan.Code) $($seatPlan.Text)"
Check 'and says the run would be recorded as lane fast-lane' ($seatPlan.Text -like '*recorded as lane ''fast-lane''*') $seatPlan.Text
Check 'and sends the run to the caller''s own worktree' ($seatPlan.Text -like '*use your own worktree*') $seatPlan.Text
$seatRunCamel = Invoke-SeatRun @('-RunCamel', 'inspect --facts')
Check 'a -RunCamel host run in the fast-lane watcher seat is refused before any host is read' ($seatRunCamel.Code -eq 2 -and $seatRunCamel.Text -like '*fast-lane watcher''s checkout*' -and $seatRunCamel.Text -like '*use your own worktree*' -and $seatRunCamel.Text -notlike '*sshHost*') "$($seatRunCamel.Code) $($seatRunCamel.Text)"
# The watcher's own merge-seat host runs use this checkout: one builds and runs the host program, the
# other checks the slot script without a build. Both carry -Reserved -Kind merge and must pass the
# seat guard (they may stop later where this scratch fixture has no host).
$seatMergeProgram = Invoke-SeatRun @('-Reserved', '-Kind', 'merge', '-Build', 'release', '-RunCamel', 'inspect --facts')
Check 'a merge-seat build with -RunCamel passes the fast-lane seat guard' ($seatMergeProgram.Text -notlike '*fast-lane watcher''s checkout*') "$($seatMergeProgram.Code) $($seatMergeProgram.Text)"
$seatMergeSlots = Invoke-SeatRun @('-Reserved', '-Kind', 'merge', '-NoBuild', '-Check', 'host-slots')
Check 'a merge-seat -NoBuild host-slots check passes the fast-lane seat guard' ($seatMergeSlots.Text -notlike '*fast-lane watcher''s checkout*') "$($seatMergeSlots.Code) $($seatMergeSlots.Text)"
$runCamelOnly = Invoke-ConfigRun @('-RunCamel', 'inspect --facts')
Check 'a -RunCamel-only run without -Build is not refused, and keeps the profile default' ($runCamelOnly.Text -notlike '*must name its build*' -and $runCamelOnly.Text -like '*build configuration: RelWithDebInfo (-Build profile)*') "$($runCamelOnly.Code) $($runCamelOnly.Text)"

# --- -CompileCheck: build only, profile only, on the command line it is given ---------
# It is the build and nothing else, so every parameter that would read or record something is
# refused before a host is needed; -Build profile is still the name it is given, though the
# configuration it builds is Release's with CAMEL_PROFILE_BUILD=1.
$compileCheck = Invoke-ConfigRun @('-Build', 'profile', '-CompileCheck')
Check 'a profile build with -CompileCheck passes the argument stage' ($compileCheck.Text -notlike '*must name its build*' -and $compileCheck.Text -like '*build configuration: RelWithDebInfo (-Build profile)*' -and $compileCheck.Text -like '*switches:*CompileCheck*') "$($compileCheck.Code) $($compileCheck.Text)"
$compileCheckDefault = Invoke-ConfigRun @('-CompileCheck')
Check 'the default build is the profile one, so -CompileCheck needs no -Build' ($compileCheckDefault.Text -notlike '*must name its build*' -and $compileCheckDefault.Text -like '*build configuration: RelWithDebInfo (-Build profile)*') "$($compileCheckDefault.Code) $($compileCheckDefault.Text)"
$compileCheckRelease = Invoke-ConfigRun @('-Build', 'release', '-CompileCheck')
Check '-CompileCheck with -Build release is refused, naming the profile configuration' ($compileCheckRelease.Code -eq 2 -and $compileCheckRelease.Text -like '*CompileCheck is the profile build''s compile check*' -and $compileCheckRelease.Text -like '*Nothing was pushed or built*') "$($compileCheckRelease.Code) $($compileCheckRelease.Text)"
$compileCheckNoBuild = Invoke-ConfigRun @('-Build', 'profile', '-CompileCheck', '-NoBuild')
Check '-CompileCheck with -NoBuild is refused, because no build would run' ($compileCheckNoBuild.Code -eq 2 -and $compileCheckNoBuild.Text -like '*cannot be given beside -NoBuild*') "$($compileCheckNoBuild.Code) $($compileCheckNoBuild.Text)"
$compileCheckPlan = Invoke-ConfigRun @('-Plan', 'smoke', '-Build', 'profile', '-CompileCheck')
Check '-CompileCheck with -Plan is refused: the run builds and checks nothing else' ($compileCheckPlan.Code -eq 2 -and $compileCheckPlan.Text -like '*cannot be given beside -Plan*') "$($compileCheckPlan.Code) $($compileCheckPlan.Text)"
$compileCheckRun = Invoke-ConfigRun @('-RunCamel', 'inspect --facts', '-CompileCheck')
Check '-CompileCheck with -RunCamel is refused' ($compileCheckRun.Code -eq 2 -and $compileCheckRun.Text -like '*cannot be given beside -RunCamel*') "$($compileCheckRun.Code) $($compileCheckRun.Text)"
$compileCheckCheck = Invoke-ConfigRun @('-Check', 'stdlib-reference', '-Build', 'profile', '-CompileCheck')
Check '-CompileCheck with -Check is refused' ($compileCheckCheck.Code -eq 2 -and $compileCheckCheck.Text -like '*cannot be given beside -Check*') "$($compileCheckCheck.Code) $($compileCheckCheck.Text)"
$compileCheckSwitches = Invoke-ConfigRun @('-Build', 'profile')
Check 'a normal profile build names no CompileCheck switch and keeps its flags' ($compileCheckSwitches.Text -like '*build configuration: RelWithDebInfo (-Build profile)*' -and $compileCheckSwitches.Text -notlike '*CompileCheck*') "$($compileCheckSwitches.Code) $($compileCheckSwitches.Text)"

# --- a run that built nothing says which way, and never `state=read` -----------
# The summary used to print `state=read buildJobs=not built planJobs=no plan` and exit 4: "read" about a
# run that read nothing. Three ways "nothing was built" differ in what a caller does next (re-run the
# build, ask for a build, or find out who ended it), so the state names which one, and the sentence says
# it in words.
$nbFailed = Get-CamelNotBuiltState -BuildFailed -BuildExit 2
Check 'a build that ran and failed is state=build-failed, with the build''s exit code' ($nbFailed.State -eq 'build-failed' -and $nbFailed.Sentence -like 'state=build-failed:*build ran and failed (exit 2)*') $nbFailed.Sentence
$nbCancelled = Get-CamelNotBuiltState -Cancelled
Check 'a build cut while it ran or waited is state=build-cancelled' ($nbCancelled.State -eq 'build-cancelled' -and $nbCancelled.Sentence -like 'state=build-cancelled:*build was running or waiting*') $nbCancelled.Sentence
$nbRequested = Get-CamelNotBuiltState -NotRequested
Check '-NoBuild with nothing to read is state=build-not-requested' ($nbRequested.State -eq 'build-not-requested' -and $nbRequested.Sentence -like 'state=build-not-requested:*-NoBuild asked for no build*') $nbRequested.Sentence
$nbNone = Get-CamelNotBuiltState
Check 'nothing built and no reason named is state=build-not-made' ($nbNone.State -eq 'build-not-made') $nbNone.Sentence
$nbAll = @($nbFailed.Sentence, $nbCancelled.Sentence, $nbRequested.Sentence, $nbNone.Sentence) -join ' | '
Check 'and none of the four says state=read' (-not ($nbAll -like '*state=read*')) $nbAll
Check 'and each sentence says nothing here is a reading' (@($nbFailed, $nbCancelled, $nbRequested, $nbNone | Where-Object { $_.Sentence -notlike '*nothing here is a reading*' }).Count -eq 0) $nbAll

# A run the host refused because another run held its checkout built nothing because it never
# started. That case is decided here too -- first, before every build-* case -- and it is the one
# case whose `phase` is not derived from the exit code: `fail` on that record is what read as "the
# build failed" for six refused runs in one night, when the truth was "nothing ran".
$nbHeld = Get-CamelNotBuiltState -CheckoutHeld 'checkout'
Check 'a held checkout is state=noslot with phase=noslot' ($nbHeld.State -eq 'noslot' -and $nbHeld.Phase -eq 'noslot') ($nbHeld.State + ' / ' + $nbHeld.Phase)
Check 'and its sentence names the resource another run holds' ($nbHeld.Sentence -like 'state=noslot:*could not take the checkout, which another run holds*nothing here is a reading') $nbHeld.Sentence
Check 'a held checkout outranks every build-* answer' ((Get-CamelNotBuiltState -CheckoutHeld 'checkout' -BuildFailed -BuildExit 2).State -eq 'noslot') ''
Check 'the four build-* states leave the phase to the run''s own ending' (@($nbFailed, $nbCancelled, $nbRequested, $nbNone | Where-Object { $null -ne $_.Phase }).Count -eq 0) ''

# The two things the fixture above cannot see: that the tool's own summary prints the state it decided,
# and that deciding it leaves the exit code alone (4 stays 4). Both are read off the source because the
# block runs only after a host run, which no fixture here has.
$remoteSource = [System.IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camel-remote.ps1'))
$decidedAt = $remoteSource.IndexOf('Get-CamelNotBuiltState')
$summaryAt = $remoteSource.IndexOf('run {0}: state={1} buildJobs={2} planJobs={3}')
Check 'the run summary prints the state after the not-built one was decided' ($decidedAt -ge 0 -and $summaryAt -gt $decidedAt) "decided $decidedAt, summary $summaryAt"
$assignAt = $remoteSource.IndexOf('$run.state = $notBuilt.State')
$notBuiltBlock = if ($assignAt -gt $decidedAt) { $remoteSource.Substring($remoteSource.IndexOf('$notBuilt = Get-CamelNotBuiltState'), $assignAt - $remoteSource.IndexOf('$notBuilt = Get-CamelNotBuiltState') + 40) } else { '' }
Check 'and deciding it does not touch the exit code, so exit 4 stays 4' ($notBuiltBlock -ne '' -and -not ($notBuiltBlock -match '\$code\s*=[^=]')) $notBuiltBlock

# The plan's scratch has one writer, and it names the test slot. Exported beside the checkout under
# the lane's name instead, it is the one name a slot's tree cannot be shared across: two runs of one
# lane would read each other's half-written case. A second writer is how such a line comes back, so
# the count is the assertion and not the presence of a correct one.
$scratchWrites = [regex]::Matches($remoteSource, '(?m)^\s*export CAMEL_TEST_TMP=')
Check 'the plan scratch has exactly one writer' ($scratchWrites.Count -eq 1) ("$($scratchWrites.Count) writer(s)")
Check 'and that writer names the test slot, not the lane' `
    ($remoteSource -match '(?m)^\s*export CAMEL_TEST_TMP="`\$HOME/\$\(\$cfg\.hostWorkRoot\)/\.slots/test-tmp-`\$CAMEL_SLOT_INDEX"') ''
# The slot's tree is the reading the change exists to produce: a run that cannot say which tree it
# built in cannot be compared with the run before it.
Check 'the build says which slot tree it builds in' `
    ($remoteSource -match '\[camel-remote\] build tree:' -and $remoteSource -match '\.slots/build-') ''
Check 'and the run says which slots it holds after each one is taken' `
    ([regex]::Matches($remoteSource, 'HOST_SLOTS_HELD=').Count -ge 2) ("$([regex]::Matches($remoteSource, 'HOST_SLOTS_HELD=').Count) emission(s)")

# A run that answered a stop request is the fifth word: `cancelled`, and its phase is its own. It is
# not `build-cancelled` -- that one is a run that ended without finishing a build while nobody asked.
# The two words decide differently for a reader (re-run because somebody asked, or find out what went
# wrong on its own), so the difference is asserted here and not left to the sentence.
$nbStopped = Get-CamelNotBuiltState -CancelledByRequest
Check 'a run that answered a stop request is state=cancelled with phase=cancelled' ($nbStopped.State -eq 'cancelled' -and $nbStopped.Phase -eq 'cancelled') ($nbStopped.State + ' / ' + $nbStopped.Phase)
Check 'and its sentence says somebody asked it to stop, not that something failed' ($nbStopped.Sentence -like 'state=cancelled:*asked to stop*nothing here is a reading*') $nbStopped.Sentence
Check 'the answer to a request is not the build-cancelled word' ($nbStopped.State -ne $nbCancelled.State) ($nbStopped.State + ' vs ' + $nbCancelled.State)
# The two halves of the protocol are in the tool's text: the run reads a file named for it and ends
# itself with 10, and `-Cancel` writes that file before it kills anything. Read off the source because
# both halves need a host run; what a fixture cannot see is that the names exist at all.
Check 'the run reads a stop request for its own id' ($remoteSource -match 'cancel-requests' -and $remoteSource -match '\$cancelRequested') ''
Check 'and ends itself with exit 10, saying which word it reports' ($remoteSource -match '(?m)^\s*\$code = 10\s*$' -and $remoteSource -match 'state=cancelled') ''
Check '-Cancel asks before it kills, and records the forced end under its own word' ($remoteSource -match 'asked run \{0\}' -and $remoteSource -match 'cancelled-forced') ''

# The other half of "one place": no earlier stage may write either word. The parse that sees a
# refusal records the fact; the classifier above is the only writer of `state` and `phase`. Two
# writers is what made six refused runs read `state=build-not-made phase=fail`, so the
# invariant is asserted here rather than left to the reader.
$noslotWrites = [regex]::Matches($remoteSource, "\`$run\.(state|phase)\s*=\s*'noslot'")
Check 'no earlier stage writes state=noslot or phase=noslot' ($noslotWrites.Count -eq 0) ("$($noslotWrites.Count) write(s)")
Check 'the refusal is recorded as a fact the classifier reads' ($remoteSource -match 'HOST_NOSLOT=\(\\S\+\)' -and $remoteSource -match '\$run\.checkoutHeld = \$Matches\[1\]') ''
Check 'and the classifier is given that fact' ($remoteSource -match '-CheckoutHeld \(\[string\]\$run\.checkoutHeld\)') ''

# --- the run script is text, and one missing escape costs every reading -----------------
# The host script is written as a here-string into `run.sh`, so a `$variable` that is not escaped is
# copied literally: under `set -u` the run dies with `remoteScratch: unbound variable`, exits 1 before
# `__CAMEL_REMOTE_EXIT__`, and every run looks red while the build was green -- the repair is one
# quote, and the cost of missing it is that people stop believing the readings. The source is the
# text that becomes `run.sh`, so the cheap check is on the source.
$toolPath = Join-Path $PSScriptRoot 'camel-remote.ps1'
$toolText = [System.IO.File]::ReadAllText($toolPath)
Check 'the kept-reading loop quotes $remoteScratch the way the removal does' `
    ($toolText.Contains('for f in ''$remoteScratch''/*.out; do')) ''
Check 'no line writes a bare $remoteScratch into the run script' `
    (-not ($toolText -match '(?m)^for f in \$remoteScratch/')) ''
# `kind=` empty is what a deleted assignment looks like: `String.Replace('KINDMARK', $null)` does
# not throw, it substitutes the empty string, so a tool whose `$budgetKind` was removed still builds
# and still prints, and the line reads `kind=`. The reading, not the absence of an exception, is the
# assertion.
Check 'the reading kind is computed, so the budget line can say kind=lane or kind=reserved' `
    ($toolText.Contains('$budgetKind = if ($Reserved) { ''reserved'' } else { ''lane'' }')) ''
# --- the header's two lines: the switches the reading stands on, and the build it may read --------
# A reading is compared with another reading of the same command line, and a header that names only the
# build leaves the tier, the back ends and the target to be remembered -- so the switches are rendered
# as one line, and a switch the caller did not name renders bare (`-Tier`) instead of vanishing (a
# vanished switch reads as "the tool's default", which is the thing this line exists to make visible,
# visible.)
$set = Get-CamelSwitchSetLine -Switches @('Build=release', 'Config=Release', 'Tier=', 'Jobs=8', 'NoBuild=', '', 'Backends=all')
Check 'the switch set is one line, in the order given, and names the build' `
    ($set -eq '-Build release -Config Release -Tier -Jobs 8 -NoBuild -Backends all') $set
Check 'a switch with no value renders bare, so its absence is not silent' `
    ($set.Contains('-Tier -Jobs') -and $set.Contains('-NoBuild')) $set
Check 'a hole in the list (a parameter nobody answered) is not a switch' `
    (-not $set.Contains('--')) $set
Check 'an empty set is an empty line, not a bare dash' ((Get-CamelSwitchSetLine -Switches @()) -eq '') ''

# The two lines a reading must not straddle: the header's `build configuration:` and the install's own
# stamp. Equal (or no stamp to read) is a legal reading; anything else is refused in words that name
# both lines, because "sources, options or configuration" leaves the reader to find which one moved.
$refusal = Get-CamelBinaryBuildRefusal -Claimed 'Release' -Installed 'RelWithDebInfo' -Tag latest `
    -HeaderLine '[camel-remote] build configuration: Release (-Build release)'
Check 'a header that says Release over a RelWithDebInfo install is refused' ($refusal -ne '') $refusal
Check 'the refusal names the header line, the stamp file and both builds' `
    ($refusal.Contains('build configuration: Release (-Build release)') -and $refusal.Contains('out/latest/build-info.json') -and
        $refusal.Contains('RelWithDebInfo') -and $refusal.Contains('Release')) $refusal
Check 'and says what to do instead of leaving it at a refusal' ($refusal.Contains('-NoBuild')) $refusal
Check 'the same configuration on both lines is a reading, not a refusal' `
    ((Get-CamelBinaryBuildRefusal -Claimed 'Release' -Installed 'Release' -Tag latest -HeaderLine 'x') -eq '') ''
Check 'a run with no claim, or with no stamp to read, is not refused either' `
    ((Get-CamelBinaryBuildRefusal -Claimed '' -Installed 'Release') -eq '' -and
        (Get-CamelBinaryBuildRefusal -Claimed 'Release' -Installed '') -eq '') ''

# --- the build's width is not the plan's -------------------------------------
# A build used to be capped by the width its run asked for, and a bisect step reads at `-Jobs 1`: the
# whole tree then compiled one file at a time. The width is the build's own number now -- `-BuildJobs`
# when named, the fixed ten otherwise -- so the two things this asserts are that `-Jobs` decides
# nothing here and that a named width is the width used.
Check 'a build at -Jobs 1 builds at the fixed width, not at 1' `
    ((Get-CamelBuildJobs -BuildJobs 0) -eq 10) (Get-CamelBuildJobs -BuildJobs 0)
Check '-BuildJobs names the width the build runs at' ((Get-CamelBuildJobs -BuildJobs 6) -eq 6) (Get-CamelBuildJobs -BuildJobs 6)
Check '-BuildJobs 0 is the fixed ten, whatever the plan''s width is' `
    ((Get-CamelBuildJobs -BuildJobs 0) -eq (Get-CamelBuildJobs)) (Get-CamelBuildJobs -BuildJobs 0)
Check 'a width below one is not a width: the fixed ten is used' `
    ((Get-CamelBuildJobs -BuildJobs -4) -eq 10) (Get-CamelBuildJobs -BuildJobs -4)
# The cap is gone, not merely bypassed: the line that printed "it runs at that width" is what a reader
# of an old log looks for, and its presence would say the two numbers are one again.
Check 'the tool no longer caps the build by the run''s -Jobs' `
    (-not ($toolText -match 'it runs at that width')) ''
Check 'the build''s width comes from -BuildJobs and not from the plan''s -Jobs' `
    ($toolText -match 'requested_build_jobs=\$BuildJobs') ''
Check 'and it says which of the two numbers decided' `
    ($toolText -match 'the width -BuildJobs names') ''

# --- -Clean removes the build directory of the slot the checkout's last run used ------------------
$regFile = Join-Path $scratch 'clean-registry.jsonl'
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
@(
    '{"runId":"1-a","worktree":"lane-a","slots":"2/1"}',
    '{"runId":"2-b","worktree":"lane-b","slots":"1/2"}',
    '{"runId":"3-a","worktree":"lane-a"}',
    'not json',
    '{"runId":"4-c","worktree":"lane-c","slots":"none/1"}'
) | Set-Content -LiteralPath $regFile -Encoding utf8
Check '-Clean names the slot its worktree''s last run took' ((Get-CamelLastBuildSlot -RegistryPath $regFile -Worktree 'lane-a') -eq 2)
Check 'another worktree''s slot is its own' ((Get-CamelLastBuildSlot -RegistryPath $regFile -Worktree 'lane-b') -eq 1)
Check 'a run that never held a build slot names none' ($null -eq (Get-CamelLastBuildSlot -RegistryPath $regFile -Worktree 'lane-c'))
Check 'an unknown worktree names none' ($null -eq (Get-CamelLastBuildSlot -RegistryPath $regFile -Worktree 'nobody'))
Check 'a missing registry names none' ($null -eq (Get-CamelLastBuildSlot -RegistryPath (Join-Path $scratch 'absent.jsonl') -Worktree 'lane-a'))
Check '-Clean removes that slot''s build/ only, under the slot lock, and prints which directory and how large' `
    (($toolText -match '\.slots/build-`\$slot_n/build') -and ($toolText -match 'flock -n 9') -and ($toolText -match 'removed build directory'))

# --- the host cold-data entry: list by default, move only when asked, target from the settings -----
$coldList = '/host/camel-work/cleanup-lists/cold.txt'
$coldCand = '/host/camel-work/cleanup-lists/cold.candidates.txt'
$coldTarget = '/host/cold-store'
Check 'with none of the entry switches the cold entry is not this action' ((Get-CamelHostCleanupPlan).Kind -eq '')
$coldPlanList = Get-CamelHostCleanupPlan -List $coldList
Check 'a list without -HostCleanupMove is a list-only entry' ($coldPlanList.Kind -eq 'list' -and $coldPlanList.Problem -eq '' -and $coldPlanList.Target -eq '')
Check 'and its words judge the list as a move list and pass no target' ((Get-CamelHostCleanupArgs -Kind $coldPlanList.Kind -List $coldPlanList.List -Target $coldPlanList.Target) -eq "--move --list '$coldList'")
$coldPlanMoveNoTarget = Get-CamelHostCleanupPlan -List $coldList -Move $true
Check '-HostCleanupMove with no coldMoveTarget in the settings is refused, naming the key and the local file' ($coldPlanMoveNoTarget.Problem -like '*coldMoveTarget*' -and $coldPlanMoveNoTarget.Problem -like '*camel-gate.local.json*' -and $coldPlanMoveNoTarget.Kind -eq '')
$coldPlanMove = Get-CamelHostCleanupPlan -List $coldList -Move $true -ColdMoveTarget $coldTarget
Check '-HostCleanupMove with a target is a move into that target' ($coldPlanMove.Kind -eq 'move' -and $coldPlanMove.Target -eq $coldTarget -and $coldPlanMove.Problem -eq '')
Check 'and its words are --move --target <target> <list>' ((Get-CamelHostCleanupArgs -Kind $coldPlanMove.Kind -List $coldPlanMove.List -Target $coldPlanMove.Target) -eq "--move --target '$coldTarget' '$coldList'")
Check 'a list with the target set is still only a list, and passes the target for the host to check' `
    ((($coldPlanListWithTarget = Get-CamelHostCleanupPlan -List $coldList -ColdMoveTarget $coldTarget).Kind -eq 'list') -and ($coldPlanListWithTarget.Target -eq $coldTarget) `
        -and ((Get-CamelHostCleanupArgs -Kind 'list' -List $coldList -Target $coldTarget) -eq "--move --list --target '$coldTarget' '$coldList'"))
$coldPlanCand = Get-CamelHostCleanupPlan -Candidates $coldCand
Check '-HostCleanupCandidates scans and writes one list, moving nothing' ($coldPlanCand.Kind -eq 'candidates' -and $coldPlanCand.Problem -eq '' -and ((Get-CamelHostCleanupArgs -Kind 'candidates' -Candidates $coldCand) -eq "--candidates --days 3 --out '$coldCand'"))
Check 'a relative host list is refused as a host path' ((Get-CamelHostCleanupPlan -List 'camel-work/list.txt').Problem -like '*absolute path on the host*')
Check 'a relative coldMoveTarget is refused' ((Get-CamelHostCleanupPlan -List $coldList -Move $true -ColdMoveTarget 'cold-store').Problem -like '*absolute path on the host*')
Check 'a quote in the list path is refused before it can leave the quoting' ((Get-CamelHostCleanupPlan -List "/host/a'b.txt" -Move $true -ColdMoveTarget $coldTarget).Problem -like '*quote*')
Check '-HostCleanupList and -HostCleanupCandidates together are refused' ((Get-CamelHostCleanupPlan -List $coldList -Candidates $coldCand).Problem -like '*cannot be given together*')
Check '-HostCleanupMove without -HostCleanupList is refused' ((Get-CamelHostCleanupPlan -Move $true -ColdMoveTarget $coldTarget).Problem -like '*-HostCleanupList*')
Check 'camel-remote takes the three entry switches' ($toolText -match '\[string\]\$HostCleanupList' -and $toolText -match '\[switch\]\$HostCleanupMove' -and $toolText -match '\[string\]\$HostCleanupCandidates')
Check 'camel-remote runs the entry through the plan helper and passes the host script''s own exit code' `
    ($toolText -match 'Get-CamelHostCleanupPlan' -and $toolText -match 'Get-CamelHostCleanupArgs' -and $toolText -match 'host-cleanup-list\.sh' -and $toolText -match 'exit \$coldCode')
Check 'the entry passes the target from the machine-local settings, not a repository value' ($toolText -match 'cfg\.coldMoveTarget')
$gateConfigText = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'camel-gate-config.ps1')
$gateExampleText = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'camel-gate.example.json')
$gateReadmeText = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'README.md')
Check 'the settings know coldMoveTarget, defaulting empty (a move is refused, a list still lists)' ($gateConfigText -match "coldMoveTarget\s*=\s*''")
Check 'the example and the README name coldMoveTarget' ($gateExampleText -match '"coldMoveTarget"' -and $gateReadmeText -match 'coldMoveTarget')
Check 'the README documents the cold entry and its default list-only behavior' ($gateReadmeText -match '-HostCleanupCandidates' -and $gateReadmeText -match '-HostCleanupList' -and $gateReadmeText -match '-HostCleanupMove')
# The refusal paths run the tool itself against a scratch tree whose settings name a host and dummy
# ssh/scp programs: every one of these refusals happens before anything is sent anywhere.
$coldSettings = Join-Path $scratch 'cold-settings.json'
Set-Content -LiteralPath $coldSettings -Value (@{ sshHost = '127.0.0.1'; stateDir = $scratch; sshExe = (Join-Path $scratch 'no-ssh.exe'); scpExe = (Join-Path $scratch 'no-scp.exe') } | ConvertTo-Json -Compress) -Encoding utf8
function Invoke-ColdRun {
    param([string[]]$Extra)
    $ErrorActionPreference = 'Continue'
    $lines = & $script:psExe -NoProfile -File (Join-Path $PSScriptRoot 'camel-remote.ps1') -Path $cfgTree -LocalConfig $coldSettings @Extra 2>&1
    [pscustomobject]@{ Text = (@($lines) -join "`n"); Code = $LASTEXITCODE }
}
$coldGuard = Invoke-ColdRun @('-HostCleanupList', $coldList, '-DryRun')
Check 'the cold entry is an action of its own: -DryRun beside it is refused' ($coldGuard.Code -eq 2 -and $coldGuard.Text -like '*action of its own*' -and $coldGuard.Text -like '*-DryRun*') "$($coldGuard.Code) $($coldGuard.Text)"
$coldMoveNoList = Invoke-ColdRun @('-HostCleanupMove')
Check '-HostCleanupMove alone is refused before any host is reached' ($coldMoveNoList.Code -eq 2 -and $coldMoveNoList.Text -like '*-HostCleanupList*') "$($coldMoveNoList.Code) $($coldMoveNoList.Text)"
$coldMoveNoTarget = Invoke-ColdRun @('-HostCleanupList', $coldList, '-HostCleanupMove')
Check 'a move with no coldMoveTarget in the settings is refused before any host is reached' ($coldMoveNoTarget.Code -eq 2 -and $coldMoveNoTarget.Text -like '*coldMoveTarget*' -and $coldMoveNoTarget.Text -like '*camel-gate.local.json*') "$($coldMoveNoTarget.Code) $($coldMoveNoTarget.Text)"

# --- result ------------------------------------------------------------------
Write-Host ''
if (-not $Keep) { Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue }
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0