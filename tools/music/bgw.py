"""Reads, decodes and writes the game's BGMStream music files (.bgw).

A BGMStream is a 0x30-byte header and then the audio. The game stores
music as 4-bit ADPCM (codec 0) or as ATRAC3 frames under an XOR layer
(codec 3). It also plays plain PCM16 (codec 1), which is what music packs
write. ATRAC3 is decoded by ffmpeg. Loop points are in blocks for ADPCM
and in sample frames for everything else.
"""

import dataclasses
import os
import re
import struct
import subprocess
import tempfile

import numpy as np

MAGIC = b'BGMStream'
HEADER_SIZE = 0x30

ADPCM = 0
PCM16 = 1
PCM16_BE = 2
ATRAC3 = 3
CODEC_NAMES = {ADPCM: 'adpcm', PCM16: 'pcm16', PCM16_BE: 'pcm16be',
               ATRAC3: 'atrac3'}

ADPCM_FILTERS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))

# ATRAC3 mode byte -> frame size in bytes and ffmpeg's coding mode
# (0 plain stereo, 1 joint stereo). Mode 0 is checked against real files;
# modes 1 and 2 follow ATRAC3's usual bitrates and are untested.
ATRAC3_MODES = {0: (384, 0), 1: (304, 0), 2: (192, 1)}
ATRAC3_FRAME_SAMPLES = 1024
KEY_WORDS = 100

FOLDER_RE = re.compile(r'^sound(\d*)$')
TRACK_RE = re.compile(r'^music(\d{3,})\.bgw$')


@dataclasses.dataclass
class Header:
    """The fields of a BGMStream header.

    length and loop_start are in the codec's units (see unit_frames).
    loop_start is -1 when the track plays once.
    """
    codec: int
    size: int
    track_id: int
    length: int
    loop_start: int
    rate_a: int
    rate_b: int
    data_offset: int
    volume: int
    bits: int
    channels: int
    block: int

    @property
    def rate(self):
        return (self.rate_a + self.rate_b) & 0x7fffffff

    @property
    def unit_frames(self):
        """Sample frames per length unit: N for ADPCM, else 1."""
        return self.block if self.codec == ADPCM else 1

    @property
    def end_frame(self):
        return self.length * self.unit_frames

    @property
    def loop_frame(self):
        if self.loop_start < 0:
            return -1
        return self.loop_start * self.unit_frames


def parse_header(data):
    """Parses the first 0x30 bytes of a BGMStream. Raises ValueError."""
    if len(data) < HEADER_SIZE or data[:len(MAGIC)] != MAGIC:
        raise ValueError('not a BGMStream file')
    fields = struct.unpack_from('<IIIIiIII', data, 0x0c)
    return Header(*fields, *data[0x2c:0x30])


def pack_header(h):
    out = bytearray(HEADER_SIZE)
    out[:len(MAGIC)] = MAGIC
    struct.pack_into('<IIIIiIII', out, 0x0c, h.codec, h.size, h.track_id,
                     h.length, h.loop_start, h.rate_a, h.rate_b,
                     h.data_offset)
    out[0x2c:0x30] = bytes((h.volume, h.bits, h.channels, h.block))
    return bytes(out)


@dataclasses.dataclass
class Track:
    """A music file in the install, and where it sits."""
    track_id: int
    folder: str
    path: str
    header: Header
    active: bool = True


def folder_order(name):
    """Sort key for sound folders: sound, sound2, sound3, ..."""
    m = FOLDER_RE.match(name)
    return int(m.group(1) or 1) if m else 1 << 30


def scan(game):
    """Lists the music files of an install in the game's search order.

    The game takes a track id from the first sound folder that has it.
    Later copies of the same id are returned with active=False.
    """
    folders = sorted((d for d in os.listdir(game) if FOLDER_RE.match(d)),
                     key=folder_order)
    tracks = []
    seen = set()
    for folder in folders:
        data_dir = os.path.join(game, folder, 'win', 'music', 'data')
        if not os.path.isdir(data_dir):
            continue
        for name in sorted(os.listdir(data_dir)):
            m = TRACK_RE.match(name)
            if not m:
                continue
            path = os.path.join(data_dir, name)
            with open(path, 'rb') as f:
                header = parse_header(f.read(HEADER_SIZE))
            tid = int(m.group(1))
            tracks.append(Track(tid, folder, path, header, tid not in seen))
            seen.add(tid)
    return tracks


