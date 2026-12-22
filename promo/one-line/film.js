// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The picture, as a pure function of time: draw(ctx, t) paints the 1920x1080 frame at second t.
//
// Two ideas carry it. Written line by line, a program is a paper tape fed through a reader. In Camel the
// letters of the program stand at the depth of their dependences: seen from the front they are the code,
// seen from the side the same letters, in the same places, are its graph. Only the camera moves.
//
// White is the program. Orange is what is being looked at or run, and nothing else.
const W = 1920, H = 1080, LENGTH = 44;
const INK = 0x0b0b0c, PAPER = 0xf6f5f2, HOT = 0xff4b14;
const V = THREE.Vector3;

const clamp = (x) => Math.min(1, Math.max(0, x));
const ramp = (t, a, b) => clamp((t - a) / (b - a));
const out = (x) => 1 - Math.pow(1 - x, 4);
const inOut = (x) => (x < 0.5 ? 8 * x ** 4 : 1 - Math.pow(-2 * x + 2, 4) / 2);
const mix = (a, b, x) => a + (b - a) * x;
const settle = (x) => (x <= 0 ? 0 : 1 - Math.exp(-7 * x) * Math.cos(11 * x));

const CAPTIONS = [
    [0.3, 3.1, 'So we built tools to win the graph back.', '于是我们造出工具，想把图找回来。'],
    [3.3, 6.5, 'They trace your code, and write down what they see.', '它们跟踪你的代码，记下看到的一切。'],
    [6.8, 9.1, 'This print runs once, while the tool is watching.', '这行 print 只在被盯着的时候执行一次。'],
    [9.4, 11.5, 'Then it’s gone.', '之后，它就消失了。'],
    [11.8, 13.7, 'This branch depends on the data.', '这个分支取决于数据。'],
    [13.9, 16.2, 'The trace can’t follow it.', '跟踪走不下去。'],
    [16.7, 18.6, 'Now you have two programs.', '现在，你有了两个程序。'],
    [18.8, 20.3, 'The one you wrote.', '你写的那个。'],
    [20.5, 22.3, 'And the one that runs.', '和在跑的那个。'],
    [24.2, 26.4, 'What if there were only one?', '如果只有一个呢？'],
    [27.0, 30.1, 'This is Camel. A graph-native language.', '这是 Camel，一门图原生的语言。'],
    [30.4, 34.0, 'You write variables, functions, branches, loops.', '你照常写变量、函数、分支、循环。'],
    [35.0, 43.2, 'What you’ve written is a graph.', '你写下的，就是一张图。'],
];

// ---- letters and lines as things ----

const renderer = new THREE.WebGLRenderer({ antialias: true, powerPreference: 'high-performance' });
renderer.setSize(W, H, false);
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFShadowMap;

function shapesOf(paths) {
    // absolute M L H V Q C Z only, which is all the two sources use
    const pen = new THREE.ShapePath();
    for (const [d, dx, k, dy, flip] of paths) {
        let x = 0, y = 0;
        const X = (v) => dx + v * k, Y = (v) => dy + v * k * flip;
        for (const [, op, rest] of d.matchAll(/([MLHVQCZ])([^MLHVQCZ]*)/g)) {
            const n = (rest.match(/-?[\d.]+/g) || []).map(Number);
            const step = { M: 2, L: 2, H: 1, V: 1, Q: 4, C: 6 }[op];
            for (let i = 0; step && i < n.length; i += step) {
                if (op === 'H') x = n[i];
                else if (op === 'V') y = n[i];
                else [x, y] = [n[i + step - 2], n[i + step - 1]];
                if (op === 'M' && i === 0) pen.moveTo(X(x), Y(y));
                else if (op === 'Q') pen.quadraticCurveTo(X(n[i]), Y(n[i + 1]), X(x), Y(y));
                else if (op === 'C') pen.bezierCurveTo(X(n[i]), Y(n[i + 1]), X(n[i + 2]), Y(n[i + 3]), X(x), Y(y));
                else pen.lineTo(X(x), Y(y));
            }
        }
    }
    return pen;
}

// One character is one unit wide. The origin is the left end, at the middle of a lower-case letter.
const ADV = FONTS.regular.advance, EM = FONTS.regular.em, MIDDLE = 540;
function word(s, material, { weight = 'regular', depth = 0.22, size = 1, align = 0 } = {}) {
    const k = size / ADV;
    const paths = [...s].map((ch, i) => [FONTS[weight].outlines[ch], (i - align * s.length) * size, k, -MIDDLE * k, 1]);
    const bevel = 0.018 * size;
    const g = new THREE.ExtrudeGeometry(shapesOf(paths).toShapes(), {
        depth, curveSegments: 6, bevelEnabled: depth > 0.05, bevelThickness: bevel, bevelSize: bevel, bevelOffset: -bevel, bevelSegments: 2,
    });
    const m = new THREE.Mesh(g, material);
    m.castShadow = true;
    return m;
}

