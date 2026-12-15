"""Freedom Cry's blunderbuss for Black Flag's campaign, as data only (Community Patches ModPackages).

Builds three mod folders from the player's own install (no game data is shipped):
  Mods/FcBlunderbuss  Freedom Cry's content package (dlc_10, PackageID 10) set to Automatic with only the 10 addons the
                      blunderbuss needs: action kit, anim sets, sounds, economy (shells), gameplay settings, graph,
                      action map bank, UI, Code Noir core and Freedom Cry's text lines.
  Mods/FcWheel        Black Flag's weapon selector layout (UIWheelContext_Container in Game Bootstrap Settings) with the
                      blunderbuss item (tool 20) first in the left tool row and in the Tools wheel, named and iconed.
  Mods/FcIcon         Black Flag's HUD icon library "blud" with Freedom Cry's IconWeaponsDLC_Shotgun symbol and texture.

Usage: py make_mods.py "<game folder>" [output folder, default: <game folder>]
Needs AC4BFSP 1.08 data with the Freedom Cry folder (dlc_10). Every edit checks the bytes it changes first.
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import forgelib as F

PKG = 0xea8b768f5          # ContentPackage "DLC_CN" (dlc_10/DataPC_10_dlc.forge)
BOOT = 0x800               # Game Bootstrap Settings (DataPC.forge)
WHEEL = 0x6d3d218bc        # UIWheelContext_Container record in it
BLUD = 0x17da5b25a         # HUD icon library "blud" (DataPC_extra.forge)
BLUDDLC = 0xae5994801      # Freedom Cry's icon library "bludDLC" (dlc_10)
BLUDDLC_TEX = (0xafa430f79, 0xafa430f7b)   # bludDLC_0_MapDesc, bludDLC_0_Map
ITEM = 0xa46240a02         # Black Flag's selector item for tool 20 (no icon or name in retail)
ADDONS = {0xb0fd20646, 0xb67969055, 0xabac2ea76, 0xb88538c66, 0xbc3da1485, 0xbf902c835, 0xb4ea6093b, 0xae5995b57,
          0x9e26d863f, 0x9bd3190ae}
OASIS_SHOTGUN = 40056300   # Freedom Cry's text line "Blunderbuss" (LocalizationDLCAddon)

def wstr(s): return struct.pack('<I', len(s)) + s.encode('utf-16le') + b'\0\0'

def package(body):
    # 13-byte object header, PackageID, InstallMode, holder count, 40-byte holders, 11-byte tail
    n = struct.unpack_from('<I', body, 21)[0]
    assert struct.unpack_from('<I', body, 13)[0] == 10 and n == 48 and len(body) == 25 + 40 * n + 11, 'unexpected package'
    keep = [h for h in (body[25 + 40 * i:65 + 40 * i] for i in range(n)) if struct.unpack_from('<Q', h, 19)[0] in ADDONS]
    assert len(keep) == len(ADDONS)
    return body[:17] + struct.pack('<II', 0, len(keep)) + b''.join(keep) + body[25 + 40 * n:]

def wheel(body):
    b = bytearray(body); H = b'\0' + ITEM.to_bytes(8, 'little')
    def bump(o, expect):
        v = struct.unpack_from('<I', b, o)[0]; assert v == expect, 'selector layout differs (%#x)' % o; struct.pack_into('<I', b, o, v + 1)
    assert len(b) == 10418 and b[0x26fb:0x2703] == (0x769adfaef).to_bytes(8, 'little'), 'selector layout differs'
    b[0x26fa:0x26fa] = H; bump(0x26f6, 4)        # quick selector, left tool row: blunderbuss first
    b[0x2635:0x2635] = H; bump(0x257d, 20)       # Tools wheel slot: appended
    assert b[0x181e:0x1822] == b'\0\0\0\0' and b[0x17f9:0x1801] == b'\xff\xff\xff\xff\0\0\0\0', 'selector item differs'
    b[0x181e:0x1822] = wstr('IconWeaponsDLC_Shotgun')                                   # FlashIconName
    b[0x17f9:0x1801] = struct.pack('<i', OASIS_SHOTGUN) + wstr('blunderbuss')           # name: text line + fallback
    return bytes(b)

# --- Scaleform (GFX) movie inside a FireData record
def _bits(d, p):
    st = {'bit': p * 8}
    def u(n):
        v = 0
        for _ in range(n): v = (v << 1) | ((d[st['bit'] >> 3] >> (7 - (st['bit'] & 7))) & 1); st['bit'] += 1
        return v
    return u, lambda: (st['bit'] + 7) >> 3
def _skip_rect(d, p): u, end = _bits(d, p); n = u(5); u(4 * n); return end()
def _skip_matrix(d, p):
    u, end = _bits(d, p)
    if u(1): n = u(5); u(2 * n)
    if u(1): n = u(5); u(2 * n)
    n = u(5); u(2 * n); return end()
def _bitmap_fills(d):
    p = _skip_rect(d, 2); n = d[p]; p += 1; offs = []
    for _ in range(n):
        t = d[p]; p += 1
        if t == 0: p += 3
        elif 0x40 <= t <= 0x43: offs.append(p); p = _skip_matrix(d, p + 2)
        else: raise ValueError('fill type %#x' % t)
    return offs
def _tags(g, p, end):
    out = []
    while p < end:
        h = struct.unpack_from('<H', g, p)[0]; c, ln = h >> 6, h & 63; q = p + 2
        if ln == 63: ln = struct.unpack_from('<I', g, q)[0]; q += 4
        out.append((c, g[q:q + ln])); p = q + ln
        if c == 0: break
    return out
def _tag(c, d):  # DefineShape always with the long header (as the tested build)
    return struct.pack('<H', (c << 6) | len(d)) + d if len(d) < 63 and c != 2 else struct.pack('<HI', (c << 6) | 63, len(d)) + d
def _movie(body):
    i = body.find(b'UEF'); L = struct.unpack_from('<I', body, i + 4)[0]; g = body[i:i + L]
    return i, L, g, 8 + (5 + 4 * (g[8] >> 3) + 7) // 8 + 4
def _id(d): return struct.unpack_from('<H', d)[0]

def blud(body, dlc_body):
    bi, bL, bg, bp = _movie(body); di, dL, dg, dp = _movie(dlc_body)
    BT = _tags(bg, bp, bL); DT = _tags(dg, dp, dL)
    assert any(c == 56 and b'IconWeaponsDLC_Shotgun\0' in d for c, d in DT), 'bludDLC differs'
    base = max(_id(d) for c, d in BT if c in (2, 22, 32, 83, 39, 246) and len(d) >= 2) + 1
    IMG, SHP, SPR = base, base + 1, base + 2
    img = [d for c, d in DT if c == 246 and _id(d) == 1][0]
    shp = bytearray([d for c, d in DT if c == 2 and _id(d) == 8][0])
    spr = [d for c, d in DT if c == 39 and _id(d) == 9][0]
    img = struct.pack('<H', IMG) + img[2:]
    shp[0:2] = struct.pack('<H', SHP); offs = _bitmap_fills(shp)
    assert [struct.unpack_from('<H', shp, o)[0] for o in offs] == [0xffff, 1]; struct.pack_into('<H', shp, offs[1], IMG)
    inner = _tags(spr, 4, len(spr)); assert [c for c, _ in inner] == [26, 1, 0]
    po = bytearray(inner[0][1]); assert po[0] == 0x06 and struct.unpack_from('<H', po, 3)[0] == 8; struct.pack_into('<H', po, 3, SHP)
    spr = struct.pack('<HH', SPR, 1) + _tag(26, bytes(po)) + _tag(1, b'') + _tag(0, b'')
    add = _tag(246, img) + _tag(2, bytes(shp)) + _tag(39, spr) + _tag(56, struct.pack('<HH', 1, SPR) + b'IconWeaponsDLC_Shotgun\0')
    assert bg[-6:] == bytes.fromhex('400040000000'), 'blud movie end differs'
    ng = bytearray(bg[:-6] + add + bg[-6:]); struct.pack_into('<I', ng, 4, len(ng))
    tail = body[bi + bL:]   # NameCRC, FontDescriptors (0), TextureFiles (1 ref), 4 empty arrays
    assert tail[4:8] == b'\0\0\0\0' and struct.unpack_from('<I', tail, 8)[0] == 1 and tail[12:14] == b'\1\0', 'blud textures differ'
    tail = tail[:8] + struct.pack('<I', 2) + tail[12:22] + b'\1\0' + BLUDDLC_TEX[0].to_bytes(8, 'little') + tail[22:]
    return body[:bi - 4] + struct.pack('<I', len(ng)) + bytes(ng) + tail

def build(game, out):
    dlc = os.path.join(game, 'dlc_10', 'DataPC_10_dlc.forge')
    made = []
    def one(name, entry, df):
        stored = df.serialize(); assert F.Datafile(stored).records[0].body == df.records[0].body
        p = os.path.join(out, 'Mods', name, 'DataPC_%s.forge' % name)
        F.write_forge(p, game, [(entry.id, entry.cls, entry.name, stored)]); made.append(p)
    e = F.find_entry(dlc, PKG); d = F.Datafile(e.read()); d.records[0].body = package(d.records[0].body); one('FcBlunderbuss', e, d)
    e = F.find_entry(os.path.join(game, 'DataPC.forge'), BOOT); d = F.Datafile(e.read())
    r = d.find(WHEEL); r.body = wheel(r.body); one('FcWheel', e, d)
    e = F.find_entry(os.path.join(game, 'DataPC_extra.forge'), BLUD); d = F.Datafile(e.read())
    src = F.Datafile(F.find_entry(dlc, BLUDDLC).read())
    d.records[0].body = blud(d.records[0].body, src.records[0].body)
    for rid in BLUDDLC_TEX:
        assert d.find(rid) is None; d.records.append(src.find(rid))
    one('FcIcon', e, d)
    return made

if __name__ == '__main__':
    if len(sys.argv) < 2: sys.exit(__doc__)
    for p in build(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else sys.argv[1]): print(p, os.path.getsize(p))
