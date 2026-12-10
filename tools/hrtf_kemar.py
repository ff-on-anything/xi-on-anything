"""Builds dsound_hrtf.h, the head responses for dsound.c's headphone mode.

The source is the MIT Media Lab's KEMAR measurements, "compact" set, by
Bill Gardner and Keith Martin (1994). Their terms: free to use with no
restrictions, provided the authors are cited.

Each response is diffuse-field equalized, so the head adds direction but no
overall tone, made minimum phase and cut to a few taps. The louder ear
averages full gain around the horizon, as in dsound.c's stereo panner. The
delay between the ears is kept apart, as a number, for dsound.c's own delay
line.

Usage: python3 tools/hrtf_kemar.py [--zip compact.zip]
"""

import argparse
import io
import os
import urllib.request
import wave
import zipfile

import numpy as np

URL = 'https://sound.media.mit.edu/resources/KEMAR/compact.zip'
SRC_RATE = 44100
RATE = 48000
TAPS = 32
ELEVS = (-20, 0, 20)
AZ_STEP = 10
ELEV_TEXT = ', '.join(str(e) for e in ELEVS)
NFFT = 512
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__))), 'runtime', 'portable', 'winapi', 'dsound_hrtf.h')


def read_ir(zf, elev, az):
    """The left and right responses for a source at az degrees right."""
    name = f'elev{elev}/H{elev}e{az:03d}a.wav'
    with wave.open(io.BytesIO(zf.read(name))) as w:
        raw = np.frombuffer(w.readframes(w.getnframes()), '<i2')
    ir = raw.reshape(-1, 2).T.astype(np.float64) / 32768.0
    return ir


def direction(zf, elev, az):
    """Left, right for any azimuth: the left side mirrors the right."""
    if az <= 180:
        return read_ir(zf, elev, az)
    left, right = read_ir(zf, elev, 360 - az)
    return np.array([right, left])


