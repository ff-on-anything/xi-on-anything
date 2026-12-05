"""The Wayfinder's data for the 3DS client: where each quest and mission
step leads, and the ways between zones.

  py -3.12 tools/wayfinder3ds.py <LandSandBoat checkout> --data <folder>

<folder> is the card's xinet folder as built (chronicle.bin,
chronicle_steps.bin, zones.bin, maps/maps.bin); way.bin is written there.

From the LandSandBoat checkout (https://github.com/LandSandBoat/server,
GPL-3.0) it reads each zone's lines and NPCs (data/zones/<zone>/zone.yaml
and npcs.yaml), the zones' numbers (sql/zone_settings.sql), and where
the home point crystals and survival guides are
(scripts/globals/homepoint.lua, teleports/survival_guide_map.lua).

A step's place is found from its text, in this order: an NPC it names in
the zone it is in, a map square it gives ("(G-8)"), or the zone alone.
The zone is the one the step names, else the last one an earlier step
of the same entry named, else where the entry starts.

  <folder>/way.bin  "XW3W0001", then how many zone lines, home points,
    survival guides and steps (32 bits each) and where the strings
    start; then each zone line: its zone and the zone it leads to (16
    bits each), where it is and where it puts us (x, z: 4 floats); each
    home point and guide: its number and zone (16 bits each), x, z
    (floats); each step, by key: its kind and area (a byte each), entry
    (16 bits), the FNV-1a hash of its text (32 bits), its zone (16
    bits), how it was found (16 bits: 1 an NPC, 2 a square, 3 the zone
    alone), x, z (floats) and the name of what is there (a string);
    then the strings.

Made from LandSandBoat's data and your own card's files. Keep it on your
own card.
"""
import argparse
import glob
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chronicle3ds  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XW3W0001'
FOUND_NPC, FOUND_SQUARE, FOUND_ZONE = 1, 2, 3
SQUARE = re.compile(r'\(?\b([A-O])-?(\d{1,2})\b')


def fold(s):
    """A name as compared: lower case, letters and digits only."""
    return re.sub(r'[^a-z0-9]', '', s.lower())


def zone_ids(lsb):
    """Each zone folder's name (lower case) to its number."""
    out = {}
    text = open(os.path.join(lsb, 'sql', 'zone_settings.sql'),
                encoding='utf-8', errors='replace').read()
    for m in re.finditer(r"VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", text):
        out[m.group(2).lower()] = int(m.group(1))
    return out


def floats(text):
    return [float(v) for v in re.findall(r'-?\d+(?:\.\d+)?', text)]


def zone_lines(lsb, ids):
    """(zone, to zone, x, z, to x, to z) for each zone line."""
    out = []
    for path in sorted(glob.glob(os.path.join(lsb, 'data', 'zones', '*',
                                              'zone.yaml'))):
        zone = ids.get(os.path.basename(os.path.dirname(path)))
        text = open(path, encoding='utf-8').read()
        if zone is None or 'zonelines:' not in text:
            continue
        block = text.split('zonelines:', 1)[1]
        for m in re.finditer(r'from:\s*\[([^\]]*)\]\s*\n\s*to:\s*(\w+)\s*'
                             r'\n\s*at:\s*\[([^\]]*)\]', block):
            to = ids.get(m.group(2).lower())
            a, b = floats(m.group(1)), floats(m.group(3))
            if to is not None and len(a) >= 3 and len(b) >= 3:
                out.append((zone, to, a[0], a[2], b[0], b[2]))
    return out


def npcs(lsb):
    """Each zone's NPCs: zone to {folded name: (name, x, z)}."""
    out = {}
    for path in glob.glob(os.path.join(lsb, 'data', 'zones', '*',
                                       'npcs.yaml')):
        parts = re.split(r'\n  (\d+):[ \t]*\n',
                         open(path, encoding='utf-8').read())
        for npcid, body in zip(parts[1::2], parts[2::2]):
            npcid = int(npcid)
            name = re.search(r'display_name:\s*(.+)', body)
            at = re.search(r'\bat:\s*\[([^\]]*)\]', body)
            if not name or not at:
                continue
            name = name.group(1).strip().strip('"\'')
            pos = floats(at.group(1))
            if len(fold(name)) < 4 or len(pos) < 3 or not any(pos[:3]):
                continue
            zone = npcid >> 12 & 0xFFF
            out.setdefault(zone, {}).setdefault(fold(name),
                                                (name, pos[0], pos[2]))
    return out


