"""Lines up a soundtrack recording with the game's copy of a track.

A soundtrack (OST) release usually has the same master as the game but
plays the loop twice and fades out. It may also start later or earlier
and differ in gain. align() finds where the game's time 0, loop start
and loop end fall in the OST, so the OST can be cut into a track that
loops like the game's.

How it works:
1. Cross-correlate coarse envelopes of the whole game track and the OST,
   then check the best few offsets on full-rate audio.
2. Refine it on full-rate audio in short windows along the first pass.
   The windows give a lag curve (drift) and a correlation curve (score).
3. Map the loop points through the local lags, cut the OST, and nudge the
   loop end so the cut continues into the loop start, to a fraction of a
   sample.

Nothing is time-stretched. Drift is measured and reported.

Samples are float, shaped (frames, channels), at one shared rate.
"""

import dataclasses

import numpy as np

ENVELOPE_HZ = 200
WINDOW_SECONDS = 1.0
MAX_PAD_SECONDS = 1.0
STRIDE_SECONDS = 3.0
TRACK_SECONDS = 0.010
NUDGE_SECONDS = 0.005
MATCH_SECONDS = 0.1
MIN_SCORE = 0.6
CANDIDATES = 5
SEAM_WINDOW = 0.05
SEAM_FADE = 0.01
SHIFT_TAPS = 32


def mono(x):
    x = np.asarray(x, np.float64)
    return x.mean(axis=1) if x.ndim == 2 else x


def envelope(x, rate):
    """Mean absolute level in 5 ms steps, smoothed over 35 ms.

    The smoothing keeps the match strong when the true offset falls
    between two steps.
    """
    hop = rate // ENVELOPE_HZ
    m = np.abs(mono(x))
    n = len(m) // hop
    env = m[:n * hop].reshape(n, hop).mean(axis=1)
    return np.convolve(env, np.array([1, 2, 3, 4, 3, 2, 1]) / 16, 'same')


def xcorr(a, b):
    """c[k] = sum(a[i] * b[i + k]) for k in -(len(a) - 1) .. len(b) - 1."""
    n = len(a) + len(b) - 1
    size = 1 << (n - 1).bit_length()
    c = np.fft.irfft(np.fft.rfft(b, size) * np.conj(np.fft.rfft(a, size)),
                     size)
    return np.concatenate([c[size - len(a) + 1:], c[:len(b)]])


def _sums(x, start, stop):
    """Sums of x and x^2 over x[start:stop], for arrays of bounds."""
    c1 = np.concatenate([[0.0], np.cumsum(x)])
    c2 = np.concatenate([[0.0], np.cumsum(x * x)])
    lo = np.clip(start, 0, len(x))
    hi = np.clip(stop, 0, len(x))
    return c1[hi] - c1[lo], c2[hi] - c2[lo]