def find(game, track_id):
    for t in scan(game):
        if t.track_id == track_id and t.active:
            return t
    raise KeyError(f'music{track_id:03d}.bgw is not in the install')


def adpcm_units(raw, channels, block):
    """Splits ADPCM data into whole block-sets.

    Returns (headers, nibbles): uint8 arrays shaped (sets, channels) and
    (sets, channels, block), nibbles in play order.
    """
    size = block // 2 + 1
    sets = len(raw) // (size * channels)
    a = np.frombuffer(raw, np.uint8, sets * size * channels)
    a = a.reshape(sets, channels, size)
    nib = np.empty((sets, channels, block), np.uint8)
    nib[:, :, 0::2] = a[:, :, 1:] & 15
    nib[:, :, 1::2] = a[:, :, 1:] >> 4
    return a[:, :, 0], nib


def adpcm_steps(raw, channels, block):
    """Quantizer step of every block, shaped (sets, channels).

    A nibble of 1 decodes to 4096 >> shift, so this is the residual's
    step size in int16 units. The cleanup uses it as a noise model.
    """
    hdr, _ = adpcm_units(raw, channels, block)
    return 4096.0 / (1 << (hdr & 15).astype(np.int32))


def _adpcm_channel(x, c0, c1, block):
    """Runs the predictor over one channel. Returns a list of ints."""
    out = [0] * len(x)
    s1 = s2 = 0
    i = 0
    for a, b in zip(c0, c1):
        if a == 0 and b == 0:
            out[i:i + block] = x[i:i + block]
            s1, s2 = out[i + block - 1], out[i + block - 2]
            i += block
            continue
        for v in x[i:i + block]:
            s = ((a * s1 + b * s2) >> 6) + v
            out[i] = s
            s2 = s1
            s1 = s
            i += 1
    return out


def decode_adpcm(raw, channels, block):
    """Decodes ADPCM block-sets to int16 frames shaped (n, channels)."""
    hdr, nib = adpcm_units(raw, channels, block)
    shift = (hdr & 15).astype(np.int32)
    filt = np.minimum(hdr >> 4, len(ADPCM_FILTERS) - 1)
    coef = np.array(ADPCM_FILTERS, np.int64)
    x = nib.astype(np.int32) << 12
    x = ((x + 0x8000) & 0xffff) - 0x8000
    x >>= shift[:, :, None]
    sets = len(hdr)
    pcm = np.empty((sets * block, channels), np.int16)
    for ch in range(channels):
        out = _adpcm_channel(x[:, ch, :].ravel().tolist(),
                             coef[filt[:, ch], 0].tolist(),
                             coef[filt[:, ch], 1].tolist(), block)
        wide = np.array(out, np.int64)
        pcm[:, ch] = (((wide + 0x8000) & 0xffff) - 0x8000).astype(np.int16)
    return pcm


def atrac3_keystream(seed):
    """The 400-byte XOR key applied to the start of every ATRAC3 frame."""
    def rotl(v, r):
        return ((v << r) | (v >> (32 - r))) & 0xffffffff
    k = [rotl(seed, 11)]
    for _ in range(KEY_WORDS - 1):
        k.append((k[-1] + rotl(k[-1], 3)) & 0xffffffff)
    return struct.pack(f'<{KEY_WORDS}I', *k)


def atrac3_frames(raw, seed, frame_size):
    """Undoes the XOR layer. Returns frames shaped (n, frame_size)."""
    key = np.frombuffer(atrac3_keystream(seed), np.uint8)[:frame_size]
    n = len(raw) // frame_size
    frames = np.frombuffer(raw, np.uint8, n * frame_size)
    return frames.reshape(n, frame_size) ^ key