class Wire {
    // a tube that can be shown from one fraction of its length to another
    constructor(curve, material, radius, steps = 80) {
        this.steps = steps;
        this.around = 8;
        this.mesh = new THREE.Mesh(new THREE.TubeGeometry(curve, steps, radius, this.around), material);
        this.mesh.castShadow = true;
    }
    show(from, to) {
        const per = this.around * 6, a = Math.floor(from * this.steps), b = Math.ceil(to * this.steps);
        this.mesh.visible = b > a && to > from;
        this.mesh.geometry.setDrawRange(a * per, (b - a) * per);
    }
}

const matte = (color, more = {}) => new THREE.MeshStandardMaterial({ color, roughness: 0.62, metalness: 0, ...more });
const flat = (color) => new THREE.MeshBasicMaterial({ color });
const ink = matte(INK, { roughness: 0.42 });

function look(camera, target, distance, azimuth, elevation, fov) {
    camera.fov = fov;
    camera.near = Math.max(0.5, distance - 120);
    camera.far = distance + 200;
    camera.position.set(
        target.x + distance * Math.sin(azimuth) * Math.cos(elevation),
        target.y + distance * Math.sin(elevation),
        target.z + distance * Math.cos(azimuth) * Math.cos(elevation),
    );
    camera.lookAt(target);
    camera.updateProjectionMatrix();
}
const DEG = Math.PI / 180;
// how far back a camera of this field of view stands to see `height` units
const back = (height, fov) => height / 2 / Math.tan((fov * DEG) / 2);

// ---- paper tape: a printed strip of any path, with punched edges ----

const SLOT = 16, TALL = 3.1, CW = 1536, CH = 288;

function print(rows, { paper, ink: fore, dim, cut = [] }) {
    const c = document.createElement('canvas');
    c.width = CW;
    c.height = CH * (rows.length + 1);
    const g = c.getContext('2d', { willReadFrequently: true }); // kept in main memory, so it outlives a lost graphics context
    g.fillStyle = paper;
    g.fillRect(0, 0, c.width, c.height);
    const glyphs = (s, x, y, size, color) => {
        g.fillStyle = color;
        const k = size / ADV;
        [...s].forEach((ch, i) => {
            g.save();
            g.translate(x + i * size, y + MIDDLE * k);
            g.scale(k, -k);
            g.fill(new Path2D(FONTS.regular.outlines[ch]));
            g.restore();
        });
    };
    for (let r = 0; r <= rows.length; r++) {
        const y = r * CH;
        // ruler ticks between the holes, a finer rhythm than the lines
        g.fillStyle = dim;
        for (let i = 0; i < 96; i++) g.fillRect(i * 16 + 7, y + 47, 2, i % 6 ? 5 : 12);
        g.globalCompositeOperation = 'destination-out';
        for (let i = 0; i < 32; i++) for (const yy of [22, CH - 22]) {
            g.beginPath();
            g.arc(i * 48 + 24, y + yy, 8.5, 0, 7);
            g.fill();
        }
        g.globalCompositeOperation = 'source-over';
        if (r === rows.length) break;
        const [no, src, color] = rows[r];
        if (no) glyphs(String(no).padStart(3, '0'), 48, y + CH / 2, 19, dim);
        if (cut.includes(r)) {
            g.globalCompositeOperation = 'destination-out';
            g.beginPath();
            g.roundRect(150, y + 74, 1180, 140, 6);
            g.fill();
            g.globalCompositeOperation = 'source-over';
        } else glyphs(src, 160, y + CH / 2 + 4, 76, color || fore);
        g.fillStyle = dim;
        g.fillRect(CW - 2, y + 60, 2, CH - 120);
    }
    const map = new THREE.CanvasTexture(c);
    map.colorSpace = THREE.SRGBColorSpace;
    map.anisotropy = 8;
    return map;
}

