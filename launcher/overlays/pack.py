#!/usr/bin/env python3
"""Puts a DAT overlay pack in the launcher's private R2 bucket.

A pack is a folder whose ROM*/sound* folders go over the game's own, as
Phoenix's EraDATs. This writes its manifest (every file's path, size and
SHA-256), uploads the files that changed, then the manifest, then the
catalog entry, so a launcher never sees a manifest whose files are missing.

    python3 launcher/overlays/pack.py phoenix-era ~/Phoenix/EraDATs \\
        --name "Phoenix era DATs" --server phoenix

It uses wrangler (logged in to the account that owns the bucket).
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time

BUCKET = 'xioa-overlays'


def sha256(path):
    """The file's SHA-256 as hex."""
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def game_file(rel):
    """Whether the game reads it from an overlay: ROM, sound, tables."""
    top = rel.split('/', 1)[0].lower()
    return top.startswith(('rom', 'sound')) or top.endswith('.dat')


def scan(root):
    """The pack's files, sorted, as manifest entries."""
    files = []
    for top, dirs, names in os.walk(root):
        dirs.sort()
        for name in sorted(names):
            full = os.path.join(top, name)
            rel = os.path.relpath(full, root).replace(os.sep, '/')
            if name.startswith('.') or not game_file(rel):
                continue
            files.append({'path': rel, 'size': os.path.getsize(full),
                          'sha256': sha256(full)})
    return files


def wrangler(*args, capture=False):
    """Runs a wrangler r2 object command against the bucket."""
    cmd = ['wrangler', 'r2', 'object'] + list(args) + ['--remote']
    out = subprocess.run(cmd, check=not capture, capture_output=capture,
                         text=True)
    return out.stdout if capture and out.returncode == 0 else None


def get_json(key):
    """An object of the bucket as JSON, or None when it is not there."""
    with tempfile.TemporaryDirectory() as tmp:
        dest = os.path.join(tmp, 'o.json')
        # a missing key fails but can leave an empty file
        if wrangler('get', f'{BUCKET}/{key}', '--file', dest,
                    capture=True) is None:
            return None
        with open(dest, encoding='utf-8') as f:
            return json.load(f)


def put_json(key, value):
    """Writes JSON to the bucket."""
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'o.json')
        with open(src, 'w', encoding='utf-8') as f:
            json.dump(value, f, indent=1)
        wrangler('put', f'{BUCKET}/{key}', '--file', src,
                 '--content-type', 'application/json')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    ap.add_argument('id', help='pack id, such as phoenix-era')
    ap.add_argument('folder', help='the folder that holds ROM, ROM2 ...')
    ap.add_argument('--name', required=True, help='name the launcher shows')
    ap.add_argument('--server', default='',
                    help='account profile it is for (phoenix, cexi, ...)')
    ap.add_argument('--dry-run', action='store_true',
                    help='print the manifest, upload nothing')
    a = ap.parse_args()

    files = scan(a.folder)
    if not files:
        sys.exit(f'{a.folder} has no files')
    manifest = {'id': a.id, 'name': a.name, 'server': a.server,
                'version': time.strftime('%Y%m%d%H%M%S'), 'files': files}
    total = sum(f['size'] for f in files)
    print(f'{a.id}: {len(files)} files, {total / 1048576:.1f} MB')
    if a.dry_run:
        print(json.dumps(manifest, indent=1)[:2000])
        return

    old = get_json(f'packs/{a.id}/manifest.json') or {'files': []}
    had = {f['path']: f['sha256'] for f in old['files']}
    for i, f in enumerate(files, 1):
        if had.get(f['path']) == f['sha256']:
            continue
        print(f"[{i}/{len(files)}] {f['path']}")
        wrangler('put', f"{BUCKET}/packs/{a.id}/files/{f['path']}",
                 '--file', os.path.join(a.folder, f['path']),
                 '--content-type', 'application/octet-stream')
    put_json(f'packs/{a.id}/manifest.json', manifest)

    index = get_json('index.json') or {'packs': []}
    entry = {k: manifest[k] for k in ('id', 'name', 'server', 'version')}
    entry.update(files=len(files), size=total)
    index['packs'] = [p for p in index['packs'] if p['id'] != a.id]
    index['packs'].append(entry)
    put_json('index.json', index)
    print(f"done: {a.id} {manifest['version']}")


if __name__ == '__main__':
    main()
