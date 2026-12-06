"""Prepare labeled board WAVs, train KWS20 v3, and quantize for MAX78000."""
import argparse
from collections import Counter
import ctypes as ct
import hashlib
import json
import os
from pathlib import Path
import subprocess
from uuid import uuid4
import wave

import numpy as np
import torch


HERE = Path(__file__).resolve().parent
LABELS = ("shang", "xia", "zuo", "you", "unknown", "blank", "fang", "shan")
RATE = 16000
WINDOW = 3200


def read_recordings(folder, labels, seed):
    groups = {}
    hashes = set()
    for path in sorted(folder.glob("*/trace.json")):
        row = json.loads(path.read_text(encoding="utf-8"))
        if not row["content_confirmed"] or row.get("rejected") or row["label"] not in labels:
            continue
        with wave.open(str(path.with_name("audio.wav")), "rb") as audio:
            if (audio.getframerate(), audio.getnchannels(), audio.getsampwidth()) != (RATE, 1, 2):
                raise ValueError(f"{path.parent.name}: expected PCM16 mono at 16000 Hz")
            pcm = audio.readframes(audio.getnframes())
        digest = hashlib.sha256(pcm).hexdigest()
        split = row["planned_split"]
        start, end = row["analysis"]["onset_s"], row["speech_end_s"]
        if (digest != row["pcm_sha256"] or digest in hashes or
                row["integrity"]["adc_overruns"] or len(pcm) != 64000 or
                split not in ("train", "heldout") or not .05 <= start < end <= 1.95 or end - start < .0799):
            raise ValueError(f"{path.parent.name}: check integrity, split or annotation")
        hashes.add(digest)
        item = dict(id=path.parent.name, label=row["label"], split=split,
                    start=start, end=end, pcm_sha256=digest)
        groups.setdefault((row["label"], split), []).append((item, np.frombuffer(pcm, dtype="<i2")))
    rng = np.random.default_rng(seed)
    records = []
    for label in labels:
        train = groups.get((label, "train"), [])
        heldout = groups.get((label, "heldout"), [])
        if len(train) < 2 or not heldout:
            raise ValueError(f"{label}: need at least 2 training and 1 heldout clips")
        for i in rng.permutation(len(train))[:max(1, len(train) // 5)]:
            train[i][0]["split"] = "validation"
        records.extend(train + heldout)
    return records


def feature_extractor(variant, directory):
    source = HERE.parent / "firmware/max78000" / variant / "voice_features.c"
    library = directory / "features.so"
    subprocess.run(["gcc", "-shared", "-fPIC", "-O2", "-ffp-contract=off",
                    str(source), "-o", str(library)], check=True)
    feature = ct.CDLL(str(library)).voice_features
    feature.argtypes = [ct.POINTER(ct.c_int16), ct.c_uint, ct.POINTER(ct.c_int8), ct.c_int]
    feature.restype = None
    return feature


def make_windows(records, labels, variant, directory, seed):
    feature = feature_extractor(variant, directory)
    rng = np.random.default_rng(seed)
    buckets = {split: ([], []) for split in ("train", "validation", "heldout")}
    for row, pcm in records:
        start, end = (round(row[key] * RATE) for key in ("start", "end"))
        # Early supervised windows end after 75 ms of a command and contain no future audio.
        first = start + (1200 if row["label"] not in ("unknown", "blank") else 800)
        last = min(end, start + 4800) if row["label"] not in ("unknown", "blank") else end
        positions = np.arange(first, last + 1, 160)
        if len(positions) > 16:
            positions = np.linspace(first, last, 16, dtype=int)
        for position in positions:
            samples = pcm[max(0, position - WINDOW):position]
            window = np.pad(samples, (WINDOW - len(samples), 0))
            variants = [window]
            if row["split"] == "train":
                noisy = window * rng.uniform(.6, 1.5) + rng.normal(0, rng.uniform(5, 30), WINDOW)
                variants.append(np.clip(noisy, -32768, 32767).astype(np.int16))
            for audio in variants:
                result = np.empty(16384, dtype=np.int8)
                feature(audio.ctypes.data_as(ct.POINTER(ct.c_int16)), WINDOW,
                        result.ctypes.data_as(ct.POINTER(ct.c_int8)), 0)
                x, y = buckets[row["split"]]
                x.append((result.astype(np.int16) + 128).astype(np.uint8))
                y.append(labels.index(row["label"]))
    data = {key: (torch.from_numpy(np.stack(x)), torch.tensor(y)) for key, (x, y) in buckets.items()}
    torch.save(data, directory / "windows.pt")


def run_logged(command, cwd, log, env=None):
    with log.open("w", encoding="utf-8") as output:
        status = subprocess.run(command, cwd=cwd, env=env, stdout=output, stderr=subprocess.STDOUT)
    if status.returncode:
        raise RuntimeError(f"Command failed. See {log}")


def train(args, directory, labels):
    training = args.ai8x_training.resolve()
    synthesis = args.synthesis.resolve()
    name = "VOICEHID_" + uuid4().hex[:10].upper()
    loader = training / "datasets" / f"{name.lower()}.py"
    tag = "voicehid"
    env = dict(os.environ, VOICEHID_DATASET_DIR=str(directory), VOICEHID_DATASET_NAME=name,
               VOICEHID_LABELS=",".join(labels))
    policy = directory / "qat.yaml"
    policy.write_text("---\nstart_epoch: 1\nweight_bits: 8\n", encoding="utf-8")
    with loader.open("x", encoding="utf-8") as output:
        adapter = (HERE / "adi_dataset.py").read_text(encoding="utf-8")
        output.write(adapter.replace('if "VOICEHID_DATASET_DIR" in os.environ:',
                                     f'if os.environ.get("VOICEHID_DATASET_NAME") == {name!r}:'))
    try:
        run_logged([
            str(training / ".venv/bin/python"), "train.py", "--model", "ai85kws20netv3",
            "--dataset", name, "--use-bias", "--device", "MAX78000", "--compiler-mode", "none",
            "--qat-policy", str(policy), "--workers", "0", "--batch-size", "32",
            "--epochs", str(args.epochs), "--optimizer", "Adam", "--lr", ".001", "--wd", "0",
            "--deterministic", "--seed", str(args.seed), "--name", tag, "--out-dir", str(directory / "logs"),
            *([] if args.gpu else ["--cpu"]),
        ], training, directory / "train.log", env)
    finally:
        loader.unlink()
    checkpoints = list((directory / "logs").glob(f"{tag}*/*qat*checkpoint.pth.tar"))
    if len(checkpoints) != 1:
        raise ValueError(f"Expected one final QAT checkpoint in {directory / 'logs'}")
    output = directory / "trained-q.pth.tar"
    run_logged([str(synthesis / ".venv/bin/python"), "quantize.py", str(checkpoints[0]),
                str(output), "--device", "MAX78000"], synthesis, directory / "quantize.log")
    print(f"Quantized checkpoint: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("directions", "defense"))
    parser.add_argument("--recordings", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--ai8x-training", type=Path)
    parser.add_argument("--synthesis", type=Path)
    parser.add_argument("--epochs", type=int, default=12)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--gpu", action="store_true")
    args = parser.parse_args()
    if not args.prepare_only and (args.epochs < 2 or not args.ai8x_training or not args.synthesis):
        parser.error("training requires at least 2 epochs and both AI8x tool paths")
    labels = LABELS[:6] if args.variant == "directions" else LABELS
    records = read_recordings(args.recordings, labels, args.seed)
    directory = args.out.resolve()
    directory.mkdir(parents=True, exist_ok=False)
    (directory / "manifest.json").write_text(json.dumps(
        dict(variant=args.variant, seed=args.seed, labels=labels, clips=[row for row, _ in records]),
        indent=2,
    ), encoding="utf-8")
    print(Counter((row["label"], row["split"]) for row, _ in records), flush=True)
    make_windows(records, labels, args.variant, directory, args.seed)
    if not args.prepare_only:
        train(args, directory, labels)


if __name__ == "__main__":
    main()
