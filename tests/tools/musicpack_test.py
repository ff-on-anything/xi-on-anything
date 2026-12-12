"""Tests the music pack tools in tools/music/.

Needs no game files. The alignment and file-reading tests need ffmpeg
and are skipped without it.

  python3 tests/tools/musicpack_test.py [-v]
"""

import contextlib
import io
import math
import os
import struct
import sys
import tempfile
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__)))), 'tools', 'music'))
# pylint: disable=wrong-import-position
import align  # noqa: E402
import audio  # noqa: E402
import bgw  # noqa: E402
import clean  # noqa: E402
import loudness  # noqa: E402
import musicpack  # noqa: E402

needs_ffmpeg = unittest.skipUnless(audio.has_ffmpeg(), 'needs ffmpeg')


def music(seconds, rate, seed):
    """A made-up piece: plucked notes with panning and noise hits."""
    rng = np.random.default_rng(seed)
    n = int(seconds * rate)
    x = np.zeros((n, 2))
    beat = 0.25
    for k in range(int(seconds / beat)):
        s = int(k * beat * rate)
        t = np.arange(min(int(rate * beat * rng.integers(1, 4)), n - s))
        t = t / rate
        f = 110 * 2 ** (rng.integers(0, 36) / 12)
        note = np.exp(-t * rng.uniform(2, 8)) * (
            np.sin(2 * np.pi * f * t) + 0.3 * np.sin(4 * np.pi * f * t))
        pan = rng.uniform(0.2, 0.8)
        x[s:s + len(t), 0] += 0.15 * note * pan
        x[s:s + len(t), 1] += 0.15 * note * (1 - pan)
        if k % 2 == 0:
            m = min(int(0.05 * rate), n - s)
            hit = np.exp(-np.arange(m) / rate * 60)[:, None]
            x[s:s + m] += 0.1 * rng.standard_normal((m, 2)) * hit
    return x


class Adpcm(unittest.TestCase):
    """Worked by hand from the format: x = int16(n << 12) >> shift and
    s = ((c0 * s1 + c1 * s2) >> 6) + x."""

    def test_mono_blocks(self):
        raw = bytes([
            0x00, 0x21, 0xf7,  # filter 0, shift 0: s = x
            0x12, 0x10, 0x08,  # filter 1 (60, 0), shift 2
            0x40, 0x77, 0x00,  # filter 4 (122, -60), shift 0
        ])
        pcm = bgw.decode_adpcm(raw, 1, 4)
        want = [
            4096, 8192, 28672, -4096,
            # (60 * -4096) >> 6 = -3840; then -3600 + 1024;
            # then -2415 - 8192; then floor(-9944.06)
            -3840, -2576, -10607, -9945,
            # (122 * -9945 - 60 * -10607) >> 6 = -9014, + 28672.
            # 46796 + 28672 = 75468 wraps to 9932; the state keeps 75468,
            # so the next two are 125431 and 168351, wrapped.
            19658, 9932, -5641, -28257,
        ]
        self.assertEqual(pcm[:, 0].tolist(), want)

    def test_stereo_interleave(self):
        raw = bytes([0x00, 0x01, 0x00, 0x00, 0x00, 0x02,
                     0x00, 0x00, 0x03, 0x00, 0x00, 0x04])
        pcm = bgw.decode_adpcm(raw, 2, 4)
        self.assertEqual(pcm.shape, (8, 2))
        self.assertEqual(pcm[:, 0].tolist(),
                         [4096, 0, 0, 0, 0, 0, 12288, 0])
        self.assertEqual(pcm[:, 1].tolist(),
                         [0, 0, 8192, 0, 0, 0, 16384, 0])

    def test_steps(self):
        steps = bgw.adpcm_steps(bytes([0x03, 0, 0x1c, 0]), 1, 2)
        self.assertEqual(steps[:, 0].tolist(), [512.0, 1.0])


