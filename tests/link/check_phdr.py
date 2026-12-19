# check_phdr.py FILE - checks the program headers of an ELF64 output:
#  * PT_GNU_RELRO exists and its end is rounded to the common 4 KiB page;
#  * every PT_LOAD satisfies p_offset % p_align == p_vaddr % p_align;
#  * no PT_LOAD starts inside the page(s) that RELRO protects: the 64 KiB
#    page of every later PT_LOAD begins at or after the RELRO end;
#  * the PT_LOAD holding the start of RELRO is writable.
# Prints "ok" or a reason and exits 1.
import struct, sys

d = open(sys.argv[1], 'rb').read()
phoff, = struct.unpack_from('<Q', d, 0x20)
phentsize, phnum = struct.unpack_from('<HH', d, 0x36)
PT_LOAD, PT_GNU_RELRO = 1, 0x6474e552
ph = []
for i in range(phnum):
    t, fl, off, va, pa, fs, ms, al = struct.unpack_from('<IIQQQQQQ', d, phoff + i * phentsize)
    ph.append(dict(t=t, fl=fl, off=off, va=va, fs=fs, ms=ms, al=al))

def fail(msg):
    print(msg)
    sys.exit(1)

relro = [p for p in ph if p['t'] == PT_GNU_RELRO]
if len(relro) != 1:
    fail('expected one PT_GNU_RELRO')
rs = relro[0]['va']
rend = rs + relro[0]['ms']
if rend % 0x1000:
    fail('RELRO end %#x is not rounded to 4 KiB' % rend)
loads = [p for p in ph if p['t'] == PT_LOAD]
for p in loads:
    if p['al'] and p['off'] % p['al'] != p['va'] % p['al']:
        fail('PT_LOAD at %#x: offset and address not congruent' % p['va'])
holder = [p for p in loads if p['va'] <= rs < p['va'] + p['ms']]
if not holder or not (holder[0]['fl'] & 2):
    fail('RELRO start is not in a writable PT_LOAD')
for p in loads:
    if p['va'] >= rend and (p['va'] & ~0xffff) < rend:
        fail('PT_LOAD at %#x shares a page with the RELRO end %#x' % (p['va'], rend))
print('ok')
