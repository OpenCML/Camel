// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The film, as a function of time. Everything drawn says something, and nothing else is drawn:
//   a colour is a value, the same one in the code, in the graph and on the cores; a blend is made of what went in;
//   a row is when a thing can run, or where it runs; a width is how long it takes; a square is one core;
//   a pale block has not run, a full one has; a thing moves only when what it means changes.

const L = 150, R = 1770, BG = '#f5f5f7', INK = '#1d1d1f', DIM = '#86868b', FAINT = '#d2d2d7';
const VALUE = { q: ['#0a7cff'], k: ['#8a3ffc'], v: ['#f26a0a'], score: ['#0a7cff', '#8a3ffc'], out: ['#0a7cff', '#8a3ffc', '#d8468c', '#f26a0a'], file: ['#0b9a83'], ink: [INK], grey: ['#a1a1a6'], small: ['#0a7cff'], large: ['#f26a0a'] };
let c, A = 1, mark = null; // the canvas, how much of the scene is there, and the wordmark

const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x));
const mix = (a, b, m) => a + (b - a) * m;
const ramp = (t, a, b) => clamp((t - a) / (b - a));
const ease = (x) => (x < 0.5 ? 4 * x * x * x : 1 - (-2 * x + 2) ** 3 / 2);
const E = (t, at, d = 0.6) => ease(ramp(t, at, at + d));
const tween = (a, b, m) => a.map((v, i) => mix(v, b[i], m));

// ---- drawing ----

function text(s, x, y, { font = '400 44px Code', fill = INK, align = 'left', a = 1, space = 0 } = {}) {
    if (a * A <= 0) return;
    c.globalAlpha = a * A;
    c.font = font;
    c.letterSpacing = `${space}px`;
    c.textAlign = align;
    c.fillStyle = fill;
    c.fillText(s, x, y);
    c.letterSpacing = '0px';
}
const big = (s, x, y, a = 1, fill = INK, size = 124, align = 'left') => text(s, x, y, { font: `700 ${size}px Head`, space: -0.046 * size, a, fill, align });
const label = (s, x, y, a = 1, fill = DIM, align = 'left') => text(s, x, y, { font: '600 30px Head', a, fill, align });
const CHAR = 1200 / 2048; // of the code font: every letter is this wide, for a size of one

// a line of code: words of the language are quiet, and a name has the colour of its value, as far as `known` says
const WORDS = /(\b(?:with|func|let|return|rule|class|def|if|then|else)\b)|('[^']*')|(?<![.\w])(query|q|k|v)\b/g;
function code(s, x, y, size, { a = 1, known = 1, weight = 400 } = {}) {
    let from = 0;
    const put = (part, at, fill, w = weight, alpha = a) => part && text(part, x + at * size * CHAR, y, { font: `${w} ${size}px Code`, fill, a: alpha });
    for (const m of s.matchAll(WORDS)) {
        put(s.slice(from, m.index), from, INK);
        if (m[3]) { put(m[0], m.index, INK, weight, a * (1 - known)); put(m[0], m.index, VALUE[m[3][0]][0], 700, a * known); }
        else put(m[0], m.index, m[1] ? '#a1a1a6' : INK);
        from = m.index + m[0].length;
    }
    put(s.slice(from), from, INK);
}
function paint(value, x, w) {
    const stops = VALUE[value];
    if (stops.length === 1) return stops[0];
    const g = c.createLinearGradient(x, 0, x + w, 0);
    stops.forEach((s, i) => g.addColorStop(stops.length === 4 ? [0, 0.5, 0.76, 1][i] : i, s));
    return g;
}
// one piece of work: [x, y, w, h, letter size]. `on` is how much of a block it is yet, `did` how much of it has run.
function block(value, [x, y, w, h, size], names, { a = 1, on = 1, did = 1, turn = 0 } = {}) {
    if (a * A <= 0) return;
    const shape = () => { c.beginPath(); c.roundRect(x, y, w, h, Math.min(20, h / 4)); };
    const says = (fill, weight) => [].concat(names).forEach((s, i, all) => {
        const seen = all.length === 1 ? 1 : i ? ramp(turn, 0.5, 1) : 1 - ramp(turn, 0, 0.5);
        text(s, x + w / 2, y + h / 2 + size * 0.34, { font: `${weight} ${size}px Code`, fill, align: 'center', a: a * seen });
    });
    c.fillStyle = paint(value, x, w);
    c.globalAlpha = 0.15 * on * a * A;
    shape();
    c.fill();
    if (did < 1) says(INK, 400);
    if (did <= 0) return;
    c.save();
    c.beginPath();
    c.rect(x, y, w * did, h);
    c.clip();
    c.globalAlpha = a * A;
    c.fillStyle = BG;
    if (did < 1) { shape(); c.fill(); }
    c.fillStyle = paint(value, x, w);
    shape();
    c.fill();
    says('#fff', 700);
    c.restore();
}
// a value on its way from one block down to another
function wire(value, x, from, to, a = 1, did = 1) {
    const y0 = from[1] + from[3], y1 = to[1];
    c.lineWidth = 5;
    c.strokeStyle = value === 'score' ? '#4a5efe' : VALUE[value][0];
    for (const [alpha, end] of [[0.25, 1], [1, did]]) {
        if (alpha * a * A <= 0 || end <= 0) continue;
        c.globalAlpha = alpha * a * A;
        c.beginPath();
        c.moveTo(x, y0);
        c.lineTo(x, mix(y0, y1, end));
        c.stroke();
    }
}

