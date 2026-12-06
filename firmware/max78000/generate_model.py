"""Regenerate the firmware CNN sources locally using ADI ai8x-synthesis."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import numpy as np


HERE = Path(__file__).resolve().parent
GENERATED = ("cnn.c", "cnn.h", "weights.h", "sampledata.h", "sampleoutput.h")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("directions", "defense"))
    parser.add_argument("--synthesis", required=True, type=Path)
    parser.add_argument("--checkpoint", type=Path, help="use a locally trained quantized model")
    args = parser.parse_args()
    synthesis = args.synthesis.expanduser().resolve()
    checkpoint = args.checkpoint.resolve() if args.checkpoint else HERE / "models" / f"{args.variant}.pt"
    with tempfile.TemporaryDirectory(prefix="voicehid-model-") as directory:
        output = Path(directory)
        sample = output / "selftest.npy"
        # Exercise the input layout with deterministic values unrelated to recorded speech.
        pattern = np.random.default_rng(78000).integers(-64, 64, (128, 128), dtype=np.int64)
        np.save(sample, pattern)
        subprocess.run([
            sys.executable, "ai8xize.py", "--test-dir", str(output),
            "--prefix", args.variant, "--checkpoint-file", str(checkpoint),
            "--config-file", "networks/kws20-v3-hwc.yaml", "--sample-input", str(sample),
            "--softmax", "--device", "MAX78000", "--timer", "0",
        ], cwd=synthesis, check=True)
        for filename in GENERATED:
            shutil.copyfile(output / args.variant / filename, HERE / args.variant / filename)


if __name__ == "__main__":
    main()