function tape(path, half, map, rows, step = 0.16) {
    const n = Math.round((2 * half) / step), pos = [], nor = [], uv = [], s1 = [], idx = [];
    for (let i = 0; i <= n; i++) {
        const s = -half + i * step, p = path(s), q = path(s + 0.01);
        const dx = q[0] - p[0], dz = q[1] - p[1], l = Math.hypot(dx, dz);
        for (const v of [0, 1]) {
            pos.push(p[0], (v - 0.5) * TALL, p[1]);
            nor.push(-dz / l, 0, dx / l);
            uv.push(0, v);
            s1.push(s);
        }
        if (i < n) idx.push(2 * i, 2 * i + 2, 2 * i + 1, 2 * i + 1, 2 * i + 2, 2 * i + 3);
    }
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    g.setAttribute('normal', new THREE.Float32BufferAttribute(nor, 3));
    g.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    g.setAttribute('aS', new THREE.Float32BufferAttribute(s1, 1));
    g.setIndex(idx);
    const m = matte(0xffffff, { map, side: THREE.DoubleSide, alphaTest: 0.5, roughness: 0.9 });
    const u = { uAt: { value: 0 }, uJam: { value: 0 }, uPulse: { value: -99 }, uDark: { value: 0 }, uTurn: { value: 999 }, uScan: { value: -999 } };
    m.customProgramCacheKey = () => `tape ${rows}`; // the row count is written into the program
    m.onBeforeCompile = (sh) => {
        Object.assign(sh.uniforms, u);
        const wave = `float jamEnv = smoothstep(7.6, 9.4, aS) * (1.0 - smoothstep(14.0, 19.0, aS));`;
        sh.vertexShader = 'attribute float aS; varying float vS; varying float vV; uniform float uJam;\n' + sh.vertexShader
            .replace('#include <beginnormal_vertex>', `#include <beginnormal_vertex>\n${wave}\nobjectNormal = normalize(objectNormal + vec3(-uJam * jamEnv * 2.6 * cos(aS * 2.6), 0.0, 0.0));`)
            .replace('#include <begin_vertex>', '#include <begin_vertex>\nvS = aS; vV = uv.y;\ntransformed.z += uJam * jamEnv * sin(aS * 2.6);');
        sh.fragmentShader = 'varying float vS; varying float vV; uniform float uAt, uPulse, uDark, uTurn, uScan;\n' + sh.fragmentShader
            .replace('#include <map_fragment>', `
                float along = vS / ${SLOT.toFixed(1)} + 0.5 + uAt;
                float rows = ${(rows + 1).toFixed(1)};
                float row = (along < 0.0 || along >= rows - 1.0) ? rows - 1.0 : floor(along);
                vec2 at = vec2(fract(along), (rows - 1.0 - row + clamp(vV, 0.004, 0.996)) / rows);
                vec4 printed = textureGrad(map, at, vec2(dFdx(along), dFdx(vV) / rows), vec2(dFdy(along), dFdy(vV) / rows));
                if (!gl_FrontFacing) printed.rgb = textureGrad(map, vec2(0.002, at.y), vec2(0.0), vec2(0.0)).rgb * 0.8;
                // the rolls close in on themselves and keep the light out
                diffuseColor *= vec4(printed.rgb * mix(1.0, 0.22, smoothstep(uTurn, uTurn + 26.0, abs(vS))) * (1.0 - uDark), printed.a);
                float behind = uScan - vS;
                float warm = behind >= 0.0 ? exp(-behind / 1.7) : exp(behind * 9.0);
                diffuseColor.rgb *= mix(vec3(1.0), vec3(1.0, 0.2, 0.045), warm * 0.85);`)
            .replace('#include <emissivemap_fragment>', 'float near = exp(-pow((vS - uPulse) / 1.5, 2.0));\ntotalEmissiveRadiance += vec3(1.0, 0.07, 0.007) * near * 0.9;');
    };
    const mesh = new THREE.Mesh(g, m);
    mesh.u = u;
    return mesh;
}

// ---- first half: the reader ----

const LINES = [
    [0.0, 1, '@jax.jit'], [1.5, 2, 'def step(x):'], [3.3, 3, 'h = x @ w'], [5.0, 4, 'y = relu(h)'],
    [6.7, 5, 'print("y =", y)'], [8.4, 6, 'return y.sum()'],
    [9.3, 9, 'step(batch_1)'], [9.75, 10, 'step(batch_2)'], [10.2, 11, 'step(batch_3)'], [10.65, 12, 'step(batch_4)'], [11.1, 13, 'step(batch_5)'],
    [11.7, 16, 'def route(x):'], [12.4, 17, 'if x.sum() > 0:'],
];
const JAM = 13.3;
const STEP = {
    nodes: { x: [-7.2, -3.7], w: [-7.2, -5.7], '@': [-2.4, -4.7], relu: [2.4, -4.7], sum: [7.2, -4.7] },
    edges: [['x', '@'], ['w', '@'], ['@', 'relu'], ['relu', 'sum']],
    born: { x: 3.6, w: 3.8, '@': 4.1, relu: 5.4, sum: 8.7 },
};
const ROUTE = {
    nodes: { x: [-7.2, -4.7], sum: [-2.4, -4.7], '> 0': [2.4, -4.7] },
    edges: [['x', 'sum'], ['sum', '> 0']],
    born: { x: 12.0, sum: 12.6, '> 0': 12.9 },
};