// ---- the program, and the five pieces of work in it ----

const SOURCE = ['with <m: Attention>', 'func attention(x: Tensor) => Tensor {', '    let q = x @ m.wq', '    let k = x @ m.wk', '    let v = x @ m.wv',
    '    let score = q @ transpose(k) / m.scale', '    return softmax(score) @ v', '}'];
// the same five in the language most people write them in
const PYTHON = ['class Attention(Module):', '    def forward(self, x):', '        q = x @ self.wq', '        k = x @ self.wk', '        v = x @ self.wv',
    '        score = q @ k.T / self.scale', '        return softmax(score) @ v', ''];
const WORK = [['q', 'q = x @ m.wq', 'q', 8], ['k', 'k = x @ m.wk', 'k', 8], ['v', 'v = x @ m.wv', 'v', 8], ['score', 'score = q @ transpose(k) / m.scale', 'score', 8], ['out', 'softmax(score) @ v', 'softmax', 11]];
const PAGE = { y: 176, pitch: 66, size: 44 };
const row = (l) => PAGE.y + l * PAGE.pitch;
// the same five in each place they are seen
const IN_TEXT = WORK.map(([, s, , at], i) => [L + at * PAGE.size * CHAR, row(i + 2) - 42, s.length * PAGE.size * CHAR, 54, PAGE.size]);
const GRAPH = [[330, 130, 440, 140, 34], [810, 130, 440, 140, 34], [1290, 130, 440, 140, 34], [330, 410, 920, 140, 34], [810, 690, 920, 140, 34]];
const UNIT = 236, slot = (i, y, h = 78) => [330 + i * UNIT + 3, y, UNIT - 6, h, 32];
const TOGETHER = [slot(0, 720), slot(0, 806), slot(0, 892), slot(1, 720), slot(2, 720)].map((r) => [r[0], r[1] - 20, ...r.slice(2)]);
const number = (n, blocks, y, a, fill = INK) => big(String(n), 330 + blocks * UNIT + 34, y, a, fill, 112);
const EDGES = [['q', 0, 3, 550], ['k', 1, 3, 1030], ['score', 3, 4, 1030], ['v', 2, 4, 1510]];

function page(a, known = 1, dim = () => 1, lines = SOURCE) { lines.forEach((s, l) => code(s, L, row(l), PAGE.size, { a: a * dim(l), known })); }
// the text around the five pieces: what is left of the page when they have gone
function frame(a) {
    if (a <= 0) return;
    SOURCE.forEach((s, l) => code(l > 1 && l < 7 ? s.slice(0, WORK[l - 2][3]) : s, L, row(l), PAGE.size, { a }));
}

// ---- the cores ----

const CORES = 4096, SHAPES = Array.from({ length: 13 }, (_, k) => [1, 2, 4, 4, 8, 8, 16, 16, 32, 32, 64, 128, 128].map((w, i) => [w, 2 ** i / w])[k]);
// 2^k cores in a box, k growing smoothly; `busy(i)` says whether core i has work
function cores(k, [x, y, w, h], busy, a = 1) {
    const lo = Math.floor(k), fit = (j) => { const [cols, rows] = SHAPES[Math.min(12, j)]; return Math.min(w / cols, h / rows); };
    let cell = Math.exp(mix(Math.log(fit(lo)), Math.log(fit(lo + 1)), k - lo)), [cols, rows] = SHAPES[Math.min(12, Math.round(k))], whole = k === lo && cell < 40;
    const dot = c.getTransform().a; // an even grid, to the pixel of the screen
    if (whole) cell = Math.floor(cell * dot + 0.01) / dot;
    const gap = whole ? Math.max(1, Math.round(cell * dot * 0.16)) / dot : cell * 0.16;
    for (const now of [false, true]) {
        c.beginPath();
        for (let r = 0; r < rows; r++) for (let q = 0; q < cols; q++) if (busy(q, r, cols, rows) === now) c.rect(x + q * cell, y + r * cell, cell - gap, cell - gap);
        c.fillStyle = now ? INK : FAINT;
        c.globalAlpha = a * A;
        c.fill();
    }
}
const FIELD = [L, 330, R - L, 560], commas = (n) => n.toLocaleString('en-US');

function hardware(t) {
    const k = 12 * ramp(t, 1.6, 4.6), n = 2 ** Math.round(k), work = E(t, 6.6, 1.7), off = t > 9.6;
    cores(k, FIELD, (q, r, cols) => (off ? q + r === 0 : t < 3 && k < 0.5 ? true : (q + 0.5) / cols < work), E(t, 0.2, 0.4));
    const busy = off ? 1 : t < 6.6 ? 0 : Math.round(work * 128) * 32;
    big(t < 6.6 ? `${commas(n)} ${n === 1 ? 'core' : 'cores'}` : `${commas(busy)} at work`, L - 6, 230, E(t, 0.2, 0.4));
}

