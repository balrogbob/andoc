// asm_x86_64.c - x86_64 instructions for the built-in assembler (asm.h).
//
// Both syntaxes are parsed into the same operands, in Intel's order
// (destination first), which are then matched against the forms in x86_forms.
// Where two encodings of an instruction mean the same, the first form that
// fits is the one GNU as writes.
#include "asm.h"

//
// The instruction table
//
// Each line is a group: OPERANDS FLAGS|NAME:OPCODE NAME:OPCODE ...
//
// An operand is a letter for what it is and where its number goes, then one
// for its size.
//   general registers and memory:
//     E register or memory (ModRM.rm)    R register (ModRM.rm)   M memory
//     G register (ModRM.reg)             B register (VEX.vvvv)
//     O register (low bits of opcode)    g register, in both ModRM fields
//     A al, ax, eax, rax                 C cl      D dx
//     i like E, after '*' in AT&T syntax
//   others:
//     I immediate      1 the number 1    J jump target    j short jump target
//     Z memory at an address of 64 bits  X (%rsi)         Y %es:(%rdi)
//     S segment register, s the same in the opcode, c control, d debug register
//     F x87 register   f %st             * nothing: the suffix gives the size
//   vectors:
//     V register (ModRM.reg)             H register (VEX.vvvv)
//     W register or memory               U register (ModRM.rm)
//     L register (in an immediate)       T memory with a vector index
//     P, Q, N MMX: ModRM.reg, ModRM.rm or memory, ModRM.rm
//     0 %xmm0
// Sizes of general registers, memory and immediates:
//     b w d q    8, 16, 32, 64 bits      t 80 bits        n any
//     v 16, 32 or 64 (with flag 6: 16 or 64)    y 32 or 64    u 16 or 32
//     a 8, 16, 32 or 64; the opcode grows by 1 if it is not 8
//     e 32 or 64 without difference
//     s (immediate) 8 bits, sign-extended to the operand size
//     z (immediate) as the operand size, 32 bits sign-extended for 64
// Sizes of vectors: o xmm, h ymm, x either; b w d q: xmm, memory of this
//     size; H, Q, E: a half, a quarter, an eighth of x.
//
// Flags:
//     0-3   opcode map: none, 0f, 0f38, 0f3a
//     p r f prefix 66, f3, f2            W  REX.W or VEX.W
//     s     takes a size suffix          6  64 bits without REX.W
//     X i   x87: suffix s l t, suffix s l ll
//     S     fsub and fdiv: AT&T names are swapped, see parse_mnemonic
//     V     VEX only                     l  VEX.L
//     A     also VEX, with a 'v' before the name
//     a     the same with another source in VEX.vvvv
//     y     x may be ymm in those
//     m     also MMX, without the prefix
//
// '?' in a name stands for a condition, '#' for 132, 213 and 231 (FMA). An
// opcode of several bytes includes a fixed ModRM byte; /n is ModRM.reg.

