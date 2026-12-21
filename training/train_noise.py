"""Train NoiseNet-S v2, the compact causal noise-suppression presence model.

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

What changed in v2 (compared with the first 104,609-parameter NoiseNet-S):
  * training data mixes real speech (LibriSpeech Mini, CC BY 4.0, speaker
    disjoint train/val/test) with synthetic speech, singing, music and noise,
  * four input features: level, 8-frame change, 32-frame change and local
    spectral contrast,
  * CNN with a dilated depthwise convolution (wider frequency context), a
    squeeze-and-excitation channel gate and a local per-band skip head next to
    the causal temporal GRU,
  * temperature scaling of both heads on the validation split, so presence
    values are calibrated probabilities instead of only a ranking score.

Usage:
    .venv/bin/python training/prepare_speech.py
    .venv/bin/python training/train_noise.py \
        --train 3000 --val 400 --test 400 --epochs 36
    .venv/bin/python training/train_noise.py --resume
"""

from __future__ import annotations

import argparse
import copy
import json
import math
import os
import sys
import time

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
from scipy.optimize import minimize_scalar

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import noise_data as nd
import simulator as sim
import synthesize as syn

FRAME_STRIDE = 4
MODEL_FRAMES = syn.FRAMES // FRAME_STRIDE  # 64
BANDS = syn.BANDS
SEED = 20261300
LEGACY_CHECKPOINT = "training/checkpoints/noise_net_s_v1_legacy.pt"


# ---------------------------------------------------------------------------
# Models
# ---------------------------------------------------------------------------
class NoiseNetSmall(nn.Module):
    """First shipped NoiseNet-S (kept for baseline comparisons / ablation)."""

    def __init__(self, bands=64, frames=64, channels=16, hidden=32):
        super().__init__()
        self.bands, self.frames = bands, frames
        self.conv1 = nn.Conv1d(2, channels, 3, padding=1)
        self.conv2 = nn.Conv1d(channels, channels, 3, padding=1)
        self.gru = nn.GRU(channels * bands, hidden, batch_first=True)
        self.presence_head = nn.Linear(hidden, bands)
        self.clip_head = nn.Linear(hidden, 1)

    def forward_logits(self, x):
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
        return self.presence_head(last), self.clip_head(last)

    def forward(self, x):
        lp, lc = self.forward_logits(x)
        return torch.sigmoid(lp), torch.sigmoid(lc)


class NoiseNetV2(nn.Module):
    """NoiseNet-S v2 (shipped): 4-feature CNN + SE + per-band skip + causal GRU.

    Same GRU budget as the first NoiseNet-S (input 1024, hidden 32), so the
    C++ inference stays inside the 10 ms budget. The extra capacity is spent on
    better input features, a per-frame channel gate and a local per-band exit.
    """

    def __init__(self, bands=64, frames=64, channels=16, hidden=32, se_hidden=8):
        super().__init__()
        self.bands, self.frames = bands, frames
        self.channels, self.hidden, self.se_hidden = channels, hidden, se_hidden
        self.input_channels = 4

        self.conv1 = nn.Conv1d(self.input_channels, channels, 3, padding=1)
        self.conv2 = nn.Conv1d(channels, channels, 3, padding=1)
        self.se1 = nn.Linear(channels, se_hidden)
        self.se2 = nn.Linear(se_hidden, channels)
        # local skip: one logit per band from that band's feature vector
        self.skip = nn.Conv1d(channels, 1, 1)
        self.gru = nn.GRU(channels * bands, hidden, batch_first=True)
        self.presence_head = nn.Linear(hidden, bands)
        self.clip_head = nn.Linear(hidden, 1)

    def encode(self, x):
        """x: [B, bands, frames] -> per-frame features and local skip logits."""
        level = x.transpose(1, 2)  # [B, T, bands]
        b, t, bands = level.shape

        d8 = torch.zeros_like(level)
        d8[:, 8:] = level[:, 8:] - level[:, :-8]
        d32 = torch.zeros_like(level)
        d32[:, 32:] = level[:, 32:] - level[:, :-32]

        # Mean over b-4..b+4 with zero padding, divisor fixed at 9 (matches C++).
        loc = F.avg_pool1d(level.reshape(b * t, 1, bands), kernel_size=9,
                           stride=1, padding=4).reshape(b, t, bands)
        contrast = level - loc

        inp = torch.stack((level, d8, d32, contrast), dim=2).reshape(b * t, 4, bands)
        h = F.relu(self.conv1(inp))
        h = F.relu(self.conv2(h))

        # Squeeze-and-excitation over frequency: one gate per channel and frame.
        gate = torch.sigmoid(self.se2(F.relu(self.se1(h.mean(dim=2)))))
        h = h * gate.unsqueeze(2)

        skip = self.skip(h).squeeze(1)  # [B*T, bands]
        return h, skip, b, t

    def forward_logits(self, x):
        h, skip, b, t = self.encode(x)
        feat = h.reshape(b, t, self.channels * self.bands)
        out, _ = self.gru(feat)
        last = out[:, -1]
        local = skip.reshape(b, t, self.bands)[:, -1, :]
        pres_logits = self.presence_head(last) + local
        clip_logits = self.clip_head(last)
        return pres_logits, clip_logits

    def forward(self, x):
        lp, lc = self.forward_logits(x)
        return torch.sigmoid(lp), torch.sigmoid(lc)


