"""Train NoiseNet-S, the compact causal noise-suppression presence model.

Network B of the De-Feedback engine. It does not reconstruct audio. It reads the
same 64-band x 64-frame spectrogram patch as ResonanceNet-S (newest frame last,
normalised dB) and predicts, per band, whether a wanted source (speech, singing
or music) is present in that band at the end of the patch. The C++ DSP stage
(Source/dsp/NoiseSuppressor.cpp) turns that presence into smooth band gains and
does the actual attenuation, so the network only decides *where* to attenuate.

Contract (must match Source/ai/NoiseMaskModel.cpp):
    input   patch  float32 [64 bands][256 frames], newest frame last
    output  presence float32 [64]  wanted-source probability per band
    output  noiseClip float32       probability that the patch is noise only

Training data is fully synthetic (training/simulator.py): formant speech,
singing and music chords mixed with white/pink/brown noise, mains hum, fan,
air conditioning, wind and clicks at SNRs -5..25 dB. No third-party audio is
used; see DATASET_LICENSES.md.

Usage:
    .venv/bin/python training/train_noise.py --train 600 --val 120 --test 200 --epochs 24
    .venv/bin/python training/train_noise.py --resume   # continue latest checkpoint
"""

import argparse
import json
import math
import os
import sys
import time

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import simulator as sim
import synthesize as syn

FRAME_STRIDE = 4
MODEL_FRAMES = syn.FRAMES // FRAME_STRIDE  # 64
BANDS = syn.BANDS
SEED = 20261220

WANTED_KINDS = ["speech_male", "speech_female", "vocal", "music", "sine", "silence"]
NOISE_KINDS = sim.NOISE_KINDS


# ---------------------------------------------------------------------------
# Synthetic mixtures
# ---------------------------------------------------------------------------
def make_patch(rng, seconds=4.0):
    n = int(seconds * sim.SR)

    wanted_kind = str(rng.choice(WANTED_KINDS,
                                 p=[0.20, 0.20, 0.20, 0.24, 0.06, 0.10]))
    noise_kind = str(rng.choice(NOISE_KINDS))

    if wanted_kind == "silence":
        clean = np.zeros(n)
    else:
        clean = sim.make_program(wanted_kind, n, rng)
        clean *= float(rng.uniform(0.5, 1.4))

    noise = sim.make_noise(noise_kind, n, rng)

    clean_rms = float(np.sqrt(np.mean(clean ** 2)) + 1e-12)
    noise_rms = float(np.sqrt(np.mean(noise ** 2)) + 1e-12)

    if rng.random() < 0.10:
        # pure noise patch
        snr_db = -40.0
    else:
        snr_db = float(rng.uniform(-5.0, 25.0))

    # scale noise to the chosen SNR (relative to the clean RMS)
    if wanted_kind == "silence":
        noise_gain = float(rng.uniform(0.005, 0.15))
        noise = noise * (noise_gain / noise_rms)
    else:
        target_noise = clean_rms / (10.0 ** (snr_db / 20.0))
        noise = noise * (target_noise / noise_rms)

    mix = clean + noise
    mix_gain = float(rng.uniform(0.4, 1.0)) / max(1e-9, float(np.max(np.abs(mix))) * 1.15)
    mix *= mix_gain
    clean_label = clean * mix_gain
    noise_label = noise * mix_gain

    mix_patch = syn.log_band_spectrogram(mix)         # [frames, bands] 0..1
    window = mix_patch[-syn.FRAMES:]
    sampled = window[syn.FRAMES - MODEL_FRAMES * FRAME_STRIDE::FRAME_STRIDE][-MODEL_FRAMES:]
    x = sampled.T.astype(np.float32)                  # [bands, frames]

    # Labels from the clean and noise band levels in the newest part of the
    # window (last ~0.55 s). A band is "wanted present" when the wanted source
    # is louder than the noise there.
    fin = syn.FRAMES
    clean_band = syn.log_band_spectrogram(clean_label)[-fin:][-96:] * 100.0 - 100.0
    noise_band = syn.log_band_spectrogram(noise_label)[-fin:][-96:] * 100.0 - 100.0
    clean_level = 10.0 * np.log10(np.mean(10.0 ** (clean_band / 10.0), axis=0) + 1e-12)
    noise_level = 10.0 * np.log10(np.mean(10.0 ** (noise_band / 10.0), axis=0) + 1e-12)

    presence = (clean_level > noise_level + 1.0).astype(np.float32)

    # "noise only" clip label: no wanted signal present in the last second
    tail_clean = float(np.sqrt(np.mean(clean[-sim.SR:] ** 2)))
    tail_noise = float(np.sqrt(np.mean(noise[-sim.SR:] ** 2)) + 1e-12)
    wanted_active = 1.0 if (wanted_kind != "silence" and tail_clean > 0.25 * tail_noise) else 0.0
    noise_clip = np.float32(1.0 - wanted_active)

    return x, presence, noise_clip, wanted_active