static const char x86_forms[] =
  // integers
  "Ea,Ga 0s|add:00 or:08 adc:10 sbb:18 and:20 sub:28 xor:30 cmp:38 test:84 mov:88\n"
  "Ga,Ma 0s|add:02 or:0A adc:12 sbb:1A and:22 sub:2A xor:32 cmp:3A test:84 mov:8A\n"
  "Ev,Is 0s|add:83/0 or:83/1 adc:83/2 sbb:83/3 and:83/4 sub:83/5 xor:83/6 cmp:83/7\n"
  "Aa,Ia 0s|add:04 or:0C adc:14 sbb:1C and:24 sub:2C xor:34 cmp:3C test:A8\n"
  "Ea,Ia 0s|add:80/0 or:80/1 adc:80/2 sbb:80/3 and:80/4 sub:80/5 xor:80/6 cmp:80/7 test:F6/0\n"
  "Ob,Ib 0s|mov:B0\n"
  "Ou,Iz 0s|mov:B8\n"
  "Ea,Ia 0s|mov:C6/0\n"
  "Oq,Iq 0Ws|mov:B8 movabs:B8\n"
  "Aa,Za 0s|mov:A0 movabs:A0\n"
  "Za,Aa 0s|mov:A2 movabs:A2\n"
  "Rw,S 0ps|mov:8C\n"
  "Re,S 0s|mov:8C\n"
  "Mw,S 0s|mov:8C\n"
  "S,Rw 0s|mov:8E\n"
  "S,Re 0s|mov:8E\n"
  "S,Mw 0s|mov:8E\n"
  "Rq,c 1s|mov:20\n"
  "Rq,d 1s|mov:21\n"
  "c,Rq 1s|mov:22\n"
  "d,Rq 1s|mov:23\n"
  "Gv,Eb 1s|movzb:B6 movsb:BE movzx:B6 movsx:BE\n"
  "Gy,Ew 1s|movzw:B7 movsw:BF movzx:B7 movsx:BF\n"
  "Gq,Ed 0Ws|movsl:63 movsxd:63 movsx:63\n"
  "Gd,Ed 0|movsxd:63\n"
  "Gv,Mv 2s|movbe:F0\n"
  "Mv,Gv 2s|movbe:F1\n"
  "My,Gy 1s|movnti:C3\n"
  "Gv,Mn 0s|lea:8D\n"
  "Ov,Av 0s|xchg:90\n"
  "Av,Ov 0s|xchg:90\n"
  "Ea,Ga 0s|xchg:86\n"
  "Ga,Ma 0s|xchg:86\n"
  "Ea,Ga 1s|cmpxchg:B0 xadd:C0\n"
  "Ea 0s|inc:FE/0 dec:FE/1 not:F6/2 neg:F6/3 mul:F6/4 imul:F6/5 div:F6/6 idiv:F6/7\n"
  "Aa,Ea 0s|div:F6/6 idiv:F6/7\n"
  "Gv,Ev 1s|imul:AF bsf:BC bsr:BD cmov?:40 ud1:B9 ud0:FF\n"
  "Gv,Ev 1rs|popcnt:B8 tzcnt:BC lzcnt:BD\n"
  "Gv,Ev,Is 0s|imul:6B\n"
  "Gv,Ev,Iz 0s|imul:69\n"
  "gv,Is 0s|imul:6B\n"
  "gv,Iz 0s|imul:69\n"
  "Ea,1 0s|rol:D0/0 ror:D0/1 rcl:D0/2 rcr:D0/3 shl:D0/4 sal:D0/4 shr:D0/5 sar:D0/7\n"
  "Ea,C 0s|rol:D2/0 ror:D2/1 rcl:D2/2 rcr:D2/3 shl:D2/4 sal:D2/4 shr:D2/5 sar:D2/7\n"
  "Ea,Ib 0s|rol:C0/0 ror:C0/1 rcl:C0/2 rcr:C0/3 shl:C0/4 sal:C0/4 shr:C0/5 sar:C0/7\n"
  "Ea 0s|rol:D0/0 ror:D0/1 rcl:D0/2 rcr:D0/3 shl:D0/4 sal:D0/4 shr:D0/5 sar:D0/7\n"
  "Ev,Gv,Ib 1s|shld:A4 shrd:AC\n"
  "Ev,Gv,C 1s|shld:A5 shrd:AD\n"
  "Ev,Gv 1s|shld:A5 shrd:AD bt:A3 bts:AB btr:B3 btc:BB\n"
  "Ev,Ib 1s|bt:BA/4 bts:BA/5 btr:BA/6 btc:BA/7\n"
  "Oy 1s|bswap:C8\n"
  "Eb 1s|set?:90/0\n"
  "Ov 06s|push:50 pop:58\n"
  "Is 06s|push:6A\n"
  "Iz 06s|push:68\n"
  "Ev 06s|push:FF/6 pop:8F/0\n"
  "s 1|push:80 pop:81 pushq:80 popq:81\n"
  "s 1p|pushw:80 popw:81\n"
  // jumps
  "J 0|jmp:E9 call:E8 jmpq:E9 callq:E8\n"
  "J 1|j?:80\n"
  "j 0|loop:E2 loope:E1 loopz:E1 loopne:E0 loopnz:E0 jrcxz:E3 jecxz:E3\n"
  "iv 06s|jmp:FF/4 call:FF/2\n"
  "id 0|ljmp:FF/5 lcall:FF/3 ljmpl:FF/5 lcalll:FF/3\n"
  "iq 0W|ljmpq:FF/5 lcallq:FF/3\n"
  "iw 0p|ljmpw:FF/5 lcallw:FF/3\n"
  " 0|ret:C3 retq:C3 lret:CB retf:CB lretl:CB iret:CF iretl:CF iretd:CF leave:C9 leaveq:C9 int3:CC int1:F1 icebp:F1\n"
  " 0W|lretq:CB retfq:CB iretq:CF\n"
  " 0p|retw:C3 lretw:CB iretw:CF leavew:C9\n"
  "Iw 0|ret:C2 retq:C2 lret:CA lretl:CA retf:CA\n"
  "Iw 0W|lretq:CA retfq:CA\n"
  "Iw,Ib 0|enter:C8 enterq:C8\n"
  "Ib 0|int:CD xabort:C6F8\n"
  "J 0|xbegin:C7F8\n"
  // without operands
  " 0|nop:90 cltd:99 cdq:99 cwtl:98 cwde:98 clc:F8 cld:FC cli:FA cmc:F5 hlt:F4 lahf:9F sahf:9E stc:F9 std:FD sti:FB "
  "pushf:9C popf:9D pushfq:9C popfq:9D wait:9B fwait:9B xlat:D7 xlatb:D7\n"
  " 0W|cqto:99 cqo:99 cltq:98 cdqe:98\n"
  " 0p|cwtd:99 cwd:99 cbtw:98 cbw:98 pushfw:9C popfw:9D\n"
  " 0r|pause:90\n"
  "Xb 0|xlat:D7 xlatb:D7\n"
  // strings
  " 0|movsb:A4 cmpsb:A6 stosb:AA lodsb:AC scasb:AE insb:6C outsb:6E movsl:A5 cmpsl:A7 stosl:AB lodsl:AD scasl:AF insl:6D "
  "outsl:6F movsd:A5 cmpsd:A7 stosd:AB lodsd:AD scasd:AF insd:6D outsd:6F\n"
  " 0p|movsw:A5 cmpsw:A7 stosw:AB lodsw:AD scasw:AF insw:6D outsw:6F\n"
  " 0W|movsq:A5 cmpsq:A7 stosq:AB lodsq:AD scasq:AF\n"
  "Ya,Xa 0s|movs:A4\n"
  "Xa,Ya 0s|cmps:A6\n"
  "Ya 0s|stos:AA scas:AE\n"
  "Xa 0s|lods:AC\n"
  "Ya,Aa 0s|stos:AA\n"
  "Aa,Xa 0s|lods:AC\n"
  "Aa,Ya 0s|scas:AE\n"
  "Ya,D 0s|ins:6C\n"
  "D,Xa 0s|outs:6E\n"
  "Aa,Ib 0s|in:E4\n"
  "Aa,D 0s|in:EC\n"
  "Ib,Aa 0s|out:E6\n"
  "D,Aa 0s|out:EE\n"
  "*,Ib 0s|in:E4 out:E6\n"
  "*,D 0s|in:EC out:EE\n"
  // system
  " 1|syscall:05 clts:06 sysret:07 sysretl:07 invd:08 wbinvd:09 ud2:0B ud2a:0B wrmsr:30 rdtsc:31 rdmsr:32 rdpmc:33 "
  "sysenter:34 sysexit:35 sysexitl:35 getsec:37 emms:77 cpuid:A2 rsm:AA lfence:AEE8 mfence:AEF0 sfence:AEF8 vmcall:01C1 "
  "vmlaunch:01C2 vmresume:01C3 vmxoff:01C4 monitor:01C8 mwait:01C9 clac:01CA stac:01CB encls:01CF xgetbv:01D0 "
  "xsetbv:01D1 vmfunc:01D4 xend:01D5 xtest:01D6 enclu:01D7 vmrun:01D8 vmmcall:01D9 vmload:01DA vmsave:01DB stgi:01DC "
  "clgi:01DD skinit:01DE serialize:01E8 rdpkru:01EE wrpkru:01EF swapgs:01F8 rdtscp:01F9 monitorx:01FA mwaitx:01FB "
  "clzero:01FC rdpru:01FD\n"
  " 1W|sysretq:07 sysexitq:35\n"
  " 1r|endbr64:1EFA endbr32:1EFB wbnoinvd:09 saveprevssp:01EA setssbsy:01E8\n"
  " 1f|xsusldtrk:01E8 xresldtrk:01E9\n"
  "Mn 1|sgdt:01/0 sidt:01/1 lgdt:01/2 lidt:01/3 invlpg:01/7 fxsave:AE/0 fxrstor:AE/1 xsave:AE/4 xrstor:AE/5 "
  "xsaveopt:AE/6 clflush:AE/7 xrstors:C7/3 xsavec:C7/4 xsaves:C7/5 vmptrld:C7/6 vmptrst:C7/7 prefetch:0D/0 "
  "prefetchw:0D/1 prefetchwt1:0D/2 prefetchnta:18/0 prefetcht0:18/1 prefetcht1:18/2 prefetcht2:18/3 cldemote:1C/0\n"
  "Mn 1W|fxsave64:AE/0 fxrstor64:AE/1 xsave64:AE/4 xrstor64:AE/5 xsaveopt64:AE/6 xrstors64:C7/3 xsavec64:C7/4 "
  "xsaves64:C7/5\n"
  "Mn 1p|clflushopt:AE/7 clwb:AE/6 vmclear:C7/6\n"
  "Mn 1r|vmxon:C7/6 clrssbsy:AE/6 rstorssp:01/5\n"
  "Mq 1s|cmpxchg8b:C7/1\n"
  "Mo 1W|cmpxchg16b:C7/1\n"
  "Ew 1s|lldt:00/2 ltr:00/3 verr:00/4 verw:00/5 lmsw:01/6\n"
  "Rw 1ps|sldt:00/0 str:00/1\n"
  "Re 1s|sldt:00/0 str:00/1\n"
  "Rv 1s|smsw:01/4\n"
  "Mw 1s|sldt:00/0 str:00/1 smsw:01/4\n"
  "Gw,Ew 1ps|lar:02 lsl:03\n"
  "Ge,Ew 1s|lar:02 lsl:03\n"
  "Ge,Re 1s|lar:02 lsl:03\n"
  "Eq,Gq 1|vmread:78\n"
  "Gq,Eq 1|vmwrite:79\n"
  "Ev 1s|nop:1F/0\n"
  "Rv 1s|rdrand:C7/6 rdseed:C7/7\n"
  "Ry 1rs|rdfsbase:AE/0 rdgsbase:AE/1 wrfsbase:AE/2 wrgsbase:AE/3\n"
  "Ey 1rs|ptwrite:AE/4\n"
  "Rq 1r|rdpid:C7/7 umonitor:AE/6\n"
  "Rd 1r|rdsspd:1E/1 incsspd:AE/5\n"
  "Rq 1rW|rdsspq:1E/1 incsspq:AE/5\n"
  "Rd 1p|tpause:AE/6\n"
  "Rd 1f|umwait:AE/6\n"
  "Md,Gd 2|wrssd:F6\n"
  "Mq,Gq 2W|wrssq:F6\n"
  "Md,Gd 2p|wrussd:F5\n"
  "Mq,Gq 2pW|wrussq:F5\n"
  "Gq,Mn 2p|invept:80 invvpid:81 invpcid:82 movdir64b:F8\n"
  "Gq,Mn 2f|enqcmd:F8\n"
  "Gq,Mn 2r|enqcmds:F8\n"
  "My,Gy 2s|movdiri:F9\n"
  "Gy,Ey 2ps|adcx:F6\n"
  "Gy,Ey 2rs|adox:F6\n"
  "Gd,Ed 2f|crc32:F1 crc32l:F1\n"
  "Gq,Eq 2fW|crc32:F1 crc32q:F1\n"
  "Gd,Eb 2f|crc32:F0 crc32b:F0\n"
  "Gq,Eb 2fW|crc32:F0 crc32b:F0\n"
  "Gd,Ew 2fp|crc32:F1 crc32w:F1\n"
  "Gy,By,Ey 2Vs|andn:F2\n"
  "Gy,Ey,By 2Vs|bzhi:F5 bextr:F7\n"
  "Gy,Ey,By 2Vps|shlx:F7\n"
  "Gy,Ey,By 2Vrs|sarx:F7\n"
  "Gy,Ey,By 2Vfs|shrx:F7\n"
  "By,Ey 2Vs|blsr:F3/1 blsmsk:F3/2 blsi:F3/3\n"
  "Gy,By,Ey 2Vrs|pext:F5\n"
  "Gy,By,Ey 2Vfs|pdep:F5 mulx:F6\n"
  "Gy,Ey,Ib 3Vfs|rorx:F0\n"
  // x87
  "Md 0X|fadd:D8/0 fmul:D8/1 fcom:D8/2 fcomp:D8/3 fsub:D8/4 fsubr:D8/5 fdiv:D8/6 fdivr:D8/7 fld:D9/0 fst:D9/2 fstp:D9/3\n"
  "Mq 0X|fadd:DC/0 fmul:DC/1 fcom:DC/2 fcomp:DC/3 fsub:DC/4 fsubr:DC/5 fdiv:DC/6 fdivr:DC/7 fld:DD/0 fst:DD/2 fstp:DD/3\n"
  "Mt 0X|fld:DB/5 fstp:DB/7\n"
  "Mw 0i|fiadd:DE/0 fimul:DE/1 ficom:DE/2 ficomp:DE/3 fisub:DE/4 fisubr:DE/5 fidiv:DE/6 fidivr:DE/7 fild:DF/0 fisttp:DF/1 "
  "fist:DF/2 fistp:DF/3\n"
  "Md 0i|fiadd:DA/0 fimul:DA/1 ficom:DA/2 ficomp:DA/3 fisub:DA/4 fisubr:DA/5 fidiv:DA/6 fidivr:DA/7 fild:DB/0 fisttp:DB/1 "
  "fist:DB/2 fistp:DB/3\n"
  "Mq 0i|fild:DF/5 fisttp:DD/1 fistp:DF/7\n"
  "f,F 0|fadd:D8C0 fmul:D8C8 fsub:D8E0 fsubr:D8E8 fdiv:D8F0 fdivr:D8F8 fcomi:DBF0 fucomi:DBE8 fcomip:DFF0 fcompi:DFF0 "
  "fucomip:DFE8 fucompi:DFE8 fcmovb:DAC0 fcmovnae:DAC0 fcmove:DAC8 fcmovbe:DAD0 fcmovna:DAD0 fcmovu:DAD8 fcmovnb:DBC0 "
  "fcmovae:DBC0 fcmovne:DBC8 fcmovnbe:DBD0 fcmova:DBD0 fcmovnu:DBD8\n"
  "F,f 0|fadd:DCC0 fmul:DCC8 faddp:DEC0 fmulp:DEC8\n"
  "F,f 0S|fsub:DCE8 fsubr:DCE0 fdiv:DCF8 fdivr:DCF0 fsubp:DEE8 fsubrp:DEE0 fdivp:DEF8 fdivrp:DEF0\n"
  "F 0|fadd:D8C0 fmul:D8C8 fcom:D8D0 fcomp:D8D8 fsub:D8E0 fsubr:D8E8 fdiv:D8F0 fdivr:D8F8 fld:D9C0 fxch:D9C8 ffree:DDC0 "
  "fst:DDD0 fstp:DDD8 fucom:DDE0 fucomp:DDE8 faddp:DEC0 fmulp:DEC8 fcomi:DBF0 fucomi:DBE8 fcomip:DFF0 fcompi:DFF0 "
  "fucomip:DFE8 fucompi:DFE8 ffreep:DFC0\n"
  "F 0S|fsubp:DEE8 fsubrp:DEE0 fdivp:DEF8 fdivrp:DEF0\n"
  " 0S|fsub:DEE9 fsubr:DEE1 fdiv:DEF9 fdivr:DEF1 fsubp:DEE9 fsubrp:DEE1 fdivp:DEF9 fdivrp:DEF1\n"
  " 0|fadd:DEC1 fmul:DEC9 faddp:DEC1 fmulp:DEC9 fcom:D8D1 fcomp:D8D9 fxch:D9C9 fnop:D9D0 fchs:D9E0 fabs:D9E1 ftst:D9E4 "
  "fxam:D9E5 fld1:D9E8 fldl2t:D9E9 fldl2e:D9EA fldpi:D9EB fldlg2:D9EC fldln2:D9ED fldz:D9EE f2xm1:D9F0 fyl2x:D9F1 "
  "fptan:D9F2 fpatan:D9F3 fxtract:D9F4 fprem1:D9F5 fdecstp:D9F6 fincstp:D9F7 fprem:D9F8 fyl2xp1:D9F9 fsqrt:D9FA "
  "fsincos:D9FB frndint:D9FC fscale:D9FD fsin:D9FE fcos:D9FF fucompp:DAE9 fnclex:DBE2 fninit:DBE3 fclex:9BDBE2 "
  "finit:9BDBE3 fucom:DDE1 fucomp:DDE9 fcompp:DED9 fnstsw:DFE0 fstsw:9BDFE0 fcomi:DBF1 fucomi:DBE9 fcomip:DFF1 "
  "fcompi:DFF1 fucomip:DFE9 fucompi:DFE9\n"
  "Aw 0s|fnstsw:DFE0 fstsw:9BDFE0\n"
  "Mw 0s|fldcw:D9/5 fnstcw:D9/7 fstcw:9BD9/7 fnstsw:DD/7 fstsw:9BDD/7\n"
  "Mn 0|fldenv:D9/4 fnstenv:D9/6 fstenv:9BD9/6 frstor:DD/4 fnsave:DD/6 fsave:9BDD/6 fbld:DF/4 fbstp:DF/6\n"
  // SSE and AVX: moves
  "Vx,Wx 1Ay|movups:10 movaps:28\n"
  "Wx,Vx 1Ay|movups:11 movaps:29\n"
  "Vx,Wx 1pAy|movupd:10 movapd:28 movdqa:6F\n"
  "Wx,Vx 1pAy|movupd:11 movapd:29 movdqa:7F\n"
  "Vx,Wx 1rAy|movdqu:6F\n"
  "Wx,Vx 1rAy|movdqu:7F\n"
  "Vo,Md 1rA|movss:10\n"
  "Md,Vo 1rA|movss:11\n"
  "Vo,Uo 1ra|movss:10\n"
  "Uo,Ho,Vo 1rV|vmovss:11\n"
  "Vo,Mq 1fA|movsd:10\n"
  "Mq,Vo 1fA|movsd:11\n"
  "Vo,Uo 1fa|movsd:10\n"
  "Uo,Ho,Vo 1fV|vmovsd:11\n"
  "Vo,Mq 1a|movlps:12 movhps:16\n"
  "Mq,Vo 1A|movlps:13 movhps:17\n"
  "Vo,Uo 1a|movhlps:12 movlhps:16\n"
  "Vo,Mq 1pa|movlpd:12 movhpd:16\n"
  "Mq,Vo 1pA|movlpd:13 movhpd:17\n"
  "Mx,Vx 1Ay|movntps:2B\n"
  "Mx,Vx 1pAy|movntpd:2B movntdq:E7\n"
  "Mq,Pq 1|movntq:E7\n"
  "Vx,Mx 2pAy|movntdqa:2A\n"
  "Vx,Mx 1fAy|lddqu:F0\n"
  "Vo,Wq 1rA|movq:7E\n"
  "Wq,Vo 1pA|movq:D6\n"
  "Pq,Qq 1|movq:6F\n"
  "Qq,Pq 1|movq:7F\n"
  "Vo,Ed 1pA|movd:6E\n"
  "Ed,Vo 1pA|movd:7E\n"
  "Pq,Ed 1|movd:6E\n"
  "Ed,Pq 1|movd:7E\n"
  "Vo,Eq 1pAW|movq:6E movd:6E\n"
  "Eq,Vo 1pAW|movq:7E movd:7E\n"
  "Pq,Eq 1W|movq:6E movd:6E\n"
  "Eq,Pq 1W|movq:7E movd:7E\n"
  "Vo,Nq 1r|movq2dq:D6\n"
  "Pq,Uo 1f|movdq2q:D6\n"
  "Vo,Uo 1pA|maskmovdqu:F7\n"
  "Pq,Nq 1|maskmovq:F7\n"
  "Ge,Ux 1Ay|movmskps:50\n"
  "Ge,Ux 1pAy|movmskpd:50 pmovmskb:D7\n"
  "Ge,Nq 1|pmovmskb:D7\n"
  "Md 1A|ldmxcsr:AE/2 stmxcsr:AE/3\n"
  // floating point
  "Vx,Wx 1Ay|sqrtps:51 rsqrtps:52 rcpps:53 cvtdq2ps:5B\n"
  "Vx,Wx 1pAy|sqrtpd:51 cvtps2dq:5B\n"
  "Vx,Wx 1rAy|movsldup:12 movshdup:16 cvttps2dq:5B\n"
  "Vx,Wx 1ay|unpcklps:14 unpckhps:15 andps:54 andnps:55 orps:56 xorps:57 addps:58 mulps:59 subps:5C minps:5D divps:5E "
  "maxps:5F\n"
  "Vx,Wx 1pay|unpcklpd:14 unpckhpd:15 andpd:54 andnpd:55 orpd:56 xorpd:57 addpd:58 mulpd:59 subpd:5C minpd:5D divpd:5E "
  "maxpd:5F haddpd:7C hsubpd:7D addsubpd:D0\n"
  "Vx,Wx 1fay|haddps:7C hsubps:7D addsubps:D0\n"
  "Vo,Wd 1ra|sqrtss:51 rsqrtss:52 rcpss:53 addss:58 mulss:59 cvtss2sd:5A subss:5C minss:5D divss:5E maxss:5F\n"
  "Vo,Wq 1fa|sqrtsd:51 addsd:58 mulsd:59 cvtsd2ss:5A subsd:5C minsd:5D divsd:5E maxsd:5F\n"
  "Vo,Wd 1A|ucomiss:2E comiss:2F\n"
  "Vo,Wq 1pA|ucomisd:2E comisd:2F\n"
  "Vo,Wq 1fA|movddup:12\n"
  "Vh,Wh 1fV|vmovddup:12\n"
  "Vx,WH 1Ay|cvtps2pd:5A\n"
  "Vx,WH 1rAy|cvtdq2pd:E6\n"
  "Vo,Wo 1pA|cvtpd2ps:5A cvttpd2dq:E6\n"
  "Vo,Wo 1fA|cvtpd2dq:E6\n"
  "Vo,Wh 1pV|vcvtpd2ps:5A vcvttpd2dq:E6 vcvtpd2psy:5A vcvttpd2dqy:E6\n"
  "Vo,Wh 1fV|vcvtpd2dq:E6 vcvtpd2dqy:E6\n"
  "Vo,Wo 1pV|vcvtpd2psx:5A vcvttpd2dqx:E6\n"
  "Vo,Wo 1fV|vcvtpd2dqx:E6\n"
  "Vo,Ey 1rsa|cvtsi2ss:2A\n"
  "Vo,Ey 1fsa|cvtsi2sd:2A\n"
  "Gy,Wd 1rsA|cvttss2si:2C cvtss2si:2D\n"
  "Gy,Wq 1fsA|cvttsd2si:2C cvtsd2si:2D\n"
  "Vo,Qq 1|cvtpi2ps:2A\n"
  "Vo,Qq 1p|cvtpi2pd:2A\n"
  "Pq,Wq 1|cvttps2pi:2C cvtps2pi:2D\n"
  "Pq,Wo 1p|cvttpd2pi:2C cvtpd2pi:2D\n"
  "Vx,Wx,Ib 1ay|cmpps:C2 shufps:C6\n"
  "Vx,Wx,Ib 1pay|cmppd:C2 shufpd:C6\n"
  "Vo,Wd,Ib 1ra|cmpss:C2\n"
  "Vo,Wq,Ib 1fa|cmpsd:C2\n"
  "Vx,Wx,Ib 3pAy|roundps:08 roundpd:09\n"
  "Vo,Wd,Ib 3pa|roundss:0A insertps:21\n"
  "Vo,Wq,Ib 3pa|roundsd:0B\n"
  "Vx,Wx,Ib 3pay|blendps:0C blendpd:0D pblendw:0E dpps:40 mpsadbw:42 pclmulqdq:44\n"
  "Vo,Wo,Ib 3pa|dppd:41\n"
  "Re,Vo,Ib 3pA|extractps:17\n"
  "Md,Vo,Ib 3pA|extractps:17\n"
  // integer vectors
  "Vx,Wx 1paym|punpcklbw:60 punpcklwd:61 punpckldq:62 packsswb:63 pcmpgtb:64 pcmpgtw:65 pcmpgtd:66 packuswb:67 "
  "punpckhbw:68 punpckhwd:69 punpckhdq:6A packssdw:6B pcmpeqb:74 pcmpeqw:75 pcmpeqd:76 paddq:D4 pmullw:D5 psubusb:D8 "
  "psubusw:D9 pminub:DA pand:DB paddusb:DC paddusw:DD pmaxub:DE pandn:DF pavgb:E0 pavgw:E3 pmulhuw:E4 pmulhw:E5 "
  "psubsb:E8 psubsw:E9 pminsw:EA por:EB paddsb:EC paddsw:ED pmaxsw:EE pxor:EF pmuludq:F4 pmaddwd:F5 psadbw:F6 psubb:F8 "
  "psubw:F9 psubd:FA psubq:FB paddb:FC paddw:FD paddd:FE\n"
  "Vx,Wx 1pay|punpcklqdq:6C punpckhqdq:6D\n"
  "Vx,Wo 1paym|psrlw:D1 psrld:D2 psrlq:D3 psraw:E1 psrad:E2 psllw:F1 pslld:F2 psllq:F3\n"
  "Ux,Ib 1paym|psrlw:71/2 psraw:71/4 psllw:71/6 psrld:72/2 psrad:72/4 pslld:72/6 psrlq:73/2 psllq:73/6\n"
  "Ux,Ib 1pay|psrldq:73/3 pslldq:73/7\n"
  "Vx,Wx,Ib 1pAy|pshufd:70\n"
  "Vx,Wx,Ib 1rAy|pshufhw:70\n"
  "Vx,Wx,Ib 1fAy|pshuflw:70\n"
  "Pq,Qq,Ib 1|pshufw:70\n"
  "Vo,Re,Ib 1pa|pinsrw:C4\n"
  "Vo,Mw,Ib 1pa|pinsrw:C4\n"
  "Pq,Re,Ib 1|pinsrw:C4\n"
  "Pq,Mw,Ib 1|pinsrw:C4\n"
  "Ge,Uo,Ib 1pA|pextrw:C5\n"
  "Ge,Nq,Ib 1|pextrw:C5\n"
  "Mw,Vo,Ib 3pA|pextrw:15\n"
  "Vo,Re,Ib 3pa|pinsrb:20\n"
  "Vo,Mb,Ib 3pa|pinsrb:20\n"
  "Vo,Ed,Ib 3pa|pinsrd:22\n"
  "Vo,Eq,Ib 3paW|pinsrq:22\n"
  "Re,Vo,Ib 3pA|pextrb:14\n"
  "Mb,Vo,Ib 3pA|pextrb:14\n"
  "Ed,Vo,Ib 3pA|pextrd:16\n"
  "Eq,Vo,Ib 3pAW|pextrq:16\n"
  "Vx,Wx 2paym|pshufb:00 phaddw:01 phaddd:02 phaddsw:03 pmaddubsw:04 phsubw:05 phsubd:06 phsubsw:07 psignb:08 psignw:09 "
  "psignd:0A pmulhrsw:0B\n"
  "Vx,Wx 2pAym|pabsb:1C pabsw:1D pabsd:1E\n"
  "Vx,Wx,Ib 3paym|palignr:0F\n"
  "Vx,Wx 2pay|pmuldq:28 pcmpeqq:29 packusdw:2B pcmpgtq:37 pminsb:38 pminsd:39 pminuw:3A pminud:3B pmaxsb:3C pmaxsd:3D "
  "pmaxuw:3E pmaxud:3F pmulld:40 aesenc:DC aesenclast:DD aesdec:DE aesdeclast:DF\n"
  "Vx,Wx 2pAy|ptest:17\n"
  "Vo,Wo 2pA|phminposuw:41 aesimc:DB\n"
  "Vo,Wo,Ib 3pA|pcmpestrm:60 pcmpestri:61 pcmpistrm:62 pcmpistri:63 aeskeygenassist:DF\n"
  "Vx,WH 2pAy|pmovsxbw:20 pmovsxwd:23 pmovsxdq:25 pmovzxbw:30 pmovzxwd:33 pmovzxdq:35\n"
  "Vx,WQ 2pAy|pmovsxbd:21 pmovsxwq:24 pmovzxbd:31 pmovzxwq:34\n"
  "Vx,WE 2pAy|pmovsxbq:22 pmovzxbq:32\n"
  "Vo,Wo 2p|pblendvb:10 blendvps:14 blendvpd:15 gf2p8mulb:CF\n"
  "Vo,Wo,0 2p|pblendvb:10 blendvps:14 blendvpd:15\n"
  "Vo,Wo,Ib 3p|gf2p8affineqb:CE gf2p8affineinvqb:CF\n"
  "Vo,Wo 2|sha1nexte:C8 sha1msg1:C9 sha1msg2:CA sha256rnds2:CB sha256msg1:CC sha256msg2:CD\n"
  "Vo,Wo,0 2|sha256rnds2:CB\n"
  "Vo,Wo,Ib 3|sha1rnds4:CC\n"
  // AVX
  " 1V|vzeroupper:77\n"
  " 1Vl|vzeroall:77\n"
  "Vx,Wx 2pV|vtestps:0E vtestpd:0F\n"
  "Vx,WH 2pV|vcvtph2ps:13\n"
  "WH,Vx,Ib 3pV|vcvtps2ph:1D\n"
  "Vx,Hx,Wx 2pV|vpermilps:0C vpermilpd:0D vpsrlvd:45 vpsravd:46 vpsllvd:47 vgf2p8mulb:CF\n"
  "Vx,Hx,Wx 2pVW|vpsrlvq:45 vpsllvq:47\n"
  "Vx,Wx,Ib 3pV|vpermilps:04 vpermilpd:05\n"
  "Vx,Hx,Wx,Ib 3pV|vpblendd:02\n"
  "Vx,Hx,Wx,Ib 3pVW|vgf2p8affineqb:CE vgf2p8affineinvqb:CF\n"
  "Vx,Hx,Wx,Lx 3pV|vblendvps:4A vblendvpd:4B vpblendvb:4C\n"
  "Vx,Wd 2pV|vbroadcastss:18 vpbroadcastd:58\n"
  "Vh,Wq 2pV|vbroadcastsd:19\n"
  "Vh,Mo 2pV|vbroadcastf128:1A vbroadcasti128:5A\n"
  "Vx,Wb 2pV|vpbroadcastb:78\n"
  "Vx,Ww 2pV|vpbroadcastw:79\n"
  "Vx,Wq 2pV|vpbroadcastq:59\n"
  "Wo,Vh,Ib 3pV|vextractf128:19 vextracti128:39\n"
  "Vh,Hh,Wo,Ib 3pV|vinsertf128:18 vinserti128:38\n"
  "Vh,Hh,Wh,Ib 3pV|vperm2f128:06 vperm2i128:46\n"
  "Vh,Hh,Wh 2pV|vpermps:16 vpermd:36\n"
  "Vh,Wh,Ib 3pVW|vpermq:00 vpermpd:01\n"
  "Vx,Hx,Mx 2pV|vmaskmovps:2C vmaskmovpd:2D vpmaskmovd:8C\n"
  "Mx,Hx,Vx 2pV|vmaskmovps:2E vmaskmovpd:2F vpmaskmovd:8E\n"
  "Vx,Hx,Mx 2pVW|vpmaskmovq:8C\n"
  "Mx,Hx,Vx 2pVW|vpmaskmovq:8E\n"
  "Vx,Tx,Hx 2pV|vgatherdps:92 vpgatherdd:90\n"
  "Vx,Tx,Hx 2pVW|vgatherqpd:93 vpgatherqq:91\n"
  "Vx,To,Hx 2pVW|vgatherdpd:92 vpgatherdq:90\n"
  "Vo,Tx,Ho 2pV|vgatherqps:93 vpgatherqd:91\n"
  "Vx,Hx,Wx 2pV|vfmaddsub#ps:96 vfmsubadd#ps:97 vfmadd#ps:98 vfmsub#ps:9A vfnmadd#ps:9C vfnmsub#ps:9E\n"
  "Vx,Hx,Wx 2pVW|vfmaddsub#pd:96 vfmsubadd#pd:97 vfmadd#pd:98 vfmsub#pd:9A vfnmadd#pd:9C vfnmsub#pd:9E\n"
  "Vo,Ho,Wd 2pV|vfmadd#ss:99 vfmsub#ss:9B vfnmadd#ss:9D vfnmsub#ss:9F\n"
  "Vo,Ho,Wq 2pVW|vfmadd#sd:99 vfmsub#sd:9B vfnmadd#sd:9D vfnmsub#sd:9F\n";

