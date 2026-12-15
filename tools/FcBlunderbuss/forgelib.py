"""Read and write AC4 Black Flag .forge archives (version 27) and their datafiles. Standard library only.

forge:    "scimitar\\0", u32 version 27, u64 data header offset (0x41A); data header +0x24 = first file set; a file set
          has u32 count, i64 index offset (+8), i64 next set (+0x10), i64 info offset (+0x20); index = {i64 offset,
          u64 id, i32 size} x count; info = 192 B per entry (+0x10 root class, +0x2C name).
datafile: u32 prefetch length, prefetch, container(header table), container(data stream).
          table: u16 count, {u64 id, u32 record size, u16 k, u16[k]}; record: u32 class, i32 body size,
          u32 name length (low 24 bits), name, prefix, body (last body-size bytes: u8 1, u64 id, u32 class, fields).
container: u64 magic 0x1004FA9957FBAA33, i16 1, u8 0, u16 max raw, u16 max packed, u16 blocks, {u16 raw, u16 packed}
          per block, then per block u32 adler32 (seed 0) and the bytes; a block is stored when packed == raw, else LZO1X.
"""
import struct, os, time

MAGIC = 0x1004FA9957FBAA33

def lzo1x_decompress(src, out_len):
    out = bytearray(); ip = 0
    def run(t, mask):
        nonlocal ip
        if t: return t
        t = mask
        while src[ip] == 0: t += 255; ip += 1
        t += src[ip]; ip += 1; return t
    def match(dist, n):
        s = len(out) - dist
        if s < 0: raise ValueError('lzo1x: lookbehind overrun')
        if dist >= n: out.extend(out[s:s + n])
        else:
            for k in range(n): out.append(out[s + k])
    state = 0; t = src[ip]; ip += 1
    if t > 17:
        n = t - 17; out += src[ip:ip + n]; ip += n; state = min(n, 4); t = src[ip]; ip += 1
    while True:
        if t >= 64:
            cnt = (t >> 5) + 1; dist = ((t >> 2) & 7) + (src[ip] << 3) + 1; ip += 1
        elif t >= 32:
            cnt = run(t & 31, 31) + 2; lo = src[ip]; hi = src[ip + 1]; ip += 2
            dist = ((hi << 8 | lo) >> 2) + 1; t = lo
        elif t >= 16:
            cnt = run(t & 7, 7) + 2; lo = src[ip]; hi = src[ip + 1]; ip += 2
            d = ((t & 8) << 11) + ((hi << 8 | lo) >> 2)
            if d == 0: break
            dist = d + 16384; t = lo
        elif state == 0:
            n = run(t, 15) + 3; out += src[ip:ip + n]; ip += n; state = 4; t = src[ip]; ip += 1; continue
        elif state < 4:
            cnt = 2; dist = (t >> 2) + (src[ip] << 2) + 1; ip += 1
        else:
            cnt = 3; dist = (t >> 2) + (src[ip] << 2) + 2049; ip += 1
        match(dist, cnt)
        lit = t & 3; out += src[ip:ip + lit]; ip += lit; state = lit; t = src[ip]; ip += 1
    if len(out) != out_len: raise ValueError('lzo1x: size %d != %d' % (len(out), out_len))
    return bytes(out)

def adler32_0(b):
    a = s = 0
    for i in range(0, len(b), 5552):
        for x in b[i:i + 5552]: a += x; s += a
        a %= 65521; s %= 65521
    return (s << 16) | a

def decode_container(b, at):
    if struct.unpack_from('<Q', b, at)[0] != MAGIC: raise ValueError('no container at %#x' % at)
    n = struct.unpack_from('<H', b, at + 15)[0]; pos = at + 17 + 4 * n; out = bytearray()
    for i in range(n):
        raw, packed = struct.unpack_from('<HH', b, at + 17 + 4 * i)
        blob = b[pos + 4:pos + 4 + packed]; pos += 4 + packed
        out += blob if packed >= raw else lzo1x_decompress(blob, raw)
    return bytes(out), pos

def container(data, max_block=0x8000):
    """One container with every block stored raw (the engine reads stored blocks; retail uses them too)."""
    blocks = [data[i:i + max_block] for i in range(0, len(data), max_block)]
    out = bytearray(struct.pack('<QhBHHH', MAGIC, 1, 0, max_block, max_block, len(blocks)))
    for k in blocks: out += struct.pack('<HH', len(k), len(k))
    for k in blocks: out += struct.pack('<I', adler32_0(k)) + k
    return bytes(out)

class Record:
    def __init__(s, id, cls, name, name_len_raw, prefix, body, extra):
        s.id, s.cls, s.name, s.name_len_raw, s.prefix, s.body, s.extra = id, cls, name, name_len_raw, prefix, body, extra

