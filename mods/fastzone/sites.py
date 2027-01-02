"""Finds the sites the fast zone download mod needs, by their shape.

  net_zone        the pointer to the zone connection in use, or 0
  net_zone_flags  returns that connection's flag word

The function that sends to the zone server is matched too. It proves the
offsets fastzone.c uses in the connection, so a build that moved them is
refused.
"""
import re
import sys

SEND = ('56 8B B4 24 18 27 00 00 57 80 7E 0C 03 75 ? 33 C0 66 8B 46 0A '
        '8B C8 33 C0 66 8B 46 06 2B C1 83 F8 FF 7C ? 83 F8 01 7F ? '
        '8B 15 ? ? ? ? 8B 86 7C 41 00 00')
# the getter, then the function that sets flags
FLAGS = ('A1 ? ? ? ? 85 C0 75 01 C3 8B 80 ? ? ? 00 C3 '
         + '90 ' * 15 + 'A1 ? ? ? ? 81 EC 00 01 00 00')
# the operand in SEND: the network state, which net_zone follows
SEND_STATE = 0x2b


def pat(text):
    """A byte pattern from hex: ? is any byte."""
    out = b''
    for tok in text.split():
        out += b'.' if tok == '?' else re.escape(bytes.fromhex(tok))
    return out


def find(image):
    """The sites, each found once and agreeing on the connection."""
    send = image.one(pat(SEND), 'zone send')
    flags = image.one(pat(FLAGS), 'zone flags')
    zone = image.u32(flags + 1)
    if zone != image.u32(send + SEND_STATE) + 4:
        sys.exit('fastzone: the send and the flags use different '
                 'connections')
    return {'addresses': {'net_zone': zone, 'net_zone_flags': flags}}
