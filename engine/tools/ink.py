import os
class R:
    def __init__(s, b): s.b = b; s.p = 0
    def u8(s): v = s.b[s.p]; s.p += 1; return v
    def u16(s): v = (s.b[s.p] << 8) | s.b[s.p+1]; s.p += 2; return v
    def s16(s): v = s.u16(); return v - 65536 if v & 0x8000 else v
    def utf(s): n = s.u16(); v = s.b[s.p:s.p+n]; s.p += n; return v.decode('utf-8','replace')
    def raw(s, n): v = s.b[s.p:s.p+n]; s.p += n; return v
def read_strings(r): return [r.utf() for _ in range(r.u8())]
def parse_script(buf):
    r = R(buf); st = read_strings(r)
    for n in (5, 1, 2, 3, 4):
        c = r.u8(); r.raw(c * (2 if n == 3 else 1))
    typ = r.u8(); default = None
    if typ == 1: default = st[r.u8()-1]
    elif typ == 2: default = r.u16()
    props = {}
    for _ in range(r.u8()): pid = r.u8(); props[pid] = r.u16()
    code = r.raw(r.u16())
    return dict(strings=st, default=default, props=props, code=bytes(code))
def parse_room(buf):
    r = R(buf); st = read_strings(r)
    for sz in (1, 2, 3): c = r.u8(); r.raw(c * sz)
    items = []
    for _ in range(r.u8()):
        it = {'type': r.u8()}; t = it['type']
        if t == 1:
            it['x']=r.s16(); it['y']=r.s16(); it['o']=r.u8(); k=r.u8()
            if k == 1: it['img'] = st[r.u8()-1]
            elif k == 2: it['imgnum'] = r.u16()
        elif 2 <= t <= 6:
            it['x']=r.s16(); it['y']=r.s16(); it['w']=r.u8(); it['h']=r.u8()
        k = r.u8(); it['script'] = st[k-1] if k else None
        items.append(it)
    return dict(strings=st, items=items)
def parse_node(code, p, st):
    hdr = code[p]; p += 1; op = hdr & 63; argc = hdr >> 6
    if argc == 3: argc = code[p]; p += 1
    if op == 5:
        nb = 1 if argc == 0 else 2 if argc == 1 else 4
        return ('int', int.from_bytes(code[p:p+nb], 'big', signed=True)), p + nb
    if op == 6: return ('str', st[code[p]-1]), p + 1
    if op == 2: return ('op', 2, []), p
    args = []
    for _ in range(argc): a, p = parse_node(code, p, st); args.append(a)
    return ('op', op, args), p
def fmt(n):
    if n[0] == 'int': return str(n[1])
    if n[0] == 'str': return repr(n[1])
    return f"op{n[1]}(" + ", ".join(fmt(a) for a in n[2]) + ")"
def parse_prop(s, pid):
    code = s['code']; p = s['props'][pid]; out = []
    ends = sorted(set(s['props'].values()) | {len(code)}); lim = min(e for e in ends if e > p)
    while p < lim: n, p = parse_node(code, p, s['strings']); out.append(n)
    return out
