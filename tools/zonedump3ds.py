"""Zone packs for the 3DS client, dumped from the PC client.

  py -3.12 tools/zonedump3ds.py --game <folder> --client <host64.exe>
                                --huffman <folder with compress.dat>
                                [--zones all|missing|<list>] [--redo]
                                [--out build/3ds/xinet/zones]

A zone's geometry and textures are only known once the game has loaded
the zone, so this runs the PC client (host64, built with
host/zone_dump.c) against the static server and walks it through the
zones:

  1. tools/replay/staticserver.py starts, with the first zone.
  2. host64 starts with FFXI_ZONE_DUMP and the control port, and goes
     through the lobby.
  3. For each zone it says "!zone <n>" in chat, waits for the zone, then
     for the dump (written once the zone has stood still for ten
     seconds), and turns the dump into z<n>.xz3 with tools/zone3ds.py.

A zone that gives no dump is skipped and named at the end. A client
that stops is started again. --zones takes "all", "missing" (the
default: all those without a pack), or numbers and ranges such as
"230-246,118". Without --redo a zone that has a pack is left alone.

The dumps and packs are made from your own game files. Keep them on
your own PC and console.
"""

import argparse
import concurrent.futures
import glob
import os
import subprocess
import sys
import time
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(HERE, 'replay'))
import replay  # noqa: E402  pylint: disable=wrong-import-position

ALL_ZONES = [z for z in range(1, 300) if z != 286]  # 0 and 286 give none
TOWNS = list(range(230, 254)) + [26, 50, 53, 118]
# The viewer reads a pack whole into 48 MB of linear memory.
PACK_LIMIT = 40 << 20
ARRIVE_TIMEOUT = 90
DUMP_TIMEOUT = 120
RESTARTS = 3


def parse_zones(spec, out):
    """The zone numbers spec names, in order, without repeats."""
    spec = (spec or 'missing').strip().lower()
    if spec in ('all', 'missing'):
        zones = ALL_ZONES
        if spec == 'missing':
            zones = [z for z in zones if not os.path.exists(pack_path(out, z))]
        return zones
    if spec == 'towns':
        return TOWNS
    zones = []
    for part in spec.replace(' ', ',').split(','):
        if not part:
            continue
        lo, _, hi = part.partition('-')
        for z in range(int(lo), int(hi or lo) + 1):
            if z not in zones:
                zones.append(z)
    return zones


def pack_path(out, zone):
    return os.path.join(out, f'z{zone}.xz3')


def say(text):
    print('  ' + text, flush=True)


def progress(done, total, detail=''):
    """A bar in the form tools/setup_3ds_gui.py reads."""
    width = 30
    fill = int(done / max(total, 1) * width)
    pct = done * 100 // max(total, 1)
    print(f"  [{'#' * fill}{'.' * (width - fill)}] {pct:3d}%  {detail}",
          flush=True)


class Session:
    """The static server and host64, signed in and in a zone."""

    def __init__(self, a, first_zone):
        self.a = a
        self.server = self.client = self.ctl = None
        os.makedirs(a.dumps, exist_ok=True)
        log = os.path.join(a.dumps, 'server.log')
        with open(log, 'w', encoding='utf-8') as f:
            self.server = subprocess.Popen(
                [sys.executable, '-u',
                 os.path.join(HERE, 'replay', 'staticserver.py'),
                 '--huffman', a.huffman, '--zone', str(first_zone)],
                stdout=f, stderr=subprocess.STDOUT, cwd=ROOT)
        try:
            replay.wait_server(self.server, log)
            data = os.path.join(a.dumps, 'data')
            os.makedirs(data, exist_ok=True)
            opts = SimpleNamespace(control_port=a.control_port,
                                   client=a.client, game=a.game,
                                   client_args=[])
            self.client, self.ctl = replay.launch(
                opts, data, os.path.join(a.dumps, 'client.log'),
                ['--server', '127.0.0.1', '--user', 'dump', '--pass',
                 'dump'],
                {'FFXI_ZONE_DUMP': os.path.abspath(a.dumps)})
            replay.through_lobby(self.ctl)
        except BaseException:
            self.close()
            raise

    def alive(self):
        return (self.client.poll() is None and
                self.server.poll() is None)

    def zone(self):
        st = self.ctl('state') or {}
        return (st.get('zone') or {}).get('id')

    def go(self, zone):
        """Moves to zone; its arrival time, or None."""
        if self.zone() == zone:
            return time.time()
        self.ctl('chat_send', line=f'!zone {zone}')
        deadline = time.time() + ARRIVE_TIMEOUT
        while time.time() < deadline and self.alive():
            time.sleep(1)
            if self.zone() == zone:
                return time.time()
        return None

    def close(self):
        if self.ctl:
            try:
                self.ctl.close()
            except OSError:
                pass
        replay.stop(self.client)
        replay.stop(self.server)


