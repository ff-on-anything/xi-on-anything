"""A song for the 3DS client's music, in the game's own music format.

  py -3.12 tools/theme3ds.py <song.mp3> --out <file.bgw> [--number N]
                             [--ffmpeg <ffmpeg.exe>]

The 3DS plays the game's music files (tools/audio3ds.py, and
platforms/3ds/audio.c decodes them). This writes another song in that
form, such as XI: Forever Offline's theme from its kit's assets/press,
so the 3DS can play it on the sign-in pages. ffmpeg decodes the song:
the one on PATH, or the one --ffmpeg names. numpy picks each frame's
filter.

The file is "BGMStream", its head (see tools/audio3ds.py), then ADPCM
frames of 16 samples: for each frame, each channel's in turn, a byte of
filter (high nibble) and shift (low), then 8 bytes of 4-bit samples, low
nibble first. A sample is the nibble times 2^(12 - shift), plus the
filter's guess from the two samples before it. The song loops from its
start.

Made from a song on this PC. It stays on this PC and its card.
"""
import argparse
import shutil
import struct
import subprocess
import sys

RATE = 32000  # the 3DS mixes at about 32.7 kHz: more is not heard
SAMPLES = 16  # a frame's, a channel
FRAME = 1 + SAMPLES // 2  # a frame's bytes, a channel
HEAD = 0x30
# the filters' weights for the last sample and the one before, in 64ths,
# as the console's decoder has them
WEIGHTS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))


def decode(song, ffmpeg):
    """The song as 16-bit stereo samples at RATE, from ffmpeg."""
    out = subprocess.run([ffmpeg, '-v', 'error', '-i', song, '-vn', '-f',
                          's16le', '-ac', '2', '-ar', str(RATE), '-'],
                         capture_output=True, check=False)
    if out.returncode:
        why = out.stderr.decode(errors='replace').strip()
        sys.exit(f'ffmpeg could not read {song}: {why}')
    return out.stdout


def choose(x, np):
    """Each frame's filter and shift, from the song's own samples: the
    filter that guesses them best, and the finest step its misses fit."""
    prev = np.concatenate(([0.0, 0.0], x))
    worst = []
    for a, b in WEIGHTS:
        miss = x - (a * prev[1:-1] + b * prev[:-2]) / 64.0
        worst.append(np.abs(miss).reshape(-1, SAMPLES).max(axis=1))
    worst = np.array(worst)
    filters = worst.argmin(axis=0)
    most = worst.min(axis=0)
    # the step 2^k with 7 steps reaching the largest miss
    k = np.ceil(np.log2(np.maximum(most, 1.0) / 7.0)).clip(0, 12)
    return filters.astype(int).tolist(), (12 - k).astype(int).tolist()


def encode(x, filters, shifts):
    """One channel's frames, each made against the decoder's own last
    samples, so the console's rebuilt song is the one meant."""
    out = bytearray()
    h1 = h2 = 0
    for f, (filt, shift) in enumerate(zip(filters, shifts)):
        a, b = WEIGHTS[filt]
        step = 1 << (12 - shift)
        nibbles = []
        for s in x[f * SAMPLES:(f + 1) * SAMPLES]:
            guess = (a * h1 + b * h2) >> 6
            n = max(-8, min(7, round((s - guess) / step)))
            while not -32768 <= guess + n * step <= 32767:
                n -= 1 if n > 0 else -1
            h2, h1 = h1, guess + n * step
            nibbles.append(n & 15)
        out.append(filt << 4 | shift)
        out.extend(nibbles[i] | nibbles[i + 1] << 4
                   for i in range(0, SAMPLES, 2))
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('song')
    ap.add_argument('--out', required=True)
    ap.add_argument('--number', type=int, default=900,
                    help='the music number written in the file')
    ap.add_argument('--ffmpeg', help='ffmpeg, when it is not on PATH')
    args = ap.parse_args()
    ffmpeg = args.ffmpeg or shutil.which('ffmpeg')
    if not ffmpeg:
        sys.exit('Needs ffmpeg, on PATH or given with --ffmpeg.')
    try:
        import numpy as np  # pylint: disable=import-outside-toplevel
    except ImportError:
        sys.exit(f'Needs numpy: {sys.executable} -m pip install numpy')
    pcm = np.frombuffer(decode(args.song, ffmpeg), dtype='<i2')
    frames = -(-len(pcm) // 2 // SAMPLES)
    pcm = np.concatenate((pcm, np.zeros(frames * SAMPLES * 2 - len(pcm),
                                        dtype='<i2')))
    channels = []
    for c in range(2):
        x = pcm[c::2].astype(float)
        filters, shifts = choose(x, np)
        data = encode(pcm[c::2].tolist(), filters, shifts)
        channels.append([data[i:i + FRAME]
                         for i in range(0, len(data), FRAME)])
    data = b''.join(a + b for a, b in zip(*channels))
    head = bytearray(b'BGMStream' + bytes(7))
    head += struct.pack('<7I', HEAD + len(data), args.number, frames, 0,
                        RATE, 0, HEAD)
    head += bytes((127, 16, 2, SAMPLES))
    with open(args.out, 'wb') as f:
        f.write(head + data)
    print(f'{args.out}: {frames * SAMPLES / RATE:.0f} s, '
          f'{(HEAD + len(data)) >> 10} KB')


if __name__ == '__main__':
    main()
