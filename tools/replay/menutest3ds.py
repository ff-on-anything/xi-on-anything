"""The static server's menus, to test a client's handling of each kind.

Say "!menu <kind>" in the zone, or "!menu all" for each in turn:

  custom    a server script's own menu (0x017 from "_CUSTOM_MENU")
  shop      an NPC shop (0x03C, 0x03E)
  guild     a guild shop (0x086, 0x083)
  auction   the auction house (0x04C), answering 0x04E as LandSandBoat does
  mog       the Mog House menu (0x02E)

The auction house's lists come from the search server, which this module
also serves (LandSandBoat's xi_search protocol, port 54002) with made-up
items and sales.

Layouts follow LandSandBoat's src/map/packets and src/search.
"""
import socket
import struct
import threading
import time

KINDS = ('custom', 'shop', 'guild', 'auction', 'mog')
ALL_GAP_S = 8.0

MENU_TITLE = 'Test Menu'
MENU_OPTIONS = ('Option 1: Hearts', 'Option 2: Music Notes',
                'Option 3: Lightbulb')

# what the shop and guild sell: item, price
SHOP = ((4509, 10), (4376, 100), (17318, 3), (12594, 1200), (13568, 95))
# the auction house's items for any category: item, singles, stacks. An
# item that does not stack has 0xFFFFFFFF stacks, as CatsEyeXI sends.
AH_ITEMS = ((4509, 3, 1), (4376, 0, 2), (17318, 5, 0), (640, 0, 0),
            (12594, 2, 0xFFFFFFFF))
AH_SALE_SLOTS = 7

SEARCH_KEY = bytes((0x30, 0x73, 0x3D, 0x6D, 0x3C, 0x31, 0x49, 0x5A,
                    0x32, 0x7A, 0x42, 0x43, 0x63, 0x38, 0x7B, 0x7E))
TRAILER = 0x14


def cstr(s, n):
    return s.encode('ascii', 'replace')[:n].ljust(n, b'\0')


class MenuTest:
    """The menus of one zone session: sub() makes a message, queue takes
    what is sent, log logs."""

    def __init__(self, session, sub, log):
        self.s = session
        self.sub = sub
        self.log = log
        self.sales = [None] * AH_SALE_SLOTS  # (item, stack, price)
        self.sales[0] = (4509, False, 150)

    def send(self, kind):
        if kind == 'all':
            for k, name in enumerate(KINDS):
                t = threading.Timer(k * ALL_GAP_S, self.send, (name,))
                t.daemon = True
                t.start()
            return True
        if kind not in KINDS:
            return False
        self.log('menu', f'sending {kind}')
        self.s.say(f'menu test: {kind}')
        getattr(self, kind)()
        return True

    def queue(self, ptype, body):
        self.s.queue.append(self.sub(ptype, body))

    def custom(self):
        text = ''.join(f'"{t}"' for t in (MENU_TITLE,) + MENU_OPTIONS)
        # kind 12 (a GM's prompt) at +4, the name at +8, the text at +23
        self.queue(0x017, struct.pack('<BBH', 12, 0, self.s.zone) +
                   cstr('_CUSTOM_MENU', 15) + text.encode() + b'\0')

    def shop(self):
        body = bytearray(struct.pack('<HH', 0, 0))
        for k, (item, price) in enumerate(SHOP):
            body += struct.pack('<IHBxH2x', price, item, k, 0)
        self.queue(0x03C, body)
        self.queue(0x03E, struct.pack('<H2x', len(SHOP)))

    def guild(self):
        # open (0) all day: a bit an hour
        self.queue(0x086, struct.pack('<B3xI', 0, 0xFFFFFF))
        body = bytearray()
        for item, price in SHOP:
            body += struct.pack('<HBBI', item, 10, 20, price)
        body += bytes(8 * (30 - len(SHOP)))
        body += struct.pack('<BB2x', len(SHOP), 0x40)
        self.queue(0x083, body)

    def mog(self):
        self.queue(0x02E, bytes(4))

    def auction(self):
        self.queue(0x04C, self.auc(0x02, -1, 1))

    @staticmethod
    def auc(command, slot, result, param=b'', sale=None):
        """0x04C: command, slot, result, status, 12 bytes of numbers, then
        a sale: its state, the item at +0x14, how many, the price"""
        b = bytearray(0x38)
        struct.pack_into('<BbBB', b, 0, command, slot, result, 0)
        b[4:4 + len(param)] = param
        if sale:
            item, stack, price = sale
            struct.pack_into('<B', b, 0x10, 3)
            struct.pack_into('<HBBII', b, 0x24, item, 0 if stack else 1, 2,
                             price, 4)
        return bytes(b)

    def listing(self, command=0x0C):
        for k, sale in enumerate(self.sales):
            self.queue(0x04C, self.auc(command, k, 1, sale=sale))

    def incoming_auction(self, p):
        """A client's 0x04E: the command at +4, the slot at +5, its numbers
        from +8"""
        command, slot = p[4], struct.unpack_from('<b', p, 5)[0]
        price = struct.unpack_from('<I', p, 8)[0]
        w0, w1 = struct.unpack_from('<HH', p, 0x0C)
        stacks = struct.unpack_from('<I', p, 0x10)[0]
        self.log('menu', f'auction {command:#04x} slot {slot} price {price} '
                         f'{w0} {w1} stacks {stacks}')
        if command in (0x0A, 0x05):  # opened, or its sales window
            self.listing()
        elif command == 0x04:  # the fee: 1% and 100
            fee = 100 + price // 100
            self.queue(0x04C, self.auc(0x04, -1, 1, struct.pack(
                '<IHHI', fee, w0, w1, stacks)))
        elif command == 0x0B:  # put up
            free = next((k for k, v in enumerate(self.sales) if not v), None)
            if free is None:
                self.queue(0x04C, self.auc(0x0B, slot, 197))
                return
            item = self.s.items[w0 - 1][0] if self.s.items and \
                0 < w0 <= len(self.s.items) else 4509
            self.sales[free] = (item, stacks == 0, price)
            self.queue(0x04C, self.auc(0x0B, slot, 1))
            self.queue(0x04C, self.auc(0x0C, free, 1, sale=self.sales[free]))
        elif command == 0x0E:  # a bid: taken from 100 gil
            result = 1 if price >= 100 else 0xC5
            self.queue(0x04C, self.auc(0x0E, slot, result, struct.pack(
                '<IHHI', price, w0, 0, 1 if stacks else 12)))
        elif command == 0x0C and 0 <= slot < AH_SALE_SLOTS:  # taken back
            ok = self.sales[slot] is not None
            self.sales[slot] = None
            self.queue(0x04C, self.auc(0x0C, slot, 0 if ok else 0xE5))
        elif command == 0x0D and 0 <= slot < AH_SALE_SLOTS:
            self.queue(0x04C, self.auc(0x0D, slot, 1,
                                       sale=self.sales[slot]))

    def incoming_tell(self, p):
        """A client's 0x0B6: 3 at +4, the name at +6, the text at +21.
        True when it was the custom menu's answer."""
        name = bytes(p[6:21]).split(b'\0')[0].decode('ascii', 'replace')
        text = bytes(p[21:]).split(b'\0')[0].decode('ascii', 'replace')
        if name != '_CUSTOM_MENU':
            return False
        mark = ': Result ('
        result = text[text.find(mark) + len(mark):-1] if mark in text else ''
        self.log('menu', f'custom menu answer: {text!r}')
        if result == 'Canceled.':
            self.s.say('menu test: custom menu cancelled')
        elif result in MENU_OPTIONS:
            self.s.say(f'menu test: chose "{result}"')
        else:
            self.s.say(f'menu test: unknown answer "{text}"')
        return True


