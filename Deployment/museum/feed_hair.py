#!/usr/bin/env python3
"""Pipe private, authorized speech to one Development museum process over SSH."""
import base64
import binascii
import fcntl
import json
import os
from pathlib import Path
import sys
import time


def push(folder, msg):
    if not isinstance(msg, dict):
        raise ValueError()
    if 'action' in msg:
        data = {'start': b'\x01', 'stop': b'\x02', 'quit': b'\x03'}[msg['action']]
    else:
        data = base64.b64decode(msg['pcm'], validate=True)
        if not data or len(data) % 2 or len(data) > 480000:
            raise ValueError()
    with (folder / 'last').open('a+') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        f.seek(0)
        index = int(f.read() or 0) + 1
        stamp = time.time_ns() // 1000000
        tmp = folder / '.staging'
        tmp.write_bytes(data)
        tmp.replace(folder / f'{index:08d}.bin')
        f.seek(0)
        f.truncate(0)
        f.write(str(index))
        f.truncate()
    return {'ok': True, 'id': index, 'at_ms': stamp}


def serve(folder, source, out):
    for line in source:
        try:
            if len(line) > 641000:
                raise ValueError()
            result = push(folder, json.loads(line))
        except (OSError, ValueError, KeyError, TypeError, binascii.Error):
            result = {'ok': False}
        print(json.dumps(result), file=out, flush=True)


if __name__ == '__main__':
    os.umask(0o077)
    if len(sys.argv) != 2:
        sys.exit('Pass one private, fresh -UserDir directory of the running game')
    root = Path(sys.argv[1]).resolve(strict=True)
    if root.stat().st_mode & 0o077 or root.stat().st_uid != os.getuid():
        sys.exit('Expected your private -UserDir with mode 0700')
    folder = root / 'Saved' / 'Stream'
    if folder.resolve() != folder:
        sys.exit('Unexpected link in stream path')
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    serve(folder, sys.stdin, sys.stdout)
