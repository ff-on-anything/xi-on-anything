"""Audio file input and output for the music tools.

Writes 16-bit WAV files that carry loop points, and reads any format
ffmpeg reads. Loop points travel in two WAV chunks: `cue ` (first point
is the loop start, second is the loop end) and `smpl` (one loop, whose
end is the last sample played, so loop end - 1). FLAC and Ogg files may
carry LOOPSTART with LOOPEND or LOOPLENGTH tags instead.

Samples are float32 in [-1, 1), shaped (frames, channels).
"""

import json
import shutil
import struct
import subprocess

import numpy as np


def has_ffmpeg():
    return shutil.which('ffmpeg') is not None


def _soxr_available():
    proc = subprocess.run(['ffmpeg', '-hide_banner', '-buildconf'],
                          capture_output=True, text=True, check=False)
    return '--enable-libsoxr' in proc.stdout


_SOXR = None


def resampler_filter():
    """The ffmpeg filter used for every sample rate change."""
    global _SOXR  # pylint: disable=global-statement
    if _SOXR is None:
        _SOXR = _soxr_available()
    if _SOXR:
        return 'aresample=resampler=soxr:precision=28'
    return 'aresample=filter_size=64:phase_shift=10:cutoff=0.97'


def to_float(pcm):
    return np.asarray(pcm, np.float32) / 32768.0


def to_int16(x):
    """Rounds float samples to int16, clipping at full scale."""
    y = np.round(np.asarray(x, np.float64) * 32768.0)
    return np.clip(y, -32768, 32767).astype(np.int16)


def _chunk(cid, body):
    pad = b'\0' if len(body) & 1 else b''
    return cid + struct.pack('<I', len(body)) + body + pad


def wav_bytes(pcm, rate, loop=None):
    """A 16-bit WAV file. loop is (start, end) in frames or None."""
    pcm = np.ascontiguousarray(pcm, '<i2')
    if pcm.ndim == 1:
        pcm = pcm[:, None]
    ch = pcm.shape[1]
    fmt = struct.pack('<HHIIHH', 1, ch, rate, rate * ch * 2, ch * 2, 16)
    chunks = [_chunk(b'fmt ', fmt), _chunk(b'data', pcm.tobytes())]
    if loop is not None:
        start, end = loop
        cue = struct.pack('<I', 2)
        for i, pos in enumerate((start, end)):
            cue += struct.pack('<II4sIII', i + 1, pos, b'data', 0, 0, pos)
        chunks.append(_chunk(b'cue ', cue))
        smpl = struct.pack('<9I', 0, 0, round(1e9 / rate), 60, 0, 0, 0, 1,
                           0)
        smpl += struct.pack('<6I', 1, 0, start, end - 1, 0, 0)
        chunks.append(_chunk(b'smpl', smpl))
    body = b'WAVE' + b''.join(chunks)
    return b'RIFF' + struct.pack('<I', len(body)) + body


def write_wav(path, pcm, rate, loop=None):
    with open(path, 'wb') as f:
        f.write(wav_bytes(pcm, rate, loop))


def wav_chunks(data):
    """Maps chunk id to body for the chunks of a RIFF WAVE file."""
    if data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        return {}
    chunks = {}
    pos = 12
    while pos + 8 <= len(data):
        cid, size = struct.unpack_from('<4sI', data, pos)
        chunks.setdefault(cid, data[pos + 8:pos + 8 + size])
        pos += 8 + size + (size & 1)
    return chunks


def wav_loop(data):
    """The (start, end) loop of a WAV file's bytes, or None.

    smpl wins over cue. end is exclusive.
    """
    chunks = wav_chunks(data)
    smpl = chunks.get(b'smpl', b'')
    if len(smpl) >= 36 + 24 and struct.unpack_from('<I', smpl, 28)[0]:
        start, end = struct.unpack_from('<II', smpl, 36 + 8)
        return start, end + 1
    cue = chunks.get(b'cue ', b'')
    if len(cue) >= 4:
        n = struct.unpack_from('<I', cue)[0]
        pts = sorted(struct.unpack_from('<I', cue, 4 + 24 * i + 20)[0]
                     for i in range(min(n, (len(cue) - 4) // 24)))
        if len(pts) >= 2:
            return pts[0], pts[1]
    return None


def probe(path):
    """Returns (rate, channels, tags) of the first audio stream."""
    proc = subprocess.run(
        ['ffprobe', '-v', 'error', '-select_streams', 'a:0',
         '-show_entries', 'stream=sample_rate,channels:format_tags:'
         'stream_tags', '-of', 'json', path],
        capture_output=True, text=True, check=True)
    info = json.loads(proc.stdout)
    if not info.get('streams'):
        raise ValueError(f'{path}: no audio stream')
    stream = info['streams'][0]
    tags = {}
    for src in (info.get('format', {}).get('tags', {}),
                stream.get('tags', {})):
        tags.update({k.upper(): v for k, v in src.items()})
    return int(stream['sample_rate']), int(stream['channels']), tags


def tag_loop(tags):
    """Loop (start, end) from LOOPSTART/LOOPEND/LOOPLENGTH tags, or None."""
    if not any(k in tags for k in ('LOOPSTART', 'LOOPEND', 'LOOPLENGTH')):
        return None
    try:
        start = int(tags['LOOPSTART'])
        if 'LOOPEND' in tags:
            return start, int(tags['LOOPEND'])
        return start, start + int(tags['LOOPLENGTH'])
    except (KeyError, ValueError) as exc:
        raise ValueError('invalid loop tags') from exc


def read(path, rate=None, channels=None):
    """Decodes any audio file with ffmpeg.

    Args:
        path: the file.
        rate: resample to this rate (soxr when ffmpeg has it).
        channels: mix to this many channels.

    Returns:
        (samples, rate, loop). loop is the file's own (start, end) at the
        returned rate, or None.
    """
    src_rate, src_ch, tags = probe(path)
    loop = tag_loop(tags)
    if path.lower().endswith('.wav'):
        with open(path, 'rb') as f:
            loop = wav_loop(f.read()) or loop
    out_rate = rate or src_rate
    out_ch = channels or min(src_ch, 2)
    cmd = ['ffmpeg', '-v', 'error', '-i', path, '-map', '0:a:0']
    if out_rate != src_rate:
        cmd += ['-af', resampler_filter()]
    cmd += ['-ar', str(out_rate), '-ac', str(out_ch), '-f', 'f32le', '-']
    proc = subprocess.run(cmd, capture_output=True, check=True)
    x = np.frombuffer(proc.stdout, '<f4').reshape(-1, out_ch)
    if loop and out_rate != src_rate:
        loop = tuple(round(p * out_rate / src_rate) for p in loop)
    return x, out_rate, loop


def resample(x, src, dst):
    """Resamples float frames through ffmpeg's resampler."""
    if src == dst:
        return x
    ch = x.shape[1]
    proc = subprocess.run(
        ['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(src), '-ac',
         str(ch), '-i', '-', '-af', resampler_filter(), '-ar', str(dst),
         '-f', 'f32le', '-'],
        input=np.ascontiguousarray(x, '<f4').tobytes(), capture_output=True,
        check=True)
    return np.frombuffer(proc.stdout, '<f4').reshape(-1, ch)