class NoiseNetV2Heavy(NoiseNetV2):
    """Ablation variant with an extra dilated depthwise convolution."""

    def __init__(self, bands=64, frames=64, channels=16, hidden=32, se_hidden=8):
        super().__init__(bands, frames, channels, hidden, se_hidden)
        self.dw = nn.Conv1d(channels, channels, 5, padding=8, dilation=4, groups=channels)
        self.pw = nn.Conv1d(channels, channels, 1)

    def encode(self, x):
        level = x.transpose(1, 2)
        b, t, bands = level.shape
        d8 = torch.zeros_like(level)
        d8[:, 8:] = level[:, 8:] - level[:, :-8]
        d32 = torch.zeros_like(level)
        d32[:, 32:] = level[:, 32:] - level[:, :-32]
        loc = F.avg_pool1d(level.reshape(b * t, 1, bands), kernel_size=9,
                           stride=1, padding=4).reshape(b, t, bands)
        inp = torch.stack((level, d8, d32, level - loc), dim=2).reshape(b * t, 4, bands)
        h = F.relu(self.conv1(inp))
        h = F.relu(self.conv2(h))
        h = F.relu(self.pw(self.dw(h)))
        gate = torch.sigmoid(self.se2(F.relu(self.se1(h.mean(dim=2)))))
        h = h * gate.unsqueeze(2)
        skip = self.skip(h).squeeze(1)
        return h, skip, b, t


def make_model(arch: str, channels: int = 16, hidden: int = 32):
    if arch == "small":
        return NoiseNetSmall(channels=channels, hidden=hidden)
    if arch == "v2":
        return NoiseNetV2(channels=channels, hidden=hidden)
    if arch == "v2heavy":
        return NoiseNetV2Heavy(channels=channels, hidden=hidden)
    raise ValueError(f"unknown arch {arch}")


def param_count(model: nn.Module) -> int:
    return sum(p.numel() for p in model.parameters())


# ---------------------------------------------------------------------------
# Metrics
# ---------------------------------------------------------------------------
def classical_presence(x):
    """x: [N batches][bands][frames] normalised dB -> presence [N, bands]."""
    level = x.astype(np.float32) * 100.0 - 100.0
    floor = np.percentile(level[:, :, -96:], 15, axis=2)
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
    brier = float(np.mean((presence - target) ** 2))
    return dict(precision=precision, recall=recall, f1=f1,
                noise_recall=noise_recall, noise_false_speech=false_speech,
                brier=brier)


def calibration_error(presence, target, bins=10):
    edges = np.linspace(0.0, 1.0, bins + 1)
    ece = 0.0
    for i in range(bins):
        lo, hi = edges[i], edges[i + 1]
        sel = (presence >= lo) & (presence < hi if i + 1 < bins else presence <= hi)
        if sel.any():
            ece += sel.mean() * abs(float(presence[sel].mean() - target[sel].mean()))
    return float(ece)


