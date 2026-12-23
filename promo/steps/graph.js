// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The program the film follows, attention, as it is written and as the graph it is. Every number in the graph is
// computed here from the lines shown, for a sentence of six words.

const PYTHON = ['class Attention(Module):', '    def forward(self, x):', '        q = x @ self.wq', '        k = x @ self.wk', '        v = x @ self.wv',
    '        score = q @ k.T / self.scale', '        return softmax(score) @ v', ''];
const SOURCE = ['with <m: Attention>', 'func attention(x: Tensor) => Tensor {', '    let q = x @ m.wq', '    let k = x @ m.wk', '    let v = x @ m.wv',
    '    let score = q @ transpose(k) / m.scale', '    return softmax(score) @ v', '}'];
const SENTENCE = ['the', 'camel', 'carries', 'its', 'own', 'water'], WIDE = 16;
const RUN = (() => {
    let seed = 20;
    const uniform = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
    const normal = () => Math.sqrt(-2 * Math.log(uniform())) * Math.cos(2 * Math.PI * uniform());
    const random = (r, w, s) => Array.from({ length: r }, () => Array.from({ length: w }, () => normal() * s));
    const mul = (a, b) => a.map((row) => b[0].map((_, j) => row.reduce((s, v, k) => s + v * b[k][j], 0)));
    const x = random(6, WIDE, 1), q = mul(x, random(WIDE, WIDE, 0.42)), k = mul(x, random(WIDE, WIDE, 0.42)), v = mul(x, random(WIDE, WIDE, 0.25));
    const turned = k[0].map((_, j) => k.map((r) => r[j])), dot = mul(q, turned), scaled = dot.map((r) => r.map((e) => e / Math.sqrt(WIDE)));
    const soft = scaled.map((r) => { const e = r.map(Math.exp), s = e.reduce((a, b) => a + b); return e.map((n) => n / s); });
    return { x, q, k, v, turned, dot, scaled, soft, out: mul(soft, v) };
})();

// Each node: its numbers, their colour, the middle of its card, the size of a cell; the name above it and the work
// below it, each with the line and column of the program it is written at.
const NODES = {
    x: { value: 'ink', at: [214, 470], cell: 13, name: ['x', 1, 15] },
    q: { value: 'q', at: [550, 215], cell: 16, name: ['q', 2, 8], work: ['x @ m.wq', 2, 12] },
    k: { value: 'k', at: [550, 470], cell: 16, name: ['k', 3, 8], work: ['x @ m.wk', 3, 12] },
    v: { value: 'v', at: [550, 725], cell: 16, name: ['v', 4, 8], work: ['x @ m.wv', 4, 12] },
    turned: { value: 'k', at: [790, 470], cell: 11, work: ['transpose(k)', 5, 20] },
    dot: { value: 'score', at: [972, 330], cell: 34, work: ['@', 5, 18] },
    scaled: { value: 'score', at: [1178, 330], cell: 15, name: ['score', 5, 8], work: ['/ m.scale', 5, 33] },
    soft: { value: 'score', at: [1440, 330], cell: 34, work: ['softmax(score)', 6, 11] },
    out: { value: 'out', at: [1706, 560], cell: 13, name: ['return', 6, 4], work: ['@ v', 6, 26] },
};
for (const [id, n] of Object.entries(NODES)) {
    n.m = RUN[id];
    n.most = Math.max(...n.m.flat().map(Math.abs));
    n.w = n.m[0].length * n.cell;
    n.h = n.m.length * n.cell;
}
const PAD = 11;
// from, to, and where in the program the value is named and where it is used
const EDGES = [['x', 'q', [1, 15], [2, 12]], ['x', 'k', [1, 15], [3, 12]], ['x', 'v', [1, 15], [4, 12]], ['q', 'dot', [2, 8], [5, 16]], ['k', 'turned', [3, 8], [5, 30]], ['turned', 'dot', null, null],
    ['dot', 'scaled', null, null], ['scaled', 'soft', [5, 8, 5], [6, 19, 5]], ['soft', 'out', null, null], ['v', 'out', [4, 8], [6, 28]]];
const PAGE = { x: L, y: 176, pitch: 66, size: 44 };
const spot = (page, line, col) => [page.x + col * page.size * CHAR, page.y + line * page.pitch];

const side = (id, right) => { const { at, w } = NODES[id]; return [at[0] + (right ? 1 : -1) * (w / 2 + PAD), at[1]]; };
// where a value goes on the page: from under its name, along between the lines, and down to the place it is used
function written(page, [l0, c0, n0 = 1], [l1, c1, n1 = 1]) {
    const w = page.size * CHAR, a = spot(page, l0, c0 + n0 / 2), b = spot(page, l1, c1 + n1 / 2);
    const y0 = a[1] + 0.24 * page.size, y1 = b[1] - 0.82 * page.size, y = Math.min(y0 + 0.55 * page.pitch, (y0 + y1) / 2);
    return [a[0], y0, a[0], y, b[0], y, b[0], y1];
}