function slit(t) {
    const quote = E(t, 3.7, 0.5), first = 1 - quote, l = Math.min(4, Math.floor(ramp(t, 0.3, 3.7) * 5));
    if (first > 0) {
        PYTHON.forEach((s, i) => code(s, L, row(i), PAGE.size, { a: first * (i === l + 2 ? 1 : 0.22), known: 0 }));
        cores(12, [L, 730, 768, 192], (q, r) => q + r === 0, first);
        big('1', 970, 830, first, INK, 112);
        label('core at work', 1040, 828, first);
        label('4,095 waiting', 970, 884, first);
    }
    big('word-at-a-time', L - 6, 300, quote);
    big('programming', L - 6, 430, quote);
    label('John Backus, on the languages of the day, 1978', L, 506, E(t, 5.2));
    // a width is time: the years since
    const X = (year) => mix(L, R, (year - 1957) / (2026 - 1957)), end = X(mix(1957, 1978, E(t, 8.4, 1)) + (2026 - 1978) * E(t, 10.6, 1.1)), seen = E(t, 8.3, 0.3);
    c.globalAlpha = seen * A;
    c.fillStyle = INK;
    c.fillRect(L, 700, Math.max(1, end - L), 12);
    label('1957', L, 766, seen, INK);
    label('Fortran', L, 806, seen);
    label('1978', X(1978), 766, E(t, 9.3, 0.4), INK);
    label('Backus asks for a way out', X(1978), 806, E(t, 9.3, 0.4));
    label('today', R, 766, E(t, 11.5, 0.3), INK, 'right');
}

// ---- five lines ----

function reading(t) {
    const took = 0.78, from = 7.5, lone = E(t, 11.6, 0.5) * (1 - E(t, 18, 0.5)), same = E(t, 15.6, 0.9) * (1 - E(t, 20.1, 0.9)), step = Math.floor((t - from) / took);
    const reads = t > from - 0.1 && t < from + 5 * took;
    page(E(t, 0.3), E(t, 3.2, 1), (l) => (reads ? (l === step + 2 ? 1 : 0.3) : l > 1 && l < 5 ? 1 : 1 - 0.75 * lone), PYTHON);
    WORK.forEach(([v, , s], i) => {
        const did = ramp(t, from + i * took, from + (i + 1) * took);
        if (did > 0) block(v, tween(slot(i, 700), TOGETHER[i], same), s, { did, on: 0, a: i > 2 ? 1 - 0.65 * lone * (1 - same) : 1 });
    });
    label('Time', L, 750, E(t, from, 0.4));
    const five = E(t, from + 5 * took, 0.3) * (1 - ramp(t, 15.6, 15.9)) + ramp(t, 20.8, 21.1), three = ramp(t, 16.3, 16.6) * (1 - ramp(t, 20.1, 20.4));
    number(5, 5, 780, five, DIM);
    number(3, 3, 780, three);
    // the same thing as it is written on a blackboard: no first, no second
    const math = E(t, 18, 0.6) * (1 - 0.75 * E(t, 20, 0.6)), x = 1240, s = 44, w = s * CHAR;
    label('The math', x, row(3), math);
    [['softmax(', 0, INK], ['q', 8, VALUE.q[0]], ['k', 10, VALUE.k[0]], ['/ s)', 13, INK], ['v', 18, VALUE.v[0]]].forEach(([p, i, fill]) => text(p, x + i * w, row(4) + 10, { font: `${fill === INK ? 400 : 700} ${s}px Code`, fill, a: math }));
    text('T', x + 11 * w, row(4) - 8, { font: '700 26px Code', fill: VALUE.k[0], a: math });
}

// ---- two programs ----

const WROTE = ['def loss(e):', "    print('step')", '    a = abs(e)', '    if a < 1:', '        return 0.5 * e * e', '    return a - 0.5'];
const TRACED = [[4.5, 'a = abs(e)'], [5.2, 't = a < 1'], [16.0, 'b = 0.5 * e * e'], [16.25, 'c = a - 0.5'], [16.5, 'r = where(t, b, c)']];
function two(t) {
    const X = 1110, S = 40, y = (l) => 330 + l * 64, mine = E(t, 17.7, 0.4) * (1 - E(t, 19.05, 0.4)), runs = E(t, 19.05, 0.4), left = 1 - 0.75 * runs, right = 1 - 0.75 * mine;
    label('You wrote', L, 230, E(t, 0.2) * left, INK);
    label(t < 15.4 ? 'The tool wrote down' : 'What runs', X, 230, E(t, 2.9) * right, INK);
    const looks = t < 3.1 || t > 15.4 ? -1 : t < 3.6 ? 0 : t < 4.4 ? 1 : t < 5.1 ? 2 : t < 6.4 ? 3 : t < 11 ? 1 : 3;
    WROTE.forEach((s, l) => code(s, L, y(l), S, { a: E(t, 0.2) * left * (looks < 0 || looks === l ? 1 : 0.3) }));
    TRACED.forEach(([from, s], l) => code(s, X, y(l), S, { a: E(t, from, 0.3) * right }));
    // the branch is met, and there is no number to choose by
    const stuck = E(t, 13.2, 0.3) * (1 - E(t, 15.6, 0.3));
    code('if t', X, y(2), S, { a: stuck });
    text('t has no value yet', X + 6 * S * CHAR, y(2), { font: '600 30px Head', fill: '#e0342b', a: stuck });
    // one square is one time
    const tally = E(t, 6.5, 0.4) * (1 - E(t, 11, 0.4)), n = 1 + Math.floor(7 * ramp(t, 9.6, 10.8));
    label('Runs', L, 806, tally);
    label('Prints', L, 876, tally);
    c.fillStyle = INK;
    c.globalAlpha = tally * A;
    for (let i = 0; i < n; i++) c.fillRect(300 + i * 54, 774, 42, 42);
    c.fillRect(300, 844, 42, 42);
    big('2', L - 4, 880, E(t, 15.4, 0.4), INK, 112);
    label('programs', L + 80, 878, E(t, 15.4, 0.4));
}