enum {
  F_P = 1, F_R = 2, F_F = 4, F_W = 8, F_SUFFIX = 16, F_64 = 32, F_FLT = 64, F_INT = 128, F_SWAP = 256,
  F_VEX = 512, F_L = 1024, F_AVX = 2048, F_NDS = 4096, F_YMM = 8192, F_MMX = 16384,
};
static const char flag_chars[] = "prfWs6XiSVlAaym";

#define MAX_OPS 5

typedef struct {
  uint8_t nops, map;
  uint16_t flags;
  char kind[MAX_OPS], size[MAX_OPS];
} Group;

typedef struct {
  const char *name;
  uint8_t len;
  uint8_t nop;           // bytes of the opcode
  int8_t digit;          // ModRM.reg, or -1
  uint32_t op;
  uint16_t group;
  int next;              // with the same hash
} Entry;

enum { HASH_SIZE = 4096 };
static Group *groups;
static Entry *entries;
static int nentries, cap_entries;
static int first_entry[HASH_SIZE], last_entry[HASH_SIZE];   // number + 1

static const char *const cond_codes[] = {
  "o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g",
  "c", "nc", "nae", "nb", "z", "nz", "na", "nbe", "pe", "po", "nge", "nl", "ng", "nle",
};
static const uint8_t cond_numbers[] = {
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 2, 3, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15,
};

