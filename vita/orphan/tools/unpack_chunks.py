#!/usr/bin/env python3
"""Unpack INK-engine chunk files (chunks/*.bin) into a directory tree.

Format (derived from M.a(byte[], Vector, byte, byte) in the decompiled MIDlet):
  u8   entry_count
  repeat entry_count times:
      u8   name_len
      name (name_len bytes)
      u16  data_len  (big endian)
      data (data_len bytes)
"""
import sys, os, json

def parse(buf):
    n = buf[0]; p = 1; out = []
    for _ in range(n):
        nl = buf[p]; p += 1
        name = buf[p:p+nl].decode('latin-1'); p += nl
        dl = (buf[p] << 8) | buf[p+1]; p += 2
        out.append((name, buf[p:p+dl])); p += dl
    return out, p

def main(src, dst):
    index = {}
    for fn in sorted(os.listdir(src)):
        if not fn.endswith('.bin'): continue
        buf = open(os.path.join(src, fn), 'rb').read()
        entries, end = parse(buf)
        trailing = len(buf) - end
        print(f"{fn}: {len(entries)} entries, parsed {end}/{len(buf)} bytes (trailing {trailing})")
        for name, data in entries:
            safe = name.replace(':', '_').replace('..', '_')
            path = os.path.join(dst, fn[:-4], safe)
            os.makedirs(os.path.dirname(path) or '.', exist_ok=True)
            open(path, 'wb').write(data)
            index.setdefault(fn, []).append({'name': name, 'size': len(data)})
    json.dump(index, open(os.path.join(dst, 'index.json'), 'w'), indent=1)

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