function traced(def) {
    const group = new THREE.Group(), balls = {}, wires = [];
    for (const [n, [x, y]] of Object.entries(def.nodes)) {
        const ball = new THREE.Mesh(new THREE.SphereGeometry(0.42, 48, 32), matte(PAPER, { roughness: 0.35 }));
        const label = word(n, flat(0xb9b8b4), { size: 0.46, depth: 0.01, align: 0.5 });
        label.position.set(x, y - 0.95, 0);
        ball.position.set(x, y, 0);
        group.add(ball, label);
        balls[n] = { ball, label, x, y };
    }
    for (const [a, b] of def.edges) {
        const p = new V(...def.nodes[a], 0), q = new V(...def.nodes[b], 0), mid = p.clone().lerp(q, 0.5);
        const curve = new THREE.CubicBezierCurve3(p, new V(mid.x, p.y, 0), new V(mid.x, q.y, 0), q);
        const cold = new Wire(curve, flat(0x8f8e8b), 0.035), hot = new Wire(curve, flat(HOT), 0.055);
        group.add(cold.mesh, hot.mesh);
        wires.push({ cold, hot, b, x0: p.x, x1: q.x });
    }
    group.pose = (t, run) => {
        const front = run < 0 ? -99 : mix(-9, 11, run);
        for (const [n, o] of Object.entries(balls)) {
            const s = settle((t - def.born[n]) * 1.6);
            o.ball.scale.setScalar(Math.max(1e-4, s));
            // a node falls out of the reader and settles
            o.ball.position.y = mix(-1.6, o.y, out(ramp(t, def.born[n], def.born[n] + 0.4)));
            o.label.visible = t > def.born[n] + 0.2;
            const hot = Math.max(run < 0 ? 0 : clamp(1 - Math.abs(front - o.x) / 2.6), 1 - ramp(t, def.born[n], def.born[n] + 0.7));
            o.ball.material.color.set(PAPER).lerp(new THREE.Color(HOT), hot);
            o.ball.material.emissive.set(HOT).multiplyScalar(hot * 0.5);
        }
        for (const w of wires) {
            w.cold.show(0, out(ramp(t, def.born[w.b] + 0.1, def.born[w.b] + 0.5)));
            const f = (front - w.x0) / (w.x1 - w.x0);
            w.hot.show(clamp(f - 0.6), clamp(f));
        }
    };
    return group;
}

const reader = (() => {
    const scene = new THREE.Scene(), camera = new THREE.PerspectiveCamera(30, W / H, 1, 300);
    scene.background = new THREE.Color(0x070708);
    const key = new THREE.DirectionalLight(0xffffff, 3);
    key.position.set(-5, 9, 14);
    scene.add(key, new THREE.AmbientLight(0xdfe6ff, 0.42));
    // the strip runs straight past the reader and winds onto a roll at either end
    const A = 10.6, R = 4.6, PITCH = 0.5, table = [];
    for (let s = 0, a = 0, x = A, z = 0; s < 130; s += 0.01) {
        const r = Math.max(1.1, R - (PITCH * a) / (2 * Math.PI));
        a += 0.01 / r;
        x += 0.01 * Math.cos(a);
        z -= 0.01 * Math.sin(a);
        table.push([x, z]);
    }
    const path = (s) => {
        if (Math.abs(s) <= A) return [s, 0];
        const [x, z] = table[Math.min(table.length - 1, Math.round((Math.abs(s) - A) * 100))];
        return [Math.sign(s) * x, z];
    };
    const map = print(LINES.map((l) => [l[1], l[2]]), { paper: '#f6f5f2', ink: '#0b0b0c', dim: '#a9a7a1' });
    const strip = tape(path, 96, map, LINES.length);
    strip.u.uTurn.value = A + 3;
    scene.add(strip);

    const gate = new THREE.Group(), glow = flat(HOT);
    const bar = (w, h, x, y) => {
        const m = new THREE.Mesh(new THREE.BoxGeometry(w, h, 0.5), glow);
        m.position.set(x, y, 0.35);
        gate.add(m);
    };
    for (const y of [-2.05, 2.05]) bar(15.4, 0.075, 0, y);
    for (const x of [-7.7, 7.7]) bar(0.075, 4.175, x, 0);
    const sweep = new THREE.Mesh(new THREE.BoxGeometry(0.05, 4.1, 0.05), glow);
    gate.add(sweep);
    scene.add(gate);

    const step = traced(STEP), route = traced(ROUTE);
    scene.add(step, route);
    const said = word('y = Traced<float32[8,4]>', flat(HOT), { size: 0.62, depth: 0.01 });
    said.position.set(-7.6, 3.5, 0);
    const runs = [0, 1, 2, 3, 4].map((k) => {
        const g = new THREE.Group();
        const a = word(`run ${k + 1}`, flat(PAPER), { size: 0.42, depth: 0.01 }), line = new THREE.Mesh(new THREE.BoxGeometry(2.7, 0.03, 0.01), flat(0x5a5957));
        a.position.set(0, 0.62, 0);
        line.position.set(1.35, 0, 0);
        g.add(a, line);
        g.position.set(-7.6 + k * 3.1, 2.75, 0);
        scene.add(g);
        return g;
    });
    const fault = word('TracerBoolConversionError', flat(HOT), { size: 0.62, depth: 0.01, weight: 'bold' });
    fault.position.copy(said.position);
    const open = [1, -1].map((side) => {
        const curve = new THREE.CubicBezierCurve3(new V(2.4, -4.7, 0), new V(4.8, -4.7, 0), new V(4.8, -4.7 + side * 1.4, 0), new V(7.2, -4.7 + side * 1.4, 0));
        return Array.from({ length: 9 }, (_, i) => {
            const m = new THREE.Mesh(new THREE.SphereGeometry(0.055, 12, 8), glow);
            m.position.copy(curve.getPoint((i + 2) / 11));
            scene.add(m);
            return m;
        });
    });
    scene.add(said, fault);

    return (t) => {
        const i = LINES.findLastIndex((l) => l[0] <= t), quick = i >= 6 && i <= 10 ? 0.26 : 0.55;
        strip.u.uAt.value = i - 1 + (i ? inOut(ramp(t, LINES[i][0], LINES[i][0] + quick)) : 1);
        const stuck = t > JAM;
        strip.u.uJam.value = 1.15 * settle((t - JAM) * 1.3);
        const jolt = stuck ? Math.exp(-6 * (t - JAM)) * Math.sin((t - JAM) * 70) * 0.16 : 0;
        gate.position.set(jolt, 0, 0);
        const next = LINES[i + 1]?.[0] ?? 99, read = ramp(t, LINES[i][0] + quick, Math.min(next, LINES[i][0] + 1.5));
        sweep.position.set(stuck ? 1.6 : mix(-7.7, 7.7, read), 0, 0.12);
        sweep.visible = stuck || (read > 0 && read < 1);
        strip.u.uScan.value = sweep.visible ? sweep.position.x : -999;

        step.visible = t < 11.7;
        route.visible = !step.visible;
        step.pose(t, t >= 9.3 && t < 11.6 ? ((t - 9.3) % 0.45) / 0.45 : -1);
        route.pose(t, -1);
        said.visible = t > 7.5 && t < 9.25;
        runs.forEach((g, k) => (g.visible = t > 9.3 + k * 0.45 + 0.1 && t < 11.7));
        fault.visible = t > JAM + 0.25;
        open.flat().forEach((m, k) => (m.visible = t > 13.1 + (k % 9) * 0.03));

        const drift = inOut(ramp(t, 0, 3.2)), close = inOut(ramp(t, 11.9, 14.2));
        look(camera, new V(mix(0, 1.2, close), mix(-0.4, -1.7, drift), 0), mix(mix(24, 34, drift), 31, close),
            mix(-0.62, -0.2, drift) + 0.012 * t * drift - 0.08 * close, mix(0.36, 0.17, drift), 30);
        return [scene, camera];
    };
})();

