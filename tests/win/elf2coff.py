#!/usr/bin/env python3
"""Converts an andoc x86_64 ELF relocatable object into a PE/COFF object.

    tests/win/elf2coff.py in.o out.obj

Test helper for the Windows target until andoc has its own PE linker: the
result links with mingw-w64 (x86_64-w64-mingw32-gcc). objcopy -O pe-x86-64
mistranslates R_X86_64_PC32 (it writes IMAGE_REL_AMD64_ADDR32), so this does
the translation itself:

    R_X86_64_PC32 / PLT32  -> IMAGE_REL_AMD64_REL32, in-place addend A + 4
    R_X86_64_64            -> IMAGE_REL_AMD64_ADDR64, in-place addend A
    R_X86_64_32 / 32S      -> IMAGE_REL_AMD64_ADDR32, in-place addend A
    R_X86_64_32 in .pdata / .xdata -> IMAGE_REL_AMD64_ADDR32NB (image-relative:
                              andoc's convention for the Windows unwind tables)

Sections: .text* (code), .rodata* (-> .rdata*), .data*, .bss* (and other
NOBITS), .init_array / .fini_array (-> .ctors / .dtors, which mingw's startup
runs); notes, the symbol and string tables and relocation sections are not
copied. Local symbols become IMAGE_SYM_CLASS_STATIC, the others EXTERNAL
(weak definitions too); common symbols become COFF common symbols.
"""
import struct
import sys

SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOBITS = 1, 2, 3, 4, 8
SHT_INIT_ARRAY, SHT_FINI_ARRAY = 14, 15
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR = 1, 2, 4
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
R_64, R_PC32, R_32, R_PLT32, R_32S = 1, 2, 10, 4, 11


def die(msg):
    sys.stderr.write("elf2coff: %s\n" % msg)
    sys.exit(1)


