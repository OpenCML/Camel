// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The sound keeps the rule of the picture: a value is a note, heard when it has been computed. Under the narration the
// program itself is played, over and over: line by line it is a tune of five notes, one after another, and run by what
// depends on what it is a chord and two more, the same five in three beats. One struck bar of wood, computed here.
const NOTE = { q: 62, k: 69, v: 74, score: 65, out: 57, low: 45, tick: 86 };
// the five notes of the program again, in four harmonies
const TURNS = [[62, 69, 74, 65, 57], [62, 70, 74, 65, 58], [60, 69, 72, 65, 53], [60, 67, 72, 64, 55]];

function hits() {
    const all = [], start = (name) => SCENES.find((s) => s.name === name).at;
    const put = (scene, at, value, force = 0.5, long = 1) => all.push([start(scene) + at, NOTE[value] ?? value, force, long]);
    const together = (scene, at, values, force) => values.forEach((v) => put(scene, at, v, force, 1.6));
    const five = (scene, at, step, force) => ['q', 'k', 'v', 'score', 'out'].forEach((v, i) => put(scene, at + i * step, v, force, 1.2));
    const three = (scene, at, step, force) => { together(scene, at, ['q', 'k', 'v'], force); put(scene, at + step, 'score', force, 1.2); put(scene, at + 2 * step, 'out', force, 1.6); };

    // each piece of work after the last, and sooner, until it is no sooner; then core after core, and all of them at once
    const begin = 0.35, stop = heard('wall', 1, '2005') - 0.1, more = heard('wall', 2, 'more') - 0.5, all_ = heard('wall', 2, 'thousands'), dry = heard('wall', 3, 'but') - 0.1, comes = heard('wall', 3, 'programs') - 0.6;
    let w0 = 0;
    for (const w of SHRINK) { put('wall', reaches(YEARS, w0 / FLAT, begin, stop), 45, 0.45, 0.5); w0 += w; }
    // it slows down
    put('wall', stop, 33, 0.6, 1.8);
    for (let at = stop + 0.5; at < more; at += 0.5) put('wall', at, 45, 0.16, 0.4);
    for (let i = 0; i <= 12; i++) put('wall', reaches(glide, i / 12, more, all_ + 0.2), 45 + [0, 5, 7, 12, 17, 19, 24, 29, 31, 36, 41, 43, 48][i], 0.42 - i * 0.018);
    for (let n = 0, u = all_ + 0.4; u < dry; u += 2 * BEAT, n++) together('wall', u, n % 2 ? [45, 'k', 'v'] : [38, 'q', 'k', 'v'], 0.36);
    // and the program: five notes, one after another, on their own
    five('wall', comes + 0.95, 0.5, 0.45);

    for (let i = 0; i < 5; i++) put('need', heard('need', 1, 'five') + 0.1 + i * 0.15, ['q', 'k', 'v', 'score', 'out'][i], 0.22, 0.5);

    five('need', heard('need', 1, 'run') + 0.5, 0.5, 0.45);
    three('need', heard('need', 2, 'could') + 0.7, 0.35, 0.5);
    [['q'], ['k'], ['scores', 'score', 1], ['v']].forEach(([w, v = w, n = 0]) => put('need', heard('need', 3, w, n), v, 0.4));
    five('need', heard('need', 4, 'order') - 0.1, 0.16, 0.3); three('need', heard('need', 4, 'what') + 0.4, 0.3, 0.35);

    // in a row again, and slower
    three('guess', heard('guess', 0, 'graph') - 0.2, 0.3, 0.35); put('guess', heard('guess', 1, 'call'), 'low', 0.45); put('guess', heard('guess', 1, 'change'), 58, 0.3); put('guess', heard('guess', 1, 'change') + 0.15, 57, 0.3);
    five('guess', heard('guess', 2, 'keeps') + 0.8, 0.25, 0.35);

    const run = heard('record', 1, 'runs');
    ['q', 'k', 'v', 'score', 'out'].forEach((v, i) => put('record', run + 0.7 + i * 0.62, v, 0.35, 0.8));
    three('record', heard('record', 2, 'runs') + 0.26, 0.78, 0.4);
    three('record', heard('record', 3, 'works') - 0.02, 0.27, 0.25);
    put('record', heard('record', 5, 'runs') + 0.3, 'tick', 0.35, 0.6);
    three('record', heard('record', 5, 'graph', 1) + 0.16, 0.78, 0.3);
    // two programs are two notes that do not agree
    put('record', heard('record', 6, 'wrote'), 57, 0.45); put('record', heard('record', 6, 'runs'), 58, 0.45); put('record', heard('record', 7, 'not'), 57, 0.4); put('record', heard('record', 7, 'not'), 58, 0.4);

    put('camel', heard('camel', 0, 'camel'), 38, 0.5, 1.6); together('camel', heard('camel', 1, 'graph'), [38, 45, 'q', 'k', 'v'], 0.55);
    ['out', 'score', 'v', 'k', 'q'].forEach((v, i) => put('camel', heard('camel', 3, 'becomes') + 1.4 + i * 0.3, v, 0.35, 1.4));
    ['q', 'k', 'score', 'out'].forEach((v, i) => put('camel', heard('camel', 4) + 0.6 + i * 0.4, v, 0.25));

    for (let i = 0; i < 5; i++) put('order', heard('order', 0, 'order', 1) - 0.1 + i * 0.09, 57 + [0, 2, 4, 5, 7][i], 0.2, 0.4);
    put('order', heard('order', 1, 'value'), 'score', 0.35); put('order', heard('order', 1, 'something'), 'low', 0.45);
    put('order', heard('order', 2, 'prints'), 'tick', 0.3, 0.6); put('order', heard('order', 2, 'prints') + 0.45, 'tick', 0.3, 0.6);
    const free = heard('order', 2, 'everything'); together('order', free + 0.55, ['q', 'k', 'tick'], 0.45); put('order', free + 1.25, 'score', 0.45); put('order', free + 1.85, 'tick', 0.4, 0.8);
    together('choice', heard('choice', 0, 'both'), ['q', 'v'], 0.35);
    for (let i = 0; i < 6; i++) put('choice', heard('choice', 1, 'round') + 0.2 + i * 0.36, 50 + [0, 2, 4, 5, 7, 9][i], 0.35, 0.7);
    together('choice', heard('choice', 2, 'all') + 0.6, [50, 57, 62, 66, 69, 74], 0.4);
    ['q', 'k', 'v'].forEach((v, i) => put('same', heard('same', 1, 'names') + i * 0.12, v, 0.25, 0.6)); put('same', heard('same', 1, 'swap') + 0.5, 'low', 0.35);
    three('same', heard('same', 2, 'same'), 0.2, 0.4);

    together('run', heard('run', 1, 'start') + 1.2, ['q', 'k', 'v'], 0.6);
    put('run', heard('run', 2, 'wait') + 1.5, 'score', 0.6, 1.8);
    put('run', heard('run', 3, 'side'), 'low', 0.45); put('run', heard('run', 3, 'side') + 1.1, 72, 0.45);
    const value = heard('run', 4, 'value'), out = heard('run', 4, 'no') + 1.4, second = ended('run', 4) + 0.6;
    put('run', value + 1, 'tick', 0.35, 0.6); put('run', value + 1.4, 67, 0.4); put('run', out, 'out', 0.6, 1.8); put('run', out, 45, 0.45, 1.8);
    // the second input takes the other side, and another note for it
    together('run', second + 0.8, ['q', 'k', 'v'], 0.45); put('run', second + 1.4, 'score', 0.45); put('run', second + 1.9, 64, 0.45); put('run', second + 2.65, 'tick', 0.3, 0.6); put('run', second + 3.1, 'out', 0.5, 1.6);


    put('value', heard('value', 1, 'value'), 'v', 0.35); put('value', heard('value', 2, 'loss'), 'low', 0.35); together('value', heard('value', 4, 'use') + 0.3, ['q', 'k', 'v'], 0.3);
    ['out', 'score', 'k', 'q'].forEach((v, i) => put('value', heard('value', 3, 'returns') + 0.4 + i * 0.42, v, 0.32));
    together('value', heard('value', 5, 'returns') + 0.6, [50, 'q', 'k', 'v'], 0.4);
    put('value', heard('value', 5, 'many') + 0.2, 'q', 0.35);
    [57, 62, 69].forEach((v, i) => put('value', heard('value', 8, 'combined') - 0.4 + i * 0.3, v, 0.35, 1.2));
    [62, 66, 69].forEach((v, i) => put('value', heard('value', 9, 'functions') + i * 0.12, v, 0.3)); together('value', heard('value', 10, 'program'), [50, 57, 62, 66], 0.35);
    put('value', heard('value', 7, 'everywhere') + 0.4, 'low', 0.45, 1.5); together('value', heard('value', 7, 'everywhere') + 0.6, ['q', 'v'], 0.35);
    [50, 57, 62, 69].forEach((v, i) => put('value', heard('value', 8) + 0.3 + i * 0.62, v, 0.4, 1.2));

    together('home', heard('home', 1, 'cpu'), [45, 'q'], 0.35); together('home', heard('home', 1, 'gpu'), [45, 'q', 'k', 'v'], 0.4);
    together('home', heard('home', 2, 'changed'), [38, 45, 'q', 'k', 'v'], 0.45);
    together('home', heard('home', 3, 'changed') + 0.9, ['q', 'k', 'v', 'score', 'out'], 0.4);
    together('home', heard('home', 4, 'program') + 0.5, [38, 45, 'q', 'k', 'v'], 0.6);

    // the program under it all: five beats to a turn while it is run in lines, and three once it is a graph
    const under = (from, to, step, graph) => {
        const beats = graph ? [[0, 1, 2], [3], [4]] : [[0], [1], [2], [3], [4]];
        for (let n = 0, at = from; at + step * beats.length < to; n++) for (const b of beats) { b.forEach((k) => all.push([at, TURNS[n % 4][k] - (graph ? 0 : 12), 0.17, 1.2])); at += step; }
    };
    under(start('need') + 0.6, start('need') + heard('need', 1, 'run'), 0.4);
    under(start('record') + 0.5, start('record') + run, 0.4);
    under(start('record') + heard('record', 3), start('record') + heard('record', 5), 0.4);
    under(start('value') + 0.4, start('value') + heard('value', 8), 0.4, true);
    under(start('home') + 0.4, start('home') + heard('home', 2) - 0.3, 0.3, true);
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
