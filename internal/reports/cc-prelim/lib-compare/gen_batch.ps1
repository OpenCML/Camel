# Generates the batching-vs-per-example-loop measurement program:
# N = 1024 examples of 8 features, w: f32[8,8] captured by `with`, per-row result = sum(relu(x @ w)).
$out = 'D:\Temp\cc-eval\lib-compare'
$n = 1024
$f = 8
$reps = 10

$seed = 424242
function NextV {
    $script:seed = ($script:seed * 1103515245 + 12345) % 2147483648
    $u = $script:seed / 2147483648.0
    return 2.0 * $u - 1.0
}
$fmt = { param($v) [string]::Format([cultureinfo]::InvariantCulture, '{0:F6}', $v) }

$wRows = New-Object System.Collections.Generic.List[string]
for ($r = 0; $r -lt $f; $r++) {
    $cells = New-Object System.Collections.Generic.List[string]
    for ($c = 0; $c -lt $f; $c++) { $cells.Add((& $fmt (0.5 * (NextV)))) }
    $wRows.Add('[' + ($cells -join ', ') + ']')
}
$wLit = '[' + ($wRows -join ', ') + '] as f32[' + $f + ', ' + $f + ']'

$xRows = New-Object System.Collections.Generic.List[string]
for ($i = 0; $i -lt $n; $i++) {
    $cells = New-Object System.Collections.Generic.List[string]
    for ($c = 0; $c -lt $f; $c++) { $cells.Add((& $fmt (NextV))) }
    $xRows.Add('[' + ($cells -join ', ') + ']')
}
$xLit = '[' + ($xRows -join ', ') + '] as f32[' + $n + ', ' + $f + ']'

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('// Measurement: the same batch of N=1024 examples once (whole-batch tensor work) against a')
[void]$sb.AppendLine('// `for`-style loop that calls the one-example function 1024 times. The weights are a')
[void]$sb.AppendLine('// module-level value, so every function reads them from where they are written and the batch')
[void]$sb.AppendLine('// call is made once over the whole batch.')
[void]$sb.AppendLine('// The timed loop accumulates a scalar (it does not materialise the 1024 results: building the')
[void]$sb.AppendLine('// array by appends is a data-structure cost the loop is not about); a second, untimed loop')
[void]$sb.AppendLine('// materialises them once so the elementwise comparison can be made.')
[void]$sb.AppendLine('import { abs, matmul, max, relu, sum, take } from tensor')
[void]$sb.AppendLine('import { timed } from time')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('let w: f32[' + $f + ', ' + $f + '] = ' + $wLit)
[void]$sb.AppendLine('')
[void]$sb.AppendLine('func one_row(xr: f32[...]) => f32 {')
[void]$sb.AppendLine('    return sum(relu(matmul(xr, w)))')
[void]$sb.AppendLine('}')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('func batch_rows(x: f32[...]) => f32[...] {')
[void]$sb.AppendLine('    return sum<1>(relu(matmul(x, w)))')
[void]$sb.AppendLine('}')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('// The timed legs: one whole-batch call, and 1024 one-example calls.')
[void]$sb.AppendLine('func batch_total(x: f32[...]) => f32 {')
[void]$sb.AppendLine('    return sum(batch_rows(x))')
[void]$sb.AppendLine('}')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('func loop_total(x: f32[...]) => f32 {')
[void]$sb.AppendLine('    return loop acc = f32(0.0) for i in 0..' + $n + ' do acc + one_row(take(x, [i]))')
[void]$sb.AppendLine('}')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('// The untimed leg that materialises the per-example results, for the elementwise comparison.')
[void]$sb.AppendLine('func loop_rows(x: f32[...]) => f32[...] {')
[void]$sb.AppendLine('    return loop acc = [] for i in 0..' + $n + ' do acc->append<one_row(take(x, [i]))>')
[void]$sb.AppendLine('}')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('func main() sync {')
[void]$sb.AppendLine('    let x = ' + $xLit)
[void]$sb.AppendLine('    let w = ' + $wLit)
[void]$sb.AppendLine('    // One untimed call of each leg (graph build, machine code, first-touch pages).')
[void]$sb.AppendLine('    let bt0 = batch_total(x)')
[void]$sb.AppendLine('    let lt0 = loop_total(x)')
[void]$sb.AppendLine('    `BATCH_TOTAL {:.9e} LOOP_TOTAL {:.9e}`->format<bt0, lt0>->println')
[void]$sb.AppendLine('')
for ($r = 1; $r -le $reps; $r++) {
    [void]$sb.AppendLine(('    let (bv{0}, bn{0}) = timed(batch_total, x)' -f $r))
    [void]$sb.AppendLine(('    `BATCH_NS {0} {{:.9e}} {{}}`->format<bv{0}, bn{0}>->println' -f $r))
}
[void]$sb.AppendLine('')
for ($r = 1; $r -le $reps; $r++) {
    [void]$sb.AppendLine(('    let (lv{0}, ln{0}) = timed(loop_total, x)' -f $r))
    [void]$sb.AppendLine(('    `LOOP_NS {0} {{:.9e}} {{}}`->format<lv{0}, ln{0}>->println' -f $r))
}
[void]$sb.AppendLine('')
[void]$sb.AppendLine('    // Elementwise: the batch gives the per-row sums, the loop gives one scalar per row.')
[void]$sb.AppendLine('    let br = batch_rows(x)')
[void]$sb.AppendLine('    let lr = loop_rows(x)')
[void]$sb.AppendLine('    let d = max(abs(br - lr))')
[void]$sb.AppendLine('    `CONSISTENCY max_abs_diff={:.9e}`->format<d>->println')
[void]$sb.AppendLine('    `CONSISTENCY batch_sum={:.9e} loop_sum={:.9e}`->format<sum(br), sum(lr)>->println')
[void]$sb.AppendLine('}')
Set-Content -Path (Join-Path $out 'batch.cml') -Value $sb.ToString() -Encoding utf8
'  wrote batch.cml'
