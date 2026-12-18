"""Monsters' own sounds as they attack, are hit and die, for the 3DS client.

  py -3.12 tools/sounds3ds.py <game folder> --out <folder>

A monster's model file (tools/model3ds.py) has its own sounds: each a
chunk (type 0x3D) that starts "SeSep" and names an effect by number (32
bits at +8 in it; tools/audio3ds.py's se/<number>.spw). Its schedulers
(type 7) say when each plays. A scheduler's entries start at +0x40, each
its kind (byte 0), its size in words (byte 1), when it starts (16 bits
at +4, sixtieths of a second) and a chunk's name at +8. The kinds read
here:

  0x03       start the scheduler named, at its start
  0x57       start the scheduler named, or play the sound named
  0x0A       play the sound named
  0x3D 0x3E  around a choice: one of the entries between them, at random
  0x50       in a choice, the choice of no sound

Attacking is the scheduler "atk0", being hit "damg" and dying "dead".
Each runs others: "vatk", "vdam" and "vded" choose one of the monster's
voices.

A player's voice is its race's and face's: 32 files a race, one a face,
from VOICES (by race, 1 to 8), each with its own "vatk", "vdam" and
"vded". Faces two apart in hair only share one.

  <out>/monster_sounds.bin   "XM3S0001", how many, then each by model
      number (a player's voice: 0x8000, its race times 32 and its face):
      the model (16 bits), what it does (8 bits: 0 attacks, 1
      is hit, 2 dies), how many sounds to choose from (8 bits), its
      start (16 bits), two zero bytes, then CHOICES sounds' numbers (32
      bits each; 0 for no sound)

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat3ds as xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

SOUND, SCHEDULER = 0x3D, 7
RUN, RUN_OR_PLAY, PLAY = 0x03, 0x57, 0x0A
CHOOSE, CHOSEN, SILENT = 0x3D, 0x3E, 0x50
ACTIONS = ('atk0', 'damg', 'dead')
VOICE_ACTIONS = ('vatk', 'vdam', 'vded')
VOICES = (7080, 10256, 13432, 16608, 19784, 22952, 23184, 26360)
FACES = 32
VOICE = 0x8000
CHOICES = 8
DEPTH = 4


def file_of(model):
    """The file number of a model (tools/model3ds.py's ranges)."""
    for first, base in model3ds.RANGES:
        if model >= first:
            return base + model - first
    return None


def entries(block):
    """(kind, start, name) of each of a scheduler's entries."""
    out, at = [], 0x40
    while at + 4 <= len(block) and block[at + 1]:
        e = block[at:at + block[at + 1] * 4]
        start = struct.unpack_from('<H', e, 4)[0] if len(e) >= 6 else 0
        name = e[8:12].decode('latin-1') if len(e) >= 12 else ''
        out.append((block[at], start, name))
        at += block[at + 1] * 4
    return out


def events(schedulers, sounds, name, start=0, depth=0):
    """(start, the sounds to choose from) of what a scheduler plays."""
    out, choosing, choice = [], False, (0, [])
    if depth > DEPTH or name not in schedulers:
        return out
    for kind, at, what in entries(schedulers[name]):
        if kind == CHOOSE:
            choosing, choice = True, (start + at, [])
        elif kind == CHOSEN and choosing:
            if any(choice[1]):
                out.append(choice)
            choosing = False
        elif kind == SILENT and choosing:
            choice[1].append(0)
        elif kind in (PLAY, RUN_OR_PLAY) and what in sounds:
            if choosing:
                choice[1].append(sounds[what])
            else:
                out.append((start + at, [sounds[what]]))
        elif kind in (RUN, RUN_OR_PLAY):
            out += events(schedulers, sounds, what, start + at, depth + 1)
    return out


def model_sounds(data, actions=ACTIONS):
    """Each action's (start, the sounds to choose from), by actions."""
    schedulers, sounds = {}, {}
    for at, name, kind, size in xidat.chunks(data):
        if kind == SCHEDULER:
            schedulers[name] = data[at + 16:at + size]
        elif kind == SOUND and data[at + 16:at + 21] == b'SeSep':
            sounds[name] = struct.unpack_from('<I', data, at + 24)[0]
    return [events(schedulers, sounds, a) for a in actions]


def all_sounds(files):
    """(number, each action's sounds) of each model, then each voice."""
    for model in range(model3ds.MODELS):
        path = files.path(file_of(model))
        if path and os.path.exists(path):
            with open(path, 'rb') as f:
                yield model, model_sounds(f.read())
    for race, first in enumerate(VOICES, 1):
        for face in range(FACES):
            path = files.path(first + face)
            if path and os.path.exists(path):
                with open(path, 'rb') as f:
                    yield (VOICE | race * FACES + face,
                           model_sounds(f.read(), VOICE_ACTIONS))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out, count, models = bytearray(), 0, set()
    rng = random.Random(0)
    for model, found in all_sounds(files):
        for action, played in enumerate(found):
            for start, choices in played:
                if len(choices) > CHOICES:
                    choices = rng.sample(choices, CHOICES)
                out += struct.pack('<H2BH2x', model, action, len(choices),
                                   start)
                out += struct.pack(f'<{CHOICES}I', *choices,
                                   *[0] * (CHOICES - len(choices)))
                count += 1
                models.add(model)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, 'monster_sounds.bin'), 'wb') as f:
        f.write(b'XM3S0001' + struct.pack('<I', count) + out)
    print(f'{count} sounds for {len(models)} models in {args.out}')


if __name__ == '__main__':
    main()
