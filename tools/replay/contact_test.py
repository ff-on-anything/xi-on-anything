"""Check monster contact and ability recasts with a paused headless client."""

import argparse
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import time

import replay
import replayscene


def contact_scene(path):
    """Put one of the crowd's hornets on the player's path."""
    scene = replayscene.Scene.load(os.path.join(replay.SCENES, 'crowd-1.jsonl'))
    packets = []
    for at, data in scene.packets:
        if replayscene.is_entity(data):
            if replayscene.entity_id(data) != 17211415:
                continue
            struct.pack_into('<fff', data, 12, 0.84, -0.14, 80.0)
        packets.append((at, data))
    scene.packets = packets
    scene.save(path)


def walk(ctl):
    """Check both the contact hold and the release half a second later."""
    replay.through_lobby(ctl)
    deadline = time.monotonic() + 30
    while not any(e['id'] == 17211415 for e in ctl('entities', radius=5)):
        if time.monotonic() >= deadline:
            raise RuntimeError('the hornet did not appear')
        time.sleep(0.1)
    ctl('wait', frames=120)
    start = ctl('pause')
    ctl('key', key='numpad8', down=True)
    positions = []
    for i in range(1, 6):
        t = ctl('step')
        if t['frames'] != start['frames'] + 48 * i or t['scale'] != 0:
            raise AssertionError(f'wrong step at {i}: {t}')
        positions.append(ctl('state')['player']['position']['y'])
    ctl('release_keys')
    print('Player Y every 400 game ms:', *positions)
    if not 79 < positions[1] < 80:
        raise AssertionError('no contact hold at the hornet')
    if positions[-1] < 83:
        raise AssertionError('still blocked after two game seconds')


def check_recast(ctl, full):
    """The recording has an active cooldown in the first ability slot."""
    timer = 'return (xi.game.ability_recast(0))'
    before = ctl('lua', code=timer)
    if not before or before < 600:
        raise AssertionError('missing ability cooldown')
    # At 120 fps each recast tick takes two frames.
    left = before
    while left:
        ticks = min(600, left)
        ctl('step', frames=2 * ticks)
        after = ctl('lua', code=timer)
        if left == before:
            print('Recast ticks in 10 game seconds:', before - after)
        if left - after != ticks:
            raise AssertionError(f'expected {left - ticks} ticks, got {after}')
        if not full:
            return
        left = after
    print('Recast expired after', before, 'ticks')


def run(args, folder):
    """Run the recorded encounter on an isolated local replay server."""
    scene = folder / 'contact.jsonl'
    contact_scene(scene)
    server_log = folder / 'server.log'
    server_cmd = [sys.executable, '-u', os.path.join(replay.TOOLS,
                                                    'replayserver.py'),
                  '--huffman', args.huffman]
    login = ['--server', '127.0.0.1', '--user', 'replay', '--pass', 'replay']
    for offset, name in enumerate(('auth', 'data', 'view', 'zone'), 1):
        port = str(args.control_port + offset)
        server_cmd.extend([f'--{name}-port', port])
        if name != 'zone':
            login.extend([f'--{name}port', port])
    server_cmd.extend(['--scene', str(scene), '--hold'])
    with server_log.open('w', encoding='utf-8') as log:
        server = subprocess.Popen(server_cmd, stdout=log,
                                  stderr=subprocess.STDOUT)
    client = ctl = None
    try:
        replay.wait_server(server, server_log)
        user = folder / 'user'
        user.mkdir()
        args.client_args = ['--user-dir', str(user), '--reg', 'assets/ffxi.reg']
        client, ctl = replay.launch(
            args, str(folder), folder / 'client.log', login,
            {'FFXI_SIM_FPS': '120', 'FFXI_TIME_SCALE': '2'})
        walk(ctl)
        check_recast(ctl, args.full_recast)
        if ctl('resume')['scale'] != 2:
            raise AssertionError('did not resume at 2x')
    finally:
        if ctl:
            ctl.close()
        replay.stop(client)
        replay.stop(server)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', default=os.environ.get('FFXI_GAME'))
    parser.add_argument('--huffman', default=os.environ.get('FFXI_HUFFMAN'))
    parser.add_argument('--client', default='build/host64-headless')
    parser.add_argument('--full-recast', action='store_true',
                        help='step through the entire recorded cooldown')
    parser.add_argument('--control-port', type=int, default=55300,
                        help='first of five consecutive loopback ports')
    args = parser.parse_args()
    if not args.game or not args.huffman:
        parser.error('set --game and --huffman or FFXI_GAME and FFXI_HUFFMAN')
    with tempfile.TemporaryDirectory() as folder:
        run(args, pathlib.Path(folder))


if __name__ == '__main__':
    main()
