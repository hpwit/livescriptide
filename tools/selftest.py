#!/usr/bin/env python3
"""The files the SelfTest example prints (base64 between "BEGIN name size" and
"END" lines) out of a serial log, into a folder; the other lines are shown.

  python3 tools/selftest.py serial.log out/
"""
import base64
import os
import sys


def main(log, out):
    os.makedirs(out, exist_ok=True)
    text = open(log, 'rb').read().decode(errors='replace').replace('\r', '')
    name, parts = None, None
    for line in text.split('\n'):
        if line.startswith('BEGIN '):
            name, parts = line.split()[1], []
        elif line == 'END' and parts is not None:
            data = base64.b64decode(''.join(parts))
            open(os.path.join(out, name), 'wb').write(data)
            print(f'-> {os.path.join(out, name)} ({len(data)} bytes)')
            parts = None
        elif parts is not None:
            parts.append(line)
        elif line.strip():
            print(line)
        if line.startswith('SELFTEST'):
            break


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
