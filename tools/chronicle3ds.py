"""Quest and mission guides for the 3DS client, from a Chronicle checkout.

  py -3.12 tools/chronicle3ds.py <chronicle folder> --out <folder>

Chronicle (https://github.com/jintawk/ffxi-chronicle, BSD 3-Clause,
Copyright (c) 2026, jintawk) is a quest and mission tracker. This reads
its data from a local checkout and writes it for the 3DS's Chronicle
pages (platforms/3ds/zone_main.c): each quest area and mission story, its
entries by the game's own numbers (Chronicle's maps/), what Chronicle
knows of each (meta/: who starts it and where, its reward, fame and
title, what it needs, the entries before and after it; its walkthrough's
steps from progress/next/). Chronicle's text comes from BG-wiki
(https://www.bg-wiki.com); it is read from the checkout here and kept on
your own card, never in this repository.

Chronicle counts an area's entries by rules for the game's odd ones, kept
here as flags:

  HIDDEN      no quest or mission of its own: not shown or counted, but
              kept, as a story's current number may name it

  UNDOABLE    can no longer be done (done only if it was before)
  ACTIVE_DONE stays under way for good once done: under way is done
  ONE_OF      one of a few that exclude each other (aux: the others,
              left out), done or under way if any is
  NATION_MAIN a nation's mission 5, done once any of 6 to 9 is
  LAST_VERSE  Zilart's last, done once Promathia's is at 850
  COP_PATH    one of Promathia 5-3's three paths (aux: its first and
              last mission, and its nibble of the progress word)
  MOG_GARDEN  kept in Adoulin's logs, at its number less 1000

  <out>/chronicle.bin   "XC3C0001", the areas (16 bits), 2 bytes not
    used, the entries (32 bits), then where the areas, entries,
    requirements, steps and strings start (32 bits each); then
    each area (12 bytes): 0 missions or 1 quests, which story or area
    (as the 3DS orders them), its entries (16 bits), its first entry
    (32 bits) and its name (a string);
    each entry (64 bytes): its number, flags (16 bits each), aux (3 of
    16 bits), how many requirements and steps (a byte each), then as
    strings its name, code ("CoP 1-1"), description, starting NPC, zone,
    place, reward, fame, title, the entries before and after, then its
    first requirement and first step (32 bits each);
    each requirement: an item or key item (16 bits), how many, and 1 for
    a key item (a byte each);
    each step: a string;
    then the strings, each ending in a zero (offset 0 is the empty one).

  <out>/chronicle_pages.bin   "XC3P0001", how many pages (32 bits),
    then each: 0 a mission or 1 a quest, which story or area (a byte each), its
    entry's number (16 bits), where its text starts and its bytes (32 bits
    each); then the texts. A page's text is lines, each its kind (a letter: h a
    heading, b a list's item, o a numbered one, p a paragraph, s a sub-heading,
    t a table's row, u a header row, k an infobox's field, T a tab's title, x a
    box's title, f a picture's caption, r a rule, L the quests and missions it
    links to, as "kind,area,number" split by ";", Z the zones it links to, by
    name split by ";", M a map's picture: its zone's name and which of its maps,
    1 the first, split by a tab), a digit (a heading's level, an item's depth)
    and its text, a table's cells and a field's key and value split by tabs. In
    the text ESC (0x1B) and a letter colours what follows as a link of a kind: n
    an NPC, z a zone, i an item, k a key item, m a monster, q a quest or
    mission, s a spell, p another page, c a place on the map; t the text's own,
    r red, g gold, d dim, R and E the Rare and Ex marks; I and four hex digits
    an item's icon.

  <out>/chronicle_steps.bin   "XC3T0001", how many mappings, then how
    many key items, items, events, zone-ins and chat patterns are
    watched, and where the strings start (32 bits each); those watched
    (zone << 16 | event for the events and zone-ins; a string for a
    pattern); then each mapping: kind, area (a byte each), number (16
    bits), where and how long (32 bits each); then the mappings, read
    by platforms/3ds/progress.c (it says how), and the strings.

  <out>/chronicle_roe.bin   "XC3R0001", how many categories and
    sub-categories (16 bits each), objectives listed and gates (32
    bits each); then each category and sub-category (16 bytes): its
    name, its first sub-category or listed objective and how many (16
    bits each), its first gate (32 bits) and how many (a byte); the
    listed objectives' ids (16 bits each); the gates (32 bits each: a
    kind << 16 | its value); then 4096 records by id (40 bytes): name,
    description, goal, sparks, experience, capacity points, accolades,
    first gate (32 bits each), then how many gates, 1 when repeated, the
    quest or mission it is part of (its kind and area, a byte each; 0xFF
    none, and its number in 16 bits); then the strings.

Text is kept to ASCII, as the 3DS's font has.
"""
import argparse
import os
import re
import struct
import sys
import unicodedata

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XC3C0001'
MAGIC_PAGES = b'XC3P0001'
MAGIC_STEPS = b'XC3T0001'
MAGIC_ROE = b'XC3R0001'
MAGIC_CRESTS = b'XC3K0001'
MAGIC_SHORT = b'XC3S0001'
ICON = re.compile('\x1bI[0-9a-f]{4}|\x1b.')
# each page's top-level list items, by (tab, n): line, folded text, text
BULLETS = {}

# the 3DS's order: (Chronicle's key, the name its pages show, its maps file)
MISSIONS = [
    ('sandoria', "San d'Oria", 'sandoria'),
    ('bastok', 'Bastok', 'bastok'),
    ('windurst', 'Windurst', 'windurst'),
    ('zilart', 'Rise of the Zilart', 'zilart'),
    ('cop', 'Chains of Promathia', 'cop'),
    ('toau', 'Treasures of Aht Urhgan', 'toau'),
    ('wotg', 'Wings of the Goddess', 'wotg'),
    ('acp', 'A Crystalline Prophecy', 'acp'),
    ('mkd', "A Moogle Kupo d'Etat", 'mkd'),
    ('asa', 'A Shantotto Ascension', 'asa'),
    ('adoulin', 'Seekers of Adoulin', 'adoulin'),
    ('rov', "Rhapsodies of Vana'diel", 'rov'),
    ('tvr', 'The Voracious Resurgence', 'tvr'),
    ('assault', 'Assaults', 'assault'),
    ('campaign', 'Campaign Operations', 'campaign'),
]
QUESTS = [
    ('sandoria', "San d'Oria", 'sandoria'),
    ('bastok', 'Bastok', 'bastok'),
    ('windurst', 'Windurst', 'windurst'),
    ('jeuno', 'Jeuno', 'jeuno'),
    ('other', 'Other Areas', 'other'),
    ('outlands', 'Outlands', 'outlands'),
    ('toau', 'Aht Urhgan', 'toau'),
    ('wotg', 'Crystal War', 'crystal_war'),
    ('abyssea', 'Abyssea', 'abyssea'),
    ('adoulin', 'Adoulin', 'adoulin'),
    ('coalition', 'Coalition', 'coalition'),
]

