// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Runs in the browser that render.cjs starts: shoots the frames and hands back a sheet or a film.
(async () => {
    await new Promise((r) => setTimeout(r, 1500));
    await load();
    const w = JOB.w, h = (w * 9) / 16, film = await (async () => {
        for (let i = 0; ; i++) {
            try { return new Film(w, h, JOB.n); } catch (e) { if (i === 1) throw e; await new Promise((r) => setTimeout(r, 1500)); }
        }
    })(), gl = film.renderer.getContext();
    const alive = () => { if (gl.isContextLost()) throw new Error('graphics context lost'); };
    const frame = document.createElement('canvas');
    frame.width = w;
    frame.height = h;
    const g = frame.getContext('2d');
    const paint = (t) => {
        g.drawImage(film.shoot(t, 0.5 / JOB.fps), 0, 0);
        alive();
    };
    if (JOB.mode === 'still') {
        const ts = JOB.times.split(',').map(Number), k = Math.ceil(Math.sqrt(ts.length)), sheet = document.createElement('canvas');
        sheet.width = 1920;
        sheet.height = (1080 / k) * Math.ceil(ts.length / k);
        const s = sheet.getContext('2d'), t0 = performance.now();
        ts.forEach((t, i) => { paint(t); s.drawImage(frame, ((i % k) * 1920) / k, (Math.floor(i / k) * 1080) / k, 1920 / k - 2, 1080 / k - 2); });
        s.getImageData(0, 0, 1, 1);
        await tell('/say', `${((performance.now() - t0) / ts.length).toFixed(0)} ms a frame at ${JOB.n} exposures`);
        return tell('/done', await new Promise((r) => sheet.toBlob(r)));
    }
    const [from, to] = JOB.times.split('-').map(Number), total = Math.round((to - from) * JOB.fps);
    const target = new Mp4Muxer.ArrayBufferTarget();
    const muxer = new Mp4Muxer.Muxer({ target, fastStart: 'in-memory', video: { codec: 'avc', width: w, height: h, frameRate: JOB.fps }, audio: { codec: 'aac', numberOfChannels: 2, sampleRate: 48000 } });
    const fail = (e) => tell('/fail', 'encoder: ' + e.message);
    const video = new VideoEncoder({ output: (k, m) => muxer.addVideoChunk(k, m), error: fail });
    video.configure({ codec: 'avc1.640028', width: w, height: h, bitrate: 14e6, framerate: JOB.fps, latencyMode: 'quality' });
    const t0 = performance.now();
    for (let i = 0; i < total; i++) {
        paint(from + i / JOB.fps);
        const f = new VideoFrame(frame, { timestamp: (i * 1e6) / JOB.fps, duration: 1e6 / JOB.fps });
        video.encode(f, { keyFrame: i % (2 * JOB.fps) === 0 });
        f.close();
        while (video.encodeQueueSize > 4) await new Promise((r) => setTimeout(r, 5));
        if (i % 30 === 29) await tell('/say', `${i + 1}/${total}  ${((performance.now() - t0) / (i + 1)).toFixed(0)} ms a frame`);
    }
    await video.flush();
    const sound = await score(from, to), audio = new AudioEncoder({ output: (k, m) => muxer.addAudioChunk(k, m), error: fail });
    audio.configure({ codec: 'mp4a.40.2', numberOfChannels: 2, sampleRate: 48000, bitrate: 192000 });
    for (let i = 0; i < sound.length; i += 4800) {
        const n = Math.min(4800, sound.length - i), data = new Float32Array(2 * n);
        for (const ch of [0, 1]) data.set(sound.getChannelData(ch).subarray(i, i + n), ch * n);
        audio.encode(new AudioData({ format: 'f32-planar', sampleRate: 48000, numberOfFrames: n, numberOfChannels: 2, timestamp: (i / 48000) * 1e6, data }));
    }
    await audio.flush();
    muxer.finalize();
    await tell('/done', target.buffer);
})();
