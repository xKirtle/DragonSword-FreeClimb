# Make a byte pattern for the function at an address: rip-relative displacements and call/jmp targets wildcarded,
# grown until it matches once in .text.   python sig.py <addr> [...]
import sys, re
sys.argv, args = ['fn.py', '--x'], sys.argv[1:]
exec(open(__file__.replace('sig.py', 'fn.py')).read().split('if __name__')[0])
md.detail = True
v, vs, r, rs, _ = next(s for s in secs if s[4] == ".text")
text = data[r:r + rs]
for a in args:
    a = int(a, 16)
    pat = []
    for i in md.disasm(data[off(a):off(a) + 200], a):
        b = list(i.bytes)
        wild = [False] * len(b)
        if i.disp_offset and i.disp_size and ('rip' in i.op_str or i.mnemonic.startswith('j') or i.mnemonic == 'call'):
            for k in range(i.disp_offset, i.disp_offset + i.disp_size): wild[k] = True
        if i.imm_offset and (i.mnemonic == 'call' or i.mnemonic.startswith('j')):
            for k in range(i.imm_offset, len(b)): wild[k] = True
        pat += [None if w else x for x, w in zip(b, wild)]
        if len(pat) >= 24:
            rx = b''.join(b'.' if x is None else re.escape(bytes([x])) for x in pat)
            n = len(re.findall(rx, text, re.S))
            if n == 1: break
    print(hex(a), n, len(pat), '{' + ', '.join('-1' if x is None else hex(x) for x in pat) + '}')