UNDOABLE, ACTIVE_DONE, ONE_OF, NATION_MAIN = 1, 2, 4, 8
LAST_VERSE, COP_PATH, MOG_GARDEN, HIDDEN = 16, 32, 64, 128

# Chronicle's core/data.lua, its quest_overrides and mission_overrides
SKIP = {
    ('quest', 'jeuno'): {122, 125, 126, 127},
    ('quest', 'windurst'): {22, 54, 55, 56, 57, 58, 59, 99},
    ('quest', 'coalition'): {47},
    ('mission', 'sandoria'): {6, 7, 8, 9},
    ('mission', 'bastok'): {6, 7, 8, 9},
    ('mission', 'windurst'): {6, 7, 8, 9},
    ('mission', 'zilart'): {2},
    ('mission', 'cop'): {101, 137, 257, 330, 331, 335, 339, 340, 341, 345,
                         349, 367, 447, 542, 543, 546, 549, 552, 553, 556,
                         559, 562, 564, 568, 577, 647, 758},
    ('mission', 'adoulin'): {999},
}
RULES = {
    ('quest', 'sandoria'): {75: (ONE_OF, 76)},
    ('quest', 'jeuno'): {k: (UNDOABLE,) for k in range(33, 41)},
    ('quest', 'outlands'): {128: (UNDOABLE,)},
    ('quest', 'coalition'): {k: (UNDOABLE,) for k in range(16, 21)},
    ('quest', 'other'): dict([(24, (ONE_OF, 10))] + [
        (k, (MOG_GARDEN,)) for k in (1039, 1040, 1041, 1042, 1043, 1044,
                                     1045, 1047, 1048, 1049)]),
    ('quest', 'wotg'): {69: (ONE_OF, 70, 71), 98: (ACTIVE_DONE,),
                        31: (UNDOABLE,)},
    ('quest', 'abyssea'): {186: (ACTIVE_DONE,)},
    ('mission', 'sandoria'): {5: (NATION_MAIN,)},
    ('mission', 'bastok'): {5: (NATION_MAIN,)},
    ('mission', 'windurst'): {5: (NATION_MAIN,)},
    ('mission', 'zilart'): {31: (LAST_VERSE,)},
    ('mission', 'cop'): {540: (COP_PATH, 540, 549, 2),
                         550: (COP_PATH, 550, 559, 3),
                         560: (COP_PATH, 560, 568, 4),
                         850: (ACTIVE_DONE,)},
    ('mission', 'wotg'): {53: (ACTIVE_DONE,)},
    ('mission', 'acp'): {11: (ACTIVE_DONE,)},
    ('mission', 'mkd'): {14: (ACTIVE_DONE,)},
    ('mission', 'asa'): {14: (ACTIVE_DONE,)},
    ('mission', 'adoulin'): {368: (ACTIVE_DONE,)},
    ('mission', 'rov'): {334: (ACTIVE_DONE,)},
    ('mission', 'tvr'): {642: (ACTIVE_DONE,)},
    ('mission', 'toau'): {47: (ACTIVE_DONE,)},
}

TOKEN = re.compile(r'''
    (?P<space>\s+|--\[\[.*?\]\]|--[^\n]*)
  | (?P<long>\[(?P<eq>=*)\[.*?\](?P=eq)\])
  | (?P<str>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')
  | (?P<num>-?0[xX][0-9a-fA-F]+|-?\d+(?:\.\d+)?)
  | (?P<name>[A-Za-z_]\w*)
  | (?P<punct>[{}\[\]=,;])
''', re.S | re.X)
ESCAPES = {'n': '\n', 't': '\t', 'r': '', '\\': '\\', '"': '"', "'": "'"}


def tokens(text):
    at = 0
    while at < len(text):
        m = TOKEN.match(text, at)
        if not m:
            raise ValueError(f'cannot read Lua at {text[at:at + 30]!r}')
        at = m.end()
        kind = m.lastgroup
        if kind == 'space':
            continue
        v = m.group()
        if kind == 'str':
            v = re.sub(r'\\(.)', lambda e: ESCAPES.get(e.group(1),
                                                       e.group(1)), v[1:-1])
        elif kind == 'long':
            cut = len(m.group('eq')) + 2
            kind, v = 'str', v[cut:-cut].lstrip('\n')
        elif kind == 'num':
            v = int(v, 0) if 'x' in v.lower() or '.' not in v else float(v)
        yield kind, v


def lua_value(text):
    """The value a data file returns: tables as dicts (lists when they
    have no keys), strings, numbers and booleans."""
    toks = list(tokens(text))
    at = 0

    def value():
        nonlocal at
        kind, v = toks[at]
        at += 1
        if kind in ('str', 'num'):
            return v
        if kind == 'name':
            return {'true': True, 'false': False, 'nil': None}.get(v, v)
        if v != '{':
            raise ValueError(f'unexpected {v!r}')
        keyed, listed = {}, []
        while toks[at][1] != '}':
            kind, v = toks[at]
            if v == '[':
                at += 1
                key = value()
                at += 2  # ] =
                keyed[key] = value()
            elif kind == 'name' and toks[at + 1][1] == '=':
                at += 2
                keyed[v] = value()
            else:
                listed.append(value())
            if toks[at][1] in (',', ';'):
                at += 1
        at += 1
        return keyed if keyed or not listed else listed

    if toks[at] == ('name', 'return'):
        at += 1
    return value()


def load(folder, *path):
    p = os.path.join(folder, *path)
    if not os.path.exists(p):
        return {}
    with open(p, encoding='utf-8') as f:
        return lua_value(f.read())


