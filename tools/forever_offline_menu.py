"""The 3DS's way to the XI: Forever Offline launcher's Squad and Hardcore.

  "XI Forever Offline.exe" --run <this file> --kit <kit> [--address <a>]

forever_offline_server.py starts it with the servers. It runs under the
kit's own Python, which has the MariaDB and bcrypt drivers, and imports
the launcher's own Squad and Hardcore code from the kit, so the rules
are the launcher's.

The protocol is one JSON object a line over TCP (port 54290), and one
JSON line back. Every request but "hello" carries the game account's
name and password ("user", "password"), checked as the login server
checks them, and acts only on that account's own characters. The
answer is {"ok": true, ...} or {"ok": false, "error": "<words>"}.

Squad changes wait until the character is signed out: the map server
keeps its squad in memory while it plays, as the launcher warns.
"""
import argparse
import hashlib
import importlib
import json
import os
import socketserver
import sys
import threading
import time

PORT = 54290
VERSION = 1
MAX_LINE = 4096


class Refused(Exception):
    """A request the service won't do, in words for the player."""


class Kit:
    """The kit's settings, its launcher modules and the database."""

    def __init__(self, kit):
        self.dir = kit
        with open(os.path.join(kit, 'config.json'), encoding='utf-8') as f:
            self.cfg = json.load(f)
        sys.path.insert(0, kit)
        self.sq = importlib.import_module('launcher_squad')
        self.hc = importlib.import_module('launcher_hardcore')
        self.bcrypt = importlib.import_module('bcrypt')
        self.server_dir = self.cfg.get('server_dir', '')
        self.sq.read_subjob_ratio(self.server_dir)
        self.lock = threading.Lock()

    def connect(self):
        return self.sq.connect(self.cfg)


def rows(conn, query, params=()):
    cur = conn.cursor()
    try:
        cur.execute(query, params)
        return cur.fetchall()
    finally:
        cur.close()


def password_ok(kit, given, stored):
    stored = str(stored or '')
    if stored.startswith('*'):
        # MariaDB's PASSWORD(), as the kit makes an account. The login
        # server turns it into bcrypt at the first sign-in.
        inner = hashlib.sha1(given.encode('utf-8')).digest()
        return stored == '*' + hashlib.sha1(inner).hexdigest().upper()
    if not stored.startswith('$2'):
        return given == stored
    # Python's bcrypt reads $2a$ and $2b$; $2y$ is the same hash
    if stored.startswith('$2y$'):
        stored = '$2b$' + stored[4:]
    return kit.bcrypt.checkpw(given.encode('utf-8'), stored.encode('ascii'))


def account(kit, conn, req):
    """The account's id and login, or Refused."""
    user = str(req.get('user', ''))
    found = rows(conn, 'SELECT id, password, status FROM accounts '
                 'WHERE login = ?', (user,))
    if not found or not password_ok(kit, str(req.get('password', '')),
                                    found[0][1]):
        raise Refused('Wrong name or password.')
    if int(found[0][2] or 1) != 1:
        raise Refused('This account is not active.')
    return int(found[0][0]), user


def own_char(kit, conn, accid, req):
    """The request's character id, after checking it is the account's."""
    try:
        charid = int(req.get('char', 0))
    except (TypeError, ValueError):
        charid = 0
    mine = {c for c, _ in kit.sq.list_characters(conn)}
    found = rows(conn, 'SELECT accid FROM chars WHERE charid = ?', (charid,))
    if not found or int(found[0][0]) != accid or charid not in mine:
        raise Refused('That character is not one of yours here.')
    return charid


def signed_out(conn, charid):
    if rows(conn, 'SELECT 1 FROM accounts_sessions WHERE charid = ? '
            'LIMIT 1', (charid,)):
        raise Refused('Log this character out first: the world keeps its '
                      'squad while it plays.')


def own_mate(conn, charid, req):
    try:
        mate = int(req.get('mate', 0))
    except (TypeError, ValueError):
        mate = 0
    if not rows(conn, 'SELECT 1 FROM squad_mate WHERE id = ? AND charid = ?',
                (mate, charid)):
        raise Refused('That squad mate is not in this squad.')
    return mate


def mate_name(req):
    name = str(req.get('name', '')).strip()
    if not (name.isalpha() and name.isascii() and 3 <= len(name) <= 15):
        raise Refused('A name is 3 to 15 letters, no spaces or numbers.')
    return name[0].upper() + name[1:].lower()


def job_id(kit, value):
    try:
        job = int(value)
    except (TypeError, ValueError):
        job = 0
    if not 0 <= job <= len(kit.sq.JOBS):
        raise Refused('No such job.')
    return job


