# The program is the graph

The promo film, about three minutes: a voice explains, and the picture shows it happening.

1. Attention in Python, read line by line; three of its lines wait for nothing, and the code cannot say so.
2. What waits for what decides what can run at once, backwards, or not at all, so tools record a run to find out. A
   recording knows only the road it took, and gives −0.2 where the program gives 0.045.
3. The same program in Camel is the graph: it is taken out of the page and run.
4. What follows: both roads of an `if` are in the graph; `grad` and `vmap` are functions from graph to graph; a rewrite
   rule applies everywhere; whatever is not waiting runs in parallel; the order that matters is an edge.
5. Put together, they fit a line in thirty rounds, and the film goes back to the page it began with.

- `film.js` holds the narration, the attention program and the drawing; `acts.js` holds the scenes around it. Any instant
  is a pure function of time, and the numbers of attention, the loss, its derivative, the schedule and the training are
  computed there.
- `sound.js` computes the sound from a model of a plucked string, on the same cues: the steps on screen are the player.
- `SAY` in `film.js` is the narration, with the time of each sentence. The page can read it with the browser's own voice
  as a stand-in for the recording.
- `index.html` plays both live, one exposure a frame. The arrows go five seconds back and forth; `#t=85` starts there.
- `render.cjs` renders in a headless browser and encodes with it:
  - `node render.cjs still out.png 0.5,3,8` puts frames on one sheet;
  - `node render.cjs film out.mp4 0-177.4 --three three.min.js --muxer mp4-muxer.js` makes the 1080p60 film, each frame the mean of up to
    twenty exposures. Both need three.js r160 (MIT), and the film needs [mp4-muxer](https://www.npmjs.com/package/mp4-muxer) 5.1.3 (MIT).
- `fonts/` holds cuts of Roboto Flex, Newsreader and Cascadia Mono (SIL OFL, licences beside them), made by
  `tools/make_fonts.py`.