def ascii_text(s):
    s = unicodedata.normalize('NFKD', str(s))
    s = s.replace('\u2019', "'").replace('\u2018', "'")
    s = s.replace('\u201c', '"').replace('\u201d', '"')
    s = s.replace('\u2013', '-').replace('\u2014', '-')
    return s.encode('ascii', 'ignore').decode('ascii')


class Strings:
    """The strings' blob, each once."""

    def __init__(self):
        self.blob, self.at = bytearray(b'\0'), {'': 0}

    def __call__(self, s):
        s = ascii_text(s or '').strip()
        if s not in self.at:
            self.at[s] = len(self.blob)
            self.blob += s.encode('ascii') + b'\0'
        return self.at[s]


def steps_of(record):
    """A walkthrough's steps in its order ("|1", "|2" ..., or a section's
    "Past Sins|1"), each section's first named."""
    out, section = [], ''
    for key, text in ((record or {}).get('s') or {}).items():
        part = str(key).rsplit('|', 1)[0]
        if part != section and part:
            text = f'{part}: {text}'
        section = part
        out.append(text)
    return out


def entries(folder, cat, key, maps_file, strings):
    names = load(folder, 'maps', cat + 's', maps_file + '.lua')
    meta = load(folder, 'meta', cat + 's', key + '.lua')
    nexts = load(folder, 'progress', 'next', f'{cat}_{key}.lua')
    by_id = {m.get('id'): (name, m) for name, m in meta.items()
             if isinstance(m, dict) and isinstance(m.get('id'), int)}
    skip = SKIP.get((cat, key), set())
    rules = RULES.get((cat, key), {})
    for r in rules.values():
        if r[0] == ONE_OF:
            skip = skip | set(r[1:])
    out = []
    for number in sorted(k for k in names if isinstance(k, int)):
        rule = rules.get(number, (HIDDEN,) if number in skip else (0,))
        _, m = by_id.get(number, (None, {}))
        fame = m.get('fame', '')
        if fame and m.get('fame_level'):
            fame = f"{fame} {m['fame_level']}"
        reqs = [(r.get('id', 0), min(255, int(r.get('count', 1) or 1)),
                 1 if r.get('ki') else 0)
                for r in m.get('requirements') or []
                if isinstance(r, dict) and isinstance(r.get('id'), int)]
        steps = steps_of(nexts.get(number))
        out.append({
            'id': number, 'flags': rule[0],
            'aux': (list(rule[1:]) + [0, 0, 0])[:3],
            'strings': [strings(x) for x in (
                names[number], (nexts.get(number) or {}).get('code', ''),
                m.get('description', ''), m.get('start_npc', ''),
                m.get('start_zone', ''), m.get('start_pos', ''),
                m.get('reward', ''), fame, m.get('title', ''),
                ', '.join(m.get('previous') or []),
                ', '.join(m.get('next') or []))],
            'reqs': reqs[:255],
            'steps': [strings(s) for s in steps][:255],
        })
    return out


def build(folder):
    strings = Strings()
    areas, rows, reqs, steps = [], [], [], []
    for cat, table in (('mission', MISSIONS), ('quest', QUESTS)):
        for k, (key, title, maps_file) in enumerate(table):
            found = entries(folder, cat, key, maps_file, strings)
            areas.append(struct.pack('<BBHII', 0 if cat == 'mission' else 1,
                                     k, len(found), len(rows),
                                     strings(title)))
            for e in found:
                rows.append(struct.pack(
                    '<2H3H2B11I2I', e['id'], e['flags'], *e['aux'],
                    len(e['reqs']), len(e['steps']), *e['strings'],
                    len(reqs), len(steps)))
                reqs += [struct.pack('<HBB', *r) for r in e['reqs']]
                steps += [struct.pack('<I', s) for s in e['steps']]
    head = 8 + 4 + 4 + 5 * 4
    at_areas = head
    at_rows = at_areas + 12 * len(areas)
    at_reqs = at_rows + 64 * len(rows)
    at_steps = at_reqs + 4 * len(reqs)
    at_strings = at_steps + 4 * len(steps)
    return (MAGIC + struct.pack('<HHI5I', len(areas), 0, len(rows), at_areas,
                                at_rows, at_reqs, at_steps, at_strings) +
            b''.join(areas) + b''.join(rows) + b''.join(reqs) +
            b''.join(steps) + bytes(strings.blob)), len(rows)


# ---------------------------------------------------------------- pages
# Chronicle's walkthrough markup (its ui/doc.lua's decode and inline):
# a line is a heading ("=2 "), a list's item ("*", "**", "+" numbered,
# after ":" indents), a table's row ("|", "|^" a header's), a tab group
# ("@tabs", "@tab label|sub", "@head key|value", "@end"), a box ("[title"
# to "]"), a sub-heading (">"), a rule ("----"), a picture ("!file|float|
# caption") or a paragraph. Inline: "{n:text|to}" and the like are links
# by kind, "{@i:name|id}" an item's icon, "{c=colour:text}" coloured,
# "{br}" a break, "{R}" "{E}" Rare and Ex, "**" and "__" bold and italic.
LINK = {'n': 'n', 'z': 'z', 'i': 'i', 'k': 'k', 'm': 'm', 'q': 'q', 'M': 'q',
        's': 's', 'p': 'p'}
COLOURED = {'red': 'r', 'green': 'z', 'blue': 'n', 'orange': 'i',
            'gold': 'g', 'yellow': 'k', 'purple': 'q', 'gray': 'd',
            'grey': 'd'}
ESC = '\x1b'
# the names a page's quest and mission links give, as inline() meets them
LINKED = []
# the zones a page links to, by name, as inline() meets them
ZONES = []
MAP_PICTURE = re.compile(r'^(.*?)[ _-]+map(\d*)\.\w+$', re.I)
GRID = re.compile(r'\(([A-Z]-\d\d?(?:/\d\d?)?)\)')


def fields(text):
    """Fields split at '|' outside braces."""
    out, cur, depth, i = [], [], 0, 0
    while i < len(text):
        ch = text[i]
        if ch == '\\' and i + 1 < len(text):
            cur.append(text[i:i + 2])
            i += 2
            continue
        depth += ch == '{'
        depth -= ch == '}' and depth > 0
        if ch == '|' and depth == 0:
            out.append(''.join(cur))
            cur = []
        else:
            cur.append(ch)
        i += 1
    out.append(''.join(cur))
    return out


