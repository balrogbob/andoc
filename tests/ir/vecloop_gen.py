#!/usr/bin/env python3
# Writes a C program with random loops over arrays, with GNU vectors, for
# tests/ir/vecloop_check.sh:  vecloop_gen.py SEED FUNCTIONS
import random,sys
r=random.Random(int(sys.argv[1])); N=int(sys.argv[2])
print('''#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
typedef int v4 __attribute__((vector_size(16)));
typedef int v4u __attribute__((vector_size(16),aligned(4)));
typedef unsigned char b16u __attribute__((vector_size(16),aligned(1)));
typedef short h8u __attribute__((vector_size(16),aligned(2)));
static int G[600], H[600]; static short S[1200]; static unsigned char B[2400];
__attribute__((noinline)) static unsigned h(void){unsigned x=0;for(int i=0;i<600;i++)x=x*31+G[i],x=x*33+H[i];for(int i=0;i<1200;i++)x=x*31+S[i];for(int i=0;i<2400;i++)x=x*31+B[i];return x;}
__attribute__((noinline)) static void init(void){for(int i=0;i<600;i++)G[i]=i*7919,H[i]=i*104729;for(int i=0;i<1200;i++)S[i]=i*31;for(int i=0;i<2400;i++)B[i]=i*13;}
''')
calls=[]
for n in range(N):
    ity=r.choice(['int','int','long','size_t','unsigned','ptrdiff_t'])
    step=r.choice([1,2,4,4,4,8,16]); start=r.choice([0,0,0,1,4,20]); 
    cnt=r.choice([0,1,2,3,7,16,20]); end=start+cnt*step+r.choice([0,0,0,-1,1,2]) 
    end=max(end,0)
    cond=r.choice(['<','<','<','<=','!=']) 
    if cond=='!=': end=start+max(cnt,1)*step
    down=r.random()<.2 and ity in('int','long','ptrdiff_t')
    if start+max(cnt+3,0)*step>330: end=min(end,start+10*step); 
    if cond=='!=' : pass
    var=r.random()<.5
    params=['int *p','int *q',ity+' n']
    body=[]; decl='v4 s={1,2,3,4}; int k=0;'
    def idx():
        return r.choice(['i','i','i','i+%d'%r.choice([1,2,3,4,8]),'i+k0' ]) if r.random()<.9 else 'i-0'
    for _ in range(r.randint(1,5)):
        w=r.choice(['load','load','store','sc','b','s','cnt','rev'])
        a=r.choice(['p','q','G','H','loc'])
        i=idx()
        if w=='load': body.append(f's += *(v4u*)&{a}[{i}];')
        elif w=='store': body.append(f'*(v4u*)&{a}[{i}] = s ^ {r.randint(1,99)};')
        elif w=='sc': body.append(f's = s * 3 + {a}[{i}];')
        elif w=='b': body.append(f's ^= (v4)*(b16u*)&B[{i}];')
        elif w=='s': body.append(f's += (v4)*(h8u*)&S[{i}];')
        elif w=='cnt': body.append(r.choice(['k++;','k+=4; s += *(v4u*)&G[k&255];','k += 2;']))
        else: body.append(f's -= *(v4u*)&{a}[j]; j += {step};')
    use=r.choice(['','','s += (int)i;','s[1] += k;'])
    if down:
        head=f'for ({ity} i = {start+cnt*step}; i >= {start}; i -= {step})'
    else:
        head=f'for ({ity} i = {start}; i {cond} {"n" if var else end}; i += {step})'
    dow=r.random()<.25 and not down
    b=' '.join(body)
    print(f'__attribute__((noinline)) unsigned f{n}({", ".join(params)}) {{ {decl} int k0 = {r.choice([0,1,5])}; int loc[600]; memcpy(loc, H, sizeof loc); {r.choice(["int","long"])} j = {r.choice([0,start])};')
    if dow: print(f'  {ity} i = {start}; do {{ {b} {use} i += {step}; }} while (i {cond} {"n" if var else end}); s += (int)i;')
    else: print(f'  {head} {{ {b} {use} }}')
    print(f'  unsigned x = s[0] + 3u*s[1] + 5u*s[2] + 7u*s[3] + {r.choice(["k","0","j"])}; for (int t = 0; t < 600; t++) x = x * 31 + loc[t]; return x; }}')
    ns=[end]+([] if cond=='!=' else [0,start,start+1,5,33] + ([-1,-100] if ity in('int','long','ptrdiff_t') else []))
    if ity in('long','ptrdiff_t') and cond!='!=': ns+=['-(1L<<62)-1','(-9223372036854775807L)']
    for e in (ns if var else [end]):
        calls.append(f'init(); u = f{n}(G + 40, H + 80, {e}); printf("{n} %u %u\\n", u, h());')
print('int main(void) { unsigned u;'); print('\n'.join(calls)); print('return 0; }')
