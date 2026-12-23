// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The program the film follows, attention, as it is written and as the graph it is. Every number in the graph is
// computed here from the lines shown, for two sentences of six words: the scores of the first are large, and those of
// the second are not.

const PLAIN = ['def attention(x):', '    q = x @ wq', '    k = x @ wk', '    v = x @ wv', '    score = q @ k.T / 4', '    return softmax(score) @ v'];
const PYTHON = [...PLAIN.slice(0, 5), '    if score.max() > 4:', '        score = score / 2', '    print(score.max())', PLAIN[5]];
const SOURCE = ['with <wq: f32[...], wk: f32[...], wv: f32[...]>', 'func attention(x: f32[...]) => f32[...] {', '    let q = x @ wq', '    let k = x @ wk', '    let v = x @ wv',
    '    let raw = q @ transpose(k) / 4.0', '    let score = if max(raw) > 4.0 then raw / 2.0 else raw', '    println(max(score))', '    return softmax(score) @ v', '}'];
const SENTENCE = ['the', 'camel', 'carries', 'its', 'own', 'water'], WIDE = 16;
const RUNS = (() => {
    let seed = 5;
    const uniform = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
    const normal = () => Math.sqrt(-2 * Math.log(uniform())) * Math.cos(2 * Math.PI * uniform());
    const random = (r, w, s) => Array.from({ length: r }, () => Array.from({ length: w }, () => normal() * s));
    const mul = (a, b) => a.map((row) => b[0].map((_, j) => row.reduce((s, v, k) => s + v * b[k][j], 0)));
    for (let i = 0; i < 5; i++) uniform();
    const wq = random(WIDE, WIDE, 0.42), wk = random(WIDE, WIDE, 0.42), inputs = [random(6, WIDE, 1), random(6, WIDE, 0.7)], wv = random(WIDE, WIDE, 0.25);
    return inputs.map((x) => {
        const q = mul(x, wq), k = mul(x, wk), v = mul(x, wv), raw = mul(q, k[0].map((_, j) => k.map((r) => r[j]))).map((r) => r.map((e) => e / 4)), top = Math.max(...raw.flat());
        const score = raw.map((r) => r.map((e) => (top > 4 ? e / 2 : e))), soft = score.map((r) => { const e = r.map(Math.exp), s = e.reduce((a, b) => a + b); return e.map((n) => n / s); });
        const kt = k[0].map((_, j) => k.map((r) => r[j])), prod = raw.map((r) => r.map((e) => e * 4));
        return { x, q, k, v, kt, prod, raw, score, soft, out: mul(soft, v), top, half: top > 4, prints: Math.max(...score.flat()).toFixed(2) };
    });
})();
let input = 0; // which of the two sentences the graph is given

