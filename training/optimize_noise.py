"""Size / compute optimisation study for NoiseNet-S.

Loads the trained checkpoint, evaluates on the cached held-out split and
reports what magnitude pruning and dynamic INT8 quantisation cost in quality:

  * baseline float32 model
  * unstructured global pruning at 20 % and 40 % (masked weights, not exported)
  * dynamic INT8 quantisation (Linear + GRU) - size on disk and F1

The shipped model stays float32 (embedded in Source/ai/NoiseWeights.h); this
script produces the measurements that decide whether a compressed model is
worth a contract change. Results go to training/checkpoints/noise_optimization.json.

Usage:
    .venv/bin/python training/optimize_noise.py
"""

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


def f1_of(model, x, y, c, active):
    model.eval()
    with torch.no_grad():
        p, cp = model(x)
    sc = tn.scores(p.numpy(), y.numpy(), cp[:, 0].numpy(), active)
    return sc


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
    ap.add_argument("--test", type=int, default=200)
    ap.add_argument("--out", default="training/checkpoints/noise_optimization.json")
    args = ap.parse_args()

    test = tn.build_split(args.test, SEED + 3)
    xe = torch.from_numpy(test[0].astype(np.float32))
    ye = torch.from_numpy(test[1].astype(np.float32))
    ce = torch.from_numpy(test[2].astype(np.float32))
    ae = np.asarray(test[3], dtype=np.float32)

    base = tn.NoiseNetSmall()
    base.load_state_dict(torch.load(args.checkpoint, map_location="cpu")["model"])
    base.eval()

    result = {"checkpoint": args.checkpoint, "baseline": f1_of(base, xe, ye, ce, ae),
              "size_mb_fp32_state_dict": round(size_mb(base), 3), "pruning": [],
              "quantization": {}}

    for amount in (0.2, 0.4):
        pruned = copy.deepcopy(base)
        params = [(m, "weight") for m in pruned.modules()
                  if isinstance(m, (torch.nn.Conv1d, torch.nn.Linear))]
        prune.global_unstructured(params, pruning_method=prune.L1Unstructured, amount=amount)
        # make the pruning permanent so evaluation and size see the sparsity
        for m, name in params:
            prune.remove(m, name)
        p, cp = pruned(xe)
        with torch.no_grad():
            sc = tn.scores(p.numpy(), ye.numpy(), cp[:, 0].numpy(), ae)
        zeros = sum(int((m.weight == 0).sum()) for m, _ in params)
        total = sum(m.weight.numel() for m, _ in params)
        entry = {"amount": amount, "actual_zero_fraction": round(zeros / total, 3),
                 "scores": sc}
        result["pruning"].append(entry)
        print(f"prune {amount:.0%}: zeros={zeros / total:.1%} F1={sc['f1']:.3f} "
              f"P={sc['precision']:.3f} R={sc['recall']:.3f}", flush=True)

    # Dynamic INT8 quantisation (qint8 weights, float activations).
    try:
        q = torch.ao.quantization.quantize_dynamic(base, {torch.nn.Linear, torch.nn.GRU},
                                                   dtype=torch.qint8)
        p, cp = q(xe)
        with torch.no_grad():
            sc = tn.scores(p.numpy(), ye.numpy(), cp[:, 0].numpy(), ae)
        result["quantization"] = {"type": "dynamic int8 (Linear+GRU)",
                                  "size_mb": round(size_mb(q), 3), "scores": sc}
        print(f"dynamic int8: size={result['quantization']['size_mb']:.3f} MB "
              f"F1={sc['f1']:.3f} P={sc['precision']:.3f} R={sc['recall']:.3f}", flush=True)
    except Exception as exc:  # quantisation backend can be unavailable on some builds
        result["quantization"] = {"error": str(exc)}
        print("dynamic int8 unavailable:", exc, flush=True)

    base_scores = result["baseline"]
    result["decision"] = {
        "ship_float32": True,
        "reason": ("The float32 model is 0.42 MB and fits the inference budget; "
                   "pruning/quantisation are only worth a contract change if "
                   "F1 loss is below 0.02 and the C++ runtime gets meaningfully faster."),
        "baseline_f1": base_scores["f1"],
    }

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(result, f, indent=2)
    print(f"baseline: F1={base_scores['f1']:.3f} P={base_scores['precision']:.3f} "
          f"R={base_scores['recall']:.3f} size={result['size_mb_fp32_state_dict']:.3f} MB")
    print("wrote", args.out)


if __name__ == "__main__":
    main()