def do_chars(kit, conn, accid):
    """Each character's hardcore mode; "pending" when it takes it at its
    next login."""
    hardcore = {c['charid']: c['mode'] for c in kit.hc.characters(conn)}
    pending = {str(e.get('name', '')).lower(): e.get('mode', 0)
               for e in kit.hc.settings(kit.dir)['pending']
               if isinstance(e, dict)}
    out = []
    for charid, name in kit.sq.list_characters(conn):
        if int(rows(conn, 'SELECT accid FROM chars WHERE charid = ?',
                    (charid,))[0][0]) != accid:
            continue
        mode = hardcore.get(charid, 0)
        out.append({'char': charid, 'name': name,
                    'mode': mode or pending.get(name.lower(), 0),
                    'pending': not mode and name.lower() in pending})
    return {'chars': out}


def do_squad(kit, conn, charid):
    sq = kit.sq
    mates = []
    for m in sq.get_squad(conn, charid):
        level, sub, sub_level = sq.effective_levels(m)
        role, mode = sq.get_behavior(conn, charid, m['id'])
        fixed = (sq.random_look(conn, charid, m['id']) is not None or
                 sq.look_locked(conn, charid, m['id']))
        mates.append({'mate': m['id'], 'slot': m['slot'], 'name': m['name'],
                      'race': m['race'], 'face': m['face'],
                      'mjob': m['mjob'], 'sjob': m['sjob'], 'level': level,
                      'sub': sub, 'sub_level': sub_level, 'role': role,
                      'mode': mode, 'look_fixed': fixed,
                      'fated': sq.random_jobs(conn, charid, m['id'])})
    return {'mates': mates, 'max_mates': sq.MAX_SLOTS,
            'new_level': sq.new_mate_max_level(conn, charid),
            'unlocked': sorted(sq.unlocked_jobs(conn, charid)),
            'roles': sq.ROLES, 'modes': sq.MODES,
            'online': bool(rows(conn, 'SELECT 1 FROM accounts_sessions '
                                'WHERE charid = ? LIMIT 1', (charid,)))}


def do_mate(kit, conn, charid, what, req):
    """The squad changes; each answers with the squad as it is after."""
    sq = kit.sq
    signed_out(conn, charid)
    try:
        if what == 'mate_new':
            top = sq.new_mate_max_level(conn, charid)
            level = int(req.get('level', top))
            if not 1 <= level <= top:
                raise Refused(f'A new mate starts at level 1 to {top}.')
            job = job_id(kit, req.get('job'))
            if not job:
                raise Refused('Pick a job.')
            sq.create_mate(conn, charid, mate_name(req), job, level)
            return do_squad(kit, conn, charid)
        mate = own_mate(conn, charid, req)
        if what == 'mate_delete':
            sq.delete_mate(conn, mate)
        elif what == 'mate_rename':
            rename(kit, conn, mate, mate_name(req))
        elif what == 'mate_jobs':
            sq.set_jobs(conn, charid, mate, job_id(kit, req.get('mjob')) or 1,
                        job_id(kit, req.get('sjob')))
        elif what == 'mate_look':
            set_look(kit, conn, charid, mate, req)
        elif what == 'mate_behavior':
            sq.set_behavior(conn, charid, mate, str(req.get('role')),
                            str(req.get('mode')))
    except ValueError as e:
        # the launcher's own refusals, already in words for the player
        raise Refused(str(e)) from e
    return do_squad(kit, conn, charid)


def rename(kit, conn, mate, name):
    """As the launcher renames: the mate's greetings follow it."""
    sq = kit.sq
    old = rows(conn, 'SELECT name FROM squad_mate WHERE id = ?', (mate,))
    sq.rename_mate(conn, mate, name)
    if not old or old[0][0] == name:
        return
    data = os.path.join(kit.dir, 'squad-data')
    user = os.path.join(data, 'squad_greetings_user.json')
    sq.rename_greetings(user, old[0][0], name)
    sq.write_greetings_lua(
        os.path.join(kit.server_dir, 'modules', 'custom', 'lua',
                     'squad_greetings_data.lua'),
        sq.greeting_data(
            os.path.join(data, 'squad_greetings_default.json'), user))


def set_look(kit, conn, charid, mate, req):
    """A look is set once, as on the launcher of a player's install."""
    sq = kit.sq
    if sq.random_look(conn, charid, mate) is not None:
        raise Refused('Fate picked this mate\'s look.')
    if sq.look_locked(conn, charid, mate):
        raise Refused('This mate\'s look is already set for good.')
    race, face = int(req.get('race', 0)), int(req.get('face', -1))
    if not (1 <= race <= 8 and 0 <= face <= 15):
        raise Refused('No such race or face.')
    sq.set_look(conn, mate, race, face)
    sq.lock_look(conn, charid, mate)