// ---- the turn: the strip comes apart into what was written and what runs ----

const two = (() => {
    const scene = new THREE.Scene(), camera = new THREE.PerspectiveCamera(26, W / H, 1, 300);
    scene.background = new THREE.Color(0x070708);
    const key = new THREE.DirectionalLight(0xffffff, 3);
    key.position.set(-8, 12, 16);
    scene.add(key, new THREE.AmbientLight(0xdfe6ff, 0.5));
    const path = (s) => [s, 1.5 * Math.sin(s * 0.11)];
    const rows = [[2, 'def step(x):'], [3, 'h = x @ w'], [4, 'y = relu(h)'], [5, 'print("y =", y)', '#ff4b14'], [6, 'return y.sum()'], [0, ''], [9, 'step(batch_1)']];
    const white = tape(path, 60, print(rows, { paper: '#f6f5f2', ink: '#0b0b0c', dim: '#a9a7a1' }), rows.length);
    const runsRows = [[0, 'x: f32[8,4]'], [0, 'x @ w'], [0, 'relu'], [0, ''], [0, 'sum'], [0, ''], [0, 'x: f32[8,4]']];
    const black = tape(path, 60, print(runsRows, { paper: '#232325', ink: '#f6f5f2', dim: '#6d6c69', cut: [3] }), runsRows.length);
    for (const m of [white, black]) m.u.uAt.value = 3;
    scene.add(black, white);
    return (t) => {
        const part = inOut(ramp(t, 16.45, 17.7)), slide = (t - 16.5) * 0.045;
        white.position.set(0, 2.15 * part, 0.6 * part);
        black.position.set(0, -2.15 * part, -0.05 - 0.6 * part);
        white.u.uAt.value = black.u.uAt.value = 2.86 + slide;
        const run = ramp(t, 20.3, 20.6);
        white.u.uDark.value = 0.72 * run;
        black.u.uDark.value = 0.55 * ramp(t, 18.6, 18.9) * (1 - run);
        black.u.uPulse.value = t > 20.5 ? mix(-26, 34, (t - 20.5) / 1.8) : -99;
        look(camera, new V(0.6, -0.9, 0), mix(46, 38, inOut(ramp(t, 16.5, 22.4))), mix(-0.5, -0.34, ramp(t, 16.5, 22.4)), 0.16, 26);
        return [scene, camera];
    };
})();

