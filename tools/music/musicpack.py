"""Builds music packs: replacement music for the game, as .bgw files.

A pack is a folder laid out like the install's sound folders. Each track
is a PCM16 BGMStream that the game plays as is, with the original loop
points and volume byte. See docs/music.md.

    musicpack.py info --game G
    musicpack.py extract --game G --out DIR [--ids 101 105-110]
    musicpack.py align --game G --id 101 --src ost.flac
    musicpack.py build --game G --out PACK --map map.tsv

Needs numpy, plus ffmpeg and ffprobe on PATH.
"""

import argparse
import concurrent.futures
import math
import os
import subprocess
import sys

import numpy as np

import align
import audio
import bgw
import clean
import loudness

SOURCE_EXTS = ('.flac', '.wav', '.ogg', '.opus', '.mp3', '.m4a', '.aiff',
               '.aif', '.wv')
PREVIEW_SECONDS = 20


def parse_ids(values):
    """Turns ['101', '105-107,110'] into [101, 105, 106, 107, 110]."""
    ids = []
    for value in values or ():
        for part in value.replace(',', ' ').split():
            lo, _, hi = part.partition('-')
            ids.extend(range(int(lo), int(hi or lo) + 1))
    return sorted(set(ids))


def read_map(path):
    """Reads music_id<TAB>path lines. Paths are relative to the file.

    Blank lines, # comments, extra columns and a header line are allowed.
    """
    base = os.path.dirname(os.path.abspath(path))
    out = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\n')
            if not line.strip() or line.lstrip().startswith('#'):
                continue
            cols = line.split('\t')
            if len(cols) < 2 or not cols[0].strip().isdigit():
                continue
            src = os.path.expanduser(cols[1].strip())
            out[int(cols[0])] = os.path.join(base, src)
    return out


def find_source(folder, track_id):
    for ext in SOURCE_EXTS:
        path = os.path.join(folder, f'music{track_id:03d}{ext}')
        if os.path.isfile(path):
            return path
    return None


def seconds(frames, rate):
    return '-' if frames < 0 else f'{frames / rate:.2f}'


def fmt_seam(s):
    def num(v):
        return '-' if v is None else f'{v:.3f}'
    return f"tail {num(s.get('tail'))} step {num(s.get('step'))}"


def cmd_info(args):
    tracks = bgw.scan(args.game)
    print('id\tfolder\tcodec\trate\tch\tblock\tloop_s\tend_s\tvolume')
    for t in tracks:
        if not t.active and not args.all:
            continue
        h = t.header
        print('\t'.join(str(v) for v in (
            t.track_id, t.folder if t.active else t.folder + '*',
            bgw.CODEC_NAMES.get(h.codec, h.codec), h.rate, h.channels,
            h.block, seconds(h.loop_frame, h.rate),
            seconds(h.end_frame, h.rate),
            h.volume)))
    if args.all:
        print('* hidden by a copy in an earlier sound folder')
    return 0


def selected(game, ids):
    tracks = [t for t in bgw.scan(game) if t.active]
    if ids:
        tracks = [t for t in tracks if t.track_id in ids]
    return tracks


def _extract_one(track, out):
    h, pcm = bgw.decode(track.path)
    loop = None
    seam = {}
    if h.loop_start >= 0:
        loop = (h.loop_frame, len(pcm))
        seam = align.seam(audio.to_float(pcm), h.loop_frame, len(pcm),
                          h.rate)
    path = os.path.join(out, f'music{track.track_id:03d}.wav')
    audio.write_wav(path, pcm, h.rate, loop)
    return track.track_id, len(pcm), h.end_frame, seam


def cmd_extract(args):
    os.makedirs(args.out, exist_ok=True)
    tracks = selected(args.game, parse_ids(args.ids))
    with concurrent.futures.ProcessPoolExecutor(args.jobs) as pool:
        jobs = [pool.submit(_extract_one, t, args.out) for t in tracks]
        for job in jobs:
            tid, got, want, seam = job.result()
            note = '' if got == want else f' (short: {want - got} frames)'
            print(f'music{tid:03d}.wav  {fmt_seam(seam)}{note}')
    return 0


def report_alignment(a, rate):
    print(f'game 0:          {a.offset / rate:9.3f} s in the file')
    if a.ost_start >= 0:
        print(f'loop start:      {a.ost_start / rate:9.3f} s')
    print(f'loop end:        {a.ost_end / rate:9.3f} s')
    print(f'score:           {a.score:.3f} median, {a.score_low:.3f} '
          f'low (min {align.MIN_SCORE})')
    print(f'drift:           {a.drift * 1000 / rate:+.2f} ms over the loop')
    if a.match is not None:
        print(f'loop end nudge:  {a.nudge * 1000 / rate:+.2f} ms '
              f'(repeat match {a.match:.3f})')
    if a.seam:
        print(f'seam:            {fmt_seam(a.seam)}')


