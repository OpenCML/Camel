# Generates the two autodiff measurement programs: f(x) = sum(x*x) over f32[1024].
# Same body twice; the second one carries `#jit` on the measured forward function.
$out = 'D:\Temp\cc-eval\lib-compare'
$n = 1024
$reps = 10

# Deterministic pseudo-random input in [-1, 1).
$seed = 20261203
$vals = New-Object System.Collections.Generic.List[string]
for ($i = 0; $i -lt $n; $i++) {
    $seed = ($seed * 1103515245 + 12345) % 2147483648
    $u = $seed / 2147483648.0
    $v = 2.0 * $u - 1.0
    $vals.Add([string]::Format([cultureinfo]::InvariantCulture, '{0:F8}', $v))
}
$literal = '[' + ($vals -join ', ') + '] as f32[' + $n + ']'

$coords = @(0, 137, 271, 409, 512, 683, 811, 997)
$literal64 = '[' + ($vals -join ', ') + '] as float[' + $n + ']'
$evec = @{}
foreach ($c in $coords) {
    $parts = New-Object System.Collections.Generic.List[string]
    for ($i = 0; $i -lt $n; $i++) {
        if ($i -eq $c) { $parts.Add('1.0') } else { $parts.Add('0.0') }
    }
    $evec[$c] = '[' + ($parts -join ', ') + '] as float[' + $n + ']'
}