def unescape(text):
    return re.sub(r'\\(.)', r'\1', text)


def plain_part(text, colour):
    """Text, its grid squares ("(H-5)") coloured."""
    back = ESC + colour
    return GRID.sub(lambda m: f'{ESC}c({m.group(1)}){back}', text)


def inline(text, colour='t'):
    """A line's markup as text with colour codes (ESC and a letter)."""
    out, buf, i = [], [], 0

    def flush():
        if buf:
            out.append(plain_part(''.join(buf), colour))
            buf.clear()

    while i < len(text):
        ch = text[i]
        if ch == '\\' and i + 1 < len(text):
            buf.append(text[i + 1])
            i += 2
        elif text.startswith('**', i) or text.startswith('__', i):
            i += 2
        elif ch == '{':
            j = i + 1
            while j < len(text) and text[j] != '}':
                j += 2 if text[j] == '\\' else 1
            body = text[i + 1:j]
            i = j + 1
            flush()
            if body == 'br':
                out.append('\n')
            elif body in ('R', 'E'):
                out.append(f"{ESC}{body}[{'Rare' if body == 'R' else 'Ex'}]"
                           f'{ESC}{colour}')
            elif body.startswith('@i:'):
                f = fields(body[3:])
                if len(f) > 1 and f[1].strip().isdigit():
                    out.append(f'{ESC}I{int(f[1]) & 0xFFFF:04x}')
            elif body.startswith('@'):
                continue
            elif body.startswith('c='):
                m = re.match(r'c=([^:]+):(.*)$', body, re.S)
                if m:
                    tint = COLOURED.get(m.group(1), 'g')
                    out.append(f'{ESC}{tint}'
                               f'{unescape(m.group(2))}{ESC}{colour}')
            else:
                m = re.match(r'([A-Za-z]):(.*)$', body, re.S)
                f = fields(m.group(2)) if m else [body]
                kind = LINK.get(m.group(1), 'p') if m else 'p'
                if kind == 'q':
                    LINKED.append([unescape(x) for x in reversed(f) if x])
                elif kind == 'z':
                    ZONES.append(unescape(f[1] if len(f) > 1 and f[1]
                                          else f[0]))
                out.append(f'{ESC}{kind}{unescape(f[0])}{ESC}{colour}')
        else:
            buf.append(ch)
            i += 1
    flush()
    return ''.join(out)


def line(kind, depth, text=''):
    """A page's line: its kind, its depth as a digit, its text."""
    return kind + chr(ord('0') + min(depth, 9)) + text.replace('\n', ' ')


def head_lines(pairs):
    """An infobox's fields as lines, its name left out."""
    return [line('k', 0, f'{key}\t{inline(value)}') for key, value in pairs
            if key != 'Name' and value and value != 'None']


def page_lines(page):
    """A page as the 3DS's lines (platforms/3ds/zone_main.c's guide)."""
    meta = page.get('meta') or {}
    order = list(page.get('meta_order') or [])
    order += sorted(k for k in meta if k not in order)
    out = head_lines((k, meta[k]) for k in order if k in meta)
    numbers, tab, boxed, counted = {}, '', 0, {}
    BULLETS.clear()
    for raw in str(page.get('body') or '').split('\n'):
        m = re.match(r'^(:*)([*+]+) (.*)$', raw)
        if m and len(m.group(2)) == 1 and not boxed:
            counted[tab] = counted.get(tab, 0) + 1
            text = ICON.sub('', inline(m.group(3)))
            BULLETS[(tab, counted[tab])] = (
                len(out), re.sub(r'[^a-z0-9]+', ' ', text.lower()).lstrip(),
                ascii_text(text))
        if m:
            depth = len(m.group(1)) + len(m.group(2)) - 1
            if m.group(2)[0] == '+':
                numbers[depth] = numbers.get(depth, 0) + 1
                numbers = {d: n for d, n in numbers.items() if d <= depth}
                out.append(line('o', depth,
                                f'{numbers[depth]}. {inline(m.group(3))}'))
            else:
                out.append(line('b', depth, inline(m.group(3))))
            continue
        numbers = {}
        if not raw:
            continue
        if raw.startswith('|'):
            cells = fields(raw[1:])
            header = cells[0].startswith('^')
            if header:
                cells[0] = cells[0][1:]
            cells = [inline(re.sub(r'^~\w*~', '', c)) for c in cells]
            out.append(line('u' if header else 't', 0, '\t'.join(cells)))
        elif raw == '@tabs' or raw == '@end':
            tab = ''
            continue
        elif raw.startswith('@tab '):
            f = fields(raw[5:])
            tab = unescape(f[0])
            out.append(line('T', 0, ' '.join(unescape(x) for x in f if x)))
        elif raw.startswith('@head '):
            f = fields(raw[6:])
            out += head_lines([(unescape(f[0]), '|'.join(f[1:]))])
        elif re.match(r'^=\d ', raw):
            out.append(line('h', int(raw[1]), inline(raw[3:])))
        elif raw.startswith('>'):
            out.append(line('s', 0, inline(raw[1:])))
        elif raw == '----':
            out.append(line('r', 0))
        elif raw.startswith('!'):
            f = fields(raw[1:])
            m = MAP_PICTURE.match(unescape(f[0]))
            if m:
                out.append(line('M', 0,
                                f'{m.group(1)}\t{int(m.group(2) or 1)}'))
                continue
            caption = inline(f[2]) if len(f) > 2 and f[2] else \
                unescape(f[0]).rsplit('.', 1)[0]
            out.append(line('f', 0, caption))
        elif raw.startswith('['):
            boxed += 1
            out.append(line('x', 0, inline(raw[1:])))
        elif raw == ']':
            boxed = max(0, boxed - 1)
            out.append(line('r', 0))
        else:
            out.append(line('p', 0, inline(raw.lstrip('\\'))))
    return out


def folded(name):
    """A name as links are matched by: lower case, letters and digits."""
    name = re.sub(r'\s*\((quest|mission)\)$', '', str(name), flags=re.I)
    return re.sub(r'[^a-z0-9]', '', ascii_text(name).lower())