// Each node is one operation of the graph the compiler makes of the program (promo/graph/attention.cml): its numbers,
// their colour, the middle of its card, the size of a cell; the name above it and the work below it, each found in the
// line of the program it is written on. What does not change from run to run, a weight or a 4.0, is named on the
// operation that uses it. The `if` is a node that holds its two sides, of which one runs. The nodes with a word in place of numbers give one number, or none.
const NODES = {
    x: { value: 'ink', at: [111, 470], cell: 10, name: ['x', 1, 'x:'] },
    q: { value: 'q', at: [360, 215], cell: 13, name: ['q', 2, 'q ='], work: ['x @ wq', 2] },
    k: { value: 'k', at: [360, 470], cell: 13, name: ['k', 3, 'k ='], work: ['x @ wk', 3] },
    v: { value: 'v', at: [360, 745], cell: 13, name: ['v', 4, 'v ='], work: ['x @ wv', 4] },
    kt: { value: 'k', at: [566, 470], cell: 11, work: ['transpose(k)', 5] },
    prod: { value: 'score', at: [722, 345], cell: 20, work: ['q @', 5] },
    raw: { value: 'score', at: [887, 345], cell: 20, name: ['raw', 5], work: ['/ 4.0', 5] },
    top: { value: 'ink', at: [1172, 82], size: [124, 54], says: ['max(raw)', 6] },
    test: { value: 'ink', at: [1172, 164], size: [124, 54], says: ['> 4.0', 6] },
    if: { value: 'score', at: [1172, 345], size: [222, 148], word: ['if', 6], holds: true },
    half: { value: 'score', at: [1172, 311], size: [206, 62], says: ['raw / 2.0', 6], word: ['then', 6] },
    same: { value: 'score', at: [1172, 379], size: [206, 62], says: ['raw', 6, 'raw', 2], word: ['else', 6] },
    score: { value: 'score', at: [1391, 345], cell: 20, name: ['score', 6, 'score ='] },
    most: { value: 'ink', at: [1588, 150], size: [140, 56], says: ['max(score)', 7] },
    print: { value: 'ink', at: [1736, 150], size: [104, 56], says: ['println', 7] },
    soft: { value: 'score', at: [1568, 345], cell: 20, work: ['softmax(score)', 8] },
    out: { value: 'out', at: [1791, 560], cell: 10, name: ['return', 8], work: ['@ v', 8] },
};
for (const [id, n] of Object.entries(NODES)) {
    for (const part of [n.name, n.work, n.says, n.word]) if (part) {
        let col = -1;
        for (let i = 0; i <= (part[3] || 0); i++) col = SOURCE[part[1]].indexOf(part[2] || part[0], col + 1);
        part[2] = col;
    }
    if (n.size) { [n.w, n.h] = n.size.map((v) => v - 22); continue; }
    n.most = Math.max(...RUNS.flatMap((r) => r[id].flat().map(Math.abs)));
    n.w = RUNS[0][id][0].length * n.cell;
    n.h = RUNS[0][id].length * n.cell;
}
const PAD = 11;
// from, to, and where in the program the value is named and where it is used
const place = (line, s, n = 0) => { let col = -1; for (let i = 0; i <= n; i++) col = SOURCE[line].indexOf(s, col + 1); return [line, col, s.length]; };
const EDGES = [['x', 'q', place(1, 'x'), place(2, 'x')], ['x', 'k', place(1, 'x'), place(3, 'x')], ['x', 'v', place(1, 'x'), place(4, 'x')], ['q', 'prod', place(2, 'q'), place(5, 'q')], ['k', 'kt', place(3, 'k'), place(5, 'k')], ['kt', 'prod'], ['prod', 'raw'],
    ['raw', 'top', place(5, 'raw'), place(6, 'raw')], ['top', 'test'], ['test', 'if'], ['raw', 'half', place(5, 'raw'), place(6, 'raw', 1)], ['raw', 'same', place(5, 'raw'), place(6, 'raw', 2)], ['if', 'score'],
    ['score', 'most', place(6, 'score'), place(7, 'score')], ['most', 'print'], ['score', 'soft', place(6, 'score'), place(8, 'score')], ['soft', 'out'], ['v', 'out', place(4, 'v'), [8, 28, 1]]];
const PAGE = { x: L, y: 190, pitch: 70, size: 42 };
const spot = (page, line, col) => [page.x + col * page.size * CHAR, page.y + line * page.pitch];

