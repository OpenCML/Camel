// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Eighteen seconds at 120 beats a minute, a pure function of time.
//
// The type is the picture: a statement is cut to the width that fills its box. Between the statements one
// program, scaled dot-product attention, is read line by line, taken apart into what waits for what, and run.
// Every cell drawn in the run is a number computed here from the same six lines.
const LENGTH = 18, BEAT = 0.5;
const INK = '#0b0b0c', BONE = '#f2eee4', AMBER = '#ffb300', DIM = '#8d887e', FAINT = '#2b2a29';
const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x));
const mix = (a, b, x) => a + (b - a) * x;
const ramp = (t, a, b) => clamp((t - a) / (b - a));
const out = (x) => (x >= 1 ? 1 : 1 - Math.pow(2, -10 * x));
const inout = (x) => (x < 0.5 ? 16 * x ** 5 : 1 - Math.pow(-2 * x + 2, 5) / 2);
const rgba = (hex, a) => `rgba(${[1, 3, 5].map((i) => parseInt(hex.substr(i, 2), 16)).join(',')},${a})`;

const SOURCE = [
    'with <m: Attention>',
    'func attention(x: Tensor) => Tensor {',
    '    let q = x @ m.wq',
    '    let k = x @ m.wk',
    '    let v = x @ m.wv',
    '    let score = q @ transpose(k) / m.scale',
    '    return softmax(score) @ v',
    '}',
];
const KEYWORD = /^(with|func|let|return)$/;

// ---- the computation ----

const WORDS = ['the', 'camel', 'carries', 'its', 'own', 'water'], N = WORDS.length, D = 16;
const RUN = (() => {
    let seed = 20;
    const uniform = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
    const normal = () => Math.sqrt(-2 * Math.log(uniform())) * Math.cos(2 * Math.PI * uniform());
    const random = (r, c, s) => Array.from({ length: r }, () => Array.from({ length: c }, () => normal() * s));
    const mul = (a, b) => a.map((row) => b[0].map((_, j) => row.reduce((s, v, k) => s + v * b[k][j], 0)));
    const x = random(N, D, 1), wq = random(D, D, 0.42), wk = random(D, D, 0.42), wv = random(D, D, 0.25);
    const q = mul(x, wq), k = mul(x, wk), v = mul(x, wv), kt = k[0].map((_, j) => k.map((r) => r[j]));
    const dot = mul(q, kt), scaled = dot.map((r) => r.map((e) => e / Math.sqrt(D)));
    const soft = scaled.map((r) => { const e = r.map(Math.exp), s = e.reduce((a, b) => a + b); return e.map((n) => n / s); });
    return { x, wq, wk, wv, q, k, v, kt, dot, scaled, soft, out: mul(soft, v) };
})();

// name: value, centre, cell size, the beat it starts on, and the word of the program it is (line, column, length)
const T0 = 8;
const NODES = {
    x: [RUN.x, 0, 0, 1, 0, [1, 15, 1], 'x'],
    wq: [RUN.wq, 15, -17, 0.5, 0, null, 'm.wq'], wk: [RUN.wk, 15, 0, 0.5, 0, null, 'm.wk'], wv: [RUN.wv, 15, 17, 0.5, 0, null, 'm.wv'],
    q: [RUN.q, 31, -17, 1, 1, [2, 8, 1], 'q'], k: [RUN.k, 31, 0, 1, 1, [3, 8, 1], 'k'], v: [RUN.v, 31, 17, 1, 1, [4, 8, 1], 'v'],
    kt: [RUN.kt, 46, 4, 1, 3, [5, 20, 9], 'transpose'],
    dot: [RUN.dot, 61, -13, 2, 4, [5, 18, 1], '@'], scaled: [RUN.scaled, 78, -13, 2, 6, [5, 33, 1], '/'],
    soft: [RUN.soft, 95, -13, 2, 7, [6, 11, 7], 'softmax'], out: [RUN.out, 114, 6, 1, 9, [6, 26, 1], '@'],
};
const FLOW = [
    ['x', 'wq'], ['x', 'wk'], ['x', 'wv'], ['wq', 'q'], ['wk', 'k'], ['wv', 'v'], ['k', 'kt'], ['q', 'dot'], ['kt', 'dot'],
    ['dot', 'scaled'], ['scaled', 'soft'], ['soft', 'out'], ['v', 'out'],
];
const start = (n) => T0 + NODES[n][4] * BEAT, size = (n) => { const [m, , , c] = NODES[n]; return [m[0].length * c, m.length * c]; };
const PEAK = Object.fromEntries(Object.entries(NODES).map(([n, [m]]) => [n, Math.max(...m.flat().map(Math.abs))]));

