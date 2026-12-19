"""Quest and mission names and orders, for the 3DS client's logs.

  py -3.12 tools/quests3ds.py <game folder> --out <folder>

Each log's text is a string table ("d_msg", tools/skills3ds.py reads
them) of entries of three fields: the quest's or mission's number, its
name and what the log shows of it (its client and summary, or its
orders). A mission's number is the one the server sends for it: the
Promathia ones start at 101, Adoulin's at 110 by twos.

  <out>/logs/<log>.bin    the names, as tools/items3ds.py's items.bin
  <out>/logs/<log>d.bin   what each says, the same way

by the log's number here (LOGS: the quest areas in the server's order,
then the missions). The titles are a table of the same kind, an entry a
title by number:

  <out>/titles.bin        as items.bin

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import skills3ds  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

# (log, file): quests 0 to 10, then missions 16 on
LOGS = (
    (0, 55706),   # San d'Oria quests
    (1, 55707),   # Bastok
    (2, 55708),   # Windurst
    (3, 55709),   # Jeuno
    (4, 55710),   # Other Areas
    (5, 55711),   # Outlands
    (6, 55712),   # Aht Urhgan
    (7, 55722),   # Crystal War
    (8, 55713),   # Abyssea
    (9, 55739),   # Adoulin
    (10, 55740),  # Coalition
    (16, 55715),  # San d'Oria missions
    (17, 55716),  # Bastok
    (18, 55717),  # Windurst
    (19, 55718),  # Rise of the Zilart
    (20, 55719),  # Chains of Promathia
    (21, 55721),  # Treasures of Aht Urhgan
    (22, 55723),  # Wings of the Goddess
    (23, 55720),  # Assault
    (24, 55724),  # Campaign
    (25, 55735),  # A Crystalline Prophecy
    (26, 55736),  # A Moogle Kupo d'Etat
    (27, 55737),  # A Shantotto Ascension
    (28, 55738),  # Seekers of Adoulin
    (29, 55741),  # Rhapsodies of Vana'diel
    (30, 55742),  # The Voracious Resurgence
)
TITLES = 55704


def read_log(data):
    """A log's names and texts, by number."""
    names, texts = {}, {}
    for entry in skills3ds.entries(data):
        f = skills3ds.fields(entry)
        numbers = [v for k, v in f if k == skills3ds.NUMBER]
        words = [v for k, v in f if k == skills3ds.TEXT]
        if not numbers or not words or numbers[0] >= 0x10000:
            continue
        name = words[0]
        # the Japanese placeholders the English files keep
        if not name or not name.isascii() or not name[:1].isprintable():
            continue
        names[numbers[0]] = name
        if len(words) > 1 and words[1].isascii():
            texts[numbers[0]] = words[1]
    return names, texts


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'logs')
    os.makedirs(out, exist_ok=True)
    for log, number in LOGS:
        path = files.path(number)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            names, texts = read_log(f.read())
        skills3ds.write(os.path.join(out, f'{log}.bin'), names)
        skills3ds.write(os.path.join(out, f'{log}d.bin'), texts)
        print(f'log {log}: {len(names)} names')
    with open(files.path(TITLES), 'rb') as f:
        titles = skills3ds.zone_names(f.read())
    skills3ds.write(os.path.join(args.out, 'titles.bin'), titles)
    print(f'{len(titles)} titles')


if __name__ == '__main__':
    main()
