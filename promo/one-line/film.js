// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The picture, as a pure function of time: draw(ctx, t) paints the 1920x1080 frame at second t.
// White is the program. It starts as a band one line tall and ends as the whole screen.
// Orange is what is being looked at or run, and nothing else.
const W = 1920, H = 1080, LENGTH = 40;
const INK = '#000', PAPER = '#fff', HOT = '#ff4b14', DIM = '#8a8a8a';
const MONO = '"Cascadia Mono", Consolas, monospace', SANS = '"Segoe UI", Arial, sans-serif', HAN = '"Microsoft YaHei", sans-serif';

const clamp = (x) => Math.min(1, Math.max(0, x));
const ramp = (t, a, b) => clamp((t - a) / (b - a));
const out = (x) => 1 - Math.pow(1 - x, 4);
const inOut = (x) => (x < 0.5 ? 8 * x ** 4 : 1 - Math.pow(-2 * x + 2, 4) / 2);
const mix = (a, b, x) => a + (b - a) * x;

const CAPTIONS = [
    [0.2, 3.1, 'So we built tools to win the graph back.', '于是我们造出工具，想把图找回来。'],
    [3.3, 6.5, 'They trace your code, and write down what they see.', '它们跟踪你的代码，记下看到的一切。'],
    [6.8, 9.1, 'This print runs once, while the tool is watching.', '这行 print 只在被盯着的时候执行一次。'],
    [9.4, 11.5, 'Then it’s gone.', '之后，它就消失了。'],
    [11.8, 13.7, 'This branch depends on the data.', '这个分支取决于数据。'],
    [13.9, 16.2, 'The trace can’t follow it.', '跟踪走不下去。'],
    [16.6, 18.5, 'Now you have two programs.', '现在，你有了两个程序。'],
    [18.8, 20.3, 'The one you wrote.', '你写的那个。', W / 4],
    [20.5, 22.3, 'And the one that runs.', '和在跑的那个。', (W * 3) / 4],
    [24.2, 26.4, 'What if there were only one?', '如果只有一个呢？'],
    [27.0, 30.0, 'This is Camel. A graph-native language.', '这是 Camel，一门图原生的语言。'],
    [30.4, 34.0, 'You write variables, functions, branches, loops.', '你照常写变量、函数、分支、循环。'],
    [34.6, 39.4, 'What you’ve written is a graph.', '你写下的，就是一张图。'],
];

function text(c, s, x, y, size, color, { font = MONO, weight = 400, align = 'left' } = {}) {
    c.font = `${weight} ${size}px ${font}`;
    c.fillStyle = color;
    c.textAlign = align;
    c.textBaseline = 'middle';
    c.fillText(s, x, y);
    return c.measureText(s).width;
}

function line(c, a, b, color, width, grow = 1, dash = []) {
    if (grow <= 0) return;
    c.strokeStyle = color;
    c.lineWidth = width;
    c.setLineDash(dash);
    c.beginPath();
    c.moveTo(a[0], a[1]);
    c.lineTo(mix(a[0], b[0], grow), mix(a[1], b[1], grow));
    c.stroke();
    c.setLineDash([]);
}

// ---- a traced graph, white on black ----

const STEP = {
    nodes: { x: [0, 0, 'x'], w: [0, 150, 'w'], mul: [260, 75, '@'], relu: [520, 75, 'relu'], sum: [780, 75, 'sum'] },
    edges: [['x', 'mul'], ['w', 'mul'], ['mul', 'relu'], ['relu', 'sum']],
    born: { x: 3.4, w: 3.7, mul: 4.1, relu: 5.4, sum: 8.6 },
};
const ROUTE = {
    nodes: { x: [0, 75, 'x'], sum: [260, 75, 'sum'], gt: [520, 75, '> 0'] },
    edges: [['x', 'sum'], ['sum', 'gt']],
    born: { x: 12.0, sum: 12.6, gt: 12.9 },
};

function graph(c, g, x, y, t, { scale = 1, run = -1, all = false } = {}) {
    const at = (n) => [x + g.nodes[n][0] * scale, y + g.nodes[n][1] * scale];
    const shown = (n) => (all ? 1 : out(ramp(t, g.born[n], g.born[n] + 0.35)));
    const hot = (n) => run >= 0 && Math.abs(run * 1000 - g.nodes[n][0]) < 190;
    for (const [a, b] of g.edges) line(c, at(a), at(b), PAPER, 3 * scale, shown(b));
    for (const n of Object.keys(g.nodes)) {
        const s = shown(n);
        if (!s) continue;
        const [px, py] = at(n);
        const r = (n === 'relu' || n === 'sum' || n === 'gt' ? 58 : 42) * scale * s;
        c.fillStyle = hot(n) ? HOT : INK;
        c.strokeStyle = hot(n) ? HOT : PAPER;
        c.lineWidth = 3 * scale;
        c.beginPath();
        c.arc(px, py, r, 0, 7);
        c.fill();
        c.stroke();
        text(c, g.nodes[n][2], px, py, 32 * scale * s, PAPER, { align: 'center' });
    }
    return at;
}