function turn(t) {
    const camel = E(t, 54.2, 0.5) * (1 - E(t, 57.3, 0.4)), one = E(t, 52, 0.4) * (1 - E(t, 54, 0.3));
    big('1', L - 4, 540, one, INK, 300);
    label('program', L + 170, 536, one);
    logo(L, 300, 640, camel);
    label('A graph-native language', L + 4, 660, E(t, 55.4, 0.5) * camel, INK);
    page(E(t, 57.5, 0.6));
}
function logo(x, y, w, a) {
    if (!mark || a * A <= 0) return;
    c.globalAlpha = a * A;
    c.drawImage(mark, x, y, w, (w * 1024) / 2423);
}

// ---- the graph, and running it ----

const RAN = [[31, 33], [31, 33], [31, 33], [36.6, 39.2], null];
// out of the page: across first, then to its row, so that no piece passes over another
const leave = (a, b, m) => { const over = ease(ramp(m, 0, 0.65)), down = ease(ramp(m, 0.35, 1)); return a.map((v, i) => mix(v, b[i], i % 2 ? down : over)); };
function graph(m, did, sent, a = 1) {
    [1, 2, 3].forEach((n, i) => label(`Step ${n}`, L, 212 + i * 280, a * ramp(m, 0.7, 1)));
    EDGES.forEach(([v, from, to, x], i) => wire(v, x, GRAPH[from], GRAPH[to], a * ramp(m, 0.75, 1), sent[i]));
    WORK.forEach(([v, s], i) => block(v, leave(IN_TEXT[i], GRAPH[i], m), s, { a, on: m, did: did[i] }));
}
function running(t) {
    const m = ramp(t, 27.0, 28.8);
    frame(1 - ramp(m, 0, 0.4));
    if (t < 27) return page(1);
    const did = RAN.map((r) => (r ? ramp(t, ...r) : 0.5 * ramp(t, 40.3, 42.4) + 0.5 * ramp(t, 44, 46)));
    graph(m, did, [E(t, 35.4), E(t, 35.9), E(t, 39.4), E(t, 43.2)]);
}
// five steps in a line against the same five on three cores
function counting(t) {
    const m = E(t, 0.1, 1.1), up = E(t, 2.9, 0.9), done = [1, 1, 1, 1, 1];
    if (m < 1) EDGES.forEach(([v, from, to, x]) => wire(v, x, GRAPH[from], GRAPH[to], 1 - ramp(m, 0, 0.2)));
    WORK.forEach(([v, s, short], i) => {
        const line = [...slot(i, 250)], lanes = TOGETHER[i].map((x, j) => (j === 1 ? x - 180 : x));
        block(v, tween(GRAPH[i], line, m), [s, short], { turn: m, did: done[i] });
        if (up > 0) block(v, tween(line, lanes, up), short, { a: Math.min(1, up * 4) });
    });
    label('One by one', L, 299, ramp(m, 0.6, 1));
    number(5, 5, 330, ramp(m, 0.8, 1), DIM);
    [1, 2, 3].forEach((n, i) => label(`Core ${n}`, L, 569 + i * 86, ramp(up, 0.6, 1)));
    number(3, 3, 600, ramp(up, 0.8, 1));
    label('Drawn with every matrix product the same size.', 330, 850, ramp(up, 0.8, 1));
}

// the page changes and the graph beside it does not
function same(t) {
    const S = 34, y = (l) => 300 + l * 60, named = t > 1.0, swap = E(t, 4.4, 0.7);
    SOURCE.forEach((s, l) => {
        const to = l === 3 ? mix(3, 4, swap) : l === 4 ? mix(4, 3, swap) : l;
        code(named ? s.replace(/(?<![.\w])q\b/, 'query') : s, L + (l === 3 ? 420 * Math.sin(Math.PI * swap) : 0), y(to), S);
    });
    const X = 1130, w = 200, r = [[X, 260, w, 96, 24], [X + 220, 260, w, 96, 24], [X + 440, 260, w, 96, 24], [X, 440, 420, 96, 24], [X + 220, 620, 420, 96, 24]];
    [['q', 0, 3, X + 100], ['k', 1, 3, X + 320], ['score', 3, 4, X + 320], ['v', 2, 4, X + 540]].forEach(([v, a, b, x]) => wire(v, x, r[a], r[b]));
    ['x @ m.wq', 'x @ m.wk', 'x @ m.wv', '_ @ transpose(_) / m.scale', 'softmax(_) @ _'].forEach((s, i) => block(WORK[i][0], r[i], s));
}