def wait_dump(session, dumps, since):
    """The dump written after since, or None."""
    deadline = time.time() + DUMP_TIMEOUT
    while time.time() < deadline and session.alive():
        new = [p for p in glob.glob(os.path.join(dumps, 'zone_*.xizd'))
               if os.path.getmtime(p) > since]
        if new:
            path = max(new, key=os.path.getmtime)
            size = -1
            # the file is whole once its size stops changing
            while size != os.path.getsize(path):
                size = os.path.getsize(path)
                time.sleep(1)
            return path
        time.sleep(1)
    return None


def convert(a, path, zone):
    """The dump at path turned into the zone's pack: its size, or an error."""
    os.makedirs(a.out, exist_ok=True)
    out = pack_path(a.out, zone)
    keep = os.path.join(a.dumps, f'zone{zone}.xizd')
    os.replace(path, keep)
    r = subprocess.run([sys.executable, os.path.join(HERE, 'zone3ds.py'),
                        keep, out, '--zone', str(zone), '--game', a.game],
                       cwd=ROOT, capture_output=True, text=True,
                       check=False)
    if r.returncode:
        return 'zone3ds.py: ' + (r.stderr or r.stdout).strip()[-300:]
    return os.path.getsize(out)


def dump(a, zones):
    """Dumps and converts zones. Returns (made, failed, too_big)."""
    made, failed, too_big = [], [], []
    todo = list(zones)
    restarts = 0
    pool = concurrent.futures.ThreadPoolExecutor(2)
    jobs = {}
    session = None
    try:
        while todo:
            if session is None or not session.alive():
                if session:
                    session.close()
                    restarts += 1
                    if restarts > RESTARTS:
                        say('the client stopped too often: giving up')
                        break
                    say('the client stopped: starting it again')
                session = Session(a, todo[0])
            zone = todo.pop(0)
            progress(len(zones) - len(todo) - 1, len(zones),
                     f'zone {zone}')
            arrived = session.go(zone)
            path = arrived and wait_dump(session, a.dumps, arrived - 1)
            if not path:
                say(f'zone {zone}: no dump, skipped')
                failed.append(zone)
                continue
            jobs[pool.submit(convert, a, path, zone)] = zone
        progress(len(zones), len(zones), 'converting the last ones')
    finally:
        if session:
            session.close()
        pool.shutdown(wait=True)
    for job, zone in sorted(jobs.items(), key=lambda j: j[1]):
        result = job.result()
        if isinstance(result, str):
            say(f'zone {zone}: {result}')
            failed.append(zone)
            continue
        made.append(zone)
        if result > PACK_LIMIT:
            too_big.append(zone)
    return made, sorted(failed), too_big


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('--game', required=True)
    ap.add_argument('--client', required=True, help='host64.exe')
    ap.add_argument('--huffman', required=True,
                    help='a folder with compress.dat')
    ap.add_argument('--zones', default='missing')
    ap.add_argument('--redo', action='store_true')
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', '3ds',
                                                  'xinet', 'zones'))
    ap.add_argument('--dumps', default=os.path.join(ROOT, 'build', '3ds',
                                                    'dumps'))
    ap.add_argument('--control-port', type=int, default=54310)
    a = ap.parse_args()
    a.dumps = os.path.abspath(a.dumps)
    a.client = os.path.abspath(a.client)
    zones = parse_zones(a.zones, a.out)
    if not a.redo:
        zones = [z for z in zones if not os.path.exists(pack_path(a.out, z))]
    if not zones:
        say('every zone asked for has a pack already')
        return
    say(f'{len(zones)} zones to dump, about 15 seconds each')
    made, failed, too_big = dump(a, zones)
    say(f'{len(made)} packs made in {a.out}')
    if failed:
        say('no pack for zones ' + ', '.join(map(str, failed)))
    if too_big:
        say('too large for the 3DS to load (over 40 MB): zones ' +
            ', '.join(map(str, too_big)))


if __name__ == '__main__':
    main()