def homepoints(lsb, zone_names):
    """(number, zone, x, z) for each home point crystal."""
    text = open(os.path.join(lsb, 'scripts', 'globals', 'homepoint.lua'),
                encoding='utf-8').read()
    out = []
    for m in re.finditer(r'\[\s*(\d+)\]\s*=\s*\{[^{}]*dest\s*=\s*\{([^}]*)'
                         r'xi\.zone\.(\w+)', text):
        pos = floats(m.group(2))
        zone = zone_names.get(m.group(3).lower())
        if zone is not None and len(pos) >= 3:
            out.append((int(m.group(1)), zone, pos[0], pos[2]))
    return out


def guides(lsb, zone_names):
    """(number, zone, x, z) for each survival guide."""
    path = os.path.join(lsb, 'scripts', 'globals', 'teleports',
                        'survival_guide_map.lua')
    text = open(path, encoding='utf-8').read()
    out = []
    for m in re.finditer(r'\[(\d+)\]\s*=\s*\{([^{}]*)\}', text):
        body = m.group(2)
        zone = re.search(r'xi\.zone\.(\w+)', body)
        x = re.search(r'posX\s*=\s*(-?[\d.]+)', body)
        z = re.search(r'posZ\s*=\s*(-?[\d.]+)', body)
        if zone and x and z and zone.group(1).lower() in zone_names:
            out.append((int(m.group(1)), zone_names[zone.group(1).lower()],
                        float(x.group(1)), float(z.group(1))))
    return out


def names_bin(path):
    """A names table (XI3I0001): number to name."""
    d = open(path, 'rb').read()
    n = struct.unpack_from('<I', d, 8)[0]
    at = 12 + 8 * n
    out = {}
    for k in range(n):
        number, o = struct.unpack_from('<II', d, 12 + 8 * k)
        out[number & 0xFFFF] = d[at + o:d.index(b'\0', at + o)].decode(
            'latin-1')
    return out


def maps_bin(path):
    """Each zone's first map: zone to (scale, offset x, offset y)."""
    d = open(path, 'rb').read()
    out = {}
    for k in range(struct.unpack_from('<I', d, 8)[0]):
        zone, _, number, scale, ox, oy = struct.unpack_from(
            '<HHBBhh', d, 12 + 10 * k)
        if scale and (zone not in out or number == 0):
            out[zone] = (scale, ox, oy)
    return out


def square_place(square, game_map):
    """The middle of a map square ("G", 8) in x, z."""
    scale, ox, oy = game_map
    px = 16 + 32 * (ord(square[0]) - ord('A')) + 16
    py = 16 + 32 * (square[1] - 1) + 16
    return (px + ox) * 5.0 / scale, -(py + oy) * 5.0 / scale


def entries(data):
    """Each entry of chronicle.bin: (kind, area, id, start zone name,
    start NPC, its steps' texts)."""
    d = open(os.path.join(data, 'chronicle.bin'), 'rb').read()
    nareas, _, _, at_areas, at_rows, _, at_steps, at_str = \
        struct.unpack_from('<HHI5I', d, 8)

    def text(o):
        return d[at_str + o:d.index(b'\0', at_str + o)].decode('latin-1')
    out = []
    for a in range(nareas):
        kind, which, n, first, _ = struct.unpack_from('<BBHII', d,
                                                      at_areas + 12 * a)
        for r in range(first, first + n):
            row = struct.unpack_from('<2H3H2B11I2I', d, at_rows + 64 * r)
            nsteps, strs, step = row[6], row[7:18], row[19]
            steps = [text(struct.unpack_from('<I', d,
                                              at_steps + 4 * (step + s))[0])
                     for s in range(nsteps)]
            out.append((kind, which, row[0], text(strs[4]), text(strs[3]),
                        steps))
    return out


MATCHER = struct.calcsize('<BBbBHHIBBBBiii8iI')


def mapped_steps(data):
    """chronicle_steps.bin's step texts by (kind, area, entry)."""
    d = open(os.path.join(data, 'chronicle_steps.bin'), 'rb').read()
    nrows, *counts = struct.unpack_from('<I6I', d, 8)
    at_str = counts[5]
    table = 8 + 4 + 6 * 4 + 4 * sum(counts[:5])

    def text(o):
        return d[at_str + o:d.index(b'\0', at_str + o)].decode('latin-1')

    def skip_matchers(p):
        return p + 1 + d[p] * MATCHER
    out = {}
    for k in range(nrows):
        kind, area, number, at, _ = struct.unpack_from('<BBHII', d,
                                                       table + 12 * k)
        nsteps, ngroups = d[at], d[at + 1]
        p = skip_matchers(at + 5)
        for _ in range(ngroups):
            p = skip_matchers(p + 1)
        for _ in range(2):
            p += 1 + d[p]
        texts = []
        for _ in range(nsteps):
            texts.append(text(struct.unpack_from('<BbBhHHI', d, p)[6]))
            p += struct.calcsize('<BbBhHHI')
            p += 1 + d[p]
            p = skip_matchers(skip_matchers(p))
        out[(kind, area, number)] = texts
    return out