def entry_names(folder):
    """Each quest's and mission's names (the game's and Chronicle's), to
    the (kind, area, number) they are."""
    out = {}
    for kind, table in ((0, MISSIONS), (1, QUESTS)):
        cat = 'mission' if kind == 0 else 'quest'
        for k, (key, _, maps_file) in enumerate(table):
            names = load(folder, 'maps', cat + 's', maps_file + '.lua')
            meta = load(folder, 'meta', cat + 's', key + '.lua')
            pairs = [(v, n) for n, v in names.items() if isinstance(n, int)]
            pairs += [(n, m.get('id')) for n, m in meta.items()
                      if isinstance(m, dict) and isinstance(m.get('id'), int)]
            for name, number in pairs:
                out.setdefault(folded(name), (kind, k, number))
    return out


def links_line(names, own):
    """The page's links as a line: L, 0, then kind,area,number;... ."""
    seen, out = {own}, []
    for tries in LINKED:
        for name in tries:
            to = names.get(folded(name))
            if to:
                if to not in seen:
                    seen.add(to)
                    out.append(','.join(str(v) for v in to))
                break
    return line('L', 0, ';'.join(out)) if out else None


def zones_line():
    """The zones the page links to, each once: Z, 0, then names by ";"."""
    out = []
    for name in ZONES:
        if name and name not in out:
            out.append(name)
    return line('Z', 0, ';'.join(out)) if out else None


BULLETS_OF = {}


def build_pages(folder):
    """chronicle_pages.bin: each page an entry has, by kind, area, id."""
    index = load(folder, 'pages', 'index.lua')
    names = entry_names(folder)
    which = {}
    for kind, table in ((0, MISSIONS), (1, QUESTS)):
        for k, (key, _, _) in enumerate(table):
            which[('mission' if kind == 0 else 'quest', key)] = (kind, k)
    found = []
    for name, path in index.items():
        cat, area, number = str(name).split('|')
        if (cat, area) not in which or not number.isdigit():
            continue
        page = load(folder, *str(path).split('/'))
        if not page:
            continue
        LINKED.clear()
        ZONES.clear()
        lines = page_lines(page)
        before = len(lines)
        for extra in (zones_line(),
                      links_line(names, (*which[(cat, area)], int(number)))):
            if extra:
                lines.insert(0, extra)
        BULLETS_OF[(*which[(cat, area)], int(number))] = {
            k: (v[0] + len(lines) - before, v[1], v[2])
            for k, v in BULLETS.items()}
        text = ascii_text('\n'.join(lines)).encode('ascii')
        found.append((*which[(cat, area)], int(number), text))
    found.sort()
    head = 8 + 4
    at = head + 12 * len(found)
    table, body = bytearray(), bytearray()
    for kind, k, number, text in found:
        table += struct.pack('<BBHII', kind, k, number, at + len(body),
                             len(text))
        body += text
    return MAGIC_PAGES + struct.pack('<I', len(found)) + table + body, \
        len(found)


# ---------------------------------------------------------------- steps
# Chronicle's step mappings (progress/<cat>s/<area>/<id>.lua, read by its
# core/progress_engine.lua): which game events prove which step of a
# walkthrough done. Matcher kinds, as the 3DS numbers them.
MATCH = {'event': 1, 'zonein': 2, 'ki': 3, 'ki_have': 4, 'item': 5,
         'item_have': 6, 'chat': 7, 'quest': 8, 'mission': 9, 'word': 10}
STEP_KIND = {None: 0, 'optional': 1, 'branch': 2, 'note': 3, 'post': 4}
LINES = {k: i for i, (k, _, _) in enumerate(MISSIONS)}
M_INFERRED, M_RUN1, M_EQ, M_MIN, M_MAX = 1, 2, 4, 8, 16
ANY16, ANY32 = 0xFFFF, 0xFFFFFFFF


def tri(v):
    """nil, false, true as 0, 1, 2."""
    return 0 if v is None else 2 if v else 1


def matcher(m, step_at, strings):
    """A matcher's 52 bytes (platforms/3ds/progress.c's struct match)."""
    kind = MATCH.get(m.get('t'), 0)
    flags = (M_INFERRED if m.get('conf') == 'inferred' else 0) | \
        (M_RUN1 if m.get('run1') else 0)
    eq, low, high = m.get('eq'), m.get('min'), m.get('max')
    flags |= (M_EQ if eq is not None else 0) | \
        (M_MIN if low is not None else 0) | (M_MAX if high is not None else 0)
    pmask, params = 0, [0] * 8
    for k, v in (m.get('p') or {}).items():
        if isinstance(k, int) and 0 <= k < 8 and isinstance(v, int):
            pmask |= 1 << k
            params[k] = v
    tris = tri(m.get('gained')) | tri(m.get('have')) << 2 | \
        tri(m.get('current')) << 4 | tri(m.get('completed')) << 6
    item = (1 if m.get('gained') else 0) | (2 if m.get('lost') else 0)
    pattern = strings(str(m.get('re', '')).lower()) if kind == 7 else 0
    return struct.pack(
        '<BBbBHHIBBBBiii8iI', kind, flags,
        step_at.get(m.get('after'), -1),
        int(m['nib']) & 0xFF if m.get('nib') is not None else 0xFF,
        int(m['zone']) & 0xFFFF if m.get('zone') is not None else ANY16,
        int(m['event']) & 0xFFFF if m.get('event') is not None else ANY16,
        int(m['id']) & ANY32 if m.get('id') is not None else ANY32,
        LINES.get(m.get('line'), 0xFF), pmask, tris, item,
        int(eq or 0), int(low or 0), int(high or 0), *params, pattern)


def matchers(items, step_at, strings):
    items = [m for m in items or [] if isinstance(m, dict)]
    return bytes([len(items)]) + b''.join(
        matcher(m, step_at, strings) for m in items)