static unsigned hash_name(const char *s, int n) {
  unsigned h = 0;
  for (int i = 0; i < n; i++)
    h = h * 31 + (unsigned char)s[i];
  return (h ^ h >> 12) % HASH_SIZE;
}

static void add_entry(Entry e) {
  if (nentries == cap_entries) {
    cap_entries = cap_entries ? cap_entries * 2 : 2048;
    entries = realloc(entries, sizeof(Entry) * cap_entries);
  }
  unsigned h = hash_name(e.name, e.len);
  entries[nentries++] = e;
  if (last_entry[h])
    entries[last_entry[h] - 1].next = nentries;
  else
    first_entry[h] = nentries;
  last_entry[h] = nentries;
}

static int hex_digit(int c) { return c <= '9' ? c - '0' : c - 'A' + 10; }

static void read_table(void) {
  int ngroups = 0, n = 0;
  for (const char *p = x86_forms; *p; p++)
    n += *p == '\n';
  groups = xcalloc(n, sizeof(Group));
  for (const char *p = x86_forms; *p; p++) {
    Group *g = &groups[ngroups];
    for (; *p != ' '; p += *p == ',') {
      g->kind[g->nops] = *p++;
      if (*p != ',' && *p != ' ')
        g->size[g->nops] = *p++;
      g->nops++;
    }
    for (p++; *p != '|'; p++) {
      if (*p <= '3')
        g->map = *p - '0';
      else
        g->flags |= 1 << (strchr(flag_chars, *p) - flag_chars);
    }
    while (*p != '\n') {
      Entry e = {.name = ++p, .digit = -1, .group = ngroups};
      const char *wild = NULL;
      for (; *p != ':'; p++)
        if (*p == '?' || *p == '#')
          wild = p;
      e.len = p - e.name;
      for (p++; isxdigit((unsigned char)*p); p += 2, e.nop++)
        e.op = e.op << 8 | hex_digit(p[0]) << 4 | hex_digit(p[1]);
      if (*p == '/') {
        e.digit = p[1] - '0';
        p += 2;
      }
      if (!wild) {
        add_entry(e);
        continue;
      }
      int before = wild - e.name, after = e.len - before - 1;
      int count = *wild == '#' ? 3 : (int)(sizeof(cond_codes) / sizeof(*cond_codes));
      for (int i = 0; i < count; i++) {
        static const char fma[3][4] = {"132", "213", "231"};
        Entry x = e;
        x.name = format("%.*s%s%.*s", before, e.name, *wild == '#' ? fma[i] : cond_codes[i], after, wild + 1);
        x.len = strlen(x.name);
        x.op += *wild == '#' ? i * 0x10 : cond_numbers[i];
        add_entry(x);
      }
    }
    ngroups++;
  }
}

// The first entry with this name at or after number i + 1 (0: none).
static int find_entry(int i, const char *name, int len) {
  for (; i; i = entries[i - 1].next)
    if (entries[i - 1].len == len && !memcmp(entries[i - 1].name, name, len))
      return i;
  return 0;
}

//
// Operands
//

typedef enum {
  RC_NONE, RC_8, RC_8H, RC_16, RC_32, RC_64, RC_RIP, RC_SEG, RC_CR, RC_DR, RC_ST, RC_MM, RC_X, RC_Y, RC_Z, RC_K,
} RegClass;

typedef struct {
  uint8_t cls, num;
} Reg;

typedef struct {
  enum { O_REG, O_MEM, O_IMM } kind;
  bool star;             // AT&T: '*' before it
  bool bracket;          // Intel: with [ ]
  Reg reg;
  int seg;               // -1: none
  Reg base, index;
  bool sib;              // %riz
  int scale;
  bool has_disp;
  AsmExpr e;
  int msize;             // bytes in memory if given, else 0
} Operand;

static bool intel;       // .intel_syntax
static bool noprefix;    // registers without '%'

static int reg_size(Reg r) {
  static const uint8_t sizes[] = {0, 1, 1, 2, 4, 8, 8, 2, 8, 8, 10, 8, 16, 32, 64, 8};
  return sizes[r.cls];
}

static bool find_reg(char *s, int n, Reg *r) {
  static const char names[] =
    "al cl dl bl spl bpl sil dil|ah ch dh bh|ax cx dx bx sp bp si di|eax ecx edx ebx esp ebp esi edi|"
    "rax rcx rdx rbx rsp rbp rsi rdi|es cs ss ds fs gs|rip eip|";
  static const uint8_t classes[] = {RC_8, RC_8H, RC_16, RC_32, RC_64, RC_SEG, RC_RIP};
  char b[8];
  if (n < 2 || n > 5)
    return false;
  for (int i = 0; i < n; i++)
    b[i] = tolower((unsigned char)s[i]);
  b[n] = 0;
  int list = 0, num = 0;
  for (const char *p = names; *p; p++) {
    size_t len = strcspn(p, " |");
    if (len == (size_t)n && !memcmp(p, b, n)) {
      *r = (Reg){classes[list], list == 1 ? num + 4 : num};
      return true;
    }
    p += len;
    num++;
    if (*p == '|')
      list++, num = 0;
  }
  if (!strcmp(b, "st")) {
    *r = (Reg){RC_ST, 0};
    return true;
  }
  static const struct { char name[4]; uint8_t cls, count; } numbered[] = {
    {"r", RC_64, 16}, {"xmm", RC_X, 32}, {"ymm", RC_Y, 32}, {"zmm", RC_Z, 32}, {"mm", RC_MM, 8}, {"cr", RC_CR, 16},
    {"dr", RC_DR, 16}, {"db", RC_DR, 16}, {"k", RC_K, 8},
  };
  for (size_t i = 0; i < sizeof(numbered) / sizeof(*numbered); i++) {
    size_t len = strlen(numbered[i].name);
    if (strncmp(b, numbered[i].name, len) || !isdigit((unsigned char)b[len]) || (b[len] == '0' && b[len + 1]))
      continue;
    char *end;
    long v = strtol(b + len, &end, 10);
    int cls = numbered[i].cls;
    if (v >= numbered[i].count)
      return false;
    if (cls == RC_64) {
      if (v < 8)
        return false;
      if (*end)
        cls = !end[1] ? *end == 'd' ? RC_32 : *end == 'w' ? RC_16 : *end == 'b' || *end == 'l' ? RC_8 : 0 : 0;
    } else if (*end) {
      cls = 0;
    }
    if (cls)
      *r = (Reg){cls, v};
    return cls != 0;
  }
  return false;
}

static char *blanks(char *p) { return p + strspn(p, " \t"); }

static bool is_word_char(int c) {
  return isalnum((unsigned char)c) || c == '_' || c == '.' || c == '$' || (unsigned char)c >= 0x80;
}

// Reads a register at *p. riz: also %riz and %eiz, which stand for no index.
static bool parse_reg(Asm *as, char **p, Reg *r, bool *riz) {
  char *q = blanks(*p);
  bool percent = *q == '%';
  if (percent)
    q = blanks(q + 1);
  else if (!intel || !noprefix)
    return false;
  int n = 0;
  while (is_word_char(q[n]))
    n++;
  if (riz && n == 3 && !strncasecmp(q + 1, "iz", 2)) {
    *riz = true;
    *r = (Reg){(*q | 32) == 'e' ? RC_32 : RC_64, 4};
    *p = q + n;
    return true;
  }
  if (!find_reg(q, n, r)) {
    if (percent)
      asm_error(as, "unknown register '%%%.*s'", n, q);
    return false;
  }
  q += n;
  if (r->cls == RC_ST) {
    char *t = blanks(q);
    if (*t == '(') {
      t = blanks(t + 1);
      if (*t < '0' || *t > '7' || *blanks(t + 1) != ')')
        asm_error(as, "expected %%st(0) to %%st(7)");
      r->num = *t - '0';
      q = blanks(t + 1) + 1;
    }
  }
  *p = q;
  return true;
}

static int parse_scale(Asm *as, char **p) {
  AsmExpr e = asm_expr(as, p);
  int64_t v;
  if (!asm_is_const(&e, &v) || (v != 1 && v != 2 && v != 4 && v != 8))
    asm_error(as, "the scale must be 1, 2, 4 or 8");
  return v;
}