function order(t) {
    const write = [330, 220, 680, 150, 32], read = [330, 560, 680, 150, 32], print = [1090, 220, 640, 150, 32];
    label('Step 1', L, 306, E(t, 128.6));
    label('Step 2', L, 646, E(t, 128.6));
    wire('file', 670, write, read, E(t, 130, 0.5), E(t, 134, 0.6));
    label('notes.txt', 700, 476, E(t, 130, 0.5), VALUE.file[0]);
    block('file', write, "write_text<'notes.txt'>", { a: E(t, 128.6), did: ramp(t, 132.2, 133.9) });
    block('file', read, "'notes.txt'->read_text", { a: E(t, 128.6), did: ramp(t, 134.6, 136) });
    block('ink', print, "println('saved')", { a: E(t, 128.6), did: ramp(t, 136.5, 137.8) });
}

// ---- a branch, and what functions make of it: the loss, at w = 0.5 ----

const POINTS = [[3, 6], [1, 0.9], [2, -1]].map(([x, y]) => { const e = 0.5 * x - y, a = Math.abs(e), small = a < 1; return { x, a, small, loss: small ? 0.5 * e * e : a - 0.5, slope: (small ? e : Math.sign(e)) * x }; });
// a test, its two roads, and the one that ran. `rows` are the points it is given.
function fork([x, y, w, h], roads, rows, { a = 1, did = 1, tested = 1, size = 34 } = {}) {
    const top = [x + w * 0.29, y, w * 0.42, h * 0.27, size], arm = [0, 1].map((i) => [x + i * w * 0.52, y + h * 0.62, w * 0.48, h * 0.38, size]);
    c.lineWidth = 4;
    arm.forEach((r, i) => {
        const taken = rows.some((p) => p.small === !i);
        c.globalAlpha = a * A * (taken ? mix(0.25, 1, tested) : 0.25);
        c.strokeStyle = VALUE[i ? 'large' : 'small'][0];
        const from = top[0] + top[2] * (i ? 0.75 : 0.25), to = r[0] + r[2] / 2, y0 = top[1] + top[3], mid = (y0 + r[1]) / 2;
        c.beginPath();
        c.moveTo(from, y0);
        c.bezierCurveTo(from, mid, to, mid, to, r[1]);
        c.stroke();
    });
    block('ink', top, 'a < 1', { a, did: tested });
    arm.forEach((r, i) => block(i ? 'large' : 'small', r, roads[i], { a, did: rows.some((p) => p.small === !i) ? did : 0 }));
}
const LOSS = ['0.5 * e * e', 'a - 0.5'], SLOPE = ['e * x', 'sign(e) * x'];
const FORK = [L + 180, 280, 1260, 520];
function branch(t) {
    const second = t > 91.9, p = POINTS[second ? 1 : 0], from = second ? 91.9 : 88.6, line = 'if a < 1 then 0.5 * e * e else a - 0.5';
    code(line, L, 180, 44, { a: E(t, 84.7) });
    fork(FORK, LOSS, [p], { a: E(t, 86.8), tested: ramp(t, from, from + 0.5), did: ramp(t, from + 0.6, from + 1.5) });
    label(`a = ${p.a.toFixed(1)}`, 1130, 365, E(t, from - 0.2, 0.3), INK);
    big(p.loss.toFixed(2), p.small ? L + 180 : 1590, 910, E(t, from + 1.4, 0.3), VALUE[p.small ? 'small' : 'large'][0], 84, p.small ? 'left' : 'right');
}
function handed(t) {
    const m = E(t, 95, 1), card = (i) => [L + i * 560, 380, 500, 300], show = [1, E(t, 99.6, 0.7), E(t, 105.9, 0.7)], both = E(t, 103.3, 0.3) * (1 - E(t, 105.2, 0.4));
    ['loss', 'grad(loss)', 'vmap(grad(loss))'].forEach((s, i) => {
        const from = card(Math.max(0, i - 1)), r = i ? tween(from, card(i), show[i]) : tween(FORK, card(0), m), rows = i === 2 ? POINTS : [POINTS[0]];
        const a = i ? ramp(show[i], 0.15, 0.6) : 1;
        fork(r, i ? SLOPE : LOSS, i === 1 && both > 0 ? POINTS : rows, { a: a * (i === 1 ? 1 : 1 - 0.6 * both), size: mix(34, 28, i ? 1 : m) });
        code(s, card(i)[0], 270, 44, { a: i ? E(t, i === 1 ? 99.4 : 105.7, 0.4) : ramp(m, 0.6, 1), weight: 700 });
        // what it answers, in the colour of the road it came by
        const x = card(i)[0], given = i ? E(t, i === 1 ? 100.8 : 107.2, 0.4) : ramp(m, 0.7, 1);
        rows.forEach((p, j) => big((i ? p.slope : p.loss).toFixed(1), x + 250 + (j - (rows.length - 1) / 2) * 170, 800, given, VALUE[p.small ? 'small' : 'large'][0], 72, 'center'));
    });
    label('One point', card(0)[0] + 250, 860, ramp(m, 0.7, 1), DIM, 'center');
    label('One point', card(1)[0] + 250, 860, E(t, 100.8, 0.4), DIM, 'center');
    label('Three at once', card(2)[0] + 250, 860, E(t, 107.2, 0.4), DIM, 'center');
}

