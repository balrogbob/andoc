/* _mscrt.h - internal: calling-convention keywords and the pieces every
 * Windows-side header shares. On x86_64 Windows there is one calling
 * convention, so __cdecl, __stdcall and __fastcall expand to nothing. */
#ifndef _ANDOC_WIN_MSCRT_H
#define _ANDOC_WIN_MSCRT_H

#ifndef __cdecl
#define __cdecl
#endif
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __fastcall
#define __fastcall
#endif

#ifndef _ANDOC_WIN_SIZE_T_DEFINED
#define _ANDOC_WIN_SIZE_T_DEFINED
typedef __SIZE_TYPE__ size_t;
#endif

#endif
