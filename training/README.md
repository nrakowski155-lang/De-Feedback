# ResonanceAI – Training Pipeline

There are two models:

1. **ResonanceNet-S** – the compact model that ships inside the plugin. It is
trained, evaluated and embedded as float32 weights in
`Source/ai/NeuralWeights.h`; the C++ inference lives in
`Source/ai/NeuralMaskModel.cpp`. See [../docs/NEURAL_MODEL.md](../docs/NEURAL_MODEL.md).
2. **The large Core ML model** – an optional CNN+GRU with ~1.21 M parameters.
Its pipeline is written against the same tensor contract but was not trained
in this workspace (no Core ML, no M3). Its numbers below remain targets.

```
train_neural.py  →  NeuralWeights.h + NeuralReference.h  (shipped, CPU)
     compact CNN+GRU

synthesize.py  →  train.py  →  export_coreml.py  →  benchmark_coreml.py
   patches        CNN + GRU        .mlpackage          CPU / NE / All
```

> **Measured ResonanceNet-S status:** 104 609 parameters, 34 epochs on CPU,
> band F1 0.865 / clip FPR 0.021 on 400 held-out synthetic patches, and
> 1.8e-7 maximum difference between the C++ and PyTorch inference. The
> dataset is synthetic; real recordings are still required for a production
> release.

## Network B and the closed-loop simulator (2026-12-21)

```bash
# realistic recursive room feedback (no added sines). --scene list shows rooms
python3 training/simulator.py --scene church --seconds 6 --program music \
    --noise pink --out /tmp/church.wav

# NoiseNet-S: presence of wanted sources per band, exported to the C++ plugin
python3 training/train_noise.py --train 600 --val 120 --test 200 --epochs 24
python3 training/train_noise.py --resume        # continue an interrupted run

# pruning / dynamic INT8 study
python3 training/optimize_noise.py
```

Outputs: `Source/ai/NoiseWeights.h`, `tests/NoiseReference.h`,
`training/checkpoints/noise_net_s.pt`, `noise_metrics.json`,
`noise_optimization.json`. The C++ inference is `Source/ai/NoiseMaskModel.cpp`;
the hybrid DSP stage is `Source/dsp/NoiseSuppressor.cpp` (latency 2047 samples
when enabled). See `AI_ARCHITECTURE.md`, `TRAINING_GUIDE.md`,
`BENCHMARKS.md` and `MODEL_REGISTRY.md` at the repository root.

## 0. Embedded model (shipped)

```bash
python3 -m venv .venv && source .venv/bin/activate
pip install -r training/requirements.txt

# generates 1500/250/400 patches (cached), trains 34 epochs and exports
python3 training/train_neural.py --train 1500 --val 250 --test 400 --epochs 34
```

The script prints the held-out metrics, writes the checkpoint to
`training/checkpoints/`, the metrics JSON next to it, the weights to
`Source/ai/NeuralWeights.h` and three reference patches with their PyTorch
outputs to `tests/NeuralReference.h`. The C++ test then checks the embedded
inference against those vectors.

## 1. Contract (fixed – must match `Source/ai/AiTypes.h`)

| Property | Value |
|---|---|
| Sample rate | 48 kHz training; the engine decimates AI frames and scales the AI FFT at 96/192 kHz so the contract stays 1.37 s / ~42.7 ms |
| Analysis FFT | 2048 pt Hann, hop 256 → 5.33 ms |
| Confirmation FFT | 4096 pt, every 2 hops (~11 ms) |
| Bands | 64 mel bands, 100 Hz – 16 kHz |
| Band value | max dB of the band's FFT bins, clamped −100…0 dBFS |
| Normalisation | `(dB + 100) / 100`, i.e. 0…1 |
| Patch | `[64 bands, 256 frames]`, band-major, newest frame last → 1.37 s |
| Input tensor | `"spectrogram"`, float32 `[1, 1, 64, 256]` |
| Output `"mask"` | float32 `[1, 64]`, feedback probability per band |
| Output `"clip"` | float32 `[1, 1]`, feedback probability for the patch |
| Precision | FP16 weights, batch 1 |
| Model size | ~2.4 MB weights, target < 10 MB |

