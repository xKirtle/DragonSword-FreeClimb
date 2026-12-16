# Disassemble the whole function containing an address, using the exe's exception table (.pdata) for its bounds.
#   python fn.py <addr> [max_lines]          (addresses as in the running game, image base 0x140000000)
#   python fn.py --callers <addr>            direct call/jmp sites, each with the function containing it
# EXE defaults to the Steam install; set FC_EXE to override. Results are cached next to this script (pdata.npy).
import os, sys, struct, bisect
import numpy as np, capstone, pefile

EXE = os.environ.get("FC_EXE", r"C:\Program Files (x86)\Steam\steamapps\common\DragonSword  Awakening\DS\Binaries\Win64\DSClient-Win64-Shipping.exe")
pe = pefile.PE(EXE, fast_load=True)
BASE = pe.OPTIONAL_HEADER.ImageBase
data = open(EXE, "rb").read()
secs = [(s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData, s.Name.rstrip(b"\0").decode()) for s in pe.sections]

def off(va):
    rva = va - BASE
    for v, vs, r, rs, _ in secs:
        if v <= rva < v + max(vs, rs): return r + rva - v
    raise ValueError(hex(va))

cache = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pdata3.npy")
if os.path.exists(cache):
    funcs = np.load(cache)
else:
    v, vs, r, rs, _ = next(s for s in secs if s[4] == ".pdata")
    raw = np.frombuffer(data[r:r + vs - vs % 12], dtype="<u4").reshape(-1, 3)
    funcs = raw[raw[:, 0] != 0].astype(np.int64)
    funcs = funcs[np.argsort(funcs[:, 0])]
    np.save(cache, funcs)
starts = funcs[:, 0]

def parent(i):
    """Follow chained unwind info (UNW_FLAG_CHAININFO) to the primary entry of a function split into fragments."""
    for _ in range(16):
        u = off(BASE + int(funcs[i, 2]))
        flags, ncodes = data[u] >> 3, data[u + 2]
        if not flags & 4: return i
        c = u + 4 + ((ncodes + 1) & ~1) * 2
        begin = struct.unpack_from("<I", data, c)[0]
        j = int(np.searchsorted(starts, begin))
        if j >= len(starts) or starts[j] != begin: return i
        i = j
    return i

def func_of(va, primary=False):
    rva = va - BASE
    i = np.searchsorted(starts, rva, side="right") - 1
    while i >= 0 and not (funcs[i, 0] <= rva < funcs[i, 1]): i -= 1   # chained unwind entries: walk back
    if i < 0: return None
    if primary: i = parent(i)
    return (BASE + int(funcs[i, 0]), BASE + int(funcs[i, 1]))

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)

def dis(va, maxl=400, mark=None):
    f = func_of(va)
    if not f: print("no function for", hex(va)); return
    s, e = f
    print(f"function {hex(s)}..{hex(e)} ({e - s} bytes)")
    n = 0
    for i in md.disasm(data[off(s):off(e)], s):
        print((">> " if i.address == mark else "   ") + hex(i.address), i.mnemonic, i.op_str)
        n += 1
        if n >= maxl: print("   ..."); break

def callers(target):
    v, vs, r, rs, _ = next(s for s in secs if s[4] == ".text")
    t = np.frombuffer(data[r:r + rs], dtype=np.uint8)
    pos = np.nonzero((t == 0xE8) | (t == 0xE9))[0]
    pos = pos[pos < len(t) - 5]
    rel = t[pos + 1].astype(np.int64) | (t[pos + 2].astype(np.int64) << 8) | (t[pos + 3].astype(np.int64) << 16) | (t[pos + 4].astype(np.int64) << 24)
    rel = np.where(rel >= 2**31, rel - 2**32, rel)
    dest = BASE + v + pos + 5 + rel
    for h in pos[dest == target]:
        a = BASE + v + int(h)
        f = func_of(a)
        pf = func_of(a, primary=True)
        print(hex(a), "in", hex(f[0]) if f else "?", "(function", hex(pf[0]) + ")" if pf else "?")

if __name__ == "__main__":
    if sys.argv[1] == "--raw":   # --raw <addr> <bytes>: straight disassembly, ignoring function bounds
        a = int(sys.argv[2], 16)
        for i in md.disasm(data[off(a):off(a) + int(sys.argv[3], 0)], a): print("   " + hex(i.address), i.mnemonic, i.op_str)
    elif sys.argv[1] == "--callers":
        for a in sys.argv[2:]: print("callers of", a); callers(int(a, 16))
    else:
        a = int(sys.argv[1], 16)
        dis(a, int(sys.argv[2]) if len(sys.argv) > 2 else 400, mark=a)
