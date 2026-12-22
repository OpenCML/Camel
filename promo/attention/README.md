# The program is the graph

A minute of the promo film: a voice explains attention, and the picture shows the code, takes it apart into what waits
for what, runs it, and puts it back.

- `film.js` draws any instant as a pure function of time. The run is computed there: six words, 16 dimensions, seeded
  random weights, and the same operations as the program on screen.
- `sound.js` computes the sound from a model of a plucked string, on the same cues: q, k and v are a tune when the lines
  run one by one and a chord when they run at once, and the numbers of the run are the player.
- `SAY` in `film.js` is the narration, with the time of each sentence. The page can read it with the browser's own voice
  as a stand-in for the recording.
- `index.html` plays both live, one exposure a frame.
- `render.cjs` renders in a headless browser and encodes with it:
  - `node render.cjs still out.png 0.5,3,8` puts frames on one sheet;
  - `node render.cjs film out.mp4 0-60.8 --three three.min.js --muxer mp4-muxer.js` makes the 1080p60 film, each frame the mean of up to
    twenty exposures. Both need three.js r160 (MIT), and the film needs [mp4-muxer](https://www.npmjs.com/package/mp4-muxer) 5.1.3 (MIT).
- `fonts/` holds cuts of Roboto Flex, Newsreader and Cascadia Mono (SIL OFL, licences beside them), made by
  `tools/make_fonts.py`.