// ---- type ----

const WIDTHS = [25, 40, 60, 80, 100, 125, 151], CAP = 0.711, TRACK = 0.022;
let c, glow; // the ink canvas, and the light that is added to it
const measured = new Map();
function measure(s, font) {
    const key = font + s;
    if (!measured.has(key)) { c.font = `100px ${font}`; c.letterSpacing = `${100 * TRACK}px`; measured.set(key, c.measureText(s).width / 100 - TRACK); c.letterSpacing = '0px'; }
    return measured.get(key);
}
// the word s filling the box exactly, in the cut that needs the least stretching
function fill(s, x, y, w, h, color, { g = c } = {}) {
    if (w < 2 || h < 2) return;
    const em = h / CAP;
    let best = null;
    for (const v of WIDTHS) {
        const k = w / (measure(s, `flex-${v}`) * em);
        if (!best || Math.abs(Math.log(k)) < Math.abs(Math.log(best[1]))) best = [v, k];
    }
    g.save();
    g.translate(x, y + h);
    g.scale(best[1], 1);
    g.font = `${em}px flex-${best[0]}`;
    g.letterSpacing = `${em * TRACK}px`;
    g.fillStyle = color;
    g.fillText(s, 0, 0);
    g.letterSpacing = '0px';
    g.restore();
}
// a statement arriving on the beat: it opens from a sliver to its full height
function slam(s, x, y, w, h, t, at, color, from = 'bottom') {
    if (t < at) return;
    const e = out(ramp(t, at, at + 0.32)), hh = h * mix(0.06, 1, e);
    fill(s, x, from === 'bottom' ? y + h - hh : y, w, hh, color);
}
function text(s, x, y, px, color, font = 'mono', align = 'left', g = c) {
    g.font = `${px}px ${font}`;
    g.textAlign = align;
    g.fillStyle = color;
    g.fillText(s, x, y);
    g.textAlign = 'left';
}
function line(x0, y0, x1, y1, color, w = 1.5, g = c) {
    g.strokeStyle = color;
    g.lineWidth = w;
    g.beginPath();
    g.moveTo(x0, y0);
    g.lineTo(x1, y1);
    g.stroke();
}
const ADV = 0.5859; // the advance of the code face, in ems
// a line of code; color(word, column) may return null to leave a word out
function code(s, x, y, px, color) {
    for (const m of s.matchAll(/\S+?(?=[.:(){}<>\s]|$)|[.:(){}<>]/g)) {
        const col = color(m[0], m.index);
        if (col) text(m[0], x + m.index * ADV * px, y, px, col, KEYWORD.test(m[0]) ? 'mono-bold' : 'mono');
    }
}
const ground = (color) => { c.fillStyle = color; c.fillRect(-60, -60, 2040, 1200); };

// ---- 1: one line, then the next ----

