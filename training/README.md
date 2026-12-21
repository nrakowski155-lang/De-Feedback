# ResonanceAI – Training Pipeline

There are two shipped models plus one optional large model:

1. **ResonanceNet-S** – the compact feedback model inside the plugin. Trained,
   evaluated and embedded as float32 weights in `Source/ai/NeuralWeights.h`;
   C++ inference in `Source/ai/NeuralMaskModel.cpp`. See
   [../docs/NEURAL_MODEL.md](../docs/NEURAL_MODEL.md).
2. **NoiseNet-S v2** – the compact noise/presence model for the opt-in noise
   suppression stage. 105 002 parameters, embedded in
   `Source/ai/NoiseWeights.h`, C++ inference in `Source/ai/NoiseMaskModel.cpp`,
   hybrid DSP stage in `Source/dsp/NoiseSuppressor.cpp`.
3. **The large Core ML model** – an optional CNN+GRU with ~1.21 M parameters.
   Its pipeline uses the same tensor contract but was not trained in this
   workspace (no Core ML, no M3). Its numbers remain targets.

```
train_neural.py  →  NeuralWeights.h + NeuralReference.h  (shipped, CPU)
     compact CNN+GRU

prepare_speech.py → noise_data.py → train_noise.py → optimize_noise.py
   LibriSpeech Mini  4-s patches     NoiseNet-S v2     prune / INT8 study
                                     → NoiseWeights.h + NoiseReference.h

eval_noise_e2e.py + noise_e2e_harness.cpp  (SI-SDR / STOI on held-out speakers)

synthesize.py  →  train.py  →  export_coreml.py  →  benchmark_coreml.py
   patches        CNN + GRU        .mlpackage          CPU / NE / All
```

> **Measured ResonanceNet-S status:** 104 609 parameters, 34 epochs on CPU,
> band F1 0.865 / clip FPR 0.021 on 400 held-out synthetic patches, and
> 1.8e-7 maximum difference between the C++ and PyTorch inference. The
> dataset is synthetic; real recordings are still required for a production
> release.

> **Measured NoiseNet-S v2 status:** 105 002 parameters, 36 epochs, mixed test
> of 400 patches (247 with real LibriSpeech speech): band F1 0.925 (real-speech
> slice 0.927), synthetic test F1 0.935, legacy synthetic 200 F1 0.934. Old v1:
> 0.695 on the same mixed test (0.672 on real speech). C++ = PyTorch 2.98e-7,
> p95 about 8.3 ms/patch on 2 vCPUs (8.30–8.83 ms across four runs).
> End-to-end on 5 held-out real speakers, 8 dB
> SNR, 12 dB: SI-SDR +1.61 dB (speech), STOI -0.016. See `BENCHMARKS.md`.

## Network B and the closed-loop simulator (2026-12-21)

```bash
# real speech (LibriSpeech Mini, OpenSLR SLR31, CC BY 4.0; MD5-checked)
python3 training/prepare_speech.py --dest training/dataset/real/librispeech

# realistic recursive room feedback (no added sines). --scene list shows rooms
python3 training/simulator.py --scene church --seconds 6 --program music \
    --noise pink --out /tmp/church.wav

# NoiseNet-S v2: 6000 mixed patches from two seeds, 400 val, 400 test, 40 epochs
python3 training/train_noise.py --train 6000 --val 400 --test 400 --epochs 40 \
    --seed 20261300 --train-seeds 20261301,20261311
python3 training/train_noise.py --resume        # continue an interrupted run

# pruning / dynamic INT8 study
python3 training/optimize_noise.py

# end-to-end C++ path on held-out real speakers (SI-SDR, STOI)
g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai \
    training/noise_e2e_harness.cpp Source/dsp/DeFeedbackEngine.cpp \
    Source/dsp/NoiseSuppressor.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
    -o /tmp/defb_noise_e2e
python3 training/eval_noise_e2e.py --clips 5 --reduction 12
```

`training/requirements.txt` lists numpy, torch, scipy, soundfile, pystoi and
coremltools. The external LibriSpeech Mini archives, MD5 sums, speaker-disjoint
splits and CC BY 4.0 attribution are documented in `../DATASET_LICENSES.md`.
All other data is generated in-repo.

Outputs: `Source/ai/NoiseWeights.h`, `tests/NoiseReference.h`,
`training/checkpoints/noise_net_s.pt`, `noise_metrics.json`,
`noise_optimization.json`, `noise_e2e_metrics.json`. See
`AI_ARCHITECTURE.md`, `TRAINING_GUIDE.md`, `BENCHMARKS.md` and
`MODEL_REGISTRY.md` at the repository root.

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

NoiseNet-S uses the same patch contract. Its calibrated outputs are `presence`
[64] (probabilities, 0…1) and `noiseClip` [1]; `Source/ai/NoiseMaskModel.h`
holds `kWeightsVersion == 2` and `kInputChannels == 4`.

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

`synthesize.py` renders (for ResonanceNet-S and the large model):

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

For NoiseNet-S v2, `prepare_speech.py` downloads LibriSpeech Mini
(`train-clean-5`, `dev-clean-2`) from OpenSLR and verifies MD5 sums.
`noise_data.py` mixes real speech (speaker-disjoint val/test folds) with
synthetic speech/vocal/music and eight noise types, optional short room and
high-frequency "air", SNR −8…+28 dB and 28–42 dB; 14 % noise-only patches.
Band label: wanted signal > noise + 1 dB and > −85 dB (mean over the last
96 frames). Clip label: in the last 1 s no wanted signal, i.e. noise-only
source or clean RMS ≤ 0.25 × noise RMS. Real recordings of rooms, fans, air
conditioning, singing and instruments are still missing; see
`LIVE_TEST_PLAN.md`.

## 5. Targets vs. reality

| Metric | Target | Measured |
|---|---|---|
| ResonanceNet-S parameters | compact | **104 609**, 0.42 MB float32 |
| ResonanceNet-S inference | < 10 ms | **8.30 ms/Patch** on 2 vCPUs, one thread |
| ResonanceNet-S band F1 | — | **0.865** on 400 held-out synthetic patches |
| ResonanceNet-S clip FPR | low | **0.021** (heuristic 0.846) |
| NoiseNet-S v2 parameters | compact | **105 002**, 0.42 MB float32 |
| NoiseNet-S v2 band F1 | — | **0.925** mixed (247 real speech: 0.927), 0.935 synthetic |
| NoiseNet-S v2 inference | < 10 ms | **~8.3 ms/Patch p95** on 2 vCPUs (8.30–8.83 ms across four runs) |
| Large model parameters | ~1.2 M (1.21 M by construction) | `python3 training/model.py` prints the exact count |
| Large model size | < 10 MB | ~2.4 MB FP16 weights |
| Large model inference p95 | < 10 ms | **not measured** – run `benchmark_coreml.py` on the M3 |
| Memory | < 150 MB runtime | **not measured** |
| Detection latency | < 100 ms where acoustically possible | DSP: 2048 pt window, onset lane cuts a climbing non-harmonic peak after ~21 ms (half depth, withdrawn after 96 ms if unconfirmed), full depth after the attack (default 60 ms); AI adds a published patch interval (~11 ms) plus one 15 ms worker poll and up to 8 ms inference (~15–35 ms total) |
| Added DSP latency | 0 samples (noise stage: 2047 samples when enabled) | by design, causal filters, no lookahead; noise stage one STFT frame |

The output of `benchmark_coreml.py` on the target machine belongs in the
project README and in the release notes – with hardware, macOS and Xcode
version.