def evaluate(model, data, classical_also=True):
    x = torch.from_numpy(data["x"].astype(np.float32))
    y = data["y"].astype(np.float32)
    c = data["c"].astype(np.float32)
    a = data["active"].astype(np.float32)
    source = data["source"].astype(np.int32) if "source" in data.files else np.full(len(y), -1)

    model.eval()
    with torch.no_grad():
        p, cl = model(x)
    p = p.numpy()
    cl = cl[:, 0].numpy()

    out = dict(
        all=scores(p, y, cl, a),
        at_0_7=scores(p, y, cl, a, threshold=0.7),
        ece=calibration_error(p, y),
        mean_presence_pos=float(p[y > 0.5].mean()) if (y > 0.5).any() else 0.0,
        mean_presence_neg=float(p[y < 0.5].mean()) if (y < 0.5).any() else 0.0,
        slices={},
    )
    out["all"]["ece"] = out["ece"]
    slices = {
        "real_speech": source == nd.SRC_REAL_SPEECH,
        "synth_wanted": np.isin(source, [nd.SRC_SYNTH_SPEECH, nd.SRC_VOCAL, nd.SRC_MUSIC, nd.SRC_SINE]),
        "noise_only": source == nd.SRC_NOISE_ONLY,
    }
    for name, sel in slices.items():
        if sel.any():
            out["slices"][name] = dict(
                count=int(sel.sum()),
                **scores(p[sel], y[sel], cl[sel], a[sel]),
            )

    if classical_also:
        cp = classical_presence(data["x"].astype(np.float32))
        ccl = (cp.max(axis=1) < 0.25).astype(np.float32)
        out["classical"] = scores(cp, y, ccl, a)
    return out


# ---------------------------------------------------------------------------
# Calibration
# ---------------------------------------------------------------------------
def fit_temperature(logits, target):
    logits = logits.astype(np.float32)
    target = target.astype(np.float32)

    def nll(log_t):
        t = float(np.exp(log_t))
        z = logits / t
        # numerically stable BCE with logits
        return float(np.mean(np.maximum(z, 0) - z * target + np.log1p(np.exp(-np.abs(z)))))

    res = minimize_scalar(nll, bounds=(math.log(0.25), math.log(4.0)), method="bounded")
    return float(np.exp(res.x))


def calibrate_model(model, xv, yv, cv):
    raw = copy.deepcopy(model)
    raw.eval()
    with torch.no_grad():
        lp, lc = raw.forward_logits(xv)
    tp = fit_temperature(lp.numpy(), yv.numpy())
    tc = fit_temperature(lc.numpy(), cv.numpy().reshape(-1, 1))
    cal = copy.deepcopy(raw)

    def scale(module, t):
        with torch.no_grad():
            module.weight.div_(t)
            if module.bias is not None:
                module.bias.div_(t)

    scale(cal.presence_head, tp)
    scale(cal.clip_head, tc)
    if hasattr(cal, "skip"):  # v2 adds a local per-band logit to the head
        scale(cal.skip, tp)
    cal.eval()
    return cal, tp, tc


# ---------------------------------------------------------------------------
# Export
# ---------------------------------------------------------------------------
def cpp_float(value, digits=9):
    """Format a float as a valid C++ literal (0f is not valid; use 0.0f)."""
    s = f"{float(value):.{digits}g}"
    if not any(ch in s for ch in ".eE"):
        s += ".0"
    return s + "f"


def emit_floats(values, per_line=8):
    vals = np.asarray(values, dtype=np.float32).reshape(-1)
    lines = []
    for i in range(0, len(vals), per_line):
        chunk = ", ".join(cpp_float(v, 9) for v in vals[i:i + per_line])
        lines.append("    " + chunk + ",")
    return "\n".join(lines)