class Datafile:
    def __init__(s, stored):
        pl = struct.unpack_from('<I', stored)[0]; s.prefetch = stored[4:4 + pl]
        table, nxt = decode_container(stored, 4 + pl); data, end = decode_container(stored, nxt)
        if end != len(stored): raise ValueError('datafile has trailing bytes')
        n = struct.unpack_from('<H', table)[0]; te = 2; pos = 0; s.records = []
        for _ in range(n):
            rid, size, k = struct.unpack_from('<QIH', table, te); extra = list(struct.unpack_from('<%dH' % k, table, te + 14)); te += 14 + 2 * k
            cls, bsize, nl = struct.unpack_from('<IiI', data, pos); ln = nl & 0xFFFFFF
            name = data[pos + 12:pos + 12 + ln].decode('latin-1'); end = pos + size
            body = data[end - bsize:end]
            if struct.unpack_from('<Q', body, 1)[0] != rid: raise ValueError('record %#x body id mismatch' % rid)
            s.records.append(Record(rid, cls, name, nl, data[pos + 12 + ln:end - bsize], body, extra)); pos = end
        if pos != len(data): raise ValueError('records cover %d of %d bytes' % (pos, len(data)))
    def find(s, rid): return next((r for r in s.records if r.id == rid), None)
    def serialize(s):
        table = bytearray(struct.pack('<H', len(s.records))); stream = bytearray()
        for r in s.records:
            nb = r.name.encode('latin-1'); size = 12 + len(nb) + len(r.prefix) + len(r.body)
            table += struct.pack('<QIH', r.id, size, len(r.extra)) + struct.pack('<%dH' % len(r.extra), *r.extra)
            stream += struct.pack('<IiI', r.cls, len(r.body), (r.name_len_raw & 0xFF000000) | len(nb)) + nb + r.prefix + r.body
        return struct.pack('<I', len(s.prefetch)) + s.prefetch + container(bytes(table)) + container(bytes(stream))

class Entry:
    def __init__(s, forge, offset, id, size, cls, name): s.forge, s.offset, s.id, s.size, s.cls, s.name = forge, offset, id, size, cls, name
    def read(s):
        with open(s.forge, 'rb') as f: f.seek(s.offset); return f.read(s.size)

def forge_entries(path):
    with open(path, 'rb') as f:
        h = f.read(0x41A + 44)
        if h[:9] != b'scimitar\0' or struct.unpack_from('<I', h, 9)[0] != 27: raise ValueError('%s: not a version 27 forge' % path)
        so = struct.unpack_from('<q', h, 0x41A + 0x24)[0]; out = []
        while so >= 0:
            f.seek(so); sh = f.read(48); n = struct.unpack_from('<I', sh)[0]
            io, nxt, info = struct.unpack_from('<q', sh, 8)[0], struct.unpack_from('<q', sh, 0x10)[0], struct.unpack_from('<q', sh, 0x20)[0]
            f.seek(io); idx = f.read(20 * n); f.seek(info); inf = f.read(192 * n)
            for i in range(n):
                off, rid, size = struct.unpack_from('<qQi', idx, 20 * i); m = inf[192 * i:192 * i + 192]
                out.append(Entry(path, off, rid, size, struct.unpack_from('<I', m, 0x10)[0], m[0x2C:0xAC].split(b'\0')[0].decode('latin-1')))
            so = nxt
    return out

def find_entry(path, rid):
    e = next((e for e in forge_entries(path) if e.id == rid), None)
    if e is None: raise ValueError('%s has no entry %#x' % (path, rid))
    return e

def fnv64(s):
    h = 0xcbf29ce484222325
    for c in s.encode('latin-1'): h = ((h ^ c) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h

SLOTS, SET_AT = 5000, 1094

def write_forge(out_path, game_dir, entries, stamp=None):
    """A small forge like retail DataPC_TitleScreen.forge: entry 0 = its GlobalMetaFile (id 16), then `entries`
    = [(id, root class, name, stored bytes)]. 5000 index/info slots, data padded to 32 KiB."""
    g = find_entry(os.path.join(game_dir, 'DataPC_TitleScreen.forge'), 16)
    with open(g.forge, 'rb') as f:
        h = f.read(0x41A + 44); so = struct.unpack_from('<q', h, 0x41A + 0x24)[0]; f.seek(so); sh = f.read(48)
        f.seek(struct.unpack_from('<q', sh, 0x20)[0]); meta_info = f.read(192)
    meta = g.read()
    n = len(entries) + 1; index_at = SET_AT + 48; info_at = index_at + SLOTS * 20; info_end = info_at + SLOTS * 192
    b = bytearray(info_end)
    b[0:9] = b'scimitar\0'; struct.pack_into('<IQQI', b, 9, 27, 0x41A, 16, 1)
    dh = 0x41A
    struct.pack_into('<II', b, dh, n, 2); struct.pack_into('<iiIIq', b, dh + 0x14, -1, -1, SLOTS, 1, SET_AT)
    struct.pack_into('<IIqqiiqq', b, SET_AT, n, 2, index_at, -1, 0, SLOTS - 1, info_at, info_end)
    stamp = int(time.time()) & 0xFFFFFFFF if stamp is None else stamp
    data = bytearray()
    for i, (rid, cls, name, stored, info) in enumerate([(16, 0, 'GlobalMetaFile', meta, meta_info)] + [e + (None,) for e in entries]):
        off = info_end + len(data); data += stored
        struct.pack_into('<qQi', b, index_at + 20 * i, off, rid, len(stored))
        m = info_at + 192 * i
        if info is not None: b[m:m + 192] = info
        else:
            struct.pack_into('<iQ', b, m, len(stored), fnv64(name)); struct.pack_into('<I', b, m + 0x10, cls)
            struct.pack_into('<I', b, m + 0x28, stamp); nb = name.encode('latin-1')[:127]; b[m + 0x2C:m + 0x2C + len(nb)] = nb
            struct.pack_into('<I', b, m + 0xAC, 4); struct.pack_into('<I', b, m + 0xB8, 4)
        struct.pack_into('<ii', b, m + 0x1C, i + 1 if i + 1 < n else -1, -1 if i == 0 else i - 1)
        struct.pack_into('<i', b, m, len(stored))
    b += data
    if len(b) % 0x8000: b += bytes(0x8000 - len(b) % 0x8000)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, 'wb') as f: f.write(b)
    return len(b)