def resample(h):
    """44.1 kHz to 48 kHz by zero-padding the spectrum (160/147)."""
    n_in = 147 * 2
    n_out = 160 * 2
    spec = np.fft.rfft(h, n_in)
    out = np.zeros(n_out // 2 + 1, complex)
    out[:len(spec)] = spec
    return np.fft.irfft(out, n_out) * (n_out / n_in)


def lag(a, b):
    """How many samples b trails a, from their low frequencies."""
    up = 8
    n = 4096
    fa = np.fft.rfft(a, n)
    fb = np.fft.rfft(b, n)
    freqs = np.fft.rfftfreq(n, 1.0 / RATE)
    keep = freqs < 1500.0
    cross = np.where(keep, fb * np.conj(fa), 0)
    xc = np.fft.irfft(cross, n * up)
    k = int(np.argmax(xc))
    if k > n * up // 2:
        k -= n * up
    return k / up


def min_phase(mag):
    """A minimum-phase response with this magnitude (NFFT bins, full)."""
    cep = np.fft.ifft(np.log(np.maximum(mag, 1e-6))).real
    fold = np.zeros(NFFT)
    fold[0] = cep[0]
    fold[1:NFFT // 2] = 2.0 * cep[1:NFFT // 2]
    fold[NFFT // 2] = cep[NFFT // 2]
    return np.fft.ifft(np.exp(np.fft.fft(fold))).real


def smooth(power, freqs):
    """A third-octave average of a power spectrum."""
    out = np.empty_like(power)
    for i, f in enumerate(freqs):
        lo, hi = f * 2 ** (-1 / 6), f * 2 ** (1 / 6)
        sel = (freqs >= lo) & (freqs <= hi)
        out[i] = power[sel].mean() if sel.any() else power[i]
    return out


def build(zf):
    """The table: [elev][az][ear][tap] and the delays in 1/16 samples."""
    azs = list(range(0, 360, AZ_STEP))
    irs = np.array([[[resample(e) for e in direction(zf, el, az)]
                     for az in azs] for el in ELEVS])
    spec = np.fft.fft(irs, NFFT)
    freqs = np.abs(np.fft.fftfreq(NFFT, 1.0 / RATE))
    power = (np.abs(spec) ** 2).mean(axis=(0, 1, 2))
    df = np.sqrt(smooth(power, freqs))
    eq = np.clip(df.mean() / df, 10 ** (-12 / 20), 10 ** (12 / 20))
    taper = np.ones(TAPS)
    taper[-8:] = np.cos(np.linspace(0, np.pi / 2, 8)) ** 2
    out = np.zeros(irs.shape[:3] + (TAPS,))
    delay = np.zeros(irs.shape[:3])
    for i in range(len(ELEVS)):
        for j in range(len(azs)):
            d = lag(irs[i, j, 0], irs[i, j, 1])
            delay[i, j, 1 if d > 0 else 0] = abs(d)
            for e in range(2):
                h = min_phase(np.abs(spec[i, j, e]) * eq)
                out[i, j, e] = h[:TAPS] * taper
    # As loud as the stereo panner: its nearer ear at full gain, on average
    # around the horizon.
    louder = (out[ELEVS.index(0)] ** 2).sum(axis=-1).max(axis=-1)
    out /= np.sqrt(louder.mean())
    return out, delay


def write(out, delay):
    """dsound_hrtf.h."""
    scale = np.abs(out).max() / 32767.0
    q = np.round(out / scale).astype(int)
    d = np.round(delay * 16).astype(int)
    lines = [
        '/*',
        ' * Head responses for the headphone mode (dsound_dsp.h), made by',
        ' * tools/hrtf_kemar.py from the MIT Media Lab\'s KEMAR measurements',
        ' * by Bill Gardner and Keith Martin, 1994: "This data is Copyright',
        ' * 1994 by the MIT Media Laboratory. It is provided free with no',
        ' * restrictions on use, provided the authors are cited when the data',
        ' * is used in any research or commercial application."',
        ' *',
        f' * At {RATE} Hz: elevations {ELEV_TEXT}'
        f' degrees, azimuths every {AZ_STEP} degrees',
        ' * clockwise from ahead. Minimum phase; the ears\' delays, in 1/16',
        ' * samples, are apart.',
        ' */',
        '#pragma once',
        '',
        '#include <stdint.h>',
        '',
        f'#define DSP_HRTF_RATE {RATE}',
        f'#define DSP_HRTF_TAPS {TAPS}',
        f'#define DSP_HRTF_ELEVS {len(ELEVS)}',
        f'#define DSP_HRTF_ELEV0 ({ELEVS[0]}.0f)',
        f'#define DSP_HRTF_ELEV_STEP ({ELEVS[1] - ELEVS[0]}.0f)',
        f'#define DSP_HRTF_AZS {360 // AZ_STEP}',
        f'#define DSP_HRTF_SCALE ({scale:.9g}f)',
        '',
        'static const int16_t',
        '\tdsp_hrtf_ir[DSP_HRTF_ELEVS][DSP_HRTF_AZS][2][DSP_HRTF_TAPS] = {',
    ]
    for i in range(q.shape[0]):
        lines.append('\t{')
        for j in range(q.shape[1]):
            lines.append('\t\t{')
            for e in range(2):
                vals = [str(v) for v in q[i, j, e]]
                lines.append('\t\t\t{')
                row = '\t\t\t\t'
                for v in vals:
                    item = v + ','
                    if len(row.expandtabs(8)) + len(item) + 1 > 80:
                        lines.append(row.rstrip())
                        row = '\t\t\t\t'
                    row += item + ' '
                lines.append(row.rstrip())
                lines.append('\t\t\t},')
            lines.append('\t\t},')
        lines.append('\t},')
    lines.append('};')
    lines.append('')
    lines.append('static const uint16_t')
    lines.append('\tdsp_hrtf_delay[DSP_HRTF_ELEVS][DSP_HRTF_AZS][2] = {')
    for i in range(d.shape[0]):
        lines.append('\t{')
        row = '\t\t'
        for j in range(d.shape[1]):
            item = f'{{ {d[i, j, 0]}, {d[i, j, 1]} }},'
            if len(row.expandtabs(8)) + len(item) + 1 > 80:
                lines.append(row.rstrip())
                row = '\t\t'
            row += item + ' '
        lines.append(row.rstrip())
        lines.append('\t},')
    lines.append('};')
    with open(OUT, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')


def main():
    """Fetches the set (or reads --zip) and writes the header."""
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('--zip', help='a local copy of compact.zip')
    a = ap.parse_args()
    if a.zip:
        with open(a.zip, 'rb') as f:
            data = f.read()
    else:
        with urllib.request.urlopen(URL, timeout=60) as r:
            data = r.read()
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        out, delay = build(zf)
    write(out, delay)
    print('wrote', OUT)


if __name__ == '__main__':
    main()
