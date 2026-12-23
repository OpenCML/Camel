# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Reads script.json aloud with Kokoro-82M and writes voice.mp3 and voice.js, the time of every sentence and word.
Usage: voice.py MODEL_FOLDER [VOICE] [SPEED], the folder being a copy of huggingface.co/hexgrad/Kokoro-82M. The film is cut to voice.js, so a new reading moves the picture with it.
A sentence once read is kept in MODEL_FOLDER/read and is not read again."""
import hashlib
import json
import os
import re
import sys

import numpy as np
import soundfile as sf
from kokoro import KModel, KPipeline

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
RATE = 24000
folder = sys.argv[1]
voice = os.path.join(folder, "voices", (sys.argv[2] if len(sys.argv) > 2 else "af_heart") + ".pt")
speed = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
REPO = "hexgrad/Kokoro-82M"
model = KModel(repo_id=REPO, config=os.path.join(folder, "config.json"), model=os.path.join(folder, "kokoro-v1_0.pth")).eval()
pipe = KPipeline(lang_code="a", repo_id=REPO, model=model)
scenes = json.load(open(os.path.join(HERE, "script.json"), encoding="utf-8"))
parts, at, out = [], 0.0, []


def read(said):
    """The sound of a sentence, and its words with the second each begins."""
    kept = os.path.join(folder, "read", hashlib.sha1(f"{voice}|{speed}|{said}".encode()).hexdigest())
    if not os.path.exists(kept + ".json"):
        os.makedirs(os.path.dirname(kept), exist_ok=True)
        sounds, words, at = [], [], 0.0
        for piece in pipe(said, voice=voice, speed=speed):
            sounds.append(piece.audio.numpy())
            words += [[t.text.lower(), round(at + t.start_ts, 2)] for t in piece.tokens or [] if t.start_ts is not None and re.search(r"\w", t.text)]
            at += len(sounds[-1]) / RATE
        np.save(kept + ".npy", np.concatenate(sounds))
        json.dump(words, open(kept + ".json", "w"))
        print(said, flush=True)
    return np.load(kept + ".npy"), json.load(open(kept + ".json"))


def quiet(seconds):
    global at
    parts.append(np.zeros(round(seconds * RATE), dtype=np.float32))
    at += len(parts[-1]) / RATE


for scene in scenes:
    begins, lines = at, []
    quiet(scene["lead"])
    for i, line in enumerate(scene["lines"]):
        first = at
        sound, words = read(line.get("say", line["en"]).replace("’", "'"))
        words = [[w, round(first - begins + t, 2)] for w, t in words]
        parts.append(sound)
        at += len(sound) / RATE
        lines.append({"at": round(first - begins, 2), "end": round(at - begins, 2), "words": words})
        if i + 1 < len(scene["lines"]):
            quiet(line.get("gap", 0.5))
    quiet(scene["tail"])
    out.append({"name": scene["name"], "at": round(begins, 3), "length": round(at - begins, 3),
                "lines": [{**a, "zh": b["zh"], "en": b["en"]} for a, b in zip(lines, scene["lines"])]})
sound = np.concatenate(parts)
sf.write(os.path.join(HERE, "voice.mp3"), sound * 0.9 / np.abs(sound).max(), RATE, format="MP3")
rows = ",\n".join("    " + json.dumps(s, ensure_ascii=False) for s in out)
with open(os.path.join(HERE, "voice.js"), "w", encoding="utf-8", newline="\n") as f:
    f.write("// Copyright (c) the OpenCML Organization\n// SPDX-License-Identifier: MIT\n\n"
            f"// Written by tools/voice.py from script.json: when each scene, sentence and word begins, in seconds.\nconst VOICE = [\n{rows},\n];\n")
print(f"{at:.1f} s", [(s["name"], s["length"]) for s in out])