// ---- the band: one line at a time ----

const LINES = [
    [0.0, 1, '@jax.jit'],
    [1.5, 2, 'def step(x):'],
    [3.3, 3, '    h = x @ w'],
    [5.0, 4, '    y = relu(h)'],
    [6.7, 5, '    print("y =", y)'],
    [8.4, 6, '    return y.sum()'],
    [9.3, 9, 'step(batch_1)'],
    [9.75, 10, 'step(batch_2)'],
    [10.2, 11, 'step(batch_3)'],
    [10.65, 12, 'step(batch_4)'],
    [11.1, 13, 'step(batch_5)'],
    [11.7, 16, 'def route(x):'],
    [12.4, 17, '    if x.sum() > 0:'],
];
const BAND = 176, MID = 470;

function finder(c, x, y, w, h, color) {
    const k = 30;
    c.strokeStyle = color;
    c.lineWidth = 7;
    for (const [sx, sy] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
        const px = x + sx * w, py = y + sy * h;
        c.beginPath();
        c.moveTo(px + (sx ? -k : k), py);
        c.lineTo(px, py);
        c.lineTo(px, py + (sy ? -k : k));
        c.stroke();
    }
}

function tracing(c, t) {
    c.fillStyle = INK;
    c.fillRect(0, 0, W, H);
    c.fillStyle = PAPER;
    c.fillRect(0, MID - BAND / 2, W, BAND);

    // the paper advances one line, like a typewriter
    const i = LINES.findLastIndex((l) => l[0] <= t);
    const roll = out(ramp(t, LINES[i][0], LINES[i][0] + 0.16));
    const stuck = t > 13.3;
    c.save();
    c.beginPath();
    c.rect(0, MID - BAND / 2, W, BAND);
    c.clip();
    for (const j of [i - 1, i]) {
        if (j < 0) continue;
        const y = MID + (j === i ? 1 - roll : -roll) * BAND;
        text(c, String(LINES[j][1]), 190, y, 44, DIM, { align: 'right' });
        text(c, LINES[j][2], 270, y, 84, INK);
    }
    c.restore();

    c.font = `400 84px ${MONO}`;
    const src = LINES[i][2], lead = src.length - src.trimStart().length, cw = c.measureText('m').width;
    const shake = stuck ? Math.sin(t * 90) * 9 * (1 - ramp(t, 13.3, 13.9)) : 0;
    finder(c, 270 + lead * cw - 26 + shake, MID - 66, (src.length - lead) * cw * roll + 52, 132, HOT);

    if (t < 11.7) {
        // what the tool wrote down, and what the console showed
        const run = t >= 9.3 ? ((t - 9.3) % 0.45) / 0.45 : -1;
        graph(c, STEP, 420, 650, t, { run, scale: 1.25 });
        if (t > 7.1) text(c, 'y = Traced<float32[8,4]>', 270, 130, 46, t < 9.3 ? HOT : DIM);
        const runs = clamp((t - 9.3) / 2.25) * 5;
        for (let k = 0; k < Math.ceil(runs); k++) {
            text(c, `run ${k + 1}`, 270 + k * 290, 230, 46, PAPER);
            text(c, '(no output)', 270 + k * 290, 280, 26, DIM);
        }
    } else {
        const at = graph(c, ROUTE, 420, 650, t, { scale: 1.25 });
        const [px, py] = at('gt');
        for (const s of [-1, 1]) line(c, [px + 70, py + s * 24], [px + 380, py + s * 100], stuck ? HOT : PAPER, 3, out(ramp(t, 13.1, 13.5)), [5, 14]);
        if (stuck) {
            text(c, '?', px + 460, py, 130, HOT, { weight: 600, align: 'center' });
            text(c, 'TracerBoolConversionError', 270, 215, 84, HOT, { weight: 600 });
        }
    }
}

// ---- two programs ----

const WRITTEN = ['@jax.jit', 'def step(x):', '    h = x @ w', '    y = relu(h)', '    print("y =", y)', '    return y.sum()'];