static Operand att_operand(Asm *as, char **p) {
  Operand o = {.kind = O_MEM, .seg = -1, .scale = 1};
  o.star = asm_eat(p, "*");
  if (asm_eat(p, "$")) {
    o.kind = O_IMM;
    o.e = asm_expr(as, p);
    return o;
  }
  if (parse_reg(as, p, &o.reg, NULL)) {
    if (o.reg.cls != RC_SEG || !asm_eat(p, ":")) {
      o.kind = O_REG;
      return o;
    }
    o.seg = o.reg.num;
  }
  char *q = blanks(*p);
  char *in = blanks(q + (*q == '('));
  if (*q != '(' || (*in != '%' && *in != ',')) {
    o.has_disp = true;
    o.e = asm_expr(as, p);
  }
  if (asm_eat(p, "(")) {
    parse_reg(as, p, &o.base, NULL);
    if (asm_eat(p, ",")) {
      if (parse_reg(as, p, &o.index, &o.sib)) {
        if (asm_eat(p, ",") && *blanks(*p) != ')')
          o.scale = parse_scale(as, p);
      } else {
        parse_scale(as, p);   // (%rax,1)
      }
    }
    if (!asm_eat(p, ")"))
      asm_error(as, "expected ')' at '%s'", *p);
  }
  return o;
}

static bool eat_word(char **p, char *word) {
  char *q = blanks(*p);
  size_t n = strlen(word);
  if (strncasecmp(q, word, n) || is_word_char(q[n]))
    return false;
  *p = q + n;
  return true;
}

// The inside of [ ]: a sum of registers, scaled registers and expressions.
static void intel_brackets(Asm *as, char **p, Operand *o) {
  o->bracket = true;
  bool minus = false;
  while (!asm_eat(p, "]")) {
    char *q = blanks(*p);
    if (*q == '+' || *q == '-') {
      minus ^= *q == '-';
      *p = q + 1;
      continue;
    }
    if (!*q)
      asm_error(as, "expected ']'");
    Reg r;
    bool riz = false;
    int scale = 0;
    if (isdigit((unsigned char)*q)) {   // 8*rax
      char *t = q + strspn(q, "0123456789");
      if (*blanks(t) == '*') {
        char *u = blanks(t) + 1;
        if (parse_reg(as, &u, &r, &riz)) {
          scale = parse_scale(as, &q);
          *p = u;
          q = NULL;
        }
      }
    }
    if (!q || parse_reg(as, p, &r, &riz)) {
      if (minus)
        asm_error(as, "a register cannot be subtracted");
      if (q && asm_eat(p, "*")) {   // rax*8
        char *t = blanks(*p);
        if (!strchr("1248", *t) || !*t)
          asm_error(as, "the scale must be 1, 2, 4 or 8");
        scale = *t - '0';
        *p = t + 1;
      }
      if (r.cls == RC_SEG && asm_eat(p, ":")) {
        o->seg = r.num;
        continue;
      }
      o->sib |= riz;
      bool index = riz || scale || r.cls >= RC_X || o->base.cls;
      if (index && !o->index.cls) {
        o->index = r;
        o->scale = scale ? scale : 1;
      } else if (!index || !o->base.cls) {
        o->base = r;
      } else {
        asm_error(as, "too many registers in an address");
      }
      continue;
    }
    // An expression up to the next + or - outside of parentheses
    int depth = 0;
    char *end = q;
    while (*end && (depth || !strchr("+-]", *end) || end == q)) {
      depth += *end == '(';
      depth -= *end == ')';
      end++;
    }
    char *text = xstrndup(q, end - q);
    AsmExpr e = asm_expr(as, &text);
    if (*blanks(text))
      asm_error(as, "invalid address at '%s'", text);
    if (!asm_add(&o->e, e, minus))
      asm_error(as, "the address is too complex");
    o->has_disp = true;
    minus = false;
    *p = end;
  }
  // rsp cannot be an index
  if (o->index.cls && !o->sib && o->index.cls < RC_X && o->index.num == 4 && o->scale == 1) {
    Reg t = o->base;
    o->base = o->index;
    o->index = t;
  }
}

static Operand intel_operand(Asm *as, char **p) {
  static const struct { char name[8]; uint8_t size; } sizes[] = {
    {"byte", 1}, {"word", 2}, {"dword", 4}, {"fword", 6}, {"qword", 8}, {"mmword", 8}, {"tbyte", 10}, {"oword", 16},
    {"xmmword", 16}, {"ymmword", 32}, {"zmmword", 64},
  };
  Operand o = {.kind = O_MEM, .seg = -1, .scale = 1};
  for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
    char *q = *p;
    if (eat_word(&q, (char *)sizes[i].name) && (eat_word(&q, "ptr") || *blanks(q) == '[')) {
      o.msize = sizes[i].size;
      *p = q;
      break;
    }
  }
  if (eat_word(p, "offset")) {
    if (eat_word(p, "flat"))
      asm_eat(p, ":");
    o.kind = O_IMM;
    o.e = asm_expr(as, p);
    return o;
  }
  if (parse_reg(as, p, &o.reg, NULL)) {
    if (o.reg.cls != RC_SEG || !asm_eat(p, ":")) {
      o.kind = O_REG;
      return o;
    }
    o.seg = o.reg.num;
  }
  if (*blanks(*p) != '[') {
    o.e = asm_expr(as, p);
    o.has_disp = true;
    int64_t v;
    if (asm_is_const(&o.e, &v) && o.seg < 0 && !o.msize && *blanks(*p) != '[') {
      o.kind = O_IMM;
      return o;
    }
  }
  while (asm_eat(p, "["))
    intel_brackets(as, p, &o);
  return o;
}

//
// Matching and encoding
//

typedef struct {
  uint8_t seg, addr, data, rep, lock, rex, vex;   // prefixes that were written
} Prefixes;

typedef struct {
  uint8_t b[32];
  int len;
  bool all_regs;
  int nfix;
  struct {
    int off, reloc;
    bool rel;            // the value is relative to the end of the instruction
    AsmExpr e;
  } fix[3];
  // A jump: the target, and the short form if there is one
  bool jump;
  uint8_t small[8];
  int nsmall;
} Insn;

typedef struct {
  char kind[MAX_OPS + 1], size[MAX_OPS + 1];
  int n;
  bool vex, mmx;
  int osz;               // operand size, 0: not known
  int vsz;               // size of x
} Form;

static int fixed_size(char c) {
  switch (c) {
  case 'b': return 1;
  case 'w': return 2;
  case 'd': return 4;
  case 'q': return 8;
  case 't': return 10;
  case 'o': return 16;
  case 'h': return 32;
  }
  return 0;
}

static bool is_var_size(char c) { return c && strchr("avyusz", c); }

// Whether size bytes are possible for the letter c.
static bool in_class(char c, int size, bool def64) {
  switch (c) {
  case 'a': return size == 1 || size == 2 || size == 4 || size == 8;
  case 'v': case 's': case 'z': return size == 2 || (size == 4 && !def64) || size == 8;
  case 'y': case 'e': return size == 4 || size == 8;
  case 'u': return size == 2 || size == 4;
  }
  return false;
}

static bool fits(int64_t v, int size) {
  return size == 8 || (v >= -(1ll << (8 * size - 1)) && v < 1ll << (8 * size));
}

static bool is_gpr(Reg r) { return r.cls >= RC_8 && r.cls <= RC_64; }

static bool match_size(Form *f, char c, int size, bool def64) {
  if (!size || c == 'n')
    return true;
  if (fixed_size(c))
    return fixed_size(c) == size;
  if (!in_class(c, size, def64))
    return false;
  if (c == 'e')
    return true;
  if (f->osz && f->osz != size)
    return false;
  f->osz = size;
  return true;
}

static int vector_size(Form *f, char c) {
  switch (c) {
  case 'x': return f->vsz;
  case 'h': return 32;
  case 'H': return f->vsz == 64 ? 32 : 16;
  }
  return 16;
}

static bool match_vector(Form *f, char c, Operand *o) {
  int size = vector_size(f, c);
  if (o->kind == O_REG)
    return o->reg.cls >= RC_X && o->reg.cls <= RC_Z && reg_size(o->reg) == size && o->reg.num < 16;
  if (o->kind != O_MEM || !o->msize || c == 'n')
    return o->kind == O_MEM;
  int m = c == 'x' ? f->vsz : c == 'H' ? f->vsz / 2 : c == 'Q' ? f->vsz / 4 : c == 'E' ? f->vsz / 8 : fixed_size(c);
  return o->msize == m;
}

// A plain address: a jump target, or a place given by its number.
static bool is_direct(Operand *o) {
  return o->kind == O_MEM && !o->star && !o->bracket && !o->base.cls && !o->index.cls && o->seg < 0 && !o->msize;
}

static bool is_string_mem(Operand *o, int base) {
  return o->kind == O_MEM && !o->has_disp && !o->index.cls && (o->base.cls == RC_64 || o->base.cls == RC_32) &&
         o->base.num == base;
}

static bool match_operand(Form *f, int i, Operand *o, int flags) {
  char c = f->size[i];
  bool def64 = flags & F_64;
  bool reg = o->kind == O_REG, mem = o->kind == O_MEM;
  if (f->kind[i] != 'i' && f->kind[i] != 'J' && o->star)
    return false;
  switch (f->kind[i]) {
  case 'M':
    if (!mem)
      return false;
    if (c == 'x' || c == 'h' || c == 'o')
      return match_vector(f, c, o);
    return match_size(f, c, o->msize, def64);
  case 'E':
    if (mem)
      return match_size(f, c, o->msize, def64);
    // fallthrough
  case 'G': case 'R': case 'B': case 'O': case 'g':
    return reg && is_gpr(o->reg) && match_size(f, c, reg_size(o->reg), def64);
  case 'A':
    return reg && is_gpr(o->reg) && o->reg.cls != RC_8H && o->reg.num == 0 && match_size(f, c, reg_size(o->reg), def64);
  case 'i':
    if (mem)
      return (intel ? o->bracket || o->msize : o->star) && match_size(f, c, o->msize, def64);
    return reg && is_gpr(o->reg) && c == 'v' && match_size(f, c, reg_size(o->reg), def64);
  case 'C':
    return reg && o->reg.cls == RC_8 && o->reg.num == 1;
  case 'D':
    return (reg && o->reg.cls == RC_16 && o->reg.num == 2) ||
           (mem && !o->has_disp && o->base.cls == RC_16 && o->base.num == 2);
  case 'I': case '1':
    return o->kind == O_IMM;   // the value is checked when the size is known
  case 'J': case 'j':
    return is_direct(o) || (intel && o->kind == O_IMM);
  case 'Z': return mem && !o->base.cls && !o->index.cls && match_size(f, c, o->msize, def64);
  case 'X': return is_string_mem(o, c == 'b' ? 3 : 6) && (c == 'b' || match_size(f, c, o->msize, def64));
  case 'Y': return is_string_mem(o, 7) && o->seg <= 0 && match_size(f, c, o->msize, def64);
  case 'S': return reg && o->reg.cls == RC_SEG;
  case 's': return reg && o->reg.cls == RC_SEG && o->reg.num >= 4;
  case 'c': return reg && o->reg.cls == RC_CR;
  case 'd': return reg && o->reg.cls == RC_DR;
  case 'F': return reg && o->reg.cls == RC_ST;
  case 'f': return reg && o->reg.cls == RC_ST && o->reg.num == 0;
  case 'P': case 'N': return reg && o->reg.cls == RC_MM;
  case 'Q': return (reg && o->reg.cls == RC_MM) || (mem && (!o->msize || o->msize == 8));
  case '0': return reg && o->reg.cls == RC_X && o->reg.num == 0;
  case 'V': case 'H': case 'U': case 'L': return reg && match_vector(f, c, o);
  case 'W': return match_vector(f, c, o);
  case 'T':
    return mem && o->index.cls >= RC_X && o->index.cls <= RC_Z && reg_size(o->index) == vector_size(f, c) &&
           o->index.num < 16;
  }
  return false;
}

