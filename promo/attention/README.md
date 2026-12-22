# The program is the graph

The promo film, about three minutes: a voice explains, and the picture shows it happening.

1. Hardware went parallel, and AI found work for all of it. Programs are still written one line at a time.
2. In attention, three lines wait for nothing. The math knows that; the code cannot say it.
3. Tools trace the code to win the graph back. A print is heard once, a branch cannot be followed, and there are two
   programs: the one you wrote and the one that runs.
4. In Camel there is one. It is taken out of the page and run; a new name or a new order of lines leaves it as it was,
   and the order that matters is an edge.
5. The graph is a value: `grad`, `vmap` and rewriting are functions from graph to graph.
6. It is laid over the hardware of the opening, and every answer replaces the work behind it. The hardware changed, so
   we changed the language.

- `film.js` holds the scenes with their narration (`SCENES`), the attention program and the drawing; `acts.js` holds the
  scenes around it. Each scene has its own clock, so one can be moved or cut without touching the others. The numbers
  of attention, the loss, its derivative and the schedule are computed there.
- `sound.js` computes the sound from a model of a plucked string, on the same cues: the steps on screen are the player.
- Colours: teal, indigo and rose are values, and coral is only ever what is being worked on now.
- `say` in each scene is its narration, with the time of each sentence. The page can read it with the browser's own voice
  as a stand-in for the recording.
- `index.html` plays both live, one exposure a frame. The arrows go five seconds back and forth; `#t=85` starts there.
- `render.cjs` renders in a headless browser and encodes with it:
  - `node render.cjs still out.png 0.5,3,8` puts frames on one sheet;
  - `node render.cjs film out.mp4 0-184.8 --three three.min.js --muxer mp4-muxer.js` makes the 1080p60 film, each frame the mean of up to
    twenty exposures. Both need three.js r160 (MIT), and the film needs [mp4-muxer](https://www.npmjs.com/package/mp4-muxer) 5.1.3 (MIT).
- `fonts/` holds cuts of Roboto Flex, Newsreader and Cascadia Mono (SIL OFL, licences beside them), made by
  `tools/make_fonts.py`.