# --- the search server ---------------------------------------------------

def _crypt(blowfish, md5, buf, key, enc):
    bf = blowfish(md5(bytes(key)))
    words = (len(buf) - 12) // 4
    bf.run(buf, 8, words - words % 2, enc)


def _answer(blowfish, md5, key, body):
    """An answer: body laid out from 0 to its data's end, the trailer
    added"""
    n = len(body) + TRAILER
    p = bytearray(body) + bytes(TRAILER)
    struct.pack_into('<H', p, 0, n)
    p[4:8] = b'IXFF'
    p[n - TRAILER:n - 4] = md5(bytes(p[8:n - TRAILER]))
    _crypt(blowfish, md5, p, key, True)
    p[n - 4:n] = key[16:20]
    return bytes(p)


def _ah_items():
    p = bytearray(0x18)
    p[0x0A] = 0x80  # the last
    p[0x0B] = 0x95
    struct.pack_into('<H', p, 0x0E, len(AH_ITEMS))
    for item, single, stack in AH_ITEMS:
        p += struct.pack('<HII', item, single, stack)
    struct.pack_into('<H', p, 0x08, len(p))
    return p


def _ah_sold(item, stack):
    p = bytearray(0x20)
    p[0x0A] = 0x80
    p[0x0B] = 0x85
    struct.pack_into('<H', p, 0x10, item)
    struct.pack_into('<HIH', p, 0x18, item, 1, 0)
    now = int(time.time())
    for k in range(3):
        p += struct.pack('<II16s16s', (120 + 10 * k) * (12 if stack else 1),
                         now - 86400 * k, cstr(f'Seller{k}', 16),
                         cstr(f'Buyer{k}', 16))
    struct.pack_into('<H', p, 0x08, len(p))
    return p


# /sea's players: name, zone, main job and level, sub job and level,
# race, nation, rank; anonymous ones (the last) show none of it
SEA_PLAYERS = (('Zorba', 236, 1, 75, 13, 37, 1, 1, 6, False),
               ('Aria', 236, 3, 60, 5, 30, 2, 0, 4, False),
               ('Kestrel', 230, 12, 99, 13, 49, 5, 2, 10, False),
               ('Shade', 236, 0, 0, 0, 0, 0, 0, 0, True))