const side = (id, right) => { const { at, w } = NODES[id]; return [at[0] + (right ? 1 : -1) * (w / 2 + PAD), at[1]]; };
// where the value of one node comes into another: each input has its own place, the highest first
const into = (from, to) => { const all = EDGES.filter(([, t]) => t === to).map(([f]) => f).sort((a, b) => NODES[a].at[1] - NODES[b].at[1]), [x, y] = side(to, false); return [x, y + (all.indexOf(from) - (all.length - 1) / 2) * Math.min(34, NODES[to].h / all.length)]; };
// the way of a value from one node to another: the test stands over the `if` and comes to it from above
function way(from, to) {
    if (from === 'test' || to === 'test') { const [x, y, w, h] = rect(from), b = rect(to); return down([x + w / 2, y + h], [x + w / 2, b[1]]); }
    return across(side(from, true), into(from, to));
}
// where the words of a node stand: that of the `if` over its left end, and in a side of it its word first and then its work
const over = (id) => { const { at: [x, y], w, h, word, holds } = NODES[id], half = (word[0].length * 20 * CHAR) / 2, x0 = x - w / 2 - PAD; return holds ? [x0 + 6 + half, y - h / 2 - PAD - 12] : [x0 + 16 + half, y + 7]; };
const said = (id) => { const { at: [x, y], w, says, word } = NODES[id]; return [word ? x + w / 2 + PAD - 16 - (says[0].length * 20 * CHAR) / 2 : x, y + 7]; };
const rect = (id) => { const { at: [x, y], w, h } = NODES[id]; return [x - w / 2 - PAD, y - h / 2 - PAD, w + 2 * PAD, h + 2 * PAD]; };
const holder = (a) => paper(...rect('if'), a, 18);
// where a value goes on the page: from under its name, along between the lines, and down to the place it is used
function written(page, [l0, c0, n0 = 1], [l1, c1, n1 = 1]) {
    const w = page.size * CHAR, a = spot(page, l0, c0 + n0 / 2), b = spot(page, l1, c1 + n1 / 2);
    const y0 = a[1] + 0.24 * page.size, y1 = b[1] - 0.82 * page.size, y = Math.min(y0 + 0.55 * page.pitch, (y0 + y1) / 2);
    return [a[0], y0, a[0], y, b[0], y, b[0], y1];
}