function split(c, t) {
    const open = out(ramp(t, 16.5, 16.85));
    c.fillStyle = INK;
    c.fillRect(0, 0, W, H);
    // the band tears: its left half grows into a page, its right half goes dark
    const half = mix(BAND / 2, H, open);
    c.fillStyle = PAPER;
    c.fillRect(0, MID - half, W / 2, half * 2);
    c.fillRect(W / 2, MID - (BAND / 2) * (1 - open), W / 2, BAND * (1 - open));
    c.save();
    c.globalAlpha = ramp(t, 16.65, 16.85);
    WRITTEN.forEach((s, k) => {
        const lost = s.includes('print');
        text(c, s, 120, 250 + k * 84, 52, lost && t > 18.8 ? HOT : INK, { weight: lost && t > 18.8 ? 700 : 400 });
    });
    const run = t > 20.5 ? ((t - 20.5) % 0.6) / 0.6 : -1;
    graph(c, STEP, 1060, 390, t, { all: true, scale: 0.96, run });
    c.restore();
    c.fillStyle = HOT;
    // it stops above the caption
    c.fillRect(W / 2 - 5, MID - MID * open, 10, (MID + 420) * open);
}

// ---- one program ----

function wordmark(c, t) {
    const s = mix(1.12, 1, out(ramp(t, 26.6, 27.4)));
    c.save();
    c.translate(W / 2, MID);
    c.scale(s, s);
    if (mark.complete && mark.naturalWidth) c.drawImage(mark, -790, -215, 430, 430);
    text(c, 'Camel', -320, 0, 400, INK, { font: SANS, weight: 700 });
    c.restore();
}
const mark = new Image();
mark.src = '../logo/vector/camel-mark.svg';

// One line of code per form; arcs join the tokens that depend on each other.
const FORMS = [
    [30.4, 'let q = x @ m.wq', [[8, 10], [12, 10, 4], [10, 4]]],
    [31.35, 'func add(a: int, b: int) => int { a + b }', [[9, 34], [17, 38], [34, 36], [38, 36]]],
    [32.2, 'if a < 1.0 then near else far', [[3, 5], [7, 5], [5, 17], [5, 27]]],
    [33.05, 'loop h = h0 for x in xs do cell(h, x)', [[9, 5], [21, 16], [5, 32], [16, 35], [28, 5]]],
];

function forms(c, t) {
    const [t0, src, arcs] = FORMS[FORMS.findLastIndex((f) => f[0] <= t)];
    const size = Math.min(130, 1640 / (src.length * 0.586));
    c.font = `400 ${size}px ${MONO}`;
    const cw = c.measureText('m').width, x0 = (W - cw * src.length) / 2;
    const used = new Set(arcs.flatMap((a) => a.slice(0, 2)));
    text(c, src, x0, MID, size, INK, { weight: 600 });
    arcs.forEach(([a, b], k) => {
        const g = out(ramp(t, t0 + 0.08 + k * 0.07, t0 + 0.4 + k * 0.07));
        const xa = x0 + (a + 0.5) * cw, xb = x0 + (b + 0.5) * cw, up = k % 2 ? 1 : -1;
        const y = MID + up * size * 0.62, bend = up * (60 + Math.abs(xb - xa) * 0.32);
        c.strokeStyle = INK;
        c.lineWidth = 5;
        c.beginPath();
        for (let s = 0; s <= 40 * g; s++) {
            const u = s / 40;
            c.lineTo(mix(xa, xb, u), y + bend * 4 * u * (1 - u) * 0.75);
        }
        c.stroke();
    });
    for (const p of used) {
        for (const up of [-1, 1]) {
            if (!arcs.some((a, k) => (k % 2 ? 1 : -1) === up && a.slice(0, 2).includes(p))) continue;
            c.fillStyle = INK;
            c.beginPath();
            c.arc(x0 + (p + 0.5) * cw, MID + up * size * 0.62, 9, 0, 7);
            c.fill();
        }
    }
}

const SOURCE = [
    'with <m: Attention>',
    'func attention(x: Tensor) => Tensor {',
    '    let q = x @ m.wq',
    '    let k = x @ m.wk',
    '    let v = x @ m.wv',
    '    return softmax(q @ transpose(k) / m.scale) @ v',
    '}',
];
// id: line, column, length, then its place in the graph
const TOKENS = {
    m: [0, 6, 1, 250, 120], x: [1, 15, 1, 250, 640],
    q: [2, 8, 1, 560, 290], k: [3, 8, 1, 560, 470], v: [4, 8, 1, 560, 760],
    transpose: [5, 23, 9, 860, 470], dot: [5, 21, 1, 1110, 290], div: [5, 36, 1, 1310, 120],
    softmax: [5, 11, 7, 1520, 330], out: [5, 47, 1, 1720, 590],
};
const FLOW = [
    ['m', 'q'], ['m', 'k'], ['m', 'v'], ['x', 'q'], ['x', 'k'], ['x', 'v'], ['q', 'dot'], ['k', 'transpose'],
    ['transpose', 'dot'], ['dot', 'div'], ['m', 'div'], ['div', 'softmax'], ['softmax', 'out'], ['v', 'out'],
];
const SIZE = 56, LEAD = 88;