// Relocations for sym@NAME. abs32: an address or signed immediate of 32 bits
// (or data), rip: relative to the instruction, 64: 64 bits.
static const struct {
  char name[10];
  uint8_t abs32, rip, abs64;
} modifiers[] = {
  {"PLT", R_X86_64_PLT32, R_X86_64_PLT32, 0},   {"GOTPCREL", R_X86_64_GOTPCREL, R_X86_64_GOTPCREL, 0},
  {"GOT", R_X86_64_GOT32, 0, 27},               {"GOTOFF", 0, 0, R_X86_64_GOTOFF64},
  {"PLTOFF", 0, 0, 31},                         {"GOTPLT", 0, 0, 30},
  {"TLSGD", 0, R_X86_64_TLSGD, 0},              {"TLSLD", 0, R_X86_64_TLSLD, 0},
  {"TPOFF", R_X86_64_TPOFF32, 0, R_X86_64_TPOFF64}, {"DTPOFF", R_X86_64_DTPOFF32, 0, R_X86_64_DTPOFF64},
  {"DTPMOD", 0, 0, R_X86_64_DTPMOD64},          {"GOTTPOFF", 0, R_X86_64_GOTTPOFF, 0},
  {"TLSDESC", 0, R_X86_64_GOTPC32_TLSDESC, R_X86_64_TLSDESC}, {"SIZE", R_X86_64_SIZE32, 0, R_X86_64_SIZE64},
};
enum { GOTPC64 = 29 };

enum { K_ABS32, K_RIP, K_ABS64 };

static int modifier_reloc(char *name, int kind) {
  for (size_t i = 0; i < sizeof(modifiers) / sizeof(*modifiers); i++)
    if (!strcasecmp(modifiers[i].name, name))
      return (kind == K_ABS32 ? modifiers[i].abs32 : kind == K_RIP ? modifiers[i].rip : modifiers[i].abs64);
  return 0;
}

// Whether the immediate fits; it is known, or its field has 32 bits or more.
static bool match_imm(Form *f, int i, Operand *o) {
  int64_t v;
  char c = f->size[i];
  bool known = asm_is_const(&o->e, &v);
  if (f->kind[i] == '1')
    return known && v == 1;
  if (c == 's') {
    if (!known || (f->osz < 8 && !fits(v, f->osz)))
      return false;
    int64_t t = f->osz == 2 ? (int16_t)v : f->osz == 4 ? (int32_t)v : v;
    return t == (int8_t)t;
  }
  if (!known)   // @GOTOFF and such need 64 bits, and gas takes them for @SIZE
    return f->osz != 8 || fixed_size(c) || !o->e.modifier ||
           (modifier_reloc(o->e.modifier, K_ABS32) && strcasecmp(o->e.modifier, "SIZE"));
  if (fixed_size(c))
    return fits(v, fixed_size(c));
  return f->osz == 8 ? v == (int32_t)v : fits(v, f->osz);
}

static int imm_size(Form *f, char c) {
  if (c == 's')
    return 1;
  return fixed_size(c) ? fixed_size(c) : MIN(f->osz, 4);
}

// Fits the operands to a form. The flags are the group's.
static bool match_form(Form *f, int flags, Operand *ops, int suffix) {
  bool var = false, sized = suffix == 0;
  for (int i = 0; i < f->n; i++)
    if (is_var_size(f->size[i]) && !(f->kind[i] == 'I' && f->size[i] == 's' && !(flags & F_64)))
      var = true;
  if (suffix && var) {
    f->osz = suffix;
    sized = true;
  }
  f->vsz = 0;
  for (int i = 0, k = 0; i < f->n; i++) {
    if (f->kind[i] == '*')
      continue;
    Operand *o = &ops[k++];
    if (f->size[i] != 'x')
      continue;
    Reg r = f->kind[i] == 'T' ? o->index : o->kind == O_REG ? o->reg : (Reg){0};
    if (r.cls >= RC_X && r.cls <= RC_Z && f->kind[i] != 'T')
      f->vsz = reg_size(r);
    else if (r.cls >= RC_X && r.cls <= RC_Z && !f->vsz)
      f->vsz = reg_size(r);
  }
  if (!f->vsz)
    f->vsz = 16;
  if (f->vsz == 64 || (f->vsz == 32 && !(f->vex && flags & (F_YMM | F_VEX))))
    return false;
  for (int i = 0, k = 0; i < f->n; i++) {
    if (f->kind[i] == '*') {
      if (!suffix)
        return false;
      f->osz = suffix;
      sized = true;
      continue;
    }
    if (suffix && is_var_size(f->size[i]) && strchr("EGRBOgAMiXYZ", f->kind[i]) &&
        !in_class(f->size[i], suffix, flags & F_64))
      return false;
    if (!match_operand(f, i, &ops[k++], flags))
      return false;
    // Without an operand of variable size the suffix is that of the first one.
    if (!sized && strchr("EGRMOAi", f->kind[i])) {
      int s = fixed_size(f->size[i]);
      if (f->size[i] == 'e' ? ops[k - 1].kind == O_REG && suffix != reg_size(ops[k - 1].reg) : s != suffix)
        return false;
      sized = true;
    }
  }
  if (var && !f->osz)
    f->osz = flags & F_64 ? 8 : 4;
  for (int i = 0, k = 0; i < f->n; i++) {
    if (f->kind[i] == '*')
      continue;
    Operand *o = &ops[k++];
    if (o->kind == O_IMM && (f->kind[i] == 'I' || f->kind[i] == '1') && !match_imm(f, i, o))
      return false;
    // An address that needs 64 bits only fits movabs and its short names.
    int64_t v;
    if (o->kind == O_MEM && strchr("EM", f->kind[i]) && !o->base.cls && !o->index.cls && asm_is_const(&o->e, &v) &&
        v != (int32_t)v && v != (int64_t)(uint32_t)v)
      return false;
  }
  return sized;
}

static void put(Insn *in, int v) { in->b[in->len++] = v; }

static void put_value(Insn *in, AsmExpr e, int size, int reloc, bool rel) {
  int64_t v;
  bool known = !rel && asm_is_const(&e, &v);
  if (!known) {
    in->fix[in->nfix].off = in->len;
    in->fix[in->nfix].reloc = reloc;
    in->fix[in->nfix].rel = rel;
    in->fix[in->nfix++].e = e;
    v = 0;
  }
  for (int i = 0; i < size; i++)
    put(in, (uint8_t)(v >> (8 * i)));
}

static bool is_got_symbol(AsmExpr *e) {
  char *name = e->sym ? asm_sym_name(e->sym) : NULL;
  return name && !strcmp(name, "_GLOBAL_OFFSET_TABLE_");
}

static int pick_reloc(Asm *as, AsmExpr *e, int kind, int plain) {
  if (e->modifier) {
    int r = modifier_reloc(e->modifier, kind);
    if (!r)
      asm_error(as, "@%s is not possible here", e->modifier);
    return r;
  }
  if (is_got_symbol(e))
    return kind == K_ABS64 ? GOTPC64 : R_X86_64_GOTPC32;
  return plain;
}

typedef struct {
  int rex;               // W 8, R 4, X 2, B 1; as in the REX prefix
  bool need_rex, no_rex; // spl... and ah...
  int reg;               // ModRM.reg
  int vvvv;
  int is4;               // register in the immediate, or -1
  int add;               // to the last byte of the opcode
  Operand *rm;           // ModRM.rm, or NULL
} Fields;

static void check_byte_reg(Fields *x, Reg r) {
  if (r.cls == RC_8 && r.num >= 4 && r.num < 8)
    x->need_rex = true;
  if (r.cls == RC_8H)
    x->no_rex = true;
}

static void put_modrm(Asm *as, Insn *in, Fields *x, int gotpcrelx) {
  Operand *o = x->rm;
  int reg = (x->reg & 7) << 3;
  if (o->kind == O_REG) {
    put(in, 0xc0 | reg | (o->reg.num & 7));
    return;
  }
  AsmExpr e = o->e;
  if (e.modifier && !strcasecmp(e.modifier, "TLSCALL")) {   // a mark for the linker, no displacement
    in->fix[in->nfix].off = 0;
    in->fix[in->nfix].reloc = R_X86_64_TLSDESC_CALL;
    in->fix[in->nfix++].e = e;
    o->has_disp = false;
    e = (AsmExpr){0};
  }
  if (o->base.cls == RC_RIP) {
    int64_t v;
    put(in, reg | 5);
    if (asm_is_const(&e, &v)) {
      put_value(in, e, 4, 0, false);
      return;
    }
    int r = pick_reloc(as, &e, K_RIP, R_X86_64_PC32);
    put_value(in, e, 4, r == R_X86_64_GOTPCREL && gotpcrelx ? gotpcrelx : r, true);
    return;
  }
  bool a32 = o->base.cls == RC_32 || o->index.cls == RC_32;
  int reloc = pick_reloc(as, &e, K_ABS32, a32 ? R_X86_64_32 : R_X86_64_32S);
  int64_t v = 0;
  bool known = asm_is_const(&e, &v);
  if (a32)
    v = (int32_t)v;
  if (known && (v != (int32_t)v))
    asm_error(as, "the displacement does not fit in 32 bits");
  bool sib = o->sib || o->index.cls || !o->base.cls || (o->base.num & 7) == 4;
  int mod = !o->base.cls ? 0 : !known ? 2 : v != (int8_t)v ? 2 : v || (o->base.num & 7) == 5 ? 1 : 0;
  put(in, mod << 6 | reg | (sib ? 4 : o->base.num & 7));
  if (sib) {
    int scale = o->scale == 8 ? 3 : o->scale >> 1;
    put(in, scale << 6 | (o->index.cls ? o->index.num & 7 : 4) << 3 | (o->base.cls ? o->base.num & 7 : 5));
  }
  if (mod == 1)
    put(in, (uint8_t)v);
  else if (mod == 2 || !o->base.cls)
    put_value(in, known ? (AsmExpr){.add = v} : e, 4, reloc, false);
}

