"""Dataset builder for NoiseNet (Network B): real speech + synthetic scenes.

Every patch is 4 s at 48 kHz and follows the plugin contract exactly
(training/synthesize.py): 64 mel bands, normalised dB 0..1, newest frame last.
The model input is the newest 64 frames sampled every 4 frames (64 x 64).

Wanted material:
  * real speech: LibriSpeech Mini (CC BY 4.0, speaker-disjoint splits),
    optionally with a short synthetic room and added high-frequency speech air
    so 48 kHz speech is not learned as band-limited to 8 kHz,
  * synthetic speech, singing, music and sine from training/simulator.py.

Noise: white, pink, brown, hum, fan, air conditioning, wind, clicks. All noise
is generated here or by simulator.py; no third-party noise recordings are used.

Labels per band: clean level > noise level + 1 dB in the last ~0.5 s, and the
clean level is above the audible gate. Clip label: no wanted signal louder
than 25 % of the noise in the last second (same definition as the first
NoiseNet version).

Usage (one split per call, cache is reused):
    python training/noise_data.py --split train --count 3000 --seed 20261301
    python training/noise_data.py --split val   --count 400  --seed 20261302
    python training/noise_data.py --split test  --count 400  --seed 20261303
    python training/noise_data.py --split test  --count 400  --seed 20261303 --synthetic-only
"""

from __future__ import annotations

import argparse
import os
import sys
import time

import numpy as np
import soundfile as sf
from scipy.signal import fftconvolve, resample_poly

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import simulator as sim
import synthesize as syn

SR = 48000
FRAME_STRIDE = 4
MODEL_FRAMES = syn.FRAMES // FRAME_STRIDE  # 64
BANDS = syn.BANDS
DB_FLOOR = -100.0

NOISE_KINDS = ["white", "pink", "brown", "hum", "fan", "aircon", "wind", "clicks"]
NOISE_PROBS = [0.13, 0.20, 0.10, 0.10, 0.13, 0.13, 0.11, 0.10]

# source ids stored with each patch for slice metrics
SRC_NOISE_ONLY = 0
SRC_REAL_SPEECH = 1
SRC_SYNTH_SPEECH = 2
SRC_VOCAL = 3
SRC_MUSIC = 4
SRC_SINE = 5

SOURCE_NAMES = {
    SRC_NOISE_ONLY: "noise_only",
    SRC_REAL_SPEECH: "real_speech",
    SRC_SYNTH_SPEECH: "synth_speech",
    SRC_VOCAL: "vocal",
    SRC_MUSIC: "music",
    SRC_SINE: "sine",
}


# ---------------------------------------------------------------------------
# Fast noise generation (FFT shaped; same classes as simulator.make_noise)
# ---------------------------------------------------------------------------
def make_noise_fast(kind: str, n: int, rng: np.random.Generator) -> np.ndarray:
    kind = kind.lower()
    if kind in ("white", "pink", "brown", "fan", "aircon", "wind"):
        # All shaped noises are generated in one FFT step instead of Python loops.
        white = rng.standard_normal(n)
        if kind == "white":
            return white / (np.std(white) + 1e-12)
        spec = np.fft.rfft(white)
        f = np.fft.rfftfreq(n, 1.0 / SR)
        f = np.maximum(f, 20.0)
        if kind == "pink":
            shape = 1.0 / np.sqrt(f)
        elif kind == "brown":
            shape = 1.0 / f
        elif kind == "fan":
            shape = 1.0 / (1.0 + (f / 1800.0) ** 2) + 0.08 * np.exp(-((f - 2600.0) / 900.0) ** 2)
        elif kind == "aircon":
            shape = 1.0 / (1.0 + (f / 420.0) ** 2) ** 1.5 + 0.4 / (1.0 + (f / 1800.0) ** 2)
        else:  # wind
            shape = 1.0 / (1.0 + (f / 260.0) ** 2) ** 2 + 0.15 / (1.0 + (f / 1400.0) ** 2)
        out = np.fft.irfft(spec * shape, n)
        out /= (np.std(out) + 1e-12)
        t = np.arange(n, dtype=np.float64) / SR
        if kind == "fan":
            blade = float(rng.uniform(180.0, 700.0))
            out += 0.12 * np.sin(2.0 * np.pi * blade * t + 0.3 * np.sin(2.0 * np.pi * 11.0 * t))
            out /= (np.std(out) + 1e-12)
        elif kind == "aircon":
            out *= 1.0 + 0.15 * np.sin(2.0 * np.pi * 0.23 * t + rng.uniform(0, 2 * np.pi))
            out /= (np.std(out) + 1e-12)
        elif kind == "wind":
            gust = 0.35 + 0.65 * (0.5 + 0.5 * np.sin(
                2.0 * np.pi * float(rng.uniform(0.08, 0.35)) * t + rng.uniform(0, 2 * np.pi))) ** 2
            out = out * gust
            out /= (np.std(out) + 1e-12)
        return out

    if kind == "hum":
        t = np.arange(n, dtype=np.float64) / SR
        base = float(rng.choice([50.0, 60.0]))
        out = np.zeros(n)
        for h, g in ((1, 1.0), (2, 0.5), (3, 0.35), (4, 0.15), (5, 0.1), (7, 0.05)):
            out += g * np.sin(2.0 * np.pi * base * h * t + rng.uniform(0, 2 * np.pi))
        out += 0.05 * rng.standard_normal(n)
        return out / (np.std(out) + 1e-12)

    if kind == "clicks":
        out = 0.02 * rng.standard_normal(n)
        clicks = max(1, int(rng.integers(1, max(2, int(n / SR * 4)))))
        for _ in range(clicks):
            pos = int(rng.integers(0, max(1, n - 400)))
            length = int(rng.integers(30, 220))
            env = np.exp(-np.arange(length) / (length * 0.25))
            out[pos:pos + length] += rng.uniform(0.4, 1.4) * env * rng.standard_normal(length)
        return out / (np.std(out) + 1e-12)

    # Unknown kind: fall back to the simulator implementation.
    return sim.make_noise(kind, n, rng)