function lines(t) {
    ground(INK);
    const at = Math.min(7, Math.floor(t / 0.25)), since = t - at * 0.25, px = 88, pitch = 150;
    const scroll = mix(at - 1, at, at ? out(ramp(since, 0, 0.16)) : 1), y0 = 372 - scroll * pitch;
    c.fillStyle = AMBER;
    c.fillRect(0, 372 - 104, 1920, pitch);
    for (let i = -3; i < SOURCE.length + 5; i++) {
        const y = y0 + i * pitch, on = Math.abs(y - 372) < 75;
        if (y < -60 || y > 860) continue;
        line(0, y + 46, 1920, y + 46, on ? 'rgba(0,0,0,0)' : FAINT);
        if (i >= 0 && i < SOURCE.length) {
            text(String(i + 1).padStart(2, '0'), 64, y, 34, on ? INK : i < at ? '#4b4844' : DIM);
            code(SOURCE[i], 190, y, px, () => (on ? INK : i < at ? '#4b4844' : BONE));
            if (!on && i > at && SOURCE[i].length < 34) text('waiting', 1856, y, 30, DIM, 'mono', 'right');
        }
    }
    c.fillStyle = INK;
    c.fillRect(0, 716, 1920, 400);
    line(0, 716, 1920, 716, BONE, 3);
    const s = t < 1 ? 'ONE LINE.' : 'THEN THE NEXT.';
    slam(s, 56, 768, 1808, 256, t, t < 1 ? 0 : 1, BONE);
}

// ---- 2: the mathematics ----

let formula = 0.75;
function mathematics(t) {
    ground(BONE);
    const e = out(ramp(t, 2, 2.5)), y = 300, px = 142, width = (v, size) => { c.font = `${size}px serif`; return c.measureText(v).width; };
    // set from left to right, each piece where the last one ended
    c.save();
    c.translate(56, 300);
    c.scale(formula, formula);
    c.translate(0, -300);
    let x = (1 - e) * 120;
    const boxes = [], set = (v, size = px, dy = 0) => { text(v, x, y + dy, size, INK, 'serif'); const at = x; x += width(v, size); return [at, x]; };
    set('Attention');
    set('(', px * 1.1);
    for (const [v, then] of [['Q', ', '], ['K', ', '], ['V', '']]) { boxes.push(set(v)); set(then); }
    set(')', px * 1.1);
    x += 34;
    c.fillStyle = INK;
    c.fillRect(x, y - 58, 66, 7);
    c.fillRect(x, y - 34, 66, 7);
    x += 100;
    set('softmax', px * 0.86);
    set('(', px * 1.75, 22);
    const over = 196;
    text('QK', x + 18, y - 62, 104, INK, 'serif');
    text('T', x + 20 + width('QK', 104), y - 104, 52, INK, 'serif');
    c.fillRect(x, y - 38, over, 5);
    text('√', x + 40, y + 68, 100, INK, 'serif');
    c.fillRect(x + 40 + width('√', 100) - 6, y - 12, 66, 5);
    text('d', x + 42 + width('√', 100), y + 66, 88, INK, 'serif');
    x += over;
    set(')', px * 1.75, 22);
    boxes.push(set('V'));
    formula = 1808 / (x - (1 - e) * 120); // it fills the measure like everything else
    c.globalCompositeOperation = 'multiply';
    c.fillStyle = AMBER;
    boxes.slice(0, 3).forEach(([x0, x1], i) => { const g = out(ramp(t, 2.5, 2.8)); c.fillRect(x0 - 6, y - 124 + 168 * (1 - g), x1 - x0 + 12, 168 * g); });
    c.globalCompositeOperation = 'source-over';
    if (t > 2.6) text('three inputs. nothing says which comes first.', boxes[0][0] - 4, y + 104, 36, INK, 'mono');
    c.restore();
    slam('THE MATH', 56, 508, 1808, 238, t, 2, INK);
    slam('NEVER ASKED FOR THAT.', 56, 788, 1808, 238, t, 2.5, INK);
}

// ---- 3: what does not wait ----

