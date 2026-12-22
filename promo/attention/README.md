# You wrote the graph

Eighteen seconds of the promo film at finished quality: attention read line by line, taken apart into what waits for
what, and run.

- `film.js` draws any instant as a pure function of time. The run is computed there: six words, 16 dimensions, seeded
  random weights, and the same operations as the program on screen.
- `sound.js` makes the sound from the same beat grid and the same events.
- `index.html` plays both live, one exposure a frame.
- `render.cjs` renders in a headless browser and encodes with it:
  - `node render.cjs still out.png 0.5,3,8` puts frames on one sheet;
  - `node render.cjs film out.mp4 0-18 --muxer mp4-muxer.js` makes the 1080p60 film, each frame the mean of up to
    twenty exposures. It needs [mp4-muxer](https://www.npmjs.com/package/mp4-muxer) 5.1.3 (MIT).
- `fonts/` holds cuts of Roboto Flex, Newsreader and Cascadia Mono (SIL OFL, licences beside them), made by
  `tools/make_fonts.py`.