# ---------------------------------------------------------------------------
# Real speech bank
# ---------------------------------------------------------------------------
def _find_split_dir(root: str, split: str) -> str:
    candidates = [os.path.join(root, "LibriSpeech", split), os.path.join(root, split), root]
    for path in candidates:
        if os.path.isdir(path):
            speakers = [d for d in os.listdir(path)
                        if os.path.isdir(os.path.join(path, d)) and d.split("-")[0].isdigit()]
            if speakers:
                return path
    raise FileNotFoundError(f"LibriSpeech split {split} not found under {root}; "
                            "run training/prepare_speech.py first")


class SpeechBank:
    """Speaker-disjoint real speech at 16 kHz, resampled per 4 s segment."""

    def __init__(self, root: str, split: str, fold: str = "all"):
        self.root = root
        base = _find_split_dir(root, split)
        speakers = sorted(d for d in os.listdir(base)
                          if os.path.isdir(os.path.join(base, d)) and d.split("-")[0].isdigit())
        if split == "dev-clean-2" and fold in ("even", "odd"):
            speakers = speakers[::2] if fold == "even" else speakers[1::2]
        self.speakers = speakers
        self.names = []
        self.data = []
        gap = np.zeros(int(0.25 * 16000), dtype=np.int16)
        for spk in speakers:
            parts = []
            for dirpath, _, files in sorted(os.walk(os.path.join(base, spk))):
                for name in sorted(files):
                    if not name.endswith(".flac"):
                        continue
                    audio, sr = sf.read(os.path.join(dirpath, name), dtype="int16")
                    if sr != 16000:
                        raise ValueError(f"unexpected sample rate {sr} in {name}")
                    if audio.ndim > 1:
                        audio = audio[:, 0]
                    parts.append(audio)
                    parts.append(gap)
            if parts:
                self.names.append(spk)
                self.data.append(np.concatenate(parts))
        if not self.data:
            raise RuntimeError(f"no speech found for split {split} fold {fold}")

    def segment(self, rng: np.random.Generator, seconds: float) -> np.ndarray:
        """One random segment, 48 kHz float64, with utterance-internal gaps only."""
        idx = int(rng.integers(0, len(self.data)))
        need16 = int(seconds * 16000)
        audio = self.data[idx]
        if len(audio) <= need16:
            reps = int(np.ceil(need16 / max(1, len(audio))))
            audio = np.tile(audio, reps)
        start = int(rng.integers(0, len(audio) - need16))
        x16 = audio[start:start + need16].astype(np.float64) / 32768.0
        x48 = resample_poly(x16, 3, 1)
        return x48[: int(seconds * SR)]