const PAGE = { x: 116, y: 118, px: 56, pitch: 74 };
const cell = (l, col) => [PAGE.x + col * ADV * PAGE.px, PAGE.y + l * PAGE.pitch];
function together(t) {
    ground(INK);
    const hit = t >= 4.5, e = out(ramp(t, 4.5, 4.8));
    SOURCE.forEach((s, l) => {
        const own = l >= 2 && l <= 4, [x, y] = cell(l, 0);
        if (own && hit) {
            c.fillStyle = AMBER;
            c.fillRect(0, y - 53, 1920 * e, PAGE.pitch);
            if (t > 4.6) text('needs x and m', 1864, y - 2, 30, INK, 'mono', 'right');
        }
        text(String(l + 1).padStart(2, '0'), 40, y, 26, own && hit ? INK : '#4b4844');
        const later = { 5: 'needs q, k and m', 6: 'needs score and v' }[l];
        if (later && t > 4.75) text(later, 1864, y - 2, 30, '#8d887e', 'mono', 'right');
        code(s, x, y, PAGE.px, () => (own && hit ? INK : hit ? '#5d5953' : BONE));
    });
    line(0, 716, 1920, 716, BONE, 3);
    if (t < 5) slam('THESE THREE', 56, 768, 1808, 256, t, 4, BONE);
    else slam('DON’T WAIT FOR EACH OTHER.', 56, 768, 1808, 256, t, 5, AMBER);
}

// ---- a camera over the plane of the graph ----

let view;
const KEYS = [ // time, seconds to arrive, centre x and y, units across, yaw, pitch
    [6, 0, 57, 1, 150, 0, 0], [8, 0.42, 6, 1, 52, 0.34, 0.16], [8.5, 0.45, 23, -0.5, 112, 0.2, 0.14], [9.5, 0.45, 41, 1, 60, -0.12, 0.22],
    [10, 0.42, 56, -10, 54, -0.3, 0.1], [11, 0.42, 74, -13.5, 50, -0.16, 0.08], [11.5, 0.42, 92, -14, 50, 0.14, 0.14], [12.5, 0.42, 106, -1, 58, 0.3, 0.16], [13, 0.8, 57, -1, 139, 0, 0],
];
function aim(t) {
    let at = KEYS[0].slice(2);
    for (const [k, d, ...to] of KEYS) if (t >= k) { const e = d ? inout(ramp(t, k - 0.0, k + d)) : 1; at = at.map((v, i) => mix(v, to[i], e)); }
    const [x, y, across, yaw, pitch] = at, drift = 0.012 * Math.sin(t * 1.3);
    view = { x, y, d: across * 1.5, k: 1920 * 1.5, cy: Math.cos(yaw + drift), sy: Math.sin(yaw + drift), cp: Math.cos(pitch), sp: Math.sin(pitch), mid: 400 };
    if (t >= 13) view.mid = mix(400, 530, inout(ramp(t, 13, 13.8)));
}
function project(x, y, z = 0) {
    const u = x - view.x, v = y - view.y, a = u * view.cy + z * view.sy, w = -u * view.sy + z * view.cy;
    const b = v * view.cp + w * view.sp, e = -v * view.sp + w * view.cp, k = view.k / Math.max(0.1, view.d - e);
    return [960 + a * k, view.mid + b * k, k];
}
function quad(x0, y0, x1, y1, color, z = 0, g = c) {
    g.beginPath();
    for (const [x, y] of [[x0, y0], [x1, y0], [x1, y1], [x0, y1]]) { const p = project(x, y, z); g.lineTo(p[0], p[1]); }
    g.closePath();
    g.fillStyle = color;
    g.fill();
}
// lettering lying in the plane, each letter by its own affine piece of the projection
function lay(s, x, y, em, color, font = 'mono') {
    c.font = `100px ${font}`;
    c.fillStyle = color;
    for (let i = 0; i < s.length; i++) {
        const u = x + i * ADV * em, [px, py] = project(u, y), [ax, ay] = project(u + em, y), [bx, by] = project(u, y + em);
        c.save();
        c.transform((ax - px) / 100, (ay - py) / 100, (bx - px) / 100, (by - py) / 100, px, py);
        c.fillText(s[i], 0, 0);
        c.restore();
    }
}
function wire(a, b) {
    const [wa] = size(a), [wb] = size(b), [, ax, ay] = NODES[a], [, bx, by] = NODES[b];
    const x0 = ax + wa / 2 + 0.6, x1 = bx - wb / 2 - 0.6, bend = Math.max(1.5, (x1 - x0) * 0.5);
    const low = a === 'v' ? 4 : 0;
    return (u) => {
        const n = 1 - u, k0 = n * n * n, k1 = 3 * n * n * u, k2 = 3 * n * u * u, k3 = u * u * u;
        return [k0 * x0 + k1 * (x0 + bend) + k2 * (x1 - bend) + k3 * x1, k0 * ay + k1 * (ay + low) + k2 * (by + low) + k3 * by];
    };
}
function stroke(path, from, to, color, width, g = c) {
    if (to <= from) return;
    g.beginPath();
    for (let i = 0, n = 36; i <= n; i++) { const p = project(...path(mix(from, to, i / n))); g.lineTo(p[0], p[1]); }
    g.strokeStyle = color;
    g.lineWidth = width;
    g.stroke();
}

