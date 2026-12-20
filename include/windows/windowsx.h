/* windowsx.h - message-parameter macros (the GET_*_LPARAM family). */
#ifndef _ANDOC_WIN_WINDOWSX_H
#define _ANDOC_WIN_WINDOWSX_H

#include "windows.h"

#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#define GET_WHEEL_DELTA_WPARAM(wp) ((short)HIWORD(wp))
#define GET_KEYSTATE_WPARAM(wp) (LOWORD(wp))
#define GET_NCHITTEST_WPARAM(wp) ((short)LOWORD(wp))
#define GET_XBUTTON_WPARAM(wp) (HIWORD(wp))

#endif
