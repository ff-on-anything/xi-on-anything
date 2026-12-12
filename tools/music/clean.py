"""Experimental hiss reduction for the game's ADPCM tracks.

ADPCM adds white noise whose level follows each block's quantizer step:
about step^2 / 12 per sample. That level is known exactly from the block
headers, so the noise estimate follows the music instead of being one
fixed floor. The quietest frames then calibrate it per frequency band,
so no band is assumed noisier than it measures.

The filter is an STFT Wiener-style gain with a -12 dB floor, smoothed
over time and frequency to avoid "musical noise". It only lowers bins
where the noise is a large part of the signal, which in practice means
the top octaves of quiet passages.
"""

import numpy as np

FFT_SIZE = 2048
HOP = 512
FLOOR = 10 ** (-12 / 20)
POWER_SMOOTH = 0.6
GAIN_RELEASE = 0.5
FREQ_SMOOTH = 5
QUIET_FRACTION = 0.1
CHUNK_FRAMES = 2048


def _window():
    return np.sqrt(np.hanning(FFT_SIZE + 1)[:FFT_SIZE])


def _frames(x, starts):
    idx = starts[:, None] + np.arange(FFT_SIZE)
    return x[idx] * _window()


def _smooth_freq(a):
    k = np.ones(FREQ_SMOOTH) / FREQ_SMOOTH
    pad = FREQ_SMOOTH // 2
    a = np.pad(a, ((0, 0), (pad, pad)), mode='edge')
    return np.apply_along_axis(np.convolve, 1, a, k, 'valid')


def noise_power(steps, block, n):
    """Per-sample noise variance from block steps, length n."""
    return np.repeat(steps ** 2 / 12.0, block)[:n]


def frame_noise(var, starts):
    """Mean noise variance under each frame, times the window energy."""
    c = np.concatenate([[0.0], np.cumsum(var)])
    mean = (c[starts + FFT_SIZE] - c[starts]) / FFT_SIZE
    return mean * np.sum(_window() ** 2)


