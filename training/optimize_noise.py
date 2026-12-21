"""Size / compute optimisation study for NoiseNet-S v2.

Loads the trained checkpoint, evaluates on the held-out real-speech mixed split
and the legacy synthetic split, and reports what magnitude pruning and dynamic
INT8 quantisation cost in quality:

  * baseline float32 model (calibrated weights)
  * unstructured global pruning at 20 % and 40 % (masked weights, not exported)
  * dynamic INT8 quantisation (Linear + GRU) - size on disk and F1

The shipped model stays float32 (embedded in Source/ai/NoiseWeights.h); this
script produces the measurements that decide whether a compressed model is
worth a contract change. Results go to training/checkpoints/noise_optimization.json.

Usage:
    .venv/bin/python training/optimize_noise.py
"""

from __future__ import annotations

import argparse
import copy
import json
import os
import sys
import tempfile

import numpy as np
import torch
import torch.nn.utils.prune as prune

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import train_noise as tn

SEED = tn.SEED


def f1_of(model, datasets):
    model.eval()
    out = {}
    for name, data in datasets.items():
        with torch.no_grad():
            x = torch.from_numpy(data["x"].astype(np.float32))
            p, cp = model(x)
        out[name] = tn.scores(
            p.numpy(), data["y"].astype(np.float32), cp[:, 0].numpy(),
            data["active"].astype(np.float32))
    return out


def size_mb(model):
    with tempfile.NamedTemporaryFile(suffix=".pt", delete=False) as f:
        path = f.name
    try:
        torch.save(model.state_dict(), path)
        return os.path.getsize(path) / 1e6
    finally:
        os.remove(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--checkpoint", default="training/checkpoints/noise_net_s.pt")
    ap.add_argument("--out", default="training/checkpoints/noise_optimization.json")
    args = ap.parse_args()

    ckpt = torch.load(args.checkpoint, map_location="cpu", weights_only=False)
    arch = ckpt.get("arch", "small")
    contract = ckpt.get("contract", {})
    base = tn.make_model(arch, channels=contract.get("channels", 16),
                         hidden=contract.get("hidden", 32))
    state = ckpt.get("calibrated_model", ckpt["model"])
    base.load_state_dict(state)
    base.eval()

    datasets = {}
    mixed = "training/dataset/cache/noise_v2_mixed_test_400_20261303_400.npz"
    legacy = "training/dataset/cache/noise_split_20261223_200_400.npz"
    synth = "training/dataset/cache/noise_v2_synth_test_400_20261303_400.npz"
    if os.path.exists(mixed):
        datasets["mixed_test"] = np.load(mixed)
    if os.path.exists(synth):
        datasets["synthetic_test"] = np.load(synth)
    if os.path.exists(legacy):
        datasets["legacy_synthetic_test"] = np.load(legacy)
    if not datasets:
        raise SystemExit("no cached test split found; run training/train_noise.py first")

    result = {
        "checkpoint": args.checkpoint,
        "arch": arch,
        "parameters": sum(p.numel() for p in base.parameters()),
        "baseline": f1_of(base, datasets),
        "size_mb_fp32_state_dict": round(size_mb(base), 3),
        "pruning": [],
        "quantization": {},
    }

    for amount in (0.2, 0.4):
        pruned = copy.deepcopy(base)
        params = [(m, "weight") for m in pruned.modules()
                  if isinstance(m, (torch.nn.Conv1d, torch.nn.Linear))]
        prune.global_unstructured(params, pruning_method=prune.L1Unstructured, amount=amount)
        for m, name in params:
            prune.remove(m, name)
        sc = f1_of(pruned, datasets)
        zeros = sum(int((m.weight == 0).sum()) for m, _ in params)
        total = sum(m.weight.numel() for m, _ in params)
        result["pruning"].append({
            "amount": amount,
            "actual_zero_fraction": round(zeros / total, 3),
            "scores": sc,
        })
        m = sc.get("mixed_test", next(iter(sc.values())))
        print(f"prune {amount:.0%}: zeros={zeros / total:.1%} mixed F1={m['f1']:.3f} "
              f"P={m['precision']:.3f} R={m['recall']:.3f}", flush=True)

    # Dynamic INT8 quantisation (qint8 weights, float activations).
    try:
        q = torch.ao.quantization.quantize_dynamic(base, {torch.nn.Linear, torch.nn.GRU},
                                                   dtype=torch.qint8)
        sc = f1_of(q, datasets)
        result["quantization"] = {"type": "dynamic int8 (Linear+GRU)",
                                  "size_mb": round(size_mb(q), 3), "scores": sc}
        m = sc.get("mixed_test", next(iter(sc.values())))
        print(f"dynamic int8: size={result['quantization']['size_mb']:.3f} MB "
              f"mixed F1={m['f1']:.3f} P={m['precision']:.3f} R={m['recall']:.3f}", flush=True)
    except Exception as exc:  # quantisation backend can be unavailable on some builds
        result["quantization"] = {"error": str(exc)}
        print("dynamic int8 unavailable:", exc, flush=True)

    base_scores = result["baseline"]
    key = "mixed_test" if "mixed_test" in base_scores else next(iter(base_scores))
    result["decision"] = {
        "ship_float32": True,
        "reason": ("The float32 model is ~0.42 MB and fits the inference budget; "
                   "pruning/quantisation are only worth a contract change if F1 loss "
                   "is below 0.02 and the C++ runtime gets meaningfully faster."),
        "baseline_f1": base_scores[key]["f1"],
    }

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(result, f, indent=2)
    print(f"baseline: F1={base_scores[key]['f1']:.3f} "
          f"P={base_scores[key]['precision']:.3f} R={base_scores[key]['recall']:.3f} "
          f"size={result['size_mb_fp32_state_dict']:.3f} MB")
    print("wrote", args.out)


if __name__ == "__main__":
    main()