static void encode(Asm *as, Insn *in, Form *f, int flags, int map, Entry *en, Operand *ops, Prefixes *pre) {
  *in = (Insn){0};
  Fields x = {.is4 = -1};
  uint32_t op = en->op;
  int seg = pre->seg;
  bool addr32 = pre->addr, wide = false, small16 = false;
  Operand *imms[2];
  char imm_sizes[2];
  int nimms = 0;
  if (en->digit >= 0)
    x.reg = en->digit;
  in->all_regs = true;
  for (int i = 0, k = 0; i < f->n; i++) {
    char kind = f->kind[i], c = f->size[i];
    if (c == 'a' && f->osz > 1)
      x.add = 1;
    if (c != 's' && c != 'z' && kind != 'I' && is_var_size(c))
      wide |= f->osz == 8, small16 |= f->osz == 2;
    if (kind == 'I' && flags & F_64 && f->osz == 2)
      small16 = true;
    if (kind == '*') {
      wide |= f->osz == 8, small16 |= f->osz == 2;
      if (f->osz > 1)
        x.add = 1;
      continue;
    }
    Operand *o = &ops[k++];
    int n = o->reg.num;
    if (o->kind == O_REG)
      check_byte_reg(&x, o->reg);
    if (o->kind == O_MEM && kind != 'J' && kind != 'j') {
      in->all_regs = false;
      static const uint8_t segs[] = {0x26, 0x2e, 0x36, 0x3e, 0x64, 0x65};
      // the default segment needs no prefix
      if (o->seg >= 0 && !(kind == 'Y') &&
          o->seg != (o->base.cls && o->base.cls != RC_RIP && (o->base.num == 4 || o->base.num == 5) ? 2 : 3))
        seg = segs[o->seg];
      addr32 |= o->base.cls == RC_32 || o->index.cls == RC_32;
      if (o->base.cls && !is_gpr(o->base) && o->base.cls != RC_RIP)
        asm_error(as, "invalid base register");
      if (kind != 'D' && ((o->base.cls && o->base.cls < RC_32) || (o->index.cls && o->index.cls < RC_32)))
        asm_error(as, "an address needs registers of 64 or 32 bits");
      if (o->base.cls && o->index.cls && is_gpr(o->index) && o->base.cls != o->index.cls)
        asm_error(as, "the registers of the address have different sizes");
      if (o->index.cls && !o->sib && ((is_gpr(o->index) && o->index.num == 4) || o->index.cls == RC_RIP ||
                                      (o->index.cls >= RC_X && kind != 'T')))
        asm_error(as, "invalid index register");
      if (o->base.cls == RC_RIP && (o->index.cls || kind == 'T'))
        asm_error(as, "an address relative to %%rip has no index");
    }
    switch (kind) {
    case 'G': case 'V': case 'P': case 'S': case 'c': case 'd':
      x.reg = n;
      break;
    case 'g':
      x.reg = n;
      x.rm = o;
      break;
    case 'B': case 'H':
      x.vvvv = n;
      break;
    case 'L':
      x.is4 = n;
      break;
    case 'E': case 'R': case 'M': case 'W': case 'U': case 'Q': case 'N': case 'i': case 'T':
      x.rm = o;
      break;
    case 'O': case 'F':
      x.add += n & 7;
      if (n >= 8)
        x.rex |= 1;
      break;
    case 's':
      x.add = n * 8;
      break;
    case 'I': case 'Z':
      imms[nimms] = o;
      imm_sizes[nimms++] = kind == 'Z' ? 'q' : c;
      break;
    }
  }
  if (x.reg >= 8)
    x.rex |= 4;
  if (x.rm && x.rm->kind == O_REG && x.rm->reg.num >= 8)
    x.rex |= 1;
  if (x.rm && x.rm->kind == O_MEM) {
    if (x.rm->base.num >= 8)
      x.rex |= 1;
    if (x.rm->index.num >= 8)
      x.rex |= 2;
  }
  if (flags & F_W || (wide && !(flags & F_64)))
    x.rex |= 8;
  if (op == 0x90 && f->n == 2 && f->osz == 8 && x.add == 0 && !(x.rex & 1))
    x.rex = 0;   // xchg %rax,%rax

  // Prefixes in the order of GNU as
  int digits = en->nop;
  if (digits > 1 && op >> (8 * digits - 8) == 0x9b) {   // fwait
    put(in, 0x9b);
    digits--;
  }
  if (seg)
    put(in, seg);
  if (addr32)
    put(in, 0x67);
  if (!f->vex && (pre->data || small16 || (flags & F_P && !f->mmx)))
    put(in, 0x66);
  if (pre->rep || (!f->vex && flags & (F_R | F_F))) {
    if (pre->rep)
      put(in, pre->rep);
    if (!f->vex && flags & (F_R | F_F))
      put(in, flags & F_R ? 0xf3 : 0xf2);
  }
  if (pre->lock)
    put(in, 0xf0);

  if (f->vex) {
    if (pre->data || pre->rep || pre->lock || pre->rex)
      asm_error(as, "invalid prefix for this instruction");
    bool l = flags & F_L;
    for (int i = 0; i < f->n; i++)
      l |= f->size[i] == 'h';
    if (f->vsz == 32)
      l = true;
    int pp = flags & F_P ? 1 : flags & F_R ? 2 : flags & F_F ? 3 : 0;
    int tail = (~x.vvvv & 15) << 3 | l << 2 | pp;
    if (map == 1 && !(x.rex & 11) && pre->vex != 3) {
      put(in, 0xc5);
      put(in, (x.rex & 4 ? 0 : 0x80) | tail);
    } else {
      put(in, 0xc4);
      put(in, (~x.rex & 7) << 5 | map);
      put(in, (x.rex & 8 ? 0x80 : 0) | tail);
    }
  } else {
    int rex = x.rex | pre->rex;
    if (rex || x.need_rex) {
      if (x.no_rex)
        asm_error(as, "%%ah, %%bh, %%ch and %%dh cannot be used in an instruction with a REX prefix");
      put(in, 0x40 | rex);
    }
    if (map)
      put(in, 0x0f);
    if (map > 1)
      put(in, map == 2 ? 0x38 : 0x3a);
  }

  // Jumps: the core chooses the form.
  for (int i = 0; i < f->n; i++)
    if (f->kind[i] == 'J' || f->kind[i] == 'j') {
      AsmExpr e = ops[i].e;
      int64_t v;
      if (f->kind[i] == 'j') {
        put(in, op);
        put_value(in, e, 1, R_X86_64_PC8, true);
        return;
      }
      int reloc = asm_is_const(&e, &v) ? R_X86_64_PC32 : pick_reloc(as, &e, K_RIP, R_X86_64_PLT32);
      if (e.modifier && !strcasecmp(e.modifier, "PLT"))
        e.modifier = NULL;
      if ((op == 0xe9 || map == 1) && !e.modifier) {
        in->nsmall = in->len - (map == 1);
        memcpy(in->small, in->b, in->nsmall);
        in->small[in->nsmall++] = map == 1 ? op - 0x10 : 0xeb;
        in->small[in->nsmall++] = 0;
        in->jump = true;
      }
      if (digits == 2)
        put(in, op >> 8);
      put(in, op);
      put_value(in, e, 4, reloc, true);
      return;
    }

  op += x.add;
  for (int i = digits - 1; i >= 0; i--)
    put(in, op >> (8 * i));
  if (x.rm || en->digit >= 0) {
    // The linker may turn a load from the GOT into the address itself in the
    // instructions for which the ABI lists it.
    int gotx = 0;
    bool alu = map == 0 && !f->vex && ((op & 0xc7) == 3 || op == 0x85 || op == 0x8b) && f->osz > 2;
    if (alu || (op == 0xff && map == 0 && (en->digit == 2 || en->digit == 4)))
      gotx = x.rex || pre->rex ? R_X86_64_REX_GOTPCRELX : R_X86_64_GOTPCRELX;
    put_modrm(as, in, &x, gotx);
  }
  if (x.is4 >= 0)
    put(in, x.is4 << 4);
  for (int i = 0; i < nimms; i++) {
    int size = imm_size(f, imm_sizes[i]);
    AsmExpr *e = &imms[i]->e;
    int reloc = size == 8 ? pick_reloc(as, e, K_ABS64, R_X86_64_64)
                : size == 4 ? pick_reloc(as, e, K_ABS32, f->osz == 8 ? R_X86_64_32S : R_X86_64_32)
                : size == 2 ? R_X86_64_16 : R_X86_64_8;
    if (is_got_symbol(e) && !e->sub)
      e->add += in->len;   // as gas: relative to the start of the instruction
    put_value(in, *e, size, reloc, false);
  }
}

static void emit(Asm *as, Insn *in) {
  if (in->jump) {
    asm_jump(as, in->small, in->nsmall, in->b, in->len, in->fix[0].reloc, in->fix[0].e);
    return;
  }
  asm_bytes(as, in->b, in->len);
  for (int i = 0; i < in->nfix; i++) {
    AsmExpr e = in->fix[i].e;
    if (in->fix[i].rel)
      e.add -= in->len - in->fix[i].off;
    asm_fixup(as, in->fix[i].off, in->fix[i].reloc, e);
  }
}

// The operands for an entry of the table, as VEX or not; false if they do not fit.
static bool try_entry(Asm *as, Insn *in, Entry *en, bool vex, Operand *ops, int nops, int suffix, Prefixes *pre) {
  Group *g = &groups[en->group];
  int flags = g->flags;
  int size = 0;
  if (suffix) {
    char c = suffix;
    if (flags & F_SUFFIX)
      size = c == 'b' ? 1 : c == 'w' ? 2 : c == 'l' ? 4 : c == 'q' ? 8 : 0;
    else if (flags & F_FLT)
      size = c == 's' ? 4 : c == 'l' ? 8 : c == 't' ? 10 : 0;
    else if (flags & F_INT)
      size = c == 's' ? 2 : c == 'l' ? 4 : c == 'q' || c == 'L' ? 8 : 0;
    if (!size)
      return false;
  }
  for (int mmx = 0; mmx <= (flags & F_MMX && !vex); mmx++) {
    Form f = {.n = 0, .vex = vex || flags & F_VEX, .mmx = mmx};
    for (int i = 0; i < g->nops; i++) {
      char kind = g->kind[i], c = g->size[i];
      if (mmx && strchr("VWU", kind))
        kind = kind == 'V' ? 'P' : kind == 'W' ? 'Q' : 'N', c = 'q';
      if (vex && flags & F_NDS && i == 0 && kind == 'U' && g->kind[1] == 'I') {
        f.kind[f.n] = 'H';   // shifts by a number: the destination is in VEX.vvvv
        f.size[f.n++] = c;
      }
      f.kind[f.n] = kind;
      f.size[f.n++] = c;
      if (vex && flags & F_NDS && i == 0 && kind == 'V') {
        f.kind[f.n] = 'H';
        f.size[f.n++] = c;
      }
    }
    int want = f.n - (f.n && f.kind[0] == '*');
    if (want != nops || !match_form(&f, flags, ops, size))
      continue;
    if (en->op == 0x90 && f.n == 2 && f.osz == 4 && g->map == 0 && ops[0].reg.num == 0 && ops[1].reg.num == 0)
      continue;   // xchg %eax,%eax is no nop: it clears the upper half
    // As gas: a size that nothing gives is 32 bits.
    if (!size && f.osz == 4 && nops && !(flags & (F_64 | F_VEX | F_AVX | F_NDS)) && en->op != 0x1f) {
      bool given = false, mem = false;
      for (int i = 0; i < f.n && i < nops; i++) {
        given |= (is_var_size(f.size[i]) && ops[i].kind == O_REG) || ops[i].msize;
        mem |= is_var_size(f.size[i]) && ops[i].kind == O_MEM;
      }
      if (mem && !given) {
        if (intel)
          asm_error(as, "the operand size is not known: write a size such as dword ptr");
        asm_warn(as, "no size suffix and no register gives the operand size, taking 32 bits");
      }
    }
    Entry e = *en;
    if (flags & F_SWAP && !intel)
      e.op ^= 8;
    if (!vex && !(flags & F_VEX) && pre->vex)
      return false;
    encode(as, in, &f, flags, g->map, &e, ops, pre);
    return true;
  }
  return false;
}

static const char *const fp_preds[] = {
  "eq", "lt", "le", "unord", "neq", "nlt", "nle", "ord", "eq_uq", "nge", "ngt", "false", "neq_oq", "ge", "gt", "true",
  "eq_os", "lt_oq", "le_oq", "unord_s", "neq_us", "nlt_uq", "nle_uq", "ord_s", "eq_us", "nge_uq", "ngt_uq", "false_os",
  "neq_os", "ge_oq", "gt_oq", "true_us", "eq_oq", "lt_os", "le_os", "unord_q", "neq_uq", "nlt_us", "nle_us", "ord_q",
  "", "nge_us", "ngt_us", "false_oq", "", "ge_os", "gt_os", "true_uq",
};