def build_split(count, seed, cache_dir="training/dataset/cache", seconds=4.0):
    os.makedirs(cache_dir, exist_ok=True)
    cache = os.path.join(cache_dir, f"noise_split_{seed}_{count}_{int(seconds * 100)}.npz")
    if os.path.exists(cache):
        data = np.load(cache)
        print(f"  cache {cache}", flush=True)
        return data["x"], data["y"], data["c"], data["active"]

    rng = np.random.default_rng(seed)
    xs, ys, cs, acts = [], [], [], []
    for _ in range(count):
        x, y, c, a = make_patch(rng, seconds)
        xs.append(x.astype(np.float16))
        ys.append(y.astype(np.float16))
        cs.append(c)
        acts.append(a)
    data = (np.stack(xs), np.stack(ys), np.stack(cs), np.array(acts, dtype=np.float32))
    np.savez_compressed(cache, x=data[0], y=data[1], c=data[2], active=data[3])
    return data


# ---------------------------------------------------------------------------
# Model (same compact family as ResonanceNet-S, independent weights)
# ---------------------------------------------------------------------------
class NoiseNetSmall(nn.Module):
    def __init__(self, bands=64, frames=64, channels=16, hidden=32):
        super().__init__()
        self.bands, self.frames = bands, frames
        self.conv1 = nn.Conv1d(2, channels, 3, padding=1)
        self.conv2 = nn.Conv1d(channels, channels, 3, padding=1)
        self.gru = nn.GRU(channels * bands, hidden, batch_first=True)
        self.presence_head = nn.Linear(hidden, bands)
        self.clip_head = nn.Linear(hidden, 1)

    def forward(self, x):
        x = x.transpose(1, 2)
        b, t, _ = x.shape
        delta = torch.zeros_like(x)
        delta[:, 32:] = x[:, 32:] - x[:, :-32]
        h = torch.stack((x, delta), dim=2).reshape(b * t, 2, self.bands)
        h = F.relu(self.conv1(h))
        h = F.relu(self.conv2(h))
        h = h.reshape(b, t, -1)
        h, _ = self.gru(h)
        last = h[:, -1]
        return torch.sigmoid(self.presence_head(last)), torch.sigmoid(self.clip_head(last))


# ---------------------------------------------------------------------------
# Classical baseline: band level versus minimum-statistics noise floor
# ---------------------------------------------------------------------------
def classical_presence(x):
    """x: [N batches][bands][frames] normalised dB -> presence [N, bands]."""
    level = x.astype(np.float32) * 100.0 - 100.0          # [N, bands, frames]
    floor = np.percentile(level[:, :, -96:], 15, axis=2)  # [N, bands]
    recent = np.mean(level[:, :, -8:], axis=2)
    return np.clip((recent - floor - 6.0) / 12.0, 0.0, 1.0)