def calibrate(x, var, starts):
    """Per-bin factor (<= 1) that fits the noise model to quiet frames."""
    noise = frame_noise(var, starts)
    total = np.array([np.dot(x[s:s + FFT_SIZE], x[s:s + FFT_SIZE])
                      for s in starts])
    quiet = np.argsort(total)[:max(1, int(len(starts) * QUIET_FRACTION))]
    quiet = quiet[noise[quiet] > 0]
    if quiet.size == 0:
        return np.ones(FFT_SIZE // 2 + 1)
    p = np.abs(np.fft.rfft(_frames(x, starts[quiet]), axis=1)) ** 2
    ratio = np.median(p / noise[quiet, None], axis=0)
    return np.minimum(ratio, 1.0)


def _channel(x, var):
    n = len(x)
    pad = np.concatenate([np.zeros(FFT_SIZE), x, np.zeros(FFT_SIZE)])
    vpad = np.concatenate([np.zeros(FFT_SIZE), var, np.zeros(FFT_SIZE)])
    starts = np.arange(0, len(pad) - FFT_SIZE + 1, HOP)
    shape = calibrate(pad, vpad, starts)
    out = np.zeros(len(pad))
    norm = np.zeros(len(pad))
    w = _window()
    smooth_p = None
    gain_prev = None
    for i in range(0, len(starts), CHUNK_FRAMES):
        st = starts[i:i + CHUNK_FRAMES]
        spec = np.fft.rfft(_frames(pad, st), axis=1)
        power = np.abs(spec) ** 2
        noise = frame_noise(vpad, st)[:, None] * shape
        gains = np.empty_like(power)
        for j, row in enumerate(power):
            smooth_p = row if smooth_p is None else (
                POWER_SMOOTH * smooth_p + (1 - POWER_SMOOTH) * row)
            g = np.maximum(1 - noise[j] / np.maximum(smooth_p, 1e-12),
                           FLOOR)
            if gain_prev is not None:
                g = np.maximum(g, GAIN_RELEASE * gain_prev
                               + (1 - GAIN_RELEASE) * g)
            gains[j] = gain_prev = g
        gains = _smooth_freq(gains)
        y = np.fft.irfft(spec * gains, FFT_SIZE, axis=1) * w
        idx = st[:, None] + np.arange(FFT_SIZE)
        np.add.at(out, idx, y)
        np.add.at(norm, idx, np.broadcast_to(w * w, y.shape))
    out /= np.maximum(norm, 1e-9)
    return out[FFT_SIZE:FFT_SIZE + n]


def mono_noise(steps, block, n):
    """Mean model noise variance of the channels' average."""
    ch = steps.shape[1]
    return sum(np.mean(noise_power(steps[:, c], block, n))
               for c in range(ch)) / ch / ch


def clean(pcm, steps, block):
    """Reduces ADPCM hiss.

    Args:
        pcm: int16 frames shaped (n, channels), as decoded.
        steps: block steps shaped (sets, channels), from
            bgw.adpcm_steps.
        block: samples per ADPCM block.

    Returns:
        float frames in int16 units, shaped like pcm.
    """
    x = np.asarray(pcm, np.float64)
    out = np.empty_like(x)
    for ch in range(x.shape[1]):
        var = noise_power(steps[:, ch], block, len(x))
        out[:, ch] = _channel(x[:, ch], var)
    return out


def _band(spec, rate, lo, hi):
    f = np.fft.rfftfreq(FFT_SIZE, 1 / rate)
    return spec[:, (f >= lo) & (f < hi)]


def _flatness(band):
    g = np.exp(np.mean(np.log(band + 1e-12), axis=1))
    return float(np.median(g / (band.mean(axis=1) + 1e-12)))


def measure(before, after, rate, noise_var):
    """What the cleanup did, from mono mixes of before and after.

    Band changes are the median per-frame change in dB, over the quietest
    and the loudest 10% of frames. Bands: mid is 1-4 kHz, high 8-12 kHz,
    top 12 kHz up. flatness is the 8 kHz-up spectral flatness of quiet
    frames, before and after; white noise is about 0.56. removed is the
    removed signal's level against noise_var, the model's noise variance
    in the mono mix: 0 dB means as much was removed as the model says is
    noise.
    """
    b = np.asarray(before, np.float64).mean(axis=1)
    a = np.asarray(after, np.float64).mean(axis=1)
    starts = np.arange(0, len(b) - FFT_SIZE, HOP)
    level = np.array([np.dot(b[s:s + FFT_SIZE], b[s:s + FFT_SIZE])
                      for s in starts])
    order = np.argsort(level)
    k = max(1, len(order) // 10)
    nyq = rate // 2 - 1000
    bands = {'mid': (1000, 4000), 'high': (8000, 12000), 'top': (12000, nyq)}
    out = {}
    for name, frames in (('quiet', starts[order[:k]]),
                         ('loud', starts[order[-k:]])):
        sb = np.abs(np.fft.rfft(_frames(b, frames), axis=1)) ** 2
        sa = np.abs(np.fft.rfft(_frames(a, frames), axis=1)) ** 2
        for band, (lo, hi) in bands.items():
            pb = _band(sb, rate, lo, hi).sum(axis=1) + 1e-12
            pa = _band(sa, rate, lo, hi).sum(axis=1) + 1e-12
            out[f'{name}_{band}_db'] = float(
                np.median(10 * np.log10(pa / pb)))
        if name == 'quiet':
            out['flatness'] = (_flatness(_band(sb, rate, 8000, nyq)),
                               _flatness(_band(sa, rate, 8000, nyq)))
    removed = np.mean((b - a) ** 2)
    out['removed_db'] = float(10 * np.log10(removed / noise_var + 1e-12))
    return out