// the numbers of a node; `did` is how much is computed, `move` shifts them to stand for other input
function cells(id, did, { a = 1, move = 0 } = {}) {
    const n = NODES[id], [cx, cy] = n.at, rows = n.m.length, cols = n.m[0].length, s = n.cell, x0 = cx - n.w / 2, y0 = cy - n.h / 2, gap = s * 0.14, byCell = id === 'dot' || id === 'soft';
    if (a * A <= 0.003) return;
    c.fillStyle = FAINT;
    c.globalAlpha = 0.55 * a * A;
    c.beginPath();
    for (let i = 0; i < rows; i++) for (let j = 0; j < cols; j++) c.rect(x0 + j * s + gap / 2, y0 + i * s + gap / 2, s - gap, s - gap);
    c.fill();
    c.globalAlpha = a * A;
    for (let j = 0; j < cols; j++) {
        c.fillStyle = c.strokeStyle = hue(n.value, cols > 1 ? j / (cols - 1) : 0.5);
        for (let i = 0; i < rows; i++) {
            // products are worked out cell by cell where the picture shows how; elsewhere a column at a time
            const seen = settle(clamp(byCell ? did * (rows * cols + 3) - (i * cols + j) : did * (cols + 2) - j, 0, 3) / 3);
            if (seen <= 0) continue;
            const v = n.m[(i + move) % rows][(j + 3 * move) % cols], d = (s - gap) * Math.sqrt(Math.abs(v) / n.most) * seen, x = x0 + (j + 0.5) * s - d / 2, y = y0 + (i + 0.5) * s - d / 2;
            if (v >= 0) c.fillRect(x, y, d, d);
            else { const e = Math.min(d / 2, s * 0.1); c.lineWidth = e; c.strokeRect(x + e / 2, y + e / 2, d - e, d - e); }
        }
    }
}
// a card grown by `on`, with its numbers
function card(id, on, did, { a = 1, move = 0, lit = 0 } = {}) {
    const { at: [cx, cy], w, h, value } = NODES[id], e = settle(on), W = (w + 2 * PAD) * e, H = (h + 2 * PAD) * e;
    if (on <= 0) return;
    box(cx - W / 2, cy - H / 2, W, H, WHITE, a * Math.min(1, on * 3), 10);
    if (lit > 0) outline(cx - W / 2, cy - H / 2, W, H, hue(value), 3, a * lit, 10);
    cells(id, did, { a: a * ramp(on, 0.5, 1), move });
}
// `did` of a node or an edge is asked of the scene. `names` is how much of the names is there: the graph has none.
function graph(did, { a = 1, names = 1, works = 1, move = 0, on = 1, lit = () => 0, edges = 1 } = {}) {
    for (const [from, to] of EDGES) thread(across(side(from, true), side(to, false)), hue(NODES[from].value), { a: a * edges, did: did(from, to) });
    for (const id of Object.keys(NODES)) {
        const { at: [cx, cy], h, value, name, work } = NODES[id];
        card(id, on, did(id), { a, move: typeof move === 'function' ? move(id) : move, lit: lit(id) });
        if (name) text(name[0], cx, cy - h / 2 - PAD - 14, { font: '700 32px Code', fill: hue(value, 0.72), align: 'center', a: a * names });
        if (work) text(work[0], cx, cy + h / 2 + PAD + 28, { font: '400 21px Code', fill: DIM, align: 'center', a: a * works });
    }
}
// The program taken off the page. Each word goes to the node it is, the threads between them stay, and the rest of the
// writing is left behind. m from 0, all words, to 1, the graph.
function lifted(m) {
    const w = PAGE.size * CHAR, moved = new Set();
    const go = (order) => ease(ramp(m, 0.12 + 0.05 * order, 0.62 + 0.05 * order)), ORDER = { out: 0, soft: 0.6, turned: 1.7, dot: 1.9, scaled: 2.5, v: 3.2, k: 3.8, q: 4.4, x: 5.2 }; // the last first: each leaves room for the next
    const NEXT = Object.keys(NODES);
    for (const [from, to, def, use] of EDGES) {
        const target = across(side(from, true), side(to, false)), g = Math.min(go(ORDER[from]), 1), h = go(ORDER[to]);
        if (!def) { thread(target, hue(NODES[from].value), { a: ramp(m, 0.8, 0.95), did: 0 }); continue; }
        const start = written(PAGE, def, use), p = start.map((v, i) => mix(v, target[i], i < 4 ? g : h));
        thread(p, hue(NODES[from].value), { a: from === 'x' ? ramp(m, 0.62, 0.85) : 1, did: 1 - ramp(m, 0.85, 1) });
    }
    for (const id of NEXT) {
        const { at: [cx, cy], h, value, name, work } = NODES[id], g = go(ORDER[id]);
        card(id, ramp(m, 0.55 + 0.04 * ORDER[id], 0.78 + 0.04 * ORDER[id]), 0);
        for (const [part, y, size, bold] of [[name, cy - h / 2 - PAD - 14, 32, true], [work, cy + h / 2 + PAD + 28, 21, false]]) {
            if (!part) continue;
            const [s, line, col] = part, [x0, y0] = spot(PAGE, line, col), x1 = cx - (s.length * size * CHAR) / 2, z = mix(PAGE.size, size, g);
            for (let i = 0; i < s.length; i++) moved.add(`${line} ${col + i}`);
            // a name that has words to pass goes round them
            const round = !bold ? 0 : id === 'out' ? 110 * Math.sin(Math.PI * g) : id === 'scaled' ? (y0 - y) * g * (1 - g) : 0;
            text(s, mix(x0, x1, g), mix(y0, y, g) + round, { font: `${bold ? 700 : 400} ${z}px Code`, fill: bold ? hue(value, 0.72) : between(INK, DIM, g) });
        }
    }
    SOURCE.forEach((s, l) => tokens(s).forEach((k) => { if (!moved.has(`${l} ${k.at}`)) token(k, PAGE.x + k.at * w, PAGE.y + l * PAGE.pitch, PAGE.size, 1 - ramp(m, 0, 0.18)); }));
}