def export_weights(model, path, arch):
    sd = {k: v.detach().cpu().numpy() for k, v in model.state_dict().items()}

    if arch.startswith("v2"):
        arrays = {
            "kConv1W": sd["conv1.weight"].reshape(-1), "kConv1B": sd["conv1.bias"],
            "kConv2W": sd["conv2.weight"].reshape(-1), "kConv2B": sd["conv2.bias"],
            "kSe1W": sd["se1.weight"].reshape(-1), "kSe1B": sd["se1.bias"],
            "kSe2W": sd["se2.weight"].reshape(-1), "kSe2B": sd["se2.bias"],
            "kSkipW": sd["skip.weight"].reshape(-1), "kSkipB": sd["skip.bias"],
            "kGruWih": sd["gru.weight_ih_l0"].reshape(-1), "kGruBih": sd["gru.bias_ih_l0"],
            "kGruWhh": sd["gru.weight_hh_l0"].reshape(-1), "kGruBhh": sd["gru.bias_hh_l0"],
            "kPresenceW": sd["presence_head.weight"].reshape(-1), "kPresenceB": sd["presence_head.bias"],
            "kClipW": sd["clip_head.weight"].reshape(-1), "kClipB": sd["clip_head.bias"],
        }
        header = dict(version=2, channels=model.channels, hidden=model.hidden,
                      se_hidden=model.se_hidden, input_channels=4)
    else:
        arrays = {
            "kConv1W": sd["conv1.weight"].reshape(-1), "kConv1B": sd["conv1.bias"],
            "kConv2W": sd["conv2.weight"].reshape(-1), "kConv2B": sd["conv2.bias"],
            "kGruWih": sd["gru.weight_ih_l0"].reshape(-1), "kGruBih": sd["gru.bias_ih_l0"],
            "kGruWhh": sd["gru.weight_hh_l0"].reshape(-1), "kGruBhh": sd["gru.bias_hh_l0"],
            "kPresenceW": sd["presence_head.weight"].reshape(-1), "kPresenceB": sd["presence_head.bias"],
            "kClipW": sd["clip_head.weight"].reshape(-1), "kClipB": sd["clip_head.bias"],
        }
        header = dict(version=1, channels=model.channels, hidden=model.hidden,
                      se_hidden=0, input_channels=2)
    total = sum(len(v) for v in arrays.values())

    with open(path, "w") as f:
        f.write("// Generated by training/train_noise.py - do not edit by hand.\n")
        f.write("// NoiseNet-S weights (float32), trained on real speech + synthetic data.\n")
        f.write("#pragma once\n\nnamespace defb::ai::noise\n{\n")
        f.write(f"inline constexpr int kWeightsVersion = {header['version']};\n")
        f.write(f"inline constexpr int kParamCount = {total};\n")
        f.write("inline constexpr int kBands = 64;\n")
        f.write("inline constexpr int kFrames = 64;\n")
        f.write("inline constexpr int kFrameStride = 4;\n")
        f.write(f"inline constexpr int kInputChannels = {header['input_channels']};\n")
        f.write(f"inline constexpr int kChannels = {header['channels']};\n")
        if header["version"] == 2:
            f.write(f"inline constexpr int kSeHidden = {header['se_hidden']};\n")
        f.write(f"inline constexpr int kHidden = {header['hidden']};\n\n")
        for name, values in arrays.items():
            f.write(f"inline constexpr float {name}[{len(values)}] = {{\n")
            f.write(emit_floats(values))
            f.write("\n};\n\n")
        f.write("} // namespace defb::ai::noise\n")
    return total