// ---- less work, then less waiting ----

// each piece: its value, its name, the step it can start at once the pairs are gone, and its core
const LONG = [0, 1].flatMap((r) => [['q', 'q', 0, 0], ['grey', 'T'], ['grey', 'T'], ['k', 'k', 0, 1], ['v', 'v', 0, 2], ['score', 'score', 1, 0], ['out', 'out', 2, 0]].map(([v, s, from, core]) => [v, s, from === undefined ? undefined : from + 3 * r, core]));
function faster(t) {
    const gone = E(t, 119.4, 1), lanes = E(t, 123.1, 1.1), w = 104, seen = E(t, 114.8);
    let kept = 0;
    LONG.forEach(([v, s, from, core], i) => {
        const pair = v === 'grey', x = mix(i, kept, gone), y = 500;
        if (!pair) kept++;
        const r = pair ? [L + x * w + 2, y, (w - 4) * (1 - gone), 84, 26] : [L + mix(x, from, lanes) * w + 2, y + mix(0, core * 96, lanes), w - 4, 84, 24];
        block(v, r, s, { a: seen * (pair ? 1 - ramp(gone, 0.5, 1) : 1) });
        if (pair && s === 'T' && t > 118.2 && gone < 0.9) { c.globalAlpha = E(t, 118.2, 0.3) * (1 - gone) * A; c.fillStyle = INK; c.fillRect(r[0], y + 100, r[2], 8); }
    });
    const end = (n) => L + n * w + 26, show = (n, a, fill) => big(String(n), end(n), 582, a, fill, 112);
    show(14, seen * (1 - ramp(gone, 0, 0.3)), DIM);
    show(10, ramp(gone, 0.8, 1) * (1 - ramp(lanes, 0, 0.3)), DIM);
    show(6, ramp(lanes, 0.8, 1));
    code('model->rewrite<[untwist]>', L, 180, 44, { a: E(t, 115.2, 0.5) });
    code('->std::prl', L + 25 * 44 * CHAR, 180, 44, { a: E(t, 122.9, 0.4), weight: 700 });
    code('rule untwist(m: Tensor) { transpose(transpose(m)) => m }', L, 270, 34, { a: E(t, 117.6, 0.5) * (1 - 0.6 * E(t, 121.4, 0.5)) });
    label('Steps, each drawn the same length. T is a transpose.', L, 850, seen);
}

// ---- the hardware again ----

function hardwareAgain(t) {
    const work = 1 - E(t, 4.4, 0.5), full = E(t, 9.9, 0.5);
    if (work > 0) {
        const S = 30;
        SOURCE.forEach((s, l) => code(s, L, 330 + l * 52, S, { a: work * E(t, 0.1, 0.4) }));
        cores(4, [1002, 290, 480, 120], () => true, E(t, 0.4, 0.4) * work);
        label('CPU', 1002, 262, E(t, 0.4, 0.4) * work, INK);
        label('16 cores', 1090, 262, E(t, 0.4, 0.4) * work);
        cores(12, [1002, 560, 768, 192], () => true, E(t, 1.3, 0.4) * work);
        label('GPU', 1002, 532, E(t, 1.3, 0.4) * work, INK);
        label('4,096 cores', 1090, 532, E(t, 1.3, 0.4) * work);
    }
    // an answer takes the place of what it was made from
    const g = E(t, 4.7, 0.4) * (1 - E(t, 9.5, 0.3));
    if (g > 0) {
        const s = E(t, 5.7, 0.8), o = E(t, 7.2, 0.8), last = E(t, 8.5, 0.6), end = [510, 380, 900, 180, 34];
        const into = [[...GRAPH[3].slice(0, 2), 460, 140, 34], [790, 410, 460, 140, 34], [1270, 690, 460, 140, 34], [810, 690, 460, 140, 34]];
        EDGES.forEach(([v, a, b, x], i) => wire(v, x, GRAPH[a], GRAPH[b], g * (1 - ramp(i < 2 ? s : o, 0, 0.2))));
        [[0, s], [1, s], [2, o], [3, o]].forEach(([i, m]) => block(WORK[i][0], tween(GRAPH[i], into[i], m), WORK[i][1], { a: g * (1 - ramp(m, 0.6, 1)), did: i === 3 ? ramp(s, 0.4, 1) : 1 }));
        block('out', tween(GRAPH[4], end, last), [WORK[4][1], 'the answer'], { a: g, did: ramp(o, 0.4, 1), turn: last });
    }
    cores(12, FIELD, () => true, full);
    big('4,096 at work', L - 6, 230, full);
}
function home(t) {
    const a = 1 - E(t, 55.4, 0.5), m = ramp(t, 52.7, 54.2), ran = (step) => ramp(t, 54.1 + step * 0.35, 54.45 + step * 0.35), end = E(t, 56.2, 0.6);
    A *= a;
    frame(E(t, 52, 0.4) * (1 - ramp(m, 0, 0.4)));
    graph(m, [0, 0, 0, 1, 2].map(ran), [0.5, 0.5, 1.5, 1.5].map(ran), E(t, 52, 0.4));
    A = 1;
    logo((1920 - 760) / 2, 270, 760, end);
    big('The program is the graph.', 960, 760, E(t, 57.2, 0.6), INK, 84, 'center');
}

