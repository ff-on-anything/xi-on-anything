#!/usr/bin/env python3
"""Zone packet to first native terrain times from FFXI_WII_ZONE_TIME=1 logs.

  python3 tools/wii_zone_times.py <run>/log.txt [<run>/log.txt ...]

Reports each receipt, including repeated entries to the same zone and visits
that never drew terrain. Paging is counted only over consecutive 5 s beats
wholly before or after the measured Present. Terrain drawn does not mean the
crowd is ready or that the player has control back. When the crowd detector
is on, it also reports the first threshold crossing after terrain and before
the next receipt, in frames. FPS covers complete sample windows after
the game picks the first map model or draws a native list. A visit with
first_map_ms and no first_zonegx_ms used the fallback for the whole visit.
"""
import argparse
import json
import re
from pathlib import Path

CROWD_WINDOWS = 12
EVENT = re.compile(r'^\[zone-time\] visit=(\d+) zone=(-?\d+) (.+)$')
SAMPLE = re.compile(r'^\[zone-fps\] visit=(\d+) zone=(-?\d+) frames=(\d+) '
                    r'us=(\d+) max_us=(\d+) over50ms=(\d+)'
                    r'(?: chars=(\d+))?$')
BEAT = re.compile(r'^\[beat\] (\d+)s: \d+ frames')
SLOW = re.compile(r'; swap: [^;]*?slow (\d+) ms \(longest ([\d.]+)\)')
CROWD = re.compile(r'^\[gx\] crowd visit \d+: from frame (\d+) \((\d+) '
                   r"character draws, FFXI_GX_CROWD's (\d+) or more\)")


def _event(visits, line, number, zone, detail):
    """Applies one zone-time event; returns the new phase."""
    if match := re.fullmatch(r'receipt_ms=(\d+)', detail):
        if visits and number <= visits[-1]['visit']:
            raise ValueError(f'out-of-order receipt: {line.rstrip()}')
        visits.append(
            dict(visit=number,
                 zone=zone,
                 receipt_ms=int(match[1]),
                 outcome='pending'))
        return 'before_terrain'
    if (not visits or
        (number, zone) != (visits[-1]['visit'], visits[-1]['zone']) or
            visits[-1]['outcome'] != 'pending'):
        raise ValueError(f'unmatched zone-time event: {line.rstrip()}')
    visit = visits[-1]
    if match := re.fullmatch(r'frame=(\d+) first_map_ms=(\d+)', detail):
        visit.update(map_frame=int(match[1]), first_map_ms=int(match[2]))
        return 'after_terrain'
    if match := re.fullmatch(r'frame=(\d+) first_zonegx_ms=(\d+)', detail):
        visit.update(outcome='terrain',
                     frame=int(match[1]),
                     first_zonegx_ms=int(match[2]))
        return 'after_terrain'
    if match := re.fullmatch(r'cancelled=(zone-out|new-zone-in)', detail):
        visit.update(outcome='cancelled', reason=match[1])
        return None
    if match := re.fullmatch(r'timeout frame=(\d+)', detail):
        visit.update(outcome='timeout', frame=int(match[1]))
        return None
    raise ValueError(f'unknown zone-time event: {line.rstrip()}')


def _crowd(visit, line):
    crowd = CROWD.match(line)
    if crowd and 'first_crowd' not in visit:
        frame, draws, threshold = map(int, crowd.groups())
        first = visit.get('map_frame', visit.get('frame'))
        if frame >= first and draws >= threshold:
            visit['first_crowd'] = dict(frame=frame,
                                        frames_after_terrain=frame - first,
                                        character_draws=draws,
                                        threshold=threshold)
            return True
    return False


def _accumulate(stats, sample):
    frames, elapsed, peak, slow, draws = sample
    first = 'frames' not in stats
    stats['frames'] = stats.get('frames', 0) + frames
    stats['us'] = stats.get('us', 0) + elapsed
    stats['max_us'] = max(stats.get('max_us', 0), peak)
    stats['over50ms'] = stats.get('over50ms', 0) + slow
    stats['fps'] = round(stats['frames'] * 1e6 / stats['us'], 3)
    if draws is None:
        stats.pop('char_draws', None)
        stats.pop('char_draws_per_frame', None)
    elif first or 'char_draws' in stats:
        total = stats.get('char_draws', 0) + draws
        stats['char_draws'] = total
        stats['char_draws_per_frame'] = round(total / stats['frames'], 2)


def _sample(visits, line):
    match = SAMPLE.match(line)
    if not match or not visits:
        raise ValueError(f'invalid frame sample {line.rstrip()}')
    number, zone, frames, elapsed, peak, slow = map(int, match.groups()[:6])
    visit = visits[-1]
    if ('frame' not in visit and 'map_frame' not in visit or
            visit['outcome'] not in ('terrain', 'pending') or
            visit['visit'] != number or
            visit['zone'] != zone or not frames or not elapsed or
            slow > frames or peak > elapsed):
        raise ValueError(f'invalid frame sample {line.rstrip()}')
    draws = int(match[7]) if match[7] is not None else None
    sample = frames, elapsed, peak, slow, draws
    _accumulate(visit.setdefault('playback', {}), sample)
    return sample


def parse(lines):
    """The visits in a log's lines, each a dict."""
    visits = []
    phase = None
    last_beat = None
    windows = None
    for line in lines:
        if line.startswith('[zone-fps] '):
            sample = _sample(visits, line)
            if windows is not None:
                windows.append(sample)
                if len(windows) == CROWD_WINDOWS + 1:
                    # The first interval can straddle the crowd marker.
                    stats = dict(windows=CROWD_WINDOWS)
                    for window in windows[1:]:
                        _accumulate(stats, window)
                    visits[-1]['crowded'] = stats
                    windows = None
            continue
        event = EVENT.match(line)
        if event:
            if event[3].startswith('receipt_ms='):
                windows = None
            last_beat = None  # The next beat can straddle this event.
            phase = _event(visits, line, int(event[1]), int(event[2]), event[3])
            continue
        if phase == 'after_terrain' and line.startswith('[gx] crowd visit '):
            if 'ended at frame' in line:
                windows = None
            elif _crowd(visits[-1], line):
                windows = []
        beat = BEAT.match(line)
        if not beat or not phase:
            continue
        end = int(beat[1])
        if last_beat is not None and end == last_beat + 5:
            counts = visits[-1].setdefault(
                phase,
                dict(full_beats=0, slow_ms=0, worst_ms=0, beats_over_100ms=[]))
            counts['full_beats'] += 1
            slow = SLOW.search(line)
            if slow:
                worst = float(slow[2])
                counts['slow_ms'] += int(slow[1])
                counts['worst_ms'] = max(counts['worst_ms'], worst)
                if worst > 100:
                    counts['beats_over_100ms'].append(end)
            elif '; swap:' in line:
                raise ValueError(f'incomplete paging counters at {end}s')
        last_beat = end
    return visits


def main():
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('logs', nargs='+', type=Path)
    args = ap.parse_args()
    reports = []
    for log in args.logs:
        with log.open(encoding='utf-8', errors='replace') as stream:
            visits = parse(stream)
        if not visits:
            ap.error(f'{log}: no zone-time receipts')
        reports.append(dict(log=str(log), visits=visits))
    print(json.dumps(reports, indent=2))


if __name__ == '__main__':
    main()
