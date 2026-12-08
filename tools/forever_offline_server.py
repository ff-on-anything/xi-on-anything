"""Runs XI: Forever Offline's server alone, without its game.

  py -3.12 tools/forever_offline_server.py [--kit <folder>] [--lan [<address>]]
                                           [--no-ah]

The launcher starts the server only with the game. This starts what its
PLAY starts before the game: MariaDB, then xi_connect, xi_world,
xi_search, xi_profile and xi_map three seconds apart, and the auction
house simulator once the world is ready. Their logs go to the kit's logs
folder, as the launcher's do. Enter or Ctrl+C stops them; MariaDB keeps
running, as the launcher leaves it.

The settings PLAY writes (rates, house rules, conquest) stay in the
server's settings and database, so press PLAY once after changing them in
the launcher.

--lan gives the zones this PC's LAN address while the server runs (the
address the 3DS signs in to; the default is the one Windows would use to
reach the internet) and puts the old one back when it stops.
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import time

DEFAULT_KIT = r'D:\Games\XI Forever Offline'
SERVERS = ['xi_connect', 'xi_world', 'xi_search', 'xi_profile', 'xi_map']
NO_WINDOW = 0x08000000
READY_SECONDS = 600


def load_kit(kit):
    with open(os.path.join(kit, 'config.json'), encoding='utf-8') as f:
        cfg = json.load(f)
    mdb = cfg.get('mariadb_dir') or os.path.join(kit, 'mariadb')
    port = int(cfg.get('db_port') or 3306)
    return cfg, mdb, port


def answers(port):
    with socket.socket() as s:
        s.settimeout(0.3)
        return s.connect_ex(('127.0.0.1', port)) == 0


def start_mariadb(mdb, port):
    """MariaDB as the launcher starts it, when nothing answers yet."""
    if answers(port):
        return
    print('Starting MariaDB...')
    subprocess.Popen([os.path.join(mdb, 'bin', 'mariadbd.exe'),
                      '--datadir=' + os.path.join(mdb, 'data'),
                      f'--port={port}', '--bind-address=127.0.0.1',
                      '--innodb-flush-log-at-trx-commit=2'],
                     cwd=mdb, creationflags=NO_WINDOW,
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(60):
        if answers(port):
            return
        time.sleep(0.5)
    sys.exit('MariaDB did not open its port')


def sql(cfg, mdb, port, query):
    """One query through MariaDB's client; its output, tab separated."""
    env = dict(os.environ, MYSQL_PWD=cfg['db_pass'])
    out = subprocess.run([os.path.join(mdb, 'bin', 'mariadb.exe'),
                          '-h127.0.0.1', f'-P{port}', '-u' + cfg['db_user'],
                          '-N', '-B', cfg['db_name'], '-e', query],
                         env=env, capture_output=True, text=True,
                         check=True)
    return out.stdout.strip()


def zone_address(cfg, mdb, port):
    rows = sql(cfg, mdb, port,
               'SELECT DISTINCT zoneip FROM zone_settings').split()
    return rows[0] if len(rows) == 1 else None


def set_zone_address(cfg, mdb, port, address):
    if not all(p.isdigit() for p in address.split('.')) or \
            address.count('.') != 3:
        sys.exit(f'not an address: {address}')
    sql(cfg, mdb, port, f"UPDATE zone_settings SET zoneip = '{address}'")


