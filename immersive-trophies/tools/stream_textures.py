# Makes a trophy pack's textures streamed, as the game's own podium textures are: the archive keeps each texture up to
# 256 x 256 and names a loose .mipmaps file with the larger sizes, which the game reads when it needs them. Without
# this every trophy's full textures (about 32 MB a trophy) are loaded at each podium, whatever the track.
#
#   python tools/stream_textures.py <pack folder> <mipmaps folder>
#
# Edits the pack in place (package.bat runs it on the copy it ships; pack/ keeps the whole textures) and writes the
# .mipmaps files, which an "add-mipmaps" op in the same addon puts in the game folder under TARGET (erp/mipmaps.json).
# tools/lz4pack.rs, built to build/lz4pack.exe, packs them; without it they are written unpacked, about ten times the size.
#
# The third fragment of a streamed GfxSurfaceRes: u8 path length, the path below the game folder, u8 0, u32 levels, then
# a level each, largest first: u8 0, u8 compression (0 stored, 3 an LZ4 block), u64 offset, u64 packed size, u64 size;
# then two floats (0 and 1 on every stock trophy).
import json
import os
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texture  # noqa: E402

INLINE = 256  # what the stock trophy textures keep in the archive
TARGET = 'environment_package/core_assets/objects/textures/trophy/'
SUFFIX = '.2025.mipmaps'
PACKER = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'build', 'lz4pack.exe')


def descriptor(path, levels):
    p = path.encode('ascii')
    assert len(p) < 256, path
    return (bytes([len(p)]) + p + b'\0' + struct.pack('<I', len(levels))
            + b''.join(struct.pack('<BBQQQ', 0, *x) for x in levels) + struct.pack('<2f', 0.0, 1.0))


def chain(w, h):
    """[(width, height)] of a texture's levels, as texture.mip_chain makes them."""
    out = [(w, h)]
    while min(w, h) > 4:
        w, h = w // 2, h // 2
        out.append((w, h))
    return out


def write_mipmaps(pixels, block, w, h, out):
    """The levels above INLINE from a .pixels file, packed into out: [(compression, offset, packed size, size)]."""
    if os.path.isfile(PACKER):
        r = subprocess.run([PACKER, pixels, str(block), str(w), str(h), str(INLINE), out], check=True,
                           capture_output=True, text=True)
        return [tuple(map(int, line.split())) for line in r.stdout.splitlines()]
    data, levels, p = open(pixels, 'rb').read(), [], 0
    for lw, lh in chain(w, h):
        if max(lw, lh) <= INLINE:
            break
        n = (lw // 4) * (lh // 4) * block
        levels.append((0, p, n, n))
        p += n
    open(out, 'wb').write(data[:p])
    return levels


def stream(pack, mips, image, view):
    """One texture: its GfxSurfaceRes op and its GfxSRVResource op. Returns (bytes left in the archive, bytes in the
    .mipmaps file, bytes before), or None when it is small enough to stay whole."""
    head_file, pixels_file = (os.path.join(pack, s) for s in image['sources'])
    _, _, fmt, w, h, _, count, *_ = struct.unpack('<10I', open(head_file, 'rb').read())
    if max(w, h) <= INLINE:
        return None
    sizes, block = chain(w, h), texture.BLOCK_BYTES[fmt]
    before = os.path.getsize(pixels_file)
    assert len(sizes) == count and before == sum(a // 4 * (b // 4) * block for a, b in sizes), pixels_file
    name = image['resource'][len('eaid://'):-len('.image')]
    path = TARGET + name.rsplit('/', 1)[1] + SUFFIX  # one folder for all of them, whatever the texture's own
    out = os.path.join(mips, path.rsplit('/', 1)[1])
    levels = write_mipmaps(pixels_file, block, w, h, out)
    taken = sum(x[3] for x in levels)
    kept = sizes[len(levels):]
    data = open(pixels_file, 'rb').read()[taken:]
    assert len(data) == sum(a // 4 * (b // 4) * block for a, b in kept)
    open(pixels_file, 'wb').write(data)
    open(head_file, 'wb').write(texture.surface_head(fmt, *kept[0], len(kept)))
    open(os.path.join(pack, view['sources'][0]), 'wb').write(texture.view(fmt, len(kept), 'eaid://' + name + '.image'))
    desc = image['sources'][0][:-len('.head')] + '.stream'
    open(os.path.join(pack, desc), 'wb').write(descriptor(path, levels))
    image['sources'].append(desc)
    return len(data), os.path.getsize(out), before


def main():
    if len(sys.argv) != 3:
        raise SystemExit('stream_textures.py <pack folder> <mipmaps folder>')
    pack, mips = sys.argv[1:]
    path = os.path.join(pack, 'pack.json')
    doc = json.load(open(path, encoding='utf-8'))
    os.makedirs(mips, exist_ok=True)
    jobs = []
    for t in doc['trophies']:
        ops = {o['resource']: o for o in t['ops'] if o['op'] == 'add-resource'}
        jobs += [(o, ops[r[:-len('.image')]]) for r, o in ops.items()
                 if o['type'] == 'GfxSurfaceRes' and len(o['sources']) == 2]
    names = [i['resource'].rsplit('/', 1)[1].lower() for i, _ in jobs]
    if len(names) != len(set(names)):
        raise SystemExit(f'two textures share a name: {sorted(n for n in set(names) if names.count(n) > 1)[:5]}')
    if not os.path.isfile(PACKER):
        print(f'no {PACKER}: the .mipmaps files are written unpacked')
    with ThreadPoolExecutor(4) as ex:
        done = [x for x in ex.map(lambda j: stream(pack, mips, *j), jobs) if x]
    json.dump(doc, open(path, 'w', newline='\n'), indent=2)
    kept, packed, before = (sum(x[i] for x in done) / 1e6 for i in range(3))
    print(f'{len(done)} textures streamed: {before:.0f} MB in the podium archive -> {kept:.0f} MB, and {packed:.0f} MB of '
          f'.mipmaps files')


if __name__ == '__main__':
    main()
