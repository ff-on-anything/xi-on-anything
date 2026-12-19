"""The game's battle and system messages, for the 3DS client's chat log.

  py -3.12 tools/messages3ds.py <game folder> --out <folder>

The server sends a basic message (0x029) as a number and two values. Its
text is in file 7027: every byte turned over in its top bit (xor 0x80),
then a word, then a word a message (where it starts, after the first
word). A message ends at the code 0x7F 0x31. The codes the game uses:

  0x01 0x01 0x10, 0x11      the actor's, the target's name
  0x7F 0x88 k [The /]       "The " when entity k (0 the actor, 1 the
                            target) is not a player
  0x7F 0x87 k [a/b]         a for one, b for a group: here always a
  0x7F 0x86 k [a/b]         a when value k is 1, else b
  0x12 k, 0x7F 0x97 k       value k
  0x7F 0x9B k               value k in tenths ("0.3" for 3)
  0x05 k                    word number value k of file 7021 (as the
                            check's rating; skills too)
  0x10 k, 0x16 k, 0x7F 0x8F k   a spell, an ability by value k
  0x7F 0xB4 k               an item by value k
  0x01 0x05 t 0x82 k 0x80 0x80   a name by value k (its low 7 bits)
                            from table t (0x13 and 0x14 status
                            effects, 0x27 items, 0x41 Records of
                            Eminence, 0x45 key items)
  0x87 0xB2, 0x87 0xB3      opening and closing quotes
  0x07                      a new line
  0x1F c                    a colour

File 7031, the standard messages that 0x009 and 0x053 name, is a table
of the same kind. It also has:

  0x1C k                    string k: 0 and 1 the actor's and the
                            target's names, 2 and 3 strings the message
                            carries
  0x0A k                    value k
  0x01 0x09 0x2A 0x82 a 0x80 0x80 0x82 b 0x80 0x80
                            an item by value b, counted by value a
  0x7F 0xFC, 0x7F 0xFB      a name's colour on and off
  0x17 c                    the Moogle's face: left out

File 7021 is a table of the same kind with the words. The status
effects' names are in the d_msg table 55725 (tools/skills3ds.py).

Written in tools/items3ds.py's names format, by number, the codes made
simple for the client (each k is one more than the value's number):

  1 k text 0x1F   the text when entity k is not a player
  2 k             entity k's name
  3 k             value k
  4 k a 0x1E b 0x1F   a when value k is 1, else b
  5 k, 6 k, 7 k, 8 k, 9 k   a word, item, spell, ability or status
                  effect, by value k
  0x0A            a new line
  0x0B k, 0x0C k  a Records of Eminence objective or a key item, by
                  value k
  0x0D k          string k
  0x0E k          a merit, by value k (the server's 0x0BE number: the
                  merit's halved), from game code 0x7F 0xB0 k
  0x0F k          a job point, by value k (its number), from 0x7F 0xB1 k
  0x10 k          value k in tenths, from 0x7F 0x9B k

  <out>/messages.bin, <out>/sysmes.bin, <out>/words.bin,
  <out>/statuses.bin

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import items3ds  # noqa: E402  pylint: disable=wrong-import-position
import skills3ds  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

MESSAGES, SYSTEM, WORDS, STATUSES = 7027, 7031, 7021, 55725
# what a name table's code (0x01 0x05 t) names, as the client's codes
TABLES = {0x04: 3, 0x13: 9, 0x14: 9, 0x26: 6, 0x27: 6, 0x41: 0x0B,
          0x45: 0x0C}
# value codes: the client's code for each game code
VALUES = {0x12: 3, 0x0A: 3, 0x05: 5, 0x10: 7, 0x16: 8, 0x13: 9, 0x14: 9,
          0x1C: 0x0D}
LONG_VALUES = {0x97: 3, 0xB4: 6, 0x8F: 8, 0xB0: 0x0E, 0xB1: 0x0F,
               0x9B: 0x10}


def table(data):
    """Each string of a message or word table, raw (codes kept)."""
    d = bytes(b ^ 0x80 for b in data)
    first = struct.unpack_from('<I', d, 4)[0]
    starts = [struct.unpack_from('<I', d, 4 + 4 * i)[0]
              for i in range(first // 4)] + [len(d) - 4]
    return [d[4 + a:4 + b] for a, b in zip(starts, starts[1:])]


def choice(s, at):
    """The two halves of a [a/b] at s[at], and where it ends."""
    end = s.index(b']', at)
    a, _, b = s[at + 1:end].partition(b'/')
    return a, b, end + 1


def simple(s):
    """A message's codes made the client's."""
    out, at = bytearray(), 0
    while at < len(s):
        c = s[at]
        if c == 0x7F and at + 1 < len(s):
            kind = s[at + 1]
            if kind == 0x31:
                break
            if kind in (0xFB, 0xFC):  # a name's colour: two bytes
                at += 2
                continue
            if s[at + 2:at + 3] == b'[':  # his/her: no entity number
                out += b'their'
                at = choice(s, at + 2)[2]
                continue
            k = s[at + 2] + 1 if at + 2 < len(s) else 1
            if kind in (0x86, 0x87, 0x88) and s[at + 3:at + 4] == b'[':
                a, b, at = choice(s, at + 3)
                if kind == 0x88:
                    out += bytes((1, k)) + a + b'\x1f'
                elif kind == 0x86:
                    out += bytes((4, k)) + a + b'\x1e' + b + b'\x1f'
                else:
                    out += a
                continue
            if kind in LONG_VALUES:
                out += bytes((LONG_VALUES[kind], k))
            at += 3
        elif s[at:at + 3] in (b'\x01\x01\x10', b'\x01\x01\x11'):
            out += bytes((2, s[at + 2] - 0x10 + 1))
            at += 3
        elif s[at:at + 2] == b'\x01\x05' and at + 7 <= len(s):
            if s[at + 2] in TABLES:
                out += bytes((TABLES[s[at + 2]], (s[at + 4] & 0x7F) + 1))
            at += 7
        elif s[at:at + 3] == b'\x01\x09\x2a' and at + 11 <= len(s):
            out += bytes((6, (s[at + 8] & 0x7F) + 1))
            at += 11
        elif s[at:at + 3] == b'\x01\x01\x01':  # "a" or "an": left out
            at += 4 if s[at + 3:at + 4] == b' ' else 3
        elif c in VALUES and at + 1 < len(s):
            out += bytes((VALUES[c], s[at + 1] + 1))
            at += 2
        elif c in (0x1F, 0x17):
            at += 2
        elif c == 0x87 and s[at + 1:at + 2] in (b'\xb2', b'\xb3'):
            out += b'"'
            at += 2
        elif c == 0x81:  # a two-byte letter: a space or an arrow
            out += b'-> ' if s[at + 1:at + 2] == b'\xa8' else b' '
            at += 2
        elif c == 0x07:
            out += b'\n'
            at += 1
        else:
            if 0x20 <= c < 0x7F:
                out.append(c)
            at += 1
    return bytes(out).strip(b'\n')


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)

    def read(number):
        with open(files.path(number), 'rb') as f:
            return f.read()

    messages = {i: simple(s).decode('latin-1')
                for i, s in enumerate(table(read(MESSAGES)))}
    system = {i: simple(s).decode('latin-1')
              for i, s in enumerate(table(read(SYSTEM)))}
    words = {i: simple(s).decode('latin-1')
             for i, s in enumerate(table(read(WORDS)))}
    statuses = skills3ds.zone_names(read(STATUSES))
    os.makedirs(args.out, exist_ok=True)
    for name, found in (('messages', messages), ('sysmes', system),
                        ('words', words), ('statuses', statuses)):
        items3ds.write_names(os.path.join(args.out, f'{name}.bin'),
                             {k: v for k, v in found.items() if v})
    print(f'{len(messages)} messages, {len(system)} system messages, '
          f'{len(words)} words, {len(statuses)} status effects in '
          f'{args.out}')


if __name__ == '__main__':
    main()
