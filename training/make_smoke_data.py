"""Write synthetic PCM fixtures for build verification, never for accuracy claims."""
import argparse
import hashlib
import json
from pathlib import Path
import wave

import numpy as np

from train import LABELS, RATE


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    rng = np.random.default_rng(78000)
    t = np.arange(2 * RATE) / RATE
    speech = (t >= .5) & (t < .85)
    for index, label in enumerate(LABELS):
        for trial, split in enumerate(("train", "train", "heldout")):
            folder = args.output / f"{label}-{trial}"
            folder.mkdir()
            samples = rng.normal(0, 20, len(t))
            if label != "blank":
                samples += 2800 * speech * np.sin(2 * np.pi * (200 + index * 137 + trial * 17) * t)
            pcm = samples.astype("<i2").tobytes()
            with wave.open(str(folder / "audio.wav"), "wb") as output:
                output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
                output.writeframes(pcm)
            row = dict(label=label, planned_split=split, content_confirmed=True,
                       analysis=dict(onset_s=.5), speech_end_s=.85,
                       integrity=dict(adc_overruns=0), pcm_sha256=hashlib.sha256(pcm).hexdigest())
            (folder / "trace.json").write_text(json.dumps(row), encoding="utf-8")


if __name__ == "__main__":
    main()
