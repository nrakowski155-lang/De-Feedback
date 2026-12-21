"""End-to-end quality check of NoiseNet-S v2 + NoiseSuppressor on real speech.

Builds a small held-out set of real LibriSpeech utterances (test speakers only,
never used in training), mixes them with synthetic noise, runs the exact C++
Engine path through training/noise_e2e_harness.cpp, and reports SI-SDR and STOI
before and after processing for the three noise modes.

Metrics:
  * SI-SDR (scale-invariant signal-to-distortion ratio, dB; higher is better)
  * STOI  (short-time objective intelligibility, 0..1; higher is better)
Only standard, openly licensed metrics are used (STOI implementation: pystoi,
MIT). The test set is small and the noise is synthetic; see LIVE_TEST_PLAN.md.

Usage:
    .venv/bin/python training/eval_noise_e2e.py --clips 5 --reduction 12
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time

import numpy as np
from scipy.signal import resample_poly
from pystoi import stoi

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import noise_data as nd
from simulator import SR

LATENCY = 2047


def si_sdr(est: np.ndarray, ref: np.ndarray) -> float:
    ref = ref.astype(np.float64)
    est = est.astype(np.float64)
    n = min(len(ref), len(est))
    ref, est = ref[:n], est[:n]
    alpha = float(np.dot(est, ref) / (np.dot(ref, ref) + 1e-12))
    target = alpha * ref
    noise = est - target
    return float(10.0 * np.log10((np.dot(target, target) + 1e-12) /
                                 (np.dot(noise, noise) + 1e-12)))


def stoi16(est: np.ndarray, ref: np.ndarray) -> float:
    ref16 = resample_poly(ref.astype(np.float64), 1, 3)
    est16 = resample_poly(est.astype(np.float64), 1, 3)
    n = min(len(ref16), len(est16))
    score = stoi(ref16[:n], est16[:n], 16000, extended=False)
    return float(score)


def run_harness(binary: str, mix: np.ndarray, reduction: float, mode: int):
    with tempfile.TemporaryDirectory() as td:
        fin = os.path.join(td, "in.f32")
        fout = os.path.join(td, "out.f32")
        mix.astype("<f4").tofile(fin)
        proc = subprocess.run([binary, fin, fout, str(reduction), str(mode)],
                              capture_output=True, text=True, check=True)
        out = np.fromfile(fout, dtype="<f4").astype(np.float64)
    return out, proc.stdout.strip()


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="/tmp/defb_noise_e2e")
    ap.add_argument("--clips", type=int, default=5)
    ap.add_argument("--seconds", type=float, default=6.5)
    ap.add_argument("--reduction", type=float, default=12.0)
    ap.add_argument("--snr", type=float, default=8.0)
    ap.add_argument("--real-root", default="training/dataset/real/librispeech")
    ap.add_argument("--skip", type=float, default=2.0,
                    help="seconds skipped at the start (AI patch warm-up of ~1.37 s)")
    ap.add_argument("--out", default="training/checkpoints/noise_e2e_metrics.json")
    args = ap.parse_args()

    if not os.path.exists(args.binary):
        raise SystemExit(f"harness binary not built: {args.binary}")
    if not os.path.isdir(args.real_root):
        raise SystemExit(f"missing real speech root {args.real_root}; run training/prepare_speech.py")

    bank = nd.SpeechBank(args.real_root, "dev-clean-2", fold="odd")  # held-out test speakers
    kinds = ["white", "pink", "fan", "hum", "aircon", "wind"]
    modes = {"speech": 0, "vocals": 1, "music": 2}
    rng = np.random.default_rng(20261399)

    clips = []
    n = int(args.seconds * SR)
    for i in range(args.clips):
        clean = nd.add_room_and_air(bank.segment(rng, args.seconds), rng)
        clean = clean / (np.sqrt(np.mean(clean ** 2)) + 1e-12)
        kind = kinds[i % len(kinds)]
        noise = nd.make_noise_fast(kind, n, rng)
        noise *= np.sqrt(np.mean(clean ** 2)) / (np.sqrt(np.mean(noise ** 2)) + 1e-12) \
                 / (10.0 ** (args.snr / 20.0))
        mix = clean + noise
        gain = 0.6 / (np.max(np.abs(mix)) + 1e-12)
        clips.append(dict(index=i, kind=kind, clean=clean * gain, mix=mix * gain))

    results = {"reduction_db": args.reduction, "snr_db": args.snr,
               "seconds": args.seconds, "clips": args.clips, "skip_seconds": args.skip,
               "modes": {}}
    started = time.time()
    skip_samples = int(args.skip * SR)

    for mode_name, mode_id in modes.items():
        rows = []
        for clip in clips:
            out, info = run_harness(args.binary, clip["mix"], args.reduction, mode_id)
            aligned_len = len(out) - LATENCY
            # Steady-state window: skip the AI patch / gain warm-up at the start,
            # then compare the delayed output with the original input timeline.
            start = max(skip_samples, LATENCY)
            stop = LATENCY + aligned_len
            ref = clip["clean"][start - LATENCY:stop - LATENCY]
            mix = clip["mix"][start - LATENCY:stop - LATENCY]
            est = out[start:stop]

            row = dict(
                clip=clip["index"], noise=clip["kind"],
                si_sdr_in=si_sdr(mix, ref), si_sdr_out=si_sdr(est, ref),
                stoi_in=stoi16(mix, ref), stoi_out=stoi16(est, ref),
                harness=info,
            )
            row["si_sdr_gain"] = row["si_sdr_out"] - row["si_sdr_in"]
            row["stoi_change"] = row["stoi_out"] - row["stoi_in"]
            rows.append(row)
            print(f"  {mode_name:6s} clip {clip['index']} {clip['kind']:6s} "
                  f"SI-SDR {row['si_sdr_in']:+.2f} -> {row['si_sdr_out']:+.2f} dB  "
                  f"STOI {row['stoi_in']:.3f} -> {row['stoi_out']:.3f}  {info}", flush=True)

        summary = {}
        for key in ("si_sdr_in", "si_sdr_out", "si_sdr_gain", "stoi_in", "stoi_out", "stoi_change"):
            vals = [r[key] for r in rows]
            summary[key] = {"mean": float(np.mean(vals)), "min": float(np.min(vals)),
                            "max": float(np.max(vals))}
        results["modes"][mode_name] = {"summary": summary, "clips": rows}
        print(f"  {mode_name:6s} MEAN SI-SDR {summary['si_sdr_in']['mean']:+.2f} -> "
              f"{summary['si_sdr_out']['mean']:+.2f} dB ({summary['si_sdr_gain']['mean']:+.2f})  "
              f"STOI {summary['stoi_in']['mean']:.3f} -> {summary['stoi_out']['mean']:.3f} "
              f"({summary['stoi_change']['mean']:+.3f})", flush=True)

    # Bypass sanity check: reduction 0 -> output must equal input (0 latency).
    clip = clips[0]
    out, info = run_harness(args.binary, clip["mix"], 0.0, 0)
    results["bypass_max_abs_diff"] = float(np.max(np.abs(out - clip["mix"])))
    results["bypass_harness"] = info
    results["runtime_seconds"] = round(time.time() - started, 1)

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(results, f, indent=2)
    print(f"bypass max |out-in| = {results['bypass_max_abs_diff']:.2e}  ({info})")
    print("wrote", args.out)


if __name__ == "__main__":
    main()
