"""The macro library and job icons for the 3DS client, from slashmacros.com.

  py -3.12 tools/macros3ds.py --out <folder>

slashmacros.com lists ready-made FFXI macros by job. Its game page
carries every macro in its Next.js data (__NEXT_DATA__): a title, a
description, the lines and the job's slug, or none for a macro any job
can use. Each job has a 64 by 64 pixel-art icon. What is fetched is
kept under build/macros/cache, so a second run fetches nothing.

The output is fetched content for the player's own card, as the game's
data is: it is never committed or shared.

  <out>/macrolib.txt  name=value lines: each macro starts with "job="
                      (the game's job number, 0 for any job), then
                      "title=", "desc=" and up to six "line="
  <out>/jobicons.bin  "XJ3I0001", the texture's width, height and cell
                      size (32-bit each), then one RGBA4 texture in the
                      PICA200's tiles (tools/zone3ds.py's tile()): a
                      grid of CELL by CELL icons, cell n job n's and
                      cell 0 the game's own icon
"""

import argparse
import io
import json
import os
import re
import struct
import time
import unicodedata
import urllib.request

from PIL import Image

import zone3ds

SITE = 'https://slashmacros.com'
GAME = SITE + '/game/final-fantasy-xi'
ICONS = SITE + '/images/games/final-fantasy-xi/'
AGENT = 'Mozilla/5.0 (compatible; xi-macros)'
CACHE = os.path.join('build', 'macros', 'cache')
CELL, COLS, ROWS = 32, 8, 4
LINES = 6

# The game's job numbers, by the site's slugs
JOBS = {
    'warrior': 1, 'monk': 2, 'white-mage': 3, 'black-mage': 4,
    'red-mage': 5, 'thief': 6, 'paladin': 7, 'dark-knight': 8,
    'beastmaster': 9, 'bard': 10, 'ranger': 11, 'samurai': 12,
    'ninja': 13, 'dragoon': 14, 'summoner': 15, 'blue-mage': 16,
    'corsair': 17, 'puppetmaster': 18, 'dancer': 19, 'scholar': 20,
    'geomancer': 21, 'rune-fencer': 22,
}

# The 3DS font has ASCII alone
PLAIN = {'—': '-', '–': '-', '‘': "'", '’': "'",
         '“': '"', '”': '"', '…': '...'}


def fetch(url, name):
    """The bytes at url, from the cache when they were fetched before."""
    path = os.path.join(CACHE, name)
    if os.path.exists(path):
        with open(path, 'rb') as f:
            return f.read()
    time.sleep(1)
    request = urllib.request.Request(url, headers={'User-Agent': AGENT})
    with urllib.request.urlopen(request, timeout=30) as reply:
        data = reply.read()
    os.makedirs(CACHE, exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)
    return data


def plain(text):
    """text in the letters the 3DS font has, on one line."""
    text = ''.join(PLAIN.get(c, c) for c in text)
    text = unicodedata.normalize('NFKD', text)
    text = ''.join(c for c in text if ' ' <= c <= '~' or c == '\n')
    return ' '.join(text.split())


def macros():
    """The game page's macros: dicts of title, description, code, class."""
    page = fetch(GAME, 'game.html').decode('utf-8')
    found = re.search(r'<script id="__NEXT_DATA__"[^>]*>(.*?)</script>',
                      page, re.S)
    if not found:
        raise SystemExit('no __NEXT_DATA__ on ' + GAME)
    return json.loads(found.group(1))['props']['pageProps']['macros']


def write_library(path, found):
    """macrolib.txt: the general macros first, then by job and title."""
    found = sorted(found, key=lambda m: (JOBS.get(m['class'] or '', 0),
                                         m['title']))
    with open(path, 'w', encoding='ascii', newline='\n') as f:
        for m in found:
            lines = [plain(x) for x in m['code'].split('\n') if x.strip()]
            f.write(f"job={JOBS.get(m['class'] or '', 0)}\n")
            f.write(f"title={plain(m['title'])}\n")
            f.write(f"desc={plain(m['description'])}\n")
            for line in lines[:LINES]:
                f.write(f'line={line}\n')
    return len(found)


def icon(slug):
    """A job's icon (or the game's, for slug None) as CELL square RGBA."""
    name = f'classes/{slug}.png' if slug else 'icon.png'
    data = fetch(ICONS + name, (slug or 'game') + '.png')
    image = Image.open(io.BytesIO(data)).convert('RGBA')
    return image.resize((CELL, CELL), Image.NEAREST)


def write_icons(path, preview=None):
    """jobicons.bin, and with preview a PNG of the grid at twice size."""
    atlas = Image.new('RGBA', (COLS * CELL, ROWS * CELL))
    for slug, job in [(None, 0)] + list(JOBS.items()):
        atlas.paste(icon(slug), (job % COLS * CELL, job // COLS * CELL))
    rows = [[atlas.getpixel((x, y)) for x in range(atlas.width)]
            for y in range(atlas.height)]
    with open(path, 'wb') as f:
        f.write(b'XJ3I0001' + struct.pack('<3I', atlas.width,
                                          atlas.height, CELL))
        f.write(zone3ds.tile(rows, True))
    if preview:
        atlas.resize((atlas.width * 2, atlas.height * 2),
                     Image.NEAREST).save(preview)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('--out', required=True)
    ap.add_argument('--preview', help='a PNG of the icons, to look at')
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    n = write_library(os.path.join(args.out, 'macrolib.txt'), macros())
    write_icons(os.path.join(args.out, 'jobicons.bin'), args.preview)
    print(f'{n} macros and {len(JOBS) + 1} icons in {args.out}')


if __name__ == '__main__':
    main()