def export_reference(model, data, path):
    x = data["x"]
    y = data["y"]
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
                row = ", ".join(cpp_float(v, 7) for v in x[picks[p]][:, t])
                f.write("    { " + row + " },\n")
            f.write("  },\n")
        f.write("};\n\n")
        f.write("inline constexpr float kPresence[kCount][kBands] = {\n")
        for p in range(len(picks)):
            f.write("  { " + ", ".join(cpp_float(v, 7) for v in presence[p]) + " },\n")
        f.write("};\n\n")
        f.write("inline constexpr float kNoiseClip[kCount] = { "
                + ", ".join(cpp_float(v, 7) for v in clip) + " };\n")
        f.write("} // namespace defb::tests::noiseref\n")
    return picks


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--train", type=int, default=3000)
    ap.add_argument("--train-seeds", default="",
                    help="comma-separated data seeds; cache uses seed+1 per entry")
    ap.add_argument("--val", type=int, default=400)
    ap.add_argument("--test", type=int, default=400)
    ap.add_argument("--seconds", type=float, default=4.0)
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--batch", type=int, default=32)
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--seed", type=int, default=SEED)
    ap.add_argument("--patience", type=int, default=8)
    ap.add_argument("--arch", choices=["v2", "v2heavy", "small"], default="v2")
    ap.add_argument("--channels", type=int, default=16)
    ap.add_argument("--hidden", type=int, default=32)
    ap.add_argument("--data", choices=["mixed", "synthetic"], default="mixed")
    ap.add_argument("--real-root", default="training/dataset/real/librispeech")
    ap.add_argument("--resume", action="store_true")
    ap.add_argument("--export-only", action="store_true",
                    help="skip training; export the calibrated checkpoint to C++ headers")
    ap.add_argument("--out", default="training/checkpoints/noise_net_s.pt")
    ap.add_argument("--metrics", default="training/checkpoints/noise_metrics.json")
    ap.add_argument("--no-export", action="store_true")
    ap.add_argument("--no-calibration", action="store_true")
    args = ap.parse_args()

    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    torch.set_num_threads(max(1, min(2, os.cpu_count() or 1)))
    os.makedirs(os.path.dirname(args.out), exist_ok=True)

    real_root = args.real_root
    synthetic_only = args.data == "synthetic"
    if not synthetic_only and not os.path.isdir(real_root):
        print(f"real-speech root {real_root} missing; run training/prepare_speech.py "
              "or pass --data synthetic. Falling back to synthetic only.", flush=True)
        synthetic_only = True

    if args.export_only:
        ckpt = torch.load(args.out, map_location="cpu", weights_only=False)
        arch = ckpt.get("arch", "v2")
        contract = ckpt.get("contract", {})
        cal_model = make_model(arch, channels=contract.get("channels", 16),
                               hidden=contract.get("hidden", 32))
        cal_model.load_state_dict(ckpt.get("calibrated_model", ckpt["model"]))
        cal_model.eval()
        test = nd.build_split(args.test, args.seed + 3, "test", real_root,
                              synthetic_only=synthetic_only, seconds=args.seconds)
        total = export_weights(cal_model, "Source/ai/NoiseWeights.h", arch)
        picks = export_reference(cal_model, test, "tests/NoiseReference.h")
        print(f"exported {total:,} weights to Source/ai/NoiseWeights.h")
        print(f"exported reference patches {picks} to tests/NoiseReference.h")
        return

    started = time.time()
    print(f"preparing data: arch={args.arch} data={'synthetic' if synthetic_only else 'mixed'} "
          f"train={args.train} val={args.val} test={args.test}", flush=True)
    train_seeds = ([int(s) for s in args.train_seeds.split(",") if s.strip()]
                   if args.train_seeds else [args.seed + 1])
    train_parts = [nd.build_split(args.train, s, "train", real_root,
                                  synthetic_only=synthetic_only, seconds=args.seconds)
                   for s in train_seeds]
    val = nd.build_split(args.val, args.seed + 2, "val", real_root,
                         synthetic_only=synthetic_only, seconds=args.seconds)
    test = nd.build_split(args.test, args.seed + 3, "test", real_root,
                          synthetic_only=synthetic_only, seconds=args.seconds)
    synth_test = None
    if not synthetic_only:
        synth_test = nd.build_split(args.test, args.seed + 3, "test", None,
                                    synthetic_only=True, seconds=args.seconds)
    legacy_test_path = os.path.join(
        "training/dataset/cache", "noise_split_20261223_200_400.npz")
    gen_seconds = round(time.time() - started, 1)
    print(f"  data ready in {gen_seconds}s", flush=True)

    def tensors(split):
        return (torch.from_numpy(split["x"].astype(np.float32)),
                torch.from_numpy(split["y"].astype(np.float32)),
                torch.from_numpy(split["c"].astype(np.float32)))

    train_x = np.concatenate([p["x"] for p in train_parts])
    train_y = np.concatenate([p["y"] for p in train_parts])
    train_c = np.concatenate([p["c"] for p in train_parts])
    train_active = np.concatenate([p["active"] for p in train_parts])
    train_source = np.concatenate([p["source"] for p in train_parts])
    xt, yt, ct = tensors({"x": train_x, "y": train_y, "c": train_c})
    xv, yv, cv = tensors(val)

    model = make_model(args.arch, channels=args.channels, hidden=args.hidden)
    params = param_count(model)
    print(f"NoiseNet-S ({args.arch}): {params:,} parameters", flush=True)
    if args.arch == "small":
        assert 90_000 < params < 130_000, "model budget drifted from ~105 k"
    elif args.arch == "v2heavy":
        assert 95_000 < params < 140_000, "model budget drifted from ~105 k"
    else:
        assert 95_000 < params < 130_000, "model budget drifted from ~105 k"

    opt = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=args.epochs)

    best = math.inf
    patience = 0
    history = []
    start_epoch = 1
    if args.resume and os.path.exists(args.out):
        ckpt = torch.load(args.out, map_location="cpu", weights_only=False)
        if ckpt.get("params") == params and ckpt.get("arch", "small") == args.arch:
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
        else:
            print("checkpoint contract/architecture differs; starting fresh", flush=True)

    def presence_loss(logits, y):
        bce = F.binary_cross_entropy_with_logits(
            logits, y, weight=1.0 + 2.0 * y, reduction="none").mean(dim=1)
        prob = torch.sigmoid(logits)
        dice = 1.0 - (2.0 * (prob * y).sum(dim=1) + 1.0) / (prob.sum(dim=1) + y.sum(dim=1) + 1.0)
        return (bce + 0.5 * dice).mean()

    def total_loss(lp, lc, y, c):
        lc_loss = F.binary_cross_entropy_with_logits(
            lc, c.unsqueeze(1), weight=1.0 + 3.0 * c.unsqueeze(1), reduction="mean")
        return presence_loss(lp, y) + lc_loss

    for epoch in range(start_epoch, args.epochs + 1):
        model.train()
        perm = torch.randperm(len(xt))
        train_loss = 0.0
        t0 = time.time()

        for i in range(0, len(xt), args.batch):
            idx = perm[i:i + args.batch]
            x, y, c = xt[idx], yt[idx], ct[idx]
            # augmentation: small random level shift and feature jitter
            shift = (torch.rand(len(x), 1, 1) - 0.5) * 0.05
            x_aug = torch.clamp(x + shift + 0.003 * torch.randn_like(x), 0.0, 1.0)
            opt.zero_grad(set_to_none=True)
            lp, lc = model.forward_logits(x_aug)
            loss = total_loss(lp, lc, y, c)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            opt.step()
            train_loss += float(loss.detach()) * len(idx)

        sched.step()
        model.eval()
        with torch.no_grad():
            lpv, lcv = model.forward_logits(xv)
            val_loss = float(total_loss(lpv, lcv, yv, cv))
            pv = torch.sigmoid(lpv).numpy()
        sc = scores(pv, yv.numpy(), torch.sigmoid(lcv)[:, 0].numpy(),
                    val["active"].astype(np.float32))
        entry = dict(epoch=epoch, train_loss=train_loss / len(xt), val_loss=val_loss,
                     val_f1=sc["f1"], val_precision=sc["precision"], val_recall=sc["recall"],
                     seconds=round(time.time() - t0, 1))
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
                        "params": params, "arch": args.arch,
                        "contract": {"bands": 64, "frames": 64, "stride": 4,
                                     "channels": args.channels, "hidden": args.hidden,
                                     "arch": args.arch}},
                       args.out)
        else:
            patience += 1
            if patience >= args.patience:
                print("early stop", flush=True)
                break

    ckpt = torch.load(args.out, map_location="cpu", weights_only=False)
    model.load_state_dict(ckpt["model"])
    model.eval()

    # Temperature calibration on the validation split (never on test).
    if args.no_calibration:
        cal_model, tp, tc = copy.deepcopy(model), 1.0, 1.0
    else:
        cal_model, tp, tc = calibrate_model(model, xv, yv, cv)
    print(f"temperature scaling: presence T={tp:.3f}, clip T={tc:.3f}", flush=True)

    results = {
        "test_mixed": test,
        "test_synthetic": synth_test,
    }
    legacy_test = None
    if os.path.exists(legacy_test_path):
        legacy_test = np.load(legacy_test_path)
        results["test_legacy_synthetic"] = legacy_test

    metrics_models = {}
    for key, split in results.items():
        if split is None:
            continue
        raw = evaluate(model, split)
        cal = evaluate(cal_model, split)
        metrics_models[key] = {"raw": raw, "calibrated": cal, "patches": int(len(split["x"]))}
        ca = cal["all"]
        print(f"\n{key} ({len(split['x'])} patches):")
        print(f"  calibrated : P={ca['precision']:.3f} R={ca['recall']:.3f} F1={ca['f1']:.3f} "
              f"Brier={ca['brier']:.3f} ECE={cal['ece']:.3f} "
              f"noiseRecall={ca['noise_recall']:.3f} falseSpeech={ca['noise_false_speech']:.3f}")
        ra = raw["all"]
        print(f"  uncalibrated: P={ra['precision']:.3f} R={ra['recall']:.3f} F1={ra['f1']:.3f} "
              f"Brier={ra['brier']:.3f}")
        print(f"  classical  : P={cal['classical']['precision']:.3f} R={cal['classical']['recall']:.3f} "
              f"F1={cal['classical']['f1']:.3f}")
        for sname, sval in cal["slices"].items():
            print(f"    {sname:12s} n={sval['count']:3d} P={sval['precision']:.3f} "
                  f"R={sval['recall']:.3f} F1={sval['f1']:.3f} Brier={sval['brier']:.3f}")

    # Legacy v1 checkpoint on the same new test sets (honest baseline).
    legacy = {}
    if os.path.exists(LEGACY_CHECKPOINT):
        old = NoiseNetSmall()
        old_ckpt = torch.load(LEGACY_CHECKPOINT, map_location="cpu", weights_only=False)
        old.load_state_dict(old_ckpt["model"])
        old.eval()
        for key in ("test_mixed", "test_synthetic"):
            if key in metrics_models:
                legacy[key] = evaluate(old, results[key])
        print("\nlegacy NoiseNet-S v1 (old data only):")
        for key, val in legacy.items():
            a = val["all"]
            print(f"  {key}: P={a['precision']:.3f} R={a['recall']:.3f} F1={a['f1']:.3f} "
                  f"Brier={a['brier']:.3f}")

    stats = {
        "model": f"NoiseNet-S v2 ({args.arch}, causal CNN+SE+GRU local skip)" if args.arch == "v2"
                 else f"NoiseNet-S small ({args.arch})",
        "arch": args.arch,
        "parameters": params,
        "seed": args.seed,
        "data": "LibriSpeech Mini real speech (CC BY 4.0) + synthetic speech/vocal/music/noise"
                if not synthetic_only else "synthetic only",
        "data_mode": "synthetic" if synthetic_only else "mixed",
        "train_patches": int(len(xt)), "train_seeds": train_seeds,
        "val_patches": args.val, "test_patches": args.test,
        "epochs_run": len(history),
        "best_val_loss": best,
        "generation_seconds": gen_seconds,
        "train_seconds": round(time.time() - started - gen_seconds, 1),
        "temperature_presence": tp, "temperature_clip": tc,
        "history": history,
        "evaluation": metrics_models,
        "legacy_v1_on_new_tests": legacy,
        "checkpoint": args.out,
    }
    with open(args.metrics, "w") as f:
        json.dump(stats, f, indent=2)

    if not args.resume:
        ckpt["temperature_presence"] = tp
        ckpt["temperature_clip"] = tc
        ckpt["calibrated_model"] = cal_model.state_dict()
        torch.save(ckpt, args.out)

    if not args.no_export:
        total = export_weights(cal_model, "Source/ai/NoiseWeights.h", args.arch)
        picks = export_reference(cal_model, test, "tests/NoiseReference.h")
        print(f"\nexported {total:,} weights to Source/ai/NoiseWeights.h")
        print(f"exported reference patches {picks} to tests/NoiseReference.h")


if __name__ == "__main__":
    main()