def add_room_and_air(clean: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    """Short synthetic room and high-frequency speech air for real speech."""
    n = len(clean)
    clean = clean.copy()
    clean /= (np.sqrt(np.mean(clean ** 2)) + 1e-12)

    if rng.random() < 0.28:
        rir = sim.make_room_impulse(
            rng, sr=SR,
            rt60=float(rng.uniform(0.12, 0.50)),
            distance_ms=float(rng.uniform(5.0, 30.0)),
            brightness=float(rng.uniform(0.3, 0.8)),
            mic_color=float(rng.uniform(0.7, 1.3)),
            speaker_color=float(rng.uniform(0.7, 1.3)),
        )
        rir = rir / (np.sqrt(np.sum(rir ** 2)) + 1e-12)
        wet = fftconvolve(clean, rir, mode="full")[:n]
        mix_dry = float(rng.uniform(0.55, 0.85))
        clean = mix_dry * clean + (1.0 - mix_dry) * wet
        clean /= (np.sqrt(np.mean(clean ** 2)) + 1e-12)

    if rng.random() < 0.65:
        # LibriSpeech is 16 kHz; real 48 kHz speech has sibilance and air above
        # 8 kHz. Add speech-envelope-locked band noise so the model learns that
        # high-band energy during speech is wanted, not noise.
        env = np.abs(clean)
        win = max(1, int(0.020 * SR))
        env = np.convolve(env, np.ones(win) / win, mode="same")
        env /= (np.mean(env) + 1e-12)
        white = rng.standard_normal(n)
        spec = np.fft.rfft(white)
        f = np.fft.rfftfreq(n, 1.0 / SR)
        shape = np.exp(-((np.log2(np.maximum(f, 1.0) / 7500.0)) / 0.55) ** 2)
        shape[f < 3500.0] = 0.0
        air = np.fft.irfft(spec * shape, n)
        air /= (np.std(air) + 1e-12)
        level = float(rng.uniform(0.025, 0.075))
        out = clean + level * air * env
        clean = out / (np.sqrt(np.mean(out ** 2)) + 1e-12)

    return clean


# ---------------------------------------------------------------------------
# One training patch
# ---------------------------------------------------------------------------
def _pick_source(rng: np.random.Generator, bank: SpeechBank | None, test_like: bool):
    kinds = [SRC_NOISE_ONLY, SRC_REAL_SPEECH, SRC_SYNTH_SPEECH, SRC_VOCAL, SRC_MUSIC, SRC_SINE]
    if bank is None:
        probs = [0.15, 0.00, 0.30, 0.22, 0.23, 0.10]
    elif test_like:
        probs = [0.14, 0.64, 0.09, 0.05, 0.05, 0.03]
    else:
        probs = [0.14, 0.56, 0.12, 0.07, 0.08, 0.03]
    return int(rng.choice(kinds, p=np.array(probs) / sum(probs)))


def make_patch(rng: np.random.Generator, bank: SpeechBank | None, seconds: float = 4.0,
               test_like: bool = False):
    n = int(round(seconds * SR))

    source = _pick_source(rng, bank, test_like)
    pure_noise = source == SRC_NOISE_ONLY

    clean = np.zeros(n, dtype=np.float64)
    if source == SRC_REAL_SPEECH and bank is not None:
        clean = add_room_and_air(bank.segment(rng, seconds), rng)
    elif source == SRC_SYNTH_SPEECH:
        kind = str(rng.choice(["speech_male", "speech_female"]))
        clean = sim.make_program(kind, n, rng) * float(rng.uniform(0.5, 1.4))
    elif source == SRC_VOCAL:
        clean = sim.make_program("vocal", n, rng) * float(rng.uniform(0.5, 1.4))
    elif source == SRC_MUSIC:
        clean = sim.make_program("music", n, rng) * float(rng.uniform(0.5, 1.4))
    elif source == SRC_SINE:
        clean = sim.make_program("sine", n, rng) * float(rng.uniform(0.5, 1.4))

    noise_kind = str(rng.choice(NOISE_KINDS, p=np.array(NOISE_PROBS) / sum(NOISE_PROBS)))
    noise = make_noise_fast(noise_kind, n, rng)

    clean_rms = float(np.sqrt(np.mean(clean ** 2)) + 1e-12)
    noise_rms = float(np.sqrt(np.mean(noise ** 2)) + 1e-12)

    if pure_noise or source == SRC_NOISE_ONLY:
        clean[:] = 0.0
        source = SRC_NOISE_ONLY
        noise_gain = float(rng.uniform(0.005, 0.18))
        noise = noise * (noise_gain / noise_rms)
        snr_db = -40.0
    else:
        # Broad SNR range, including very clean and difficult mixtures.
        if rng.random() < 0.12:
            snr_db = float(rng.uniform(28.0, 42.0))
        else:
            snr_db = float(rng.uniform(-8.0, 28.0))
        target_noise = clean_rms / (10.0 ** (snr_db / 20.0))
        noise = noise * (target_noise / noise_rms)

    mix = clean + noise
    mix_gain = float(rng.uniform(0.35, 1.0)) / max(1e-9, float(np.max(np.abs(mix))) * 1.15)
    mix *= mix_gain
    clean_label = clean * mix_gain
    noise_label = noise * mix_gain

    mix_patch = syn.log_band_spectrogram(mix)
    window = mix_patch[-syn.FRAMES:]
    sampled = window[syn.FRAMES - MODEL_FRAMES * FRAME_STRIDE::FRAME_STRIDE][-MODEL_FRAMES:]
    x = sampled.T.astype(np.float32)  # [bands, frames]

    clean_band = syn.log_band_spectrogram(clean_label)[-syn.FRAMES:][-96:] * 100.0 - 100.0
    noise_band = syn.log_band_spectrogram(noise_label)[-syn.FRAMES:][-96:] * 100.0 - 100.0
    clean_level = 10.0 * np.log10(np.mean(10.0 ** (clean_band / 10.0), axis=0) + 1e-12)
    noise_level = 10.0 * np.log10(np.mean(10.0 ** (noise_band / 10.0), axis=0) + 1e-12)

    presence = ((clean_level > noise_level + 1.0) & (clean_level > -85.0)).astype(np.float32)

    tail_clean = float(np.sqrt(np.mean(clean[-SR:] ** 2)))
    tail_noise = float(np.sqrt(np.mean(noise[-SR:] ** 2)) + 1e-12)
    wanted_active = 1.0 if (source != SRC_NOISE_ONLY and tail_clean > 0.25 * tail_noise) else 0.0
    noise_clip = np.float32(1.0 - wanted_active)

    return x, presence, noise_clip, wanted_active, np.int8(source), np.float32(snr_db)


def build_split(count: int, seed: int, split: str, real_root: str | None,
                synthetic_only: bool = False, seconds: float = 4.0,
                cache_dir: str = "training/dataset/cache", progress: bool = True):
    os.makedirs(cache_dir, exist_ok=True)
    tag = "synth" if (synthetic_only or real_root is None) else "mixed"
    cache = os.path.join(cache_dir, f"noise_v2_{tag}_{split}_{count}_{seed}_{int(seconds * 100)}.npz")
    if os.path.exists(cache):
        data = np.load(cache)
        if progress:
            print(f"  cache {cache}", flush=True)
        return data

    bank = None
    if tag == "mixed":
        if split == "train":
            bank = SpeechBank(real_root, "train-clean-5")
        elif split in ("val", "test", "real_test"):
            fold = "odd" if split in ("test", "real_test") else "even"
            bank = SpeechBank(real_root, "dev-clean-2", fold=fold)
        else:
            raise ValueError(f"unknown split {split}")

    rng = np.random.default_rng(seed)
    xs, ys, cs, acts, srcs, snrs = [], [], [], [], [], []
    t0 = time.time()
    for i in range(count):
        x, y, c, a, src, snr = make_patch(rng, bank, seconds=seconds, test_like=split != "train")
        xs.append(x.astype(np.float16))
        ys.append(y.astype(np.float16))
        cs.append(c)
        acts.append(a)
        srcs.append(src)
        snrs.append(snr)
        if progress and (i + 1) % 200 == 0:
            print(f"  {split} {i + 1}/{count}  {time.time() - t0:.0f}s", flush=True)

    np.savez_compressed(
        cache,
        x=np.stack(xs), y=np.stack(ys), c=np.array(cs, dtype=np.float16),
        active=np.array(acts, dtype=np.float32), source=np.array(srcs, dtype=np.int8),
        snr=np.array(snrs, dtype=np.float32),
        meta=np.array([tag, split, str(count), str(seed)], dtype="<U32"),
    )
    if progress:
        y_all = np.stack(ys)
        print(f"  wrote {cache}: pos_rate={float(y_all.mean()):.3f} "
              f"noise_only={float((np.array(acts) < 0.5).mean()):.3f} "
              f"time={time.time() - t0:.0f}s", flush=True)
    return np.load(cache)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--split", choices=["train", "val", "test", "real_test"], default="train")
    ap.add_argument("--count", type=int, default=400)
    ap.add_argument("--seed", type=int, default=20261301)
    ap.add_argument("--seconds", type=float, default=4.0)
    ap.add_argument("--real-root", default="training/dataset/real/librispeech")
    ap.add_argument("--synthetic-only", action="store_true")
    ap.add_argument("--cache-dir", default="training/dataset/cache")
    args = ap.parse_args()

    real_root = None if args.synthetic_only else args.real_root
    if real_root is not None and not os.path.isdir(real_root):
        print(f"real-speech root {real_root} missing; run training/prepare_speech.py")
        raise SystemExit(2)
    build_split(args.count, args.seed, args.split, real_root,
                synthetic_only=args.synthetic_only, seconds=args.seconds,
                cache_dir=args.cache_dir)


if __name__ == "__main__":
    main()