function Body([bool]$jit) {
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.AppendLine('// Measurement: forward and gradient time of f(x) = sum(x*x), f32[1024].')
    [void]$sb.AppendLine('// The differentiated value is the first `with` parameter (design principles 9.9), so `loss` holds')
    [void]$sb.AppendLine('// it there and the call sites bind it; `fwd` is the same arithmetic with an ordinary parameter,')
    [void]$sb.AppendLine('// for the forward leg. `gsum` is one clockable call: the gradient, then a 1024-element reduce.')
    [void]$sb.AppendLine('import { sum, one_hot } from tensor')
    [void]$sb.AppendLine('import { timed } from time')
    [void]$sb.AppendLine('import { with_grad } from autodiff')
    [void]$sb.AppendLine('import { abs, max } from math')
    [void]$sb.AppendLine('import rulesets.jvp')
    [void]$sb.AppendLine('')
    if ($jit) {
        [void]$sb.AppendLine('#jit')
    }
    [void]$sb.AppendLine('with <w: f32[...]>')
    [void]$sb.AppendLine('func loss() => f32 {')
    [void]$sb.AppendLine('    return sum(w * w)')
    [void]$sb.AppendLine('}')
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('func gsum(x: f32[...]) => f32 {')
    [void]$sb.AppendLine('    let (_v, g) = with_grad(loss)<x>()')
    [void]$sb.AppendLine('    return sum(g)')
    [void]$sb.AppendLine('}')
    [void]$sb.AppendLine('')
    if ($jit) {
        [void]$sb.AppendLine('#jit')
    }
    [void]$sb.AppendLine('func fwd(x: f32[...]) => f32 {')
    [void]$sb.AppendLine('    return sum(x * x)')
    [void]$sb.AppendLine('}')
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('// The f64 twin the residual check uses (the timing legs above stay f32).')
    [void]$sb.AppendLine('with <w: float[...]>')
    [void]$sb.AppendLine('func lossd() => float {')
    [void]$sb.AppendLine('    return sum(w * w)')
    [void]$sb.AppendLine('}')
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('func fwdd(x: float[...]) => float {')
    [void]$sb.AppendLine('    return sum(x * x)')
    [void]$sb.AppendLine('}')
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('func main() sync {')
    [void]$sb.AppendLine('    let x = ' + $literal)
    [void]$sb.AppendLine('    // One untimed call of each leg: the graphs are built and the machine code is made here.')
    [void]$sb.AppendLine('    let fv = fwd(x)')
    [void]$sb.AppendLine('    let gv = gsum(x)')
    [void]$sb.AppendLine('    let (_vv, gr0) = with_grad(loss)<x>()')
    [void]$sb.AppendLine('    `AD fval={:.12e} gsum={:.12e}`->format<fv, gv>->println')
    [void]$sb.AppendLine('')
    for ($r = 1; $r -le $reps; $r++) {
        [void]$sb.AppendLine(('    let (fy{0}, ft{0}) = timed(fwd, x)' -f $r))
        [void]$sb.AppendLine(('    `FWD_NS {0} {{}} {{}}`->format<fy{0}, ft{0}>->println' -f $r))
    }
    [void]$sb.AppendLine('')
    for ($r = 1; $r -le $reps; $r++) {
        [void]$sb.AppendLine(('    let (gy{0}, gt{0}) = timed(gsum, x)' -f $r))
        [void]$sb.AppendLine(('    `GRAD_NS {0} {{}} {{}}`->format<gy{0}, gt{0}>->println' -f $r))
    }
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('    // The gradient against a central difference of the same forward function.')
    [void]$sb.AppendLine('    let h = f32(0.001)')
    [void]$sb.AppendLine('    let ih = float(h)')
    [void]$sb.AppendLine('    var worst = 0.0')
    foreach ($c in $coords) {
        [void]$sb.AppendLine(('    let e{0} = one_hot([{0}], {1})' -f $c, $n))
        [void]$sb.AppendLine(('    let num{0} = (float(fwd(x + e{0} * h)) - float(fwd(x - e{0} * h))) / (2.0 * ih)' -f $c))
        [void]$sb.AppendLine(('    let ana{0} = float(sum(gr0 * e{0}))' -f $c))
        [void]$sb.AppendLine(('    `RESID_COORD {0} {{:.9e}} {{:.9e}}`->format<num{0}, ana{0}>->println' -f $c))
        [void]$sb.AppendLine(('    worst = max(worst, abs(num{0} - ana{0}))' -f $c))
    }
    [void]$sb.AppendLine('    `RESID {:.9e}`->format<worst>->println')
    [void]$sb.AppendLine('')
    [void]$sb.AppendLine('    // The same check in f64: the f32 leg residual above is dominated by f32 rounding in the')
    [void]$sb.AppendLine('    // finite difference (a sum near 3.3e2 carries ~1e-5 of it, and the step is 2e-3), so it')
    [void]$sb.AppendLine('    // measures the arithmetic, not the derivative. In f64 a central difference of a quadratic')
    [void]$sb.AppendLine('    // is exact up to rounding, so what is left is the derivative itself.')
    [void]$sb.AppendLine('    let xd = ' + $literal64)
    [void]$sb.AppendLine('    let hd = 1.0e-6')
    [void]$sb.AppendLine('    let (_vd, grd) = with_grad(lossd)<xd>()')
    [void]$sb.AppendLine('    var worstd = 0.0')
    foreach ($c in $coords) {
        [void]$sb.AppendLine(('    let ed{0} = ' -f $c) + $evec[$c])
        [void]$sb.AppendLine(('    let numd{0} = (fwdd(xd + ed{0} * hd) - fwdd(xd - ed{0} * hd)) / (2.0 * hd)' -f $c))
        [void]$sb.AppendLine(('    let anad{0} = sum(grd * ed{0})' -f $c))
        [void]$sb.AppendLine(('    `RESID_F64_COORD {0} {{:.9e}} {{:.9e}}`->format<numd{0}, anad{0}>->println' -f $c))
        [void]$sb.AppendLine(('    worstd = max(worstd, abs(numd{0} - anad{0}))' -f $c))
    }
    [void]$sb.AppendLine('    `RESID_F64 {:.9e}`->format<worstd>->println')
    [void]$sb.AppendLine('}')
    return $sb.ToString()
}

Set-Content -Path (Join-Path $out 'ad_fvm.cml') -Value (Body $false) -Encoding utf8
Set-Content -Path (Join-Path $out 'ad_jit.cml') -Value (Body $true) -Encoding utf8
'  wrote ad_fvm.cml and ad_jit.cml'