// ---- second half: one white room ----

function room() {
    const scene = new THREE.Scene();
    scene.background = new THREE.Color(PAPER);
    const wall = new THREE.Mesh(new THREE.PlaneGeometry(600, 600), new THREE.ShadowMaterial({ color: 0x1a1613, opacity: 0.15 }));
    wall.receiveShadow = true;
    const key = new THREE.DirectionalLight(0xffffff, 3);
    key.castShadow = true;
    key.shadow.mapSize.set(2048, 2048);
    key.shadow.radius = 5;
    key.shadow.bias = -0.0008;
    scene.add(wall, key, key.target, new THREE.HemisphereLight(0xffffff, 0xd8d2c8, 1.6));
    const light = (from, size, at = new V()) => {
        key.position.copy(at).add(from);
        key.target.position.copy(at);
        Object.assign(key.shadow.camera, { left: -size, right: size, top: size, bottom: -size, near: 1, far: 260 });
        key.shadow.camera.updateProjectionMatrix();
    };
    return { scene, wall, light, camera: new THREE.PerspectiveCamera(20, W / H, 1, 2000) };
}

const name = (() => {
    const r = room(), k = 0.02;
    // the camel is drawn with points and lines; here they stand at different depths and meet only from the front
    const depth = (x, y) => 9 * Math.sin(x * 0.011 + 0.8) + 7 * Math.cos(y * 0.014) + 5 * Math.sin((x + y) * 0.007);
    const EYE = 90, place = (x, y) => {
        const z = depth(x, y) + 16, f = 1 - z / EYE;
        return [new V((x * k - 21.5) * f, (10.2 - y * k) * f, z), f];
    };
    const probe = document.createElementNS('http://www.w3.org/2000/svg', 'path');
    const mark = new THREE.Group();
    for (const d of MARK.lines) {
        probe.setAttribute('d', d);
        const l = probe.getTotalLength(), n = Math.max(6, Math.round(l / 9)), pts = [];
        for (let i = 0; i <= n; i++) {
            const p = probe.getPointAtLength((l * i) / n);
            pts.push(place(p.x, p.y)[0]);
        }
        const m = new THREE.Mesh(new THREE.TubeGeometry(new THREE.CatmullRomCurve3(pts), n * 2, 0.19, 10), ink);
        m.castShadow = true;
        mark.add(m);
    }
    for (const [x, y, rad] of MARK.dots) {
        const [p, f] = place(x, y), m = new THREE.Mesh(new THREE.SphereGeometry(rad * k * f * 1.08, 24, 16), ink);
        m.position.copy(p);
        m.castShadow = true;
        mark.add(m);
    }
    const letters = new THREE.Mesh(new THREE.ExtrudeGeometry(shapesOf(WORD.map((d) => [d, -21.5, k, 10.2, -1])).toShapes(true), {
        depth: 1.4, curveSegments: 10, bevelEnabled: true, bevelThickness: 0.06, bevelSize: 0.06, bevelOffset: -0.06, bevelSegments: 3,
    }), ink);
    letters.castShadow = true;
    r.scene.add(mark, letters);
    r.wall.position.z = -0.05;
    return (t) => {
        const face = out(ramp(t, 26.5, 27.75));
        r.light(new V(-26, 38, 70), 46);
        const fov = 24;
        // the viewpoint must be exactly EYE from the wall when it faces the mark
        look(r.camera, new V(0, mix(1, -2, face), 0), mix(62, EYE, face), mix(-1.02, 0, face), mix(0.42, 0.0222, face), fov);
        if (face === 1) look(r.camera, new V(0, -2, 0), EYE, 0, 0.0222, fov);
        return [r.scene, r.camera];
    };
})();