class Atrac3Key(unittest.TestCase):
    """The XOR key that hides ATRAC3 frames."""

    def test_keystream(self):
        key = bgw.atrac3_keystream(1)
        words = struct.unpack('<100I', key)
        self.assertEqual(len(key), 400)
        # rotl(1, 11), then k + rotl(k, 3)
        self.assertEqual(words[:3], (0x800, 0x4800, 0x28800))

    def test_rotation_wraps(self):
        words = struct.unpack('<2I', bgw.atrac3_keystream(0x80000001)[:8])
        self.assertEqual(words, (0xc00, (0xc00 + 0x6000) & 0xffffffff))

    def test_xor_undone_per_frame(self):
        key = np.frombuffer(bgw.atrac3_keystream(1234), np.uint8)
        plain = np.arange(2 * 384, dtype=np.uint32).astype(np.uint8)
        enc = plain.reshape(2, 384) ^ key[:384]
        out = bgw.atrac3_frames(enc.tobytes(), 1234, 384)
        self.assertEqual(out.tobytes(), plain.tobytes())


class Header(unittest.TestCase):
    """BGMStream headers and PCM16 files."""

    def test_bad_loop(self):
        pcm = np.zeros(100, np.int16)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'music123.bgw')
            for start in (-2, 100, 101):
                with self.assertRaises(ValueError):
                    bgw.write_pcm(path, pcm, 44100, start, 123, 90)
            self.assertFalse(os.path.exists(path))

    def test_failed_replace_keeps_previous_pack(self):
        pcm = np.zeros(100, np.int16)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'music123.bgw')
            bgw.write_pcm(path, pcm, 44100, 20, 123, 90)
            with mock.patch('os.replace', side_effect=OSError):
                with self.assertRaises(OSError):
                    bgw.write_pcm(path, pcm, 44100, 30, 123, 90)
            self.assertEqual(os.listdir(d), ['music123.bgw'])
            self.assertEqual(bgw.decode(path)[0].loop_frame, 20)

    def test_round_trip(self):
        h = bgw.Header(codec=0, size=1234, track_id=101, length=500,
                       loop_start=-1, rate_a=0x12345678,
                       rate_b=(44100 - 0x12345678) & 0xffffffff,
                       data_offset=0x30, volume=90, bits=16, channels=2,
                       block=16)
        data = bgw.pack_header(h)
        self.assertEqual(len(data), 0x30)
        self.assertEqual(data[:10], b'BGMStream\0')
        back = bgw.parse_header(data)
        self.assertEqual(back, h)
        self.assertEqual(back.rate, 44100)
        self.assertEqual(back.end_frame, 8000)
        self.assertEqual(back.loop_frame, -1)

    def test_pcm_file(self):
        pcm = (np.arange(200).reshape(100, 2) * 100).astype(np.int16)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'sub', 'music123.bgw')
            bgw.write_pcm(path, pcm, 48000, 40, 123, 77)
            h, back = bgw.decode(path)
            self.assertEqual(os.path.getsize(path), h.size)
        self.assertEqual((h.codec, h.track_id, h.rate, h.volume),
                         (bgw.PCM16, 123, 48000, 77))
        self.assertEqual((h.loop_frame, h.end_frame, h.block), (40, 100, 1))
        np.testing.assert_array_equal(back, pcm)


