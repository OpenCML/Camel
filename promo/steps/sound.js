// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The sound obeys the rule of the picture: nothing is heard that does not happen. A value is a note, and a piece of
// work sounds when it is done. So the program run line by line is a tune, and run by what it depends on it is a chord:
// the same notes, sooner. Between them there is silence, for the voice. One struck bar of wood, computed here.
const NOTE = { q: 62, k: 69, v: 74, score: 65, out: 57, file: 60, low: 45, tick: 86 };
function hits() {
    const all = [], put = (scene, at, value, force = 0.6, long = 1) => { const s = SCENES.find((k) => k.name === scene); all.push([at - s.from + s.at, NOTE[value] ?? value, force, long]); };
    const chord = (scene, at, values, force) => values.forEach((v) => put(scene, at, v, force, 1.6));
    for (let i = 0; i <= 12; i++) put('hardware', i ? 1.6 + i * 0.25 : 0.4, 45 + [0, 5, 7, 12, 17, 19, 24, 29, 31, 36, 41, 43, 48][i], 0.5 - i * 0.02);
    for (let i = 0; i < 16; i++) put('hardware', 6.65 + i * 0.1, 'tick', 0.12 + i * 0.008, 0.2);
    put('hardware', 9.6, 'low', 0.6);
    for (let i = 0; i < 5; i++) put('slit', 0.3 + i * 0.68, 'low', 0.45, 0.4);
    put('slit', 8.4, 'low', 0.4); put('slit', 9.4, 52, 0.4); put('slit', 11.6, 57, 0.4, 1.6);
    WORK.forEach(([v], i) => put('read', 7.5 + (i + 1) * 0.78, v, 0.65));
    chord('read', 16.5, ['q', 'k', 'v'], 0.6); put('read', 16.75, 'score', 0.45); put('read', 17.0, 'out', 0.45);
    WORK.forEach(([v], i) => put('read', 20.4 + i * 0.13, v, 0.3, 0.4));
    [3.6, 4.4, 5.1].forEach((at) => put('two', at, 'low', 0.35, 0.4)); put('two', 4.0, 'tick', 0.35, 0.6);
    for (let i = 1; i < 7; i++) put('two', 9.6 + (i / 7) * 1.2, 'low', 0.3, 0.3);
    put('two', 13.2, 46, 0.6); put('two', 13.2, 47, 0.6); put('two', 17.7, 57, 0.4); put('two', 19.05, 56, 0.4);
    chord('turn', 54.4, [45, 'q', 'k'], 0.5);
    WORK.forEach(([v], i) => put('run', 27.9 + (i > 2 ? i - 2 : 0) * 0.2, v, 0.35));
    chord('run', 33, ['q', 'k', 'v'], 0.65); put('run', 39.2, 'score', 0.65, 1.6); put('run', 46, 'out', 0.65, 1.6); put('run', 46, 45, 0.5, 1.6);
    WORK.forEach(([v], i) => put('count', 1.0 + i * 0.22, v, 0.45, 0.6));
    chord('count', 3.5, ['q', 'k', 'v'], 0.55); put('count', 3.72, 'score', 0.5); put('count', 3.94, 'out', 0.5, 1.6);
    put('same', 1.0, 'q', 0.4); put('same', 5.1, 'k', 0.35); put('same', 5.1, 'v', 0.35);
    put('order', 133.9, 'file', 0.55); put('order', 136, 67, 0.55); put('order', 137.8, 'tick', 0.4, 0.6);
    put('branch', 89.1, 'low', 0.4, 0.5); put('branch', 90.1, 'v', 0.6); put('branch', 92.4, 'low', 0.4, 0.5); put('branch', 93.4, 'q', 0.6);
    put('value', 96, 'v', 0.4); put('value', 100.8, 72, 0.5); chord('value', 107.2, ['q', 72, 'v'], 0.45);
    put('faster', 120.3, 'low', 0.5);
    for (let r = 0; r < 2; r++) { chord('faster', 124.2 + r * 0.6, ['q', 'k', 'v'], 0.45); put('faster', 124.4 + r * 0.6, 'score', 0.4); put('faster', 124.6 + r * 0.6, 'out', 0.4); }
    put('cores', 0.5, 'low', 0.4); put('cores', 1.4, 57, 0.4); put('cores', 6.4, 'score', 0.55); put('cores', 7.9, 'out', 0.55); chord('cores', 9.95, [45, 57, 'q', 'k', 'v'], 0.55);
    chord('home', 54.4, ['q', 'k', 'v', 'score', 'out'], 0.35); chord('home', 56.5, [38, 45, 'q', 'k', 'v'], 0.6);
    return all;
}
function score(rate = 48000) {
    const size = Math.ceil(LENGTH * rate) + rate, buffer = new AudioBuffer({ length: size, numberOfChannels: 2, sampleRate: rate }), out = [0, 1].map((ch) => buffer.getChannelData(ch)), kept = new Map();
    // the bar: its own pitch, two octaves above it for a moment, and the touch of the mallet
    const bar = (note, long) => {
        const key = `${note} ${long}`;
        if (kept.has(key)) return kept.get(key);
        const f = 440 * 2 ** ((note - 69) / 12), last = long * Math.min(1.6, 260 / f + 0.5), wave = new Float32Array(Math.round(last * rate));
        for (let i = 0; i < wave.length; i++) {
            const t = i / rate, w = 2 * Math.PI * f * t;
            wave[i] = (Math.sin(w) * Math.exp((-5 * t) / last) + 0.22 * Math.sin(3.98 * w) * Math.exp((-22 * t) / last) + 0.05 * Math.sin(9.6 * w) * Math.exp(-90 * t)) * Math.min(1, t / 0.002) * Math.min(1, (wave.length - i) / 800);
        }
        kept.set(key, wave);
        return wave;
    };
    for (const [at, note, force, long] of hits()) {
        const wave = bar(note, long), side = clamp((note - 65) / 40, -0.5, 0.5);
        // the stroke, and the room answering twice
        for (const [late, gain, turn] of [[0, 1, 1], [0.031, 0.16, -1], [0.067, 0.09, 1]]) {
            const from = Math.round((at + late) * rate);
            for (let ch = 0; ch < 2; ch++) { const g = 0.2 * force * gain * (1 + (ch ? 1 : -1) * side * turn), d = out[ch]; for (let i = 0; i < wave.length && from + i < size; i++) d[from + i] += g * wave[i]; }
        }
    }
    return buffer;
}