def do_hc_list(kit, conn, accid):
    mine = {c['char'] for c in do_chars(kit, conn, accid)['chars']}
    out = []
    for c in kit.hc.characters(conn):
        if c['charid'] in mine:
            out.append({'char': c['charid'], 'name': c['name'],
                        'mode': kit.hc.MODES[c['mode']], 'job': c['job'],
                        'level': c['level'], 'dead': bool(c['dead']),
                        'deaths': c['deaths'], 'perma': c['perma'],
                        'survived': kit.hc.survival_text(
                            (c['dead'] or int(time.time())) - c['start'])
                        if c['start'] else ''})
    return {'hardcore': out}


def do_hc_create(kit, conn, accid, login, req):
    """Randomized: the character is made now, everything rolled but the
    name. Iron, Steel and Silver: the name is marked, and the character
    becomes that mode at its first login, before its first level."""
    hc = kit.hc
    try:
        mode = int(req.get('mode', 0))
    except (TypeError, ValueError):
        mode = 0
    if mode not in hc.MODES:
        raise Refused('No such mode.')
    name = str(req.get('name', '')).strip()
    if not hc.NAME_RE.match(name):
        raise Refused('A character name is 3 to 15 letters (A-Z), '
                      'no spaces.')
    name = name[0].upper() + name[1:].lower()
    ready = {n.lower(): c for c, n in hc.eligible(conn)}
    taken = rows(conn, 'SELECT charid, accid FROM chars WHERE charname '
                 'LIKE ? AND accid > 0', (name,))
    if taken and (name.lower() not in ready or int(taken[0][1]) != accid):
        raise Refused(f'{name} is taken, or has already gained a level.')
    perma = bool(req.get('perma')) and mode == 4
    if mode == 4 and not taken:
        try:
            charid, roll = hc.create_randomized(conn, login, name,
                                                kit.server_dir)
        except hc.CreateError as e:
            raise Refused(str(e)) from e
        hc.add_pending(kit.dir, kit.server_dir, name, 4, charid, perma)
        return {'made': True, 'char': charid, 'name': name,
                'race': hc.RACES[roll['race']], 'race_id': roll['race'],
                'face': roll['face'], 'size': roll['size'],
                'nation': hc.NATIONS[roll['nation']]}
    charid = ready.get(name.lower())
    hc.add_pending(kit.dir, kit.server_dir, name, mode, charid, perma)
    return {'made': False, 'char': charid or 0, 'name': name}


SQUAD = ('mate_new', 'mate_delete', 'mate_rename', 'mate_jobs', 'mate_look',
         'mate_behavior')


def answer(kit, req):
    what = req.get('do')
    if what == 'hello':
        return {'v': VERSION, 'name': 'XI Forever Offline',
                'features': ['squad', 'hardcore']}
    conn = kit.connect()
    try:
        accid, login = account(kit, conn, req)
        if what == 'chars':
            return do_chars(kit, conn, accid)
        if what == 'hc_list':
            return do_hc_list(kit, conn, accid)
        if what == 'hc_create':
            return do_hc_create(kit, conn, accid, login, req)
        charid = own_char(kit, conn, accid, req)
        if what == 'squad':
            return do_squad(kit, conn, charid)
        if what in SQUAD:
            return do_mate(kit, conn, charid, what, req)
        raise Refused(f'Unknown request {what!r}.')
    finally:
        conn.close()


class Handler(socketserver.StreamRequestHandler):
    """One connection: requests and answers, a line each."""

    timeout = 30

    def handle(self):
        while True:
            line = self.rfile.readline(MAX_LINE)
            if not line:
                return
            try:
                req = json.loads(line)
                if not isinstance(req, dict):
                    raise Refused('Not a request.')
                with self.server.kit.lock:
                    out = dict(answer(self.server.kit, req), ok=True)
            except Refused as e:
                out = {'ok': False, 'error': str(e)}
            except ValueError:
                out = {'ok': False, 'error': 'Not a request.'}
            except Exception as e:  # pylint: disable=broad-except
                # a database or kit failure: the 3DS shows it, we go on
                print(f'{type(e).__name__}: {e}', flush=True)
                out = {'ok': False, 'error': 'The server could not do it '
                       f'({type(e).__name__}).'}
            self.wfile.write(json.dumps(out).encode('utf-8') + b'\n')


class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    ap.add_argument('--kit', default=os.getcwd(),
                    help='the XI: Forever Offline folder')
    ap.add_argument('--address', default='127.0.0.1',
                    help='the address to answer on')
    ap.add_argument('--port', type=int, default=PORT)
    a = ap.parse_args()
    with Server((a.address, a.port), Handler) as server:
        server.kit = Kit(a.kit)
        print(f'Forever Offline menus on {a.address}:{a.port}', flush=True)
        server.serve_forever()


if __name__ == '__main__':
    main()