class WavLoops(unittest.TestCase):
    """Loop points in WAV cue and smpl chunks."""

    def test_loop_tags(self):
        self.assertIsNone(audio.tag_loop({}))
        self.assertEqual(audio.tag_loop({'LOOPSTART': '10',
                                         'LOOPLENGTH': '20'}), (10, 30))
        for tags in ({'LOOPEND': '100'}, {'LOOPSTART': '10', 'LOOPEND': 'x'}):
            with self.assertRaisesRegex(ValueError, 'invalid loop tags'):
                audio.tag_loop(tags)

    def test_cue_and_smpl(self):
        pcm = np.zeros((1000, 2), np.int16)
        data = audio.wav_bytes(pcm, 44100, (100, 900))
        chunks = audio.wav_chunks(data)
        self.assertIn(b'cue ', chunks)
        self.assertIn(b'smpl', chunks)
        self.assertEqual(audio.wav_loop(data), (100, 900))
        cue = struct.unpack_from('<I', chunks[b'cue '], 4 + 20)[0]
        self.assertEqual(cue, 100)

    def test_cue_only(self):
        pcm = np.zeros((1000, 1), np.int16)
        data = audio.wav_bytes(pcm, 44100, (10, 500))
        chunks = audio.wav_chunks(data)
        body = b'WAVE' + b''.join(
            audio._chunk(k, v)  # pylint: disable=protected-access
            for k, v in chunks.items() if k != b'smpl')
        data = b'RIFF' + struct.pack('<I', len(body)) + body
        self.assertEqual(audio.wav_loop(data), (10, 500))

    def test_no_loop(self):
        data = audio.wav_bytes(np.zeros(10, np.int16), 8000)
        self.assertIsNone(audio.wav_loop(data))

    @needs_ffmpeg
    def test_read_keeps_loop(self):
        pcm = (np.sin(np.arange(4800) / 7) * 9000).astype(np.int16)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'music001.wav')
            audio.write_wav(path, pcm, 48000, (480, 4800))
            x, rate, loop = audio.read(path)
            self.assertEqual((rate, loop, x.shape), (48000, (480, 4800),
                                                      (4800, 1)))
            _, rate, loop = audio.read(path, rate=24000)
            self.assertEqual((rate, loop), (24000, (240, 2400)))


class Loudness(unittest.TestCase):
    """BS.1770 loudness and true peak."""

    def test_coefficients_at_48k(self):
        (b1, a1), (b2, a2) = loudness.k_filter(48000)
        np.testing.assert_allclose(
            b1, [1.53512485958697, -2.69169618940638, 1.19839281085285])
        np.testing.assert_allclose(
            a1, [1, -1.69065929318241, 0.73248077421585])
        np.testing.assert_allclose(b2, [1, -2, 1])
        np.testing.assert_allclose(a2, [1, -1.99004745483398,
                                        0.99007225036621])

    def test_sine(self):
        # BS.1770: a 0 dBFS 997 Hz sine in one channel reads -3.01 LKFS.
        for rate in (44100, 48000):
            t = np.arange(rate * 10) / rate
            s = 0.1 * np.sin(2 * np.pi * 997 * t)
            one = loudness.integrated(s[:, None], rate)
            two = loudness.integrated(np.stack([s, s], 1), rate)
            self.assertAlmostEqual(one, -23.0, delta=0.05)
            self.assertAlmostEqual(two, -20.0, delta=0.05)

    def test_gate_ignores_silence(self):
        rate = 48000
        t = np.arange(rate * 5) / rate
        s = 0.1 * np.sin(2 * np.pi * 997 * t)
        x = np.concatenate([s, np.zeros(rate * 20)])[:, None]
        # Blocks that straddle the end of the tone pass the gate and pull
        # the level down a little.
        self.assertAlmostEqual(loudness.integrated(x, rate), -23.0,
                               delta=0.2)

    def test_true_peak(self):
        n = np.arange(48000)
        x = np.sin(np.pi / 2 * n + np.pi / 4)[:, None]
        self.assertAlmostEqual(np.abs(x).max(), math.sqrt(0.5))
        self.assertAlmostEqual(loudness.true_peak(x), 0.0, delta=0.3)

    def test_gain_limited_by_peak(self):
        rate = 48000
        t = np.arange(rate * 5) / rate
        x = (0.5 * np.sin(2 * np.pi * 997 * t))[:, None]
        gain, lufs, limited = loudness.plan_gain(x, rate, 0.0)
        self.assertTrue(limited)
        self.assertAlmostEqual(lufs, -9.0, delta=0.1)
        self.assertAlmostEqual(gain, -1 - 20 * math.log10(0.5), delta=0.1)
        gain, _, limited = loudness.plan_gain(x, rate, -20.0)
        self.assertFalse(limited)
        self.assertAlmostEqual(gain, -11.0, delta=0.1)

    def test_hot_track_not_turned_down(self):
        rate = 48000
        t = np.arange(rate * 5) / rate
        x = (0.99 * np.sin(2 * np.pi * 997 * t))[:, None]
        gain, lufs, limited = loudness.plan_gain(x, rate, -2.0)
        self.assertAlmostEqual(lufs, -3.1, delta=0.1)
        self.assertEqual((gain, limited), (0.0, True))


