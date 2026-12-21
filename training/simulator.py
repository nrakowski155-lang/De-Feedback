"""Closed-loop acoustic feedback simulator (numpy only).

The simulator renders realistic live-audio scenes: a programme source feeds a
loudspeaker, the sound travels through a room impulse response to a microphone,
is amplified and leaves the loudspeaker again. The feedback path is a **real
recursive loop** (partitioned FFT convolution with the room impulse response),
not a sine added on top of a mix. Therefore the acoustic howl grows out of the
loop itself, at the room modes and with the loop's own delay and phase.

What it models
--------------
* room impulse responses (RT60, direct-path distance, brightness, diffuse tail)
* microphone and loudspeaker frequency colouring
* microphone movement (crossfade between two positions / loop paths)
* loop gain and signal delay
* several simultaneous howls (feedback paths / resonances)
* background noises: white, pink, brown, hum, fan, air conditioning, wind,
  impulsive clicks
* programme material: speech-like formant synthesis, singing, music chords

It is intentionally licence-free (everything is synthesised here). It does
not replace real recordings; it covers far more room and path variants than a
small set of hand-made examples could.

CLI
---
    python3 training/simulator.py --scene church --seconds 6 --out /tmp/church.wav
    python3 training/simulator.py --list
"""

from __future__ import annotations

import argparse
import os
import wave

import numpy as np

SR = 48000
BLOCK = 512  # partitioned convolution block size


# ---------------------------------------------------------------------------
# Room impulse responses
# ---------------------------------------------------------------------------
ROOMS = {
    # name: rt60 [s], distance [ms], gain range, brightness (0..1), open_air
    "small_stage":   dict(rt60=(0.35, 0.8),  distance=(1.5, 5.0),  gain=(0.55, 1.15), bright=(0.35, 0.65), open_air=False),
    "conference":    dict(rt60=(0.25, 0.6),  distance=(2.0, 8.0),  gain=(0.45, 1.05), bright=(0.45, 0.8),  open_air=False),
    "club":          dict(rt60=(0.7, 1.4),   distance=(2.5, 9.0),  gain=(0.60, 1.25), bright=(0.55, 0.9),  open_air=False),
    "concert_hall":  dict(rt60=(1.5, 2.6),   distance=(6.0, 22.0), gain=(0.70, 1.35), bright=(0.25, 0.55), open_air=False),
    "church":        dict(rt60=(2.2, 4.0),   distance=(8.0, 30.0), gain=(0.75, 1.45), bright=(0.15, 0.4),  open_air=False),
    "open_air":      dict(rt60=(0.0, 0.15),  distance=(10.0, 45.0), gain=(0.55, 1.2), bright=(0.5, 0.85),  open_air=True),
}


def _band_shape(freqs, brightness):
    """Simple microphone/loudspeaker colouring: proximity lift + presence + roll-off."""
    f = np.maximum(freqs, 20.0)
    proximity = 1.0 + 0.35 / (1.0 + (f / 180.0) ** 2)          # cardioid / box lift
    presence = 1.0 + 0.20 * brightness * np.exp(-((np.log2(f / 3000.0)) / 1.1) ** 2)
    rolloff = 1.0 / np.sqrt(1.0 + (f / (9000.0 + 9000.0 * brightness)) ** 4)
    highpass = (f ** 2) / (f ** 2 + 70.0 ** 2)
    return proximity * presence * rolloff * highpass


