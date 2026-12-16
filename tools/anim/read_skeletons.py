"""Read the reference skeleton (bones, parents, reference pose) out of the game's cooked USkeleton assets.

Usage: python read_skeletons.py <folder with extracted *_Skeleton.uasset/.uexp> <output folder>
Writes one <skeleton name>.json per skeleton, in the same format the mod's in-game dump uses.
The cooked export is unversioned properties followed by the native FReferenceSkeleton:
  int32 N, N x (FName name, int32 parent)      RawRefBoneInfo
  int32 N, N x FTransform (10 doubles)         RawRefBonePose  (quat xyzw, translation, scale)
Instead of decoding the property block, this scans the export for the first place both arrays fit.
"""
import json, os, struct, sys

def read_names(uasset):
    d = open(uasset, 'rb').read()
    o = 4
    legacy = struct.unpack_from('<i', d, o)[0]; o += 4
    if legacy != -4: o += 4                       # LegacyUE3Version
    o += 4                                        # FileVersionUE4
    if legacy <= -8: o += 4                       # FileVersionUE5
    o += 4                                        # FileVersionLicenseeUE4
    n = struct.unpack_from('<i', d, o)[0]; o += 4 + n * 20   # custom versions
    o += 4                                        # TotalHeaderSize
    ln = struct.unpack_from('<i', d, o)[0]; o += 4 + (ln if ln >= 0 else -ln * 2)   # FolderName
    o += 4                                        # PackageFlags
    count, offset = struct.unpack_from('<ii', d, o)
    names, o = [], offset
    for _ in range(count):
        ln = struct.unpack_from('<i', d, o)[0]; o += 4
        if ln >= 0:
            s = d[o:o + ln - 1].decode('latin-1'); o += ln
        else:
            s = d[o:o - ln * 2 - 2].decode('utf-16-le'); o += -ln * 2
        o += 4                                    # hashes
        names.append(s)
    return names

def find_ref_skeleton(d, names):
    for o in range(0, len(d) - 16, 1):
        n = struct.unpack_from('<i', d, o)[0]
        if not 20 <= n <= 2000: continue
        end = o + 4 + n * 12
        if end + 4 + n * 80 > len(d): continue
        bones, ok = [], True
        for i in range(n):
            ni, num, parent = struct.unpack_from('<iii', d, o + 4 + i * 12)
            if not (0 <= ni < len(names)) or num < 0 or num > 1000 or (i == 0 and parent != -1) or (i > 0 and not 0 <= parent < i):
                ok = False; break
            name = names[ni] if num == 0 else '%s_%d' % (names[ni], num - 1)
            bones.append((name, parent))
        if not ok or struct.unpack_from('<i', d, end)[0] != n: continue
        pose = [struct.unpack_from('<10d', d, end + 4 + i * 80) for i in range(n)]
        return bones, pose
    return None

src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
for root, _, files in os.walk(src):
    for f in files:
        if not f.endswith('.uasset'): continue
        base = os.path.join(root, f[:-7])
        names = read_names(base + '.uasset')
        found = find_ref_skeleton(open(base + '.uexp', 'rb').read(), names)
        rel = os.path.relpath(base, src).replace('\\', '/')
        game_path = '/Game/' + rel.split('Content/', 1)[1] + '.' + f[:-7]
        if not found:
            print('FAILED', rel); continue
        bones, pose = found
        out = {'skeleton': game_path, 'source': 'pak', 'bones': [
            {'name': b, 'parent': bones[p][0] if p >= 0 else 'None', 'rot': list(t[0:4]), 'pos': list(t[4:7]), 'scale': list(t[7:10])}
            for (b, p), t in zip(bones, pose)]}
        json.dump(out, open(os.path.join(dst, f[:-7] + '.json'), 'w'), indent=1)
        print('OK', f[:-7], len(bones), 'bones')
