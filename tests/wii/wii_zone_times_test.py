"""Tests tools/wii_zone_times.py: the loading timer's endpoints and its
five-second paging intervals.

  python3 tests/wii/wii_zone_times_test.py
"""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from wii_zone_times import parse  # pylint: disable=wrong-import-position

# pylint cannot see the length of parse's list.
# pylint: disable=unbalanced-tuple-unpacking


def event(visit, detail):
    return f'[zone-time] visit={visit} zone=235 {detail}'


def beat(end, worst):
    return (f'[beat] {end}s: 30 frames (+1); swap: 2 faults read in 5 ms, '
            f'slow 700 ms (longest {worst})')


def crowd(frame):
    return (f'[gx] crowd visit 1: from frame {frame} (167 character draws, '
            'FFXI_GX_CROWD\'s 160 or more): v1+<k>')


class ZoneTimes(unittest.TestCase):
    """Visits parsed from made-up logs."""

    def test_boundaries_and_missing_beats(self):
        a, b = parse([
            beat(5, 201),
            event(1, 'receipt_ms=5400'),
            beat(10, 202),
            beat(15, 110.5),
            event(1, 'frame=33 first_zonegx_ms=10000'),
            beat(20, 203),
            beat(30, 204),
            beat(35, 100),
            '[beat] 40s: 50 frames (+7); IOS idle',
            event(2, 'receipt_ms=40001'),
        ])
        self.assertEqual(a['first_zonegx_ms'], 10000)
        self.assertEqual(
            a['before_terrain'],
            dict(full_beats=1,
                 slow_ms=700,
                 worst_ms=110.5,
                 beats_over_100ms=[15]))
        self.assertEqual(
            a['after_terrain'],
            dict(full_beats=2, slow_ms=700, worst_ms=100, beats_over_100ms=[]))
        self.assertEqual(b['outcome'], 'pending')
        self.assertNotIn('first_zonegx_ms', b)

    def test_same_zone_cancel_and_timeout(self):
        a, b = parse([
            event(1, 'receipt_ms=42'),
            event(1, 'cancelled=new-zone-in'),
            event(2, 'receipt_ms=42'),
            event(2, 'timeout frame=8'),
        ])
        self.assertEqual((a['reason'], b['outcome']),
                         ('new-zone-in', 'timeout'))

    def test_frame_intervals(self):
        first, second = parse([
            event(1, 'receipt_ms=10'),
            event(1, 'frame=1 first_zonegx_ms=500'),
            '[zone-fps] visit=1 zone=235 frames=60 us=2000000 '
            'max_us=40000 over50ms=0',
            '[zone-fps] visit=1 zone=235 frames=40 us=3000000 '
            'max_us=300000 over50ms=12',
            event(2, 'receipt_ms=6000'),
        ])
        self.assertEqual(first['playback'],
                         dict(frames=100, us=5000000, max_us=300000,
                              over50ms=12, fps=20))
        self.assertNotIn('playback', second)

    def test_crowded_windows(self):
        fast = ('[zone-fps] visit=1 zone=235 frames=60 us=2000000 '
                'max_us=40000 over50ms=0')
        slow = ('[zone-fps] visit=1 zone=235 frames=30 us=3000000 '
                'max_us=200000 over50ms=25')
        start = [event(1, 'receipt_ms=10'),
                 event(1, 'frame=1 first_zonegx_ms=5'), fast, crowd(63)]
        visit, = parse(start + [slow] + [fast, slow] * 6 + [fast])
        self.assertEqual(visit['crowded'],
                         dict(windows=12, frames=540, us=30000000,
                              max_us=200000, over50ms=150, fps=18))
        self.assertEqual(visit['playback']['frames'], 690)

    def test_character_draws(self):
        sample = ('[zone-fps] visit=1 zone=235 frames=60 us=2000000 '
                  'max_us=40000 over50ms=0')
        start = [event(1, 'receipt_ms=10'),
                 event(1, 'frame=1 first_zonegx_ms=5'), crowd(3)]
        slow = sample.replace('frames=60', 'frames=30')
        windows = [sample + ' chars=9000', slow + ' chars=5400'] * 6
        visit, = parse(start + [sample + ' chars=0'] + windows)
        self.assertEqual(visit['crowded']['char_draws'], 86400)
        self.assertEqual(visit['crowded']['char_draws_per_frame'], 160)
        self.assertEqual(visit['playback']['char_draws_per_frame'], 144)
        mixed, = parse(start + [sample] + windows)
        self.assertNotIn('char_draws', mixed['playback'])
        self.assertEqual(mixed['crowded'], visit['crowded'])

    def test_short_crowd(self):
        sample = ('[zone-fps] visit=1 zone=235 frames=60 us=2000000 '
                  'max_us=40000 over50ms=0')
        start = [event(1, 'receipt_ms=10'),
                 event(1, 'frame=1 first_zonegx_ms=5'), crowd(3)]
        partial = start + [sample] * 12
        end = '[gx] crowd visit 1: ended at frame 723'
        self.assertNotIn('crowded', parse(partial)[0])
        self.assertNotIn('crowded', parse(partial + [end, sample])[0])
        first, second = parse(partial + [
            event(2, 'receipt_ms=30000'),
            event(2, 'frame=800 first_zonegx_ms=50'),
            sample.replace('visit=1', 'visit=2'),
        ])
        self.assertNotIn('crowded', first)
        self.assertNotIn('crowded', second)

    def test_first_crowd_after_terrain_and_before_next_receipt(self):
        a, b = parse([
            crowd(1),
            event(1, 'receipt_ms=42'),
            crowd(8),
            event(1, 'frame=11 first_zonegx_ms=750'),
            crowd(10),
            crowd(25),
            crowd(30),
            event(2, 'receipt_ms=1542'),
            crowd(40),
        ])
        self.assertEqual(
            a['first_crowd'],
            dict(frame=25,
                 frames_after_terrain=14,
                 character_draws=167,
                 threshold=160))
        self.assertNotIn('first_crowd', b)

    def test_map_without_native_lists(self):
        visit, = parse([
            event(1, 'receipt_ms=100'),
            event(1, 'frame=10 first_map_ms=700'),
            crowd(12),
            '[zone-fps] visit=1 zone=235 frames=20 us=2000000 '
            'max_us=130000 over50ms=20',
            event(1, 'cancelled=zone-out'),
        ])
        self.assertEqual(visit['outcome'], 'cancelled')
        self.assertNotIn('first_zonegx_ms', visit)
        self.assertEqual(visit['first_crowd']['frames_after_terrain'], 2)
        self.assertEqual(visit['playback']['fps'], 10)

    def test_invalid_records(self):
        receipt = event(1, 'receipt_ms=100')
        cases = (
            [receipt, receipt],
            [receipt, '[zone-fps] visit=1 zone=235 frames=60 us=2000000 '
             'max_us=40000 over50ms=0'],
            [event(2, 'frame=5 first_zonegx_ms=200')],
            [receipt, beat(5, 0), '[beat] 10s: 40 frames; swap: incomplete'],
        )
        for case in cases:
            with self.subTest(case=case), self.assertRaises(ValueError):
                parse(case)


if __name__ == '__main__':
    unittest.main()