def _put_bits(p, at, value, n):
    """value's n bits into bytearray p from bit at, as LandSandBoat's
    search server packs them: each byte from its top bit, the value's
    highest bit first; the bit after them"""
    for i in range(n):
        if value >> (n - 1 - i) & 1:
            p[(at + i) // 8] |= 0x80 >> (at + i) % 8
    return at + n


def _get_bits(p, at, n):
    """n bits from bit at, as _put_bits puts them"""
    v = 0
    for i in range(n):
        v = v << 1 | (p[(at + i) // 8] >> (7 - (at + i) % 8) & 1)
    return v


def _sea_name(p):
    """The name a /sea request (type 3) asks for, or '' for any: a
    Name field (kind 0, a sort bit, a set bit), its length (5 bits) and
    its 7-bit letters"""
    at, end = 0x11 * 8, (0x11 + p[0x10]) * 8
    if at + 12 > end or _get_bits(p, at, 5) != 0:
        return ''
    at += 7
    n = _get_bits(p, at, 5)
    at += 5
    return ''.join(chr(_get_bits(p, at + 7 * c, 7)) for c in range(n))


def _players(name):
    """0x80: the players, each a byte of its size and its fields packed
    as LandSandBoat's CSearchListPacket packs them"""
    found = [s for s in SEA_PLAYERS if s[0].lower().startswith(name.lower())]
    p = bytearray(1024)
    at = 0x18 * 8
    for (who, zone, job, level, sub, slevel, race, nation, rank,
         anon) in found:
        size_at = at // 8
        at += 8
        at = _put_bits(p, at, 0, 5)
        at = _put_bits(p, at, len(who), 4)
        for c in who:
            at = _put_bits(p, at, ord(c), 7)
        at = _put_bits(p, _put_bits(p, at, 1, 5), zone, 10)
        if not anon:
            at = _put_bits(p, _put_bits(p, at, 2, 5), nation, 2)
            at = _put_bits(p, _put_bits(p, at, 3, 5), job, 5)
            at = _put_bits(p, at, sub, 5)
            at = _put_bits(p, _put_bits(p, at, 4, 5), level, 8)
            at = _put_bits(p, at, slevel, 8)
            at = _put_bits(p, _put_bits(p, at, 5, 5), race, 4)
            at = _put_bits(p, _put_bits(p, at, 0x10, 5), rank, 8)
        at = _put_bits(p, _put_bits(p, at, 6, 5), 0x4000 if anon else 0, 16)
        at = _put_bits(p, _put_bits(p, at, 8, 5), 0x100 + len(who), 20)
        at = _put_bits(p, _put_bits(p, at, 0x0E, 5), 0, 32)
        at = _put_bits(p, _put_bits(p, at, 0x16, 5), 0, 32)
        at = _put_bits(p, _put_bits(p, at, 0x17, 5), 0, 16)
        at = (at + 7) // 8 * 8
        p[size_at] = at // 8 - size_at - 1
    end = at // 8
    p = p[:end]
    p[0x0A], p[0x0B] = 0x80, 0x80
    struct.pack_into('<H', p, 0x08, end)
    struct.pack_into('<H', p, 0x0E, len(found))
    return p


def search_server(bind, port, blowfish, md5, log):
    """Serves the auction house's search requests on port, on a thread"""

    def serve(conn, addr):
        conn.settimeout(10)
        try:
            buf = conn.recv(4096)
            n = len(buf)
            if n < 28 or struct.unpack_from('<H', buf, 0)[0] != n:
                log('search', f'{addr[0]}: {n} bytes, not a request')
                return
            p = bytearray(buf)
            key = bytearray(SEARCH_KEY) + p[n - 4:n] + bytes(4)
            _crypt(blowfish, md5, p, key[:20], False)
            key[20:24] = p[n - 0x18:n - 0x14]
            if md5(bytes(p[8:n - TRAILER])) != bytes(p[n - TRAILER:n - 4]):
                log('search', 'a request whose MD5 is wrong')
                return
            kind = p[0x0B]
            if kind == 0x15:
                log('search', f'auction category {p[0x16]}')
                conn.sendall(_answer(blowfish, md5, key, _ah_items()))
            elif kind in (0x00, 0x03):
                name = _sea_name(p)
                log('search', f'/sea {name!r}')
                conn.sendall(_answer(blowfish, md5, key, _players(name)))
            elif kind in (0x05, 0x06):
                item = struct.unpack_from('<H', p, 0x12)[0]
                which = 'stack' if kind == 6 else 'single'
                log('search', f'auction sales of {item}, {which}')
                conn.sendall(_answer(blowfish, md5, key,
                                     _ah_sold(item, kind == 6)))
            else:
                log('search', f'request {kind:#04x} not served')
        except OSError as e:
            log('search', f'{addr[0]}: {e}')
        finally:
            conn.close()

    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((bind, port))
    s.listen(8)

    def loop():
        while True:
            conn, addr = s.accept()
            threading.Thread(target=serve, args=(conn, addr),
                             daemon=True).start()

    threading.Thread(target=loop, daemon=True).start()
