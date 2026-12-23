// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The sound keeps the rule of the picture: a value is a note, heard when it has been computed. Under the narration the
// program itself is played, over and over: line by line it is a tune of five notes, one after another, and run by what
// depends on what it is a chord and two more, the same five in three beats. One struck bar of wood, computed here.
const NOTE = { q: 62, k: 69, v: 74, score: 65, out: 57, file: 60, low: 45, tick: 86 };
// the five notes of the program again, in four harmonies
const TURNS = [[62, 69, 74, 65, 57], [62, 70, 74, 65, 58], [60, 69, 72, 65, 53], [60, 67, 72, 64, 55]];

function hits() {
    const all = [], start = (name) => SCENES.find((s) => s.name === name).at;
    const put = (scene, at, value, force = 0.5, long = 1) => all.push([start(scene) + at, NOTE[value] ?? value, force, long]);
    const together = (scene, at, values, force) => values.forEach((v) => put(scene, at, v, force, 1.6));
    const five = (scene, at, step, force) => ['q', 'k', 'v', 'score', 'out'].forEach((v, i) => put(scene, at + i * step, v, force, 1.2));
    const three = (scene, at, step, force) => { together(scene, at, ['q', 'k', 'v'], force); put(scene, at + step, 'score', force, 1.2); put(scene, at + 2 * step, 'out', force, 1.6); };

    // each doubling of the wall is a step up, and the last of it all of them at once
    const grow = heard('wall', 1) - 0.5, grown = heard('wall', 1, 'working') + 0.2, near = heard('wall', 3) + 0.6;
    for (let i = 0; i <= 12; i++) put('wall', mix(grow, grown, i / 12), 45 + [0, 5, 7, 12, 17, 19, 24, 29, 31, 36, 41, 43, 48][i], 0.42 - i * 0.018);
    together('wall', heard('wall', 1, 'moment'), [45, 57, 'q', 'k', 'v'], 0.4);
    for (let at = near; at < start('line') - start('wall') + 3; at += BEAT) put('wall', at, 'low', 0.3, 0.5);
    ['word', 'at', 'a', 'time'].forEach((w) => put('line', heard('line', 1, w), 57, 0.4, 0.4));
    put('line', heard('line', 1, 'programming'), 50, 0.45);

    const top = heard('hidden', 1);
    five('hidden', top + 0.6, 0.62, 0.45);
    put('hidden', heard('hidden', 3, 'q'), 'q', 0.4); put('hidden', heard('hidden', 3, 'k'), 'k', 0.4); put('hidden', heard('hidden', 3, 'v'), 'v', 0.4);
    three('hidden', ended('hidden', 5) + 0.1, 0.35, 0.5);
    put('two', heard('two', 2, 'print'), 'tick', 0.3, 0.6);
    // two programs are two notes that do not agree
    put('two', heard('two', 4, 'wrote'), 57, 0.45); put('two', heard('two', 4, 'runs'), 58, 0.45); put('two', heard('two', 4, 'runs'), 57, 0.3);

    together('turn', heard('turn', 1, 'camel'), [38, 45, 'q', 'k', 'v'], 0.5);
    const away = heard('turn', 4) + 0.2;
    ['out', 'score', 'v', 'k', 'q'].forEach((v, i) => put('turn', away + 1.6 + i * 0.32, v, 0.35, 1.4));

    const go = heard('run', 1, 'go');
    together('run', go + 1.5, ['q', 'k', 'v'], 0.6);
    put('run', heard('run', 2, 'wait') + 2.6, 'score', 0.6, 1.8);
    for (let i = 0; i < 6; i++) put('run', heard('run', 3) + 0.4 + (i + 1) * (heard('run', 3, 'weights') + 1.1 - heard('run', 3)) / 6, 65 + [0, 4, 7, 12, 16, 19][i], 0.2, 0.6);
    put('run', heard('run', 4, 'finally') + 1.2, 'out', 0.6, 1.8); put('run', heard('run', 4, 'finally') + 1.2, 45, 0.45, 1.8);

    five('count', heard('count', 0, 'one') + 0.5, 0.5, 0.5);
    three('count', heard('count', 1) + 0.6, 0.5, 0.55);
    three('count', heard('count', 2) + 0.4, 0.5, 0.4);
    for (const i of [0, 1]) three('same', heard('same', i, 'same') + 0.05, 0.09, 0.32);
    put('order', heard('order', 1, 'write') + 0.7, 'tick', 0.25, 0.5); put('order', heard('order', 1, 'write') + 1.6, 'file', 0.5, 1.4); put('order', heard('order', 1, 'waits') + 1.5, 67, 0.5, 1.4);
    put('branch', heard('branch', 2, 'one') + 1.0, 'v', 0.5); put('branch', heard('branch', 3, 'number') + 0.8, 'q', 0.5);
    MORE.forEach((e, i) => put('branch', ended('branch', 3) + 0.6 + i * 0.13, road(e), 0.28, 0.6));
    put('value', heard('value', 0, 'value'), 'v', 0.35); put('value', heard('value', 1, 'grad') + 1.4, 72, 0.4); together('value', heard('value', 3) + 1.4, [60, 'k', 72], 0.35);
    put('faster', heard('faster', 1, 'everywhere') + 0.3, 'low', 0.45, 1.5); together('faster', heard('faster', 3, 'goes') + 0.4, [45, 'q', 'k', 'v'], 0.45);
    together('home', heard('home', 0, 'changed') + 0.9, ['q', 'k', 'v', 'score', 'out'], 0.35);
    together('home', heard('home', 1, 'program') + 0.5, [38, 45, 'q', 'k', 'v'], 0.6);

    // the program under it all: five beats to a turn while it is run in lines, and three once it is a graph
    const under = (from, to, step, graph) => {
        const beats = graph ? [[0, 1, 2], [3], [4]] : [[0], [1], [2], [3], [4]];
        for (let n = 0, at = from; at + step * beats.length < to; n++) for (const b of beats) { b.forEach((k) => all.push([at, TURNS[n % 4][k] - (graph ? 0 : 12), 0.17, 1.2])); at += step; }
    };
    under(start('line') + ended('line', 1) + 0.5, start('hidden') + 0.2, 0.4);
    under(start('hidden') + ended('hidden', 2), start('hidden') + heard('hidden', 5), 0.4);
    under(start('two') + 0.5, start('two') + heard('two', 4) - 0.3, 0.4);
    under(start('order') + 0.4, start('faster') + heard('faster', 2), 0.4, true);
    under(start('faster') + ended('faster', 3) + 0.4, start('home') + heard('home', 0, 'changed'), 0.3, true);
    return all;
}

// The narration with the notes under it, in one buffer.
function score(voice, rate = 48000) {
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
        // a note gives way while someone is speaking
        const wave = bar(note, long), side = clamp((note - 65) / 40, -0.5, 0.5), under = SAID.some((l) => at > l.from - 0.15 && at < l.to) ? 0.55 : 1;
        // the stroke, and the room answering twice
        for (const [late, gain, turn] of [[0, 1, 1], [0.031, 0.16, -1], [0.067, 0.09, 1]]) {
            const from = Math.round((at + late) * rate);
            for (let ch = 0; ch < 2; ch++) { const g = 0.24 * force * under * gain * (1 + (ch ? 1 : -1) * side * turn), d = out[ch]; for (let i = 0; i < wave.length && from + i < size; i++) d[from + i] += g * wave[i]; }
        }
    }
    const said = voice.getChannelData(0);
    for (const d of out) for (let i = 0; i < said.length && i < size; i++) d[i] = Math.tanh(d[i] + said[i]);
    return buffer;
}