def atrac3_wav(frames, rate, channels, coding_mode):
    """Wraps raw ATRAC3 frames in a RIFF WAVE that ffmpeg reads."""
    align = frames.shape[1]
    extra = struct.pack('<HIHHHH', 1, ATRAC3_FRAME_SAMPLES * channels,
                        coding_mode, coding_mode, 1, 0)
    fmt = struct.pack('<HHIIHHH', 0x270, channels, rate,
                      rate * align // ATRAC3_FRAME_SAMPLES, align, 0,
                      len(extra)) + extra
    body = frames.tobytes()
    return b''.join((b'RIFF', struct.pack('<I', 20 + len(fmt) + len(body)),
                     b'WAVE', b'fmt ', struct.pack('<I', len(fmt)), fmt,
                     b'data', struct.pack('<I', len(body)), body))


def decode_atrac3(raw, header):
    if header.block not in ATRAC3_MODES or header.channels != 2:
        raise ValueError(f'unsupported ATRAC3 mode {header.block} '
                         f'with {header.channels} channels')
    frame_size, coding = ATRAC3_MODES[header.block]
    frames = atrac3_frames(raw, header.rate_b, frame_size)
    wav = atrac3_wav(frames, header.rate, header.channels, coding)
    proc = subprocess.run(
        ['ffmpeg', '-v', 'error', '-i', 'pipe:0', '-f', 's16le', '-'],
        input=wav, capture_output=True, check=True)
    pcm = np.frombuffer(proc.stdout, np.int16).reshape(-1, header.channels)
    # Tracks that play once end in a few frames that are not valid ATRAC3.
    # The music has faded out by then, so they decode as silence.
    short = header.end_frame - len(pcm)
    if short > 0:
        pcm = np.concatenate([pcm, np.zeros((short, header.channels),
                                            np.int16)])
    return pcm


def decode(path):
    """Decodes a .bgw to (header, int16 frames shaped (n, channels)).

    The result stops at the loop end. Playing it, then looping back to
    header.loop_frame forever, is what the game does.
    """
    with open(path, 'rb') as f:
        data = f.read()
    h = parse_header(data)
    raw = data[h.data_offset:]
    if h.codec == ADPCM:
        pcm = decode_adpcm(raw, h.channels, h.block)
    elif h.codec == PCM16:
        pcm = np.frombuffer(raw, '<i2', len(raw) // 2 // h.channels
                            * h.channels).reshape(-1, h.channels)
    elif h.codec == PCM16_BE:
        pcm = np.frombuffer(raw, '>i2', len(raw) // 2 // h.channels
                            * h.channels).reshape(-1, h.channels)
        pcm = pcm.astype(np.int16)
    elif h.codec == ATRAC3:
        pcm = decode_atrac3(raw, h)
    else:
        raise ValueError(f'unknown codec {h.codec}')
    return h, pcm[:h.end_frame]


def write_pcm(path, pcm, rate, loop_start, track_id, volume):
    """Writes int16 frames as a PCM16 BGMStream.

    pcm ends at the loop end. loop_start is a frame index or -1.
    """
    if len(pcm) == 0 or not -1 <= loop_start < len(pcm):
        raise ValueError('invalid track length or loop start')
    pcm = np.ascontiguousarray(pcm, '<i2')
    if pcm.ndim == 1:
        pcm = pcm[:, None]
    body = pcm.tobytes()
    h = Header(codec=PCM16, size=HEADER_SIZE + len(body), track_id=track_id,
               length=len(pcm), loop_start=loop_start, rate_a=rate,
               rate_b=0, data_offset=HEADER_SIZE, volume=volume, bits=16,
               channels=pcm.shape[1], block=1)
    folder = os.path.dirname(path) or '.'
    os.makedirs(folder, exist_ok=True)
    tmp = tempfile.NamedTemporaryFile(dir=folder, delete=False)
    try:
        with tmp:
            tmp.write(pack_header(h))
            tmp.write(body)
        os.replace(tmp.name, path)
    finally:
        if os.path.exists(tmp.name):
            os.unlink(tmp.name)
    return h
