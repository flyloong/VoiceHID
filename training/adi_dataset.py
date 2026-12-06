"""Dataset adapter installed temporarily in the chosen ai8x-training checkout."""
import os
from pathlib import Path

import ai8x
import torch
from torch.utils.data import Dataset


class VoiceHIDDataset(Dataset):
    def __init__(self, data, args, training):
        if training:
            x, y = data["train"]
            vx, vy = data["validation"]
            self.valid_indices = list(range(len(x), len(x) + len(vx)))
            self.x, self.y = torch.cat((x, vx)), torch.cat((y, vy))
        else:
            self.x, self.y = data["heldout"]
        self.transform = ai8x.normalize(args)

    def __len__(self):
        return len(self.y)

    def __getitem__(self, index):
        return self.transform(self.x[index].reshape(128, 128).T.float() / 256), int(self.y[index])


def load(data, load_train=True, load_test=True):
    _, args = data
    path = Path(os.environ["VOICEHID_DATASET_DIR"]) / "windows.pt"
    tensors = torch.load(path, map_location="cpu", weights_only=True)
    return (
        VoiceHIDDataset(tensors, args, True) if load_train else None,
        VoiceHIDDataset(tensors, args, False) if load_test else None,
    )


datasets = []
if "VOICEHID_DATASET_DIR" in os.environ:
    labels = tuple(os.environ["VOICEHID_LABELS"].split(","))
    datasets = [dict(name=os.environ["VOICEHID_DATASET_NAME"], input=(128, 128),
                     output=labels, weight=(1,) * len(labels), loader=load)]