// ---- 4 and 5: the graph, and its run ----

// how far the cell (i, j) of n has come at time t, 0 to 1, in the order the operation makes them
function made(n, i, j, t) {
    const at = start(n), [m] = NODES[n], r = m.length, w = m[0].length;
    const late = { q: j / w, k: j / w, v: j / w, kt: (i + j) / (r + w), dot: (i * w + j) / (r * w), scaled: 0.4 * ((i + j) / (r + w)), soft: i / r, out: j / w }[n] ?? 0;
    return ramp(t, at + late * (n === 'dot' ? 0.75 : 0.36), at + late * (n === 'dot' ? 0.75 : 0.36) + 0.12);
}
function graph(t) {
    ground(INK);
    aim(t);
    const drawn = (n) => (t >= 8 ? 1 : out(ramp(t, 6.5 + NODES[n][4] * 0.1, 7 + NODES[n][4] * 0.1)));
    // the plane is ruled every ten units
    c.lineWidth = 1;
    for (let i = -10; i <= 26; i++) stroke((u) => [i * 10, mix(-90, 90, u)], 0, 1, '#1b1b1c', 1);
    for (let i = -9; i <= 9; i++) stroke((u) => [mix(-100, 260, u), i * 10], 0, 1, '#1b1b1c', 1);

    for (const [a, b] of FLOW) {
        const path = wire(a, b), grown = t >= 8 ? 1 : out(ramp(t, 7 + NODES[a][4] * 0.07, 7.45 + NODES[a][4] * 0.07));
        const weight = NODES[b][5] === null || NODES[a][5] === null;
        // a value leaves when it is ready and gets there on the beat it is used
        const ready = weight ? T0 + (b[0] === 'w' ? 0.05 : 0.28) : start(a) + (a === 'dot' ? 0.86 : 0.42), use = weight ? ready + 0.24 : start(b);
        const head = inout(ramp(t, Math.min(ready, use - 0.16), use)), done = t > use;
        stroke(path, 0, grown, done ? '#a9895a' : '#5b5751', 2.5);
        const again = t > 13.05 ? ramp(t, 13.05 + NODES[a][4] * 0.075, 13.05 + Math.max(NODES[b][4], NODES[a][4] + 0.5) * 0.075) : 0;
        for (const h of [head, again]) if (h > 0 && h < 1) {
            stroke(path, Math.max(0, h - 0.3), h, AMBER, 7);
            stroke(path, Math.max(0, h - 0.3), h, AMBER, 9, glow);
        }
        // a value that has nothing to wait for is held at the door until its partner comes
        if (a === 'v' && t > start('v') + 0.5 && t < start('out')) { const p = project(...path(0.02)); glow.fillStyle = c.fillStyle = AMBER; for (const g of [c, glow]) { g.beginPath(); g.arc(p[0], p[1], 9 + 3 * Math.cos((t * Math.PI * 2) / BEAT), 0, 7); g.fill(); } }
    }

    for (const [n, [m, cx, cy, s, , , label]] of Object.entries(NODES)) {
        const [w, h] = size(n), x0 = cx - w / 2, y0 = cy - h / 2, d = drawn(n), weight = NODES[n][5] === null;
        if (d <= 0) continue;
        const own = n === 'x' || weight ? (t >= T0 ? 1 : 0) : 0;
        const active = !weight && t >= start(n) && t < start(n) + (n === 'dot' ? 0.95 : 0.5);
        for (let i = 0; i < m.length; i++) for (let j = 0; j < m[0].length; j++) {
            const p = own || made(n, i, j, t), v = m[i][j] / PEAK[n], x = x0 + j * s, y = y0 + i * s, wide = s === 2, open = 0.5 * s * (0.86 * d);
            const mx = x + s / 2, cy0 = y + s / 2, my = cy0 - (wide ? 0.18 : 0);
            quad(mx - open, cy0 - open, mx + open, cy0 + open, '#1f1e1e');
            if (p <= 0) continue;
            // the area of the mark is the size of the number; a hollow one is negative
            const r = open * (wide ? 0.72 : 1) * Math.sqrt(Math.abs(v)) * out(p), fresh = own ? 0 : 1 - ramp(t, start(n) + 0.3, start(n) + 1.4);
            const hot = weight ? '#6f6a61' : n === 'x' ? BONE : fresh > 0 ? `rgb(${[[242, 255], [238, 179], [228, 0]].map(([a, b]) => Math.round(mix(a, b, fresh))).join(',')})` : BONE;
            quad(mx - r, my - r, mx + r, my + r, hot);
            if (v < 0) quad(mx - r * 0.62, my - r * 0.62, mx + r * 0.62, my + r * 0.62, INK);
            if (p < 1) quad(mx - r, my - r, mx + r, my + r, AMBER, 0, glow);
        }
        const [, , k] = project(cx, cy), show = d * (t < 7.4 ? 0 : 1);
        if (show && k * 0.9 > 6) {
            const dims = `${m.length} × ${m[0].length}`;
            if (!weight) lay(dims, x0 + w - dims.length * ADV * 1.1, y0 + h + 1.8, 1.1, DIM);
            else lay(label, x0, y0 - 0.6, 1.3, DIM);
        }
        if (n === 'x' && k > 14) WORDS.forEach((s, i) => lay(s, x0 - (s.length * ADV + 0.6) * 1, y0 + i + 0.8, 1, BONE));
        if ((n === 'dot' || n === 'soft') && k > 22) m.forEach((r, i) => r.forEach((v, j) => {
            if (made(n, i, j, t) >= 1) lay((n === 'soft' ? v.toFixed(2).slice(1) : v.toFixed(1)).padStart(4), x0 + j * s + 1.0 - 2 * ADV * 0.4, y0 + i * s + 1.76, 0.4, DIM);
        }));
        if (active) { const q = 0.7; for (const [a, b, e, f] of [[x0 - q, y0 - q, x0 + w + q, y0 - q], [x0 - q, y0 + h + q, x0 + w + q, y0 + h + q], [x0 - q, y0 - q, x0 - q, y0 + h + q], [x0 + w + q, y0 - q, x0 + w + q, y0 + h + q]]) stroke((u) => [mix(a, e, u), mix(b, f, u)], 0, 1, AMBER, 4); }
    }

    // the words of the program travel from the page to the thing they name
    const lift = (n) => 6 + NODES[n][4] * 0.09;
    if (t < 7.6) {
        const names = Object.values(NODES).map((n) => n[5]).filter(Boolean), fade = 1 - ramp(t, 6.35, 6.9);
        if (fade > 0) SOURCE.forEach((s, l) => code(s, ...cell(l, 0), PAGE.px, (word, col) => (names.some((p) => p[0] === l && p[1] === col) ? null : rgba('#8d887e', 0.75 * fade))));
    }
    for (const [n, [, cx, cy, , , from, label]] of Object.entries(NODES)) {
        if (!from) continue;
        const [w, h] = size(n), e = inout(ramp(t, lift(n), lift(n) + 0.62)), em = n === 'x' ? 2 : 2.6, tx = cx - w / 2, ty = cy - h / 2 - 1.2;
        if (e >= 1) { lay(label, tx, ty, em, t >= start(n) && t < start(n) + 0.5 ? AMBER : BONE, 'mono-bold'); continue; }
        const [x0, y0] = cell(from[0], from[1]), [x1, y1, k] = project(tx, ty), arc = Math.sin(Math.PI * e) * -70;
        text(SOURCE[from[0]].substr(from[1], from[2]), mix(x0, x1, e), mix(y0, y1, e) + arc, mix(PAGE.px, em * k, e), AMBER, 'mono-bold');
    }

    if (t < 13) {
        c.fillStyle = INK;
        c.fillRect(0, 806, 1920, 300);
        glow.clearRect(0, 806, 1920, 300);
        line(0, 806, 1920, 806, BONE, 3);
        const [s, at, color] = t < 7 ? ['KEEP ONLY', 6, BONE] : t < 8 ? ['WHAT HAS TO WAIT.', 7, BONE] : t < 8.5 ? ['NOW RUN IT.', 8, BONE] : t < 9.5 ? ['THREE AT ONCE.', 8.5, AMBER]
            : t < 11 ? ['EACH STEP WAITS', 9.5, BONE] : ['ONLY FOR WHAT IT NEEDS.', 11, BONE];
        slam(s, 56, 850, 1808, 180, t, at, color);
    }
}

