// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A voice explains, the picture demonstrates, and lettering only labels. A pure function of time.
//
// Hardware went parallel, and programs are still written one line at a time. Tools trace the code to win its graph
// back, and there are two programs. In Camel there is one, and it is the graph. This file has the narration and the
// program the film is about, scaled dot-product attention; acts.js has the scenes around it. Every cell drawn is a
// number computed from the lines shown.
const BEAT = 0.5;
// The scenes in order. Each has a clock of its own, from one second to another, and says when in it a sentence starts,
// how long it takes, and whether it is said in one breath with the one before. The times are those of a voice, measured
// word by word, and the picture is cut to them.
const SCENES = [
    { name: 'hardware', from: 0, to: 11.9, draw: (t) => hardware(t), say: [
        [0.6, 1.5, 'Hardware went parallel.', '硬件走向了并行。'],
        [3.0, 3.0, 'Thousands of cores. Chips built for a single job.', '成千上万个核心，只为一件事而造的芯片。'],
        [6.6, 2.0, 'And AI found work for all of them.', 'AI 让它们全都忙了起来。'],
        [9.1, 1.9, 'Now look at how we tell them what to do.', '再看看，我们是怎么指挥它们的。'],
    ] },
    { name: 'slit', from: 0, to: 13, draw: (t) => slit(t), say: [
        [0.3, 2.9, 'One line. Then the next. Then the next.', '一行，再一行，再一行。'],
        [3.8, 4.1, 'In 1978, John Backus called it word-at-a-time programming.', '1978 年，John Backus 把这叫作“一次一个字”的编程。'],
        [8.4, 1.6, 'He led the team that built Fortran.', 'Fortran 正是他带队做的。'],
        [10.6, 1.4, 'We never really stopped.', '而我们，一直没真正停下。'],
    ] },
    { name: 'read', from: 0, to: 21.95, draw: (t) => attention(t), say: [
        [0.5, 1.8, 'This is attention.', '这是注意力机制。'],
        [3.2, 3.7, 'A few lines of code, at the heart of today’s language models.', '短短几行代码，今天的语言模型都以它为核心。'],
        [7.4, 1.9, 'The machine takes it from top to bottom.', '机器从上往下，一行一行地做。'],
        [11.6, 1.2, 'But look at these three.', '但是看这三行。'],
        [13.0, 1.8, 'None of them needs the others.', '谁都不需要另外两行的结果。', true],
        [15.5, 1.8, 'They could all happen at the same time.', '它们完全可以同时进行。'],
        [18.0, 1.7, 'The math always knew that.', '数学一直知道这一点。'],
        [19.95, 1.8, 'The code just had no way to say it.', '只是代码没有办法说出来。', true],
    ] },
    { name: 'two', from: 0, to: 21.4, draw: (t) => two(t), say: [
        [0.4, 2.1, 'So we built tools to win the graph back.', '于是我们造出工具，想把图找回来。'],
        [3.1, 2.5, 'They trace your code, and write down what they see.', '它们跟踪代码，记下看到的一切。'],
        [6.6, 2.6, 'This print runs once, while the tool is watching.', '这行 print 只在被盯着的时候执行一次。'],
        [9.67, 0.9, 'Then it’s gone.', '之后就消失了。', true],
        [11.2, 1.6, 'This branch depends on the data.', '这个分支取决于数据。'],
        [13.25, 1.3, 'The trace can’t follow it.', '跟踪走不下去。', true],
        [15.4, 1.5, 'Now you have two programs.', '现在，你有了两个程序。'],
        [17.7, 1.1, 'The one you wrote.', '你写的那个，'],
        [19.05, 1.6, 'And the one that runs.', '和在跑的那个。', true],
    ] },
    { name: 'turn', from: 52, to: 59.75, draw: (t) => turn(t), say: [
        [52.1, 1.5, 'What if there were only one?', '如果只有一个呢？'],
        [54.4, 2.6, 'This is Camel. A graph-native language.', '这是 Camel，一门图原生的语言。'],
        [57.8, 1.5, 'You write the same program.', '你写的还是同一个程序。'],
    ] },
    { name: 'run', from: 24.75, to: 51.2, draw: (t) => attention(t), say: [
        [24.9, 2.0, 'But the words are only how you write it.', '但文字只是书写的方式。'],
        [27.05, 1.5, 'What you have written is this.', '你写下的，其实是这张图。', true],
        [29.4, 0.9, 'Let’s run it.', '让它跑起来。'],
        [31.0, 2.2, 'q, k and v go together.', 'q、k、v 一起出发。'],
        [33.5, 1.2, 'Nothing holds them back.', '没有什么拦着它们。', true],
        [35.3, 4.1, 'The scores need q and k, so they wait for those two, and nothing else.', '分数要用到 q 和 k，所以等这两个，也只等这两个。'],
        [40.1, 2.5, 'Softmax turns the scores into weights.', 'softmax 把分数变成权重。'],
        [43.2, 3.1, 'And v, ready all along, is finally used.', '早就准备好的 v，终于派上用场。'],
        [47.0, 2.3, 'No first line. No last.', '没有第一行，也没有最后一行。'],
        [49.6, 1.3, 'Only what depends on what.', '只有谁依赖谁。', true],
    ] },
    { name: 'same', from: 0, to: 6.7, draw: (t) => same(t), say: [
        [0.4, 2.4, 'Rename a variable. Same graph.', '改个变量名，图不变。'],
        [3.8, 2.4, 'Swap two lines. Same graph.', '对调两行，图不变。'],
    ] },
    { name: 'order', from: 128.4, to: 138.7, draw: (t) => order(t), say: [
        [128.8, 2.7, 'And where order does matter, it’s in the graph as well.', '真正需要先后的地方，图里也有。'],
        [132.0, 3.8, 'Write a file, then read it back: the read waits for the write.', '写一个文件再读回来：读要等写。'],
        [136.4, 2.0, 'Printing a line waits for neither.', '打印一行字，谁也不用等。'],
    ] },
    { name: 'branch', from: 84.5, to: 94.7, draw: (t) => branch(t), say: [
        [85.0, 1.2, 'What about an if?', '那 if 呢？'],
        [87.0, 1.6, 'Both roads are in the graph.', '两条路都在图里。'],
        [89.2, 1.8, 'Only the one that’s needed will run.', '只有需要的那条会执行。'],
        [92.0, 2.0, 'A new number simply takes the other.', '换一个数，就走另一条。'],
    ] },
    { name: 'value', from: 94.7, to: 114.7, draw: (t) => handed(t), say: [
        [95.0, 1.6, 'And a graph is a value.', '而且，图是一个值。'],
        [97.15, 1.5, 'You can hand it to a function.', '可以把它交给一个函数。', true],
        [99.3, 3.6, 'grad takes this graph, and returns another: the way back.', 'grad 接过这张图，交回另一张：往回走的路。'],
        [103.4, 1.6, 'With both roads still in it.', '两条路仍然都在。'],
        [105.6, 3.2, 'vmap takes that one, and makes room for a whole batch.', 'vmap 再接过它，让它装下整批数据。'],
        [109.5, 1.6, 'No special machinery.', '没有特殊的机关。'],
        [111.3, 2.6, 'Just functions, from one graph to the next.', '只是函数，从一张图到下一张图。', true],
    ] },
    { name: 'faster', from: 114.7, to: 128.3, draw: (t) => faster(t), say: [
        [115.0, 2.0, 'Making it faster is a function, too.', '让它更快，也是一个函数。'],
        [117.7, 2.8, 'Write down what may change, and it happens everywhere.', '写下什么可以改，处处都会改。'],
        [121.6, 1.2, 'And running in parallel?', '那并行呢？'],
        [123.15, 1.0, 'You don’t have to ask.', '不用你开口。', true],
        [124.9, 1.5, 'Whatever isn’t waiting, goes.', '不用等的，就直接走。'],
    ] },
    { name: 'cores', from: 0, to: 12, draw: (t) => cores(t), say: [
        [0.4, 3.8, 'On a CPU. On a GPU. The program stays the same.', 'CPU 也好，GPU 也好，程序不变。'],
        [5.0, 2.2, 'Every answer replaces the work behind it.', '每个答案，替换掉得出它的那份计算。'],
        [7.9, 1.3, 'Until there’s no work left.', '直到无事可做。'],
        [10.2, 1.3, 'The hardware changed.', '硬件变了。'],
    ] },
    { name: 'home', from: 52, to: 61.6, draw: (t) => attention(t), say: [
        [52.4, 1.5, 'So we changed the language.', '所以我们换了语言。'],
        [56.5, 2.3, 'Camel. The program is the graph.', 'Camel，程序就是图。'],
    ] },
];
let LENGTH = 0;
for (const scene of SCENES) { scene.at = LENGTH; LENGTH += scene.to - scene.from; }
const playing = (t) => { const scene = SCENES.findLast((k) => t >= k.at); return [scene, t - scene.at + scene.from]; };
const SAY = SCENES.flatMap(({ at, from, say }) => say.map(([start, ...rest]) => [start - from + at, ...rest]));
const CUE = { read: 6.0, machine: 7.95, steps: [7.95, 8.5, 9.0, 9.55, 10.1, 10.55, 10.95], stop: 11.55, three: 12.3, apart: 13.4, same: 16.75, math: 17.8, knew: 19.15, named: 20.15, struck: 21.05, page: 21.95, lift: 27.25, run: 30, whole: 47, back: 52, home: 54.2, title: 56.4, name: 59, end: 61.4 };
const LIFT = 1.25, RETURN = 1; // seconds of film for one of the graph's, out of the page and back into it
// The graph keeps its own clock: from 6 to 8 it is taken out of the page, from 8 to 13 it runs, from 13 to 14 it runs
// again in one sweep. The voice sets its speed: a step is worked while it is being told.
const TOLD = [[CUE.lift, 6], [CUE.lift + 2 * LIFT, 8], [CUE.run, 8], [32.2, 8.5], [35.1, 9.5], [36.8, 10], [39.8, 11], [40.35, 11.5], [42.8, 12], [44.2, 12.25], [45.4, 12.5], [CUE.whole, 13], [50.4, 14]];
function follow(x, a, b) {
    if (x <= TOLD[0][a]) return TOLD[0][b];
    for (let i = TOLD.length - 1; i > 0; i--) if (x >= TOLD[i - 1][a]) return mix(TOLD[i - 1][b], TOLD[i][b], TOLD[i][a] === TOLD[i - 1][a] ? 1 : ramp(x, TOLD[i - 1][a], TOLD[i][a]));
}
const clock = (t) => (t < CUE.back ? follow(t, 0, 1) : Math.max(6, 8 - (t - CUE.back) / RETURN)), film = (g) => follow(g, 1, 0);
const PAPER = '#faf6ee', TYPE = '#242c49', LIT = '#ee6428', TEAL = '#17767a', CARD = '#fffcf5', DIM = '#858093';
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
const PYTHON = [
    'class Attention(nn.Module):',
    '    def forward(self, x):',
    '        q = x @ self.wq',
    '        k = x @ self.wk',
    '        v = x @ self.wv',
    '        score = q @ k.T / self.scale',
    '        return softmax(score, -1) @ v',
    '',
];
const KEYWORD = /^(with|func|let|return|class|def|if|then|else|rule)$/;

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
const HUE = { x: TYPE, q: '#17767a', k: '#4b55c4', v: '#c23e6b', kt: '#4b55c4', dot: '#31659f', scaled: '#31659f', soft: '#6a4bb0', out: '#8f3f8c' };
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
// a name has the colour its value has in the graph
const hue = (word) => (KEYWORD.test(word) ? '#6a4bb0' : /^(Tensor|float|Attention|Module)$/.test(word) ? '#17767a' : { q: HUE.q, query: HUE.q, k: HUE.k, v: HUE.v, wq: HUE.q, wk: HUE.k, wv: HUE.v }[word] || (/^["'“\d]/.test(word) ? '#a8662a' : TYPE));
// a line of code; color(word, column) may return null to leave a word out
function code(s, x, y, px, color) {
    for (const m of s.matchAll(/\S+?(?=[.:(){}<>\s]|$)|[.:(){}<>]/g)) {
        let col = color(m[0], m.index);
        if (col === TYPE || col === 'rgb(36,44,73)') col = hue(m[0]);
        if (col) text(m[0], x + m.index * ADV * px, y, px, col, KEYWORD.test(m[0]) ? 'mono-bold' : 'mono');
    }
}
const blend = (a, b, x) => `rgb(${[1, 3, 5].map((i) => Math.round(mix(parseInt(a.substr(i, 2), 16), parseInt(b.substr(i, 2), 16), x))).join(',')})`;
// paper: lighter where the light falls, with a grain; a card lies on it and has a soft shadow
let paper;
function ground() {
    if (!paper) {
        paper = Object.assign(document.createElement('canvas'), { width: 1920, height: 1080 });
        const g = paper.getContext('2d'), light = g.createRadialGradient(820, 330, 100, 960, 540, 1250);
        light.addColorStop(0, '#fffefb');
        light.addColorStop(0.55, PAPER);
        light.addColorStop(1, '#f3ebdf');
        const tile = Object.assign(document.createElement('canvas'), { width: 256, height: 256 }), into = tile.getContext('2d'), dots = into.createImageData(256, 256);
        for (let i = 0, v = 7; i < 65536; i++) { v = (v * 16807) % 2147483647; dots.data.set([92, 66, 40, (v % 100) / 14], i * 4); }
        into.putImageData(dots, 0, 0);
        const wash = (x, y, r, color) => { const w = g.createRadialGradient(x, y, 0, x, y, r); w.addColorStop(0, rgba(color, 0.055)); w.addColorStop(1, rgba(color, 0)); return w; };
        for (const fill of [light, wash(1800, 60, 900, '#4fb3c4'), wash(120, 1060, 900, '#c23e6b'), wash(1700, 1080, 700, '#f2a03c'), g.createPattern(tile, 'repeat')]) { g.fillStyle = fill; g.fillRect(0, 0, 1920, 1080); }
    }
    c.drawImage(paper, 0, 0);
}
// a card casts two shadows, a tight one where it touches the paper and a wide one from the light above; lift is its size
function cast(shape, lift, alpha = 1, fill = CARD) {
    const scale = c.getTransform().d;
    c.save();
    c.globalAlpha *= alpha;
    c.fillStyle = fill;
    for (const [dark, blur, down] of [[0.13, 2.2, 1.3], [0.1, 0.5, 0.22]]) {
        c.shadowColor = `rgba(70,48,66,${dark})`;
        c.shadowBlur = blur * lift * scale;
        c.shadowOffsetY = down * lift * scale;
        shape();
        c.fill();
    }
    c.restore();
}
function panel(x, y, w, h, alpha = 1, r = 18) {
    if (alpha > 0) cast(() => { c.beginPath(); c.roundRect(x, y, w, h, r); }, 24, alpha);
}
function card(x0, y0, x1, y1, z = 0) {
    const k = project((x0 + x1) / 2, (y0 + y1) / 2, z)[2];
    cast(() => corners(x0, y0, x1, y1, z, c, 0.6 * k), clamp(1.15 * k, 2, 30));
}

// ---- the page ----

const PAGE = { x: 190, y: 150, px: 64, pitch: 100 };
const cell = (l, col) => [PAGE.x + col * ADV * PAGE.px, PAGE.y + l * PAGE.pitch];
const RESULT = { 2: 'q', 3: 'k', 4: 'v', 5: 'scaled', 6: 'out' };
const leaf = (alpha = 1) => panel(56, 58, 1808, 850, alpha, 22);
// the bar on a line that is being worked: warm, with a little depth
const glowing = (y) => { const g = c.createLinearGradient(0, y - 68, 0, y - 68 + PAGE.pitch); g.addColorStop(0, '#f4783a'); g.addColorStop(1, '#e9582a'); return g; };
// the value a line has made, small, at the end of the line
function value(n, l, at, t) {
    const [m] = NODES[n], s = 10, x0 = 1816 - m[0].length * s, y0 = cell(l, 0)[1] - 48, cool = ramp(t, at + 0.5, at + 1.6);
    if (t < at) return;
    m.forEach((row, i) => row.forEach((v, j) => {
        const e = out(ramp(t, at + j * 0.02, at + j * 0.02 + 0.2)), a = 4.6 * Math.sqrt(Math.abs(v) / PEAK[n]) * e;
        c.fillStyle = blend(LIT, HUE[n], cool);
        c.fillRect(x0 + j * s + 5 - a, y0 + i * s + 5 - a, 2 * a, 2 * a);
    }));
}
const spot = (l, col, len = 1) => { const [x, y] = cell(l, col); return [x + (len * ADV * PAGE.px) / 2, y - 20]; };
function page(t) {
    ground();
    // from one word out to the whole program; later a step closer to the three lines
    const away = inout(ramp(t, 0.9, 4.1)), near = t < CUE.math ? inout(ramp(t, CUE.three - 0.5, CUE.three + 1.6)) : 0;
    const word = spot(0, 6, 9), z = Math.exp(mix(Math.log(4.4), 0, away)) * mix(1, 1.08, near), fx = mix(word[0], 960, away), fy = mix(mix(word[1], 540, away), 500, near);
    c.save();
    glow.save();
    for (const g of [c, glow]) { g.translate(960, 540); g.scale(z, z); g.translate(-fx, -fy); }

    leaf();
    c.save();
    c.beginPath();
    c.roundRect(56, 58, 1808, 850, 22);
    c.clip();
    const step = t < CUE.machine || t >= CUE.math ? -1 : CUE.steps.filter((s) => t >= s).length - 1, all = t >= CUE.same && t < CUE.math;
    const three = t >= CUE.math ? 0 : inout(ramp(t, CUE.three - 0.25, CUE.three + 0.25)), stopped = ramp(t, CUE.stop, CUE.stop + 0.35);
    if (step >= 0 && !all && stopped < 1) {
        const from = Math.max(0, step - 1), y = mix(cell(from, 0)[1], cell(step, 0)[1], out(ramp(t, CUE.steps[step], CUE.steps[step] + 0.3)));
        c.globalAlpha = (1 - stopped) * out(ramp(t, CUE.machine, CUE.machine + 0.3));
        c.fillStyle = glowing(y);
        c.fillRect(-300, y - 68, 2600, PAGE.pitch);
        c.globalAlpha = 1;
    }
    if (all) for (const l of [2, 3, 4]) { c.fillStyle = glowing(cell(l, 0)[1]); c.fillRect(56, cell(l, 0)[1] - 66, 1808 * out(ramp(t, CUE.same, CUE.same + 0.55)), PAGE.pitch - 4); }
    if (t > CUE.apart && !all && t < CUE.math) for (const l of [2, 3, 4]) {
        // down the gap before each x: from the one the function is given to the three that use it
        const p = cell(1, 22.5), gap = cell(l, 11.45), use = cell(l, 11.95), turn = p[1] + 30, e = inout(ramp(t, CUE.apart, CUE.apart + 1));
        for (const g of [c, glow]) {
            g.strokeStyle = LIT;
            g.lineWidth = 4;
            g.setLineDash([900 * e, 900]);
            g.beginPath();
            g.moveTo(p[0], p[1] + 10);
            g.arcTo(p[0], turn, gap[0], turn, 14);
            g.arcTo(gap[0], turn, gap[0], gap[1], 14);
            g.arcTo(gap[0], gap[1] - 17, use[0], gap[1] - 17, 12);
            g.lineTo(use[0], gap[1] - 17);
            if (g === c || e < 1) g.stroke();
            g.setLineDash([]);
        }
    }

    (t < CUE.math ? PYTHON : SOURCE).forEach((s, l) => {
        const own = l >= 2 && l <= 4, [x, y] = cell(l, 0), lit = (step === l && !all && stopped < 0.5) || (all && own && t > CUE.same + 0.08);
        // the eye goes down the page, then the machine does
        const eye = Math.exp(-(((t - (CUE.read + l * 0.11)) / 0.18) ** 2));
        let color = TYPE;
        if (t > CUE.read - 0.6 && t < CUE.machine) color = blend('#74738a', TYPE, Math.max(eye, 1 - ramp(t, CUE.read - 0.6, CUE.read - 0.2), ramp(t, CUE.machine - 0.7, CUE.machine - 0.4)));
        if (step >= 0) color = l < step ? '#a29cae' : TYPE;
        if (step >= 0 && (stopped > 0 || three > 0)) color = own ? blend('#a29cae', TYPE, stopped) : blend('#a29cae', '#c5bdbf', three);
        if (lit) color = PAPER;
        if (s) text(String(l + 1), 146, y, 26, lit ? PAPER : '#a8a1ae', 'mono', 'right');
        code(s, x, y, PAGE.px, () => color);
        if (l === 1 && t > CUE.apart && t < CUE.math) text('x', ...cell(1, 22), PAGE.px, LIT);
        if (own && !lit && t > CUE.apart + 0.6 && t < CUE.math) text('x', ...cell(l, 12), PAGE.px, blend(TYPE, LIT, ramp(t, CUE.apart + 0.6, CUE.apart + 0.9)));
        if (RESULT[l] && step >= 0) {
            const again = own && t > CUE.same - 0.7, at = again ? CUE.same + 0.12 : CUE.steps[l];
            if (!lit || again) { if (again) { c.save(); c.fillStyle = lit ? PAPER : LIT; if (lit) ink(RESULT[l], l, at, t); c.restore(); } else if (!own || t < CUE.same - 0.7) { c.globalAlpha = own ? 1 - ramp(t, CUE.apart, CUE.apart + 0.6) : 1 - 0.6 * three; value(RESULT[l], l, at, t); c.globalAlpha = 1; } }
            else ink(RESULT[l], l, at, t);
        }
    });
    c.restore();
    c.restore();
    glow.restore();
    if (away < 1) {
        const shade = c.createLinearGradient(0, 820, 0, 1000);
        shade.addColorStop(0, rgba(PAPER, 0));
        shade.addColorStop(1, rgba(PAPER, 0.94 * (1 - away)));
        c.fillStyle = shade;
        c.fillRect(0, 820, 1920, 260);
    }
    if (t < 1) { c.fillStyle = rgba(PAPER, 1 - inout(ramp(t, 0, 1))); c.fillRect(0, 0, 1920, 1080); }
}
// the same value while its line is lit: light on the lit line, cell by cell
function ink(n, l, at, t) {
    const [m] = NODES[n], s = 10, x0 = 1816 - m[0].length * s, y0 = cell(l, 0)[1] - 48;
    c.fillStyle = PAPER;
    m.forEach((row, i) => row.forEach((v, j) => { const a = 4.6 * Math.sqrt(Math.abs(v) / PEAK[n]) * out(ramp(t, at + 0.1 + j * 0.03, at + 0.3 + j * 0.03)); c.fillRect(x0 + j * s + 5 - a, y0 + i * s + 5 - a, 2 * a, 2 * a); }));
}

// the page once more: its words light in the order the run went, the ones that wait for nothing between them together
const PULSE = 0.17;
function home(t) {
    ground();
    const gone = 1 - inout(ramp(t, CUE.title - 0.8, CUE.title - 0.1));
    leaf(gone);
    SOURCE.forEach((s, l) => { text(String(l + 1), 146, cell(l, 0)[1], 26, rgba('#a8a1ae', gone), 'mono', 'right'); code(s, ...cell(l, 0), PAGE.px, (word) => rgba(hue(word), gone)); });
    for (const [, , , , step, from] of Object.values(NODES)) if (from) {
        const at = CUE.home + step * PULSE, e = out(ramp(t, at, at + 0.25)), word = SOURCE[from[0]].substr(from[1], from[2]), place = cell(from[0], from[1]);
        if (e <= 0) continue;
        c.globalAlpha = gone * e;
        text(word, ...place, PAGE.px, LIT);
        c.globalAlpha = 1;
        glow.globalAlpha = 0.7 * e * (1 - ramp(t, at + 0.1, at + 0.9));
        text(word, ...place, PAGE.px, LIT, 'mono', 'left', glow);
        glow.globalAlpha = 1;
    }
}

// ---- 2: the mathematics ----

let formula = 0.75;
function mathematics(t) {
    ground();
    const e = out(ramp(t, CUE.math, CUE.math + 0.9)), y = 300, px = 142, width = (v, size) => { c.font = `${size}px serif`; return c.measureText(v).width; };
    // set from left to right, each piece where the last one ended
    c.save();
    c.translate(56, 560);
    c.scale(formula, formula);
    c.translate(0, -300);
    let x = (1 - e) * 120;
    const boxes = [], set = (v, size = px, dy = 0) => { text(v, x, y + dy, size, TYPE, 'serif'); const at = x; x += width(v, size); return [at, x]; };
    set('Attention');
    set('(', px * 1.1);
    for (const [v, then] of [['Q', ', '], ['K', ', '], ['V', '']]) { boxes.push(set(v)); set(then); }
    set(')', px * 1.1);
    x += 34;
    c.fillStyle = TYPE;
    c.fillRect(x, y - 58, 66, 7);
    c.fillRect(x, y - 34, 66, 7);
    x += 100;
    set('softmax', px * 0.86);
    set('(', px * 1.75, 22);
    const over = 196;
    text('QK', x + 18, y - 62, 104, TYPE, 'serif');
    text('T', x + 20 + width('QK', 104), y - 104, 52, TYPE, 'serif');
    c.fillRect(x, y - 38, over, 5);
    text('√', x + 40, y + 68, 100, TYPE, 'serif');
    c.fillRect(x + 40 + width('√', 100) - 6, y - 12, 66, 5);
    text('d', x + 42 + width('√', 100), y + 66, 88, TYPE, 'serif');
    x += over;
    set(')', px * 1.75, 22);
    boxes.push(set('V'));
    formula = 1808 / (x - (1 - e) * 120); // it fills the measure like everything else
    c.globalCompositeOperation = 'multiply';
        boxes.slice(0, 3).forEach(([x0, x1], i) => { c.fillStyle = rgba([HUE.q, HUE.k, HUE.v][i], 0.24); const g = inout(ramp(t, CUE.knew + i * 0.08, CUE.knew + 0.4 + i * 0.08)); c.fillRect(x0 - 6, y - 124 + 168 * (1 - g), x1 - x0 + 12, 168 * g); });
    c.globalCompositeOperation = 'source-over';
    // the order the page gives them is nowhere in it
    if (t > CUE.named) ['line 3', 'line 4', 'line 5'].forEach((v, i) => {
        const [x0, x1] = boxes[i], mid = (x0 + x1) / 2, a = out(ramp(t, CUE.named + i * 0.12, CUE.named + 0.4 + i * 0.12)), struck = inout(ramp(t, CUE.struck + i * 0.12, CUE.struck + 0.22 + i * 0.12));
        c.globalAlpha = a;
        line(mid, y + 62, mid, y + 62 + 60 * a, TYPE, 3);
        text(v, mid, y + 172, 42, TYPE, 'mono', 'center');
        if (struck) line(mid - 84, y + 159, mid - 84 + 168 * struck, y + 159, TYPE, 6);
        c.globalAlpha = 1;
    });
    c.restore();
}

// ---- a camera over the plane of the graph ----

let view;
const KEYS = [ // time, seconds to arrive, centre x and y, units across, yaw, pitch
    [6, 0, 54.5, 1, 143, 0, 0], [8, 0.42, 5, 0, 46, 0.36, 0.16], [8.2, 0.42, 23, -1.2, 92, 0.2, 0.18], [9.5, 0.45, 41, 1, 54, -0.14, 0.24],
    [10, 0.45, 57, -11.5, 46, -0.34, 0.16], [11, 0.42, 74, -15, 42, -0.18, 0.1], [11.5, 0.42, 93, -15, 40, 0.16, 0.18], [12, 0.12, 47, 12, 58, -0.12, 0.16], [12.2, 0.27, 107, 1, 50, 0.32, 0.18], [13, 0.62, 54.5, 1, 143, 0, 0],
];
function aim(t) {
    let at = KEYS[0].slice(2);
    for (const [k, d, ...to] of KEYS) if (t >= k) { const e = d ? inout(ramp(t, k - 0.0, k + d)) : 1; at = at.map((v, i) => mix(v, to[i], e)); }
    const [x, y, across, yaw, pitch] = at, drift = t > 8 && t < 13 ? 0.014 * Math.sin((t - 8) * 1.2566) : 0;
    view = { x, y, d: across * 1.5, k: 1920 * 1.5, cy: Math.cos(yaw + drift), sy: Math.sin(yaw + drift), cp: Math.cos(pitch), sp: Math.sin(pitch), mid: 470 };
}
function project(x, y, z = 0) {
    const u = x - view.x, v = y - view.y, a = u * view.cy + z * view.sy, w = -u * view.sy + z * view.cy;
    const b = v * view.cp + w * view.sp, e = -v * view.sp + w * view.cp, k = view.k / Math.max(0.1, view.d - e);
    return [960 + a * k, view.mid + b * k, k];
}
// the outline of a rectangle in the plane, its corners rounded by r pixels
function corners(x0, y0, x1, y1, z, g, r) {
    const p = [[x0, y0], [x1, y0], [x1, y1], [x0, y1]].map(([x, y]) => project(x, y, z)), side = Math.min(Math.hypot(p[1][0] - p[0][0], p[1][1] - p[0][1]), Math.hypot(p[3][0] - p[0][0], p[3][1] - p[0][1]));
    r ??= Math.min(12, side * 0.16);
    g.beginPath();
    if (side < 7) p.forEach((v) => g.lineTo(v[0], v[1]));
    else {
        g.moveTo((p[3][0] + p[0][0]) / 2, (p[3][1] + p[0][1]) / 2);
        for (let i = 0; i < 4; i++) g.arcTo(p[i][0], p[i][1], p[(i + 1) % 4][0], p[(i + 1) % 4][1], Math.min(r, side / 2));
    }
    g.closePath();
}
function quad(x0, y0, x1, y1, color, z = 0, g = c) {
    corners(x0, y0, x1, y1, z, g);
    g.fillStyle = color;
    g.fill();
}
// lettering lying in the plane, each letter by its own affine piece of the projection
function lay(s, x, y, em, color, font = 'mono', z = 0) {
    c.font = `100px ${font}`;
    c.fillStyle = color;
    for (let i = 0; i < s.length; i++) {
        const u = x + i * ADV * em, [px, py] = project(u, y, z), [ax, ay] = project(u + em, y, z), [bx, by] = project(u, y + em, z);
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
let back = false;
function made(n, i, j, t) {
    if (back) return 1;
    const at = start(n), [m] = NODES[n], r = m.length, w = m[0].length;
    const late = { q: j / w, k: j / w, v: j / w, kt: (i + j) / (r + w), dot: (i * w + j) / (r * w), scaled: 0.4 * ((i + j) / (r + w)), soft: i / r, out: j / w }[n] ?? 0;
    return ramp(t, at + late * (n === 'dot' ? 0.75 : 0.36), at + late * (n === 'dot' ? 0.75 : 0.36) + 0.12);
}
function graph(now) {
    const t = clock(now);
    back = now >= CUE.back;
    ground();
    aim(t);
    const drawn = (n) => (t >= 8 ? 1 : out(ramp(t, 6.5 + NODES[n][4] * 0.1, 7 + NODES[n][4] * 0.1)));
    // the plane is ruled every ten units
    c.lineWidth = 1;
    for (let i = -10; i <= 26; i++) stroke((u) => [i * 10, mix(-90, 90, u)], 0, 1, '#f0eae0', 1);
    for (let i = -9; i <= 9; i++) stroke((u) => [mix(-100, 260, u), i * 10], 0, 1, '#f0eae0', 1);

    if (t < 6.7) leaf(1 - inout(ramp(t, 6.05, 6.7)));
    for (const [a, b] of FLOW) {
        const path = wire(a, b), grown = t >= 8 ? 1 : out(ramp(t, 7 + NODES[a][4] * 0.07, 7.45 + NODES[a][4] * 0.07));
        const weight = NODES[b][5] === null || NODES[a][5] === null;
        // a value leaves when it is ready and gets there on the beat it is used
        const ready = weight ? T0 + (b[0] === 'w' ? 0.05 : 0.28) : start(a) + (a === 'dot' ? 0.86 : 0.42), use = weight ? ready + 0.24 : start(b);
        const head = back ? 1 : inout(ramp(t, a === 'v' ? use - 0.27 : Math.min(ready, use - 0.16), use)), done = back || t > use;
        stroke(path, 0, grown, done ? '#e59468' : '#a59db0', 3);
        if (grown >= 1) for (const u of [0, 1]) { const p = project(...path(u)); c.fillStyle = done ? LIT : '#a59db0'; c.beginPath(); c.arc(p[0], p[1], clamp(p[2] * 0.26, 2.5, 7), 0, 7); c.fill(); }
        const again = t > 13.05 ? ramp(t, 13.05 + NODES[a][4] * 0.075, 13.05 + Math.max(NODES[b][4], NODES[a][4] + 0.5) * 0.075) : 0;
        for (const h of [head, again]) if (h > 0 && h < 1) {
            stroke(path, Math.max(0, h - 0.3), h, LIT, 7);
            stroke(path, Math.max(0, h - 0.3), h, LIT, 9, glow);
        }
        // a value that has nothing to wait for is held at the door until its partner comes
        if (a === 'v' && t > start('v') + 0.5 && t < start('out')) { const p = project(...path(0.02)); glow.fillStyle = c.fillStyle = LIT; for (const g of [c, glow]) { g.beginPath(); g.arc(p[0], p[1], 9 + 3 * Math.cos((t * Math.PI * 2) / BEAT), 0, 7); g.fill(); } }
    }

    for (const [n, [m, cx, cy, s, , , label]] of Object.entries(NODES)) {
        const [w, h] = size(n), x0 = cx - w / 2, y0 = cy - h / 2, d = drawn(n), weight = NODES[n][5] === null;
        if (d <= 0) continue;
        const own = back || (n === 'x' || weight ? (t >= T0 ? 1 : 0) : 0);
        const active = !weight && t >= start(n) && t < start(n) + (n === 'dot' ? 0.95 : 0.5);
        if (d >= 1) card(x0 - 0.8, y0 - 0.8, x0 + w + 0.8, y0 + h + 0.8);
        for (let i = 0; i < m.length; i++) for (let j = 0; j < m[0].length; j++) {
            const p = own || made(n, i, j, t), v = m[i][j] / PEAK[n], x = x0 + j * s, y = y0 + i * s, wide = s === 2, open = 0.5 * s * (0.86 * d);
            const mx = x + s / 2, cy0 = y + s / 2, my = cy0 - (wide ? 0.18 : 0);
            quad(mx - open, cy0 - open, mx + open, cy0 + open, '#efe9dd');
            if (p <= 0) continue;
            // the area of the mark is the size of the number; a hollow one is negative
            const r = open * (wide ? 0.72 : 1) * Math.sqrt(Math.abs(v)) * out(p), fresh = own ? 0 : 1 - ramp(t, start(n) + 0.3, start(n) + 1.4);
            const hot = weight ? '#b9b0a6' : fresh > 0 ? blend(HUE[n], LIT, fresh) : HUE[n];
            quad(mx - r, my - r, mx + r, my + r, hot);
            if (v < 0) quad(mx - r * 0.62, my - r * 0.62, mx + r * 0.62, my + r * 0.62, PAPER);
            if (p < 1) quad(mx - r, my - r, mx + r, my + r, LIT, 0, glow);
        }
        const [, , k] = project(cx, cy), show = d * (t < 7.4 ? 0 : 1);
        if (show && k * 0.9 > 6) {
            const dims = `${m.length} × ${m[0].length}`;
            if (!weight) lay(dims, x0 + w - dims.length * ADV * 1.1, y0 + h + 1.8, 1.1, DIM);
            else lay(label, x0, y0 - 0.6, 1.3, DIM);
        }
        if (n === 'x' && k > 14) WORDS.forEach((s, i) => lay(s, x0 - (s.length * ADV + 1.5) * 1, y0 + i + 0.8, 1, TYPE));
        if ((n === 'dot' || n === 'soft') && k > 22) m.forEach((r, i) => r.forEach((v, j) => {
            if (made(n, i, j, t) >= 1) lay((n === 'soft' ? v.toFixed(2).slice(1) : v.toFixed(1)).padStart(4), x0 + j * s + 1.0 - 2 * ADV * 0.4, y0 + i * s + 1.76, 0.4, DIM);
        }));
        if (active) both((g) => { corners(x0 - 0.8, y0 - 0.8, x0 + w + 0.8, y0 + h + 0.8, 0, g, 0.6 * k); g.strokeStyle = LIT; g.lineWidth = 4; g.globalAlpha = g === c ? 1 : 0.4; g.stroke(); g.globalAlpha = 1; });
    }

    // the words of the program travel from the page to the thing they name
    const lift = (n) => 6 + NODES[n][4] * 0.09;
    if (t < 7.6) {
        const names = Object.values(NODES).map((n) => n[5]).filter(Boolean), fade = 1 - ramp(t, 6.35, 6.9);
        if (fade > 0) SOURCE.forEach((s, l) => code(s, ...cell(l, 0), PAGE.px, (word, col) => (names.some((p) => p[0] === l && p[1] === col) ? null : rgba(hue(word), fade))));
    }
    for (const [n, [, cx, cy, , , from, label]] of Object.entries(NODES)) {
        if (!from) continue;
        const [w, h] = size(n), e = inout(ramp(t, lift(n), lift(n) + 0.62)), em = n === 'x' ? 2 : n === 'kt' ? 1.7 : 2.6, tx = cx - w / 2 - (n === 'kt' ? 1.4 : 0), ty = cy - h / 2 - 1.2;
        if (e >= 1) { lay(label, tx, ty, em, t >= start(n) && t < start(n) + 0.5 ? LIT : TYPE, 'mono'); continue; }
        const [x0, y0] = cell(from[0], from[1]), [x1, y1, k] = project(tx, ty), arc = Math.sin(Math.PI * e) * -70;
        text(SOURCE[from[0]].substr(from[1], from[2]), mix(x0, x1, e), mix(y0, y1, e) + arc, mix(PAGE.px, em * k, e), blend(TYPE, LIT, Math.sin(Math.PI * e)), 'mono');
    }

    if (now < CUE.lift + 1 || back) SOURCE.forEach((_, l) => text(String(l + 1), 146, cell(l, 0)[1], 26, rgba('#a8a1ae', 1 - ramp(t, 6.2, 6.6)), 'mono', 'right'));
}

// ---- the end ----

function title(t) {
    ground();
    c.globalAlpha = inout(ramp(t, CUE.title, CUE.title + 0.7)) * (1 - ramp(t, CUE.name - 0.35, CUE.name));
    text('The program is the graph.', 960, 580, 118, TYPE, 'label', 'center');
    c.globalAlpha = 1;
}
let logo;
function name(t) {
    ground();
    const e = out(ramp(t, CUE.name, CUE.name + 1.2)), k = mix(1.05, 1, e), w = 1080 * k, h = (w * logo.height) / logo.width;
    c.globalAlpha = Math.min(e, 1 - ramp(t, CUE.end - 0.5, CUE.end - 0.05));
    c.drawImage(logo, 960 - w / 2, 540 - h / 2, w, h);
    c.globalAlpha = 1;
}
function subtitles(t, name) {
    const now = SAY.findLast(([at, d]) => t >= at - 0.05 && t < at + d + 0.3);
    if (!['read', 'turn', 'two'].includes(name) && t < SCENES.at(-1).at + CUE.home - CUE.back) {
        const shade = c.createLinearGradient(0, 840, 0, 970);
        shade.addColorStop(0, rgba(PAPER, 0));
        shade.addColorStop(1, rgba('#f8f3ea', 0.92));
        c.fillStyle = shade;
        c.fillRect(0, 840, 1920, 240);
    }
    if (!now) return;
    const [at, d, en, zh] = now;
    c.globalAlpha = Math.min(ramp(t, at - 0.05, at + 0.1), 1 - ramp(t, at + d + 0.15, at + d + 0.3));
    text(en, 960, 988, 36, TYPE, 'label', 'center');
    text(zh, 960, 1036, 29, '#74738a', '"Noto Sans SC", "PingFang SC", "Microsoft YaHei", sans-serif', 'center');
    c.globalAlpha = 1;
}

function attention(t) {
    if (t < CUE.math) page(t);
    else if (t < CUE.page) mathematics(t);
    else if (t < CUE.lift) page(t);
    else if (t < CUE.home - 0.2) graph(t);
    else if (t < CUE.title) home(t);
    else if (t < CUE.name) title(t);
    else name(t);
}
function draw(t) {
    const [scene, u] = playing(t);
    scene.draw(u);
    subtitles(t, scene.name);
}
const lit = (t) => { const [{ name }, u] = playing(t); return name === 'read' ? u >= CUE.three && u < CUE.math : name !== 'home' || u < CUE.title; };

// ---- exposures ----

async function load(wordmark = 'word.svg') {
    const names = [...WIDTHS.map((w) => `flex-${w}`), 'label', 'serif', 'mono', 'mono-bold'];
    await Promise.all(names.map(async (n) => document.fonts.add(await new FontFace(n, `url(fonts/${n}.ttf)`).load())));
    const svg = (await (await fetch(wordmark)).text()).replace('<svg', `<svg color="${TYPE}"`);
    logo = new Image();
    logo.src = URL.createObjectURL(new Blob([svg], { type: 'image/svg+xml' }));
    await logo.decode();
}

// how many exposures the frame at t is worth: all of them while a statement opens or the camera flies, few at rest
function exposures(t, most) {
    const [{ name }, u] = playing(t), g = name === 'run' && u >= CUE.lift ? clock(u) : 0;
    const fast = g ? g < 7.8 || KEYS.some(([k, d]) => g >= k - 0.02 && g < k + d + 0.02) : name !== 'read' || (u > 0.9 && u < 4.1) || CUE.steps.some((k) => u >= k && u < k + 0.3);
    return fast ? most : Math.min(most, g ? 6 : 4);
}

class Film {
    constructor(w, h, count) {
        Object.assign(this, { w, h, count });
        const canvas = () => Object.assign(document.createElement('canvas'), { width: w, height: h });
        this.ink = canvas();
        this.light = canvas();
        c = this.ink.getContext('2d');
        glow = this.light.getContext('2d');
        for (const g of [c, glow]) { g.setTransform(w / 1920, 0, 0, w / 1920, 0, 0); g.lineJoin = g.lineCap = 'round'; }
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
        mathematics(CUE.math); // sets the measure of the formula
        this.eye = new THREE.Camera();
        this.add = pass({ a: { value: null }, k: { value: 1 } }, 'uniform sampler2D a; uniform float k; void main() { vec4 v = texture2D(a, at); gl_FragColor = vec4(pow(v.rgb, vec3(2.2)) * v.a * k, 1.0); }', true);
        this.blur = pass({ a: { value: null }, d: { value: new THREE.Vector2() } }, 'uniform sampler2D a; uniform vec2 d; void main() { vec3 s = vec3(0.0); float n = 0.0; for (int i = -8; i <= 8; i++) { float g = exp(-float(i * i) / 22.0); s += g * texture2D(a, at + d * float(i)).rgb; n += g; } gl_FragColor = vec4(s / n, 1.0); }');
        this.print = pass({ a: { value: null }, g0: { value: null }, g1: { value: null }, g2: { value: null } }, `uniform sampler2D a, g0, g1, g2;
            void main() {
                vec3 s = texture2D(a, at).rgb, g = 0.55 * texture2D(g0, at).rgb + 0.6 * texture2D(g1, at).rgb + 0.7 * texture2D(g2, at).rgb;
                s = mix(s, vec3(0.855, 0.127, 0.021), min(0.5, 0.6 * g.r));
                gl_FragColor = vec4(pow(min(s, 1.0), vec3(1.0 / 2.2)) + (fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) - 0.5) / 255.0, 1.0);
            }`);
    }
    run(p, into) { this.renderer.setRenderTarget(into); this.renderer.render(p.s, this.eye); }
    // the frame at second t: the mean of exposures spread over the shutter, never across a cut
    shoot(t, shutter) {
        const r = this.renderer, cut = Math.max(0, ...[SCENES[2].at + CUE.math, SCENES.at(-1).at + CUE.name - CUE.back, ...SCENES.map((k) => k.at)].filter((k) => k <= t + 1e-6));
        for (const g of [this.sum, this.halo]) { r.setRenderTarget(g); r.setClearColor(0, 1); r.clear(); }
        const count = exposures(t, this.count), shines = lit(t);
        for (let i = 0; i < count; i++) {
            if (shines) glow.clearRect(-60, -60, 2040, 1200);
            draw(clamp(Math.max(cut, t + shutter * ((i + 0.5) / count - 0.5)), 0, LENGTH - 1e-4));
            this.add.u.k.value = 1 / count;
            [[this.tex[0], this.sum], [this.tex[1], this.halo]].slice(0, shines ? 2 : 1).forEach(([tex, into]) => { tex.needsUpdate = true; this.add.u.a.value = tex; this.run(this.add, into); });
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
        this.run(this.print, null);
        return r.domElement;
    }
}