class Places:
    """Finds the place a step leads to."""

    def __init__(self, zone_by_name, people, maps):
        self.zones = sorted(((fold(n), z) for n, z in zone_by_name.items()
                             if len(fold(n)) >= 4), key=lambda t: -len(t[0]))
        self.people = people
        self.maps = maps

    def zone_in(self, text):
        f = fold(text)
        return next((z for n, z in self.zones if n in f), None)

    def npc_in(self, text, zone):
        f = fold(text)
        found = [v for k, v in self.people.get(zone, {}).items() if k in f]
        return max(found, key=lambda v: len(v[0])) if found else None

    def __call__(self, text, zone):
        """(zone, found, x, z, name) or None; and the zone now."""
        zone = self.zone_in(text) or zone
        if zone is None:
            return None, zone
        npc = self.npc_in(text, zone)
        if npc:
            return (zone, FOUND_NPC, npc[1], npc[2], npc[0]), zone
        square = SQUARE.search(text)
        if square and zone in self.maps and 1 <= int(square.group(2)) <= 15:
            x, z = square_place((square.group(1), int(square.group(2))),
                                self.maps[zone])
            return (zone, FOUND_SQUARE, x, z,
                    f'({square.group(1)}-{square.group(2)})'), zone
        return (zone, FOUND_ZONE, 0.0, 0.0, ''), zone


def build(lsb, data):
    ids = zone_ids(lsb)
    game_names = names_bin(os.path.join(data, 'zones.bin'))
    zone_by_name = {n: z for z, n in game_names.items() if n and n != '?'}
    # the scripts name zones as xi.zone.SOUTHERN_SAN_DORIA
    lua_zone = {re.sub(r'[^a-z0-9_]', '', name): number
                for name, number in ids.items()}
    places = Places(zone_by_name, npcs(lsb),
                    maps_bin(os.path.join(data, 'maps', 'maps.bin')))
    mapped = mapped_steps(data)
    strings = chronicle3ds.Strings()
    steps = {}
    how = {FOUND_NPC: 0, FOUND_SQUARE: 0, FOUND_ZONE: 0, 0: 0}
    for kind, area, number, start_zone, start_npc, texts in entries(data):
        zone = places.zone_in(start_zone) if start_zone else None
        texts = mapped.get((kind, area, number), []) + texts
        for text in texts:
            if not text:
                continue
            found, zone = places(text, zone)
            if not found and start_npc:
                found, _ = places(start_npc, zone)
            key = (kind, area, number, chronicle3ds.fnv1a(text))
            if key in steps:
                continue
            how[found[1] if found else 0] += 1
            if found:
                steps[key] = found
    lines = zone_lines(lsb, ids)
    hps = homepoints(lsb, lua_zone)
    sgs = guides(lsb, lua_zone)
    out = bytearray()
    for line in lines:
        out += struct.pack('<HH4f', *line)
    for number, zone, x, z in hps + sgs:
        out += struct.pack('<HH2f', number, zone, x, z)
    for key in sorted(steps):
        zone, found, x, z, name = steps[key]
        out += struct.pack('<BBHIHH2fI', *key, zone, found, x, z,
                           strings(name))
    head = MAGIC + struct.pack('<5I', len(lines), len(hps), len(sgs),
                               len(steps), 8 + 20 + len(out))
    return bytes(head + out + strings.blob), how, len(lines), len(hps), \
        len(sgs)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('lsb')
    ap.add_argument('--data', required=True)
    args = ap.parse_args()
    blob, how, nlines, nhps, nsgs = build(args.lsb, args.data)
    path = os.path.join(args.data, 'way.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    total = sum(how.values())
    print(f'{nlines} zone lines, {nhps} home points, {nsgs} guides')
    print(f'{total} steps: {how[FOUND_NPC]} at an NPC, {how[FOUND_SQUARE]} '
          f'at a map square, {how[FOUND_ZONE]} at a zone only, {how[0]} '
          f'with no place; {len(blob) // 1024} KB in {path}')


if __name__ == '__main__':
    main()