def scores(presence, target, clip, active, threshold=0.5):
    act = presence >= threshold
    pos = target >= 0.5
    tp = int((act & pos).sum())
    fp = int((act & ~pos).sum())
    fn = int((~act & pos).sum())
    precision = tp / max(1, tp + fp)
    recall = tp / max(1, tp + fn)
    f1 = 2 * precision * recall / max(1e-9, precision + recall)
    predicted_noise_only = clip >= 0.5
    truth_noise_only = active < 0.5
    noise_recall = float(((predicted_noise_only & truth_noise_only).sum())
                         / max(1, int(truth_noise_only.sum())))
    false_speech = float(((~predicted_noise_only) & truth_noise_only).sum()
                         / max(1, int(truth_noise_only.sum())))
    return dict(precision=precision, recall=recall, f1=f1,
                noise_recall=noise_recall, noise_false_speech=false_speech)


# ---------------------------------------------------------------------------
# Export
# ---------------------------------------------------------------------------
def emit_floats(values, per_line=8):
    vals = np.asarray(values, dtype=np.float32).reshape(-1)
    lines = []
    for i in range(0, len(vals), per_line):
        chunk = ", ".join(f"{float(v):.9g}f" for v in vals[i:i + per_line])
        lines.append("    " + chunk + ",")
    return "\n".join(lines)


def export_weights(model, path):
    sd = {k: v.detach().cpu().numpy() for k, v in model.state_dict().items()}
    arrays = {
        "kConv1W": sd["conv1.weight"].reshape(-1), "kConv1B": sd["conv1.bias"],
        "kConv2W": sd["conv2.weight"].reshape(-1), "kConv2B": sd["conv2.bias"],
        "kGruWih": sd["gru.weight_ih_l0"].reshape(-1), "kGruBih": sd["gru.bias_ih_l0"],
        "kGruWhh": sd["gru.weight_hh_l0"].reshape(-1), "kGruBhh": sd["gru.bias_hh_l0"],
        "kPresenceW": sd["presence_head.weight"].reshape(-1), "kPresenceB": sd["presence_head.bias"],
        "kClipW": sd["clip_head.weight"].reshape(-1), "kClipB": sd["clip_head.bias"],
    }
    total = sum(len(v) for v in arrays.values())
    with open(path, "w") as f:
        f.write("// Generated by training/train_noise.py - do not edit by hand.\n")
        f.write("// NoiseNet-S weights (float32), trained on synthetic noise/programme data.\n")
        f.write("#pragma once\n\nnamespace defb::ai::noise\n{\n")
        f.write("inline constexpr int kWeightsVersion = 1;\n")
        f.write(f"inline constexpr int kParamCount = {total};\n")
        f.write("inline constexpr int kBands = 64;\n")
        f.write("inline constexpr int kFrames = 64;\n")
        f.write("inline constexpr int kFrameStride = 4;\n")
        f.write("inline constexpr int kChannels = 16;\n")
        f.write("inline constexpr int kHidden = 32;\n\n")
        for name, values in arrays.items():
            f.write(f"inline constexpr float {name}[{len(values)}] = {{\n")
            f.write(emit_floats(values))
            f.write("\n};\n\n")
        f.write("} // namespace defb::ai::noise\n")
    return total