def coarse_offsets(game, ost, rate):
    """Likely values of OST time minus game time, in samples, best first.

    Each lag is scored by the correlation coefficient of the envelopes
    over the overlap, times the share of the game track that overlaps.
    Music repeats, so more than one lag can score well.
    """
    eg = envelope(game, rate)
    eo = envelope(ost, rate)
    c = xcorr(eg, eo)
    lags = np.arange(len(c)) - (len(eg) - 1)
    g0 = np.maximum(-lags, 0)
    g1 = np.minimum(len(eg), len(eo) - lags)
    n = np.maximum(g1 - g0, 1)
    sg, sgg = _sums(eg, g0, g1)
    so, soo = _sums(eo, g0 + lags, g1 + lags)
    cov = c - sg * so / n
    var = (sgg - sg * sg / n) * (soo - so * so / n)
    score = cov / np.sqrt(np.maximum(var, 1e-20)) * (g1 - g0) / len(eg)
    peaks = np.nonzero((score[1:-1] >= score[:-2])
                       & (score[1:-1] >= score[2:])
                       & (score[1:-1] >= 0.8 * score.max()))[0] + 1
    picked = []
    for i in peaks[np.argsort(-score[peaks])]:
        if all(abs(i - j) > ENVELOPE_HZ for j in picked):
            picked.append(i)
        if len(picked) == CANDIDATES:
            break
    return [int(lags[i]) * (rate // ENVELOPE_HZ) for i in picked]


def check_offset(g, o, rate, lag, end):
    """Mean full-rate match of eight 1 s windows spread over the game."""
    size = round(WINDOW_SECONDS * rate)
    reach = 3 * (rate // ENVELOPE_HZ)
    scores = []
    for pos in np.linspace(0, max(end - size, 0), 8).astype(int):
        w = g[pos:pos + size]
        found = local_lag(w, o, pos, lag, reach) if w.any() else None
        scores.append(found[1] if found else 0.0)
    return float(np.mean(scores))


def find_offset(game, ost, rate, end):
    """OST time minus game time, in samples.

    When a later offset (often the loop's second pass) matches about as
    well as an earlier one, the earliest wins.
    """
    g = mono(game)
    o = mono(ost)
    found = [(lag, check_offset(g, o, rate, lag, end))
             for lag in coarse_offsets(game[:end], ost, rate)]
    best = max(score for _, score in found)
    return min(lag for lag, score in found if score >= best - 0.02)


def local_lag(g, o, pos, lag, reach):
    """Best lag for the window g starting at game sample pos.

    Searches lags lag - reach .. lag + reach in the OST signal o.
    Returns (lag, normalized correlation, fraction), or None if out of
    range. fraction (-0.5 .. 0.5) places the peak between samples.
    """
    lo = pos + lag - reach
    hi = pos + lag + reach + len(g)
    if lo < 0 or hi > len(o):
        return None
    seg = o[lo:hi]
    size = 1 << (len(seg) + len(g)).bit_length()
    c = np.fft.irfft(np.fft.rfft(seg, size) * np.conj(np.fft.rfft(g, size)),
                     size)[:2 * reach + 1]
    e = np.concatenate([[0.0], np.cumsum(seg * seg)])
    energy = e[len(g):len(g) + 2 * reach + 1] - e[:2 * reach + 1]
    norm = np.sqrt(np.maximum(energy, 1e-20) * np.dot(g, g))
    c = c / norm
    k = int(np.argmax(c))
    frac = 0.0
    if 0 < k < len(c) - 1:
        bend = c[k - 1] - 2 * c[k] + c[k + 1]
        if bend < 0:
            frac = float(np.clip(0.5 * (c[k - 1] - c[k + 1]) / bend,
                                 -0.5, 0.5))
    return lag - reach + k, float(c[k]), frac


@dataclasses.dataclass
class Window:
    pos: int
    lag: int
    score: float


def track_lags(game, ost, rate, start_lag, end):
    """Follows the lag along the game's first pass in 1 s windows."""
    g = mono(game)
    o = mono(ost)
    size = round(WINDOW_SECONDS * rate)
    stride = round(STRIDE_SECONDS * rate)
    quiet = 1e-4 * size
    windows = []
    lag = start_lag
    reach = 3 * (rate // ENVELOPE_HZ)
    for pos in range(0, max(end - size, 1), stride):
        w = g[pos:pos + size]
        if np.dot(w, w) < quiet:
            continue
        found = local_lag(w, o, pos, lag, reach)
        if found is None:
            continue
        windows.append(Window(pos, found[0], found[1]))
        if found[1] > 0.5:
            lag = found[0]
            reach = round(TRACK_SECONDS * rate)
    return windows


def lag_near(windows, pos):
    """Median lag of the three good windows nearest to pos."""
    good = [w for w in windows if w.score > 0.5] or windows
    near = sorted(good, key=lambda w: abs(w.pos - pos))[:3]
    return int(np.median([w.lag for w in near]))


def nudge_end(ost, start, end, rate):
    """Moves end by up to 5 ms so the OST after end matches after start.

    The OST plays the loop a second time, so the true loop end is where
    the audio repeats what follows the loop start. Returns (end, match,
    fraction): match is None when the OST has no audio past end to
    compare, and fraction places the exact repeat between samples.
    """
    reach = round(NUDGE_SECONDS * rate)
    size = round(MATCH_SECONDS * rate)
    if start < 0 or end + reach + size > len(ost):
        return end, None, 0.0
    ref = mono(ost[start:start + size])
    found = local_lag(ref, mono(ost), 0, end, reach)
    if found is None:
        return end, None, 0.0
    return found


def fractional_tail(ost, end, frac, rate):
    """The 10 ms before end, eased into a copy delayed by frac samples.

    A loop end can only fall on a whole sample, but the OST's second
    pass may start between two. Shifting the last moments of the tail
    by the fraction makes the sample after the seam land where the
    music goes next. Returns None when there is no room to do it.
    """
    n = round(SEAM_FADE * rate)
    taps = SHIFT_TAPS // 2
    if end - n - taps < 0 or end + taps + 1 > len(ost):
        return None
    base = int(np.floor(frac))
    f = frac - base
    k = np.arange(-taps + 1, taps + 1)
    h = np.sinc(k - f) * np.kaiser(2 * taps, 8.0)
    h /= h.sum()
    idx = (end - n + base + np.arange(n))[:, None] + k
    shifted = np.einsum('ijc,j->ic', ost[idx], h)
    w = (0.5 - 0.5 * np.cos(np.pi * np.arange(1, n + 1) / n))[:, None]
    return (1 - w) * ost[end - n:end] + w * shifted


def seam(x, start, end, rate):
    """How cleanly x loops from end back to start.

    Returns a dict:
      tail: correlation of the 50 ms before end with the 50 ms before
        start. Near 1 when the track repeats into its loop, as most do.
      step: how far the first sample after the seam misses a straight
        line through the two before it, over the typical sample-to-sample
        change nearby. Below 1 is clean; above 3 is a click.
    """
    x = np.asarray(x, np.float64)
    if x.ndim == 1:
        x = x[:, None]
    out = {'tail': None, 'step': None}
    w = round(SEAM_WINDOW * rate)
    if start >= w and end >= w:
        a = x[end - w:end].ravel()
        b = x[start - w:start].ravel()
        den = np.sqrt(np.dot(a, a) * np.dot(b, b))
        out['tail'] = float(np.dot(a, b) / den) if den > 0 else None
    if end >= 64 and start + 64 <= len(x):
        z = np.concatenate([x[end - 64:end], x[start:start + 64]])
        d1 = np.delete(np.diff(z, axis=0), 63, axis=0)
        ref = np.sqrt(np.mean(d1 ** 2))
        miss = z[64] - (2 * z[63] - z[62])
        hit = np.sqrt(np.mean(miss ** 2))
        out['step'] = float(hit / ref) if ref > 0 else 0.0
    return out


@dataclasses.dataclass
class Alignment:
    """Where the game track sits in the OST, and the cut that results.

    offset, ost_start and ost_end are OST sample positions of the game's
    time 0, loop start and loop end. drift is the change in lag from the
    loop start to the loop end, in samples.
    """
    offset: int
    ost_start: int
    ost_end: int
    score: float
    score_low: float
    drift: int
    nudge: int
    match: float
    pcm: np.ndarray
    loop_start: int
    seam: dict
    windows: list


def align(game, ost, rate, loop_start, loop_end, pad=None):
    """Aligns ost to game and cuts it into a looping track.

    Args:
        game: the game's track, ending at its loop end.
        ost: the OST recording at the same rate.
        rate: the sample rate.
        loop_start: game loop start in frames, or -1 for no loop.
        loop_end: game loop end in frames.
        pad: audio to use before the OST starts, if it starts late.
            Silence when None.

    Returns:
        An Alignment.
    """
    coarse = find_offset(game, ost, rate, loop_end)
    windows = track_lags(game, ost, rate, coarse, loop_end)
    if not windows:
        raise ValueError('no overlap between the game track and the file')
    scores = np.array([w.score for w in windows])
    head = lag_near(windows, 0)
    loops = loop_start >= 0
    lag_start = lag_near(windows, loop_start) if loops else head
    lag_end = lag_near(windows, loop_end)
    ost_start = loop_start + lag_start if loops else -1
    ost_end = loop_end + lag_end
    nudged, match, frac = ost_end, None, 0.0
    if loops:
        nudged, match, frac = nudge_end(ost, ost_start, ost_end, rate)
    # A short excerpt can match every window that fits in it.
    if nudged > len(ost) or head < -round(MAX_PAD_SECONDS * rate):
        raise ValueError('recording does not cover the full track')
    ost_end_cut = nudged
    take = np.array(ost[max(head, 0):ost_end_cut])
    tail = fractional_tail(ost, ost_end_cut, frac, rate) if frac else None
    if tail is not None and len(tail) <= len(take):
        take[len(take) - len(tail):] = tail
    if head < 0:
        lead = np.zeros((-head, ost.shape[1]), ost.dtype)
        if pad is not None:
            lead = _match_pad(pad[:-head], game, ost, head)
        take = np.concatenate([lead, take])
    start = ost_start - head if loops else -1
    if loops and not 0 <= start < len(take):
        raise ValueError('loop start outside the recording')
    return Alignment(
        offset=head, ost_start=ost_start, ost_end=ost_end_cut,
        score=float(np.median(scores)),
        score_low=float(np.percentile(scores, 10)),
        drift=lag_end - lag_start, nudge=nudged - ost_end,
        match=match, pcm=take, loop_start=start,
        seam=seam(take, start, len(take), rate) if loops else {},
        windows=windows)


def _match_pad(pad, game, ost, head):
    """Scales the game's opening to the OST's level for padding."""
    n = min(len(game), len(ost) + head) - (-head)
    if n <= 0:
        return pad.astype(ost.dtype)
    g = game[-head:-head + n]
    o = ost[:n]
    gain = np.sqrt(np.mean(o ** 2) / max(np.mean(g ** 2), 1e-20))
    out = pad * gain
    if out.shape[1] != ost.shape[1]:
        out = np.repeat(out.mean(axis=1, keepdims=True), ost.shape[1], 1)
    return out.astype(ost.dtype)