def mapping(m, bullets, strings):
    """One entry's mapping as the 3DS reads it; bullets: (tab, n) to its
    page line and its text, folded."""
    steps = [x for x in m.get('steps') or [] if isinstance(x, dict)]
    step_at = {x.get('id'): i for i, x in enumerate(steps)}
    groups = ['main']
    for x in steps:
        if (x.get('group') or 'main') not in groups:
            groups.append(x.get('group') or 'main')
    for g in (m.get('groups') or {}):
        if g not in groups:
            groups.append(g)
    rep = m.get('repeatable') or {}
    out = struct.pack('<BBbBB', len(steps), len(groups),
                      step_at.get(m.get('completes'), -1),
                      1 if rep else 0, 0)
    out += matchers(m.get('known'), step_at, strings)
    for g in groups:
        gd = (m.get('groups') or {}).get(g) or {}
        out += struct.pack('<b', step_at.get(gd.get('silent_until'), -1))
        out += matchers(gd.get('start'), step_at, strings)
    for part in ('restart', 'skip'):
        ids = [step_at[x] for x in rep.get(part) or [] if x in step_at]
        out += bytes([len(ids)] + ids)
    for x in steps:
        at = x.get('at') or {}
        found = bullets.get((at.get('tab') or '', at.get('n')))
        line_at, text = -1, ''
        if found and found[1].startswith(at.get('fp') or ''):
            line_at, text = found[0], found[2]
        count = x.get('count') or {}
        implies = [step_at[j] for j in x.get('implies') or [] if j in step_at]
        out += struct.pack('<BbBhHHI', STEP_KIND.get(x.get('kind'), 0),
                           step_at.get(x.get('with'), -1),
                           groups.index(x.get('group') or 'main'), line_at,
                           int(count.get('item') or 0) & 0xFFFF,
                           int(count.get('need') or 0) & 0xFFFF,
                           strings(text))
        out += bytes([len(implies)] + implies)
        out += matchers(x.get('done'), step_at, strings)
        out += matchers(x.get('reach'), step_at, strings)
    return out


def wants(m, found):
    """What the mapping m can use, into found's sets."""
    lists = [m.get('known') or []]
    lists += [(g or {}).get('start') or [] for g in (m.get('groups') or
                                                     {}).values()]
    for x in m.get('steps') or []:
        lists += [x.get('done') or [], x.get('reach') or []]
    for items in lists:
        for x in items:
            t = x.get('t')
            if t in ('ki', 'ki_have'):
                found['ki'].add(x.get('id'))
            elif t in ('item', 'item_have'):
                found['item'].add(x.get('id'))
            elif t == 'event':
                found['event'].add((x.get('zone') or 0) << 16 |
                                   (x.get('event') or 0))
            elif t == 'zonein' and x.get('event') is not None:
                found['zonein'].add((x.get('zone') or 0) << 16 |
                                    x['event'])
            elif t == 'chat':
                found['chat'].add(str(x.get('re', '')).lower())


def build_steps(folder, bullets_of):
    """chronicle_steps.bin, from the mappings and the pages' bullets."""
    index = load(folder, 'progress', 'index.lua')
    which = {}
    for kind, table in ((0, MISSIONS), (1, QUESTS)):
        for k, (key, _, _) in enumerate(table):
            which[('mission' if kind == 0 else 'quest', key)] = (kind, k)
    strings = Strings()
    found = {'ki': set(), 'item': set(), 'event': set(), 'zonein': set(),
             'chat': set()}
    rows = []
    for name in index:
        cat, area, number = str(name).split('|')
        if (cat, area) not in which or not number.isdigit():
            continue
        m = load(folder, 'progress', cat + 's', area, number + '.lua')
        if not isinstance(m, dict) or not m.get('steps'):
            continue
        key = (*which[(cat, area)], int(number))
        wants(m, found)
        rows.append((key, mapping(m, bullets_of.get(key, {}), strings)))
    rows.sort()
    sets = [sorted(int(v) for v in found[k] if isinstance(v, int))
            for k in ('ki', 'item', 'event', 'zonein')]
    chat = sorted(strings(p) for p in found['chat'] if p)
    head = MAGIC_STEPS + struct.pack('<I6I', len(rows), *map(len, sets),
                                     len(chat), 0)
    for values in sets:
        head += struct.pack(f'<{len(values)}I', *values)
    head += struct.pack(f'<{len(chat)}I', *chat)
    at = len(head) + 12 * len(rows)
    table, body = bytearray(), bytearray()
    for (kind, k, number), blob in rows:
        table += struct.pack('<BBHII', kind, k, number, at + len(body),
                             len(blob))
        body += blob
    head = bytearray(head)
    struct.pack_into('<I', head, 32, at + len(body))
    return bytes(head) + table + body + strings.blob, len(rows)


# ---------------------------------------------------------------- records
# Chronicle's Records of Eminence (roe/index.lua, read from the game by its
# tools/gen_roe.py, and roe/cNN.lua): the menu's categories, their
# sub-categories and objectives, each objective's goal, rewards and the
# gates that keep it hidden (a gate: its kind << 16 | its value).
ROE_RECORDS = 4096


def build_roe(folder):
    """chronicle_roe.bin, as platforms/3ds/zone_main.c's Records read it."""
    index = load(folder, 'roe', 'index.lua')
    if not index:
        return b'', 0
    names = Strings()
    which = {}
    for kind, table in ((0, MISSIONS), (1, QUESTS)):
        for k, (key, _, _) in enumerate(table):
            which[('mission' if kind == 0 else 'quest', key)] = (kind, k)
    gates = []

    def gate_list(values):
        at = len(gates)
        gates.extend(int(v) & ANY32 for v in values or [])
        return at, len(gates) - at

    cats, subs, listed = bytearray(), bytearray(), []
    texts = {}
    for c in index.get('cats') or []:
        texts.update(load(folder, *str(c.get('f', '')).split('/')) or {})
        at, n = gate_list(c.get('g'))
        cats += struct.pack('<IHHIB3x', names(c.get('n', '')), len(subs) // 16,
                            len(c.get('subs') or []), at, n)
        for sub in c.get('subs') or []:
            ids = [int(i) for i in sub.get('o') or [] if isinstance(i, int)]
            at, n = gate_list(sub.get('g'))
            subs += struct.pack('<IHHIB3x', names(sub.get('n', '')),
                                len(listed), len(ids), at, n)
            listed += ids
    records = bytearray(40 * ROE_RECORDS)
    extra = index.get('extra') or {}
    for rid in range(ROE_RECORDS):
        more = list(extra.get(rid) or []) + [None, None]
        name = (index.get('name') or {}).get(rid) or more[0]
        if not name:
            continue
        goal = (index.get('goal') or {}).get(rid) or more[1] or 1
        t = texts.get(rid) or {}
        at, n = gate_list((index.get('gates') or {}).get(rid))
        link = str(t.get('w', '')).split('|')
        lk, lw, lid = 0xFF, 0xFF, 0
        if len(link) == 3 and (link[0], link[1]) in which and \
                link[2].isdigit():
            (lk, lw), lid = which[(link[0], link[1])], int(link[2])
        struct.pack_into('<8IBBBBH2x', records, 40 * rid, names(name),
                         names(t.get('d', '')), int(goal),
                         int(t.get('s') or 0), int(t.get('x') or 0),
                         int(t.get('c') or 0), int(t.get('a') or 0), at, n,
                         1 if (index.get('rep') or {}).get(rid) else 0,
                         lk, lw, lid)
    head = MAGIC_ROE + struct.pack('<HHII', len(cats) // 16, len(subs) // 16,
                                   len(listed), len(gates))
    body = bytes(cats) + bytes(subs) + \
        struct.pack(f'<{len(listed)}H', *listed) + \
        struct.pack(f'<{len(gates)}I', *gates) + bytes(records)
    return head + body + names.blob, len(listed)