def main():
    if len(sys.argv) != 3:
        die("usage: elf2coff.py in.o out.obj")
    data = open(sys.argv[1], "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        die("not an ELF64 little-endian object")
    (e_type, e_machine, _, _, _, e_shoff, _, _, _, _, e_shentsize, e_shnum,
     e_shstrndx) = struct.unpack_from("<HHIQQQIHHHHHH", data, 16)
    if e_machine != 62:
        die("not x86_64")
    shdrs = []
    for i in range(e_shnum):
        shdrs.append(struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + i * e_shentsize))

    def sec_bytes(i):
        sh = shdrs[i]
        return data[sh[4]:sh[4] + sh[5]]

    shstr = sec_bytes(e_shstrndx)

    def cstr(tab, off):
        return tab[off:tab.index(b"\0", off)].decode()

    names = [cstr(shstr, sh[0]) for sh in shdrs]

    # Sections to copy, in ELF order.
    out_secs = []      # dicts: elf index, name, flags, data, nobits size, relocs
    elf2coff_sec = {}
    for i, sh in enumerate(shdrs):
        name, typ, flags = names[i], sh[1], sh[2]
        if not (flags & SHF_ALLOC):
            continue
        if typ not in (SHT_PROGBITS, SHT_NOBITS, SHT_INIT_ARRAY, SHT_FINI_ARRAY):
            continue
        align = max(1, sh[8])
        if typ == SHT_INIT_ARRAY:
            cname = ".ctors"
        elif typ == SHT_FINI_ARRAY:
            cname = ".dtors"
        elif name.startswith(".rodata"):
            cname = ".rdata" + name[len(".rodata"):]
        else:
            cname = name
        if typ == SHT_NOBITS:
            ch = 0x00000080 | 0x40000000 | 0x80000000
        elif flags & SHF_EXECINSTR:
            ch = 0x00000020 | 0x20000000 | 0x40000000
        elif flags & SHF_WRITE:
            ch = 0x00000040 | 0x40000000 | 0x80000000
        else:
            ch = 0x00000040 | 0x40000000
        lg = min(align.bit_length() - 1, 13)
        ch |= (lg + 1) << 20
        elf2coff_sec[i] = len(out_secs) + 1
        out_secs.append({"elf": i, "name": cname, "ch": ch,
                         "data": bytearray(b"" if typ == SHT_NOBITS else sec_bytes(i)),
                         "size": sh[5], "nobits": typ == SHT_NOBITS, "relocs": []})

    # Symbols.
    symtab_i = next((i for i, sh in enumerate(shdrs) if sh[1] == SHT_SYMTAB), None)
    syms = []
    if symtab_i is not None:
        st = shdrs[symtab_i]
        strtab = sec_bytes(st[6])
        raw = sec_bytes(symtab_i)
        for k in range(len(raw) // 24):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from(
                "<IBBHQQ", raw, k * 24)
            syms.append((cstr(strtab, st_name), st_info >> 4, st_info & 15, st_shndx,
                         st_value, st_size))

    strtab_out = bytearray()
    coff_syms = []
    elf2coff_sym = {}

    def add_sym(name, value, secnum, typ, cls):
        if len(name.encode()) <= 8:
            nm = name.encode().ljust(8, b"\0")
        else:
            nm = struct.pack("<II", 0, 4 + len(strtab_out))
            strtab_out.extend(name.encode() + b"\0")
        coff_syms.append(nm + struct.pack("<IhHBB", value & 0xFFFFFFFF, secnum, typ, cls, 0))
        return len(coff_syms) - 1

    for k, (name, bind, typ, shndx, value, size) in enumerate(syms):
        if k == 0 or typ == 4:          # null, STT_FILE
            continue
        if typ == 3:                    # STT_SECTION: a static symbol at its start
            if shndx in elf2coff_sec:
                elf2coff_sym[k] = add_sym(out_secs[elf2coff_sec[shndx] - 1]["name"], 0,
                                          elf2coff_sec[shndx], 0, 3)
            continue
        ctype = 0x20 if typ == 2 else 0
        cls = 3 if bind == 0 else 2
        if shndx == SHN_UNDEF:
            elf2coff_sym[k] = add_sym(name, 0, 0, ctype, 2)
        elif shndx == SHN_COMMON:
            elf2coff_sym[k] = add_sym(name, size, 0, 0, 2)
        elif shndx == SHN_ABS:
            elf2coff_sym[k] = add_sym(name, value, -1, 0, cls)
        elif shndx in elf2coff_sec:
            elf2coff_sym[k] = add_sym(name, value, elf2coff_sec[shndx], ctype, cls)

    # Relocations.
    for i, sh in enumerate(shdrs):
        if sh[1] != SHT_RELA or sh[7] not in elf2coff_sec:
            continue
        sec = out_secs[elf2coff_sec[sh[7]] - 1]
        raw = sec_bytes(i)
        for k in range(len(raw) // 24):
            off, info, addend = struct.unpack_from("<QQq", raw, k * 24)
            rtype, rsym = info & 0xFFFFFFFF, info >> 32
            if rsym not in elf2coff_sym:
                die("relocation against a symbol that is not converted (%d)" % rsym)
            d = sec["data"]
            if rtype in (R_PC32, R_PLT32):
                struct.pack_into("<i", d, off, addend + 4)
                ctype = 4
            elif rtype == R_64:
                struct.pack_into("<q", d, off, addend)
                ctype = 1
            elif rtype == R_32 and names[sh[7]] in (".pdata", ".xdata"):
                struct.pack_into("<i", d, off, addend)
                ctype = 3
            elif rtype in (R_32, R_32S):
                struct.pack_into("<i", d, off, addend)
                ctype = 2
            else:
                die("unsupported relocation type %d in %s" % (rtype, names[sh[7]]))
            sec["relocs"].append(struct.pack("<IIH", off, elf2coff_sym[rsym], ctype))

    # Layout: header, section headers, raw data + relocations, symbols, strings.
    nsec = len(out_secs)
    pos = 20 + 40 * nsec
    for s in out_secs:
        if not s["nobits"]:
            s["ptr"] = pos
            pos += len(s["data"])
        if len(s["relocs"]) > 0xFFFF:
            die("too many relocations in one section")
        s["rptr"] = pos if s["relocs"] else 0
        pos += 10 * len(s["relocs"])
    symptr = pos
    out = bytearray(struct.pack("<HHIIIHH", 0x8664, nsec, 0, symptr, len(coff_syms), 0, 0))
    for s in out_secs:
        nm = s["name"].encode()
        if len(nm) <= 8:
            nm8 = nm.ljust(8, b"\0")
        else:
            nm8 = ("/%d" % (4 + len(strtab_out))).encode().ljust(8, b"\0")
            strtab_out.extend(nm + b"\0")
        out += nm8 + struct.pack("<IIIIIIHHI", 0, 0,
                                 s["size"], 0 if s["nobits"] else s["ptr"], s["rptr"], 0,
                                 len(s["relocs"]), 0, s["ch"])
    for s in out_secs:
        if not s["nobits"]:
            out += s["data"]
        for r in s["relocs"]:
            out += r
    for c in coff_syms:
        out += c
    out += struct.pack("<I", 4 + len(strtab_out)) + strtab_out
    open(sys.argv[2], "wb").write(out)


if __name__ == "__main__":
    main()