def make_room_impulse(rng, sr=SR, rt60=1.2, distance_ms=5.0, brightness=0.5,
                      open_air=False, mic_color=1.0, speaker_color=1.0):
    """Returns a mono float64 RIR. Direct sound + diffuse exponentially decaying tail."""
    rt60 = max(0.02, float(rt60))
    direct = int(round(distance_ms * 0.001 * sr))
    tail_len = min(int(sr * min(rt60 * 1.15, 4.5)), int(sr * 4.5))
    total = direct + tail_len + 1

    rir = np.zeros(total, dtype=np.float64)
    # Direct path loses level with distance; one over distance (relative to 5 ms)
    direct_gain = 1.0 / max(1.0, distance_ms / 5.0) ** 0.7
    rir[min(direct, total - 1)] += direct_gain

    if not open_air:
        # Diffuse tail: decaying Gaussian noise. Energy decay to -60 dB at rt60.
        n = tail_len
        t = np.arange(n, dtype=np.float64) / sr
        decay = 10.0 ** (-3.0 * t / rt60)
        noise = rng.standard_normal(n)
        # Early reflections: sparse spikes in the first ~80 ms
        early = np.zeros(n)
        for _ in range(int(rng.integers(4, 12))):
            pos = int(rng.uniform(0.004, 0.09) * sr)
            if pos < n:
                early[pos] += rng.uniform(0.2, 0.7) * rng.choice([-1.0, 1.0]) * decay[pos]
        tail = (noise * 0.35 + early) * decay
        rir[direct:direct + n] += tail * direct_gain
    else:
        # Open air: only a few ground/wall reflections, very short
        for _ in range(int(rng.integers(1, 4))):
            pos = direct + int(rng.uniform(0.02, 0.12) * sr)
            if pos < total:
                rir[pos] += 0.25 * direct_gain * rng.choice([-1.0, 1.0])

    # Colour the whole path in the frequency domain (microphone + speaker + room air)
    spectrum = np.fft.rfft(rir)
    freqs = np.fft.rfftfreq(len(rir), 1.0 / sr)
    spectrum *= _band_shape(freqs, brightness) ** (0.5 * (mic_color + speaker_color))
    rir = np.fft.irfft(spectrum, len(rir))

    # Normalise the tail energy so that `gain` is comparable across rooms:
    # loop gain is gain * ||rir||_2 (the direct path dominates for short RT60).
    return rir