// Names with an immediate in them: cmpltps, vcmpneq_oqsd, pclmulhqlqdq.
static char *split_name(char *name, int *imm) {
  bool v = *name == 'v';
  char *s = name + v;
  size_t n = strlen(s);
  if (startswith(s, "cmp") && n > 5 && (s[n - 2] == 'p' || s[n - 2] == 's') && (s[n - 1] == 's' || s[n - 1] == 'd')) {
    for (int i = 0; i < (v ? 48 : 8); i++)
      if (strlen(fp_preds[i]) == n - 5 && !strncmp(s + 3, fp_preds[i], n - 5)) {
        *imm = i % 32;
        return format("%scmp%s", v ? "v" : "", s + n - 2);
      }
  }
  if (startswith(s, "pclmul") && n == 12 && !strcmp(s + 10, "dq") && s[7] == 'q' && s[9] == 'q') {
    *imm = (s[6] == 'h') | (s[8] == 'h') << 4;
    return v ? "vpclmulqdq" : "pclmulqdq";
  }
  return NULL;
}

// Finds the shortest encoding, the first one if several have its length.
static bool assemble(Asm *as, char *name, Operand *ops, int nops, Prefixes *pre, bool *known) {
  int len = strlen(name);
  Insn best, in;
  bool found = false;
  for (int cut = 0; cut < 3 && cut < len; cut++) {
    int suffix = 0;
    int n = len - cut;
    if (cut == 1)
      suffix = (unsigned char)name[n];
    if (cut == 2) {
      if (strcmp(name + n, "ll"))
        break;
      suffix = 'L';
    }
    if (cut && intel)
      break;
    for (int derived = name[0] == 'v'; derived >= 0; derived--) {
      char *s = name + derived;
      int m = n - derived;
      if (m <= 0)
        continue;
      for (int i = find_entry(first_entry[hash_name(s, m)], s, m); i; i = find_entry(entries[i - 1].next, s, m)) {
        if (derived && !(groups[entries[i - 1].group].flags & (F_AVX | F_NDS)))
          continue;
        *known = true;
        if (!try_entry(as, &in, &entries[i - 1], derived, ops, nops, suffix, pre))
          continue;
        // A register above 7 costs a third VEX byte in ModRM.rm but not in
        // ModRM.reg: moves have a form for each direction.
        if (!found || in.len < best.len)
          best = in;
        found = true;
        if (best.b[0] != 0xc4 || !best.all_regs)
          goto done;
      }
    }
    if (found)
      break;
  }
done:
  if (found)
    emit(as, &best);
  return found;
}

static bool prefix(Asm *as, char *name, Prefixes *pre) {
  static const struct { char name[10]; uint8_t byte; } names[] = {
    {"lock", 0xf0}, {"rep", 0xf3}, {"repe", 0xf3}, {"repz", 0xf3}, {"repne", 0xf2}, {"repnz", 0xf2}, {"bnd", 0xf2},
    {"xacquire", 0xf2}, {"xrelease", 0xf3}, {"data16", 0x66}, {"addr32", 0x67}, {"notrack", 0x3e}, {"es", 0x26},
    {"cs", 0x2e}, {"ss", 0x36}, {"ds", 0x3e}, {"fs", 0x64}, {"gs", 0x65}, {"rex64", 0x48}, {"rex", 0x40},
  };
  if (startswith(name, "rex.")) {
    pre->rex = 0x40;
    for (char *p = name + 4; *p; p++) {
      char *k = strchr("bxrw", *p);
      if (!k)
        return false;
      pre->rex |= 1 << (k - "bxrw");
    }
    return true;
  }
  for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
    if (strcmp(names[i].name, name))
      continue;
    int b = names[i].byte;
    uint8_t *slot = b == 0xf0 ? &pre->lock : b == 0xf2 || b == 0xf3 ? &pre->rep : b == 0x66 ? &pre->data
                    : b == 0x67 ? &pre->addr : b >> 4 == 4 ? &pre->rex : &pre->seg;
    if (*slot && slot != &pre->rep)
      asm_error(as, "the prefix '%s' is there twice", name);
    *slot = b;
    return true;
  }
  return false;
}

static void put_prefixes(Asm *as, Prefixes *p) {
  uint8_t all[] = {p->seg, p->addr, p->data, p->rep, p->lock, p->rex};
  for (int i = 0; i < 6; i++)
    if (all[i])
      asm_u8(as, all[i]);
}

static void insn(Asm *as, char *name, char *p) {
  if (!groups)
    read_table();
  Prefixes pre = {0};
  for (;;) {
    if (*name && !prefix(as, name, &pre))
      break;
    p = blanks(p);
    if (!*p) {
      put_prefixes(as, &pre);
      return;
    }
    if (*p == '{') {   // {vex}, {vex3}, {evex}, {disp32} ...: encodings
      char *end = strchr(p, '}');
      if (!end)
        asm_error(as, "expected '}'");
      char *w = xstrndup(p + 1, end - p - 1);
      if (!strcmp(w, "vex") || !strcmp(w, "vex2") || !strcmp(w, "vex3"))
        pre.vex = w[3] == '3' ? 3 : 2;
      else if (strcmp(w, "nooptimize") && strcmp(w, "load"))
        asm_error(as, "the encoding {%s} is not supported", w);
      p = end + 1;
      name = "";
      continue;
    }
    char *q = p;
    while (is_word_char(*q))
      q++;
    if (q == p)
      asm_error(as, "expected an instruction at '%s'", p);
    name = xstrndup(p, q - p);
    for (char *c = name; *c; c++)
      *c = tolower((unsigned char)*c);
    p = q;
  }

  Operand ops[MAX_OPS + 1];
  int nops = 0;
  if (*blanks(p) == ',') {   // jne,pt: a hint for the branch
    p = blanks(p) + 1;
    pre.seg = eat_word(&p, "pt") ? 0x3e : eat_word(&p, "pn") ? 0x2e : 0;
    if (!pre.seg)
      asm_error(as, "unexpected ','");
  }
  if (*blanks(p)) {
    do {
      if (nops == MAX_OPS)
        asm_error(as, "too many operands for '%s'", name);
      ops[nops++] = intel ? intel_operand(as, &p) : att_operand(as, &p);
    } while (asm_eat(&p, ","));
    if (*blanks(p))
      asm_error(as, "unexpected '%s' after the operands", blanks(p));
  }
  if (!intel && !(nops > 1 && ops[0].kind == O_IMM && ops[1].kind == O_IMM))
    for (int i = 0; i < nops / 2; i++) {
      Operand t = ops[i];
      ops[i] = ops[nops - 1 - i];
      ops[nops - 1 - i] = t;
    }
  if (!strcmp(name, "jecxz"))
    pre.addr = 0x67;
  bool known = false;
  if (assemble(as, name, ops, nops, &pre, &known))
    return;
  int imm = 0;
  char *base = split_name(name, &imm);
  if (base && nops < MAX_OPS) {
    ops[nops] = (Operand){.kind = O_IMM, .e = {.add = imm}, .seg = -1};
    if (assemble(as, base, ops, nops + 1, &pre, &known))
      return;
  }
  if (known)
    asm_error(as, "invalid operands for '%s'", name);
  asm_error(as, "unknown instruction '%s'", name);
}

//
// Directives, relocations, padding
//

static bool directive(Asm *as, char *name, char *p) {
  if (!strcmp(name, ".intel_syntax") || !strcmp(name, ".att_syntax")) {
    intel = name[1] == 'i';
    noprefix = eat_word(&p, "noprefix");
    if (!noprefix)
      eat_word(&p, "prefix");
    if (*blanks(p))
      asm_error(as, "expected prefix or noprefix");
    return true;
  }
  if (!strcmp(name, ".code64") || !strcmp(name, ".arch") || !strcmp(name, ".intel_mnemonic"))
    return true;
  if (!strcmp(name, ".code32") || !strcmp(name, ".code16"))
    asm_error(as, "only 64-bit code is supported");
  if (!strcmp(name, ".secrel32")) {
    asm_error(as, "relocations relative to a section are not supported");
  }
  if (!strcmp(name, ".rva")) {
    do {
      char *sec = asm_section(as)->name;
      if (!startswith(sec, ".pdata") && !startswith(sec, ".xdata"))
        asm_error(as, ".rva is only supported in .pdata and .xdata");
      asm_data(as, 4, asm_expr(as, &p));   // see win_unwind_emit
    } while (asm_eat(&p, ","));
    return true;
  }
  return false;
}

static void put_le(uint8_t *p, uint64_t v, int n) {
  for (int i = 0; i < n; i++)
    p[i] = (uint8_t)(v >> (8 * i));
}

static bool patch(uint8_t *p, int reloc, uint64_t value, uint64_t pc) {
  int64_t v = value, d = value - pc;
  switch (reloc) {
  case R_X86_64_64:
    put_le(p, v, 8);
    return true;
  case R_X86_64_PC64:
    put_le(p, d, 8);
    return true;
  case R_X86_64_32: case R_X86_64_32S: case R_X86_64_16: case R_X86_64_8: {
    int size = reloc == R_X86_64_16 ? 2 : reloc == R_X86_64_8 ? 1 : 4;
    if (reloc == R_X86_64_32S ? v != (int32_t)v : !fits(v, size))
      return false;
    put_le(p, v, size);
    return true;
  }
  case R_X86_64_PC32: case R_X86_64_PLT32: case R_X86_64_PC16: case R_X86_64_PC8: {
    int size = reloc == R_X86_64_PC16 ? 2 : reloc == R_X86_64_PC8 ? 1 : 4;
    if (d < -(1ll << (8 * size - 1)) || d >= 1ll << (8 * size - 1))
      asm_error(NULL, "the target is out of reach by %lld bytes", (long long)d);
    put_le(p, d, size);
    return true;
  }
  }
  return false;
}

static int pcrel(int reloc) {
  switch (reloc) {
  case R_X86_64_64: return R_X86_64_PC64;
  case R_X86_64_32: case R_X86_64_32S: return R_X86_64_PC32;
  case R_X86_64_16: return R_X86_64_PC16;
  case R_X86_64_8: return R_X86_64_PC8;
  case R_X86_64_PC64: case R_X86_64_PC32: case R_X86_64_PC16: case R_X86_64_PC8: case R_X86_64_PLT32:
  case R_X86_64_GOTPCREL: case R_X86_64_GOTPCRELX: case R_X86_64_REX_GOTPCRELX: case R_X86_64_GOTTPOFF:
  case R_X86_64_TLSGD: case R_X86_64_TLSLD: case R_X86_64_GOTPC32: case R_X86_64_GOTPC32_TLSDESC: case GOTPC64:
  case R_X86_64_TLSDESC_CALL:
    return reloc;
  }
  return -1;
}

static int data_reloc(int size, bool rel, char *modifier) {
  if (modifier) {
    int r = size == 4 ? modifier_reloc(modifier, K_ABS32) : size == 8 ? modifier_reloc(modifier, K_ABS64) : 0;
    return r ? r : -1;
  }
  int r = size == 8 ? R_X86_64_64 : size == 4 ? R_X86_64_32 : size == 2 ? R_X86_64_16 : size == 1 ? R_X86_64_8 : -1;
  return rel && r >= 0 ? pcrel(r) : r;
}

// The nops of GNU as: as many of 11 bytes as fit, then one for the rest.
static void fill_nops(uint8_t *p, size_t n) {
  static const uint8_t nops[] = {
    0x90,
    0x66, 0x90,
    0x0f, 0x1f, 0x00,
    0x0f, 0x1f, 0x40, 0x00,
    0x0f, 0x1f, 0x44, 0x00, 0x00,
    0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00,
    0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
  };
  while (n) {
    size_t k = MIN(n, 11);
    memcpy(p, nops + k * (k - 1) / 2, k);
    p += k;
    n -= k;
  }
}

const AsmTarget asm_x86_64 = {
  .insn = insn,
  .directive = directive,
  .patch = patch,
  .pcrel = pcrel,
  .data_reloc = data_reloc,
  .fill_nops = fill_nops,
  .comment = "#",
};