// ---- the scenes, with what is said over them: when, for how long, in English and in Chinese ----

// `joined` scenes go on from the last picture of the one before; the others fade in over a moment.
const SCENES = [
    { name: 'hardware', from: 0, to: 11.7, draw: hardware, say: [[0.6, 1.5, 'Hardware went parallel.', '硬件走向了并行。'], [3.0, 3.0, 'Thousands of cores. Chips built for a single job.', '成千上万个核心，只为一件事而造的芯片。'], [6.6, 2.0, 'And AI found work for all of them.', 'AI 让它们全都忙了起来。'], [9.1, 1.9, 'Now look at how we tell them what to do.', '再看看，我们是怎么指挥它们的。']] },
    { name: 'slit', from: 0, to: 12.8, draw: slit, say: [[0.3, 2.9, 'One line. Then the next. Then the next.', '一行，再一行，再一行。'], [3.8, 4.1, 'In 1978, John Backus called it word-at-a-time programming.', '1978 年，John Backus 把这叫作“一次一个字”的编程。'], [8.4, 1.6, 'He led the team that built Fortran.', 'Fortran 正是他带队做的。'], [10.6, 1.4, 'We never really stopped.', '而我们，一直没真正停下。']] },
    { name: 'read', from: 0, to: 22, draw: reading, say: [[0.5, 1.8, 'This is attention.', '这是注意力机制。'], [3.2, 3.7, 'A few lines of code, at the heart of today’s language models.', '短短几行代码，今天的语言模型都以它为核心。'], [7.4, 1.9, 'The machine takes it from top to bottom.', '机器从上往下，一行一行地做。'], [11.6, 1.2, 'But look at these three.', '但是看这三行。'], [13.0, 1.8, 'None of them needs the others.', '谁都不需要另外两行的结果。', true], [15.5, 1.8, 'They could all happen at the same time.', '它们完全可以同时进行。'], [18.0, 1.7, 'The math always knew that.', '数学一直知道这一点。'], [19.95, 1.8, 'The code just had no way to say it.', '只是代码没有办法说出来。', true]] },
    { name: 'two', from: 0, to: 21.2, draw: two, say: [[0.4, 2.1, 'So we built tools to win the graph back.', '于是我们造出工具，想把图找回来。'], [3.1, 2.5, 'They trace your code, and write down what they see.', '它们跟踪代码，记下看到的一切。'], [6.6, 2.6, 'This print runs once, while the tool is watching.', '这行 print 只在被盯着的时候执行一次。'], [9.67, 0.9, 'Then it’s gone.', '之后就消失了。', true], [11.2, 1.6, 'This branch depends on the data.', '这个分支取决于数据。'], [13.25, 1.3, 'The trace can’t follow it.', '跟踪走不下去。', true], [15.4, 1.5, 'Now you have two programs.', '现在，你有了两个程序。'], [17.7, 1.1, 'The one you wrote.', '你写的那个，'], [19.05, 1.6, 'And the one that runs.', '和在跑的那个。', true]] },
    { name: 'turn', from: 51.8, to: 59.6, draw: turn, say: [[52.1, 1.5, 'What if there were only one?', '如果只有一个呢？'], [54.4, 2.6, 'This is Camel. A graph-native language.', '这是 Camel，一门图原生的语言。'], [57.8, 1.5, 'You write the same program.', '你写的还是同一个程序。']] },
    { name: 'run', from: 24.75, to: 51.2, joined: true, draw: running, say: [[24.9, 2.0, 'But the words are only how you write it.', '但文字只是书写的方式。'], [27.05, 1.5, 'What you have written is this.', '你写下的，其实是这张图。', true], [29.4, 0.9, 'Let’s run it.', '让它跑起来。'], [31.0, 2.2, 'q, k and v go together.', 'q、k、v 一起出发。'], [33.5, 1.2, 'Nothing holds them back.', '没有什么拦着它们。', true], [35.3, 4.1, 'The scores need q and k, so they wait for those two, and nothing else.', '分数要用到 q 和 k，所以等这两个，也只等这两个。'], [40.1, 2.5, 'Softmax turns the scores into weights.', 'softmax 把分数变成权重。'], [43.2, 3.1, 'And v, ready all along, is finally used.', '早就准备好的 v，终于派上用场。'], [47.0, 2.3, 'No first line. No last.', '没有第一行，也没有最后一行。'], [49.6, 1.3, 'Only what depends on what.', '只有谁依赖谁。', true]] },
    { name: 'count', from: 0, to: 8.4, joined: true, draw: counting, say: [[0.5, 2.0, 'One by one, that was five steps.', '一个接一个，要五步。'], [3.0, 1.4, 'Now it is three.', '现在只要三步。'], [5.4, 2.2, 'The same work. Just less waiting.', '活一样多，只是少了等待。']] },
    { name: 'same', from: 0, to: 6.7, draw: same, say: [[0.4, 2.4, 'Rename a variable. Same graph.', '改个变量名，图不变。'], [3.8, 2.4, 'Swap two lines. Same graph.', '对调两行，图不变。']] },
    { name: 'order', from: 128.4, to: 138.9, draw: order, say: [[128.8, 2.7, 'And where order does matter, it’s in the graph as well.', '真正需要先后的地方，图里也有。'], [132.0, 3.8, 'Write a file, then read it back: the read waits for the write.', '写一个文件再读回来：读要等写。'], [136.4, 2.0, 'Printing a line waits for neither.', '打印一行字，谁也不用等。']] },
    { name: 'branch', from: 84.5, to: 94.7, draw: branch, say: [[85.0, 1.2, 'What about an if?', '那 if 呢？'], [87.0, 1.6, 'Both roads are in the graph.', '两条路都在图里。'], [89.2, 1.8, 'Only the one that’s needed will run.', '只有需要的那条会执行。'], [92.0, 2.0, 'A new number simply takes the other.', '换一个数，就走另一条。']] },
    { name: 'value', from: 94.7, to: 114.5, draw: handed, say: [[95.0, 1.6, 'And a graph is a value.', '而且，图是一个值。'], [97.15, 1.5, 'You can hand it to a function.', '可以把它交给一个函数。', true], [99.3, 3.6, 'grad takes this graph, and returns another: the way back.', 'grad 接过这张图，交回另一张：往回走的路。'], [103.4, 1.6, 'With both roads still in it.', '两条路仍然都在。'], [105.6, 3.2, 'vmap takes that one, and makes room for a whole batch.', 'vmap 再接过它，让它装下整批数据。'], [109.5, 1.6, 'No special machinery.', '没有特殊的机关。'], [111.3, 2.6, 'Just functions, from one graph to the next.', '只是函数，从一张图到下一张图。', true]] },
    { name: 'faster', from: 114.6, to: 128.0, draw: faster, say: [[115.0, 2.0, 'Making it faster is a function, too.', '让它更快，也是一个函数。'], [117.7, 2.8, 'Write down what may change, and it happens everywhere.', '写下什么可以改，处处都会改。'], [121.6, 1.2, 'And running in parallel?', '那并行呢？'], [123.15, 1.0, 'You don’t have to ask.', '不用你开口。', true], [124.9, 1.5, 'Whatever isn’t waiting, goes.', '不用等的，就直接走。']] },
    { name: 'cores', from: 0, to: 12, draw: hardwareAgain, say: [[0.4, 3.8, 'On a CPU. On a GPU. The program stays the same.', 'CPU 也好，GPU 也好，程序不变。'], [5.0, 2.2, 'Every answer replaces the work behind it.', '每个答案，替换掉得出它的那份计算。'], [7.9, 1.3, 'Until there’s no work left.', '直到无事可做。'], [10.2, 1.3, 'The hardware changed.', '硬件变了。']] },
    { name: 'home', from: 52, to: 61.6, draw: home, say: [[52.4, 1.5, 'So we changed the language.', '所以我们换了语言。'], [56.5, 2.3, 'Camel. The program is the graph.', 'Camel，程序就是图。']] },
];
let LENGTH = 0;
for (const scene of SCENES) { scene.at = LENGTH; LENGTH += scene.to - scene.from; }
SCENES.forEach((s, i) => { s.held = SCENES[i + 1]?.joined; });
const SAY = SCENES.flatMap(({ at, from, say }) => say.map(([start, ...rest]) => [start - from + at, ...rest]));