function attention(c, t) {
    c.font = `400 ${SIZE}px ${MONO}`;
    const cw = c.measureText('m').width, x0 = (W - cw * 50) / 2, y0 = MID - 3 * LEAD;
    // the letters themselves leave the page, stand as a graph, and come back
    const names = Object.keys(TOKENS);
    const away = (i) => inOut(ramp(t, 34.7 + i * 0.045, 35.6 + i * 0.045)) * (1 - inOut(ramp(t, 37.3 + i * 0.03, 38.2 + i * 0.03)));
    const pos = {}, how = {};
    names.forEach((n, i) => {
        const [l, col, len, gx, gy] = TOKENS[n], a = away(i);
        how[n] = a;
        pos[n] = [mix(x0 + (col + len / 2) * cw, gx, a), mix(y0 + l * LEAD, gy, a)];
    });
    const far = how.out;

    SOURCE.forEach((s, l) => {
        const appear = t < 30.4 ? out(ramp(t, 28.5 + l * 0.05, 28.8 + l * 0.05)) : 1;
        c.globalAlpha = appear * mix(1, 0.07, how.k);
        // leave a hole where each graph token sits; the token is drawn on its own
        const chars = [...s];
        for (const n of names) if (TOKENS[n][0] === l) chars.fill(' ', TOKENS[n][1], TOKENS[n][1] + TOKENS[n][2]);
        text(c, chars.join(''), x0, y0 + l * LEAD, SIZE, INK);
        c.globalAlpha = appear;
        for (const n of names) {
            if (TOKENS[n][0] !== l || t >= 30.4) continue;
            text(c, s.substr(TOKENS[n][1], TOKENS[n][2]), pos[n][0], pos[n][1], SIZE, INK, { align: 'center' });
        }
        c.globalAlpha = 1;
    });
    if (t < 30.4) return;

    FLOW.forEach(([a, b], i) => {
        const g = out(ramp(t, 34.45 + i * 0.03, 34.95 + i * 0.03));
        c.globalAlpha = mix(0.3, 1, far);
        line(c, pos[a], pos[b], INK, mix(3, 5, far), g);
        c.globalAlpha = 1;
    });
    for (const n of names) {
        const [l, col, len] = TOKENS[n], a = how[n], w = len * cw;
        const r = mix(cw * 0.62, 56, a), half = Math.max(0, (w * mix(1, 0.94, a)) / 2 - r * 0.55);
        c.fillStyle = PAPER;
        c.strokeStyle = INK;
        c.lineWidth = 5 * a;
        c.beginPath();
        c.roundRect(pos[n][0] - r - half * (len > 1), pos[n][1] - r, 2 * r + 2 * half * (len > 1), 2 * r, r);
        c.fill();
        if (a > 0.02) c.stroke();
        text(c, SOURCE[l].substr(col, len), pos[n][0], pos[n][1], SIZE, INK, { align: 'center', weight: 600 });
    }
}

function one(c, t) {
    c.fillStyle = INK;
    c.fillRect(0, 0, W, H);
    // a hairline, and then the whole screen
    const wide = out(ramp(t, 24.4, 25.8)), tall = out(ramp(t, 26.5, 26.85));
    const h = mix(4, H * 2, tall);
    c.fillStyle = PAPER;
    if (wide) c.fillRect(W / 2 - (W / 2) * wide, MID - h / 2, W * wide, h);
    if (t < 26.6) return;
    if (t < 28.45) wordmark(c, t);
    else if (t < 30.4) attention(c, t);
    else if (t < 34.1) forms(c, t);
    else attention(c, t);
}

function captions(c, t) {
    const cue = CAPTIONS.find((q) => t >= q[0] && t < q[1]);
    if (!cue) return;
    const on = ramp(t, cue[0], cue[0] + 0.15);
    // difference with white: black on paper, white on ink, wherever the caption falls
    c.save();
    c.globalCompositeOperation = 'difference';
    c.globalAlpha = on;
    text(c, cue[2], cue[4] || W / 2, 946, 46, '#fff', { font: SANS, weight: 600, align: 'center' });
    text(c, cue[3], cue[4] || W / 2, 1008, 30, '#fff', { font: HAN, align: 'center' });
    c.restore();
}

function draw(c, t) {
    if (t < 16.5) tracing(c, t);
    else if (t < 22.4) split(c, t);
    else one(c, t);
    captions(c, t);
}