def export_reference(model, data, path):
    x, y, c, active = data
    # one clearly wanted, one mixed / ambiguous, one noise-only patch
    picks = [int(np.argmax(y.sum(axis=1))), int(np.argsort(y.sum(axis=1))[len(y) // 2]),
             int(np.argmin(y.sum(axis=1)))]
    tensor = torch.from_numpy(x[picks].astype(np.float32))
    with torch.no_grad():
        presence, clip = model(tensor)

    with open(path, "w") as f:
        f.write("// Generated by training/train_noise.py - do not edit by hand.\n")
        f.write("// PyTorch reference outputs for Source/ai/NoiseMaskModel.cpp.\n")
        f.write("#pragma once\n\nnamespace defb::tests::noiseref\n{\n")
        f.write(f"inline constexpr int kCount = {len(picks)};\n")
        f.write("inline constexpr int kBands = 64;\n")
        f.write("inline constexpr int kFrames = 64;\n")
        f.write("inline constexpr int kStride = 4;\n\n")
        f.write("// sampled frames only: kInput[patch][frame][band]\n")
        f.write("inline constexpr float kInput[kCount][kFrames][kBands] = {\n")
        for p in range(len(picks)):
            f.write("  {\n")
            for t in range(MODEL_FRAMES):
                row = ", ".join(f"{float(v):.7g}f" for v in x[picks[p]][:, t])
                f.write("    { " + row + " },\n")
            f.write("  },\n")
        f.write("};\n\n")
        f.write("inline constexpr float kPresence[kCount][kBands] = {\n")
        for p in range(len(picks)):
            f.write("  { " + ", ".join(f"{float(v):.7g}f" for v in presence[p]) + " },\n")
        f.write("};\n\n")
        f.write("inline constexpr float kNoiseClip[kCount] = { "
                + ", ".join(f"{float(v):.7g}f" for v in clip) + " };\n")
        f.write("} // namespace defb::tests::noiseref\n")
    return picks


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--train", type=int, default=600)
    ap.add_argument("--val", type=int, default=120)
    ap.add_argument("--test", type=int, default=200)
    ap.add_argument("--seconds", type=float, default=4.0)
    ap.add_argument("--epochs", type=int, default=24)
    ap.add_argument("--batch", type=int, default=32)
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--seed", type=int, default=SEED)
    ap.add_argument("--patience", type=int, default=6)
    ap.add_argument("--resume", action="store_true")
    ap.add_argument("--out", default="training/checkpoints/noise_net_s.pt")
    ap.add_argument("--metrics", default="training/checkpoints/noise_metrics.json")
    ap.add_argument("--no-export", action="store_true")
    args = ap.parse_args()

    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    torch.set_num_threads(max(1, os.cpu_count() or 1))
    os.makedirs(os.path.dirname(args.out), exist_ok=True)

    started = time.time()
    print(f"generating data: train={args.train} val={args.val} test={args.test}", flush=True)
    train = build_split(args.train, args.seed + 1, seconds=args.seconds)
    val = build_split(args.val, args.seed + 2, seconds=args.seconds)
    test = build_split(args.test, args.seed + 3, seconds=args.seconds)
    gen_seconds = round(time.time() - started, 1)
    print(f"  done in {gen_seconds}s", flush=True)

    def tensors(split):
        return (torch.from_numpy(split[0].astype(np.float32)),
                torch.from_numpy(split[1].astype(np.float32)),
                torch.from_numpy(split[2].astype(np.float32)),
                np.asarray(split[3], dtype=np.float32))

    xt, yt, ct, _ = tensors(train)
    xv, yv, cv, av = tensors(val)
    xe, ye, ce, ae = tensors(test)

    model = NoiseNetSmall()
    params = sum(p.numel() for p in model.parameters())
    print(f"NoiseNet-S: {params:,} parameters", flush=True)
    assert 90_000 < params < 130_000, "model budget drifted from ~105 k"

    opt = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=args.epochs)

    best = math.inf
    patience = 0
    history = []
    start_epoch = 1

    if args.resume and os.path.exists(args.out):
        ckpt = torch.load(args.out, map_location="cpu")
        model.load_state_dict(ckpt["model"])
        if "optimizer" in ckpt:
            opt.load_state_dict(ckpt["optimizer"])
        if "scheduler" in ckpt:
            sched.load_state_dict(ckpt["scheduler"])
        best = ckpt.get("best_val_loss", math.inf)
        patience = ckpt.get("patience", 0)
        history = ckpt.get("history", [])
        start_epoch = ckpt.get("epoch", 0) + 1
        print(f"resumed from {args.out} at epoch {start_epoch} (best={best:.4f})", flush=True)

    for epoch in range(start_epoch, args.epochs + 1):
        model.train()
        perm = torch.randperm(len(xt))
        train_loss = 0.0
        t0 = time.time()

        for i in range(0, len(xt), args.batch):
            idx = perm[i:i + args.batch]
            x, y, c = xt[idx], yt[idx], ct[idx]
            opt.zero_grad(set_to_none=True)
            presence, clip = model(x)
            # wanted bands are rare: weight them up; keep recall high so the
            # suppressor never eats speech or a held note
            loss = F.binary_cross_entropy(presence, y, weight=1.0 + 3.0 * y)
            loss = loss + 2.0 * F.binary_cross_entropy(clip, c.unsqueeze(1),
                                                       weight=1.0 + 4.0 * c.unsqueeze(1))
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            opt.step()
            train_loss += float(loss.detach()) * len(idx)

        sched.step()
        model.eval()
        with torch.no_grad():
            pv, cvp = model(xv)
            val_loss = (F.binary_cross_entropy(pv, yv, weight=1.0 + 3.0 * yv)
                        + 2.0 * F.binary_cross_entropy(cvp, cv.unsqueeze(1),
                                                       weight=1.0 + 4.0 * cv.unsqueeze(1))).item()
        sc = scores(pv.numpy(), yv.numpy(), cvp[:, 0].numpy(), av)

        entry = dict(epoch=epoch, train_loss=train_loss / len(xt), val_loss=val_loss,
                     val_f1=sc["f1"], seconds=round(time.time() - t0, 1))
        history.append(entry)
        print(f"epoch {epoch:02d}  train={entry['train_loss']:.4f}  val={val_loss:.4f}  "
              f"F1={sc['f1']:.3f}  P={sc['precision']:.3f}  R={sc['recall']:.3f}  "
              f"{entry['seconds']}s", flush=True)

        if val_loss < best - 1e-5:
            best = val_loss
            patience = 0
            torch.save({"model": model.state_dict(), "optimizer": opt.state_dict(),
                        "scheduler": sched.state_dict(), "epoch": epoch,
                        "best_val_loss": best, "patience": patience, "history": history,
                        "params": params,
                        "contract": {"bands": 64, "frames": 64, "stride": 4}},
                       args.out)
        else:
            patience += 1
            if patience >= args.patience:
                print("early stop", flush=True)
                break

    ckpt = torch.load(args.out, map_location="cpu")
    model.load_state_dict(ckpt["model"])
    model.eval()

    with torch.no_grad():
        me, ce_pred = model(xe)
    neural = scores(me.numpy(), ye.numpy(), ce_pred[:, 0].numpy(), ae)
    baseline = scores(classical_presence(xe.numpy()), ye.numpy(),
                      (classical_presence(xe.numpy()).max(axis=1) < 0.25).astype(np.float32), ae)

    stats = {
        "model": "NoiseNet-S (causal CNN 64->16 channels + GRU 32, presence head)",
        "parameters": params,
        "seed": args.seed,
        "train_patches": args.train, "val_patches": args.val, "test_patches": args.test,
        "generation_seconds": gen_seconds,
        "train_seconds": round(time.time() - started - gen_seconds, 1),
        "epochs_run": len(history),
        "best_val_loss": best,
        "test": neural,
        "classical_baseline_test": baseline,
        "history": history,
        "data": "synthetic speech/singing/music + white/pink/brown/hum/fan/aircon/wind/clicks",
    }
    print(f"\nheld-out test ({len(xe)} patches, seed {args.seed + 3}):")
    print(f"  neural   : P={neural['precision']:.3f} R={neural['recall']:.3f} F1={neural['f1']:.3f} "
          f"noiseRecall={neural['noise_recall']:.3f}")
    print(f"  classical: P={baseline['precision']:.3f} R={baseline['recall']:.3f} F1={baseline['f1']:.3f} "
          f"noiseRecall={baseline['noise_recall']:.3f}")

    with open(args.metrics, "w") as f:
        json.dump(stats, f, indent=2)

    if not args.no_export:
        total = export_weights(model, "Source/ai/NoiseWeights.h")
        picks = export_reference(model, test, "tests/NoiseReference.h")
        print(f"exported {total:,} weights to Source/ai/NoiseWeights.h")
        print(f"exported reference patches {picks} to tests/NoiseReference.h")


if __name__ == "__main__":
    main()
