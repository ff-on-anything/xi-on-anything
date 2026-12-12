"""Loudness (ITU-R BS.1770-4) and true peak for the music tools.

Integrated loudness is K-weighted, measured in 400 ms blocks with 75%
overlap, then gated at -70 LUFS and at 10 LU below the ungated level.
True peak is the sample peak of a 4x oversampled copy. Both take float
samples shaped (frames, channels).
"""

import math

import numpy as np

BLOCK_SECONDS = 0.4
HOP_SECONDS = 0.1
ABS_GATE = -70.0
REL_GATE = -10.0
PEAK_CEILING_DB = -1.0
OVERSAMPLE = 4
FIR_TAPS_PER_PHASE = 48

_CHUNK = 1 << 20


def _shelf(rate):
    k = math.tan(math.pi * 1681.974450955533 / rate)
    q = 0.7071752369554196
    vh = 10 ** (3.999843853973347 / 20)
    vb = vh ** 0.4996667741545416
    a0 = 1 + k / q + k * k
    b = [(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0,
         (vh - vb * k / q + k * k) / a0]
    return b, [1.0, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0]


def _highpass(rate):
    k = math.tan(math.pi * 38.13547087602444 / rate)
    q = 0.5003270373238773
    a0 = 1 + k / q + k * k
    # BS.1770 gives this stage's numerator as exactly 1, -2, 1.
    return [1.0, -2.0, 1.0], [1.0, 2 * (k * k - 1) / a0,
                              (1 - k / q + k * k) / a0]


def k_filter(rate):
    """The two K-weighting biquads as ((b, a), (b, a))."""
    return _shelf(rate), _highpass(rate)


def _biquad_impulse(stages, n):
    x = [1.0] + [0.0] * (n - 1)
    for b, a in stages:
        y = []
        x1 = x2 = y1 = y2 = 0.0
        for v in x:
            out = b[0] * v + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2
            x2, x1, y2, y1 = x1, v, y1, out
            y.append(out)
        x = y
    return np.array(x)


def _impulse(rate):
    """The K-weighting response, cut where it has decayed to nothing."""
    h = _biquad_impulse(k_filter(rate), 1 << 16)
    big = np.nonzero(np.abs(h) > 1e-12)[0]
    return h[:big[-1] + 1]


def convolve(x, h):
    """Convolves each column of x with h; output has x's length."""
    n = len(x)
    m = len(h)
    size = 1 << (_CHUNK + m - 1).bit_length()
    hf = np.fft.rfft(h, size)
    out = np.zeros((n + m - 1, x.shape[1]))
    for start in range(0, n, _CHUNK):
        seg = x[start:start + _CHUNK]
        y = np.fft.irfft(np.fft.rfft(seg, size, axis=0) * hf[:, None], size,
                         axis=0)
        out[start:start + len(seg) + m - 1] += y[:len(seg) + m - 1]
    return out[:n]


def block_loudness(x, rate):
    """Loudness of each 400 ms gating block, in LUFS."""
    z = convolve(np.asarray(x, np.float64), _impulse(rate)) ** 2
    csum = np.concatenate([np.zeros((1, z.shape[1])), np.cumsum(z, axis=0)])
    size = round(BLOCK_SECONDS * rate)
    hop = round(HOP_SECONDS * rate)
    if len(z) < size:
        return np.array([])
    starts = np.arange(0, len(z) - size + 1, hop)
    power = ((csum[starts + size] - csum[starts]) / size).sum(axis=1)
    with np.errstate(divide='ignore'):
        return -0.691 + 10 * np.log10(power)


def integrated(x, rate):
    """Gated integrated loudness in LUFS, or -inf for silence."""
    blocks = block_loudness(x, rate)
    blocks = blocks[blocks > ABS_GATE]
    if blocks.size == 0:
        return -math.inf
    power = 10 ** ((blocks + 0.691) / 10)
    rel = -0.691 + 10 * math.log10(power.mean()) + REL_GATE
    kept = power[blocks > rel]
    return -0.691 + 10 * math.log10(kept.mean())


def _upsample_filter():
    n = OVERSAMPLE * FIR_TAPS_PER_PHASE
    t = (np.arange(n) - (n - 1) / 2) / OVERSAMPLE
    return np.sinc(t) * np.kaiser(n, 8.0)


def true_peak(x):
    """Peak of the 4x oversampled signal, in dBFS."""
    x = np.asarray(x, np.float64)
    peak = np.abs(x).max(initial=0.0)
    h = _upsample_filter()
    for phase in range(OVERSAMPLE):
        y = convolve(x, h[phase::OVERSAMPLE])
        peak = max(peak, np.abs(y).max(initial=0.0))
    return 20 * math.log10(peak) if peak > 0 else -math.inf


def plan_gain(x, rate, target):
    """Gain in dB that brings x to target LUFS under the peak ceiling.

    A gain never lifts the true peak above -1 dBTP. Many game tracks
    already peak above it; those are not turned down for it, so the
    ceiling only ever stops a gain from rising.

    Returns (gain_db, measured_lufs, limited). limited is True when the
    ceiling cut the gain short of the target.
    """
    lufs = integrated(x, rate)
    if lufs == -math.inf:
        return 0.0, lufs, False
    gain = target - lufs
    if gain <= 0:
        return gain, lufs, False
    room = max(PEAK_CEILING_DB - true_peak(x), 0.0)
    if gain > room:
        return room, lufs, True
    return gain, lufs, False