// ---- 6 and 7 ----

function verdict(t) {
    ground(AMBER);
    slam('YOU WROTE', 56, 56, 1808, 464, t, 14, INK, 'top');
    slam('THE GRAPH.', 56, 560, 1808, 464, t, 14.5, INK);
}
let logo;
function name(t) {
    ground(INK);
    const e = out(ramp(t, 16, 16.7)), k = mix(1.1, 1, e), w = 1180 * k, h = (w * logo.height) / logo.width;
    c.drawImage(logo, 960 - w / 2, 440 - h / 2, w, h);
    if (t >= 16.5) { c.globalAlpha = out(ramp(t, 16.5, 17)); text('The program is the graph.', 960, 850, 60, BONE, 'label', 'center'); c.globalAlpha = 1; }
}

function draw(t) {
    if (t < 2) lines(t);
    else if (t < 4) mathematics(t);
    else if (t < 6) together(t);
    else if (t < 14) graph(t);
    else if (t < 16) verdict(t);
    else name(t);
}

// ---- exposures ----

async function load(wordmark = 'word.svg') {
    const names = [...WIDTHS.map((w) => `flex-${w}`), 'label', 'serif', 'mono', 'mono-bold'];
    await Promise.all(names.map(async (n) => document.fonts.add(await new FontFace(n, `url(fonts/${n}.ttf)`).load())));
    const svg = (await (await fetch(wordmark)).text()).replace('<svg', `<svg color="${BONE}"`);
    logo = new Image();
    logo.src = URL.createObjectURL(new Blob([svg], { type: 'image/svg+xml' }));
    await logo.decode();
}