# ---------------------------------------------------------------- crests
# Chronicle's assets/: a picture for each story and quest area (by its
# key), and the Records' trophy, in cells of CREST texels, CREST_ROW a row.
CREST, CREST_ROW = 32, 8


def build_crests(folder):
    """chronicle_crests.bin: "XC3K0001", the texture's width and height
    (16 bits each), each story's cell then each quest area's (16 bytes
    each, 0xFF none) and the Records' (a byte), 7 bytes not used, then
    the texture: RGBA4, tiled (tools/zone3ds.py)."""
    from PIL import Image  # pylint: disable=import-outside-toplevel
    files = {}
    folder_assets = os.path.join(folder, 'assets')
    if not os.path.isdir(folder_assets):
        return b''
    for name in sorted(os.listdir(folder_assets)):
        stem, ext = os.path.splitext(name)
        if ext.lower() in ('.png', '.jpg', '.jpeg'):
            files[stem.lower()] = os.path.join(folder_assets, name)
    keys = sorted(files)
    width, height = CREST * CREST_ROW, CREST * ((len(keys) + 7) // 8)
    height = max(8, 1 << (height - 1).bit_length())
    sheet = Image.new('RGBA', (width, height), (0, 0, 0, 0))
    cell = {}
    for k, key in enumerate(keys):
        with Image.open(files[key]) as im:
            pic = im.convert('RGBA').resize((CREST, CREST), Image.LANCZOS)
        sheet.paste(pic, (k % CREST_ROW * CREST, k // CREST_ROW * CREST))
        cell[key] = k
    rows = [[sheet.getpixel((x, y)) for x in range(width)]
            for y in range(height)]
    table = bytearray([0xFF] * 33)
    for kind, areas in ((0, MISSIONS), (1, QUESTS)):
        for k, (key, _, _) in enumerate(areas):
            table[16 * kind + k] = cell.get(key, 0xFF)
    table[32] = cell.get('trophy', 0xFF)
    return MAGIC_CRESTS + struct.pack('<HH', width, height) + bytes(table) + \
        bytes(7) + zone3ds.tile(rows, True)


# ---------------------------------------------------------------- short
# The top screen's pin shows "Next: " and a step in the small font, on
# two lines PIN_W wide (a step's count, when it has one, goes after it on
# the same lines). A step too long for that gets a
# short form, made by SHORTER's rewrites in turn until it fits, then by
# keeping its first sentence, and last by cutting it at a word with
# "...". SHORT_FIXES holds the short forms written by hand, for those
# the rules make wrong. The walkthrough page keeps the whole text.
PIN_W = 236
PIN_HEAD = 'Next: '
FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..',
                    'host', 'ui', 'datui.c')
SHORTER = (
    (r'^\(Optional\):? ', 'Opt: '),
    (r'\b(?:Go back|Return|Head back) to (?:speak|talk) (?:to|with) ',
     'Back to '),
    (r'\b(?:Speak|Talk) (?:to|with) ', 'Talk to '),
    (r'\bReturn to ', 'Back to '),
    (r'\b(?:Travel|Head|Go|Make your way|Proceed) (?:over )?to ', 'To '),
    (r'\bin order to\b', 'to'),
    (r'\b(?:Then|Next|Finally|Afterwards|Now),? ', ''),
    (r'\bExamine\b', 'Check'),
    (r'\bthe (?:key[- ]item|KI) ', 'KI '),
    (r'\b(?:a |an |the )?key[- ]items?\b', 'KI'),
    (r'\bHome Point #', 'HP#'),
    (r'\bSurvival Guide\b', 'SG'),
    (r'\b(?:to view|to watch|for|to trigger|to see) (?:a |the )?'
     r'(?:short |final |new |another )?cutscenes?\b', '(CS)'),
    (r'\bcutscenes?\b', 'CS'),
    (r',? (?:to receive|to obtain|and receive|and obtain|for) '
     r'(?:your |a |the )?(?:final )?reward\b', ' for reward'),
    (r'(?<!have) (?:to|and) (?:receive|obtain)\b', ' for'),
    (r'\blocated (?:at|in|on)\b', 'at'),
    (r'\bapproximately\b', '~'),
    (r'\bAht Urhgan Whitegate\b', 'Whitegate'),
    (r' and ', ' & '),
    (r'\s*\((?![^()]*\b[A-Z](?:/[A-Z])?-?\d)[^()]*\)', ''),
    (r'\b(North|South|East|West)ern (?=[A-Z])', lambda m:
     m.group(1)[0] + '. '),
    (r', (?:which|where|so that|because) [^,.]*', ''),
    (r'\b(?:the|a|an) ', ''),
)
SHORT_FIXES = {}


def font_widths():
    """The small font's advance for each character, as the 3DS's
    ui_small_width counts them (host/ui/datui.c's GLYPHS: w - 1)."""
    text = open(FONT, encoding='utf-8').read()
    out = {}
    for m in re.finditer(r"\{ '(\\?.)', \d+, \d+, (\d+), \d+, \d+ \}",
                         text):
        c = m.group(1)[-1]
        out[c] = int(m.group(2)) - 1
    return out


class Fit:
    """Whether a step fits the pin, as platforms/3ds/zone_main.c lays it
    out: its first line broken at a space, its second cut short."""

    def __init__(self):
        self.w = font_widths()

    def width(self, s):
        return sum(self.w.get(c, 4) for c in s)

    def __call__(self, step):
        s = PIN_HEAD + step
        if self.width(s) <= PIN_W:
            return True
        fit = space = 0
        for k in range(1, len(s) + 1):
            if self.width(s[:k]) > PIN_W:
                break
            fit = k
            if k < len(s) and s[k] == ' ':
                space = k
        rest = s[space or fit:].lstrip(' ')
        return self.width(rest) <= PIN_W


def shorten(text, fits):
    """text's short form and how it was made: 'fits' (none needed),
    'fixed', 'rules', 'sentence' or 'cut'."""
    if fits(text):
        return text, 'fits'
    if text in SHORT_FIXES:
        return SHORT_FIXES[text], 'fixed'
    s = text
    for pattern, by in SHORTER:
        t = re.sub(r'\s+', ' ', re.sub(pattern, by, s)).strip()
        # a step that was all a remark in brackets stays as it was
        if len(t) < 12:
            continue
        s = t[:1].upper() + t[1:]
        if fits(s):
            return s, 'rules'
    first = re.split(r'(?<=[a-z]{3}[.!]) ', s, maxsplit=1)[0]
    if first != s and fits(first):
        return first, 'sentence'
    # its last clauses left out, if what stays says enough
    parts = first.split(', ')
    while len(parts) > 1:
        parts.pop()
        kept = ', '.join(parts)
        if fits(kept) and good_end(kept) and len(kept.split()) >= 5 and \
                kept.count('(') == kept.count(')'):
            return kept, 'sentence'
    words = first.split(' ')
    while len(words) > 1 and (not fits(' '.join(words) + '...') or
                              not good_end(' '.join(words))):
        words.pop()
    return ' '.join(words).rstrip(',;:') + '...', 'cut'


def good_end(s):
    """Whether s may end there: not on a word that leads to another."""
    last = s.rstrip(',;:').rsplit(' ', 1)[-1].lower()
    return last not in ('to', 'for', 'of', 'in', 'at', 'on', 'with', '&',
                        'the', 'a', 'an', 'from', 'into', 'by', 'and',
                        'or', 'near', 'then', 'is', 'are', 'you', 'your')


def fnv1a(s):
    """The hash the 3DS looks a step up by (platforms/3ds/chronicle.c)."""
    h = 0x811C9DC5
    for b in s.encode('latin-1'):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def step_texts(out):
    """Every step's text in out's chronicle.bin and chronicle_steps.bin."""
    found = []
    with open(os.path.join(out, 'chronicle.bin'), 'rb') as f:
        d = f.read()
    at_steps, at_strings = struct.unpack_from('<2I', d, 8 + 4 + 4 + 12)
    for k in range((at_strings - at_steps) // 4):
        o = at_strings + struct.unpack_from('<I', d, at_steps + 4 * k)[0]
        found.append(d[o:d.index(b'\0', o)].decode('latin-1'))
    with open(os.path.join(out, 'chronicle_steps.bin'), 'rb') as f:
        d = f.read()
    # its watched key items, items, events and zone-ins, then the chat
    # patterns, which are not steps
    counts = struct.unpack_from('<5I', d, 12)
    at = struct.unpack_from('<I', d, 32)[0]
    first = 36 + 4 * sum(counts[:4])
    patterns = set(struct.unpack_from(f'<{counts[4]}I', d, first))
    o = at
    for x in d[at:].split(b'\0'):
        if x and o - at not in patterns:
            found.append(x.decode('latin-1'))
        o += len(x) + 1
    return sorted(set(found))


def build_short(out):
    """chronicle_short.bin: MAGIC_SHORT, how many (32 bits), then each
    step's FNV-1a hash and where its short form starts (32 bits each),
    by hash, then the short forms, each ending in a zero. Also how many
    steps each way of shortening took."""
    fits = Fit()
    made, how = {}, {}
    for text in step_texts(out):
        short, way = shorten(text, fits)
        how[way] = how.get(way, 0) + 1
        if way != 'fits':
            made[fnv1a(text)] = short
    table, blob = bytearray(), bytearray()
    for h in sorted(made):
        table += struct.pack('<2I', h, len(blob))
        blob += made[h].encode('latin-1') + b'\0'
    head = MAGIC_SHORT + struct.pack('<I', len(made))
    return bytes(head + table + blob), how


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('chronicle', nargs='?')
    ap.add_argument('--out', required=True)
    ap.add_argument('--short-only', action='store_true',
                    help='only the short steps, from --out\'s built files')
    args = ap.parse_args()
    if args.short_only:
        write_short(args.out)
        return
    if not args.chronicle:
        ap.error('the chronicle folder is needed')
    blob, n = build(args.chronicle)
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, 'chronicle.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'{n} entries, {len(blob) // 1024} KB in {path}')
    blob, n = build_pages(args.chronicle)
    path = os.path.join(args.out, 'chronicle_pages.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'{n} pages, {len(blob) // 1024} KB in {path}')
    blob, n = build_steps(args.chronicle, BULLETS_OF)
    path = os.path.join(args.out, 'chronicle_steps.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'{n} step mappings, {len(blob) // 1024} KB in {path}')
    blob, n = build_roe(args.chronicle)
    path = os.path.join(args.out, 'chronicle_roe.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'{n} listed records, {len(blob) // 1024} KB in {path}')
    blob = build_crests(args.chronicle)
    path = os.path.join(args.out, 'chronicle_crests.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'crests, {len(blob) // 1024} KB in {path}')
    write_short(args.out)


def write_short(out):
    blob, how = build_short(out)
    path = os.path.join(out, 'chronicle_short.bin')
    with open(path, 'wb') as f:
        f.write(blob)
    print(f'short steps in {path}: ' +
          ', '.join(f'{n} {way}' for way, n in sorted(how.items())))


if __name__ == '__main__':
    main()