def align_track(track, src, force):
    """Decodes the game track and aligns src to it.

    Returns (alignment, game samples, header). Raises ValueError when the
    match is too weak and force is not set.
    """
    h, pcm = bgw.decode(track.path)
    game = audio.to_float(pcm)
    ost, _, _ = audio.read(src, rate=h.rate)
    a = align.align(game, ost, h.rate, h.loop_frame, len(game), pad=game)
    if a.score < align.MIN_SCORE and not force:
        raise ValueError(f'{src} does not match music{track.track_id:03d} '
                         f'(score {a.score:.2f}); use --force to keep it')
    return a, game, h


def cmd_align(args):
    track = bgw.find(args.game, args.id)
    try:
        a, _, h = align_track(track, args.src, True)
    except ValueError as e:
        print(e, file=sys.stderr)
        return 1
    report_alignment(a, h.rate)
    if a.score < align.MIN_SCORE:
        print('match too weak: build would refuse this file')
        return 1
    if abs(a.drift) > h.rate // 500:
        print('warning: the file drifts against the game track')
    return 0


def preview(out_dir, track_id, before, after, rate):
    """Writes 20 s before/after excerpts around the quietest passage."""
    hop = rate // 10
    m = np.abs(before).mean(axis=1)
    n = len(m) // hop
    level = m[:n * hop].reshape(n, hop).mean(axis=1)
    win = 50
    if n <= win:
        start = 0
    else:
        smooth = np.convolve(level, np.ones(win) / win, 'valid')
        live = smooth > 10 ** (-60 / 20)
        start = int(np.argmin(np.where(live, smooth, np.inf))) * hop
    size = PREVIEW_SECONDS * rate
    start = max(0, min(start - size // 3, len(before) - size))
    os.makedirs(out_dir, exist_ok=True)
    for name, x in (('before', before), ('after', after)):
        path = os.path.join(out_dir, f'music{track_id:03d}_{name}.wav')
        audio.write_wav(path, audio.to_int16(x[start:start + size]), rate)


def source_for(args, track, mapping):
    """Picks the source of one track. Returns (kind, path) or None."""
    if track.track_id in mapping:
        return 'map', mapping[track.track_id]
    if args.from_dir:
        path = find_source(args.from_dir, track.track_id)
        if path:
            return 'dir', path
    if args.loudness != 'match' or (args.clean
                                    and track.header.codec == bgw.ADPCM):
        return 'game', track.path
    return None


def load_source(args, track, kind, path, notes):
    """Returns (samples, loop start, rate, game samples or None)."""
    h = track.header
    if kind == 'map':
        a, game, h = align_track(track, path, args.force)
        notes.append(f'score {a.score:.2f}')
        notes.append(f'drift {a.drift * 1000 / h.rate:+.1f} ms')
        if abs(a.drift) > h.rate // 500:
            notes.append('DRIFT')
        if a.seam:
            notes.append(fmt_seam(a.seam))
        return a.pcm, a.loop_start, h.rate, game
    if kind == 'dir':
        x, rate, loop = audio.read(path, rate=h.rate)
        if loop:
            start, end = loop
        else:
            start, end = h.loop_frame, h.end_frame
        if end > len(x):
            raise ValueError(f'file ends {(end - len(x)) / rate:.2f} s early')
        if end <= 0 or start >= end or start < (0 if loop else -1):
            raise ValueError('invalid loop points')
        return x[:end], start, rate, None
    h, pcm = bgw.decode(path)
    x = audio.to_float(pcm)
    game = x
    if args.clean and h.codec == bgw.ADPCM:
        with open(path, 'rb') as f:
            raw = f.read()[h.data_offset:]
        steps = bgw.adpcm_steps(raw, h.channels, h.block)[:h.length]
        x = clean.clean(pcm, steps, h.block) / 32768.0
        m = clean.measure(pcm, x * 32768.0, h.rate,
                          clean.mono_noise(steps, h.block, len(pcm)))
        notes.append(f"clean: quiet top {m['quiet_top_db']:+.1f} dB, "
                     f"loud mid {m['loud_mid_db']:+.2f} dB")
        if args.preview:
            preview(args.preview, track.track_id, game, x, h.rate)
    return x, h.loop_frame, h.rate, game


def pack_path(folder, track):
    return os.path.join(folder, track.folder, 'win', 'music', 'data',
                        f'music{track.track_id:03d}.bgw')


def build_one(args, track, kind, path):
    """Writes one pack track. Returns a report line."""
    notes = [kind]
    x, start, rate, game = load_source(args, track, kind, path, notes)
    if args.loudness == 'match':
        if game is None:
            _, pcm = bgw.decode(track.path)
            game = audio.to_float(pcm)
        target = loudness.integrated(game, track.header.rate)
    else:
        target = float(args.loudness)
    gain, lufs, limited = loudness.plan_gain(x, rate, target)
    if math.isfinite(lufs):
        notes.append(f'{lufs:.1f} -> {lufs + gain:.1f} LUFS '
                     f'(target {target:.1f})')
    if limited:
        notes.append('gain limited by -1 dBTP')
    x = np.asarray(x, np.float64) * 10 ** (gain / 20)
    out = pack_path(args.out, track)
    bgw.write_pcm(out, audio.to_int16(x), rate, start, track.track_id,
                  track.header.volume)
    return f'music{track.track_id:03d}  ' + ', '.join(notes)


def cmd_build(args):
    if args.loudness != 'match':
        try:
            float(args.loudness)
        except ValueError:
            print('--loudness takes "match" or a LUFS number',
                  file=sys.stderr)
            return 2
    mapping = read_map(args.map) if args.map else {}
    ids = parse_ids(args.ids)
    tracks = bgw.scan(args.game)
    installed = set()
    for track in tracks:
        stat = os.stat(track.path)
        installed.add((stat.st_dev, stat.st_ino))
    jobs = []
    for track in tracks:
        if not track.active or (ids and track.track_id not in ids):
            continue
        picked = source_for(args, track, mapping)
        if picked is None:
            continue
        out = pack_path(args.out, track)
        if os.path.exists(out):
            stat = os.stat(out)
            if (stat.st_dev, stat.st_ino) in installed:
                print(f'refusing to replace installed music: {out}',
                      file=sys.stderr)
                return 2
        jobs.append((track, picked))
    failed = 0
    for track, picked in jobs:
        try:
            print(build_one(args, track, *picked), flush=True)
        except (ValueError, OSError, subprocess.CalledProcessError) as e:
            print(f'music{track.track_id:03d}  skipped: {e}',
                  file=sys.stderr)
            failed += 1
    known = {t.track_id for t in tracks}
    for tid in sorted(set(mapping) - known):
        print(f'music{tid:03d}  skipped: not in the install',
              file=sys.stderr)
    return 1 if failed else 0


def main(argv=None):
    summary = __doc__.split('\n', maxsplit=1)[0]
    p = argparse.ArgumentParser(description=summary)
    sub = p.add_subparsers(dest='cmd', required=True)

    s = sub.add_parser('info', help='list the music files')
    s.add_argument('--game', required=True, help='FINAL FANTASY XI folder')
    s.add_argument('--all', action='store_true',
                   help='also list copies hidden by an earlier folder')
    s.set_defaults(func=cmd_info)

    s = sub.add_parser('extract', help='decode tracks to looping WAVs')
    s.add_argument('--game', required=True)
    s.add_argument('--out', required=True)
    s.add_argument('--ids', nargs='*', help='ids or ranges like 101-110')
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s.set_defaults(func=cmd_extract)

    s = sub.add_parser('align', help='find a game track in a recording')
    s.add_argument('--game', required=True)
    s.add_argument('--id', type=int, required=True)
    s.add_argument('--src', required=True)
    s.set_defaults(func=cmd_align)

    s = sub.add_parser('build', help='write a music pack')
    s.add_argument('--game', required=True)
    s.add_argument('--out', required=True, help='pack folder')
    s.add_argument('--from', dest='from_dir',
                   help='folder of looped musicNNN.flac/.wav files')
    s.add_argument('--map', help='TSV of music_id and soundtrack file')
    s.add_argument('--ids', nargs='*', help='ids or ranges like 101-110')
    s.add_argument('--loudness', default='match',
                   help='"match" the game track (default) or a LUFS level')
    s.add_argument('--clean', action='store_true',
                   help='experimental: reduce ADPCM hiss in game tracks')
    s.add_argument('--preview',
                   help='with --clean, write before/after excerpts here')
    s.add_argument('--force', action='store_true',
                   help='keep soundtrack files that match poorly')
    s.set_defaults(func=cmd_build)

    args = p.parse_args(argv)
    return args.func(args)


if __name__ == '__main__':
    sys.exit(main())