class Seam(unittest.TestCase):
    """The loop seam check."""

    def test_clean_loop(self):
        rate = 48000
        x = np.sin(2 * np.pi * 480 * np.arange(rate) / rate)[:, None]
        s = align.seam(x, 9600, 48000, rate)
        self.assertGreater(s['tail'], 0.999)
        self.assertLess(s['step'], 0.1)

    def test_click(self):
        rate = 48000
        x = np.sin(2 * np.pi * 480 * np.arange(rate) / rate)[:, None]
        s = align.seam(x, 9625, 48000, rate)
        self.assertGreater(s['step'], 3)


@needs_ffmpeg
class Alignment(unittest.TestCase):
    """A fake OST: 0.3 s of silence, the intro, the loop twice and a fade,
    at a different gain, stored at 44.1 kHz against a 48 kHz game track."""

    rate = 48000

    def setUp(self):
        r = self.rate
        intro = music(3, r, 1)
        body = music(12, r, 2)
        self.game = np.concatenate([intro, body])
        self.start = len(intro)
        self.end = len(self.game)
        fade = body[:5 * r] * np.linspace(1, 0, 5 * r)[:, None]
        ost = np.concatenate([np.zeros((int(0.3 * r), 2)), intro, body,
                              body, fade]) * 0.6
        stored = audio.resample(ost.astype(np.float32), r, 44100)
        self.ost = audio.resample(stored, 44100, r).astype(np.float64)

    def test_loop_points(self):
        a = align.align(self.game, self.ost, self.rate, self.start,
                        self.end)
        ms = self.rate // 1000
        lead = int(0.3 * self.rate)
        self.assertLessEqual(abs(a.offset - lead), ms)
        self.assertLessEqual(abs(a.ost_start - (lead + self.start)), ms)
        self.assertLessEqual(abs(a.ost_end - (lead + self.end)), ms)
        self.assertLessEqual(abs(a.loop_start - self.start), ms)
        self.assertLessEqual(abs(len(a.pcm) - self.end), ms)
        self.assertGreater(a.score, 0.95)
        self.assertLessEqual(abs(a.drift), 2)
        self.assertLess(a.seam['step'], 3)

    def test_late_start_is_padded(self):
        cut = int(0.5 * self.rate)
        ost = self.ost[int(0.3 * self.rate) + cut:]
        a = align.align(self.game, ost, self.rate, self.start, self.end,
                        pad=self.game)
        self.assertLessEqual(abs(a.offset + cut), self.rate // 1000)
        self.assertLessEqual(abs(len(a.pcm) - self.end), self.rate // 1000)
        self.assertGreater(np.abs(a.pcm[:cut]).max(), 0.01)

    def test_other_music_scores_low(self):
        other = music(40, self.rate, 7)
        a = align.align(self.game, other, self.rate, self.start, self.end)
        self.assertLess(a.score, align.MIN_SCORE)

    def test_matching_excerpt(self):
        for clip in (self.game[:8 * self.rate], self.game[4 * self.rate:]):
            with self.assertRaisesRegex(ValueError, 'full track'):
                align.align(self.game, clip, self.rate, self.start, self.end)


class Clean(unittest.TestCase):
    """The ADPCM hiss reduction."""

    def test_removes_hiss_keeps_tone(self):
        rate, block = 48000, 16
        rng = np.random.default_rng(3)
        n = rate * 4
        t = np.arange(n) / rate
        level = np.where(t < 2, 300.0, 3000.0)
        tone = level * np.sin(2 * np.pi * 2000 * t)
        steps = np.full((n // block, 1), 64.0)
        hiss = rng.uniform(-32, 32, n)
        x = (tone + hiss)[:, None]
        out = clean.clean(x, steps, block)
        m = clean.measure(x, out, rate, clean.mono_noise(steps, block, n))
        self.assertLess(m['quiet_top_db'], -6)
        self.assertGreater(m['loud_mid_db'], -0.5)
        self.assertLess(m['removed_db'], 0.5)


class Cli(unittest.TestCase):
    """musicpack.py arguments, map files and a small build."""

    def test_ids(self):
        self.assertEqual(musicpack.parse_ids(['101', '105-107,110']),
                         [101, 105, 106, 107, 110])

    def test_protect_install_before_build(self):
        with tempfile.TemporaryDirectory() as d:
            game = os.path.join(d, 'game')
            data = os.path.join('sound', 'win', 'music', 'data')
            for tid in (1, 2):
                path = os.path.join(game, data, f'music{tid:03d}.bgw')
                bgw.write_pcm(path, np.zeros(100), 44100, 10, tid, 90)
            for link in (None, os.link, os.symlink):
                out = game
                if link:
                    out = os.path.join(d, link.__name__)
                    os.makedirs(os.path.join(out, data))
                    link(path, os.path.join(out, data, 'music002.bgw'))
                with mock.patch.object(musicpack, 'build_one') as build:
                    with contextlib.redirect_stderr(io.StringIO()) as err:
                        code = musicpack.main(['build', '--game', game,
                                               '--out', out, '--loudness',
                                               '-16'])
                    self.assertEqual(code, 2)
                    self.assertIn('installed music', err.getvalue())
                    build.assert_not_called()

    @needs_ffmpeg
    def test_incomplete_source(self):
        with tempfile.TemporaryDirectory() as d:
            game = os.path.join(d, 'game')
            pack = os.path.join(d, 'pack')
            path = os.path.join(game, 'sound', 'win', 'music', 'data',
                                'music001.bgw')
            bgw.write_pcm(path, np.zeros(44100), 44100, 32000, 1, 90)
            for loop in (None, (100, 30000)):
                audio.write_wav(os.path.join(d, 'music001.wav'),
                                np.zeros(22050, np.int16), 44100, loop)
                with contextlib.redirect_stderr(io.StringIO()) as err:
                    code = musicpack.main(['build', '--game', game, '--out',
                                           pack, '--from', d, '--force'])
                self.assertEqual(code, 1)
                self.assertIn('early', err.getvalue())
                self.assertFalse(os.path.exists(pack))

    def test_map(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'map.tsv')
            with open(path, 'w', encoding='utf-8') as f:
                f.write('music_id\tpath\n# note\n\n'
                        '101\tdisc1/01 Title.flac\textra\n'
                        '7\t/abs/x.wav\n')
            got = musicpack.read_map(path)
        self.assertEqual(got, {101: os.path.join(d, 'disc1/01 Title.flac'),
                               7: '/abs/x.wav'})

    @needs_ffmpeg
    def test_build_from_folder(self):
        rate = 44100
        with tempfile.TemporaryDirectory() as d:
            game = os.path.join(d, 'game')
            data = os.path.join(game, 'sound2', 'win', 'music', 'data')
            tone = np.sin(2 * np.pi * 440 * np.arange(rate * 2) / rate)
            pcm = audio.to_int16(0.1 * np.stack([tone, tone], 1))
            bgw.write_pcm(os.path.join(data, 'music042.bgw'), pcm, rate,
                          rate // 2, 42, 99)
            src = os.path.join(d, 'src')
            os.makedirs(src)
            audio.write_wav(os.path.join(src, 'music042.wav'),
                            audio.to_int16(0.5 * np.stack([tone, tone], 1)),
                            rate, (1000, rate))
            pack = os.path.join(d, 'pack')
            with open(os.devnull, 'w', encoding='utf-8') as null:
                old = sys.stdout
                sys.stdout = null
                try:
                    code = musicpack.main(['build', '--game', game, '--out',
                                           pack, '--from', src])
                finally:
                    sys.stdout = old
            self.assertEqual(code, 0)
            out = os.path.join(pack, 'sound2', 'win', 'music', 'data',
                               'music042.bgw')
            h, back = bgw.decode(out)
        self.assertEqual((h.loop_frame, h.end_frame, h.volume, h.rate),
                         (1000, rate, 99, rate))
        lufs = loudness.integrated(audio.to_float(back), rate)
        self.assertAlmostEqual(lufs, loudness.integrated(
            audio.to_float(pcm), rate), delta=0.1)


if __name__ == '__main__':
    unittest.main()