// One line of code per form; arcs join the words that depend on each other, named by first column.
const FORMS = [
    [30.4, 'let q = x @ m.wq', { 4: 1, 8: 1, 10: 1, 12: 4 }, [[8, 10], [12, 10], [10, 4]], -0.44, 0.2],
    [31.3, 'func add(a: int, b: int) => int { a + b }', { 9: 1, 17: 1, 34: 1, 36: 1, 38: 1 }, [[9, 34], [17, 38], [34, 36], [38, 36]], 0.42, 0.3],
    [32.2, 'if a < 1.0 then near else far', { 3: 1, 5: 1, 7: 3, 16: 4, 26: 3 }, [[3, 5], [7, 5], [5, 16], [5, 26]], -0.4, -0.12],
    [33.1, 'loop h = h0 for x in xs do cell(h, x)', { 5: 1, 9: 2, 16: 1, 21: 2, 27: 4, 32: 1, 35: 1 }, [[9, 5], [21, 16], [5, 32], [16, 35], [27, 5]], 0.4, 0.3],
];
const forms = (() => {
    const all = FORMS.map(([t0, src, words, arcs, az, el]) => {
        const r = room(), n = src.length;
        const strong = Object.entries(words).flatMap(([c, len]) => Array.from({ length: len }, (_, i) => +c + i));
        const pick = (keep) => [...src].map((ch, i) => (strong.includes(i) === keep ? ch : ' ')).join('');
        r.scene.add(word(pick(false), matte(0xa5a29c), { align: 0.5, depth: 0.3 }), word(pick(true), ink, { align: 0.5, weight: 'bold', depth: 0.6 }));
        const wires = arcs.map(([a, b]) => {
            const xa = a + words[a] / 2 - n / 2, xb = b + words[b] / 2 - n / 2, lift = 1.5 + Math.abs(xb - xa) * 0.3;
            const from = new V(xa, 0.75, 0.35), to = new V(xb, 0.75, 0.35);
            const rise = (x) => new V(x, 0.75 + lift, 0.35 + lift * 0.55);
            const w = new Wire(new THREE.CubicBezierCurve3(from, rise(mix(xa, xb, 0.08)), rise(mix(xa, xb, 0.92)), to), flat(HOT), 0.0035 * n + 0.01);
            for (const p of [from, to]) {
                const dot = new THREE.Mesh(new THREE.SphereGeometry(0.0075 * n + 0.03, 24, 16), flat(HOT));
                dot.position.copy(p);
                r.scene.add(dot);
            }
            r.scene.add(w.mesh);
            return w;
        });
        return { r, t0, n, wires, az, el };
    });
    return (t) => {
        const f = all[all.findLastIndex((x) => x.t0 <= t)], p = t - f.t0;
        f.wires.forEach((w, k) => w.show(0, inOut(ramp(p, 0.06 + k * 0.06, 0.46 + k * 0.06))));
        f.r.light(new V(-14, 26, 40), f.n * 0.8);
        look(f.r.camera, new V(0, f.n * 0.02, 0.5), back(f.n * 0.68, 26) * mix(1, 0.95, p), f.az * mix(1, 0.7, out(ramp(p, 0, 0.95))), f.el, 26);
        return [f.r.scene, f.r.camera];
    };
})();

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
// line, column, length, and how many steps of work must come first
const TOKENS = {
    m: [0, 6, 1, 0], x: [1, 15, 1, 0], q: [2, 8, 1, 1], k: [3, 8, 1, 1], v: [4, 8, 1, 1],
    transpose: [5, 20, 9, 2], dot: [5, 18, 1, 3], div: [5, 33, 1, 4], softmax: [6, 11, 7, 5], out: [6, 26, 1, 6],
};
// from, to, and how far the wire bows up to pass clear of the words between
const FLOW = [
    ['m', 'q'], ['m', 'k'], ['m', 'v'], ['x', 'q'], ['x', 'k'], ['x', 'v'], ['q', 'dot', 6], ['k', 'transpose'],
    ['transpose', 'dot'], ['dot', 'div'], ['m', 'div'], ['div', 'softmax'], ['softmax', 'out'], ['v', 'out', -5],
];
const attention = (() => {
    const r = room(), LEAD = 2.75, VIEW = 31, FLAT = 2, EYE = back(VIEW, FLAT);
    const mid = 21, top = 3.5 * LEAD;
    // how far forward each step stands: wider where its words are long
    const DEPTH = [0, 11, 26, 39, 49, 62, 75], GROW = 1.6;
    const page = matte(INK, { roughness: 0.9 }), at = {}, live = {};
    SOURCE.forEach((s, l) => {
        const chars = [...s];
        for (const [ll, c, n] of Object.values(TOKENS)) if (ll === l) chars.fill(' ', c, c + n);
        const m = word(chars.join(''), page, { depth: 0.08 });
        m.position.set(-mid, top - l * LEAD, 0);
        r.scene.add(m);
    });
    for (const [n, [l, c, len, d]] of Object.entries(TOKENS)) {
        // nearer letters are drawn smaller by exactly what the front view magnifies them
        const z = 0.3 + DEPTH[d], f = 1 - z / EYE, m = word(SOURCE[l].substr(c, len), matte(INK, { roughness: 0.9 }), { weight: 'bold', align: 0.5, depth: 0.5 });
        at[n] = new V((c + len / 2 - mid) * f, (top - l * LEAD) * f, z);
        m.position.copy(at[n]);
        m.scale.setScalar(f);
        r.scene.add(m);
        live[n] = { m, f, d };
    }
    r.wall.visible = false; // a shadow would give the depth away
    const wires = FLOW.map(([a, b, bow = 0]) => {
        // a wire leaves and enters clear of the letters, as they stand when seen from the side
        const clear = (n) => TOKENS[n][2] * 0.5 * GROW + 0.8;
        const p = at[a].clone().add(new V(0, 0, clear(a))), q = at[b].clone().add(new V(0, 0, -clear(b))), d = (q.z - p.z) * 0.5;
        const curve = new THREE.CubicBezierCurve3(p, p.clone().add(new V(0, bow, d)), q.clone().add(new V(0, bow, -d)), q);
        const line = new Wire(curve, ink, 0.09), hot = new Wire(curve, flat(HOT), 0.17);
        r.scene.add(line.mesh, hot.mesh);
        return { line, hot, a: TOKENS[a][3], b: TOKENS[b][3] };
    });
    return (t) => {
        const turn = inOut(ramp(t, 35.1, 37.4)) * (1 - inOut(ramp(t, 40.4, 42.6)));
        const seen = clamp(turn * 6), front = t > 37.4 ? mix(-0.5, 8.5, (t - 37.4) / 2.7) : -9;
        for (const w of wires) {
            w.line.show(0, seen ? inOut(ramp(t, 35.2 + w.a * 0.12, 36.1 + w.a * 0.12)) * (t > 42.4 ? 0 : 1) : 0);
            const f = (front - w.a) / (w.b - w.a);
            w.hot.show(clamp(f - 0.9 / (w.b - w.a)), clamp(f));
        }
        // the syntax pales as the structure comes forward; from the front it is all one ink
        page.color.set(0x34322f).lerp(new THREE.Color(0xc4c0b8), clamp(turn * 1.4));
        const fov = mix(FLAT, 16, turn), high = mix(VIEW, 53, turn) + 62 * turn * (1 - turn);
        const aim = new V(0, mix(-2.6, -5.5, turn), mix(0, 36, turn));
        r.light(new V(mix(-4, -10, turn), mix(8, 46, turn), 90), 44);
        look(r.camera, aim, back(high, fov), -1.27 * turn, 0.42 * turn, fov);
        for (const { m, f, d } of Object.values(live)) {
            // each letter keeps its place and turns to stay readable
            m.quaternion.identity().slerp(r.camera.quaternion, turn * 0.92);
            const hit = clamp(1.2 - Math.abs(front - d) * 1.4);
            m.scale.setScalar(f * mix(1, GROW, turn) * (1 + 0.12 * hit));
            m.material.color.set(INK).lerp(new THREE.Color(HOT), hit);
            m.material.emissive.set(HOT).multiplyScalar(0.55 * hit);
        }
        return [r.scene, r.camera];
    };
})();

