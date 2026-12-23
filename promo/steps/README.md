# The program is the graph

The promo film, drawn by one rule: everything on screen says something, and what says nothing is not drawn.

- From left to right is time, or what depends on what. Side by side is at the same time.
- A colour is a value, the same one in the code, in the graph and on the cores; a blend is made of what went into it.
- Pale has not happened yet, full has. A thing moves only when what it means changes.
- Nothing moves at an even pace. What goes to a place leaves at once and takes its time to arrive, a piece of work is
  done all of a sudden, on its note, and between two things that move there is a moment in which nothing does.
- What is spoken of has light of its own colour around it, and no line is drawn round it. A sheet stands a little above
  the ground, and a thread ends in a dot where its value comes in.
- An `if` is a frame with its two sides in it. The test comes to it from above, the side it takes fills, and one value
  leaves.
- The graph stays while it runs, and values go through it.
- The sound keeps the rule: a value is a note, heard when it has been computed. Run line by line the program is a tune,
  and run by what it depends on it is a chord and two more.

The numbers in the graph are computed, by the attention in `graph.js`, for two sentences of six words with weights
made up for the film; one of them takes one side of the `if`, and the other the other.

The way back in the last question is that of `0.5 * sum((out - y) ** 2)` for `wq`, worked out by hand from the lines
shown: seven steps in `scenes.js` at `BACK`, and at `READS` what each needs from the way there.

- `script.json` is the narration, scene by scene: the English that is read and the Chinese under the picture.
- `tools/voice.py` reads it, and writes `voice.mp3` and, in `voice.js`, the time of each word. The voice is `af_heart` of
  [Kokoro-82M](https://huggingface.co/hexgrad/Kokoro-82M) (Apache 2.0), run offline from a folder that holds the model.
- `draw.js` has the drawing tools, `graph.js` the program and its graph, and `scenes.js` the scenes, each under the one
  thing it has to make clear. A picture moves on the word that says it, so a changed sentence moves its picture along.
- `sound.js` computes the notes and puts them under the voice; `index.html` plays it all. It has to be served, as a page
  opened from disk may not read the voice. The bar has a piece for each scene, shows the
  picture of the time pointed at, and can be dragged; the arrows go five seconds, space plays and pauses, and `#t=85`
  starts there.

The fonts are those of `../stills` and `../attention`, whose licences are beside them. `../attention` is the earlier film.