// the numbers of a node; `did` is how much is computed, `move` shifts them to stand for other input
function cells(id, did, { a = 1, move = 0 } = {}) {
    const n = NODES[id], m = RUNS[input][id], [cx, cy] = n.at, rows = m.length, cols = m[0].length, s = n.cell, x0 = cx - n.w / 2, y0 = cy - n.h / 2, gap = s * 0.14, byCell = id === 'prod' || id === 'soft';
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
            const v = m[(i + move) % rows][(j + 3 * move) % cols], d = (s - gap) * Math.sqrt(Math.abs(v) / n.most) * seen, x = x0 + (j + 0.5) * s - d / 2, y = y0 + (i + 0.5) * s - d / 2;
            if (v >= 0) c.fillRect(x, y, d, d);
            else { const e = Math.min(d / 2, s * 0.1); c.lineWidth = e; c.strokeRect(x + e / 2, y + e / 2, d - e, d - e); }
        }
    }
}
// a card grown by `on`, with its numbers
function card(id, on, did, { a = 1, move = 0, lit = 0, named = true, told = 1 } = {}) {
    const { at: [cx, cy], w, h, value, says, word } = NODES[id], e = settle(on), W = (w + 2 * PAD) * e, H = (h + 2 * PAD) * e;
    if (on <= 0) return;
    if (says) {
        const r = [cx - W / 2, cy - H / 2, W, H], shown = a * Math.min(1, on * 3);
        if (lit > 0) halo(r, hue(value), a * lit, 12);
        block(value, r, '', { a: shown, did, r: word ? 11 : 12 });
        if (!named) return;
        const full = did > 0.5, [at, y] = said(id), x = mix(cx, at, told); // alone, the work of a side is in the middle
        if (word) text(word[0], ...over(id), { font: '400 20px Code', fill: full ? '#ffffffb0' : DIM, align: 'center', a: shown * told });
        text(says[0], x, y, { font: `${full ? 700 : 400} 20px Code`, fill: full ? WHITE : INK, align: 'center', a: shown });
        return;
    }
    if (lit > 0) halo([cx - W / 2, cy - H / 2, W, H], hue(value), a * lit, 12);
    paper(cx - W / 2, cy - H / 2, W, H, a * Math.min(1, on * 3), 12);
    cells(id, did, { a: a * ramp(on, 0.5, 1), move });
}
// `did` of a node or an edge is asked of the scene. `names` is how much of the names is there: the graph has none.
function graph(did, { a = 1, names = 1, works = 1, move = 0, on = 1, lit = () => 0, edges = 1 } = {}) {
    if (lit('if') > 0) halo(rect('if'), hue('score'), a * lit('if'), 18);
    holder(a);
    for (const [from, to] of EDGES) thread(way(from, to), hue(NODES[from].value), { a: a * edges, did: did(from, to), dot: true });
    for (const id of Object.keys(NODES)) {
        const { at: [cx, cy], h, value, name, work, word, holds } = NODES[id];
        if (holds) text(word[0], ...over(id), { font: '400 20px Code', fill: DIM, align: 'center', a: a * works });
        if (!holds) card(id, on, did(id), { a, move: typeof move === 'function' ? move(id) : move, lit: lit(id), named: works > 0.5 });
        if (name) text(name[0], cx, cy - h / 2 - PAD - 14, { font: '700 32px Code', fill: hue(value, 0.72), align: 'center', a: a * names });
        if (work) text(work[0], cx, cy + h / 2 + PAD + 28, { font: '400 21px Code', fill: DIM, align: 'center', a: a * works });
    }
}
// The program taken off the page. Each word goes to the node it is, the threads between them stay, and the rest of the
// writing is left behind. m from 0, all words, to 1, the graph.
function lifted(m) {
    const w = PAGE.size * CHAR, moved = new Set();
    const ORDER = { out: 0, soft: 0.5, print: 0.9, most: 1.2, score: 1.6, if: 1.8, same: 1.9, half: 2, test: 2.3, top: 2.5, raw: 2.9, prod: 3.2, kt: 3.5, v: 3.9, k: 4.3, q: 4.7, x: 5.2 }; // the last first: each leaves room for the next
    // all of it goes together, the right a little ahead, so that no word runs into another
    const goes = (id) => { const late = 0.12 * (1 - NODES[id].at[0] / 1880), g = both(ramp(m, 0.08 + late, 0.58 + late)); return [g, g]; };
    holder(ramp(m, 0.6, 0.8));
    for (const [from, to, def, use] of EDGES) {
        const target = way(from, to), g = goes(from), h = goes(to);
        if (!def) { thread(target, hue(NODES[from].value), { a: ramp(m, 0.8, 0.95), did: 0, dot: true }); continue; }
        const start = written(PAGE, def, use), p = start.map((v, i) => mix(v, target[i], (i < 4 ? g : h)[i % 2]));
        thread(p, hue(NODES[from].value), { a: from === 'x' ? ramp(m, 0.62, 0.85) : 1, did: 1 - ramp(m, 0.85, 1), dot: m > 0.85 });
    }
    for (const id of Object.keys(NODES)) {
        const { at: [cx, cy], h, value, name, work, says, word, holds } = NODES[id], [g, up] = goes(id);
        if (!holds) card(id, ramp(m, 0.6 + 0.035 * ORDER[id], 0.8 + 0.035 * ORDER[id]), 0, { named: false });
        for (const [part, y, size, bold, to = cx] of [[word, word && over(id)[1], 20, false, word && over(id)[0]], [name, cy - h / 2 - PAD - 14, 32, true], [work, cy + h / 2 + PAD + 28, 21, false], [says, cy + 7, 20, false, says && said(id)[0]]]) {
            if (!part) continue;
            const [s, line, col] = part, [x0, y0] = spot(PAGE, line, col), x1 = to - (s.length * size * CHAR) / 2, z = mix(PAGE.size, size, g);
            for (let i = 0; i < s.length; i++) moved.add(`${line} ${col + i}`);
            // a name that has words to pass goes round them
            const round = !bold ? 0 : id === 'out' ? 110 * Math.sin(Math.PI * g) : 0;
            text(s, mix(x0, x1, g), mix(y0, y, up) + round, { font: `${bold ? 700 : 400} ${z}px Code`, fill: bold ? hue(value, 0.72) : part === says ? INK : between(INK, DIM, g) });
        }
    }
    SOURCE.forEach((s, l) => tokens(s).forEach((k) => { if (!moved.has(`${l} ${k.at}`)) token(k, PAGE.x + k.at * w, PAGE.y + l * PAGE.pitch, PAGE.size, 1 - ramp(m, 0, 0.18)); }));
}