# ---------------------------------------------------------------------------
# Partitioned FFT convolution (long RIRs at low CPU cost)
# ---------------------------------------------------------------------------
class PartitionedConvolver:
    """Block convolution of a fixed FIR with a streaming input."""

    def __init__(self, fir, block=BLOCK):
        self.block = int(block)
        self.fft = 2 * self.block
        fir = np.asarray(fir, dtype=np.float64)
        n_part = max(1, int(np.ceil(len(fir) / self.block)))
        padded = np.zeros(n_part * self.block)
        padded[:len(fir)] = fir
        self.h_fft = [np.fft.rfft(padded[p * self.block:(p + 1) * self.block], self.fft)
                      for p in range(n_part)]
        self.n_part = n_part
        self.x_fft = [np.zeros(self.fft // 2 + 1, dtype=np.complex128) for _ in range(n_part)]
        self.pos = 0

    def reset(self):
        for buf in self.x_fft:
            buf[:] = 0.0
        self.pos = 0

    def process(self, x_block):
        """x_block: length `block` (shorter is zero-padded). Returns length `block`."""
        b = self.block
        buf = np.zeros(self.fft)
        xb = np.asarray(x_block, dtype=np.float64)
        buf[:min(b, len(xb))] = xb[:b]
        self.pos = (self.pos - 1) % self.n_part
        self.x_fft[self.pos] = np.fft.rfft(buf)

        acc = np.zeros(self.fft // 2 + 1, dtype=np.complex128)
        for p in range(self.n_part):
            acc += self.h_fft[p] * self.x_fft[(self.pos + p) % self.n_part]
        y = np.fft.irfft(acc, self.fft)
        return y[:b]


class FeedbackLoop:
    """Recursive acoustic loop: y = program + gain * (rir * y) + noise * mic_bleed."""

    def __init__(self, rir, gain=1.0, block=BLOCK, limiter=6.0):
        self.conv = PartitionedConvolver(rir, block)
        self.block = block
        self.gain = float(gain)
        self.limiter = float(limiter)
        self.moved = None  # optional second RIR for mic movement

    def reset(self):
        self.conv.reset()

    def process(self, program_block, movement_target=0.0, movement=0.0):
        """One block through the recursive loop. Returns the loop output (mic signal).

        movement_target/movement: if movement > 0 the feedback path crossfades
        from the primary RIR to a second one (`self.moved`), which models a
        microphone or loudspeaker being moved on stage.
        """
        b = self.block
        p = np.zeros(b)
        pb = np.asarray(program_block, dtype=np.float64)
        p[:min(b, len(pb))] = pb[:b]

        # Fixed-point style iteration is not needed: the block feedback term
        # uses the previous outputs, which is exact for block delay >= 1 and
        # equivalent to sample-by-sample recursion with the RIR split at block
        # boundaries (the direct path sits at distance_ms >> block).
        fb = self.conv.process(self._last_y if hasattr(self, "_last_y") else np.zeros(b))
        if self.moved is not None and movement > 0.0:
            fb2 = self.moved.process(self._last_y if hasattr(self, "_last_y") else np.zeros(b))
            fb = (1.0 - movement) * fb + movement * fb2

        y = p + self.gain * fb
        # Power amplifier / converter clipping, bounded so a runaway loop does
        # not turn into NaN; the howl is still obvious and stable.
        y = np.clip(y, -self.limiter, self.limiter)
        self._last_y = y.copy()
        return y


# ---------------------------------------------------------------------------
# Sources: programme material and background noise
# ---------------------------------------------------------------------------
def make_noise(kind, n, rng, sr=SR):
    """Returns a noise signal of n samples for one of the named noise types."""
    kind = kind.replace("-", "_").lower()
    t = np.arange(n, dtype=np.float64) / sr

    if kind == "white":
        return rng.standard_normal(n)

    if kind == "pink":
        # Paul Kellet's economy pink filter on white noise
        white = rng.standard_normal(n)
        b = [0.049922035, -0.095993537, 0.050612699, -0.004408786]
        a = [1.0, -2.494956002, 2.017265875, -0.522189400]
        out = np.zeros(n)
        x1 = x2 = x3 = 0.0
        y1 = y2 = y3 = 0.0
        for i in range(n):
            x = white[i]
            y = (b[0] * x + b[1] * x1 + b[2] * x2 + b[3] * x3
                 - a[1] * y1 - a[2] * y2 - a[3] * y3)
            x3, x2, x1 = x2, x1, x
            y3, y2, y1 = y2, y1, y
            out[i] = y
        return out / (np.std(out) + 1e-12)

    if kind == "brown":
        white = rng.standard_normal(n)
        out = np.cumsum(white)
        out -= np.linspace(out[0], out[-1], n)
        return out / (np.std(out) + 1e-12)

    if kind in ("hum", "mains_hum"):
        base = float(rng.choice([50.0, 60.0]))
        out = np.zeros(n)
        for h, g in ((1, 1.0), (2, 0.5), (3, 0.35), (4, 0.15), (5, 0.1), (7, 0.05)):
            out += g * np.sin(2.0 * np.pi * base * h * t + rng.uniform(0, 2 * np.pi))
        out += 0.05 * rng.standard_normal(n)
        return out / (np.std(out) + 1e-12)

    if kind in ("fan", "cooler"):
        # Broadband air noise plus a soft blade tone (200-800 Hz)
        white = rng.standard_normal(n)
        spec = np.fft.rfft(white)
        f = np.fft.rfftfreq(n, 1.0 / sr)
        shape = 1.0 / (1.0 + (f / 1800.0) ** 2) + 0.08 * np.exp(-((f - 2600.0) / 900.0) ** 2)
        out = np.fft.irfft(spec * shape, n)
        out /= (np.std(out) + 1e-12)
        blade = float(rng.uniform(180.0, 700.0))
        out += 0.12 * np.sin(2.0 * np.pi * blade * t + 0.3 * np.sin(2 * np.pi * 11.0 * t))
        return out / (np.std(out) + 1e-12)

    if kind in ("aircon", "air_conditioning"):
        white = rng.standard_normal(n)
        spec = np.fft.rfft(white)
        f = np.fft.rfftfreq(n, 1.0 / sr)
        shape = 1.0 / (1.0 + (f / 420.0) ** 2) ** 1.5 + 0.4 / (1.0 + (f / 1800.0) ** 2)
        out = np.fft.irfft(spec * shape, n)
        slow = 1.0 + 0.15 * np.sin(2.0 * np.pi * 0.23 * t)
        return out * slow / (np.std(out) + 1e-12)

    if kind == "wind":
        white = rng.standard_normal(n)
        spec = np.fft.rfft(white)
        f = np.fft.rfftfreq(n, 1.0 / sr)
        shape = 1.0 / (1.0 + (f / 260.0) ** 2) ** 2 + 0.15 / (1.0 + (f / 1400.0) ** 2)
        out = np.fft.irfft(spec * shape, n)
        gust = 0.35 + 0.65 * (0.5 + 0.5 * np.sin(2.0 * np.pi * float(rng.uniform(0.08, 0.35)) * t
                                             + rng.uniform(0, 2 * np.pi))) ** 2
        return out * gust / (np.std(out) + 1e-12)

    if kind in ("clicks", "impulsive", "keyboard"):
        out = 0.02 * rng.standard_normal(n)
        clicks = max(1, int(rng.integers(1, max(2, int(n / sr * 4)))))
        for _ in range(clicks):
            pos = int(rng.integers(0, max(1, n - 400)))
            length = int(rng.integers(30, 220))
            env = np.exp(-np.arange(length) / (length * 0.25))
            out[pos:pos + length] += rng.uniform(0.4, 1.4) * env * rng.standard_normal(length)
        return out / (np.std(out) + 1e-12)

    raise ValueError(f"unknown noise kind: {kind}")


NOISE_KINDS = ["white", "pink", "brown", "hum", "fan", "aircon", "wind", "clicks"]


def _formant_filter(freqs, f0, kind):
    """Spectral envelope for a speech / vocal source."""
    if kind in ("speech", "speech_male"):
        formants = [(650.0, 1.0, 110.0), (1150.0, 0.6, 140.0), (2500.0, 0.35, 220.0)]
    elif kind == "speech_female":
        formants = [(780.0, 1.0, 130.0), (1500.0, 0.6, 170.0), (2900.0, 0.3, 250.0)]
    else:  # singing / vocal
        formants = [(f0 * 2.2 if f0 < 200 else f0 * 1.8, 1.0, 160.0),
                    (f0 * 4.1 if f0 < 200 else f0 * 3.0, 0.7, 220.0),
                    (2800.0, 0.35, 350.0)]
    env = np.zeros_like(freqs)
    for fc, a, bw in formants:
        env += a / (1.0 + ((freqs - fc) / bw) ** 2)
    # glottal tilt
    return env / (1.0 + (freqs / 2500.0) ** 1.3)


def make_program(kind, n, rng, sr=SR):
    """Synthetic wanted signal: speech, singing or music (all formant/harmonic based)."""
    rng = np.random.default_rng(rng.integers(0, 2 ** 31 - 1)) if not isinstance(rng, np.random.Generator) else rng
    t = np.arange(n, dtype=np.float64) / sr
    kind = kind.lower()

    if kind in ("speech", "speech_male", "speech_female", "vocal", "singing", "vocals"):
        out = np.zeros(n)
        f0_base = (float(rng.uniform(85, 160)) if kind in ("speech", "speech_male")
                   else float(rng.uniform(170, 300)) if kind == "speech_female"
                   else float(rng.uniform(110, 420)))
        pos = 0
        while pos < n:
            # syllable: voiced part + optional unvoiced consonant burst
            dur = float(rng.uniform(0.12, 0.45)) if "speech" in kind else float(rng.uniform(0.4, 1.6))
            length = min(int(dur * sr), n - pos)
            if length <= 32:
                break
            local_t = t[pos:pos + length] - t[pos]
            f0 = f0_base * float(rng.uniform(0.9, 1.12))
            if "sing" in kind or kind in ("vocal", "vocals"):
                vib_depth = float(rng.uniform(0.0, 0.02))
                f0_curve = f0 * (1.0 + vib_depth * np.sin(2.0 * np.pi * float(rng.uniform(4.5, 6.2)) * local_t))
            else:
                f0_curve = f0 * (1.0 + 0.06 * np.sin(2.0 * np.pi * float(rng.uniform(0.6, 2.0)) * local_t))
            phase = 2.0 * np.pi * np.cumsum(f0_curve) / sr
            # harmonic sum with formant envelope evaluated per harmonic
            env_kind = "speech" if "speech" in kind else "singing"
            fmax = 8000.0
            sig = np.zeros(length)
            h = 1
            while h * f0 < fmax and h <= 40:
                fh = h * f0_curve
                freqs = np.array([fh]) if np.isscalar(fh) else fh
                # envelope at this harmonic, vectorised over time only via mean freq
                g = float(_formant_filter(np.array([h * f0]), f0, env_kind)[0]) / h ** 0.8
                sig += g * np.sin(h * phase + rng.uniform(0, 2 * np.pi))
                h += 1
            # syllabic envelope with soft attack/release
            env = np.minimum(1.0, np.minimum(local_t / 0.03, (local_t[-1] - local_t + 1e-9) / 0.06))
            env = np.clip(env, 0.0, 1.0)
            out[pos:pos + length] += env * sig / (np.max(np.abs(sig)) + 1e-9)
            # unvoiced consonant for speech
            if "speech" in kind and rng.random() < 0.45 and pos + length < n:
                clen = min(int(rng.uniform(0.02, 0.07) * sr), n - pos - length)
                if clen > 8:
                    burst = rng.standard_normal(clen)
                    burst *= np.hanning(clen)
                    out[pos + length:pos + length + clen] += 0.25 * burst / (np.max(np.abs(burst)) + 1e-9)
                    pos += clen
            pos += length
            # pause between phrases
            if rng.random() < 0.35:
                pos += int(rng.uniform(0.05, 0.35) * sr)
        return out * float(rng.uniform(0.08, 0.35))

    if kind in ("music", "pad", "band"):
        out = np.zeros(n)
        roots = [110.0, 146.83, 164.81, 123.47, 196.0, 87.31]
        pos = 0
        chord_len = int(rng.uniform(1.0, 2.2) * sr)
        while pos < n:
            length = min(chord_len, n - pos)
            local_t = t[pos:pos + length] - t[pos]
            root = float(rng.choice(roots))
            env = np.minimum(1.0, np.minimum(local_t / 0.08, (local_t[-1] - local_t + 1e-9) / 0.15))
            env = np.clip(env, 0.0, 1.0)
            for iv, gain in ((1.0, 1.0), (1.26, 0.7), (1.5, 0.7), (2.0, 0.5)):
                f0 = root * iv
                for h in range(1, 9):
                    fh = f0 * h
                    if fh > 8000:
                        break
                    out[pos:pos + length] += (0.12 * gain / h) * env * np.sin(
                        2.0 * np.pi * fh * t[pos:pos + length] + 0.7 * h)
            # bass and rhythmic pulse
            out[pos:pos + length] += 0.10 * env * np.sin(2.0 * np.pi * root * 0.5 * t[pos:pos + length])
            for beat in range(0, length, int(0.5 * sr)):
                blen = min(int(0.06 * sr), length - beat)
                if blen > 8:
                    hit = np.exp(-np.arange(blen) / (sr * 0.012)) * rng.standard_normal(blen)
                    out[pos + beat:pos + beat + blen] += 0.10 * hit
            pos += length
        return out * float(rng.uniform(0.5, 1.0))

    if kind in ("sine", "whistle", "flute"):
        f0 = float(np.exp(rng.uniform(np.log(180.0), np.log(5000.0))))
        env = np.minimum(1.0, np.minimum(t / 0.05, (t[-1] - t + 1e-9) / 0.08))
        return float(rng.uniform(0.08, 0.3)) * np.clip(env, 0, 1) * np.sin(2.0 * np.pi * f0 * t)

    raise ValueError(f"unknown programme kind: {kind}")


# ---------------------------------------------------------------------------
# Complete scene renderer
# ---------------------------------------------------------------------------
def render_scene(room="concert_hall", seconds=6.0, seed=0, gain=None, rt60=None,
                 distance_ms=None, noise_kind=None, noise_level=0.01, program="music",
                 sr=SR, feedback_only=False, movement=0.0, limiter=6.0):
    """Renders one live scene through the recursive closed loop.

    Returns a dict with:
      y            the microphone/loop signal (what the plugin would process)
      program      the wanted signal entering the loop
      noise        background noise in the room (added to the mic signal)
      feedback_path "open_loop" (no feedback gain) or "closed_loop"
      howl_freqs   peaks that grew relative to the programme (diagnostic only)
    """
    rng = np.random.default_rng(seed)
    cfg = ROOMS.get(room, ROOMS["concert_hall"])
    n = int(round(seconds * sr))
    blocks = int(np.ceil(n / BLOCK)) * BLOCK

    rt = float(rng.uniform(*cfg["rt60"])) if rt60 is None else float(rt60)
    dist = float(rng.uniform(*cfg["distance"])) if distance_ms is None else float(distance_ms)
    g = float(rng.uniform(*cfg["gain"])) if gain is None else float(gain)
    bright = float(rng.uniform(*cfg["bright"]))

    # Loop gain is set relative to the RIR's own gain so that `gain` means
    # "amplification" independent of the room normalisation.
    rir = make_room_impulse(rng, sr, rt60=rt, distance_ms=dist, brightness=bright,
                            open_air=cfg["open_air"],
                            mic_color=float(rng.uniform(0.6, 1.5)),
                            speaker_color=float(rng.uniform(0.6, 1.5)))
    # Normalise the impulse response to unit energy of the direct path+tail so
    # that gain ~1 is the stability boundary for the dominant mode.
    rir = rir / (np.sqrt(np.sum(rir ** 2)) + 1e-12)
    loop_gain = 0.0 if feedback_only else g

    loop = FeedbackLoop(rir, gain=loop_gain, block=BLOCK, limiter=limiter)
    if movement > 0.0:
        rir2 = make_room_impulse(rng, sr, rt60=rt * float(rng.uniform(0.85, 1.15)),
                                 distance_ms=dist * float(rng.uniform(0.9, 1.15)),
                                 brightness=bright, open_air=cfg["open_air"])
        rir2 = rir2 / (np.sqrt(np.sum(rir2 ** 2)) + 1e-12)
        loop.moved = PartitionedConvolver(rir2, BLOCK)

    prog = make_program(program, blocks, rng, sr)
    noise = make_noise(noise_kind, blocks, rng, sr) * float(noise_level) if noise_kind else np.zeros(blocks)

    y = np.zeros(blocks)
    for b in range(0, blocks, BLOCK):
        m = min(1.0, (b / blocks) * 2.0) * movement
        out = loop.process(prog[b:b + BLOCK], movement=m)
        y[b:b + BLOCK] = out + noise[b:b + BLOCK]

    y = y[:n]
    prog = prog[:n]
    noise = noise[:n]

    # Diagnostic: spectral peaks that rose at least 20 dB above the first 0.5 s
    # (the room modes excited by the loop). Only used for reporting, never as
    # labels - labels come from the loop gain itself.
    howl_freqs = []
    if loop_gain > 0:
        spec_a = np.abs(np.fft.rfft(y[:int(0.5 * sr)] * np.hanning(int(0.5 * sr))))
        spec_b = np.abs(np.fft.rfft(y[-int(0.5 * sr):] * np.hanning(int(0.5 * sr))))
        freqs = np.fft.rfftfreq(int(0.5 * sr), 1.0 / sr)
        ok = freqs > 50
        ratio = 20 * np.log10((spec_b[ok] + 1e-9) / (spec_a[ok] + 1e-9))
        for idx in np.argsort(ratio)[-400:]:
            f = freqs[ok][idx]
            if ratio[idx] > 20 and f < 12000 and all(abs(f - q) > 30 for q in howl_freqs):
                howl_freqs.append(float(round(f, 1)))
            if len(howl_freqs) >= 8:
                break

    return dict(y=y.astype(np.float32), program=prog.astype(np.float32),
                noise=noise.astype(np.float32), rir=rir.astype(np.float32),
                howl_freqs=sorted(howl_freqs),
                scene=dict(room=room, gain=loop_gain, rt60=rt, distance_ms=dist,
                           brightness=bright, program=program, noise_kind=noise_kind,
                           noise_level=noise_level, seconds=seconds, seed=seed))


def write_wav(path, x, sr=SR):
    x = np.asarray(x, dtype=np.float64)
    # soft headroom: scale to -1.5 dBFS if hotter
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    gain = 0.84 / peak if peak > 0.84 else 1.0
    pcm = np.clip(x * gain, -1.0, 1.0)
    pcm = (pcm * 32767.0).astype("<i2")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(pcm.tobytes())


def main():
    ap = argparse.ArgumentParser(description="Render a closed-loop live-audio scene")
    ap.add_argument("--scene", default="concert_hall", help="room name or 'list'")
    ap.add_argument("--seconds", type=float, default=6.0)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--gain", type=float, default=None, help="loop gain (default: room range, often unstable)")
    ap.add_argument("--noise", default="pink", help="noise kind, or 'none'")
    ap.add_argument("--noise-level", type=float, default=0.01)
    ap.add_argument("--program", default="speech")
    ap.add_argument("--movement", type=float, default=0.0, help="0..1 mic movement amount")
    ap.add_argument("--out", default="")
    args = ap.parse_args()

    if args.scene == "list":
        for name, cfg in ROOMS.items():
            print(name, cfg)
        print("noise:", ", ".join(NOISE_KINDS))
        return

    res = render_scene(room=args.scene, seconds=args.seconds, seed=args.seed,
                       gain=args.gain, noise_kind=None if args.noise == "none" else args.noise,
                       noise_level=args.noise_level, program=args.program, movement=args.movement)
    y = res["y"]
    rms_db = 20 * np.log10(np.sqrt(np.mean(y.astype(np.float64) ** 2)) + 1e-12)
    peak = float(np.max(np.abs(y)))
    print(f"scene={args.scene} gain={res['scene']['gain']:.2f} rt60={res['scene']['rt60']:.2f}s "
          f"dist={res['scene']['distance_ms']:.1f}ms rms={rms_db:.1f}dBFS peak={peak:.2f}")
    print("growing spectral peaks (diagnostic):", res["howl_freqs"])
    out = args.out or f"/tmp/defb_scene_{args.scene}.wav"
    write_wav(out, y)
    print("wrote", out)


if __name__ == "__main__":
    main()