The engine only accepts a mask that is younger than 500 ms. A mask can add up
to **+8 dB** of prominence and, above 0.70 confidence, overrule the music guard.
It can never veto a DSP detection – an unvalidated model must not be able to
suppress a real howl.

## 2. Commands

```bash
python3 -m venv .venv && source .venv/bin/activate
pip install -r training/requirements.txt

# ~4000 patches, 9 s of synthetic programme material each
python3 training/synthesize.py --patches 4000

# ~1.21 M parameters, MPS is used automatically on Apple Silicon
python3 training/train.py --epochs 30

# .mlpackage (FP16, macOS 12+), then compile it for the plugin
python3 training/export_coreml.py --compile

# latency of the three Core ML configurations
python3 training/benchmark_coreml.py \
    --model training/export/ResonanceFeedback.mlmodelc
```

`training/dataset/`, `training/checkpoints/` and `training/export/` are
generated and git-ignored.

## 3. Installing the model into the plugin

The processor looks for `ResonanceFeedback.mlmodelc` in this order:

1. `$RESONANCE_AI_MODEL` (full path)
2. `~/Library/Application Support/ResonanceAI/ResonanceFeedback.mlmodelc`
3. inside the plugin bundle (`Contents/Resources/`)

The simplest install:

```bash
mkdir -p ~/Library/Application\ Support/ResonanceAI
cp -R training/export/ResonanceFeedback.mlmodelc \
      ~/Library/Application\ Support/ResonanceAI/
```

Then restart Logic (or the host) so the plugin reloads the model. The editor
status line shows `NEURAL` for the embedded ResonanceNet-S, `CORE ML` once the
large model is active and `BUILTIN` only if neither is available.

Compute units (benchmark configuration) can be forced with:

```bash
RESONANCE_AI_COMPUTE_UNITS=1   # CPU only
RESONANCE_AI_COMPUTE_UNITS=2   # CPU + Neural Engine (default)
RESONANCE_AI_COMPUTE_UNITS=3   # all available units
```

`MLModelConfiguration.computeUnits` requires macOS 12; the bridge falls back to
the default configuration on older systems.

## 4. Data

`synthesize.py` renders:

* four-chord pad with six harmonics per voice, bass and drums (programme material)
* one or two exponentially growing resonances (250 Hz – 6 kHz), optionally detuned
* a noise floor and random gain, so the model sees different programme levels

Labels are per-band and only mark the bands of the active resonances (±1 band).
This is enough to learn the *narrow + growing + stable* signature, but it is
**not** a substitute for real recordings. Before shipping:

1. record real loop feedback through the actual microphone/monitor path,
2. record sustained vocals, choir, piano, guitar and cymbals as hard negatives,
3. fine-tune the synthetic checkpoint on that material,
4. keep a held-out set per instrument and per room.

The DSP tests in `tests/dsp_test.cpp` already cover the "no false positives on
programme material" case; the model must not make that worse.

## 5. Targets vs. reality

| Metric | Target | Measured |
|---|---|---|
| ResonanceNet-S parameters | compact | **104 609**, 0.42 MB float32 |
| ResonanceNet-S inference | < 10 ms | **8.30 ms/Patch** on 2 vCPUs, one thread |
| ResonanceNet-S band F1 | — | **0.865** on 400 held-out synthetic patches |
| ResonanceNet-S clip FPR | low | **0.021** (heuristic 0.846) |
| Large model parameters | ~1.2 M (1.21 M by construction) | `python3 training/model.py` prints the exact count |
| Large model size | < 10 MB | ~2.4 MB FP16 weights |
| Large model inference p95 | < 10 ms | **not measured** – run `benchmark_coreml.py` on the M3 |
| Memory | < 150 MB runtime | **not measured** |
| Detection latency | < 100 ms where acoustically possible | DSP: 2048 pt window, onset lane cuts a climbing non-harmonic peak after ~21 ms (half depth, withdrawn after 96 ms if unconfirmed), full depth after the attack (default 60 ms); AI adds a published patch interval (~11 ms) plus one 15 ms worker poll and up to 8.3 ms inference (~15–35 ms total) |
| Added DSP latency | 0 samples | by design, causal filters, no lookahead |

The output of `benchmark_coreml.py` on the target machine belongs in the
project README and in the release notes – with hardware, macOS and Xcode
version.