// how many exposures the frame at t is worth: all of them while a statement opens or the camera flies, few at rest
function exposures(t, most) {
    const fast = t < 2 ? t % 0.25 < 0.17 : t >= 6 && t < 14 ? t < 7.6 || KEYS.some(([k, d]) => t >= k - 0.02 && t < k + d + 0.02) : t % BEAT < 0.3;
    return fast ? most : Math.min(most, t >= 6 && t < 14 ? 6 : 3);
}

class Film {
    constructor(w, h, count) {
        Object.assign(this, { w, h, count });
        const canvas = () => Object.assign(document.createElement('canvas'), { width: w, height: h });
        this.ink = canvas();
        this.light = canvas();
        c = this.ink.getContext('2d');
        glow = this.light.getContext('2d');
        for (const g of [c, glow]) { g.setTransform(w / 1920, 0, 0, w / 1920, 0, 0); g.lineJoin = 'round'; }
        const r = (this.renderer = new THREE.WebGLRenderer({ antialias: false, preserveDrawingBuffer: true }));
        r.setSize(w, h, false);
        r.autoClear = false;
        this.tex = [this.ink, this.light].map((v) => { const t = new THREE.CanvasTexture(v); t.generateMipmaps = false; t.minFilter = THREE.LinearFilter; return t; });
        const target = (ww, hh, type = THREE.HalfFloatType) => new THREE.WebGLRenderTarget(ww, hh, { type, depthBuffer: false });
        this.sum = target(w, h, THREE.FloatType);
        this.halo = target(w >> 1, h >> 1, THREE.FloatType);
        this.blurred = [1, 2, 3].flatMap((i) => [0, 1].map(() => target(w >> i, h >> i)));
        const pass = (uniforms, body, add) => {
            const m = new THREE.ShaderMaterial({
                uniforms, depthTest: false, depthWrite: false, vertexShader: 'varying vec2 at; void main() { at = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }', fragmentShader: `varying vec2 at; ${body}`,
                ...(add && { transparent: true, blending: THREE.CustomBlending, blendSrc: THREE.OneFactor, blendDst: THREE.OneFactor }),
            });
            const s = new THREE.Scene();
            s.add(new THREE.Mesh(new THREE.PlaneGeometry(2, 2), m));
            return { s, u: uniforms };
        };
        mathematics(4); // sets the measure of the formula
        this.eye = new THREE.Camera();
        this.add = pass({ a: { value: null }, k: { value: 1 } }, 'uniform sampler2D a; uniform float k; void main() { vec4 v = texture2D(a, at); gl_FragColor = vec4(pow(v.rgb, vec3(2.2)) * v.a * k, 1.0); }', true);
        this.blur = pass({ a: { value: null }, d: { value: new THREE.Vector2() } }, 'uniform sampler2D a; uniform vec2 d; void main() { vec3 s = vec3(0.0); float n = 0.0; for (int i = -8; i <= 8; i++) { float g = exp(-float(i * i) / 22.0); s += g * texture2D(a, at + d * float(i)).rgb; n += g; } gl_FragColor = vec4(s / n, 1.0); }');
        this.print = pass({ a: { value: null }, g0: { value: null }, g1: { value: null }, g2: { value: null }, strip: { value: 0 } }, `uniform sampler2D a, g0, g1, g2; uniform float strip;
            void main() {
                vec3 s = texture2D(a, at).rgb + step(strip, at.y) * (0.55 * texture2D(g0, at).rgb + 0.6 * texture2D(g1, at).rgb + 0.7 * texture2D(g2, at).rgb);
                gl_FragColor = vec4(pow(min(s, 1.0), vec3(1.0 / 2.2)) + (fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) - 0.5) / 255.0, 1.0);
            }`);
    }
    run(p, into) { this.renderer.setRenderTarget(into); this.renderer.render(p.s, this.eye); }
    // the frame at second t: the mean of exposures spread over the shutter, never across a cut
    shoot(t, shutter) {
        const r = this.renderer, cut = Math.floor((t + 1e-6) / BEAT) * BEAT;
        for (const g of [this.sum, this.halo]) { r.setRenderTarget(g); r.setClearColor(0, 1); r.clear(); }
        const count = exposures(t, this.count), lit = t >= 6 && t < 14;
        for (let i = 0; i < count; i++) {
            if (lit) glow.clearRect(-60, -60, 2040, 1200);
            draw(clamp(Math.max(cut, t + shutter * ((i + 0.5) / count - 0.5)), 0, LENGTH - 1e-4));
            this.add.u.k.value = 1 / count;
            [[this.tex[0], this.sum], [this.tex[1], this.halo]].slice(0, lit ? 2 : 1).forEach(([tex, into]) => { tex.needsUpdate = true; this.add.u.a.value = tex; this.run(this.add, into); });
        }
        let from = this.halo;
        for (let i = 0; i < 3; i++) for (const k of [0, 1]) {
            const into = this.blurred[2 * i + k];
            this.blur.u.a.value = from.texture;
            this.blur.u.d.value.set(k ? 0 : 1.4 / into.width, k ? 1.4 / into.height : 0);
            this.run(this.blur, into);
            from = into;
        }
        this.print.u.a.value = this.sum.texture;
        [1, 3, 5].forEach((g, i) => (this.print.u[`g${i}`].value = this.blurred[g].texture));
        this.print.u.strip.value = t < 13 ? 1 - 806 / 1080 : 0;
        this.run(this.print, null);
        return r.domElement;
    }
}