function draw(t) {
    const s = SCENES.findLast((k) => t >= k.at) || SCENES[0], u = t - s.at + s.from;
    c.globalAlpha = 1;
    c.fillStyle = BG;
    c.fillRect(0, 0, 1920, 1080);
    A = (s.joined ? 1 : ramp(u, s.from, s.from + 0.25)) * (s.held || s.name === 'home' ? 1 : 1 - ramp(u, s.to - 0.25, s.to));
    s.draw(u);
    A = 1;
    const said = SAY.findLast(([at]) => t >= at - 0.05), next = SAY[SAY.indexOf(said) + 1];
    if (said && t < Math.min(said[0] + said[1] + 1.2, next ? next[0] - 0.05 : Infinity)) text(said[3], 960, 1022, { font: '500 34px "PingFang SC", "Microsoft YaHei UI", "Noto Sans SC", sans-serif', fill: DIM, align: 'center' });
}
async function load(root = '..') {
    const face = async (name, file, weight) => document.fonts.add(await new FontFace(name, `url(${root}/${file})`, { weight }).load());
    const image = new Image();
    image.src = `${root}/../assets/brand/camel-wordmark.svg`;
    await Promise.all([face('Head', 'stills/fonts/inter.ttf', '100 900'), face('Code', 'attention/fonts/mono.ttf', '400'), face('Code', 'attention/fonts/mono-bold.ttf', '700'), image.decode().then(() => { mark = image; })]);
}
