"""Download and verify the real-speech subset used by NoiseNet training.

Mini LibriSpeech (OpenSLR SLR31) is a small subset of LibriSpeech, licensed
under CC BY 4.0 (commercial use allowed with attribution):

    LibriSpeech (c) 2014 by Vassil Panayotov
    https://www.openslr.org/31
    https://creativecommons.org/licenses/by/4.0/

Two archives are downloaded and checked against the official MD5 sums:
  * dev-clean-2.tar.gz   ~126 MB, 26 speakers, 2.04 h  (validation + test)
  * train-clean-5.tar.gz ~332 MB, 28 speakers, 5.31 h  (training)

The speaker sets are disjoint. Training code splits dev speakers into two
speaker-disjoint folds (even/odd), so validation and test never share a
speaker with each other or with training.

The audio stays outside git in training/dataset/real/ (the whole
training/dataset/ tree is ignored). Run this script once before
training with --real-root training/dataset/real/librispeech.

Usage:
    .venv/bin/python training/prepare_speech.py
    .venv/bin/python training/prepare_speech.py --dest training/dataset/real/librispeech
"""

from __future__ import annotations

import argparse
import hashlib
import os
import tarfile
import urllib.request

ARCHIVES = {
    "dev-clean-2.tar.gz": dict(
        url="https://openslr.trmal.net/resources/31/dev-clean-2.tar.gz",
        fallback="https://www.openslr.org/resources/31/dev-clean-2.tar.gz",
        md5="6d7ab67ac6a1d2c993d050e16d61080d",
        split="dev-clean-2",
    ),
    "train-clean-5.tar.gz": dict(
        url="https://openslr.trmal.net/resources/31/train-clean-5.tar.gz",
        fallback="https://www.openslr.org/resources/31/train-clean-5.tar.gz",
        md5="5df7d4e78065366204ca6845bb08f490",
        split="train-clean-5",
    ),
}


def md5sum(path: str) -> str:
    digest = hashlib.md5()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url: str, path: str) -> None:
    print(f"downloading {url}", flush=True)
    tmp = path + ".part"
    with urllib.request.urlopen(url, timeout=60) as response, open(tmp, "wb") as out:
        while True:
            chunk = response.read(1 << 20)
            if not chunk:
                break
            out.write(chunk)
    os.replace(tmp, path)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dest", default="training/dataset/real/librispeech")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.dest, exist_ok=True)
    ok = True

    for name, info in ARCHIVES.items():
        target = os.path.join(args.dest, "LibriSpeech", info["split"])
        if os.path.isdir(target) and not args.force:
            print(f"already extracted: {target}")
            continue

        archive = os.path.join(args.dest, name)
        if not os.path.exists(archive) or md5sum(archive) != info["md5"]:
            if os.path.exists(archive):
                print(f"checksum mismatch, downloading again: {name}")
            try:
                download(info["url"], archive)
            except Exception as exc:
                print(f"mirror failed ({exc}), trying fallback", flush=True)
                download(info["fallback"], archive)
            got = md5sum(archive)
            if got != info["md5"]:
                raise SystemExit(f"MD5 mismatch for {name}: {got} != {info['md5']}")
        print(f"checksum ok: {name}")
        with tarfile.open(archive, "r:gz") as tar:
            tar.extractall(args.dest, filter="data")
        if not os.path.isdir(target):
            ok = False
            print(f"warning: expected {target} after extraction")

    if ok:
        print(f"LibriSpeech Mini ready under {os.path.join(args.dest, 'LibriSpeech')}")
        print("License: CC BY 4.0, LibriSpeech (c) 2014 Vassil Panayotov, OpenSLR SLR31.")


if __name__ == "__main__":
    main()