// ---- the frame ----

function captions(c, t) {
    const cue = CAPTIONS.find((q) => t >= q[0] && t < q[1]);
    if (!cue) return;
    const white = t >= 26.55, leave = 1 - ramp(t, cue[1] - 0.18, cue[1]);
    c.textAlign = 'left';
    c.textBaseline = 'alphabetic';
    c.fillStyle = white ? '#0b0b0c' : '#f6f5f2';
    c.font = '500 50px "Inter Tight", "Segoe UI", Arial, sans-serif';
    c.letterSpacing = '-0.8px';
    let x = 96;
    cue[2].split(' ').forEach((w, i) => {
        // words rise into place one after another, at the pace they are said
        const p = out(ramp(t, cue[0] + i * 0.07, cue[0] + i * 0.07 + 0.45));
        c.save();
        c.beginPath();
        c.rect(0, 900, W, 70);
        c.clip();
        c.globalAlpha = leave;
        c.fillText(w, x, 952 + 62 * (1 - p));
        c.restore();
        x += c.measureText(w + ' ').width;
    });
    c.globalAlpha = 0.62 * leave * ramp(t, cue[0] + 0.3, cue[0] + 0.7);
    c.letterSpacing = '1px';
    c.font = '400 27px "Noto Sans SC", "PingFang SC", "Microsoft YaHei", sans-serif';
    c.fillText(cue[3], 98, 1006);
    c.globalAlpha = 1;
    c.letterSpacing = '0px';
}

function draw(c, t) {
    if (renderer.getContext().isContextLost()) return; // the last picture stays until the browser gives the context back
    const shot = t < 16.5 ? reader : t < 22.4 ? two : t < 26.5 ? null : t < 28.6 ? name : t < 30.4 ? attention : t < 34.1 ? forms : attention;
    if (shot) {
        renderer.render(...shot(t));
        c.drawImage(renderer.domElement, 0, 0);
    } else {
        c.fillStyle = '#070708';
        c.fillRect(0, 0, W, H);
    }
    // a hairline, and then the whole screen
    if (t >= 24.4 && t < 26.85) {
        const wide = out(ramp(t, 24.4, 25.8)), h = t < 26.5 ? 2 : 0;
        c.fillStyle = '#f6f5f2';
        c.fillRect(W / 2 - (W / 2) * wide, H / 2 - h / 2, W * wide, h);
        if (t >= 26.5) {
            const gap = (H / 2) * out(ramp(t, 26.5, 26.8));
            c.fillStyle = '#070708';
            c.fillRect(0, 0, W, H / 2 - gap);
            c.fillRect(0, H / 2 + gap, W, H / 2 - gap);
        }
    }
    captions(c, t);
}