def lan_address():
    """The address Windows would send from to reach the internet; a UDP
    socket only picks the route, nothing is sent."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(('192.0.2.1', 9))
        return s.getsockname()[0]


def running(name):
    out = subprocess.run(['tasklist', '/FI', f'IMAGENAME eq {name}.exe'],
                         capture_output=True, text=True, check=False).stdout
    return f'{name}.exe' in out


def clear_half_certificate(server_dir):
    """A login.key without its login.cert (or the reverse) stops the login
    server; the pair is made again when neither is there."""
    key = os.path.join(server_dir, 'login.key')
    cert = os.path.join(server_dir, 'login.cert')
    if os.path.exists(key) != os.path.exists(cert):
        os.remove(key if os.path.exists(key) else cert)


def map_ready(logs):
    try:
        with open(os.path.join(logs, 'xi_map.log'), 'rb') as f:
            return b'ready to work' in f.read()
    except OSError:
        return False


def start_servers(cfg, logs):
    procs, files = [], []
    for name in SERVERS:
        print(f'Starting {name}...')
        log = open(os.path.join(logs, name + '.log'), 'wb')
        files.append(log)
        # stdin stays open: the servers read commands from it and quit at
        # its end
        procs.append((name, subprocess.Popen(
            [os.path.join(cfg['server_dir'], name + '.exe')],
            cwd=cfg['server_dir'], stdin=subprocess.PIPE, stdout=log,
            stderr=subprocess.STDOUT, creationflags=NO_WINDOW)))
        time.sleep(3)
    return procs, files


def wait_ready(procs, logs):
    print('Loading the world (a minute or two)...')
    end = time.time() + READY_SECONDS
    while time.time() < end:
        for name, p in procs:
            if p.poll() is not None:
                return f'{name} stopped ({p.returncode}); see its log in {logs}'
        if map_ready(logs):
            return None
        time.sleep(1)
    return 'the map server did not get ready in 10 minutes'


def start_ah(kit, cfg, logs):
    try:
        with open(os.path.join(kit, 'rates.json'), encoding='utf-8') as f:
            rates = json.load(f)
    except (OSError, ValueError):
        rates = {}
    if not rates.get('ah_sim', cfg.get('ah_sim', False)):
        return None
    log = open(os.path.join(logs, 'ah_sim.log'), 'wb')
    print('Starting the auction house simulator...')
    return subprocess.Popen([os.path.join(kit, 'XI Forever Offline.exe'),
                             '--run', 'ah_sim.py', 'run'], cwd=kit,
                            stdout=log, stderr=subprocess.STDOUT,
                            creationflags=NO_WINDOW)


def stop(procs, ah):
    if ah and ah.poll() is None:
        ah.terminate()
    for _, p in reversed(procs):
        if p.poll() is None:
            p.terminate()
    for _, p in procs:
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('--kit', default=DEFAULT_KIT,
                    help='the XI: Forever Offline folder')
    ap.add_argument('--lan', nargs='?', const='', metavar='ADDRESS',
                    help='zones on this LAN address while running')
    ap.add_argument('--no-ah', action='store_true',
                    help='without the auction house simulator')
    a = ap.parse_args()

    cfg, mdb, port = load_kit(a.kit)
    logs = os.path.join(a.kit, 'logs')
    os.makedirs(logs, exist_ok=True)
    if any(running(n) for n in SERVERS):
        sys.exit('A server is already running: close the launcher\'s game '
                 'or stop it first.')
    start_mariadb(mdb, port)

    before = zone_address(cfg, mdb, port)
    if a.lan is not None:
        address = a.lan or lan_address()
        set_zone_address(cfg, mdb, port, address)
        print(f'Zones answer on {address} (were {before}).')
    else:
        address = before
        print(f'Zones answer on {before}.')
        if before == '127.0.0.1':
            print('  Only this PC can enter the zones; a 3DS needs --lan.')

    clear_half_certificate(cfg['server_dir'])
    procs, files = start_servers(cfg, logs)
    ah = None
    try:
        problem = wait_ready(procs, logs)
        if problem:
            print('Stopped: ' + problem)
            return 1
        if not a.no_ah:
            ah = start_ah(a.kit, cfg, logs)
        where = address or 'this PC'
        print(f'\nThe world is ready. Sign in to {where} '
              '(client 30261102_0, loader 3.0.0).')
        print('Press Enter here to stop the server.')
        input()
        return 0
    except KeyboardInterrupt:
        return 0
    finally:
        print('Stopping the servers...')
        stop(procs, ah)
        for f in files:
            f.close()
        if a.lan is not None and before:
            set_zone_address(cfg, mdb, port, before)
            print(f'Zones answer on {before} again.')
        print('Stopped. MariaDB is still running, as the launcher leaves it.')


if __name__ == '__main__':
    sys.exit(main())
